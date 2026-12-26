/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sim: deterministic 30 Hz mission simulation, mission catalog, physics,
 * doors, weapons/ballistics (pure pose, never reading aim assist), and RoE. */
#ifndef SWAT3_SIM_H
#define SWAT3_SIM_H

#include <stddef.h>
#include <stdint.h>

#include "core/replay.h"
#include "fmt/fmt.h"
#include "fmt/shell.h"
#include "input/input.h"
#include "sa/sa.h"
#include "sim/ballistics.h"
#include "sim/items.h"
#include "sim/mp.h"
#include "sim/objectives.h"
#include "sim/roster.h"
#include "sim/weapons.h"
#include "ai/tactical_graph.h"
#include "sim/world_entities.h"
#include "vfs/vfs.h"

const char *swat3_sim_component(void);

struct swat3_tactical_hud_catalog;
struct swat3_hud_menu_row;
struct swat3_anim_catalog;

#define SWAT3_MAX_DOORS       SWAT3_SA_MAX_DOORS
#define SWAT3_MAX_NPCS        64
#define SWAT3_MAX_DROPS       80
#define SWAT3_MAX_ENTRYPOINTS 8
#define SWAT3_MAX_SKIN_GSMS   96u
#define SWAT3_PLAYER_TRAIL_MAX 24

/* Extended deterministic lockstep action bits (bits 16..31 of in->actions) */
#define SWAT3_ACT_EXT_CMD_BASE   SWAT3_DIRECT_ACTION_BITS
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
/* The otherwise unused chord keeps the v14 action word unchanged. */
#define SWAT3_ACT_EXT_MELEE (SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO1) | SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO2))
#define SWAT3_MELEE_COOLDOWN_TICKS 15u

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
  uint8_t stingers; /* SWAT 4 Stinger grenades (0..16) */
  uint8_t wedges;   /* bits 0..6: Door Wedges (0..16), bit 7 (0x80): AmmoBandolier */
  int16_t channel_target;
  uint16_t channel_ticks;
};

enum swat3_npc_role {
  SWAT3_ROLE_OFFICER = 0,
  SWAT3_ROLE_SUSPECT,
  SWAT3_ROLE_HOSTAGE,
  SWAT3_ROLE_CIVILIAN
};

static inline int swat3_role_is_noncombatant(enum swat3_npc_role r)
{
  return r == SWAT3_ROLE_HOSTAGE || r == SWAT3_ROLE_CIVILIAN;
}

enum swat3_npc_state {
  SWAT3_NPC_IDLE = 0,
  SWAT3_NPC_PATROL,
  SWAT3_NPC_ALERTED,
  SWAT3_NPC_ENGAGING,
  SWAT3_NPC_SURRENDERING,
  SWAT3_NPC_CUFFED,
  SWAT3_NPC_INCAPACITATED
};

enum swat3_npc_ai_mode {
  SWAT3_AI_MODE_NORMAL = 0,
  SWAT3_AI_MODE_HIDING,
  SWAT3_AI_MODE_FLEEING,
  SWAT3_AI_MODE_BARRICADED,
  SWAT3_AI_MODE_HOSTAGE_TAKER,
  SWAT3_AI_MODE_FAKE_SURRENDER,
  SWAT3_AI_MODE_REARMING,
  SWAT3_AI_MODE_COUNT
};

#define SWAT3_AI_FLAG_HAD_LOS       0x01u
#define SWAT3_AI_FLAG_HIDE_CLOSET   0x02u
#define SWAT3_AI_FLAG_WARNED        0x04u
#define SWAT3_AI_FLAG_FAKE_USED     0x08u
#define SWAT3_AI_FLAG_HIT_DIR_SHIFT 4u
#define SWAT3_AI_FLAG_HIT_DIR_MASK  0x30u
#define SWAT3_AI_FLAG_ANIM_EV_SHIFT 6u
#define SWAT3_AI_FLAG_ANIM_EV_MASK  0xC0u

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

enum swat3_tac_team {
  SWAT3_TEAM_RED = 0,
  SWAT3_TEAM_BLUE = 1,
  SWAT3_TEAM_ELEMENT = 2
};

enum swat3_tac_order {
  SWAT3_ORDER_NONE = 0,
  SWAT3_ORDER_FALL_IN,
  SWAT3_ORDER_MOVE_CLEAR,
  SWAT3_ORDER_STACK,
  SWAT3_ORDER_TRY_DOOR,
  SWAT3_ORDER_PICK_LOCK,
  SWAT3_ORDER_MIRROR,
  SWAT3_ORDER_OPEN_CLEAR,
  SWAT3_ORDER_BANG_CLEAR,
  SWAT3_ORDER_GAS_CLEAR,
  SWAT3_ORDER_BREACH_CLEAR,
  SWAT3_ORDER_BREACH_BANG,
  SWAT3_ORDER_BREACH_GAS,
  SWAT3_ORDER_COVER_HOLD,
  SWAT3_ORDER_RESTRAIN_SECURE,
  SWAT3_ORDER_DISABLE,
  SWAT3_ORDER_DEPLOY_BANG,
  SWAT3_ORDER_DEPLOY_GAS,
  SWAT3_ORDER_DEPLOY_C2,
  SWAT3_ORDER_DEPLOY_CHEM,
  SWAT3_ORDER_DEPLOY_SLUG,
  SWAT3_ORDER_COUNT
};

