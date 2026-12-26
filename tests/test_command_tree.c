/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_command_tree: 625-row contextual UI*.dat command resolver, Red/Blue/Element
 * tactical orders, AI initiative, and subordinate assaulter AI Element Lead (PAR-G1, G2). */
#define _POSIX_C_SOURCE 200809L

#include <SDL2/SDL_gamecontroller.h>
#include <SDL2/SDL_scancode.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/replay.h"
#include "core/settings.h"
#include "render/raster3d.h"
#include "sim/items.h"
#include "sim/sim.h"
#include "sim/tactical_hud.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

#define CHECK(c) do { \
  if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
    return 1; \
  } \
} while (0)

typedef struct {
  int count;
  char last_radio[128];
} test_sound_log;

static void sound_sink_cb(void *ctx, enum swat3_sa_event_kind kind,
                          struct swat3_vec3 pos, int weapon, const char *radio)
{
  (void)pos;
  (void)weapon;
  test_sound_log *log = (test_sound_log *)ctx;
  if (kind == SWAT3_SA_RADIO && radio && strncmp(radio, "@DLG:", 5) == 0) {
    log->count++;
    snprintf(log->last_radio, sizeof log->last_radio, "%s", radio);
  }
}

static uint64_t sim_digest(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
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

static int mount_synthetic_ui(struct swat3_sim *sim)
{
  static const char lead_ui[] =
    "Menu\n"
    "{\tNext Current Sent New\n"
    "  0 0 0 ui_cancel None None None None None 3 3 0 3 0\n"
    "  1 1 2 ui_element Default TEAM_NAME Mode All All 2 3 0 3 4\n"
    "  1 2 2 ui_red Defauit TEAM_NAME Mode Red Red 0 3 0 3 5\n"
    "  1 3 2 ui_blue Default TEAM_NAME Mode Blue Blue 1 3 0 3 6\n"
    "  1 4 4 ui_report REPORT ALL Mode Report Report 3 3 0 3 2\n"
    "  1 5 0 ui_areaCleared Player CLEARED Mode Cleared Cleared 3 3 0 3 2\n"
    "  1 7 0 ui_compliance Player DEFAULT_COMPLY%d HIDDEN Compliance Compliance 3 3 0 3 1\n"
    "  1 7 0 ui_compliance Player SUS_COMPLY_%d ARMED Compliance Compliance 3 3 1 3 1\n"
    "  1 8 0 ui_copy Player COPY Mode Report Report 3 3 0 3 2 1\n"
    "  1 9 20 ui_customDialog Player NONE NONE Report Report 3 3 0 3 0 1\n"
    "  2 1 0 ui_stack Default STK_INT STEALTH Stack Stack 3 1 0 1 0\n"
    "  2 1 0 ui_stack Default STK_EXT STEALTH Stack Stack 3 1 0 2 0\n"
    "  2 1 0 ui_mirror Default STK_INT_MIRROR STEALTH Mirror Mirror 3 1 0 1 0\n"
    "  2 1 0 ui_tryDoor Default STK_INT_TRY_DOR STEALTH TryDoor TryDoor 3 1 0 1 0\n"
    "  2 1 0 ui_pickLock Default STK_INT_PK_LCK STEALTH PickLock PickLock 3 1 0 1 0\n"
    "  2 1 0 ui_breachBangClear Default BREACH_CLR_INT DYNAMIC BreachBang BreachBang 3 2 0 1 0\n"
    "  2 1 0 ui_bangClear Default BANG_CLR DYNAMIC BangClear BangClear 3 2 0 3 0\n"
    "  2 2 0 ui_clear Default STK_INT_CLEAR STEALTH StackClear StackClear 3 1 0 1 0\n"
    "  2 4 0 ui_cover Default COVER Mode Cover Cover 3 3 0 3 0\n"
    "  2 5 0 ui_fallIn Default FALL_IN Mode FallIn FallIn 3 3 0 3 0\n"
    "  2 7 0 ui_disable Default DISABLE Mode Disable Disable 3 3 0 3 0\n"
    "  2 8 0 ui_restrain Default RESTRAIN Mode Restrain Restrain 3 3 0 3 0\n"
    "}\n";
  static const char off_ui[] =
    "Menu\n"
    "{\tNext Current Sent New\n"
    "  0 0 0 ui_cancel None None None None None 3 3 0 3 0\n"
    "  1 1 2 ui_leader Player LEAD Mode Leader Leader 4 3 0 3 2\n"
    "  1 4 0 ui_report REPORT Invalid Mode Invalid Report 3 3 0 3 2\n"
    "  2 1 0 ui_inPosition Player STK_INT_DONE STEALTH StackCmd InPosition 3 1 0 1 0\n"
    "  2 1 0 ui_pickingLock Player PK_LCK STEALTH PickLockCmd Report 3 1 0 3 0\n"
    "  2 2 0 ui_refuse Player REFUSE_CMD Mode StackCmd AbortOrder 3 3 0 3 0\n"
    "  2 3 0 ui_doorLocked Player DOR_LOCK STEALTH TryDoorCmd DoorLocked 3 1 0 3 0\n"
    "  2 4 0 ui_doorOpen Player DOR_OPN STEALTH TryDoorCmd DoorOpen 3 1 0 3 0\n"
    "  2 5 0 ui_movingClear Player CLR_GO Mode ClearCmd CompleteOrder 3 3 0 3 0\n"
    "  2 6 0 ui_allClear Player MIRROR_CLEAR STEALTH OptiWand Report 3 3 0 3 0\n"
    "}\n";

  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/srv/storage/tmp";
  char base[512], d1[544], d2[544], d3[544], p1[600], p2[600];
  snprintf(base, sizeof base, "%s/swat3_cmd_XXXXXX", tmp);
  CHECK(mkdtemp(base) != NULL);
  snprintf(d1, sizeof d1, "%s/SWATDATA", base);
  snprintf(d2, sizeof d2, "%s/SWATDATA/Data", base);
  snprintf(d3, sizeof d3, "%s/SWATDATA/Data/Global", base);
  CHECK(mkdir(d1, 0700) == 0 && mkdir(d2, 0700) == 0 && mkdir(d3, 0700) == 0);
  snprintf(p1, sizeof p1, "%s/UIOfficerLead.dat", d3);
  snprintf(p2, sizeof p2, "%s/UIOfficer.dat", d3);
  CHECK(write_text(p1, lead_ui) == 0 && write_text(p2, off_ui) == 0);

  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_dir(vfs, base) == 0);
  sim->hud_cat = calloc(1, sizeof *sim->hud_cat);
  CHECK(sim->hud_cat != NULL);
  CHECK(swat3_tactical_hud_load(sim->hud_cat, vfs) == 0);
  swat3_vfs_destroy(vfs);
  (void)unlink(p2); (void)unlink(p1);
  (void)rmdir(d3); (void)rmdir(d2); (void)rmdir(d1); (void)rmdir(base);
  return 0;
}

