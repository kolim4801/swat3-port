/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wave 10 PAR-M1..M5 multiplayer parity test suite:
 * - mpmodels.dat / MPModelArmor classes, 21-zone armor, speed multipliers
 * - CustomChat.dat (20..24), atomic save/reload, HUD trigger + @SFX: audio
 * - SWAT 3 modes and all four SWAT 4 objective modes
 * - 10-player squad + 10-Man Career 7-node graph (--owner)
 * - Assumable AI, Element Leader succession, Observe, Tab scoreboard, Debrief
 * - LAN beacon loopback across all modes, deduplication, and legacy hello rejection
 * - 54,000-tick (30-min @ 30 Hz) 10p headless deterministic soak
 * - 10-client real TCP socket soak in LAN (buffer=0) & WAN (buffer=6) modes
 * - D-009 SP replay invariance */
#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <SDL2/SDL_gamecontroller.h>
#include <SDL2/SDL_scancode.h>

#include "ai/ai.h"
#include "core/replay.h"
#include "core/settings.h"
#include "fmt/fmt.h"
#include "net/coop_snapshot.h"
#include "net/net.h"
#include "net/voip.h"
#include "render/raster3d.h"
#include "sa/audio.h"
#include "sim/ballistics.h"
#include "sim/mp.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

#define CHECK(cond) do { \
  if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    return 1; \
  } \
} while (0)

struct sfx_capture {
  int saw_radio;
  int saw_sfx;
  char last_msg[128];
};

static void capture_sound_sink(void *ctx, enum swat3_sa_event_kind kind,
                               struct swat3_vec3 pos, int weapon, const char *radio)
{
  (void)pos;
  (void)weapon;
  struct sfx_capture *cap = ctx;
  if (!cap)
    return;
  if (kind == SWAT3_SA_RADIO && radio && *radio) {
    cap->saw_radio++;
    snprintf(cap->last_msg, sizeof cap->last_msg, "%.*s",
             (int)(sizeof cap->last_msg - 1u), radio);
    if (strncmp(radio, "@SFX:", 5) == 0)
      cap->saw_sfx++;
  }
}

static struct swat3_npc *find_slot_npc(struct swat3_sim *sim, int target_slot, int *out_idx)
{
  int seen = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (!sim->npcs[i].active || sim->npcs[i].role != SWAT3_ROLE_OFFICER)
      continue;
    if (++seen == target_slot) {
      if (out_idx) *out_idx = (int)i;
      return &sim->npcs[i];
    }
  }
  return NULL;
}

static int find_role_npc(const struct swat3_sim *sim, enum swat3_npc_role role)
{
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].active && sim->npcs[i].role == role)
      return (int)i;
  }
  return -1;
}

static uint64_t coop_digest(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_coop_replay(sim, &r);
  return swat3_replay_digest(&r);
}

static uint64_t sp_digest(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
}

static int test_mp_models_armor_and_speed(void)
{
  struct swat3_sim *fast = calloc(1, sizeof *fast);
  struct swat3_sim *heavy = calloc(1, sizeof *heavy);
  CHECK(fast && heavy);
  CHECK(swat3_sim_init(fast, NULL) == 0 && swat3_sim_load_mission(fast, "synthetic") == 0);
  CHECK(swat3_sim_init(heavy, NULL) == 0 && swat3_sim_load_mission(heavy, "synthetic") == 0);
  CHECK(fast->mp_cat && fast->mp_cat->nmodels == 10u);

  int idx_lgt = swat3_mp_model_find(fast->mp_cat, "swt_lgt");
  int idx_hvy = swat3_mp_model_find(fast->mp_cat, "swt_hvy");
  int idx_tr1 = swat3_mp_model_find(fast->mp_cat, "swt_tr1");
  CHECK(idx_lgt >= 0 && idx_hvy >= 0 && idx_tr1 >= 0);

  const struct swat3_mp_model_def *lgt = swat3_mp_model_get(fast->mp_cat, (size_t)idx_lgt);
  const struct swat3_mp_model_def *hvy = swat3_mp_model_get(fast->mp_cat, (size_t)idx_hvy);
  const struct swat3_mp_model_def *tr1 = swat3_mp_model_get(fast->mp_cat, (size_t)idx_tr1);
  CHECK(lgt && hvy && tr1);
  CHECK(lgt->goodguy == 1u && tr1->goodguy == 0u);
  CHECK(lgt->speed_mult > hvy->speed_mult && tr1->speed_mult >= 1.15f);

  /* Register distinct Guardian vs Raider armor defs to prove 21-zone armor class binding. */
  struct swat3_sim *sims[2] = { fast, heavy };
  for (int i = 0; i < 2; i++) {
    struct swat3_ballistics_catalog *bc = &sims[i]->ballistics;
    CHECK(bc->narmors + 2u <= SWAT3_MAX_ARMOR_TYPES);
    struct swat3_armor_def *ag = &bc->armors[bc->narmors++];
    memset(ag, 0, sizeof *ag);
    snprintf(ag->key, sizeof ag->key, "Guardian");
    for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++) ag->zones[z].armor_pct = 10u;

    struct swat3_armor_def *ar = &bc->armors[bc->narmors++];
    memset(ar, 0, sizeof *ar);
    snprintf(ar->key, sizeof ar->key, "Raider");
    for (int z = 0; z < SWAT3_BODY_ZONE_COUNT; z++) ar->zones[z].armor_pct = 85u;
  }

  CHECK(swat3_mp_configure(fast, SWAT3_SIM_MP_DEATHMATCH, 2, 10, 0, 0, 0) == 0);
  CHECK(swat3_mp_configure(heavy, SWAT3_SIM_MP_DEATHMATCH, 2, 10, 0, 0, 0) == 0);
  CHECK(swat3_mp_apply_slot_model(fast, 0, (uint8_t)idx_lgt) == 0);
  CHECK(swat3_mp_apply_slot_model(heavy, 0, (uint8_t)idx_hvy) == 0);
  CHECK(fast->player.inj.armor_id != heavy->player.inj.armor_id);

  /* Speed multiplier governs distance moved in deterministic coop step. */
  struct swat3_input_state slots[2] = {0};
  slots[0].move_y = 1.0f;
  for (int t = 0; t < 20; t++) {
    swat3_sim_step_coop(fast, 3u, slots, 2);
    swat3_sim_step_coop(heavy, 3u, slots, 2);
  }
  CHECK(fast->player.pos.x > heavy->player.pos.x + 1.0f);

  /* 21-zone armor mitigates chest hit strictly more on Raider than Guardian. */
  int id_fmj = swat3_ballistics_find_ammo(&fast->ballistics, "9mmFMJ");
  CHECK(id_fmj >= 0);
  fast->player.health = 100;
  heavy->player.health = 100;
  swat3_ballistics_apply_hit(fast, -1, -1, id_fmj, SWAT3_ZONE_CHEST, 80.f, 1.f,
                             fast->player.pos, (struct swat3_vec3){1.f, 0.f, 0.f});
  swat3_ballistics_apply_hit(heavy, -1, -1, id_fmj, SWAT3_ZONE_CHEST, 80.f, 1.f,
                             heavy->player.pos, (struct swat3_vec3){1.f, 0.f, 0.f});
  CHECK(heavy->player.health > fast->player.health);

  swat3_sim_shutdown(fast);
  swat3_sim_shutdown(heavy);
  free(fast);
  free(heavy);
  return 0;
}

