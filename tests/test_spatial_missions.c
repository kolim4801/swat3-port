/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ai/ai.h"
#include "sa/audio.h"
#include "sim/sim.h"

#define CHECK(condition) do { \
  if (!(condition)) { \
    fprintf(stderr, "%s:%d: %s\n", map, __LINE__, #condition); \
    return 1; \
  } \
} while (0)

/* One measured port baseline per stock map. Offsets are relative to the
 * room portal center. These values are not original-game measurements. */
struct portal_probe {
  const char *map;
  int portal, door, source_cell, listener_cell;
  float offset_x, offset_z;
  float open_db, closed_db;
};

static const struct portal_probe portal_probes[] = {
  {"MissionA", 9, -1, 9, 1, -16.971f, 16.971f, 58.56f, 58.56f},
  {"MissionB", 0, 0, 1, 8, 45.255f, 45.255f, 54.73f, 42.23f},
  {"MissionL", 1, 1, 0, 1, 8.000f, 0.000f, 60.59f, 48.09f},
  {"MissionD", 2, 2, 0, 18, 96.000f, 0.000f, 52.49f, 39.99f},
  {"MissionN", 1, 1, 7, 15, 8.000f, 0.000f, 60.59f, 48.09f},
  {"MissionG", 0, 0, 0, 1, 7.391f, 3.061f, 60.59f, 48.09f},
  {"MissionC", 11, 14, 7, 8, 88.692f, 36.738f, 52.49f, 39.99f},
  {"MissionI", 3, 5, 4, 22, 7.391f, 3.061f, 60.59f, 48.09f},
  {"MissionM", 19, 0, 9, 1, 8.000f, 0.000f, 60.59f, 48.09f},
  {"MissionX", 37, 0, 11, 3, 7.391f, 3.061f, 60.59f, 48.09f},
  {"MissionP", 1, 1, 12, 11, 7.391f, 3.061f, 60.59f, 48.09f},
  {"MissionF", 0, 0, 0, 15, 8.000f, 0.000f, 60.59f, 48.09f},
  {"MissionO", 0, 0, 9, 15, 24.000f, 0.000f, 58.56f, 46.06f},
  {"MissionS", 32, 3, 2, 10, 8.000f, 0.000f, 60.59f, 48.09f},
  {"MissionR", 0, 0, 60, 2, 8.000f, 0.000f, 60.59f, 48.09f},
  {"MissionY", 2, 2, 16, 15, 7.391f, 3.061f, 60.59f, 48.09f},
  {"MissionW", 76, 1, 1, 2, 8.000f, 0.000f, 60.59f, 48.09f},
  {"abandonedgoty", 0, 0, 8, 6, 7.391f, 3.061f, 60.59f, 48.09f},
  {"civilunrest", 0, 0, 0, 1, 24.000f, 0.000f, 58.56f, 46.06f},
  {"missione", 69, 2, 52, 13, 8.000f, 0.000f, 60.59f, 48.09f},
  {"missionh", 0, 7, 0, 5, 8.000f, 0.000f, 60.59f, 48.09f},
  {"missionj", 72, 0, 18, 17, 7.391f, 3.061f, 60.59f, 48.09f},
  {"missionk", 0, 0, 6, 10, 7.391f, 3.061f, 60.59f, 48.09f},
  {"missionqgoty", 0, 0, 9, 1, 8.000f, 0.000f, 60.59f, 48.09f},
  {"missiont", 4, 5, 5, 2, 8.000f, 0.000f, 60.59f, 48.09f},
  {"missionugoty", 0, 0, 7, 2, 8.000f, 0.000f, 60.59f, 48.09f},
  {"missionv", 5, -1, 15, 0, 7.391f, 3.061f, 60.59f, 60.59f},
  {"missionzgoty", 35, 0, 2, 5, 7.391f, 3.061f, 60.59f, 48.09f},
};

