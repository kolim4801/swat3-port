/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ai: 4-officer LAPD SWAT Element command AI & suspect/hostage morale FSM. */
#include "ai/ai.h"
#include "sim/ballistics.h"
#include "sim/items.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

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
                                   struct swat3_vec3 eye, struct swat3_vec3 tgt)
{
  if (sim->player.health > 0 && ai_seg_hits_cylinder(eye, tgt, sim->player.pos))
    return 1;
  for (size_t m = 0; m < sim->nnpcs; m++) {
    if ((int)m == shooter_idx)
      continue;
    const struct swat3_npc *n = &sim->npcs[m];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (n->role == SWAT3_ROLE_OFFICER || n->role == SWAT3_ROLE_HOSTAGE ||
        n->state == SWAT3_NPC_SURRENDERING || n->state == SWAT3_NPC_CUFFED) {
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
      if (p->num_verts < 3 || p->plane_idx >= sim->scn.nplanes || ai_nonblocking_poly(p))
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
                             sim->scn.indices, sim->scn.ncorners))
          return 0;
      }
    }
  }
  float sx = b.x - a.x, sz = b.z - a.z;
  for (size_t di = 0; di < sim->ndoors; di++) {
    if ((int)di == ignore_door)
      continue;
    const struct swat3_door *d = &sim->doors[di];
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

static void drop_suspect_weapon(struct swat3_sim *sim, struct swat3_npc *npc)
{
  if (!npc->armed)
    return;
  npc->armed = 0;
  if (npc->role == SWAT3_ROLE_OFFICER)
    return;
  if (sim->ndrops < SWAT3_MAX_DROPS) {
    struct swat3_dropped_evidence *d = &sim->drops[sim->ndrops++];
    d->active = 1;
    d->secured = 0;
    d->pos = npc->pos;
    d->pos.x += 14.0f * cosf(npc->yaw_rad);
    d->pos.z += 14.0f * sinf(npc->yaw_rad);
    d->wpn = sim->weapons.suspect;
    sim->score.evidence_total++;
  }
}

static void notify_event(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                         struct swat3_vec3 pos, swat3_weapon_id weapon,
                         const char *cue, float db_offset)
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
      n->yaw_rad = atan2f(h.arrival_dir.z, h.arrival_dir.x);

    if (kind == SWAT3_SA_FLASHBANG || kind == SWAT3_SA_BREACH_C2) {
      /* Acoustic concussive report alerts contacts; actual flash stun/surrender
       * requires 3D range & LOS in swat3_items_detonate_flashbang / detonate_c2. */
      if (n->state == SWAT3_NPC_IDLE || n->state == SWAT3_NPC_PATROL)
        n->state = SWAT3_NPC_ALERTED;
      continue;
    } else if (kind == SWAT3_SA_SHOUT) {
      if (n->role == SWAT3_ROLE_HOSTAGE) {
        n->morale = 0.0f;
        n->state = SWAT3_NPC_SURRENDERING;
        continue;
      }
      float drop = 0.32f;
      if (n->stun_sec > 0.0f)
        drop += 0.35f;
      if (dist_xz(pos, n->pos) < 180.0f)
        drop += 0.20f;
      if (sim->player.flashlight_on)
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
      drop_suspect_weapon(sim, n);
      swat3_sim_push_radio(sim, "Element: Suspect dropping weapon - hands up!");
    }
  }
}

void swat3_ai_notify_event(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                           struct swat3_vec3 pos)
{
  if (sim)
    notify_event(sim, kind, pos, sim->player.kit.active_wpn, NULL, 0.f);
}

void swat3_ai_notify_gunshot(struct swat3_sim *sim, const struct swat3_kit *kit,
                             struct swat3_vec3 pos)
{
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, kit->active_wpn);
  if (gun && gun->sound_mul > 0.f) {
    enum swat3_sa_event_kind kind = gun->suppressed ? SWAT3_SA_GUNSHOT_SUPPRESSED
                                                  : SWAT3_SA_GUNSHOT_UNSUPPRESSED;
    notify_event(sim, kind, pos, kit->active_wpn, gun->shot[kit->ammo_slot],
                 20.f * log10f(gun->sound_mul));
  }
}

static void emit_ai_gunshot(struct swat3_sim *sim, swat3_weapon_id weapon, struct swat3_vec3 pos)
{
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, weapon);
  if (gun && gun->sound_mul > 0.f)
    swat3_sim_emit_sound(sim, gun->suppressed ? SWAT3_SA_GUNSHOT_SUPPRESSED :
                         SWAT3_SA_GUNSHOT_UNSUPPRESSED, pos, weapon, gun->shot[0]);
}