enum swat3_sub_response {
  SWAT3_SUB_RESP_NONE = 0,
  SWAT3_SUB_RESP_IN_POSITION,
  SWAT3_SUB_RESP_COMPLETE,
  SWAT3_SUB_RESP_ABORT,
  SWAT3_SUB_RESP_DOOR_LOCKED,
  SWAT3_SUB_RESP_DOOR_OPEN,
  SWAT3_SUB_RESP_ENTER_YES,
  SWAT3_SUB_RESP_ENTER_NO,
  SWAT3_SUB_RESP_COUNT
};

/* 24-byte aligned POD state for 625-row SWAT 3 tactical command tree &
 * subordinate assaulter mode with AI Element Lead (PAR-G1, PAR-G2). */
struct swat3_command_state {
  int16_t team_target_xz[2][2];
  int16_t team_door_idx[2];
  int16_t ai_lead_door_idx;
  uint16_t ai_lead_timer;
  uint8_t team_order[2];
  uint8_t team_flags[2]; /* bit0:stacked/checked, bit1:order_done, bit2:deploy_done, bit3:mirrored */
  uint8_t elem_order;
  uint8_t player_subordinate;
  uint8_t ai_lead_order;
  uint8_t sub_response;
};

/* 8-byte packed wire layout inside the 96 KiB swat3_sim_snapshot budget. */
struct swat3_command_snap {
  uint32_t packed;
  uint8_t team_door_p1[2];
  uint8_t ai_lead_door_p1;
  uint8_t ai_lead_timer;
};

enum swat3_roe_mode {
  SWAT3_ROE_STEALTH = 0,
  SWAT3_ROE_DYNAMIC = 1
};

struct swat3_entrypoint_def {
  uint8_t port;
  uint8_t training;
  char    label[64];
  char    short_label[32];
  char    estab_bmp[48];
  char    estab_txt[48];
  char    stealth_music[32];
  char    dynamic_music[32];
  char    first_slide[48];
};

struct swat3_campaign_chapter {
  char title[64];
  size_t first;
};

struct swat3_mission_entry {
  char map_name[32];
  char scn_file[64];
  char slide_bmp[48];
  char estab_bmp[48];
  char estab_loading[96];
  char title[96];
  char *briefing; /* owned by the catalog; NULL if no description is available */
  char *intel_tabs[3]; /* 0: 911/Events/Demands/Witnesses, 1: Profiles, 2: Location/Weapons */
  int training;
  uint8_t has_explicit_entrypoints;
  uint8_t nentrypoints;
  struct swat3_entrypoint_def entrypoints[SWAT3_MAX_ENTRYPOINTS];
};

struct swat3_scenario_entry {
  char    vpath[96];
  char    name[64];
  char    map_name[32];
  char    loading_text[96];
  char   *briefing;
  uint8_t nstarts;
  char    start_labels[SWAT3_MAX_ENTRYPOINTS][64];
};

#define SWAT3_DOOR_TARGET   1u
#define SWAT3_DOOR_NOSHOOT  2u
#define SWAT3_DOOR_DELETED  4u
#define SWAT3_DOOR_SCORED   8u
#define SWAT3_DOOR_SLIDING  16u
#define SWAT3_DOOR_WEDGED   32u

enum swat4_difficulty {
  SWAT4_DIFF_EASY   = 0,
  SWAT4_DIFF_NORMAL = 1,
  SWAT4_DIFF_HARD   = 2,
  SWAT4_DIFF_ELITE  = 3
};

enum swat4_elem_team {
  SWAT4_TEAM_GOLD = 0,
  SWAT4_TEAM_RED  = 1,
  SWAT4_TEAM_BLUE = 2
};

#define SWAT4_SIM_ACTIVE    0x04u
#define SWAT3_SIM_DIFF_SET  0x08u

/* 20-byte POD lockstep extension for SWAT 4 / Stetchkov teams, Zulu Go-Code,
 * Sierra sniper overwatch, RoE force violations, and difficulty gate. */
struct swat4_sim_state {
  int16_t team_target_xz[2][2];
  int16_t hold_target_xz[2];
  uint8_t team_cmd[2];
  uint8_t hold_cmd[3];
  uint8_t sniper_state;
  uint8_t roe_unauth;
  uint8_t flags;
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
  uint8_t door_flags;
  uint8_t speed_scale;
};

struct swat3_officer_report {
  uint8_t custody;
  uint8_t evidence;
  uint8_t devices;
};

