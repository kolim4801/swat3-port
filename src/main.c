/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat3port engine entry point — full playable C11 SWAT 3: Tactical GOTY port. */
#define _POSIX_C_SOURCE 200809L
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#include <SDL2/SDL.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#define strcasecmp _stricmp
#define CLOCK_THREAD_CPUTIME_ID 0
#define CLOCK_PROCESS_CPUTIME_ID 1
#else
#include <strings.h>
#include <sys/resource.h>
#endif
#include <time.h>

#include "core/core.h"
#include "core/log.h"
#include "core/lsan.h"
#include "core/loop.h"
#include "core/movie.h"
#include "core/replay.h"
#include "core/settings.h"
#include "input/input.h"
#include "net/net.h"
#include "net/coop_snapshot.h"
#include "platform/platform.h"
#include "render/gpu_world.h"
#include "render/raster3d.h"
#include "render/render.h"
#include "sa/audio.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "vfs/vfs.h"
#include "vfs/mods.h"

struct app_profile {
  uint64_t frequency, started;
  uint64_t sim_calls, sim_cpu, max_sim_cpu;
  uint64_t drawn, presented, dropped, draw_wall, max_draw_wall, present_wall;
  uint64_t last_game_present, last_game_tick, game_scene;
  uint64_t game_intervals, game_interval_time, max_game_interval, skipped_game_ticks;
  uint64_t last_game_cpu, game_cpu_ns, game_cpu_interval_time;
};

struct app {
  struct swat3_settings st;
  char preferences_path[SWAT3_SETTINGS_PATH_SIZE];
  struct swat3_renderer *ren;
  struct swat3_scene scene;

  int has_game;
  const char *gamedata_dir;
  const char *swat4_dir;
  const char *career_prelude;
  const char *const *pack_paths;
  size_t pack_count;
  struct swat3_vfs *vfs;
  struct swat3_mods mods;
  struct swat3_sim sim;
  struct swat3_ui ui;
  struct swat3_canvas canvas;
  struct swat3_canvas world_canvas;
  const char *screenshot_path;
  struct swat3_gpu_world *gpu_world;
  struct swat3_tex_cache tc;
  struct swat3_net *net;
  struct swat3_audio *audio;
  struct swat3_movie *movie;
  uint64_t movie_next_ms;
  int dirty;
  int loading_scene;
  enum swat3_ui_screen drawn_screen;
  uint64_t drawn_tick, drawn_scene;

  uint32_t pending_key_actions, pending_pad_actions;
  int pending_key_melee, pending_pad_melee;
  int prev_sniper_fire;
  const char *start_mission;
  const char *start_scenario;
  int start_entry;
  uint32_t start_seed;
  const char *script;
  int start_flashlight;
  swat3_weapon_id start_wpn;

  int replay;
  unsigned fps_cap;
  uint64_t frame_deadline, look_time;
  float stick_preview_x, stick_preview_y;
  struct swat3_replay replay_hash;
  uint64_t replay_hashed;
  int last_rel_mouse;
  struct app_profile profile;
};

static int video_driver_is_headless(const char *vdrv)
{
  int found = 0;
  while (vdrv && *vdrv) {
    const char *end = strchr(vdrv, ',');
    const char *token_end = end ? end : vdrv + strlen(vdrv);
    while (vdrv < token_end && isspace((unsigned char)*vdrv))
      vdrv++;
    while (token_end > vdrv && isspace((unsigned char)token_end[-1]))
      token_end--;
    size_t len = (size_t)(token_end - vdrv);
    if (len) {
      if (!((len == 5 && !strncmp(vdrv, "dummy", len)) ||
            (len == 9 && !strncmp(vdrv, "offscreen", len))))
        return 0;
      found = 1;
    }
    vdrv = end ? end + 1 : NULL;
  }
  return found;
}

static void replay_key(int scancode, int down)
{
  SDL_Event e;
  SDL_zero(e);
  e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
  e.key.keysym.scancode = (SDL_Scancode)scancode;
  swat3_input_sdl_event(NULL, &e);
}

static void replay_mouse(int dx, int dy)
{
  SDL_Event e;
  SDL_zero(e);
  e.type = SDL_MOUSEMOTION;
  e.motion.xrel = dx;
  e.motion.yrel = dy;
  swat3_input_sdl_event(NULL, &e);
}

static void replay_pad_button(int button, int down)
{
  SDL_Event e;
  SDL_zero(e);
  e.type = down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
  e.cbutton.which = SWAT3_INPUT_SYNTHETIC_CONTROLLER;
  e.cbutton.button = (Uint8)button;
  swat3_input_sdl_event(NULL, &e);
}

static void replay_pad_axis(int axis, int value)
{
  SDL_Event e;
  SDL_zero(e);
  e.type = SDL_CONTROLLERAXISMOTION;
  e.caxis.which = SWAT3_INPUT_SYNTHETIC_CONTROLLER;
  e.caxis.axis = (Uint8)axis;
  e.caxis.value = (Sint16)value;
  swat3_input_sdl_event(NULL, &e);
}

static void replay_script(uint64_t t)
{
  switch (t % 6) {
  case 1:
    replay_key(SDL_SCANCODE_W, 1);
    replay_key(SDL_SCANCODE_Q, 1);
    replay_pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1000);
    replay_mouse(2, 3);
    break;
  case 2:
    replay_pad_axis(SDL_CONTROLLER_AXIS_LEFTX, 9000);
    replay_pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 12000);
    replay_pad_axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 1000);
    break;
  case 3:
    replay_mouse(-1, 2);
    replay_pad_button(SDL_CONTROLLER_BUTTON_DPAD_UP, 1);
    replay_pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000);
    break;
  case 4:
    replay_key(SDL_SCANCODE_W, 0);
    replay_pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 0);
    replay_mouse(5, -5);
    break;
  case 5:
    replay_pad_button(SDL_CONTROLLER_BUTTON_DPAD_UP, 0);
    replay_pad_axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 22000);
    replay_mouse(0, 1);
    break;
  default:
    replay_key(SDL_SCANCODE_Q, 0);
    replay_pad_axis(SDL_CONTROLLER_AXIS_LEFTX, -6000);
    replay_mouse(-3, 0);
    break;
  }
  float tgt[2] = { 0.02f * (float)(t % 5) - 0.04f,
                   0.01f * (float)(t % 3) - 0.02f };
  swat3_input_set_assist_target(tgt);
}

static void sync_text_input(const struct app *a)
{
  SDL_bool want = (a->has_game && swat3_ui_accepts_text(&a->ui))
                ? SDL_TRUE : SDL_FALSE;
  if (SDL_IsTextInputActive() != want) {
    if (want)
      SDL_StartTextInput();
    else
      SDL_StopTextInput();
  }
}

static void apply_pending_options(struct app *a)
{
  const struct swat3_settings *draft = swat3_ui_pending_options(&a->ui);
  if (!draft)
    return;
  if (!a->preferences_path[0]) {
    swat3_ui_finish_options(&a->ui, "Preferences folder is unavailable");
    return;
  }

  SDL_Window *window = swat3_platform_window();
  const int changed_video = draft->fullscreen != a->st.fullscreen;
  const Uint32 next_mode = draft->fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0;
  const Uint32 previous_mode = a->st.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0;
  if (changed_video && SDL_SetWindowFullscreen(window, next_mode) != 0) {
    swat3_log(SWAT3_LOG_WARN, "settings", "display change: %s", SDL_GetError());
    swat3_ui_finish_options(&a->ui, "Could not change fullscreen mode");
    return;
  }
  if (swat3_settings_save_preferences(draft, a->preferences_path) != 0) {
    swat3_log(SWAT3_LOG_WARN, "settings", "could not save %s", a->preferences_path);
    if (changed_video && SDL_SetWindowFullscreen(window, previous_mode) != 0) {
      swat3_log(SWAT3_LOG_WARN, "settings", "display rollback: %s", SDL_GetError());
      a->st.fullscreen = !!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
      swat3_ui_finish_options(&a->ui, "Save failed and the display could not be restored");
      return;
    }
    swat3_ui_finish_options(&a->ui, "Could not save preferences. Retry or discard changes.");
    return;
  }
  a->st = *draft;
  swat3_sim_set_difficulty(&a->sim, a->st.difficulty);
  swat3_audio_set_volumes(a->audio, a->st.sound_volume, a->st.music_volume, a->st.dialog_volume);
  swat3_ui_finish_options(&a->ui, NULL);
}

static int mount_base_game(struct app *a, const char *root, const char *const *packs, size_t count);

static void apply_pending_mods(struct app *a)
{
  if (!swat3_ui_consume_mod_apply(&a->ui))
    return;
  if (!a->has_game || !a->gamedata_dir || !a->gamedata_dir[0]) {
    swat3_ui_finish_mod_apply(&a->ui, "Saved. Restart to apply.");
    return;
  }
  const struct swat3_quick_mission quick_mission = a->sim.quick_mission;
  swat3_audio_destroy(a->audio);
  a->audio = NULL;
  swat3_tex_cache_free(&a->tc);
  swat3_sim_shutdown(&a->sim);
  swat3_vfs_destroy(a->vfs);
  a->vfs = NULL;

  int ok = (mount_base_game(a, a->gamedata_dir, a->pack_paths, a->pack_count) == 0);
  if (ok) {
    swat3_mods_mount(&a->mods, a->vfs, a->gamedata_dir);
    ok = (swat3_sim_init(&a->sim, a->vfs) == 0);
  }
  if (!ok) {
    swat3_log(SWAT3_LOG_WARN, "mods", "applied mods failed to load; restoring base data");
    a->mods.active.count = 0;
    swat3_sim_shutdown(&a->sim);
    swat3_vfs_destroy(a->vfs);
    a->vfs = NULL;
    ok = (mount_base_game(a, a->gamedata_dir, a->pack_paths, a->pack_count) == 0 &&
          swat3_sim_init(&a->sim, a->vfs) == 0);
    if (ok) {
      swat3_sim_set_difficulty(&a->sim, a->st.difficulty);
      swat3_sim_set_quick_mission(&a->sim, &quick_mission);
    }
    if (ok && a->swat4_dir && a->swat4_dir[0])
      (void)swat3_sim_mount_swat4(&a->sim, a->swat4_dir);
    if (ok && a->career_prelude && a->career_prelude[0])
      (void)swat3_sim_prepend_campaign(&a->sim, a->career_prelude);
    if (ok) {
      swat3_tex_cache_init(&a->tc, a->vfs);
      if (a->swat4_dir && a->swat4_dir[0])
        swat3_tex_cache_set_swat4(&a->tc, a->swat4_dir);
      a->audio = swat3_audio_create(a->vfs);
      if (a->swat4_dir && a->swat4_dir[0])
        (void)swat3_audio_mount_swat4(a->audio, a->swat4_dir);
      if (a->profile.frequency)
        swat3_audio_enable_callback_stats(a->audio);
      swat3_audio_set_volumes(a->audio, a->st.sound_volume, a->st.music_volume, a->st.dialog_volume);
      (void)swat3_audio_open(a->audio);
      a->sim.sound_sink = swat3_audio_event;
      a->sim.sound_ctx = a->audio;
      a->sim.scene_sink = swat3_audio_scene_event;
      a->sim.scene_ready = swat3_audio_scene_ready;
      a->sim.scene_ctx = a->audio;
    }
    swat3_ui_finish_mod_apply(&a->ui, "Saved mods failed to load; kept base assets.");
    return;
  }

  if (a->swat4_dir && a->swat4_dir[0])
    (void)swat3_sim_mount_swat4(&a->sim, a->swat4_dir);
  swat3_sim_set_difficulty(&a->sim, a->st.difficulty);
  swat3_sim_set_quick_mission(&a->sim, &quick_mission);
  if (a->career_prelude && a->career_prelude[0])
    (void)swat3_sim_prepend_campaign(&a->sim, a->career_prelude);
  swat3_tex_cache_init(&a->tc, a->vfs);
  if (a->swat4_dir && a->swat4_dir[0])
    swat3_tex_cache_set_swat4(&a->tc, a->swat4_dir);
  a->audio = swat3_audio_create(a->vfs);
  if (a->swat4_dir && a->swat4_dir[0])
    (void)swat3_audio_mount_swat4(a->audio, a->swat4_dir);
  if (a->profile.frequency)
    swat3_audio_enable_callback_stats(a->audio);
  swat3_audio_set_volumes(a->audio, a->st.sound_volume, a->st.music_volume, a->st.dialog_volume);
  (void)swat3_audio_open(a->audio);
  a->sim.sound_sink = swat3_audio_event;
  a->sim.sound_ctx = a->audio;
  a->sim.scene_sink = swat3_audio_scene_event;
  a->sim.scene_ready = swat3_audio_scene_ready;
  a->sim.scene_ctx = a->audio;
  swat3_ui_finish_mod_apply(&a->ui, NULL);
}

static int app_audio_playing(const struct app *a)
{
  return a->ui.screen == SWAT3_UI_IN_GAME || swat3_ui_in_mission_menu(&a->ui);
}

static int app_network_active(const struct app *a)
{
  return a->net && swat3_net_mode(a->net) != SWAT3_NET_OFF;
}

