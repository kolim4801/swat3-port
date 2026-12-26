/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/items.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai/ai.h"
#include "core/log.h"
#include "core/loop.h"
#include "core/replay.h"
#include "fmt/mission.h"
#include "sim/ballistics.h"
#include "sim/physics_fx.h"
#include "sim/sim.h"
#include "sim/text.h"
#include "vfs/vfs.h"

static char i_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int i_ieq(const char *a, const char *b)
{
  if (!a || !b) return 0;
  while (*a && *b) {
    if (i_lo(*a) != i_lo(*b)) return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static void i_copy(char *dst, size_t cap, const char *src)
{
  if (!dst || !cap) return;
  if (!src) { dst[0] = '\0'; return; }
  size_t n = strlen(src);
  if (n >= cap) n = cap - 1u;
  if (n > 0u) memcpy(dst, src, n);
  dst[n] = '\0';
}

static const char *const util_keys[SWAT3_UTIL_COUNT] = {
  "Flashbang", "CSGas", "Chemlite", "Semtex", "Toolkit", "Handcuffs", "OptiWand"
};

static const char *const util_labels[SWAT3_UTIL_COUNT] = {
  "Flashbang", "CS Gas", "Chemlite", "C2 Semtex", "Toolkit", "Handcuffs", "OptiWand"
};

const char *swat3_util_name(enum swat3_util_id id)
{
  return (unsigned)id < SWAT3_UTIL_COUNT ? util_labels[id] : "Item";
}

const char *swat3_items_util_display_name(const struct swat3_item_catalog *cat,
                                          enum swat3_util_id id)
{
  if (cat && (unsigned)id < SWAT3_UTIL_COUNT) {
    int idx = cat->util_idx[id];
    if (idx >= 0 && (size_t)idx < cat->count && cat->defs[idx].display_name[0])
      return cat->defs[idx].display_name;
  }
  return swat3_util_name(id);
}

static int alloc_item(struct swat3_item_catalog *cat, const char *key)
{
  for (size_t i = 0; i < cat->count; i++)
    if (i_ieq(cat->defs[i].key, key)) return (int)i;
  if (cat->count >= SWAT3_MAX_ITEMS) return -1;
  int idx = (int)cat->count++;
  memset(&cat->defs[idx], 0, sizeof cat->defs[idx]);
  i_copy(cat->defs[idx].key, sizeof cat->defs[idx].key, key);
  return idx;
}

static int parse_items_cb(const char *data, size_t len, void *ctx)
{
  struct swat3_item_catalog *cat = ctx;
  struct swat3_mission_text doc;
  size_t line = 0;
  if (swat3_fmt_parse_mission_text(data, len, SWAT3_ITEMS, &doc, &line) != 0) {
    swat3_log(SWAT3_LOG_ERROR, "items", "invalid Items table at line %zu", line);
    return -1;
  }
  int rc = 0;
  for (size_t i = 0; i < doc.nrows; i++) {
    const struct swat3_mission_row *row = &doc.rows[i];
    if (row->nfields != 11) { rc = -1; break; }
    const char *const *f = doc.fields + row->first_field;
    int idx = alloc_item(cat, f[0]);
    if (idx < 0) { rc = -1; break; }
    struct swat3_item_def *d = &cat->defs[idx];
    char *end1 = NULL, *end2 = NULL;
    long uc = strtol(f[1], &end1, 10);
    long st = strtol(f[10], &end2, 10);
    if (end1 == f[1] || *end1 || end2 == f[10] || *end2 || uc < 0 || uc > 1 || st < 0 || st > 3) {
      rc = -1;
      break;
    }
    d->use_counter = (int)uc;
    d->style = (int)st;
    i_copy(d->sprite, sizeof d->sprite, f[2]);
    i_copy(d->reticle, sizeof d->reticle, f[5]);
    i_copy(d->dim_reticle, sizeof d->dim_reticle, f[6]);
    i_copy(d->sel_reticle, sizeof d->sel_reticle, f[7]);
  }
  swat3_fmt_free_mission_text(&doc);
  return rc;
}

int swat3_items_load_with_text(struct swat3_item_catalog *cat, struct swat3_vfs *vfs,
                               const struct swat3_text_catalog *text)
{
  if (!cat) return -1;
  memset(cat, 0, sizeof *cat);
  for (int i = 0; i < SWAT3_UTIL_COUNT; i++) cat->util_idx[i] = -1;

  if (vfs) {
    uint8_t *buf = NULL;
    size_t len = 0;
    if (swat3_vfs_slurp(vfs, "swatdata/data/global/items.dat", &buf, &len) == 0) {
      int rc = parse_items_cb((const char *)buf, len, cat);
      free(buf);
      if (rc != 0) return -1;
    }
    if (swat3_vfs_visit_basename(vfs, "moditems.dat", parse_items_cb, cat) != 0)
      return -1;
  }

  static const struct { int uc; int style; const char *ret; } defaults[SWAT3_UTIL_COUNT] = {
    { 1, SWAT3_ITEM_THROWN,          "UI_FLASHBANG_REDICAL" },
    { 1, SWAT3_ITEM_THROWN,          "UI_CS_REDICAL" },
    { 0, SWAT3_ITEM_THROWN,          "UI_GLOWSTICK_REDICAL" },
    { 1, SWAT3_ITEM_USE_AFTER_DELAY, "UI_C2_REDICAL" },
    { 0, SWAT3_ITEM_DELAYED,         "UI_PICKLOCK_REDICAL" },
    { 0, SWAT3_ITEM_IMMEDIATE,       "UI_HCUFF_REDICAL" },
    { 0, SWAT3_ITEM_IMMEDIATE,       "UI_OPTIWAND_REDICAL" }
  };
  for (int u = 0; u < SWAT3_UTIL_COUNT; u++) {
    const struct swat3_item_def *found = swat3_items_find(cat, util_keys[u]);
    if (!found) {
      int idx = alloc_item(cat, util_keys[u]);
      if (idx >= 0) {
        cat->defs[idx].use_counter = defaults[u].uc;
        cat->defs[idx].style = defaults[u].style;
        i_copy(cat->defs[idx].reticle, sizeof cat->defs[idx].reticle, defaults[u].ret);
        cat->util_idx[u] = idx;
      }
    } else {
      cat->util_idx[u] = (int)(found - cat->defs);
    }
  }

  struct swat3_text_catalog *local_text = NULL;
  const struct swat3_text_catalog *eff_text = text;
  if (vfs && !eff_text) {
    local_text = calloc(1, sizeof *local_text);
    if (local_text && swat3_text_load(local_text, vfs) == 0)
      eff_text = local_text;
  }
  if (eff_text) {
    for (size_t i = 0; i < cat->count; i++) {
      struct swat3_item_def *d = &cat->defs[i];
      char kbuf[64];
      const char *name = NULL;
      snprintf(kbuf, sizeof kbuf, "btn_%s", d->key);
      name = swat3_text_find(eff_text, kbuf);
      if (!name) {
        snprintf(kbuf, sizeof kbuf, "ui_%s", d->key);
        name = swat3_text_find(eff_text, kbuf);
      }
      if (!name)
        name = swat3_text_find(eff_text, d->key);
      if (name && *name)
        i_copy(d->display_name, sizeof d->display_name, name);
    }
  }
  for (int u = 0; u < SWAT3_UTIL_COUNT; u++) {
    int idx = cat->util_idx[u];
    if (idx >= 0 && (size_t)idx < cat->count && !cat->defs[idx].display_name[0])
      i_copy(cat->defs[idx].display_name, sizeof cat->defs[idx].display_name, util_labels[u]);
  }
  if (local_text) {
    swat3_text_free(local_text);
    free(local_text);
  }

  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_replay_mix_u32(&r, 0x01, (uint32_t)cat->count);
  for (size_t i = 0; i < cat->count; i++) {
    const struct swat3_item_def *d = &cat->defs[i];
    swat3_replay_mix_mem(&r, d->key, strlen(d->key) + 1);
    swat3_replay_mix_i32(&r, 0x02, d->use_counter);
    swat3_replay_mix_i32(&r, 0x03, d->style);
  }
  for (int u = 0; u < SWAT3_UTIL_COUNT; u++)
    swat3_replay_mix_i32(&r, 0x04, cat->util_idx[u]);
  cat->signature = swat3_replay_digest(&r);
  return 0;
}

int swat3_items_load(struct swat3_item_catalog *cat, struct swat3_vfs *vfs)
{
  return swat3_items_load_with_text(cat, vfs, NULL);
}

const struct swat3_item_def *swat3_items_find(const struct swat3_item_catalog *cat,
                                              const char *key)
{
  if (!cat || !key || !*key) return NULL;
  for (size_t i = 0; i < cat->count; i++)
    if (i_ieq(cat->defs[i].key, key)) return &cat->defs[i];
  return NULL;
}

static void trim_span(const char **p, size_t *len)
{
  while (*len > 0 && (*p[0] == ' ' || *p[0] == '\t' || *p[0] == '\r' || *p[0] == '\n')) {
    (*p)++;
    (*len)--;
  }
  while (*len > 0) {
    char ch = (*p)[*len - 1u];
    if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') break;
    (*len)--;
  }
}

static void parse_ent_parms(struct swat3_ent_template *tpl, const char *parms)
{
  if (!tpl || !parms || !*parms) return;
  size_t plen = strlen(parms);
  trim_span(&parms, &plen);
  if (plen >= 2u && parms[0] == '(' && parms[plen - 1u] == ')') {
    parms++;
    plen -= 2u;
  }
  size_t pos = 0;
  while (pos < plen) {
    size_t seg_end = pos;
    while (seg_end < plen && parms[seg_end] != ',') seg_end++;
    const char *seg = parms + pos;
    size_t slen = seg_end - pos;
    trim_span(&seg, &slen);
    const char *eq = slen ? memchr(seg, '=', slen) : NULL;
    if (eq) {
      const char *k = seg;
      size_t klen = (size_t)(eq - seg);
      const char *v = eq + 1;
      size_t vlen = slen - klen - 1u;
      trim_span(&k, &klen);
      trim_span(&v, &vlen);
      char kbuf[32], vbuf[64];
      if (klen >= sizeof kbuf) klen = sizeof kbuf - 1u;
      if (vlen >= sizeof vbuf) vlen = sizeof vbuf - 1u;
      memcpy(kbuf, k, klen); kbuf[klen] = '\0';
      memcpy(vbuf, v, vlen); vbuf[vlen] = '\0';
      if (i_ieq(kbuf, "skin")) i_copy(tpl->skin, sizeof tpl->skin, vbuf);
      else if (i_ieq(kbuf, "bouncesound")) i_copy(tpl->bouncesound, sizeof tpl->bouncesound, vbuf);
      else if (i_ieq(kbuf, "flysound")) i_copy(tpl->flysound, sizeof tpl->flysound, vbuf);
      else if (i_ieq(kbuf, "flyeffect")) i_copy(tpl->flyeffect, sizeof tpl->flyeffect, vbuf);
      else if (i_ieq(kbuf, "fuse")) {
        char *ep = NULL;
        float fv = strtof(vbuf, &ep);
        if (ep != vbuf && isfinite(fv) && fv >= 0.0f) tpl->fuse = fv;
      } else if (i_ieq(kbuf, "gravity")) {
        char *ep = NULL;
        float gv = strtof(vbuf, &ep);
        if (ep != vbuf && isfinite(gv) && gv > 0.0f) tpl->gravity = gv;
      } else if (i_ieq(kbuf, "elasticity")) {
        char *ep = NULL;
        float ev = strtof(vbuf, &ep);
        if (ep != vbuf && isfinite(ev) && ev >= 0.0f) tpl->elasticity = ev;
      } else if (i_ieq(kbuf, "effectdist")) {
        char *ep = NULL;
        float dv = strtof(vbuf, &ep);
        if (ep != vbuf && isfinite(dv) && dv >= 0.0f) tpl->effectdist = dv;
      } else if (i_ieq(kbuf, "linktype")) {
        tpl->linktype = (uint8_t)strtoul(vbuf, NULL, 10);
      } else if (i_ieq(kbuf, "dropped")) {
        tpl->dropped = (uint8_t)(strtoul(vbuf, NULL, 10) != 0);
      }
    }
    pos = seg_end + 1u;
  }
}

static int parse_ent_templates_cb(const char *data, size_t len, void *ctx)
{
  struct swat3_ent_template_catalog *cat = ctx;
  struct swat3_mission_text doc;
  size_t line = 0;
  if (swat3_fmt_parse_mission_text(data, len, SWAT3_ENTITY_TEMPLATES, &doc, &line) != 0) {
    swat3_log(SWAT3_LOG_WARN, "items", "ignoring invalid EntTemplates at line %zu", line);
    return 0;
  }
  for (size_t i = 0; i < doc.nrows; i++) {
    const struct swat3_mission_row *row = &doc.rows[i];
    if (row->nfields < 2) continue;
    const char *const *f = doc.fields + row->first_field;
    size_t idx = cat->count;
    for (size_t k = 0; k < cat->count; k++) {
      if (i_ieq(cat->entries[k].name, f[0])) { idx = k; break; }
    }
    if (idx == cat->count) {
      if (cat->count == cat->cap) {
        size_t nc = cat->cap ? cat->cap * 2u : 48u;
        struct swat3_ent_template *grown = realloc(cat->entries, nc * sizeof *grown);
        if (!grown) break;
        cat->entries = grown;
        cat->cap = nc;
      }
      struct swat3_ent_template *e = &cat->entries[cat->count++];
      memset(e, 0, sizeof *e);
      e->fuse = -1.0f;
      e->gravity = 1.0f;
      e->elasticity = 0.3f;
    }
    struct swat3_ent_template *dst = &cat->entries[idx];
    i_copy(dst->name, sizeof dst->name, f[0]);
    i_copy(dst->cls, sizeof dst->cls, f[1]);
    if (row->nfields >= 3)
      parse_ent_parms(dst, f[2]);
  }
  swat3_fmt_free_mission_text(&doc);
  return 0;
}

int swat3_ent_templates_load(struct swat3_ent_template_catalog *cat, struct swat3_vfs *vfs)
{
  if (!cat) return -1;
  swat3_ent_templates_free(cat);
  if (!vfs) return 0;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (swat3_vfs_slurp(vfs, "swatdata/data/global/enttemplates.dat", &buf, &len) == 0) {
    (void)parse_ent_templates_cb((const char *)buf, len, cat);
    free(buf);
  }
  (void)swat3_vfs_visit_basename(vfs, "modenttemplates.dat", parse_ent_templates_cb, cat);
  return 0;
}

void swat3_ent_templates_free(struct swat3_ent_template_catalog *cat)
{
  if (!cat) return;
  free(cat->entries);
  memset(cat, 0, sizeof *cat);
}

const struct swat3_ent_template *swat3_ent_templates_find(const struct swat3_ent_template_catalog *cat,
                                                          const char *name)
{
  if (!cat || !cat->entries || !name || !*name) return NULL;
  for (size_t i = 0; i < cat->count; i++) {
    if (i_ieq(cat->entries[i].name, name))
      return &cat->entries[i];
  }
  return NULL;
}

static int i_nonblocking_poly(const struct swat3_scn_poly *p)
{
  if (!p) return 1;
  if ((p->flags & 0x0080u) != 0) return 1;
  const char *t = p->tex_name;
  return i_ieq(t, "portal") || i_ieq(t, "hint") || i_ieq(t, "skip") ||
         i_ieq(t, "origin") || i_ieq(t, "null") || i_ieq(t, "nodraw") ||
         i_ieq(t, "clip") || strstr(t, "trigger") != NULL ||
         strstr(t, "TRIGGER") != NULL;
}

static struct {
  const struct swat3_scn_poly *polys;
  uint32_t npolys;
  uint64_t generation;
  uint8_t *bits;
} items_nb_cache;

static void items_nb_cache_cleanup(void)
{
  free(items_nb_cache.bits);
  items_nb_cache.bits = NULL;
}

static int items_poly_is_nonblocking(const struct swat3_sim *sim, uint32_t i)
{
  const struct swat3_scn *scn = &sim->scn;
  if (i >= scn->npolys)
    return i_nonblocking_poly(NULL);
  if (items_nb_cache.polys != scn->polys || items_nb_cache.npolys != scn->npolys ||
      items_nb_cache.generation != sim->scene_generation) {
    static int cleanup_status;
    if (!cleanup_status)
      cleanup_status = atexit(items_nb_cache_cleanup) == 0 ? 1 : -1;
    if (cleanup_status < 0)
      return i_nonblocking_poly(&scn->polys[i]);
    items_nb_cache_cleanup();
    items_nb_cache.polys = scn->polys;
    items_nb_cache.npolys = scn->npolys;
    items_nb_cache.generation = sim->scene_generation;
    items_nb_cache.bits = calloc((scn->npolys - 1u) / 8u + 1u, sizeof *items_nb_cache.bits);
    if (items_nb_cache.bits) {
      for (uint32_t j = 0; j < scn->npolys; j++) {
        if (i_nonblocking_poly(&scn->polys[j]))
          items_nb_cache.bits[j / 8u] |= (uint8_t)(1u << (j % 8u));
      }
    }
  }
  if (!items_nb_cache.bits)
    return i_nonblocking_poly(&scn->polys[i]);
  return (items_nb_cache.bits[i / 8u] & (1u << (i % 8u))) != 0;
}

static int i_point_in_poly3d(struct swat3_vec3 hp, const struct swat3_plane *pl,
                             const struct swat3_scn_poly *p,
                             const struct swat3_vec3 *verts, uint32_t nverts,
                             const uint32_t *indices, uint32_t ncorners, float margin)
{
  if (!p || !pl || !verts || !indices || p->num_verts < 3)
    return 0;
  if ((uint64_t)p->first_corner + p->num_verts > ncorners)
    return 0;

  float x0 = 1e30f, y0 = 1e30f, z0 = 1e30f;
  float x1 = -1e30f, y1 = -1e30f, z1 = -1e30f;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    uint32_t vi = indices[p->first_corner + k];
    if (vi >= nverts)
      return 0;
    struct swat3_vec3 v = verts[vi];
    if (v.x < x0) x0 = v.x;
    if (v.x > x1) x1 = v.x;
    if (v.y < y0) y0 = v.y;
    if (v.y > y1) y1 = v.y;
    if (v.z < z0) z0 = v.z;
    if (v.z > z1) z1 = v.z;
  }
  if (hp.x < x0 - margin || hp.x > x1 + margin ||
      hp.y < y0 - margin || hp.y > y1 + margin ||
      hp.z < z0 - margin || hp.z > z1 + margin)
    return 0;

  struct swat3_vec3 n = { pl->nx, pl->ny, pl->nz };
  float nl = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
  struct swat3_vec3 v0 = verts[indices[p->first_corner]];
  float max_cross2 = 0.0f;
  struct swat3_vec3 cross_n = { 0.f, 0.f, 0.f };
  for (uint16_t k = 1; k + 1 < p->num_verts; k++) {
    struct swat3_vec3 a = verts[indices[p->first_corner + k]];
    struct swat3_vec3 b = verts[indices[p->first_corner + k + 1]];
    struct swat3_vec3 e1 = { a.x - v0.x, a.y - v0.y, a.z - v0.z };
    struct swat3_vec3 e2 = { b.x - v0.x, b.y - v0.y, b.z - v0.z };
    struct swat3_vec3 c = {
      e1.y * e2.z - e1.z * e2.y,
      e1.z * e2.x - e1.x * e2.z,
      e1.x * e2.y - e1.y * e2.x
    };
    float c2 = c.x * c.x + c.y * c.y + c.z * c.z;
    if (c2 > max_cross2) {
      max_cross2 = c2;
      cross_n = c;
    }
  }
  if (max_cross2 < 1e-4f)
    return 0;
  if (nl > 1e-4f) {
    n.x /= nl; n.y /= nl; n.z /= nl;
  } else {
    float cl = sqrtf(max_cross2);
    n.x = cross_n.x / cl; n.y = cross_n.y / cl; n.z = cross_n.z / cl;
  }

  int pos_out = 0, neg_out = 0;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    struct swat3_vec3 a = verts[indices[p->first_corner + k]];
    struct swat3_vec3 b = verts[indices[p->first_corner + ((k + 1) % p->num_verts)]];
    struct swat3_vec3 e = { b.x - a.x, b.y - a.y, b.z - a.z };
    float elen = sqrtf(e.x * e.x + e.y * e.y + e.z * e.z);
    if (elen < 1e-4f)
      continue;
    struct swat3_vec3 w = { hp.x - a.x, hp.y - a.y, hp.z - a.z };
    struct swat3_vec3 c = {
      e.y * w.z - e.z * w.y,
      e.z * w.x - e.x * w.z,
      e.x * w.y - e.y * w.x
    };
    float signed_dist = (c.x * n.x + c.y * n.y + c.z * n.z) / elen;
    if (signed_dist > margin) pos_out = 1;
    if (signed_dist < -margin) neg_out = 1;
    if (pos_out && neg_out)
      return 0;
  }
  return 1;
}

