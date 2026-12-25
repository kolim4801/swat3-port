/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "ai/ai.h"
#include "core/replay.h"
#include "fmt/swat4_ini.h"
#include "sim/ballistics.h"
#include "sim/items.h"
#include "sim/sim.h"
#include "sim/swat4_equip.h"
#include "sim/weapons.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { \
  fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #x); \
  return 1; \
} } while (0)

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

static int write_text(const char *path, const char *txt)
{
  FILE *fp = fopen(path, "wb");
  if (!fp)
    return -1;
  size_t n = strlen(txt);
  int ok = fwrite(txt, 1, n, fp) == n;
  fclose(fp);
  return ok ? 0 : -1;
}

static uint64_t sim_hash(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
}

static const char *k_synth_missions_ini =
  "[SwatGame.SwatMissionInfo]\n"
  "Missions=SP-SyntheticTest\n"
  "[SP-SyntheticTest]\n"
  "FriendlyName=\"Synthetic Equip Test\"\n"
  "MapFile=SP-SyntheticTest.s4m\n";

static const char *k_synth_campaign_ini =
  "[SwatGame.CampaignInfo]\n"
  "Campaigns=Expansion\n"
  "[Expansion]\n"
  "Missions=SP-SynExp\n";

static const char *k_synth_leadership_ini =
  "[SwatGame.Procedures]\n"
  "ProcedureClass=class'SwatProcedures.Procedure_CompleteMission'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_ArrestUnIncapacitatedSuspects'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_ArrestIncapacitatedSuspects'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_KillSuspects'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_NoSuspectsNeutralized'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_NoCiviliansInjured'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_NoOfficersDown'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_PlayerUninjured'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_ReportCharactersToTOC'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_SecureAllWeapons'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_EvacuateDownedOfficers'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_NoHostageIncapacitated'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_NoHostageKilled'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_NoOfficerIncapacitated'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_NoOfficerInjured'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_NoUnauthorizedUseOfDeadlyForce'\n"
  "ProcedureClass=class'SwatProcedures.Procedure_NoUnauthorizedUseOfForce'\n"
  "[SwatProcedures.Procedure_CompleteMission]\nIsABonus=True\nBonus=40\n"
  "[SwatProcedures.Procedure_ArrestUnIncapacitatedSuspects]\nIsABonus=True\nTotalBonus=25\nPerEnemyBonusFraction=1.0\n"
  "[SwatProcedures.Procedure_ArrestIncapacitatedSuspects]\nIsABonus=True\nPerEnemyBonusFraction=0.5\n"
  "[SwatProcedures.Procedure_KillSuspects]\nIsABonus=True\nPerEnemyBonusFraction=0.0\n"
  "[SwatProcedures.Procedure_NoSuspectsNeutralized]\nIsABonus=True\nBonus=5\n"
  "[SwatProcedures.Procedure_NoCiviliansInjured]\nIsABonus=True\nBonus=5\n"
  "[SwatProcedures.Procedure_NoOfficersDown]\nIsABonus=True\nBonus=10\n"
  "[SwatProcedures.Procedure_PlayerUninjured]\nIsABonus=True\nBonus=5\n"
  "[SwatProcedures.Procedure_ReportCharactersToTOC]\nIsABonus=True\nBonus=5\n"
  "[SwatProcedures.Procedure_SecureAllWeapons]\nIsABonus=True\nBonus=5\n"
  "[SwatProcedures.Procedure_EvacuateDownedOfficers]\nIsABonus=False\nPenaltyPerUnevacuatedOfficer=-5\n"
  "[SwatProcedures.Procedure_NoHostageIncapacitated]\nIsABonus=False\nPenaltyPerHostage=-5\n"
  "[SwatProcedures.Procedure_NoHostageKilled]\nIsABonus=False\nPenaltyPerHostage=-15\n"
  "[SwatProcedures.Procedure_NoOfficerIncapacitated]\nIsABonus=False\nPenaltyPerOfficer=-15\n"
  "[SwatProcedures.Procedure_NoOfficerInjured]\nIsABonus=False\nPenaltyPerOfficer=-5\n"
  "[SwatProcedures.Procedure_NoUnauthorizedUseOfDeadlyForce]\nIsABonus=False\nPenaltyPerOccurrence=-10\n"
  "[SwatProcedures.Procedure_NoUnauthorizedUseOfForce]\nIsABonus=False\nPenaltyPerOccurrence=-5\n";

