/* SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "render/raster3d.h"
#include "sim/physics_fx.h"
#include "sim/sim.h"

static size_t count_particles(const struct swat3_physics_fx *fx,
                              enum swat3_particle_kind kind)
{
  size_t count = 0;
  for (size_t i = 0; i < SWAT3_MAX_PARTICLES; ++i) {
    if (fx->particles[i].active && fx->particles[i].kind == kind)
      ++count;
  }
  return count;
}

static void test_ragdoll(void)
{
  struct swat3_physics_fx fx;
  swat3_physics_fx_init(&fx);
  swat3_physics_fx_spawn_ragdoll(&fx, 0, (struct swat3_vec3){2, 0, 0},
                                0.3f, (struct swat3_vec3){1, 0, 1}, 1, 0);
  const struct swat3_ragdoll *rag = swat3_physics_fx_find_ragdoll(&fx, 0);
  assert(rag && rag->active);
  const float initial_y = rag->pelvis_pos.y;
  for (int tick = 0; tick < 45; ++tick) {
    swat3_physics_fx_step(&fx, NULL);
    assert(isfinite(rag->pelvis_pos.x));
    assert(isfinite(rag->pelvis_pos.y));
    assert(isfinite(rag->pelvis_pos.z));
  }
  assert(rag->pelvis_pos.y < initial_y);
  assert(rag->pelvis.pos.y >= rag->floor_y && rag->pelvis.pos.y <= rag->floor_y + 6.0f);
  assert(isfinite(rag->pitch_rad) && fabsf(rag->pitch_rad) > 0.001f);
  assert(isfinite(rag->roll_rad) && fabsf(rag->roll_rad) > 0.001f);
  assert(rag->settled);
}

static void test_glass(void)
{
  struct swat3_physics_fx fx;
  struct swat3_scn empty = {0};
  struct swat3_submodel_xfm xfms[1] = {0};
  const struct swat3_breakable panel = {
    .submodel_idx = 0, .bmin = {1, -1, -1}, .bmax = {2, 1, 1}, .hp = 10
  };
  const struct swat3_vec3 start = {0, 0, 0}, end = {3, 0, 0};

  swat3_physics_fx_init(&fx);
  swat3_physics_fx_collect_glass(&fx, &empty);
  assert(fx.nbreakables == 0);
  fx.breakables[fx.nbreakables++] = panel;
  assert(swat3_physics_fx_bullet_glass(&fx, start, end, 2) == 0);
  assert(fx.breakables[0].hp < panel.hp && !fx.breakables[0].shattered);
  assert(swat3_physics_fx_bullet_glass(&fx, start, end, 20) == 1);
  assert(count_particles(&fx, SWAT3_PARTICLE_GLASS) >= 10);
  swat3_physics_fx_apply_submodels(&fx, xfms, 1);
  assert(xfms[0].hidden == 1);

  swat3_physics_fx_destroy(&fx);
  fx.breakables[fx.nbreakables++] = panel;
  swat3_physics_fx_blast_glass(&fx, start, 5);
  assert(fx.breakables[0].shattered);
  assert(count_particles(&fx, SWAT3_PARTICLE_GLASS) > 0);
}

static void test_karma_props(void)
{
  struct swat3_scn_kv keys[][4] = {
    {{.key = "classname", .val = "Karma_Prop"}, {.key = "origin", .val = "0 5.5 0"},
     {.key = "kind", .val = "glass"}},
    {{.key = "classname", .val = "karma_prop"}, {.key = "origin", .val = "100 7.5 0"},
     {.key = "kind", .val = "electronics"}, {.key = "angles", .val = "15 30 -45"}},
    {{.key = "classname", .val = "karma_prop"}, {.key = "origin", .val = "250 6 0"},
     {.key = "kind", .val = "box"}}
  };
  struct swat3_scn_entity entities[] = {
    {.nkv = 3, .kv = keys[0]},
    {.nkv = 4, .kv = keys[1]},
    {.nkv = 3, .kv = keys[2]}
  };
  const struct swat3_scn scene = {.nentities = 3, .entities = entities};
  struct swat3_physics_fx fx;
  float first_pose[3][7];

  swat3_physics_fx_init(&fx);
  for (int run = 0; run < 2; ++run) {
    swat3_physics_fx_collect_props(&fx, &scene);
    assert(fx.nprops == 3);
    const struct swat3_karma_prop *glass = &fx.props[0];
    const struct swat3_karma_prop *monitor = &fx.props[1];
    const struct swat3_karma_prop *box = &fx.props[2];
    assert(glass->kind == SWAT3_KARMA_GLASS && glass->asleep);
    assert(monitor->kind == SWAT3_KARMA_ELECTRONICS && monitor->asleep);
    assert(box->kind == SWAT3_KARMA_BOX && box->asleep);
    float qlen = sqrtf(monitor->qx * monitor->qx + monitor->qy * monitor->qy +
                       monitor->qz * monitor->qz + monitor->qw * monitor->qw);
    assert(fabsf(qlen - 1.f) < 1e-5f);
    assert(fabsf(monitor->qx) > 0.01f && fabsf(monitor->qy) > 0.01f &&
           fabsf(monitor->qz) > 0.01f);
    uint32_t rng = fx.rng;
    swat3_physics_fx_step(&fx, NULL);
    assert(fx.rng == rng);

    assert(swat3_physics_fx_bullet_prop(&fx, (struct swat3_vec3){-10, 5.5f, 0},
                                        (struct swat3_vec3){20, 5.5f, 0}, 8.f, 0u) == 1);
    assert(!glass->active && glass->broken && monitor->asleep);
    assert(count_particles(&fx, SWAT3_PARTICLE_GLASS) == 12);

    assert(swat3_physics_fx_bullet_prop(&fx, (struct swat3_vec3){85, 10, 2},
                                        (struct swat3_vec3){115, 10, 2}, 30.f, 0u) == 1);
    assert(!monitor->asleep && monitor->broken && monitor->active);
    assert(count_particles(&fx, SWAT3_PARTICLE_SPARK) == 8);
    assert(count_particles(&fx, SWAT3_PARTICLE_SMOKE) == 3);
    for (int tick = 0; tick < 180; ++tick)
      swat3_physics_fx_step(&fx, NULL);
    struct swat3_vec3 rx, ry, rz;
    swat3_karma_prop_basis(monitor, &rx, &ry, &rz);
    float half_h = fabsf(rx.y) * monitor->half_extents.x +
                   fabsf(ry.y) * monitor->half_extents.y +
                   fabsf(rz.y) * monitor->half_extents.z;
    assert(monitor->asleep && fabsf(monitor->pos.y - (monitor->floor_y + half_h)) < 0.01f);

    float box_x = box->pos.x;
    swat3_physics_fx_blast_props(&fx, NULL, (struct swat3_vec3){box_x - 12.f, box->pos.y, 0}, 30.f);
    assert(!box->asleep);
    for (int tick = 0; tick < 180; ++tick)
      swat3_physics_fx_step(&fx, NULL);
    assert(box->asleep && box->pos.x > box_x);

    box_x = box->pos.x;
    swat3_physics_fx_bump_props(&fx, NULL,
                               (struct swat3_vec3){box_x - 12.f, box->floor_y, box->pos.z},
                               (struct swat3_vec3){80, 0, 0});
    assert(!box->asleep);
    swat3_physics_fx_step(&fx, NULL);
    assert(box->pos.x > box_x);

    for (size_t i = 0; i < fx.nprops; ++i) {
      const struct swat3_karma_prop *p = &fx.props[i];
      float pose[] = {p->pos.x, p->pos.y, p->pos.z, p->qx, p->qy, p->qz, p->qw};
      if (run == 0)
        memcpy(first_pose[i], pose, sizeof pose);
      else
        assert(memcmp(first_pose[i], pose, sizeof pose) == 0);
    }
    swat3_physics_fx_destroy(&fx);
  }

  fx.nprops = fx.cap_props = 300;
  fx.props = calloc(fx.cap_props, sizeof *fx.props);
  assert(fx.props);
  fx.props[0] = (struct swat3_karma_prop){
    .kind = SWAT3_KARMA_BOX, .active = 1, .mass = 1.f, .hp = 50.f,
    .pos = {0, 6, 0}, .half_extents = {8, 6, 2},
    .qy = sinf(0.78539816f), .qw = cosf(0.78539816f)
  };
  const uint32_t generated_id = swat3_physics_fx_next_pellet_id(&fx);
  assert(generated_id >= UINT32_C(0x80000001));
  const uint32_t pellet_ids[] = {1u, 7u, generated_id};
  const struct swat3_vec3 start = {0, 20, 6}, end = {0, 0, 6};
  for (size_t i = 0; i < sizeof pellet_ids / sizeof pellet_ids[0]; ++i) {
    const uint32_t pellet_id = pellet_ids[i];
    assert(swat3_physics_fx_bullet_prop(&fx, start, end, 1.f, pellet_id) == 1);
    assert(swat3_physics_fx_bullet_prop(&fx, start, end, 1.f, 0u) == 1);
    assert(swat3_physics_fx_bullet_prop(&fx, start, end, 1.f, 0u) == 1);
    assert(fx.props[0].active && fx.props[0].last_hit_pellet == pellet_id);
    assert(swat3_physics_fx_bullet_prop(&fx, start, end, 1.f, pellet_id) == 0);
  }
  assert(swat3_physics_fx_bullet_prop(&fx, (struct swat3_vec3){6, 20, 0},
                                      (struct swat3_vec3){6, 0, 0}, 1.f, 0u) == 0);
  swat3_physics_fx_destroy(&fx);
}

static void test_particles(void)
{
  struct swat3_physics_fx fx;
  const struct swat3_vec3 origin = {0, 0, 0}, dir = {1, 0, 0};
  swat3_physics_fx_init(&fx);
  swat3_physics_fx_emit_cs_gas(&fx, origin, 12);
  swat3_physics_fx_emit_smoke(&fx, origin, 1, 8);
  swat3_physics_fx_emit_sparks(&fx, origin, dir, 6);
  swat3_physics_fx_emit_muzzle_smoke(&fx, origin, dir);
  assert(count_particles(&fx, SWAT3_PARTICLE_CS_GAS) == 12);
  assert(count_particles(&fx, SWAT3_PARTICLE_SMOKE) == 8);
  assert(count_particles(&fx, SWAT3_PARTICLE_SPARK) == 6);
  assert(count_particles(&fx, SWAT3_PARTICLE_MUZZLE_SMOKE) > 0);

  unsigned longest = 0;
  for (size_t i = 0; i < SWAT3_MAX_PARTICLES; ++i) {
    if (fx.particles[i].active && fx.particles[i].ttl_ticks > longest)
      longest = fx.particles[i].ttl_ticks;
  }
  assert(longest > 0);
  for (unsigned tick = 0; tick <= longest; ++tick)
    swat3_physics_fx_step(&fx, NULL);
  for (size_t i = 0; i < SWAT3_MAX_PARTICLES; ++i)
    assert(!fx.particles[i].active);
  assert(fx.nactive_particles == 0);
}

static void test_particle_active_slots(void)
{
  struct swat3_physics_fx fx;
  const struct swat3_vec3 origin = {0, 0, 0}, dir = {1, 0, 0};
  const size_t last = SWAT3_MAX_PARTICLES - 1;
  swat3_physics_fx_init(&fx);
  swat3_physics_fx_emit_sparks(&fx, origin, dir, last);
  swat3_physics_fx_emit_cs_gas(&fx, origin, 1);
  swat3_physics_fx_emit_sparks(&fx, origin, dir, 1);
  assert(fx.next_particle == 1);
  assert(fx.nactive_particles == SWAT3_MAX_PARTICLES);

  const unsigned spark_ttl = fx.particles[0].ttl_ticks;
  const unsigned gas_ttl = fx.particles[last].ttl_ticks;
  for (unsigned tick = 0; tick < spark_ttl; ++tick)
    swat3_physics_fx_step(&fx, NULL);
  assert(fx.nactive_particles == 1);
  assert(fx.active_particle_slots[0] == last);
  assert(!fx.particles[0].active);
  assert(fx.particles[last].ttl_ticks == gas_ttl - spark_ttl);

  swat3_physics_fx_emit_smoke(&fx, origin, 1.f, 1);
  const unsigned smoke_ttl = fx.particles[1].ttl_ticks;
  swat3_physics_fx_step(&fx, NULL);
  assert(fx.nactive_particles == 2);
  assert(fx.active_particle_slots[0] == 1);
  assert(fx.active_particle_slots[1] == last);
  assert(fx.particles[1].ttl_ticks == smoke_ttl - 1);
  assert(fx.particles[last].ttl_ticks == gas_ttl - spark_ttl - 1);
}

static void test_particle_first_step_interpolation(void)
{
  struct swat3_physics_fx fx;
  const struct swat3_vec3 origin = {10, 20, 30};
  swat3_physics_fx_init(&fx);
  swat3_physics_fx_emit_sparks(&fx, origin, (struct swat3_vec3){1, 0, 0}, 1);
  const struct swat3_particle *spark = &fx.particles[0];
  const struct swat3_vec3 spawn = spark->pos;

  swat3_physics_fx_step(&fx, NULL);
  assert(spark->active && spark->pos.x > spawn.x);
  assert(spark->render_prev_pos.x == spawn.x);
  assert(spark->render_prev_pos.y == spawn.y);
  assert(spark->render_prev_pos.z == spawn.z);
}

static void test_render(void)
{
  struct swat3_canvas canvas = {0};
  struct swat3_camera cam = {
    .fov_y_deg = 65, .fog_start = 10, .fog_end = 30, .fog_b = 1
  };
  const struct swat3_vtx3d triangle[] = {
    {{20, -8, -8}, 0, 0, 0xff0000ffu},
    {{20, -8,  8}, 0, 0, 0xff0000ffu},
    {{20,  8,  0}, 0, 0, 0xff0000ffu}
  };
  assert(swat3_canvas_init(&canvas, 64, 64) == 0);
  const size_t center = 32 * canvas.w + 32;
  swat3_canvas_clear(&canvas, 0x000000ffu);
  swat3_canvas_draw_poly3d(&canvas, &cam, triangle, 3, NULL, 1);
  const uint32_t clear_pixel = canvas.fb[center];
  assert(canvas.zb[center] > 0);
  cam.fog_enabled = 1;
  swat3_canvas_clear(&canvas, 0x000000ffu);
  swat3_canvas_draw_poly3d(&canvas, &cam, triangle, 3, NULL, 1);
  const uint32_t fog_pixel = canvas.fb[center];
  assert(canvas.zb[center] > 0);
  assert((fog_pixel >> 24) < (clear_pixel >> 24));
  assert(((fog_pixel >> 8) & 255u) > ((clear_pixel >> 8) & 255u));

  struct swat3_gsm gsm;
  memset(&gsm, 0, sizeof gsm);
  swat3_canvas_draw_gsm_world_ragdoll(&canvas, &cam, &gsm,
      (struct swat3_vec3){5, 0, 0}, 0, 0.2f, 0.3f, 0xffffffffu, NULL, NULL, NULL);
  swat3_canvas_free(&canvas);
}

static void cache_obb_test_scene(struct swat3_sim *sim, int cached)
{
  if (cached) {
    swat3_sim_cache_movement_surfaces(sim);
    assert(sim->floor_surfaces != NULL);
    assert(sim->poly_tri_spans == NULL);
    swat3_sim_cache_poly_triangulations(sim);
    assert(sim->poly_tri_spans != NULL);
  } else {
    assert(sim->floor_surfaces == NULL);
    assert(sim->poly_tri_spans == NULL);
  }
}

static void test_obb_concave_polygons(void)
{
  struct swat3_sim sim;
  memset(&sim, 0, sizeof sim);
  sim.loaded = 1;
  sim.scn = (struct swat3_scn){
    .polys = (struct swat3_scn_poly[]){
      {.num_verts = 6, .alpha = 255},
      {.num_verts = 6, .alpha = 255, .first_corner = 6, .plane_idx = 1},
      {.num_verts = 12, .alpha = 255, .first_corner = 12},
      {.num_verts = 4, .alpha = 255, .first_corner = 24, .plane_idx = 2}
    },
    .planes = (struct swat3_plane[]){{.ny = 1}, {.nz = 1}, {.ny = -1, .dist = -120}},
    .verts = (struct swat3_vec3[]){
      {0, 0, 0}, {0, 0, 100}, {50, 0, 100}, {50, 0, 50}, {100, 0, 50}, {100, 0, 0},
      {0, 0, 0}, {100, 0, 0}, {100, 50, 0}, {50, 50, 0}, {50, 100, 0}, {0, 100, 0},
      {200, 0, 0}, {200, 0, 100}, {220, 0, 100}, {220, 0, 40},
      {240, 0, 40}, {240, 0, 100}, {260, 0, 100}, {260, 0, 40},
      {280, 0, 40}, {280, 0, 100}, {300, 0, 100}, {300, 0, 0},
      {0, 120, 0}, {100, 120, 0}, {100, 120, 100}, {0, 120, 100}
    },
    .indices = (uint32_t[]){
      0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
      12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27
    },
    .npolys = 4, .nplanes = 3, .nverts = 28, .ncorners = 28
  };
  const struct swat3_obb obb = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {2, 2, 2}};
  const struct swat3_obb_sweep sweep = {{0, 0, 0, 1}, {0, 0, 0, 1}, {2, 2, 2}};
  for (int cached = 0; cached < 2; ++cached) {
    cache_obb_test_scene(&sim, cached);
    assert((sim.ceil_surfaces != NULL) == cached);
    assert(swat3_sim_obb_blocked_by_world(&sim, (struct swat3_vec3){25, 110, 75},
        (struct swat3_vec3){25, 130, 75}, obb) == 1);
    float y, t;
    assert(swat3_sim_obb_find_floor_y(&sim, (struct swat3_vec3){75, 10, 75},
        (struct swat3_vec3){75, -10, 75}, sweep, 2.f, 0.f, -1e9f, 10.f, NULL, NULL) == 0);
    assert(swat3_sim_obb_find_floor_y(&sim, (struct swat3_vec3){25, 10, 75},
        (struct swat3_vec3){25, -10, 75}, sweep, 2.f, 0.f, -1e9f, 10.f, &y, &t) == 1);
    assert(y == 0.f && fabsf(t - 0.4f) < 0.001f);
    /* A sweep through each tooth hits, and a sweep through either notch clears. */
    for (int i = 0; i < 5; ++i) {
      const float x = 210.f + 20.f * i;
      const int tooth = i % 2 == 0;
      assert(swat3_sim_obb_find_floor_y(&sim, (struct swat3_vec3){x, 10, 75},
          (struct swat3_vec3){x, -10, 75}, sweep, 2.f, 0.f, -1e9f, 10.f, &y, &t) == tooth);
      if (tooth)
        assert(y == 0.f && fabsf(t - 0.4f) < 0.001f);
    }
    assert(swat3_sim_obb_blocked_by_world(&sim, (struct swat3_vec3){75, 75, 10},
        (struct swat3_vec3){75, 75, -10}, obb) == 0);
    assert(swat3_sim_obb_blocked_by_world(&sim, (struct swat3_vec3){25, 75, 10},
        (struct swat3_vec3){25, 75, -10}, obb) == 1);

    struct swat3_physics_fx fx;
    swat3_physics_fx_init(&fx);
    fx.props = calloc(1, sizeof *fx.props);
    assert(fx.props != NULL);
    fx.nprops = fx.cap_props = 1;
    struct swat3_karma_prop *prop = &fx.props[0];
    *prop = (struct swat3_karma_prop){
      .kind = SWAT3_KARMA_BOX, .active = 1, .mass = 1.f, .pos = {25, 75, 10},
      .half_extents = {1, 1, 3}, .vel = {30, 0, -198}, .ang_vel = {0, 12, 0}, .qw = 1.f
    };
    /* The endpoint OBB clears the wall near z=3.5, but the angular sweep
       reaches it. The prop should rotate and slide along X. */
    swat3_physics_fx_step(&fx, &sim);
    assert(prop->active && prop->qy > 0.1f);
    assert(prop->pos.x > 25.f && prop->pos.z == 10.f && prop->vel.z > 0.f);
    swat3_physics_fx_destroy(&fx);
  }
  sim.loaded = 0;
  swat3_sim_shutdown(&sim);
}