static int check_portal_probe(struct swat3_sim *sim, const char *map,
                               const struct portal_probe *probe)
{
  CHECK(probe->portal >= 0 && probe->portal < sim->sa.nportals);
  const struct swat3_sa_portal *portal = &sim->sa.portals[probe->portal];
  CHECK(portal->door_idx == probe->door);
  CHECK((portal->cell_a == probe->source_cell && portal->cell_b == probe->listener_cell) ||
        (portal->cell_b == probe->source_cell && portal->cell_a == probe->listener_cell));

  const struct swat3_vec3 source = {
    portal->pos.x - probe->offset_x, portal->pos.y + 4.0f, portal->pos.z - probe->offset_z
  };
  const struct swat3_vec3 listener = {
    portal->pos.x + probe->offset_x, portal->pos.y + 4.0f, portal->pos.z + probe->offset_z
  };
  const float yaw = atan2f(probe->offset_z, probe->offset_x);
  CHECK(swat3_sa_perception_cell_at(&sim->sa, source) == probe->source_cell);
  CHECK(swat3_sa_perception_cell_at(&sim->sa, listener) == probe->listener_cell);
  const float length = sqrtf(probe->offset_x * probe->offset_x +
                             probe->offset_z * probe->offset_z + 16.0f);
  const float original_open = portal->open_fraction;
  struct swat3_sa_cell *room = &sim->sa.cells[probe->listener_cell];
  const float original_reverb = room->reverb;
  const float original_noise = room->noise_db;
  room->reverb = 0.125f;

  enum { FRAMES = 64 };
  int16_t samples[FRAMES];
  int16_t pcm[2 * FRAMES];
  for (int i = 0; i < FRAMES; i++)
    samples[i] = (i % 2 == 0) ? 12000 : -12000;
  const struct swat3_pcm clip = {22050, FRAMES, samples};
  struct swat3_sa_world mixer;
  long output_energy[2] = {0};
  int stages = probe->door >= 0 ? 2 : 1;
  for (int stage = 0; stage < stages; stage++) {
    const int open = stage == 0;
    if (probe->door >= 0)
      swat3_sa_set_door_open(&sim->sa, probe->door, open ? 1.0f : 0.0f);
    CHECK(swat3_sa_can_see(&sim->sa, &sim->scn, source, yaw, 90.0f, listener, 1) == open);

    struct swat3_sa_hearing hearing;
    swat3_sa_propagate(&sim->sa, SWAT3_SA_FOOTSTEP_RUN, source, listener, 0, &hearing);
    CHECK(hearing.heard && hearing.hops == 1);
    const float expected_db = open ? probe->open_db : probe->closed_db;
    const float expected_cutoff = open ? 0.94f : 0.28f;
    CHECK(fabsf(hearing.perceived_db - expected_db) < 0.20f);
    CHECK(fabsf(hearing.lowpass_cutoff - expected_cutoff) < 0.001f);
    CHECK(hearing.reverb_mix == room->reverb);
    const float alignment = (-hearing.arrival_dir.x * probe->offset_x -
                             hearing.arrival_dir.z * probe->offset_z -
                             hearing.arrival_dir.y * 4.0f) / length;
    CHECK(alignment > 0.98f);

    swat3_sa_init(&mixer);
    int voice = swat3_sa_trigger_voice_in_world(&mixer, &sim->sa, &clip,
                                               SWAT3_SA_FOOTSTEP_RUN, source,
                                               listener, yaw - 1.5707963268f);
    CHECK(voice >= 0);
    CHECK(mixer.voices[voice].lowpass_cutoff == hearing.lowpass_cutoff);
    swat3_sa_mix_stereo(&mixer, pcm, FRAMES);
    long left = 0, right = 0;
    for (int i = 0; i < FRAMES; i++) {
      left += abs(pcm[2 * i]);
      right += abs(pcm[2 * i + 1]);
    }
    CHECK(right > left && left > 0);
    output_energy[stage] = left + right;
  }
  CHECK(stages == 1 || output_energy[0] > output_energy[1]);

  /* Keep actual map geometry. Set masking between the two measured levels
   * so the regression also checks the AI decision at an audible boundary. */
  room->noise_db = stages == 2 ? (probe->open_db + probe->closed_db) * 0.5f - 3.0f
                               : original_noise;
  size_t original_npcs = sim->nnpcs;
  struct swat3_npc original_first = sim->npcs[0];
  sim->nnpcs = 1;
  for (int stage = 0; stage < stages; stage++) {
    const int open = stage == 0;
    if (probe->door >= 0)
      swat3_sa_set_door_open(&sim->sa, probe->door, open ? 1.0f : 0.0f);
    sim->npcs[0] = (struct swat3_npc){
      .active = 1, .role = SWAT3_ROLE_SUSPECT, .state = SWAT3_NPC_IDLE,
      .pos = listener, .morale = 1.0f
    };
    swat3_ai_notify_event(sim, SWAT3_SA_FOOTSTEP_RUN, source);
    CHECK(sim->npcs[0].state == (open ? SWAT3_NPC_ALERTED : SWAT3_NPC_IDLE));
  }
  sim->npcs[0] = original_first;
  sim->nnpcs = original_npcs;
  room->noise_db = original_noise;
  room->reverb = original_reverb;
  if (probe->door >= 0)
    swat3_sa_set_door_open(&sim->sa, probe->door, original_open);
  printf("%s: portal %d checked, %.2f dB open, %.2f dB closed reference%s\n",
         map, probe->portal, probe->open_db, probe->closed_db,
         stages == 1 ? " (open passage only)" : "");
  return 0;
}

