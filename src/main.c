/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat3port engine entry point — L0-3: identity smoke + settings load +
 * SDL2 window + fixed-tick loop rendering the test-pattern scene over the
 * selected present path (headless-friendly: SDL_VIDEODRIVER=dummy, AUTO
 * falls back to the software rasterizer there). L0-4: input layer rides
 * the platform event sink; each tick consumes one swat3_input_state.
 * L0-5: --replay N runs a fixed synthetic input script through the whole
 * loop twice and compares the per-tick state hashes (D-009 determinism
 * gate; also the L0-6 board smoke).
 * CLI: --ticks N (exit after N sim ticks), --settings PATH,
 *      --render auto|gles2|soft, --replay N (N-tick replay hash check). */
#include <SDL2/SDL.h> /* --replay script's synthetic events only */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/core.h"
#include "core/log.h"
#include "core/loop.h"
#include "core/replay.h"
#include "core/settings.h"
#include "input/input.h"
#include "platform/platform.h"
#include "render/render.h"

struct app {
  struct swat3_renderer *ren;
  struct swat3_scene scene;
  int replay;                /* --replay: hash every tick into replay_hash */
  struct swat3_replay replay_hash;
  uint64_t replay_hashed;    /* ticks hashed this run — must reach N exactly */
};

/* ---- --replay: fixed synthetic input script (D-009) -----------------------
 * Deterministic by construction (data schedule keyed on the tick number,
 * no RNG, no wall clock): a 6-tick period mixing mouse+KB and pad paths —
 * held keys, taps, stick deflections, trigger thresholds — plus a fixed
 * assist-target schedule (the sim provides that stream from L2 on). */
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

/* Events for tick t (t >= 1), then the tick's assist-target sample. Held
 * controls are consistently released inside the period, so every period
 * starts from the same held-state baseline. */
static void replay_script(uint64_t t)
{
  switch (t % 6) {
  case 1:
    replay_key(SDL_SCANCODE_W, 1);
    replay_key(SDL_SCANCODE_Q, 1);
    replay_pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1000); /* released */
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
  default: /* t % 6 == 0 */
    replay_key(SDL_SCANCODE_Q, 0);
    replay_pad_axis(SDL_CONTROLLER_AXIS_LEFTX, -6000);
    replay_mouse(-3, 0);
    break;
  }
  float tgt[2] = { 0.02f * (float)(t % 5) - 0.04f,
                   0.01f * (float)(t % 3) - 0.02f };
  swat3_input_set_assist_target(tgt);
}

static void on_tick(void *ctx, uint64_t tickno)
{
  struct app *a = ctx;
  if (a->replay)
    replay_script(tickno); /* synthetic events + assist target, then: */
  struct swat3_input_state in;
  if (swat3_input_tick(&in) == 0) {
    if (a->replay) {
      swat3_replay_mix_tick(&a->replay_hash, tickno, in.actions,
                            in.move_x, in.move_y, in.look_dx, in.look_dy);
      a->replay_hashed++;
    } else
      swat3_log(SWAT3_LOG_DEBUG, "input",
                "tick %llu actions=0x%08x move=(%.2f,%.2f) look=(%.1f,%.1f)",
                (unsigned long long)tickno, in.actions,
                in.move_x, in.move_y, in.look_dx, in.look_dy);
  }
}

static void on_render(void *ctx, double alpha)
{
  (void)alpha;
  struct app *a = ctx;
  if (swat3_renderer_draw(a->ren, &a->scene) != 0 ||
      swat3_renderer_present(a->ren) != 0)
    swat3_log(SWAT3_LOG_WARN, "render", "frame dropped (draw/present)");
}

/* Strict full-string u64: ASCII digits only (no sign, no whitespace —
 * strtoull would happily accept "+1"/" -1"), plus overflow check. */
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