static void test_obb_staggered_platforms(void)
{
  struct swat3_sim sim;
  memset(&sim, 0, sizeof sim);
  sim.loaded = 1;
  sim.scn = (struct swat3_scn){
    .polys = (struct swat3_scn_poly[]){
      {.num_verts = 4}, {.num_verts = 4, .first_corner = 4, .plane_idx = 1}
    },
    .planes = (struct swat3_plane[]){{.ny = 1, .dist = 5}, {.ny = 1, .dist = 8}},
    .verts = (struct swat3_vec3[]){
      {0, 5, -20}, {0, 5, 20}, {40, 5, 20}, {40, 5, -20},
      {60, 8, -20}, {60, 8, 20}, {100, 8, 20}, {100, 8, -20}
    },
    .indices = (uint32_t[]){0, 1, 2, 3, 4, 5, 6, 7},
    .npolys = 2, .nplanes = 2, .nverts = 8, .ncorners = 8
  };
  const struct swat3_obb_sweep tumble = {
    {0, 0, 0, 1}, {0, 0, 0.70710678f, 0.70710678f}, {20, 2, 2}
  };
  const struct swat3_obb_sweep box = {{0, 0, 0, 1}, {0, 0, 0, 1}, {5, 5, 5}};
  for (int cached = 0; cached < 2; ++cached) {
    cache_obb_test_scene(&sim, cached);
    float y, t;
    /* The rotating bottom dips through y=5 over the first deck, then rises
       toward y=8 as the bar reaches the far deck. */
    assert(swat3_sim_obb_find_floor_y(&sim, (struct swat3_vec3){0, 13, 0},
        (struct swat3_vec3){100, 28, 0}, tumble, 2.f, 1.f, -1e9f, 14.f, &y, &t) == 1);
    assert(y == 5.f && t > 0.4f && t < 0.5f);

    /* From the opposite direction, both decks have descending contacts.
       The higher deck is reached first, even though its polygon is listed last. */
    const struct swat3_vec3 a = {85, 15, 0}, b = {-15, 5, 0};
    assert(swat3_sim_obb_find_floor_y(&sim, a, b, box, 5.f, 0.f, -1e9f, 5.f, &y, &t) == 1);
    assert(y == 5.f && fabsf(t - 0.5f) < 0.001f);
    assert(swat3_sim_obb_find_floor_y(&sim, a, b, box, 5.f, 0.f, -1e9f, 10.f, &y, &t) == 1);
    assert(y == 8.f && fabsf(t - 0.2f) < 0.001f);
  }
  sim.loaded = 0;
  swat3_sim_shutdown(&sim);
}

