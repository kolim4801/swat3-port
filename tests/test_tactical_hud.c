/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_tactical_hud: 5-role UI*.dat parser (55 Buttons, 64 Indicators, 625 Menu),
 * role/mode HUD hints, weapon tray / gun1-gun2 swap, and owner validation. */
#define _POSIX_C_SOURCE 200809L

#include <SDL2/SDL_scancode.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/settings.h"
#include "input/input.h"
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

static int write_text_file(const char *path, const char *text, size_t len)
{
  FILE *fp = fopen(path, "wb");
  if (!fp) return -1;
  size_t w = fwrite(text, 1u, len, fp);
  fclose(fp);
  return w == len ? 0 : -1;
}

static uint64_t sim_digest(const struct swat3_sim *s)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(s, &r);
  return swat3_replay_digest(&r);
}

static int test_synthetic_hud_and_roles(void)
{
  /* Synthetic UIOfficerLead with 11 buttons, 12 indicators, and MPO menu rows */
  static const char ui_lead[] =
    "Buttons\n"
    "{\n"
    "  gun1 NONE -160 -20 0\n"
    "  gun2 NONE -120 -20 0\n"
    "  flashbang Flashbang -80 -20 1\n"
    "  csgas CSGas -40 -20 1\n"
    "  chemlite Chemlite 0 -20 1\n"
    "  semtex Semtex 40 -20 1\n"
    "  toolkit Toolkit 80 -20 1\n"
    "  handcuffs Handcuffs 120 -20 1\n"
    "  optiwand OptiWand 160 -20 1\n"
    "  ammo1 NONE -40 20 2\n"
    "  ammo2 NONE 40 20 2\n"
    "}\n"
    "Indicators\n"
    "{\n"
    "  GenericUse ui_Tick 1 8 0 24 2 2 1 NONE 0 NONE 0\n"
    "  HealthMeter ui_EKG_%d0 10 2 0 0 2 5 1 NONE 0 NONE 0\n"
    "  DeathMeter ui_redline 1 3 0 -18 2 4 1 NONE 0 NONE 0\n"
    "  FlammableGas ui_gas_strip 1 3 0 -40 2 4 1 NONE 0 NONE 0\n"
    "  Exit ui_EXIT 1 5 4 -24 1 0 0 prompt_exit 0 NONE 0\n"
    "  Mode ui_Mode_%d 2 3 0 0 1 0 0 NONE 0 NONE 0\n"
    "  Progress ui_Slider_strip 1 4 0 -16 8 1 0 NONE 0 NONE 0\n"
    "  Throw ui_Slider_strip 1 4 0 -32 8 1 0 NONE 0 NONE 0\n"
    "  DialogText NONE 0 5 8 -120 1 0 0 NONE 0 NONE 0\n"
    "  Chat ui_Chat1 1 7 8 40 1 0 0 NONE 0 NONE 0\n"
    "  CommandMenu NONE 0 7 10 86 1 0 0 NONE 0 NONE 0\n"
    "  InteractTick ui_Interact_Tick 1 8 0 28 2 2 1 NONE 0 NONE 0\n"
    "}\n"
    "Menu\n"
    "{\tNext Current Sent New\n"
    "  0 0 0 NONE NONE NONE NONE NONE NONE 3 3 0 3 0\n"
    "  1 1 2 key_element NONE NONE NONE NONE NONE 1 3 0 3 0 1\n"
    "  1 2 2 key_red NONE NONE NONE NONE NONE 2 3 0 3 0\n"
    "}\n";
  static const char mod_lead[] =
    "Buttons\n"
    "{\n"
    "  gun1 CustomPri -170 -20 0\n"
    "}\n";

  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/srv/storage/tmp";
  char base_dir[512], sub_swat[544], sub_data[544], sub_glob[544], mod_dir[544];
  char ui_path[600], mod_path[600];
  snprintf(base_dir, sizeof base_dir, "%s/swat3_hud_XXXXXX", tmp);
  CHECK(mkdtemp(base_dir) != NULL);
  snprintf(sub_swat, sizeof sub_swat, "%s/SWATDATA", base_dir);
  snprintf(sub_data, sizeof sub_data, "%s/SWATDATA/Data", base_dir);
  snprintf(sub_glob, sizeof sub_glob, "%s/SWATDATA/Data/Global", base_dir);
  snprintf(mod_dir, sizeof mod_dir, "%s/modlayer", base_dir);
  CHECK(mkdir(sub_swat, 0700) == 0);
  CHECK(mkdir(sub_data, 0700) == 0);
  CHECK(mkdir(sub_glob, 0700) == 0);
  CHECK(mkdir(mod_dir, 0700) == 0);
  snprintf(ui_path, sizeof ui_path, "%s/UIOfficerLead.dat", sub_glob);
  snprintf(mod_path, sizeof mod_path, "%s/modUIOfficerLead.dat", mod_dir);
  CHECK(write_text_file(ui_path, ui_lead, sizeof ui_lead - 1u) == 0);
  CHECK(write_text_file(mod_path, mod_lead, sizeof mod_lead - 1u) == 0);

  struct swat3_vfs *vfs_mod = swat3_vfs_create();
  CHECK(vfs_mod != NULL);
  CHECK(swat3_vfs_mount_dir(vfs_mod, base_dir) == 0);
  CHECK(swat3_vfs_mount_dir(vfs_mod, mod_dir) == 0);

  struct swat3_tactical_hud_catalog cat;
  CHECK(swat3_tactical_hud_load(&cat, vfs_mod) == 0);
  const struct swat3_hud_role_table *rt = swat3_hud_role_get(&cat, SWAT3_HUD_ROLE_OFFICER_LEAD);
  CHECK(rt != NULL);
  CHECK(rt->nbuttons == 1u && strcmp(rt->buttons[0].item, "CustomPri") == 0);
  CHECK(rt->nindicators == 12u);
  CHECK(rt->nmenu == 3u && rt->menu[1].has_mpo == 1 && rt->menu[1].mpo == 1);
  swat3_vfs_destroy(vfs_mod);

  /* Clean synthetic sim for button/indicator evaluation & rendering */
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs != NULL);
  CHECK(swat3_vfs_mount_dir(vfs, base_dir) == 0);
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  sim.hud_cat = calloc(1, sizeof *sim.hud_cat);
  CHECK(sim.hud_cat != NULL);
  CHECK(swat3_tactical_hud_load(sim.hud_cat, vfs) == 0);
  (void)unlink(mod_path);
  (void)rmdir(mod_dir);
  (void)unlink(ui_path);
  (void)rmdir(sub_glob);
  (void)rmdir(sub_data);
  (void)rmdir(sub_swat);
  (void)rmdir(base_dir);

  struct swat3_hud_role_table *lead_rt = &sim.hud_cat->roles[SWAT3_HUD_ROLE_OFFICER_LEAD];
  CHECK(lead_rt->nbuttons == 11u);
  CHECK(swat3_hud_find_button(lead_rt, "gun1") != NULL);
  CHECK(swat3_hud_find_indicator(lead_rt, "FlammableGas") != NULL);

  struct swat3_hud_button_state bpri, bsec;
  swat3_hud_eval_button(&sim, &sim.player, &lead_rt->buttons[0], &bpri);
  swat3_hud_eval_button(&sim, &sim.player, &lead_rt->buttons[1], &bsec);
  CHECK(bpri.available && bpri.active && bpri.action == 0u);
  CHECK(bsec.available && !bsec.active && bsec.action == SWAT3_ACTION_BIT(SWAT3_ACTION_SWAP_WEAPON));

  /* DeathMeter (<25 HP), FlammableGas, Exit, Progress */
  sim.player.health = 20;
  sim.gas_clouds[0].active = 1;
  sim.gas_clouds[0].pos = sim.player.pos;
  sim.gas_clouds[0].radius = 120.0f;
  sim.mission_exit_cell = 1;
  sim.player.kit.channel_kind = SWAT3_CHAN_TOOLKIT_DOOR;
  sim.ballistics.cfg.toolkit_time = 4.0f;

  struct swat3_hud_indicator_state ist;
  swat3_hud_eval_indicator(&sim, &sim.player,
                           swat3_hud_find_indicator(lead_rt, "DeathMeter"),
                           800, 600, 32, 32, 0, 0, 0, 0, &ist);
  CHECK(ist.visible == 1 && ist.active_sound == 1 &&
        strcmp(ist.sprite_path, "SWATDATA/UI/ui_redline.bmp") == 0);
  swat3_hud_eval_indicator(&sim, &sim.player,
                           swat3_hud_find_indicator(lead_rt, "FlammableGas"),
                           800, 600, 32, 32, 0, 0, 0, 0, &ist);
  CHECK(ist.visible == 1 && ist.y == 600 - 32 - 40);
  swat3_hud_eval_indicator(&sim, &sim.player,
                           swat3_hud_find_indicator(lead_rt, "Exit"),
                           800, 600, 32, 16, 0, 0, 0, 0, &ist);
  CHECK(ist.visible == 1 && strcmp(ist.sprite_path, "SWATDATA/UI/ui_EXIT.BMP") == 0);
  const struct swat3_hud_indicator_def *progress = swat3_hud_find_indicator(lead_rt, "Progress");
  const uint16_t remaining_ticks[] = {120, 60, 59, 1, 0};
  const uint8_t expected_frames[] = {0, 4, 4, 7, 0};
  for (size_t i = 0; i < sizeof remaining_ticks / sizeof remaining_ticks[0]; i++) {
    sim.player.kit.channel_ticks = remaining_ticks[i];
    const uint64_t before_progress = sim_digest(&sim);
    swat3_hud_eval_indicator(&sim, &sim.player, progress,
                             800, 600, 64, 12, 0, 0, 0, 0, &ist);
    CHECK(ist.visible == (remaining_ticks[i] > 0) && ist.frame == expected_frames[i]);
    CHECK(sim_digest(&sim) == before_progress);
  }
  sim.player.kit.channel_ticks = 12;

  const struct swat3_hud_indicator_def *throw_ind = swat3_hud_find_indicator(lead_rt, "Throw");
  CHECK(throw_ind != NULL);
  sim.nthrown = 2;
  for (size_t expired = 0; expired <= sim.nthrown; expired++) {
    sim.thrown[0].active = (uint8_t)(expired == 0);
    sim.thrown[1].active = (uint8_t)(expired < 2);
    const uint64_t before_throw = sim_digest(&sim);
    swat3_hud_eval_indicator(&sim, &sim.player, throw_ind,
                             800, 600, 64, 12, 0, 0, 0, 0, &ist);
    CHECK(ist.visible == (expired < 2));
    CHECK(sim_digest(&sim) == before_throw);
  }
  sim.nthrown = 0;

  /* Role resolution and distinct HUD hints across roles and Stealth/Dynamic modes */
  CHECK(swat3_hud_resolve_role(0, 0, 0) == SWAT3_HUD_ROLE_OFFICER_LEAD);
  CHECK(swat3_hud_resolve_role(1, 0, 0) == SWAT3_HUD_ROLE_OFFICER);
  CHECK(swat3_hud_resolve_role(0, 0, 1) == SWAT3_HUD_ROLE_OFFICER);
  CHECK(swat3_hud_resolve_role(0, 1, 0) == SWAT3_HUD_ROLE_DM);
  CHECK(swat3_hud_resolve_role(0, 2, 0) == SWAT3_HUD_ROLE_DM_LEAD);
  CHECK(swat3_hud_resolve_role(2, 2, 0) == SWAT3_HUD_ROLE_DM_OFFICER);

  struct swat3_settings s;
  swat3_settings_defaults(&s);
  char h_lead[96], m_lead[160], b_lead[160];
  char h_off[96], m_off[160], b_off[160];
  char h_dm[96], m_dm[160], b_dm[160];
  char h_dyn[96], m_dyn[160], b_dyn[160];
  sim.roe_mode = SWAT3_ROE_STEALTH;
  swat3_hud_format_role_hints(&sim, &s, SWAT3_HUD_ROLE_OFFICER_LEAD, 0,
                              h_lead, sizeof h_lead, m_lead, sizeof m_lead, b_lead, sizeof b_lead);
  swat3_hud_format_role_hints(&sim, &s, SWAT3_HUD_ROLE_OFFICER, 0,
                              h_off, sizeof h_off, m_off, sizeof m_off, b_off, sizeof b_off);
  swat3_hud_format_role_hints(&sim, &s, SWAT3_HUD_ROLE_DM, 1,
                              h_dm, sizeof h_dm, m_dm, sizeof m_dm, b_dm, sizeof b_dm);
  sim.roe_mode = SWAT3_ROE_DYNAMIC;
  swat3_hud_format_role_hints(&sim, &s, SWAT3_HUD_ROLE_OFFICER_LEAD, 1,
                              h_dyn, sizeof h_dyn, m_dyn, sizeof m_dyn, b_dyn, sizeof b_dyn);

  CHECK(strcmp(h_lead, h_off) != 0 && strcmp(h_lead, h_dm) != 0 && strcmp(h_lead, h_dyn) != 0);
  CHECK(strstr(m_off, "Cover") && strstr(m_dm, "Custom Chat"));
  CHECK(strstr(b_off, "RESPOND") && strstr(b_dm, "COMPLY") && strstr(b_dyn, "LIGHT ON"));

  /* UI GUN1/GUN2 swap, WEAPON_TRAY toggle, role-switch pixel diff & digest invariance */
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  CHECK(swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_F1) == 0u);
  CHECK(swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_F2) == SWAT3_ACTION_BIT(SWAT3_ACTION_SWAP_WEAPON));
  CHECK(ui.weapon_tray_open == 0);
  CHECK(swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_B) == 0u);
  CHECK(ui.weapon_tray_open == 1);

  struct swat3_canvas c;
  CHECK(swat3_canvas_init(&c, 800, 600) == 0);
  const uint64_t before = sim_digest(&sim);
  swat3_ui_render(&ui, &sim, &s, &c, NULL);
  uint32_t *lead_fb = malloc(800u * 600u * sizeof *lead_fb);
  CHECK(lead_fb != NULL);
  memcpy(lead_fb, c.fb, 800u * 600u * sizeof *lead_fb);
  swat3_ui_set_hud_mode(&ui, 1, 0);
  swat3_ui_render(&ui, &sim, &s, &c, NULL);
  CHECK(memcmp(lead_fb, c.fb, 800u * 600u * sizeof *lead_fb) != 0);
  CHECK(sim_digest(&sim) == before);

  free(lead_fb);
  swat3_canvas_free(&c);
  swat3_sim_shutdown(&sim);
  swat3_vfs_destroy(vfs);
  return 0;
}

