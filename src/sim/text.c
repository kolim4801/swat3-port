/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"
#include "vfs/vfs.h"

struct text_overlay_vec {
  struct swat3_shell_strings **items;
  size_t *count;
  size_t *cap;
};

static int text_load_table(struct swat3_vfs *vfs, const char *path,
                           struct swat3_shell_strings *out)
{
  if (!vfs || !path || !out)
    return -1;
  uint8_t *buf = NULL;
  size_t len = 0u;
  if (swat3_vfs_slurp(vfs, path, &buf, &len) != 0)
    return -1;
  int rc = swat3_fmt_parse_shell_strings((const char *)buf, len, out, NULL);
  free(buf);
  return rc;
}

static int text_visit_overlay_cb(const char *data, size_t len, void *ctx)
{
  struct text_overlay_vec *vec = ctx;
  struct swat3_shell_strings parsed = {0};
  size_t err_line = 0u;
  if (swat3_fmt_parse_shell_strings(data, len, &parsed, &err_line) != 0) {
    swat3_log(SWAT3_LOG_WARN, "text", "ignoring malformed overlay string table at line %zu", err_line);
    return 0;
  }
  if (*vec->count == *vec->cap) {
    size_t ncap = *vec->cap ? (*vec->cap * 2u) : 4u;
    struct swat3_shell_strings *grown = realloc(*vec->items, ncap * sizeof *grown);
    if (!grown) {
      swat3_fmt_free_shell_strings(&parsed);
      return -1;
    }
    *vec->items = grown;
    *vec->cap = ncap;
  }
  (*vec->items)[(*vec->count)++] = parsed;
  return 0;
}

void swat3_text_init(struct swat3_text_catalog *cat)
{
  if (!cat)
    return;
  memset(cat, 0, sizeof *cat);
}

void swat3_text_clear_mission(struct swat3_text_catalog *cat)
{
  if (!cat)
    return;
  if (cat->has_mission_local) {
    swat3_fmt_free_shell_strings(&cat->mission_local);
    cat->has_mission_local = 0;
  }
}

void swat3_text_free(struct swat3_text_catalog *cat)
{
  if (!cat)
    return;
  swat3_text_clear_mission(cat);
  swat3_fmt_free_shell_strings(&cat->global_base);
  swat3_fmt_free_shell_strings(&cat->menu_base);
  for (size_t i = 0; i < cat->nmod_global; i++)
    swat3_fmt_free_shell_strings(&cat->mod_global[i]);
  free(cat->mod_global);
  for (size_t i = 0; i < cat->nmod_menu; i++)
    swat3_fmt_free_shell_strings(&cat->mod_menu[i]);
  free(cat->mod_menu);
  memset(cat, 0, sizeof *cat);
}

static int text_load_table_any(struct swat3_vfs *vfs, const char *const *paths,
                               size_t npaths, const char *fallback_base,
                               struct swat3_shell_strings *out)
{
  for (size_t i = 0; i < npaths; i++) {
    if (text_load_table(vfs, paths[i], out) == 0)
      return 0;
    swat3_fmt_free_shell_strings(out);
  }
  if (fallback_base) {
    uint8_t *buf = NULL;
    size_t len = 0u;
    if (swat3_vfs_slurp_basename(vfs, fallback_base, &buf, &len) == 0) {
      int rc = swat3_fmt_parse_shell_strings((const char *)buf, len, out, NULL);
      free(buf);
      if (rc == 0)
        return 0;
      swat3_fmt_free_shell_strings(out);
    }
  }
  return -1;
}

int swat3_text_load(struct swat3_text_catalog *cat, struct swat3_vfs *vfs)
{
  if (!cat)
    return -1;
  swat3_text_free(cat);
  if (!vfs)
    return 0;

  static const char *const k_global_paths[] = {
    "strings.dat", "SWATDATA/strings.dat", "SWATDATA/Data/strings.dat"
  };
  static const char *const k_menu_paths[] = {
    "SWATDATA/Data/Global/MenuStrings.dat", "MenuStrings.dat"
  };
  (void)text_load_table_any(vfs, k_global_paths,
                             sizeof k_global_paths / sizeof k_global_paths[0],
                             "strings.dat", &cat->global_base);
  (void)text_load_table_any(vfs, k_menu_paths,
                             sizeof k_menu_paths / sizeof k_menu_paths[0],
                             "MenuStrings.dat", &cat->menu_base);

  struct text_overlay_vec gvec = { &cat->mod_global, &cat->nmod_global, &cat->cap_mod_global };
  if (swat3_vfs_visit_basename(vfs, "modstrings.dat", text_visit_overlay_cb, &gvec) != 0) {
    swat3_text_free(cat);
    return -1;
  }
  struct text_overlay_vec mvec = { &cat->mod_menu, &cat->nmod_menu, &cat->cap_mod_menu };
  if (swat3_vfs_visit_basename(vfs, "modmenustrings.dat", text_visit_overlay_cb, &mvec) != 0) {
    swat3_text_free(cat);
    return -1;
  }
  cat->loaded = 1;
  return 0;
}

