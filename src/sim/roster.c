/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/roster.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/replay.h"
#include "fmt/mission.h"
#include "fmt/shell.h"
#include "vfs/vfs.h"

_Static_assert(sizeof(struct swat3_roster_catalog) <= 128,
               "swat3_roster_catalog inline footprint exceeds stack budget");

static char r_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static char r_hi(char c)
{
  return (c >= 'a' && c <= 'z') ? (char)(c - ('a' - 'A')) : c;
}

static int r_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (r_lo(*a) != r_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int r_istarts(const char *s, const char *prefix)
{
  if (!s || !prefix)
    return 0;
  while (*prefix) {
    if (!*s || r_lo(*s) != r_lo(*prefix))
      return 0;
    s++;
    prefix++;
  }
  return 1;
}

static int r_iends(const char *s, const char *suffix)
{
  if (!s || !suffix)
    return 0;
  size_t sl = strlen(s), sufl = strlen(suffix);
  if (sl < sufl)
    return 0;
  return r_ieq(s + sl - sufl, suffix);
}

static const char *r_istrstr(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle)
    return NULL;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p; p++) {
    size_t i = 0;
    while (i < nl && p[i] && r_lo(p[i]) == r_lo(needle[i]))
      i++;
    if (i == nl)
      return p;
  }
  return NULL;
}

static void r_copy(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0)
    return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t i = 0;
  while (i + 1 < cap && src[i]) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

static void r_trim_copy(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0)
    return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  while (*src == ' ' || *src == '\t' || *src == '\r' || *src == '\n')
    src++;
  size_t len = strlen(src);
  if (len >= cap)
    len = cap - 1;
  while (len > 0 && (src[len - 1] == ' ' || src[len - 1] == '\t' ||
                     src[len - 1] == '\r' || src[len - 1] == '\n'))
    len--;
  memcpy(dst, src, len);
  dst[len] = '\0';
}

static const char *const s_races[6] = { "W", "WB", "WG", "B", "H", "A" };

const char *const *swat3_roster_races(size_t *out_count)
{
  if (out_count)
    *out_count = sizeof s_races / sizeof s_races[0];
  return s_races;
}

static int valid_race(const char *race, char out[4])
{
  char trimmed[8];
  r_trim_copy(trimmed, sizeof trimmed, race);
  if (!trimmed[0])
    return 0;
  for (size_t i = 0; i < sizeof s_races / sizeof s_races[0]; i++) {
    if (r_ieq(trimmed, s_races[i])) {
      r_copy(out, 4, s_races[i]);
      return 1;
    }
  }
  return 0;
}

static int parse_u_clamp(const char *s, int lo, int hi, int fallback)
{
  if (!s)
    return fallback;
  while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
    s++;
  if (!*s)
    return fallback;
  errno = 0;
  char *end = NULL;
  long v = strtol(s, &end, 10);
  if (end == s)
    return fallback;
  while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')
    end++;
  if (*end != '\0')
    return fallback;
  if (errno == ERANGE)
    return v < 0 ? lo : hi;
  if (v < (long)lo) return lo;
  if (v > (long)hi) return hi;
  return (int)v;
}

static uint32_t parse_u32_clamp(const char *s, uint32_t fallback)
{
  if (!s)
    return fallback;
  while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
    s++;
  if (s[0] < '0' || s[0] > '9')
    return fallback;
  errno = 0;
  char *end = NULL;
  unsigned long v = strtoul(s, &end, 10);
  if (end == s)
    return fallback;
  while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')
    end++;
  if (*end != '\0')
    return fallback;
  if (errno == ERANGE || v > (unsigned long)UINT32_MAX)
    return UINT32_MAX;
  return (uint32_t)v;
}

static void split_last_callsign(const char *raw, char *out_last, size_t last_sz,
                                char *out_call, size_t call_sz)
{
  if (out_last && last_sz) out_last[0] = '\0';
  if (out_call && call_sz) out_call[0] = '\0';
  if (!raw)
    return;
  const char *lp = strchr(raw, '(');
  if (!lp) {
    r_trim_copy(out_last, last_sz, raw);
    return;
  }
  size_t base_len = (size_t)(lp - raw);
  while (base_len > 0 && (raw[base_len - 1] == ' ' || raw[base_len - 1] == '\t'))
    base_len--;
  char tmp[64];
  if (base_len >= sizeof tmp) base_len = sizeof tmp - 1;
  memcpy(tmp, raw, base_len);
  tmp[base_len] = '\0';
  r_trim_copy(out_last, last_sz, tmp);

  const char *rp = strchr(lp + 1, ')');
  size_t clen = rp ? (size_t)(rp - (lp + 1)) : strlen(lp + 1);
  if (clen >= sizeof tmp) clen = sizeof tmp - 1;
  memcpy(tmp, lp + 1, clen);
  tmp[clen] = '\0';
  r_trim_copy(out_call, call_sz, tmp);
}

static void parse_medals_tuple(const char *s, uint8_t medals[4])
{
  memset(medals, 0, 4);
  if (!s)
    return;
  int idx = 0;
  const char *p = s;
  while (*p && idx < 4) {
    if (*p >= '0' && *p <= '9') {
      errno = 0;
      char *end = NULL;
      unsigned long v = strtoul(p, &end, 10);
      if (end == p) {
        p++;
        continue;
      }
      if (errno == ERANGE || v > 255ul)
        v = 255ul;
      medals[idx++] = (uint8_t)v;
      p = end;
    } else {
      p++;
    }
  }
}

static void strip_brackets(const char *src, char *dst, size_t cap)
{
  if (!src || !*src) {
    if (dst && cap) dst[0] = '\0';
    return;
  }
  size_t n = strlen(src);
  size_t s = (src[0] == '[') ? 1 : 0;
  size_t e = (n > s && src[n - 1] == ']') ? (n - 1) : n;
  size_t len = e - s;
  if (len >= cap) len = cap - 1;
  memcpy(dst, src + s, len);
  dst[len] = '\0';
}

static void init_synthetic_officers(struct swat3_roster_catalog *cat)
{
  memset(cat->officers, 0, SWAT3_ROSTER_COUNT * sizeof(*cat->officers));
  for (int id = 0; id < SWAT3_ROSTER_COUNT; id++) {
    struct swat3_officer_def *o = &cat->officers[id];
    o->id = (uint8_t)id;
    r_copy(o->model, sizeof o->model, "swt");
    r_copy(o->armor, sizeof o->armor, "swt");
    o->stress = 8;
    o->marksmanship = 10;
    o->aggression = 0;
    o->years = (id == 0) ? 0 : (uint8_t)(4 + (id % 16));
    if (id == 0) {
      o->rank = 'A';
      o->squad = 1;
      r_copy(o->race, sizeof o->race, "W");
      r_copy(o->mugshot, sizeof o->mugshot, "default");
      r_copy(o->first, sizeof o->first, "LAPD");
      r_copy(o->last, sizeof o->last, "Officer");
      r_copy(o->callsign, sizeof o->callsign, "D0");
    } else if (id <= 6) {
      o->rank = 'S';
      o->squad = (uint8_t)id;
      o->serial = 200000u + (uint32_t)id * 1111u;
      r_copy(o->race, sizeof o->race, s_races[id % 6]);
      snprintf(o->mugshot, sizeof o->mugshot, "Face%02d", id);
      snprintf(o->first, sizeof o->first, "Trainee-%d", id);
      snprintf(o->last, sizeof o->last, "Sgt-%d", id);
      snprintf(o->callsign, sizeof o->callsign, "S%d", id);
      snprintf(o->nick, sizeof o->nick, "S-%d", id);
    } else if (id <= 18) {
      int sq = ((id - 7) / 2) + 1;
      o->rank = 'E';
      o->squad = (uint8_t)sq;
      o->serial = 100000u + (uint32_t)id * 1234u;
      r_copy(o->race, sizeof o->race, s_races[id % 6]);
      snprintf(o->mugshot, sizeof o->mugshot, "Face%02d", id);
      snprintf(o->first, sizeof o->first, "Trainee-%d", id);
      snprintf(o->last, sizeof o->last, "Lead-%d", id);
      snprintf(o->callsign, sizeof o->callsign, "L%d", id);
      snprintf(o->nick, sizeof o->nick, "Element-%d", sq);
    } else {
      int sq = ((id - 19) / 8) + 1;
      o->rank = 'A';
      o->squad = (uint8_t)sq;
      o->serial = 120000u + (uint32_t)id * 777u;
      r_copy(o->race, sizeof o->race, s_races[id % 6]);
      snprintf(o->mugshot, sizeof o->mugshot, "Face%02d", id);
      snprintf(o->first, sizeof o->first, "Trainee-%d", id);
      snprintf(o->last, sizeof o->last, "Unit-%d", id);
      snprintf(o->callsign, sizeof o->callsign, "A%d", id);
      snprintf(o->nick, sizeof o->nick, "D-%d", id);
    }
    snprintf(o->bio, sizeof o->bio, "Synthetic squad %u officer record.",
             (unsigned)o->squad);
  }
}