struct swat3_npc {
  int active;
  enum swat3_npc_role role;
  enum swat3_npc_state state;
  char name[32];
  struct swat3_vec3 pos;
  float yaw_rad;
  float pitch_rad;
  float lean;
  int health;
  float morale;
  float stun_sec;
  int armed;
  int reported_toc;
  int fire_cooldown;
  int human_controlled;
  struct swat3_officer_report report;
  uint8_t ai_flags; /* packed in existing alignment padding (off=99) */
  /* Each co-op officer owns its kit; lead inventory is never used for HUD. */
  struct swat3_kit kit;
  struct swat3_injury_state inj;
  uint8_t officer_id;
  uint8_t friendly;
  uint8_t gas_immune;
  uint8_t starting_mode;
  uint8_t spawn_flags;
  uint8_t flashlight_on;
  uint8_t crouched;
  uint8_t ai_mode;      /* packed in existing alignment padding (off=1203) */
  int16_t skin_idx;
  uint8_t ai_target_p1; /* packed in existing alignment padding (off=1206) */
  uint8_t ai_timer;     /* packed in existing alignment padding (off=1207), 0.1s units */
  swat3_weapon_id primary_wpn;
  swat3_weapon_id secondary_wpn;
  uint16_t primary_ammo;
  uint16_t secondary_ammo;
  char char_id[32];
};

struct swat3_dropped_evidence {
  struct swat3_vec3 pos;
  int16_t wpn;
  uint8_t active;
  uint8_t secured;
};

struct swat3_player {
  struct swat3_vec3 pos;
  float yaw_rad;
  float pitch_rad;
  float lean;
  int crouched;
  int flashlight_on;
  int health;
  struct swat3_officer_report report;
  struct swat3_kit kit;
  float walk_phase;
  struct swat3_injury_state inj;
  uint8_t officer_id;
  uint8_t melee_cooldown; /* Uses the former reserved byte in v14 snapshots. */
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
  int civilians_total, civilians_rescued;
};

#define SWAT3_MAX_SIM_TRIGGERS 192
#define SWAT3_MAX_TRIG_SCHED    24

enum {
  SWAT3_TRIG_STATE_MASK  = 0x03u,
  SWAT3_TRIG_FLAG_INSIDE = 0x04u,
  SWAT3_TRIG_FLAG_SWITCH = 0x08u
};

struct swat3_trig_sched {
  uint8_t trig_idx;
  uint8_t state_hi; /* bit 0: next_state; bit 1: cause == 32u; bits 2..7: rem_ticks[21:16] */
  uint16_t rem_lo;  /* rem_ticks[15:0] */
};

#define SWAT3_AI_SNAP_VERSION 2u /* v1: boolean npc_has_alert; v2: 0=none, 1+kind (0..2+2*SWAT3_SA_MAX_CELLS) */

struct swat3_ai_snap {
  struct swat3_vec3 trail_pos[SWAT3_PLAYER_TRAIL_MAX];
  struct swat3_vec3 npc_alert_pos[SWAT3_MAX_NPCS];
  uint8_t trail_count, trail_head, officer_stuck[SWAT3_MAX_NPCS];
  uint8_t npc_has_alert[SWAT3_MAX_NPCS];
  uint8_t npc_burst_left[SWAT3_MAX_NPCS];
  uint8_t npc_shots_in_mag[SWAT3_MAX_NPCS];
  uint8_t npc_reload_ticks[SWAT3_MAX_NPCS];
  uint8_t npc_patrol_pause[SWAT3_MAX_NPCS];
  uint16_t version;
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
  uint8_t slot_melee_cooldown[10];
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
  uint8_t selected_entry;
  uint32_t spawn_seed;
  uint64_t mission_signature;
  uint64_t mission_armor_signature;
  uint16_t officer_injured_mask;
  uint16_t officer_down_mask;
  uint16_t officer_evac_mask;
  uint16_t officer_ff_mask;
  char scenario_path[96];
  struct swat3_slot_profile officer_profiles[SWAT3_ROSTER_COUNT];
  struct swat3_thrown_item thrown[SWAT3_MAX_THROWN];
  struct swat3_gas_cloud gas_clouds[SWAT3_MAX_GAS_CLOUDS];
  struct swat3_chemlite chemlites[SWAT3_MAX_CHEMLITES];
  struct swat3_score_report score;
  struct swat3_trig_sched trig_sched[SWAT3_MAX_TRIG_SCHED];
  char tutorial_key[32];
  uint8_t exit_triggered;
  uint8_t targets_hit;
  uint8_t noshoots_hit;
  uint8_t mission_aborted;
  uint8_t trig_state[SWAT3_MAX_SIM_TRIGGERS];
  uint8_t sub_hidden_bits[32];
  uint16_t scene_event_mask;
  uint16_t valor_earned;
  struct swat4_sim_state swat4;
  struct swat3_command_snap cmd_snap;
  struct swat3_mp_state mp;
  struct swat3_ai_snap ai_snap;
  struct swat3_world_entities_snap world_snap;
  struct swat3_tac_snap tac_snap;
};

struct swat3_skin_gsm_entry {
  char name[64];
  struct swat3_gsm gsm;
};

#define SWAT3_SHARED_GEAR_MODELS 5
#define SWAT3_MAX_SQUAD_WAYPOINTS 16