static int items_has_los(const struct swat3_sim *sim, struct swat3_vec3 a,
                         struct swat3_vec3 b, int ignore_door_idx)
{
  if (!sim) return 0;
  if (sim->loaded == 1 && sim->scn.polys && sim->scn.npolys > 0 &&
      sim->scn.planes && sim->scn.verts && sim->scn.indices) {
    struct swat3_trace_query q;
    const struct swat3_vec3 delta = { b.x - a.x, b.y - a.y, b.z - a.z };
    swat3_ballistics_query_ray(sim, a, delta, 1.0f, &q);
    const uint32_t count = sim->scn.npolys;
    for (uint32_t i = 0; i < count;) {
      uint32_t end = count;
      if (q.active) {
        if (count - i > SWAT3_TRACE_BLOCK_FACES)
          end = i + SWAT3_TRACE_BLOCK_FACES;
        if (!swat3_ballistics_block_hit(sim, i / SWAT3_TRACE_BLOCK_FACES, &q, 0.0, 1.0, 0.25f)) {
          i = end;
          continue;
        }
      }
      for (; i < end; i++) {
        const struct swat3_scn_poly *p = &sim->scn.polys[i];
        if (p->num_verts < 3 || p->plane_idx >= sim->scn.nplanes || items_poly_is_nonblocking(sim, i))
          continue;
        const struct swat3_plane *pl = &sim->scn.planes[p->plane_idx];
        float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist;
        float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist;
        if ((d0 >= 0.0f && d1 <= 0.0f && (d0 > 0.0f || d1 < 0.0f)) ||
            (d0 <= 0.0f && d1 >= 0.0f && (d0 < 0.0f || d1 > 0.0f))) {
          float denom = d0 - d1;
          float t = (fabsf(denom) > 1e-6f) ? (d0 / denom) : 0.0f;
          if (t < 0.0f) t = 0.0f;
          else if (t > 1.0f) t = 1.0f;
          struct swat3_vec3 hp = {
            a.x + (b.x - a.x) * t,
            a.y + (b.y - a.y) * t,
            a.z + (b.z - a.z) * t
          };
          if (i_point_in_poly3d(hp, pl, p, sim->scn.verts, sim->scn.nverts,
                                sim->scn.indices, sim->scn.ncorners, 0.25f))
            return 0;
        }
      }
    }
  }
  float sx = b.x - a.x, sz = b.z - a.z;
  for (size_t di = 0; di < sim->ndoors; di++) {
    if ((int)di == ignore_door_idx) continue;
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d)) continue;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      if (swat3_door_sliding_segment_hit(sim, d, a, b, NULL, NULL))
        return 0;
      continue;
    }
    if (d->breached && fabsf(d->target_deg) > 25.f) continue;
    if (fmaxf(a.y, b.y) < d->hinge.y - 4.0f || fminf(a.y, b.y) > d->hinge.y + 88.0f)
      continue;
    float lx = d->latch.x - d->hinge.x, lz = d->latch.z - d->hinge.z;
    float r = 1.03f * (fabsf(lx) + fabsf(lz)) + 1.0f;
    if (fmaxf(a.x, b.x) < d->hinge.x - r || fminf(a.x, b.x) > d->hinge.x + r ||
        fmaxf(a.z, b.z) < d->hinge.z - r || fminf(a.z, b.z) > d->hinge.z + r)
      continue;
    float rad = d->open_deg * (3.14159265f / 180.0f);
    float c = cosf(rad), s = sinf(rad);
    float vx = lx * c - lz * s;
    float vz = lx * s + lz * c;
    float det = vx * sz - vz * sx;
    if (fabsf(det) <= 1e-5f) continue;
    float dx = d->hinge.x - a.x, dz = d->hinge.z - a.z;
    float u = (vx * dz - vz * dx) / det;
    float w = (sx * dz - sz * dx) / det;
    if (u > 0.005f && u < 0.995f && w >= -0.02f && w <= 1.02f) {
      float hy = a.y + (b.y - a.y) * u;
      if (hy >= d->hinge.y - 4.0f && hy <= d->hinge.y + 88.0f)
        return 0;
    }
  }
  return 1;
}