static void on_sdl_event(void *ctx, const void *sdl_ev)
{
  struct app *a = ctx;
  const SDL_Event *e = sdl_ev;
  if (e->type == SDL_WINDOWEVENT &&
      (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST || e->window.event == SDL_WINDOWEVENT_FOCUS_GAINED)) {
    swat3_input_sdl_event(NULL, sdl_ev);
    if (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
      a->pending_key_actions = a->pending_pad_actions = 0;
      a->pending_key_melee = a->pending_pad_melee = 0;
    }
    a->dirty = 1;
    return;
  }
  if (!a->has_game || (!swat3_input_has_focus() && e->type != SDL_WINDOWEVENT)) {
    swat3_input_sdl_event(NULL, sdl_ev);
    return;
  }

  if (e->type == SDL_CONTROLLERDEVICEREMOVED &&
      swat3_input_accepts_controller(e->cdevice.which)) {
    a->pending_pad_actions = 0;
    a->pending_pad_melee = 0;
  }

  int shell = swat3_ui_in_shell(&a->ui);
  enum swat3_ui_screen before = a->ui.screen;
  int selected = a->ui.selected_idx;
  int consumed = shell;
  int activate = 0;

  if (e->type == SDL_KEYDOWN) {
    const int was_console = a->ui.console.open;
    if (a->ui.screen == SWAT3_UI_IN_GAME && !was_console && !e->key.repeat) {
      if (e->key.keysym.scancode == SDL_SCANCODE_PAGEUP)
        swat3_ui_cycle_helmetcam_mode(&a->ui, &a->sim);
      else if (e->key.keysym.scancode == SDL_SCANCODE_PAGEDOWN)
        swat3_ui_helmetcam_secondary(&a->ui, &a->sim);
    }
    if (was_console || e->key.keysym.scancode == SDL_SCANCODE_GRAVE)
      consumed = 1;
    if (!e->key.repeat ||
        (swat3_ui_accepts_text(&a->ui) &&
         (e->key.keysym.scancode == SDL_SCANCODE_BACKSPACE ||
          e->key.keysym.scancode == SDL_SCANCODE_DELETE))) {
      uint32_t actions =
          swat3_ui_key_nav(&a->ui, &a->sim, &a->st, (int)e->key.keysym.scancode);
      a->pending_key_actions |= actions;
      if (actions == SWAT3_ACT_EXT_MELEE)
        a->pending_key_melee = 1;
      if (a->ui.console.open)
        consumed = 1;
      activate = e->key.keysym.scancode == SDL_SCANCODE_RETURN && !a->ui.console.open;
      a->dirty = 1;
    }
  } else if (e->type == SDL_KEYUP) {
    if (swat3_ui_key_up(&a->ui, &a->st, (int)e->key.keysym.scancode))
      a->dirty = 1;
  } else if (e->type == SDL_TEXTINPUT) {
    if (swat3_ui_text_input(&a->ui, e->text.text)) {
      consumed = 1;
      a->dirty = 1;
    }
  } else if (e->type == SDL_CONTROLLERBUTTONDOWN) {
    if (!swat3_input_accepts_controller(e->cbutton.which))
      return;
    uint32_t actions = 0;
    consumed = swat3_ui_pad_nav(&a->ui, &a->sim, &a->st, e->cbutton.button, &actions);
    a->pending_pad_actions |= actions;
    if (actions == SWAT3_ACT_EXT_MELEE)
      a->pending_pad_melee = 1;
    activate = e->cbutton.button == SDL_CONTROLLER_BUTTON_A ||
               e->cbutton.button == SDL_CONTROLLER_BUTTON_START;
    a->dirty = 1;
  } else if (e->type == SDL_FINGERDOWN) {
    /* D-004: menus-only touch */
    activate = swat3_ui_pointer_tap(&a->ui, &a->sim, &a->st, e->tfinger.x, e->tfinger.y);
    a->dirty |= activate;
  } else if (e->type == SDL_MOUSEBUTTONDOWN && e->button.button == SDL_BUTTON_LEFT &&
             e->button.which != SDL_TOUCH_MOUSEID) {
    int w = 0, h = 0;
    SDL_GetWindowSize(swat3_platform_window(), &w, &h);
    if (shell && w > 0 && h > 0) {
      float nx = (float)e->button.x / (float)w;
      float ny = (float)e->button.y / (float)h;
      activate = swat3_ui_pointer_tap(&a->ui, &a->sim, &a->st, nx, ny);
      a->dirty |= activate;
    }
  } else if (e->type == SDL_WINDOWEVENT) {
    a->dirty = 1;
  }
  if (!consumed || e->type == SDL_CONTROLLERDEVICEADDED ||
      e->type == SDL_CONTROLLERDEVICEREMOVED || e->type == SDL_KEYUP ||
      e->type == SDL_CONTROLLERBUTTONUP || e->type == SDL_MOUSEBUTTONUP)
    swat3_input_sdl_event(NULL, sdl_ev);
  apply_pending_options(a);
  apply_pending_mods(a);
  if (swat3_ui_in_mission_menu(&a->ui) && !app_network_active(a))
    swat3_audio_set_paused(a->audio, 1);
  if (shell && (activate || before != a->ui.screen || selected != a->ui.selected_idx)) {
    const int use_s4_menu = a->sim.swat4_cat != NULL && a->tc.swat4_root[0] != '\0' &&
        (a->ui.screen != SWAT3_UI_DEBRIEF || (a->sim.swat4.flags & SWAT4_SIM_ACTIVE) != 0u);
    swat3_audio_set_shell_swat4(a->audio, use_s4_menu);
    swat3_audio_menu(a->audio, activate || before != a->ui.screen);
  }
  if (shell != swat3_ui_in_shell(&a->ui)) {
    swat3_input_clear();
    a->pending_key_actions = a->pending_pad_actions = 0;
    a->pending_key_melee = a->pending_pad_melee = 0;
  }
  swat3_input_set_settings(&a->st);
  sync_text_input(a);
  if (a->ui.screen == SWAT3_UI_QUIT_REQUESTED) {
    SDL_Event qe;
    SDL_zero(qe);
    qe.type = SDL_QUIT;
    SDL_PushEvent(&qe);
  }
}

static void apply_walkthrough_script(struct app *a, uint64_t t,
                                     struct swat3_input_state *in)
{
  if (!a->script || !*a->script)
    return;
  if (strstr(a->script, "porch")) {
    if (t == 1) {
      a->sim.player.pos.x = -84.0f;
      a->sim.player.pos.y = 0.0f;
      a->sim.player.pos.z = -436.0f;
      a->sim.player.yaw_rad = 1.57f;
      a->sim.player.pitch_rad = 0.02f;
      if (a->sim.nnpcs >= 2) {
        a->sim.npcs[0].pos = (struct swat3_vec3){ -116.0f, 0.0f, -366.0f };
        a->sim.npcs[0].yaw_rad = 0.35f;
        a->sim.npcs[1].pos = (struct swat3_vec3){ -50.0f, 0.0f, -368.0f };
        a->sim.npcs[1].yaw_rad = 2.75f;
      }
      swat3_sim_issue_command(&a->sim, SWAT3_CMD_OPEN_CLEAR);
    }
    swat3_sim_issue_command(&a->sim, SWAT3_CMD_COVER_HOLD);
  } else if (strstr(a->script, "interior")) {
    if (t == 1) {
      swat3_sim_use_interact(&a->sim);
      a->sim.player.flashlight_on = 1;
      swat3_sim_issue_command(&a->sim, SWAT3_CMD_BANG_CLEAR);
    }
    if (t >= 8 && t <= 42)
      in->move_y = 1.0f;
    if (t == 34)
      a->sim.player.yaw_rad -= 0.48f;
    if (t == 41)
      in->actions |= SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
  } else if (strstr(a->script, "arrest")) {
    if (t == 1) {
      swat3_sim_use_interact(&a->sim);
      a->sim.player.flashlight_on = 1;
    }
    if (t >= 8 && t <= 36)
      in->move_y = 1.0f;
    if (t == 38) {
      a->sim.player.yaw_rad -= 0.45f;
      a->sim.player.pitch_rad = -0.08f;
      float fx = cosf(a->sim.player.yaw_rad), fz = sinf(a->sim.player.yaw_rad);
      float rx = fz, rz = -fx;
      for (size_t i = 0; i < a->sim.nnpcs; i++) {
        if (a->sim.npcs[i].role == SWAT3_ROLE_SUSPECT) {
          a->sim.npcs[i].pos.x = a->sim.player.pos.x + fx * 92.0f - rx * 10.0f;
          a->sim.npcs[i].pos.y = a->sim.player.pos.y;
          a->sim.npcs[i].pos.z = a->sim.player.pos.z + fz * 92.0f - rz * 10.0f;
          a->sim.npcs[i].yaw_rad = a->sim.player.yaw_rad + 3.1415926f;
          break;
        }
      }
      if (a->sim.nnpcs >= 1 && a->sim.npcs[0].role == SWAT3_ROLE_OFFICER) {
        a->sim.npcs[0].pos.x = a->sim.player.pos.x + fx * 106.0f + rx * 28.0f;
        a->sim.npcs[0].pos.y = a->sim.player.pos.y;
        a->sim.npcs[0].pos.z = a->sim.player.pos.z + fz * 106.0f + rz * 28.0f;
        a->sim.npcs[0].yaw_rad = a->sim.player.yaw_rad + 2.4f;
      }
      swat3_sim_deploy_flashbang(&a->sim);
      swat3_sim_shout_compliance(&a->sim);
      swat3_sim_issue_command(&a->sim, SWAT3_CMD_COVER_HOLD);
    }
  } else if (strstr(a->script, "debrief")) {
    if (t == 2) {
      for (size_t i = 0; i < a->sim.nnpcs; i++) {
        if (a->sim.npcs[i].role != SWAT3_ROLE_OFFICER)
          a->sim.npcs[i].state = SWAT3_NPC_CUFFED;
      }
      a->sim.score.toc_reports = 4;
      a->sim.score.evidence_secured = 2;
      a->sim.score.evidence_total = 2;
      swat3_sim_compute_score(&a->sim);
      a->ui.screen = SWAT3_UI_DEBRIEF;
    }
  }
}

#ifdef _WIN32
static uint64_t cpu_clock_ns(int clock)
#else
static uint64_t cpu_clock_ns(clockid_t clock)
#endif
{
#ifdef _WIN32
  FILETIME creation, exit_time, kernel, user;
  HANDLE handle = clock == CLOCK_THREAD_CPUTIME_ID ? GetCurrentThread() : GetCurrentProcess();
  BOOL ok = clock == CLOCK_THREAD_CPUTIME_ID
      ? GetThreadTimes(handle, &creation, &exit_time, &kernel, &user)
      : GetProcessTimes(handle, &creation, &exit_time, &kernel, &user);
  if (!ok)
    return 0;
  return ((((uint64_t)kernel.dwHighDateTime << 32) | kernel.dwLowDateTime) +
          (((uint64_t)user.dwHighDateTime << 32) | user.dwLowDateTime)) * 100u;
#else
  struct timespec now;
  if (clock_gettime(clock, &now) != 0)
    return 0;
  return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
#endif
}

static int coop_mission_over(const struct swat3_sim *sim)
{
  if (swat3_mp_is_adversarial(sim))
    return (sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER) != 0u;
  return sim->score.mission_complete || sim->score.mission_failed || sim->player.health <= 0;
}

static void show_coop_mission(struct app *a)
{
  a->ui.screen = SWAT3_UI_IN_GAME;
  a->ui.mission_cursor = a->sim.current_mission;
  a->ui.entry_cursor = a->sim.selected_entry;
  a->ui.launch_seed = a->sim.spawn_seed;
  a->ui.launch_failed = 0;
  a->ui.cmd_menu_open = 0;
  a->ui.cmd_selected = 0;
  a->ui.radio_caption[0] = 0;
  a->ui.anim_valid = 0;
  a->profile.last_game_present = 0;
  a->pending_key_actions = a->pending_pad_actions = 0;
  a->pending_key_melee = a->pending_pad_melee = 0;
  swat3_input_clear();
  a->dirty = 1;
}

