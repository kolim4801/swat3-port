/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_ballistics_items: L2 PAR-D2/PAR-D3/PAR-D4 acceptance tests for
 * data-driven ballistics, 21-zone armor/injuries, penetration decals,
 * 7 tactical utilities, D-003 assist invariance, and snapshot roundtrip. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ai/ai.h"
#include "fmt/mission.h"
#include "input/input.h"
#include "net/net.h"
#include "render/raster3d.h"
#include "sim/ballistics.h"
#include "sim/items.h"
#include "sim/objectives.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

_Static_assert(sizeof(struct swat3_sim_snapshot) <= SWAT3_NET_MAX_SNAP,
               "swat3_sim_snapshot must fit within SWAT3_NET_MAX_SNAP");

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                                \
    }                                                                          \
  } while (0)

static const char *get_tmp_root(void)
{
  const char *t = getenv("TMPDIR");
  return (t && *t) ? t : "/srv/storage/tmp";
}

static int ensure_dir(const char *path)
{
  struct stat st;
  if (stat(path, &st) == 0)
    return S_ISDIR(st.st_mode) ? 0 : -1;
  return mkdir(path, 0700);
}

static int write_text_file(const char *path, const char *txt)
{
  FILE *fp = fopen(path, "wb");
  if (!fp)
    return -1;
  size_t n = strlen(txt);
  int ok = fwrite(txt, 1, n, fp) == n;
  fclose(fp);
  return ok ? 0 : -1;
}

static uint64_t hash_sim(const struct swat3_sim *s)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(s, &r);
  return swat3_replay_digest(&r);
}

static int test_vfs_overlay_and_tables(void)
{
  char root[256], p1[280], p2[300], p3[320], p_cls[320];
  char f_mod[360], f_cfg[360], f_arm[360];
  snprintf(root, sizeof root, "%s/swat3-bi-%ld", get_tmp_root(), (long)getpid());
  snprintf(p1, sizeof p1, "%s/swatdata", root);
  snprintf(p2, sizeof p2, "%s/data", p1);
  snprintf(p3, sizeof p3, "%s/global", p2);
  snprintf(p_cls, sizeof p_cls, "%s/classes", p2);

  CHECK(ensure_dir(root) == 0);
  CHECK(ensure_dir(p1) == 0);
  CHECK(ensure_dir(p2) == 0);
  CHECK(ensure_dir(p3) == 0);
  CHECK(ensure_dir(p_cls) == 0);

  snprintf(f_mod, sizeof f_mod, "%s/modammodefs.dat", p3);
  snprintf(f_cfg, sizeof f_cfg, "%s/config.dat", p3);
  snprintf(f_arm, sizeof f_arm, "%s/swt_armor.dat", p_cls);

  /* Mod overlay with AmmoDefs-only M79 (multi-word display name), uint16
   * health_pct=200 (50cal), and omitted _throw_cs/_throw_fb rows in AmmoVsBody. */
  const char *mod_txt =
      "AmmoDefs {\n"
      "m79\t1.0\t0\t0\t0\t0\t250\t120\t40mm Flashbang\n"
      "50cal\t1.5\t100\t0\t0\t0\t2800\t180\t.50 caliber\n"
      "9mmHP\t1.5\t0\t0\t0\t0\t1100\t140\t$AMMO_9HP\n"
      "_throw_cs\t1.0\t-50\t1\t0\t0\t30\t60\tCS Gas canister\n"
      "_throw_fb\t1.0\t-50\t1\t0\t0\t30\t60\t$AMMO_THROW_FB\n"
      "}\n"
      "AmmoVsBody {\n"
      "50cal (200,100,large) (200,100,large) (200,100,large) (200,100,large) (200,100,large)"
      " (100,60,large) (100,60,large) (100,60,large) (100,60,large)"
      " (100,60,large) (100,60,large) (100,60,large) (100,60,large)"
      " (100,60,large) (100,60,large) (100,60,large) (100,60,large)"
      " (100,60,large) (100,60,large) (100,60,large) (100,60,large)\n"
      "9mmHP (100,60,small) (100,60,small) (55,45,small) (50,40,small) (45,35,small)"
      " (30,25,small) (30,25,small) (25,20,small) (20,15,small)"
      " (30,25,small) (30,25,small) (25,20,small) (20,15,small)"
      " (30,25,small) (25,20,small) (25,20,small) (20,15,small)"
      " (30,25,small) (25,20,small) (25,20,small) (20,15,small)\n"
      "}\n"
      "AmmoVsMaterials {\n"
      "50cal (5,0,0) (5,0,0) (5,0,0) (5,0,0) (5,0,0) (5,0,0) (2,0,0) (5,0,0) (5,0,0) (12,0,0) (8,0,0) (20,bullet_lg,woodexit_lg)\n"
      "9mmHP (10,0,0) (10,0,0) (10,0,0) (10,0,0) (10,0,0) (10,0,0) (10,glassblast_med,glassblastexit_med) (12,0,0) (12,0,0) (18,0,0) (10,0,0) (25,0,0)\n"
      "}\n";

  const char *cfg_txt =
      "Strings {\n"
      "MaxDoorBreachDist 72\n"
      "C2ApplyTime 2.5\n"
      "ToolkitTime 5\n"
      "GasAffectRange 256\n"
      "}\n";

  const char *arm_txt =
      "ArmorVsBody {\n"
      "Head 50 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "Neck 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "Chest 80 ltl_s ltl_e o_vest vest_e bleed_l bleed_le\n"
      "Abdomen 60 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "Pelvis 30 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "RightShoulder 40 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "RightElbow 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "RightForearm 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "RightHand 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "LeftShoulder 40 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "LeftElbow 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "LeftForearm 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "LeftHand 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "RightThigh 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "RightKnee 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "RightShin 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "RightFoot 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "LeftThigh 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "LeftKnee 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "LeftShin 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "LeftFoot 0 ltl_s ltl_e bleed_s bleed_e bleed_l bleed_le\n"
      "}\n";

  CHECK(write_text_file(f_mod, mod_txt) == 0);
  CHECK(write_text_file(f_cfg, cfg_txt) == 0);
  CHECK(write_text_file(f_arm, arm_txt) == 0);

  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v && swat3_vfs_mount_dir(v, root) == 0);

  struct swat3_ballistics_catalog cat;
  CHECK(swat3_ballistics_load(&cat, v) == 0);

  int id_m79 = swat3_ballistics_find_ammo(&cat, "m79");
  int id_50  = swat3_ballistics_find_ammo(&cat, "50cal");
  int id_cs  = swat3_ballistics_find_ammo(&cat, "_throw_cs");
  int id_fb  = swat3_ballistics_find_ammo(&cat, "_throw_fb");
  int id_swt = swat3_ballistics_find_armor(&cat, "swt");
  CHECK(id_m79 >= 0 && cat.ammo[id_m79].has_body == 0);
  CHECK(id_50 >= 0 && cat.ammo[id_50].body[SWAT3_ZONE_CHEST].health_pct == 200);
  CHECK(id_cs >= 0 && id_fb >= 0);
  CHECK(id_swt >= 0 && cat.armors[id_swt].zones[SWAT3_ZONE_CHEST].armor_pct == 80);
  CHECK(fabsf(cat.cfg.max_door_breach_dist - 72.f) < 1e-4f);
  CHECK(fabsf(cat.cfg.c2_apply_time - 2.5f) < 1e-4f);
  CHECK(fabsf(cat.cfg.toolkit_time - 5.0f) < 1e-4f);
  CHECK(fabsf(cat.cfg.gas_affect_range - 256.f) < 1e-4f);

  swat3_vfs_destroy(v);
  unlink(f_mod);
  unlink(f_cfg);
  unlink(f_arm);
  rmdir(p_cls);
  rmdir(p3);
  rmdir(p2);
  rmdir(p1);
  rmdir(root);
  return 0;
}

static int test_zones_armor_buckshot_ltl_injuries(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim *sim_b = calloc(1, sizeof *sim_b);
  CHECK(sim && sim_b);
  CHECK(swat3_sim_init(sim, NULL) == 0 && swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_sim_init(sim_b, NULL) == 0 && swat3_sim_load_mission(sim_b, "synthetic") == 0);

  /* Body-zone hit mapping across standing 68" character */
  CHECK(swat3_ballistics_hit_zone(64.f, 0.f, 68.f,  0.f) == SWAT3_ZONE_HEAD);
  CHECK(swat3_ballistics_hit_zone(56.f, 0.f, 68.f,  0.f) == SWAT3_ZONE_NECK);
  CHECK(swat3_ballistics_hit_zone(46.f, 0.f, 68.f,  0.f) == SWAT3_ZONE_CHEST);
  CHECK(swat3_ballistics_hit_zone(34.f, 0.f, 68.f,  0.f) == SWAT3_ZONE_ABDOMEN);
  CHECK(swat3_ballistics_hit_zone(25.f, 0.f, 68.f,  0.f) == SWAT3_ZONE_PELVIS);
  CHECK(swat3_ballistics_hit_zone(37.f, 0.f, 68.f,  9.f) == SWAT3_ZONE_R_FOREARM);
  CHECK(swat3_ballistics_hit_zone(37.f, 0.f, 68.f, -9.f) == SWAT3_ZONE_L_FOREARM);
  CHECK(swat3_ballistics_hit_zone(18.f, 0.f, 68.f,  3.f) == SWAT3_ZONE_R_THIGH);
  CHECK(swat3_ballistics_hit_zone( 2.f, 0.f, 68.f, -3.f) == SWAT3_ZONE_L_FOOT);

  /* APPercent formula: eff_armor = clamp((zone_armor * (100 - ap_pct)) / 100, 0, 95) */
  int id_hp   = swat3_ballistics_find_ammo(&sim->ballistics, "9mmHP");
  int id_fmj  = swat3_ballistics_find_ammo(&sim->ballistics, "9mmFMJ");
  int id_buck = swat3_ballistics_find_ammo(&sim->ballistics, "buckshot");
  int id_ltl  = swat3_ballistics_find_ammo(&sim->ballistics, "LTL");
  CHECK(id_hp >= 0 && id_fmj >= 0 && id_buck >= 0 && id_ltl >= 0);

  const struct swat3_armor_def *swt = &sim->ballistics.armors[sim->ballistics.armor_swt];
  int eff = -1, sk = -1;
  int d_hp = swat3_ballistics_armor_damage(&sim->ballistics.ammo[id_hp], swt,
                                           SWAT3_ZONE_CHEST, 200.f, 1.f, &eff, &sk);
  CHECK(eff == 60 && d_hp == 20);
  int d_fmj = swat3_ballistics_armor_damage(&sim->ballistics.ammo[id_fmj], swt,
                                            SWAT3_ZONE_CHEST, 200.f, 1.f, &eff, &sk);
  CHECK(eff == 24 && d_fmj == 27);
  swat3_ballistics_armor_damage(&sim->ballistics.ammo[id_buck], swt,
                                SWAT3_ZONE_CHEST, 200.f, 1.f, &eff, &sk);
  CHECK(eff == 72);

  /* 8-pellet buckshot determinism: identical RNG/pose across two sims */
  swat3_weapon_id shot_w = swat3_weapon_find(&sim->weapons, "benelli");
  if (shot_w == SWAT3_NO_WEAPON) shot_w = sim->weapons.primary;
  const struct swat3_weapon *ben = swat3_weapon_get(&sim->weapons, shot_w);
  CHECK(ben != NULL);
  struct swat3_vec3 eye = { 0.f, 46.f, 0.f };
  swat3_ballistics_fire(sim,   -1, eye, 0.f, 0.f, ben, 0, NULL);
  swat3_ballistics_fire(sim_b, -1, eye, 0.f, 0.f, ben, 0, NULL);
  CHECK(sim->rng_state == sim_b->rng_state);
  CHECK(hash_sim(sim) == hash_sim(sim_b));
  CHECK(sim->npcs[2].health < 100);
  CHECK(sim->ndecals > 0);

  /* LTL shot on active suspect lowers morale & surrenders without RoE penalty */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->npcs[2].state = SWAT3_NPC_ENGAGING;
  sim->score.roe_penalties = 0;
  swat3_ballistics_apply_hit(sim, -1, 2, id_ltl, SWAT3_ZONE_CHEST, 80.f, 1.f,
                             (struct swat3_vec3){120.f, 44.f, 0.f},
                             (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->npcs[2].stun_sec >= 3.5f);
  CHECK(sim->npcs[2].state == SWAT3_NPC_SURRENDERING);
  CHECK(sim->score.roe_penalties == 0);

  /* Cuffed subject hit by LTL stays cuffed (never reverts to surrendering) */
  sim->npcs[2].state = SWAT3_NPC_CUFFED;
  swat3_ballistics_apply_hit(sim, -1, 2, id_ltl, SWAT3_ZONE_CHEST, 80.f, 1.f,
                             (struct swat3_vec3){120.f, 44.f, 0.f},
                             (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->npcs[2].state == SWAT3_NPC_CUFFED);

  /* M79 _throw_40flash triggers flashbang instead of falling back to .223 damage */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  struct swat3_weapon m79_gun;
  memset(&m79_gun, 0, sizeof m79_gun);
  snprintf(m79_gun.key, sizeof m79_gun.key, "rifl_m79");
  snprintf(m79_gun.ammo[0].type, sizeof m79_gun.ammo[0].type, "_throw_40flash");
  m79_gun.gun_class = SWAT3_GUN_MAGAZINE;
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){0.f, 56.f, 0.f},
                        0.f, 0.f, &m79_gun, 0, NULL);
  CHECK(sim->npcs[2].stun_sec > 0.f && sim->npcs[2].health == 100);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);

  /* Deadly hit on hostage adds RoE penalty */
  swat3_ballistics_apply_hit(sim, -1, 3, id_hp, SWAT3_ZONE_CHEST, 80.f, 1.f,
                             (struct swat3_vec3){180.f, 44.f, 40.f},
                             (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->score.roe_penalties >= 25);

  /* Leg injury slows player speed; arm injury increases AI return-fire cooldown */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_sim_load_mission(sim_b, "synthetic") == 0);
  swat3_ballistics_apply_hit(sim, 2, -1, id_hp, SWAT3_ZONE_L_THIGH, 150.f, 1.f,
                             (struct swat3_vec3){0.f, 15.f, 0.f},
                             (struct swat3_vec3){1.f, 0.f, 0.f});
  CHECK(sim->player.inj.leg_injury > 0);
  struct swat3_input_state fwd = {0};
  fwd.move_y = 1.0f;
  swat3_sim_step(sim, &fwd);
  swat3_sim_step(sim_b, &fwd);
  CHECK(sim->player.pos.x > 0.0f && sim->player.pos.x < sim_b->player.pos.x);

  swat3_ballistics_apply_hit(sim, -1, 2, id_hp, SWAT3_ZONE_R_FOREARM, 150.f, 1.f,
                             (struct swat3_vec3){120.f, 37.f, 9.f},
                             (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->npcs[2].inj.arm_injury > 0);
  sim->npcs[0].fire_cooldown = 10;
  sim->npcs[1].fire_cooldown = 10;
  sim->npcs[2].fire_cooldown = 0;
  sim->npcs[2].armed = 1;
  sim->npcs[2].morale = 0.9f;
  sim->npcs[2].state = SWAT3_NPC_ENGAGING;
  swat3_ai_step(sim);
  CHECK(sim->npcs[2].fire_cooldown > 35);

  swat3_sim_shutdown(sim);
  swat3_sim_shutdown(sim_b);
  free(sim);
  free(sim_b);
  return 0;
}

