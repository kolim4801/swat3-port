/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tactical_hud: clean-room 5-role UI*.dat parser (55 Buttons, 64 Indicators,
 * 625 Menu rows) and role/mode tactical HUD evaluator (PAR-M4b, PAR-H8). */
#ifndef SWAT3_SIM_TACTICAL_HUD_H
#define SWAT3_SIM_TACTICAL_HUD_H

#include <stddef.h>
#include <stdint.h>

#include "sim/sim.h"

struct swat3_player;
struct swat3_settings;
struct swat3_vfs;

enum swat3_hud_role {
  SWAT3_HUD_ROLE_OFFICER_LEAD = 0,
  SWAT3_HUD_ROLE_OFFICER      = 1,
  SWAT3_HUD_ROLE_DM           = 2,
  SWAT3_HUD_ROLE_DM_LEAD      = 3,
  SWAT3_HUD_ROLE_DM_OFFICER   = 4,
  SWAT3_HUD_ROLE_COUNT        = 5
};

enum swat3_hud_anchor_pos {
  SWAT3_HUD_POS_TOP_CENTER    = 0,
  SWAT3_HUD_POS_TOP_RIGHT     = 1,
  SWAT3_HUD_POS_RIGHT_CENTER  = 2,
  SWAT3_HUD_POS_BOTTOM_RIGHT  = 3,
  SWAT3_HUD_POS_BOTTOM_CENTER = 4,
  SWAT3_HUD_POS_BOTTOM_LEFT   = 5,
  SWAT3_HUD_POS_LEFT_CENTER   = 6,
  SWAT3_HUD_POS_TOP_LEFT      = 7,
  SWAT3_HUD_POS_CENTER        = 8,
  SWAT3_HUD_POS_FULL_SCREEN   = 9
};

enum {
  SWAT3_HUD_MAX_BUTTONS = 16,
  SWAT3_HUD_MAX_INDICATORS = 20,
  SWAT3_HUD_MAX_MENU_ROWS = 256
};

struct swat3_hud_button_def {
  char name[24];
  char item[24];
  int16_t x_off, y_off;
  uint8_t btn_type; /* 0 = generic gun, 1 = specific item, 2 = generic ammo */
};

struct swat3_hud_indicator_def {
  char name[24];
  char sprite[32];
  uint8_t num_sprites;
  uint8_t pos; /* enum swat3_hud_anchor_pos */
  int16_t x_off, y_off;
  uint8_t frames;
  uint8_t tenth_sec;
  uint8_t repeat_frames;
  char text_key[24];
  uint8_t font_style;
  char sound[24];
  uint8_t repeat_sound;
};

struct swat3_hud_menu_row {
  uint16_t menu_id;
  uint8_t button;
  uint16_t next_menu;
  char text_key[32];
  char noun[24];
  char verb[24];
  char cue_case[24];
  char cur_cmd[24];
  char sent_cmd[24];
  uint8_t team_sel;
  uint8_t mode_mask; /* 1=stealth, 2=dynamic, 3=either */
  uint8_t target;
  uint8_t location;
  uint8_t sent_to;
  uint8_t has_mpo;
  uint8_t mpo;
};

struct swat3_hud_role_table {
  struct swat3_hud_button_def buttons[SWAT3_HUD_MAX_BUTTONS];
  size_t nbuttons;
  struct swat3_hud_indicator_def indicators[SWAT3_HUD_MAX_INDICATORS];
  size_t nindicators;
  struct swat3_hud_menu_row menu[SWAT3_HUD_MAX_MENU_ROWS];
  size_t nmenu;
  uint8_t loaded;
};

struct swat3_tactical_hud_catalog {
  struct swat3_hud_role_table roles[SWAT3_HUD_ROLE_COUNT];
  size_t total_buttons;
  size_t total_indicators;
  size_t total_menu_rows;
};

struct swat3_hud_button_state {
  uint8_t available;
  uint8_t active;
  int32_t count;
  uint32_t action;
  char sprite_path[64];
  char label[48];
};

struct swat3_hud_indicator_state {
  uint8_t visible;
  uint8_t frame;
  uint8_t font_style;
  uint8_t active_sound;
  int x, y;
  char sprite_path[64];
  char text[64];
  char sound[24];
};

