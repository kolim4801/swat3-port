/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/ballistics.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai/ai.h"
#include "core/log.h"
#include "core/loop.h"
#include "core/replay.h"
#include "fmt/mission.h"
#include "sim/items.h"
#include "sim/mp.h"
#include "sim/physics_fx.h"
#include "sim/sim.h"
#include "sim/weapons.h"
#include "sim/world_entities.h"
#include "vfs/vfs.h"

static char b_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int b_ieq(const char *a, const char *b)
{
  if (!a || !b) return 0;
  while (*a && *b) {
    if (b_lo(*a) != b_lo(*b)) return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int b_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle) return 0;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p; p++) {
    size_t i = 0;
    while (i < nl && p[i] && b_lo(p[i]) == b_lo(needle[i])) i++;
    if (i == nl) return 1;
  }
  return 0;
}

static void b_copy(char *dst, size_t cap, const char *src)
{
  if (!dst || !cap) return;
  if (!src) { dst[0] = '\0'; return; }
  size_t n = strlen(src);
  if (n >= cap) n = cap - 1;
  if (n > 0) memmove(dst, src, n);
  dst[n] = '\0';
}

static void b_decal_copy(char *dst, size_t cap, const char *src)
{
  if (!src || !*src || !strcmp(src, "0") || b_ieq(src, "none")) {
    if (cap) dst[0] = '\0';
    return;
  }
  b_copy(dst, cap, src);
}

static int b_nonblocking_poly(const struct swat3_scn_poly *p, int skip_clip)
{
  if (!p) return 1;
  if ((p->flags & 0x0080u) != 0) return 1;
  if (skip_clip && b_ieq(p->tex_name, "clip")) return 1;
  if (b_icontains(p->tex_name, "skip") || b_icontains(p->tex_name, "trigger"))
    return 1;
  return 0;
}

static int split_tuple3(const char *s, char out[3][48])
{
  if (!s || *s != '(') return -1;
  s++;
  for (int i = 0; i < 3; i++) {
    while (*s == ' ' || *s == '\t') s++;
    const char *end = strchr(s, i == 2 ? ')' : ',');
    if (!end) return -1;
    const char *next = end + 1;
    while (end > s && (end[-1] == ' ' || end[-1] == '\t')) end--;
    size_t n = (size_t)(end - s);
    if (n == 0 || n >= sizeof out[i]) return -1;
    memcpy(out[i], s, n);
    out[i][n] = '\0';
    s = next;
  }
  while (*s == ' ' || *s == '\t') s++;
  return *s == '\0' ? 0 : -1;
}

static int parse_int_range(const char *s, int lo, int hi, int *out)
{
  if (!s || !*s) return -1;
  char *end;
  long v = strtol(s, &end, 10);
  if (end == s || *end != '\0' || v < lo || v > hi) return -1;
  *out = (int)v;
  return 0;
}

static int parse_float_range(const char *s, float lo, float hi, float *out)
{
  if (!s || !*s) return -1;
  char *end;
  float v = strtof(s, &end);
  if (end == s || *end != '\0' || !isfinite(v) || v < lo || v > hi) return -1;
  *out = v;
  return 0;
}

static int zone_index_by_name(const char *name)
{
  static const char *const zones[SWAT3_BODY_ZONE_COUNT] = {
    "Head", "Neck", "Chest", "Abdomen", "Pelvis",
    "RightShoulder", "RightElbow", "RightForearm", "RightHand",
    "LeftShoulder", "LeftElbow", "LeftForearm", "LeftHand",
    "RightThigh", "RightKnee", "RightShin", "RightFoot",
    "LeftThigh", "LeftKnee", "LeftShin", "LeftFoot"
  };
  for (int i = 0; i < SWAT3_BODY_ZONE_COUNT; i++)
    if (b_ieq(name, zones[i])) return i;
  return -1;
}

static int alloc_ammo(struct swat3_ballistics_catalog *cat, const char *key)
{
  int existing = swat3_ballistics_find_ammo(cat, key);
  if (existing >= 0) return existing;
  if (cat->nammo >= SWAT3_MAX_AMMO_TYPES) return -1;
  int idx = (int)cat->nammo++;
  struct swat3_ammo_def *a = &cat->ammo[idx];
  memset(a, 0, sizeof *a);
  b_copy(a->key, sizeof a->key, key);
  a->point_blank_mul = 1.5f;
  a->muzzle_fps = 1200.f;
  a->sound_vol = 100.f;
  for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++) {
    a->body[z].health_pct = 0;
    a->body[z].skill_pct = 0;
    a->body[z].wound_size = 0;
  }
  for (int m = 0; m < SWAT3_MAT_COUNT; m++) {
    a->mat[m].density_pct = (m == SWAT3_MAT_STEEL) ? 20 : (m == SWAT3_MAT_BRICK) ? 14 : 8;
    b_copy(a->mat[m].entry_decal, sizeof a->mat[m].entry_decal, "bullet_med");
  }
  return idx;
}

static int load_ammo_cb(const char *data, size_t len, void *ctx)
{
  struct swat3_ballistics_catalog *cat = ctx;
  struct swat3_mission_text doc;
  size_t line = 0;
  if (swat3_fmt_parse_mission_text(data, len, SWAT3_AMMO, &doc, &line) != 0) {
    swat3_log(SWAT3_LOG_ERROR, "ballistics", "invalid ammo table at line %zu", line);
    return -1;
  }
  int rc = 0;
  for (size_t b = 0; b < doc.nblocks && rc == 0; b++) {
    const struct swat3_mission_block *blk = &doc.blocks[b];
    for (size_t r = 0; r < blk->nrows; r++) {
      const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
      const char *const *f = doc.fields + row->first_field;
      if (blk->section == SWAT3_SECTION_AMMO_DEFS) {
        if (row->nfields != 9) { rc = -1; break; }
        int idx = alloc_ammo(cat, f[0]);
        if (idx < 0) { rc = -1; break; }
        struct swat3_ammo_def *a = &cat->ammo[idx];
        if (parse_float_range(f[1], 0.f, 20.f, &a->point_blank_mul) ||
            parse_int_range(f[2], -200, 200, &a->ap_pct) ||
            parse_int_range(f[3], 0, 1, &a->less_lethal) ||
            parse_int_range(f[4], 0, 1, &a->breaching) ||
            parse_int_range(f[5], 0, 1, &a->buckshot) ||
            parse_float_range(f[6], 0.f, 20000.f, &a->muzzle_fps) ||
            parse_float_range(f[7], 0.f, 1000.f, &a->sound_vol)) {
          rc = -1;
          break;
        }
        b_copy(a->name_key, sizeof a->name_key, f[8] + (f[8][0] == '$'));
      } else if (blk->section == SWAT3_SECTION_AMMO_BODY) {
        if (row->nfields != 1u + SWAT3_BODY_ZONE_COUNT) { rc = -1; break; }
        int idx = alloc_ammo(cat, f[0]);
        if (idx < 0) { rc = -1; break; }
        struct swat3_ammo_def *a = &cat->ammo[idx];
        for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++) {
          char parts[3][48];
          int h = 0, sk = 0;
          if (split_tuple3(f[1 + z], parts) ||
              parse_int_range(parts[0], 0, 2000, &h) ||
              parse_int_range(parts[1], 0, 2000, &sk)) {
            rc = -1;
            break;
          }
          a->body[z].health_pct = (uint16_t)h;
          a->body[z].skill_pct = (uint16_t)sk;
          a->body[z].wound_size = b_ieq(parts[2], "ltl") ? 0
                                : b_ieq(parts[2], "large") ? 2 : 1;
        }
        if (rc != 0) break;
        a->has_body = 1;
      } else if (blk->section == SWAT3_SECTION_AMMO_MATERIALS) {
        if (row->nfields != 1u + SWAT3_MAT_COUNT) { rc = -1; break; }
        int idx = alloc_ammo(cat, f[0]);
        if (idx < 0) { rc = -1; break; }
        struct swat3_ammo_def *a = &cat->ammo[idx];
        for (int m = 0; m < SWAT3_MAT_COUNT; m++) {
          char parts[3][48];
          int d = 0;
          if (split_tuple3(f[1 + m], parts) ||
              parse_int_range(parts[0], 0, 1000, &d)) {
            rc = -1;
            break;
          }
          a->mat[m].density_pct = (uint16_t)d;
          b_decal_copy(a->mat[m].entry_decal, sizeof a->mat[m].entry_decal, parts[1]);
          b_decal_copy(a->mat[m].exit_decal, sizeof a->mat[m].exit_decal, parts[2]);
        }
        if (rc != 0) break;
        a->has_mat = 1;
      }
    }
  }
  swat3_fmt_free_mission_text(&doc);
  return rc;
}

static int parse_armor_def(const char *cls_key,
                           const uint8_t *buf, size_t len,
                           struct swat3_armor_def *ad)
{
  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text((const char *)buf, len, SWAT3_CLASS_ARMOR, &doc, NULL) != 0)
    return -1;

  memset(ad, 0, sizeof *ad);
  b_copy(ad->key, sizeof ad->key, cls_key);

  int rc = 0;
  for (size_t i = 0; i < doc.nrows; i++) {
    const struct swat3_mission_row *row = &doc.rows[i];
    if (row->nfields != 8) { rc = -1; break; }
    const char *const *f = doc.fields + row->first_field;
    int z = zone_index_by_name(f[0]);
    if (z < 0) { rc = -1; break; }
    int apct = 0;
    if (parse_int_range(f[1], 0, 100, &apct) != 0) { rc = -1; break; }
    ad->zones[z].armor_pct = (uint8_t)apct;
    b_decal_copy(ad->zones[z].ltl_entry, sizeof ad->zones[z].ltl_entry, f[2]);
    b_decal_copy(ad->zones[z].ltl_exit, sizeof ad->zones[z].ltl_exit, f[3]);
    b_decal_copy(ad->zones[z].small_entry, sizeof ad->zones[z].small_entry, f[4]);
    b_decal_copy(ad->zones[z].small_exit, sizeof ad->zones[z].small_exit, f[5]);
    b_decal_copy(ad->zones[z].large_entry, sizeof ad->zones[z].large_entry, f[6]);
    b_decal_copy(ad->zones[z].large_exit, sizeof ad->zones[z].large_exit, f[7]);
  }
  swat3_fmt_free_mission_text(&doc);
  return rc;
}

static int parse_armor_buf(struct swat3_ballistics_catalog *cat,
                           const char *cls_key,
                           const uint8_t *buf, size_t len,
                           int *out_idx)
{
  struct swat3_armor_def parsed;
  if (parse_armor_def(cls_key, buf, len, &parsed) != 0)
    return -1;

  int idx = swat3_ballistics_find_armor(cat, cls_key);
  if (idx < 0) {
    if (cat->narmors >= SWAT3_MAX_ARMOR_TYPES)
      return -1;
    idx = (int)cat->narmors++;
  }
  cat->armors[idx] = parsed;
  if (out_idx)
    *out_idx = idx;
  return 0;
}

static int load_one_armor(struct swat3_ballistics_catalog *cat, struct swat3_vfs *vfs,
                          const char *cls_key)
{
  char vpath[128];
  snprintf(vpath, sizeof vpath, "swatdata/data/classes/%s_armor.dat", cls_key);
  uint8_t *buf = NULL;
  size_t len = 0;
  if (swat3_vfs_slurp(vfs, vpath, &buf, &len) != 0)
    return 0;
  int rc = parse_armor_buf(cat, cls_key, buf, len, NULL);
  free(buf);
  return rc;
}

static int8_t clamp_cfg_i8(float v, int lo, int hi)
{
  int r = (int)lroundf(v);
  if (r < lo) r = lo;
  else if (r > hi) r = hi;
  return (int8_t)r;
}

