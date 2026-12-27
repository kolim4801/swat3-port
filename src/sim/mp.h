/* SPDX-License-Identifier: GPL-3.0-or-later */
/* mp: data-driven multiplayer modes (Co-op, Team Co-op, Deathmatch, Team DM,
 * Last Man Standing), mpmodels/MPModelArmor classes, CustomChat (20..24),
 * 10-Man Career progression graph, evac timers, respawns, and scoring. */
#ifndef SWAT3_SIM_MP_H
#define SWAT3_SIM_MP_H

#include <stddef.h>
#include <stdint.h>

#include "fmt/fmt.h"
#include "fmt/mission.h"

struct swat3_sim;
struct swat3_text_catalog;
struct swat3_vfs;

/* Mirrors enum swat3_mp_gamemode in net/net.h without creating a sim->net cycle. */
enum swat3_sim_mp_mode {
  SWAT3_SIM_MP_COOP = 0,
  SWAT3_SIM_MP_TEAM_COOP = 1,
  SWAT3_SIM_MP_DEATHMATCH = 2,
  SWAT3_SIM_MP_TEAM_DEATHMATCH = 3,
  SWAT3_SIM_MP_LAST_MAN_STANDING = 4,
  SWAT3_SIM_MP_BARRICADED_SUSPECTS = 5,
  SWAT3_SIM_MP_VIP_ESCORT = 6,
  SWAT3_SIM_MP_RAPID_DEPLOYMENT = 7,
  SWAT3_SIM_MP_SMASH_AND_GRAB = 8,
  SWAT3_SIM_MP_MODE_COUNT = 9
};

static inline int swat3_mp_is_swat4_mode(enum swat3_sim_mp_mode mode)
{
  return mode >= SWAT3_SIM_MP_BARRICADED_SUSPECTS && mode < SWAT3_SIM_MP_MODE_COUNT;
}

static inline int swat3_mp_is_timed_objective_mode(enum swat3_sim_mp_mode mode)
{
  return mode == SWAT3_SIM_MP_VIP_ESCORT || mode == SWAT3_SIM_MP_RAPID_DEPLOYMENT ||
         mode == SWAT3_SIM_MP_SMASH_AND_GRAB;
}

static inline int swat3_mp_is_team_mode(enum swat3_sim_mp_mode mode)
{
  return mode == SWAT3_SIM_MP_TEAM_DEATHMATCH || swat3_mp_is_swat4_mode(mode);
}

#define SWAT3_MP_FLAG_LIFE_SUPPORT  0x01u
#define SWAT3_MP_FLAG_ASSUMABLE_AI  0x02u
#define SWAT3_MP_FLAG_MATCH_OVER    0x04u
#define SWAT3_MP_FLAG_CAREER_10     0x08u

#define SWAT3_MP_MAX_MODELS         16
#define SWAT3_CUSTOM_CHAT_CAT_MIN   20
#define SWAT3_CUSTOM_CHAT_CAT_MAX   24
#define SWAT3_CUSTOM_CHAT_CATS      5
#define SWAT3_CUSTOM_CHAT_SLOTS     9
#define SWAT3_MP_MAX_EVACS          8
#define SWAT3_MP_EVAC_TICKS         600u /* 20 s @ 30 Hz */
#define SWAT3_MP_RESPAWN_TICKS      90u  /*  3 s @ 30 Hz */

enum swat3_chat_target {
  SWAT3_CHAT_TO_TEAM = 1,
  SWAT3_CHAT_TO_TEAM2 = 2,
  SWAT3_CHAT_TO_OBSERVERS = 3,
  SWAT3_CHAT_TO_ALL = 4
};

struct swat3_mp_slot_state {
  int16_t score;
  uint8_t good_kills;
  uint8_t bad_kills;
  uint8_t deaths;
  uint8_t evacs;
  uint8_t team;          /* 0 = Good Guy / Element, 1 = Bad Guy */
  uint8_t model_idx;     /* index into mp_cat->models[] */
  uint8_t lives_left;    /* LMS remaining lives (0 = eliminated) */
  uint8_t respawn_ticks; /* ticks until respawn (DM/TDM/LMS) */
  uint16_t alive_sec;    /* seconds survived in LMS */
};

struct swat3_mp_evac_timer {
  uint8_t npc_idx;
  uint8_t owner_slot;
  uint16_t ticks_left; /* 0 = unused, 1..SWAT3_MP_EVAC_TICKS = active */
};

#define SWAT3_MP_MAX_BOMBS 5
#define SWAT4_MP_DEFAULT_TIME_LIMIT_S 900u
#define SWAT4_MP_VIP_HOLD_TICKS 3600u
#define SWAT4_MP_BOMB_DEFUSE_TICKS 150u
#define SWAT4_MP_ARREST_DEDUCT_S 30u

enum swat4_mp_vip_state {
  SWAT4_MP_VIP_FREE = 0,
  SWAT4_MP_VIP_CAPTURED = 1,
  SWAT4_MP_VIP_EXEC_READY = 2,
  SWAT4_MP_VIP_ESCAPED = 3,
  SWAT4_MP_VIP_KILLED = 4
};

struct swat4_mp_obj_state {
  uint8_t winner_team, vip_slot, vip_state, case_carrier;
  uint16_t vip_hold_ticks, arrest_deduct_s;
  uint8_t nbombs, bombs_defused, bomb_defused_mask, bomb_tick_mask;
  uint16_t bomb_defuse_ticks[SWAT3_MP_MAX_BOMBS];
  uint16_t pad1;
  struct swat3_vec3 bomb_pos[SWAT3_MP_MAX_BOMBS];
  struct swat3_vec3 goal_pos, case_pos;
  struct swat3_vec3 case_home_pos;
  uint32_t pad2;
};