static void test_obb_lateral_platform_entry(void)
{
  struct swat3_sim sim = {0};
  sim.loaded = 1;
  sim.scn = (struct swat3_scn){
    .polys = (struct swat3_scn_poly[]){{.num_verts = 4}, {.num_verts = 4, .first_corner = 4}},
    .planes = (struct swat3_plane[]){{.ny = 1, .dist = 5}},
    .verts = (struct swat3_vec3[]){
      {20, 5, -20}, {20, 5, 20}, {60, 5, 20}, {60, 5, -20},
      {24.5f, 5, 40}, {24.5f, 5, 80}, {25.5f, 5, 80}, {25.5f, 5, 40}
    },
    .indices = (uint32_t[]){0, 1, 2, 3, 4, 5, 6, 7},
    .npolys = 2, .nplanes = 1, .nverts = 8, .ncorners = 8
  };
  const struct swat3_obb_sweep box = {{0, 0, 0, 1}, {0, 0, 0, 1}, {2, 2, 2}};
  const struct swat3_vec3 a = {0, 8, 0}, b = {30, 4, 0};
  const struct swat3_obb_sweep rotating = {
    {0, 0, 0, 1}, {0, 0.70710678f, 0, 0.70710678f}, {0.05f, 2, 0.05f}
  };
  for (int cached = 0; cached < 2; ++cached) {
    cache_obb_test_scene(&sim, cached);
    float y, t;
    /* The bottom crosses y=5 at t=0.25, and the leading X face reaches
       the platform at t=0.6 while the box still straddles the plane. */
    assert(swat3_sim_obb_find_floor_y(&sim, a, b, box, 2.f, 0.f, -1e9f, 8.f, &y, &t) == 1);
    assert(y == 5.f && fabsf(t - 0.6f) < 0.001f);
    /* The narrow deck clips the rotating box only briefly after it straddles y=5. */
    assert(swat3_sim_obb_find_floor_y(&sim, (struct swat3_vec3){0, 7.5f, 60},
        (struct swat3_vec3){100, 3.5f, 60}, rotating, 2.f, 8.f, -1e9f, 8.f, &y, &t) == 1);
    assert(y == 5.f && t > 0.243f && t < 0.246f);
  }
  sim.loaded = 0;
  swat3_sim_shutdown(&sim);
}

