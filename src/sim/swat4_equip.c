/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat4_equip: SWAT 4 / Stetchkov equipment parser, ammo registration & Leadership scoring. */
#include "sim/swat4_equip.h"

#include "fmt/swat4_s4m.h"
#include "sim/ballistics.h"
#include "sim/items.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char eq_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int eq_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (eq_lo(*a) != eq_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int eq_starts_ci(const char *s, const char *pref)
{
  if (!s || !pref)
    return 0;
  while (*pref) {
    if (eq_lo(*s) != eq_lo(*pref))
      return 0;
    s++;
    pref++;
  }
  return 1;
}

static int eq_ends_ci(const char *s, const char *suf)
{
  if (!s || !suf)
    return 0;
  size_t sl = strlen(s), tl = strlen(suf);
  return sl >= tl && eq_ieq(s + sl - tl, suf);
}

static int eq_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle)
    return 0;
  size_t nl = strlen(needle);
  for (size_t i = 0; hay[i]; i++) {
    size_t k = 0;
    while (k < nl && hay[i + k] && eq_lo(hay[i + k]) == eq_lo(needle[k]))
      k++;
    if (k == nl)
      return 1;
  }
  return 0;
}

static void eq_copy(char *dst, size_t cap, const char *src)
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

static void eq_copy_unquoted(char *dst, size_t cap, const char *src)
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

static int eq_parse_float(const char *s, float *out)
{
  if (!s || !*s)
    return -1;
  char *end = NULL;
  float v = strtof(s, &end);
  if (end == s || !isfinite(v))
    return -1;
  *out = v;
  return 0;
}

static int is_ignored_equip_section(const char *cls)
{
  static const char *const k_skip_exact[] = {
    "SubMachineGun", "Handgun", "MachineGun", "Shotgun", "CSBallBase",
    "VIPGrenade", "Detonator", "IAmCuffed"
  };
  for (size_t i = 0; i < sizeof k_skip_exact / sizeof k_skip_exact[0]; i++) {
    if (eq_ieq(cls, k_skip_exact[i]))
      return 1;
  }
  if (eq_ends_ci(cls, "Projectile") || eq_ends_ci(cls, "DamageType") ||
      eq_starts_ci(cls, "Deployed"))
    return 1;
  return 0;
}

static int is_tactical_class(const char *cls)
{
  static const char *const k_tac[] = {
    "FlashbangGrenade", "CSGasGrenade", "StingGrenade", "Wedge",
    "Optiwand", "Toolkit", "C2Charge", "Cuffs", "AmmoBandolier", "Lightstick"
  };
  for (size_t i = 0; i < sizeof k_tac / sizeof k_tac[0]; i++) {
    if (eq_ieq(cls, k_tac[i]))
      return 1;
  }
  return 0;
}

static int is_less_lethal_class(const char *cls)
{
  static const char *const k_ltl[] = {
    "LessLethalSG", "CSBallLauncher", "Taser", "Stingray", "PepperSpray",
    "StingGrenade", "FlashbangGrenade", "CSGasGrenade", "HK69GrenadeLauncher"
  };
  for (size_t i = 0; i < sizeof k_ltl / sizeof k_ltl[0]; i++) {
    if (eq_ieq(cls, k_ltl[i]))
      return 1;
  }
  return 0;
}

static int is_player_selectable_class(const char *cls, enum swat4_equip_category cat)
{
  if (cat != SWAT4_EQ_PRIMARY && cat != SWAT4_EQ_SECONDARY)
    return 0;
  static const char *const k_player[] = {
    "M4Super90SG", "NovaPumpSG", "BreachingSG", "LessLethalSG", "CSBallLauncher",
    "M4A1MG", "G36kMG", "MP5SMG", "SilencedMP5SMG", "UMP45SMG",
    "ColtAccurizedRifle", "HK69GrenadeLauncher", "FNP90SMG", "SAWMG",
    "ColtM1911HG", "Glock9mmHG", "PythonRevolverHG", "DesertEagleHG",
    "Taser", "Stingray", "PepperSpray"
  };
  for (size_t i = 0; i < sizeof k_player / sizeof k_player[0]; i++) {
    if (eq_ieq(cls, k_player[i]))
      return 1;
  }
  return 0;
}

