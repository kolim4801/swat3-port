/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <SDL2/SDL_gamecontroller.h>
#include <SDL2/SDL_events.h>
#include <SDL2/SDL_scancode.h>

#include "ai/ai.h"
#include "core/loop.h"
#include "net/net.h"
#include "sa/audio.h"
#include "sim/sim.h"
#include "ui/ui.h"

#define CHECK(condition) do { \
  if (!(condition)) { \
    fprintf(stderr, "Relay Annex %s:%d: %s\n", __FILE__, __LINE__, #condition); \
    return 1; \
  } \
} while (0)

static void press(struct swat3_ui *ui, struct swat3_sim *sim,
                  struct swat3_settings *settings, int button)
{
  uint32_t actions;
  (void)swat3_ui_pad_nav(ui, sim, settings, button, &actions);
}

static uint32_t pixel_hash(const struct swat3_canvas *canvas, unsigned x0, unsigned y0,
                           unsigned width, unsigned height)
{
  uint32_t hash = 2166136261u;
  for (unsigned y = y0; y < y0 + height; y++)
    for (unsigned x = x0; x < x0 + width; x++)
      hash = (hash ^ canvas->fb[(size_t)y * canvas->w + x]) * 16777619u;
  return hash;
}

static int test_gear(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  const char *const keys[] = {"m4", "mp5", "mp5s", "benelli", "1911"};
  const struct swat3_gsm *lead = swat3_sim_player_mesh(sim);
  CHECK(lead && lead->ngrippers == 1);
  const struct swat3_gsa *walk = &sim->character_anims[0][SWAT3_CHAR_WALK];

  struct swat3_canvas canvas;
  CHECK(!swat3_canvas_init(&canvas, 800, 450));
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, vfs);
  uint32_t looks[sizeof keys / sizeof keys[0]];
  for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
    swat3_weapon_id id = swat3_weapon_find(&sim->weapons, keys[i]);
    const struct swat3_gsm *gear = swat3_sim_weapon_mesh(sim, id);
    CHECK(gear && gear->ntris >= 100 && gear->npos <= 512);
    CHECK(gear->ngrips == 1 && !strcmp(gear->grips[0].name, "Grip0"));
    struct swat3_bone_pose pose[SWAT3_MAX_BONES];
    struct swat3_vec3 bind[512], animated[512];
    swat3_gsm_bind_pose(lead, pose);
    CHECK(swat3_gsm_attach(lead, pose, gear, "Grip0", bind, 512) == 0);
    CHECK(swat3_gsa_sample(walk, lead, .23, 1, pose) == 0);
    CHECK(swat3_gsm_attach(lead, pose, gear, "Grip0", animated, 512) == 0);
    CHECK(fabsf(bind[0].z - animated[0].z) > .1f);

    const uint32_t bg = 0x192020ffu;
    swat3_canvas_clear(&canvas, bg);
    swat3_canvas_draw_gsm_viewmodel(&canvas, gear, 0, 0, 0, 0,
                                    (struct swat3_vec3){0}, 0, &tc);
    size_t pixels = 0;
    for (size_t v = 0; v < (size_t)canvas.w * canvas.h; v++)
      pixels += canvas.fb[v] != bg;
    CHECK(pixels > 400 && pixels < canvas.w * canvas.h / 3);
    looks[i] = pixel_hash(&canvas, 0, 0, canvas.w, canvas.h);
    for (size_t j = 0; j < i; j++)
      CHECK(looks[j] != looks[i]);
  }

  struct swat3_ui menu;
  struct swat3_settings settings;
  swat3_ui_init(&menu);
  swat3_settings_defaults(&settings);
  menu.screen = SWAT3_UI_ARMORY;
  swat3_ui_render(&menu, sim, &settings, &canvas, &tc);
  for (int i = 0; i < menu.nbtns; i++)
    CHECK(menu.btns[i].y + menu.btns[i].h <= (int)canvas.h);
  uint32_t first = pixel_hash(&canvas, 410, 93, 160, 112);
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(menu.screen == SWAT3_UI_ARMORY && menu.chosen_primary != sim->weapons.primary);
  swat3_ui_render(&menu, sim, &settings, &canvas, &tc);
  CHECK(pixel_hash(&canvas, 410, 93, 160, 112) != first);

  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&canvas);
  return 0;
}

static int64_t relay_sound_energy(struct swat3_vfs *vfs, struct swat3_sim *sim,
                                  struct swat3_vec3 ear, struct swat3_vec3 source)
{
  struct swat3_audio *audio = swat3_audio_create(vfs);
  if (!audio)
    return -1;
  struct swat3_vec3 saved = sim->player.pos;
  sim->player.pos = ear;
  swat3_audio_update(audio, sim, 1, 0);
  int16_t pcm[2048];
  for (unsigned block = 0; block < 128; block++)
    swat3_audio_mix(audio, pcm, 1024);
  swat3_audio_event(audio, SWAT3_SA_FOOTSTEP_RUN, source, -1, NULL);
  swat3_audio_update(audio, sim, 1, 0);
  swat3_audio_mix(audio, pcm, 1024);
  sim->player.pos = saved;
  swat3_audio_destroy(audio);
  int64_t energy = 0;
  for (size_t i = 0; i < sizeof pcm / sizeof pcm[0]; i++)
    energy += abs(pcm[i]);
  return energy;
}

static int deploy_from_briefing(struct swat3_ui *ui, struct swat3_sim *sim,
                                 struct swat3_settings *settings)
{
  CHECK(ui->screen == SWAT3_UI_MISSION_SELECT);
  press(ui, sim, settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(ui, sim, settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(ui, sim, settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui->screen == SWAT3_UI_ROSTER);
  press(ui, sim, settings, SDL_CONTROLLER_BUTTON_DPAD_UP);
  press(ui, sim, settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui->screen == SWAT3_UI_ARMORY);
  press(ui, sim, settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(ui, sim, settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(ui, sim, settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui->screen == SWAT3_UI_IN_GAME && sim->loaded);
  return 0;
}

static void interact(struct swat3_sim *sim)
{
  const struct swat3_input_state use = {.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_USE)};
  const struct swat3_input_state idle = {0};
  swat3_sim_step(sim, &use);
  for (int t = 0; t < 18; t++)
    swat3_sim_step(sim, &idle);
}

static int move_east(struct swat3_sim *sim, float destination)
{
  const struct swat3_input_state walk = {.move_y = 1};
  for (int t = 0; t < 120 && sim->player.pos.x < destination; t++)
    swat3_sim_step(sim, &walk);
  return sim->player.pos.x >= destination;
}

static int play_switchyard(struct swat3_sim *sim, struct swat3_vfs *vfs,
                             const char *save, int carried_score)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&settings);
  CHECK(!swat3_career_load(&ui.career, sim, save));
  CHECK(ui.career.next == 1 && ui.career.last_score == carried_score);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui.career_active && ui.mission_cursor == 1);
  const struct swat3_campaign_chapter *chapter = swat3_sim_career_chapter(sim, 1);
  CHECK(chapter && chapter->first == 1 && !strcmp(chapter->title, "Service Corridor"));
  const struct swat3_gsm *primary = swat3_sim_weapon_mesh(sim, sim->weapons.primary);
  CHECK(!deploy_from_briefing(&ui, sim, &settings));
  CHECK(sim->current_mission == 1 && sim->score.civilians_total == 2);
  CHECK(swat3_sim_weapon_mesh(sim, sim->weapons.primary) == primary);
  CHECK(sim->sa.ncells == 3 && sim->sa.nportals == 2 && sim->ndoors == 2);

  const struct swat3_vec3 west = {-145,48,0}, middle = {0,48,0}, east = {145,48,0};
  CHECK(swat3_sa_cell_at(&sim->sa, west) == 0);
  CHECK(swat3_sa_cell_at(&sim->sa, middle) == 1);
  CHECK(swat3_sa_cell_at(&sim->sa, east) == 2);
  struct swat3_sa_hearing shut, one, both;
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, west, east, 0, &shut);
  CHECK(shut.hops == 2 && !shut.heard);
  struct swat3_npc *worker = NULL;
  for (size_t n = 0; n < sim->nnpcs; n++)
    if (sim->npcs[n].role == SWAT3_ROLE_CIVILIAN && sim->npcs[n].pos.x > 112)
      worker = &sim->npcs[n];
  CHECK(worker);
  float yaw_before = worker->yaw_rad;
  swat3_ai_notify_event(sim, SWAT3_SA_DOOR, west);
  CHECK(worker->yaw_rad == yaw_before);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, west, 0, 90, east, 1));
  CHECK(relay_sound_energy(vfs, sim, east, west) == 0);
  struct swat3_audio *audio = swat3_audio_create(vfs);
  CHECK(audio);
  swat3_audio_update(audio, sim, 1, 0);
  CHECK(strstr(swat3_audio_caption(audio), "Two workers are missing.") != NULL);
  swat3_audio_destroy(audio);

  interact(sim);
  CHECK(sim->sa.door_open[0] > .99f && sim->sa.door_open[1] == 0);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, west, east, 0, &one);
  CHECK(one.hops == 2 && one.perceived_db > shut.perceived_db);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, west, 0, 90, east, 1));
  CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, west, 0, 90, middle, 1));

  CHECK(move_east(sim, -78));
  swat3_sim_shout_compliance(sim);
  interact(sim);
  CHECK(sim->score.civilians_rescued == 1 && !sim->score.mission_complete);
  CHECK(move_east(sim, 32));
  interact(sim);
  CHECK(sim->sa.door_open[0] > .99f && sim->sa.door_open[1] > .99f);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, west, east, 0, &both);
  CHECK(both.hops == 2 && both.heard && both.perceived_db > one.perceived_db);
  CHECK(both.lowpass_cutoff > shut.lowpass_cutoff && both.arrival_dir.x < -.7f);
  CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, west, 0, 90, east, 1));
  CHECK(relay_sound_energy(vfs, sim, east, west) > 0);
  worker->yaw_rad = 0;
  swat3_ai_notify_event(sim, SWAT3_SA_DOOR, west);
  CHECK(cosf(worker->yaw_rad) < -.7f);

  CHECK(move_east(sim, 169));
  swat3_sim_shout_compliance(sim);
  interact(sim);
  CHECK(sim->score.civilians_rescued == 2 && sim->score.mission_complete);
  int score = sim->score.total_score;
  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.career.next == 2 && !ui.career.save_failed);
  swat3_ui_init(&ui);
  CHECK(!swat3_career_load(&ui.career, sim, save));
  CHECK(ui.career.next == 2 && ui.career.last_score == score &&
        ui.career.total_score == score + carried_score);
  return 0;
}

static int move_to(struct swat3_sim *sim, int along_z, float dest)
{
  float now = along_z ? sim->player.pos.z : sim->player.pos.x;
  float sign = dest >= now ? 1 : -1;
  sim->player.yaw_rad = along_z ? sign * 1.5707963f : sign > 0 ? 0 : 3.14159265f;
  const struct swat3_input_state walk = {.move_y = 1};
  for (int t = 0; t < 110 && (dest - now) * sign > 0; t++) {
    swat3_sim_step(sim, &walk);
    now = along_z ? sim->player.pos.z : sim->player.pos.x;
  }
  return (dest - now) * sign <= 0;
}

static int test_briefing_maps(const struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, vfs);
  uint32_t previous_hash = 0;
  for (size_t i = 0; i < sim->nmissions; i++) {
    const char *name = sim->missions[i].estab_bmp;
    CHECK(swat3_vfs_has_basename(vfs, name));
    const struct swat3_image *map = swat3_tex_cache_get(&tc, name, 0);
    CHECK(map && map->w == 128 && map->h == 128);
    size_t entry_pixels = 0, door_pixels = 0, exit_pixels = 0;
    size_t upper_doors = 0, upper_entries = 0;
    uint32_t hash = 2166136261u;
    for (size_t p = 0; p < (size_t)map->w * map->h; p++) {
      const uint32_t color = map->px[p];
      entry_pixels += color == 0x8ad5aeffu;
      door_pixels += color == 0xe6ac66ffu;
      exit_pixels += color == 0x85bdf9ffu;
      if (p / map->w > map->h / 2) {
        upper_doors += color == 0xe6ac66ffu;
        upper_entries += color == 0x8ad5aeffu;
      }
      hash = (hash ^ color) * 16777619u;
    }
    CHECK(entry_pixels >= 25 && door_pixels > 20 && hash != previous_hash);
    if (!strcmp(sim->missions[i].map_name, "telemetry")) {
      CHECK(upper_doors >= 16 && door_pixels - upper_doors >= 16);
      CHECK(upper_entries == 0);
      CHECK(map->px[map->w * (map->h / 2) + map->w / 2] == 0x4b6472ffu);
    }
    if (!strcmp(sim->missions[i].map_name, "signalvault")) {
      const uint32_t *entry_row = map->px + 64 * map->w;
      CHECK(entry_pixels >= 58);
      CHECK(entry_row[39] == 0x8ad5aeffu); /* West arrow points east. */
      CHECK(entry_row[89] == 0x8ad5aeffu); /* East arrow points west. */
      CHECK(entry_row[99] != 0x8ad5aeffu);
    }
    if (!strcmp(sim->missions[i].map_name, "eastgate"))
      CHECK(exit_pixels == 24);
    else
      CHECK(exit_pixels == 0);
    previous_hash = hash;
  }
  swat3_tex_cache_free(&tc);
  return 0;
}

static int play_cooling(struct swat3_sim *sim, struct swat3_vfs *vfs, const char *save)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&settings);
  CHECK(!swat3_career_load(&ui.career, sim, save) && ui.career.next == 2);
  int carried = ui.career.total_score;
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui.career_active && ui.mission_cursor == 2);
  CHECK(!deploy_from_briefing(&ui, sim, &settings));
  CHECK(!strcmp(sim->missions[sim->current_mission].map_name, "cooling"));
  CHECK(sim->sa.ncells == 4 && sim->sa.nportals == 4 && sim->ndoors == 4);

  const struct swat3_vec3 sound = {-88, 12, -14}, listener = {88, 12, -14};
  const struct swat3_vec3 west_eye = {-44, 48, -72}, east_eye = {44, 48, -72};
  struct swat3_sa_hearing shut, bypass, direct;
  CHECK(swat3_sa_floor_cell_at(&sim->sa, &sim->scn, sound.x, sound.y, sound.z) == 0 && swat3_sa_floor_cell_at(&sim->sa, &sim->scn, listener.x, listener.y, listener.z) == 1);
  CHECK(swat3_sa_floor_cell_at(&sim->sa, &sim->scn, -88, 12, 64) == 2);
  CHECK(swat3_sa_floor_cell_at(&sim->sa, &sim->scn, 88, 12, 64) == 3);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, sound, listener, 0, &shut);
  CHECK(shut.hops == 1 && !shut.heard);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, west_eye, 0, 90, east_eye, 1));
  CHECK(relay_sound_energy(vfs, sim, listener, sound) == 0);
  struct swat3_npc *supervisor = NULL;
  for (size_t n = 0; n < sim->nnpcs; n++)
    if (sim->npcs[n].active && sim->npcs[n].role == SWAT3_ROLE_CIVILIAN)
      supervisor = &sim->npcs[n];
  CHECK(supervisor);
  float facing = supervisor->yaw_rad;
  enum swat3_npc_state initial_state = supervisor->state;
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, sound);
  CHECK(supervisor->yaw_rad == facing && supervisor->state == initial_state);

  CHECK(move_to(sim, 1, -55));
  interact(sim);
  CHECK(sim->sa.door_open[1] > .99f && sim->sa.door_open[0] == 0);
  CHECK(move_to(sim, 1, 72) && move_to(sim, 0, -52));
  interact(sim);
  CHECK(sim->sa.door_open[2] > .99f);
  CHECK(move_to(sim, 0, 88) && move_to(sim, 1, 54));
  interact(sim);
  CHECK(sim->sa.door_open[3] > .99f && sim->sa.door_open[0] == 0);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, sound, listener, 0, &bypass);
  CHECK(bypass.hops == 3 && bypass.heard && bypass.perceived_db > shut.perceived_db);
  CHECK(bypass.lowpass_cutoff > shut.lowpass_cutoff && bypass.arrival_dir.z > .4f);
  CHECK(relay_sound_energy(vfs, sim, listener, sound) > 0);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, west_eye, 0, 90, east_eye, 1));
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, sound);
  CHECK(sinf(supervisor->yaw_rad) > .9f);

  CHECK(move_to(sim, 1, -72) && move_to(sim, 0, 42));
  swat3_sim_shout_compliance(sim);
  interact(sim);
  CHECK(sim->score.civilians_rescued == 1 && sim->score.mission_complete);
  interact(sim);
  CHECK(sim->sa.door_open[0] > .99f);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, sound, listener, 0, &direct);
  CHECK(direct.hops == 1 && direct.heard && direct.perceived_db > bypass.perceived_db);
  CHECK(direct.arrival_dir.x < -.7f);
  CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, west_eye, 0, 90, east_eye, 1));

  swat3_ui_show_debrief(&ui, sim);
  CHECK(!ui.career.save_failed);
  swat3_ui_init(&ui);
  CHECK(!swat3_career_load(&ui.career, sim, save));
  CHECK(ui.career.next == 3 && ui.career.total_score == carried + sim->score.total_score);
  return 0;
}

