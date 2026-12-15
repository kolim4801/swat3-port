/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/weapons.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"
#include "core/replay.h"
#include "fmt/mission.h"
#include "fmt/shell.h"
#include "sim/text.h"
#include "vfs/vfs.h"

static int same_key(const char *a, const char *b)
{
  while (*a && *b) {
    unsigned char x = (unsigned char)*a++, y = (unsigned char)*b++;
    if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
    if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
    if (x != y) return 0;
  }
  return *a == *b;
}

static swat3_weapon_id find_key(const struct swat3_weapon_catalog *catalog, const char *key)
{
  for (size_t i = 0; i < catalog->count; i++)
    if (same_key(catalog->defs[i].key, key))
      return (swat3_weapon_id)i;
  return SWAT3_NO_WEAPON;
}

static swat3_weapon_id find_alias(const struct swat3_weapon_catalog *catalog, const char *key)
{
  if (same_key(key, "m4a1") || same_key(key, "M4A1MG") || same_key(key, "M4MG") ||
      same_key(key, "SAWMG") || same_key(key, "BadguySAWMG"))
    return find_key(catalog, "m4");
  if (same_key(key, "mp5sd") || same_key(key, "SilencedMP5SMG") ||
      same_key(key, "BadguySilencedMP5SMG"))
    return find_key(catalog, "mp5s");
  if (same_key(key, "MP5SMG") || same_key(key, "BadguyMP5SMG") ||
      same_key(key, "HK53SMG"))
    return find_key(catalog, "mp5");
  if (same_key(key, "ColtM1911HG") || same_key(key, "BadguyColtM1911HG") ||
      same_key(key, "VIPColtM1911HG") || same_key(key, "PythonRevolverHG") ||
      same_key(key, "PythonRevolverHG_LowAmmo") || same_key(key, "USP40HG") ||
      same_key(key, "DesertEagleHG"))
    return find_key(catalog, "1911");
  if (same_key(key, "Glock9mmHG") || same_key(key, "BerettaM9HG") ||
      same_key(key, "BerettaM9HG_LowAmmo")) {
    swat3_weapon_id id = find_key(catalog, "glock_hip");
    return id != SWAT3_NO_WEAPON ? id : find_key(catalog, "1911");
  }
  if (same_key(key, "winchester70") || same_key(key, "SniperRifle"))
    return find_key(catalog, "win70");
  if (same_key(key, "steyr_aug"))
    return find_key(catalog, "aug");
  if (same_key(key, "1187_shotgun"))
    return find_key(catalog, "1187");
  if (same_key(key, "M4Super90SG") || same_key(key, "BadguyM4Super90SG") ||
      same_key(key, "NovaPumpSG") || same_key(key, "M1Super90SG") ||
      same_key(key, "Pump1SG") || same_key(key, "Pump2RifleGripSG") ||
      same_key(key, "SawedOffSG"))
    return find_key(catalog, "benelli");
  if (same_key(key, "AK47MG") || same_key(key, "AK74MG") || same_key(key, "AK74suMG"))
    return find_key(catalog, "ak47");
  if (same_key(key, "UZISMG") || same_key(key, "TEC9SMG") || same_key(key, "IngramHG"))
    return find_key(catalog, "uzi");
  if (same_key(key, "ScorpionHG"))
    return find_key(catalog, "scorpion");
  if (same_key(key, "G36kMG") || same_key(key, "BadGuyG36kMG"))
    return find_key(catalog, "g36_r3");
  if (same_key(key, "UMP45SMG") || same_key(key, "BadguyUMP45SMG"))
    return find_key(catalog, "ump45");
  if (same_key(key, "ColtAccurizedRifle"))
    return find_key(catalog, "ar15");
  return SWAT3_NO_WEAPON;
}

