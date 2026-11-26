/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ai: 4-officer LAPD SWAT Element command AI & suspect/hostage morale FSM. */
#include "ai/ai.h"
#include "sim/ballistics.h"
#include "sim/items.h"
#include "sim/mp.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Round the angle once at float precision. The ARM64 libm builds round
 * atan2f differently by one bit for some headings in the lockstep state. */
static float direction_angle(float y, float x)
{
  return (float)atan2((double)y, (double)x);
}

static float ai_yaw_diff(float target_yaw, float yaw)
{
  const float two_pi = 6.28318530718f;
  const float pi = 3.14159265359f;
  float diff = fmodf(target_yaw - yaw, two_pi);
  if (diff > pi) diff -= two_pi;
  else if (diff < -pi) diff += two_pi;
  return diff;
}

static void ai_turn_toward_yaw(struct swat3_npc *n, float target_yaw, float max_step_rad)
{
  float diff = ai_yaw_diff(target_yaw, n->yaw_rad);
  if (fabsf(diff) <= max_step_rad) {
    n->yaw_rad = target_yaw;
  } else {
    const float two_pi = 6.28318530718f;
    const float pi = 3.14159265359f;
    float next = n->yaw_rad + (diff >= 0.0f ? max_step_rad : -max_step_rad);
    if (next > pi) next -= two_pi;
    else if (next < -pi) next += two_pi;
    n->yaw_rad = next;
  }
}

static int ai_walk_steered(const struct swat3_sim *sim, struct swat3_vec3 *pos,
                           float ux, float uz, float spd, float max_down)
{
  static const float k_ang[11] = {
    0.0f, 0.383972f, -0.383972f, 0.785398f, -0.785398f,
    1.25664f, -1.25664f, 1.74533f, -1.74533f, 2.35619f, -2.35619f
  };
  for (int k = 0; k < 11; k++) {
    float c = cosf(k_ang[k]), s = sinf(k_ang[k]);
    float rx = (ux * c - uz * s) * spd;
    float rz = (ux * s + uz * c) * spd;
    if (swat3_sim_walk_ai(sim, pos, rx, rz, max_down))
      return 1;
  }
  if (ux != 0.0f && uz != 0.0f) {
    if (swat3_sim_walk_ai(sim, pos, ux * spd, 0.0f, max_down)) return 1;
    if (swat3_sim_walk_ai(sim, pos, 0.0f, uz * spd, max_down)) return 1;
  }
  return 0;
}

const char *swat3_ai_component(void)
{
  return "ai";
}

static float dist_xz(struct swat3_vec3 a, struct swat3_vec3 b)
{
  float dx = a.x - b.x, dz = a.z - b.z;
  return sqrtf(dx * dx + dz * dz);
}

static int ai_seg_hits_cylinder(struct swat3_vec3 eye, struct swat3_vec3 tgt,
                                struct swat3_vec3 pos)
{
  float dx = tgt.x - eye.x, dz = tgt.z - eye.z;
  float d2 = dx * dx + dz * dz;
  if (d2 < 1e-4f)
    return 0;
  float ox = pos.x - eye.x, oz = pos.z - eye.z;
  float t = (ox * dx + oz * dz) / d2;
  if (t <= 0.0f || t >= 1.0f)
    return 0;
  float px = eye.x + dx * t;
  float py = eye.y + (tgt.y - eye.y) * t;
  float pz = eye.z + dz * t;
  float rx = px - pos.x, rz = pz - pos.z;
  return (rx * rx + rz * rz <= 21.0f * 21.0f) &&
         py >= pos.y - 6.0f && py <= pos.y + 72.0f;
}

static int ai_line_of_fire_blocked(const struct swat3_sim *sim, int shooter_idx,
                                   int target_idx, struct swat3_vec3 eye,
                                   struct swat3_vec3 tgt)
{
  if (sim->player.health > 0 && ai_seg_hits_cylinder(eye, tgt, sim->player.pos))
    return 1;
  for (size_t m = 0; m < sim->nnpcs; m++) {
    if ((int)m == shooter_idx || (int)m == target_idx)
      continue;
    const struct swat3_npc *n = &sim->npcs[m];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (n->role == SWAT3_ROLE_OFFICER || swat3_role_is_noncombatant(n->role) ||
        n->friendly || n->state == SWAT3_NPC_SURRENDERING ||
        n->state == SWAT3_NPC_CUFFED) {
      if (ai_seg_hits_cylinder(eye, tgt, n->pos))
        return 1;
    }
  }
  return 0;
}

static char ai_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int ai_ieq(const char *a, const char *b)
{
  if (!a || !b) return 0;
  while (*a && *b) {
    if (ai_lo(*a) != ai_lo(*b)) return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int ai_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle) return 0;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p; p++) {
    size_t i = 0;
    while (i < nl && p[i] && ai_lo(p[i]) == ai_lo(needle[i])) i++;
    if (i == nl) return 1;
  }
  return 0;
}

static int ai_nonblocking_poly(const struct swat3_scn_poly *p)
{
  if (!p) return 1;
  if ((p->flags & 0x0080u) != 0) return 1;
  const char *t = p->tex_name;
  return ai_ieq(t, "portal") || ai_ieq(t, "hint") || ai_ieq(t, "skip") ||
         ai_ieq(t, "origin") || ai_ieq(t, "null") || ai_ieq(t, "nodraw") ||
         ai_ieq(t, "clip") || ai_icontains(t, "trigger");
}

static int ai_point_in_poly(struct swat3_vec3 hp, const struct swat3_plane *pl,
                            const struct swat3_scn_poly *p,
                            const struct swat3_vec3 *verts, uint32_t nverts,
                            const uint32_t *indices, uint32_t ncorners)
{
  if ((uint64_t)p->first_corner + p->num_verts > ncorners)
    return 0;
  float x0 = 1e30f, y0 = 1e30f, z0 = 1e30f;
  float x1 = -1e30f, y1 = -1e30f, z1 = -1e30f;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    uint32_t vi = indices[p->first_corner + k];
    if (vi >= nverts) return 0;
    struct swat3_vec3 v = verts[vi];
    if (v.x < x0) x0 = v.x;
    if (v.x > x1) x1 = v.x;
    if (v.y < y0) y0 = v.y;
    if (v.y > y1) y1 = v.y;
    if (v.z < z0) z0 = v.z;
    if (v.z > z1) z1 = v.z;
  }
  if (hp.x < x0 - 0.25f || hp.x > x1 + 0.25f ||
      hp.y < y0 - 0.25f || hp.y > y1 + 0.25f ||
      hp.z < z0 - 0.25f || hp.z > z1 + 0.25f)
    return 0;
  float nl = sqrtf(pl->nx * pl->nx + pl->ny * pl->ny + pl->nz * pl->nz);
  if (nl < 1e-4f) return 1;
  struct swat3_vec3 n = { pl->nx / nl, pl->ny / nl, pl->nz / nl };
  int pos_out = 0, neg_out = 0;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    struct swat3_vec3 a = verts[indices[p->first_corner + k]];
    struct swat3_vec3 b = verts[indices[p->first_corner + ((k + 1) % p->num_verts)]];
    struct swat3_vec3 e = { b.x - a.x, b.y - a.y, b.z - a.z };
    float el = sqrtf(e.x * e.x + e.y * e.y + e.z * e.z);
    if (el < 1e-4f) continue;
    struct swat3_vec3 w = { hp.x - a.x, hp.y - a.y, hp.z - a.z };
    struct swat3_vec3 c = {
      e.y * w.z - e.z * w.y,
      e.z * w.x - e.x * w.z,
      e.x * w.y - e.y * w.x
    };
    float sd = (c.x * n.x + c.y * n.y + c.z * n.z) / el;
    if (sd > 0.25f) pos_out = 1;
    if (sd < -0.25f) neg_out = 1;
    if (pos_out && neg_out) return 0;
  }
  return 1;
}

static int ai_door_panel_hit(struct swat3_vec3 a, struct swat3_vec3 b,
                             struct swat3_vec3 hinge, float vx, float vz,
                             float u_min, float u_max)
{
  float sx = b.x - a.x, sz = b.z - a.z;
  float det = vx * sz - vz * sx;
  if (fabsf(det) <= 1e-5f)
    return 0;
  float dx = hinge.x - a.x, dz = hinge.z - a.z;
  float u = (vx * dz - vz * dx) / det;
  float w = (sx * dz - sz * dx) / det;
  if (u >= u_min && u <= u_max && w >= -0.02f && w <= 1.02f) {
    float hy = a.y + (b.y - a.y) * u;
    return hy >= hinge.y - 4.0f && hy <= hinge.y + 88.0f;
  }
  return 0;
}

static void ai_door_panel_vector(const struct swat3_door *d, float *vx, float *vz)
{
  float rad = d->open_deg * (3.14159265f / 180.0f);
  float c = cosf(rad), s = sinf(rad);
  float lx = d->latch.x - d->hinge.x, lz = d->latch.z - d->hinge.z;
  *vx = lx * c - lz * s;
  *vz = lx * s + lz * c;
}

static int ai_crosses_locked_door(const struct swat3_sim *sim,
                                  struct swat3_vec3 a, struct swat3_vec3 b)
{
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d) ||
        !(d->locked || (d->door_flags & SWAT3_DOOR_WEDGED)))
      continue;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      struct swat3_vec3 mid_a = { a.x, a.y + 38.0f, a.z };
      struct swat3_vec3 mid_b = { b.x, b.y + 38.0f, b.z };
      if (swat3_door_sliding_segment_hit(sim, d, mid_a, mid_b, NULL, NULL))
        return 1;
      continue;
    }
    float vx, vz;
    ai_door_panel_vector(d, &vx, &vz);
    if (ai_door_panel_hit(a, b, d->hinge, vx, vz, 1e-4f, 1.0001f))
      return 1;
  }
  return 0;
}

static int ai_door_los(const struct swat3_sim *sim, struct swat3_vec3 a,
                       struct swat3_vec3 b, int ignore_door)
{
  if (sim->loaded == 1 && sim->scn.polys && sim->scn.npolys > 0 &&
      sim->scn.planes && sim->scn.verts && sim->scn.indices) {
    struct swat3_trace_query q;
    const struct swat3_vec3 delta = { b.x - a.x, b.y - a.y, b.z - a.z };
    swat3_ballistics_query_ray(sim, a, delta, 1.0f, &q);
    const uint32_t count = sim->scn.npolys;
    for (uint32_t i = 0; i < count;) {
      uint32_t end = count;
      if (q.active) {
        if (count - i > SWAT3_TRACE_BLOCK_FACES)
          end = i + SWAT3_TRACE_BLOCK_FACES;
        if (!swat3_ballistics_block_hit(sim, i / SWAT3_TRACE_BLOCK_FACES, &q, 0.0, 1.0, 0.25f)) {
          i = end;
          continue;
        }
      }
      for (; i < end; i++) {
        const struct swat3_scn_poly *p = &sim->scn.polys[i];
        if (p->num_verts < 3 || p->plane_idx >= sim->scn.nplanes)
          continue;
        const struct swat3_plane *pl = &sim->scn.planes[p->plane_idx];
        float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist;
        float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist;
        if ((d0 >= 0.0f && d1 <= 0.0f && (d0 > 0.0f || d1 < 0.0f)) ||
            (d0 <= 0.0f && d1 >= 0.0f && (d0 < 0.0f || d1 > 0.0f))) {
          float denom = d0 - d1;
          float t = (fabsf(denom) > 1e-6f) ? (d0 / denom) : 0.0f;
          if (t < 0.0f) t = 0.0f;
          else if (t > 1.0f) t = 1.0f;
          struct swat3_vec3 hp = {
            a.x + (b.x - a.x) * t,
            a.y + (b.y - a.y) * t,
            a.z + (b.z - a.z) * t
          };
          if (ai_point_in_poly(hp, pl, p, sim->scn.verts, sim->scn.nverts,
                               sim->scn.indices, sim->scn.ncorners) &&
              !ai_nonblocking_poly(p))
            return 0;
        }
      }
    }
  }
  for (size_t di = 0; di < sim->ndoors; di++) {
    if ((int)di == ignore_door)
      continue;
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d))
      continue;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      if (swat3_door_sliding_segment_hit(sim, d, a, b, NULL, NULL))
        return 0;
      continue;
    }
    if (d->breached && fabsf(d->target_deg) > 25.f)
      continue;
    float vx, vz;
    ai_door_panel_vector(d, &vx, &vz);
    if (ai_door_panel_hit(a, b, d->hinge, vx, vz, 0.005f, 0.995f))
      return 0;
  }
  return 1;
}

static uint32_t ai_hash_u32(uint32_t a, uint32_t b, uint32_t c)
{
  uint32_t h = a * 2654435761u ^ b * 2246822519u ^ c * 3266489917u;
  h ^= h >> 16;
  h *= 2246822519u;
  h ^= h >> 13;
  h *= 3266489917u;
  return h ^ (h >> 16);
}

static float ai_signed_unit(uint32_t seed)
{
  /* Deterministic symmetric sample in [-1.0f, 1.0f] without stdlib rand(). */
  return ((float)(seed & 0xffffu) * (1.0f / 32767.5f)) - 1.0f;
}

static int ai_weapon_is_auto(const struct swat3_weapon *w)
{
  if (!w)
    return 0;
  if (w->fire_delay > 0.01f && w->fire_delay <= 0.16f)
    return 1;
  static const char *const k_auto[] = {
    "mp5", "m4", "ak", "g36", "uzi", "tec9", "ump", "p90", "saw", "hk53",
    "aug", "ar15"
  };
  for (size_t i = 0; i < sizeof k_auto / sizeof k_auto[0]; i++) {
    if (ai_icontains(w->key, k_auto[i]))
      return 1;
  }
  return 0;
}

static void consume_npc_ammo(struct swat3_sim *sim, size_t idx, struct swat3_npc *n,
                             swat3_weapon_id fired, const struct swat3_weapon *sgun)
{
  if (n->primary_wpn == SWAT3_NO_WEAPON && n->secondary_wpn == SWAT3_NO_WEAPON) {
    const struct swat3_weapon *w = swat3_weapon_get(&sim->weapons, sim->weapons.suspect);
    if (!n->armed || !w) {
      n->armed = 0;
      return;
    }
    uint32_t total = (uint32_t)w->ammo[0].capacity + (uint32_t)w->ammo[0].reserve;
    if (total == 0u) total = 30u;
    if (total > UINT16_MAX) total = UINT16_MAX;
    n->primary_wpn = sim->weapons.suspect;
    n->primary_ammo = (uint16_t)total;
    fired = n->primary_wpn;
    sgun = w;
  }
  if (fired == n->primary_wpn && n->primary_ammo > 0u)
    n->primary_ammo--;
  else if (fired == n->secondary_wpn && n->secondary_ammo > 0u)
    n->secondary_ammo--;

  if (idx < SWAT3_MAX_NPCS) {
    if (fired == n->primary_wpn && n->primary_ammo == 0u &&
        n->secondary_wpn != SWAT3_NO_WEAPON && n->secondary_ammo > 0u) {
      sim->npc_reload_ticks[idx] = 24u;
      sim->npc_shots_in_mag[idx] = 0u;
      sim->npc_burst_left[idx] = 0u;
      swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, n->pos, n->secondary_wpn, "reload");
    } else if (n->primary_ammo > 0u || n->secondary_ammo > 0u) {
      sim->npc_shots_in_mag[idx]++;
      uint32_t mag_cap = (sgun && sgun->ammo[0].capacity > 0u) ? sgun->ammo[0].capacity : 15u;
      if (mag_cap < 6u) mag_cap = 6u;
      else if (mag_cap > 60u) mag_cap = 60u;
      if (sim->npc_shots_in_mag[idx] >= (uint8_t)mag_cap) {
        sim->npc_shots_in_mag[idx] = 0u;
        sim->npc_burst_left[idx] = 0u;
        sim->npc_reload_ticks[idx] = 48u;
        swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, n->pos, fired, "reload");
      }
    }
  }
  if (n->primary_ammo == 0u && n->secondary_ammo == 0u) {
    n->armed = 0;
    if (n->morale < 0.50f && !n->friendly) {
      n->state = SWAT3_NPC_SURRENDERING;
      n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
      n->ai_target_p1 = 0u;
      swat3_sim_drop_npc_weapons(sim, n);
    }
  }
}

static float ai_surrender_threshold(const struct swat3_sim *sim, int from_los)
{
  if (!swat3_sim_difficulty_active(sim))
    return from_los ? 0.32f : 0.35f;
  int diff = swat3_sim_get_difficulty(sim);
  float base = (diff == 0) ? 0.45f : (diff == 1) ? 0.35f : (diff == 2) ? 0.25f : 0.20f;
  return from_los ? (base - 0.03f) : base;
}

static uint8_t ms_to_deci_clamped(float ms, float scale, uint8_t lo, uint8_t hi, uint8_t fb)
{
  if (!isfinite(ms) || ms <= 0.f)
    return fb;
  long v = lroundf((ms * 0.01f) * scale);
  if (v < (long)lo) return lo;
  if (v > (long)hi) return hi;
  return (uint8_t)v;
}

static void ai_enter_surrender(struct swat3_sim *sim, struct swat3_npc *n,
                               int allow_fake, const struct swat3_char_def *cd)
{
  const int diff_on = swat3_sim_difficulty_active(sim);
  const int diff = swat3_sim_get_difficulty(sim);
  const enum swat3_npc_state prev_st = n->state;
  n->ai_target_p1 = 0u;
  n->ai_timer = 0u;
  n->crouched = 0u;

  int can_fake = allow_fake && diff_on && !swat3_role_is_noncombatant(n->role) &&
                 !n->friendly && n->armed && n->stun_sec <= 0.0f &&
                 n->inj.gas_ticks == 0 && !(n->ai_flags & SWAT3_AI_FLAG_FAKE_USED) &&
                 n->morale >= 0.04f &&
                 (diff >= 2 || (cd && cd->aggression >= 7) ||
                  (n->secondary_wpn != SWAT3_NO_WEAPON && n->secondary_ammo > 0u));
  if (can_fake) {
    if (n->secondary_wpn != SWAT3_NO_WEAPON && n->secondary_ammo > 0u) {
      if (n->primary_wpn != SWAT3_NO_WEAPON) {
        swat3_weapon_id sw = n->secondary_wpn;
        uint16_t sa = n->secondary_ammo;
        n->secondary_wpn = SWAT3_NO_WEAPON;
        n->secondary_ammo = 0u;
        swat3_sim_drop_npc_weapons(sim, n);
        n->secondary_wpn = sw;
        n->secondary_ammo = sa;
      }
      n->armed = 0;
    } else {
      swat3_sim_drop_npc_weapons(sim, n);
    }
    n->state = SWAT3_NPC_SURRENDERING;
    n->ai_mode = (uint8_t)SWAT3_AI_MODE_FAKE_SURRENDER;
    n->ai_flags |= SWAT3_AI_FLAG_FAKE_USED;
    float dscale = (diff == 0) ? 1.3f : (diff == 1) ? 1.0f : (diff == 2) ? 0.7f : 0.5f;
    n->ai_timer = ms_to_deci_clamped(sim->ballistics.cfg.restraint_wait_ms, dscale, 20u, 250u, 100u);
  } else {
    n->state = SWAT3_NPC_SURRENDERING;
    n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
    swat3_sim_drop_npc_weapons(sim, n);
  }
  if (prev_st != SWAT3_NPC_SURRENDERING)
    swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_SURRENDER);
}

static void ai_open_nearby_doors(struct swat3_sim *sim, struct swat3_vec3 pos, float radius)
{
  for (size_t di = 0; di < sim->ndoors; di++) {
    struct swat3_door *ud = &sim->doors[di];
    if (swat3_door_is_deleted(ud) || swat3_door_is_trigger_only(ud) ||
        ud->locked || (ud->door_flags & SWAT3_DOOR_WEDGED) ||
        fabsf(ud->max_deg) < 10.f || fabsf(ud->target_deg) >= 10.f)
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, ud);
    if (fabsf(dmid.y - pos.y) <= 72.f && dist_xz(pos, dmid) <= radius)
      ud->target_deg = ud->max_deg;
  }
}

static int ai_nearest_doorway_pos(const struct swat3_sim *sim, struct swat3_vec3 pos,
                                  float max_dist, struct swat3_vec3 *out_mid)
{
  float best_d = max_dist;
  int found = 0;
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, d);
    if (fabsf(dmid.y - pos.y) > 72.f)
      continue;
    float dm = dist_xz(pos, dmid);
    if (dm > 12.0f && dm < best_d) {
      best_d = dm;
      if (out_mid)
        *out_mid = dmid;
      found = 1;
    }
  }
  return found;
}

static int ai_count_covering_swat(const struct swat3_sim *sim, struct swat3_vec3 pos,
                                  float max_dist)
{
  int covering = 0;
  struct swat3_vec3 n_eye = { pos.x, pos.y + 52.0f, pos.z };
  if (sim->player.health > 0 && fabsf(sim->player.pos.y - pos.y) <= 72.0f &&
      dist_xz(sim->player.pos, pos) <= max_dist) {
    struct swat3_vec3 p_eye = {
      sim->player.pos.x,
      sim->player.pos.y + (sim->player.crouched ? 38.0f : 58.0f),
      sim->player.pos.z
    };
    if (ai_door_los(sim, p_eye, n_eye, -1))
      covering++;
  }
  for (size_t k = 0; k < sim->nnpcs && covering < 5; k++) {
    const struct swat3_npc *o = &sim->npcs[k];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED || o->health <= 0 ||
        fabsf(o->pos.y - pos.y) > 72.0f || dist_xz(o->pos, pos) > max_dist)
      continue;
    if (ai_door_los(sim, swat3_sim_officer_eye(o), n_eye, -1))
      covering++;
  }
  return covering;
}

