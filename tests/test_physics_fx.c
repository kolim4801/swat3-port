/* SPDX-License-Identifier: GPL-3.0-or-later */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <string.h>

#include "render/raster3d.h"
#include "sim/physics_fx.h"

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
  swat3_physics_fx_reset(&fx);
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

  swat3_physics_fx_reset(&fx);
  swat3_physics_fx_collect_glass(&fx, &empty);
  assert(fx.nbreakables == 0);
  fx.breakables[fx.nbreakables++] = panel;
  assert(swat3_physics_fx_bullet_glass(&fx, start, end, 2) == 0);
  assert(fx.breakables[0].hp < panel.hp && !fx.breakables[0].shattered);
  assert(swat3_physics_fx_bullet_glass(&fx, start, end, 20) == 1);
  assert(count_particles(&fx, SWAT3_PARTICLE_GLASS) >= 10);
  swat3_physics_fx_apply_submodels(&fx, xfms, 1);
  assert(xfms[0].hidden == 1);

  swat3_physics_fx_reset(&fx);
  fx.breakables[fx.nbreakables++] = panel;
  swat3_physics_fx_blast_glass(&fx, start, 5);
  assert(fx.breakables[0].shattered);
  assert(count_particles(&fx, SWAT3_PARTICLE_GLASS) > 0);
}

static void test_particles(void)
{
  struct swat3_physics_fx fx;
  const struct swat3_vec3 origin = {0, 0, 0}, dir = {1, 0, 0};
  swat3_physics_fx_reset(&fx);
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

int main(void)
{
  test_ragdoll();
  test_glass();
  test_particles();
  test_render();
  return 0;
}