int main(int argc, char **argv)
{
  uint64_t max_ticks = 0;
  uint64_t replay_ticks = 0;
  const char *settings_path = "config/defaults/settings.ini";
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
    } else if (!strcmp(argv[i], "--render") && i + 1 < argc) {
      const char *v = argv[++i];
      if (!strcmp(v, "auto"))
        path = SWAT3_RENDER_AUTO;
      else if (!strcmp(v, "gles2"))
        path = SWAT3_RENDER_GLES2;
      else if (!strcmp(v, "soft"))
        path = SWAT3_RENDER_SOFT;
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

  struct swat3_settings st;
  swat3_settings_defaults(&st);
  if (swat3_settings_load_ini(&st, settings_path) == 0)
    swat3_log(SWAT3_LOG_INFO, "settings", "loaded %s", settings_path);
  else
    swat3_log(SWAT3_LOG_WARN, "settings",
              "using built-in defaults (%s not found)", settings_path);
  swat3_log(SWAT3_LOG_INFO, "settings",
            "aim_assist=%s sensitivity=%.2f/%.2f deadzones=%.2f/%.2f window=%dx%d%s tick=%dHz",
            swat3_aim_assist_name(st.aim_assist),
            st.sensitivity_x, st.sensitivity_y,
            st.deadzone_left, st.deadzone_right,
            st.window_w, st.window_h, st.fullscreen ? " fullscreen" : "",
            SWAT3_TICK_RATE_HZ);

  if (swat3_platform_init() != 0)
    return 1;
  if (swat3_platform_open_window(st.window_w, st.window_h, st.fullscreen) != 0) {
    swat3_platform_shutdown();
    return 1;
  }

  struct app a;
  a.ren = swat3_renderer_create(path, swat3_platform_window(), st.window_w,
                                st.window_h);
  if (!a.ren) {
    swat3_log(SWAT3_LOG_ERROR, "render", "backend init failed (%dx%d)",
              st.window_w, st.window_h);
    swat3_platform_shutdown();
    return 1;
  }
  swat3_scene_test_pattern(&a.scene, st.window_w, st.window_h);
  swat3_log(SWAT3_LOG_INFO, "render", "backend %s @ %ux%u, test pattern",
            swat3_renderer_name(a.ren), a.scene.w, a.scene.h);

  struct swat3_loop_callbacks cb = { &a, on_tick, on_render };
  /* Gameplay needs continuous mouselook: capture relative motion (menus
   * switch back when ui/ lands). Failure is non-fatal (dummy/KMSDRM). */
  swat3_platform_set_relative_mouse(1);
  int rc;
  if (replay_ticks) {
    /* D-009 gate at engine level: same script, two fully independent runs
     * (fresh input layer and tick clock each — run_loop owns the clock per
     * call), identical per-tick state hash or exit 1. Live input stays OFF
     * (no event sink): only the script feeds the input layer, so physical
     * devices cannot contaminate the digests. */
    uint64_t h[2] = { 0, 0 };
    a.replay = 1;
    swat3_platform_set_event_sink(NULL, NULL);
    for (int run = 0; run < 2; run++) {
      swat3_replay_init(&a.replay_hash);
      a.replay_hashed = 0;
      swat3_input_init(&st);
      rc = swat3_platform_run_loop(&cb, replay_ticks);
      h[run] = swat3_replay_digest(&a.replay_hash);
      swat3_input_shutdown();
      /* A run that ended early (quit/window close) hashes a prefix — that
       * must never count as a pass, even when both prefixes match. */
      if (rc == 0 && a.replay_hashed != replay_ticks) {
        swat3_log(SWAT3_LOG_ERROR, "replay",
                  "run %d hashed %llu of %llu ticks (early loop exit)",
                  run + 1, (unsigned long long)a.replay_hashed,
                  (unsigned long long)replay_ticks);
        rc = -1;
      }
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
    swat3_input_init(&st);
    swat3_platform_set_event_sink(swat3_input_sdl_event, NULL);
    rc = swat3_platform_run_loop(&cb, max_ticks);
    swat3_log(SWAT3_LOG_INFO, "platform", "loop exit rc=%d", rc);
    swat3_input_shutdown();
  }
  swat3_renderer_destroy(a.ren);
  swat3_platform_shutdown();
  return rc == 0 ? 0 : 1;
}