struct swat3_vec3 swat3_items_clamp_los(const struct swat3_sim *sim,
                                        struct swat3_vec3 from,
                                        struct swat3_vec3 to)
{
  if (!sim || items_has_los(sim, from, to, -1))
    return to;
  static const float steps[5] = { 0.75f, 0.5f, 0.25f, 0.1f, 0.0f };
  for (int i = 0; i < 5; i++) {
    float s = steps[i];
    struct swat3_vec3 cand = {
      from.x + (to.x - from.x) * s,
      from.y + (to.y - from.y) * s,
      from.z + (to.z - from.z) * s
    };
    if (items_has_los(sim, from, cand, -1))
      return cand;
  }
  return from;
}

static void emit_detonation_fx(struct swat3_sim *sim, struct swat3_vec3 pos)
{
  if (sim->physics_fx) {
    const struct swat3_vec3 up = {0.f, 1.f, 0.f};
    swat3_physics_fx_blast_glass(sim->physics_fx, pos, 180.f);
    swat3_physics_fx_blast_props(sim->physics_fx, sim, pos, 180.f);
    swat3_physics_fx_emit_sparks(sim->physics_fx, pos, up, 12);
    swat3_physics_fx_emit_smoke(sim->physics_fx, pos, 64.f, 8);
  }
}

void swat3_items_detonate_flashbang(struct swat3_sim *sim, struct swat3_vec3 pos)
{
  if (!sim) return;
  emit_detonation_fx(sim, pos);
  float fb_r = sim->ballistics.cfg.flashbang_affect_range;
  float range = (isfinite(fb_r) && fb_r > 10.f && fb_r <= 4096.f) ? fb_r : 512.f;
  float r2 = range * range;
  struct swat3_vec3 b_src = { pos.x, pos.y + 12.f, pos.z };
  swat3_ai_notify_event(sim, SWAT3_SA_FLASHBANG, pos);
  swat3_ballistics_push_decal(sim, "fb_blast", SWAT3_MAT_DEFAULT, 0, pos,
                              (struct swat3_vec3){0.f, 1.f, 0.f});
  swat3_sim_push_vfx(sim, SWAT3_VFX_FLASHBANG, "fb_smoke", pos,
                     (struct swat3_vec3){0.f, 1.f, 0.f}, 120.f, 36u);
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED || n->state == SWAT3_NPC_CUFFED)
      continue;
    if (n->role == SWAT3_ROLE_OFFICER)
      continue;
    struct swat3_vec3 ntgt = { n->pos.x, n->pos.y + 44.f, n->pos.z };
    float dx = ntgt.x - pos.x, dy = ntgt.y - b_src.y, dz = ntgt.z - pos.z;
    if (fabsf(n->pos.y - pos.y) <= 96.f &&
        dx * dx + dy * dy + dz * dz <= r2 &&
        items_has_los(sim, b_src, ntgt, -1)) {
      n->stun_sec = fmaxf(n->stun_sec, 4.5f);
      n->morale -= 0.45f;
      if (n->morale < 0.f) n->morale = 0.f;
      n->ai_flags = (uint8_t)((n->ai_flags & ~SWAT3_AI_FLAG_ANIM_EV_MASK) |
                              (2u << SWAT3_AI_FLAG_ANIM_EV_SHIFT));
      if (n->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER ||
          n->ai_mode == SWAT3_AI_MODE_HIDING ||
          n->ai_mode == SWAT3_AI_MODE_FAKE_SURRENDER) {
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        n->ai_target_p1 = 0u;
        n->ai_timer = 0u;
        n->crouched = 0u;
      }
      if (n->morale < 0.35f) {
        n->state = SWAT3_NPC_SURRENDERING;
        swat3_sim_drop_npc_weapons(sim, n);
      }
      swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_BANG);
    }
  }
  if (sim->player.health > 0 && fabsf(sim->player.pos.y - pos.y) <= 96.f) {
    struct swat3_vec3 p_eye = {
      sim->player.pos.x,
      sim->player.pos.y + (sim->player.crouched ? 38.f : 58.f),
      sim->player.pos.z
    };
    float px = p_eye.x - pos.x, py = p_eye.y - b_src.y, pz = p_eye.z - pos.z;
    float pd2 = px * px + py * py + pz * pz;
    if (pd2 <= r2 && items_has_los(sim, b_src, p_eye, -1)) {
      float frac = 1.0f - sqrtf(pd2) / range;
      sim->flash_blind = fmaxf(sim->flash_blind, 0.25f + 0.50f * frac);
    }
  }
}

void swat3_items_spawn_gas(struct swat3_sim *sim, struct swat3_vec3 pos)
{
  if (!sim) return;
  if (sim->physics_fx)
    swat3_physics_fx_emit_cs_gas(sim->physics_fx, pos, 10);
  size_t slot = SWAT3_MAX_GAS_CLOUDS;
  uint16_t min_ticks = 0xffffu;
  for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; i++) {
    if (!sim->gas_clouds[i].active) {
      slot = i;
      break;
    }
    if (sim->gas_clouds[i].ticks_left < min_ticks) {
      min_ticks = sim->gas_clouds[i].ticks_left;
      slot = i;
    }
  }
  if (slot >= SWAT3_MAX_GAS_CLOUDS) slot = 0;
  struct swat3_gas_cloud *gc = &sim->gas_clouds[slot];
  memset(gc, 0, sizeof *gc);
  gc->active = 1;
  gc->pos = pos;
  float gs_r = sim->ballistics.cfg.gas_affect_range;
  gc->radius = (isfinite(gs_r) && gs_r > 10.f && gs_r <= 4096.f) ? gs_r : 256.f;
  gc->ticks_left = 300; /* 10 seconds at 30 Hz */
  if (sim->ngas_clouds <= slot) sim->ngas_clouds = slot + 1;
  swat3_ballistics_push_decal(sim, "fb_blast", SWAT3_MAT_DEFAULT, 0, pos,
                              (struct swat3_vec3){0.f, 1.f, 0.f});
  swat3_sim_push_vfx(sim, SWAT3_VFX_CS_DETONATE, "cs_smoke", pos,
                     (struct swat3_vec3){0.f, 1.f, 0.f}, 120.f, 24u);
  swat3_sim_emit_sound(sim, SWAT3_SA_FLASHBANG, pos, -1, "csg_explode");
}

