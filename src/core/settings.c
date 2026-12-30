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
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#endif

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

static int parse_int_clamped(const char *val, int lo, int hi, int *dst, const char *key)
{
  long l = 0;
  if (parse_long(val, &l) != 0) {
    swat3_log(SWAT3_LOG_WARN, "settings", "%s='%s' invalid — kept %d", key, val, *dst);
    return -1;
  }
  *dst = l < (long)lo ? lo : (l > (long)hi ? hi : (int)l);
  return 0;
}

void swat3_settings_defaults(struct swat3_settings *s)
{
  s->window_w = 800;
  s->window_h = 600;
  s->fullscreen = 0;
  s->detail_level = 2;
  s->lightmaps = 1;
  s->brightness = 0;
  s->flashlight_shadows = 1;
  s->dlight_shadows = 0;
  s->sound_volume = 100;
  s->music_volume = 100;
  s->dialog_volume = 100;
  s->voip_enabled = 0;
  s->blood = 1;
  s->shoot_good_guys = 1;
  s->difficulty = 1;
  s->officer_ai = 1;
  s->suspect_ai = 1;
  s->invert_mouse = 0;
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
      (void)parse_int_clamped(val, WIN_MIN, WIN_MAX, &s->window_w, "width");
    } else if (!strcasecmp(key, "height")) {
      (void)parse_int_clamped(val, WIN_MIN, WIN_MAX, &s->window_h, "height");
    } else if (!strcasecmp(key, "fullscreen")) {
      if (parse_long(val, &l) == 0)
        s->fullscreen = l ? 1 : 0;
      else
        swat3_log(SWAT3_LOG_WARN, "settings",
                  "fullscreen='%s' invalid — kept %d", val, s->fullscreen);
    } else if (!strcasecmp(key, "detail_level")) {
      (void)parse_int_clamped(val, 0, 2, &s->detail_level, "detail_level");
    } else if (!strcasecmp(key, "lightmaps")) {
      if (parse_long(val, &l) == 0)
        s->lightmaps = l ? 1 : 0;
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "lightmaps='%s' invalid — kept %d", val, s->lightmaps);
    } else if (!strcasecmp(key, "brightness")) {
      (void)parse_int_clamped(val, -50, 50, &s->brightness, "brightness");
    } else if (!strcasecmp(key, "flashlight_shadows")) {
      (void)parse_int_clamped(val, 0, 1, &s->flashlight_shadows, "flashlight_shadows");
    } else if (!strcasecmp(key, "dlight_shadows")) {
      (void)parse_int_clamped(val, 0, 2, &s->dlight_shadows, "dlight_shadows");
    } else {
      swat3_log(SWAT3_LOG_DEBUG, "settings", "ignored [video] %s", key);
    }
    return;
  }
  if (!strcasecmp(section, "audio")) {
    if (!strcasecmp(key, "sound_volume"))
      (void)parse_int_clamped(val, 0, 100, &s->sound_volume, "sound_volume");
    else if (!strcasecmp(key, "music_volume"))
      (void)parse_int_clamped(val, 0, 100, &s->music_volume, "music_volume");
    else if (!strcasecmp(key, "dialog_volume"))
      (void)parse_int_clamped(val, 0, 100, &s->dialog_volume, "dialog_volume");
    else if (!strcasecmp(key, "voip_enabled"))
      (void)parse_int_clamped(val, 0, 1, &s->voip_enabled, "voip_enabled");
    else
      swat3_log(SWAT3_LOG_DEBUG, "settings", "ignored [audio] %s", key);
    return;
  }
  if (!strcasecmp(section, "gameplay")) {
    if (!strcasecmp(key, "blood")) {
      if (parse_long(val, &l) == 0) s->blood = l ? 1 : 0;
    } else if (!strcasecmp(key, "shoot_good_guys")) {
      if (parse_long(val, &l) == 0) s->shoot_good_guys = l ? 1 : 0;
    } else if (!strcasecmp(key, "difficulty")) {
      (void)parse_int_clamped(val, 0, 2, &s->difficulty, "difficulty");
    } else if (!strcasecmp(key, "officer_ai")) {
      (void)parse_int_clamped(val, 0, 2, &s->officer_ai, "officer_ai");
    } else if (!strcasecmp(key, "suspect_ai")) {
      (void)parse_int_clamped(val, 0, 2, &s->suspect_ai, "suspect_ai");
    } else {
      swat3_log(SWAT3_LOG_DEBUG, "settings", "ignored [gameplay] %s", key);
    }
    return;
  }
  if (!strcasecmp(section, "input")) {
    if (!strcasecmp(key, "invert_mouse")) {
      if (parse_long(val, &l) == 0)
        s->invert_mouse = l ? 1 : 0;
      else
        swat3_log(SWAT3_LOG_WARN, "settings", "invert_mouse='%s' invalid — kept %d",
                  val, s->invert_mouse);
    } else if (!strcasecmp(key, "aim_assist")) {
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
        !strcasecmp(section, "audio") || !strcasecmp(section, "gameplay") ||
        (!strcasecmp(section, "video") &&
         (!strcasecmp(key, "fullscreen") || !strcasecmp(key, "detail_level") ||
          !strcasecmp(key, "lightmaps") || !strcasecmp(key, "brightness") ||
          !strcasecmp(key, "flashlight_shadows") || !strcasecmp(key, "dlight_shadows")))))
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
#ifdef _WIN32
  char *root = dir;
  if (n >= 4 && (dir[0] == '/' || dir[0] == '\\') &&
      (dir[1] == '/' || dir[1] == '\\') &&
      (dir[2] == '?' || dir[2] == '.') &&
      (dir[3] == '/' || dir[3] == '\\')) {
    root = dir + 4;
    if (n >= 8 && (root[0] == 'U' || root[0] == 'u') &&
        (root[1] == 'N' || root[1] == 'n') &&
        (root[2] == 'C' || root[2] == 'c') &&
        (root[3] == '/' || root[3] == '\\')) {
      root += 4;
      while (*root && *root != '/' && *root != '\\') root++;
      while (*root == '/' || *root == '\\') root++;
    }
    while (*root && *root != '/' && *root != '\\') root++;
  } else if ((dir[0] == '/' || dir[0] == '\\') &&
      (dir[1] == '/' || dir[1] == '\\')) {
    root = dir + 2;
    while (*root && *root != '/' && *root != '\\') root++;
    while (*root == '/' || *root == '\\') root++;
    while (*root && *root != '/' && *root != '\\') root++;
  } else if (dir[0] && dir[1] == ':' && (dir[2] == '/' || dir[2] == '\\')) {
    root = dir + 2;
  }
  char *last = strrchr(dir, '/');
  char *backslash = strrchr(dir, '\\');
  if (backslash && (!last || backslash > last))
    last = backslash;