static const char *k_synth_equip_base =
  "[SwatEquipment.M4A1MG]\n"
  "FriendlyName=\"Carbine 5.56\"\n"
  "PlayerAmmoOption=SwatAmmo.556x45FMJAmmo\n"
  "MagazineSize=30\n"
  "Range=4000\n"
  "Damage=45\n"
  "RecoilMagnitude=180\n"
  "HasAttachedFlashlight=true\n"
  "[SwatEquipment.LessLethalSG]\n"
  "FriendlyName=\"Beanbag Launcher\"\n"
  "PlayerAmmoOption=SwatAmmo.ShotgunBeanbagAmmo\n"
  "MagazineSize=8\n"
  "Range=1500\n"
  "Damage=10\n"
  "[SwatEquipment.BreachingSG]\n"
  "FriendlyName=\"Entry Shotgun\"\n"
  "PlayerAmmoOption=SwatAmmo.ShotgunBreachingAmmo\n"
  "MagazineSize=5\n"
  "Range=900\n"
  "[SwatEquipment.CSBallLauncher]\n"
  "FriendlyName=\"Pepper Ball Carbine\"\n"
  "PlayerAmmoOption=SwatAmmo.CSBallAmmo\n"
  "MagazineSize=200\n"
  "Range=1500\n"
  "Damage=5\n"
  "[SwatEquipment.Taser]\n"
  "FriendlyName=\"Stun Probe\"\n"
  "PlayerAmmoOption=SwatAmmo.TaserAmmo\n"
  "MagazineSize=1\n"
  "Range=350\n"
  "AITasedDuration=6.0\n"
  "[SwatEquipment.PepperSpray]\n"
  "FriendlyName=\"OC Aerosol\"\n"
  "PlayerAmmoOption=SwatAmmo.PepperSprayAmmo\n"
  "MagazineSize=10\n"
  "Range=300\n"
  "AIPepperSprayedDuration=5.0\n"
  "[SwatEquipment.StingGrenade]\n"
  "FriendlyName=\"Stinger\"\n"
  "[SwatEquipment.Wedge]\n"
  "FriendlyName=\"Door Wedge\"\n"
  "[SwatDesignerEquipment.BadguyAK47MG]\n"
  "FriendlyName=\"Rifle 7.62\"\n"
  "EnemyUsesAmmo=\"SwatAmmo.762x39FMJAmmo\"\n"
  "MagazineSize=30\n";

static const char *k_synth_equip_exp =
  "[SwatEquipment.Stingray]\n"
  "FriendlyName=\"Dual Probe Stunner\"\n"
  "PlayerAmmoOption=SwatAmmo2.StingrayAmmo\n"
  "MagazineSize=2\n"
  "Range=350\n"
  "AITasedDuration=6.0\n"
  "[SwatEquipment.ColtAccurizedRifle]\n"
  "FriendlyName=\"Marksman 5.56\"\n"
  "PlayerAmmoOption=SwatAmmo2.556x45JHPAmmo\n"
  "MagazineSize=20\n"
  "Range=6000\n"
  "ZoomedFOV=14.0\n"
  "[SwatEquipment.HK69GrenadeLauncher]\n"
  "FriendlyName=\"Launcher 40mm\"\n"
  "PlayerAmmoOption=SwatAmmo2.HK69GL_StingerGrenadeAmmo\n"
  "PlayerAmmoOption=SwatAmmo2.HK69GL_CSGasGrenadeAmmo\n"
  "MagazineSize=1\n"
  "[SwatEquipment.AmmoBandolier]\n"
  "FriendlyName=\"Extra Pouch\"\n"
  "[SwatEquipment.Lightstick]\n"
  "FriendlyName=\"Marker Light\"\n"
  "[SwatProtectiveEquipment.KevlarHelmet]\n"
  "FriendlyName=\"Helmet\"\n";