void swat3_items_spawn_pepper_cloud(struct swat3_sim *sim, struct swat3_vec3 pos)
{
  if (!sim) return;
  size_t slot = SWAT3_MAX_GAS_CLOUDS;
  uint16_t min_ticks = 0xffffu;
  for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; i++) {
    if (!sim->gas_clouds[i].active) {
      slot = i;
      break;
    }
    if (sim->gas_clouds[i].ticks_left < min_ticks) {
      min_ticks = sim->gas_clouds[i].ticks_left;
      slot = i;
    }
  }
  if (slot >= SWAT3_MAX_GAS_CLOUDS) slot = 0;
  struct swat3_gas_cloud *gc = &sim->gas_clouds[slot];
  memset(gc, 0, sizeof *gc);
  gc->active = 1;
  gc->pad0[0] = 1u; /* OC Pepper-ball localized cloud */
  gc->pos = pos;
  gc->radius = 110.0f;
  gc->ticks_left = 120;
  if (sim->ngas_clouds <= slot) sim->ngas_clouds = slot + 1;
}

void swat3_items_detonate_stinger(struct swat3_sim *sim, struct swat3_vec3 pos)
{
  if (!sim) return;
  emit_detonation_fx(sim, pos);
  const float range = 437.5f; /* 800 UU * (70/128) in./UU */
  const float r2 = range * range;
  struct swat3_vec3 s_src = { pos.x, pos.y + 12.f, pos.z };
  swat3_ai_notify_event(sim, SWAT3_SA_FLASHBANG, pos);
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED || n->state == SWAT3_NPC_CUFFED)
      continue;
    if (n->role == SWAT3_ROLE_OFFICER)
      continue;
    struct swat3_vec3 ntgt = { n->pos.x, n->pos.y + 44.f, n->pos.z };
    float dx = ntgt.x - pos.x, dy = ntgt.y - s_src.y, dz = ntgt.z - pos.z;
    if (fabsf(n->pos.y - pos.y) <= 96.f &&
        dx * dx + dy * dy + dz * dz <= r2 &&
        items_has_los(sim, s_src, ntgt, -1)) {
      if (n->health > 5)
        n->health -= 5;
      else if (n->health > 1)
        n->health = 1;
      n->stun_sec = fmaxf(n->stun_sec, 6.0f);
      n->morale -= 0.45f;
      if (n->morale < 0.f) n->morale = 0.f;
      n->ai_flags = (uint8_t)((n->ai_flags & ~SWAT3_AI_FLAG_ANIM_EV_MASK) |
                              (2u << SWAT3_AI_FLAG_ANIM_EV_SHIFT));
      if (n->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER ||
          n->ai_mode == SWAT3_AI_MODE_HIDING ||
          n->ai_mode == SWAT3_AI_MODE_FAKE_SURRENDER) {
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        n->ai_target_p1 = 0u;
        n->ai_timer = 0u;
        n->crouched = 0u;
      }
      if (n->morale < 0.40f) {
        n->state = SWAT3_NPC_SURRENDERING;
        swat3_sim_drop_npc_weapons(sim, n);
      }
      swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_STING);
    }
  }
  if (sim->player.health > 1 && fabsf(sim->player.pos.y - pos.y) <= 96.f) {
    struct swat3_vec3 p_eye = {
      sim->player.pos.x,
      sim->player.pos.y + (sim->player.crouched ? 38.f : 58.f),
      sim->player.pos.z
    };
    float px = p_eye.x - pos.x, py = p_eye.y - s_src.y, pz = p_eye.z - pos.z;
    float pd2 = px * px + py * py + pz * pz;
    if (pd2 <= r2 && items_has_los(sim, s_src, p_eye, -1)) {
      float frac = 1.0f - sqrtf(pd2) / range;
      sim->flash_blind = fmaxf(sim->flash_blind, 0.20f + 0.35f * frac);
    }
  }
}

static void drop_chemlite(struct swat3_sim *sim, struct swat3_vec3 pos)
{
  size_t slot = sim->nchemlites < SWAT3_MAX_CHEMLITES
              ? sim->nchemlites++ : (size_t)(sim->tick % SWAT3_MAX_CHEMLITES);
  struct swat3_chemlite *cl = &sim->chemlites[slot];
  memset(cl, 0, sizeof *cl);
  cl->active = 1;
  cl->pos = pos;
}

static int resolve_actor(struct swat3_sim *sim, int owner_slot,
                         struct swat3_kit **out_kit, struct swat3_officer_report **out_report,
                         struct swat3_vec3 *out_pos,
                         float *out_yaw, float *out_pitch,
                         struct swat3_vec3 *out_eye)
{
  if (owner_slot == 0) {
    if (out_kit) *out_kit = &sim->player.kit;
    if (out_report) *out_report = &sim->player.report;
    if (out_pos) *out_pos = sim->player.pos;
    if (out_yaw) *out_yaw = sim->player.yaw_rad;
    if (out_pitch) *out_pitch = sim->player.pitch_rad;
    if (out_eye) {
      float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
      float rx = fz, rz = -fx;
      *out_eye = (struct swat3_vec3){
        sim->player.pos.x + rx * sim->player.lean * 12.f,
        sim->player.pos.y + (sim->player.crouched ? 38.f : 60.f),
        sim->player.pos.z + rz * sim->player.lean * 12.f
      };
    }
    return sim->player.health > 0;
  }
  int off_seen = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_OFFICER) continue;
    off_seen++;
    if (off_seen == owner_slot) {
      if (out_kit) *out_kit = &n->kit;
      if (out_report) *out_report = &n->report;
      if (out_pos) *out_pos = n->pos;
      if (out_yaw) *out_yaw = n->yaw_rad;
      if (out_pitch) *out_pitch = n->pitch_rad;
      if (out_eye) *out_eye = swat3_sim_officer_eye(n);
      return n->health > 0 && n->state != SWAT3_NPC_INCAPACITATED;
    }
  }
  return 0;
}

static int find_nearest_door(const struct swat3_sim *sim, struct swat3_vec3 pos,
                             struct swat3_vec3 eye, float max_dist,
                             int require_locked, int require_closed)
{
  int best = -1;
  float best_d2 = max_dist * max_dist;
  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *d = &sim->doors[i];
    if (swat3_door_is_trigger_only(d) || (d->door_flags & SWAT3_DOOR_SLIDING))
      continue;
    if (require_locked && !d->locked && !(d->door_flags & SWAT3_DOOR_WEDGED))
      continue;
    if (require_closed && fabsf(d->open_deg) >= 25.f) continue;
    struct swat3_vec3 m = swat3_door_midpoint(sim, d);
    if (fabsf(m.y - pos.y) > 72.f) continue;
    float dx = m.x - pos.x, dz = m.z - pos.z;
    float d2 = dx * dx + dz * dz;
    if (d2 <= best_d2 &&
        items_has_los(sim, eye, (struct swat3_vec3){ m.x, m.y + 40.f, m.z }, (int)i)) {
      best_d2 = d2;
      best = (int)i;
    }
  }
  return best;
}

int swat3_items_is_toolkit_device(const struct swat3_scn *scn,
                                 const struct swat3_scn_entity *e)
{
  if (!scn || !e) return 0;
  const char *cls = swat3_scn_ent_get(e, "classname");
  if (!i_ieq(cls, "Trigger_Device")) return 0;
  if (e->model_idx <= 0 || (uint32_t)e->model_idx > scn->nsubmodels) return 0;
  const char *sf = swat3_scn_ent_get(e, "spawnflags");
  if (sf && *sf && (strtoul(sf, NULL, 10) & 32ul) == 0ul)
    return 0;
  return 1;
}

unsigned swat3_items_list_toolkit_devices(const struct swat3_scn *scn, uint32_t *entities, unsigned limit)
{
  if (!scn || !scn->entities || !scn->submodels)
    return 0;
  unsigned count = 0;
  for (uint32_t i = 0; i < scn->nentities && count < limit; i++) {
    if (swat3_items_is_toolkit_device(scn, &scn->entities[i]))
      entities[count++] = i;
  }
  for (uint32_t i = 0; i < scn->nentities && count < limit; i++) {
    const struct swat3_scn_entity *ent = &scn->entities[i];
    if (ent->model_idx <= 0 || (uint32_t)ent->model_idx > scn->nsubmodels ||
        !i_ieq(swat3_scn_ent_get(ent, "classname"), "Trigger"))
      continue;
    const char *flags = swat3_scn_ent_get(ent, "spawnflags");
    if (flags && (strtoul(flags, NULL, 10) & 32ul))
      entities[count++] = i;
  }
  return count;
}

int swat3_items_resolve_device_ordinal(const struct swat3_sim *sim, int target_ord,
                                     uint32_t *out_ent_idx)
{
  if (!sim || sim->loaded != 1 || target_ord < 0 || target_ord >= 64)
    return 0;
  uint32_t entities[64];
  if ((unsigned)target_ord >= swat3_items_list_toolkit_devices(&sim->scn, entities, (unsigned)target_ord + 1))
    return 0;
  if (out_ent_idx)
    *out_ent_idx = entities[target_ord];
  return 1;
}

static int find_nearest_device(const struct swat3_sim *sim, struct swat3_vec3 pos,
                               struct swat3_vec3 eye, float max_dist)
{
  if (!sim || sim->loaded != 1 || !sim->scn.entities || !sim->scn.submodels)
    return -1;
  int best_ord = -1;
  float best_d2 = max_dist * max_dist;
  uint32_t entities[64];
  const unsigned count = swat3_items_list_toolkit_devices(&sim->scn, entities, 64);
  for (unsigned cur_ord = 0; cur_ord < count; cur_ord++) {
    const struct swat3_scn_entity *e = &sim->scn.entities[entities[cur_ord]];
    if ((sim->disarmed_devices & (1ULL << cur_ord)) != 0ULL) continue;
    const struct swat3_scn_submodel *m = &sim->scn.submodels[e->model_idx - 1];
    struct swat3_vec3 c = {
      0.5f * (m->bmin.x + m->bmax.x),
      0.5f * (m->bmin.y + m->bmax.y),
      0.5f * (m->bmin.z + m->bmax.z)
    };
    float dx = c.x - pos.x, dy = c.y - (pos.y + 40.f), dz = c.z - pos.z;
    float d2 = dx * dx + dz * dz;
    if (fabsf(dy) <= 72.f && d2 <= best_d2 && items_has_los(sim, eye, c, -1)) {
      best_d2 = d2;
      best_ord = cur_ord;
    }
  }
  return best_ord;
}