struct swat3_squad_waypoint {
  struct swat3_vec3 pos;
  float distance;
};

struct swat3_floor_surface;
struct swat3_wall_surface;
struct swat3_move_grid;
struct swat3_trace_block;

struct swat3_sim_trigger_def {
  uint32_t entity;
  uint32_t spawnflags;
  uint32_t delay_ticks;
  uint32_t reset_ticks;
  int16_t once;
  uint8_t init_state;
  uint8_t init_switch;
  uint8_t kind;
  uint8_t chance;
  uint8_t pad[2];
  uint32_t freq_ticks;
  uint32_t rand_add_ticks;
};

struct swat3_tutorial_entry {
  char key[32];
  char text[512];
};

struct swat4_catalog;
struct swat4_equip_catalog;

#define SWAT3_MAX_VFX_BURSTS 32

enum swat3_vfx_kind {
  SWAT3_VFX_NONE = 0,
  SWAT3_VFX_FLASHBANG,
  SWAT3_VFX_SEMTEX,
  SWAT3_VFX_CS_DETONATE,
  SWAT3_VFX_BULLET_SPARK,
  SWAT3_VFX_BLOOD_SPRAY
};

/* Presentation-only transient 3D particle/light bursts (excluded from snapshots). */
struct swat3_vfx_burst {
  uint8_t active, kind, pad[2];
  uint16_t duration_ticks;
  uint64_t start_tick;
  float radius;
  struct swat3_vec3 pos, normal;
  char sprite[32];
};

struct swat3_world_entities;
struct swat3_physics_fx;
struct swat3_tactical_graph;

struct swat3_poly_tri_span { uint32_t first_idx, ntris; };
struct swat3_obb_sweep { float q0[4], q1[4]; struct swat3_vec3 he; };

struct swat3_quick_mission {
  uint8_t enabled;
  uint8_t suspect_count;   /* 1..24 */
  uint8_t civilian_count;  /* 0..16 */
  uint8_t difficulty;      /* 0=Easy, 1=Normal, 2=Hard, 3=Elite */
};

struct swat3_sim {
  /* One-way presentation events: excluded from world snapshots and replay hashes.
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
  struct swat3_campaign_chapter *chapters;
  size_t career_missions, nchapters, career_prelude_missions;
  size_t nscenario_defs;
  struct swat3_scenario_entry *scenario_defs;
  struct swat3_vfs_listing scenarios, campaigns, mods;
  size_t current_mission;
  char loaded_map[64];
  char scenario_path[96];
  uint8_t selected_entry;
  uint8_t nterr_starts;
  uint8_t start_pad[2];
  uint32_t configured_spawn_seed;
  uint32_t spawn_seed;
  struct swat3_vec3 terr_starts[5];

  int loaded;
  int evidence_required; /* Mission rule read from worldspawn. */
  int mission_exit_cell; /* Acoustic cell slot plus one, or zero for no exit objective. */
  uint64_t required_devices; /* Toolkit devices flagged by the mission. */
  uint64_t device_objective_mask; /* Devices that signal DefusedBomb. */
  unsigned device_objective_required;
  struct swat3_arrest_objective arrest_objectives[SWAT3_MAX_ARREST_OBJECTIVES];
  unsigned narrest_objectives;
  struct swat3_arrest_objective rescue_objectives[SWAT3_MAX_ARREST_OBJECTIVES];
  unsigned nrescue_objectives;
  struct swat3_arrest_objective neutralize_objectives[SWAT3_MAX_ARREST_OBJECTIVES];
  unsigned nneutralize_objectives;
  uint64_t shot_device_mask;
  uint16_t prevent_event_mask;
  uint16_t require_event_mask;
  uint16_t valor_event_mask;
  uint8_t valor_event_req[SWAT3_MAX_SCENE_EVENTS];
  uint8_t scene_event_counts[SWAT3_MAX_SCENE_EVENTS];
  char custom_scene_events[4][32];
  struct swat3_objective_strings objective_strings;
  int has_arrest_selectors; /* A different spawn seed can change their bindings. */
  size_t squad_waypoint_count;
  struct swat3_squad_waypoint squad_waypoints[SWAT3_MAX_SQUAD_WAYPOINTS];
  struct swat3_vec3 player_trail[SWAT3_PLAYER_TRAIL_MAX];
  uint8_t player_trail_count;
  uint8_t player_trail_head;
  uint8_t officer_stuck_ticks[SWAT3_MAX_NPCS];
  struct swat3_vec3 npc_alert_pos[SWAT3_MAX_NPCS];
  uint8_t npc_has_alert[SWAT3_MAX_NPCS];
  uint8_t npc_alert_kind[SWAT3_MAX_NPCS]; /* 0=direct, 1=portal(no cell), 2=stepped, 3+c=portal toward cell c, 3+SWAT3_SA_MAX_CELLS+c=rerouted portal toward cell c */
  uint8_t npc_reroute_mask[SWAT3_MAX_NPCS]; /* failed portal slots in current cell (serialized in ai_snap.officer_stuck for non-officers) */
  uint8_t npc_reroute_cell[SWAT3_MAX_NPCS]; /* 0=none, 1+cell index owning npc_reroute_mask/overflow (serialized in non-officer snap->npcs[i].report.devices) */
  uint8_t npc_burst_left[SWAT3_MAX_NPCS];
  uint8_t npc_shots_in_mag[SWAT3_MAX_NPCS];
  uint8_t npc_reload_ticks[SWAT3_MAX_NPCS];
  uint8_t npc_patrol_pause[SWAT3_MAX_NPCS];
  struct swat3_scn scn;
  struct swat3_floor_surface *floor_surfaces, *ceil_surfaces;
  uint32_t nfloor_surfaces, nceil_surfaces;
  struct swat3_poly_tri_span *poly_tri_spans;
  uint32_t npoly_tri_spans;
  uint32_t *poly_tri_indices;
  uint32_t npoly_tri_indices;
  struct swat3_wall_surface *wall_surfaces;
  uint32_t nwall_surfaces;
  struct swat3_move_grid *floor_grid, *ceil_grid, *wall_grid;
  struct swat3_trace_block *trace_blocks;
  uint64_t scene_generation;
  uint64_t scene_geom_hash;
  const void *scene_geom_polys, *scene_geom_planes, *scene_geom_verts, *scene_geom_indices;
  uint32_t scene_geom_npolys, scene_geom_nplanes, scene_geom_nverts, scene_geom_ncorners;
  struct swat3_sa_world sa;

