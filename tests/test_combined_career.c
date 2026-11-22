/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <SDL2/SDL_scancode.h>
#include "ui/ui.h"

#define CHECK(ok) do { \
  if (!(ok)) { fprintf(stderr, "Combined career %s:%d: %s\n", __FILE__, __LINE__, #ok); return 1; } \
} while (0)

static void select_option(struct swat3_ui *ui, struct swat3_sim *sim, int option)
{
  ui->selected_idx = option;
  (void)swat3_ui_key_nav(ui, sim, NULL, SDL_SCANCODE_RETURN);
}

static int enter_assignment(struct swat3_ui *ui, struct swat3_sim *sim, size_t index)
{
  CHECK(ui->career_active && ui->screen == SWAT3_UI_MISSION_SELECT && ui->mission_cursor == index);
  select_option(ui, sim, 2);
  CHECK(ui->screen == SWAT3_UI_ROSTER);
  select_option(ui, sim, 10);
  CHECK(ui->screen == SWAT3_UI_ARMORY);
  select_option(ui, sim, 2);
  CHECK(ui->screen == SWAT3_UI_IN_GAME && sim->current_mission == index);
  return 0;
}

static int check_entries(struct swat3_sim *sim)
{
  size_t entries = 0, compiled = 0, arrest_goals = 0;
  for (size_t i = 0; i < swat3_sim_career_count(sim); i++) {
    const struct swat3_mission_entry *m = &sim->missions[i];
    unsigned count = m->has_explicit_entrypoints ? m->nentrypoints : 1;
    for (unsigned entry = 0; entry < count; entry++) {
      CHECK(swat3_sim_load_mission_ex(sim, m->map_name, (int)entry, 0) == 0);
      CHECK(sim->loaded == 1 && sim->current_mission == i && sim->selected_entry == entry);
      CHECK(sim->sa.ncells > 0 && sim->sa.nportals > 0);
      struct swat3_vec3 spawn = sim->player.pos;
      int cell = swat3_sa_floor_cell_at(&sim->sa, &sim->scn, spawn.x, spawn.y, spawn.z);
      if (cell < 0)
        fprintf(stderr, "No entry cell on %s at entry %u\n", m->map_name, entry);
      CHECK(cell >= 0 && cell < sim->sa.ncells);
      struct swat3_sa_hearing hearing;
      swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, spawn, spawn, 0, &hearing);
      CHECK(hearing.heard && hearing.hops == 0 && isfinite(hearing.perceived_db));
      if (entry == 0 && i < sim->career_prelude_missions) {
        compiled += sim->scn.ncompiled_portals;
        arrest_goals += sim->narrest_objectives;
      }
      entries++;
    }
  }
  CHECK(compiled == 1865 && entries == 62 && arrest_goals == 11);
  printf("Verified %zu missions, %zu entry points and %zu installed compiled transitions\n",
         swat3_sim_career_count(sim), entries, compiled);
  return 0;
}

