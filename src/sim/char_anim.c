/* SPDX-License-Identifier: GPL-3.0-or-later */
/* char_anim: 12-class *_data.dat animation catalog, bounded LRU GSA cache,
 * and contextual pose selection/transition timing for character meshes. */
#include "sim/char_anim.h"

#include "core/log.h"
#include "fmt/mission.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct {
  const char *prefix;
  uint16_t bones;
} k_anim_classes[SWAT3_ACLS_COUNT] = {
  {"BF1", 34u},
  {"BG1", 37u},
  {"BG2", 37u},
  {"BG3", 37u},
  {"FH1", 34u},
  {"FH2", 34u},
  {"KID", 40u},
  {"MH1", 37u},
  {"MH2", 37u},
  {"PRH", 34u},
  {"SWT", 52u},
  {"TAC", 37u}
};

static char ca_lo(char ch)
{
  return (ch >= 'A' && ch <= 'Z') ? (char)(ch + ('a' - 'A')) : ch;
}

static int ca_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (ca_lo(*a) != ca_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int ca_istarts_with(const char *s, const char *prefix)
{
  if (!s || !prefix)
    return 0;
  while (*prefix) {
    if (ca_lo(*s) != ca_lo(*prefix))
      return 0;
    s++;
    prefix++;
  }
  return 1;
}

static void ca_copy(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0u)
    return;
  if (!src || strcmp(src, "0") == 0) {
    dst[0] = '\0';
    return;
  }
  size_t n = strlen(src);
  if (n >= cap)
    n = cap - 1u;
  if (n > 0u)
    memcpy(dst, src, n);
  dst[n] = '\0';
}

const char *swat3_anim_class_prefix(int cls_idx)
{
  if (cls_idx < 0 || cls_idx >= SWAT3_ACLS_COUNT)
    return NULL;
  return k_anim_classes[cls_idx].prefix;
}

int swat3_anim_class_from_prefix(const char *s)
{
  if (!s || !s[0] || !s[1] || !s[2])
    return -1;
  char c3 = s[3];
  if (c3 != '\0' && c3 != '_' && c3 != '.')
    return -1;
  for (int i = 0; i < SWAT3_ACLS_COUNT; i++) {
    const char *p = k_anim_classes[i].prefix;
    if (ca_lo(s[0]) == ca_lo(p[0]) &&
        ca_lo(s[1]) == ca_lo(p[1]) &&
        ca_lo(s[2]) == ca_lo(p[2]))
      return i;
  }
  return -1;
}

static int parse_u8_clamped(const char *s, uint8_t *out)
{
  if (!s || !*s)
    return 0;
  char *end = NULL;
  long v = strtol(s, &end, 10);
  if (!end || end == s || *end != '\0')
    return 0;
  if (v < 0) v = 0;
  if (v > 255) v = 255;
  *out = (uint8_t)v;
  return 1;
}

static enum swat3_anim_region parse_region(const char *s)
{
  if (ca_ieq(s, "lower"))
    return SWAT3_AREG_LOWER;
  if (ca_ieq(s, "upper"))
    return SWAT3_AREG_UPPER;
  return SWAT3_AREG_FULL;
}

static int ensure_trans_cap(struct swat3_anim_class_data *cd)
{
  if (cd->ntrans < cd->cap_trans)
    return 0;
  size_t nc = cd->cap_trans ? cd->cap_trans * 2u : 16u;
  struct swat3_anim_trans *p = realloc(cd->trans, nc * sizeof *p);
  if (!p)
    return -1;
  cd->trans = p;
  cd->cap_trans = nc;
  return 0;
}

static int ensure_inv_cap(struct swat3_anim_class_data *cd)
{
  if (cd->ninv < cd->cap_inv)
    return 0;
  size_t nc = cd->cap_inv ? cd->cap_inv * 2u : 16u;
  struct swat3_anim_inv *p = realloc(cd->inv, nc * sizeof *p);
  if (!p)
    return -1;
  cd->inv = p;
  cd->cap_inv = nc;
  return 0;
}

static int ensure_anim_cap(struct swat3_anim_class_data *cd)
{
  if (cd->nanims < cd->cap_anims)
    return 0;
  size_t nc = cd->cap_anims ? cd->cap_anims * 2u : 64u;
  struct swat3_anim_def *p = realloc(cd->anims, nc * sizeof *p);
  if (!p)
    return -1;
  cd->anims = p;
  cd->cap_anims = nc;
  return 0;
}

static int ensure_state_cap(struct swat3_anim_class_data *cd)
{
  if (cd->nstates < cd->cap_states)
    return 0;
  size_t nc = cd->cap_states ? cd->cap_states * 2u : 64u;
  struct swat3_anim_state_row *p = realloc(cd->states, nc * sizeof *p);
  if (!p)
    return -1;
  cd->states = p;
  cd->cap_states = nc;
  return 0;
}