static uint16_t default_mag_size(const char *cls)
{
  static const struct { const char *cls; uint16_t mag; } k_mags[] = {
    { "M4A1MG", 30 }, { "G36kMG", 30 }, { "AK47MG", 30 }, { "AK74MG", 30 },
    { "AK74suMG", 30 }, { "M4MG", 30 }, { "BadGuyG36kMG", 30 }, { "BadguyG36kMG", 30 },
    { "ColtAccurizedRifle", 20 }, { "SAWMG", 200 }, { "BadguySAWMG", 200 },
    { "FNP90SMG", 50 }, { "MP5SMG", 30 }, { "SilencedMP5SMG", 30 },
    { "BadguyMP5SMG", 30 }, { "BadguySilencedMP5SMG", 30 }, { "HK53SMG", 30 },
    { "UMP45SMG", 25 }, { "BadguyUMP45SMG", 25 }, { "UZISMG", 32 },
    { "TEC9SMG", 32 }, { "ColtM1911HG", 8 }, { "BadguyColtM1911HG", 8 },
    { "VIPColtM1911HG", 8 }, { "Glock9mmHG", 17 }, { "PythonRevolverHG", 6 },
    { "PythonRevolverHG_LowAmmo", 6 }, { "DesertEagleHG", 8 },
    { "BerettaM9HG", 15 }, { "BerettaM9HG_LowAmmo", 15 }, { "USP40HG", 12 },
    { "ScorpionHG", 20 }, { "IngramHG", 32 }, { "SniperRifle", 5 },
    { "M4Super90SG", 5 }, { "NovaPumpSG", 8 }, { "BreachingSG", 5 },
    { "LessLethalSG", 8 }, { "CSBallLauncher", 200 }, { "Taser", 1 },
    { "Stingray", 2 }, { "PepperSpray", 10 }, { "HK69GrenadeLauncher", 1 },
    { "M1Super90SG", 8 }, { "BadguyM4Super90SG", 5 }, { "Pump1SG", 8 },
    { "Pump2RifleGripSG", 8 }, { "SawedOffSG", 2 }
  };
  for (size_t i = 0; i < sizeof k_mags / sizeof k_mags[0]; i++) {
    if (eq_ieq(cls, k_mags[i].cls))
      return k_mags[i].mag;
  }
  return 0u;
}

static struct swat4_equip_def *find_or_add_def(struct swat4_equip_catalog *eq, const char *cls)
{
  for (size_t i = 0; i < eq->count; i++) {
    if (eq_ieq(eq->defs[i].class_name, cls))
      return &eq->defs[i];
  }
  if (eq->count == eq->cap) {
    size_t ncap = eq->cap ? eq->cap * 2u : 32u;
    struct swat4_equip_def *grown = realloc(eq->defs, ncap * sizeof *grown);
    if (!grown)
      return NULL;
    eq->defs = grown;
    eq->cap = ncap;
  }
  struct swat4_equip_def *d = &eq->defs[eq->count++];
  memset(d, 0, sizeof *d);
  eq_copy(d->class_name, sizeof d->class_name, cls);
  return d;
}