static void notify_event(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                         struct swat3_vec3 pos, swat3_weapon_id weapon,
                         const char *cue, float db_offset, int source_flashlight_on)
{
  if (!sim)
    return;
  swat3_sim_emit_sound(sim, kind, pos, weapon, cue);
  const int diff_on = swat3_sim_difficulty_active(sim);
  const int diff = swat3_sim_get_difficulty(sim);
  const float warn_scale = (diff_on && sim->ballistics.cfg.warning_strength > 0.f)
                         ? (sim->ballistics.cfg.warning_strength / 10.0f) : 1.0f;
  const float diff_drop_mul = !diff_on ? 1.0f
                            : (diff == 0) ? 1.45f : (diff == 1) ? 1.0f : (diff == 2) ? 0.72f : 0.58f;
  const float thresh = ai_surrender_threshold(sim, 0);

  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER ||
        n->state == SWAT3_NPC_CUFFED || n->state == SWAT3_NPC_INCAPACITATED)
      continue;

    struct swat3_sa_hearing h;
    swat3_sa_propagate_adjusted(&sim->sa, kind, pos, n->pos, 0, db_offset, &h);
    if (!h.heard)
      continue;

    /* SA-P07: h.arrival_dir points from listener toward portal/source */
    if (fabsf(h.arrival_dir.x) + fabsf(h.arrival_dir.z) > 0.01f)
      n->yaw_rad = direction_angle(h.arrival_dir.z, h.arrival_dir.x);
    if (n->role == SWAT3_ROLE_SUSPECT && !n->friendly && i < SWAT3_MAX_NPCS &&
        kind != SWAT3_SA_FOOTSTEP_STEALTH && kind != SWAT3_SA_RADIO) {
      sim->npc_alert_pos[i] = pos;
      sim->npc_has_alert[i] = 1u;
    }

    if (kind == SWAT3_SA_FLASHBANG || kind == SWAT3_SA_BREACH_C2) {
      /* Acoustic concussive report alerts contacts; actual flash stun/surrender
       * requires 3D range & LOS in swat3_items_detonate_flashbang / detonate_c2. */
      if (n->state == SWAT3_NPC_IDLE || n->state == SWAT3_NPC_PATROL)
        n->state = SWAT3_NPC_ALERTED;
      if (diff_on && swat3_role_is_noncombatant(n->role) && n->state != SWAT3_NPC_SURRENDERING) {
        n->ai_mode = (n->spawn_flags & 32u) ? (uint8_t)SWAT3_AI_MODE_HIDING : (uint8_t)SWAT3_AI_MODE_FLEEING;
        if (n->ai_mode == SWAT3_AI_MODE_HIDING) n->crouched = 1u;
        swat3_sim_emit_npc_voice(sim, n,
                                 (n->ai_mode == SWAT3_AI_MODE_HIDING) ? SWAT3_VO_HIDE : SWAT3_VO_FLEE);
      }
      continue;
    } else if (kind == SWAT3_SA_SHOUT) {
      if (n->ai_mode == SWAT3_AI_MODE_HIDING && dist_xz(pos, n->pos) <= 260.0f) {
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        n->crouched = 0u;
      }
      if (swat3_role_is_noncombatant(n->role) || n->friendly) {
        if (diff_on && diff >= 2 && swat3_role_is_noncombatant(n->role) &&
            n->stun_sec <= 0.0f && n->morale > 0.20f) {
          n->morale -= 0.25f;
          if (n->morale < 0.0f) n->morale = 0.0f;
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
          n->crouched = 0u;
          if (n->morale > 0.05f) {
            swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_NON_COMPLIANT);
            continue;
          }
        }
        n->morale = 0.0f;
        ai_enter_surrender(sim, n, 0, NULL);
        continue;
      }
      int ci = n->char_id[0] ? swat3_roster_find_char(&sim->roster, n->char_id) : -1;
      const struct swat3_char_def *cd = (ci >= 0) ? &sim->roster.chars[ci] : NULL;
      float drop = 0.32f;
      int covering = ai_count_covering_swat(sim, n->pos, 300.0f);
      int close_warn = (dist_xz(pos, n->pos) < 180.0f);
      if (covering >= 2) {
        int extra = covering - 1;
        if (extra > 3) extra = 3;
        drop += (close_warn ? 0.02f : 0.08f) * (float)extra;
      }
      if ((i < SWAT3_MAX_NPCS && sim->npc_reload_ticks[i] > 0u) || n->health < 65)
        drop += 0.10f;
      if (n->stun_sec > 0.0f)
        drop += 0.35f;
      if (close_warn)
        drop += 0.20f;
      if (source_flashlight_on)
        drop += 0.10f;
      drop *= warn_scale * diff_drop_mul;
      if (n->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER)
        drop *= 0.65f;
      if (diff_on && cd) {
        int agg_mod = (diff == 0) ? sim->ballistics.cfg.easy_suspect_agg_mod
                    : (diff >= 2) ? sim->ballistics.cfg.hard_suspect_agg_mod : 0;
        int ag_i = (int)cd->aggression + agg_mod;
        if (ag_i < 0) ag_i = 0; else if (ag_i > 10) ag_i = 10;
        float trait_mul = 1.15f - 0.035f * (float)ag_i;
        drop *= trait_mul;
      }
      n->morale -= drop;
      if (n->morale < 0.0f)
        n->morale = 0.0f;
      if (n->morale <= thresh && n->state != SWAT3_NPC_SURRENDERING) {
        ai_enter_surrender(sim, n, 1, cd);
        swat3_sim_push_radio(sim, "Element: Suspect dropping weapon - hands up!");
      } else {
        if (n->state == SWAT3_NPC_IDLE || n->state == SWAT3_NPC_PATROL)
          n->state = SWAT3_NPC_ALERTED;
        swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_NON_COMPLIANT);
      }
      continue;
    } else if (kind == SWAT3_SA_GUNSHOT_UNSUPPRESSED ||
               kind == SWAT3_SA_GUNSHOT_SUPPRESSED ||
               kind == SWAT3_SA_FOOTSTEP_RUN ||
               (kind == SWAT3_SA_FOOTSTEP_STEALTH && dist_xz(pos, n->pos) <= 170.0f) ||
               kind == SWAT3_SA_DOOR) {
      if (n->state == SWAT3_NPC_IDLE || n->state == SWAT3_NPC_PATROL)
        n->state = SWAT3_NPC_ALERTED;
      if (diff_on && kind == SWAT3_SA_GUNSHOT_UNSUPPRESSED &&
          swat3_role_is_noncombatant(n->role) && n->ai_mode == SWAT3_AI_MODE_NORMAL &&
          n->state != SWAT3_NPC_SURRENDERING && dist_xz(pos, n->pos) <= 360.0f) {
        n->ai_mode = (n->spawn_flags & 32u) ? (uint8_t)SWAT3_AI_MODE_HIDING : (uint8_t)SWAT3_AI_MODE_FLEEING;
        if (n->ai_mode == SWAT3_AI_MODE_HIDING) n->crouched = 1u;
        swat3_sim_emit_npc_voice(sim, n,
                                 (n->ai_mode == SWAT3_AI_MODE_HIDING) ? SWAT3_VO_HIDE : SWAT3_VO_FLEE);
      }
    }

    if (n->morale < 0.0f)
      n->morale = 0.0f;
    if (n->morale <= thresh && n->state != SWAT3_NPC_SURRENDERING) {
      ai_enter_surrender(sim, n, 0, NULL);
      swat3_sim_push_radio(sim, "Element: Suspect dropping weapon - hands up!");
    }
  }
}

void swat3_ai_notify_event(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                           struct swat3_vec3 pos)
{
  if (sim)
    notify_event(sim, kind, pos, sim->player.kit.active_wpn, NULL, 0.f, sim->player.flashlight_on);
}

static int officer_light_is_on(const struct swat3_sim *sim, const struct swat3_npc *officer)
{
  if (!officer->flashlight_on)
    return 0;
  const struct swat3_weapon *weapon = swat3_weapon_get(&sim->weapons, officer->kit.active_wpn);
  return weapon && weapon->flashlight;
}

void swat3_ai_notify_officer_shout(struct swat3_sim *sim, const struct swat3_npc *officer)
{
  int slot = -1;
  if (sim && officer && officer >= sim->npcs && officer < sim->npcs + sim->nnpcs)
    slot = swat3_sim_officer_slot_of_npc(sim, (size_t)(officer - sim->npcs));
  char cue[24] = "";
  if (slot >= 1 && slot <= 4)
    snprintf(cue, sizeof cue, "@SHOUT:%d", slot);
  notify_event(sim, SWAT3_SA_SHOUT, officer->pos, officer->kit.active_wpn,
               cue[0] ? cue : NULL, 0.f, officer_light_is_on(sim, officer));
}

void swat3_ai_notify_gunshot(struct swat3_sim *sim, const struct swat3_kit *kit,
                             struct swat3_vec3 pos)
{
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, kit->active_wpn);
  if (gun && gun->sound_mul > 0.f) {
    enum swat3_sa_event_kind kind = gun->suppressed ? SWAT3_SA_GUNSHOT_SUPPRESSED
                                                  : SWAT3_SA_GUNSHOT_UNSUPPRESSED;
    notify_event(sim, kind, pos, kit->active_wpn, gun->shot[kit->ammo_slot],
                 20.f * log10f(gun->sound_mul), 0);
  }
}

static void emit_ai_gunshot(struct swat3_sim *sim, swat3_weapon_id weapon, struct swat3_vec3 pos)
{
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, weapon);
  if (gun && gun->sound_mul > 0.f)
    swat3_sim_emit_sound(sim, gun->suppressed ? SWAT3_SA_GUNSHOT_SUPPRESSED :
                         SWAT3_SA_GUNSHOT_UNSUPPRESSED, pos, weapon, gun->shot[0]);
}

/* A waypoint can be joined directly from the same deck or a nearby stair tread. */
static float route_approach(const struct swat3_sim *sim, struct swat3_vec3 from,
                            struct swat3_vec3 to)
{
  const float dy = to.y - from.y;
  if (fabsf(dy) > 40.f)
    return INFINITY;
  const struct swat3_vec3 seg_a = from, seg_b = to;
  const float horizontal = dist_xz(from, to);
  if (fabsf(dy) <= 12.f) {
    struct swat3_vec3 hip_a = { from.x, from.y + 24.f, from.z };
    struct swat3_vec3 hip_b = { to.x, to.y + 24.f, to.z };
    if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, hip_a, hip_b))
      return INFINITY;
  }
  from.y += 34.f;
  to.y += 34.f;
  if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, from, to))
    return INFINITY;
  if (swat3_sim_segment_blocked_by_wall(sim, seg_a, seg_b))
    return INFINITY;
  if (horizontal > .01f) {
    /* Narrow body whisker near doors/portals so officers glide through jambs cleanly. */
    float whisker = 13.f;
    for (int pi = 0; pi < sim->sa.nportals; pi++) {
      if (dist_xz(from, sim->sa.portals[pi].pos) <= 52.f ||
          dist_xz(to, sim->sa.portals[pi].pos) <= 52.f) {
        whisker = 8.f;
        break;
      }
    }
    const float side_x = whisker * (from.z - to.z) / horizontal;
    const float side_z = whisker * (to.x - from.x) / horizontal;
    for (int side = -1; side <= 1; side += 2) {
      const struct swat3_vec3 a = {from.x + side * side_x, from.y, from.z + side * side_z};
      const struct swat3_vec3 b = {to.x + side * side_x, to.y, to.z + side * side_z};
      if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, a, b))
        return INFINITY;
    }
  }
  return hypotf(horizontal, dy);
}

static struct swat3_vec3 sa_portal_floor_pos(const struct swat3_sim *sim,
                                             const struct swat3_sa_portal *p,
                                             float ref_y)
{
  if (p->door_idx >= 0 && (size_t)p->door_idx < sim->ndoors)
    return swat3_door_midpoint(sim, &sim->doors[p->door_idx]);
  return (struct swat3_vec3){ p->pos.x, ref_y, p->pos.z };
}

static struct swat3_vec3 squad_move_goal(const struct swat3_sim *sim,
                                          struct swat3_vec3 from, struct swat3_vec3 goal,
                                          float *stop_radius)
{
  if (isfinite(route_approach(sim, from, goal)))
    return goal;

  const size_t count = sim->squad_waypoint_count;
  if (count >= 2) {
    const struct swat3_squad_waypoint *points = sim->squad_waypoints;
    float goal_cost[SWAT3_MAX_SQUAD_WAYPOINTS];
    for (size_t i = 0; i < count; i++)
      goal_cost[i] = route_approach(sim, goal, points[i].pos);

    size_t entry = 0, exit = 0;
    float best = INFINITY, approach = INFINITY;
    for (size_t i = 0; i < count; i++) {
      const float cost = route_approach(sim, from, points[i].pos);
      if (!isfinite(cost))
        continue;
      for (size_t j = 0; j < count; j++) {
        const float total = cost + fabsf(points[i].distance - points[j].distance) + goal_cost[j];
        if (total < best) {
          best = total;
          approach = cost;
          entry = i;
          exit = j;
        }
      }
    }
    if (isfinite(best)) {
      if (approach < 6.f && entry != exit)
        entry = entry < exit ? entry + 1 : entry - 1;
      *stop_radius = .25f;
      return points[entry].pos;
    }
  }

  /* Route through Spatial Awareness cell/portal graph on real SWAT 3 & SWAT 4 maps. */
  if (sim->sa.ncells > 1 && sim->sa.nportals > 0) {
    int c_from = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){ from.x, from.y + 38.f, from.z });
    int c_goal = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){ goal.x, goal.y + 38.f, goal.z });
    int nc = sim->sa.ncells;
    if (nc > SWAT3_SA_MAX_CELLS) nc = SWAT3_SA_MAX_CELLS;
    if (c_from >= 0 && c_from < nc && c_goal >= 0 && c_goal < nc && c_from != c_goal) {
      float gdist[SWAT3_SA_MAX_CELLS];
      int prev_c[SWAT3_SA_MAX_CELLS];
      int prev_p[SWAT3_SA_MAX_CELLS];
      uint8_t used[SWAT3_SA_MAX_CELLS] = { 0 };
      for (int c = 0; c < nc; c++) {
        gdist[c] = INFINITY;
        prev_c[c] = -1;
        prev_p[c] = -1;
      }
      gdist[c_from] = 0.f;
      for (int step = 0; step < nc; step++) {
        int u = -1;
        float best_u = INFINITY;
        for (int c = 0; c < nc; c++) {
          if (!used[c] && gdist[c] < best_u) {
            best_u = gdist[c];
            u = c;
          }
        }
        if (u < 0 || u == c_goal)
          break;
        used[u] = 1u;
        struct swat3_vec3 u_ref = (u == c_from) ? from : sim->sa.cells[u].center;
        for (int pi = 0; pi < sim->sa.nportals; pi++) {
          const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
          int v = (pr->cell_a == u) ? pr->cell_b : (pr->cell_b == u ? pr->cell_a : -1);
          if (v < 0 || v >= nc || used[v])
            continue;
          struct swat3_vec3 ppos = sa_portal_floor_pos(sim, pr, u_ref.y);
          if (fabsf(ppos.y - u_ref.y) > 168.f)
            continue;
          float w = dist_xz(u_ref, ppos) +
                    dist_xz(ppos, v == c_goal ? goal : sim->sa.cells[v].center);
          if (pr->door_idx >= 0 && (size_t)pr->door_idx < sim->ndoors) {
            const struct swat3_door *dd = &sim->doors[pr->door_idx];
            if (dd->locked || (dd->door_flags & SWAT3_DOOR_WEDGED))
              w += 5000.f;
          }
          if (gdist[u] + w < gdist[v]) {
            gdist[v] = gdist[u] + w;
            prev_c[v] = u;
            prev_p[v] = pi;
          }
        }
      }
      if (isfinite(gdist[c_goal]) && prev_p[c_goal] >= 0) {
        int cur = c_goal, p0 = prev_p[c_goal], p1 = -1, c_next = c_goal;
        while (prev_c[cur] >= 0 && prev_c[cur] != c_from) {
          p1 = p0;
          cur = prev_c[cur];
          c_next = cur;
          p0 = prev_p[cur];
        }
        struct swat3_vec3 p0_pos = sa_portal_floor_pos(sim, &sim->sa.portals[p0], from.y);
        struct swat3_vec3 next_pos = (p1 >= 0)
            ? sa_portal_floor_pos(sim, &sim->sa.portals[p1], from.y)
            : (c_next == c_goal ? goal
                                : (struct swat3_vec3){ sim->sa.cells[c_next].center.x, from.y,
                                                       sim->sa.cells[c_next].center.z });
        float pdx = next_pos.x - p0_pos.x, pdz = next_pos.z - p0_pos.z;
        float passed = (from.x - p0_pos.x) * pdx + (from.z - p0_pos.z) * pdz;
        if (dist_xz(from, p0_pos) > 16.f && passed < 0.f) {
          *stop_radius = 6.f;
          return p0_pos;
        }
        if (c_next == c_goal && isfinite(route_approach(sim, from, goal)))
          return goal;
        if (p1 >= 0) {
          *stop_radius = 6.f;
          return next_pos;
        }
        if (isfinite(route_approach(sim, from, next_pos))) {
          *stop_radius = 6.f;
          return next_pos;
        }
      }
    }
  }

  /* Same-room corner / obstacle flank probe (pillars, cars, porch railings, display cases). */
  float gdx = goal.x - from.x, gdz = goal.z - from.z;
  float gd = hypotf(gdx, gdz);
  if (gd > 24.f) {
    float ux = gdx / gd, uz = gdz / gd;
    float px = -uz, pz = ux;
    float mid_x = 0.5f * (from.x + goal.x), mid_z = 0.5f * (from.z + goal.z);
    struct swat3_vec3 cands[8] = {
      { mid_x + px * 48.f, from.y, mid_z + pz * 48.f },
      { mid_x - px * 48.f, from.y, mid_z - pz * 48.f },
      { mid_x + px * 96.f, from.y, mid_z + pz * 96.f },
      { mid_x - px * 96.f, from.y, mid_z - pz * 96.f },
      { mid_x + px * 148.f, from.y, mid_z + pz * 148.f },
      { mid_x - px * 148.f, from.y, mid_z - pz * 148.f },
      { from.x, from.y, goal.z },
      { goal.x, from.y, from.z }
    };
    float best_detour = INFINITY;
    struct swat3_vec3 best_piv = goal;
    for (int k = 0; k < 8; k++) {
      if (dist_xz(from, cands[k]) < 12.f)
        continue;
      float c1 = route_approach(sim, from, cands[k]);
      if (!isfinite(c1))
        continue;
      float c2 = route_approach(sim, cands[k], goal);
      if (isfinite(c2) && c1 + c2 < best_detour) {
        best_detour = c1 + c2;
        best_piv = cands[k];
      }
    }
    if (isfinite(best_detour)) {
      *stop_radius = 6.f;
      return best_piv;
    }
  }

  /* Open/unlocked doorway fallback if portal graph missed a door link. */
  float best_door = INFINITY;
  struct swat3_vec3 door_wp = goal;
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *dd = &sim->doors[di];
    if (swat3_door_is_deleted(dd) || swat3_door_is_trigger_only(dd) ||
        dd->locked || (dd->door_flags & SWAT3_DOOR_WEDGED))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, dd);
    if (fabsf(dmid.y - from.y) > 72.f || dist_xz(from, dmid) > 700.f)
      continue;
    float vx = dd->latch.x - dd->hinge.x, vz = dd->latch.z - dd->hinge.z;
    float vl = hypotf(vx, vz);
    if (vl < 8.f)
      continue;
    float nx = -vz / vl, nz = vx / vl;
    float side = (from.x - dmid.x) * nx + (from.z - dmid.z) * nz;
    float sgn = (side >= 0.f) ? 1.f : -1.f;
    struct swat3_vec3 near_pt = { dmid.x + nx * sgn * 24.f, dmid.y, dmid.z + nz * sgn * 24.f };
    struct swat3_vec3 far_pt  = { dmid.x - nx * sgn * 24.f, dmid.y, dmid.z - nz * sgn * 24.f };
    float c1 = route_approach(sim, from, near_pt);
    float c2 = isfinite(c1) ? route_approach(sim, far_pt, goal) : INFINITY;
    if (isfinite(c1) && isfinite(c2) && c1 + c2 < best_door) {
      best_door = c1 + c2;
      door_wp = (dist_xz(from, near_pt) > 14.f) ? near_pt : dmid;
    }
  }
  if (isfinite(best_door)) {
    *stop_radius = 6.f;
    return door_wp;
  }

  return goal;
}

static int sees_human(const struct swat3_sim *sim, const struct swat3_npc *observer,
                      struct swat3_vec3 eye, struct swat3_vec3 target,
                      struct swat3_vec3 target_eye, int flashlight, float extended_range)
{
  if (swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                       eye, observer->yaw_rad, 130.f, target_eye, flashlight))
    return 1;
  if (extended_range <= 0.f)
    return 0;

  const float dx = target.x - observer->pos.x, dz = target.z - observer->pos.z;
  const float distance = sqrtf(dx * dx + dz * dz);
  if (distance <= 1.f || distance > extended_range ||
      fabsf(target.y - observer->pos.y) > 480.f)
    return 0;
  const float fx = cosf(observer->yaw_rad), fz = sinf(observer->yaw_rad);
  const float facing = (dx * fx + dz * fz) / distance;
  return facing >= 0.42f && ai_door_los(sim, eye, target_eye, -1);
}

static int suspect_sees_officer(const struct swat3_sim *sim, const struct swat3_npc *observer,
                                struct swat3_vec3 eye, struct swat3_vec3 target,
                                struct swat3_vec3 target_eye, int flashlight, float extended_range)
{
  if (sees_human(sim, observer, eye, target, target_eye, flashlight, extended_range))
    return 1;
  const float dx = target.x - observer->pos.x, dz = target.z - observer->pos.z;
  const float distance = sqrtf(dx * dx + dz * dz);
  if (distance <= 1.f || fabsf(target.y - observer->pos.y) > 120.f)
    return 0;
  /* Wide frontal/peripheral awareness (+-105 deg, <= 260") in lit spaces or
   * under a flashlight beam, while preserving behind-the-back stealth. */
  if (distance <= 260.f) {
    const float fx = cosf(observer->yaw_rad), fz = sinf(observer->yaw_rad);
    if ((dx * fx + dz * fz) / distance >= -0.26f) {
      float cell_light = 0.72f;
      int tc = swat3_sa_perception_cell_at(&sim->sa, target_eye);
      if (tc >= 0 && tc < sim->sa.ncells)
        cell_light = sim->sa.cells[tc].light_level;
      if (cell_light >= 0.25f || flashlight)
        return ai_door_los(sim, eye, target_eye, -1);
    }
  }
  return 0;
}

static enum swat3_tac_order map_legacy_cmd_to_order(enum swat3_elem_cmd cmd)
{
  switch (cmd) {
  case SWAT3_CMD_FALL_IN:         return SWAT3_ORDER_FALL_IN;
  case SWAT3_CMD_MOVE_CLEAR:      return SWAT3_ORDER_MOVE_CLEAR;
  case SWAT3_CMD_OPEN_CLEAR:      return SWAT3_ORDER_OPEN_CLEAR;
  case SWAT3_CMD_BANG_CLEAR:      return SWAT3_ORDER_BANG_CLEAR;
  case SWAT3_CMD_COVER_HOLD:      return SWAT3_ORDER_COVER_HOLD;
  case SWAT3_CMD_RESTRAIN_SECURE: return SWAT3_ORDER_RESTRAIN_SECURE;
  default:                        return SWAT3_ORDER_FALL_IN;
  }
}

static enum swat3_tac_order officer_effective_order(const struct swat3_sim *sim,
                                                  int officer_slot,
                                                  int *out_team_idx,
                                                  struct swat3_vec3 *out_target,
                                                  int *out_door_idx)
{
  int team_idx = ((officer_slot == 3 || officer_slot == 4) ||
                  (officer_slot > 4 && ((officer_slot - 1) & 2))) ? 1 : 0;
  *out_team_idx = team_idx;
  *out_target = sim->cmd_target;
  *out_door_idx = sim->cmd_state.team_door_idx[team_idx];

  if ((sim->swat4.flags & SWAT4_SIM_ACTIVE) &&
      (sim->swat4.hold_cmd[0] != 0u || sim->swat4.hold_cmd[1 + team_idx] != 0u))
    return SWAT3_ORDER_COVER_HOLD;

  if (sim->cmd_state.team_order[team_idx] > SWAT3_ORDER_NONE &&
      sim->cmd_state.team_order[team_idx] < SWAT3_ORDER_COUNT) {
    out_target->x = (float)sim->cmd_state.team_target_xz[team_idx][0];
    out_target->y = sim->player.pos.y;
    out_target->z = (float)sim->cmd_state.team_target_xz[team_idx][1];
    return (enum swat3_tac_order)sim->cmd_state.team_order[team_idx];
  }

  uint8_t tc = sim->swat4.team_cmd[team_idx];
  if (tc >= 1u && tc <= (uint8_t)SWAT3_CMD_COUNT) {
    out_target->x = (float)sim->swat4.team_target_xz[team_idx][0];
    out_target->y = sim->player.pos.y;
    out_target->z = (float)sim->swat4.team_target_xz[team_idx][1];
    return map_legacy_cmd_to_order((enum swat3_elem_cmd)(tc - 1u));
  }

  if (sim->cmd_state.elem_order > SWAT3_ORDER_NONE &&
      sim->cmd_state.elem_order < SWAT3_ORDER_COUNT) {
    *out_door_idx = sim->cmd_state.team_door_idx[0];
    return (enum swat3_tac_order)sim->cmd_state.elem_order;
  }
  return map_legacy_cmd_to_order(sim->active_cmd);
}

static int ai_valid_door_idx(const struct swat3_sim *sim, int idx)
{
  if (!sim || idx < 0 || (size_t)idx >= sim->ndoors)
    return 0;
  const struct swat3_door *d = &sim->doors[idx];
  return !swat3_door_is_deleted(d) && !swat3_door_is_trigger_only(d);
}

static int ai_resolve_order_door(const struct swat3_sim *sim,
                                 struct swat3_vec3 cmd_tgt,
                                 int hint_door)
{
  if (ai_valid_door_idx(sim, hint_door))
    return hint_door;
  struct swat3_vec3 p_eye_d = {
    sim->player.pos.x, sim->player.pos.y + 58.f, sim->player.pos.z
  };
  float best_d2 = 165.f * 165.f;
  int found = -1;
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *cand_d = &sim->doors[di];
    if (swat3_door_is_deleted(cand_d) || swat3_door_is_trigger_only(cand_d) ||
        fabsf(cand_d->hinge.y - sim->player.pos.y) > 72.f)
      continue;
    struct swat3_vec3 cmid = swat3_door_midpoint(sim, cand_d);
    float ddx = cmid.x - cmd_tgt.x, ddz = cmid.z - cmd_tgt.z;
    float d2 = ddx * ddx + ddz * ddz;
    if (d2 < best_d2 &&
        ai_door_los(sim, p_eye_d,
                    (struct swat3_vec3){ cmid.x, cmid.y + 40.f, cmid.z },
                    (int)di)) {
      best_d2 = d2;
      found = (int)di;
    }
  }
  return found;
}

