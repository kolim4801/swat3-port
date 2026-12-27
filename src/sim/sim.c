/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sim: deterministic 30 Hz mission simulation, mission catalog, physics,
 * doors, weapons/ballistics (pure pose, never reading aim assist), and RoE. */
#include "sim/sim.h"
#include "sim/char_anim.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <SDL2/SDL_timer.h>

#include "ai/ai.h"
#include "core/grid_ray.h"
#include "core/loop.h"
#include "core/log.h"
#include "core/settings.h"
#include "fmt/mission.h"
#include "fmt/shell.h"
#include "fmt/swat4_ini.h"
#include "fmt/swat4_s4m.h"
#include "sim/objectives.h"
#include "sim/physics_fx.h"
#include "ai/tactical_graph.h"
#include "sim/swat4_equip.h"
#include "sim/tactical_hud.h"
#include "sim/text.h"
#include "sim/world_entities.h"

_Static_assert(sizeof(struct swat4_sim_state) == 20,
               "swat4_sim_state must remain exactly 20 bytes");
_Static_assert(sizeof(struct swat3_command_state) == 24,
               "swat3_command_state must remain exactly 24 bytes");
_Static_assert(sizeof(struct swat3_command_snap) == 8,
               "swat3_command_snap must remain 8 bytes");
_Static_assert(sizeof(struct swat3_npc) == 1252,
               "swat3_npc must stay 1252 bytes to fit 96 KiB snapshot");
_Static_assert(SWAT3_ORDER_COUNT <= 32,
               "tactical orders must fit in 5 bits");
_Static_assert(SWAT3_SUB_RESP_COUNT <= 8,
               "subordinate responses must fit in 3 bits");
_Static_assert(SWAT3_MAX_DOORS <= 254,
               "door_p1 must fit in uint8_t");
_Static_assert(sizeof(struct swat3_ai_snap) == 1444u,
               "swat3_ai_snap must remain 1444 bytes");
_Static_assert(sizeof(struct swat3_sim_snapshot) <=
               100180u + sizeof(struct swat3_mp_state) + sizeof(struct swat3_world_entities_snap) +
                   sizeof(struct swat3_tac_snap),
               "simulation snapshot exceeds the MP world-state budget");
_Static_assert(SWAT3_MAX_NPCS + 1 < SWAT3_MAX_SKIN_GSMS,
               "skin_gsms cache must exceed max active actors");
_Static_assert(SWAT3_MAX_WEAPONS <= INT16_MAX,
               "dropped weapon id must fit in int16_t");
_Static_assert(sizeof(struct swat3_dropped_evidence) == 16,
               "unexpected swat3_dropped_evidence padding");

static uint32_t next_spawn_rng(uint32_t *state)
{
  uint32_t z = (*state += 0x9e3779b9u);
  if (z == 0u)
    z = (*state += 0x9e3779b9u);
  z = (z ^ (z >> 16)) * 0x85ebca6bu;
  z = (z ^ (z >> 13)) * 0xc2b2ae35u;
  return z ^ (z >> 16);
}

static void clear_ai_runtime_state(struct swat3_sim *sim)
{
  memset(sim->player_trail, 0, sizeof sim->player_trail);
  sim->player_trail_count = 0u;
  sim->player_trail_head = 0u;
  memset(sim->officer_stuck_ticks, 0, sizeof sim->officer_stuck_ticks);
  memset(sim->npc_alert_pos, 0, sizeof sim->npc_alert_pos);
  memset(sim->npc_has_alert, 0, sizeof sim->npc_has_alert);
  memset(sim->npc_alert_kind, 0, sizeof sim->npc_alert_kind);
  memset(sim->npc_reroute_mask, 0, sizeof sim->npc_reroute_mask);
  memset(sim->npc_reroute_cell, 0, sizeof sim->npc_reroute_cell);
  memset(sim->npc_burst_left, 0, sizeof sim->npc_burst_left);
  memset(sim->npc_shots_in_mag, 0, sizeof sim->npc_shots_in_mag);
  memset(sim->npc_reload_ticks, 0, sizeof sim->npc_reload_ticks);
  memset(sim->npc_patrol_pause, 0, sizeof sim->npc_patrol_pause);
}

static int ai_pos_finite(struct swat3_vec3 p)
{
  return isfinite(p.x) && isfinite(p.y) && isfinite(p.z);
}

static struct swat3_vec3 sanitize_ai_pos(struct swat3_vec3 p)
{
  if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z))
    return (struct swat3_vec3){ 0.f, 0.f, 0.f };
  return (struct swat3_vec3){ p.x == 0.f ? 0.f : p.x,
                             p.y == 0.f ? 0.f : p.y,
                             p.z == 0.f ? 0.f : p.z };
}

static void reset_ai_runtime_state(struct swat3_sim *sim)
{
  clear_ai_runtime_state(sim);
  sim->player_trail[0] = sanitize_ai_pos(sim->player.pos);
  sim->player_trail_count = 1u;
}

static int is_active_ai_officer(const struct swat3_npc *npc)
{
  return npc->active && npc->role == SWAT3_ROLE_OFFICER && !npc->human_controlled;
}

static size_t trail_index(uint8_t head, size_t age)
{
  return (head + SWAT3_PLAYER_TRAIL_MAX - age) % SWAT3_PLAYER_TRAIL_MAX;
}

const char *swat3_sim_component(void)
{
  return "sim";
}

static char sm_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int sm_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (sm_lo(*a) != sm_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int sm_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle)
    return 0;
  size_t nl = strlen(needle);
  for (size_t i = 0; hay[i]; i++) {
    size_t k = 0;
    while (k < nl && hay[i + k] && sm_lo(hay[i + k]) == sm_lo(needle[k]))
      k++;
    if (k == nl)
      return 1;
  }
  return 0;
}

static int sm_nonblocking_poly(const struct swat3_scn_poly *p, int skip_clip)
{
  if (p->alpha < 40u)
    return 1;
  const char *t = p->tex_name;
  if (skip_clip && sm_icontains(t, "clip"))
    return 1;
  return sm_ieq(t, "portal") || sm_ieq(t, "hint") || sm_ieq(t, "skip") ||
         sm_ieq(t, "origin") || sm_ieq(t, "null") || sm_ieq(t, "nodraw") ||
         sm_ieq(t, "default") || sm_icontains(t, "trigger") ||
         sm_icontains(t, "windowbox");
}

int swat3_door_is_deleted(const struct swat3_door *d)
{
  return !d || (d->door_flags & SWAT3_DOOR_DELETED) != 0u;
}

int swat3_door_is_trigger_only(const struct swat3_door *d)
{
  return !d || (d->spawnflags & 64u) != 0u ||
         (d->door_flags & (SWAT3_DOOR_TARGET | SWAT3_DOOR_DELETED)) != 0u;
}

struct swat3_vec3 swat3_door_offset(const struct swat3_door *d)
{
  if (!d || !(d->door_flags & SWAT3_DOOR_SLIDING) || fabsf(d->max_deg) <= 1.0f)
    return (struct swat3_vec3){0};
  float frac = d->open_deg / d->max_deg;
  return (struct swat3_vec3){
    (d->latch.x - d->hinge.x) * frac,
    (d->latch.y - d->hinge.y) * frac,
    (d->latch.z - d->hinge.z) * frac
  };
}

struct swat3_vec3 swat3_door_midpoint(const struct swat3_sim *sim,
                                      const struct swat3_door *d)
{
  if (!d)
    return (struct swat3_vec3){0};
  if ((d->door_flags & SWAT3_DOOR_SLIDING) && sim && sim->loaded == 1 &&
      sim->scn.submodels && d->submodel_idx >= 0 &&
      (uint32_t)d->submodel_idx < sim->scn.nsubmodels) {
    const struct swat3_scn_submodel *sm = &sim->scn.submodels[d->submodel_idx];
    struct swat3_vec3 ofs = swat3_door_offset(d);
    return (struct swat3_vec3){
      0.5f * (sm->bmin.x + sm->bmax.x) + ofs.x,
      sm->bmin.y + ofs.y,
      0.5f * (sm->bmin.z + sm->bmax.z) + ofs.z
    };
  }
  return (struct swat3_vec3){
    0.5f * (d->hinge.x + d->latch.x),
    d->hinge.y,
    0.5f * (d->hinge.z + d->latch.z)
  };
}

int swat3_door_sliding_segment_hit(const struct swat3_sim *sim,
                                   const struct swat3_door *d,
                                   struct swat3_vec3 a, struct swat3_vec3 b,
                                   float *out_t, struct swat3_vec3 *out_nrm)
{
  if (!sim || !d || swat3_door_is_deleted(d) || !(d->door_flags & SWAT3_DOOR_SLIDING) ||
      sim->loaded != 1 || !sim->scn.submodels || d->submodel_idx < 0 ||
      (uint32_t)d->submodel_idx >= sim->scn.nsubmodels)
    return 0;
  const struct swat3_scn_submodel *sm = &sim->scn.submodels[d->submodel_idx];
  if (!sm->polys || !sm->planes || !sm->verts || !sm->indices)
    return 0;
  struct swat3_vec3 ofs = swat3_door_offset(d);
  struct swat3_vec3 ra = { a.x - ofs.x, a.y - ofs.y, a.z - ofs.z };
  struct swat3_vec3 rb = { b.x - ofs.x, b.y - ofs.y, b.z - ofs.z };
  if (sm->bmax.x >= sm->bmin.x && sm->bmax.y >= sm->bmin.y && sm->bmax.z >= sm->bmin.z) {
    if (fmaxf(ra.x, rb.x) < sm->bmin.x - 1.0f || fminf(ra.x, rb.x) > sm->bmax.x + 1.0f ||
        fmaxf(ra.y, rb.y) < sm->bmin.y - 1.0f || fminf(ra.y, rb.y) > sm->bmax.y + 1.0f ||
        fmaxf(ra.z, rb.z) < sm->bmin.z - 1.0f || fminf(ra.z, rb.z) > sm->bmax.z + 1.0f)
      return 0;
  }
  float best_t = 2.0f;
  struct swat3_vec3 best_nrm = {0};
  int hit = 0;
  for (uint32_t i = 0; i < sm->npolys; i++) {
    const struct swat3_scn_poly *p = &sm->polys[i];
    if (p->num_verts < 3 || p->plane_idx >= sm->nplanes || p->alpha < 40u)
      continue;
    const struct swat3_plane *pl = &sm->planes[p->plane_idx];
    float d0 = pl->nx * ra.x + pl->ny * ra.y + pl->nz * ra.z - pl->dist;
    float d1 = pl->nx * rb.x + pl->ny * rb.y + pl->nz * rb.z - pl->dist;
    float denom = d0 - d1;
    if (fabsf(denom) < 1e-4f)
      continue;
    if (!((d0 >= 0.f && d1 <= 0.f) || (d0 <= 0.f && d1 >= 0.f)))
      continue;
    float t = d0 / denom;
    if (!(t > 0.001f && t < best_t))
      continue;
    if (sm_nonblocking_poly(p, 1)) continue;
    struct swat3_vec3 hp = {
      ra.x + (rb.x - ra.x) * t, ra.y + (rb.y - ra.y) * t, ra.z + (rb.z - ra.z) * t
    };
    float x0 = 1e30f, y0 = 1e30f, z0 = 1e30f;
    float x1 = -1e30f, y1 = -1e30f, z1 = -1e30f;
    for (uint16_t k = 0; k < p->num_verts; k++) {
      uint32_t vi = sm->indices[p->first_corner + k];
      if (vi >= sm->nverts) continue;
      struct swat3_vec3 v = sm->verts[vi];
      if (v.x < x0) x0 = v.x;
      if (v.x > x1) x1 = v.x;
      if (v.y < y0) y0 = v.y;
      if (v.y > y1) y1 = v.y;
      if (v.z < z0) z0 = v.z;
      if (v.z > z1) z1 = v.z;
    }
    if (hp.x >= x0 - 1.f && hp.x <= x1 + 1.f &&
        hp.y >= y0 - 1.f && hp.y <= y1 + 1.f &&
        hp.z >= z0 - 1.f && hp.z <= z1 + 1.f) {
      best_t = t;
      float sgn = (d0 >= 0.f) ? 1.f : -1.f;
      best_nrm = (struct swat3_vec3){ pl->nx * sgn, pl->ny * sgn, pl->nz * sgn };
      hit = 1;
    }
  }
  if (hit) {
    if (out_t) *out_t = best_t;
    if (out_nrm) *out_nrm = best_nrm;
  }
  return hit;
}


static int parse_v3(const char *s, struct swat3_vec3 *out)
{
  if (!s || !*s)
    return -1;
  float x = 0.f, y = 0.f, z = 0.f;
  if (sscanf(s, "%f %f %f", &x, &y, &z) == 3) {
    out->x = x; out->y = y; out->z = z;
    return 0;
  }
  return -1;
}

const char *swat3_cmd_name(enum swat3_elem_cmd c)
{
  switch (c) {
  case SWAT3_CMD_FALL_IN:         return "1. Fall In (Stack)";
  case SWAT3_CMD_MOVE_CLEAR:      return "2. Move & Clear";
  case SWAT3_CMD_OPEN_CLEAR:      return "3. Open & Clear";
  case SWAT3_CMD_BANG_CLEAR:      return "4. Bang & Clear";
  case SWAT3_CMD_COVER_HOLD:      return "5. Cover & Hold";
  case SWAT3_CMD_RESTRAIN_SECURE: return "6. Restrain & Evac";
  default:                        return "";
  }
}

void swat3_sim_emit_sound(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                           struct swat3_vec3 pos, int weapon, const char *radio)
{
  if (sim && sim->sound_sink)
    sim->sound_sink(sim->sound_ctx, kind, pos, weapon, radio);
}

void swat3_sim_push_vfx(struct swat3_sim *sim, enum swat3_vfx_kind kind,
                        const char *sprite, struct swat3_vec3 pos,
                        struct swat3_vec3 normal, float radius,
                        uint16_t duration_ticks)
{
  if (!sim || kind == SWAT3_VFX_NONE)
    return;
  size_t idx = sim->vfx_cursor % SWAT3_MAX_VFX_BURSTS;
  sim->vfx_cursor = (sim->vfx_cursor + 1u) % SWAT3_MAX_VFX_BURSTS;
  if (sim->nvfx < SWAT3_MAX_VFX_BURSTS)
    sim->nvfx++;
  struct swat3_vfx_burst *vb = &sim->vfx[idx];
  memset(vb, 0, sizeof *vb);
  vb->active = 1u;
  vb->kind = (uint8_t)kind;
  vb->duration_ticks = duration_ticks ? duration_ticks : 1u;
  vb->start_tick = sim->tick;
  vb->radius = radius;
  vb->pos = pos;
  vb->normal = normal;
  if (sprite && *sprite) {
    size_t sl = strlen(sprite);
    if (sl >= sizeof vb->sprite)
      sl = sizeof vb->sprite - 1u;
    memcpy(vb->sprite, sprite, sl);
    vb->sprite[sl] = '\0';
  }
}

static void push_radio_text_only(struct swat3_sim *sim, const char *msg)
{
  if (!sim || !msg)
    return;
  for (int i = 0; i < 3; i++)
    memcpy(sim->radio_log[i], sim->radio_log[i + 1], sizeof sim->radio_log[0]);
  size_t ml = strlen(msg);
  if (ml >= sizeof sim->radio_log[3])
    ml = sizeof sim->radio_log[3] - 1u;
  if (ml > 0u)
    memcpy(sim->radio_log[3], msg, ml);
  sim->radio_log[3][ml] = '\0';
}

void swat3_sim_push_radio(struct swat3_sim *sim, const char *msg)
{
  if (!sim || !msg)
    return;
  push_radio_text_only(sim, msg);
  swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, sim->player.pos, -1, msg);
}

void swat3_sim_emit_npc_voice(struct swat3_sim *sim, const struct swat3_npc *n,
                              enum swat3_npc_voice_event ev)
{
  if (!sim || !sim->sound_sink || !n || !n->active)
    return;
  int npc_idx = (n >= sim->npcs && n < sim->npcs + sim->nnpcs)
              ? (int)(n - sim->npcs) : 0;
  char msg[96];
  if ((sim->swat4.flags & SWAT4_SIM_ACTIVE) != 0u) {
    const char *folder = NULL;
    if (n->role == SWAT3_ROLE_OFFICER) {
      int slot = swat3_sim_officer_slot_of_npc(sim, (size_t)npc_idx);
      switch (slot) {
      case 1: folder = "OfficerRedOne"; break;
      case 2: folder = "OfficerRedTwo"; break;
      case 3: folder = "OfficerBlueOne"; break;
      case 4: folder = "OfficerBlueTwo"; break;
      default: folder = "TeamLead"; break;
      }
    } else if (n->char_id[0]) {
      folder = n->char_id;
    } else {
      folder = (n->role == SWAT3_ROLE_SUSPECT) ? "MaleSuspect1" : "MaleHostage1";
    }
    const char *s4ev = "AnnouncedSpottedOfficer";
    switch (ev) {
    case SWAT3_VO_SPOTTED_SWAT:  s4ev = "AnnouncedSpottedOfficer"; break;
    case SWAT3_VO_NON_COMPLIANT: s4ev = "AnnouncedNonCompliant"; break;
    case SWAT3_VO_SURRENDER:     s4ev = "AnnouncedCompliant"; break;
    case SWAT3_VO_FLEE:          s4ev = "AnnouncedFlee"; break;
    case SWAT3_VO_HIDE:
      s4ev = (n->role == SWAT3_ROLE_SUSPECT) ? "AnnouncedBarricade" : "AnnouncedFlee";
      break;
    case SWAT3_VO_HOSTAGE:       s4ev = "ThreatenedHostage"; break;
    case SWAT3_VO_SCREAM:        s4ev = "Screamed"; break;
    case SWAT3_VO_BANG:          s4ev = "ReactedBang"; break;
    case SWAT3_VO_GAS:           s4ev = "ReactedPepper"; break;
    case SWAT3_VO_STING:         s4ev = "ReactedSting"; break;
    case SWAT3_VO_TASER:         s4ev = "ReactedTaser"; break;
    case SWAT3_VO_BEANBAG:       s4ev = "ReactedBeanBag"; break;
    case SWAT3_VO_INJURED:
      s4ev = (n->health <= 35) ? "ReactedInjuryIntense" : "ReactedInjuryNormal";
      break;
    case SWAT3_VO_DOWN:          s4ev = "ReactedDown"; break;
    case SWAT3_VO_RESTRAINED:    s4ev = "AnnouncedRestrained"; break;
    }
    snprintf(msg, sizeof msg, "@S4VO:%.31s:%.40s", folder, s4ev);
    swat3_sim_emit_sound(sim, SWAT3_SA_SHOUT, n->pos, npc_idx, msg);
    return;
  }

  /* SWAT 3 (.scn) original 3-letter actor class + verb cue */
  char cls[4] = "BG1";
  if (n->role == SWAT3_ROLE_OFFICER) {
    memcpy(cls, "TAC", 4);
  } else {
    const char *src = n->char_id;
    if ((!src || strlen(src) < 3u) && n->skin_idx >= 0 &&
        (uint32_t)n->skin_idx < sim->roster.nskins) {
      const struct swat3_skin_def *sk = &sim->roster.skins[n->skin_idx];
      src = sk->lod0[0] ? sk->lod0 : sk->id;
    }
    if (src && strlen(src) >= 3u &&
        (src[3] == '\0' || src[3] == '_' || src[3] == '.')) {
      for (int k = 0; k < 3; k++) {
        char ch = src[k];
        cls[k] = (ch >= 'a' && ch <= 'z') ? (char)(ch - 32) : ch;
      }
      cls[3] = '\0';
    } else if (swat3_role_is_noncombatant(n->role)) {
      int fem = sm_icontains(n->name, "fem") || sm_icontains(n->name, "woman") ||
                sm_icontains(n->name, "girl") || sm_icontains(n->name, "waitress") ||
                sm_icontains(n->name, "nurse");
      memcpy(cls, fem ? "FH1" : "MH1", 4);
    }
  }
  const char *s3v = "ENCOUNTER";
  switch (ev) {
  case SWAT3_VO_SPOTTED_SWAT:  s3v = "ENCOUNTER"; break;
  case SWAT3_VO_NON_COMPLIANT: s3v = "NO_COMPLY"; break;
  case SWAT3_VO_SURRENDER:     s3v = "SURRENDER"; break;
  case SWAT3_VO_FLEE:          s3v = "FLEE"; break;
  case SWAT3_VO_HIDE:          s3v = "HIDE"; break;
  case SWAT3_VO_HOSTAGE:       s3v = "HOSTAGE"; break;
  case SWAT3_VO_SCREAM:        s3v = "HOSTAGE"; break;
  case SWAT3_VO_BANG:          s3v = "BANG"; break;
  case SWAT3_VO_GAS:           s3v = "GAS"; break;
  case SWAT3_VO_STING:         s3v = "BANG"; break;
  case SWAT3_VO_TASER:         s3v = "SHOT"; break;
  case SWAT3_VO_BEANBAG:       s3v = "SHOT"; break;
  case SWAT3_VO_INJURED:       s3v = "SHOT"; break;
  case SWAT3_VO_DOWN:
    s3v = (n->role == SWAT3_ROLE_OFFICER) ? "OFFICER_DOWN" : "DOWN";
    break;
  case SWAT3_VO_RESTRAINED:    s3v = "RESTRAIN"; break;
  }
  snprintf(msg, sizeof msg, "@NPC3:%s:%s", cls, s3v);
  swat3_sim_emit_sound(sim, SWAT3_SA_SHOUT, n->pos, npc_idx, msg);
}

static void try_load_gsm_asset(struct swat3_vfs *vfs, const char *name,
                               struct swat3_gsm *out, int *flag)
{
  *flag = 0;
  if (!vfs)
    return;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (swat3_vfs_slurp_basename(vfs, name, &buf, &len) == 0) {
    if (swat3_fmt_load_gsm(buf, len, out) == 0)
      *flag = 1;
    free(buf);
  }
}

#define SHARED_PRESENTATION "shared/presentation/v1/"

#define MAP_MATERIAL_DIR "shared/maps/v1/"

static int check_map_materials(struct swat3_vfs *vfs, const struct swat3_scn_poly *faces,
                                size_t count, const char **seen, size_t *nseen,
                                size_t capacity)
{
  for (size_t i = 0; i < count; i++) {
    const char *path = faces[i].tex_name;
    if (strncmp(path, MAP_MATERIAL_DIR, sizeof MAP_MATERIAL_DIR - 1) != 0)
      continue;
    size_t material = 0;
    while (material < *nseen && strcmp(path, seen[material]) != 0)
      material++;
    if (material < *nseen)
      continue;

    const char *leaf = path + sizeof MAP_MATERIAL_DIR - 1;
    size_t name_len = strlen(leaf);
    uint8_t *data;
    size_t len;
    if (name_len <= 4 || strcmp(leaf + name_len - 4, ".bmp") != 0 ||
        strpbrk(leaf, "/\\") || swat3_vfs_slurp(vfs, path, &data, &len) != 0) {
      swat3_log(SWAT3_LOG_ERROR, "sim", "missing or invalid map material: %s", path);
      return -1;
    }
    struct swat3_image img = {0};
    int rc = swat3_fmt_load_bmp(data, len, 1, &img);
    free(data);
    swat3_fmt_free_image(&img);
    if (rc != 0) {
      swat3_log(SWAT3_LOG_ERROR, "sim", "could not decode map material: %s", path);
      return -1;
    }
    if (*nseen < capacity)
      seen[(*nseen)++] = path;
  }
  return 0;
}

static int validate_map_materials(struct swat3_vfs *vfs, const struct swat3_scn *scn)
{
  /* Remember the set across both static geometry and moving brushes. */
  const char *seen[64];
  size_t nseen = 0, capacity = sizeof seen / sizeof seen[0];
  if (check_map_materials(vfs, scn->polys, scn->npolys, seen, &nseen, capacity))
    return -1;
  for (uint32_t i = 0; i < scn->nsubmodels; i++)
    if (check_map_materials(vfs, scn->submodels[i].polys, scn->submodels[i].npolys,
                            seen, &nseen, capacity))
      return -1;
  return 0;
}

static int load_shared_mesh(struct swat3_vfs *vfs, const char *path, struct swat3_gsm *mesh)
{
  uint8_t *data;
  size_t len;
  if (swat3_vfs_slurp(vfs, path, &data, &len) != 0)
    return -1;
  int rc = swat3_fmt_load_gsm(data, len, mesh);
  free(data);
  if (rc || !mesh->ntris || !mesh->ntex)
    goto fail;

  for (size_t i = 0; i < mesh->ntex; i++) {
    char texture[sizeof mesh->tex_names[0]];
    const char *name = mesh->tex_names[i];
    int size = snprintf(texture, sizeof texture, SHARED_PRESENTATION "materials/%s", name);
    if (strncmp(name, "sp1_", 4) != 0 || size < 0 || (size_t)size >= sizeof texture ||
        swat3_vfs_slurp(vfs, texture, &data, &len) != 0)
      goto fail;
    struct swat3_image img = {0};
    rc = swat3_fmt_load_bmp(data, len, 0, &img);
    free(data);
    if (rc)
      goto fail;
    swat3_fmt_free_image(&img);
    memcpy(mesh->tex_names[i], texture, (size_t)size + 1);
  }
  return 0;

fail:
  swat3_fmt_free_gsm(mesh);
  return -1;
}

static int load_shared_cycle(struct swat3_sim *sim, const char *path,
                             enum swat3_character_anim kind)
{
  uint8_t *data;
  size_t len;
  if (swat3_vfs_slurp(sim->vfs, path, &data, &len) != 0)
    return -1;
  const struct swat3_gsm *meshes[] = {&sim->gsm_officer, &sim->gsm_suspect, &sim->gsm_hostage};
  int result = 0;
  for (size_t role = 0; role < sizeof meshes / sizeof meshes[0]; role++) {
    struct swat3_gsa *anim = &sim->character_anims[role][kind];
    const struct swat3_gsm *mesh = meshes[role];
    if (swat3_fmt_load_gsa(data, len, anim) || anim->nbones != mesh->nbones) {
      result = -1;
      break;
    }
    for (uint16_t j = 0; j < anim->nbones; j++) {
      if (strcmp(anim->bones[j].name, mesh->bones[j].name) != 0) {
        result = -1;
        break;
      }
    }
    if (result)
      break;
  }
  free(data);
  return result;
}

/* The marker selects the complete shared role set for the running game. */
static int load_shared_characters(struct swat3_sim *sim)
{
  uint8_t *marker;
  size_t len;
  if (swat3_vfs_slurp(sim->vfs, SHARED_PRESENTATION "actors.ready", &marker, &len) != 0)
    return 0;
  free(marker);

  struct {
    const char *path;
    struct swat3_gsm *mesh;
    int *loaded;
  } roles[] = {
    {SHARED_PRESENTATION "models/officer.gsm", &sim->gsm_officer, &sim->has_gsm_officer},
    {SHARED_PRESENTATION "models/suspect.gsm", &sim->gsm_suspect, &sim->has_gsm_suspect},
    {SHARED_PRESENTATION "models/civilian.gsm", &sim->gsm_hostage, &sim->has_gsm_hostage}
  };
  for (size_t i = 0; i < sizeof roles / sizeof roles[0]; i++) {
    if (load_shared_mesh(sim->vfs, roles[i].path, roles[i].mesh) != 0) {
      swat3_log(SWAT3_LOG_ERROR, "sim", "invalid shared character asset: %s", roles[i].path);
      return -1;
    }
    *roles[i].loaded = 1;
  }
  if (load_shared_cycle(sim, SHARED_PRESENTATION "animations/idle.gsa", SWAT3_CHAR_IDLE) ||
      load_shared_cycle(sim, SHARED_PRESENTATION "animations/walk.gsa", SWAT3_CHAR_WALK)) {
    swat3_log(SWAT3_LOG_ERROR, "sim", "invalid shared character animation");
    return -1;
  }
  for (size_t i = 0; i < sizeof roles / sizeof roles[0]; i++) {
    sim->character_transitions[i][SWAT3_CHAR_IDLE][SWAT3_CHAR_WALK] = .15f;
    sim->character_transitions[i][SWAT3_CHAR_WALK][SWAT3_CHAR_IDLE] = .15f;
  }
  sim->has_shared_characters = 1;
  return 0;
}

enum shared_gear_model {
  SHARED_CARBINE, SHARED_COMPACT, SHARED_QUIET, SHARED_HEAVY, SHARED_SIDEARM
};

static int load_shared_equipment(struct swat3_sim *sim)
{
  uint8_t *marker;
  size_t len;
  if (swat3_vfs_slurp(sim->vfs, SHARED_PRESENTATION "gear.ready", &marker, &len) != 0)
    return 0;
  free(marker);
  static const char *const names[SWAT3_SHARED_GEAR_MODELS] = {
    [SHARED_CARBINE] = "carbine", [SHARED_COMPACT] = "compact",
    [SHARED_QUIET] = "quiet", [SHARED_HEAVY] = "heavy", [SHARED_SIDEARM] = "sidearm"
  };
  if (!sim->has_shared_characters || sim->gsm_officer.ngrippers == 0 ||
      sim->gsm_suspect.ngrippers == 0) {
    swat3_log(SWAT3_LOG_ERROR, "sim", "shared equipment needs the shared character rig");
    return -1;
  }
  for (size_t i = 0; i < SWAT3_SHARED_GEAR_MODELS; i++) {
    char path[96];
    snprintf(path, sizeof path, SHARED_PRESENTATION "gear/%s.gsm", names[i]);
    struct swat3_gsm *mesh = &sim->shared_gear[i];
    if (load_shared_mesh(sim->vfs, path, mesh) != 0 || mesh->ngrips != 1 ||
        strcmp(mesh->grips[0].name, "Grip0") != 0) {
      swat3_log(SWAT3_LOG_ERROR, "sim", "invalid shared equipment model: %s", path);
      return -1;
    }
  }
  sim->has_shared_equipment = 1;
  return 0;
}

const struct swat3_gsm *swat3_sim_weapon_mesh(const struct swat3_sim *sim,
                                               swat3_weapon_id weapon)
{
  if (!sim)
    return NULL;
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, weapon);
  if (!gun)
    return NULL;
  if (!sim->has_shared_equipment)
    return sim->has_gsm_wpn[weapon] ? &sim->gsm_wpns[weapon] : NULL;

  enum shared_gear_model model = SHARED_CARBINE;
  if (gun->gun_class == SWAT3_GUN_PISTOL)
    model = SHARED_SIDEARM;
  else if (gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS)
    model = SHARED_HEAVY;
  else if (gun->suppressed)
    model = SHARED_QUIET;
  else if (sm_ieq(gun->key, "mp5"))
    model = SHARED_COMPACT;
  return &sim->shared_gear[model];
}

static void load_character_anims(struct swat3_sim *sim)
{
  const struct swat3_gsm *meshes[]={&sim->gsm_officer,&sim->gsm_suspect,&sim->gsm_hostage};
  for(int role=0;role<3;role++) {
    unsigned bones=meshes[role]->nbones;
    const char *prefix=bones==52?"SWT":bones==37?"TAC":bones==34?"BF1":NULL;
    if(!prefix)continue;
    const char *suffix[]={"Base_0","Move_F_Slow",bones==52?"Rifle_Aim_High":"Rifle_Aim",
        "Rifle_Aim_Low", "Handcuffs_Use", "Comply", "Secure_Base_0", bones==52?"Base_Die":"Die_F"};
    char names[SWAT3_CHAR_ANIM_COUNT][96];
    for (int j=0;j<SWAT3_CHAR_ANIM_COUNT;j++)
      snprintf(names[j],sizeof names[j],"%s_%s",prefix,suffix[j]);
    char data_name[96];snprintf(data_name,sizeof data_name,"%s_data.dat",prefix);
    uint8_t *data=NULL;size_t data_len=0;
    if (!swat3_vfs_slurp_basename(sim->vfs,data_name,&data,&data_len)) {
      struct swat3_dat_table table;
      if (!swat3_fmt_parse_dat((const char *)data,data_len,&table)) {
        /* The default establishes the table; exact pairs override it even
         * if a mod places its default row after the pair-specific rows. */
        for (int pass=0;pass<2;pass++) for (size_t r=0;r<table.nrows;r++) {
          const struct swat3_dat_row *row=&table.rows[r];
          if (!sm_ieq(row->block,"Transitions") || row->ncols!=3) continue;
          int fallback=sm_ieq(row->cols[0],"default")&&sm_ieq(row->cols[1],"default");
          if (fallback != (pass==0)) continue;
          char *end=NULL;float seconds=strtof(row->cols[2],&end);
          if (!end || end==row->cols[2] || *end || !isfinite(seconds) || seconds<0 || seconds>10) continue;
          for (int from=0;from<SWAT3_CHAR_ANIM_COUNT;from++)
            for (int to=0;to<SWAT3_CHAR_ANIM_COUNT;to++)
              if (fallback || (sm_ieq(row->cols[0],names[from])&&sm_ieq(row->cols[1],names[to])))
                sim->character_transitions[role][from][to]=seconds;
        }
        swat3_fmt_free_dat(&table);
      }
      free(data);
    }
    for(int j=0;j<SWAT3_CHAR_ANIM_COUNT;j++) {
      if(bones==52&&(j==SWAT3_CHAR_COMPLY||j==SWAT3_CHAR_SECURED))continue;
      if(bones!=52&&j==SWAT3_CHAR_CUFF)continue;
      char name[96];snprintf(name,sizeof name,"%s_%s.GSA",prefix,suffix[j]);
      uint8_t *buf=NULL;size_t len=0;
      if(!swat3_vfs_slurp_basename(sim->vfs,name,&buf,&len)) {
        struct swat3_gsa *a=&sim->character_anims[role][j];
        if(!swat3_fmt_load_gsa(buf,len,a)&&a->nbones!=bones)swat3_fmt_free_gsa(a);
        free(buf);
      }
    }
  }
}

static struct swat3_mission_entry *find_mission(struct swat3_sim *sim, const char *map)
{
  for (size_t i = 0; i < sim->nmissions; i++) {
    if (sm_ieq(sim->missions[i].map_name, map))
      return &sim->missions[i];
  }
  return NULL;
}

static struct swat3_mission_entry *catalog_map(struct swat3_sim *sim, const char *map)
{
  struct swat3_mission_entry *m = find_mission(sim, map);
  if (m)
    return m;
  m = &sim->missions[sim->nmissions];
  if (!*map || strlen(map) >= sizeof m->map_name || strpbrk(map, "/\\"))
    return NULL;
  char scn[sizeof m->scn_file];
  snprintf(scn, sizeof scn, "%s.scn", map);
  if (!swat3_vfs_has_basename(sim->vfs, scn))
    return NULL;
  sim->nmissions++;
  snprintf(m->map_name, sizeof m->map_name, "%s", map);
  snprintf(m->scn_file, sizeof m->scn_file, "%s", scn);
  snprintf(m->slide_bmp, sizeof m->slide_bmp, "Loading_%s.bmp", map);
  return m;
}

static int catalog_set_briefing(struct swat3_mission_entry *m, const char *text)
{
  if (!text || !*text)
    return 0;
  size_t size = strlen(text) + 1;
  char *copy = malloc(size);
  if (!copy)
    return -1;
  memcpy(copy, text, size);
  free(m->briefing);
  m->briefing = copy;
  return 0;
}

static void catalog_set_bitmap(char *dest, size_t cap, const char *name)
{
  if (dest && cap > 0 && name && name[0] &&
      strcmp(name, "0") && !sm_ieq(name, "default")) {
    const char *ext = strrchr(name, '.');
    const char *suf = sm_ieq(ext, ".bmp") ? "" : ".bmp";
    size_t nl = strlen(name), sl = strlen(suf);
    if (nl + sl < cap) {
      memcpy(dest, name, nl);
      memcpy(dest + nl, suf, sl + 1);
    }
  }
}

static void catalog_map_labels(struct swat3_mission_entry *m,
                               const struct swat3_text_catalog *text,
                               const char *short_key, const char *bitmap)
{
  const char *title = swat3_text_find(text, short_key);
  if (title)
    snprintf(m->title, sizeof m->title, "%s", title);
  catalog_set_bitmap(m->estab_bmp, sizeof m->estab_bmp, bitmap);
}

struct catalog_info {
  const char *map, *title, *briefing, *bitmap;
};

static struct catalog_info catalog_read_info(const struct swat3_mission_text *doc)
{
  struct catalog_info info = {0};
  for (size_t b = 0; b < doc->nblocks; b++) {
    const struct swat3_mission_block *block = &doc->blocks[b];
    if (block->section != SWAT3_SECTION_INFO)
      continue;
    for (size_t i = block->first_row; i < block->first_row + block->nrows; i++) {
      const char *const *fields = &doc->fields[doc->rows[i].first_field];
      if (sm_ieq(fields[0], "MapName"))
        info.map = fields[1];
      else if (sm_ieq(fields[0], "ShortName"))
        info.title = fields[1];
      else if (sm_ieq(fields[0], "[FullDesc]"))
        info.briefing = fields[1];
      else if (sm_ieq(fields[0], "Estab_Bmp"))
        info.bitmap = fields[1];
    }
  }
  return info;
}

static void catalog_info_title(struct swat3_mission_entry *m, const char *title)
{
  if (!title || !*title || sm_ieq(title, "n"))
    return;
  size_t len = strlen(title);
  if (len >= 2 && title[0] == '"' && title[len - 1] == '"') {
    title++;
    len -= 2;
  }
  if (len >= sizeof m->title)
    len = sizeof m->title - 1;
  memcpy(m->title, title, len);
  m->title[len] = '\0';
}

static void extract_first_slide(const char *slides, char *dest, size_t cap)
{
  if (!dest || cap == 0)
    return;
  dest[0] = '\0';
  if (!slides || !*slides)
    return;
  const char *p = slides;
  if (*p == '(') p++;
  while (*p == ' ' || *p == '\t') p++;
  const char *end = p;
  while (*end && *end != ',' && *end != ')' && *end != ' ' && *end != '\t')
    end++;
  size_t len = (size_t)(end - p);
  if (len == 0 || len >= 40)
    return;
  char tok[48];
  memcpy(tok, p, len);
  tok[len] = '\0';
  catalog_set_bitmap(dest, cap, tok);
}

static void catalog_add_entrypoint(struct swat3_mission_entry *m, uint8_t port,
                                   int training, const char *label,
                                   const char *short_label, const char *estab_bmp,
                                   const char *estab_txt, const char *stealth_mus,
                                   const char *dyn_mus, const char *first_slide)
{
  if (!m || port >= SWAT3_MAX_ENTRYPOINTS)
    return;
  int found = -1;
  for (uint8_t i = 0; i < m->nentrypoints; i++) {
    if (m->entrypoints[i].port == port) {
      found = (int)i;
      break;
    }
  }
  struct swat3_entrypoint_def *ep = NULL;
  if (found >= 0) {
    ep = &m->entrypoints[found];
  } else {
    if (m->nentrypoints >= SWAT3_MAX_ENTRYPOINTS)
      return;
    uint8_t ins = m->nentrypoints;
    for (uint8_t i = 0; i < m->nentrypoints; i++) {
      if (m->entrypoints[i].port > port) {
        ins = i;
        break;
      }
    }
    if (ins < m->nentrypoints) {
      memmove(&m->entrypoints[ins + 1], &m->entrypoints[ins],
              (size_t)(m->nentrypoints - ins) * sizeof m->entrypoints[0]);
    }
    m->nentrypoints++;
    ep = &m->entrypoints[ins];
    memset(ep, 0, sizeof *ep);
    ep->port = port;
  }
  if (training >= 0)
    ep->training = (uint8_t)(training != 0);
  if (label && *label && !sm_ieq(label, "0") && label != ep->label)
    snprintf(ep->label, sizeof ep->label, "%s", label);
  if (short_label && *short_label && !sm_ieq(short_label, "0") &&
      short_label != ep->short_label)
    snprintf(ep->short_label, sizeof ep->short_label, "%s", short_label);
  else if (!ep->short_label[0] && ep->label[0]) {
    size_t sl = strlen(ep->label);
    if (sl >= sizeof ep->short_label)
      sl = sizeof ep->short_label - 1u;
    memcpy(ep->short_label, ep->label, sl);
    ep->short_label[sl] = '\0';
  }
  if (estab_bmp && *estab_bmp)
    catalog_set_bitmap(ep->estab_bmp, sizeof ep->estab_bmp, estab_bmp);
  if (estab_txt && *estab_txt && strcmp(estab_txt, "0") && !sm_ieq(estab_txt, "default"))
    snprintf(ep->estab_txt, sizeof ep->estab_txt, "%s", estab_txt);
  if (stealth_mus && *stealth_mus && strcmp(stealth_mus, "0"))
    snprintf(ep->stealth_music, sizeof ep->stealth_music, "%s", stealth_mus);
  if (dyn_mus && *dyn_mus && strcmp(dyn_mus, "0"))
    snprintf(ep->dynamic_music, sizeof ep->dynamic_music, "%s", dyn_mus);
  if (first_slide && *first_slide)
    extract_first_slide(first_slide, ep->first_slide, sizeof ep->first_slide);
}

static void catalog_entry_from_menu(struct swat3_mission_entry *m,
                                    const struct swat3_text_catalog *text,
                                    uint8_t port, const char *const *cols,
                                    size_t ncols)
{
  if (!m || !cols || ncols < 4 || port >= SWAT3_MAX_ENTRYPOINTS)
    return;
  char key[48], skey[56];
  snprintf(key, sizeof key, "%s%u", m->map_name, (unsigned)port);
  snprintf(skey, sizeof skey, "%s%uShort", m->map_name, (unsigned)port);
  const char *lbl = swat3_text_find_menu(text, key);
  const char *slbl = swat3_text_find_menu(text, skey);
  uint8_t tr = (uint8_t)(strcmp(cols[2], "1") == 0);
  m->has_explicit_entrypoints = 1u;
  catalog_add_entrypoint(m, port, (int)tr,
                         lbl,
                         slbl,
                         cols[3],
                         ncols >= 5 ? cols[4] : NULL,
                         ncols >= 6 ? cols[5] : NULL,
                         ncols >= 7 ? cols[6] : NULL,
                         ncols >= 8 ? cols[7] : NULL);
}

static int catalog_mission_info(struct swat3_vfs *vfs, struct swat3_mission_entry *m,
                                const struct swat3_text_catalog *text)
{
  uint8_t *data;
  size_t len;
  if (swat3_vfs_slurp_mission(vfs, m->map_name, "data/missioninfo.dat", &data, &len))
    return 0;
  struct swat3_mission_text doc;
  int parsed = swat3_fmt_parse_mission_text((const char *)data, len,
                                            SWAT3_MISSION_INFO, &doc, NULL);
  free(data);
  if (parsed)
    return 0;

  int rc = 0;
  struct catalog_info info = catalog_read_info(&doc);
  if (sm_ieq(info.map, m->map_name)) {
    const char *const *load = NULL;
    for (size_t b = 0; b < doc.nblocks; b++) {
      const struct swat3_mission_block *block = &doc.blocks[b];
      for (size_t i = block->first_row; i < block->first_row + block->nrows; i++) {
        const struct swat3_mission_row *row = &doc.rows[i];
        const char *const *fields = &doc.fields[row->first_field];
        if (block->section == SWAT3_SECTION_ENTRYPOINTS && row->nfields >= 2) {
          unsigned long p = strtoul(fields[0], NULL, 10);
          if (p < SWAT3_MAX_ENTRYPOINTS) {
            m->has_explicit_entrypoints = 1u;
            catalog_add_entrypoint(m, (uint8_t)p, -1, fields[1], NULL,
                                   NULL, NULL, NULL, NULL, NULL);
          }
          continue;
        }
        if (!sm_ieq(fields[0], m->map_name))
          continue;
        if (block->section == SWAT3_SECTION_MAPS && row->nfields >= 11) {
          catalog_map_labels(m, text, fields[9], fields[10]);
        } else if (block->section == SWAT3_SECTION_MAP_LOAD_DATA && row->nfields >= 4) {
          unsigned long p = strtoul(fields[1], NULL, 10);
          if (p < SWAT3_MAX_ENTRYPOINTS)
            catalog_entry_from_menu(m, text, (uint8_t)p, fields, row->nfields);
          if (!load || !strcmp(fields[1], "0"))
            load = fields;
        }
      }
    }
    if (load) {
      m->training = !strcmp(load[2], "1");
      catalog_set_bitmap(m->slide_bmp, sizeof m->slide_bmp, load[3]);
    }
    catalog_info_title(m, info.title);
    if (info.bitmap)
      catalog_set_bitmap(m->estab_bmp, sizeof m->estab_bmp, info.bitmap);
    rc = catalog_set_briefing(m, info.briefing);
  }
  swat3_fmt_free_mission_text(&doc);
  return rc;
}

static void catalog_clean_escaped(const char *src, char *dst, size_t cap)
{
  if (!dst || cap == 0)
    return;
  dst[0] = '\0';
  if (!src)
    return;
  size_t out = 0;
  for (size_t i = 0; src[i] && out + 1 < cap; i++) {
    if (src[i] == '\\' && src[i + 1] == 'n') {
      dst[out++] = ' ';
      i++;
    } else if (src[i] == '\r' || src[i] == '\n') {
      dst[out++] = ' ';
    } else {
      dst[out++] = src[i];
    }
  }
  dst[out] = '\0';
}

static int catalog_scenario_fallbacks(struct swat3_sim *sim)
{
  if (sim->scenarios.count > 0) {
    sim->scenario_defs = calloc(sim->scenarios.count, sizeof *sim->scenario_defs);
    if (!sim->scenario_defs)
      return -1;
  }
  for (size_t i = 0; i < sim->scenarios.count; i++) {
    const char *path = sim->scenarios.paths[i];
    uint8_t *data;
    size_t len;
    if (swat3_vfs_slurp(sim->vfs, path, &data, &len) != 0)
      continue;
    struct swat3_mission_text doc;
    int parsed = swat3_fmt_parse_mission_text((const char *)data, len,
                                              SWAT3_MISSION_SSE, &doc, NULL);
    free(data);
    if (parsed)
      continue;
    struct catalog_info info = catalog_read_info(&doc);
    struct swat3_mission_entry *m = find_mission(sim, info.map);
    int rc = 0;
    if (m) {
      if (!m->title[0])
        catalog_info_title(m, info.title);
      if (!m->briefing)
        rc = catalog_set_briefing(m, info.briefing);
    }
    if (!rc && sim->scenario_defs) {
      struct swat3_scenario_entry *se = &sim->scenario_defs[sim->nscenario_defs++];
      snprintf(se->vpath, sizeof se->vpath, "%s", path);
      const char *base = strrchr(path, '/');
      base = base ? (base + 1) : path;
      size_t slen = strlen(base);
      if (slen > 4 && sm_ieq(base + slen - 4, ".sse"))
        slen -= 4;
      if (slen >= sizeof se->name) slen = sizeof se->name - 1;
      memcpy(se->name, base, slen);
      se->name[slen] = '\0';
      if (info.map)
        snprintf(se->map_name, sizeof se->map_name, "%s", info.map);
      if (info.briefing && *info.briefing) {
        size_t bl = strlen(info.briefing) + 1;
        se->briefing = malloc(bl);
        if (!se->briefing)
          rc = -1;
        else
          memcpy(se->briefing, info.briefing, bl);
      }
      for (size_t b = 0; b < doc.nblocks && !rc; b++) {
        const struct swat3_mission_block *blk = &doc.blocks[b];
        if (blk->section == SWAT3_SECTION_INFO) {
          for (size_t r = 0; r < blk->nrows; r++) {
            const char *const *f = &doc.fields[doc.rows[blk->first_row + r].first_field];
            if (sm_ieq(f[0], "LoadingText"))
              catalog_clean_escaped(f[1], se->loading_text, sizeof se->loading_text);
          }
        } else if (blk->section == SWAT3_SECTION_SWAT_START) {
          for (size_t r = 0; r < blk->nrows && se->nstarts < SWAT3_MAX_ENTRYPOINTS; r++) {
            const char *const *f = &doc.fields[doc.rows[blk->first_row + r].first_field];
            snprintf(se->start_labels[se->nstarts++], sizeof se->start_labels[0], "%s", f[0]);
          }
        }
      }
    }
    swat3_fmt_free_mission_text(&doc);
    if (rc)
      return rc;
  }
  return 0;
}

static void append_intel_str(char **dst, size_t *len, size_t *cap,
                             const char *heading, const char *txt)
{
  if (!txt || !*txt)
    return;
  const char *sep = (*len > 0u) ? "\n\n" : "";
  size_t hlen = (heading && *heading) ? strlen(heading) : 0u;
  size_t need = *len + strlen(sep) + (hlen ? hlen + 1u : 0u) + strlen(txt) + 1u;
  if (need > *cap) {
    size_t ncap = *cap ? *cap : 512u;
    while (ncap < need)
      ncap *= 2u;
    char *grown = realloc(*dst, ncap);
    if (!grown)
      return;
    *dst = grown;
    *cap = ncap;
  }
  if (*sep) {
    memcpy(*dst + *len, sep, strlen(sep));
    *len += strlen(sep);
  }
  if (hlen) {
    memcpy(*dst + *len, heading, hlen);
    *len += hlen;
    (*dst)[(*len)++] = '\n';
  }
  for (size_t r = 0u; txt[r]; r++) {
    if (txt[r] == '\\' && txt[r + 1u] == 'n') {
      (*dst)[(*len)++] = '\n';
      r++;
    } else {
      (*dst)[(*len)++] = txt[r];
    }
  }
  (*dst)[*len] = '\0';
}

static void append_intel_series(char **buf, size_t *len, size_t *cap,
                                const struct swat3_text_catalog *text,
                                const char *heading, const char *prefix,
                                int max_idx, char suffix)
{
  int first = 1;
  char key[64];
  for (int n = 1; n <= max_idx; n++) {
    snprintf(key, sizeof key, "%s%d%c", prefix, n, suffix);
    const char *e = swat3_text_find_menu(text, key);
    if (e && *e) {
      append_intel_str(buf, len, cap, first ? heading : NULL, e);
      first = 0;
    }
  }
}

static void catalog_build_intel_tabs(struct swat3_vfs *vfs, struct swat3_mission_entry *m,
                                     const struct swat3_text_catalog *text)
{
  if (!m)
    return;
  char *tabs[3] = {NULL, NULL, NULL};
  size_t len[3] = {0u, 0u, 0u};
  size_t cap[3] = {0u, 0u, 0u};
  char pref[8] = "";
  if (strlen(m->map_name) == sizeof "MissionA" - 1) {
    memcpy(pref, m->map_name, 7u);
    pref[7] = '\0';
  }
  if (text && sm_ieq(pref, "Mission")) {
    char suf = m->map_name[7];
    if (suf >= 'a' && suf <= 'z') suf = (char)(suf - 32);
    char key[64];
    snprintf(key, sizeof key, "Career_CrimeInfo%c", suf);
    const char *ci = swat3_text_find_menu(text, key);
    if (ci && *ci)
      append_intel_str(&tabs[0], &len[0], &cap[0], "CRIME INFO:", ci);
    append_intel_series(&tabs[0], &len[0], &cap[0], text, "OBJECTIVES:", "Objective_", 16, suf);

    int first_ev = 1;
    for (int n = 1; n <= 12; n++) {
      snprintf(key, sizeof key, "EventTime_%d%c", n, suf);
      const char *t = swat3_text_find_menu(text, key);
      snprintf(key, sizeof key, "Event_desc_%d%c", n, suf);
      const char *d = swat3_text_find_menu(text, key);
      snprintf(key, sizeof key, "EventAction_%d%c", n, suf);
      const char *a = swat3_text_find_menu(text, key);
      char line[768] = "";
      size_t loff = 0u;
      if (t && *t)
        loff += (size_t)snprintf(line + loff, sizeof line - loff, "%s ", t);
      if (d && *d && loff < sizeof line)
        loff += (size_t)snprintf(line + loff, sizeof line - loff, "%s ", d);
      if (a && *a && loff < sizeof line)
        (void)snprintf(line + loff, sizeof line - loff, "- %s", a);
      if (line[0]) {
        append_intel_str(&tabs[0], &len[0], &cap[0], first_ev ? "TIMELINE / 911:" : NULL, line);
        first_ev = 0;
      }
    }
    int first_dm = 1;
    for (int n = 1; n <= 6; n++) {
      snprintf(key, sizeof key, "DemandTime_%d%c", n, suf);
      const char *t = swat3_text_find_menu(text, key);
      snprintf(key, sizeof key, "Demand_%d%c", n, suf);
      const char *d = swat3_text_find_menu(text, key);
      snprintf(key, sizeof key, "DemandDeadline_%d%c", n, suf);
      const char *dl = swat3_text_find_menu(text, key);
      snprintf(key, sizeof key, "DemandAction_%d%c", n, suf);
      const char *a = swat3_text_find_menu(text, key);
      char line[768] = "";
      size_t loff = 0u;
      if (t && *t)
        loff += (size_t)snprintf(line + loff, sizeof line - loff, "%s ", t);
      if (d && *d && loff < sizeof line)
        loff += (size_t)snprintf(line + loff, sizeof line - loff, "%s ", d);
      if (dl && *dl && loff < sizeof line)
        loff += (size_t)snprintf(line + loff, sizeof line - loff, "[%s] ", dl);
      if (a && *a && loff < sizeof line)
        (void)snprintf(line + loff, sizeof line - loff, "- %s", a);
      if (line[0]) {
        append_intel_str(&tabs[0], &len[0], &cap[0], first_dm ? "DEMANDS:" : NULL, line);
        first_dm = 0;
      }
    }
    int first_wt = 1;
    for (int n = 1; n <= 6; n++) {
      snprintf(key, sizeof key, "Witness_Name_%d%c", n, suf);
      const char *wn = swat3_text_find_menu(text, key);
      snprintf(key, sizeof key, "Witness_relation_%d%c", n, suf);
      const char *wr = swat3_text_find_menu(text, key);
      snprintf(key, sizeof key, "Witness_info_%d%c", n, suf);
      const char *wi = swat3_text_find_menu(text, key);
      char line[768] = "";
      size_t loff = 0u;
      if (wn && *wn)
        loff += (size_t)snprintf(line + loff, sizeof line - loff, "%s ", wn);
      if (wr && *wr && loff < sizeof line)
        loff += (size_t)snprintf(line + loff, sizeof line - loff, "(%s) ", wr);
      if (wi && *wi && loff < sizeof line)
        (void)snprintf(line + loff, sizeof line - loff, "%s", wi);
      if (line[0]) {
        append_intel_str(&tabs[0], &len[0], &cap[0], first_wt ? "WITNESSES:" : NULL, line);
        first_wt = 0;
      }
    }

    append_intel_series(&tabs[1], &len[1], &cap[1], text, "SUSPECTS:", "Career_Suspects_", 12, suf);
    append_intel_series(&tabs[1], &len[1], &cap[1], text, "HOSTAGES:", "Career_Hostages_", 16, suf);
    append_intel_series(&tabs[2], &len[2], &cap[2], text, "LOCATION:", "Career_LocationTarget_", 4, suf);
    append_intel_series(&tabs[2], &len[2], &cap[2], text, "WEAPONS:", "Career_Weapons_", 6, suf);
  }

  if (!tabs[0] && vfs) {
    struct swat3_objective_spec *spec = calloc(1, sizeof *spec);
    if (spec && swat3_objectives_load(vfs, NULL, m->map_name, 0, NULL, spec) == 0) {
      char osum[384];
      snprintf(osum, sizeof osum,
               "Rules: Arrest=%u Neutralize=%u Rescue=%u Devices=%u Evidence=%u",
               spec->narrests, spec->nneutralizes, spec->nrescues,
               spec->device_required, spec->evidence_objective_required);
      append_intel_str(&tabs[0], &len[0], &cap[0], "OBJECTIVES:", osum);
    }
    free(spec);
    if (m->briefing && *m->briefing)
      append_intel_str(&tabs[0], &len[0], &cap[0], "SITUATION:", m->briefing);
  }
  if (!tabs[1]) {
    append_intel_str(&tabs[1], &len[1], &cap[1], "PROFILES:",
                     (m->briefing && *m->briefing) ? m->briefing : "No separate profile records.");
  }
  if (!tabs[2]) {
    char loc[512];
    size_t loff = (size_t)snprintf(loc, sizeof loc, "Area: %s (%s)", m->title, m->map_name);
    for (uint8_t e = 0; e < m->nentrypoints && loff + 8 < sizeof loc; e++) {
      loff += (size_t)snprintf(loc + loff, sizeof loc - loff, "\nEntry %u: %s",
                               (unsigned)m->entrypoints[e].port,
                               m->entrypoints[e].label);
    }
    append_intel_str(&tabs[2], &len[2], &cap[2], "DEPLOYMENT / LOCATION:", loc);
  }
  for (int t = 0; t < 3; t++)
    m->intel_tabs[t] = tabs[t];
}

static int load_catalog(struct swat3_sim *sim)
{
  struct swat3_vfs *vfs = sim->vfs;
  if (swat3_vfs_list(vfs, "scenarios", ".sse", &sim->scenarios) != 0 ||
      swat3_vfs_list(vfs, "campaigns", ".dat", &sim->campaigns) != 0 ||
      swat3_vfs_list(vfs, "mods", ".zip", &sim->mods) != 0)
    return -1;

  struct swat3_vfs_listing archives;
  if (swat3_vfs_list(vfs, "missions", ".zip", &archives) != 0)
    return -1;
  struct swat3_dat_table maps = {0};
  const struct swat3_text_catalog *text = sim->text;
  uint8_t *data;
  size_t len;
  int rc = -1;
  if (swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/maps.dat", &data, &len) == 0) {
    int parsed = swat3_fmt_parse_dat((const char *)data, len, &maps);
    free(data);
    if (parsed != 0)
      goto done;
  }
  if (archives.count > SIZE_MAX - maps.nrows)
    goto done;
  size_t capacity = maps.nrows + archives.count;
  if (capacity) {
    sim->missions = calloc(capacity, sizeof *sim->missions);
    if (!sim->missions)
      goto done;
  }
  for (size_t i = 0; i < maps.nrows; i++) {
    const struct swat3_dat_row *row = &maps.rows[i];
    if (!sm_ieq(row->block, "MapLoadData") || row->ncols < 4 || sm_ieq(row->cols[0], "default"))
      continue;
    size_t before = sim->nmissions;
    struct swat3_mission_entry *m = catalog_map(sim, row->cols[0]);
    /* Keep the initial row as a fallback. Entry 0 owns the map-level metadata. */
    if (m && (sim->nmissions != before || strcmp(row->cols[1], "0") == 0)) {
      m->training = strcmp(row->cols[2], "1") == 0;
      catalog_set_bitmap(m->slide_bmp, sizeof m->slide_bmp, row->cols[3]);
    }
  }
  for (size_t i = 0; i < archives.count; i++) {
    const char *base = strrchr(archives.paths[i], '/') + 1;
    size_t name_len = strlen(base) - (sizeof ".zip" - 1);
    char map[sizeof sim->missions[0].map_name];
    if (name_len >= sizeof map)
      continue;
    memcpy(map, base, name_len);
    map[name_len] = '\0';
    catalog_map(sim, map);
  }
  for (size_t i = 0; i < maps.nrows; i++) {
    const struct swat3_dat_row *row = &maps.rows[i];
    if (sm_ieq(row->block, "MapLoadData") && row->ncols >= 4 && !sm_ieq(row->cols[0], "default")) {
      struct swat3_mission_entry *m = find_mission(sim, row->cols[0]);
      if (m) {
        unsigned long p = strtoul(row->cols[1], NULL, 10);
        if (p < SWAT3_MAX_ENTRYPOINTS)
          catalog_entry_from_menu(m, text, (uint8_t)p,
                                  (const char *const *)row->cols, (size_t)row->ncols);
      }
      continue;
    }
    if (!sm_ieq(row->block, "Maps") || row->ncols < 11)
      continue;
    struct swat3_mission_entry *m = find_mission(sim, row->cols[0]);
    if (m)
      catalog_map_labels(m, text, row->cols[9], row->cols[10]);
  }

  for (size_t i = 0; i < sim->nmissions; i++) {
    struct swat3_mission_entry *m = &sim->missions[i];
    /* Retail map briefings use MissionInfo plus the suffix of the map ID. */
    if (strlen(m->map_name) == sizeof "MissionA" - 1) {
      char key[sizeof "MissionInfoA"];
      snprintf(key, sizeof key, "%.7sInfo%c", m->map_name, m->map_name[7]);
      const char *entry = swat3_text_find_menu(text, key);
      if (entry && catalog_set_briefing(m, entry))
        goto done;
    }
    if (catalog_mission_info(vfs, m, text))
      goto done;
  }
  if (catalog_scenario_fallbacks(sim))
    goto done;
  for (size_t i = 0; i < sim->nmissions; i++) {
    struct swat3_mission_entry *m = &sim->missions[i];
    if (!m->title[0])
      snprintf(m->title, sizeof m->title, "%s", m->map_name);
    char lkey[64];
    snprintf(lkey, sizeof lkey, "Loading_%s", m->map_name);
    const char *lt = swat3_text_find_global(text, lkey);
    if (!lt)
      lt = swat3_text_find_global(text, "Loading_default");
    if (lt && *lt)
      (void)swat3_text_unescape_display(lt, m->estab_loading, sizeof m->estab_loading);
    if (m->nentrypoints == 0) {
      catalog_add_entrypoint(m, 0, (m->training != 0),
                             "Entry 0", "Entry 0",
                             m->estab_bmp[0] ? m->estab_bmp : m->slide_bmp,
                             NULL, NULL, NULL, NULL);
    } else {
      for (uint8_t e = 0; e < m->nentrypoints; e++) {
        if (!m->entrypoints[e].label[0])
          snprintf(m->entrypoints[e].label, sizeof m->entrypoints[e].label,
                   "Entry %u", (unsigned)m->entrypoints[e].port);
        if (!m->entrypoints[e].short_label[0]) {
          size_t slen = strlen(m->entrypoints[e].label);
          if (slen >= sizeof m->entrypoints[e].short_label)
            slen = sizeof m->entrypoints[e].short_label - 1u;
          memcpy(m->entrypoints[e].short_label, m->entrypoints[e].label, slen);
          m->entrypoints[e].short_label[slen] = '\0';
        }
      }
    }
    catalog_build_intel_tabs(vfs, m, text);
  }
  rc = 0;

done:
  swat3_fmt_free_dat(&maps);
  swat3_vfs_free_listing(&archives);
  return rc;
}

static int resolve_officer_skin(const struct swat3_roster_catalog *cat,
                                uint8_t officer_id, const char *team_fallback)
{
  if (cat && cat->officers && officer_id >= 1 && officer_id < SWAT3_ROSTER_COUNT) {
    const char *m = cat->officers[officer_id].model;
    if (m[0] && !sm_ieq(m, "swt")) {
      int sk = swat3_roster_find_skin(cat, m);
      if (sk >= 0)
        return sk;
    }
  }
  int sk = swat3_roster_find_skin(cat, team_fallback);
  if (sk < 0 && !sm_ieq(team_fallback, "swt_lgt"))
    sk = swat3_roster_find_skin(cat, "swt_lgt");
  return sk;
}

static uint8_t sanitize_swat_camo(const struct swat3_roster_catalog *cat,
                                  uint8_t cand)
{
  if (!cat || !cat->camos || cat->ncamos == 0)
    return SWAT3_CAMO_NONE;
  if (cand < cat->ncamos && cand < SWAT3_CAMO_NONE && cat->camos[cand].goodguy != 0)
    return cand;
  int good = swat3_roster_next_good_camo(cat, -1);
  return (good >= 0 && good < (int)SWAT3_CAMO_NONE)
         ? (uint8_t)good : SWAT3_CAMO_NONE;
}

static int16_t pack_skin_idx(int idx)
{
  return (idx >= 0 && (uint32_t)idx < (uint32_t)SWAT3_MAX_SKINS && idx <= INT16_MAX)
         ? (int16_t)idx : -1;
}

static uint8_t resolve_officer_armor(const struct swat3_sim *sim, uint8_t oid)
{
  int pa = -1;
  if (sim->roster.officers && oid < SWAT3_ROSTER_COUNT &&
      sim->roster.officers[oid].armor[0])
    pa = swat3_ballistics_find_armor(&sim->ballistics,
                                     sim->roster.officers[oid].armor);
  return (uint8_t)(pa >= 0 ? pa : sim->ballistics.armor_swt);
}

static void sm_copy_str(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0u) return;
  if (!src) { dst[0] = '\0'; return; }
  size_t n = strlen(src);
  if (n >= cap) n = cap - 1u;
  if (n > 0u) memcpy(dst, src, n);
  dst[n] = '\0';
}

static int parse_inv_items_cb(const char *data, size_t len, void *ctx)
{
  struct swat3_sim *sim = ctx;
  struct swat3_mission_text doc;
  size_t line = 0;
  if (swat3_fmt_parse_mission_text(data, len, SWAT3_CLASS_DATA, &doc, &line) != 0) {
    swat3_log(SWAT3_LOG_WARN, "sim", "ignoring invalid swt_data at line %zu", line);
    return 0;
  }
  for (size_t bi = 0; bi < doc.nblocks; bi++) {
    if (doc.blocks[bi].section != SWAT3_SECTION_INVENTORY_ITEMS) continue;
    const size_t r0 = doc.blocks[bi].first_row;
    const size_t r1 = r0 + doc.blocks[bi].nrows;
    for (size_t r = r0; r < r1 && r < doc.nrows; r++) {
      const struct swat3_mission_row *row = &doc.rows[r];
      if (row->nfields < 12) continue;
      const char *const *f = doc.fields + row->first_field;
      size_t idx = sim->ninv_anims;
      for (size_t k = 0; k < sim->ninv_anims; k++) {
        if (sm_ieq(sim->inv_anims[k].item, f[0])) { idx = k; break; }
      }
      if (idx == sim->ninv_anims) {
        if (sim->ninv_anims == sim->cap_inv_anims) {
          size_t nc = sim->cap_inv_anims ? sim->cap_inv_anims * 2u : 64u;
          struct swat3_inv_anim *grown = realloc(sim->inv_anims, nc * sizeof *grown);
          if (!grown) break;
          sim->inv_anims = grown;
          sim->cap_inv_anims = nc;
        }
        memset(&sim->inv_anims[sim->ninv_anims], 0, sizeof sim->inv_anims[0]);
        sim->ninv_anims++;
      }
      struct swat3_inv_anim *ia = &sim->inv_anims[idx];
      sm_copy_str(ia->item, sizeof ia->item, f[0]);
      sm_copy_str(ia->take_out, sizeof ia->take_out, f[1]);
      sm_copy_str(ia->put_away, sizeof ia->put_away, f[2]);
      sm_copy_str(ia->aim_low, sizeof ia->aim_low, f[3]);
      sm_copy_str(ia->aim_high, sizeof ia->aim_high, f[4]);
      sm_copy_str(ia->reload, sizeof ia->reload, f[11]);
      sm_copy_str(ia->speed_reload, sizeof ia->speed_reload,
                  row->nfields >= 13 ? f[12] : f[11]);
    }
  }
  swat3_fmt_free_mission_text(&doc);
  return 0;
}

static void load_inventory_anims(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  if (!sim || !vfs) return;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (swat3_vfs_slurp(vfs, "swatdata/data/classes/swt_data.dat", &buf, &len) == 0) {
    (void)parse_inv_items_cb((const char *)buf, len, sim);
    free(buf);
  }
  (void)swat3_vfs_visit_basename(vfs, "modswt_data.dat", parse_inv_items_cb, sim);
}

const struct swat3_inv_anim *swat3_sim_find_inv_anim(const struct swat3_sim *sim,
                                                     const char *item_key)
{
  if (!sim || !sim->inv_anims || !item_key || !*item_key) return NULL;
  for (size_t i = 0; i < sim->ninv_anims; i++) {
    if (sm_ieq(sim->inv_anims[i].item, item_key))
      return &sim->inv_anims[i];
  }
  return NULL;
}

int swat3_sim_init(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  if (!sim)
    return -1;
  memset(sim, 0, sizeof *sim);
  sim->world_entities = calloc(1, sizeof *sim->world_entities);
  if (!sim->world_entities)
    return -1;
  swat3_world_entities_reset(sim->world_entities);
  sim->physics_fx = calloc(1, sizeof *sim->physics_fx);
  sim->tac_graph = calloc(1, sizeof *sim->tac_graph);
  if (!sim->tac_graph) {
    swat3_sim_shutdown(sim);
    return -1;
  }
  swat3_tactical_graph_reset(sim->tac_graph);
  if (sim->physics_fx)
    swat3_physics_fx_init(sim->physics_fx);
  sim->cmd_state.team_door_idx[0] = -1;
  sim->cmd_state.team_door_idx[1] = -1;
  sim->cmd_state.ai_lead_door_idx = -1;
  sim->vfs = vfs;
  sim->rng_state = 0x53574154u;
  sim->configured_spawn_seed = 0x51a70003u;
  if (vfs) {
    sim->text = calloc(1, sizeof *sim->text);
    if (!sim->text || swat3_text_load(sim->text, vfs) != 0) {
      swat3_sim_shutdown(sim);
      return -1;
    }
  }
  if (swat3_weapons_load_with_text(&sim->weapons, vfs, sim->text) != 0 ||
      swat3_ballistics_load(&sim->ballistics, vfs) != 0 ||
      swat3_items_load_with_text(&sim->items, vfs, sim->text) != 0 ||
      swat3_ent_templates_load(&sim->ent_templates, vfs) != 0 ||
      swat3_roster_load(&sim->roster, vfs) != 0) {
    swat3_sim_shutdown(sim);
    return -1;
  }
  load_inventory_anims(sim, vfs);
  sim->mp_cat = swat3_mp_catalog_load(vfs, sim->text);
  sim->squad_id = 1;
  swat3_roster_select_squad(&sim->roster, 1, sim->squad_slots);
  sim->active_camo = sanitize_swat_camo(&sim->roster, 0);
  sim->player.officer_id = sim->squad_slots[0];
  sim->player.skin_idx = pack_skin_idx(resolve_officer_skin(&sim->roster,
                                                            sim->player.officer_id,
                                                            "swt_elem"));
  sim->player.inj.armor_id = resolve_officer_armor(sim, sim->player.officer_id);
  sim->player.kit.primary_wpn = sim->weapons.primary;
  sim->player.kit.active_wpn = sim->weapons.primary;
  sim->player.kit.sidearm = sim->weapons.sidearm;

  if (!vfs) {
    /* Synthetic mission entry for asset-free unit tests */
    sim->missions = calloc(1, sizeof *sim->missions);
    if (!sim->missions) {
      swat3_sim_shutdown(sim);
      return -1;
    }
    struct swat3_mission_entry *m = &sim->missions[sim->nmissions++];
    snprintf(m->map_name, sizeof m->map_name, "synthetic");
    snprintf(m->scn_file, sizeof m->scn_file, "synthetic");
    snprintf(m->title, sizeof m->title, "Synthetic CQB Test House");
    catalog_add_entrypoint(m, 0, 0, "Entry 0", "Entry 0", NULL, NULL, NULL, NULL, NULL);
    if (catalog_set_briefing(m, "Unit test CQB house.")) {
      swat3_sim_shutdown(sim);
      return -1;
    }
    return 0;
  }

  if (load_catalog(sim) != 0 || swat3_sim_load_campaign(sim) != 0) {
    swat3_sim_shutdown(sim);
    return -1;
  }

  if (load_shared_characters(sim) != 0) {
    swat3_sim_shutdown(sim);
    return -1;
  }
  if (!sim->has_shared_characters) {
    try_load_gsm_asset(vfs, "SWT_BLUE_RIFL_HIGH.GSM", &sim->gsm_officer, &sim->has_gsm_officer);
    try_load_gsm_asset(vfs, "BG3_MAR_BRE_HIGH.GSM", &sim->gsm_suspect, &sim->has_gsm_suspect);
    if (!sim->has_gsm_suspect)
      try_load_gsm_asset(vfs, "BF1_ALL_BAI_HIGH.GSM", &sim->gsm_suspect, &sim->has_gsm_suspect);
    try_load_gsm_asset(vfs, "BF1_ALL_BAI_HIGH.GSM", &sim->gsm_hostage, &sim->has_gsm_hostage);
  }

  if (load_shared_equipment(sim) != 0) {
    swat3_sim_shutdown(sim);
    return -1;
  }
  for (size_t i = 0; !sim->has_shared_equipment && i < sim->weapons.count; i++) {
    const struct swat3_weapon *gun = &sim->weapons.defs[i];
    char model[64];
    snprintf(model, sizeof model, "%s.gsm", gun->key);
    try_load_gsm_asset(vfs, model, &sim->gsm_wpns[i], &sim->has_gsm_wpn[i]);
    const char *alias = swat3_weapon_model(gun);
    if (!sim->has_gsm_wpn[i] && !sm_ieq(gun->key, alias)) {
      snprintf(model, sizeof model, "%s.gsm", alias);
      try_load_gsm_asset(vfs, model, &sim->gsm_wpns[i], &sim->has_gsm_wpn[i]);
    }
  }

  if (!sim->has_shared_characters) {
    load_character_anims(sim);
    sim->anim_cat = calloc(1, sizeof *sim->anim_cat);
    if (!sim->anim_cat) {
      swat3_sim_shutdown(sim);
      return -1;
    }
    (void)swat3_anim_catalog_load(sim->anim_cat, vfs);
  }

  sim->hud_cat = calloc(1, sizeof *sim->hud_cat);
  if (!sim->hud_cat) {
    swat3_sim_shutdown(sim);
    return -1;
  }
  (void)swat3_tactical_hud_load(sim->hud_cat, vfs);

  {
    uint8_t *cbuf = NULL;
    size_t clen = 0;
    if (swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/credits.dat", &cbuf, &clen) == 0 ||
        swat3_vfs_slurp_basename(vfs, "credits.dat", &cbuf, &clen) == 0) {
      if (swat3_fmt_parse_credits((const char *)cbuf, clen, &sim->credits, NULL) == 0)
        sim->has_credits = 1;
      free(cbuf);
    }
  }

  return 0;
}

static void clear_mission_skin_gsms(struct swat3_sim *sim)
{
  if (!sim)
    return;
  for (uint32_t i = 0; i < sim->nskin_gsms; i++)
    swat3_fmt_free_gsm(&sim->skin_gsms[i].gsm);
  sim->nskin_gsms = 0;
  sim->skin_gsm_cursor = 0;
}

struct move_bounds {
  float x0, x1, z0, z1;
};

struct swat3_floor_surface {
  struct move_bounds bounds;
  float height;
  uint32_t poly_idx;
  uint8_t material;
};

struct swat3_wall_surface {
  struct move_bounds bounds;
  float y0, y1;
  uint32_t plane_idx;
  uint32_t poly_idx;
};

enum {
  MOVE_GRID_SIDE = 128,
  MOVE_GRID_CELLS = MOVE_GRID_SIDE * MOVE_GRID_SIDE,
  MOVE_GRID_MIN_SURFACES = 128,
  MOVE_GRID_MAX_REFS = 16 * 1024 * 1024
};

struct swat3_move_grid {
  struct move_bounds bounds;
  double origin_x, origin_z;
  double x_scale, z_scale;
  uint32_t offsets[MOVE_GRID_CELLS + 1];
  uint32_t surfaces[];
};

static void sync_door_visual_and_sa(struct swat3_sim *sim, size_t di)
{
  if (!sim || di >= sim->ndoors)
    return;
  const struct swat3_door *d = &sim->doors[di];
  if (sim->loaded == 1 && sim->sub_xfms && d->submodel_idx >= 0 &&
      (uint32_t)d->submodel_idx < sim->scn.nsubmodels) {
    struct swat3_submodel_xfm *xfm = &sim->sub_xfms[d->submodel_idx];
    xfm->hinge = d->hinge;
    if (swat3_door_is_deleted(d)) {
      xfm->hidden = 1u;
      xfm->offset = (struct swat3_vec3){0};
      xfm->yaw_deg = 0.0f;
    } else if (d->door_flags & SWAT3_DOOR_SLIDING) {
      xfm->hidden = 0u;
      xfm->offset = swat3_door_offset(d);
      xfm->yaw_deg = 0.0f;
    } else {
      xfm->hidden = 0u;
      xfm->offset = (struct swat3_vec3){0};
      xfm->yaw_deg = d->open_deg;
    }
  }
  float frac = swat3_door_is_deleted(d) ? 1.0f
             : (fabsf(d->max_deg) > 1.f ? (fabsf(d->open_deg) / fabsf(d->max_deg)) : 0.0f);
  swat3_sa_set_door_open(&sim->sa, (int)di, frac);
}

static uint8_t encode_door_speed(float units_per_tick)
{
  if (!isfinite(units_per_tick) || units_per_tick <= 0.0f)
    return 0u;
  long q = lroundf(units_per_tick * 4.0f);
  if (q < 1l) q = 1l;
  if (q > 255l) q = 255l;
  return (uint8_t)q;
}

static float door_step_speed(const struct swat3_door *d)
{
  return (d && d->speed_scale) ? ((float)d->speed_scale * 0.25f) : 6.0f;
}

static void resolve_tutorial_text(struct swat3_sim *sim)
{
  if (!sim)
    return;
  sim->tutorial_text[0] = '\0';
  if (!sim->tutorial_key[0])
    return;
  for (size_t i = 0; i < sim->ntutorial_strings; i++) {
    if (sm_ieq(sim->tutorial_strings[i].key, sim->tutorial_key)) {
      snprintf(sim->tutorial_text, sizeof sim->tutorial_text, "%s",
               sim->tutorial_strings[i].text);
      return;
    }
  }
  snprintf(sim->tutorial_text, sizeof sim->tutorial_text, "%s", sim->tutorial_key);
}

static void sim_trim_span(const char **s, const char **e)
{
  while (*s < *e && (**s == ' ' || **s == '\t' || **s == '\r' || **s == '\n')) (*s)++;
  while (*e > *s && ((*e)[-1] == ' ' || (*e)[-1] == '\t' || (*e)[-1] == '\r' || (*e)[-1] == '\n')) (*e)--;
}

static int sim_span_ieq(const char *s, size_t len, const char *lit)
{
  if (!s || !lit || strlen(lit) != len)
    return 0;
  for (size_t i = 0; i < len; i++) {
    if (sm_lo(s[i]) != sm_lo(lit[i]))
      return 0;
  }
  return 1;
}

static uint32_t sim_parse_ticks(const char *s, uint32_t fallback)
{
  if (!s || !*s)
    return fallback;
  double sec = atof(s);
  if (!isfinite(sec) || sec <= 0.0)
    return 0u;
  double t = ceil(sec * 30.0);
  if (t > (double)0x3fffffu)
    return 0x3fffffu;
  return (uint32_t)t;
}

static void add_tutorial_key(struct swat3_sim *sim, size_t *cap, const char *key)
{
  if (!key || !*key || strlen(key) >= sizeof sim->tutorial_key)
    return;
  for (size_t i = 0; i < sim->ntutorial_strings; i++) {
    if (sm_ieq(sim->tutorial_strings[i].key, key))
      return;
  }
  if (sim->ntutorial_strings == *cap) {
    size_t ncap = *cap ? (*cap * 2u) : 16u;
    struct swat3_tutorial_entry *grown = realloc(sim->tutorial_strings, ncap * sizeof *grown);
    if (!grown)
      return;
    sim->tutorial_strings = grown;
    *cap = ncap;
  }
  struct swat3_tutorial_entry *ent = &sim->tutorial_strings[sim->ntutorial_strings++];
  memset(ent, 0, sizeof *ent);
  snprintf(ent->key, sizeof ent->key, "%s", key);
}

static void cache_tutorial_strings(struct swat3_sim *sim)
{
  free(sim->tutorial_strings);
  sim->tutorial_strings = NULL;
  sim->ntutorial_strings = 0;
  size_t cap = 0;
  for (size_t ti = 0; ti < sim->nsim_triggers; ti++) {
    const struct swat3_scn_entity *e = &sim->scn.entities[sim->sim_triggers[ti].entity];
    add_tutorial_key(sim, &cap, swat3_scn_ent_get(e, "TutorialMsg"));
    add_tutorial_key(sim, &cap, swat3_scn_ent_get(e, "TutorialMsgDynamic"));
  }
  if (!sim->ntutorial_strings || !sim->text)
    return;
  for (size_t i = 0; i < sim->ntutorial_strings; i++) {
    const char *s = swat3_text_find(sim->text, sim->tutorial_strings[i].key);
    if (s && s[0])
      (void)swat3_text_unescape_display(s, sim->tutorial_strings[i].text,
                                        sizeof sim->tutorial_strings[i].text);
  }
}

static uint32_t sim_sched_rem_ticks(struct swat3_trig_sched s)
{
  return ((uint32_t)(s.state_hi >> 2) << 16) | (uint32_t)s.rem_lo;
}

static uint8_t sim_sched_next_state(struct swat3_trig_sched s)
{
  return (uint8_t)(s.state_hi & 1u);
}

static unsigned sim_sched_cause(struct swat3_trig_sched s)
{
  return (s.state_hi & 2u) ? 32u : 0u;
}

static struct swat3_trig_sched sim_sched_make(uint8_t ti, uint8_t next_state,
                                              uint32_t ticks, unsigned cause)
{
  if (ticks > 0x3fffffu)
    ticks = 0x3fffffu;
  return (struct swat3_trig_sched){
    ti,
    (uint8_t)((next_state & 1u) | (cause == 32u ? 2u : 0u) |
              (((ticks >> 16) & 0x3fu) << 2)),
    (uint16_t)(ticks & 0xffffu)
  };
}

static uint32_t next_sim_rng(struct swat3_sim *sim)
{
  sim->rng_state = sim->rng_state * 1664525u + 1013904223u;
  return sim->rng_state;
}

static void sim_sched_clear(struct swat3_sim *sim, uint8_t ti)
{
  size_t w = 0;
  for (size_t r = 0; r < SWAT3_MAX_TRIG_SCHED; r++) {
    if (sim_sched_rem_ticks(sim->trig_sched[r]) == 0u)
      continue;
    if (sim->trig_sched[r].trig_idx == ti)
      continue;
    if (w != r)
      sim->trig_sched[w] = sim->trig_sched[r];
    w++;
  }
  for (; w < SWAT3_MAX_TRIG_SCHED; w++)
    memset(&sim->trig_sched[w], 0, sizeof sim->trig_sched[w]);
}

static int sim_sched_push(struct swat3_sim *sim, uint8_t ti, uint8_t next_state,
                          uint32_t ticks, unsigned cause)
{
  if (!ticks)
    return -1;
  sim_sched_clear(sim, ti);
  for (size_t i = 0; i < SWAT3_MAX_TRIG_SCHED; i++) {
    if (sim_sched_rem_ticks(sim->trig_sched[i]) == 0u) {
      sim->trig_sched[i] = sim_sched_make(ti, next_state, ticks, cause);
      return 0;
    }
  }
  return -1;
}

static void sim_exec_target_list(struct swat3_sim *sim, const char *targets,
                                 unsigned cause, int depth);

static void sim_apply_fired_post_state(struct swat3_sim *sim, size_t ti, uint8_t flags)
{
  const struct swat3_sim_trigger_def *t = &sim->sim_triggers[ti];
  sim_sched_clear(sim, (uint8_t)ti);
  if (t->once) {
    sim->trig_state[ti] = (uint8_t)(flags | 3u);
  } else if (t->reset_ticks > 0u &&
             sim_sched_push(sim, (uint8_t)ti, 0u, t->reset_ticks, 0u) == 0) {
    sim->trig_state[ti] = (uint8_t)(flags | 2u);
  } else {
    sim->trig_state[ti] = (uint8_t)(flags | 0u);
  }
}

static void sim_emit_trigger_dialog(struct swat3_sim *sim, const struct swat3_scn_entity *e)
{
  const char *d_stealth = swat3_scn_ent_get(e, "Dialog");
  const char *d_dyn = swat3_scn_ent_get(e, "DynamicDialog");
  const char *dlg = (sim->roe_mode == SWAT3_ROE_DYNAMIC)
                  ? (d_dyn && *d_dyn ? d_dyn : d_stealth)
                  : (d_stealth && *d_stealth ? d_stealth : d_dyn);
  if (!dlg || !*dlg)
    return;
  char noun[32] = "", verb[32] = "", var[32] = "";
  if (sscanf(dlg, "%31s %31s %31s", noun, verb, var) != 3)
    return;
  for (size_t i = 0; noun[i]; i++)
    if (noun[i] >= 'a' && noun[i] <= 'z') noun[i] = (char)(noun[i] - 32);
  for (size_t i = 0; verb[i]; i++)
    if (verb[i] >= 'a' && verb[i] <= 'z') verb[i] = (char)(verb[i] - 32);
  for (size_t i = 0; var[i]; i++)
    if (var[i] >= 'a' && var[i] <= 'z') var[i] = (char)(var[i] - 32);
  char cue[112];
  snprintf(cue, sizeof cue, "@DLG:%s:%s:%s", noun, verb, var);
  swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, sim->player.pos, -1, cue);
  char logline[112];
  snprintf(logline, sizeof logline, "%s: %s (%s)", noun, verb, var);
  push_radio_text_only(sim, logline);
}

static void sim_fire_trigger(struct swat3_sim *sim, size_t ti, unsigned cause, int depth)
{
  if (!sim || ti >= sim->nsim_triggers || ti >= SWAT3_MAX_SIM_TRIGGERS || depth > 16)
    return;
  const struct swat3_sim_trigger_def *t = &sim->sim_triggers[ti];
  const struct swat3_scn_entity *e = &sim->scn.entities[t->entity];
  if (t->spawnflags & 2048u)
    sim->exit_triggered = 1u;

  const char *msg_stealth = swat3_scn_ent_get(e, "TutorialMsg");
  const char *msg_dyn = swat3_scn_ent_get(e, "TutorialMsgDynamic");
  const char *chosen = (sim->roe_mode == SWAT3_ROE_DYNAMIC)
                     ? (msg_dyn && *msg_dyn ? msg_dyn : msg_stealth)
                     : (msg_stealth && *msg_stealth ? msg_stealth : msg_dyn);
  if (chosen && *chosen) {
    snprintf(sim->tutorial_key, sizeof sim->tutorial_key, "%s", chosen);
    resolve_tutorial_text(sim);
  }
  sim_emit_trigger_dialog(sim, e);

  if (t->kind == 4u) {
    const char *grp = swat3_scn_ent_get(e, "Group");
    if (grp && *grp) {
      size_t members[64];
      size_t nmemb = 0u;
      for (size_t mj = 0; mj < sim->nsim_triggers && mj < SWAT3_MAX_SIM_TRIGGERS; mj++) {
        if (sim->sim_triggers[mj].kind != 4u ||
            (sim->trig_state[mj] & SWAT3_TRIG_STATE_MASK) == 3u)
          continue;
        const struct swat3_scn_entity *em = &sim->scn.entities[sim->sim_triggers[mj].entity];
        const char *g2 = swat3_scn_ent_get(em, "Group");
        if (g2 && sm_ieq(grp, g2) && nmemb < 64u)
          members[nmemb++] = mj;
      }
      if (nmemb > 0u) {
        size_t pick = (size_t)(next_sim_rng(sim) % (uint32_t)nmemb);
        for (size_t k = 0; k < nmemb; k++) {
          uint8_t mflags = sim->trig_state[members[k]] & (uint8_t)~SWAT3_TRIG_STATE_MASK;
          sim_apply_fired_post_state(sim, members[k], mflags);
        }
        for (size_t k = 0; k < nmemb; k++) {
          const struct swat3_scn_entity *em = &sim->scn.entities[sim->sim_triggers[members[k]].entity];
          const char *cmd = swat3_scn_ent_get(em, k == pick ? "Target" : "Target2");
          if (cmd && *cmd)
            sim_exec_target_list(sim, cmd, cause, depth + 1);
        }
      }
      return;
    }
  }

  uint8_t flags = sim->trig_state[ti] & (uint8_t)~SWAT3_TRIG_STATE_MASK;
  if (t->kind == 1u)
    flags ^= SWAT3_TRIG_FLAG_SWITCH;

  const char *target = NULL;
  if (t->kind == 1u) {
    target = swat3_scn_ent_get(e, (flags & SWAT3_TRIG_FLAG_SWITCH) ? "Target" : "Target2");
  } else if (t->kind == 2u) {
    target = swat3_scn_ent_get(e, cause == 32u ? "Target2" : "Target");
  } else if (t->kind == 4u) {
    uint32_t roll = next_sim_rng(sim) % 100u;
    target = swat3_scn_ent_get(e, roll < t->chance ? "Target" : "Target2");
  } else {
    target = swat3_scn_ent_get(e, "Target");
  }

  if (t->kind == 5u) {
    uint32_t wait = t->freq_ticks +
                    (t->rand_add_ticks ? (next_sim_rng(sim) % (t->rand_add_ticks + 1u)) : 0u);
    if (sim_sched_push(sim, (uint8_t)ti, 1u, wait, 0u) == 0)
      sim->trig_state[ti] = (uint8_t)(flags | 1u);
    else
      sim->trig_state[ti] = (uint8_t)(flags | 0u);
  } else {
    sim_apply_fired_post_state(sim, ti, flags);
  }

  if (target && *target)
    sim_exec_target_list(sim, target, cause, depth + 1);
}

static void sim_activate_trigger(struct swat3_sim *sim, size_t ti, unsigned cause, int depth)
{
  if (!sim || ti >= sim->nsim_triggers || ti >= SWAT3_MAX_SIM_TRIGGERS)
    return;
  if ((sim->trig_state[ti] & SWAT3_TRIG_STATE_MASK) != 0u)
    return;
  const struct swat3_sim_trigger_def *t = &sim->sim_triggers[ti];
  if (t->delay_ticks == 0u) {
    sim_fire_trigger(sim, ti, cause, depth);
  } else if (sim_sched_push(sim, (uint8_t)ti, 1u, t->delay_ticks, cause) == 0) {
    sim->trig_state[ti] = (uint8_t)((sim->trig_state[ti] & ~SWAT3_TRIG_STATE_MASK) | 1u);
  } else {
    sim_fire_trigger(sim, ti, cause, depth);
  }
}

static void sim_handle_game_event(struct swat3_sim *sim, const char *verb, size_t verb_len)
{
  if (!sim || !verb || verb_len <= 6u)
    return;
  if (!(sim_span_ieq(verb, 5u, "event") && (verb[5] == ' ' || verb[5] == '\t')))
    return;
  const char *es = verb + 6u;
  const char *ee = verb + verb_len;
  sim_trim_span(&es, &ee);
  if (es >= ee || (size_t)(ee - es) >= 32u)
    return;
  char evname[32];
  size_t elen = (size_t)(ee - es);
  memcpy(evname, es, elen);
  evname[elen] = '\0';
  int bit = swat3_objectives_event_bit(sim, evname);
  if (bit < 0 || bit >= SWAT3_MAX_SCENE_EVENTS)
    return;
  const uint16_t bmask = (uint16_t)(1u << bit);
  const int first = !(sim->scene_event_mask & bmask);
  sim->scene_event_mask |= bmask;
  if (sim->scene_event_counts[bit] < 255u)
    sim->scene_event_counts[bit]++;
  if ((sim->valor_event_mask & bmask) != 0u &&
      sim->scene_event_counts[bit] >= sim->valor_event_req[bit])
    sim->valor_earned |= bmask;

  if (bit == SWAT3_EVT_DEFUSED_BOMB) {
    if (sim->shot_device_mask)
      sim->disarmed_devices |= sim->shot_device_mask;
    if (first && sim->objective_strings.defused[0])
      push_radio_text_only(sim, sim->objective_strings.defused);
    if (first)
      swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, sim->player.pos, -1, "@DLG:RED_TEAM:BMB_DISARMED:ALL");
  } else if (bit == SWAT3_EVT_BOMB_EXPLODED && first) {
    push_radio_text_only(sim, sim->objective_strings.bomb_detonation[0]
                              ? sim->objective_strings.bomb_detonation
                              : "TOC: Explosive device detonated!");
    swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, sim->player.pos, -1, "@DLG:ELEMENT:BOMB_DETONATED:ALL");
  } else if ((bmask & sim->prevent_event_mask) != 0u && first) {
    push_radio_text_only(sim, "TOC: Critical mission event occurred - mission failed!");
  }
}

static void sim_exec_target_list(struct swat3_sim *sim, const char *targets,
                                 unsigned cause, int depth);

static void sim_apply_named_verb(struct swat3_sim *sim, const char *name, size_t name_len,
                                 const char *verb, size_t verb_len, unsigned cause, int depth)
{
  if (sim_span_ieq(name, name_len, "null") || depth > 16)
    return;
  if (sim_span_ieq(name, name_len, "gameeventsender")) {
    sim_handle_game_event(sim, verb, verb_len);
    return;
  }

  const int is_open = sim_span_ieq(verb, verb_len, "open");
  const int is_close = sim_span_ieq(verb, verb_len, "close");
  const int is_toggle = sim_span_ieq(verb, verb_len, "toggle");
  const int is_delete = sim_span_ieq(verb, verb_len, "delete");
  const int is_enable = sim_span_ieq(verb, verb_len, "enable");
  const int is_disable = sim_span_ieq(verb, verb_len, "disable");
  const int is_on = sim_span_ieq(verb, verb_len, "on");
  const int is_off = sim_span_ieq(verb, verb_len, "off");
  const int is_trigger = (verb == NULL) || sim_span_ieq(verb, verb_len, "trigger");

  if (is_open || is_close || is_toggle || is_delete) {
    for (size_t di = 0; di < sim->ndoors; di++) {
      struct swat3_door *d = &sim->doors[di];
      int ent_i = sim->door_ent_idx[di];
      if (ent_i < 0 || (uint32_t)ent_i >= sim->scn.nentities)
        continue;
      const char *tn = swat3_scn_ent_get(&sim->scn.entities[ent_i], "TargetName");
      if (!tn || !sim_span_ieq(name, name_len, tn))
        continue;
      if (is_delete) {
        d->door_flags |= SWAT3_DOOR_DELETED;
        d->open_deg = d->max_deg;
        d->target_deg = d->max_deg;
        d->locked = 0u;
        d->c2_planted = 0u;
        sync_door_visual_and_sa(sim, di);
      } else if (!swat3_door_is_deleted(d)) {
        if (is_open) d->target_deg = d->max_deg;
        else if (is_close) d->target_deg = 0.0f;
        else d->target_deg = (fabsf(d->target_deg) < 5.0f) ? d->max_deg : 0.0f;
        if (!(d->door_flags & SWAT3_DOOR_TARGET))
          swat3_ai_notify_event(sim, SWAT3_SA_DOOR, swat3_door_midpoint(sim, d));
      }
    }
    if (is_delete && sim->loaded == 1 && sim->sub_xfms) {
      for (uint32_t e = 0; e < sim->scn.nentities; e++) {
        const struct swat3_scn_entity *ent = &sim->scn.entities[e];
        if (ent->model_idx < 1 || (uint32_t)ent->model_idx > sim->scn.nsubmodels)
          continue;
        const char *tn = swat3_scn_ent_get(ent, "TargetName");
        if (tn && sim_span_ieq(name, name_len, tn))
          sim->sub_xfms[ent->model_idx - 1].hidden = 1u;
      }
    }
  }

  if (sim->world_entities && (is_enable || is_disable || is_trigger || is_on || is_off)) {
    char target_buf[sizeof sim->world_entities->entities[0].name];
    if (name_len < sizeof target_buf) {
      memcpy(target_buf, name, name_len);
      target_buf[name_len] = '\0';
      int mode = SWAT3_WORLD_TOGGLE;
      if (is_enable || is_on)
        mode = SWAT3_WORLD_ON;
      else if (is_disable || is_off)
        mode = SWAT3_WORLD_OFF;
      swat3_world_entities_trigger(sim->world_entities, sim, target_buf, mode);
    }
  }

  if (is_enable || is_disable || is_delete || is_trigger || is_on || is_off) {
    for (size_t ti = 0; ti < sim->nsim_triggers && ti < SWAT3_MAX_SIM_TRIGGERS; ti++) {
      const struct swat3_sim_trigger_def *t = &sim->sim_triggers[ti];
      const struct swat3_scn_entity *ent = &sim->scn.entities[t->entity];
      const char *tn = swat3_scn_ent_get(ent, "TargetName");
      if (!tn || !sim_span_ieq(name, name_len, tn))
        continue;
      uint8_t flags = sim->trig_state[ti] & (uint8_t)~SWAT3_TRIG_STATE_MASK;
      uint8_t st = sim->trig_state[ti] & SWAT3_TRIG_STATE_MASK;
      if (t->kind == 5u) {
        if (is_off || is_disable || is_delete) {
          sim->trig_state[ti] = (uint8_t)(flags | 3u);
          sim_sched_clear(sim, (uint8_t)ti);
        } else if (is_on || is_enable) {
          if (st == 3u) {
            uint32_t wait = t->freq_ticks +
                            (t->rand_add_ticks ? (next_sim_rng(sim) % (t->rand_add_ticks + 1u)) : 0u);
            if (sim_sched_push(sim, (uint8_t)ti, 1u, wait, 0u) == 0)
              sim->trig_state[ti] = (uint8_t)(flags | 1u);
            else
              sim->trig_state[ti] = flags;
          }
        } else if (is_trigger && st != 3u) {
          sim_fire_trigger(sim, ti, cause, depth);
        }
      } else {
        if (is_disable || is_delete) {
          sim->trig_state[ti] = (uint8_t)(flags | 3u);
          sim_sched_clear(sim, (uint8_t)ti);
        } else if (is_enable) {
          if (st == 3u)
            sim->trig_state[ti] = flags;
        } else if (is_trigger) {
          sim_activate_trigger(sim, ti, cause, depth);
        }
      }
    }
  }
  if (sim->loaded == 1 && depth < 16) {
    for (uint32_t e = 0; e < sim->scn.nentities; e++) {
      const struct swat3_scn_entity *ent = &sim->scn.entities[e];
      if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "info_commandgroup"))
        continue;
      const char *tn = swat3_scn_ent_get(ent, "TargetName");
      const char *tgt = swat3_scn_ent_get(ent, "Target");
      if (!tn || !tgt || !*tgt || !sim_span_ieq(name, name_len, tn))
        continue;
      if (!verb || !verb_len || strchr(tgt, '=')) {
        sim_exec_target_list(sim, tgt, cause, depth + 1);
      } else {
        const char *p = tgt;
        while (*p) {
          const char *comma = strchr(p, ',');
          const char *ts = p;
          const char *te = comma ? comma : (p + strlen(p));
          sim_trim_span(&ts, &te);
          if (ts < te)
            sim_apply_named_verb(sim, ts, (size_t)(te - ts), verb, verb_len, cause, depth + 1);
          p = comma ? comma + 1 : te;
        }
      }
    }
  }
}

static void sim_exec_target_list(struct swat3_sim *sim, const char *targets,
                                 unsigned cause, int depth)
{
  if (!sim || !targets || !*targets || depth > 16)
    return;
  const char *p = targets;
  for (unsigned ncmd = 0; *p && ncmd < 32u; ncmd++) {
    const char *end = p;
    const char *eq = NULL;
    unsigned paren = 0u;
    for (; *end; end++) {
      if (*end == ',' && !paren) break;
      if (*end == '=' && !paren && !eq) eq = end;
      if (*end == '(') paren++;
      else if (*end == ')' && paren) paren--;
    }
    const char *ns = p;
    const char *ne = eq ? eq : end;
    sim_trim_span(&ns, &ne);
    p = *end ? end + 1 : end;
    if (ns >= ne)
      continue;
    size_t nlen = (size_t)(ne - ns);
    if (!eq) {
      sim_apply_named_verb(sim, ns, nlen, NULL, 0u, cause, depth);
      continue;
    }
    const char *vs = eq + 1;
    const char *ve = end;
    sim_trim_span(&vs, &ve);
    if (vs < ve && *vs == '(' && ve[-1] == ')') {
      const char *sub = vs + 1;
      const char *sub_end = ve - 1;
      while (sub < sub_end) {
        const char *comma = sub;
        while (comma < sub_end && *comma != ',') comma++;
        const char *ws = sub, *we = comma;
        sim_trim_span(&ws, &we);
        if (ws < we)
          sim_apply_named_verb(sim, ns, nlen, ws, (size_t)(we - ws), cause, depth);
        sub = comma < sub_end ? comma + 1 : comma;
      }
    } else {
      sim_apply_named_verb(sim, ns, nlen, vs, (size_t)(ve - vs), cause, depth);
    }
  }
}

static int entity_in_startup_random(const struct swat3_scn_entity *e)
{
  const char *cls = swat3_scn_ent_get(e, "classname");
  if (!sm_ieq(cls, "Trigger_Random"))
    return 0;
  const char *st_s = swat3_scn_ent_get(e, "State");
  const char *td_s = swat3_scn_ent_get(e, "TriggerDelay");
  int st = st_s ? atoi(st_s) : 0;
  double td = td_s ? atof(td_s) : 0.0;
  return st == 1 && (!isfinite(td) || td <= 0.0);
}

static void collect_sim_triggers(struct swat3_sim *sim)
{
  free(sim->sim_triggers);
  sim->sim_triggers = NULL;
  sim->nsim_triggers = 0;
  memset(sim->trig_state, 0, sizeof sim->trig_state);
  memset(sim->trig_sched, 0, sizeof sim->trig_sched);
  if (sim->loaded != 1 || !sim->scn.nentities)
    return;

  sim->sim_triggers = calloc(SWAT3_MAX_SIM_TRIGGERS, sizeof *sim->sim_triggers);
  if (!sim->sim_triggers)
    return;
  for (uint32_t e = 0; e < sim->scn.nentities && sim->nsim_triggers < SWAT3_MAX_SIM_TRIGGERS; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    const char *cls = swat3_scn_ent_get(ent, "classname");
    uint8_t kind = 255u;
    if (sm_ieq(cls, "Trigger")) kind = 0u;
    else if (sm_ieq(cls, "Trigger_Switch")) kind = 1u;
    else if (sm_ieq(cls, "Trigger_Device")) kind = 2u;
    else if (sm_ieq(cls, "Info_Trigger")) kind = 3u;
    else if (sm_ieq(cls, "Trigger_Random")) {
      if (entity_in_startup_random(ent))
        continue;
      kind = 4u;
    } else if (sm_ieq(cls, "timer")) {
      kind = 5u;
    }
    if (kind == 255u)
      continue;

    const char *sf_s = swat3_scn_ent_get(ent, "spawnflags");
    unsigned long sf = sf_s ? strtoul(sf_s, NULL, 10) : 0ul;
    const char *tut = swat3_scn_ent_get(ent, "TutorialMsg");
    const char *tut_d = swat3_scn_ent_get(ent, "TutorialMsgDynamic");
    const char *dlg = swat3_scn_ent_get(ent, "Dialog");
    const char *dlg_d = swat3_scn_ent_get(ent, "DynamicDialog");
    const char *tgt = swat3_scn_ent_get(ent, "Target");
    const char *tgt2 = swat3_scn_ent_get(ent, "Target2");
    if (kind != 5u && !tut && !tut_d && (!dlg || !*dlg) && (!dlg_d || !*dlg_d) &&
        !(sf & (2048ul | 32ul)) && (!tgt || !*tgt) && (!tgt2 || !*tgt2))
      continue;

    size_t ti = sim->nsim_triggers++;
    struct swat3_sim_trigger_def *t = &sim->sim_triggers[ti];
    t->entity = e;
    t->spawnflags = (uint32_t)(sf & 0xfffffffful);
    t->delay_ticks = sim_parse_ticks(swat3_scn_ent_get(ent, "TriggerDelay"), 0u);
    const char *rd_s = swat3_scn_ent_get(ent, "ResetDelay");
    double rd = rd_s ? atof(rd_s) : 0.0;
    t->once = rd < 0.0 ? 1 : 0;
    t->reset_ticks = rd > 0.0 ? sim_parse_ticks(rd_s, 0u) : 0u;
    t->kind = kind;
    int ch = swat3_scn_ent_get(ent, "Chance") ? atoi(swat3_scn_ent_get(ent, "Chance")) : 50;
    t->chance = (uint8_t)(ch < 0 ? 0 : (ch > 100 ? 100 : ch));
    if (kind == 5u) {
      t->freq_ticks = sim_parse_ticks(swat3_scn_ent_get(ent, "Frequency"), 30u);
      if (t->freq_ticks == 0u) t->freq_ticks = 1u;
      t->rand_add_ticks = sim_parse_ticks(swat3_scn_ent_get(ent, "RandomAddTime"), 0u);
      t->init_state = (sf & 1ul) ? 3u : 1u;
      t->init_switch = 0u;
    } else {
      int st = atoi(swat3_scn_ent_get(ent, "State") ? swat3_scn_ent_get(ent, "State") : "0");
      if (st < 0 || st > 3) st = 0;
      t->init_state = (uint8_t)st;
      t->init_switch = (kind == 1u &&
                        atoi(swat3_scn_ent_get(ent, "Switch") ? swat3_scn_ent_get(ent, "Switch") : "0") != 0)
                       ? 1u : 0u;
    }
    sim->trig_state[ti] = (uint8_t)(t->init_state | (t->init_switch ? SWAT3_TRIG_FLAG_SWITCH : 0u));
    if (t->init_state == 1u) {
      if (kind == 5u) {
        uint32_t wait = t->freq_ticks +
                        (t->rand_add_ticks ? (next_sim_rng(sim) % (t->rand_add_ticks + 1u)) : 0u);
        if (sim_sched_push(sim, (uint8_t)ti, 1u, wait, 0u) != 0)
          sim->trig_state[ti] &= (uint8_t)~SWAT3_TRIG_STATE_MASK;
      } else if (t->spawnflags & 2048ul) {
        sim->trig_state[ti] &= (uint8_t)~SWAT3_TRIG_STATE_MASK;
      } else {
        uint32_t wait = t->delay_ticks > 0u ? t->delay_ticks : 1u;
        if (sim_sched_push(sim, (uint8_t)ti, 1u, wait, 0u) != 0)
          sim->trig_state[ti] &= (uint8_t)~SWAT3_TRIG_STATE_MASK;
      }
    } else if (t->init_state == 2u &&
               (t->reset_ticks == 0u || sim_sched_push(sim, (uint8_t)ti, 0u, t->reset_ticks, 0u) != 0)) {
      sim->trig_state[ti] &= (uint8_t)~SWAT3_TRIG_STATE_MASK;
    }
  }
}

static void run_startup_random_triggers(struct swat3_sim *sim, uint32_t *rng)
{
  if (!sim || sim->loaded != 1 || !sim->scn.nentities || !rng)
    return;
  uint8_t *done = calloc(sim->scn.nentities, 1u);
  if (!done)
    return;
  for (uint32_t i = 0; i < sim->scn.nentities; i++) {
    if (done[i])
      continue;
    const struct swat3_scn_entity *ei = &sim->scn.entities[i];
    if (!entity_in_startup_random(ei))
      continue;
    const char *grp = swat3_scn_ent_get(ei, "Group");
    if (grp && *grp) {
      uint32_t members[64];
      uint32_t nmemb = 0u;
      for (uint32_t j = i; j < sim->scn.nentities; j++) {
        if (done[j]) continue;
        const struct swat3_scn_entity *ej = &sim->scn.entities[j];
        if (!entity_in_startup_random(ej)) continue;
        const char *g2 = swat3_scn_ent_get(ej, "Group");
        if (g2 && sm_ieq(grp, g2)) {
          done[j] = 1u;
          if (nmemb < 64u)
            members[nmemb++] = j;
        }
      }
      if (nmemb > 0u) {
        uint32_t pick = next_spawn_rng(rng) % nmemb;
        for (uint32_t k = 0; k < nmemb; k++) {
          const struct swat3_scn_entity *em = &sim->scn.entities[members[k]];
          const char *cmd = swat3_scn_ent_get(em, k == pick ? "Target" : "Target2");
          if (cmd && *cmd)
            sim_exec_target_list(sim, cmd, 0u, 0);
        }
      }
    } else {
      done[i] = 1u;
      const char *ch_s = swat3_scn_ent_get(ei, "Chance");
      int chance = ch_s ? atoi(ch_s) : 50;
      if (chance < 0) chance = 0;
      if (chance > 100) chance = 100;
      uint32_t roll = next_spawn_rng(rng) % 100u;
      const char *cmd = swat3_scn_ent_get(ei, roll < (unsigned)chance ? "Target" : "Target2");
      if (cmd && *cmd)
        sim_exec_target_list(sim, cmd, 0u, 0);
    }
  }
  free(done);
}

void swat3_sim_trigger_door_close_target(struct swat3_sim *sim, size_t door_idx)
{
  if (!sim || sim->loaded != 1 || door_idx >= sim->ndoors)
    return;
  int ent_i = sim->door_ent_idx[door_idx];
  if (ent_i < 0 || (uint32_t)ent_i >= sim->scn.nentities)
    return;
  const char *ct = swat3_scn_ent_get(&sim->scn.entities[ent_i], "CloseTarget");
  if (ct && *ct)
    sim_exec_target_list(sim, ct, 0u, 0);
}

static int sim_touches_box(const struct swat3_scn_submodel *m, struct swat3_vec3 p)
{
  return p.x + 16.f >= m->bmin.x && p.x - 16.f <= m->bmax.x &&
         p.y + 64.f >= m->bmin.y && p.y <= m->bmax.y &&
         p.z + 16.f >= m->bmin.z && p.z - 16.f <= m->bmax.z;
}

void swat3_sim_notify_trigger_entity(struct swat3_sim *sim, uint32_t ent_idx, unsigned cause)
{
  if (!sim || sim->loaded != 1)
    return;
  for (size_t ti = 0; ti < sim->nsim_triggers && ti < SWAT3_MAX_SIM_TRIGGERS; ti++) {
    if (sim->sim_triggers[ti].entity == ent_idx) {
      sim_activate_trigger(sim, ti, cause, 0);
      return;
    }
  }
}

static void step_sim_triggers(struct swat3_sim *sim)
{
  if (!sim || sim->loaded != 1 || !sim->nsim_triggers)
    return;
  uint8_t fire_q[SWAT3_MAX_TRIG_SCHED];
  unsigned fire_cause[SWAT3_MAX_TRIG_SCHED];
  size_t nfire = 0;
  size_t w = 0;
  for (size_t r = 0; r < SWAT3_MAX_TRIG_SCHED; r++) {
    struct swat3_trig_sched s = sim->trig_sched[r];
    uint32_t rem = sim_sched_rem_ticks(s);
    if (rem == 0u)
      continue;
    if (s.trig_idx >= sim->nsim_triggers || s.trig_idx >= SWAT3_MAX_SIM_TRIGGERS)
      continue;
    rem--;
    uint8_t ns = sim_sched_next_state(s);
    unsigned cause = sim_sched_cause(s);
    if (rem == 0u) {
      uint8_t st = sim->trig_state[s.trig_idx] & SWAT3_TRIG_STATE_MASK;
      if (ns == 1u && st == 1u) {
        fire_q[nfire] = s.trig_idx;
        fire_cause[nfire] = cause;
        nfire++;
      } else if (ns == 0u && st == 2u) {
        sim->trig_state[s.trig_idx] &= (uint8_t)~SWAT3_TRIG_STATE_MASK;
      }
    } else {
      sim->trig_sched[w++] = sim_sched_make(s.trig_idx, ns, rem, cause);
    }
  }
  for (; w < SWAT3_MAX_TRIG_SCHED; w++)
    memset(&sim->trig_sched[w], 0, sizeof sim->trig_sched[w]);
  for (size_t i = 0; i < nfire; i++)
    sim_fire_trigger(sim, fire_q[i], fire_cause[i], 0);

  for (size_t ti = 0; ti < sim->nsim_triggers && ti < SWAT3_MAX_SIM_TRIGGERS; ti++) {
    const struct swat3_sim_trigger_def *t = &sim->sim_triggers[ti];
    if (!(t->spawnflags & (1u | 2u | 4u | 128u | 256u)))
      continue;
    const struct swat3_scn_entity *e = &sim->scn.entities[t->entity];
    if (e->model_idx <= 0 || (uint32_t)e->model_idx > sim->scn.nsubmodels)
      continue;
    const struct swat3_scn_submodel *m = &sim->scn.submodels[e->model_idx - 1];
    int inside = 0;
    if ((t->spawnflags & 1u) && sim->player.health > 0 && sim_touches_box(m, sim->player.pos))
      inside = 1;
    for (size_t j = 0; j < sim->nnpcs && !inside; j++) {
      const struct swat3_npc *n = &sim->npcs[j];
      if (!n->active || n->state == SWAT3_NPC_INCAPACITATED)
        continue;
      unsigned bit = (n->role == SWAT3_ROLE_OFFICER) ? (n->human_controlled ? 1u : 2u)
                   : (n->role == SWAT3_ROLE_SUSPECT ? 4u : (128u | 256u));
      if ((t->spawnflags & bit) && sim_touches_box(m, n->pos))
        inside = 1;
    }
    int was_inside = (sim->trig_state[ti] & SWAT3_TRIG_FLAG_INSIDE) != 0u;
    if (inside) sim->trig_state[ti] |= SWAT3_TRIG_FLAG_INSIDE;
    else sim->trig_state[ti] &= (uint8_t)~SWAT3_TRIG_FLAG_INSIDE;
    if (inside && !was_inside && (sim->trig_state[ti] & SWAT3_TRIG_STATE_MASK) == 0u)
      sim_activate_trigger(sim, ti, 1u, 0);
  }
}

static void clear_poly_triangulations(struct swat3_sim *sim)
{
  free(sim->poly_tri_spans);
  free(sim->poly_tri_indices);
  sim->poly_tri_spans = NULL;
  sim->poly_tri_indices = NULL;
  sim->npoly_tri_spans = sim->npoly_tri_indices = 0;
}

static void clear_movement_surfaces(struct swat3_sim *sim)
{
  free(sim->floor_surfaces);
  sim->floor_surfaces = NULL;
  sim->nfloor_surfaces = 0;
  free(sim->ceil_surfaces);
  sim->ceil_surfaces = NULL;
  sim->nceil_surfaces = 0;
  free(sim->wall_surfaces);
  sim->wall_surfaces = NULL;
  sim->nwall_surfaces = 0;
  free(sim->floor_grid);
  free(sim->ceil_grid);
  free(sim->wall_grid);
  sim->floor_grid = sim->ceil_grid = sim->wall_grid = NULL;
  clear_poly_triangulations(sim);
}

static void clear_scene(struct swat3_sim *sim)
{
  if (sim->world_entities)
    swat3_world_entities_reset(sim->world_entities);
  swat3_physics_fx_destroy(sim->physics_fx);
  if (sim->tac_graph)
    swat3_tactical_graph_reset(sim->tac_graph);
  free(sim->sub_xfms);
  sim->sub_xfms = NULL;
  free(sim->sim_triggers);
  sim->sim_triggers = NULL;
  sim->nsim_triggers = 0;
  free(sim->tutorial_strings);
  sim->tutorial_strings = NULL;
  sim->ntutorial_strings = 0;
  sim->tutorial_text[0] = '\0';
  if (sim->text)
    swat3_text_clear_mission(sim->text);
  if (sim->loaded == 1)
    swat3_fmt_free_scn(&sim->scn);
  clear_movement_surfaces(sim);
  free(sim->trace_blocks);
  sim->trace_blocks = NULL;
  sim->scene_geom_hash = 0u;
  sim->scene_geom_polys = sim->scene_geom_planes = NULL;
  sim->scene_geom_verts = sim->scene_geom_indices = NULL;
  sim->scene_geom_npolys = sim->scene_geom_nplanes = 0u;
  sim->scene_geom_nverts = sim->scene_geom_ncorners = 0u;
}

void swat3_sim_shutdown(struct swat3_sim *sim)
{
  if (!sim)
    return;
  clear_scene(sim);
  free(sim->world_entities);
  sim->world_entities = NULL;
  free(sim->physics_fx);
  free(sim->tac_graph);
  sim->tac_graph = NULL;
  sim->physics_fx = NULL;
  clear_mission_skin_gsms(sim);
  free(sim->skin_gsms);
  sim->skin_gsms = NULL;
  sim->cap_skin_gsms = 0;
  if (sim->has_gsm_officer) swat3_fmt_free_gsm(&sim->gsm_officer);
  if (sim->has_gsm_suspect) swat3_fmt_free_gsm(&sim->gsm_suspect);
  if (sim->has_gsm_hostage) swat3_fmt_free_gsm(&sim->gsm_hostage);
  for (size_t i = 0; i < SWAT3_SHARED_GEAR_MODELS; i++)
    swat3_fmt_free_gsm(&sim->shared_gear[i]);
  for (size_t i = 0; i < sim->weapons.count; i++) {
    if (sim->has_gsm_wpn[i])
      swat3_fmt_free_gsm(&sim->gsm_wpns[i]);
  }
  for(int role=0;role<3;role++)for(int j=0;j<SWAT3_CHAR_ANIM_COUNT;j++)
    swat3_fmt_free_gsa(&sim->character_anims[role][j]);
  for (size_t i = 0; i < sim->nmissions; i++) {
    free(sim->missions[i].briefing);
    for (int t = 0; t < 3; t++)
      free(sim->missions[i].intel_tabs[t]);
  }
  free(sim->missions);
  free(sim->chapters);
  for (size_t i = 0; i < sim->nscenario_defs; i++)
    free(sim->scenario_defs[i].briefing);
  free(sim->scenario_defs);
  swat3_vfs_free_listing(&sim->scenarios);
  swat3_vfs_free_listing(&sim->campaigns);
  swat3_vfs_free_listing(&sim->mods);
  swat3_roster_free(&sim->roster);
  swat3_ent_templates_free(&sim->ent_templates);
  free(sim->inv_anims);
  sim->inv_anims = NULL;
  sim->ninv_anims = sim->cap_inv_anims = 0;
  free(sim->hud_cat);
  sim->hud_cat = NULL;
  if (sim->has_credits) {
    swat3_fmt_free_credits(&sim->credits);
    sim->has_credits = 0;
  }
  if (sim->mp_cat) {
    swat3_mp_catalog_free(sim->mp_cat);
    sim->mp_cat = NULL;
  }
  if (sim->anim_cat) {
    swat3_anim_catalog_free(sim->anim_cat);
    free(sim->anim_cat);
    sim->anim_cat = NULL;
  }
  if (sim->text) {
    swat3_text_free(sim->text);
    free(sim->text);
    sim->text = NULL;
  }
  if (sim->swat4_owned_cats) {
    if (sim->swat4_cat) {
      swat4_catalog_free(sim->swat4_cat);
      free(sim->swat4_cat);
    }
    if (sim->swat4_equip) {
      swat4_equip_free(sim->swat4_equip);
      free(sim->swat4_equip);
    }
  }
  sim->swat4_cat = NULL;
  sim->swat4_equip = NULL;
  sim->swat4_owned_cats = 0;
  memset(sim, 0, sizeof *sim);
}

static int floor_surface(const struct swat3_scn *scn, uint32_t poly_idx,
                         const struct swat3_scn_poly *p,
                         struct swat3_floor_surface *floor)
{
  if (p->num_verts < 3 || p->plane_idx >= scn->nplanes ||
      p->first_corner > scn->ncorners || p->num_verts > scn->ncorners - p->first_corner ||
      scn->planes[p->plane_idx].ny < 0.65f || (p->alpha != 0u && p->alpha < 240u) ||
      (p->flags & (SWAT3_SCN_SURFACE_PROP | SWAT3_SCN_SURFACE_NOCLIP)) != 0u)
    return 0;
  const char *tn = p->tex_name;
  if (sm_ieq(tn, "portal") || sm_ieq(tn, "hint") || sm_ieq(tn, "skip") ||
      sm_ieq(tn, "origin") || sm_ieq(tn, "null") || sm_ieq(tn, "nodraw") ||
      sm_icontains(tn, "trigger") || sm_icontains(tn, "sky") ||
      sm_icontains(tn, "glass") || sm_icontains(tn, "window"))
    return 0;
  float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f, py_avg = 0.f;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    const uint32_t vertex = scn->indices[p->first_corner + k];
    if (vertex >= scn->nverts)
      return 0;
    const struct swat3_vec3 v = scn->verts[vertex];
    if (v.x < x0) x0 = v.x;
    if (v.x > x1) x1 = v.x;
    if (v.z < z0) z0 = v.z;
    if (v.z > z1) z1 = v.z;
    py_avg += v.y;
  }
  *floor = (struct swat3_floor_surface){{x0 - 1.5f, x1 + 1.5f, z0 - 1.5f, z1 + 1.5f},
                                       py_avg / (float)p->num_verts,
                                       poly_idx,
                                       (uint8_t)swat3_ballistics_classify_texture(p->tex_name, NULL)};
  return 1;
}

static int ceil_surface(const struct swat3_scn *scn, uint32_t poly_idx,
                        const struct swat3_scn_poly *p,
                        struct swat3_floor_surface *ceil)
{
  if (p->num_verts < 3 || p->plane_idx >= scn->nplanes ||
      p->first_corner > scn->ncorners || p->num_verts > scn->ncorners - p->first_corner ||
      scn->planes[p->plane_idx].ny > -0.65f || p->alpha < 40u ||
      (p->flags & SWAT3_SCN_SURFACE_NOCLIP) != 0u || sm_nonblocking_poly(p, 0))
    return 0;
  if (sm_icontains(p->tex_name, "sky"))
    return 0;
  float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f, py_avg = 0.f;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    const uint32_t vertex = scn->indices[p->first_corner + k];
    if (vertex >= scn->nverts)
      return 0;
    const struct swat3_vec3 v = scn->verts[vertex];
    if (v.x < x0) x0 = v.x;
    if (v.x > x1) x1 = v.x;
    if (v.z < z0) z0 = v.z;
    if (v.z > z1) z1 = v.z;
    py_avg += v.y;
  }
  *ceil = (struct swat3_floor_surface){{x0 - 1.5f, x1 + 1.5f, z0 - 1.5f, z1 + 1.5f},
                                      py_avg / (float)p->num_verts,
                                      poly_idx,
                                      0u};
  return 1;
}

static int wall_surface(const struct swat3_scn *scn, const struct swat3_scn_poly *p,
                         struct swat3_wall_surface *wall)
{
  if (p->num_verts < 3 || p->plane_idx >= scn->nplanes ||
      p->first_corner > scn->ncorners || p->num_verts > scn->ncorners - p->first_corner ||
      fabsf(scn->planes[p->plane_idx].ny) > 0.45f ||
      (p->flags & SWAT3_SCN_SURFACE_NOCLIP) != 0u || sm_nonblocking_poly(p, 0))
    return 0;
  float x0 = 1e30f, y0 = 1e30f, z0 = 1e30f;
  float x1 = -1e30f, y1 = -1e30f, z1 = -1e30f;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    const uint32_t vertex = scn->indices[p->first_corner + k];
    if (vertex >= scn->nverts)
      return 0;
    const struct swat3_vec3 v = scn->verts[vertex];
    if (v.x < x0) x0 = v.x;
    if (v.x > x1) x1 = v.x;
    if (v.y < y0) y0 = v.y;
    if (v.y > y1) y1 = v.y;
    if (v.z < z0) z0 = v.z;
    if (v.z > z1) z1 = v.z;
  }
  const float pad = 10.5f;
  *wall = (struct swat3_wall_surface){{x0 - pad, x1 + pad, z0 - pad, z1 + pad},
                                      y0, y1, p->plane_idx, (uint32_t)(p - scn->polys)};
  return 1;
}

static int point_in_poly_xz(const struct swat3_scn *scn, uint32_t poly_idx, float x, float z)
{
  if (!scn || poly_idx >= scn->npolys || !scn->polys || !scn->indices || !scn->verts)
    return 1;
  const struct swat3_scn_poly *p = &scn->polys[poly_idx];
  if (p->num_verts < 3 || p->first_corner > scn->ncorners ||
      p->num_verts > scn->ncorners - p->first_corner)
    return 0;
  int inside = 0;
  float min_d2 = 1e30f;
  for (uint16_t a = 0; a < p->num_verts; a++) {
    uint16_t b = (uint16_t)((a + 1u) % p->num_verts);
    uint32_t ia = scn->indices[p->first_corner + a];
    uint32_t ib = scn->indices[p->first_corner + b];
    if (ia >= scn->nverts || ib >= scn->nverts)
      return 0;
    const struct swat3_vec3 va = scn->verts[ia];
    const struct swat3_vec3 vb = scn->verts[ib];
    if ((va.z > z) != (vb.z > z)) {
      float ix = va.x + (z - va.z) * (vb.x - va.x) / (vb.z - va.z);
      if (x < ix)
        inside = !inside;
    }
    float ex = vb.x - va.x, ez = vb.z - va.z;
    float len2 = ex * ex + ez * ez;
    float t = (len2 > 1e-6f) ? ((x - va.x) * ex + (z - va.z) * ez) / len2 : 0.f;
    if (t < 0.f) t = 0.f; else if (t > 1.f) t = 1.f;
    float dx = x - (va.x + t * ex), dz = z - (va.z + t * ez);
    float d2 = dx * dx + dz * dz;
    if (d2 < min_d2) min_d2 = d2;
  }
  return inside || min_d2 <= (1.5f * 1.5f);
}

static unsigned move_grid_axis(double value, double minimum, double scale)
{
  const double cell = (value - minimum) * scale;
  if (cell >= MOVE_GRID_SIDE)
    return MOVE_GRID_SIDE - 1;
  return cell <= 0.0 ? 0u : (unsigned)cell;
}

/* Both compact surface types start with move_bounds. The original arrays
 * retain their order so equal-height floor choices remain deterministic. */
static struct swat3_move_grid *build_move_grid(const void *surfaces, size_t stride,
                                               uint32_t count)
{
  if (!surfaces || count < MOVE_GRID_MIN_SURFACES)
    return NULL;

  const unsigned char *bytes = surfaces;
  struct move_bounds extent = *(const struct move_bounds *)bytes;
  double sx[2048], sz[2048];
  size_t ns = 0;
  const uint32_t sample_stride = count > 2048u ? count / 2048u : 1u;
  for (uint32_t i = 0; i < count; i++) {
    const struct move_bounds *b = (const struct move_bounds *)(bytes + i * stride);
    if (!isfinite(b->x0) || !isfinite(b->x1) || !isfinite(b->z0) || !isfinite(b->z1) ||
        b->x0 > b->x1 || b->z0 > b->z1)
      return NULL;
    if (b->x0 < extent.x0) extent.x0 = b->x0;
    if (b->x1 > extent.x1) extent.x1 = b->x1;
    if (b->z0 < extent.z0) extent.z0 = b->z0;
    if (b->z1 > extent.z1) extent.z1 = b->z1;
    if (ns < 2048u && i % sample_stride == 0u) {
      sx[ns] = 0.5 * ((double)b->x0 + b->x1);
      sz[ns] = 0.5 * ((double)b->z0 + b->z1);
      ns++;
    }
  }
  if (extent.x0 == extent.x1 || extent.z0 == extent.z1)
    return NULL;

  double origin_x, origin_z, span_x, span_z;
  swat3_grid_focus_range(sx, ns, extent.x0, extent.x1, &origin_x, &span_x);
  swat3_grid_focus_range(sz, ns, extent.z0, extent.z1, &origin_z, &span_z);
  const double x_scale = span_x > 0.0 ? MOVE_GRID_SIDE / span_x : 0.0;
  const double z_scale = span_z > 0.0 ? MOVE_GRID_SIDE / span_z : 0.0;
  uint32_t *offsets = calloc(MOVE_GRID_CELLS + 1, sizeof *offsets);
  if (!offsets)
    return NULL;
  uint32_t refs = 0;
  struct swat3_move_grid *grid = NULL;
  /* First count references per cell, then fill those ranges in scene order. */
  for (int pass = 0; pass < 2; pass++) {
    for (uint32_t i = 0; i < count; i++) {
      const struct move_bounds *b = (const struct move_bounds *)(bytes + i * stride);
      const unsigned x0 = move_grid_axis(b->x0, origin_x, x_scale);
      const unsigned x1 = move_grid_axis(b->x1, origin_x, x_scale);
      const unsigned z0 = move_grid_axis(b->z0, origin_z, z_scale);
      const unsigned z1 = move_grid_axis(b->z1, origin_z, z_scale);
      if (!grid) {
        const unsigned copies = (x1 - x0 + 1) * (z1 - z0 + 1);
        if (copies > MOVE_GRID_MAX_REFS - refs) {
          free(offsets);
          return NULL;
        }
        refs += copies;
      }
      for (unsigned z = z0; z <= z1; z++)
        for (unsigned x = x0; x <= x1; x++) {
          const unsigned cell = z * MOVE_GRID_SIDE + x;
          if (grid)
            grid->surfaces[offsets[cell]++] = i;
          else
            offsets[cell + 1]++;
        }
    }
    if (grid)
      break;
    for (unsigned i = 1; i <= MOVE_GRID_CELLS; i++)
      offsets[i] += offsets[i - 1];
    grid = malloc(sizeof *grid + refs * sizeof *grid->surfaces);
    if (!grid) {
      free(offsets);
      return NULL;
    }
    grid->bounds = extent;
    grid->origin_x = origin_x;
    grid->origin_z = origin_z;
    grid->x_scale = x_scale;
    grid->z_scale = z_scale;
    memcpy(grid->offsets, offsets, (MOVE_GRID_CELLS + 1) * sizeof *offsets);
  }
  free(offsets);
  return grid;
}

static const uint32_t *move_grid_surfaces(const struct swat3_move_grid *grid, float x, float z,
                                         uint32_t *count)
{
  if (!(x >= grid->bounds.x0 && x <= grid->bounds.x1 &&
        z >= grid->bounds.z0 && z <= grid->bounds.z1)) {
    *count = 0;
    return NULL;
  }
  const unsigned cell = move_grid_axis(z, grid->origin_z, grid->z_scale) * MOVE_GRID_SIDE +
                        move_grid_axis(x, grid->origin_x, grid->x_scale);
  const uint32_t first = grid->offsets[cell];
  *count = grid->offsets[cell + 1] - first;
  return grid->surfaces + first;
}

static uint64_t sim_mix_u32(uint64_t hash, uint32_t value)
{
  return (hash ^ (uint64_t)value) * UINT64_C(1099511628211);
}

static uint64_t sim_mix_f32(uint64_t hash, float value)
{
  uint32_t bits = 0u;
  if (value != 0.0f)
    memcpy(&bits, &value, sizeof bits);
  return sim_mix_u32(hash, bits);
}

static uint64_t sim_hash_scn_geom(const struct swat3_scn *scn)
{
  uint64_t hash = UINT64_C(14695981039346656037);
  if (scn && scn->planes && scn->nplanes > 0u) {
    for (uint32_t k = 0; k < scn->nplanes; k++) {
      const struct swat3_plane *plane = &scn->planes[k];
      hash = sim_mix_f32(hash, plane->nx);
      hash = sim_mix_f32(hash, plane->ny);
      hash = sim_mix_f32(hash, plane->nz);
      hash = sim_mix_f32(hash, plane->dist);
    }
  }
  if (scn && scn->verts && scn->nverts > 0u) {
    for (uint32_t k = 0; k < scn->nverts; k++) {
      const struct swat3_vec3 *v = &scn->verts[k];
      hash = sim_mix_f32(hash, v->x);
      hash = sim_mix_f32(hash, v->y);
      hash = sim_mix_f32(hash, v->z);
    }
  }
  if (scn && scn->polys && scn->npolys > 0u) {
    for (uint32_t k = 0; k < scn->npolys; k++) {
      const struct swat3_scn_poly *poly = &scn->polys[k];
      hash = sim_mix_u32(hash, poly->flags);
      hash = sim_mix_u32(hash, poly->num_verts);
      hash = sim_mix_u32(hash, poly->first_corner);
      hash = sim_mix_u32(hash, poly->plane_idx);
      hash = sim_mix_u32(hash, poly->cell_id);
      hash = sim_mix_u32(hash, poly->alpha);
    }
  }
  if (scn && scn->indices && scn->ncorners > 0u) {
    for (uint32_t k = 0; k < scn->ncorners; k++)
      hash = sim_mix_u32(hash, scn->indices[k]);
  }
  return hash ? hash : UINT64_C(1);
}

void swat3_sim_cache_movement_surfaces(struct swat3_sim *sim)
{
  clear_movement_surfaces(sim);
  const struct swat3_scn *scn = &sim->scn;
  if (!scn->npolys || !scn->polys || !scn->planes || !scn->verts || !scn->indices)
    return;
  sim->floor_surfaces = malloc((size_t)scn->npolys * sizeof *sim->floor_surfaces);
  sim->ceil_surfaces = malloc((size_t)scn->npolys * sizeof *sim->ceil_surfaces);
  sim->wall_surfaces = malloc((size_t)scn->npolys * sizeof *sim->wall_surfaces);
  for (uint32_t i = 0; i < scn->npolys; i++) {
    if (sim->floor_surfaces &&
        floor_surface(scn, i, &scn->polys[i], &sim->floor_surfaces[sim->nfloor_surfaces]))
      sim->nfloor_surfaces++;
    if (sim->ceil_surfaces &&
        ceil_surface(scn, i, &scn->polys[i], &sim->ceil_surfaces[sim->nceil_surfaces]))
      sim->nceil_surfaces++;
    if (sim->wall_surfaces &&
        wall_surface(scn, &scn->polys[i], &sim->wall_surfaces[sim->nwall_surfaces])) {
      sim->nwall_surfaces++;
    }
  }
  sim->floor_grid = build_move_grid(sim->floor_surfaces, sizeof *sim->floor_surfaces,
                                    sim->nfloor_surfaces);
  sim->ceil_grid = build_move_grid(sim->ceil_surfaces, sizeof *sim->ceil_surfaces,
                                   sim->nceil_surfaces);
  sim->wall_grid = build_move_grid(sim->wall_surfaces, sizeof *sim->wall_surfaces,
                                   sim->nwall_surfaces);
  sim->scene_geom_hash = sim_hash_scn_geom(scn);
  sim->scene_geom_polys = scn->polys;
  sim->scene_geom_planes = scn->planes;
  sim->scene_geom_verts = scn->verts;
  sim->scene_geom_indices = scn->indices;
  sim->scene_geom_npolys = scn->npolys;
  sim->scene_geom_nplanes = scn->nplanes;
  sim->scene_geom_nverts = scn->nverts;
  sim->scene_geom_ncorners = scn->ncorners;
}

static int find_floor_probe_ex(const struct swat3_sim *sim, float x, float y_ref, float z,
                               enum swat3_mat_class *out_mat, float *out_y,
                               uint32_t *out_poly)
{
  uint32_t best_poly = UINT32_MAX;
  if (out_mat)
    *out_mat = SWAT3_MAT_DEFAULT;
  const struct swat3_scn *scn = &sim->scn;
  const struct swat3_floor_surface *cached = sim->floor_surfaces;
  if (!cached && (!scn->polys || !scn->planes || !scn->verts || !scn->indices))
    return 0;
  uint32_t count = cached ? sim->nfloor_surfaces : scn->npolys;
  const uint32_t *surfaces = cached && sim->floor_grid ?
      move_grid_surfaces(sim->floor_grid, x, z, &count) : NULL;
  const float y_limit = y_ref + 15.f;
  float best_y = -1e9f;
  enum swat3_mat_class best_mat = SWAT3_MAT_DEFAULT;
  for (uint32_t i = 0; i < count; i++) {
    struct swat3_floor_surface fallback;
    if (!cached && !floor_surface(scn, i, &scn->polys[i], &fallback))
      continue;
    const struct swat3_floor_surface *floor = cached ? &cached[surfaces ? surfaces[i] : i] : &fallback;
    if (x >= floor->bounds.x0 && x <= floor->bounds.x1 &&
        z >= floor->bounds.z0 && z <= floor->bounds.z1 &&
        floor->height <= y_limit && floor->height > best_y &&
        point_in_poly_xz(scn, floor->poly_idx, x, z)) {
      int blocked_by_ceil = 0;
      if (floor->height > y_ref + 3.0f && sim->ceil_surfaces) {
        uint32_t ccnt = sim->nceil_surfaces;
        const uint32_t *csurf = sim->ceil_grid ?
            move_grid_surfaces(sim->ceil_grid, x, z, &ccnt) : NULL;
        for (uint32_t ci = 0; ci < ccnt; ci++) {
          const struct swat3_floor_surface *ceil =
              &sim->ceil_surfaces[csurf ? csurf[ci] : ci];
          if (x >= ceil->bounds.x0 && x <= ceil->bounds.x1 &&
              z >= ceil->bounds.z0 && z <= ceil->bounds.z1 &&
              ceil->height > floor->height + 4.0f &&
              ceil->height < floor->height + 60.0f &&
              point_in_poly_xz(scn, ceil->poly_idx, x, z)) {
            blocked_by_ceil = 1;
            break;
          }
        }
      }
      if (!blocked_by_ceil) {
      best_poly = floor->poly_idx;
        best_y = floor->height;
        best_mat = (enum swat3_mat_class)floor->material;
      }
    }
  }
  if (best_y > -1e8f) {
    if (out_poly) *out_poly = best_poly;
    if (out_mat)
      *out_mat = best_mat;
    if (out_y)
      *out_y = best_y;
    return 1;
  }
  return 0;
}

static int find_floor_probe_opt(const struct swat3_sim *sim, float x, float y_ref, float z,
                                enum swat3_mat_class *out_mat, float *out_y)
{
  return find_floor_probe_ex(sim, x, y_ref, z, out_mat, out_y, NULL);
}

static float find_floor_probe(const struct swat3_sim *sim, float x, float y_ref, float z,
                              enum swat3_mat_class *out_mat)
{
  float y = 0.f;
  return find_floor_probe_opt(sim, x, y_ref, z, out_mat, &y) ? y : 0.f;
}

static float find_floor_y(const struct swat3_sim *sim, float x, float y_ref, float z)
{
  return find_floor_probe(sim, x, y_ref, z, NULL);
}

int swat3_sim_find_floor_y(const struct swat3_sim *sim, float x, float y_ref, float z,
                           float *out_y)
{
  return (!sim || !out_y) ? 0 : find_floor_probe_opt(sim, x, y_ref, z, NULL, out_y);
}

static struct swat3_vec3 ground_s4m_pos(const struct swat3_sim *sim, struct swat3_vec3 p)
{
  float fy = p.y;
  if (find_floor_probe_opt(sim, p.x, p.y + 20.f, p.z, NULL, &fy) &&
      fabsf(fy - p.y) <= 96.f) {
    p.y = fy;
    return p;
  }
  static const float k_probe[24][2] = {
    { 12.f, 0.f }, { -12.f, 0.f }, { 0.f, 12.f }, { 0.f, -12.f },
    { 12.f, 12.f }, { -12.f, 12.f }, { 12.f, -12.f }, { -12.f, -12.f },
    { 24.f, 0.f }, { -24.f, 0.f }, { 0.f, 24.f }, { 0.f, -24.f },
    { 24.f, 24.f }, { -24.f, 24.f }, { 24.f, -24.f }, { -24.f, -24.f },
    { 36.f, 0.f }, { -36.f, 0.f }, { 0.f, 36.f }, { 0.f, -36.f },
    { 48.f, 0.f }, { -48.f, 0.f }, { 0.f, 48.f }, { 0.f, -48.f }
  };
  for (int i = 0; i < 24; i++) {
    if (find_floor_probe_opt(sim, p.x + k_probe[i][0], p.y + 20.f,
                             p.z + k_probe[i][1], NULL, &fy) &&
        fabsf(fy - p.y) <= 96.f) {
      p.x += k_probe[i][0];
      p.y = fy;
      p.z += k_probe[i][1];
      return p;
    }
  }
  return p;
}

static float find_spawn_floor_y(const struct swat3_sim *sim, float x, float org_y, float z,
                                  float bias)
{
  float fy = 0.f;
  if (find_floor_probe_opt(sim, x, org_y + bias, z, NULL, &fy))
    return fy;
  if (find_floor_probe_opt(sim, x, org_y + 12.f, z, NULL, &fy))
    return fy;
  if (find_floor_probe_opt(sim, x, org_y + 48.f, z, NULL, &fy))
    return fy;
  if (find_floor_probe_opt(sim, x, 1e6f, z, NULL, &fy))
    return fy;
  static const float k_off[8][2] = {
    { 12.f, 0.f }, { -12.f, 0.f }, { 0.f, 12.f }, { 0.f, -12.f },
    { 16.f, 16.f }, { -16.f, 16.f }, { 16.f, -16.f }, { -16.f, -16.f }
  };
  for (int i = 0; i < 8; i++) {
    if (find_floor_probe_opt(sim, x + k_off[i][0], org_y + 12.f, z + k_off[i][1], NULL, &fy))
      return fy;
    if (find_floor_probe_opt(sim, x + k_off[i][0], org_y + 48.f, z + k_off[i][1], NULL, &fy))
      return fy;
    if (find_floor_probe_opt(sim, x + k_off[i][0], 1e6f, z + k_off[i][1], NULL, &fy))
      return fy;
  }
  return org_y;
}

enum swat3_mat_class swat3_sim_floor_material(const struct swat3_sim *sim,
                                              struct swat3_vec3 pos)
{
  enum swat3_mat_class mat = SWAT3_MAT_DEFAULT;
  if (sim)
    (void)find_floor_probe(sim, pos.x, pos.y, pos.z, &mat);
  return mat;
}

const char *swat3_sim_door_sound_type(const struct swat3_sim *sim,
                                      struct swat3_vec3 pos)
{
  if (!sim || !sim->ndoors || !sim->scn.entities)
    return NULL;
  int best_ei = -1;
  float best_d2 = 72.f * 72.f;
  for (size_t i = 0; i < sim->ndoors; i++) {
    int32_t ei = sim->door_ent_idx[i];
    if (ei < 0 || (uint32_t)ei >= sim->scn.nentities)
      continue;
    struct swat3_vec3 mid = swat3_door_midpoint(sim, &sim->doors[i]);
    float dx = mid.x - pos.x, dy = mid.y - pos.y, dz = mid.z - pos.z;
    float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 <= best_d2) {
      best_d2 = d2;
      best_ei = ei;
    }
  }
  if (best_ei < 0)
    return NULL;
  return swat3_scn_ent_get(&sim->scn.entities[best_ei], "SoundType");
}

static void reset_kit(struct swat3_kit *kit, const struct swat3_weapon_catalog *catalog,
                      swat3_weapon_id primary, swat3_weapon_id sidearm)
{
  memset(kit, 0, sizeof *kit);
  kit->primary_wpn = swat3_weapon_get(catalog, primary) ? primary : catalog->primary;
  const struct swat3_weapon *secondary = swat3_weapon_get(catalog, sidearm);
  kit->sidearm = secondary && secondary->gun_class == SWAT3_GUN_PISTOL ? sidearm : catalog->sidearm;
  kit->active_wpn = kit->primary_wpn;
  kit->flashbangs = 4;
  kit->active_util = SWAT3_UTIL_FLASHBANG;
  kit->util_counts[SWAT3_UTIL_FLASHBANG] = 4;
  kit->util_counts[SWAT3_UTIL_CSGAS] = 2;
  kit->util_counts[SWAT3_UTIL_CHEMLITE] = 6;
  kit->util_counts[SWAT3_UTIL_SEMTEX] = 2;
  kit->util_counts[SWAT3_UTIL_TOOLKIT] = 1;
  kit->util_counts[SWAT3_UTIL_HANDCUFFS] = 4;
  kit->util_counts[SWAT3_UTIL_OPTIWAND] = 1;
  kit->channel_target = -1;
  for (size_t w = 0; w < catalog->count; w++) {
    for (int a = 0; a < 2; a++) {
      kit->mag_ammo[a][w] = catalog->defs[w].ammo[a].capacity;
      kit->reserve_ammo[a][w] = catalog->defs[w].ammo[a].reserve;
    }
  }
}

static void format_skin_lod0_gsm(char *dst, size_t cap,
                                 const struct swat3_roster_catalog *cat,
                                 int skin_idx)
{
  if (!dst || cap == 0)
    return;
  dst[0] = '\0';
  if (!cat || skin_idx < 0 || (uint32_t)skin_idx >= cat->nskins)
    return;
  const char *lod = cat->skins[skin_idx].lod0;
  if (!lod || !*lod || strcmp(lod, "0") == 0)
    return;
  size_t len = strlen(lod);
  int has_ext = (len >= 4 && sm_ieq(lod + len - 4, ".gsm"));
  snprintf(dst, cap, "%s%s", lod, has_ext ? "" : ".gsm");
}

static int is_skin_gsm_active(const struct swat3_sim *sim, const char *gsm_name)
{
  char tmp[64];
  format_skin_lod0_gsm(tmp, sizeof tmp, &sim->roster, (int)sim->player.skin_idx);
  if (tmp[0] && sm_ieq(tmp, gsm_name))
    return 1;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (!sim->npcs[i].active)
      continue;
    format_skin_lod0_gsm(tmp, sizeof tmp, &sim->roster, (int)sim->npcs[i].skin_idx);
    if (tmp[0] && sm_ieq(tmp, gsm_name))
      return 1;
  }
  return 0;
}

static void ensure_skin_gsm_cached(struct swat3_sim *sim, const char *gsm_name)
{
  if (!sim || !sim->vfs || sim->has_shared_characters || !gsm_name || !*gsm_name)
    return;
  for (uint32_t i = 0; i < sim->nskin_gsms; i++) {
    if (sm_ieq(sim->skin_gsms[i].name, gsm_name))
      return;
  }
  struct swat3_gsm loaded;
  memset(&loaded, 0, sizeof loaded);
  int ok = 0;
  try_load_gsm_asset(sim->vfs, gsm_name, &loaded, &ok);
  if (!ok)
    return;
  if (sim->nskin_gsms >= SWAT3_MAX_SKIN_GSMS) {
    for (uint32_t step = 0; step < sim->nskin_gsms; step++) {
      uint32_t idx = (sim->skin_gsm_cursor + step) % sim->nskin_gsms;
      if (!is_skin_gsm_active(sim, sim->skin_gsms[idx].name)) {
        swat3_fmt_free_gsm(&sim->skin_gsms[idx].gsm);
        snprintf(sim->skin_gsms[idx].name, sizeof sim->skin_gsms[idx].name, "%s", gsm_name);
        sim->skin_gsms[idx].gsm = loaded;
        sim->skin_gsm_cursor = (idx + 1u) % sim->nskin_gsms;
        return;
      }
    }
    swat3_fmt_free_gsm(&loaded);
    return;
  }
  if (sim->nskin_gsms == sim->cap_skin_gsms) {
    uint32_t next_cap = sim->cap_skin_gsms ? sim->cap_skin_gsms * 2u : 8u;
    if (next_cap > SWAT3_MAX_SKIN_GSMS)
      next_cap = SWAT3_MAX_SKIN_GSMS;
    if (next_cap <= sim->cap_skin_gsms) {
      swat3_fmt_free_gsm(&loaded);
      return;
    }
    struct swat3_skin_gsm_entry *p =
        realloc(sim->skin_gsms, next_cap * sizeof *p);
    if (!p) {
      swat3_fmt_free_gsm(&loaded);
      return;
    }
    sim->skin_gsms = p;
    sim->cap_skin_gsms = next_cap;
  }
  struct swat3_skin_gsm_entry *e = &sim->skin_gsms[sim->nskin_gsms++];
  snprintf(e->name, sizeof e->name, "%s", gsm_name);
  e->gsm = loaded;
}

static void cache_skin_for_idx(struct swat3_sim *sim, int skin_idx)
{
  char gsm_name[64];
  format_skin_lod0_gsm(gsm_name, sizeof gsm_name, &sim->roster, skin_idx);
  if (gsm_name[0])
    ensure_skin_gsm_cached(sim, gsm_name);
}

static void refresh_lead_gear(struct swat3_sim *sim)
{
  int16_t lsk = pack_skin_idx(resolve_officer_skin(&sim->roster,
                                                   sim->player.officer_id,
                                                   "swt_elem"));
  sim->player.skin_idx = lsk;
  cache_skin_for_idx(sim, (int)lsk);
  sim->player.inj.armor_id = resolve_officer_armor(sim, sim->player.officer_id);
}

static int find_mission_by_name(const struct swat3_sim *sim,
                                const char *map_name, size_t *out_idx)
{
  if (!sim || !map_name || !*map_name || !out_idx)
    return 0;
  for (size_t i = 0; i < sim->nmissions; i++) {
    if (sm_ieq(sim->missions[i].map_name, map_name) ||
        sm_ieq(sim->missions[i].scn_file, map_name)) {
      *out_idx = i;
      return 1;
    }
  }
  return 0;
}

static int resolve_mission_idx(const struct swat3_sim *sim,
                               const char *map_or_idx, size_t *out_idx)
{
  if (!sim || sim->nmissions == 0 || !out_idx)
    return 0;
  if (!map_or_idx || !*map_or_idx) {
    *out_idx = 0;
    return 1;
  }
  if (find_mission_by_name(sim, map_or_idx, out_idx))
    return 1;
  if (map_or_idx[0] >= '0' && map_or_idx[0] <= '9') {
    char *end = NULL;
    unsigned long idx = strtoul(map_or_idx, &end, 10);
    if (end && *end == '\0' && idx < sim->nmissions) {
      *out_idx = (size_t)idx;
      return 1;
    }
  }
  return 0;
}

static void ensure_valid_squad_and_camo(struct swat3_sim *sim)
{
  if (sim->squad_id < 1 || sim->squad_id > 6)
    sim->squad_id = 1;
  int valid_slots = 1;
  for (int s = 0; s < 5 && valid_slots; s++) {
    if (sim->squad_slots[s] < 1 || sim->squad_slots[s] >= SWAT3_ROSTER_COUNT)
      valid_slots = 0;
    for (int k = 0; k < s && valid_slots; k++) {
      if (sim->squad_slots[s] == sim->squad_slots[k])
        valid_slots = 0;
    }
  }
  if (!valid_slots)
    swat3_roster_select_squad(&sim->roster, sim->squad_id, sim->squad_slots);
  sim->active_camo = sanitize_swat_camo(&sim->roster, sim->active_camo);
}

static void apply_officer_npc_roster(struct swat3_sim *sim, struct swat3_npc *o,
                                     const char *slot_tag,
                                     const char *skin_fallback, uint8_t oid)
{
  const struct swat3_officer_def *od =
      (sim->roster.officers && oid < SWAT3_ROSTER_COUNT)
      ? &sim->roster.officers[oid] : NULL;
  if (od && od->last[0])
    snprintf(o->name, sizeof o->name, "%s %.20s", slot_tag, od->last);
  else
    snprintf(o->name, sizeof o->name, "%s Officer", slot_tag);
  o->officer_id = oid;
  o->skin_idx = pack_skin_idx(resolve_officer_skin(&sim->roster, oid, skin_fallback));
  if (o->active)
    cache_skin_for_idx(sim, (int)o->skin_idx);
  o->inj.armor_id = resolve_officer_armor(sim, oid);
}

void swat3_sim_sync_roster_selection(struct swat3_sim *sim)
{
  if (!sim)
    return;
  ensure_valid_squad_and_camo(sim);
  sim->player.officer_id = sim->squad_slots[0];
  refresh_lead_gear(sim);
  if (sim->loaded == 0)
    return;
  static const char *const slot_tags[4] = { "Red 1", "Red 2", "Blue 1", "Blue 2" };
  static const char *const slot_skins[4] = { "swt_red", "swt_red", "swt_blue", "swt_blue" };
  int ord = 0;
  for (size_t i = 0; i < sim->nnpcs && ord < 4; i++) {
    struct swat3_npc *o = &sim->npcs[i];
    if (o->role != SWAT3_ROLE_OFFICER)
      continue;
    int sl = (sim->loaded == 2 && ord == 1) ? 3 : (ord + 1);
    ord++;
    apply_officer_npc_roster(sim, o, slot_tags[sl - 1], slot_skins[sl - 1],
                             sim->squad_slots[sl]);
  }
}

static swat3_weapon_id resolve_npc_weapon_ref(const struct swat3_sim *sim,
                                              const char *raw)
{
  static const char *const k_fgd_keys[17] = {
    NULL, "m4", "mp5", "1911", "benelli", "Glock_hip", "Glock_shld",
    "Glock_ankle", "AK47", "UZI", "AR15", "CZ75", "Scorpion", "AUG",
    "1187", "Makarov", "WIN70"
  };
  if (!sim || !raw || !*raw || sm_ieq(raw, "none"))
    return SWAT3_NO_WEAPON;
  char *end = NULL;
  long idx = strtol(raw, &end, 10);
  if (end && end != raw && *end == '\0') {
    if (idx <= 0)
      return SWAT3_NO_WEAPON;
    if (idx < (long)(sizeof k_fgd_keys / sizeof k_fgd_keys[0]) && k_fgd_keys[idx]) {
      swat3_weapon_id wid = swat3_weapon_find(&sim->weapons, k_fgd_keys[idx]);
      if (wid != SWAT3_NO_WEAPON)
        return wid;
    }
    return sim->vfs ? SWAT3_NO_WEAPON : sim->weapons.suspect;
  }
  swat3_weapon_id wid = swat3_weapon_find(&sim->weapons, raw);
  if (wid == SWAT3_NO_WEAPON && !sim->vfs)
    wid = sim->weapons.suspect;
  return wid;
}

static uint16_t calc_npc_ammo_count(const struct swat3_weapon_catalog *wcat,
                                    swat3_weapon_id wid, int pct)
{
  const struct swat3_weapon *gun = swat3_weapon_get(wcat, wid);
  if (!gun || pct <= 0)
    return 0u;
  if (pct > 100) pct = 100;
  uint32_t total = (uint32_t)gun->ammo[0].capacity + (uint32_t)gun->ammo[0].reserve;
  if (total == 0u)
    total = 30u;
  uint32_t scaled = (total * (uint32_t)pct + 50u) / 100u;
  if (scaled == 0u) scaled = 1u;
  if (scaled > UINT16_MAX) scaled = UINT16_MAX;
  return (uint16_t)scaled;
}

swat3_weapon_id swat3_npc_active_weapon(const struct swat3_sim *sim,
                                        const struct swat3_npc *n)
{
  if (!sim || !n)
    return SWAT3_NO_WEAPON;
  if (n->role == SWAT3_ROLE_OFFICER) {
    return swat3_weapon_get(&sim->weapons, n->kit.active_wpn)
           ? n->kit.active_wpn : sim->weapons.primary;
  }
  if (!n->armed)
    return SWAT3_NO_WEAPON;
  if (swat3_weapon_get(&sim->weapons, n->primary_wpn) && n->primary_ammo > 0u)
    return n->primary_wpn;
  if (swat3_weapon_get(&sim->weapons, n->secondary_wpn) && n->secondary_ammo > 0u)
    return n->secondary_wpn;
  if (n->primary_wpn == SWAT3_NO_WEAPON && n->secondary_wpn == SWAT3_NO_WEAPON)
    return sim->weapons.suspect;
  return SWAT3_NO_WEAPON;
}

static int push_dropped_weapon(struct swat3_sim *sim, struct swat3_vec3 pos,
                               float yaw_rad, float sign, swat3_weapon_id wid)
{
  if (!sim || sim->ndrops >= SWAT3_MAX_DROPS ||
      !swat3_weapon_get(&sim->weapons, wid))
    return -1;
  struct swat3_dropped_evidence *dr = &sim->drops[sim->ndrops++];
  memset(dr, 0, sizeof *dr);
  dr->active = 1u;
  dr->pos = pos;
  dr->pos.x += sign * 14.0f * cosf(yaw_rad);
  dr->pos.z += sign * 14.0f * sinf(yaw_rad);
  dr->wpn = (int16_t)wid;
  sim->score.evidence_total++;
  return 0;
}

void swat3_sim_drop_npc_weapons(struct swat3_sim *sim, struct swat3_npc *n)
{
  if (!sim || !n)
    return;
  int was_armed = n->armed;
  if (n->role == SWAT3_ROLE_OFFICER || swat3_role_is_noncombatant(n->role)) {
    n->armed = 0;
    n->primary_wpn = SWAT3_NO_WEAPON;
    n->secondary_wpn = SWAT3_NO_WEAPON;
    n->primary_ammo = 0u;
    n->secondary_ammo = 0u;
    return;
  }
  swat3_weapon_id drop_wpn = SWAT3_NO_WEAPON;
  int had_slot = 0, dropped = 0, kept = 0;
  if (swat3_weapon_get(&sim->weapons, n->primary_wpn)) {
    had_slot = 1;
    drop_wpn = n->primary_wpn;
    if (push_dropped_weapon(sim, n->pos, n->yaw_rad, 1.0f, n->primary_wpn) == 0) {
      n->primary_wpn = SWAT3_NO_WEAPON;
      n->primary_ammo = 0u;
      dropped = 1;
    } else {
      kept = 1;
    }
  }
  if (swat3_weapon_get(&sim->weapons, n->secondary_wpn)) {
    had_slot = 1;
    if (drop_wpn == SWAT3_NO_WEAPON)
      drop_wpn = n->secondary_wpn;
    if (push_dropped_weapon(sim, n->pos, n->yaw_rad, dropped ? -1.0f : 1.0f,
                            n->secondary_wpn) == 0) {
      n->secondary_wpn = SWAT3_NO_WEAPON;
      n->secondary_ammo = 0u;
      dropped = 1;
    } else {
      kept = 1;
    }
  }
  if (!had_slot && was_armed &&
      swat3_weapon_get(&sim->weapons, sim->weapons.suspect)) {
    drop_wpn = sim->weapons.suspect;
    if (push_dropped_weapon(sim, n->pos, n->yaw_rad, 1.0f, sim->weapons.suspect) == 0)
      dropped = 1;
    else
      kept = 1;
  }
  n->armed = kept ? was_armed : 0;
  if (dropped) {
    const struct swat3_weapon *dg = swat3_weapon_get(&sim->weapons, drop_wpn);
    swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, n->pos, -1,
                         (dg && dg->gun_class == SWAT3_GUN_PISTOL)
                             ? "DropPistol*" : "DropRifle*");
  }
}

static int swt_pos_to_slot(int pos_id)
{
  switch (pos_id) {
  case 0:  return 0;
  case 8:  return 1;
  case 9:  return 2;
  case 10: return 3;
  case 11: return 4;
  default: return -1;
  }
}

static void spawn_swat_officers_from_slots(struct swat3_sim *sim,
                                           const struct swat3_vec3 slot_pos[5],
                                           const float slot_yaw[5],
                                           const int have_slot[5])
{
  static const char *const slot_tags[4] = { "Red 1", "Red 2", "Blue 1", "Blue 2" };
  static const char *const slot_skins[4] = { "swt_red", "swt_red", "swt_blue", "swt_blue" };
  if (have_slot[0]) {
    sim->player.pos = slot_pos[0];
    sim->player.yaw_rad = slot_yaw[0];
  } else {
    sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
    sim->player.yaw_rad = 1.57079633f;
  }
  float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
  float rx = fz, rz = -fx;
  for (int i = 0; i < 4 && sim->nnpcs < SWAT3_MAX_NPCS; i++) {
    struct swat3_npc *o = &sim->npcs[sim->nnpcs++];
    memset(o, 0, sizeof *o);
    o->active = 1;
    o->role = SWAT3_ROLE_OFFICER;
    o->state = SWAT3_NPC_IDLE;
    o->friendly = 1u;
    o->primary_wpn = SWAT3_NO_WEAPON;
    o->secondary_wpn = SWAT3_NO_WEAPON;
    apply_officer_npc_roster(sim, o, slot_tags[i], slot_skins[i],
                             sim->squad_slots[i + 1]);
    if (have_slot[i + 1]) {
      o->pos = slot_pos[i + 1];
      o->yaw_rad = slot_yaw[i + 1];
    } else {
      float back = 44.0f + (float)(i / 2) * 30.0f;
      float side = (i & 1) ? 24.0f : -24.0f;
      o->pos.x = sim->player.pos.x - fx * back + rx * side;
      o->pos.z = sim->player.pos.z - fz * back + rz * side;
      o->pos.y = find_floor_y(sim, o->pos.x, sim->player.pos.y, o->pos.z);
      o->yaw_rad = sim->player.yaw_rad;
    }
    o->health = 100;
    o->kit = sim->player.kit;
  }
}

static void place_swat_entry_standard(struct swat3_sim *sim, uint8_t want_port)
{
  struct swat3_vec3 slot_pos[5] = {0};
  float slot_yaw[5] = {0};
  int have_slot[5] = {0};
  int have_terr_exact[5] = {0};
  int have_terr_port0[5] = {0};
  struct swat3_vec3 extra_pos[16] = {0};
  float extra_yaw[16] = {0};
  size_t n_extra = 0;

  for (uint32_t e = 0; e < sim->scn.nentities; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "swt_start"))
      continue;
    struct swat3_vec3 org = {0};
    if (parse_v3(swat3_scn_ent_get(ent, "origin"), &org) != 0)
      continue;
    const char *ep_s = swat3_scn_ent_get(ent, "EntryPort");
    int ep = ep_s ? atoi(ep_s) : 0;
    const char *pos_s = swat3_scn_ent_get(ent, "Position");
    int pos_id = pos_s ? atoi(pos_s) : 0;
    const char *ang_s = swat3_scn_ent_get(ent, "angle");
    float yaw = (ang_s ? (float)atof(ang_s) : 90.0f) * (3.14159265f / 180.0f);
    float fy = find_spawn_floor_y(sim, org.x, org.y, org.z, -32.0f);
    struct swat3_vec3 p = { org.x, fy, org.z };

    if (pos_id >= 12 && pos_id <= 16) {
      int tidx = pos_id - 12;
      if (ep == (int)want_port && !have_terr_exact[tidx]) {
        sim->terr_starts[tidx] = p;
        have_terr_exact[tidx] = 1;
        if ((uint8_t)(tidx + 1) > sim->nterr_starts)
          sim->nterr_starts = (uint8_t)(tidx + 1);
      } else if (ep == 0 && !have_terr_exact[tidx] && !have_terr_port0[tidx]) {
        sim->terr_starts[tidx] = p;
        have_terr_port0[tidx] = 1;
        if ((uint8_t)(tidx + 1) > sim->nterr_starts)
          sim->nterr_starts = (uint8_t)(tidx + 1);
      }
      continue;
    }

    int slot = swt_pos_to_slot(pos_id);
    if (slot >= 0 && slot < 5 && ep == (int)want_port && !have_slot[slot]) {
      slot_pos[slot] = p;
      slot_yaw[slot] = yaw;
      have_slot[slot] = 1;
    } else if (ep == (int)want_port && n_extra < 16) {
      extra_pos[n_extra] = p;
      extra_yaw[n_extra] = yaw;
      n_extra++;
    }
  }

  for (size_t xi = 0, s = 0; xi < n_extra; xi++) {
    while (s < 5 && have_slot[s]) s++;
    if (s >= 5) break;
    slot_pos[s] = extra_pos[xi];
    slot_yaw[s] = extra_yaw[xi];
    have_slot[s] = 1;
  }

  /* Port 0 fallback for any slot not present on requested EntryPort */
  for (uint32_t e = 0; e < sim->scn.nentities; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "swt_start"))
      continue;
    const char *ep_s = swat3_scn_ent_get(ent, "EntryPort");
    int ep = ep_s ? atoi(ep_s) : 0;
    if (ep != 0)
      continue;
    struct swat3_vec3 org = {0};
    if (parse_v3(swat3_scn_ent_get(ent, "origin"), &org) != 0)
      continue;
    const char *pos_s = swat3_scn_ent_get(ent, "Position");
    int pos_id = pos_s ? atoi(pos_s) : 0;
    int slot = swt_pos_to_slot(pos_id);
    const char *ang_s = swat3_scn_ent_get(ent, "angle");
    float yaw = (ang_s ? (float)atof(ang_s) : 90.0f) * (3.14159265f / 180.0f);
    if (slot >= 0 && slot < 5 && !have_slot[slot]) {
      slot_pos[slot] = (struct swat3_vec3){
        org.x, find_spawn_floor_y(sim, org.x, org.y, org.z, -32.0f), org.z
      };
      slot_yaw[slot] = yaw;
      have_slot[slot] = 1;
    }
  }

  /* Fallback for minimal synthetic fixtures lacking explicit Position/Port 0 */
  for (int pass = 0; pass < 2 && !have_slot[0]; pass++) {
    for (uint32_t e = 0; e < sim->scn.nentities; e++) {
      const struct swat3_scn_entity *ent = &sim->scn.entities[e];
      if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "swt_start"))
        continue;
      const char *ep_s = swat3_scn_ent_get(ent, "EntryPort");
      int ep = ep_s ? atoi(ep_s) : 0;
      if (pass == 0 && ep != (int)want_port)
        continue;
      struct swat3_vec3 org = {0};
      if (parse_v3(swat3_scn_ent_get(ent, "origin"), &org) != 0)
        continue;
      const char *ang_s = swat3_scn_ent_get(ent, "angle");
      slot_pos[0] = (struct swat3_vec3){
        org.x, find_spawn_floor_y(sim, org.x, org.y, org.z, -32.0f), org.z
      };
      slot_yaw[0] = (ang_s ? (float)atof(ang_s) : 90.0f) * (3.14159265f / 180.0f);
      have_slot[0] = 1;
      break;
    }
  }

  spawn_swat_officers_from_slots(sim, slot_pos, slot_yaw, have_slot);
}

static int find_sa_cell_by_name(const struct swat3_sa_world *sa, const char *name)
{
  if (!sa || !name || !*name)
    return -1;
  for (int i = 0; i < sa->ncells; i++) {
    if (sm_ieq(sa->cells[i].name, name))
      return i;
  }
  return -1;
}

static int slot_in_list(int slot, const int *list, int n)
{
  for (int i = 0; i < n; i++) {
    if (list[i] == slot)
      return 1;
  }
  return 0;
}

static void place_swat_entry_cells(struct swat3_sim *sim,
                                   const int *cell_slots, int ncell_slots)
{
  struct swat3_vec3 slot_pos[5] = {0};
  float slot_yaw[5] = {0};
  int have_slot[5] = {0};

  if (ncell_slots > 0) {
    for (uint32_t e = 0; e < sim->scn.nentities; e++) {
      const struct swat3_scn_entity *ent = &sim->scn.entities[e];
      if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "swt_start"))
        continue;
      struct swat3_vec3 org = {0};
      if (parse_v3(swat3_scn_ent_get(ent, "origin"), &org) != 0)
        continue;
      int cs = swat3_sa_floor_cell_at(&sim->sa, &sim->scn, org.x, org.y, org.z);
      if (!slot_in_list(cs, cell_slots, ncell_slots))
        continue;
      const char *pos_s = swat3_scn_ent_get(ent, "Position");
      int pos_id = pos_s ? atoi(pos_s) : 0;
      int slot = swt_pos_to_slot(pos_id);
      const char *ang_s = swat3_scn_ent_get(ent, "angle");
      float yaw = (ang_s ? (float)atof(ang_s) : 90.0f) * (3.14159265f / 180.0f);
      struct swat3_vec3 p = {
        org.x, find_spawn_floor_y(sim, org.x, org.y, org.z, -32.0f), org.z
      };
      if (slot >= 0 && slot < 5 && !have_slot[slot]) {
        slot_pos[slot] = p;
        slot_yaw[slot] = yaw;
        have_slot[slot] = 1;
      } else {
        for (int s = 0; s < 5; s++) {
          if (!have_slot[s]) {
            slot_pos[s] = p;
            slot_yaw[s] = yaw;
            have_slot[s] = 1;
            break;
          }
        }
      }
    }
  }

  /* When a scenario SWAT_Start cell has no swt_start (e.g. pool / storage),
   * derive valid floor spawns from waypointnode / char_start / cell center. */
  if (!have_slot[0] && ncell_slots > 0) {
    int next_s = 0;
    for (int pass = 0; pass < 2 && next_s < 5; pass++) {
      const char *want_cls = (pass == 0) ? "waypointnode" : "char_start";
      for (uint32_t e = 0; e < sim->scn.nentities && next_s < 5; e++) {
        const struct swat3_scn_entity *ent = &sim->scn.entities[e];
        if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), want_cls))
          continue;
        struct swat3_vec3 org = {0};
        if (parse_v3(swat3_scn_ent_get(ent, "origin"), &org) != 0)
          continue;
        int cs = swat3_sa_floor_cell_at(&sim->sa, &sim->scn, org.x, org.y, org.z);
        if (!slot_in_list(cs, cell_slots, ncell_slots))
          continue;
        const char *ang_s = swat3_scn_ent_get(ent, "angle");
        float yaw = (ang_s ? (float)atof(ang_s) : 90.0f) * (3.14159265f / 180.0f);
        slot_pos[next_s] = (struct swat3_vec3){
          org.x, find_spawn_floor_y(sim, org.x, org.y, org.z, -32.0f), org.z
        };
        slot_yaw[next_s] = yaw;
        have_slot[next_s] = 1;
        next_s++;
      }
    }
    if (!have_slot[0]) {
      int c0 = cell_slots[0];
      if (c0 >= 0 && c0 < sim->sa.ncells) {
        struct swat3_vec3 cc = sim->sa.cells[c0].center;
        slot_pos[0] = (struct swat3_vec3){
          cc.x, find_floor_y(sim, cc.x, cc.y + 16.0f, cc.z), cc.z
        };
        slot_yaw[0] = 0.0f;
        have_slot[0] = 1;
      }
    }
  }

  if (!have_slot[0]) {
    place_swat_entry_standard(sim, 0);
    return;
  }
  spawn_swat_officers_from_slots(sim, slot_pos, slot_yaw, have_slot);
}

static void strip_field_brackets(const char *src, char *dst, size_t cap)
{
  if (!dst || cap == 0)
    return;
  dst[0] = '\0';
  if (!src || !*src)
    return;
  size_t len = strlen(src);
  size_t start = (src[0] == '[') ? 1u : 0u;
  size_t end = (len > start && src[len - 1] == ']') ? (len - 1u) : len;
  size_t copy = end - start;
  if (copy >= cap) copy = cap - 1u;
  memcpy(dst, src + start, copy);
  dst[copy] = '\0';
}

static void finalize_npc_spawn(struct swat3_sim *sim, struct swat3_npc *n,
                               const char *char_id, const char *skin_override,
                               const char *explicit_display,
                               enum swat3_npc_role role,
                               int health, int friendly, int gas_immune,
                               int start_mode, int resolved_mode,
                               unsigned spawn_flags, const char *hiding,
                               const char *w1_raw, int pct1,
                               const char *w2_raw, int pct2)
{
  int eff_mode = (resolved_mode >= 0 && resolved_mode <= 5) ? resolved_mode : 0;
  n->active = 1;
  n->role = role;
  n->state = (eff_mode == 2) ? SWAT3_NPC_PATROL : SWAT3_NPC_IDLE;
  n->starting_mode = (start_mode >= 0 && start_mode <= 6) ? (uint8_t)start_mode : 0u;
  n->spawn_flags = (uint8_t)(spawn_flags & 0xffu);
  n->ai_target_p1 = 0u;
  n->ai_timer = 0u;
  n->ai_flags = 0u;
  if (hiding && *hiding) {
    n->ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
    n->crouched = 1u;
    if (sm_icontains(hiding, "closet"))
      n->ai_flags |= SWAT3_AI_FLAG_HIDE_CLOSET;
  } else if (eff_mode == 1 || eff_mode == 5) {
    n->ai_mode = (uint8_t)SWAT3_AI_MODE_BARRICADED;
  } else if (eff_mode == 4) {
    n->ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
  } else {
    n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
  }
  snprintf(n->char_id, sizeof n->char_id, "%s", char_id ? char_id : "");

  const char *fb_name = (role == SWAT3_ROLE_HOSTAGE) ? "Hostage"
                      : (role == SWAT3_ROLE_CIVILIAN) ? "Civilian" : "Suspect";
  if (explicit_display && *explicit_display)
    snprintf(n->name, sizeof n->name, "%s", explicit_display);
  else if (char_id && *char_id)
    snprintf(n->name, sizeof n->name, "%s", char_id);
  else
    snprintf(n->name, sizeof n->name, "%s", fb_name);

  if (health < 1) health = 100;
  else if (health > 2000) health = 2000;
  n->health = health;
  n->inj.armor_id = (uint8_t)sim->ballistics.armor_default;
  n->skin_idx = -1;

  int ci = (char_id && *char_id) ? swat3_roster_find_char(&sim->roster, char_id) : -1;
  const struct swat3_char_def *cd = (ci >= 0) ? &sim->roster.chars[ci] : NULL;
  if (cd) {
    if ((!explicit_display || !*explicit_display) && cd->display_name[0])
      snprintf(n->name, sizeof n->name, "%.31s", cd->display_name);
    if (cd->armor[0]) {
      int ca = swat3_ballistics_find_armor(&sim->ballistics, cd->armor);
      if (ca >= 0)
        n->inj.armor_id = (uint8_t)ca;
    }
  }

  const char *model_key = (skin_override && *skin_override) ? skin_override
                        : (cd && cd->model[0] ? cd->model : NULL);
  if (model_key && *model_key) {
    int si = swat3_roster_find_skin(&sim->roster, model_key);
    n->skin_idx = pack_skin_idx(si);
    cache_skin_for_idx(sim, (int)n->skin_idx);
    if (si >= 0 && (uint32_t)si < sim->roster.nskins &&
        sim->roster.skins[si].gas_resistant != 0)
      gas_immune = 1;
  }
  n->gas_immune = gas_immune ? 1u : 0u;

  const int diff_on = swat3_sim_difficulty_active(sim);
  const int diff = swat3_sim_get_difficulty(sim);
  if (swat3_role_is_noncombatant(role)) {
    n->friendly = 1u;
    n->morale = (diff_on && diff >= 2) ? 0.28f : (diff_on && diff == 0) ? 0.10f : 0.15f;
    n->primary_wpn = SWAT3_NO_WEAPON;
    n->secondary_wpn = SWAT3_NO_WEAPON;
    n->primary_ammo = 0;
    n->secondary_ammo = 0;
    n->armed = 0;
  } else {
    if ((!w1_raw || !*w1_raw) && (!w2_raw || !*w2_raw)) {
      n->primary_wpn = sim->weapons.suspect;
      n->secondary_wpn = SWAT3_NO_WEAPON;
      n->primary_ammo = calc_npc_ammo_count(&sim->weapons, n->primary_wpn, pct1);
      n->secondary_ammo = 0u;
    } else {
      n->primary_wpn = resolve_npc_weapon_ref(sim, w1_raw);
      n->secondary_wpn = resolve_npc_weapon_ref(sim, w2_raw);
      n->primary_ammo = calc_npc_ammo_count(&sim->weapons, n->primary_wpn, pct1);
      n->secondary_ammo = calc_npc_ammo_count(&sim->weapons, n->secondary_wpn, pct2);
    }
    n->armed = ((n->primary_wpn != SWAT3_NO_WEAPON && n->primary_ammo > 0u) ||
                (n->secondary_wpn != SWAT3_NO_WEAPON && n->secondary_ammo > 0u)) ? 1 : 0;
    if (cd && cd->hostile > 1) {
      n->friendly = 0u;
      n->morale = 0.95f;
    } else {
      n->friendly = friendly ? 1u : 0u;
      n->morale = 0.62f;
      if (cd && (cd->aggression > 0 || cd->stress > 0 || diff_on)) {
        int agg_mod = !diff_on ? 0 : (diff == 0) ? sim->ballistics.cfg.easy_suspect_agg_mod
                    : (diff >= 2) ? sim->ballistics.cfg.hard_suspect_agg_mod : 0;
        int str_mod = !diff_on ? 0 : (diff == 0) ? sim->ballistics.cfg.easy_suspect_stress_mod
                    : (diff >= 2) ? sim->ballistics.cfg.hard_suspect_stress_mod : 0;
        int ag_i = (int)cd->aggression + agg_mod;
        int st_i = (int)cd->stress + str_mod;
        if (ag_i < 0) ag_i = 0; else if (ag_i > 10) ag_i = 10;
        if (st_i < 0) st_i = 0; else if (st_i > 10) st_i = 10;
        float m = 0.40f + 0.04f * (float)ag_i - 0.015f * (float)st_i;
        if (eff_mode == 3) m += 0.08f;
        if (m < 0.25f) m = 0.25f;
        else if (m > 0.95f) m = 0.95f;
        n->morale = m;
      } else if (eff_mode == 3) {
        n->morale = 0.70f;
      }
    }
  }

  if (n->role == SWAT3_ROLE_SUSPECT && !n->friendly)
    sim->score.suspects_total++;
  else if (n->role == SWAT3_ROLE_HOSTAGE)
    sim->score.hostages_total++;
  else if (n->role == SWAT3_ROLE_CIVILIAN)
    sim->score.civilians_total++;
}

static void spawn_standard_chars(struct swat3_sim *sim, uint32_t *rng)
{
  uint32_t total_cs = 0;
  for (uint32_t e = 0; e < sim->scn.nentities; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    struct swat3_vec3 dummy;
    if (sm_ieq(swat3_scn_ent_get(ent, "classname"), "char_start") &&
        parse_v3(swat3_scn_ent_get(ent, "origin"), &dummy) == 0)
      total_cs++;
  }
  if (total_cs == 0)
    return;

  uint32_t *cs_ent = malloc(total_cs * sizeof *cs_ent);
  uint32_t *cs_grp = malloc(total_cs * sizeof *cs_grp);
  uint32_t *grp_cnt = calloc(total_cs, sizeof *grp_cnt);
  char (*grp_key)[64] = calloc(total_cs, sizeof *grp_key);
  if (!cs_ent || !cs_grp || !grp_cnt || !grp_key) {
    free(cs_ent); free(cs_grp); free(grp_cnt); free(grp_key);
    return;
  }

  uint32_t n_cs = 0, n_grp = 0;
  for (uint32_t e = 0; e < sim->scn.nentities && n_cs < total_cs; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    struct swat3_vec3 dummy;
    if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "char_start") ||
        parse_v3(swat3_scn_ent_get(ent, "origin"), &dummy) != 0)
      continue;
    const char *tn = swat3_scn_ent_get(ent, "TargetName");
    const char *ck = swat3_scn_ent_get(ent, "Character");
    const char *key = (tn && *tn) ? tn : ((ck && *ck) ? ck : NULL);
    uint32_t gid = n_grp;
    if (key) {
      for (uint32_t g = 0; g < n_grp; g++) {
        if (grp_key[g][0] && sm_ieq(grp_key[g], key)) {
          gid = g;
          break;
        }
      }
    }
    if (gid == n_grp) {
      snprintf(grp_key[n_grp], sizeof grp_key[0], "%s", key ? key : "");
      n_grp++;
    }
    cs_ent[n_cs] = e;
    cs_grp[n_cs] = gid;
    grp_cnt[gid]++;
    n_cs++;
  }

  for (uint32_t g = 0; g < n_grp && sim->nnpcs < SWAT3_MAX_NPCS; g++) {
    uint32_t pick = next_spawn_rng(rng) % grp_cnt[g];
    uint32_t seen = 0, chosen_e = cs_ent[0];
    for (uint32_t i = 0; i < n_cs; i++) {
      if (cs_grp[i] == g) {
        if (seen == pick) {
          chosen_e = cs_ent[i];
          break;
        }
        seen++;
      }
    }
    const struct swat3_scn_entity *ent = &sim->scn.entities[chosen_e];
    struct swat3_vec3 org = {0};
    if (parse_v3(swat3_scn_ent_get(ent, "origin"), &org) != 0)
      continue;

    const char *tp = swat3_scn_ent_get(ent, "Type");
    int tval = (tp && *tp) ? atoi(tp) : 3;
    enum swat3_npc_role role = (tval == 2) ? SWAT3_ROLE_CIVILIAN
                             : (tval == 4 || tval == 1) ? SWAT3_ROLE_HOSTAGE
                             : SWAT3_ROLE_SUSPECT;
    const char *ck = swat3_scn_ent_get(ent, "Character");
    const char *tn = swat3_scn_ent_get(ent, "TargetName");
    const char *char_id = (ck && *ck) ? ck : tn;
    const char *sk_key = swat3_scn_ent_get(ent, "Skin");
    const char *hp_s = swat3_scn_ent_get(ent, "Health");
    int hp = (hp_s && *hp_s) ? atoi(hp_s) : 100;
    const char *fr_s = swat3_scn_ent_get(ent, "Friendly");
    int fr = (fr_s && *fr_s) ? (atoi(fr_s) != 0) : 0;
    const char *gas_s = swat3_scn_ent_get(ent, "ImmuneToCSGas");
    int gas_im = (gas_s && *gas_s) ? (atoi(gas_s) != 0) : 0;
    const char *sm_s = swat3_scn_ent_get(ent, "StartingMode");
    int st_mode = (sm_s && *sm_s) ? atoi(sm_s) : 0;
    const char *sf_s = swat3_scn_ent_get(ent, "spawnflags");
    unsigned sf = sf_s ? (unsigned)strtoul(sf_s, NULL, 10) : 0u;
    int resolved_mode = st_mode;
    if (st_mode == 6) {
      int allowed[6], nallow = 0;
      for (int m = 0; m < 6; m++) {
        if ((sf & (1u << (1 + m))) == 0u)
          allowed[nallow++] = m;
      }
      uint32_t mode_rng = *rng ^ (chosen_e + 1u);
      resolved_mode = (nallow > 0) ? allowed[next_spawn_rng(&mode_rng) % (uint32_t)nallow] : 0;
    }
    const char *hide_s = swat3_scn_ent_get(ent, "Hiding");
    const char *w1 = swat3_scn_ent_get(ent, "Weapon");
    const char *ap1 = swat3_scn_ent_get(ent, "AmmoPercent");
    const char *w2 = swat3_scn_ent_get(ent, "Weapon2");
    const char *ap2 = swat3_scn_ent_get(ent, "AmmoPercent2");
    int pct1 = (ap1 && *ap1) ? atoi(ap1) : 100;
    int pct2 = (ap2 && *ap2) ? atoi(ap2) : 100;
    const char *ang = swat3_scn_ent_get(ent, "angle");

    struct swat3_npc *n = &sim->npcs[sim->nnpcs++];
    memset(n, 0, sizeof *n);
    n->pos.x = org.x;
    n->pos.z = org.z;
    n->pos.y = find_spawn_floor_y(sim, org.x, org.y, org.z, -24.f);
    n->yaw_rad = ((ang && *ang) ? (float)atof(ang) : 270.0f) * (3.14159265f / 180.0f);
    finalize_npc_spawn(sim, n, char_id, sk_key, NULL, role, hp, fr, gas_im,
                       st_mode, resolved_mode, sf, hide_s, w1, pct1, w2, pct2);
  }

  free(cs_ent);
  free(cs_grp);
  free(grp_cnt);
  free(grp_key);
}

static int pos_too_close(const struct swat3_sim *sim, struct swat3_vec3 p, float min_d)
{
  float md2 = min_d * min_d;
  float dx = p.x - sim->player.pos.x, dz = p.z - sim->player.pos.z;
  if (fabsf(p.y - sim->player.pos.y) < 72.f && dx * dx + dz * dz < md2)
    return 1;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    dx = p.x - sim->npcs[i].pos.x;
    dz = p.z - sim->npcs[i].pos.z;
    if (fabsf(p.y - sim->npcs[i].pos.y) < 72.f && dx * dx + dz * dz < md2)
      return 1;
  }
  return 0;
}

static void spawn_sse_scenario(struct swat3_sim *sim,
                               const struct swat3_mission_text *sse_doc,
                               uint8_t entry_idx, uint32_t *rng)
{
  /* 1. Extract Terr_Start centers */
  for (size_t b = 0; b < sse_doc->nblocks; b++) {
    const struct swat3_mission_block *blk = &sse_doc->blocks[b];
    if (blk->section != SWAT3_SECTION_TERR_START)
      continue;
    for (size_t r = 0; r < blk->nrows && sim->nterr_starts < 5; r++) {
      const struct swat3_mission_row *row = &sse_doc->rows[blk->first_row + r];
      if (row->nfields < 2)
        continue;
      int cs = find_sa_cell_by_name(&sim->sa, sse_doc->fields[row->first_field + 1]);
      if (cs >= 0 && cs < sim->sa.ncells) {
        struct swat3_vec3 cc = sim->sa.cells[cs].center;
        sim->terr_starts[sim->nterr_starts++] = (struct swat3_vec3){
          cc.x, find_floor_y(sim, cc.x, cc.y + 16.f, cc.z), cc.z
        };
      }
    }
  }

  /* 2. Place SWAT Element from selected SWAT_Start row */
  int swat_slots[SWAT3_SA_MAX_CELLS];
  int n_swat_slots = 0;
  for (size_t b = 0; b < sse_doc->nblocks; b++) {
    const struct swat3_mission_block *blk = &sse_doc->blocks[b];
    if (blk->section != SWAT3_SECTION_SWAT_START || blk->nrows == 0)
      continue;
    size_t row_idx = blk->first_row + ((size_t)entry_idx % blk->nrows);
    const struct swat3_mission_row *row = &sse_doc->rows[row_idx];
    for (size_t k = 1; k < row->nfields && n_swat_slots < SWAT3_SA_MAX_CELLS; k++) {
      int cs = find_sa_cell_by_name(&sim->sa, sse_doc->fields[row->first_field + k]);
      if (cs >= 0 && !slot_in_list(cs, swat_slots, n_swat_slots))
        swat_slots[n_swat_slots++] = cs;
    }
    break;
  }
  place_swat_entry_cells(sim, swat_slots, n_swat_slots);

  /* 3. Spawn Characters listed in SWAT3_SECTION_CHARACTERS */
  uint32_t max_pts = sim->scn.nentities + (uint32_t)sim->sa.ncells + 8u;
  struct swat3_vec3 *cands = malloc(max_pts * sizeof *cands);
  float *cand_yaws = malloc(max_pts * sizeof *cand_yaws);
  if (!cands || !cand_yaws) {
    free(cands); free(cand_yaws);
    return;
  }

  for (size_t b = 0; b < sse_doc->nblocks; b++) {
    const struct swat3_mission_block *blk = &sse_doc->blocks[b];
    if (blk->section != SWAT3_SECTION_CHARACTERS)
      continue;
    for (size_t r = 0; r < blk->nrows && sim->nnpcs < SWAT3_MAX_NPCS; r++) {
      const struct swat3_mission_row *row = &sse_doc->rows[blk->first_row + r];
      if (row->nfields < 19)
        continue;
      const char *const *f = &sse_doc->fields[row->first_field];

      int target_cells[SWAT3_SA_MAX_CELLS];
      int ntarget_cells = 0;
      for (size_t k = 18; k < row->nfields && ntarget_cells < SWAT3_SA_MAX_CELLS; k++) {
        int cs = find_sa_cell_by_name(&sim->sa, f[k]);
        if (cs >= 0 && !slot_in_list(cs, target_cells, ntarget_cells))
          target_cells[ntarget_cells++] = cs;
      }

      uint32_t nc = 0;
      for (int pass = 0; pass < 2 && nc == 0; pass++) {
        for (uint32_t e = 0; e < sim->scn.nentities && nc < max_pts; e++) {
          const struct swat3_scn_entity *ent = &sim->scn.entities[e];
          const char *cn = swat3_scn_ent_get(ent, "classname");
          if (!cn || (!sm_ieq(cn, "waypointnode") && !sm_ieq(cn, "char_start")))
            continue;
          struct swat3_vec3 org = {0};
          if (parse_v3(swat3_scn_ent_get(ent, "origin"), &org) != 0)
            continue;
          int cs = swat3_sa_floor_cell_at(&sim->sa, &sim->scn, org.x, org.y, org.z);
          if (!slot_in_list(cs, target_cells, ntarget_cells))
            continue;
          struct swat3_vec3 p = {
            org.x, find_spawn_floor_y(sim, org.x, org.y, org.z, -24.f), org.z
          };
          if (pass == 0 && pos_too_close(sim, p, 28.0f))
            continue;
          const char *ang = swat3_scn_ent_get(ent, "angle");
          cands[nc] = p;
          cand_yaws[nc] = ((ang && *ang) ? (float)atof(ang) : 270.0f) * (3.14159265f / 180.0f);
          nc++;
        }
      }
      if (nc == 0 && ntarget_cells > 0) {
        for (int i = 0; i < ntarget_cells && nc < max_pts; i++) {
          struct swat3_vec3 cc = sim->sa.cells[target_cells[i]].center;
          cands[nc] = (struct swat3_vec3){
            cc.x, find_floor_y(sim, cc.x, cc.y + 16.f, cc.z), cc.z
          };
          cand_yaws[nc] = 0.0f;
          nc++;
        }
      }
      if (nc == 0) {
        cands[0] = (struct swat3_vec3){
          sim->player.pos.x + 180.f, sim->player.pos.y, sim->player.pos.z
        };
        cand_yaws[0] = 3.14159265f;
        nc = 1;
      }

      uint32_t pick = next_spawn_rng(rng) % nc;
      enum swat3_npc_role role = sm_ieq(f[3], "Rescue") ? SWAT3_ROLE_HOSTAGE
                               : (sm_ieq(f[3], "Arrest") || sm_ieq(f[3], "Neutralize"))
                                 ? SWAT3_ROLE_SUSPECT
                                 : SWAT3_ROLE_CIVILIAN;
      char disp[32];
      strip_field_brackets(f[2], disp, sizeof disp);
      int pct1 = atoi(f[5]);
      int pct2 = atoi(f[7]);
      int hp = atoi(f[8]);
      int fr = (atoi(f[9]) != 0);
      int gas_im = (atoi(f[17]) != 0);

      struct swat3_npc *n = &sim->npcs[sim->nnpcs++];
      memset(n, 0, sizeof *n);
      n->pos = cands[pick];
      n->yaw_rad = cand_yaws[pick];
      finalize_npc_spawn(sim, n, f[1], f[0], disp, role, hp, fr, gas_im,
                         0, 0, 0u, NULL, f[4], pct1, f[6], pct2);
    }
  }

  free(cands);
  free(cand_yaws);
}

static int resolve_scenario_vpath(const struct swat3_sim *sim, const char *req,
                                  char *out_vpath, size_t cap)
{
  if (!sim || !req || !*req || !out_vpath || cap == 0)
    return 0;
  for (size_t i = 0; i < sim->nscenario_defs; i++) {
    const struct swat3_scenario_entry *se = &sim->scenario_defs[i];
    if (sm_ieq(se->vpath, req) || sm_ieq(se->name, req)) {
      snprintf(out_vpath, cap, "%s", se->vpath);
      return 1;
    }
    const char *base = strrchr(se->vpath, '/');
    if (base && sm_ieq(base + 1, req)) {
      snprintf(out_vpath, cap, "%s", se->vpath);
      return 1;
    }
  }
  if (sim->vfs) {
    uint8_t *tmp = NULL;
    size_t tmp_len = 0;
    if (swat3_vfs_slurp(sim->vfs, req, &tmp, &tmp_len) == 0) {
      free(tmp);
      snprintf(out_vpath, cap, "%s", req);
      return 1;
    }
    char with_dir[96];
    if (!strpbrk(req, "/\\") &&
        snprintf(with_dir, sizeof with_dir, "scenarios/%s", req) < (int)sizeof with_dir &&
        swat3_vfs_slurp(sim->vfs, with_dir, &tmp, &tmp_len) == 0) {
      free(tmp);
      snprintf(out_vpath, cap, "%s", with_dir);
      return 1;
    }
  }
  return 0;
}

static int format_scn_filename(const char *src, char *dst, size_t cap)
{
  if (!src || !*src || !dst || cap == 0 || strpbrk(src, "/\\"))
    return -1;
  size_t mlen = strlen(src);
  int has_scn = (mlen >= 4 && sm_ieq(src + mlen - 4, ".scn"));
  size_t extra = has_scn ? 0u : 4u;
  if (mlen + extra >= cap)
    return -1;
  memcpy(dst, src, mlen);
  if (extra)
    memcpy(dst + mlen, ".scn", 4);
  dst[mlen + extra] = '\0';
  return 0;
}

static int find_unique_sa_cell(const struct swat3_sa_world *sa, const char *name)
{
  int cell = find_sa_cell_by_name(sa, name);
  if (cell < 0)
    return -1;
  for (int i = cell + 1; i < sa->ncells; i++) {
    if (sm_ieq(sa->cells[i].name, name))
      return -1;
  }
  return cell;
}

static const char *bind_mission_objectives(const struct swat3_scn *scn,
                                         struct swat3_sa_world *sa,
                                         uint64_t *required_devices, int *exit_cell)
{
  uint32_t devices[64];
  const unsigned ndevices = swat3_items_list_toolkit_devices(scn, devices, 64);
  for (uint32_t i = 0; i < scn->nentities; i++) {
    const struct swat3_scn_entity *ent = &scn->entities[i];
    const char *exit_name = swat3_scn_ent_get(ent, "MissionExitCell");
    if (exit_name) {
      if (*exit_cell || !sm_ieq(swat3_scn_ent_get(ent, "classname"), "worldspawn"))
        return "MissionExitCell must be declared once on worldspawn";
      int slot = find_unique_sa_cell(sa, exit_name);
      if (slot < 0)
        return "MissionExitCell must name one mission cell";
      *exit_cell = slot + 1;
    }
    const char *required = swat3_scn_ent_get(ent, "RequiredForMission");
    const char *name = swat3_scn_ent_get(ent, "NoiseCell");
    const char *level = swat3_scn_ent_get(ent, "QuietNoiseLevel");
    if (!required && !name && !level)
      continue;
    unsigned ordinal = 0;
    while (ordinal < ndevices && devices[ordinal] != i)
      ordinal++;
    if (ordinal == ndevices)
      return "objective or acoustic cutoff has no usable Toolkit device";
    uint64_t bit = 1ULL << ordinal;
    if (required && strcmp(required, "0")) {
      if (strcmp(required, "1"))
        return "RequiredForMission must be 0 or 1";
      *required_devices |= bit;
    }
    if (!name && !level)
      continue;
    int slot = find_unique_sa_cell(sa, name);
    if (slot < 0)
      return "NoiseCell must name one acoustic cell";
    struct swat3_sa_cell *cell = &sa->cells[slot];
    if (cell->noise_disabled_by)
      return "acoustic cell has more than one cutoff";
    if (!level || !*level)
      return "acoustic cutoff has no QuietNoiseLevel";
    char *end;
    long quiet = strtol(level, &end, 10);
    if (*end || quiet < 0 || quiet > 15)
      return "QuietNoiseLevel must be between 0 and 15";
    float quiet_db = 20.f + 5.f * (float)quiet;
    if (quiet_db >= cell->noise_db)
      return "QuietNoiseLevel must reduce the cell noise floor";
    cell->quiet_noise_db = quiet_db;
    cell->noise_disabled_by = bit;
  }

  for (uint32_t i = 0; i < scn->nentities; i++) {
    const struct swat3_scn_entity *ent = &scn->entities[i];
    const char *name = swat3_scn_ent_get(ent, "SilencedWithCell");
    if (!name)
      continue;
    int slot = find_unique_sa_cell(sa, name);
    if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "soundent") ||
        slot < 0 || !sa->cells[slot].noise_disabled_by)
      return "SilencedWithCell must link an ambient source to a cell with a cutoff";
  }
  return NULL;
}

static int append_mod_sounds(const char *data, size_t len, void *ctx)
{
  struct swat3_dat_table *table = ctx;
  struct swat3_dat_table mod;
  if (swat3_fmt_parse_dat(data, len, &mod) != 0)
    return -1;
  if (mod.nrows == 0) {
    swat3_fmt_free_dat(&mod);
    return 0;
  }
  if (!table->rows) {
    *table = mod;
    return 0;
  }

  if (mod.nrows > SIZE_MAX / sizeof *table->rows - table->nrows) {
    swat3_fmt_free_dat(&mod);
    return -1;
  }
  const size_t total = table->nrows + mod.nrows;
  if (total > table->cap) {
    struct swat3_dat_row *rows = realloc(table->rows, total * sizeof *rows);
    if (!rows) {
      swat3_fmt_free_dat(&mod);
      return -1;
    }
    table->rows = rows;
    table->cap = total;
  }
  /* The destination takes ownership of all parsed fields. */
  memcpy(table->rows + table->nrows, mod.rows, mod.nrows * sizeof *mod.rows);
  table->nrows = total;
  free(mod.rows);
  return 0;
}

void swat3_sim_read_sound_tables(struct swat3_vfs *vfs, const char *map,
                                  struct swat3_dat_table tables[SWAT3_SOUND_TABLE_COUNT])
{
  uint8_t *data = NULL;
  size_t len = 0;
  static const char *const base_paths[] = {
    [SWAT3_SOUND_TABLE_GLOBAL] = "SWATDATA/Data/Global/SOUNDS.DAT",
    [SWAT3_SOUND_TABLE_SHARED] = "shared/maps/v1/acoustics.dat"
  };
  for (size_t i = 0; i < sizeof base_paths / sizeof base_paths[0]; i++) {
    if (!swat3_vfs_slurp(vfs, base_paths[i], &data, &len)) {
      (void)swat3_fmt_parse_dat((const char *)data, len, &tables[i]);
      free(data);
    }
  }
  if (vfs && swat3_vfs_visit_basename(vfs, "modsounds.dat", append_mod_sounds,
                                     &tables[SWAT3_SOUND_TABLE_MODS]) != 0)
    swat3_log(SWAT3_LOG_WARN, "sim", "could not read all mod sound definitions");
  if (!swat3_vfs_slurp_legacy_mission_sounds(vfs, map, &data, &len)) {
    (void)swat3_fmt_parse_dat((const char *)data, len, &tables[SWAT3_SOUND_TABLE_LEGACY]);
    free(data);
  }
  if (!swat3_vfs_slurp_mission(vfs, map, "data/missionsounds.dat", &data, &len)) {
    (void)swat3_fmt_parse_dat((const char *)data, len, &tables[SWAT3_SOUND_TABLE_MISSION]);
    free(data);
  }
}

static void load_sound_environments(struct swat3_sa_world *sa, struct swat3_vfs *vfs,
                                    const char *map)
{
  int named_room = 0;
  for (int i = 0; i < sa->ncells; i++)
    if (sa->cells[i].sound_environment && sa->cells[i].sound_environment[0]) {
      named_room = 1;
      break;
    }
  if (!named_room)
    return;

  struct swat3_dat_table tables[SWAT3_SOUND_TABLE_COUNT] = {{0}};
  swat3_sim_read_sound_tables(vfs, map, tables);
  for (int i = 0; i < SWAT3_SOUND_TABLE_COUNT; i++) {
    swat3_sa_apply_sound_environments(sa, &tables[i]);
    swat3_fmt_free_dat(&tables[i]);
  }
}

static int16_t clamp_i16_coord(float v)
{
  if (!isfinite(v)) return 0;
  if (v > 32767.0f) return 32767;
  if (v < -32767.0f) return -32767;
  return (int16_t)lrintf(v);
}

static void init_s4_mission_entry(struct swat3_mission_entry *me,
                                  const struct swat4_mission_info *mi)
{
  memset(me, 0, sizeof *me);
  snprintf(me->map_name, sizeof me->map_name, "%.31s", mi->map_name);
  snprintf(me->scn_file, sizeof me->scn_file, "%.58s.s4m", mi->map_name);
  snprintf(me->title, sizeof me->title, "%s",
           mi->friendly_name[0] ? mi->friendly_name : mi->map_name);
  me->training = (mi->campaign == SWAT4_CAMPAIGN_TRAINING);
  me->has_explicit_entrypoints = (uint8_t)(mi->nentries > 1u);
  uint8_t ne = mi->nentries ? mi->nentries : 1u;
  if (ne > 2u) ne = 2u;
  for (uint8_t e = 0; e < ne; e++) {
    const char *lbl = (mi->nentries > e && mi->entry_titles[e][0])
                    ? mi->entry_titles[e]
                    : (e == 0 ? "Primary Entry" : "Secondary Entry");
    (void)catalog_add_entrypoint(me, e, me->training, lbl, lbl, NULL, NULL, NULL, NULL, NULL);
  }
  char brief[256];
  snprintf(brief, sizeof brief, "Tactical operation: %s (%zu objectives).",
           me->title, mi->nobjectives);
  (void)catalog_set_briefing(me, brief);
}

int swat3_sim_mount_swat4(struct swat3_sim *sim, const char *swat4_root)
{
  if (!sim || !swat4_root || !*swat4_root || sim->loaded != 0)
    return -1;
  struct swat4_catalog *cat = calloc(1, sizeof *cat);
  struct swat4_equip_catalog *eq = calloc(1, sizeof *eq);
  if (!cat || !eq) {
    free(cat);
    free(eq);
    return -1;
  }
  if (swat4_catalog_load(swat4_root, cat) != 0 ||
      swat4_equip_load(swat4_root, eq) != 0 ||
      swat4_equip_register_sim(eq, sim) != 0) {
    swat4_equip_free(eq);
    swat4_catalog_free(cat);
    free(eq);
    free(cat);
    return -1;
  }

  size_t n_base = 0, n_exp = 0, n_train = 0;
  for (size_t i = 0; i < cat->nmissions; i++) {
    if (cat->missions[i].campaign == SWAT4_CAMPAIGN_BASE) n_base++;
    else if (cat->missions[i].campaign == SWAT4_CAMPAIGN_EXPANSION) n_exp++;
    else n_train++;
  }
  size_t n_s4_career = n_base + n_exp;
  size_t old_career = sim->career_missions;
  if (old_career == 0 && sim->vfs)
    old_career = sim->nmissions;
  if (old_career > sim->nmissions)
    old_career = sim->nmissions;
  size_t tail_count = sim->nmissions - old_career;
  size_t new_nmissions = old_career + n_s4_career + tail_count + n_train;

  size_t add_ch = (n_base > 0 ? 1u : 0u) + (n_exp > 0 ? 1u : 0u);
  size_t need_swat3_ch = (old_career > 0 && sim->nchapters == 0) ? 1u : 0u;
  size_t new_nch = sim->nchapters + need_swat3_ch + add_ch;

  struct swat3_mission_entry *nm = new_nmissions ? calloc(new_nmissions, sizeof *nm) : NULL;
  struct swat3_campaign_chapter *nc = new_nch ? calloc(new_nch, sizeof *nc) : NULL;
  if ((new_nmissions && !nm) || (new_nch && !nc)) {
    free(nm);
    free(nc);
    swat4_equip_free(eq);
    swat4_catalog_free(cat);
    free(eq);
    free(cat);
    return -1;
  }

  if (old_career > 0)
    memcpy(nm, sim->missions, old_career * sizeof *nm);
  size_t dst = old_career;
  size_t ch_dst = 0;
  if (need_swat3_ch) {
    snprintf(nc[ch_dst].title, sizeof nc[ch_dst].title, "SWAT 3");
    nc[ch_dst].first = 0u;
    ch_dst++;
  } else if (sim->nchapters > 0) {
    memcpy(nc, sim->chapters, sim->nchapters * sizeof *nc);
    ch_dst = sim->nchapters;
  }

  if (n_base > 0) {
    snprintf(nc[ch_dst].title, sizeof nc[ch_dst].title, "SWAT 4");
    nc[ch_dst].first = dst;
    ch_dst++;
    for (size_t i = 0; i < cat->nmissions; i++) {
      if (cat->missions[i].campaign == SWAT4_CAMPAIGN_BASE)
        init_s4_mission_entry(&nm[dst++], &cat->missions[i]);
    }
  }
  if (n_exp > 0) {
    snprintf(nc[ch_dst].title, sizeof nc[ch_dst].title, "The Stetchkov Syndicate");
    nc[ch_dst].first = dst;
    ch_dst++;
    for (size_t i = 0; i < cat->nmissions; i++) {
      if (cat->missions[i].campaign == SWAT4_CAMPAIGN_EXPANSION)
        init_s4_mission_entry(&nm[dst++], &cat->missions[i]);
    }
  }
  if (tail_count > 0)
    memcpy(nm + dst, sim->missions + old_career, tail_count * sizeof *nm);
  dst += tail_count;
  for (size_t i = 0; i < cat->nmissions; i++) {
    if (cat->missions[i].campaign == SWAT4_CAMPAIGN_TRAINING)
      init_s4_mission_entry(&nm[dst++], &cat->missions[i]);
  }

  free(sim->missions);
  free(sim->chapters);
  sim->missions = nm;
  sim->nmissions = new_nmissions;
  sim->chapters = nc;
  sim->nchapters = new_nch;
  sim->career_missions = old_career + n_s4_career;

  if (sim->swat4_owned_cats) {
    if (sim->swat4_cat) { swat4_catalog_free(sim->swat4_cat); free(sim->swat4_cat); }
    if (sim->swat4_equip) { swat4_equip_free(sim->swat4_equip); free(sim->swat4_equip); }
  }
  sim->swat4_cat = cat;
  sim->swat4_equip = eq;
  sim->swat4_owned_cats = 1u;
  return 0;
}

static swat3_weapon_id find_default_s4_primary(const struct swat3_sim *sim)
{
  static const char *const k_pri[] = { "M4A1MG", "MP5SMG", "G36kMG", "UMP45SMG", "AK47MG" };
  for (size_t i = 0; i < sizeof k_pri / sizeof k_pri[0]; i++) {
    swat3_weapon_id w = swat3_weapon_find(&sim->weapons, k_pri[i]);
    if (w != SWAT3_NO_WEAPON)
      return w;
  }
  return sim->weapons.primary;
}

static swat3_weapon_id find_default_s4_sidearm(const struct swat3_sim *sim)
{
  static const char *const k_sec[] = { "ColtM1911HG", "Glock9mmHG", "PythonRevolverHG" };
  for (size_t i = 0; i < sizeof k_sec / sizeof k_sec[0]; i++) {
    swat3_weapon_id w = swat3_weapon_find(&sim->weapons, k_sec[i]);
    if (w != SWAT3_NO_WEAPON)
      return w;
  }
  return sim->weapons.sidearm;
}

static void clamp_quick_mission(struct swat3_quick_mission *qm)
{
  if (qm->suspect_count < 1u) qm->suspect_count = 1u;
  if (qm->suspect_count > 24u) qm->suspect_count = 24u;
  if (qm->civilian_count > 16u) qm->civilian_count = 16u;
  if (qm->difficulty > 3u) qm->difficulty = 3u;
}

void swat3_sim_set_quick_mission(struct swat3_sim *sim, const struct swat3_quick_mission *qm)
{
  if (!sim)
    return;
  sim->quick_mission = qm ? *qm : (struct swat3_quick_mission){0};
  if (sim->quick_mission.enabled)
    clamp_quick_mission(&sim->quick_mission);
}

static int write_quick_mission(FILE *f, const void *data)
{
  const struct swat3_quick_mission *qm = data;
  return fprintf(f, "[quick_mission]\nenabled=%d\nsuspects=%u\ncivs=%u\ndifficulty=%u\n",
                 !!qm->enabled, (unsigned)qm->suspect_count, (unsigned)qm->civilian_count,
                 (unsigned)qm->difficulty) < 0 ? -1 : 0;
}

int swat3_quick_mission_save(const char *path, const struct swat3_quick_mission *qm)
{
  if (!qm)
    return -1;
  struct swat3_quick_mission preset = *qm;
  clamp_quick_mission(&preset);
  return swat3_settings_write_atomic(path, write_quick_mission, &preset);
}

static int read_quick_mission_number(const char *value, uint8_t *out)
{
  if (!value)
    return -1;
  char *end;
  const long n = strtol(value, &end, 10);
  if (end == value || *end)
    return -1;
  *out = n < 0 ? 0u : n > UINT8_MAX ? UINT8_MAX : (uint8_t)n;
  return 0;
}

int swat3_quick_mission_load(const char *path, struct swat3_quick_mission *qm)
{
  if (!path || !qm)
    return -1;
  FILE *f = fopen(path, "rb");
  if (!f)
    return -1;
  char buf[4096];
  const size_t len = fread(buf, 1, sizeof buf, f);
  const int read_ok = !ferror(f) && len < sizeof buf && !memchr(buf, '\0', len);
  if (fclose(f) != 0 || !read_ok)
    return -1;

  struct swat4_ini ini;
  if (swat4_ini_parse(buf, len, &ini) != 0)
    return -1;
  const struct swat4_ini_section *sec = swat4_ini_find_section(&ini, "quick_mission");
  struct swat3_quick_mission preset = {.enabled = 1u};
  const char *enabled = swat4_ini_get(sec, "enabled");
  const int valid = (!enabled || read_quick_mission_number(enabled, &preset.enabled) == 0) &&
      read_quick_mission_number(swat4_ini_get(sec, "suspects"), &preset.suspect_count) == 0 &&
      read_quick_mission_number(swat4_ini_get(sec, "civs"), &preset.civilian_count) == 0 &&
      read_quick_mission_number(swat4_ini_get(sec, "difficulty"), &preset.difficulty) == 0;
  swat4_ini_free(&ini);
  if (!valid)
    return -1;
  preset.enabled = !!preset.enabled;
  clamp_quick_mission(&preset);
  *qm = preset;
  return 0;
}

static void apply_quick_mission_difficulty(struct swat3_sim *sim)
{
  uint8_t saved = sim->quick_mission_saved_difficulty;
  if (saved)
    sim->swat4.flags = (uint8_t)((sim->swat4.flags & ~0x0Bu) | (saved - 1u));
  if (sim->quick_mission.enabled) {
    saved = (uint8_t)((sim->swat4.flags & 0x0Bu) + 1u);
    swat3_sim_set_difficulty(sim, sim->quick_mission.difficulty);
  } else {
    saved = 0u;
  }
  sim->quick_mission_saved_difficulty = saved;
}

static int quick_mission_spawn_overlap(struct swat3_vec3 a, struct swat3_vec3 b)
{
  const float dx = a.x - b.x, dz = a.z - b.z;
  return fabsf(a.y - b.y) < 54.f && dx * dx + dz * dz < 24.f * 24.f;
}

static int quick_mission_spawn_valid(const struct swat3_sim *sim, struct swat3_vec3 pos)
{
  if (quick_mission_spawn_overlap(pos, sim->player.pos))
    return 0;
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].active && quick_mission_spawn_overlap(pos, sim->npcs[i].pos))
      return 0;

  const struct swat3_obb body = {{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f},
                                 {0.f, 0.f, 1.f}, {12.f, 26.f, 12.f}};
  pos.y += 28.f;
  return !swat3_sim_obb_blocked_by_world(sim, pos, pos, body);
}

static size_t quick_mission_clone_npcs(struct swat3_sim *sim, const size_t *templates,
                                       size_t count, size_t target)
{
  if (!count || count >= target)
    return count;

  const size_t ntemplates = count;
  size_t slot = 0;
  /* Search nearby square rings in fixed order around original spawns. */
  for (int ring = 1; ring <= 4 && count < target; ring++) {
    for (size_t t = 0; t < ntemplates && count < target; t++) {
      const struct swat3_npc *src = &sim->npcs[templates[t]];
      float floor_y;
      if (!ai_pos_finite(src->pos) ||
          (sim->loaded == 1 &&
           (!swat3_sim_find_floor_y(sim, src->pos.x, src->pos.y, src->pos.z, &floor_y) ||
            fabsf(src->pos.y - floor_y) > 22.f)))
        continue;
      for (int z = -ring; z <= ring && count < target; z++) {
        for (int x = -ring; x <= ring && count < target; x++) {
          if (abs(x) != ring && abs(z) != ring)
            continue;
          struct swat3_vec3 pos = src->pos;
          if (!swat3_sim_walk(sim, &pos, 28.f * x, 28.f * z) ||
              fabsf(pos.y - src->pos.y) > 22.f ||
              !quick_mission_spawn_valid(sim, pos))
            continue;
          while (slot < sim->nnpcs && sim->npcs[slot].active)
            slot++;
          if (slot == SWAT3_MAX_NPCS)
            return count;
          sim->npcs[slot] = *src;
          sim->npcs[slot++].pos = pos;
          if (slot > sim->nnpcs)
            sim->nnpcs = slot;
          count++;
        }
      }
    }
  }
  return count;
}

/* More specific goals win when the requested population cannot fit them all. */
static unsigned quick_mission_objective_priority(const struct swat3_sim *sim, size_t actor)
{
  const struct swat3_arrest_objective *groups[] = {
    sim->arrest_objectives, sim->rescue_objectives, sim->neutralize_objectives
  };
  const unsigned counts[] = {
    sim->narrest_objectives, sim->nrescue_objectives, sim->nneutralize_objectives
  };
  unsigned best = SWAT3_MAX_NPCS + 1u;
  for (size_t g = 0; g < 3; g++) {
    for (unsigned j = 0; j < counts[g]; j++) {
      uint64_t targets = groups[g][j].targets;
      if (!(targets & (UINT64_C(1) << actor)))
        continue;
      unsigned n = 0;
      while (targets) {
        targets &= targets - 1;
        n++;
      }
      if (n < best)
        best = n;
    }
  }
  return best;
}

static void quick_mission_sort_npcs(const struct swat3_sim *sim, size_t *actors, size_t count)
{
  for (size_t i = 1; i < count; i++) {
    const size_t actor = actors[i];
    const unsigned priority = quick_mission_objective_priority(sim, actor);
    size_t j = i;
    while (j && quick_mission_objective_priority(sim, actors[j - 1]) > priority) {
      actors[j] = actors[j - 1];
      j--;
    }
    actors[j] = actor;
  }
}

static void populate_quick_mission(struct swat3_sim *sim)
{
  const struct swat3_quick_mission *qm = &sim->quick_mission;
  if (!qm->enabled)
    return;

  static const float morale[] = {0.35f, 0.60f, 0.80f, 0.95f};
  size_t suspects[SWAT3_MAX_NPCS], civilians[SWAT3_MAX_NPCS];
  size_t nsuspects = 0, ncivilians = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *npc = &sim->npcs[i];
    if (!npc->active)
      continue;
    if (npc->role == SWAT3_ROLE_SUSPECT)
      suspects[nsuspects++] = i;
    else if (swat3_role_is_noncombatant(npc->role))
      civilians[ncivilians++] = i;
  }
  quick_mission_sort_npcs(sim, suspects, nsuspects);
  quick_mission_sort_npcs(sim, civilians, ncivilians);
  for (size_t i = 0; i < nsuspects; i++) {
    if (i < qm->suspect_count)
      sim->npcs[suspects[i]].morale = morale[qm->difficulty];
    else
      sim->npcs[suspects[i]].active = 0;
  }
  for (size_t i = qm->civilian_count; i < ncivilians; i++)
    sim->npcs[civilians[i]].active = 0;
  if (nsuspects > qm->suspect_count)
    nsuspects = qm->suspect_count;
  if (ncivilians > qm->civilian_count)
    ncivilians = qm->civilian_count;
  nsuspects = quick_mission_clone_npcs(sim, suspects, nsuspects, qm->suspect_count);
  ncivilians = quick_mission_clone_npcs(sim, civilians, ncivilians, qm->civilian_count);
  if (nsuspects != qm->suspect_count || ncivilians != qm->civilian_count)
    swat3_log(SWAT3_LOG_WARN, "sim", "quick mission placed %zu/%u suspects and %zu/%u civilians",
              nsuspects, (unsigned)qm->suspect_count, ncivilians, (unsigned)qm->civilian_count);

  sim->score.suspects_total = 0;
  sim->score.hostages_total = 0;
  sim->score.civilians_total = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *npc = &sim->npcs[i];
    if (!npc->active)
      continue;
    if (npc->role == SWAT3_ROLE_SUSPECT && !npc->friendly)
      sim->score.suspects_total++;
    else if (npc->role == SWAT3_ROLE_HOSTAGE)
      sim->score.hostages_total++;
    else if (npc->role == SWAT3_ROLE_CIVILIAN)
      sim->score.civilians_total++;
  }
}

enum s4m_objective_kind {
  S4M_OBJECTIVE_UNKNOWN,
  S4M_OBJECTIVE_ARREST,
  S4M_OBJECTIVE_RESCUE,
  S4M_OBJECTIVE_NEUTRALIZE,
  S4M_OBJECTIVE_DEVICE,
  S4M_OBJECTIVE_EVIDENCE
};

static enum s4m_objective_kind classify_s4m_objective(const char *value)
{
  static const struct {
    const char *prefix;
    enum s4m_objective_kind kind;
  } kinds[] = {
    {"Arrest", S4M_OBJECTIVE_ARREST},
    {"Rescue", S4M_OBJECTIVE_RESCUE},
    {"Neutralize", S4M_OBJECTIVE_NEUTRALIZE},
    {"Incapacitate", S4M_OBJECTIVE_NEUTRALIZE},
    {"AllSuspects", S4M_OBJECTIVE_ARREST},
    {"AllHostages", S4M_OBJECTIVE_RESCUE},
    {"AllCivilians", S4M_OBJECTIVE_RESCUE},
    {"AllEnemies", S4M_OBJECTIVE_NEUTRALIZE},
    {"Disable", S4M_OBJECTIVE_DEVICE},
    {"Bomb", S4M_OBJECTIVE_DEVICE},
    {"Device", S4M_OBJECTIVE_DEVICE},
    {"Secure", S4M_OBJECTIVE_EVIDENCE},
    {"Evidence", S4M_OBJECTIVE_EVIDENCE},
  };
  const char *separator = strrchr(value, '.');
  if (separator)
    value = separator + 1;
  if (strlen(value) >= 3u && sim_span_ieq(value, 3, "Do_"))
    value += 3;
  const size_t len = strlen(value);
  for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
    const size_t prefix_len = strlen(kinds[i].prefix);
    if (len >= prefix_len && sim_span_ieq(value, prefix_len, kinds[i].prefix))
      return kinds[i].kind;
  }
  return S4M_OBJECTIVE_UNKNOWN;
}

static int s4m_objective_has_all(const char *value)
{
  for (; *value; value++) {
    if (strlen(value) >= 3u && sim_span_ieq(value, 3, "all"))
      return 1;
  }
  return 0;
}

static int sim_contains_ieq(const char *haystack, const char *needle)
{
  size_t len = strlen(needle);
  for (; *haystack; haystack++) {
    if (strlen(haystack) >= len && sim_span_ieq(haystack, len, needle))
      return 1;
  }
  return 0;
}

static void s4m_add_selector(struct swat3_arrest_selector *selectors, unsigned *count,
                             const char *subject, unsigned required)
{
  for (unsigned i = 0; i < *count; i++) {
    if (!strcasecmp(selectors[i].subject, subject)) {
      if (selectors[i].required < required)
        selectors[i].required = required;
      return;
    }
  }
  if (*count < SWAT3_MAX_ARREST_OBJECTIVES) {
    snprintf(selectors[*count].subject, sizeof selectors[*count].subject, "%.31s", subject);
    selectors[*count].required = required;
    ++*count;
  }
}

static void bind_evidence_requirement(struct swat3_sim *sim, unsigned required)
{
  if (sim->evidence_required || !required)
    return;
  unsigned available = 0;
  for (size_t di = 0; di < sim->ndrops; di++) {
    if (sim->drops[di].active)
      available++;
  }
  for (size_t ni = 0; ni < sim->nnpcs; ni++) {
    const struct swat3_npc *n = &sim->npcs[ni];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER ||
        swat3_role_is_noncombatant(n->role) || n->friendly)
      continue;
    const int primary = swat3_weapon_get(&sim->weapons, n->primary_wpn) != NULL;
    const int secondary = swat3_weapon_get(&sim->weapons, n->secondary_wpn) != NULL;
    available += (unsigned)(primary + secondary);
    if (!primary && !secondary && n->armed && swat3_weapon_get(&sim->weapons, sim->weapons.suspect))
      available++;
  }
  if (available > SWAT3_MAX_DROPS)
    available = SWAT3_MAX_DROPS;
  sim->evidence_required = (int)(required < available ? required : available);
}

static int load_swat4_s4m_into_sim(struct swat3_sim *sim,
                                   const struct swat4_mission_info *s4_info,
                                   size_t midx, int entry_idx, uint32_t eff_seed,
                                   int check_sig, uint64_t expected_sig,
                                   uint64_t expected_armor_sig,
                                   const char *expected_map)
{
  if (check_sig) {
    if (expected_sig != 0ULL || expected_armor_sig != 0ULL)
      return -1;
    if (expected_map && *expected_map && !sm_ieq(s4_info->map_name, expected_map))
      return -1;
  }

  struct swat4_s4m_mission s4m;
  memset(&s4m, 0, sizeof s4m);
  if (swat4_s4m_load_mission(sim->swat4_cat->root, s4_info, 1, &s4m) != 0)
    return -1;

  struct swat3_sa_world *staged_sa = malloc(sizeof *staged_sa);
  struct swat3_submodel_xfm *staged_xfms = s4m.scn.nsubmodels
      ? calloc(s4m.scn.nsubmodels, sizeof *staged_xfms) : NULL;
  if (!staged_sa || (s4m.scn.nsubmodels && !staged_xfms)) {
    free(staged_sa);
    free(staged_xfms);
    swat4_s4m_free_mission(&s4m);
    return -1;
  }
  swat3_sa_build_from_scn(staged_sa, &s4m.scn);

  swat3_roster_rewind_mission(&sim->roster);
  swat3_ballistics_rewind_mission(&sim->ballistics);
  clear_mission_skin_gsms(sim);
  clear_scene(sim);
  sim->loaded = 0;

  sim->ndoors = 0;
  memset(sim->doors, 0, sizeof sim->doors);
  for (size_t i = 0; i < SWAT3_MAX_DOORS; i++)
    sim->door_ent_idx[i] = -1;
  sim->nnpcs = 0;
  memset(sim->npcs, 0, sizeof sim->npcs);
  sim->ndrops = 0;
  memset(sim->drops, 0, sizeof sim->drops);
  sim->disarmed_devices = 0;
  sim->nthrown = 0;
  memset(sim->thrown, 0, sizeof sim->thrown);
  sim->ngas_clouds = 0;
  memset(sim->gas_clouds, 0, sizeof sim->gas_clouds);
  sim->nchemlites = 0;
  memset(sim->chemlites, 0, sizeof sim->chemlites);
  sim->ndecals = 0;
  sim->decal_cursor = 0;
  memset(sim->decals, 0, sizeof sim->decals);
  sim->nvfx = 0;
  sim->vfx_cursor = 0;
  memset(sim->vfx, 0, sizeof sim->vfx);
  memset(&sim->score, 0, sizeof sim->score);
  sim->evidence_required = 0;
  sim->required_devices = 0;
  sim->device_objective_mask = 0;
  sim->device_objective_required = 0;
  sim->narrest_objectives = 0;
  sim->nrescue_objectives = 0;
  sim->nneutralize_objectives = 0;
  sim->shot_device_mask = 0;
  sim->prevent_event_mask = 0;
  sim->require_event_mask = 0;
  sim->valor_event_mask = 0;
  memset(sim->valor_event_req, 0, sizeof sim->valor_event_req);
  memset(sim->scene_event_counts, 0, sizeof sim->scene_event_counts);
  memset(sim->custom_scene_events, 0, sizeof sim->custom_scene_events);
  memset(&sim->objective_strings, 0, sizeof sim->objective_strings);
  sim->has_arrest_selectors = 0;
  sim->mission_exit_cell = 0;
  sim->squad_waypoint_count = 0;
  sim->prev_actions = 0;
  memset(sim->slot_prev_actions, 0, sizeof sim->slot_prev_actions);
  memset(sim->slot_melee_cooldown, 0, sizeof sim->slot_melee_cooldown);
  sim->officer_injured_mask = 0;
  sim->officer_down_mask = 0;
  sim->officer_evac_mask = 0;
  sim->officer_ff_mask = 0;
  memset(sim->trig_sched, 0, sizeof sim->trig_sched);
  memset(sim->trig_state, 0, sizeof sim->trig_state);
  sim->tutorial_key[0] = '\0';
  sim->tutorial_text[0] = '\0';
  sim->exit_triggered = 0u;
  sim->targets_hit = 0u;
  sim->noshoots_hit = 0u;
  sim->mission_aborted = 0u;
  sim->scene_event_mask = 0u;
  sim->valor_earned = 0u;
  memset(sim->radio_log, 0, sizeof sim->radio_log);
  sim->loaded_map[0] = '\0';
  sim->scenario_path[0] = '\0';
  sim->selected_entry = 0;
  sim->nterr_starts = 0;
  memset(sim->terr_starts, 0, sizeof sim->terr_starts);
  sim->tick = 0;
  sim->rng_state = 0x51a70003u;
  sim->spawn_seed = eff_seed;
  uint32_t spawn_rng = eff_seed;
  sim->flash_blind = 0.0f;
  sim->active_cmd = SWAT3_CMD_FALL_IN;
  sim->cmd_target = (struct swat3_vec3){0};
  memset(&sim->cmd_state, 0, sizeof sim->cmd_state);
  sim->cmd_state.team_door_idx[0] = -1;
  sim->cmd_state.team_door_idx[1] = -1;
  sim->cmd_state.ai_lead_door_idx = -1;
  memset(&sim->mp, 0, sizeof sim->mp);
  sim->mp.winner_slot = 0xffu;
  sim->mp.obj.winner_team = 0xffu;
  sim->mp.obj.vip_slot = 0xffu;
  sim->mp.obj.case_carrier = 0xffu;
  sim->deployment_roe = sim->roe_mode;
  {
    uint8_t diff = sim->swat4.flags & 0x0Bu;
    memset(&sim->swat4, 0, sizeof sim->swat4);
    sim->swat4.flags = (uint8_t)(SWAT4_SIM_ACTIVE | diff);
    sim->sniper_sighted_idx = -1;
  }
  apply_quick_mission_difficulty(sim);
  sim->scene_generation++;

  ensure_valid_squad_and_camo(sim);
  swat3_weapon_id keep_pri = sim->player.kit.primary_wpn;
  swat3_weapon_id keep_sidearm = sim->player.kit.sidearm;
  if (!swat3_weapon_get(&sim->weapons, keep_pri) || keep_pri == sim->weapons.primary)
    keep_pri = find_default_s4_primary(sim);
  if (!swat3_weapon_get(&sim->weapons, keep_sidearm) || keep_sidearm == sim->weapons.sidearm)
    keep_sidearm = find_default_s4_sidearm(sim);
  memset(&sim->player, 0, sizeof sim->player);
  sim->player.health = 100;
  sim->player.officer_id = sim->squad_slots[0];
  refresh_lead_gear(sim);
  reset_kit(&sim->player.kit, &sim->weapons, keep_pri, keep_sidearm);
  sim->player.kit.stingers = 2u;
  sim->player.kit.wedges = 2u;
  sim->deployment_weapon = sim->player.kit.active_wpn;
  sim->deployment_flashlight = 0;

  sim->current_mission = midx;
  snprintf(sim->loaded_map, sizeof sim->loaded_map, "%s", s4_info->map_name);
  sim->scn = s4m.scn;
  memset(&s4m.scn, 0, sizeof s4m.scn);
  sim->sub_xfms = staged_xfms;
  if (sim->world_entities) {
    swat3_world_entities_collect(sim->world_entities, &sim->scn);
    if (sim->sub_xfms && sim->scn.nsubmodels > 0)
      swat3_world_entities_fill_submodel_xfms(sim->world_entities, sim->sub_xfms,
                                             sim->scn.nsubmodels, 1.0f);
  }
  swat3_sim_cache_movement_surfaces(sim);
  swat3_ballistics_prepare_scene(sim);
  sim->loaded = 1;
  collect_sim_triggers(sim);
  sim->sa = *staged_sa;
  sim->sa.scene = &sim->scn;
  free(staged_sa);

  /* Populate doors aligned 1:1 with Door entities emitted by swat4_s4m_load_mission. */
  for (uint32_t e = 0; e < sim->scn.nentities && sim->ndoors < SWAT3_MAX_DOORS; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "Door"))
      continue;
    if (ent->model_idx < 1 || (uint32_t)ent->model_idx > sim->scn.nsubmodels)
      continue;
    size_t di = sim->ndoors++;
    struct swat3_door *d = &sim->doors[di];
    memset(d, 0, sizeof *d);
    sim->door_ent_idx[di] = (int32_t)e;
    d->submodel_idx = ent->model_idx - 1;
    parse_v3(swat3_scn_ent_get(ent, "Origin"), &d->hinge);
    if (parse_v3(swat3_scn_ent_get(ent, "Origin2"), &d->latch) != 0)
      d->latch = d->hinge;
    d->max_deg = 100.0f;
    d->material = (uint8_t)SWAT3_MAT_WOOD;
    d->thickness_in = 2.0f;
    if (di < s4m.ndoors) {
      d->locked = s4m.doors[di].is_locked ? 1u : 0u;
      if (s4m.doors[di].material == SWAT4_DMAT_GLASS) {
        d->material = (uint8_t)SWAT3_MAT_GLASS;
        d->thickness_in = 0.5f;
      } else if (s4m.doors[di].material == SWAT4_DMAT_METAL) {
        d->material = (uint8_t)SWAT3_MAT_SHEET_METAL;
        d->thickness_in = 1.0f;
      } else if (s4m.doors[di].material == SWAT4_DMAT_STEEL) {
        d->material = (uint8_t)SWAT3_MAT_STEEL;
        d->thickness_in = 4.0f;
      }
      if (s4m.doors[di].initially_open) {
        d->open_deg = d->max_deg;
        d->target_deg = d->max_deg;
      }
    }
    sync_door_visual_and_sa(sim, di);
  }

  if (sim->physics_fx) {
    swat3_physics_fx_collect_glass(sim->physics_fx, &sim->scn);
    swat3_physics_fx_collect_props(sim->physics_fx, &sim->scn);
    if (sim->physics_fx->nprops > 0)
      swat3_sim_cache_poly_triangulations(sim);
  }

  /* Resolve entrypoints: player start + 4 officers. */
  size_t pstarts[16], ostarts[16];
  size_t np = 0, no = 0;
  for (size_t i = 0; i < s4m.nentrypoints; i++) {
    if (s4m.entrypoints[i].is_officer) ostarts[no++] = i;
    else pstarts[np++] = i;
  }
  const struct swat4_s4m_entrypoint *lead_ep = NULL;
  if (np > 0) {
    uint8_t sel = (entry_idx > 0) ? (uint8_t)((size_t)entry_idx % np) : 0u;
    sim->selected_entry = sel;
    lead_ep = &s4m.entrypoints[pstarts[sel]];
  } else if (s4m.nentrypoints > 0) {
    uint8_t sel = (entry_idx > 0) ? (uint8_t)((size_t)entry_idx % s4m.nentrypoints) : 0u;
    sim->selected_entry = sel;
    lead_ep = &s4m.entrypoints[sel];
  }
  if (lead_ep) {
    sim->player.pos = ground_s4m_pos(sim, lead_ep->pos);
    sim->player.yaw_rad = lead_ep->yaw_rad;
  } else {
    sim->player.pos = ground_s4m_pos(sim, sim->player.pos);
  }
  reset_ai_runtime_state(sim);

  static const char *const slot_tags[4] = { "Red 1", "Red 2", "Blue 1", "Blue 2" };
  static const char *const slot_skins[4] = { "swt_red", "swt_red", "swt_blue", "swt_blue" };
  size_t match_ostarts[16];
  float match_d2[16];
  size_t nmatch_o = 0;
  for (size_t k = 0; k < no; k++) {
    const struct swat4_s4m_entrypoint *oe = &s4m.entrypoints[ostarts[k]];
    float dx = oe->pos.x - sim->player.pos.x;
    float dy = oe->pos.y - sim->player.pos.y;
    float dz = oe->pos.z - sim->player.pos.z;
    float d2 = dx * dx + dy * dy + dz * dz;
    if (fabsf(dy) <= 120.0f && (dx * dx + dz * dz) <= 720.0f * 720.0f && nmatch_o < 16u) {
      match_ostarts[nmatch_o] = ostarts[k];
      match_d2[nmatch_o] = d2;
      nmatch_o++;
    }
  }
  for (size_t a = 0; a < nmatch_o; a++) {
    for (size_t b = a + 1u; b < nmatch_o; b++) {
      if (match_d2[b] < match_d2[a]) {
        float td = match_d2[a]; match_d2[a] = match_d2[b]; match_d2[b] = td;
        size_t ti = match_ostarts[a]; match_ostarts[a] = match_ostarts[b]; match_ostarts[b] = ti;
      }
    }
  }
  for (int i = 0; i < 4; i++) {
    struct swat3_npc *o = &sim->npcs[sim->nnpcs++];
    memset(o, 0, sizeof *o);
    o->active = 1;
    o->role = SWAT3_ROLE_OFFICER;
    o->state = SWAT3_NPC_IDLE;
    o->friendly = 1u;
    o->primary_wpn = SWAT3_NO_WEAPON;
    o->secondary_wpn = SWAT3_NO_WEAPON;
    apply_officer_npc_roster(sim, o, slot_tags[i], slot_skins[i], sim->squad_slots[i + 1]);
    if ((size_t)i < nmatch_o) {
      o->pos = ground_s4m_pos(sim, s4m.entrypoints[match_ostarts[i]].pos);
      o->yaw_rad = s4m.entrypoints[match_ostarts[i]].yaw_rad;
    } else {
      float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
      float rx = fz, rz = -fx;
      float back = 42.0f + (float)(i / 2) * 32.0f;
      float side = (i & 1) ? 28.0f : -28.0f;
      o->pos.x = sim->player.pos.x - fx * back + rx * side;
      o->pos.y = sim->player.pos.y;
      o->pos.z = sim->player.pos.z - fz * back + rz * side;
      o->pos = ground_s4m_pos(sim, o->pos);
      o->yaw_rad = sim->player.yaw_rad;
    }
    float fy = o->pos.y;
    if (!find_floor_probe_opt(sim, o->pos.x, o->pos.y + 8.f, o->pos.z, NULL, &fy) ||
        fabsf(fy - o->pos.y) > 12.f) {
      static const float k_safe[9][2] = {
        { -24.f, 0.f }, { 24.f, 0.f }, { 0.f, -24.f }, { 0.f, 24.f },
        { -16.f, -16.f }, { 16.f, -16.f }, { -16.f, 16.f }, { 16.f, 16.f },
        { 0.f, 0.f }
      };
      for (int k = 0; k < 9; k++) {
        float px = sim->player.pos.x + k_safe[k][0];
        float pz = sim->player.pos.z + k_safe[k][1];
        if (find_floor_probe_opt(sim, px, sim->player.pos.y + 20.f, pz, NULL, &fy) &&
            fabsf(fy - sim->player.pos.y) <= 48.f) {
          o->pos = (struct swat3_vec3){ px, fy, pz };
          break;
        }
      }
    }
    o->health = 100;
    o->kit = sim->player.kit;
  }

  /* Deterministic roster + spawner population (reserving >= 8 NPC slots for 10P co-op). */
  size_t npc_cap = SWAT3_MAX_NPCS - 8u;
  for (size_t ri = 0; ri < s4m.nrosters && sim->nnpcs < npc_cap; ri++) {
    const struct swat4_roster_group *rg = &s4m.rosters[ri];
    if (rg->kind == SWAT4_SPAWN_INANIMATE || rg->nentries == 0)
      continue;
    size_t sp_idxs[32];
    size_t nsp = 0;
    for (size_t si = 0; si < s4m.nspawners && nsp < 32u; si++) {
      if (s4m.spawners[si].kind == rg->kind &&
          sm_ieq(s4m.spawners[si].group_name, rg->group_name))
        sp_idxs[nsp++] = si;
    }
    if (nsp == 0)
      continue;
    for (size_t k = nsp; k > 1u; k--) {
      size_t j = (size_t)(next_spawn_rng(&spawn_rng) % (uint32_t)k);
      size_t tmp = sp_idxs[k - 1u];
      sp_idxs[k - 1u] = sp_idxs[j];
      sp_idxs[j] = tmp;
    }
    int32_t cmin = rg->count_min > 0 ? rg->count_min : 1;
    int32_t cmax = rg->count_max >= cmin ? rg->count_max : cmin;
    int32_t target_cnt = cmin;
    if (cmax > cmin)
      target_cnt += (int32_t)(next_spawn_rng(&spawn_rng) % (uint32_t)(cmax - cmin + 1));
    if ((size_t)target_cnt > nsp)
      target_cnt = (int32_t)nsp;

    int32_t total_w = 0;
    for (size_t ei = 0; ei < rg->nentries; ei++)
      total_w += (rg->entries[ei].chance > 0) ? rg->entries[ei].chance : 10;

    for (int32_t k = 0; k < target_cnt && sim->nnpcs < npc_cap; k++) {
      const struct swat4_spawner_point *sp = &s4m.spawners[sp_idxs[k]];
      int32_t roll = total_w > 0 ? (int32_t)(next_spawn_rng(&spawn_rng) % (uint32_t)total_w) : 0;
      const char *arch_name = rg->entries[0].archetype;
      int32_t acc = 0;
      for (size_t ei = 0; ei < rg->nentries; ei++) {
        acc += (rg->entries[ei].chance > 0) ? rg->entries[ei].chance : 10;
        if (roll < acc) {
          arch_name = rg->entries[ei].archetype;
          break;
        }
      }
      const struct swat4_archetype_def *arch = NULL;
      for (size_t ai = 0; ai < s4m.narchetypes; ai++) {
        if (sm_ieq(s4m.archetypes[ai].name, arch_name)) {
          arch = &s4m.archetypes[ai];
          break;
        }
      }
      struct swat3_npc *npc = &sim->npcs[sim->nnpcs++];
      memset(npc, 0, sizeof *npc);
      npc->active = 1;
      npc->pos = ground_s4m_pos(sim, sp->pos);
      npc->yaw_rad = sp->yaw_rad;
      npc->health = 100;
      npc->skin_idx = -1;
      npc->primary_wpn = SWAT3_NO_WEAPON;
      npc->secondary_wpn = SWAT3_NO_WEAPON;
      npc->inj.armor_id = (uint8_t)sim->ballistics.armor_default;
      const int diff_on = swat3_sim_difficulty_active(sim);
      const int diff = swat3_sim_get_difficulty(sim);
      float m_lo = arch && arch->morale_min > 0.f ? arch->morale_min : 0.40f;
      float m_hi = arch && arch->morale_max >= m_lo ? arch->morale_max : m_lo + 0.25f;
      float raw_m = m_lo + ((float)(next_spawn_rng(&spawn_rng) & 0xffu) / 255.0f) * (m_hi - m_lo);
      if (rg->kind == SWAT4_SPAWN_ENEMY) {
        float t = fminf(1.0f, fmaxf(0.0f, (raw_m - 0.30f) / 0.70f));
        float cm = 0.62f + 0.30f * t +
                   (diff_on ? ((diff == 0) ? -0.10f : (diff >= 2 ? 0.08f : 0.0f)) : 0.0f);
        float agg_roll = (float)(next_spawn_rng(&spawn_rng) & 0xffu) / 255.0f;
        if (arch && arch->aggressive_chance > 0.0f && agg_roll < arch->aggressive_chance) {
          cm = fmaxf(cm, 0.78f);
          npc->starting_mode = 2u; /* Active patrol/aggressive posture like SWAT 3 */
        } else {
          npc->starting_mode = ((next_spawn_rng(&spawn_rng) % 100u) < 35u) ? 1u : 0u;
        }
        npc->morale = fminf(0.95f, fmaxf(0.48f, cm));
      } else {
        npc->morale = (diff_on && diff >= 2) ? 0.28f : (diff_on && diff == 0) ? 0.10f : 0.15f;
      }
      if (arch && arch->voice_type[0]) {
        snprintf(npc->char_id, sizeof npc->char_id, "%.31s", arch->voice_type);
      } else if (rg->kind == SWAT4_SPAWN_ENEMY) {
        snprintf(npc->char_id, sizeof npc->char_id, "MaleSuspect%u",
                 (unsigned)(((unsigned)sim->score.suspects_total % 4u) + 1u));
      } else if (arch && arch->is_female) {
        snprintf(npc->char_id, sizeof npc->char_id, "FemaleHostage%u",
                 (unsigned)(((unsigned)sim->score.hostages_total % 4u) + 1u));
      } else {
        snprintf(npc->char_id, sizeof npc->char_id, "MaleHostage%u",
                 (unsigned)(((unsigned)sim->score.hostages_total % 3u) + 1u));
      }
      if (rg->kind == SWAT4_SPAWN_ENEMY) {
        npc->role = SWAT3_ROLE_SUSPECT;
        npc->state = (npc->starting_mode == 2u) ? SWAT3_NPC_PATROL : SWAT3_NPC_IDLE;
        snprintf(npc->name, sizeof npc->name, "%.31s", arch_name);
        swat3_weapon_id pw = SWAT3_NO_WEAPON;
        int used_backup_as_primary = 0;
        if (arch && arch->primary_weapon[0])
          pw = swat3_weapon_find(&sim->weapons, arch->primary_weapon);
        if (pw == SWAT3_NO_WEAPON && arch && arch->backup_weapon[0]) {
          pw = swat3_weapon_find(&sim->weapons, arch->backup_weapon);
          if (pw != SWAT3_NO_WEAPON)
            used_backup_as_primary = 1;
        }
        if (pw == SWAT3_NO_WEAPON)
          pw = sim->weapons.suspect;
        npc->primary_wpn = pw;
        npc->primary_ammo = calc_npc_ammo_count(&sim->weapons, pw, 100);
        if (!used_backup_as_primary && arch && arch->backup_weapon[0]) {
          swat3_weapon_id bw = swat3_weapon_find(&sim->weapons, arch->backup_weapon);
          if (bw != SWAT3_NO_WEAPON && bw != pw) {
            npc->secondary_wpn = bw;
            npc->secondary_ammo = calc_npc_ammo_count(&sim->weapons, bw, 100);
          }
        }
        npc->armed = (npc->primary_wpn != SWAT3_NO_WEAPON || npc->secondary_wpn != SWAT3_NO_WEAPON);
        sim->score.suspects_total++;
      } else {
        npc->role = SWAT3_ROLE_HOSTAGE;
        npc->state = SWAT3_NPC_IDLE;
        npc->friendly = 1u;
        snprintf(npc->name, sizeof npc->name, "%.31s", arch_name);
        sim->score.hostages_total++;
      }
    }
  }

  /* Fallback: if roster groups had 0 matched contacts on a non-training map, spawn 1 suspect. */
  if (s4_info->campaign != SWAT4_CAMPAIGN_TRAINING &&
      sim->score.suspects_total == 0 && sim->score.hostages_total == 0) {
    for (size_t si = 0; si < s4m.nspawners && sim->nnpcs < npc_cap; si++) {
      const struct swat4_spawner_point *sp = &s4m.spawners[si];
      if (sp->kind == SWAT4_SPAWN_INANIMATE) continue;
      struct swat3_npc *npc = &sim->npcs[sim->nnpcs++];
      memset(npc, 0, sizeof *npc);
      npc->active = 1;
      npc->pos = ground_s4m_pos(sim, sp->pos);
      npc->yaw_rad = sp->yaw_rad;
      npc->health = 100;
      npc->skin_idx = -1;
      npc->primary_wpn = (sp->kind == SWAT4_SPAWN_ENEMY) ? sim->weapons.suspect : SWAT3_NO_WEAPON;
      npc->secondary_wpn = SWAT3_NO_WEAPON;
      npc->inj.armor_id = (uint8_t)sim->ballistics.armor_default;
      const int fb_diff_on = swat3_sim_difficulty_active(sim);
      const int fb_diff = swat3_sim_get_difficulty(sim);
      if (sp->kind == SWAT4_SPAWN_ENEMY) {
        npc->morale = (fb_diff_on && fb_diff == 0) ? 0.56f
                    : (fb_diff_on && fb_diff >= 2) ? 0.76f : 0.68f;
        snprintf(npc->char_id, sizeof npc->char_id, "MaleSuspect%u",
                 (unsigned)(((unsigned)sim->score.suspects_total % 4u) + 1u));
        npc->role = SWAT3_ROLE_SUSPECT;
        npc->armed = (npc->primary_wpn != SWAT3_NO_WEAPON);
        npc->primary_ammo = calc_npc_ammo_count(&sim->weapons, npc->primary_wpn, 100);
        sim->score.suspects_total++;
      } else {
        npc->morale = (fb_diff_on && fb_diff >= 2) ? 0.28f
                    : (fb_diff_on && fb_diff == 0) ? 0.10f : 0.15f;
        snprintf(npc->char_id, sizeof npc->char_id, "MaleHostage%u",
                 (unsigned)(((unsigned)sim->score.hostages_total % 3u) + 1u));
        npc->role = SWAT3_ROLE_HOSTAGE;
        npc->friendly = 1u;
        sim->score.hostages_total++;
      }
      if (sim->nnpcs >= 10u) break;
    }
  }

  struct swat3_objective_spec objectives = {0};
  for (size_t i = 0; i < s4m.nobjectives; i++) {
    const struct swat4_objective_spec *parsed = &s4m.objectives[i];
    enum s4m_objective_kind kind = classify_s4m_objective(parsed->obj_class);
    if (kind == S4M_OBJECTIVE_UNKNOWN)
      kind = classify_s4m_objective(parsed->name);
    const int all = s4m_objective_has_all(parsed->obj_class) || s4m_objective_has_all(parsed->name);
    if (kind >= S4M_OBJECTIVE_ARREST && kind <= S4M_OBJECTIVE_NEUTRALIZE && !all) {
      const char *token = strrchr(parsed->name, '_');
      token = token ? token + 1 : parsed->name;
      struct swat3_arrest_selector *selectors = kind == S4M_OBJECTIVE_ARREST ? objectives.arrests :
          kind == S4M_OBJECTIVE_RESCUE ? objectives.rescues : objectives.neutralizes;
      unsigned *count = kind == S4M_OBJECTIVE_ARREST ? &objectives.narrests :
          kind == S4M_OBJECTIVE_RESCUE ? &objectives.nrescues : &objectives.nneutralizes;
      for (size_t ni = 0; *token && ni < sim->nnpcs; ni++) {
        const struct swat3_npc *npc = &sim->npcs[ni];
        if ((kind == S4M_OBJECTIVE_RESCUE ?
             (npc->role == SWAT3_ROLE_HOSTAGE || npc->role == SWAT3_ROLE_CIVILIAN) :
             npc->role == SWAT3_ROLE_SUSPECT) &&
            (sim_contains_ieq(npc->name, token) || sim_contains_ieq(npc->char_id, token)))
          s4m_add_selector(selectors, count, npc->name[0] ? npc->name : npc->char_id, 1u);
      }
      continue;
    }
    /* The selector binder clamps these all-actor goals to the deployed roster. */
    switch (kind) {
    case S4M_OBJECTIVE_ARREST:
      s4m_add_selector(objectives.arrests, &objectives.narrests, "Suspect", SWAT3_MAX_NPCS);
      break;
    case S4M_OBJECTIVE_RESCUE:
      s4m_add_selector(objectives.rescues, &objectives.nrescues, "Hostage", SWAT3_MAX_NPCS);
      s4m_add_selector(objectives.rescues, &objectives.nrescues, "Civilian", SWAT3_MAX_NPCS);
      break;
    case S4M_OBJECTIVE_NEUTRALIZE:
      s4m_add_selector(objectives.neutralizes, &objectives.nneutralizes, "Suspect", SWAT3_MAX_NPCS);
      break;
    case S4M_OBJECTIVE_DEVICE:
      objectives.device_required = 1u;
      break;
    case S4M_OBJECTIVE_EVIDENCE:
      if (s4m_objective_has_all(parsed->obj_class) || s4m_objective_has_all(parsed->name))
        objectives.evidence_objective_required = SWAT3_MAX_DROPS;
      else if (objectives.evidence_objective_required < SWAT3_MAX_DROPS)
        objectives.evidence_objective_required++;
      break;
    case S4M_OBJECTIVE_UNKNOWN:
      break;
    }
  }
  if (objectives.device_required) {
    uint32_t devices[64];
    const unsigned count = swat3_items_list_toolkit_devices(&sim->scn, devices, 64);
    objectives.device_mask = count == 64u ? UINT64_MAX : (UINT64_C(1) << count) - 1u;
    sim->device_objective_mask = objectives.device_mask;
    sim->device_objective_required = count ? objectives.device_required : 0u;
  }
  populate_quick_mission(sim);
  swat3_objectives_bind_arrests(sim, &objectives);
  bind_evidence_requirement(sim, objectives.evidence_objective_required);
  if (sim->tac_graph) {
    swat3_tactical_graph_collect(sim->tac_graph, &sim->scn, &sim->sa);
    swat3_tactical_graph_assign_npcs(sim->tac_graph, sim);
  }

  struct swat3_vec3 lo = sim->player.pos, hi = sim->player.pos;
  for (uint32_t i = 0; i < sim->scn.nverts; i++) {
    const struct swat3_vec3 v = sim->scn.verts[i];
    lo.x = fminf(lo.x, v.x);
    lo.y = fminf(lo.y, v.y);
    lo.z = fminf(lo.z, v.z);
    hi.x = fmaxf(hi.x, v.x);
    hi.y = fmaxf(hi.y, v.y);
    hi.z = fmaxf(hi.z, v.z);
  }
  const struct swat3_vec3 center = {
    (lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f
  };
  for (int slot = 0; slot < 2; slot++) {
    struct swat4_sniper_slot *sniper = &sim->snipers[slot];
    if (!sniper->active) {
      struct swat3_vec3 pos = {
        slot == 0 ? lo.x - 100.0f : hi.x + 100.0f,
        hi.y + 150.0f,
        slot == 0 ? lo.z - 100.0f : hi.z + 100.0f
      };
      float dx = center.x - pos.x, dz = center.z - pos.z;
      swat4_sim_configure_sniper_slot(sim, slot, pos, atan2f(dz, dx),
                                      atan2f(center.y - pos.y, hypotf(dx, dz)));
    }
    sniper->sighted_idx = -1;
  }
  sim->swat4.sniper_state = 1u;

  swat3_sim_push_radio(sim, "TOC to 10-David: Entry authorized. Maintain RoE.");
  swat3_sim_push_radio(sim, "Red 1: Element stacked and ready on your command.");
  if (s4_info->campaign == SWAT4_CAMPAIGN_TRAINING)
    swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, sim->player.pos, -1, "@SWAT4:Train1");
  swat4_s4m_free_mission(&s4m);
  swat3_sim_compute_score(sim);
  return 0;
}

static int load_mission_internal(struct swat3_sim *sim, const char *map_or_idx,
                                 const char *sse_req, int entry_idx,
                                 int explicit_seed, uint32_t spawn_seed,
                                 int check_sig, uint64_t expected_sig,
                                 uint64_t expected_armor_sig,
                                 const char *expected_map)
{
  if (!sim)
    return -1;

  char sse_vpath[96] = { 0 };
  char sse_map[64] = { 0 };
  struct swat3_mission_text sse_doc;
  memset(&sse_doc, 0, sizeof sse_doc);
  int have_sse = 0;
  if (sse_req && *sse_req) {
    if (!sim->vfs ||
        !resolve_scenario_vpath(sim, sse_req, sse_vpath, sizeof sse_vpath))
      return -1;
    uint8_t *tbuf = NULL;
    size_t tlen = 0;
    if (swat3_vfs_slurp(sim->vfs, sse_vpath, &tbuf, &tlen) != 0)
      return -1;
    int prc = swat3_fmt_parse_mission_text((const char *)tbuf, tlen,
                                           SWAT3_MISSION_SSE, &sse_doc, NULL);
    free(tbuf);
    if (prc != 0) {
      swat3_fmt_free_mission_text(&sse_doc);
      return -1;
    }
    {
      struct catalog_info sinfo = catalog_read_info(&sse_doc);
      if (sinfo.map && *sinfo.map)
        strip_field_brackets(sinfo.map, sse_map, sizeof sse_map);
    }
    if (!sse_map[0]) {
      swat3_fmt_free_mission_text(&sse_doc);
      return -1;
    }
    have_sse = 1;
    map_or_idx = sse_map;
  }

  int is_synth = (!map_or_idx || !*map_or_idx)
               ? (!sim->vfs && !sim->swat4_cat)
               : sm_ieq(map_or_idx, "synthetic");
  if (have_sse && is_synth) {
    swat3_fmt_free_mission_text(&sse_doc);
    return -1;
  }

  const struct swat4_mission_info *s4_info = NULL;
  size_t s4_midx = 0;
  if (!is_synth && !have_sse && sim->swat4_cat) {
    if (map_or_idx && *map_or_idx) {
      s4_info = swat4_catalog_find_mission(sim->swat4_cat, map_or_idx);
      if (s4_info) {
        (void)resolve_mission_idx(sim, s4_info->map_name, &s4_midx);
      } else if ((s4_info = swat4_catalog_find_mp_mission(sim->swat4_cat, map_or_idx))) {
        s4_midx = sim->nmissions;
      } else if (resolve_mission_idx(sim, map_or_idx, &s4_midx)) {
        s4_info = swat4_catalog_find_mission(sim->swat4_cat, sim->missions[s4_midx].map_name);
      }
    } else if (sim->nmissions > 0) {
      s4_info = swat4_catalog_find_mission(sim->swat4_cat, sim->missions[0].map_name);
      s4_midx = 0;
    }
  }
  if (s4_info) {
    uint32_t eff_seed = explicit_seed
                      ? (spawn_seed ? spawn_seed : 0x51a70003u)
                      : (sim->configured_spawn_seed ? sim->configured_spawn_seed : 0x51a70003u);
    if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
    return load_swat4_s4m_into_sim(sim, s4_info, s4_midx, entry_idx, eff_seed,
                                   check_sig, expected_sig,
                                   expected_armor_sig, expected_map);
  }

  size_t midx = 0;
  char next_map[64] = { 0 };
  char raw_map[64] = { 0 };
  int allow_loose = 0;
  struct swat3_scn next_scn = { 0 };
  struct swat3_sa_world *staged_sa = NULL;
  uint64_t staged_required_devices = 0;
  struct swat3_objective_spec staged_objectives = {0};
  int staged_exit_cell = 0;
  struct swat3_roster_catalog staged_roster;
  memset(&staged_roster, 0, sizeof staged_roster);
  struct swat3_armor_def *staged_armors = NULL;
  size_t staged_narmors = 0;
  uint64_t staged_armor_sig = 0ULL;
  if (is_synth) {
    if (check_sig && (expected_sig != 0ULL || expected_armor_sig != 0ULL))
      return -1;
  } else {
    if (!sim->vfs) {
      if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
      return -1;
    }
    char fallback_scn[64];
    const char *scn_name = NULL;
    int from_zip = 0;
    uint8_t *sbuf = NULL;
    size_t slen = 0;
    if (sim->nmissions > 0) {
      if (!resolve_mission_idx(sim, map_or_idx, &midx)) {
        if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
        return -1;
      }
      scn_name = sim->missions[midx].scn_file;
      snprintf(next_map, sizeof next_map, "%s", sim->missions[midx].map_name);
      if (check_sig && expected_map && *expected_map && !sm_ieq(next_map, expected_map)) {
        if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
        return -1;
      }
      if (swat3_vfs_slurp_basename(sim->vfs, scn_name, &sbuf, &slen) != 0) {
        if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
        return -1;
      }
    } else {
      if (!map_or_idx || !*map_or_idx) {
        scn_name = "missiona.scn";
      } else {
        if (format_scn_filename(map_or_idx, fallback_scn, sizeof fallback_scn) != 0) {
          if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
          return -1;
        }
        scn_name = fallback_scn;
      }
      snprintf(next_map, sizeof next_map, "%s", scn_name);
      snprintf(raw_map, sizeof raw_map, "%s", scn_name);
      size_t rlen = strlen(raw_map);
      if (rlen > 4 && sm_ieq(raw_map + rlen - 4, ".scn"))
        raw_map[rlen - 4] = '\0';
      if (check_sig && expected_map && *expected_map &&
          !sm_ieq(next_map, expected_map) && !sm_ieq(raw_map, expected_map)) {
        if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
        return -1;
      }
      char zip_sub[80];
      snprintf(zip_sub, sizeof zip_sub, "mission/%.63s", scn_name);
      if (raw_map[0] &&
          (swat3_vfs_slurp_mission(sim->vfs, raw_map, zip_sub, &sbuf, &slen) == 0 ||
           swat3_vfs_slurp_mission(sim->vfs, raw_map, scn_name, &sbuf, &slen) == 0)) {
        from_zip = 1;
      } else if (swat3_vfs_slurp_basename(sim->vfs, scn_name, &sbuf, &slen) != 0) {
        if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
        return -1;
      }
    }
    int rc = swat3_fmt_load_scn(sbuf, slen, &next_scn);
    free(sbuf);
    if (rc != 0) {
      if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
      return -1;
    }
    if (validate_map_materials(sim->vfs, &next_scn) != 0) {
      swat3_fmt_free_scn(&next_scn);
      if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
      return -1;
    }
    const char *overlay_map = (sim->nmissions > 0 && midx < sim->nmissions)
                            ? sim->missions[midx].map_name : raw_map;
    allow_loose = (sim->nmissions > 0 && midx < sim->nmissions) ? 0 : !from_zip;
    if (swat3_roster_stage_mission_ex(&sim->roster, sim->vfs, overlay_map,
                                      allow_loose, &staged_roster) != 0) {
      swat3_fmt_free_scn(&next_scn);
      if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
      return -1;
    }
    staged_armors = calloc(SWAT3_MAX_ARMOR_TYPES, sizeof *staged_armors);
    if (!staged_armors ||
        swat3_ballistics_stage_mission_armors(&sim->ballistics, &staged_roster,
                                              sim->vfs, overlay_map, allow_loose,
                                              staged_armors, SWAT3_MAX_ARMOR_TYPES,
                                              &staged_narmors, &staged_armor_sig) != 0) {
      free(staged_armors);
      swat3_roster_free(&staged_roster);
      swat3_fmt_free_scn(&next_scn);
      if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
      return -1;
    }
    if (check_sig && (staged_roster.mission_signature != expected_sig ||
                      staged_armor_sig != expected_armor_sig)) {
      free(staged_armors);
      swat3_roster_free(&staged_roster);
      swat3_fmt_free_scn(&next_scn);
      if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
      return -1;
    }
  }

  struct swat3_submodel_xfm *staged_xfms = NULL;
  if (!is_synth) {
    staged_sa = malloc(sizeof *staged_sa);
    const char *error = "could not allocate acoustic world";
    if (staged_sa) {
      swat3_sa_build_from_scn(staged_sa, &next_scn);
      error = bind_mission_objectives(&next_scn, staged_sa, &staged_required_devices,
                                      &staged_exit_cell);
      const char *map = raw_map[0] ? raw_map : next_map;
      if (!error && swat3_objectives_load(sim->vfs, &next_scn, map, allow_loose,
                                         have_sse ? &sse_doc : NULL, &staged_objectives) != 0)
        error = "could not read mission objectives";
      if (!error)
        load_sound_environments(staged_sa, sim->vfs, map);
    }
    if (!error && next_scn.nsubmodels) {
      staged_xfms = calloc(next_scn.nsubmodels, sizeof *staged_xfms);
      if (!staged_xfms)
        error = "could not allocate scene transforms";
    }
    if (error) {
      swat3_log(SWAT3_LOG_ERROR, "sim", "invalid mission configuration in %s: %s", next_map, error);
      free(staged_sa);
      free(staged_armors);
      swat3_roster_free(&staged_roster);
      swat3_fmt_free_scn(&next_scn);
      if (have_sse) swat3_fmt_free_mission_text(&sse_doc);
      return -1;
    }
  }

  swat3_roster_rewind_mission(&sim->roster);
  swat3_ballistics_rewind_mission(&sim->ballistics);
  clear_mission_skin_gsms(sim);
  clear_scene(sim);
  sim->loaded = 0;

  sim->ndoors = 0;
  memset(sim->doors, 0, sizeof sim->doors);
  for (size_t i = 0; i < SWAT3_MAX_DOORS; i++)
    sim->door_ent_idx[i] = -1;
  sim->nnpcs = 0;
  memset(sim->npcs, 0, sizeof sim->npcs);
  sim->ndrops = 0;
  memset(sim->drops, 0, sizeof sim->drops);
  sim->disarmed_devices = 0;
  sim->nthrown = 0;
  memset(sim->thrown, 0, sizeof sim->thrown);
  sim->ngas_clouds = 0;
  memset(sim->gas_clouds, 0, sizeof sim->gas_clouds);
  sim->nchemlites = 0;
  memset(sim->chemlites, 0, sizeof sim->chemlites);
  sim->ndecals = 0;
  sim->decal_cursor = 0;
  memset(sim->decals, 0, sizeof sim->decals);
  sim->nvfx = 0;
  sim->vfx_cursor = 0;
  memset(sim->vfx, 0, sizeof sim->vfx);
  memset(&sim->score, 0, sizeof sim->score);
  sim->evidence_required = 0;
  sim->required_devices = 0;
  sim->device_objective_mask = staged_objectives.device_mask;
  sim->device_objective_required = staged_objectives.device_required;
  sim->narrest_objectives = 0;
  sim->nrescue_objectives = 0;
  sim->nneutralize_objectives = 0;
  sim->shot_device_mask = staged_objectives.shot_device_mask;
  sim->prevent_event_mask = staged_objectives.prevent_event_mask;
  sim->require_event_mask = staged_objectives.require_event_mask;
  sim->valor_event_mask = staged_objectives.valor_event_mask;
  memcpy(sim->valor_event_req, staged_objectives.valor_event_req, sizeof sim->valor_event_req);
  memset(sim->scene_event_counts, 0, sizeof sim->scene_event_counts);
  memcpy(sim->custom_scene_events, staged_objectives.custom_events, sizeof sim->custom_scene_events);
  sim->objective_strings = staged_objectives.strings;
  sim->has_arrest_selectors = 0;
  sim->mission_exit_cell = 0;
  sim->squad_waypoint_count = 0;
  sim->prev_actions = 0;
  memset(sim->slot_prev_actions, 0, sizeof sim->slot_prev_actions);
  memset(sim->slot_melee_cooldown, 0, sizeof sim->slot_melee_cooldown);
  sim->officer_injured_mask = 0;
  sim->officer_down_mask = 0;
  sim->officer_evac_mask = 0;
  sim->officer_ff_mask = 0;
  memset(sim->trig_sched, 0, sizeof sim->trig_sched);
  memset(sim->trig_state, 0, sizeof sim->trig_state);
  sim->tutorial_key[0] = '\0';
  sim->tutorial_text[0] = '\0';
  sim->exit_triggered = 0u;
  sim->targets_hit = 0u;
  sim->noshoots_hit = 0u;
  sim->mission_aborted = 0u;
  sim->scene_event_mask = 0u;
  sim->valor_earned = 0u;
  memset(sim->radio_log, 0, sizeof sim->radio_log);
  sim->loaded_map[0] = '\0';
  sim->scenario_path[0] = '\0';
  sim->selected_entry = 0;
  sim->nterr_starts = 0;
  memset(sim->terr_starts, 0, sizeof sim->terr_starts);
  sim->tick = 0;
  sim->rng_state = 0x51a70003u;
  uint32_t eff_seed = explicit_seed
                    ? (spawn_seed ? spawn_seed : 0x51a70003u)
                    : (sim->configured_spawn_seed ? sim->configured_spawn_seed : 0x51a70003u);
  sim->spawn_seed = eff_seed;
  uint32_t spawn_rng = eff_seed;
  sim->flash_blind = 0.0f;
  sim->active_cmd = SWAT3_CMD_FALL_IN;
  sim->cmd_target = (struct swat3_vec3){0};
  memset(&sim->cmd_state, 0, sizeof sim->cmd_state);
  sim->cmd_state.team_door_idx[0] = -1;
  sim->cmd_state.team_door_idx[1] = -1;
  sim->cmd_state.ai_lead_door_idx = -1;
  memset(&sim->mp, 0, sizeof sim->mp);
  sim->mp.winner_slot = 0xffu;
  sim->mp.obj.winner_team = 0xffu;
  sim->mp.obj.vip_slot = 0xffu;
  sim->mp.obj.case_carrier = 0xffu;
  sim->deployment_roe = sim->roe_mode;
  {
    uint8_t diff = sim->swat4.flags & 0x0Bu;
    memset(&sim->swat4, 0, sizeof sim->swat4);
    sim->swat4.flags = diff;
    sim->sniper_sighted_idx = -1;
    memset(sim->snipers, 0, sizeof sim->snipers);
    sim->active_sniper_slot = 0;
  }
  apply_quick_mission_difficulty(sim);
  sim->scene_generation++;

  ensure_valid_squad_and_camo(sim);

  swat3_weapon_id keep_pri = sim->player.kit.primary_wpn;
  swat3_weapon_id keep_sidearm = sim->player.kit.sidearm;
  memset(&sim->player, 0, sizeof sim->player);
  sim->player.health = 100;
  sim->player.officer_id = sim->squad_slots[0];
  refresh_lead_gear(sim);
  reset_kit(&sim->player.kit, &sim->weapons, keep_pri, keep_sidearm);
  sim->deployment_weapon = sim->player.kit.active_wpn;
  sim->deployment_flashlight = 0;

  if (is_synth) {
    swat3_sa_init(&sim->sa);
    swat3_sa_add_cell(&sim->sa, "entry",
                      (struct swat3_vec3){ -200, -10, -200 },
                      (struct swat3_vec3){  400, 120,  200 }, 0.85f, 22.f, 0.3f);
    sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
    sim->player.yaw_rad = 0.0f;

    /* 2 officers + 1 suspect + 1 hostage (roster-backed) */
    for (int i = 0; i < 2; i++) {
      struct swat3_npc *o = &sim->npcs[sim->nnpcs++];
      memset(o, 0, sizeof *o);
      o->active = 1;
      o->role = SWAT3_ROLE_OFFICER;
      o->state = SWAT3_NPC_IDLE;
      o->friendly = 1u;
      o->primary_wpn = SWAT3_NO_WEAPON;
      o->secondary_wpn = SWAT3_NO_WEAPON;
      apply_officer_npc_roster(sim, o, i == 0 ? "Red 1" : "Blue 1",
                               i == 0 ? "swt_red" : "swt_blue",
                               sim->squad_slots[i == 0 ? 1 : 3]);
      o->pos = (struct swat3_vec3){ -40.f, 0.f, i == 0 ? -24.f : 24.f };
      o->health = 100;
      o->kit = sim->player.kit;
    }
    struct swat3_npc *sus = &sim->npcs[sim->nnpcs++];
    sus->active = 1;
    sus->role = SWAT3_ROLE_SUSPECT;
    sus->state = SWAT3_NPC_IDLE;
    sus->skin_idx = -1;
    snprintf(sus->name, sizeof sus->name, "Martin Brenner");
    sus->pos = (struct swat3_vec3){ 120.f, 0.f, 0.f };
    sus->yaw_rad = 3.1415926f;
    sus->health = 100;
    sus->morale = 0.65f;
    sus->armed = 1;
    sus->primary_wpn = sim->weapons.suspect;
    sus->secondary_wpn = SWAT3_NO_WEAPON;
    sus->primary_ammo = calc_npc_ammo_count(&sim->weapons, sus->primary_wpn, 100);
    sus->inj.armor_id = (uint8_t)sim->ballistics.armor_default;
    sim->score.suspects_total = 1;

    struct swat3_npc *hos = &sim->npcs[sim->nnpcs++];
    hos->active = 1;
    hos->role = SWAT3_ROLE_HOSTAGE;
    hos->state = SWAT3_NPC_IDLE;
    hos->skin_idx = -1;
    hos->friendly = 1u;
    hos->primary_wpn = SWAT3_NO_WEAPON;
    hos->secondary_wpn = SWAT3_NO_WEAPON;
    snprintf(hos->name, sizeof hos->name, "Alice Jenkins");
    hos->pos = (struct swat3_vec3){ 180.f, 0.f, 40.f };
    hos->health = 100;
    hos->morale = 0.20f;
    hos->inj.armor_id = (uint8_t)sim->ballistics.armor_default;
    sim->score.hostages_total = 1;

    snprintf(sim->loaded_map, sizeof sim->loaded_map, "synthetic");
    sim->loaded = 2;
    populate_quick_mission(sim);
    swat3_sim_push_radio(sim, "TOC to 10-David: Entry authorized. Maintain RoE.");
    reset_ai_runtime_state(sim);
    return 0;
  }

  /* Match mission in catalog (infallibly commit staged mission overlay) */
  sim->current_mission = midx;
  snprintf(sim->loaded_map, sizeof sim->loaded_map, "%s", next_map);
  sim->scn = next_scn;
  sim->sub_xfms = staged_xfms;
  swat3_sim_cache_movement_surfaces(sim);
  swat3_ballistics_prepare_scene(sim);
  swat3_roster_commit_staged_mission(&sim->roster, &staged_roster);
  swat3_ballistics_commit_mission_armors(&sim->ballistics, staged_armors,
                                         staged_narmors, staged_armor_sig);
  free(staged_armors);
  refresh_lead_gear(sim);
  sim->loaded = 1;

  sim->sa = *staged_sa;
  sim->sa.scene = &sim->scn;
  sim->required_devices = staged_required_devices | sim->shot_device_mask;
  sim->mission_exit_cell = staged_exit_cell;
  free(staged_sa);

  /* Extract Door entities first (SA-aligned), then SlidingDoor entities */
  for (int pass = 0; pass < 2; pass++) {
    for (uint32_t e = 0; e < sim->scn.nentities && sim->ndoors < SWAT3_MAX_DOORS; e++) {
      const struct swat3_scn_entity *ent = &sim->scn.entities[e];
      const char *cls = swat3_scn_ent_get(ent, "classname");
      int is_slide = (pass == 1);
      if (is_slide ? !sm_ieq(cls, "SlidingDoor") : !sm_ieq(cls, "Door"))
        continue;
      if (ent->model_idx < 1 || (uint32_t)ent->model_idx > sim->scn.nsubmodels)
        continue;
      size_t di = sim->ndoors++;
      struct swat3_door *d = &sim->doors[di];
      memset(d, 0, sizeof *d);
      sim->door_ent_idx[di] = (int32_t)e;
      d->submodel_idx = ent->model_idx - 1;
      parse_v3(swat3_scn_ent_get(ent, "Origin"), &d->hinge);
      if (parse_v3(swat3_scn_ent_get(ent, "Origin2"), &d->latch) != 0)
        d->latch = d->hinge;
      if (!is_slide &&
          (d->latch.x - d->hinge.x) * (d->latch.x - d->hinge.x) +
          (d->latch.z - d->hinge.z) * (d->latch.z - d->hinge.z) < 4.0f) {
        const struct swat3_scn_submodel *sm = &sim->scn.submodels[d->submodel_idx];
        float best_d2 = 0.0f;
        for (uint32_t vi = 0; vi < sm->nverts; vi++) {
          float vx = sm->verts[vi].x - d->hinge.x;
          float vz = sm->verts[vi].z - d->hinge.z;
          float d2 = vx * vx + vz * vz;
          if (d2 > best_d2) {
            best_d2 = d2;
            d->latch.x = sm->verts[vi].x;
            d->latch.y = d->hinge.y;
            d->latch.z = sm->verts[vi].z;
          }
        }
      }
      if (is_slide) {
        d->door_flags |= SWAT3_DOOR_SLIDING;
        d->max_deg = 100.0f;
        const char *cs_s = swat3_scn_ent_get(ent, "CloseSpeed");
        float cs = cs_s ? (float)atof(cs_s) : 110.0f;
        float dist = hypotf(hypotf(d->latch.x - d->hinge.x, d->latch.z - d->hinge.z),
                            d->latch.y - d->hinge.y);
        float step = (dist > 1.0f && cs > 0.0f) ? ((cs / dist) * (100.0f / 30.0f)) : 4.0f;
        d->speed_scale = encode_door_speed(step);
      } else {
        const char *ma = swat3_scn_ent_get(ent, "MaxAngle");
        d->max_deg = ma ? (float)atof(ma) : 110.0f;
        if (fabsf(d->max_deg) < 30.0f)
          d->max_deg = 105.0f;
        const char *cs_s = swat3_scn_ent_get(ent, "CloseSpeed");
        if (cs_s && *cs_s)
          d->speed_scale = encode_door_speed((float)atof(cs_s) / 30.0f);
        if (sm_ieq(swat3_scn_ent_get(ent, "SoundType"), "target")) {
          d->door_flags |= SWAT3_DOOR_TARGET;
          const struct swat3_scn_submodel *sm = &sim->scn.submodels[d->submodel_idx];
          int saw_good = 0, saw_bad = 0;
          for (uint32_t pi = 0; pi < sm->npolys; pi++) {
            const char *tx = sm->polys[pi].tex_name;
            if (sm_icontains(tx, "target_good")) saw_good = 1;
            else if (sm_icontains(tx, "target_bad")) saw_bad = 1;
          }
          const char *tn = swat3_scn_ent_get(ent, "TargetName");
          if (saw_good || (!saw_bad && tn && (tn[0] == 'n' || tn[0] == 'N')))
            d->door_flags |= SWAT3_DOOR_NOSHOOT;
        }
      }
      const char *sf_s = swat3_scn_ent_get(ent, "spawnflags");
      unsigned long sf = sf_s ? strtoul(sf_s, NULL, 10) : 0ul;
      d->spawnflags = (uint16_t)(sf & 0xfffful);
      if (sf & 1ul) {
        d->open_deg = d->max_deg;
        d->target_deg = d->max_deg;
      }
      if (sf & 2ul)
        d->locked = 1;
      const char *th_s = swat3_scn_ent_get(ent, "Thickness");
      float th = th_s ? (float)atof(th_s) : 0.0f;
      if (!isfinite(th) || th < 0.0f) th = 0.0f;
      else if (th > 64.0f) th = 64.0f;
      if (sf & 16ul) {
        d->material = (uint8_t)SWAT3_MAT_GLASS;
        d->thickness_in = th > 0.f ? th : 0.5f;
      } else if (sf & 32ul) {
        d->material = (uint8_t)SWAT3_MAT_SHEET_METAL;
        d->thickness_in = th > 0.f ? th : 1.5f;
      } else {
        d->material = (uint8_t)SWAT3_MAT_WOOD;
        d->thickness_in = th > 0.f ? th : 2.0f;
      }
      sync_door_visual_and_sa(sim, di);
    }
  }

  if (have_sse) {
    size_t n_starts = 0;
    for (size_t b = 0; b < sse_doc.nblocks; b++) {
      if (sse_doc.blocks[b].section == SWAT3_SECTION_SWAT_START &&
          sse_doc.blocks[b].nrows > 0) {
        n_starts = sse_doc.blocks[b].nrows;
        break;
      }
    }
    uint8_t entry_clamped = (n_starts > 0 && entry_idx > 0)
                          ? (uint8_t)((size_t)entry_idx % n_starts) : 0u;
    sim->selected_entry = entry_clamped;
    snprintf(sim->scenario_path, sizeof sim->scenario_path, "%s", sse_vpath);
    spawn_sse_scenario(sim, &sse_doc, entry_clamped, &spawn_rng);
    swat3_fmt_free_mission_text(&sse_doc);
  } else {
    uint8_t entry_clamped = 0u;
    uint8_t want_port = 0u;
    if (sim->nmissions > 0 && midx < sim->nmissions &&
        sim->missions[midx].nentrypoints > 0 &&
        (sim->missions[midx].has_explicit_entrypoints || entry_idx <= 0)) {
      uint8_t ne = sim->missions[midx].nentrypoints;
      entry_clamped = (entry_idx > 0) ? (uint8_t)((unsigned)entry_idx % ne) : 0u;
      want_port = sim->missions[midx].entrypoints[entry_clamped].port;
    } else if (entry_idx > 0) {
      entry_clamped = (uint8_t)((unsigned)entry_idx % SWAT3_MAX_ENTRYPOINTS);
      want_port = entry_clamped;
    }
    sim->selected_entry = entry_clamped;
    place_swat_entry_standard(sim, want_port);
    spawn_standard_chars(sim, &spawn_rng);
  }
  swat3_objectives_bind_arrests(sim, &staged_objectives);
  populate_quick_mission(sim);
  swat3_objectives_bind_arrests(sim, &staged_objectives);
  collect_sim_triggers(sim);
  if (sim->world_entities) {
    swat3_world_entities_collect(sim->world_entities, &sim->scn);
    if (sim->sub_xfms && sim->scn.nsubmodels > 0)
      swat3_world_entities_fill_submodel_xfms(sim->world_entities, sim->sub_xfms,
                                             sim->scn.nsubmodels, 1.0f);
  }
  if (sim->physics_fx) {
    swat3_physics_fx_collect_glass(sim->physics_fx, &sim->scn);
    swat3_physics_fx_collect_props(sim->physics_fx, &sim->scn);
    if (sim->physics_fx->nprops > 0)
      swat3_sim_cache_poly_triangulations(sim);
  }
  if (sim->tac_graph) {
    swat3_tactical_graph_collect(sim->tac_graph, &sim->scn, &sim->sa);
    swat3_tactical_graph_assign_npcs(sim->tac_graph, sim);
  }
  if (sim->text)
    swat3_text_load_mission(sim->text, sim->vfs, raw_map[0] ? raw_map : next_map, allow_loose);
  cache_tutorial_strings(sim);
  run_startup_random_triggers(sim, &spawn_rng);

  const char *entry_radio = NULL;
  int have_worldspawn = 0;
  for (uint32_t e = 0; e < sim->scn.nentities; e++) {
    const struct swat3_scn_entity *entity = &sim->scn.entities[e];
    const char *kind = swat3_scn_ent_get(entity, "classname");
    if (!have_worldspawn && sm_ieq(kind, "worldspawn")) {
      have_worldspawn = 1;
      entry_radio = swat3_scn_ent_get(entity, "EntryRadio");
      sim->evidence_required = sm_ieq(swat3_scn_ent_get(entity, "EvidenceRequired"), "1");
    }
    if (!sm_ieq(kind, "squad_waypoint") || sim->squad_waypoint_count == SWAT3_MAX_SQUAD_WAYPOINTS)
      continue;
    struct swat3_vec3 pos;
    if (parse_v3(swat3_scn_ent_get(entity, "origin"), &pos) ||
        !isfinite(pos.x) || !isfinite(pos.y) || !isfinite(pos.z))
      continue;
    size_t i = sim->squad_waypoint_count++;
    float distance = 0;
    if (i > 0) {
      const struct swat3_squad_waypoint *prev = &sim->squad_waypoints[i - 1];
      distance = prev->distance + hypotf(hypotf(pos.x - prev->pos.x, pos.z - prev->pos.z),
                                        pos.y - prev->pos.y);
    }
    sim->squad_waypoints[i] = (struct swat3_squad_waypoint){pos, distance};
  }
  bind_evidence_requirement(sim, staged_objectives.evidence_objective_required);
  reset_ai_runtime_state(sim);
  swat3_sim_push_radio(sim, entry_radio && *entry_radio ? entry_radio :
                       "TOC to 10-David: High-Risk Warrant active. Proceed.");
  swat3_sim_push_radio(sim, "Red 1: Element stacked and ready on your command.");
  return 0;
}

int swat3_sim_load_mission(struct swat3_sim *sim, const char *map_or_idx)
{
  return load_mission_internal(sim, map_or_idx, NULL, 0, 0, 0u, 0, 0ULL, 0ULL, NULL);
}

int swat3_sim_load_mission_ex(struct swat3_sim *sim, const char *map_or_idx,
                              int entry_idx, uint32_t spawn_seed)
{
  return load_mission_internal(sim, map_or_idx, NULL, entry_idx,
                               spawn_seed != 0u, spawn_seed, 0, 0ULL, 0ULL, NULL);
}

int swat3_sim_load_scenario(struct swat3_sim *sim, const char *sse_vpath_or_name,
                            int entry_idx, uint32_t spawn_seed)
{
  return load_mission_internal(sim, NULL, sse_vpath_or_name, entry_idx,
                               spawn_seed != 0u, spawn_seed, 0, 0ULL, 0ULL, NULL);
}

static int poly_aabb_hit(const struct swat3_vec3 *verts, uint32_t nverts,
                         const uint32_t *indices, uint32_t ncorners,
                         const struct swat3_scn_poly *p, struct swat3_vec3 hp)
{
  if (!verts || !indices || !p || p->num_verts < 3 ||
      p->first_corner > ncorners || p->num_verts > ncorners - p->first_corner)
    return 0;
  float x0 = 1e30f, y0 = 1e30f, z0 = 1e30f;
  float x1 = -1e30f, y1 = -1e30f, z1 = -1e30f;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    uint32_t vi = indices[p->first_corner + k];
    if (vi >= nverts)
      continue;
    struct swat3_vec3 v = verts[vi];
    if (v.x < x0) x0 = v.x;
    if (v.x > x1) x1 = v.x;
    if (v.y < y0) y0 = v.y;
    if (v.y > y1) y1 = v.y;
    if (v.z < z0) z0 = v.z;
    if (v.z > z1) z1 = v.z;
  }
  return hp.x >= x0 - 2.f && hp.x <= x1 + 2.f &&
         hp.y >= y0 - 2.f && hp.y <= y1 + 2.f &&
         hp.z >= z0 - 2.f && hp.z <= z1 + 2.f;
}

static float ray_world_and_doors(const struct swat3_sim *sim,
                                 struct swat3_vec3 eye, struct swat3_vec3 dir,
                                 float limit, int any_closer)
{
  /* Find nearest wall hit first */
  float wall_t = limit;
  const float query_limit = (any_closer && isfinite(limit)) ? nextafterf(limit, INFINITY) : limit;
  if (sim->loaded == 1 && sim->scn.polys && sim->scn.planes &&
      sim->scn.verts && sim->scn.indices) {
    struct swat3_trace_query q;
    swat3_ballistics_query_ray(sim, eye, dir, query_limit, &q);
    const uint32_t count = sim->scn.npolys;
    for (uint32_t i = 0; i < count;) {
      uint32_t end = count;
      if (q.active) {
        if (count - i > SWAT3_TRACE_BLOCK_FACES)
          end = i + SWAT3_TRACE_BLOCK_FACES;
        if (!swat3_ballistics_block_hit(sim, i / SWAT3_TRACE_BLOCK_FACES, &q,
                                        0.01, (double)(any_closer ? query_limit : wall_t), 2.0f)) {
          i = end;
          continue;
        }
      }
      for (; i < end; i++) {
        const struct swat3_scn_poly *p = &sim->scn.polys[i];
        if (p->num_verts < 3 || p->plane_idx >= sim->scn.nplanes || p->alpha < 40u)
          continue;
        const struct swat3_plane *pl = &sim->scn.planes[p->plane_idx];
        float denom = pl->nx * dir.x + pl->ny * dir.y + pl->nz * dir.z;
        if (fabsf(denom) < 1e-4f)
          continue;
        float num = pl->dist - (pl->nx * eye.x + pl->ny * eye.y + pl->nz * eye.z);
        float t = num / denom;
        if (t <= 0.01f || (any_closer ? t > limit : t >= wall_t))
          continue;
        if (sm_nonblocking_poly(p, 1)) continue;
        struct swat3_vec3 hp = {
          eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t
        };
        if (poly_aabb_hit(sim->scn.verts, sim->scn.nverts, sim->scn.indices,
                          sim->scn.ncorners, p, hp)) {
          if (any_closer)
            return t;
          wall_t = t;
        }
      }
    }
  }

  /* Ray vs Door panels (rotated hinge->latch span + closed/sliding submodel geometry) */
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d))
      continue;
    float vx0 = d->latch.x - d->hinge.x;
    float vz0 = d->latch.z - d->hinge.z;
    if (!(d->door_flags & SWAT3_DOOR_SLIDING) && vx0 * vx0 + vz0 * vz0 > 1.0f) {
      float rad = d->open_deg * (3.14159265f / 180.0f);
      float ca = cosf(rad), sa_a = sinf(rad);
      float vx = vx0 * ca - vz0 * sa_a;
      float vz = vx0 * sa_a + vz0 * ca;
      float det = vx * dir.z - vz * dir.x;
      if (fabsf(det) > 1e-4f) {
        float dx0 = d->hinge.x - eye.x;
        float dz0 = d->hinge.z - eye.z;
        float t = (vx * dz0 - vz * dx0) / det;
        float u = (dir.x * dz0 - dir.z * dx0) / det;
        float hy = eye.y + dir.y * t;
        if (t > 0.01f && (any_closer ? t <= limit : t < wall_t) &&
            u >= -0.05f && u <= 1.05f &&
            hy >= d->hinge.y - 4.0f && hy <= d->hinge.y + 88.0f) {
          if (any_closer)
            return t;
          wall_t = t;
        }
      }
    }
    if (sim->loaded == 1 && ((d->door_flags & SWAT3_DOOR_SLIDING) || fabsf(d->open_deg) < 25.0f) &&
        d->submodel_idx >= 0 && (uint32_t)d->submodel_idx < sim->scn.nsubmodels) {
      const struct swat3_scn_submodel *sm = &sim->scn.submodels[d->submodel_idx];
      if (!sm->polys || !sm->planes || !sm->verts || !sm->indices) continue;
      struct swat3_vec3 ofs = swat3_door_offset(d);
      struct swat3_vec3 rel_eye = { eye.x - ofs.x, eye.y - ofs.y, eye.z - ofs.z };
      for (uint32_t i = 0; i < sm->npolys; i++) {
        const struct swat3_scn_poly *p = &sm->polys[i];
        if (p->num_verts < 3 || p->plane_idx >= sm->nplanes || p->alpha < 40u)
          continue;
        const struct swat3_plane *pl = &sm->planes[p->plane_idx];
        float denom = pl->nx * dir.x + pl->ny * dir.y + pl->nz * dir.z;
        if (fabsf(denom) < 1e-4f)
          continue;
        float num = pl->dist - (pl->nx * rel_eye.x + pl->ny * rel_eye.y + pl->nz * rel_eye.z);
        float t = num / denom;
        if (t <= 0.01f || (any_closer ? t > limit : t >= wall_t))
          continue;
        if (sm_nonblocking_poly(p, 1)) continue;
        struct swat3_vec3 hp = {
          rel_eye.x + dir.x * t, rel_eye.y + dir.y * t, rel_eye.z + dir.z * t
        };
        if (poly_aabb_hit(sm->verts, sm->nverts, sm->indices, sm->ncorners, p, hp)) {
          if (any_closer)
            return t;
          wall_t = t;
        }
      }
    }
  }

  return any_closer ? -1.0f : wall_t;
}

static int ray_npcs(const struct swat3_sim *sim, struct swat3_vec3 eye,
                    struct swat3_vec3 dir, float limit, float *out_dist)
{
  /* Ray vs NPC cylinder (radius 18.5", top 70" standing / 46" kneeling) */
  int best_idx = -1;
  float best_t = limit;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    float ox = n->pos.x - eye.x, oz = n->pos.z - eye.z;
    float h_dot = ox * dir.x + oz * dir.z;
    float d2 = dir.x * dir.x + dir.z * dir.z;
    if (d2 < 1e-5f || h_dot <= 0.f)
      continue;
    float t = h_dot / d2;
    if (t >= best_t)
      continue;
    struct swat3_vec3 hp = {
      eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t
    };
    float rx = hp.x - n->pos.x, rz = hp.z - n->pos.z;
    float rad = 18.5f;
    float top = (n->state == SWAT3_NPC_SURRENDERING || n->state == SWAT3_NPC_CUFFED)
                ? (n->pos.y + 46.0f) : (n->pos.y + 70.0f);
    if (rx * rx + rz * rz <= rad * rad &&
        hp.y >= n->pos.y - 4.0f && hp.y <= top) {
      best_t = t;
      best_idx = (int)i;
    }
  }

  *out_dist = best_t;
  return best_idx;
}

int swat3_sim_raycast_pose(const struct swat3_sim *sim,
                           struct swat3_vec3 eye, float yaw_rad, float pitch_rad,
                           float max_dist, int *out_npc_idx, float *out_dist)
{
  if (out_npc_idx) *out_npc_idx = -1;
  if (out_dist) *out_dist = max_dist;
  if (!sim)
    return 0;

  float cp = cosf(pitch_rad), sp = sinf(pitch_rad);
  struct swat3_vec3 dir = { cosf(yaw_rad) * cp, sp, sinf(yaw_rad) * cp };

  float wall_t = ray_world_and_doors(sim, eye, dir, max_dist, 0);
  float best_t;
  int best_idx = ray_npcs(sim, eye, dir, wall_t, &best_t);

  if (out_dist) *out_dist = best_t;
  if (best_idx >= 0) {
    if (out_npc_idx) *out_npc_idx = best_idx;
    return 1;
  }
  return 0;
}

int swat3_sim_raycast_npc_pose(const struct swat3_sim *sim,
                           struct swat3_vec3 eye, float yaw_rad, float pitch_rad,
                           float max_dist, int *out_npc_idx, float *out_dist)
{
  if (out_npc_idx) *out_npc_idx = -1;
  if (out_dist) *out_dist = max_dist;
  if (!sim)
    return 0;

  float cp = cosf(pitch_rad), sp = sinf(pitch_rad);
  struct swat3_vec3 dir = { cosf(yaw_rad) * cp, sp, sinf(yaw_rad) * cp };

  float best_t;
  int best_idx = ray_npcs(sim, eye, dir, max_dist, &best_t);
  if (best_idx < 0 || ray_world_and_doors(sim, eye, dir, best_t, 1) >= 0.0f)
    return 0;

  if (out_npc_idx) *out_npc_idx = best_idx;
  if (out_dist) *out_dist = best_t;
  return 1;
}

void swat3_sim_shout_compliance(struct swat3_sim *sim)
{
  if (!sim)
    return;
  swat3_sim_push_radio(sim, "10-David: LAPD SWAT! Drop your weapon! Hands up!");
  swat3_ai_notify_event(sim, SWAT3_SA_SHOUT, sim->player.pos);
}

void swat3_sim_deploy_flashbang(struct swat3_sim *sim)
{
  if (!sim || sim->player.kit.flashbangs <= 0)
    return;
  sim->player.kit.flashbangs--;
  sim->player.kit.util_counts[SWAT3_UTIL_FLASHBANG] =
    (uint8_t)sim->player.kit.flashbangs;
  struct swat3_vec3 eye = {
    sim->player.pos.x,
    sim->player.pos.y + (sim->player.crouched ? 38.0f : 60.0f),
    sim->player.pos.z
  };
  float deploy_dist = 110.0f;
  (void)swat3_sim_raycast_pose(sim, eye, sim->player.yaw_rad, 0.0f,
                               110.0f, NULL, &deploy_dist);
  if (deploy_dist < 110.0f)
    deploy_dist = (deploy_dist > 8.0f) ? (deploy_dist - 8.0f)
                                       : fmaxf(0.0f, deploy_dist * 0.5f);
  struct swat3_vec3 b_orig = {
    sim->player.pos.x,
    sim->player.pos.y + 24.0f,
    sim->player.pos.z
  };
  struct swat3_vec3 bpos = {
    sim->player.pos.x + cosf(sim->player.yaw_rad) * deploy_dist,
    sim->player.pos.y + 24.0f,
    sim->player.pos.z + sinf(sim->player.yaw_rad) * deploy_dist
  };
  bpos = swat3_items_clamp_los(sim, b_orig, bpos);
  swat3_sim_push_radio(sim, "10-David: Deploying Flashbang - clear the threshold!");
  swat3_items_detonate_flashbang(sim, bpos);
}

/* Simulation + presentation evaluation of the same trigger raycast. */
static void notify_trigger_ray(struct swat3_sim *sim,struct swat3_vec3 eye,
                                float yaw,float pitch,float limit,unsigned cause)
{
  if(sim->loaded!=1)return;
  float origin[3]={eye.x,eye.y,eye.z};
  float cp=cosf(pitch),dir[3]={cosf(yaw)*cp,sinf(pitch),sinf(yaw)*cp};
  int nearest=-1;float distance=limit;
  int sim_nearest=-1;float sim_distance=limit;
  for (size_t ti = 0; ti < sim->nsim_triggers && ti < SWAT3_MAX_SIM_TRIGGERS; ti++) {
    const struct swat3_sim_trigger_def *t = &sim->sim_triggers[ti];
    if (!(t->spawnflags & cause) || (sim->trig_state[ti] & SWAT3_TRIG_STATE_MASK) != 0u)
      continue;
    const struct swat3_scn_entity *e = &sim->scn.entities[t->entity];
    if (e->model_idx <= 0 || (uint32_t)e->model_idx > sim->scn.nsubmodels)
      continue;
    const struct swat3_scn_submodel *m = &sim->scn.submodels[e->model_idx - 1];
    float low[3] = {m->bmin.x, m->bmin.y, m->bmin.z};
    float high[3] = {m->bmax.x, m->bmax.y, m->bmax.z};
    float enter = 0.0f, leave = sim_distance;
    int intersects = 1;
    for (int axis = 0; axis < 3; axis++) {
      if (!isfinite(low[axis]) || !isfinite(high[axis]) || low[axis] > high[axis]) {
        intersects = 0; break;
      }
      if (fabsf(dir[axis]) < 1e-6f) {
        if (origin[axis] < low[axis] || origin[axis] > high[axis]) { intersects = 0; break; }
      } else {
        float a = (low[axis] - origin[axis]) / dir[axis];
        float b = (high[axis] - origin[axis]) / dir[axis];
        if (a > b) { float swap = a; a = b; b = swap; }
        enter = fmaxf(enter, a); leave = fminf(leave, b);
        if (enter > leave) { intersects = 0; break; }
      }
    }
    if (intersects && (sim_nearest < 0 || enter < sim_distance)) {
      sim_nearest = (int)ti;
      sim_distance = enter;
    }
  }
  if (sim_nearest >= 0)
    sim_activate_trigger(sim, (size_t)sim_nearest, cause, 0);

  if (!sim->scene_sink)
    return;
  for(uint32_t i=0;i<sim->scn.nentities;i++) {
    const struct swat3_scn_entity *e=&sim->scn.entities[i];
    const char *cls=swat3_scn_ent_get(e,"classname"),*flags=swat3_scn_ent_get(e,"spawnflags");
    if ((!sm_ieq(cls, "Trigger") && !sm_ieq(cls, "Trigger_Device") &&
         !sm_ieq(cls, "Trigger_Switch")) || !flags ||
       e->model_idx<=0||(uint32_t)e->model_idx>sim->scn.nsubmodels)continue;
    char *end;unsigned long bits=strtoul(flags,&end,10);
    while(*end==' '||*end=='\t')end++;
    if(end==flags||*end||*flags=='-'||bits>0x7fffffffUL||!(bits&cause))continue;
    const struct swat3_scn_submodel *m=&sim->scn.submodels[e->model_idx-1];
    float low[3]={m->bmin.x,m->bmin.y,m->bmin.z},high[3]={m->bmax.x,m->bmax.y,m->bmax.z};
    float enter=0,leave=distance;int intersects=1;
    for(int axis=0;axis<3;axis++) {
      if(!isfinite(low[axis])||!isfinite(high[axis])||low[axis]>high[axis]){intersects=0;break;}
      if(fabsf(dir[axis])<1e-6f) {
        if(origin[axis]<low[axis]||origin[axis]>high[axis]){intersects=0;break;}
      } else {
        float a=(low[axis]-origin[axis])/dir[axis],b=(high[axis]-origin[axis])/dir[axis];
        if(a>b){float swap=a;a=b;b=swap;}
        enter=fmaxf(enter,a);leave=fminf(leave,b);
        if(enter>leave){intersects=0;break;}
      }
    }
    if(intersects&&(nearest<0||enter<distance)) {
      if(sim->scene_ready&&!sim->scene_ready(sim->scene_ctx,i,cause,sim->tick))continue;
      nearest=(int)i;distance=enter;
    }
  }
  if(nearest>=0)sim->scene_sink(sim->scene_ctx,(uint32_t)nearest,cause);
}

struct swat3_vec3 swat3_sim_officer_eye(const struct swat3_npc *officer)
{
  struct swat3_vec3 eye = officer->pos;
  eye.y += officer->crouched ? 38.f : 58.f;
  if (officer->lean != 0.f) {
    eye.x += sinf(officer->yaw_rad) * officer->lean * 12.f;
    eye.z -= cosf(officer->yaw_rad) * officer->lean * 12.f;
  }
  return eye;
}

static void notify_trigger_use(struct swat3_sim *sim, struct swat3_vec3 pos, float yaw, float pitch)
{
  if (!sim || sim->loaded != 1)
    return;
  float distance = 125.f;
  (void)swat3_sim_raycast_pose(sim,pos,yaw,pitch,distance,NULL,&distance);
  notify_trigger_ray(sim,pos,yaw,pitch,distance,16);
}

int swat3_sim_can_reach(const struct swat3_sim *sim, struct swat3_vec3 from,
                        struct swat3_vec3 to, float range)
{
  const float dx = to.x - from.x, dz = to.z - from.z;
  if (dx * dx + dz * dz > range * range || fabsf(to.y - from.y) > 32.0f)
    return 0;
  if (sim->loaded != 1)
    return 1;
  from.y += 32.0f;
  to.y += 32.0f;
  return swat3_sa_segment_clear(&sim->sa, &sim->scn, from, to);
}

int swat3_sim_officer_slot_of_npc(const struct swat3_sim *sim, size_t npc_idx)
{
  if (!sim || npc_idx >= sim->nnpcs)
    return -1;
  const struct swat3_npc *n = &sim->npcs[npc_idx];
  if (n->role != SWAT3_ROLE_OFFICER)
    return -1;
  if (n->officer_id >= 1 && n->officer_id < SWAT3_ROSTER_COUNT) {
    for (int s = 1; s < 5; s++) {
      if (sim->squad_slots[s] == n->officer_id)
        return s;
    }
  }
  if (strncmp(n->name, "Red 1", 5) == 0)  return 1;
  if (strncmp(n->name, "Red 2", 5) == 0)  return 2;
  if (strncmp(n->name, "Blue 1", 6) == 0) return 3;
  if (strncmp(n->name, "Blue 2", 6) == 0) return 4;
  int ord = 0;
  for (size_t i = 0; i < npc_idx; i++) {
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      ord++;
  }
  if (ord == 1 && sim->loaded == 2)
    return 3;
  int slot = ord + 1;
  return (slot > 9) ? 9 : slot;
}

int swat3_sim_officer_elem_role(const struct swat3_sim *sim, int officer_slot)
{
  if (!sim || officer_slot < 0 || officer_slot > 9)
    return -1;
  if (officer_slot <= 4)
    return officer_slot;
  return 1 + ((officer_slot - 1) & 3);
}

static int officer_slot_living(const struct swat3_sim *sim, int slot)
{
  if (!sim || slot < 0 || slot > 9)
    return 0;
  if (sim->officer_down_mask & (1u << slot))
    return 0;
  if (slot == 0)
    return sim->player.health > 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_OFFICER)
      continue;
    if (swat3_sim_officer_slot_of_npc(sim, i) == slot)
      return n->health > 0 && n->state != SWAT3_NPC_INCAPACITATED;
  }
  return 0;
}

static void count_living_officers(const struct swat3_sim *sim, int *lead_alive,
                                  int *red_alive, int *blue_alive)
{
  int l = officer_slot_living(sim, 0) ? 1 : 0;
  int r = 0, b = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_OFFICER ||
        n->health <= 0 || n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    int slot = swat3_sim_officer_slot_of_npc(sim, i);
    if (slot < 1 || slot > 9 || (sim->officer_down_mask & (1u << slot)))
      continue;
    int role = swat3_sim_officer_elem_role(sim, slot);
    if (role == 1 || role == 2)
      r++;
    else if (role == 3 || role == 4)
      b++;
  }
  *lead_alive = l;
  *red_alive = r;
  *blue_alive = b;
}

static const char *pick_down_speaker_noun(const struct swat3_sim *sim, int target_role)
{
  int lead_alive = 0, red_alive = 0, blue_alive = 0;
  count_living_officers(sim, &lead_alive, &red_alive, &blue_alive);
  if (target_role == 0) {
    if (red_alive >= 2) return "RED_TEAM2";
    if (red_alive == 1) return "RED_TEAM1";
    if (blue_alive >= 2) return "BLUE_TEAM2";
    if (blue_alive == 1) return "BLUE_TEAM1";
    return NULL;
  }
  if (target_role == 1 || target_role == 2) {
    if (red_alive >= 2) return "RED_TEAM2";
    if (red_alive == 1) return "RED_TEAM1";
    if (lead_alive) return "PLAYER";
    if (blue_alive >= 2) return "BLUE_TEAM2";
    if (blue_alive == 1) return "BLUE_TEAM1";
    return NULL;
  }
  if (blue_alive >= 2) return "BLUE_TEAM2";
  if (blue_alive == 1) return "BLUE_TEAM1";
  if (lead_alive) return "PLAYER";
  if (red_alive >= 2) return "RED_TEAM2";
  if (red_alive == 1) return "RED_TEAM1";
  return NULL;
}

void swat3_sim_note_officer_ff(struct swat3_sim *sim, int target_slot, struct swat3_vec3 pos)
{
  if (!sim || target_slot < 0 || target_slot > 9)
    return;
  const uint16_t bit = (uint16_t)(1u << target_slot);
  if (sim->officer_ff_mask & bit)
    return;
  sim->officer_ff_mask |= bit;
  const int role = swat3_sim_officer_elem_role(sim, target_slot);
  if (target_slot == 0)
    push_radio_text_only(sim, "TOC: Cease fire! Friendly fire on Element Lead!");
  else if (role == 1 || role == 2)
    push_radio_text_only(sim, "TOC: Cease fire! Friendly fire on Red Team!");
  else
    push_radio_text_only(sim, "TOC: Cease fire! Friendly fire on Blue Team!");

  int lead_alive = 0, red_alive = 0, blue_alive = 0;
  count_living_officers(sim, &lead_alive, &red_alive, &blue_alive);
  const char *noun = NULL;
  if (role == 1 || role == 2) {
    if (red_alive > 0) noun = "RED_TEAM";
    else if (lead_alive + blue_alive > 0) noun = "ELEMENT";
  } else if (role == 3 || role == 4) {
    if (blue_alive > 0) noun = "BLUE_TEAM";
    else if (lead_alive + red_alive > 0) noun = "ELEMENT";
  } else if (red_alive + blue_alive > 0) {
    noun = "ELEMENT";
  }
  if (noun) {
    char cue[64];
    snprintf(cue, sizeof cue, "@DLG:%s:SHOT_OFFICER:RESPECT", noun);
    swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, pos, -1, cue);
  }
}

void swat3_sim_note_officer_injured(struct swat3_sim *sim, int target_slot, struct swat3_vec3 pos)
{
  if (!sim || target_slot < 0 || target_slot > 9)
    return;
  const uint16_t bit = (uint16_t)(1u << target_slot);
  if ((sim->officer_injured_mask | sim->officer_down_mask) & bit)
    return;
  if (!officer_slot_living(sim, target_slot))
    return;
  const int role = swat3_sim_officer_elem_role(sim, target_slot);
  if (role < 0)
    return;
  sim->officer_injured_mask |= bit;
  static const char *const k_shot_log[5] = {
    "10-David: Lead injured!",
    "Red 1: Officer hit!",
    "Red 2: Officer hit!",
    "Blue 1: Officer hit!",
    "Blue 2: Officer hit!"
  };
  push_radio_text_only(sim, k_shot_log[role]);
  char cue[64];
  if (role == 0) {
    unsigned idx = 1u + (unsigned)((sim->tick + (uint64_t)target_slot) % 3u);
    snprintf(cue, sizeof cue, "@DLG:PLAYER:SHOT:RANDOM_%u", idx);
  } else if (role == 1 || role == 2) {
    snprintf(cue, sizeof cue, "@DLG:RED_TEAM:SHOT:RED_%d", role);
  } else {
    snprintf(cue, sizeof cue, "@DLG:BLUE_TEAM:SHOT:BLUE_%d", role - 2);
  }
  swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, pos, -1, cue);
}

void swat3_sim_note_officer_down(struct swat3_sim *sim, int target_slot, struct swat3_vec3 pos)
{
  if (!sim || target_slot < 0 || target_slot > 9)
    return;
  const uint16_t bit = (uint16_t)(1u << target_slot);
  if (sim->officer_down_mask & bit)
    return;
  sim->officer_down_mask |= bit;
  push_radio_text_only(sim, target_slot == 0
                            ? "TOC: 10-David is down! Officer needs evac!"
                            : "10-David to TOC: Officer down, needs evac!");
  const int role = swat3_sim_officer_elem_role(sim, target_slot);
  if (role < 0)
    return;
  const char *noun = pick_down_speaker_noun(sim, role);
  if (noun) {
    char cue[64];
    snprintf(cue, sizeof cue, "@DLG:%s:OFFICER_DOWN:*", noun);
    swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, pos, -1, cue);
  }
}

int swat3_sim_evacuate_downed_officer(struct swat3_sim *sim, int reporter_slot,
                                      struct swat3_npc *downed,
                                      struct swat3_officer_report *report)
{
  if (!sim || !downed || downed < sim->npcs || downed >= sim->npcs + sim->nnpcs)
    return 0;
  if (!downed->active || downed->role != SWAT3_ROLE_OFFICER ||
      downed->state != SWAT3_NPC_INCAPACITATED || downed->reported_toc)
    return 0;
  const int target_slot = swat3_sim_officer_slot_of_npc(sim, (size_t)(downed - sim->npcs));
  downed->reported_toc = 1;
  sim->score.toc_reports++;
  if (report)
    report->custody++;
  if (target_slot >= 0 && target_slot <= 9)
    sim->officer_evac_mask |= (uint16_t)(1u << target_slot);
  push_radio_text_only(sim, "10-David to TOC: Downed officer ready for evac.");
  const int rep_role = swat3_sim_officer_elem_role(sim, reporter_slot);
  const char *noun = (rep_role == 1 || rep_role == 2) ? "RED_TEAM"
                   : (rep_role == 3 || rep_role == 4) ? "BLUE_TEAM" : "PLAYER";
  char cue[64];
  snprintf(cue, sizeof cue, "@DLG:%s:OFFICER_EVAC:*", noun);
  swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, downed->pos, -1, cue);
  return 1;
}

unsigned swat3_sim_officers_evacuated(const struct swat3_sim *sim)
{
  if (!sim)
    return 0u;
  unsigned npc_evac = 0u;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (n->active && n->role == SWAT3_ROLE_OFFICER &&
        n->state == SWAT3_NPC_INCAPACITATED && n->reported_toc)
      npc_evac++;
  }
  unsigned mask_evac = 0u;
  for (unsigned b = 0; b < 10u; b++)
    mask_evac += (sim->officer_evac_mask >> b) & 1u;
  return npc_evac > mask_evac ? npc_evac : mask_evac;
}

void swat3_sim_restrain_contact(struct swat3_sim *sim, struct swat3_npc *contact,
                                 struct swat3_officer_report *report)
{
  if (contact->state != SWAT3_NPC_SURRENDERING)
    return;
  contact->state = SWAT3_NPC_CUFFED;
  contact->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
  contact->ai_target_p1 = 0u;
  contact->ai_timer = 0u;
  contact->crouched = 0u;
  if (contact->role == SWAT3_ROLE_SUSPECT &&
      (contact->primary_wpn != SWAT3_NO_WEAPON || contact->secondary_wpn != SWAT3_NO_WEAPON ||
       contact->armed))
    swat3_sim_drop_npc_weapons(sim, contact);
  contact->reported_toc = 1;
  sim->score.toc_reports++;
  report->custody++;
  swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, contact->pos, -1, "cuff");
  swat3_sim_emit_npc_voice(sim, contact, SWAT3_VO_RESTRAINED);
  if (swat3_mp_is_adversarial(sim) && contact >= sim->npcs &&
      contact < sim->npcs + sim->nnpcs) {
    int owner_slot = 0;
    if (report != &sim->player.report) {
      for (size_t k = 0; k < sim->nnpcs; k++) {
        if (report == &sim->npcs[k].report) {
          int s = swat3_mp_npc_slot(sim, (int)k);
          if (s >= 0)
            owner_slot = s;
          break;
        }
      }
    }
    swat3_mp_on_restrain(sim, owner_slot, (int)(contact - sim->npcs));
  }
}

void swat3_sim_secure_drop(struct swat3_sim *sim, struct swat3_dropped_evidence *drop,
                           struct swat3_officer_report *report)
{
  if (drop->secured)
    return;
  drop->secured = 1;
  sim->score.evidence_secured++;
  report->evidence++;
}

static int secure_nearby_evidence(struct swat3_sim *sim, struct swat3_vec3 actor,
                                    struct swat3_officer_report *report)
{
  for (size_t i = 0; i < sim->ndrops; i++) {
    struct swat3_dropped_evidence *drop = &sim->drops[i];
    if (drop->active && !drop->secured && swat3_sim_can_reach(sim, actor, drop->pos, 88.f)) {
      swat3_sim_secure_drop(sim, drop, report);
      swat3_sim_push_radio(sim, "10-David to TOC: Weapon secured for evidence.");
      return 1;
    }
  }
  return 0;
}

void swat3_sim_use_interact(struct swat3_sim *sim)
{
  if (!sim)
    return;
  struct swat3_vec3 eye = sim->player.pos;
  eye.y += sim->player.crouched ? 38.f : 60.f;
  notify_trigger_use(sim, eye, sim->player.yaw_rad, sim->player.pitch_rad);
  /* 1. Restrain nearby surrendering suspect/hostage or report incapacitated contact */
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER)
      continue;
    if (n->state == SWAT3_NPC_SURRENDERING &&
        swat3_sim_can_reach(sim, sim->player.pos, n->pos, 92.f)) {
      swat3_sim_restrain_contact(sim, n, &sim->player.report);
      swat3_sim_push_radio(sim, "10-David to TOC: Subject cuffed and ready for evac.");
      return;
    }
    if (n->state == SWAT3_NPC_INCAPACITATED && !n->reported_toc &&
        swat3_sim_can_reach(sim, sim->player.pos, n->pos, 92.f)) {
      n->reported_toc = 1;
      sim->score.toc_reports++;
      sim->player.report.custody++;
      swat3_sim_push_radio(sim, swat3_role_is_noncombatant(n->role)
                                ? "10-David to TOC: Injured civilian, need EMT."
                                : "10-David to TOC: Suspect down, standing by for trailers.");
      return;
    }
  }
  /* 2. Evacuate nearby incapacitated officer */
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_OFFICER ||
        n->state != SWAT3_NPC_INCAPACITATED || n->reported_toc)
      continue;
    if (swat3_sim_can_reach(sim, sim->player.pos, n->pos, 92.f)) {
      (void)swat3_sim_evacuate_downed_officer(sim, 0, n, &sim->player.report);
      return;
    }
  }
  /* 3. Secure nearby dropped weapon evidence */
  if (secure_nearby_evidence(sim, sim->player.pos, &sim->player.report))
    return;
  /* 3. Toggle nearest Door within 120 inches */
  int best_d = -1;
  float best_dist2 = 125.f * 125.f;
  for (size_t i = 0; i < sim->ndoors; i++) {
    if (swat3_door_is_trigger_only(&sim->doors[i]))
      continue;
    struct swat3_vec3 mid = swat3_door_midpoint(sim, &sim->doors[i]);
    float dx = mid.x - sim->player.pos.x, dz = mid.z - sim->player.pos.z;
    float dy = fabsf(mid.y - sim->player.pos.y);
    float d2 = dx * dx + dz * dz;
    if (dy < 72.f && d2 < best_dist2) {
      best_dist2 = d2;
      best_d = (int)i;
    }
  }
  if (best_d >= 0) {
    struct swat3_door *d = &sim->doors[best_d];
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, d);
    if ((d->locked || (d->door_flags & SWAT3_DOOR_WEDGED)) && fabsf(d->target_deg) < 5.0f) {
      swat3_sim_emit_sound(sim, SWAT3_SA_DOOR, dmid, -1, "@DOOR:cantopen");
      swat3_sim_push_radio(sim, (d->door_flags & SWAT3_DOOR_WEDGED)
                                ? "10-David: Door is wedged - use Toolkit or C2."
                                : "10-David: Door is locked - use Toolkit or C2.");
      return;
    }
    int closing = fabsf(d->target_deg) >= 5.0f;
    d->target_deg = closing ? 0.0f : d->max_deg;
    swat3_ai_notify_event(sim, SWAT3_SA_DOOR, dmid);
    if (closing)
      swat3_sim_emit_sound(sim, SWAT3_SA_DOOR, dmid, -1, "@DOOR:close");
  }
}

void swat3_sim_issue_command(struct swat3_sim *sim, enum swat3_elem_cmd cmd)
{
  if (!sim || cmd < 0 || cmd >= SWAT3_CMD_COUNT)
    return;
  sim->active_cmd = cmd;
  sim->cmd_state.elem_order = 0u;
  sim->cmd_state.team_order[0] = 0u;
  sim->cmd_state.team_order[1] = 0u;
  sim->cmd_state.team_flags[0] = 0u;
  sim->cmd_state.team_flags[1] = 0u;
  sim->cmd_state.team_door_idx[0] = -1;
  sim->cmd_state.team_door_idx[1] = -1;
  sim->swat4.team_cmd[0] = 0u;
  sim->swat4.team_cmd[1] = 0u;
  sim->swat4.hold_cmd[0] = 0u;
  sim->command_generation++;
  /* Round the direction once at simulation precision for lockstep. */
  const double heading = sim->player.yaw_rad;
  sim->cmd_target.x = sim->player.pos.x + (float)cos(heading) * 165.0f;
  sim->cmd_target.y = sim->player.pos.y;
  sim->cmd_target.z = sim->player.pos.z + (float)sin(heading) * 165.0f;

  switch (cmd) {
  case SWAT3_CMD_FALL_IN:
    swat3_sim_push_radio(sim, "10-David: Element, fall in on me.");
    break;
  case SWAT3_CMD_MOVE_CLEAR:
    swat3_sim_push_radio(sim, "10-David: Element, move and clear!");
    break;
  case SWAT3_CMD_OPEN_CLEAR:
    swat3_sim_push_radio(sim, "10-David: Element, open and clear!");
    break;
  case SWAT3_CMD_BANG_CLEAR:
    swat3_sim_push_radio(sim, "10-David: Element, bang and clear!");
    break;
  case SWAT3_CMD_COVER_HOLD:
    swat3_sim_push_radio(sim, "10-David: Element, hold and cover this sector.");
    break;
  case SWAT3_CMD_RESTRAIN_SECURE:
    swat3_sim_push_radio(sim, "10-David: Element, restrain and secure all contacts.");
    break;
  default:
    break;
  }
}

void swat4_sim_issue_team_command(struct swat3_sim *sim,
                                  enum swat4_elem_team team,
                                  enum swat3_elem_cmd cmd,
                                  int queued_zulu)
{
  if (!sim || cmd < 0 || cmd >= SWAT3_CMD_COUNT ||
      (unsigned)team > SWAT4_TEAM_BLUE)
    return;
  const double heading = sim->player.yaw_rad;
  float tx = sim->player.pos.x + (float)cos(heading) * 165.0f;
  float tz = sim->player.pos.z + (float)sin(heading) * 165.0f;
  uint8_t enc = (uint8_t)(cmd + 1);
  sim->command_generation++;

  if (queued_zulu) {
    sim->swat4.hold_cmd[team] = enc;
    sim->swat4.hold_target_xz[0] = clamp_i16_coord(tx);
    sim->swat4.hold_target_xz[1] = clamp_i16_coord(tz);
    swat3_sim_push_radio(sim, team == SWAT4_TEAM_RED
                              ? "10-David: Red Team, hold on Zulu go-code."
                              : team == SWAT4_TEAM_BLUE
                              ? "10-David: Blue Team, hold on Zulu go-code."
                              : "10-David: Element, hold on Zulu go-code.");
    return;
  }

  if (team == SWAT4_TEAM_GOLD) {
    swat3_sim_issue_command(sim, cmd);
    return;
  }
  int tidx = (team == SWAT4_TEAM_RED) ? 0 : 1;
  sim->cmd_state.team_order[tidx] = 0u;
  sim->cmd_state.team_flags[tidx] = 0u;
  sim->cmd_state.team_door_idx[tidx] = -1;
  sim->swat4.team_cmd[tidx] = enc;
  sim->swat4.hold_cmd[1 + tidx] = 0u;
  sim->swat4.team_target_xz[tidx][0] = clamp_i16_coord(tx);
  sim->swat4.team_target_xz[tidx][1] = clamp_i16_coord(tz);
  swat3_sim_push_radio(sim, tidx == 0
                            ? "10-David: Red Team, execute command!"
                            : "10-David: Blue Team, execute command!");
}

static int find_aimed_door(const struct swat3_sim *sim, struct swat3_vec3 pos,
                           float yaw_rad, float max_dist)
{
  if (!sim || sim->ndoors == 0)
    return -1;
  const double hdg = yaw_rad;
  const float fx = (float)cos(hdg), fz = (float)sin(hdg);
  int best_cone = -1, best_near = -1;
  float best_cone_d2 = max_dist * max_dist;
  float best_near_d2 = 120.0f * 120.0f;
  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *d = &sim->doors[i];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d))
      continue;
    if (fabsf(d->hinge.y - pos.y) >= 96.0f)
      continue;
    struct swat3_vec3 mid = swat3_door_midpoint(sim, d);
    float dx = mid.x - pos.x, dz = mid.z - pos.z;
    float d2 = dx * dx + dz * dz;
    if (d2 < best_near_d2) {
      best_near_d2 = d2;
      best_near = (int)i;
    }
    if (d2 <= best_cone_d2) {
      float dist = sqrtf(d2);
      if (dist <= 4.0f || (dx * fx + dz * fz) / dist >= 0.35f) {
        best_cone_d2 = d2;
        best_cone = (int)i;
      }
    }
  }
  return best_cone >= 0 ? best_cone : best_near;
}

static enum swat3_elem_cmd map_order_to_elem_cmd(enum swat3_tac_order order)
{
  switch (order) {
  case SWAT3_ORDER_FALL_IN:         return SWAT3_CMD_FALL_IN;
  case SWAT3_ORDER_MOVE_CLEAR:      return SWAT3_CMD_MOVE_CLEAR;
  case SWAT3_ORDER_STACK:
  case SWAT3_ORDER_TRY_DOOR:
  case SWAT3_ORDER_PICK_LOCK:
  case SWAT3_ORDER_MIRROR:
  case SWAT3_ORDER_OPEN_CLEAR:
  case SWAT3_ORDER_GAS_CLEAR:
  case SWAT3_ORDER_BREACH_CLEAR:
  case SWAT3_ORDER_BREACH_GAS:
  case SWAT3_ORDER_DEPLOY_GAS:
  case SWAT3_ORDER_DEPLOY_C2:
  case SWAT3_ORDER_DEPLOY_CHEM:
  case SWAT3_ORDER_DEPLOY_SLUG:     return SWAT3_CMD_OPEN_CLEAR;
  case SWAT3_ORDER_BANG_CLEAR:
  case SWAT3_ORDER_BREACH_BANG:
  case SWAT3_ORDER_DEPLOY_BANG:     return SWAT3_CMD_BANG_CLEAR;
  case SWAT3_ORDER_COVER_HOLD:      return SWAT3_CMD_COVER_HOLD;
  case SWAT3_ORDER_RESTRAIN_SECURE:
  case SWAT3_ORDER_DISABLE:         return SWAT3_CMD_RESTRAIN_SECURE;
  default:                          return SWAT3_CMD_FALL_IN;
  }
}

const char *swat3_tac_order_name(enum swat3_tac_order order)
{
  static const char *const names[SWAT3_ORDER_COUNT] = {
    [SWAT3_ORDER_NONE]            = "Standby",
    [SWAT3_ORDER_FALL_IN]         = "Fall In",
    [SWAT3_ORDER_MOVE_CLEAR]      = "Move & Clear",
    [SWAT3_ORDER_STACK]           = "Stack Up",
    [SWAT3_ORDER_TRY_DOOR]        = "Check Door",
    [SWAT3_ORDER_PICK_LOCK]       = "Pick Lock",
    [SWAT3_ORDER_MIRROR]          = "Mirror Door",
    [SWAT3_ORDER_OPEN_CLEAR]      = "Open & Clear",
    [SWAT3_ORDER_BANG_CLEAR]      = "Bang & Clear",
    [SWAT3_ORDER_GAS_CLEAR]       = "Gas & Clear",
    [SWAT3_ORDER_BREACH_CLEAR]    = "Breach & Clear",
    [SWAT3_ORDER_BREACH_BANG]     = "Breach Bang & Clear",
    [SWAT3_ORDER_BREACH_GAS]      = "Breach Gas & Clear",
    [SWAT3_ORDER_COVER_HOLD]      = "Cover & Hold",
    [SWAT3_ORDER_RESTRAIN_SECURE] = "Restrain & Secure",
    [SWAT3_ORDER_DISABLE]         = "Disable Device",
    [SWAT3_ORDER_DEPLOY_BANG]     = "Deploy Flashbang",
    [SWAT3_ORDER_DEPLOY_GAS]      = "Deploy CS Gas",
    [SWAT3_ORDER_DEPLOY_C2]       = "Deploy C2",
    [SWAT3_ORDER_DEPLOY_CHEM]     = "Deploy Chemlite",
    [SWAT3_ORDER_DEPLOY_SLUG]     = "Shotgun Breach"
  };
  return ((unsigned)order < (unsigned)SWAT3_ORDER_COUNT && names[order])
         ? names[order] : "Standby";
}

void swat3_sim_issue_tactical_order(struct swat3_sim *sim,
                                    enum swat3_tac_team team,
                                    enum swat3_tac_order order)
{
  if (!sim || (unsigned)team > (unsigned)SWAT3_TEAM_ELEMENT ||
      order <= SWAT3_ORDER_NONE || order >= SWAT3_ORDER_COUNT)
    return;

  const double heading = sim->player.yaw_rad;
  const float tx = sim->player.pos.x + (float)cos(heading) * 165.0f;
  const float tz = sim->player.pos.z + (float)sin(heading) * 165.0f;
  const int16_t ix = clamp_i16_coord(tx);
  const int16_t iz = clamp_i16_coord(tz);
  const int16_t door_idx = (int16_t)find_aimed_door(sim, sim->player.pos,
                                                    sim->player.yaw_rad, 320.0f);
  sim->command_generation++;

  if (team == SWAT3_TEAM_ELEMENT) {
    sim->active_cmd = map_order_to_elem_cmd(order);
    sim->cmd_target = (struct swat3_vec3){ tx, sim->player.pos.y, tz };
    sim->cmd_state.elem_order = (uint8_t)order;
    sim->cmd_state.team_order[0] = 0u;
    sim->cmd_state.team_order[1] = 0u;
    sim->cmd_state.team_flags[0] = 0u;
    sim->cmd_state.team_flags[1] = 0u;
    sim->cmd_state.team_door_idx[0] = door_idx;
    sim->cmd_state.team_door_idx[1] = door_idx;
    sim->cmd_state.team_target_xz[0][0] = ix;
    sim->cmd_state.team_target_xz[0][1] = iz;
    sim->cmd_state.team_target_xz[1][0] = ix;
    sim->cmd_state.team_target_xz[1][1] = iz;
    sim->swat4.team_target_xz[0][0] = ix;
    sim->swat4.team_target_xz[0][1] = iz;
    sim->swat4.team_target_xz[1][0] = ix;
    sim->swat4.team_target_xz[1][1] = iz;
    sim->swat4.team_cmd[0] = 0u;
    sim->swat4.team_cmd[1] = 0u;
    sim->swat4.hold_cmd[0] = 0u;
  } else {
    int tidx = (team == SWAT3_TEAM_RED) ? 0 : 1;
    sim->cmd_state.team_order[tidx] = (uint8_t)order;
    sim->cmd_state.team_flags[tidx] = 0u;
    sim->cmd_state.team_door_idx[tidx] = door_idx;
    sim->cmd_state.team_target_xz[tidx][0] = ix;
    sim->cmd_state.team_target_xz[tidx][1] = iz;
    sim->swat4.team_target_xz[tidx][0] = ix;
    sim->swat4.team_target_xz[tidx][1] = iz;
    sim->swat4.team_cmd[tidx] = 0u;
    sim->swat4.hold_cmd[1 + tidx] = 0u;
  }

  const char *tname = (team == SWAT3_TEAM_RED) ? "Red Team"
                    : (team == SWAT3_TEAM_BLUE) ? "Blue Team" : "Element";
  char line[96];
  snprintf(line, sizeof line, "10-David: %s, %s!", tname, swat3_tac_order_name(order));
  swat3_sim_push_radio(sim, line);
}

void swat3_sim_set_subordinate_mode(struct swat3_sim *sim, int enabled)
{
  if (!sim)
    return;
  sim->cmd_state.player_subordinate = (uint8_t)(enabled != 0);
  sim->cmd_state.ai_lead_order = (uint8_t)(enabled ? SWAT3_ORDER_FALL_IN : SWAT3_ORDER_NONE);
  sim->cmd_state.ai_lead_timer = enabled ? 15u : 0u;
  sim->cmd_state.ai_lead_door_idx = -1;
  sim->cmd_state.sub_response = (uint8_t)SWAT3_SUB_RESP_NONE;
  if (enabled)
    swat3_sim_push_radio(sim, "10-David (AI Lead): Element, fall in and standby.");
}

void swat3_sim_subordinate_respond(struct swat3_sim *sim, enum swat3_sub_response resp)
{
  if (!sim || resp <= SWAT3_SUB_RESP_NONE || resp >= SWAT3_SUB_RESP_COUNT)
    return;
  sim->cmd_state.sub_response = (uint8_t)resp;
  sim->cmd_state.ai_lead_timer = 1u;
  sim->command_generation++;
  switch (resp) {
  case SWAT3_SUB_RESP_IN_POSITION:
    swat3_sim_push_radio(sim, "Officer: In position at threshold.");
    break;
  case SWAT3_SUB_RESP_COMPLETE:
    swat3_sim_push_radio(sim, "Officer: Order complete, standing by.");
    break;
  case SWAT3_SUB_RESP_ABORT:
    swat3_sim_push_radio(sim, "Officer: Negative, cannot execute!");
    break;
  case SWAT3_SUB_RESP_DOOR_LOCKED:
    swat3_sim_push_radio(sim, "Officer: Door is locked!");
    break;
  case SWAT3_SUB_RESP_DOOR_OPEN:
    swat3_sim_push_radio(sim, "Officer: Door is unlocked.");
    break;
  case SWAT3_SUB_RESP_ENTER_YES:
    swat3_sim_push_radio(sim, "Officer: Roger, moving to clear!");
    break;
  case SWAT3_SUB_RESP_ENTER_NO:
    swat3_sim_push_radio(sim, "Officer: Holding threshold.");
    break;
  default:
    break;
  }
}

void swat3_sim_set_difficulty(struct swat3_sim *sim, int difficulty)
{
  if (!sim)
    return;
  if (difficulty < 0) difficulty = 0;
  else if (difficulty > 3) difficulty = 3;
  sim->quick_mission_saved_difficulty = 0u;
  sim->swat4.flags = (uint8_t)((sim->swat4.flags & ~0x0Bu) | SWAT3_SIM_DIFF_SET |
                               (uint8_t)difficulty);
}

int swat3_sim_get_difficulty(const struct swat3_sim *sim)
{
  if (!sim)
    return 1;
  if (sim->swat4.flags & SWAT3_SIM_DIFF_SET)
    return (int)(sim->swat4.flags & 3u);
  return 1;
}

int swat3_sim_difficulty_active(const struct swat3_sim *sim)
{
  return sim && (sim->swat4.flags & SWAT3_SIM_DIFF_SET) != 0u;
}

static int report_toc_cmd(struct swat3_sim *sim, const char *sent_cmd)
{
  int reported = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->reported_toc) continue;
    if ((n->state == SWAT3_NPC_INCAPACITATED || n->state == SWAT3_NPC_CUFFED) &&
        swat3_sim_can_reach(sim, sim->player.pos, n->pos, 160.0f)) {
      n->reported_toc = 1;
      sim->score.toc_reports++;
      sim->player.report.custody++;
      reported = 1;
      break;
    }
  }
  if (sm_ieq(sent_cmd, "Cleared"))
    swat3_sim_push_radio(sim, "10-David to TOC: Area clear.");
  else if (sm_ieq(sent_cmd, "Compromised"))
    swat3_sim_push_radio(sim, "10-David to TOC: Compromised! Suspects alerted.");
  else if (sm_ieq(sent_cmd, "Down"))
    swat3_sim_push_radio(sim, "10-David to TOC: Contact down, need EMT.");
  else if (sm_ieq(sent_cmd, "Evacuate"))
    swat3_sim_push_radio(sim, "10-David to TOC: Subject ready for evacuation.");
  else if (sm_ieq(sent_cmd, "Neutralized"))
    swat3_sim_push_radio(sim, "10-David to TOC: Threat neutralized.");
  else if (sm_ieq(sent_cmd, "Contact"))
    swat3_sim_push_radio(sim, "10-David to TOC: Contact in custody.");
  else if (sm_ieq(sent_cmd, "Complete"))
    swat3_sim_push_radio(sim, "10-David to TOC: Objectives complete.");
  else
    swat3_sim_push_radio(sim, reported ? "10-David to TOC: Situation logged."
                                       : "10-David to TOC: Copy, standing by.");
  return 1;
}

int swat3_sim_exec_menu_row(struct swat3_sim *sim,
                            const struct swat3_hud_menu_row *row,
                            uint8_t selected_team)
{
  if (!sim || !row)
    return 0;
  const uint8_t eff_team = (row->team_sel <= 2u) ? row->team_sel
                         : (selected_team <= 2u ? selected_team : 2u);
  char cue[96];
  if (swat3_hud_menu_format_cue(row, eff_team, (uint8_t)sim->roe_mode, cue, sizeof cue))
    swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, sim->player.pos, -1, cue);

  if (sm_ieq(row->sent_cmd, "Compliance")) {
    swat3_sim_shout_compliance(sim);
    return 1;
  }
  if (sm_ieq(row->sent_cmd, "Cleared") || sm_ieq(row->sent_cmd, "Compromised") ||
      sm_ieq(row->sent_cmd, "Report") || sm_ieq(row->sent_cmd, "Down") ||
      sm_ieq(row->sent_cmd, "Evacuate") || sm_ieq(row->sent_cmd, "Neutralized") ||
      sm_ieq(row->sent_cmd, "Contact") || sm_ieq(row->sent_cmd, "Complete"))
    return report_toc_cmd(sim, row->sent_cmd);

  enum swat3_tac_order ord = swat3_hud_sent_cmd_to_order(row->sent_cmd);
  if (ord != SWAT3_ORDER_NONE) {
    swat3_sim_issue_tactical_order(sim, (enum swat3_tac_team)eff_team, ord);
    return 1;
  }
  enum swat3_sub_response sr = swat3_hud_sent_cmd_to_sub_response(row->sent_cmd);
  if (sr != SWAT3_SUB_RESP_NONE) {
    swat3_sim_subordinate_respond(sim, sr);
    return 1;
  }
  return (sm_ieq(row->sent_cmd, "All") || sm_ieq(row->sent_cmd, "Red") ||
          sm_ieq(row->sent_cmd, "Blue") || sm_ieq(row->sent_cmd, "Leader") ||
          sm_ieq(row->sent_cmd, "Team")) ? 1 : 0;
}

int swat4_sim_execute_go_code(struct swat3_sim *sim)
{
  if (!sim)
    return 0;
  int fired = 0;
  if (sim->swat4.hold_cmd[0] >= 1u && sim->swat4.hold_cmd[0] <= (uint8_t)SWAT3_CMD_COUNT) {
    sim->active_cmd = (enum swat3_elem_cmd)(sim->swat4.hold_cmd[0] - 1u);
    sim->cmd_target.x = (float)sim->swat4.hold_target_xz[0];
    sim->cmd_target.y = sim->player.pos.y;
    sim->cmd_target.z = (float)sim->swat4.hold_target_xz[1];
    sim->cmd_state.team_flags[0] = 0u;
    sim->cmd_state.team_flags[1] = 0u;
    sim->swat4.hold_cmd[0] = 0u;
    sim->swat4.team_cmd[0] = sim->swat4.team_cmd[1] = 0u;
    fired++;
  }
  for (int t = 0; t < 2; t++) {
    uint8_t hc = sim->swat4.hold_cmd[1 + t];
    if (hc >= 1u && hc <= (uint8_t)SWAT3_CMD_COUNT) {
      sim->cmd_state.team_flags[t] = 0u;
      sim->swat4.team_cmd[t] = hc;
      sim->swat4.team_target_xz[t][0] = sim->swat4.hold_target_xz[0];
      sim->swat4.team_target_xz[t][1] = sim->swat4.hold_target_xz[1];
      sim->swat4.hold_cmd[1 + t] = 0u;
      fired++;
    }
  }
  if (fired > 0) {
    sim->command_generation++;
    swat3_sim_push_radio(sim, "10-David: Zulu! Execute go-code!");
  }
  return fired;
}

int swat4_sim_configure_sniper(struct swat3_sim *sim, struct swat3_vec3 pos)
{
  return swat4_sim_configure_sniper_slot(sim, 0, pos, atan2f(-pos.z, -pos.x),
                                         atan2f(-pos.y, hypotf(pos.x, pos.z)));
}

int swat4_sim_configure_sniper_slot(struct swat3_sim *sim, int slot,
                                    struct swat3_vec3 pos, float yaw_rad, float pitch_rad)
{
  if (!sim || slot < 0 || slot >= 2)
    return -1;
  sim->snipers[slot] = (struct swat4_sniper_slot){
    .pos = pos, .yaw_rad = yaw_rad, .pitch_rad = pitch_rad,
    .zoom = 6.0f, .sighted_idx = -1, .active = 1u
  };
  if (slot == 0) {
    sim->sniper_pos = pos;
    sim->sniper_sighted_idx = -1;
    sim->swat4.sniper_state = (uint8_t)((sim->swat4.sniper_state & ~2u) | 1u);
  }
  return 0;
}

void swat4_sim_sniper_aim(struct swat3_sim *sim, int slot, float dyaw, float dpitch)
{
  if (!sim || slot < 0 || slot >= 2 || !sim->snipers[slot].active)
    return;
  struct swat4_sniper_slot *sniper = &sim->snipers[slot];
  sniper->yaw_rad += dyaw;
  sniper->pitch_rad = fmaxf(-1.2f, fminf(1.2f, sniper->pitch_rad + dpitch));
}

void swat4_sim_sniper_cycle_zoom(struct swat3_sim *sim, int slot)
{
  if (!sim || slot < 0 || slot >= 2 || !sim->snipers[slot].active)
    return;
  struct swat4_sniper_slot *sniper = &sim->snipers[slot];
  sniper->zoom = sniper->zoom == 2.0f ? 6.0f : sniper->zoom == 6.0f ? 12.0f : 2.0f;
}

int swat4_sim_sniper_fire_manual(struct swat3_sim *sim, int slot)
{
  if (!sim || slot < 0 || slot >= 2 || !sim->snipers[slot].active)
    return -1;

  const struct swat4_sniper_slot *sniper = &sim->snipers[slot];
  const float cp = cosf(sniper->pitch_rad);
  const struct swat3_vec3 dir = {
    cosf(sniper->yaw_rad) * cp, sinf(sniper->pitch_rad), sinf(sniper->yaw_rad) * cp
  };
  if (sim->physics_fx)
    swat3_physics_fx_emit_muzzle_smoke(sim->physics_fx, sniper->pos, dir);
  char report[32];
  snprintf(report, sizeof report, "Sierra %d: Shot fired!", slot + 1);
  swat3_sim_push_radio(sim, report);

  int hit;
  float dist;
  if (!swat3_sim_raycast_pose(sim, sniper->pos, sniper->yaw_rad, sniper->pitch_rad,
                              2400.0f, &hit, &dist))
    return -1;

  const struct swat3_vec3 hit_pos = {
    sniper->pos.x + dir.x * dist,
    sniper->pos.y + dir.y * dist,
    sniper->pos.z + dir.z * dist
  };
  const struct swat3_vec3 normal = { -dir.x, -dir.y, -dir.z };
  int ammo_idx = swat3_ballistics_find_ammo(&sim->ballistics, "swat4_308_sniper");
  if (ammo_idx < 0)
    ammo_idx = 0;
  /* The hit resolver handles player-side RoE and incapacitation ragdolls. */
  swat3_ballistics_apply_hit(sim, -1, hit, ammo_idx, SWAT3_ZONE_CHEST,
                             dist, 1.0f, hit_pos, normal);
  swat3_sim_compute_score(sim);
  return hit;
}

static int sniper_overwatch_target(const struct swat3_sim *sim, int slot,
                                   struct swat3_vec3 pos)
{
  static struct sniper_los_entry {
    uintptr_t sim, polys;
    uint64_t generation, door_sig;
    uint32_t npolys, pos[3], tgt[3];
    uint32_t blocker_poly;
    int ndoors, clear;
    uint8_t doors[SWAT3_SA_MAX_DOORS];
  } cache[2][SWAT3_MAX_NPCS];
  const int ndoors = sim->sa.nscene_doors;
  const int cacheable = sim->loaded == 1 && slot >= 0 && slot < 2 &&
      ndoors >= 0 && ndoors <= SWAT3_SA_MAX_DOORS &&
      (!sim->scn.submodels || sim->sa.scene == &sim->scn);
  uint64_t door_sig = UINT64_C(14695981039346656037);
  uint8_t doors[SWAT3_SA_MAX_DOORS] = {0};
  uint32_t pos_bits[3];
  if (cacheable) {
    for (unsigned shift = 0; shift < 32; shift += 8)
      door_sig = sim_mix_u32(door_sig, ((uint32_t)ndoors >> shift) & UINT32_C(0xff));
    for (int d = 0; d < ndoors; d++) {
      const uint8_t tracked = sim->sa.door_tracked[d];
      const uint8_t closed = sim->sa.door_open[d] < 0.25f;
      door_sig = sim_mix_u32(door_sig, tracked);
      door_sig = sim_mix_u32(door_sig, closed);
      doors[d] = (uint8_t)((tracked != 0) * 2 + closed);
    }
    memcpy(&pos_bits[0], &pos.x, sizeof pos_bits[0]);
    memcpy(&pos_bits[1], &pos.y, sizeof pos_bits[1]);
    memcpy(&pos_bits[2], &pos.z, sizeof pos_bits[2]);
  }
  int best = -1;
  float best_d2 = 1e12f;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_SUSPECT || n->friendly ||
        n->state == SWAT3_NPC_INCAPACITATED || n->state == SWAT3_NPC_CUFFED ||
        n->state == SWAT3_NPC_SURRENDERING)
      continue;
    struct swat3_vec3 tgt = { n->pos.x, n->pos.y + 50.0f, n->pos.z };
    float dx = tgt.x - pos.x;
    float dy = tgt.y - pos.y;
    float dz = tgt.z - pos.z;
    float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 >= best_d2) continue;
    if (sim->loaded == 1) {
      int clear;
      if (cacheable && i < SWAT3_MAX_NPCS) {
        struct sniper_los_entry *entry = &cache[slot][i];
        const int same_scene =
            entry->sim == (uintptr_t)sim && entry->generation == sim->scene_generation &&
            entry->polys == (uintptr_t)sim->scn.polys && entry->npolys == sim->scn.npolys;
        uint32_t tgt_bits[3];
        memcpy(&tgt_bits[0], &tgt.x, sizeof tgt_bits[0]);
        memcpy(&tgt_bits[1], &tgt.y, sizeof tgt_bits[1]);
        memcpy(&tgt_bits[2], &tgt.z, sizeof tgt_bits[2]);
        if (same_scene && entry->door_sig == door_sig && entry->ndoors == ndoors &&
            memcmp(entry->doors, doors, (size_t)ndoors) == 0 &&
            memcmp(entry->pos, pos_bits, sizeof pos_bits) == 0 &&
            memcmp(entry->tgt, tgt_bits, sizeof tgt_bits) == 0) {
          clear = entry->clear;
        } else {
          uint32_t hint = same_scene ? entry->blocker_poly : UINT32_MAX;
          clear = swat3_sa_segment_clear_hint(&sim->sa, &sim->scn, pos, tgt, &hint);
          entry->blocker_poly = hint;
          entry->sim = (uintptr_t)sim;
          entry->generation = sim->scene_generation;
          entry->polys = (uintptr_t)sim->scn.polys;
          entry->npolys = sim->scn.npolys;
          entry->door_sig = door_sig;
          entry->ndoors = ndoors;
          entry->clear = clear;
          memcpy(entry->doors, doors, (size_t)ndoors);
          memcpy(entry->pos, pos_bits, sizeof pos_bits);
          memcpy(entry->tgt, tgt_bits, sizeof tgt_bits);
        }
      } else {
        clear = swat3_sa_segment_clear(&sim->sa, &sim->scn, pos, tgt);
      }
      if (!clear)
        continue;
    }
    best_d2 = d2;
    best = (int)i;
  }
  return best;
}

static void step_sniper_overwatch(struct swat3_sim *sim)
{
  if (!(sim->swat4.flags & SWAT4_SIM_ACTIVE))
    return;
  for (int slot = 0; slot < 2; slot++) {
    struct swat4_sniper_slot *sniper = &sim->snipers[slot];
    if (!sniper->active)
      continue;
    int was_sighted = slot == 0 ? (sim->swat4.sniper_state & 2u) != 0u
                                : sniper->sighted_idx >= 0;
    sniper->sighted_idx = sniper_overwatch_target(sim, slot, sniper->pos);
    if (slot == 0) {
      sim->sniper_sighted_idx = sniper->sighted_idx;
      sim->swat4.sniper_state = sniper->sighted_idx >= 0 ? 3u : 1u;
    }
    if (!was_sighted && sniper->sighted_idx >= 0)
      swat3_sim_push_radio(sim, slot == 0 ? "Sierra 1 to 10-David: Suspect in sight."
                                          : "Sierra 2 to 10-David: Suspect in sight.");
  }
}

int swat4_sim_sniper_engage(struct swat3_sim *sim)
{
  if (!sim || !(sim->swat4.flags & SWAT4_SIM_ACTIVE))
    return -1;
  if ((sim->swat4.sniper_state & 1u) && sim->sniper_sighted_idx < 0)
    step_sniper_overwatch(sim);
  if ((sim->swat4.sniper_state & 3u) != 3u ||
      sim->sniper_sighted_idx < 0 || (size_t)sim->sniper_sighted_idx >= sim->nnpcs)
    return -1;
  struct swat3_npc *tgt = &sim->npcs[sim->sniper_sighted_idx];
  if (!tgt->active || tgt->state == SWAT3_NPC_INCAPACITATED)
    return -1;
  int ammo_idx = swat3_ballistics_find_ammo(&sim->ballistics, "swat4_308_sniper");
  if (ammo_idx < 0) ammo_idx = 0;
  struct swat3_vec3 hit_p = { tgt->pos.x, tgt->pos.y + 48.0f, tgt->pos.z };
  float dx = hit_p.x - sim->sniper_pos.x;
  float dy = hit_p.y - sim->sniper_pos.y;
  float dz = hit_p.z - sim->sniper_pos.z;
  float dist = sqrtf(dx * dx + dy * dy + dz * dz);
  struct swat3_vec3 nrm = dist > 1e-3f
      ? (struct swat3_vec3){ -dx / dist, -dy / dist, -dz / dist }
      : (struct swat3_vec3){ 0.0f, 1.0f, 0.0f };
  swat3_ballistics_apply_hit(sim, -1, sim->sniper_sighted_idx, ammo_idx,
                             SWAT3_ZONE_CHEST, dist, 1.0f, hit_p, nrm);
  swat3_sim_push_radio(sim, "Sierra 1: Shot out.");
  if (tgt->state == SWAT3_NPC_INCAPACITATED || tgt->state == SWAT3_NPC_SURRENDERING) {
    sim->snipers[0].sighted_idx = -1;
    sim->sniper_sighted_idx = -1;
    sim->swat4.sniper_state &= (uint8_t)~2u;
  }
  swat3_sim_compute_score(sim);
  return 0;
}

static int sim_has_named_target(const struct swat3_sim *sim, const char *name)
{
  if (!sim || !name || !*name)
    return 0;
  for (size_t di = 0; di < sim->ndoors; di++) {
    int ent_i = sim->door_ent_idx[di];
    if (ent_i < 0 || (uint32_t)ent_i >= sim->scn.nentities)
      continue;
    const char *tn = swat3_scn_ent_get(&sim->scn.entities[ent_i], "TargetName");
    if (tn && sm_ieq(tn, name))
      return 1;
  }
  for (size_t ti = 0; ti < sim->nsim_triggers && ti < SWAT3_MAX_SIM_TRIGGERS; ti++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[sim->sim_triggers[ti].entity];
    const char *tn = swat3_scn_ent_get(ent, "TargetName");
    if (tn && sm_ieq(tn, name))
      return 1;
  }
  if (sim->loaded == 1) {
    for (uint32_t e = 0; e < sim->scn.nentities; e++) {
      const struct swat3_scn_entity *ent = &sim->scn.entities[e];
      if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "info_commandgroup"))
        continue;
      const char *tn = swat3_scn_ent_get(ent, "TargetName");
      if (tn && sm_ieq(tn, name))
        return 1;
    }
  }
  return 0;
}

static int find_door_by_target_name(const struct swat3_sim *sim, const char *name)
{
  if (!sim || !name || !*name)
    return -1;
  for (size_t di = 0; di < sim->ndoors; di++) {
    int ent_i = sim->door_ent_idx[di];
    if (ent_i < 0 || (uint32_t)ent_i >= sim->scn.nentities)
      continue;
    const char *tn = swat3_scn_ent_get(&sim->scn.entities[ent_i], "TargetName");
    if (tn && sm_ieq(tn, name))
      return (int)di;
  }
  return -1;
}

static int find_entity_point_by_target(const struct swat3_sim *sim, const char *name,
                                       struct swat3_vec3 *out)
{
  if (!sim || sim->loaded != 1 || !name || !*name || !out)
    return 0;
  for (uint32_t e = 0; e < sim->scn.nentities; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    const char *tn = swat3_scn_ent_get(ent, "TargetName");
    if (!tn || !sm_ieq(tn, name))
      continue;
    struct swat3_vec3 org = {0};
    if (parse_v3(swat3_scn_ent_get(ent, "Origin"), &org) == 0) {
      org.y = find_spawn_floor_y(sim, org.x, org.y, org.z, -24.f);
      *out = org;
      return 1;
    }
    if (ent->model_idx >= 1 && (uint32_t)ent->model_idx <= sim->scn.nsubmodels) {
      const struct swat3_scn_submodel *sm = &sim->scn.submodels[ent->model_idx - 1];
      *out = (struct swat3_vec3){
        0.5f * (sm->bmin.x + sm->bmax.x),
        sm->bmin.y,
        0.5f * (sm->bmin.z + sm->bmax.z)
      };
      return 1;
    }
  }
  return 0;
}

static int find_movescript_actor(struct swat3_sim *sim, const char *target,
                                 struct swat3_kit **out_kit)
{
  if (!sim || !target || !*target)
    return -2;
  if (sm_ieq(target, "player") || sm_ieq(target, "lead")) {
    *out_kit = &sim->player.kit;
    return -1;
  }
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active)
      continue;
    if (sm_ieq(n->char_id, target) || sm_ieq(n->name, target)) {
      *out_kit = &n->kit;
      return (int)i;
    }
  }
  return -2;
}

static int parse_util_name(const char *s, enum swat3_util_id *out)
{
  if (!s || !*s)
    return 0;
  if (sm_ieq(s, "semtex") || sm_ieq(s, "c2")) { *out = SWAT3_UTIL_SEMTEX; return 1; }
  if (sm_ieq(s, "flashbang")) { *out = SWAT3_UTIL_FLASHBANG; return 1; }
  if (sm_ieq(s, "csgas")) { *out = SWAT3_UTIL_CSGAS; return 1; }
  if (sm_ieq(s, "chemlite") || sm_ieq(s, "lightstick")) { *out = SWAT3_UTIL_CHEMLITE; return 1; }
  if (sm_ieq(s, "toolkit")) { *out = SWAT3_UTIL_TOOLKIT; return 1; }
  if (sm_ieq(s, "cuffs") || sm_ieq(s, "handcuffs")) { *out = SWAT3_UTIL_HANDCUFFS; return 1; }
  if (sm_ieq(s, "optiwand")) { *out = SWAT3_UTIL_OPTIWAND; return 1; }
  return 0;
}

static void select_weapon(const struct swat3_weapon_catalog *weapons, struct swat3_kit *kit,
                          swat3_weapon_id wpn);

int swat3_sim_exec_movescript_step(struct swat3_sim *sim, const char *target,
                                   const char *verb, const char *arg1,
                                   const char *arg2, float wait_sec,
                                   int16_t *out_move_actor,
                                   struct swat3_vec3 *out_move_goal,
                                   uint32_t *out_move_ticks, uint32_t tick_hz)
{
  if (out_move_actor) *out_move_actor = -2;
  if (out_move_ticks) *out_move_ticks = 0u;
  if (!sim || !target || !*target || !verb || !*verb)
    return 0;
  if (tick_hz == 0u)
    tick_hz = 30u;

  struct swat3_kit *kit = NULL;
  int actor_idx = find_movescript_actor(sim, target, &kit);
  if (actor_idx >= -1 && kit) {
    if (sm_ieq(verb, "setitem") || sm_ieq(verb, "transitem")) {
      enum swat3_util_id uid;
      if (arg1 && sm_ieq(arg1, "none")) {
        kit->optiwand_active = 0u;
      } else if (parse_util_name(arg1, &uid)) {
        kit->active_util = (uint8_t)uid;
        kit->optiwand_active = 0u;
        if (kit->util_counts[uid] == 0u)
          kit->util_counts[uid] = 1u;
      } else if (arg1 && *arg1) {
        swat3_weapon_id wid = swat3_weapon_find(&sim->weapons, arg1);
        if (wid != SWAT3_NO_WEAPON)
          select_weapon(&sim->weapons, kit, wid);
      }
      return 1;
    }
    if (sm_ieq(verb, "MoveTo")) {
      struct swat3_vec3 goal = {0};
      if (!find_entity_point_by_target(sim, arg1, &goal))
        return 0;
      if (out_move_actor) *out_move_actor = (int16_t)actor_idx;
      if (out_move_goal) *out_move_goal = goal;
      if (out_move_ticks) {
        uint32_t t = (wait_sec > 0.f) ? (uint32_t)ceilf(wait_sec * (float)tick_hz) : 1u;
        *out_move_ticks = t ? t : 1u;
      }
      return 1;
    }
    if (sm_ieq(verb, "useitem")) {
      const char *tname = (arg2 && *arg2) ? arg2 : arg1;
      int di = find_door_by_target_name(sim, tname);
      if (di >= 0) {
        struct swat3_door *d = &sim->doors[di];
        if (kit->active_util == SWAT3_UTIL_SEMTEX &&
            !swat3_door_is_trigger_only(d) && !(d->door_flags & SWAT3_DOOR_SLIDING)) {
          if (!d->c2_planted) {
            if (kit->util_counts[SWAT3_UTIL_SEMTEX] > 0u)
              kit->util_counts[SWAT3_UTIL_SEMTEX]--;
            d->c2_planted = 1u;
          } else {
            d->c2_planted = 0u;
            d->locked = 0u;
            d->breached = 1u;
            d->target_deg = d->max_deg;
            sync_door_visual_and_sa(sim, (size_t)di);
            swat3_ai_notify_event(sim, SWAT3_SA_BREACH_C2, swat3_door_midpoint(sim, d));
          }
          return 1;
        }
        if (kit->active_util == SWAT3_UTIL_TOOLKIT) {
          d->locked = 0u;
          return 1;
        }
        if (kit->active_util == SWAT3_UTIL_OPTIWAND) {
          kit->optiwand_active = 1u;
          return 1;
        }
      }
      if (sim_has_named_target(sim, tname)) {
        sim_apply_named_verb(sim, tname, strlen(tname), NULL, 0u, 16u, 0);
        return 1;
      }
      return 0;
    }
    if (sm_ieq(verb, "usegeneric")) {
      const char *tname = (arg1 && *arg1) ? arg1 : target;
      if (!sim_has_named_target(sim, tname))
        return 0;
      sim_apply_named_verb(sim, tname, strlen(tname), "toggle", 6u, 16u, 0);
      return 1;
    }
    return 0;
  }

  if (sim_has_named_target(sim, target)) {
    sim_apply_named_verb(sim, target, strlen(target), verb, strlen(verb), 0u, 0);
    return 1;
  }
  return 0;
}

void swat3_sim_toggle_flashlight(struct swat3_sim *sim)
{
  if (!sim)
    return;
  sim->player.flashlight_on = !sim->player.flashlight_on;
}

static void select_weapon(const struct swat3_weapon_catalog *weapons, struct swat3_kit *kit,
                          swat3_weapon_id wpn)
{
  if (wpn == kit->active_wpn || !swat3_weapon_get(weapons, wpn))
    return;
  kit->active_wpn = wpn;
  kit->ammo_slot = 0;
  kit->zoomed = 0;
  kit->reload_ticks = 0;
  kit->burst_left = 0;
  kit->muzzle_flash_ticks = 0;
  kit->recoil = 0.f;
}

void swat3_sim_select_weapon(struct swat3_sim *sim, swat3_weapon_id wpn)
{
  if (sim)
    select_weapon(&sim->weapons, &sim->player.kit, wpn);
}

void swat3_sim_set_deployment_view(struct swat3_sim *sim, swat3_weapon_id wpn, int flashlight)
{
  if (!sim)
    return;
  swat3_sim_select_weapon(sim, wpn);
  sim->player.flashlight_on = !!flashlight;
  sim->deployment_weapon = sim->player.kit.active_wpn;
  sim->deployment_flashlight = sim->player.flashlight_on;
}

int swat3_sim_restart_mission(struct swat3_sim *sim, uint32_t spawn_seed)
{
  if (!sim || !sim->loaded || !sim->loaded_map[0])
    return -1;

  const enum swat3_roe_mode old_roe = sim->roe_mode;
  const swat3_weapon_id weapon = sim->deployment_weapon;
  const int flashlight = sim->deployment_flashlight;
  char source[sizeof sim->scenario_path];
  const int scenario = sim->scenario_path[0] != 0;
  snprintf(source, sizeof source, "%s", scenario ? sim->scenario_path : sim->loaded_map);

  sim->roe_mode = sim->deployment_roe;
  const uint32_t seed = spawn_seed ? spawn_seed : sim->spawn_seed;
  const int entry = (int)sim->selected_entry;
  const int result = scenario ? swat3_sim_load_scenario(sim, source, entry, seed)
                              : swat3_sim_load_mission_ex(sim, source, entry, seed);
  if (result != 0) {
    sim->roe_mode = old_roe;
    return result;
  }

  swat3_sim_set_deployment_view(sim, weapon, flashlight);
  return 0;
}

void swat3_sim_abort_mission(struct swat3_sim *sim)
{
  if (!sim || !sim->loaded)
    return;
  sim->mission_aborted = 1u;
  push_radio_text_only(sim, "10-David to TOC: Aborting mission.");
  swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, sim->player.pos, -1, "@DLG:RED_TEAM:ABORT:ALL");
  swat3_sim_compute_score(sim);
}

static void emit_kit_sfx(struct swat3_sim *sim, const struct swat3_kit *kit,
                         struct swat3_vec3 pos, int sfx_ev)
{
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, kit->active_wpn);
  if (!gun || sfx_ev <= 0)
    return;
  char key[64];
  if (sfx_ev == 1) {
    if (gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS)
      snprintf(key, sizeof key, "%s", sm_ieq(gun->key, "1187") ? "Load_1187" : "Magin_Benelli");
    else
      snprintf(key, sizeof key, "MagOut_%.50s", gun->key);
    swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, pos, kit->active_wpn, key);
  } else if (sfx_ev == 2) {
    if (gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS)
      snprintf(key, sizeof key, "Rack_%.50s", gun->key);
    else
      snprintf(key, sizeof key, "MagIn_%.50s", gun->key);
    swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, pos, kit->active_wpn, key);
  } else if (sfx_ev == 3) {
    const char *dry = gun->dry[0] ? gun->dry
                    : (gun->gun_class == SWAT3_GUN_PISTOL ? "NoAmmo_Pistol"
                     : (gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS ? "NoAmmo_Shotgun"
                      : "NoAmmo_Rifle"));
    swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, pos, kit->active_wpn, dry);
    if (kit->reserve_ammo[kit->ammo_slot][kit->active_wpn] == 0u)
      swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, pos, -1, "@DLG:ELEMENT:NO_AMMO:*");
  }
}

/* Returns the weapon only on ticks that discharged a round. */
static const struct swat3_weapon *step_kit(const struct swat3_sim *sim,
                                           struct swat3_kit *kit, uint32_t pressed, uint32_t actions,
                                           uint8_t arm_injury, float *pitch_kick, int *out_sfx_ev)
{
  const struct swat3_weapon_catalog *weapons = &sim->weapons;
  *pitch_kick = 0.f;
  if (out_sfx_ev)
    *out_sfx_ev = 0;
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_SWAP_WEAPON)) {
    swat3_weapon_id next = kit->active_wpn == kit->sidearm ? kit->primary_wpn : kit->sidearm;
    select_weapon(weapons, kit, next);
  }
  swat3_weapon_id w = kit->active_wpn;
  const struct swat3_weapon *gun = swat3_weapon_get(weapons, w);
  if (!gun)
    return NULL;
  if ((pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_ZOOM)) && gun->zoom > 1.f)
    kit->zoomed = !kit->zoomed;
  int ammo = kit->ammo_slot;
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO1)) ammo = 0;
  if ((pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO2)) && gun->ammo[1].capacity) ammo = 1;
  if (ammo != kit->ammo_slot) {
    kit->ammo_slot = ammo;
    kit->reload_ticks = kit->burst_left = 0;
  }
  uint16_t *mag = &kit->mag_ammo[ammo][w];
  uint16_t *reserve = &kit->reserve_ammo[ammo][w];
  int missing = (int)gun->ammo[ammo].capacity - *mag;
  if ((pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD)) &&
      !kit->reload_ticks && *reserve && missing > 0) {
    kit->reload_ticks = 28;
    kit->burst_left = 0;
    if (out_sfx_ev)
      *out_sfx_ev = 1;
  }
  if (kit->reload_ticks > 0 && --kit->reload_ticks == 0 && missing > 0) {
    int rounds = missing < *reserve ? missing : *reserve;
    *mag += (uint16_t)rounds;
    *reserve -= (uint16_t)rounds;
    if (out_sfx_ev)
      *out_sfx_ev = 2;
  }
  if (kit->fire_cooldown > 0) kit->fire_cooldown--;
  if (kit->muzzle_flash_ticks > 0) kit->muzzle_flash_ticks--;
  kit->recoil *= 1.f - 0.28f / fmaxf(1.f, gun->inertia);
  if (kit->reload_ticks || !*mag) {
    if (!kit->reload_ticks && !*mag && !kit->fire_cooldown &&
        (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE)) && out_sfx_ev)
      *out_sfx_ev = 3;
    kit->burst_left = 0;
    return NULL;
  }
  const uint32_t fire = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
  const int repeat_burst = !(sim->swat4.flags & SWAT4_SIM_ACTIVE) && gun->burst > 1 &&
                           (actions & fire);
  if (((pressed & fire) || repeat_burst) && !kit->fire_cooldown && !kit->burst_left)
    kit->burst_left = gun->burst;
  if (!kit->burst_left || kit->fire_cooldown)
    return NULL;
  (*mag)--;
  kit->burst_left--;
  if (!*mag) kit->burst_left = 0;
  kit->fire_cooldown = (int)fmaxf(1.f, ceilf(gun->fire_delay * SWAT3_TICK_RATE_HZ));
  kit->muzzle_flash_ticks = gun->flash_mul > 0.f ? 1 : 0;
  *pitch_kick = kit->recoil * (3.14159265f / 180.f);
  const float shot_recoil = gun->recoil_deg * (1.0f + 0.6f * ((float)arm_injury * 0.01f));
  kit->recoil = fmaxf(kit->recoil, shot_recoil);
  return gun;
}

static int wall_contains(const struct swat3_wall_surface *wall, struct swat3_vec3 pos)
{
  return pos.x >= wall->bounds.x0 && pos.x <= wall->bounds.x1 &&
         pos.y >= wall->y0 && pos.y <= wall->y1 &&
         pos.z >= wall->bounds.z0 && pos.z <= wall->bounds.z1;
}

static int crosses_wall(const struct swat3_plane *pl, struct swat3_vec3 a, struct swat3_vec3 b)
{
  const float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist;
  const float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist;
  return (d0 >= 10.f && d1 < 10.f) || (d0 <= -10.f && d1 > -10.f);
}

static int crosses_wall_core(const struct swat3_sim *sim,
                             const struct swat3_plane *pl,
                             const struct swat3_wall_surface *wall,
                             struct swat3_vec3 a, struct swat3_vec3 b,
                             int strict_core)
{
  int is_prop = (sim && wall->poly_idx < sim->scn.npolys && (sim->scn.polys[wall->poly_idx].flags & SWAT3_SCN_SURFACE_PROP) != 0u);
  if (!is_prop && wall->y1 - wall->y0 <= 14.0f) return 0;
  if (is_prop && wall->y1 - wall->y0 <= 2.0f) return 0;
  if (fabsf(pl->ny) > (is_prop ? 0.35f : 0.25f)) return 0;
  const float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist;
  const float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist;
  if (strict_core == 2 || is_prop) {
    if (!(d0 > 1e-4f && d1 < -1e-4f)) return 0;
  } else {
    if (!((d0 > 1e-4f && d1 < -1e-4f) || (d0 < -1e-4f && d1 > 1e-4f)))
      return 0;
  }
  const float ix = fabsf(pl->nx) < 0.5f ? fminf(10.0f, 0.35f * (wall->bounds.x1 - wall->bounds.x0)) : 0.0f;
  const float iz = fabsf(pl->nz) < 0.5f ? fminf(10.0f, 0.35f * (wall->bounds.z1 - wall->bounds.z0)) : 0.0f;
  const float t = d0 / (d0 - d1);
  const float px = a.x + t * (b.x - a.x);
  const float py = a.y + t * (b.y - a.y);
  const float pz = a.z + t * (b.z - a.z);
  return px >= wall->bounds.x0 + ix && px <= wall->bounds.x1 - ix &&
         py >= wall->y0 && py <= wall->y1 &&
         pz >= wall->bounds.z0 + iz && pz <= wall->bounds.z1 - iz;
}

static int blocked_by_door_or_wall(const struct swat3_sim *sim,
                                   struct swat3_vec3 cur, struct swat3_vec3 nxt,
                                   int strict_core)
{
  /* Check closed doors */
  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *d = &sim->doors[i];
    if (swat3_door_is_deleted(d))
      continue;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      if (sim->loaded == 1 && sim->scn.submodels && d->submodel_idx >= 0 &&
          (uint32_t)d->submodel_idx < sim->scn.nsubmodels) {
        const struct swat3_scn_submodel *sm = &sim->scn.submodels[d->submodel_idx];
        struct swat3_vec3 ofs = swat3_door_offset(d);
        if (nxt.x >= sm->bmin.x + ofs.x - 12.f && nxt.x <= sm->bmax.x + ofs.x + 12.f &&
            nxt.z >= sm->bmin.z + ofs.z - 12.f && nxt.z <= sm->bmax.z + ofs.z + 12.f &&
            nxt.y + 64.f >= sm->bmin.y + ofs.y && nxt.y <= sm->bmax.y + ofs.y)
          return 1;
      }
      continue;
    }
    if (strict_core != 1 && !(sim->swat4.flags & SWAT4_SIM_ACTIVE) && fabsf(d->open_deg) > 35.0f)
      continue;
    if (fabsf(nxt.y - d->hinge.y) > 72.0f)
      continue;
    float vx = d->latch.x - d->hinge.x, vz = d->latch.z - d->hinge.z;
    float leaf_clear = (fabsf(d->open_deg) > 35.0f) ? 5.5f : 14.0f;
    float t_min = (fabsf(d->open_deg) > 35.0f) ? 0.12f : -0.05f;
    float t_max = (fabsf(d->open_deg) > 35.0f) ? 0.88f : 1.05f;
    if (fabsf(d->open_deg) > 1.0f) {
      float rad = d->open_deg * (3.14159265f / 180.0f);
      float cs = cosf(rad), sn = sinf(rad);
      float rvx = vx * cs - vz * sn;
      float rvz = vx * sn + vz * cs;
      vx = rvx;
      vz = rvz;
    }
    float l2 = vx * vx + vz * vz;
    if (l2 < 1.0f)
      continue;
    float t = ((nxt.x - d->hinge.x) * vx + (nxt.z - d->hinge.z) * vz) / l2;
    if (t >= t_min && t <= t_max) {
      float px = d->hinge.x + vx * t, pz = d->hinge.z + vz * t;
      float dx = nxt.x - px, dz = nxt.z - pz;
      float d_nxt2 = dx * dx + dz * dz;
      if (d_nxt2 < leaf_clear * leaf_clear) {
        float t_cur = ((cur.x - d->hinge.x) * vx + (cur.z - d->hinge.z) * vz) / l2;
        float cx_cur = cur.x - (d->hinge.x + vx * t_cur);
        float cz_cur = cur.z - (d->hinge.z + vz * t_cur);
        float d_cur2 = cx_cur * cx_cur + cz_cur * cz_cur;
        float cross_cur = vx * (cur.z - d->hinge.z) - vz * (cur.x - d->hinge.x);
        float cross_nxt = vx * (nxt.z - d->hinge.z) - vz * (nxt.x - d->hinge.x);
        if (t_cur >= t_min && t_cur <= t_max && d_cur2 < leaf_clear * leaf_clear &&
            cross_cur * cross_nxt > 0.0f && d_nxt2 >= d_cur2)
          continue;
        return 1;
      }
    }
  }
  if (sim->scn.prop_boxes && sim->scn.nprop_boxes > 0u) {
    const float pad_r = 9.0f;
    for (uint32_t bi = 0; bi < sim->scn.nprop_boxes; bi++) {
      const struct swat3_prop_box *pb = &sim->scn.prop_boxes[bi];
      if (pb->y1 < nxt.y + 10.0f || pb->y0 > nxt.y + 56.0f)
        continue;
      if (nxt.x >= pb->x0 - pad_r && nxt.x <= pb->x1 + pad_r &&
          nxt.z >= pb->z0 - pad_r && nxt.z <= pb->z1 + pad_r) {
        int cur_in = (cur.x >= pb->x0 - pad_r && cur.x <= pb->x1 + pad_r &&
                      cur.z >= pb->z0 - pad_r && cur.z <= pb->z1 + pad_r);
        if (!cur_in)
          return 1;
        float cx = 0.5f * (pb->x0 + pb->x1), cz = 0.5f * (pb->z0 + pb->z1);
        float d0 = (cur.x - cx) * (cur.x - cx) + (cur.z - cz) * (cur.z - cz);
        float d1 = (nxt.x - cx) * (nxt.x - cx) + (nxt.z - cz) * (nxt.z - cz);
        if (d1 < d0 - 1e-4f)
          return 1;
      }
    }
  }
  if (sim->loaded != 1)
    return 0;

  const float sx0 = fminf(cur.x, nxt.x), sx1 = fmaxf(cur.x, nxt.x);
  const float sz0 = fminf(cur.z, nxt.z), sz1 = fmaxf(cur.z, nxt.z);
  static const float k_h[3] = { 16.0f, 22.0f, 44.0f };
  for (int hi = 0; hi < 3; hi++) {
    const float h = k_h[hi];
    struct swat3_vec3 a = { cur.x, cur.y + h, cur.z };
    struct swat3_vec3 b = { nxt.x, nxt.y + h, nxt.z };
    if (sim->wall_surfaces) {
      uint32_t count = sim->nwall_surfaces;
      const uint32_t *surfaces = sim->wall_grid ?
          move_grid_surfaces(sim->wall_grid, b.x, b.z, &count) : NULL;
      for (uint32_t i = 0; i < count; i++) {
        const struct swat3_wall_surface *wall = &sim->wall_surfaces[surfaces ? surfaces[i] : i];
        /* Strict crossings test the intersection height along the segment. */
        if (sx1 < wall->bounds.x0 || sx0 > wall->bounds.x1 ||
            (b.y < wall->y0 && (!strict_core || a.y < wall->y0)) ||
            (b.y > wall->y1 && (!strict_core || a.y > wall->y1)) ||
            sz1 < wall->bounds.z0 || sz0 > wall->bounds.z1)
          continue;
        const struct swat3_plane *pl = &sim->scn.planes[wall->plane_idx];
        if ((wall_contains(wall, b) && crosses_wall(pl, a, b)) || (strict_core && crosses_wall_core(sim, pl, wall, a, b, strict_core)))
          return 1;
      }
    } else {
      const struct swat3_scn *scn = &sim->scn;
      for (uint32_t i = 0; i < scn->npolys; i++) {
        const struct swat3_scn_poly *p = &scn->polys[i];
        if (p->num_verts < 3 || p->plane_idx >= scn->nplanes)
          continue;
        const struct swat3_plane *pl = &scn->planes[p->plane_idx];
        struct swat3_wall_surface wall;
        if (!(fabsf(pl->ny) > 0.45f) && wall_surface(scn, p, &wall)) {
          if ((wall_contains(&wall, b) && crosses_wall(pl, a, b)) || crosses_wall_core(sim, pl, &wall, a, b, strict_core))
            return 1;
        }
      }
    }
  }
  return 0;
}

static float camera_wall_hit(const struct swat3_sim *sim, uint32_t i,
                             struct swat3_vec3 from, float dx, float dy, float dz,
                             float min_t)
{
  const struct swat3_wall_surface *wall = &sim->wall_surfaces[i];
  if (wall->plane_idx >= sim->scn.nplanes)
    return min_t;
  const struct swat3_plane *pl = &sim->scn.planes[wall->plane_idx];
  float denom = pl->nx * dx + pl->ny * dy + pl->nz * dz;
  if (fabsf(denom) < 1e-6f)
    return min_t;
  float t = (pl->dist - (pl->nx * from.x + pl->ny * from.y + pl->nz * from.z)) / denom;
  if (t >= 0.0f && t < min_t) {
    struct swat3_vec3 pt = { from.x + t * dx, from.y + t * dy, from.z + t * dz };
    if (wall_contains(wall, pt))
      return t;
  }
  return min_t;
}

static float camera_wall_grid_hit(const struct swat3_sim *sim, struct swat3_vec3 from,
                                  struct swat3_vec3 to, float dx, float dy, float dz)
{
  if (!isfinite(dx) || !isfinite(dy) || !isfinite(dz))
    return 1.0f;
  const struct swat3_move_grid *grid = sim->wall_grid;
  /* Cover float interpolation error even at the ends of the segment. */
  const double x_pad = 4.0 * FLT_EPSILON * (fabs(from.x) + fabs(to.x)) + FLT_TRUE_MIN;
  const double z_pad = 4.0 * FLT_EPSILON * (fabs(from.z) + fabs(to.z)) + FLT_TRUE_MIN;
  const double x0 = fminf(from.x, to.x) - x_pad, x1 = fmaxf(from.x, to.x) + x_pad;
  const double z0 = fminf(from.z, to.z) - z_pad, z1 = fmaxf(from.z, to.z) + z_pad;
  if (x1 < grid->bounds.x0 || x0 > grid->bounds.x1 ||
      z1 < grid->bounds.z0 || z0 > grid->bounds.z1)
    return 1.0f;
  struct swat3_grid_rect rect = {
    move_grid_axis(x0, grid->origin_x, grid->x_scale),
    move_grid_axis(x1, grid->origin_x, grid->x_scale),
    move_grid_axis(z0, grid->origin_z, grid->z_scale),
    move_grid_axis(z1, grid->origin_z, grid->z_scale)
  };
  const int cells = (rect.x1 - rect.x0 + 1) * (rect.z1 - rect.z0 + 1);
  const int use_ray = cells > 9;
  const int dedup = cells > 1 && sim->nwall_surfaces <= 524288u;
  const uint32_t words = dedup ? (sim->nwall_surfaces + 63u) >> 6 : 0u;
  uint64_t seen[words ? words : 1u];
  if (words)
    memset(seen, 0, sizeof seen);
  struct swat3_grid_ray ray = {0};
  if (use_ray) {
    ray.x = grid_ray_axis(((double)from.x - grid->origin_x) * grid->x_scale,
                          ((double)to.x - grid->origin_x) * grid->x_scale,
                          x_pad * grid->x_scale, MOVE_GRID_SIDE, rect.x0, rect.x1);
    ray.z = grid_ray_axis(((double)from.z - grid->origin_z) * grid->z_scale,
                          ((double)to.z - grid->origin_z) * grid->z_scale,
                          z_pad * grid->z_scale, MOVE_GRID_SIDE, rect.z0, rect.z1);
    rect = grid_ray_first(&ray);
  }
  float min_t = 1.0f;
  uint32_t first_hit = UINT32_MAX;
  do {
    for (int z = rect.z0; z <= rect.z1; z++) {
      const uint32_t row_first = grid->offsets[z * MOVE_GRID_SIDE + rect.x0];
      const uint32_t row_end = grid->offsets[z * MOVE_GRID_SIDE + rect.x1 + 1];
      for (uint32_t k = row_first; k < row_end; k++) {
        const uint32_t i = grid->surfaces[k];
        if (i >= sim->nwall_surfaces)
          continue;
        if (dedup) {
          const uint64_t bit = UINT64_C(1) << (i & 63u);
          if (seen[i >> 6] & bit)
            continue;
          seen[i >> 6] |= bit;
        }
        /* Preserve the original sign of zero when two walls hit at t = 0. */
        const float limit = min_t == 0.0f && i < first_hit ? FLT_TRUE_MIN : min_t;
        const float t = camera_wall_hit(sim, i, from, dx, dy, dz, limit);
        if (t < limit) {
          min_t = t;
          first_hit = i;
        }
      }
    }
  } while (use_ray && grid_ray_next(&ray, &rect));
  return min_t;
}

struct swat3_vec3 swat3_sim_trace_camera(const struct swat3_sim *sim,
                                         struct swat3_vec3 from,
                                         struct swat3_vec3 to, float pad)
{
  if (!sim || sim->loaded != 1)
    return to;

  float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
  float len = sqrtf(dx * dx + dy * dy + dz * dz);
  if (len < 1e-4f)
    return to;

  float min_t = 1.0f;
  int hit = 0;

  if (sim->wall_surfaces) {
    if (sim->wall_grid) {
      min_t = camera_wall_grid_hit(sim, from, to, dx, dy, dz);
    } else {
      for (uint32_t i = 0; i < sim->nwall_surfaces; i++)
        min_t = camera_wall_hit(sim, i, from, dx, dy, dz, min_t);
    }
    hit = min_t < 1.0f;
  } else {
    const struct swat3_scn *scn = &sim->scn;
    for (uint32_t i = 0; i < scn->npolys; i++) {
      const struct swat3_scn_poly *p = &scn->polys[i];
      if (p->num_verts < 3 || p->plane_idx >= scn->nplanes)
        continue;
      const struct swat3_plane *pl = &scn->planes[p->plane_idx];
      float denom = pl->nx * dx + pl->ny * dy + pl->nz * dz;
      if (fabsf(denom) < 1e-6f)
        continue;
      float t = (pl->dist - (pl->nx * from.x + pl->ny * from.y + pl->nz * from.z)) / denom;
      if (t >= 0.0f && t < min_t) {
        struct swat3_vec3 pt = { from.x + t * dx, from.y + t * dy, from.z + t * dz };
        struct swat3_wall_surface wall;
        if (wall_surface(scn, p, &wall) && wall_contains(&wall, pt)) {
          min_t = t;
          hit = 1;
        }
      }
    }
  }

  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *d = &sim->doors[i];
    if (swat3_door_is_deleted(d))
      continue;
    if (d->door_flags & SWAT3_DOOR_SLIDING)
      continue;
    if (fabsf(d->open_deg) > 25.0f)
      continue;
    float vx = d->latch.x - d->hinge.x, vz = d->latch.z - d->hinge.z;
    if (fabsf(d->open_deg) > 1.0f) {
      float rad = d->open_deg * (3.14159265f / 180.0f);
      float cs = cosf(rad), sn = sinf(rad);
      float rvx = vx * cs - vz * sn;
      float rvz = vx * sn + vz * cs;
      vx = rvx;
      vz = rvz;
    }
    float l2 = vx * vx + vz * vz;
    if (l2 < 1.0f)
      continue;
    float nx = -vz, nz = vx;
    float nlen = sqrtf(nx * nx + nz * nz);
    if (nlen < 1e-4f)
      continue;
    nx /= nlen;
    nz /= nlen;
    float dist = nx * d->hinge.x + nz * d->hinge.z;
    float denom = nx * dx + nz * dz;
    if (fabsf(denom) < 1e-6f)
      continue;
    float t = (dist - (nx * from.x + nz * from.z)) / denom;
    if (t >= 0.0f && t < min_t) {
      struct swat3_vec3 pt = { from.x + t * dx, from.y + t * dy, from.z + t * dz };
      if (fabsf(pt.y - d->hinge.y) <= 72.0f) {
        float door_t = ((pt.x - d->hinge.x) * vx + (pt.z - d->hinge.z) * vz) / l2;
        if (door_t >= -0.05f && door_t <= 1.05f) {
          min_t = t;
          hit = 1;
        }
      }
    }
  }

  if (!hit)
    return to;

  float back_t = min_t - (pad / len);
  if (back_t < 0.0f)
    back_t = 0.0f;
  if (back_t > 1.0f)
    back_t = 1.0f;

  struct swat3_vec3 res = { from.x + back_t * dx, from.y + back_t * dy, from.z + back_t * dz };
  return res;
}

struct swat3_vec3 swat3_sim_trace_camera_boom(const struct swat3_sim *sim,
                                             struct swat3_vec3 from,
                                             struct swat3_vec3 to, float pad)
{
  const float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
  const float len = sqrtf(dx * dx + dy * dy + dz * dz);
  if (len < 1e-4f || pad <= 0.0f)
    return swat3_sim_trace_camera(sim, from, to, pad);

  /* Apply the clearance before the desired camera reaches the wall. */
  const float extra = pad / len;
  const struct swat3_vec3 beyond = { to.x + dx * extra, to.y + dy * extra, to.z + dz * extra };
  const struct swat3_vec3 clamped = swat3_sim_trace_camera(sim, from, beyond, pad);
  const float along = (clamped.x - to.x) * dx + (clamped.y - to.y) * dy +
                      (clamped.z - to.z) * dz;
  return along < 0.0f ? clamped : to;
}

int swat3_sim_wall_clearance_ok(const struct swat3_sim *sim, struct swat3_vec3 cur,
                                struct swat3_vec3 nxt, float min_dist)
{
  if (!sim || sim->loaded != 1 || min_dist <= 0.0f)
    return 1;

  static const float k_h[3] = { 16.0f, 22.0f, 44.0f };
  for (int hi = 0; hi < 3; hi++) {
    const float h = k_h[hi];
    struct swat3_vec3 a = { cur.x, cur.y + h, cur.z };
    struct swat3_vec3 b = { nxt.x, nxt.y + h, nxt.z };

    if (sim->wall_surfaces) {
      uint32_t count = sim->nwall_surfaces;
      const uint32_t *surfaces = sim->wall_grid ?
          move_grid_surfaces(sim->wall_grid, b.x, b.z, &count) : NULL;
      for (uint32_t i = 0; i < count; i++) {
        const struct swat3_wall_surface *wall = &sim->wall_surfaces[surfaces ? surfaces[i] : i];
        if (b.x < wall->bounds.x0 || b.x > wall->bounds.x1 ||
            b.y < wall->y0 || b.y > wall->y1 ||
            b.z < wall->bounds.z0 || b.z > wall->bounds.z1)
          continue;
        if (wall->plane_idx >= sim->scn.nplanes)
          continue;
        const struct swat3_plane *pl = &sim->scn.planes[wall->plane_idx];
        int is_prop = (wall->poly_idx < sim->scn.npolys && (sim->scn.polys[wall->poly_idx].flags & SWAT3_SCN_SURFACE_PROP) != 0u);
        if (!is_prop && (fabsf(pl->ny) > 0.25f || (wall->y1 - wall->y0) <= 14.0f))
          continue;
        if (is_prop && (fabsf(pl->ny) > 0.35f || (wall->y1 - wall->y0) <= 2.0f))
          continue;
        float ix = fabsf(pl->nx) < 0.5f ? fminf(9.0f, 0.35f * (wall->bounds.x1 - wall->bounds.x0)) : 0.0f;
        float iz = fabsf(pl->nz) < 0.5f ? fminf(9.0f, 0.35f * (wall->bounds.z1 - wall->bounds.z0)) : 0.0f;
        if (b.x >= wall->bounds.x0 + ix && b.x <= wall->bounds.x1 - ix &&
            b.y >= wall->y0 && b.y <= wall->y1 &&
            b.z >= wall->bounds.z0 + iz && b.z <= wall->bounds.z1 - iz) {
          float d0 = fabsf(pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist);
          float d1 = fabsf(pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist);
          if (d1 < min_dist && d1 < d0 - 1e-4f)
            return 0;
        }
      }
    } else {
      const struct swat3_scn *scn = &sim->scn;
      for (uint32_t i = 0; i < scn->npolys; i++) {
        const struct swat3_scn_poly *p = &scn->polys[i];
        if (p->num_verts < 3 || p->plane_idx >= scn->nplanes)
          continue;
        const struct swat3_plane *pl = &scn->planes[p->plane_idx];
        struct swat3_wall_surface wall;
        if (wall_surface(scn, p, &wall)) {
          if (wall.plane_idx >= sim->scn.nplanes)
            continue;
          int is_prop = (wall.poly_idx < sim->scn.npolys && (sim->scn.polys[wall.poly_idx].flags & SWAT3_SCN_SURFACE_PROP) != 0u);
          if (!is_prop && (fabsf(pl->ny) > 0.25f || (wall.y1 - wall.y0) <= 14.0f))
            continue;
          if (is_prop && (fabsf(pl->ny) > 0.35f || (wall.y1 - wall.y0) <= 2.0f))
            continue;
          float ix = fabsf(pl->nx) < 0.5f ? fminf(9.0f, 0.35f * (wall.bounds.x1 - wall.bounds.x0)) : 0.0f;
          float iz = fabsf(pl->nz) < 0.5f ? fminf(9.0f, 0.35f * (wall.bounds.z1 - wall.bounds.z0)) : 0.0f;
          if (b.x >= wall.bounds.x0 + ix && b.x <= wall.bounds.x1 - ix &&
              b.y >= wall.y0 && b.y <= wall.y1 &&
              b.z >= wall.bounds.z0 + iz && b.z <= wall.bounds.z1 - iz) {
            float d0 = fabsf(pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist);
            float d1 = fabsf(pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist);
            if (d1 < min_dist && d1 < d0 - 1e-4f)
              return 0;
          }
        }
      }
    }
  }
  return 1;
}

static int segment_hits_wall_surface(const struct swat3_sim *sim,
                                     const struct swat3_wall_surface *wall,
                                     struct swat3_vec3 ca, struct swat3_vec3 cb,
                                     float sx0, float sx1,
                                     float sy0, float sy1,
                                     float sz0, float sz1)
{
  if (!(sx1 >= wall->bounds.x0 + 5.f && sx0 <= wall->bounds.x1 - 5.f &&
        sy1 >= wall->y0 && sy0 <= wall->y1 &&
        sz1 >= wall->bounds.z0 + 5.f && sz0 <= wall->bounds.z1 - 5.f))
    return 0;
  if (wall->plane_idx >= sim->scn.nplanes)
    return 0;
  const struct swat3_plane *pl = &sim->scn.planes[wall->plane_idx];
  float d0 = pl->nx * ca.x + pl->ny * ca.y + pl->nz * ca.z - pl->dist;
  float d1 = pl->nx * cb.x + pl->ny * cb.y + pl->nz * cb.z - pl->dist;
  if (!((d0 >= 0.f && d1 <= 0.f) || (d0 <= 0.f && d1 >= 0.f)))
    return 0;
  float denom = d0 - d1;
  float t = (fabsf(denom) > 1e-4f) ? (d0 / denom) : 0.5f;
  if (t < 0.f) t = 0.f; else if (t > 1.f) t = 1.f;
  struct swat3_vec3 hit = {
    ca.x + (cb.x - ca.x) * t,
    ca.y + (cb.y - ca.y) * t,
    ca.z + (cb.z - ca.z) * t
  };
  return hit.x >= wall->bounds.x0 + 5.f && hit.x <= wall->bounds.x1 - 5.f &&
         hit.y >= wall->y0 && hit.y <= wall->y1 &&
         hit.z >= wall->bounds.z0 + 5.f && hit.z <= wall->bounds.z1 - 5.f;
}

static int clip_slab_1d(float p0, float dp, float lo, float hi,
                        float *t0, float *t1);

static struct swat3_vec3 obb_sub(struct swat3_vec3 a, struct swat3_vec3 b)
{
  return (struct swat3_vec3){a.x - b.x, a.y - b.y, a.z - b.z};
}

static float obb_dot(struct swat3_vec3 a, struct swat3_vec3 b)
{
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

static struct swat3_vec3 obb_cross(struct swat3_vec3 a, struct swat3_vec3 b)
{
  return (struct swat3_vec3){
    a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x
  };
}

static float obb_proj_radius(struct swat3_obb obb, struct swat3_vec3 axis)
{
  return fabsf(obb_dot(axis, obb.rx)) * obb.he.x +
         fabsf(obb_dot(axis, obb.ry)) * obb.he.y +
         fabsf(obb_dot(axis, obb.rz)) * obb.he.z;
}

static struct swat3_vec3 obb_aabb_ext(struct swat3_obb obb)
{
  return (struct swat3_vec3){
    obb_proj_radius(obb, (struct swat3_vec3){1, 0, 0}),
    obb_proj_radius(obb, (struct swat3_vec3){0, 1, 0}),
    obb_proj_radius(obb, (struct swat3_vec3){0, 0, 1})
  };
}

static int clip_obb_vs_obb(struct swat3_vec3 a, struct swat3_vec3 dp,
                           struct swat3_obb obb, struct swat3_vec3 bc,
                           struct swat3_vec3 bx, struct swat3_vec3 by,
                           struct swat3_vec3 bz, struct swat3_vec3 bhe,
                           float *t0, float *t1)
{
  const struct swat3_obb other = {bx, by, bz, bhe};
  const struct swat3_vec3 offset = obb_sub(a, bc);
  const struct swat3_vec3 aa[] = {obb.rx, obb.ry, obb.rz};
  const struct swat3_vec3 ba[] = {bx, by, bz};
  struct swat3_vec3 axes[15] = {obb.rx, obb.ry, obb.rz, bx, by, bz};
  for (unsigned i = 0; i < 3; ++i)
    for (unsigned j = 0; j < 3; ++j)
      axes[6 + 3 * i + j] = obb_cross(aa[i], ba[j]);

  for (unsigned i = 0; i < 15; ++i) {
    const struct swat3_vec3 s = axes[i];
    if (obb_dot(s, s) <= 1e-8f)
      continue;
    const float r = obb_proj_radius(obb, s) + obb_proj_radius(other, s);
    if (!clip_slab_1d(obb_dot(s, offset), obb_dot(s, dp), -r, r, t0, t1))
      return 0;
  }
  return 1;
}

static int obb_moving_out_of_box(struct swat3_vec3 a, struct swat3_vec3 dp,
                                 struct swat3_obb obb, struct swat3_vec3 bc,
                                 struct swat3_vec3 bx, struct swat3_vec3 by,
                                 struct swat3_vec3 bz, struct swat3_vec3 bhe)
{
  const struct swat3_vec3 offset = obb_sub(a, bc);
  const float rx = bhe.x + obb_proj_radius(obb, bx);
  const float ry = bhe.y + obb_proj_radius(obb, by);
  const float rz = bhe.z + obb_proj_radius(obb, bz);
  const float x = obb_dot(bx, offset), y = obb_dot(by, offset), z = obb_dot(bz, offset);
  const float dx = obb_dot(bx, dp), dy = obb_dot(by, dp), dz = obb_dot(bz, dp);
  const float clearance[] = {rx + x, rx - x, ry + y, ry - y, rz + z, rz - z};
  const float outward[] = {-dx, dx, -dy, dy, -dz, dz};
  size_t face = 0;
  for (size_t j = 1; j < sizeof clearance / sizeof clearance[0]; ++j)
    if (clearance[j] < clearance[face])
      face = j;
  return outward[face] >= -1e-4f;
}

static int clip_obb_vs_tri(struct swat3_vec3 v0, struct swat3_vec3 v1,
                           struct swat3_vec3 v2, struct swat3_vec3 n,
                           struct swat3_vec3 a, struct swat3_vec3 dp,
                           struct swat3_obb obb, float *t0, float *t1, float eps)
{
  const struct swat3_vec3 offset = obb_sub(a, v0);
  const float rn = obb_proj_radius(obb, n) + eps;
  if (!clip_slab_1d(obb_dot(n, offset), obb_dot(n, dp), -rn, rn, t0, t1))
    return 0;

  const struct swat3_vec3 v10 = obb_sub(v1, v0), v20 = obb_sub(v2, v0);
  const struct swat3_vec3 edges[] = {v10, obb_sub(v2, v1), obb_sub(v0, v2)};
  const struct swat3_vec3 axes[] = {obb.rx, obb.ry, obb.rz};
  const float half[] = {obb.he.x, obb.he.y, obb.he.z};
  for (unsigned i = 0; i < 3; ++i) {
    for (unsigned j = 0; j < 4; ++j) {
      const struct swat3_vec3 s = j == 0 ? axes[i] : obb_cross(edges[j - 1], axes[i]);
      if (j != 0 && obb_dot(s, s) <= 1e-8f)
        continue;
      const float p1 = obb_dot(s, v10), p2 = obb_dot(s, v20);
      const float r = (j == 0 ? half[i] : obb_proj_radius(obb, s)) + eps;
      if (!clip_slab_1d(obb_dot(s, offset), obb_dot(s, dp),
                        fminf(0.f, fminf(p1, p2)) - r,
                        fmaxf(0.f, fmaxf(p1, p2)) + r, t0, t1))
        return 0;
    }
  }
  return 1;
}

struct obb_poly_point {
  float x, y;
};

static double obb_poly_turn(struct obb_poly_point a, struct obb_poly_point b,
                            struct obb_poly_point c)
{
  return ((double)b.x - a.x) * ((double)c.y - a.y) -
         ((double)b.y - a.y) * ((double)c.x - a.x);
}

struct obb_poly_corner {
  unsigned prev, next, blockers;
  uint8_t active, is_reflex, listed;
};

static int obb_poly_blocks_ear(const struct obb_poly_point *points,
                              const struct obb_poly_corner *corners,
                              unsigned v, unsigned j, int winding)
{
  const unsigned prev = corners[v].prev, next = corners[v].next;
  if (j == prev || j == v || j == next)
    return 0;
  const struct obb_poly_point a = points[prev], b = points[v], c = points[next];
  const struct obb_poly_point p = points[j];
  return winding * obb_poly_turn(a, b, p) >= 0.0 &&
         winding * obb_poly_turn(b, c, p) >= 0.0 &&
         winding * obb_poly_turn(c, a, p) >= 0.0;
}

static unsigned obb_poly_ear_clip(const struct obb_poly_point *points,
                                  const uint32_t *indices, unsigned nv,
                                  int winding, uint32_t *tris)
{
  struct obb_poly_corner corner_stack[64], *corners = corner_stack;
  unsigned reflex_stack[64], *reflex = reflex_stack;
  unsigned ntris = 0, nreflex = 0;
  if (nv > 64) {
    corners = malloc((size_t)nv * sizeof *corners);
    reflex = malloc((size_t)nv * sizeof *reflex);
    if (!corners || !reflex)
      goto done;
  }

  for (unsigned v = 0; v < nv; ++v) {
    const unsigned prev = (v + nv - 1) % nv, next = (v + 1) % nv;
    const int is_reflex = winding * obb_poly_turn(points[prev], points[v], points[next]) <= 0.0;
    corners[v] = (struct obb_poly_corner){prev, next, 0, 1, is_reflex, is_reflex};
    if (is_reflex)
      reflex[nreflex++] = v;
  }
  /* Cache blocker counts so each ear search takes a single pass. */
  for (unsigned v = 0; v < nv; ++v)
    if (!corners[v].is_reflex)
      for (unsigned r = 0; r < nreflex; ++r)
        corners[v].blockers += obb_poly_blocks_ear(points, corners, v, reflex[r], winding);

  unsigned head = 0;
  for (unsigned count = nv; count > 3; --count) {
    unsigned v = head, i;
    for (i = 0; i < count; ++i, v = corners[v].next)
      if (!corners[v].is_reflex && !corners[v].blockers)
        break;
    if (i < count) {
      *tris++ = indices[corners[v].prev];
      *tris++ = indices[v];
      *tris++ = indices[corners[v].next];
      ++ntris;
    } else {
      /* A redundant corner on an edge can prevent all remaining ear tests. */
      for (i = 0; i < count; ++i, v = corners[v].next) {
        const struct obb_poly_point a = points[corners[v].prev];
        const struct obb_poly_point b = points[v], c = points[corners[v].next];
        if (obb_poly_turn(a, b, c) == 0.0 &&
            ((double)b.x - a.x) * ((double)b.x - c.x) +
            ((double)b.y - a.y) * ((double)b.y - c.y) <= 0.0)
          break;
      }
      if (i == count) {
        ntris = 0;
        goto done;
      }
    }

    const unsigned prev = corners[v].prev, next = corners[v].next;
    corners[v].active = 0;
    corners[prev].next = next;
    corners[next].prev = prev;
    if (v == head)
      head = next;

    /* Only these two ear triangles changed shape. Update the others for
       vertices whose membership in the active reflex set changed. */
    const unsigned changed[] = {v, prev, next};
    for (unsigned k = 0; k < 3; ++k) {
      const unsigned j = changed[k];
      const int was_reflex = corners[j].is_reflex;
      const int is_reflex = k != 0 &&
          winding * obb_poly_turn(points[corners[j].prev], points[j],
                                  points[corners[j].next]) <= 0.0;
      if (k != 0)
        corners[j].is_reflex = is_reflex;
      if (is_reflex && !corners[j].listed) {
        reflex[nreflex++] = j;
        corners[j].listed = 1;
      }
      if (is_reflex == was_reflex)
        continue;
      i = head;
      do {
        if (i != prev && i != next && !corners[i].is_reflex &&
            obb_poly_blocks_ear(points, corners, i, j, winding)) {
          if (is_reflex)
            ++corners[i].blockers;
          else
            --corners[i].blockers;
        }
        i = corners[i].next;
      } while (i != head);
    }
    for (unsigned k = 1; k < 3; ++k) {
      i = changed[k];
      corners[i].blockers = 0;
      if (!corners[i].is_reflex)
        for (unsigned r = 0; r < nreflex; ++r) {
          const unsigned j = reflex[r];
          if (corners[j].active && corners[j].is_reflex)
            corners[i].blockers += obb_poly_blocks_ear(points, corners, i, j, winding);
        }
    }
  }

  const unsigned next = corners[head].next, last = corners[next].next;
  if (obb_poly_turn(points[head], points[next], points[last]) != 0.0) {
    *tris++ = indices[head];
    *tris++ = indices[next];
    *tris = indices[last];
    ++ntris;
  }

done:
  if (nv > 64) {
    free(reflex);
    free(corners);
  }
  return ntris;
}

typedef void (*obb_tri_cb)(struct swat3_vec3 v0, struct swat3_vec3 v1,
                           struct swat3_vec3 v2, void *ctx);

static const uint32_t *obb_poly_indices(const struct swat3_scn *scn, uint32_t poly_idx,
                                        unsigned *nv)
{
  if (!scn->polys || !scn->indices || !scn->verts || poly_idx >= scn->npolys)
    return NULL;
  const struct swat3_scn_poly *p = &scn->polys[poly_idx];
  if (p->num_verts < 3 || p->first_corner > scn->ncorners ||
      p->num_verts > scn->ncorners - p->first_corner)
    return NULL;
  const uint32_t *indices = &scn->indices[p->first_corner];
  for (unsigned i = 0; i < p->num_verts; ++i)
    if (indices[i] >= scn->nverts)
      return NULL;
  *nv = p->num_verts;
  return indices;
}

static unsigned obb_poly_triangulate(const struct swat3_vec3 *verts,
                                     const uint32_t *indices, unsigned nv,
                                     struct swat3_vec3 n,
                                     struct obb_poly_point *points, uint32_t *tris)
{
  if (obb_dot(n, n) <= 1e-12f) {
    n = (struct swat3_vec3){0};
    for (unsigned i = 0; i < nv; ++i) {
      const struct swat3_vec3 a = verts[indices[i]];
      const struct swat3_vec3 b = verts[indices[(i + 1) % nv]];
      n.x += (a.y - b.y) * (a.z + b.z);
      n.y += (a.z - b.z) * (a.x + b.x);
      n.z += (a.x - b.x) * (a.y + b.y);
    }
  }

  const float nx = fabsf(n.x), ny = fabsf(n.y), nz = fabsf(n.z);
  const int drop_x = nx >= ny && nx >= nz;
  const int drop_y = !drop_x && ny >= nz;
  for (unsigned i = 0; i < nv; ++i) {
    const struct swat3_vec3 v = verts[indices[i]];
    points[i] = (struct obb_poly_point){drop_x ? v.y : v.x, drop_x || drop_y ? v.z : v.y};
  }
  double area = 0.0;
  for (unsigned i = 1; i + 1 < nv; ++i)
    area += obb_poly_turn(points[0], points[i], points[i + 1]);
  const int winding = (area > 0.0) - (area < 0.0);
  if (!winding)
    return 0;

  if (nv > 3)
    for (unsigned i = 0; i < nv; ++i)
      if (winding * obb_poly_turn(points[(i + nv - 1) % nv], points[i],
                                 points[(i + 1) % nv]) < 0.0)
        return obb_poly_ear_clip(points, indices, nv, winding, tris);

  unsigned ntris = 0;
  for (unsigned i = 1; i + 1 < nv; ++i) {
    if (obb_poly_turn(points[0], points[i], points[i + 1]) == 0.0)
      continue;
    *tris++ = indices[0];
    *tris++ = indices[i];
    *tris++ = indices[i + 1];
    ++ntris;
  }
  return ntris;
}

static void *obb_grow_buffer(void *buf, size_t *capacity, size_t need, size_t stride)
{
  if (need <= *capacity)
    return buf;
  const size_t limit = SIZE_MAX / stride;
  if (need > limit)
    return NULL;
  const size_t grown = *capacity <= limit / 2 ? *capacity * 2 : limit;
  const size_t next = grown > need ? grown : need;
  void *new_buf = realloc(buf, next * stride);
  if (new_buf)
    *capacity = next;
  return new_buf;
}

static struct swat3_vec3 poly_fallback_normal(const struct swat3_vec3 *verts,
                                             const uint32_t *indices, unsigned nv,
                                             struct swat3_vec3 n)
{
  if (n.x * n.x + n.y * n.y + n.z * n.z > 1e-12f)
    return n;
  n = (struct swat3_vec3){0};
  for (unsigned i = 0; i < nv; ++i) {
    const struct swat3_vec3 curr = verts[indices[i]];
    const struct swat3_vec3 next = verts[indices[(i + 1) % nv]];
    n.x += (curr.y - next.y) * (curr.z + next.z);
    n.y += (curr.z - next.z) * (curr.x + next.x);
    n.z += (curr.x - next.x) * (curr.y + next.y);
  }
  return n;
}

void swat3_sim_cache_poly_triangulations(struct swat3_sim *sim)
{
  clear_poly_triangulations(sim);
  const struct swat3_scn *scn = &sim->scn;
  if (!scn->npolys || !scn->polys || !scn->verts || !scn->indices)
    return;
  struct swat3_poly_tri_span *spans = calloc(scn->npolys, sizeof *spans);
  uint8_t *seen = calloc(scn->npolys, 1);
  struct obb_poly_point *points = NULL;
  uint32_t *tris = NULL;
  size_t points_cap = 0, tri_cap = 0, used = 0;
  if (!spans || !seen)
    goto fail;

  for (uint32_t i = 0; i < sim->nfloor_surfaces; ++i)
    seen[sim->floor_surfaces[i].poly_idx] = 1;
  for (uint32_t i = 0; i < sim->nceil_surfaces; ++i)
    seen[sim->ceil_surfaces[i].poly_idx] = 1;
  for (uint32_t i = 0; i < sim->nwall_surfaces; ++i)
    seen[sim->wall_surfaces[i].poly_idx] = 1;

  for (uint32_t poly_idx = 0; poly_idx < scn->npolys; ++poly_idx) {
    if (!seen[poly_idx])
      continue;
    unsigned nv;
    const uint32_t *indices = obb_poly_indices(scn, poly_idx, &nv);
    if (!indices)
      continue;
    const size_t max_tris = (size_t)nv - 2u;
    if (max_tris > (UINT32_MAX - used) / 3u)
      goto fail;

    void *grown = obb_grow_buffer(points, &points_cap, nv, sizeof *points);
    if (!grown)
      goto fail;
    points = grown;
    grown = obb_grow_buffer(tris, &tri_cap, used + 3u * max_tris, sizeof *tris);
    if (!grown)
      goto fail;
    tris = grown;

    struct swat3_vec3 n = {0};
    const uint32_t plane_idx = scn->polys[poly_idx].plane_idx;
    if (scn->planes && plane_idx < scn->nplanes) {
      const struct swat3_plane *plane = &scn->planes[plane_idx];
      n = (struct swat3_vec3){plane->nx, plane->ny, plane->nz};
    }
    n = poly_fallback_normal(scn->verts, indices, nv, n);
    const unsigned ntris = obb_poly_triangulate(scn->verts, indices, nv, n,
                                                 points, tris + used);
    spans[poly_idx] = (struct swat3_poly_tri_span){(uint32_t)used, ntris};
    used += 3u * ntris;
  }

  sim->poly_tri_spans = spans;
  sim->npoly_tri_spans = scn->npolys;
  sim->poly_tri_indices = tris;
  sim->npoly_tri_indices = (uint32_t)used;
  free(points);
  free(seen);
  return;

fail:
  free(tris);
  free(spans);
  free(points);
  free(seen);
}

static void obb_test_tris(const struct swat3_vec3 *verts, const uint32_t *tris,
                          uint32_t ntris, obb_tri_cb test, void *ctx)
{
  for (uint32_t i = 0; i < ntris; ++i, tris += 3)
    test(verts[tris[0]], verts[tris[1]], verts[tris[2]], ctx);
}

static void obb_poly_triangulate_test(const struct swat3_vec3 *verts,
                                      const uint32_t *indices, unsigned nv,
                                      struct swat3_vec3 n, obb_tri_cb test, void *ctx)
{
  struct obb_poly_point points_stack[64], *points = points_stack;
  uint32_t tris_stack[3 * (64 - 2)], *tris = tris_stack;
  if (nv > 64) {
    points = malloc((size_t)nv * sizeof *points);
    tris = malloc(3u * ((size_t)nv - 2u) * sizeof *tris);
  }
  if (points && tris) {
    const unsigned ntris = obb_poly_triangulate(verts, indices, nv, n, points, tris);
    obb_test_tris(verts, tris, ntris, test, ctx);
  }
  if (nv > 64) {
    free(tris);
    free(points);
  }
}

static void obb_visit_poly_tris(const struct swat3_sim *sim, uint32_t poly_idx,
                                obb_tri_cb test, void *ctx)
{
  const struct swat3_scn *scn = &sim->scn;
  if (sim->poly_tri_spans && poly_idx < sim->npoly_tri_spans) {
    const struct swat3_poly_tri_span span = sim->poly_tri_spans[poly_idx];
    if (span.ntris) {
      obb_test_tris(scn->verts, sim->poly_tri_indices + span.first_idx, span.ntris, test, ctx);
      return;
    }
  }
  unsigned nv;
  const uint32_t *indices = obb_poly_indices(scn, poly_idx, &nv);
  if (!indices)
    return;
  struct swat3_vec3 n = {0};
  const uint32_t plane_idx = scn->polys[poly_idx].plane_idx;
  if (scn->planes && plane_idx < scn->nplanes) {
    const struct swat3_plane *plane = &scn->planes[plane_idx];
    n = (struct swat3_vec3){plane->nx, plane->ny, plane->nz};
  }
  n = poly_fallback_normal(scn->verts, indices, nv, n);
  obb_poly_triangulate_test(scn->verts, indices, nv, n, test, ctx);
}

struct obb_poly_sweep {
  struct swat3_vec3 n, a, dp;
  struct swat3_obb obb;
  float t0, t1, best_t;
  int hit;
};

static void obb_poly_test_tri(struct swat3_vec3 v0, struct swat3_vec3 v1,
                              struct swat3_vec3 v2, void *ctx)
{
  struct obb_poly_sweep *s = ctx;
  float ct0 = s->t0, ct1 = s->t1;
  if (clip_obb_vs_tri(v0, v1, v2, s->n, s->a, s->dp, s->obb, &ct0, &ct1, 1e-3f)) {
    s->best_t = fminf(s->best_t, ct0);
    s->hit = 1;
  }
}

static int clip_obb_vs_poly(const struct swat3_sim *sim, uint32_t poly_idx,
                            struct swat3_vec3 n, struct swat3_vec3 a,
                            struct swat3_vec3 dp, struct swat3_obb obb,
                            float *t0, float t1)
{
  struct obb_poly_sweep sweep = {n, a, dp, obb, *t0, t1, t1, 0};
  obb_visit_poly_tris(sim, poly_idx, obb_poly_test_tri, &sweep);
  if (!sweep.hit)
    return 0;
  *t0 = sweep.best_t;
  return 1;
}

static int obb_hits_wall_surface(const struct swat3_sim *sim,
                                 const struct swat3_wall_surface *wall,
                                 struct swat3_vec3 a, struct swat3_vec3 b,
                                 struct swat3_obb obb, struct swat3_vec3 ext)
{
  const struct swat3_scn *scn = &sim->scn;
  if (wall->plane_idx >= scn->nplanes)
    return 0;
  const struct swat3_vec3 dp = { b.x - a.x, b.y - a.y, b.z - a.z };
  const struct swat3_plane *pl = &scn->planes[wall->plane_idx];
  const float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist;
  const float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist;
  const float move2 = dp.x * dp.x + dp.y * dp.y + dp.z * dp.z;
  float t0 = 0.f, t1 = 1.f;
  if (!clip_slab_1d(a.x, dp.x, wall->bounds.x0 - ext.x, wall->bounds.x1 + ext.x, &t0, &t1) ||
      !clip_slab_1d(a.y, dp.y, wall->y0 - ext.y, wall->y1 + ext.y, &t0, &t1) ||
      !clip_slab_1d(a.z, dp.z, wall->bounds.z0 - ext.z, wall->bounds.z1 + ext.z, &t0, &t1) ||
      !clip_obb_vs_poly(sim, wall->poly_idx,
                           (struct swat3_vec3){pl->nx, pl->ny, pl->nz},
                           a, dp, obb, &t0, t1))
    return 0;
  if (move2 > 1e-8f && t0 == 0.f &&
      ((d0 > 1e-4f && d1 >= d0 - 1e-4f) || (d0 < -1e-4f && d1 <= d0 + 1e-4f)))
    return 0;
  return 1;
}

int swat3_sim_segment_blocked_by_wall(const struct swat3_sim *sim,
                                      struct swat3_vec3 a, struct swat3_vec3 b)
{
  if (!sim || sim->loaded != 1 || !sim->scn.planes)
    return 0;
  struct swat3_vec3 ca = { a.x, a.y + 38.0f, a.z };
  struct swat3_vec3 cb = { b.x, b.y + 38.0f, b.z };
  if (!isfinite(ca.x) || !isfinite(ca.y) || !isfinite(ca.z) ||
      !isfinite(cb.x) || !isfinite(cb.y) || !isfinite(cb.z))
    return 0;
  const float sx0 = ca.x < cb.x ? ca.x : cb.x;
  const float sx1 = ca.x > cb.x ? ca.x : cb.x;
  const float sy0 = ca.y < cb.y ? ca.y : cb.y;
  const float sy1 = ca.y > cb.y ? ca.y : cb.y;
  const float sz0 = ca.z < cb.z ? ca.z : cb.z;
  const float sz1 = ca.z > cb.z ? ca.z : cb.z;
  if (sim->wall_surfaces) {
    if (sim->wall_grid) {
      const struct swat3_move_grid *grid = sim->wall_grid;
      if (!(sx1 >= grid->bounds.x0 && sx0 <= grid->bounds.x1 &&
            sz1 >= grid->bounds.z0 && sz0 <= grid->bounds.z1))
        return 0;
      struct swat3_grid_rect rect = {
        move_grid_axis(sx0, grid->origin_x, grid->x_scale),
        move_grid_axis(sx1, grid->origin_x, grid->x_scale),
        move_grid_axis(sz0, grid->origin_z, grid->z_scale),
        move_grid_axis(sz1, grid->origin_z, grid->z_scale)
      };
      const int cells = (rect.x1 - rect.x0 + 1) * (rect.z1 - rect.z0 + 1);
      const int use_ray = cells > 9;
      const int dedup = cells > 1 && sim->nwall_surfaces <= 524288u;
      const uint32_t words = dedup ? (sim->nwall_surfaces + 63u) >> 6 : 0u;
      /* Per-query scratch sized to the map, bounded at 64 KiB. */
      uint64_t seen[words ? words : 1u];
      if (words)
        memset(seen, 0, sizeof seen);
      struct swat3_grid_ray ray = {0};
      if (use_ray) {
        /* Enclose the float interpolation used by the wall hit test. */
        const double x_pad = 4.0 * FLT_EPSILON * (fabs(ca.x) + fabs(cb.x));
        const double z_pad = 4.0 * FLT_EPSILON * (fabs(ca.z) + fabs(cb.z));
        ray.x = grid_ray_axis(((double)ca.x - grid->origin_x) * grid->x_scale,
                              ((double)cb.x - grid->origin_x) * grid->x_scale,
                              x_pad * grid->x_scale, MOVE_GRID_SIDE, rect.x0, rect.x1);
        ray.z = grid_ray_axis(((double)ca.z - grid->origin_z) * grid->z_scale,
                              ((double)cb.z - grid->origin_z) * grid->z_scale,
                              z_pad * grid->z_scale, MOVE_GRID_SIDE, rect.z0, rect.z1);
        rect = grid_ray_first(&ray);
      }
      do {
        for (int gz = rect.z0; gz <= rect.z1; gz++) {
          const uint32_t row_first = grid->offsets[gz * MOVE_GRID_SIDE + rect.x0];
          const uint32_t row_end = grid->offsets[gz * MOVE_GRID_SIDE + rect.x1 + 1];
          for (uint32_t k = row_first; k < row_end; k++) {
            const uint32_t idx = grid->surfaces[k];
            if (idx >= sim->nwall_surfaces)
              continue;
            if (dedup) {
              const uint64_t bit = UINT64_C(1) << (idx & 63u);
              if (seen[idx >> 6] & bit)
                continue;
              seen[idx >> 6] |= bit;
            }
            if (segment_hits_wall_surface(sim, &sim->wall_surfaces[idx],
                                          ca, cb, sx0, sx1, sy0, sy1, sz0, sz1))
              return 1;
          }
        }
      } while (use_ray && grid_ray_next(&ray, &rect));
      return 0;
    }
    for (uint32_t i = 0; i < sim->nwall_surfaces; i++) {
      if (segment_hits_wall_surface(sim, &sim->wall_surfaces[i],
                                    ca, cb, sx0, sx1, sy0, sy1, sz0, sz1))
        return 1;
    }
    return 0;
  }
  const struct swat3_scn *scn = &sim->scn;
  for (uint32_t i = 0; i < scn->npolys; i++) {
    const struct swat3_scn_poly *p = &scn->polys[i];
    struct swat3_wall_surface wall;
    if (!wall_surface(scn, p, &wall))
      continue;
    const struct swat3_plane *pl = &scn->planes[wall.plane_idx];
    float d0 = pl->nx * ca.x + pl->ny * ca.y + pl->nz * ca.z - pl->dist;
    float d1 = pl->nx * cb.x + pl->ny * cb.y + pl->nz * cb.z - pl->dist;
    if (!((d0 >= 0.f && d1 <= 0.f) || (d0 <= 0.f && d1 >= 0.f)))
      continue;
    float denom = d0 - d1;
    float t = (fabsf(denom) > 1e-4f) ? (d0 / denom) : 0.5f;
    if (t < 0.f) t = 0.f; else if (t > 1.f) t = 1.f;
    struct swat3_vec3 hit = {
      ca.x + (cb.x - ca.x) * t,
      ca.y + (cb.y - ca.y) * t,
      ca.z + (cb.z - ca.z) * t
    };
    if (hit.x >= wall.bounds.x0 + 5.f && hit.x <= wall.bounds.x1 - 5.f &&
        hit.y >= wall.y0 && hit.y <= wall.y1 &&
        hit.z >= wall.bounds.z0 + 5.f && hit.z <= wall.bounds.z1 - 5.f)
      return 1;
  }
  return 0;
}

/* scn.polys contains world geometry; submodels have separate polygon arrays. */
struct opaque_poly {
  struct move_bounds bounds;
  float y0, y1;
  uint32_t poly_idx;
  float plane_dist;
};

struct opaque_world_grid {
  const struct swat3_scn_poly *source;
  uint32_t npolys, count;
  uint64_t generation;
  struct opaque_poly *polys;
  struct swat3_move_grid *grid;
};
static struct opaque_world_grid opaque_cache;

static struct swat3_move_grid *build_opaque_grid(const struct opaque_poly *polys, uint32_t count)
{
  if (!count) return NULL;
  struct move_bounds bounds = polys[0].bounds;
  double sx[2048], sz[2048];
  size_t ns = 0;
  const uint32_t sample_stride = count > 2048u ? count / 2048u : 1u;
  for (uint32_t i = 1; i < count; ++i) {
    bounds.x0 = fminf(bounds.x0, polys[i].bounds.x0);
    bounds.x1 = fmaxf(bounds.x1, polys[i].bounds.x1);
    bounds.z0 = fminf(bounds.z0, polys[i].bounds.z0);
    bounds.z1 = fmaxf(bounds.z1, polys[i].bounds.z1);
  }
  for (uint32_t i = 0; i < count && ns < 2048u; i += sample_stride) {
    const struct move_bounds *b = &polys[i].bounds;
    sx[ns] = 0.5 * ((double)b->x0 + b->x1);
    sz[ns] = 0.5 * ((double)b->z0 + b->z1);
    ns++;
  }
  double origin_x, origin_z, span_x, span_z;
  swat3_grid_focus_range(sx, ns, bounds.x0, bounds.x1, &origin_x, &span_x);
  swat3_grid_focus_range(sz, ns, bounds.z0, bounds.z1, &origin_z, &span_z);
  const double xs = span_x > 0.0 ? MOVE_GRID_SIDE / span_x : 0.0;
  const double zs = span_z > 0.0 ? MOVE_GRID_SIDE / span_z : 0.0;
  uint32_t *offsets = calloc(MOVE_GRID_CELLS + 1, sizeof *offsets);
  if (!offsets) return NULL;
  uint64_t refs = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const struct move_bounds *b = &polys[i].bounds;
    const unsigned x0 = move_grid_axis(b->x0, origin_x, xs), x1 = move_grid_axis(b->x1, origin_x, xs);
    const unsigned z0 = move_grid_axis(b->z0, origin_z, zs), z1 = move_grid_axis(b->z1, origin_z, zs);
    refs += (x1-x0+1u)*(z1-z0+1u);
    if (refs > UINT32_MAX || refs > (SIZE_MAX-sizeof(struct swat3_move_grid))/sizeof(uint32_t)) {
      free(offsets);
      return NULL;
    }
    for (unsigned z = z0; z <= z1; ++z)
      for (unsigned x = x0; x <= x1; ++x) ++offsets[z*MOVE_GRID_SIDE+x+1];
  }
  for (unsigned i = 1; i <= MOVE_GRID_CELLS; ++i) offsets[i] += offsets[i-1];
  struct swat3_move_grid *grid = malloc(sizeof *grid + (size_t)refs * sizeof *grid->surfaces);
  if (!grid) {
    free(offsets);
    return NULL;
  }
  grid->bounds = bounds;
  grid->origin_x = origin_x;
  grid->origin_z = origin_z;
  grid->x_scale = xs;
  grid->z_scale = zs;
  memcpy(grid->offsets, offsets, (MOVE_GRID_CELLS + 1) * sizeof *offsets);
  for (uint32_t i = 0; i < count; ++i) {
    const struct move_bounds *b = &polys[i].bounds;
    const unsigned x0 = move_grid_axis(b->x0, origin_x, xs), x1 = move_grid_axis(b->x1, origin_x, xs);
    const unsigned z0 = move_grid_axis(b->z0, origin_z, zs), z1 = move_grid_axis(b->z1, origin_z, zs);
    for (unsigned z = z0; z <= z1; ++z)
      for (unsigned x = x0; x <= x1; ++x) grid->surfaces[offsets[z*MOVE_GRID_SIDE+x]++] = i;
  }
  free(offsets);
  return grid;
}

static int opaque_tex_name(const char *name)
{
  static const char *const excluded[] = {
    "tool", "portal", "hint", "skip", "clip", "nodraw", "trigger", "windowbox",
    "sky", "mirror", "water", "transparent", "glass", "window", "fence", "grate",
    "bars", "chain", "wire", "screen", "net", "mesh", "plant", "foliage", "bush",
    "tree", "leaf", "leaves", "grill", "vent", "rail", "ladder", "sign"
  };
  if (!name[0]) return 0;
  for (size_t i = 0; i < sizeof excluded / sizeof excluded[0]; ++i)
    if (sm_icontains(name, excluded[i])) return 0;
  return 1;
}

static int opaque_poly_box(const struct swat3_scn *scn, uint32_t i, struct opaque_poly *op)
{
  const struct swat3_scn_poly *p = &scn->polys[i];
  if (p->num_verts < 3 || p->plane_idx >= scn->nplanes || p->alpha < 255u ||
      (p->flags & (SWAT3_SCN_SURFACE_REFLECTIVE | SWAT3_SCN_SURFACE_NOCLIP)) ||
      !opaque_tex_name(p->tex_name) || p->first_corner > scn->ncorners ||
      p->num_verts > scn->ncorners - p->first_corner)
    return 0;
  const uint32_t vi0 = scn->indices[p->first_corner];
  if (vi0 >= scn->nverts) return 0;
  const struct swat3_vec3 v0 = scn->verts[vi0];
  const struct swat3_plane *pl = &scn->planes[p->plane_idx];
  if (!isfinite(v0.x) || !isfinite(v0.y) || !isfinite(v0.z)) return 0;
  struct opaque_poly box = {{INFINITY, -INFINITY, INFINITY, -INFINITY},
                            INFINITY, -INFINITY, i, 0.0f};
  box.plane_dist = pl->nx * v0.x + pl->ny * v0.y + pl->nz * v0.z;
  if (!isfinite(box.plane_dist)) return 0;
  for (uint32_t k = 0; k < p->num_verts; ++k) {
    const uint32_t vi = scn->indices[p->first_corner + k];
    if (vi >= scn->nverts) return 0;
    const struct swat3_vec3 v = scn->verts[vi];
    if (!isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z)) return 0;
    box.bounds.x0 = fminf(box.bounds.x0, v.x); box.bounds.x1 = fmaxf(box.bounds.x1, v.x);
    box.bounds.z0 = fminf(box.bounds.z0, v.z); box.bounds.z1 = fmaxf(box.bounds.z1, v.z);
    box.y0 = fminf(box.y0, v.y); box.y1 = fmaxf(box.y1, v.y);
  }
  *op = box;
  return 1;
}

static int opaque_poly_hit(const struct swat3_scn *scn, const struct opaque_poly *op,
                           struct swat3_vec3 a, struct swat3_vec3 b,
                           float sx0, float sx1, float sy0, float sy1, float sz0, float sz1)
{
  if (op->bounds.x1 < sx0 || op->bounds.x0 > sx1 || op->y1 < sy0 || op->y0 > sy1 ||
      op->bounds.z1 < sz0 || op->bounds.z0 > sz1) return 0;
  const struct swat3_scn_poly *p = &scn->polys[op->poly_idx];
  const struct swat3_plane *pl = &scn->planes[p->plane_idx];
  const float d0 = pl->nx*a.x + pl->ny*a.y + pl->nz*a.z - op->plane_dist;
  const float d1 = pl->nx*b.x + pl->ny*b.y + pl->nz*b.z - op->plane_dist;
  if (!((d0 > 0.01f && d1 < -0.01f) || (d0 < -0.01f && d1 > 0.01f))) return 0;
  const float t = d0 / (d0 - d1);
  if (t <= 0.01f || t >= 0.99f) return 0;
  const struct swat3_vec3 h = {a.x + (b.x-a.x)*t, a.y + (b.y-a.y)*t,
                               a.z + (b.z-a.z)*t};
  const float nx = fabsf(pl->nx), ny = fabsf(pl->ny), nz = fabsf(pl->nz);
  const int drop_x = nx >= ny && nx >= nz, drop_y = !drop_x && ny >= nz;
  const double hx = drop_x ? h.y : h.x, hy = (drop_x || drop_y) ? h.z : h.y;
  int inside = 0;
  for (uint32_t k = 0; k < p->num_verts; ++k) {
    const struct swat3_vec3 v = scn->verts[scn->indices[p->first_corner + k]];
    const struct swat3_vec3 w = scn->verts[scn->indices[p->first_corner + (k+1u)%p->num_verts]];
    const double vx = drop_x ? v.y : v.x, vy = (drop_x || drop_y) ? v.z : v.y;
    const double wx = drop_x ? w.y : w.x, wy = (drop_x || drop_y) ? w.z : w.y;
    const double cross = (hx-vx)*(wy-vy) - (hy-vy)*(wx-vx);
    if (cross == 0.0 && hx >= fmin(vx, wx) && hx <= fmax(vx, wx) &&
        hy >= fmin(vy, wy) && hy <= fmax(vy, wy)) return 1;
    if ((vy > hy) != (wy > hy) && hx < vx + (hy-vy)*(wx-vx)/(wy-vy)) inside = !inside;
  }
  return inside;
}

void swat3_sim_prepare_opaque_ray_grid(const struct swat3_sim *sim)
{
  struct opaque_world_grid *c = &opaque_cache;
  if (!sim || sim->loaded != 1 || !sim->scn.planes || !sim->scn.polys ||
      !sim->scn.indices || !sim->scn.verts) return;
  const struct swat3_scn *scn = &sim->scn;
  struct opaque_world_grid cache = *c;
  if (cache.source != scn->polys || cache.npolys != scn->npolys ||
      cache.generation != sim->scene_generation) {
    free(cache.polys); free(cache.grid);
    cache = (struct opaque_world_grid){0};
    cache.source = scn->polys; cache.npolys = scn->npolys;
    cache.generation = sim->scene_generation;
    cache.polys = calloc(scn->npolys, sizeof *cache.polys);
    if (cache.polys) {
      for (uint32_t i = 0; i < scn->npolys; ++i)
        if (opaque_poly_box(scn, i, &cache.polys[cache.count])) ++cache.count;
      cache.grid = build_opaque_grid(cache.polys, cache.count);
    }
    *c = cache;
  }
}

int swat3_sim_ray_blocked_opaque(const struct swat3_sim *sim,
                                 struct swat3_vec3 a, struct swat3_vec3 b)
{
  if (!sim || sim->loaded != 1 || !sim->scn.planes || !sim->scn.polys ||
      !sim->scn.indices || !sim->scn.verts || !isfinite(a.x) || !isfinite(a.y) ||
      !isfinite(a.z) || !isfinite(b.x) || !isfinite(b.y) || !isfinite(b.z)) return 0;
  const struct swat3_scn *scn = &sim->scn;
  if (opaque_cache.source != scn->polys || opaque_cache.npolys != scn->npolys ||
      opaque_cache.generation != sim->scene_generation)
    swat3_sim_prepare_opaque_ray_grid(sim);
  const struct opaque_world_grid cache = opaque_cache;
  const float sx0 = fminf(a.x,b.x), sx1 = fmaxf(a.x,b.x);
  const float sy0 = fminf(a.y,b.y), sy1 = fmaxf(a.y,b.y);
  const float sz0 = fminf(a.z,b.z), sz1 = fmaxf(a.z,b.z);
  if (!cache.grid) {
    for (uint32_t i = 0; i < (cache.polys ? cache.count : scn->npolys); ++i) {
      struct opaque_poly box;
      const struct opaque_poly *op = cache.polys ? &cache.polys[i] : &box;
      if ((!cache.polys && !opaque_poly_box(scn, i, &box))) continue;
      if (opaque_poly_hit(scn, op, a,b,sx0,sx1,sy0,sy1,sz0,sz1)) return 1;
    }
    return 0;
  }
  const struct swat3_move_grid *grid = cache.grid;
  if (sx1 < grid->bounds.x0 || sx0 > grid->bounds.x1 ||
      sz1 < grid->bounds.z0 || sz0 > grid->bounds.z1) return 0;
  uint64_t seen[8192];
  if (cache.count <= 524288u)
    memset(seen, 0, ((cache.count + 63u) >> 6) * sizeof *seen);
  struct swat3_grid_rect rect = {
    move_grid_axis(sx0, grid->origin_x, grid->x_scale),
    move_grid_axis(sx1, grid->origin_x, grid->x_scale),
    move_grid_axis(sz0, grid->origin_z, grid->z_scale),
    move_grid_axis(sz1, grid->origin_z, grid->z_scale)
  };
  const int use_ray = (rect.x1-rect.x0+1)*(rect.z1-rect.z0+1) > 9;
  struct swat3_grid_ray ray = {0};
  if (use_ray) {
    const double xp = 4.0 * FLT_EPSILON * (fabs(a.x) + fabs(b.x));
    const double zp = 4.0 * FLT_EPSILON * (fabs(a.z) + fabs(b.z));
    ray.x = grid_ray_axis(((double)a.x-grid->origin_x)*grid->x_scale,
                          ((double)b.x-grid->origin_x)*grid->x_scale,
                          xp*grid->x_scale, MOVE_GRID_SIDE, rect.x0, rect.x1);
    ray.z = grid_ray_axis(((double)a.z-grid->origin_z)*grid->z_scale,
                          ((double)b.z-grid->origin_z)*grid->z_scale,
                          zp*grid->z_scale, MOVE_GRID_SIDE, rect.z0, rect.z1);
    rect = grid_ray_first(&ray);
  }
  do {
    for (int z = rect.z0; z <= rect.z1; ++z)
      for (uint32_t k = grid->offsets[z*MOVE_GRID_SIDE+rect.x0];
           k < grid->offsets[z*MOVE_GRID_SIDE+rect.x1+1]; ++k) {
        const uint32_t id = grid->surfaces[k];
        if (cache.count <= 524288u) {
          const uint64_t bit = UINT64_C(1) << (id & 63u);
          if (seen[id >> 6] & bit) continue;
          seen[id >> 6] |= bit;
        }
        if (opaque_poly_hit(scn, &cache.polys[id], a,b,sx0,sx1,sy0,sy1,sz0,sz1)) return 1;
      }
  } while (use_ray && grid_ray_next(&ray, &rect));
  return 0;
}

static int obb_hits_ceil_surface(const struct swat3_sim *sim,
                                 const struct swat3_floor_surface *ceil,
                                 struct swat3_vec3 a, struct swat3_vec3 b,
                                 struct swat3_vec3 dp, float move2,
                                 struct swat3_obb obb, struct swat3_vec3 ext)
{
  const float d0 = a.y - ceil->height, d1 = b.y - ceil->height;
  float t0 = 0.f, t1 = 1.f;
  if (!clip_slab_1d(a.x, dp.x, ceil->bounds.x0 - ext.x, ceil->bounds.x1 + ext.x, &t0, &t1) ||
      !clip_slab_1d(a.y, dp.y, ceil->height - ext.y, ceil->height + ext.y, &t0, &t1) ||
      !clip_slab_1d(a.z, dp.z, ceil->bounds.z0 - ext.z, ceil->bounds.z1 + ext.z, &t0, &t1) ||
      !clip_obb_vs_poly(sim, ceil->poly_idx, (struct swat3_vec3){0.f, 1.f, 0.f},
                        a, dp, obb, &t0, t1))
    return 0;
  if (move2 > 1e-8f && t0 == 0.f &&
      ((d0 < -1e-4f && d1 <= d0 + 1e-4f) || (d0 > 1e-4f && d1 >= d0 - 1e-4f)))
    return 0;
  return 1;
}

int swat3_sim_obb_blocked_by_world(const struct swat3_sim *sim,
                                   struct swat3_vec3 a, struct swat3_vec3 b,
                                   struct swat3_obb obb)
{
  const struct swat3_vec3 ext = obb_aabb_ext(obb);
  if (!sim || sim->loaded != 1 ||
      !isfinite(a.x) || !isfinite(a.y) || !isfinite(a.z) ||
      !isfinite(b.x) || !isfinite(b.y) || !isfinite(b.z) ||
      !isfinite(ext.x) || !isfinite(ext.y) || !isfinite(ext.z) ||
      ext.x < 0.f || ext.y < 0.f || ext.z < 0.f)
    return 0;
  const struct swat3_vec3 lo = {
    fminf(a.x, b.x) - ext.x, fminf(a.y, b.y) - ext.y, fminf(a.z, b.z) - ext.z
  };
  const struct swat3_vec3 hi = {
    fmaxf(a.x, b.x) + ext.x, fmaxf(a.y, b.y) + ext.y, fmaxf(a.z, b.z) + ext.z
  };
  const struct swat3_vec3 dp = { b.x - a.x, b.y - a.y, b.z - a.z };
  const float move2 = dp.x * dp.x + dp.y * dp.y + dp.z * dp.z;
  const struct swat3_scn *scn = &sim->scn;
  if (sim->ceil_surfaces && sim->ceil_grid) {
    const struct swat3_move_grid *grid = sim->ceil_grid;
    if (hi.x >= grid->bounds.x0 && lo.x <= grid->bounds.x1 &&
        hi.z >= grid->bounds.z0 && lo.z <= grid->bounds.z1) {
      const unsigned gx0 = move_grid_axis(lo.x, grid->origin_x, grid->x_scale);
      const unsigned gx1 = move_grid_axis(hi.x, grid->origin_x, grid->x_scale);
      const unsigned gz0 = move_grid_axis(lo.z, grid->origin_z, grid->z_scale);
      const unsigned gz1 = move_grid_axis(hi.z, grid->origin_z, grid->z_scale);
      for (unsigned gz = gz0; gz <= gz1; gz++) {
        for (unsigned gx = gx0; gx <= gx1; gx++) {
          const unsigned cell = gz * MOVE_GRID_SIDE + gx;
          for (uint32_t k = grid->offsets[cell]; k < grid->offsets[cell + 1]; k++) {
            const uint32_t idx = grid->surfaces[k];
            if (idx >= sim->nceil_surfaces)
              continue;
            const struct swat3_floor_surface *ceil = &sim->ceil_surfaces[idx];
            /* Test each surface in its first cell inside the query rectangle. */
            if ((gz > gz0 && move_grid_axis(ceil->bounds.z0, grid->origin_z, grid->z_scale) != gz) ||
                (gx > gx0 && move_grid_axis(ceil->bounds.x0, grid->origin_x, grid->x_scale) != gx))
              continue;
            if (obb_hits_ceil_surface(sim, ceil, a, b, dp, move2, obb, ext))
              return 1;
          }
        }
      }
    }
  } else if (sim->ceil_surfaces) {
    for (uint32_t i = 0; i < sim->nceil_surfaces; i++) {
      if (obb_hits_ceil_surface(sim, &sim->ceil_surfaces[i], a, b, dp, move2, obb, ext))
        return 1;
    }
  } else if (scn->polys && scn->planes && scn->verts && scn->indices) {
    for (uint32_t i = 0; i < scn->npolys; i++) {
      struct swat3_floor_surface ceil;
      if (ceil_surface(scn, i, &scn->polys[i], &ceil) &&
          obb_hits_ceil_surface(sim, &ceil, a, b, dp, move2, obb, ext))
        return 1;
    }
  }

  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *d = &sim->doors[i];
    if (swat3_door_is_deleted(d))
      continue;
    const struct swat3_scn_submodel *sm =
      scn->submodels && d->submodel_idx >= 0 && (uint32_t)d->submodel_idx < scn->nsubmodels
        ? &scn->submodels[d->submodel_idx] : NULL;
    float t0 = 0.f, t1 = 1.f;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      if (!sm)
        continue;
      const struct swat3_vec3 ofs = swat3_door_offset(d);
      const struct swat3_vec3 bc = {
        0.5f * (sm->bmin.x + sm->bmax.x) + ofs.x,
        0.5f * (sm->bmin.y + sm->bmax.y) + ofs.y,
        0.5f * (sm->bmin.z + sm->bmax.z) + ofs.z
      };
      const struct swat3_vec3 bhe = {
        0.5f * (sm->bmax.x - sm->bmin.x),
        0.5f * (sm->bmax.y - sm->bmin.y),
        0.5f * (sm->bmax.z - sm->bmin.z)
      };
      const struct swat3_vec3 bx = {1, 0, 0}, by = {0, 1, 0}, bz = {0, 0, 1};
      if (!clip_obb_vs_obb(a, dp, obb, bc, bx, by, bz, bhe, &t0, &t1))
        continue;
      if (move2 > 1e-8f && t0 == 0.f &&
          obb_moving_out_of_box(a, dp, obb, bc, bx, by, bz, bhe))
        continue;
      return 1;
    }

    const struct swat3_vec3 p0 = d->hinge;
    const float rad = d->open_deg * (3.14159265f / 180.f);
    const float co = cosf(rad), sn = sinf(rad);
    const float dx = d->latch.x - p0.x, dz = d->latch.z - p0.z;
    const float vx = dx * co - dz * sn, vz = dx * sn + dz * co;
    const float len = hypotf(vx, vz);
    if (len < 1.f)
      continue;
    const float y0 = sm ? sm->bmin.y : p0.y;
    const float y1 = sm ? sm->bmax.y : p0.y + 84.f;
    const struct swat3_vec3 bc = {p0.x + 0.5f * vx, 0.5f * (y0 + y1), p0.z + 0.5f * vz};
    const struct swat3_vec3 bx = {vx / len, 0, vz / len};
    const struct swat3_vec3 by = {0, 1, 0}, bz = {-bx.z, 0, bx.x};
    const struct swat3_vec3 bhe = {0.5f * len, 0.5f * (y1 - y0), 2.f};
    if (!clip_obb_vs_obb(a, dp, obb, bc, bx, by, bz, bhe, &t0, &t1))
      continue;
    if (move2 > 1e-8f && t0 == 0.f &&
        obb_moving_out_of_box(a, dp, obb, bc, bx, by, bz, bhe))
      continue;
    return 1;
  }
  if (!scn->planes)
    return 0;
  if (!sim->wall_surfaces) {
    for (uint32_t i = 0; i < scn->npolys; i++) {
      struct swat3_wall_surface wall;
      if (wall_surface(scn, &scn->polys[i], &wall) &&
          obb_hits_wall_surface(sim, &wall, a, b, obb, ext))
        return 1;
    }
  } else if (sim->wall_grid) {
    const struct swat3_move_grid *grid = sim->wall_grid;
    if (!(hi.x >= grid->bounds.x0 && lo.x <= grid->bounds.x1 &&
          hi.z >= grid->bounds.z0 && lo.z <= grid->bounds.z1))
      return 0;
    const unsigned gx0 = move_grid_axis(lo.x, grid->origin_x, grid->x_scale);
    const unsigned gx1 = move_grid_axis(hi.x, grid->origin_x, grid->x_scale);
    const unsigned gz0 = move_grid_axis(lo.z, grid->origin_z, grid->z_scale);
    const unsigned gz1 = move_grid_axis(hi.z, grid->origin_z, grid->z_scale);
    for (unsigned gz = gz0; gz <= gz1; gz++) {
      const uint32_t first = grid->offsets[gz * MOVE_GRID_SIDE + gx0];
      const uint32_t end = grid->offsets[gz * MOVE_GRID_SIDE + gx1 + 1];
      for (uint32_t k = first; k < end; k++) {
        const uint32_t idx = grid->surfaces[k];
        if (idx < sim->nwall_surfaces &&
            obb_hits_wall_surface(sim, &sim->wall_surfaces[idx], a, b, obb, ext))
          return 1;
      }
    }
  } else {
    for (uint32_t i = 0; i < sim->nwall_surfaces; i++) {
      if (obb_hits_wall_surface(sim, &sim->wall_surfaces[i], a, b, obb, ext))
        return 1;
    }
  }
  return 0;
}

static void obb_quat_normalize(float q[4])
{
  double len2 = 0.0;
  for (unsigned i = 0; i < 4; ++i)
    len2 += (double)q[i] * q[i];
  if (!isfinite(len2) || len2 <= 1e-12f) {
    q[0] = q[1] = q[2] = 0.f;
    q[3] = 1.f;
    return;
  }
  const float inv_len = (float)(1.0 / sqrt(len2));
  for (unsigned i = 0; i < 4; ++i)
    q[i] *= inv_len;
}

static void obb_quat_nlerp(const float q0[4], const float q1[4], float t, float out[4])
{
  const float qdot = q0[0] * q1[0] + q0[1] * q1[1] + q0[2] * q1[2] + q0[3] * q1[3];
  const float sign = qdot < 0.f ? -1.f : 1.f;
  for (unsigned i = 0; i < 4; ++i)
    out[i] = q0[i] + (sign * q1[i] - q0[i]) * t;
  obb_quat_normalize(out);
}

static struct swat3_obb obb_from_quat(const float q[4], struct swat3_vec3 he)
{
  const float x = q[0], y = q[1], z = q[2], w = q[3];
  return (struct swat3_obb){
    .rx = {1.f - 2.f * (y * y + z * z), 2.f * (x * y + w * z), 2.f * (x * z - w * y)},
    .ry = {2.f * (x * y - w * z), 1.f - 2.f * (x * x + z * z), 2.f * (y * z + w * x)},
    .rz = {2.f * (x * z + w * y), 2.f * (y * z - w * x), 1.f - 2.f * (x * x + y * y)},
    .he = he
  };
}

static struct swat3_obb obb_sweep_pose(struct swat3_obb_sweep sw, float t, float *out_ey)
{
  float q[4];
  obb_quat_nlerp(sw.q0, sw.q1, t, q);
  const struct swat3_obb obb = obb_from_quat(q, sw.he);
  if (out_ey)
    *out_ey = obb_proj_radius(obb, (struct swat3_vec3){0.f, 1.f, 0.f});
  return obb;
}

struct obb_floor_sweep {
  struct swat3_obb_sweep sweep;
  struct swat3_vec3 a, b, dp;
  struct swat3_obb padded_obb, obb1;
  float t0, t1, height, ey1, yb0, yb1, lip_y;
  float best_contact_t, best_move_t;
  int landing, hit;
};

static float obb_floor_gap(const struct obb_floor_sweep *s, float t)
{
  float ey;
  obb_sweep_pose(s->sweep, t, &ey);
  return (s->a.y + s->dp.y * t) - ey - s->height;
}

static int obb_floor_find_crossing(const struct obb_floor_sweep *s,
                                   float t_lo, float t_hi, float *out_t)
{
  if (s->lip_y <= fabsf(s->dp.y) + 1e-6f) {
    const float g0 = obb_floor_gap(s, t_lo), g1 = obb_floor_gap(s, t_hi);
    if (g0 <= 0.f) {
      *out_t = t_lo;
      return 1;
    }
    if (g1 > 0.f)
      return 0;
    *out_t = t_lo + (t_hi - t_lo) * (g0 / (g0 - g1));
    return 1;
  }

  /* At most 14 bisections reach the width limit, so 32 slots suffice. */
  float stk_lo[32] = {t_lo}, stk_hi[32] = {t_hi};
  int sp = 1;
  for (unsigned i = 0; sp > 0 && i < 256; ++i) {
    --sp;
    const float lo = stk_lo[sp], hi = stk_hi[sp];
    const float mid = 0.5f * (lo + hi), half = 0.5f * (hi - lo);
    const float gm = obb_floor_gap(s, mid);
    if (hi - lo <= 1e-4f) {
      if (gm <= 0.f) {
        *out_t = mid;
        return 1;
      }
      if (obb_floor_gap(s, hi) <= 0.f) {
        *out_t = hi;
        return 1;
      }
      continue;
    }
    if (gm > 0.f) {
      if (gm - s->lip_y * half > 0.f)
        continue;
      stk_lo[sp] = mid;
      stk_hi[sp++] = hi;
    }
    stk_lo[sp] = lo;
    stk_hi[sp++] = mid;
  }
  return 0;
}

static int obb_floor_find_rise(const struct obb_floor_sweep *s, float *out_t)
{
  if (s->lip_y <= fabsf(s->dp.y) + 1e-6f)
    return 0;

  float stk_lo[32] = {0.f}, stk_hi[32] = {1.f};
  int sp = 1;
  for (unsigned i = 0; sp > 0 && i < 256; ++i) {
    --sp;
    const float lo = stk_lo[sp], hi = stk_hi[sp];
    const float mid = 0.5f * (lo + hi), half = 0.5f * (hi - lo);
    const float gm = obb_floor_gap(s, mid);
    if (gm + s->lip_y * half <= 1e-3f)
      continue;
    if (hi - lo <= 1e-4f) {
      if (gm > 1e-3f) {
        *out_t = mid;
        return 1;
      }
      if (hi < 1.f && obb_floor_gap(s, hi) > 1e-3f) {
        *out_t = hi;
        return 1;
      }
      continue;
    }
    if (gm <= 1e-3f) {
      stk_lo[sp] = mid;
      stk_hi[sp++] = hi;
    }
    stk_lo[sp] = lo;
    stk_hi[sp++] = mid;
  }
  return 0;
}

static void obb_floor_test_tri(struct swat3_vec3 v0, struct swat3_vec3 v1,
                               struct swat3_vec3 v2, void *ctx)
{
  struct obb_floor_sweep *s = ctx;
  const struct swat3_vec3 n = {0.f, 1.f, 0.f};
  float ct0 = s->t0, ct1 = s->t1;
  if (!clip_obb_vs_tri(v0, v1, v2, n, s->a, s->dp, s->padded_obb, &ct0, &ct1, 1e-2f))
    return;
  if (!s->landing) {
    s->best_contact_t = fminf(s->best_contact_t, ct0);
    s->best_move_t = s->best_contact_t;
    s->hit = 1;
    return;
  }

  const float h = s->height;
  const struct swat3_vec3 stationary = {0};
  float cand_ct, cand_mt;
  const int starts_near_or_below = s->yb0 <= h + 1e-3f;
  const int ends_near_or_below = s->yb1 <= h + 0.5f;
  const float step_tol = (s->yb1 > s->yb0 + 1e-4f || s->dp.y > 1e-3f) ? 1e-2f : 2.f;
  if (starts_near_or_below && ends_near_or_below && s->yb0 >= h - step_tol &&
      !(s->yb0 < h - 1e-2f && s->dp.y < -1e-2f)) {
    const struct swat3_vec3 p_hit = {s->b.x, h + s->ey1, s->b.z};
    float z0 = 0.f, z1 = 1.f;
    if (!clip_obb_vs_tri(v0, v1, v2, n, p_hit, stationary, s->obb1, &z0, &z1, 1e-2f))
      return;
    cand_ct = 0.f;
    cand_mt = 1.f;
  } else {
    float t_lo = 0.f;
    if (starts_near_or_below) {
      if (ends_near_or_below || s->yb0 < h - 1e-2f) {
        if (!obb_floor_find_rise(s, &t_lo))
          return;
      } else {
        if (s->lip_y <= fabsf(s->dp.y) + 1e-6f)
          return;
        t_lo = 1e-3f;
      }
    }
    float t_cross;
    if (!obb_floor_find_crossing(s, t_lo, 1.f, &t_cross))
      return;
    cand_ct = INFINITY;
    if (t_cross >= ct0 - 1e-4f && t_cross <= ct1 + 1e-4f) {
      float ey_cross;
      const struct swat3_obb obb_cross = obb_sweep_pose(s->sweep, t_cross, &ey_cross);
      const struct swat3_vec3 p_cross = {
        s->a.x + s->dp.x * t_cross, h + ey_cross, s->a.z + s->dp.z * t_cross
      };
      float z0 = 0.f, z1 = 1.f;
      if (clip_obb_vs_tri(v0, v1, v2, n, p_cross, stationary, obb_cross, &z0, &z1, 1e-2f))
        cand_ct = t_cross;
    }
    if (!isfinite(cand_ct)) {
      /* The box can enter the triangle laterally while still spanning its plane. */
      const float lat_lo = fmaxf(t_cross, ct0), lat_hi = fminf(ct1, 1.f);
      if (lat_lo > lat_hi)
        return;
      const float rot_rate = fmaxf(0.f, s->lip_y - fabsf(s->dp.y));
      if (rot_rate <= 1e-6f) {
        const float span = lat_hi - lat_lo;
        const struct swat3_vec3 p_lo = {
          s->a.x + s->dp.x * lat_lo, s->a.y + s->dp.y * lat_lo, s->a.z + s->dp.z * lat_lo
        };
        const struct swat3_vec3 dp_sub = {s->dp.x * span, s->dp.y * span, s->dp.z * span};
        float st0 = 0.f, st1 = 1.f;
        if (clip_obb_vs_tri(v0, v1, v2, n, p_lo, dp_sub, s->obb1, &st0, &st1, 1e-2f))
          cand_ct = lat_lo + span * st0;
      } else {
        float stk_lo[32] = {lat_lo}, stk_hi[32] = {lat_hi};
        int sp = 1;
        for (unsigned i = 0; sp > 0 && i < 256; ++i) {
          --sp;
          const float lo = stk_lo[sp], hi = stk_hi[sp];
          const float mid = 0.5f * (lo + hi), span = hi - lo;
          const float sub_pad = rot_rate * (0.5f * span);
          struct swat3_obb sub_obb = obb_sweep_pose(s->sweep, mid, NULL);
          sub_obb.he.x += sub_pad;
          sub_obb.he.y += sub_pad;
          sub_obb.he.z += sub_pad;
          const struct swat3_vec3 p_lo = {
            s->a.x + s->dp.x * lo, s->a.y + s->dp.y * lo, s->a.z + s->dp.z * lo
          };
          const struct swat3_vec3 dp_sub = {s->dp.x * span, s->dp.y * span, s->dp.z * span};
          float st0 = 0.f, st1 = 1.f;
          if (!clip_obb_vs_tri(v0, v1, v2, n, p_lo, dp_sub, sub_obb, &st0, &st1, 1e-2f))
            continue;
          if (span <= 1e-3f) {
            const struct swat3_vec3 p_mid = {
              s->a.x + s->dp.x * mid, s->a.y + s->dp.y * mid, s->a.z + s->dp.z * mid
            };
            const struct swat3_obb obb_mid = obb_sweep_pose(s->sweep, mid, NULL);
            float z0 = 0.f, z1 = 1.f;
            if (clip_obb_vs_tri(v0, v1, v2, n, p_mid, stationary, obb_mid, &z0, &z1, 1e-2f)) {
              cand_ct = mid;
              break;
            }
            const struct swat3_vec3 p_hi = {
              s->a.x + s->dp.x * hi, s->a.y + s->dp.y * hi, s->a.z + s->dp.z * hi
            };
            const struct swat3_obb obb_hi = obb_sweep_pose(s->sweep, hi, NULL);
            z0 = 0.f;
            z1 = 1.f;
            if (clip_obb_vs_tri(v0, v1, v2, n, p_hi, stationary, obb_hi, &z0, &z1, 1e-2f)) {
              cand_ct = hi;
              break;
            }
          } else if (sp + 2 <= 32) {
            stk_lo[sp] = mid;
            stk_hi[sp++] = hi;
            stk_lo[sp] = lo;
            stk_hi[sp++] = mid;
          }
        }
      }
      if (!isfinite(cand_ct))
        return;
    }
    cand_mt = cand_ct;
  }

  if (!s->hit || cand_ct < s->best_contact_t) {
    s->best_contact_t = cand_ct;
    s->best_move_t = cand_mt;
    s->hit = 1;
  }
}

int swat3_sim_obb_find_floor_y(const struct swat3_sim *sim,
                               struct swat3_vec3 a, struct swat3_vec3 b,
                               struct swat3_obb_sweep sweep, float prev_half_h,
                               float arc_pad, float y_min, float y_max, float *out_y, float *out_t)
{
  obb_quat_normalize(sweep.q0);
  obb_quat_normalize(sweep.q1);
  const struct swat3_obb obb0 = obb_from_quat(sweep.q0, sweep.he);
  const struct swat3_obb obb1 = obb_from_quat(sweep.q1, sweep.he);
  const float pad = isfinite(arc_pad) && arc_pad > 0.f ? arc_pad : 0.f;
  struct swat3_obb padded_obb = obb_sweep_pose(sweep, 0.5f, NULL);
  padded_obb.he.x += pad;
  padded_obb.he.y += pad;
  padded_obb.he.z += pad;
  const struct swat3_vec3 e_mid = obb_aabb_ext(padded_obb);
  const struct swat3_vec3 e0 = obb_aabb_ext(obb0), e1 = obb_aabb_ext(obb1);
  const struct swat3_vec3 ext = {
    fmaxf(fmaxf(e0.x, e1.x) + pad, e_mid.x),
    fmaxf(fmaxf(e0.y, e1.y) + pad, e_mid.y),
    fmaxf(fmaxf(e0.z, e1.z) + pad, e_mid.z)
  };
  if (!sim || !(y_min <= y_max) ||
      !isfinite(a.x) || !isfinite(a.y) || !isfinite(a.z) ||
      !isfinite(b.x) || !isfinite(b.y) || !isfinite(b.z) ||
      !isfinite(ext.x) || !isfinite(ext.y) || !isfinite(ext.z) ||
      !(sweep.he.x >= 0.f && sweep.he.y >= 0.f && sweep.he.z >= 0.f))
    return 0;
  const int landing = y_min <= -1e8f;
  const float ey1 = e1.y;
  const float yb0 = a.y - prev_half_h;
  const float yb1 = b.y - ey1;
  const float max_ey_pad = fmaxf(fmaxf(prev_half_h, ey1) + pad, e_mid.y);
  const struct swat3_vec3 dp = obb_sub(b, a);
  const float qdot = fminf(1.f, fabsf(sweep.q0[0] * sweep.q1[0] + sweep.q0[1] * sweep.q1[1] +
                                     sweep.q0[2] * sweep.q1[2] + sweep.q0[3] * sweep.q1[3]));
  const float half_theta = acosf(qdot);
  const float omega_max = 4.f * tanf(0.5f * half_theta);
  const float box_r = sqrtf(sweep.he.x * sweep.he.x + sweep.he.y * sweep.he.y +
                            sweep.he.z * sweep.he.z);
  const float lip_y = fabsf(dp.y) + box_r * omega_max;

  const struct swat3_scn *scn = &sim->scn;
  const struct swat3_floor_surface *cached = sim->floor_surfaces;
  if (!cached && (!scn->polys || !scn->planes || !scn->verts || !scn->indices))
    return 0;
  const uint32_t count = cached ? sim->nfloor_surfaces : scn->npolys;
  const struct swat3_move_grid *grid = cached ? sim->floor_grid : NULL;
  unsigned gx0 = 0, gx1 = 0, gz0 = 0, gz1 = 0;
  if (grid) {
    const float bx0 = fminf(a.x, b.x) - ext.x, bx1 = fmaxf(a.x, b.x) + ext.x;
    const float bz0 = fminf(a.z, b.z) - ext.z, bz1 = fmaxf(a.z, b.z) + ext.z;
    if (bx1 < grid->bounds.x0 || bx0 > grid->bounds.x1 ||
        bz1 < grid->bounds.z0 || bz0 > grid->bounds.z1)
      return 0;
    gx0 = move_grid_axis(bx0, grid->origin_x, grid->x_scale);
    gx1 = move_grid_axis(bx1, grid->origin_x, grid->x_scale);
    gz0 = move_grid_axis(bz0, grid->origin_z, grid->z_scale);
    gz1 = move_grid_axis(bz1, grid->origin_z, grid->z_scale);
  }

  int found = 0;
  float best_y = y_min;
  float best_contact_t = 1.f, best_move_t = 1.f;
  for (unsigned gz = gz0; gz <= gz1; ++gz) {
    const uint32_t first = grid ? grid->offsets[gz * MOVE_GRID_SIDE + gx0] : 0;
    const uint32_t end = grid ? grid->offsets[gz * MOVE_GRID_SIDE + gx1 + 1] : count;
    for (uint32_t k = first; k < end; ++k) {
      const uint32_t idx = grid ? grid->surfaces[k] : k;
      struct swat3_floor_surface fallback;
      if (idx >= count || (!cached && !floor_surface(scn, idx, &scn->polys[idx], &fallback)))
        continue;
      const struct swat3_floor_surface *fl = cached ? &cached[idx] : &fallback;
      if (!(fl->height >= y_min && fl->height <= y_max))
        continue;
      float t0 = 0.f, t1 = 1.f;
      if (!clip_slab_1d(a.x, dp.x, fl->bounds.x0 - ext.x, fl->bounds.x1 + ext.x, &t0, &t1) ||
          !clip_slab_1d(a.z, dp.z, fl->bounds.z0 - ext.z, fl->bounds.z1 + ext.z, &t0, &t1))
        continue;
      unsigned nv;
      const uint32_t *indices = obb_poly_indices(scn, fl->poly_idx, &nv);
      if (!indices)
        continue;
      float x0 = INFINITY, x1 = -INFINITY, z0 = INFINITY, z1 = -INFINITY;
      for (unsigned i = 0; i < nv; ++i) {
        const struct swat3_vec3 v = scn->verts[indices[i]];
        x0 = fminf(x0, v.x);
        x1 = fmaxf(x1, v.x);
        z0 = fminf(z0, v.z);
        z1 = fmaxf(z1, v.z);
      }
      if (!clip_slab_1d(a.x, dp.x, x0 - ext.x, x1 + ext.x, &t0, &t1) ||
          !clip_slab_1d(a.z, dp.z, z0 - ext.z, z1 + ext.z, &t0, &t1))
        continue;
      if (landing && ((found && t0 > best_contact_t + 1e-4f) ||
                      (yb0 > fl->height + 1e-3f && fminf(a.y, b.y) - max_ey_pad > fl->height)))
        continue;
      struct obb_floor_sweep floor = {
        .sweep = sweep, .a = a, .b = b, .dp = dp, .padded_obb = padded_obb, .obb1 = obb1,
        .t0 = t0, .t1 = t1, .height = fl->height, .ey1 = ey1,
        .yb0 = yb0, .yb1 = yb1, .lip_y = lip_y,
        .best_contact_t = 1.f, .best_move_t = 1.f, .landing = landing
      };
      obb_visit_poly_tris(sim, fl->poly_idx, obb_floor_test_tri, &floor);
      if (floor.hit && (!found || floor.best_contact_t < best_contact_t - 1e-4f ||
                        (fabsf(floor.best_contact_t - best_contact_t) <= 1e-4f &&
                         fl->height > best_y))) {
        best_y = fl->height;
        best_contact_t = floor.best_contact_t;
        best_move_t = floor.best_move_t;
        found = 1;
      }
    }
  }
  if (found && out_y)
    *out_y = best_y;
  if (found && out_t)
    *out_t = best_move_t;
  return found;
}

static int has_floor_geometry(const struct swat3_sim *sim)
{
  return sim->floor_surfaces != NULL ||
         (sim->scn.polys != NULL && sim->scn.planes != NULL &&
          sim->scn.verts != NULL && sim->scn.indices != NULL);
}

static int player_step_valid(const struct swat3_sim *sim, struct swat3_vec3 cur, struct swat3_vec3 *nxt)
{
  if (blocked_by_door_or_wall(sim, cur, *nxt, 1))
    return 0;
  if (!swat3_sim_wall_clearance_ok(sim, cur, *nxt, 12.0f))
    return 0;
  if (sim->loaded == 1) {
    if (has_floor_geometry(sim)) {
      float next_y = cur.y, cur_y = cur.y;
      int next_ok = find_floor_probe_opt(sim, nxt->x, cur.y, nxt->z, NULL, &next_y);
      int cur_ok = find_floor_probe_opt(sim, cur.x, cur.y, cur.z, NULL, &cur_y);
      if (cur_ok && !next_ok)
        return 0;
      if (cur_ok && (next_y - cur_y) > 22.0f)
        return 0;
      nxt->y = next_ok ? next_y : (cur_ok ? cur_y : find_floor_y(sim, nxt->x, cur.y, nxt->z));
    } else {
      nxt->y = find_floor_y(sim, nxt->x, cur.y, nxt->z);
    }
  }
  return 1;
}

int swat3_sim_walk(const struct swat3_sim *sim, struct swat3_vec3 *pos,
                    float delta_x, float delta_z)
{
  struct swat3_vec3 next = {pos->x + delta_x, pos->y, pos->z + delta_z};
  if (player_step_valid(sim, *pos, &next)) {
    *pos = next;
    return 1;
  }
  const float abs_x = fabsf(delta_x), abs_z = fabsf(delta_z);
  const int z_first = abs_z > abs_x;
  for (int i = 0; i < 2; i++) {
    const int use_z = i == 0 ? z_first : !z_first;
    if ((use_z ? abs_z : abs_x) <= 1e-3f)
      continue;
    struct swat3_vec3 axis = *pos;
    if (use_z)
      axis.z += delta_z;
    else
      axis.x += delta_x;
    if (player_step_valid(sim, *pos, &axis)) {
      *pos = axis;
      return 1;
    }
  }
  if (abs_x > 1e-3f && abs_z > 1e-3f) {
    static const float k_slide_ang[6] = {
      0.523599f, -0.523599f, 0.959931f, -0.959931f, 1.308997f, -1.308997f
    };
    for (int k = 0; k < 6; k++) {
      float cs = cosf(k_slide_ang[k]), sn = sinf(k_slide_ang[k]);
      float scale = fabsf(cs);
      struct swat3_vec3 cand = {
        pos->x + (delta_x * cs - delta_z * sn) * scale,
        pos->y,
        pos->z + (delta_x * sn + delta_z * cs) * scale
      };
      if (player_step_valid(sim, *pos, &cand)) {
        *pos = cand;
        return 1;
      }
    }
  }
  return 0;
}

static int floor_drops_at(const struct swat3_sim *sim, float x, float z, float surface_y)
{
  float y = surface_y;
  return !find_floor_probe_opt(sim, x, surface_y, z, NULL, &y) ||
         (surface_y - y) > 16.0f;
}

static int is_narrow_elevated_rail(const struct swat3_sim *sim, float x, float z, float surface_y)
{
  static const float pairs[3][2] = { {-16.f, 16.f}, {-24.f, 8.f}, {-8.f, 24.f} };
  for (int i = 0; i < 3; i++) {
    if (floor_drops_at(sim, x + pairs[i][0], z, surface_y) &&
        floor_drops_at(sim, x + pairs[i][1], z, surface_y))
      return 1;
    if (floor_drops_at(sim, x, z + pairs[i][0], surface_y) &&
        floor_drops_at(sim, x, z + pairs[i][1], surface_y))
      return 1;
  }
  return 0;
}

static int ai_floor_under_rail_ex(const struct swat3_sim *sim, float x, float z,
                                  float base_y, float *next_y,
                                  uint32_t *next_poly)
{
  if ((*next_y - base_y) <= 2.0f || !is_narrow_elevated_rail(sim, x, z, *next_y))
    return 1;
  /* Stay on the floor under a narrow handrail or banister cap if present. */
  return find_floor_probe_ex(sim, x, base_y - 14.0f, z, NULL, next_y, next_poly);
}

static int ai_floor_under_rail(const struct swat3_sim *sim, float x, float z,
                               float base_y, float *next_y)
{
  return ai_floor_under_rail_ex(sim, x, z, base_y, next_y, NULL);
}

int swat3_sim_walk_ai(const struct swat3_sim *sim, struct swat3_vec3 *pos,
                       float delta_x, float delta_z, float max_step_down)
{
  if (!sim || !pos)
    return 0;
  struct swat3_vec3 next = {pos->x + delta_x, pos->y, pos->z + delta_z};
  if (blocked_by_door_or_wall(sim, *pos, next,
      (fabsf(delta_x) > 1e-5f || fabsf(delta_z) > 1e-5f) ? 2 : 0))
    return 0;
  if (sim->loaded == 1) {
    if (has_floor_geometry(sim)) {
      float next_y = pos->y;
      int next_ok = find_floor_probe_opt(sim, next.x, pos->y, next.z, NULL, &next_y);
      float cur_y = pos->y;
      const int cur_ok = find_floor_probe_opt(sim, pos->x, pos->y, pos->z, NULL, &cur_y);
      const float base_y = cur_ok ? cur_y : pos->y;
      if (next_ok && !ai_floor_under_rail(sim, next.x, next.z, base_y, &next_y))
        return 0;
      if (!next_ok) {
        if (cur_ok)
          return 0;
      } else if (cur_ok && max_step_down > 0.0f && (cur_y - next_y) > max_step_down) {
        /* Keep officers on porches, balconies, and stair landings instead of stepping off ledges. */
        return 0;
      } else if ((next_y - pos->y) > 15.0f || (cur_ok && (next_y - cur_y) > 15.0f)) {
        /* Prevent AI from climbing onto waist-high railings, counters, or tables (>15" rise). */
        return 0;
      }
      next.y = next_ok ? next_y : cur_y;
    } else {
      next.y = find_floor_y(sim, next.x, pos->y, next.z);
    }
  }
  *pos = next;
  return 1;
}

static int poly_strict_inside_xz(const struct swat3_scn *scn,
                                 const struct swat3_scn_poly *p,
                                 float x, float z)
{
  int inside = 0;
  for (uint16_t a = 0; a < p->num_verts; a++) {
    uint16_t b = (uint16_t)((a + 1u) % p->num_verts);
    uint32_t ia = scn->indices[p->first_corner + a];
    uint32_t ib = scn->indices[p->first_corner + b];
    if (ia >= scn->nverts || ib >= scn->nverts)
      return 0;
    const struct swat3_vec3 va = scn->verts[ia], vb = scn->verts[ib];
    if ((va.z > z) != (vb.z > z)) {
      float ix = va.x + (z - va.z) * (vb.x - va.x) / (vb.z - va.z);
      if (x < ix)
        inside = !inside;
    }
  }
  return inside;
}

static int clip_slab_1d(float p0, float dp, float lo, float hi,
                        float *t0, float *t1)
{
  if (dp == 0.f)
    return p0 >= lo && p0 <= hi;
  float a = (lo - p0) / dp, b = (hi - p0) / dp;
  if (a > b) { float sw = a; a = b; b = sw; }
  if (a > *t0) *t0 = a;
  if (b < *t1) *t1 = b;
  return *t0 <= *t1;
}

static float floor_poly_ray_exit_t(const struct swat3_scn *scn, uint32_t poly_idx,
                                   float ax, float az, float dx, float dz,
                                   float t_cur)
{
  const float len2 = dx * dx + dz * dz;
  if (!scn || poly_idx >= scn->npolys || !scn->polys || !scn->indices ||
      !scn->verts || len2 < 1e-8f)
    return 1.0f;
  const struct swat3_scn_poly *p = &scn->polys[poly_idx];
  if (p->num_verts < 3 || p->first_corner > scn->ncorners ||
      p->num_verts > scn->ncorners - p->first_corner)
    return t_cur;

  float t_best = t_cur;
  const int in_start = poly_strict_inside_xz(scn, p, ax + t_cur * dx, az + t_cur * dz);
  const float eps = fminf(1.0f - t_cur, 1e-4f);
  if (in_start ||
      (eps > 0.0f &&
       poly_strict_inside_xz(scn, p, ax + (t_cur + eps) * dx,
                             az + (t_cur + eps) * dz))) {
    const float t_min = in_start ? t_cur : (t_cur + eps);
    float min_exit = 2.0f;
    for (uint16_t a = 0; a < p->num_verts; a++) {
      uint16_t b = (uint16_t)((a + 1u) % p->num_verts);
      uint32_t ia = scn->indices[p->first_corner + a];
      uint32_t ib = scn->indices[p->first_corner + b];
      if (ia >= scn->nverts || ib >= scn->nverts) continue;
      const struct swat3_vec3 va = scn->verts[ia], vb = scn->verts[ib];
      float ex = vb.x - va.x, ez = vb.z - va.z;
      float denom = dx * ez - dz * ex;
      if (fabsf(denom) < 1e-7f) continue;
      float rx = va.x - ax, rz = va.z - az;
      float te = (rx * ez - rz * ex) / denom;
      float u = (rx * dz - rz * dx) / denom;
      if (te > t_min && te <= 1.0f + 1e-5f && u >= -1e-4f && u <= 1.0f + 1e-4f) {
        if (te < min_exit) min_exit = te;
      }
    }
    if (min_exit > 1.5f && poly_strict_inside_xz(scn, p, ax + dx, az + dz))
      return 1.0f;
    if (min_exit <= 1.0f + 1e-5f && min_exit > t_best)
      t_best = fminf(1.0f, min_exit);
  }

  for (int pass = 0; pass < 2 && t_best < 1.0f; pass++) {
    for (uint16_t a = 0; a < p->num_verts; a++) {
      uint16_t b = (uint16_t)((a + 1u) % p->num_verts);
      uint32_t ia = scn->indices[p->first_corner + a];
      uint32_t ib = scn->indices[p->first_corner + b];
      if (ia >= scn->nverts || ib >= scn->nverts) continue;
      const struct swat3_vec3 va = scn->verts[ia], vb = scn->verts[ib];
      float ox = ax - va.x, oz = az - va.z;
      float hb = ox * dx + oz * dz;
      float c = ox * ox + oz * oz - 2.25f;
      float disc = hb * hb - len2 * c;
      if (disc >= 0.0f) {
        float sq = sqrtf(disc);
        float c0 = (-hb - sq) / len2, c1 = (-hb + sq) / len2;
        if (c0 <= t_best + 1e-4f && c1 > t_best)
          t_best = fminf(1.0f, c1);
      }
      float ex = vb.x - va.x, ez = vb.z - va.z;
      float elen = hypotf(ex, ez);
      if (elen > 1e-4f) {
        float ux = ex / elen, uz = ez / elen;
        float nx = -uz, nz = ux;
        float s0 = t_cur, s1 = 1.0f;
        if (clip_slab_1d(ox * ux + oz * uz, dx * ux + dz * uz, 0.0f, elen, &s0, &s1) &&
            clip_slab_1d(ox * nx + oz * nz, dx * nx + dz * nz, -1.5f, 1.5f, &s0, &s1) &&
            s0 <= t_best + 1e-4f && s1 > t_best)
          t_best = fminf(1.0f, s1);
      }
    }
  }
  return t_best;
}

int swat3_sim_segment_has_floor(const struct swat3_sim *sim,
                                 struct swat3_vec3 a, struct swat3_vec3 b,
                                 float max_step_down)
{
  if (!sim || sim->loaded != 1 || !has_floor_geometry(sim))
    return 1;

  float dx = b.x - a.x, dz = b.z - a.z, dist = hypotf(dx, dz);
  if (!isfinite(a.x) || !isfinite(a.y) || !isfinite(a.z) ||
      !isfinite(b.x) || !isfinite(b.y) || !isfinite(b.z) ||
      !isfinite(dx) || !isfinite(dz) ||
      !isfinite(dist) || dist > 4096.0f)
    return 0;
  float cur_y = a.y;
  uint32_t cur_poly = UINT32_MAX;
  if (!find_floor_probe_ex(sim, a.x, a.y, a.z, NULL, &cur_y, &cur_poly) ||
      !ai_floor_under_rail_ex(sim, a.x, a.z, a.y, &cur_y, &cur_poly) ||
      fabsf(cur_y - a.y) > 15.0f)
    return 0;
  if (dist > 1e-3f) {
    float t = 0.0f;
    while (t < 1.0f) {
      float t_exit = floor_poly_ray_exit_t(&sim->scn, cur_poly, a.x, a.z, dx, dz, t);
      if (t_exit < t) t_exit = t;
      float span = (t_exit - t) * dist;
      int sub = span > 1.0f ? (int)ceilf(span / 16.0f) : 1;
      for (int k = 1; k <= sub; k++) {
        float ts = t + (t_exit - t) * ((float)k / (float)sub);
        float sx = a.x + dx * ts, sz = a.z + dz * ts;
        float ny = cur_y;
        uint32_t np = cur_poly;
        if (!find_floor_probe_ex(sim, sx, cur_y, sz, NULL, &ny, &np) ||
            !ai_floor_under_rail_ex(sim, sx, sz, cur_y, &ny, &np) ||
            (max_step_down > 0.0f && (cur_y - ny) > max_step_down) ||
            (ny - cur_y) > 15.0f)
          return 0;
        cur_y = ny;
        cur_poly = np;
      }
      if (t_exit >= 1.0f - 1e-5f) {
        t = 1.0f;
        break;
      }
      float t_next = t_exit + (0.01f / dist);
      if (t_next > 1.0f) t_next = 1.0f;
      float sx = a.x + dx * t_next, sz = a.z + dz * t_next;
      float ny = cur_y;
      uint32_t np = UINT32_MAX;
      if (!find_floor_probe_ex(sim, sx, cur_y, sz, NULL, &ny, &np) ||
          !ai_floor_under_rail_ex(sim, sx, sz, cur_y, &ny, &np) ||
          (max_step_down > 0.0f && (cur_y - ny) > max_step_down) ||
          (ny - cur_y) > 15.0f)
        return 0;
      cur_y = ny;
      cur_poly = np;
      t = t_next;
    }
  }
  float dest_y = b.y;
  if (!find_floor_probe_opt(sim, b.x, b.y, b.z, NULL, &dest_y) ||
      !ai_floor_under_rail(sim, b.x, b.z, cur_y, &dest_y))
    return 0;
  return fabsf(b.y - cur_y) <= 15.0f && fabsf(dest_y - cur_y) <= 15.0f;
}

enum { FOOTSTEP_TICKS = SWAT3_TICK_RATE_HZ / 2 };

static float advance_lean(float current, uint32_t actions)
{
  float target = 0.f;
  if (actions & SWAT3_ACTION_BIT(SWAT3_ACTION_LEAN_LEFT))
    target -= 1.f;
  if (actions & SWAT3_ACTION_BIT(SWAT3_ACTION_LEAN_RIGHT))
    target += 1.f;
  return current + (target - current) * 0.25f;
}

static struct swat3_vec3 clear_shot_eye(const struct swat3_sim *sim,
                                       struct swat3_vec3 base,
                                       struct swat3_vec3 leaned_eye)
{
  base.y = leaned_eye.y;
  return swat3_sim_trace_camera(sim, base, leaned_eye, 6.0f);
}

static int actor_blocks_pos(const struct swat3_sim *sim, struct swat3_vec3 cur,
                            struct swat3_vec3 cand, struct swat3_vec3 other, float radius)
{
  (void)sim;
  float ox = cur.x - other.x, oz = cur.z - other.z;
  float d_old = ox * ox + oz * oz;
  float min_dist2 = radius * radius;
  float seg_x = cand.x - cur.x, seg_z = cand.z - cur.z;
  float seg_len2 = seg_x * seg_x + seg_z * seg_z;
  float th0 = 0.0f, th1 = 1.0f, tv0 = 0.0f, tv1 = 1.0f;
  if (seg_len2 > 0.0f) {
    float b = ox * seg_x + oz * seg_z;
    float disc = b * b - seg_len2 * (d_old - min_dist2);
    if (disc <= 0.0f) return 0;
    float root = sqrtf(disc);
    th0 = fmaxf(0.0f, (-b - root) / seg_len2);
    th1 = fminf(1.0f, (-b + root) / seg_len2);
    if (th0 > th1) return 0;
  } else if (d_old >= min_dist2) return 0;
  float dy = cand.y - cur.y, oy = cur.y - other.y;
  if (dy != 0.0f) {
    float t0 = (-22.0f - oy) / dy, t1 = (22.0f - oy) / dy;
    tv0 = fmaxf(0.0f, fminf(t0, t1));
    tv1 = fminf(1.0f, fmaxf(t0, t1));
  } else if (fabsf(oy) >= 22.0f) return 0;
  float ta = fmaxf(th0, tv0), tb = fminf(th1, tv1);
  if (ta > tb) return 0;
  if (ta == tb) {
    float x = ox + seg_x * ta, z = oz + seg_z * ta;
    if (x * x + z * z >= min_dist2 || fabsf(oy + dy * ta) >= 22.0f) return 0;
  }
  return ta <= tb;
}

static int officer_blocks_player_pos(const struct swat3_sim *sim, struct swat3_vec3 cur,
                                     struct swat3_vec3 cand, const struct swat3_npc *n)
{
  if (!n->active || n->role != SWAT3_ROLE_OFFICER || n->health <= 0 ||
      n->state == SWAT3_NPC_INCAPACITATED)
    return 0;
  /* 12" matches player wall/sliding-door clearance (12") and closed-door clearance (14"), preventing cross-wall or cross-door blocking. */
  if (!actor_blocks_pos(sim, cur, cand, n->pos, 12.0f)) return 0;
  return 1;
}

static int any_officer_blocks_player(const struct swat3_sim *sim, struct swat3_vec3 cur,
                                     struct swat3_vec3 cand)
{
  float seg_x = cand.x - cur.x, seg_z = cand.z - cur.z;
  float seg_len2 = seg_x * seg_x + seg_z * seg_z;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_OFFICER || n->health <= 0 ||
        n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    float ox = cur.x - n->pos.x, oz = cur.z - n->pos.z;
    float nx = cand.x - n->pos.x, nz = cand.z - n->pos.z;
    float d_old = ox * ox + oz * oz, d_new = nx * nx + nz * nz;
    if (fabsf(cur.y - n->pos.y) < 22.0f && d_old < 12.0f * 12.0f) {
      float t = seg_len2 > 0.0f ? -(ox * seg_x + oz * seg_z) / seg_len2 : 0.0f;
      t = fmaxf(0.0f, fminf(1.0f, t));
      float sx = ox + t * seg_x, sz = oz + t * seg_z;
      float d_seg = sx * sx + sz * sz;
      if (!(d_seg >= d_old - 1e-4f &&
            (d_new > d_old ||
             (d_new >= d_old - 1e-4f &&
              fabsf(cand.y - n->pos.y) > fabsf(cur.y - n->pos.y))))) return 1;
    } else if (officer_blocks_player_pos(sim, cur, cand, n)) {
      return 1;
    }
  }
  return 0;
}

static int take_melee_press(uint32_t actions, uint32_t previous, uint32_t *pressed)
{
  if ((actions & SWAT3_ACT_EXT_MELEE) != SWAT3_ACT_EXT_MELEE)
    return 0;
  *pressed &= ~SWAT3_ACT_EXT_MELEE;
  return (previous & SWAT3_ACT_EXT_MELEE) != SWAT3_ACT_EXT_MELEE;
}

static void melee_shove(struct swat3_sim *sim, struct swat3_kit *kit,
                        struct swat3_vec3 eye, float yaw, float pitch, int actor_idx)
{
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, kit->active_wpn);
  const float recoil_max = gun ? fmaxf(0.35f, gun->recoil_deg * 2.0f) : 0.35f;
  kit->recoil = fminf(kit->recoil + 0.35f, recoil_max);

  const float cp = cosf(pitch);
  const struct swat3_vec3 forward = {cosf(yaw) * cp, sinf(pitch), sinf(yaw) * cp};
  struct swat3_npc *target = NULL;
  float nearest = 76.0f;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if ((int)i == actor_idx || !n->active || n->health <= 0 ||
        n->state == SWAT3_NPC_INCAPACITATED ||
        (n->state == SWAT3_NPC_CUFFED && !swat3_role_is_noncombatant(n->role)))
      continue;
    const float height = n->state == SWAT3_NPC_CUFFED ? 28.0f :
                         n->crouched ? 34.0f : 50.0f;
    struct swat3_vec3 dir = {n->pos.x - eye.x, n->pos.y + height - eye.y, n->pos.z - eye.z};
    const float dist = sqrtf(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (dist <= 0.01f || dist > nearest || (target && dist == nearest))
      continue;
    dir.x /= dist;
    dir.y /= dist;
    dir.z /= dist;
    if (dir.x * forward.x + dir.y * forward.y + dir.z * forward.z < 0.72f ||
        ray_world_and_doors(sim, eye, dir, dist, 1) >= 0.0f)
      continue;
    target = n;
    nearest = dist;
  }
  if (actor_idx >= 0 && sim->player.health > 0) {
    struct swat3_player *player = &sim->player;
    const float height = player->crouched ? 34.0f : 50.0f;
    struct swat3_vec3 dir = {player->pos.x - eye.x, player->pos.y + height - eye.y,
                             player->pos.z - eye.z};
    const float dist = sqrtf(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (dist > 0.01f && dist <= nearest && (!target || dist < nearest)) {
      dir.x /= dist;
      dir.y /= dist;
      dir.z /= dist;
      if (dir.x * forward.x + dir.y * forward.y + dir.z * forward.z >= 0.72f &&
          ray_world_and_doors(sim, eye, dir, dist, 1) < 0.0f) {
        const struct swat3_weapon *player_gun =
            swat3_weapon_get(&sim->weapons, player->kit.active_wpn);
        const float player_recoil_max = player_gun ?
            fmaxf(0.35f, player_gun->recoil_deg * 2.0f) : 0.35f;
        swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, player->pos, -1, "Bodyfall_*");
        player->kit.recoil = fminf(player->kit.recoil + 0.35f, player_recoil_max);
        const float dx = player->pos.x - eye.x, dz = player->pos.z - eye.z;
        const float horizontal = hypotf(dx, dz);
        if (horizontal > 0.01f)
          (void)swat3_sim_walk(sim, &player->pos, dx * 6.0f / horizontal, dz * 6.0f / horizontal);
        return;
      }
    }
  }
  if (!target)
    return;

  const int civilian = swat3_role_is_noncombatant(target->role);
  if (civilian && (target->state == SWAT3_NPC_SURRENDERING || target->state == SWAT3_NPC_CUFFED))
    sim->score.roe_penalties += 5;
  swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, target->pos, -1, "Bodyfall_*");
  if (target->state == SWAT3_NPC_CUFFED)
    return;

  target->stun_sec = fmaxf(target->stun_sec, 20.0f / SWAT3_TICK_RATE_HZ);
  target->morale = fmaxf(0.0f, target->morale - 0.25f);
  const float dx = target->pos.x - eye.x, dz = target->pos.z - eye.z;
  const float horizontal = hypotf(dx, dz);
  if (horizontal > 0.01f)
    (void)swat3_sim_walk(sim, &target->pos, dx * 6.0f / horizontal, dz * 6.0f / horizontal);
}

void swat3_sim_step(struct swat3_sim *sim, const struct swat3_input_state *in)
{
  if (!sim || !in)
    return;
  struct swat3_input_state restrained_input;
  if (swat3_mp_slot_restrained(sim, 0)) {
    restrained_input = *in;
    restrained_input.move_x = 0.f;
    restrained_input.move_y = 0.f;
    restrained_input.actions = 0u;
    in = &restrained_input;
  }
  sim->tick++;

  uint32_t actions = in->actions;
  uint32_t prev_actions = sim->prev_actions;
  uint32_t pressed = actions & ~prev_actions;
  sim->prev_actions = actions;
  if (sim->player.melee_cooldown > 0u)
    sim->player.melee_cooldown--;
  const int shove = take_melee_press(actions, prev_actions, &pressed);
  float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
  float rx = fz, rz = -fx;
  if (sim->player.health <= 0)
    goto step_world;

  /* Look rotation: +look_dx turns right (compass clockwise -> -yaw_rad? Wait:
   * in our compass basis right=(sin(yaw), 0, -cos(yaw)):
   * d(fwd)/d(yaw) = (-sin(yaw), 0, cos(yaw)) = -right!
   * So turning RIGHT (+look_dx) DECREASES yaw_rad!) */
  sim->player.yaw_rad   -= in->look_dx * 0.0045f;
  sim->player.pitch_rad -= in->look_dy * 0.0040f;
  if (sim->player.pitch_rad >  1.22f) sim->player.pitch_rad =  1.22f;
  if (sim->player.pitch_rad < -1.22f) sim->player.pitch_rad = -1.22f;

  sim->player.lean = advance_lean(sim->player.lean, actions);

  /* Movement */
  fx = cosf(sim->player.yaw_rad); fz = sinf(sim->player.yaw_rad);
  rx = fz; rz = -fx;
  int running = (actions & SWAT3_ACTION_BIT(SWAT3_ACTION_RUN)) != 0;
  float spd = (running ? 6.2f : 3.6f) * swat3_mp_slot_speed_mult(sim, 0);
  if (sim->player.crouched)
    spd *= 0.6f;
  if (sim->player.inj.leg_injury > 0)
    spd *= 1.0f - 0.5f * ((float)sim->player.inj.leg_injury * 0.01f);

  float mx = fx * in->move_y + rx * in->move_x;
  float mz = fz * in->move_y + rz * in->move_x;
  float mlen = sqrtf(mx * mx + mz * mz);
  if (mlen > 0.01f) {
    if (mlen > 1.0f) { mx /= mlen; mz /= mlen; }
    struct swat3_vec3 prev_pos = sim->player.pos;
    float dx = mx * spd, dz = mz * spd;
    int nsub = (int)ceilf(hypotf(dx, dz));
    if (nsub < 1) nsub = 1;
    float sdx = dx / nsub, sdz = dz / nsub;
    for (int sub = 0; sub < nsub; sub++) {
      struct swat3_vec3 cand = sim->player.pos;
      if (swat3_sim_walk(sim, &cand, sdx, sdz) &&
          !any_officer_blocks_player(sim, sim->player.pos, cand)) {
        sim->player.pos = cand;
        continue;
      }
      const float sx[2] = {sdx, 0.0f}, sz[2] = {0.0f, sdz};
      int moved = 0;
      for (int k = 0; k < 2; k++) {
        struct swat3_vec3 slide = sim->player.pos;
        if (swat3_sim_walk(sim, &slide, sx[k], sz[k]) &&
            !any_officer_blocks_player(sim, sim->player.pos, slide)) {
          sim->player.pos = slide;
          moved = 1;
          break;
        }
      }
      if (!moved) break;
    }
    if (sim->physics_fx && sim->physics_fx->nprops > 0) {
      struct swat3_vec3 pvel = {
        (sim->player.pos.x - prev_pos.x) * 30.0f,
        (sim->player.pos.y - prev_pos.y) * 30.0f,
        (sim->player.pos.z - prev_pos.z) * 30.0f
      };
      swat3_physics_fx_bump_props(sim->physics_fx, sim, sim->player.pos, pvel);
    }
    sim->player.walk_phase += running ? 0.34f : 0.20f;
    if (sim->tick % FOOTSTEP_TICKS == 0u) {
      swat3_ai_notify_event(sim, running ? SWAT3_SA_FOOTSTEP_RUN
                                         : SWAT3_SA_FOOTSTEP_STEALTH,
                            sim->player.pos);
    }
  }

  if ((actions & SWAT3_ACTION_BIT(SWAT3_ACTION_USE)) &&
      sim->mp.active_slots > 0u && swat3_mp_is_swat4_mode(sim->mp.gamemode) &&
      !swat3_mp_slot_restrained(sim, 0) &&
      swat3_mp_on_use(sim, 0, (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_USE)) != 0u)) {
    actions &= ~SWAT3_ACTION_BIT(SWAT3_ACTION_USE);
    pressed &= actions;
  }

  /* Edge-triggered actions */
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_USE))
    swat3_sim_use_interact(sim);
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_ORDER_WHEEL))
    swat3_sim_shout_compliance(sim);
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_CMD_UP))
    swat3_sim_issue_command(sim, SWAT3_CMD_OPEN_CLEAR);
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_CMD_RIGHT))
    swat3_sim_issue_command(sim, SWAT3_CMD_BANG_CLEAR);
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_CMD_DOWN))
    swat3_sim_issue_command(sim, SWAT3_CMD_FALL_IN);
  for (int ec = 0; ec < SWAT3_CMD_COUNT; ec++) {
    if (pressed & SWAT3_ACT_EXT_CMD_BIT(ec))
      swat3_sim_issue_command(sim, (enum swat3_elem_cmd)ec);
  }
  if (pressed & SWAT3_ACT_EXT_ROE) {
    sim->roe_mode = (sim->roe_mode == SWAT3_ROE_STEALTH) ? SWAT3_ROE_DYNAMIC : SWAT3_ROE_STEALTH;
    swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, sim->player.pos, -1,
                         sim->roe_mode == SWAT3_ROE_DYNAMIC
                             ? "@DLG:PLAYER:DYNAMIC:ALL"
                             : "@DLG:PLAYER:STEALTH:ALL");
  }
  if (pressed & SWAT3_ACT_EXT_FLASHLIGHT)
    swat3_sim_toggle_flashlight(sim);
  if (pressed & SWAT3_ACT_EXT_CROUCH)
    sim->player.crouched = !sim->player.crouched;
  if (pressed & SWAT3_ACT_EXT_FLASHBANG)
    swat3_sim_deploy_flashbang(sim);
  if (pressed & SWAT3_ACT_EXT_SHOUT)
    swat3_sim_shout_compliance(sim);
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_CMD_LEFT))
    swat3_sim_issue_command(sim, SWAT3_CMD_RESTRAIN_SECURE);

  sim->flash_blind *= 0.90f;
  swat3_items_step_actor(sim, 0, actions, prev_actions);
  struct swat3_kit *kit = &sim->player.kit;
  float pitch_kick;
  int kit_sfx = 0;
  const struct swat3_weapon *gun = step_kit(sim, kit, pressed, actions,
                                            sim->player.inj.arm_injury, &pitch_kick, &kit_sfx);
  emit_kit_sfx(sim, kit, sim->player.pos, kit_sfx);
  const struct swat3_vec3 eye = {
    sim->player.pos.x + rx * sim->player.lean * 12.0f,
    sim->player.pos.y + (sim->player.crouched ? 38.0f : 60.0f),
    sim->player.pos.z + rz * sim->player.lean * 12.0f
  };
  if (gun) {
    swat3_ai_notify_gunshot(sim, kit, sim->player.pos);

    float hit_dist = (gun->zoom >= 2.0f || sm_ieq(gun->key, "win70"))
                   ? 3200.f : 2400.f;
    float shot_pitch = sim->player.pitch_rad + pitch_kick;
    const struct swat3_vec3 shot_eye = clear_shot_eye(sim, sim->player.pos, eye);
    swat3_ballistics_fire(sim, -1, shot_eye, sim->player.yaw_rad, shot_pitch,
                          gun, kit->ammo_slot, &hit_dist);
    notify_trigger_ray(sim, shot_eye, sim->player.yaw_rad, shot_pitch, hit_dist + 2.0f, 8);
  }
  if (shove && sim->player.melee_cooldown == 0u) {
    sim->player.melee_cooldown = SWAT3_MELEE_COOLDOWN_TICKS;
    melee_shove(sim, kit, eye, sim->player.yaw_rad, sim->player.pitch_rad, -1);
  }

step_world:
  /* Animate rotating & sliding Door submodels & sync SA portal occlusion */
  for (size_t i = 0; i < sim->ndoors; i++) {
    struct swat3_door *d = &sim->doors[i];
    if (swat3_door_is_deleted(d)) {
      sync_door_visual_and_sa(sim, i);
      continue;
    }
    float prev_open = d->open_deg;
    float diff = d->target_deg - d->open_deg;
    if (fabsf(diff) > 0.5f) {
      float mag = door_step_speed(d);
      float step = (diff > 0.f) ? mag : -mag;
      if (fabsf(step) > fabsf(diff))
        step = diff;
      d->open_deg += step;
    } else {
      d->open_deg = d->target_deg;
    }
    sync_door_visual_and_sa(sim, i);
    if (fabsf(d->target_deg) < 0.5f && fabsf(prev_open) > 0.5f && fabsf(d->open_deg) <= 0.5f)
      swat3_sim_trigger_door_close_target(sim, i);
  }

  /* Step tactical world projectiles/clouds then advance AI and triggers */
  swat3_items_step_world(sim);
  swat3_ai_step(sim);
  step_sim_triggers(sim);
  /* The caller suspends simulation ticks while the mission is paused. */
  if (sim->loaded == 1 && sim->world_entities && sim->world_entities->count > 0) {
    char fired_targets[SWAT3_WORLD_MAX_ENTITIES][SWAT3_WORLD_TARGET_CAP];
    size_t nfired = 0;
    swat3_world_entities_step(sim->world_entities, sim, fired_targets, &nfired,
                              sizeof(fired_targets) / sizeof(fired_targets[0]));
    if (sim->sub_xfms && sim->scn.nsubmodels > 0)
      swat3_world_entities_fill_submodel_xfms(sim->world_entities, sim->sub_xfms,
                                             sim->scn.nsubmodels, 1.0f);
    for (size_t k = 0; k < nfired; k++)
      sim_exec_target_list(sim, fired_targets[k], 0u, 0);
  }

  if (sim->loaded == 1 && sim->physics_fx) {
    swat3_physics_fx_step(sim->physics_fx, sim);
    if (sim->sub_xfms && sim->scn.nsubmodels > 0)
      swat3_physics_fx_apply_submodels(sim->physics_fx, sim->sub_xfms, sim->scn.nsubmodels);
  }

  /* Update Aim Assist screen-space target hint for next tick's controller look */
  float best_ang = 0.35f;
  float hint_xy[2] = { 0.f, 0.f };
  int have_hint = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_SUSPECT || n->friendly ||
        n->state == SWAT3_NPC_CUFFED || n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    float dx = n->pos.x - sim->player.pos.x;
    float dz = n->pos.z - sim->player.pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    if (d < 12.f || d > 900.f)
      continue;
    float tx = (dx * rx + dz * rz) / d;
    float tz = (dx * fx + dz * fz) / d;
    if (tz > 0.5f && fabsf(tx) < best_ang) {
      best_ang = fabsf(tx);
      hint_xy[0] = tx;
      hint_xy[1] = 0.0f;
      have_hint = 1;
    }
  }
  swat3_input_set_assist_target(have_hint ? hint_xy : NULL);
  step_sniper_overwatch(sim);
  swat3_sim_compute_score(sim);
  if (sim->mp.active_slots > 0u)
    swat3_mp_step_tick(sim);
}

static int clamp_score_cnt(int v, int hi)
{
  return v < 0 ? 0 : (v > hi ? hi : v);
}

static int mission_objectives_met(const struct swat3_sim *sim)
{
  return sim->score.evidence_secured >= sim->evidence_required &&
         (sim->disarmed_devices & sim->required_devices) == sim->required_devices &&
         swat3_objectives_device_progress(sim) >= sim->device_objective_required &&
         (sim->scene_event_mask & sim->require_event_mask) == sim->require_event_mask &&
         (!sim->mission_exit_cell ||
          swat3_sa_perception_cell_at(&sim->sa, sim->player.pos) + 1 == sim->mission_exit_cell);
}

int swat3_sim_empty_training_complete(const struct swat3_sim *sim)
{
  if (!sim || sim->loaded != 1 || sim->current_mission >= sim->nmissions)
    return 0;
  const struct swat3_mission_entry *m = &sim->missions[sim->current_mission];
  const int training = m->training ||
                       (sim->selected_entry < m->nentrypoints &&
                        m->entrypoints[sim->selected_entry].training);
  return training && !sim->narrest_objectives && !sim->nrescue_objectives &&
         !sim->nneutralize_objectives && !sim->require_event_mask &&
         sim->score.suspects_total == 0 && sim->score.hostages_total == 0 &&
         sim->score.civilians_total == 0 && mission_objectives_met(sim);
}

void swat3_sim_compute_score(struct swat3_sim *sim)
{
  if (!sim)
    return;
  int s_arr = 0, s_neut = 0, h_resc = 0, c_resc = 0;
  int active_threats = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER)
      continue;
    if (n->role == SWAT3_ROLE_SUSPECT) {
      if (n->friendly)
        continue;
      if (n->state == SWAT3_NPC_CUFFED) s_arr++;
      else if (n->state == SWAT3_NPC_INCAPACITATED) s_neut++;
      else active_threats++;
    } else if (n->role == SWAT3_ROLE_HOSTAGE) {
      if (n->state == SWAT3_NPC_CUFFED) h_resc++;
      else if (n->state != SWAT3_NPC_INCAPACITATED) active_threats++;
    } else if (n->role == SWAT3_ROLE_CIVILIAN) {
      if (n->state == SWAT3_NPC_CUFFED) c_resc++;
      else if (n->state != SWAT3_NPC_INCAPACITATED) active_threats++;
    }
  }
  sim->score.suspects_arrested = s_arr;
  sim->score.suspects_neutralized = s_neut;
  sim->score.hostages_rescued = h_resc;
  sim->score.civilians_rescued = c_resc;

  int s_tot = clamp_score_cnt(sim->score.suspects_total, 1024);
  int h_tot = clamp_score_cnt(sim->score.hostages_total, 1024);
  int c_tot = clamp_score_cnt(sim->score.civilians_total, 1024);
  int total_contacts = s_tot + h_tot + c_tot;
  int resolved = s_arr + s_neut + h_resc + c_resc;
  int base = (total_contacts > 0) ? ((resolved * 75) / total_contacts) : 75;
  int64_t score64 = (int64_t)base +
                    (int64_t)s_arr * 12 +
                    (int64_t)(h_resc + c_resc) * 8 +
                    (int64_t)clamp_score_cnt(sim->score.evidence_secured, 1024) * 5 -
                    (int64_t)clamp_score_cnt(sim->score.roe_penalties, 10000) -
                    (int64_t)clamp_score_cnt(sim->score.officers_down, 1024) * 20 -
                    (int64_t)clamp_score_cnt(sim->score.officers_injured, 1024) * 5;
  const struct swat3_arrest_progress arrests = swat3_objectives_arrest_progress(sim);
  const struct swat3_arrest_progress rescues = swat3_objectives_rescue_progress(sim);
  const struct swat3_arrest_progress neutralizes = swat3_objectives_neutralize_progress(sim);
  for (int vb = 0; vb < SWAT3_MAX_SCENE_EVENTS; vb++) {
    if (sim->valor_earned & (1u << vb))
      score64 += 5;
  }
  if (swat3_mp_is_adversarial(sim))
    return;
  const int event_failed = (sim->scene_event_mask &
                            ((uint16_t)(1u << SWAT3_EVT_BOMB_EXPLODED) | sim->prevent_event_mask)) != 0;
  sim->score.mission_failed = sim->mission_aborted || event_failed ||
                             sim->player.health <= 0 || sim->score.hostages_killed > 0 ||
                             arrests.impossible || rescues.impossible;
  if (score64 < 0 || sim->score.mission_failed) score64 = 0;
  if (score64 > 100) score64 = 100;
  sim->score.total_score = (int)score64;
  const int has_objective = total_contacts > 0 || sim->device_objective_required > 0 ||
                            sim->required_devices != 0 || sim->evidence_required > 0 ||
                            sim->mission_exit_cell != 0 || sim->narrest_objectives > 0 ||
                            sim->nrescue_objectives > 0 || sim->nneutralize_objectives > 0 ||
                            sim->require_event_mask != 0 || sim->prevent_event_mask != 0 ||
                            sim->exit_triggered != 0;
  sim->score.mission_complete = !sim->score.mission_failed && has_objective &&
                                active_threats == 0 &&
                                arrests.fulfilled == sim->narrest_objectives &&
                                rescues.fulfilled == sim->nrescue_objectives &&
                                neutralizes.fulfilled == sim->nneutralize_objectives &&
                                mission_objectives_met(sim);
  if (sim->swat4.flags & SWAT4_SIM_ACTIVE) {
    struct swat4_leadership_breakdown lb;
    swat4_score_evaluate(sim, sim->swat4_cat,
                         (enum swat4_difficulty)swat3_sim_get_difficulty(sim),
                         sim->score.mission_complete, &lb);
    sim->score.total_score = lb.total_score;
  }
}
static uint64_t sim_catalog_signature(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_replay_mix_u64(&r, 0x01, sim->weapons.signature);
  swat3_replay_mix_u64(&r, 0x02, sim->ballistics.signature);
  swat3_replay_mix_u64(&r, 0x03, sim->items.signature);
  swat3_replay_mix_u64(&r, 0x04, sim->roster.signature);
  return swat3_replay_digest(&r);
}

static void mix_kit(struct swat3_replay *r, const struct swat3_kit *kit, size_t count)
{
  swat3_replay_mix_i32(r, 0x2b, kit->active_wpn);
  swat3_replay_mix_i32(r, 0x2c, kit->primary_wpn);
  swat3_replay_mix_i32(r, 0x31, kit->sidearm);
  swat3_replay_mix_i32(r, 0x32, kit->ammo_slot);
  swat3_replay_mix_i32(r, 0x33, kit->flashbangs);
  swat3_replay_mix_i32(r, 0x34, kit->burst_left);
  swat3_replay_mix_i32(r, 0x35, kit->fire_cooldown);
  swat3_replay_mix_i32(r, 0x2f, kit->reload_ticks);
  swat3_replay_mix_i32(r, 0x36, kit->zoomed);
  swat3_replay_mix_f32(r, 0x38, kit->recoil);
  swat3_replay_mix_u8(r, 0x40, kit->active_util);
  swat3_replay_mix_u8(r, 0x41, kit->channel_kind);
  swat3_replay_mix_u8(r, 0x42, kit->optiwand_active);
  swat3_replay_mix_i32(r, 0x43, (int32_t)kit->channel_target);
  swat3_replay_mix_u32(r, 0x44, kit->channel_ticks);
  for (int u = 0; u < SWAT3_UTIL_COUNT; u++)
    swat3_replay_mix_u8(r, 0x45, kit->util_counts[u]);
  swat3_replay_mix_u8(r, 0x8d, kit->stingers);
  swat3_replay_mix_u8(r, 0x8e, kit->wedges);
  for (int a = 0; a < 2; a++) {
    for (size_t w = 0; w < count; w++) {
      uint32_t packed = (uint32_t)kit->mag_ammo[a][w] |
                        (uint32_t)kit->reserve_ammo[a][w] << 16;
      swat3_replay_mix_u32(r, 0x2d, packed);
    }
  }
}

static void mix_inj(struct swat3_replay *r, const struct swat3_injury_state *inj)
{
  swat3_replay_mix_u32(r, 0x46, inj->wounded_zones);
  swat3_replay_mix_u32(r, 0x47, ((uint32_t)inj->skill_loss << 16) |
                                ((uint32_t)inj->leg_injury << 8) |
                                (uint32_t)inj->arm_injury);
  swat3_replay_mix_u32(r, 0x48, ((uint32_t)inj->last_hit_zone << 24) |
                                ((uint32_t)inj->armor_id << 16) |
                                ((uint32_t)inj->gas_ticks << 8) |
                                (uint32_t)inj->incap_lethal);
}

static void mix_pos(struct swat3_replay *r, uint8_t tag, struct swat3_vec3 pos)
{
  pos = sanitize_ai_pos(pos);
  swat3_replay_mix_f32(r, tag, pos.x);
  swat3_replay_mix_f32(r, tag, pos.y);
  swat3_replay_mix_f32(r, tag, pos.z);
}

void swat3_sim_mix_replay(const struct swat3_sim *sim, struct swat3_replay *r)
{
  if (!sim || !r)
    return;
  swat3_replay_mix_u64(r, 0x1f, sim->tick);
  swat3_replay_mix_f32(r, 0x20, sim->player.pos.x);
  swat3_replay_mix_f32(r, 0x21, sim->player.pos.y);
  swat3_replay_mix_f32(r, 0x22, sim->player.pos.z);
  swat3_replay_mix_f32(r, 0x23, sim->player.yaw_rad);
  swat3_replay_mix_f32(r, 0x24, sim->player.pitch_rad);
  swat3_replay_mix_i32(r, 0x25, sim->score.total_score);
  swat3_replay_mix_u64(r, 0x37, sim_catalog_signature(sim));
  swat3_replay_mix_u64(r, 0x6a, sim->roster.mission_signature);
  swat3_replay_mix_u64(r, 0x75, sim->ballistics.overlay_signature);
  swat3_replay_mix_u64(r, 0x49, sim->disarmed_devices);
  if (sim->mission_exit_cell)
    swat3_replay_mix_u32(r, 0x76, (uint32_t)sim->mission_exit_cell);
  if (sim->device_objective_required) {
    swat3_replay_mix_u64(r, 0x77, sim->device_objective_mask);
    swat3_replay_mix_u32(r, 0x78, sim->device_objective_required);
  }
  if (sim->narrest_objectives) {
    swat3_replay_mix_u32(r, 0x79, sim->narrest_objectives);
    for (unsigned i = 0; i < sim->narrest_objectives; i++) {
      swat3_replay_mix_u64(r, 0x7a, sim->arrest_objectives[i].targets);
      swat3_replay_mix_u32(r, 0x7b, sim->arrest_objectives[i].required);
    }
  }
  if (sim->nrescue_objectives) {
    swat3_replay_mix_u32(r, 0x82, sim->nrescue_objectives);
    for (unsigned i = 0; i < sim->nrescue_objectives; i++) {
      swat3_replay_mix_u64(r, 0x83, sim->rescue_objectives[i].targets);
      swat3_replay_mix_u32(r, 0x84, sim->rescue_objectives[i].required);
    }
  }
  if (sim->nneutralize_objectives) {
    swat3_replay_mix_u32(r, 0x87, sim->nneutralize_objectives);
    for (unsigned i = 0; i < sim->nneutralize_objectives; i++) {
      swat3_replay_mix_u64(r, 0x88, sim->neutralize_objectives[i].targets);
      swat3_replay_mix_u32(r, 0x89, sim->neutralize_objectives[i].required);
    }
  }
  if (sim->shot_device_mask)
    swat3_replay_mix_u64(r, 0x8a, sim->shot_device_mask);
  if (sim->prevent_event_mask || sim->require_event_mask)
    swat3_replay_mix_u32(r, 0x8b, ((uint32_t)sim->prevent_event_mask << 16) | sim->require_event_mask);
  swat3_replay_mix_u32(r, 0x53, sim->rng_state);
  swat3_replay_mix_u8(r, 0x6c, sim->selected_entry);
  swat3_replay_mix_u32(r, 0x6d, sim->spawn_seed);
  swat3_replay_mix_u32(r, 0x80,
                       ((uint32_t)sim->officer_injured_mask << 16) | sim->officer_down_mask);
  swat3_replay_mix_u32(r, 0x81,
                       ((uint32_t)sim->officer_evac_mask << 16) | sim->officer_ff_mask);
  swat3_replay_mix_u32(r, 0x85,
                       ((uint32_t)sim->mission_aborted << 24) |
                       ((uint32_t)sim->exit_triggered << 16) |
                       ((uint32_t)sim->targets_hit << 8) | sim->noshoots_hit);
  swat3_replay_mix_u32(r, 0x8c, ((uint32_t)sim->valor_earned << 16) | sim->scene_event_mask);
  swat3_replay_mix_mem(r, sim->tutorial_key, strlen(sim->tutorial_key) + 1);
  if (sim->nsim_triggers) {
    size_t ntrig = sim->nsim_triggers <= SWAT3_MAX_SIM_TRIGGERS ? sim->nsim_triggers : SWAT3_MAX_SIM_TRIGGERS;
    swat3_replay_mix_mem(r, sim->trig_state, ntrig);
  }
  if (sim->loaded == 1 && sim->sub_xfms) {
    uint8_t sh[32] = {0};
    for (uint32_t m = 0; m < sim->scn.nsubmodels && m < 256u; m++) {
      if (sim->sub_xfms[m].hidden)
        sh[m >> 3] |= (uint8_t)(1u << (m & 7u));
    }
    swat3_replay_mix_mem(r, sh, sizeof sh);
  }
  for (size_t k = 0; k < SWAT3_MAX_TRIG_SCHED; k++) {
    uint32_t rem = sim_sched_rem_ticks(sim->trig_sched[k]);
    if (rem) {
      swat3_replay_mix_u32(r, 0x86,
                           ((uint32_t)sim->trig_sched[k].trig_idx << 24) |
                           ((uint32_t)sim->trig_sched[k].state_hi << 16) |
                           (uint32_t)sim->trig_sched[k].rem_lo);
    }
  }
  swat3_replay_mix_mem(r, sim->scenario_path, strlen(sim->scenario_path) + 1);
  swat3_replay_mix_u8(r, 0x63, sim->squad_id);
  for (int s = 0; s < 5; s++)
    swat3_replay_mix_u8(r, 0x64, sim->squad_slots[s]);
  if (sim->roster.officers) {
    for (int oid = 1; oid < SWAT3_ROSTER_COUNT; oid++) {
      const struct swat3_officer_def *o = &sim->roster.officers[oid];
      swat3_replay_mix_mem(r, o->first, strlen(o->first) + 1);
      swat3_replay_mix_mem(r, o->last, strlen(o->last) + 1);
      swat3_replay_mix_mem(r, o->nick, strlen(o->nick) + 1);
      swat3_replay_mix_mem(r, o->race, strlen(o->race) + 1);
      swat3_replay_mix_u8(r, 0x6b, o->years);
    }
  }
  swat3_replay_mix_u8(r, 0x65, sim->active_camo);
  swat3_replay_mix_u8(r, 0x66, sim->player.officer_id);
  swat3_replay_mix_i32(r, 0x67, (int32_t)sim->player.skin_idx);
  if (sim->player.melee_cooldown)
    swat3_replay_mix_u8(r, 0xab, sim->player.melee_cooldown);
  for (size_t s = 0; s < 10; s++) {
    if (sim->slot_melee_cooldown[s])
      swat3_replay_mix_u32(r, 0xac, ((uint32_t)s << 8) | sim->slot_melee_cooldown[s]);
  }
  mix_kit(r, &sim->player.kit, sim->weapons.count);
  mix_inj(r, &sim->player.inj);
  for (size_t i = 0; i < sim->nnpcs; i++) {
    swat3_replay_mix_u8(r, 0x26, (uint8_t)sim->npcs[i].state);
    swat3_replay_mix_f32(r, 0x27, sim->npcs[i].pos.x);
    swat3_replay_mix_f32(r, 0x28, sim->npcs[i].pos.z);
    swat3_replay_mix_f32(r, 0x29, sim->npcs[i].yaw_rad);
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER) {
      mix_kit(r, &sim->npcs[i].kit, sim->weapons.count);
      if (sim->npcs[i].flashlight_on)
        swat3_replay_mix_u8(r, 0x7c, 1);
    }
    mix_inj(r, &sim->npcs[i].inj);
    swat3_replay_mix_f32(r, 0x62, sim->npcs[i].stun_sec > 0.f ? sim->npcs[i].stun_sec : 0.f);
    swat3_replay_mix_u8(r, 0x68, sim->npcs[i].officer_id);
    swat3_replay_mix_i32(r, 0x69, (int32_t)sim->npcs[i].skin_idx);
    swat3_replay_mix_i32(r, 0x30, sim->npcs[i].health);
    swat3_replay_mix_u8(r, 0x6e, (uint8_t)sim->npcs[i].role);
    swat3_replay_mix_u8(r, 0x6f, sim->npcs[i].friendly);
    swat3_replay_mix_u8(r, 0x70, (uint8_t)sim->npcs[i].armed);
    swat3_replay_mix_i32(r, 0x71, (int32_t)sim->npcs[i].primary_wpn);
    swat3_replay_mix_i32(r, 0x72, (int32_t)sim->npcs[i].secondary_wpn);
    swat3_replay_mix_u32(r, 0x73, (uint32_t)sim->npcs[i].primary_ammo);
    swat3_replay_mix_u32(r, 0x74, (uint32_t)sim->npcs[i].secondary_ammo);
    if (sim->tac_graph && i < SWAT3_TAC_MAX_NPCS &&
        sim->npcs[i].role == SWAT3_ROLE_SUSPECT && sim->npcs[i].active &&
        (sim->tac_graph->nnodes > 0 || sim->tac_graph->ngroups > 0 ||
         sim->tac_graph->npc[i].alt_route != 0u ||
         sim->tac_graph->npc[i].alt_route_ticks != 0u ||
         sim->tac_graph->npc[i].patrol_node >= 0 ||
         sim->tac_graph->npc[i].group_idx >= 0 ||
         sim->tac_graph->npc[i].alt_door_idx != -1 ||
         sim->tac_graph->npc[i].archetype != SWAT4_ARCH_STANDARD ||
         sim->tac_graph->npc[i].is_boss != 0)) {
      const struct swat3_npc_tac_state *ts = &sim->tac_graph->npc[i];
      swat3_replay_mix_i32(r, 0x8e, ts->group_idx);
      swat3_replay_mix_i32(r, 0x8f, ts->patrol_node);
      swat3_replay_mix_u8(r, 0x90, ts->alt_route);
      swat3_replay_mix_u8(r, 0x91, ts->alt_route_ticks);
      swat3_replay_mix_i32(r, 0x92, ts->alt_door_idx);
      swat3_replay_mix_f32(r, 0x93, ts->alt_goal.x);
      swat3_replay_mix_f32(r, 0x94, ts->alt_goal.y);
      swat3_replay_mix_f32(r, 0x95, ts->alt_goal.z);
      swat3_replay_mix_u8(r, 0x96, (uint8_t)ts->archetype);
      swat3_replay_mix_u8(r, 0x97, ts->is_boss);
    }
    if (sim->npcs[i].ai_mode || (sim->npcs[i].ai_flags & 0x0Fu) ||
        sim->npcs[i].ai_target_p1 || sim->npcs[i].ai_timer) {
      uint32_t packed_ai = ((uint32_t)sim->npcs[i].ai_mode << 24) |
                           ((uint32_t)(sim->npcs[i].ai_flags & 0x0Fu) << 16) |
                           ((uint32_t)sim->npcs[i].ai_target_p1 << 8) |
                           (uint32_t)sim->npcs[i].ai_timer;
      swat3_replay_mix_u32(r, 0x9f, packed_ai);
    }
  }
  for (size_t d = 0; d < sim->ndoors; d++) {
    swat3_replay_mix_f32(r, 0x2a, sim->doors[d].open_deg);
    swat3_replay_mix_u8(r, 0x4a, sim->doors[d].locked);
    swat3_replay_mix_u8(r, 0x4b,
                        (uint8_t)(sim->doors[d].c2_planted | (sim->doors[d].bang_pending << 1) |
                                  (sim->doors[d].door_flags << 2)));
    swat3_replay_mix_i32(r, 0x4c, sim->doors[d].breached);
  }
  for (size_t i = 0; i < SWAT3_MAX_THROWN; i++) {
    swat3_replay_mix_u8(r, 0x4d, sim->thrown[i].active);
    if (sim->thrown[i].active) {
      swat3_replay_mix_u8(r, 0x54, sim->thrown[i].kind);
      swat3_replay_mix_u8(r, 0x55, sim->thrown[i].owner_slot);
      swat3_replay_mix_f32(r, 0x4e, sim->thrown[i].pos.x);
      swat3_replay_mix_f32(r, 0x56, sim->thrown[i].pos.y);
      swat3_replay_mix_f32(r, 0x61, sim->thrown[i].pos.z);
      swat3_replay_mix_f32(r, 0x57, sim->thrown[i].vel.x);
      swat3_replay_mix_f32(r, 0x58, sim->thrown[i].vel.y);
      swat3_replay_mix_f32(r, 0x59, sim->thrown[i].vel.z);
      swat3_replay_mix_u32(r, 0x4f, sim->thrown[i].fuse_ticks);
    }
  }
  for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; i++) {
    swat3_replay_mix_u8(r, 0x50, sim->gas_clouds[i].active);
    if (sim->gas_clouds[i].active) {
      swat3_replay_mix_f32(r, 0x5a, sim->gas_clouds[i].pos.x);
      swat3_replay_mix_f32(r, 0x5b, sim->gas_clouds[i].pos.y);
      swat3_replay_mix_f32(r, 0x5c, sim->gas_clouds[i].pos.z);
      swat3_replay_mix_f32(r, 0x5d, sim->gas_clouds[i].radius);
      swat3_replay_mix_u32(r, 0x51, sim->gas_clouds[i].ticks_left);
      if (sim->gas_clouds[i].pad0[0])
        swat3_replay_mix_u8(r, 0x8f, sim->gas_clouds[i].pad0[0]);
    }
  }
  for (size_t i = 0; i < SWAT3_MAX_CHEMLITES; i++) {
    swat3_replay_mix_u8(r, 0x52, sim->chemlites[i].active);
    if (sim->chemlites[i].active) {
      swat3_replay_mix_f32(r, 0x5e, sim->chemlites[i].pos.x);
      swat3_replay_mix_f32(r, 0x5f, sim->chemlites[i].pos.y);
      swat3_replay_mix_f32(r, 0x60, sim->chemlites[i].pos.z);
    }
  }
  if (sim->swat4.flags || sim->swat4.roe_unauth || sim->swat4.sniper_state) {
    swat3_replay_mix_u8(r, 0x90, sim->swat4.flags);
    swat3_replay_mix_u8(r, 0x91, sim->swat4.roe_unauth);
    swat3_replay_mix_u8(r, 0x92, sim->swat4.sniper_state);
    swat3_replay_mix_u8(r, 0x93, sim->swat4.team_cmd[0]);
    swat3_replay_mix_u8(r, 0x94, sim->swat4.team_cmd[1]);
    for (int c = 0; c < 3; c++)
      swat3_replay_mix_u8(r, 0x95, sim->swat4.hold_cmd[c]);
  }
  if (sim->cmd_state.elem_order || sim->cmd_state.team_order[0] ||
      sim->cmd_state.team_order[1] || sim->cmd_state.player_subordinate ||
      sim->cmd_state.ai_lead_order || sim->cmd_state.sub_response) {
    swat3_replay_mix_u8(r, 0x96, sim->cmd_state.elem_order);
    swat3_replay_mix_u8(r, 0x97, sim->cmd_state.team_order[0]);
    swat3_replay_mix_u8(r, 0x98, sim->cmd_state.team_order[1]);
    swat3_replay_mix_u8(r, 0x99, sim->cmd_state.team_flags[0]);
    swat3_replay_mix_u8(r, 0x9a, sim->cmd_state.team_flags[1]);
    swat3_replay_mix_u8(r, 0x9b, sim->cmd_state.player_subordinate);
    swat3_replay_mix_u8(r, 0x9c, sim->cmd_state.ai_lead_order);
    swat3_replay_mix_u8(r, 0x9d, sim->cmd_state.sub_response);
    swat3_replay_mix_i32(r, 0x9e, (int32_t)sim->cmd_state.team_door_idx[0]);
    swat3_replay_mix_i32(r, 0x9e, (int32_t)sim->cmd_state.team_door_idx[1]);
    swat3_replay_mix_u32(r, 0x9e, sim->cmd_state.ai_lead_timer);
  }
  r->h = swat3_world_entities_hash(sim->world_entities, r->h);
}

static uint32_t pack_officer_report(const struct swat3_officer_report *report)
{
  return (uint32_t)report->custody | ((uint32_t)report->evidence << 8) |
         ((uint32_t)report->devices << 16);
}

static int ai_snapshot_reroute_cell_valid(const struct swat3_sim *sim, uint8_t rrc)
{
  return sim->sa.ncells > 0 && rrc >= 1u && rrc <= SWAT3_SA_MAX_CELLS &&
         (int)rrc <= sim->sa.ncells;
}

void swat3_sim_mix_coop_replay(const struct swat3_sim *sim, struct swat3_replay *r)
{
  if (!sim || !r)
    return;
  swat3_sim_mix_replay(sim, r);
  swat3_replay_mix_u8(r, 0xa0, sim->player_trail_count);
  swat3_replay_mix_u8(r, 0xa1, sim->player_trail_head);
  for (size_t age = 0; age < sim->player_trail_count && age < SWAT3_PLAYER_TRAIL_MAX; age++)
    mix_pos(r, 0xa2, sim->player_trail[trail_index(sim->player_trail_head, age)]);
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
    if (!sim->npcs[i].active)
      continue;
    const uint8_t has_alert =
        (uint8_t)(sim->npc_has_alert[i] != 0u && ai_pos_finite(sim->npc_alert_pos[i]));
    const uint8_t max_kind = (uint8_t)(2u + 2u * SWAT3_SA_MAX_CELLS);
    const uint8_t kind =
        has_alert && sim->npc_alert_kind[i] <= max_kind ? sim->npc_alert_kind[i] : 0u;
    if (is_active_ai_officer(&sim->npcs[i])) {
      swat3_replay_mix_u8(r, 0xa3, sim->officer_stuck_ticks[i]);
    } else if (sim->npcs[i].role != SWAT3_ROLE_OFFICER && has_alert) {
      const int is_rerouted = kind >= (uint8_t)(3u + SWAT3_SA_MAX_CELLS);
      const int rrc_ok = ai_snapshot_reroute_cell_valid(sim, sim->npc_reroute_cell[i]);
      if (rrc_ok && (sim->npc_reroute_mask[i] != 0u || is_rerouted)) {
        if (sim->npc_reroute_mask[i] != 0u)
          swat3_replay_mix_u8(r, 0xa3, sim->npc_reroute_mask[i]);
        swat3_replay_mix_u8(r, 0xaa, sim->npc_reroute_cell[i]);
      }
    }
    swat3_replay_mix_u8(r, 0xa4, (uint8_t)(has_alert ? (1u + kind) : 0u));
    if (has_alert)
      mix_pos(r, 0xa5, sim->npc_alert_pos[i]);
    swat3_replay_mix_u8(r, 0xa6, sim->npc_burst_left[i]);
    swat3_replay_mix_u8(r, 0xa7, sim->npc_shots_in_mag[i]);
    swat3_replay_mix_u8(r, 0xa8, sim->npc_reload_ticks[i]);
    swat3_replay_mix_u8(r, 0xa9, sim->npc_patrol_pause[i]);
  }
  swat3_replay_mix_u32(r, 0x7d, pack_officer_report(&sim->player.report));
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *officer = &sim->npcs[i];
    if (!officer->active || officer->role != SWAT3_ROLE_OFFICER)
      continue;
    swat3_replay_mix_u32(r, 0x7d, pack_officer_report(&officer->report));
    swat3_replay_mix_f32(r, 0x7e, officer->lean);
    swat3_replay_mix_u8(r, 0x7f, officer->crouched);
  }
  swat3_replay_mix_mem(r, &sim->mp, offsetof(struct swat3_mp_state, pad));
  swat3_replay_mix_mem(r, sim->mp.slots, sizeof sim->mp.slots);
  swat3_replay_mix_mem(r, sim->mp.evacs, sizeof sim->mp.evacs);
  if (swat3_mp_is_swat4_mode(sim->mp.gamemode)) {
    const struct swat4_mp_obj_state *obj = &sim->mp.obj;
    swat3_replay_mix_mem(r, obj, offsetof(struct swat4_mp_obj_state, bomb_tick_mask) +
                                 sizeof obj->bomb_tick_mask);
    swat3_replay_mix_mem(r, obj->bomb_defuse_ticks, sizeof obj->bomb_defuse_ticks);
    swat3_replay_mix_mem(r, obj->bomb_pos, sizeof obj->bomb_pos);
    swat3_replay_mix_mem(r, &obj->goal_pos, sizeof obj->goal_pos);
    swat3_replay_mix_mem(r, &obj->case_pos, sizeof obj->case_pos);
    if (sim->mp.gamemode == SWAT3_SIM_MP_SMASH_AND_GRAB)
      swat3_replay_mix_mem(r, &obj->case_home_pos, sizeof obj->case_home_pos);
  }
}

static void npc_use_interact(struct swat3_sim *sim, struct swat3_npc *o)
{
  notify_trigger_use(sim, swat3_sim_officer_eye(o), o->yaw_rad, o->pitch_rad);
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER)
      continue;
    if (n->state == SWAT3_NPC_SURRENDERING &&
        swat3_sim_can_reach(sim, o->pos, n->pos, 92.f)) {
      swat3_sim_restrain_contact(sim, n, &o->report);
      return;
    }
    if (n->state == SWAT3_NPC_INCAPACITATED && !n->reported_toc &&
        swat3_sim_can_reach(sim, o->pos, n->pos, 92.f)) {
      n->reported_toc = 1;
      sim->score.toc_reports++;
      o->report.custody++;
      swat3_sim_push_radio(sim, swat3_role_is_noncombatant(n->role)
                                ? "Element to TOC: Injured civilian, need EMT."
                                : "Element to TOC: Suspect down, standing by for trailers.");
      return;
    }
  }
  if (o >= sim->npcs && o < sim->npcs + sim->nnpcs) {
    int rep_slot = swat3_sim_officer_slot_of_npc(sim, (size_t)(o - sim->npcs));
    for (size_t i = 0; i < sim->nnpcs; i++) {
      struct swat3_npc *n = &sim->npcs[i];
      if (!n->active || n->role != SWAT3_ROLE_OFFICER ||
          n->state != SWAT3_NPC_INCAPACITATED || n->reported_toc)
        continue;
      if (swat3_sim_can_reach(sim, o->pos, n->pos, 92.f)) {
        (void)swat3_sim_evacuate_downed_officer(sim, rep_slot, n, &o->report);
        return;
      }
    }
  }
  if (secure_nearby_evidence(sim, o->pos, &o->report))
    return;
  int best_d = -1;
  float best_dist2 = 125.f * 125.f;
  for (size_t i = 0; i < sim->ndoors; i++) {
    if (swat3_door_is_trigger_only(&sim->doors[i]))
      continue;
    struct swat3_vec3 mid = swat3_door_midpoint(sim, &sim->doors[i]);
    float dx = mid.x - o->pos.x, dz = mid.z - o->pos.z;
    float dy = fabsf(mid.y - o->pos.y);
    float d2 = dx * dx + dz * dz;
    if (dy < 72.f && d2 < best_dist2) {
      best_dist2 = d2;
      best_d = (int)i;
    }
  }
  if (best_d >= 0) {
    struct swat3_door *d = &sim->doors[best_d];
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, d);
    if ((d->locked || (d->door_flags & SWAT3_DOOR_WEDGED)) && fabsf(d->target_deg) < 5.0f) {
      swat3_sim_emit_sound(sim, SWAT3_SA_DOOR, dmid, -1, "@DOOR:cantopen");
      swat3_sim_push_radio(sim, (d->door_flags & SWAT3_DOOR_WEDGED)
                                ? "10-David: Door is wedged - use Toolkit or C2."
                                : "10-David: Door is locked - use Toolkit or C2.");
      return;
    }
    int closing = fabsf(d->target_deg) >= 5.0f;
    d->target_deg = closing ? 0.0f : d->max_deg;
    swat3_ai_notify_event(sim, SWAT3_SA_DOOR, dmid);
    if (closing)
      swat3_sim_emit_sound(sim, SWAT3_SA_DOOR, dmid, -1, "@DOOR:close");
  }
}

static int coop_spawn_overlaps(struct swat3_vec3 a, struct swat3_vec3 b)
{
  /* Actors on separate decks can occupy the same horizontal coordinates. */
  return fabsf(a.y - b.y) < 68.f && hypotf(a.x - b.x, a.z - b.z) <= 20.f;
}

int swat3_sim_prepare_ten_player_coop(struct swat3_sim *sim)
{
  enum { SQUAD_OFFICERS = 4, EXTRA_OFFICERS = 5, FULL_SQUAD = SQUAD_OFFICERS + EXTRA_OFFICERS };
  if (!sim || sim->loaded != 1 || sim->scenario_path[0])
    return -1;

  struct swat3_npc *officers[SQUAD_OFFICERS];
  unsigned officer_count = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *npc = &sim->npcs[i];
    if (!npc->active || npc->role != SWAT3_ROLE_OFFICER)
      continue;
    if (officer_count < SQUAD_OFFICERS)
      officers[officer_count] = npc;
    officer_count++;
  }
  if (officer_count == FULL_SQUAD)
    return 0;
  if (officer_count != SQUAD_OFFICERS || sim->nnpcs > SWAT3_MAX_NPCS - EXTRA_OFFICERS)
    return -1;

  struct swat3_vec3 spawns[FULL_SQUAD];
  unsigned count = 0;
  for (uint32_t i = 0; i < sim->scn.nentities; i++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[i];
    if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "coop_start"))
      continue;
    const char *entry = swat3_scn_ent_get(ent, "Entry");
    char *end;
    const long index = entry ? strtol(entry, &end, 10) : 0;
    if ((entry && (end == entry || *end)) || index != sim->selected_entry)
      continue;

    struct swat3_vec3 pos;
    if (count == FULL_SQUAD || parse_v3(swat3_scn_ent_get(ent, "origin"), &pos) ||
        !isfinite(pos.x) || !isfinite(pos.y) || !isfinite(pos.z))
      return -1;
    pos.y = find_floor_y(sim, pos.x, pos.y, pos.z);
    if (swat3_sa_floor_cell_at(&sim->sa, &sim->scn, pos.x, pos.y, pos.z) < 0 ||
        coop_spawn_overlaps(pos, sim->player.pos))
      return -1;
    for (unsigned j = 0; j < count; j++)
      if (coop_spawn_overlaps(pos, spawns[j]))
        return -1;
    spawns[count++] = pos;
  }
  if (count != FULL_SQUAD && count != EXTRA_OFFICERS) {
    if (!(sim->swat4.flags & SWAT4_SIM_ACTIVE) || count != 0u)
      return -1;
    static const float k_dirs[8][2] = {
      { 1.f, 0.f }, { 0.f, 1.f }, { -1.f, 0.f }, { 0.f, -1.f },
      { 0.707f, 0.707f }, { -0.707f, 0.707f }, { -0.707f, -0.707f }, { 0.707f, -0.707f }
    };
    static const float k_radii[4] = { 48.f, 78.f, 112.f, 148.f };
    for (size_t ri = 0; ri < 4u && count < EXTRA_OFFICERS; ri++) {
      for (size_t di = 0; di < 8u && count < EXTRA_OFFICERS; di++) {
        struct swat3_vec3 pos = {
          sim->player.pos.x + k_dirs[di][0] * k_radii[ri],
          sim->player.pos.y,
          sim->player.pos.z + k_dirs[di][1] * k_radii[ri]
        };
        pos.y = find_floor_y(sim, pos.x, pos.y, pos.z);
        if (swat3_sa_floor_cell_at(&sim->sa, &sim->scn, pos.x, pos.y, pos.z) < 0 ||
            coop_spawn_overlaps(pos, sim->player.pos))
          continue;
        int bad = 0;
        for (size_t j = 0; j < sim->nnpcs && !bad; j++)
          if (sim->npcs[j].active && coop_spawn_overlaps(pos, sim->npcs[j].pos)) bad = 1;
        for (unsigned j = 0; j < count && !bad; j++)
          if (coop_spawn_overlaps(pos, spawns[j])) bad = 1;
        if (!bad)
          spawns[count++] = pos;
      }
    }
    while (count < EXTRA_OFFICERS) {
      float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
      float rx = fz, rz = -fx;
      float back = 96.0f + (float)count * 26.0f;
      float side = (count & 1u) ? 42.0f : -42.0f;
      struct swat3_vec3 pos = {
        sim->player.pos.x - fx * back + rx * side,
        sim->player.pos.y,
        sim->player.pos.z - fz * back + rz * side
      };
      spawns[count++] = pos;
    }
  }

  /* A complete layout replaces the four standard officer positions. A
   * five-position layout keeps those officers at their mission starts. */
  const unsigned reserve_start = count == FULL_SQUAD ? SQUAD_OFFICERS : 0;
  for (unsigned i = 0; i < count; i++) {
    const struct swat3_vec3 pos = spawns[i];
    for (size_t j = 0; j < sim->nnpcs; j++) {
      const struct swat3_npc *npc = &sim->npcs[j];
      if (!npc->active || (reserve_start && npc->role == SWAT3_ROLE_OFFICER))
        continue;
      if (coop_spawn_overlaps(pos, npc->pos))
        return -1;
    }
  }

  for (unsigned i = 0; i < reserve_start; i++)
    officers[i]->pos = spawns[i];
  for (unsigned i = 0; i < EXTRA_OFFICERS; i++) {
    struct swat3_npc *npc = &sim->npcs[sim->nnpcs++];
    *npc = (struct swat3_npc){
      .pos = spawns[reserve_start + i], .yaw_rad = sim->player.yaw_rad, .health = 100,
      .active = 1, .friendly = 1, .role = SWAT3_ROLE_OFFICER, .state = SWAT3_NPC_IDLE,
      .primary_wpn = SWAT3_NO_WEAPON, .secondary_wpn = SWAT3_NO_WEAPON,
      .kit = sim->player.kit,
    };
    apply_officer_npc_roster(sim, npc, "Co-op", i < 2 ? "swt_red" : "swt_blue", 0);
    snprintf(npc->name, sizeof npc->name, "Co-op %u", SQUAD_OFFICERS + i + 2);
  }
  return 0;
}

int swat3_sim_prepare_mp_slots(struct swat3_sim *sim, int max_players)
{
  if (!sim || sim->loaded == 0)
    return -1;
  if (max_players < 2) max_players = 2;
  if (max_players > 10) max_players = 10;
  size_t need = (size_t)(max_players - 1);
  if (max_players == 10 && sim->loaded == 1 && !sim->scenario_path[0])
    (void)swat3_sim_prepare_ten_player_coop(sim);

  size_t existing = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER) {
      if (existing < need) {
        sim->npcs[i].active = 1;
        existing++;
      } else {
        sim->npcs[i].active = 0;
      }
    }
  }
  static const float k_dirs[8][2] = {
    { 1.f, 0.f }, { 0.f, 1.f }, { -1.f, 0.f }, { 0.f, -1.f },
    { 0.707f, 0.707f }, { -0.707f, 0.707f }, { -0.707f, -0.707f }, { 0.707f, -0.707f }
  };
  while (existing < need && sim->nnpcs < SWAT3_MAX_NPCS) {
    float ang_x = k_dirs[existing & 7u][0];
    float ang_z = k_dirs[existing & 7u][1];
    float ring = 42.f + (float)(existing / 8u) * 32.f;
    struct swat3_vec3 pos = {
      sim->player.pos.x + ang_x * ring,
      sim->player.pos.y,
      sim->player.pos.z + ang_z * ring
    };
    if (sim->loaded == 1)
      pos.y = find_floor_y(sim, pos.x, pos.y, pos.z);
    struct swat3_npc *npc = &sim->npcs[sim->nnpcs++];
    *npc = (struct swat3_npc){
      .pos = pos, .yaw_rad = sim->player.yaw_rad, .health = 100,
      .active = 1, .friendly = 1, .role = SWAT3_ROLE_OFFICER, .state = SWAT3_NPC_IDLE,
      .primary_wpn = SWAT3_NO_WEAPON, .secondary_wpn = SWAT3_NO_WEAPON,
      .kit = sim->player.kit,
    };
    apply_officer_npc_roster(sim, npc, "Co-op",
                             (existing & 1u) == 0u ? "swt_red" : "swt_blue", 0);
    snprintf(npc->name, sizeof npc->name, "MP Slot %zu", existing + 2u);
    existing++;
  }
  return existing >= need ? 0 : -1;
}

void swat3_sim_step_coop(struct swat3_sim *sim, uint32_t active_mask,
                         const struct swat3_input_state *slots, size_t nslots)
{
  if (!sim || !slots || nslots == 0)
    return;

  for (size_t s = 1; s < sizeof sim->mp.slots / sizeof sim->mp.slots[0]; s++) {
    if (sim->slot_melee_cooldown[s] > 0u)
      sim->slot_melee_cooldown[s]--;
  }
  size_t off_seen = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *o = &sim->npcs[i];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER)
      continue;
    size_t slot_id = off_seen + 1u;
    off_seen++;
    if (slot_id < nslots && slot_id < 10u &&
        (active_mask & (1u << slot_id)) != 0u) {
      const struct swat3_input_state *ci = &slots[slot_id];
      struct swat3_input_state restrained_input;
      if (swat3_mp_slot_restrained(sim, (int)slot_id)) {
        restrained_input = *ci;
        restrained_input.move_x = 0.f;
        restrained_input.move_y = 0.f;
        restrained_input.actions = 0u;
        ci = &restrained_input;
      }
      uint32_t actions = ci->actions;
      uint32_t prev_coop = sim->slot_prev_actions[slot_id];
      uint32_t pressed = actions & ~prev_coop;
      sim->slot_prev_actions[slot_id] = actions;
      const int shove = take_melee_press(actions, prev_coop, &pressed);
      if (o->health <= 0 || o->state == SWAT3_NPC_INCAPACITATED) {
        o->human_controlled = 1;
        o->flashlight_on = 0;
        swat3_items_step_actor(sim, (int)slot_id, actions, prev_coop);
        continue;
      }
      o->human_controlled = 1;
      if (o->stun_sec > 0.0f || o->inj.gas_ticks > 0) {
        o->kit.channel_kind = SWAT3_CHAN_NONE;
        o->kit.channel_ticks = 0;
        o->kit.channel_target = -1;
        o->kit.optiwand_active = 0;
        if (o->kit.fire_cooldown > 0) o->kit.fire_cooldown--;
        if (o->kit.muzzle_flash_ticks > 0) o->kit.muzzle_flash_ticks--;
        o->kit.burst_left = 0;
        o->kit.reload_ticks = 0;
        o->kit.recoil *= 0.8f;
        continue;
      }
      o->yaw_rad   -= ci->look_dx * 0.0045f;
      o->pitch_rad -= ci->look_dy * 0.0040f;
      if (o->pitch_rad >  1.22f) o->pitch_rad =  1.22f;
      if (o->pitch_rad < -1.22f) o->pitch_rad = -1.22f;

      o->lean = advance_lean(o->lean, actions);
      float fx = cosf(o->yaw_rad), fz = sinf(o->yaw_rad);
      float rx = fz, rz = -fx;
      const int running = (actions & SWAT3_ACTION_BIT(SWAT3_ACTION_RUN)) != 0;
      float spd = (running ? 6.2f : 3.6f) * swat3_mp_slot_speed_mult(sim, (int)slot_id);
      if (o->crouched)
        spd *= 0.6f;
      if (o->inj.leg_injury > 0)
        spd *= 1.0f - 0.5f * ((float)o->inj.leg_injury * 0.01f);
      float mx = fx * ci->move_y + rx * ci->move_x;
      float mz = fz * ci->move_y + rz * ci->move_x;
      float ml = sqrtf(mx * mx + mz * mz);
      if (ml > 0.01f) {
        if (ml > 1.0f) { mx /= ml; mz /= ml; }

        /* Stagger footsteps by officer slot so the whole squad does not
         * emit on the same tick. The lead advances sim->tick below. */
        if (swat3_sim_walk(sim, &o->pos, mx * spd, mz * spd) &&
            (sim->tick + 1u + slot_id) % FOOTSTEP_TICKS == 0u)
          swat3_ai_notify_event(sim, running ? SWAT3_SA_FOOTSTEP_RUN
                                             : SWAT3_SA_FOOTSTEP_STEALTH,
                                o->pos);
      }
      if (pressed & SWAT3_ACT_EXT_CROUCH)
        o->crouched = !o->crouched;
      if (pressed & SWAT3_ACT_EXT_FLASHLIGHT)
        o->flashlight_on = !o->flashlight_on;
      if ((actions & SWAT3_ACTION_BIT(SWAT3_ACTION_USE)) &&
          sim->mp.active_slots > 0u && swat3_mp_is_swat4_mode(sim->mp.gamemode) &&
          swat3_mp_on_use(sim, (int)slot_id,
                          (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_USE)) != 0u)) {
        actions &= ~SWAT3_ACTION_BIT(SWAT3_ACTION_USE);
        pressed &= actions;
      }
      if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_USE))
        npc_use_interact(sim, o);
      if (pressed & (SWAT3_ACTION_BIT(SWAT3_ACTION_ORDER_WHEEL) | SWAT3_ACT_EXT_SHOUT))
        swat3_ai_notify_officer_shout(sim, o);
      if ((pressed & SWAT3_ACT_EXT_FLASHBANG)&&o->kit.flashbangs>0) {
        o->kit.flashbangs--;
        o->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)o->kit.flashbangs;
        const struct swat3_vec3 o_eye_fb = swat3_sim_officer_eye(o);
        float deploy_dist = 110.0f;
        (void)swat3_sim_raycast_pose(sim, o_eye_fb, o->yaw_rad, 0.0f,
                                     110.0f, NULL, &deploy_dist);
        if (deploy_dist < 110.0f)
          deploy_dist = (deploy_dist > 8.0f) ? (deploy_dist - 8.0f)
                                             : fmaxf(0.0f, deploy_dist * 0.5f);
        struct swat3_vec3 b_orig = { o->pos.x, o->pos.y + 24.0f, o->pos.z };
        struct swat3_vec3 bpos = {
          o->pos.x + cosf(o->yaw_rad) * deploy_dist,
          o->pos.y + 24.0f,
          o->pos.z + sinf(o->yaw_rad) * deploy_dist
        };
        bpos = swat3_items_clamp_los(sim, b_orig, bpos);
        swat3_items_detonate_flashbang(sim, bpos);
      }
      swat3_items_step_actor(sim, (int)slot_id, actions, prev_coop);

      float pitch_kick;
      int ok_sfx = 0;
      const struct swat3_weapon *ogun = step_kit(sim, &o->kit, pressed, actions,
                                                 o->inj.arm_injury, &pitch_kick, &ok_sfx);
      emit_kit_sfx(sim, &o->kit, o->pos, ok_sfx);
      if (ogun) {
        swat3_ai_notify_gunshot(sim, &o->kit, o->pos);
        const struct swat3_vec3 o_eye = clear_shot_eye(sim, o->pos, swat3_sim_officer_eye(o));
        float hd = (ogun->zoom >= 2.0f || sm_ieq(ogun->key, "win70"))
                 ? 3200.f : 2200.f;
        float shot_pitch = o->pitch_rad + pitch_kick;
        swat3_ballistics_fire(sim, (int)i, o_eye, o->yaw_rad, shot_pitch,
                              ogun, o->kit.ammo_slot, &hd);
        notify_trigger_ray(sim, o_eye, o->yaw_rad, shot_pitch, hd + 2.0f, 8);
      }
      if (shove && sim->slot_melee_cooldown[slot_id] == 0u) {
        sim->slot_melee_cooldown[slot_id] = SWAT3_MELEE_COOLDOWN_TICKS;
        melee_shove(sim, &o->kit, swat3_sim_officer_eye(o), o->yaw_rad, o->pitch_rad, (int)i);
      }
    } else {
      if (o->human_controlled) {
        o->lean = 0.f;
        o->crouched = 0;
      }
      o->human_controlled = 0;
      o->flashlight_on = 0;
      if (slot_id < 10u)
        sim->slot_prev_actions[slot_id] = 0;
    }
  }

  swat3_sim_step(sim, &slots[0]);
}

static uint8_t clamp_u8(uint8_t value, uint8_t max)
{
  return value <= max ? value : max;
}

_Static_assert(3u + 2u * SWAT3_SA_MAX_CELLS <= 255u, "alert kind fits in uint8_t");

static void export_ai_snapshot(const struct swat3_sim *sim, struct swat3_ai_snap *ai)
{
  ai->version = SWAT3_AI_SNAP_VERSION;
  ai->trail_count = clamp_u8(sim->player_trail_count, SWAT3_PLAYER_TRAIL_MAX);
  ai->trail_head = ai->trail_count
      ? clamp_u8(sim->player_trail_head, SWAT3_PLAYER_TRAIL_MAX - 1) : 0u;
  for (size_t age = 0; age < ai->trail_count; age++) {
    const size_t i = trail_index(ai->trail_head, age);
    ai->trail_pos[i] = sanitize_ai_pos(sim->player_trail[i]);
  }
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
    if (!sim->npcs[i].active)
      continue;
    const unsigned has_alert =
        sim->npc_has_alert[i] != 0u && ai_pos_finite(sim->npc_alert_pos[i]);
    const uint8_t max_kind = (uint8_t)(2u + 2u * SWAT3_SA_MAX_CELLS);
    const uint8_t kind =
        has_alert && sim->npc_alert_kind[i] <= max_kind ? sim->npc_alert_kind[i] : 0u;
    const int is_rerouted = kind >= (uint8_t)(3u + SWAT3_SA_MAX_CELLS);
    const int rrc_ok = ai_snapshot_reroute_cell_valid(sim, sim->npc_reroute_cell[i]);
    if (is_active_ai_officer(&sim->npcs[i]))
      ai->officer_stuck[i] = sim->officer_stuck_ticks[i];
    else if (sim->npcs[i].role != SWAT3_ROLE_OFFICER && has_alert && rrc_ok &&
             (sim->npc_reroute_mask[i] != 0u || is_rerouted))
      ai->officer_stuck[i] = sim->npc_reroute_mask[i];
    ai->npc_has_alert[i] = (uint8_t)(has_alert ? (1u + kind) : 0u);
    ai->npc_burst_left[i] = sim->npc_burst_left[i];
    ai->npc_shots_in_mag[i] = sim->npc_shots_in_mag[i];
    ai->npc_reload_ticks[i] = sim->npc_reload_ticks[i];
    ai->npc_patrol_pause[i] = sim->npc_patrol_pause[i];
    if (has_alert)
      ai->npc_alert_pos[i] = sanitize_ai_pos(sim->npc_alert_pos[i]);
  }
}

static void import_ai_snapshot(struct swat3_sim *sim, const struct swat3_ai_snap *ai,
                               const uint8_t *reroute_cells)
{
  clear_ai_runtime_state(sim);
  if (ai->version == 0u)
    return;
  sim->player_trail_count = clamp_u8(ai->trail_count, SWAT3_PLAYER_TRAIL_MAX);
  if (sim->player_trail_count)
    sim->player_trail_head = clamp_u8(ai->trail_head, SWAT3_PLAYER_TRAIL_MAX - 1);
  for (size_t age = 0; age < sim->player_trail_count; age++) {
    const size_t i = trail_index(sim->player_trail_head, age);
    sim->player_trail[i] = sanitize_ai_pos(ai->trail_pos[i]);
  }
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
    if (!sim->npcs[i].active)
      continue;
    const uint8_t raw = ai->npc_has_alert[i];
    sim->npc_reload_ticks[i] = ai->npc_reload_ticks[i];
    sim->npc_burst_left[i] = ai->npc_burst_left[i];
    sim->npc_shots_in_mag[i] = ai->npc_shots_in_mag[i];
    sim->npc_has_alert[i] = raw != 0u;
    const uint8_t max_raw = (uint8_t)(3u + 2u * SWAT3_SA_MAX_CELLS);
    const uint8_t kind =
        (ai->version >= 2u && raw >= 2u && raw <= max_raw) ? (uint8_t)(raw - 1u) : 0u;
    sim->npc_alert_kind[i] = kind;
    if (is_active_ai_officer(&sim->npcs[i])) {
      sim->officer_stuck_ticks[i] = ai->officer_stuck[i];
    } else if (sim->npcs[i].role != SWAT3_ROLE_OFFICER && ai->version >= 2u && raw != 0u) {
      const int is_rerouted = kind >= (uint8_t)(3u + SWAT3_SA_MAX_CELLS);
      const uint8_t rrc = reroute_cells ? reroute_cells[i] : 0u;
      const int rrc_ok = ai_snapshot_reroute_cell_valid(sim, rrc);
      if (rrc_ok && (ai->officer_stuck[i] != 0u || is_rerouted)) {
        sim->npc_reroute_mask[i] = ai->officer_stuck[i];
        sim->npc_reroute_cell[i] = rrc;
      }
      if (!rrc_ok && is_rerouted)
        sim->npc_alert_kind[i] -= SWAT3_SA_MAX_CELLS;
    }
    sim->npc_patrol_pause[i] = ai->npc_patrol_pause[i];
    if (sim->npc_has_alert[i])
      sim->npc_alert_pos[i] = sanitize_ai_pos(ai->npc_alert_pos[i]);
  }
}

void swat3_sim_export_snapshot(const struct swat3_sim *sim,
                               struct swat3_sim_snapshot *out)
{
  if (!sim || !out)
    return;
  memset(out, 0, sizeof *out);
  if (sim->loaded == 2) {
    snprintf(out->map_name, sizeof out->map_name, "synthetic");
  } else if (sim->loaded == 1) {
    if (sim->loaded_map[0])
      snprintf(out->map_name, sizeof out->map_name, "%s", sim->loaded_map);
    else if (sim->current_mission < sim->nmissions)
      snprintf(out->map_name, sizeof out->map_name, "%s",
               sim->missions[sim->current_mission].map_name);
  }
  out->tick = sim->tick;
  out->weapon_signature = sim_catalog_signature(sim);
  out->disarmed_devices = sim->disarmed_devices;
  out->rng_state = sim->rng_state;
  out->prev_actions = sim->prev_actions;
  memcpy(out->slot_prev_actions, sim->slot_prev_actions, sizeof out->slot_prev_actions);
  memcpy(out->slot_melee_cooldown, sim->slot_melee_cooldown, sizeof out->slot_melee_cooldown);
  out->officer_injured_mask = sim->officer_injured_mask;
  out->officer_down_mask = sim->officer_down_mask;
  out->officer_evac_mask = sim->officer_evac_mask;
  out->officer_ff_mask = sim->officer_ff_mask;
  memcpy(out->trig_sched, sim->trig_sched, sizeof out->trig_sched);
  memcpy(out->tutorial_key, sim->tutorial_key, sizeof out->tutorial_key);
  out->exit_triggered = sim->exit_triggered;
  out->targets_hit = sim->targets_hit;
  out->noshoots_hit = sim->noshoots_hit;
  out->mission_aborted = sim->mission_aborted;
  out->scene_event_mask = sim->scene_event_mask;
  out->valor_earned = sim->valor_earned;
  memcpy(out->trig_state, sim->trig_state, sizeof out->trig_state);
  if (sim->loaded == 1 && sim->sub_xfms) {
    for (uint32_t m = 0; m < sim->scn.nsubmodels && m < 256u; m++) {
      if (sim->sub_xfms[m].hidden)
        out->sub_hidden_bits[m >> 3] |= (uint8_t)(1u << (m & 7u));
    }
  }
  out->player = sim->player;
  out->roe_mode = (int32_t)sim->roe_mode;
  out->active_cmd = (int32_t)sim->active_cmd;
  out->cmd_target = sim->cmd_target;
  out->ndoors = (uint32_t)sim->ndoors;
  memcpy(out->doors, sim->doors, sizeof out->doors);
  out->nnpcs = (uint32_t)sim->nnpcs;
  memcpy(out->npcs, sim->npcs, sizeof out->npcs);
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      continue;
    out->npcs[i].report = (struct swat3_officer_report){0};
    const int has_alert =
        sim->npc_has_alert[i] != 0u && ai_pos_finite(sim->npc_alert_pos[i]);
    const uint8_t max_kind = (uint8_t)(2u + 2u * SWAT3_SA_MAX_CELLS);
    const uint8_t kind =
        has_alert && sim->npc_alert_kind[i] <= max_kind ? sim->npc_alert_kind[i] : 0u;
    const int is_rerouted = kind >= (uint8_t)(3u + SWAT3_SA_MAX_CELLS);
    const int rrc_ok = ai_snapshot_reroute_cell_valid(sim, sim->npc_reroute_cell[i]);
    if (sim->npcs[i].active && has_alert && rrc_ok &&
        (sim->npc_reroute_mask[i] != 0u || is_rerouted))
      out->npcs[i].report.devices = sim->npc_reroute_cell[i];
  }
  out->ndrops = (uint32_t)sim->ndrops;
  memcpy(out->drops, sim->drops, sizeof out->drops);
  out->nthrown = (uint32_t)sim->nthrown;
  out->ngas_clouds = (uint32_t)sim->ngas_clouds;
  out->nchemlites = (uint32_t)sim->nchemlites;
  out->squad_id = sim->squad_id;
  memcpy(out->squad_slots, sim->squad_slots, sizeof out->squad_slots);
  out->active_camo = sim->active_camo;
  out->selected_entry = sim->selected_entry;
  out->spawn_seed = sim->spawn_seed;
  out->mission_signature = sim->roster.mission_signature;
  out->mission_armor_signature = sim->ballistics.overlay_signature;
  snprintf(out->scenario_path, sizeof out->scenario_path, "%s", sim->scenario_path);
  if (sim->roster.officers) {
    for (int oid = 1; oid < SWAT3_ROSTER_COUNT; oid++) {
      const struct swat3_officer_def *o = &sim->roster.officers[oid];
      snprintf(out->officer_profiles[oid].first, sizeof out->officer_profiles[oid].first, "%s", o->first);
      snprintf(out->officer_profiles[oid].last, sizeof out->officer_profiles[oid].last, "%s", o->last);
      snprintf(out->officer_profiles[oid].nick, sizeof out->officer_profiles[oid].nick, "%s", o->nick);
      snprintf(out->officer_profiles[oid].race, sizeof out->officer_profiles[oid].race, "%s", o->race);
      out->officer_profiles[oid].years = o->years;
    }
  }
  memcpy(out->thrown, sim->thrown, sizeof out->thrown);
  memcpy(out->gas_clouds, sim->gas_clouds, sizeof out->gas_clouds);
  memcpy(out->chemlites, sim->chemlites, sizeof out->chemlites);
  out->score = sim->score;
  out->swat4 = sim->swat4;
  const struct swat3_command_state *cs = &sim->cmd_state;
  out->cmd_snap.packed =
      ((uint32_t)(cs->elem_order & 31u)) |
      ((uint32_t)(cs->team_order[0] & 31u) << 5) |
      ((uint32_t)(cs->team_order[1] & 31u) << 10) |
      ((uint32_t)(cs->ai_lead_order & 31u) << 15) |
      ((uint32_t)(cs->player_subordinate & 1u) << 20) |
      ((uint32_t)(cs->sub_response & 7u) << 21) |
      ((uint32_t)(cs->team_flags[0] & 15u) << 24) |
      ((uint32_t)(cs->team_flags[1] & 15u) << 28);
  for (int t = 0; t < 2; t++) {
    out->cmd_snap.team_door_p1[t] = (cs->team_door_idx[t] >= 0 &&
        (size_t)cs->team_door_idx[t] < SWAT3_MAX_DOORS)
        ? (uint8_t)(cs->team_door_idx[t] + 1) : 0u;
  }
  out->cmd_snap.ai_lead_door_p1 = (cs->ai_lead_door_idx >= 0 &&
      (size_t)cs->ai_lead_door_idx < SWAT3_MAX_DOORS)
      ? (uint8_t)(cs->ai_lead_door_idx + 1) : 0u;
  out->cmd_snap.ai_lead_timer = (uint8_t)(cs->ai_lead_timer > 255u ? 255u : cs->ai_lead_timer);
  out->mp = sim->mp;
  export_ai_snapshot(sim, &out->ai_snap);
  swat3_world_entities_save_snap(sim->world_entities, &out->world_snap);
  swat3_tactical_graph_export_snap(sim->tac_graph, &out->tac_snap);
}

static void sanitize_kit(struct swat3_kit *kit, const struct swat3_weapon_catalog *catalog)
{
  if (!swat3_weapon_get(catalog, kit->primary_wpn))
    kit->primary_wpn = catalog->primary;
  if (!swat3_weapon_get(catalog, kit->active_wpn))
    kit->active_wpn = kit->primary_wpn;
  const struct swat3_weapon *sidearm = swat3_weapon_get(catalog, kit->sidearm);
  if (!sidearm || sidearm->gun_class != SWAT3_GUN_PISTOL)
    kit->sidearm = catalog->sidearm;
  const struct swat3_weapon *gun = &catalog->defs[kit->active_wpn];
  kit->ammo_slot = kit->ammo_slot == 1 && gun->ammo[1].capacity > 0;
  kit->zoomed = kit->zoomed && gun->zoom > 1.f;
  if (kit->flashbangs < 0 || kit->flashbangs > 16) kit->flashbangs = 0;
  if (kit->active_util >= SWAT3_EXT_UTIL_TOTAL) kit->active_util = SWAT3_UTIL_FLASHBANG;
  for (int u = 0; u < SWAT3_UTIL_COUNT; u++)
    if (kit->util_counts[u] > 16) kit->util_counts[u] = 16;
  kit->util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)kit->flashbangs;
  if (kit->channel_kind > SWAT3_CHAN_TOOLKIT_DEVICE) kit->channel_kind = SWAT3_CHAN_NONE;
  if (kit->channel_kind == SWAT3_CHAN_NONE) { kit->channel_ticks = 0; kit->channel_target = -1; }
  kit->optiwand_active = kit->optiwand_active ? 1 : 0;
  if (kit->stingers > 16u) kit->stingers = 16u;
  uint8_t w_cnt = (uint8_t)(kit->wedges & 0x7Fu);
  if (w_cnt > 16u) w_cnt = 16u;
  kit->wedges = (uint8_t)((kit->wedges & 0x80u) | w_cnt);
  if (kit->burst_left < 0 || kit->burst_left >= gun->burst) kit->burst_left = 0;
  if (kit->fire_cooldown < 0 || kit->fire_cooldown > 60 * SWAT3_TICK_RATE_HZ)
    kit->fire_cooldown = 0;
  if (kit->reload_ticks < 0 || kit->reload_ticks >= 28) kit->reload_ticks = 0;
  if (kit->muzzle_flash_ticks != 1) kit->muzzle_flash_ticks = 0;
  if (!isfinite(kit->recoil) || kit->recoil < 0.f ||
      kit->recoil > fmaxf(0.35f, gun->recoil_deg * 2.f))
    kit->recoil = 0.f;
  for (int a = 0; a < 2; a++) {
    for (size_t w = 0; w < SWAT3_MAX_WEAPONS; w++) {
      const struct swat3_gun_ammo *ammo = &catalog->defs[w].ammo[a];
      uint32_t max_r = (kit->wedges & 0x80u)
                       ? (((uint32_t)ammo->reserve * 3u + 1u) / 2u)
                       : (uint32_t)ammo->reserve;
      if (max_r > UINT16_MAX) max_r = UINT16_MAX;
      if (kit->mag_ammo[a][w] > ammo->capacity) kit->mag_ammo[a][w] = ammo->capacity;
      if (kit->reserve_ammo[a][w] > (uint16_t)max_r) kit->reserve_ammo[a][w] = (uint16_t)max_r;
    }
  }
}

static void sanitize_inj(struct swat3_injury_state *inj,
                         const struct swat3_ballistics_catalog *bcat,
                         int fallback_armor)
{
  if (inj->armor_id >= bcat->narmors)
    inj->armor_id = (uint8_t)(fallback_armor >= 0 ? fallback_armor : 0);
  if (inj->skill_loss > 200) inj->skill_loss = 200;
  if (inj->leg_injury > 100) inj->leg_injury = 100;
  if (inj->arm_injury > 100) inj->arm_injury = 100;
  if (inj->last_hit_zone >= SWAT3_BODY_ZONE_COUNT) inj->last_hit_zone = SWAT3_ZONE_CHEST;
  if (inj->incap_lethal > 2) inj->incap_lethal = 1;
}

static void sanitize_officer_report(struct swat3_officer_report *report)
{
  if (report->custody > SWAT3_MAX_NPCS) report->custody = SWAT3_MAX_NPCS;
  if (report->evidence > SWAT3_MAX_DROPS) report->evidence = SWAT3_MAX_DROPS;
  if (report->devices > 64) report->devices = 64;
}

int swat3_sim_import_snapshot(struct swat3_sim *sim,
                              const struct swat3_sim_snapshot *snap)
{
  if (!sim || !snap || snap->weapon_signature != sim_catalog_signature(sim) ||
      snap->ai_snap.version > SWAT3_AI_SNAP_VERSION)
    return -1;
  if (snap->ai_snap.version >= 1u) {
    if (snap->ai_snap.trail_count > SWAT3_PLAYER_TRAIL_MAX ||
        (snap->ai_snap.trail_count > 0u &&
         snap->ai_snap.trail_head >= SWAT3_PLAYER_TRAIL_MAX))
      return -1;
    for (size_t age = 0; age < snap->ai_snap.trail_count; age++) {
      const size_t ti = trail_index(snap->ai_snap.trail_head, age);
      if (!ai_pos_finite(snap->ai_snap.trail_pos[ti]))
        return -1;
    }
    for (size_t i = 0; i < SWAT3_MAX_NPCS; i++) {
      if (snap->ai_snap.version >= 2u &&
          snap->ai_snap.npc_has_alert[i] > (uint8_t)(3u + 2u * SWAT3_SA_MAX_CELLS))
        return -1;
      if (snap->ai_snap.npc_has_alert[i] != 0u &&
          !ai_pos_finite(snap->ai_snap.npc_alert_pos[i]))
        return -1;
    }
  }
  if (memchr(snap->map_name, 0, sizeof snap->map_name) == NULL ||
      memchr(snap->scenario_path, 0, sizeof snap->scenario_path) == NULL)
    return -1;
  uint64_t prev_disarmed = sim->disarmed_devices;
  if (!snap->map_name[0]) {
    if (snap->mission_signature != 0ULL || snap->mission_armor_signature != 0ULL ||
        snap->scenario_path[0] != '\0')
      return -1;
    swat3_roster_rewind_mission(&sim->roster);
    swat3_ballistics_rewind_mission(&sim->ballistics);
    clear_mission_skin_gsms(sim);
    clear_scene(sim);
    memset(&sim->scn, 0, sizeof sim->scn);
    swat3_sa_init(&sim->sa);
    memset(sim->decals, 0, sizeof sim->decals);
    sim->ndecals = 0;
    sim->decal_cursor = 0;
    memset(sim->vfx, 0, sizeof sim->vfx);
    sim->nvfx = 0;
    sim->vfx_cursor = 0;
    sim->loaded = 0;
    sim->loaded_map[0] = '\0';
    sim->scenario_path[0] = '\0';
    memset(&sim->mp, 0, sizeof sim->mp);
    sim->mp.winner_slot = 0xffu;
    sim->mp.obj.winner_team = 0xffu;
    sim->mp.obj.vip_slot = 0xffu;
    sim->mp.obj.case_carrier = 0xffu;
    sim->selected_entry = 0;
    sim->spawn_seed = 0;
    sim->nterr_starts = 0;
    memset(sim->terr_starts, 0, sizeof sim->terr_starts);
    sim->current_mission = 0;
    sim->required_devices = 0;
    sim->device_objective_mask = 0;
    sim->device_objective_required = 0;
    sim->narrest_objectives = 0;
    sim->nrescue_objectives = 0;
    sim->nneutralize_objectives = 0;
    sim->shot_device_mask = 0;
    sim->prevent_event_mask = 0;
    sim->require_event_mask = 0;
    sim->valor_event_mask = 0;
    memset(sim->valor_event_req, 0, sizeof sim->valor_event_req);
    memset(sim->scene_event_counts, 0, sizeof sim->scene_event_counts);
    memset(sim->custom_scene_events, 0, sizeof sim->custom_scene_events);
    memset(&sim->objective_strings, 0, sizeof sim->objective_strings);
    sim->has_arrest_selectors = 0;
    sim->mission_exit_cell = 0;
    sim->officer_injured_mask = 0;
    sim->officer_down_mask = 0;
    sim->officer_evac_mask = 0;
    sim->officer_ff_mask = 0;
    memset(sim->trig_sched, 0, sizeof sim->trig_sched);
    memset(sim->trig_state, 0, sizeof sim->trig_state);
    sim->tutorial_key[0] = '\0';
    sim->tutorial_text[0] = '\0';
    sim->exit_triggered = 0u;
    sim->targets_hit = 0u;
    sim->noshoots_hit = 0u;
    sim->mission_aborted = 0u;
    sim->scene_event_mask = 0u;
    sim->valor_earned = 0u;
    reset_ai_runtime_state(sim);
    prev_disarmed = 0ULL;
  } else if (sm_ieq(snap->map_name, "synthetic")) {
    if (snap->mission_signature != 0ULL || snap->mission_armor_signature != 0ULL ||
        snap->scenario_path[0] != '\0')
      return -1;
    if (sim->loaded != 2 || sim->scenario_path[0] != '\0') {
      if (load_mission_internal(sim, "synthetic", NULL, 0, 0, 0u, 1, 0ULL, 0ULL, NULL) != 0)
        return -1;
      prev_disarmed = 0ULL;
    }
  } else {
    if (!sim->vfs && !sim->swat4_cat)
      return -1;
    if (snap->scenario_path[0]) {
      char canon_sse[96];
      if (!resolve_scenario_vpath(sim, snap->scenario_path,
                                  canon_sse, sizeof canon_sse))
        return -1;
      if (sim->loaded == 1 && sim->scenario_path[0] &&
          sm_ieq(sim->scenario_path, canon_sse) &&
          sim->selected_entry == snap->selected_entry &&
          (!sim->has_arrest_selectors || sim->spawn_seed == snap->spawn_seed)) {
        if (!sm_ieq(sim->loaded_map, snap->map_name) ||
            sim->roster.mission_signature != snap->mission_signature ||
            sim->ballistics.overlay_signature != snap->mission_armor_signature)
          return -1;
      } else {
        if (load_mission_internal(sim, NULL, canon_sse,
                                  (int)snap->selected_entry, 1,
                                  snap->spawn_seed, 1,
                                  snap->mission_signature,
                                  snap->mission_armor_signature,
                                  snap->map_name) != 0)
          return -1;
        prev_disarmed = 0ULL;
      }
    } else if (sim->nmissions > 0 || sim->swat4_cat) {
      size_t midx = sim->nmissions;
      const struct swat4_mission_info *mp_map = NULL;
      if (!find_mission_by_name(sim, snap->map_name, &midx) &&
          !(mp_map = swat4_catalog_find_mp_mission(sim->swat4_cat, snap->map_name)))
        return -1;
      const char *map = mp_map ? mp_map->map_name : sim->missions[midx].map_name;
      if (sim->loaded == 1 && !sim->scenario_path[0] &&
          sim->current_mission == midx &&
          sm_ieq(sim->loaded_map, map) &&
          sim->selected_entry == snap->selected_entry &&
          (!sim->has_arrest_selectors || sim->spawn_seed == snap->spawn_seed)) {
        if (sim->roster.mission_signature != snap->mission_signature ||
            sim->ballistics.overlay_signature != snap->mission_armor_signature)
          return -1;
      } else {
        if (load_mission_internal(sim, map, NULL,
                                  (int)snap->selected_entry, 1,
                                  snap->spawn_seed, 1,
                                  snap->mission_signature,
                                  snap->mission_armor_signature, NULL) != 0)
          return -1;
        prev_disarmed = 0ULL;
      }
    } else {
      char want_scn[64];
      if (format_scn_filename(snap->map_name, want_scn, sizeof want_scn) != 0)
        return -1;
      if (sim->loaded == 1 && !sim->scenario_path[0] &&
          sim->loaded_map[0] && sm_ieq(sim->loaded_map, want_scn) &&
          sim->selected_entry == snap->selected_entry &&
          (!sim->has_arrest_selectors || sim->spawn_seed == snap->spawn_seed)) {
        if (sim->roster.mission_signature != snap->mission_signature ||
            sim->ballistics.overlay_signature != snap->mission_armor_signature)
          return -1;
      } else {
        if (load_mission_internal(sim, want_scn, NULL,
                                  (int)snap->selected_entry, 1,
                                  snap->spawn_seed, 1,
                                  snap->mission_signature,
                                  snap->mission_armor_signature, NULL) != 0)
          return -1;
        prev_disarmed = 0ULL;
      }
    }
  }
  if (swat3_world_entities_load_snap(sim->world_entities, &snap->world_snap) != 0)
    return -1;
  sim->selected_entry = snap->selected_entry;
  sim->spawn_seed = snap->spawn_seed;
  sim->tick = snap->tick;
  sim->disarmed_devices = snap->disarmed_devices;
  if (sim->loaded == 1) {
    uint32_t devices[64];
    const unsigned count = swat3_items_list_toolkit_devices(&sim->scn, devices, 64);
    const uint64_t valid_mask = (count == 64 ? UINT64_MAX : (UINT64_C(1) << count) - 1) |
                                sim->shot_device_mask;
    sim->disarmed_devices &= valid_mask;
    uint64_t newly_disarmed = sim->disarmed_devices & ~prev_disarmed;
    for (unsigned ord = 0; sim->scene_sink && ord < count; ord++) {
      if ((newly_disarmed & (UINT64_C(1) << ord)) == 0) continue;
      if (!sim->scene_ready || sim->scene_ready(sim->scene_ctx, devices[ord], 32u, sim->tick))
        sim->scene_sink(sim->scene_ctx, devices[ord], 32u);
    }
  } else {
    sim->disarmed_devices = 0ULL;
  }
  sim->sa.disarmed_devices = sim->disarmed_devices;
  sim->rng_state = snap->rng_state;
  sim->prev_actions = snap->prev_actions;
  memcpy(sim->slot_prev_actions, snap->slot_prev_actions, sizeof sim->slot_prev_actions);
  memcpy(sim->slot_melee_cooldown, snap->slot_melee_cooldown, sizeof sim->slot_melee_cooldown);
  for (size_t s = 0; s < 10; s++) {
    if (sim->slot_melee_cooldown[s] > SWAT3_MELEE_COOLDOWN_TICKS)
      sim->slot_melee_cooldown[s] = 0;
  }
  sim->officer_injured_mask = snap->officer_injured_mask & 0x03ffu;
  sim->officer_down_mask = snap->officer_down_mask & 0x03ffu;
  sim->officer_evac_mask = snap->officer_evac_mask & 0x03ffu;
  sim->officer_ff_mask = snap->officer_ff_mask & 0x03ffu;
  memcpy(sim->tutorial_key, snap->tutorial_key, sizeof sim->tutorial_key);
  sim->tutorial_key[sizeof sim->tutorial_key - 1u] = '\0';
  sim->exit_triggered = snap->exit_triggered ? 1u : 0u;
  sim->targets_hit = snap->targets_hit;
  sim->noshoots_hit = snap->noshoots_hit;
  sim->mission_aborted = snap->mission_aborted ? 1u : 0u;
  sim->scene_event_mask = snap->scene_event_mask & ((1u << SWAT3_MAX_SCENE_EVENTS) - 1u);
  sim->valor_earned = snap->valor_earned & sim->valor_event_mask;
  memset(sim->scene_event_counts, 0, sizeof sim->scene_event_counts);
  for (int b = 0; b < SWAT3_MAX_SCENE_EVENTS; b++) {
    if (sim->valor_earned & (1u << b))
      sim->scene_event_counts[b] = sim->valor_event_req[b] ? sim->valor_event_req[b] : 1u;
    else if (sim->scene_event_mask & (1u << b))
      sim->scene_event_counts[b] = 1u;
  }
  if ((sim->scene_event_mask & (1u << SWAT3_EVT_DEFUSED_BOMB)) && sim->shot_device_mask)
    sim->disarmed_devices |= sim->shot_device_mask;
  for (size_t i = 0; i < SWAT3_MAX_SIM_TRIGGERS; i++)
    sim->trig_state[i] = (i < sim->nsim_triggers) ? (snap->trig_state[i] & 0x0fu) : 0u;
  size_t sw = 0;
  memset(sim->trig_sched, 0, sizeof sim->trig_sched);
  for (size_t i = 0; i < SWAT3_MAX_TRIG_SCHED; i++) {
    struct swat3_trig_sched s = snap->trig_sched[i];
    uint32_t rem = sim_sched_rem_ticks(s);
    if (rem > 0u && s.trig_idx < sim->nsim_triggers &&
        s.trig_idx < SWAT3_MAX_SIM_TRIGGERS)
      sim->trig_sched[sw++] = sim_sched_make(s.trig_idx, sim_sched_next_state(s),
                                             rem, sim_sched_cause(s));
  }
  resolve_tutorial_text(sim);

  sim->player = snap->player;
  sanitize_officer_report(&sim->player.report);
  sanitize_kit(&sim->player.kit, &sim->weapons);
  sanitize_inj(&sim->player.inj, &sim->ballistics, sim->ballistics.armor_swt);
  if (sim->player.health < 0) sim->player.health = 0;
  else if (sim->player.health > 100) sim->player.health = 100;
  sim->player.crouched = sim->player.crouched ? 1 : 0;
  sim->player.flashlight_on = sim->player.flashlight_on ? 1 : 0;
  sim->squad_id = (snap->squad_id >= 1 && snap->squad_id <= 6) ? snap->squad_id : 1;
  memcpy(sim->squad_slots, snap->squad_slots, sizeof sim->squad_slots);
  {
    int valid_slots = 1;
    for (int s = 0; s < 5 && valid_slots; s++) {
      if (sim->squad_slots[s] < 1 || sim->squad_slots[s] >= SWAT3_ROSTER_COUNT)
        valid_slots = 0;
      for (int k = 0; k < s && valid_slots; k++) {
        if (sim->squad_slots[s] == sim->squad_slots[k])
          valid_slots = 0;
      }
    }
    if (!valid_slots)
      swat3_roster_select_squad(&sim->roster, sim->squad_id, sim->squad_slots);
    for (int oid = 1; oid < SWAT3_ROSTER_COUNT; oid++) {
      if (swat3_roster_restore_slot_profile(&sim->roster, oid,
                                            &snap->officer_profiles[oid]) != 0)
        (void)swat3_roster_edit_reset(&sim->roster, oid);
    }
  }
  sim->active_camo = sanitize_swat_camo(&sim->roster, snap->active_camo);
  sim->roster_pad = 0;
  sim->player.officer_id = sim->squad_slots[0];
  if (sim->player.melee_cooldown > SWAT3_MELEE_COOLDOWN_TICKS)
    sim->player.melee_cooldown = 0;
  if (sim->player.skin_idx < -1 || (int32_t)sim->player.skin_idx >= (int32_t)sim->roster.nskins)
    sim->player.skin_idx = -1;
  cache_skin_for_idx(sim, (int)sim->player.skin_idx);

  sim->roe_mode = (snap->roe_mode == SWAT3_ROE_DYNAMIC)
                  ? SWAT3_ROE_DYNAMIC : SWAT3_ROE_STEALTH;
  sim->active_cmd = (snap->active_cmd >= 0 && snap->active_cmd < SWAT3_CMD_COUNT)
                    ? (enum swat3_elem_cmd)snap->active_cmd : SWAT3_CMD_FALL_IN;
  sim->cmd_target = snap->cmd_target;

  sim->ndoors = snap->ndoors <= SWAT3_MAX_DOORS ? snap->ndoors : SWAT3_MAX_DOORS;
  memset(sim->doors, 0, sizeof sim->doors);
  memcpy(sim->doors, snap->doors, sim->ndoors * sizeof(sim->doors[0]));
  if (sim->sub_xfms) {
    memset(sim->sub_xfms, 0, (size_t)sim->scn.nsubmodels * sizeof *sim->sub_xfms);
    if (sim->loaded == 1) {
      for (uint32_t m = 0; m < sim->scn.nsubmodels && m < 256u; m++) {
        if ((snap->sub_hidden_bits[m >> 3] & (1u << (m & 7u))) != 0u)
          sim->sub_xfms[m].hidden = 1u;
      }
    }
  }
  for (size_t i = 0; i < sim->ndoors; i++) {
    struct swat3_door *d = &sim->doors[i];
    d->locked = d->locked ? 1 : 0;
    d->c2_planted = d->c2_planted ? 1 : 0;
    d->bang_pending = d->bang_pending ? 1 : 0;
    if (d->material >= SWAT3_MAT_COUNT) d->material = SWAT3_MAT_WOOD;
    if (!isfinite(d->thickness_in) || d->thickness_in <= 0.f)
      d->thickness_in = 2.0f;
    else if (d->thickness_in > 64.f)
      d->thickness_in = 64.0f;
    d->door_flags &= 63u;
    if (sim->loaded != 1 || !sim->sub_xfms || d->submodel_idx < 0 ||
        (uint32_t)d->submodel_idx >= sim->scn.nsubmodels) {
      d->submodel_idx = -1;
    }
    sync_door_visual_and_sa(sim, i);
  }

  sim->nnpcs = snap->nnpcs <= SWAT3_MAX_NPCS ? snap->nnpcs : SWAT3_MAX_NPCS;
  memset(sim->npcs, 0, sizeof sim->npcs);
  memcpy(sim->npcs, snap->npcs, sim->nnpcs * sizeof(sim->npcs[0]));
  /* Reserve unique squad_slots[1..4] IDs for active officers before inactive ones. */
  uint8_t slot_used[5] = { 1, 0, 0, 0, 0 };
  for (int pass = 0; pass < 2; pass++) {
    int want_active = (pass == 0);
    for (size_t i = 0; i < sim->nnpcs; i++) {
      struct swat3_npc *n = &sim->npcs[i];
      if (pass == 0) {
        n->active = n->active ? 1 : 0;
        if ((unsigned)n->role > SWAT3_ROLE_CIVILIAN)
          n->role = SWAT3_ROLE_SUSPECT;
      }
      if (n->role != SWAT3_ROLE_OFFICER) {
        n->officer_id = 0;
        continue;
      }
      if (n->active != want_active)
        continue;
      int matched = 0;
      for (int s = 1; s < 5; s++) {
        if (!slot_used[s] && n->officer_id == sim->squad_slots[s]) {
          slot_used[s] = 1;
          matched = 1;
          break;
        }
      }
      if (!matched)
        n->officer_id = 0;
    }
  }
  uint8_t snap_reroute_cell[SWAT3_MAX_NPCS] = {0};
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (n->role != SWAT3_ROLE_OFFICER) {
      snap_reroute_cell[i] = n->report.devices;
      n->report = (struct swat3_officer_report){0};
    }
    n->name[sizeof(n->name) - 1] = 0;
    n->char_id[sizeof(n->char_id) - 1] = 0;
    n->armed = n->armed ? 1 : 0;
    n->reported_toc = n->reported_toc ? 1 : 0;
    n->human_controlled = n->human_controlled ? 1 : 0;
    const int player_officer = n->active && n->role == SWAT3_ROLE_OFFICER && n->human_controlled;
    n->flashlight_on = player_officer && n->flashlight_on;
    n->crouched = ((n->active && n->role == SWAT3_ROLE_OFFICER) ||
                   (n->role != SWAT3_ROLE_OFFICER &&
                    (n->ai_mode == SWAT3_AI_MODE_HIDING ||
                     n->ai_mode == SWAT3_AI_MODE_BARRICADED))) && n->crouched;
    n->lean = player_officer && isfinite(n->lean)
              ? fmaxf(-1.f, fminf(1.f, n->lean)) : 0.f;
    n->friendly = n->friendly ? 1u : 0u;
    n->gas_immune = n->gas_immune ? 1u : 0u;
    if (n->starting_mode > 6u) n->starting_mode = 0u;
    if (n->role == SWAT3_ROLE_OFFICER || n->ai_mode >= SWAT3_AI_MODE_COUNT) {
      n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
      n->ai_target_p1 = 0u;
      n->ai_timer = 0u;
    } else if (n->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER &&
               (n->ai_target_p1 == 0u || (size_t)(n->ai_target_p1 - 1u) >= sim->nnpcs)) {
      n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
      n->ai_target_p1 = 0u;
    } else if (n->ai_mode == SWAT3_AI_MODE_REARMING &&
               (n->ai_target_p1 == 0u || n->ai_target_p1 > SWAT3_MAX_DROPS)) {
      n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
      n->ai_target_p1 = 0u;
    }
    if ((unsigned)n->state > SWAT3_NPC_INCAPACITATED)
      n->state = SWAT3_NPC_IDLE;
    if (n->health < 0) n->health = 0;
    else if (n->health > 2000) n->health = 2000;
    if (!isfinite(n->stun_sec) || n->stun_sec < 0.f) n->stun_sec = 0.f;
    else if (n->stun_sec > 30.f) n->stun_sec = 30.f;
    if (n->fire_cooldown < 0) n->fire_cooldown = 0;
    if (n->skin_idx < -1 || (int32_t)n->skin_idx >= (int32_t)sim->roster.nskins)
      n->skin_idx = -1;
    if (n->role == SWAT3_ROLE_OFFICER) {
      sanitize_officer_report(&n->report);
      n->armed = 0;
      n->friendly = 1u;
      n->primary_wpn = SWAT3_NO_WEAPON;
      n->secondary_wpn = SWAT3_NO_WEAPON;
      n->primary_ammo = 0;
      n->secondary_ammo = 0;
      sanitize_kit(&n->kit, &sim->weapons);
      sanitize_inj(&n->inj, &sim->ballistics, sim->ballistics.armor_swt);
    } else if (swat3_role_is_noncombatant(n->role)) {
      n->officer_id = 0;
      n->friendly = 1u;
      n->armed = 0;
      n->primary_wpn = SWAT3_NO_WEAPON;
      n->secondary_wpn = SWAT3_NO_WEAPON;
      n->primary_ammo = 0;
      n->secondary_ammo = 0;
      sanitize_inj(&n->inj, &sim->ballistics, sim->ballistics.armor_default);
    } else {
      n->officer_id = 0;
      if (n->primary_wpn != SWAT3_NO_WEAPON &&
          !swat3_weapon_get(&sim->weapons, n->primary_wpn))
        n->primary_wpn = sim->weapons.suspect;
      if (n->secondary_wpn != SWAT3_NO_WEAPON &&
          !swat3_weapon_get(&sim->weapons, n->secondary_wpn))
        n->secondary_wpn = SWAT3_NO_WEAPON;
      if (n->primary_wpn == SWAT3_NO_WEAPON) n->primary_ammo = 0;
      if (n->secondary_wpn == SWAT3_NO_WEAPON) n->secondary_ammo = 0;
      if (n->armed) {
        if (n->primary_wpn == SWAT3_NO_WEAPON && n->secondary_wpn == SWAT3_NO_WEAPON) {
          n->primary_wpn = sim->weapons.suspect;
          n->primary_ammo = calc_npc_ammo_count(&sim->weapons, n->primary_wpn, 100);
        }
        if (n->primary_ammo == 0u && n->secondary_ammo == 0u)
          n->armed = 0;
      }
      sanitize_inj(&n->inj, &sim->ballistics, sim->ballistics.armor_default);
    }
    if (n->active)
      cache_skin_for_idx(sim, (int)n->skin_idx);
  }

  sim->ndrops = snap->ndrops <= SWAT3_MAX_DROPS ? snap->ndrops : SWAT3_MAX_DROPS;
  memset(sim->drops, 0, sizeof sim->drops);
  memcpy(sim->drops, snap->drops, sim->ndrops * sizeof(sim->drops[0]));
  for (size_t i = 0; i < sim->ndrops; i++) {
    sim->drops[i].active = sim->drops[i].active ? 1u : 0u;
    sim->drops[i].secured = sim->drops[i].secured ? 1u : 0u;
    if (!isfinite(sim->drops[i].pos.x) || !isfinite(sim->drops[i].pos.y) ||
        !isfinite(sim->drops[i].pos.z)) {
      memset(&sim->drops[i], 0, sizeof sim->drops[i]);
      sim->drops[i].wpn = SWAT3_NO_WEAPON;
    } else if (!swat3_weapon_get(&sim->weapons, (swat3_weapon_id)sim->drops[i].wpn)) {
      sim->drops[i].wpn = (int16_t)sim->weapons.suspect;
    }
  }

  sim->nthrown = snap->nthrown <= SWAT3_MAX_THROWN ? snap->nthrown : SWAT3_MAX_THROWN;
  memcpy(sim->thrown, snap->thrown, sizeof sim->thrown);
  for (size_t i = 0; i < SWAT3_MAX_THROWN; i++) {
    struct swat3_thrown_item *ti = &sim->thrown[i];
    ti->active = ti->active ? 1 : 0;
    if (ti->kind >= SWAT3_EXT_UTIL_TOTAL) ti->kind = SWAT3_UTIL_FLASHBANG;
    if (!isfinite(ti->pos.x) || !isfinite(ti->pos.y) || !isfinite(ti->pos.z) ||
        !isfinite(ti->vel.x) || !isfinite(ti->vel.y) || !isfinite(ti->vel.z)) {
      memset(ti, 0, sizeof *ti);
    } else {
      if (ti->fuse_ticks > 1800) ti->fuse_ticks = 1800;
      if (ti->active && ti->fuse_ticks == 0) ti->fuse_ticks = 1;
    }
    ti->pad0 = 0;
    ti->pad1 = 0;
    sim->thrown_render[i].prev_pos = ti->pos;
    sim->thrown_render[i].spawned = 0;
  }
  sim->ngas_clouds = snap->ngas_clouds <= SWAT3_MAX_GAS_CLOUDS ? snap->ngas_clouds : SWAT3_MAX_GAS_CLOUDS;
  memcpy(sim->gas_clouds, snap->gas_clouds, sizeof sim->gas_clouds);
  for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; i++) {
    struct swat3_gas_cloud *gc = &sim->gas_clouds[i];
    gc->active = gc->active ? 1 : 0;
    if (!isfinite(gc->pos.x) || !isfinite(gc->pos.y) || !isfinite(gc->pos.z) ||
        !isfinite(gc->radius) || gc->radius <= 0.f || gc->radius > 4096.f) {
      memset(gc, 0, sizeof *gc);
    } else {
      if (gc->ticks_left > 1800) gc->ticks_left = 1800;
      if (gc->active && gc->ticks_left == 0) gc->ticks_left = 1;
    }
    gc->pad0[0] = (gc->pad0[0] == 1u) ? 1u : 0u;
    gc->pad0[1] = 0;
    gc->pad0[2] = 0;
    gc->pad1 = 0;
  }
  sim->nchemlites = snap->nchemlites <= SWAT3_MAX_CHEMLITES ? snap->nchemlites : SWAT3_MAX_CHEMLITES;
  memcpy(sim->chemlites, snap->chemlites, sizeof sim->chemlites);
  for (size_t i = 0; i < SWAT3_MAX_CHEMLITES; i++) {
    struct swat3_chemlite *cl = &sim->chemlites[i];
    cl->active = cl->active ? 1 : 0;
    if (!isfinite(cl->pos.x) || !isfinite(cl->pos.y) || !isfinite(cl->pos.z))
      memset(cl, 0, sizeof *cl);
    memset(cl->pad0, 0, sizeof cl->pad0);
  }

  sim->score = snap->score;
  sim->score.suspects_total = clamp_score_cnt(sim->score.suspects_total, 1024);
  sim->score.suspects_arrested = clamp_score_cnt(sim->score.suspects_arrested, 1024);
  sim->score.suspects_neutralized = clamp_score_cnt(sim->score.suspects_neutralized, 1024);
  sim->score.suspects_killed = clamp_score_cnt(sim->score.suspects_killed, 1024);
  sim->score.hostages_total = clamp_score_cnt(sim->score.hostages_total, 1024);
  sim->score.hostages_rescued = clamp_score_cnt(sim->score.hostages_rescued, 1024);
  sim->score.hostages_injured = clamp_score_cnt(sim->score.hostages_injured, 1024);
  sim->score.hostages_killed = clamp_score_cnt(sim->score.hostages_killed, 1024);
  sim->score.civilians_total = clamp_score_cnt(sim->score.civilians_total, 1024);
  sim->score.civilians_rescued = clamp_score_cnt(sim->score.civilians_rescued, 1024);
  sim->score.officers_down = clamp_score_cnt(sim->score.officers_down, 1024);
  sim->score.officers_injured = clamp_score_cnt(sim->score.officers_injured, 1024);
  sim->score.evidence_total = clamp_score_cnt(sim->score.evidence_total, 1024);
  sim->score.evidence_secured = clamp_score_cnt(sim->score.evidence_secured, 1024);
  sim->score.toc_reports = clamp_score_cnt(sim->score.toc_reports, 1024);
  sim->score.roe_penalties = clamp_score_cnt(sim->score.roe_penalties, 10000);
  sim->score.total_score = clamp_score_cnt(sim->score.total_score, 100);
  sim->score.mission_complete = sim->score.mission_complete ? 1 : 0;
  sim->score.mission_failed = sim->score.mission_failed ? 1 : 0;
  sim->swat4 = snap->swat4;
  sim->swat4.flags &= 0x0Fu;
  if (sim->swat4.team_cmd[0] > SWAT3_CMD_COUNT) sim->swat4.team_cmd[0] = 0u;
  if (sim->swat4.team_cmd[1] > SWAT3_CMD_COUNT) sim->swat4.team_cmd[1] = 0u;
  for (int c = 0; c < 3; c++) {
    if (sim->swat4.hold_cmd[c] > SWAT3_CMD_COUNT)
      sim->swat4.hold_cmd[c] = 0u;
  }
  memset(&sim->cmd_state, 0, sizeof sim->cmd_state);
  const uint32_t cp = snap->cmd_snap.packed;
  sim->cmd_state.elem_order = (uint8_t)(cp & 31u);
  if (sim->cmd_state.elem_order >= SWAT3_ORDER_COUNT)
    sim->cmd_state.elem_order = 0u;
  sim->cmd_state.team_order[0] = (uint8_t)((cp >> 5) & 31u);
  sim->cmd_state.team_order[1] = (uint8_t)((cp >> 10) & 31u);
  sim->cmd_state.ai_lead_order = (uint8_t)((cp >> 15) & 31u);
  if (sim->cmd_state.ai_lead_order >= SWAT3_ORDER_COUNT)
    sim->cmd_state.ai_lead_order = 0u;
  sim->cmd_state.player_subordinate = (uint8_t)((cp >> 20) & 1u);
  sim->cmd_state.sub_response = (uint8_t)((cp >> 21) & 7u);
  if (sim->cmd_state.sub_response >= SWAT3_SUB_RESP_COUNT)
    sim->cmd_state.sub_response = 0u;
  sim->cmd_state.team_flags[0] = (uint8_t)((cp >> 24) & 15u);
  sim->cmd_state.team_flags[1] = (uint8_t)((cp >> 28) & 15u);
  for (int t = 0; t < 2; t++) {
    if (sim->cmd_state.team_order[t] >= SWAT3_ORDER_COUNT)
      sim->cmd_state.team_order[t] = 0u;
    sim->cmd_state.team_target_xz[t][0] = snap->swat4.team_target_xz[t][0];
    sim->cmd_state.team_target_xz[t][1] = snap->swat4.team_target_xz[t][1];
    uint8_t dp1 = snap->cmd_snap.team_door_p1[t];
    sim->cmd_state.team_door_idx[t] = (dp1 > 0u && (size_t)(dp1 - 1u) < sim->ndoors)
                                    ? (int16_t)(dp1 - 1u) : -1;
  }
  {
    uint8_t ldp1 = snap->cmd_snap.ai_lead_door_p1;
    sim->cmd_state.ai_lead_door_idx = (ldp1 > 0u && (size_t)(ldp1 - 1u) < sim->ndoors)
                                    ? (int16_t)(ldp1 - 1u) : -1;
  }
  sim->cmd_state.ai_lead_timer = snap->cmd_snap.ai_lead_timer;
  sim->mp = snap->mp;
  swat3_mp_sanitize(&sim->mp);
  if (sim->mp.active_slots > 0u) {
    for (size_t i = 0; i < sim->nnpcs; i++) {
      if (sim->npcs[i].role == SWAT3_ROLE_OFFICER && sim->npcs[i].active) {
        int slot = swat3_mp_npc_slot(sim, (int)i);
        if (slot >= 0 && slot < (int)sim->mp.active_slots) {
          if (swat3_mp_is_team_mode(sim->mp.gamemode))
            sim->npcs[i].friendly = (sim->mp.slots[slot].team == 0u) ? 1u : 0u;
          const struct swat3_mp_model_def *md =
              swat3_mp_model_get(sim->mp_cat, sim->mp.slots[slot].model_idx);
          if (md) {
            int aid = swat3_ballistics_find_armor(&sim->ballistics, md->armor_class);
            if (aid >= 0) sim->npcs[i].inj.armor_id = (uint8_t)aid;
          }
        }
      }
    }
    if (sim->mp_cat) {
      const struct swat3_mp_model_def *pm =
          swat3_mp_model_get(sim->mp_cat, sim->mp.slots[0].model_idx);
      if (pm) {
        int aid = swat3_ballistics_find_armor(&sim->ballistics, pm->armor_class);
        if (aid >= 0) sim->player.inj.armor_id = (uint8_t)aid;
      }
    }
  }
  /* Wire handshake enforces SWAT3_NET_PROTO v12; ai->version validates local callers. */
  import_ai_snapshot(sim, &snap->ai_snap, snap_reroute_cell);
  swat3_world_entities_fill_submodel_xfms(sim->world_entities, sim->sub_xfms,
                                         sim->scn.nsubmodels, 1.0f);
  if (sim->tac_graph)
    swat3_tactical_graph_import_snap(sim->tac_graph, sim, &snap->tac_snap);
  swat3_sim_compute_score(sim);
  return 0;
}

static const struct swat3_gsm *find_skin_gsm(const struct swat3_sim *sim,
                                             const char *name)
{
  if (!sim || !name || !*name)
    return NULL;
  for (uint32_t i = 0; i < sim->nskin_gsms; i++) {
    if (sm_ieq(sim->skin_gsms[i].name, name))
      return &sim->skin_gsms[i].gsm;
  }
  return NULL;
}

const struct swat3_gsm *swat3_sim_player_mesh(const struct swat3_sim *sim)
{
  if (!sim)
    return NULL;
  char gsm_name[64];
  format_skin_lod0_gsm(gsm_name, sizeof gsm_name, &sim->roster,
                       (int)sim->player.skin_idx);
  const struct swat3_gsm *m = sim->has_shared_characters ? NULL : find_skin_gsm(sim, gsm_name);
  if (m)
    return m;
  return sim->has_gsm_officer ? &sim->gsm_officer : NULL;
}

const struct swat3_gsm *swat3_sim_npc_mesh(const struct swat3_sim *sim,
                                           const struct swat3_npc *n)
{
  if (!sim || !n)
    return NULL;
  char gsm_name[64];
  format_skin_lod0_gsm(gsm_name, sizeof gsm_name, &sim->roster,
                       (int)n->skin_idx);
  const struct swat3_gsm *m = sim->has_shared_characters ? NULL : find_skin_gsm(sim, gsm_name);
  if (m)
    return m;
  if (n->role == SWAT3_ROLE_OFFICER && sim->has_gsm_officer)
    return &sim->gsm_officer;
  if (swat3_role_is_noncombatant(n->role) && sim->has_gsm_hostage)
    return &sim->gsm_hostage;
  if (sim->has_gsm_suspect)
    return &sim->gsm_suspect;
  return NULL;
}