static int apply_equip_ini(struct swat4_equip_catalog *eq, const struct swat4_ini *ini,
                           int is_expansion)
{
  for (size_t si = 0; si < ini->nsections; si++) {
    const struct swat4_ini_section *sec = &ini->sections[si];
    if (!sec->name)
      continue;
    int is_prot = eq_starts_ci(sec->name, "SwatProtectiveEquipment");
    int is_eq = eq_starts_ci(sec->name, "SwatEquipment.") ||
                eq_starts_ci(sec->name, "SwatDesignerEquipment.");
    if (!is_prot && !is_eq)
      continue;
    const char *dot = strchr(sec->name, '.');
    if (!dot || !dot[1])
      continue;
    const char *cls = dot + 1;
    if (is_ignored_equip_section(cls))
      continue;

    struct swat4_equip_def *d = find_or_add_def(eq, cls);
    if (!d)
      return -1;
    d->is_expansion = (uint8_t)(is_expansion ? 1 : d->is_expansion);
    if (is_prot)
      d->category = SWAT4_EQ_PROTECTIVE;
    else if (is_tactical_class(cls))
      d->category = SWAT4_EQ_TACTICAL;
    else if (eq_ends_ci(cls, "HG") || eq_ends_ci(cls, "HG_LowAmmo") ||
             eq_ieq(cls, "Taser") || eq_ieq(cls, "Stingray") ||
             eq_ieq(cls, "PepperSpray"))
      d->category = SWAT4_EQ_SECONDARY;
    else
      d->category = SWAT4_EQ_PRIMARY;

    d->is_less_lethal = (uint8_t)is_less_lethal_class(cls);
    d->player_selectable = (uint8_t)is_player_selectable_class(cls, d->category);

    const char *fn = swat4_ini_get(sec, "FriendlyName");
    if (fn && *fn)
      eq_copy_unquoted(d->friendly_name, sizeof d->friendly_name, fn);
    else if (!d->friendly_name[0])
      eq_copy(d->friendly_name, sizeof d->friendly_name, cls);

    const char *ammo_vals[4] = {0};
    size_t na = swat4_ini_get_all(sec, "PlayerAmmoOption", ammo_vals, 4);
    if (na > 0) {
      if (na > 4) na = 4;
      d->nammo_options = (uint8_t)na;
      for (size_t a = 0; a < na; a++)
        eq_copy_unquoted(d->ammo_options[a], sizeof d->ammo_options[a], ammo_vals[a]);
    }
    if (d->nammo_options == 0) {
      const char *ea = swat4_ini_get(sec, "EnemyUsesAmmo");
      if (ea && *ea) {
        const char *q1 = strchr(ea, '"');
        if (q1) {
          const char *q2 = strchr(q1 + 1, '"');
          if (q2 && q2 > q1 + 1) {
            size_t len = (size_t)(q2 - (q1 + 1));
            if (len >= sizeof d->ammo_options[0])
              len = sizeof d->ammo_options[0] - 1u;
            memcpy(d->ammo_options[0], q1 + 1, len);
            d->ammo_options[0][len] = '\0';
            d->nammo_options = 1;
          }
        }
      }
    }

    const char *ms = swat4_ini_get(sec, "MagazineSize");
    if (ms && *ms) {
      long m = strtol(ms, NULL, 10);
      if (m > 0 && m <= 2000)
        d->mag_size = (uint16_t)m;
    } else if (d->mag_size == 0) {
      d->mag_size = default_mag_size(cls);
    }

    float f = 0.0f;
    if (eq_parse_float(swat4_ini_get(sec, "Range"), &f) == 0 && f > 0.0f)
      d->range_in = f * SWAT4_UU_TO_INCHES;
    else if (d->range_in == 0.0f && d->category != SWAT4_EQ_TACTICAL &&
             d->category != SWAT4_EQ_PROTECTIVE)
      d->range_in = 4000.0f * SWAT4_UU_TO_INCHES;

    if (eq_parse_float(swat4_ini_get(sec, "MuzzleVelocity"), &f) == 0 && f > 0.0f)
      d->muzzle_velocity = f;
    const char *fl = swat4_ini_get(sec, "HasAttachedFlashlight");
    if (fl && *fl)
      d->has_flashlight = (uint8_t)eq_ieq(fl, "true");
    if (eq_parse_float(swat4_ini_get(sec, "ZoomedFOV"), &f) == 0 && f > 1.0f)
      d->zoomed_fov = f;
    if (eq_parse_float(swat4_ini_get(sec, "RecoilMagnitude"), &f) == 0 && f >= 0.0f)
      d->recoil_mag = f;
    if (eq_parse_float(swat4_ini_get(sec, "StandingAimError"), &f) == 0 && f >= 0.0f)
      d->standing_aim_err = f;
    if (eq_parse_float(swat4_ini_get(sec, "Damage"), &f) == 0 && f >= 0.0f)
      d->damage = f;
    if (eq_parse_float(swat4_ini_get(sec, "AIStingDuration"), &f) == 0 && f > 0.0f)
      d->ai_stun_sec = f;
    else if (eq_parse_float(swat4_ini_get(sec, "AITasedDuration"), &f) == 0 && f > 0.0f)
      d->ai_stun_sec = fmaxf(f, 5.0f);
    else if (eq_parse_float(swat4_ini_get(sec, "AIPepperSprayedDuration"), &f) == 0 && f > 0.0f)
      d->ai_stun_sec = f;

    if (eq_parse_float(swat4_ini_get(sec, "PlayerStingDuration"), &f) == 0 && f > 0.0f)
      d->player_stun_sec = f;
    else if (eq_parse_float(swat4_ini_get(sec, "PlayerTasedDuration"), &f) == 0 && f > 0.0f)
      d->player_stun_sec = f;
    else if (eq_parse_float(swat4_ini_get(sec, "PlayerPepperSprayedDuration"), &f) == 0 && f > 0.0f)
      d->player_stun_sec = f;

    if (eq_parse_float(swat4_ini_get(sec, "MoraleModifier"), &f) == 0 && f > 0.0f)
      d->morale_mod = f;

    const char *np = swat4_ini_get(sec, "NProbes");
    if (np && *np) {
      long v = strtol(np, NULL, 10);
      if (v > 0 && v <= 16)
        d->nprobes = (uint8_t)v;
    } else if ((eq_ieq(cls, "Taser") || eq_ieq(cls, "Stingray")) && d->nprobes == 0) {
      d->nprobes = eq_ieq(cls, "Stingray") ? 4 : 2;
    }

    const char *fm[4] = {0};
    size_t nfm = swat4_ini_get_all(sec, "AvailableFireMode", fm, 4);
    if (nfm > 0) {
      uint8_t bits = 0;
      for (size_t i = 0; i < nfm; i++) {
        if (eq_ieq(fm[i], "FireMode_Single")) bits |= SWAT4_FM_SINGLE;
        else if (eq_ieq(fm[i], "FireMode_Burst")) bits |= SWAT4_FM_BURST;
        else if (eq_ieq(fm[i], "FireMode_Auto")) bits |= SWAT4_FM_AUTO;
        else if (eq_ieq(fm[i], "FireMode_SingleTaser")) bits |= SWAT4_FM_SINGLE_TASER;
        else if (eq_ieq(fm[i], "FireMode_DoubleTaser")) bits |= SWAT4_FM_DOUBLE_TASER;
      }
      if (bits)
        d->fire_modes = bits;
    }
    if (d->fire_modes == 0)
      d->fire_modes = SWAT4_FM_SINGLE;
  }
  return 0;
}

int swat4_equip_load(const char *install_root, struct swat4_equip_catalog *out)
{
  if (!install_root || !*install_root || !out)
    return -1;
  memset(out, 0, sizeof *out);

  char path[1024];
  if (swat4_resolve_path(install_root, "Content/System/SwatEquipment.ini", path, sizeof path) != 0)
    return -1;

  struct swat4_ini base = {0};
  if (swat4_ini_load_file(path, &base) != 0)
    return -1;
  int rc = apply_equip_ini(out, &base, 0);
  swat4_ini_free(&base);
  if (rc != 0) {
    swat4_equip_free(out);
    return -1;
  }

  if (swat4_resolve_path(install_root, "ContentExpansion/System/SwatEquipment.ini",
                         path, sizeof path) == 0) {
    struct swat4_ini exp_ini = {0};
    if (swat4_ini_load_file(path, &exp_ini) != 0) {
      swat4_equip_free(out);
      return -1;
    }
    rc = apply_equip_ini(out, &exp_ini, 1);
    swat4_ini_free(&exp_ini);
    if (rc != 0) {
      swat4_equip_free(out);
      return -1;
    }
  }
  return 0;
}

