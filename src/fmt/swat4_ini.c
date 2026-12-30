/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat4_ini: clean-room SWAT 4: Gold Edition INI/INT catalog & case-insensitive path resolver. */
#define _POSIX_C_SOURCE 200809L
#include "fmt/swat4_ini.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char ch_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int ascii_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (ch_lo(*a) != ch_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static char *dup_slice(const char *s, size_t n)
{
  char *p = malloc(n + 1u);
  if (!p)
    return NULL;
  if (n > 0)
    memcpy(p, s, n);
  p[n] = '\0';
  return p;
}

static void copy_cstr(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0)
    return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t n = strlen(src);
  if (n >= cap)
    n = cap - 1u;
  if (n > 0)
    memcpy(dst, src, n);
  dst[n] = '\0';
}

static void copy_unquoted(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0)
    return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t n = strlen(src);
  while (n >= 2u && src[0] == '"' && src[n - 1u] == '"') {
    src++;
    n -= 2u;
  }
  if (n >= cap)
    n = cap - 1u;
  if (n > 0)
    memcpy(dst, src, n);
  dst[n] = '\0';
}

static int append_seg(char *buf, size_t cap, const char *seg, size_t seg_len)
{
  size_t bl = strlen(buf);
  int need_sep = bl > 0 && buf[bl - 1u] != '/';
  size_t extra = (size_t)need_sep + seg_len;
  if (bl + extra >= cap)
    return -1;
  if (need_sep)
    buf[bl++] = '/';
  memcpy(buf + bl, seg, seg_len);
  buf[bl + seg_len] = '\0';
  return 0;
}

int swat4_resolve_path(const char *root, const char *rel, char *out, size_t cap)
{
  if (!root || !*root || !rel || !*rel || !out || cap == 0)
    return -1;

  char cur[1024];
  size_t rl = strlen(root);
  if (rl >= sizeof cur)
    return -1;
  memcpy(cur, root, rl + 1u);
  while (rl > 1u && cur[rl - 1u] == '/')
    cur[--rl] = '\0';

  const char *p = rel;
  while (*p) {
    while (*p == '/' || *p == '\\')
      p++;
    if (!*p)
      break;
    const char *s = p;
    while (*p && *p != '/' && *p != '\\')
      p++;
    size_t sl = (size_t)(p - s);
    if (sl == 0)
      continue;
    if ((sl == 1u && s[0] == '.') || (sl == 2u && s[0] == '.' && s[1] == '.'))
      return -1;
    if (sl > 255u)
      return -1;

    char seg[256];
    memcpy(seg, s, sl);
    seg[sl] = '\0';

    char cand[1024];
    copy_cstr(cand, sizeof cand, cur);
    if (append_seg(cand, sizeof cand, seg, sl) != 0)
      return -1;

    struct stat st;
    if (stat(cand, &st) == 0) {
      copy_cstr(cur, sizeof cur, cand);
      continue;
    }

    DIR *d = opendir(cur);
    if (!d)
      return -1;
    int found = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
      if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
        continue;
      if (ascii_ieq(de->d_name, seg)) {
        size_t dl = strlen(de->d_name);
        if (append_seg(cur, sizeof cur, de->d_name, dl) == 0)
          found = 1;
        break;
      }
    }
    closedir(d);
    if (!found)
      return -1;
  }

  size_t cl = strlen(cur);
  if (cl >= cap)
    return -1;
  memcpy(out, cur, cl + 1u);
  return 0;
}

static struct swat4_ini_section *find_or_add_section(struct swat4_ini *ini,
                                                     const char *name, size_t nlen)
{
  char *tmp = dup_slice(name, nlen);
  if (!tmp)
    return NULL;
  for (size_t i = 0; i < ini->nsections; i++) {
    if (ascii_ieq(ini->sections[i].name, tmp)) {
      free(tmp);
      return &ini->sections[i];
    }
  }
  if (ini->nsections == ini->cap) {
    size_t ncap = ini->cap ? ini->cap * 2u : 16u;
    struct swat4_ini_section *ns = realloc(ini->sections, ncap * sizeof *ns);
    if (!ns) {
      free(tmp);
      return NULL;
    }
    ini->sections = ns;
    ini->cap = ncap;
  }
  struct swat4_ini_section *sec = &ini->sections[ini->nsections++];
  memset(sec, 0, sizeof *sec);
  sec->name = tmp;
  return sec;
}

