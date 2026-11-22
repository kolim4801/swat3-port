/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ai: 4-officer LAPD SWAT Element command AI & suspect/hostage morale FSM. */
#include "ai/ai.h"
#include "sim/ballistics.h"
#include "sim/items.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Round the angle once at float precision. The ARM64 libm builds round
 * atan2f differently by one bit for some headings in the lockstep state. */
static float direction_angle(float y, float x)
{
  return (float)atan2((double)y, (double)x);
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

static int ai_door_los(const struct swat3_sim *sim, struct swat3_vec3 a,
                       struct swat3_vec3 b, int ignore_door)
{
  if (sim->loaded == 1 && sim->scn.polys && sim->scn.npolys > 0 &&
      sim->scn.planes && sim->scn.verts && sim->scn.indices) {
    for (uint32_t i = 0; i < sim->scn.npolys; i++) {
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
  float sx = b.x - a.x, sz = b.z - a.z;
  for (size_t di = 0; di < sim->ndoors; di++) {
    if ((int)di == ignore_door)
      continue;
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d))
      continue;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      if (swat3_door_sliding_segment_hit(sim, d, a, b, NULL, NULL))
        return 0;
      continue;
    }
    if (d->breached && fabsf(d->target_deg) > 25.f)
      continue;
    float rad = d->open_deg * (3.14159265f / 180.0f);
    float c = cosf(rad), s = sinf(rad);
    float lx = d->latch.x - d->hinge.x, lz = d->latch.z - d->hinge.z;
    float vx = lx * c - lz * s, vz = lx * s + lz * c;
    float det = vx * sz - vz * sx;
    if (fabsf(det) <= 1e-5f)
      continue;
    float dx = d->hinge.x - a.x, dz = d->hinge.z - a.z;
    float u = (vx * dz - vz * dx) / det;
    float w = (sx * dz - sz * dx) / det;
    if (u > 0.005f && u < 0.995f && w >= -0.02f && w <= 1.02f) {
      float hy = a.y + (b.y - a.y) * u;
      if (hy >= d->hinge.y - 4.0f && hy <= d->hinge.y + 88.0f)
        return 0;
    }
  }
  return 1;
}

static void consume_npc_ammo(struct swat3_sim *sim, struct swat3_npc *n,
                             swat3_weapon_id fired)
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
  }
  if (fired == n->primary_wpn && n->primary_ammo > 0u)
    n->primary_ammo--;
  else if (fired == n->secondary_wpn && n->secondary_ammo > 0u)
    n->secondary_ammo--;
  if (n->primary_ammo == 0u && n->secondary_ammo == 0u) {
    n->armed = 0;
    if (n->morale < 0.50f && !n->friendly) {
      n->state = SWAT3_NPC_SURRENDERING;
      swat3_sim_drop_npc_weapons(sim, n);
    }
  }
}

