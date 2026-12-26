/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "net/net.h"
#include "sim/sim.h"
#include "sim/text.h"

#define CHECK(x) do { if (!(x)) { \
  fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; \
} } while (0)

_Static_assert(sizeof(struct swat3_sim_snapshot) <= SWAT3_NET_MAX_SNAP,
               "weapon inventory must fit in a lockstep welcome");

static int write_file(const char *dir, const char *name, const char *data)
{
  char path[512];
  if (snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path)
    return -1;
  FILE *f = fopen(path, "wb");
  if (!f) return -1;
  int rc = fputs(data, f);
  return fclose(f) || rc == EOF ? -1 : 0;
}

struct shots {
  int count;
  int suppressed;
  char cue[64];
};

static void capture(void *ctx, enum swat3_sa_event_kind kind, struct swat3_vec3 pos,
                    int weapon, const char *cue)
{
  struct shots *shots = ctx;
  (void)pos;
  (void)weapon;
  if (kind != SWAT3_SA_GUNSHOT_UNSUPPRESSED && kind != SWAT3_SA_GUNSHOT_SUPPRESSED) return;
  shots->count++;
  shots->suppressed = kind == SWAT3_SA_GUNSHOT_SUPPRESSED;
  snprintf(shots->cue, sizeof shots->cue, "%s", cue ? cue : "");
}

static void step(struct swat3_sim *sim, uint32_t actions)
{
  const struct swat3_input_state in = {.actions = actions};
  swat3_sim_step(sim, &in);
}

static int test_independent_inputs(struct swat3_sim *sim)
{
  struct swat3_sim_snapshot before;
  swat3_sim_export_snapshot(sim, &before);
  struct swat3_kit *kit = &sim->player.kit;
  kit->active_util = SWAT3_UTIL_FLASHBANG;
  int flashbangs = kit->flashbangs;

  step(sim, SWAT3_ACTION_BIT(SWAT3_ACTION_ZOOM));
  CHECK(kit->zoomed && !kit->ammo_slot && kit->active_util == SWAT3_UTIL_FLASHBANG);
  step(sim, SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO2));
  CHECK(kit->zoomed && kit->ammo_slot == 1 && kit->active_util == SWAT3_UTIL_FLASHBANG);
  step(sim, SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO1));
  CHECK(kit->zoomed && !kit->ammo_slot && kit->flashbangs == flashbangs);

  step(sim, SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO2) | SWAT3_ACT_EXT_UTIL_USE);
  CHECK(kit->zoomed && kit->ammo_slot == 1 && kit->flashbangs == flashbangs - 1);
  step(sim, SWAT3_ACT_EXT_UTIL_NEXT);
  CHECK(kit->zoomed && kit->ammo_slot == 1 && kit->active_util == SWAT3_UTIL_CSGAS);
  step(sim, SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO1) | SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_TOOLKIT));
  CHECK(kit->zoomed && !kit->ammo_slot && kit->active_util == SWAT3_UTIL_TOOLKIT);

  CHECK(swat3_sim_import_snapshot(sim, &before) == 0);
  return 0;
}