  size_t ndoors;
  struct swat3_door doors[SWAT3_MAX_DOORS];
  struct swat3_submodel_xfm *sub_xfms;

  struct swat3_player player;
  enum swat3_roe_mode roe_mode;
  /* Starting options for a local retry. They are outside lockstep state. */
  enum swat3_roe_mode deployment_roe;
  swat3_weapon_id deployment_weapon;
  uint8_t deployment_flashlight;
  enum swat3_elem_cmd active_cmd;
  struct swat3_vec3 cmd_target;
  struct swat3_command_state cmd_state;
  struct swat3_mp_state mp;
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
  /* Render endpoints only. Snapshot and replay code use thrown[]. */
  struct {
    struct swat3_vec3 prev_pos;
    uint8_t spawned;
  } thrown_render[SWAT3_MAX_THROWN];
  size_t ngas_clouds;
  struct swat3_gas_cloud gas_clouds[SWAT3_MAX_GAS_CLOUDS];
  size_t nchemlites;
  struct swat3_chemlite chemlites[SWAT3_MAX_CHEMLITES];
  /* Presentation-only hit decals & VFX bursts, excluded from snapshots and replay hashes. */
  size_t ndecals, decal_cursor;
  struct swat3_decal decals[SWAT3_MAX_DECALS];
  size_t nvfx, vfx_cursor;
  struct swat3_vfx_burst vfx[SWAT3_MAX_VFX_BURSTS];

  float flash_blind;
  uint64_t tick;
  uint32_t rng_state;
  uint32_t prev_actions;
  uint32_t slot_prev_actions[10];
  uint8_t slot_melee_cooldown[10];
  uint16_t officer_injured_mask;
  uint16_t officer_down_mask;
  uint16_t officer_evac_mask;
  uint16_t officer_ff_mask;
  char radio_log[4][96];
  struct swat3_score_report score;
  struct swat3_trig_sched trig_sched[SWAT3_MAX_TRIG_SCHED];
  char tutorial_key[32];
  uint8_t exit_triggered;
  uint8_t targets_hit;
  uint8_t noshoots_hit;
  uint8_t mission_aborted;
  uint16_t scene_event_mask;
  uint16_t valor_earned;
  uint8_t trig_state[SWAT3_MAX_SIM_TRIGGERS];

  int32_t door_ent_idx[SWAT3_MAX_DOORS];
  struct swat3_sim_trigger_def *sim_triggers;
  size_t nsim_triggers;
  struct swat3_world_entities *world_entities;
  struct swat3_physics_fx *physics_fx;
  struct swat3_tactical_graph *tac_graph;
  struct swat3_tutorial_entry *tutorial_strings;
  size_t ntutorial_strings;
  char tutorial_text[512];
  struct swat3_text_catalog *text;
  struct swat3_mp_catalog *mp_cat;

