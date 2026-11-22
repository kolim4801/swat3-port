/* SPDX-License-Identifier: GPL-3.0-or-later */
/* core/settings (L0-2): minimal INI reader — [sections], key=value, ;/#
 * comments, whitespace-tolerant, hard line cap. No SDL dependency. */
#define _POSIX_C_SOURCE 200809L

#include "core/settings.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/log.h"

#define SETTINGS_MAX_LINE 512

static const char *const key_names[SWAT3_KEY_COUNT] = {
#define SWAT3_KEY_NAME(id, ini, label, default_key) [SWAT3_KEY_##id] = #ini,
  SWAT3_KEY_BINDINGS(SWAT3_KEY_NAME)
#undef SWAT3_KEY_NAME
};

static const char *const pad_names[SWAT3_PAD_COUNT] = {
#define SWAT3_PAD_NAME(id, ini, button) [SWAT3_PAD_##id] = #ini,
  SWAT3_PAD_BINDINGS(SWAT3_PAD_NAME)
#undef SWAT3_PAD_NAME
};

static const float SENS_MIN = 0.05f, SENS_MAX = 10.0f;
static const float DEADZONE_MIN = 0.0f, DEADZONE_MAX = 0.5f;
static const int WIN_MIN = 320, WIN_MAX = 4096;

static float clampf(float v, float lo, float hi)
{
  return v < lo ? lo : (v > hi ? hi : v);
}

static char *trim(char *s)
{
  while (*s && isspace((unsigned char)*s))
    s++;
  char *end = s + strlen(s);
  while (end > s && isspace((unsigned char)end[-1]))
    end--;
  *end = '\0';
  return s;
}

/* Strict full-string conversions: no trailing junk, no overflow, no NaN/inf.
 * Return 0 and *out on success, -1 otherwise (previous setting is kept). */
static int parse_long(const char *val, long *out)
{
  errno = 0;
  char *end;
  long v = strtol(val, &end, 10);
  if (end == val || *end || errno == ERANGE)
    return -1;
  *out = v;
  return 0;
}

static int parse_float(const char *val, float *out)
{
  errno = 0;
  char *end;
  float v = strtof(val, &end);
  if (end == val || *end || errno == ERANGE || !isfinite(v))
    return -1;
  *out = v;
  return 0;
}

const char *swat3_aim_assist_name(enum swat3_aim_assist v)
{
  switch (v) {
  case SWAT3_AIM_ASSIST_OFF:  return "off";
  case SWAT3_AIM_ASSIST_ON:   return "on";
  case SWAT3_AIM_ASSIST_AUTO: return "auto";
  }
  return "?";
}

int swat3_aim_assist_parse(const char *s, enum swat3_aim_assist *out)
{
  if (!strcmp(s, "off"))  { *out = SWAT3_AIM_ASSIST_OFF;  return 0; }
  if (!strcmp(s, "on"))   { *out = SWAT3_AIM_ASSIST_ON;   return 0; }
  if (!strcmp(s, "auto")) { *out = SWAT3_AIM_ASSIST_AUTO; return 0; }
  return -1;
}

void swat3_settings_defaults(struct swat3_settings *s)
{
  s->window_w = 800;
  s->window_h = 600;
  s->fullscreen = 0;
  s->aim_assist = SWAT3_AIM_ASSIST_AUTO;
  s->sensitivity_x = 1.0f;
  s->sensitivity_y = 1.0f;
  s->deadzone_left = 0.15f;
  s->deadzone_right = 0.15f;
  memset(s->key_override, 0, sizeof s->key_override);
  memset(s->pad_override, 0, sizeof s->pad_override);
  s->swat4_gamedata[0] = '\0';
}

/* Apply one "key=value" inside [section]. Invalid values warn and keep the
 * previous setting; unknown combos DEBUG-log and are ignored (forward
 * compatibility for later levels). */
