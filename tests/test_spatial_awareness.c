/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ai/ai.h"
#include "sim/sim.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
  if (!(condition)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
    return 1; \
  } \
} while (0)

static int test_door_panel_rows(void)
{
  struct swat3_vec3 vertices[] = {
    {0, 0, 20}, {0, 0, 60}, {0, 96, 60}, {0, 96, 20},
    {20, 10, 140}, {60, 10, 140}, {60, 90, 140}, {20, 90, 140}
  };
  uint32_t indices[] = {0, 1, 2, 3, 4, 5, 6, 7};
  struct swat3_plane planes[] = {{1, 0, 0, 0}, {0, 0, 1, 140}};
  struct swat3_scn_poly faces[] = {
    {.num_verts = 4, .alpha = 255},
    {.plane_idx = 1, .first_corner = 4, .num_verts = 4, .alpha = 255}
  };
  struct swat3_scn_submodel panels[2] = {
    {.npolys = 1, .nplanes = 2, .nverts = 8, .ncorners = 8, .polys = &faces[0],
     .planes = planes, .verts = vertices, .indices = indices},
    {.npolys = 1, .nplanes = 2, .nverts = 8, .ncorners = 8, .polys = &faces[1],
     .planes = planes, .verts = vertices, .indices = indices}
  };
  struct swat3_scn_kv door = {.key = "classname", .val = "Door"};
  struct swat3_scn_entity entities[] = {
    {.model_idx = 1, .nkv = 1, .kv = &door},
    {.model_idx = 3, .nkv = 1, .kv = &door},
    {.model_idx = 2, .nkv = 1, .kv = &door}
  };
  struct swat3_scn scene = {
    .nentities = 3, .entities = entities, .nsubmodels = 2, .submodels = panels
  };
  struct swat3_sa_world world;
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(world.nscene_doors == 2 && world.door_tracked[0] && world.door_tracked[1]);
  CHECK(!world.door_tracked[2]);
  const struct swat3_vec3 x0 = {-10, 48, 60.0005f}, x1 = {10, 48, 60.0005f};
  const struct swat3_vec3 z0 = {40, 90.0005f, 130}, z1 = {40, 90.0005f, 150};
  CHECK(!swat3_sa_segment_clear(&world, &scene, x0, x1));
  CHECK(!swat3_sa_segment_clear(&world, &scene, z0, z1));
  CHECK(swat3_sa_segment_clear(&world, &scene, (struct swat3_vec3){-10, 48, 60.01f},
                              (struct swat3_vec3){10, 48, 60.01f}));
  swat3_sa_set_door_open(&world, 1, 0.249f);
  CHECK(!swat3_sa_segment_clear(&world, &scene, z0, z1));
  swat3_sa_set_door_open(&world, 1, 0.25f);
  CHECK(swat3_sa_segment_clear(&world, &scene, z0, z1));
  CHECK(!swat3_sa_segment_clear(&world, &scene, x0, x1));
  CHECK(!swat3_sa_segment_clear(NULL, &scene, z0, z1));

  struct swat3_scn other = scene;
  CHECK(swat3_sa_segment_clear(&world, &other, z0, z1));
  CHECK(!swat3_sa_segment_clear(&world, &other, x0, x1));
  other.nentities = 0;
  swat3_sa_build_from_scn(&world, &other);
  CHECK(swat3_sa_segment_clear(&world, &other, x0, x1));
  return 0;
}