static void setup_synthetic_doors_and_squad(struct swat3_sim *sim)
{
  sim->player.pos = (struct swat3_vec3){ 0.0f, 0.0f, 0.0f };
  sim->player.yaw_rad = 0.0f;
  sim->player.pitch_rad = 0.0f;
  sim->roe_mode = SWAT3_ROE_STEALTH;

  /* Door 0: ahead at x=90 locked; Door 1: x=220 z=120 locked for breach test */
  sim->ndoors = 2;
  memset(sim->doors, 0, sizeof sim->doors);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 90.0f, 0.0f, -24.0f };
  sim->doors[0].latch = (struct swat3_vec3){ 90.0f, 0.0f,  24.0f };
  sim->doors[0].max_deg = 90.0f;
  sim->doors[0].locked = 1u;

  sim->doors[1].submodel_idx = -1;
  sim->doors[1].hinge = (struct swat3_vec3){ 90.0f, 0.0f, 96.0f };
  sim->doors[1].latch = (struct swat3_vec3){ 90.0f, 0.0f, 144.0f };
  sim->doors[1].max_deg = 90.0f;
  sim->doors[1].locked = 1u;

  /* Two Red officers (slots 1,2) and one Blue officer (slot 3) */
  memset(sim->npcs, 0, sizeof sim->npcs);
  for (int o = 0; o < 3; o++) {
    sim->npcs[o].active = 1;
    sim->npcs[o].role = SWAT3_ROLE_OFFICER;
    sim->npcs[o].state = SWAT3_NPC_IDLE;
    sim->npcs[o].friendly = 1u;
    sim->npcs[o].skin_idx = -1;
    sim->npcs[o].health = 100;
    sim->npcs[o].officer_id = sim->squad_slots[1 + o];
    sim->npcs[o].primary_wpn = SWAT3_NO_WEAPON;
    sim->npcs[o].secondary_wpn = SWAT3_NO_WEAPON;
    sim->npcs[o].inj.armor_id = (uint8_t)sim->ballistics.armor_swt;
    sim->npcs[o].kit = sim->player.kit;
    sim->npcs[o].kit.util_counts[SWAT3_UTIL_TOOLKIT] = 1u;
    sim->npcs[o].kit.util_counts[SWAT3_UTIL_OPTIWAND] = 1u;
    sim->npcs[o].kit.util_counts[SWAT3_UTIL_SEMTEX] = 2u;
    sim->npcs[o].kit.util_counts[SWAT3_UTIL_CSGAS] = 2u;
    sim->npcs[o].kit.util_counts[SWAT3_UTIL_CHEMLITE] = 4u;
    sim->npcs[o].kit.flashbangs = 3;
    sim->npcs[o].kit.util_counts[SWAT3_UTIL_FLASHBANG] = 3u;
    sim->npcs[o].pos = (struct swat3_vec3){
      40.0f, 0.0f, (o < 2) ? (o == 0 ? -12.0f : 12.0f) : 200.0f
    };
  }
  sim->nnpcs = 4;
  /* Suspect at x=160 for target & mirror/restrain checks */
  sim->npcs[3].active = 1;
  sim->npcs[3].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[3].state = SWAT3_NPC_IDLE;
  sim->npcs[3].skin_idx = -1;
  sim->npcs[3].health = 100;
  sim->npcs[3].armed = 1;
  sim->npcs[3].primary_wpn = sim->weapons.suspect;
  sim->npcs[3].secondary_wpn = SWAT3_NO_WEAPON;
  sim->npcs[3].primary_ammo = 30u;
  sim->npcs[3].inj.armor_id = (uint8_t)sim->ballistics.armor_default;
  sim->npcs[3].pos = (struct swat3_vec3){ 160.0f, 0.0f, 0.0f };
  sim->score.suspects_total = 1;
  sim->score.hostages_total = 0;
  swat3_sim_compute_score(sim);
}

