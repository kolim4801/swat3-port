/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat3port engine entry point — full playable C11 SWAT 3: Tactical GOTY port. */
#include <SDL2/SDL.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/core.h"
#include "core/log.h"
#include "core/lsan.h"
#include "core/loop.h"
#include "core/replay.h"
#include "core/settings.h"
#include "input/input.h"
#include "net/net.h"
#include "platform/platform.h"
#include "render/raster3d.h"
#include "render/render.h"
#include "sa/audio.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

struct app {
  struct swat3_settings st;
  struct swat3_renderer *ren;
  struct swat3_scene scene;

  int has_game;
  struct swat3_vfs *vfs;
  struct swat3_sim sim;
  struct swat3_ui ui;
  struct swat3_canvas canvas;
  struct swat3_tex_cache tc;
  struct swat3_net *net;
  struct swat3_audio *audio;
  int dirty;
  enum swat3_ui_screen drawn_screen;
  uint64_t drawn_tick;

  uint32_t pending_ext_actions;
  const char *start_mission;
  const char *script;
  int start_flashlight;
  swat3_weapon_id start_wpn;

  int replay;
  struct swat3_replay replay_hash;
  uint64_t replay_hashed;
  int last_rel_mouse;
};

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
  e.cbutton.button = (Uint8)button;
  swat3_input_sdl_event(NULL, &e);
}

static void replay_pad_axis(int axis, int value)
{
  SDL_Event e;
  SDL_zero(e);
  e.type = SDL_CONTROLLERAXISMOTION;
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
  SDL_bool want = (a->has_game && a->ui.screen == SWAT3_UI_EDIT_OFFICER)
                ? SDL_TRUE : SDL_FALSE;
  if (SDL_IsTextInputActive() != want) {
    if (want)
      SDL_StartTextInput();
    else
      SDL_StopTextInput();
  }
}