static int test_parallel_compiled_passages(void)
{
  enum { DOOR_MODEL = 257 };
  struct swat3_vec3 vertices[] = {
    {-100, 0, 0}, {0, 0, 0}, {0, 0, 240}, {-100, 0, 240},
    {100, 0, 0}, {100, 0, 240},
    {0, 0, 20}, {0, 0, 60}, {0, 96, 60}, {0, 96, 20},
    {0, 0, 185}, {0, 0, 225}, {0, 96, 225}, {0, 96, 185},
    {-2, 4, 228}, {2, 4, 228}, {2, 4, 240}, {-2, 4, 240}
  };
  uint32_t indices[] = {0, 1, 2, 3, 1, 4, 5, 2, 10, 11, 12, 13, 14, 15, 16, 17, 6, 7, 8, 9};
  struct swat3_plane planes[] = {{0, 1, 0, 0}, {1, 0, 0, 0}, {0, 1, 0, -4}};
  struct swat3_scn_poly faces[] = {
    {.num_verts = 4, .cell_id = 0, .alpha = 255},
    {.first_corner = 4, .num_verts = 4, .cell_id = 1, .alpha = 255},
    {.first_corner = 8, .num_verts = 4, .plane_idx = 1, .alpha = 255},
    {.first_corner = 12, .num_verts = 4, .plane_idx = 2, .cell_id = 2, .alpha = 255},
    {.first_corner = 16, .num_verts = 4, .plane_idx = 1, .alpha = 255}
  };
  struct swat3_scn_kv left[] = {
    {.key = "classname", .val = "cell"}, {.key = "targetname", .val = "left"},
    {.key = "origin", .val = "-50 0 100"}, {.key = "cell_index", .val = "0"}
  };
  struct swat3_scn_kv right[] = {
    {.key = "classname", .val = "cell"}, {.key = "targetname", .val = "right"},
    {.key = "origin", .val = "50 0 100"}, {.key = "cell_index", .val = "1"}
  };
  struct swat3_scn_kv seam[] = {
    {.key = "classname", .val = "cell"}, {.key = "targetname", .val = "seam"},
    {.key = "origin", .val = "0 4 234"}, {.key = "cell_index", .val = "2"}
  };
  struct swat3_scn_kv door[] = {
    {.key = "classname", .val = "Door"}, {.key = "Origin", .val = "0 0 20"},
    {.key = "Origin2", .val = "0 0 60"}
  };
  struct swat3_scn_entity entities[] = {
    {.nkv = 4, .kv = left}, {.nkv = 4, .kv = right}, {.nkv = 4, .kv = seam},
    {.model_idx = DOOR_MODEL, .nkv = 3, .kv = door}
  };
  struct swat3_scn_submodel panel = {
    .npolys = 1, .nplanes = 2, .nverts = 18, .ncorners = 20,
    .polys = &faces[4], .planes = planes, .verts = vertices,
    .indices = indices, .bmin = {0, 0, 20}, .bmax = {0, 96, 60}
  };
  struct swat3_scn_submodel models[DOOR_MODEL] = {[DOOR_MODEL - 1] = panel};
  struct swat3_scn_portal compiled[] = {
    {.cell_a = 0, .cell_b = 1, .normal = {1, 0, 0}, .bmin = {-1, 0, 20}, .bmax = {1, 96, 60}},
    {.cell_a = 0, .cell_b = 1, .normal = {1, 0, 0}, .bmin = {-1, 0, 140}, .bmax = {1, 96, 180}},
    {.cell_a = 0, .cell_b = 1, .normal = {1, 0, 0}, .bmin = {-1, 0, 195}, .bmax = {1, 96, 215}},
    {.cell_a = 0, .cell_b = 1, .normal = {1, 0, 0}, .bmin = {-1, 0, 260}, .bmax = {1, 96, 280}},
    {.cell_a = 0, .cell_b = 1, .normal = {1, 0, 0}, .bmin = {-1, 0, 230}, .bmax = {1, 96, 238}}
  };
  struct swat3_scn scene = {
    .nverts = 18, .ncorners = 20, .npolys = 4, .nplanes = 3,
    .nentities = 4, .nsubmodels = DOOR_MODEL, .verts = vertices,
    .indices = indices, .planes = planes, .polys = faces,
    .submodels = models, .entities = entities,
    .compiled_portals = compiled, .ncompiled_portals = 5
  };
  struct swat3_sa_world world;
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(swat3_sa_perception_cell_at(&world, (struct swat3_vec3){0, 48, 234}) == 2);
  CHECK(world.ncells == 3 && world.nportals == 2);
  CHECK(world.door_tracked[0]);
  CHECK(world.portals[0].door_idx == 0 && world.portals[0].open_fraction == 0);
  CHECK(world.portals[1].door_idx == -1 && world.portals[1].open_fraction == 1);
  CHECK(!swat3_sa_segment_clear(&world, &scene, (struct swat3_vec3){-10, 48, 40},
                               (struct swat3_vec3){10, 48, 40}));
  swat3_sa_set_door_open(&world, 0, 1.f);
  CHECK(world.portals[0].open_fraction == 1.f);
  CHECK(swat3_sa_segment_clear(&world, &scene, (struct swat3_vec3){-10, 48, 40},
                               (struct swat3_vec3){10, 48, 40}));
  const struct swat3_vec3 source = {-10, 48, 160}, listener = {10, 48, 160};
  CHECK(swat3_sa_can_see(&world, &scene, source, 0, 90, listener, 1));
  struct swat3_sa_hearing hearing;
  swat3_sa_propagate(&world, SWAT3_SA_FOOTSTEP_RUN, source, listener, 0, &hearing);
  CHECK(hearing.heard && hearing.hops == 1 && hearing.lowpass_cutoff == 0.94f);
  return 0;
}