static int test_custom_chat_persistence_and_trigger(void)
{
  CHECK(swat3_mp_custom_chat_category(SWAT3_SIM_MP_COOP, 1) == 20);
  CHECK(swat3_mp_custom_chat_category(SWAT3_SIM_MP_COOP, 0) == 21);
  CHECK(swat3_mp_custom_chat_category(SWAT3_SIM_MP_TEAM_COOP, 1) == 20);
  CHECK(swat3_mp_custom_chat_category(SWAT3_SIM_MP_TEAM_COOP, 0) == 21);
  CHECK(swat3_mp_custom_chat_category(SWAT3_SIM_MP_DEATHMATCH, 1) == 22);
  CHECK(swat3_mp_custom_chat_category(SWAT3_SIM_MP_LAST_MAN_STANDING, 0) == 22);
  CHECK(swat3_mp_custom_chat_category(SWAT3_SIM_MP_TEAM_DEATHMATCH, 1) == 23);
  CHECK(swat3_mp_custom_chat_category(SWAT3_SIM_MP_TEAM_DEATHMATCH, 0) == 24);

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0 && swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_DEATHMATCH, 4, 5, 0, 0, 0) == 0);

  struct sfx_capture cap = {0};
  sim->sound_sink = capture_sound_sink;
  sim->sound_ctx = &cap;

  for (int c = SWAT3_CUSTOM_CHAT_CAT_MIN; c <= SWAT3_CUSTOM_CHAT_CAT_MAX; c++) {
    char mtxt[24], ctxt[64];
    snprintf(mtxt, sizeof mtxt, "Cat%dSlot1", c);
    snprintf(ctxt, sizeof ctxt, "Custom chat test %d", c);
    CHECK(swat3_mp_custom_chat_set(sim->mp_cat, c, 1, mtxt, ctxt, "test_sfx.wav",
                                   SWAT3_CHAT_TO_TEAM) == 0);
  }

  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/srv/storage/tmp";
  char path[256];
  snprintf(path, sizeof path, "%s/swat3-test-customchat-%ld.dat", tmp, (long)getpid());
  CHECK(swat3_mp_custom_chat_save(sim->mp_cat, path) == 0);

  /* Re-read and verify all 5 categories survived atomic save cleanly. */
  FILE *fp = fopen(path, "rb");
  CHECK(fp != NULL);
  char buf[4096];
  size_t nr = fread(buf, 1, sizeof buf - 1, fp);
  fclose(fp);
  buf[nr] = '\0';
  remove(path);

  struct swat3_mission_text parsed;
  CHECK(swat3_fmt_parse_mission_text(buf, nr, SWAT3_CUSTOM_CHAT, &parsed, NULL) == 0);
  int seen_cats[SWAT3_CUSTOM_CHAT_CATS] = {0};
  for (size_t b = 0; b < parsed.nblocks; b++) {
    if (parsed.blocks[b].section != SWAT3_SECTION_CUSTOM_CHAT)
      continue;
    for (size_t r = 0; r < parsed.blocks[b].nrows; r++) {
      const struct swat3_mission_row *row = &parsed.rows[parsed.blocks[b].first_row + r];
      CHECK(row->nfields >= 6u);
      int cat_id = atoi(parsed.fields[row->first_field]);
      CHECK(cat_id >= SWAT3_CUSTOM_CHAT_CAT_MIN && cat_id <= SWAT3_CUSTOM_CHAT_CAT_MAX);
      seen_cats[cat_id - SWAT3_CUSTOM_CHAT_CAT_MIN]++;
    }
  }
  swat3_fmt_free_mission_text(&parsed);
  for (int i = 0; i < SWAT3_CUSTOM_CHAT_CATS; i++)
    CHECK(seen_cats[i] == 1);

  /* HUD hotkey trigger emits radio line, @SFX: audio event, and chat_feed entry. */
  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&st);
  ui.screen = SWAT3_UI_IN_GAME;
  ui.local_slot = 0;
  ui.cmd_menu_open = 1;
  ui.cmd_menu_id = 22u;
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_1) == 0);
  CHECK(!ui.cmd_menu_open);
  CHECK(sim->mp_cat->nchat_feed == 1u);
  CHECK(strstr(sim->mp_cat->chat_feed[0], "Custom chat test 22") != NULL);
  CHECK(cap.saw_sfx >= 1 && strcmp(cap.last_msg, "@SFX:test_sfx.wav") == 0);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_mp_dm_scoring_evac_steal_and_respawn(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0 && swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_DEATHMATCH, 4, 4, 0, 0, 0) == 0);

  int id_hp = swat3_ballistics_find_ammo(&sim->ballistics, "9mmHP");
  int sus_idx = find_role_npc(sim, SWAT3_ROLE_SUSPECT);
  int host_idx = find_role_npc(sim, SWAT3_ROLE_HOSTAGE);
  CHECK(id_hp >= 0 && sus_idx >= 0 && host_idx >= 0);

  /* Kill armed suspect: +1 score, zero RoE penalty, no mission fail. */
  sim->npcs[sus_idx].health = 10;
  sim->npcs[sus_idx].armed = 1;
  swat3_ballistics_apply_hit(sim, -1, sus_idx, id_hp, SWAT3_ZONE_HEAD, 10.f, 1.f,
                             sim->npcs[sus_idx].pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->mp.slots[0].score == 1 && sim->mp.slots[0].good_kills == 1u);
  CHECK(sim->score.roe_penalties == 0 && sim->score.mission_failed == 0);

  /* Hit noncombatant hostage fatally: -1 bad kill, no mission fail in DM. */
  sim->npcs[host_idx].health = 10;
  swat3_ballistics_apply_hit(sim, -1, host_idx, id_hp, SWAT3_ZONE_HEAD, 10.f, 1.f,
                             sim->npcs[host_idx].pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->mp.slots[0].score == 0 && sim->mp.slots[0].bad_kills == 1u);
  CHECK(sim->score.mission_failed == 0);

  /* Slot 0 incaps Slot 1: Slot 0 +1, Slot 1 -1 & 3s respawn countdown. */
  int s1_idx = -1;
  struct swat3_npc *s1 = find_slot_npc(sim, 1, &s1_idx);
  CHECK(s1 != NULL && s1_idx >= 0);
  s1->health = 10;
  swat3_ballistics_apply_hit(sim, -1, s1_idx, id_hp, SWAT3_ZONE_HEAD, 10.f, 1.f,
                             s1->pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->mp.slots[0].score == 1);
  CHECK(sim->mp.slots[1].score == -1 && sim->mp.slots[1].deaths == 1u);
  CHECK(sim->mp.slots[1].respawn_ticks == SWAT3_MP_RESPAWN_TICKS);

  /* Step 90 ticks: Slot 1 respawns at full HP. */
  struct swat3_input_state slots[4] = {0};
  for (int t = 0; t < (int)SWAT3_MP_RESPAWN_TICKS; t++)
    swat3_sim_step_coop(sim, 0xfu, slots, 4);
  CHECK(s1->health == 100 && s1->state != SWAT3_NPC_INCAPACITATED);

  /* Restrain second hostage and test 20s Evac + Evac Steal (+2 score, reaches max_score=4). */
  int civ_idx = -1;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].active && sim->npcs[i].state != SWAT3_NPC_INCAPACITATED &&
        sim->npcs[i].role == SWAT3_ROLE_HOSTAGE) {
      civ_idx = (int)i;
      break;
    }
  }
  if (civ_idx < 0) {
    civ_idx = sus_idx;
    sim->npcs[civ_idx].active = 1;
    sim->npcs[civ_idx].health = 100;
    sim->npcs[civ_idx].role = SWAT3_ROLE_HOSTAGE;
  }
  sim->npcs[civ_idx].state = SWAT3_NPC_CUFFED;
  sim->npcs[civ_idx].pos = (struct swat3_vec3){ 200.f, 0.f, 200.f };
  sim->player.pos = sim->npcs[civ_idx].pos;
  s1->pos = (struct swat3_vec3){ 500.f, 0.f, 500.f };
  swat3_mp_on_restrain(sim, 0, civ_idx);
  CHECK(sim->mp.evacs[0].ticks_left == SWAT3_MP_EVAC_TICKS && sim->mp.evacs[0].owner_slot == 0u);

  for (int t = 0; t < 15; t++)
    swat3_sim_step_coop(sim, 0xfu, slots, 4);
  CHECK(sim->mp.evacs[0].ticks_left == SWAT3_MP_EVAC_TICKS - 15u);

  /* Slot 0 leaves radius, Slot 1 steals the captive -> owner=1, timer resets to 600, -1 tick=599. */
  sim->player.pos = (struct swat3_vec3){ -400.f, 0.f, -400.f };
  s1->pos = sim->npcs[civ_idx].pos;
  swat3_sim_step_coop(sim, 0xfu, slots, 4);
  CHECK(sim->mp.evacs[0].owner_slot == 1u);
  CHECK(sim->mp.evacs[0].ticks_left == SWAT3_MP_EVAC_TICKS - 1u);

  for (int t = 0; t < (int)SWAT3_MP_EVAC_TICKS - 1; t++)
    swat3_sim_step_coop(sim, 0xfu, slots, 4);
  CHECK(sim->mp.slots[1].evacs == 1u && sim->mp.slots[1].score == 1);
  CHECK(sim->npcs[civ_idx].active == 0);

  /* Score up to max_score=4 triggers DM victory cleanly. */
  sim->mp.slots[0].score = 3;
  s1->health = 10;
  swat3_ballistics_apply_hit(sim, -1, s1_idx, id_hp, SWAT3_ZONE_HEAD, 10.f, 1.f,
                             s1->pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK((sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER) != 0u);
  CHECK(sim->mp.winner_slot == 0u && sim->score.mission_complete == 1);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_mp_tdm_teams_ai_ff_and_enemy_free(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0 && swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_TEAM_DEATHMATCH, 4, 3, 0, 0, 0) == 0);
  CHECK(sim->mp.slots[0].team == 0u && sim->mp.slots[1].team == 0u);
  CHECK(sim->mp.slots[2].team == 1u && sim->mp.slots[3].team == 1u);

  int s1_idx = -1, s2_idx = -1;
  struct swat3_npc *s1 = find_slot_npc(sim, 1, &s1_idx);
  struct swat3_npc *s2 = find_slot_npc(sim, 2, &s2_idx);
  CHECK(s1 && s2 && s1->friendly == 1u && s2->friendly == 0u);

  /* AI suspects in TDM ignore Bad Guy team (team 1, friendly=0) and only engage Good Guys. */
  int sus_idx = find_role_npc(sim, SWAT3_ROLE_SUSPECT);
  CHECK(sus_idx >= 0);
  struct swat3_npc *sus = &sim->npcs[sus_idx];
  sus->armed = 1;
  sus->morale = 1.0f;
  sus->health = 100;
  sus->state = SWAT3_NPC_ENGAGING;
  sus->pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sus->yaw_rad = 0.f;
  sus->fire_cooldown = 0;
  sim->player.health = 0; /* focus AI onto s1 vs s2 */
  s1->pos = (struct swat3_vec3){ 400.f, 0.f, 400.f }; /* far away, not in sight */
  s2->pos = (struct swat3_vec3){ 40.f, 0.f, 0.f };    /* right in front, but Bad Guy team */
  swat3_ai_step(sim);
  CHECK(s2->health == 100 && sus->fire_cooldown == 0);

  /* Restore slot 0 and verify friendly fire -1 vs enemy kill +1. */
  sim->player.health = 100;
  int id_hp = swat3_ballistics_find_ammo(&sim->ballistics, "9mmHP");
  CHECK(id_hp >= 0);
  s1->health = 10;
  swat3_ballistics_apply_hit(sim, -1, s1_idx, id_hp, SWAT3_ZONE_HEAD, 10.f, 1.f,
                             s1->pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->mp.slots[0].bad_kills == 1u && sim->mp.team_score[0] < 0);

  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  /* Free cuffed captive when enemy team member (s2, team 1) steps within 96 units. */
  int host_idx = find_role_npc(sim, SWAT3_ROLE_HOSTAGE);
  CHECK(host_idx >= 0);
  sim->npcs[host_idx].state = SWAT3_NPC_CUFFED;
  sim->npcs[host_idx].pos = (struct swat3_vec3){ 250.f, 0.f, 0.f };
  s2->health = 100;
  s2->state = SWAT3_NPC_IDLE;
  s2->pos = (struct swat3_vec3){ 260.f, 0.f, 0.f };
  swat3_mp_on_restrain(sim, 0, host_idx);
  struct swat3_input_state slots[4] = {0};
  swat3_sim_step_coop(sim, 0xfu, slots, 4);
  CHECK(sim->npcs[host_idx].state == SWAT3_NPC_IDLE);
  CHECK(sim->mp.evacs[0].ticks_left == 0u);

  /* Valid enemy kills raise team_score[0] to max_score=3 and trigger TDM victory. */
  sim->mp.team_score[0] = 2;
  s2->health = 10;
  swat3_ballistics_apply_hit(sim, -1, s2_idx, id_hp, SWAT3_ZONE_HEAD, 10.f, 1.f,
                             s2->pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK((sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER) != 0u);
  CHECK(sim->mp.team_score[0] == 3 && sim->score.mission_complete == 1);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_mp_tdm_time_limit_uses_team_score(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0 && swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_TEAM_DEATHMATCH, 4, 20, 1, 0, 0) == 0);
  sim->mp.slots[0].score = 7;
  sim->mp.slots[2].score = 4;
  sim->mp.slots[3].score = 5;
  sim->mp.team_score[0] = 7;
  sim->mp.team_score[1] = 9;
  for (int tick = 0; tick < 29; tick++)
    swat3_mp_step_tick(sim);
  CHECK((sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER) == 0u);
  swat3_mp_step_tick(sim);
  CHECK((sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER) != 0u);
  CHECK(sim->mp.winner_slot == 3u && sim->score.mission_complete == 1);
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_mp_lms_life_support_penalties_and_ranking(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0 && swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_LAST_MAN_STANDING, 4, 0, 0, 1,
                           SWAT3_MP_FLAG_LIFE_SUPPORT) == 0);
  CHECK(sim->mp.slots[0].lives_left == 2u && sim->mp.slots[1].lives_left == 2u);

  /* Disarm/pacify AI firing during the 2-second Life Support drain check. */
  int sus_idx0 = find_role_npc(sim, SWAT3_ROLE_SUSPECT);
  CHECK(sus_idx0 >= 0);
  sim->npcs[sus_idx0].fire_cooldown = 300;
  sim->npcs[sus_idx0].pos = (struct swat3_vec3){ 600.f, 0.f, 600.f };

  /* Life support drains 1 HP per 30 ticks (1 Hz). */
  struct swat3_input_state slots[4] = {0};
  for (int t = 0; t < 60; t++)
    swat3_sim_step_coop(sim, 0xfu, slots, 4);
  CHECK(sim->mp.match_sec == 2u && sim->mp.slots[0].alive_sec == 2u);
  CHECK(sim->player.health == 98);

  /* Hit noncombatant hostage: -15 HP penalty on shooter in LMS. */
  int id_hp = swat3_ballistics_find_ammo(&sim->ballistics, "9mmHP");
  int host_idx = find_role_npc(sim, SWAT3_ROLE_HOSTAGE);
  int sus_idx = find_role_npc(sim, SWAT3_ROLE_SUSPECT);
  CHECK(id_hp >= 0 && host_idx >= 0 && sus_idx >= 0);
  int hp_before = sim->player.health;
  swat3_ballistics_apply_hit(sim, -1, host_idx, id_hp, SWAT3_ZONE_CHEST, 80.f, 1.f,
                             sim->npcs[host_idx].pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->player.health <= hp_before - 15);

  /* Damaging armed combatant leeches health back under Life Support. */
  int hp_low = sim->player.health;
  sim->npcs[sus_idx].armed = 1;
  sim->npcs[sus_idx].health = 100;
  swat3_ballistics_apply_hit(sim, -1, sus_idx, id_hp, SWAT3_ZONE_CHEST, 80.f, 1.f,
                             sim->npcs[sus_idx].pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim->player.health > hp_low);

  /* Neutralize remaining players & armed suspects -> LMS auto-ends with winner=0. */
  if (sim->npcs[sus_idx].health > 0) {
    sim->npcs[sus_idx].health = 0;
    sim->npcs[sus_idx].state = SWAT3_NPC_INCAPACITATED;
  }
  for (int s = 1; s < 4; s++) {
    int nidx = -1;
    struct swat3_npc *sn = find_slot_npc(sim, s, &nidx);
    CHECK(sn != NULL);
    sim->mp.slots[s].lives_left = 1u;
    sn->health = 10;
    swat3_ballistics_apply_hit(sim, -1, nidx, id_hp, SWAT3_ZONE_HEAD, 10.f, 1.f,
                               sn->pos, (struct swat3_vec3){-1.f, 0.f, 0.f});
  }
  CHECK((sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER) != 0u);
  CHECK(sim->mp.winner_slot == 0u);
  int order[10];
  size_t count = 0u;
  swat3_mp_rank_slots(sim, order, &count);
  CHECK(count == 4u && order[0] == 0);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_mp_coop_assumable_ai_leader_ui_scoreboard_and_debrief(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_net *host = swat3_net_create();
  CHECK(sim && host);
  CHECK(swat3_sim_init(sim, NULL) == 0 && swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_COOP, 5, 0, 0, 0, SWAT3_MP_FLAG_ASSUMABLE_AI) == 0);
  CHECK(swat3_net_host(host, 0, 5, SWAT3_MP_COOP, "synthetic") == 0);

  struct swat3_ui ui;
  struct swat3_settings st;
  struct swat3_canvas cv320, cv640;
  swat3_ui_init(&ui);
  swat3_ui_set_net(&ui, host);
  swat3_settings_defaults(&st);
  CHECK(swat3_canvas_init(&cv320, 320, 240) == 0 && swat3_canvas_init(&cv640, 640, 480) == 0);

  /* Leader succession when slot 0 falls: leader advances to slot 1. */
  CHECK(swat3_mp_element_leader_slot(sim, 0u) == 0);
  CHECK(swat3_ui_active_hud_role(&ui, sim) == SWAT3_HUD_ROLE_OFFICER_LEAD);
  sim->player.health = 0;
  CHECK(swat3_mp_element_leader_slot(sim, 0u) == 1);
  CHECK(swat3_ui_active_hud_role(&ui, sim) == SWAT3_HUD_ROLE_OFFICER);

  /* Downed player in Assumable AI session sees OBSERVE and ASSUME AI in pause menu. */
  ui.screen = SWAT3_UI_MISSION_MENU;
  swat3_ui_render(&ui, sim, &st, &cv640, NULL);
  int assume_idx = -1, observe_idx = -1;
  for (int i = 0; i < ui.nbtns; i++) {
    if (!strcmp(ui.btns[i].label, "ASSUME AI")) assume_idx = ui.btns[i].id;
    if (!strcmp(ui.btns[i].label, "OBSERVE")) observe_idx = ui.btns[i].id;
  }
  CHECK(assume_idx >= 0 && observe_idx >= 0);

  /* Render Mission Menu on 320x240 too and verify OBSERVE & ASSUME AI work. */
  swat3_ui_render(&ui, sim, &st, &cv320, NULL);
  for (int i = 0; i < ui.nbtns; i++) {
    CHECK(ui.btns[i].x >= 0 && ui.btns[i].x + ui.btns[i].w <= 320);
    CHECK(ui.btns[i].y >= 0 && ui.btns[i].y + ui.btns[i].h <= 240);
  }
  /* Activate ASSUME AI via keyboard navigation (RESUME, OPTIONS, ASSUME AI = idx 2). */
  ui.selected_idx = 2;
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_RETURN) == 0);
  CHECK(ui.screen == SWAT3_UI_IN_GAME && ui.local_slot > 0 && ui.mp_observing == 0u);

  /* Toggle Tab scoreboard overlay and render at 320x240 & 640x480. */
  swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_TAB);
  CHECK(ui.scoreboard_open == 1u);
  swat3_ui_render(&ui, sim, &st, &cv320, NULL);
  swat3_ui_render(&ui, sim, &st, &cv640, NULL);

  /* Render DM, TDM, LMS, and 10-Man Career debrief views at both resolutions. */
  const enum swat3_sim_mp_mode modes[4] = {
    SWAT3_SIM_MP_DEATHMATCH, SWAT3_SIM_MP_TEAM_DEATHMATCH,
    SWAT3_SIM_MP_LAST_MAN_STANDING, SWAT3_SIM_MP_COOP
  };
  for (int m = 0; m < 4; m++) {
    uint8_t fl = (modes[m] == SWAT3_SIM_MP_COOP) ? SWAT3_MP_FLAG_CAREER_10 : 0u;
    CHECK(swat3_mp_configure(sim, modes[m], 4, 5, 120, 1, fl) == 0);
    sim->mp.winner_slot = 0u;
    sim->score.mission_complete = 1;
    ui.screen = SWAT3_UI_DEBRIEF;
    swat3_ui_render(&ui, sim, &st, &cv320, NULL);
    swat3_ui_render(&ui, sim, &st, &cv640, NULL);
  }

  swat3_canvas_free(&cv320);
  swat3_canvas_free(&cv640);
  swat3_net_destroy(host);
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int check_objective_snapshot(struct swat3_sim *sim, struct swat3_sim *sim_b,
                                    struct swat3_sim_snapshot *snap)
{
  swat3_sim_compute_score(sim);
  swat3_sim_export_snapshot(sim, snap);
  CHECK(swat3_sim_import_snapshot(sim_b, snap) == 0);
  CHECK(coop_digest(sim_b) == coop_digest(sim));
  return 0;
}