static void *roster_grow_alloc(void *cur_buf, uint32_t *cap, uint32_t count,
                               size_t elem_sz, uint32_t init_cap, uint32_t hard_max)
{
  size_t sz_lim = SIZE_MAX / elem_sz;
  uint32_t lim = sz_lim < (size_t)hard_max ? (uint32_t)sz_lim : hard_max;
  if (*cap >= lim || count >= lim)
    return NULL;
  uint32_t next_cap = *cap ? (*cap > lim / 2u ? lim : *cap * 2u)
                           : (init_cap > lim ? lim : init_cap);
  if (next_cap <= count)
    return NULL;
  void *p = realloc(cur_buf, (size_t)next_cap * elem_sz);
  if (!p)
    return NULL;
  *cap = next_cap;
  return p;
}

static void *roster_reserve_alloc(void *cur_buf, uint32_t *cap, uint32_t need,
                                  size_t elem_sz, uint32_t hard_max)
{
  size_t sz_lim = SIZE_MAX / elem_sz;
  uint32_t lim = sz_lim < (size_t)hard_max ? (uint32_t)sz_lim : hard_max;
  if (need > lim)
    return NULL;
  uint32_t next_cap = *cap ? *cap : 64u;
  while (next_cap < need)
    next_cap = (next_cap > lim / 2u) ? lim : (next_cap * 2u);
  void *p = realloc(cur_buf, (size_t)next_cap * elem_sz);
  if (!p)
    return NULL;
  *cap = next_cap;
  return p;
}

static int ensure_char_capacity(struct swat3_roster_catalog *cat, uint32_t need)
{
  if (need <= cat->cap_chars)
    return need <= 65535u ? 0 : -1;
  struct swat3_char_def *p = roster_reserve_alloc(
      cat->chars, &cat->cap_chars, need, sizeof *p, 65535u);
  if (!p)
    return -1;
  cat->chars = p;
  return 0;
}

static int ensure_skin_capacity(struct swat3_roster_catalog *cat, uint32_t need)
{
  if (need <= cat->cap_skins)
    return need <= SWAT3_MAX_SKINS ? 0 : -1;
  struct swat3_skin_def *p = roster_reserve_alloc(
      cat->skins, &cat->cap_skins, need, sizeof *p, SWAT3_MAX_SKINS);
  if (!p)
    return -1;
  cat->skins = p;
  return 0;
}

static int grow_chars(struct swat3_roster_catalog *cat)
{
  if (cat->nchars < cat->cap_chars)
    return 0;
  struct swat3_char_def *p = roster_grow_alloc(
      cat->chars, &cat->cap_chars, cat->nchars, sizeof *p, 64u, 65535u);
  if (!p)
    return -1;
  cat->chars = p;
  return 0;
}

static int grow_skins(struct swat3_roster_catalog *cat)
{
  if (cat->nskins < cat->cap_skins)
    return 0;
  struct swat3_skin_def *p = roster_grow_alloc(
      cat->skins, &cat->cap_skins, cat->nskins, sizeof *p, 64u, SWAT3_MAX_SKINS);
  if (!p)
    return -1;
  cat->skins = p;
  return 0;
}

static int grow_camos(struct swat3_roster_catalog *cat)
{
  if (cat->ncamos < cat->cap_camos)
    return 0;
  struct swat3_camo_def *p = roster_grow_alloc(
      cat->camos, &cat->cap_camos, cat->ncamos, sizeof *p, 16u, SWAT3_CAMO_NONE);
  if (!p)
    return -1;
  cat->camos = p;
  return 0;
}

static int grow_overrides(struct swat3_roster_catalog *cat)
{
  if (cat->noverrides < cat->cap_overrides)
    return 0;
  struct swat3_camo_override *p = roster_grow_alloc(
      cat->overrides, &cat->cap_overrides, cat->noverrides, sizeof *p, 64u, 65535u);
  if (!p)
    return -1;
  cat->overrides = p;
  return 0;
}

static int parse_officers_buf(struct swat3_roster_catalog *cat,
                              const char *data, size_t len)
{
  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text(data, len, SWAT3_OFFICERS, &doc, NULL) != 0)
    return -1;
  for (size_t b = 0; b < doc.nblocks; b++) {
    const struct swat3_mission_block *blk = &doc.blocks[b];
    if (blk->section == SWAT3_SECTION_OFFICERS) {
      for (size_t r = 0; r < blk->nrows; r++) {
        const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
        if (row->nfields < 7)
          continue;
        const char *const *f = doc.fields + row->first_field;
        if (!f[0] || f[0][0] < '0' || f[0][0] > '9')
          continue;
        errno = 0;
        char *id_end = NULL;
        long raw_id = strtol(f[0], &id_end, 10);
        if (errno != 0 || id_end == f[0] || *id_end != '\0' ||
            raw_id < 0 || raw_id >= SWAT3_ROSTER_COUNT)
          continue;
        int id = (int)raw_id;
        struct swat3_officer_def *o = &cat->officers[id];
        o->id = (uint8_t)id;
        char rk = (char)r_hi(f[1][0]);
        o->rank = (rk == 'S' || rk == 'E') ? rk : 'A';
        o->squad = (uint8_t)parse_u_clamp(f[2], 1, 6, 1);
        o->serial = parse_u32_clamp(f[3], o->serial);
        if (!valid_race(f[4], o->race))
          r_copy(o->race, sizeof o->race, "W");
        {
          char mug[sizeof o->mugshot];
          r_trim_copy(mug, sizeof mug, f[5]);
          if (mug[0])
            r_copy(o->mugshot, sizeof o->mugshot, mug);
        }
        parse_medals_tuple(f[6], o->medals);
      }
    } else if (blk->section == SWAT3_SECTION_STRINGS) {
      for (size_t r = 0; r < blk->nrows; r++) {
        const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
        if (row->nfields < 2)
          continue;
        char key[64];
        strip_brackets(doc.fields[row->first_field], key, sizeof key);
        const char *val = doc.fields[row->first_field + 1];
        if (!r_istarts(key, "Officer") || key[7] < '0' || key[7] > '9')
          continue;
        errno = 0;
        char *end = NULL;
        long id = strtol(key + 7, &end, 10);
        if (errno != 0 || end == key + 7 || *end != '_' ||
            id < 0 || id >= SWAT3_ROSTER_COUNT)
          continue;
        struct swat3_officer_def *o = &cat->officers[id];
        const char *sfx = end + 1;
        if (r_ieq(sfx, "FirstName")) {
          char tfirst[sizeof o->first];
          r_trim_copy(tfirst, sizeof tfirst, val);
          if (tfirst[0])
            r_copy(o->first, sizeof o->first, tfirst);
        } else if (r_ieq(sfx, "LastName")) {
          char tlast[sizeof o->last], tcall[sizeof o->callsign];
          split_last_callsign(val, tlast, sizeof tlast, tcall, sizeof tcall);
          if (tlast[0])
            r_copy(o->last, sizeof o->last, tlast);
          if (val && strchr(val, '(') != NULL)
            r_copy(o->callsign, sizeof o->callsign, tcall);
        } else if (r_ieq(sfx, "Nickname")) {
          r_trim_copy(o->nick, sizeof o->nick, val);
        } else if (r_ieq(sfx, "Bio")) {
          r_trim_copy(o->bio, sizeof o->bio, val);
        }
      }
    }
  }
  swat3_fmt_free_mission_text(&doc);
  return 0;
}

static int parse_chars_buf(const char *data, size_t len, void *ctx,
                           enum swat3_mission_format fmt)
{
  struct swat3_roster_catalog *cat = ctx;
  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text(data, len, fmt, &doc, NULL) != 0)
    return -1;
  int rc = 0;
  for (size_t i = 0; i < doc.nrows; i++) {
    const struct swat3_mission_row *row = &doc.rows[i];
    if (row->nfields < 8)
      continue;
    const char *const *f = doc.fields + row->first_field;
    if (!f[0] || !f[0][0])
      continue;
    if (grow_chars(cat) != 0) {
      rc = -1;
      break;
    }
    struct swat3_char_def *c = &cat->chars[cat->nchars++];
    memset(c, 0, sizeof *c);
    r_copy(c->id, sizeof c->id, f[0]);
    c->stress = (uint8_t)parse_u_clamp(f[1], 0, 255, 0);
    c->marksmanship = (uint8_t)parse_u_clamp(f[2], 0, 255, 0);
    c->aggression = (uint8_t)parse_u_clamp(f[3], 0, 255, 0);
    c->years = (uint8_t)parse_u_clamp(f[4], 0, 255, 0);
    c->hostile = (uint8_t)parse_u_clamp(f[5], 0, 255, 0);
    c->is_mission = (uint8_t)(fmt == SWAT3_MISSION_CHARACTERS);
    r_copy(c->model, sizeof c->model, f[6]);
    r_copy(c->armor, sizeof c->armor, f[7]);
    if (row->nfields >= 9) {
      char raw_dn[128];
      r_trim_copy(raw_dn, sizeof raw_dn, f[8]);
      if (raw_dn[0] == '$' && raw_dn[1] != '\0') {
        r_copy(c->name_key, sizeof c->name_key, raw_dn + 1);
        r_copy(c->display_name, sizeof c->display_name, raw_dn + 1);
      } else {
        c->name_key[0] = '\0';
        r_copy(c->display_name, sizeof c->display_name, raw_dn);
      }
    }
  }
  swat3_fmt_free_mission_text(&doc);
  return rc;
}