static int add_kv(struct swat4_ini_section *sec, const char *k, size_t kl,
                  const char *v, size_t vl)
{
  if (sec->nkvs == sec->cap) {
    size_t ncap = sec->cap ? sec->cap * 2u : 16u;
    struct swat4_ini_kv *nk = realloc(sec->kvs, ncap * sizeof *nk);
    if (!nk)
      return -1;
    sec->kvs = nk;
    sec->cap = ncap;
  }
  char *kd = dup_slice(k, kl);
  char *vd = dup_slice(v, vl);
  if (!kd || !vd) {
    free(kd);
    free(vd);
    return -1;
  }
  sec->kvs[sec->nkvs].key = kd;
  sec->kvs[sec->nkvs].val = vd;
  sec->nkvs++;
  return 0;
}

int swat4_ini_parse(const char *text, size_t len, struct swat4_ini *out)
{
  if (!text || !out)
    return -1;
  memset(out, 0, sizeof *out);

  size_t pos = 0;
  if (len >= 3u && (uint8_t)text[0] == 0xefu && (uint8_t)text[1] == 0xbbu &&
      (uint8_t)text[2] == 0xbfu)
    pos = 3u;

  struct swat4_ini_section *cur = NULL;
  while (pos < len) {
    size_t eol = pos;
    while (eol < len && text[eol] != '\n')
      eol++;
    size_t s = pos, e = eol;
    if (e > s && text[e - 1u] == '\r')
      e--;
    while (s < e && (text[s] == ' ' || text[s] == '\t'))
      s++;
    while (e > s && (text[e - 1u] == ' ' || text[e - 1u] == '\t'))
      e--;

    if (s < e && text[s] != ';') {
      if (text[s] == '[' && text[e - 1u] == ']') {
        size_t ns = s + 1u, ne = e - 1u;
        while (ns < ne && (text[ns] == ' ' || text[ns] == '\t'))
          ns++;
        while (ne > ns && (text[ne - 1u] == ' ' || text[ne - 1u] == '\t'))
          ne--;
        if (ns < ne) {
          cur = find_or_add_section(out, text + ns, ne - ns);
          if (!cur) {
            swat4_ini_free(out);
            return -1;
          }
        }
      } else if (cur) {
        const char *eq = memchr(text + s, '=', e - s);
        if (eq) {
          size_t kl = (size_t)(eq - (text + s));
          while (kl > 0 && (text[s + kl - 1u] == ' ' || text[s + kl - 1u] == '\t'))
            kl--;
          size_t vs = (size_t)((eq + 1) - text);
          while (vs < e && (text[vs] == ' ' || text[vs] == '\t'))
            vs++;
          if (kl > 0 && add_kv(cur, text + s, kl, text + vs, e - vs) != 0) {
            swat4_ini_free(out);
            return -1;
          }
        }
      }
    }
    pos = (eol < len) ? eol + 1u : len;
  }
  return 0;
}

static int slurp_text_file(const char *path, char **out_buf, size_t *out_len)
{
  FILE *f = fopen(path, "rb");
  if (!f)
    return -1;
  if (fseek(f, 0, SEEK_END) != 0) {
    fclose(f);
    return -1;
  }
  long sz = ftell(f);
  if (sz < 0 || sz > 32L * 1024L * 1024L || fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    return -1;
  }
  size_t len = (size_t)sz;
  char *buf = malloc(len + 1u);
  if (!buf) {
    fclose(f);
    return -1;
  }
  size_t nr = len ? fread(buf, 1, len, f) : 0;
  fclose(f);
  if (nr != len) {
    free(buf);
    return -1;
  }
  buf[len] = '\0';
  *out_buf = buf;
  *out_len = len;
  return 0;
}

int swat4_ini_load_file(const char *path, struct swat4_ini *out)
{
  if (!path || !out)
    return -1;
  char *buf = NULL;
  size_t len = 0;
  if (slurp_text_file(path, &buf, &len) != 0)
    return -1;
  int rc = swat4_ini_parse(buf, len, out);
  free(buf);
  return rc;
}

void swat4_ini_free(struct swat4_ini *ini)
{
  if (!ini)
    return;
  for (size_t i = 0; i < ini->nsections; i++) {
    free(ini->sections[i].name);
    for (size_t k = 0; k < ini->sections[i].nkvs; k++) {
      free(ini->sections[i].kvs[k].key);
      free(ini->sections[i].kvs[k].val);
    }
    free(ini->sections[i].kvs);
  }
  free(ini->sections);
  memset(ini, 0, sizeof *ini);
}