static int play_telemetry(struct swat3_sim *sim, struct swat3_vfs *vfs, const char *save)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&settings);
  CHECK(!swat3_career_load(&ui.career, sim, save) && ui.career.next == 3);
  const int carried_score = ui.career.total_score;
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui.career_active && ui.mission_cursor == 3);
  CHECK(!deploy_from_briefing(&ui, sim, &settings));
  CHECK(!strcmp(sim->missions[sim->current_mission].map_name, "telemetry"));
  CHECK(sim->sa.ncells == 3 && sim->sa.nportals == 2 && sim->ndoors == 2);

  const struct swat3_vec3 lower = {-36, 12, 64}, upper = {-36, 156, 64};
  CHECK(swat3_sa_perception_cell_at(&sim->sa, lower) == 0);
  CHECK(swat3_sa_perception_cell_at(&sim->sa, upper) == 2);
  struct swat3_sa_hearing closed, open;
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, lower, upper, 0, &closed);
  CHECK(closed.hops == 2 && !closed.heard);
  CHECK(relay_sound_energy(vfs, sim, upper, lower) == 0);

  struct swat3_npc *technician = NULL;
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_CIVILIAN)
      technician = &sim->npcs[i];
  CHECK(technician && fabsf(technician->pos.y - 144) < 1);
  const float facing = technician->yaw_rad;
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, lower);
  CHECK(technician->yaw_rad == facing);

  CHECK(move_to(sim, 0, 104));
  interact(sim);
  CHECK(sim->sa.door_open[0] > .99f && sim->sa.door_open[1] == 0);
  CHECK(move_to(sim, 0, 290) && fabsf(sim->player.pos.y - 72) < 1);
  CHECK(swat3_sa_perception_cell_at(&sim->sa, sim->player.pos) == 1);
  CHECK(move_to(sim, 1, 64));
  CHECK(move_to(sim, 0, 150) && sim->player.pos.y > 120);
  interact(sim);
  CHECK(sim->sa.door_open[1] > .99f);

  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, lower, upper, 0, &open);
  CHECK(open.hops == 2 && open.heard && open.perceived_db > closed.perceived_db);
  CHECK(open.arrival_dir.x > .9f && relay_sound_energy(vfs, sim, upper, lower) > 0);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, lower, 0, 90, upper, 1));
  technician->yaw_rad = 3.14159265f;
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, lower);
  CHECK(cosf(technician->yaw_rad) > .9f);

  CHECK(move_to(sim, 0, 66) && fabsf(sim->player.pos.y - 144) < 1);
  swat3_sim_shout_compliance(sim);
  interact(sim);
  CHECK(sim->score.civilians_rescued == 1 && sim->score.mission_complete && !sim->score.mission_failed);
  swat3_ui_show_debrief(&ui, sim);
  CHECK(!ui.career.save_failed);
  swat3_ui_init(&ui);
  CHECK(!swat3_career_load(&ui.career, sim, save));
  CHECK(ui.career.next == 4 && ui.career.total_score == carried_score + sim->score.total_score);
  return 0;
}

static int test_interaction_reach(struct swat3_sim *sim)
{
  CHECK(!swat3_sim_load_mission(sim, "telemetry"));
  struct swat3_npc *technician = NULL;
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_CIVILIAN)
      technician = &sim->npcs[i];
  CHECK(technician && technician->pos.y == 144);
  technician->state = SWAT3_NPC_SURRENDERING;
  sim->player.pos = (struct swat3_vec3){technician->pos.x, 0, technician->pos.z};
  swat3_sim_use_interact(sim);
  CHECK(technician->state == SWAT3_NPC_SURRENDERING);

  /* The lead, a co-op player and the AI squad share the same reach rules. */
  CHECK(sim->nnpcs > 1 && sim->npcs[0].role == SWAT3_ROLE_OFFICER);
  sim->npcs[0].pos = sim->player.pos;
  const struct swat3_input_state inputs[2] = {
    {0}, {.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_USE)}
  };
  swat3_sim_step_coop(sim, 3, inputs, 2);
  CHECK(technician->state == SWAT3_NPC_SURRENDERING);
  sim->npcs[0].human_controlled = 0;
  swat3_sim_issue_command(sim, SWAT3_CMD_RESTRAIN_SECURE);
  swat3_sim_step(sim, &inputs[0]);
  CHECK(technician->state == SWAT3_NPC_SURRENDERING);
  swat3_sim_issue_command(sim, SWAT3_CMD_COVER_HOLD);

  /* Nearby evidence on the upper deck and across a closed door stays put. */
  sim->ndrops = 1;
  sim->drops[0] = (struct swat3_dropped_evidence){.pos = technician->pos, .active = 1};
  swat3_sim_step(sim, &inputs[0]);
  swat3_sim_use_interact(sim);
  CHECK(!sim->drops[0].secured && !sim->score.evidence_secured);
  sim->player.pos = (struct swat3_vec3){106, 0, -64};
  sim->drops[0].pos = (struct swat3_vec3){150, 0, -64};
  interact(sim);
  CHECK(!sim->drops[0].secured && !sim->score.evidence_secured);
  CHECK(sim->sa.door_open[0] > .99f);
  CHECK(move_to(sim, 0, 145));
  interact(sim);
  CHECK(sim->drops[0].secured && sim->score.evidence_secured == 1);
  return 0;
}

static int play_freight(struct swat3_sim *sim, struct swat3_vfs *vfs, const char *save)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&settings);
  CHECK(!swat3_career_load(&ui.career, sim, save) && ui.career.next == 4);
  const int carried_score = ui.career.total_score;
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui.career_active && ui.mission_cursor == 4);
  CHECK(!deploy_from_briefing(&ui, sim, &settings));
  CHECK(!strcmp(sim->missions[sim->current_mission].map_name, "freight"));
  swat3_sim_issue_command(sim, SWAT3_CMD_COVER_HOLD);
  CHECK(sim->sa.ncells == 3 && sim->sa.nportals == 2 && sim->ndoors == 2);
  CHECK(sim->score.suspects_total == 1 && sim->score.hostages_total == 1);

  struct swat3_npc *suspect = NULL;
  for (size_t n = 0; n < sim->nnpcs; n++)
    if (sim->npcs[n].role == SWAT3_ROLE_SUSPECT)
      suspect = &sim->npcs[n];
  CHECK(suspect && suspect->armed);
  const struct swat3_vec3 source = {-145, 16, -72}, listener = {44, 16, -72};
  CHECK(swat3_sa_perception_cell_at(&sim->sa, source) == 0);
  CHECK(swat3_sa_perception_cell_at(&sim->sa, listener) == 1);
  CHECK(swat3_sa_perception_cell_at(&sim->sa, (struct swat3_vec3){205, 16, 72}) == 2);
  struct swat3_sa_hearing closed, open;
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, source, listener, 0, &closed);
  CHECK(!closed.heard && closed.hops == 1);
  CHECK(relay_sound_energy(vfs, sim, listener, source) == 0);
  const float yaw = suspect->yaw_rad;
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, source);
  CHECK(suspect->yaw_rad == yaw);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, source, 0, 90, listener, 1));

  CHECK(move_to(sim, 0, -105));
  interact(sim);
  CHECK(sim->sa.door_open[0] > .99f && sim->sa.door_open[1] == 0);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, source, listener, 0, &open);
  CHECK(open.hops == 1 && open.heard && open.perceived_db > closed.perceived_db);
  CHECK(open.arrival_dir.x < -.9f && relay_sound_energy(vfs, sim, listener, source) > 0);
  CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, source, 0, 90, listener, 1));
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, source);
  CHECK(cosf(suspect->yaw_rad) < -.9f);

  swat3_sim_shout_compliance(sim);
  CHECK(suspect->state == SWAT3_NPC_SURRENDERING && sim->score.evidence_total == 1);
  CHECK(move_to(sim, 0, -26));
  interact(sim);
  CHECK(sim->score.suspects_arrested == 1 && sim->score.evidence_secured == 0);
  CHECK(move_to(sim, 0, 70) && move_to(sim, 1, 72) && move_to(sim, 0, 102));
  interact(sim);
  CHECK(sim->sa.door_open[1] > .99f);
  CHECK(move_to(sim, 0, 169));
  swat3_sim_shout_compliance(sim);
  interact(sim);
  CHECK(sim->score.hostages_rescued == 1 && sim->score.evidence_secured == 0);
  CHECK(!sim->score.mission_complete);
  CHECK(move_to(sim, 0, 32) && move_to(sim, 1, -60) && move_to(sim, 0, 88));
  interact(sim);
  CHECK(sim->score.evidence_secured == 1 && sim->score.mission_complete && !sim->score.mission_failed);

  CHECK(move_to(sim, 0, 32) && move_to(sim, 1, 72) && move_to(sim, 0, 219));
  swat3_sim_issue_command(sim, SWAT3_CMD_FALL_IN);
  const struct swat3_input_state idle = {0};
  for (unsigned tick = 0; tick < 420; tick++)
    swat3_sim_step(sim, &idle);
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      CHECK(swat3_sa_perception_cell_at(&sim->sa, sim->npcs[i].pos) == 2);

  swat3_ui_show_debrief(&ui, sim);
  CHECK(!ui.career.save_failed);
  swat3_ui_init(&ui);
  CHECK(!swat3_career_load(&ui.career, sim, save));
  CHECK(ui.career.next == 5 && ui.career.total_score == carried_score + sim->score.total_score);
  return 0;
}

static int test_squad_movement(struct swat3_sim *sim)
{
  const struct swat3_input_state idle = {0};
  CHECK(!swat3_sim_load_mission(sim, "relayannex"));
  swat3_sim_issue_command(sim, SWAT3_CMD_MOVE_CLEAR);
  sim->cmd_target = (struct swat3_vec3){111, 0, 0};
  for (unsigned tick = 0; tick < 110; tick++)
    swat3_sim_step(sim, &idle);
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      CHECK(sim->npcs[i].pos.x < 0);
  interact(sim);
  CHECK(sim->sa.door_open[0] > .99f);
  for (unsigned tick = 0; tick < 90; tick++)
    swat3_sim_step(sim, &idle);
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      CHECK(sim->npcs[i].pos.x > 48);

  CHECK(!swat3_sim_load_mission(sim, "telemetry"));
  swat3_sim_issue_command(sim, SWAT3_CMD_COVER_HOLD);
  struct swat3_npc *technician = NULL;
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].role == SWAT3_ROLE_CIVILIAN)
      technician = &sim->npcs[i];
  CHECK(technician && technician->state == SWAT3_NPC_IDLE);
  const struct swat3_vec3 original_officer_pos = sim->npcs[0].pos;
  sim->npcs[0].pos = (struct swat3_vec3){technician->pos.x, 0, technician->pos.z};
  swat3_sim_step(sim, &idle);
  CHECK(technician->state == SWAT3_NPC_IDLE);
  CHECK(sim->npcs[0].pos.y == 0);
  sim->npcs[0].pos = original_officer_pos;

  CHECK(move_to(sim, 0, 104));
  interact(sim);
  CHECK(move_to(sim, 0, 290) && move_to(sim, 1, 64) && move_to(sim, 0, 150));
  interact(sim);
  CHECK(move_to(sim, 0, -30) && sim->player.pos.y == 144);
  swat3_sim_issue_command(sim, SWAT3_CMD_FALL_IN);
  for (unsigned tick = 0; tick < 540; tick++)
    swat3_sim_step(sim, &idle);
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].role != SWAT3_ROLE_OFFICER)
      continue;
    const struct swat3_vec3 p = sim->npcs[i].pos;
    CHECK(p.y == 144 && p.x < 110 && p.x > -20);
    CHECK(swat3_sa_perception_cell_at(&sim->sa, p) == 2);
  }
  CHECK(technician->state == SWAT3_NPC_SURRENDERING);

  swat3_sim_issue_command(sim, SWAT3_CMD_COVER_HOLD);
  CHECK(move_to(sim, 0, 301) && move_to(sim, 1, -64));
  CHECK(move_to(sim, 0, 0) && sim->player.pos.y == 0);
  swat3_sim_issue_command(sim, SWAT3_CMD_FALL_IN);
  for (unsigned tick = 0; tick < 540; tick++)
    swat3_sim_step(sim, &idle);
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      CHECK(swat3_sa_perception_cell_at(&sim->sa, sim->npcs[i].pos) == 0);
  return 0;
}

static int tap_menu_button(struct swat3_ui *ui, struct swat3_sim *sim,
                           struct swat3_settings *settings, struct swat3_canvas *canvas,
                           struct swat3_tex_cache *cache, int id)
{
  swat3_ui_render(ui, sim, settings, canvas, cache);
  for (int i = 0; i < ui->nbtns; i++) {
    const struct swat3_ui_btn *b = &ui->btns[i];
    if (b->id == id)
      return swat3_ui_pointer_tap(ui, sim, settings,
             (b->x + b->w * .5f) / canvas->w, (b->y + b->h * .5f) / canvas->h);
  }
  return 0;
}

static unsigned scene_brightness(const struct swat3_canvas *canvas)
{
  unsigned energy = 0;
  for (unsigned y = 181; y < 216; y++)
    for (unsigned x = 372; x < 428; x++) {
      const uint32_t p = canvas->fb[y * canvas->w + x];
      energy += (p >> 24) + ((p >> 16) & 255u) + ((p >> 8) & 255u);
    }
  return energy;
}