static float obb_prop_half_height(const struct swat3_karma_prop *prop)
{
  struct swat3_vec3 rx, ry, rz;
  swat3_karma_prop_basis(prop, &rx, &ry, &rz);
  return fabsf(rx.y) * prop->half_extents.x + fabsf(ry.y) * prop->half_extents.y +
         fabsf(rz.y) * prop->half_extents.z;
}

static void test_obb_tumbling_landing(void)
{
  struct swat3_sim sim;
  memset(&sim, 0, sizeof sim);
  sim.loaded = 1;
  sim.scn = (struct swat3_scn){
    .polys = (struct swat3_scn_poly[]){{.num_verts = 4}},
    .planes = (struct swat3_plane[]){{.ny = 1}},
    .verts = (struct swat3_vec3[]){{-100, 0, -100}, {-100, 0, 100}, {100, 0, 100}, {100, 0, -100}},
    .indices = (uint32_t[]){0, 1, 2, 3},
    .npolys = 1, .nplanes = 1, .nverts = 4, .ncorners = 4
  };
  const struct swat3_obb_sweep sweep = {
    {0, 0, 0, 1}, {0, 0, 0.70710678f, 0.70710678f}, {15, 2, 2}
  };
  const struct swat3_vec3 a = {0, 12, 0}, b = {0, 10, 0};
  for (int cached = 0; cached < 2; ++cached) {
    cache_obb_test_scene(&sim, cached);
    float y, t;
    assert(swat3_sim_obb_find_floor_y(&sim, a, b, sweep, 2.f, 1.f, -1e9f, 10.f, &y, &t) == 1);
    assert(y == 0.f && t > 0.4f && t < 0.5f);
    struct swat3_karma_prop contact = {
      .half_extents = sweep.he, .qz = t * sweep.q1[2], .qw = 1.f + t * (sweep.q1[3] - 1.f)
    };
    const float qlen = hypotf(contact.qz, contact.qw);
    contact.qz /= qlen;
    contact.qw /= qlen;
    assert(fabsf(a.y + (b.y - a.y) * t - obb_prop_half_height(&contact)) < 0.03f);

    struct swat3_physics_fx fx;
    swat3_physics_fx_init(&fx);
    fx.props = calloc(1, sizeof *fx.props);
    assert(fx.props != NULL);
    fx.nprops = fx.cap_props = 1;
    struct swat3_karma_prop *prop = &fx.props[0];
    *prop = (struct swat3_karma_prop){
      .kind = SWAT3_KARMA_BOX, .active = 1, .mass = 1.f, .pos = a,
      .half_extents = sweep.he, .ang_vel = {0, 0, 6}, .qw = 1.f, .floor_y = -100.f
    };
    for (int tick = 0; tick < 180 && !prop->asleep; ++tick) {
      swat3_physics_fx_step(&fx, &sim);
      assert(prop->active && prop->pos.y >= obb_prop_half_height(prop) - 0.01f);
    }
    assert(prop->asleep == 1 && prop->floor_y == 0.f && fabsf(prop->qz) > 0.01f);
    assert(fabsf(prop->pos.y - obb_prop_half_height(prop)) < 0.01f);
    swat3_physics_fx_destroy(&fx);
  }
  sim.loaded = 0;
  swat3_sim_shutdown(&sim);
}