const struct swat4_ini_section *swat4_ini_find_section(const struct swat4_ini *ini,
                                                       const char *name)
{
  if (!ini || !name)
    return NULL;
  for (size_t i = 0; i < ini->nsections; i++) {
    if (ascii_ieq(ini->sections[i].name, name))
      return &ini->sections[i];
  }
  return NULL;
}

const char *swat4_ini_get(const struct swat4_ini_section *sec, const char *key)
{
  if (!sec || !key)
    return NULL;
  for (size_t i = 0; i < sec->nkvs; i++) {
    if (ascii_ieq(sec->kvs[i].key, key))
      return sec->kvs[i].val;
  }
  return NULL;
}

size_t swat4_ini_get_all(const struct swat4_ini_section *sec, const char *key,
                         const char **out_vals, size_t max_vals)
{
  if (!sec || !key)
    return 0;
  size_t count = 0;
  for (size_t i = 0; i < sec->nkvs; i++) {
    if (ascii_ieq(sec->kvs[i].key, key)) {
      if (out_vals && count < max_vals)
        out_vals[count] = sec->kvs[i].val;
      count++;
    }
  }
  return count;
}

int swat4_parse_objref(const char *raw, char *cls, size_t cls_cap,
                       char *pkg, size_t pkg_cap, char *obj, size_t obj_cap)
{
  if (cls && cls_cap) cls[0] = '\0';
  if (pkg && pkg_cap) pkg[0] = '\0';
  if (obj && obj_cap) obj[0] = '\0';
  if (!raw || !*raw)
    return -1;

  char clean[256];
  copy_unquoted(clean, sizeof clean, raw);
  if (!clean[0])
    return -1;

  const char *body = clean;
  const char *q1 = strchr(clean, '\'');
  if (q1) {
    const char *q2 = strchr(q1 + 1, '\'');
    size_t cl = (size_t)(q1 - clean);
    if (cls && cls_cap) {
      size_t n = cl < cls_cap - 1u ? cl : cls_cap - 1u;
      memcpy(cls, clean, n);
      cls[n] = '\0';
    }
    if (q2 && q2 > q1 + 1) {
      size_t bl = (size_t)(q2 - (q1 + 1));
      if (bl >= sizeof clean)
        bl = sizeof clean - 1u;
      memmove(clean, q1 + 1, bl);
      clean[bl] = '\0';
      body = clean;
    } else {
      body = q1 + 1;
    }
  }

  const char *dot = strchr(body, '.');
  if (dot) {
    size_t pl = (size_t)(dot - body);
    if (pkg && pkg_cap) {
      size_t n = pl < pkg_cap - 1u ? pl : pkg_cap - 1u;
      memcpy(pkg, body, n);
      pkg[n] = '\0';
    }
    const char *last_dot = strrchr(body, '.');
    copy_cstr(obj, obj_cap, last_dot + 1);
  } else {
    copy_cstr(obj, obj_cap, body);
  }
  return (obj && !obj[0]) ? -1 : 0;
}

static int load_rel_ini(const char *root, const char *rel, struct swat4_ini *out, int *loaded)
{
  *loaded = 0;
  memset(out, 0, sizeof *out);
  char p[1024];
  if (swat4_resolve_path(root, rel, p, sizeof p) != 0)
    return 0;
  if (swat4_ini_load_file(p, out) != 0)
    return -1;
  *loaded = 1;
  return 0;
}

static void resolve_map_file(const char *root, const char *map_name,
                             int prefer_exp, char *out, size_t cap)
{
  out[0] = '\0';
  char rel[160];
  const char *prefixes[2] = {
    prefer_exp ? "ContentExpansion/Maps" : "Content/Maps",
    prefer_exp ? "Content/Maps" : "ContentExpansion/Maps"
  };
  for (int i = 0; i < 2; i++) {
    copy_cstr(rel, sizeof rel, prefixes[i]);
    if (append_seg(rel, sizeof rel, map_name, strlen(map_name)) == 0 &&
        strlen(rel) + 4u < sizeof rel) {
      strcat(rel, ".s4m");
      if (swat4_resolve_path(root, rel, out, cap) == 0)
        return;
    }
  }
}