static void parse_trans_row(struct swat3_anim_class_data *cd,
                            const char *const *f, size_t nf)
{
  if (nf < 3u)
    return;
  char *end = NULL;
  float sec = strtof(f[2], &end);
  if (!end || end == f[2] || *end != '\0' || !isfinite(sec) || sec < 0.f || sec > 10.f)
    return;
  if (ca_ieq(f[0], "default") && ca_ieq(f[1], "default")) {
    cd->default_transition = sec;
    return;
  }
  for (size_t i = 0; i < cd->ntrans; i++) {
    if (ca_ieq(cd->trans[i].from, f[0]) && ca_ieq(cd->trans[i].to, f[1])) {
      cd->trans[i].seconds = sec;
      return;
    }
  }
  if (ensure_trans_cap(cd) != 0)
    return;
  struct swat3_anim_trans *tr = &cd->trans[cd->ntrans++];
  memset(tr, 0, sizeof *tr);
  ca_copy(tr->from, sizeof tr->from, f[0]);
  ca_copy(tr->to, sizeof tr->to, f[1]);
  tr->seconds = sec;
}

static void parse_inv_row(struct swat3_anim_class_data *cd,
                          const char *const *f, size_t nf)
{
  if (nf < 12u)
    return;
  size_t idx = cd->ninv;
  for (size_t i = 0; i < cd->ninv; i++) {
    if (ca_ieq(cd->inv[i].item, f[0])) {
      idx = i;
      break;
    }
  }
  if (idx == cd->ninv) {
    if (ensure_inv_cap(cd) != 0)
      return;
    memset(&cd->inv[cd->ninv], 0, sizeof cd->inv[0]);
    cd->ninv++;
  }
  struct swat3_anim_inv *iv = &cd->inv[idx];
  ca_copy(iv->item, sizeof iv->item, f[0]);
  ca_copy(iv->take_out, sizeof iv->take_out, f[1]);
  ca_copy(iv->put_away, sizeof iv->put_away, f[2]);
  ca_copy(iv->aim_low, sizeof iv->aim_low, f[3]);
  ca_copy(iv->aim_high, sizeof iv->aim_high, f[4]);
  ca_copy(iv->use_low, sizeof iv->use_low, f[5]);
  ca_copy(iv->use_med, sizeof iv->use_med, f[6]);
  ca_copy(iv->use_high, sizeof iv->use_high, f[7]);
  ca_copy(iv->reload, sizeof iv->reload, f[11]);
  ca_copy(iv->speed_reload, sizeof iv->speed_reload, nf >= 13u ? f[12] : f[11]);
}

static void parse_anim_row(struct swat3_anim_class_data *cd,
                           const char *const *f, size_t nf)
{
  if (nf < 3u || !f[0] || !f[0][0])
    return;
  size_t idx = cd->nanims;
  for (size_t i = 0; i < cd->nanims; i++) {
    if (ca_ieq(cd->anims[i].name, f[0])) {
      idx = i;
      break;
    }
  }
  if (idx == cd->nanims) {
    if (ensure_anim_cap(cd) != 0)
      return;
    memset(&cd->anims[cd->nanims], 0, sizeof cd->anims[0]);
    cd->nanims++;
  }
  struct swat3_anim_def *ad = &cd->anims[idx];
  ca_copy(ad->name, sizeof ad->name, f[0]);
  ca_copy(ad->next, sizeof ad->next, f[1]);
  ad->region = (uint8_t)parse_region(f[2]);
  if (nf >= 4u)
    (void)parse_u8_clamped(f[3], &ad->type);
  if (nf >= 5u)
    (void)parse_u8_clamped(f[4], &ad->priority);
  if (nf >= 7u)
    ca_copy(ad->sound, sizeof ad->sound, f[6]);
}

static void parse_state_row(struct swat3_anim_class_data *cd,
                            const char *const *f, size_t nf)
{
  if (nf < 3u || !f[0] || !f[0][0])
    return;
  size_t idx = cd->nstates;
  for (size_t i = 0; i < cd->nstates; i++) {
    if (ca_ieq(cd->states[i].state, f[0]) && ca_ieq(cd->states[i].event, f[1])) {
      idx = i;
      break;
    }
  }
  if (idx == cd->nstates) {
    if (ensure_state_cap(cd) != 0)
      return;
    memset(&cd->states[cd->nstates], 0, sizeof cd->states[0]);
    cd->nstates++;
  }
  struct swat3_anim_state_row *sr = &cd->states[idx];
  ca_copy(sr->state, sizeof sr->state, f[0]);
  ca_copy(sr->event, sizeof sr->event, f[1]);
  ca_copy(sr->action, sizeof sr->action, f[2]);
  ca_copy(sr->next_state, sizeof sr->next_state, nf >= 4u ? f[3] : "");
}