static void redeploy_coop_host(struct app *a)
{
  const enum swat3_ui_coop_action action = a->ui.coop_action;
  a->ui.coop_action = SWAT3_UI_COOP_STAY;
  const uint64_t previous_scene = a->sim.scene_generation;
  const struct swat3_mp_state prev_mp = a->sim.mp;
  unsigned int prev_humans = 1u;
  unsigned int slot = 1u;
  for (size_t i = 0; i < a->sim.nnpcs; i++) {
    const struct swat3_npc *o = &a->sim.npcs[i];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER)
      continue;
    if (slot < sizeof prev_humans * 8u && o->human_controlled)
      prev_humans |= 1u << slot;
    slot++;
  }
  size_t career_next_node = prev_mp.career_node;
  const size_t next = a->sim.current_mission + 1;
  int result = -1;
  if (action == SWAT3_UI_COOP_RETRY) {
    result = swat3_sim_restart_mission(&a->sim, 0);
  } else if (action == SWAT3_UI_COOP_ADVANCE && (prev_mp.flags & SWAT3_MP_FLAG_CAREER_10)) {
    int outcome = 0;
    if (swat3_mp_career_step_node(a->sim.mp_cat, prev_mp.career_node,
                                  a->sim.score.mission_complete,
                                  &career_next_node, &outcome) == 0 && outcome == 0) {
      int sc_idx = swat3_mp_career_scenario_index(&a->sim, career_next_node);
      if (sc_idx >= 0 && (size_t)sc_idx < a->sim.nscenario_defs)
        result = swat3_sim_load_scenario(&a->sim, a->sim.scenario_defs[sc_idx].vpath, 0, 0);
    }
  } else if (action == SWAT3_UI_COOP_ADVANCE && next < swat3_sim_career_count(&a->sim)) {
    result = swat3_sim_load_mission_ex(&a->sim, a->sim.missions[next].map_name, 0, 0);
  }

  if (result == 0) {
    swat3_ui_prewarm_mission(&a->ui, &a->sim, &a->tc, a->gpu_world);
    swat3_audio_prewarm_mission(a->audio, &a->sim, app_audio_playing(a));
  }
  if (result != 0 && a->sim.scene_generation == previous_scene) {
    a->ui.launch_failed = 1;
    a->dirty = 1;
    return;
  }
  if (result == 0 && prev_mp.active_slots > 0u) {
    if (swat3_sim_prepare_mp_slots(&a->sim, (int)prev_mp.active_slots) != 0)
      result = -1;
    slot = 1u;
    for (size_t i = 0; result == 0 && i < a->sim.nnpcs; i++) {
      struct swat3_npc *o = &a->sim.npcs[i];
      if (!o->active || o->role != SWAT3_ROLE_OFFICER)
        continue;
      if (slot < sizeof prev_humans * 8u && (prev_humans & (1u << slot)))
        o->human_controlled = 1;
      slot++;
    }
    if (result == 0 && swat3_mp_configure(&a->sim, (enum swat3_sim_mp_mode)prev_mp.gamemode,
                           (int)prev_mp.active_slots, prev_mp.max_score,
                           prev_mp.time_limit_s, prev_mp.max_lives,
                           (uint8_t)(prev_mp.flags & ~SWAT3_MP_FLAG_MATCH_OVER)) != 0)
      result = -1;
    if (result == 0) {
      a->sim.mp.career_node = (uint8_t)career_next_node;
      (void)swat3_mp_apply_slot_model(&a->sim, 0, prev_mp.slots[0].model_idx);
    }
  } else if (result == 0 && swat3_net_host_capacity(a->net) == SWAT3_NET_MAX_PLAYERS &&
             swat3_sim_prepare_ten_player_coop(&a->sim) != 0) {
    result = -1;
  }
  if (result != 0) {
    swat3_ui_return_to_lobby(&a->ui, "Could not deploy the co-op squad");
    a->dirty = 1;
    return;
  }

  a->ui.local_slot = 0;
  a->ui.mp_observing = 0u;
  a->ui.scoreboard_open = 0u;
  swat3_net_set_host_map(a->net, a->sim.loaded_map);
  show_coop_mission(a);
  swat3_log(SWAT3_LOG_INFO, "net", "hosting next deployment in %s", a->sim.loaded_map);
}

static void movie_audio_push_cb(void *ctx, const int16_t *pcm, size_t frames,
                                unsigned sample_rate, unsigned channels)
{
  struct swat3_audio *audio = ctx;
  swat3_audio_movie_push(audio, pcm, frames, sample_rate, channels);
}

static int resolve_swat4_movie(const char *root, const char *name, char *out, size_t cap)
{
  static const char *dirs[] = { "Content/Movies", "ContentExpansion/Movies" };
  if (!root || !*root || !name || !*name || strchr(name, '/') || strchr(name, '\\'))
    return -1;
  for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
    char dir[1024];
    int n = snprintf(dir, sizeof dir, "%s/%s", root, dirs[i]);
    if (n < 0 || (size_t)n >= sizeof dir)
      continue;
    DIR *d = opendir(dir);
    if (!d)
      continue;
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL) {
      if (strcasecmp(entry->d_name, name) == 0) {
        n = snprintf(out, cap, "%s/%s", dir, entry->d_name);
        closedir(d);
        return n >= 0 && (size_t)n < cap ? 0 : -1;
      }
    }
    closedir(d);
  }
  return -1;
}

static void step_movie(struct app *a)
{
  if (!a || !a->has_game)
    return;
  if (a->ui.screen != SWAT3_UI_MOVIE_PLAYING) {
    if (a->movie) {
      swat3_ui_set_movie_frame(&a->ui, NULL, 0, 0);
      swat3_movie_close(a->movie);
      a->movie = NULL;
      swat3_audio_movie_clear(a->audio);
    }
    return;
  }
  if (a->ui.movie_skip_requested) {
    swat3_ui_set_movie_frame(&a->ui, NULL, 0, 0);
    if (a->movie) {
      swat3_movie_close(a->movie);
      a->movie = NULL;
    }
    swat3_audio_movie_clear(a->audio);
    a->ui.movie_skip_requested = 0u;
    swat3_ui_advance_movie(&a->ui);
    a->movie_next_ms = 0u;
    a->dirty = 1;
    if (a->ui.screen != SWAT3_UI_MOVIE_PLAYING)
      return;
  }
  if (a->ui.movie_pending_open) {
    swat3_ui_set_movie_frame(&a->ui, NULL, 0, 0);
    if (a->movie) {
      swat3_movie_close(a->movie);
      a->movie = NULL;
    }
    swat3_audio_movie_clear(a->audio);
    a->ui.movie_pending_open = 0u;
    char movie_path[1024];
    if (!swat3_movie_available() ||
        ((!a->vfs || swat3_vfs_resolve_loose_basename(a->vfs, a->ui.movie_name,
                                                       movie_path, sizeof movie_path) != 0) &&
         resolve_swat4_movie(a->swat4_dir, a->ui.movie_name,
                             movie_path, sizeof movie_path) != 0)) {
      swat3_ui_movie_unavailable(&a->ui, a->ui.movie_name, a->ui.movie_return);
      a->dirty = 1;
      return;
    }
    a->movie = swat3_movie_open(movie_path);
    if (!a->movie) {
      swat3_ui_movie_unavailable(&a->ui, a->ui.movie_name, a->ui.movie_return);
      a->dirty = 1;
      return;
    }
    swat3_audio_shell_music(a->audio, "");
    a->movie_next_ms = 0u;
  }
  if (!a->movie)
    return;
  const uint32_t now = SDL_GetTicks();
  if (a->movie_next_ms != 0u && (int32_t)(now - (uint32_t)a->movie_next_ms) < 0)
    return;
  struct swat3_movie_frame mf;
  const int r = swat3_movie_next_frame(a->movie, &mf, movie_audio_push_cb, a->audio);
  if (r == 1) {
    swat3_ui_set_movie_frame(&a->ui, mf.rgba, mf.w, mf.h);
    const uint32_t dur = mf.duration_ms ? mf.duration_ms : 66u;
    a->movie_next_ms = (uint64_t)(now + dur);
    a->dirty = 1;
  } else {
    swat3_ui_set_movie_frame(&a->ui, NULL, 0, 0);
    swat3_movie_close(a->movie);
    a->movie = NULL;
    swat3_audio_movie_clear(a->audio);
    swat3_ui_advance_movie(&a->ui);
    a->movie_next_ms = 0u;
    a->dirty = 1;
  }
}