static void load_config_file(struct swat3_ballistics_catalog *cat, struct swat3_vfs *vfs)
{
  uint8_t *buf = NULL;
  size_t len = 0;
  if (!vfs || swat3_vfs_slurp(vfs, "swatdata/data/global/config.dat", &buf, &len) != 0)
    return;
  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text((const char *)buf, len, SWAT3_CONFIG, &doc, NULL) == 0) {
    for (size_t i = 0; i < doc.nrows; i++) {
      const struct swat3_mission_row *row = &doc.rows[i];
      if (row->nfields < 2) continue;
      const char *k = doc.fields[row->first_field];
      float v = 0.f;
      if (parse_float_range(doc.fields[row->first_field + 1], -10000.f, 100000.f, &v) != 0)
        continue;
      if (b_ieq(k, "MaxDoorBreachDist")) cat->cfg.max_door_breach_dist = v;
      else if (b_ieq(k, "C2ApplyTime")) cat->cfg.c2_apply_time = v;
      else if (b_ieq(k, "ToolkitTime")) cat->cfg.toolkit_time = v;
      else if (b_ieq(k, "GasAffectRange")) cat->cfg.gas_affect_range = v;
      else if (b_ieq(k, "GasDelay")) cat->cfg.gas_delay_ms = v;
      else if (b_ieq(k, "FlashbangAffectRange")) cat->cfg.flashbang_affect_range = v;
      else if (b_ieq(k, "FlashbangDelay")) cat->cfg.flashbang_delay_ms = v;
      else if (b_ieq(k, "ThrowDistance")) cat->cfg.throw_distance = v;
      else if (b_ieq(k, "BlowOpenDoor")) cat->cfg.blow_open_door = v;
      else if (b_ieq(k, "ShootOpenDoor")) cat->cfg.shoot_open_door = v;
      else if (b_ieq(k, "Gas")) cat->cfg.gas_damage = v;
      else if (b_ieq(k, "FireDelayMult_Easy")) cat->cfg.fire_delay_mult[0] = v;
      else if (b_ieq(k, "FireDelayMult_Med")) cat->cfg.fire_delay_mult[1] = v;
      else if (b_ieq(k, "FireDelayMult_Hard")) cat->cfg.fire_delay_mult[2] = v;
      else if (b_ieq(k, "SuspectFireDelay_Easy")) cat->cfg.suspect_fire_delay[0] = v;
      else if (b_ieq(k, "SuspectFireDelay_Med")) cat->cfg.suspect_fire_delay[1] = v;
      else if (b_ieq(k, "SuspectFireDelay_Hard")) cat->cfg.suspect_fire_delay[2] = v;
      else if (b_ieq(k, "SuspectReactionRange_Short")) cat->cfg.suspect_react_range_short = v;
      else if (b_ieq(k, "SuspectReactionRange_Med")) cat->cfg.suspect_react_range_med = v;
      else if (b_ieq(k, "CanEscapeNow")) cat->cfg.can_escape_now_sec = v;
      else if (b_ieq(k, "StressDelay")) cat->cfg.stress_delay_ms = v;
      else if (b_ieq(k, "NotSeenDelay")) cat->cfg.not_seen_delay_ms = v;
      else if (b_ieq(k, "SeenDelay")) cat->cfg.seen_delay_ms = v;
      else if (b_ieq(k, "WarnDelay")) cat->cfg.warn_delay_ms = v;
      else if (b_ieq(k, "StateChangeDelay")) cat->cfg.state_change_delay_ms = v;
      else if (b_ieq(k, "RestraintWait")) cat->cfg.restraint_wait_ms = v;
      else if (b_ieq(k, "WaitForEvac")) cat->cfg.wait_for_evac_ms = v;
      else if (b_ieq(k, "WarningDropDelay")) cat->cfg.warning_drop_delay_ms = v;
      else if (b_ieq(k, "FiringBlindRange")) cat->cfg.firing_blind_range = v;
      else if (b_ieq(k, "MaxViewRange")) cat->cfg.max_view_range = v;
      else if (b_ieq(k, "WarningStrength")) cat->cfg.warning_strength = v;
      else if (b_ieq(k, "OfficerPresenceStrength")) cat->cfg.officer_presence_strength = v;
      else if (b_ieq(k, "EasyOfficerStressMod")) cat->cfg.easy_officer_stress_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "EasyOfficerMarkMod")) cat->cfg.easy_officer_mark_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "HardOfficerStressMod")) cat->cfg.hard_officer_stress_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "HardOfficerMarkMod")) cat->cfg.hard_officer_mark_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "EasySuspectAggMod")) cat->cfg.easy_suspect_agg_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "EasySuspectStressMod")) cat->cfg.easy_suspect_stress_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "EasySuspectMarkMod")) cat->cfg.easy_suspect_mark_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "HardSuspectAggMod")) cat->cfg.hard_suspect_agg_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "HardSuspectStressMod")) cat->cfg.hard_suspect_stress_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "HardSuspectMarkMod")) cat->cfg.hard_suspect_mark_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "EasyCivilianAggMod")) cat->cfg.easy_civilian_agg_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "EasyCivilianStressMod")) cat->cfg.easy_civilian_stress_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "HardCivilianAggMod")) cat->cfg.hard_civilian_agg_mod = clamp_cfg_i8(v, -10, 10);
      else if (b_ieq(k, "HardCivilianStressMod")) cat->cfg.hard_civilian_stress_mod = clamp_cfg_i8(v, -10, 10);
    }
    swat3_fmt_free_mission_text(&doc);
  }
  free(buf);
}

static void populate_synthetic_ballistics(struct swat3_ballistics_catalog *cat,
                                          int fill_ammo)
{
  static const struct {
    const char *key;
    float pb;
    int ap, ltl, breach, buck;
    uint16_t head_hp, chest_hp, limb_hp;
  } defs[] = {
    {"9mmHP",     1.5f,   0, 0, 0, 0, 100, 50, 25},
    {"9mmFMJ",    1.5f,  60, 0, 0, 0, 100, 35, 25},
    {"45HP",      1.5f,   0, 0, 0, 0, 100, 80, 40},
    {"45FMJ",     1.5f,  50, 0, 0, 0, 100, 65, 40},
    {"223",       1.5f, 100, 0, 0, 0, 100, 75, 40},
    {"buckshot",  2.0f, -20, 0, 0, 1, 100, 35, 10},
    {"breaching", 1.5f,  30, 0, 1, 0, 100, 85, 45},
    {"LTL",       1.5f, -50, 1, 0, 0,  60,  0,  0},
    {"308HP",     1.5f,  85, 0, 0, 0, 100, 85, 55},
    {"308FMJ",    1.5f, 100, 0, 0, 0, 100, 80, 50},
    {"223FMJ",    1.5f, 100, 0, 0, 0, 100, 75, 40}
  };
  if (fill_ammo) {
    for (size_t i = 0; i < sizeof defs / sizeof defs[0]; i++) {
      int idx = swat3_ballistics_find_ammo(cat, defs[i].key);
      int is_new = (idx < 0);
      if (is_new) {
        idx = alloc_ammo(cat, defs[i].key);
        if (idx < 0) continue;
      }
      struct swat3_ammo_def *a = &cat->ammo[idx];
      if (is_new) {
        a->point_blank_mul = defs[i].pb;
        a->ap_pct = defs[i].ap;
        a->less_lethal = defs[i].ltl;
        a->breaching = defs[i].breach;
        a->buckshot = defs[i].buck;
      }
      if (!a->has_body) {
        a->has_body = 1;
        for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++) {
          uint16_t hp = defs[i].limb_hp;
          if (z <= SWAT3_ZONE_NECK) hp = defs[i].head_hp;
          else if (z <= SWAT3_ZONE_PELVIS) hp = defs[i].chest_hp;
          a->body[z].health_pct = hp;
          a->body[z].skill_pct = defs[i].ltl ? 50 : hp;
          a->body[z].wound_size = defs[i].ltl ? (z <= SWAT3_ZONE_NECK ? 1 : 0) : (defs[i].breach ? 2 : 1);
        }
      }
      if (!a->has_mat) {
        int eff_ap = is_new ? defs[i].ap : a->ap_pct;
        a->has_mat = 1;
        for (int m = 0; m < SWAT3_MAT_COUNT; m++) {
          uint16_t den = (uint16_t)(eff_ap >= 80 ? 6 : 12);
          if (m == SWAT3_MAT_STEEL) den = (uint16_t)(eff_ap >= 80 ? 18 : 25);
          else if (m == SWAT3_MAT_BRICK) den = (uint16_t)(eff_ap >= 80 ? 10 : 18);
          else if (m == SWAT3_MAT_GLASS) den = (uint16_t)(eff_ap >= 80 ? 6 : 10);
          else if (m == SWAT3_MAT_WOOD || m == SWAT3_MAT_CREAKY_WOOD)
            den = (uint16_t)(eff_ap >= 80 ? 6 : 12);
          else if (m == SWAT3_MAT_PLASTER) den = (uint16_t)(eff_ap >= 80 ? 5 : 15);
          else if (m == SWAT3_MAT_SHEET_METAL) den = (uint16_t)(eff_ap >= 80 ? 5 : 10);
          a->mat[m].density_pct = den;
          b_copy(a->mat[m].entry_decal, sizeof a->mat[m].entry_decal,
                 m == SWAT3_MAT_GLASS ? "glassblast_med" : "bullet_med");
          b_copy(a->mat[m].exit_decal, sizeof a->mat[m].exit_decal,
                 m == SWAT3_MAT_GLASS ? "glassblastexit_med" : "woodexit_med");
        }
      }
    }
  }
  if (swat3_ballistics_find_armor(cat, "default") < 0 && cat->narmors < SWAT3_MAX_ARMOR_TYPES) {
    struct swat3_armor_def *d = &cat->armors[cat->narmors++];
    memset(d, 0, sizeof *d);
    b_copy(d->key, sizeof d->key, "default");
    for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++) {
      b_copy(d->zones[z].small_entry, 32, "bleed_sm");
      b_copy(d->zones[z].large_entry, 32, "bleed_lg");
      if (z <= SWAT3_ZONE_NECK)
        b_copy(d->zones[z].ltl_entry, 32, "bleed_sm");
    }
  }
  if (swat3_ballistics_find_armor(cat, "swt") < 0 && cat->narmors < SWAT3_MAX_ARMOR_TYPES) {
    struct swat3_armor_def *s = &cat->armors[cat->narmors++];
    memset(s, 0, sizeof *s);
    b_copy(s->key, sizeof s->key, "swt");
    s->zones[SWAT3_ZONE_HEAD].armor_pct = 50;
    s->zones[SWAT3_ZONE_CHEST].armor_pct = 60;
    s->zones[SWAT3_ZONE_ABDOMEN].armor_pct = 33;
    b_copy(s->zones[SWAT3_ZONE_CHEST].small_entry, 32, "o_vest");
    for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++) {
      if (!s->zones[z].small_entry[0])
        b_copy(s->zones[z].small_entry, 32, "bleed_sm");
      b_copy(s->zones[z].large_entry, 32, "bleed_lg");
    }
  }
}

static uint64_t compute_ballistics_signature(const struct swat3_ballistics_catalog *cat)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_replay_mix_u32(&r, 0x01, (uint32_t)cat->nammo);
  for (size_t i = 0; i < cat->nammo; i++) {
    const struct swat3_ammo_def *a = &cat->ammo[i];
    swat3_replay_mix_mem(&r, a->key, strlen(a->key) + 1);
    swat3_replay_mix_mem(&r, a->name_key, strlen(a->name_key) + 1);
    swat3_replay_mix_f32(&r, 0x02, a->point_blank_mul);
    swat3_replay_mix_i32(&r, 0x03, a->ap_pct);
    swat3_replay_mix_i32(&r, 0x04, a->less_lethal);
    swat3_replay_mix_i32(&r, 0x05, a->breaching);
    swat3_replay_mix_i32(&r, 0x06, a->buckshot);
    swat3_replay_mix_f32(&r, 0x07, a->muzzle_fps);
    swat3_replay_mix_f32(&r, 0x08, a->sound_vol);
    swat3_replay_mix_i32(&r, 0x09, a->has_body);
    swat3_replay_mix_i32(&r, 0x0a, a->has_mat);
    for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++) {
      swat3_replay_mix_u32(&r, 0x0b, a->body[z].health_pct);
      swat3_replay_mix_u32(&r, 0x0c, a->body[z].skill_pct);
      swat3_replay_mix_u8(&r, 0x0d, a->body[z].wound_size);
    }
    for (int m = 0; m < SWAT3_MAT_COUNT; m++)
      swat3_replay_mix_u32(&r, 0x0e, a->mat[m].density_pct);
  }
  size_t sig_armors = cat->base_narmors > 0 ? cat->base_narmors : cat->narmors;
  swat3_replay_mix_u32(&r, 0x10, (uint32_t)sig_armors);
  for (size_t i = 0; i < sig_armors; i++) {
    const struct swat3_armor_def *ad = &cat->armors[i];
    swat3_replay_mix_mem(&r, ad->key, strlen(ad->key) + 1);
    for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++)
      swat3_replay_mix_u8(&r, 0x11, ad->zones[z].armor_pct);
  }
  swat3_replay_mix_f32(&r, 0x12, cat->cfg.max_door_breach_dist);
  swat3_replay_mix_f32(&r, 0x13, cat->cfg.c2_apply_time);
  swat3_replay_mix_f32(&r, 0x14, cat->cfg.toolkit_time);
  swat3_replay_mix_f32(&r, 0x15, cat->cfg.gas_affect_range);
  swat3_replay_mix_f32(&r, 0x16, cat->cfg.gas_delay_ms);
  swat3_replay_mix_f32(&r, 0x17, cat->cfg.flashbang_affect_range);
  swat3_replay_mix_f32(&r, 0x18, cat->cfg.flashbang_delay_ms);
  swat3_replay_mix_f32(&r, 0x19, cat->cfg.throw_distance);
  swat3_replay_mix_f32(&r, 0x1a, cat->cfg.blow_open_door);
  swat3_replay_mix_f32(&r, 0x1b, cat->cfg.shoot_open_door);
  swat3_replay_mix_f32(&r, 0x1c, cat->cfg.gas_damage);
  for (int i = 0; i < 3; i++) {
    swat3_replay_mix_f32(&r, 0x1f, cat->cfg.fire_delay_mult[i]);
    swat3_replay_mix_f32(&r, 0x20, cat->cfg.suspect_fire_delay[i]);
  }
  swat3_replay_mix_f32(&r, 0x21, cat->cfg.suspect_react_range_short);
  swat3_replay_mix_f32(&r, 0x22, cat->cfg.suspect_react_range_med);
  swat3_replay_mix_f32(&r, 0x23, cat->cfg.can_escape_now_sec);
  swat3_replay_mix_f32(&r, 0x24, cat->cfg.stress_delay_ms);
  swat3_replay_mix_f32(&r, 0x25, cat->cfg.not_seen_delay_ms);
  swat3_replay_mix_f32(&r, 0x26, cat->cfg.seen_delay_ms);
  swat3_replay_mix_f32(&r, 0x27, cat->cfg.warn_delay_ms);
  swat3_replay_mix_f32(&r, 0x28, cat->cfg.state_change_delay_ms);
  swat3_replay_mix_f32(&r, 0x29, cat->cfg.restraint_wait_ms);
  swat3_replay_mix_f32(&r, 0x2a, cat->cfg.wait_for_evac_ms);
  swat3_replay_mix_f32(&r, 0x2b, cat->cfg.warning_drop_delay_ms);
  swat3_replay_mix_f32(&r, 0x2c, cat->cfg.firing_blind_range);
  swat3_replay_mix_f32(&r, 0x2d, cat->cfg.max_view_range);
  swat3_replay_mix_f32(&r, 0x2e, cat->cfg.warning_strength);
  swat3_replay_mix_f32(&r, 0x2f, cat->cfg.officer_presence_strength);
  {
    int8_t mods[14] = {
      cat->cfg.easy_officer_stress_mod, cat->cfg.easy_officer_mark_mod,
      cat->cfg.hard_officer_stress_mod, cat->cfg.hard_officer_mark_mod,
      cat->cfg.easy_suspect_agg_mod, cat->cfg.easy_suspect_stress_mod,
      cat->cfg.easy_suspect_mark_mod, cat->cfg.hard_suspect_agg_mod,
      cat->cfg.hard_suspect_stress_mod, cat->cfg.hard_suspect_mark_mod,
      cat->cfg.easy_civilian_agg_mod, cat->cfg.easy_civilian_stress_mod,
      cat->cfg.hard_civilian_agg_mod, cat->cfg.hard_civilian_stress_mod
    };
    swat3_replay_mix_mem(&r, mods, sizeof mods);
  }
  swat3_replay_mix_i32(&r, 0x1d, cat->armor_default);
  swat3_replay_mix_i32(&r, 0x1e, cat->armor_swt);
  return swat3_replay_digest(&r);
}

