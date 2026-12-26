/* SPDX-License-Identifier: GPL-3.0-or-later */
/* L0-2 tests: settings INI reader (defaults, shipped file, clamping, junk),
 * aim-assist enum domain, fixed-tick accumulator determinism + hang guards.
 * Usage: test_platform <path-to-config/defaults/settings.ini> */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

#include "core/loop.h"
#include "core/settings.h"

#define CHECK(cond) do { if (!(cond)) { \
  fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
  return 1; } } while (0)

static int nearly(double a, double b)
{
  return fabs(a - b) < 1e-9;
}

static void run_dt_sequence(const double *dts, size_t n,
                            struct swat3_tick_clock *out)
{
  swat3_tick_reset(out);
  for (size_t i = 0; i < n; i++)
    swat3_tick_advance(out, dts[i]);
}

static int check_preferences(void)
{
  char dir[] = "./preferences-test.XXXXXX";
  CHECK(mkdtemp(dir) != NULL);
  CHECK(setenv("XDG_CONFIG_HOME", dir, 1) == 0);
  char path[SWAT3_SETTINGS_PATH_SIZE], parent[SWAT3_SETTINGS_PATH_SIZE];
  CHECK(swat3_settings_preferences_path(path) == 0);
  snprintf(parent, sizeof parent, "%s/swat3port", dir);
  struct swat3_settings configured, loaded;
  swat3_settings_defaults(&configured);
  swat3_settings_defaults(&loaded);
  CHECK(swat3_settings_load_preferences(&loaded, path) == 0);
  CHECK(loaded.sensitivity_x == 1.f && loaded.fullscreen == 0);
  configured.sensitivity_x = 1.75f;
  configured.sensitivity_y = 0.75f;
  configured.deadzone_left = 0.25f;
  configured.deadzone_right = 0.05f;
  configured.aim_assist = SWAT3_AIM_ASSIST_OFF;
  configured.fullscreen = 1;
  configured.window_w = 1920;
  configured.key_override[SWAT3_KEY_MOVE_FORWARD] = 12;
  configured.key_override[SWAT3_KEY_USE] = SWAT3_KEY_UNBOUND;
  configured.pad_override[SWAT3_PAD_USE] = 3;
  configured.pad_override[SWAT3_PAD_RELOAD] = 1;
  configured.pad_override[SWAT3_PAD_CROUCH] = SWAT3_PAD_UNBOUND;
  CHECK(swat3_settings_save_preferences(&configured, path) == 0);
  CHECK(swat3_settings_load_preferences(&loaded, path) == 0);
  CHECK(loaded.sensitivity_x == configured.sensitivity_x);
  CHECK(loaded.sensitivity_y == configured.sensitivity_y);
  CHECK(loaded.deadzone_left == configured.deadzone_left);
  CHECK(loaded.deadzone_right == configured.deadzone_right);
  CHECK(loaded.aim_assist == SWAT3_AIM_ASSIST_OFF && loaded.fullscreen == 1);
  CHECK(loaded.window_w == 800);
  CHECK(loaded.key_override[SWAT3_KEY_MOVE_FORWARD] == 12);
  CHECK(loaded.key_override[SWAT3_KEY_USE] == SWAT3_KEY_UNBOUND);
  CHECK(loaded.key_override[SWAT3_KEY_FIRE] == SWAT3_KEY_DEFAULT);
  CHECK(loaded.pad_override[SWAT3_PAD_USE] == 3 && loaded.pad_override[SWAT3_PAD_RELOAD] == 1);
  CHECK(loaded.pad_override[SWAT3_PAD_CROUCH] == SWAT3_PAD_UNBOUND);
  CHECK(loaded.pad_override[SWAT3_PAD_COMMANDS] == SWAT3_PAD_DEFAULT);
  configured.aim_assist = SWAT3_AIM_ASSIST_ON;
  CHECK(swat3_settings_save_preferences(&configured, path) == 0);
  CHECK(swat3_settings_load_preferences(&loaded, path) == 0);
  CHECK(loaded.aim_assist == SWAT3_AIM_ASSIST_ON);

  char failed[sizeof dir + sizeof "/swat3port/preferences.ini/blocked"];
  snprintf(failed, sizeof failed, "%s/swat3port/preferences.ini/blocked", dir);
  configured.aim_assist = SWAT3_AIM_ASSIST_AUTO;
  CHECK(swat3_settings_save_preferences(&configured, failed) != 0);
  CHECK(swat3_settings_load_preferences(&loaded, path) == 0);
  CHECK(loaded.aim_assist == SWAT3_AIM_ASSIST_ON);

  /* A directory at the destination forces rename to fail after writing. */
  CHECK(unlink(path) == 0 && mkdir(path, 0700) == 0);
  CHECK(swat3_settings_save_preferences(&configured, path) != 0);
  CHECK(rmdir(path) == 0 && rmdir(parent) == 0 && rmdir(dir) == 0);
  return 0;
}