static int test_parallel_passages_route_to_listener(void)
{
  struct swat3_sa_world world;
  swat3_sa_init(&world);
  CHECK(swat3_sa_add_cell(&world, "west", (struct swat3_vec3){-100, 0, 0},
                          (struct swat3_vec3){0, 96, 300}, 0.8f, 25, 0) == 0);
  CHECK(swat3_sa_add_cell(&world, "east", (struct swat3_vec3){0, 0, 0},
                          (struct swat3_vec3){100, 96, 300}, 0.8f, 25, 0) == 1);
  const struct swat3_vec3 south = {0, 48, 0}, north = {0, 48, 210};
  CHECK(swat3_sa_add_portal(&world, 0, 1, 0, 1, south) >= 0);
  CHECK(swat3_sa_add_portal(&world, 0, 1, 1, 1, north) >= 0);

  const struct swat3_vec3 source = {-10, 48, 40}, listener = {10, 48, 205};
  struct swat3_sa_hearing hearing;
  swat3_sa_propagate(&world, SWAT3_SA_FOOTSTEP_RUN, source, listener, 0, &hearing);
  CHECK(hearing.heard && hearing.hops == 1 && hearing.arrival_dir.z > 0);
  const float open_level = hearing.perceived_db;
  swat3_sa_set_door_open(&world, 1, 0.f);
  swat3_sa_propagate(&world, SWAT3_SA_FOOTSTEP_RUN, source, listener, 0, &hearing);
  CHECK(hearing.heard && hearing.hops == 1 && hearing.arrival_dir.z < 0);
  CHECK(hearing.lowpass_cutoff == 0.94f && hearing.perceived_db < open_level);
  /* The nearer entrance to east has a longer continuation to the third room. */
  CHECK(swat3_sa_add_cell(&world, "annex", (struct swat3_vec3){100, 0, 0},
                          (struct swat3_vec3){200, 96, 300}, 0.8f, 25, 0) == 2);
  CHECK(swat3_sa_add_portal(&world, 1, 2, -1, 1, (struct swat3_vec3){100, 48, 210}) >= 0);
  swat3_sa_set_door_open(&world, 1, 1.f);
  const struct swat3_vec3 west = {-10, 48, 100}, annex = {110, 48, 205};
  swat3_sa_propagate(&world, SWAT3_SA_FOOTSTEP_RUN, west, annex, 0, &hearing);
  const float north_route_db = 60.f - 3.3f * (log2f(1.f + hypotf(10.f, 110.f) / 56.f) +
                                             log2f(1.f + 100.f / 56.f) +
                                             log2f(1.f + hypotf(10.f, 5.f) / 56.f));
  CHECK(hearing.heard && hearing.hops == 2 && fabsf(hearing.perceived_db - north_route_db) < .01f);
  return 0;
}

static int test_door_transitions(void)
{
  struct swat3_sa_world world;
  swat3_sa_init(&world);
  CHECK(swat3_sa_add_cell(&world, "studio", (struct swat3_vec3){0, 0, 0},
                          (struct swat3_vec3){100, 96, 100}, 0.8f, 25, 0) == 0);
  CHECK(swat3_sa_add_cell(&world, "hall", (struct swat3_vec3){100, 0, 0},
                          (struct swat3_vec3){200, 96, 100}, 0.8f, 25, 0) == 1);
  CHECK(swat3_sa_add_cell(&world, "store", (struct swat3_vec3){200, 0, 0},
                          (struct swat3_vec3){300, 96, 100}, 0.8f, 25, 0) == 2);
  CHECK(swat3_sa_add_portal(&world, 0, 1, 0, 0, (struct swat3_vec3){100, 48, 50}) >= 0);
  CHECK(swat3_sa_add_portal(&world, 1, 2, -1, 1, (struct swat3_vec3){200, 48, 50}) >= 0);
  CHECK(swat3_sa_cell_at(&world, (struct swat3_vec3){99, 48, 50}) == 0);
  CHECK(swat3_sa_cell_at(&world, (struct swat3_vec3){101, 48, 50}) == 1);

  enum { FRAMES = 64 };
  int16_t tone[FRAMES], open_pcm[FRAMES * 2], mixed[FRAMES * 2];
  for (int i = 0; i < FRAMES; i++)
    tone[i] = (i % 2 == 0) ? 12000 : -12000;
  const struct swat3_pcm clip = {22050, FRAMES, tone};
  const struct swat3_vec3 source = {50, 48, 40};
  const struct swat3_vec3 listener = {250, 48, 70};
  const float states[] = {1, 0.5f, 0, 1};
  float previous_level = 0;
  float previous_cutoff = 0;
  long open_energy = 0;

  for (size_t i = 0; i < sizeof states / sizeof states[0]; i++) {
    swat3_sa_set_door_open(&world, 0, states[i]);
    CHECK(swat3_sa_can_see(&world, NULL, source, 0, 90, listener, 0) == (states[i] > 0));

    struct swat3_sa_hearing impact, radio;
    swat3_sa_propagate(&world, SWAT3_SA_GUNSHOT_UNSUPPRESSED, source, listener, 0, &impact);
    CHECK(impact.heard && impact.hops == 2);
    CHECK(impact.arrival_dir.x < 0 && impact.arrival_dir.z < 0);
    if (i == 1 || i == 2) {
      CHECK(impact.perceived_db < previous_level);
      CHECK(impact.lowpass_cutoff < previous_cutoff);
    }
    previous_level = impact.perceived_db;
    previous_cutoff = impact.lowpass_cutoff;

    swat3_sa_propagate(&world, SWAT3_SA_RADIO, source, listener, 1, &radio);
    CHECK(radio.heard && radio.hops == 0 && radio.lowpass_cutoff == 1);
    int voice = swat3_sa_trigger_voice(&world, &clip, SWAT3_SA_GUNSHOT_UNSUPPRESSED,
                                        source, listener, 0);
    CHECK(voice >= 0);
    swat3_sa_mix_stereo(&world, mixed, FRAMES);
    long energy = 0;
    for (size_t j = 0; j < sizeof mixed / sizeof mixed[0]; j++)
      energy += abs(mixed[j]);
    CHECK(energy > 0);
    if (i == 0) {
      memcpy(open_pcm, mixed, sizeof open_pcm);
      open_energy = energy;
    } else if (i == 3) {
      CHECK(memcmp(open_pcm, mixed, sizeof open_pcm) == 0);
    } else {
      CHECK(energy < open_energy);
    }
    swat3_sa_mix_stereo(&world, mixed, 1);
    CHECK(!world.voices[voice].active);
  }
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  sim.sa = world;
  sim.sa.cells[2].noise_db = 40;
  sim.nnpcs = 1;
  sim.npcs[0] = (struct swat3_npc){
    .active = 1, .role = SWAT3_ROLE_SUSPECT, .state = SWAT3_NPC_IDLE,
    .pos = listener, .morale = 1.0f
  };
  swat3_sa_set_door_open(&sim.sa, 0, 0);
  swat3_ai_notify_event(&sim, SWAT3_SA_FOOTSTEP_RUN, source);
  CHECK(sim.npcs[0].state == SWAT3_NPC_IDLE);
  swat3_sa_set_door_open(&sim.sa, 0, 1);
  swat3_ai_notify_event(&sim, SWAT3_SA_FOOTSTEP_RUN, source);
  CHECK(sim.npcs[0].state == SWAT3_NPC_ALERTED);
  swat3_sim_shutdown(&sim);
  return 0;
}