static void test_obb_upward_below_platform(void)
{
  struct swat3_sim sim = {
    .loaded = 1,
    .scn = {
      .polys = (struct swat3_scn_poly[]){{.num_verts = 4}},
      .planes = (struct swat3_plane[]){{.ny = 1, .dist = 100}},
      .verts = (struct swat3_vec3[]){
        {-100, 100, -100}, {-100, 100, 100}, {100, 100, 100}, {100, 100, -100}
      },
      .indices = (uint32_t[]){0, 1, 2, 3},
      .npolys = 1, .nplanes = 1, .nverts = 4, .ncorners = 4
    }
  };
  const struct swat3_obb_sweep sweep = {{0, 0, 0, 1}, {0, 0, 0, 1}, {2, 2, 2}};
  for (int cached = 0; cached < 2; ++cached) {
    cache_obb_test_scene(&sim, cached);
    /* Centers sit two units above the specified bottom heights. */
    assert(swat3_sim_obb_find_floor_y(&sim, (struct swat3_vec3){0, 72, 0},
        (struct swat3_vec3){0, 101, 0}, sweep, 2.f, 0.f, -1e9f, 101.f, NULL, NULL) == 0);
    assert(swat3_sim_obb_find_floor_y(&sim, (struct swat3_vec3){0, 101, 0},
        (struct swat3_vec3){0, 101.8f, 0}, sweep, 2.f, 0.f, -1e9f, 101.8f, NULL, NULL) == 0);
  }
  sim.loaded = 0;
  swat3_sim_shutdown(&sim);
}