static int test_mp_objectives_across_portal(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim);
  CHECK(swat3_sim_init(sim, NULL) == 0 && swat3_sim_load_mission(sim, "synthetic") == 0);

  /* The portal joins the ground floors. Cell 1 also contains a walkable ledge with no stairs. */
  struct swat3_plane planes[] = {{0.f, 1.f, 0.f, 0.f}, {0.f, 1.f, 0.f, 128.f}};
  struct swat3_vec3 verts[] = {
    {-512.f, 0.f, -256.f}, {-512.f, 0.f, 256.f},
    {512.f, 0.f, 256.f}, {512.f, 0.f, -256.f},
    {192.f, 128.f, -80.f}, {192.f, 128.f, 80.f},
    {352.f, 128.f, 80.f}, {352.f, 128.f, -80.f}
  };
  uint32_t indices[] = {0, 1, 2, 3, 4, 5, 6, 7};
  struct swat3_scn_poly polys[] = {
    {.num_verts = 4, .first_corner = 0, .plane_idx = 0, .alpha = 255u},
    {.num_verts = 4, .first_corner = 4, .plane_idx = 1, .alpha = 255u}
  };
  struct swat3_scn_kv bomb_kv[][2] = {
    {{.key = "classname", .val = "mp_bomb_spawn"}, {.key = "origin", .val = "272 128 0"}},
    {{.key = "classname", .val = "mp_bomb_spawn"}, {.key = "origin", .val = "96 0 0"}}
  };
  struct swat3_scn_entity entities[] = {
    {.model_idx = -1, .nkv = 2, .kv = bomb_kv[0]},
    {.model_idx = -1, .nkv = 2, .kv = bomb_kv[1]}
  };
  const struct swat3_scn saved_scn = sim->scn;
  sim->scn = (struct swat3_scn){
    .nplanes = 2, .planes = planes, .npolys = 2, .polys = polys,
    .nverts = 8, .verts = verts, .ncorners = 8, .indices = indices,
    .nentities = 2, .entities = entities
  };
  sim->loaded = 1;
  sim->player.pos = (struct swat3_vec3){-128.f, 0.f, 0.f};
  swat3_sa_init(&sim->sa);
  CHECK(swat3_sa_add_cell(&sim->sa, "start", (struct swat3_vec3){-512.f, -10.f, -256.f},
                          (struct swat3_vec3){0.f, 192.f, 256.f}, 1.f, 20.f, 0.2f) == 0);
  CHECK(swat3_sa_add_cell(&sim->sa, "bombs", (struct swat3_vec3){0.f, -10.f, -256.f},
                          (struct swat3_vec3){512.f, 192.f, 256.f}, 1.f, 20.f, 0.2f) == 1);
  CHECK(swat3_sa_add_portal(&sim->sa, 0, 1, -1, 1.f, (struct swat3_vec3){0}) == 0);

  struct swat3_vec3 ledge = {272.f, 128.f, 0.f};
  CHECK(swat3_sim_walk_ai(sim, &ledge, 0.f, 0.f, 0.f) && ledge.y == 128.f);
  CHECK(swat3_sa_cell_at(&sim->sa, ledge) == 1);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_RAPID_DEPLOYMENT, 2, 0, 0, 0, 0) == 0);
  CHECK(sim->mp.obj.nbombs == 1u);
  const struct swat3_vec3 bomb = sim->mp.obj.bomb_pos[0];
  CHECK(bomb.x == 96.f && bomb.y == 0.f && bomb.z == 0.f);

  /* Move the height change to the portal and leave a valid bomb on the start side. */
  verts[2].x = verts[3].x = 0.f;
  verts[4].x = verts[5].x = 0.f;
  sim->sa.cells[0].bmax.y = 64.f;
  sim->sa.cells[1].bmin.y = 100.f;
  sim->sa.portals[0].pos.y = 128.f;
  bomb_kv[1][1].val = "-256 0 0";
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_RAPID_DEPLOYMENT, 2, 0, 0, 0, 0) == 0);
  CHECK(sim->mp.obj.nbombs == 1u);
  CHECK(sim->mp.obj.bomb_pos[0].x == -256.f && sim->mp.obj.bomb_pos[0].y == 0.f &&
        sim->mp.obj.bomb_pos[0].z == 0.f);

  bomb_kv[0][0].val = "mp_case_spawn";
  bomb_kv[0][1].val = "-48 0 0";
  bomb_kv[1][0].val = "mp_case_goal";
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_SMASH_AND_GRAB, 2, 0, 0, 0, 0) == 0);
  struct swat4_mp_obj_state *obj = &sim->mp.obj;
  struct swat3_npc *carrier = find_slot_npc(sim, 1, NULL);
  CHECK(carrier && obj->case_pos.x == -48.f && obj->goal_pos.x == -256.f);
  carrier->pos = obj->case_pos;
  swat3_mp_step_tick(sim);
  CHECK(obj->case_carrier == 1u);

  /* Invalidate the carrier while keeping the home floor and disconnected ledge. */
  sim->scn.nentities = 0u;
  swat3_sa_init(&sim->sa);
  carrier->pos.x = NAN;
  swat3_mp_on_incap(sim, 0, 1, -1);
  CHECK(obj->case_carrier == 0xffu);
  struct swat3_vec3 dropped = obj->case_pos;
  CHECK(swat3_sim_walk_ai(sim, &dropped, 0.f, 0.f, 0.f));
  CHECK(hypotf(obj->case_pos.x - obj->goal_pos.x, obj->case_pos.z - obj->goal_pos.z) > 96.f);
  CHECK(obj->case_pos.y == 0.f);

  sim->scn = saved_scn;
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_swat4_objective_modes(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim *sim_b = calloc(1, sizeof *sim_b);
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(sim && sim_b && snap);
  CHECK(swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_init(sim_b, NULL) == 0);
  struct swat3_mp_state *mp = &sim->mp;
  struct swat4_mp_obj_state *obj = &mp->obj;

  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_BARRICADED_SUSPECTS, 6, 4, 0, 0, 0) == 0);
  swat3_mp_on_incap(sim, 0, 3, -1);
  CHECK(mp->slots[0].score == 1 && mp->team_score[0] == 1);
  swat3_mp_on_incap(sim, 0, 1, -1);
  CHECK(mp->slots[0].score == -2 && mp->team_score[0] == -2);
  struct swat3_npc *target = find_slot_npc(sim, 4, NULL);
  CHECK(target);
  target->pos = sim->player.pos;
  target->inj.gas_ticks = 30u;
  CHECK(swat3_mp_on_use_tick(sim, 0) == 1);
  CHECK(mp->slots[0].score == 3 && mp->team_score[0] == 3);
  CHECK(mp->slots[4].respawn_ticks == SWAT3_MP_RESPAWN_TICKS);
  CHECK(target->state == SWAT3_NPC_CUFFED && target->stun_sec == 0.f);
  CHECK(swat3_mp_on_arrest_slot(sim, 0, 4) == -1);
  for (int tick = 0; tick < 3; tick++) {
    swat3_mp_step_tick(sim);
    CHECK(swat3_mp_on_use_tick(sim, 0) == 0);
  }
  CHECK(mp->slots[0].score == 3 && mp->team_score[0] == 3);
  CHECK(check_objective_snapshot(sim, sim_b, snap) == 0);
  CHECK(!(mp->flags & SWAT3_MP_FLAG_MATCH_OVER));
  swat3_mp_on_incap(sim, 0, 5, -1);
  CHECK((mp->flags & SWAT3_MP_FLAG_MATCH_OVER) && obj->winner_team == 0u);

  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_BARRICADED_SUSPECTS, 6, 4, 1, 0, 0) == 0);
  for (int tick = 0; tick < 30; tick++)
    swat3_mp_step_tick(sim);
  CHECK((mp->flags & SWAT3_MP_FLAG_MATCH_OVER) && obj->winner_team == 0xffu);

  /* VIP escape, capture and rescue, and the three outcomes of killing the VIP. */
  for (int scenario = 0; scenario < 4; scenario++) {
    CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
    CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_VIP_ESCORT, 4, 0, 0, 0, 0) == 0);
    CHECK(mp->time_limit_s == SWAT4_MP_DEFAULT_TIME_LIMIT_S);
    if (scenario == 1)
      obj->vip_slot = 0u;
    int vip = obj->vip_slot;
    CHECK(vip < 2 && mp->slots[vip].team == 0u);
    struct swat3_npc *swat = find_slot_npc(sim, 1, NULL);
    struct swat3_npc *suspect = find_slot_npc(sim, 2, NULL);
    CHECK(swat && suspect);
    struct swat3_vec3 *vip_pos = vip == 0 ? &sim->player.pos : &swat->pos;
    struct swat3_vec3 *rescuer_pos = vip == 0 ? &swat->pos : &sim->player.pos;
    if (scenario == 0) {
      *vip_pos = obj->goal_pos;
      swat3_mp_step_tick(sim);
      CHECK(obj->vip_state == SWAT4_MP_VIP_ESCAPED && mp->team_score[0] == 10);
      CHECK((mp->flags & SWAT3_MP_FLAG_MATCH_OVER) && obj->winner_team == 0u);
      continue;
    }

    if (scenario != 3) {
      suspect->pos = *vip_pos;
      CHECK(swat3_mp_on_use_tick(sim, 2) == 1);
      CHECK(obj->vip_state == SWAT4_MP_VIP_CAPTURED && obj->vip_hold_ticks == 3600u);
      CHECK(mp->slots[2].score == 10 && mp->team_score[1] == 10);
      CHECK(swat3_mp_on_arrest_slot(sim, 2, vip) == -1);
      CHECK(mp->slots[2].score == 10 && mp->slots[vip].respawn_ticks == 0u);
    }
    if (scenario == 1) {
      struct swat3_input_state move = {0};
      move.move_y = 1.f;
      struct swat3_vec3 before = sim->player.pos;
      CHECK(swat3_mp_slot_restrained(sim, 0) == 1);
      swat3_sim_step(sim, &move);
      CHECK(sim->player.pos.x == before.x && sim->player.pos.y == before.y &&
            sim->player.pos.z == before.z);
      CHECK(check_objective_snapshot(sim, sim_b, snap) == 0);
      *rescuer_pos = *vip_pos;
      CHECK(swat3_mp_on_use_tick(sim, 1 - vip) == 1);
      CHECK(obj->vip_state == SWAT4_MP_VIP_FREE && obj->vip_hold_ticks == 0u);
      CHECK(mp->slots[1 - vip].score == 10 && mp->team_score[0] == 10);
      CHECK(swat3_mp_slot_restrained(sim, 0) == 0);
      swat3_sim_step(sim, &move);
      CHECK(sim->player.pos.x != before.x || sim->player.pos.z != before.z);
      suspect->pos = sim->player.pos;
      CHECK(swat3_mp_on_use_tick(sim, 2) == 1);
      swat3_mp_step_tick(sim);
      CHECK(obj->vip_state == SWAT4_MP_VIP_CAPTURED && obj->vip_hold_ticks == 3599u);
    } else if (scenario == 2) {
      for (int tick = 0; tick < 3599; tick++)
        swat3_mp_step_tick(sim);
      CHECK(obj->vip_state == SWAT4_MP_VIP_CAPTURED && obj->vip_hold_ticks == 1u);
      swat3_mp_step_tick(sim);
      CHECK(obj->vip_state == SWAT4_MP_VIP_EXEC_READY && obj->vip_hold_ticks == 0u);
    }
    swat3_mp_on_incap(sim, scenario == 3 ? 1 - vip : 2, vip, -1);
    CHECK(obj->vip_state == SWAT4_MP_VIP_KILLED);
    CHECK((mp->flags & SWAT3_MP_FLAG_MATCH_OVER) && obj->winner_team == (scenario == 1 ? 0u : 1u));
  }

  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_RAPID_DEPLOYMENT, 4, 0, 0, 0, 0) == 0);
  CHECK(mp->time_limit_s == SWAT4_MP_DEFAULT_TIME_LIMIT_S);
  CHECK(obj->nbombs >= 3u && obj->bombs_defused == 0u);
  struct swat3_npc *second_swat = find_slot_npc(sim, 1, NULL);
  CHECK(second_swat);
  sim->player.pos = obj->bomb_pos[0];
  second_swat->pos = obj->bomb_pos[0];
  CHECK(swat3_mp_on_use_tick(sim, 0) == 1);
  CHECK(swat3_mp_on_use_tick(sim, 1) == 1);
  CHECK(obj->bomb_defuse_ticks[0] == 1u);
  swat3_mp_step_tick(sim);
  swat3_mp_step_tick(sim);
  CHECK(obj->bomb_defuse_ticks[0] == 0u);
  for (unsigned b = 0; b < obj->nbombs; b++) {
    sim->player.pos = obj->bomb_pos[b];
    for (int tick = 0; tick < 149; tick++) {
      CHECK(swat3_mp_on_use_tick(sim, 0) == 1);
      swat3_mp_step_tick(sim);
    }
    CHECK(obj->bombs_defused == b && obj->bomb_defuse_ticks[b] == 149u);
    CHECK(swat3_mp_on_use_tick(sim, 0) == 1);
    swat3_mp_step_tick(sim);
    CHECK(obj->bombs_defused == b + 1u && (obj->bomb_defused_mask & (1u << b)));
    CHECK(mp->slots[0].score == 10 * (int)(b + 1u) && mp->team_score[0] == mp->slots[0].score);
    if (b == 0u)
      CHECK(check_objective_snapshot(sim, sim_b, snap) == 0);
  }
  CHECK((mp->flags & SWAT3_MP_FLAG_MATCH_OVER) && obj->winner_team == 0u);

  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_RAPID_DEPLOYMENT, 2, 0, 0, 0, 0) == 0);
  struct swat3_npc *opponent = find_slot_npc(sim, 1, NULL);
  CHECK(opponent);
  opponent->human_controlled = 1;
  opponent->pos = (struct swat3_vec3){-160.f, 0.f, 0.f};
  sim->player.pos = (struct swat3_vec3){0};
  sim->player.yaw_rad = 0.f;
  sim->ndoors = 1;
  sim->doors[0] = (struct swat3_door){
    .submodel_idx = -1, .hinge = {64.f, 0.f, -16.f}, .latch = {64.f, 0.f, 16.f},
    .max_deg = 90.f
  };
  obj->nbombs = 1u;
  obj->bomb_pos[0] = (struct swat3_vec3){0.f, 0.f, 64.f};
  const struct swat3_input_state use = {.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_USE)};
  swat3_sim_step(sim, &use);
  CHECK(sim->doors[0].target_deg == 90.f && sim->doors[0].open_deg > 0.f);
  CHECK(obj->bombs_defused == 0u && obj->bomb_defuse_ticks[0] == 0u);
  sim->player.yaw_rad = atan2f(1.f, 0.f);
  for (unsigned tick = 0; tick < SWAT4_MP_BOMB_DEFUSE_TICKS; tick++)
    swat3_sim_step(sim, &use);
  CHECK(obj->bombs_defused == 1u && (obj->bomb_defused_mask & 1u));

  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_RAPID_DEPLOYMENT, 4, 0, 1, 0, 0) == 0);
  for (int tick = 0; tick < 30; tick++)
    swat3_mp_step_tick(sim);
  CHECK(obj->bombs_defused < obj->nbombs);
  CHECK((mp->flags & SWAT3_MP_FLAG_MATCH_OVER) && obj->winner_team == 1u);

  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_SMASH_AND_GRAB, 4, 0, 60, 0, 0) == 0);
  struct swat3_npc *carrier = find_slot_npc(sim, 2, NULL);
  struct swat3_npc *other_suspect = find_slot_npc(sim, 3, NULL);
  CHECK(carrier && other_suspect);
  carrier->human_controlled = 1;
  struct swat3_vec3 case_start = obj->case_pos;
  sim->player.pos = case_start;
  carrier->pos = other_suspect->pos = obj->goal_pos;
  swat3_mp_step_tick(sim);
  CHECK(obj->case_carrier == 0xffu);
  CHECK(!other_suspect->human_controlled);
  other_suspect->pos = case_start;
  swat3_mp_step_tick(sim);
  CHECK(obj->case_carrier == 0xffu);
  carrier->pos = case_start;
  swat3_mp_step_tick(sim);
  CHECK(obj->case_carrier == 2u);
  carrier->pos.y += 32.f;
  swat3_mp_step_tick(sim);
  CHECK(obj->case_pos.x == carrier->pos.x && obj->case_pos.y == carrier->pos.y &&
        obj->case_pos.z == carrier->pos.z);
  CHECK(check_objective_snapshot(sim, sim_b, snap) == 0);

  carrier->pos.y += 16.f;
  swat3_mp_on_incap(sim, 0, 2, -1);
  CHECK(obj->case_carrier == 0xffu && obj->case_pos.x == carrier->pos.x &&
        obj->case_pos.z == carrier->pos.z && fabsf(obj->case_pos.y - case_start.y) < 1.f);
  other_suspect->pos = sim->player.pos;
  other_suspect->inj.gas_ticks = 30u;
  CHECK(swat3_mp_on_use_tick(sim, 0) == 1);
  CHECK(mp->time_limit_s - mp->match_sec == 30);
  CHECK(!(mp->flags & SWAT3_MP_FLAG_MATCH_OVER));
  mp->match_sec = mp->time_limit_s - 1u;
  for (int tick = 0; tick < 30; tick++)
    swat3_mp_step_tick(sim);
  CHECK((mp->flags & SWAT3_MP_FLAG_MATCH_OVER) && obj->winner_team == 0u);

  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_SMASH_AND_GRAB, 4, 0, 0, 0, 0) == 0);
  CHECK(mp->time_limit_s == SWAT4_MP_DEFAULT_TIME_LIMIT_S);
  carrier = find_slot_npc(sim, 2, NULL);
  CHECK(carrier);
  carrier->human_controlled = 1;
  carrier->pos = obj->case_pos;
  swat3_mp_step_tick(sim);
  CHECK(obj->case_carrier == 2u);
  carrier->pos = obj->goal_pos;
  swat3_mp_step_tick(sim);
  CHECK(mp->slots[2].score == 10 && mp->team_score[1] == 10);
  CHECK((mp->flags & SWAT3_MP_FLAG_MATCH_OVER) && obj->winner_team == 1u);

  swat3_sim_shutdown(sim_b);
  swat3_sim_shutdown(sim);
  free(snap);
  free(sim_b);
  free(sim);
  return 0;
}