static void add_test_door(struct swat3_sim *sim, struct swat3_vec3 hinge,
                          struct swat3_vec3 latch, uint8_t locked)
{
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = hinge;
  sim->doors[0].latch = latch;
  sim->doors[0].max_deg = 90.0f;
  sim->doors[0].material = SWAT3_MAT_WOOD;
  sim->doors[0].thickness_in = 2.0f;
  sim->doors[0].locked = locked;
  sim->ndoors = 1;
}

static int test_synthetic_swat4_equip(void)
{
  char root[256], cdir[280], cs[300], cedir[280], ces[300], p[340];
  snprintf(root, sizeof root, "%s/swat4-eq-%ld", get_tmp_root(), (long)getpid());
  CHECK(ensure_dir(root) == 0);
  snprintf(cdir, sizeof cdir, "%s/Content", root);
  snprintf(cs, sizeof cs, "%s/System", cdir);
  snprintf(cedir, sizeof cedir, "%s/ContentExpansion", root);
  snprintf(ces, sizeof ces, "%s/System", cedir);
  CHECK(ensure_dir(cdir) == 0 && ensure_dir(cs) == 0);
  CHECK(ensure_dir(cedir) == 0 && ensure_dir(ces) == 0);

  snprintf(p, sizeof p, "%s/SwatMissions.ini", cs);
  CHECK(write_text(p, k_synth_missions_ini) == 0);
  snprintf(p, sizeof p, "%s/Leadership.ini", cs);
  CHECK(write_text(p, k_synth_leadership_ini) == 0);
  snprintf(p, sizeof p, "%s/SwatEquipment.ini", cs);
  CHECK(write_text(p, k_synth_equip_base) == 0);
  snprintf(p, sizeof p, "%s/Campaign.ini", ces);
  CHECK(write_text(p, k_synth_campaign_ini) == 0);
  snprintf(p, sizeof p, "%s/SwatEquipment.ini", ces);
  CHECK(write_text(p, k_synth_equip_exp) == 0);

  struct swat4_catalog cat = {0};
  struct swat4_equip_catalog eq = {0};
  CHECK(swat4_catalog_load(root, &cat) == 0);
  CHECK(swat4_equip_load(root, &eq) == 0);
  CHECK(cat.nprocedures >= 17u);
  CHECK(swat4_equip_find(&eq, "LessLethalSG") != NULL);
  CHECK(swat4_equip_find(&eq, "Stingray") != NULL);
  CHECK(swat4_equip_find(&eq, "HK69GrenadeLauncher") != NULL);
  CHECK(swat4_equip_find(&eq, "AmmoBandolier") != NULL);
  CHECK(swat4_equip_find(&eq, "Wedge") != NULL);

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim *sim_b = calloc(1, sizeof *sim_b);
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(sim && sim_b && snap);
  CHECK(swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_init(sim_b, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);

  sim->swat4_cat = &cat;
  CHECK(swat4_equip_register_sim(&eq, sim) == 0);
  sim->swat4.flags = SWAT4_SIM_ACTIVE | SWAT4_DIFF_HARD;

  /* 1. Weapon/prefix/alias resolution */
  swat3_weapon_id id_m4 = swat3_weapon_find(&sim->weapons, "SwatEquipment.M4A1MG");
  swat3_weapon_id id_bean = swat3_weapon_find(&sim->weapons, "SwatEquipment.LessLethalSG");
  swat3_weapon_id id_csb = swat3_weapon_find(&sim->weapons, "SwatEquipment.CSBallLauncher");
  swat3_weapon_id id_tas = swat3_weapon_find(&sim->weapons, "class'SwatEquipment.Taser'");
  swat3_weapon_id id_stry = swat3_weapon_find(&sim->weapons, "Stingray");
  swat3_weapon_id id_pep = swat3_weapon_find(&sim->weapons, "PepperSpray");
  swat3_weapon_id id_hk69 = swat3_weapon_find(&sim->weapons, "HK69GrenadeLauncher");
  swat3_weapon_id id_ak = swat3_weapon_find(&sim->weapons, "SwatDesignerEquipment.BadguyAK47MG");
  swat3_weapon_id id_bsg = swat3_weapon_find(&sim->weapons, "BreachingSG");
  CHECK(id_m4 != SWAT3_NO_WEAPON && id_bean != SWAT3_NO_WEAPON &&
        id_csb != SWAT3_NO_WEAPON && id_tas != SWAT3_NO_WEAPON &&
        id_stry != SWAT3_NO_WEAPON && id_pep != SWAT3_NO_WEAPON &&
        id_hk69 != SWAT3_NO_WEAPON && id_ak != SWAT3_NO_WEAPON &&
        id_bsg != SWAT3_NO_WEAPON);

  /* 2. Less-Lethal surrender vs Unauthorized Force & Deadly Force RoE */
  int sus_idx = 2; /* synthetic mission places suspect at (120, 0, 0) */
  CHECK(sim->nnpcs >= 4u && sim->npcs[sus_idx].role == SWAT3_ROLE_SUSPECT);
  int ammo_bean = swat3_ballistics_find_ammo(&sim->ballistics, "SwatAmmo.ShotgunBeanbagAmmo");
  int ammo_taser = swat3_ballistics_find_ammo(&sim->ballistics, "SwatAmmo.TaserAmmo");
  int ammo_fmj = swat3_ballistics_find_ammo(&sim->ballistics, "SwatAmmo.556x45FMJAmmo");
  CHECK(ammo_bean >= 0 && ammo_taser >= 0 && ammo_fmj >= 0);

  /* Engaging suspect hit by lethal FMJ is authorized */
  sim->npcs[sus_idx].state = SWAT3_NPC_ENGAGING;
  swat3_ballistics_apply_hit(sim, -1, sus_idx, ammo_fmj, SWAT3_ZONE_CHEST, 120.f, 1.f,
                             (struct swat3_vec3){120.f, 44.f, 0.f},
                             (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->swat4.roe_unauth == 0u);

  /* Reset suspect to armed IDLE: beanbag stuns without killing & triggers surrender */
  sim->npcs[sus_idx].state = SWAT3_NPC_IDLE;
  sim->npcs[sus_idx].health = 100;
  sim->npcs[sus_idx].morale = 0.65f;
  swat3_ballistics_apply_hit(sim, -1, sus_idx, ammo_bean, SWAT3_ZONE_CHEST, 120.f, 1.f,
                             (struct swat3_vec3){120.f, 44.f, 0.f},
                             (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->npcs[sus_idx].health >= 1);
  CHECK(sim->npcs[sus_idx].stun_sec >= 4.0f);
  CHECK(sim->npcs[sus_idx].state == SWAT3_NPC_SURRENDERING);
  CHECK(sim->swat4.roe_unauth == 0u);

  /* Hitting a cuffed contact with Taser adds unauthorized non-lethal force (low nibble) */
  sim->npcs[sus_idx].state = SWAT3_NPC_CUFFED;
  swat3_ballistics_apply_hit(sim, -1, sus_idx, ammo_taser, SWAT3_ZONE_CHEST, 100.f, 1.f,
                             (struct swat3_vec3){120.f, 44.f, 0.f},
                             (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK((sim->swat4.roe_unauth & 0x0fu) == 1u);
  CHECK(sim->npcs[sus_idx].health >= 1);

  /* Shooting non-engaging suspect with FMJ adds unauthorized deadly force (high nibble) */
  sim->npcs[sus_idx].state = SWAT3_NPC_IDLE;
  sim->npcs[sus_idx].fire_cooldown = 0;
  sim->npcs[sus_idx].health = 100;
  swat3_ballistics_apply_hit(sim, -1, sus_idx, ammo_fmj, SWAT3_ZONE_CHEST, 120.f, 1.f,
                             (struct swat3_vec3){120.f, 44.f, 0.f},
                             (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(((sim->swat4.roe_unauth >> 4) & 0x0fu) == 1u);

  /* 3. CSBallLauncher pepper cloud + HK69GL impact Stinger */
  sim->npcs[sus_idx].state = SWAT3_NPC_IDLE;
  sim->npcs[sus_idx].health = 100;
  sim->npcs[sus_idx].morale = 0.85f;
  sim->npcs[sus_idx].stun_sec = 0.0f;
  sim->npcs[sus_idx].inj.gas_ticks = 0;
  sim->player.pos = (struct swat3_vec3){0.f, 0.f, 0.f};
  sim->player.yaw_rad = 0.0f;
  sim->player.pitch_rad = 0.0f;
  const struct swat3_weapon *w_csb = swat3_weapon_get(&sim->weapons, id_csb);
  CHECK(w_csb != NULL);
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){0.f, 44.f, 0.f},
                        0.0f, 0.0f, w_csb, 0, NULL);
  int saw_pepper_cloud = 0;
  for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; i++) {
    if (sim->gas_clouds[i].active && sim->gas_clouds[i].pad0[0] == 1u)
      saw_pepper_cloud = 1;
  }
  CHECK(saw_pepper_cloud == 1);

  /* HK69GL slot 0 fires Stinger on impact */
  sim->npcs[sus_idx].state = SWAT3_NPC_IDLE;
  sim->npcs[sus_idx].morale = 0.80f;
  sim->npcs[sus_idx].stun_sec = 0.0f;
  const struct swat3_weapon *w_hk69 = swat3_weapon_get(&sim->weapons, id_hk69);
  CHECK(w_hk69 != NULL);
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){0.f, 44.f, 0.f},
                        0.0f, 0.0f, w_hk69, 0, NULL);
  CHECK(sim->npcs[sus_idx].stun_sec >= 5.0f);

  /* Step once so pepper cloud applies gas_ticks=90 / stun_sec>=2.5 */
  struct swat3_input_state idle = {0};
  swat3_sim_step(sim, &idle);
  CHECK(sim->npcs[sus_idx].inj.gas_ticks >= 45);

  /* 4. Utilities: cycle to Stinger (7) & Wedge (8), Bandolier, Toolkit un-wedge, Shotgun breach */
  sim->player.kit.stingers = 2;
  sim->player.kit.wedges = 2;
  sim->npcs[sus_idx].state = SWAT3_NPC_IDLE;
  sim->npcs[sus_idx].morale = 0.70f;
  sim->npcs[sus_idx].stun_sec = 0.0f;

  struct swat3_input_state in = {0};
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_OPTIWAND);
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.active_util == SWAT3_UTIL_OPTIWAND);

  in.actions = SWAT3_ACT_EXT_UTIL_NEXT;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.active_util == SWAT3_EXT_UTIL_STINGER);

  /* Throw Stinger via SWAT3_ACT_EXT_UTIL_USE */
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.stingers == 1u);
  in.actions = 0;
  for (int t = 0; t < 55; t++)
    swat3_sim_step(sim, &in);
  CHECK(sim->npcs[sus_idx].stun_sec >= 4.0f);

  /* Place a synthetic door right in front of player and deploy Door Wedge */
  add_test_door(sim, (struct swat3_vec3){45.f, 0.f, -20.f},
                (struct swat3_vec3){45.f, 0.f, 20.f}, 0);
  in.actions = SWAT3_ACT_EXT_UTIL_NEXT;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.active_util == SWAT3_EXT_UTIL_WEDGE);
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK((sim->doors[0].door_flags & SWAT3_DOOR_WEDGED) != 0u);
  CHECK((sim->player.kit.wedges & 0x7fu) == 1u);

  /* Manual interact & AI OPEN_CLEAR must NOT open wedged door */
  swat3_sim_use_interact(sim);
  CHECK(fabsf(sim->doors[0].target_deg) < 1.0f);
  swat3_sim_issue_command(sim, SWAT3_CMD_OPEN_CLEAR);
  in.actions = 0;
  for (int t = 0; t < 15; t++)
    swat3_sim_step(sim, &in);
  CHECK(fabsf(sim->doors[0].target_deg) < 1.0f);

  /* Toolkit removes wedge and refunds +1 */
  swat3_sim_issue_command(sim, SWAT3_CMD_FALL_IN);
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_TOOLKIT);
  swat3_sim_step(sim, &in);
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_TOOLKIT_DOOR);
  in.actions = 0;
  for (int t = 0; t < 160; t++)
    swat3_sim_step(sim, &in);
  CHECK((sim->doors[0].door_flags & SWAT3_DOOR_WEDGED) == 0u);
  CHECK((sim->player.kit.wedges & 0x7fu) == 2u);
  sim->doors[0].open_deg = 0.0f;
  sim->doors[0].target_deg = 0.0f;

  /* Re-wedge and clear with BreachingSG shot */
  in.actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_OPTIWAND);
  swat3_sim_step(sim, &in);
  in.actions = SWAT3_ACT_EXT_UTIL_NEXT;
  swat3_sim_step(sim, &in);
  in.actions = 0;
  swat3_sim_step(sim, &in);
  in.actions = SWAT3_ACT_EXT_UTIL_NEXT;
  swat3_sim_step(sim, &in);
  CHECK(sim->player.kit.active_util == SWAT3_EXT_UTIL_WEDGE);
  in.actions = SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step(sim, &in);
  CHECK((sim->doors[0].door_flags & SWAT3_DOOR_WEDGED) != 0u);

  const struct swat3_weapon *w_bsg = swat3_weapon_get(&sim->weapons, id_bsg);
  CHECK(w_bsg != NULL);
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){0.f, 44.f, 0.f},
                        0.0f, 0.0f, w_bsg, 0, NULL);
  CHECK((sim->doors[0].door_flags & SWAT3_DOOR_WEDGED) == 0u);
  CHECK(sim->doors[0].breached == 1);

  /* 5. Bandolier scaling and roundoff */
  uint16_t base_res = sim->player.kit.reserve_ammo[0][id_m4];
  int base_fb = sim->player.kit.flashbangs;
  uint8_t base_sting = sim->player.kit.stingers;
  sim->player.kit.util_counts[SWAT3_UTIL_CHEMLITE] = 15;
  swat4_equip_apply_bandolier(&sim->player.kit, &sim->weapons, 1);
  CHECK((sim->player.kit.wedges & 0x80u) != 0u);
  CHECK(sim->player.kit.reserve_ammo[0][id_m4] > base_res);
  CHECK(sim->player.kit.flashbangs == base_fb + 1);
  CHECK(sim->player.kit.stingers == base_sting + 1);
  CHECK(sim->player.kit.util_counts[SWAT3_UTIL_CHEMLITE] == 16);
  swat4_equip_apply_bandolier(&sim->player.kit, &sim->weapons, 1);
  CHECK(sim->player.kit.util_counts[SWAT3_UTIL_CHEMLITE] == 16);

  /* 6. Incapacitated non-officer TOC reporting + Leadership scoring + Snapshot roundtrip */
  sim->npcs[sus_idx].state = SWAT3_NPC_INCAPACITATED;
  sim->npcs[sus_idx].reported_toc = 0;
  sim->player.pos = sim->npcs[sus_idx].pos;
  swat3_sim_use_interact(sim);
  CHECK(sim->npcs[sus_idx].reported_toc == 1);
  CHECK(sim->score.toc_reports >= 1);

  struct swat4_leadership_breakdown lb = {0};
  swat4_score_evaluate(sim, &cat, SWAT4_DIFF_HARD, 1, &lb);
  CHECK(lb.required_score == 75);
  CHECK(lb.unauth_force == 1 && lb.unauth_deadly_force == 1);
  CHECK(lb.penalty_unauth_force == -5 && lb.penalty_unauth_deadly == -10);
  swat3_sim_compute_score(sim);
  swat4_score_evaluate(sim, &cat, SWAT4_DIFF_HARD, sim->score.mission_complete, &lb);
  CHECK(sim->score.total_score == lb.total_score);

  CHECK(swat4_difficulty_required_score(SWAT4_DIFF_EASY) == 0);
  CHECK(swat4_difficulty_required_score(SWAT4_DIFF_NORMAL) == 50);
  CHECK(swat4_difficulty_required_score(SWAT4_DIFF_ELITE) == 95);

  /*Snapshot + replay check on second sim with matching catalog*/
  sim_b->swat4_cat = &cat;
  CHECK(swat4_equip_register_sim(&eq, sim_b) == 0);
  CHECK(swat3_sim_load_mission(sim_b, "synthetic") == 0);
  sim->doors[0].door_flags |= SWAT3_DOOR_WEDGED;
  swat3_sim_export_snapshot(sim, snap);
  CHECK(swat3_sim_import_snapshot(sim_b, snap) == 0);
  CHECK((sim_b->doors[0].door_flags & SWAT3_DOOR_WEDGED) != 0u);
  CHECK((sim_b->player.kit.wedges & 0x80u) != 0u);
  CHECK(sim_b->player.kit.reserve_ammo[0][id_m4] == sim->player.kit.reserve_ammo[0][id_m4]);
  CHECK(sim_b->swat4.roe_unauth == sim->swat4.roe_unauth);
  CHECK(sim_hash(sim_b) == sim_hash(sim));

  swat4_equip_apply_bandolier(&sim->player.kit, &sim->weapons, 0);
  CHECK((sim->player.kit.wedges & 0x80u) == 0u);
  CHECK(sim->player.kit.reserve_ammo[0][id_m4] <= sim->weapons.defs[id_m4].ammo[0].reserve);

  swat3_sim_shutdown(sim);
  swat3_sim_shutdown(sim_b);
  free(snap);
  free(sim_b);
  free(sim);
  swat4_equip_free(&eq);
  swat4_catalog_free(&cat);

  const char *sys_files[] = { "SwatMissions.ini", "Leadership.ini", "SwatEquipment.ini" };
  for (size_t i = 0; i < 3; i++) {
    snprintf(p, sizeof p, "%s/%s", cs, sys_files[i]); unlink(p);
  }
  const char *exp_files[] = { "Campaign.ini", "SwatEquipment.ini" };
  for (size_t i = 0; i < 2; i++) {
    snprintf(p, sizeof p, "%s/%s", ces, exp_files[i]); unlink(p);
  }
  rmdir(cs); rmdir(cdir); rmdir(ces); rmdir(cedir); rmdir(root);
  return 0;
}

