/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ballistics: data-driven AmmoDefs/AmmoVsBody/AmmoVsMaterials, 21-zone armor &
 * injury model (Classes armor tables + config.dat), penetration, decals, breaching.
 * Pure pose + deterministic sim->rng_state only (never reads Aim Assist, D-003). */
#ifndef SWAT3_SIM_BALLISTICS_H
#define SWAT3_SIM_BALLISTICS_H

#include <stddef.h>
#include <stdint.h>

#include "fmt/fmt.h"

struct swat3_sim;
struct swat3_vfs;
struct swat3_weapon;

#define SWAT3_MAX_AMMO_TYPES  96
#define SWAT3_BODY_ZONE_COUNT 21
#define SWAT3_MAT_COUNT       12
#define SWAT3_MAX_ARMOR_TYPES 32
#define SWAT3_MAX_DECALS      128

enum swat3_body_zone {
  SWAT3_ZONE_HEAD = 0,
  SWAT3_ZONE_NECK,
  SWAT3_ZONE_CHEST,
  SWAT3_ZONE_ABDOMEN,
  SWAT3_ZONE_PELVIS,
  SWAT3_ZONE_R_SHOULDER,
  SWAT3_ZONE_R_ELBOW,
  SWAT3_ZONE_R_FOREARM,
  SWAT3_ZONE_R_HAND,
  SWAT3_ZONE_L_SHOULDER,
  SWAT3_ZONE_L_ELBOW,
  SWAT3_ZONE_L_FOREARM,
  SWAT3_ZONE_L_HAND,
  SWAT3_ZONE_R_THIGH,
  SWAT3_ZONE_R_KNEE,
  SWAT3_ZONE_R_SHIN,
  SWAT3_ZONE_R_FOOT,
  SWAT3_ZONE_L_THIGH,
  SWAT3_ZONE_L_KNEE,
  SWAT3_ZONE_L_SHIN,
  SWAT3_ZONE_L_FOOT
};

enum swat3_mat_class {
  SWAT3_MAT_DEFAULT = 0,
  SWAT3_MAT_LIQUID,
  SWAT3_MAT_MUD,
  SWAT3_MAT_GRAVEL,
  SWAT3_MAT_PLASTER,
  SWAT3_MAT_CARPET,
  SWAT3_MAT_GLASS,
  SWAT3_MAT_WOOD,
  SWAT3_MAT_CREAKY_WOOD,
  SWAT3_MAT_BRICK,
  SWAT3_MAT_SHEET_METAL,
  SWAT3_MAT_STEEL
};

/* Explicitly-aligned 12-byte POD state included per actor in snapshots. */
struct swat3_injury_state {
  uint32_t wounded_zones; /* bitmask of 21 body zones */
  uint16_t skill_loss;    /* accumulated skill_pct loss */
  uint8_t  armor_id;      /* index in ballistics.armors[] */
  uint8_t  leg_injury;    /* 0..100 movement speed penalty */
  uint8_t  arm_injury;    /* 0..100 recoil / AI cooldown penalty */
  uint8_t  gas_ticks;     /* remaining CS gas cough/suppression ticks */
  uint8_t  last_hit_zone; /* 0..20 */
  uint8_t  incap_lethal;  /* 0=ok, 1=incapacitated, 2=killed */
};

struct swat3_ammo_body_cell {
  uint16_t health_pct; /* uint16_t required: Tier One 50cal reaches 200 */
  uint16_t skill_pct;
  uint8_t  wound_size; /* 0=ltl, 1=small, 2=large */
  uint8_t  pad[3];
};

struct swat3_ammo_mat_cell {
  uint16_t density_pct;
  uint8_t  pad[2];
  char     entry_decal[32];
  char     exit_decal[32];
};

struct swat3_ammo_def {
  char     key[48];
  char     name_key[64];
  float    point_blank_mul;
  int      ap_pct;
  int      less_lethal;
  int      breaching;
  int      buckshot;
  float    muzzle_fps;
  float    sound_vol;
  int      has_body;
  int      has_mat;
  struct swat3_ammo_body_cell body[SWAT3_BODY_ZONE_COUNT];
  struct swat3_ammo_mat_cell  mat[SWAT3_MAT_COUNT];
};

struct swat3_armor_zone {
  uint8_t armor_pct;
  char    ltl_entry[32];
  char    ltl_exit[32];
  char    small_entry[32];
  char    small_exit[32];
  char    large_entry[32];
  char    large_exit[32];
};

struct swat3_armor_def {
  char key[32];
  struct swat3_armor_zone zones[SWAT3_BODY_ZONE_COUNT];
};

struct swat3_ballistics_config {
  float max_door_breach_dist;
  float c2_apply_time;
  float toolkit_time;
  float gas_affect_range;
  float gas_delay_ms;
  float flashbang_affect_range;
  float flashbang_delay_ms;
  float throw_distance;
  float blow_open_door;
  float shoot_open_door;
  float gas_damage;
  /* PAR-G3 / PAR-D6 AI & difficulty parameters from config.dat */
  float fire_delay_mult[3];
  float suspect_fire_delay[3];
  float suspect_react_range_short;
  float suspect_react_range_med;
  float can_escape_now_sec;
  float stress_delay_ms;
  float not_seen_delay_ms;
  float seen_delay_ms;
  float warn_delay_ms;
  float state_change_delay_ms;
  float restraint_wait_ms;
  float wait_for_evac_ms;
  float warning_drop_delay_ms;
  float firing_blind_range;
  float max_view_range;
  float warning_strength;
  float officer_presence_strength;
  int8_t easy_officer_stress_mod, easy_officer_mark_mod;
  int8_t hard_officer_stress_mod, hard_officer_mark_mod;
  int8_t easy_suspect_agg_mod, easy_suspect_stress_mod, easy_suspect_mark_mod;
  int8_t hard_suspect_agg_mod, hard_suspect_stress_mod, hard_suspect_mark_mod;
  int8_t easy_civilian_agg_mod, easy_civilian_stress_mod;
  int8_t hard_civilian_agg_mod, hard_civilian_stress_mod;
};