static int test_lan_discovery_all_modes_and_dedup(void)
{
  int udp = socket(AF_INET, SOCK_DGRAM, 0);
  CHECK(udp >= 0);
  int yes = 1;
  (void)setsockopt(udp, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
  int uflags = fcntl(udp, F_GETFL, 0);
  CHECK(uflags >= 0 && fcntl(udp, F_SETFL, uflags | O_NONBLOCK) == 0);
  struct sockaddr_in sa = {0};
  sa.sin_family = AF_INET;
  sa.sin_port = 0;
  sa.sin_addr.s_addr = htonl(INADDR_ANY);
  CHECK(bind(udp, (struct sockaddr *)&sa, sizeof sa) == 0);
  socklen_t slen = sizeof sa;
  CHECK(getsockname(udp, (struct sockaddr *)&sa, &slen) == 0);
  uint16_t udp_port = ntohs(sa.sin_port);
  CHECK(udp_port > 0u);

  for (int m = 0; m < SWAT3_MP_MODE_COUNT; m++) {
    struct swat3_net_lan_beacon b = {0};
    snprintf(b.server_name, sizeof b.server_name, "SWAT3 %s",
             swat3_net_gamemode_name((enum swat3_mp_gamemode)m));
    snprintf(b.map_name, sizeof b.map_name, "synthetic");
    b.tcp_port = (uint16_t)(24000 + m);
    b.cur_players = 1;
    b.max_players = 10;
    b.gamemode = (uint8_t)m;
    CHECK(swat3_net_lan_send_beacon(udp_port, &b) == 0);

    struct swat3_net_lan_beacon got = {0};
    char ip[SWAT3_NET_IPV4_TEXT] = "";
    int rc = -1;
    for (int tries = 0; tries < 10; tries++) {
      struct pollfd pfd = {.fd = udp, .events = POLLIN};
      if (poll(&pfd, 1, 100) <= 0)
        continue;
      while (swat3_net_lan_recv_beacon(udp, &got, ip, sizeof ip) == 0) {
        if (got.tcp_port == b.tcp_port) {
          rc = 0;
          break;
        }
      }
      if (rc == 0)
        break;
    }
    CHECK(rc == 0 && got.gamemode == b.gamemode && got.max_players == b.max_players);
    CHECK(got.cur_players == b.cur_players && strcmp(got.map_name, b.map_name) == 0 &&
          strcmp(got.server_name, b.server_name) == 0);
    while (swat3_net_lan_recv_beacon(udp, &got, ip, sizeof ip) == 0) {}
  }
  close(udp);

  /* Now bind cli LAN browser on udp_port and verify local-IP deduplication. */
  struct swat3_net *cli = swat3_net_create();
  CHECK(cli != NULL);
  (void)swat3_net_lan_poll(cli, 1, udp_port, 1000u);
  struct swat3_net_lan_beacon b = {
    .server_name = "Dedup Host", .map_name = "synthetic",
    .tcp_port = 24555u, .cur_players = 2u, .max_players = 10u,
    .gamemode = SWAT3_MP_TEAM_DEATHMATCH
  };
  CHECK(swat3_net_lan_send_beacon(udp_port, &b) == 0);
  CHECK(swat3_net_lan_send_beacon(udp_port, &b) == 0);
  size_t count = 0u;
  const struct swat3_net_lan_host *hosts = NULL;
  for (int tries = 0; tries < 20; tries++) {
    (void)swat3_net_lan_poll(cli, 1, udp_port, 1050u + (uint32_t)(tries * 10));
    hosts = swat3_net_lan_hosts(cli, &count);
    if (count > 0u)
      break;
    struct timespec ts = {0, 2000000L};
    nanosleep(&ts, NULL);
  }
  CHECK(hosts && count == 1u && hosts[0].beacon.tcp_port == 24555u);
  CHECK(hosts[0].beacon.gamemode == SWAT3_MP_TEAM_DEATHMATCH);

  swat3_net_destroy(cli);
  return 0;
}

static void fill_deterministic_10p_inputs(uint64_t tick, struct swat3_input_state out[10])
{
  memset(out, 0, 10u * sizeof out[0]);
  for (int s = 0; s < 10; s++) {
    uint64_t phase = (tick + (uint64_t)s * 17u) % 60u;
    out[s].move_y = (phase < 30u) ? 1.0f : -0.5f;
    out[s].move_x = (phase % 20u < 10u) ? 0.5f : -0.5f;
    out[s].look_dx = (phase % 15u == 0u) ? 0.25f : 0.f;
    if ((tick + (uint64_t)s) % 97u == 0u)
      out[s].actions |= SWAT3_ACT_EXT_CROUCH;
    if ((tick + (uint64_t)s) % 41u < 15u)
      out[s].actions |= SWAT3_ACTION_BIT(SWAT3_ACTION_RUN);
  }
}

static int test_soak_10p_54000_ticks(void)
{
  struct swat3_sim *a = calloc(1, sizeof *a);
  struct swat3_sim *b = calloc(1, sizeof *b);
  CHECK(a && b);
  CHECK(swat3_sim_init(a, NULL) == 0 && swat3_sim_load_mission(a, "synthetic") == 0);
  CHECK(swat3_sim_init(b, NULL) == 0 && swat3_sim_load_mission(b, "synthetic") == 0);
  CHECK(swat3_mp_configure(a, SWAT3_SIM_MP_DEATHMATCH, 10, 0, 0, 0, 0) == 0);
  CHECK(swat3_mp_configure(b, SWAT3_SIM_MP_DEATHMATCH, 10, 0, 0, 0, 0) == 0);

  struct swat3_input_state slots[10];
  for (uint64_t t = 1u; t <= 54000u; t++) {
    fill_deterministic_10p_inputs(t, slots);
    swat3_sim_step_coop(a, 0x3ffu, slots, 10);
    swat3_sim_step_coop(b, 0x3ffu, slots, 10);
  }
  CHECK(a->tick == 54000u && b->tick == 54000u);
  CHECK(a->mp.match_sec == 1800u && a->mp.active_slots == 10u);
  CHECK(isfinite(a->player.pos.x) && isfinite(a->player.pos.z));
  CHECK(coop_digest(a) == coop_digest(b));

  swat3_sim_shutdown(a);
  swat3_sim_shutdown(b);
  free(a);
  free(b);
  return 0;
}

static int test_host_accept_budget(void)
{
  struct swat3_net *host = swat3_net_create();
  CHECK(host != NULL);
  CHECK(swat3_net_host(host, 0, 2, SWAT3_MP_COOP, "synthetic") == 0);
  struct sockaddr_in addr = {.sin_family = AF_INET,
                             .sin_port = htons(swat3_net_bound_port(host)),
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  int clients[SWAT3_NET_MAX_PLAYERS];
  for (size_t i = 0; i < SWAT3_NET_MAX_PLAYERS; i++) {
    clients[i] = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(clients[i] >= 0);
    CHECK(connect(clients[i], (struct sockaddr *)&addr, sizeof addr) == 0);
  }

  struct swat3_input_state input = {0};
  struct swat3_net_frame frame;
  char byte;
  struct pollfd rejected = {.fd = clients[1], .events = POLLIN};
  struct pollfd last = {.fd = clients[SWAT3_NET_MAX_PLAYERS - 1], .events = POLLIN};
  CHECK(swat3_net_step_tick(host, 1, &input, 0, &frame) == 0);
  CHECK(poll(&rejected, 1, 100) == 1 && recv(rejected.fd, &byte, 1, MSG_DONTWAIT) == 0);
  CHECK(poll(&last, 1, 20) == 0);
  CHECK(swat3_net_step_tick(host, 2, &input, 0, &frame) == 0);
  CHECK(poll(&last, 1, 100) == 1 && recv(last.fd, &byte, 1, MSG_DONTWAIT) == 0);

  for (size_t i = 0; i < SWAT3_NET_MAX_PLAYERS; i++)
    close(clients[i]);
  swat3_net_destroy(host);
  return 0;
}

static int test_reject_v16_client_hello(void)
{
  struct swat3_net *host = swat3_net_create();
  CHECK(host && swat3_net_host(host, 0, 3, SWAT3_MP_VIP_ESCORT, "synthetic") == 0);
  struct sockaddr_in addr = {.sin_family = AF_INET,
                             .sin_port = htons(swat3_net_bound_port(host)),
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  int client = socket(AF_INET, SOCK_STREAM, 0);
  CHECK(client >= 0);
  CHECK(connect(client, (struct sockaddr *)&addr, sizeof addr) == 0);

  const uint64_t magic = UINT64_C(0x5357415433430010);
  uint8_t hello[28] = {0};
  for (unsigned i = 0; i < sizeof magic; i++)
    hello[i] = (uint8_t)(magic >> (8u * i));
  size_t sent = 0;
  while (sent < sizeof hello) {
    ssize_t n = send(client, hello + sent, sizeof hello - sent, 0);
    if (n < 0 && errno == EINTR)
      continue;
    CHECK(n > 0);
    sent += (size_t)n;
  }
  struct swat3_input_state input = {0};
  struct swat3_net_frame frame;
  struct pollfd rejected = {.fd = client, .events = POLLIN};
  char byte;
  int disconnected = 0;
  for (int i = 0; i < 10 && !disconnected; i++) {
    CHECK(swat3_net_step_tick(host, (uint32_t)(i + 1), &input, 0, &frame) == 0);
    CHECK(frame.active_mask == 1u);
    int ready = poll(&rejected, 1, 2);
    if (ready < 0 && errno == EINTR)
      continue;
    CHECK(ready >= 0);
    if (ready > 0)
      disconnected = recv(client, &byte, 1, MSG_DONTWAIT) == 0;
  }
  CHECK(disconnected);

  close(client);
  swat3_net_destroy(host);
  return 0;
}

static int run_tcp_10p_soak(unsigned input_buffer)
{
  struct swat3_net *host = swat3_net_create();
  struct swat3_net *cli[9] = {0};
  struct swat3_sim *hsim = calloc(1, sizeof *hsim);
  struct swat3_sim *csim[9] = {0};
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(host && hsim && snap);
  for (int c = 0; c < 9; c++) {
    cli[c] = swat3_net_create();
    csim[c] = calloc(1, sizeof *csim[c]);
    CHECK(cli[c] && csim[c] && swat3_sim_init(csim[c], NULL) == 0);
  }

  CHECK(swat3_sim_init(hsim, NULL) == 0 && swat3_sim_load_mission(hsim, "synthetic") == 0);
  CHECK(swat3_mp_configure(hsim, SWAT3_SIM_MP_TEAM_DEATHMATCH, 10, 25, 300, 0, 0) == 0);

  /* Advance host 4 ticks prior to join so late-join snapshot carries non-zero state. */
  struct swat3_input_state pre[10];
  for (uint64_t t = 1u; t <= 4u; t++) {
    fill_deterministic_10p_inputs(t, pre);
    swat3_sim_step_coop(hsim, 1u, pre, 10);
  }

  CHECK(swat3_net_host_buffered(host, 0, 10, SWAT3_MP_TEAM_DEATHMATCH, "synthetic",
                                input_buffer) == 0);
  const uint16_t port = swat3_net_bound_port(host);
  CHECK(port > 0u);

  swat3_sim_export_snapshot(hsim, snap);
  swat3_net_set_host_snapshot(host, snap, sizeof *snap);

  for (int c = 0; c < 9; c++)
    CHECK(swat3_net_join(cli[c], "127.0.0.1", port) == 0);

  const uint32_t full_mask = 0x3ffu;
  int joined_all = 0;
  for (int step = 0; step < 360; step++) {
    uint64_t lock_tick = hsim->tick + 1u;
    uint64_t h_pre = coop_digest(hsim);
    struct swat3_input_state ins[10];
    fill_deterministic_10p_inputs(lock_tick, ins);

    for (int c = 0; c < 9; c++)
      CHECK(swat3_net_client_send(cli[c], step == 0 ? 1u : csim[c]->tick + 1u, &ins[c + 1]) == 0);

    struct swat3_net_frame hf = {0};
    CHECK(swat3_net_step_tick(host, lock_tick, &ins[0], h_pre, &hf) == 0);
    if (step == 0)
      CHECK(hf.active_mask == full_mask && swat3_net_connected_peers(host) == 9);

    struct swat3_input_state h_slots[10] = {0};
    for (int s = 0; s < 10; s++) {
      h_slots[s].actions = hf.slots[s].actions;
      h_slots[s].move_x  = hf.slots[s].move_x;
      h_slots[s].move_y  = hf.slots[s].move_y;
      h_slots[s].look_dx = hf.slots[s].look_dx;
      h_slots[s].look_dy = hf.slots[s].look_dy;
    }
    swat3_sim_step_coop(hsim, hf.active_mask, h_slots, 10);

    for (int c = 0; c < 9; c++) {
      struct swat3_net_frame cf = {0};
      CHECK(swat3_net_client_recv(cli[c], &cf) == 0);
      if (swat3_net_pop_join_snapshot(cli[c], snap, sizeof *snap) > 0) {
        CHECK(swat3_sim_import_snapshot(csim[c], snap) == 0);
        CHECK(csim[c]->mp.gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH);
        CHECK(csim[c]->mp.active_slots == 10u);
        joined_all++;
      }
      CHECK(coop_digest(csim[c]) == cf.state_hash);
      struct swat3_input_state c_slots[10] = {0};
      for (int s = 0; s < 10; s++) {
        c_slots[s].actions = cf.slots[s].actions;
        c_slots[s].move_x  = cf.slots[s].move_x;
        c_slots[s].move_y  = cf.slots[s].move_y;
        c_slots[s].look_dx = cf.slots[s].look_dx;
        c_slots[s].look_dy = cf.slots[s].look_dy;
      }
      swat3_sim_step_coop(csim[c], cf.active_mask, c_slots, 10);
      CHECK(coop_digest(csim[c]) == coop_digest(hsim));
    }
  }
  CHECK(joined_all == 9);

  for (int c = 0; c < 9; c++) {
    swat3_sim_shutdown(csim[c]);
    free(csim[c]);
    swat3_net_destroy(cli[c]);
  }
  swat3_sim_shutdown(hsim);
  free(hsim);
  free(snap);
  swat3_net_destroy(host);
  return 0;
}

static int test_d009_sp_invariance(void)
{
  struct swat3_sim *a = calloc(1, sizeof *a);
  struct swat3_sim *b = calloc(1, sizeof *b);
  CHECK(a && b);
  CHECK(swat3_sim_init(a, NULL) == 0 && swat3_sim_load_mission(a, "synthetic") == 0);
  CHECK(swat3_sim_init(b, NULL) == 0 && swat3_sim_load_mission(b, "synthetic") == 0);
  CHECK(a->mp.active_slots == 0u && b->mp.active_slots == 0u);

  for (int t = 0; t < 120; t++) {
    struct swat3_input_state in = {
      .actions = (t % 30 == 0) ? SWAT3_ACTION_BIT(SWAT3_ACTION_RUN) : 0u,
      .move_y = 1.0f, .move_x = (t % 20 < 10) ? 0.4f : -0.4f
    };
    swat3_sim_step(a, &in);
    swat3_sim_step(b, &in);
  }
  CHECK(a->mp.active_slots == 0u && sp_digest(a) == sp_digest(b));
  swat3_sim_shutdown(a);
  swat3_sim_shutdown(b);
  free(a);
  free(b);
  return 0;
}

static int test_owner_data(void)
{
  const char *gd = getenv("SWAT3_TEST_GAMEDATA");
  if (!gd || !*gd)
    return 77;

  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, gd) == 0);
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, vfs) == 0 && sim->mp_cat);

  /* Retail mpmodels.dat / MPModelArmor verification. */
  CHECK(sim->mp_cat->nmodels == 10u);
  int seen_good = 0, seen_bad = 0;
  for (size_t i = 0; i < sim->mp_cat->nmodels; i++) {
    const struct swat3_mp_model_def *m = swat3_mp_model_get(sim->mp_cat, i);
    CHECK(m && m->id[0] && m->armor_class[0]);
    CHECK(m->speed_mult >= 0.85f && m->speed_mult <= 1.20f);
    CHECK(swat3_ballistics_find_armor(&sim->ballistics, m->armor_class) >= 0);
    if (m->goodguy) seen_good++; else seen_bad++;
  }
  CHECK(seen_good == 5 && seen_bad == 5);

  /* Retail CustomChat.dat categories 20..24 + round-trip atomic save. */
  for (int c = SWAT3_CUSTOM_CHAT_CAT_MIN; c <= SWAT3_CUSTOM_CHAT_CAT_MAX; c++) {
    const struct swat3_custom_chat_entry *e = swat3_mp_custom_chat_get(sim->mp_cat, c, 1);
    CHECK(e && e->valid && e->menu_text[0] && e->chat_text[0]);
  }
  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/srv/storage/tmp";
  char chat_path[256];
  snprintf(chat_path, sizeof chat_path, "%s/swat3-owner-customchat-%ld.dat", tmp, (long)getpid());
  CHECK(swat3_mp_custom_chat_save(sim->mp_cat, chat_path) == 0);
  remove(chat_path);

  /* Retail 10-Man Career 7-node graph: resolve, win/lose transitions, and load every scenario. */
  CHECK(sim->mp_cat->has_career_graph && sim->mp_cat->career_graph.nnodes == 7u);
  size_t cur = swat3_mp_career_start_node(sim->mp_cat);
  int steps = 0;
  for (int hop = 0; hop < 10; hop++) {
    size_t next_node = 0u;
    int outcome = 0;
    CHECK(swat3_mp_career_step_node(sim->mp_cat, cur, 1, &next_node, &outcome) == 0);
    steps++;
    if (outcome == 1)
      break;
    CHECK(outcome == 0 && next_node < sim->mp_cat->career_graph.nnodes);
    cur = next_node;
  }
  CHECK(steps >= 1);

  size_t lose_next = 0u;
  int lose_out = 0;
  CHECK(swat3_mp_career_step_node(sim->mp_cat, swat3_mp_career_start_node(sim->mp_cat),
                                  0, &lose_next, &lose_out) == 0);
  CHECK(lose_out == -1);

  for (size_t n = 0; n < sim->mp_cat->career_graph.nnodes; n++) {
    int sc_idx = swat3_mp_career_scenario_index(sim, n);
    CHECK(sc_idx >= 0 && (size_t)sc_idx < sim->nscenario_defs);
    CHECK(swat3_sim_load_scenario(sim, sim->scenario_defs[sc_idx].vpath, 0, 0) == 0);
    CHECK(swat3_mp_configure(sim, SWAT3_SIM_MP_COOP, 10, 0, 0, 0, SWAT3_MP_FLAG_CAREER_10) == 0);
    CHECK(sim->mp.active_slots == 10u);
  }

  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(vfs);
  return 0;
}