static int play_signal(struct swat3_sim *sim, struct swat3_vfs *vfs,
                       const char *save, int entry)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&settings);
  CHECK(!swat3_career_load(&ui.career, sim, save) && ui.career.next == 5);
  const int carried_score = ui.career.total_score;
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui.career_active && ui.mission_cursor == 5);
  CHECK(!strcmp(sim->missions[ui.mission_cursor].map_name, "signalvault"));
  CHECK(sim->missions[ui.mission_cursor].nentrypoints == 2);

  struct swat3_canvas canvas;
  struct swat3_tex_cache cache;
  CHECK(!swat3_canvas_init(&canvas, 800, 450));
  swat3_tex_cache_init(&cache, vfs);
  if (entry)
    CHECK(tap_menu_button(&ui, sim, &settings, &canvas, &cache, 7));
  CHECK(ui.entry_cursor == entry);
  CHECK(tap_menu_button(&ui, sim, &settings, &canvas, &cache, 2));
  CHECK(ui.screen == SWAT3_UI_ROSTER);
  CHECK(tap_menu_button(&ui, sim, &settings, &canvas, &cache, 10));
  CHECK(ui.screen == SWAT3_UI_ARMORY && ui.entry_cursor == entry);
  CHECK(tap_menu_button(&ui, sim, &settings, &canvas, &cache, 2));
  CHECK(ui.screen == SWAT3_UI_IN_GAME && sim->selected_entry == entry);
  const float side = entry ? 1.f : -1.f;
  CHECK(sim->player.pos.x * side > 155 && cosf(sim->player.yaw_rad) * side < -.99f);
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      CHECK(sim->npcs[i].pos.x * side > 140);
  CHECK(sim->sa.ncells == 3 && sim->sa.nportals == 2 && sim->ndoors == 2);

  struct swat3_npc *operator = NULL;
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].role == SWAT3_ROLE_CIVILIAN)
      operator = &sim->npcs[i];
  CHECK(operator && operator->state == SWAT3_NPC_IDLE);
  const struct swat3_vec3 from = {side * 165, 48, 0}, to = {0, 48, 0};
  CHECK(swat3_sa_perception_cell_at(&sim->sa, from) == (entry ? 2 : 0));
  CHECK(swat3_sa_perception_cell_at(&sim->sa, to) == 1);
  struct swat3_sa_hearing closed, open;
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, from, to, 0, &closed);
  CHECK(closed.hops == 1 && !closed.heard);
  CHECK(relay_sound_energy(vfs, sim, to, from) == 0);
  const float facing = operator->yaw_rad;
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, from);
  CHECK(operator->yaw_rad == facing);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, from, sim->player.yaw_rad, 90, to, 1));

  swat3_sim_issue_command(sim, SWAT3_CMD_COVER_HOLD);
  interact(sim);
  CHECK(sim->sa.door_open[entry] > .99f && sim->sa.door_open[!entry] == 0);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, from, to, 0, &open);
  CHECK(open.hops == 1 && open.heard && open.arrival_dir.x * side > .95f);
  CHECK(relay_sound_energy(vfs, sim, to, from) > 0);
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, from);
  CHECK(cosf(operator->yaw_rad) * side > .95f);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, from, sim->player.yaw_rad, 90, to, 0));
  CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, from, sim->player.yaw_rad, 90, to, 1));

  CHECK(move_to(sim, 0, side * 138) && !sim->player.flashlight_on);
  swat3_ui_render(&ui, sim, &settings, &canvas, &cache);
  const unsigned dark = scene_brightness(&canvas);
  const uint32_t lamp_action = swat3_ui_key_nav(&ui, sim, &settings, SDL_SCANCODE_L);
  const struct swat3_input_state lamp = {.actions = lamp_action};
  swat3_sim_step(sim, &lamp);
  CHECK(sim->player.flashlight_on);
  swat3_ui_render(&ui, sim, &settings, &canvas, &cache);
  CHECK(scene_brightness(&canvas) > dark + dark / 20);
  swat3_tex_cache_free(&cache);
  swat3_canvas_free(&canvas);

  CHECK(move_to(sim, 0, side * 55));
  swat3_sim_shout_compliance(sim);
  interact(sim);
  CHECK(sim->score.civilians_rescued == 1 && sim->score.mission_complete);
  if (entry) {
    swat3_ui_show_debrief(&ui, sim);
    CHECK(!ui.career.save_failed);
    swat3_ui_init(&ui);
    CHECK(!swat3_career_load(&ui.career, sim, save));
    CHECK(ui.career.next == 6 && ui.career.total_score == carried_score + sim->score.total_score);
  }
  return 0;
}

static int64_t ambient_energy(struct swat3_audio *audio, const struct swat3_sim *sim,
                              const struct swat3_vec3 *footstep)
{
  swat3_audio_update(audio, sim, 1, 0);
  int16_t pcm[2048];
  for (unsigned block = 0; block < 128; block++)
    swat3_audio_mix(audio, pcm, 1024);
  if (footstep) {
    swat3_audio_event(audio, SWAT3_SA_FOOTSTEP_RUN, *footstep, -1, NULL);
    swat3_audio_update(audio, sim, 1, 0);
  }
  swat3_audio_mix(audio, pcm, 1024);
  int64_t energy = 0;
  for (size_t i = 0; i < sizeof pcm / sizeof pcm[0]; i++)
    energy += abs(pcm[i]);
  return energy;
}

static int controller_press(struct swat3_ui *ui, struct swat3_sim *sim,
                            struct swat3_settings *settings, int button,
                            uint32_t expected)
{
  uint32_t pending;
  int consumed = swat3_ui_pad_nav(ui, sim, settings, button, &pending);
  SDL_Event event = {0};
  event.type = SDL_CONTROLLERBUTTONDOWN;
  event.cbutton.which = SWAT3_INPUT_SYNTHETIC_CONTROLLER;
  event.cbutton.button = (Uint8)button;
  if (!consumed)
    swat3_input_sdl_event(NULL, &event);
  struct swat3_input_state input;
  CHECK(!swat3_input_tick(&input));
  input.actions |= pending;
  CHECK(input.actions == expected);
  swat3_sim_step(sim, &input);
  event.type = SDL_CONTROLLERBUTTONUP;
  event.cbutton.which = SWAT3_INPUT_SYNTHETIC_CONTROLLER;
  swat3_input_sdl_event(NULL, &event);
  CHECK(!swat3_input_tick(&input));
  swat3_sim_step(sim, &input);
  return 0;
}

static int controller_walk_to_cutoff(struct swat3_sim *sim)
{
  SDL_Event event = {0};
  event.type = SDL_CONTROLLERAXISMOTION;
  event.caxis.which = SWAT3_INPUT_SYNTHETIC_CONTROLLER;
  event.caxis.axis = SDL_CONTROLLER_AXIS_LEFTY;
  event.caxis.value = -32767;
  swat3_input_sdl_event(NULL, &event);
  for (int t = 0; t < 110 && sim->player.pos.x < 100.f; t++) {
    struct swat3_input_state input;
    CHECK(!swat3_input_tick(&input) && input.move_y > .99f);
    swat3_sim_step(sim, &input);
  }
  event.caxis.value = 0;
  swat3_input_sdl_event(NULL, &event);
  CHECK(sim->player.pos.x >= 100.f);
  return 0;
}

static int controller_cut_generator(struct swat3_ui *ui, struct swat3_sim *sim,
                                    struct swat3_settings *settings)
{
  CHECK(sim->player.kit.active_util == SWAT3_UTIL_FLASHBANG);
  CHECK(!controller_press(ui, sim, settings, SDL_CONTROLLER_BUTTON_BACK, 0));
  CHECK(ui->cmd_menu_open);
  for (int i = 0; i < SWAT3_UTIL_TOOLKIT; i++) {
    CHECK(!controller_press(ui, sim, settings, SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
                            SWAT3_ACT_EXT_UTIL_NEXT));
    CHECK(ui->cmd_menu_open && sim->player.kit.active_util == i + 1);
  }
  CHECK(!controller_press(ui, sim, settings, SDL_CONTROLLER_BUTTON_A,
                          SWAT3_ACT_EXT_UTIL_USE));
  CHECK(!ui->cmd_menu_open && sim->player.kit.channel_kind == SWAT3_CHAN_TOOLKIT_DEVICE);
  const struct swat3_input_state idle = {0};
  for (int t = 0; t < 240 && sim->player.kit.channel_kind; t++)
    swat3_sim_step(sim, &idle);
  CHECK(sim->disarmed_devices == 1);
  return 0;
}

static int cut_generator(struct swat3_sim *sim, struct swat3_ui *ui, struct swat3_settings *settings)
{
  const struct swat3_input_state toolkit = {
    .actions = swat3_ui_key_nav(ui, sim, settings, SDL_SCANCODE_F7) |
               swat3_ui_key_nav(ui, sim, settings, SDL_SCANCODE_V)
  };
  const struct swat3_input_state idle = {0};
  swat3_sim_step(sim, &idle);
  swat3_sim_step(sim, &toolkit);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_TOOLKIT_DEVICE);
  for (int t = 0; t < 240 && sim->player.kit.channel_kind; t++)
    swat3_sim_step(sim, &idle);
  CHECK(sim->disarmed_devices == 1);
  return 0;
}

static int play_generator(struct swat3_sim *sim, struct swat3_vfs *vfs, const char *save)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&settings);
  CHECK(!swat3_career_load(&ui.career, sim, save) && ui.career.next == 6);
  int carried = ui.career.total_score;
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui.career_active && ui.mission_cursor == 6);
  CHECK(!deploy_from_briefing(&ui, sim, &settings));
  CHECK(!strcmp(sim->loaded_map, "generator"));
  CHECK(sim->sa.ncells == 2 && sim->sa.nportals == 1 && sim->ndoors == 1);

  struct swat3_npc *mechanic = NULL;
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].role == SWAT3_ROLE_CIVILIAN)
      mechanic = &sim->npcs[i];
  CHECK(mechanic && mechanic->state == SWAT3_NPC_IDLE);
  const struct swat3_vec3 from = {-30, 48, 0}, to = {128, 48, 0};
  struct swat3_sa_hearing closed, running, stopped, restored;
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, from, to, 0, &closed);
  CHECK(closed.hops == 1 && !closed.heard);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, from, 0, 90, to, 1));

  swat3_input_init(&settings);
  CHECK(!controller_press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_BACK, 0));
  for (int i = 0; i < SWAT3_CMD_COVER_HOLD; i++)
    CHECK(!controller_press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN, 0));
  CHECK(!controller_press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A,
                          SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_COVER_HOLD)));
  CHECK(sim->active_cmd == SWAT3_CMD_COVER_HOLD);
  CHECK(!controller_press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A,
                          SWAT3_ACTION_BIT(SWAT3_ACTION_USE)));
  const struct swat3_input_state idle = {0};
  for (int i = 0; i < 18; i++) swat3_sim_step(sim, &idle);
  CHECK(sim->sa.door_open[0] > .99f);
  CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, from, 0, 90, to, 1));
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, from, to, 0, &running);
  CHECK(running.hops == 1 && !running.heard && running.perceived_db > closed.perceived_db);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, to, from, 0, &restored);
  CHECK(restored.hops == 1 && restored.heard);
  float facing = mechanic->yaw_rad;
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, from);
  CHECK(mechanic->yaw_rad == facing);

  CHECK(!controller_walk_to_cutoff(sim));
  struct swat3_audio *audio = swat3_audio_create(vfs);
  struct swat3_audio *masked = swat3_audio_create(vfs);
  CHECK(audio && masked);
  int64_t hum = ambient_energy(audio, sim, NULL);
  CHECK(hum > 0 && ambient_energy(masked, sim, &from) == hum);
  swat3_audio_destroy(masked);
  struct swat3_sim_snapshot active;
  swat3_sim_export_snapshot(sim, &active);
  CHECK(!cut_generator(sim, &ui, &settings));
  CHECK(!sim->score.mission_complete);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, from, to, 0, &stopped);
  CHECK(stopped.hops == 1 && stopped.heard && stopped.arrival_dir.x < -.95f);
  CHECK(stopped.perceived_db == running.perceived_db);
  CHECK(ambient_energy(audio, sim, NULL) == 0);
  CHECK(relay_sound_energy(vfs, sim, to, from) > 0);
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, from);
  CHECK(cosf(mechanic->yaw_rad) < -.95f);

  struct swat3_sim_snapshot quiet;
  swat3_sim_export_snapshot(sim, &quiet);
  CHECK(!swat3_sim_import_snapshot(sim, &active) && sim->disarmed_devices == 0);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, from, to, 0, &restored);
  CHECK(!restored.heard && ambient_energy(audio, sim, NULL) > 0);
  CHECK(!swat3_sim_import_snapshot(sim, &quiet) && sim->disarmed_devices == 1);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, from, to, 0, &restored);
  CHECK(restored.heard && ambient_energy(audio, sim, NULL) == 0);
  swat3_audio_destroy(audio);

  CHECK(!swat3_sim_import_snapshot(sim, &active));
  CHECK(!controller_press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_B,
                          SWAT3_ACTION_BIT(SWAT3_ACTION_ORDER_WHEEL)));
  CHECK(!controller_press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A,
                          SWAT3_ACTION_BIT(SWAT3_ACTION_USE)));
  CHECK(sim->score.civilians_rescued == 1 && !sim->score.mission_complete);
  CHECK(!controller_cut_generator(&ui, sim, &settings) && sim->score.mission_complete);
  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.screen == SWAT3_UI_DEBRIEF);
  swat3_input_shutdown();
  CHECK(!ui.career.save_failed);
  swat3_ui_init(&ui);
  CHECK(!swat3_career_load(&ui.career, sim, save));
  CHECK(ui.career.next == 7 && ui.career.total_score == carried + sim->score.total_score);
  return 0;
}
static int play_east_gate(struct swat3_sim *sim, struct swat3_vfs *vfs, const char *save)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&settings);
  CHECK(!swat3_career_load(&ui.career, sim, save) && ui.career.next == 7);
  const int carried = ui.career.total_score;
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui.career_active && ui.mission_cursor == 7);
  CHECK(!deploy_from_briefing(&ui, sim, &settings));
  CHECK(!strcmp(sim->loaded_map, "eastgate"));
  CHECK(sim->sa.ncells == 3 && sim->sa.nportals == 2 && sim->ndoors == 2);

  struct swat3_npc *controller = NULL;
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].role == SWAT3_ROLE_CIVILIAN)
      controller = &sim->npcs[i];
  CHECK(controller && controller->state == SWAT3_NPC_IDLE);
  const struct swat3_vec3 entry = {-126,48,-48}, desk = {66,48,-48}, exit = {84,48,128};
  CHECK(swat3_sa_perception_cell_at(&sim->sa, entry) == 0);
  CHECK(swat3_sa_perception_cell_at(&sim->sa, desk) == 1);
  CHECK(swat3_sa_perception_cell_at(&sim->sa, exit) == 2);
  struct swat3_sa_hearing closed, first, both;
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, entry, desk, 0, &closed);
  CHECK(closed.hops == 1 && !closed.heard);
  float facing = controller->yaw_rad;
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, entry);
  CHECK(controller->yaw_rad == facing);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, entry, 0, 90, desk, 1));
  CHECK(relay_sound_energy(vfs, sim, desk, entry) == 0);

  swat3_sim_issue_command(sim, SWAT3_CMD_COVER_HOLD);
  interact(sim);
  CHECK(sim->sa.door_open[0] > .99f && sim->sa.door_open[1] == 0);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, entry, desk, 0, &first);
  CHECK(first.hops == 1 && first.heard && first.arrival_dir.x < -.95f);
  CHECK(relay_sound_energy(vfs, sim, desk, entry) > 0);
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, entry);
  CHECK(cosf(controller->yaw_rad) < -.95f);
  CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, entry, 0, 90, desk, 1));

  struct swat3_sim_snapshot before_dispatch;
  swat3_sim_export_snapshot(sim, &before_dispatch);
  CHECK(move_to(sim, 0, 84) && move_to(sim, 1, 0));
  /* Isolate a premature exit from the shared door and cuff interaction. */
  sim->doors[1].target_deg = sim->doors[1].max_deg;
  const struct swat3_input_state idle = {0};
  for (int t = 0; t < 18; t++) swat3_sim_step(sim, &idle);
  CHECK(move_to(sim, 1, 91));
  CHECK(swat3_sa_perception_cell_at(&sim->sa, sim->player.pos) == 2);
  CHECK(!sim->score.civilians_rescued && !sim->score.mission_complete);
  CHECK(!swat3_sim_import_snapshot(sim, &before_dispatch));

  CHECK(move_to(sim, 0, 35));
  swat3_sim_shout_compliance(sim);
  interact(sim);
  CHECK(sim->score.civilians_rescued == 1 && !sim->score.mission_complete);

  CHECK(move_to(sim, 0, 84) && move_to(sim, 1, 0));
  const float forward = 1.5707963f;
  const struct swat3_vec3 near_door = {84,48,0};
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, near_door, forward, 90, exit, 1));
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, entry, exit, 0, &first);
  interact(sim);
  CHECK(sim->sa.door_open[1] > .99f && !sim->score.mission_complete);
  CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, near_door, forward, 90, exit, 1));
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, entry, .7f, 120, exit, 1));
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, entry, exit, 0, &both);
  CHECK(both.hops == 2 && both.heard && both.arrival_dir.z < -.95f);
  CHECK(both.perceived_db > first.perceived_db + 10.f);
  CHECK(relay_sound_energy(vfs, sim, exit, entry) > 0);

  struct swat3_sim_snapshot before_exit;
  swat3_sim_export_snapshot(sim, &before_exit);
  CHECK(move_to(sim, 1, 91) && sim->score.mission_complete);
  CHECK(!swat3_sim_import_snapshot(sim, &before_exit) && !sim->score.mission_complete);
  CHECK(move_to(sim, 1, 91) && sim->score.mission_complete);
  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.screen == SWAT3_UI_DEBRIEF && !ui.career.save_failed);

  swat3_ui_init(&ui);
  CHECK(!swat3_career_load(&ui.career, sim, save));
  CHECK(ui.career.next == 8 && ui.career.total_score == carried + sim->score.total_score);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(ui.career_active && ui.screen == SWAT3_UI_MISSION_SELECT);
  struct swat3_canvas canvas;
  CHECK(!swat3_canvas_init(&canvas, 800, 450));
  swat3_ui_render(&ui, sim, &settings, &canvas, NULL);
  CHECK(ui.nbtns == 1 && ui.btns[0].id == 4);
  swat3_canvas_free(&canvas);
  return 0;
}