static int test_merge_and_sim(void)
{
  const char *tmp = getenv("TMPDIR");
  if (!tmp) tmp = "/srv/storage/tmp";
  char root[384];
  CHECK(snprintf(root, sizeof root, "%s/d1-XXXXXX", tmp) < (int)sizeof root && mkdtemp(root));
  char sub[400];
  CHECK(snprintf(sub, sizeof sub, "%s/second-XXXXXX", root) < (int)sizeof sub && mkdtemp(sub));

  CHECK(!write_file(root, "modguns.dat",
    "Guns\n{\n"
    "m4 30 1 .1 3 shot1 shot2 star flame (test,4,9) (alt,3,5) dry 3 1 3 "
    "(1,2,3) 1 0 2 1.5 1 .6 1 1 1 $loadout\n"
    "testsidearm 8 1 .3 2 s s star flame (test,4,7) (alt,2,3) dry 1 0 3 "
    "(0,0,2) 1 0 1 1 1 .5 1 0 1 $missing\n}\n"));
  CHECK(!write_file(sub, "MODGUNS.DAT",
    "Guns\n{\n"
    "M4 32 1 .1 4 shot1 shot2 star flame (test,4,9) (alt,3,5) dry 3 1 3 "
    "(1,2,3) .5 1 2 2 .2 .3 1 1 1 $loadout\n}\n"));
  CHECK(!write_file(root, "strings.dat", "Strings\n{\nloadout Base name\n}\n"));
  CHECK(!write_file(sub, "modstrings.dat", "Strings\n{\nLOADOUT Override name\n}\n"));

  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(vfs && sim && !swat3_vfs_mount_dir(vfs, root) && !swat3_vfs_mount_dir(vfs, sub));
  CHECK(!swat3_sim_init(sim, vfs) && !swat3_sim_load_mission(sim, "synthetic"));
  CHECK(sim->weapons.count == 6);
  swat3_weapon_id w = sim->weapons.primary;
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, w);
  CHECK(w == swat3_weapon_find(&sim->weapons, "m4a1") && !strcmp(gun->name, "Override name"));
  CHECK(gun->length == 32.f && gun->render_offset.z == 3.f && gun->muzzle_velocity_mul == .5f);
  CHECK(gun->inertia == 2.f && gun->flash_mul == .3f && gun->suppressed);
  CHECK(swat3_weapon_get(&sim->weapons, swat3_weapon_find(&sim->weapons, "testsidearm")) != NULL);
  swat3_weapon_id sidearm = swat3_weapon_next(&sim->weapons, sim->weapons.sidearm, 1);
  CHECK(sidearm == swat3_weapon_find(&sim->weapons, "testsidearm"));
  CHECK(!strcmp(swat3_weapon_name(&sim->weapons, sidearm), "missing not found"));
  sim->nnpcs = 0;
  struct swat3_kit *kit = &sim->player.kit;
  CHECK(kit->mag_ammo[0][w] == 9 && kit->reserve_ammo[0][w] == 27);
  CHECK(kit->mag_ammo[1][w] == 5 && kit->reserve_ammo[1][w] == 10);
  CHECK(test_independent_inputs(sim) == 0);

  struct shots shots = {0};
  sim->sound_ctx = &shots;
  sim->sound_sink = capture;
  uint32_t fire = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
  step(sim, fire | SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO2) | SWAT3_ACTION_BIT(SWAT3_ACTION_ZOOM));
  CHECK(kit->zoomed && kit->ammo_slot == 1 && kit->burst_left == 2);
  CHECK(kit->recoil == 4.f && kit->muzzle_flash_ticks == 1);
  CHECK(shots.count == 1 && shots.suppressed && !strcmp(shots.cue, "shot2"));
  step(sim, 0);
  CHECK(kit->recoil > 3.f && shots.count == 1);
  step(sim, 0);
  CHECK(shots.count == 1);
  sim->player.inj.arm_injury = 50;
  kit->recoil = 7.f;
  step(sim, 0);
  CHECK(shots.count == 2);
  CHECK(fabsf(kit->recoil - 6.02f) < 0.0001f);
  step(sim, 0);
  CHECK(shots.count == 2 && fabsf(kit->recoil - 5.1772f) < 0.0001f);
  sim->player.inj.arm_injury = 0;
  for (int i = 0; i < 2; i++) step(sim, 0);
  CHECK(shots.count == 3 && kit->mag_ammo[1][w] == 2 && kit->mag_ammo[0][w] == 9);

  step(sim, SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD));
  for (int i = 0; i < 27; i++) step(sim, 0);
  CHECK(kit->mag_ammo[1][w] == 5 && kit->reserve_ammo[1][w] == 7);
  step(sim, SWAT3_ACTION_BIT(SWAT3_ACTION_SWAP_WEAPON));
  CHECK(kit->active_wpn == sim->weapons.sidearm && !kit->zoomed && !kit->ammo_slot);
  for (int i = 0; i < 18; i++) step(sim, fire);
  CHECK(shots.count == 4);

  struct swat3_sim_snapshot snap;
  swat3_sim_export_snapshot(sim, &snap);
  kit->mag_ammo[1][w] = 0;
  CHECK(!swat3_sim_import_snapshot(sim, &snap) && kit->mag_ammo[1][w] == 5);
  snap.weapon_signature ^= 1u;
  CHECK(swat3_sim_import_snapshot(sim, &snap) != 0);

  step(sim, 0);
  swat3_sim_select_weapon(sim, w);
  const int shots_before_hold = shots.count;
  for (int i = 0; i < 10; i++) step(sim, fire);
  CHECK(shots.count == shots_before_hold + 4 && kit->mag_ammo[0][w] == 5);
  CHECK(kit->burst_left == 2);
  for (int i = 0; i < 9; i++) step(sim, 0);
  CHECK(shots.count == shots_before_hold + 6 && kit->mag_ammo[0][w] == 3);
  CHECK(kit->burst_left == 0);

  CHECK(!write_file(sub, "MODGUNS.DAT", "Guns\n{\ninvalid\n}\n"));
  struct swat3_weapon_catalog probe;
  CHECK(swat3_weapons_load(&probe, vfs) != 0);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(vfs);
  char path[450];
  snprintf(path, sizeof path, "%s/modguns.dat", root); unlink(path);
  snprintf(path, sizeof path, "%s/strings.dat", root); unlink(path);
  snprintf(path, sizeof path, "%s/MODGUNS.DAT", sub); unlink(path);
  snprintf(path, sizeof path, "%s/modstrings.dat", sub); unlink(path);
  rmdir(sub);
  rmdir(root);
  return 0;
}