swat3_weapon_id swat3_weapon_find(const struct swat3_weapon_catalog *catalog, const char *key)
{
  if (!catalog || !key || !*key)
    return SWAT3_NO_WEAPON;
  swat3_weapon_id id = find_key(catalog, key);
  if (id != SWAT3_NO_WEAPON) return id;
  id = find_alias(catalog, key);
  if (id != SWAT3_NO_WEAPON) return id;

  /* Strip optional Unreal `class'SwatEquipment.M4A1MG'` wrapper or package prefix. */
  const char *s = key;
  size_t slen = strlen(s);
  if (slen >= 2u && s[0] == '"' && s[slen - 1u] == '"') {
    s++;
    slen -= 2u;
  }
  const char *q1 = memchr(s, '\'', slen);
  if (q1) {
    const char *q2 = memchr(q1 + 1, '\'', (size_t)((s + slen) - (q1 + 1)));
    s = q1 + 1;
    slen = q2 ? (size_t)(q2 - s) : (size_t)((s + slen) - s);
  }
  const char *dot = NULL;
  for (size_t i = 0; i < slen; i++) {
    if (s[i] == '.') dot = s + i;
  }
  if (dot && dot + 1 < s + slen) {
    slen = (size_t)((s + slen) - (dot + 1));
    s = dot + 1;
  }
  if (slen > 0 && slen < 64) {
    char clean[64];
    memcpy(clean, s, slen);
    clean[slen] = '\0';
    id = find_key(catalog, clean);
    if (id != SWAT3_NO_WEAPON) return id;
    return find_alias(catalog, clean);
  }
  return SWAT3_NO_WEAPON;
}

const struct swat3_weapon *swat3_weapon_get(const struct swat3_weapon_catalog *catalog,
                                            swat3_weapon_id id)
{
  return catalog && (size_t)id < catalog->count ? &catalog->defs[id] : NULL;
}

const char *swat3_weapon_name(const struct swat3_weapon_catalog *catalog, swat3_weapon_id id)
{
  const struct swat3_weapon *gun = swat3_weapon_get(catalog, id);
  return gun ? gun->name : "";
}

swat3_weapon_id swat3_weapon_next(const struct swat3_weapon_catalog *catalog,
                                   swat3_weapon_id current, int sidearm)
{
  if (!catalog || !catalog->count)
    return SWAT3_NO_WEAPON;
  size_t i = swat3_weapon_get(catalog, current) ? (size_t)current : catalog->count - 1;
  for (size_t n = 0; n < catalog->count; n++) {
    i = (i + 1) % catalog->count;
    const struct swat3_weapon *gun = &catalog->defs[i];
    if (gun->selectable && (gun->gun_class == SWAT3_GUN_PISTOL) == sidearm)
      return (swat3_weapon_id)i;
  }
  return current;
}

struct weapon_asset {
  const char *key, *model, *preview;
};

/* Gun IDs and GSM basenames differ for these rows. Mods can also supply
 * a GSM whose basename matches their new ID directly. */