static int load_mod_chars_cb(const char *data, size_t len, void *ctx)
{
  return parse_chars_buf(data, len, ctx, SWAT3_GLOBAL_CHARACTERS);
}

static int parse_skins_buf(const char *data, size_t len, void *ctx,
                           enum swat3_mission_format fmt)
{
  struct swat3_roster_catalog *cat = ctx;
  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text(data, len, fmt, &doc, NULL) != 0)
    return -1;
  int rc = 0;
  for (size_t i = 0; i < doc.nrows; i++) {
    const struct swat3_mission_row *row = &doc.rows[i];
    if (row->nfields < 3)
      continue;
    const char *const *f = doc.fields + row->first_field;
    if (!f[0] || !f[0][0])
      continue;
    if (grow_skins(cat) != 0) {
      rc = -1;
      break;
    }
    struct swat3_skin_def *sk = &cat->skins[cat->nskins++];
    memset(sk, 0, sizeof *sk);
    r_copy(sk->id, sizeof sk->id, f[0]);
    r_copy(sk->lod0, sizeof sk->lod0, f[1]);
    r_copy(sk->lod1, sizeof sk->lod1, f[2]);
    if (row->nfields >= 4)
      r_copy(sk->footstep, sizeof sk->footstep, f[3]);
    if (row->nfields >= 5)
      sk->gas_resistant = (uint8_t)parse_u_clamp(f[4], 0, 1, 0);
    if (row->nfields >= 15) {
      for (size_t m = 0; m < 10; m++)
        sk->face_metrics[m] = (uint16_t)parse_u_clamp(f[5 + m], 0, 65535, 0);
    }
  }
  swat3_fmt_free_mission_text(&doc);
  return rc;
}

static int load_mod_skins_cb(const char *data, size_t len, void *ctx)
{
  return parse_skins_buf(data, len, ctx, SWAT3_GLOBAL_SKINS);
}

static int parse_camo_cb(const char *data, size_t len, void *ctx)
{
  struct swat3_roster_catalog *cat = ctx;
  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text(data, len, SWAT3_CAMO, &doc, NULL) != 0)
    return -1;
  int rc = 0;
  for (size_t b = 0; b < doc.nblocks && rc == 0; b++) {
    const struct swat3_mission_block *blk = &doc.blocks[b];
    if (blk->section == SWAT3_SECTION_CAMOS) {
      for (size_t r = 0; r < blk->nrows; r++) {
        const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
        if (row->nfields < 4)
          continue;
        const char *const *f = doc.fields + row->first_field;
        if (!f[0] || !f[0][0])
          continue;
        int idx = swat3_roster_find_camo(cat, f[0]);
        if (idx < 0) {
          if (grow_camos(cat) != 0) {
            rc = -1;
            break;
          }
          idx = (int)cat->ncamos++;
          memset(&cat->camos[idx], 0, sizeof cat->camos[idx]);
        }
        struct swat3_camo_def *cm = &cat->camos[idx];
        r_copy(cm->id, sizeof cm->id, f[0]);
        cm->goodguy = (uint8_t)parse_u_clamp(f[1], 0, 1, 0);
        r_copy(cm->example_bmp, sizeof cm->example_bmp, f[2]);
        char raw_cn[128];
        r_trim_copy(raw_cn, sizeof raw_cn, f[3]);
        cm->compat_untrimmed_literal = (uint8_t)(f[3][0] != '$');
        if (raw_cn[0] == '$' && raw_cn[1] != '\0') {
          const char *nk = raw_cn + 1;
          r_copy(cm->name_key, sizeof cm->name_key, nk);
          r_copy(cm->name, sizeof cm->name, nk);
        } else {
          cm->name_key[0] = '\0';
          r_copy(cm->name, sizeof cm->name, raw_cn);
        }
      }
    } else if (blk->section == SWAT3_SECTION_CAMO_TEXTURES) {
      for (size_t r = 0; r < blk->nrows; r++) {
        const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
        if (row->nfields < 4)
          continue;
        const char *const *f = doc.fields + row->first_field;
        if (!f[0] || !f[0][0] || !f[1] || !f[1][0] || !f[2] || !f[2][0] || !f[3] || !f[3][0])
          continue;
        if (grow_overrides(cat) != 0) {
          rc = -1;
          break;
        }
        struct swat3_camo_override *ov = &cat->overrides[cat->noverrides++];
        memset(ov, 0, sizeof *ov);
        r_copy(ov->camo, sizeof ov->camo, f[0]);
        r_copy(ov->skin, sizeof ov->skin, f[1]);
        r_copy(ov->src_tex, sizeof ov->src_tex, f[2]);
        r_copy(ov->dst_tex, sizeof ov->dst_tex, f[3]);
      }
    }
  }
  swat3_fmt_free_mission_text(&doc);
  return rc;
}

static int has_nonws(const char *s)
{
  if (!s)
    return 0;
  while (*s) {
    if (*s != ' ' && *s != '\t' && *s != '\r' && *s != '\n')
      return 1;
    s++;
  }
  return 0;
}

static const char *lookup_last_string(const struct swat3_shell_strings *strings,
                                      const char *key)
{
  if (!strings || !key || !*key)
    return NULL;
  for (size_t e = strings->nentries; e > 0; e--) {
    if (r_ieq(strings->entries[e - 1].key, key))
      return has_nonws(strings->entries[e - 1].value)
                 ? strings->entries[e - 1].value
                 : NULL;
  }
  return NULL;
}

static int resolve_strings_range(struct swat3_roster_catalog *cat,
                                 const char *data, size_t len,
                                 int want_mission, int include_camos)
{
  struct swat3_shell_strings strings;
  if (swat3_fmt_parse_shell_strings(data, len, &strings, NULL) != 0)
    return -1;
  if (include_camos) {
    for (uint32_t i = 0; i < cat->ncamos; i++) {
      struct swat3_camo_def *cm = &cat->camos[i];
      const char *raw = lookup_last_string(&strings, cm->name_key);
      if (raw) {
        char val[sizeof cm->name];
        r_trim_copy(val, sizeof val, raw);
        if (val[0])
          r_copy(cm->name, sizeof cm->name, val);
      }
    }
  }
  for (uint32_t i = 0; i < cat->nchars; i++) {
    struct swat3_char_def *c = &cat->chars[i];
    if ((c->is_mission != 0) != (want_mission != 0))
      continue;
    const char *raw = lookup_last_string(&strings, c->name_key);
    if (raw) {
      char val[sizeof c->display_name];
      r_trim_copy(val, sizeof val, raw);
      if (val[0])
        r_copy(c->display_name, sizeof c->display_name, val);
    }
  }
  swat3_fmt_free_shell_strings(&strings);
  return 0;
}

static int resolve_camo_strings_cb(const char *data, size_t len, void *ctx)
{
  return resolve_strings_range(ctx, data, len, 0, 1);
}

static int resolve_mission_strings_cb(const char *data, size_t len, void *ctx)
{
  return resolve_strings_range(ctx, data, len, 1, 0);
}

static int resolve_mission_strings_best_effort_cb(const char *data, size_t len, void *ctx)
{
  (void)resolve_strings_range(ctx, data, len, 1, 0);
  return 0;
}