static int ai_team_follows_elem(const struct swat3_sim *sim, int team_idx)
{
  return sim->cmd_state.team_order[team_idx] == SWAT3_ORDER_NONE &&
         sim->swat4.team_cmd[team_idx] == 0u &&
         !((sim->swat4.flags & SWAT4_SIM_ACTIVE) &&
           sim->swat4.hold_cmd[1 + team_idx] != 0u);
}

static void ai_door_axes(const struct swat3_sim *sim,
                         const struct swat3_door *dd,
                         struct swat3_vec3 *out_dmid,
                         float *out_tx, float *out_tz,
                         float *out_nx, float *out_nz)
{
  *out_dmid = swat3_door_midpoint(sim, dd);
  float tx = dd->latch.x - dd->hinge.x, tz = dd->latch.z - dd->hinge.z;
  float tlen = hypotf(tx, tz);
  if (tlen > 1.f) { tx /= tlen; tz /= tlen; }
  else { tx = 1.f; tz = 0.f; }
  *out_tx = tx;
  *out_tz = tz;
  *out_nx = -tz;
  *out_nz = tx;
}

static float ai_door_approach_sgn(const struct swat3_sim *sim,
                                  const struct swat3_door *dd,
                                  int team_idx,
                                  struct swat3_vec3 fallback_pos,
                                  float nx, float nz,
                                  struct swat3_vec3 dmid)
{
  if (team_idx >= 0 && team_idx <= 1 &&
      (sim->cmd_state.team_flags[team_idx] & 4u) != 0u) {
    return (sim->cmd_state.team_flags[team_idx] & 8u) ? -1.f : 1.f;
  }
  (void)dd;
  float p_dot = (sim->player.pos.x - dmid.x) * nx + (sim->player.pos.z - dmid.z) * nz;
  if (fabsf(p_dot) < 1.f)
    p_dot = (fallback_pos.x - dmid.x) * nx + (fallback_pos.z - dmid.z) * nz;
  return (p_dot >= 0.f) ? 1.f : -1.f;
}

static struct swat3_vec3 ai_door_entry_goal(const struct swat3_sim *sim,
                                            const struct swat3_door *dd,
                                            int team_idx,
                                            struct swat3_vec3 fallback_pos,
                                            int officer_slot,
                                            float *out_nx, float *out_nz,
                                            float *out_sgn)
{
  struct swat3_vec3 dmid;
  float tx = 1.f, tz = 0.f, nx = 0.f, nz = 1.f;
  ai_door_axes(sim, dd, &dmid, &tx, &tz, &nx, &nz);
  float sgn = ai_door_approach_sgn(sim, dd, team_idx, fallback_pos, nx, nz, dmid);
  if (out_nx) *out_nx = nx;
  if (out_nz) *out_nz = nz;
  if (out_sgn) *out_sgn = sgn;
  float lat = ((officer_slot & 1) ? 26.f : -26.f);
  float depth = 68.f + (officer_slot >= 2 ? 26.f : 0.f);
  struct swat3_vec3 dmid_eye = { dmid.x, dmid.y + 44.f, dmid.z };
  struct swat3_vec3 into = {
    dmid.x - nx * (sgn * depth) + tx * lat,
    dmid.y + 38.f,
    dmid.z - nz * (sgn * depth) + tz * lat
  };
  struct swat3_vec3 clamped = swat3_items_clamp_los(sim, dmid_eye, into);
  return (struct swat3_vec3){ clamped.x, dmid.y, clamped.z };
}

static int ai_officer_room_hot(const struct swat3_sim *sim,
                               const struct swat3_npc *off)
{
  struct swat3_vec3 o_eye = { off->pos.x, off->pos.y + 56.f, off->pos.z };
  for (size_t k = 0; k < sim->nnpcs; k++) {
    const struct swat3_npc *th = &sim->npcs[k];
    if (!th->active || th->role != SWAT3_ROLE_SUSPECT || th->friendly || !th->armed ||
        th->state == SWAT3_NPC_SURRENDERING || th->state == SWAT3_NPC_CUFFED ||
        th->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (fabsf(th->pos.y - off->pos.y) <= 72.f && dist_xz(off->pos, th->pos) <= 300.f &&
        ai_door_los(sim, o_eye,
                    (struct swat3_vec3){ th->pos.x, th->pos.y + 52.f, th->pos.z }, -1))
      return 1;
  }
  return 0;
}

static int ai_find_nearest_door(const struct swat3_sim *sim, struct swat3_vec3 ref,
                                float max_dist, int closed_only)
{
  int best = -1;
  float best_d2 = max_dist * max_dist;
  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *d = &sim->doors[i];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d))
      continue;
    if (fabsf(d->hinge.y - ref.y) > 96.0f)
      continue;
    if (closed_only && fabsf(d->target_deg) >= 10.0f)
      continue;
    struct swat3_vec3 mid = swat3_door_midpoint(sim, d);
    float dx = mid.x - ref.x, dz = mid.z - ref.z;
    float d2 = dx * dx + dz * dz;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = (int)i;
    }
  }
  return best;
}

static int ai_find_nearest_device(const struct swat3_sim *sim, struct swat3_vec3 ref,
                                  float max_dist, struct swat3_vec3 *out_pos,
                                  unsigned *out_ord)
{
  if (!sim || sim->loaded != 1 || sim->scn.nentities == 0)
    return 0;
  uint32_t devs[64];
  unsigned ndev = swat3_items_list_toolkit_devices(&sim->scn, devs, 64u);
  int found = 0;
  float best_d2 = max_dist * max_dist;
  for (unsigned k = 0; k < ndev; k++) {
    if ((sim->disarmed_devices & (1ULL << k)) != 0ULL)
      continue;
    const char *orig = swat3_scn_ent_get(&sim->scn.entities[devs[k]], "Origin");
    float ox = 0.0f, oy = 0.0f, oz = 0.0f;
    if (!orig || sscanf(orig, "%f %f %f", &ox, &oy, &oz) != 3)
      continue;
    if (fabsf(oy - ref.y) > 96.0f)
      continue;
    float dx = ox - ref.x, dz = oz - ref.z;
    float d2 = dx * dx + dz * dz;
    if (d2 < best_d2) {
      best_d2 = d2;
      found = 1;
      if (out_pos) *out_pos = (struct swat3_vec3){ ox, oy, oz };
      if (out_ord) *out_ord = k;
    }
  }
  return found;
}

static void step_ai_element_lead(struct swat3_sim *sim)
{
  if (!sim->cmd_state.player_subordinate)
    return;
  const int is_dyn = (sim->roe_mode == SWAT3_ROE_DYNAMIC);
  enum swat3_tac_order prev = (enum swat3_tac_order)sim->cmd_state.ai_lead_order;
  enum swat3_tac_order next = prev ? prev : SWAT3_ORDER_FALL_IN;
  int door_idx = sim->cmd_state.ai_lead_door_idx;
  if (!ai_valid_door_idx(sim, door_idx))
    door_idx = ai_find_nearest_door(sim, sim->player.pos, 260.0f, 1);

  int announce = 0;
  if (sim->cmd_state.sub_response != SWAT3_SUB_RESP_NONE) {
    const int locked = (ai_valid_door_idx(sim, door_idx) && sim->doors[door_idx].locked);
    switch ((enum swat3_sub_response)sim->cmd_state.sub_response) {
    case SWAT3_SUB_RESP_IN_POSITION:
      next = locked ? (is_dyn ? SWAT3_ORDER_BREACH_BANG : SWAT3_ORDER_PICK_LOCK)
                    : (is_dyn ? SWAT3_ORDER_BANG_CLEAR : SWAT3_ORDER_OPEN_CLEAR);
      break;
    case SWAT3_SUB_RESP_DOOR_LOCKED:
      next = is_dyn ? SWAT3_ORDER_BREACH_BANG : SWAT3_ORDER_PICK_LOCK;
      break;
    case SWAT3_SUB_RESP_DOOR_OPEN:
      next = SWAT3_ORDER_OPEN_CLEAR;
      break;
    case SWAT3_SUB_RESP_ENTER_YES:
      next = is_dyn ? SWAT3_ORDER_BANG_CLEAR : SWAT3_ORDER_OPEN_CLEAR;
      break;
    case SWAT3_SUB_RESP_ENTER_NO:
    case SWAT3_SUB_RESP_ABORT:
      next = SWAT3_ORDER_COVER_HOLD;
      break;
    case SWAT3_SUB_RESP_COMPLETE:
      if (prev == SWAT3_ORDER_PICK_LOCK || prev == SWAT3_ORDER_TRY_DOOR ||
          prev == SWAT3_ORDER_MIRROR)
        next = is_dyn ? SWAT3_ORDER_BANG_CLEAR : SWAT3_ORDER_OPEN_CLEAR;
      else
        next = SWAT3_ORDER_FALL_IN;
      break;
    default:
      break;
    }
    sim->cmd_state.sub_response = (uint8_t)SWAT3_SUB_RESP_NONE;
    sim->cmd_state.ai_lead_timer = 45u;
    announce = 1;
  } else if (sim->cmd_state.ai_lead_timer > 1u) {
    sim->cmd_state.ai_lead_timer--;
    return;
  } else {
    sim->cmd_state.ai_lead_timer = 45u;
    int need_restrain = 0;
    struct swat3_vec3 rpos = sim->player.pos;
    for (size_t k = 0; k < sim->nnpcs; k++) {
      const struct swat3_npc *cn = &sim->npcs[k];
      if (!cn->active) continue;
      if ((cn->role != SWAT3_ROLE_OFFICER && cn->state == SWAT3_NPC_SURRENDERING) ||
          (cn->role == SWAT3_ROLE_OFFICER && cn->state == SWAT3_NPC_INCAPACITATED &&
           !cn->reported_toc)) {
        if (dist_xz(sim->player.pos, cn->pos) <= 280.0f) {
          need_restrain = 1;
          rpos = cn->pos;
          break;
        }
      }
    }
    struct swat3_vec3 dpos = sim->player.pos;
    if (need_restrain) {
      next = SWAT3_ORDER_RESTRAIN_SECURE;
      sim->cmd_target = rpos;
    } else if (ai_find_nearest_device(sim, sim->player.pos, 240.0f, &dpos, NULL)) {
      next = SWAT3_ORDER_DISABLE;
      sim->cmd_target = dpos;
    } else if (door_idx >= 0 && fabsf(sim->doors[door_idx].open_deg) < 10.0f) {
      if (sim->doors[door_idx].locked)
        next = is_dyn ? SWAT3_ORDER_BREACH_BANG : SWAT3_ORDER_PICK_LOCK;
      else
        next = is_dyn ? SWAT3_ORDER_BANG_CLEAR : SWAT3_ORDER_STACK;
      sim->cmd_target = swat3_door_midpoint(sim, &sim->doors[door_idx]);
    } else if (sim->squad_waypoint_count > 0u) {
      next = SWAT3_ORDER_MOVE_CLEAR;
      sim->cmd_target = sim->squad_waypoints[sim->squad_waypoint_count - 1u].pos;
    } else {
      next = SWAT3_ORDER_FALL_IN;
    }
    if (next != prev)
      announce = 1;
  }

  sim->cmd_state.ai_lead_order = (uint8_t)next;
  sim->cmd_state.ai_lead_door_idx = (int16_t)door_idx;
  sim->cmd_state.elem_order = (uint8_t)next;
  sim->cmd_state.team_order[0] = 0u;
  sim->cmd_state.team_order[1] = 0u;
  sim->cmd_state.team_door_idx[0] = (int16_t)door_idx;
  sim->cmd_state.team_door_idx[1] = (int16_t)door_idx;
  if (next != prev) {
    for (int t = 0; t < 2; t++) {
      if (ai_team_follows_elem(sim, t))
        sim->cmd_state.team_flags[t] = 0u;
    }
  }
  if (next == SWAT3_ORDER_BANG_CLEAR || next == SWAT3_ORDER_BREACH_BANG)
    sim->active_cmd = SWAT3_CMD_BANG_CLEAR;
  else if (next == SWAT3_ORDER_COVER_HOLD)
    sim->active_cmd = SWAT3_CMD_COVER_HOLD;
  else if (next == SWAT3_ORDER_RESTRAIN_SECURE || next == SWAT3_ORDER_DISABLE)
    sim->active_cmd = SWAT3_CMD_RESTRAIN_SECURE;
  else if (next == SWAT3_ORDER_MOVE_CLEAR)
    sim->active_cmd = SWAT3_CMD_MOVE_CLEAR;
  else if (next == SWAT3_ORDER_FALL_IN)
    sim->active_cmd = SWAT3_CMD_FALL_IN;
  else
    sim->active_cmd = SWAT3_CMD_OPEN_CLEAR;

  if (announce) {
    char msg[96];
    snprintf(msg, sizeof msg, "10-David (AI Lead): Element, %s!",
             swat3_tac_order_name(next));
    swat3_sim_push_radio(sim, msg);
  }
}

static int order_is_door_tactic(enum swat3_tac_order ocmd)
{
  return ocmd == SWAT3_ORDER_STACK || ocmd == SWAT3_ORDER_TRY_DOOR ||
         ocmd == SWAT3_ORDER_PICK_LOCK || ocmd == SWAT3_ORDER_MIRROR ||
         ocmd == SWAT3_ORDER_OPEN_CLEAR || ocmd == SWAT3_ORDER_BANG_CLEAR ||
         ocmd == SWAT3_ORDER_GAS_CLEAR || ocmd == SWAT3_ORDER_BREACH_CLEAR ||
         ocmd == SWAT3_ORDER_BREACH_BANG || ocmd == SWAT3_ORDER_BREACH_GAS ||
         ocmd == SWAT3_ORDER_DEPLOY_C2 || ocmd == SWAT3_ORDER_DEPLOY_SLUG;
}

static int order_is_active_clear(enum swat3_tac_order ocmd)
{
  return ocmd == SWAT3_ORDER_MOVE_CLEAR || ocmd == SWAT3_ORDER_OPEN_CLEAR ||
         ocmd == SWAT3_ORDER_BANG_CLEAR || ocmd == SWAT3_ORDER_GAS_CLEAR ||
         ocmd == SWAT3_ORDER_BREACH_CLEAR || ocmd == SWAT3_ORDER_BREACH_BANG ||
         ocmd == SWAT3_ORDER_BREACH_GAS;
}

static int ai_officer_clear_can_restrain(const struct swat3_sim *sim,
                                         const struct swat3_npc *off,
                                         int team_idx,
                                         int officer_slot,
                                         enum swat3_tac_order ocmd,
                                         struct swat3_vec3 cmd_tgt,
                                         int hint_door,
                                         struct swat3_vec3 cn_pos)
{
  if (!order_is_active_clear(ocmd) || ai_officer_room_hot(sim, off))
    return 0;
  if (order_is_door_tactic(ocmd)) {
    int eff_door = ai_resolve_order_door(sim, cmd_tgt, hint_door);
    if (ai_valid_door_idx(sim, eff_door)) {
      const struct swat3_door *dd = &sim->doors[eff_door];
      if (dd->locked || (dd->door_flags & SWAT3_DOOR_WEDGED) ||
          fabsf(dd->open_deg) < 35.f || dd->bang_pending != 0u)
        return 0;
      float nx = 0.f, nz = 0.f, sgn = 1.f;
      (void)ai_door_entry_goal(sim, dd, team_idx, off->pos, officer_slot,
                               &nx, &nz, &sgn);
      struct swat3_vec3 dmid = swat3_door_midpoint(sim, dd);
      float off_side = ((off->pos.x - dmid.x) * nx + (off->pos.z - dmid.z) * nz) * sgn;
      float cn_side = ((cn_pos.x - dmid.x) * nx + (cn_pos.z - dmid.z) * nz) * sgn;
      if (off_side > -8.0f || cn_side > -4.0f)
        return 0;
    }
  }
  return 1;
}

static void ai_breach_door_open(struct swat3_sim *sim, struct swat3_door *d_door,
                                struct swat3_vec3 dmid, int is_explosive)
{
  d_door->locked = 0u;
  d_door->breached = 1;
  d_door->target_deg = d_door->max_deg;
  d_door->open_deg = d_door->max_deg;
  if (is_explosive) {
    swat3_ai_notify_event(sim, SWAT3_SA_BREACH_C2, dmid);
    swat3_sim_push_radio(sim, "Element: Breach charge detonate! Moving in!");
  } else {
    swat3_ai_notify_event(sim, SWAT3_SA_DOOR, dmid);
    swat3_sim_push_radio(sim, "Element: Shotgun lock breach! Entry team moving!");
  }
}

static void ai_throw_door_grenade(struct swat3_sim *sim, struct swat3_npc *off,
                                  const struct swat3_door *d_door, int door_idx,
                                  struct swat3_vec3 dmid, int is_gas)
{
  float dirx = dmid.x - off->pos.x, dirz = dmid.z - off->pos.z;
  float dl = sqrtf(dirx * dirx + dirz * dirz);
  struct swat3_vec3 d_tgt = { dmid.x, dmid.y + 40.f, dmid.z };
  struct swat3_vec3 bpos = d_door->hinge;
  if (dl > 1.f) {
    bpos = (struct swat3_vec3){
      dmid.x + (dirx / dl) * 28.f, dmid.y, dmid.z + (dirz / dl) * 28.f
    };
    if (!ai_door_los(sim, d_tgt,
                     (struct swat3_vec3){ bpos.x, bpos.y + 16.f, bpos.z },
                     door_idx)) {
      bpos = (struct swat3_vec3){
        dmid.x + (dirx / dl) * 8.f, dmid.y, dmid.z + (dirz / dl) * 8.f
      };
    }
  }
  if (is_gas) {
    swat3_items_spawn_gas(sim, bpos);
    swat3_sim_push_radio(sim, "Element: Deploying CS gas - mask up!");
  } else {
    swat3_items_detonate_flashbang(sim, bpos);
    swat3_sim_push_radio(sim, "Red Team: Flashbang out! Entry team moving!");
  }
}

static void ai_officer_door_action(struct swat3_sim *sim, struct swat3_npc *off,
                                   int tidx, enum swat3_tac_order ocmd, int hint_door)
{
  struct swat3_vec3 o_eye_d = { off->pos.x, off->pos.y + 58.f, off->pos.z };
  const size_t di_lo = ai_valid_door_idx(sim, hint_door) ? (size_t)hint_door : 0u;
  const size_t di_hi = ai_valid_door_idx(sim, hint_door) ? (size_t)(hint_door + 1) : sim->ndoors;

  for (size_t di = di_lo; di < di_hi; di++) {
    struct swat3_door *d_door = &sim->doors[di];
    if (swat3_door_is_deleted(d_door) || swat3_door_is_trigger_only(d_door))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, d_door);
    struct swat3_vec3 d_tgt = { dmid.x, dmid.y + 40.f, dmid.z };
    if (fabsf(off->pos.y - d_door->hinge.y) > 72.0f ||
        (dist_xz(off->pos, d_door->hinge) >= 96.0f &&
         dist_xz(off->pos, dmid) >= 96.0f) ||
        !ai_door_los(sim, o_eye_d, d_tgt, (int)di))
      continue;

    if (ocmd == SWAT3_ORDER_STACK) {
      if (!(sim->cmd_state.team_flags[tidx] & 1u)) {
        sim->cmd_state.team_flags[tidx] |= 1u;
        swat3_sim_push_radio(sim, tidx ? "Blue Team: Stacked on door." : "Red Team: Stacked on door.");
      }
      return;
    }
    if (ocmd == SWAT3_ORDER_TRY_DOOR) {
      if (!(sim->cmd_state.team_flags[tidx] & 1u)) {
        sim->cmd_state.team_flags[tidx] |= 1u;
        swat3_sim_push_radio(sim, d_door->locked ? "Element: Door is locked."
                                                 : "Element: Door is unlocked.");
      }
      return;
    }
    if (ocmd == SWAT3_ORDER_PICK_LOCK) {
      if (d_door->locked && !(d_door->door_flags & SWAT3_DOOR_WEDGED) &&
          off->kit.util_counts[SWAT3_UTIL_TOOLKIT] > 0u) {
        d_door->locked = 0u;
        sim->cmd_state.team_flags[tidx] |= 1u;
        swat3_sim_push_radio(sim, "Element: Lock picked - door unlocked.");
      }
      return;
    }
    if (ocmd == SWAT3_ORDER_MIRROR) {
      if (!(sim->cmd_state.team_flags[tidx] & 8u) &&
          off->kit.util_counts[SWAT3_UTIL_OPTIWAND] > 0u) {
        int armed_s = 0, unarmed_c = 0;
        for (size_t k = 0; k < sim->nnpcs; k++) {
          const struct swat3_npc *cn = &sim->npcs[k];
          if (!cn->active || cn->role == SWAT3_ROLE_OFFICER ||
              cn->state == SWAT3_NPC_INCAPACITATED || cn->state == SWAT3_NPC_CUFFED)
            continue;
          if (dist_xz(dmid, cn->pos) <= 320.0f) {
            if (cn->role == SWAT3_ROLE_SUSPECT && !cn->friendly) armed_s++;
            else unarmed_c++;
          }
        }
        sim->cmd_state.team_flags[tidx] |= 8u;
        char mbuf[96];
        snprintf(mbuf, sizeof mbuf, "Element: Mirroring - %d suspect(s), %d civilian(s).",
                 armed_s, unarmed_c);
        swat3_sim_push_radio(sim, mbuf);
      }
      return;
    }
    if (ocmd == SWAT3_ORDER_DEPLOY_C2) {
      if (!(sim->cmd_state.team_flags[tidx] & 4u) &&
          off->kit.util_counts[SWAT3_UTIL_SEMTEX] > 0u) {
        off->kit.util_counts[SWAT3_UTIL_SEMTEX]--;
        sim->cmd_state.team_flags[tidx] |= 4u;
        ai_breach_door_open(sim, d_door, dmid, 1);
      }
      return;
    }
    if (ocmd == SWAT3_ORDER_DEPLOY_SLUG) {
      if (!(sim->cmd_state.team_flags[tidx] & 4u)) {
        const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, off->kit.active_wpn);
        if (gun && gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS) {
          emit_ai_gunshot(sim, off->kit.active_wpn, off->pos);
          sim->cmd_state.team_flags[tidx] |= 4u;
          ai_breach_door_open(sim, d_door, dmid, 0);
        }
      }
      return;
    }

    const int is_breach = (ocmd == SWAT3_ORDER_BREACH_CLEAR ||
                           ocmd == SWAT3_ORDER_BREACH_BANG ||
                           ocmd == SWAT3_ORDER_BREACH_GAS);
    if (is_breach && (d_door->locked || fabsf(d_door->target_deg) < 10.0f)) {
      const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, off->kit.active_wpn);
      if (off->kit.util_counts[SWAT3_UTIL_SEMTEX] > 0u) {
        off->kit.util_counts[SWAT3_UTIL_SEMTEX]--;
        ai_breach_door_open(sim, d_door, dmid, 1);
        if (ocmd == SWAT3_ORDER_BREACH_BANG && off->kit.flashbangs > 0) {
          off->kit.flashbangs--;
          off->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)off->kit.flashbangs;
          ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 0);
        } else if (ocmd == SWAT3_ORDER_BREACH_GAS &&
                   off->kit.util_counts[SWAT3_UTIL_CSGAS] > 0u) {
          off->kit.util_counts[SWAT3_UTIL_CSGAS]--;
          ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 1);
        }
        return;
      } else if (gun && gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS) {
        emit_ai_gunshot(sim, off->kit.active_wpn, off->pos);
        ai_breach_door_open(sim, d_door, dmid, 0);
        if (ocmd == SWAT3_ORDER_BREACH_BANG && off->kit.flashbangs > 0) {
          off->kit.flashbangs--;
          off->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)off->kit.flashbangs;
          ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 0);
        } else if (ocmd == SWAT3_ORDER_BREACH_GAS &&
                   off->kit.util_counts[SWAT3_UTIL_CSGAS] > 0u) {
          off->kit.util_counts[SWAT3_UTIL_CSGAS]--;
          ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 1);
        }
        return;
      }
    }

    if (d_door->locked || (d_door->door_flags & SWAT3_DOOR_WEDGED)) {
      d_door->bang_pending = 0;
      if (!(sim->cmd_state.team_flags[tidx] & 2u)) {
        sim->cmd_state.team_flags[tidx] |= 2u;
        swat3_sim_push_radio(sim, (d_door->door_flags & SWAT3_DOOR_WEDGED)
                                  ? "Element: Door is wedged shut."
                                  : "Element: Door is locked.");
      }
      continue;
    }
    const int use_bang = (ocmd == SWAT3_ORDER_BANG_CLEAR || ocmd == SWAT3_ORDER_BREACH_BANG);
    const int use_gas = (ocmd == SWAT3_ORDER_GAS_CLEAR || ocmd == SWAT3_ORDER_BREACH_GAS);
    if (fabsf(d_door->max_deg) >= 10.0f && fabsf(d_door->target_deg) < 10.0f) {
      d_door->target_deg = d_door->max_deg;
      if (order_is_active_clear(ocmd))
        sim->cmd_state.team_flags[tidx] &= (uint8_t)~2u;
      if (use_bang || use_gas)
        d_door->bang_pending = (uint8_t)(use_gas ? 2u : 1u);
    }
    float req_deg = fminf(60.0f, fabsf(d_door->max_deg) * 0.8f);
    if ((use_bang || use_gas) && d_door->bang_pending &&
        fabsf(d_door->open_deg) >= req_deg) {
      uint8_t ptype = d_door->bang_pending;
      d_door->bang_pending = 0u;
      if (ptype == 2u && off->kit.util_counts[SWAT3_UTIL_CSGAS] > 0u) {
        off->kit.util_counts[SWAT3_UTIL_CSGAS]--;
        ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 1);
      } else if (ptype == 1u && off->kit.flashbangs > 0) {
        off->kit.flashbangs--;
        off->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)off->kit.flashbangs;
        ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 0);
      }
    }
  }
}