static int check_extended_door(struct swat3_sim *sim, const char *map, size_t index)
{
  CHECK(sim->ndoors > index);
  struct swat3_door *door = &sim->doors[index];
  const struct swat3_input_state input = {0};
  const float angle = door->max_deg;
  door->target_deg = (fabsf(door->open_deg) < fabsf(angle) * 0.5f) ? angle : 0.0f;
  const float previous_open = sim->sa.door_open[index];
  swat3_sim_step(sim, &input);
  const float current_open = sim->sa.door_open[index];
  CHECK(fabsf(current_open - previous_open) > 0.001f);
  CHECK(fabsf(current_open - fabsf(door->open_deg / angle)) < 0.001f);

  struct swat3_sim_snapshot snap;
  swat3_sim_export_snapshot(sim, &snap);
  swat3_sa_set_door_open(&sim->sa, (int)index, previous_open);
  CHECK(swat3_sim_import_snapshot(sim, &snap) == 0);
  CHECK(sim->ndoors == snap.ndoors && sim->ndoors > index);
  CHECK(fabsf(sim->sa.door_open[index] - current_open) < 0.001f);
  return 0;
}

/* Standard mission starts author the lead's horizontal position. The
 * simulation adjusts only the height when snapping to the walkable floor. */
static int lead_origin_for_port(const struct swat3_scn *scene, unsigned port,
                                struct swat3_vec3 *origin)
{
  for (uint32_t i = 0; i < scene->nentities; i++) {
    const struct swat3_scn_entity *entity = &scene->entities[i];
    const char *kind = swat3_scn_ent_get(entity, "classname");
    if (!kind || strcasecmp(kind, "swt_start") != 0)
      continue;
    const char *position = swat3_scn_ent_get(entity, "Position");
    const char *entry = swat3_scn_ent_get(entity, "EntryPort");
    if ((position && atoi(position) != 0) || (entry ? atoi(entry) : 0) != (int)port)
      continue;
    const char *value = swat3_scn_ent_get(entity, "origin");
    if (value && sscanf(value, "%f %f %f", &origin->x, &origin->y, &origin->z) == 3)
      return 1;
  }
  return 0;
}

static int check_entry_replay(struct swat3_sim *sim,
                              const struct swat3_mission_entry *mission, unsigned entry)
{
  const char *map = mission->map_name;
  const unsigned port = mission->nentrypoints ? mission->entrypoints[entry].port : 0;
  uint64_t digests[2];
  for (size_t run = 0; run < 2; run++) {
    CHECK(swat3_sim_load_mission_ex(sim, map, (int)entry, 0x53574154u) == 0);
    CHECK(sim->selected_entry == entry);
    const struct swat3_vec3 spawn = sim->player.pos;
    struct swat3_vec3 origin;
    CHECK(lead_origin_for_port(&sim->scn, port, &origin) ||
          (port != 0 && lead_origin_for_port(&sim->scn, 0, &origin)));
    CHECK(spawn.x == origin.x && spawn.z == origin.z);
    const int room = swat3_sa_floor_cell_at(&sim->sa, &sim->scn, spawn.x, spawn.y, spawn.z);
    CHECK(room >= 0 && room < sim->sa.ncells);
    const int listener_room = swat3_sa_perception_cell_at(&sim->sa, spawn);
    CHECK(listener_room >= 0 && listener_room < sim->sa.ncells);
    struct swat3_sa_hearing hearing;
    swat3_sa_propagate(&sim->sa, SWAT3_SA_GUNSHOT_UNSUPPRESSED, spawn, spawn, 0, &hearing);
    CHECK(hearing.heard && hearing.hops == 0 && isfinite(hearing.perceived_db));
    CHECK(hearing.reverb_mix == sim->sa.cells[listener_room].reverb);
    struct swat3_replay replay;
    swat3_replay_init(&replay);
    for (unsigned tick = 0; tick < 60; tick++) {
      struct swat3_input_state input = {0};
      input.move_y = tick < 20 ? 1.0f : 0.0f;
      input.look_dx = tick % 13 == 0 ? 3.0f : 0.0f;
      if (tick % 16 < 8)
        input.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_RUN);
      swat3_sim_step(sim, &input);
      swat3_sim_mix_replay(sim, &replay);
    }
    CHECK(sim->tick == 60);
    digests[run] = swat3_replay_digest(&replay);
  }
  CHECK(digests[0] == digests[1]);
  printf("%s entry %u: 60-tick replay %016" PRIx64 " MATCH\n", map, entry, digests[0]);
  return 0;
}