struct parse_class_ctx {
  struct swat3_anim_class_data *cd;
};

static int parse_class_data_cb(const char *data, size_t len, void *ctx_ptr)
{
  struct parse_class_ctx *ctx = ctx_ptr;
  struct swat3_anim_class_data *cd = ctx->cd;
  struct swat3_mission_text doc;
  size_t line = 0;
  if (swat3_fmt_parse_mission_text(data, len, SWAT3_CLASS_DATA, &doc, &line) != 0) {
    swat3_log(SWAT3_LOG_WARN, "sim", "ignoring invalid %s class data at line %zu",
              cd->prefix, line);
    return 0;
  }
  cd->loaded = 1u;
  for (size_t bi = 0; bi < doc.nblocks; bi++) {
    const struct swat3_mission_block *blk = &doc.blocks[bi];
    const size_t r0 = blk->first_row;
    const size_t r1 = r0 + blk->nrows;
    for (size_t r = r0; r < r1 && r < doc.nrows; r++) {
      const struct swat3_mission_row *row = &doc.rows[r];
      const char *const *f = doc.fields + row->first_field;
      switch (blk->section) {
      case SWAT3_SECTION_TRANSITIONS:
        parse_trans_row(cd, f, row->nfields);
        break;
      case SWAT3_SECTION_INVENTORY_ITEMS:
        parse_inv_row(cd, f, row->nfields);
        break;
      case SWAT3_SECTION_ANIMATIONS:
        parse_anim_row(cd, f, row->nfields);
        break;
      case SWAT3_SECTION_STATE_TABLE:
        parse_state_row(cd, f, row->nfields);
        break;
      default:
        break;
      }
    }
  }
  swat3_fmt_free_mission_text(&doc);
  return 0;
}

int swat3_anim_catalog_load(struct swat3_anim_catalog *cat, struct swat3_vfs *vfs)
{
  if (!cat)
    return -1;
  memset(cat, 0, sizeof *cat);
  cat->vfs = vfs;
  for (int i = 0; i < SWAT3_ACLS_COUNT; i++) {
    struct swat3_anim_class_data *cd = &cat->classes[i];
    memcpy(cd->prefix, k_anim_classes[i].prefix, 4);
    cd->expected_bones = k_anim_classes[i].bones;
    if (!vfs)
      continue;
    char path[64], mod_name[32];
    uint8_t *buf = NULL;
    size_t len = 0;
    snprintf(path, sizeof path, "swatdata/data/classes/%s_data.dat", cd->prefix);
    int rc = swat3_vfs_slurp(vfs, path, &buf, &len);
    if (rc != 0) {
      snprintf(path, sizeof path, "%s_data.dat", cd->prefix);
      rc = swat3_vfs_slurp_basename(vfs, path, &buf, &len);
    }
    struct parse_class_ctx ctx = { cd };
    if (rc == 0) {
      (void)parse_class_data_cb((const char *)buf, len, &ctx);
      free(buf);
    }
    snprintf(mod_name, sizeof mod_name, "mod%s_data.dat", cd->prefix);
    (void)swat3_vfs_visit_basename(vfs, mod_name, parse_class_data_cb, &ctx);
  }
  return 0;
}

void swat3_anim_catalog_free(struct swat3_anim_catalog *cat)
{
  if (!cat)
    return;
  for (int i = 0; i < SWAT3_ACLS_COUNT; i++) {
    struct swat3_anim_class_data *cd = &cat->classes[i];
    free(cd->trans);
    free(cd->inv);
    free(cd->anims);
    free(cd->states);
  }
  for (size_t i = 0; i < SWAT3_ANIM_CACHE_SLOTS; i++) {
    if (cat->cache[i].occupied && cat->cache[i].valid)
      swat3_fmt_free_gsa(&cat->cache[i].gsa);
  }
  memset(cat, 0, sizeof *cat);
}

int swat3_anim_resolve_class(const struct swat3_anim_catalog *cat,
                             const struct swat3_roster_catalog *roster,
                             int skin_idx, enum swat3_npc_role role,
                             const struct swat3_gsm *gm)
{
  if (!cat || !gm || !gm->bones)
    return -1;
  int cls = -1;
  if (roster && skin_idx >= 0 && (uint32_t)skin_idx < roster->nskins) {
    const struct swat3_skin_def *sk = &roster->skins[skin_idx];
    cls = swat3_anim_class_from_prefix(sk->lod0);
    if (cls < 0)
      cls = swat3_anim_class_from_prefix(sk->id);
  }
  if (cls >= 0 && cat->classes[cls].loaded &&
      gm->nbones == cat->classes[cls].expected_bones)
    return cls;

  int fallback = -1;
  if (gm->nbones == 52u)
    fallback = SWAT3_ACLS_SWT;
  else if (gm->nbones == 40u)
    fallback = SWAT3_ACLS_KID;
  else if (gm->nbones == 37u)
    fallback = swat3_role_is_noncombatant(role) ? SWAT3_ACLS_MH1 : SWAT3_ACLS_TAC;
  else if (gm->nbones == 34u)
    fallback = swat3_role_is_noncombatant(role) ? SWAT3_ACLS_FH1 : SWAT3_ACLS_BF1;

  if (fallback >= 0 && cat->classes[fallback].loaded &&
      gm->nbones == cat->classes[fallback].expected_bones)
    return fallback;
  return -1;
}