static int test_parallel_portal_order(void)
{
  struct swat3_sa_world world;
  swat3_sa_init(&world);
  for (int i = 0; i < 4; i++) {
    const float lo = (float)i * 100;
    CHECK(swat3_sa_add_cell(&world, "room", (struct swat3_vec3){lo, 0, 0},
                            (struct swat3_vec3){lo + 100, 96, 100}, 1, 15, 0) == i);
  }

  CHECK(swat3_sa_add_portal(&world, 1, 0, 0, 1, (struct swat3_vec3){100, 48, 25}) == 0);
  for (int i = 1; i < SWAT3_SA_MAX_PORTALS - 1; i++)
    CHECK(swat3_sa_add_portal(&world, 2, 3, -1, 1, (struct swat3_vec3){300, 48, 50}) == i);
  CHECK(swat3_sa_add_portal(&world, 0, 1, -1, 1, (struct swat3_vec3){100, 48, 75}) ==
        SWAT3_SA_MAX_PORTALS - 1);
  CHECK(swat3_sa_add_portal(&world, 0, 1, -1, 1, (struct swat3_vec3){100, 48, 50}) < 0);

  const struct swat3_vec3 left = {50, 48, 50}, right = {150, 48, 50};
  struct swat3_sa_hearing first, second;
  swat3_sa_propagate(&world, SWAT3_SA_FOOTSTEP_RUN, left, right, 0, &first);
  CHECK(first.hops == 1 && first.arrival_dir.z < 0);
  swat3_sa_propagate(&world, SWAT3_SA_FOOTSTEP_RUN, right, left, 0, &first);
  CHECK(first.hops == 1 && first.arrival_dir.z < 0);

  swat3_sa_set_door_open(&world, 0, 0);
  swat3_sa_propagate(&world, SWAT3_SA_FOOTSTEP_RUN, left, right, 0, &second);
  CHECK(second.hops == 1 && second.arrival_dir.z > 0);
  CHECK(second.perceived_db == first.perceived_db && second.lowpass_cutoff == first.lowpass_cutoff);
  swat3_sa_propagate(&world, SWAT3_SA_FOOTSTEP_RUN, right, left, 0, &second);
  CHECK(second.hops == 1 && second.arrival_dir.z > 0);
  return 0;
}