static int test_voip_mulaw_and_loopback(void)
{
  const int16_t values[] = {-30000, -8000, -500, 0, 500, 8000, 30000};
  int decoded[sizeof values / sizeof values[0]];
  for (size_t i = 0; i < sizeof values / sizeof values[0]; i++) {
    decoded[i] = swat3_voip_mulaw_decode(swat3_voip_mulaw_encode(values[i]));
    if (values[i] < 0) CHECK(decoded[i] < 0);
    else if (values[i] > 0) CHECK(decoded[i] > 0);
    else CHECK(abs(decoded[i]) <= 8);
    if (i > 0) CHECK(decoded[i] >= decoded[i - 1]);
  }

  struct swat3_voip *host = swat3_voip_open(29761, 0, NULL, 1);
  if (!host) return 0;
  struct swat3_voip *client = swat3_voip_open(29761, 1, "127.0.0.1", 0);
  if (!client) {
    swat3_voip_close(host);
    return 0;
  }
  int16_t frame[160] = {0}, received[160];
  uint8_t slot = 0;
  int sent_unregistered = swat3_voip_send_pcm(client, frame, 160);
  swat3_voip_allow_slot(host, 1, htonl(INADDR_LOOPBACK), 0x12345678u);
  swat3_voip_set_token(client, 0xdeadbeefu);
  CHECK(swat3_voip_send_pcm(client, frame, 160) == 0);
  size_t unregistered_count = swat3_voip_recv_pcm(host, received, 160, &slot);
  swat3_voip_set_token(client, 0x12345678u);
  int sent = swat3_voip_send_pcm(client, frame, 160);
  size_t count = 0;
  const struct timespec delay = {0, 10000000};
  for (int i = 0; i < 10 && !count; i++) {
    count = swat3_voip_recv_pcm(host, received, 160, &slot);
    if (!count) nanosleep(&delay, NULL);
  }
  CHECK(count == 160 && slot == 1);
  /* Keep the old socket open until the replacement has acquired its port. */
  struct swat3_voip *client2 = swat3_voip_open(29761, 1, "127.0.0.1", 0);
  CHECK(client2 != NULL);
  swat3_voip_set_token(client2, 0x12345678u);
  swat3_voip_close(client);
  client = client2;
  CHECK(swat3_voip_send_pcm(client, frame, 160) == 0);
  count = 0;
  for (int i = 0; i < 10 && !count; i++) {
    count = swat3_voip_recv_pcm(host, received, 160, &slot);
    if (!count) nanosleep(&delay, NULL);
  }
  CHECK(count == 160 && slot == 1);
  int raw = socket(AF_INET, SOCK_DGRAM, 0);
  CHECK(raw >= 0);
  struct sockaddr_in dst = {.sin_family = AF_INET, .sin_port = htons(29761),
                            .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  uint8_t packet[13] = {'S', 'V', 'P', '1', 1, 1, 0, 0, 0x12, 0x34, 0x56, 0x78, 0xff};
  CHECK(sendto(raw, packet, 12, 0, (struct sockaddr *)&dst, sizeof dst) == 12);
  CHECK(swat3_voip_recv_pcm(host, received, 160, NULL) == 0);
  packet[5] = 0;
  const uint8_t sequences[] = {10, 10, 9, 11};
  for (size_t i = 0; i < sizeof sequences; i++) {
    packet[7] = sequences[i];
    CHECK(sendto(raw, packet, sizeof packet, 0, (struct sockaddr *)&dst, sizeof dst) == (ssize_t)sizeof packet);
    count = 0;
    for (int attempt = 0; attempt < 10 && !count; attempt++) {
      count = swat3_voip_recv_pcm(host, received, 160, NULL);
      if (!count) nanosleep(&delay, NULL);
    }
    CHECK(count == (i == 0 || i == 3 ? 1u : 0u));
  }
  close(raw);
  count = 160;
  struct swat3_voip *spoof = swat3_voip_open(29761, 1, "127.0.0.1", 0);
  CHECK(spoof != NULL);
  swat3_voip_set_token(spoof, 0xbadc0de0u);
  CHECK(swat3_voip_send_pcm(spoof, frame, 160) == 0);
  CHECK(swat3_voip_recv_pcm(host, received, 160, NULL) == 0);
  swat3_voip_close(spoof);
  swat3_voip_allow_slot(host, 1, 0, 0);
  int sent_revoked = swat3_voip_send_pcm(client, frame, 160);
  size_t revoked_count = swat3_voip_recv_pcm(host, received, 160, NULL);
  swat3_voip_close(client);
  swat3_voip_close(host);
  CHECK(sent_unregistered == -1);
  CHECK(unregistered_count == 0);
  CHECK(sent == 0);
  CHECK(count == 160);
  CHECK(slot == 1);
  CHECK(sent_revoked == 0);
  CHECK(revoked_count == 0);

  /* A raw host supplies stream IDs over the real client UDP path. */
  raw = socket(AF_INET, SOCK_DGRAM, 0);
  CHECK(raw >= 0);
  struct sockaddr_in mock = {.sin_family = AF_INET,
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  CHECK(bind(raw, (struct sockaddr *)&mock, sizeof mock) == 0);
  socklen_t addrlen = sizeof mock;
  CHECK(getsockname(raw, (struct sockaddr *)&mock, &addrlen) == 0);
  client = swat3_voip_open(ntohs(mock.sin_port), 1, "127.0.0.1", 0);
  CHECK(client != NULL);
  swat3_voip_set_token(client, 1);
  struct sockaddr_in client_addr;
  socklen_t client_len = sizeof client_addr;
  CHECK(recvfrom(raw, packet, sizeof packet, 0, (struct sockaddr *)&client_addr,
                 &client_len) == 12);
  uint8_t audio[] = {'S', 'V', 'P', '1', 0, 0, 0, 10, 0, 0, 0, 1, 0xff};
  for (int i = 0; i < 3; i++) {
    if (i == 2) { audio[7] = 0; audio[11] = 2; }
    CHECK(sendto(raw, audio, sizeof audio, 0, (struct sockaddr *)&client_addr,
                 client_len) == (ssize_t)sizeof audio);
    count = 0;
    for (int attempt = 0; attempt < 10 && !count; attempt++) {
      count = swat3_voip_recv_pcm(client, received, 160, NULL);
      if (!count) nanosleep(&delay, NULL);
    }
    CHECK(count == (i == 1 ? 0u : 1u));
  }
  swat3_voip_close(client);
  close(raw);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc >= 2 && !strcmp(argv[1], "--owner"))
    return test_owner_data();
  if (test_voip_mulaw_and_loopback() != 0) return 1;
  if (test_host_accept_budget() != 0) return 1;
  if (test_mp_models_armor_and_speed() != 0) return 1;
  if (test_custom_chat_persistence_and_trigger() != 0) return 1;
  if (test_mp_dm_scoring_evac_steal_and_respawn() != 0) return 1;
  if (test_mp_tdm_teams_ai_ff_and_enemy_free() != 0) return 1;
  if (test_mp_tdm_time_limit_uses_team_score() != 0) return 1;
  if (test_mp_lms_life_support_penalties_and_ranking() != 0) return 1;
  if (test_mp_coop_assumable_ai_leader_ui_scoreboard_and_debrief() != 0) return 1;
  if (test_mp_objectives_across_portal() != 0) return 1;
  if (test_swat4_objective_modes() != 0) return 1;
  if (test_lan_discovery_all_modes_and_dedup() != 0) return 1;
  if (test_reject_v16_client_hello() != 0) return 1;
  if (test_soak_10p_54000_ticks() != 0) return 1;
  if (run_tcp_10p_soak(0u) != 0) return 1;
  if (run_tcp_10p_soak(6u) != 0) return 1;
  if (test_d009_sp_invariance() != 0) return 1;
  return 0;
}