static void apply_missions_ini(struct swat4_mission_info *m, const struct swat4_ini *ini)
{
  const struct swat4_ini_section *sec = swat4_ini_find_section(ini, m->map_name);
  if (!sec)
    return;
  const char *v = swat4_ini_get(sec, "MapName");
  if (v && *v)
    copy_unquoted(m->map_name, sizeof m->map_name, v);
  v = swat4_ini_get(sec, "Thumbnail");
  if (v && *v)
    swat4_parse_objref(v, NULL, 0, m->thumbnail_pkg, sizeof m->thumbnail_pkg,
                       m->thumbnail_obj, sizeof m->thumbnail_obj);
  v = swat4_ini_get(sec, "LoadingImage");
  if (v && *v)
    swat4_parse_objref(v, NULL, 0, m->loading_pkg, sizeof m->loading_pkg,
                       m->loading_obj, sizeof m->loading_obj);
  if (!m->friendly_name[0]) {
    v = swat4_ini_get(sec, "LoadingText");
    if (v && *v)
      copy_unquoted(m->friendly_name, sizeof m->friendly_name, v);
  }

  const char *entries[2];
  size_t ne = swat4_ini_get_all(sec, "EntryOptionTitle", entries, 2);
  if (ne > 0) {
    m->nentries = (uint8_t)ne;
    for (size_t i = 0; i < ne; i++)
      copy_unquoted(m->entry_titles[i], sizeof m->entry_titles[i], entries[i]);
  }

  size_t nb = swat4_ini_get_all(sec, "BriefingText", NULL, 0);
  if (nb > 0) {
    for (size_t i = 0; i < m->nbriefing_lines; i++)
      free(m->briefing_lines[i]);
    free(m->briefing_lines);
    m->briefing_lines = calloc(nb, sizeof(char *));
    m->nbriefing_lines = 0;
    if (m->briefing_lines) {
      size_t k = 0;
      for (size_t i = 0; i < sec->nkvs && k < nb; i++) {
        if (ascii_ieq(sec->kvs[i].key, "BriefingText")) {
          const char *raw = sec->kvs[i].val;
          if (raw[0] == '|')
            raw++;
          m->briefing_lines[k++] = dup_slice(raw, strlen(raw));
        }
      }
      m->nbriefing_lines = k;
    }
  }
}

static void populate_map_int_title(const char *root, struct swat4_mission_info *m)
{
  const char *dirs[2] = { "ContentExpansion/System", "Content/System" };
  for (int i = 0; i < 2; i++) {
    char rel[160], path[1024];
    copy_cstr(rel, sizeof rel, dirs[i]);
    if (append_seg(rel, sizeof rel, m->map_name, strlen(m->map_name)) != 0 ||
        strlen(rel) + 4u >= sizeof rel)
      continue;
    strcat(rel, ".int");
    if (swat4_resolve_path(root, rel, path, sizeof path) != 0)
      continue;
    struct swat4_ini loc;
    if (swat4_ini_load_file(path, &loc) == 0) {
      const struct swat4_ini_section *ls = swat4_ini_find_section(&loc, "LevelSummary");
      const char *t = swat4_ini_get(ls, "Title");
      if (t && *t) {
        copy_unquoted(m->friendly_name, sizeof m->friendly_name, t);
        swat4_ini_free(&loc);
        return;
      }
      swat4_ini_free(&loc);
    }
  }
}

static const struct swat4_ini_section *pick_sec(const struct swat4_ini *pref,
                                                const struct swat4_ini *base,
                                                const char *name)
{
  const struct swat4_ini_section *s = pref ? swat4_ini_find_section(pref, name) : NULL;
  return s ? s : (base ? swat4_ini_find_section(base, name) : NULL);
}

static int is_ini_true(const char *v)
{
  return v && (ascii_ieq(v, "true") || strcmp(v, "1") == 0);
}