static void test_obb_midtick_rotational_dip(void)
{
  struct swat3_sim sim = {
    .loaded = 1,
    .scn = {
      .polys = (struct swat3_scn_poly[]){{.num_verts = 4}},
      .planes = (struct swat3_plane[]){{.ny = 1, .dist = 5}},
      .verts = (struct swat3_vec3[]){
        {-4096, 5, -4096}, {-4096, 5, 4096}, {4096, 5, 4096}, {4096, 5, -4096}
      },
      .indices = (uint32_t[]){0, 1, 2, 3},
      .npolys = 1, .nplanes = 1, .nverts = 4, .ncorners = 4
    }
  };
  const float tick_dt = 1.f / 30.f;
  const float spin = -12.f;
  /* Start just past the angle of maximum height, then rotate back through
     it within the spin limit of a single physics tick. */
  const float half_angle = 86.88f * (3.14159265f / 360.f);
  const float z0 = sinf(half_angle), w0 = cosf(half_angle);
  const float spin_step = 0.5f * tick_dt * spin;
  const float qlen = hypotf(1.f, spin_step);
  const struct swat3_obb_sweep sweep = {
    {0, 0, z0, w0}, {0, 0, (z0 + spin_step * w0) / qlen, (w0 - spin_step * z0) / qlen},
    {2400, 240, 2}
  };
  const struct swat3_karma_prop initial_pose = {.half_extents = sweep.he, .qz = z0, .qw = w0};
  const float prev_half_h = obb_prop_half_height(&initial_pose);
  const float rise = 0.2f;
  const struct swat3_vec3 a = {0, 5.f + prev_half_h + 0.75f, 0};
  const struct swat3_vec3 b = {0, a.y + rise, 0};
  const float samples[] = {0.f, 0.125f, 0.25f, 0.5f, 0.75f, 1.f};
  for (size_t i = 0; i < sizeof samples / sizeof samples[0]; ++i) {
    const float t = samples[i];
    struct swat3_karma_prop pose = initial_pose;
    pose.qz += t * (sweep.q1[2] - z0);
    pose.qw += t * (sweep.q1[3] - w0);
    const float len = hypotf(pose.qz, pose.qw);
    pose.qz /= len;
    pose.qw /= len;
    const float gap = a.y + (b.y - a.y) * t - obb_prop_half_height(&pose) - 5.f;
    if (t == 0.125f)
      assert(gap < -1.f);
    else
      assert(gap > 0.1f);
  }

  const float box_r = hypotf(hypotf(sweep.he.x, sweep.he.y), sweep.he.z);
  const float arc_pad = 2.f * box_r * sinf(0.25f * fabsf(spin) * tick_dt);
  for (int cached = 0; cached < 2; ++cached) {
    cache_obb_test_scene(&sim, cached);
    float y, t;
    assert(swat3_sim_obb_find_floor_y(&sim, a, b, sweep, prev_half_h, arc_pad,
                                     -1e9f, b.y, &y, &t) == 1);
    assert(y == 5.f && t > 0.f && t < 0.25f);

    struct swat3_physics_fx fx;
    swat3_physics_fx_init(&fx);
    fx.props = calloc(1, sizeof *fx.props);
    assert(fx.props != NULL);
    fx.nprops = fx.cap_props = 1;
    struct swat3_karma_prop *prop = &fx.props[0];
    *prop = initial_pose;
    prop->kind = SWAT3_KARMA_BOX;
    prop->active = 1;
    prop->mass = 1.f;
    prop->pos = a;
    prop->floor_y = -100.f;
    prop->vel.y = rise / (0.985f * tick_dt) + 380.f * tick_dt;
    prop->ang_vel.z = spin;
    swat3_physics_fx_step(&fx, &sim);
    assert(prop->active && fabsf(prop->floor_y - 5.f) < 0.001f);
    assert(fabsf(prop->pos.y - obb_prop_half_height(prop) - 5.f) < 0.001f);
    assert(fabsf(prop->vel.y - 0.5f * rise / tick_dt) < 0.001f);
    swat3_physics_fx_destroy(&fx);
  }
  sim.loaded = 0;
  swat3_sim_shutdown(&sim);
}

