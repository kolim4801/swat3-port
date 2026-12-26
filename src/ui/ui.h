/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ui: SWAT 3 Shell menus (Main, Briefing, Armory, Multiplayer, Options,
 * Debrief), Tactical HUD + Element Command Menu, and menus-only touch (D-004). */
#ifndef SWAT3_UI_H
#define SWAT3_UI_H

#include <stdint.h>

#include "core/settings.h"
#include "fmt/swat4_ukx.h"
#include "net/net.h"
#include "render/raster3d.h"
#include "sim/sim.h"
#include "sim/tactical_hud.h"
#include "ui/career.h"
#include "ui/console.h"
#include "vfs/mods.h"

struct swat3_ui;
struct swat3_gpu_world;
void swat3_ui_prewarm_mission(struct swat3_ui *ui, const struct swat3_sim *sim,
                               struct swat3_tex_cache *tc, struct swat3_gpu_world *gpu_world);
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
  SWAT3_UI_QUIT_REQUESTED,
  SWAT3_UI_KEY_BINDINGS,
  SWAT3_UI_MISSION_MENU,
  SWAT3_UI_PAD_BINDINGS,
  SWAT3_UI_CONFIRM_RESTART,
  SWAT3_UI_LOADING_MISSION,
  SWAT3_UI_MODS,
  SWAT3_UI_JOIN_ADDRESS,
  SWAT3_UI_HOST_SETUP,
  SWAT3_UI_HOST_PORT,
  SWAT3_UI_MOVIE_PLAYING,
  SWAT3_UI_EDUCATION,
  SWAT3_UI_CREDITS
};

struct swat3_ui_btn {
  int id;
  int x, y, w, h;
  char label[112];
};

enum swat3_ui_coop_action {
  SWAT3_UI_COOP_STAY = 0,
  SWAT3_UI_COOP_ADVANCE,
  SWAT3_UI_COOP_RETRY
};

