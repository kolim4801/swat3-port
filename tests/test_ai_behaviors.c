/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_ai_behaviors: PAR-G3 suspect & civilian behavioral FSM, config.dat
 * AI/difficulty tunables, hide/unhide, flee, barricade, hostage-taking,
 * fake surrender & re-arm, replay invariance, and snapshot sanitization. */
#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ai/ai.h"
#include "core/replay.h"
#include "sim/ballistics.h"
#include "sim/items.h"
#include "sim/sim.h"
#include "vfs/vfs.h"

#define CHECK(c) do { \
  if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
    return 1; \
  } \
} while (0)

static uint64_t sim_digest(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
}

static int ensure_dir(const char *p)
{
  struct stat st;
  if (stat(p, &st) == 0) return S_ISDIR(st.st_mode) ? 0 : -1;
  return mkdir(p, 0700);
}

static int write_text(const char *path, const char *s)
{
  FILE *fp = fopen(path, "wb");
  if (!fp) return -1;
  size_t len = strlen(s);
  size_t w = fwrite(s, 1u, len, fp);
  fclose(fp);
  return w == len ? 0 : -1;
}

static void step_n(struct swat3_sim *sim, int ticks)
{
  struct swat3_input_state in = {0};
  for (int i = 0; i < ticks; i++)
    swat3_sim_step(sim, &in);
}

static int test_config_parsing(void)
{
  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/srv/storage/tmp";
  char root[256], d1[280], d2[300], d3[320], cfg[350];
  snprintf(root, sizeof root, "%s/swat3-g3cfg-%ld", tmp, (long)getpid());
  snprintf(d1, sizeof d1, "%s/swatdata", root);
  snprintf(d2, sizeof d2, "%s/data", d1);
  snprintf(d3, sizeof d3, "%s/global", d2);
  snprintf(cfg, sizeof cfg, "%s/config.dat", d3);
  CHECK(ensure_dir(root) == 0 && ensure_dir(d1) == 0 &&
        ensure_dir(d2) == 0 && ensure_dir(d3) == 0);

  struct swat3_ballistics_catalog c_def, c_mod;
  CHECK(swat3_ballistics_load(&c_def, NULL) == 0);
  CHECK(fabsf(c_def.cfg.fire_delay_mult[0] - 5.0f) < 1e-4f);
  CHECK(fabsf(c_def.cfg.suspect_fire_delay[0] - 2.5f) < 1e-4f);
  CHECK(fabsf(c_def.cfg.suspect_react_range_short - 250.0f) < 1e-4f);
  CHECK(fabsf(c_def.cfg.restraint_wait_ms - 10000.0f) < 1e-4f);

  const char *cfg_txt =
    "Strings\n{\n"
    "  FireDelayMult_Easy 7\n"
    "  FireDelayMult_Med 3\n"
    "  FireDelayMult_Hard 1\n"
    "  SuspectFireDelay_Easy 3.2\n"
    "  SuspectFireDelay_Med 1.4\n"
    "  SuspectFireDelay_Hard 0.6\n"
    "  SuspectReactionRange_Short 300\n"
    "  SuspectReactionRange_Med 800\n"
    "  NotSeenDelay 6500\n"
    "  RestraintWait 4200\n"
    "  WarningStrength 14\n"
    "  EasySuspectAggMod -3\n"
    "  HardSuspectMarkMod +4\n"
    "}\n";
  CHECK(write_text(cfg, cfg_txt) == 0);
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_dir(vfs, root) == 0);
  CHECK(swat3_ballistics_load(&c_mod, vfs) == 0);
  swat3_vfs_destroy(vfs);

  CHECK(fabsf(c_mod.cfg.fire_delay_mult[0] - 7.0f) < 1e-4f);
  CHECK(fabsf(c_mod.cfg.fire_delay_mult[1] - 3.0f) < 1e-4f);
  CHECK(fabsf(c_mod.cfg.suspect_fire_delay[0] - 3.2f) < 1e-4f);
  CHECK(fabsf(c_mod.cfg.suspect_fire_delay[2] - 0.6f) < 1e-4f);
  CHECK(fabsf(c_mod.cfg.suspect_react_range_short - 300.0f) < 1e-4f);
  CHECK(fabsf(c_mod.cfg.suspect_react_range_med - 800.0f) < 1e-4f);
  CHECK(fabsf(c_mod.cfg.not_seen_delay_ms - 6500.0f) < 1e-4f);
  CHECK(fabsf(c_mod.cfg.restraint_wait_ms - 4200.0f) < 1e-4f);
  CHECK(fabsf(c_mod.cfg.warning_strength - 14.0f) < 1e-4f);
  CHECK(c_mod.cfg.easy_suspect_agg_mod == -3);
  CHECK(c_mod.cfg.hard_suspect_mark_mod == 4);
  CHECK(c_mod.signature != c_def.signature);

  unlink(cfg); rmdir(d3); rmdir(d2); rmdir(d1); rmdir(root);
  return 0;
}

