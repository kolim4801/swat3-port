/* SPDX-License-Identifier: GPL-3.0-or-later */
/* core/settings (L0-2): minimal INI reader — [sections], key=value, ;/#
 * comments, whitespace-tolerant, hard line cap. No allocation, no SDL. */
#define _POSIX_C_SOURCE 200809L

#include "core/settings.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "core/log.h"

#define SETTINGS_MAX_LINE 512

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
}

/* Apply one "key=value" inside [section]. Invalid values warn and keep the
 * previous setting; unknown combos DEBUG-log and are ignored (forward
 * compatibility for later levels). */
static void apply_kv(struct swat3_settings *s, const char *section,
                     const char *key, const char *val)
{
  float f;
  long l;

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
  } else {
    swat3_log(SWAT3_LOG_DEBUG, "settings", "ignored [%s] %s", section, key);
  }
}

int swat3_settings_load_ini(struct swat3_settings *s, const char *path)
{
  FILE *f = fopen(path, "r");
  if (!f) {
    swat3_log(SWAT3_LOG_WARN, "settings", "cannot open %s", path);
    return -1;
  }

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
    if (*key && *val)
      apply_kv(s, section, key, val);
  }
  fclose(f);
  return 0;
}