int main(int argc, char **argv)
{
  const char *installed = getenv("SWAT3_TEST_GAMEDATA");
  if (!installed || !*installed)
    return 77;
  CHECK(argc == 3);
  char dir[] = "combined-career.XXXXXX";
  char cwd[1024];
  CHECK(mkdtemp(dir) && getcwd(cwd, sizeof cwd));
  char home[sizeof cwd + sizeof dir];
  snprintf(home, sizeof home, "%s/%s", cwd, dir);
  CHECK(!setenv("XDG_DATA_HOME", home, 1));

  enum { INSTALLED = 28, AUTHORED = 8 };
  char names[INSTALLED][sizeof ((struct swat3_mission_entry *)0)->map_name];
  char standalone[SWAT3_CAREER_PATH_SIZE], authored_only[SWAT3_CAREER_PATH_SIZE];
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_vfs *authored = swat3_vfs_create();
  CHECK(sim && authored && !swat3_vfs_mount_gamedata(authored, argv[1]));
  CHECK(!swat3_vfs_mount_mission_pack(authored, argv[2]) && !swat3_sim_init(sim, authored));
  CHECK(swat3_sim_career_count(sim) == AUTHORED && !swat3_career_default_path(authored_only, sim));
  swat3_sim_shutdown(sim);
  swat3_vfs_destroy(authored);

  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && !swat3_vfs_mount_gamedata(vfs, installed) && !swat3_sim_init(sim, vfs));
  CHECK(swat3_sim_career_count(sim) == INSTALLED);
  for (size_t i = 0; i < INSTALLED; i++)
    strcpy(names[i], sim->missions[i].map_name);
  CHECK(!swat3_career_default_path(standalone, sim));
  swat3_sim_shutdown(sim);

  CHECK(!swat3_vfs_mount_mission_pack(vfs, argv[1]) && !swat3_vfs_mount_mission_pack(vfs, argv[2]));
  CHECK(!swat3_sim_init(sim, vfs));
  CHECK(sim->nmissions == INSTALLED + AUTHORED && swat3_sim_career_count(sim) == AUTHORED);
  CHECK(!swat3_sim_prepend_campaign(sim, "Installed Missions"));
  CHECK(swat3_sim_career_count(sim) == INSTALLED + AUTHORED && sim->nchapters == 3);
  CHECK(sim->has_shared_characters && sim->has_shared_equipment);
  for (size_t i = 0; i < INSTALLED; i++)
    CHECK(!strcmp(sim->missions[i].map_name, names[i]));
  CHECK(!strcmp(sim->missions[INSTALLED].map_name, "relayannex"));

  char save[SWAT3_CAREER_PATH_SIZE];
  CHECK(!swat3_career_default_path(save, sim) && strcmp(save, standalone) && strcmp(save, authored_only));
  CHECK(!check_entries(sim));

  /* Inject prior successful results through the real save writer to reach
   * the boundary without playing all installed missions in this fixture. */
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  CHECK(!swat3_ui_load_career(&ui, sim, save));
  select_option(&ui, sim, 1);
  CHECK(ui.career_active && ui.mission_cursor == 0);
  int prelude_score = 0;
  size_t exercises = 0;
  for (size_t i = 0; i + 1 < INSTALLED; i++) {
    CHECK(!swat3_sim_load_mission(sim, names[i]));
    if (!sim->score.suspects_total && !sim->score.hostages_total && !sim->score.civilians_total) {
      CHECK(sim->missions[i].training);
      CHECK(!enter_assignment(&ui, sim, i));
      swat3_sim_step(sim, &(struct swat3_input_state){0});
      CHECK(!sim->score.mission_complete);
      const uint64_t mission_tick = sim->tick;
      (void)swat3_ui_key_nav(&ui, sim, NULL, SDL_SCANCODE_ESCAPE);
      CHECK(ui.screen == SWAT3_UI_MISSION_MENU && ui.career.next == i);
      (void)swat3_ui_key_nav(&ui, sim, NULL, SDL_SCANCODE_ESCAPE);
      CHECK(ui.screen == SWAT3_UI_IN_GAME && sim->tick == mission_tick);
      (void)swat3_ui_key_nav(&ui, sim, NULL, SDL_SCANCODE_ESCAPE);
      select_option(&ui, sim, 3); /* End Mission */
      CHECK(ui.screen == SWAT3_UI_DEBRIEF && ui.career.next == i);
      select_option(&ui, sim, 0);
      CHECK(ui.career.next == i + 1);
      CHECK(!ui.career.save_failed && ui.mission_cursor == i + 1);
      exercises++;
    } else {
      sim->score.mission_complete = 1;
      sim->score.total_score = 80;
      swat3_ui_show_debrief(&ui, sim);
      CHECK(!ui.career.save_failed && ui.career.next == i + 1);
      select_option(&ui, sim, 0);
    }
    prelude_score += sim->score.total_score;
  }
  CHECK(exercises > 0);
  printf("Completed %zu contact-free training assignments through the debrief action\n", exercises);

  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT && ui.mission_cursor == INSTALLED - 1);
  select_option(&ui, sim, 2);
  CHECK(ui.screen == SWAT3_UI_ROSTER);
  select_option(&ui, sim, 0);
  select_option(&ui, sim, 10);
  CHECK(ui.screen == SWAT3_UI_ARMORY);
  select_option(&ui, sim, 0);
  select_option(&ui, sim, 2);
  CHECK(ui.screen == SWAT3_UI_IN_GAME && sim->current_mission == INSTALLED - 1);
  CHECK(ui.career.loadout.squad && ui.career.loadout.primary[0]);
  struct swat3_career_loadout kit = ui.career.loadout;

  const uint32_t deployed_seed = sim->spawn_seed;
  swat3_sim_step(sim, &(struct swat3_input_state){0});
  sim->score.mission_failed = 1;
  sim->player.health = 0;
  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.career.next == INSTALLED - 1 && ui.career.total_score == prelude_score);
  select_option(&ui, sim, 2); /* Retry Same Setup */
  CHECK(ui.screen == SWAT3_UI_IN_GAME && sim->current_mission == INSTALLED - 1);
  CHECK(sim->tick == 0 && sim->spawn_seed == deployed_seed && sim->player.health == 100);
  CHECK(!sim->score.mission_failed && !memcmp(&ui.career.loadout, &kit, sizeof kit));
  struct swat3_career unchanged;
  CHECK(!swat3_career_load(&unchanged, sim, save));
  CHECK(unchanged.next == INSTALLED - 1 && unchanged.total_score == prelude_score);

  sim->score.mission_complete = 1;
  sim->score.total_score = 91;
  swat3_ui_show_debrief(&ui, sim);
  CHECK(!ui.career.save_failed && ui.career.next == INSTALLED);
  select_option(&ui, sim, 0);
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT && ui.mission_cursor == INSTALLED);
  const struct swat3_campaign_chapter *chapter = swat3_sim_career_chapter(sim, ui.mission_cursor);
  CHECK(chapter && chapter->first == INSTALLED && !strcmp(chapter->title, "Relay Recovery"));

  swat3_sim_shutdown(sim);
  CHECK(!swat3_sim_init(sim, vfs) && !swat3_sim_prepend_campaign(sim, "Installed Missions"));
  swat3_ui_init(&ui);
  CHECK(!swat3_ui_load_career(&ui, sim, save));
  CHECK(ui.career.next == INSTALLED && ui.career.total_score == prelude_score + 91);
  CHECK(!memcmp(ui.career.loadout.officers, kit.officers, sizeof kit.officers));
  CHECK(sim->squad_id == kit.squad && ui.chosen_primary == swat3_weapon_find(&sim->weapons, kit.primary));
  select_option(&ui, sim, 1);
  CHECK(!enter_assignment(&ui, sim, INSTALLED));
  CHECK(sim->sa.ncells > 0 && sim->sa.nportals > 0 && sim->player.kit.primary_wpn == ui.chosen_primary);
  CHECK(!memcmp(sim->squad_slots, kit.officers, sizeof kit.officers));
  CHECK(access(standalone, F_OK) != 0 && access(authored_only, F_OK) != 0);
  printf("Resumed the continuation at assignment %d with the saved squad and loadout\n", INSTALLED + 1);

  const struct swat3_input_state use = {.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_USE)};
  swat3_sim_step(sim, &use);
  for (int tick = 0; tick < 16; tick++)
    swat3_sim_step(sim, &(struct swat3_input_state){0});
  swat3_sim_shout_compliance(sim);
  for (int tick = 0; tick < 90 && sim->player.pos.x < 75.f; tick++)
    swat3_sim_step(sim, &(struct swat3_input_state){.move_y = 1.f});
  swat3_sim_step(sim, &use);
  CHECK(sim->score.mission_complete && sim->score.civilians_rescued == 1);
  swat3_ui_show_debrief(&ui, sim);
  CHECK(!ui.career.save_failed && ui.career.next == INSTALLED + 1);
  select_option(&ui, sim, 0);
  chapter = swat3_sim_career_chapter(sim, ui.mission_cursor);
  CHECK(chapter && !strcmp(chapter->title, "Service Corridor"));
  CHECK(!strcmp(sim->missions[ui.mission_cursor].map_name, "switchyard"));
  puts("Completed Relay Annex through gameplay and reached the Service Corridor briefing");

  swat3_sim_shutdown(sim);
  swat3_vfs_destroy(vfs);
  free(sim);
  char lock[sizeof save + sizeof ".lock"];
  snprintf(lock, sizeof lock, "%s.lock", save);
  char store[sizeof home + sizeof "/swat3port"];
  snprintf(store, sizeof store, "%s/swat3port", home);
  CHECK(!unlink(save) && !unlink(lock) && !rmdir(store) && !rmdir(dir));
  return 0;
}