static int test_sight_geometry(void)
{
  struct swat3_plane plane = {1, 0, 0, 100};
  struct swat3_vec3 vertices[] = {{100, 0, 0}, {100, 100, 0}, {100, 0, 100}};
  uint32_t indices[] = {0, 1, 2};
  struct swat3_scn_poly wall = {.num_verts = 3, .alpha = 255};
  struct swat3_scn scene = {
    .npolys = 1, .nplanes = 1, .nverts = 3, .ncorners = 3,
    .polys = &wall, .planes = &plane, .verts = vertices, .indices = indices
  };
  const struct swat3_vec3 lower_left = {50, 20, 20};
  const struct swat3_vec3 far_lower_left = {150, 20, 20};
  const struct swat3_vec3 upper_right = {50, 80, 80};
  const struct swat3_vec3 far_upper_right = {150, 80, 80};
  const struct swat3_vec3 on_edge = {50, 50, 50};
  const struct swat3_vec3 far_on_edge = {150, 50, 50};

  CHECK(!swat3_sa_can_see(NULL, &scene, lower_left, 0, 90, far_lower_left, 0));
  CHECK(swat3_sa_can_see(NULL, &scene, upper_right, 0, 90, far_upper_right, 0));
  CHECK(!swat3_sa_can_see(NULL, &scene, on_edge, 0, 90, far_on_edge, 0));

  uint32_t reversed[] = {2, 1, 0};
  scene.indices = reversed;
  CHECK(!swat3_sa_can_see(NULL, &scene, lower_left, 0, 90, far_lower_left, 0));
  CHECK(swat3_sa_can_see(NULL, &scene, upper_right, 0, 90, far_upper_right, 0));
  CHECK(!swat3_sa_can_see(NULL, &scene, on_edge, 0, 90, far_on_edge, 0));

  wall.alpha = 0;
  CHECK(swat3_sa_can_see(NULL, &scene, lower_left, 0, 90, far_lower_left, 0));

  wall.alpha = 255;
  scene.ncorners = 2;
  CHECK(swat3_sa_can_see(NULL, &scene, lower_left, 0, 90, far_lower_left, 0));

  struct swat3_scn_kv door_class = {.key = "classname", .val = "Door"};
  struct swat3_scn_entity entity = {.model_idx = 1, .nkv = 1, .kv = &door_class};
  struct swat3_scn_submodel door = {
    .npolys = 1, .nplanes = 1, .nverts = 3, .ncorners = 3,
    .polys = &wall, .planes = &plane, .verts = vertices, .indices = indices
  };
  scene = (struct swat3_scn){
    .nsubmodels = 1, .submodels = &door, .nentities = 1, .entities = &entity
  };
  struct swat3_sa_world world;
  swat3_sa_init(&world);
  swat3_sa_set_door_open(&world, 0, 0);
  CHECK(!swat3_sa_can_see(&world, &scene, lower_left, 0, 90, far_lower_left, 0));
  CHECK(swat3_sa_can_see(&world, &scene, upper_right, 0, 90, far_upper_right, 0));
  swat3_sa_set_door_open(&world, 0, 1);
  CHECK(swat3_sa_can_see(&world, &scene, lower_left, 0, 90, far_lower_left, 0));
  return 0;
}