static void populate_synthetic_chars_skins_camos(struct swat3_roster_catalog *cat,
                                                 int fill_chars, int fill_skins,
                                                 int fill_camos)
{
  if (fill_chars) {
    for (int id = 0; id < SWAT3_ROSTER_COUNT; id++) {
      if (grow_chars(cat) != 0)
        break;
      struct swat3_char_def *c = &cat->chars[cat->nchars++];
      memset(c, 0, sizeof *c);
      if (id == 0)
        r_copy(c->id, sizeof c->id, "default");
      else
        snprintf(c->id, sizeof c->id, "officer%d", id);
      c->stress = cat->officers[id].stress;
      c->marksmanship = cat->officers[id].marksmanship;
      c->aggression = cat->officers[id].aggression;
      c->years = cat->officers[id].years;
      r_copy(c->model, sizeof c->model, "swt");
      r_copy(c->armor, sizeof c->armor, "swt");
    }
  }
  if (fill_skins) {
    static const char *const syn_skins[] = {
      "default", "swt_red", "swt_blue", "swt_elem",
      "swt_lgt", "swt_mid", "swt_swt3", "swt_hvy", "swt_beef"
    };
    for (size_t i = 0; i < sizeof syn_skins / sizeof syn_skins[0]; i++) {
      if (grow_skins(cat) != 0)
        break;
      struct swat3_skin_def *sk = &cat->skins[cat->nskins++];
      memset(sk, 0, sizeof *sk);
      r_copy(sk->id, sizeof sk->id, syn_skins[i]);
      if (strcmp(syn_skins[i], "default") == 0) {
        r_copy(sk->lod0, sizeof sk->lod0, "mp5");
        r_copy(sk->lod1, sizeof sk->lod1, "0");
      } else {
        snprintf(sk->lod0, sizeof sk->lod0, "%s_high", syn_skins[i]);
        snprintf(sk->lod1, sizeof sk->lod1, "%s_low", syn_skins[i]);
        r_copy(sk->footstep, sizeof sk->footstep, "sneaker");
        sk->gas_resistant = 1;
      }
    }
  }
  if (fill_camos) {
    static const struct {
      const char *id, *name, *bmp;
    } syn_camos[] = {
      { "navy", "Navy Blue", "swt_camo_navy" },
      { "wood", "Woodland", "swt_camo_wood" },
      { "city", "City", "swt_camo_city" }
    };
    for (size_t i = 0; i < sizeof syn_camos / sizeof syn_camos[0]; i++) {
      if (grow_camos(cat) != 0)
        break;
      struct swat3_camo_def *cm = &cat->camos[cat->ncamos++];
      memset(cm, 0, sizeof *cm);
      r_copy(cm->id, sizeof cm->id, syn_camos[i].id);
      cm->goodguy = 1;
      r_copy(cm->example_bmp, sizeof cm->example_bmp, syn_camos[i].bmp);
      snprintf(cm->name_key, sizeof cm->name_key, "%scamo", syn_camos[i].id);
      r_copy(cm->name, sizeof cm->name, syn_camos[i].name);
    }
  }
}

static void merge_chars_into_officers(struct swat3_roster_catalog *cat,
                                      uint32_t start_idx, int include_years,
                                      int only_id)
{
  if (!cat || !cat->officers || !cat->chars)
    return;
  for (uint32_t i = start_idx; i < cat->nchars; i++) {
    const struct swat3_char_def *c = &cat->chars[i];
    if (!r_istarts(c->id, "officer") || c->id[7] < '0' || c->id[7] > '9')
      continue;
    errno = 0;
    char *end = NULL;
    long id = strtol(c->id + 7, &end, 10);
    if (errno != 0 || end == c->id + 7 || *end != '\0' ||
        id < 1 || id >= SWAT3_ROSTER_COUNT)
      continue;
    if (only_id > 0 && (int)id != only_id)
      continue;
    struct swat3_officer_def *o = &cat->officers[id];
    o->stress = c->stress;
    o->marksmanship = c->marksmanship;
    o->aggression = c->aggression;
    if (include_years)
      o->years = c->years;
    if (c->model[0]) r_copy(o->model, sizeof o->model, c->model);
    if (c->armor[0]) r_copy(o->armor, sizeof o->armor, c->armor);
  }
}

static void mix_compat_char_name(struct swat3_replay *r,
                                 const struct swat3_char_def *c)
{
  if (c->name_key[0]) {
    char compat[sizeof c->display_name];
    char raw[sizeof c->name_key + 2];
    raw[0] = '$';
    r_copy(raw + 1, sizeof raw - 1, c->name_key);
    r_trim_copy(compat, sizeof compat, raw);
    swat3_replay_mix_mem(r, compat, strlen(compat) + 1);
  } else {
    swat3_replay_mix_mem(r, c->display_name, strlen(c->display_name) + 1);
  }
}

static void compute_signature(struct swat3_roster_catalog *cat)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_replay_mix_u32(&r, 0x01, cat->base_nchars);
  for (uint32_t i = 0; i < cat->base_nchars; i++) {
    const struct swat3_char_def *c = &cat->chars[i];
    swat3_replay_mix_mem(&r, c->id, strlen(c->id) + 1);
    swat3_replay_mix_u8(&r, 0x02, c->stress);
    swat3_replay_mix_u8(&r, 0x03, c->marksmanship);
    swat3_replay_mix_u8(&r, 0x04, c->aggression);
    swat3_replay_mix_u8(&r, 0x05, c->years);
    swat3_replay_mix_u8(&r, 0x06, c->hostile);
    swat3_replay_mix_mem(&r, c->model, strlen(c->model) + 1);
    swat3_replay_mix_mem(&r, c->armor, strlen(c->armor) + 1);
    mix_compat_char_name(&r, c);
  }
  swat3_replay_mix_u32(&r, 0x07, cat->base_nskins);
  for (uint32_t i = 0; i < cat->base_nskins; i++) {
    const struct swat3_skin_def *sk = &cat->skins[i];
    swat3_replay_mix_mem(&r, sk->id, strlen(sk->id) + 1);
    swat3_replay_mix_mem(&r, sk->lod0, strlen(sk->lod0) + 1);
    swat3_replay_mix_mem(&r, sk->lod1, strlen(sk->lod1) + 1);
    swat3_replay_mix_mem(&r, sk->footstep, strlen(sk->footstep) + 1);
    swat3_replay_mix_u8(&r, 0x08, sk->gas_resistant);
    for (int m = 0; m < 10; m++)
      swat3_replay_mix_u32(&r, 0x12, (uint32_t)sk->face_metrics[m]);
  }
  swat3_replay_mix_u32(&r, 0x09, cat->ncamos);
  for (uint32_t i = 0; i < cat->ncamos; i++) {
    const struct swat3_camo_def *cm = &cat->camos[i];
    swat3_replay_mix_mem(&r, cm->id, strlen(cm->id) + 1);
    swat3_replay_mix_u8(&r, 0x0a, cm->goodguy);
    swat3_replay_mix_mem(&r, cm->example_bmp, strlen(cm->example_bmp) + 1);
    char compat_ck[24];
    if (cm->compat_untrimmed_literal)
      compat_ck[0] = '\0';
    else
      r_copy(compat_ck, sizeof compat_ck, cm->name_key);
    swat3_replay_mix_mem(&r, compat_ck, strlen(compat_ck) + 1);
  }
  swat3_replay_mix_u32(&r, 0x0b, cat->noverrides);
  for (uint32_t i = 0; i < cat->noverrides; i++) {
    const struct swat3_camo_override *ov = &cat->overrides[i];
    swat3_replay_mix_mem(&r, ov->camo, strlen(ov->camo) + 1);
    swat3_replay_mix_mem(&r, ov->skin, strlen(ov->skin) + 1);
    swat3_replay_mix_mem(&r, ov->src_tex, strlen(ov->src_tex) + 1);
    swat3_replay_mix_mem(&r, ov->dst_tex, strlen(ov->dst_tex) + 1);
  }
  for (int i = 0; i < SWAT3_ROSTER_COUNT; i++) {
    const struct swat3_officer_def *o = &cat->base_officers[i];
    swat3_replay_mix_u8(&r, 0x0c, o->id);
    swat3_replay_mix_u8(&r, 0x0d, (uint8_t)o->rank);
    swat3_replay_mix_u8(&r, 0x0e, o->squad);
    swat3_replay_mix_u32(&r, 0x0f, o->serial);
    for (int m = 0; m < 4; m++)
      swat3_replay_mix_u8(&r, 0x13, o->medals[m]);
    swat3_replay_mix_u8(&r, 0x14, o->stress);
    swat3_replay_mix_u8(&r, 0x10, o->marksmanship);
    swat3_replay_mix_u8(&r, 0x15, o->aggression);
    swat3_replay_mix_u8(&r, 0x11, o->years);
    swat3_replay_mix_mem(&r, o->race, strlen(o->race) + 1);
    swat3_replay_mix_mem(&r, o->mugshot, strlen(o->mugshot) + 1);
    swat3_replay_mix_mem(&r, o->first, strlen(o->first) + 1);
    swat3_replay_mix_mem(&r, o->last, strlen(o->last) + 1);
    swat3_replay_mix_mem(&r, o->callsign, strlen(o->callsign) + 1);
    swat3_replay_mix_mem(&r, o->nick, strlen(o->nick) + 1);
    swat3_replay_mix_mem(&r, o->model, strlen(o->model) + 1);
    swat3_replay_mix_mem(&r, o->armor, strlen(o->armor) + 1);
  }
  cat->signature = swat3_replay_digest(&r);
}

