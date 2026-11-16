/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat3port engine entry point — L0-2: identity smoke + settings load +
 * SDL2 window + fixed-tick loop (headless-friendly: SDL_VIDEODRIVER=dummy).
 * CLI: --ticks N (exit after N sim ticks), --settings PATH. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/core.h"
#include "core/log.h"
#include "core/loop.h"
#include "core/settings.h"
#include "platform/platform.h"

static void on_tick(void *ctx, uint64_t tickno)
{
  (void)ctx;
  swat3_log(SWAT3_LOG_DEBUG, "sim", "tick %llu", (unsigned long long)tickno);
}

static void on_render(void *ctx, double alpha)
{
  (void)ctx;
  (void)alpha; /* first real present path arrives with render/ (L0-3) */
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

  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--ticks") && i + 1 < argc) {
      if (parse_u64(argv[++i], &max_ticks) != 0) {
        fprintf(stderr, "swat3port: invalid --ticks value '%s'\n", argv[i]);
        return 2;
      }
    } else if (!strcmp(argv[i], "--settings") && i + 1 < argc) {
      settings_path = argv[++i];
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

  struct swat3_loop_callbacks cb = { NULL, on_tick, on_render };
  int rc = swat3_platform_run_loop(&cb, max_ticks);
  swat3_log(SWAT3_LOG_INFO, "platform", "loop exit rc=%d", rc);
  swat3_platform_shutdown();
  return rc == 0 ? 0 : 1;
}