/* Start the regular Toolkit channel from a nearby acoustic cell. This
 * exercises the live line-of-sight and target selection on installed maps. */
static int complete_device(struct swat3_sim *sim, struct swat3_audio *audio, unsigned ordinal)
{
  uint32_t entity;
  if (!swat3_items_resolve_device_ordinal(sim, (int)ordinal, &entity))
    return 0;
  const struct swat3_scn_submodel *model =
      &sim->scn.submodels[sim->scn.entities[entity].model_idx - 1];
  const struct swat3_vec3 center = {
    (model->bmin.x + model->bmax.x) * .5f, (model->bmin.y + model->bmax.y) * .5f,
    (model->bmin.z + model->bmax.z) * .5f
  };
  for (int y = 0; y <= 64; y += 8) {
    for (int x = -48; x <= 48; x += 16) {
      for (int z = -48; z <= 48; z += 16) {
        const struct swat3_vec3 pos = {center.x + x, center.y - y, center.z + z};
        if (swat3_sa_floor_cell_at(&sim->sa, &sim->scn, pos.x, pos.y, pos.z) < 0)
          continue;
        sim->player.pos = pos;
        struct swat3_kit *kit = &sim->player.kit;
        kit->channel_kind = SWAT3_CHAN_NONE;
        kit->channel_ticks = 0;
        kit->active_util = SWAT3_UTIL_TOOLKIT;
        swat3_items_step_actor(sim, 0, SWAT3_ACT_EXT_UTIL_USE, 0);
        if (kit->channel_kind != SWAT3_CHAN_TOOLKIT_DEVICE || kit->channel_target != (int)ordinal)
          continue;
        const unsigned ticks = kit->channel_ticks;
        for (unsigned tick = 0; tick < ticks; tick++) {
          sim->tick++;
          swat3_items_step_actor(sim, 0, 0, 0);
          swat3_audio_update(audio, sim, 1, 0);
        }
        if (sim->disarmed_devices & (UINT64_C(1) << ordinal))
          return 1;
      }
    }
  }
  return 0;
}

static int check_device_objective(struct swat3_sim *sim, const char *map)
{
  static const struct {
    const char *map;
    uint64_t mask;
    unsigned required;
  } known[] = {
    {"MissionG", UINT64_C(0x7), 3},
    {"MissionR", UINT64_C(0x7f), 7},
    {"MissionS", UINT64_C(0x2), 1},
    {"MissionY", UINT64_C(0x1f), 1},
    {"missiont", UINT64_C(0x3ff), 1}
  };
  for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) {
    if (strcasecmp(map, known[i].map) != 0)
      continue;
    CHECK(sim->device_objective_required == known[i].required);
    CHECK(sim->device_objective_mask == known[i].mask);
    /* Resolve contacts so the device count alone determines completion. */
    for (size_t n = 0; n < sim->nnpcs; n++) {
      if (sim->npcs[n].role != SWAT3_ROLE_OFFICER)
        sim->npcs[n].state = SWAT3_NPC_CUFFED;
    }
    struct swat3_audio *audio = swat3_audio_create(sim->vfs);
    CHECK(audio);
    swat3_audio_update(audio, sim, 1, 0);
    sim->scene_ctx = audio;
    sim->scene_ready = swat3_audio_scene_ready;
    sim->scene_sink = swat3_audio_scene_event;
    if (strcasecmp(map, "MissionS") == 0) {
      uint32_t objective;
      CHECK(swat3_items_resolve_device_ordinal(sim, 1, &objective));
      CHECK(!swat3_audio_scene_ready(audio, objective, SWAT3_AUDIO_TOOLKIT, sim->tick));
      /* The installed keypad enables the objective and disables the decoy. */
      unsigned keypad = 0;
      uint32_t entity;
      for (; keypad < 64 && swat3_items_resolve_device_ordinal(sim, (int)keypad, &entity); keypad++) {
        const char *name = swat3_scn_ent_get(&sim->scn.entities[entity], "TargetName");
        if (name && !strcasecmp(name, "bomb_keypad"))
          break;
      }
      CHECK(complete_device(sim, audio, keypad));
      CHECK(swat3_audio_scene_ready(audio, objective, SWAT3_AUDIO_TOOLKIT, sim->tick));
      uint32_t decoy;
      CHECK(swat3_items_resolve_device_ordinal(sim, 0, &decoy));
      CHECK(!swat3_audio_scene_ready(audio, decoy, SWAT3_AUDIO_TOOLKIT, sim->tick));
    }
    swat3_sim_compute_score(sim);
    CHECK(!sim->score.mission_complete);
    unsigned done = 0;
    for (unsigned ordinal = 0; ordinal < 64; ordinal++) {
      if (!(known[i].mask & (UINT64_C(1) << ordinal)))
        continue;
      CHECK(complete_device(sim, audio, ordinal));
      done++;
      swat3_sim_compute_score(sim);
      CHECK(sim->score.mission_complete == (done >= known[i].required));
    }
    printf("%s: %u installed objective devices disabled with the Toolkit, %u required\n",
           map, done, known[i].required);
    sim->scene_sink = NULL;
    sim->scene_ready = NULL;
    sim->scene_ctx = NULL;
    swat3_audio_destroy(audio);
    return 0;
  }
  CHECK(sim->device_objective_required == 0);
  return 0;
}