static int find_ammo_donor(const struct swat3_ballistics_catalog *cat,
                           size_t self_idx, const char *pref, int need_mat)
{
  int cand = swat3_ballistics_find_ammo(cat, pref);
  if (cand >= 0 && (size_t)cand != self_idx &&
      (need_mat ? cat->ammo[cand].has_mat : cat->ammo[cand].has_body))
    return cand;
  static const char *const fb_keys[] = { "223", "9mmFMJ", "9mmHP", "45FMJ", "308FMJ" };
  for (size_t j = 0; j < sizeof fb_keys / sizeof fb_keys[0]; j++) {
    cand = swat3_ballistics_find_ammo(cat, fb_keys[j]);
    if (cand >= 0 && (size_t)cand != self_idx &&
        (need_mat ? cat->ammo[cand].has_mat : cat->ammo[cand].has_body))
      return cand;
  }
  const struct swat3_ammo_def *self = &cat->ammo[self_idx];
  for (size_t j = 0; j < cat->nammo; j++) {
    if (j == self_idx) continue;
    int ok = need_mat ? cat->ammo[j].has_mat : cat->ammo[j].has_body;
    if (ok && cat->ammo[j].less_lethal == self->less_lethal &&
        cat->ammo[j].buckshot == self->buckshot)
      return (int)j;
  }
  for (size_t j = 0; j < cat->nammo; j++) {
    if (j == self_idx) continue;
    if (need_mat ? cat->ammo[j].has_mat : cat->ammo[j].has_body)
      return (int)j;
  }
  return -1;
}

int swat3_ballistics_load(struct swat3_ballistics_catalog *cat, struct swat3_vfs *vfs)
{
  if (!cat) return -1;
  memset(cat, 0, sizeof *cat);
  cat->cfg.max_door_breach_dist = 120.f;
  cat->cfg.c2_apply_time = 2.5f;
  cat->cfg.toolkit_time = 5.0f;
  cat->cfg.gas_affect_range = 256.f;
  cat->cfg.gas_delay_ms = 2000.f;
  cat->cfg.flashbang_affect_range = 512.f;
  cat->cfg.flashbang_delay_ms = 500.f;
  cat->cfg.throw_distance = 300.f;
  cat->cfg.blow_open_door = 300.f;
  cat->cfg.shoot_open_door = 220.f;
  cat->cfg.gas_damage = 30.f;
  cat->cfg.fire_delay_mult[0] = 5.0f;
  cat->cfg.fire_delay_mult[1] = 2.0f;
  cat->cfg.fire_delay_mult[2] = 1.0f;
  cat->cfg.suspect_fire_delay[0] = 2.5f;
  cat->cfg.suspect_fire_delay[1] = 1.0f;
  cat->cfg.suspect_fire_delay[2] = 0.5f;
  cat->cfg.suspect_react_range_short = 250.f;
  cat->cfg.suspect_react_range_med = 750.f;
  cat->cfg.can_escape_now_sec = 600.f;
  cat->cfg.stress_delay_ms = 4000.f;
  cat->cfg.not_seen_delay_ms = 5000.f;
  cat->cfg.seen_delay_ms = 5000.f;
  cat->cfg.warn_delay_ms = 6000.f;
  cat->cfg.state_change_delay_ms = 10000.f;
  cat->cfg.restraint_wait_ms = 10000.f;
  cat->cfg.wait_for_evac_ms = 20000.f;
  cat->cfg.warning_drop_delay_ms = 15000.f;
  cat->cfg.firing_blind_range = 240.f;
  cat->cfg.max_view_range = 1500.f;
  cat->cfg.warning_strength = 10.f;
  cat->cfg.officer_presence_strength = 20.f;
  cat->cfg.easy_officer_stress_mod = 2;
  cat->cfg.easy_officer_mark_mod = 2;
  cat->cfg.hard_officer_stress_mod = -2;
  cat->cfg.hard_officer_mark_mod = -2;
  cat->cfg.easy_suspect_agg_mod = -2;
  cat->cfg.easy_suspect_stress_mod = -2;
  cat->cfg.easy_suspect_mark_mod = -2;
  cat->cfg.hard_suspect_agg_mod = 2;
  cat->cfg.hard_suspect_stress_mod = 2;
  cat->cfg.hard_suspect_mark_mod = 2;
  cat->cfg.easy_civilian_agg_mod = -2;
  cat->cfg.easy_civilian_stress_mod = -2;
  cat->cfg.hard_civilian_agg_mod = 2;
  cat->cfg.hard_civilian_stress_mod = 2;

  int has_base_ammo = 0;
  if (vfs) {
    uint8_t *buf = NULL;
    size_t len = 0;
    if (swat3_vfs_slurp(vfs, "swatdata/data/global/ammodefs.dat", &buf, &len) == 0) {
      has_base_ammo = 1;
      int rc = load_ammo_cb((const char *)buf, len, cat);
      free(buf);
      if (rc != 0) return -1;
    }
    if (swat3_vfs_visit_basename(vfs, "modammodefs.dat", load_ammo_cb, cat) != 0)
      return -1;

    static const char *const armor_names[13] = {
      "assaulter", "default", "eliminator", "enforcer", "guardian", "intruder",
      "operator", "predator", "prowler", "raider", "silencer", "swt", "tac"
    };
    for (size_t i = 0; i < sizeof armor_names / sizeof armor_names[0]; i++) {
      if (load_one_armor(cat, vfs, armor_names[i]) != 0)
        return -1;
    }
    load_config_file(cat, vfs);
  }

  populate_synthetic_ballistics(cat, !has_base_ammo || cat->nammo == 0);
  /* If a mod defined an AmmoDefs-only non-launcher firearm round without
   * AmmoVsBody / AmmoVsMaterials, backfill body/mat tables from a stock donor
   * while preserving all mod-supplied AmmoDefs scalars. */
  for (size_t i = 0; i < cat->nammo; i++) {
    struct swat3_ammo_def *a = &cat->ammo[i];
    if (a->has_body && a->has_mat) continue;
    const char *k = a->key;
    if (!*k || b_ieq(k, "m79") ||
        (strlen(k) >= 7 && b_lo(k[0]) == '_' && b_lo(k[1]) == 't' &&
         b_lo(k[2]) == 'h' && b_lo(k[3]) == 'r' && b_lo(k[4]) == 'o' &&
         b_lo(k[5]) == 'w' && k[6] == '_') ||
        b_icontains(k, "40cs") || b_icontains(k, "40flash") || b_icontains(k, "40mm") ||
        b_icontains(a->name_key, "40mm") || b_icontains(a->name_key, "flashbang") ||
        b_icontains(a->name_key, "canister"))
      continue;
    const char *pref = a->buckshot ? "buckshot"
                     : a->less_lethal ? "LTL"
                     : a->breaching ? "breaching"
                     : (b_icontains(k, "9mm") ? "9mmFMJ"
                        : b_icontains(k, "45") ? "45FMJ" : "223");
    if (!a->has_body) {
      int bd = find_ammo_donor(cat, i, pref, 0);
      if (bd >= 0) {
        memcpy(a->body, cat->ammo[bd].body, sizeof a->body);
        a->has_body = 1;
      }
    }
    if (!a->has_mat) {
      int md = find_ammo_donor(cat, i, pref, 1);
      if (md >= 0) {
        memcpy(a->mat, cat->ammo[md].mat, sizeof a->mat);
        a->has_mat = 1;
      }
    }
  }
  cat->armor_default = swat3_ballistics_find_armor(cat, "default");
  cat->armor_swt = swat3_ballistics_find_armor(cat, "swt");
  if (cat->armor_default < 0) cat->armor_default = 0;
  if (cat->armor_swt < 0) cat->armor_swt = cat->armor_default;
  cat->base_narmors = cat->narmors;
  cat->overlay_signature = 0ULL;
  cat->signature = compute_ballistics_signature(cat);
  return 0;
}

int swat3_ballistics_add_ammo(struct swat3_ballistics_catalog *cat,
                              const struct swat3_ammo_def *def)
{
  if (!cat || !def || !def->key[0])
    return -1;
  int idx = swat3_ballistics_find_ammo(cat, def->key);
  if (idx < 0) {
    idx = alloc_ammo(cat, def->key);
    if (idx < 0)
      return -1;
  }
  cat->ammo[idx] = *def;
  cat->signature = compute_ballistics_signature(cat);
  return 0;
}

static uint64_t compute_armor_overlay_signature(const struct swat3_armor_def *armors,
                                                size_t count)
{
  if (!armors || count == 0)
    return 0ULL;
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_replay_mix_u32(&r, 0x20, (uint32_t)count);
  for (size_t i = 0; i < count; i++) {
    const struct swat3_armor_def *ad = &armors[i];
    swat3_replay_mix_mem(&r, ad->key, strlen(ad->key) + 1);
    for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++)
      swat3_replay_mix_u8(&r, 0x21, ad->zones[z].armor_pct);
  }
  uint64_t sig = swat3_replay_digest(&r);
  return sig ? sig : 1ULL;
}

void swat3_ballistics_rewind_mission(struct swat3_ballistics_catalog *cat)
{
  if (!cat)
    return;
  if (cat->narmors > cat->base_narmors)
    cat->narmors = cat->base_narmors;
  cat->overlay_signature = 0ULL;
}

static int valid_armor_key(const char *s)
{
  if (!s || !*s)
    return 0;
  size_t len = 0;
  for (const char *p = s; *p; p++, len++) {
    unsigned char c = (unsigned char)*p;
    int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
             (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok || len >= 31u)
      return 0;
  }
  return len > 0u;
}

static int slurp_armor_data(struct swat3_vfs *vfs, const char *map_name,
                            const char *cls_key, int allow_loose,
                            uint8_t **out_buf, size_t *out_len)
{
  if (!valid_armor_key(cls_key))
    return -1;
  char rel[96], root_rel[96], global_rel[128];
  int n1 = snprintf(rel, sizeof rel, "data/%s_armor.dat", cls_key);
  int n2 = snprintf(root_rel, sizeof root_rel, "%s_armor.dat", cls_key);
  int n3 = snprintf(global_rel, sizeof global_rel, "swatdata/data/classes/%s_armor.dat", cls_key);
  if (n1 < 0 || (size_t)n1 >= sizeof rel ||
      n2 < 0 || (size_t)n2 >= sizeof root_rel ||
      n3 < 0 || (size_t)n3 >= sizeof global_rel)
    return -1;
  if (map_name && *map_name) {
    if (!allow_loose) {
      if (swat3_vfs_slurp_mission(vfs, map_name, rel, out_buf, out_len) == 0)
        return 0;
    } else {
      if (swat3_vfs_slurp_mission_loose(vfs, map_name, rel, out_buf, out_len) == 0 ||
          swat3_vfs_slurp_mission_loose(vfs, map_name, root_rel, out_buf, out_len) == 0)
        return 0;
    }
  }
  return swat3_vfs_slurp(vfs, global_rel, out_buf, out_len);
}

int swat3_ballistics_load_mission_armor(struct swat3_ballistics_catalog *cat,
                                        struct swat3_vfs *vfs,
                                        const char *map_name,
                                        const char *cls_key,
                                        int allow_loose)
{
  if (!cat || !valid_armor_key(cls_key))
    return -1;
  int existing = swat3_ballistics_find_armor(cat, cls_key);
  if (existing >= 0)
    return existing;
  if (!vfs)
    return -1;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (slurp_armor_data(vfs, map_name, cls_key, allow_loose, &buf, &len) != 0)
    return -1;
  int idx = -1;
  int rc = parse_armor_buf(cat, cls_key, buf, len, &idx);
  free(buf);
  if (rc == 0) {
    size_t extra = cat->narmors > cat->base_narmors
                 ? (cat->narmors - cat->base_narmors) : 0u;
    cat->overlay_signature = compute_armor_overlay_signature(
        cat->armors + cat->base_narmors, extra);
  }
  return rc == 0 ? idx : -1;
}

int swat3_ballistics_stage_mission_armors(const struct swat3_ballistics_catalog *base_cat,
                                          const struct swat3_roster_catalog *roster,
                                          struct swat3_vfs *vfs,
                                          const char *map_name,
                                          int allow_loose,
                                          struct swat3_armor_def *out_armors,
                                          size_t out_cap,
                                          size_t *out_narmors,
                                          uint64_t *out_overlay_sig)
{
  if (!base_cat || !out_narmors || !out_overlay_sig)
    return -1;
  *out_narmors = 0;
  *out_overlay_sig = 0ULL;
  if (!vfs || !roster || !roster->chars)
    return 0;

  size_t base_n = base_cat->base_narmors;
  if (base_n > base_cat->narmors)
    base_n = base_cat->narmors;

  size_t count = 0;
  for (uint32_t i = roster->base_nchars; i < roster->nchars; i++) {
    const char *ak = roster->chars[i].armor;
    if (!valid_armor_key(ak))
      continue;
    int seen = 0;
    for (size_t b = 0; b < base_n; b++) {
      if (b_ieq(base_cat->armors[b].key, ak)) {
        seen = 1;
        break;
      }
    }
    for (size_t s = 0; s < count && !seen; s++) {
      if (b_ieq(out_armors[s].key, ak)) {
        seen = 1;
        break;
      }
    }
    if (seen)
      continue;
    if (!out_armors || count >= out_cap || base_n + count >= SWAT3_MAX_ARMOR_TYPES)
      return -1;
    uint8_t *buf = NULL;
    size_t len = 0;
    if (slurp_armor_data(vfs, map_name, ak, allow_loose, &buf, &len) != 0)
      continue;
    int prc = parse_armor_def(ak, buf, len, &out_armors[count]);
    free(buf);
    if (prc == 0)
      count++;
  }
  *out_narmors = count;
  *out_overlay_sig = compute_armor_overlay_signature(out_armors, count);
  return 0;
}

