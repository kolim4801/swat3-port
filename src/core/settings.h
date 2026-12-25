/* SPDX-License-Identifier: GPL-3.0-or-later */
/* core/settings: runtime settings + INI reader (L0-2).
 * Defaults mirror config/defaults/settings.ini 1:1; the shipped file is the
 * user-visible default set, the built-in struct is the failure fallback. */
#ifndef SWAT3_SETTINGS_H
#define SWAT3_SETTINGS_H

#include <stdio.h>

#include "core/key_bindings.h"

/* D-003/D-006: aim assist is a settings toggle living in the input mapping
 * layer only. "auto" = on when a controller is the active device. */
enum swat3_aim_assist {
  SWAT3_AIM_ASSIST_OFF  = 0,
  SWAT3_AIM_ASSIST_ON   = 1,
  SWAT3_AIM_ASSIST_AUTO = 2
};

#define SWAT3_SETTINGS_PATH_SIZE 512

struct swat3_settings {
  /* [video] */
  int window_w, window_h;
  int fullscreen;
  int detail_level;    /* 0=low, 1=med, 2=high */
  int lightmaps;       /* 0..1 */
  int brightness;      /* -50..50 */
  int flashlight_shadows; /* 0=off, 1=on */
  int dlight_shadows;   /* Maximum shadow-casting dynamic lights, 0..2 */
  /* [audio] */
  int sound_volume;    /* 0..100 */
  int music_volume;    /* 0..100 */
  int dialog_volume;   /* 0..100 */
  int voip_enabled;    /* 0=off, 1=on */
  /* [gameplay] */
  int blood;           /* 0..1 */
  int shoot_good_guys; /* 0..1 (friendly fire) */
  int difficulty;      /* 0=easy, 1=normal, 2=hard */
  int officer_ai;      /* 0=low, 1=med, 2=high */
  int suspect_ai;      /* 0=low, 1=med, 2=high */
  /* [input] */
  int invert_mouse;    /* 0..1 */
  enum swat3_aim_assist aim_assist;
  float sensitivity_x, sensitivity_y;   /* per-axis multipliers (MASTER-PLAN §4.1) */
  float deadzone_left, deadzone_right;  /* radial stick deadzones, 0..0.5 */
  int key_override[SWAT3_KEY_COUNT];     /* SDL scancode, default, or unbound. */
  int pad_override[SWAT3_PAD_COUNT];     /* SDL button plus one, default, or unbound. */
  /* [paths] */
  char swat4_gamedata[SWAT3_SETTINGS_PATH_SIZE];
};

int swat3_settings_config_path(char path[SWAT3_SETTINGS_PATH_SIZE], const char *name);
/* Writer returns zero on success. A failure keeps the previous file. */
int swat3_settings_write_atomic(const char *path, int (*write)(FILE *, const void *),
                                  const void *data);
int swat3_settings_preferences_path(char path[SWAT3_SETTINGS_PATH_SIZE]);
int swat3_settings_load_preferences(struct swat3_settings *settings, const char *path);
int swat3_settings_save_preferences(const struct swat3_settings *settings, const char *path);

/* Fill with built-in defaults (same values as config/defaults/settings.ini). */
void swat3_settings_defaults(struct swat3_settings *s);

/* Parse an INI file over *s. Returns 0 if the file was read (unknown keys and
 * sections are ignored for forward compat; out-of-range values are clamped,
 * unparsable values keep the previous setting), -1 if it cannot be opened. */
int swat3_settings_load_ini(struct swat3_settings *s, const char *path);

/* Parse retail SWAT 3 Swat.cfg flat key=value options over *s. */
int swat3_settings_load_swat_cfg_buf(struct swat3_settings *s, const char *buf, size_t len);
int swat3_settings_load_swat_cfg(struct swat3_settings *s, const char *path);

/* "off" / "on" / "auto" <-> enum; parse returns 0 on match, -1 otherwise. */
const char *swat3_aim_assist_name(enum swat3_aim_assist v);
int swat3_aim_assist_parse(const char *s, enum swat3_aim_assist *out);

#endif
