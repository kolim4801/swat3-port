/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sim/swat4_equip.h"
#include "ui/ui.h"

#define CHECK(ok) do { \
  if (!(ok)) { fprintf(stderr, "Career %s:%d: %s\n", __FILE__, __LINE__, #ok); return 1; } \
} while (0)

static int test_prelude(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim);
  const struct swat3_mission_entry maps[] = {
    {.map_name = "continuation"}, {.map_name = "epilogue"},
    {.map_name = "install_first"}, {.map_name = "install_last"}
  };
  const struct swat3_campaign_chapter chapters[] = {
    {.title = "Continuation", .first = 0}, {.title = "Epilogue", .first = 1}
  };
  sim->missions = malloc(sizeof maps);
  sim->chapters = malloc(sizeof chapters);
  CHECK(sim->missions && sim->chapters);
  memcpy(sim->missions, maps, sizeof maps);
  memcpy(sim->chapters, chapters, sizeof chapters);
  sim->nmissions = 4;
  sim->nchapters = sim->career_missions = 2;

  CHECK(swat3_sim_prepend_campaign(sim, "") != 0);
  CHECK(swat3_sim_prepend_campaign(sim, "Bad\nTitle") != 0);
  CHECK(!memcmp(sim->missions, maps, sizeof maps) && sim->nchapters == 2);
  CHECK(swat3_sim_prepend_campaign(sim, "Installed Assignments") == 0);
  CHECK(swat3_sim_career_count(sim) == 4 && sim->nchapters == 3);
  CHECK(sim->career_prelude_missions == 2);
  CHECK(!strcmp(sim->missions[0].map_name, "install_first"));
  CHECK(!strcmp(sim->missions[1].map_name, "install_last"));
  CHECK(!strcmp(sim->missions[2].map_name, "continuation"));
  CHECK(!strcmp(sim->missions[3].map_name, "epilogue"));
  const struct swat3_campaign_chapter *prelude = swat3_sim_career_chapter(sim, 1);
  const struct swat3_campaign_chapter *next = swat3_sim_career_chapter(sim, 2);
  const struct swat3_campaign_chapter *last = swat3_sim_career_chapter(sim, 3);
  CHECK(prelude && prelude->first == 0 && !strcmp(prelude->title, "Installed Assignments"));
  CHECK(next && next->first == 2 && !strcmp(next->title, "Continuation"));
  CHECK(last && last->first == 3 && !strcmp(last->title, "Epilogue"));
  CHECK(swat3_sim_prepend_campaign(sim, "Again") != 0);
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_training_gate(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim);
  struct swat3_mission_entry map = {.map_name = "exercise"};
  struct swat3_career career = {0};
  sim->missions = &map;
  sim->nmissions = sim->loaded = 1;
  sim->player.health = 100;

  CHECK(!swat3_career_can_finish_training(&career, sim));
  map.training = 1;
  CHECK(swat3_career_can_finish_training(&career, sim));
  sim->score.civilians_total = 1;
  CHECK(!swat3_career_can_finish_training(&career, sim));
  sim->score.civilians_total = 0;
  sim->required_devices = 1;
  CHECK(!swat3_career_can_finish_training(&career, sim));
  sim->disarmed_devices = 1;
  CHECK(swat3_career_can_finish_training(&career, sim));
  sim->player.health = 0;
  CHECK(!swat3_career_can_finish_training(&career, sim));
  free(sim);
  return 0;
}

static int test_swat4_career_score_gate(const char *save)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim);
  struct swat3_mission_entry map = {.map_name = "assignment"};
  struct swat3_career career = {0};
  sim->missions = &map;
  sim->nmissions = sim->loaded = 1;
  sim->player.health = 100;
  sim->swat4.flags = SWAT4_SIM_ACTIVE;
  swat3_sim_set_difficulty(sim, SWAT4_DIFF_HARD);
  CHECK(swat3_career_load(&career, sim, save) == 0);

  sim->score.mission_complete = 1;
  sim->score.total_score = 74;
  swat3_career_finish(&career, sim);
  CHECK(career.next == 0 && career.total_score == 0 && access(save, F_OK) != 0);

  sim->score.total_score = 75;
  swat3_career_finish(&career, sim);
  CHECK(career.next == 1 && career.total_score == 75 && !career.save_failed);
  CHECK(unlink(save) == 0);
  free(sim);
  return 0;
}

