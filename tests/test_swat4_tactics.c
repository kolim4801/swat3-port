// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdlib.h>

#include "core/settings.h"
#include "render/raster3d.h"
#include "sim/sim.h"
#include "sim/tactical_hud.h"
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

static void test_lightstick(struct swat3_sim *sim)
{
  struct swat3_hud_button_def button = {.item = "Lightstick", .btn_type = 1};
  struct swat3_hud_button_state state;
  sim->player.kit.util_counts[SWAT3_UTIL_CHEMLITE] = 4;
  sim->player.kit.active_util = SWAT3_UTIL_CHEMLITE;
  swat3_hud_eval_button(sim, &sim->player, &button, &state);
  assert(state.available && state.active && state.count == 4);
}

static void test_armory_chemlites(struct swat3_sim *sim)
{
  struct swat3_ui ui;
  struct swat3_canvas canvas;
  assert(swat3_canvas_init(&canvas, 640, 480) == 0);
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_ARMORY;
  assert(ui.chosen_chemlites == -1);
  for (int i = 0; i < 9; ++i) {
    swat3_ui_render(&ui, sim, NULL, &canvas, NULL);
    int button = -1;
    for (int j = 0; j < ui.nbtns; ++j)
      if (ui.btns[j].id == 6) button = j;
    assert(button >= 0);
    const struct swat3_ui_btn *b = &ui.btns[button];
    assert(swat3_ui_pointer_tap(&ui, sim, NULL,
           (b->x + b->w * 0.5f) / canvas.w,
           (b->y + b->h * 0.5f) / canvas.h));
    assert(ui.chosen_chemlites == (8 + 2 * i) % 18);
  }
  swat3_canvas_free(&canvas);
}

static void test_melee_shove(struct swat3_sim *sim)
{
  assert(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->player.pos = (struct swat3_vec3){0.f, 0.f, 0.f};
  sim->player.yaw_rad = sim->player.pitch_rad = 0.f;
  sim->player.health = 100;
  sim->player.melee_cooldown = 0;
  sim->prev_actions = 0;
  sim->weapons.count = 1;
  sim->weapons.defs[0] = (struct swat3_weapon){.ammo = {{.capacity = 10}, {.capacity = 10}}};
  sim->player.kit.active_wpn = 0;
  sim->player.kit.ammo_slot = 0;
  sim->player.kit.mag_ammo[1][0] = 10;
  sim->nnpcs = 2;
  sim->npcs[0] = (struct swat3_npc){
    .active = 1, .role = SWAT3_ROLE_SUSPECT, .state = SWAT3_NPC_ENGAGING,
    .pos = {40.f, 0.f, 0.f}, .health = 100, .morale = 0.8f,
  };
  sim->npcs[1] = sim->npcs[0];
  sim->npcs[1].pos.x = -40.f;
  const struct swat3_input_state shove = {.actions = SWAT3_ACT_EXT_MELEE};
  const struct swat3_input_state idle = {0};
  swat3_sim_step(sim, &shove);
  assert(sim->player.kit.ammo_slot == 0);
  assert(sim->player.melee_cooldown == SWAT3_MELEE_COOLDOWN_TICKS);
  assert(sim->npcs[0].stun_sec > 0.f && sim->npcs[0].morale < 0.8f);
  assert(sim->npcs[1].stun_sec == 0.f);
  swat3_sim_step(sim, &shove);
  assert(sim->player.melee_cooldown < SWAT3_MELEE_COOLDOWN_TICKS);

  swat3_sim_step(sim, &idle);
  sim->player.melee_cooldown = 0;
  sim->npcs[0] = (struct swat3_npc){
    .active = 1, .role = SWAT3_ROLE_CIVILIAN, .state = SWAT3_NPC_CUFFED,
    .pos = {40.f, 0.f, 0.f}, .health = 100,
  };
  sim->npcs[1] = (struct swat3_npc){
    .active = 1, .role = SWAT3_ROLE_SUSPECT, .state = SWAT3_NPC_ENGAGING,
    .pos = {120.f, 0.f, 0.f}, .health = 100, .morale = 0.8f,
  };
  const int penalties = sim->score.roe_penalties;
  swat3_sim_step(sim, &shove);
  assert(sim->score.roe_penalties == penalties + 5);
  sim->npcs[0].active = 0;
  swat3_sim_step(sim, &idle);
  sim->player.melee_cooldown = 0;
  swat3_sim_step(sim, &shove);
  assert(sim->npcs[1].stun_sec == 0.f && sim->npcs[1].morale == 0.8f);
}


static void test_quick_mission(struct swat3_sim *sim)
{
  struct swat3_quick_mission qm = {1, 0, 255, 255};
  swat3_sim_set_quick_mission(sim, &qm);
  assert(sim->quick_mission.suspect_count == 1 && sim->quick_mission.civilian_count == 16 &&
         sim->quick_mission.difficulty == 3);
  qm.suspect_count = 255;
  qm.civilian_count = 0;
  swat3_sim_set_quick_mission(sim, &qm);
  assert(sim->quick_mission.suspect_count == 24 && sim->quick_mission.civilian_count == 0);
  swat3_sim_set_quick_mission(sim, NULL);
  assert(swat3_sim_load_mission(sim, "synthetic") == 0);
  size_t count = sim->nnpcs;
  qm.enabled = 0;
  swat3_sim_set_quick_mission(sim, &qm);
  assert(swat3_sim_load_mission(sim, "synthetic") == 0);
  assert(sim->nnpcs == count);
}

int main(void)
{
  struct swat3_sim *sim = malloc(sizeof *sim);
  assert(sim && swat3_sim_init(sim, NULL) == 0);
  test_sniper(sim);
  test_helmetcam(sim);
  test_lightstick(sim);
  test_armory_chemlites(sim);
  test_melee_shove(sim);
  test_quick_mission(sim);
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}