static int ai_find_unsecured_drop(const struct swat3_sim *sim, struct swat3_vec3 pos,
                                  float max_dist)
{
  int best = -1;
  float best_d2 = max_dist * max_dist;
  struct swat3_vec3 eye = { pos.x, pos.y + 44.0f, pos.z };
  for (size_t i = 0; i < sim->ndrops; i++) {
    const struct swat3_dropped_evidence *dr = &sim->drops[i];
    if (!dr->active || dr->secured ||
        !swat3_weapon_get(&sim->weapons, (swat3_weapon_id)dr->wpn) ||
        fabsf(dr->pos.y - pos.y) > 64.0f)
      continue;
    float dx = dr->pos.x - pos.x, dz = dr->pos.z - pos.z;
    float d2 = dx * dx + dz * dz;
    if (d2 < best_d2 &&
        ai_door_los(sim, eye, (struct swat3_vec3){ dr->pos.x, dr->pos.y + 12.0f, dr->pos.z }, -1)) {
      best_d2 = d2;
      best = (int)i;
    }
  }
  return best;
}

static int ai_is_held_hostage(const struct swat3_sim *sim, size_t contact_idx)
{
  for (size_t k = 0; k < sim->nnpcs; k++) {
    if (k == contact_idx)
      continue;
    const struct swat3_npc *s = &sim->npcs[k];
    if (!s->active || s->role != SWAT3_ROLE_SUSPECT || s->friendly ||
        !s->armed || s->stun_sec > 0.0f || s->inj.gas_ticks > 0 ||
        s->state == SWAT3_NPC_CUFFED || s->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (s->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER &&
        s->ai_target_p1 == (uint8_t)(contact_idx + 1u))
      return 1;
  }
  return 0;
}

static int ai_find_grab_hostage(const struct swat3_sim *sim, size_t shooter_idx,
                                struct swat3_vec3 pos)
{
  int best = -1;
  float best_d2 = 140.0f * 140.0f;
  struct swat3_vec3 s_eye = { pos.x, pos.y + 52.0f, pos.z };
  for (size_t k = 0; k < sim->nnpcs; k++) {
    if (k == shooter_idx)
      continue;
    const struct swat3_npc *h = &sim->npcs[k];
    if (!h->active || !swat3_role_is_noncombatant(h->role) ||
        h->state == SWAT3_NPC_CUFFED || h->state == SWAT3_NPC_INCAPACITATED ||
        h->ai_mode == SWAT3_AI_MODE_HIDING || ai_is_held_hostage(sim, k))
      continue;
    if (fabsf(h->pos.y - pos.y) > 64.0f)
      continue;
    float dx = h->pos.x - pos.x, dz = h->pos.z - pos.z;
    float d2 = dx * dx + dz * dz;
    if (d2 < best_d2 &&
        ai_door_los(sim, s_eye, (struct swat3_vec3){ h->pos.x, h->pos.y + 44.0f, h->pos.z }, -1)) {
      best_d2 = d2;
      best = (int)k;
    }
  }
  return best;
}

static int ai_nearest_swat_pos(const struct swat3_sim *sim, struct swat3_vec3 ref,
                               struct swat3_vec3 *out_pos, float *out_dist)
{
  int found = 0;
  float best_d = 1e9f;
  struct swat3_vec3 best_pos = ref;
  const int tdm = sim->mp.active_slots > 0u &&
                  sim->mp.gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH;
  if (sim->player.health > 0 && (!tdm || sim->mp.slots[0].team == 0u)) {
    float d = dist_xz(ref, sim->player.pos);
    best_d = d;
    best_pos = sim->player.pos;
    found = 1;
  }
  for (size_t k = 0; k < sim->nnpcs; k++) {
    const struct swat3_npc *o = &sim->npcs[k];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED || o->health <= 0 ||
        (tdm && !o->friendly))
      continue;
    float d = dist_xz(ref, o->pos);
    if (d < best_d) {
      best_d = d;
      best_pos = o->pos;
      found = 1;
    }
  }
  if (out_pos) *out_pos = best_pos;
  if (out_dist) *out_dist = best_d;
  return found;
}

static int ai_watched_by_swat(const struct swat3_sim *sim, const struct swat3_npc *n)
{
  struct swat3_vec3 n_eye = { n->pos.x, n->pos.y + 44.0f, n->pos.z };
  if (sim->player.health > 0 && fabsf(sim->player.pos.y - n->pos.y) <= 72.0f) {
    float dx = n->pos.x - sim->player.pos.x, dz = n->pos.z - sim->player.pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    if (d <= 180.0f) {
      float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
      float dot = (d > 1.0f) ? (dx * fx + dz * fz) / d : 1.0f;
      struct swat3_vec3 p_eye = {
        sim->player.pos.x,
        sim->player.pos.y + (sim->player.crouched ? 38.0f : 58.0f),
        sim->player.pos.z
      };
      if (dot >= 0.45f && ai_door_los(sim, p_eye, n_eye, -1))
        return 1;
    }
  }
  for (size_t k = 0; k < sim->nnpcs; k++) {
    const struct swat3_npc *o = &sim->npcs[k];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED || o->health <= 0 ||
        fabsf(o->pos.y - n->pos.y) > 72.0f)
      continue;
    float dx = n->pos.x - o->pos.x, dz = n->pos.z - o->pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    if (d <= 180.0f) {
      float fx = cosf(o->yaw_rad), fz = sinf(o->yaw_rad);
      float dot = (d > 1.0f) ? (dx * fx + dz * fz) / d : 1.0f;
      if (dot >= 0.45f && ai_door_los(sim, swat3_sim_officer_eye(o), n_eye, -1))
        return 1;
    }
  }
  return 0;
}

static int ai_walk_away(struct swat3_sim *sim, struct swat3_npc *n,
                        struct swat3_vec3 threat_pos, float speed)
{
  if (n->inj.leg_injury > 0)
    speed *= 1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f);
  float cur_threat_d = dist_xz(n->pos, threat_pos);
  float dx = n->pos.x - threat_pos.x;
  float dz = n->pos.z - threat_pos.z;
  float len = sqrtf(dx * dx + dz * dz);
  float ux = (len > 1.0f) ? (dx / len) : cosf(n->yaw_rad);
  float uz = (len > 1.0f) ? (dz / len) : sinf(n->yaw_rad);
  float best_door_score = 1e9f;
  float best_dx = 0.0f, best_dz = 0.0f;
  int have_door = 0;
  for (size_t di = 0; di < sim->ndoors; di++) {
    struct swat3_door *ud = &sim->doors[di];
    if (swat3_door_is_deleted(ud) || swat3_door_is_trigger_only(ud) ||
        ud->locked || (ud->door_flags & SWAT3_DOOR_WEDGED))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, ud);
    if (fabsf(dmid.y - n->pos.y) > 72.f)
      continue;
    float d_me = dist_xz(n->pos, dmid);
    if (d_me <= 64.f && fabsf(ud->max_deg) >= 10.f && fabsf(ud->target_deg) < 10.f)
      ud->target_deg = ud->max_deg;
    if (d_me > 24.0f && d_me <= 260.0f &&
        dist_xz(dmid, threat_pos) > cur_threat_d + 16.0f &&
        d_me < best_door_score) {
      best_door_score = d_me;
      best_dx = (dmid.x - n->pos.x) / d_me;
      best_dz = (dmid.z - n->pos.z) / d_me;
      have_door = 1;
    }
  }
  if (have_door) {
    float bx = ux * 0.45f + best_dx * 0.55f;
    float bz = uz * 0.45f + best_dz * 0.55f;
    float bl = sqrtf(bx * bx + bz * bz);
    if (bl > 1e-4f) {
      ux = bx / bl;
      uz = bz / bl;
    }
  }
  static const float k_esc[11] = {
    0.0f, 0.383972f, -0.383972f, 0.785398f, -0.785398f,
    1.25664f, -1.25664f, 1.74533f, -1.74533f, 2.35619f, -2.35619f
  };
  const float max_down = (n->role == SWAT3_ROLE_OFFICER) ? 18.0f : 36.0f;
  for (int t = 0; t < 11; t++) {
    float c = cosf(k_esc[t]), s = sinf(k_esc[t]);
    float rx = ux * c - uz * s;
    float rz = ux * s + uz * c;
    if (swat3_sim_walk_ai(sim, &n->pos, rx * speed, rz * speed, max_down)) {
      ai_turn_toward_yaw(n, direction_angle(rz, rx), 0.72f);
      if (n->role == SWAT3_ROLE_SUSPECT && !n->friendly) {
        for (size_t k = 0; k < sim->nnpcs; k++) {
          struct swat3_npc *ally = &sim->npcs[k];
          if (ally == n || !ally->active || ally->role != SWAT3_ROLE_SUSPECT ||
              ally->friendly || ally->state >= SWAT3_NPC_SURRENDERING || !ally->armed)
            continue;
          if (fabsf(ally->pos.y - n->pos.y) <= 72.f &&
              dist_xz(n->pos, ally->pos) <= 180.0f) {
            if (ally->state < SWAT3_NPC_ALERTED)
              ally->state = SWAT3_NPC_ALERTED;
            sim->npc_alert_pos[k] = threat_pos;
            sim->npc_has_alert[k] = 1u;
          }
        }
      }
      return 1;
    }
  }
  return 0;
}

static float ai_suspect_shot_spread(const struct swat3_sim *sim, const struct swat3_npc *n,
                                    const struct swat3_weapon *sgun, uint8_t burst_idx)
{
  if (sgun && (sgun->zoom >= 2.0f || ai_icontains(sgun->key, "win70")))
    return 0.002f;
  const int diff_on = swat3_sim_difficulty_active(sim);
  const int diff = swat3_sim_get_difficulty(sim);
  float diff_mul = !diff_on ? 1.0f
                 : (diff == 0) ? 1.45f : (diff == 1) ? 1.0f : (diff == 2) ? 0.72f : 0.55f;
  int marks = 5;
  if (n->char_id[0]) {
    int ci = swat3_roster_find_char(&sim->roster, n->char_id);
    if (ci >= 0) {
      int mmod = !diff_on ? 0
               : (diff == 0) ? sim->ballistics.cfg.easy_suspect_mark_mod
               : (diff >= 2) ? sim->ballistics.cfg.hard_suspect_mark_mod : 0;
      marks = (int)sim->roster.chars[ci].marksmanship + mmod;
      if (marks < 0) marks = 0;
      else if (marks > 10) marks = 10;
    }
  }
  float base = 0.048f - 0.0032f * (float)marks;
  float spread = base * diff_mul * (n->crouched ? 0.75f : 1.0f) *
                 (1.0f + 0.006f * (float)n->inj.arm_injury);
  if (burst_idx > 0u)
    spread += 0.006f * (float)burst_idx;
  return spread;
}

static int ai_friendly_suspect_blocking(const struct swat3_sim *sim, size_t self_idx,
                                        struct swat3_vec3 n_eye, struct swat3_vec3 tgt_eye)
{
  for (size_t m = 0; m < sim->nnpcs; m++) {
    if (m == self_idx)
      continue;
    const struct swat3_npc *ally = &sim->npcs[m];
    if (!ally->active || ally->role != SWAT3_ROLE_SUSPECT || ally->friendly ||
        ally->state >= SWAT3_NPC_SURRENDERING || !ally->armed)
      continue;
    if (ai_seg_hits_cylinder(n_eye, tgt_eye, ally->pos))
      return 1;
  }
  return 0;
}

static float ai_suspect_pick_patrol_yaw(const struct swat3_sim *sim, const struct swat3_npc *n,
                                        size_t idx, float speed)
{
  static const float k_turn[8] = {
    0.785398f, -0.785398f, 1.570796f, -1.570796f,
    2.356194f, -2.356194f, 3.141593f, 0.0f
  };
  float coord_sum = n->pos.x + n->pos.z;
  uint32_t coord_hash = 0u;
  if (isfinite(coord_sum)) {
    float f = floorf(coord_sum);
    if (f < -2147483520.0f) f = -2147483520.0f;
    else if (f > 2147483520.0f) f = 2147483520.0f;
    coord_hash = (uint32_t)(int32_t)f;
  }
  uint32_t h = ai_hash_u32((uint32_t)sim->tick, (uint32_t)idx, coord_hash);
  int flip = (h & 1u) ? -1 : 1;
  float best_yaw = n->yaw_rad + 1.570796f * (float)flip;
  float best_score = -1e9f;
  struct swat3_vec3 dm = n->pos;
  int have_door = ai_nearest_doorway_pos(sim, n->pos, 260.0f, &dm);
  float door_ux = 0.0f, door_uz = 0.0f;
  if (have_door) {
    float dl = dist_xz(n->pos, dm);
    if (dl > 1.0f) {
      door_ux = (dm.x - n->pos.x) / dl;
      door_uz = (dm.z - n->pos.z) / dl;
    } else {
      have_door = 0;
    }
  }
  for (int t = 0; t < 8; t++) {
    float cand = n->yaw_rad + k_turn[t] * (float)flip;
    float ux = cosf(cand), uz = sinf(cand);
    struct swat3_vec3 probe = n->pos;
    if (!swat3_sim_walk_ai(sim, &probe, ux * (speed * 8.0f), uz * (speed * 8.0f), 36.0f))
      continue;
    float sc = (t == 7) ? -0.35f : 1.0f;
    if (have_door)
      sc += 0.65f * (ux * door_ux + uz * door_uz);
    if (sc > best_score) {
      best_score = sc;
      best_yaw = cand;
    }
  }
  return direction_angle(sinf(best_yaw), cosf(best_yaw));
}

static int ai_suspect_react_ticks(const struct swat3_sim *sim, const struct swat3_npc *n,
                                  float dist, int just_unhid)
{
  int diff = swat3_sim_get_difficulty(sim);
  float sec = sim->ballistics.cfg.suspect_fire_delay[diff <= 2 ? diff : 2];
  if (sec <= 0.05f)
    sec = (diff == 0) ? 2.5f : (diff == 1) ? 1.0f : 0.5f;
  if (diff >= 3)
    sec *= 0.70f;
  float r_short = sim->ballistics.cfg.suspect_react_range_short;
  float r_med = sim->ballistics.cfg.suspect_react_range_med;
  if (r_short <= 10.f) r_short = 250.f;
  if (r_med <= r_short) r_med = 750.f;
  if (dist > r_med)
    sec *= 1.50f;
  else if (dist > r_short)
    sec *= 1.25f;
  if (n->ai_mode == SWAT3_AI_MODE_BARRICADED)
    sec *= 0.65f;
  if (just_unhid)
    sec += 0.35f;
  long ticks = lroundf(sec * 30.0f);
  if (ticks < 6) ticks = 6;
  else if (ticks > 150) ticks = 150;
  return (int)ticks;
}

static int ai_suspect_fire_cooldown(const struct swat3_sim *sim, const struct swat3_npc *n,
                                    const struct swat3_weapon *sgun)
{
  if (!swat3_sim_difficulty_active(sim))
    return 35 + (35 * (int)n->inj.arm_injury * 60) / 10000;
  int diff = swat3_sim_get_difficulty(sim);
  float mult = sim->ballistics.cfg.fire_delay_mult[diff <= 2 ? diff : 2];
  if (mult <= 0.1f)
    mult = (diff == 0) ? 5.0f : (diff == 1) ? 2.0f : 1.0f;
  if (diff >= 3)
    mult *= 0.85f;
  float fd = (sgun && sgun->fire_delay > 0.05f) ? sgun->fire_delay : 0.40f;
  if (fd < 0.15f) fd = 0.15f;
  else if (fd > 1.50f) fd = 1.50f;
  int marks = 5;
  if (n->char_id[0]) {
    int ci = swat3_roster_find_char(&sim->roster, n->char_id);
    if (ci >= 0) {
      int mmod = (diff == 0) ? sim->ballistics.cfg.easy_suspect_mark_mod
               : (diff >= 2) ? sim->ballistics.cfg.hard_suspect_mark_mod : 0;
      marks = (int)sim->roster.chars[ci].marksmanship + mmod;
      if (marks < 0) marks = 0; else if (marks > 10) marks = 10;
    }
  }
  float mscale = 1.25f - 0.04f * (float)marks;
  long base_cd = lroundf(fd * mult * mscale * 30.0f);
  if (base_cd < 12) base_cd = 12;
  else if (base_cd > 180) base_cd = 180;
  return (int)(base_cd + (base_cd * (long)n->inj.arm_injury * 60L) / 10000L);
}

static const char *officer_callsign(int eff_slot)
{
  static const char *const k_names[5] = {
    "Element", "Red 1", "Red 2", "Blue 1", "Blue 2"
  };
  return (eff_slot >= 1 && eff_slot <= 4) ? k_names[eff_slot] : "Element";
}

static int officer_overlaps_peer(const struct swat3_sim *sim, size_t self_idx,
                                 struct swat3_vec3 pos, float min_dist)
{
  const float min_d2 = min_dist * min_dist;
  for (size_t k = 0; k < sim->nnpcs; k++) {
    if (k == self_idx)
      continue;
    const struct swat3_npc *o = &sim->npcs[k];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED || fabsf(o->pos.y - pos.y) > 36.0f)
      continue;
    float dx = pos.x - o->pos.x, dz = pos.z - o->pos.z;
    if (dx * dx + dz * dz < min_d2)
      return 1;
  }
  return 0;
}

static void ai_apply_officer_separation(struct swat3_sim *sim, size_t self_idx,
                                        struct swat3_npc *off, int officer_slot)
{
  float rx = 0.0f, rz = 0.0f;
  for (size_t k = 0; k < sim->nnpcs; k++) {
    if (k == self_idx)
      continue;
    const struct swat3_npc *o = &sim->npcs[k];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED || fabsf(o->pos.y - off->pos.y) > 36.0f)
      continue;
    float dx = off->pos.x - o->pos.x, dz = off->pos.z - o->pos.z;
    float d = hypotf(dx, dz);
    if (d >= 27.0f)
      continue;
    if (d < 1.0f) {
      float a = (float)(officer_slot + 1) * 1.5707963f + 0.35f;
      rx += cosf(a) * 1.6f;
      rz += sinf(a) * 1.6f;
    } else {
      float push = (27.0f - d) * 0.10f;
      if (push > 1.6f) push = 1.6f;
      rx += (dx / d) * push;
      rz += (dz / d) * push;
    }
  }
  float rl = hypotf(rx, rz);
  if (rl > 0.20f) {
    if (rl > 1.8f) { rx = (rx / rl) * 1.8f; rz = (rz / rl) * 1.8f; }
    (void)swat3_sim_walk_ai(sim, &off->pos, rx, rz, 18.0f);
  }
}

static int ai_sa_sound_bearing(const struct swat3_sim *sim, struct swat3_vec3 listener,
                               float *out_yaw)
{
  float best_db = -1e9f;
  struct swat3_vec3 best_dir = {0};
  int found = 0;

  for (size_t k = 0; k < sim->nnpcs; k++) {
    const struct swat3_npc *c = &sim->npcs[k];
    if (!c->active || c->role == SWAT3_ROLE_OFFICER ||
        c->state == SWAT3_NPC_CUFFED || c->state == SWAT3_NPC_INCAPACITATED ||
        c->state == SWAT3_NPC_SURRENDERING)
      continue;
    enum swat3_sa_event_kind ek;
    if (c->state == SWAT3_NPC_ENGAGING && c->fire_cooldown > 0)
      ek = SWAT3_SA_GUNSHOT_UNSUPPRESSED;
    else if (c->ai_mode == SWAT3_AI_MODE_FLEEING || c->ai_mode == SWAT3_AI_MODE_REARMING)
      ek = SWAT3_SA_FOOTSTEP_RUN;
    else if (c->state == SWAT3_NPC_PATROL ||
             (c->state == SWAT3_NPC_ALERTED &&
              (c->starting_mode == 2u || c->starting_mode == 3u)))
      ek = SWAT3_SA_FOOTSTEP_STEALTH;
    else
      continue;
    struct swat3_sa_hearing h;
    swat3_sa_propagate(&sim->sa, ek, c->pos, listener, 0, &h);
    if (h.heard && h.perceived_db > best_db &&
        fabsf(h.arrival_dir.x) + fabsf(h.arrival_dir.z) > 0.01f) {
      best_db = h.perceived_db;
      best_dir = h.arrival_dir;
      found = 1;
    }
  }

  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d))
      continue;
    if (fabsf(d->open_deg - d->target_deg) <= 1.5f)
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, d);
    struct swat3_sa_hearing h;
    swat3_sa_propagate(&sim->sa, SWAT3_SA_DOOR, dmid, listener, 0, &h);
    if (h.heard && h.perceived_db > best_db &&
        fabsf(h.arrival_dir.x) + fabsf(h.arrival_dir.z) > 0.01f) {
      best_db = h.perceived_db;
      best_dir = h.arrival_dir;
      found = 1;
    }
  }

  if (found && out_yaw)
    *out_yaw = direction_angle(best_dir.z, best_dir.x);
  return found;
}

static void ai_orient_officer_sector(const struct swat3_sim *sim, struct swat3_npc *off,
                                     int officer_slot, enum swat3_tac_order ocmd,
                                     int hint_door)
{
  if (ocmd == SWAT3_ORDER_COVER_HOLD)
    return;

  float snd_yaw = 0.0f;
  if (ai_sa_sound_bearing(sim, off->pos, &snd_yaw)) {
    ai_turn_toward_yaw(off, snd_yaw, 0.75f);
    off->pitch_rad = 0.0f;
    return;
  }

  struct swat3_vec3 o_eye = { off->pos.x, off->pos.y + 56.0f, off->pos.z };
  if (order_is_door_tactic(ocmd) && ai_valid_door_idx(sim, hint_door)) {
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, &sim->doors[hint_door]);
    if (officer_slot == 3) {
      /* Blue 2 covers rear security opposite the threshold when stacked */
      if (dist_xz(off->pos, dmid) > 2.0f)
        ai_turn_toward_yaw(off, direction_angle(off->pos.z - dmid.z, off->pos.x - dmid.x), 0.24f);
    } else if (dist_xz(off->pos, dmid) > 2.0f) {
      ai_turn_toward_yaw(off, direction_angle(dmid.z - off->pos.z, dmid.x - off->pos.x), 0.24f);
    }
    return;
  }

  /* Blue 2 (slot 3) watches rear security ("our six") along the squad trail */
  if (officer_slot == 3) {
    float rx = off->pos.x - sim->player.pos.x;
    float rz = off->pos.z - sim->player.pos.z;
    if (hypotf(rx, rz) > 6.0f)
      ai_turn_toward_yaw(off, direction_angle(rz, rx), 0.24f);
    else
      ai_turn_toward_yaw(off, sim->player.yaw_rad + 3.14159265f, 0.24f);
    return;
  }

  /* Red 1, Red 2, Blue 1 cover nearby doorways/portals in LOS via sim->sa / doors */
  int best_rank = (officer_slot == 1) ? 1 : 0;
  float d0 = 260.0f, d1 = 260.0f;
  struct swat3_vec3 p0 = {0}, p1 = {0};
  int nfound = 0;
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d) ||
        fabsf(d->hinge.y - off->pos.y) > 72.0f)
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, d);
    float dd = dist_xz(off->pos, dmid);
    if (dd < 14.0f || dd > 240.0f)
      continue;
    if (!ai_door_los(sim, o_eye, (struct swat3_vec3){ dmid.x, dmid.y + 44.0f, dmid.z }, (int)di))
      continue;
    if (dd < d0) {
      d1 = d0; p1 = p0;
      d0 = dd; p0 = dmid;
      nfound++;
    } else if (dd < d1) {
      d1 = dd; p1 = dmid;
      nfound++;
    }
  }
  if (nfound > 0) {
    struct swat3_vec3 pick = (best_rank == 1 && nfound >= 2) ? p1 : p0;
    ai_turn_toward_yaw(off, direction_angle(pick.z - off->pos.z, pick.x - off->pos.x), 0.24f);
  } else {
    ai_turn_toward_yaw(off, sim->player.yaw_rad, 0.24f);
  }
}