void swat4_equip_free(struct swat4_equip_catalog *eq)
{
  if (!eq)
    return;
  free(eq->defs);
  memset(eq, 0, sizeof *eq);
}

const struct swat4_equip_def *swat4_equip_find(const struct swat4_equip_catalog *eq,
                                               const char *class_name)
{
  if (!eq || !class_name || !*class_name)
    return NULL;
  for (size_t i = 0; i < eq->count; i++) {
    if (eq_ieq(eq->defs[i].class_name, class_name))
      return &eq->defs[i];
  }
  return NULL;
}

static void init_swat4_ammo(const char *key, struct swat3_ammo_def *a)
{
  memset(a, 0, sizeof *a);
  eq_copy(a->key, sizeof a->key, key);
  eq_copy(a->name_key, sizeof a->name_key, key);
  a->point_blank_mul = 1.5f;
  a->muzzle_fps = 1400.0f;
  a->sound_vol = 100.0f;
  a->has_body = 1;
  a->has_mat = 1;

  int is_ltl = eq_icontains(key, "LessLethal") || eq_icontains(key, "Beanbag") ||
               eq_icontains(key, "CSBall") || eq_icontains(key, "Taser") ||
               eq_icontains(key, "Stingray") || eq_icontains(key, "PepperSpray") ||
               eq_icontains(key, "HK69GL_");
  int is_breach = eq_icontains(key, "Breaching");
  int is_buck = !is_ltl && !is_breach && !eq_icontains(key, "Sabot") &&
                (eq_icontains(key, "Super90") || eq_icontains(key, "NovaPump") ||
                 eq_icontains(key, "Pump1SG") || eq_icontains(key, "Pump2Rifle") ||
                 eq_icontains(key, "SawedOff"));
  int is_jhp = eq_icontains(key, "_JHP") || eq_icontains(key, "JHP");
  int is_sabot = eq_icontains(key, "Sabot");
  int is_rifle = eq_icontains(key, "M4A1") || eq_icontains(key, "G36k") ||
                 eq_icontains(key, "AK47") || eq_icontains(key, "ColtAR") ||
                 eq_icontains(key, "SAWMG") || eq_icontains(key, "FNP90") ||
                 eq_icontains(key, "556x45") || eq_icontains(key, "762x39") ||
                 eq_icontains(key, "sniper");
  int is_heavy_hg = eq_icontains(key, "DEHG_") || eq_icontains(key, "1911") ||
                    eq_icontains(key, "UMP45") || eq_icontains(key, "USP40");

  a->less_lethal = is_ltl ? 1 : 0;
  a->breaching = is_breach ? 1 : 0;
  a->buckshot = is_buck ? 1 : 0;
  if (is_breach) {
    a->ap_pct = 20;
    a->point_blank_mul = 2.0f;
  } else if (is_ltl) {
    a->ap_pct = (eq_icontains(key, "Taser") || eq_icontains(key, "Stingray")) ? 100 : -40;
    a->sound_vol = (eq_icontains(key, "LessLethal") || eq_icontains(key, "Beanbag")) ? 120.0f : 35.0f;
  } else if (is_buck) {
    a->ap_pct = -20;
    a->point_blank_mul = 2.0f;
  } else if (is_sabot) {
    a->ap_pct = 85;
    a->point_blank_mul = 1.6f;
  } else if (is_rifle) {
    a->ap_pct = is_jhp ? 15 : 95;
  } else {
    a->ap_pct = is_jhp ? 5 : 60;
  }

  for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++) {
    uint16_t hp = 0, sk = 0;
    uint8_t ws = 1;
    if (is_ltl) {
      if (eq_icontains(key, "LessLethal") || eq_icontains(key, "Beanbag")) {
        hp = 5;
        sk = 65;
      } else if (eq_icontains(key, "TripleBaton")) {
        hp = 8;
        sk = 75;
      } else if (eq_icontains(key, "Taser") || eq_icontains(key, "Stingray")) {
        hp = 0;
        sk = 90;
      } else {
        hp = 0;
        sk = 80;
      }
      ws = 0;
    } else if (is_breach) {
      hp = (z <= SWAT3_ZONE_NECK) ? 45u : (z <= SWAT3_ZONE_PELVIS ? 28u : 15u);
      sk = 55;
      ws = 2;
    } else if (is_buck) {
      hp = (z <= SWAT3_ZONE_NECK) ? 100u : (z <= SWAT3_ZONE_PELVIS ? 35u : 12u);
      sk = hp;
      ws = 2;
    } else if (is_sabot) {
      hp = (z <= SWAT3_ZONE_NECK) ? 100u : (z <= SWAT3_ZONE_PELVIS ? 82u : 45u);
      sk = hp;
      ws = 2;
    } else if (is_rifle) {
      hp = (z <= SWAT3_ZONE_NECK) ? 100u : (z <= SWAT3_ZONE_PELVIS ? (is_jhp ? 85u : 75u) : 42u);
      sk = hp;
      ws = (z <= SWAT3_ZONE_PELVIS) ? 2 : 1;
    } else if (is_heavy_hg) {
      hp = (z <= SWAT3_ZONE_NECK) ? 100u : (z <= SWAT3_ZONE_PELVIS ? (is_jhp ? 75u : 62u) : 35u);
      sk = hp;
      ws = 1;
    } else {
      hp = (z <= SWAT3_ZONE_NECK) ? 100u : (z <= SWAT3_ZONE_PELVIS ? (is_jhp ? 55u : 42u) : 25u);
      sk = hp;
      ws = 1;
    }
    a->body[z].health_pct = hp;
    a->body[z].skill_pct = sk;
    a->body[z].wound_size = ws;
  }

  for (int m = 0; m < SWAT3_MAT_COUNT; m++) {
    uint16_t den = (a->ap_pct >= 80) ? 7u : 12u;
    if (m == SWAT3_MAT_STEEL) den = (uint16_t)(a->ap_pct >= 80 ? 18u : 28u);
    else if (m == SWAT3_MAT_BRICK) den = (uint16_t)(a->ap_pct >= 80 ? 10u : 20u);
    else if (m == SWAT3_MAT_GLASS) den = 5u;
    else if (m == SWAT3_MAT_PLASTER) den = 6u;
    a->mat[m].density_pct = is_ltl ? 100u : den;

    const char *ent_d = "bullet_med";
    const char *ext_d = "woodexit_med";
    if (is_ltl) {
      ent_d = "bullet_ltl";
      ext_d = "";
    } else if (m == SWAT3_MAT_GLASS) {
      ent_d = "glassblast_med";
      ext_d = "glassblastexit_med";
    } else if (m == SWAT3_MAT_WOOD || m == SWAT3_MAT_CREAKY_WOOD) {
      ent_d = "woodshot_med";
      ext_d = "woodexit_med";
    } else if (m == SWAT3_MAT_BRICK) {
      ent_d = "brickshot_med";
      ext_d = "brickexit_med";
    } else if (m == SWAT3_MAT_PLASTER) {
      ent_d = "plastershot_med";
      ext_d = "plasterexit_med";
    } else if (m == SWAT3_MAT_STEEL) {
      ent_d = "metal_shot_med";
      ext_d = "shtmetlext_med";
    } else if (m == SWAT3_MAT_SHEET_METAL) {
      ent_d = "shtmetlent_med";
      ext_d = "shtmetlext_med";
    } else if (m == SWAT3_MAT_CARPET) {
      ent_d = "carpetshot_med";
      ext_d = "woodexit_med";
    } else if (m == SWAT3_MAT_GRAVEL) {
      ent_d = "gravelshot_med";
      ext_d = "woodexit_med";
    } else if (m == SWAT3_MAT_MUD) {
      ent_d = "mudshot_med";
      ext_d = "woodexit_med";
    }
    eq_copy(a->mat[m].entry_decal, sizeof a->mat[m].entry_decal, ent_d);
    eq_copy(a->mat[m].exit_decal, sizeof a->mat[m].exit_decal, ext_d);
  }
}

