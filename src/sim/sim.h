/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sim: deterministic 30 Hz mission simulation, mission catalog, physics,
 * doors, weapons/ballistics (pure pose, never reading aim assist), and RoE. */
#ifndef SWAT3_SIM_H
#define SWAT3_SIM_H

#include <stddef.h>
#include <stdint.h>

#include "core/replay.h"
#include "fmt/fmt.h"
#include "input/input.h"
#include "sa/sa.h"
#include "sim/ballistics.h"
#include "sim/items.h"
#include "sim/roster.h"
#include "sim/weapons.h"
#include "vfs/vfs.h"

const char *swat3_sim_component(void);

#define SWAT3_MAX_DOORS    64
#define SWAT3_MAX_NPCS     24
#define SWAT3_MAX_DROPS    24

/* Extended deterministic lockstep action bits (bits 16..31 of in->actions) */
#define SWAT3_ACT_EXT_CMD_BASE   16
#define SWAT3_ACT_EXT_CMD_BIT(c) (1u << (SWAT3_ACT_EXT_CMD_BASE + (c))) /* 16..21 */
#define SWAT3_ACT_EXT_ROE        (1u << 22)
#define SWAT3_ACT_EXT_FLASHLIGHT (1u << 23)
#define SWAT3_ACT_EXT_CROUCH     (1u << 24)
#define SWAT3_ACT_EXT_FLASHBANG  (1u << 25)
#define SWAT3_ACT_EXT_SHOUT      (1u << 26)
#define SWAT3_ACT_EXT_UTIL_NEXT  (1u << 27)
#define SWAT3_ACT_EXT_UTIL_USE   (1u << 28)
#define SWAT3_ACT_EXT_UTIL_SEL_SHIFT 29
#define SWAT3_ACT_EXT_UTIL_SELECT(u) ((((uint32_t)(u) + 1u) & 7u) << SWAT3_ACT_EXT_UTIL_SEL_SHIFT)
#define SWAT3_ACT_EXT_UTIL_DECODE(a) ((int)(((a) >> SWAT3_ACT_EXT_UTIL_SEL_SHIFT) & 7u) - 1)

struct swat3_kit {
  swat3_weapon_id active_wpn, primary_wpn, sidearm;
  uint16_t mag_ammo[2][SWAT3_MAX_WEAPONS];
  uint16_t reserve_ammo[2][SWAT3_MAX_WEAPONS];
  int ammo_slot, flashbangs, zoomed;
  int fire_cooldown, reload_ticks, burst_left, muzzle_flash_ticks;
  float recoil;
  uint8_t active_util;
  uint8_t util_counts[SWAT3_UTIL_COUNT];
  uint8_t channel_kind;
  uint8_t optiwand_active;
  uint8_t util_pad[2];
  int16_t channel_target;
  uint16_t channel_ticks;
};

enum swat3_npc_role {
  SWAT3_ROLE_OFFICER = 0,
  SWAT3_ROLE_SUSPECT,
  SWAT3_ROLE_HOSTAGE
};

enum swat3_npc_state {
  SWAT3_NPC_IDLE = 0,
  SWAT3_NPC_PATROL,
  SWAT3_NPC_ALERTED,
  SWAT3_NPC_ENGAGING,
  SWAT3_NPC_SURRENDERING,
  SWAT3_NPC_CUFFED,
  SWAT3_NPC_INCAPACITATED
};

enum swat3_character_anim {
  SWAT3_CHAR_IDLE, SWAT3_CHAR_WALK, SWAT3_CHAR_AIM_HIGH, SWAT3_CHAR_AIM_LOW,
  SWAT3_CHAR_CUFF, SWAT3_CHAR_COMPLY, SWAT3_CHAR_SECURED, SWAT3_CHAR_DIE,
  SWAT3_CHAR_ANIM_COUNT
};

enum swat3_elem_cmd {
  SWAT3_CMD_FALL_IN = 0,
  SWAT3_CMD_MOVE_CLEAR,
  SWAT3_CMD_OPEN_CLEAR,
  SWAT3_CMD_BANG_CLEAR,
  SWAT3_CMD_COVER_HOLD,
  SWAT3_CMD_RESTRAIN_SECURE,
  SWAT3_CMD_COUNT
};

enum swat3_roe_mode {
  SWAT3_ROE_STEALTH = 0,
  SWAT3_ROE_DYNAMIC = 1
};

struct swat3_mission_entry {
  char map_name[32];
  char scn_file[64];
  char slide_bmp[48];
  char estab_bmp[48];
  char title[96];
  char *briefing; /* owned by the catalog; NULL if no description is available */
  int training;
};