static int ai_seg_walkable_clear(const struct swat3_sim *sim,
                                  struct swat3_vec3 a, struct swat3_vec3 b,
                                  int ignore_door)
{
  float dx = b.x - a.x, dz = b.z - a.z, dist = hypotf(dx, dz);
  if (!isfinite(a.x) || !isfinite(a.y) || !isfinite(a.z) ||
      !isfinite(b.x) || !isfinite(b.y) || !isfinite(b.z) ||
      !isfinite(dx) || !isfinite(dz) || !isfinite(dist) ||
      dist > 4096.0f || fabsf(b.y - a.y) > 96.0f ||
      !swat3_sim_segment_has_floor(sim, a, b, 36.0f))
    return 0;
  int steps = dist > 1.0f ? (int)ceilf(dist / 16.0f) : 1;
  if (steps < 1) steps = 1;
  struct swat3_vec3 cur = a;
  for (int s = 1; s <= steps; s++) {
    float t = (float)s / (float)steps;
    float nx = a.x + dx * t, nz = a.z + dz * t;
    struct swat3_vec3 prev = cur;
    if (!swat3_sim_walk_ai(sim, &cur, nx - cur.x, nz - cur.z, 36.0f) ||
        ai_crosses_locked_door(sim, prev, cur) ||
        swat3_sim_segment_blocked_by_wall(sim, prev, cur))
      return 0;
    float sdx = cur.x - prev.x, sdy = cur.y - prev.y, sdz = cur.z - prev.z;
    struct swat3_vec3 d0 = {
        s > 1 ? prev.x - sdx * 0.05f : prev.x,
        (s > 1 ? prev.y - sdy * 0.05f : prev.y) + 52.f,
        s > 1 ? prev.z - sdz * 0.05f : prev.z,
    };
    struct swat3_vec3 d1 = {
        s < steps ? cur.x + sdx * 0.05f : cur.x,
        (s < steps ? cur.y + sdy * 0.05f : cur.y) + 52.f,
        s < steps ? cur.z + sdz * 0.05f : cur.z,
    };
    if (!ai_door_los(sim, d0, d1, ignore_door))
      return 0;
  }
  return fabsf(b.y - cur.y) <= 15.0f;
}

static int ai_door_open_for_route(const struct swat3_door *dd)
{
  return !swat3_door_is_deleted(dd) && !swat3_door_is_trigger_only(dd) &&
         !dd->locked && !(dd->door_flags & SWAT3_DOOR_WEDGED) &&
         (fabsf(dd->max_deg) < 10.f ||
          fabsf(dd->open_deg) >= fminf(25.f, 0.5f * fabsf(dd->max_deg)));
}

struct ai_route_cache {
  struct swat3_vec3 from;
  uint8_t has_from;
  uint8_t csr_ready;
  uint8_t dead_cell[SWAT3_SA_MAX_CELLS];
  uint16_t cell_head[SWAT3_SA_MAX_CELLS + 1];
  uint16_t adj_portal[2 * SWAT3_SA_MAX_PORTALS];
  uint8_t adj_dir[2 * SWAT3_SA_MAX_PORTALS];
};

static void ai_route_csr_build(const struct swat3_sim *sim,
                               uint16_t cell_head[SWAT3_SA_MAX_CELLS + 1],
                               uint16_t adj_portal[2 * SWAT3_SA_MAX_PORTALS],
                               uint8_t adj_dir[2 * SWAT3_SA_MAX_PORTALS])
{
  const int nc = sim->sa.ncells;
  for (int c = 0; c <= nc; c++)
    cell_head[c] = 0u;
  for (int pi = 0; pi < sim->sa.nportals; pi++) {
    const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
    if (pr->cell_a >= 0 && pr->cell_a < nc)
      cell_head[pr->cell_a + 1]++;
    if (pr->cell_b >= 0 && pr->cell_b < nc)
      cell_head[pr->cell_b + 1]++;
  }
  for (int c = 1; c <= nc; c++)
    cell_head[c] = (uint16_t)(cell_head[c] + cell_head[c - 1]);
  uint16_t fill[SWAT3_SA_MAX_CELLS];
  for (int c = 0; c < nc; c++)
    fill[c] = cell_head[c];
  for (int pi = 0; pi < sim->sa.nportals; pi++) {
    const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
    if (pr->cell_a >= 0 && pr->cell_a < nc) {
      uint16_t idx = fill[pr->cell_a]++;
      adj_portal[idx] = (uint16_t)pi;
      adj_dir[idx] = 0u;
    }
    if (pr->cell_b >= 0 && pr->cell_b < nc) {
      uint16_t idx = fill[pr->cell_b]++;
      adj_portal[idx] = (uint16_t)pi;
      adj_dir[idx] = 1u;
    }
  }
}

static int ai_has_walkable_route_cached(const struct swat3_sim *sim,
                                        struct swat3_vec3 from, struct swat3_vec3 to,
                                        struct ai_route_cache *cache)
{
  if (ai_seg_walkable_clear(sim, from, to, -1))
    return 1;
  struct swat3_vec3 pivots[8] = {
    {from.x, from.y, to.z}, {to.x, from.y, from.z}
  };
  int npivots = 2;
  const float distance = dist_xz(from, to);
  if (distance > 24.f) {
    const float px = -(to.z - from.z) / distance;
    const float pz = (to.x - from.x) / distance;
    const float offsets[3] = {48.f, 96.f, 148.f};
    for (int k = 0; k < 3; k++) {
      for (int side = -1; side <= 1; side += 2) {
        pivots[npivots++] = (struct swat3_vec3){
          (from.x + to.x) * .5f + side * px * offsets[k], from.y,
          (from.z + to.z) * .5f + side * pz * offsets[k]};
      }
    }
  }
  for (int k = 0; k < npivots; k++) {
    struct swat3_vec3 piv = pivots[k];
    if (swat3_sim_walk_ai(sim, &piv, 0.f, 0.f, 36.f) &&
        ai_seg_walkable_clear(sim, from, piv, -1) &&
        ai_seg_walkable_clear(sim, piv, to, -1))
      return 1;
  }
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *dd = &sim->doors[di];
    if (!ai_door_open_for_route(dd))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, dd);
    if (fabsf(dmid.y - from.y) > 72.f || dist_xz(from, dmid) > 700.f)
      continue;
    float vx = dd->latch.x - dd->hinge.x, vz = dd->latch.z - dd->hinge.z;
    float vl = hypotf(vx, vz);
    if (vl < 8.f)
      continue;
    float nx = -vz / vl, nz = vx / vl;
    float side = (from.x - dmid.x) * nx + (from.z - dmid.z) * nz;
    float sgn = side >= 0.f ? 1.f : -1.f;
    struct swat3_vec3 near_pt = {dmid.x + nx * sgn * 24.f, dmid.y, dmid.z + nz * sgn * 24.f};
    struct swat3_vec3 far_pt = {dmid.x - nx * sgn * 24.f, dmid.y, dmid.z - nz * sgn * 24.f};
    if (swat3_sim_walk_ai(sim, &near_pt, 0.f, 0.f, 36.f) &&
        swat3_sim_walk_ai(sim, &far_pt, 0.f, 0.f, 36.f) &&
        ai_seg_walkable_clear(sim, from, near_pt, -1) &&
        ai_seg_walkable_clear(sim, near_pt, far_pt, -1) &&
        ai_seg_walkable_clear(sim, far_pt, to, -1))
      return 1;
  }
  if (sim->sa.ncells > 1 && sim->sa.ncells <= SWAT3_SA_MAX_CELLS &&
      sim->sa.nportals > 0 && sim->sa.nportals <= SWAT3_SA_MAX_PORTALS) {
    const int nc = sim->sa.ncells;
    int c_from = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){from.x, from.y + 38.f, from.z});
    int c_to = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){to.x, to.y + 38.f, to.z});
    if (c_from >= 0 && c_from < nc && c_to >= 0 && c_to < nc &&
        !(cache && cache->has_from &&
          cache->from.x == from.x && cache->from.y == from.y && cache->from.z == from.z &&
          cache->dead_cell[c_to])) {
      uint16_t local_head[SWAT3_SA_MAX_CELLS + 1];
      uint16_t local_portal[2 * SWAT3_SA_MAX_PORTALS];
      uint8_t local_dir[2 * SWAT3_SA_MAX_PORTALS];
      const uint16_t *cell_head;
      const uint16_t *adj_portal;
      const uint8_t *adj_dir;
      if (cache) {
        if (!cache->csr_ready) {
          ai_route_csr_build(sim, cache->cell_head, cache->adj_portal, cache->adj_dir);
          cache->csr_ready = 1u;
        }
        cell_head = cache->cell_head;
        adj_portal = cache->adj_portal;
        adj_dir = cache->adj_dir;
      } else {
        ai_route_csr_build(sim, local_head, local_portal, local_dir);
        cell_head = local_head;
        adj_portal = local_portal;
        adj_dir = local_dir;
      }
      struct { int cell; struct swat3_vec3 ref; } queue[SWAT3_SA_ROUTE_STATES] = {
        {c_from, from}
      };
      uint8_t seen_dir[2 * SWAT3_SA_MAX_PORTALS] = {0};
      uint8_t cell_reached[SWAT3_SA_MAX_CELLS] = {0};
      cell_reached[c_from] = 1u;
      int queue_overflow = 0;
      int head = 0, tail = 1;
      while (head < tail) {
        int u = queue[head].cell;
        struct swat3_vec3 u_ref = queue[head++].ref;
        for (uint16_t ei = cell_head[u]; ei < cell_head[u + 1]; ei++) {
          int pi = (int)adj_portal[ei];
          int dir = (int)adj_dir[ei];
          if (seen_dir[pi * 2 + dir] == 3u)
            continue;
          const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
          int v = dir == 0 ? pr->cell_b : pr->cell_a;
          if (v < 0 || v >= nc)
            continue;
          struct swat3_vec3 ppos = sa_portal_floor_pos(sim, pr, u_ref.y);
          if (fabsf(ppos.y - u_ref.y) > 96.f)
            continue;
          uint8_t mask = 3u;
          struct swat3_vec3 next_ref;
          const struct swat3_door *dd =
              (pr->door_idx >= 0 && (size_t)pr->door_idx < sim->ndoors)
                  ? &sim->doors[pr->door_idx] : NULL;
          if (dd && !swat3_door_is_deleted(dd) && !swat3_door_is_trigger_only(dd)) {
            if (!ai_door_open_for_route(dd))
              continue;
            float vx = dd->latch.x - dd->hinge.x, vz = dd->latch.z - dd->hinge.z;
            float vl = hypotf(vx, vz);
            if (vl < 8.f)
              continue;
            struct swat3_vec3 dmid = swat3_door_midpoint(sim, dd);
            float nx = -vz / vl, nz = vx / vl;
            float sgn = ((u_ref.x - dmid.x) * nx + (u_ref.z - dmid.z) * nz) >= 0.f
                        ? 1.f : -1.f;
            mask = (sgn > 0.f) ? 1u : 2u;
            if (seen_dir[pi * 2 + dir] & mask)
              continue;
            struct swat3_vec3 near_pt = {
              dmid.x + nx * sgn * 24.f, dmid.y, dmid.z + nz * sgn * 24.f};
            struct swat3_vec3 far_pt = {
              dmid.x - nx * sgn * 24.f, dmid.y, dmid.z - nz * sgn * 24.f};
            if (!swat3_sim_walk_ai(sim, &near_pt, 0.f, 0.f, 36.f) ||
                !swat3_sim_walk_ai(sim, &far_pt, 0.f, 0.f, 36.f) ||
                !ai_seg_walkable_clear(sim, u_ref, near_pt, -1) ||
                !ai_seg_walkable_clear(sim, near_pt, far_pt, -1))
              continue;
            next_ref = far_pt;
          } else {
            if (!swat3_sim_walk_ai(sim, &ppos, 0.f, 0.f, 36.f) ||
                !ai_seg_walkable_clear(sim, u_ref, ppos, -1))
              continue;
            next_ref = ppos;
          }
          seen_dir[pi * 2 + dir] |= mask;
          cell_reached[v] = 1u;
          if (v == c_to && ai_seg_walkable_clear(sim, next_ref, to, -1))
            return 1;
          if (tail < SWAT3_SA_ROUTE_STATES) {
            queue[tail].cell = v;
            queue[tail++].ref = next_ref;
          } else {
            queue_overflow = 1;
          }
        }
      }
      if (cache && !queue_overflow) {
        cache->from = from;
        cache->has_from = 1u;
        for (int c = 0; c < nc; c++)
          cache->dead_cell[c] = !cell_reached[c];
      }
    }
  }
  const size_t count = sim->squad_waypoint_count;
  const struct swat3_squad_waypoint *points = sim->squad_waypoints;
  if (count >= 2) {
    int can_reach = 0;
    for (size_t k = 0; k < count; k++) {
      if (k > 0 && can_reach &&
          (!isfinite(route_approach(sim, points[k - 1].pos, points[k].pos)) ||
           !ai_seg_walkable_clear(sim, points[k - 1].pos, points[k].pos, -1)))
        can_reach = 0;
      if (!can_reach &&
          isfinite(route_approach(sim, from, points[k].pos)) &&
          ai_seg_walkable_clear(sim, from, points[k].pos, -1))
        can_reach = 1;
      if (can_reach &&
          isfinite(route_approach(sim, points[k].pos, to)) &&
          ai_seg_walkable_clear(sim, points[k].pos, to, -1))
        return 1;
    }
    can_reach = 0;
    for (size_t k = count; k-- > 0; ) {
      if (k + 1u < count && can_reach &&
          (!isfinite(route_approach(sim, points[k + 1].pos, points[k].pos)) ||
           !ai_seg_walkable_clear(sim, points[k + 1].pos, points[k].pos, -1)))
        can_reach = 0;
      if (!can_reach &&
          isfinite(route_approach(sim, from, points[k].pos)) &&
          ai_seg_walkable_clear(sim, from, points[k].pos, -1))
        can_reach = 1;
      if (can_reach &&
          isfinite(route_approach(sim, points[k].pos, to)) &&
          ai_seg_walkable_clear(sim, points[k].pos, to, -1))
        return 1;
    }
  }
  return 0;
}