int swat4_equip_register_sim(const struct swat4_equip_catalog *eq, struct swat3_sim *sim)
{
  if (!eq || !sim)
    return -1;

  struct swat3_ammo_def sniper_ammo;
  init_swat4_ammo("swat4_308_sniper", &sniper_ammo);
  (void)swat3_ballistics_add_ammo(&sim->ballistics, &sniper_ammo);

  static const char *const k_hk69_extra[] = {
    "SwatAmmo2.HK69GL_FlashbangGrenadeAmmo",
    "SwatAmmo2.HK69GL_TripleBatonAmmo"
  };
  for (size_t i = 0; i < sizeof k_hk69_extra / sizeof k_hk69_extra[0]; i++) {
    struct swat3_ammo_def ha;
    init_swat4_ammo(k_hk69_extra[i], &ha);
    (void)swat3_ballistics_add_ammo(&sim->ballistics, &ha);
  }

  for (size_t i = 0; i < eq->count; i++) {
    const struct swat4_equip_def *d = &eq->defs[i];
    if (d->category != SWAT4_EQ_PRIMARY && d->category != SWAT4_EQ_SECONDARY)
      continue;

    for (uint8_t a = 0; a < d->nammo_options && a < 4u; a++) {
      struct swat3_ammo_def ad;
      init_swat4_ammo(d->ammo_options[a], &ad);
      (void)swat3_ballistics_add_ammo(&sim->ballistics, &ad);
    }

    struct swat3_weapon w;
    memset(&w, 0, sizeof w);
    eq_copy(w.key, sizeof w.key, d->class_name);
    eq_copy(w.name_key, sizeof w.name_key, d->class_name);
    eq_copy(w.name, sizeof w.name, d->friendly_name[0] ? d->friendly_name : d->class_name);
    eq_copy(w.reticle, sizeof w.reticle, "ui_Aimpoint_redical");

    if (d->category == SWAT4_EQ_SECONDARY)
      w.gun_class = SWAT3_GUN_PISTOL;
    else if (eq_ends_ci(d->class_name, "SG"))
      w.gun_class = SWAT3_GUN_LOOSE_ROUNDS;
    else
      w.gun_class = SWAT3_GUN_MAGAZINE;

    w.suppressed = (eq_icontains(d->class_name, "Silenced") ||
                    eq_ieq(d->class_name, "Taser") ||
                    eq_ieq(d->class_name, "Stingray") ||
                    eq_ieq(d->class_name, "PepperSpray") ||
                    eq_ieq(d->class_name, "CSBallLauncher")) ? 1 : 0;
    w.sound_mul = w.suppressed ? 0.25f : 1.0f;
    w.flash_mul = w.suppressed ? 0.10f : 0.85f;
    w.flashlight = d->has_flashlight ? 1 : 0;
    w.link_to_chest = (w.gun_class != SWAT3_GUN_PISTOL);
    w.selectable = d->player_selectable ? 1 : 0;
    w.grip = (w.gun_class == SWAT3_GUN_PISTOL) ? 0 : 1;
    w.length = (w.gun_class == SWAT3_GUN_PISTOL) ? 8.0f : 24.0f;
    w.bound_radius = 4.0f;
    w.inertia = 1.2f;
    w.muzzle_velocity_mul = 1.0f;
    w.zoom = (d->zoomed_fov > 5.0f && d->zoomed_fov < 70.0f) ? (70.0f / d->zoomed_fov) : 1.0f;
    w.recoil_deg = d->recoil_mag > 0.0f ? fminf(12.0f, d->recoil_mag * 0.01f) : 2.0f;
    w.burst = (d->fire_modes & (SWAT4_FM_AUTO | SWAT4_FM_BURST)) ? 3 : 1;
    if (eq_ieq(d->class_name, "Taser") || eq_ieq(d->class_name, "Stingray"))
      w.fire_delay = 0.60f;
    else if (eq_ieq(d->class_name, "HK69GrenadeLauncher") || w.gun_class == SWAT3_GUN_LOOSE_ROUNDS)
      w.fire_delay = 0.45f;
    else if (eq_ieq(d->class_name, "PepperSpray") || eq_ieq(d->class_name, "CSBallLauncher"))
      w.fire_delay = 0.14f;
    else if (w.gun_class == SWAT3_GUN_PISTOL)
      w.fire_delay = 0.20f;
    else
      w.fire_delay = 0.10f;

    uint16_t cap = d->mag_size ? d->mag_size : 15u;
    if (eq_ieq(d->class_name, "HK69GrenadeLauncher")) {
      w.ammo[0].capacity = 1u;
      w.ammo[0].reserve = 5u;
      eq_copy(w.ammo[0].type, sizeof w.ammo[0].type, "SwatAmmo2.HK69GL_StingerGrenadeAmmo");
      w.ammo[1].capacity = 1u;
      w.ammo[1].reserve = 5u;
      eq_copy(w.ammo[1].type, sizeof w.ammo[1].type, "SwatAmmo2.HK69GL_CSGasGrenadeAmmo");
    } else {
      for (int slot = 0; slot < 2; slot++) {
        if (slot < (int)d->nammo_options) {
          eq_copy(w.ammo[slot].type, sizeof w.ammo[slot].type, d->ammo_options[slot]);
          w.ammo[slot].capacity = cap;
          if (eq_ieq(d->class_name, "Taser"))
            w.ammo[slot].reserve = 9u;
          else if (eq_ieq(d->class_name, "Stingray"))
            w.ammo[slot].reserve = 10u;
          else if (eq_ieq(d->class_name, "PepperSpray"))
            w.ammo[slot].reserve = 20u;
          else if (eq_ieq(d->class_name, "CSBallLauncher"))
            w.ammo[slot].reserve = 400u;
          else
            w.ammo[slot].reserve = (uint16_t)(cap * 4u);
        }
      }
      if (d->nammo_options == 0) {
        w.ammo[0].capacity = cap;
        w.ammo[0].reserve = (uint16_t)(cap * 4u);
      }
    }

    (void)swat3_weapons_add_custom(&sim->weapons, &w);
  }

  for (size_t wi = 0; wi < sim->weapons.count; wi++) {
    for (int a = 0; a < 2; a++) {
      sim->player.kit.mag_ammo[a][wi] = sim->weapons.defs[wi].ammo[a].capacity;
      sim->player.kit.reserve_ammo[a][wi] = sim->weapons.defs[wi].ammo[a].reserve;
    }
  }
  for (size_t ni = 0; ni < sim->nnpcs; ni++) {
    if (sim->npcs[ni].role != SWAT3_ROLE_OFFICER)
      continue;
    for (size_t wi = 0; wi < sim->weapons.count; wi++) {
      for (int a = 0; a < 2; a++) {
        sim->npcs[ni].kit.mag_ammo[a][wi] = sim->weapons.defs[wi].ammo[a].capacity;
        sim->npcs[ni].kit.reserve_ammo[a][wi] = sim->weapons.defs[wi].ammo[a].reserve;
      }
    }
  }
  return 0;
}