static void detonate_c2_door(struct swat3_sim *sim, int door_idx)
{
  if (!sim || door_idx < 0 || (size_t)door_idx >= sim->ndoors) return;
  struct swat3_door *d = &sim->doors[door_idx];
  if (swat3_door_is_trigger_only(d) || (d->door_flags & SWAT3_DOOR_SLIDING))
    return;
  struct swat3_vec3 m = swat3_door_midpoint(sim, d);
  struct swat3_vec3 b_src = { m.x, m.y + 36.f, m.z };
  emit_detonation_fx(sim, m);
  d->c2_planted = 0;
  d->locked = 0;
  d->door_flags &= (uint8_t)~SWAT3_DOOR_WEDGED;
  d->breached = 1;
  d->target_deg = d->max_deg;
  swat3_ai_notify_event(sim, SWAT3_SA_BREACH_C2, m);
  swat3_ballistics_push_decal(sim, "semtex_blast", SWAT3_MAT_WOOD, 0, m,
                              (struct swat3_vec3){0.f, 1.f, 0.f});
  swat3_sim_push_vfx(sim, SWAT3_VFX_SEMTEX, "semtex_smoke", m,
                     (struct swat3_vec3){0.f, 1.f, 0.f}, 140.f, 38u);
  int roe_hit = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED) continue;
    struct swat3_vec3 ntgt = { n->pos.x, n->pos.y + 44.f, n->pos.z };
    float dx = n->pos.x - m.x, dz = n->pos.z - m.z;
    if (dx * dx + dz * dz <= 180.f * 180.f && fabsf(n->pos.y - m.y) <= 72.f &&
        items_has_los(sim, b_src, ntgt, door_idx)) {
      if (n->role != SWAT3_ROLE_OFFICER) {
        int pre_hp = n->health;
        if (swat3_role_is_noncombatant(n->role) || n->friendly ||
            n->state == SWAT3_NPC_SURRENDERING ||
            n->state == SWAT3_NPC_CUFFED)
          roe_hit = 1;
        n->health -= 45;
        n->stun_sec = fmaxf(n->stun_sec, 4.5f);
        n->morale = 0.0f;
        if (swat3_role_is_noncombatant(n->role) && pre_hp >= 100 && n->health < 100)
          sim->score.hostages_injured++;
        if (n->health <= 0) {
          n->health = 0;
          n->state = SWAT3_NPC_INCAPACITATED;
          n->inj.incap_lethal = 2;
          swat3_sim_drop_npc_weapons(sim, n);
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_DOWN);
          if (n->role == SWAT3_ROLE_SUSPECT && !n->friendly)
            sim->score.suspects_killed++;
          else if (swat3_role_is_noncombatant(n->role)) {
            sim->score.hostages_killed++;
            sim->score.mission_failed = 1;
          }
        } else if (n->state != SWAT3_NPC_CUFFED) {
          n->state = SWAT3_NPC_SURRENDERING;
          swat3_sim_drop_npc_weapons(sim, n);
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_BANG);
        } else {
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_BANG);
        }
      }
    }
  }
  if (roe_hit)
    sim->score.roe_penalties += 25;
  swat3_sim_push_radio(sim, "10-David: C2 detonated - breaching door!");
}

static uint16_t clamp_ticks_u16(double raw_ticks, uint16_t min_ticks,
                                uint16_t max_ticks, uint16_t fallback)
{
  if (!isfinite(raw_ticks) || raw_ticks <= 0.0)
    return fallback;
  if (raw_ticks <= (double)min_ticks)
    return min_ticks;
  if (raw_ticks >= (double)max_ticks)
    return max_ticks;
  return (uint16_t)lround(raw_ticks);
}

int swat3_items_spawn_thrown_ex(struct swat3_sim *sim, int kind, int owner_slot,
                                struct swat3_vec3 pos, struct swat3_vec3 dir,
                                float speed, float gravity_scale, uint16_t fuse_ticks)
{
  if (!sim) return -1;
  size_t slot = SWAT3_MAX_THROWN;
  for (size_t i = 0; i < SWAT3_MAX_THROWN; i++) {
    if (!sim->thrown[i].active) { slot = i; break; }
  }
  if (slot >= SWAT3_MAX_THROWN)
    return -1;
  struct swat3_vec3 spawn_pos = { pos.x + dir.x * 14.f, pos.y, pos.z + dir.z * 14.f };
  if (!items_has_los(sim, pos, spawn_pos, -1)) {
    struct swat3_vec3 near_pos = { pos.x + dir.x * 2.f, pos.y, pos.z + dir.z * 2.f };
    spawn_pos = items_has_los(sim, pos, near_pos, -1) ? near_pos : pos;
  }
  struct swat3_thrown_item *ti = &sim->thrown[slot];
  memset(ti, 0, sizeof *ti);
  ti->active = 1;
  ti->kind = (uint8_t)kind;
  ti->owner_slot = (uint8_t)(owner_slot >= 0 ? owner_slot : 0);
  if (isfinite(gravity_scale) && gravity_scale > 0.0f && fabsf(gravity_scale - 1.0f) > 0.01f) {
    long pct = lroundf(gravity_scale * 100.0f);
    if (pct < 1) pct = 1;
    else if (pct > 255) pct = 255;
    ti->pad0 = (uint8_t)pct;
  }
  ti->pos = spawn_pos;
  sim->thrown_render[slot].prev_pos = spawn_pos;
  sim->thrown_render[slot].spawned = 1;
  ti->vel = (struct swat3_vec3){ dir.x * speed, dir.y * speed + 3.0f, dir.z * speed };
  ti->fuse_ticks = fuse_ticks ? fuse_ticks : 1u;
  if (sim->nthrown <= slot) sim->nthrown = slot + 1;
  return 0;
}

static int spawn_thrown_item(struct swat3_sim *sim, int kind,
                             int owner_slot, struct swat3_vec3 eye,
                             float yaw_rad, float pitch_rad)
{
  float cp = cosf(pitch_rad), sp = sinf(pitch_rad);
  struct swat3_vec3 dir = { cosf(yaw_rad) * cp, sp, sinf(yaw_rad) * cp };
  float throw_dist = (isfinite(sim->ballistics.cfg.throw_distance) &&
                      sim->ballistics.cfg.throw_distance > 10.f)
                     ? sim->ballistics.cfg.throw_distance : 300.f;
  float speed = throw_dist / 28.f;
  float delay_ms = (kind == SWAT3_UTIL_CSGAS) ? sim->ballistics.cfg.gas_delay_ms
                                              : sim->ballistics.cfg.flashbang_delay_ms;
  uint16_t fb_fuse = (kind == SWAT3_UTIL_CSGAS) ? 60u : 15u;
  uint16_t fuse = clamp_ticks_u16(((double)delay_ms / 1000.0) * (double)SWAT3_TICK_RATE_HZ,
                                  5u, 1800u, fb_fuse);
  return swat3_items_spawn_thrown_ex(sim, kind, owner_slot, eye, dir, speed, 1.0f, fuse);
}

int swat3_items_optiwand_camera(const struct swat3_sim *sim, int slot,
                                struct swat3_vec3 eye, float yaw_rad,
                                struct swat3_vec3 *out_pos,
                                float *out_yaw_rad)
{
  if (!sim || !out_pos || !out_yaw_rad) return 0;
  struct swat3_kit *kit = NULL;
  struct swat3_vec3 apos = {0};
  if (!resolve_actor((struct swat3_sim *)sim, slot, &kit, NULL, &apos, NULL, NULL, NULL) ||
      !kit || !kit->optiwand_active)
    return 0;

  int di = find_nearest_door(sim, apos, eye, 96.f, 0, 1);
  if (di >= 0) {
    const struct swat3_door *d = &sim->doors[di];
    struct swat3_vec3 m = swat3_door_midpoint(sim, d);
    float vx = d->latch.x - d->hinge.x, vz = d->latch.z - d->hinge.z;
    float len = sqrtf(vx * vx + vz * vz);
    if (len > 1.f) {
      float nx = -vz / len, nz = vx / len;
      if (nx * (m.x - apos.x) + nz * (m.z - apos.z) < 0.f) {
        nx = -nx;
        nz = -nz;
      }
      struct swat3_vec3 base = { m.x, d->hinge.y + 10.f, m.z };
      struct swat3_vec3 cand = { m.x + nx * 18.f, d->hinge.y + 10.f, m.z + nz * 18.f };
      if (!items_has_los(sim, base, cand, di)) {
        struct swat3_vec3 near_c = { m.x + nx * 6.f, d->hinge.y + 10.f, m.z + nz * 6.f };
        cand = items_has_los(sim, base, near_c, di) ? near_c : base;
      }
      *out_pos = cand;
      *out_yaw_rad = atan2f(nz, nx);
      return 1;
    }
  }
  const float dx = cosf(yaw_rad), dz = sinf(yaw_rad);
  float distance = 22.f;
  const struct swat3_vec3 desired = { eye.x + dx * distance, eye.y, eye.z + dz * distance };
  if (!items_has_los(sim, eye, desired, -1)) {
    float clear = 0.f, blocked = distance;
    for (int i = 0; i < 7; i++) {
      const float mid = (clear + blocked) * 0.5f;
      const struct swat3_vec3 probe = { eye.x + dx * mid, eye.y, eye.z + dz * mid };
      if (items_has_los(sim, eye, probe, -1))
        clear = mid;
      else
        blocked = mid;
    }
    /* Cover the door LOS test's 0.5% endpoint tolerance over the 22-unit ray. */
    distance = fmaxf(0.f, clear - 0.125f);
  }
  *out_pos = (struct swat3_vec3){ eye.x + dx * distance, eye.y, eye.z + dz * distance };
  *out_yaw_rad = yaw_rad;
  return 1;
}

int swat3_items_deploy_wedge(struct swat3_sim *sim, int owner_slot)
{
  if (!sim)
    return -1;
  struct swat3_kit *kit = NULL;
  struct swat3_vec3 pos = {0}, eye = {0};
  if (!resolve_actor(sim, owner_slot, &kit, NULL, &pos, NULL, NULL, &eye) || !kit)
    return -1;
  if ((kit->wedges & 0x7fu) == 0u)
    return -1;
  int di = find_nearest_door(sim, pos, eye, 96.f, 0, 1);
  if (di < 0 || (size_t)di >= sim->ndoors)
    return -1;
  struct swat3_door *d = &sim->doors[di];
  if (d->door_flags & SWAT3_DOOR_WEDGED)
    return -1;
  d->door_flags |= SWAT3_DOOR_WEDGED;
  d->target_deg = 0.0f;
  uint8_t cnt = (uint8_t)(kit->wedges & 0x7fu);
  if (cnt > 0u)
    cnt--;
  kit->wedges = (uint8_t)((kit->wedges & 0x80u) | cnt);
  if (owner_slot == 0)
    swat3_sim_push_radio(sim, "10-David: Door wedged.");
  return 0;
}