static void on_tick(void *ctx, uint64_t tickno)
{
  struct app *a = ctx;
  if (a->has_game && a->ui.screen == SWAT3_UI_LOADING_MISSION) {
    if (a->loading_scene) {
      swat3_ui_finish_deployment(&a->ui, &a->sim);
      swat3_ui_prewarm_mission(&a->ui, &a->sim, &a->tc, a->gpu_world);
      swat3_audio_prewarm_mission(a->audio, &a->sim, app_audio_playing(a));
      swat3_input_clear();
      a->pending_key_actions = a->pending_pad_actions = 0;
      a->pending_key_melee = a->pending_pad_melee = 0;
      a->dirty = 1;
      if (a->ui.screen != SWAT3_UI_IN_GAME) {
        swat3_audio_end_loading(a->audio);
        a->loading_scene = 0;
      }
    }
    return;
  }
  if (a->loading_scene)
    return;
  if (a->has_game) {
    swat3_ui_prewarm_mission(&a->ui, &a->sim, &a->tc, a->gpu_world);
    swat3_audio_prewarm_mission(a->audio, &a->sim, app_audio_playing(a));
  }
  if (a->replay)
    replay_script(tickno);

  else if (a->has_game && swat3_ui_poll_lan(&a->ui, 0, SDL_GetTicks()))
    a->dirty = 1;

  struct swat3_input_state in;
  float pre_mdx = 0.0f, pre_mdy = 0.0f;
  swat3_input_peek_look(&pre_mdx, &pre_mdy);
  if (swat3_input_tick(&in) != 0)
    return;
  pre_mdx += a->stick_preview_x;
  pre_mdy += a->stick_preview_y;
  a->stick_preview_x = a->stick_preview_y = 0.0f;
  a->look_time = SDL_GetPerformanceCounter();
  const int explicit_melee = a->pending_key_melee || a->pending_pad_melee;
  in.actions |= a->pending_key_actions | a->pending_pad_actions;
  a->pending_key_actions = a->pending_pad_actions = 0;
  a->pending_key_melee = a->pending_pad_melee = 0;
  /* Only the explicit melee shortcut should send both ammo bits in the same tick. */
  if (!explicit_melee && (in.actions & SWAT3_ACT_EXT_MELEE) == SWAT3_ACT_EXT_MELEE)
    in.actions &= ~SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO1);

  if (a->has_game) {
    int want_rel = (a->ui.screen == SWAT3_UI_IN_GAME && !a->replay);
    if (want_rel != a->last_rel_mouse) {
      swat3_platform_set_relative_mouse(want_rel);
      a->last_rel_mouse = want_rel;
    }
    if (a->ui.screen == SWAT3_UI_MOVIE_PLAYING) {
      step_movie(a);
      swat3_audio_set_paused(a->audio, 0);
      return;
    }

    const int mission_menu = swat3_ui_in_mission_menu(&a->ui);
    const int network = app_network_active(a);
    const int coop_debrief = network && a->ui.screen == SWAT3_UI_DEBRIEF;
    if (a->ui.screen == SWAT3_UI_IN_GAME || (mission_menu && network) || coop_debrief) {
      if (mission_menu || coop_debrief)
        in = (struct swat3_input_state){0};
      else
        apply_walkthrough_script(a, tickno, &in);
      const uint64_t start_cpu = a->profile.frequency ? cpu_clock_ns(CLOCK_THREAD_CPUTIME_ID) : 0;
      if (network) {
        a->ui.cmd_pending_valid = 0u;
        enum swat3_net_mode nm = swat3_net_mode(a->net);
        struct swat3_coop_snapshot snap;
        const size_t scene_offset = offsetof(struct swat3_coop_snapshot, scene);
        if (nm == SWAT3_NET_HOST) {
          swat3_sim_export_snapshot(&a->sim, &snap.world);
          const size_t scene_length = swat3_audio_export_scene(a->audio, &a->sim, &snap.scene);
          swat3_net_set_host_snapshot(a->net, &snap, scene_offset + scene_length);
          if (coop_debrief && a->ui.coop_action != SWAT3_UI_COOP_STAY &&
              swat3_net_request_redeploy(a->net) != 0) {
            a->ui.coop_action = SWAT3_UI_COOP_STAY;
            a->ui.launch_failed = 1;
            a->dirty = 1;
          }
        }

        struct swat3_replay rh;
        swat3_replay_init(&rh);
        swat3_sim_mix_coop_replay(&a->sim, &rh);
        uint64_t pre_hash = swat3_replay_digest(&rh);
        uint64_t lock_tick = a->sim.tick + 1u;

        struct swat3_net_frame nf;
        const int net_result = swat3_net_step_tick(a->net, lock_tick, &in, pre_hash, &nf);
        if (net_result == 0) {
          int sync_ok = 1;
          if (nm == SWAT3_NET_CLIENT) {
            size_t length = 0;
            const int received = swat3_net_take_join_snapshot(a->net, &snap, sizeof snap, &length);
            const int imported = received > 0 && length >= scene_offset &&
              swat3_sim_import_snapshot(&a->sim, &snap.world) == 0 &&
              swat3_audio_import_scene(a->audio, &a->sim, &snap.scene, length - scene_offset) == 0;
            if (imported) {
              swat3_replay_init(&rh);
              swat3_sim_mix_coop_replay(&a->sim, &rh);
              pre_hash = swat3_replay_digest(&rh);
            }
            sync_ok = (received == 0 || imported) && nf.tickno == a->sim.tick + 1u &&
                      pre_hash == nf.state_hash;
            if (!sync_ok) {
              swat3_log(SWAT3_LOG_ERROR, "net",
                        "lockstep desync (client tick %llu, host tick %llu, hashes %016llx and %016llx)",
                        (unsigned long long)a->sim.tick, (unsigned long long)nf.tickno,
                        (unsigned long long)pre_hash, (unsigned long long)nf.state_hash);
              const char *notice = received > 0 && !imported
                ? "Disconnected: mission data is missing or differs from the host"
                : "Disconnected: lockstep state mismatch with host";
              swat3_ui_return_to_lobby(&a->ui, notice);
              swat3_input_clear();
              a->dirty = 1;
            } else if (imported) {
              a->ui.local_slot = swat3_net_assigned_slot(a->net);
              a->profile.last_game_present = 0;
              if (coop_debrief && !coop_mission_over(&a->sim))
                show_coop_mission(a);
              swat3_log(SWAT3_LOG_INFO, "net", "synced mission %s as officer %d",
                        a->sim.loaded_map, a->ui.local_slot + 1);
            }
          }
          if (sync_ok && a->sim.mp.active_slots > 0u) {
            a->ui.mp_gamemode = a->sim.mp.gamemode;
            a->ui.hud_match_mode = (a->sim.mp.gamemode == SWAT3_SIM_MP_DEATHMATCH ||
                                    a->sim.mp.gamemode == SWAT3_SIM_MP_LAST_MAN_STANDING) ? 1u
                                 : (swat3_mp_is_team_mode(a->sim.mp.gamemode) ? 2u : 0u);
          }
          if (sync_ok && nm == SWAT3_NET_HOST && nf.redeploy) {
            redeploy_coop_host(a);
          } else if (sync_ok && !coop_mission_over(&a->sim)) {
            struct swat3_input_state coop_slots[SWAT3_NET_MAX_PLAYERS];
            memset(coop_slots, 0, sizeof coop_slots);
            for (int s = 0; s < SWAT3_NET_MAX_PLAYERS; s++) {
              coop_slots[s].actions = nf.slots[s].actions;
              coop_slots[s].move_x  = nf.slots[s].move_x;
              coop_slots[s].move_y  = nf.slots[s].move_y;
              coop_slots[s].look_dx = nf.slots[s].look_dx;
              coop_slots[s].look_dy = nf.slots[s].look_dy;
            }
            if (!a->replay && a->sim.loaded == 1)
              swat3_ui_capture_interp_prev(&a->ui, &a->sim);
            swat3_sim_step_coop(&a->sim, nf.active_mask, coop_slots,
                                SWAT3_NET_MAX_PLAYERS);
          }
        } else if (nm == SWAT3_NET_CLIENT) {
          const char *notice = "Disconnected: connection to host lost";
          if (net_result == SWAT3_NET_VERSION_MISMATCH)
            notice = "Disconnected: incompatible multiplayer version";
          else if (net_result == SWAT3_NET_TIMED_OUT)
            notice = "Disconnected: host stopped responding";
          swat3_log(SWAT3_LOG_WARN, "net", "%s", notice);
          swat3_ui_return_to_lobby(&a->ui, notice);
          swat3_input_clear();
          a->dirty = 1;
        } else {
          if (!a->replay && a->sim.loaded == 1)
            swat3_ui_capture_interp_prev(&a->ui, &a->sim);
          swat3_sim_step(&a->sim, &in);
        }
      } else {
        (void)swat3_ui_consume_menu_cmd(&a->ui, &a->sim);
        swat3_ui_prewarm_mission(&a->ui, &a->sim, &a->tc, a->gpu_world);
        swat3_audio_prewarm_mission(a->audio, &a->sim, app_audio_playing(a));
        if (!a->replay && a->sim.loaded == 1)
          swat3_ui_capture_interp_prev(&a->ui, &a->sim);
        const uint32_t fire_mask = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
        const int sniper_fire = (in.actions & fire_mask) != 0u;
        const int sslot = swat3_ui_sniper_viewport_active(&a->ui, &a->sim);
        if (sslot >= 0) {
          const float zoom = fmaxf(1.0f, a->sim.snipers[sslot].zoom);
          /* Convert mapped look counts to radians using the player look scale. */
          swat4_sim_sniper_aim(&a->sim, sslot, -in.look_dx * 0.0045f / zoom,
                               -in.look_dy * 0.0040f / zoom);
          in.look_dx = in.look_dy = 0.0f;
          if (sniper_fire && !a->prev_sniper_fire)
            swat4_sim_sniper_fire_manual(&a->sim, sslot);
          in.actions &= ~fire_mask;
        }
        a->prev_sniper_fire = sniper_fire;
        swat3_sim_step(&a->sim, &in);
        if ((pre_mdx != 0.0f || pre_mdy != 0.0f) && !app_network_active(a) && a->sim.player.health > 0 &&
            swat3_ui_sniper_viewport_active(&a->ui, &a->sim) < 0)
          swat3_ui_sync_interp_look(&a->ui, -pre_mdx * 0.0045f, -pre_mdy * 0.0040f);
      }
      if (start_cpu) {
        const uint64_t end_cpu = cpu_clock_ns(CLOCK_THREAD_CPUTIME_ID);
        if (end_cpu >= start_cpu) {
          const uint64_t elapsed = end_cpu - start_cpu;
          a->profile.sim_calls++;
          a->profile.sim_cpu += elapsed;
          if (elapsed > a->profile.max_sim_cpu)
            a->profile.max_sim_cpu = elapsed;
        }
      }
    } else if (!mission_menu) {
      apply_walkthrough_script(a, tickno, &in);
    }
  }

  if (a->has_game && !a->replay && app_network_active(a) &&
      (a->ui.screen == SWAT3_UI_IN_GAME || swat3_ui_in_mission_menu(&a->ui)) &&
      coop_mission_over(&a->sim)) {
    swat3_ui_show_debrief(&a->ui, &a->sim);
    a->dirty = 1;
    swat3_input_clear();
  }
  if (a->has_game && !a->replay && a->ui.screen == SWAT3_UI_IN_GAME &&
      !app_network_active(a) &&
      (a->sim.score.mission_complete || a->sim.player.health <= 0 ||
       (a->ui.career_active && a->sim.score.mission_failed))) {
    swat3_ui_show_debrief(&a->ui, &a->sim);
    swat3_input_clear();
  }
  if (a->has_game) {
    const int mission_menu = swat3_ui_in_mission_menu(&a->ui);
    if (!mission_menu || app_network_active(a)) {
      swat3_audio_update(a->audio, &a->sim, app_audio_playing(a), a->ui.local_slot);
      swat3_audio_set_paused(a->audio, 0);
      snprintf(a->ui.radio_caption, sizeof a->ui.radio_caption, "%s",
               swat3_audio_caption(a->audio));
    }
    if (!a->replay && a->ui.screen != SWAT3_UI_IN_GAME && !mission_menu &&
        a->ui.screen != SWAT3_UI_LOADING_MISSION &&
        a->ui.screen != SWAT3_UI_MOVIE_PLAYING &&
        a->ui.screen != SWAT3_UI_QUIT_REQUESTED) {
      const char *shell_cue = "BriefingDay";
      if (a->ui.screen == SWAT3_UI_DEBRIEF)
        shell_cue = a->sim.score.mission_complete ? "MedalMusic" : "BriefingNight";
      const int use_s4_shell = a->sim.swat4_cat != NULL && a->tc.swat4_root[0] != '\0' &&
          (a->ui.screen != SWAT3_UI_DEBRIEF || (a->sim.swat4.flags & SWAT4_SIM_ACTIVE) != 0u);
      swat3_audio_set_shell_swat4(a->audio, use_s4_shell);
      swat3_audio_shell_music(a->audio, shell_cue);
    }
  }

  if (a->replay) {
    swat3_replay_mix_tick(&a->replay_hash, tickno, in.actions,
                          in.move_x, in.move_y, in.look_dx, in.look_dy);
    if (a->has_game && a->ui.screen == SWAT3_UI_IN_GAME)
      swat3_sim_mix_replay(&a->sim, &a->replay_hash);
    a->replay_hashed++;
  }
}

static void profile_game_present(struct app *a, uint64_t when)
{
  struct app_profile *p = &a->profile;
  if (!a->has_game || a->ui.screen != SWAT3_UI_IN_GAME)
    return;
  const uint64_t cpu = cpu_clock_ns(CLOCK_PROCESS_CPUTIME_ID);
  if (p->last_game_present && p->game_scene == a->sim.scene_generation &&
      a->sim.tick >= p->last_game_tick) {
    const uint64_t gap = when - p->last_game_present;
    p->game_intervals++;
    p->game_interval_time += gap;
    if (p->last_game_cpu && cpu >= p->last_game_cpu) {
      p->game_cpu_ns += cpu - p->last_game_cpu;
      p->game_cpu_interval_time += gap;
    }
    if (gap > p->max_game_interval)
      p->max_game_interval = gap;
    if (a->sim.tick > p->last_game_tick)
      p->skipped_game_ticks += a->sim.tick - p->last_game_tick - 1;
  }
  p->last_game_present = when;
  p->last_game_cpu = cpu;
  p->last_game_tick = a->sim.tick;
  p->game_scene = a->sim.scene_generation;
}

static int on_render(void *ctx, double alpha)
{
  struct app *a = ctx;
  if (a->audio) {
    const int voice_enabled = a->st.voip_enabled && app_network_active(a);
    const int ptt = voice_enabled && swat3_input_has_focus() &&
        !swat3_ui_accepts_text(&a->ui) && SDL_GetKeyboardState(NULL)[SDL_SCANCODE_P];
    swat3_audio_update_voip(a->audio, swat3_net_voice(a->net, voice_enabled), ptt);
  }
  if (a->has_game && a->ui.screen == SWAT3_UI_MOVIE_PLAYING &&
      (a->ui.movie_pending_open || a->ui.movie_skip_requested))
    step_movie(a);
  if (a->ui.screen != SWAT3_UI_IN_GAME)
    a->profile.last_game_present = 0;
  if (a->has_game) {
    swat3_ui_prewarm_mission(&a->ui, &a->sim, &a->tc, a->gpu_world);
    swat3_audio_prewarm_mission(a->audio, &a->sim, app_audio_playing(a));
  }
  const int new_scene = a->has_game && a->ui.screen == SWAT3_UI_IN_GAME &&
      (a->drawn_screen != SWAT3_UI_IN_GAME || a->drawn_scene != a->sim.scene_generation ||
       a->sim.tick < a->drawn_tick);
  const int live_menu = a->ui.screen == SWAT3_UI_MISSION_MENU && app_network_active(a);
  const int live_game = a->has_game && !a->replay && a->ui.screen == SWAT3_UI_IN_GAME;
  const int static_menu = swat3_ui_in_shell(&a->ui) && !live_menu;
  if (a->has_game && !a->dirty && !new_scene && !live_game && a->drawn_screen == a->ui.screen &&
      (static_menu || a->drawn_tick == a->sim.tick))
    return 0;
  struct app_profile *profile = &a->profile;
  const uint64_t start = profile->frequency ? SDL_GetPerformanceCounter() : 0;
  if (a->has_game) {
    if (live_game && !app_network_active(a) && a->sim.player.health > 0 &&
        swat3_ui_sniper_viewport_active(&a->ui, &a->sim) < 0) {
      float pdx, pdy;
      const uint64_t now = SDL_GetPerformanceCounter();
      const uint64_t freq = SDL_GetPerformanceFrequency();
      float sx = 0.0f, sy = 0.0f;
      if (a->look_time && freq && now >= a->look_time)
        swat3_input_poll_stick_look((float)((double)(now - a->look_time) / freq), &sx, &sy);
      a->look_time = now;
      a->stick_preview_x += sx;
      a->stick_preview_y += sy;
      swat3_input_peek_look(&pdx, &pdy);
      pdx += a->stick_preview_x;
      pdy += a->stick_preview_y;
      swat3_ui_set_look_preview(&a->ui, -pdx * 0.0045f, -pdy * 0.0040f);
    } else {
      a->stick_preview_x = a->stick_preview_y = 0.0f;
      a->look_time = 0;
      swat3_ui_set_look_preview(&a->ui, 0.0f, 0.0f);
    }
    const char *backend_name = swat3_renderer_name(a->ren);
    a->canvas.hud_overlay_only = a->world_canvas.fb && backend_name &&
        strcmp(backend_name, "gles2") == 0 && !a->screenshot_path;
    a->scene.world_fb = NULL;
    a->scene.world_gl_tex = 0;
    a->canvas.hud_unchanged = 0;
    swat3_ui_render_world_interp(&a->ui, &a->sim, &a->st, &a->canvas,
                                 a->world_canvas.fb ? &a->world_canvas : NULL, &a->tc,
                                 swat3_audio_sprite_state(a->audio, &a->sim),
                                 live_game ? alpha : 1.0);
    a->scene.hud_unchanged = a->canvas.hud_overlay_only ? a->canvas.hud_unchanged : 0;
    a->scene.fb = a->canvas.fb;
    if (a->canvas.hud_overlay_only) {
      a->scene.world_gl_tex = a->canvas.world_gl_tex;
      if (!a->scene.world_gl_tex)
        a->scene.world_fb = a->world_canvas.fb;
      a->scene.world_w = a->world_canvas.w;
      a->scene.world_h = a->world_canvas.h;
    }
  }
  const int drew = swat3_renderer_draw(a->ren, &a->scene) == 0;
  char shot_name[64];
  if (drew && swat3_ui_consume_screenshot(&a->ui, shot_name, sizeof shot_name)) {
    const char *dir = getenv("SWAT3_SCREENSHOT_DIR");
    if (!dir || !*dir) dir = getenv("TMPDIR");
    if (!dir || !*dir) dir = ".";
    char full_path[512];
    snprintf(full_path, sizeof full_path, "%.440s/%s", dir, shot_name);
    size_t npx = (size_t)a->st.window_w * (size_t)a->st.window_h;
    uint32_t *rb = npx ? malloc(npx * sizeof *rb) : NULL;
    if (rb && swat3_renderer_readback(a->ren, rb, npx) == 0 &&
        swat3_write_png(full_path, rb, (unsigned)a->st.window_w,
                        (unsigned)a->st.window_h) == 0) {
      swat3_log(SWAT3_LOG_INFO, "screenshot", "wrote %s", full_path);
    }
    free(rb);
  }
  const uint64_t drew_at = start ? SDL_GetPerformanceCounter() : 0;
  const int presented = drew && swat3_renderer_present(a->ren) == 0;
  if (start) {
    const uint64_t elapsed = drew_at - start;
    profile->drawn++;
    profile->draw_wall += elapsed;
    if (elapsed > profile->max_draw_wall)
      profile->max_draw_wall = elapsed;
    if (presented) {
      profile->presented++;
      const uint64_t when = SDL_GetPerformanceCounter();
      profile->present_wall += when - drew_at;
      profile_game_present(a, when);
    } else {
      profile->dropped++;
    }
  }
  if (!presented) {
    swat3_log(SWAT3_LOG_WARN, "render", "frame dropped (draw/present)");
  } else {
    if (a->ui.screen == SWAT3_UI_LOADING_MISSION && !a->loading_scene) {
      const char *map;
      const char *cue = swat3_ui_loading_cue(&a->ui, &a->sim, &map);
      swat3_audio_begin_loading(a->audio, map, cue);
      a->loading_scene = 1;
    } else if (a->ui.screen == SWAT3_UI_IN_GAME && a->loading_scene) {
      swat3_audio_end_loading(a->audio);
      a->loading_scene = 0;
    }
    a->dirty = 0;
    a->drawn_screen = a->ui.screen;
    a->drawn_tick = a->sim.tick;
    a->drawn_scene = a->sim.scene_generation;
  }
  if (presented && a->fps_cap && !a->replay) {
    const uint64_t freq = SDL_GetPerformanceFrequency();
    const uint64_t interval = freq / a->fps_cap;
    uint64_t now = SDL_GetPerformanceCounter();
    if (!a->frame_deadline || now > a->frame_deadline + interval)
      a->frame_deadline = now;
    else {
      while (now < a->frame_deadline) {
        const uint64_t remaining = a->frame_deadline - now;
        if (remaining > freq / 500u)
          SDL_Delay((Uint32)(remaining * 1000u / freq - 1u));
        now = SDL_GetPerformanceCounter();
      }
    }
    a->frame_deadline += interval;
  }
  return (presented && new_scene ? SWAT3_RENDER_SCENE_READY : 0) |
         (live_game ? SWAT3_RENDER_ACTIVE : 0);
}