static void populate_objectives(struct swat4_mission_info *m,
                                const struct swat4_ini *mo_base,
                                const struct swat4_ini *mo_exp,
                                const struct swat4_ini *os_base,
                                const struct swat4_ini *os_exp,
                                const struct swat4_ini *oi_base,
                                const struct swat4_ini *oi_exp)
{
  const struct swat4_ini_section *msec = pick_sec(mo_exp, mo_base, m->map_name);
  if (!msec)
    return;
  m->nobjectives = 0;
  for (size_t i = 0; i < msec->nkvs; i++) {
    const char *k = msec->kvs[i].key;
    const char *v = msec->kvs[i].val;
    if (ascii_ieq(k, "ObjectiveName")) {
      if (m->nobjectives >= 16u)
        break;
      struct swat4_objective_spec *o = &m->objectives[m->nobjectives++];
      memset(o, 0, sizeof *o);
      copy_unquoted(o->name, sizeof o->name, v);
      o->is_primary = 1;
      const struct swat4_ini_section *ss = pick_sec(os_exp, os_base, o->name);
      const struct swat4_ini_section *si = pick_sec(oi_exp, oi_base, o->name);
      if (ss) {
        const char *ip = swat4_ini_get(ss, "IsPrimaryObjective");
        if (ip) o->is_primary = (uint8_t)is_ini_true(ip);
        const char *ih = swat4_ini_get(ss, "IsHidden");
        if (ih) o->is_hidden = (uint8_t)is_ini_true(ih);
        const char *tm = swat4_ini_get(ss, "Time");
        if (tm) o->time_limit = atoi(tm);
        const char *dsc = swat4_ini_get(ss, "Description");
        if (dsc) copy_unquoted(o->description, sizeof o->description, dsc);
      }
      if (si) {
        const char *dsc = swat4_ini_get(si, "Description");
        if (dsc && *dsc)
          copy_unquoted(o->description, sizeof o->description, dsc);
      }
    } else if (ascii_ieq(k, "ObjectiveClass") && m->nobjectives > 0) {
      copy_unquoted(m->objectives[m->nobjectives - 1u].obj_class,
                    sizeof m->objectives[0].obj_class, v);
    }
  }
}

static int starts_with_ci(const char *s, const char *prefix)
{
  if (!s || !prefix)
    return 0;
  while (*prefix) {
    if (ch_lo(*s) != ch_lo(*prefix))
      return 0;
    s++;
    prefix++;
  }
  return 1;
}

static void populate_procedures(struct swat4_catalog *cat,
                                const struct swat4_ini *lead)
{
  const struct swat4_ini_section *plist = swat4_ini_find_section(lead, "SwatGame.Procedures");
  if (!plist)
    return;
  for (size_t i = 0; i < plist->nkvs && cat->nprocedures < 32u; i++) {
    if (!ascii_ieq(plist->kvs[i].key, "ProcedureClass"))
      continue;
    char cls_pkg[64], cls_obj[64], sec_name[128];
    if (swat4_parse_objref(plist->kvs[i].val, NULL, 0, cls_pkg, sizeof cls_pkg,
                           cls_obj, sizeof cls_obj) != 0)
      continue;
    if (cls_pkg[0]) {
      copy_cstr(sec_name, sizeof sec_name, cls_pkg);
      if (strlen(sec_name) + 1u + strlen(cls_obj) < sizeof sec_name) {
        strcat(sec_name, ".");
        strcat(sec_name, cls_obj);
      }
    } else {
      copy_cstr(sec_name, sizeof sec_name, cls_obj);
    }

    int dup = 0;
    for (size_t j = 0; j < cat->nprocedures; j++) {
      if (ascii_ieq(cat->procedures[j].class_name, cls_obj)) {
        dup = 1;
        break;
      }
    }
    if (dup)
      continue;

    struct swat4_procedure_spec *p = &cat->procedures[cat->nprocedures++];
    memset(p, 0, sizeof *p);
    copy_cstr(p->class_name, sizeof p->class_name, cls_obj);
    const struct swat4_ini_section *psec = swat4_ini_find_section(lead, sec_name);
    if (!psec)
      continue;
    const char *v = swat4_ini_get(psec, "IsABonus");
    if (v)
      p->is_bonus = (uint8_t)is_ini_true(v);
    v = swat4_ini_get(psec, "Bonus");
    if (v)
      p->value = atoi(v);
    v = swat4_ini_get(psec, "TotalBonus");
    if (v)
      p->total_bonus = atoi(v);
    v = swat4_ini_get(psec, "PerEnemyBonusFraction");
    if (v)
      p->per_enemy_fraction = atof(v);
    v = swat4_ini_get(psec, "Description");
    if (v)
      copy_unquoted(p->description, sizeof p->description, v);
    if (!p->is_bonus) {
      for (size_t k = 0; k < psec->nkvs; k++) {
        if (starts_with_ci(psec->kvs[k].key, "PenaltyPer")) {
          p->value = atoi(psec->kvs[k].val);
          break;
        }
      }
    }
  }
}