void swat4_equip_apply_bandolier(struct swat3_kit *kit,
                                 const struct swat3_weapon_catalog *weapons,
                                 int enable)
{
  if (!kit || !weapons)
    return;
  int was_on = (kit->wedges & 0x80u) != 0u;
  if (!!enable == was_on)
    return;
  if (enable) {
    kit->wedges |= 0x80u;
    for (int a = 0; a < 2; a++) {
      for (size_t w = 0; w < weapons->count && w < SWAT3_MAX_WEAPONS; w++) {
        uint32_t base_r = weapons->defs[w].ammo[a].reserve;
        if (base_r > 0u) {
          uint32_t next_r = ((uint32_t)kit->reserve_ammo[a][w] * 3u + 1u) / 2u;
          if (next_r > UINT16_MAX) next_r = UINT16_MAX;
          kit->reserve_ammo[a][w] = (uint16_t)next_r;
        }
      }
    }
    if (kit->flashbangs < 16) {
      kit->flashbangs++;
      kit->util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)kit->flashbangs;
    }
    if (kit->util_counts[SWAT3_UTIL_CSGAS] < 16)
      kit->util_counts[SWAT3_UTIL_CSGAS]++;
    if (kit->stingers < 16)
      kit->stingers++;
    if (kit->util_counts[SWAT3_UTIL_CHEMLITE] > 0 &&
        kit->util_counts[SWAT3_UTIL_CHEMLITE] < 16) {
      unsigned count = kit->util_counts[SWAT3_UTIL_CHEMLITE] + 2u;
      kit->util_counts[SWAT3_UTIL_CHEMLITE] = (uint8_t)(count > 16u ? 16u : count);
    }
  } else {
    kit->wedges &= 0x7fu;
    for (int a = 0; a < 2; a++) {
      for (size_t w = 0; w < weapons->count && w < SWAT3_MAX_WEAPONS; w++) {
        uint16_t base_r = weapons->defs[w].ammo[a].reserve;
        if (kit->reserve_ammo[a][w] > base_r)
          kit->reserve_ammo[a][w] = base_r;
      }
    }
  }
}