static float c2_place_dist(const struct swat3_sim *sim)
{
  float d = sim ? sim->ballistics.cfg.max_door_breach_dist : 120.f;
  if (!isfinite(d) || d <= 0.f) return 120.f;
  if (d < 24.f) return 24.f;
  if (d > 1024.f) return 1024.f;
  return d;
}

static int c2_aims_at_door(const struct swat3_door *door, struct swat3_vec3 eye,
                           float yaw, float pitch)
{
  const float angle = door->open_deg * (3.14159265f / 180.f);
  const float lx = door->latch.x - door->hinge.x;
  const float lz = door->latch.z - door->hinge.z;
  const float vx = lx * cosf(angle) - lz * sinf(angle);
  const float vz = lx * sinf(angle) + lz * cosf(angle);
  const float dx = cosf(yaw) * cosf(pitch);
  const float dz = sinf(yaw) * cosf(pitch);
  const float det = vx * dz - vz * dx;
  if (fabsf(det) <= 1e-4f)
    return 0;

  const float hx = door->hinge.x - eye.x;
  const float hz = door->hinge.z - eye.z;
  const float t = (vx * hz - vz * hx) / det;
  const float u = (dx * hz - dz * hx) / det;
  const float y = eye.y + sinf(pitch) * t;
  return t > 0.01f && u >= -0.05f && u <= 1.05f &&
         y >= door->hinge.y - 4.f && y <= door->hinge.y + 88.f;
}

void swat3_items_step_actor(struct swat3_sim *sim, int owner_slot,
                            uint32_t actions, uint32_t prev_actions)
{
  if (!sim) return;
  struct swat3_kit *kit = NULL;
  struct swat3_vec3 pos = {0}, eye = {0};
  float yaw = 0.f, pitch = 0.f;
  struct swat3_officer_report *report = NULL;
  int alive = resolve_actor(sim, owner_slot, &kit, &report, &pos, &yaw, &pitch, &eye);
  if (!kit) return;
  if (!alive) {
    kit->channel_kind = SWAT3_CHAN_NONE;
    kit->channel_ticks = 0;
    kit->channel_target = -1;
    kit->optiwand_active = 0;
    return;
  }

  /* Keep legacy flashbangs counter synchronized with UTIL_FLASHBANG. */
  kit->util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)(kit->flashbangs < 0 ? 0 :
                                           kit->flashbangs > 16 ? 16 : kit->flashbangs);

  uint32_t pressed = actions & ~prev_actions;

  /* Weapon fire or weapon swap cancels channeling & OptiWand mirror. */
  int cancel_action = (actions & SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE)) != 0u ||
                      (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_SWAP_WEAPON)) != 0u;
  if (cancel_action) {
    kit->channel_kind = SWAT3_CHAN_NONE;
    kit->channel_ticks = 0;
    kit->channel_target = -1;
    kit->optiwand_active = 0;
  }

  /* Active channel progression */
  if (kit->channel_kind != SWAT3_CHAN_NONE) {
    int in_range = 1;
    if ((kit->channel_kind == SWAT3_CHAN_SEMTEX || kit->channel_kind == SWAT3_CHAN_TOOLKIT_DOOR) &&
        kit->channel_target >= 0 && (size_t)kit->channel_target < sim->ndoors) {
      const struct swat3_door *cd = &sim->doors[kit->channel_target];
      if (swat3_door_is_trigger_only(cd) || (cd->door_flags & SWAT3_DOOR_SLIDING)) {
        in_range = 0;
      } else {
        struct swat3_vec3 m = swat3_door_midpoint(sim, cd);
        float dx = m.x - pos.x, dz = m.z - pos.z;
        const int is_c2 = kit->channel_kind == SWAT3_CHAN_SEMTEX;
        float max_d = is_c2 ? c2_place_dist(sim) + 5.f : 125.f;
        const int c2_lost_aim = is_c2 && !(sim->swat4.flags & SWAT4_SIM_ACTIVE) &&
                               !c2_aims_at_door(cd, eye, yaw, pitch);
        if (dx * dx + dz * dz > max_d * max_d ||
            fabsf(m.y - pos.y) > 84.f ||
            fabsf(cd->open_deg) >= 25.f ||
            (is_c2 && (cd->spawnflags & 4u) != 0u) || c2_lost_aim ||
            (kit->channel_kind == SWAT3_CHAN_TOOLKIT_DOOR &&
             !cd->locked && !(cd->door_flags & SWAT3_DOOR_WEDGED)) ||
            !items_has_los(sim, eye, (struct swat3_vec3){ m.x, m.y + 40.f, m.z },
                           kit->channel_target))
          in_range = 0;
      }
    } else if (kit->channel_kind == SWAT3_CHAN_TOOLKIT_DEVICE) {
      uint32_t ent_idx = 0;
      if (kit->channel_target >= 0 && kit->channel_target < 64 &&
          (sim->disarmed_devices & (1ULL << (unsigned)kit->channel_target)) == 0ULL &&
          swat3_items_resolve_device_ordinal(sim, kit->channel_target, &ent_idx)) {
        const struct swat3_scn_entity *e = &sim->scn.entities[ent_idx];
        const struct swat3_scn_submodel *m = &sim->scn.submodels[e->model_idx - 1];
        float cx = 0.5f * (m->bmin.x + m->bmax.x);
        float cy = 0.5f * (m->bmin.y + m->bmax.y);
        float cz = 0.5f * (m->bmin.z + m->bmax.z);
        float dx = cx - pos.x, dz = cz - pos.z;
        if (dx * dx + dz * dz > 125.f * 125.f || fabsf(cy - (pos.y + 40.f)) > 84.f ||
            !items_has_los(sim, eye, (struct swat3_vec3){ cx, cy, cz }, -1))
          in_range = 0;
      } else {
        in_range = 0;
      }
    } else {
      in_range = 0;
    }

    if (!in_range) {
      kit->channel_kind = SWAT3_CHAN_NONE;
      kit->channel_ticks = 0;
      kit->channel_target = -1;
    } else if (kit->channel_ticks > 0) {
      kit->channel_ticks--;
      if (kit->channel_ticks == 0) {
        int tgt = kit->channel_target;
        uint8_t ckind = kit->channel_kind;
        kit->channel_kind = SWAT3_CHAN_NONE;
        kit->channel_target = -1;
        if (ckind == SWAT3_CHAN_SEMTEX && tgt >= 0 && (size_t)tgt < sim->ndoors) {
          struct swat3_door *d = &sim->doors[tgt];
          if (!d->c2_planted && !swat3_door_is_trigger_only(d) &&
              !(d->door_flags & SWAT3_DOOR_SLIDING) &&
              kit->util_counts[SWAT3_UTIL_SEMTEX] > 0 &&
              fabsf(d->open_deg) < 25.f && (d->spawnflags & 4u) == 0u) {
            kit->util_counts[SWAT3_UTIL_SEMTEX]--;
            d->c2_planted = 1;
            if (owner_slot == 0) swat3_sim_push_radio(sim, "10-David: C2 charge set.");
          }
        } else if (ckind == SWAT3_CHAN_TOOLKIT_DOOR && tgt >= 0 && (size_t)tgt < sim->ndoors &&
                   !swat3_door_is_trigger_only(&sim->doors[tgt])) {
          int was_wedged = (sim->doors[tgt].door_flags & SWAT3_DOOR_WEDGED) != 0u;
          sim->doors[tgt].locked = 0;
          sim->doors[tgt].door_flags &= (uint8_t)~SWAT3_DOOR_WEDGED;
          if (was_wedged && (kit->wedges & 0x7fu) < 16u)
            kit->wedges++;
          swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, pos, -1, "PickLockDone");
          if (owner_slot == 0) {
            swat3_sim_push_radio(sim, was_wedged
                                      ? "10-David: Door wedge removed."
                                      : "10-David: Door unlocked quietly.");
          }
        } else if (ckind == SWAT3_CHAN_TOOLKIT_DEVICE && tgt >= 0 && tgt < 64) {
          uint32_t ent_idx = 0;
          if (!(sim->disarmed_devices & (1ULL << (unsigned)tgt)) &&
              swat3_items_resolve_device_ordinal(sim, tgt, &ent_idx)) {
            if (!sim->scene_ready || sim->scene_ready(sim->scene_ctx, ent_idx, 32u, sim->tick)) {
              sim->disarmed_devices |= (1ULL << (unsigned)tgt);
              report->devices++;
              sim->sa.disarmed_devices = sim->disarmed_devices;
              swat3_sim_notify_trigger_entity(sim, ent_idx, 32u);
              if (sim->scene_sink)
                sim->scene_sink(sim->scene_ctx, ent_idx, 32u);
              swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, pos, -1, "disarmed");
              if (owner_slot == 0) swat3_sim_push_radio(sim, "10-David: Device disarmed.");
            }
          }
        }
      }
    }
  }

  /* Select specific utility via bits 29..31 value edge */
  uint8_t max_utils = ((sim->swat4.flags & SWAT4_SIM_ACTIVE) ||
                       kit->stingers > 0u || (kit->wedges & 0x7fu) > 0u)
                    ? (uint8_t)SWAT3_EXT_UTIL_TOTAL
                    : (uint8_t)SWAT3_UTIL_COUNT;
  int cur_sel = SWAT3_ACT_EXT_UTIL_DECODE(actions);
  int old_sel = SWAT3_ACT_EXT_UTIL_DECODE(prev_actions);
  if (cur_sel >= 0 && cur_sel < (int)max_utils && cur_sel != old_sel) {
    kit->active_util = (uint8_t)cur_sel;
    kit->optiwand_active = 0;
  }
  if (pressed & SWAT3_ACT_EXT_UTIL_NEXT) {
    kit->active_util = (uint8_t)((kit->active_util + 1u) % max_utils);
    kit->optiwand_active = 0;
  }

  if (cancel_action || !(pressed & SWAT3_ACT_EXT_UTIL_USE))
    return;

  unsigned u = (kit->active_util < max_utils) ? (unsigned)kit->active_util : 0u;
  switch (u) {
  case SWAT3_UTIL_FLASHBANG:
    if (kit->util_counts[SWAT3_UTIL_FLASHBANG] > 0 &&
        spawn_thrown_item(sim, SWAT3_UTIL_FLASHBANG, owner_slot, eye, yaw, pitch) == 0) {
      kit->util_counts[SWAT3_UTIL_FLASHBANG]--;
      kit->flashbangs = (int)kit->util_counts[SWAT3_UTIL_FLASHBANG];
      swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, eye, -1, "fb_throw");
      if (owner_slot == 0) swat3_sim_push_radio(sim, "10-David: Frag/Flash out!");
    }
    break;
  case SWAT3_UTIL_CSGAS:
    if (kit->util_counts[SWAT3_UTIL_CSGAS] > 0 &&
        spawn_thrown_item(sim, SWAT3_UTIL_CSGAS, owner_slot, eye, yaw, pitch) == 0) {
      kit->util_counts[SWAT3_UTIL_CSGAS]--;
      if (owner_slot == 0) swat3_sim_push_radio(sim, "10-David: Deploying CS Gas!");
    }
    break;
  case SWAT3_UTIL_CHEMLITE:
    if (kit->util_counts[SWAT3_UTIL_CHEMLITE] > 0) {
      kit->util_counts[SWAT3_UTIL_CHEMLITE]--;
      float cp = cosf(pitch);
      struct swat3_vec3 dir = { cosf(yaw) * cp, sinf(pitch), sinf(yaw) * cp };
      if (swat3_items_spawn_thrown_ex(sim, SWAT3_UTIL_CHEMLITE, owner_slot,
                                      eye, dir, 8.5f, 1.f, 24u) < 0)
        drop_chemlite(sim, pos);
    }
    break;
  case SWAT3_UTIL_SEMTEX: {
    int planted_di = -1;
    float best_d2 = 240.f * 240.f;
    for (size_t i = 0; i < sim->ndoors; i++) {
      if (!sim->doors[i].c2_planted || swat3_door_is_deleted(&sim->doors[i])) continue;
      struct swat3_vec3 m = swat3_door_midpoint(sim, &sim->doors[i]);
      if (fabsf(m.y - pos.y) > 72.f) continue;
      float dx = m.x - pos.x, dz = m.z - pos.z;
      float d2 = dx * dx + dz * dz;
      if (d2 <= best_d2 &&
          items_has_los(sim, eye, (struct swat3_vec3){ m.x, m.y + 40.f, m.z }, (int)i)) {
        best_d2 = d2;
        planted_di = (int)i;
      }
    }
    if (planted_di >= 0) {
      detonate_c2_door(sim, planted_di);
      break;
    }
    int di = find_nearest_door(sim, pos, eye, c2_place_dist(sim), 0, 1);
    if (di >= 0) {
      struct swat3_door *d = &sim->doors[di];
      if ((d->spawnflags & 4u) != 0) {
        if (owner_slot == 0) swat3_sim_push_radio(sim, "10-David: Door cannot take C2 charge.");
      } else if (kit->util_counts[SWAT3_UTIL_SEMTEX] > 0 && kit->channel_kind == SWAT3_CHAN_NONE) {
        kit->channel_kind = SWAT3_CHAN_SEMTEX;
        kit->channel_target = (int16_t)di;
        kit->channel_ticks = clamp_ticks_u16(
            (double)sim->ballistics.cfg.c2_apply_time * (double)SWAT3_TICK_RATE_HZ,
            1u, 1800u, 75u);
      }
    }
    break;
  }
  case SWAT3_UTIL_TOOLKIT: {
    int di = find_nearest_door(sim, pos, eye, 96.f, 1, 1);
    if (di >= 0 && kit->channel_kind == SWAT3_CHAN_NONE) {
      kit->channel_kind = SWAT3_CHAN_TOOLKIT_DOOR;
      kit->channel_target = (int16_t)di;
      kit->channel_ticks = clamp_ticks_u16(
          (double)sim->ballistics.cfg.toolkit_time * (double)SWAT3_TICK_RATE_HZ,
          1u, 1800u, 150u);
      swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, pos, -1, "Picklock");
    } else {
      int ei = find_nearest_device(sim, pos, eye, 96.f);
      if (ei >= 0 && kit->channel_kind == SWAT3_CHAN_NONE) {
        kit->channel_kind = SWAT3_CHAN_TOOLKIT_DEVICE;
        kit->channel_target = (int16_t)ei;
        kit->channel_ticks = clamp_ticks_u16(
            (double)sim->ballistics.cfg.toolkit_time * (double)SWAT3_TICK_RATE_HZ,
            1u, 1800u, 150u);
        swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, pos, -1, "Picklock");
      }
    }
    break;
  }
  case SWAT3_UTIL_HANDCUFFS:
    if (kit->util_counts[SWAT3_UTIL_HANDCUFFS] == 0) break;
    for (size_t i = 0; i < sim->nnpcs; i++) {
      struct swat3_npc *n = &sim->npcs[i];
      if (!n->active || n->role == SWAT3_ROLE_OFFICER || n->state != SWAT3_NPC_SURRENDERING)
        continue;
      float dx = n->pos.x - pos.x, dy = n->pos.y - pos.y, dz = n->pos.z - pos.z;
      if (fabsf(dy) <= 72.f && dx * dx + dz * dz <= 92.f * 92.f &&
          items_has_los(sim, eye, (struct swat3_vec3){ n->pos.x, n->pos.y + 44.f, n->pos.z }, -1)) {
        swat3_sim_restrain_contact(sim, n, report);
        if (kit->util_counts[SWAT3_UTIL_HANDCUFFS] > 0)
          kit->util_counts[SWAT3_UTIL_HANDCUFFS]--;
        if (owner_slot == 0)
          swat3_sim_push_radio(sim, "10-David to TOC: Subject cuffed and ready for evac.");
        break;
      }
    }
    break;
  case SWAT3_UTIL_OPTIWAND:
    kit->optiwand_active = !kit->optiwand_active;
    break;
  case SWAT3_EXT_UTIL_STINGER:
    if (kit->stingers > 0 &&
        spawn_thrown_item(sim, SWAT3_EXT_UTIL_STINGER, owner_slot, eye, yaw, pitch) == 0) {
      kit->stingers--;
      if (owner_slot == 0) swat3_sim_push_radio(sim, "10-David: Deploying Stinger!");
    }
    break;
  case SWAT3_EXT_UTIL_WEDGE:
    (void)swat3_items_deploy_wedge(sim, owner_slot);
    break;
  default:
    break;
  }
}