struct swat3_roster_catalog;

struct swat3_ballistics_catalog {
  uint64_t               signature;
  uint64_t               overlay_signature;
  struct swat3_ammo_def  ammo[SWAT3_MAX_AMMO_TYPES];
  size_t                 nammo;
  struct swat3_armor_def armors[SWAT3_MAX_ARMOR_TYPES];
  size_t                 narmors;
  size_t                 base_narmors;
  struct swat3_ballistics_config cfg;
  int                    armor_swt;
  int                    armor_default;
};

/* Presentation-only decal record on sim (excluded from snapshots/replay). */
struct swat3_decal {
  uint8_t active;
  uint8_t is_exit;
  uint8_t mat;
  uint8_t pad;
  int16_t door_idx; /* -1 for world surfaces, >= 0 for door-local decals */
  struct swat3_vec3 pos;
  struct swat3_vec3 normal;
  char sprite[32];
};

int swat3_ballistics_load(struct swat3_ballistics_catalog *cat, struct swat3_vfs *vfs);
void swat3_ballistics_rewind_mission(struct swat3_ballistics_catalog *cat);
int swat3_ballistics_load_mission_armor(struct swat3_ballistics_catalog *cat,
                                        struct swat3_vfs *vfs,
                                        const char *map_name,
                                        const char *cls_key,
                                        int allow_loose);
int swat3_ballistics_stage_mission_armors(const struct swat3_ballistics_catalog *base_cat,
                                          const struct swat3_roster_catalog *roster,
                                          struct swat3_vfs *vfs,
                                          const char *map_name,
                                          int allow_loose,
                                          struct swat3_armor_def *out_armors,
                                          size_t out_cap,
                                          size_t *out_narmors,
                                          uint64_t *out_overlay_sig);
void swat3_ballistics_commit_mission_armors(struct swat3_ballistics_catalog *cat,
                                            const struct swat3_armor_def *armors,
                                            size_t narmors,
                                            uint64_t overlay_sig);
int swat3_ballistics_find_ammo(const struct swat3_ballistics_catalog *cat, const char *key);
int swat3_ballistics_find_armor(const struct swat3_ballistics_catalog *cat, const char *key);
/* Upsert a custom or expansion ammo definition and refresh cat->signature. */
int swat3_ballistics_add_ammo(struct swat3_ballistics_catalog *cat,
                              const struct swat3_ammo_def *def);

enum swat3_mat_class swat3_ballistics_classify_texture(const char *tex_name,
                                                       float *out_default_thickness);
enum swat3_body_zone swat3_ballistics_hit_zone(float hit_y, float foot_y,
                                               float top_h, float lat_right);
int swat3_ballistics_armor_damage(const struct swat3_ammo_def *ammo,
                                  const struct swat3_armor_def *armor,
                                  enum swat3_body_zone zone,
                                  float dist, float energy_scale,
                                  int *out_eff_armor, int *out_skill_pct);

void swat3_ballistics_push_decal(struct swat3_sim *sim, const char *sprite,
                                 enum swat3_mat_class mat, int is_exit,
                                 struct swat3_vec3 pos, struct swat3_vec3 normal);
void swat3_ballistics_push_door_decal(struct swat3_sim *sim, int door_idx,
                                      const char *sprite, enum swat3_mat_class mat,
                                      int is_exit, struct swat3_vec3 world_pos,
                                      struct swat3_vec3 world_normal);

void swat3_ballistics_apply_hit(struct swat3_sim *sim, int shooter_npc_idx,
                                int target_npc_idx, int ammo_idx,
                                enum swat3_body_zone zone, float dist,
                                float energy_scale, struct swat3_vec3 hit_pos,
                                struct swat3_vec3 normal);

#define SWAT3_TRACE_BLOCK_FACES 16u

struct swat3_trace_query {
  double origin[3], inverse[3], tolerance[3];
  int active;
};

void swat3_ballistics_prepare_scene(struct swat3_sim *sim);
void swat3_ballistics_query_ray(const struct swat3_sim *sim,
                                struct swat3_vec3 origin,
                                struct swat3_vec3 delta,
                                float max_t,
                                struct swat3_trace_query *out);
int swat3_ballistics_block_hit(const struct swat3_sim *sim,
                               uint32_t block_idx,
                               const struct swat3_trace_query *q,
                               double min_t, double max_t, float extra_pad);
int swat3_ballistics_block_column(const struct swat3_sim *sim,
                                  uint32_t block_idx,
                                  float x, float z, float min_y, float max_y,
                                  float pad_xz, float pad_y);
void swat3_ballistics_fire(struct swat3_sim *sim, int shooter_npc_idx,
                           struct swat3_vec3 eye, float yaw_rad, float pitch_rad,
                           const struct swat3_weapon *gun, int ammo_slot,
                           float *out_first_block_dist);

#endif