static int test_owner_swat4_equip(void)
{
  const char *root = getenv("SWAT4_TEST_GAMEDATA");
  if (!root || !*root) {
    struct stat st;
    if (stat("/srv/storage/games/swat4-gold/Content/System/SwatEquipment.ini", &st) == 0)
      root = "/srv/storage/games/swat4-gold";
    else
      return 77;
  }

  struct swat4_catalog cat = {0};
  struct swat4_equip_catalog eq = {0};
  CHECK(swat4_catalog_load(root, &cat) == 0);
  CHECK(swat4_equip_load(root, &eq) == 0);
  CHECK(eq.count >= 25u);

  static const char *const k_expected[] = {
    "LessLethalSG", "CSBallLauncher", "Taser", "Stingray", "PepperSpray",
    "ColtAccurizedRifle", "HK69GrenadeLauncher", "StingGrenade", "Wedge",
    "AmmoBandolier", "Lightstick"
  };
  for (size_t i = 0; i < sizeof k_expected / sizeof k_expected[0]; i++)
    CHECK(swat4_equip_find(&eq, k_expected[i]) != NULL);

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim != NULL);
  CHECK(swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->swat4_cat = &cat;
  CHECK(swat4_equip_register_sim(&eq, sim) == 0);
  CHECK(sim->weapons.count <= SWAT3_MAX_WEAPONS);
  CHECK(sim->ballistics.nammo <= SWAT3_MAX_AMMO_TYPES);
  CHECK(swat3_weapon_find(&sim->weapons, "SwatEquipment.Stingray") != SWAT3_NO_WEAPON);
  CHECK(swat3_weapon_find(&sim->weapons, "SwatEquipment.HK69GrenadeLauncher") != SWAT3_NO_WEAPON);

  struct swat4_leadership_breakdown lb = {0};
  swat4_score_evaluate(sim, &cat, SWAT4_DIFF_ELITE, 1, &lb);
  CHECK(lb.required_score == 95);
  CHECK(lb.bonus_complete == 40);

  swat3_sim_shutdown(sim);
  free(sim);
  swat4_equip_free(&eq);
  swat4_catalog_free(&cat);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "--owner") == 0)
    return test_owner_swat4_equip();
  return test_synthetic_swat4_equip();
}