static void notify_event(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                         struct swat3_vec3 pos, swat3_weapon_id weapon,
                         const char *cue, float db_offset, int source_flashlight_on)
{
  if (!sim)
    return;
  swat3_sim_emit_sound(sim, kind, pos, weapon, cue);
  for (size_t i = 0; i < sim->nnpcs; i++) {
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

    if (kind == SWAT3_SA_FLASHBANG || kind == SWAT3_SA_BREACH_C2) {
      /* Acoustic concussive report alerts contacts; actual flash stun/surrender
       * requires 3D range & LOS in swat3_items_detonate_flashbang / detonate_c2. */
      if (n->state == SWAT3_NPC_IDLE || n->state == SWAT3_NPC_PATROL)
        n->state = SWAT3_NPC_ALERTED;
      continue;
    } else if (kind == SWAT3_SA_SHOUT) {
      if (swat3_role_is_noncombatant(n->role) || n->friendly) {
        n->morale = 0.0f;
        n->state = SWAT3_NPC_SURRENDERING;
        swat3_sim_drop_npc_weapons(sim, n);
        continue;
      }
      float drop = 0.32f;
      if (n->stun_sec > 0.0f)
        drop += 0.35f;
      if (dist_xz(pos, n->pos) < 180.0f)
        drop += 0.20f;
      if (source_flashlight_on)
        drop += 0.10f;
      n->morale -= drop;
    } else if (kind == SWAT3_SA_GUNSHOT_UNSUPPRESSED ||
               kind == SWAT3_SA_GUNSHOT_SUPPRESSED ||
               kind == SWAT3_SA_FOOTSTEP_RUN ||
               kind == SWAT3_SA_DOOR) {
      if (n->state == SWAT3_NPC_IDLE || n->state == SWAT3_NPC_PATROL)
        n->state = SWAT3_NPC_ALERTED;
    }

    if (n->morale < 0.0f)
      n->morale = 0.0f;
    if (n->morale <= 0.35f && n->state != SWAT3_NPC_SURRENDERING) {
      n->state = SWAT3_NPC_SURRENDERING;
      swat3_sim_drop_npc_weapons(sim, n);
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
  notify_event(sim, SWAT3_SA_SHOUT, officer->pos, officer->kit.active_wpn, NULL, 0.f,
               officer_light_is_on(sim, officer));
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
  if (fabsf(dy) > 36.f)
    return INFINITY;
  const float horizontal = dist_xz(from, to);
  from.y += 38.f;
  to.y += 38.f;
  if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, from, to))
    return INFINITY;
  if (horizontal > .01f) {
    /* Check body clearance either side of the center ray, especially at door jambs. */
    const float side_x = 15.f * (from.z - to.z) / horizontal;
    const float side_z = 15.f * (to.x - from.x) / horizontal;
    for (int side = -1; side <= 1; side += 2) {
      const struct swat3_vec3 a = {from.x + side * side_x, from.y, from.z + side * side_z};
      const struct swat3_vec3 b = {to.x + side * side_x, to.y, to.z + side * side_z};
      if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, a, b))
        return INFINITY;
    }
  }
  return hypotf(horizontal, dy);
}