struct scene_property_patch {
  const char *original, *replacement;
  size_t length;
};

static int reject_mission_properties(struct swat3_sim *sim, struct swat3_vfs *vfs,
                                      size_t mission, const struct scene_property_patch *variants,
                                      size_t count)
{
  const char *map = sim->missions[mission].map_name;
  char filename[72];
  snprintf(filename, sizeof filename, "%s.scn", map);

  uint8_t *scn = NULL;
  size_t len = 0;
  CHECK(!swat3_vfs_slurp_basename(vfs, filename, &scn, &len));
  char dir[] = "./bad-mission.XXXXXX";
  CHECK(mkdtemp(dir));
  char path[sizeof dir + sizeof filename + 1];
  snprintf(path, sizeof path, "%s/%s", dir, filename);
  const struct swat3_input_state walk = {.move_y = 1};
  swat3_sim_step(sim, &walk);
  const uint64_t tick = sim->tick;
  const float previous_x = sim->player.pos.x;
  const struct swat3_scn_poly *previous_layout = sim->scn.polys;

  for (size_t i = 0; i < count; i++) {
    size_t offset = 0;
    size_t n = variants[i].length;
    CHECK(n <= len);
    while (offset <= len - n && memcmp(scn + offset, variants[i].original, n))
      offset++;
    CHECK(offset <= len - n);
    memcpy(scn + offset, variants[i].replacement, n);
    FILE *fp = fopen(path, "wb");
    CHECK(fp && fwrite(scn, 1, len, fp) == len && !fclose(fp));
    if (!i) CHECK(!swat3_vfs_mount_dir(vfs, dir));
    CHECK(swat3_sim_load_mission(sim, map) != 0);
    CHECK(!strcmp(sim->loaded_map, "relayannex") && sim->loaded == 1);
    CHECK(sim->tick == tick && sim->player.pos.x == previous_x && sim->scn.polys == previous_layout);
    CHECK(!sim->required_devices && !sim->mission_exit_cell &&
          sim->sa.ncells == 2 && sim->sa.nportals == 1);
    if (!i) {
      struct swat3_ui ui;
      struct swat3_settings settings;
      struct swat3_canvas canvas;
      struct swat3_tex_cache cache;
      swat3_ui_init(&ui);
      swat3_settings_defaults(&settings);
      CHECK(!swat3_canvas_init(&canvas, 800, 450));
      swat3_tex_cache_init(&cache, vfs);
      ui.screen = SWAT3_UI_ARMORY;
      ui.mission_cursor = mission;
      const swat3_weapon_id previous_primary = sim->player.kit.primary_wpn;
      const enum swat3_roe_mode previous_roe = sim->roe_mode;
      ui.chosen_primary = swat3_weapon_next(&sim->weapons, previous_primary, 0);
      CHECK(ui.chosen_primary != previous_primary);
      ui.chosen_roe = previous_roe == SWAT3_ROE_STEALTH ? SWAT3_ROE_DYNAMIC : SWAT3_ROE_STEALTH;
      CHECK(tap_menu_button(&ui, sim, &settings, &canvas, &cache, 2));
      CHECK(ui.screen == SWAT3_UI_ARMORY && ui.launch_failed);
      swat3_ui_render(&ui, sim, &settings, &canvas, &cache);
      size_t visible_warning = 0;
      for (unsigned y = 58; y < 66; y++)
        for (unsigned x = 38; x < 210; x++)
          visible_warning += canvas.fb[y * canvas.w + x] == 0xff9f43ffu;
      CHECK(visible_warning > 50);
      CHECK(!strcmp(sim->loaded_map, "relayannex"));
      CHECK(sim->player.kit.primary_wpn == previous_primary && sim->roe_mode == previous_roe);
      swat3_tex_cache_free(&cache);
      swat3_canvas_free(&canvas);
    }
    memcpy(scn + offset, variants[i].original, n);
  }
  free(scn);
  CHECK(!unlink(path) && !rmdir(dir));
  return 0;
}

static int reject_invalid_objectives(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  static const struct scene_property_patch generator[] = {
    {"NoiseCell\0generator_hall", "NoiseCell\0missing_cell__", sizeof "NoiseCell\0generator_hall"},
    {"QuietNoiseLevel\0000", "QuietNoiseLevel\0009", sizeof "QuietNoiseLevel\0000"},
    {"spawnflags\00032", "spawnflags\00000", sizeof "spawnflags\00032"},
    {"SilencedWithCell\0generator_hall", "SilencedWithCell\0missing_cell__",
     sizeof "SilencedWithCell\0generator_hall"}
  };
  static const struct scene_property_patch exit[] = {
    {"MissionExitCell\0Exit Platform", "MissionExitCell\0Missing Lobby",
     sizeof "MissionExitCell\0Exit Platform"}
  };
  CHECK(!reject_mission_properties(sim, vfs, 6, generator, sizeof generator / sizeof generator[0]));
  CHECK(!reject_mission_properties(sim, vfs, 7, exit, sizeof exit / sizeof exit[0]));
  return 0;
}

static int test_campaign_room_taps(struct swat3_sim *sim)
{
  static const struct {
    const char *name;
    int count, delay;
  } expected[] = {
    {"field_dry", 0, 0},
    {"field_office", 1, 551},
    {"field_service", 2, 1433},
    {"field_hall", 3, 2315},
    {"intake_dry", 0, 0},
    {"turbine_hall", 2, 1103}
  };
  enum { FRAMES = 10000 };
  int16_t stereo[FRAMES * 2];
  int16_t pulse[] = {16000};
  const struct swat3_pcm clip = {22050, 1, pulse};
  struct swat3_sa_world *mixer = calloc(1, sizeof *mixer);
  CHECK(mixer);
  for (size_t m = 0; m < sim->nmissions; m++) {
    const char *map = sim->missions[m].map_name;
    CHECK(!swat3_sim_load_mission(sim, map));
    int reflected_rooms = 0;
    for (int slot = 0; slot < sim->sa.ncells; slot++) {
      const struct swat3_sa_cell *room = &sim->sa.cells[slot];
      CHECK(room->sound_environment);
      size_t p = 0;
      while (p < sizeof expected / sizeof expected[0] &&
             strcmp(room->sound_environment, expected[p].name) != 0)
        p++;
      CHECK(p < sizeof expected / sizeof expected[0]);
      CHECK(room->echo.count == expected[p].count && room->echo.delay_frames == expected[p].delay);
      const struct swat3_vec3 pos = room->center;
      CHECK(swat3_sa_perception_cell_at(&sim->sa, pos) == slot);
      swat3_sa_init(mixer);
      CHECK(swat3_sa_trigger_voice_in_world(mixer, &sim->sa, &clip,
                                          SWAT3_SA_GUNSHOT_UNSUPPRESSED, pos, pos, 0) >= 0);
      swat3_sa_mix_stereo(mixer, stereo, FRAMES);
      CHECK(stereo[0] > 0);
      const int delay = expected[p].delay;
      int preceding = 0;
      for (int frame = 1; frame < FRAMES; frame++) {
        int value = stereo[2 * frame];
        CHECK(value == stereo[2 * frame + 1]);
        if (delay && frame % delay == 0 && frame / delay <= expected[p].count) {
          CHECK(value > 0 && (!preceding || abs(preceding - value * 2) <= 1));
          preceding = value;
        } else {
          CHECK(value == 0);
        }
      }
      reflected_rooms += preceding > 0;
    }
    CHECK(reflected_rooms > 0);
  }
  free(mixer);
  return 0;
}

static void select_menu_option(struct swat3_ui *ui, struct swat3_sim *sim, int option)
{
  ui->selected_idx = option;
  (void)swat3_ui_key_nav(ui, sim, NULL, SDL_SCANCODE_RETURN);
}

static int test_pack_resume(const char *game_data, const struct swat3_sim *combined)
{
  struct swat3_sim *base = calloc(1, sizeof *base);
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(base && vfs && !swat3_vfs_mount_gamedata(vfs, game_data));
  CHECK(!swat3_sim_init(base, vfs) && swat3_sim_career_count(base) == 1);

  char root[1024], dir[] = "pack-resume.XXXXXX";
  CHECK(mkdtemp(dir) && getcwd(root, sizeof root));
  char data_home[sizeof root + sizeof dir];
  snprintf(data_home, sizeof data_home, "%s/%s", root, dir);
  const char *old_home = getenv("XDG_DATA_HOME");
  char *saved_home = old_home ? strdup(old_home) : NULL;
  CHECK(!old_home || saved_home);
  CHECK(!setenv("XDG_DATA_HOME", data_home, 1));
  char base_save[SWAT3_CAREER_PATH_SIZE], combined_save[SWAT3_CAREER_PATH_SIZE];
  CHECK(!swat3_career_default_path(base_save, base));
  CHECK(!swat3_career_default_path(combined_save, combined));
  CHECK(!strcmp(base_save, combined_save));
  CHECK(saved_home ? !setenv("XDG_DATA_HOME", saved_home, 1) : !unsetenv("XDG_DATA_HOME"));
  free(saved_home);

  struct swat3_ui ui;
  swat3_ui_init(&ui);
  CHECK(!swat3_career_load(&ui.career, base, base_save));
  select_menu_option(&ui, base, 1);
  CHECK(ui.career_active && ui.screen == SWAT3_UI_MISSION_SELECT);
  select_menu_option(&ui, base, 2);
  CHECK(ui.screen == SWAT3_UI_ROSTER);
  select_menu_option(&ui, base, 0);
  CHECK(base->squad_id == 2);
  select_menu_option(&ui, base, 2);
  uint8_t original_camo = base->active_camo;
  select_menu_option(&ui, base, 6);
  CHECK(base->active_camo != original_camo);
  select_menu_option(&ui, base, 10);
  CHECK(ui.screen == SWAT3_UI_ARMORY);
  select_menu_option(&ui, base, 0);
  CHECK(ui.chosen_primary != base->weapons.primary);
  select_menu_option(&ui, base, 1);
  CHECK(ui.chosen_roe == SWAT3_ROE_DYNAMIC);
  select_menu_option(&ui, base, 2);
  CHECK(ui.screen == SWAT3_UI_IN_GAME && base->player.kit.primary_wpn == ui.chosen_primary);
  uint8_t squad_slots[sizeof base->squad_slots];
  memcpy(squad_slots, base->squad_slots, sizeof squad_slots);
  char camo_key[sizeof base->roster.camos[0].id];
  strcpy(camo_key, base->roster.camos[base->active_camo].id);
  char primary_key[sizeof base->weapons.defs[0].key], sidearm_key[sizeof primary_key];
  strcpy(primary_key, base->weapons.defs[base->player.kit.primary_wpn].key);
  strcpy(sidearm_key, base->weapons.defs[base->player.kit.sidearm].key);
  base->roe_mode = SWAT3_ROE_STEALTH;
  struct swat3_input_state input = {.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_USE)};
  swat3_sim_step(base, &input);
  for (int tick = 0; tick < 16; tick++)
    swat3_sim_step(base, &(struct swat3_input_state){0});
  swat3_sim_shout_compliance(base);
  for (int tick = 0; tick < 90 && base->player.pos.x < 75.f; tick++)
    swat3_sim_step(base, &(struct swat3_input_state){.move_y = 1.0f});
  swat3_sim_step(base, &input);
  CHECK(base->score.mission_complete && base->score.civilians_rescued == 1);
  swat3_ui_show_debrief(&ui, base);
  CHECK(ui.career.next == 1 && !ui.career.save_failed && ui.career.total_score > 0);
  int score = ui.career.last_score;
  FILE *save_file = fopen(base_save, "r");
  char header[32];
  CHECK(save_file && fgets(header, sizeof header, save_file) && !fclose(save_file));
  CHECK(!strcmp(header, "SWAT3PORT-CAREER 4\n"));
  swat3_sim_shutdown(base);
  free(base);
  swat3_vfs_destroy(vfs);

  struct swat3_sim *resumed = calloc(1, sizeof *resumed);
  CHECK(resumed && !swat3_sim_init(resumed, combined->vfs));
  swat3_ui_init(&ui);
  CHECK(!swat3_ui_load_career(&ui, resumed, combined_save));
  CHECK(ui.career.next == 1 && ui.career.last_score == score && ui.career.total_score == score);
  CHECK(resumed->squad_id == 2 && !memcmp(resumed->squad_slots, squad_slots, sizeof squad_slots));
  CHECK(resumed->player.officer_id == squad_slots[0]);
  CHECK(resumed->active_camo < resumed->roster.ncamos &&
        !strcmp(resumed->roster.camos[resumed->active_camo].id, camo_key));
  CHECK(ui.chosen_primary == swat3_weapon_find(&resumed->weapons, primary_key));
  CHECK(ui.chosen_sidearm == swat3_weapon_find(&resumed->weapons, sidearm_key));
  CHECK(ui.chosen_roe == SWAT3_ROE_DYNAMIC);
  select_menu_option(&ui, resumed, 1);
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT && ui.mission_cursor == 1);
  CHECK(!strcmp(resumed->missions[ui.mission_cursor].map_name, "switchyard"));
  const struct swat3_campaign_chapter *chapter = swat3_sim_career_chapter(resumed, ui.mission_cursor);
  CHECK(chapter && !strcmp(chapter->title, "Service Corridor"));
  select_menu_option(&ui, resumed, 2);
  CHECK(ui.screen == SWAT3_UI_ROSTER);
  select_menu_option(&ui, resumed, 10);
  CHECK(ui.screen == SWAT3_UI_ARMORY);
  select_menu_option(&ui, resumed, 2);
  CHECK(ui.screen == SWAT3_UI_IN_GAME && resumed->current_mission == 1);
  CHECK(resumed->player.kit.primary_wpn == ui.chosen_primary && resumed->roe_mode == ui.chosen_roe);
  CHECK(!memcmp(resumed->squad_slots, squad_slots, sizeof squad_slots));

  resumed->weapons.defs[ui.chosen_primary].key[0] = '?';
  swat3_ui_init(&ui);
  CHECK(!swat3_ui_load_career(&ui, resumed, combined_save));
  CHECK(ui.career.next == 1 && ui.chosen_primary == SWAT3_NO_WEAPON &&
        ui.chosen_sidearm == swat3_weapon_find(&resumed->weapons, sidearm_key));
  swat3_sim_shutdown(resumed);
  free(resumed);

  char lock[sizeof base_save + sizeof ".lock"];
  char save_dir[sizeof data_home + sizeof "/swat3port"];
  snprintf(lock, sizeof lock, "%s.lock", base_save);
  snprintf(save_dir, sizeof save_dir, "%s/swat3port", data_home);
  CHECK(!unlink(base_save) && !unlink(lock) && !rmdir(save_dir) && !rmdir(dir));
  return 0;
}