static int test_owner(const char *root)
{
  static const struct { const char *archive, *key; size_t count; } mods[] = {
    {"classic gunshots.zip", NULL, 46},
    {"commander pack.zip", "uziswt_s", 67},
    {"m79.zip", "rifl_m79", 47},
    {"tier_one_pack.zip", "rifl_win70_blk", 59}
  };
  struct swat3_weapon_catalog catalog;
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && !swat3_vfs_mount_gamedata(vfs, root) && !swat3_weapons_load(&catalog, vfs));
  CHECK(catalog.count == 46);
  size_t missing = 0;
  for (size_t i = 0; i < catalog.count; i++) {
    const struct swat3_weapon *g = &catalog.defs[i];
    if (strstr(g->name, " not found") != NULL) {
      CHECK(!g->selectable);
      missing++;
    }
  }
  CHECK(missing == 12);
  static const char *const k_unpopulated_guns[12] = {
    "glock_hip", "glock_shld", "glock_ankle", "ak47", "uzi", "ar15",
    "cz75", "scorpion", "aug", "1187", "makarov", "win70"
  };
  for (size_t i = 0; i < 12; i++) {
    const struct swat3_weapon *ug = swat3_weapon_get(&catalog, swat3_weapon_find(&catalog, k_unpopulated_guns[i]));
    CHECK(ug && !ug->selectable && strstr(ug->name, " not found") != NULL);
  }
  struct swat3_sim *osim = calloc(1, sizeof *osim);
  CHECK(osim && !swat3_sim_init(osim, vfs) && osim->text != NULL && osim->nmissions >= 28);
  for (size_t i = 0; i < osim->nmissions; i++)
    CHECK(osim->missions[i].estab_loading[0] != '\0');
  static const char *const k_desc_guns[4] = { "m4", "mp5", "benelli", "1911" };
  for (size_t i = 0; i < 4; i++) {
    const struct swat3_weapon *dg = swat3_weapon_get(&osim->weapons, swat3_weapon_find(&osim->weapons, k_desc_guns[i]));
    char d[512];
    CHECK(dg && swat3_weapon_desc(dg, osim->text, d, sizeof d)[0] != '\0' && strchr(d, '\n') != NULL);
  }
  CHECK(strcmp(swat3_items_util_display_name(&osim->items, SWAT3_UTIL_FLASHBANG),
               swat3_util_name(SWAT3_UTIL_FLASHBANG)) != 0);
  swat3_sim_shutdown(osim);
  free(osim);
  const struct swat3_weapon *m4 = swat3_weapon_get(&catalog, catalog.primary);
  CHECK(m4 && m4->ammo[0].capacity == 30 && m4->ammo[1].capacity == 5 && m4->burst == 2);
  const struct swat3_weapon *ben = swat3_weapon_get(&catalog, swat3_weapon_find(&catalog, "benelli"));
  CHECK(ben && ben->ammo[0].capacity == 5 && ben->ammo[0].reserve == 25 && ben->burst == 1);
  const struct swat3_weapon *variant = swat3_weapon_get(&catalog, swat3_weapon_find(&catalog, "m4_asc"));
  CHECK(variant && variant->suppressed && variant->zoom == 4.f && variant->ammo[0].capacity == 100);
  swat3_vfs_destroy(vfs);
  for (size_t i = 0; i < sizeof mods / sizeof mods[0]; i++) {
    vfs = swat3_vfs_create();
    CHECK(vfs && !swat3_vfs_mount_gamedata(vfs, root));
    char name[128];
    snprintf(name, sizeof name, "mods/%s", mods[i].archive);
    uint8_t *zip;
    size_t size;
    CHECK(!swat3_vfs_slurp(vfs, name, &zip, &size));
    int rc = swat3_vfs_mount_zip_mem(vfs, zip, size, name);
    free(zip);
    CHECK(!rc && !swat3_weapons_load(&catalog, vfs));
    CHECK(catalog.count == mods[i].count);
    if (mods[i].key) {
      swat3_weapon_id id = swat3_weapon_find(&catalog, mods[i].key);
      CHECK(id >= 46 && !strstr(swat3_weapon_name(&catalog, id), " not found"));
    }
    swat3_vfs_destroy(vfs);
  }
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && !strcmp(argv[1], "--owner")) {
    const char *root = getenv("SWAT3_TEST_GAMEDATA");
    return root && *root ? test_owner(root) : 77;
  }
  return test_merge_and_sim();
}