static struct swat3_vec3 squad_move_goal(const struct swat3_sim *sim,
                                          struct swat3_vec3 from, struct swat3_vec3 goal,
                                          float *stop_radius)
{
  const size_t count = sim->squad_waypoint_count;
  if (count < 2 || isfinite(route_approach(sim, from, goal)))
    return goal;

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
  if (!isfinite(best))
    return goal;
  if (approach < 6.f && entry != exit)
    entry = entry < exit ? entry + 1 : entry - 1;
  *stop_radius = .25f;
  return points[entry].pos;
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

static enum swat3_elem_cmd officer_effective_cmd(const struct swat3_sim *sim,
                                                 int officer_slot,
                                                 struct swat3_vec3 *out_target)
{
  *out_target = sim->cmd_target;
  if (!(sim->swat4.flags & SWAT4_SIM_ACTIVE))
    return sim->active_cmd;
  int team_idx = ((officer_slot == 3 || officer_slot == 4) ||
                  (officer_slot > 4 && ((officer_slot - 1) & 2))) ? 1 : 0;
  if (sim->swat4.hold_cmd[0] != 0u || sim->swat4.hold_cmd[1 + team_idx] != 0u)
    return SWAT3_CMD_COVER_HOLD;
  uint8_t tc = sim->swat4.team_cmd[team_idx];
  if (tc >= 1u && tc <= (uint8_t)SWAT3_CMD_COUNT) {
    out_target->x = (float)sim->swat4.team_target_xz[team_idx][0];
    out_target->y = sim->player.pos.y;
    out_target->z = (float)sim->swat4.team_target_xz[team_idx][1];
    return (enum swat3_elem_cmd)(tc - 1u);
  }
  return sim->active_cmd;
}

void swat3_ai_step(struct swat3_sim *sim)
{
  if (!sim)
    return;
  const float dt = 1.0f / 30.0f;

  int any_bang = (sim->active_cmd == SWAT3_CMD_BANG_CLEAR) ||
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
  } human_officers[SWAT3_MAX_NPCS];
  size_t human_count = 0;

  /* 1. Step squad officers and record those controlled by peers. */
  int officer_slot = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *off = &sim->npcs[i];
    if (!off->active || off->role != SWAT3_ROLE_OFFICER ||
        off->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (off->stun_sec > 0.0f) {
      off->stun_sec -= dt;
      if (off->stun_sec < 0.0f)
        off->stun_sec = 0.0f;
    }
    if (off->human_controlled) {
      if (off->health > 0) {
        human_officers[human_count].officer = off;
        human_officers[human_count].eye = swat3_sim_officer_eye(off);
        human_count++;
      }
      continue;
    }
    if (off->fire_cooldown > 0)
      off->fire_cooldown--;
    if (off->stun_sec > 0.0f || off->inj.gas_ticks > 0) {
      officer_slot++;
      continue;
    }

    /* Determine target point based on active Element/Team command */
    int eff_slot = swat3_sim_officer_slot_of_npc(sim, i);
    if (eff_slot < 1)
      eff_slot = officer_slot + 1;
    struct swat3_vec3 cmd_tgt = sim->cmd_target;
    enum swat3_elem_cmd ocmd = officer_effective_cmd(sim, eff_slot, &cmd_tgt);
    struct swat3_vec3 goal = off->pos;
    int restrain_idx = -1;

    if (ocmd == SWAT3_CMD_RESTRAIN_SECURE) {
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
    }

    if (restrain_idx < 0) {
      if (ocmd == SWAT3_CMD_FALL_IN) {
        float back = 46.0f + (float)(officer_slot / 2) * 34.0f;
        float side = ((officer_slot & 1) ? 26.0f : -26.0f);
        float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
        float rx = fz, rz = -fx;
        goal.x = sim->player.pos.x - fx * back + rx * side;
        goal.y = sim->player.pos.y;
        goal.z = sim->player.pos.z - fz * back + rz * side;
      } else if (ocmd == SWAT3_CMD_MOVE_CLEAR ||
                 ocmd == SWAT3_CMD_OPEN_CLEAR ||
                 ocmd == SWAT3_CMD_BANG_CLEAR) {
        float side = ((float)officer_slot - 1.5f) * 22.0f;
        goal = cmd_tgt;
        goal.x += side;
      }
    }

    float stop_radius = 18.f;
    if (ocmd != SWAT3_CMD_COVER_HOLD)
      goal = squad_move_goal(sim, off->pos, goal, &stop_radius);
    float dx = goal.x - off->pos.x;
    float dz = goal.z - off->pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    if (d > stop_radius && ocmd != SWAT3_CMD_COVER_HOLD) {
      float spd = (sim->roe_mode == SWAT3_ROE_DYNAMIC) ? 4.8f : 3.2f;
      if (off->inj.leg_injury > 0)
        spd *= 1.0f - 0.5f * ((float)off->inj.leg_injury * 0.01f);
      if (spd > d)
        spd = d;
      const float step_x = (dx / d) * spd;
      const float step_z = (dz / d) * spd;
      if (!swat3_sim_walk(sim, &off->pos, step_x, step_z) &&
          step_x != 0 && step_z != 0 && !swat3_sim_walk(sim, &off->pos, step_x, 0))
        swat3_sim_walk(sim, &off->pos, 0, step_z);
      off->yaw_rad = direction_angle(dz, dx);
    }

    /* Auto-open closed doors blocking officer path during OPEN/BANG & CLEAR */
    if (ocmd == SWAT3_CMD_OPEN_CLEAR ||
        ocmd == SWAT3_CMD_BANG_CLEAR) {
      struct swat3_vec3 o_eye_d = { off->pos.x, off->pos.y + 58.f, off->pos.z };
      for (size_t di = 0; di < sim->ndoors; di++) {
        struct swat3_door *d_door = &sim->doors[di];
        if (d_door->locked || (d_door->door_flags & SWAT3_DOOR_WEDGED) ||
            swat3_door_is_trigger_only(d_door)) {
          d_door->bang_pending = 0;
          continue;
        }
        struct swat3_vec3 dmid = swat3_door_midpoint(sim, d_door);
        struct swat3_vec3 d_tgt = { dmid.x, dmid.y + 40.f, dmid.z };
        if (fabsf(off->pos.y - d_door->hinge.y) > 72.0f ||
            dist_xz(off->pos, d_door->hinge) >= 96.0f ||
            !ai_door_los(sim, o_eye_d, d_tgt, (int)di))
          continue;
        if (fabsf(d_door->max_deg) >= 10.0f &&
            fabsf(d_door->target_deg) < 10.0f &&
            dist_xz(off->pos, d_door->hinge) < 88.0f) {
          d_door->target_deg = d_door->max_deg;
          if (ocmd == SWAT3_CMD_BANG_CLEAR)
            d_door->bang_pending = 1;
        }
        float req_deg = fminf(60.0f, fabsf(d_door->max_deg) * 0.8f);
        if (ocmd == SWAT3_CMD_BANG_CLEAR && d_door->bang_pending &&
            fabsf(d_door->open_deg) >= req_deg &&
            off->kit.flashbangs > 0) {
          d_door->bang_pending = 0;
          off->kit.flashbangs--;
          off->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)off->kit.flashbangs;
          float dirx = dmid.x - off->pos.x, dirz = dmid.z - off->pos.z;
          float dl = sqrtf(dirx * dirx + dirz * dirz);
          struct swat3_vec3 bpos = d_door->hinge;
          if (dl > 1.f) {
            float push = 28.f;
            bpos = (struct swat3_vec3){
              dmid.x + (dirx / dl) * push, dmid.y, dmid.z + (dirz / dl) * push
            };
            if (!ai_door_los(sim, d_tgt,
                             (struct swat3_vec3){ bpos.x, bpos.y + 16.f, bpos.z },
                             (int)di)) {
              bpos = (struct swat3_vec3){
                dmid.x + (dirx / dl) * 8.f, dmid.y, dmid.z + (dirz / dl) * 8.f
              };
            }
          }
          swat3_items_detonate_flashbang(sim, bpos);
          swat3_sim_push_radio(sim, "Red Team: Flashbang out! Entry team moving!");
        }
      }
    }

    /* Cuff adjacent surrendering contact or evacuate downed officer & report to TOC */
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
    for (size_t k = 0; k < sim->nnpcs; k++) {
      struct swat3_npc *s = &sim->npcs[k];
      if (!s->active || s->role != SWAT3_ROLE_SUSPECT || s->friendly ||
          s->state != SWAT3_NPC_ENGAGING || !s->armed)
        continue;
      struct swat3_vec3 o_eye = { off->pos.x, off->pos.y + 58.f, off->pos.z };
      struct swat3_vec3 s_eye = { s->pos.x, s->pos.y + 54.f, s->pos.z };
      if (off->fire_cooldown == 0 && off->stun_sec <= 0.0f &&
          !ai_line_of_fire_blocked(sim, (int)i, (int)k, o_eye, s_eye) &&
          swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                           o_eye, off->yaw_rad, 120.0f, s_eye, 1)) {
        off->yaw_rad = direction_angle(s->pos.z - off->pos.z, s->pos.x - off->pos.x);
        float aim_d = dist_xz(off->pos, s->pos);
        float aim_pitch = (aim_d > 1.0f) ? direction_angle((s->pos.y + 44.0f) - o_eye.y, aim_d) : 0.0f;
        off->pitch_rad = aim_pitch;
        int marks = (sim->roster.officers && off->officer_id >= 1 &&
                     off->officer_id < SWAT3_ROSTER_COUNT)
                    ? (int)sim->roster.officers[off->officer_id].marksmanship : 10;
        if (marks < 0) marks = 0; else if (marks > 10) marks = 10;
        int base_cd = 75 - (57 * marks) / 10;
        off->fire_cooldown = base_cd + (base_cd * (int)off->inj.arm_injury * 60) / 10000;
        emit_ai_gunshot(sim, off->kit.active_wpn, off->pos);
        const struct swat3_weapon *og = swat3_weapon_get(&sim->weapons, off->kit.active_wpn);
        enum swat3_npc_state prev_st = s->state;
        swat3_ballistics_fire(sim, (int)i, o_eye, off->yaw_rad, aim_pitch, og,
                              off->kit.ammo_slot, NULL);
        if (s->state == SWAT3_NPC_INCAPACITATED && prev_st != SWAT3_NPC_INCAPACITATED)
          swat3_sim_push_radio(sim, "Element: Suspect down! Need EMT at our pos.");
        break;
      }
    }

    officer_slot++;
  }

  /* 2. Step Suspects & Hostages */
  if (sim->player.health <= 0 && human_count == 0)
    return;

  struct swat3_vec3 p_eye = {
    sim->player.pos.x, sim->player.pos.y + 58.0f, sim->player.pos.z
  };
  for (size_t i = 0; i < sim->nnpcs; i++) {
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

    if (n->state == SWAT3_NPC_CUFFED ||
        n->state == SWAT3_NPC_INCAPACITATED ||
        n->state == SWAT3_NPC_SURRENDERING ||
        n->stun_sec > 0.0f ||
        n->inj.gas_ticks > 0)
      continue;

    struct swat3_vec3 n_eye = { n->pos.x, n->pos.y + 56.0f, n->pos.z };
    if (swat3_role_is_noncombatant(n->role)) {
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
      if (near_swat)
        n->state = SWAT3_NPC_SURRENDERING;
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
        n->yaw_rad = direction_angle(h->pos.z - n->pos.z, h->pos.x - n->pos.x);
        n->state = SWAT3_NPC_ENGAGING;
        if (n->fire_cooldown == 0 && n->armed) {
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
          consume_npc_ammo(sim, n, wid);
        }
      } else if (n->state == SWAT3_NPC_ENGAGING) {
        n->state = SWAT3_NPC_ALERTED;
      }
      continue;
    }

    swat3_weapon_id wid = swat3_npc_active_weapon(sim, n);
    const struct swat3_weapon *sgun = swat3_weapon_get(&sim->weapons, wid);
    float sniper_range = (sgun && (sgun->zoom >= 2.0f || ai_icontains(sgun->key, "win70")))
                       ? 3000.0f : 0.0f;
    const int sees_player = sim->player.health > 0 &&
                            sees_human(sim, n, n_eye, sim->player.pos,
                                       p_eye, sim->player.flashlight_on, sniper_range);

    const struct swat3_npc *visible_officer = NULL;
    if (!sees_player) {
      float nearest = INFINITY;
      for (size_t k = 0; k < human_count; k++) {
        const struct swat3_npc *off = human_officers[k].officer;
        const float dx = off->pos.x - n->pos.x, dz = off->pos.z - n->pos.z;
        const float distance2 = dx * dx + dz * dz;
        if (distance2 >= nearest)
          continue;
        if (sees_human(sim, n, n_eye, off->pos, human_officers[k].eye,
                        officer_light_is_on(sim, off), sniper_range)) {
          nearest = distance2;
          visible_officer = off;
        }
      }
    }

    if (sees_player || visible_officer) {
      const struct swat3_vec3 target = visible_officer ? visible_officer->pos : sim->player.pos;
      n->yaw_rad = direction_angle(target.z - n->pos.z, target.x - n->pos.x);
      if (n->morale <= 0.32f) {
        n->state = SWAT3_NPC_SURRENDERING;
        swat3_sim_drop_npc_weapons(sim, n);
      } else {
        n->state = SWAT3_NPC_ENGAGING;
        if (n->fire_cooldown == 0 && n->armed &&
            (visible_officer ? visible_officer->health > 0 : sim->player.health > 0)) {
          if (!sgun) {
            wid = sim->weapons.suspect;
            sgun = swat3_weapon_get(&sim->weapons, wid);
          }
          n->fire_cooldown = 35 + (35 * (int)n->inj.arm_injury * 60) / 10000;
          emit_ai_gunshot(sim, wid, n->pos);
          float aim_d = dist_xz(n->pos, target);
          const int crouched = visible_officer ? visible_officer->crouched : sim->player.crouched;
          float target_y = target.y + (crouched ? 28.0f : 44.0f);
          float aim_pitch = (aim_d > 1.0f) ? direction_angle(target_y - n_eye.y, aim_d) : 0.0f;
          n->pitch_rad = aim_pitch;
          swat3_ballistics_fire(sim, (int)i, n_eye, n->yaw_rad, aim_pitch, sgun, 0, NULL);
          consume_npc_ammo(sim, n, wid);
        }
      }
    } else {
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
        n->yaw_rad = direction_angle(f->pos.z - n->pos.z, f->pos.x - n->pos.x);
        n->state = SWAT3_NPC_ENGAGING;
        if (n->fire_cooldown == 0 && n->armed) {
          if (!sgun) {
            wid = sim->weapons.suspect;
            sgun = swat3_weapon_get(&sim->weapons, wid);
          }
          n->fire_cooldown = 35 + (35 * (int)n->inj.arm_injury * 60) / 10000;
          emit_ai_gunshot(sim, wid, n->pos);
          float aim_pitch = (best_fd > 1.0f)
                          ? direction_angle((f->pos.y + 44.0f) - n_eye.y, best_fd) : 0.0f;
          n->pitch_rad = aim_pitch;
          swat3_ballistics_fire(sim, (int)i, n_eye, n->yaw_rad, aim_pitch, sgun, 0, NULL);
          consume_npc_ammo(sim, n, wid);
        }
      }
    }
  }
}