static int test_difficulty_and_combat_rates(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0);

  /* 1. Shout compliance scales across Easy vs Hard */
  for (int diff = 0; diff <= 2; diff += 2) {
    CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
    swat3_sim_set_difficulty(sim, diff);
    CHECK(swat3_sim_difficulty_active(sim) == 1);
    CHECK(swat3_sim_get_difficulty(sim) == diff);
    sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
    sim->npcs[2].pos = (struct swat3_vec3){ 220.f, 0.f, 0.f };
    sim->npcs[2].morale = 0.72f;
    sim->npcs[2].secondary_wpn = SWAT3_NO_WEAPON;
    swat3_sim_shout_compliance(sim);
    if (diff == 0)
      CHECK(sim->npcs[2].state == SWAT3_NPC_SURRENDERING);
    else
      CHECK(sim->npcs[2].state != SWAT3_NPC_SURRENDERING && sim->npcs[2].morale > 0.35f);
  }

  /* 2. First-LOS reaction delay scales by difficulty AND distance bracket */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->player.yaw_rad = 3.1415926f; /* look away */
  sim->npcs[0].fire_cooldown = 500;
  sim->npcs[1].fire_cooldown = 500;
  sim->npcs[3].active = 0;

  swat3_sim_set_difficulty(sim, 0); /* Easy: 2.5s */
  sim->npcs[2].pos = (struct swat3_vec3){ 120.f, 0.f, 0.f };
  sim->npcs[2].yaw_rad = 3.1415926f;
  sim->npcs[2].morale = 0.90f;
  sim->npcs[2].fire_cooldown = 0;
  sim->npcs[2].ai_flags = 0u;
  swat3_ai_step(sim);
  int cd_easy_short = sim->npcs[2].fire_cooldown;

  swat3_sim_set_difficulty(sim, 2); /* Hard: 0.5s */
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].fire_cooldown = 0;
  sim->npcs[2].ai_flags = 0u;
  swat3_ai_step(sim);
  int cd_hard_short = sim->npcs[2].fire_cooldown;
  CHECK(cd_easy_short > cd_hard_short * 3);

  /* Beyond SuspectReactionRange_Short (250") increases reaction delay; Barricaded reduces it */
  sim->sa.cells[0].bmax.x = 1200.f;
  sim->sa.cells[0].bmin.x = -1200.f;
  sim->npcs[2].pos = (struct swat3_vec3){ 500.f, 0.f, 0.f };
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].fire_cooldown = 0;
  sim->npcs[2].ai_flags = 0u;
  sim->npcs[2].ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
  swat3_ai_step(sim);
  int cd_hard_med = sim->npcs[2].fire_cooldown;
  CHECK(cd_hard_med > cd_hard_short);

  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].fire_cooldown = 0;
  sim->npcs[2].ai_flags = 0u;
  sim->npcs[2].ai_mode = (uint8_t)SWAT3_AI_MODE_BARRICADED;
  swat3_ai_step(sim);
  int cd_hard_barricade = sim->npcs[2].fire_cooldown;
  CHECK(cd_hard_barricade < cd_hard_med);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_hide_flee_hostage_rearm(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  swat3_sim_set_difficulty(sim, 1);

  /* 1. Hide -> Unhide on SWAT proximity (suspect delays briefly before engaging) */
  sim->npcs[0].fire_cooldown = 500;
  sim->npcs[1].fire_cooldown = 500;
  sim->npcs[2].pos = (struct swat3_vec3){ 220.f, 0.f, 0.f };
  sim->npcs[2].yaw_rad = 3.1415926f;
  sim->npcs[2].morale = 0.80f;
  sim->npcs[2].ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
  sim->npcs[2].ai_flags = SWAT3_AI_FLAG_HIDE_CLOSET;
  sim->npcs[2].crouched = 1u;
  sim->npcs[3].pos = (struct swat3_vec3){ 300.f, 0.f, 0.f };
  sim->npcs[3].ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
  sim->npcs[3].crouched = 1u;
  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };

  swat3_ai_step(sim);
  CHECK(sim->npcs[2].ai_mode == SWAT3_AI_MODE_HIDING && sim->npcs[2].crouched == 1u);
  CHECK(sim->npcs[2].state != SWAT3_NPC_ENGAGING);

  /* SWAT moves within 110" -> suspect unhides with unhide delay; civilian surrenders */
  sim->player.pos = (struct swat3_vec3){ 125.f, 0.f, 0.f };
  swat3_ai_step(sim);
  CHECK(sim->npcs[2].ai_mode == SWAT3_AI_MODE_NORMAL && sim->npcs[2].crouched == 0u);
  CHECK(sim->npcs[2].state == SWAT3_NPC_ENGAGING && sim->npcs[2].fire_cooldown >= 20);
  sim->player.pos = (struct swat3_vec3){ 220.f, 0.f, 0.f };
  swat3_ai_step(sim);
  CHECK(sim->npcs[3].ai_mode == SWAT3_AI_MODE_NORMAL &&
        sim->npcs[3].crouched == 0u &&
        sim->npcs[3].state == SWAT3_NPC_SURRENDERING);

  /* 2. Fleeing contact retreats away from SWAT & transitions to Barricaded when blocked */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->npcs[2].pos = (struct swat3_vec3){ 100.f, 0.f, 0.f };
  sim->npcs[2].ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
  float start_x = sim->npcs[2].pos.x;
  step_n(sim, 10);
  CHECK(sim->npcs[2].pos.x > start_x + 15.0f);

  /* 3. Hostage-taking & flashbang rescue + execution threat */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  swat3_sim_set_difficulty(sim, 2); /* Hard */
  sim->npcs[0].fire_cooldown = 1000;
  sim->npcs[1].fire_cooldown = 1000;
  sim->player.pos = (struct swat3_vec3){ -80.f, 0.f, 0.f };
  sim->npcs[2].pos = (struct swat3_vec3){ 120.f, 0.f, 0.f };
  sim->npcs[2].yaw_rad = 3.1415926f;
  sim->npcs[2].starting_mode = 0u;
  sim->npcs[2].morale = 0.72f;
  sim->npcs[3].pos = (struct swat3_vec3){ 150.f, 0.f, 10.f };
  sim->npcs[3].state = SWAT3_NPC_IDLE;
  sim->npcs[3].health = 100;
  step_n(sim, 3);
  CHECK(sim->npcs[2].ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER);
  CHECK(sim->npcs[2].ai_target_p1 == 4u);
  CHECK(sim->npcs[3].state == SWAT3_NPC_ALERTED);

  /* Flashbang safely breaks hostage hold without injuring hostage */
  swat3_items_detonate_flashbang(sim, (struct swat3_vec3){ 125.f, 0.f, 0.f });
  CHECK(sim->npcs[2].ai_mode == SWAT3_AI_MODE_NORMAL && sim->npcs[2].ai_target_p1 == 0u);
  CHECK(sim->npcs[3].health == 100);

  /* When SWAT rushes close and timer hits 0, hostage-taker fires on hostage */
  sim->npcs[2].state = SWAT3_NPC_ALERTED;
  sim->npcs[2].ai_mode = (uint8_t)SWAT3_AI_MODE_HOSTAGE_TAKER;
  sim->npcs[2].ai_target_p1 = 4u;
  sim->npcs[2].ai_timer = 4u;
  sim->npcs[2].stun_sec = 0.0f;
  sim->npcs[2].armed = 1;
  sim->npcs[2].primary_wpn = sim->weapons.suspect;
  sim->npcs[2].primary_ammo = 15u;
  sim->player.pos = (struct swat3_vec3){ 50.f, 0.f, 0.f };
  step_n(sim, 6);
  CHECK(sim->npcs[3].health < 100);
  CHECK(sim->npcs[2].ai_mode == SWAT3_AI_MODE_NORMAL);

  /* 4. Fake surrender with concealed secondary & dropped-weapon re-arm */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  swat3_sim_set_difficulty(sim, 2); /* Hard */
  sim->npcs[0].fire_cooldown = 1000;
  sim->npcs[1].fire_cooldown = 1000;
  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.0f;
  sim->npcs[2].pos = (struct swat3_vec3){ 100.f, 0.f, 0.f };
  sim->npcs[2].secondary_wpn = sim->weapons.sidearm;
  sim->npcs[2].secondary_ammo = 8u;
  sim->npcs[2].morale = 0.45f;
  sim->npcs[3].active = 0;

  swat3_sim_shout_compliance(sim);
  CHECK(sim->npcs[2].state == SWAT3_NPC_SURRENDERING);
  CHECK(sim->npcs[2].ai_mode == SWAT3_AI_MODE_FAKE_SURRENDER);
  CHECK(sim->npcs[2].armed == 0);
  uint8_t init_t = sim->npcs[2].ai_timer;
  /* While SWAT watches within 180", fake-surrender timer pauses */
  step_n(sim, 15);
  CHECK(sim->npcs[2].ai_timer == init_t && sim->npcs[2].state == SWAT3_NPC_SURRENDERING);

  /* If SWAT walks close and cuffs before turn-away, concealed sidearm is confiscated! */
  sim->player.pos = (struct swat3_vec3){ 60.f, 0.f, 0.f };
  size_t drops_pre = sim->ndrops;
  swat3_sim_restrain_contact(sim, &sim->npcs[2], &sim->player.report);
  CHECK(sim->npcs[2].state == SWAT3_NPC_CUFFED);
  CHECK(sim->npcs[2].secondary_wpn == SWAT3_NO_WEAPON);
  CHECK(sim->ndrops == drops_pre + 1u);

  /* Now test unwatched fake-surrender draw + dropped-weapon REARMING */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  swat3_sim_set_difficulty(sim, 2);
  swat3_sim_issue_command(sim, SWAT3_CMD_COVER_HOLD);
  sim->npcs[0].fire_cooldown = 1000;
  sim->npcs[1].fire_cooldown = 1000;
  sim->npcs[0].pos = (struct swat3_vec3){ -100.f, 0.f, -40.f };
  sim->npcs[1].pos = (struct swat3_vec3){ -100.f, 0.f,  40.f };
  sim->npcs[3].active = 0;
  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->player.yaw_rad = 3.1415926f; /* facing away */
  sim->npcs[2].pos = (struct swat3_vec3){ 120.f, 0.f, 0.f };
  sim->npcs[2].secondary_wpn = sim->weapons.sidearm;
  sim->npcs[2].secondary_ammo = 8u;
  sim->npcs[2].morale = 0.45f;
  swat3_sim_shout_compliance(sim);
  CHECK(sim->npcs[2].ai_mode == SWAT3_AI_MODE_FAKE_SURRENDER);
  sim->npcs[2].ai_timer = 3u;
  step_n(sim, 12);
  CHECK(sim->npcs[2].state == SWAT3_NPC_ENGAGING && sim->npcs[2].armed == 1);

  /* Dropped-weapon REARMING recovery */
  sim->npcs[2].armed = 0;
  sim->npcs[2].primary_wpn = SWAT3_NO_WEAPON;
  sim->npcs[2].secondary_wpn = SWAT3_NO_WEAPON;
  sim->npcs[2].primary_ammo = 0u;
  sim->npcs[2].secondary_ammo = 0u;
  sim->npcs[2].state = SWAT3_NPC_ALERTED;
  sim->npcs[2].ai_mode = (uint8_t)SWAT3_AI_MODE_REARMING;
  sim->npcs[2].ai_target_p1 = 1u; /* npcs[2]'s own dropped primary weapon at sim->drops[0] */
  CHECK(sim->ndrops >= 1u && sim->drops[0].active == 1u && !sim->drops[0].secured);
  step_n(sim, 25);
  CHECK(sim->npcs[2].armed == 1 && sim->drops[0].active == 0u);

  /* 5. Squad anti-clumping separation, player-yield, crouch parity & SA sound bearing */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->npcs[2].active = 0;
  sim->npcs[3].active = 0;
  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->player.crouched = 1;
  /* Start two officers completely overlapping at the exact same point */
  sim->npcs[0].pos = (struct swat3_vec3){ -50.f, 0.f, 0.f };
  sim->npcs[1].pos = (struct swat3_vec3){ -50.f, 0.f, 0.f };
  swat3_sim_issue_command(sim, SWAT3_CMD_FALL_IN);
  step_n(sim, 35);
  float sep = hypotf(sim->npcs[0].pos.x - sim->npcs[1].pos.x,
                     sim->npcs[0].pos.z - sim->npcs[1].pos.z);
  CHECK(sep >= 25.0f);
  CHECK(sim->npcs[0].crouched == 1u && sim->npcs[1].crouched == 1u);

  /* Player walks within < 32" of officer 0 -> officer yields clear */
  sim->player.crouched = 0;
  sim->player.pos = (struct swat3_vec3){
    sim->npcs[0].pos.x - 10.f, 0.f, sim->npcs[0].pos.z
  };
  step_n(sim, 25);
  float yield_d = hypotf(sim->npcs[0].pos.x - sim->player.pos.x,
                         sim->npcs[0].pos.z - sim->player.pos.z);
  CHECK(yield_d >= 32.0f);
  CHECK(sim->npcs[0].crouched == 0u);

  /* Spatial Awareness sound bearing: fleeing suspect at +Z causes stationary
   * officer (outside LOS or facing -X) to orient toward +Z (+pi/2) */
  sim->npcs[0].pos = (struct swat3_vec3){ -48.f, 0.f, 0.f };
  sim->npcs[0].yaw_rad = 3.1415926f;
  sim->npcs[1].active = 0;
  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->npcs[2].active = 1;
  sim->npcs[2].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[2].state = SWAT3_NPC_ALERTED;
  sim->npcs[2].ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
  sim->npcs[2].pos = (struct swat3_vec3){ -48.f, 0.f, 180.f };
  step_n(sim, 2);
  CHECK(sinf(sim->npcs[0].yaw_rad) > 0.85f);

  /* COVER_HOLD must preserve assigned cover sector even with nonhostile contact nearby */
  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.0f; /* +X */
  sim->npcs[0].pos = (struct swat3_vec3){ -24.f, 0.f, 0.f };
  sim->npcs[0].yaw_rad = 0.0f;
  sim->npcs[2].role = SWAT3_ROLE_CIVILIAN;
  sim->npcs[2].armed = 0;
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
  sim->npcs[2].pos = (struct swat3_vec3){ 40.f, 0.f, 60.f };
  swat3_sim_issue_tactical_order(sim, SWAT3_TEAM_ELEMENT, SWAT3_ORDER_COVER_HOLD);
  step_n(sim, 6);
  CHECK(cosf(sim->npcs[0].yaw_rad) > 0.90f);

  /* Door-based OPEN_CLEAR must:
   * 1) NOT announce 'Room clear' while a peer is still on the approach side,
   * 2) Preserve the latched approach side even when 10-David walks through the doorway,
   * 3) Set completion flags ONLY on settled teams when the other team has an override. */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->npcs[2].active = 0;
  sim->npcs[3].active = 0;
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].hinge = (struct swat3_vec3){ 100.f, 0.f, -20.f };
  sim->doors[0].latch = (struct swat3_vec3){ 100.f, 0.f,  20.f };
  sim->doors[0].max_deg = 90.f;
  sim->doors[0].open_deg = 90.f;
  sim->doors[0].target_deg = 90.f;
  sim->player.pos = (struct swat3_vec3){ 20.f, 0.f, 0.f }; /* approach side (-X of door) */
  sim->player.yaw_rad = 0.0f;
  swat3_sim_issue_tactical_order(sim, SWAT3_TEAM_ELEMENT, SWAT3_ORDER_OPEN_CLEAR);
  /* Officer 0 (Red 1) is already at its interior entry goal (+X), Officer 1 (Blue 1) is far on approach (-X) */
  sim->npcs[0].pos = (struct swat3_vec3){ 168.f, 0.f, -26.f };
  sim->npcs[1].pos = (struct swat3_vec3){ -60.f, 0.f,  26.f };
  step_n(sim, 4);
  CHECK((sim->cmd_state.team_flags[0] & 2u) == 0u);
  /* 10-David follows Red 1 inside (+X): latched approach side must NOT flip! */
  sim->player.pos = (struct swat3_vec3){ 155.f, 0.f, 0.f };
  step_n(sim, 70);
  CHECK(sim->npcs[0].pos.x > 140.f && sim->npcs[1].pos.x > 140.f);
  CHECK((sim->cmd_state.team_flags[0] & 2u) != 0u &&
        (sim->cmd_state.team_flags[1] & 2u) != 0u);

  /* Split override: Red follows Element OPEN_CLEAR at door 0; Blue has its own
   * MOVE_CLEAR far away -> Red settling must NOT mark Blue complete. */
  sim->player.pos = (struct swat3_vec3){ 20.f, 0.f, 0.f };
  swat3_sim_issue_tactical_order(sim, SWAT3_TEAM_ELEMENT, SWAT3_ORDER_OPEN_CLEAR);
  sim->cmd_state.team_order[1] = (uint8_t)SWAT3_ORDER_MOVE_CLEAR;
  sim->cmd_state.team_target_xz[1][0] = 350;
  sim->cmd_state.team_target_xz[1][1] = 0;
  sim->cmd_state.team_flags[1] = 0u;
  sim->npcs[0].pos = (struct swat3_vec3){ 168.f, 0.f, -26.f };
  sim->npcs[1].pos = (struct swat3_vec3){ -40.f, 0.f,  26.f };
  step_n(sim, 4);
  CHECK((sim->cmd_state.team_flags[0] & 2u) != 0u);
  CHECK((sim->cmd_state.team_flags[1] & 2u) == 0u);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_replay_and_snapshot_sanitization(void)
{
  struct swat3_sim *sa = calloc(1, sizeof *sa);
  struct swat3_sim *sb = calloc(1, sizeof *sb);
  CHECK(sa && sb);
  CHECK(swat3_sim_init(sa, NULL) == 0 && swat3_sim_init(sb, NULL) == 0);
  CHECK(swat3_sim_load_mission(sa, "synthetic") == 0);
  CHECK(swat3_sim_load_mission(sb, "synthetic") == 0);

  swat3_sim_set_difficulty(sa, 2);
  swat3_sim_set_difficulty(sb, 2);
  sa->npcs[2].ai_mode = sb->npcs[2].ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
  sa->npcs[2].crouched = sb->npcs[2].crouched = 1u;
  sa->npcs[2].ai_flags = sb->npcs[2].ai_flags = SWAT3_AI_FLAG_HIDE_CLOSET;

  struct swat3_input_state walk = { .move_y = 0.5f };
  for (int t = 0; t < 20; t++) {
    swat3_sim_step(sa, &walk);
    swat3_sim_step(sb, &walk);
  }
  CHECK(sim_digest(sa) == sim_digest(sb));

  struct swat3_sim_snapshot snap;
  swat3_sim_export_snapshot(sa, &snap);
  struct swat3_sim *sc = calloc(1, sizeof *sc);
  CHECK(sc && swat3_sim_init(sc, NULL) == 0);
  CHECK(swat3_sim_import_snapshot(sc, &snap) == 0);
  CHECK(sim_digest(sc) == sim_digest(sa));
  CHECK(swat3_sim_difficulty_active(sc) && swat3_sim_get_difficulty(sc) == 2);

  /* Corrupt snapshot AI fields get clamped cleanly */
  snap.npcs[2].ai_mode = 99u;
  snap.npcs[2].ai_target_p1 = 240u;
  snap.npcs[2].crouched = 1u;
  snap.swat4.flags = 0xFFu;
  CHECK(swat3_sim_import_snapshot(sc, &snap) == 0);
  CHECK(sc->npcs[2].ai_mode == SWAT3_AI_MODE_NORMAL);
  CHECK(sc->npcs[2].ai_target_p1 == 0u);
  CHECK(sc->npcs[2].crouched == 0u);
  CHECK((sc->swat4.flags & ~0x0Fu) == 0u);

  swat3_sim_shutdown(sa);
  swat3_sim_shutdown(sb);
  swat3_sim_shutdown(sc);
  free(sa);
  free(sb);
  free(sc);
  return 0;
}