static const struct weapon_asset assets[] = {
  {"m4", NULL, "M4"}, {"mp5", NULL, "MP5"}, {"mp5s", NULL, "MP5"},
  {"1911", NULL, "1911"}, {"benelli", "ben", "Benn"},
  {"glock_hip", "hgun_glk", NULL}, {"glock_shld", "hgun_glk", NULL},
  {"glock_ankle", "hgun_glk", NULL}, {"ak47", "rifl_ak", NULL},
  {"uzi", "rifl_uzi", NULL}, {"ar15", "rifl_ar", NULL}, {"cz75", "hgun_cz75", NULL},
  {"scorpion", "rifl_scrp", NULL}, {"aug", "rifl_aug", NULL},
  {"makarov", "hgun_mak", NULL}, {"win70", "rifl_win70", NULL},
  {"mp5a2_a", "mp5_aim", NULL}, {"mp5a3", "mp5_a3", NULL},
  {"mp5a3_a", "mp5_a3_aim", NULL}, {"mp5sda2_a", "mp5s_aim", NULL},
  {"mp5sda3", "mp5s_a3", NULL}, {"mp5sda3_a", "mp5s_a3_aim", NULL},
  {"ump45", "rifl_ump_45", NULL}, {"ump45_a", "rifl_ump_45_aim", NULL},
  {"m4_c", "m4_b", NULL}, {"m4_sc", "m4_sb", NULL}, {"m4_ac", "m4_ab", NULL},
  {"m4_asc", "m4_asb", NULL}, {"m4_rc", "m4_rb", NULL}, {"m4_rsc", "m4_rsb", NULL},
  {"m4_apt", "m4_aim", NULL}, {"m4_aptc", "m4_aimb", NULL},
  {"m4_apts", "m4_aims", NULL}, {"m4_aptsc", "m4_aimsb", NULL},
  {"g36_r3", "rifl_hkg36", NULL}, {"g36_r3c", "rifl_hkg36_b", NULL},
  {"m1a_w", "rifl_m1a", NULL}, {"m1a_s", "rifl_m1ab", NULL},
  {"m1a_f", "rifl_m1af", NULL}, {"mk23_s", "hgun_m23", NULL},
  {"uziswt", "rifl_uzi", NULL}, {"uziswt_s", "rifl_uzi_s", NULL},
  {"1187swt", "1187", NULL}, {"g36_c", "rifl_g36_c", NULL},
  {"g36_cb", "rifl_g36_cb", NULL}, {"ak47swt", "rifl_ak", NULL},
  {"ak47swt_d", "rifl_ak_d", NULL}, {"ak47swt_s", "rifl_ak_s", NULL},
  {"ak47swt_sd", "rifl_ak_ds", NULL}, {"ak47swt_k", "rifl_ak_k", NULL},
  {"ak47swt_kd", "rifl_ak_dk", NULL}, {"ak47swt_ks", "rifl_ak_ks", NULL},
  {"ak47swt_ksd", "rifl_ak_dks", NULL}, {"ak74swt", "rifl_ak74", NULL},
  {"ak74swt_k", "rifl_ak74_k", NULL}, {"ak74su", "rifl_ak74su", NULL},
  {"ak74su_k", "rifl_ak74su_k", NULL}, {"p7", "hgun_p7", NULL},
  {"g21", "hgun_glk21", NULL}, {"usp", "hgun_usp", NULL}, {"rifl_m79", "m79", NULL},
  {"rifl_ar_lght_mg_acog", "rifl_ar_lgt_mg_acog", NULL},
  {"rifl_ar_lght_mg_aim", "rifl_ar_lgt_mg_aim", NULL},
  {"rifl_ar_lght_mg_ref", "rifl_ar_lgt_mg_ref", NULL}, {"rifl_arwin", "arwin", NULL}
};

static const struct weapon_asset *weapon_asset(const struct swat3_weapon *gun)
{
  for (size_t i = 0; i < sizeof assets / sizeof assets[0]; i++)
    if (same_key(gun->key, assets[i].key))
      return &assets[i];
  return NULL;
}

const char *swat3_weapon_model(const struct swat3_weapon *gun)
{
  const struct weapon_asset *a = weapon_asset(gun);
  return a && a->model ? a->model : gun->key;
}

const char *swat3_weapon_preview(const struct swat3_weapon *gun)
{
  const struct weapon_asset *a = gun ? weapon_asset(gun) : NULL;
  return a ? a->preview : NULL;
}

static int copy_field(char *dst, size_t cap, const char *value)
{
  size_t len = strlen(value);
  if (len >= cap) return -1;
  memcpy(dst, value, len + 1);
  return 0;
}

static int read_float(const char *s, float min, float max, float *out)
{
  char *end;
  float f = strtof(s, &end);
  if (end == s || *end || !isfinite(f) || f < min || f > max)
    return -1;
  *out = f;
  return 0;
}