const char *swat3_hud_role_filename(enum swat3_hud_role role);
const char *swat3_hud_role_name(enum swat3_hud_role role);
enum swat3_hud_role swat3_hud_resolve_role(int local_slot, int match_mode, int force_subordinate);

int swat3_tactical_hud_load(struct swat3_tactical_hud_catalog *cat, struct swat3_vfs *vfs);
void swat3_tactical_hud_init(struct swat3_tactical_hud_catalog *cat);

const struct swat3_hud_role_table *swat3_hud_role_get(const struct swat3_tactical_hud_catalog *cat,
                                                       enum swat3_hud_role role);
const struct swat3_hud_indicator_def *swat3_hud_find_indicator(const struct swat3_hud_role_table *rt,
                                                                const char *name);
const struct swat3_hud_button_def *swat3_hud_find_button(const struct swat3_hud_role_table *rt,
                                                          const char *name);

void swat3_hud_anchor_xy(uint8_t pos, int16_t x_off, int16_t y_off,
                         int canvas_w, int canvas_h, int elem_w, int elem_h,
                         int *out_x, int *out_y);

void swat3_hud_eval_button(const struct swat3_sim *sim, const struct swat3_player *local,
                           const struct swat3_hud_button_def *btn,
                           struct swat3_hud_button_state *out);

void swat3_hud_eval_indicator(const struct swat3_sim *sim, const struct swat3_player *local,
                              const struct swat3_hud_indicator_def *ind,
                              int canvas_w, int canvas_h, int elem_w, int elem_h,
                              int has_use_target, int target_kind,
                              int chat_open, int cmd_open,
                              struct swat3_hud_indicator_state *out);

void swat3_hud_format_role_hints(const struct swat3_sim *sim,
                                 const struct swat3_settings *settings,
                                 enum swat3_hud_role role,
                                 int flashlight_on,
                                 char *top_hdr, size_t top_cap,
                                 char *menu_hint, size_t menu_cap,
                                 char *bot_hint, size_t bot_cap);

enum swat3_hud_target_kind {
  SWAT3_HUD_TGT_NONE = 0,
  SWAT3_HUD_TGT_ARMED_SUSPECT = 1,
  SWAT3_HUD_TGT_UNARMED_SUSPECT = 2,
  SWAT3_HUD_TGT_HOSTAGE = 3,
  SWAT3_HUD_TGT_CIVILIAN = 4,
  SWAT3_HUD_TGT_OFFICER = 5,
  SWAT3_HUD_TGT_CHILD = 6
};

struct swat3_hud_menu_ctx {
  enum swat3_hud_role role;
  uint16_t menu_id;
  uint8_t selected_team;  /* 0=Red, 1=Blue, 2=Element */
  uint8_t roe_mode;       /* SWAT3_ROE_STEALTH or SWAT3_ROE_DYNAMIC */
  uint8_t target_kind;    /* enum swat3_hud_target_kind (0..6) */
  uint8_t is_exterior;
  uint8_t is_multiplayer;
  uint8_t door_nearby;
  uint8_t door_locked;
  uint8_t has_optiwand;
  uint8_t has_toolkit;
  uint8_t has_device;
  uint8_t team_stacked;
  char active_order[24];
};

void swat3_hud_menu_build_ctx(const struct swat3_sim *sim,
                              enum swat3_hud_role role,
                              uint16_t menu_id,
                              uint8_t selected_team,
                              int is_multiplayer,
                              struct swat3_hud_menu_ctx *out);

size_t swat3_hud_menu_resolve(const struct swat3_hud_role_table *rt,
                              const struct swat3_hud_menu_ctx *ctx,
                              const struct swat3_hud_menu_row *out_slots[9]);

int swat3_hud_menu_format_cue(const struct swat3_hud_menu_row *row,
                              uint8_t selected_team,
                              uint8_t roe_mode,
                              char *out_cue,
                              size_t cap);

enum swat3_tac_order swat3_hud_sent_cmd_to_order(const char *sent_cmd);
enum swat3_sub_response swat3_hud_sent_cmd_to_sub_response(const char *sent_cmd);
const char *swat3_tac_order_to_officer_cur_cmd(enum swat3_tac_order order);
uint32_t swat3_hud_menu_row_legacy_action(const struct swat3_hud_menu_row *row);

#endif