static void apply_kv(struct swat3_settings *s, const char *section,
                     const char *key, const char *val)
{
  float f;
  long l;

  if (!strcasecmp(section, "keys")) {
    for (int i = 0; i < SWAT3_KEY_COUNT; i++) {
      if (strcasecmp(key, key_names[i]))
        continue;
      if (parse_long(val, &l) == 0 && l >= SWAT3_KEY_UNBOUND && l < SWAT3_KEY_SCANCODE_LIMIT)
        s->key_override[i] = (int)l;
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "invalid scancode for %s", key);
      break;
    }
    return;
  }
  if (!strcasecmp(section, "controller")) {
    for (int i = 0; i < SWAT3_PAD_COUNT; i++) {
      if (strcasecmp(key, pad_names[i]))
        continue;
      if (parse_long(val, &l) == 0 && l >= SWAT3_PAD_UNBOUND && l <= SWAT3_PAD_BUTTON_COUNT)
        s->pad_override[i] = (int)l;
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "invalid controller button for %s", key);
      break;
    }
    return;
  }
  if (!strcasecmp(section, "video")) {
    if (!strcasecmp(key, "width")) {
      if (parse_long(val, &l) == 0)
        s->window_w = (int)clampf((float)l, (float)WIN_MIN, (float)WIN_MAX);
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "width='%s' invalid — kept %d",
                  val, s->window_w);
    } else if (!strcasecmp(key, "height")) {
      if (parse_long(val, &l) == 0)
        s->window_h = (int)clampf((float)l, (float)WIN_MIN, (float)WIN_MAX);
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "height='%s' invalid — kept %d",
                  val, s->window_h);
    } else if (!strcasecmp(key, "fullscreen")) {
      if (parse_long(val, &l) == 0)
        s->fullscreen = l ? 1 : 0;
      else
        swat3_log(SWAT3_LOG_WARN, "settings",
                  "fullscreen='%s' invalid — kept %d", val, s->fullscreen);
    } else {
      swat3_log(SWAT3_LOG_DEBUG, "settings", "ignored [video] %s", key);
    }
    return;
  }
  if (!strcasecmp(section, "input")) {
    if (!strcasecmp(key, "aim_assist")) {
      enum swat3_aim_assist a;
      if (swat3_aim_assist_parse(val, &a) == 0)
        s->aim_assist = a;
      else
        swat3_log(SWAT3_LOG_WARN, "settings",
                  "aim_assist='%s' invalid (off|on|auto) — kept %s",
                  val, swat3_aim_assist_name(s->aim_assist));
    } else if (!strcasecmp(key, "sensitivity")) {
      if (parse_float(val, &f) == 0)
        s->sensitivity_x = s->sensitivity_y = clampf(f, SENS_MIN, SENS_MAX);
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "sensitivity='%s' invalid — kept %.2f",
                  val, (double)s->sensitivity_x);
    } else if (!strcasecmp(key, "sensitivity_x")) {
      if (parse_float(val, &f) == 0)
        s->sensitivity_x = clampf(f, SENS_MIN, SENS_MAX);
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "sensitivity_x='%s' invalid — kept %.2f",
                  val, (double)s->sensitivity_x);
    } else if (!strcasecmp(key, "sensitivity_y")) {
      if (parse_float(val, &f) == 0)
        s->sensitivity_y = clampf(f, SENS_MIN, SENS_MAX);
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "sensitivity_y='%s' invalid — kept %.2f",
                  val, (double)s->sensitivity_y);
    } else if (!strcasecmp(key, "deadzone_left")) {
      if (parse_float(val, &f) == 0)
        s->deadzone_left = clampf(f, DEADZONE_MIN, DEADZONE_MAX);
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "deadzone_left='%s' invalid — kept %.2f",
                  val, (double)s->deadzone_left);
    } else if (!strcasecmp(key, "deadzone_right")) {
      if (parse_float(val, &f) == 0)
        s->deadzone_right = clampf(f, DEADZONE_MIN, DEADZONE_MAX);
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "deadzone_right='%s' invalid — kept %.2f",
                  val, (double)s->deadzone_right);
    } else {
      swat3_log(SWAT3_LOG_DEBUG, "settings", "ignored [input] %s", key);
    }
  } else if (!strcasecmp(section, "paths")) {
    if (!strcasecmp(key, "swat4_gamedata")) {
      snprintf(s->swat4_gamedata, sizeof s->swat4_gamedata, "%s", val);
    } else {
      swat3_log(SWAT3_LOG_DEBUG, "settings", "ignored [paths] %s", key);
    }
  } else {
    swat3_log(SWAT3_LOG_DEBUG, "settings", "ignored [%s] %s", section, key);
  }
}

static int load_ini(struct swat3_settings *s, const char *path, int preferences)
{
  if (!s || !path || !*path)
    return -1;
  FILE *f = fopen(path, "r");
  if (!f) {
    if (preferences && errno == ENOENT)
      return 0;
    swat3_log(SWAT3_LOG_WARN, "settings", "cannot open %s", path);
    return -1;
  }
  struct swat3_settings loaded = *s;

  char line[SETTINGS_MAX_LINE];
  char section[32] = "";
  while (fgets(line, sizeof line, f)) {
    /* Overlong physical line: fgets would hand us the tail as a fresh "line"
     * (a comment continuation like "width=1234" would apply). Warn + drain
     * the remainder instead of parsing chunks. */
    size_t len = strlen(line);
    if (len + 1 == sizeof line && line[len - 1] != '\n') {
      swat3_log(SWAT3_LOG_WARN, "settings",
                "line over %d bytes in %s — skipped", SETTINGS_MAX_LINE - 1, path);
      int ch;
      while ((ch = fgetc(f)) != '\n' && ch != EOF)
        ;
      continue;
    }
    char *p = trim(line);
    if (!*p || *p == ';' || *p == '#')
      continue;
    if (*p == '[') {
      char *end = strchr(p, ']');
      if (!end) {
        swat3_log(SWAT3_LOG_WARN, "settings", "unterminated section in %s", path);
        continue;
      }
      *end = '\0';
      char *name = trim(p + 1);
      snprintf(section, sizeof section, "%s", name);
      continue;
    }
    char *eq = strchr(p, '=');
    if (!eq)
      continue;
    *eq = '\0';
    char *key = trim(p);
    char *val = trim(eq + 1);
    if (*key && *val && (!preferences || !strcasecmp(section, "input") ||
        !strcasecmp(section, "keys") || !strcasecmp(section, "controller") ||
        (!strcasecmp(section, "video") && !strcasecmp(key, "fullscreen"))))
      apply_kv(&loaded, section, key, val);
  }
  const int read_ok = !ferror(f);
  if (fclose(f) != 0 || !read_ok)
    return -1;
  *s = loaded;
  return 0;
}