static int check_arrest_snapshot(struct swat3_sim *sim, const char *map)
{
  struct swat3_sim *peer = calloc(1, sizeof *peer);
  struct swat3_sim_snapshot *snapshot = malloc(sizeof *snapshot);
  CHECK(peer && snapshot);
  CHECK(!swat3_sim_init(peer, sim->vfs));
  const uint32_t different_seed = sim->spawn_seed == 1 ? 2 : 1;
  CHECK(!swat3_sim_load_mission_ex(peer, map, sim->selected_entry, different_seed));
  CHECK(peer->spawn_seed != sim->spawn_seed);
  swat3_sim_export_snapshot(sim, snapshot);
  CHECK(!swat3_sim_import_snapshot(peer, snapshot));
  CHECK(peer->spawn_seed == sim->spawn_seed && peer->narrest_objectives == sim->narrest_objectives);
  for (unsigned i = 0; i < sim->narrest_objectives; i++) {
    CHECK(peer->arrest_objectives[i].required == sim->arrest_objectives[i].required);
    CHECK(peer->arrest_objectives[i].targets == sim->arrest_objectives[i].targets);
  }
  CHECK(peer->score.mission_complete && !peer->score.mission_failed);
  swat3_sim_shutdown(peer);
  free(peer);
  free(snapshot);
  return 0;
}

static int check_arrest_objectives(struct swat3_sim *sim, const char *map)
{
  static const struct { const char *map; unsigned count; } expected[] = {
    {"MissionA", 1}, {"MissionB", 2}, {"MissionM", 4}, {"MissionS", 1},
    {"abandonedgoty", 1}, {"missione", 1}, {"missionqgoty", 1}
  };
  unsigned count = 0;
  for (size_t i = 0; i < sizeof expected / sizeof expected[0]; i++)
    if (!strcasecmp(expected[i].map, map))
      count = expected[i].count;
  CHECK(sim->narrest_objectives == count);
  if (!count)
    return 0;

  uint64_t targets = 0;
  for (unsigned i = 0; i < count; i++) {
    const struct swat3_arrest_objective *goal = &sim->arrest_objectives[i];
    CHECK(goal->required == 1 && goal->targets && (goal->targets & (goal->targets - 1)) == 0);
    CHECK(!(targets & goal->targets));
    targets |= goal->targets;
  }
  /* Resolve the other win conditions to isolate the real restraint action. */
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].active && sim->npcs[i].role != SWAT3_ROLE_OFFICER)
      sim->npcs[i].state = SWAT3_NPC_CUFFED;
  }
  sim->disarmed_devices = sim->device_objective_mask | sim->required_devices;
  sim->score.evidence_secured = sim->evidence_required;
  swat3_sim_compute_score(sim);
  CHECK(sim->score.mission_complete);
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (!(targets & (UINT64_C(1) << i)))
      continue;
    struct swat3_npc *npc = &sim->npcs[i];
    int health = npc->health;
    npc->health = 0;
    npc->state = SWAT3_NPC_INCAPACITATED;
    swat3_sim_compute_score(sim);
    CHECK(sim->score.mission_failed && !sim->score.mission_complete);
    npc->health = health;
    npc->state = SWAT3_NPC_SURRENDERING;
    swat3_sim_compute_score(sim);
    CHECK(!sim->score.mission_failed && !sim->score.mission_complete);
    sim->player.pos = npc->pos;
    sim->player.kit.active_util = SWAT3_UTIL_HANDCUFFS;
    swat3_items_step_actor(sim, 0, SWAT3_ACT_EXT_UTIL_USE, 0);
    CHECK(npc->state == SWAT3_NPC_CUFFED && npc->reported_toc);
    swat3_sim_compute_score(sim);
    CHECK(!sim->score.mission_failed && sim->score.mission_complete);
  }
  if (!strcasecmp(map, "MissionB"))
    CHECK(check_arrest_snapshot(sim, map) == 0);
  printf("%s: %u required arrests exercised through the Handcuffs action\n", map, count);
  return 0;
}

