/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ui: SWAT 3 Shell menus (Main, Briefing, Armory, Multiplayer, Options,
 * Debrief), Tactical HUD + Element Command Menu, and menus-only touch (D-004). */
#ifndef SWAT3_UI_H
#define SWAT3_UI_H

#include <stdint.h>

#include "core/settings.h"
#include "net/net.h"
#include "render/raster3d.h"
#include "sim/sim.h"

const char *swat3_ui_component(void);

enum swat3_ui_screen {
  SWAT3_UI_MAIN_MENU = 0,
  SWAT3_UI_MISSION_SELECT,
  SWAT3_UI_ARMORY,
  SWAT3_UI_IN_GAME,
  SWAT3_UI_DEBRIEF,
  SWAT3_UI_MULTIPLAYER,
  SWAT3_UI_OPTIONS,
  SWAT3_UI_ROSTER,
  SWAT3_UI_EDIT_OFFICER,
  SWAT3_UI_CONFIRM_DEL_OFFICER,
  SWAT3_UI_MOVIE_UNAVAILABLE,
  SWAT3_UI_QUIT_REQUESTED
};

struct swat3_ui_btn {
  int id;
  int x, y, w, h;
  char label[112];
};

struct swat3_ui {
  enum swat3_ui_screen screen;
  int selected_idx;
  int local_slot; /* 0 = Element Lead / Host; 1..9 = Co-op Officer slot */
  struct swat3_net *net;
  size_t mission_cursor;
  int briefing_scroll, briefing_scroll_max;
  swat3_weapon_id chosen_primary, chosen_sidearm;
  enum swat3_roe_mode chosen_roe;
  int cmd_menu_open;
  int cmd_selected;
  int career_stage;
  int career_total_score;
  enum swat3_ui_screen movie_return;
  char movie_name[96];
  char mp_ip[64];
  uint16_t mp_port;
  char mp_status[192];
  char radio_caption[512]; /* Spoken asset text; presentation-only lifetime. */
  int last_w, last_h;
  int nbtns;
  enum swat3_ui_screen btns_screen;
  struct swat3_ui_btn btns[16];
  enum swat3_ui_screen roster_return;
  int roster_slot; /* 0..4: Lead, Red 1, Red 2, Blue 1, Blue 2 */
  int edit_officer_id;
  int edit_field;  /* 0 = last, 1 = first, 2 = nick */
  int edit_years;
  int edit_race_idx;
  uint8_t edit_can_combine;
  char edit_first[21];
  char edit_last[21];
  char edit_nick[33];
  /* Render history only; never enters sim state or lockstep inputs. */
  uint64_t anim_tick;
  uint64_t anim_command_generation;
  size_t anim_mission;
  int anim_valid;
  struct {
    struct swat3_vec3 pos;
    int moving, kind, cuff_consumed, last_state;
    uint64_t started, cuff_started;
    int previous_kind;
    uint64_t previous_started;
    unsigned death_bones;
    struct swat3_bone_pose death_pose[SWAT3_MAX_BONES];
  } anim[SWAT3_MAX_NPCS];
};

void swat3_ui_init(struct swat3_ui *ui);
/* Honest continuation while native movie decoding is unavailable. */
void swat3_ui_movie_unavailable(struct swat3_ui *ui, const char *name,
                                enum swat3_ui_screen return_to);
void swat3_ui_set_net(struct swat3_ui *ui, struct swat3_net *net);
/* Returns whether UI consumes the button; actions stay in lockstep input. */
int swat3_ui_pad_nav(struct swat3_ui *ui, struct swat3_sim *sim,
                    struct swat3_settings *settings, int button, uint32_t *actions);
int swat3_ui_in_shell(const struct swat3_ui *ui);

/* Menus-only touch/pointer click handler (D-004: returns 0 in IN_GAME). */
int swat3_ui_pointer_tap(struct swat3_ui *ui, struct swat3_sim *sim,
                         struct swat3_settings *settings,
                         float norm_x, float norm_y);

/* Keyboard navigation: in IN_GAME, returns SWAT3_ACT_EXT_* bitmask to queue
 * into the deterministic lockstep input stream (never mutates sim directly!). */
uint32_t swat3_ui_key_nav(struct swat3_ui *ui, struct swat3_sim *sim,
                          struct swat3_settings *settings, int scancode);

/* Appends layout-resolved UTF-8 text (e.g. from SDL_TEXTINPUT) into the active
 * SWAT3_UI_EDIT_OFFICER field as single-byte Windows-1252, preserving user case.
 * Returns 1 when SWAT3_UI_EDIT_OFFICER consumes the input, 0 otherwise. */
int swat3_ui_text_input(struct swat3_ui *ui, const char *utf8_text);

void swat3_ui_render(struct swat3_ui *ui, const struct swat3_sim *sim,
                     const struct swat3_settings *settings,
                     struct swat3_canvas *canvas,
                     struct swat3_tex_cache *tc);

#endif