static int read_int(const char *s, int max, int *out)
{
  char *end;
  long value = strtol(s, &end, 10);
  if (end == s || *end || value < 0 || value > max)
    return -1;
  *out = (int)value;
  return 0;
}

/* A tuple owns exactly three fields; the row reader keeps its parentheses. */
static int split_tuple(const char *s, char parts[3][48])
{
  if (*s++ != '(') return -1;
  for (int i = 0; i < 3; i++) {
    while (*s == ' ' || *s == '\t') s++;
    const char *end = strchr(s, i == 2 ? ')' : ',');
    if (!end) return -1;
    const char *next = end + 1;
    while (end > s && (end[-1] == ' ' || end[-1] == '\t')) end--;
    size_t n = (size_t)(end - s);
    if (!n || n >= sizeof parts[i]) return -1;
    memcpy(parts[i], s, n);
    parts[i][n] = '\0';
    s = next;
  }
  return *s ? -1 : 0;
}

static int read_ammo(const char *s, int gun_class, struct swat3_gun_ammo *out)
{
  char parts[3][48];
  int a, b;
  if (split_tuple(s, parts) || read_int(parts[1], UINT16_MAX, &a) ||
      read_int(parts[2], UINT16_MAX, &b))
    return -1;
  unsigned capacity = (unsigned)b, total = (unsigned)a * (unsigned)b;
  if (gun_class == SWAT3_GUN_LOOSE_ROUNDS) {
    capacity = (unsigned)a;
    total = (unsigned)b;
    /* Some stock rows give more loaded rounds than the listed total. */
    if (total < capacity) total = capacity;
  }
  if (total < capacity || total - capacity > UINT16_MAX)
    return -1;
  out->capacity = (uint16_t)capacity;
  out->reserve = (uint16_t)(total - capacity);
  return copy_field(out->type, sizeof out->type, parts[0]);
}

static int read_gun(struct swat3_weapon *gun, const char *const *f)
{
  char pos[3][48];
  const char *name = f[25] + (f[25][0] == '$');
  if (copy_field(gun->key, sizeof gun->key, f[0]) ||
      copy_field(gun->name_key, sizeof gun->name_key, name) ||
      copy_field(gun->shot[0], sizeof gun->shot[0], f[5]) ||
      copy_field(gun->shot[1], sizeof gun->shot[1], f[6]) ||
      copy_field(gun->flash[0], sizeof gun->flash[0], f[7]) ||
      copy_field(gun->flash[1], sizeof gun->flash[1], f[8]) ||
      copy_field(gun->dry, sizeof gun->dry, f[11]) ||
      read_float(f[1], 0, 1024, &gun->length) || read_int(f[2], 255, &gun->grip) ||
      read_float(f[3], 0, 60, &gun->fire_delay) ||
      read_float(f[4], 0, 90, &gun->recoil_deg) ||
      read_int(f[12], 255, &gun->burst) || gun->burst == 0 ||
      read_int(f[13], SWAT3_GUN_LOOSE_ROUNDS, &gun->gun_class) ||
      read_float(f[14], 0, 1024, &gun->bound_radius) || split_tuple(f[15], pos) ||
      read_float(pos[0], -1024, 1024, &gun->render_offset.x) ||
      read_float(pos[1], -1024, 1024, &gun->render_offset.y) ||
      read_float(pos[2], -1024, 1024, &gun->render_offset.z) ||
      read_float(f[16], 0, 100, &gun->muzzle_velocity_mul) ||
      read_int(f[17], 1, &gun->suppressed) ||
      read_float(f[18], 1, 32, &gun->zoom) || read_float(f[19], 0, 100, &gun->inertia) ||
      read_float(f[20], 0, 100, &gun->sound_mul) || read_float(f[21], 0, 100, &gun->flash_mul) ||
      read_int(f[22], 1, &gun->flashlight) || read_int(f[23], 1, &gun->link_to_chest) ||
      read_int(f[24], 1, &gun->selectable) ||
      read_ammo(f[9], gun->gun_class, &gun->ammo[0]) ||
      read_ammo(f[10], gun->gun_class, &gun->ammo[1]))
    return -1;
  return 0;
}