static int check_cached_step(struct swat3_sim *sim, const char *map,
                              struct swat3_vec3 origin, float dx, float dz, int expected)
{
  struct swat3_floor_surface *floors = sim->floor_surfaces;
  struct swat3_wall_surface *walls = sim->wall_surfaces;
  struct swat3_move_grid *floor_grid = sim->floor_grid, *wall_grid = sim->wall_grid;
  struct swat3_vec3 indexed = origin, cached = origin, decoded = origin;
  const int moved = swat3_sim_walk(sim, &indexed, dx, dz);
  sim->floor_grid = sim->wall_grid = NULL;
  const int linear = swat3_sim_walk(sim, &cached, dx, dz);
  sim->floor_surfaces = NULL;
  sim->wall_surfaces = NULL;
  const int fallback = swat3_sim_walk(sim, &decoded, dx, dz);
  sim->floor_surfaces = floors;
  sim->wall_surfaces = walls;
  sim->floor_grid = floor_grid;
  sim->wall_grid = wall_grid;
  CHECK(moved == linear && moved == fallback);
  CHECK(expected < 0 || moved == expected);
  CHECK(indexed.x == cached.x && indexed.y == cached.y && indexed.z == cached.z);
  CHECK(cached.x == decoded.x && cached.y == decoded.y && cached.z == decoded.z);
  return 0;
}

static int check_movement_cache(struct swat3_sim *sim, const char *map)
{
  CHECK(sim->floor_surfaces && sim->wall_surfaces);
  if (!strcasecmp(map, "MissionW"))
    CHECK(sim->floor_grid && sim->wall_grid);
  const float steps[][2] = {{3.6f, 0.f}, {-3.6f, 0.f}, {0.f, 3.6f}, {0.f, -3.6f},
                            {4.f, 4.f}, {-4.f, 4.f}, {4.f, -4.f}, {-4.f, -4.f}};
  for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++) {
    const struct swat3_vec3 origin = sim->nnpcs && (i & 1u)
        ? sim->npcs[i % sim->nnpcs].pos : sim->player.pos;
    CHECK(check_cached_step(sim, map, origin, steps[i][0], steps[i][1], -1) == 0);
  }
  if (!strcasecmp(map, "MissionY")) {
    /* Probe a static face with all moving door panels removed from the query. */
    const size_t doors = sim->ndoors;
    sim->ndoors = 0;
    const int rc = check_cached_step(sim, map, (struct swat3_vec3){-458.f, -244.f, 564.f},
                                      2.5455842f, 2.5455842f, 0);
    sim->ndoors = doors;
    CHECK(rc == 0);
  }
  return 0;
}