static int test_owner_retail(const char *gamedata)
{
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, gamedata) == 0);
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, vfs) == 0);

  const struct swat3_ballistics_config *c = &sim->ballistics.cfg;
  CHECK(fabsf(c->fire_delay_mult[0] - 5.0f) < 1e-4f);
  CHECK(fabsf(c->fire_delay_mult[1] - 2.0f) < 1e-4f);
  CHECK(fabsf(c->fire_delay_mult[2] - 1.0f) < 1e-4f);
  CHECK(fabsf(c->suspect_fire_delay[0] - 2.5f) < 1e-4f);
  CHECK(fabsf(c->suspect_fire_delay[1] - 1.0f) < 1e-4f);
  CHECK(fabsf(c->suspect_fire_delay[2] - 0.5f) < 1e-4f);
  CHECK(fabsf(c->suspect_react_range_short - 250.0f) < 1e-4f);
  CHECK(fabsf(c->suspect_react_range_med - 750.0f) < 1e-4f);
  CHECK(fabsf(c->not_seen_delay_ms - 5000.0f) < 1e-4f);
  CHECK(fabsf(c->restraint_wait_ms - 10000.0f) < 1e-4f);
  CHECK(fabsf(c->warning_strength - 10.0f) < 1e-4f);
  CHECK(c->easy_suspect_agg_mod == -2 && c->hard_suspect_agg_mod == 2);

  /* MissionA contains char_start with Hiding="cabinet" / "closet" and StartingMode=6;
   * find a deterministic spawn seed that places a Hiding actor cleanly. */
  swat3_sim_set_difficulty(sim, 1);
  int seen_hiding = 0, seen_nonnormal = 0;
  for (uint32_t seed = 1u; seed <= 64u && !seen_hiding; seed++) {
    CHECK(swat3_sim_load_mission_ex(sim, "missiona", 0, seed) == 0);
    for (size_t i = 0; i < sim->nnpcs; i++) {
      if (sim->npcs[i].role == SWAT3_ROLE_OFFICER)
        continue;
      if (sim->npcs[i].ai_mode == SWAT3_AI_MODE_HIDING) {
        seen_hiding++;
        CHECK(sim->npcs[i].crouched == 1u);
      }
      if (sim->npcs[i].ai_mode != SWAT3_AI_MODE_NORMAL ||
          sim->npcs[i].state == SWAT3_NPC_PATROL)
        seen_nonnormal++;
    }
  }
  CHECK(seen_hiding >= 1 && seen_nonnormal >= 1);

  /* MissionN contains FLEEING, BARRICADED, and PATROL contacts from retail .scn */
  CHECK(swat3_sim_load_mission_ex(sim, "missionn", 0, 0x12345678u) == 0);
  int seen_flee = 0, seen_barricade = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER) continue;
    if (sim->npcs[i].ai_mode == SWAT3_AI_MODE_FLEEING) seen_flee++;
    if (sim->npcs[i].ai_mode == SWAT3_AI_MODE_BARRICADED) seen_barricade++;
  }
  CHECK(seen_flee >= 1 && seen_barricade >= 1);

  /* Snapshot round-trip preserves MissionA AI states cleanly */
  struct swat3_sim_snapshot snap;
  swat3_sim_export_snapshot(sim, &snap);
  CHECK(swat3_sim_import_snapshot(sim, &snap) == 0);
  uint64_t h1 = sim_digest(sim);
  step_n(sim, 15);
  CHECK(sim_digest(sim) != h1);

  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(vfs);
  printf("ai_behaviors_owner: retail config.dat & missiona behaviors OK\n");
  return 0;
}