void swat3_ballistics_commit_mission_armors(struct swat3_ballistics_catalog *cat,
                                            const struct swat3_armor_def *armors,
                                            size_t narmors,
                                            uint64_t overlay_sig)
{
  if (!cat)
    return;
  (void)overlay_sig;
  cat->narmors = cat->base_narmors;
  if (armors && narmors > 0) {
    for (size_t i = 0; i < narmors && cat->narmors < SWAT3_MAX_ARMOR_TYPES; i++)
      cat->armors[cat->narmors++] = armors[i];
  }
  size_t extra = cat->narmors > cat->base_narmors
               ? (cat->narmors - cat->base_narmors) : 0u;
  cat->overlay_signature = extra > 0
                         ? compute_armor_overlay_signature(cat->armors + cat->base_narmors, extra)
                         : 0ULL;
}

int swat3_ballistics_find_ammo(const struct swat3_ballistics_catalog *cat, const char *key)
{
  if (!cat || !key || !*key) return -1;
  for (size_t i = 0; i < cat->nammo; i++)
    if (b_ieq(cat->ammo[i].key, key)) return (int)i;
  return -1;
}

int swat3_ballistics_find_armor(const struct swat3_ballistics_catalog *cat, const char *key)
{
  if (!cat || !key || !*key) return -1;
  for (size_t i = 0; i < cat->narmors; i++)
    if (b_ieq(cat->armors[i].key, key)) return (int)i;
  return -1;
}

enum swat3_mat_class swat3_ballistics_classify_texture(const char *tex_name,
                                                       float *out_default_thickness)
{
  float thick = 16.0f;
  enum swat3_mat_class mat = SWAT3_MAT_DEFAULT;
  if (tex_name && *tex_name) {
    if (b_icontains(tex_name, "glass") || b_icontains(tex_name, "win") ||
        b_icontains(tex_name, "mirror") || b_icontains(tex_name, "pane")) {
      mat = SWAT3_MAT_GLASS; thick = 0.5f;
    } else if (b_icontains(tex_name, "creak")) {
      mat = SWAT3_MAT_CREAKY_WOOD; thick = 2.0f;
    } else if (b_icontains(tex_name, "wood") || b_icontains(tex_name, "door") ||
               b_icontains(tex_name, "cab") || b_icontains(tex_name, "desk") ||
               b_icontains(tex_name, "oak") || b_icontains(tex_name, "pine") ||
               b_icontains(tex_name, "plank") || b_icontains(tex_name, "trim") ||
               b_icontains(tex_name, "panel") || b_icontains(tex_name, "frame") ||
               b_icontains(tex_name, "shutter") || b_icontains(tex_name, "fence") ||
               b_icontains(tex_name, "bench") || b_icontains(tex_name, "table") ||
               b_icontains(tex_name, "chair")) {
      mat = SWAT3_MAT_WOOD; thick = 2.0f;
    } else if (b_icontains(tex_name, "carpet") || b_icontains(tex_name, "rug")) {
      mat = SWAT3_MAT_CARPET; thick = 1.0f;
    } else if (b_icontains(tex_name, "steel") || b_icontains(tex_name, "armor") ||
               b_icontains(tex_name, "safe")) {
      mat = SWAT3_MAT_STEEL; thick = 6.0f;
    } else if (b_icontains(tex_name, "metal") || b_icontains(tex_name, "vent") ||
               b_icontains(tex_name, "duct") || b_icontains(tex_name, "locker") ||
               b_icontains(tex_name, "iron") || b_icontains(tex_name, "chrome") ||
               b_icontains(tex_name, "alum") || b_icontains(tex_name, "pipe") ||
               b_icontains(tex_name, "grate") || b_icontains(tex_name, "fridge") ||
               b_icontains(tex_name, "freezer") || b_icontains(tex_name, "oven") ||
               b_icontains(tex_name, "sink") || b_icontains(tex_name, "car_") ||
               b_icontains(tex_name, "sedan") || b_icontains(tex_name, "truck") ||
               b_icontains(tex_name, "van_") || b_icontains(tex_name, "minivan")) {
      mat = SWAT3_MAT_SHEET_METAL; thick = 0.8f;
    } else if (b_icontains(tex_name, "brick") || b_icontains(tex_name, "conc") ||
               b_icontains(tex_name, "stone") || b_icontains(tex_name, "cinder") ||
               b_icontains(tex_name, "tile") || b_icontains(tex_name, "marble") ||
               b_icontains(tex_name, "granite") || b_icontains(tex_name, "asphalt") ||
               b_icontains(tex_name, "stucco") || b_icontains(tex_name, "cement") ||
               b_icontains(tex_name, "pave") || b_icontains(tex_name, "curb")) {
      mat = SWAT3_MAT_BRICK; thick = 6.0f;
    } else if (b_icontains(tex_name, "plaster") || b_icontains(tex_name, "wall") ||
               b_icontains(tex_name, "ceil") || b_icontains(tex_name, "dry") ||
               b_icontains(tex_name, "sheetrock") || b_icontains(tex_name, "gypsum") ||
               b_icontains(tex_name, "paint") || b_icontains(tex_name, "wallpaper")) {
      mat = SWAT3_MAT_PLASTER; thick = 3.0f;
    } else if (b_icontains(tex_name, "water") || b_icontains(tex_name, "pool") ||
               b_icontains(tex_name, "liq")) {
      mat = SWAT3_MAT_LIQUID; thick = 4.0f;
    } else if (b_icontains(tex_name, "mud")) {
      mat = SWAT3_MAT_MUD; thick = 4.0f;
    } else if (b_icontains(tex_name, "grav") || b_icontains(tex_name, "sand")) {
      mat = SWAT3_MAT_GRAVEL; thick = 4.0f;
    }
  }
  if (out_default_thickness) *out_default_thickness = thick;
  return mat;
}

enum swat3_body_zone swat3_ballistics_hit_zone(float hit_y, float foot_y,
                                               float top_h, float lat_right)
{
  if (top_h < 10.f) top_h = 68.f;
  float rel = (hit_y - foot_y) / top_h;
  if (rel < 0.f) rel = 0.f;
  if (rel > 1.f) rel = 1.f;

  if (rel >= 0.86f) return SWAT3_ZONE_HEAD;
  if (rel >= 0.80f) return SWAT3_ZONE_NECK;
  if (rel >= 0.44f) {
    if (fabsf(lat_right) > 6.5f) {
      int right = lat_right >= 0.f;
      if (rel >= 0.70f) return right ? SWAT3_ZONE_R_SHOULDER : SWAT3_ZONE_L_SHOULDER;
      if (rel >= 0.60f) return right ? SWAT3_ZONE_R_ELBOW : SWAT3_ZONE_L_ELBOW;
      if (rel >= 0.50f) return right ? SWAT3_ZONE_R_FOREARM : SWAT3_ZONE_L_FOREARM;
      return right ? SWAT3_ZONE_R_HAND : SWAT3_ZONE_L_HAND;
    }
    return (rel >= 0.60f) ? SWAT3_ZONE_CHEST : SWAT3_ZONE_ABDOMEN;
  }
  if (rel >= 0.34f) return SWAT3_ZONE_PELVIS;

  int right = lat_right >= 0.f;
  if (rel >= 0.23f) return right ? SWAT3_ZONE_R_THIGH : SWAT3_ZONE_L_THIGH;
  if (rel >= 0.15f) return right ? SWAT3_ZONE_R_KNEE : SWAT3_ZONE_L_KNEE;
  if (rel >= 0.06f) return right ? SWAT3_ZONE_R_SHIN : SWAT3_ZONE_L_SHIN;
  return right ? SWAT3_ZONE_R_FOOT : SWAT3_ZONE_L_FOOT;
}

int swat3_ballistics_armor_damage(const struct swat3_ammo_def *ammo,
                                  const struct swat3_armor_def *armor,
                                  enum swat3_body_zone zone,
                                  float dist, float energy_scale,
                                  int *out_eff_armor, int *out_skill_pct)
{
  if (!ammo || (unsigned)zone >= SWAT3_BODY_ZONE_COUNT)
    return 0;
  int zone_armor = armor ? (int)armor->zones[zone].armor_pct : 0;
  /* APPercent removes that percentage of armor's effectiveness; negative AP
   * values increase armor attenuation (e.g. buckshot -20 -> 1.2x armor). */
  int eff_armor = (zone_armor * (100 - ammo->ap_pct)) / 100;
  if (eff_armor < 0) eff_armor = 0;
  if (eff_armor > 95) eff_armor = 95;
  if (out_eff_armor) *out_eff_armor = eff_armor;
  if (out_skill_pct) *out_skill_pct = (int)ammo->body[zone].skill_pct;

  uint16_t raw_hp = ammo->body[zone].health_pct;
  if (raw_hp == 0 || energy_scale <= 0.f) return 0;
  float pb = (dist <= 120.f) ? ammo->point_blank_mul : 1.0f;
  float dmg_f = (float)raw_hp * pb * energy_scale * (float)(100 - eff_armor) * 0.01f;
  int dmg = (int)lroundf(dmg_f);
  if (dmg < 1 && energy_scale > 0.05f && eff_armor < 95)
    dmg = 1;
  return dmg;
}

static void push_decal_slot(struct swat3_sim *sim, int16_t door_idx,
                            const char *sprite, enum swat3_mat_class mat,
                            int is_exit, struct swat3_vec3 pos,
                            struct swat3_vec3 normal)
{
  if (!sim || !sprite || !*sprite) return;
  size_t idx = sim->decal_cursor % SWAT3_MAX_DECALS;
  sim->decal_cursor = (sim->decal_cursor + 1u) % SWAT3_MAX_DECALS;
  if (sim->ndecals < SWAT3_MAX_DECALS) sim->ndecals++;
  struct swat3_decal *dc = &sim->decals[idx];
  dc->active = 1;
  dc->is_exit = (uint8_t)(is_exit ? 1 : 0);
  dc->mat = (uint8_t)mat;
  dc->pad = 0;
  dc->door_idx = door_idx;
  dc->pos = pos;
  dc->normal = normal;
  b_copy(dc->sprite, sizeof dc->sprite, sprite);
}

void swat3_ballistics_push_decal(struct swat3_sim *sim, const char *sprite,
                                 enum swat3_mat_class mat, int is_exit,
                                 struct swat3_vec3 pos, struct swat3_vec3 normal)
{
  push_decal_slot(sim, -1, sprite, mat, is_exit, pos, normal);
}

void swat3_ballistics_push_door_decal(struct swat3_sim *sim, int door_idx,
                                      const char *sprite, enum swat3_mat_class mat,
                                      int is_exit, struct swat3_vec3 world_pos,
                                      struct swat3_vec3 world_normal)
{
  if (!sim || door_idx < 0 || (size_t)door_idx >= sim->ndoors ||
      door_idx > INT16_MAX) {
    swat3_ballistics_push_decal(sim, sprite, mat, is_exit, world_pos, world_normal);
    return;
  }
  const struct swat3_door *d = &sim->doors[door_idx];
  struct swat3_vec3 lpos = world_pos;
  struct swat3_vec3 lnrm = world_normal;
  if (d->door_flags & SWAT3_DOOR_SLIDING) {
    struct swat3_vec3 ofs = swat3_door_offset(d);
    lpos.x -= ofs.x; lpos.y -= ofs.y; lpos.z -= ofs.z;
  } else if (fabsf(d->open_deg) > 0.05f) {
    float rad = -d->open_deg * (3.14159265f / 180.0f);
    float c = cosf(rad), s = sinf(rad);
    float dx = lpos.x - d->hinge.x, dz = lpos.z - d->hinge.z;
    lpos.x = d->hinge.x + dx * c - dz * s;
    lpos.z = d->hinge.z + dx * s + dz * c;
    float nx = lnrm.x, nz = lnrm.z;
    lnrm.x = nx * c - nz * s;
    lnrm.z = nx * s + nz * c;
  }
  push_decal_slot(sim, (int16_t)door_idx, sprite, mat, is_exit, lpos, lnrm);
}

static const char *wound_sprite(const struct swat3_armor_def *armor,
                                enum swat3_body_zone zone, int wound_size)
{
  if (!armor) return "";
  const struct swat3_armor_zone *az = &armor->zones[zone];
  if (wound_size == 0) return az->ltl_entry;
  if (wound_size == 2) return az->large_entry;
  return az->small_entry;
}

static void maybe_push_wound_fx(struct swat3_sim *sim, const struct swat3_armor_def *armor,
                                enum swat3_body_zone zone, int wound_size, int dmg,
                                int less_lethal, int eff_armor,
                                struct swat3_vec3 hit_pos, struct swat3_vec3 normal)
{
  const char *ws = wound_sprite(armor, zone, wound_size);
  swat3_ballistics_push_decal(sim, ws, SWAT3_MAT_DEFAULT, 0, hit_pos, normal);
  if (b_icontains(ws, "bleed") || b_icontains(ws, "blood") ||
      (eff_armor < 20 && dmg > 0 && !less_lethal && !b_icontains(ws, "vest"))) {
    swat3_sim_push_vfx(sim, SWAT3_VFX_BLOOD_SPRAY, "blood_drop_sm0",
                       hit_pos, normal, 14.f, 10u);
  }
}

struct roe_mask {
  uint64_t npc_bits;
  int player;
};

static void apply_hit_internal(struct swat3_sim *sim, int shooter_npc_idx,
                               int target_npc_idx, int ammo_idx,
                               enum swat3_body_zone zone, float dist,
                               float energy_scale, struct swat3_vec3 hit_pos,
                               struct swat3_vec3 normal, struct swat3_vec3 dir,
                               struct roe_mask *roe_charged)
{
  if (!sim || ammo_idx < 0 || (size_t)ammo_idx >= sim->ballistics.nammo)
    return;
  if ((unsigned)zone >= SWAT3_BODY_ZONE_COUNT) zone = SWAT3_ZONE_CHEST;
  const struct swat3_ammo_def *ammo = &sim->ballistics.ammo[ammo_idx];
  const struct swat3_ammo_body_cell *cell = &ammo->body[zone];
  float hit_scale = fminf(1.0f, fmaxf(0.0f, energy_scale));
  const int is_adv = swat3_mp_is_adversarial(sim);
  const int shooter_slot = (shooter_npc_idx == -1) ? 0
                         : swat3_mp_npc_slot(sim, shooter_npc_idx);
  int is_swat_shooter = (shooter_npc_idx < 0) ||
                        ((size_t)shooter_npc_idx < sim->nnpcs &&
                         sim->npcs[shooter_npc_idx].role == SWAT3_ROLE_OFFICER);