int swat4_difficulty_required_score(enum swat4_difficulty diff)
{
  switch (diff) {
  case SWAT4_DIFF_EASY:   return 0;
  case SWAT4_DIFF_NORMAL: return 50;
  case SWAT4_DIFF_HARD:   return 75;
  case SWAT4_DIFF_ELITE:  return 95;
  default:                return 50;
  }
}

static void find_proc_params(const struct swat4_catalog *cat, const char *cls,
                             int32_t *val, int32_t *tot, double *frac)
{
  if (!cat)
    return;
  for (size_t i = 0; i < cat->nprocedures; i++) {
    if (eq_ieq(cat->procedures[i].class_name, cls)) {
      if (val) *val = cat->procedures[i].value;
      if (tot && cat->procedures[i].total_bonus > 0) *tot = cat->procedures[i].total_bonus;
      if (frac) *frac = cat->procedures[i].per_enemy_fraction;
      return;
    }
  }
}

void swat4_score_evaluate(const struct swat3_sim *sim,
                          const struct swat4_catalog *cat,
                          enum swat4_difficulty diff,
                          int mission_complete,
                          struct swat4_leadership_breakdown *out)
{
  if (!sim || !out)
    return;
  memset(out, 0, sizeof *out);

  int32_t b_comp = 40, b_no_neut = 5, b_no_civ = 5, b_no_off_down = 10;
  int32_t b_pl_uninj = 5, b_toc = 5, b_weap = 5, susp_pool = 25;
  double f_unincap = 1.0, f_incap = 0.5, f_kill = 0.0;
  int32_t p_evac = -5, p_hos_inc = -5, p_hos_kill = -15;
  int32_t p_off_inc = -15, p_off_inj = -5, p_unauth_deadly = -10, p_unauth_force = -5;

  find_proc_params(cat, "Procedure_CompleteMission", &b_comp, NULL, NULL);
  find_proc_params(cat, "Procedure_NoSuspectsNeutralized", &b_no_neut, NULL, NULL);
  find_proc_params(cat, "Procedure_NoCiviliansInjured", &b_no_civ, NULL, NULL);
  find_proc_params(cat, "Procedure_NoOfficersDown", &b_no_off_down, NULL, NULL);
  find_proc_params(cat, "Procedure_PlayerUninjured", &b_pl_uninj, NULL, NULL);
  find_proc_params(cat, "Procedure_ReportCharactersToTOC", &b_toc, NULL, NULL);
  find_proc_params(cat, "Procedure_SecureAllWeapons", &b_weap, NULL, NULL);
  find_proc_params(cat, "Procedure_ArrestUnIncapacitatedSuspects", NULL, &susp_pool, &f_unincap);
  find_proc_params(cat, "Procedure_ArrestIncapacitatedSuspects", NULL, NULL, &f_incap);
  find_proc_params(cat, "Procedure_KillSuspects", NULL, NULL, &f_kill);
  find_proc_params(cat, "Procedure_EvacuateDownedOfficers", &p_evac, NULL, NULL);
  find_proc_params(cat, "Procedure_NoHostageIncapacitated", &p_hos_inc, NULL, NULL);
  find_proc_params(cat, "Procedure_NoHostageKilled", &p_hos_kill, NULL, NULL);
  find_proc_params(cat, "Procedure_NoOfficerIncapacitated", &p_off_inc, NULL, NULL);
  find_proc_params(cat, "Procedure_NoOfficerInjured", &p_off_inj, NULL, NULL);
  find_proc_params(cat, "Procedure_NoUnauthorizedUseOfDeadlyForce", &p_unauth_deadly, NULL, NULL);
  find_proc_params(cat, "Procedure_NoUnauthorizedUseOfForce", &p_unauth_force, NULL, NULL);