static int test_door_links_with_overlapping_cell_bounds(void)
{
  /* Equal cell bounds cannot distinguish the sides of this doorway. The
   * independently labeled floor polygons can. */
  struct swat3_vec3 vertices[] = {
    {-100, 0, 0}, {0, 0, 0}, {0, 0, 100}, {-100, 0, 100},
    {100, 0, 0}, {100, 0, 100}, {0, 96, 0}, {0, 96, 100}
  };
  uint32_t indices[] = {0, 1, 2, 3, 1, 4, 5, 2, 1, 2, 7, 6};
  struct swat3_plane planes[] = {{0, 1, 0, 0}, {1, 0, 0, 0}};
  struct swat3_scn_poly faces[] = {
    {.first_corner = 0, .num_verts = 4, .cell_id = 0},
    {.first_corner = 4, .num_verts = 4, .cell_id = 1},
    {.first_corner = 8, .num_verts = 4, .plane_idx = 1, .alpha = 255}
  };
  struct swat3_scn_kv left[] = {
    {.key = "classname", .val = "cell"}, {.key = "targetname", .val = "left"},
    {.key = "origin", .val = "0 0 50"}, {.key = "cell_index", .val = "0"}
  };
  struct swat3_scn_kv right[] = {
    {.key = "classname", .val = "cell"}, {.key = "targetname", .val = "right"},
    {.key = "origin", .val = "0 0 50"}, {.key = "cell_index", .val = "1"}
  };
  struct swat3_scn_kv door[] = {
    {.key = "classname", .val = "Door"}, {.key = "Origin", .val = "0 0 32"},
    {.key = "Origin2", .val = "0 0 68"}
  };
  struct swat3_scn_kv portal = {.key = "classname", .val = "func_portal"};
  struct swat3_scn_entity entities[] = {
    {.nkv = 4, .kv = left}, {.nkv = 4, .kv = right},
    {.model_idx = 1, .nkv = 3, .kv = door}, {.model_idx = -1, .nkv = 1, .kv = &portal}
  };
  struct swat3_scn_submodel panel = {0};
  struct swat3_scn scene = {
    .nverts = 8, .ncorners = 12, .npolys = 2, .nplanes = 2,
    .nentities = 3, .nsubmodels = 1, .verts = vertices, .indices = indices,
    .planes = planes, .polys = faces, .submodels = &panel, .entities = entities
  };

  struct swat3_sa_world world;
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(world.ncells == 2 && world.nportals == 1);
  CHECK(world.portals[0].cell_a == 0 && world.portals[0].cell_b == 1);

  CHECK(world.portals[0].door_idx == 0 && world.portals[0].open_fraction == 0);

  const struct swat3_vec3 source = {-42, 48, 50}, listener = {42, 48, 50};
  struct swat3_sa_hearing closed, open;
  swat3_sa_propagate(&world, SWAT3_SA_GUNSHOT_UNSUPPRESSED, source, listener, 0, &closed);
  CHECK(closed.heard && closed.hops == 1);
  CHECK(!swat3_sa_can_see(&world, &scene, source, 0, 90, listener, 1));
  swat3_sa_set_door_open(&world, 0, 1.0f);
  CHECK(world.portals[0].open_fraction == 1.0f);
  swat3_sa_propagate(&world, SWAT3_SA_GUNSHOT_UNSUPPRESSED, source, listener, 0, &open);
  CHECK(open.heard && open.hops == 1);
  CHECK(swat3_sa_can_see(&world, &scene, source, 0, 90, listener, 1));
  CHECK(open.perceived_db > closed.perceived_db);
  CHECK(open.lowpass_cutoff > closed.lowpass_cutoff);

  /* The doorway still links cells that end before the outer probes. */
  vertices[0].x = vertices[3].x = -24.f;
  vertices[4].x = vertices[5].x = 24.f;
  const struct swat3_vec3 near_source = {-12, 48, 50}, near_listener = {12, 48, 50};
  struct swat3_sa_hearing narrow_closed, narrow_open;
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(world.nportals == 1 && world.portals[0].door_idx == 0);
  swat3_sa_propagate(&world, SWAT3_SA_FOOTSTEP_RUN, near_source, near_listener, 0, &narrow_closed);
  CHECK(narrow_closed.heard && narrow_closed.hops == 1 && narrow_closed.lowpass_cutoff == 0.28f);
  swat3_sa_set_door_open(&world, 0, 1.f);
  swat3_sa_propagate(&world, SWAT3_SA_FOOTSTEP_RUN, near_source, near_listener, 0, &narrow_open);
  CHECK(narrow_open.heard && narrow_open.hops == 1 && narrow_open.lowpass_cutoff == 0.94f);
  CHECK(narrow_open.perceived_db > narrow_closed.perceived_db);
  vertices[0].x = vertices[3].x = -100.f;
  vertices[4].x = vertices[5].x = 100.f;

  /* A door inside one room should not create an acoustic boundary. */
  faces[1].cell_id = 0;
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(world.nportals == 0);

  int16_t tone[] = {12000, -12000};
  const struct swat3_pcm clip = {22050, 2, tone};
  struct swat3_sa_world mixer;
  swat3_sa_init(&mixer);
  faces[1].cell_id = 1;
  swat3_sa_build_from_scn(&world, &scene);
  int voice = swat3_sa_trigger_voice_in_world(&mixer, &world, &clip,
                                               SWAT3_SA_GUNSHOT_UNSUPPRESSED, source, listener, 0);
  CHECK(voice >= 0 && mixer.voices[voice].lowpass_cutoff == closed.lowpass_cutoff);

  /* A map with compiled portal markers can recover a clear floor seam. */
  entities[2] = entities[3];
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(world.nportals == 1 && world.portals[0].door_idx == -1);
  swat3_sa_propagate(&world, SWAT3_SA_GUNSHOT_UNSUPPRESSED, source, listener, 0, &open);
  CHECK(open.heard && open.hops == 1 && open.perceived_db > closed.perceived_db);

  scene.npolys = 3; /* A wall covering the seam must prevent the inferred route. */
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(world.nportals == 0);

  scene.npolys = 2;
  scene.nentities = 4;
  entities[3] = (struct swat3_scn_entity){.model_idx = 1, .nkv = 1, .kv = door};
  panel = (struct swat3_scn_submodel){
    .npolys = 1, .nplanes = 2, .nverts = 8, .ncorners = 12,
    .polys = &faces[2], .planes = planes, .verts = vertices, .indices = indices
  };
  /* A closed movable panel with missing hinge data must not become an arch. */
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(world.nportals == 0);

  for (size_t i = 0; i < sizeof vertices / sizeof vertices[0]; i++)
    vertices[i].x += 20.f;
  planes[1].dist = -20.f; /* Compiler convention: n·x + d = 0. */
  panel.bmin = (struct swat3_vec3){20, 0, 0};
  panel.bmax = (struct swat3_vec3){20, 96, 100};
  struct swat3_scn_portal compiled = {
    .cell_a = 0, .cell_b = 1, .normal = {1, 0, 0},
    .bmin = {19, 0, 0}, .bmax = {21, 96, 100}
  };
  scene.compiled_portals = &compiled;
  scene.ncompiled_portals = 1;
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(!world.has_inferred_portals && world.nportals == 1);
  CHECK(world.portals[0].door_idx == 0 && world.portals[0].open_fraction == 0.f);
  struct swat3_vec3 west = {source.x + 20.f, source.y, source.z};
  struct swat3_vec3 east = {listener.x + 20.f, listener.y, listener.z};
  CHECK(!swat3_sa_segment_clear(&world, &scene, west, east));
  swat3_sa_propagate(&world, SWAT3_SA_GUNSHOT_UNSUPPRESSED, west, east, 0, &closed);
  CHECK(closed.hops == 1 && closed.lowpass_cutoff == 0.28f);
  swat3_sa_set_door_open(&world, 0, 1.f);
  CHECK(swat3_sa_segment_clear(&world, &scene, west, east));
  swat3_sa_propagate(&world, SWAT3_SA_GUNSHOT_UNSUPPRESSED, west, east, 0, &open);
  CHECK(open.hops == 1 && open.lowpass_cutoff == 0.94f && open.perceived_db > closed.perceived_db);

  /* Keep the authored door when a compiled passage describes the same pair. */
  entities[3].nkv = 3;
  door[1].val = "20 0 32";
  door[2].val = "20 0 68";
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(world.nportals == 1 && world.portals[0].door_idx == 0);
  CHECK(world.portals[0].pos.y == 36.f && world.portals[0].open_fraction == 0.f);
  CHECK(!swat3_sa_segment_clear(&world, &scene, (struct swat3_vec3){12, 48, 50},
                               (struct swat3_vec3){28, 48, 50}));
  swat3_sa_set_door_open(&world, 0, 1.f);

  /* The static face occupies x=20 even though the stored offset is -20. */
  scene.npolys = 3;
  CHECK(!swat3_sa_segment_clear(&world, &scene, (struct swat3_vec3){12, 48, 50},
                               (struct swat3_vec3){28, 48, 50}));
  CHECK(swat3_sa_segment_clear(&world, &scene, (struct swat3_vec3){-28, 48, 50},
                              (struct swat3_vec3){-12, 48, 50}));

  /* A sliding panel supplies the doorway when the compiled link is absent. */
  scene.npolys = 2;
  door[0].val = "SlidingDoor";
  door[1].val = "20 0 0";
  door[2].val = "20 96 0";
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(world.nportals == 1 && world.portals[0].door_idx == 0);
  scene.ncompiled_portals = 0;
  swat3_sa_build_from_scn(&world, &scene);
  CHECK(world.nportals == 1 && world.portals[0].door_idx == 0);
  CHECK(world.portals[0].open_fraction == 0.f);
  swat3_sa_propagate(&world, SWAT3_SA_GUNSHOT_UNSUPPRESSED, west, east, 0, &closed);
  CHECK(closed.heard && closed.hops == 1 && closed.lowpass_cutoff == 0.28f);
  swat3_sa_set_door_open(&world, 0, 1.f);
  swat3_sa_propagate(&world, SWAT3_SA_GUNSHOT_UNSUPPRESSED, west, east, 0, &open);
  CHECK(open.heard && open.hops == 1 && open.lowpass_cutoff == 0.94f);
  CHECK(open.perceived_db > closed.perceived_db);
  return 0;
}