static int reject_invalid_packs(const char *game_data, const char *mission_pack)
{
  static const char *const invalid[] = {
    "chapter Duplicate\nmission relayannex\n",
    "chapter Unknown\nmission nonexistent\n",
    "chapter Empty\n",
    "mission switchyard\n"
  };
  char overlay[] = "pack-invalid.XXXXXX";
  CHECK(mkdtemp(overlay));
  char shared[sizeof overlay + sizeof "/shared"];
  char campaign[sizeof overlay + sizeof "/shared/campaign"];
  char version[sizeof overlay + sizeof "/shared/campaign/v1"];
  char path[sizeof overlay + sizeof "/shared/campaign/v1/append.txt"];
  snprintf(shared, sizeof shared, "%s/shared", overlay);
  snprintf(campaign, sizeof campaign, "%s/campaign", shared);
  snprintf(version, sizeof version, "%s/v1", campaign);
  snprintf(path, sizeof path, "%s/append.txt", version);
  CHECK(!mkdir(shared, 0700) && !mkdir(campaign, 0700) && !mkdir(version, 0700));
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim);
  for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
    FILE *file = fopen(path, "w");
    CHECK(file && fprintf(file, "SWAT3PORT-CAMPAIGN 1\n%s", invalid[i]) > 0);
    CHECK(!fclose(file));
    struct swat3_vfs *vfs = swat3_vfs_create();
    CHECK(vfs && !swat3_vfs_mount_gamedata(vfs, game_data) && !swat3_vfs_mount_dir(vfs, overlay));
    CHECK(swat3_sim_init(sim, vfs) != 0);
    swat3_vfs_destroy(vfs);
  }
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && !swat3_vfs_mount_mission_pack(vfs, mission_pack));
  CHECK(swat3_sim_init(sim, vfs) != 0);
  swat3_vfs_destroy(vfs);
  free(sim);
  CHECK(!unlink(path) && !rmdir(version) && !rmdir(campaign) && !rmdir(shared) && !rmdir(overlay));
  return 0;
}

static uint32_t fixture_u32(const uint8_t *bytes)
{
  return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
         (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static void fixture_put_u32(uint8_t *bytes, uint32_t value)
{
  for (unsigned i = 0; i < 4; i++)
    bytes[i] = (uint8_t)(value >> (8u * i));
}

static int test_door_after_empty_brushes(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  enum { PAD_BRUSHES = 256, BRUSH_HEADER_BYTES = 40, PADDING = PAD_BRUSHES * BRUSH_HEADER_BYTES };
  uint8_t *source;
  size_t size;
  CHECK(!swat3_vfs_slurp_basename(vfs, "relayannex.scn", &source, &size));
  CHECK(size >= 0x98 && !memcmp(source, "NCSM", 4));
  const uint32_t brush_start = fixture_u32(source + 0x1c);
  const uint32_t entities = fixture_u32(source + 0x28);
  CHECK(brush_start >= 0x98 && brush_start < entities && entities < size);
  CHECK(fixture_u32(source + 0x20) == entities - brush_start);

  /* Insert empty brushes before the authored door and adjust its entity ID. */
  uint8_t *padded = calloc(size + PADDING, 1);
  CHECK(padded);
  memcpy(padded, source, brush_start);
  memcpy(padded + brush_start + PADDING, source + brush_start, size - brush_start);
  fixture_put_u32(padded + 0x20, entities - brush_start + PADDING);
  fixture_put_u32(padded + 0x28, entities + PADDING);
  for (unsigned i = 0; i < PAD_BRUSHES; i++)
    fixture_put_u32(padded + brush_start + i * BRUSH_HEADER_BYTES + 0x24, BRUSH_HEADER_BYTES);

  unsigned doors = 0;
  size_t offset = entities;
  for (uint32_t i = 0; i < fixture_u32(source + 0x0c); i++) {
    CHECK(size - offset >= 8);
    const uint32_t properties = fixture_u32(source + offset);
    if (fixture_u32(source + offset + 4) == 1) {
      fixture_put_u32(padded + offset + PADDING + 4, PAD_BRUSHES + 1);
      doors++;
    }
    offset += 8;
    for (uint32_t j = 0; j < properties; j++) {
      CHECK(size - offset >= 4);
      const uint32_t lengths = fixture_u32(source + offset);
      const size_t pair_size = (lengths & 0xffffu) + (lengths >> 16);
      offset += 4;
      CHECK(pair_size <= size - offset);
      offset += pair_size;
    }
  }
  CHECK(doors == 1 && offset == size);
  free(source);
  char dir[] = "./large-door.XXXXXX";
  CHECK(mkdtemp(dir));
  char path[sizeof dir + sizeof "/relayannex.scn"];
  snprintf(path, sizeof path, "%s/relayannex.scn", dir);
  FILE *fp = fopen(path, "wb");
  CHECK(fp && fwrite(padded, 1, size + PADDING, fp) == size + PADDING && !fclose(fp));
  free(padded);

  CHECK(!swat3_vfs_mount_dir(vfs, dir));
  CHECK(!swat3_sim_load_mission(sim, "relayannex"));
  CHECK(sim->scn.nsubmodels == PAD_BRUSHES + 1 && sim->ndoors == 1);
  CHECK(sim->doors[0].submodel_idx == PAD_BRUSHES && sim->sub_xfms);
  const struct swat3_vec3 from = {-48, 48, 0}, to = {48, 48, 0};
  CHECK(!swat3_sa_segment_clear(&sim->sa, &sim->scn, from, to));
  CHECK(relay_sound_energy(vfs, sim, to, from) == 0);

  const struct swat3_input_state use = {.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_USE)};
  const struct swat3_input_state idle = {0};
  swat3_sim_step(sim, &use);
  for (unsigned tick = 0; tick < 16; tick++)
    swat3_sim_step(sim, &idle);
  const float open = sim->doors[0].open_deg;
  CHECK(open != 0.f && sim->sub_xfms[PAD_BRUSHES].yaw_deg == open);
  CHECK(swat3_sa_segment_clear(&sim->sa, &sim->scn, from, to));
  CHECK(relay_sound_energy(vfs, sim, to, from) > 0);

  struct swat3_sim_snapshot snapshot;
  swat3_sim_export_snapshot(sim, &snapshot);
  CHECK(!swat3_sim_load_mission(sim, "synthetic") && !sim->sub_xfms);
  CHECK(!swat3_sim_import_snapshot(sim, &snapshot));
  CHECK(sim->scn.nsubmodels == PAD_BRUSHES + 1 && sim->doors[0].submodel_idx == PAD_BRUSHES);
  CHECK(sim->sub_xfms[PAD_BRUSHES].yaw_deg == open && sim->sa.door_open[0] == 1.f);
  CHECK(swat3_sa_segment_clear(&sim->sa, &sim->scn, from, to));
  CHECK(!unlink(path) && !rmdir(dir));
  return 0;
}

struct coop_footsteps {
  struct swat3_audio *audio;
  struct swat3_vec3 source;
  unsigned running, walking;
};

static void capture_coop_footstep(void *ctx, enum swat3_sa_event_kind kind,
                                   struct swat3_vec3 source, swat3_weapon_id weapon,
                                   const char *cue)
{
  struct coop_footsteps *heard = ctx;
  if (kind == SWAT3_SA_FOOTSTEP_RUN)
    heard->running++;
  else if (kind == SWAT3_SA_FOOTSTEP_STEALTH)
    heard->walking++;
  else
    return;
  heard->source = source;
  swat3_audio_event(heard->audio, kind, source, weapon, cue);
}

static int test_coop_footsteps(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  enum { LEAD_AND_TWO_PEERS = 7, TICKS_PER_STEP = SWAT3_TICK_RATE_HZ / 2,
         AUDIO_FRAMES = SWAT3_AUDIO_RATE / SWAT3_TICK_RATE_HZ };
  for (int door_open = 0; door_open <= 1; door_open++) {
    CHECK(!swat3_sim_load_mission(sim, "relayannex"));
    if (door_open)
      interact(sim);
    CHECK(sim->sa.door_open[0] == (float)door_open);
    struct swat3_npc *officers[2] = {0};
    struct swat3_npc *technician = NULL;
    unsigned count = 0;
    for (size_t i = 0; i < sim->nnpcs; i++) {
      struct swat3_npc *npc = &sim->npcs[i];
      if (!npc->active)
        continue;
      if (npc->role == SWAT3_ROLE_OFFICER && count < 2)
        officers[count++] = npc;
      if (npc->role == SWAT3_ROLE_CIVILIAN)
        technician = npc;
    }
    CHECK(count == 2 && technician);
    const struct swat3_vec3 start = {-60, 0, 0};
    sim->player.pos = (struct swat3_vec3){-150, 0, 0};
    officers[0]->pos = start;
    officers[0]->yaw_rad = 0;
    officers[1]->pos = (struct swat3_vec3){48, 0, 0};
    officers[1]->yaw_rad = 1.5707963f;
    technician->pos = (struct swat3_vec3){80, 0, 0};
    technician->yaw_rad = 1.5707963f;
    const float facing = technician->yaw_rad;

    struct coop_footsteps heard = {.audio = swat3_audio_create(vfs)};
    struct swat3_audio *control = swat3_audio_create(vfs);
    CHECK(heard.audio && control);
    int16_t pcm[2 * AUDIO_FRAMES], baseline[2 * AUDIO_FRAMES];
    swat3_audio_update(heard.audio, sim, 1, 2);
    swat3_audio_update(control, sim, 1, 2);
    sim->sound_sink = capture_coop_footstep;
    sim->sound_ctx = &heard;
    struct swat3_input_state input[3] = {
      {0}, {.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_RUN), .move_x = .10f}, {0}
    };
    int64_t left = 0, right = 0;
    for (int frame = 0; frame < TICKS_PER_STEP; frame++) {
      swat3_sim_step_coop(sim, LEAD_AND_TWO_PEERS, input, 3);
      swat3_audio_update(heard.audio, sim, 1, 2);
      swat3_audio_update(control, sim, 1, 2);
      swat3_audio_mix(heard.audio, pcm, AUDIO_FRAMES);
      swat3_audio_mix(control, baseline, AUDIO_FRAMES);
      for (unsigned sample = 0; sample < AUDIO_FRAMES; sample++) {
        left += abs(pcm[2 * sample] - baseline[2 * sample]);
        right += abs(pcm[2 * sample + 1] - baseline[2 * sample + 1]);
      }
    }
    CHECK(heard.running == 1 && heard.walking == 0);
    CHECK(heard.source.x == start.x && heard.source.z < start.z);
    CHECK(door_open ? left > right : left == 0 && right == 0);
    CHECK(door_open ? cosf(technician->yaw_rad) < -.95f : technician->yaw_rad == facing);

    input[1].actions = 0;
    for (int frame = 0; frame < TICKS_PER_STEP; frame++)
      swat3_sim_step_coop(sim, LEAD_AND_TWO_PEERS, input, 3);
    CHECK(heard.running == 1 && heard.walking == 1);

    input[1].move_x = 0;
    for (int frame = 0; frame < TICKS_PER_STEP; frame++)
      swat3_sim_step_coop(sim, LEAD_AND_TWO_PEERS, input, 3);
    CHECK(heard.running == 1 && heard.walking == 1);

    officers[0]->pos = (struct swat3_vec3){-245, 0, 0};
    input[1].move_y = -1;
    for (int frame = 0; frame < TICKS_PER_STEP; frame++)
      swat3_sim_step_coop(sim, LEAD_AND_TWO_PEERS, input, 3);
    CHECK(officers[0]->pos.x == -245.f && heard.running == 1 && heard.walking == 1);
    sim->sound_sink = NULL;
    sim->sound_ctx = NULL;
    swat3_audio_destroy(heard.audio);
    swat3_audio_destroy(control);
  }
  return 0;
}

static int test_coop_stance(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  CHECK(!swat3_sim_load_mission(sim, "relayannex"));
  enum { TWO_PEERS = 7 };
  struct swat3_npc *officers[2];
  unsigned count = 0;
  for (size_t i = 0; i < sim->nnpcs && count < 2; i++)
    if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      officers[count++] = &sim->npcs[i];
  CHECK(count == 2);
  officers[0]->pos = (struct swat3_vec3){-60.f, 0.f, 0.f};
  officers[0]->yaw_rad = 0.f;
  officers[1]->pos = (struct swat3_vec3){-70.f, 0.f, 32.f};
  officers[1]->yaw_rad = 0.f;
  struct swat3_input_state input[3] = {
    {0},
    {.actions = SWAT3_ACT_EXT_CROUCH | SWAT3_ACTION_BIT(SWAT3_ACTION_LEAN_LEFT)},
    {.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_LEAN_RIGHT)}
  };

  swat3_sim_step_coop(sim, TWO_PEERS, input, 3);
  CHECK(officers[0]->crouched && !officers[1]->crouched && !sim->player.crouched);
  CHECK(officers[0]->lean == -.25f && officers[1]->lean == .25f && sim->player.lean == 0.f);
  input[1].move_y = input[2].move_y = 1.f;
  swat3_sim_step_coop(sim, TWO_PEERS, input, 3);
  CHECK(officers[0]->crouched && officers[0]->lean == -.4375f && officers[1]->lean == .4375f);
  CHECK(fabsf(officers[0]->pos.x - (-60.f + 3.6f * .6f)) < .001f);
  CHECK(fabsf(officers[1]->pos.x - (-70.f + 3.6f)) < .001f);

  struct swat3_sim *joined = calloc(1, sizeof *joined);
  struct swat3_sim_snapshot *snapshot = malloc(sizeof *snapshot);
  CHECK(joined && snapshot && !swat3_sim_init(joined, vfs));
  swat3_sim_export_snapshot(sim, snapshot);
  CHECK(!swat3_sim_import_snapshot(joined, snapshot));
  const size_t first = (size_t)(officers[0] - sim->npcs);
  const size_t second = (size_t)(officers[1] - sim->npcs);
  CHECK(joined->npcs[first].crouched && joined->npcs[first].lean == -.4375f);
  CHECK(!joined->npcs[second].crouched && joined->npcs[second].lean == .4375f);
  struct swat3_ui ui;
  struct swat3_camera view;
  swat3_ui_init(&ui);
  ui.local_slot = 1;
  swat3_ui_game_camera(&ui, joined, &view);
  CHECK(view.pos.y == joined->npcs[first].pos.y + 38.f);
  CHECK(view.pos.z == joined->npcs[first].pos.z + 5.25f && view.roll_rad < 0.f);
  ui.local_slot = 2;
  swat3_ui_game_camera(&ui, joined, &view);
  CHECK(view.pos.y == joined->npcs[second].pos.y + 58.f);
  CHECK(view.pos.z == joined->npcs[second].pos.z - 5.25f && view.roll_rad > 0.f);
  struct swat3_replay host_hash, joined_hash;
  swat3_replay_init(&host_hash);
  swat3_replay_init(&joined_hash);
  swat3_sim_mix_coop_replay(sim, &host_hash);
  swat3_sim_mix_coop_replay(joined, &joined_hash);
  CHECK(swat3_replay_digest(&host_hash) == swat3_replay_digest(&joined_hash));
  joined->npcs[first].lean = 0.f;
  swat3_replay_init(&joined_hash);
  swat3_sim_mix_coop_replay(joined, &joined_hash);
  CHECK(swat3_replay_digest(&host_hash) != swat3_replay_digest(&joined_hash));

  snapshot->npcs[first].lean = NAN;
  snapshot->npcs[second].lean = 8.f;
  CHECK(!swat3_sim_import_snapshot(joined, snapshot));
  CHECK(joined->npcs[first].lean == 0.f && joined->npcs[second].lean == 1.f);
  swat3_sim_shutdown(joined);
  free(joined);
  free(snapshot);

  input[1] = (struct swat3_input_state){0};
  input[2] = (struct swat3_input_state){0};
  swat3_sim_step_coop(sim, TWO_PEERS, input, 3);
  CHECK(officers[0]->lean == -.328125f && officers[1]->lean == .328125f);
  input[1].actions = SWAT3_ACT_EXT_CROUCH;
  swat3_sim_step_coop(sim, TWO_PEERS, input, 3);
  CHECK(!officers[0]->crouched);
  swat3_sim_step_coop(sim, 1, input, 3);
  CHECK(!officers[0]->crouched && officers[0]->lean == 0.f && officers[1]->lean == 0.f);
  input[1].actions = SWAT3_ACT_EXT_CROUCH;
  swat3_sim_step_coop(sim, TWO_PEERS, input, 3);
  CHECK(officers[0]->crouched && !officers[1]->crouched);
  return 0;
}