const struct swat3_anim_def *swat3_anim_find_anim(const struct swat3_anim_catalog *cat,
                                                  int cls_idx, const char *name)
{
  if (!cat || cls_idx < 0 || cls_idx >= SWAT3_ACLS_COUNT || !name || !*name ||
      strcmp(name, "0") == 0)
    return NULL;
  const struct swat3_anim_class_data *cd = &cat->classes[cls_idx];
  for (size_t i = 0; i < cd->nanims; i++) {
    if (ca_ieq(cd->anims[i].name, name))
      return &cd->anims[i];
  }
  return NULL;
}

const struct swat3_anim_inv *swat3_anim_find_inv(const struct swat3_anim_catalog *cat,
                                                 int cls_idx, const char *weapon_key)
{
  if (!cat || cls_idx < 0 || cls_idx >= SWAT3_ACLS_COUNT || !weapon_key || !*weapon_key)
    return NULL;
  const struct swat3_anim_class_data *cd = &cat->classes[cls_idx];
  for (size_t i = 0; i < cd->ninv; i++) {
    if (ca_ieq(cd->inv[i].item, weapon_key))
      return &cd->inv[i];
  }
  if (ca_istarts_with(weapon_key, "glock")) {
    for (size_t i = 0; i < cd->ninv; i++) {
      if (ca_ieq(cd->inv[i].item, "Glock_Hip"))
        return &cd->inv[i];
    }
  }
  return NULL;
}

float swat3_anim_transition_time(const struct swat3_anim_catalog *cat, int cls_idx,
                                 const char *from_clip, const char *to_clip)
{
  if (!cat || cls_idx < 0 || cls_idx >= SWAT3_ACLS_COUNT)
    return 0.0f;
  const struct swat3_anim_class_data *cd = &cat->classes[cls_idx];
  if (!cd->loaded)
    return 0.0f;
  if (from_clip && *from_clip && to_clip && *to_clip) {
    for (size_t i = 0; i < cd->ntrans; i++) {
      if (ca_ieq(cd->trans[i].from, from_clip) &&
          ca_ieq(cd->trans[i].to, to_clip))
        return cd->trans[i].seconds;
    }
  }
  return cd->default_transition;
}

static size_t gsa_footprint_bytes(const struct swat3_gsa *g)
{
  if (!g)
    return 0u;
  return (size_t)g->nbones * sizeof *g->bones +
         (size_t)g->ntracks * sizeof *g->tracks +
         (size_t)g->nframes * sizeof *g->frames +
         (size_t)g->nframes * (size_t)g->ntracks * 4u * sizeof(float);
}

static size_t pick_evict_slot(struct swat3_anim_catalog *cat)
{
  size_t best_unprotected = SWAT3_ANIM_CACHE_SLOTS;
  size_t best_any = SWAT3_ANIM_CACHE_SLOTS;
  for (size_t i = 0; i < SWAT3_ANIM_CACHE_SLOTS; i++) {
    if (!cat->cache[i].occupied)
      return i;
    if (best_any == SWAT3_ANIM_CACHE_SLOTS ||
        cat->cache[i].last_use < cat->cache[best_any].last_use)
      best_any = i;
    if (cat->lru_clock >= cat->cache[i].last_use &&
        (cat->lru_clock - cat->cache[i].last_use) >= SWAT3_ANIM_LRU_PROTECT) {
      if (best_unprotected == SWAT3_ANIM_CACHE_SLOTS ||
          cat->cache[i].last_use < cat->cache[best_unprotected].last_use)
        best_unprotected = i;
    }
  }
  return (best_unprotected < SWAT3_ANIM_CACHE_SLOTS) ? best_unprotected : best_any;
}

static void evict_slot(struct swat3_anim_catalog *cat, size_t idx)
{
  struct swat3_anim_cache_slot *s = &cat->cache[idx];
  if (!s->occupied)
    return;
  if (s->valid) {
    swat3_fmt_free_gsa(&s->gsa);
    if (cat->cache_bytes >= s->bytes)
      cat->cache_bytes -= s->bytes;
    else
      cat->cache_bytes = 0u;
  }
  memset(s, 0, sizeof *s);
  cat->cache_evictions++;
}