static int load_guns(const char *data, size_t len, void *ctx)
{
  struct swat3_weapon_catalog *catalog = ctx;
  struct swat3_mission_text doc;
  size_t line = 0;
  if (swat3_fmt_parse_mission_text(data, len, SWAT3_GUNS, &doc, &line)) {
    swat3_log(SWAT3_LOG_ERROR, "weapons", "invalid Guns table at line %zu", line);
    return -1;
  }
  int rc = 0;
  for (size_t i = 0; i < doc.nrows; i++) {
    const struct swat3_mission_row *row = &doc.rows[i];
    const char *const *fields = doc.fields + row->first_field;
    struct swat3_weapon gun = {0};
    if (row->nfields != 26 || read_gun(&gun, fields)) {
      swat3_log(SWAT3_LOG_ERROR, "weapons", "invalid weapon record at line %zu", row->line);
      rc = -1;
      break;
    }
    swat3_weapon_id id = find_key(catalog, gun.key);
    if (id == SWAT3_NO_WEAPON) {
      if (catalog->count == SWAT3_MAX_WEAPONS) {
        swat3_log(SWAT3_LOG_ERROR, "weapons", "weapon catalog exceeds %d rows", SWAT3_MAX_WEAPONS);
        rc = -1;
        break;
      }
      id = (swat3_weapon_id)catalog->count++;
    }
    catalog->defs[id] = gun;
  }
  swat3_fmt_free_mission_text(&doc);
  return rc;
}

const char *swat3_weapon_desc(const struct swat3_weapon *gun,
                              const struct swat3_text_catalog *text,
                              char *out, size_t cap)
{
  if (!out || !cap)
    return "";
  out[0] = '\0';
  if (!gun)
    return out;
  const char *raw = NULL;
  if (text && gun->name_key[0]) {
    char dkey[80];
    size_t klen = strlen(gun->name_key);
    if (klen > 5 && same_key(gun->name_key + klen - 5, "_name") && klen + 1 < sizeof dkey) {
      memcpy(dkey, gun->name_key, klen - 5);
      memcpy(dkey + klen - 5, "_desc", 6);
      raw = swat3_text_find(text, dkey);
    }
    if (!raw) {
      static const struct { const char *key, *menu_desc; } k_legacy[] = {
        { "m4", "ARDesc" },
        { "mp5", "MP-5Desc" },
        { "mp5s", "MP-5SDesc" },
        { "benelli", "BenelliDesc" },
        { "1911", "1911Desc" }
      };
      for (size_t i = 0; i < sizeof k_legacy / sizeof k_legacy[0]; i++) {
        if (same_key(gun->key, k_legacy[i].key)) {
          raw = swat3_text_find_menu(text, k_legacy[i].menu_desc);
          break;
        }
      }
    }
  }
  if (raw && *raw) {
    (void)swat3_text_unescape_display(raw, out, cap);
    return out;
  }
  snprintf(out, cap, "%s", gun->name[0] ? gun->name : gun->key);
  return out;
}

static int load_reticles(const char *data, size_t len, void *ctx)
{
  struct swat3_weapon_catalog *catalog = ctx;
  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text(data, len, SWAT3_ITEMS, &doc, NULL))
    return -1;
  for (size_t i = 0; i < doc.nrows; i++) {
    const char *const *f = doc.fields + doc.rows[i].first_field;
    swat3_weapon_id id = find_key(catalog, f[0]);
    if (id != SWAT3_NO_WEAPON) {
      struct swat3_weapon *gun = &catalog->defs[id];
      snprintf(gun->reticle, sizeof gun->reticle, "%s", f[5]);
      snprintf(gun->zoom_reticle, sizeof gun->zoom_reticle, "%s", f[8]);
    }
  }
  swat3_fmt_free_mission_text(&doc);
  return 0;
}