static void report_profile(struct app *a)
{
  const struct app_profile *p = &a->profile;
  const struct swat3_audio_callback_stats audio = swat3_audio_get_callback_stats(a->audio);
  const double ms = 1000.0 / (double)p->frequency;
  const double elapsed = ms * (SDL_GetPerformanceCounter() - p->started);
  swat3_log(SWAT3_LOG_INFO, "profile",
    "video=%s renderer=%s elapsed_ms=%.3f sim_calls=%llu sim_cpu_ms=%.3f sim_cpu_max_ms=%.3f",
    SDL_GetCurrentVideoDriver(), swat3_renderer_name(a->ren), elapsed,
    (unsigned long long)p->sim_calls, p->sim_cpu / 1e6, p->max_sim_cpu / 1e6);
  const unsigned out_width = a->scene.w, out_height = a->scene.h;
  swat3_log(SWAT3_LOG_INFO, "profile", "world=%ux%u output=%ux%u",
    a->world_canvas.fb ? a->world_canvas.w : out_width,
    a->world_canvas.fb ? a->world_canvas.h : out_height, out_width, out_height);
  swat3_log(SWAT3_LOG_INFO, "profile",
    "presented=%llu dropped=%llu draw_avg_ms=%.3f draw_max_ms=%.3f present_avg_ms=%.3f",
    (unsigned long long)p->presented, (unsigned long long)p->dropped,
    p->drawn ? ms * p->draw_wall / p->drawn : 0, ms * p->max_draw_wall,
    p->presented ? ms * p->present_wall / p->presented : 0);
  if (a->gpu_world) {
    swat3_log(SWAT3_LOG_INFO, "profile", "gpu_world_renders=%llu",
              (unsigned long long)swat3_gpu_world_render_count(a->gpu_world));
    swat3_log(SWAT3_LOG_INFO, "profile", "gpu_dynamic_tris=%llu",
              (unsigned long long)swat3_gpu_world_dynamic_tri_count(a->gpu_world));
    const struct swat3_gpu_world_timings gpu = swat3_gpu_world_get_timings(a->gpu_world);
    if (gpu.frames)
      swat3_log(SWAT3_LOG_INFO, "profile",
        "gpu_world_submit_avg_ms=%.3f gpu_world_color_wait_avg_ms=%.3f gpu_world_depth_read_avg_ms=%.3f",
        gpu.submit_ms, gpu.color_wait_ms, gpu.depth_read_ms);
    if (gpu.packed_frames)
      swat3_log(SWAT3_LOG_INFO, "profile",
        "gpu_world_packed_frames=%llu gpu_world_packed_wait_avg_ms=%.3f",
        (unsigned long long)gpu.packed_frames, gpu.packed_wait_ms);
  }
  if (p->game_intervals) {
    const double fps = p->game_interval_time
        ? (double)p->frequency * p->game_intervals / p->game_interval_time : 0.0;
    swat3_log(SWAT3_LOG_INFO, "profile",
      "gameplay_fps=%.2f gameplay_intervals=%llu gameplay_max_gap_ms=%.3f gameplay_skipped_ticks=%llu",
      fps, (unsigned long long)p->game_intervals, ms * p->max_game_interval,
      (unsigned long long)p->skipped_game_ticks);
  }
  if (p->game_cpu_interval_time) {
    const double cores = (double)p->game_cpu_ns * p->frequency /
                        (1e9 * p->game_cpu_interval_time);
    swat3_log(SWAT3_LOG_INFO, "profile", "gameplay_cpu_cores=%.3f", cores);
  }
#ifdef _WIN32
  HMODULE psapi = LoadLibraryA("psapi.dll");
  if (psapi) {
    typedef BOOL (WINAPI *get_process_memory_info_fn)(HANDLE, PPROCESS_MEMORY_COUNTERS, DWORD);
    get_process_memory_info_fn get_memory_info =
        (get_process_memory_info_fn)GetProcAddress(psapi, "GetProcessMemoryInfo");
    PROCESS_MEMORY_COUNTERS counters;
    if (get_memory_info && get_memory_info(GetCurrentProcess(), &counters, sizeof counters))
      swat3_log(SWAT3_LOG_INFO, "profile", "process_peak_rss_kib=%lu",
                (unsigned long)(counters.PeakWorkingSetSize / 1024));
    FreeLibrary(psapi);
  }
#else
  struct rusage usage;
  if (getrusage(RUSAGE_SELF, &usage) == 0 && usage.ru_maxrss > 0) {
    unsigned long peak_kib = (unsigned long)usage.ru_maxrss;
#if defined(__APPLE__)
    peak_kib /= 1024;
#endif
    swat3_log(SWAT3_LOG_INFO, "profile", "process_peak_rss_kib=%lu", peak_kib);
  }
#endif
  swat3_log(SWAT3_LOG_INFO, "profile",
    "audio_callbacks=%llu frames=%llu late_starts=%llu mix_over_budget=%llu max_gap_ms=%.3f",
    (unsigned long long)audio.callbacks, (unsigned long long)audio.frames,
    (unsigned long long)audio.late_starts, (unsigned long long)audio.mix_over_budget,
    audio.frequency ? 1000.0 * audio.max_gap / audio.frequency : 0);
}

static int parse_u64(const char *s, uint64_t *out)
{
  const char *d = s;
  while (*d >= '0' && *d <= '9')
    d++;
  if (d == s || *d)
    return -1;
  errno = 0;
  char *end;
  unsigned long long v = strtoull(s, &end, 10);
  if (end == s || *end || errno == ERANGE)
    return -1;
  *out = v;
  return 0;
}

static int parse_quick_mission(const char *arg, struct swat3_quick_mission *qm)
{
  static const char *const difficulties[] = {"easy", "normal", "hard", "elite"};
  if (strncmp(arg, "suspects=", 9) != 0 || arg[9] < '0' || arg[9] > '9')
    return -1;
  char *end;
  unsigned long suspects = strtoul(arg + 9, &end, 10);
  if (strncmp(end, ",civs=", 6) != 0 || end[6] < '0' || end[6] > '9')
    return -1;
  unsigned long civilians = strtoul(end + 6, &end, 10);
  if (strncmp(end, ",diff=", 6) != 0)
    return -1;
  const char *diff = end + 6;
  for (uint8_t i = 0; i < 4u; i++) {
    if (strcasecmp(diff, difficulties[i]) == 0 || (diff[0] == '0' + i && diff[1] == '\0')) {
      *qm = (struct swat3_quick_mission){
        .enabled = 1u,
        .suspect_count = suspects > UINT8_MAX ? UINT8_MAX : (uint8_t)suspects,
        .civilian_count = civilians > UINT8_MAX ? UINT8_MAX : (uint8_t)civilians,
        .difficulty = i,
      };
      return 0;
    }
  }
  return -1;
}

static enum swat3_ui_screen parse_screen_name(const char *s)
{
  if (!strcmp(s, "briefing"))    return SWAT3_UI_MISSION_SELECT;
  if (!strcmp(s, "armory"))      return SWAT3_UI_ARMORY;
  if (!strcmp(s, "multiplayer")) return SWAT3_UI_MULTIPLAYER;
  if (!strcmp(s, "options"))     return SWAT3_UI_OPTIONS;
  if (!strcmp(s, "mods"))        return SWAT3_UI_MODS;
  if (!strcmp(s, "education"))   return SWAT3_UI_EDUCATION;
  if (!strcmp(s, "credits"))     return SWAT3_UI_CREDITS;
  if (!strcmp(s, "debrief"))     return SWAT3_UI_DEBRIEF;
  if (!strcmp(s, "ingame"))      return SWAT3_UI_IN_GAME;
  return SWAT3_UI_MAIN_MENU;
}

static int mount_mission_packs(struct swat3_vfs *vfs, const char *const *paths, size_t count)
{
  for (size_t i = 0; i < count; i++) {
    if (swat3_vfs_mount_mission_pack(vfs, paths[i]) != 0) {
      fprintf(stderr, "swat3port: cannot mount mission pack '%s'\n", paths[i]);
      return -1;
    }
  }
  return 0;
}

static int mount_mods(struct swat3_vfs *vfs, const char *const *paths, size_t count)
{
  for (size_t i = 0; i < count; i++) {
    if (swat3_vfs_mount_mod_zip(vfs, paths[i]) != 0) {
      fprintf(stderr, "swat3port: cannot mount mod '%s'\n", paths[i]);
      return -1;
    }
  }
  return 0;
}

static int mount_base_game(struct app *a, const char *root, const char *const *packs, size_t count)
{
  a->vfs = swat3_vfs_create();
  return a->vfs && swat3_vfs_mount_gamedata(a->vfs, root) == 0 &&
         mount_mission_packs(a->vfs, packs, count) == 0 ? 0 : -1;
}

static int init_game_assets(struct app *a, const char *root,
                            const char *const *packs, size_t pack_count,
                            const char *const *mods, size_t mod_count, int skip_saved)
{
  if (mount_base_game(a, root, packs, pack_count) != 0)
    return -1;
  if (swat3_mods_open(&a->mods, a->vfs) != 0)
    swat3_log(SWAT3_LOG_WARN, "mods", "could not list installed mods");

  if (mod_count) {
    if (mount_mods(a->vfs, mods, mod_count) != 0)
      return -1;
    snprintf(a->mods.notice, sizeof a->mods.notice, "This launch uses explicit --mod archives.");
  } else if (!skip_saved) {
    swat3_mods_mount(&a->mods, a->vfs, root);
  }

  if (swat3_sim_init(&a->sim, a->vfs) == 0)
    return 0;
  if (!a->mods.active.count)
    return -1;

  /* A saved archive with incompatible data must leave the selector usable. */
  swat3_log(SWAT3_LOG_WARN, "mods", "saved mods prevented startup; starting without them");
  a->mods.active.count = 0;
  snprintf(a->mods.notice, sizeof a->mods.notice, "Saved mods failed to load. Review the selection.");
  swat3_vfs_destroy(a->vfs);
  return mount_base_game(a, root, packs, pack_count) == 0 &&
         swat3_sim_init(&a->sim, a->vfs) == 0 ? 0 : -1;
}