static int test_coop_light_view(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  CHECK(!swat3_sim_load_mission(sim, "signalvault"));
  swat3_sim_issue_command(sim, SWAT3_CMD_COVER_HOLD);
  interact(sim);
  CHECK(sim->sa.door_open[0] > .99f);
  size_t slot = 0;
  while (slot < sim->nnpcs &&
         (!sim->npcs[slot].active || sim->npcs[slot].role != SWAT3_ROLE_OFFICER))
    slot++;
  CHECK(slot < sim->nnpcs);
  struct swat3_npc *officer = &sim->npcs[slot];
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, officer->kit.active_wpn);
  CHECK(gun && gun->flashlight && !officer->flashlight_on);
  officer->pos = (struct swat3_vec3){-138, 0, 0};
  officer->yaw_rad = 0;
  officer->pitch_rad = 0;
  sim->player.pos = (struct swat3_vec3){-214, 0, 64};

  struct swat3_settings settings;
  swat3_settings_defaults(&settings);
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  ui.local_slot = 1;
  struct swat3_canvas canvas;
  CHECK(!swat3_canvas_init(&canvas, 800, 450));
  struct swat3_tex_cache cache;
  swat3_tex_cache_init(&cache, vfs);
  swat3_ui_render(&ui, sim, &settings, &canvas, &cache);
  const unsigned dark = scene_brightness(&canvas);

  struct swat3_input_state input[2] = {{0}, {0}};
  input[1].actions = swat3_ui_key_nav(&ui, sim, &settings, SDL_SCANCODE_L);
  CHECK(input[1].actions == SWAT3_ACT_EXT_FLASHLIGHT);
  swat3_sim_step_coop(sim, 3, input, 2);
  swat3_ui_render(&ui, sim, &settings, &canvas, &cache);
  const unsigned bright = scene_brightness(&canvas);
  CHECK(bright > dark + dark / 20 && officer->flashlight_on && !sim->player.flashlight_on);

  swat3_sim_step_coop(sim, 3, input, 2);
  swat3_ui_render(&ui, sim, &settings, &canvas, &cache);
  CHECK(scene_brightness(&canvas) > dark + dark / 20);

  struct swat3_sim *joined = calloc(1, sizeof *joined);
  struct swat3_sim_snapshot *snapshot = malloc(sizeof *snapshot);
  CHECK(joined && snapshot && !swat3_sim_init(joined, vfs));
  swat3_sim_export_snapshot(sim, snapshot);
  CHECK(!swat3_sim_import_snapshot(joined, snapshot) && joined->npcs[slot].flashlight_on);
  struct swat3_replay host, peer;
  swat3_replay_init(&host);
  swat3_replay_init(&peer);
  swat3_sim_mix_replay(sim, &host);
  swat3_sim_mix_replay(joined, &peer);
  CHECK(swat3_replay_digest(&host) == swat3_replay_digest(&peer));
  swat3_ui_render(&ui, joined, &settings, &canvas, &cache);
  CHECK(scene_brightness(&canvas) > dark + dark / 20);
  swat3_sim_shutdown(joined);
  free(joined);
  free(snapshot);

  input[1].actions = 0;
  swat3_sim_step_coop(sim, 3, input, 2);
  (void)swat3_ui_pad_nav(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_RIGHTSTICK, &input[1].actions);
  CHECK(input[1].actions == SWAT3_ACT_EXT_FLASHLIGHT);
  swat3_sim_step_coop(sim, 3, input, 2);
  swat3_ui_render(&ui, sim, &settings, &canvas, &cache);
  CHECK(scene_brightness(&canvas) < bright - bright / 20 && !officer->flashlight_on);

  swat3_sim_step_coop(sim, 1, input, 2);
  CHECK(!officer->flashlight_on && !officer->human_controlled);
  swat3_sim_step_coop(sim, 3, input, 2);
  CHECK(officer->flashlight_on && officer->human_controlled);
  swat3_sim_step_coop(sim, 1, input, 2);
  CHECK(!officer->flashlight_on);
  swat3_tex_cache_free(&cache);
  swat3_canvas_free(&canvas);
  return 0;
}

static int test_coop_light_visibility(struct swat3_sim *sim)
{
  for (int door_open = 0; door_open <= 1; door_open++) {
    CHECK(!swat3_sim_load_mission(sim, "signalvault"));
    if (door_open)
      interact(sim);
    CHECK(sim->sa.door_open[0] == (float)door_open);
    struct swat3_npc *officer = NULL, *observer = NULL;
    for (size_t i = 0; i < sim->nnpcs; i++) {
      struct swat3_npc *n = &sim->npcs[i];
      if (!officer && n->active && n->role == SWAT3_ROLE_OFFICER)
        officer = n;
      if (n->active && n->role == SWAT3_ROLE_CIVILIAN)
        observer = n;
    }
    CHECK(officer && observer);
    officer->pos = (struct swat3_vec3){0, 0, 0};
    sim->player.pos = (struct swat3_vec3){-210, 0, 0};
    observer->role = SWAT3_ROLE_SUSPECT;
    observer->pos = (struct swat3_vec3){-165, 0, 0};
    observer->state = SWAT3_NPC_IDLE;
    observer->friendly = 0;
    observer->armed = 0;
    observer->morale = .9f;
    observer->yaw_rad = 0;
    const struct swat3_vec3 eyes = {-165, 56, 0}, target = {0, 58, 0};
    CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, eyes, 0, 130, target, 0));
    CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, eyes, 0, 130, target, 1) == door_open);

    struct swat3_input_state input[2] = {{0}, {0}};
    swat3_sim_step_coop(sim, 3, input, 2);
    CHECK(observer->state == SWAT3_NPC_IDLE);
    input[1].actions = SWAT3_ACT_EXT_FLASHLIGHT;
    swat3_sim_step_coop(sim, 3, input, 2);
    CHECK(observer->state == (door_open ? SWAT3_NPC_ENGAGING : SWAT3_NPC_IDLE));
  }
  return 0;
}

static int test_coop_report(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  CHECK(!swat3_sim_load_mission(sim, "generator"));
  CHECK(!swat3_sim_prepare_ten_player_coop(sim));
  swat3_sim_issue_command(sim, SWAT3_CMD_COVER_HOLD);
  interact(sim);
  CHECK(sim->sa.door_open[0] > .99f);

  struct swat3_npc *officer = NULL, *technician = NULL;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *npc = &sim->npcs[i];
    if (!officer && npc->active && npc->role == SWAT3_ROLE_OFFICER)
      officer = npc;
    if (npc->active && npc->role == SWAT3_ROLE_CIVILIAN)
      technician = npc;
  }
  CHECK(officer && technician);
  const size_t officer_index = (size_t)(officer - sim->npcs);
  sim->player.pos = (struct swat3_vec3){100, 0, 0};
  officer->pos = sim->player.pos;
  officer->yaw_rad = sim->player.yaw_rad = 0;
  technician->pos = (struct swat3_vec3){128, 0, 0};
  technician->state = SWAT3_NPC_SURRENDERING;
  const uint32_t all_slots = (1u << SWAT3_NET_MAX_PLAYERS) - 1u;
  struct swat3_input_state slots[SWAT3_NET_MAX_PLAYERS] = {{0}};
  const uint32_t use = SWAT3_ACTION_BIT(SWAT3_ACTION_USE);
  slots[0].actions = use;
  slots[1].actions = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_HANDCUFFS) | SWAT3_ACT_EXT_UTIL_USE;
  swat3_sim_step_coop(sim, all_slots, slots, SWAT3_NET_MAX_PLAYERS);
  CHECK(technician->state == SWAT3_NPC_CUFFED && sim->score.toc_reports == 1);
  CHECK(officer->report.custody == 1 && sim->player.report.custody == 0);

  sim->ndrops = 1;
  sim->drops[0] = (struct swat3_dropped_evidence){.active = 1, .pos = sim->player.pos};
  slots[0].actions = slots[1].actions = 0;
  swat3_sim_step_coop(sim, all_slots, slots, SWAT3_NET_MAX_PLAYERS);
  slots[0].actions = use;
  swat3_sim_step_coop(sim, all_slots, slots, SWAT3_NET_MAX_PLAYERS);
  CHECK(sim->score.evidence_secured == 1);
  CHECK(sim->player.report.evidence == 1 && officer->report.evidence == 0);

  const uint32_t toolkit = SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_TOOLKIT) | SWAT3_ACT_EXT_UTIL_USE;
  slots[0].actions = slots[1].actions = toolkit;
  swat3_sim_step_coop(sim, all_slots, slots, SWAT3_NET_MAX_PLAYERS);
  CHECK(sim->player.kit.channel_kind == SWAT3_CHAN_TOOLKIT_DEVICE);
  CHECK(officer->kit.channel_kind == SWAT3_CHAN_TOOLKIT_DEVICE);
  slots[0].actions = slots[1].actions = 0;
  for (int tick = 0; tick < 240 && !sim->disarmed_devices; tick++)
    swat3_sim_step_coop(sim, all_slots, slots, SWAT3_NET_MAX_PLAYERS);
  CHECK(sim->disarmed_devices == 1 && sim->score.mission_complete);
  CHECK(officer->report.devices == 1 && sim->player.report.devices == 0);

  struct swat3_sim *joined = calloc(1, sizeof *joined);
  struct swat3_sim_snapshot *snapshot = malloc(sizeof *snapshot);
  CHECK(joined && snapshot && !swat3_sim_init(joined, vfs));
  swat3_sim_export_snapshot(sim, snapshot);
  struct swat3_net *listen = swat3_net_create(), *client = swat3_net_create();
  CHECK(listen && client && !swat3_net_host(listen, 0, SWAT3_NET_MAX_PLAYERS, SWAT3_MP_COOP, sim->loaded_map));
  swat3_net_set_host_snapshot(listen, snapshot, sizeof *snapshot);
  CHECK(!swat3_net_join(client, "127.0.0.1", swat3_net_bound_port(listen)));
  const uint64_t tick = sim->tick + 1;
  const struct swat3_input_state neutral = {0};
  struct swat3_net_frame frame;
  CHECK(!swat3_net_client_send(client, tick, &neutral));
  CHECK(!swat3_net_step_tick(listen, tick, &neutral, 0, &frame));
  CHECK(!swat3_net_client_recv(client, &frame) && frame.active_mask == 3);
  memset(snapshot, 0, sizeof *snapshot);
  CHECK(swat3_net_pop_join_snapshot(client, snapshot, sizeof *snapshot) == 1);
  swat3_net_destroy(client);
  swat3_net_destroy(listen);
  CHECK(!swat3_sim_import_snapshot(joined, snapshot));
  CHECK(joined->player.report.evidence == 1 && joined->npcs[officer_index].report.custody == 1 &&
        joined->npcs[officer_index].report.devices == 1);
  struct swat3_replay host, peer;
  swat3_replay_init(&host);
  swat3_replay_init(&peer);
  swat3_sim_mix_coop_replay(sim, &host);
  swat3_sim_mix_coop_replay(joined, &peer);
  const uint64_t digest = swat3_replay_digest(&host);
  CHECK(swat3_replay_digest(&peer) == digest);
  joined->npcs[officer_index].report.devices = 0;
  swat3_replay_init(&peer);
  swat3_sim_mix_coop_replay(joined, &peer);
  CHECK(swat3_replay_digest(&peer) != digest);
  swat3_sim_shutdown(joined);
  free(joined);
  free(snapshot);

  CHECK(!swat3_sim_restart_mission(sim, 0));
  CHECK(sim->player.report.evidence == 0);
  for (size_t i = 0; i < sim->nnpcs; i++)
    CHECK(!sim->npcs[i].report.custody && !sim->npcs[i].report.devices);
  CHECK(!swat3_sim_load_mission(sim, "relayannex"));
  size_t first = 0;
  while (first < sim->nnpcs && (!sim->npcs[first].active || sim->npcs[first].role != SWAT3_ROLE_OFFICER))
    first++;
  CHECK(first < sim->nnpcs);
  swat3_sim_issue_command(sim, SWAT3_CMD_COVER_HOLD);
  sim->ndrops = 1;
  sim->drops[0] = (struct swat3_dropped_evidence){.active = 1, .pos = sim->npcs[first].pos};
  swat3_sim_step_coop(sim, 1, slots, SWAT3_NET_MAX_PLAYERS);
  CHECK(sim->score.evidence_secured == 1 && sim->npcs[first].report.evidence == 1);
  return 0;
}

static int test_campaign_coop_placements(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  struct swat3_sim *joined = calloc(1, sizeof *joined);
  struct swat3_sim_snapshot *snapshot = malloc(sizeof *snapshot);
  CHECK(joined && snapshot && !swat3_sim_init(joined, vfs));

  for (size_t m = 0; m < sim->nmissions; m++) {
    const struct swat3_mission_entry *mission = &sim->missions[m];
    const unsigned entries = mission->nentrypoints ? mission->nentrypoints : 1;
    for (unsigned entry = 0; entry < entries; entry++) {
      if (swat3_sim_load_mission_ex(sim, mission->map_name, (int)entry, 0) != 0 ||
          swat3_sim_prepare_ten_player_coop(sim) != 0) {
        fprintf(stderr, "Ten-player deployment failed for %s entry %u\n", mission->map_name, entry);
        return 1;
      }
      const struct swat3_vec3 lead = sim->player.pos;
      const int cell = swat3_sa_floor_cell_at(&sim->sa, &sim->scn, lead.x, lead.y, lead.z);
      CHECK(cell >= 0);
      const size_t actor_count = sim->nnpcs;
      CHECK(!swat3_sim_prepare_ten_player_coop(sim) && sim->nnpcs == actor_count);
      const struct swat3_npc *officers[SWAT3_NET_MAX_PLAYERS - 1];
      unsigned count = 0;
      for (size_t n = 0; n < sim->nnpcs; n++) {
        const struct swat3_npc *npc = &sim->npcs[n];
        if (!npc->active || npc->role != SWAT3_ROLE_OFFICER)
          continue;
        CHECK(count < sizeof officers / sizeof officers[0]);
        const struct swat3_vec3 pos = npc->pos;
        CHECK(swat3_sa_floor_cell_at(&sim->sa, &sim->scn, pos.x, pos.y, pos.z) == cell);
        CHECK(hypotf(pos.x - lead.x, pos.z - lead.z) > 20.f);
        for (unsigned j = 0; j < count; j++)
          CHECK(hypotf(pos.x - officers[j]->pos.x, pos.z - officers[j]->pos.z) > 20.f);
        officers[count++] = npc;
        const float dx[] = {-8.f, 8.f, 0.f, 0.f}, dz[] = {0.f, 0.f, -8.f, 8.f};
        for (unsigned dir = 0; dir < 4; dir++) {
          struct swat3_vec3 next = pos;
          CHECK(swat3_sim_walk(sim, &next, dx[dir], dz[dir]));
          CHECK(swat3_sa_floor_cell_at(&sim->sa, &sim->scn, next.x, next.y, next.z) == cell);
        }
      }
      CHECK(count == SWAT3_NET_MAX_PLAYERS - 1);
      swat3_sim_export_snapshot(sim, snapshot);
      CHECK(!swat3_sim_import_snapshot(joined, snapshot));
      struct swat3_replay host, peer;
      swat3_replay_init(&host);
      swat3_replay_init(&peer);
      swat3_sim_mix_replay(sim, &host);
      swat3_sim_mix_replay(joined, &peer);
      CHECK(swat3_replay_digest(&host) == swat3_replay_digest(&peer));
      printf("Ten-player deployment and snapshot matched for %s entry %u\n", mission->map_name, entry);
    }
  }
  swat3_sim_shutdown(joined);
  free(joined);
  free(snapshot);
  return 0;
}