static int test_echo_limits(void)
{
  static const char presets[] =
      "SoundEnvironments\n{\n test_room 3 4 2 1\n}\n";
  static const char invalid[] =
      "SoundEnvironments\n{\n test_room 4 4 2 0.1\n test_room 1 4 2 0\n"
      " test_room 1 4 2 1.01\n test_room 1 4 2 NaN\n}\n";
  static const char dry[] = "SoundEnvironments\n{\n test_room 0 0 0 0\n}\n";
  struct swat3_sa_world world;
  swat3_sa_init(&world);
  CHECK(swat3_sa_add_cell(&world, "room", (struct swat3_vec3){0, 0, 0},
                          (struct swat3_vec3){100, 96, 100}, 0.8f, 25.0f, 0.35f) == 0);
  world.cells[0].sound_environment = "TEST_ROOM";
  struct swat3_dat_table table;
  CHECK(!swat3_fmt_parse_dat(presets, sizeof presets - 1, &table));
  swat3_sa_apply_sound_environments(&world, &table);
  swat3_fmt_free_dat(&table);
  CHECK(!swat3_fmt_parse_dat(invalid, sizeof invalid - 1, &table));
  swat3_sa_apply_sound_environments(&world, &table);
  swat3_fmt_free_dat(&table);
  CHECK(world.cells[0].echo.count == 3 && world.cells[0].echo.delay_frames == 22050);
  CHECK(world.cells[0].echo.decay == 0.5f && world.cells[0].reverb == 0.85f);

  int16_t impulse[] = {16000};
  const struct swat3_pcm clip = {22050, 1, impulse};
  const struct swat3_vec3 pos = {50, 48, 50};
  CHECK(swat3_sa_trigger_voice(&world, &clip, SWAT3_SA_GUNSHOT_UNSUPPRESSED, pos, pos, 0) >= 0);
  /* All three taps must survive ring wrap, including the farthest one. */
  world.echo_pos = SWAT3_SA_ECHO_BUFFER - 10;
  int last = 0;
  for (int frame = 0; frame <= SWAT3_SA_SAMPLE_RATE * 3 + 1; frame++) {
    int16_t sample[2];
    swat3_sa_mix_stereo(&world, sample, 1);
    CHECK(sample[0] == sample[1]);
    if (frame == 0) {
      CHECK(sample[0] > 0);
    } else if (frame % SWAT3_SA_SAMPLE_RATE == 0) {
      CHECK(sample[0] > 0 && (!last || abs(last - 2 * sample[0]) <= 1));
      last = sample[0];
    } else {
      CHECK(sample[0] == 0);
    }
  }

  CHECK(!swat3_fmt_parse_dat(dry, sizeof dry - 1, &table));
  swat3_sa_apply_sound_environments(&world, &table);
  swat3_fmt_free_dat(&table);
  CHECK(!world.cells[0].echo.count && world.cells[0].reverb == 0.0f);
  return 0;
}