static int load_file(struct swat3_vfs *vfs, const char *path,
                     int (*load)(const char *, size_t, void *), void *ctx)
{
  uint8_t *data;
  size_t len;
  if (swat3_vfs_slurp(vfs, path, &data, &len))
    return 0;
  int rc = load((const char *)data, len, ctx);
  free(data);
  return rc;
}

static void synthetic_weapons(struct swat3_weapon_catalog *catalog)
{
  /* Existing asset-free mission/test loadout. */
  static const struct {
    const char *key, *name, *reticle, *shot;
    uint16_t capacity, reserve;
    float delay, recoil, flash;
    int gun_class, suppressed;
  } rows[] = {
    {"m4", "Training carbine", "ui_Aimpoint_redical", "Gunshot_AR15", 30, 120,
     4.f / 30, 2.5f, .75f, SWAT3_GUN_MAGAZINE, 0},
    {"mp5", "Training SMG", "ui_Aimpoint_redical", "Gunshot_MP5", 30, 120,
     4.f / 30, 2.f, .75f, SWAT3_GUN_MAGAZINE, 0},
    {"mp5s", "Suppressed training SMG", "ui_Aimpoint_redical", "Gunshot_MP5_SUP", 30, 120,
     4.f / 30, 2.f, .25f, SWAT3_GUN_MAGAZINE, 1},
    {"benelli", "Training shotgun", "ui_Benn_redical", "Gunshot_BenelliM1", 8, 32,
     14.f / 30, 5.f, 1.f, SWAT3_GUN_LOOSE_ROUNDS, 0},
    {"1911", "Training sidearm", "ui_1911_redical", "Gunshot_Colt45", 8, 32,
     7.f / 30, 2.f, .5f, SWAT3_GUN_PISTOL, 0}
  };
  for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
    struct swat3_weapon *gun = &catalog->defs[catalog->count++];
    copy_field(gun->key, sizeof gun->key, rows[i].key);
    copy_field(gun->name, sizeof gun->name, rows[i].name);
    copy_field(gun->reticle, sizeof gun->reticle, rows[i].reticle);
    copy_field(gun->shot[0], sizeof gun->shot[0], rows[i].shot);
    gun->ammo[0].capacity = rows[i].capacity;
    gun->ammo[0].reserve = rows[i].reserve;
    gun->fire_delay = rows[i].delay;
    gun->recoil_deg = rows[i].recoil;
    gun->flash_mul = rows[i].flash;
    gun->gun_class = rows[i].gun_class;
    gun->suppressed = rows[i].suppressed;
    gun->burst = 1;
    gun->zoom = gun->inertia = gun->sound_mul = gun->muzzle_velocity_mul = 1.f;
    gun->flashlight = gun->selectable = 1;
  }
}

static uint64_t catalog_signature(const struct swat3_weapon_catalog *catalog)
{
  struct swat3_replay hash;
  swat3_replay_init(&hash);
  for (size_t i = 0; i < catalog->count; i++) {
    const struct swat3_weapon *g = &catalog->defs[i];
    swat3_replay_mix_mem(&hash, g->key, strlen(g->key) + 1);
    for (int a = 0; a < 2; a++) {
      swat3_replay_mix_mem(&hash, g->ammo[a].type, strlen(g->ammo[a].type) + 1);
      swat3_replay_mix_u32(&hash, 0, g->ammo[a].capacity);
      swat3_replay_mix_u32(&hash, 1, g->ammo[a].reserve);
    }
    swat3_replay_mix_f32(&hash, 2, g->fire_delay);
    swat3_replay_mix_f32(&hash, 3, g->sound_mul);
    swat3_replay_mix_i32(&hash, 4, g->gun_class);
    swat3_replay_mix_i32(&hash, 5, g->suppressed);
    swat3_replay_mix_i32(&hash, 6, g->burst);
    swat3_replay_mix_i32(&hash, 7, g->selectable);
    swat3_replay_mix_f32(&hash, 8, g->muzzle_velocity_mul);
    swat3_replay_mix_f32(&hash, 9, g->zoom);
    swat3_replay_mix_f32(&hash, 10, g->recoil_deg);
    swat3_replay_mix_f32(&hash, 11, g->inertia);
    swat3_replay_mix_f32(&hash, 12, g->flash_mul);
    swat3_replay_mix_i32(&hash, 13, g->flashlight);
  }
  return swat3_replay_digest(&hash);
}