struct swat3_mp_state {
  uint8_t gamemode;      /* enum swat3_sim_mp_mode */
  uint8_t flags;         /* SWAT3_MP_FLAG_* */
  uint8_t max_lives;     /* LMS configurable respawns */
  uint8_t winner_slot;   /* winning player slot (0..9) or 0xff if none */
  int16_t max_score;     /* DM/TDM score limit (0 = unlimited) */
  uint16_t time_limit_s; /* match timer seconds (0 = unlimited) */
  int16_t team_score[2]; /* TDM Good/Bad team points */
  uint16_t match_sec;    /* elapsed match seconds */
  uint8_t match_subtick; /* 0..29 sub-second tick counter */
  uint8_t career_node;   /* current node index in 10-Man Career graph */
  uint8_t active_slots;  /* 0 = inactive/SP, 2..10 = configured MP slots */
  uint8_t pad[3];
  struct swat3_mp_slot_state slots[10];
  struct swat3_mp_evac_timer evacs[SWAT3_MP_MAX_EVACS];
  struct swat4_mp_obj_state obj;
};

_Static_assert(sizeof(struct swat3_mp_slot_state) == 12u, "mp slot state must be 12 bytes");
_Static_assert(sizeof(struct swat3_mp_evac_timer) == 4u, "mp evac timer must be 4 bytes");
_Static_assert(sizeof(struct swat4_mp_obj_state) == 124u && _Alignof(struct swat4_mp_obj_state) == 4u,
               "unexpected MP objective layout");
_Static_assert(sizeof(struct swat3_mp_state) == 296u, "mp state must be 296 bytes");

struct swat3_mp_model_def {
  char id[24];
  char friendly_name[48];
  char armor_class[24];
  float speed_mult;
  uint8_t goodguy;
};

struct swat3_custom_chat_entry {
  char menu_text[24];
  char chat_text[128];
  char audio_file[32];
  uint8_t send_to;
  uint8_t valid;
};

struct swat3_mp_catalog {
  struct swat3_mp_model_def models[SWAT3_MP_MAX_MODELS];
  size_t nmodels;
  struct swat3_custom_chat_entry chat[SWAT3_CUSTOM_CHAT_CATS][SWAT3_CUSTOM_CHAT_SLOTS];
  struct swat3_campaign career_graph;
  int has_career_graph;
  /* Presentation-only recent custom chat feed (outside snapshots & replay). */
  char chat_feed[6][160];
  uint64_t chat_feed_tick[6];
  size_t nchat_feed;
};

struct swat3_mp_catalog *swat3_mp_catalog_load(struct swat3_vfs *vfs,
                                                const struct swat3_text_catalog *text);
void swat3_mp_catalog_free(struct swat3_mp_catalog *cat);

const struct swat3_mp_model_def *swat3_mp_model_get(const struct swat3_mp_catalog *cat,
                                                    size_t idx);
int swat3_mp_model_find(const struct swat3_mp_catalog *cat, const char *id);

int swat3_mp_custom_chat_category(enum swat3_sim_mp_mode gamemode, int is_lead);
const struct swat3_custom_chat_entry *swat3_mp_custom_chat_get(
    const struct swat3_mp_catalog *cat, int category, int slot_1based);
int swat3_mp_custom_chat_set(struct swat3_mp_catalog *cat, int category, int slot_1based,
                             const char *menu_text, const char *chat_text,
                             const char *audio_file, uint8_t send_to);
int swat3_mp_custom_chat_save(const struct swat3_mp_catalog *cat, const char *path);
int swat3_mp_trigger_custom_chat(struct swat3_sim *sim, int sender_slot,
                                 int category, int slot_1based);

size_t swat3_mp_career_start_node(const struct swat3_mp_catalog *cat);
int swat3_mp_career_step_node(const struct swat3_mp_catalog *cat, size_t node_idx,
                              int success, size_t *out_next_node, int *out_outcome);
int swat3_mp_career_scenario_index(const struct swat3_sim *sim, size_t node_idx);

int swat3_mp_is_adversarial(const struct swat3_sim *sim);
int swat3_mp_slot_restrained(const struct swat3_sim *sim, int slot);
int swat3_mp_npc_slot(const struct swat3_sim *sim, int npc_idx);
float swat3_mp_slot_speed_mult(const struct swat3_sim *sim, int slot);
int swat3_mp_apply_slot_model(struct swat3_sim *sim, int slot, uint8_t model_idx);

int swat3_mp_configure(struct swat3_sim *sim, enum swat3_sim_mp_mode gamemode,
                       int max_players, int16_t max_score, uint16_t time_limit_s,
                       uint8_t max_lives, uint8_t flags);
void swat3_mp_on_damage(struct swat3_sim *sim, int shooter_slot, int target_slot,
                        int target_npc_idx, int dmg);
void swat3_mp_on_incap(struct swat3_sim *sim, int shooter_slot, int target_slot,
                       int target_npc_idx);
void swat3_mp_on_restrain(struct swat3_sim *sim, int owner_slot, int npc_idx);
int swat3_mp_on_arrest_slot(struct swat3_sim *sim, int arrester_slot, int target_slot);
int swat3_mp_on_use(struct swat3_sim *sim, int actor_slot, int just_pressed);
int swat3_mp_on_use_tick(struct swat3_sim *sim, int actor_slot);
void swat3_mp_step_tick(struct swat3_sim *sim);

int swat3_mp_assume_ai_slot(const struct swat3_sim *sim, int current_slot);
int swat3_mp_element_leader_slot(const struct swat3_sim *sim, uint8_t team);
void swat3_mp_rank_slots(const struct swat3_sim *sim, int out_order[10], size_t *out_count);
void swat3_mp_sanitize(struct swat3_mp_state *mp);

#endif