static void test_obb_flush_upper_deck(void)
{
  struct swat3_sim sim;
  memset(&sim, 0, sizeof sim);
  sim.loaded = 1;
  sim.scn = (struct swat3_scn){
    .polys = (struct swat3_scn_poly[]){
      {.num_verts = 4}, {.num_verts = 4, .first_corner = 4, .plane_idx = 1}
    },
    .planes = (struct swat3_plane[]){{.ny = 1, .dist = 20}, {.ny = 1}},
    .verts = (struct swat3_vec3[]){
      {0, 20, -20}, {0, 20, 20}, {100, 20, 20}, {100, 20, -20},
      {0, 0, -20}, {0, 0, 20}, {200, 0, 20}, {200, 0, -20}
    },
    .indices = (uint32_t[]){0, 1, 2, 3, 4, 5, 6, 7},
    .npolys = 2, .nplanes = 2, .nverts = 8, .ncorners = 8
  };
  const struct swat3_obb_sweep sweep = {{0, 0, 0, 1}, {0, 0, 0, 1}, {5, 5, 5}};
  for (int cached = 0; cached < 2; ++cached) {
    cache_obb_test_scene(&sim, cached);
    float y, t;
    assert(swat3_sim_obb_find_floor_y(&sim, (struct swat3_vec3){20, 25, 0},
        (struct swat3_vec3){40, 24.5f, 0}, sweep, 5.f, 0.f, -1e9f, 22.f, &y, &t) == 1);
    assert(y == 20.f && t == 1.f);
    const struct swat3_vec3 edge = {90, 25, 0};
    assert(swat3_sim_obb_find_floor_y(&sim, edge, (struct swat3_vec3){120, 24.5f, 0},
        sweep, 5.f, 0.f, -1e9f, 22.f, NULL, NULL) == 0);
    assert(swat3_sim_obb_find_floor_y(&sim, edge, (struct swat3_vec3){120, 4, 0},
        sweep, 5.f, 0.f, -1e9f, 22.f, &y, &t) == 1);
    assert(y == 0.f && fabsf(t - 20.f / 21.f) < 0.001f);
  }
  sim.loaded = 0;
  swat3_sim_shutdown(&sim);
}