int main(int argc, char **argv)
{
  uint64_t max_ticks = 0;
  uint64_t replay_ticks = 0;
  const char *settings_path = "config/defaults/settings.ini";
  const char *gamedata_dir = NULL;
  const char *swat4_dir = NULL;
  const char *career_save = NULL;
  const char *career_prelude = NULL;
  const char *mission_name = NULL;
  const char *scenario_name = NULL;
  const char *screen_arg = NULL;
  const char *cli_movie = NULL;
  const char *screenshot_path = NULL;
  const char *script_spec = NULL;
  const char *join_spec = NULL;
  int cli_entry = 0;
  struct swat3_quick_mission quick_mission = {0};
  uint32_t cli_seed = 0;
  int has_seed = 0;
  uint16_t host_port = 0;
  uint64_t host_players = 0, input_buffer = 0;
  int has_input_buffer = 0;
  enum swat3_mp_gamemode mp_mode = SWAT3_MP_COOP;
  int has_mp_mode = 0;
  int16_t mp_max_score = 0;
  uint16_t mp_time_limit = 0;
  uint8_t mp_lives = 0;
  uint8_t mp_flags = 0;
  uint8_t mp_career_10 = 0;
  const char *mp_model_id = NULL;
  int start_fl = 0;
  int flashlight_shadows = -1, dlight_shadows = -1, voip_enabled = -1;
  int lsan_check = 0;
  int profile = 0;
  unsigned fps_cap = 0;
  int no_saved_mods = 0;
  int gpu_world = -1;
  int gpu_world_auto = 0;
  int gpu_actors = 1;
  int width = 0, height = 0;
  unsigned world_percent = 100;
  const char *weapon_key = NULL, *mod_paths[SWAT3_MOD_ORDER_MAX];
  const char *pack_paths[32];
  size_t mod_count = 0, pack_count = 0;
  enum swat3_render_path path = SWAT3_RENDER_AUTO;

  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--ticks") && i + 1 < argc) {
      if (parse_u64(argv[++i], &max_ticks) != 0) {
        fprintf(stderr, "swat3port: invalid --ticks value '%s'\n", argv[i]);
        return 2;
      }
    } else if (!strcmp(argv[i], "--replay")) {
      if (i + 1 >= argc) {
        fprintf(stderr, "swat3port: --replay requires a tick count\n");
        return 2;
      }
      if (parse_u64(argv[++i], &replay_ticks) != 0 || replay_ticks == 0) {
        fprintf(stderr, "swat3port: invalid --replay value '%s'\n", argv[i]);
        return 2;
      }
    } else if (!strcmp(argv[i], "--quick-mission")) {
      if (i + 1 >= argc || parse_quick_mission(argv[++i], &quick_mission) != 0) {
        fprintf(stderr, "swat3port: --quick-mission requires suspects=N,civs=M,diff=0..3|easy|normal|hard|elite\n");
        return 2;
      }
    } else if (!strcmp(argv[i], "--quick-mission-file")) {
      if (i + 1 >= argc) {
        fprintf(stderr, "swat3port: --quick-mission-file requires a preset path\n");
        return 2;
      }
      if (swat3_quick_mission_load(argv[++i], &quick_mission) != 0) {
        fprintf(stderr, "swat3port: could not load Quick Mission preset '%s'\n", argv[i]);
        return 2;
      }
    } else if (!strcmp(argv[i], "--profile")) {
      profile = 1;
    } else if (!strcmp(argv[i], "--no-vsync")) {
      SDL_SetHint(SDL_HINT_RENDER_VSYNC, "0");
    } else if (!strcmp(argv[i], "--vsync")) {
      SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");
    } else if (!strcmp(argv[i], "--fps-cap")) {
      uint64_t cap;
      if (i + 1 >= argc || parse_u64(argv[++i], &cap) != 0 || cap > 240) {
        fprintf(stderr, "swat3port: --fps-cap requires an integer from 0 to 240\n");
        return 2;
      }
      fps_cap = (unsigned)cap;
    } else if (!strcmp(argv[i], "--gpu-world")) {
      gpu_world = 1;
    } else if (!strcmp(argv[i], "--cpu-world")) {
      gpu_world = 0;
    } else if (!strcmp(argv[i], "--hd")) {
      width = 1280;
      height = 720;
      gpu_world = 1;
      world_percent = 100;
    } else if (!strcmp(argv[i], "--fhd")) {
      width = 1920;
      height = 1080;
      gpu_world = 1;
      world_percent = 100;
    } else if (!strcmp(argv[i], "--gpu-actors")) {
      gpu_actors = 1;
    } else if (!strcmp(argv[i], "--no-gpu-actors")) {
      gpu_actors = 0;
    } else if (!strcmp(argv[i], "--world-half")) {
      world_percent = 50;
    } else if (!strcmp(argv[i], "--world-full")) {
      world_percent = 100;
    } else if (!strcmp(argv[i], "--world-percent")) {
      uint64_t percent;
      if (i + 1 >= argc || parse_u64(argv[++i], &percent) != 0 || percent < 25 || percent > 100) {
        fprintf(stderr, "swat3port: --world-percent requires an integer from 25 to 100\n");
        return 2;
      }
      world_percent = (unsigned)percent;
    } else if (!strcmp(argv[i], "--settings") && i + 1 < argc) {
      settings_path = argv[++i];
    } else if (!strcmp(argv[i], "--gamedata") && i + 1 < argc) {
      gamedata_dir = argv[++i];
    } else if (!strcmp(argv[i], "--swat4") && i + 1 < argc) {
      swat4_dir = argv[++i];
    } else if (!strcmp(argv[i], "--career-prelude")) {
      if (i + 1 >= argc || !argv[i + 1][0] || !strncmp(argv[i + 1], "--", 2)) {
        fprintf(stderr, "swat3port: --career-prelude requires a chapter title\n");
        return 2;
      }
      career_prelude = argv[++i];
    } else if (!strcmp(argv[i], "--career-save")) {
      if (i + 1 >= argc || !argv[i + 1][0] || !strncmp(argv[i + 1], "--", 2)) {
        fprintf(stderr, "swat3port: --career-save requires a file path\n");
        return 2;
      }
      career_save = argv[++i];
    } else if (!strcmp(argv[i], "--mission") && i + 1 < argc) {
      mission_name = argv[++i];
    } else if (!strcmp(argv[i], "--entry") && i + 1 < argc) {
      const char *arg = argv[++i];
      errno = 0;
      char *end = NULL;
      long ev = strtol(arg, &end, 10);
      if (!*arg || errno != 0 || end == arg || *end != '\0' || ev < 0 || ev > 255) {
        fprintf(stderr, "swat3port: invalid --entry value '%s'\n", arg);
        return 2;
      }
      cli_entry = (int)ev;
    } else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) {
      scenario_name = argv[++i];
    } else if (!strcmp(argv[i], "--seed") && i + 1 < argc) {
      const char *arg = argv[++i];
      errno = 0;
      char *end = NULL;
      unsigned long v = strtoul(arg, &end, 0);
      if (!*arg || strchr(arg, '-') != NULL || errno != 0 ||
          end == arg || *end != '\0' || v > (unsigned long)UINT32_MAX) {
        fprintf(stderr, "swat3port: invalid --seed value '%s'\n", arg);
        return 2;
      }
      cli_seed = (uint32_t)v;
      has_seed = 1;
    } else if (!strcmp(argv[i], "--screen") && i + 1 < argc) {
      screen_arg = argv[++i];
    } else if (!strcmp(argv[i], "--movie") && i + 1 < argc) {
      cli_movie = argv[++i];
    } else if (!strcmp(argv[i], "--weapon") && i + 1 < argc) {
      weapon_key = argv[++i];
    } else if (!strcmp(argv[i], "--mission-pack")) {
      if (i + 1 == argc || !argv[i + 1][0] || !strncmp(argv[i + 1], "--", 2) ||
          pack_count == sizeof pack_paths / sizeof pack_paths[0]) {
        fprintf(stderr, "swat3port: --mission-pack requires a directory (max 32)\n");
        return 2;
      }
      pack_paths[pack_count++] = argv[++i];
    } else if (!strcmp(argv[i], "--no-saved-mods")) {
      no_saved_mods = 1;
    } else if (!strcmp(argv[i], "--mod")) {
      if (i + 1 == argc || mod_count == sizeof mod_paths / sizeof mod_paths[0]) {
        fprintf(stderr, "swat3port: --mod requires an archive path (max 32)\n");
        return 2;
      }
      mod_paths[mod_count++] = argv[++i];
    } else if (!strcmp(argv[i], "--lsan-check")) {
      lsan_check = 1;
    } else if (!strcmp(argv[i], "--flashlight")) {
      start_fl = 1;
    } else if (!strcmp(argv[i], "--no-flash-shadows")) {
      flashlight_shadows = 0;
    } else if (!strcmp(argv[i], "--flash-shadows")) {
      flashlight_shadows = 1;
    } else if (!strcmp(argv[i], "--dlight-shadows")) {
      if (i + 1 >= argc) {
        fprintf(stderr, "swat3port: --dlight-shadows requires an integer\n");
        return 2;
      }
      const char *arg = argv[++i];
      char *end;
      errno = 0;
      long value = strtol(arg, &end, 10);
      if (end == arg || *end || errno == ERANGE) {
        fprintf(stderr, "swat3port: invalid --dlight-shadows value '%s'\n", arg);
        return 2;
      }
      dlight_shadows = value < 0 ? 0 : (value > 2 ? 2 : (int)value);
    } else if (!strcmp(argv[i], "--voip")) {
      voip_enabled = 1;
    } else if (!strcmp(argv[i], "--no-voip")) {
      voip_enabled = 0;
    } else if (!strcmp(argv[i], "--script") && i + 1 < argc) {
      script_spec = argv[++i];
    } else if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) {
      screenshot_path = argv[++i];
    } else if (!strcmp(argv[i], "--host")) {
      if (i + 1 >= argc || swat3_net_parse_port(argv[++i], &host_port) != 0) {
        fprintf(stderr, "swat3port: --host requires a port from 1 to 65535\n");
        return 2;
      }
    } else if (!strcmp(argv[i], "--host-players")) {
      if (i + 1 >= argc || parse_u64(argv[++i], &host_players) != 0 ||
          host_players < 2 || host_players > SWAT3_NET_MAX_PLAYERS) {
        fprintf(stderr, "swat3port: --host-players requires 2 to 10\n");
        return 2;
      }
    } else if (!strcmp(argv[i], "--mp-mode") && i + 1 < argc) {
      const char *m = argv[++i];
      has_mp_mode = 1;
      if (!strcmp(m, "coop")) mp_mode = SWAT3_MP_COOP;
      else if (!strcmp(m, "team_coop") || !strcmp(m, "team-coop")) mp_mode = SWAT3_MP_TEAM_COOP;
      else if (!strcmp(m, "dm") || !strcmp(m, "deathmatch")) mp_mode = SWAT3_MP_DEATHMATCH;
      else if (!strcmp(m, "tdm") || !strcmp(m, "team_dm") || !strcmp(m, "team-dm"))
        mp_mode = SWAT3_MP_TEAM_DEATHMATCH;
      else if (!strcmp(m, "lms") || !strcmp(m, "last_man_standing") || !strcmp(m, "last-man-standing"))
        mp_mode = SWAT3_MP_LAST_MAN_STANDING;
      else if (!strcmp(m, "barricaded") || !strcmp(m, "bs") ||
               !strcmp(m, "barricaded_suspects") || !strcmp(m, "barricaded-suspects"))
        mp_mode = SWAT3_MP_BARRICADED_SUSPECTS;
      else if (!strcmp(m, "vip") || !strcmp(m, "vip_escort") || !strcmp(m, "vip-escort"))
        mp_mode = SWAT3_MP_VIP_ESCORT;
      else if (!strcmp(m, "rd") || !strcmp(m, "rapid_deployment") || !strcmp(m, "rapid-deployment"))
        mp_mode = SWAT3_MP_RAPID_DEPLOYMENT;
      else if (!strcmp(m, "sag") || !strcmp(m, "smash_and_grab") || !strcmp(m, "smash-and-grab"))
        mp_mode = SWAT3_MP_SMASH_AND_GRAB;
      else {
        fprintf(stderr, "swat3port: invalid --mp-mode '%s'\n", m);
        return 2;
      }
    } else if (!strcmp(argv[i], "--mp-max-score") && i + 1 < argc) {
      uint64_t sc_val = 0;
      if (parse_u64(argv[++i], &sc_val) != 0 || sc_val > 999) {
        fprintf(stderr, "swat3port: --mp-max-score requires 0..999\n");
        return 2;
      }
      mp_max_score = (int16_t)sc_val;
    } else if (!strcmp(argv[i], "--mp-time-limit") && i + 1 < argc) {
      uint64_t tl_val = 0;
      if (parse_u64(argv[++i], &tl_val) != 0 || tl_val > 36000) {
        fprintf(stderr, "swat3port: --mp-time-limit requires 0..36000\n");
        return 2;
      }
      mp_time_limit = (uint16_t)tl_val;
    } else if (!strcmp(argv[i], "--mp-lives") && i + 1 < argc) {
      uint64_t lv_val = 0;
      if (parse_u64(argv[++i], &lv_val) != 0 || lv_val > 50) {
        fprintf(stderr, "swat3port: --mp-lives requires 0..50\n");
        return 2;
      }
      mp_lives = (uint8_t)lv_val;
    } else if (!strcmp(argv[i], "--mp-life-support")) {
      mp_flags |= SWAT3_MP_FLAG_LIFE_SUPPORT;
    } else if (!strcmp(argv[i], "--mp-assumable-ai")) {
      mp_flags |= SWAT3_MP_FLAG_ASSUMABLE_AI;
    } else if (!strcmp(argv[i], "--mp-career-10")) {
      mp_career_10 = 1u;
      mp_flags |= SWAT3_MP_FLAG_CAREER_10;
    } else if (!strcmp(argv[i], "--mp-model") && i + 1 < argc) {
      mp_model_id = argv[++i];
    } else if (!strcmp(argv[i], "--input-buffer")) {
      if (i + 1 >= argc || parse_u64(argv[++i], &input_buffer) != 0 ||
          input_buffer > SWAT3_NET_MAX_INPUT_BUFFER) {
        fprintf(stderr, "swat3port: --input-buffer requires 0 to %u ticks\n",
                SWAT3_NET_MAX_INPUT_BUFFER);
        return 2;
      }
      has_input_buffer = 1;
    } else if (!strcmp(argv[i], "--join")) {
      if (i + 1 >= argc) {
        fprintf(stderr, "swat3port: --join requires an IPv4 address with an optional port\n");
        return 2;
      }
      join_spec = argv[++i];
    } else if (!strcmp(argv[i], "--render") && i + 1 < argc) {
      const char *v = argv[++i];
      if (!strcmp(v, "auto")) path = SWAT3_RENDER_AUTO;
      else if (!strcmp(v, "gles2")) path = SWAT3_RENDER_GLES2;
      else if (!strcmp(v, "soft")) path = SWAT3_RENDER_SOFT;
      else {
        fprintf(stderr, "swat3port: invalid --render value '%s'\n", v);
        return 2;
      }
    }
  }

  if (host_players && !has_mp_mode &&
      host_players != SWAT3_NET_DEFAULT_PLAYERS && host_players != SWAT3_NET_MAX_PLAYERS) {
    fprintf(stderr, "swat3port: --host-players requires 5 or 10 in co-op\n");
    return 2;
  }
  if (host_players && (!host_port || join_spec)) {
    fprintf(stderr, "swat3port: --host-players requires --host\n");
    return 2;
  }
  if (has_input_buffer && (!host_port || join_spec)) {
    fprintf(stderr, "swat3port: --input-buffer requires --host\n");
    return 2;
  }
  if (!host_players)
    host_players = SWAT3_NET_DEFAULT_PLAYERS;

  char join_ip[SWAT3_NET_IPV4_TEXT];
  uint16_t join_port = 0;
  if (join_spec && swat3_net_parse_endpoint(join_spec, join_ip, &join_port) != 0) {
    fprintf(stderr, "swat3port: --join requires an IPv4 address with an optional port from 1 to 65535\n");
    return 2;
  }

  printf("swat3port %s\ncomponents:", swat3_version());
  for (const char *const *c = swat3_components(); *c; c++)
    printf(" %s", *c);
  putchar('\n');

  struct app a;
  memset(&a, 0, sizeof a);
  a.start_wpn = SWAT3_NO_WEAPON;
  a.dirty = 1;
  const char *video_driver = SDL_getenv("SDL_VIDEODRIVER");
  const int headless = video_driver_is_headless(video_driver);
  a.fps_cap = headless ? 0u : fps_cap;
  const int interactive = !headless && !replay_ticks && !max_ticks;
  swat3_settings_defaults(&a.st);
  if (swat3_settings_load_ini(&a.st, settings_path) == 0)
    swat3_log(SWAT3_LOG_INFO, "settings", "loaded %s", settings_path);
  else
    swat3_log(SWAT3_LOG_WARN, "settings",
              "using built-in defaults (%s not found)", settings_path);
  /* Replay and timed test runs use their explicit/default INI in isolation. */
  if (!replay_ticks && !max_ticks &&
      swat3_settings_preferences_path(a.preferences_path) == 0 &&
      swat3_settings_load_preferences(&a.st, a.preferences_path) != 0)
    swat3_log(SWAT3_LOG_WARN, "settings", "using base settings after preferences read failure");
  if (flashlight_shadows >= 0)
    a.st.flashlight_shadows = flashlight_shadows;
  if (dlight_shadows >= 0)
    a.st.dlight_shadows = dlight_shadows;
  if (voip_enabled >= 0)
    a.st.voip_enabled = voip_enabled;
  if (gpu_world < 0) {
    gpu_world = (interactive && path != SWAT3_RENDER_SOFT) ? 1 : 0;
    if (gpu_world)
      gpu_world_auto = 1;
  }
  if (width && height) {
    a.st.window_w = width;
    a.st.window_h = height;
  }
  if (!gpu_world)
    gpu_actors = 0;

  a.net = swat3_net_create();

  char auto_gd[512] = "";
  if (!gamedata_dir && ((replay_ticks == 0 && max_ticks == 0) || pack_count ||
                       mod_count || weapon_key || scenario_name || career_prelude)) {
    const char *env_gd = getenv("SWAT3_GAMEDATA");
    if (env_gd && *env_gd) {
      gamedata_dir = env_gd;
    } else {
      const char *xdg = getenv("XDG_DATA_HOME");
      const char *home = getenv("HOME");
      if (xdg && *xdg)
        snprintf(auto_gd, sizeof auto_gd, "%s/swat3port/gamedata", xdg);
      else if (home && *home)
        snprintf(auto_gd, sizeof auto_gd, "%s/.local/share/swat3port/gamedata", home);
      if (auto_gd[0])
        gamedata_dir = auto_gd;
    }
  }

  if (!swat4_dir && a.st.swat4_gamedata[0])
    swat4_dir = a.st.swat4_gamedata;
  if (!swat4_dir && !replay_ticks && !max_ticks) {
    const char *env_s4 = getenv("SWAT4_GAMEDATA");
    if (env_s4 && *env_s4)
      swat4_dir = env_s4;
  }

  int game_ok = 0;
  const int quick_synthetic = quick_mission.enabled && !gamedata_dir && !swat4_dir &&
                              (!mission_name || strcmp(mission_name, "synthetic") == 0);
  if (quick_synthetic)
    mission_name = "synthetic";
  if ((gamedata_dir && *gamedata_dir) || (swat4_dir && *swat4_dir) || quick_synthetic) {
    const int skip_saved = no_saved_mods || replay_ticks || max_ticks;
    if (swat3_canvas_init(&a.canvas, (unsigned)a.st.window_w, (unsigned)a.st.window_h) == 0) {
      if (gamedata_dir && *gamedata_dir) {
        game_ok = (init_game_assets(&a, gamedata_dir, pack_paths, pack_count,
                                    mod_paths, mod_count, skip_saved) == 0);
      } else {
        game_ok = (swat3_sim_init(&a.sim, NULL) == 0);
      }
      if (game_ok && swat4_dir && *swat4_dir) {
        if (swat3_sim_mount_swat4(&a.sim, swat4_dir) != 0) {
          fprintf(stderr, "swat3port: failed to mount SWAT 4 Gold at '%s'\n", swat4_dir);
          swat3_sim_shutdown(&a.sim);
          swat3_canvas_free(&a.canvas);
          swat3_vfs_destroy(a.vfs);
          swat3_mods_free(&a.mods);
          swat3_net_destroy(a.net);
          return 2;
        }
      }
    }
    if (game_ok) {
      swat3_sim_set_difficulty(&a.sim, a.st.difficulty);
      swat3_sim_set_quick_mission(&a.sim, &quick_mission);
      if (career_prelude) {
        if (swat3_sim_prepend_campaign(&a.sim, career_prelude) != 0) {
          fprintf(stderr, "swat3port: --career-prelude requires unlisted missions, an explicit campaign, and a valid title\n");
          swat3_sim_shutdown(&a.sim);
          swat3_canvas_free(&a.canvas);
          swat3_vfs_destroy(a.vfs);
          swat3_mods_free(&a.mods);
          swat3_net_destroy(a.net);
          return 2;
        }
        swat3_log(SWAT3_LOG_INFO, "career", "%zu prelude missions, %zu total in %zu chapters",
                  a.sim.career_prelude_missions, swat3_sim_career_count(&a.sim), a.sim.nchapters);
      }
      swat3_tex_cache_init(&a.tc, a.vfs);
      if (swat4_dir && *swat4_dir)
        swat3_tex_cache_set_swat4(&a.tc, swat4_dir);
      swat3_ui_init(&a.ui);
      swat3_ui_set_net(&a.ui, a.net);
      if (a.sim.swat4_cat != NULL && !mission_name && !scenario_name) {
        for (size_t mi = 0; mi < a.sim.nmissions; mi++) {
          if (strcmp(a.sim.missions[mi].map_name, "SP-FoodWall") == 0) {
            a.ui.mission_cursor = mi;
            break;
          }
        }
        swat3_weapon_id s4_pri = swat3_weapon_find(&a.sim.weapons, "M4A1MG");
        if (s4_pri != SWAT3_NO_WEAPON) {
          a.ui.chosen_primary = s4_pri;
          a.sim.player.kit.primary_wpn = s4_pri;
        }
        swat3_weapon_id s4_sec = swat3_weapon_find(&a.sim.weapons, "ColtM1911HG");
        if (s4_sec != SWAT3_NO_WEAPON) {
          a.ui.chosen_sidearm = s4_sec;
          a.sim.player.kit.sidearm = s4_sec;
        }
      }
      if (a.mods.files.count)
        a.ui.mods = &a.mods;
      a.gamedata_dir = gamedata_dir;
      a.swat4_dir = swat4_dir;
      a.career_prelude = career_prelude;
      a.pack_paths = pack_paths;
      a.pack_count = pack_count;
      a.has_game = 1;
      if (a.sim.nmissions && !replay_ticks && !max_ticks) {
        char default_save[SWAT3_CAREER_PATH_SIZE];
        const char *save = career_save;
        if (!save && swat3_career_default_path(default_save, &a.sim) == 0)
          save = default_save;
        if (!save || swat3_ui_load_career(&a.ui, &a.sim, save) != 0) {
          a.ui.career.save_failed = 1;
          swat3_log(SWAT3_LOG_WARN, "career", "progress save is unavailable");
        }
      }
      if (cli_movie) {
        swat3_ui_queue_movie(&a.ui, cli_movie, SWAT3_UI_MAIN_MENU);
      } else if (!a.sim.swat4_cat && !career_prelude && !mission_name &&
                 !scenario_name && !screen_arg && !host_port && !join_spec &&
                 !max_ticks && !replay_ticks && a.vfs) {
        if (swat3_vfs_has_basename(a.vfs, "sierra.avi") &&
            swat3_vfs_has_basename(a.vfs, "swat_intro.avi"))
          swat3_ui_queue_movie_pair(&a.ui, "sierra.avi", "swat_intro.avi", SWAT3_UI_MAIN_MENU);
        else if (swat3_vfs_has_basename(a.vfs, "swat_intro.avi"))
          swat3_ui_queue_movie(&a.ui, "swat_intro.avi", SWAT3_UI_MAIN_MENU);
      }
      a.start_mission = mission_name;
      a.start_scenario = scenario_name;
      a.start_entry = cli_entry;
      a.start_seed = has_seed ? cli_seed : 0u;
      a.ui.entry_cursor = cli_entry;
      if (has_seed) {
        a.sim.configured_spawn_seed = cli_seed;
        a.ui.launch_seed = cli_seed;
      }
      a.script = script_spec;
      a.start_flashlight = start_fl;
      if (weapon_key) {
        swat3_weapon_id id = swat3_weapon_find(&a.sim.weapons, weapon_key);
        const struct swat3_weapon *gun = swat3_weapon_get(&a.sim.weapons, id);
        if (!gun) {
          fprintf(stderr, "swat3port: unknown weapon '%s'\n", weapon_key);
          swat3_sim_shutdown(&a.sim);
          swat3_tex_cache_free(&a.tc);
          swat3_canvas_free(&a.canvas);
          swat3_vfs_destroy(a.vfs);
          swat3_mods_free(&a.mods);
          swat3_net_destroy(a.net);
          return 2;
        }
        a.start_wpn = id;
        if (gun->gun_class == SWAT3_GUN_PISTOL) {
          a.ui.chosen_sidearm = id;
          a.sim.player.kit.sidearm = id;
        } else {
          a.ui.chosen_primary = id;
          a.sim.player.kit.primary_wpn = id;
        }
      }
      if (scenario_name) {
        if (swat3_sim_load_scenario(&a.sim, scenario_name, cli_entry, a.start_seed) != 0) {
          fprintf(stderr, "swat3port: failed to load scenario '%s'\n", scenario_name);
          swat3_sim_shutdown(&a.sim);
          swat3_tex_cache_free(&a.tc);
          swat3_canvas_free(&a.canvas);
          swat3_vfs_destroy(a.vfs);
          swat3_mods_free(&a.mods);
          swat3_net_destroy(a.net);
          return 2;
        }
        a.ui.screen = SWAT3_UI_IN_GAME;
        swat3_sim_set_deployment_view(&a.sim, a.start_wpn, start_fl);
      } else if (mission_name) {
        if (swat3_sim_load_mission_ex(&a.sim, mission_name, cli_entry, a.start_seed) == 0) {
          a.ui.screen = SWAT3_UI_IN_GAME;
          swat3_sim_set_deployment_view(&a.sim, a.start_wpn, start_fl);
        }
      }
      if (screen_arg) {
        a.ui.screen = parse_screen_name(screen_arg);
        if (a.ui.screen == SWAT3_UI_MODS)
          swat3_ui_open_mods(&a.ui, SWAT3_UI_MAIN_MENU);
      }
      swat3_log(SWAT3_LOG_INFO, "vfs", "mounted gamedata '%s' (%zu missions)",
                quick_synthetic ? "synthetic" : gamedata_dir ? gamedata_dir : swat4_dir,
                a.sim.nmissions);
    } else {
      swat3_canvas_free(&a.canvas);
      swat3_vfs_destroy(a.vfs);
      swat3_mods_free(&a.mods);
      a.vfs = NULL;
    }
  }

  if (!a.has_game && (pack_count || mod_count || weapon_key || scenario_name || career_prelude)) {
    fprintf(stderr, "swat3port: mission pack, weapon, scenario, mod, and career prelude options require loadable game data\n");
    swat3_net_destroy(a.net);
    return 2;
  }
  if (quick_mission.enabled && (!a.has_game || (mission_name && !a.sim.loaded))) {
    fprintf(stderr, "swat3port: Quick Mission could not load its mission or game data\n");
    if (a.has_game) {
      swat3_sim_shutdown(&a.sim);
      swat3_tex_cache_free(&a.tc);
      swat3_canvas_free(&a.canvas);
      swat3_vfs_destroy(a.vfs);
      swat3_mods_free(&a.mods);
    }
    swat3_net_destroy(a.net);
    return 2;
  }

  if (a.net && (host_port > 0 || join_spec)) {
    if (host_port > 0) {
      const int mp_custom = has_mp_mode || mp_max_score > 0 || mp_time_limit > 0 ||
                            mp_lives > 0 || mp_flags != 0 || mp_career_10 || mp_model_id;
      if (mp_career_10 && a.has_game && !a.sim.loaded && !scenario_name && !mission_name) {
        size_t snode = swat3_mp_career_start_node(a.sim.mp_cat);
        int sc_idx = swat3_mp_career_scenario_index(&a.sim, snode);
        if (sc_idx >= 0 && (size_t)sc_idx < a.sim.nscenario_defs)
          (void)swat3_sim_load_scenario(&a.sim, a.sim.scenario_defs[sc_idx].vpath, cli_entry, a.start_seed);
      }
      if (a.has_game && !a.sim.loaded && !mission_name) {
        const char *map = a.sim.nmissions ? a.sim.missions[0].map_name : "synthetic";
        (void)swat3_sim_load_mission_ex(&a.sim, map, cli_entry, a.start_seed);
      }
      if (!mp_custom && host_players == SWAT3_NET_MAX_PLAYERS &&
          (!a.has_game || swat3_sim_prepare_ten_player_coop(&a.sim) != 0)) {
        fprintf(stderr, "swat3port: this mission entry has no ten-player deployment\n");
        if (a.has_game) {
          swat3_sim_shutdown(&a.sim);
          swat3_tex_cache_free(&a.tc);
          swat3_canvas_free(&a.canvas);
          swat3_vfs_destroy(a.vfs);
          swat3_mods_free(&a.mods);
        }
        swat3_net_destroy(a.net);
        return 2;
      }
      if (a.has_game && a.sim.loaded && mp_custom) {
        (void)swat3_mp_configure(&a.sim, (enum swat3_sim_mp_mode)mp_mode, (int)host_players,
                                 mp_max_score, mp_time_limit, mp_lives, mp_flags);
        if (mp_career_10)
          a.sim.mp.career_node = (uint8_t)swat3_mp_career_start_node(a.sim.mp_cat);
        if (mp_model_id) {
          int midx = swat3_mp_model_find(a.sim.mp_cat, mp_model_id);
          if (midx >= 0)
            (void)swat3_mp_apply_slot_model(&a.sim, 0, (uint8_t)midx);
        }
      }
      if (!a.has_game || !a.sim.loaded) {
        swat3_log(SWAT3_LOG_WARN, "net", "could not load a mission to host");
      } else if (swat3_net_host_buffered(a.net, host_port, (int)host_players, mp_mode,
                                          a.sim.loaded_map, (unsigned)input_buffer) == 0) {
        a.ui.local_slot = 0;
        a.ui.mp_gamemode = (uint8_t)mp_mode;
        a.ui.mp_career_10 = mp_career_10;
        swat3_ui_set_hud_mode(&a.ui,
                              (mp_mode == SWAT3_MP_DEATHMATCH || mp_mode == SWAT3_MP_LAST_MAN_STANDING) ? 1
                              : (swat3_mp_is_team_mode((enum swat3_sim_mp_mode)mp_mode) ? 2 : 0),
                              0);
        a.ui.screen = SWAT3_UI_IN_GAME;
        swat3_log(SWAT3_LOG_INFO, "net", "hosting %u-player %s on TCP :%u",
                  (unsigned)host_players, swat3_net_gamemode_name(mp_mode), host_port);
        if (input_buffer)
          swat3_log(SWAT3_LOG_INFO, "net", "co-op input buffer is %u ticks", (unsigned)input_buffer);
      }
    } else if (join_spec) {
      const int join_result = swat3_net_join(a.net, join_ip, join_port);
      if (join_result == 0) {
        swat3_ui_note_join(&a.ui, join_ip, join_port);
        a.ui.local_slot = swat3_net_assigned_slot(a.net);
        const char *map = mission_name ? mission_name :
                          a.sim.nmissions ? a.sim.missions[0].map_name : "synthetic";
        if (a.has_game && a.sim.loaded == 0 &&
            swat3_sim_load_mission_ex(&a.sim, map, cli_entry, a.start_seed) == 0)
          a.ui.screen = SWAT3_UI_IN_GAME;
        swat3_log(SWAT3_LOG_INFO, "net", "joined %s:%u", join_ip, join_port);
      } else {
        swat3_log(SWAT3_LOG_WARN, "net", "%s %s:%u",
                  join_result == SWAT3_NET_TIMED_OUT ? "connection timed out to" : "connect failed to",
                  join_ip, join_port);
      }
    }
  }

  if (swat3_platform_init() != 0)
    return 1;
  const char *actual_drv = SDL_GetCurrentVideoDriver();
  if (actual_drv && (!strcmp(actual_drv, "dummy") || !strcmp(actual_drv, "offscreen"))) {
    if (gpu_world_auto) {
      gpu_world = 0;
    }
  }
  if (swat3_platform_open_window(a.st.window_w, a.st.window_h, a.st.fullscreen) != 0) {
    if (!a.st.fullscreen || swat3_platform_open_window(a.st.window_w, a.st.window_h, 0) != 0) {
      swat3_platform_shutdown();
      return 1;
    }
    a.st.fullscreen = 0;
    swat3_log(SWAT3_LOG_WARN, "settings", "starting windowed after fullscreen initialization failed");
  }
  sync_text_input(&a);

  a.screenshot_path = screenshot_path;
  a.ren = swat3_renderer_create(path, swat3_platform_window(),
                                (unsigned)a.st.window_w, (unsigned)a.st.window_h);
  if (!a.ren) {
    swat3_platform_shutdown();
    return 1;
  }
  swat3_scene_test_pattern(&a.scene, (unsigned)a.st.window_w,
                           (unsigned)a.st.window_h);
  if (a.has_game) {
    a.scene.fb = a.canvas.fb;
    if (world_percent < 100) {
      const unsigned render_w = (a.canvas.w * world_percent + 99) / 100;
      const unsigned render_h = (a.canvas.h * world_percent + 99) / 100;
      if (swat3_canvas_init(&a.world_canvas, render_w, render_h) != 0)
        swat3_log(SWAT3_LOG_WARN, "render", "scaled world buffer unavailable");
    }
    if (gpu_world) {
      struct swat3_canvas *world = a.world_canvas.fb ? &a.world_canvas : &a.canvas;
      a.gpu_world = swat3_gpu_world_create(world->w, world->h);
      world->gpu_world = a.gpu_world;
      world->gpu_dynamic_active = (a.gpu_world != NULL && gpu_actors) ? 1 : 0;
      if (profile)
        swat3_gpu_world_enable_profiling(a.gpu_world);
      if (!a.gpu_world)
        swat3_log(SWAT3_LOG_WARN, "gpu-world", "ES3 unavailable, using CPU");
    }
  }

  if (profile)
    a.profile.frequency = SDL_GetPerformanceFrequency();
  struct swat3_loop_callbacks cb = { &a, on_tick, on_render };
  if (a.has_game) {
    a.audio = swat3_audio_create(a.vfs);
    if (swat4_dir && *swat4_dir)
      (void)swat3_audio_mount_swat4(a.audio, swat4_dir);
    if (profile)
      swat3_audio_enable_callback_stats(a.audio);
    swat3_audio_set_volumes(a.audio, a.st.sound_volume, a.st.music_volume, a.st.dialog_volume);
    /* Failed open selects audio_update's silent tick clock for captions. */
    (void)swat3_audio_open(a.audio);
    a.sim.sound_sink = swat3_audio_event;
    a.sim.sound_ctx = a.audio;
    a.sim.scene_sink = swat3_audio_scene_event;
    a.sim.scene_ready = swat3_audio_scene_ready;
    a.sim.scene_ctx = a.audio;
    if (a.ui.screen == SWAT3_UI_IN_GAME && a.sim.radio_log[3][0])
      swat3_audio_event(a.audio, SWAT3_SA_RADIO, a.sim.player.pos, -1, a.sim.radio_log[3]);
  }
  int rc;
  if (a.has_game) {
    swat3_ui_prewarm_mission(&a.ui, &a.sim, &a.tc, a.gpu_world);
    swat3_audio_prewarm_mission(a.audio, &a.sim, app_audio_playing(&a));
  }
  if (profile)
    a.profile.started = SDL_GetPerformanceCounter();
  if (replay_ticks) {
    uint64_t h[2] = { 0, 0 };
    a.replay = 1;
    swat3_platform_set_event_sink(NULL, NULL);
    for (int run = 0; run < 2; run++) {
      a.profile.last_game_present = 0;
      a.pending_key_actions = a.pending_pad_actions = 0;
      a.pending_key_melee = a.pending_pad_melee = 0;
      if (a.has_game && a.start_scenario) {
        if (swat3_sim_load_scenario(&a.sim, a.start_scenario,
                                    a.start_entry, a.start_seed) == 0) {
          a.ui.screen = SWAT3_UI_IN_GAME;
          swat3_sim_set_deployment_view(&a.sim, a.start_wpn, a.start_flashlight);
        }
      } else if (a.has_game && a.start_mission) {
        if (swat3_sim_load_mission_ex(&a.sim, a.start_mission,
                                      a.start_entry, a.start_seed) == 0) {
          a.ui.screen = SWAT3_UI_IN_GAME;
          swat3_sim_set_deployment_view(&a.sim, a.start_wpn, a.start_flashlight);
        }
      }
      swat3_ui_prewarm_mission(&a.ui, &a.sim, &a.tc, a.gpu_world);
      swat3_audio_prewarm_mission(a.audio, &a.sim, app_audio_playing(&a));
      swat3_replay_init(&a.replay_hash);
      a.replay_hashed = 0;
      swat3_input_init(&a.st);
      rc = swat3_platform_run_loop(&cb, replay_ticks);
      h[run] = swat3_replay_digest(&a.replay_hash);
      swat3_input_shutdown();
      if (rc == 0 && a.replay_hashed != replay_ticks)
        rc = -1;
      if (rc != 0)
        break;
    }
    swat3_log(SWAT3_LOG_INFO, "replay",
              "%llu ticks: run1=%016llx run2=%016llx %s",
              (unsigned long long)replay_ticks,
              (unsigned long long)h[0], (unsigned long long)h[1],
              h[0] == h[1] ? "MATCH" : "DIVERGENCE");
    if (rc == 0 && h[0] != h[1])
      rc = -1;
  } else {
    a.replay = 0;
    a.ui.defer_deployment = 1;
    swat3_input_init(&a.st);
    swat3_platform_set_event_sink(on_sdl_event, &a);
    swat3_platform_set_relative_mouse(a.has_game ? (a.ui.screen == SWAT3_UI_IN_GAME) : 1);
    a.last_rel_mouse = a.has_game ? (a.ui.screen == SWAT3_UI_IN_GAME) : 1;
    rc = swat3_platform_run_loop(&cb, max_ticks);
    swat3_input_shutdown();
  }

  if (a.profile.frequency)
    report_profile(&a);

  if (screenshot_path && *screenshot_path && rc == 0) {
    if (a.has_game) {
      swat3_ui_render_world(&a.ui, &a.sim, &a.st, &a.canvas,
                            a.world_canvas.fb ? &a.world_canvas : NULL, &a.tc,
                            swat3_audio_sprite_state(a.audio, &a.sim));
      a.scene.fb = a.canvas.fb;
    }
    if (swat3_renderer_draw(a.ren, &a.scene) == 0) {
      size_t npx = (size_t)a.st.window_w * (size_t)a.st.window_h;
      uint32_t *rb = malloc(npx * sizeof *rb);
      if (rb && swat3_renderer_readback(a.ren, rb, npx) == 0) {
        if (swat3_write_png(screenshot_path, rb,
                            (unsigned)a.st.window_w, (unsigned)a.st.window_h) == 0)
          swat3_log(SWAT3_LOG_INFO, "screenshot", "wrote %s (%dx%d)",
                    screenshot_path, a.st.window_w, a.st.window_h);
      }
      free(rb);
    }
  }

  if (a.movie) {
    swat3_movie_close(a.movie);
    a.movie = NULL;
  }
  swat3_audio_destroy(a.audio);
  swat3_gpu_world_destroy(a.gpu_world);
  swat3_canvas_free(&a.world_canvas);
  swat3_net_destroy(a.net);
  if (a.has_game) {
    swat3_tex_cache_free(&a.tc);
    swat3_sim_shutdown(&a.sim);
    swat3_canvas_free(&a.canvas);
    swat3_vfs_destroy(a.vfs);
    swat3_mods_free(&a.mods);
  }
  struct swat3_renderer_present present = swat3_renderer_teardown(a.ren);
  /* Drop presentation/sim roots as well as freeing their ownership above. */
  swat3_platform_set_event_sink(NULL, NULL);
  memset(&a, 0, sizeof a);
  if (lsan_check) swat3_lsan_engine_check("swat3port");
  swat3_renderer_destroy_present(&present);
  swat3_platform_close_window();
  swat3_platform_shutdown();
  return rc == 0 ? 0 : 1;
}