  if (target_npc_idx == -1) {
    if (sim->player.health <= 0) return;
    const struct swat3_armor_def *armor = NULL;
    if (sim->ballistics.narmors > 0) {
      uint8_t aid = sim->player.inj.armor_id;
      size_t idx = (aid < sim->ballistics.narmors) ? aid : (size_t)sim->ballistics.armor_swt;
      if (idx < sim->ballistics.narmors) armor = &sim->ballistics.armors[idx];
    }
    int eff_armor = 0, sk = 0;
    int dmg = swat3_ballistics_armor_damage(ammo, armor, zone, dist, energy_scale,
                                            &eff_armor, &sk);
    int ff_lead = 0;
    if (!is_adv && is_swat_shooter && shooter_npc_idx >= 0 &&
        (!roe_charged || !roe_charged->player)) {
      if (roe_charged) roe_charged->player = 1;
      sim->score.roe_penalties += 25;
      ff_lead = 1;
    }
    sim->player.inj.wounded_zones |= (1u << (unsigned)zone);
    sim->player.inj.last_hit_zone = (uint8_t)zone;
    int add_sk = (int)lroundf((float)sk * hit_scale);
    int new_sk = (int)sim->player.inj.skill_loss + add_sk;
    sim->player.inj.skill_loss = (uint16_t)(new_sk > 200 ? 200 : new_sk);
    int limb_add = (int)lroundf(35.0f * hit_scale);
    if (limb_add < 5 && hit_scale > 0.f) limb_add = 5;
    if (zone >= SWAT3_ZONE_R_THIGH) {
      int li = (int)sim->player.inj.leg_injury + limb_add;
      sim->player.inj.leg_injury = (uint8_t)(li > 100 ? 100 : li);
    } else if (zone >= SWAT3_ZONE_R_SHOULDER && zone <= SWAT3_ZONE_L_HAND) {
      int ai = (int)sim->player.inj.arm_injury + limb_add;
      sim->player.inj.arm_injury = (uint8_t)(ai > 100 ? 100 : ai);
    }
    int pre_hp = sim->player.health;
    maybe_push_wound_fx(sim, armor, zone, cell->wound_size, dmg, ammo->less_lethal,
                        eff_armor, hit_pos, normal);
    if (ammo->less_lethal) {
      sim->flash_blind = fmaxf(sim->flash_blind, 0.35f);
      if (cell->health_pct > 0 && dmg > 0 && zone <= SWAT3_ZONE_NECK)
        sim->player.health -= dmg / 2;
    } else {
      sim->player.health -= dmg;
    }
    if (is_adv)
      swat3_mp_on_damage(sim, shooter_slot, 0, -1, pre_hp - sim->player.health);
    if (!is_adv && pre_hp >= 100 && sim->player.health < 100 && sim->player.health > 0) {
      sim->score.officers_injured++;
      swat3_sim_note_officer_injured(sim, 0, sim->player.pos);
    }
    if (sim->player.health <= 0) {
      if (!is_adv && pre_hp < 100 && sim->score.officers_injured > 0)
        sim->score.officers_injured--;
      sim->player.health = 0;
      sim->player.inj.incap_lethal = (zone == SWAT3_ZONE_HEAD || dmg >= 80) ? 2 : 1;
      if (is_adv) {
        swat3_mp_on_incap(sim, shooter_slot, 0, -1);
      } else {
        sim->score.officers_down++;
        sim->score.mission_failed = 1;
        swat3_sim_note_officer_down(sim, 0, sim->player.pos);
      }
    }
    if (!is_adv && ff_lead)
      swat3_sim_note_officer_ff(sim, 0, sim->player.pos);
    return;
  }

  if (target_npc_idx < 0 || (size_t)target_npc_idx >= sim->nnpcs)
    return;
  struct swat3_npc *t = &sim->npcs[target_npc_idx];
  if (!t->active || t->state == SWAT3_NPC_INCAPACITATED)
    return;

  const struct swat3_armor_def *armor = NULL;
  if (sim->ballistics.narmors > 0) {
    uint8_t aid = t->inj.armor_id;
    size_t idx = (aid < sim->ballistics.narmors) ? aid : (size_t)sim->ballistics.armor_default;
    if (idx < sim->ballistics.narmors) armor = &sim->ballistics.armors[idx];
  }
  int eff_armor = 0, sk = 0;
  int dmg = swat3_ballistics_armor_damage(ammo, armor, zone, dist, energy_scale,
                                          &eff_armor, &sk);
  maybe_push_wound_fx(sim, armor, zone, cell->wound_size, dmg, ammo->less_lethal,
                      eff_armor, hit_pos, normal);

  int can_charge = 1;
  uint64_t target_bit = 0ULL;
  if (target_npc_idx >= 0 && target_npc_idx < 64) {
    target_bit = 1ULL << (unsigned)target_npc_idx;
    if (roe_charged && (roe_charged->npc_bits & target_bit) != 0ULL)
      can_charge = 0;
  }

  int pre_hp = t->health;
  int ff_officer = 0;
  int is_ltl = ammo->less_lethal;
  if (is_ltl) {
    int is_taser = b_icontains(ammo->key, "Taser") || b_icontains(ammo->key, "Stingray");
    int is_pepper = b_icontains(ammo->key, "PepperSpray") || b_icontains(ammo->key, "CSBall");
    int is_swat4_ltl = is_taser || is_pepper ||
                       b_icontains(ammo->key, "LessLethal") ||
                       b_icontains(ammo->key, "Beanbag") ||
                       b_icontains(ammo->key, "TripleBaton");
    if (!is_adv && is_swat_shooter && shooter_npc_idx != target_npc_idx && can_charge &&
        (t->role == SWAT3_ROLE_OFFICER || t->state == SWAT3_NPC_CUFFED)) {
      if (roe_charged) roe_charged->npc_bits |= target_bit;
      sim->score.roe_penalties += 25;
      if (sim->swat4.flags & SWAT4_SIM_ACTIVE) {
        if ((sim->swat4.roe_unauth & 0x0fu) < 15u)
          sim->swat4.roe_unauth++;
      }
      if (t->role == SWAT3_ROLE_OFFICER)
        ff_officer = 1;
      else
        swat3_sim_push_radio(sim, "TOC: Cease fire! Unauthorized use of force!");
    }
    float stun_d = is_taser ? 6.0f : is_pepper ? 5.0f : 4.0f;
    float moral_d = is_taser ? 0.80f : is_pepper ? 0.65f : 0.55f;
    t->stun_sec = fmaxf(t->stun_sec, stun_d);
    t->morale -= moral_d;
    if (is_pepper && t->inj.gas_ticks < 120)
      t->inj.gas_ticks = 120;
    if (b_icontains(ammo->key, "CSBall"))
      swat3_items_spawn_pepper_cloud(sim, hit_pos);
    if (t->morale < 0.0f) t->morale = 0.0f;
    if (t->role != SWAT3_ROLE_OFFICER &&
        t->state != SWAT3_NPC_CUFFED &&
        t->morale < 0.45f) {
      t->state = SWAT3_NPC_SURRENDERING;
      swat3_sim_drop_npc_weapons(sim, t);
    }
    swat3_sim_emit_npc_voice(sim, t,
                             is_taser ? SWAT3_VO_TASER
                           : is_pepper ? SWAT3_VO_GAS
                                       : SWAT3_VO_BEANBAG);
    if (cell->health_pct > 0 && dmg > 0 && (is_swat4_ltl || zone <= SWAT3_ZONE_NECK)) {
      int sub = dmg / 2;
      if (sub < 1) sub = 1;
      if (is_swat4_ltl) {
        if (t->health > sub + 1) t->health -= sub;
        else if (t->health > 1) t->health = 1;
      } else {
        t->health -= dmg / 2;
      }
    }
  } else {
    int bad_deadly = swat3_role_is_noncombatant(t->role) || t->friendly ||
                     t->role == SWAT3_ROLE_OFFICER ||
                     t->state == SWAT3_NPC_SURRENDERING || t->state == SWAT3_NPC_CUFFED;
    if ((sim->swat4.flags & SWAT4_SIM_ACTIVE) && t->role == SWAT3_ROLE_SUSPECT && !t->friendly) {
      if (!t->armed || (t->state != SWAT3_NPC_ENGAGING && t->fire_cooldown == 0))
        bad_deadly = 1;
    }
    if (!is_adv && is_swat_shooter && shooter_npc_idx != target_npc_idx && can_charge && bad_deadly) {
      if (roe_charged) roe_charged->npc_bits |= target_bit;
      sim->score.roe_penalties += 25;
      if (sim->swat4.flags & SWAT4_SIM_ACTIVE) {
        uint8_t hi = (uint8_t)((sim->swat4.roe_unauth >> 4) & 0x0fu);
        if (hi < 15u)
          sim->swat4.roe_unauth = (uint8_t)((sim->swat4.roe_unauth & 0x0fu) | ((hi + 1u) << 4));
      }
      if (t->role == SWAT3_ROLE_OFFICER)
        ff_officer = 1;
      else
        swat3_sim_push_radio(sim, "TOC: Cease fire! Unauthorized deadly force!");
    }
    t->inj.wounded_zones |= (1u << (unsigned)zone);
    t->inj.last_hit_zone = (uint8_t)zone;
    int add_sk = (int)lroundf((float)sk * hit_scale);
    int new_sk = (int)t->inj.skill_loss + add_sk;
    t->inj.skill_loss = (uint16_t)(new_sk > 200 ? 200 : new_sk);
    int limb_add = (int)lroundf(35.0f * hit_scale);
    if (limb_add < 5 && hit_scale > 0.f) limb_add = 5;
    if (zone >= SWAT3_ZONE_R_THIGH) {
      int li = (int)t->inj.leg_injury + limb_add;
      t->inj.leg_injury = (uint8_t)(li > 100 ? 100 : li);
    } else if (zone >= SWAT3_ZONE_R_SHOULDER && zone <= SWAT3_ZONE_L_HAND) {
      int ai = (int)t->inj.arm_injury + limb_add;
      t->inj.arm_injury = (uint8_t)(ai > 100 ? 100 : ai);
    }
    t->health -= dmg;
    t->morale -= 0.35f * hit_scale;
    if (t->morale < 0.0f) t->morale = 0.0f;
  }

  int target_slot = is_adv ? swat3_mp_npc_slot(sim, target_npc_idx)
                  : ((t->role == SWAT3_ROLE_OFFICER)
                     ? swat3_sim_officer_slot_of_npc(sim, (size_t)target_npc_idx) : -1);
  if (is_adv) {
    swat3_mp_on_damage(sim, shooter_slot, target_slot, target_npc_idx, pre_hp - t->health);
  } else {
    if (swat3_role_is_noncombatant(t->role) && pre_hp >= 100 && t->health < 100)
      sim->score.hostages_injured++;
    else if (t->role == SWAT3_ROLE_OFFICER && pre_hp >= 100 && t->health < 100 && t->health > 0) {
      sim->score.officers_injured++;
      swat3_sim_note_officer_injured(sim, target_slot, t->pos);
    }
  }

  if (t->health <= 0) {
    int lethal = (zone == SWAT3_ZONE_HEAD || zone == SWAT3_ZONE_NECK || dmg >= 80) ? 2 : 1;
    if (!is_adv && t->role == SWAT3_ROLE_OFFICER && pre_hp < 100 && sim->score.officers_injured > 0)
      sim->score.officers_injured--;
    t->health = 0;
    t->state = SWAT3_NPC_INCAPACITATED;
    if (sim->physics_fx)
      swat3_physics_fx_spawn_ragdoll(sim->physics_fx, target_npc_idx, t->pos,
                                    t->yaw_rad, dir, 140.f, t->pos.y);
    t->inj.incap_lethal = (uint8_t)lethal;
    if (is_adv)
      swat3_mp_on_incap(sim, shooter_slot, target_slot, target_npc_idx);
    swat3_sim_drop_npc_weapons(sim, t);
    swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, t->pos, -1, "Bodyfall_*");
    swat3_sim_emit_npc_voice(sim, t, SWAT3_VO_DOWN);
    if (!is_adv) {
      if (swat3_role_is_noncombatant(t->role)) {
        if (lethal == 2) {
          sim->score.hostages_killed++;
          sim->score.mission_failed = 1;
        }
      } else if (t->role == SWAT3_ROLE_OFFICER) {
        sim->score.officers_down++;
        swat3_sim_note_officer_down(sim, target_slot, t->pos);
      } else if (t->role == SWAT3_ROLE_SUSPECT && !t->friendly) {
        if (lethal == 2)
          sim->score.suspects_killed++;
        for (size_t k = 0; k < sim->nnpcs; k++) {
          if ((int)k == target_npc_idx)
            continue;
          struct swat3_npc *ally = &sim->npcs[k];
          if (!ally->active || ally->role != SWAT3_ROLE_SUSPECT || ally->friendly ||
              ally->state >= SWAT3_NPC_SURRENDERING || !ally->armed)
            continue;
          if (fabsf(ally->pos.y - t->pos.y) > 96.0f)
            continue;
          float dx = ally->pos.x - t->pos.x, dz = ally->pos.z - t->pos.z;
          if (dx * dx + dz * dz <= 320.0f * 320.0f) {
            ally->morale = fmaxf(0.0f, ally->morale - 0.14f);
            if (ally->state < SWAT3_NPC_ALERTED)
              ally->state = SWAT3_NPC_ALERTED;
            sim->npc_alert_pos[k] = t->pos;
            sim->npc_has_alert[k] = 1u;
            sim->npc_alert_kind[k] = 0u;
            sim->npc_reroute_mask[k] = 0u;
            sim->npc_reroute_cell[k] = 0u;
          }
        }
      }
    }
  } else if (!is_ltl && dmg > 0) {
    swat3_sim_emit_npc_voice(sim, t, SWAT3_VO_INJURED);
  }
  {
    float fx = cosf(t->yaw_rad), fz = sinf(t->yaw_rad);
    float rx = fz, rz = -fx;
    float df = normal.x * fx + normal.z * fz;
    float dr = normal.x * rx + normal.z * rz;
    unsigned hdir = (fabsf(df) >= fabsf(dr)) ? (df >= 0.f ? 0u : 1u) : (dr < 0.f ? 2u : 3u);
    t->ai_flags = (uint8_t)((t->ai_flags & ~(SWAT3_AI_FLAG_HIT_DIR_MASK | SWAT3_AI_FLAG_ANIM_EV_MASK)) |
                            (hdir << SWAT3_AI_FLAG_HIT_DIR_SHIFT) |
                            (1u << SWAT3_AI_FLAG_ANIM_EV_SHIFT));
    if (t->ai_mode == SWAT3_AI_MODE_HIDING ||
        t->ai_mode == SWAT3_AI_MODE_FAKE_SURRENDER ||
        (t->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER &&
         (t->state == SWAT3_NPC_INCAPACITATED || t->state == SWAT3_NPC_SURRENDERING || t->stun_sec > 0.f))) {
      t->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
      t->ai_target_p1 = 0u;
      t->ai_timer = 0u;
      t->crouched = 0u;
    }
  }
  if (ff_officer && target_slot >= 0)
    swat3_sim_note_officer_ff(sim, target_slot, t->pos);
}