static int add_mission(struct swat4_catalog *cat, size_t *cap,
                       const char *map_name, const char *friendly_name,
                       const char *unlock_cls, enum swat4_campaign_id camp,
                       uint8_t idx)
{
  if (cat->nmissions == *cap) {
    size_t ncap = *cap ? (*cap * 2u) : 24u;
    struct swat4_mission_info *nm = realloc(cat->missions, ncap * sizeof *nm);
    if (!nm)
      return -1;
    cat->missions = nm;
    *cap = ncap;
  }
  struct swat4_mission_info *m = &cat->missions[cat->nmissions++];
  memset(m, 0, sizeof *m);
  copy_unquoted(m->map_name, sizeof m->map_name, map_name);
  if (friendly_name && *friendly_name)
    copy_unquoted(m->friendly_name, sizeof m->friendly_name, friendly_name);
  if (unlock_cls && *unlock_cls)
    copy_cstr(m->unlock_equipment_class, sizeof m->unlock_equipment_class, unlock_cls);
  m->campaign = camp;
  m->campaign_index = idx;
  return 0;
}

const struct swat4_mission_info *swat4_catalog_find_mp_mission(const struct swat4_catalog *cat,
                                                               const char *map_name)
{
  if (!cat || !map_name)
    return NULL;
  for (size_t i = 0; i < cat->nmp_missions; i++) {
    if (ascii_ieq(cat->mp_missions[i].map_name, map_name))
      return &cat->mp_missions[i];
  }
  return NULL;
}

static int mp_map_file(const struct dirent *entry)
{
  const char *name = entry->d_name;
  size_t len = strlen(name);
  return len > 7u && len - 4u < sizeof(((struct swat4_mission_info *)0)->map_name) &&
         ch_lo(name[0]) == 'm' && ch_lo(name[1]) == 'p' && name[2] == '-' &&
         ascii_ieq(name + len - 4u, ".s4m");
}

static int mp_map_order(const struct dirent **a, const struct dirent **b)
{
  return strcmp((*a)->d_name, (*b)->d_name);
}

#ifdef _WIN32
static int mp_map_qsort_order(const void *a, const void *b)
{
  const struct dirent *left = *(struct dirent *const *)a;
  const struct dirent *right = *(struct dirent *const *)b;
  return mp_map_order(&left, &right);
}

static int scan_mp_entries(const char *dir, struct dirent ***entries)
{
  DIR *d = opendir(dir);
  if (!d)
    return -1;
  int count = 0;
  struct dirent *entry;
  for (;;) {
    errno = 0;
    entry = readdir(d);
    if (!entry)
      break;
    if (!mp_map_file(entry))
      continue;
    struct dirent *copy = malloc(sizeof *copy);
    if (!copy) {
      errno = ENOMEM;
      break;
    }
    struct dirent **next = realloc(*entries, ((size_t)count + 1u) * sizeof **entries);
    if (!next) {
      free(copy);
      errno = ENOMEM;
      break;
    }
    *entries = next;
    *copy = *entry;
    (*entries)[count++] = copy;
  }
  int error = errno;
  closedir(d);
  if (error && error != ENOENT) {
    for (int i = 0; i < count; i++)
      free((*entries)[i]);
    free(*entries);
    *entries = NULL;
    errno = error;
    return -1;
  }
  if (count > 1)
    qsort(*entries, (size_t)count, sizeof **entries, mp_map_qsort_order);
  return count;
}
#endif

static int scan_mp_maps(struct swat4_catalog *cat, const char *rel, enum swat4_campaign_id camp)
{
  char dir[512];
  if (swat4_resolve_path(cat->root, rel, dir, sizeof dir) != 0)
    return 0;
  struct dirent **entries = NULL;
#ifdef _WIN32
  int count = scan_mp_entries(dir, &entries);
#else
  int count = scandir(dir, &entries, mp_map_file, mp_map_order);
#endif
  if (count < 0) {
    if (errno == ENOMEM)
      return -1;
    fprintf(stderr, "Skipping optional multiplayer map directory %s: %s\n", dir, strerror(errno));
    return 0;
  }
  int result = 0;
  for (int i = 0; i < count; i++) {
    const char *file = entries[i]->d_name;
    struct swat4_mission_info m = { .campaign = camp, .nentries = 1u };
    memcpy(m.map_name, file, strlen(file) - 4u);
    if (swat4_catalog_find_mp_mission(cat, m.map_name))
      continue;
    copy_cstr(m.map_path, sizeof m.map_path, dir);
    struct stat st;
    if (append_seg(m.map_path, sizeof m.map_path, file, strlen(file)) != 0 ||
        stat(m.map_path, &st) != 0 || !S_ISREG(st.st_mode))
      continue;
    copy_cstr(m.friendly_name, sizeof m.friendly_name, m.map_name);
    populate_map_int_title(cat->root, &m);
    struct swat4_mission_info *maps = realloc(cat->mp_missions, (cat->nmp_missions + 1u) * sizeof m);
    if (!maps) {
      result = -1;
      break;
    }
    cat->mp_missions = maps;
    maps[cat->nmp_missions++] = m;
  }
  for (int i = 0; i < count; i++)
    free(entries[i]);
  free(entries);
  return result;
}