void swat3_ai_step(struct swat3_sim *sim)
{
  if (!sim)
    return;
  const float dt = 1.0f / 30.0f;

  step_ai_element_lead(sim);

  /* Record 10-David breadcrumb ring (32" spacing) so
   * separated officers on FALL_IN trace back through doorways and corners. */
  if (sim->player.health > 0) {
    if (sim->player_trail_count == 0u) {
      sim->player_trail[0] = sim->player.pos;
      sim->player_trail_head = 0u;
      sim->player_trail_count = 1u;
    } else {
      struct swat3_vec3 last_bc =
          sim->player_trail[sim->player_trail_head % SWAT3_PLAYER_TRAIL_MAX];
      if (dist_xz(sim->player.pos, last_bc) >= 32.0f ||
          fabsf(sim->player.pos.y - last_bc.y) >= 14.0f) {
        sim->player_trail_head =
            (uint8_t)((sim->player_trail_head + 1u) % SWAT3_PLAYER_TRAIL_MAX);
        sim->player_trail[sim->player_trail_head] = sim->player.pos;
        if (sim->player_trail_count < SWAT3_PLAYER_TRAIL_MAX)
          sim->player_trail_count++;
      }
    }
  }

  /* Latch the approach side of door-clearing orders on their initial tick so
   * if 10-David later follows the element through the doorway, entry goals,
   * post-entry restraint, and room-clear completion never flip sides. */
  for (int t = 0; t < 2; t++) {
    int lt_idx = 0, lt_door = -1;
    struct swat3_vec3 lt_tgt = sim->cmd_target;
    enum swat3_tac_order lt_cmd = officer_effective_order(
        sim, t == 0 ? 1 : 3, &lt_idx, &lt_tgt, &lt_door);
    if (order_is_active_clear(lt_cmd) && order_is_door_tactic(lt_cmd) &&
        !(sim->cmd_state.team_flags[t] & 4u)) {
      int eff_d = ai_resolve_order_door(sim, lt_tgt, lt_door);
      if (ai_valid_door_idx(sim, eff_d)) {
        struct swat3_vec3 dmid, fb = sim->player.pos;
        int m_ord = 0;
        for (size_t m = 0; m < sim->nnpcs; m++) {
          const struct swat3_npc *po = &sim->npcs[m];
          if (!po->active || po->role != SWAT3_ROLE_OFFICER ||
              po->state == SWAT3_NPC_INCAPACITATED || po->human_controlled)
            continue;
          m_ord++;
          int ps = swat3_sim_officer_slot_of_npc(sim, m);
          if (ps < 1) ps = m_ord;
          int pt = ((ps == 3 || ps == 4) || (ps > 4 && ((ps - 1) & 2))) ? 1 : 0;
          if (pt == t) { fb = po->pos; break; }
        }
        float tx = 1.f, tz = 0.f, nx = 0.f, nz = 1.f;
        ai_door_axes(sim, &sim->doors[eff_d], &dmid, &tx, &tz, &nx, &nz);
        float sgn = ai_door_approach_sgn(sim, &sim->doors[eff_d], -1, fb, nx, nz, dmid);
        sim->cmd_state.team_flags[t] = (uint8_t)(
            (sim->cmd_state.team_flags[t] & ~8u) | 4u | (sgn < 0.f ? 8u : 0u));
      }
    }
  }

  int any_bang = (sim->active_cmd == SWAT3_CMD_BANG_CLEAR) ||
                 (sim->cmd_state.elem_order == SWAT3_ORDER_BANG_CLEAR ||
                  sim->cmd_state.elem_order == SWAT3_ORDER_BREACH_BANG ||
                  sim->cmd_state.elem_order == SWAT3_ORDER_GAS_CLEAR ||
                  sim->cmd_state.elem_order == SWAT3_ORDER_BREACH_GAS) ||
                 (sim->cmd_state.team_order[0] == SWAT3_ORDER_BANG_CLEAR ||
                  sim->cmd_state.team_order[0] == SWAT3_ORDER_BREACH_BANG ||
                  sim->cmd_state.team_order[0] == SWAT3_ORDER_GAS_CLEAR ||
                  sim->cmd_state.team_order[0] == SWAT3_ORDER_BREACH_GAS ||
                  sim->cmd_state.team_order[1] == SWAT3_ORDER_BANG_CLEAR ||
                  sim->cmd_state.team_order[1] == SWAT3_ORDER_BREACH_BANG ||
                  sim->cmd_state.team_order[1] == SWAT3_ORDER_GAS_CLEAR ||
                  sim->cmd_state.team_order[1] == SWAT3_ORDER_BREACH_GAS) ||
                 ((sim->swat4.flags & SWAT4_SIM_ACTIVE) &&
                  (sim->swat4.team_cmd[0] == (uint8_t)(SWAT3_CMD_BANG_CLEAR + 1) ||
                   sim->swat4.team_cmd[1] == (uint8_t)(SWAT3_CMD_BANG_CLEAR + 1)));
  if (!any_bang) {
    for (size_t di = 0; di < sim->ndoors; di++)
      sim->doors[di].bang_pending = 0;
  }

  struct {
    const struct swat3_npc *officer;
    struct swat3_vec3 eye;
  } swat_officers[SWAT3_MAX_NPCS];
  size_t swat_officer_count = 0;
  int has_human_peer = 0;

  /* 1. Step squad officers (human & AI) so suspects see and react to all officers. */
  int officer_slot = 0;
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
    struct swat3_npc *off = &sim->npcs[i];
    if (!off->active || off->role != SWAT3_ROLE_OFFICER ||
        off->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (off->stun_sec > 0.0f) {
      off->stun_sec -= dt;
      if (off->stun_sec < 0.0f)
        off->stun_sec = 0.0f;
    }
    if (off->health > 0) {
      swat_officers[swat_officer_count].officer = off;
      swat_officers[swat_officer_count].eye = swat3_sim_officer_eye(off);
      swat_officer_count++;
      if (off->human_controlled)
        has_human_peer = 1;
    }
    if (off->human_controlled)
      continue;
    if (off->fire_cooldown > 0)
      off->fire_cooldown--;
    if (off->stun_sec > 0.0f || off->inj.gas_ticks > 0) {
      officer_slot++;
      continue;
    }

    int eff_slot = swat3_sim_officer_slot_of_npc(sim, i);
    if (eff_slot < 1)
      eff_slot = officer_slot + 1;
    int tidx = 0;
    int hint_door = -1;
    struct swat3_vec3 cmd_tgt = sim->cmd_target;
    enum swat3_tac_order ocmd = officer_effective_order(sim, eff_slot, &tidx, &cmd_tgt, &hint_door);
    struct swat3_vec3 goal = off->pos;
    int restrain_idx = -1;
    unsigned disable_ord = 0u;
    int has_disable_tgt = 0;
    struct swat3_vec3 disable_pos = off->pos;

    if (ocmd == SWAT3_ORDER_RESTRAIN_SECURE) {
      float best_d = 1e9f;
      int evac_idx = -1;
      float best_evac_d = 1e9f;
      for (size_t k = 0; k < sim->nnpcs; k++) {
        const struct swat3_npc *cn = &sim->npcs[k];
        if (!cn->active)
          continue;
        float d = dist_xz(off->pos, cn->pos);
        if (cn->role != SWAT3_ROLE_OFFICER && cn->state == SWAT3_NPC_SURRENDERING) {
          if (d < best_d) {
            best_d = d;
            restrain_idx = (int)k;
          }
        } else if (cn->role == SWAT3_ROLE_OFFICER &&
                   cn->state == SWAT3_NPC_INCAPACITATED && !cn->reported_toc) {
          if (d < best_evac_d) {
            best_evac_d = d;
            evac_idx = (int)k;
          }
        }
      }
      if (restrain_idx < 0 && evac_idx >= 0)
        restrain_idx = evac_idx;
      if (restrain_idx >= 0)
        goal = sim->npcs[restrain_idx].pos;
    } else if (ocmd == SWAT3_ORDER_DISABLE) {
      has_disable_tgt = ai_find_nearest_device(sim, off->pos, 640.0f, &disable_pos, &disable_ord);
      if (has_disable_tgt)
        goal = disable_pos;
    } else if (sim->loaded != 0 && order_is_active_clear(ocmd)) {
      /* Smart post-entry room security: once the officer has entered past any
       * target doorway and no armed hostile threat is in LOS, assign ONLY the
       * single nearest eligible AI officer within the 320" room-clear radius
       * to cuff an interior surrendering contact while peers hold overwatch. */
      struct swat3_vec3 o_eye_r = { off->pos.x, off->pos.y + 56.f, off->pos.z };
      if (!ai_officer_room_hot(sim, off)) {
        float best_sd = 320.0f;
        for (size_t k = 0; k < sim->nnpcs; k++) {
          const struct swat3_npc *cn = &sim->npcs[k];
          if (!cn->active || cn->role == SWAT3_ROLE_OFFICER ||
              cn->state != SWAT3_NPC_SURRENDERING || cn->stun_sec > 0.0f ||
              fabsf(cn->pos.y - off->pos.y) > 48.f)
            continue;
          if (!ai_officer_clear_can_restrain(sim, off, tidx, officer_slot, ocmd,
                                             cmd_tgt, hint_door, cn->pos))
            continue;
          float cd = dist_xz(off->pos, cn->pos);
          struct swat3_vec3 cn_eye = { cn->pos.x, cn->pos.y + 44.f, cn->pos.z };
          if (cd >= best_sd || !ai_door_los(sim, o_eye_r, cn_eye, -1))
            continue;
          size_t nearest = SIZE_MAX;
          float nd = 320.0f;
          int peer_ord = 0;
          for (size_t m = 0; m < sim->nnpcs; m++) {
            const struct swat3_npc *peer = &sim->npcs[m];
            if (!peer->active || peer->role != SWAT3_ROLE_OFFICER ||
                peer->state == SWAT3_NPC_INCAPACITATED || peer->human_controlled)
              continue;
            int cur_p_slot = peer_ord++;
            if (peer->stun_sec > 0.0f || peer->inj.gas_ticks > 0 ||
                fabsf(peer->pos.y - cn->pos.y) > 48.f)
              continue;
            float pd = dist_xz(peer->pos, cn->pos);
            if (pd >= 320.0f)
              continue;
            int p_slot = swat3_sim_officer_slot_of_npc(sim, m);
            if (p_slot < 1) p_slot = cur_p_slot + 1;
            int p_tidx = 0, p_door = -1;
            struct swat3_vec3 p_tgt = sim->cmd_target;
            enum swat3_tac_order p_cmd = officer_effective_order(sim, p_slot, &p_tidx, &p_tgt, &p_door);
            if (!ai_officer_clear_can_restrain(sim, peer, p_tidx, cur_p_slot, p_cmd,
                                               p_tgt, p_door, cn->pos))
              continue;
            struct swat3_vec3 peer_eye = { peer->pos.x, peer->pos.y + 56.f, peer->pos.z };
            if (!ai_door_los(sim, peer_eye, cn_eye, -1))
              continue;
            if (pd < nd || (pd == nd && m < nearest)) {
              nearest = m;
              nd = pd;
            }
          }
          if (nearest == i) {
            best_sd = cd;
            restrain_idx = (int)k;
          }
        }
        if (restrain_idx >= 0)
          goal = sim->npcs[restrain_idx].pos;
      }
    }

    if (restrain_idx < 0 && !has_disable_tgt) {
      if (ocmd == SWAT3_ORDER_FALL_IN) {
        /* Staggered 2x2 SWAT 3 escort formation behind 10-David:
         * - Holds current position when already in [32", 104"] with LOS and no
         *   inter-officer overlap so turning 180 deg in place never orbits.
         * - Yields aside immediately if 10-David steps within < 32" (doorways/halls).
         * - Places Red 1/2 at 46" +- 20" and Blue 1/2 at 74" +- 24" along the trail. */
        float pdx = off->pos.x - sim->player.pos.x;
        float pdz = off->pos.z - sim->player.pos.z;
        float pdist = hypotf(pdx, pdz);
        struct swat3_vec3 p_eye = { sim->player.pos.x, sim->player.pos.y + 52.0f, sim->player.pos.z };
        struct swat3_vec3 o_eye_cur = { off->pos.x, off->pos.y + 52.0f, off->pos.z };
        int same_deck = (fabsf(off->pos.y - sim->player.pos.y) <= 36.0f);
        int los = same_deck && ai_door_los(sim, p_eye, o_eye_cur, -1);
        int crowded = officer_overlaps_peer(sim, i, off->pos, 26.5f);
        if (los && !crowded && pdist >= 32.0f && pdist <= 104.0f) {
          goal = off->pos;
        } else if (!los) {
          goal = sim->player.pos;
          if (!isfinite(route_approach(sim, off->pos, sim->player.pos)) &&
              sim->player_trail_count > 0u) {
            uint8_t cnt = sim->player_trail_count;
            if (cnt > SWAT3_PLAYER_TRAIL_MAX) cnt = SWAT3_PLAYER_TRAIL_MAX;
            for (uint8_t t = 0u; t < cnt; t++) {
              uint8_t ti = (uint8_t)((sim->player_trail_head + SWAT3_PLAYER_TRAIL_MAX - t) %
                                     SWAT3_PLAYER_TRAIL_MAX);
              struct swat3_vec3 bc = sim->player_trail[ti];
              if (dist_xz(off->pos, bc) > 16.0f &&
                  isfinite(route_approach(sim, off->pos, bc))) {
                goal = bc;
                break;
              }
            }
          }
        } else {
          static const float slot_lat[4]  = { -20.0f, 20.0f, -24.0f, 24.0f };
          static const float slot_dist[4] = {  46.0f, 46.0f,  74.0f, 74.0f };
          const unsigned si = (unsigned)officer_slot & 3u;
          float lat = slot_lat[si];
          float ux = 0.0f, uz = 0.0f;
          if (pdist > 1.0f) {
            ux = pdx / pdist;
            uz = pdz / pdist;
          } else {
            ux = -cosf(sim->player.yaw_rad);
            uz = -sinf(sim->player.yaw_rad);
          }
          float px = -uz, pz = ux;
          float want_r = (pdist < 34.0f) ? 46.0f : slot_dist[si];
          struct swat3_vec3 cand_a = {
            sim->player.pos.x + ux * want_r + px * lat,
            sim->player.pos.y,
            sim->player.pos.z + uz * want_r + pz * lat
          };
          struct swat3_vec3 cand_b = {
            sim->player.pos.x + ux * want_r - px * lat,
            sim->player.pos.y,
            sim->player.pos.z + uz * want_r - pz * lat
          };
          struct swat3_vec3 eye_a = { cand_a.x, cand_a.y + 52.0f, cand_a.z };
          struct swat3_vec3 eye_b = { cand_b.x, cand_b.y + 52.0f, cand_b.z };
          if (swat3_sa_segment_clear(&sim->sa, &sim->scn, p_eye, eye_a) &&
              !officer_overlaps_peer(sim, i, cand_a, 24.0f)) {
            goal = cand_a;
          } else if (pdist < 34.0f &&
                     swat3_sa_segment_clear(&sim->sa, &sim->scn, p_eye, eye_b) &&
                     !officer_overlaps_peer(sim, i, cand_b, 24.0f)) {
            goal = cand_b;
          } else {
            struct swat3_vec3 center = {
              sim->player.pos.x + ux * want_r,
              sim->player.pos.y,
              sim->player.pos.z + uz * want_r
            };
            struct swat3_vec3 center_eye = { center.x, center.y + 52.0f, center.z };
            goal = swat3_sa_segment_clear(&sim->sa, &sim->scn, p_eye, center_eye)
                 ? center : sim->player.pos;
          }
        }
      } else if (order_is_door_tactic(ocmd)) {
        hint_door = ai_resolve_order_door(sim, cmd_tgt, hint_door);
        if (ai_valid_door_idx(sim, hint_door)) {
          const struct swat3_door *dd = &sim->doors[hint_door];
          struct swat3_vec3 dmid;
          float tx = 1.f, tz = 0.f, nx = 0.f, nz = 1.f;
          ai_door_axes(sim, dd, &dmid, &tx, &tz, &nx, &nz);
          float sgn = ai_door_approach_sgn(
              sim, dd, order_is_active_clear(ocmd) ? tidx : -1,
              off->pos, nx, nz, dmid);
          int hold_outside = (ocmd == SWAT3_ORDER_STACK ||
                              ocmd == SWAT3_ORDER_TRY_DOOR ||
                              ocmd == SWAT3_ORDER_PICK_LOCK ||
                              ocmd == SWAT3_ORDER_MIRROR ||
                              ocmd == SWAT3_ORDER_DEPLOY_C2 ||
                              ocmd == SWAT3_ORDER_DEPLOY_SLUG ||
                              dd->locked ||
                              (dd->door_flags & SWAT3_DOOR_WEDGED) ||
                              fabsf(dd->open_deg) < 35.f ||
                              dd->bang_pending != 0u);
          struct swat3_vec3 dmid_eye = { dmid.x, dmid.y + 44.f, dmid.z };
          if (hold_outside) {
            float lat = ((officer_slot & 1) ? 18.f : -18.f);
            float back = 28.f + (officer_slot >= 2 ? 16.f : 0.f);
            struct swat3_vec3 cand = {
              dmid.x + nx * (sgn * back) + tx * lat,
              dmid.y,
              dmid.z + nz * (sgn * back) + tz * lat
            };
            if (ai_door_los(sim, (struct swat3_vec3){ cand.x, cand.y + 44.f, cand.z },
                            dmid_eye, hint_door)) {
              goal = cand;
            } else {
              goal = (struct swat3_vec3){
                dmid.x + nx * (sgn * 22.f), dmid.y, dmid.z + nz * (sgn * 22.f)
              };
            }
          } else {
            /* Buttonhook / cross dynamic room entry once doorway is open & clear of bang */
            goal = ai_door_entry_goal(sim, dd, tidx, off->pos, officer_slot, NULL, NULL, NULL);
          }
        } else {
          float side = ((float)officer_slot - 1.5f) * 22.0f;
          goal = cmd_tgt;
          goal.x += side;
        }
      } else if (ocmd != SWAT3_ORDER_COVER_HOLD &&
                 ocmd != SWAT3_ORDER_RESTRAIN_SECURE &&
                 ocmd != SWAT3_ORDER_DISABLE) {
        float side = ((float)officer_slot - 1.5f) * 22.0f;
        goal = cmd_tgt;
        goal.x += side;
      }
    }

    struct swat3_vec3 final_goal = goal;
    float stop_radius = (ocmd == SWAT3_ORDER_DISABLE) ? 42.f : 18.f;
    if (ocmd != SWAT3_ORDER_COVER_HOLD &&
        !(ocmd == SWAT3_ORDER_FALL_IN &&
          goal.x == off->pos.x && goal.y == off->pos.y && goal.z == off->pos.z))
      goal = squad_move_goal(sim, off->pos, goal, &stop_radius);
    float dx = goal.x - off->pos.x;
    float dz = goal.z - off->pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    int moved_this_tick = 0;
    float step_len = 0.0f;
    if (d > stop_radius && ocmd != SWAT3_ORDER_COVER_HOLD) {
      float spd = (sim->roe_mode == SWAT3_ROE_DYNAMIC) ? 5.2f : 3.8f;
      if (ocmd == SWAT3_ORDER_FALL_IN) {
        float pdist_cur = dist_xz(off->pos, sim->player.pos);
        if (pdist_cur > 160.0f)
          spd = 6.2f;
        else if (pdist_cur > 105.0f)
          spd = (sim->roe_mode == SWAT3_ROE_DYNAMIC) ? 5.6f : 4.5f;
        else
          spd = (sim->roe_mode == SWAT3_ROE_DYNAMIC) ? 5.0f : 3.6f;
      }
      if (off->inj.leg_injury > 0)
        spd *= 1.0f - 0.5f * ((float)off->inj.leg_injury * 0.01f);
      if (spd > d)
        spd = d;
      /* Auto-open any unlocked closed door within 56" along our movement vector
       * during FALL_IN / RESTRAIN_SECURE so officers rejoin smoothly while closed
       * rooms under MOVE_CLEAR still wait for an explicit breach/open command. */
      if (ocmd == SWAT3_ORDER_FALL_IN ||
          ocmd == SWAT3_ORDER_RESTRAIN_SECURE) {
        float ux = dx / d, uz = dz / d;
        for (size_t di = 0; di < sim->ndoors; di++) {
          struct swat3_door *ud = &sim->doors[di];
          if (swat3_door_is_deleted(ud) || swat3_door_is_trigger_only(ud) ||
              ud->locked || (ud->door_flags & SWAT3_DOOR_WEDGED) ||
              fabsf(ud->max_deg) < 10.f || fabsf(ud->target_deg) >= 10.f)
            continue;
          struct swat3_vec3 ud_mid = swat3_door_midpoint(sim, ud);
          if (fabsf(ud_mid.y - off->pos.y) > 72.f)
            continue;
          float ddx = ud_mid.x - off->pos.x, ddz = ud_mid.z - off->pos.z;
          float ddist = hypotf(ddx, ddz);
          if (ddist <= 56.f && (ddist < 22.f || (ddx * ux + ddz * uz) > ddist * 0.25f))
            ud->target_deg = ud->max_deg;
        }
      }
      struct swat3_vec3 pre_pos = off->pos;
      (void)ai_walk_steered(sim, &off->pos, dx / d, dz / d, spd, 18.0f);
      float step_dx = off->pos.x - pre_pos.x;
      float step_dz = off->pos.z - pre_pos.z;
      step_len = hypotf(step_dx, step_dz);
      moved_this_tick = step_len > 0.05f;
      /* Keep weapon pointed downrange when side-stepping / back-stepping < 38" to yield space */
      if (!(ocmd == SWAT3_ORDER_FALL_IN && d < 38.0f &&
            dist_xz(off->pos, sim->player.pos) < 58.0f)) {
        float move_yaw = (step_len > 0.25f) ? direction_angle(step_dz, step_dx)
                                            : direction_angle(dz, dx);
        ai_turn_toward_yaw(off, move_yaw, 0.28f);
      } else if (moved_this_tick) {
        ai_orient_officer_sector(sim, off, officer_slot, ocmd, hint_door);
      }
      off->pitch_rad = 0.0f;
    }

    if (ocmd == SWAT3_ORDER_FALL_IN && d > stop_radius &&
        dist_xz(off->pos, sim->player.pos) > 120.0f && step_len < 0.6f) {
      if (sim->officer_stuck_ticks[i] < 250u)
        sim->officer_stuck_ticks[i]++;
      if (sim->officer_stuck_ticks[i] >= 90u) {
        struct swat3_vec3 reloc = off->pos;
        int found_reloc = 0;
        const float off_pd = dist_xz(off->pos, sim->player.pos);
        float best_step_pd = off_pd - 24.0f;
        struct swat3_vec3 step_reloc = off->pos;
        struct swat3_vec3 trail_reloc = off->pos;
        int found_step = 0, found_trail = 0;
        if (sim->player_trail_count > 0u) {
          uint8_t cnt = sim->player_trail_count;
          if (cnt > SWAT3_PLAYER_TRAIL_MAX) cnt = SWAT3_PLAYER_TRAIL_MAX;
          struct swat3_vec3 bc_pos[SWAT3_PLAYER_TRAIL_MAX];
          struct swat3_vec3 bc_cand[SWAT3_PLAYER_TRAIL_MAX];
          float bc_pd[SWAT3_PLAYER_TRAIL_MAX];
          uint8_t bc_gok[SWAT3_PLAYER_TRAIL_MAX] = {0};
          uint8_t bc_elig[SWAT3_PLAYER_TRAIL_MAX] = {0};
          uint8_t bc_reach[SWAT3_PLAYER_TRAIL_MAX] = {0};
          uint8_t ucnt = 0;
          for (int k = 0; k < cnt; k++) {
            int t = cnt - 1 - k;
            size_t ti = (sim->player_trail_head + SWAT3_PLAYER_TRAIL_MAX - t) %
                        SWAT3_PLAYER_TRAIL_MAX;
            struct swat3_vec3 p = sim->player_trail[ti];
            struct swat3_vec3 cand = p;
            uint8_t gok = swat3_sim_walk_ai(sim, &cand, 0.f, 0.f, 36.f) ? 1u : 0u;
            struct swat3_vec3 gp = gok ? cand : p;
            if (ucnt > 0 && dist_xz(gp, bc_pos[ucnt - 1]) < 4.0f &&
                fabsf(gp.y - bc_pos[ucnt - 1].y) < 4.0f)
              continue;
            bc_pos[ucnt] = gp;
            bc_gok[ucnt] = gok;
            float pd = dist_xz(gp, sim->player.pos);
            bc_pd[ucnt] = pd;
            if (gok && pd >= 40.0f && fabsf(cand.y - off->pos.y) <= 96.0f &&
                !officer_overlaps_peer(sim, i, cand, 24.0f)) {
              bc_cand[ucnt] = cand;
              bc_elig[ucnt] = 1u;
            }
            ucnt++;
          }
          const float forward_x = cosf(sim->player.yaw_rad);
          const float forward_z = sinf(sim->player.yaw_rad);
          struct ai_route_cache rcache = {0};
          int found_outside_reloc = 0;
          for (int pass = 0; pass < 2 && !found_outside_reloc; pass++) {
            for (int step = 0; step < (int)ucnt; step++) {
              int k = (pass == 0) ? ((int)ucnt - 1 - step) : step;
              if (pass == 0) {
                if (!bc_elig[k] || !ai_has_walkable_route_cached(sim, off->pos, bc_cand[k], &rcache))
                  continue;
                bc_reach[k] = 1u;
              } else {
                if (!bc_reach[k]) {
                  if (k == 0 && !bc_elig[0] && bc_gok[0] &&
                      fabsf(bc_pos[0].y - off->pos.y) <= 96.0f &&
                      ai_has_walkable_route_cached(sim, off->pos, bc_pos[0], &rcache))
                    bc_reach[0] = 1u;
                  else if (k > 0 && bc_reach[k - 1] && bc_gok[k] &&
                           fabsf(bc_pos[k].y - bc_pos[k - 1].y) <= 96.0f &&
                           ai_has_walkable_route_cached(sim, bc_pos[k - 1], bc_pos[k], &rcache))
                    bc_reach[k] = 1u;
                }
                if (!bc_reach[k] || !bc_elig[k])
                  continue;
              }
              struct swat3_vec3 cand = bc_cand[k];
              float pd = bc_pd[k];
              if (!found_trail && pd < off_pd && dist_xz(cand, off->pos) >= 24.0f) {
                trail_reloc = cand;
                found_trail = 1;
              }
              if (pd < best_step_pd) {
                best_step_pd = pd;
                step_reloc = cand;
                found_step = 1;
              }
              if (pd > 180.0f || pd >= off_pd ||
                  (dist_xz(cand, off->pos) < 24.0f && fabsf(cand.y - off->pos.y) < 18.0f) ||
                  !ai_seg_walkable_clear(sim, cand, sim->player.pos, -1))
                continue;
              const float facing = ((cand.x - sim->player.pos.x) * forward_x +
                                    (cand.z - sim->player.pos.z) * forward_z) / pd;
              const int outside_view = facing <= 0.35f;
              if (found_reloc && !outside_view)
                continue;
              reloc = cand;
              found_reloc = 1;
              if (outside_view) {
                found_outside_reloc = 1;
                break;
              }
            }
          }
        }
        if (found_reloc || found_step || found_trail)
          off->pos = found_reloc ? reloc : (found_step ? step_reloc : trail_reloc);
        sim->officer_stuck_ticks[i] = 0u;
      }
    } else if (step_len >= 0.6f || ocmd != SWAT3_ORDER_FALL_IN ||
               dist_xz(off->pos, sim->player.pos) <= 120.0f) {
      sim->officer_stuck_ticks[i] = 0u;
    }

    if (ocmd != SWAT3_ORDER_COVER_HOLD)
      ai_apply_officer_separation(sim, i, off, officer_slot);

    if (ocmd == SWAT3_ORDER_FALL_IN) {
      off->crouched = (uint8_t)(!moved_this_tick && sim->player.crouched &&
                                dist_xz(off->pos, sim->player.pos) <= 120.0f);
    } else if (ocmd != SWAT3_ORDER_COVER_HOLD) {
      off->crouched = 0u;
    }

    if (order_is_door_tactic(ocmd))
      ai_officer_door_action(sim, off, tidx, ocmd, hint_door);

    if (ocmd == SWAT3_ORDER_DISABLE && has_disable_tgt &&
        off->kit.util_counts[SWAT3_UTIL_TOOLKIT] > 0u &&
        dist_xz(off->pos, disable_pos) <= 72.0f &&
        fabsf(off->pos.y - disable_pos.y) <= 72.0f) {
      sim->disarmed_devices |= (1ULL << disable_ord);
      sim->sa.disarmed_devices = sim->disarmed_devices;
      swat3_sim_compute_score(sim);
      swat3_sim_push_radio(sim, "Element: Device disarmed and rendered safe.");
    }

    if ((ocmd == SWAT3_ORDER_DEPLOY_BANG || ocmd == SWAT3_ORDER_DEPLOY_GAS ||
         ocmd == SWAT3_ORDER_DEPLOY_CHEM) &&
        !(sim->cmd_state.team_flags[tidx] & 4u)) {
      struct swat3_vec3 tpos = cmd_tgt;
      tpos = swat3_items_clamp_los(sim, (struct swat3_vec3){ off->pos.x, off->pos.y + 24.0f, off->pos.z }, tpos);
      if (ocmd == SWAT3_ORDER_DEPLOY_BANG && off->kit.flashbangs > 0) {
        off->kit.flashbangs--;
        off->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)off->kit.flashbangs;
        sim->cmd_state.team_flags[tidx] |= 4u;
        swat3_items_detonate_flashbang(sim, tpos);
        swat3_sim_push_radio(sim, "Element: Deploying flashbang!");
      } else if (ocmd == SWAT3_ORDER_DEPLOY_GAS &&
                 off->kit.util_counts[SWAT3_UTIL_CSGAS] > 0u) {
        off->kit.util_counts[SWAT3_UTIL_CSGAS]--;
        sim->cmd_state.team_flags[tidx] |= 4u;
        swat3_items_spawn_gas(sim, tpos);
        swat3_sim_push_radio(sim, "Element: Deploying CS gas!");
      } else if (ocmd == SWAT3_ORDER_DEPLOY_CHEM &&
                 off->kit.util_counts[SWAT3_UTIL_CHEMLITE] > 0u &&
                 sim->nchemlites < SWAT3_MAX_CHEMLITES) {
        off->kit.util_counts[SWAT3_UTIL_CHEMLITE]--;
        sim->cmd_state.team_flags[tidx] |= 4u;
        sim->chemlites[sim->nchemlites++] = (struct swat3_chemlite){
          .active = 1u,
          .pos = off->pos
        };
        swat3_sim_push_radio(sim, "Element: Chemlite dropped.");
      }
    }

    /* Cuff ordered or nearby surrendering contact / evacuate downed officer & report to TOC */
    if (restrain_idx >= 0) {
      struct swat3_npc *t = &sim->npcs[restrain_idx];
      if (t->role == SWAT3_ROLE_OFFICER && t->state == SWAT3_NPC_INCAPACITATED &&
          !t->reported_toc && swat3_sim_can_reach(sim, off->pos, t->pos, 48.f)) {
        (void)swat3_sim_evacuate_downed_officer(sim,
            swat3_sim_officer_slot_of_npc(sim, i), t, &off->report);
      } else if (t->role != SWAT3_ROLE_OFFICER &&
                 swat3_sim_can_reach(sim, off->pos, t->pos, 42.f)) {
        swat3_sim_restrain_contact(sim, t, &off->report);
        if (t->role == SWAT3_ROLE_SUSPECT && !t->friendly)
          swat3_sim_push_radio(sim, "10-David to TOC: Suspect restrained, ready for evac.");
        else
          swat3_sim_push_radio(sim, "10-David to TOC: Civilian safe and secured.");
      }
    }

    /* Secure nearby dropped weapons */
    for (size_t dr = 0; dr < sim->ndrops; dr++) {
      if (sim->drops[dr].active && !sim->drops[dr].secured &&
          swat3_sim_can_reach(sim, off->pos, sim->drops[dr].pos, 48.f)) {
        swat3_sim_secure_drop(sim, &sim->drops[dr], &off->report);
      }
    }

    /* LAPD RoE: return fire ONLY on actively engaging hostile armed suspects in LOS */
    int engaged_hostile = 0;
    for (size_t k = 0; k < sim->nnpcs; k++) {
      struct swat3_npc *s = &sim->npcs[k];
      if (!s->active || s->role != SWAT3_ROLE_SUSPECT || s->friendly ||
          s->state != SWAT3_NPC_ENGAGING || !s->armed)
        continue;
      struct swat3_vec3 o_eye = { off->pos.x, off->pos.y + 58.f, off->pos.z };
      struct swat3_vec3 s_eye = { s->pos.x, s->pos.y + 54.f, s->pos.z };
      if (!ai_line_of_fire_blocked(sim, (int)i, (int)k, o_eye, s_eye) &&
          swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                           o_eye, off->yaw_rad, 120.0f, s_eye, 1)) {
        engaged_hostile = 1;
        float eng_yaw = direction_angle(s->pos.z - off->pos.z, s->pos.x - off->pos.x);
        ai_turn_toward_yaw(off, eng_yaw, 0.72f);
        float aim_d = dist_xz(off->pos, s->pos);
        float aim_pitch = (aim_d > 1.0f) ? direction_angle((s->pos.y + 44.0f) - o_eye.y, aim_d) : 0.0f;
        off->pitch_rad = aim_pitch;
        float ydiff = fmodf(eng_yaw - off->yaw_rad, 6.28318530718f);
        if (ydiff > 3.14159265359f) ydiff -= 6.28318530718f;
        else if (ydiff < -3.14159265359f) ydiff += 6.28318530718f;
        if (off->fire_cooldown == 0 && off->stun_sec <= 0.0f && fabsf(ydiff) <= 0.35f) {
          off->yaw_rad = eng_yaw;
          int marks = (sim->roster.officers && off->officer_id >= 1 &&
                       off->officer_id < SWAT3_ROSTER_COUNT)
                      ? (int)sim->roster.officers[off->officer_id].marksmanship : 10;
          if (swat3_sim_difficulty_active(sim)) {
            int o_diff = swat3_sim_get_difficulty(sim);
            marks += (o_diff == 0) ? sim->ballistics.cfg.easy_officer_mark_mod
                   : (o_diff >= 2) ? sim->ballistics.cfg.hard_officer_mark_mod : 0;
          }
          if (marks < 0) marks = 0; else if (marks > 10) marks = 10;
          int base_cd = 75 - (57 * marks) / 10;
          off->fire_cooldown = base_cd + (base_cd * (int)off->inj.arm_injury * 60) / 10000;
          emit_ai_gunshot(sim, off->kit.active_wpn, off->pos);
          const struct swat3_weapon *og = swat3_weapon_get(&sim->weapons, off->kit.active_wpn);
          enum swat3_npc_state prev_st = s->state;
          swat3_ballistics_fire(sim, (int)i, o_eye, eng_yaw, aim_pitch, og,
                                off->kit.ammo_slot, NULL);
          if (s->state == SWAT3_NPC_INCAPACITATED && prev_st != SWAT3_NPC_INCAPACITATED)
            swat3_sim_push_radio(sim, "Element: Suspect down! Need EMT at our pos.");
          break;
        }
      }
    }

    /* SWAT 3 Spatial Awareness Contact Spotting, Callouts, Compliance & Sector Coverage:
     * 1. Spot un-restrained contacts in LOS across all orders, orient aim onto them,
     *    call out suspects/civilians on radio, and issue compliance challenges.
     * 2. Otherwise when stationary, orient toward audible sim->sa sound arrival_dir
     *    or cover nearby doorways/portals and rear security ("six"). */
    const int is_active_clear =
        (ocmd == SWAT3_ORDER_MOVE_CLEAR ||
         ocmd == SWAT3_ORDER_OPEN_CLEAR || ocmd == SWAT3_ORDER_BANG_CLEAR ||
         ocmd == SWAT3_ORDER_GAS_CLEAR || ocmd == SWAT3_ORDER_BREACH_CLEAR ||
         ocmd == SWAT3_ORDER_BREACH_BANG || ocmd == SWAT3_ORDER_BREACH_GAS);
    int spotted_contact = 0;
    if (!engaged_hostile && ocmd != SWAT3_ORDER_COVER_HOLD && sim->tick > 0u) {
      struct swat3_vec3 o_eye = { off->pos.x, off->pos.y + 58.f, off->pos.z };
      float best_cd = 340.0f;
      size_t best_ck = SIZE_MAX;
      for (size_t k = 0; k < sim->nnpcs; k++) {
        const struct swat3_npc *cn = &sim->npcs[k];
        if (!cn->active || cn->role == SWAT3_ROLE_OFFICER || cn->friendly ||
            cn->state == SWAT3_NPC_SURRENDERING || cn->state == SWAT3_NPC_CUFFED ||
            cn->state == SWAT3_NPC_INCAPACITATED)
          continue;
        float cd = dist_xz(off->pos, cn->pos);
        if (fabsf(cn->pos.y - off->pos.y) > 84.f || cd > best_cd)
          continue;
        struct swat3_vec3 c_eye = { cn->pos.x, cn->pos.y + 52.f, cn->pos.z };
        float fov = (cd < 110.0f) ? 200.0f : 150.0f;
        if (swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                             o_eye, off->yaw_rad, fov, c_eye, 1)) {
          best_cd = cd;
          best_ck = k;
        }
      }
      if (best_ck != SIZE_MAX) {
        const struct swat3_npc *cn = &sim->npcs[best_ck];
        spotted_contact = 1;
        if (!moved_this_tick) {
          ai_turn_toward_yaw(off, direction_angle(cn->pos.z - off->pos.z, cn->pos.x - off->pos.x), 0.72f);
          off->pitch_rad = (best_cd > 1.0f)
                         ? direction_angle((cn->pos.y + 44.0f) - o_eye.y, best_cd) : 0.0f;
        }
        if (ocmd != SWAT3_ORDER_COVER_HOLD &&
            ((sim->tick + (uint64_t)officer_slot * 11u) % 45u) == 0u) {
          if (best_cd <= 175.0f &&
              (is_active_clear || sim->roe_mode == SWAT3_ROE_DYNAMIC ||
               cn->state == SWAT3_NPC_ALERTED || swat3_role_is_noncombatant(cn->role))) {
            swat3_ai_notify_officer_shout(sim, off);
            char rmsg[96];
            snprintf(rmsg, sizeof rmsg,
                     "%s: LAPD SWAT! %s - hands in the air!",
                     officer_callsign(eff_slot),
                     (cn->role == SWAT3_ROLE_SUSPECT && cn->armed)
                         ? "Armed suspect" : "Contact");
            swat3_sim_push_radio(sim, rmsg);
          } else if (((sim->tick + (uint64_t)officer_slot * 11u) % 90u) == 0u) {
            char rmsg[96];
            snprintf(rmsg, sizeof rmsg, "%s: %s in sight!",
                     officer_callsign(eff_slot),
                     (cn->role == SWAT3_ROLE_SUSPECT && cn->armed)
                         ? "Armed suspect"
                         : (swat3_role_is_noncombatant(cn->role) ? "Civilian" : "Suspect"));
            swat3_sim_push_radio(sim, rmsg);
          }
        }
      }
    }
    if (!engaged_hostile && !spotted_contact && !moved_this_tick) {
      ai_orient_officer_sector(sim, off, officer_slot, ocmd, hint_door);
      if (is_active_clear && restrain_idx < 0 &&
          d <= stop_radius + 4.0f &&
          dist_xz(off->pos, final_goal) <= 32.0f &&
          fabsf(off->pos.y - final_goal.y) <= 48.0f &&
          !(sim->cmd_state.team_flags[tidx] & 2u)) {
        const int both_elem = ai_team_follows_elem(sim, 0) &&
                              ai_team_follows_elem(sim, 1);
        int door_ok = 1;
        if (order_is_door_tactic(ocmd) && ai_valid_door_idx(sim, hint_door)) {
          const struct swat3_door *dc = &sim->doors[hint_door];
          door_ok = (!dc->locked && !(dc->door_flags & SWAT3_DOOR_WEDGED) &&
                     fabsf(dc->open_deg) >= 35.f && dc->bang_pending == 0u);
        }
        int team_settled = door_ok;
        int p_off_slot = 0;
        for (size_t m = 0; team_settled && m < sim->nnpcs; m++) {
          const struct swat3_npc *peer = &sim->npcs[m];
          if (!peer->active || peer->role != SWAT3_ROLE_OFFICER ||
              peer->state == SWAT3_NPC_INCAPACITATED || peer->human_controlled)
            continue;
          int cur_p_slot = p_off_slot++;
          int p_eff_slot = swat3_sim_officer_slot_of_npc(sim, m);
          if (p_eff_slot < 1)
            p_eff_slot = cur_p_slot + 1;
          int p_tidx = 0, p_door = -1;
          struct swat3_vec3 p_tgt = sim->cmd_target;
          enum swat3_tac_order p_cmd = officer_effective_order(sim, p_eff_slot, &p_tidx, &p_tgt, &p_door);
          int in_group = both_elem ? (p_cmd == ocmd)
                                   : (p_tidx == tidx && order_is_active_clear(p_cmd));
          if (!in_group)
            continue;
          if (peer->stun_sec > 0.0f || peer->inj.gas_ticks > 0 ||
              ai_officer_room_hot(sim, peer)) {
            team_settled = 0;
            break;
          }
          int has_p_door = 0;
          float p_nx = 0.f, p_nz = 0.f, p_sgn = 1.f;
          struct swat3_vec3 p_dmid = {0};
          if (order_is_door_tactic(p_cmd)) {
            int eff_p_door = ai_resolve_order_door(sim, p_tgt, p_door);
            if (ai_valid_door_idx(sim, eff_p_door)) {
              const struct swat3_door *pdc = &sim->doors[eff_p_door];
              if (pdc->locked || (pdc->door_flags & SWAT3_DOOR_WEDGED) ||
                  fabsf(pdc->open_deg) < 35.f || pdc->bang_pending != 0u) {
                team_settled = 0;
                break;
              }
              has_p_door = 1;
              struct swat3_vec3 p_goal = ai_door_entry_goal(
                  sim, pdc, p_tidx, peer->pos, cur_p_slot, &p_nx, &p_nz, &p_sgn);
              p_dmid = swat3_door_midpoint(sim, pdc);
              float p_side = ((peer->pos.x - p_dmid.x) * p_nx +
                              (peer->pos.z - p_dmid.z) * p_nz) * p_sgn;
              float g_side = ((p_goal.x - p_dmid.x) * p_nx +
                              (p_goal.z - p_dmid.z) * p_nz) * p_sgn;
              float need_side = fminf(-8.0f, 0.45f * g_side);
              if (p_side > need_side ||
                  fabsf(peer->pos.y - p_goal.y) > 48.f ||
                  dist_xz(peer->pos, p_goal) > 36.f) {
                team_settled = 0;
                break;
              }
            } else {
              struct swat3_vec3 p_goal = p_tgt;
              p_goal.x += ((float)cur_p_slot - 1.5f) * 22.0f;
              if (fabsf(peer->pos.y - p_goal.y) > 48.f ||
                  dist_xz(peer->pos, p_goal) > 36.f) {
                team_settled = 0;
                break;
              }
            }
          } else {
            struct swat3_vec3 p_goal = p_tgt;
            p_goal.x += ((float)cur_p_slot - 1.5f) * 22.0f;
            if (fabsf(peer->pos.y - p_goal.y) > 48.f ||
                dist_xz(peer->pos, p_goal) > 36.f) {
              team_settled = 0;
              break;
            }
          }
          struct swat3_vec3 peer_eye = { peer->pos.x, peer->pos.y + 58.f, peer->pos.z };
          struct swat3_vec3 peer_eye_r = { peer->pos.x, peer->pos.y + 56.f, peer->pos.z };
          for (size_t k = 0; team_settled && k < sim->nnpcs; k++) {
            const struct swat3_npc *cn = &sim->npcs[k];
            if (!cn->active || cn->role == SWAT3_ROLE_OFFICER ||
                cn->state == SWAT3_NPC_CUFFED || cn->state == SWAT3_NPC_INCAPACITATED)
              continue;
            float cd_p = dist_xz(peer->pos, cn->pos);
            if (cd_p >= 320.0f)
              continue;
            if (has_p_door) {
              float cn_side = ((cn->pos.x - p_dmid.x) * p_nx +
                               (cn->pos.z - p_dmid.z) * p_nz) * p_sgn;
              if (cn_side > -4.0f)
                continue;
            }
            if (cn->state == SWAT3_NPC_SURRENDERING) {
              if (fabsf(cn->pos.y - peer->pos.y) <= 48.f &&
                  ai_door_los(sim, peer_eye_r,
                              (struct swat3_vec3){ cn->pos.x, cn->pos.y + 44.f, cn->pos.z },
                              -1))
                team_settled = 0;
              continue;
            }
            if (cn->friendly || fabsf(cn->pos.y - peer->pos.y) > 84.f)
              continue;
            struct swat3_vec3 c_eye = { cn->pos.x, cn->pos.y + 52.f, cn->pos.z };
            if (swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                                 peer_eye, peer->yaw_rad, 190.0f, c_eye, 1))
              team_settled = 0;
          }
        }
        if (team_settled) {
          if (both_elem) {
            sim->cmd_state.team_flags[0] |= 2u;
            sim->cmd_state.team_flags[1] |= 2u;
            swat3_sim_push_radio(sim, "Element: Room clear, standing by.");
          } else {
            sim->cmd_state.team_flags[tidx] |= 2u;
            swat3_sim_push_radio(sim, tidx ? "Blue Team: Room clear, standing by."
                                           : "Red Team: Room clear, standing by.");
          }
        }
      }
    }

    /* PAR-G2 AI Auto-Secure Initiative: during Move & Clear / Search,
     * subordinate AI-lead operations, or explicit tactical team orders once
     * threats are clear and contact stun has settled. */
    const int allow_auto_secure =
        (ocmd == SWAT3_ORDER_MOVE_CLEAR) ||
        (sim->cmd_state.player_subordinate != 0u &&
         ocmd != SWAT3_ORDER_FALL_IN && ocmd != SWAT3_ORDER_COVER_HOLD) ||
        ((sim->cmd_state.elem_order != 0u || sim->cmd_state.team_order[tidx] != 0u) &&
         ocmd != SWAT3_ORDER_FALL_IN && ocmd != SWAT3_ORDER_COVER_HOLD);
    if (allow_auto_secure && !engaged_hostile && restrain_idx < 0) {
      for (size_t k = 0; k < sim->nnpcs; k++) {
        struct swat3_npc *cn = &sim->npcs[k];
        if (!cn->active || cn->role == SWAT3_ROLE_OFFICER ||
            cn->state != SWAT3_NPC_SURRENDERING || cn->stun_sec > 0.0f)
          continue;
        if (swat3_sim_can_reach(sim, off->pos, cn->pos, 42.f)) {
          swat3_sim_restrain_contact(sim, cn, &off->report);
          if (cn->role == SWAT3_ROLE_SUSPECT && !cn->friendly)
            swat3_sim_push_radio(sim, "10-David to TOC: Suspect restrained, ready for evac.");
          else
            swat3_sim_push_radio(sim, "10-David to TOC: Civilian safe and secured.");
          break;
        }
      }
    }

    officer_slot++;
  }

  /* 2. Step Suspects & Hostages */
  if (sim->player.health <= 0 && !has_human_peer)
    return;

  for (size_t k = 0; k < swat_officer_count; k++)
    swat_officers[k].eye = swat3_sim_officer_eye(swat_officers[k].officer);

  const int decitick = ((sim->tick % 3u) == 0u);
  const float los_thresh = ai_surrender_threshold(sim, 1);

  struct swat3_vec3 p_eye = {
    sim->player.pos.x, sim->player.pos.y + 58.0f, sim->player.pos.z
  };
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER)
      continue;
    if (n->stun_sec > 0.0f) {
      n->stun_sec -= dt;
      if (n->stun_sec < 0.0f)
        n->stun_sec = 0.0f;
    }
    if (n->fire_cooldown > 0)
      n->fire_cooldown--;
    if (i < SWAT3_MAX_NPCS && sim->npc_reload_ticks[i] > 0u)
      sim->npc_reload_ticks[i]--;

    if (n->state == SWAT3_NPC_CUFFED ||
        n->state == SWAT3_NPC_INCAPACITATED ||
        n->stun_sec > 0.0f ||
        n->inj.gas_ticks > 0)
      continue;

    if (n->state == SWAT3_NPC_SURRENDERING) {
      if (n->ai_mode == SWAT3_AI_MODE_FAKE_SURRENDER &&
          n->role == SWAT3_ROLE_SUSPECT && !n->friendly) {
        if (!ai_watched_by_swat(sim, n)) {
          if (decitick && n->ai_timer > 0u)
            n->ai_timer--;
          if (n->ai_timer == 0u) {
            if (n->secondary_wpn != SWAT3_NO_WEAPON && n->secondary_ammo > 0u) {
              n->armed = 1;
              n->state = SWAT3_NPC_ENGAGING;
              n->morale = fmaxf(n->morale, 0.60f);
              n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
              n->fire_cooldown = 12;
              swat3_sim_push_radio(sim, "Element: Suspect drawing a concealed weapon!");
            } else {
              int drop_idx = ai_find_unsecured_drop(sim, n->pos, 180.0f);
              if (drop_idx >= 0) {
                n->ai_mode = (uint8_t)SWAT3_AI_MODE_REARMING;
                n->ai_target_p1 = (uint8_t)(drop_idx + 1);
                n->state = SWAT3_NPC_ALERTED;
                n->morale = fmaxf(n->morale, 0.55f);
                swat3_sim_push_radio(sim, "Element: Suspect reaching for a dropped weapon!");
              } else {
                n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
              }
            }
          }
        }
      }
      continue;
    }

    struct swat3_vec3 n_eye = { n->pos.x, n->pos.y + (n->crouched ? 40.0f : 56.0f), n->pos.z };
    if (swat3_role_is_noncombatant(n->role)) {
      if (ai_is_held_hostage(sim, i)) {
        n->state = SWAT3_NPC_ALERTED;
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        continue;
      }
      struct swat3_vec3 swat_pos = n->pos;
      float swat_d = 1e9f;
      (void)ai_nearest_swat_pos(sim, n->pos, &swat_pos, &swat_d);
      if (n->ai_mode == SWAT3_AI_MODE_HIDING) {
        n->crouched = 1u;
        int unhide = (swat_d <= 110.0f &&
                      ai_door_los(sim, n_eye,
                                  (struct swat3_vec3){ swat_pos.x, swat_pos.y + 56.f, swat_pos.z }, -1));
        if (!unhide)
          continue;
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        n->crouched = 0u;
        n->state = SWAT3_NPC_SURRENDERING;
        swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, n->pos, -1, "Closetexit");
        swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_SURRENDER);
        continue;
      }
      if (n->ai_mode == SWAT3_AI_MODE_FLEEING) {
        if (swat_d <= 140.0f &&
            ai_door_los(sim, n_eye,
                        (struct swat3_vec3){ swat_pos.x, swat_pos.y + 56.f, swat_pos.z }, -1)) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
          n->ai_timer = 0u;
          n->state = SWAT3_NPC_SURRENDERING;
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_SURRENDER);
          continue;
        }
        if (ai_walk_away(sim, n, swat_pos, 3.6f)) {
          n->ai_timer = 0u;
          if (swat_d > 520.0f) {
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
            n->crouched = 1u;
            swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_HIDE);
          }
        } else {
          if (decitick && n->ai_timer < 250u) n->ai_timer++;
          if (n->ai_timer >= 10u) {
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
            n->crouched = 1u;
            n->ai_timer = 0u;
            swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_HIDE);
          }
        }
        continue;
      }
      int near_swat = (sim->player.health > 0 && dist_xz(n->pos, sim->player.pos) < 160.0f &&
                       ai_door_los(sim, n_eye, p_eye, -1));
      for (size_t k = 0; !near_swat && k < sim->nnpcs; k++) {
        const struct swat3_npc *o = &sim->npcs[k];
        if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
            o->state == SWAT3_NPC_INCAPACITATED)
          continue;
        if (dist_xz(n->pos, o->pos) < 160.0f) {
          const struct swat3_vec3 o_eye = swat3_sim_officer_eye(o);
          near_swat = ai_door_los(sim, n_eye, o_eye, -1);
        }
      }
      if (near_swat && n->state != SWAT3_NPC_SURRENDERING) {
        n->state = SWAT3_NPC_SURRENDERING;
        swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_SURRENDER);
      }
      continue;
    }

    if (n->friendly) {
      /* Friendly armed security (e.g. MissionN/L/Y/P/X): never engage SWAT;
       * engage hostile non-surrendering suspects in clear LOS instead. */
      int best_h = -1;
      float best_d = 1100.0f;
      for (size_t k = 0; k < sim->nnpcs; k++) {
        const struct swat3_npc *h = &sim->npcs[k];
        if (!h->active || h->role != SWAT3_ROLE_SUSPECT || h->friendly ||
            h->state == SWAT3_NPC_SURRENDERING ||
            h->state == SWAT3_NPC_CUFFED ||
            h->state == SWAT3_NPC_INCAPACITATED)
          continue;
        float d = dist_xz(n->pos, h->pos);
        if (d > best_d || fabsf(h->pos.y - n->pos.y) > 160.0f)
          continue;
        struct swat3_vec3 h_eye = { h->pos.x, h->pos.y + 52.0f, h->pos.z };
        if (ai_door_los(sim, n_eye, h_eye, -1) &&
            !ai_line_of_fire_blocked(sim, (int)i, (int)k, n_eye, h_eye)) {
          best_d = d;
          best_h = (int)k;
        }
      }
      if (best_h >= 0) {
        const struct swat3_npc *h = &sim->npcs[best_h];
        const float desired_yaw = direction_angle(h->pos.z - n->pos.z, h->pos.x - n->pos.x);
        ai_turn_toward_yaw(n, desired_yaw, 0.72f);
        const float ydiff = ai_yaw_diff(desired_yaw, n->yaw_rad);
        n->state = SWAT3_NPC_ENGAGING;
        if (n->fire_cooldown == 0 && (i >= SWAT3_MAX_NPCS || sim->npc_reload_ticks[i] == 0u) &&
            n->armed && fabsf(ydiff) <= 0.65f) {
          swat3_weapon_id wid = swat3_npc_active_weapon(sim, n);
          const struct swat3_weapon *fgun = swat3_weapon_get(&sim->weapons, wid);
          if (!fgun) {
            wid = sim->weapons.suspect;
            fgun = swat3_weapon_get(&sim->weapons, wid);
          }
          n->fire_cooldown = 35 + (35 * (int)n->inj.arm_injury * 60) / 10000;
          emit_ai_gunshot(sim, wid, n->pos);
          float aim_pitch = (best_d > 1.0f)
                          ? direction_angle((h->pos.y + 44.0f) - n_eye.y, best_d) : 0.0f;
          n->pitch_rad = aim_pitch;
          swat3_ballistics_fire(sim, (int)i, n_eye, n->yaw_rad, aim_pitch,
                                fgun, 0, NULL);
          consume_npc_ammo(sim, i, n, wid, fgun);
        }
      } else if (n->state == SWAT3_NPC_ENGAGING) {
        n->state = SWAT3_NPC_ALERTED;
      }
      continue;
    }

    if (n->ai_mode == SWAT3_AI_MODE_REARMING) {
      int di = (int)n->ai_target_p1 - 1;
      if (di < 0 || (size_t)di >= sim->ndrops ||
          !sim->drops[di].active || sim->drops[di].secured ||
          !swat3_weapon_get(&sim->weapons, (swat3_weapon_id)sim->drops[di].wpn)) {
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
        n->ai_target_p1 = 0u;
        continue;
      }
      struct swat3_dropped_evidence *dr = &sim->drops[di];
      float dx = dr->pos.x - n->pos.x, dz = dr->pos.z - n->pos.z;
      float dd = sqrtf(dx * dx + dz * dz);
      ai_turn_toward_yaw(n, direction_angle(dz, dx), 0.72f);
      if (dd <= 34.0f && fabsf(n->pos.y - dr->pos.y) <= 64.0f) {
        swat3_weapon_id pw = (swat3_weapon_id)dr->wpn;
        const struct swat3_weapon *wg = swat3_weapon_get(&sim->weapons, pw);
        n->primary_wpn = pw;
        n->primary_ammo = (wg && wg->ammo[0].capacity > 0u) ? wg->ammo[0].capacity : 15u;
        n->armed = 1;
        dr->active = 0u;
        if (sim->score.evidence_total > 0)
          sim->score.evidence_total--;
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        n->ai_target_p1 = 0u;
        n->state = SWAT3_NPC_ENGAGING;
        n->fire_cooldown = 10;
        swat3_sim_push_radio(sim, "Element: Suspect re-armed with dropped weapon!");
      } else {
        float spd = fminf(4.0f, dd);
        if (n->inj.leg_injury > 0)
          spd *= 1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f);
        if (dd > 1e-3f && !swat3_sim_walk(sim, &n->pos, (dx / dd) * spd, (dz / dd) * spd)) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
          n->ai_target_p1 = 0u;
        }
      }
      continue;
    }

    if (n->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER) {
      int hi = (int)n->ai_target_p1 - 1;
      struct swat3_npc *ht = (hi >= 0 && (size_t)hi < sim->nnpcs) ? &sim->npcs[hi] : NULL;
      if (!ht || !ht->active || !swat3_role_is_noncombatant(ht->role) ||
          ht->state == SWAT3_NPC_CUFFED || ht->state == SWAT3_NPC_INCAPACITATED ||
          !n->armed) {
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        n->ai_target_p1 = 0u;
        n->ai_timer = 0u;
      } else {
        struct swat3_vec3 swat_pos = n->pos;
        float swat_d = 1e9f;
        (void)ai_nearest_swat_pos(sim, n->pos, &swat_pos, &swat_d);
        if (swat_d > 1.0f)
          ai_turn_toward_yaw(n, direction_angle(swat_pos.z - n->pos.z, swat_pos.x - n->pos.x), 0.72f);
        float fx = cosf(n->yaw_rad), fz = sinf(n->yaw_rad);
        struct swat3_vec3 shield_pos = { n->pos.x + fx * 22.0f, n->pos.y, n->pos.z + fz * 22.0f };
        float hdx = shield_pos.x - ht->pos.x, hdz = shield_pos.z - ht->pos.z;
        float hd = sqrtf(hdx * hdx + hdz * hdz);
        if (hd > 4.0f) {
          float step = fminf(3.0f, hd);
          (void)swat3_sim_walk(sim, &ht->pos, (hdx / hd) * step, (hdz / hd) * step);
        }
        ht->yaw_rad = n->yaw_rad;
        ht->state = SWAT3_NPC_ALERTED;
        n->state = SWAT3_NPC_ALERTED;
        struct swat3_vec3 swat_eye = { swat_pos.x, swat_pos.y + 56.0f, swat_pos.z };
        if (swat_d <= 600.0f && ai_door_los(sim, n_eye, swat_eye, -1)) {
          if (swat_d < 120.0f) {
            if (n->ai_timer > 0u) n->ai_timer--;
          } else if (decitick && n->ai_timer > 0u) {
            n->ai_timer--;
          }
          if (n->ai_timer == 0u) {
            swat3_weapon_id hwid = swat3_npc_active_weapon(sim, n);
            const struct swat3_weapon *hgun = swat3_weapon_get(&sim->weapons, hwid);
            int ammo_idx = (hgun && hgun->ammo[0].type[0])
                         ? swat3_ballistics_find_ammo(&sim->ballistics, hgun->ammo[0].type) : 0;
            if (ammo_idx < 0) ammo_idx = 0;
            emit_ai_gunshot(sim, hwid, n->pos);
            swat3_ballistics_apply_hit(sim, (int)i, hi, ammo_idx, SWAT3_ZONE_CHEST,
                                       24.0f, 1.0f,
                                       (struct swat3_vec3){ ht->pos.x, ht->pos.y + 44.f, ht->pos.z },
                                       (struct swat3_vec3){ -fx, 0.0f, -fz });
            consume_npc_ammo(sim, i, n, hwid, hgun);
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
            n->ai_target_p1 = 0u;
            n->state = SWAT3_NPC_ENGAGING;
            n->fire_cooldown = 20;
            swat3_sim_push_radio(sim, "TOC: Suspect fired on hostage!");
          }
        }
        continue;
      }
    }

    swat3_weapon_id wid = swat3_npc_active_weapon(sim, n);
    const struct swat3_weapon *sgun = swat3_weapon_get(&sim->weapons, wid);
    float sniper_range = (sgun && (sgun->zoom >= 2.0f || ai_icontains(sgun->key, "win70")))
                       ? 3000.0f : 0.0f;
    const int tdm_sus = sim->mp.active_slots > 0u &&
                        sim->mp.gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH;
    const int player_targetable = sim->player.health > 0 &&
                                  (!tdm_sus || sim->mp.slots[0].team == 0u);
    const int sees_player = player_targetable &&
                            suspect_sees_officer(sim, n, n_eye, sim->player.pos,
                                                 p_eye, sim->player.flashlight_on, sniper_range);

    const struct swat3_npc *visible_officer = NULL;
    if (!sees_player) {
      float nearest = INFINITY;
      for (size_t k = 0; k < swat_officer_count; k++) {
        const struct swat3_npc *off = swat_officers[k].officer;
        if (tdm_sus && !off->friendly)
          continue;
        const float dx = off->pos.x - n->pos.x, dz = off->pos.z - n->pos.z;
        const float distance2 = dx * dx + dz * dz;
        if (distance2 >= nearest)
          continue;
        if (suspect_sees_officer(sim, n, n_eye, off->pos, swat_officers[k].eye,
                                 officer_light_is_on(sim, off), sniper_range)) {
          nearest = distance2;
          visible_officer = off;
        }
      }
    }

    int just_unhid = 0;
    if (n->ai_mode == SWAT3_AI_MODE_HIDING) {
      struct swat3_vec3 swat_pos = n->pos;
      float swat_d = 1e9f;
      (void)ai_nearest_swat_pos(sim, n->pos, &swat_pos, &swat_d);
      int close_swat = (swat_d <= 110.0f &&
                        ai_door_los(sim, n_eye,
                                    (struct swat3_vec3){ swat_pos.x, swat_pos.y + 56.f, swat_pos.z }, -1));
      int spotted = (sees_player || visible_officer) &&
                    dist_xz(n->pos, visible_officer ? visible_officer->pos : sim->player.pos) <= 160.0f;
      if (!close_swat && !spotted) {
        n->crouched = 1u;
        continue;
      }
      n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
      n->crouched = 0u;
      just_unhid = 1;
    }

    if (n->ai_mode == SWAT3_AI_MODE_FLEEING) {
      if (!n->armed && n->morale > los_thresh) {
        int di = ai_find_unsecured_drop(sim, n->pos, 160.0f);
        if (di >= 0) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_REARMING;
          n->ai_target_p1 = (uint8_t)(di + 1);
          continue;
        }
      }
      struct swat3_vec3 swat_pos = n->pos;
      float swat_d = 1e9f;
      (void)ai_nearest_swat_pos(sim, n->pos, &swat_pos, &swat_d);
      if (ai_walk_away(sim, n, swat_pos, 4.2f)) {
        n->ai_timer = 0u;
        if (swat_d > 520.0f && !sees_player && !visible_officer) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_BARRICADED;
          n->state = SWAT3_NPC_ALERTED;
        }
      } else {
        if (decitick && n->ai_timer < 250u) n->ai_timer++;
        if (n->ai_timer >= 10u) {
          n->ai_timer = 0u;
          if (n->armed) {
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_BARRICADED;
            n->state = SWAT3_NPC_ALERTED;
          } else {
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
            n->crouched = 1u;
            swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_HIDE);
          }
        }
      }
      continue;
    }

    if (sees_player || visible_officer) {
      const struct swat3_vec3 target = visible_officer ? visible_officer->pos : sim->player.pos;
      float target_d = dist_xz(n->pos, target);
      float tgt_yaw = direction_angle(target.z - n->pos.z, target.x - n->pos.x);
      ai_turn_toward_yaw(n, tgt_yaw, 0.72f);
      if (n->morale <= los_thresh) {
        ai_enter_surrender(sim, n, 0, NULL);
      } else if (swat3_sim_difficulty_active(sim) && !n->armed) {
        int di = ai_find_unsecured_drop(sim, n->pos, 160.0f);
        if (di >= 0) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_REARMING;
          n->ai_target_p1 = (uint8_t)(di + 1);
        } else if (!(n->spawn_flags & 32u)) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_FLEE);
        } else {
          ai_enter_surrender(sim, n, 0, NULL);
        }
      } else if (swat3_sim_difficulty_active(sim) && !just_unhid &&
                 n->armed && n->state != SWAT3_NPC_ENGAGING &&
                 n->starting_mode == 0u &&
                 !(n->ai_flags & SWAT3_AI_FLAG_WARNED) &&
                 target_d <= 480.0f && n->morale <= 0.85f) {
        int hi = ai_find_grab_hostage(sim, i, n->pos);
        if (hi >= 0) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_HOSTAGE_TAKER;
          n->ai_target_p1 = (uint8_t)(hi + 1);
          n->ai_timer = 40u;
          n->ai_flags |= SWAT3_AI_FLAG_WARNED;
          n->state = SWAT3_NPC_ALERTED;
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_HOSTAGE);
          swat3_sim_emit_npc_voice(sim, &sim->npcs[hi], SWAT3_VO_SCREAM);
          swat3_sim_push_radio(sim, "Suspect: Stay back or the hostage gets it!");
          continue;
        }
      }
      if (n->state == SWAT3_NPC_SURRENDERING || n->ai_mode == SWAT3_AI_MODE_REARMING ||
          n->ai_mode == SWAT3_AI_MODE_FLEEING || n->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER)
        continue;

      /* Alert nearby armed accomplices on first contact so rooms respond coherently. */
      if (i < SWAT3_MAX_NPCS) {
        sim->npc_alert_pos[i] = target;
        sim->npc_has_alert[i] = 1u;
      }
      if (!(n->ai_flags & SWAT3_AI_FLAG_HAD_LOS)) {
        swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_SPOTTED_SWAT);
        int c_n = swat3_sa_perception_cell_at(&sim->sa, n->pos);
        for (size_t k = 0; k < sim->nnpcs; k++) {
          if (k == i) continue;
          struct swat3_npc *ally = &sim->npcs[k];
          if (!ally->active || ally->role != SWAT3_ROLE_SUSPECT || ally->friendly ||
              ally->state >= SWAT3_NPC_SURRENDERING || !ally->armed)
            continue;
          if (fabsf(ally->pos.y - n->pos.y) > 120.0f) continue;
          int c_a = swat3_sa_perception_cell_at(&sim->sa, ally->pos);
          if (dist_xz(n->pos, ally->pos) <= 360.0f || (c_n >= 0 && c_a == c_n)) {
            if (ally->state < SWAT3_NPC_ALERTED)
              ally->state = SWAT3_NPC_ALERTED;
            if (k < SWAT3_MAX_NPCS) {
              sim->npc_alert_pos[k] = target;
              sim->npc_has_alert[k] = 1u;
            }
            if (!ally->crouched && ally->ai_mode == SWAT3_AI_MODE_NORMAL &&
                ally->state == SWAT3_NPC_ALERTED) {
              ai_turn_toward_yaw(ally, direction_angle(target.z - ally->pos.z,
                                                       target.x - ally->pos.x), 0.45f);
            }
          }
        }
      }

      if (swat3_sim_difficulty_active(sim) &&
          !(n->ai_flags & SWAT3_AI_FLAG_HAD_LOS) &&
          n->state != SWAT3_NPC_ENGAGING) {
        int react_cd = ai_suspect_react_ticks(sim, n, target_d, just_unhid);
        if (n->fire_cooldown < react_cd)
          n->fire_cooldown = react_cd;
      } else if (just_unhid && n->fire_cooldown < 10) {
        n->fire_cooldown = 10;
      }
      n->ai_flags |= SWAT3_AI_FLAG_HAD_LOS;
      n->ai_timer = 0u;
      n->state = SWAT3_NPC_ENGAGING;

      const int tgt_crouched = visible_officer ? visible_officer->crouched : sim->player.crouched;
      if (i < SWAT3_MAX_NPCS && sim->npc_reload_ticks[i] > 0u) {
        n->crouched = 1u;
        if (target_d < 220.0f && n->inj.leg_injury <= 60 && !(n->spawn_flags & 32u))
          (void)ai_walk_away(sim, n, target, 2.2f);
        continue;
      }

      if (!just_unhid && n->armed && target_d > 1.0f) {
        float ux = (target.x - n->pos.x) / target_d;
        float uz = (target.z - n->pos.z) / target_d;
        float leg_sc = (n->inj.leg_injury > 0)
                     ? (1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f)) : 1.0f;
        int covering = ai_count_covering_swat(sim, n->pos, 320.0f);
        if (n->health < 65 || covering >= 2) {
          if (n->morale < 0.45f && !(n->spawn_flags & 32u) &&
              target_d > 140.0f && !n->crouched) {
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
            swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_FLEE);
            continue;
          }
          struct swat3_vec3 tgt_eye = { target.x, target.y + (tgt_crouched ? 38.0f : 56.0f), target.z };
          float sgn = (((i ^ (sim->tick >> 5)) & 1u) != 0u) ? 1.0f : -1.0f;
          int took_cover = 0;
          for (int pass = 0; pass < 2 && !took_cover; pass++) {
            float dir_s = (pass == 0) ? sgn : -sgn;
            float sx = -uz * dir_s, sz = ux * dir_s;
            struct swat3_vec3 probe = n->pos;
            if (swat3_sim_walk_ai(sim, &probe, sx * 16.0f, sz * 16.0f, 36.0f)) {
              struct swat3_vec3 p_eye_c = { probe.x, probe.y + 52.0f, probe.z };
              if (!ai_door_los(sim, p_eye_c, tgt_eye, -1)) {
                (void)swat3_sim_walk_ai(sim, &n->pos, sx * (2.2f * leg_sc), sz * (2.2f * leg_sc), 36.0f);
                took_cover = 1;
              }
            }
          }
          if (!took_cover && n->ai_mode != SWAT3_AI_MODE_BARRICADED && target_d >= 110.0f)
            n->crouched = 1u;
        } else if (target_d < 92.0f && !n->crouched) {
          (void)ai_walk_steered(sim, &n->pos, -ux, -uz, 2.6f * leg_sc, 36.0f);
        } else if (n->ai_mode == SWAT3_AI_MODE_BARRICADED || target_d > 340.0f) {
          n->crouched = 1u;
        } else if (n->ai_mode == SWAT3_AI_MODE_NORMAL && n->inj.leg_injury <= 30 &&
                   n->fire_cooldown > 12 && ((sim->tick / 20u + i) % 5u) == 0u) {
          float sgn = (((sim->tick / 40u) + i) & 1u) ? 1.0f : -1.0f;
          (void)swat3_sim_walk_ai(sim, &n->pos, -uz * sgn * (1.4f * leg_sc),
                                  ux * sgn * (1.4f * leg_sc), 36.0f);
        }
      }

      if (n->fire_cooldown == 0 && (i >= SWAT3_MAX_NPCS || sim->npc_reload_ticks[i] == 0u) &&
          n->armed && (visible_officer ? visible_officer->health > 0 : sim->player.health > 0)) {
        n_eye = (struct swat3_vec3){ n->pos.x, n->pos.y + (n->crouched ? 36.0f : 52.0f), n->pos.z };
        target_d = dist_xz(n->pos, target);
        tgt_yaw = direction_angle(target.z - n->pos.z, target.x - n->pos.x);
        const float ydiff = ai_yaw_diff(tgt_yaw, n->yaw_rad);
        const struct swat3_vec3 tgt_eye = {
          target.x, target.y + (tgt_crouched ? 38.0f : 56.0f), target.z
        };
        const int tgt_fl = visible_officer ? visible_officer->flashlight_on
                                           : sim->player.flashlight_on;
        if (fabsf(ydiff) <= 0.65f &&
            ai_door_los(sim, n_eye, tgt_eye, -1) &&
            suspect_sees_officer(sim, n, n_eye, target, tgt_eye, tgt_fl, sniper_range)) {
          if (ai_friendly_suspect_blocking(sim, i, n_eye, tgt_eye)) {
            if (target_d > 1.0f) {
              float ux = (target.x - n->pos.x) / target_d;
              float uz = (target.z - n->pos.z) / target_d;
              if (!swat3_sim_walk_ai(sim, &n->pos, -uz * 2.0f, ux * 2.0f, 36.0f))
                (void)swat3_sim_walk_ai(sim, &n->pos, uz * 2.0f, -ux * 2.0f, 36.0f);
            }
            n->fire_cooldown = 8;
            continue;
          }
          if (!sgun) {
            wid = sim->weapons.suspect;
            sgun = swat3_weapon_get(&sim->weapons, wid);
          }
          uint8_t burst_idx = (i < SWAT3_MAX_NPCS) ? sim->npc_burst_left[i] : 0u;
          if (i < SWAT3_MAX_NPCS) {
            if (sim->npc_burst_left[i] > 0u)
              sim->npc_burst_left[i]--;
            else if (swat3_sim_difficulty_active(sim) && n->inj.arm_injury <= 30 &&
                     ai_weapon_is_auto(sgun) && target_d <= 480.0f && n->primary_ammo > 1u)
              sim->npc_burst_left[i] = (uint8_t)(1u + (ai_hash_u32((uint32_t)sim->tick,
                                                                   (uint32_t)i, n->primary_ammo) & 1u));
          }
          n->fire_cooldown = (i < SWAT3_MAX_NPCS && sim->npc_burst_left[i] > 0u)
                           ? 5 : ai_suspect_fire_cooldown(sim, n, sgun);
          emit_ai_gunshot(sim, wid, n->pos);
          float target_y = target.y + (tgt_crouched ? 28.0f : 44.0f);
          float aim_pitch = (target_d > 1.0f) ? direction_angle(target_y - n_eye.y, target_d) : 0.0f;
          n->pitch_rad = aim_pitch;
          float spread = ai_suspect_shot_spread(sim, n, sgun, burst_idx);
          uint32_t h1 = ai_hash_u32((uint32_t)sim->tick, (uint32_t)i, 0x9e3779b9u);
          uint32_t h2 = ai_hash_u32((uint32_t)sim->tick, (uint32_t)i, 0x85ebca6bu);
          float yaw_fire = n->yaw_rad + ai_signed_unit(h1) * spread;
          float pitch_fire = aim_pitch + ai_signed_unit(h2) * (spread * 0.70f);
          swat3_ballistics_fire(sim, (int)i, n_eye, yaw_fire, pitch_fire, sgun, 0, NULL);
          consume_npc_ammo(sim, i, n, wid, sgun);
        }
      }
    } else {
      if (n->ai_flags & SWAT3_AI_FLAG_HAD_LOS) {
        if (decitick && n->ai_timer < 250u) n->ai_timer++;
        uint8_t not_seen_limit = ms_to_deci_clamped(sim->ballistics.cfg.not_seen_delay_ms,
                                                    1.0f, 10u, 250u, 50u);
        if (n->ai_timer >= not_seen_limit) {
          n->ai_flags &= (uint8_t)~SWAT3_AI_FLAG_HAD_LOS;
          n->ai_timer = 0u;
          if (n->state == SWAT3_NPC_ENGAGING)
            n->state = SWAT3_NPC_ALERTED;
        }
      }
      if (n->state == SWAT3_NPC_PATROL && n->ai_mode == SWAT3_AI_MODE_NORMAL) {
        if (i < SWAT3_MAX_NPCS && sim->npc_patrol_pause[i] > 0u) {
          sim->npc_patrol_pause[i]--;
          uint32_t sh = ai_hash_u32((uint32_t)(sim->tick / 16u), (uint32_t)i, 5u);
          float scan = ((sh & 1u) ? 0.025f : -0.025f);
          ai_turn_toward_yaw(n, n->yaw_rad + scan, 0.035f);
        } else {
          float leg_sc = (n->inj.leg_injury > 0)
                       ? (1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f)) : 1.0f;
          float step = 1.6f * leg_sc;
          ai_open_nearby_doors(sim, n->pos, 52.0f);
          int moved = ai_walk_steered(sim, &n->pos, cosf(n->yaw_rad), sinf(n->yaw_rad), step, 36.0f);
          if (!moved || ((sim->tick + i * 19u) % 95u) == 0u) {
            if (i < SWAT3_MAX_NPCS) {
              sim->npc_patrol_pause[i] = (uint8_t)(25u +
                  (ai_hash_u32((uint32_t)sim->tick, (uint32_t)i, 3u) % 21u));
            }
            n->yaw_rad = ai_suspect_pick_patrol_yaw(sim, n, i, step);
          }
        }
      } else if (n->state == SWAT3_NPC_ALERTED) {
        if (n->ai_mode == SWAT3_AI_MODE_BARRICADED || n->starting_mode == 1u) {
          n->crouched = 1u;
          struct swat3_vec3 aim_pt = n->pos;
          if (i < SWAT3_MAX_NPCS && sim->npc_has_alert[i])
            aim_pt = sim->npc_alert_pos[i];
          else
            (void)ai_nearest_doorway_pos(sim, n->pos, 320.0f, &aim_pt);
          if (dist_xz(n->pos, aim_pt) > 4.0f)
            ai_turn_toward_yaw(n, direction_angle(aim_pt.z - n->pos.z, aim_pt.x - n->pos.x), 0.16f);
        } else if (i < SWAT3_MAX_NPCS && sim->npc_has_alert[i]) {
          struct swat3_vec3 ap = sim->npc_alert_pos[i];
          float ad = dist_xz(n->pos, ap);
          struct swat3_vec3 ap_eye = { ap.x, ap.y + 44.0f, ap.z };
          if (ad <= 110.0f || ai_door_los(sim, n_eye, ap_eye, -1)) {
            sim->npc_has_alert[i] = 0u;
          } else {
            float leg_sc = (n->inj.leg_injury > 0)
                         ? (1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f)) : 1.0f;
            float stop_r = 36.0f;
            struct swat3_vec3 wp = squad_move_goal(sim, n->pos, ap, &stop_r);
            float wdx = wp.x - n->pos.x, wdz = wp.z - n->pos.z;
            float wd = sqrtf(wdx * wdx + wdz * wdz);
            if (wd > 4.0f) {
              ai_open_nearby_doors(sim, n->pos, 54.0f);
              ai_turn_toward_yaw(n, direction_angle(wdz, wdx), 0.28f);
              if (!ai_walk_steered(sim, &n->pos, wdx / wd, wdz / wd, 2.0f * leg_sc, 36.0f))
                sim->npc_has_alert[i] = 0u;
            } else {
              sim->npc_has_alert[i] = 0u;
            }
          }
        } else if ((n->starting_mode == 2u || n->starting_mode == 3u) &&
                   n->ai_mode == SWAT3_AI_MODE_NORMAL) {
          float step = 2.0f * ((n->inj.leg_injury > 0)
                               ? (1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f)) : 1.0f);
          ai_open_nearby_doors(sim, n->pos, 52.0f);
          (void)ai_walk_steered(sim, &n->pos, cosf(n->yaw_rad), sinf(n->yaw_rad), step, 36.0f);
        } else if ((n->ai_flags & SWAT3_AI_FLAG_HAD_LOS) &&
                   n->ai_mode == SWAT3_AI_MODE_NORMAL && !n->crouched && n->armed) {
          struct swat3_vec3 swat_pos = n->pos;
          float swat_d = 1e9f;
          (void)ai_nearest_swat_pos(sim, n->pos, &swat_pos, &swat_d);
          if (swat_d > 1.0f && swat_d <= 480.0f) {
            ai_turn_toward_yaw(n, direction_angle(swat_pos.z - n->pos.z, swat_pos.x - n->pos.x), 0.22f);
            if (swat_d > 140.0f && swat_d <= 360.0f && n->starting_mode != 1u) {
              float step = 1.6f * ((n->inj.leg_injury > 0)
                                   ? (1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f)) : 1.0f);
              (void)ai_walk_steered(sim, &n->pos, cosf(n->yaw_rad), sinf(n->yaw_rad), step, 36.0f);
            }
          }
        }
      } else if (n->state == SWAT3_NPC_IDLE && n->ai_mode == SWAT3_AI_MODE_NORMAL &&
                 ((sim->tick + i * 7u) % 45u) == 0u) {
        struct swat3_vec3 dm = n->pos;
        if (ai_nearest_doorway_pos(sim, n->pos, 260.0f, &dm)) {
          float dyaw = direction_angle(dm.z - n->pos.z, dm.x - n->pos.x);
          uint32_t sh = ai_hash_u32((uint32_t)(sim->tick / 45u), (uint32_t)i, 1u);
          ai_turn_toward_yaw(n, dyaw + ai_signed_unit(sh) * 0.25f, 0.35f);
        }
      }
      /* Check hostile suspects returning fire against active friendly security guards */
      int best_f = -1;
      float best_fd = 900.0f;
      for (size_t k = 0; k < sim->nnpcs; k++) {
        const struct swat3_npc *f = &sim->npcs[k];
        if (!f->active || f->role != SWAT3_ROLE_SUSPECT || !f->friendly ||
            f->state == SWAT3_NPC_SURRENDERING || f->state == SWAT3_NPC_CUFFED ||
            f->state == SWAT3_NPC_INCAPACITATED)
          continue;
        float d = dist_xz(n->pos, f->pos);
        if (d > best_fd || fabsf(f->pos.y - n->pos.y) > 160.0f)
          continue;
        struct swat3_vec3 f_eye = { f->pos.x, f->pos.y + 52.0f, f->pos.z };
        if (ai_door_los(sim, n_eye, f_eye, -1) &&
            !ai_line_of_fire_blocked(sim, (int)i, (int)k, n_eye, f_eye)) {
          best_fd = d;
          best_f = (int)k;
        }
      }
      if (best_f >= 0) {
        const struct swat3_npc *f = &sim->npcs[best_f];
        const float desired_yaw = direction_angle(f->pos.z - n->pos.z, f->pos.x - n->pos.x);
        ai_turn_toward_yaw(n, desired_yaw, 0.72f);
        const float ydiff = ai_yaw_diff(desired_yaw, n->yaw_rad);
        n->state = SWAT3_NPC_ENGAGING;
        if (n->fire_cooldown == 0 && (i >= SWAT3_MAX_NPCS || sim->npc_reload_ticks[i] == 0u) &&
            n->armed && fabsf(ydiff) <= 0.65f) {
          if (!sgun) {
            wid = sim->weapons.suspect;
            sgun = swat3_weapon_get(&sim->weapons, wid);
          }
          n->fire_cooldown = ai_suspect_fire_cooldown(sim, n, sgun);
          emit_ai_gunshot(sim, wid, n->pos);
          float aim_pitch = (best_fd > 1.0f)
                          ? direction_angle((f->pos.y + 44.0f) - n_eye.y, best_fd) : 0.0f;
          n->pitch_rad = aim_pitch;
          swat3_ballistics_fire(sim, (int)i, n_eye, n->yaw_rad, aim_pitch, sgun, 0, NULL);
          consume_npc_ammo(sim, i, n, wid, sgun);
        }
      }
    }
  }
}