static int test_sight_block_culling(void)
{
  enum { NPOLYS = 200 };
  struct swat3_vec3 verts[NPOLYS * 4];
  uint32_t indices[NPOLYS * 4];
  struct swat3_plane planes[NPOLYS];
  struct swat3_scn_poly polys[NPOLYS];
  enum { TRANSLUCENT = 171, MALFORMED = 172, BLOCKER = 173 };
  memset(polys, 0, sizeof polys);
  for (int i = 0; i < NPOLYS; i++) {
    float x = (float)(i * 20 + 20);
    float z = (float)((i % 5) * 40);
    verts[i * 4 + 0] = (struct swat3_vec3){ x, 0.f, z };
    verts[i * 4 + 1] = (struct swat3_vec3){ x, 0.f, z + 30.f };
    verts[i * 4 + 2] = (struct swat3_vec3){ x, 80.f, z + 30.f };
    verts[i * 4 + 3] = (struct swat3_vec3){ x, 80.f, z };
    for (int k = 0; k < 4; k++)
      indices[i * 4 + k] = (uint32_t)(i * 4 + k);
    planes[i] = (struct swat3_plane){ 1.f, 0.f, 0.f, x };
    snprintf(polys[i].tex_name, sizeof polys[i].tex_name, "brick");
    polys[i].plane_idx = (uint32_t)i;
    polys[i].first_corner = (uint32_t)(i * 4);
    polys[i].num_verts = 4;
    polys[i].alpha = i == BLOCKER ? 255u : 10u;
  }
  struct swat3_scn scn = {0};
  scn.npolys = NPOLYS;
  scn.polys = polys;
  scn.nplanes = NPOLYS;
  scn.planes = planes;
  scn.nverts = NPOLYS * 4;
  scn.verts = verts;
  scn.ncorners = NPOLYS * 4;
  scn.indices = indices;

  struct swat3_sa_world *world = calloc(1, sizeof *world);
  CHECK(world != NULL);
  swat3_sa_build_from_scn(world, &scn);
  CHECK(world->sight_blocks_valid == 1);

  float blocker_x = verts[BLOCKER * 4].x;
  float blocker_z = verts[BLOCKER * 4].z + 15.f;
  for (int q = 0; q < 24; q++) {
    struct swat3_vec3 a = { blocker_x - 15.f, 40.f, (float)(q * 10) };
    struct swat3_vec3 b = { blocker_x + 15.f, 40.f, (float)(q * 10) };
    int c_fast = swat3_sa_segment_clear(world, &scn, a, b);
    int c_ref  = swat3_sa_segment_clear(NULL,  &scn, a, b);
    CHECK(c_fast == c_ref);
  }
  CHECK(!swat3_sa_segment_clear(world, &scn,
                                (struct swat3_vec3){ blocker_x - 10.f, 40.f, blocker_z },
                                (struct swat3_vec3){ blocker_x + 10.f, 40.f, blocker_z }));
  CHECK(swat3_sa_segment_clear(world, &scn,
                               (struct swat3_vec3){ blocker_x - 10.f, 40.f, blocker_z + 60.f },
                               (struct swat3_vec3){ blocker_x + 10.f, 40.f, blocker_z + 60.f }));

  polys[MALFORMED].alpha = 255u;
  indices[MALFORMED * 4 + 3] = scn.nverts;
  swat3_sa_build_from_scn(world, &scn);
  for (int i = TRANSLUCENT; i <= BLOCKER; i++) {
    const struct swat3_vec3 a = { verts[i * 4].x - 10.f, 40.f, verts[i * 4].z + 15.f };
    const struct swat3_vec3 b = { a.x + 20.f, a.y, a.z };
    uint32_t hit = UINT32_MAX;
    CHECK(swat3_sa_segment_clear_hint(world, &scn, a, b, &hit) == (i != BLOCKER));
    CHECK(hit == (i == BLOCKER ? (uint32_t)BLOCKER : UINT32_MAX));
  }
  free(world);
  return 0;
}

int main(void)
{
  if (test_door_panel_rows() || test_parallel_compiled_passages() || test_parallel_passages_route_to_listener())
    return 1;
  int failure = test_door_transitions();
  failure |= test_door_links_with_overlapping_cell_bounds();
  failure |= test_sight_geometry();
  failure |= test_parallel_portal_order();
  failure |= test_echo_limits();
  failure |= test_sight_block_culling();
  return failure;
}