static int test_indexed_static_trace(void)
{
  struct swat3_sim *linear = calloc(1, sizeof *linear);
  struct swat3_sim *indexed = calloc(1, sizeof *indexed);
  CHECK(linear && indexed);
  CHECK(!swat3_sim_init(linear, NULL) && !swat3_sim_init(indexed, NULL));
  CHECK(!swat3_sim_load_mission(linear, "synthetic") &&
        !swat3_sim_load_mission(indexed, "synthetic"));

  struct swat3_plane plane = {-1.f, 0.f, 0.f, -50.f};
  struct swat3_vec3 verts[] = {
    {50, -10, 350}, {50, -10, 450}, {50, 120, 450}, {50, 120, 350},
    {50, -10, -50}, {50, -10, 50}, {50, 120, 50}, {50, 120, -50}
  };
  uint32_t indices[] = {0, 1, 2, 3, 4, 5, 6, 7};
  struct swat3_scn_poly faces[128];
  for (size_t i = 0; i < sizeof faces / sizeof *faces; i++)
    faces[i] = (struct swat3_scn_poly){.tex_name = "steel_wall", .num_verts = 4};
  faces[48] = (struct swat3_scn_poly){.tex_name = "glass_win", .num_verts = 4, .first_corner = 4};
  faces[96].first_corner = 4;
  linear->scn = (struct swat3_scn){
    .nplanes = 1, .planes = &plane,
    .nverts = sizeof verts / sizeof *verts, .verts = verts,
    .ncorners = sizeof indices / sizeof *indices, .indices = indices,
    .npolys = sizeof faces / sizeof *faces, .polys = faces
  };
  indexed->scn = linear->scn;
  indexed->loaded = linear->loaded = 1;
  indexed->nnpcs = linear->nnpcs = 0;
  indexed->ndoors = linear->ndoors = 0;
  swat3_ballistics_prepare_scene(indexed);
  CHECK(indexed->trace_blocks);

  const struct swat3_weapon *base_gun = swat3_weapon_get(&linear->weapons, linear->weapons.primary);
  const struct swat3_weapon *indexed_gun = swat3_weapon_get(&indexed->weapons, indexed->weapons.primary);
  CHECK(base_gun && indexed_gun);
  const struct swat3_vec3 origins[] = {
    {0, 44, 50.25f}, {0, 44, 50.5f}, {100, 44, 0}, {0, 44, 400}
  };
  const float yaws[] = {0, 0, 3.14159265f, 0};
  for (size_t i = 0; i < sizeof origins / sizeof *origins; i++) {
    float base_hit, indexed_hit;
    swat3_ballistics_fire(linear, -1, origins[i], yaws[i], 0, base_gun, 0, &base_hit);
    swat3_ballistics_fire(indexed, -1, origins[i], yaws[i], 0, indexed_gun, 0, &indexed_hit);
    CHECK(indexed_hit == base_hit && hash_sim(indexed) == hash_sim(linear));
    CHECK(i == 1 ? indexed_hit > 50.f : fabsf(indexed_hit - 50.f) < 0.01f);
    if (i == 0)
      CHECK(indexed->ndecals && indexed->decals[0].mat == SWAT3_MAT_GLASS);
  }

  /* The fixture shares stack geometry across both sims. */
  indexed->loaded = linear->loaded = 2;
  swat3_sim_shutdown(indexed);
  swat3_sim_shutdown(linear);
  free(indexed);
  free(linear);
  return 0;
}

static int test_penetration_decals_and_breach(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);

  /* Build minimal synthetic SCN wall at x=50 spanning y=-10..120, z=-50..50 */
  struct swat3_plane plane = { -1.f, 0.f, 0.f, -50.f };
  struct swat3_vec3 verts[4] = {
    { 50.f, -10.f, -50.f },
    { 50.f, -10.f,  50.f },
    { 50.f, 120.f,  50.f },
    { 50.f, 120.f, -50.f }
  };
  uint32_t indices[4] = { 0, 1, 2, 3 };
  struct swat3_scn_poly poly;
  memset(&poly, 0, sizeof poly);
  snprintf(poly.tex_name, sizeof poly.tex_name, "glass_win");
  poly.first_corner = 0;
  poly.plane_idx = 0;
  poly.num_verts = 4;

  sim->loaded = 1;
  sim->scn.nplanes = 1; sim->scn.planes = &plane;
  sim->scn.nverts  = 4; sim->scn.verts  = verts;
  sim->scn.ncorners = 4; sim->scn.indices = indices;
  sim->scn.npolys  = 1; sim->scn.polys  = &poly;

  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, sim->weapons.primary);
  CHECK(gun != NULL);
  struct swat3_vec3 eye = { 0.f, 44.f, 0.f };

  /* Glass penetrates, hits suspect at x=120, records entry + exit decals */
  int hp0 = sim->npcs[2].health;
  float first_d = 0.f;
  swat3_ballistics_fire(sim, -1, eye, 0.f, 0.f, gun, 0, &first_d);
  CHECK(fabsf(first_d - 50.f) < 1.0f);
  CHECK(sim->npcs[2].health < hp0);
  int saw_entry = 0, saw_exit = 0;
  for (size_t i = 0; i < sim->ndecals; i++) {
    if (sim->decals[i].active && sim->decals[i].mat == SWAT3_MAT_GLASS) {
      if (sim->decals[i].is_exit) saw_exit = 1;
      else saw_entry = 1;
    }
  }
  CHECK(saw_entry && saw_exit);

  /* Switch texture to steel_wall: stops bullet cleanly */
  snprintf(poly.tex_name, sizeof poly.tex_name, "steel_wall");
  int hp1 = sim->npcs[2].health;
  swat3_ballistics_fire(sim, -1, eye, 0.f, 0.f, gun, 0, NULL);
  CHECK(sim->npcs[2].health == hp1);

  /* Triangular SCN wall: empty AABB corner at (50,80,30) does not block shot */
  struct swat3_vec3 tverts[3] = {
    { 50.f,   0.f, -50.f },
    { 50.f,   0.f,  50.f },
    { 50.f, 100.f, -50.f }
  };
  uint32_t tidx[3] = { 0, 1, 2 };
  struct swat3_scn_poly tpoly;
  memset(&tpoly, 0, sizeof tpoly);
  snprintf(tpoly.tex_name, sizeof tpoly.tex_name, "steel_wall");
  tpoly.num_verts = 3;
  tpoly.plane_idx = 0;
  tpoly.first_corner = 0;
  sim->scn.nverts = 3; sim->scn.verts = tverts;
  sim->scn.ncorners = 3; sim->scn.indices = tidx;
  sim->scn.npolys = 1; sim->scn.polys = &tpoly;
  sim->npcs[2].pos = (struct swat3_vec3){ 120.f, 35.f, 30.f };
  sim->npcs[2].health = 100;
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 0.f, 80.f, 30.f },
                        0.f, 0.f, gun, 0, NULL);
  CHECK(sim->npcs[2].health < 100);

  /* Unbind borrowed stack SCN before shutdown */
  memset(&sim->scn, 0, sizeof sim->scn);
  sim->loaded = 2;

  /* Shotgun / breaching round breaches locked door within MaxDoorBreachDist (120") */
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 60.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 60.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].locked = 1;
  sim->doors[0].material = SWAT3_MAT_WOOD;

  swat3_weapon_id ben_id = swat3_weapon_find(&sim->weapons, "benelli");
  CHECK(ben_id != SWAT3_NO_WEAPON);
  const struct swat3_weapon *ben = swat3_weapon_get(&sim->weapons, ben_id);

  /* Too far (x = -80 -> 140" > 120"): does not breach */
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ -80.f, 44.f, 0.f },
                        0.f, 0.f, ben, 0, NULL);
  CHECK(sim->doors[0].breached == 0 && sim->doors[0].locked == 1);

  /* Close range (x = 0 -> 60" <= 120"): breaches & unlocks door */
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 0.f, 44.f, 0.f },
                        0.f, 0.f, ben, 0, NULL);
  CHECK(sim->doors[0].breached == 1 && sim->doors[0].locked == 0 &&
        fabsf(sim->doors[0].target_deg - 90.f) < 1.f);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

struct trig_rec { unsigned mask; uint32_t ent; };
static void test_scene_sink(void *ctx, uint32_t entity, unsigned cause)
{
  struct trig_rec *tr = ctx;
  tr->mask |= cause;
  tr->ent = entity;
}