static void compute_mission_signature(struct swat3_roster_catalog *cat)
{
  if (!cat || (cat->nchars <= cat->base_nchars && cat->nskins <= cat->base_nskins)) {
    if (cat)
      cat->mission_signature = 0;
    return;
  }
  struct swat3_replay r;
  swat3_replay_init(&r);
  uint32_t mchars = (cat->nchars > cat->base_nchars) ? (cat->nchars - cat->base_nchars) : 0u;
  swat3_replay_mix_u32(&r, 0x21, mchars);
  for (uint32_t i = cat->base_nchars; i < cat->nchars; i++) {
    const struct swat3_char_def *c = &cat->chars[i];
    swat3_replay_mix_mem(&r, c->id, strlen(c->id) + 1);
    swat3_replay_mix_u8(&r, 0x22, c->stress);
    swat3_replay_mix_u8(&r, 0x23, c->marksmanship);
    swat3_replay_mix_u8(&r, 0x24, c->aggression);
    swat3_replay_mix_u8(&r, 0x25, c->years);
    swat3_replay_mix_u8(&r, 0x26, c->hostile);
    swat3_replay_mix_mem(&r, c->model, strlen(c->model) + 1);
    swat3_replay_mix_mem(&r, c->armor, strlen(c->armor) + 1);
    mix_compat_char_name(&r, c);
  }
  uint32_t mskins = (cat->nskins > cat->base_nskins) ? (cat->nskins - cat->base_nskins) : 0u;
  swat3_replay_mix_u32(&r, 0x27, mskins);
  for (uint32_t i = cat->base_nskins; i < cat->nskins; i++) {
    const struct swat3_skin_def *sk = &cat->skins[i];
    swat3_replay_mix_mem(&r, sk->id, strlen(sk->id) + 1);
    swat3_replay_mix_mem(&r, sk->lod0, strlen(sk->lod0) + 1);
    swat3_replay_mix_mem(&r, sk->lod1, strlen(sk->lod1) + 1);
    swat3_replay_mix_mem(&r, sk->footstep, strlen(sk->footstep) + 1);
    swat3_replay_mix_u8(&r, 0x28, sk->gas_resistant);
    for (int m = 0; m < 10; m++)
      swat3_replay_mix_u32(&r, 0x29, (uint32_t)sk->face_metrics[m]);
  }
  uint64_t sig = swat3_replay_digest(&r);
  cat->mission_signature = sig ? sig : 1ULL;
}

int swat3_roster_resolve_strings(struct swat3_roster_catalog *cat,
                                 struct swat3_vfs *vfs)
{
  if (!cat)
    return -1;
  for (uint32_t i = 0; i < cat->ncamos; i++) {
    if (cat->camos[i].name_key[0])
      r_copy(cat->camos[i].name, sizeof cat->camos[i].name, cat->camos[i].name_key);
  }
  for (uint32_t i = 0; i < cat->nchars; i++) {
    if (!cat->chars[i].is_mission && cat->chars[i].name_key[0])
      r_copy(cat->chars[i].display_name, sizeof cat->chars[i].display_name,
             cat->chars[i].name_key);
  }
  if (!vfs)
    return 0;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (swat3_vfs_slurp(vfs, "strings.dat", &buf, &len) == 0) {
    int rc = resolve_camo_strings_cb((const char *)buf, len, cat);
    free(buf);
    if (rc != 0)
      return -1;
  }
  return swat3_vfs_visit_basename(vfs, "modstrings.dat", resolve_camo_strings_cb, cat);
}

int swat3_roster_load(struct swat3_roster_catalog *cat, struct swat3_vfs *vfs)
{
  if (!cat)
    return -1;
  memset(cat, 0, sizeof *cat);
  cat->officers = calloc(SWAT3_ROSTER_COUNT, sizeof *cat->officers);
  cat->base_officers = calloc(SWAT3_ROSTER_COUNT, sizeof *cat->base_officers);
  if (!cat->officers || !cat->base_officers) {
    swat3_roster_free(cat);
    return -1;
  }

  init_synthetic_officers(cat);

  int has_chars = 0, has_skins = 0, has_camos = 0;
  if (vfs) {
    uint8_t *buf = NULL;
    size_t len = 0;
    if (swat3_vfs_slurp(vfs, "swatdata/data/global/officers.dat", &buf, &len) == 0) {
      int rc = parse_officers_buf(cat, (const char *)buf, len);
      free(buf);
      if (rc != 0) { swat3_roster_free(cat); return -1; }
    }
    if (swat3_vfs_slurp(vfs, "swatdata/data/global/characters.dat", &buf, &len) == 0) {
      has_chars = 1;
      int rc = parse_chars_buf((const char *)buf, len, cat, SWAT3_GLOBAL_CHARACTERS);
      free(buf);
      if (rc != 0) { swat3_roster_free(cat); return -1; }
    }
    if (!has_chars || cat->nchars == 0)
      populate_synthetic_chars_skins_camos(cat, 1, 0, 0);
    if (swat3_vfs_visit_basename(vfs, "modcharacters.dat", load_mod_chars_cb, cat) != 0) {
      swat3_roster_free(cat);
      return -1;
    }

    if (swat3_vfs_slurp(vfs, "swatdata/data/global/skins.dat", &buf, &len) == 0) {
      has_skins = 1;
      int rc = parse_skins_buf((const char *)buf, len, cat, SWAT3_GLOBAL_SKINS);
      free(buf);
      if (rc != 0) { swat3_roster_free(cat); return -1; }
    }
    if (!has_skins || cat->nskins == 0)
      populate_synthetic_chars_skins_camos(cat, 0, 1, 0);
    if (swat3_vfs_visit_basename(vfs, "modskins.dat", load_mod_skins_cb, cat) != 0) {
      swat3_roster_free(cat);
      return -1;
    }

    if (swat3_vfs_slurp(vfs, "swatdata/data/global/camo.dat", &buf, &len) == 0) {
      has_camos = 1;
      int rc = parse_camo_cb((const char *)buf, len, cat);
      free(buf);
      if (rc != 0) { swat3_roster_free(cat); return -1; }
    }
    if (!has_camos || cat->ncamos == 0)
      populate_synthetic_chars_skins_camos(cat, 0, 0, 1);
    if (swat3_vfs_visit_basename(vfs, "modcamo.dat", parse_camo_cb, cat) != 0) {
      swat3_roster_free(cat);
      return -1;
    }
  } else {
    populate_synthetic_chars_skins_camos(cat, 1, 1, 1);
  }

  if (vfs && swat3_roster_resolve_strings(cat, vfs) != 0) {
    swat3_roster_free(cat);
    return -1;
  }

  merge_chars_into_officers(cat, 0, 1, 0);
  memcpy(cat->base_officers, cat->officers, SWAT3_ROSTER_COUNT * sizeof(*cat->officers));
  cat->base_nchars = cat->nchars;
  cat->base_nskins = cat->nskins;
  compute_signature(cat);
  return 0;
}

void swat3_roster_free(struct swat3_roster_catalog *cat)
{
  if (!cat)
    return;
  free(cat->officers);
  free(cat->base_officers);
  free(cat->chars);
  free(cat->skins);
  free(cat->camos);
  free(cat->overrides);
  memset(cat, 0, sizeof *cat);
}

void swat3_roster_rewind_mission(struct swat3_roster_catalog *cat)
{
  if (!cat)
    return;
  if (cat->nchars > cat->base_nchars)
    cat->nchars = cat->base_nchars;
  if (cat->nskins > cat->base_nskins)
    cat->nskins = cat->base_nskins;
  if (cat->officers && cat->base_officers) {
    for (int i = 0; i < SWAT3_ROSTER_COUNT; i++) {
      cat->officers[i].stress = cat->base_officers[i].stress;
      cat->officers[i].marksmanship = cat->base_officers[i].marksmanship;
      cat->officers[i].aggression = cat->base_officers[i].aggression;
      r_copy(cat->officers[i].model, sizeof cat->officers[i].model, cat->base_officers[i].model);
      r_copy(cat->officers[i].armor, sizeof cat->officers[i].armor, cat->base_officers[i].armor);
    }
  }
  cat->mission_signature = 0;
}

static int slurp_mission_companion(struct swat3_vfs *vfs, const char *map_name,
                                   const char *rel_path, const char *alt_root_path,
                                   int allow_loose, uint8_t **out_buf, size_t *out_len)
{
  if (!allow_loose)
    return swat3_vfs_slurp_mission(vfs, map_name, rel_path, out_buf, out_len);
  if (swat3_vfs_slurp_mission_loose(vfs, map_name, rel_path, out_buf, out_len) == 0)
    return 0;
  if (alt_root_path &&
      swat3_vfs_slurp_mission_loose(vfs, map_name, alt_root_path, out_buf, out_len) == 0)
    return 0;
  return -1;
}