struct swat3_ui {
  uint64_t hud_cache_sig, hud_nonempty_bands;
  int hud_cache_valid, hud_band_mask_valid;
  float look_preview_yaw, look_preview_pitch;
  enum swat3_ui_screen screen;
  int selected_idx;
  int local_slot; /* 0 = Element Lead / Host; 1..9 = Co-op Officer slot */
  int helmetcam_mode; /* 0 off, 1 single, 2 grid, 3/4 overwatch */
  int helmetcam_officer; /* 0..3 */
  struct swat3_settings options_draft;
  int options_editing;
  enum swat3_ui_screen options_return;
  int options_save_requested;
  uint8_t options_tab; /* 0 = Display & Controls, 1 = Audio & Gameplay */
  uint8_t keymap_cat;  /* 0 = All, 1 = Move, 2 = Weapons, 3 = Misc */
  int key_page;
  int key_capture; /* Binding ID plus one while waiting for a key. */
  char options_error[80];
  struct swat3_mods *mods;
  struct swat3_mod_order mod_draft;
  size_t mod_page;
  enum swat3_ui_screen mod_return;
  char mod_status[96];
  int mod_apply_requested;
  uint8_t mod_launch_requested;
  int mod_focus_row;
  struct swat3_net *net;
  size_t mission_cursor;
  int entry_cursor;
  int scenario_cursor; /* 0 = Standard Mission, >=1 = scenario_defs[cursor - 1] */
  uint32_t launch_seed;
  int launch_failed;
  int defer_deployment;
  enum swat3_ui_screen deployment_return;
  int briefing_scroll, briefing_scroll_max;
  int briefing_tab;
  const char *quick_mission_status;
  swat3_weapon_id chosen_primary, chosen_sidearm;
  int chosen_chemlites;
  enum swat3_roe_mode chosen_roe;
  int cmd_menu_open;
  int cmd_selected;
  uint16_t cmd_menu_id;
  uint8_t cmd_menu_team;
  uint8_t cmd_pending_valid;
  struct swat3_hud_menu_row cmd_pending_row;
  uint8_t hud_match_mode;        /* 0=Co-op/SP, 1=Deathmatch, 2=Team DM */
  uint8_t hud_force_subordinate; /* Override to Officer role hints when local_slot == 0 */
  uint8_t weapon_tray_open;      /* Center tactical weapon/item tray overlay */
  struct swat3_console console;  /* POD runtime console (+~) & -PRTSCN flag */
  int career_active;
  struct swat3_career career;
  enum swat3_ui_screen movie_return;
  char movie_name[96];
  char movie_queue[4][64];
  int movie_queue_len, movie_queue_idx;
  uint8_t movie_pending_open, movie_skip_requested;
  const uint32_t *movie_rgba;
  unsigned movie_w, movie_h;
  int educ_cursor, educ_scroll, educ_scroll_max;
  int credits_scroll;
  char mp_join_address[SWAT3_NET_ENDPOINT_TEXT];
  char mp_port_text[6];
  uint16_t mp_port;
  int mp_host_players;
  unsigned mp_input_buffer;
  char mp_last_ip[SWAT3_NET_IPV4_TEXT];
  uint16_t mp_last_port;
  char mp_status[192];
  uint8_t mp_gamemode;      /* enum swat3_mp_gamemode (0..4) */
  uint8_t mp_model_idx;     /* selected MP model/armor class index */
  uint8_t mp_team;          /* 0 = Good Guys, 1 = Bad Guys */
  uint8_t mp_life_support;  /* LMS Life Support option */
  uint8_t mp_assumable_ai;  /* Co-op Assumable AI option */
  uint8_t mp_career_10;     /* 10-Man Career flow toggle */
  uint8_t mp_max_lives;     /* LMS respawns */
  int16_t mp_max_score;     /* DM/TDM score limit (0 = unlimited) */
  uint16_t mp_time_limit_s; /* match timer limit in seconds (0 = unlimited) */
  uint8_t scoreboard_open;  /* Tab scoreboard overlay toggle */
  uint8_t mp_observing;     /* Observing alive player */
  uint8_t mp_observe_slot;  /* Target slot while observing */
  uint8_t mp_observe_team;  /* 0 = Team A (0..4), 1 = Team B (5..9) in 10p */
  uint8_t mp_observe_dual;  /* 1 = show secondary entry-team PiP viewport */
  enum swat3_ui_coop_action coop_action;
  char radio_caption[512]; /* Spoken asset text; presentation-only lifetime. */
  int last_w, last_h;
  int nbtns;
  enum swat3_ui_screen btns_screen;
  struct swat3_ui_btn btns[24];
  uint8_t armory_has_bg;
  enum swat3_ui_screen roster_return;
  int preparing_squad;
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
    int fast_moving, last_health, cls_idx;
    uint64_t started, cuff_started, hit_ev_tick;
    int previous_kind;
    uint64_t previous_started;
    uint64_t clip_started, prev_clip_started, upper_started;
    char clip_name[40];
    char prev_clip_name[40];
    char upper_clip_name[40];
    uint8_t clip_loop, prev_clip_loop, comply_done, s4_move_dir;
    uint8_t move_hold, dir_hold, death_was_crouched, death_was_complying, death_hit_dir;
    float vel_x, vel_z;
    struct swat3_vec3 vis_pos;
    float vis_yaw;
    uint8_t vis_valid;
    uint64_t reload_started, fire_started;
    float stride_dist, last_step_d;
    struct swat4_ukx_pose_blend s4_blend;
    struct swat3_gsm skinned;
    struct swat3_vec3 *mirror_vertices;
    float mirror_scale;
    unsigned death_bones;
    struct swat3_bone_pose death_pose[SWAT3_MAX_BONES];
  } anim[SWAT3_MAX_NPCS];
  uint64_t lead_anim_started;
  int lead_last_state;
  uint8_t lead_death_was_crouched, lead_death_was_complying, lead_death_hit_dir;
  struct swat4_ukx_pose_blend lead_s4_blend;
  /* Sub-tick render interpolation snapshot captured before each sim step. */
  struct swat3_render_interp {
    uint8_t valid;
    size_t mission;
    uint64_t scene_generation;
    uint64_t capture_tick;
    struct swat3_vec3 player_pos;
    float player_yaw, player_pitch, player_lean, player_walk_phase, player_recoil;
    uint8_t player_crouched;
    struct {
      uint8_t active, crouched;
      struct swat3_vec3 pos;
      float yaw_rad, pitch_rad, lean, recoil;
    } npcs[SWAT3_MAX_NPCS];
    uint32_t ndoors;
    float door_open_deg[SWAT3_MAX_DOORS];
  } interp;
  uint8_t death_cam_active;
  uint8_t death_cam_was_crouched;
  uint8_t death_cam_hit_dir;
  uint8_t death_cam_killer_valid;
  uint64_t death_cam_start_tick;
  float death_cam_start_yaw;
  struct swat3_vec3 death_cam_killer_pos;
  struct swat4_ukx_pose_blend death_cam_s4_blend;
};

void swat3_ui_init(struct swat3_ui *ui);
void swat3_ui_set_look_preview(struct swat3_ui *ui, float yaw_delta, float pitch_delta);
void swat3_ui_sync_interp_look(struct swat3_ui *ui, float yaw_delta, float pitch_delta);
enum swat3_hud_role swat3_ui_active_hud_role(const struct swat3_ui *ui, const struct swat3_sim *sim);
void swat3_ui_set_hud_mode(struct swat3_ui *ui, int match_mode, int force_subordinate);
void swat3_ui_open_mods(struct swat3_ui *ui, enum swat3_ui_screen return_to);
int swat3_ui_consume_mod_apply(struct swat3_ui *ui);
void swat3_ui_finish_mod_apply(struct swat3_ui *ui, const char *error);
const struct swat3_settings *swat3_ui_pending_options(const struct swat3_ui *ui);
void swat3_ui_finish_options(struct swat3_ui *ui, const char *error);
int swat3_ui_load_career(struct swat3_ui *ui, struct swat3_sim *sim, const char *path);
void swat3_ui_show_debrief(struct swat3_ui *ui, const struct swat3_sim *sim);
/* The app presents the loading screen before calling finish_deployment. */
void swat3_ui_finish_deployment(struct swat3_ui *ui, struct swat3_sim *sim);
const char *swat3_ui_loading_cue(const struct swat3_ui *ui, const struct swat3_sim *sim,
                                 const char **map);