static int test_utilities_and_ui_keys(void)
{
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  CHECK(swat3_ui_key_nav(&ui, NULL, NULL, 60) == SWAT3_ACT_EXT_UTIL_SELECT(0));
  CHECK(swat3_ui_key_nav(&ui, NULL, NULL, 66) == SWAT3_ACT_EXT_UTIL_SELECT(6));
  CHECK(swat3_ui_key_nav(&ui, NULL, NULL, 48) == SWAT3_ACT_EXT_UTIL_NEXT);
  CHECK(swat3_ui_key_nav(&ui, NULL, NULL, 25) == SWAT3_ACT_EXT_UTIL_USE);

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);

  struct swat3_input_state in = {0};

  /* 1. Chemlite throw */
  struct swat3_vec3 throw_origin = sim->player.pos;
  float throw_yaw = sim->player.yaw_rad;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_CHEMLITE) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->thrown[0].active && sim->thrown[0].kind == SWAT3_UTIL_CHEMLITE);
  CHECK(sim->nchemlites == 0);
  CHECK(sim->player.kit.util_counts[SWAT3_UTIL_CHEMLITE] == 5);
  for (int t = 0; t < 24 && sim->thrown[0].active; t++)
    swat3_items_step_world(sim);
  CHECK(!sim->thrown[0].active && sim->nchemlites == 1 && sim->chemlites[0].active);
  CHECK((sim->chemlites[0].pos.x - throw_origin.x) * cosf(throw_yaw) +
        (sim->chemlites[0].pos.z - throw_origin.z) * sinf(throw_yaw) > 0.f);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  /* 2. CS Gas grenade throw (60t fuse) -> 256" cloud, gas_ticks, suppresses AI, surrenders */
  sim->npcs[2].pos = (struct swat3_vec3){ 180.f, 0.f, 0.f };
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].armed = 1;
  sim->npcs[2].morale = 0.55f;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_CSGAS) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  in.actions = 0;
  for (int t = 0; t < 62; t++)
    swat3_sim_step(sim, &in);
  CHECK(sim->ngas_clouds >= 1 && fabsf(sim->gas_clouds[0].radius - 256.f) < 1.f);
  CHECK(sim->npcs[2].inj.gas_ticks > 0);
  int hp_in_gas = sim->player.health;
  sim->npcs[2].state = SWAT3_NPC_ENGAGING;
  sim->npcs[2].fire_cooldown = 0;
  sim->npcs[0].fire_cooldown = 30;
  sim->npcs[1].fire_cooldown = 30;
  for (int t = 0; t < 15; t++)
    swat3_sim_step(sim, &in);
  CHECK(sim->player.health == hp_in_gas); /* coughing suspect suppressed */
  CHECK(sim->npcs[2].state == SWAT3_NPC_SURRENDERING);

  /* 3. Handcuffs direct restraint on surrendering suspect */
  sim->player.pos = (struct swat3_vec3){ 130.f, 0.f, 0.f };
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_HANDCUFFS) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->npcs[2].state == SWAT3_NPC_CUFFED);
  CHECK(sim->player.kit.util_counts[SWAT3_UTIL_HANDCUFFS] == 3);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  /* 4. Semtex refused on Door with spawnflags & 4, Toolkit unlocks locked door (150t) */
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 50.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 50.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].spawnflags = 6u; /* 2=Start locked | 4=Not semtexable */
  sim->doors[0].locked = 1;
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.0f;

  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_SEMTEX) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_NONE);
  CHECK(sim->doors[0].c2_planted == 0);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  /* Clear flag 4, keep flag 2 -> OptiWand peeks across closed door WITHOUT opening it */
  sim->doors[0].spawnflags = 2u;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_OPTIWAND) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.optiwand_active == 1);
  CHECK(fabsf(sim->doors[0].open_deg) < 1e-4f);
  struct swat3_vec3 owp;
  float owy = 0.f;
  CHECK(swat3_items_optiwand_camera(sim, 0, (struct swat3_vec3){ 10.f, 56.f, 0.f },
                                    0.0f, &owp, &owy) == 1);
  CHECK(owp.x > 50.f); /* past closed door plane */

  /* Render HUD with OptiWand PiP and ensure sim is untouched */
  struct swat3_canvas canvas;
  CHECK(swat3_canvas_init(&canvas, 800, 600) == 0);
  uint64_t pre_render_hash = hash_sim(sim);
  swat3_ui_render(&ui, sim, NULL, &canvas, NULL);
  CHECK(hash_sim(sim) == pre_render_hash);
  swat3_canvas_free(&canvas);

  /* Toggle OptiWand off (release USE key edge first) */
  in.actions = 0;
  swat3_sim_step(sim, &in);
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.optiwand_active == 0);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  /* Toolkit 150-tick silent unlock on locked door */
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_TOOLKIT) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_TOOLKIT_DOOR);
  in.actions = 0;
  for (int t = 0; t < 155; t++)
    swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_NONE);
  CHECK(sim->doors[0].locked == 0 && sim->doors[0].breached == 0);

  /* Relock + Semtex 75-tick plant then second USE detonates C2 (preserves cuffed NPC) */
  sim->doors[0].locked = 1;
  sim->npcs[3].pos = (struct swat3_vec3){ 80.f, 0.f, 0.f };
  sim->npcs[3].health = 100;
  sim->npcs[3].state = SWAT3_NPC_CUFFED;
  const uint8_t c2_stock = sim->player.kit.util_counts[SWAT3_UTIL_SEMTEX];
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_SEMTEX) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_SEMTEX);
  in.actions = 0;
  sim->player.yaw_rad = 3.14159265f;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_NONE);
  CHECK(!sim->doors[0].c2_planted && sim->doors[0].locked);
  CHECK(sim->player.kit.util_counts[SWAT3_UTIL_SEMTEX] == c2_stock);

  sim->player.yaw_rad = 0.f;
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_SEMTEX);
  in.actions = 0;
  for (int t = 0; t < 80; t++)
    swat3_sim_step(sim, &in);
  CHECK(sim->doors[0].c2_planted == 1);
  CHECK(sim->player.kit.util_counts[SWAT3_UTIL_SEMTEX] == c2_stock - 1);
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->doors[0].c2_planted == 0 && sim->doors[0].breached == 1 && sim->doors[0].locked == 0);
  CHECK(sim->npcs[3].state == SWAT3_NPC_CUFFED);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  /* Toolkit disarms Trigger_Device at raw entity index 69 (>= 64) & locks out repeat */
  struct trig_rec trec = { 0, 0 };
  sim->scene_sink = test_scene_sink;
  sim->scene_ctx = &trec;
  struct swat3_scn_kv kv[2] = {
    { "classname", "Trigger_Device", 9, 14 },
    { "spawnflags", "32", 10, 2 }
  };
  struct swat3_scn_entity ents[70];
  memset(ents, 0, sizeof ents);
  ents[69].model_idx = 1;
  ents[69].nkv = 2;
  ents[69].kv = kv;
  struct swat3_scn_submodel sub;
  memset(&sub, 0, sizeof sub);
  sub.bmin = (struct swat3_vec3){ 25.f, 30.f, -5.f };
  sub.bmax = (struct swat3_vec3){ 35.f, 45.f,  5.f };
  sim->loaded = 1;
  sim->scn.nentities = 70; sim->scn.entities = ents;
  sim->scn.nsubmodels = 1; sim->scn.submodels = &sub;
  sim->ndoors = 0;

  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_TOOLKIT) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_TOOLKIT_DEVICE);
  in.actions = 0;
  for (int t = 0; t < 155; t++)
    swat3_sim_step(sim, &in);
  CHECK((sim->disarmed_devices & 1ULL) != 0ULL);
  CHECK((trec.mask & 32u) != 0u && trec.ent == 69u);

  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_NONE);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  /* Clear synthetic Trigger_Device SCN pointers before shutdown */
  memset(&sim->scn, 0, sizeof sim->scn);
  sim->loaded = 2;

  /* 5. Flashbang utility deploy clears/stuns */
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].morale = 0.8f;
  sim->npcs[2].stun_sec = 0.f;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_FLASHBANG) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  in.actions = 0;
  for (int t = 0; t < 50; t++)
    swat3_sim_step(sim, &in);
  CHECK(sim->npcs[2].stun_sec > 0.f);

  /* Thrown projectile respects SCN wall & elevated floor (y=64) + AI wall block */
  struct swat3_plane wg_planes[2] = {
    { -1.f, 0.f, 0.f, -50.f }, /* vertical wall at x=50 */
    {  0.f, 1.f, 0.f,  64.f }  /* elevated floor at y=64 */
  };
  struct swat3_vec3 wg_verts[8] = {
    { 50.f, 54.f, -60.f }, { 50.f, 54.f, 60.f }, { 50.f, 180.f, 60.f }, { 50.f, 180.f, -60.f },
    { -40.f, 64.f, -60.f }, { 49.f, 64.f, -60.f }, { 49.f, 64.f, 60.f }, { -40.f, 64.f, 60.f }
  };
  uint32_t wg_idx[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
  struct swat3_scn_poly wg_polys[2];
  memset(wg_polys, 0, sizeof wg_polys);
  wg_polys[0].plane_idx = 0; wg_polys[0].num_verts = 4; wg_polys[0].first_corner = 0; wg_polys[0].alpha = 255;
  snprintf(wg_polys[0].tex_name, sizeof wg_polys[0].tex_name, "brick_wall");
  wg_polys[1].plane_idx = 1; wg_polys[1].num_verts = 4; wg_polys[1].first_corner = 4; wg_polys[1].alpha = 255;
  snprintf(wg_polys[1].tex_name, sizeof wg_polys[1].tex_name, "carpet_flr");
  sim->loaded = 1;
  sim->scn.nplanes = 2; sim->scn.planes = wg_planes;
  sim->scn.nverts = 8; sim->scn.verts = wg_verts;
  sim->scn.ncorners = 8; sim->scn.indices = wg_idx;
  sim->scn.npolys = 2; sim->scn.polys = wg_polys;
  sim->player.pos = (struct swat3_vec3){ 10.f, 64.f, 0.f };
  sim->player.yaw_rad = 0.0f;
  sim->player.health = 100;
  sim->player.kit.util_counts[SWAT3_UTIL_FLASHBANG] = 2;
  sim->npcs[2].pos = (struct swat3_vec3){ 120.f, 64.f, 0.f };
  sim->npcs[2].state = SWAT3_NPC_ENGAGING;
  sim->npcs[2].armed = 1;
  sim->npcs[2].stun_sec = 0.f;
  sim->npcs[2].fire_cooldown = 0;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_FLASHBANG) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  in.actions = 0;
  for (int t = 0; t < 12; t++) {
    swat3_sim_step(sim, &in);
    for (size_t k = 0; k < SWAT3_MAX_THROWN; k++) {
      if (sim->thrown[k].active) {
        CHECK(sim->thrown[k].pos.x <= 50.5f);
        CHECK(sim->thrown[k].pos.y >= 64.0f);
      }
    }
  }
  CHECK(sim->player.health == 100); /* blocked behind SCN wall */

  /* Flashbang occluded behind SCN brick wall & separated vertically does not stun/blind */
  sim->flash_blind = 0.f;
  sim->npcs[2].stun_sec = 0.f;
  sim->player.pos = (struct swat3_vec3){ 90.f, 64.f, 0.f };
  swat3_items_detonate_flashbang(sim, (struct swat3_vec3){ 10.f, 64.f, 0.f });
  CHECK(sim->flash_blind == 0.f && sim->npcs[2].stun_sec == 0.f);

  memset(&sim->scn, 0, sizeof sim->scn);
  sim->loaded = 2;
  sim->player.pos = (struct swat3_vec3){ 20.f, 120.f, 0.f };
  sim->npcs[2].pos = (struct swat3_vec3){ 20.f, 120.f, 0.f };
  swat3_items_detonate_flashbang(sim, (struct swat3_vec3){ 10.f, 0.f, 0.f });
  CHECK(sim->flash_blind == 0.f && sim->npcs[2].stun_sec == 0.f);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_assist_invariance_and_snapshot(void)
{
  struct swat3_sim *sa = calloc(1, sizeof *sa);
  struct swat3_sim *sb = calloc(1, sizeof *sb);
  struct swat3_sim_snapshot *snap_a = calloc(1, sizeof *snap_a);
  struct swat3_sim_snapshot *snap_b = calloc(1, sizeof *snap_b);
  CHECK(sa && sb && snap_a && snap_b);
  CHECK(swat3_sim_init(sa, NULL) == 0 && swat3_sim_load_mission(sa, "synthetic") == 0);
  CHECK(swat3_sim_init(sb, NULL) == 0 && swat3_sim_load_mission(sb, "synthetic") == 0);

  struct swat3_settings cfg;
  swat3_settings_defaults(&cfg);

  /* Aim assist OFF run */
  cfg.aim_assist = SWAT3_AIM_ASSIST_OFF;
  swat3_input_init(&cfg);
  struct swat3_input_state in = {0};
  in.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE) |
               SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_CHEMLITE) |
               SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sa, &in);
  swat3_input_shutdown();

  /* Aim assist ON run with non-zero target offset: ballistics depend strictly on pose + rng_state */
  cfg.aim_assist = SWAT3_AIM_ASSIST_ON;
  swat3_input_init(&cfg);
  float fake_hint[2] = { 0.45f, -0.35f };
  swat3_input_set_assist_target(fake_hint);
  swat3_sim_step(sb, &in);
  swat3_input_shutdown();

  CHECK(hash_sim(sa) == hash_sim(sb));
  CHECK(sa->rng_state == sb->rng_state);
  CHECK(sa->npcs[2].health == sb->npcs[2].health);

  /* Bitwise snapshot export -> import -> export roundtrip + full catalog signature check */
  swat3_sim_export_snapshot(sa, snap_a);
  uint64_t saved_bsig = sb->ballistics.signature;
  sb->ballistics.signature ^= 1ULL;
  CHECK(swat3_sim_import_snapshot(sb, snap_a) == -1);
  sb->ballistics.signature = saved_bsig;
  uint64_t saved_isig = sb->items.signature;
  sb->items.signature ^= 1ULL;
  CHECK(swat3_sim_import_snapshot(sb, snap_a) == -1);
  sb->items.signature = saved_isig;
  CHECK(swat3_sim_import_snapshot(sb, snap_a) == 0);
  swat3_sim_export_snapshot(sb, snap_b);
  CHECK(memcmp(snap_a, snap_b, sizeof *snap_a) == 0);

  free(snap_a);
  free(snap_b);
  swat3_sim_shutdown(sa);
  swat3_sim_shutdown(sb);
  free(sa);
  free(sb);
  return 0;
}

struct trig_ready_rec {
  int ready;
  unsigned mask;
  uint32_t ent;
};

static int test_scene_ready_cb(void *ctx, uint32_t entity, unsigned cause, uint64_t tick)
{
  (void)entity;
  (void)cause;
  (void)tick;
  const struct trig_ready_rec *r = ctx;
  return r->ready != 0;
}

static void test_sound_kind_cb(void *ctx, enum swat3_sa_event_kind kind,
                               struct swat3_vec3 pos, int weapon, const char *radio)
{
  (void)pos;
  (void)weapon;
  (void)radio;
  unsigned *seen_mask = ctx;
  if ((unsigned)kind < 32u)
    *seen_mask |= (1u << (unsigned)kind);
}

static void test_scene_ready_sink(void *ctx, uint32_t entity, unsigned cause)
{
  struct trig_ready_rec *r = ctx;
  r->mask |= cause;
  r->ent = entity;
}