static float items_floor_y(const struct swat3_sim *sim, float x, float y_ref, float z)
{
  const struct swat3_scn *scn = sim ? &sim->scn : NULL;
  if (!scn || !scn->polys || scn->npolys == 0 || !scn->planes ||
      !scn->verts || scn->nverts == 0 || !scn->indices || scn->ncorners == 0)
    return 0.0f;
  float best_y = -1e9f;
  const uint32_t count = scn->npolys;
  for (uint32_t i = 0; i < count;) {
    uint32_t end = count;
    if (sim->trace_blocks) {
      if (count - i > SWAT3_TRACE_BLOCK_FACES)
        end = i + SWAT3_TRACE_BLOCK_FACES;
      if (!swat3_ballistics_block_column(sim, i / SWAT3_TRACE_BLOCK_FACES,
                                         x, z, best_y, y_ref + 4.0f, 2.0f, 4.0f)) {
        i = end;
        continue;
      }
    }
    for (; i < end; i++) {
      const struct swat3_scn_poly *p = &scn->polys[i];
      if (p->num_verts < 3 || p->plane_idx >= scn->nplanes || items_poly_is_nonblocking(sim, i))
        continue;
      if ((uint64_t)p->first_corner + p->num_verts > scn->ncorners)
        continue;
      const struct swat3_plane *pl = &scn->planes[p->plane_idx];
      if (pl->ny < 0.65f)
        continue;
      int valid = 1;
      for (uint16_t k = 0; k < p->num_verts; k++) {
        if (scn->indices[p->first_corner + k] >= scn->nverts) {
          valid = 0;
          break;
        }
      }
      if (!valid)
        continue;
      float py = (pl->dist - pl->nx * x - pl->nz * z) / pl->ny;
      if (isfinite(py) && py <= y_ref + 4.0f && py > best_y &&
          i_point_in_poly3d((struct swat3_vec3){ x, py, z }, pl, p,
                            scn->verts, scn->nverts, scn->indices, scn->ncorners, 2.0f))
        best_y = py;
    }
  }
  return (best_y > -1e8f) ? best_y : 0.0f;
}

static int items_hit_wall(const struct swat3_sim *sim, struct swat3_vec3 cur,
                          struct swat3_vec3 nxt, struct swat3_vec3 *out_nrm)
{
  const struct swat3_scn *scn = sim ? &sim->scn : NULL;
  if (!scn || !scn->polys || scn->npolys == 0 || !scn->planes || !scn->verts || !scn->indices)
    return 0;
  int found = 0;
  float best_t = 2.0f;
  struct swat3_vec3 best_nrm = {0};
  struct swat3_trace_query q;
  const struct swat3_vec3 delta = { nxt.x - cur.x, nxt.y - cur.y, nxt.z - cur.z };
  swat3_ballistics_query_ray(sim, cur, delta, 1.0f, &q);
  const uint32_t count = scn->npolys;
  for (uint32_t i = 0; i < count;) {
    uint32_t end = count;
    if (q.active) {
      if (count - i > SWAT3_TRACE_BLOCK_FACES)
        end = i + SWAT3_TRACE_BLOCK_FACES;
      const double t_lim = best_t < 1.0f ? (double)best_t : 1.0;
      if (!swat3_ballistics_block_hit(sim, i / SWAT3_TRACE_BLOCK_FACES, &q, 0.0, t_lim, 1.5f)) {
        i = end;
        continue;
      }
    }
    for (; i < end; i++) {
      const struct swat3_scn_poly *p = &scn->polys[i];
      if (p->num_verts < 3 || p->plane_idx >= scn->nplanes || items_poly_is_nonblocking(sim, i))
        continue;
      const struct swat3_plane *pl = &scn->planes[p->plane_idx];
      float d0 = pl->nx * cur.x + pl->ny * cur.y + pl->nz * cur.z - pl->dist;
      float d1 = pl->nx * nxt.x + pl->ny * nxt.y + pl->nz * nxt.z - pl->dist;
      int hit = 0;
      if (fabsf(pl->ny) < 0.65f) {
        hit = (d0 >= 0.0f && d1 < d0 && d1 < 2.0f) ||
              (d0 <= 0.0f && d1 > d0 && d1 > -2.0f);
      } else if (pl->ny <= -0.65f) {
        hit = (d0 >= 0.0f && d1 < d0 && d1 < 2.0f) ||
              (d0 <= 0.0f && d1 > d0 && d1 > -2.0f && nxt.y > cur.y);
      } else {
        hit = (nxt.y > cur.y && d0 <= 0.0f && d1 > -2.0f);
      }
      if (hit) {
        float denom = d0 - d1;
        float t = (fabsf(denom) > 1e-5f) ? (d0 / denom) : 0.0f;
        if (t < 0.0f) t = 0.0f;
        else if (t > 1.0f) t = 1.0f;
        struct swat3_vec3 hp = {
          cur.x + (nxt.x - cur.x) * t,
          cur.y + (nxt.y - cur.y) * t,
          cur.z + (nxt.z - cur.z) * t
        };
        if (t < best_t &&
            i_point_in_poly3d(hp, pl, p, scn->verts, scn->nverts,
                              scn->indices, scn->ncorners, 1.5f)) {
          float sgn = (d0 < 0.0f) ? -1.0f : 1.0f;
          best_t = t;
          best_nrm = (struct swat3_vec3){ pl->nx * sgn, pl->ny * sgn, pl->nz * sgn };
          found = 1;
        }
      }
    }
  }
  if (found && out_nrm)
    *out_nrm = best_nrm;
  return found;
}