int main(void)
{
  CHECK(test_prelude() == 0);
  CHECK(test_training_gate() == 0);
  char dir[] = "./career-test.XXXXXX";
  CHECK(mkdtemp(dir));
  char save[sizeof dir + sizeof "/progress"];
  snprintf(save, sizeof save, "%s/progress", dir);
  CHECK(test_swat4_career_score_gate(save) == 0);

  struct swat3_mission_entry maps[] = {
    {.map_name = "relayannex"}, {.map_name = "junction"}, {.map_name = "switchyard"}
  };
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim);
  sim->nmissions = 2;
  sim->missions = maps;
  sim->loaded = 1;
  sim->player.health = 100;

  struct swat3_career stale = {0};
  CHECK(swat3_career_load(&stale, sim, save) == 0);
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  struct swat3_replay prefix;
  swat3_replay_init(&prefix);
  swat3_replay_mix_mem(&prefix, "relayannex", sizeof "relayannex");
  FILE *old = fopen(save, "w");
  CHECK(old && fprintf(old, "SWAT3PORT-CAREER 1\nrelayannex\n%016" PRIx64 "\n42\n",
                        swat3_replay_digest(&prefix)) > 0 && fclose(old) == 0);
  CHECK(!swat3_career_load(&ui.career, sim, save));
  CHECK(ui.career.next == 1 && ui.career.last_score == 42 && !ui.career.loadout.squad);
  old = fopen(save, "w");
  CHECK(old && fprintf(old, "SWAT3PORT-CAREER 2\nrelayannex\n%016" PRIx64 "\n42\n39\n",
                        swat3_replay_digest(&prefix)) > 0 && fclose(old) == 0);
  CHECK(!swat3_career_load(&ui.career, sim, ui.career.path));
  CHECK(ui.career.next == 1 && ui.career.last_score == 39 && !ui.career.loadout.squad);
  old = fopen(save, "w");
  CHECK(old && fprintf(old, "SWAT3PORT-CAREER 3\nrelayannex\n%016" PRIx64
                        "\n42\n39\nm4\n1911\nnavy\n2\n0\n1\n2\n2\n4\n5\n",
                        swat3_replay_digest(&prefix)) > 0 && fclose(old) == 0);
  CHECK(swat3_career_load(&ui.career, sim, save) != 0);
  CHECK(ui.career.next == 1 && ui.career.last_score == 39 && !ui.career.loadout.squad);
  CHECK(unlink(save) == 0);
  CHECK(swat3_career_load(&ui.career, sim, save) == 0);
  ui.selected_idx = 1;
  (void)swat3_ui_key_nav(&ui, sim, NULL, 40);
  CHECK(ui.career_active && ui.screen == SWAT3_UI_MISSION_SELECT && ui.mission_cursor == 0);
  ui.selected_idx = 1;
  (void)swat3_ui_key_nav(&ui, sim, NULL, 40);
  CHECK(ui.mission_cursor == 0);

  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.career.next == 0 && access(save, F_OK) != 0);
  (void)swat3_ui_key_nav(&ui, sim, NULL, 40);
  CHECK(ui.mission_cursor == 0 && ui.screen == SWAT3_UI_MISSION_SELECT);

  sim->score.mission_complete = 1;
  sim->score.total_score = 95;
  swat3_ui_show_debrief(&ui, sim);
  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.career.next == 1 && ui.career.total_score == 95);
  CHECK(ui.career.medals_mask == 2 && ui.career.last_awarded_medal == 2);

  swat3_ui_init(&ui);
  CHECK(swat3_career_load(&ui.career, sim, save) == 0);
  ui.selected_idx = 1;
  (void)swat3_ui_key_nav(&ui, sim, NULL, 40);
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT && ui.mission_cursor == 1);
  CHECK(ui.career.next == 1 && ui.career.total_score == 95);
  CHECK(ui.career.medals_mask == 2 && ui.career.last_awarded_medal == 0);

  sim->current_mission = 1;
  const struct swat3_career_loadout kit = {.squad = 1, .officers = {1, 2, 3, 4, 5}};
  ui.career.loadout = kit;
  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.career.medals_mask == 10 && ui.career.last_awarded_medal == 4);
  (void)swat3_ui_key_nav(&ui, sim, NULL, 40);
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT && ui.career.next == 2);
  CHECK(ui.career.total_score == 190);
  ui.selected_idx = 2;
  (void)swat3_ui_key_nav(&ui, sim, NULL, 40);
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT);

  swat3_ui_init(&ui);
  CHECK(swat3_career_load(&ui.career, sim, save) == 0);
  CHECK(ui.career.next == 2 && ui.career.total_score == 190);
  CHECK(ui.career.medals_mask == 10 && ui.career.last_awarded_medal == 0);
  CHECK(memcmp(&ui.career.loadout, &kit, sizeof kit) == 0);
  sim->nmissions = 3;
  CHECK(swat3_career_load(&ui.career, sim, save) == 0 && ui.career.next == 2);
  sim->career_missions = 2;
  CHECK(swat3_sim_career_count(sim) == 2);
  sim->current_mission = 2;
  swat3_career_finish(&ui.career, sim);
  CHECK(ui.career.next == 2);
  sim->career_missions = 0;
  sim->nmissions = 2;

  sim->current_mission = 0;
  swat3_career_finish(&stale, sim);
  CHECK(stale.next == 2 && stale.total_score == 190 && !stale.save_failed);
  CHECK(stale.medals_mask == 10 && stale.last_awarded_medal == 0);

  /* A foreign or malformed save must never be silently overwritten. */
  strcpy(maps[0].map_name, "another_campaign");
  swat3_ui_init(&ui);
  CHECK(swat3_career_load(&ui.career, sim, save) != 0);
  CHECK(ui.career.next == 0 && !ui.career.path[0]);
  strcpy(maps[0].map_name, "relayannex");
  CHECK(swat3_career_load(&ui.career, sim, save) == 0 && ui.career.next == 2);
  CHECK(unlink(save) == 0);
  FILE *invalid = fopen(save, "w");
  CHECK(invalid && fputs("broken\n", invalid) >= 0 && fclose(invalid) == 0);
  swat3_ui_init(&ui);
  CHECK(swat3_career_load(&ui.career, sim, save) != 0 && !ui.career.path[0]);
  CHECK(unlink(save) == 0);
  char lock[sizeof save + sizeof ".lock"];
  snprintf(lock, sizeof lock, "%s.lock", save);
  CHECK(unlink(lock) == 0 && rmdir(dir) == 0);

  /* A save failure keeps the completed assignment in memory and is visible. */
  swat3_ui_init(&ui);
  char missing[sizeof save + sizeof "/progress"];
  snprintf(missing, sizeof missing, "%s/progress", save);
  CHECK(swat3_career_load(&ui.career, sim, missing) == 0);
  ui.career_active = 1;
  sim->current_mission = 0;
  sim->score.mission_failed = 1;
  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.career.next == 0);
  sim->score.mission_failed = 0;
  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.career.next == 1 && ui.career.save_failed && access(missing, F_OK) != 0);
  free(sim);
  return 0;
}