static void test_obb_rotational_edge_cases(void)
{
  struct swat3_sim sim = {
    .loaded = 1,
    .scn = {
      .polys = (struct swat3_scn_poly[]){
        {.num_verts = 4}, {.num_verts = 4, .first_corner = 4, .plane_idx = 1}
      },
      .planes = (struct swat3_plane[]){{.ny = 1}, {.ny = 1, .dist = 15}},
      .verts = (struct swat3_vec3[]){
        {-100, 0, -100}, {-100, 0, 100}, {100, 0, 100}, {100, 0, -100},
        {-100, 15, -100}, {-100, 15, 100}, {100, 15, 100}, {100, 15, -100}
      },
      .indices = (uint32_t[]){0, 1, 2, 3, 4, 5, 6, 7},
      .npolys = 2, .nplanes = 2, .nverts = 8, .ncorners = 8
    }
  };
  const float start = 89.f * (3.14159265f / 360.f);
  const float end = 70.f * (3.14159265f / 360.f);
  const struct swat3_obb_sweep sweep = {
    {0, 0, sinf(start), cosf(start)}, {0, 0, sinf(end), cosf(end)}, {30, 2, 2}
  };
  const struct swat3_karma_prop start_pose = {
    .half_extents = sweep.he, .qz = sweep.q0[2], .qw = sweep.q0[3]
  };
  const struct swat3_karma_prop end_pose = {
    .half_extents = sweep.he, .qz = sweep.q1[2], .qw = sweep.q1[3]
  };
  const struct swat3_vec3 a = {0, obb_prop_half_height(&start_pose), 0};
  const struct swat3_vec3 b = {0, obb_prop_half_height(&end_pose) + 1.f, 0};
  const float arc_pad = 2.f * hypotf(30.f, hypotf(2.f, 2.f)) * sinf(0.5f * (start - end));
  const float tick_dt = 1.f / 30.f;
  for (int cached = 0; cached < 2; ++cached) {
    cache_obb_test_scene(&sim, cached);
    float y, t;
    assert(swat3_sim_obb_find_floor_y(&sim, a, b, sweep, a.y, arc_pad,
                                     -1e9f, 0.f, &y, &t) == 1);
    assert(y == 0.f && t >= 1e-3f && t < 0.2f);

    struct swat3_physics_fx fx;
    swat3_physics_fx_init(&fx);
    fx.props = calloc(1, sizeof *fx.props);
    assert(fx.props != NULL);
    fx.nprops = fx.cap_props = 1;
    struct swat3_karma_prop *prop = &fx.props[0];
    /* A tick at the spin limit takes the bar from -atan(0.2) to +atan(0.2). */
    const float half_angle = -0.5f * atanf(0.5f * tick_dt * 12.f);
    *prop = (struct swat3_karma_prop){
      .kind = SWAT3_KARMA_BOX, .active = 1, .mass = 1.f,
      .pos = {0, 19.5f, 0}, .vel = {0, 380.f * tick_dt, 0},
      .half_extents = {25, 2, 2}, .floor_y = -100.f,
      .qz = sinf(half_angle), .qw = cosf(half_angle), .ang_vel = {0, 0, 12}
    };
    assert(prop->pos.y - obb_prop_half_height(prop) + 2.f < 15.f);
    swat3_physics_fx_step(&fx, &sim);
    assert(prop->active && fabsf(prop->floor_y - 15.f) < 0.001f);
    assert(fabsf(prop->pos.y - obb_prop_half_height(prop) - 15.f) < 0.001f);
    assert(prop->qz > 0.f && prop->qz < -sinf(half_angle));
    swat3_physics_fx_destroy(&fx);
  }
  sim.loaded = 0;
  swat3_sim_shutdown(&sim);
}

static void test_obb_hinged_door_latch_slide(void)
{
  struct swat3_sim sim;
  memset(&sim, 0, sizeof sim);
  sim.loaded = 1;
  sim.ndoors = 1;
  sim.doors[0] = (struct swat3_door){.latch = {40, 0, 0}, .submodel_idx = -1};
  const struct swat3_obb obb = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {4, 4, 4}};
  const struct swat3_vec3 a = {42, 40, 0};
  assert(swat3_sim_obb_blocked_by_world(&sim, a, (struct swat3_vec3){45, 40, 0}, obb) == 0);
  assert(swat3_sim_obb_blocked_by_world(&sim, a, (struct swat3_vec3){39, 40, 0}, obb) == 1);
  assert(swat3_sim_obb_blocked_by_world(&sim, a, a, obb) == 1);
}

int main(void)
{
  test_ragdoll();
  test_glass();
  test_karma_props();
  test_obb_concave_polygons();
  test_obb_staggered_platforms();
  test_obb_lateral_platform_entry();
  test_obb_tumbling_landing();
  test_obb_upward_below_platform();
  test_obb_midtick_rotational_dip();
  test_obb_flush_upper_deck();
  test_obb_rotational_edge_cases();
  test_obb_hinged_door_latch_slide();
  test_particles();
  test_particle_active_slots();
  test_particle_first_step_interpolation();
  test_render();
  return 0;
}
