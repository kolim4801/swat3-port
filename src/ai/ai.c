/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ai: 4-officer LAPD SWAT Element command AI & suspect/hostage morale FSM. */
#include "ai/ai.h"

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

static void drop_suspect_weapon(struct swat3_sim *sim, struct swat3_npc *npc)
{
  if (!npc->armed)
    return;
  npc->armed = 0;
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
      if (h.perceived_db > 78.0f) {
        n->stun_sec = 5.0f;
        n->morale -= 0.50f;
      } else {
        n->morale -= 0.20f;
      }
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

  /* 1. Step 4-man SWAT Element officers */
  int officer_slot = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *off = &sim->npcs[i];
    if (!off->active || off->role != SWAT3_ROLE_OFFICER || off->human_controlled ||
        off->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (off->fire_cooldown > 0)
      off->fire_cooldown--;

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
      if (spd > d)
        spd = d;
      off->pos.x += (dx / d) * spd;
      off->pos.z += (dz / d) * spd;
      off->yaw_rad = atan2f(dz, dx);
    }

    /* Auto-open closed doors blocking officer path during OPEN/BANG & CLEAR */
    if (sim->active_cmd == SWAT3_CMD_OPEN_CLEAR ||
        sim->active_cmd == SWAT3_CMD_BANG_CLEAR) {
      for (size_t di = 0; di < sim->ndoors; di++) {
        if (fabsf(sim->doors[di].target_deg) < 10.0f &&
            dist_xz(off->pos, sim->doors[di].hinge) < 88.0f) {
          sim->doors[di].target_deg = sim->doors[di].max_deg;
          if (sim->active_cmd == SWAT3_CMD_BANG_CLEAR && !sim->doors[di].breached) {
            sim->doors[di].breached = 1;
            swat3_ai_notify_event(sim, SWAT3_SA_FLASHBANG, sim->doors[di].hinge);
            swat3_sim_push_radio(sim, "Red Team: Flashbang out! Entry team moving!");
          }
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
      if (off->fire_cooldown == 0 &&
          swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                           o_eye, off->yaw_rad, 120.0f, s_eye, 1)) {
        off->yaw_rad = atan2f(s->pos.z - off->pos.z, s->pos.x - off->pos.x);
        off->fire_cooldown = 18;
        emit_ai_gunshot(sim, off->kit.active_wpn, off->pos);
        s->health -= 38;
        s->morale -= 0.25f;
        if (s->health <= 0) {
          s->health = 0;
          s->state = SWAT3_NPC_INCAPACITATED;
          drop_suspect_weapon(sim, s);
          swat3_sim_push_radio(sim, "Element: Suspect down! Need EMT at our pos.");
        }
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
        n->stun_sec > 0.0f)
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
            n->fire_cooldown = 35;
            emit_ai_gunshot(sim, sim->weapons.suspect, n->pos);
            sim->player.health -= 4;
            if (sim->player.health <= 0) {
              sim->player.health = 0;
              sim->score.officers_down++;
              swat3_sim_push_radio(sim, "TOC: 10-David is down! Officer needs evac!");
            }
          }
        }
      }
    }
  }
}