void swat3_ai_step(struct swat3_sim *sim)
{
  if (!sim)
    return;
  const float dt = 1.0f / 30.0f;

  if (sim->active_cmd != SWAT3_CMD_BANG_CLEAR) {
    for (size_t di = 0; di < sim->ndoors; di++)
      sim->doors[di].bang_pending = 0;
  }

  /* 1. Step 4-man SWAT Element officers */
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
    if (off->human_controlled)
      continue;
    if (off->fire_cooldown > 0)
      off->fire_cooldown--;
    if (off->stun_sec > 0.0f || off->inj.gas_ticks > 0) {
      officer_slot++;
      continue;
    }

    /* Determine target point based on active Element command */
    struct swat3_vec3 goal = off->pos;
    int restrain_idx = -1;

    if (sim->active_cmd == SWAT3_CMD_RESTRAIN_SECURE) {
      float best_d = 1e9f;
      for (size_t k = 0; k < sim->nnpcs; k++) {
        if (sim->npcs[k].active &&
            sim->npcs[k].role != SWAT3_ROLE_OFFICER &&
            sim->npcs[k].state == SWAT3_NPC_SURRENDERING) {
          float d = dist_xz(off->pos, sim->npcs[k].pos);
          if (d < best_d) {
            best_d = d;
            restrain_idx = (int)k;
          }
        }
      }
      if (restrain_idx >= 0)
        goal = sim->npcs[restrain_idx].pos;
    }

    if (restrain_idx < 0) {
      if (sim->active_cmd == SWAT3_CMD_FALL_IN) {
        float back = 46.0f + (float)(officer_slot / 2) * 34.0f;
        float side = ((officer_slot & 1) ? 26.0f : -26.0f);
        float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
        float rx = fz, rz = -fx;
        goal.x = sim->player.pos.x - fx * back + rx * side;
        goal.y = sim->player.pos.y;
        goal.z = sim->player.pos.z - fz * back + rz * side;
      } else if (sim->active_cmd == SWAT3_CMD_MOVE_CLEAR ||
                 sim->active_cmd == SWAT3_CMD_OPEN_CLEAR ||
                 sim->active_cmd == SWAT3_CMD_BANG_CLEAR) {
        float side = ((float)officer_slot - 1.5f) * 22.0f;
        goal = sim->cmd_target;
        goal.x += side;
      }
    }

    float dx = goal.x - off->pos.x;
    float dz = goal.z - off->pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    if (d > 18.0f && sim->active_cmd != SWAT3_CMD_COVER_HOLD) {
      float spd = (sim->roe_mode == SWAT3_ROE_DYNAMIC) ? 4.8f : 3.2f;
      if (off->inj.leg_injury > 0)
        spd *= 1.0f - 0.5f * ((float)off->inj.leg_injury * 0.01f);
      if (spd > d)
        spd = d;
      off->pos.x += (dx / d) * spd;
      off->pos.z += (dz / d) * spd;
      off->yaw_rad = atan2f(dz, dx);
    }

    /* Auto-open closed doors blocking officer path during OPEN/BANG & CLEAR */
    if (sim->active_cmd == SWAT3_CMD_OPEN_CLEAR ||
        sim->active_cmd == SWAT3_CMD_BANG_CLEAR) {
      struct swat3_vec3 o_eye_d = { off->pos.x, off->pos.y + 58.f, off->pos.z };
      for (size_t di = 0; di < sim->ndoors; di++) {
        struct swat3_door *d_door = &sim->doors[di];
        if (d_door->locked) {
          d_door->bang_pending = 0;
          continue;
        }
        struct swat3_vec3 dmid = {
          0.5f * (d_door->hinge.x + d_door->latch.x),
          d_door->hinge.y,
          0.5f * (d_door->hinge.z + d_door->latch.z)
        };
        struct swat3_vec3 d_tgt = { dmid.x, dmid.y + 40.f, dmid.z };
        if (fabsf(off->pos.y - d_door->hinge.y) > 72.0f ||
            dist_xz(off->pos, d_door->hinge) >= 96.0f ||
            !ai_door_los(sim, o_eye_d, d_tgt, (int)di))
          continue;
        if (fabsf(d_door->max_deg) >= 10.0f &&
            fabsf(d_door->target_deg) < 10.0f &&
            dist_xz(off->pos, d_door->hinge) < 88.0f) {
          d_door->target_deg = d_door->max_deg;
          if (sim->active_cmd == SWAT3_CMD_BANG_CLEAR)
            d_door->bang_pending = 1;
        }
        float req_deg = fminf(60.0f, fabsf(d_door->max_deg) * 0.8f);
        if (sim->active_cmd == SWAT3_CMD_BANG_CLEAR && d_door->bang_pending &&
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

    /* Cuff adjacent surrendering contact & report to TOC */
    if (restrain_idx >= 0 && dist_xz(off->pos, sim->npcs[restrain_idx].pos) <= 42.0f) {
      struct swat3_npc *t = &sim->npcs[restrain_idx];
      t->state = SWAT3_NPC_CUFFED;
      t->reported_toc = 1;
      sim->score.toc_reports++;
      if (t->role == SWAT3_ROLE_SUSPECT)
        swat3_sim_push_radio(sim, "10-David to TOC: Suspect restrained, ready for evac.");
      else
        swat3_sim_push_radio(sim, "10-David to TOC: Civilian safe and secured.");
    }

    /* Secure nearby dropped weapons */
    for (size_t dr = 0; dr < sim->ndrops; dr++) {
      if (sim->drops[dr].active && !sim->drops[dr].secured &&
          dist_xz(off->pos, sim->drops[dr].pos) < 48.0f) {
        sim->drops[dr].secured = 1;
        sim->score.evidence_secured++;
      }
    }

    /* LAPD RoE: return fire ONLY on actively engaging armed suspects in LOS */
    for (size_t k = 0; k < sim->nnpcs; k++) {
      struct swat3_npc *s = &sim->npcs[k];
      if (!s->active || s->role != SWAT3_ROLE_SUSPECT ||
          s->state != SWAT3_NPC_ENGAGING || !s->armed)
        continue;
      struct swat3_vec3 o_eye = { off->pos.x, off->pos.y + 58.f, off->pos.z };
      struct swat3_vec3 s_eye = { s->pos.x, s->pos.y + 54.f, s->pos.z };
      if (off->fire_cooldown == 0 && off->stun_sec <= 0.0f &&
          !ai_line_of_fire_blocked(sim, (int)i, o_eye, s_eye) &&
          swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                           o_eye, off->yaw_rad, 120.0f, s_eye, 1)) {
        off->yaw_rad = atan2f(s->pos.z - off->pos.z, s->pos.x - off->pos.x);
        float aim_d = dist_xz(off->pos, s->pos);
        float aim_pitch = (aim_d > 1.0f) ? atan2f((s->pos.y + 44.0f) - o_eye.y, aim_d) : 0.0f;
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
  if (sim->player.health <= 0)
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
    int sees_player = swat3_sa_can_see(
        &sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
        n_eye, n->yaw_rad, 130.0f, p_eye, sim->player.flashlight_on);

    if (sees_player) {
      n->yaw_rad = atan2f(sim->player.pos.z - n->pos.z,
                          sim->player.pos.x - n->pos.x);
      if (n->role == SWAT3_ROLE_HOSTAGE) {
        if (dist_xz(n->pos, sim->player.pos) < 160.0f)
          n->state = SWAT3_NPC_SURRENDERING;
      } else {
        if (n->morale <= 0.32f) {
          n->state = SWAT3_NPC_SURRENDERING;
          drop_suspect_weapon(sim, n);
        } else {
          n->state = SWAT3_NPC_ENGAGING;
          if (n->fire_cooldown == 0 && n->armed && sim->player.health > 0) {
            n->fire_cooldown = 35 + (35 * (int)n->inj.arm_injury * 60) / 10000;
            emit_ai_gunshot(sim, sim->weapons.suspect, n->pos);
            float aim_d = dist_xz(n->pos, sim->player.pos);
            float target_y = sim->player.pos.y + (sim->player.crouched ? 28.0f : 44.0f);
            float aim_pitch = (aim_d > 1.0f) ? atan2f(target_y - n_eye.y, aim_d) : 0.0f;
            n->pitch_rad = aim_pitch;
            const struct swat3_weapon *sgun = swat3_weapon_get(&sim->weapons, sim->weapons.suspect);
            swat3_ballistics_fire(sim, (int)i, n_eye, n->yaw_rad, aim_pitch, sgun, 0, NULL);
          }
        }
      }
    }
  }
}