  struct swat3_gsm gsm_officer;
  struct swat3_gsm gsm_suspect;
  struct swat3_gsm gsm_hostage;
  struct swat3_gsm gsm_wpns[SWAT3_MAX_WEAPONS];
  struct swat3_gsm shared_gear[SWAT3_SHARED_GEAR_MODELS];
  int has_shared_equipment;
  struct swat3_skin_gsm_entry *skin_gsms;
  uint32_t nskin_gsms, cap_skin_gsms, skin_gsm_cursor;
  int has_gsm_officer, has_gsm_suspect, has_gsm_hostage;
  int has_shared_characters;
  int has_gsm_wpn[SWAT3_MAX_WEAPONS];
  /* Read-only presentation assets, excluded from canonical replay state. */
  struct swat3_gsa character_anims[3][SWAT3_CHAR_ANIM_COUNT];
  float character_transitions[3][SWAT3_CHAR_ANIM_COUNT][SWAT3_CHAR_ANIM_COUNT];
  /* Integrated SWAT 4: Gold Edition state, catalog & Sniper overwatch (excluded
   * from SWAT 3 snapshot size except the 20-byte POD swat4 struct above). */
  struct swat4_sim_state swat4;
  struct swat4_catalog *swat4_cat;
  struct swat4_equip_catalog *swat4_equip;
  struct swat3_vec3 sniper_pos;
  struct swat4_sniper_slot {
    struct swat3_vec3 pos;
    float yaw_rad, pitch_rad, zoom;
    int32_t sighted_idx;
    uint8_t active;
  } snipers[2];
  int active_sniper_slot;
  int32_t sniper_sighted_idx;
  uint8_t swat4_owned_cats;
  /* Mod-aware EntityTemplates & InventoryItems animation tables (PAR-D21). */
  struct swat3_ent_template_catalog ent_templates;
  struct swat3_inv_anim {
    char item[32];
    char take_out[32];
    char put_away[32];
    char aim_low[32];
    char aim_high[32];
    char reload[32];
    char speed_reload[32];
  } *inv_anims;
  size_t ninv_anims, cap_inv_anims;
  struct swat3_tactical_hud_catalog *hud_cat;
  struct swat3_anim_catalog *anim_cat;
  struct swat3_credits credits;
  int has_credits;
  struct swat3_quick_mission quick_mission;
  uint8_t quick_mission_saved_difficulty; /* 0 or pre-mission difficulty flags + 1 */
};

enum swat3_npc_voice_event {
  SWAT3_VO_SPOTTED_SWAT = 0,
  SWAT3_VO_NON_COMPLIANT,
  SWAT3_VO_SURRENDER,
  SWAT3_VO_FLEE,
  SWAT3_VO_HIDE,
  SWAT3_VO_HOSTAGE,
  SWAT3_VO_SCREAM,
  SWAT3_VO_BANG,
  SWAT3_VO_GAS,
  SWAT3_VO_STING,
  SWAT3_VO_TASER,
  SWAT3_VO_BEANBAG,
  SWAT3_VO_INJURED,
  SWAT3_VO_DOWN,
  SWAT3_VO_RESTRAINED
};

void swat3_sim_emit_npc_voice(struct swat3_sim *sim, const struct swat3_npc *n,
                              enum swat3_npc_voice_event ev);
int swat3_sim_segment_blocked_by_wall(const struct swat3_sim *sim,
                                      struct swat3_vec3 a, struct swat3_vec3 b);
void swat3_sim_prepare_opaque_ray_grid(const struct swat3_sim *sim);
int swat3_sim_ray_blocked_opaque(const struct swat3_sim *sim,
                                 struct swat3_vec3 a, struct swat3_vec3 b);
struct swat3_obb { struct swat3_vec3 rx, ry, rz; struct swat3_vec3 he; };

int swat3_sim_obb_blocked_by_world(const struct swat3_sim *sim,
                                   struct swat3_vec3 a, struct swat3_vec3 b,
                                   struct swat3_obb obb);
void swat3_sim_cache_movement_surfaces(struct swat3_sim *sim);
void swat3_sim_cache_poly_triangulations(struct swat3_sim *sim);
int swat3_sim_obb_find_floor_y(const struct swat3_sim *sim,
                               struct swat3_vec3 a, struct swat3_vec3 b,
                               struct swat3_obb_sweep sweep, float prev_half_h,
                               float arc_pad, float y_min, float y_max, float *out_y, float *out_t);

const struct swat3_inv_anim *swat3_sim_find_inv_anim(const struct swat3_sim *sim,
                                                     const char *item_key);

void swat3_sim_emit_sound(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                           struct swat3_vec3 pos, int weapon, const char *radio);
void swat3_sim_push_vfx(struct swat3_sim *sim, enum swat3_vfx_kind kind,
                        const char *sprite, struct swat3_vec3 pos,
                        struct swat3_vec3 normal, float radius,
                        uint16_t duration_ticks);
enum swat3_mat_class swat3_sim_floor_material(const struct swat3_sim *sim,
                                              struct swat3_vec3 pos);
const char *swat3_sim_door_sound_type(const struct swat3_sim *sim,
                                      struct swat3_vec3 pos);

int swat3_sim_load_campaign(struct swat3_sim *sim);
/* Before deployment, place the unlisted catalog before the explicit chapters. */
int swat3_sim_prepend_campaign(struct swat3_sim *sim, const char *title);
size_t swat3_sim_career_count(const struct swat3_sim *sim);
const struct swat3_campaign_chapter *swat3_sim_career_chapter(const struct swat3_sim *sim,
                                                               size_t assignment);
int swat3_sim_init(struct swat3_sim *sim, struct swat3_vfs *vfs);
void swat3_sim_shutdown(struct swat3_sim *sim);