struct swat3_door {
  int submodel_idx;
  struct swat3_vec3 hinge;
  struct swat3_vec3 latch;
  float max_deg;
  float open_deg;
  float target_deg;
  int breached;
  float thickness_in;
  uint16_t spawnflags;
  uint8_t locked;
  uint8_t c2_planted;
  uint8_t material;
  uint8_t bang_pending;
  uint8_t door_pad[2];
};

struct swat3_npc {
  int active;
  enum swat3_npc_role role;
  enum swat3_npc_state state;
  char name[32];
  struct swat3_vec3 pos;
  float yaw_rad;
  float pitch_rad;
  int health;
  float morale;
  float stun_sec;
  int armed;
  int reported_toc;
  int fire_cooldown;
  int human_controlled;
  /* Each co-op officer owns its kit; lead inventory is never used for HUD. */
  struct swat3_kit kit;
  struct swat3_injury_state inj;
  uint8_t officer_id;
  uint8_t off_pad;
  int16_t skin_idx;
};

struct swat3_dropped_evidence {
  int active;
  int secured;
  struct swat3_vec3 pos;
  swat3_weapon_id wpn;
};

struct swat3_player {
  struct swat3_vec3 pos;
  float yaw_rad;
  float pitch_rad;
  float lean;
  int crouched;
  int flashlight_on;
  int health;
  struct swat3_kit kit;
  float walk_phase;
  struct swat3_injury_state inj;
  uint8_t officer_id;
  uint8_t off_pad;
  int16_t skin_idx;
};

struct swat3_score_report {
  int suspects_total, suspects_arrested, suspects_neutralized;
  int hostages_total, hostages_rescued, hostages_injured;
  int officers_down;
  int evidence_total, evidence_secured;
  int toc_reports;
  int roe_penalties;
  int total_score;
  int mission_complete;
  int officers_injured, suspects_killed, hostages_killed, mission_failed;
};

/* POD state snapshot for late-join lockstep synchronization */
struct swat3_sim_snapshot {
  char map_name[64];
  uint64_t tick;
  uint64_t weapon_signature;
  uint64_t disarmed_devices;
  uint32_t rng_state;
  uint32_t prev_actions;
  uint32_t slot_prev_actions[10];
  struct swat3_player player;
  int32_t roe_mode;
  int32_t active_cmd;
  struct swat3_vec3 cmd_target;
  uint32_t ndoors;
  struct swat3_door doors[SWAT3_MAX_DOORS];
  uint32_t nnpcs;
  struct swat3_npc npcs[SWAT3_MAX_NPCS];
  uint32_t ndrops;
  struct swat3_dropped_evidence drops[SWAT3_MAX_DROPS];
  uint32_t nthrown;
  uint32_t ngas_clouds;
  uint32_t nchemlites;
  uint8_t squad_id;
  uint8_t squad_slots[5];
  uint8_t active_camo;
  uint8_t roster_pad;
  uint64_t mission_signature;
  struct swat3_slot_profile officer_profiles[SWAT3_ROSTER_COUNT];
  struct swat3_thrown_item thrown[SWAT3_MAX_THROWN];
  struct swat3_gas_cloud gas_clouds[SWAT3_MAX_GAS_CLOUDS];
  struct swat3_chemlite chemlites[SWAT3_MAX_CHEMLITES];
  struct swat3_score_report score;
};

struct swat3_skin_gsm_entry {
  char name[64];
  struct swat3_gsm gsm;
};

struct swat3_sim {
  /* One-way presentation events: excluded from snapshots and replay hashes.
   * The sink must never modify simulation state. */
  void (*sound_sink)(void *ctx, enum swat3_sa_event_kind kind,
                     struct swat3_vec3 pos, int weapon, const char *radio);
  void *sound_ctx;
  /* One-way trigger observations (FGD shot/use/toolkit bits), presentation only. */
  void (*scene_sink)(void *ctx, uint32_t entity, unsigned cause);
  /* Optional read-only scheduler filter, excluded from canonical sim state. */
  int (*scene_ready)(void *ctx, uint32_t entity, unsigned cause, uint64_t tick);
  void *scene_ctx;
  /* Presentation order identity, excluded from snapshots and replay hashes. */
  uint64_t command_generation;
  struct swat3_vfs *vfs;
  struct swat3_weapon_catalog weapons;
  struct swat3_ballistics_catalog ballistics;
  struct swat3_item_catalog items;
  struct swat3_roster_catalog roster;
  size_t nmissions;
  struct swat3_mission_entry *missions;
  struct swat3_vfs_listing scenarios, campaigns, mods;
  size_t current_mission;
  char loaded_map[64];