static int test_items_review_regressions(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);

  struct swat3_input_state in = {0};

  /* 1. Malformed floor polygons (OOB first_corner / vert index) must be skipped safely */
  struct swat3_plane floor_pl = { 0.f, 1.f, 0.f, 0.f };
  struct swat3_vec3 fverts[4] = {
    { -50.f, 0.f, -50.f }, { 50.f, 0.f, -50.f },
    {  50.f, 0.f,  50.f }, { -50.f, 0.f,  50.f }
  };
  uint32_t fidx[4] = { 0u, 999u, 2u, 3u }; /* OOB vert index 999 */
  struct swat3_scn_poly fpolys[2];
  memset(fpolys, 0, sizeof fpolys);
  fpolys[0].plane_idx = 0; fpolys[0].first_corner = 3; fpolys[0].num_verts = 4; /* OOB corner range */
  fpolys[1].plane_idx = 0; fpolys[1].first_corner = 0; fpolys[1].num_verts = 4; /* OOB vert idx */
  sim->loaded = 1;
  sim->scn.nplanes = 1; sim->scn.planes = &floor_pl;
  sim->scn.nverts  = 4; sim->scn.verts  = fverts;
  sim->scn.ncorners = 4; sim->scn.indices = fidx;
  sim->scn.npolys  = 2; sim->scn.polys  = fpolys;

  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_FLASHBANG) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->nthrown >= 1 && sim->thrown[0].active == 1);
  in.actions = 0;
  for (int t = 0; t < 20; t++)
    swat3_sim_step(sim, &in);
  memset(&sim->scn, 0, sizeof sim->scn);
  sim->loaded = 2;

  /* 2. Thrown spawn and Handcuffs blocked by close wall at x = 18 */
  struct swat3_plane wall_pl = { -1.f, 0.f, 0.f, -18.f };
  struct swat3_vec3 wverts[4] = {
    { 18.f,   0.f, -50.f }, { 18.f,   0.f, 50.f },
    { 18.f, 120.f,  50.f }, { 18.f, 120.f, -50.f }
  };
  uint32_t widx[4] = { 0u, 1u, 2u, 3u };
  struct swat3_scn_poly wpoly;
  memset(&wpoly, 0, sizeof wpoly);
  snprintf(wpoly.tex_name, sizeof wpoly.tex_name, "steel_wall");
  wpoly.plane_idx = 0; wpoly.first_corner = 0; wpoly.num_verts = 4;
  sim->loaded = 1;
  sim->scn.nplanes = 1; sim->scn.planes = &wall_pl;
  sim->scn.nverts  = 4; sim->scn.verts  = wverts;
  sim->scn.ncorners = 4; sim->scn.indices = widx;
  sim->scn.npolys  = 1; sim->scn.polys  = &wpoly;

  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;
  sim->player.pitch_rad = 0.f;
  sim->player.kit.util_counts[SWAT3_UTIL_CSGAS] = 2;
  memset(sim->thrown, 0, sizeof sim->thrown);
  sim->nthrown = 0;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_CSGAS) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->nthrown == 1 && sim->thrown[0].active == 1);
  CHECK(sim->thrown[0].pos.x < 18.f); /* not spawned on far side of wall */
  in.actions = 0;
  swat3_sim_step(sim, &in);

  sim->npcs[2].active = 1;
  sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[2].state = SWAT3_NPC_SURRENDERING;
  sim->npcs[2].pos = (struct swat3_vec3){ 40.f, 0.f, 0.f }; /* 30" away, behind x=18 wall */
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_HANDCUFFS) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->npcs[2].state == SWAT3_NPC_SURRENDERING);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  /* Remove wall, check |dy| = 120 > 72 refuses handcuffs, dy = 0 cuffs */
  memset(&sim->scn, 0, sizeof sim->scn);
  sim->loaded = 2;
  sim->npcs[2].pos = (struct swat3_vec3){ 30.f, 120.f, 0.f };
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->npcs[2].state == SWAT3_NPC_SURRENDERING);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  sim->npcs[2].pos = (struct swat3_vec3){ 30.f, 0.f, 0.f };
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->npcs[2].state == SWAT3_NPC_CUFFED);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  /* 3. scene_ready returning 0 must leave disarmed_devices clear and allow retry */
  struct trig_ready_rec rrec = { 0, 0u, 0u };
  sim->scene_sink = test_scene_ready_sink;
  sim->scene_ready = test_scene_ready_cb;
  sim->scene_ctx = &rrec;

  struct swat3_scn_kv kv[2] = {
    { "classname", "Trigger_Device", 9, 14 },
    { "spawnflags", "32", 10, 2 }
  };
  struct swat3_scn_entity ent;
  memset(&ent, 0, sizeof ent);
  ent.model_idx = 1; ent.nkv = 2; ent.kv = kv;
  struct swat3_scn_submodel sub;
  memset(&sub, 0, sizeof sub);
  sub.bmin = (struct swat3_vec3){ 25.f, 30.f, -5.f };
  sub.bmax = (struct swat3_vec3){ 35.f, 45.f,  5.f };
  sim->loaded = 1;
  sim->scn.nentities = 1; sim->scn.entities = &ent;
  sim->scn.nsubmodels = 1; sim->scn.submodels = &sub;
  sim->ndoors = 0;
  sim->disarmed_devices = 0ULL;
  sim->device_objective_mask = 1;
  sim->device_objective_required = 1;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].role != SWAT3_ROLE_OFFICER)
      sim->npcs[i].state = SWAT3_NPC_CUFFED;
  }

  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_TOOLKIT) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_TOOLKIT_DEVICE);
  in.actions = 0;
  for (int t = 0; t < 155; t++)
    swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_NONE);
  CHECK(!sim->score.mission_complete);
  CHECK(sim->disarmed_devices == 0ULL && rrec.mask == 0u);

  rrec.ready = 1;
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_TOOLKIT_DEVICE);
  in.actions = 0;
  for (int t = 0; t < 155; t++)
    swat3_sim_step(sim, &in);
  CHECK((sim->disarmed_devices & 1ULL) != 0ULL && (rrec.mask & 32u) != 0u);
  CHECK(sim->score.mission_complete);
  sim->device_objective_mask = 0;
  sim->device_objective_required = 0;

  memset(&sim->scn, 0, sizeof sim->scn);
  sim->loaded = 2;
  sim->scene_sink = NULL;
  sim->scene_ready = NULL;
  sim->scene_ctx = NULL;

  /* 4. Negative and oversized c2_apply_time / toolkit_time clamp safely without wrap */
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 40.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 40.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].spawnflags = 2u;
  sim->doors[0].locked = 1;

  sim->ballistics.cfg.c2_apply_time = -5.0f;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_SEMTEX) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_SEMTEX);
  CHECK(sim->player.kit.channel_ticks == 75u);
  in.actions = 0;
  sim->player.kit.channel_kind = SWAT3_CHAN_NONE;
  sim->player.kit.channel_ticks = 0u;
  swat3_sim_step(sim, &in);

  sim->ballistics.cfg.toolkit_time = 99999.0f;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_TOOLKIT) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_TOOLKIT_DOOR);
  CHECK(sim->player.kit.channel_ticks == 1800u);
  in.actions = 0;
  sim->player.kit.channel_kind = SWAT3_CHAN_NONE;
  sim->player.kit.channel_ticks = 0u;
  swat3_sim_step(sim, &in);

  sim->ndoors = 0;
  memset(sim->thrown, 0, sizeof sim->thrown);
  sim->nthrown = 0;
  sim->ballistics.cfg.flashbang_delay_ms = 9999999.0f;
  sim->player.kit.util_counts[SWAT3_UTIL_FLASHBANG] = 3;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_FLASHBANG) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->nthrown == 1 && sim->thrown[0].active == 1);
  CHECK(sim->thrown[0].fuse_ticks >= 1798u && sim->thrown[0].fuse_ticks <= 1800u);

  /* 5. Buckshot hits charge RoE penalty at most once (25 pts) per trigger pull */
  memset(sim->thrown, 0, sizeof sim->thrown);
  sim->nthrown = 0;
  sim->npcs[2].active = 1;
  sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[2].state = SWAT3_NPC_SURRENDERING;
  sim->npcs[2].health = 100;
  sim->npcs[2].pos = (struct swat3_vec3){ 40.f, 0.f, 0.f };
  sim->score.roe_penalties = 0;
  swat3_weapon_id ben_id = swat3_weapon_find(&sim->weapons, "benelli");
  CHECK(ben_id != SWAT3_NO_WEAPON);
  const struct swat3_weapon *ben = swat3_weapon_get(&sim->weapons, ben_id);
  CHECK(ben != NULL);
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 10.f, 32.f, 0.f },
                        0.f, 0.f, ben, 0, NULL);
  CHECK(sim->score.roe_penalties == 25);

  /* 6. resolve_weapon_ammo must never fall back onto _throw_* launcher ammo */
  struct swat3_ballistics_catalog saved_b = sim->ballistics;
  struct swat3_ammo_def bullet_sample = sim->ballistics.ammo[0];
  snprintf(bullet_sample.key, sizeof bullet_sample.key, "alt_rifle_ball");
  memset(&sim->ballistics.ammo[0], 0, sizeof sim->ballistics.ammo[0]);
  snprintf(sim->ballistics.ammo[0].key, sizeof sim->ballistics.ammo[0].key, "_throw_40cs");
  sim->ballistics.nammo = 1;
  sim->ngas_clouds = 0;
  memset(sim->gas_clouds, 0, sizeof sim->gas_clouds);
  const struct swat3_weapon *m4 = swat3_weapon_get(&sim->weapons, sim->weapons.primary);
  CHECK(m4 != NULL);
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 10.f, 48.f, 0.f },
                        0.f, 0.f, m4, 0, NULL);
  CHECK(sim->ngas_clouds == 0);
  sim->ballistics.ammo[1] = bullet_sample;
  sim->ballistics.nammo = 2;
  sim->npcs[2].state = SWAT3_NPC_ENGAGING;
  sim->npcs[2].health = 100;
  int pre_hp = sim->npcs[2].health;
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 10.f, 48.f, 0.f },
                        0.f, 0.f, m4, 0, NULL);
  CHECK(sim->ngas_clouds == 0 && sim->npcs[2].health < pre_hp);
  sim->ballistics = saved_b;

  /* 7. C2/Toolkit cannot target or detonate doors through solid walls */
  in.actions = 0;
  swat3_sim_step(sim, &in);
  sim->loaded = 1;
  sim->scn.nplanes = 1; sim->scn.planes = &wall_pl;
  sim->scn.nverts  = 4; sim->scn.verts  = wverts;
  sim->scn.ncorners = 4; sim->scn.indices = widx;
  sim->scn.npolys  = 1; sim->scn.polys  = &wpoly;
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 45.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 45.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].spawnflags = 2u;
  sim->doors[0].locked = 1;
  sim->doors[0].c2_planted = 1;
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;

  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_TOOLKIT) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_NONE);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_SEMTEX) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->doors[0].c2_planted == 1 && sim->player.kit.channel_kind == SWAT3_CHAN_NONE);
  in.actions = 0;
  swat3_sim_step(sim, &in);
  memset(&sim->scn, 0, sizeof sim->scn);
  sim->loaded = 2;

  /* 8. Thrown projectile bounces across full closed door panel (near latch z=+18) */
  sim->doors[0].c2_planted = 0;
  sim->doors[0].open_deg = 0.f;
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 18.f };
  sim->player.yaw_rad = 0.f;
  sim->player.pitch_rad = 0.f;
  memset(sim->thrown, 0, sizeof sim->thrown);
  sim->nthrown = 0;
  sim->ballistics.cfg.gas_delay_ms = 2000.f;
  sim->player.kit.util_counts[SWAT3_UTIL_CSGAS] = 2;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_CSGAS) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  in.actions = 0;
  for (int t = 0; t < 4; t++)
    swat3_sim_step(sim, &in);
  CHECK(sim->nthrown == 1 && sim->thrown[0].active == 1 && sim->thrown[0].pos.x < 45.f);

  /* 9. HUD progress bar scales by configured toolkit_time (10.0s -> 50% at 150 ticks) */
  struct swat3_canvas hud_cv;
  CHECK(swat3_canvas_init(&hud_cv, 800, 600) == 0);
  struct swat3_ui hud_ui;
  swat3_ui_init(&hud_ui);
  hud_ui.screen = SWAT3_UI_IN_GAME;
  sim->ballistics.cfg.toolkit_time = 10.0f;
  sim->player.kit.channel_kind = SWAT3_CHAN_TOOLKIT_DOOR;
  sim->player.kit.channel_ticks = 150u;
  swat3_ui_render(&hud_ui, sim, NULL, &hud_cv, NULL);
  CHECK(hud_cv.fb[530u * 800u + 361u] == 0x56f278ffu);
  CHECK(hud_cv.fb[530u * 800u + 442u] != 0x56f278ffu);
  swat3_canvas_free(&hud_cv);

  /* 10. Co-op SWAT officer hitting Lead or Hostage incurs RoE penalty */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  int id_hp = swat3_ballistics_find_ammo(&sim->ballistics, "9mmHP");
  CHECK(id_hp >= 0);
  sim->score.roe_penalties = 0;
  sim->player.health = 100;
  sim->npcs[3].health = 100;
  swat3_ballistics_apply_hit(sim, 0, -1, id_hp, SWAT3_ZONE_CHEST, 80.f, 1.f,
                             (struct swat3_vec3){0.f, 44.f, 0.f},
                             (struct swat3_vec3){1.f, 0.f, 0.f});
  CHECK(sim->score.roe_penalties == 25);
  swat3_ballistics_apply_hit(sim, 0, 3, id_hp, SWAT3_ZONE_CHEST, 80.f, 1.f,
                             (struct swat3_vec3){180.f, 44.f, 40.f},
                             (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->score.roe_penalties == 50);

  /* 11. Firearm fallback skips AmmoDefs-only m79 (has_body=0) entry */
  saved_b = sim->ballistics;
  memset(&sim->ballistics.ammo[0], 0, sizeof sim->ballistics.ammo[0]);
  snprintf(sim->ballistics.ammo[0].key, sizeof sim->ballistics.ammo[0].key, "m79");
  snprintf(sim->ballistics.ammo[0].name_key, sizeof sim->ballistics.ammo[0].name_key,
           "40mm Flashbang");
  sim->ballistics.ammo[0].has_body = 0;
  sim->ballistics.nammo = 1;
  sim->npcs[2].active = 1;
  sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].health = 100;
  sim->npcs[2].pos = (struct swat3_vec3){ 40.f, 0.f, 0.f };
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 10.f, 48.f, 0.f },
                        0.f, 0.f, m4, 0, NULL);
  CHECK(sim->npcs[2].health == 100);
  sim->ballistics.ammo[1] = bullet_sample;
  sim->ballistics.nammo = 2;
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 10.f, 48.f, 0.f },
                        0.f, 0.f, m4, 0, NULL);
  CHECK(sim->npcs[2].health < 100);
  sim->ballistics = saved_b;

  /* 12. OptiWand open-space fallback clamps before obstructing solid SCN wall */
  sim->loaded = 1;
  sim->scn.nplanes = 1; sim->scn.planes = &wall_pl;
  sim->scn.nverts  = 4; sim->scn.verts  = wverts;
  sim->scn.ncorners = 4; sim->scn.indices = widx;
  sim->scn.npolys  = 1; sim->scn.polys  = &wpoly;
  sim->ndoors = 0;
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  sim->player.kit.optiwand_active = 1;
  struct swat3_vec3 owp = {0};
  float owy = 0.f;
  CHECK(swat3_items_optiwand_camera(sim, 0, (struct swat3_vec3){ 10.f, 56.f, 0.f },
                                    0.0f, &owp, &owy) == 1);
  CHECK(owp.x < 18.f);

  /* Cross the old 14-unit probe threshold while approaching the wall. */
  float previous_x = 0.f;
  for (int i = 0; i < 2; i++) {
    float x = 3.75f + 0.5f * (float)i;
    sim->player.pos.x = x;
    CHECK(swat3_items_optiwand_camera(sim, 0, (struct swat3_vec3){ x, 56.f, 0.f },
                                      0.f, &owp, &owy) == 1);
    CHECK(owp.x > 17.5f && owp.x < 18.f);
    if (i > 0) CHECK(fabsf(owp.x - previous_x) < 0.2f);
    previous_x = owp.x;
  }
  sim->player.pos.x = 10.f;

  /* 13. Sloped floor evaluates plane equation y(x,z) instead of vertex average */
  struct swat3_plane slope_pl = { -0.4472136f, 0.8944272f, 0.0f, 0.0f };
  struct swat3_vec3 sverts[4] = {
    {   0.f,  0.f, -50.f }, { 100.f, 50.f, -50.f },
    { 100.f, 50.f,  50.f }, {   0.f,  0.f,  50.f }
  };
  uint32_t sidx[4] = { 0u, 1u, 2u, 3u };
  struct swat3_scn_poly spoly;
  memset(&spoly, 0, sizeof spoly);
  spoly.plane_idx = 0; spoly.first_corner = 0; spoly.num_verts = 4;
  sim->scn.nplanes = 1; sim->scn.planes = &slope_pl;
  sim->scn.nverts  = 4; sim->scn.verts  = sverts;
  sim->scn.ncorners = 4; sim->scn.indices = sidx;
  sim->scn.npolys  = 1; sim->scn.polys  = &spoly;
  memset(sim->thrown, 0, sizeof sim->thrown);
  sim->thrown[0].active = 1;
  sim->thrown[0].kind = SWAT3_UTIL_FLASHBANG;
  sim->thrown[0].pos = (struct swat3_vec3){ 40.f, 23.0f, 0.f };
  sim->thrown[0].vel = (struct swat3_vec3){ 0.f, -2.0f, 0.f };
  sim->thrown[0].fuse_ticks = 10;
  sim->nthrown = 1;
  swat3_items_step_world(sim);
  CHECK(fabsf(sim->thrown[0].pos.y - 22.0f) < 1.0f);
  memset(&sim->scn, 0, sizeof sim->scn);
  sim->loaded = 2;

  /* 14. C2 detonation emits SWAT3_SA_BREACH_C2 acoustic event */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  unsigned sound_mask = 0u;
  sim->sound_sink = test_sound_kind_cb;
  sim->sound_ctx = &sound_mask;
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 50.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 50.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].c2_planted = 1;
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].pos = (struct swat3_vec3){ 350.f, 0.f, 0.f };
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_SEMTEX) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->doors[0].breached == 1 &&
        (sim->npcs[2].state == SWAT3_NPC_ALERTED || sim->npcs[2].state == SWAT3_NPC_ENGAGING));
  CHECK((sound_mask & (1u << SWAT3_SA_BREACH_C2)) != 0u);
  CHECK((sound_mask & (1u << SWAT3_SA_FLASHBANG)) == 0u);

  /* 15. AmmoDefs name_key-only mod diff changes ballistics.signature */
  {
    char sroot[256], sp1[280], sp2[300], sp3[320], sf_ammo[360];
    snprintf(sroot, sizeof sroot, "%s/swat3-sig-%ld", get_tmp_root(), (long)getpid());
    snprintf(sp1, sizeof sp1, "%s/swatdata", sroot);
    snprintf(sp2, sizeof sp2, "%s/data", sp1);
    snprintf(sp3, sizeof sp3, "%s/global", sp2);
    snprintf(sf_ammo, sizeof sf_ammo, "%s/ammodefs.dat", sp3);
    CHECK(ensure_dir(sroot) == 0 && ensure_dir(sp1) == 0 &&
          ensure_dir(sp2) == 0 && ensure_dir(sp3) == 0);
    const char *a1 = "AmmoDefs {\n50cal\t1.5\t100\t0\t0\t0\t2800\t180\tNameOne\n}\n";
    const char *a2 = "AmmoDefs {\n50cal\t1.5\t100\t0\t0\t0\t2800\t180\tNameTwo\n}\n";
    CHECK(write_text_file(sf_ammo, a1) == 0);
    struct swat3_vfs *sv1 = swat3_vfs_create();
    struct swat3_ballistics_catalog c1, c2;
    CHECK(sv1 && swat3_vfs_mount_dir(sv1, sroot) == 0 && swat3_ballistics_load(&c1, sv1) == 0);
    swat3_vfs_destroy(sv1);
    CHECK(write_text_file(sf_ammo, a2) == 0);
    struct swat3_vfs *sv2 = swat3_vfs_create();
    CHECK(sv2 && swat3_vfs_mount_dir(sv2, sroot) == 0 && swat3_ballistics_load(&c2, sv2) == 0);
    swat3_vfs_destroy(sv2);
    CHECK(c1.signature != c2.signature);
    unlink(sf_ammo);
    rmdir(sp3); rmdir(sp2); rmdir(sp1); rmdir(sroot);
  }

  /* 16. Muzzle 1" from steel_wall at x=50 is blocked instead of punching through */
  {
    struct swat3_plane wall50_pl = { -1.f, 0.f, 0.f, -50.f };
    struct swat3_vec3 wverts50[4] = {
      { 50.f,   0.f, -50.f }, { 50.f,   0.f, 50.f },
      { 50.f, 120.f,  50.f }, { 50.f, 120.f, -50.f }
    };
    struct swat3_scn_poly wpoly50;
    memset(&wpoly50, 0, sizeof wpoly50);
    snprintf(wpoly50.tex_name, sizeof wpoly50.tex_name, "steel_wall");
    wpoly50.plane_idx = 0; wpoly50.first_corner = 0; wpoly50.num_verts = 4;
    sim->loaded = 1;
    sim->scn.nplanes = 1; sim->scn.planes = &wall50_pl;
    sim->scn.nverts  = 4; sim->scn.verts  = wverts50;
    sim->scn.ncorners = 4; sim->scn.indices = widx;
    sim->scn.npolys  = 1; sim->scn.polys  = &wpoly50;
    sim->ndoors = 0;
    sim->npcs[2].active = 1;
    sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
    sim->npcs[2].state = SWAT3_NPC_IDLE;
    sim->npcs[2].health = 100;
    sim->npcs[2].pos = (struct swat3_vec3){ 70.f, 0.f, 0.f };
    float fbd = 0.f;
    swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 49.f, 48.f, 0.f },
                          0.f, 0.f, m4, 0, &fbd);
    CHECK(fbd < 2.0f && sim->npcs[2].health == 100);
    memset(&sim->scn, 0, sizeof sim->scn);
    sim->loaded = 2;
  }

  /* 17. Flashbang LOS checks swung 90-deg door leaf at z=-24 vs open doorway z=0 */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 50.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 50.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].open_deg = 90.f; /* rotated leaf lies from (50,0,-24) to (2,0,-24) */
  sim->npcs[2].active = 1;
  sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].stun_sec = 0.f;
  sim->npcs[2].pos = (struct swat3_vec3){ 25.f, 0.f, -14.f };
  swat3_items_detonate_flashbang(sim, (struct swat3_vec3){ 25.f, 0.f, -34.f });
  CHECK(sim->npcs[2].stun_sec == 0.f);
  sim->npcs[2].pos = (struct swat3_vec3){ 75.f, 0.f, 0.f };
  swat3_items_detonate_flashbang(sim, (struct swat3_vec3){ 25.f, 0.f, 0.f });
  CHECK(sim->npcs[2].stun_sec > 0.f);

  /* 18. util_counts[HANDCUFFS] == 0 leaves surrendering NPC uncuffed */
  sim->ndoors = 0;
  sim->npcs[2].state = SWAT3_NPC_SURRENDERING;
  sim->npcs[2].stun_sec = 0.f;
  sim->npcs[2].pos = (struct swat3_vec3){ 25.f, 0.f, 0.f };
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;
  sim->player.kit.util_counts[SWAT3_UTIL_HANDCUFFS] = 0;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_HANDCUFFS) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->npcs[2].state == SWAT3_NPC_SURRENDERING);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  /* 19. BANG_CLEAR respects locked doors and spends officer flashbangs on unlocked doors */
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 50.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 50.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].locked = 1;
  sim->npcs[0].active = 1;
  sim->npcs[0].role = SWAT3_ROLE_OFFICER;
  sim->npcs[0].state = SWAT3_NPC_IDLE;
  sim->npcs[0].pos = (struct swat3_vec3){ 20.f, 0.f, -24.f };
  sim->npcs[0].kit.flashbangs = 2;
  sim->npcs[0].kit.util_counts[SWAT3_UTIL_FLASHBANG] = 2;
  swat3_sim_issue_command(sim, SWAT3_CMD_BANG_CLEAR);
  in.actions = 0;
  swat3_sim_step(sim, &in);
  CHECK(sim->doors[0].locked == 1 && sim->doors[0].target_deg == 0.f);
  CHECK(sim->npcs[0].kit.flashbangs == 2);
  sim->doors[0].locked = 0;
  sim->npcs[2].active = 1;
  sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].stun_sec = 0.f;
  sim->npcs[2].pos = (struct swat3_vec3){ 85.f, 0.f, 0.f };
  swat3_sim_step(sim, &in);
  CHECK(sim->doors[0].target_deg > 0.f && sim->npcs[0].kit.flashbangs == 2);
  for (int t = 0; t < 12; t++)
    swat3_sim_step(sim, &in);
  CHECK(sim->doors[0].open_deg >= 60.f && sim->npcs[0].kit.flashbangs == 1 &&
        sim->npcs[0].kit.util_counts[SWAT3_UTIL_FLASHBANG] == 1 &&
        sim->npcs[2].stun_sec > 0.f);

  /* 20. Penetrating glass at x=50 followed closely by steel_wall at x=52 blocks actor at x=70 */
  {
    struct swat3_plane pls[2] = {
      { -1.f, 0.f, 0.f, -50.f },
      { -1.f, 0.f, 0.f, -52.f }
    };
    struct swat3_vec3 vs[8] = {
      { 50.f,   0.f, -50.f }, { 50.f,   0.f, 50.f }, { 50.f, 120.f, 50.f }, { 50.f, 120.f, -50.f },
      { 52.f,   0.f, -50.f }, { 52.f,   0.f, 50.f }, { 52.f, 120.f, 50.f }, { 52.f, 120.f, -50.f }
    };
    uint32_t idx2[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u };
    struct swat3_scn_poly polys2[2];
    memset(polys2, 0, sizeof polys2);
    snprintf(polys2[0].tex_name, sizeof polys2[0].tex_name, "glass_win");
    polys2[0].plane_idx = 0; polys2[0].first_corner = 0; polys2[0].num_verts = 4;
    snprintf(polys2[1].tex_name, sizeof polys2[1].tex_name, "steel_wall");
    polys2[1].plane_idx = 1; polys2[1].first_corner = 4; polys2[1].num_verts = 4;
    sim->loaded = 1;
    sim->scn.nplanes = 2; sim->scn.planes = pls;
    sim->scn.nverts  = 8; sim->scn.verts  = vs;
    sim->scn.ncorners = 8; sim->scn.indices = idx2;
    sim->scn.npolys  = 2; sim->scn.polys  = polys2;
    sim->ndoors = 0;
    sim->npcs[2].active = 1;
    sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
    sim->npcs[2].state = SWAT3_NPC_IDLE;
    sim->npcs[2].health = 100;
    sim->npcs[2].pos = (struct swat3_vec3){ 70.f, 0.f, 0.f };
    swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 10.f, 48.f, 0.f },
                          0.f, 0.f, m4, 0, NULL);
    CHECK(sim->npcs[2].health == 100);
    memset(&sim->scn, 0, sizeof sim->scn);
    sim->loaded = 2;
  }

  /* 21. Mod-only modammodefs.dat preserves stock defaults and backfills AmmoDefs-only rows */
  {
    char mroot[256], mp1[280], mp2[300], mp3[320], mf[360];
    snprintf(mroot, sizeof mroot, "%s/swat3-modonly-%ld", get_tmp_root(), (long)getpid());
    snprintf(mp1, sizeof mp1, "%s/swatdata", mroot);
    snprintf(mp2, sizeof mp2, "%s/data", mp1);
    snprintf(mp3, sizeof mp3, "%s/global", mp2);
    snprintf(mf, sizeof mf, "%s/modammodefs.dat", mp3);
    CHECK(ensure_dir(mroot) == 0 && ensure_dir(mp1) == 0 &&
          ensure_dir(mp2) == 0 && ensure_dir(mp3) == 0);
    const char *mtxt =
      "AmmoDefs {\n"
      "50cal\t1.5\t100\t0\t0\t0\t2800\t180\t.50 caliber\n"
      "9mmHP\t1.5\t15\t0\t0\t0\t1100\t140\t9mm HP Mod\n"
      "}\n";
    CHECK(write_text_file(mf, mtxt) == 0);
    struct swat3_vfs *mv = swat3_vfs_create();
    struct swat3_ballistics_catalog mc;
    CHECK(mv && swat3_vfs_mount_dir(mv, mroot) == 0 && swat3_ballistics_load(&mc, mv) == 0);
    swat3_vfs_destroy(mv);
    int id_223 = swat3_ballistics_find_ammo(&mc, "223");
    int id_ltl = swat3_ballistics_find_ammo(&mc, "LTL");
    int id_mhp = swat3_ballistics_find_ammo(&mc, "9mmHP");
    CHECK(id_223 >= 0 && id_ltl >= 0 && id_mhp >= 0);
    CHECK(mc.ammo[id_mhp].ap_pct == 15 && mc.ammo[id_mhp].has_body == 1 &&
          mc.ammo[id_mhp].body[SWAT3_ZONE_CHEST].health_pct > 0);
    unlink(mf);
    rmdir(mp3); rmdir(mp2); rmdir(mp1); rmdir(mroot);
  }

  /* 22. Lethal ammo hitting zero-damage cell avoids less-lethal stun & enforces deadly-force RoE */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->score.roe_penalties = 0;
  sim->npcs[3].active = 1;
  sim->npcs[3].role = SWAT3_ROLE_HOSTAGE;
  sim->npcs[3].state = SWAT3_NPC_IDLE;
  sim->npcs[3].stun_sec = 0.f;
  uint16_t saved_foot_hp = sim->ballistics.ammo[id_hp].body[SWAT3_ZONE_L_FOOT].health_pct;
  sim->ballistics.ammo[id_hp].body[SWAT3_ZONE_L_FOOT].health_pct = 0;
  swat3_ballistics_apply_hit(sim, -1, 3, id_hp, SWAT3_ZONE_L_FOOT, 80.f, 1.f,
                             (struct swat3_vec3){ 180.f, 2.f, 40.f },
                             (struct swat3_vec3){ -1.f, 0.f, 0.f });
  sim->ballistics.ammo[id_hp].body[SWAT3_ZONE_L_FOOT].health_pct = saved_foot_hp;
  CHECK(sim->score.roe_penalties == 25 && sim->npcs[3].stun_sec == 0.f);

  /* 23. Flashbang rising toward ceiling y=100 under upper floor y=108 bounces down */
  {
    struct swat3_plane cpls[2] = {
      { 0.f, -1.f, 0.f, -100.f },
      { 0.f,  1.f, 0.f,  108.f }
    };
    struct swat3_vec3 cvs[8] = {
      { -50.f, 100.f, -50.f }, { 100.f, 100.f, -50.f }, { 100.f, 100.f, 50.f }, { -50.f, 100.f, 50.f },
      { -50.f, 108.f, -50.f }, { 100.f, 108.f, -50.f }, { 100.f, 108.f, 50.f }, { -50.f, 108.f, 50.f }
    };
    uint32_t cidx[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u };
    struct swat3_scn_poly cpolys[2];
    memset(cpolys, 0, sizeof cpolys);
    cpolys[0].plane_idx = 0; cpolys[0].first_corner = 0; cpolys[0].num_verts = 4;
    cpolys[1].plane_idx = 1; cpolys[1].first_corner = 4; cpolys[1].num_verts = 4;
    sim->loaded = 1;
    sim->scn.nplanes = 2; sim->scn.planes = cpls;
    sim->scn.nverts  = 8; sim->scn.verts  = cvs;
    sim->scn.ncorners = 8; sim->scn.indices = cidx;
    sim->scn.npolys  = 2; sim->scn.polys  = cpolys;
    sim->ndoors = 0;
    sim->npcs[2].active = 1;
    sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
    sim->npcs[2].state = SWAT3_NPC_IDLE;
    sim->npcs[2].stun_sec = 0.f;
    sim->npcs[2].pos = (struct swat3_vec3){ 40.f, 108.f, 0.f };
    memset(sim->thrown, 0, sizeof sim->thrown);
    sim->thrown[0].active = 1;
    sim->thrown[0].kind = SWAT3_UTIL_FLASHBANG;
    sim->thrown[0].pos = (struct swat3_vec3){ 40.f, 92.f, 0.f };
    sim->thrown[0].vel = (struct swat3_vec3){ 0.f, 16.f, 0.f };
    sim->thrown[0].fuse_ticks = 3;
    sim->nthrown = 1;
    in.actions = 0;
    for (int t = 0; t < 5; t++)
      swat3_sim_step(sim, &in);
    CHECK(sim->npcs[2].stun_sec == 0.f);
    memset(&sim->scn, 0, sizeof sim->scn);
    sim->loaded = 2;
  }

  /* 24. Simultaneous FIRE + UTIL_USE cannot reactivate OptiWand or start Semtex channel */
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 50.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 50.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;
  sim->player.kit.optiwand_active = 0;
  sim->player.kit.channel_kind = SWAT3_CHAN_NONE;
  in.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE) |
               SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_OPTIWAND) |
               SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.optiwand_active == 0);
  in.actions = 0;
  swat3_sim_step(sim, &in);
  in.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE) |
               SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_SEMTEX) |
               SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_NONE);

  /* 25. Shot does not damage actor standing inside modeled barrier thickness */
  {
    struct swat3_plane bpl = { -1.f, 0.f, 0.f, -50.f };
    struct swat3_vec3 bvs[4] = {
      { 50.f, 0.f, -50.f }, { 50.f, 0.f, 50.f },
      { 50.f, 120.f, 50.f }, { 50.f, 120.f, -50.f }
    };
    struct swat3_scn_poly bpoly;
    memset(&bpoly, 0, sizeof bpoly);
    snprintf(bpoly.tex_name, sizeof bpoly.tex_name, "brick_wall"); /* 6.0" modeled thickness */
    bpoly.plane_idx = 0; bpoly.first_corner = 0; bpoly.num_verts = 4;
    sim->loaded = 1;
    sim->scn.nplanes = 1; sim->scn.planes = &bpl;
    sim->scn.nverts  = 4; sim->scn.verts  = bvs;
    sim->scn.ncorners = 4; sim->scn.indices = widx;
    sim->scn.npolys  = 1; sim->scn.polys  = &bpoly;
    sim->ndoors = 0;
    sim->npcs[2].active = 1;
    sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
    sim->npcs[2].state = SWAT3_NPC_IDLE;
    sim->npcs[2].health = 100;
    sim->npcs[2].pos = (struct swat3_vec3){ 53.f, 0.f, 0.f }; /* inside [50, 56] */
    swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 10.f, 48.f, 0.f },
                          0.f, 0.f, m4, 0, NULL);
    CHECK(sim->npcs[2].health == 100);
    sim->npcs[2].pos = (struct swat3_vec3){ 62.f, 0.f, 0.f }; /* clear of [50, 56] */
    swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 10.f, 48.f, 0.f },
                          0.f, 0.f, m4, 0, NULL);
    CHECK(sim->npcs[2].health < 100);
    memset(&sim->scn, 0, sizeof sim->scn);
    sim->loaded = 2;
  }

  /* 26. hostages_injured counts once on gunshot injury and does not double-count on C2 kill */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->score.hostages_injured = 0;
  sim->score.hostages_killed = 0;
  sim->npcs[3].active = 1;
  sim->npcs[3].role = SWAT3_ROLE_HOSTAGE;
  sim->npcs[3].state = SWAT3_NPC_IDLE;
  sim->npcs[3].health = 100;
  sim->npcs[3].pos = (struct swat3_vec3){ 80.f, 0.f, 0.f };
  swat3_ballistics_apply_hit(sim, -1, 3, id_hp, SWAT3_ZONE_L_FOOT, 80.f, 1.f,
                             (struct swat3_vec3){ 80.f, 2.f, 0.f },
                             (struct swat3_vec3){ -1.f, 0.f, 0.f });
  CHECK(sim->npcs[3].health > 0 && sim->npcs[3].health < 100);
  CHECK(sim->score.hostages_injured == 1 && sim->score.hostages_killed == 0);
  sim->npcs[3].health = 30; /* fatal under 45-dmg C2 blast */
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 50.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 50.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].c2_planted = 1;
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_SEMTEX) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->score.hostages_killed == 1 && sim->score.hostages_injured == 1);
  in.actions = 0;
  swat3_sim_step(sim, &in);

  /* 27. resolve_weapon_ammo skips exact ammo match when has_body == 0 */
  saved_b = sim->ballistics;
  int id_slot0 = swat3_ballistics_find_ammo(&sim->ballistics, m4->ammo[0].type);
  if (id_slot0 < 0 && sim->ballistics.nammo < SWAT3_MAX_AMMO_TYPES) {
    id_slot0 = (int)sim->ballistics.nammo++;
    memset(&sim->ballistics.ammo[id_slot0], 0, sizeof sim->ballistics.ammo[id_slot0]);
    snprintf(sim->ballistics.ammo[id_slot0].key, sizeof sim->ballistics.ammo[id_slot0].key,
             "%s", m4->ammo[0].type);
  }
  CHECK(id_slot0 >= 0);
  sim->ballistics.ammo[id_slot0].has_body = 0;
  sim->npcs[2].active = 1;
  sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].health = 100;
  sim->npcs[2].pos = (struct swat3_vec3){ 40.f, 0.f, 0.f };
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 10.f, 48.f, 0.f },
                        0.f, 0.f, m4, 0, NULL);
  CHECK(sim->npcs[2].health < 100);
  sim->ballistics = saved_b;

  /* 28. C2 placement start and continuation respect cfg.max_door_breach_dist */
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 90.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 90.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f }; /* 80" from doorway midpoint */
  sim->player.yaw_rad = 0.f;
  sim->player.kit.channel_kind = SWAT3_CHAN_NONE;
  sim->ballistics.cfg.max_door_breach_dist = 48.f;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_SEMTEX) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_NONE);
  in.actions = 0;
  swat3_sim_step(sim, &in);
  sim->ballistics.cfg.max_door_breach_dist = 100.f;
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_SEMTEX);
  sim->ballistics.cfg.max_door_breach_dist = 48.f;
  in.actions = 0;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_NONE);

  /* 29. Buckshot breach defers door opening until all pellets complete */
  {
    int ben = swat3_weapon_find(&sim->weapons, "benelli");
    const struct swat3_weapon *sg = swat3_weapon_get(&sim->weapons, ben);
    CHECK(sg != NULL);
    sim->ndoors = 1;
    memset(&sim->doors[0], 0, sizeof sim->doors[0]);
    sim->doors[0].submodel_idx = -1;
    sim->doors[0].hinge = (struct swat3_vec3){ 50.f, 0.f, -24.f };
    sim->doors[0].latch = (struct swat3_vec3){ 50.f, 0.f,  24.f };
    sim->doors[0].max_deg = 90.f;
    sim->doors[0].material = SWAT3_MAT_STEEL; /* would block pellets if not bypassed */
    sim->doors[0].thickness_in = 6.f;
    sim->npcs[2].active = 1;
    sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
    sim->npcs[2].state = SWAT3_NPC_IDLE;
    sim->npcs[2].health = 100;
    sim->npcs[2].pos = (struct swat3_vec3){ 70.f, 0.f, 0.f };
    swat3_ballistics_fire(sim, -1, (struct swat3_vec3){ 10.f, 48.f, 0.f },
                          0.f, 0.f, sg, 0, NULL);
    CHECK(sim->doors[0].breached == 1 && sim->npcs[2].health == 100);
  }

  /* 30. Door thickness > 64 is clamped in snapshot import instead of overwritten to 2.0 */
  {
    struct swat3_sim *sb2 = calloc(1, sizeof *sb2);
    CHECK(sb2 && swat3_sim_init(sb2, NULL) == 0);
    struct swat3_sim_snapshot snap;
    swat3_sim_export_snapshot(sim, &snap);
    snap.ndoors = 1;
    snap.doors[0].thickness_in = 120.f;
    CHECK(swat3_sim_import_snapshot(sb2, &snap) == 0);
    CHECK(fabsf(sb2->doors[0].thickness_in - 64.f) < 1e-4f);
    swat3_sim_shutdown(sb2);
    free(sb2);
  }

  /* 31. LTL body shot stuns Lead player without health loss (parity with co-op officers) */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  int id_ltl_chk = swat3_ballistics_find_ammo(&sim->ballistics, "LTL");
  CHECK(id_ltl_chk >= 0);
  sim->player.health = 100;
  sim->flash_blind = 0.f;
  swat3_ballistics_apply_hit(sim, -1, -1, id_ltl_chk, SWAT3_ZONE_CHEST, 80.f, 1.f,
                             (struct swat3_vec3){ 0.f, 44.f, 0.f },
                             (struct swat3_vec3){ -1.f, 0.f, 0.f });
  CHECK(sim->player.health == 100 && sim->flash_blind > 0.f);

  /* 32. BANG_CLEAR does not open door or spend flashbang through intervening wall */
  {
    struct swat3_plane ip_pl = { -1.f, 0.f, 0.f, -35.f };
    struct swat3_vec3 ip_vs[4] = {
      { 35.f, 0.f, -60.f }, { 35.f, 0.f, 60.f },
      { 35.f, 120.f, 60.f }, { 35.f, 120.f, -60.f }
    };
    struct swat3_scn_poly ip_poly;
    memset(&ip_poly, 0, sizeof ip_poly);
    snprintf(ip_poly.tex_name, sizeof ip_poly.tex_name, "brick_wall");
    ip_poly.plane_idx = 0; ip_poly.first_corner = 0; ip_poly.num_verts = 4;
    sim->loaded = 1;
    sim->scn.nplanes = 1; sim->scn.planes = &ip_pl;
    sim->scn.nverts  = 4; sim->scn.verts  = ip_vs;
    sim->scn.ncorners = 4; sim->scn.indices = widx;
    sim->scn.npolys  = 1; sim->scn.polys  = &ip_poly;
    sim->ndoors = 1;
    memset(&sim->doors[0], 0, sizeof sim->doors[0]);
    sim->doors[0].submodel_idx = -1;
    sim->doors[0].hinge = (struct swat3_vec3){ 50.f, 0.f, -24.f };
    sim->doors[0].latch = (struct swat3_vec3){ 50.f, 0.f,  24.f };
    sim->doors[0].max_deg = 90.f;
    sim->npcs[0].active = 1;
    sim->npcs[0].role = SWAT3_ROLE_OFFICER;
    sim->npcs[0].state = SWAT3_NPC_IDLE;
    sim->npcs[0].pos = (struct swat3_vec3){ 20.f, 0.f, -24.f };
    sim->npcs[0].kit.flashbangs = 2;
    sim->npcs[0].kit.util_counts[SWAT3_UTIL_FLASHBANG] = 2;
    sim->npcs[1].active = 0;
    swat3_sim_issue_command(sim, SWAT3_CMD_BANG_CLEAR);
    sim->cmd_target = sim->npcs[0].pos; /* hold behind wall at x=35 within door radius */
    in.actions = 0;
    for (int t = 0; t < 15; t++)
      swat3_sim_step(sim, &in);
    CHECK(sim->doors[0].target_deg == 0.f && sim->npcs[0].kit.flashbangs == 2);
    memset(&sim->scn, 0, sizeof sim->scn);
    sim->loaded = 2;
  }

  /* 33. C2 detonation injuring/killing surrendering suspect incurs RoE penalty */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->score.roe_penalties = 0;
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 50.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 50.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].c2_planted = 1;
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;
  sim->npcs[2].active = 1;
  sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[2].state = SWAT3_NPC_SURRENDERING;
  sim->npcs[2].health = 100;
  sim->npcs[2].pos = (struct swat3_vec3){ 70.f, 0.f, 0.f };
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_SEMTEX) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->score.roe_penalties == 25);

  /* 34. Import snapshot clamps score counters without UBSAN signed overflow */
  {
    struct swat3_sim *sb3 = calloc(1, sizeof *sb3);
    CHECK(sb3 && swat3_sim_init(sb3, NULL) == 0);
    struct swat3_sim_snapshot snap;
    swat3_sim_export_snapshot(sim, &snap);
    snap.score.officers_injured = INT32_MAX;
    snap.score.roe_penalties = INT32_MAX;
    CHECK(swat3_sim_import_snapshot(sb3, &snap) == 0);
    CHECK(sb3->score.officers_injured == 1024 && sb3->score.roe_penalties == 10000);
    CHECK(sb3->score.total_score == 0);
    swat3_sim_shutdown(sb3);
    free(sb3);
  }

  /* 35. Locked door mid-swing (open_deg >= 5, target_deg == 0) refuses reopen */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 40.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 40.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].locked = 1;
  sim->doors[0].open_deg = 30.f;
  sim->doors[0].target_deg = 0.f;
  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  swat3_sim_use_interact(sim);
  CHECK(sim->doors[0].target_deg == 0.f);

  /* 36. Incapacitated armed officer never drops suspect weapon or adds evidence */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  int lethal_id = -1;
  for (size_t ai = 0; ai < sim->ballistics.nammo; ai++) {
    if (!sim->ballistics.ammo[ai].less_lethal &&
        sim->ballistics.ammo[ai].body[SWAT3_ZONE_HEAD].health_pct > 0) {
      lethal_id = (int)ai;
      break;
    }
  }
  CHECK(lethal_id >= 0);
  sim->npcs[0].active = 1;
  sim->npcs[0].role = SWAT3_ROLE_OFFICER;
  sim->npcs[0].state = SWAT3_NPC_IDLE;
  sim->npcs[0].armed = 1;
  sim->npcs[0].health = 5;
  sim->ndrops = 0;
  sim->score.evidence_total = 0;
  swat3_ballistics_apply_hit(sim, -1, 0, lethal_id, SWAT3_ZONE_HEAD, 60.f, 1.f,
                             (struct swat3_vec3){ sim->npcs[0].pos.x, 62.f, sim->npcs[0].pos.z },
                             (struct swat3_vec3){ -1.f, 0.f, 0.f });
  CHECK(sim->npcs[0].health == 0 && sim->npcs[0].state == SWAT3_NPC_INCAPACITATED);
  CHECK(sim->ndrops == 0 && sim->score.evidence_total == 0 && sim->npcs[0].armed == 0);

  /* 37. Full thrown pool preserves active grenades and does not spend utility count */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  for (size_t ti = 0; ti < SWAT3_MAX_THROWN; ti++) {
    memset(&sim->thrown[ti], 0, sizeof sim->thrown[ti]);
    sim->thrown[ti].active = 1;
    sim->thrown[ti].kind = SWAT3_UTIL_FLASHBANG;
    sim->thrown[ti].pos = (struct swat3_vec3){ 200.f, 10.f, 0.f };
    sim->thrown[ti].fuse_ticks = 500;
  }
  sim->nthrown = SWAT3_MAX_THROWN;
  sim->player.kit.util_counts[SWAT3_UTIL_FLASHBANG] = 2;
  sim->player.kit.flashbangs = 2;
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_FLASHBANG) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.flashbangs == 2 && sim->player.kit.util_counts[SWAT3_UTIL_FLASHBANG] == 2);
  for (size_t ti = 0; ti < SWAT3_MAX_THROWN; ti++)
    CHECK(sim->thrown[ti].active == 1 && sim->thrown[ti].fuse_ticks >= 499);

  /* 38. Flashbang detonation 0.2" from solid wall does not stun NPC across wall */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  {
    struct swat3_plane w_pl = { -1.f, 0.f, 0.f, -50.f };
    struct swat3_vec3 w_vs[4] = {
      { 50.f, 0.f, -64.f }, { 50.f, 0.f, 64.f },
      { 50.f, 128.f, 64.f }, { 50.f, 128.f, -64.f }
    };
    struct swat3_scn_poly w_poly;
    memset(&w_poly, 0, sizeof w_poly);
    snprintf(w_poly.tex_name, sizeof w_poly.tex_name, "concrete_wall");
    w_poly.plane_idx = 0; w_poly.first_corner = 0; w_poly.num_verts = 4;
    sim->loaded = 1;
    sim->scn.nplanes = 1; sim->scn.planes = &w_pl;
    sim->scn.nverts  = 4; sim->scn.verts  = w_vs;
    sim->scn.ncorners = 4; sim->scn.indices = widx;
    sim->scn.npolys  = 1; sim->scn.polys  = &w_poly;
    sim->ndoors = 0;
    sim->npcs[2].active = 1;
    sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
    sim->npcs[2].state = SWAT3_NPC_IDLE;
    sim->npcs[2].pos = (struct swat3_vec3){ 80.f, 0.f, 0.f };
    sim->npcs[2].stun_sec = 0.f;
    swat3_items_detonate_flashbang(sim, (struct swat3_vec3){ 49.8f, 0.f, 0.f });
    CHECK(sim->npcs[2].stun_sec == 0.f);
    memset(&sim->scn, 0, sizeof sim->scn);
    sim->loaded = 2;
  }

  /* 39. Late-join import_snapshot replays disarmed_devices onto scene_sink */
  {
    struct swat3_vfs *v_trig = swat3_vfs_create();
    struct swat3_sim *sb4 = calloc(1, sizeof *sb4);
    CHECK(v_trig && sb4 && swat3_sim_init(sb4, v_trig) == 0);
    struct swat3_sim_snapshot snap;
    swat3_sim_export_snapshot(sim, &snap);
    snprintf(snap.map_name, sizeof snap.map_name, "trig_test.scn");
    snap.mission_signature = 0ULL;
    snap.disarmed_devices = 1ULL;

    struct trig_ready_rec sr = { 1, 0u, 0u };
    struct swat3_scn_kv kv[2] = {
      { "classname", "Trigger_Device", 9, 14 },
      { "spawnflags", "32", 10, 2 }
    };
    struct swat3_scn_entity ent;
    memset(&ent, 0, sizeof ent);
    ent.model_idx = 1; ent.nkv = 2; ent.kv = kv;
    struct swat3_scn_submodel sub;
    memset(&sub, 0, sizeof sub);
    sub.bmin = (struct swat3_vec3){ 25.f, 30.f, -5.f };
    sub.bmax = (struct swat3_vec3){ 35.f, 45.f,  5.f };
    sb4->loaded = 1;
    snprintf(sb4->loaded_map, sizeof sb4->loaded_map, "trig_test.scn");
    sb4->scn.nentities = 1; sb4->scn.entities = &ent;
    sb4->scn.nsubmodels = 1; sb4->scn.submodels = &sub;
    sb4->scene_sink = test_scene_ready_sink;
    sb4->scene_ready = test_scene_ready_cb;
    sb4->scene_ctx = &sr;
    CHECK(swat3_sim_import_snapshot(sb4, &snap) == 0);
    CHECK((sr.mask & 32u) != 0u && (sb4->disarmed_devices & 1ULL) != 0ULL);
    memset(&sb4->scn, 0, sizeof sb4->scn);
    sb4->loaded = 2;
    sb4->loaded_map[0] = '\0';
    sb4->scene_sink = NULL; sb4->scene_ready = NULL; sb4->scene_ctx = NULL;
    swat3_sim_shutdown(sb4);
    free(sb4);
    swat3_vfs_destroy(v_trig);
  }

  /* 40. Legacy flashbang < 8" from wall does not detonate on far side */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  {
    struct swat3_plane cw_pl = { -1.f, 0.f, 0.f, -14.f };
    struct swat3_vec3 cw_vs[4] = {
      { 14.f, 0.f, -64.f }, { 14.f, 0.f, 64.f },
      { 14.f, 128.f, 64.f }, { 14.f, 128.f, -64.f }
    };
    struct swat3_scn_poly cw_poly;
    memset(&cw_poly, 0, sizeof cw_poly);
    snprintf(cw_poly.tex_name, sizeof cw_poly.tex_name, "concrete_wall");
    cw_poly.plane_idx = 0; cw_poly.first_corner = 0; cw_poly.num_verts = 4;
    sim->loaded = 1;
    sim->scn.nplanes = 1; sim->scn.planes = &cw_pl;
    sim->scn.nverts  = 4; sim->scn.verts  = cw_vs;
    sim->scn.ncorners = 4; sim->scn.indices = widx;
    sim->scn.npolys  = 1; sim->scn.polys  = &cw_poly;
    sim->ndoors = 0;
    sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
    sim->player.yaw_rad = 0.f;
    sim->npcs[2].active = 1;
    sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
    sim->npcs[2].state = SWAT3_NPC_IDLE;
    sim->npcs[2].pos = (struct swat3_vec3){ 30.f, 0.f, 0.f };
    sim->npcs[2].stun_sec = 0.f;
    swat3_sim_deploy_flashbang(sim);
    CHECK(sim->npcs[2].stun_sec == 0.f);
    memset(&sim->scn, 0, sizeof sim->scn);
    sim->loaded = 2;
  }

  /* 41. Stunned co-op officer cannot move/fire and counts down stun_sec */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  {
    struct swat3_input_state coop[10];
    memset(coop, 0, sizeof coop);
    sim->npcs[0].active = 1;
    sim->npcs[0].role = SWAT3_ROLE_OFFICER;
    sim->npcs[0].state = SWAT3_NPC_IDLE;
    sim->npcs[0].health = 100;
    sim->npcs[0].stun_sec = 1.0f;
    sim->npcs[0].yaw_rad = 0.f;
    float start_x = sim->npcs[0].pos.x;
    uint16_t start_mag = sim->npcs[0].kit.mag_ammo[0][sim->npcs[0].kit.active_wpn];
    coop[1].move_y = 1.0f;
    coop[1].actions = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
    for (int t = 0; t < 10; t++)
      swat3_sim_step_coop(sim, 3u, coop, 10);
    CHECK(fabsf(sim->npcs[0].pos.x - start_x) < 1e-4f);
    CHECK(sim->npcs[0].kit.mag_ammo[0][sim->npcs[0].kit.active_wpn] == start_mag);
    CHECK(sim->npcs[0].stun_sec > 0.f && sim->npcs[0].stun_sec < 0.8f);
    for (int t = 0; t < 30; t++)
      swat3_sim_step_coop(sim, 3u, coop, 10);
    CHECK(sim->npcs[0].stun_sec == 0.f && sim->npcs[0].pos.x > start_x + 5.f);
  }

  /* 42. Slow projectile moving away from closed door is not trapped */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 40.f, 0.f, -24.f };
  sim->doors[0].latch = (struct swat3_vec3){ 40.f, 0.f,  24.f };
  sim->doors[0].max_deg = 90.f;
  memset(sim->thrown, 0, sizeof sim->thrown);
  sim->nthrown = 1;
  sim->thrown[0].active = 1;
  sim->thrown[0].kind = SWAT3_UTIL_FLASHBANG;
  sim->thrown[0].pos = (struct swat3_vec3){ 41.0f, 12.0f, 0.0f };
  sim->thrown[0].vel = (struct swat3_vec3){  0.8f,  0.0f, 0.0f };
  sim->thrown[0].fuse_ticks = 30;
  swat3_items_step_world(sim);
  CHECK(sim->thrown[0].pos.x > 41.5f && sim->thrown[0].vel.x > 0.f);

  /* 43. Material backfill selects complete donor when body donor lacks mats */
  {
    char root[256], p1[280], p2[300], p3[320], f_base[360], f_mod[360];
    snprintf(root, sizeof root, "%s/swat3-mat-%ld", get_tmp_root(), (long)getpid());
    snprintf(p1, sizeof p1, "%s/swatdata", root);
    snprintf(p2, sizeof p2, "%s/data", p1);
    snprintf(p3, sizeof p3, "%s/global", p2);
    snprintf(f_base, sizeof f_base, "%s/ammodefs.dat", p3);
    snprintf(f_mod, sizeof f_mod, "%s/modammodefs.dat", p3);
    CHECK(ensure_dir(root) == 0 && ensure_dir(p1) == 0 &&
          ensure_dir(p2) == 0 && ensure_dir(p3) == 0);
    const char *btxt =
        "AmmoDefs {\n"
        "9mmFMJ\t1.0\t0\t0\t0\t0\t1200\t140\t9mm FMJ\n"
        "223\t1.0\t40\t0\t0\t0\t2900\t160\t5.56mm\n"
        "}\n"
        "AmmoVsBody {\n"
        "9mmFMJ (100,50,small) (100,50,small) (50,40,small) (45,35,small) (40,30,small)"
        " (25,20,small) (25,20,small) (20,15,small) (15,10,small)"
        " (25,20,small) (25,20,small) (20,15,small) (15,10,small)"
        " (25,20,small) (20,15,small) (20,15,small) (15,10,small)"
        " (25,20,small) (20,15,small) (20,15,small) (15,10,small)\n"
        "223 (100,60,large) (100,60,large) (70,50,large) (65,45,large) (55,40,large)"
        " (35,25,small) (35,25,small) (25,20,small) (20,15,small)"
        " (35,25,small) (35,25,small) (25,20,small) (20,15,small)"
        " (35,25,small) (25,20,small) (25,20,small) (20,15,small)"
        " (35,25,small) (25,20,small) (25,20,small) (20,15,small)\n"
        "}\n"
        "AmmoVsMaterials {\n"
        "223 (7,0,0) (7,0,0) (7,0,0) (7,0,0) (7,0,0) (7,0,0) (3,0,0) (11,bullet_lg,woodexit_lg) (9,0,0) (25,0,0) (14,0,0) (40,0,0)\n"
        "}\n";
    const char *mtxt =
        "AmmoDefs {\n"
        "9mmCustom\t1.0\t10\t0\t0\t0\t1250\t140\t9mm Custom\n"
        "}\n";
    CHECK(write_text_file(f_base, btxt) == 0 && write_text_file(f_mod, mtxt) == 0);
    struct swat3_vfs *mv = swat3_vfs_create();
    CHECK(mv && swat3_vfs_mount_dir(mv, root) == 0);
    struct swat3_ballistics_catalog mc;
    CHECK(swat3_ballistics_load(&mc, mv) == 0);
    int c_id = swat3_ballistics_find_ammo(&mc, "9mmCustom");
    CHECK(c_id >= 0 && mc.ammo[c_id].has_body && mc.ammo[c_id].has_mat);
    CHECK(mc.ammo[c_id].body[SWAT3_ZONE_CHEST].health_pct == 50);
    CHECK(mc.ammo[c_id].mat[SWAT3_MAT_WOOD].density_pct == 11);
    swat3_vfs_destroy(mv);
    unlink(f_base); unlink(f_mod); rmdir(p3); rmdir(p2); rmdir(p1); rmdir(root);
  }

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_owner_gamedata(const char *gd)
{
  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v && swat3_vfs_mount_gamedata(v, gd) == 0);

  struct swat3_ballistics_catalog bcat;
  struct swat3_item_catalog icat;
  CHECK(swat3_ballistics_load(&bcat, v) == 0);
  CHECK(swat3_items_load(&icat, v) == 0);

  printf("owner base: nammo=%zu narmors=%zu nitems=%zu max_breach=%.1f gas_range=%.1f\n",
         bcat.nammo, bcat.narmors, icat.count,
         bcat.cfg.max_door_breach_dist, bcat.cfg.gas_affect_range);

  CHECK(bcat.nammo == 11);
  CHECK(bcat.narmors == 13);
  CHECK(icat.count == 43);
  for (int u = 0; u < SWAT3_UTIL_COUNT; u++)
    CHECK(icat.util_idx[u] >= 0);
  CHECK(fabsf(bcat.cfg.max_door_breach_dist - 120.f) < 1e-4f);
  CHECK(fabsf(bcat.cfg.c2_apply_time - 2.5f) < 1e-4f);
  CHECK(fabsf(bcat.cfg.toolkit_time - 5.0f) < 1e-4f);
  CHECK(fabsf(bcat.cfg.gas_affect_range - 256.f) < 1e-4f);

  /* Stack official mods from VFS Mods/ (matches tests/test_weapons.c) */
  static const char *const mod_zips[] = {
    "mods/commander pack.zip", "mods/m79.zip", "mods/tier_one_pack.zip"
  };
  for (size_t i = 0; i < sizeof mod_zips / sizeof mod_zips[0]; i++) {
    uint8_t *zip = NULL;
    size_t zlen = 0;
    CHECK(swat3_vfs_slurp(v, mod_zips[i], &zip, &zlen) == 0);
    int rc = swat3_vfs_mount_zip_mem(v, zip, zlen, mod_zips[i]);
    free(zip);
    CHECK(rc == 0);
  }
  CHECK(swat3_ballistics_load(&bcat, v) == 0);
  CHECK(swat3_items_load(&icat, v) == 0);
  printf("owner 3-mod stack: nammo=%zu nitems=%zu\n", bcat.nammo, icat.count);
  CHECK(bcat.nammo == 25 && icat.count == 78);

  /* Verify MissionA loads real doors cleanly + MissionC downed officer objectives & Strings */
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, v) == 0);
  CHECK(swat3_sim_load_mission(sim, "MissionA") == 0);
  CHECK(sim->ndoors > 0);
  struct swat3_objective_spec obj_c;
  CHECK(swat3_objectives_load(v, NULL, "MissionC", 0, NULL, &obj_c) == 0);
  CHECK(obj_c.nrescues >= 1u);
  CHECK(swat3_sim_load_mission(sim, "MissionC") == 0);
  CHECK(sim->narrest_objectives == 0u);
  CHECK(sim->nrescue_objectives >= 1u);
  CHECK(sim->rescue_objectives[0].targets != 0u);
  struct swat3_arrest_progress rp = swat3_objectives_rescue_progress(sim);
  CHECK(!rp.impossible && rp.fulfilled == 0u);
  uint64_t rmask = sim->rescue_objectives[0].targets;
  for (size_t i = 0; i < sim->nnpcs && i < 64; i++) {
    if (rmask & (UINT64_C(1) << i)) {
      sim->npcs[i].state = SWAT3_NPC_CUFFED;
      sim->npcs[i].reported_toc = 1;
    }
  }
  rp = swat3_objectives_rescue_progress(sim);
  CHECK(!rp.impossible && rp.fulfilled == 1u);
  for (size_t i = 0; i < sim->nnpcs && i < 64; i++) {
    if (rmask & (UINT64_C(1) << i)) {
      sim->npcs[i].state = SWAT3_NPC_IDLE;
      sim->npcs[i].reported_toc = 0;
      sim->npcs[i].health = 0;
    }
  }
  rp = swat3_objectives_rescue_progress(sim);
  CHECK(rp.impossible && rp.fulfilled == 0u);
  swat3_sim_compute_score(sim);
  CHECK(sim->score.mission_failed && !sim->score.mission_complete);
  {
    struct swat3_ui ui_c;
    struct swat3_canvas cv_c;
    swat3_ui_init(&ui_c);
    CHECK(swat3_canvas_init(&cv_c, 640, 480) == 0);
    ui_c.screen = SWAT3_UI_IN_GAME;
    swat3_ui_render(&ui_c, sim, NULL, &cv_c, NULL);
    swat3_canvas_free(&cv_c);
  }
  char fmt_buf[160];
  swat3_objectives_format_officer_counts(sim, 2, 1, fmt_buf, sizeof fmt_buf);
  CHECK(strstr(fmt_buf, "2") && strstr(fmt_buf, "1"));
  swat3_objectives_format_rescue_officer(sim, "Officer One", fmt_buf, sizeof fmt_buf);
  CHECK(strstr(fmt_buf, "Officer One") != NULL);

  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_officer_hit_cues_evac_and_debrief(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0 && swat3_sim_load_mission(sim, "synthetic") == 0);
  int id_hp = swat3_ballistics_find_ammo(&sim->ballistics, "9mmHP");
  int id_50 = swat3_ballistics_find_ammo(&sim->ballistics, "50cal");
  int lethal_id = id_50 >= 0 ? id_50 : id_hp;
  CHECK(id_hp >= 0 && lethal_id >= 0);

  struct swat3_npc off_tmpl = sim->npcs[0];
  off_tmpl.reported_toc = 0;
  sim->nnpcs = 4;
  for (int i = 0; i < 4; i++) {
    sim->npcs[i] = off_tmpl;
    sim->npcs[i].active = 1;
    sim->npcs[i].role = SWAT3_ROLE_OFFICER;
    sim->npcs[i].state = SWAT3_NPC_IDLE;
    sim->npcs[i].health = 100;
    sim->npcs[i].officer_id = sim->squad_slots[i + 1];
    sim->npcs[i].pos = (struct swat3_vec3){ (float)(i * 20), 0.f, 0.f };
  }
  snprintf(sim->npcs[0].name, sizeof sim->npcs[0].name, "Red 1 Officer");
  snprintf(sim->npcs[2].name, sizeof sim->npcs[2].name, "Blue 1 Officer");
  sim->player.health = 100;
  sim->player.pos = (struct swat3_vec3){ -20.f, 0.f, 0.f };

  /* Non-fatal injury on Red 1 + Blue 1 sets injured mask once & never repeats on 2nd hit */
  swat3_ballistics_apply_hit(sim, -1, 0, id_hp, SWAT3_ZONE_L_FOOT, 80.f, 1.f,
                             sim->npcs[0].pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  swat3_ballistics_apply_hit(sim, -1, 0, id_hp, SWAT3_ZONE_L_FOOT, 80.f, 1.f,
                             sim->npcs[0].pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->score.officers_injured == 1);
  CHECK((sim->officer_injured_mask & (1u << 1)) != 0u);
  CHECK((sim->officer_ff_mask & (1u << 1)) != 0u);
  CHECK(sim->score.roe_penalties == 50);

  /* Fatal hit downs Red 1 -> officers_injured decrements, officers_down increments */
  sim->npcs[0].health = 5;
  swat3_ballistics_apply_hit(sim, -1, 0, lethal_id, SWAT3_ZONE_HEAD, 60.f, 1.f,
                             sim->npcs[0].pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->npcs[0].health == 0 && sim->npcs[0].state == SWAT3_NPC_INCAPACITATED);
  CHECK(sim->score.officers_down == 1 && sim->score.officers_injured == 0);
  CHECK((sim->officer_down_mask & (1u << 1)) != 0u);

  /* Second officer down (Blue 1) */
  sim->npcs[2].health = 5;
  swat3_ballistics_apply_hit(sim, 2, 2, lethal_id, SWAT3_ZONE_HEAD, 60.f, 1.f,
                             sim->npcs[2].pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->npcs[2].state == SWAT3_NPC_INCAPACITATED && sim->score.officers_down == 2);

  /* Snapshot preserves & sanitizes masks; replay hash tracks them */
  uint64_t h_before = hash_sim(sim);
  struct swat3_sim_snapshot snap;
  swat3_sim_export_snapshot(sim, &snap);
  struct swat3_sim *clone = calloc(1, sizeof *clone);
  CHECK(clone && swat3_sim_init(clone, NULL) == 0);
  snap.officer_ff_mask |= 0xfc00u; /* invalid upper bits clamped */
  CHECK(swat3_sim_import_snapshot(clone, &snap) == 0);
  CHECK(clone->officer_down_mask == sim->officer_down_mask);
  CHECK(clone->officer_ff_mask == (sim->officer_ff_mask & 0x03ffu));
  CHECK(hash_sim(clone) == h_before);
  clone->officer_evac_mask ^= 1u;
  CHECK(hash_sim(clone) != h_before);
  swat3_sim_shutdown(clone);
  free(clone);

  /* Player USE evacuates Red 1 */
  sim->player.pos = sim->npcs[0].pos;
  swat3_sim_use_interact(sim);
  CHECK(sim->npcs[0].reported_toc == 1 && swat3_sim_officers_evacuated(sim) == 1u);
  CHECK(sim->player.report.custody == 1 && sim->score.toc_reports >= 1);

  /* AI RESTRAIN_SECURE evacuates Blue 1 */
  sim->npcs[1].pos = sim->npcs[2].pos;
  swat3_sim_issue_command(sim, SWAT3_CMD_RESTRAIN_SECURE);
  struct swat3_input_state idle = {0};
  for (int t = 0; t < 4; t++)
    swat3_sim_step(sim, &idle);
  CHECK(sim->npcs[2].reported_toc == 1 && swat3_sim_officers_evacuated(sim) == 2u);

  /* HUD + Debrief render cleanly with officer counts & Strings fallback */
  struct swat3_ui ui;
  struct swat3_canvas cv;
  swat3_ui_init(&ui);
  CHECK(swat3_canvas_init(&cv, 640, 480) == 0);
  sim->loaded = 1;
  ui.screen = SWAT3_UI_IN_GAME;
  swat3_ui_render(&ui, sim, NULL, &cv, NULL);
  ui.screen = SWAT3_UI_DEBRIEF;
  swat3_ui_render(&ui, sim, NULL, &cv, NULL);
  char msg[160];
  swat3_objectives_format_officer_counts(sim, sim->score.officers_down,
                                         swat3_sim_officers_evacuated(sim), msg, sizeof msg);
  CHECK(strstr(msg, "2") != NULL);
  swat3_canvas_free(&cv);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_toolkit_only_completion(void)
{
  CHECK(test_officer_hit_cues_evac_and_debrief() == 0);
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim);
  sim->player.health = 100;
  sim->device_objective_mask = UINT64_C(2);
  sim->device_objective_required = 1;
  sim->disarmed_devices = UINT64_C(1);
  swat3_sim_compute_score(sim);
  CHECK(!sim->score.mission_complete);
  sim->disarmed_devices |= UINT64_C(2);
  swat3_sim_compute_score(sim);
  CHECK(sim->score.mission_complete);
  free(sim);
  return 0;
}