static int run_synthetic_suite(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim *sim2 = calloc(1, sizeof *sim2);
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(sim && sim2 && snap);
  CHECK(swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_init(sim2, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(swat3_sim_load_mission(sim2, "synthetic") == 0);
  CHECK(mount_synthetic_ui(sim) == 0);
  setup_synthetic_doors_and_squad(sim);
  setup_synthetic_doors_and_squad(sim2);

  test_sound_log slog = {0};
  sim->sound_sink = sound_sink_cb;
  sim->sound_ctx = &slog;

  /* 1. MPO filtering + Target disambiguation + Defauit/Mode cue formatting */
  const struct swat3_hud_role_table *lead_rt = swat3_hud_role_get(sim->hud_cat, SWAT3_HUD_ROLE_OFFICER_LEAD);
  const struct swat3_hud_role_table *off_rt = swat3_hud_role_get(sim->hud_cat, SWAT3_HUD_ROLE_OFFICER);
  CHECK(lead_rt && off_rt);

  struct swat3_hud_menu_ctx ctx;
  const struct swat3_hud_menu_row *slots[9];
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER_LEAD, 1u, 2u, 0, &ctx);
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[1] != NULL && strcmp(slots[1]->text_key, "ui_red") == 0);
  CHECK(slots[7] == NULL && slots[8] == NULL); /* MPO=1 hidden in SP */

  char cue[96];
  sim->roe_mode = SWAT3_ROE_STEALTH;
  CHECK(swat3_hud_menu_format_cue(slots[1], 0u, (uint8_t)sim->roe_mode, cue, sizeof cue) == 1);
  CHECK(strcmp(cue, "@DLG:RED_TEAM:TEAM_NAME:STEALTH") == 0);
  sim->roe_mode = SWAT3_ROE_DYNAMIC;
  CHECK(swat3_hud_menu_format_cue(slots[1], 1u, (uint8_t)sim->roe_mode, cue, sizeof cue) == 1);
  CHECK(strcmp(cue, "@DLG:BLUE_TEAM:TEAM_NAME:DYNAMIC") == 0);
  sim->roe_mode = SWAT3_ROE_STEALTH;

  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER_LEAD, 1u, 2u, 1, &ctx);
  ctx.target_kind = SWAT3_HUD_TGT_ARMED_SUSPECT;
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[7] != NULL && slots[8] != NULL); /* MPO=1 visible in MP */
  CHECK(slots[6] != NULL && strcmp(slots[6]->verb, "SUS_COMPLY_%d") == 0);

  /* 2. Menu 2 duplicate (menu_id, button 1) contextual scoring */
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER_LEAD, 2u, 0u, 0, &ctx);
  CHECK(ctx.door_nearby == 1u && ctx.door_locked == 1u && ctx.has_toolkit == 1u);
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "PickLock") == 0);

  sim->doors[0].locked = 0u;
  sim->cmd_state.team_order[0] = SWAT3_ORDER_STACK;
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER_LEAD, 2u, 0u, 0, &ctx);
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "Mirror") == 0);
  sim->cmd_state.team_order[0] = SWAT3_ORDER_NONE;
  sim->doors[0].locked = 1u;

  sim->roe_mode = SWAT3_ROE_DYNAMIC;
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER_LEAD, 2u, 0u, 0, &ctx);
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "BreachBang") == 0);
  ctx.door_nearby = 0u;
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "BangClear") == 0);
  sim->roe_mode = SWAT3_ROE_STEALTH;

  /* 3. UI keyboard command-tree submenu flow (never mutates sim inside key_nav!) */
  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&st);
  ui.screen = SWAT3_UI_IN_GAME;
  const uint64_t h0 = sim_digest(sim);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, swat3_input_key(&st, SWAT3_KEY_COMMANDS)) == 0u);
  CHECK(ui.cmd_menu_open == 1 && ui.cmd_menu_id == 1u);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_2) == 0u); /* Select Red -> Menu 2 */
  CHECK(ui.cmd_menu_open == 1 && ui.cmd_menu_id == 2u && ui.cmd_menu_team == SWAT3_TEAM_RED);
  (void)swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_1); /* PickLock on locked door 0 */
  CHECK(sim_digest(sim) == h0);
  CHECK(ui.cmd_menu_open == 0 && ui.cmd_pending_valid == 1u);

  /* Render HUD while cmd_menu_open with hud_cat != NULL (LSan clean, digest invariant) */
  ui.cmd_menu_open = 1;
  ui.cmd_menu_id = 1u;
  struct swat3_canvas c;
  CHECK(swat3_canvas_init(&c, 800, 600) == 0);
  swat3_ui_render(&ui, sim, &st, &c, NULL);
  CHECK(sim_digest(sim) == h0);
  ui.cmd_menu_open = 0;

  /* Gamepad command picker (Back/D-pad/A/B) stays distinct from keyboard 1-9 tree
   * even when hud_cat != NULL (caught on MSI Claw playtest). */
  uint32_t pad_act = 0;
  CHECK(swat3_ui_pad_nav(&ui, sim, &st, SDL_CONTROLLER_BUTTON_BACK, &pad_act) == 1);
  CHECK(ui.cmd_menu_open == 1 && ui.cmd_menu_id == 0u && pad_act == 0u);
  CHECK(swat3_ui_pad_nav(&ui, sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &pad_act) == 1);
  CHECK(swat3_ui_pad_nav(&ui, sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &pad_act) == 1);
  CHECK(ui.cmd_selected == SWAT3_CMD_OPEN_CLEAR);
  swat3_ui_render(&ui, sim, &st, &c, NULL);
  CHECK(swat3_ui_pad_nav(&ui, sim, &st, SDL_CONTROLLER_BUTTON_A, &pad_act) == 1);
  CHECK(ui.cmd_menu_open == 0 && pad_act == SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_OPEN_CLEAR));
  CHECK(sim_digest(sim) == h0);

  /* 4. Execute Red PickLock while Blue holds sector, verify PickLock, Mirror, GasClear, BreachBang */
  CHECK(swat3_ui_consume_menu_cmd(&ui, sim) == 1);
  CHECK(slog.count > 0 && strcmp(slog.last_radio, "@DLG:RED_TEAM:STK_INT_PK_LCK:STEALTH") == 0);
  swat3_sim_issue_tactical_order(sim, SWAT3_TEAM_BLUE, SWAT3_ORDER_COVER_HOLD);
  const struct swat3_input_state idle = {0};
  const float blue_x0 = sim->npcs[2].pos.x;
  for (int t = 0; t < 25; t++)
    swat3_sim_step(sim, &idle);
  CHECK(sim->doors[0].locked == 0u);
  CHECK(fabsf(sim->npcs[2].pos.x - blue_x0) < 0.5f); /* Blue held position */

  /* Mirror reports the visible suspect, excluding civilians nearby on our side
   * and across a second closed door. */
  const struct swat3_door other_door = sim->doors[1];
  sim->doors[1].hinge = (struct swat3_vec3){ 210.f, 0.f, -24.f };
  sim->doors[1].latch = (struct swat3_vec3){ 210.f, 0.f,  24.f };
  sim->npcs[4] = (struct swat3_npc){
    .active = 1u, .role = SWAT3_ROLE_HOSTAGE, .health = 100,
    .pos = { 30.f, 0.f, 0.f }
  };
  sim->npcs[5] = sim->npcs[4];
  sim->npcs[5].pos.x = 260.f;
  sim->nnpcs = 6;
  swat3_sim_issue_tactical_order(sim, SWAT3_TEAM_RED, SWAT3_ORDER_MIRROR);
  swat3_sim_step(sim, &idle);
  CHECK((sim->cmd_state.team_flags[0] & 8u) != 0u);
  int mirror_reported = 0;
  for (size_t i = 0; i < sizeof sim->radio_log / sizeof sim->radio_log[0]; i++) {
    if (strcmp(sim->radio_log[i], "Element: Mirroring - 1 suspect(s), 0 civilian(s).") == 0)
      mirror_reported = 1;
  }
  CHECK(mirror_reported);
  sim->nnpcs = 4;
  sim->doors[1] = other_door;

  /* GasClear -> opens unlocked door 0 & spawns CS gas cloud from Red's kit */
  swat3_sim_issue_tactical_order(sim, SWAT3_TEAM_RED, SWAT3_ORDER_GAS_CLEAR);
  for (int t = 0; t < 15; t++)
    swat3_sim_step(sim, &idle);
  CHECK(sim->doors[0].open_deg >= 60.0f && sim->ngas_clouds >= 1u);
  CHECK(sim->npcs[0].kit.util_counts[SWAT3_UTIL_CSGAS] < 2u ||
        sim->npcs[1].kit.util_counts[SWAT3_UTIL_CSGAS] < 2u);

  /* BreachBang on locked door 1 -> breaches with C2 & opens */
  sim->player.pos = (struct swat3_vec3){ 20.0f, 0.0f, 120.0f };
  sim->player.yaw_rad = 0.0f;
  swat3_sim_issue_tactical_order(sim, SWAT3_TEAM_RED, SWAT3_ORDER_BREACH_BANG);
  for (int t = 0; t < 25; t++)
    swat3_sim_step(sim, &idle);
  CHECK(sim->doors[1].locked == 0u && sim->doors[1].breached == 1);

  /* DeployChemlite */
  size_t ch0 = sim->nchemlites;
  swat3_sim_issue_tactical_order(sim, SWAT3_TEAM_RED, SWAT3_ORDER_DEPLOY_CHEM);
  swat3_sim_step(sim, &idle);
  CHECK(sim->nchemlites > ch0);

  /* AI Auto-Secure initiative on idle nearby settled surrendering suspect */
  memset(sim->gas_clouds, 0, sizeof sim->gas_clouds);
  sim->ngas_clouds = 0u;
  sim->npcs[3].state = SWAT3_NPC_SURRENDERING;
  sim->npcs[3].stun_sec = 0.0f;
  sim->npcs[3].inj.gas_ticks = 0u;
  sim->npcs[3].pos = (struct swat3_vec3){ sim->npcs[0].pos.x + 12.0f, 0.0f, sim->npcs[0].pos.z };
  swat3_sim_issue_tactical_order(sim, SWAT3_TEAM_RED, SWAT3_ORDER_MOVE_CLEAR);
  swat3_sim_step(sim, &idle);
  CHECK(sim->npcs[3].state == SWAT3_NPC_CUFFED);

  /* 5. Subordinate Assaulter Mode + AI Element Lead + Snapshot + Replay Determinism */
  sim->doors[0].locked = 1u;
  sim->doors[0].open_deg = 0.0f;
  sim->doors[0].target_deg = 0.0f;
  sim->player.pos = (struct swat3_vec3){ 40.0f, 0.0f, 0.0f };
  swat3_sim_set_subordinate_mode(sim, 1);
  CHECK(swat3_ui_active_hud_role(&ui, sim) == SWAT3_HUD_ROLE_OFFICER);
  CHECK(sim->cmd_state.ai_lead_order == SWAT3_ORDER_FALL_IN);

  /* UIOfficer cur_cmd=StackCmd resolution */
  sim->cmd_state.ai_lead_order = SWAT3_ORDER_STACK;
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER, 2u, 2u, 0, &ctx);
  CHECK(strcmp(ctx.active_order, "StackCmd") == 0);
  swat3_hud_menu_resolve(off_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "InPosition") == 0);
  CHECK(slots[1] && strcmp(slots[1]->sent_cmd, "AbortOrder") == 0);
  CHECK(slots[2] == NULL && slots[3] == NULL); /* TryDoorCmd-only rows filtered out! */
  CHECK(slots[5] == NULL);                     /* OptiWand-only filtered out until active */

  /* TryDoorCmd resolution unlocks DoorLocked / DoorOpen responses */
  sim->cmd_state.ai_lead_order = SWAT3_ORDER_TRY_DOOR;
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER, 2u, 2u, 0, &ctx);
  swat3_hud_menu_resolve(off_rt, &ctx, slots);
  CHECK(slots[2] && strcmp(slots[2]->sent_cmd, "DoorLocked") == 0);
  CHECK(slots[3] && strcmp(slots[3]->sent_cmd, "DoorOpen") == 0);

  /* OptiWand active enables OptiWand cur_cmd rows */
  sim->player.kit.optiwand_active = 1u;
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER, 2u, 2u, 0, &ctx);
  swat3_hud_menu_resolve(off_rt, &ctx, slots);
  CHECK(slots[5] && strcmp(slots[5]->cur_cmd, "OptiWand") == 0);
  sim->player.kit.optiwand_active = 0u;

  /* Subordinate respond advances AI Lead deterministically */
  sim->cmd_state.ai_lead_order = SWAT3_ORDER_STACK;
  sim->cmd_state.ai_lead_door_idx = 0;
  swat3_sim_subordinate_respond(sim, SWAT3_SUB_RESP_IN_POSITION);
  swat3_sim_step(sim, &idle);
  CHECK(sim->cmd_state.ai_lead_order == SWAT3_ORDER_PICK_LOCK);

  swat3_sim_subordinate_respond(sim, SWAT3_SUB_RESP_COMPLETE);
  swat3_sim_step(sim, &idle);
  CHECK(sim->cmd_state.ai_lead_order == SWAT3_ORDER_OPEN_CLEAR);

  /* Snapshot export/import preserves tactical/subordinate state and hash */
  swat3_sim_export_snapshot(sim, snap);
  CHECK(swat3_sim_import_snapshot(sim2, snap) == 0);
  CHECK(sim_digest(sim2) == sim_digest(sim));
  CHECK(sim2->cmd_state.player_subordinate == 1u);
  CHECK(sim2->cmd_state.ai_lead_order == sim->cmd_state.ai_lead_order);

  swat3_sim_step(sim, &idle);
  swat3_sim_step(sim2, &idle);
  CHECK(sim_digest(sim2) == sim_digest(sim));

  swat3_canvas_free(&c);
  swat3_sim_shutdown(sim);
  swat3_sim_shutdown(sim2);
  free(snap);
  free(sim2);
  free(sim);
  printf("command_tree synthetic: OK\n");
  return 0;
}