static int roster_load_mission_impl(struct swat3_roster_catalog *cat,
                                    struct swat3_vfs *vfs, const char *map_name,
                                    int allow_loose)
{
  if (!cat)
    return -1;
  swat3_roster_rewind_mission(cat);
  if (!vfs || !map_name || !*map_name)
    return 0;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (slurp_mission_companion(vfs, map_name, "data/missioncharacters.dat",
                              "missioncharacters.dat", allow_loose, &buf, &len) == 0) {
    int rc = parse_chars_buf((const char *)buf, len, cat, SWAT3_MISSION_CHARACTERS);
    free(buf);
    if (rc != 0) {
      swat3_roster_rewind_mission(cat);
      return -1;
    }
  }
  if (slurp_mission_companion(vfs, map_name, "data/missionskins.dat",
                              "missionskins.dat", allow_loose, &buf, &len) == 0) {
    int rc = parse_skins_buf((const char *)buf, len, cat, SWAT3_MISSION_SKINS);
    free(buf);
    if (rc != 0) {
      swat3_roster_rewind_mission(cat);
      return -1;
    }
  }
  int need_strings = 0;
  for (uint32_t i = cat->base_nchars; i < cat->nchars; i++) {
    if (cat->chars[i].is_mission && cat->chars[i].name_key[0]) {
      need_strings = 1;
      break;
    }
  }
  if (need_strings) {
    uint8_t *mbuf = NULL;
    size_t mlen = 0;
    struct swat3_shell_strings mstr = {0};
    int have_mstr = 0;
    if (slurp_mission_companion(vfs, map_name, "data/strings.dat",
                                "strings.dat", allow_loose, &mbuf, &mlen) == 0) {
      int prc = swat3_fmt_parse_shell_strings((const char *)mbuf, mlen, &mstr, NULL);
      free(mbuf);
      if (prc == 0)
        have_mstr = 1;
    }
    int need_global = 0;
    for (uint32_t i = cat->base_nchars; i < cat->nchars; i++) {
      const struct swat3_char_def *c = &cat->chars[i];
      if (!c->is_mission || !c->name_key[0])
        continue;
      const char *mval = have_mstr ? lookup_last_string(&mstr, c->name_key) : NULL;
      if (!mval || !*mval) {
        need_global = 1;
        break;
      }
    }
    if (need_global) {
      if (swat3_vfs_slurp(vfs, "strings.dat", &buf, &len) == 0) {
        (void)resolve_mission_strings_cb((const char *)buf, len, cat);
        free(buf);
      }
      (void)swat3_vfs_visit_basename(vfs, "modstrings.dat",
                                     resolve_mission_strings_best_effort_cb, cat);
    }
    if (have_mstr) {
      for (uint32_t i = cat->base_nchars; i < cat->nchars; i++) {
        struct swat3_char_def *c = &cat->chars[i];
        if (!c->is_mission || !c->name_key[0])
          continue;
        const char *raw = lookup_last_string(&mstr, c->name_key);
        if (raw) {
          char val[sizeof c->display_name];
          r_trim_copy(val, sizeof val, raw);
          if (val[0])
            r_copy(c->display_name, sizeof c->display_name, val);
        }
      }
      swat3_fmt_free_shell_strings(&mstr);
    }
  }
  merge_chars_into_officers(cat, cat->base_nchars, 0, 0);
  compute_mission_signature(cat);
  return 0;
}

int swat3_roster_load_mission(struct swat3_roster_catalog *cat,
                              struct swat3_vfs *vfs, const char *map_name)
{
  return roster_load_mission_impl(cat, vfs, map_name, 0);
}

int swat3_roster_probe_mission(const struct swat3_roster_catalog *base_cat,
                               struct swat3_vfs *vfs, const char *map_name,
                               uint64_t *out_sig)
{
  if (out_sig)
    *out_sig = 0;
  if (!vfs || !map_name || !*map_name)
    return 0;
  struct swat3_roster_catalog probe;
  memset(&probe, 0, sizeof probe);
  if (roster_load_mission_impl(&probe, vfs, map_name, 0) != 0) {
    swat3_roster_free(&probe);
    return -1;
  }
  uint32_t base_chars = base_cat ? base_cat->base_nchars : 0u;
  uint32_t base_skins = base_cat ? base_cat->base_nskins : 0u;
  if (base_chars > 65535u || probe.nchars > 65535u - base_chars ||
      base_skins > SWAT3_MAX_SKINS || probe.nskins > SWAT3_MAX_SKINS - base_skins) {
    swat3_roster_free(&probe);
    return -1;
  }
  if (out_sig)
    *out_sig = probe.mission_signature;
  swat3_roster_free(&probe);
  return 0;
}

int swat3_roster_stage_mission_ex(struct swat3_roster_catalog *cat,
                                  struct swat3_vfs *vfs, const char *map_name,
                                  int allow_loose,
                                  struct swat3_roster_catalog *out_staged)
{
  if (!cat || !out_staged)
    return -1;
  memset(out_staged, 0, sizeof *out_staged);
  if (!vfs || !map_name || !*map_name)
    return 0;
  if (roster_load_mission_impl(out_staged, vfs, map_name, allow_loose) != 0) {
    swat3_roster_free(out_staged);
    return -1;
  }
  if (cat->base_nchars > 65535u || out_staged->nchars > 65535u - cat->base_nchars ||
      cat->base_nskins > SWAT3_MAX_SKINS || out_staged->nskins > SWAT3_MAX_SKINS - cat->base_nskins ||
      ensure_char_capacity(cat, cat->base_nchars + out_staged->nchars) != 0 ||
      ensure_skin_capacity(cat, cat->base_nskins + out_staged->nskins) != 0) {
    swat3_roster_free(out_staged);
    return -1;
  }
  return 0;
}

int swat3_roster_stage_mission(struct swat3_roster_catalog *cat,
                               struct swat3_vfs *vfs, const char *map_name,
                               struct swat3_roster_catalog *out_staged)
{
  return swat3_roster_stage_mission_ex(cat, vfs, map_name, 0, out_staged);
}

void swat3_roster_commit_staged_mission(struct swat3_roster_catalog *cat,
                                        struct swat3_roster_catalog *staged)
{
  if (!cat) {
    swat3_roster_free(staged);
    return;
  }
  swat3_roster_rewind_mission(cat);
  if (!staged)
    return;
  if (staged->nchars > 0 && staged->chars && cat->chars &&
      staged->nchars <= cat->cap_chars - cat->base_nchars) {
    memcpy(cat->chars + cat->base_nchars, staged->chars,
           (size_t)staged->nchars * sizeof(*cat->chars));
    cat->nchars = cat->base_nchars + staged->nchars;
  }
  if (staged->nskins > 0 && staged->skins && cat->skins &&
      staged->nskins <= cat->cap_skins - cat->base_nskins) {
    memcpy(cat->skins + cat->base_nskins, staged->skins,
           (size_t)staged->nskins * sizeof(*cat->skins));
    cat->nskins = cat->base_nskins + staged->nskins;
  }
  merge_chars_into_officers(cat, cat->base_nchars, 0, 0);
  cat->mission_signature = staged->mission_signature;
  swat3_roster_free(staged);
}

int swat3_roster_find_char(const struct swat3_roster_catalog *cat, const char *id)
{
  if (!cat || !cat->chars || !id || !*id)
    return -1;
  for (uint32_t i = cat->nchars; i > 0; i--) {
    if (r_ieq(cat->chars[i - 1].id, id))
      return (int)(i - 1);
  }
  return -1;
}

int swat3_roster_find_skin(const struct swat3_roster_catalog *cat, const char *id)
{
  if (!cat || !cat->skins || !id || !*id)
    return -1;
  for (uint32_t i = cat->nskins; i > 0; i--) {
    if (r_ieq(cat->skins[i - 1].id, id))
      return (int)(i - 1);
  }
  return -1;
}

int swat3_roster_find_camo(const struct swat3_roster_catalog *cat, const char *id)
{
  if (!cat || !cat->camos || !id || !*id)
    return -1;
  for (uint32_t i = 0; i < cat->ncamos; i++) {
    if (r_ieq(cat->camos[i].id, id))
      return (int)i;
  }
  return -1;
}

int swat3_roster_next_good_camo(const struct swat3_roster_catalog *cat, int cur)
{
  if (!cat || !cat->camos || cat->ncamos == 0)
    return -1;
  uint32_t n = cat->ncamos > (uint32_t)SWAT3_CAMO_NONE
             ? (uint32_t)SWAT3_CAMO_NONE : cat->ncamos;
  uint32_t start = (cur >= 0 && (uint32_t)cur < n) ? (((uint32_t)cur + 1u) % n) : 0u;
  for (uint32_t step = 0; step < n; step++) {
    uint32_t idx = (start + step) % n;
    if (cat->camos[idx].goodguy != 0)
      return (int)idx;
  }
  return -1;
}

static int slot_in_use(const uint8_t slots[5], int count, int id)
{
  for (int i = 0; i < count; i++) {
    if ((int)slots[i] == id)
      return 1;
  }
  return 0;
}