const struct swat3_gsa *swat3_anim_get_gsa(struct swat3_anim_catalog *cat,
                                           const char *clip_name,
                                           uint16_t expected_bones)
{
  if (!cat || !cat->vfs || !clip_name || !*clip_name)
    return NULL;
  for (size_t i = 0; i < SWAT3_ANIM_CACHE_SLOTS; i++) {
    struct swat3_anim_cache_slot *s = &cat->cache[i];
    if (s->occupied && ca_ieq(s->key, clip_name)) {
      s->last_use = ++cat->lru_clock;
      cat->cache_hits++;
      if (!s->valid || (expected_bones && s->gsa.nbones != expected_bones))
        return NULL;
      return &s->gsa;
    }
  }

  cat->cache_misses++;
  char filename[SWAT3_ANIM_NAME_MAX + 8];
  size_t clen = strlen(clip_name);
  int has_ext = (clen >= 4u && ca_ieq(clip_name + clen - 4u, ".gsa"));
  if (clen >= SWAT3_ANIM_NAME_MAX)
    return NULL;
  memcpy(filename, clip_name, clen);
  if (has_ext)
    filename[clen] = '\0';
  else
    memcpy(filename + clen, ".GSA", 5u);

  struct swat3_gsa loaded;
  memset(&loaded, 0, sizeof loaded);
  int valid = 0;
  size_t bytes = 0;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (swat3_vfs_slurp_basename(cat->vfs, filename, &buf, &len) == 0) {
    if (swat3_fmt_load_gsa(buf, len, &loaded) == 0) {
      valid = 1;
      bytes = gsa_footprint_bytes(&loaded);
      if (bytes > SWAT3_ANIM_CACHE_MAX_BYTES) {
        swat3_fmt_free_gsa(&loaded);
        valid = 0;
        bytes = 0;
      }
    }
    free(buf);
  }

  /* Evict LRU entries until both slot capacity and byte budget fit. */
  while (cat->cache_bytes + bytes > SWAT3_ANIM_CACHE_MAX_BYTES) {
    size_t victim = SWAT3_ANIM_CACHE_SLOTS;
    for (size_t i = 0; i < SWAT3_ANIM_CACHE_SLOTS; i++) {
      if (!cat->cache[i].occupied || !cat->cache[i].valid)
        continue;
      if (cat->lru_clock >= cat->cache[i].last_use &&
          (cat->lru_clock - cat->cache[i].last_use) < SWAT3_ANIM_LRU_PROTECT)
        continue;
      if (victim == SWAT3_ANIM_CACHE_SLOTS ||
          cat->cache[i].last_use < cat->cache[victim].last_use)
        victim = i;
    }
    if (victim == SWAT3_ANIM_CACHE_SLOTS) {
      for (size_t i = 0; i < SWAT3_ANIM_CACHE_SLOTS; i++) {
        if (!cat->cache[i].occupied || !cat->cache[i].valid)
          continue;
        if (victim == SWAT3_ANIM_CACHE_SLOTS ||
            cat->cache[i].last_use < cat->cache[victim].last_use)
          victim = i;
      }
    }
    if (victim == SWAT3_ANIM_CACHE_SLOTS)
      break;
    evict_slot(cat, victim);
  }

  size_t slot = SWAT3_ANIM_CACHE_SLOTS;
  for (size_t i = 0; i < SWAT3_ANIM_CACHE_SLOTS; i++) {
    if (!cat->cache[i].occupied) {
      slot = i;
      break;
    }
  }
  if (slot == SWAT3_ANIM_CACHE_SLOTS) {
    slot = pick_evict_slot(cat);
    if (slot == SWAT3_ANIM_CACHE_SLOTS) {
      if (valid)
        swat3_fmt_free_gsa(&loaded);
      return NULL;
    }
    evict_slot(cat, slot);
  }

  struct swat3_anim_cache_slot *dst = &cat->cache[slot];
  memset(dst, 0, sizeof *dst);
  ca_copy(dst->key, sizeof dst->key, clip_name);
  dst->last_use = ++cat->lru_clock;
  dst->bytes = bytes;
  dst->occupied = 1u;
  dst->valid = (uint8_t)valid;
  dst->gsa = loaded;
  cat->cache_bytes += bytes;

  if (!dst->valid || (expected_bones && dst->gsa.nbones != expected_bones))
    return NULL;
  return &dst->gsa;
}

static const struct swat3_anim_def *try_suffix(const struct swat3_anim_catalog *cat,
                                               int cls_idx, const char *suffix,
                                               char *out_name, size_t out_cap)
{
  const char *pfx = swat3_anim_class_prefix(cls_idx);
  if (!pfx || !suffix || !*suffix)
    return NULL;
  char candidate[SWAT3_ANIM_NAME_MAX];
  size_t slen = strlen(suffix);
  if (4u + slen >= sizeof candidate)
    return NULL;
  memcpy(candidate, pfx, 3u);
  candidate[3] = '_';
  memcpy(candidate + 4u, suffix, slen + 1u);
  const struct swat3_anim_def *def = swat3_anim_find_anim(cat, cls_idx, candidate);
  if (!def)
    return NULL;
  ca_copy(out_name, out_cap, def->name);
  return def;
}