static int test_host_setup(struct swat3_sim *sim)
{
  struct swat3_net *host = swat3_net_create();
  struct swat3_net *occupied = swat3_net_create();
  CHECK(host && occupied);
  CHECK(!swat3_net_host(occupied, 0, 2, SWAT3_MP_COOP, "private-fixture"));
  const uint16_t port = swat3_net_bound_port(occupied);
  CHECK(port != 0);

  struct swat3_ui menu;
  struct swat3_settings settings;
  swat3_ui_init(&menu);
  swat3_settings_defaults(&settings);
  swat3_ui_set_net(&menu, host);
  menu.screen = SWAT3_UI_MULTIPLAYER;
  menu.defer_deployment = 1;
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(menu.screen == SWAT3_UI_HOST_SETUP && swat3_net_mode(host) == SWAT3_NET_OFF);
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_B);
  CHECK(menu.screen == SWAT3_UI_MULTIPLAYER && swat3_net_mode(host) == SWAT3_NET_OFF);
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(menu.screen == SWAT3_UI_HOST_SETUP && menu.mp_host_players == SWAT3_NET_MAX_PLAYERS);

  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN); /* Previous mission. */
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN); /* Next mission. */
  for (int i = 0; i < 5; i++)
    press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(!strcmp(sim->missions[menu.mission_cursor].map_name, "signalvault"));
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(menu.entry_cursor == 1);

  struct swat3_canvas canvas;
  CHECK(!swat3_canvas_init(&canvas, 320, 240));
  swat3_ui_render(&menu, sim, &settings, &canvas, NULL);
  int port_button = -1, buffer_button = -1;
  for (int i = 0; i < menu.nbtns; i++) {
    const struct swat3_ui_btn *button = &menu.btns[i];
    CHECK(button->x >= 0 && button->x + button->w <= 320);
    CHECK(button->y >= 0 && button->y + button->h <= 240);
    if (!strncmp(button->label, "TCP port ", 9))
      port_button = button->id;
    if (!strcmp(button->label, "Input buffer off"))
      buffer_button = button->id;
  }
  CHECK(buffer_button >= 0 && tap_menu_button(&menu, sim, &settings, &canvas, NULL, buffer_button));
  CHECK(menu.mp_input_buffer == 3 && swat3_net_mode(host) == SWAT3_NET_OFF);
  CHECK(port_button >= 0 && tap_menu_button(&menu, sim, &settings, &canvas, NULL, port_button));
  CHECK(menu.screen == SWAT3_UI_HOST_PORT && swat3_ui_accepts_text(&menu));
  CHECK(!swat3_ui_key_nav(&menu, sim, &settings, SDL_SCANCODE_DELETE));
  CHECK(swat3_ui_text_input(&menu, "65536"));
  CHECK(!swat3_ui_key_nav(&menu, sim, &settings, SDL_SCANCODE_RETURN));
  CHECK(menu.screen == SWAT3_UI_HOST_PORT && menu.mp_port == SWAT3_NET_DEFAULT_PORT && menu.mp_status[0]);
  CHECK(!swat3_ui_key_nav(&menu, sim, &settings, SDL_SCANCODE_DELETE));
  char text[6];
  snprintf(text, sizeof text, "%u", (unsigned)port);
  CHECK(swat3_ui_text_input(&menu, text));
  CHECK(!swat3_ui_key_nav(&menu, sim, &settings, SDL_SCANCODE_RETURN));
  CHECK(menu.screen == SWAT3_UI_HOST_SETUP && menu.mp_port == port && !swat3_ui_accepts_text(&menu));

  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(menu.screen == SWAT3_UI_LOADING_MISSION && swat3_net_mode(host) == SWAT3_NET_OFF);
  swat3_ui_finish_deployment(&menu, sim);
  CHECK(menu.screen == SWAT3_UI_HOST_SETUP && swat3_net_mode(host) == SWAT3_NET_OFF);
  CHECK(strstr(menu.mp_status, "Could not listen") && menu.mp_port == port && menu.entry_cursor == 1);
  swat3_net_destroy(occupied);

  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(menu.screen == SWAT3_UI_LOADING_MISSION);
  swat3_ui_finish_deployment(&menu, sim);
  CHECK(menu.screen == SWAT3_UI_IN_GAME && swat3_net_mode(host) == SWAT3_NET_HOST);
  CHECK(swat3_net_host_capacity(host) == SWAT3_NET_MAX_PLAYERS && swat3_net_bound_port(host) == port);
  CHECK(!strcmp(sim->loaded_map, "signalvault") && sim->selected_entry == 1);
  CHECK(menu.mp_input_buffer == 3);
  struct swat3_net_frame frame;
  const struct swat3_input_state in = {.move_y = 1.f};
  CHECK(!swat3_net_step_tick(host, 1, &in, 0, &frame) && frame.slots[0].move_y == 0.f);
  swat3_canvas_free(&canvas);
  swat3_net_destroy(host);
  return 0;
}

static int test_full_coop(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  struct swat3_net *host = swat3_net_create();
  CHECK(host);
  struct swat3_ui menu;
  struct swat3_settings settings;
  swat3_ui_init(&menu);
  swat3_settings_defaults(&settings);
  swat3_ui_set_net(&menu, host);
  menu.screen = SWAT3_UI_MULTIPLAYER;
  menu.mp_port = 0;
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(menu.screen == SWAT3_UI_HOST_SETUP && swat3_net_mode(host) == SWAT3_NET_OFF);
  press(&menu, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(menu.screen == SWAT3_UI_IN_GAME && swat3_net_mode(host) == SWAT3_NET_HOST);

  struct swat3_npc *officers[SWAT3_NET_MAX_PLAYERS - 1];
  size_t count = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER) {
      CHECK(count < sizeof officers / sizeof officers[0]);
      officers[count++] = &sim->npcs[i];
    }
  }
  CHECK(count == SWAT3_NET_MAX_PLAYERS - 1);
  for (size_t i = 0; i < count; i++) {
    const struct swat3_vec3 pos = officers[i]->pos;
    CHECK(swat3_sa_floor_cell_at(&sim->sa, &sim->scn, pos.x, pos.y, pos.z) == 0);
    for (size_t j = 0; j < i; j++)
      CHECK(hypotf(pos.x - officers[j]->pos.x, pos.z - officers[j]->pos.z) > 20.f);
  }

  struct swat3_sim *joined = calloc(1, sizeof *joined);
  struct swat3_sim_snapshot *snapshot = malloc(sizeof *snapshot);
  CHECK(joined && snapshot && !swat3_sim_init(joined, vfs));
  swat3_sim_export_snapshot(sim, snapshot);
  swat3_net_set_host_snapshot(host, snapshot, sizeof *snapshot);
  struct swat3_replay host_hash, local_hash;
  swat3_replay_init(&host_hash);
  swat3_sim_mix_coop_replay(sim, &host_hash);
  const uint64_t digest = swat3_replay_digest(&host_hash);
  const uint16_t port = swat3_net_bound_port(host);
  const struct swat3_input_state neutral = {0};
  struct swat3_net *peers[SWAT3_NET_MAX_PLAYERS - 1];
  for (size_t i = 0; i < count; i++) {
    peers[i] = swat3_net_create();
    CHECK(peers[i] && !swat3_net_join(peers[i], "127.0.0.1", port));
    CHECK(!swat3_net_client_send(peers[i], 1, &neutral));
  }
  const uint32_t all_slots = (1u << SWAT3_NET_MAX_PLAYERS) - 1u;
  struct swat3_net_frame frame;
  CHECK(!swat3_net_step_tick(host, 1, &neutral, digest, &frame));
  CHECK(frame.active_mask == all_slots && swat3_net_connected_peers(host) == (int)count);
  uint32_t seen_slots = 1u;
  for (size_t i = 0; i < count; i++) {
    CHECK(!swat3_net_client_recv(peers[i], &frame));
    const int slot = swat3_net_assigned_slot(peers[i]);
    CHECK(slot > 0 && slot < SWAT3_NET_MAX_PLAYERS && !(seen_slots & (1u << slot)));
    seen_slots |= 1u << slot;
    CHECK(frame.active_mask == all_slots && frame.state_hash == digest);
    CHECK(swat3_net_pop_join_snapshot(peers[i], snapshot, sizeof *snapshot) == 1);
    CHECK(!swat3_sim_import_snapshot(joined, snapshot));
    swat3_replay_init(&local_hash);
    swat3_sim_mix_coop_replay(joined, &local_hash);
    CHECK(swat3_replay_digest(&local_hash) == digest);
  }

  struct swat3_input_state inputs[SWAT3_NET_MAX_PLAYERS] = {{0}};
  swat3_sim_step_coop(sim, all_slots, inputs, SWAT3_NET_MAX_PLAYERS);
  swat3_sim_step_coop(joined, all_slots, inputs, SWAT3_NET_MAX_PLAYERS);
  swat3_replay_init(&host_hash);
  swat3_sim_mix_coop_replay(sim, &host_hash);
  const uint64_t before_turn = swat3_replay_digest(&host_hash);
  for (size_t i = 0; i < count; i++) {
    const int slot = swat3_net_assigned_slot(peers[i]);
    const struct swat3_input_state turn = {
      .look_dx = (float)slot,
      .actions = slot == 1 ? SWAT3_ACT_EXT_CROUCH | SWAT3_ACTION_BIT(SWAT3_ACTION_LEAN_LEFT)
               : slot == SWAT3_NET_MAX_PLAYERS - 1 ? SWAT3_ACTION_BIT(SWAT3_ACTION_LEAN_RIGHT)
               : 0
    };
    CHECK(!swat3_net_client_send(peers[i], 2, &turn));
  }
  CHECK(!swat3_net_step_tick(host, 2, &neutral, before_turn, &frame));
  CHECK(frame.active_mask == all_slots);
  for (size_t i = 0; i < count; i++) {
    CHECK(!swat3_net_client_recv(peers[i], &frame));
    CHECK(frame.state_hash == before_turn && frame.slots[i + 1].look_dx == (float)(i + 1));
    inputs[i + 1].look_dx = frame.slots[i + 1].look_dx;
    inputs[i + 1].actions = frame.slots[i + 1].actions;
  }
  swat3_sim_step_coop(sim, all_slots, inputs, SWAT3_NET_MAX_PLAYERS);
  swat3_sim_step_coop(joined, all_slots, inputs, SWAT3_NET_MAX_PLAYERS);
  swat3_replay_init(&host_hash);
  swat3_replay_init(&local_hash);
  swat3_sim_mix_coop_replay(sim, &host_hash);
  swat3_sim_mix_coop_replay(joined, &local_hash);
  CHECK(swat3_replay_digest(&host_hash) == swat3_replay_digest(&local_hash));
  for (size_t i = 0; i < count; i++) {
    CHECK(officers[i]->human_controlled);
    CHECK(fabsf(officers[i]->yaw_rad + (float)(i + 1) * .0045f) < .001f);
  }

  CHECK(officers[0]->crouched && officers[0]->lean == -.25f);
  CHECK(!officers[count - 1]->crouched && officers[count - 1]->lean == .25f);

  /* Send a final frame for this scene and use the same sockets for its successor. */
  swat3_sim_export_snapshot(sim, snapshot);
  swat3_net_set_host_snapshot(host, snapshot, sizeof *snapshot);
  CHECK(!swat3_net_request_redeploy(host));
  const uint64_t old_tick = sim->tick + 1;
  for (size_t i = 0; i < count; i++)
    CHECK(!swat3_net_client_send(peers[i], old_tick, &neutral));
  CHECK(!swat3_net_step_tick(host, old_tick, &neutral, swat3_replay_digest(&host_hash), &frame));
  CHECK(frame.redeploy && frame.active_mask == all_slots && swat3_net_host_capacity(host) == 10);
  int slots[SWAT3_NET_MAX_PLAYERS - 1];
  for (size_t i = 0; i < count; i++) {
    CHECK(!swat3_net_client_recv(peers[i], &frame));
    CHECK(frame.redeploy && frame.tickno == old_tick && frame.active_mask == all_slots);
    CHECK(!swat3_net_pop_join_snapshot(peers[i], snapshot, sizeof *snapshot));
    slots[i] = swat3_net_assigned_slot(peers[i]);
  }

  CHECK(!swat3_sim_load_mission(sim, "switchyard"));
  CHECK(!swat3_sim_prepare_ten_player_coop(sim));
  swat3_net_set_host_map(host, sim->loaded_map);
  swat3_sim_export_snapshot(sim, snapshot);
  swat3_net_set_host_snapshot(host, snapshot, sizeof *snapshot);
  swat3_replay_init(&host_hash);
  swat3_sim_mix_coop_replay(sim, &host_hash);
  const uint64_t next_digest = swat3_replay_digest(&host_hash);
  for (size_t i = 0; i < count; i++)
    CHECK(!swat3_net_client_send(peers[i], old_tick, &neutral));
  CHECK(!swat3_net_step_tick(host, 1, &neutral, next_digest, &frame));
  CHECK(!frame.redeploy && frame.active_mask == all_slots);
  for (size_t i = 0; i < count; i++) {
    CHECK(!swat3_net_client_recv(peers[i], &frame));
    CHECK(!frame.redeploy && frame.tickno == 1 && frame.state_hash == next_digest);
    CHECK(swat3_net_assigned_slot(peers[i]) == slots[i]);
    CHECK(swat3_net_pop_join_snapshot(peers[i], snapshot, sizeof *snapshot) == 1);
    CHECK(!swat3_sim_import_snapshot(joined, snapshot) && !strcmp(joined->loaded_map, "switchyard"));
    swat3_replay_init(&local_hash);
    swat3_sim_mix_coop_replay(joined, &local_hash);
    CHECK(swat3_replay_digest(&local_hash) == next_digest);
    swat3_net_destroy(peers[i]);
  }
  swat3_sim_shutdown(joined);
  swat3_net_destroy(host);
  free(joined);
  free(snapshot);
  return 0;
}