void swat3_text_load_mission(struct swat3_text_catalog *cat, struct swat3_vfs *vfs,
                             const char *map, int allow_loose)
{
  if (!cat)
    return;
  swat3_text_clear_mission(cat);
  if (!vfs || !map || !*map)
    return;
  uint8_t *buf = NULL;
  size_t len = 0u;
  int ok = allow_loose
         ? swat3_vfs_slurp_mission_loose(vfs, map, "data/strings.dat", &buf, &len)
         : swat3_vfs_slurp_mission(vfs, map, "data/strings.dat", &buf, &len);
  if (ok != 0 && allow_loose) {
    char mpath[160];
    int n = snprintf(mpath, sizeof mpath, "missions/%s/data/strings.dat", map);
    if (n > 0 && (size_t)n < sizeof mpath)
      ok = swat3_vfs_slurp(vfs, mpath, &buf, &len);
  }
  if (ok != 0)
    ok = swat3_vfs_slurp_mission(vfs, map, "strings.dat", &buf, &len);
  if (ok != 0 || !buf)
    return;
  if (swat3_fmt_parse_shell_strings((const char *)buf, len, &cat->mission_local, NULL) == 0)
    cat->has_mission_local = 1;
  else
    swat3_fmt_free_shell_strings(&cat->mission_local);
  free(buf);
}

const char *swat3_text_strip_prefix(const char *token)
{
  if (!token)
    return "";
  if ((token[0] == '$' || token[0] == '#') && token[1] != '\0')
    return token + 1;
  return token;
}

const char *swat3_text_find_global(const struct swat3_text_catalog *cat, const char *key)
{
  if (!cat || !key || !*key)
    return NULL;
  const char *k = swat3_text_strip_prefix(key);
  if (!*k)
    return NULL;
  if (cat->has_mission_local) {
    const struct swat3_shell_string *e = swat3_shell_find_string(&cat->mission_local, k);
    if (e && e->value)
      return e->value;
  }
  for (size_t i = cat->nmod_global; i > 0u; i--) {
    const struct swat3_shell_string *e = swat3_shell_find_string(&cat->mod_global[i - 1u], k);
    if (e && e->value)
      return e->value;
  }
  if (cat->global_base.nentries > 0u) {
    const struct swat3_shell_string *e = swat3_shell_find_string(&cat->global_base, k);
    if (e && e->value)
      return e->value;
  }
  return NULL;
}

const char *swat3_text_find_menu(const struct swat3_text_catalog *cat, const char *key)
{
  if (!cat || !key || !*key)
    return NULL;
  const char *k = swat3_text_strip_prefix(key);
  if (!*k)
    return NULL;
  for (size_t i = cat->nmod_menu; i > 0u; i--) {
    const struct swat3_shell_string *e = swat3_shell_find_string(&cat->mod_menu[i - 1u], k);
    if (e && e->value)
      return e->value;
  }
  if (cat->menu_base.nentries > 0u) {
    const struct swat3_shell_string *e = swat3_shell_find_string(&cat->menu_base, k);
    if (e && e->value)
      return e->value;
  }
  return NULL;
}

const char *swat3_text_find(const struct swat3_text_catalog *cat, const char *key)
{
  const char *v = swat3_text_find_global(cat, key);
  return v ? v : swat3_text_find_menu(cat, key);
}

const char *swat3_text_resolve(const struct swat3_text_catalog *cat, const char *key,
                               char *scratch, size_t cap)
{
  const char *found = swat3_text_find(cat, key);
  if (found)
    return found;
  const char *k = swat3_text_strip_prefix(key);
  return swat3_shell_resolve_string(NULL, k, scratch, cap);
}

const char *swat3_text_resolve_con_label(const struct swat3_text_catalog *cat,
                                         const char *token, char *scratch, size_t cap)
{
  if (!token || !*token)
    return "";
  if (token[0] == '#' || token[0] == '$')
    return swat3_text_resolve(cat, token, scratch, cap);
  const char *found = swat3_text_find(cat, token);
  return found ? found : token;
}

size_t swat3_text_unescape_display(const char *src, char *dst, size_t cap)
{
  if (!dst || !cap)
    return 0u;
  if (!src) {
    dst[0] = '\0';
    return 0u;
  }
  size_t w = 0u;
  for (size_t r = 0u; src[r] && w + 1u < cap; r++) {
    if (src[r] == '\\' && src[r + 1u] == 'n') {
      dst[w++] = '\n';
      r++;
    } else {
      dst[w++] = src[r];
    }
  }
  dst[w] = '\0';
  return w;
}