static int run_owner(void)
{
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  if (!root || !*root) {
    printf("SKIP tactical_hud_owner: SWAT3_TEST_GAMEDATA not set\n");
    return 77;
  }
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, root) == 0);

  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, vfs) == 0);
  CHECK(sim.hud_cat != NULL);
  CHECK(sim.hud_cat->total_buttons == 55u);
  CHECK(sim.hud_cat->total_indicators == 64u);
  CHECK(sim.hud_cat->total_menu_rows == 625u);

  static const size_t exp_ind[SWAT3_HUD_ROLE_COUNT] = {
    [SWAT3_HUD_ROLE_OFFICER_LEAD] = 12u,
    [SWAT3_HUD_ROLE_OFFICER]      = 15u,
    [SWAT3_HUD_ROLE_DM]           = 12u,
    [SWAT3_HUD_ROLE_DM_LEAD]      = 11u,
    [SWAT3_HUD_ROLE_DM_OFFICER]   = 14u
  };
  static const size_t exp_menu[SWAT3_HUD_ROLE_COUNT] = {
    [SWAT3_HUD_ROLE_OFFICER_LEAD] = 100u,
    [SWAT3_HUD_ROLE_OFFICER]      = 221u,
    [SWAT3_HUD_ROLE_DM]           = 9u,
    [SWAT3_HUD_ROLE_DM_LEAD]      = 79u,
    [SWAT3_HUD_ROLE_DM_OFFICER]   = 216u
  };
  for (int r = 0; r < SWAT3_HUD_ROLE_COUNT; r++) {
    const struct swat3_hud_role_table *rt = swat3_hud_role_get(sim.hud_cat, (enum swat3_hud_role)r);
    CHECK(rt != NULL);
    CHECK(rt->nbuttons == 11u);
    CHECK(rt->nindicators == exp_ind[r]);
    CHECK(rt->nmenu == exp_menu[r]);
  }

  /* Verify per-role retail structural parity across all 5 files */
  const struct swat3_hud_role_table *lead = swat3_hud_role_get(sim.hud_cat, SWAT3_HUD_ROLE_OFFICER_LEAD);
  const struct swat3_hud_role_table *off  = swat3_hud_role_get(sim.hud_cat, SWAT3_HUD_ROLE_OFFICER);
  const struct swat3_hud_role_table *dm   = swat3_hud_role_get(sim.hud_cat, SWAT3_HUD_ROLE_DM);
  const struct swat3_hud_role_table *dml  = swat3_hud_role_get(sim.hud_cat, SWAT3_HUD_ROLE_DM_LEAD);
  const struct swat3_hud_role_table *dmo  = swat3_hud_role_get(sim.hud_cat, SWAT3_HUD_ROLE_DM_OFFICER);

  CHECK(swat3_hud_find_indicator(lead, "Exit") != NULL);
  CHECK(swat3_hud_find_indicator(off, "Exit") != NULL);
  CHECK(swat3_hud_find_indicator(dm, "Exit") != NULL);
  CHECK(swat3_hud_find_indicator(dml, "Exit") == NULL);
  CHECK(swat3_hud_find_indicator(dmo, "Exit") == NULL);

  CHECK(swat3_hud_find_indicator(lead, "Compass") == NULL);
  CHECK(swat3_hud_find_indicator(dm, "Compass") == NULL);
  CHECK(swat3_hud_find_indicator(dml, "Compass") == NULL);
  CHECK(swat3_hud_find_indicator(off, "Compass") != NULL);
  CHECK(swat3_hud_find_indicator(dmo, "Compass") != NULL);
  CHECK(swat3_hud_find_indicator(off, "TargetObject") != NULL);
  CHECK(swat3_hud_find_indicator(off, "TargetCharacter") != NULL);
  CHECK(swat3_hud_find_indicator(dmo, "TargetObject") != NULL);
  CHECK(swat3_hud_find_indicator(dmo, "TargetCharacter") != NULL);

  const struct swat3_hud_indicator_def *gas_lead = swat3_hud_find_indicator(lead, "FlammableGas");
  const struct swat3_hud_indicator_def *gas_dm   = swat3_hud_find_indicator(dm, "FlammableGas");
  CHECK(gas_lead && gas_dm && gas_lead->y_off == -40 && gas_dm->y_off == -80);

  /* Render through real asset texture cache across roles & tray toggle */
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, vfs);
  struct swat3_settings s;
  swat3_settings_defaults(&s);
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  struct swat3_canvas c;
  CHECK(swat3_canvas_init(&c, 800, 600) == 0);
  uint32_t *prev_fb = malloc(800u * 600u * sizeof *prev_fb);
  CHECK(prev_fb != NULL);

  const uint64_t before = sim_digest(&sim);
  swat3_ui_set_hud_mode(&ui, 0, 0);
  swat3_ui_render(&ui, &sim, &s, &c, &tc);
  memcpy(prev_fb, c.fb, 800u * 600u * sizeof *prev_fb);

  swat3_ui_set_hud_mode(&ui, 0, 1); /* Officer role adds Compass + hint change */
  swat3_ui_render(&ui, &sim, &s, &c, &tc);
  CHECK(memcmp(prev_fb, c.fb, 800u * 600u * sizeof *prev_fb) != 0);

  memcpy(prev_fb, c.fb, 800u * 600u * sizeof *prev_fb);
  ui.weapon_tray_open = 1;
  swat3_ui_render(&ui, &sim, &s, &c, &tc);
  CHECK(memcmp(prev_fb, c.fb, 800u * 600u * sizeof *prev_fb) != 0);
  CHECK(sim_digest(&sim) == before);

  free(prev_fb);
  swat3_canvas_free(&c);
  swat3_tex_cache_free(&tc);
  swat3_sim_shutdown(&sim);
  swat3_vfs_destroy(vfs);
  printf("tactical_hud_owner: 5 roles (55 buttons, 64 indicators, 625 menu rows) OK\n");
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && !strcmp(argv[1], "--owner"))
    return run_owner();
  CHECK(!test_synthetic_hud_and_roles());
  return 0;
}