static int run_owner_suite(void)
{
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  if (!root || !*root) {
    printf("SKIP command_tree_owner: SWAT3_TEST_GAMEDATA not set\n");
    return 77;
  }
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, root) == 0);

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, vfs) == 0);
  CHECK(sim->hud_cat && sim->hud_cat->total_menu_rows == 625u);

  const struct swat3_hud_role_table *lead_rt = swat3_hud_role_get(sim->hud_cat, SWAT3_HUD_ROLE_OFFICER_LEAD);
  const struct swat3_hud_role_table *off_rt  = swat3_hud_role_get(sim->hud_cat, SWAT3_HUD_ROLE_OFFICER);
  const struct swat3_hud_role_table *dm_rt   = swat3_hud_role_get(sim->hud_cat, SWAT3_HUD_ROLE_DM);
  const struct swat3_hud_role_table *dml_rt  = swat3_hud_role_get(sim->hud_cat, SWAT3_HUD_ROLE_DM_LEAD);
  const struct swat3_hud_role_table *dmo_rt  = swat3_hud_role_get(sim->hud_cat, SWAT3_HUD_ROLE_DM_OFFICER);
  CHECK(lead_rt && off_rt && dm_rt && dml_rt && dmo_rt);

  /* 1. Root menu across all 5 roles & MPO gating */
  struct swat3_hud_menu_ctx ctx;
  const struct swat3_hud_menu_row *slots[9];
  for (int r = 0; r < SWAT3_HUD_ROLE_COUNT; r++) {
    const struct swat3_hud_role_table *rt = swat3_hud_role_get(sim->hud_cat, (enum swat3_hud_role)r);
    swat3_hud_menu_build_ctx(sim, (enum swat3_hud_role)r, 1u, 2u, 0, &ctx);
    CHECK(swat3_hud_menu_resolve(rt, &ctx, slots) >= 2u);
  }
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER_LEAD, 1u, 2u, 0, &ctx);
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[7] == NULL && slots[8] == NULL); /* MPO=1 in SP */
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER_LEAD, 1u, 2u, 1, &ctx);
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[7] != NULL && slots[8] != NULL && slots[8]->next_menu == 20u);

  /* UIDMLead Invalid row skipped on btn 4 in root menu */
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_DM_LEAD, 1u, 2u, 1, &ctx);
  swat3_hud_menu_resolve(dml_rt, &ctx, slots);
  CHECK(slots[3] == NULL);

  /* Defauit normalization on UIOfficerLead Red row */
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER_LEAD, 1u, 0u, 0, &ctx);
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  char cue[96];
  CHECK(slots[1] && swat3_hud_menu_format_cue(slots[1], 0u, 0u, cue, sizeof cue) == 1);
  CHECK(strcmp(cue, "@DLG:RED_TEAM:TEAM_NAME:STEALTH") == 0);

  /* 2. Menu 2 context disambiguation + Interior vs Exterior + Target 0..6 */
  swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER_LEAD, 2u, 0u, 0, &ctx);
  ctx.roe_mode = SWAT3_ROE_STEALTH;
  ctx.is_exterior = 0u;
  ctx.door_nearby = 1u; ctx.door_locked = 1u; ctx.has_toolkit = 1u; ctx.has_optiwand = 1u; ctx.team_stacked = 1u;
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "PickLock") == 0);
  ctx.is_exterior = 1u;
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->verb, "STK_EXT_PK_LOCK") == 0);

  ctx.door_locked = 0u;
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "Mirror") == 0);
  ctx.has_optiwand = 0u;
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "TryDoor") == 0);
  ctx.team_stacked = 0u;
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "Stack") == 0);

  ctx.roe_mode = SWAT3_ROE_DYNAMIC;
  ctx.is_exterior = 0u;
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "BreachBang") == 0);
  ctx.door_nearby = 0u;
  swat3_hud_menu_resolve(lead_rt, &ctx, slots);
  CHECK(slots[0] && strcmp(slots[0]->sent_cmd, "BangClear") == 0);

  /* Compliance targets 0,1,2,3,4,6 */
  static const uint8_t comp_tgts[6] = { 0u, 1u, 2u, 3u, 4u, 6u };
  for (size_t i = 0; i < 6; i++) {
    swat3_hud_menu_build_ctx(sim, SWAT3_HUD_ROLE_OFFICER_LEAD, 1u, 2u, 0, &ctx);
    ctx.target_kind = comp_tgts[i];
    swat3_hud_menu_resolve(lead_rt, &ctx, slots);
    CHECK(slots[6] != NULL);
  }

  /* 3. UIOfficer.dat & UIDMOfficer.dat across all 20 AI Lead command states */
  for (enum swat3_tac_order ord = SWAT3_ORDER_NONE; ord < SWAT3_ORDER_COUNT; ord++) {
    const int dyn_only = (ord == SWAT3_ORDER_BANG_CLEAR || ord == SWAT3_ORDER_BREACH_CLEAR ||
                          ord == SWAT3_ORDER_BREACH_BANG || ord == SWAT3_ORDER_BREACH_GAS ||
                          ord == SWAT3_ORDER_DEPLOY_BANG || ord == SWAT3_ORDER_DEPLOY_C2 ||
                          ord == SWAT3_ORDER_DEPLOY_SLUG);
    const struct swat3_hud_role_table *rts[2] = { off_rt, dmo_rt };
    for (int j = 0; j < 2; j++) {
      swat3_hud_menu_build_ctx(sim, j ? SWAT3_HUD_ROLE_DM_OFFICER : SWAT3_HUD_ROLE_OFFICER,
                               2u, 2u, 1, &ctx);
      ctx.roe_mode = dyn_only ? SWAT3_ROE_DYNAMIC : SWAT3_ROE_STEALTH;
      snprintf(ctx.active_order, sizeof ctx.active_order, "%s",
               swat3_tac_order_to_officer_cur_cmd(ord));
      CHECK(swat3_hud_menu_resolve(rts[j], &ctx, slots) >= 1u);
    }
  }

  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(vfs);
  printf("command_tree_owner: 625 Menu rows across 5 UI*.dat roles OK\n");
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "--owner") == 0)
    return run_owner_suite();
  return run_synthetic_suite();
}