#else
  char *last = strrchr(dir, '/');
#endif
  if (!last || last == dir)
    return 0;
  for (char *p = dir + 1; p <= last; p++) {
#ifdef _WIN32
    if ((*p != '/' && *p != '\\') || p <= root ||
        p[-1] == '/' || p[-1] == '\\')
#else
    if (*p != '/')
#endif
      continue;
    char separator = *p;
    *p = '\0';
#ifdef _WIN32
    if (_mkdir(dir) != 0 && errno != EEXIST)
#else
    if (mkdir(dir, 0700) != 0 && errno != EEXIST)
#endif
      return -1;
    *p = separator;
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
#ifdef _WIN32
    ok = ok && fflush(f) == 0 && _commit(fd) == 0;
#else
    ok = ok && fflush(f) == 0 && fsync(fd) == 0;
#endif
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
  int ok = fprintf(f, "[video]\nfullscreen=%d\ndetail_level=%d\nlightmaps=%d\nbrightness=%d\n"
                   "flashlight_shadows=%d\ndlight_shadows=%d\n"
                   "\n[audio]\nsound_volume=%d\nmusic_volume=%d\ndialog_volume=%d\nvoip_enabled=%d\n"
                   "\n[gameplay]\nblood=%d\nshoot_good_guys=%d\ndifficulty=%d\n"
                   "officer_ai=%d\nsuspect_ai=%d\n"
                   "\n[input]\ninvert_mouse=%d\naim_assist=%s\n"
                   "sensitivity_x=%.9g\nsensitivity_y=%.9g\n"
                   "deadzone_left=%.9g\ndeadzone_right=%.9g\n",
                !!s->fullscreen, s->detail_level, !!s->lightmaps, s->brightness,
                s->flashlight_shadows, s->dlight_shadows,
                s->sound_volume, s->music_volume, s->dialog_volume, s->voip_enabled,
                !!s->blood, !!s->shoot_good_guys, s->difficulty,
                s->officer_ai, s->suspect_ai,
                !!s->invert_mouse, swat3_aim_assist_name(s->aim_assist),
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

int swat3_settings_load_swat_cfg_buf(struct swat3_settings *s, const char *buf, size_t len)
{
  if (!s || !buf)
    return -1;
  struct swat3_settings loaded = *s;
  size_t pos = 0;
  while (pos < len) {
    size_t nl = pos;
    while (nl < len && buf[nl] != '\n' && buf[nl] != '\r')
      nl++;
    size_t line_len = nl - pos;
    if (line_len < SETTINGS_MAX_LINE) {
      char line[SETTINGS_MAX_LINE];
      memcpy(line, buf + pos, line_len);
      line[line_len] = '\0';
      char *p = trim(line);
      if (*p && *p != ';' && *p != '#' && !(p[0] == '/' && p[1] == '/')) {
        char *eq = strchr(p, '=');
        if (eq) {
          *eq = '\0';
          char *k = trim(p);
          char *v = trim(eq + 1);
          if (!strcasecmp(k, "res")) {
            char *sp = v;
            while (*sp && !isspace((unsigned char)*sp))
              sp++;
            if (*sp) {
              *sp++ = '\0';
              sp = trim(sp);
              int width = loaded.window_w;
              int height = loaded.window_h;
              if (parse_int_clamped(v, WIN_MIN, WIN_MAX, &width, "res.w") == 0 &&
                  parse_int_clamped(sp, WIN_MIN, WIN_MAX, &height, "res.h") == 0) {
                loaded.window_w = width;
                loaded.window_h = height;
              }
            }
          } else if (!strcasecmp(k, "blood")) {
            apply_kv(&loaded, "gameplay", "blood", v);
          } else if (!strcasecmp(k, "lightmaps")) {
            apply_kv(&loaded, "video", "lightmaps", v);
          } else if (!strcasecmp(k, "sound")) {
            apply_kv(&loaded, "audio", "sound_volume", v);
          } else if (!strcasecmp(k, "music")) {
            apply_kv(&loaded, "audio", "music_volume", v);
          } else if (!strcasecmp(k, "dialog")) {
            apply_kv(&loaded, "audio", "dialog_volume", v);
          } else if (!strcasecmp(k, "shootgoodguys")) {
            apply_kv(&loaded, "gameplay", "shoot_good_guys", v);
          } else if (!strcasecmp(k, "difficulty")) {
            apply_kv(&loaded, "gameplay", "difficulty", v);
          } else if (!strcasecmp(k, "invertmouse")) {
            apply_kv(&loaded, "input", "invert_mouse", v);
          } else if (!strcasecmp(k, "brightness")) {
            apply_kv(&loaded, "video", "brightness", v);
          }
        }
      }
    }
    pos = nl;
    while (pos < len && (buf[pos] == '\r' || buf[pos] == '\n'))
      pos++;
  }
  *s = loaded;
  return 0;
}

int swat3_settings_load_swat_cfg(struct swat3_settings *s, const char *path)
{
  if (!s || !path || !*path)
    return -1;
  FILE *f = fopen(path, "rb");
  if (!f)
    return -1;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
  long sz = ftell(f);
  if (sz < 0 || sz > 65536L || fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    return -1;
  }
  char *buf = malloc((size_t)sz + 1u);
  if (!buf) { fclose(f); return -1; }
  size_t nr = sz ? fread(buf, 1, (size_t)sz, f) : 0u;
  fclose(f);
  buf[nr] = '\0';
  int rc = swat3_settings_load_swat_cfg_buf(s, buf, nr);
  free(buf);
  return rc;
}
