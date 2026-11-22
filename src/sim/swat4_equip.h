/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat4_equip: SWAT 4 / Stetchkov equipment parser, ammo registration & Leadership scoring. */
#ifndef SWAT3_SIM_SWAT4_EQUIP_H
#define SWAT3_SIM_SWAT4_EQUIP_H

#include "fmt/swat4_ini.h"
#include "sim/sim.h"

#include <stddef.h>
#include <stdint.h>

enum swat4_equip_category {
  SWAT4_EQ_PRIMARY = 0,
  SWAT4_EQ_SECONDARY = 1,
  SWAT4_EQ_TACTICAL = 2,
  SWAT4_EQ_PROTECTIVE = 3
};

enum swat4_fire_mode_bits {
  SWAT4_FM_SINGLE       = 1u << 0,
  SWAT4_FM_BURST        = 1u << 1,
  SWAT4_FM_AUTO         = 1u << 2,
  SWAT4_FM_SINGLE_TASER = 1u << 3,
  SWAT4_FM_DOUBLE_TASER = 1u << 4
};

struct swat4_equip_def {
  char class_name[64];
  char friendly_name[96];
  char ammo_options[4][64];
  uint8_t nammo_options;
  uint16_t mag_size;
  float range_in;
  float muzzle_velocity;
  uint8_t has_flashlight;
  float zoomed_fov;
  uint8_t fire_modes;
  float recoil_mag;
  float standing_aim_err;
  float damage;
  float ai_stun_sec;
  float player_stun_sec;
  float morale_mod;
  uint8_t nprobes;
  enum swat4_equip_category category;
  uint8_t is_less_lethal;
  uint8_t is_expansion;
  uint8_t player_selectable;
};

struct swat4_equip_catalog {
  struct swat4_equip_def *defs;
  size_t count, cap;
};

struct swat4_leadership_breakdown {
  int32_t bonus_complete;
  int32_t bonus_suspects;
  int32_t bonus_no_suspect_neut;
  int32_t bonus_no_civ_injured;
  int32_t bonus_no_officers_down;
  int32_t bonus_player_uninjured;
  int32_t bonus_report_toc;
  int32_t bonus_secure_weapons;
  int32_t penalty_evac_downed;
  int32_t penalty_hostage_incap;
  int32_t penalty_hostage_killed;
  int32_t penalty_officer_incap;
  int32_t penalty_officer_injured;
  int32_t penalty_unauth_deadly;
  int32_t penalty_unauth_force;
  int32_t unincap_arrested;
  int32_t incap_arrested;
  int32_t killed_suspects;
  int32_t unauth_force;
  int32_t unauth_deadly_force;
  int32_t unreported_chars;
  int32_t unsecured_weapons;
  int32_t total_score;
  int32_t required_score;
  int32_t passed_difficulty;
};

int swat4_equip_load(const char *install_root, struct swat4_equip_catalog *out);
void swat4_equip_free(struct swat4_equip_catalog *eq);
const struct swat4_equip_def *swat4_equip_find(const struct swat4_equip_catalog *eq,
                                               const char *class_name);

int swat4_equip_register_sim(const struct swat4_equip_catalog *eq, struct swat3_sim *sim);

void swat4_equip_apply_bandolier(struct swat3_kit *kit,
                                 const struct swat3_weapon_catalog *weapons,
                                 int enable);

int swat4_difficulty_required_score(enum swat4_difficulty diff);

void swat4_score_evaluate(const struct swat3_sim *sim,
                          const struct swat4_catalog *cat,
                          enum swat4_difficulty diff,
                          int mission_complete,
                          struct swat4_leadership_breakdown *out);

#endif