void swat3_roster_select_squad(const struct swat3_roster_catalog *cat,
                               int squad_id, uint8_t out_slots[5])
{
  if (!out_slots)
    return;
  if (squad_id < 1) squad_id = 1;
  if (squad_id > 6) squad_id = 6;
  memset(out_slots, 0, 5);
  if (!cat || !cat->officers) {
    for (int s = 0; s < 5; s++)
      out_slots[s] = (uint8_t)(s + 1);
    return;
  }

  /* Slot 0: Lead ('E'), Fallback 'S'/'A' in squad */
  for (int pass = 0; pass < 4 && out_slots[0] == 0; pass++) {
    for (int id = 1; id < SWAT3_ROSTER_COUNT; id++) {
      const struct swat3_officer_def *o = &cat->officers[id];
      int ok = (pass == 0) ? (o->squad == squad_id && o->rank == 'E')
             : (pass == 1) ? (o->squad == squad_id && o->rank == 'S')
             : (pass == 2) ? (o->squad == squad_id)
                           : (o->rank == 'E' || id > 0);
      if (ok) {
        out_slots[0] = (uint8_t)id;
        break;
      }
    }
  }

  /* Slots 1..4: Assaulters ('A'), Fallback any non-duplicate in squad/roster */
  for (int s = 1; s < 5; s++) {
    for (int pass = 0; pass < 3 && out_slots[s] == 0; pass++) {
      for (int id = 1; id < SWAT3_ROSTER_COUNT; id++) {
        if (slot_in_use(out_slots, s, id))
          continue;
        const struct swat3_officer_def *o = &cat->officers[id];
        int ok = (pass == 0) ? (o->squad == squad_id && o->rank == 'A')
               : (pass == 1) ? (o->squad == squad_id)
                             : 1;
        if (ok) {
          out_slots[s] = (uint8_t)id;
          break;
        }
      }
    }
  }
}

void swat3_roster_cycle_slot(const struct swat3_roster_catalog *cat,
                             int squad_id, uint8_t slots[5],
                             int slot_idx, int dir)
{
  if (!cat || !cat->officers || !slots || slot_idx < 0 || slot_idx >= 5)
    return;
  if (squad_id < 1) squad_id = 1;
  if (squad_id > 6) squad_id = 6;
  int step = (dir < 0) ? -1 : 1;

  int cands[SWAT3_ROSTER_COUNT];
  int nc = 0;
  char want_rank = (slot_idx == 0) ? 'E' : 'A';
  for (int id = 1; id < SWAT3_ROSTER_COUNT; id++) {
    const struct swat3_officer_def *o = &cat->officers[id];
    if (o->squad == squad_id && o->rank == want_rank)
      cands[nc++] = id;
  }
  for (int id = 1; id < SWAT3_ROSTER_COUNT; id++) {
    const struct swat3_officer_def *o = &cat->officers[id];
    if (o->squad == squad_id && o->rank != want_rank)
      cands[nc++] = id;
  }
  if (nc < 6) {
    for (int id = 1; id < SWAT3_ROSTER_COUNT && nc < SWAT3_ROSTER_COUNT; id++) {
      const struct swat3_officer_def *o = &cat->officers[id];
      if (o->squad != squad_id)
        cands[nc++] = id;
    }
  }
  if (nc == 0)
    return;

  int cur = (int)slots[slot_idx];
  int pos = -1;
  for (int i = 0; i < nc; i++) {
    if (cands[i] == cur) {
      pos = i;
      break;
    }
  }
  int start = (pos >= 0) ? pos : ((step > 0) ? 0 : (nc - 1));
  int first_try = (pos >= 0) ? 1 : 0;
  for (int tries = first_try; tries < nc + first_try; tries++) {
    int idx = (start + step * tries) % nc;
    if (idx < 0) idx += nc;
    int cand = cands[idx];
    int used = 0;
    for (int s = 0; s < 5; s++) {
      if (s != slot_idx && (int)slots[s] == cand) {
        used = 1;
        break;
      }
    }
    if (!used) {
      slots[slot_idx] = (uint8_t)cand;
      return;
    }
  }
}

static int clean_profile_field(const char *src, char *dst, size_t cap,
                               int allow_empty)
{
  if (!src)
    return -1;
  for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
    if (*p < 32u && *p != '\t' && *p != '\r' && *p != '\n')
      return -1;
    if (*p == 127u)
      return -1;
  }
  r_trim_copy(dst, cap, src);
  if (!allow_empty && !dst[0])
    return -1;
  return 0;
}

static int officer_max_years(const struct swat3_roster_catalog *cat,
                             int officer_id)
{
  int base_yrs = (cat->base_officers)
               ? (int)cat->base_officers[officer_id].years
               : (int)cat->officers[officer_id].years;
  return base_yrs > 40 ? base_yrs : 40;
}

int swat3_roster_edit_apply(struct swat3_roster_catalog *cat, int officer_id,
                            const char *first, const char *last,
                            const char *nick, int years, const char *race)
{
  if (!cat || !cat->officers || officer_id < 1 || officer_id >= SWAT3_ROSTER_COUNT)
    return -1;
  struct swat3_officer_def *o = &cat->officers[officer_id];
  char tfirst[sizeof o->first], tlast[sizeof o->last];
  char tnick[sizeof o->nick], clean_race[4];
  if (clean_profile_field(first ? first : o->first, tfirst, sizeof tfirst, 0) != 0 ||
      clean_profile_field(last ? last : o->last, tlast, sizeof tlast, 0) != 0 ||
      clean_profile_field(nick ? nick : o->nick, tnick, sizeof tnick, 1) != 0 ||
      !valid_race(race ? race : o->race, clean_race))
    return -1;

  int max_years = officer_max_years(cat, officer_id);
  if (years < 0) years = 0;
  if (years > max_years) years = max_years;

  r_copy(o->first, sizeof o->first, tfirst);
  r_copy(o->last, sizeof o->last, tlast);
  r_copy(o->nick, sizeof o->nick, tnick);
  r_copy(o->race, sizeof o->race, clean_race);
  o->years = (uint8_t)years;
  return 0;
}

int swat3_roster_edit_reset(struct swat3_roster_catalog *cat, int officer_id)
{
  if (!cat || !cat->officers || !cat->base_officers ||
      officer_id < 1 || officer_id >= SWAT3_ROSTER_COUNT)
    return -1;
  cat->officers[officer_id] = cat->base_officers[officer_id];
  merge_chars_into_officers(cat, cat->base_nchars, 0, officer_id);
  return 0;
}

int swat3_roster_restore_slot_profile(struct swat3_roster_catalog *cat,
                                      int officer_id,
                                      const struct swat3_slot_profile *prof)
{
  if (!cat || !cat->officers || !cat->base_officers || !prof ||
      officer_id < 1 || officer_id >= SWAT3_ROSTER_COUNT)
    return -1;
  if (!memchr(prof->first, 0, sizeof prof->first) ||
      !memchr(prof->last, 0, sizeof prof->last) ||
      !memchr(prof->nick, 0, sizeof prof->nick) ||
      !memchr(prof->race, 0, sizeof prof->race))
    return -1;
  const struct swat3_officer_def *b = &cat->base_officers[officer_id];
  struct swat3_officer_def *o = &cat->officers[officer_id];
  if (!prof->first[0] && !prof->last[0] && !prof->nick[0] &&
      !prof->race[0] && prof->years == 0) {
    r_copy(o->first, sizeof o->first, b->first);
    r_copy(o->last, sizeof o->last, b->last);
    r_copy(o->nick, sizeof o->nick, b->nick);
    r_copy(o->race, sizeof o->race, b->race);
    o->years = b->years;
    return 0;
  }
  return swat3_roster_edit_apply(cat, officer_id, prof->first, prof->last,
                                 prof->nick, (int)prof->years, prof->race);
}

static int vfs_tex_exists(struct swat3_vfs *vfs, const char *stem, const char *ext)
{
  if (!stem || !*stem)
    return 0;
  if (!vfs)
    return 1;
  char cand[128];
  size_t slen = strlen(stem);
  if (ext && *ext) {
    size_t elen = strlen(ext);
    if (slen + elen >= sizeof cand)
      return 0;
    memcpy(cand, stem, slen);
    memcpy(cand + slen, ext, elen + 1);
    return swat3_vfs_has_basename(vfs, cand);
  }
  if (slen + 5 >= sizeof cand)
    return 0;
  memcpy(cand, stem, slen);
  memcpy(cand + slen, ".bmp", 5);
  if (swat3_vfs_has_basename(vfs, cand))
    return 1;
  memcpy(cand + slen, ".tga", 5);
  return swat3_vfs_has_basename(vfs, cand);
}

static int format_with_ext(char *out, size_t cap, const char *stem, const char *ext)
{
  if (!out || cap == 0 || !stem)
    return -1;
  size_t slen = strlen(stem);
  size_t elen = ext ? strlen(ext) : 0;
  if (slen + elen >= cap)
    return -1;
  memcpy(out, stem, slen);
  if (elen)
    memcpy(out + slen, ext, elen);
  out[slen + elen] = '\0';
  return 0;
}