  int loaded;
  struct swat3_scn scn;
  struct swat3_sa_world sa;

  size_t ndoors;
  struct swat3_door doors[SWAT3_MAX_DOORS];
  struct swat3_submodel_xfm_sim {
    struct swat3_vec3 hinge;
    float yaw_deg;
  } sub_xfms[256];

  struct swat3_player player;
  enum swat3_roe_mode roe_mode;
  enum swat3_elem_cmd active_cmd;
  struct swat3_vec3 cmd_target;
  uint8_t squad_id;
  uint8_t squad_slots[5];
  uint8_t active_camo;
  uint8_t roster_pad;

  size_t nnpcs;
  struct swat3_npc npcs[SWAT3_MAX_NPCS];
  size_t ndrops;
  struct swat3_dropped_evidence drops[SWAT3_MAX_DROPS];
  uint64_t disarmed_devices;
  size_t nthrown;
  struct swat3_thrown_item thrown[SWAT3_MAX_THROWN];
  size_t ngas_clouds;
  struct swat3_gas_cloud gas_clouds[SWAT3_MAX_GAS_CLOUDS];
  size_t nchemlites;
  struct swat3_chemlite chemlites[SWAT3_MAX_CHEMLITES];
  /* Presentation-only hit decals, excluded from snapshots and replay hashes. */
  size_t ndecals, decal_cursor;
  struct swat3_decal decals[SWAT3_MAX_DECALS];

  float flash_blind;
  uint64_t tick;
  uint32_t rng_state;
  uint32_t prev_actions;
  uint32_t slot_prev_actions[10];
  char radio_log[4][96];
  struct swat3_score_report score;

  struct swat3_gsm gsm_officer;
  struct swat3_gsm gsm_suspect;
  struct swat3_gsm gsm_hostage;
  struct swat3_gsm gsm_wpns[SWAT3_MAX_WEAPONS];
  struct swat3_skin_gsm_entry *skin_gsms;
  uint32_t nskin_gsms, cap_skin_gsms, skin_gsm_cursor;
  int has_gsm_officer, has_gsm_suspect, has_gsm_hostage;
  int has_gsm_wpn[SWAT3_MAX_WEAPONS];
  /* Read-only presentation assets, excluded from canonical replay state. */
  struct swat3_gsa character_anims[3][SWAT3_CHAR_ANIM_COUNT];
  float character_transitions[3][SWAT3_CHAR_ANIM_COUNT][SWAT3_CHAR_ANIM_COUNT];
};

void swat3_sim_emit_sound(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                           struct swat3_vec3 pos, int weapon, const char *radio);

int swat3_sim_init(struct swat3_sim *sim, struct swat3_vfs *vfs);
void swat3_sim_shutdown(struct swat3_sim *sim);

int swat3_sim_load_mission(struct swat3_sim *sim, const char *map_or_idx);
void swat3_sim_sync_roster_selection(struct swat3_sim *sim);
void swat3_sim_step(struct swat3_sim *sim, const struct swat3_input_state *in);
void swat3_sim_step_coop(struct swat3_sim *sim, uint32_t active_mask,
                         const struct swat3_input_state *slots, size_t nslots);

void swat3_sim_export_snapshot(const struct swat3_sim *sim,
                               struct swat3_sim_snapshot *out);
int swat3_sim_import_snapshot(struct swat3_sim *sim,
                              const struct swat3_sim_snapshot *snap);

int swat3_sim_raycast_pose(const struct swat3_sim *sim,
                           struct swat3_vec3 eye, float yaw_rad, float pitch_rad,
                           float max_dist, int *out_npc_idx, float *out_dist);

void swat3_sim_shout_compliance(struct swat3_sim *sim);
void swat3_sim_use_interact(struct swat3_sim *sim);
void swat3_sim_deploy_flashbang(struct swat3_sim *sim);
void swat3_sim_issue_command(struct swat3_sim *sim, enum swat3_elem_cmd cmd);
void swat3_sim_toggle_flashlight(struct swat3_sim *sim);
void swat3_sim_select_weapon(struct swat3_sim *sim, swat3_weapon_id wpn);
void swat3_sim_push_radio(struct swat3_sim *sim, const char *msg);
void swat3_sim_compute_score(struct swat3_sim *sim);
void swat3_sim_mix_replay(const struct swat3_sim *sim, struct swat3_replay *r);

const char *swat3_cmd_name(enum swat3_elem_cmd c);

const struct swat3_gsm *swat3_sim_player_mesh(const struct swat3_sim *sim);
const struct swat3_gsm *swat3_sim_npc_mesh(const struct swat3_sim *sim,
                                           const struct swat3_npc *n);

#endif