static float ai_test_angle_diff(float a, float b)
{
  float d = fmodf(a - b, 6.28318530718f);
  if (d > 3.14159265359f) d -= 6.28318530718f;
  else if (d < -3.14159265359f) d += 6.28318530718f;
  return fabsf(d);
}

static int test_smooth_yaw_and_suspect_los(void)
{
  /* 1. Officer yaw turn is bounded per tick (never 180-deg flicker snap). */
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->player.pos = (struct swat3_vec3){ 0.0f, 0.0f, 0.0f };
  sim->player.yaw_rad = 3.1415926f;
  sim->npcs[0].pos = (struct swat3_vec3){ -50.0f, 0.0f, 0.0f };
  sim->npcs[0].yaw_rad = 0.0f;
  float y0 = sim->npcs[0].yaw_rad;
  step_n(sim, 1);
  CHECK(ai_test_angle_diff(sim->npcs[0].yaw_rad, y0) <= 0.80f);

  /* 2. Armed suspect detects Lead at ~2.2m (86") even 90 deg off-axis + alerts accomplice. */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  swat3_sim_set_difficulty(sim, 1);
  sim->player.pos = (struct swat3_vec3){ 0.0f, 0.0f, 86.0f };
  sim->player.yaw_rad = -1.570796f;
  sim->npcs[0].pos = (struct swat3_vec3){ 1000.0f, 0.0f, 1000.0f };
  sim->npcs[1].pos = (struct swat3_vec3){ 1000.0f, 0.0f, 1000.0f };
  sim->npcs[2].pos = (struct swat3_vec3){ 0.0f, 0.0f, 0.0f };
  sim->npcs[2].yaw_rad = 0.0f; /* +X, player is 90 deg off-axis at +Z */
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].ai_mode = SWAT3_AI_MODE_NORMAL;
  sim->npcs[2].ai_flags = 0u;
  sim->npcs[2].armed = 1;
  sim->npcs[2].morale = 0.90f;
  if (sim->nnpcs < 4u) {
    sim->npcs[3] = sim->npcs[2];
    sim->nnpcs = 4u;
  }
  sim->npcs[3].active = 1u;
  sim->npcs[3].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[3].friendly = 0u;
  sim->npcs[3].pos = (struct swat3_vec3){ -220.0f, 0.0f, 0.0f };
  sim->npcs[3].yaw_rad = 3.1415926f;
  sim->npcs[3].state = SWAT3_NPC_IDLE;
  sim->npcs[3].armed = 1;
  sim->npcs[3].morale = 0.90f;
  step_n(sim, 4);
  CHECK(sim->npcs[2].state == SWAT3_NPC_ENGAGING);
  CHECK(sinf(sim->npcs[2].yaw_rad) > 0.70f);
  CHECK(sim->npcs[3].state >= SWAT3_NPC_ALERTED);

  /* 3. Armed suspect also detects AI teammate at ~2.2m when Lead is away. */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  swat3_sim_set_difficulty(sim, 1);
  sim->player.pos = (struct swat3_vec3){ 1200.0f, 0.0f, 1200.0f };
  sim->npcs[0].pos = (struct swat3_vec3){ 0.0f, 0.0f, 86.0f };
  sim->npcs[0].health = 100;
  sim->npcs[1].pos = (struct swat3_vec3){ 1200.0f, 0.0f, 1200.0f };
  sim->npcs[2].pos = (struct swat3_vec3){ 0.0f, 0.0f, 0.0f };
  sim->npcs[2].yaw_rad = 0.0f;
  sim->npcs[2].state = SWAT3_NPC_IDLE;
  sim->npcs[2].ai_mode = SWAT3_AI_MODE_NORMAL;
  sim->npcs[2].ai_flags = 0u;
  sim->npcs[2].armed = 1;
  sim->npcs[2].morale = 0.90f;
  step_n(sim, 4);
  CHECK(sim->npcs[2].state == SWAT3_NPC_ENGAGING);
  CHECK(sinf(sim->npcs[2].yaw_rad) > 0.70f);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_fall_in_corner_recovery(void)
{
  enum { OPEN_CORNER, LOCKED_DOOR, FLOOR_GAP, ALTERNATE_PORTAL };
  for (int scenario = OPEN_CORNER; scenario <= ALTERNATE_PORTAL; scenario++) {
    struct swat3_sim *sim = calloc(1, sizeof *sim);
    CHECK(sim && swat3_sim_init(sim, NULL) == 0);
    /* Start with a finite obstacle and a broad floor. */
    struct swat3_plane planes[] = {
      {1.f, 0.f, 0.f, 100.f}, {0.f, 1.f, 0.f, 0.f}, {1.f, 0.f, 0.f, 150.f}
    };
    struct swat3_vec3 verts[12] = {
      {100.f, 0.f, -80.f}, {100.f, 100.f, -80.f},
      {100.f, 100.f, 120.f}, {100.f, 0.f, 120.f},
      {-1000.f, 0.f, -1000.f}, {-1000.f, 0.f, 1000.f},
      {1000.f, 0.f, 1000.f}, {1000.f, 0.f, -1000.f}
    };
    uint32_t indices[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    struct swat3_scn_poly polys[] = {
      {.num_verts = 4, .first_corner = 0, .plane_idx = 0, .alpha = 255u},
      {.num_verts = 4, .first_corner = 4, .plane_idx = 1, .alpha = 255u},
      {.num_verts = 4, .first_corner = 8, .plane_idx = 2, .alpha = 255u}
    };
    sim->loaded = 1;
    sim->scn.planes = planes; sim->scn.nplanes = 2;
    sim->scn.verts = verts; sim->scn.nverts = 8;
    sim->scn.indices = indices; sim->scn.ncorners = 8;
    sim->scn.polys = polys; sim->scn.npolys = 2;
    sim->sa.ncells = sim->sa.nportals = 0;
    sim->squad_waypoint_count = 0;
    sim->nnpcs = 1;
    sim->npcs[0] = (struct swat3_npc){
      .active = 1, .role = SWAT3_ROLE_OFFICER, .state = SWAT3_NPC_IDLE,
      .health = 100, .pos = {0.f, 0.f, 0.f}
    };
    /* Immobilize the synthetic officer so the 90-tick recovery gate is isolated. */
    sim->npcs[0].inj.leg_injury = 200;
    sim->cmd_state.elem_order = SWAT3_ORDER_FALL_IN;
    sim->player.pos = (struct swat3_vec3){260.f, 0.f, 200.f};
    struct swat3_vec3 breadcrumb = {200.f, 0.f, 200.f};
    if (scenario == ALTERNATE_PORTAL)
      sim->player.pos.z = breadcrumb.z = 0.f;
    sim->player.yaw_rad = 0.f;
    sim->player_trail_count = SWAT3_PLAYER_TRAIL_MAX;
    sim->player_trail_head = SWAT3_PLAYER_TRAIL_MAX - 1;
    for (int k = 0; k < SWAT3_PLAYER_TRAIL_MAX - 1; k++)
      sim->player_trail[k] = breadcrumb;
    sim->player_trail[sim->player_trail_head] = sim->player.pos;
    if (scenario == LOCKED_DOOR) {
      /* Spans every candidate pivot: no walkable route through this door. */
      sim->ndoors = 1;
      sim->doors[0] = (struct swat3_door){
        .submodel_idx = -1, .hinge = {100.f, 0.f, -1000.f},
        .latch = {100.f, 0.f, 1000.f}, .max_deg = 90.f, .locked = 1
      };
    }
    struct swat3_vec3 start = sim->npcs[0].pos;
    if (scenario == FLOOR_GAP) {
      /* Two standing floors with an 80-inch gap and no wall. */
      verts[8] = verts[4]; verts[8].x = 140.f;
      verts[9] = verts[5]; verts[9].x = 140.f;
      verts[10] = verts[6]; verts[11] = verts[7];
      verts[6].x = verts[7].x = 60.f;
      polys[2].plane_idx = 1;
      sim->scn.polys = &polys[1];
      sim->scn.nverts = sim->scn.ncorners = 12;
      CHECK(swat3_sim_segment_has_floor(sim, start, start, 36.f));
      CHECK(swat3_sim_segment_has_floor(sim, breadcrumb, breadcrumb, 36.f));
      CHECK(swat3_sim_segment_has_floor(sim, start, breadcrumb, 36.f) == 0);
    } else if (scenario == ALTERNATE_PORTAL) {
      /* The divider spans every local pivot. An exit wall blocks the north portal. */
      verts[0].z = verts[1].z = -240.f;
      verts[2].z = verts[3].z = 240.f;
      verts[8] = (struct swat3_vec3){150.f, 0.f, -240.f};
      verts[9] = (struct swat3_vec3){150.f, 100.f, -240.f};
      verts[10] = (struct swat3_vec3){150.f, 100.f, -60.f};
      verts[11] = (struct swat3_vec3){150.f, 0.f, -60.f};
      sim->scn.nplanes = sim->scn.npolys = 3;
      sim->scn.nverts = sim->scn.ncorners = 12;
      sim->sa.ncells = 2;
      sim->sa.cells[0] = (struct swat3_sa_cell){
        .bmin = {-1000.f, 0.f, -1000.f}, .bmax = {100.f, 100.f, 1000.f}
      };
      sim->sa.cells[1] = (struct swat3_sa_cell){
        .bmin = {100.f, 0.f, -1000.f}, .bmax = {1000.f, 100.f, 1000.f}
      };
      /* Open archways exercise SA routing without the standalone door shortcut. */
      for (int pi = 0; pi < 2; pi++) {
        sim->sa.portals[pi] = (struct swat3_sa_portal){
          .cell_a = 0, .cell_b = 1, .door_idx = -1, .open_fraction = 1.f,
          .pos = {100.f, 0.f, pi == 0 ? -300.f : 300.f}
        };
        struct swat3_vec3 portal = sim->sa.portals[pi].pos;
        CHECK(!swat3_sim_segment_blocked_by_wall(sim, start, portal));
        CHECK(swat3_sim_segment_blocked_by_wall(sim, portal, breadcrumb) == (pi == 0));
      }
      sim->sa.nportals = 1; /* First try with only the north portal available. */
    } else {
      for (int k = 0; k < SWAT3_PLAYER_TRAIL_MAX; k++)
        CHECK(swat3_sim_segment_blocked_by_wall(sim, sim->npcs[0].pos,
                                               sim->player_trail[k]));
      struct swat3_vec3 pivot = {0.f, 0.f, 200.f};
      CHECK(swat3_sim_walk_ai(sim, &pivot, 0.f, 0.f, 36.f));
      CHECK(!swat3_sim_segment_blocked_by_wall(sim, sim->npcs[0].pos, pivot));
      CHECK(!swat3_sim_segment_blocked_by_wall(sim, pivot, sim->player_trail[0]));
    }
    for (int tick = 0; tick < 89; tick++) swat3_ai_step(sim);
    CHECK(sim->officer_stuck_ticks[0] == 89u);
    CHECK(sim->npcs[0].pos.x == 0.f && sim->npcs[0].pos.z == 0.f);
    swat3_ai_step(sim);
    CHECK(sim->officer_stuck_ticks[0] == 0u);
    if (scenario == LOCKED_DOOR) {
      CHECK(sim->npcs[0].pos.x == 0.f && sim->npcs[0].pos.z == 0.f);
      CHECK(sim->doors[0].locked);
    } else if (scenario == OPEN_CORNER) {
      CHECK(fabsf(sim->npcs[0].pos.x - 200.f) < .01f);
      CHECK(fabsf(sim->npcs[0].pos.z - 200.f) < .01f);
    } else {
      CHECK(sim->npcs[0].pos.x == start.x && sim->npcs[0].pos.y == start.y &&
            sim->npcs[0].pos.z == start.z);
      if (scenario == ALTERNATE_PORTAL) {
        sim->sa.nportals = 2;
        sim->officer_stuck_ticks[0] = 89u;
        swat3_ai_step(sim);
        CHECK(sim->officer_stuck_ticks[0] == 0u);
        CHECK(fabsf(sim->npcs[0].pos.x - breadcrumb.x) < .01f &&
              fabsf(sim->npcs[0].pos.y - breadcrumb.y) < .01f &&
              fabsf(sim->npcs[0].pos.z - breadcrumb.z) < .01f);
      }
    }
    /* Scene arrays above are borrowed from this fixture's stack. */
    memset(&sim->scn, 0, sizeof sim->scn);
    sim->loaded = 0;
    swat3_sim_shutdown(sim);
    free(sim);
  }
  return 0;
}

int main(int argc, char **argv)
{
  if (sizeof(struct swat3_npc) != 1252 || sizeof(struct swat3_sim_snapshot) > 100352u) {
    fprintf(stderr, "FAIL: struct sizes npc=%zu snap=%zu\n",
            sizeof(struct swat3_npc), sizeof(struct swat3_sim_snapshot));
    return 1;
  }
  if (argc > 1 && strcmp(argv[1], "--owner") == 0) {
    const char *gd = getenv("SWAT3_TEST_GAMEDATA");
    if (!gd || !*gd) {
      printf("SKIP ai_behaviors_owner: SWAT3_TEST_GAMEDATA not set\n");
      return 77;
    }
    return test_owner_retail(gd);
  }
  if (test_fall_in_corner_recovery() != 0) return 1;
  if (test_config_parsing() != 0) return 1;
  if (test_difficulty_and_combat_rates() != 0) return 1;
  if (test_hide_flee_hostage_rearm() != 0) return 1;
  if (test_replay_and_snapshot_sanitization() != 0) return 1;
  if (test_smooth_yaw_and_suspect_los() != 0) return 1;
  printf("ai_behaviors synthetic: OK\n");
  return 0;
}