void swat3_ballistics_apply_hit(struct swat3_sim *sim, int shooter_npc_idx,
                                int target_npc_idx, int ammo_idx,
                                enum swat3_body_zone zone, float dist,
                                float energy_scale, struct swat3_vec3 hit_pos,
                                struct swat3_vec3 normal)
{
  apply_hit_internal(sim, shooter_npc_idx, target_npc_idx, ammo_idx, zone,
                     dist, energy_scale, hit_pos, normal,
                     (struct swat3_vec3){-normal.x, -normal.y, -normal.z}, NULL);
}

static int is_launcher_ammo_key(const struct swat3_ammo_def *a)
{
  if (!a || !a->has_body) return 1;
  const char *k = a->key;
  if (!k || !*k) return 1;
  if (strlen(k) >= 7 &&
      b_lo(k[0]) == '_' && b_lo(k[1]) == 't' && b_lo(k[2]) == 'h' &&
      b_lo(k[3]) == 'r' && b_lo(k[4]) == 'o' && b_lo(k[5]) == 'w' && k[6] == '_')
    return 1;
  if (b_ieq(k, "m79") || b_icontains(k, "40cs") ||
      b_icontains(k, "40flash") || b_icontains(k, "40mm") ||
      b_icontains(k, "HK69GL_Flashbang") || b_icontains(k, "HK69GL_CSGas") ||
      b_icontains(k, "HK69GL_Stinger"))
    return 1;
  if (b_icontains(a->name_key, "40mm") ||
      b_icontains(a->name_key, "flashbang") ||
      b_icontains(a->name_key, "canister"))
    return 1;
  return 0;
}

static int resolve_weapon_ammo(const struct swat3_ballistics_catalog *cat,
                               const struct swat3_weapon *gun, int ammo_slot)
{
  if (gun && ammo_slot >= 0 && ammo_slot < 2) {
    int id = swat3_ballistics_find_ammo(cat, gun->ammo[ammo_slot].type);
    if (id >= 0 && !is_launcher_ammo_key(&cat->ammo[id])) return id;
    if (gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS) {
      id = swat3_ballistics_find_ammo(cat, (ammo_slot == 1 ||
            b_icontains(gun->ammo[ammo_slot].type, "breach")) ? "breaching" : "buckshot");
      if (id >= 0 && !is_launcher_ammo_key(&cat->ammo[id])) return id;
    } else if (b_icontains(gun->key, "mp5") || b_icontains(gun->key, "uzi") ||
               b_icontains(gun->key, "glock") || b_icontains(gun->key, "cz75") ||
               b_icontains(gun->key, "scorp") || b_icontains(gun->key, "mak")) {
      id = swat3_ballistics_find_ammo(cat, ammo_slot == 1 ? "9mmFMJ" : "9mmHP");
      if (id >= 0 && !is_launcher_ammo_key(&cat->ammo[id])) return id;
    } else if (gun->gun_class == SWAT3_GUN_PISTOL || b_icontains(gun->key, "ump") ||
               b_icontains(gun->key, "1911")) {
      id = swat3_ballistics_find_ammo(cat, ammo_slot == 1 ? "45FMJ" : "45HP");
      if (id >= 0 && !is_launcher_ammo_key(&cat->ammo[id])) return id;
      id = swat3_ballistics_find_ammo(cat, "9mmFMJ");
      if (id >= 0 && !is_launcher_ammo_key(&cat->ammo[id])) return id;
    }
  }
  static const char *const safe_fallbacks[] = { "223", "223FMJ", "9mmFMJ", "45FMJ" };
  for (size_t i = 0; i < sizeof safe_fallbacks / sizeof safe_fallbacks[0]; i++) {
    int id = swat3_ballistics_find_ammo(cat, safe_fallbacks[i]);
    if (id >= 0 && !is_launcher_ammo_key(&cat->ammo[id])) return id;
  }
  for (size_t i = 0; i < cat->nammo; i++) {
    const struct swat3_ammo_def *a = &cat->ammo[i];
    if (!is_launcher_ammo_key(a) && !a->less_lethal && !a->buckshot)
      return (int)i;
  }
  for (size_t i = 0; i < cat->nammo; i++) {
    if (!is_launcher_ammo_key(&cat->ammo[i]))
      return (int)i;
  }
  return -1;
}

static uint32_t next_rng(struct swat3_sim *sim)
{
  uint32_t x = sim->rng_state ? sim->rng_state : 0x9e3779b9u;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  sim->rng_state = x;
  return x;
}

enum seg_hit_kind { SEG_NONE = 0, SEG_WALL, SEG_DOOR, SEG_NPC, SEG_PLAYER };

struct seg_hit {
  enum seg_hit_kind kind;
  float dist;
  int idx;
  enum swat3_mat_class mat;
  float thickness;
  struct swat3_vec3 pos;
  struct swat3_vec3 normal;
};