int main(int argc, char **argv)
{
  CHECK(argc == 2);
  CHECK(check_preferences() == 0);

  /* --- settings: built-in defaults --- */
  struct swat3_settings s;
  swat3_settings_defaults(&s);
  CHECK(s.window_w == 800 && s.window_h == 600 && s.fullscreen == 0);
  CHECK(s.aim_assist == SWAT3_AIM_ASSIST_AUTO);
  CHECK(s.sensitivity_x == 1.0f && s.sensitivity_y == 1.0f);
  CHECK(s.deadzone_left == 0.15f && s.deadzone_right == 0.15f);

  /* --- aim-assist domain (D-003/D-006: off|on|auto only) --- */
  enum swat3_aim_assist a;
  CHECK(swat3_aim_assist_parse("off", &a) == 0 && a == SWAT3_AIM_ASSIST_OFF);
  CHECK(swat3_aim_assist_parse("on", &a) == 0 && a == SWAT3_AIM_ASSIST_ON);
  CHECK(swat3_aim_assist_parse("auto", &a) == 0 && a == SWAT3_AIM_ASSIST_AUTO);
  CHECK(swat3_aim_assist_parse("yes", &a) == -1);
  CHECK(!strcmp(swat3_aim_assist_name(SWAT3_AIM_ASSIST_ON), "on"));

  /* --- shipped config/defaults/settings.ini parses & matches defaults --- */
  s.window_w = 0; s.sensitivity_x = 0; s.deadzone_right = 0;
  CHECK(swat3_settings_load_ini(&s, argv[1]) == 0);
  CHECK(s.window_w == 800 && s.window_h == 600 && s.fullscreen == 0);
  CHECK(s.aim_assist == SWAT3_AIM_ASSIST_AUTO);
  CHECK(s.sensitivity_x == 1.0f && s.sensitivity_y == 1.0f);
  CHECK(s.deadzone_left == 0.15f && s.deadzone_right == 0.15f);

  /* --- reader robustness: clamps, junk, unknown keys, comments,
   *     invalid numerics (kept previous), overlong-line drain --- */
  FILE *f = fopen("test_settings_tmp.ini", "w");
  CHECK(f != NULL);
  fputs("[video]\nwidth=99999\nheight=100\nheight=twelve\nfullscreen=nan\n\n"
        "[input]\naim_assist=bogus\nsensitivity=99.0\nsensitivity_x=nan\n"
        "deadzone_left=-5\n; comment\n# also comment\n"
        "unknown_key=1\n[future_section]\nfoo=bar\n\n[video]\n", f);
  /* comment whose overlong continuation chunk would parse as width=1234 —
   * [video] is active, so without the drain this WOULD overwrite width */
  char big[600];
  memset(big, ';', sizeof big - 1);
  memcpy(big + 511, "width=1234\n", 11);
  fwrite(big, 1, 522, f);
  fclose(f);
  swat3_settings_defaults(&s);
  CHECK(swat3_settings_load_ini(&s, "test_settings_tmp.ini") == 0);
  CHECK(s.window_w == 4096);                           /* clamped; junk + drain kept it */
  CHECK(s.window_h == 320);                            /* clamped; 'twelve' kept previous */
  CHECK(s.fullscreen == 0);                            /* 'nan' rejected */
  CHECK(s.aim_assist == SWAT3_AIM_ASSIST_AUTO);        /* invalid kept default */
  CHECK(s.sensitivity_x == 10.0f && s.sensitivity_y == 10.0f); /* x: nan rejected */
  CHECK(s.deadzone_left == 0.0f);
  remove("test_settings_tmp.ini");

  /* --- missing file: -1, settings untouched --- */
  swat3_settings_defaults(&s);
  CHECK(swat3_settings_load_ini(&s, "no/such/file.ini") == -1);
  CHECK(s.window_w == 800 && s.aim_assist == SWAT3_AIM_ASSIST_AUTO);

  /* --- loop: exact-rate frames produce exactly one tick each --- */
  struct swat3_tick_clock c;
  swat3_tick_reset(&c);
  for (int i = 0; i < 60; i++)
    CHECK(swat3_tick_advance(&c, SWAT3_TICK_DT_SECONDS) == 1);
  CHECK(c.tick == 60);
  CHECK(nearly(c.acc, 0.0));

  /* --- loop: zero/negative dt are no-ops, alpha stays bounded --- */
  CHECK(swat3_tick_advance(&c, 0.0) == 0);
  CHECK(swat3_tick_advance(&c, -1.0) == 0);
  CHECK(c.tick == 60 && c.alpha >= 0.0 && c.alpha <= 1.0);

  /* --- loop: fractional frame (2.5 ticks worth -> 2 ticks, alpha~0.5) --- */
  swat3_tick_reset(&c);
  CHECK(swat3_tick_advance(&c, SWAT3_TICK_DT_SECONDS * 2.5) == 2);
  CHECK(c.tick == 2 && c.alpha > 0.49 && c.alpha < 0.51);

  /* --- loop: hang guards (dt beyond clamp -> max 5 ticks, backlog dropped) */
  swat3_tick_reset(&c);
  CHECK(swat3_tick_advance(&c, 10.0) == SWAT3_TICK_MAX_CATCHUP);
  CHECK(nearly(swat3_tick_alpha(&c), 0.5));
  CHECK(swat3_tick_advance(&c, SWAT3_TICK_DT_SECONDS * 0.25) == 0);
  CHECK(nearly(swat3_tick_alpha(&c), 0.75));
  CHECK(c.tick == SWAT3_TICK_MAX_CATCHUP);

  /* --- loop: determinism — same dt sequence, bit-identical outcome --- */
  const double seq[] = { 0.0, 0.01, 0.05, 0.25, 1.0, 0.033, 0.034, 0.1 };
  struct swat3_tick_clock a1, a2;
  run_dt_sequence(seq, sizeof seq / sizeof seq[0], &a1);
  run_dt_sequence(seq, sizeof seq / sizeof seq[0], &a2);
  CHECK(a1.tick == a2.tick);
  CHECK(nearly(a1.acc, a2.acc) && nearly(a1.alpha, a2.alpha));

  /* --- tickrate stays a documented, sane constant (OPEN-010 anchor) --- */
  CHECK(SWAT3_TICK_RATE_HZ >= 10 && SWAT3_TICK_RATE_HZ <= 120);

  puts("test_platform OK");
  return 0;
}