static const char *find_override_rule(const struct swat3_roster_catalog *cat,
                                      const char *camo_id, const char *skin_id,
                                      const char *stem)
{
  if (!cat || !cat->overrides || !camo_id || !skin_id || !stem)
    return NULL;
  for (uint32_t i = cat->noverrides; i > 0; i--) {
    const struct swat3_camo_override *ov = &cat->overrides[i - 1];
    if (r_ieq(ov->camo, camo_id) && r_ieq(ov->skin, skin_id) &&
        r_ieq(ov->src_tex, stem))
      return ov->dst_tex;
  }
  return NULL;
}

static int is_ethnic_face_stem(const char *stem, int *out_exp)
{
  static const char *const base[] = {
    "SWT_WHT_FACE", "SWT_WHTBLU_FACE", "SWT_WHTBRN_FACE",
    "SWT_WHTGRN_FACE", "SWT_BLK_FACE", "SWT_HISP_FACE",
    "SWT_ASIAN_FACE"
  };
  static const char *const exp_names[] = {
    "SWT_WHT_FACE_EXP", "SWT_WHTBLU_FACE_EXP", "SWT_WHTBRN_FACE_EXP",
    "SWT_WHTGRN_FACE_EXP", "SWT_BLK_FACE_EXP", "SWT_HISP_FACE_EXP",
    "SWT_ASIAN_FACE_EXP"
  };
  for (size_t i = 0; i < sizeof base / sizeof base[0]; i++) {
    if (r_ieq(stem, base[i])) {
      *out_exp = 0;
      return 1;
    }
    if (r_ieq(stem, exp_names[i])) {
      *out_exp = 1;
      return 1;
    }
  }
  return 0;
}

static int is_ethnic_arms_stem(const char *stem)
{
  static const char *const arms[] = {
    "SWT_ARMS_WHT", "SWT_ARMS_BLK", "SWT_ARMS_HISP", "SWT_ARMS_ASIAN"
  };
  for (size_t i = 0; i < sizeof arms / sizeof arms[0]; i++) {
    if (r_ieq(stem, arms[i]))
      return 1;
  }
  return 0;
}

const char *swat3_roster_resolve_tex(const struct swat3_roster_catalog *cat,
                                     struct swat3_vfs *vfs,
                                     int skin_idx, int camo_idx,
                                     const char *race, int elem_slot,
                                     const char *base_tex,
                                     char *out_buf, size_t out_sz)
{
  if (!out_buf || out_sz == 0)
    return base_tex ? base_tex : "";
  out_buf[0] = '\0';
  if (!base_tex || !*base_tex)
    return out_buf;

  /* Extract basename stem + optional extension (.bmp / .tga). */
  const char *bname = base_tex;
  for (const char *p = base_tex; *p; p++) {
    if (*p == '/' || *p == '\\')
      bname = p + 1;
  }
  char stem[64];
  char ext[8];
  ext[0] = '\0';
  const char *dot = strrchr(bname, '.');
  if (dot && (r_ieq(dot, ".bmp") || r_ieq(dot, ".tga"))) {
    size_t slen = (size_t)(dot - bname);
    if (slen >= sizeof stem) slen = sizeof stem - 1;
    memcpy(stem, bname, slen);
    stem[slen] = '\0';
    r_copy(ext, sizeof ext, dot);
  } else {
    r_copy(stem, sizeof stem, bname);
  }

  /* 1. Element visor remapping (SP Lead=ELEM, Red=RED, Blue=BLUE). */
  if (elem_slot >= 0 && elem_slot <= 4 &&
      r_istarts(stem, "SWT_") && r_iends(stem, "_VISOR")) {
    const char *vstem = (elem_slot == 0) ? "SWT_ELEM_VISOR"
                      : (elem_slot <= 2) ? "SWT_RED_VISOR" : "SWT_BLUE_VISOR";
    if (vfs_tex_exists(vfs, vstem, ext) &&
        format_with_ext(out_buf, out_sz, vstem, ext) == 0)
      return out_buf;
  }

  /* 2. Race-specific face / forearm skins. */
  if (race && *race && r_istarts(stem, "SWT_")) {
    const char *face_tag = NULL;
    const char *arms_tag = NULL;
    if (r_ieq(race, "W"))       { face_tag = "WHTBLU"; arms_tag = "WHT"; }
    else if (r_ieq(race, "WB")) { face_tag = "WHTBRN"; arms_tag = "WHT"; }
    else if (r_ieq(race, "WG")) { face_tag = "WHTGRN"; arms_tag = "WHT"; }
    else if (r_ieq(race, "B"))  { face_tag = "BLK";    arms_tag = "BLK"; }
    else if (r_ieq(race, "H"))  { face_tag = "HISP";   arms_tag = "HISP"; }
    else if (r_ieq(race, "A"))  { face_tag = "ASIAN";  arms_tag = "ASIAN"; }

    int is_face_exp = 0;
    if (face_tag && is_ethnic_face_stem(stem, &is_face_exp)) {
      char rstem[64];
      snprintf(rstem, sizeof rstem, "SWT_%s_FACE%s", face_tag,
               is_face_exp ? "_EXP" : "");
      if (vfs_tex_exists(vfs, rstem, ext) &&
          format_with_ext(out_buf, out_sz, rstem, ext) == 0)
        return out_buf;
    }
    if (arms_tag && is_ethnic_arms_stem(stem)) {
      char rstem[64];
      snprintf(rstem, sizeof rstem, "SWT_ARMS_%s", arms_tag);
      if (vfs_tex_exists(vfs, rstem, ext) &&
          format_with_ext(out_buf, out_sz, rstem, ext) == 0)
        return out_buf;
    }
  }

  /* 3. Two-stage Camo resolution: CamoTexOverrides direct hit, then _CAMO_
   *    expansion + CamoTexOverrides lookup, else expanded camo texture. */
  if (cat && camo_idx >= 0 && (uint32_t)camo_idx < cat->ncamos) {
    const char *camo_id = cat->camos[camo_idx].id;
    const char *skin_id = (skin_idx >= 0 && (uint32_t)skin_idx < cat->nskins)
                        ? cat->skins[skin_idx].id : NULL;

    const char *ov = find_override_rule(cat, camo_id, skin_id, stem);
    if (ov && vfs_tex_exists(vfs, ov, ext) &&
        format_with_ext(out_buf, out_sz, ov, ext) == 0)
      return out_buf;

    char c_up[24];
    size_t cl = 0;
    while (cl + 1 < sizeof c_up && camo_id[cl]) {
      c_up[cl] = r_hi(camo_id[cl]);
      cl++;
    }
    c_up[cl] = '\0';

    const char *marker = r_istrstr(stem, "_CAMO_");
    if (marker) {
      char expanded[64];
      size_t pre = (size_t)(marker - stem);
      const char *suf = marker + 6;
      size_t suf_len = strlen(suf);
      if (pre + 1 + cl + 1 + suf_len < sizeof expanded) {
        memcpy(expanded, stem, pre);
        expanded[pre] = '_';
        memcpy(expanded + pre + 1, c_up, cl);
        expanded[pre + 1 + cl] = '_';
        memcpy(expanded + pre + 2 + cl, suf, suf_len + 1);

        const char *ov2 = find_override_rule(cat, camo_id, skin_id, expanded);
        if (ov2 && vfs_tex_exists(vfs, ov2, ext) &&
            format_with_ext(out_buf, out_sz, ov2, ext) == 0)
          return out_buf;
        if (vfs_tex_exists(vfs, expanded, ext) &&
            format_with_ext(out_buf, out_sz, expanded, ext) == 0)
          return out_buf;
      }
    } else if (r_ieq(stem, "SWT_LEGS1") || r_ieq(stem, "SWT_LEGS2") ||
               r_ieq(stem, "SWT_PARTS")) {
      const char *sfx = stem + 4;
      size_t sfx_len = strlen(sfx);
      char expanded[64];
      if (4u + cl + 1u + sfx_len < sizeof expanded) {
        memcpy(expanded, "SWT_", 4);
        memcpy(expanded + 4, c_up, cl);
        expanded[4 + cl] = '_';
        memcpy(expanded + 5 + cl, sfx, sfx_len + 1);
        const char *ov2 = find_override_rule(cat, camo_id, skin_id, expanded);
        if (ov2 && vfs_tex_exists(vfs, ov2, ext) &&
            format_with_ext(out_buf, out_sz, ov2, ext) == 0)
          return out_buf;
        if (vfs_tex_exists(vfs, expanded, ext) &&
            format_with_ext(out_buf, out_sz, expanded, ext) == 0)
          return out_buf;
      }
    }
  }

  r_copy(out_buf, out_sz, base_tex);
  return out_buf;
}