static int point_in_poly3d(struct swat3_vec3 hp, const struct swat3_plane *pl,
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

enum { TRACE_BLOCK_FACES = SWAT3_TRACE_BLOCK_FACES, TRACE_BLOCK_MIN_FACES = 128 };

struct swat3_trace_block {
  float lower[3], upper[3];
};

struct trace_window {
  double origin[3], inverse[3], tolerance[3];
};

static int bounded_coordinate(float value)
{
  /* Keep the original float plane intersections finite. Extreme or
   * non-finite scene data stays on the unfiltered query path. */
  return fabsf(value) <= 0x1p35f;
}

void swat3_ballistics_prepare_scene(struct swat3_sim *sim)
{
  const struct swat3_scn *scene = &sim->scn;
  if (sim->trace_blocks || scene->npolys < TRACE_BLOCK_MIN_FACES ||
      !scene->polys || !scene->planes || !scene->verts || !scene->indices)
    return;

  const uint32_t count = (scene->npolys - 1) / TRACE_BLOCK_FACES + 1;
  struct swat3_trace_block *blocks = malloc((size_t)count * sizeof *blocks);
  if (!blocks)
    return;

  for (uint32_t group = 0; group < count; group++) {
    struct swat3_trace_block *block = &blocks[group];
    *block = (struct swat3_trace_block){{FLT_MAX, FLT_MAX, FLT_MAX},
                                      {-FLT_MAX, -FLT_MAX, -FLT_MAX}};
    const uint32_t first = group * TRACE_BLOCK_FACES;
    const uint32_t limit = scene->npolys - first < TRACE_BLOCK_FACES ?
                           scene->npolys : first + TRACE_BLOCK_FACES;
    for (uint32_t i = first; i < limit; i++) {
      const struct swat3_scn_poly *p = &scene->polys[i];
      if (p->num_verts < 3 || p->plane_idx >= scene->nplanes)
        continue;
      const struct swat3_plane *plane = &scene->planes[p->plane_idx];
      if (p->first_corner > scene->ncorners || p->num_verts > scene->ncorners - p->first_corner ||
          !bounded_coordinate(plane->nx) || !bounded_coordinate(plane->ny) ||
          !bounded_coordinate(plane->nz) || !bounded_coordinate(plane->dist))
        goto fallback;
      for (uint32_t j = 0; j < p->num_verts; j++) {
        const uint32_t index = scene->indices[p->first_corner + j];
        if (index >= scene->nverts)
          goto fallback;
        const struct swat3_vec3 vertex = scene->verts[index];
        const float xyz[] = {vertex.x, vertex.y, vertex.z};
        for (size_t axis = 0; axis < 3; axis++) {
          if (!bounded_coordinate(xyz[axis]))
            goto fallback;
          if (xyz[axis] < block->lower[axis]) block->lower[axis] = xyz[axis];
          if (xyz[axis] > block->upper[axis]) block->upper[axis] = xyz[axis];
        }
      }
    }
    /* Include the same face margin as point_in_poly3d below. */
    for (size_t axis = 0; axis < 3; axis++) {
      block->lower[axis] -= 0.25f;
      block->upper[axis] += 0.25f;
    }
  }
  sim->trace_blocks = blocks;
  return;

fallback:
  free(blocks);
}

static int init_trace_window(struct trace_window *window, struct swat3_vec3 eye,
                              struct swat3_vec3 direction, float minimum, float maximum)
{
  if (!bounded_coordinate(minimum) || !bounded_coordinate(maximum) || minimum > maximum)
    return 0;
  const float origin[] = {eye.x, eye.y, eye.z};
  const float delta[] = {direction.x, direction.y, direction.z};
  const double max_distance = fmax(fabs(minimum), fabs(maximum));
  for (size_t axis = 0; axis < 3; axis++) {
    if (!bounded_coordinate(origin[axis]) || !bounded_coordinate(delta[axis]))
      return 0;
    window->origin[axis] = origin[axis];
    window->inverse[axis] = delta[axis] != 0.f ? 1.0 / delta[axis] : 0.0;
    /* Cover rounding in the original eye + direction * distance evaluation,
     * with or without a fused multiply-add. */
    window->tolerance[axis] = 8.0 * FLT_EPSILON *
        (fabs(origin[axis]) + fabs(delta[axis]) * max_distance + 1.0);
  }
  return 1;
}

static int trace_block_reachable(const struct swat3_trace_block *block,
                                  const struct trace_window *window,
                                  double start, double end)
{
  if (block->lower[0] > block->upper[0])
    return 0;
  for (size_t axis = 0; axis < 3; axis++) {
    const double low = block->lower[axis] - window->origin[axis] - window->tolerance[axis];
    const double high = block->upper[axis] - window->origin[axis] + window->tolerance[axis];
    const double inverse = window->inverse[axis];
    if (inverse == 0.0) {
      if (low > 0.0 || high < 0.0)
        return 0;
      continue;
    }
    const double near = (inverse > 0 ? low : high) * inverse;
    const double far = (inverse > 0 ? high : low) * inverse;
    if (near > start) start = near;
    if (far < end) end = far;
    if (start > end)
      return 0;
  }
  return 1;
}

void swat3_ballistics_query_ray(const struct swat3_sim *sim,
                                struct swat3_vec3 origin,
                                struct swat3_vec3 delta,
                                float max_t,
                                struct swat3_trace_query *out)
{
  if (!out)
    return;
  out->active = 0;
  if (!sim || !sim->trace_blocks || sim->loaded != 1 || !bounded_coordinate(max_t) || max_t < 0.0f)
    return;
  const float o[3] = { origin.x, origin.y, origin.z };
  const float d[3] = { delta.x, delta.y, delta.z };
  for (size_t axis = 0; axis < 3; axis++) {
    if (!bounded_coordinate(o[axis]) || !bounded_coordinate(d[axis]))
      return;
    out->origin[axis] = (double)o[axis];
    out->inverse[axis] = d[axis] != 0.0f ? 1.0 / (double)d[axis] : 0.0;
    out->tolerance[axis] = 8.0 * (double)FLT_EPSILON *
                           (fabs(out->origin[axis]) + fabs((double)d[axis]) * (double)max_t + 1.0);
  }
  out->active = 1;
}

int swat3_ballistics_block_hit(const struct swat3_sim *sim,
                               uint32_t block_idx,
                               const struct swat3_trace_query *q,
                               double min_t, double max_t, float extra_pad)
{
  if (!sim || !sim->trace_blocks || !q || !q->active)
    return 1;
  const struct swat3_trace_block *block = &sim->trace_blocks[block_idx];
  if (block->lower[0] > block->upper[0])
    return 0;
  const double pad = extra_pad > 0.0f ? (double)extra_pad : 0.0;
  double start = min_t, end = max_t;
  for (size_t axis = 0; axis < 3; axis++) {
    const double low = (double)block->lower[axis] - pad - q->origin[axis] - q->tolerance[axis];
    const double high = (double)block->upper[axis] + pad - q->origin[axis] + q->tolerance[axis];
    const double inverse = q->inverse[axis];
    if (inverse == 0.0) {
      if (low > 0.0 || high < 0.0)
        return 0;
      continue;
    }
    const double near_t = (inverse > 0.0 ? low : high) * inverse;
    const double far_t = (inverse > 0.0 ? high : low) * inverse;
    if (near_t > start) start = near_t;
    if (far_t < end) end = far_t;
    if (start > end)
      return 0;
  }
  return 1;
}

int swat3_ballistics_block_column(const struct swat3_sim *sim,
                                  uint32_t block_idx,
                                  float x, float z, float min_y, float max_y,
                                  float pad_xz, float pad_y)
{
  if (!sim || !sim->trace_blocks || sim->loaded != 1 ||
      !isfinite(x) || !isfinite(z) || !isfinite(min_y) || !isfinite(max_y))
    return 1;
  const struct swat3_trace_block *b = &sim->trace_blocks[block_idx];
  if (b->lower[0] > b->upper[0])
    return 0;
  return x >= b->lower[0] - pad_xz && x <= b->upper[0] + pad_xz &&
         z >= b->lower[2] - pad_xz && z <= b->upper[2] + pad_xz &&
         max_y >= b->lower[1] - pad_y && min_y <= b->upper[1] + pad_y;
}

static struct seg_hit trace_segment(const struct swat3_sim *sim, int shooter_npc_idx,
                                    struct swat3_vec3 eye, struct swat3_vec3 dir,
                                    float min_dist, float actor_min_dist, float max_dist,
                                    const int ignore_kind[2], const int ignore_idx[2])
{
  struct seg_hit best;
  memset(&best, 0, sizeof best);
  best.dist = max_dist;
  best.idx = -1;

  if (sim->loaded == 1 && sim->scn.polys && sim->scn.planes &&
      sim->scn.verts && sim->scn.indices) {
    struct trace_window window;
    const struct swat3_trace_block *blocks = sim->trace_blocks;
    if (blocks && !init_trace_window(&window, eye, dir, min_dist, max_dist))
      blocks = NULL;
    const uint32_t count = sim->scn.npolys;
    for (uint32_t i = 0; i < count;) {
      uint32_t end = count;
      if (blocks) {
        if (count - i > TRACE_BLOCK_FACES)
          end = i + TRACE_BLOCK_FACES;
        if (!trace_block_reachable(&blocks[i / TRACE_BLOCK_FACES], &window, min_dist, best.dist)) {
          i = end;
          continue;
        }
      }
      /* Keep file order so equal-distance hits still select the same face. */
      for (; i < end; i++) {
        if ((ignore_kind[0] == SEG_WALL && (int)i == ignore_idx[0]) ||
            (ignore_kind[1] == SEG_WALL && (int)i == ignore_idx[1]))
          continue;
        const struct swat3_scn_poly *p = &sim->scn.polys[i];
        if (p->num_verts < 3 || p->plane_idx >= sim->scn.nplanes)
          continue;
        const struct swat3_plane *pl = &sim->scn.planes[p->plane_idx];
        float denom = pl->nx * dir.x + pl->ny * dir.y + pl->nz * dir.z;
        if (fabsf(denom) < 1e-4f) continue;
        float num = pl->dist - (pl->nx * eye.x + pl->ny * eye.y + pl->nz * eye.z);
        float t = num / denom;
        if (t <= min_dist || t >= best.dist) continue;
        struct swat3_vec3 hp = { eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t };
        if (point_in_poly3d(hp, pl, p, sim->scn.verts, sim->scn.nverts,
                            sim->scn.indices, sim->scn.ncorners, 0.25f) &&
            !b_nonblocking_poly(p, 1)) {
          best.kind = SEG_WALL;
          best.dist = t;
          best.idx = (int)i;
          best.pos = hp;
          float sgn = denom < 0.f ? 1.f : -1.f;
          best.normal = (struct swat3_vec3){ pl->nx * sgn, pl->ny * sgn, pl->nz * sgn };
          best.mat = swat3_ballistics_classify_texture(p->tex_name, &best.thickness);
        }
      }
    }
  }

  for (size_t di = 0; di < sim->ndoors; di++) {
    if ((ignore_kind[0] == SEG_DOOR && (int)di == ignore_idx[0]) ||
        (ignore_kind[1] == SEG_DOOR && (int)di == ignore_idx[1]))
      continue;
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d)) continue;
    if (d->breached && fabsf(d->target_deg) > 25.f) continue;
    float vx0 = d->latch.x - d->hinge.x;
    float vz0 = d->latch.z - d->hinge.z;
    if (!(d->door_flags & SWAT3_DOOR_SLIDING) && vx0 * vx0 + vz0 * vz0 > 1.0f) {
      float rad = d->open_deg * (3.14159265f / 180.0f);
      float ca = cosf(rad), sa_a = sinf(rad);
      float vx = vx0 * ca - vz0 * sa_a;
      float vz = vx0 * sa_a + vz0 * ca;
      float det = vx * dir.z - vz * dir.x;
      if (fabsf(det) > 1e-4f) {
        float dx0 = d->hinge.x - eye.x;
        float dz0 = d->hinge.z - eye.z;
        float t = (vx * dz0 - vz * dx0) / det;
        float u = (dir.x * dz0 - dir.z * dx0) / det;
        float hy = eye.y + dir.y * t;
        if (t > min_dist && t < best.dist && u >= -0.05f && u <= 1.05f &&
            hy >= d->hinge.y - 4.0f && hy <= d->hinge.y + 88.0f) {
          best.kind = SEG_DOOR;
          best.dist = t;
          best.idx = (int)di;
          best.pos = (struct swat3_vec3){ eye.x + dir.x * t, hy, eye.z + dir.z * t };
          float nlen = sqrtf(vx * vx + vz * vz);
          float nx = nlen > 1e-4f ? -vz / nlen : 1.f;
          float nz = nlen > 1e-4f ? vx / nlen : 0.f;
          if (nx * dir.x + nz * dir.z > 0.f) { nx = -nx; nz = -nz; }
          best.normal = (struct swat3_vec3){ nx, 0.f, nz };
          best.mat = (enum swat3_mat_class)d->material;
          best.thickness = d->thickness_in > 0.f ? d->thickness_in : 2.0f;
        }
      }
    }
    if (sim->loaded == 1 && sim->scn.submodels &&
        ((d->door_flags & SWAT3_DOOR_SLIDING) || fabsf(d->open_deg) < 1.0f) &&
        d->submodel_idx >= 0 && (uint32_t)d->submodel_idx < sim->scn.nsubmodels) {
      const struct swat3_scn_submodel *sm = &sim->scn.submodels[d->submodel_idx];
      if (!sm->polys || !sm->planes || !sm->verts || !sm->indices)
        continue;
      struct swat3_vec3 ofs = swat3_door_offset(d);
      struct swat3_vec3 rel_eye = { eye.x - ofs.x, eye.y - ofs.y, eye.z - ofs.z };
      for (uint32_t i = 0; i < sm->npolys; i++) {
        const struct swat3_scn_poly *p = &sm->polys[i];
        if (p->num_verts < 3 || p->plane_idx >= sm->nplanes || b_nonblocking_poly(p, 1))
          continue;
        const struct swat3_plane *pl = &sm->planes[p->plane_idx];
        float denom = pl->nx * dir.x + pl->ny * dir.y + pl->nz * dir.z;
        if (fabsf(denom) < 1e-4f) continue;
        float num = pl->dist - (pl->nx * rel_eye.x + pl->ny * rel_eye.y + pl->nz * rel_eye.z);
        float t = num / denom;
        if (t <= min_dist || t >= best.dist) continue;
        struct swat3_vec3 hp = {
          rel_eye.x + dir.x * t, rel_eye.y + dir.y * t, rel_eye.z + dir.z * t
        };
        if (point_in_poly3d(hp, pl, p, sm->verts, sm->nverts,
                            sm->indices, sm->ncorners, 0.25f)) {
          best.kind = SEG_DOOR;
          best.dist = t;
          best.idx = (int)di;
          best.pos = (struct swat3_vec3){ hp.x + ofs.x, hp.y + ofs.y, hp.z + ofs.z };
          float sgn = denom < 0.f ? 1.f : -1.f;
          best.normal = (struct swat3_vec3){ pl->nx * sgn, pl->ny * sgn, pl->nz * sgn };
          best.mat = (enum swat3_mat_class)d->material;
          best.thickness = d->thickness_in > 0.f ? d->thickness_in : 2.0f;
        }
      }
    }
  }

  float d2 = dir.x * dir.x + dir.z * dir.z;
  if (d2 >= 1e-5f) {
    for (size_t i = 0; i < sim->nnpcs; i++) {
      if ((int)i == shooter_npc_idx) continue;
      const struct swat3_npc *n = &sim->npcs[i];
      if (!n->active || n->state == SWAT3_NPC_INCAPACITATED) continue;
      float ox = n->pos.x - eye.x, oz = n->pos.z - eye.z;
      float h_dot = ox * dir.x + oz * dir.z;
      if (h_dot <= 0.f) continue;
      float t = h_dot / d2;
      if (t < actor_min_dist || t >= best.dist) continue;
      struct swat3_vec3 hp = { eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t };
      float rx = hp.x - n->pos.x, rz = hp.z - n->pos.z;
      float top = n->crouched ? n->pos.y + 44.f :
        (n->state == SWAT3_NPC_SURRENDERING || n->state == SWAT3_NPC_CUFFED)
                  ? (n->pos.y + 46.0f) : (n->pos.y + 70.0f);
      if (rx * rx + rz * rz <= 18.5f * 18.5f &&
          hp.y >= n->pos.y - 4.0f && hp.y <= top) {
        best.kind = SEG_NPC;
        best.dist = t;
        best.idx = (int)i;
        best.pos = hp;
        best.normal = (struct swat3_vec3){ -dir.x, 0.f, -dir.z };
      }
    }
    if (shooter_npc_idx >= 0 && sim->player.health > 0) {
      float ox = sim->player.pos.x - eye.x, oz = sim->player.pos.z - eye.z;
      float h_dot = ox * dir.x + oz * dir.z;
      if (h_dot > 0.f) {
        float t = h_dot / d2;
        if (t >= actor_min_dist && t < best.dist) {
          struct swat3_vec3 hp = { eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t };
          float rx = hp.x - sim->player.pos.x, rz = hp.z - sim->player.pos.z;
          float top = sim->player.pos.y + (sim->player.crouched ? 44.0f : 70.0f);
          if (rx * rx + rz * rz <= 18.5f * 18.5f &&
              hp.y >= sim->player.pos.y - 4.0f && hp.y <= top) {
            best.kind = SEG_PLAYER;
            best.dist = t;
            best.idx = -1;
            best.pos = hp;
            best.normal = (struct swat3_vec3){ -dir.x, 0.f, -dir.z };
          }
        }
      }
    }
  }
  return best;
}

