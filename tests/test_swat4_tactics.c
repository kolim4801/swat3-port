// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdlib.h>

#include "core/settings.h"
#include "render/raster3d.h"
#include "sim/sim.h"
#include "ui/ui.h"

static void test_sniper(struct swat3_sim *sim)
{
  const struct swat3_vec3 origins[] = {
    {0.0f, 50.0f, 0.0f},
    {0.0f, 50.0f, -100.0f},
  };
  const float zoom_levels[] = {12.0f, 2.0f, 6.0f};

  for (int slot = 0; slot < 2; ++slot) {
    assert(swat4_sim_configure_sniper_slot(sim, slot, origins[slot], 0.0f, 0.0f) == 0);
    const struct swat4_sniper_slot *sniper = &sim->snipers[slot];
    assert(sniper->active && sniper->zoom == 6.0f);
    assert(sniper->pos.x == origins[slot].x && sniper->pos.y == origins[slot].y &&
           sniper->pos.z == origins[slot].z);
    swat4_sim_sniper_aim(sim, slot, 0.25f, 3.0f);
    assert(sniper->yaw_rad == 0.25f && sniper->pitch_rad == 1.2f);
    swat4_sim_sniper_aim(sim, slot, -0.25f, -3.0f);
    assert(sniper->yaw_rad == 0.0f && sniper->pitch_rad == -1.2f);
    swat4_sim_sniper_aim(sim, slot, 0.0f, 1.2f);
    assert(sniper->pitch_rad == 0.0f);

    for (size_t i = 0; i < sizeof zoom_levels / sizeof zoom_levels[0]; ++i) {
      swat4_sim_sniper_cycle_zoom(sim, slot);
      assert(sniper->zoom == zoom_levels[i]);
    }
  }

  sim->nnpcs = 1;
  sim->npcs[0] = (struct swat3_npc){
    .active = 1, .role = SWAT3_ROLE_SUSPECT, .state = SWAT3_NPC_ENGAGING,
    .pos = {128.0f, 0.0f, 0.0f}, .health = 100, .armed = 1,
  };
  assert(swat4_sim_sniper_fire_manual(sim, 0) == 0);
}

static void test_helmetcam(struct swat3_sim *sim)
{
  struct swat3_canvas canvas;
  struct swat3_tex_cache cache;
  struct swat3_settings settings;
  struct swat3_ui ui;
  assert(swat3_canvas_init(&canvas, 320, 240) == 0);
  swat3_tex_cache_init(&cache, NULL);
  swat3_settings_defaults(&settings);
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;

  for (size_t i = 1; i <= 4; ++i) {
    sim->npcs[i] = (struct swat3_npc){
      .active = 1, .role = SWAT3_ROLE_OFFICER, .friendly = 1,
      .pos = {-64.0f, 0.0f, 32.0f * (float)i}, .health = 100,
    };
  }
  sim->nnpcs = 5;

  assert(ui.helmetcam_mode == 0 && ui.helmetcam_officer == 0);
  for (int mode = 1; mode <= 4; ++mode) {
    swat3_ui_cycle_helmetcam_mode(&ui, sim);
    assert(ui.helmetcam_mode == mode);
    if (mode == 1) {
      for (int officer = 1; officer <= 4; ++officer) {
        swat3_ui_helmetcam_secondary(&ui, sim);
        assert(ui.helmetcam_officer == officer % 4);
      }
    } else if (mode == 3) {
      swat3_ui_helmetcam_secondary(&ui, sim);
      assert(sim->snipers[0].zoom == 12.0f && sim->snipers[1].zoom == 6.0f);
    }

    swat3_canvas_clear(&canvas, 0);
    swat3_ui_render(&ui, sim, &settings, &canvas, &cache);
    /* Sample the right viewport border outside the other HUD panels. */
    if (mode <= 2)
      assert(canvas.fb[90u * canvas.w + 309u] == 0xff6b6bffu);
    else
      assert(canvas.fb[120u * canvas.w + 255u] == 0x56f278ffu);
  }
  swat3_ui_cycle_helmetcam_mode(&ui, sim);
  assert(ui.helmetcam_mode == 0);

  swat3_canvas_free(&canvas);
  swat3_tex_cache_free(&cache);
}

int main(void)
{
  struct swat3_sim *sim = malloc(sizeof *sim);
  assert(sim && swat3_sim_init(sim, NULL) == 0);
  test_sniper(sim);
  test_helmetcam(sim);
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}