static void on_sdl_event(void *ctx, const void *sdl_ev)
{
  struct app *a = ctx;
  const SDL_Event *e = sdl_ev;
  if (!a->has_game) {
    swat3_input_sdl_event(NULL, sdl_ev);
    return;
  }

  int shell = swat3_ui_in_shell(&a->ui);
  enum swat3_ui_screen before = a->ui.screen;
  int selected = a->ui.selected_idx;
  int consumed = shell;
  int activate = 0;

  if (e->type == SDL_KEYDOWN &&
      (!e->key.repeat ||
       (a->ui.screen == SWAT3_UI_EDIT_OFFICER &&
        (e->key.keysym.scancode == SDL_SCANCODE_BACKSPACE ||
         e->key.keysym.scancode == SDL_SCANCODE_DELETE)))) {
    a->pending_ext_actions |=
        swat3_ui_key_nav(&a->ui, &a->sim, &a->st, (int)e->key.keysym.scancode);
    activate = e->key.keysym.scancode == SDL_SCANCODE_RETURN;
    a->dirty = 1;
  } else if (e->type == SDL_TEXTINPUT) {
    if (swat3_ui_text_input(&a->ui, e->text.text)) {
      consumed = 1;
      a->dirty = 1;
    }
  } else if (e->type == SDL_CONTROLLERBUTTONDOWN) {
    uint32_t actions = 0;
    consumed = swat3_ui_pad_nav(&a->ui, &a->sim, &a->st, e->cbutton.button, &actions);
    a->pending_ext_actions |= actions;
    activate = e->cbutton.button == SDL_CONTROLLER_BUTTON_A ||
               e->cbutton.button == SDL_CONTROLLER_BUTTON_START;
    a->dirty = 1;
  } else if (e->type == SDL_FINGERDOWN) {
    /* D-004: menus-only touch */
    activate = swat3_ui_pointer_tap(&a->ui, &a->sim, &a->st, e->tfinger.x, e->tfinger.y);
    a->dirty |= activate;
  } else if (e->type == SDL_MOUSEBUTTONDOWN && e->button.button == SDL_BUTTON_LEFT) {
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
  if (shell && (activate || before != a->ui.screen || selected != a->ui.selected_idx))
    swat3_audio_menu(a->audio, activate || before != a->ui.screen);
  if (shell != swat3_ui_in_shell(&a->ui)) {
    swat3_input_clear();
    a->pending_ext_actions = 0;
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

static void on_tick(void *ctx, uint64_t tickno)
{
  struct app *a = ctx;
  if (a->replay)
    replay_script(tickno);

  struct swat3_input_state in;
  if (swat3_input_tick(&in) != 0)
    return;
  in.actions |= a->pending_ext_actions;
  a->pending_ext_actions = 0;

  if (a->has_game) {
    int want_rel = (a->ui.screen == SWAT3_UI_IN_GAME && !a->replay);
    if (want_rel != a->last_rel_mouse) {
      swat3_platform_set_relative_mouse(want_rel);
      a->last_rel_mouse = want_rel;
    }

    if (a->ui.screen == SWAT3_UI_IN_GAME) {
      apply_walkthrough_script(a, tickno, &in);
      if (a->net && swat3_net_mode(a->net) != SWAT3_NET_OFF) {
        enum swat3_net_mode nm = swat3_net_mode(a->net);
        struct swat3_sim_snapshot snap;
        if (nm == SWAT3_NET_HOST) {
          swat3_sim_export_snapshot(&a->sim, &snap);
          swat3_net_set_host_snapshot(a->net, &snap, sizeof snap);
        }

        struct swat3_replay rh;
        swat3_replay_init(&rh);
        swat3_sim_mix_replay(&a->sim, &rh);
        uint64_t pre_hash = swat3_replay_digest(&rh);
        uint64_t lock_tick = a->sim.tick + 1u;

        struct swat3_net_frame nf;
        if (swat3_net_step_tick(a->net, lock_tick, &in, pre_hash, &nf) == 0) {
          int sync_ok = 1;
          if (nm == SWAT3_NET_CLIENT) {
            int pop_rc = swat3_net_pop_join_snapshot(a->net, &snap, sizeof snap);
            if (pop_rc < 0) {
              sync_ok = 0;
            } else if (pop_rc > 0) {
              if (swat3_sim_import_snapshot(&a->sim, &snap) != 0) {
                sync_ok = 0;
              } else {
                a->ui.local_slot = swat3_net_assigned_slot(a->net);
                swat3_replay_init(&rh);
                swat3_sim_mix_replay(&a->sim, &rh);
                pre_hash = swat3_replay_digest(&rh);
              }
            }
            if (!sync_ok || pre_hash != nf.state_hash) {
              swat3_log(SWAT3_LOG_ERROR, "net",
                        "lockstep desync at tick %llu (%016llx != %016llx); disconnecting",
                        (unsigned long long)nf.tickno,
                        (unsigned long long)pre_hash,
                        (unsigned long long)nf.state_hash);
              swat3_net_disconnect(a->net);
              a->ui.local_slot = 0;
              a->ui.screen = SWAT3_UI_MULTIPLAYER;
              snprintf(a->ui.mp_status, sizeof a->ui.mp_status,
                       "Disconnected: lockstep state mismatch with host");
              sync_ok = 0;
            }
          }
          if (sync_ok) {
            struct swat3_input_state coop_slots[SWAT3_NET_MAX_PLAYERS];
            memset(coop_slots, 0, sizeof coop_slots);
            for (int s = 0; s < SWAT3_NET_MAX_PLAYERS; s++) {
              coop_slots[s].actions = nf.slots[s].actions;
              coop_slots[s].move_x  = nf.slots[s].move_x;
              coop_slots[s].move_y  = nf.slots[s].move_y;
              coop_slots[s].look_dx = nf.slots[s].look_dx;
              coop_slots[s].look_dy = nf.slots[s].look_dy;
            }
            swat3_sim_step_coop(&a->sim, nf.active_mask, coop_slots,
                                SWAT3_NET_MAX_PLAYERS);
          }
        } else if (nm == SWAT3_NET_CLIENT) {
          swat3_log(SWAT3_LOG_WARN, "net", "lost connection to lockstep host");
          swat3_net_disconnect(a->net);
          a->ui.local_slot = 0;
          a->ui.screen = SWAT3_UI_MULTIPLAYER;
          snprintf(a->ui.mp_status, sizeof a->ui.mp_status,
                   "Disconnected: connection to host lost");
        } else {
          swat3_sim_step(&a->sim, &in);
        }
      } else {
        swat3_sim_step(&a->sim, &in);
      }
    } else {
      apply_walkthrough_script(a, tickno, &in);
    }
  }

  if (a->has_game && !a->replay && a->ui.screen == SWAT3_UI_IN_GAME &&
      (!a->net || swat3_net_mode(a->net) == SWAT3_NET_OFF) &&
      (a->sim.score.mission_complete || a->sim.player.health <= 0)) {
    a->ui.screen = SWAT3_UI_DEBRIEF;
    a->ui.selected_idx = 0;
    a->ui.nbtns = 0;
    swat3_input_clear();
  }
  if (a->has_game) {
    swat3_audio_update(a->audio, &a->sim, a->ui.screen == SWAT3_UI_IN_GAME,
                       a->ui.local_slot);
    snprintf(a->ui.radio_caption,sizeof a->ui.radio_caption,"%s",swat3_audio_caption(a->audio));
  }

  if (a->replay) {
    swat3_replay_mix_tick(&a->replay_hash, tickno, in.actions,
                          in.move_x, in.move_y, in.look_dx, in.look_dy);
    if (a->has_game && a->ui.screen == SWAT3_UI_IN_GAME)
      swat3_sim_mix_replay(&a->sim, &a->replay_hash);
    a->replay_hashed++;
  }
}

static void on_render(void *ctx, double alpha)
{
  (void)alpha;
  struct app *a = ctx;
  if (a->has_game && !a->dirty && a->drawn_screen == a->ui.screen &&
      (swat3_ui_in_shell(&a->ui) || a->drawn_tick == a->sim.tick))
    return;
  if (a->has_game) {
    swat3_ui_render(&a->ui, &a->sim, &a->st, &a->canvas, &a->tc);
    a->scene.fb = a->canvas.fb;
  }
  if (swat3_renderer_draw(a->ren, &a->scene) != 0 ||
      swat3_renderer_present(a->ren) != 0) {
    swat3_log(SWAT3_LOG_WARN, "render", "frame dropped (draw/present)");
  } else {
    a->dirty = 0;
    a->drawn_screen = a->ui.screen;
    a->drawn_tick = a->sim.tick;
  }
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

static enum swat3_ui_screen parse_screen_name(const char *s)
{
  if (!strcmp(s, "briefing"))    return SWAT3_UI_MISSION_SELECT;
  if (!strcmp(s, "armory"))      return SWAT3_UI_ARMORY;
  if (!strcmp(s, "multiplayer")) return SWAT3_UI_MULTIPLAYER;
  if (!strcmp(s, "options"))     return SWAT3_UI_OPTIONS;
  if (!strcmp(s, "debrief"))     return SWAT3_UI_DEBRIEF;
  if (!strcmp(s, "ingame"))      return SWAT3_UI_IN_GAME;
  return SWAT3_UI_MAIN_MENU;
}

static int mount_mods(struct swat3_vfs *vfs, const char *const *paths, size_t count)
{
  for (size_t i = 0; i < count; i++) {
    if (swat3_vfs_mount_zip(vfs, paths[i]) != 0) {
      fprintf(stderr, "swat3port: cannot mount mod '%s'\n", paths[i]);
      return -1;
    }
  }
  return 0;
}

int main(int argc, char **argv)
{
  uint64_t max_ticks = 0;
  uint64_t replay_ticks = 0;
  const char *settings_path = "config/defaults/settings.ini";
  const char *gamedata_dir = NULL;
  const char *mission_name = NULL;
  const char *screen_arg = NULL;
  const char *screenshot_path = NULL;
  const char *script_spec = NULL;
  const char *join_spec = NULL;
  uint16_t host_port = 0;
  int start_fl = 0;
  int lsan_check = 0;
  const char *weapon_key = NULL, *mod_paths[32];
  size_t mod_count = 0;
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
    } else if (!strcmp(argv[i], "--settings") && i + 1 < argc) {
      settings_path = argv[++i];
    } else if (!strcmp(argv[i], "--gamedata") && i + 1 < argc) {
      gamedata_dir = argv[++i];
    } else if (!strcmp(argv[i], "--mission") && i + 1 < argc) {
      mission_name = argv[++i];
    } else if (!strcmp(argv[i], "--screen") && i + 1 < argc) {
      screen_arg = argv[++i];
    } else if (!strcmp(argv[i], "--weapon") && i + 1 < argc) {
      weapon_key = argv[++i];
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
    } else if (!strcmp(argv[i], "--script") && i + 1 < argc) {
      script_spec = argv[++i];
    } else if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) {
      screenshot_path = argv[++i];
    } else if (!strcmp(argv[i], "--host") && i + 1 < argc) {
      host_port = (uint16_t)atoi(argv[++i]);
    } else if (!strcmp(argv[i], "--join") && i + 1 < argc) {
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

  printf("swat3port %s\ncomponents:", swat3_version());
  for (const char *const *c = swat3_components(); *c; c++)
    printf(" %s", *c);
  putchar('\n');

  struct app a;
  memset(&a, 0, sizeof a);
  a.start_wpn = SWAT3_NO_WEAPON;
  a.dirty = 1;
  swat3_settings_defaults(&a.st);
  if (swat3_settings_load_ini(&a.st, settings_path) == 0)
    swat3_log(SWAT3_LOG_INFO, "settings", "loaded %s", settings_path);
  else
    swat3_log(SWAT3_LOG_WARN, "settings",
              "using built-in defaults (%s not found)", settings_path);

  a.net = swat3_net_create();

  char auto_gd[512] = "";
  if (!gamedata_dir && ((replay_ticks == 0 && max_ticks == 0) || mod_count || weapon_key)) {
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

  if (gamedata_dir && *gamedata_dir) {
    a.vfs = swat3_vfs_create();
    if (a.vfs && swat3_vfs_mount_gamedata(a.vfs, gamedata_dir) == 0 &&
        mount_mods(a.vfs, mod_paths, mod_count) == 0 &&
        swat3_canvas_init(&a.canvas, (unsigned)a.st.window_w,
                          (unsigned)a.st.window_h) == 0 &&
        swat3_sim_init(&a.sim, a.vfs) == 0) {
      swat3_tex_cache_init(&a.tc, a.vfs);
      swat3_ui_init(&a.ui);
      swat3_ui_set_net(&a.ui, a.net);
      a.has_game = 1;
      if (!mission_name && !host_port && !join_spec && !max_ticks && !replay_ticks)
        swat3_ui_movie_unavailable(&a.ui, "swat_intro.avi", SWAT3_UI_MAIN_MENU);
      a.start_mission = mission_name;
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
      if (mission_name) {
        if (swat3_sim_load_mission(&a.sim, mission_name) == 0) {
          a.ui.screen = SWAT3_UI_IN_GAME;
          swat3_sim_select_weapon(&a.sim, a.start_wpn);
          if (start_fl)
            a.sim.player.flashlight_on = 1;
        }
      }
      if (screen_arg)
        a.ui.screen = parse_screen_name(screen_arg);
      swat3_log(SWAT3_LOG_INFO, "vfs", "mounted gamedata '%s' (%zu missions)",
                gamedata_dir, a.sim.nmissions);
    } else {
      swat3_canvas_free(&a.canvas);
      swat3_vfs_destroy(a.vfs);
      a.vfs = NULL;
    }
  }

  if (!a.has_game && (mod_count || weapon_key)) {
    fprintf(stderr, "swat3port: weapon and mod options require loadable game data\n");
    swat3_net_destroy(a.net);
    return 2;
  }

  if (a.net && (host_port > 0 || join_spec)) {
    if (host_port > 0) {
      if (swat3_net_host(a.net, host_port, 5, SWAT3_MP_COOP,
                         mission_name ? mission_name : "MissionA") == 0) {
        a.ui.local_slot = 0;
        swat3_log(SWAT3_LOG_INFO, "net", "hosting Co-op on TCP :%u", host_port);
      }
    } else if (join_spec) {
      char ip[64] = "127.0.0.1";
      uint16_t jp = SWAT3_NET_DEFAULT_PORT;
      const char *col = strchr(join_spec, ':');
      if (col) {
        size_t il = (size_t)(col - join_spec);
        if (il < sizeof ip) {
          memcpy(ip, join_spec, il);
          ip[il] = '\0';
        }
        jp = (uint16_t)atoi(col + 1);
      } else {
        snprintf(ip, sizeof ip, "%s", join_spec);
      }
      if (swat3_net_join(a.net, ip, jp) == 0) {
        a.ui.local_slot = swat3_net_assigned_slot(a.net);
        if (a.has_game && a.sim.loaded == 0) {
          (void)swat3_sim_load_mission(&a.sim, mission_name ? mission_name : "MissionA");
          a.ui.screen = SWAT3_UI_IN_GAME;
        }
        swat3_log(SWAT3_LOG_INFO, "net", "joined %s:%u", ip, jp);
      }
    }
  }

  if (swat3_platform_init() != 0)
    return 1;
  if (swat3_platform_open_window(a.st.window_w, a.st.window_h, a.st.fullscreen) != 0) {
    swat3_platform_shutdown();
    return 1;
  }
  sync_text_input(&a);

  a.ren = swat3_renderer_create(path, swat3_platform_window(),
                                (unsigned)a.st.window_w, (unsigned)a.st.window_h);
  if (!a.ren) {
    swat3_platform_shutdown();
    return 1;
  }
  swat3_scene_test_pattern(&a.scene, (unsigned)a.st.window_w,
                           (unsigned)a.st.window_h);
  if (a.has_game)
    a.scene.fb = a.canvas.fb;

  struct swat3_loop_callbacks cb = { &a, on_tick, on_render };
  if (a.has_game) {
    a.audio = swat3_audio_create(a.vfs);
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
  if (replay_ticks) {
    uint64_t h[2] = { 0, 0 };
    a.replay = 1;
    swat3_platform_set_event_sink(NULL, NULL);
    for (int run = 0; run < 2; run++) {
      a.pending_ext_actions = 0;
      if (a.has_game && a.start_mission) {
        (void)swat3_sim_load_mission(&a.sim, a.start_mission);
        a.ui.screen = SWAT3_UI_IN_GAME;
        swat3_sim_select_weapon(&a.sim, a.start_wpn);
        if (a.start_flashlight)
          a.sim.player.flashlight_on = 1;
      }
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
    swat3_input_init(&a.st);
    swat3_platform_set_event_sink(on_sdl_event, &a);
    swat3_platform_set_relative_mouse(a.has_game ? (a.ui.screen == SWAT3_UI_IN_GAME) : 1);
    a.last_rel_mouse = a.has_game ? (a.ui.screen == SWAT3_UI_IN_GAME) : 1;
    rc = swat3_platform_run_loop(&cb, max_ticks);
    swat3_input_shutdown();
  }

  if (screenshot_path && *screenshot_path && rc == 0) {
    if (a.has_game) {
      swat3_ui_render(&a.ui, &a.sim, &a.st, &a.canvas, &a.tc);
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

  swat3_audio_destroy(a.audio);
  swat3_net_destroy(a.net);
  if (a.has_game) {
    swat3_tex_cache_free(&a.tc);
    swat3_sim_shutdown(&a.sim);
    swat3_canvas_free(&a.canvas);
    swat3_vfs_destroy(a.vfs);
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