static const char *throw_template_name(const char *s)
{
  if (!s || strlen(s) <= 7u) return NULL;
  static const char pfx[7] = "_throw_";
  for (int i = 0; i < 7; i++) {
    char c = s[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
    if (c != pfx[i]) return NULL;
  }
  return s + 7;
}

static int weapon_emits_muzzle_smoke(const struct swat3_weapon *gun)
{
  if (gun && (b_icontains(gun->key, "taser") || b_icontains(gun->key, "stingray") ||
              b_icontains(gun->key, "pepper") || b_icontains(gun->key, "paintball") ||
              b_icontains(gun->key, "csball")))
    return 0;
  return 1;
}

static struct swat3_vec3 ballistics_muzzle_origin(const struct swat3_sim *sim,
                                                  int shooter_npc_idx,
                                                  struct swat3_vec3 eye,
                                                  float yaw_rad, float pitch_rad,
                                                  struct swat3_vec3 dir)
{
  float fwd = shooter_npc_idx < 0 ? 24.0f : 20.0f;
  float r_off = shooter_npc_idx < 0 ? 4.5f : 3.5f;
  float u_off = shooter_npc_idx < 0 ? -3.5f : -4.0f;
  struct seg_hit hit = trace_segment(sim, shooter_npc_idx, eye, dir,
                                     0.01f, 0.0f, fwd + 4.0f,
                                     (const int[2]){ SEG_NONE, SEG_NONE },
                                     (const int[2]){ -1, -1 });
  if (hit.kind != SEG_NONE && hit.dist < fwd + 3.0f)
    fwd = fmaxf(4.0f, hit.dist - 3.0f);

  struct swat3_vec3 right = { sinf(yaw_rad), 0.0f, -cosf(yaw_rad) };
  float cp = cosf(pitch_rad), sp = sinf(pitch_rad);
  struct swat3_vec3 up = { -cosf(yaw_rad) * sp, cp, -sinf(yaw_rad) * sp };
  return (struct swat3_vec3){
    eye.x + dir.x * fwd + right.x * r_off + up.x * u_off,
    eye.y + dir.y * fwd + right.y * r_off + up.y * u_off,
    eye.z + dir.z * fwd + right.z * r_off + up.z * u_off
  };
}

void swat3_ballistics_fire(struct swat3_sim *sim, int shooter_npc_idx,
                           struct swat3_vec3 eye, float yaw_rad, float pitch_rad,
                           const struct swat3_weapon *gun, int ammo_slot,
                           float *out_first_block_dist)
{
  if (out_first_block_dist) *out_first_block_dist = 2400.0f;
  if (!sim || !sim->ballistics.nammo) return;

  int raw_id = (gun && ammo_slot >= 0 && ammo_slot < 2)
               ? swat3_ballistics_find_ammo(&sim->ballistics, gun->ammo[ammo_slot].type) : -1;
  const struct swat3_ammo_def *raw_def =
    (raw_id >= 0 && (size_t)raw_id < sim->ballistics.nammo)
    ? &sim->ballistics.ammo[raw_id] : NULL;

  const char *raw_ammo = (gun && ammo_slot >= 0 && ammo_slot < 2)
                         ? gun->ammo[ammo_slot].type : "";
  const char *throw_name = throw_template_name(raw_ammo);
  if (!throw_name && raw_def)
    throw_name = throw_template_name(raw_def->key);
  const struct swat3_ent_template *tpl =
    throw_name ? swat3_ent_templates_find(&sim->ent_templates, throw_name) : NULL;

  int is_launcher_stinger = (raw_def && b_icontains(raw_def->key, "HK69GL_Stinger")) ||
                            b_icontains(raw_ammo, "HK69GL_Stinger");
  int is_launcher_cs = (tpl && b_ieq(tpl->cls, "CSGrenade")) ||
                       (!tpl && ((raw_def && (b_ieq(raw_def->key, "_throw_40cs") || b_ieq(raw_def->key, "_throw_cs") ||
                                              b_icontains(raw_def->key, "HK69GL_CSGas"))) ||
                                 b_ieq(raw_ammo, "_throw_40cs") || b_ieq(raw_ammo, "_throw_cs") ||
                                 b_icontains(raw_ammo, "40cs") || b_icontains(raw_ammo, "HK69GL_CSGas")));
  int is_launcher_fb = (tpl && b_ieq(tpl->cls, "Flashbang")) ||
                       (!tpl && ((raw_def && (b_ieq(raw_def->key, "_throw_40flash") || b_ieq(raw_def->key, "_throw_fb") ||
                                              b_icontains(raw_def->key, "HK69GL_Flashbang"))) ||
                                 b_ieq(raw_ammo, "_throw_40flash") || b_ieq(raw_ammo, "_throw_fb") ||
                                 b_icontains(raw_ammo, "40flash") || b_icontains(raw_ammo, "HK69GL_Flashbang")));
  if (!tpl && !is_launcher_cs && !is_launcher_fb && !is_launcher_stinger &&
      gun && b_icontains(gun->key, "m79")) {
    is_launcher_cs = (ammo_slot == 1);
    is_launcher_fb = (ammo_slot != 1);
  }
  if (!tpl && !is_launcher_cs && !is_launcher_fb && !is_launcher_stinger && raw_def && !raw_def->has_body &&
      gun && (b_icontains(gun->key, "m79") || b_icontains(raw_ammo, "40") ||
              b_icontains(raw_ammo, "_throw_")) &&
      (b_ieq(raw_def->key, "m79") || b_icontains(raw_def->name_key, "40mm") ||
       b_icontains(raw_def->name_key, "flashbang") || b_icontains(raw_def->name_key, "canister"))) {
    is_launcher_cs = b_icontains(raw_def->name_key, "canister") || b_icontains(raw_def->name_key, "cs");
    is_launcher_fb = !is_launcher_cs;
  }

  /* Launcher / grenade rounds detonate on impact or use EntTemplates fuse+gravity when timed. */
  if (is_launcher_cs || is_launcher_fb || is_launcher_stinger) {
    float cp = cosf(pitch_rad), sp = sinf(pitch_rad);
    struct swat3_vec3 dir = { cosf(yaw_rad) * cp, sp, sinf(yaw_rad) * cp };
    if (sim->physics_fx && weapon_emits_muzzle_smoke(gun)) {
      struct swat3_vec3 muz = ballistics_muzzle_origin(sim, shooter_npc_idx, eye,
                                                      yaw_rad, pitch_rad, dir);
      swat3_physics_fx_emit_muzzle_smoke(sim->physics_fx, muz, dir);
    }
    if (tpl && tpl->flysound[0])
      swat3_sim_emit_sound(sim, SWAT3_SA_GUNSHOT_UNSUPPRESSED, eye, -1, tpl->flysound);
    struct seg_hit hit = trace_segment(sim, shooter_npc_idx, eye, dir,
                                       0.01f, 0.0f, 1800.f,
                                       (const int[2]){ SEG_NONE, SEG_NONE },
                                       (const int[2]){ -1, -1 });
    if (out_first_block_dist) *out_first_block_dist = hit.dist;
    if (tpl && tpl->fuse > 0.0f && sim->vfs != NULL) {
      long raw_ticks = lroundf(tpl->fuse * (float)SWAT3_TICK_RATE_HZ);
      if (raw_ticks < 1) raw_ticks = 1;
      if (raw_ticks > 1800) raw_ticks = 1800;
      int owner_slot = shooter_npc_idx < 0 ? 0 : swat3_sim_officer_slot_of_npc(sim, (size_t)shooter_npc_idx);
      int kind = is_launcher_cs ? SWAT3_UTIL_CSGAS : SWAT3_UTIL_FLASHBANG;
      if (swat3_items_spawn_thrown_ex(sim, kind, owner_slot, eye, dir, 18.0f,
                                      tpl->gravity > 0.0f ? tpl->gravity : 1.0f,
                                      (uint16_t)raw_ticks) == 0)
        return;
    }
    float back = fminf(6.0f, hit.dist * 0.5f);
    struct swat3_vec3 bpos = hit.kind != SEG_NONE
      ? (struct swat3_vec3){ hit.pos.x - dir.x * back, hit.pos.y - dir.y * back, hit.pos.z - dir.z * back }
      : (struct swat3_vec3){ eye.x + dir.x * 300.f, eye.y + dir.y * 300.f, eye.z + dir.z * 300.f };
    if (is_launcher_stinger)
      swat3_items_detonate_stinger(sim, bpos);
    else if (is_launcher_cs)
      swat3_items_spawn_gas(sim, bpos);
    else
      swat3_items_detonate_flashbang(sim, bpos);
    return;
  }

  int ammo_idx = resolve_weapon_ammo(&sim->ballistics, gun, ammo_slot);
  const struct swat3_ammo_def *ammo =
    (ammo_idx >= 0 && (size_t)ammo_idx < sim->ballistics.nammo)
    ? &sim->ballistics.ammo[ammo_idx] : NULL;
  if (!ammo) return;

  if (sim->physics_fx && weapon_emits_muzzle_smoke(gun)) {
    float cp = cosf(pitch_rad);
    struct swat3_vec3 dir = { cosf(yaw_rad) * cp, sinf(pitch_rad), sinf(yaw_rad) * cp };
    struct swat3_vec3 muz = ballistics_muzzle_origin(sim, shooter_npc_idx, eye,
                                                    yaw_rad, pitch_rad, dir);
    swat3_physics_fx_emit_muzzle_smoke(sim->physics_fx, muz, dir);
  }

  int npellets = ammo->buckshot ? 8 : 1;
  float pellet_scale = ammo->buckshot ? (1.0f / 8.0f) : 1.0f;
  float max_dist = (gun && (gun->zoom >= 2.0f || b_icontains(gun->key, "win70") ||
                            b_ieq(gun->key, "ColtAccurizedRifle")))
                 ? 3200.0f : 2400.0f;
  if (gun && (b_ieq(gun->key, "Taser") || b_ieq(gun->key, "Stingray")))
    max_dist = 200.0f;
  else if (gun && b_ieq(gun->key, "PepperSpray"))
    max_dist = 175.0f;
  else if (gun && b_ieq(gun->key, "LessLethalSG"))
    max_dist = 900.0f;
  int recorded_first = 0;
  struct roe_mask roe_charged = { 0ULL, 0 };
  int breach_door_idx = -1;

  for (int pel = 0; pel < npellets; pel++) {
    float pyaw = yaw_rad, ppitch = pitch_rad;
    if (npellets > 1) {
      float r1 = ((float)(next_rng(sim) & 0xffffu) / 32767.5f) - 1.0f;
      float r2 = ((float)(next_rng(sim) & 0xffffu) / 32767.5f) - 1.0f;
      pyaw += r1 * 0.032f;
      ppitch += r2 * 0.032f;
    }
    float cp = cosf(ppitch), sp = sinf(ppitch);
    struct swat3_vec3 dir = { cosf(pyaw) * cp, sp, sinf(pyaw) * cp };
    struct swat3_vec3 cur_eye = eye;
    float rem = max_dist;
    float traveled = 0.0f;
    float energy = 1.0f;

    int ignore_kind[2] = { SEG_NONE, SEG_NONE }, ignore_idx[2] = { -1, -1 };
    float pending_exit = 0.0f;
    uint32_t pellet_id = swat3_physics_fx_next_pellet_id(sim->physics_fx);
    for (int seg = 0; seg < 3 && rem > 0.01f && energy > 0.01f; seg++) {
      struct seg_hit hit = trace_segment(sim, shooter_npc_idx, cur_eye, dir,
                                         seg == 0 ? 0.01f : -1e-4f,
                                         pending_exit, rem,
                                         ignore_kind, ignore_idx);
      if (seg > 0 && hit.dist < 0.0f) hit.dist = 0.0f;
      if (pel == 0 && !recorded_first) {
        if (out_first_block_dist) *out_first_block_dist = hit.dist;
        recorded_first = 1;
      }
      const struct swat3_vec3 hit_pos = hit.kind != SEG_NONE ? hit.pos : (struct swat3_vec3){
        cur_eye.x + dir.x * hit.dist,
        cur_eye.y + dir.y * hit.dist,
        cur_eye.z + dir.z * hit.dist
      };
      if (sim->physics_fx && sim->physics_fx->nprops > 0) {
        int phits = swat3_physics_fx_bullet_prop(sim->physics_fx, cur_eye, hit_pos,
                                                22.f * energy * pellet_scale, pellet_id);
        for (int k = 0; k < phits; ++k)
          energy *= 0.72f;
      }
      if (sim->world_entities) {
        /* World entities use a spatial hit radius for one-hit destruction.
           Small props are shoot-through. */
        const float world_entity_hit_radius = 6.0f;
        swat3_world_entities_bullet_ray_los(sim->world_entities, sim, cur_eye, hit_pos,
                                          world_entity_hit_radius);
      }
      if (hit.kind == SEG_NONE) break;
      float total_d = traveled + hit.dist;

      if (hit.kind == SEG_NPC || hit.kind == SEG_PLAYER) {
        float foot_y, top_h, tyaw;
        struct swat3_vec3 tpos;
        if (hit.kind == SEG_PLAYER) {
          tpos = sim->player.pos;
          foot_y = sim->player.pos.y;
          top_h = sim->player.crouched ? 44.f : 68.f;
          tyaw = sim->player.yaw_rad;
        } else {
          const struct swat3_npc *tn = &sim->npcs[hit.idx];
          tpos = tn->pos;
          foot_y = tn->pos.y;
          top_h = (tn->crouched || tn->state == SWAT3_NPC_SURRENDERING || tn->state == SWAT3_NPC_CUFFED)
                  ? 44.f : 68.f;
          tyaw = tn->yaw_rad;
        }
        float rx = sinf(tyaw), rz = -cosf(tyaw);
        float lat = (hit.pos.x - tpos.x) * rx + (hit.pos.z - tpos.z) * rz;
        enum swat3_body_zone zone = swat3_ballistics_hit_zone(hit.pos.y, foot_y, top_h, lat);
        apply_hit_internal(sim, shooter_npc_idx, hit.idx, ammo_idx, zone,
                           total_d, energy * pellet_scale, hit.pos, hit.normal, dir,
                           &roe_charged);
        break;
      }

      if (hit.kind == SEG_DOOR && hit.idx >= 0 && (size_t)hit.idx < sim->ndoors) {
        struct swat3_door *d = &sim->doors[hit.idx];
        swat3_ballistics_push_door_decal(sim, hit.idx, ammo->mat[hit.mat].entry_decal,
                                         hit.mat, 0, hit.pos, hit.normal);
        swat3_sim_push_vfx(sim, SWAT3_VFX_BULLET_SPARK,
                           (hit.mat == SWAT3_MAT_STEEL || hit.mat == SWAT3_MAT_SHEET_METAL)
                               ? "bullet_spark" : "smokepuff",
                           hit.pos, hit.normal, 18.f, 6u);
        if ((d->door_flags & SWAT3_DOOR_TARGET) && !(d->door_flags & SWAT3_DOOR_SCORED)) {
          d->door_flags |= SWAT3_DOOR_SCORED;
          if (d->door_flags & SWAT3_DOOR_NOSHOOT) {
            if (sim->noshoots_hit < UINT8_MAX)
              sim->noshoots_hit++;
            sim->score.roe_penalties += 25;
            if (shooter_npc_idx < 0)
              swat3_sim_push_radio(sim, "TOC: Cease fire! No-shoot target hit!");
          } else if (sim->targets_hit < UINT8_MAX) {
            sim->targets_hit++;
          }
        }
        if (!d->breached && !swat3_door_is_trigger_only(d) &&
            !(d->door_flags & SWAT3_DOOR_SLIDING) &&
            fabsf(d->open_deg) < 20.0f &&
            (ammo->breaching || (gun && gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS)) &&
            total_d <= sim->ballistics.cfg.max_door_breach_dist) {
          breach_door_idx = hit.idx;
          break;
        }
      } else if (hit.kind == SEG_WALL) {
        if (sim->physics_fx) {
          swat3_physics_fx_bullet_glass(sim->physics_fx, cur_eye, hit.pos, 25.f);
          swat3_physics_fx_emit_sparks(sim->physics_fx, hit.pos, hit.normal, 4);
        }
        swat3_ballistics_push_decal(sim, ammo->mat[hit.mat].entry_decal,
                                    hit.mat, 0, hit.pos, hit.normal);
        swat3_sim_push_vfx(sim, SWAT3_VFX_BULLET_SPARK,
                           (hit.mat == SWAT3_MAT_STEEL ||
                            hit.mat == SWAT3_MAT_SHEET_METAL)
                               ? "bullet_spark" : "smokepuff",
                           hit.pos, hit.normal, 18.f, 6u);
        const char *imp_key = hit.mat == SWAT3_MAT_GLASS ? "bullet_glass*"
                            : (hit.mat == SWAT3_MAT_SHEET_METAL || hit.mat == SWAT3_MAT_STEEL)
                                ? "bullet_metal*"
                                : "ric*";
        swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, hit.pos, -1, imp_key);
      }

      /* Compute material attenuation and potential penetration. */
      float loss = ((float)ammo->mat[hit.mat].density_pct * 0.01f) * hit.thickness;
      if (loss >= 1.0f || seg >= 2) break;
      energy *= (1.0f - loss);
      float clear_d = fmaxf(pending_exit - hit.dist, hit.thickness);
      if (rem <= clear_d) break;
      if (seg < 2) {
        ignore_kind[seg] = hit.kind;
        ignore_idx[seg] = hit.idx;
      }
      struct seg_hit inner = trace_segment(sim, shooter_npc_idx, hit.pos, dir,
                                           -1e-4f, clear_d, clear_d + 1.0f,
                                           ignore_kind, ignore_idx);
      if (inner.kind != SEG_NONE) {
        cur_eye = (struct swat3_vec3){
          cur_eye.x + dir.x * hit.dist,
          cur_eye.y + dir.y * hit.dist,
          cur_eye.z + dir.z * hit.dist
        };
        traveled += hit.dist;
        rem -= hit.dist;
        pending_exit = clear_d;
      } else {
        struct swat3_vec3 exit_pos = {
          hit.pos.x + dir.x * clear_d,
          hit.pos.y + dir.y * clear_d,
          hit.pos.z + dir.z * clear_d
        };
        struct swat3_vec3 exit_nrm = { dir.x, dir.y, dir.z };
        if (hit.kind == SEG_DOOR)
          swat3_ballistics_push_door_decal(sim, hit.idx, ammo->mat[hit.mat].exit_decal,
                                           hit.mat, 1, exit_pos, exit_nrm);
        else
          swat3_ballistics_push_decal(sim, ammo->mat[hit.mat].exit_decal,
                                      hit.mat, 1, exit_pos, exit_nrm);
        float adv = hit.dist + clear_d;
        cur_eye = exit_pos;
        traveled += adv;
        rem -= adv;
        pending_exit = 0.0f;
      }
    }
  }

  if (breach_door_idx >= 0 && (size_t)breach_door_idx < sim->ndoors) {
    struct swat3_door *bd = &sim->doors[breach_door_idx];
    if (!bd->breached) {
      bd->locked = 0;
      bd->door_flags &= (uint8_t)~SWAT3_DOOR_WEDGED;
      bd->breached = 1;
      bd->target_deg = bd->max_deg;
      swat3_ai_notify_event(sim, SWAT3_SA_DOOR, bd->hinge);
      if (shooter_npc_idx < 0)
        swat3_sim_push_radio(sim, "10-David: Door breached!");
    }
  }
}