static int check_mission(struct swat3_sim *sim, const struct swat3_mission_entry *mission,
                         unsigned *extended, size_t *checked_entries)
{
  const char *map = mission->map_name;
  CHECK(swat3_sim_load_mission(sim, map) == 0 && sim->loaded == 1);
  CHECK(check_movement_cache(sim, map) == 0);
  int authored_cells = 0;
  size_t authored_doors = 0;
  for (uint32_t i = 0; i < sim->scn.nentities; i++) {
    const struct swat3_scn_entity *entity = &sim->scn.entities[i];
    const char *kind = swat3_scn_ent_get(entity, "classname");
    if (!kind)
      continue;
    authored_cells += strcasecmp(kind, "cell") == 0;
    if ((strcasecmp(kind, "door") == 0 || strcasecmp(kind, "slidingdoor") == 0) &&
        entity->model_idx > 0 &&
        (uint32_t)entity->model_idx <= sim->scn.nsubmodels)
      authored_doors++;
  }

  CHECK(authored_cells > 0 && sim->sa.ncells == authored_cells);
  if (sim->ndoors != authored_doors)
    fprintf(stderr, "%s: loaded %zu of %zu authored doors\n", map, sim->ndoors, authored_doors);
  CHECK(sim->ndoors == authored_doors);
  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *door = &sim->doors[i];
    CHECK(sim->sa.door_tracked[i]);
    CHECK(fabsf(door->max_deg) > 1.0f);
    CHECK(fabsf(sim->sa.door_open[i] - fabsf(door->open_deg / door->max_deg)) < 0.001f);
  }
  CHECK(sim->sa.nportals > 0);
  CHECK(sim->scn.ncompiled_portals > 0);
  for (size_t i = 0; i < sim->scn.ncompiled_portals; i++) {
    const struct swat3_scn_portal *compiled = &sim->scn.compiled_portals[i];
    int a = -1, b = -1;
    for (int room = 0; room < sim->sa.ncells; room++) {
      const int index = sim->sa.cells[room].cell_index;
      if (index >= 0 && (uint32_t)index == compiled->cell_a)
        a = room;
      if (index >= 0 && (uint32_t)index == compiled->cell_b)
        b = room;
    }
    CHECK(a >= 0 && b >= 0 && a != b);
    int linked = 0;
    for (int j = 0; j < sim->sa.nportals && !linked; j++) {
      const struct swat3_sa_portal *portal = &sim->sa.portals[j];
      linked = (portal->cell_a == a && portal->cell_b == b) ||
               (portal->cell_a == b && portal->cell_b == a);
    }
    if (!linked)
      fprintf(stderr, "%s: compiled transition %zu between rooms %u and %u is missing\n",
              map, i, compiled->cell_a, compiled->cell_b);
    CHECK(linked);
  }
  if (strcasecmp(map, "missionv") == 0) {
    CHECK(!sim->sa.has_inferred_portals);
    CHECK(sim->scn.ncompiled_portals == 42);
    const struct { size_t compiled; int door; } panels[] = {{0, 3}, {5, 2}};
    for (size_t i = 0; i < sizeof panels / sizeof panels[0]; i++) {
      const int door = panels[i].door;
      CHECK((size_t)door < sim->ndoors && sim->sa.door_tracked[door]);
      const struct swat3_scn_portal *p = &sim->scn.compiled_portals[panels[i].compiled];
      const struct swat3_sa_portal *binding = NULL;
      for (int j = 0; j < sim->sa.nportals; j++) {
        const struct swat3_sa_portal *link = &sim->sa.portals[j];
        const int a = sim->sa.cells[link->cell_a].cell_index;
        const int b = sim->sa.cells[link->cell_b].cell_index;
        if (link->door_idx == door && ((a == p->cell_a && b == p->cell_b) ||
                                        (a == p->cell_b && b == p->cell_a))) {
          binding = link;
          break;
        }
      }
      CHECK(binding);
      const struct swat3_vec3 center = {
        0.5f * (p->bmin.x + p->bmax.x), 0.5f * (p->bmin.y + p->bmax.y),
        0.5f * (p->bmin.z + p->bmax.z)
      };
      const struct swat3_vec3 n = p->normal;
      const struct swat3_vec3 from = {center.x - 8.f * n.x, center.y - 8.f * n.y,
                                      center.z - 8.f * n.z};
      const struct swat3_vec3 to = {center.x + 8.f * n.x, center.y + 8.f * n.y,
                                    center.z + 8.f * n.z};
      float start = sim->sa.door_open[door];
      swat3_sa_set_door_open(&sim->sa, door, 0.f);
      CHECK(binding->open_fraction == 0.f);
      CHECK(!swat3_sa_segment_clear(&sim->sa, &sim->scn, from, to));
      swat3_sa_set_door_open(&sim->sa, door, 1.f);
      CHECK(binding->open_fraction == 1.f);
      CHECK(swat3_sa_segment_clear(&sim->sa, &sim->scn, from, to));
      swat3_sa_set_door_open(&sim->sa, door, start);
    }
  }
  for (int i = 0; i < sim->sa.nportals; i++) {
    const struct swat3_sa_portal *portal = &sim->sa.portals[i];
    CHECK(portal->cell_a >= 0 && portal->cell_a < sim->sa.ncells);
    CHECK(portal->cell_b >= 0 && portal->cell_b < sim->sa.ncells);
    CHECK(portal->cell_a != portal->cell_b);
    CHECK(isfinite(portal->pos.x) && isfinite(portal->pos.y) && isfinite(portal->pos.z));
    if (portal->door_idx >= 0) {
      CHECK((size_t)portal->door_idx < sim->ndoors);
      CHECK(portal->open_fraction == sim->sa.door_open[portal->door_idx]);
    } else {
      CHECK(portal->door_idx == -1 && portal->open_fraction == 1.0f);
    }
  }

  const struct portal_probe *probe = NULL;
  for (size_t i = 0; i < sizeof portal_probes / sizeof portal_probes[0]; i++) {
    if (strcasecmp(map, portal_probes[i].map) == 0) {
      probe = &portal_probes[i];
      break;
    }
  }
  CHECK(probe && check_portal_probe(sim, map, probe) == 0);

  if (authored_doors > 64) {
    size_t first_ext = 64;
    while (first_ext < sim->ndoors && (sim->doors[first_ext].door_flags & SWAT3_DOOR_DELETED))
      first_ext++;
    CHECK(first_ext < sim->ndoors);
    CHECK(check_extended_door(sim, map, first_ext) == 0);
    if (authored_doors > 96) {
      size_t last_ext = authored_doors - 1;
      while (last_ext > first_ext && (sim->doors[last_ext].door_flags & SWAT3_DOOR_DELETED))
        last_ext--;
      CHECK(last_ext > first_ext);
      CHECK(check_extended_door(sim, map, last_ext) == 0);
    }
    (*extended)++;
  }
  CHECK(check_device_objective(sim, map) == 0);
  CHECK(check_arrest_objectives(sim, map) == 0);
  const unsigned entries = mission->has_explicit_entrypoints ? mission->nentrypoints : 1;
  CHECK(entries > 0);
  for (unsigned entry = 0; entry < entries; entry++) {
    if (check_entry_replay(sim, mission, entry) != 0) {
      fprintf(stderr, "%s: replay failed at entry %u\n", map, entry);
      return 1;
    }
    (*checked_entries)++;
  }
  printf("%s: %d cells, %zu doors, %d portals\n", map, authored_cells, authored_doors, sim->sa.nportals);
  return 0;
}

