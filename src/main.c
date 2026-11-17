/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat3port engine entry point — L0-3: identity smoke + settings load +
 * SDL2 window + fixed-tick loop rendering the test-pattern scene over the
 * selected present path (headless-friendly: SDL_VIDEODRIVER=dummy, AUTO
 * falls back to the software rasterizer there). L0-4: input layer rides
 * the platform event sink; each tick consumes one swat3_input_state.
 * CLI: --ticks N (exit after N sim ticks), --settings PATH,
 *      --render auto|gles2|soft. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/core.h"
#include "core/log.h"
#include "core/loop.h"
#include "core/settings.h"
#include "input/input.h"
#include "platform/platform.h"
#include "render/render.h"

struct app {
  struct swat3_renderer *ren;
  struct swat3_scene scene;
};

static void on_tick(void *ctx, uint64_t tickno)
{
  (void)ctx;
  struct swat3_input_state in;
  if (swat3_input_tick(&in) == 0)
    swat3_log(SWAT3_LOG_DEBUG, "input",
              "tick %llu actions=0x%08x move=(%.2f,%.2f) look=(%.1f,%.1f)",
              (unsigned long long)tickno, in.actions,
              in.move_x, in.move_y, in.look_dx, in.look_dy);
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
  const char *settings_path = "config/defaults/settings.ini";
  enum swat3_render_path path = SWAT3_RENDER_AUTO;

  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--ticks") && i + 1 < argc) {
      if (parse_u64(argv[++i], &max_ticks) != 0) {
        fprintf(stderr, "swat3port: invalid --ticks value '%s'\n", argv[i]);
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
  swat3_input_init(&st);
  swat3_platform_set_event_sink(swat3_input_sdl_event, NULL);
  int rc = swat3_platform_run_loop(&cb, max_ticks);
  swat3_log(SWAT3_LOG_INFO, "platform", "loop exit rc=%d", rc);
  swat3_input_shutdown();
  swat3_renderer_destroy(a.ren);
  swat3_platform_shutdown();
  return rc == 0 ? 0 : 1;
}
