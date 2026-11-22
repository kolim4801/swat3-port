/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_SIM_WEAPONS_H
#define SWAT3_SIM_WEAPONS_H

#include "fmt/fmt.h"

#define SWAT3_MAX_WEAPONS 128
#define SWAT3_NO_WEAPON (-1)

typedef int swat3_weapon_id;

enum swat3_gun_class {
  SWAT3_GUN_PISTOL,
  SWAT3_GUN_MAGAZINE,
  SWAT3_GUN_LOOSE_ROUNDS
};

struct swat3_gun_ammo {
  char type[48];
  uint16_t capacity, reserve;
};

struct swat3_weapon {
  char key[48], name_key[64], name[128];
  char shot[2][64], dry[64], flash[2][48];
  char reticle[48], zoom_reticle[48];
  struct swat3_gun_ammo ammo[2];
  struct swat3_vec3 render_offset;
  float length, fire_delay, recoil_deg, bound_radius, muzzle_velocity_mul;
  float zoom, inertia, sound_mul, flash_mul;
  int grip, burst, gun_class, suppressed, flashlight, link_to_chest, selectable;
};

struct swat3_weapon_catalog {
  struct swat3_weapon defs[SWAT3_MAX_WEAPONS];
  size_t count;
  swat3_weapon_id primary, sidearm, suspect;
  uint64_t signature;
};

struct swat3_vfs;
struct swat3_text_catalog;
int swat3_weapons_load(struct swat3_weapon_catalog *catalog, struct swat3_vfs *vfs);
int swat3_weapons_load_with_text(struct swat3_weapon_catalog *catalog, struct swat3_vfs *vfs,
                                 const struct swat3_text_catalog *text);
/* Upsert an expansion/custom weapon definition and refresh catalog->signature. */
int swat3_weapons_add_custom(struct swat3_weapon_catalog *catalog,
                             const struct swat3_weapon *gun);
swat3_weapon_id swat3_weapon_find(const struct swat3_weapon_catalog *catalog, const char *key);
swat3_weapon_id swat3_weapon_next(const struct swat3_weapon_catalog *catalog,
                                   swat3_weapon_id current, int sidearm);
const struct swat3_weapon *swat3_weapon_get(const struct swat3_weapon_catalog *catalog,
                                            swat3_weapon_id id);
const char *swat3_weapon_name(const struct swat3_weapon_catalog *catalog, swat3_weapon_id id);
const char *swat3_weapon_desc(const struct swat3_weapon *gun,
                              const struct swat3_text_catalog *text,
                              char *out, size_t cap);
const char *swat3_weapon_model(const struct swat3_weapon *gun);
const char *swat3_weapon_preview(const struct swat3_weapon *gun);

#endif