/* Read sound definitions in increasing priority into zero-initialized tables.
 * The caller frees each parsed table. */
enum {
  SWAT3_SOUND_TABLE_GLOBAL,
  SWAT3_SOUND_TABLE_SHARED,
  SWAT3_SOUND_TABLE_MODS,
  SWAT3_SOUND_TABLE_LEGACY,
  SWAT3_SOUND_TABLE_MISSION,
  SWAT3_SOUND_TABLE_COUNT
};
void swat3_sim_read_sound_tables(struct swat3_vfs *vfs, const char *map,
                                  struct swat3_dat_table tables[SWAT3_SOUND_TABLE_COUNT]);
void swat3_sim_set_quick_mission(struct swat3_sim *sim, const struct swat3_quick_mission *qm);
int swat3_quick_mission_save(const char *path, const struct swat3_quick_mission *qm);
int swat3_quick_mission_load(const char *path, struct swat3_quick_mission *qm);
int swat3_sim_load_mission(struct swat3_sim *sim, const char *map_or_idx);
int swat3_sim_load_mission_ex(struct swat3_sim *sim, const char *map_or_idx,
                              int entry_idx, uint32_t spawn_seed);
int swat3_sim_load_scenario(struct swat3_sim *sim, const char *sse_vpath_or_name,
                            int entry_idx, uint32_t spawn_seed);
swat3_weapon_id swat3_npc_active_weapon(const struct swat3_sim *sim,
                                        const struct swat3_npc *n);
void swat3_sim_drop_npc_weapons(struct swat3_sim *sim, struct swat3_npc *npc);
int swat3_sim_can_reach(const struct swat3_sim *sim, struct swat3_vec3 from,
                        struct swat3_vec3 to, float range);
int swat3_sim_walk(const struct swat3_sim *sim, struct swat3_vec3 *pos,
                    float delta_x, float delta_z);
int swat3_sim_walk_ai(const struct swat3_sim *sim, struct swat3_vec3 *pos,
                       float delta_x, float delta_z, float max_step_down);
struct swat3_vec3 swat3_sim_trace_camera(const struct swat3_sim *sim,
                                         struct swat3_vec3 from,
                                         struct swat3_vec3 to, float pad);
struct swat3_vec3 swat3_sim_trace_camera_boom(const struct swat3_sim *sim,
                                             struct swat3_vec3 from,
                                             struct swat3_vec3 to, float pad);
int swat3_sim_wall_clearance_ok(const struct swat3_sim *sim, struct swat3_vec3 cur, struct swat3_vec3 nxt, float min_dist);
int swat3_sim_find_floor_y(const struct swat3_sim *sim, float x, float y_ref, float z, float *out_y);
int swat3_sim_segment_has_floor(const struct swat3_sim *sim,
                                 struct swat3_vec3 a, struct swat3_vec3 b,
                                 float max_step_down);
void swat3_sim_sync_roster_selection(struct swat3_sim *sim);
struct swat3_vec3 swat3_sim_officer_eye(const struct swat3_npc *officer);
void swat3_sim_step(struct swat3_sim *sim, const struct swat3_input_state *in);
/* Set up a ten-player deployment from five reserve or nine complete coop_start positions. */
int swat3_sim_prepare_ten_player_coop(struct swat3_sim *sim);
int swat3_sim_prepare_mp_slots(struct swat3_sim *sim, int max_players);
void swat3_sim_step_coop(struct swat3_sim *sim, uint32_t active_mask,
                         const struct swat3_input_state *slots, size_t nslots);

void swat3_sim_export_snapshot(const struct swat3_sim *sim,
                               struct swat3_sim_snapshot *out);
int swat3_sim_import_snapshot(struct swat3_sim *sim,
                              const struct swat3_sim_snapshot *snap);

int swat3_sim_raycast_pose(const struct swat3_sim *sim,
                           struct swat3_vec3 eye, float yaw_rad, float pitch_rad,
                           float max_dist, int *out_npc_idx, float *out_dist);
int swat3_sim_raycast_npc_pose(const struct swat3_sim *sim,
                               struct swat3_vec3 eye, float yaw_rad, float pitch_rad,
                               float max_dist, int *out_npc_idx, float *out_dist);

void swat3_sim_shout_compliance(struct swat3_sim *sim);
void swat3_sim_use_interact(struct swat3_sim *sim);
void swat3_sim_restrain_contact(struct swat3_sim *sim, struct swat3_npc *contact,
                                 struct swat3_officer_report *report);
void swat3_sim_secure_drop(struct swat3_sim *sim, struct swat3_dropped_evidence *drop,
                           struct swat3_officer_report *report);
void swat3_sim_deploy_flashbang(struct swat3_sim *sim);
void swat3_sim_issue_command(struct swat3_sim *sim, enum swat3_elem_cmd cmd);
const char *swat3_tac_order_name(enum swat3_tac_order order);
void swat3_sim_issue_tactical_order(struct swat3_sim *sim,
                                    enum swat3_tac_team team,
                                    enum swat3_tac_order order);