  int32_t unincap_arr = 0, incap_arr = 0, killed_s = 0, s_total = 0;
  int32_t h_inj = 0, h_kill = 0, off_down = 0, off_inj_alive = 0, un_evac = 0;
  int32_t unreported = 0, resolved_chars = 0;

  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active)
      continue;
    if (n->role == SWAT3_ROLE_OFFICER) {
      if (n->state == SWAT3_NPC_INCAPACITATED || n->health <= 0) {
        off_down++;
        if (!n->reported_toc)
          un_evac++;
      } else if (n->health < 100) {
        off_inj_alive++;
      }
      continue;
    }
    if (n->role == SWAT3_ROLE_SUSPECT && !n->friendly) {
      s_total++;
      if (n->state == SWAT3_NPC_CUFFED) {
        unincap_arr++;
        resolved_chars++;
        if (!n->reported_toc) unreported++;
      } else if (n->state == SWAT3_NPC_INCAPACITATED) {
        if (n->inj.incap_lethal == 2) killed_s++;
        else incap_arr++;
        resolved_chars++;
        if (!n->reported_toc) unreported++;
      } else {
        unreported++;
      }
    } else if (swat3_role_is_noncombatant(n->role)) {
      if (n->state == SWAT3_NPC_INCAPACITATED && n->inj.incap_lethal == 2)
        h_kill++;
      else if (n->health < 100 || n->state == SWAT3_NPC_INCAPACITATED)
        h_inj++;
      if (n->state == SWAT3_NPC_CUFFED || n->state == SWAT3_NPC_INCAPACITATED) {
        resolved_chars++;
        if (!n->reported_toc) unreported++;
      } else {
        unreported++;
      }
    }
  }
  if (sim->player.health <= 0) {
    off_down++;
    un_evac++;
  }
  if (h_inj < sim->score.hostages_injured)
    h_inj = sim->score.hostages_injured;
  if (h_kill < sim->score.hostages_killed)
    h_kill = sim->score.hostages_killed;
  if (killed_s < sim->score.suspects_killed)
    killed_s = sim->score.suspects_killed;
  if (s_total < sim->score.suspects_total)
    s_total = sim->score.suspects_total;

  int32_t unsec = 0;
  for (size_t d = 0; d < sim->ndrops; d++) {
    if (sim->drops[d].active && !sim->drops[d].secured)
      unsec++;
  }

  out->unincap_arrested = unincap_arr;
  out->incap_arrested = incap_arr;
  out->killed_suspects = killed_s;
  out->unauth_force = (int32_t)(sim->swat4.roe_unauth & 0x0fu);
  out->unauth_deadly_force = (int32_t)((sim->swat4.roe_unauth >> 4) & 0x0fu);
  out->unreported_chars = unreported;
  out->unsecured_weapons = unsec;

  out->bonus_complete = mission_complete ? b_comp : 0;
  if (s_total > 0) {
    double weighted = (double)unincap_arr * f_unincap +
                      (double)incap_arr * f_incap +
                      (double)killed_s * f_kill;
    double raw = (weighted / (double)s_total) * (double)susp_pool;
    out->bonus_suspects = (int32_t)llround(raw);
    if (out->bonus_suspects < 0) out->bonus_suspects = 0;
    if (out->bonus_suspects > susp_pool) out->bonus_suspects = susp_pool;
  } else {
    out->bonus_suspects = mission_complete ? susp_pool : 0;
  }

  out->bonus_no_suspect_neut = (incap_arr == 0 && killed_s == 0 &&
                                (mission_complete || s_total == 0 || unincap_arr > 0))
                             ? b_no_neut : 0;
  out->bonus_no_civ_injured = (h_inj == 0 && h_kill == 0) ? b_no_civ : 0;
  out->bonus_no_officers_down = (off_down == 0) ? b_no_off_down : 0;
  out->bonus_player_uninjured = (sim->player.health >= 100) ? b_pl_uninj : 0;
  out->bonus_report_toc = (unreported == 0 && (resolved_chars > 0 || mission_complete))
                        ? b_toc : 0;
  out->bonus_secure_weapons = (unsec == 0 && (sim->ndrops > 0 || mission_complete))
                            ? b_weap : 0;

  out->penalty_evac_downed = un_evac * p_evac;
  out->penalty_hostage_incap = h_inj * p_hos_inc;
  out->penalty_hostage_killed = h_kill * p_hos_kill;
  out->penalty_officer_incap = off_down * p_off_inc;
  out->penalty_officer_injured = off_inj_alive * p_off_inj;
  out->penalty_unauth_deadly = out->unauth_deadly_force * p_unauth_deadly;
  out->penalty_unauth_force = out->unauth_force * p_unauth_force;

  int32_t total = out->bonus_complete + out->bonus_suspects +
                  out->bonus_no_suspect_neut + out->bonus_no_civ_injured +
                  out->bonus_no_officers_down + out->bonus_player_uninjured +
                  out->bonus_report_toc + out->bonus_secure_weapons +
                  out->penalty_evac_downed + out->penalty_hostage_incap +
                  out->penalty_hostage_killed + out->penalty_officer_incap +
                  out->penalty_officer_injured + out->penalty_unauth_deadly +
                  out->penalty_unauth_force;
  if (total < 0 || sim->score.mission_failed)
    total = 0;
  if (total > 100)
    total = 100;
  out->total_score = total;
  out->required_score = swat4_difficulty_required_score(diff);
  out->passed_difficulty = (mission_complete && !sim->score.mission_failed &&
                            total >= out->required_score) ? 1 : 0;
}