int swat3_settings_load_ini(struct swat3_settings *settings, const char *path)
{
  return load_ini(settings, path, 0);
}

int swat3_settings_load_preferences(struct swat3_settings *settings, const char *path)
{
  return load_ini(settings, path, 1);
}

int swat3_settings_config_path(char path[SWAT3_SETTINGS_PATH_SIZE], const char *name)
{
  const char *xdg = getenv("XDG_CONFIG_HOME");
  const char *home = getenv("HOME");
  int n = -1;
  if (xdg && *xdg)
    n = snprintf(path, SWAT3_SETTINGS_PATH_SIZE, "%s/swat3port/%s", xdg, name);
  else if (home && *home)
    n = snprintf(path, SWAT3_SETTINGS_PATH_SIZE, "%s/.config/swat3port/%s", home, name);
  if (n < 0 || n >= SWAT3_SETTINGS_PATH_SIZE) {
    path[0] = '\0';
    return -1;
  }
  return 0;
}

int swat3_settings_preferences_path(char path[SWAT3_SETTINGS_PATH_SIZE])
{
  return swat3_settings_config_path(path, "preferences.ini");
}

static int make_parent_dirs(const char *path)
{
  char dir[SWAT3_SETTINGS_PATH_SIZE];
  int n = snprintf(dir, sizeof dir, "%s", path);
  if (n <= 0 || (size_t)n >= sizeof dir)
    return -1;
  char *last = strrchr(dir, '/');
  if (!last || last == dir)
    return 0;
  for (char *p = dir + 1; p <= last; p++) {
    if (*p != '/')
      continue;
    *p = '\0';
    if (mkdir(dir, 0700) != 0 && errno != EEXIST)
      return -1;
    *p = '/';
  }
  return 0;
}

int swat3_settings_write_atomic(const char *path, int (*write)(FILE *, const void *),
                                  const void *data)
{
  if (!write || !path || !*path || make_parent_dirs(path) != 0)
    return -1;
  char temp[SWAT3_SETTINGS_PATH_SIZE + sizeof ".XXXXXX"];
  snprintf(temp, sizeof temp, "%s.XXXXXX", path);
  int fd = mkstemp(temp);
  if (fd < 0)
    return -1;

  FILE *f = fdopen(fd, "w");
  int ok = 0;
  if (f) {
    ok = write(f, data) == 0;
    ok = ok && fflush(f) == 0 && fsync(fd) == 0;
    if (fclose(f) != 0)
      ok = 0;
  } else {
    close(fd);
  }
  if (ok && rename(temp, path) == 0)
    return 0;
  unlink(temp);
  return -1;
}

static int write_preferences(FILE *f, const void *data)
{
  const struct swat3_settings *s = data;
  int ok = fprintf(f, "[video]\nfullscreen=%d\n\n[input]\naim_assist=%s\n"
                  "sensitivity_x=%.9g\nsensitivity_y=%.9g\n"
                  "deadzone_left=%.9g\ndeadzone_right=%.9g\n",
               !!s->fullscreen, swat3_aim_assist_name(s->aim_assist),
               (double)s->sensitivity_x, (double)s->sensitivity_y,
               (double)s->deadzone_left, (double)s->deadzone_right) >= 0 &&
            fputs("\n[keys]\n", f) >= 0;
  for (int i = 0; ok && i < SWAT3_KEY_COUNT; i++)
    ok = fprintf(f, "%s=%d\n", key_names[i], s->key_override[i]) >= 0;
  ok = ok && fputs("\n[controller]\n", f) >= 0;
  for (int i = 0; ok && i < SWAT3_PAD_COUNT; i++)
    ok = fprintf(f, "%s=%d\n", pad_names[i], s->pad_override[i]) >= 0;
  return ok ? 0 : -1;
}

int swat3_settings_save_preferences(const struct swat3_settings *s, const char *path)
{
  return s ? swat3_settings_write_atomic(path, write_preferences, s) : -1;
}