static int test_mission(const char *game_data, const char *mission_pack)
{
  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(vfs && sim && swat3_vfs_mount_gamedata(vfs, game_data) == 0);
  if (mission_pack)
    CHECK(swat3_vfs_mount_mission_pack(vfs, mission_pack) == 0);
  CHECK(swat3_sim_init(sim, vfs) == 0);
  CHECK(swat3_sim_career_count(sim) == 8);
  CHECK(sim->nmissions == 8 && strcmp(sim->missions[0].title, "Relay Annex") == 0);
  CHECK(sim->missions[0].briefing && strstr(sim->missions[0].briefing, "technician"));
  if (mission_pack) {
    CHECK(!test_pack_resume(game_data, sim));
    CHECK(!reject_invalid_packs(game_data, mission_pack));
  }
  CHECK(!test_briefing_maps(sim, vfs));
  CHECK(!test_campaign_room_taps(sim));
  CHECK(!test_interaction_reach(sim));
  CHECK(!test_squad_movement(sim));

  struct swat3_ui ui;
  struct swat3_settings settings;
  char progress_dir[] = "./campaign-playthrough.XXXXXX";
  CHECK(mkdtemp(progress_dir));
  char save[sizeof progress_dir + sizeof "/progress"];
  snprintf(save, sizeof save, "%s/progress", progress_dir);
  swat3_ui_init(&ui);
  swat3_settings_defaults(&settings);
  CHECK(!swat3_career_load(&ui.career, sim, save));
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
  press(&ui, sim, &settings, SDL_CONTROLLER_BUTTON_A);
  CHECK(!deploy_from_briefing(&ui, sim, &settings));
  CHECK(swat3_ui_key_nav(&ui, sim, &settings, SDL_SCANCODE_F) == 0);
  CHECK(swat3_ui_key_nav(&ui, sim, &settings, SDL_SCANCODE_L) == SWAT3_ACT_EXT_FLASHLIGHT);
  CHECK(!test_gear(sim, vfs));
  const struct swat3_gsm *lead = swat3_sim_player_mesh(sim);
  CHECK(lead && lead->ntris > 100 && lead->ntris < 1000);
  const struct swat3_gsm *civilian = NULL;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *npc = &sim->npcs[i];
    const struct swat3_gsm *mesh = swat3_sim_npc_mesh(sim, npc);
    if (npc->role == SWAT3_ROLE_OFFICER)
      CHECK(mesh == lead);
    if (npc->role == SWAT3_ROLE_CIVILIAN)
      civilian = mesh;
  }
  CHECK(civilian && civilian != lead && civilian->ntris > 100);
  const struct swat3_npc suspect = {.role = SWAT3_ROLE_SUSPECT, .skin_idx = -1};
  const struct swat3_gsm *suspect_mesh = swat3_sim_npc_mesh(sim, &suspect);
  CHECK(suspect_mesh && suspect_mesh != lead && suspect_mesh != civilian);
  const struct swat3_gsm *roles[] = {lead, civilian, suspect_mesh};
  struct swat3_tex_cache cache;
  swat3_tex_cache_init(&cache, vfs);
  for (size_t r = 0; r < sizeof roles / sizeof roles[0]; r++) {
    const struct swat3_gsm *mesh = roles[r];
    CHECK(mesh->ntex >= 4 && mesh->ntex <= 12);
    size_t face = mesh->ntex;
    for (size_t m = 0; m < mesh->ntex; m++) {
      CHECK(strncmp(mesh->tex_names[m], "shared/presentation/v1/materials/sp1_", 37) == 0);
      const struct swat3_image *material = swat3_tex_cache_get(&cache, mesh->tex_names[m], 0);
      CHECK(material && material->w == 64 && material->h == 64);
      if (strstr(mesh->tex_names[m], "_face.bmp")) {
        face = m;
        CHECK(material->px[26 * 64 + 10] != material->px[26 * 64 + 18]);
      }
    }
    CHECK(face < mesh->ntex);
    size_t face_tris = 0;
    for (size_t t = 0; t < mesh->ntris; t++) {
      const struct swat3_gsm_tri *tri = &mesh->tris[t];
      if (tri->mat_id != face)
        continue;
      CHECK(mesh->corners[tri->c0].uv_idx >= 4);
      CHECK(mesh->corners[tri->c1].uv_idx >= 4);
      CHECK(mesh->corners[tri->c2].uv_idx >= 4);
      face_tris++;
    }
    CHECK(face_tris >= 16);
  }
  for (size_t r = 0; r < 3; r++) {
    const struct swat3_gsm *mesh = r == 0 ? lead : r == 1 ? suspect_mesh : civilian;
    const struct swat3_gsa *idle = &sim->character_anims[r][SWAT3_CHAR_IDLE];
    const struct swat3_gsa *walk = &sim->character_anims[r][SWAT3_CHAR_WALK];
    CHECK(mesh->nbones >= 10 && mesh->nbones <= SWAT3_MAX_BONES && mesh->npos <= 1024);
    CHECK(idle->nframes > 1 && walk->nframes > 1);
    struct swat3_bone_pose pose[SWAT3_MAX_BONES];
    struct swat3_vec3 first[1024], stride[1024];
    swat3_gsm_bind_pose(mesh, pose);
    CHECK(swat3_gsa_sample(idle, mesh, 0, 1, pose) == 0);
    CHECK(swat3_gsm_skin(mesh, pose, first, 1024) == 0);
    swat3_gsm_bind_pose(mesh, pose);
    CHECK(swat3_gsa_sample(walk, mesh, .23, 1, pose) == 0);
    CHECK(swat3_gsm_skin(mesh, pose, stride, 1024) == 0);
    size_t displaced = 0;
    for (size_t v = 0; v < mesh->npos; v++)
      displaced += fabsf(first[v].z - stride[v].z) > 1;
    CHECK(displaced > 20);
  }
  /* Exercise each mesh through the same textured world renderer as the HUD. */
  struct swat3_canvas canvas;
  CHECK(swat3_canvas_init(&canvas, 192, 160) == 0);
  const struct swat3_camera cam = {.pos = {-112,40,0}, .fov_y_deg = 60};
  const uint32_t bg = 0x111111ffu;
  uint32_t looks[3] = {0};
  for (size_t r = 0; r < sizeof roles / sizeof roles[0]; r++) {
    swat3_canvas_clear(&canvas, bg);
    swat3_canvas_draw_gsm_world(&canvas, &cam, roles[r], (struct swat3_vec3){0},
                                3.14159265f, 1, 0xffffffffu, &cache);
    size_t drawn = 0;
    for (size_t v = 0; v < (size_t)canvas.w * canvas.h; v++) {
      drawn += canvas.fb[v] != bg;
      looks[r] = (looks[r] ^ canvas.fb[v]) * 16777619u;
    }
    CHECK(drawn > 500);
  }
  CHECK(looks[0] != looks[1] && looks[0] != looks[2] && looks[1] != looks[2]);
  swat3_canvas_free(&canvas);
  swat3_tex_cache_free(&cache);
  CHECK(sim->sa.ncells == 2 && sim->sa.nportals == 1 && sim->ndoors == 1);
  CHECK(sim->scn.npolys >= 34);
  struct swat3_tex_cache map_materials;
  swat3_tex_cache_init(&map_materials, vfs);
  for (uint32_t i = 0; i < sim->scn.npolys; i++) {
    const char *path = sim->scn.polys[i].tex_name;
    CHECK(strncmp(path, "shared/maps/v1/", 15) == 0);
    const struct swat3_image *img = swat3_tex_cache_get(&map_materials, path, 1);
    CHECK(img && img->w == 128 && img->h == 128);
  }
  CHECK(sim->scn.nsubmodels == 1);
  const char *door_material = sim->scn.submodels[0].polys[0].tex_name;
  CHECK(!strcmp(door_material, "shared/maps/v1/door.bmp"));
  CHECK(swat3_tex_cache_get(&map_materials, door_material, 1));
  swat3_tex_cache_free(&map_materials);
  const struct swat3_vec3 cabinet_near = {150, 42, 92}, cabinet_far = {240, 42, 92};
  const struct swat3_vec3 aisle_near = {150, 42, 28}, aisle_far = {240, 42, 28};
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, cabinet_near, 0, 90, cabinet_far, 1));
  CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, aisle_near, 0, 90, aisle_far, 1));
  CHECK(sim->score.civilians_total == 1 && sim->score.mission_complete == 0);
  CHECK(strstr(sim->radio_log[2], "Technician at the relay room") != NULL);

  const struct swat3_vec3 from = {-48, 48, 0}, to = {48, 48, 0};
  struct swat3_sa_hearing closed, open;
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, from, to, 0, &closed);
  CHECK(!closed.heard && closed.hops == 1);
  CHECK(!swat3_sa_can_see(&sim->sa, &sim->scn, from, 0, 90, to, 1));
  CHECK(relay_sound_energy(vfs, sim, to, from) == 0);
  struct swat3_npc *technician = NULL;
  for (size_t n = 0; n < sim->nnpcs; n++)
    if (sim->npcs[n].active && sim->npcs[n].role == SWAT3_ROLE_CIVILIAN)
      technician = &sim->npcs[n];
  CHECK(technician);
  const float facing = technician->yaw_rad;
  const enum swat3_npc_state initial_state = technician->state;
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, from);
  CHECK(technician->yaw_rad == facing && technician->state == initial_state);

  struct swat3_audio *audio = swat3_audio_create(vfs);
  CHECK(audio);
  swat3_audio_update(audio, sim, 1, 0);
  CHECK(strstr(swat3_audio_caption(audio), "Relay Annex is quiet.") != NULL);
  int16_t speech[2048];
  int heard_speech = 0;
  for (int block = 0; block < 128; block++) {
    swat3_audio_mix(audio, speech, 1024);
    for (size_t s = 0; s < sizeof speech / sizeof speech[0]; s++)
      heard_speech |= speech[s] != 0;
  }
  CHECK(heard_speech);
  swat3_audio_event(audio, SWAT3_SA_RADIO, sim->player.pos, -1, "Element: fall in");
  swat3_audio_update(audio, sim, 1, 0);
  CHECK(strstr(swat3_audio_caption(audio), "Team, regroup on me.") != NULL);
  swat3_audio_destroy(audio);

  audio = swat3_audio_create(vfs);
  CHECK(audio);
  swat3_audio_update(audio, sim, 1, 0);
  for (int block = 0; block < 128; block++)
    swat3_audio_mix(audio, speech, 1024);
  swat3_audio_event(audio, SWAT3_SA_FOOTSTEP_RUN, sim->player.pos, 0, NULL);
  swat3_audio_update(audio, sim, 1, 0);
  int16_t pcm[256];
  swat3_audio_mix(audio, pcm, 128);
  long energy = 0;
  for (size_t i = 0; i < sizeof pcm / sizeof pcm[0]; i++)
    energy += abs(pcm[i]);
  CHECK(energy > 0);
  swat3_audio_destroy(audio);

  struct swat3_settings rebound = settings;
  rebound.key_override[SWAT3_KEY_USE] = SDL_SCANCODE_J;
  rebound.pad_override[SWAT3_PAD_USE] = SDL_CONTROLLER_BUTTON_X + 1;
  rebound.pad_override[SWAT3_PAD_RELOAD] = SDL_CONTROLLER_BUTTON_A + 1;
  swat3_input_init(&rebound);
  SDL_Event keydown = {.type = SDL_KEYDOWN};
  struct swat3_input_state input;
  keydown.key.keysym.scancode = SDL_SCANCODE_F;
  swat3_input_sdl_event(NULL, &keydown);
  CHECK(swat3_input_tick(&input) == 0 && input.actions == 0);
  keydown.key.keysym.scancode = SDL_SCANCODE_J;
  swat3_input_sdl_event(NULL, &keydown);
  CHECK(swat3_input_tick(&input) == 0 && input.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_USE));
  swat3_input_clear();
  CHECK(!controller_press(&ui, sim, &rebound, SDL_CONTROLLER_BUTTON_A,
                          SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD)));
  CHECK(sim->sa.door_open[0] == 0.f);
  CHECK(!controller_press(&ui, sim, &rebound, SDL_CONTROLLER_BUTTON_X,
                          SWAT3_ACTION_BIT(SWAT3_ACTION_USE)));
  swat3_input_shutdown();
  input.actions = 0;
  for (unsigned tick = 0; tick < 16; tick++)
    swat3_sim_step(sim, &input);
  CHECK(fabsf(sim->sa.door_open[0] - 1.0f) < 0.01f);
  swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, from, to, 0, &open);
  CHECK(open.heard && open.hops == 1 && open.lowpass_cutoff > closed.lowpass_cutoff);
  CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, from, 0, 90, to, 1));
  CHECK(relay_sound_energy(vfs, sim, to, from) > 0);
  technician->yaw_rad = 0;
  swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, from);
  CHECK(cosf(technician->yaw_rad) < -.9f);

  struct swat3_sim_snapshot saved;
  swat3_sim_export_snapshot(sim, &saved);
  CHECK(swat3_sim_load_mission(sim, "relayannex") == 0 && sim->sa.door_open[0] == 0.0f);
  CHECK(swat3_sim_player_mesh(sim) == lead);
  CHECK(swat3_sim_npc_mesh(sim, &suspect) == suspect_mesh);
  CHECK(swat3_sim_import_snapshot(sim, &saved) == 0 && sim->sa.door_open[0] == 1.0f);

  swat3_sim_shout_compliance(sim);
  input.move_y = 1.0f;
  for (unsigned tick = 0; tick < 90 && sim->player.pos.x < 75.f; tick++)
    swat3_sim_step(sim, &input);
  CHECK(sim->player.pos.x >= 75.f);
  input = (struct swat3_input_state){.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_USE)};
  swat3_sim_step(sim, &input);
  CHECK(sim->score.civilians_rescued == 1 && sim->score.mission_complete);
  CHECK(!sim->score.mission_failed);
  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.screen == SWAT3_UI_DEBRIEF);
  CHECK(ui.career.next == 1 && !ui.career.save_failed);
  int carried_score = ui.career.last_score;

  /* Actual movement stops against the same fixture that blocks the sight ray. */
  sim->player.pos = (struct swat3_vec3){150, 0, 92};
  sim->player.yaw_rad = 0;
  input = (struct swat3_input_state){.move_y = 1.0f};
  for (int tick = 0; tick < 45; tick++)
    swat3_sim_step(sim, &input);
  CHECK(sim->player.pos.x > 150 && sim->player.pos.x < 174);
  CHECK(!play_switchyard(sim, vfs, save, carried_score));
  CHECK(!play_cooling(sim, vfs, save));
  CHECK(!play_telemetry(sim, vfs, save));
  CHECK(!play_freight(sim, vfs, save));
  CHECK(!play_signal(sim, vfs, save, 0));
  CHECK(!play_signal(sim, vfs, save, 1));
  CHECK(!play_generator(sim, vfs, save));
  CHECK(!play_east_gate(sim, vfs, save));
  CHECK(!swat3_sim_load_mission(sim, "relayannex") && !sim->evidence_required && !sim->required_devices);
  CHECK(!reject_invalid_objectives(sim, vfs));
  CHECK(!test_door_after_empty_brushes(sim, vfs));
  CHECK(!test_campaign_coop_placements(sim, vfs));
  CHECK(!test_host_setup(sim));
  CHECK(!test_coop_light_view(sim, vfs));
  CHECK(!test_coop_stance(sim, vfs));
  CHECK(!test_coop_light_visibility(sim));
  CHECK(!test_coop_report(sim, vfs));
  CHECK(!test_coop_footsteps(sim, vfs));
  CHECK(!test_full_coop(sim, vfs));
  char lock[sizeof save + sizeof ".lock"];
  snprintf(lock, sizeof lock, "%s.lock", save);
  CHECK(unlink(save) == 0 && unlink(lock) == 0 && rmdir(progress_dir) == 0);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(vfs);
  return 0;
}

int main(int argc, char **argv)
{
  return argc == 2 || argc == 3 ? test_mission(argv[1], argv[2]) : 2;
}