/* Honest continuation while native movie decoding is unavailable. */
void swat3_ui_movie_unavailable(struct swat3_ui *ui, const char *name,
                                enum swat3_ui_screen return_to);
void swat3_ui_queue_movie(struct swat3_ui *ui, const char *name,
                          enum swat3_ui_screen return_to);
void swat3_ui_queue_movie_pair(struct swat3_ui *ui, const char *first,
                               const char *second,
                               enum swat3_ui_screen return_to);
void swat3_ui_set_movie_frame(struct swat3_ui *ui, const uint32_t *rgba,
                              unsigned w, unsigned h);
void swat3_ui_advance_movie(struct swat3_ui *ui);
void swat3_ui_open_education(struct swat3_ui *ui);
void swat3_ui_open_credits(struct swat3_ui *ui);
size_t swat3_ui_education_count(void);
const char *swat3_ui_education_title(size_t idx);
const char *swat3_ui_education_text_key(size_t idx);
const char *swat3_ui_education_movie(size_t idx);
void swat3_ui_set_net(struct swat3_ui *ui, struct swat3_net *net);
void swat3_ui_note_join(struct swat3_ui *ui, const char *ip, uint16_t port);
void swat3_ui_return_to_lobby(struct swat3_ui *ui, const char *notice);
int swat3_ui_poll_lan(struct swat3_ui *ui, uint16_t udp_port, uint32_t now_ms);
/* Returns whether UI consumes the button; actions stay in lockstep input. */
int swat3_ui_pad_nav(struct swat3_ui *ui, struct swat3_sim *sim,
                    struct swat3_settings *settings, int button, uint32_t *actions);
int swat3_ui_in_shell(const struct swat3_ui *ui);
void swat3_ui_cycle_helmetcam_mode(struct swat3_ui *ui, const struct swat3_sim *sim);
void swat3_ui_helmetcam_secondary(struct swat3_ui *ui, struct swat3_sim *sim);
int swat3_ui_sniper_viewport_active(const struct swat3_ui *ui, const struct swat3_sim *sim);
/* True for the mission menu and settings opened from it. */
int swat3_ui_in_mission_menu(const struct swat3_ui *ui);

/* Menus-only touch/pointer click handler (D-004: returns 0 in IN_GAME). */
int swat3_ui_pointer_tap(struct swat3_ui *ui, struct swat3_sim *sim,
                         struct swat3_settings *settings,
                         float norm_x, float norm_y);

/* Keyboard navigation: in IN_GAME, returns SWAT3_ACT_EXT_* bitmask to queue
 * into the deterministic lockstep input stream (never mutates sim directly!). */
uint32_t swat3_ui_key_nav(struct swat3_ui *ui, struct swat3_sim *sim,
                          struct swat3_settings *settings, int scancode);
int swat3_ui_consume_menu_cmd(struct swat3_ui *ui, struct swat3_sim *sim);
int swat3_ui_key_up(struct swat3_ui *ui, const struct swat3_settings *settings,
                    int scancode);
int swat3_ui_consume_screenshot(struct swat3_ui *ui, char *out_name, size_t cap);

int swat3_ui_accepts_text(const struct swat3_ui *ui);
/* Handle layout-resolved SDL text for officer names, direct join and host ports.
 * Returns 1 when the active screen consumes the input. */
int swat3_ui_text_input(struct swat3_ui *ui, const char *utf8_text);

void swat3_ui_render(struct swat3_ui *ui, const struct swat3_sim *sim,
                     const struct swat3_settings *settings,
                     struct swat3_canvas *canvas,
                     struct swat3_tex_cache *tc);

void swat3_ui_game_camera(const struct swat3_ui *ui, const struct swat3_sim *sim,
                          struct swat3_camera *camera);

struct swat3_scene_sprite_state;
/* Capture render-only previous-tick pose/door snapshot immediately before sim step. */
void swat3_ui_capture_interp_prev(struct swat3_ui *ui, const struct swat3_sim *sim);
/* Composite the 3D canvas, including any enabled GPU dynamic pass, before
 * drawing the HUD at output resolution. A failed flush disables the 3D
 * canvas's GPU dynamic pass for subsequent frames. */
void swat3_ui_render_world(struct swat3_ui *ui, const struct swat3_sim *sim,
                          const struct swat3_settings *settings,
                          struct swat3_canvas *output, struct swat3_canvas *world,
                          struct swat3_tex_cache *tc,
                          const struct swat3_scene_sprite_state *sprite_states);
void swat3_ui_render_world_interp(struct swat3_ui *ui, const struct swat3_sim *sim,
                                 const struct swat3_settings *settings,
                                 struct swat3_canvas *output, struct swat3_canvas *world,
                                 struct swat3_tex_cache *tc,
                                 const struct swat3_scene_sprite_state *sprite_states,
                                 double alpha);

#endif