static int items_hit_door(const struct swat3_sim *sim, struct swat3_vec3 cur,
                          struct swat3_vec3 nxt, struct swat3_vec3 *out_nrm)
{
  if (!sim)
    return 0;
  int found = 0;
  float best_t = 2.0f;
  struct swat3_vec3 best_nrm = {0};
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d))
      continue;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      float ts = 2.0f;
      struct swat3_vec3 ns = {0};
      if (swat3_door_sliding_segment_hit(sim, d, cur, nxt, &ts, &ns) && ts < best_t) {
        best_t = ts;
        best_nrm = ns;
        found = 1;
      }
      continue;
    }
    if (d->breached && fabsf(d->target_deg) > 35.f)
      continue;
    if ((cur.y < d->hinge.y - 4.f && nxt.y < d->hinge.y - 4.f) ||
        (cur.y > d->hinge.y + 88.f && nxt.y > d->hinge.y + 88.f))
      continue;
    float vx0 = d->latch.x - d->hinge.x;
    float vz0 = d->latch.z - d->hinge.z;
    float rad = d->open_deg * (3.14159265f / 180.0f);
    float ca = cosf(rad), sa = sinf(rad);
    float vx = vx0 * ca - vz0 * sa;
    float vz = vx0 * sa + vz0 * ca;
    float len = hypotf(vx, vz);
    if (len < 1.f)
      continue;
    float tx = vx / len, tz = vz / len;
    float nx = -tz, nz = tx;
    float s0 = (cur.x - d->hinge.x) * nx + (cur.z - d->hinge.z) * nz;
    float s1 = (nxt.x - d->hinge.x) * nx + (nxt.z - d->hinge.z) * nz;
    if ((s0 >= 0.f && s1 < s0 && s1 < 2.5f) ||
        (s0 <= 0.f && s1 > s0 && s1 > -2.5f)) {
      float denom = s0 - s1;
      float t = (fabsf(denom) > 1e-5f) ? (s0 / denom) : 0.f;
      if (t < 0.f) t = 0.f;
      else if (t > 1.f) t = 1.f;
      float hx = cur.x + (nxt.x - cur.x) * t;
      float hy = cur.y + (nxt.y - cur.y) * t;
      float hz = cur.z + (nxt.z - cur.z) * t;
      float proj = (hx - d->hinge.x) * tx + (hz - d->hinge.z) * tz;
      if (t < best_t && proj >= -3.f && proj <= len + 3.f &&
          hy >= d->hinge.y - 4.f && hy <= d->hinge.y + 88.f) {
        if (s0 < 0.f) {
          nx = -nx;
          nz = -nz;
        }
        best_t = t;
        best_nrm = (struct swat3_vec3){ nx, 0.f, nz };
        found = 1;
      }
    }
  }
  if (found && out_nrm)
    *out_nrm = best_nrm;
  return found;
}

void swat3_items_step_world(struct swat3_sim *sim)
{
  if (!sim) return;

  /* 1. Step thrown projectiles */
  for (size_t i = 0; i < SWAT3_MAX_THROWN; i++) {
    struct swat3_thrown_item *ti = &sim->thrown[i];
    if (!ti->active) continue;
    struct swat3_vec3 nxt = {
      ti->pos.x + ti->vel.x,
      ti->pos.y + ti->vel.y,
      ti->pos.z + ti->vel.z
    };
    float gscale = ti->pad0 ? ((float)ti->pad0 / 100.0f) : 1.0f;
    ti->vel.y -= 0.45f * gscale;

    /* Bounce off blocking SCN walls/ceilings before advancing */
    struct swat3_vec3 wnrm = {0};
    if (sim->loaded == 1 && items_hit_wall(sim, ti->pos, nxt, &wnrm)) {
      float vn = ti->vel.x * wnrm.x + ti->vel.y * wnrm.y + ti->vel.z * wnrm.z;
      if (vn < 0.f) {
        ti->vel.x = (ti->vel.x - 2.f * vn * wnrm.x) * 0.35f;
        ti->vel.y = (ti->vel.y - 2.f * vn * wnrm.y) * 0.35f;
        ti->vel.z = (ti->vel.z - 2.f * vn * wnrm.z) * 0.35f;
      } else {
        ti->vel.x *= 0.35f;
        ti->vel.y *= 0.35f;
        ti->vel.z *= 0.35f;
      }
      nxt = ti->pos;
    }

    /* Bounce gently off door panels across full panel segment */
    struct swat3_vec3 dnrm = {0};
    if (items_hit_door(sim, ti->pos, nxt, &dnrm)) {
      float vn = ti->vel.x * dnrm.x + ti->vel.z * dnrm.z;
      if (vn < 0.f) {
        ti->vel.x = (ti->vel.x - 2.f * vn * dnrm.x) * 0.35f;
        ti->vel.z = (ti->vel.z - 2.f * vn * dnrm.z) * 0.35f;
      } else {
        ti->vel.x *= 0.35f;
        ti->vel.z *= 0.35f;
      }
      nxt.x = ti->pos.x;
      nxt.z = ti->pos.z;
    }

    float floor_y = (sim->loaded == 1)
                  ? items_floor_y(sim, nxt.x, ti->pos.y, nxt.z) : 0.0f;
    if (nxt.y <= floor_y + 2.f &&
        (sim->loaded != 1 || floor_y + 2.f <= ti->pos.y + 0.5f ||
         !items_hit_wall(sim, ti->pos,
                         (struct swat3_vec3){ nxt.x, floor_y + 2.f, nxt.z }, NULL))) {
      nxt.y = floor_y + 2.f;
      ti->vel.x *= 0.45f;
      ti->vel.z *= 0.45f;
      ti->vel.y = 0.f;
    }
    sim->thrown_render[i].prev_pos = sim->thrown_render[i].spawned ? nxt : ti->pos;
    sim->thrown_render[i].spawned = 0;
    ti->pos = nxt;
    if (ti->fuse_ticks > 0) ti->fuse_ticks--;
    if (ti->fuse_ticks == 0 ||
        (ti->kind == SWAT3_UTIL_CHEMLITE && ti->vel.y == 0.f &&
         fabsf(ti->vel.x) + fabsf(ti->vel.z) < 4.f)) {
      struct swat3_vec3 bpos = ti->pos;
      unsigned k = (unsigned)ti->kind;
      ti->active = 0;
      if (k == SWAT3_UTIL_CHEMLITE) drop_chemlite(sim, bpos);
      else if (k == SWAT3_UTIL_CSGAS) swat3_items_spawn_gas(sim, bpos);
      else if (k == SWAT3_EXT_UTIL_STINGER) swat3_items_detonate_stinger(sim, bpos);
      else swat3_items_detonate_flashbang(sim, bpos);
    }
  }

  /* 2. Step CS gas clouds & cough suppression */
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].inj.gas_ticks > 0)
      sim->npcs[i].inj.gas_ticks--;
  }
  if (sim->player.inj.gas_ticks > 0)
    sim->player.inj.gas_ticks--;

  for (size_t ci = 0; ci < SWAT3_MAX_GAS_CLOUDS; ci++) {
    struct swat3_gas_cloud *gc = &sim->gas_clouds[ci];
    if (!gc->active) continue;
    float r2 = gc->radius * gc->radius;
    struct swat3_vec3 g_src = { gc->pos.x, gc->pos.y + 24.f, gc->pos.z };
    for (size_t i = 0; i < sim->nnpcs; i++) {
      struct swat3_npc *n = &sim->npcs[i];
      if (!n->active || n->role == SWAT3_ROLE_OFFICER || n->gas_immune ||
          n->state == SWAT3_NPC_CUFFED || n->state == SWAT3_NPC_INCAPACITATED)
        continue;
      struct swat3_vec3 ntgt = { n->pos.x, n->pos.y + 44.f, n->pos.z };
      float dx = n->pos.x - gc->pos.x, dz = n->pos.z - gc->pos.z;
      if (dx * dx + dz * dz <= r2 && fabsf(n->pos.y - gc->pos.y) <= 84.f &&
          items_has_los(sim, g_src, ntgt, -1)) {
        int was_gas = n->inj.gas_ticks;
        n->inj.gas_ticks = (gc->pad0[0] == 1u) ? 90 : 45;
        n->stun_sec = fmaxf(n->stun_sec, (gc->pad0[0] == 1u) ? 2.5f : 1.5f);
        if (was_gas == 0)
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_GAS);
        n->morale -= (gc->pad0[0] == 1u) ? 0.06f : 0.025f;
        if (n->morale < 0.f) n->morale = 0.f;
        n->ai_flags = (uint8_t)((n->ai_flags & ~SWAT3_AI_FLAG_ANIM_EV_MASK) |
                                (3u << SWAT3_AI_FLAG_ANIM_EV_SHIFT));
        if (n->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER ||
            n->ai_mode == SWAT3_AI_MODE_HIDING ||
            n->ai_mode == SWAT3_AI_MODE_FAKE_SURRENDER) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
          n->ai_target_p1 = 0u;
          n->ai_timer = 0u;
          n->crouched = 0u;
        }
        if (n->morale < 0.35f && n->state != SWAT3_NPC_SURRENDERING) {
          n->state = SWAT3_NPC_SURRENDERING;
          swat3_sim_drop_npc_weapons(sim, n);
        }
      }
    }
    if (gc->ticks_left > 0) gc->ticks_left--;
    if (gc->ticks_left == 0) gc->active = 0;
  }
}