int swat3_sim_exec_menu_row(struct swat3_sim *sim,
                            const struct swat3_hud_menu_row *row,
                            uint8_t selected_team);
void swat3_sim_set_subordinate_mode(struct swat3_sim *sim, int enabled);
void swat3_sim_subordinate_respond(struct swat3_sim *sim, enum swat3_sub_response resp);
void swat3_sim_set_difficulty(struct swat3_sim *sim, int difficulty);
int swat3_sim_get_difficulty(const struct swat3_sim *sim);
int swat3_sim_difficulty_active(const struct swat3_sim *sim);
int swat3_sim_mount_swat4(struct swat3_sim *sim, const char *swat4_root);
void swat4_sim_issue_team_command(struct swat3_sim *sim,
                                  enum swat4_elem_team team,
                                  enum swat3_elem_cmd cmd,
                                  int queued_zulu);
int swat4_sim_execute_go_code(struct swat3_sim *sim);
int swat4_sim_configure_sniper(struct swat3_sim *sim, struct swat3_vec3 pos);
int swat4_sim_configure_sniper_slot(struct swat3_sim *sim, int slot,
                                    struct swat3_vec3 pos, float yaw_rad, float pitch_rad);
void swat4_sim_sniper_aim(struct swat3_sim *sim, int slot, float dyaw, float dpitch);
void swat4_sim_sniper_cycle_zoom(struct swat3_sim *sim, int slot);
int swat4_sim_sniper_fire_manual(struct swat3_sim *sim, int slot);
int swat4_sim_sniper_engage(struct swat3_sim *sim);
void swat3_sim_toggle_flashlight(struct swat3_sim *sim);
void swat3_sim_select_weapon(struct swat3_sim *sim, swat3_weapon_id wpn);
void swat3_sim_set_deployment_view(struct swat3_sim *sim, swat3_weapon_id wpn, int flashlight);
/* Reload the current map/scenario and entry. A zero seed keeps its variant. */
int swat3_sim_restart_mission(struct swat3_sim *sim, uint32_t spawn_seed);
void swat3_sim_abort_mission(struct swat3_sim *sim);
void swat3_sim_push_radio(struct swat3_sim *sim, const char *msg);
void swat3_sim_notify_trigger_entity(struct swat3_sim *sim, uint32_t ent_idx, unsigned cause);
int swat3_sim_officer_elem_role(const struct swat3_sim *sim, int officer_slot);
int swat3_sim_officer_slot_of_npc(const struct swat3_sim *sim, size_t npc_idx);
void swat3_sim_note_officer_ff(struct swat3_sim *sim, int target_slot, struct swat3_vec3 pos);
void swat3_sim_note_officer_injured(struct swat3_sim *sim, int target_slot, struct swat3_vec3 pos);
void swat3_sim_note_officer_down(struct swat3_sim *sim, int target_slot, struct swat3_vec3 pos);
int swat3_sim_evacuate_downed_officer(struct swat3_sim *sim, int reporter_slot,
                                      struct swat3_npc *downed,
                                      struct swat3_officer_report *report);
unsigned swat3_sim_officers_evacuated(const struct swat3_sim *sim);
void swat3_sim_compute_score(struct swat3_sim *sim);
int swat3_sim_empty_training_complete(const struct swat3_sim *sim);
void swat3_sim_mix_replay(const struct swat3_sim *sim, struct swat3_replay *r);
void swat3_sim_mix_coop_replay(const struct swat3_sim *sim, struct swat3_replay *r);
int swat3_door_is_deleted(const struct swat3_door *d);
int swat3_door_is_trigger_only(const struct swat3_door *d);
struct swat3_vec3 swat3_door_offset(const struct swat3_door *d);
struct swat3_vec3 swat3_door_midpoint(const struct swat3_sim *sim,
                                      const struct swat3_door *d);
int swat3_door_sliding_segment_hit(const struct swat3_sim *sim,
                                   const struct swat3_door *d,
                                   struct swat3_vec3 a, struct swat3_vec3 b,
                                   float *out_t, struct swat3_vec3 *out_nrm);
void swat3_sim_trigger_door_close_target(struct swat3_sim *sim, size_t door_idx);
/* Resolve and apply one parsed movescript Cmd directive against sim state.
 * Returns 1 when target resolved in the active scene/actors, 0 otherwise. */
int swat3_sim_exec_movescript_step(struct swat3_sim *sim, const char *target,
                                   const char *verb, const char *arg1,
                                   const char *arg2, float wait_sec,
                                   int16_t *out_move_actor,
                                   struct swat3_vec3 *out_move_goal,
                                   uint32_t *out_move_ticks, uint32_t tick_hz);

const char *swat3_cmd_name(enum swat3_elem_cmd c);

const struct swat3_gsm *swat3_sim_weapon_mesh(const struct swat3_sim *sim,
                                               swat3_weapon_id weapon);
const struct swat3_gsm *swat3_sim_player_mesh(const struct swat3_sim *sim);
const struct swat3_gsm *swat3_sim_npc_mesh(const struct swat3_sim *sim,
                                           const struct swat3_npc *n);

#endif