static int check_scenario_arrests(struct swat3_sim *sim)
{
  const char *map = "scenario arrest objectives";
  size_t scenarios = 0, goals = 0;
  for (size_t i = 0; i < sim->nscenario_defs; i++) {
    const char *scenario = sim->scenario_defs[i].vpath;
    CHECK(!swat3_sim_load_scenario(sim, scenario, 0, 0));
    if (!sim->narrest_objectives)
      continue;
    const struct swat3_arrest_progress start = swat3_objectives_arrest_progress(sim);
    CHECK(!start.fulfilled && !start.impossible);
    scenarios++;
    goals += sim->narrest_objectives;
  }
  CHECK(scenarios == 4 && goals == 6);
  printf("Verified %zu arrest objectives in %zu installed scenarios\n", goals, scenarios);
  return 0;
}

int main(int argc, char **argv)
{
  const char *filter = NULL;
  if (argc == 3 && strcmp(argv[1], "--map") == 0) {
    filter = argv[2];
  } else if (argc != 1) {
    fprintf(stderr, "Usage: %s [--map map-name]\n", argv[0]);
    return 2;
  }
  const char *gd = getenv("SWAT3_TEST_GAMEDATA");
  if (!gd || !*gd) {
    puts("SKIP: set SWAT3_TEST_GAMEDATA to the private compatibility installation");
    return 77;
  }
  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  if (!vfs || !sim || swat3_vfs_mount_gamedata(vfs, gd) || swat3_sim_init(sim, vfs)) {
    fprintf(stderr, "Failed to initialize the mission catalog\n");
    free(sim);
    swat3_vfs_destroy(vfs);
    return 1;
  }

  unsigned extended = 0;
  size_t checked = 0, checked_entries = 0, compiled_portals = 0;
  int failures = 0;
  for (size_t i = 0; i < sim->nmissions; i++) {
    const char *map = sim->missions[i].map_name;
    if (filter && strcasecmp(filter, map) != 0)
      continue;
    failures += check_mission(sim, &sim->missions[i], &extended, &checked_entries);
    compiled_portals += sim->scn.ncompiled_portals;
    checked++;
  }
  if (filter && checked == 0) {
    fprintf(stderr, "Unknown mission: %s\n", filter);
    failures++;
  }
  if (!filter && checked < sizeof portal_probes / sizeof portal_probes[0]) {
    fprintf(stderr, "Incomplete stock mission catalog\n");
    failures++;
  }
  if (!filter && !failures && extended < 2) {
    fprintf(stderr, "Expected at least two missions with more than 64 doors\n");
    failures++;
  }
  if (!filter && !failures && compiled_portals != 1865) {
    fprintf(stderr, "Expected 1865 compiled transitions in the stock catalog\n");
    failures++;
  }
  if (!filter && !failures && checked_entries != 53) {
    fprintf(stderr, "Expected 53 entry points in the stock catalog\n");
    failures++;
  }
  printf("Checked %zu missions, %zu entry points, %zu compiled transitions and %u extended door sets\n",
         checked, checked_entries, compiled_portals, extended);
  if (!filter)
    failures += check_scenario_arrests(sim);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(vfs);
  return failures ? 1 : 0;
}