static char hit_dir_char(uint8_t ai_flags)
{
  static const char dirs[4] = {'F', 'B', 'L', 'R'};
  unsigned idx = (unsigned)(ai_flags & SWAT3_AI_FLAG_HIT_DIR_MASK) >> SWAT3_AI_FLAG_HIT_DIR_SHIFT;
  return dirs[idx & 3u];
}

static int try_dir_suffix(const struct swat3_anim_catalog *cat, int cls_idx,
                          const char *fmt_prefix, char dir,
                          char *out_name, size_t out_cap,
                          const struct swat3_anim_def **out_def)
{
  char suffix[32];
  size_t plen = strlen(fmt_prefix);
  if (plen + 2u >= sizeof suffix)
    return 0;
  memcpy(suffix, fmt_prefix, plen);
  suffix[plen] = dir;
  suffix[plen + 1u] = '\0';
  const struct swat3_anim_def *d = try_suffix(cat, cls_idx, suffix, out_name, out_cap);
  if (d) {
    if (out_def)
      *out_def = d;
    return 1;
  }
  return 0;
}

void swat3_anim_select_clips(const struct swat3_anim_catalog *cat, int cls_idx,
                             const struct swat3_npc *n, const char *weapon_key,
                             int moving, int fast_move, int cuff_active,
                             int comply_done, int hit_flinch_active,
                             int show_weapon, struct swat3_anim_selection *out)
{
  if (!out)
    return;
  memset(out, 0, sizeof *out);
  if (!cat || cls_idx < 0 || cls_idx >= SWAT3_ACLS_COUNT || !n || !cat->classes[cls_idx].loaded)
    return;

  const struct swat3_anim_def *base = NULL;
  const char dch = hit_dir_char(n->ai_flags);

  /* 1. Death / Incapacitation */
  if (n->state == SWAT3_NPC_INCAPACITATED) {
    if (n->ai_mode == SWAT3_AI_MODE_HIDING) {
      if (n->ai_flags & SWAT3_AI_FLAG_HIDE_CLOSET) {
        base = try_suffix(cat, cls_idx, "Hide_Closet_Die", out->base_clip, sizeof out->base_clip);
        if (!base)
          base = try_suffix(cat, cls_idx, "Hide_Cabinet_Die", out->base_clip, sizeof out->base_clip);
      } else {
        base = try_suffix(cat, cls_idx, "Hide_Cabinet_Die", out->base_clip, sizeof out->base_clip);
        if (!base)
          base = try_suffix(cat, cls_idx, "Hide_Closet_Die", out->base_clip, sizeof out->base_clip);
        if (!base)
          base = try_suffix(cat, cls_idx, "Hide_Bed_Die", out->base_clip, sizeof out->base_clip);
      }
    }
    if (!base && n->crouched &&
        try_dir_suffix(cat, cls_idx, "CDie_", dch, out->base_clip, sizeof out->base_clip, &base)) {
      out->base_is_crouch = 1u;
    }
    if (!base)
      (void)try_dir_suffix(cat, cls_idx, "Die_", dch, out->base_clip, sizeof out->base_clip, &base);
    if (!base)
      base = try_suffix(cat, cls_idx, "Die_F", out->base_clip, sizeof out->base_clip);
    if (!base)
      base = try_suffix(cat, cls_idx, "Base_Die", out->base_clip, sizeof out->base_clip);
    if (base)
      out->base_region = base->region;
    out->base_loop = 0u;
    return;
  }

  /* 2. Officer handcuffing action */
  if (cuff_active && n->role == SWAT3_ROLE_OFFICER) {
    base = try_suffix(cat, cls_idx, "Handcuffs_Use", out->base_clip, sizeof out->base_clip);
    if (base) {
      out->base_loop = 0u;
      out->base_region = base->region;
      return;
    }
  }

  /* 3. Flash shock / CS gas stun */
  if (n->stun_sec > 0.05f) {
    unsigned ev = (unsigned)(n->ai_flags & SWAT3_AI_FLAG_ANIM_EV_MASK) >> SWAT3_AI_FLAG_ANIM_EV_SHIFT;
    int var = (n->ai_flags & 1u) ? 1 : 0;
    if (ev == 3u) {
      if (n->state == SWAT3_NPC_CUFFED)
        base = try_suffix(cat, cls_idx, "Secure_Overcome_0", out->base_clip, sizeof out->base_clip);
      else if (n->state == SWAT3_NPC_SURRENDERING)
        base = try_suffix(cat, cls_idx, "Comply_Overcome_0", out->base_clip, sizeof out->base_clip);
      else if (n->crouched) {
        base = try_suffix(cat, cls_idx, var ? "COvercome_1" : "COvercome_0",
                          out->base_clip, sizeof out->base_clip);
        if (!base)
          base = try_suffix(cat, cls_idx, "COvercome_0", out->base_clip, sizeof out->base_clip);
        if (base)
          out->base_is_crouch = 1u;
      }
      if (!base) {
        base = try_suffix(cat, cls_idx, var ? "Overcome_1" : "Overcome_0",
                          out->base_clip, sizeof out->base_clip);
        if (!base)
          base = try_suffix(cat, cls_idx, "Overcome_0", out->base_clip, sizeof out->base_clip);
      }
    } else {
      if (n->state == SWAT3_NPC_CUFFED)
        base = try_suffix(cat, cls_idx, "Secure_Flashock_0", out->base_clip, sizeof out->base_clip);
      else if (n->state == SWAT3_NPC_SURRENDERING)
        base = try_suffix(cat, cls_idx, "Comply_Flashock_0", out->base_clip, sizeof out->base_clip);
      else if (n->crouched) {
        base = try_suffix(cat, cls_idx, var ? "CFlashock_1" : "CFlashock_0",
                          out->base_clip, sizeof out->base_clip);
        if (!base)
          base = try_suffix(cat, cls_idx, "CFlashock_0", out->base_clip, sizeof out->base_clip);
        if (base)
          out->base_is_crouch = 1u;
      }
      if (!base) {
        base = try_suffix(cat, cls_idx, var ? "Flashock_1" : "Flashock_0",
                          out->base_clip, sizeof out->base_clip);
        if (!base)
          base = try_suffix(cat, cls_idx, "Flashock_0", out->base_clip, sizeof out->base_clip);
      }
    }
    if (base) {
      out->base_loop = 1u;
      out->base_region = base->region;
      return;
    }
  }

  /* 4. Directional hit flinch */
  if (hit_flinch_active) {
    char dir_digit = (char)('0' + ((unsigned)(n->ai_flags & SWAT3_AI_FLAG_HIT_DIR_MASK) >>
                                   SWAT3_AI_FLAG_HIT_DIR_SHIFT));
    if (n->state == SWAT3_NPC_CUFFED)
      base = try_suffix(cat, cls_idx, "Secure_Hit_0", out->base_clip, sizeof out->base_clip);
    else if (n->state == SWAT3_NPC_SURRENDERING)
      base = try_suffix(cat, cls_idx, "Comply_Hit_0", out->base_clip, sizeof out->base_clip);
    else if (n->crouched) {
      if (try_dir_suffix(cat, cls_idx, "CHit_", dir_digit, out->base_clip, sizeof out->base_clip, &base))
        out->base_is_crouch = 1u;
      else {
        base = try_suffix(cat, cls_idx, "CHit_0", out->base_clip, sizeof out->base_clip);
        if (base)
          out->base_is_crouch = 1u;
      }
    }
    if (!base) {
      if (!try_dir_suffix(cat, cls_idx, "Hit_", dir_digit, out->base_clip, sizeof out->base_clip, &base))
        base = try_suffix(cat, cls_idx, "Hit_0", out->base_clip, sizeof out->base_clip);
    }
    if (base) {
      out->base_loop = 0u;
      out->base_region = base->region;
      return;
    }
  }

  /* 5. Secured / Restrained */
  if (n->state == SWAT3_NPC_CUFFED) {
    base = try_suffix(cat, cls_idx, "Secure_Base_0", out->base_clip, sizeof out->base_clip);
    if (base) {
      out->base_loop = 1u;
      out->base_region = base->region;
      return;
    }
  }

  /* 6. Surrendering / Complying (one-shot Comply -> loop Comply_Base_0) */
  if (n->state == SWAT3_NPC_SURRENDERING) {
    if (comply_done) {
      base = try_suffix(cat, cls_idx, "Comply_Base_0", out->base_clip, sizeof out->base_clip);
      out->base_loop = 1u;
      if (!base) {
        base = try_suffix(cat, cls_idx, "Comply", out->base_clip, sizeof out->base_clip);
        out->base_loop = 0u;
      }
    } else {
      base = try_suffix(cat, cls_idx, "Comply", out->base_clip, sizeof out->base_clip);
      out->base_loop = 0u;
      if (!base) {
        base = try_suffix(cat, cls_idx, "Comply_Base_0", out->base_clip, sizeof out->base_clip);
        out->base_loop = 1u;
      }
    }
    if (base) {
      out->base_region = base->region;
      return;
    }
  }

  /* 7. Hiding in cabinet/closet/bed */
  if (n->ai_mode == SWAT3_AI_MODE_HIDING) {
    if (n->ai_flags & SWAT3_AI_FLAG_HIDE_CLOSET) {
      base = try_suffix(cat, cls_idx, "Hide_Closet", out->base_clip, sizeof out->base_clip);
      if (!base)
        base = try_suffix(cat, cls_idx, "Hide_Cabinet", out->base_clip, sizeof out->base_clip);
    } else {
      base = try_suffix(cat, cls_idx, "Hide_Cabinet", out->base_clip, sizeof out->base_clip);
      if (!base)
        base = try_suffix(cat, cls_idx, "Hide_Closet", out->base_clip, sizeof out->base_clip);
      if (!base)
        base = try_suffix(cat, cls_idx, "Hide_Bed", out->base_clip, sizeof out->base_clip);
    }
    if (base) {
      out->base_loop = 1u;
      out->base_region = base->region;
      return;
    }
  }

  /* 8. Standard locomotion / idle */
  int wounded = (n->health > 0 && n->health <= 35);
  if (moving) {
    if (n->crouched) {
      base = try_suffix(cat, cls_idx, fast_move ? "CMove_F_Fast" : "CMove_F_Slow",
                        out->base_clip, sizeof out->base_clip);
      if (!base)
        base = try_suffix(cat, cls_idx, "CMove_F_Slow", out->base_clip, sizeof out->base_clip);
      if (base)
        out->base_is_crouch = 1u;
      else
        base = try_suffix(cat, cls_idx, "Move_F_Slow", out->base_clip, sizeof out->base_clip);
    } else if (wounded) {
      base = try_suffix(cat, cls_idx, "Move_F_Slow_W", out->base_clip, sizeof out->base_clip);
      if (!base)
        base = try_suffix(cat, cls_idx, "Move_F_Slow", out->base_clip, sizeof out->base_clip);
    } else if (fast_move) {
      base = try_suffix(cat, cls_idx, "Move_F_Fast", out->base_clip, sizeof out->base_clip);
      if (!base)
        base = try_suffix(cat, cls_idx, "Move_F_Slow", out->base_clip, sizeof out->base_clip);
    } else {
      base = try_suffix(cat, cls_idx, "Move_F_Slow", out->base_clip, sizeof out->base_clip);
    }
  } else {
    if (n->crouched) {
      base = try_suffix(cat, cls_idx, "CBase_0", out->base_clip, sizeof out->base_clip);
      if (base)
        out->base_is_crouch = 1u;
    }
    if (!base)
      base = try_suffix(cat, cls_idx, "Base_0", out->base_clip, sizeof out->base_clip);
  }
  if (!base)
    base = try_suffix(cat, cls_idx, "Base_0", out->base_clip, sizeof out->base_clip);
  if (!base)
    return;
  out->base_loop = 1u;
  out->base_region = base->region;

  /* 9. Upper-body weapon aim / reload overlay (lower-body base only) */
  if (out->base_region == SWAT3_AREG_LOWER && show_weapon) {
    const struct swat3_anim_inv *inv = swat3_anim_find_inv(cat, cls_idx, weapon_key);
    const struct swat3_anim_def *up = NULL;
    if (n->kit.reload_ticks > 0 && inv) {
      up = swat3_anim_find_anim(cat, cls_idx, inv->reload);
      if (!up)
        up = swat3_anim_find_anim(cat, cls_idx, inv->speed_reload);
      if (up) {
        ca_copy(out->upper_clip, sizeof out->upper_clip, up->name);
        out->upper_is_aim = 0u;
        return;
      }
    }
    if (inv) {
      const char *aim_name = (n->pitch_rad >= 0.0f) ? inv->aim_high : inv->aim_low;
      up = swat3_anim_find_anim(cat, cls_idx, aim_name);
      if (!up) {
        const char *alt = (n->pitch_rad >= 0.0f) ? inv->aim_low : inv->aim_high;
        up = swat3_anim_find_anim(cat, cls_idx, alt);
      }
    }
    if (!up) {
      if (n->pitch_rad >= 0.0f) {
        up = try_suffix(cat, cls_idx, "Rifle_Aim_High", out->upper_clip, sizeof out->upper_clip);
        if (!up)
          up = try_suffix(cat, cls_idx, "Rifle_Aim", out->upper_clip, sizeof out->upper_clip);
        if (!up)
          up = try_suffix(cat, cls_idx, "HGun_Aim", out->upper_clip, sizeof out->upper_clip);
      } else {
        up = try_suffix(cat, cls_idx, "Rifle_Aim_Low", out->upper_clip, sizeof out->upper_clip);
        if (!up)
          up = try_suffix(cat, cls_idx, "HGun_Aim_Low", out->upper_clip, sizeof out->upper_clip);
      }
    }
    if (up) {
      ca_copy(out->upper_clip, sizeof out->upper_clip, up->name);
      out->upper_is_aim = 1u;
    }
  }
}