int swat3_weapons_load_with_text(struct swat3_weapon_catalog *catalog, struct swat3_vfs *vfs,
                                 const struct swat3_text_catalog *text)
{
  memset(catalog, 0, sizeof *catalog);
  if (vfs && load_file(vfs, "swatdata/data/global/guns.dat", load_guns, catalog))
    return -1;
  if (!catalog->count)
    synthetic_weapons(catalog);
  if (vfs && (swat3_vfs_visit_basename(vfs, "modguns.dat", load_guns, catalog) ||
              load_file(vfs, "swatdata/data/global/items.dat", load_reticles, catalog) ||
              swat3_vfs_visit_basename(vfs, "moditems.dat", load_reticles, catalog)))
    return -1;

  struct swat3_text_catalog *local_text = NULL;
  const struct swat3_text_catalog *eff_text = text;
  if (vfs && !eff_text) {
    local_text = calloc(1, sizeof *local_text);
    if (!local_text || swat3_text_load(local_text, vfs) != 0) {
      free(local_text);
      return -1;
    }
    eff_text = local_text;
  }
  for (size_t i = 0; i < catalog->count; i++) {
    struct swat3_weapon *gun = &catalog->defs[i];
    if (!gun->name[0]) {
      char resolved[sizeof gun->name];
      const char *val = swat3_text_resolve(eff_text, gun->name_key, resolved, sizeof resolved);
      snprintf(gun->name, sizeof gun->name, "%s", val ? val : gun->name_key);
    }
  }
  if (local_text) {
    swat3_text_free(local_text);
    free(local_text);
  }
  catalog->primary = swat3_weapon_find(catalog, "m4");
  catalog->sidearm = swat3_weapon_find(catalog, "1911");
  catalog->suspect = swat3_weapon_find(catalog, "mp5");
  if (catalog->primary == SWAT3_NO_WEAPON)
    catalog->primary = swat3_weapon_next(catalog, SWAT3_NO_WEAPON, 0);
  if (catalog->primary == SWAT3_NO_WEAPON)
    catalog->primary = 0;
  if (catalog->sidearm == SWAT3_NO_WEAPON)
    catalog->sidearm = swat3_weapon_next(catalog, SWAT3_NO_WEAPON, 1);
  if (catalog->suspect == SWAT3_NO_WEAPON)
    catalog->suspect = catalog->primary;
  catalog->signature = catalog_signature(catalog);
  return 0;
}

int swat3_weapons_load(struct swat3_weapon_catalog *catalog, struct swat3_vfs *vfs)
{
  return swat3_weapons_load_with_text(catalog, vfs, NULL);
}

int swat3_weapons_add_custom(struct swat3_weapon_catalog *catalog,
                             const struct swat3_weapon *gun)
{
  if (!catalog || !gun || !gun->key[0])
    return -1;
  swat3_weapon_id id = find_key(catalog, gun->key);
  if (id == SWAT3_NO_WEAPON) {
    if (catalog->count >= SWAT3_MAX_WEAPONS)
      return -1;
    id = (swat3_weapon_id)catalog->count++;
  }
  catalog->defs[id] = *gun;
  catalog->signature = catalog_signature(catalog);
  return 0;
}