int swat4_catalog_load(const char *install_root, struct swat4_catalog *out)
{
  if (!install_root || !*install_root || !out)
    return -1;
  memset(out, 0, sizeof *out);
  copy_cstr(out->root, sizeof out->root, install_root);

  struct swat4_ini gui_b = {0}, mis_b = {0}, mo_b = {0}, os_b = {0}, oi_b = {0}, lead_b = {0};
  struct swat4_ini gui_e = {0}, mis_e = {0}, mo_e = {0}, os_e = {0}, oi_e = {0}, lead_e = {0};
  int h_gb = 0, h_mb = 0, h_mob = 0, h_osb = 0, h_oib = 0, h_lb = 0;
  int h_ge = 0, h_me = 0, h_moe = 0, h_ose = 0, h_oie = 0, h_le = 0;

  if (load_rel_ini(install_root, "Content/System/SwatMissions.ini", &mis_b, &h_mb) != 0 || !h_mb)
    goto fail;
  if (load_rel_ini(install_root, "Content/System/DefSwatGUIState.ini", &gui_b, &h_gb) != 0 ||
      load_rel_ini(install_root, "Content/System/MissionObjectives.ini", &mo_b, &h_mob) != 0 ||
      load_rel_ini(install_root, "Content/System/ObjectiveSpecs.ini", &os_b, &h_osb) != 0 ||
      load_rel_ini(install_root, "Content/System/ObjectiveSpecs.int", &oi_b, &h_oib) != 0 ||
      load_rel_ini(install_root, "Content/System/Leadership.ini", &lead_b, &h_lb) != 0)
    goto fail;

  if (load_rel_ini(install_root, "ContentExpansion/System/DefSwatGUIState.ini", &gui_e, &h_ge) != 0 ||
      load_rel_ini(install_root, "ContentExpansion/System/SwatMissions.ini", &mis_e, &h_me) != 0 ||
      load_rel_ini(install_root, "ContentExpansion/System/MissionObjectives.ini", &mo_e, &h_moe) != 0 ||
      load_rel_ini(install_root, "ContentExpansion/System/ObjectiveSpecs.ini", &os_e, &h_ose) != 0 ||
      load_rel_ini(install_root, "ContentExpansion/System/ObjectiveSpecs.int", &oi_e, &h_oie) != 0 ||
      load_rel_ini(install_root, "ContentExpansion/System/Leadership.ini", &lead_e, &h_le) != 0)
    goto fail;

  out->has_expansion = (uint8_t)(h_ge || h_me);
  size_t mcap = 0;

  /* 1. Training level if defined or present on disk. */
  char train_path[512];
  resolve_map_file(install_root, "SP-Training", 0, train_path, sizeof train_path);
  if (train_path[0] || swat4_ini_find_section(&mis_b, "SP-Training")) {
    const char *tn = "Training";
    const struct swat4_ini_section *gb = swat4_ini_find_section(&gui_b, "SwatGame.SwatGUIConfig");
    const char *ln = swat4_ini_get(gb, "LastMissionPlayedFriendlyName");
    if (ln && *ln)
      tn = ln;
    if (add_mission(out, &mcap, "SP-Training", tn, NULL, SWAT4_CAMPAIGN_TRAINING, 0) != 0)
      goto fail;
  }

  /* 2. Base campaign + 3. Expansion campaign missions. */
  const struct swat4_ini *glist[2] = { h_gb ? &gui_b : NULL, h_ge ? &gui_e : NULL };
  enum swat4_campaign_id camps[2] = { SWAT4_CAMPAIGN_BASE, SWAT4_CAMPAIGN_EXPANSION };
  for (int c = 0; c < 2; c++) {
    if (!glist[c])
      continue;
    const struct swat4_ini_section *gsec =
        swat4_ini_find_section(glist[c], "SwatGame.SwatGUIConfig");
    if (!gsec)
      continue;
    uint8_t cidx = 0;
    size_t cur_slot = SIZE_MAX;
    for (size_t k = 0; k < gsec->nkvs; k++) {
      const char *key = gsec->kvs[k].key;
      const char *val = gsec->kvs[k].val;
      if (ascii_ieq(key, "MissionName")) {
        if (add_mission(out, &mcap, val, NULL, NULL, camps[c], cidx++) != 0)
          goto fail;
        cur_slot = out->nmissions - 1u;
      } else if (cur_slot != SIZE_MAX && ascii_ieq(key, "FriendlyName")) {
        copy_unquoted(out->missions[cur_slot].friendly_name,
                      sizeof out->missions[cur_slot].friendly_name, val);
      } else if (cur_slot != SIZE_MAX && ascii_ieq(key, "MissionEquipment")) {
        char ecls[64], epkg[64], eobj[64];
        if (swat4_parse_objref(val, ecls, sizeof ecls, epkg, sizeof epkg,
                               eobj, sizeof eobj) == 0) {
          if (epkg[0]) {
            copy_cstr(out->missions[cur_slot].unlock_equipment_class,
                      sizeof out->missions[cur_slot].unlock_equipment_class, epkg);
            if (strlen(out->missions[cur_slot].unlock_equipment_class) + 1u + strlen(eobj) <
                sizeof out->missions[cur_slot].unlock_equipment_class) {
              strcat(out->missions[cur_slot].unlock_equipment_class, ".");
              strcat(out->missions[cur_slot].unlock_equipment_class, eobj);
            }
          } else {
            copy_cstr(out->missions[cur_slot].unlock_equipment_class,
                      sizeof out->missions[cur_slot].unlock_equipment_class, eobj);
          }
        }
      }
    }
  }

  for (size_t i = 0; i < out->nmissions; i++) {
    struct swat4_mission_info *m = &out->missions[i];
    resolve_map_file(install_root, m->map_name,
                     m->campaign == SWAT4_CAMPAIGN_EXPANSION,
                     m->map_path, sizeof m->map_path);
    apply_missions_ini(m, &mis_b);
    if (h_me)
      apply_missions_ini(m, &mis_e);
    if (!m->friendly_name[0])
      populate_map_int_title(install_root, m);
    populate_objectives(m, &mo_b, h_moe ? &mo_e : NULL,
                        &os_b, h_ose ? &os_e : NULL,
                        &oi_b, h_oie ? &oi_e : NULL);
  }

  /* Expansion maps take precedence over base maps with the same name. */
  if (scan_mp_maps(out, "ContentExpansion/Maps", SWAT4_CAMPAIGN_EXPANSION) != 0 ||
      scan_mp_maps(out, "Content/Maps", SWAT4_CAMPAIGN_BASE) != 0)
    goto fail;

  if (h_le)
    populate_procedures(out, &lead_e);
  else if (h_lb)
    populate_procedures(out, &lead_b);

  swat4_ini_free(&gui_b); swat4_ini_free(&mis_b); swat4_ini_free(&mo_b);
  swat4_ini_free(&os_b); swat4_ini_free(&oi_b); swat4_ini_free(&lead_b);
  swat4_ini_free(&gui_e); swat4_ini_free(&mis_e); swat4_ini_free(&mo_e);
  swat4_ini_free(&os_e); swat4_ini_free(&oi_e); swat4_ini_free(&lead_e);
  return 0;

fail:
  swat4_ini_free(&gui_b); swat4_ini_free(&mis_b); swat4_ini_free(&mo_b);
  swat4_ini_free(&os_b); swat4_ini_free(&oi_b); swat4_ini_free(&lead_b);
  swat4_ini_free(&gui_e); swat4_ini_free(&mis_e); swat4_ini_free(&mo_e);
  swat4_ini_free(&os_e); swat4_ini_free(&oi_e); swat4_ini_free(&lead_e);
  swat4_catalog_free(out);
  return -1;
}

void swat4_catalog_free(struct swat4_catalog *cat)
{
  if (!cat)
    return;
  for (size_t i = 0; i < cat->nmissions; i++) {
    for (size_t b = 0; b < cat->missions[i].nbriefing_lines; b++)
      free(cat->missions[i].briefing_lines[b]);
    free(cat->missions[i].briefing_lines);
  }
  free(cat->missions);
  free(cat->mp_missions);
  memset(cat, 0, sizeof *cat);
}

const struct swat4_mission_info *swat4_catalog_find_mission(const struct swat4_catalog *cat,
                                                            const char *map_name)
{
  if (!cat || !map_name)
    return NULL;
  for (size_t i = 0; i < cat->nmissions; i++) {
    if (ascii_ieq(cat->missions[i].map_name, map_name))
      return &cat->missions[i];
  }
  return NULL;
}