static int test_arrest_selectors(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim);
  sim->nnpcs = 5;
  sim->npcs[0] = (struct swat3_npc){.active = 1, .role = SWAT3_ROLE_CIVILIAN, .health = 100,
                                  .char_id = "named_contact"};
  sim->npcs[1] = (struct swat3_npc){.active = 1, .role = SWAT3_ROLE_SUSPECT, .health = 100};
  sim->npcs[2] = sim->npcs[1];
  sim->npcs[3] = (struct swat3_npc){.active = 1, .role = SWAT3_ROLE_SUSPECT, .friendly = 1,
                                  .health = 100, .state = SWAT3_NPC_CUFFED};
  sim->npcs[4] = (struct swat3_npc){.active = 1, .role = SWAT3_ROLE_SUSPECT,
                                  .state = SWAT3_NPC_INCAPACITATED, .char_id = "absent"};
  const struct swat3_objective_spec spec = {.narrests = 3, .arrests = {
    {.subject = "NAMED_CONTACT", .required = 1}, {.subject = "Suspect", .required = 1},
    {.subject = "absent", .required = 1}
  }};
  swat3_objectives_bind_arrests(sim, &spec);
  CHECK(sim->narrest_objectives == 2);
  CHECK(sim->arrest_objectives[0].targets == UINT64_C(1));
  CHECK(sim->arrest_objectives[1].targets == UINT64_C(6));
  struct swat3_arrest_progress progress = swat3_objectives_arrest_progress(sim);
  CHECK(!progress.impossible && progress.fulfilled == 0);
  sim->npcs[1].state = SWAT3_NPC_INCAPACITATED;
  sim->npcs[2].state = SWAT3_NPC_CUFFED;
  sim->npcs[0].state = SWAT3_NPC_CUFFED;
  progress = swat3_objectives_arrest_progress(sim);
  CHECK(!progress.impossible && progress.fulfilled == 2);
  sim->npcs[0].health = 0;
  progress = swat3_objectives_arrest_progress(sim);
  CHECK(progress.impossible && progress.fulfilled == 1);

  /* A mission may explicitly name a contact who is excluded from generic
   * suspect totals. Training may not bypass that outstanding objective. */
  struct swat3_mission_entry training = {.training = 1};
  sim->loaded = 1;
  sim->missions = &training;
  sim->nmissions = 1;
  sim->player.health = 100;
  sim->nnpcs = 1;
  sim->npcs[0].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[0].friendly = 1;
  sim->npcs[0].health = 100;
  sim->npcs[0].state = SWAT3_NPC_SURRENDERING;
  swat3_objectives_bind_arrests(sim, &spec);
  CHECK(sim->narrest_objectives == 1);
  CHECK(!swat3_sim_empty_training_complete(sim));
  swat3_sim_compute_score(sim);
  CHECK(!sim->score.mission_failed && !sim->score.mission_complete);
  sim->npcs[0].state = SWAT3_NPC_CUFFED;
  swat3_sim_compute_score(sim);
  CHECK(!sim->score.mission_failed && sim->score.mission_complete);

  /* Healthy officers are excluded from Rescue binding; incapacitated officers
   * bind and complete via TOC evacuation without requiring cuffs. */
  memset(sim->npcs, 0, sizeof sim->npcs);
  sim->nnpcs = 2;
  sim->npcs[0] = (struct swat3_npc){.active = 1, .role = SWAT3_ROLE_OFFICER, .friendly = 1,
                                  .health = 100, .state = SWAT3_NPC_IDLE,
                                  .char_id = "HEALTHY_OFF"};
  sim->npcs[1] = (struct swat3_npc){.active = 1, .role = SWAT3_ROLE_OFFICER, .friendly = 1,
                                  .health = 0, .state = SWAT3_NPC_INCAPACITATED,
                                  .char_id = "DOWNED_OFF"};
  const struct swat3_objective_spec rspec = {.nrescues = 2, .rescues = {
    {.subject = "HEALTHY_OFF", .required = 1}, {.subject = "DOWNED_OFF", .required = 1}
  }};
  swat3_objectives_bind_arrests(sim, &rspec);
  CHECK(sim->has_arrest_selectors == 1);
  CHECK(sim->narrest_objectives == 0 && sim->nrescue_objectives == 1);
  CHECK(sim->rescue_objectives[0].targets == UINT64_C(2));
  struct swat3_arrest_progress rprog = swat3_objectives_rescue_progress(sim);
  CHECK(!rprog.impossible && rprog.fulfilled == 0);
  CHECK(swat3_sim_evacuate_downed_officer(sim, 0, &sim->npcs[1], &sim->player.report) == 1);
  rprog = swat3_objectives_rescue_progress(sim);
  CHECK(!rprog.impossible && rprog.fulfilled == 1);
  free(sim);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc >= 2 && strcmp(argv[1], "--owner") == 0) {
    const char *gd = getenv("SWAT3_TEST_GAMEDATA");
    if (!gd || !*gd)
      return 77;
    return test_owner_gamedata(gd);
  }
  CHECK(test_vfs_overlay_and_tables() == 0);
  CHECK(test_zones_armor_buckshot_ltl_injuries() == 0);
  CHECK(test_indexed_static_trace() == 0);
  CHECK(test_penetration_decals_and_breach() == 0);
  CHECK(test_utilities_and_ui_keys() == 0);
  CHECK(test_assist_invariance_and_snapshot() == 0);
  CHECK(test_items_review_regressions() == 0);
  CHECK(test_toolkit_only_completion() == 0);
  CHECK(test_arrest_selectors() == 0);
  return 0;
}
