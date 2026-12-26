/* SPDX-License-Identifier: GPL-3.0-or-later */
/* L0-4 gate: input mapping tables + mouse/KB/controller paths + the
 * MASTER-PLAN §4.1 aim-assist acceptance skeleton. Scripted input = synthetic
 * SDL events (no real devices, headless). The two binding acceptance
 * properties of §4.1:
 *   (1) assist OFF  => view deltas bit-identical to the mouse path for
 *       equivalent input deltas,
 *   (2) assist ON   => comfort only: the final pose is exactly reachable
 *       with assist OFF, and the hit result is a pure function of the pose
 *       (stubbed here; the L2 sim harness replaces the stub, not the
 *       property). */
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/loop.h"
#include "core/settings.h"
#include "input/input.h"

#define CHECK(c) do { if (!(c)) { \
  fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } \
  while (0)

/* L0 stub of the sim-harness hit check: a pure function of the final pose.
 * L2 replaces it with real ballistics/hit tests — the acceptance property
 * (hit depends on pose, never on the input path) stays unchanged. */
#define HIT_WINDOW 0.02f
static int hit_test(float pose_yaw, float target_yaw)
{
  return pose_yaw >= target_yaw - HIT_WINDOW &&
         pose_yaw <= target_yaw + HIT_WINDOW;
}

static void feed(const SDL_Event *e)
{
  swat3_input_sdl_event(NULL, e);
}

static SDL_Event mk(Uint32 type)
{
  SDL_Event e;
  memset(&e, 0, sizeof e);
  e.type = type;
  return e;
}

static void mouse_motion(int dx, int dy)
{
  SDL_Event e = mk(SDL_MOUSEMOTION);
  e.motion.xrel = dx;
  e.motion.yrel = dy;
  feed(&e);
}

static void mouse_button(int button, int down)
{
  SDL_Event e = mk(down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP);
  e.button.button = (Uint8)button;
  feed(&e);
}

static void key(int scancode, int down)
{
  SDL_Event e = mk(down ? SDL_KEYDOWN : SDL_KEYUP);
  e.key.keysym.scancode = (SDL_Scancode)scancode;
  feed(&e);
}

static void pad_button(int button, int down)
{
  SDL_Event e = mk(down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP);
  e.cbutton.which = SWAT3_INPUT_SYNTHETIC_CONTROLLER;
  e.cbutton.button = (Uint8)button;
  feed(&e);
}

static void pad_axis(int axis, int value)
{
  SDL_Event e = mk(SDL_CONTROLLERAXISMOTION);
  e.caxis.which = SWAT3_INPUT_SYNTHETIC_CONTROLLER;
  e.caxis.axis = (Uint8)axis;
  e.caxis.value = (Sint16)value;
  feed(&e);
}

static struct swat3_input_state tick(void)
{
  struct swat3_input_state st;
  if (swat3_input_tick(&st) != 0) {
    fprintf(stderr, "FAIL %s:%d: swat3_input_tick\n", __FILE__, __LINE__);
    exit(1);
  }
  return st;
}

static void reset_input(enum swat3_aim_assist assist, float sx, float sy,
                        float dzl, float dzr)
{
  struct swat3_settings s;
  swat3_settings_defaults(&s);
  s.aim_assist = assist;
  s.sensitivity_x = sx;
  s.sensitivity_y = sy;
  s.deadzone_left = dzl;
  s.deadzone_right = dzr;
  swat3_input_init(&s);
}

/* Mapping tables: every gameplay action named, every digital action bound
 * on all three columns' devices, §4.1 stick/trigger roles complete. */
static int test_tables(void)
{
  reset_input(SWAT3_AIM_ASSIST_AUTO, 1, 1, 0.15f, 0.15f);

  for (int a = 0; a < SWAT3_ACTION_COUNT; a++)
    CHECK(swat3_action_name((enum swat3_action)a) != NULL);
  CHECK(strcmp(swat3_action_name(SWAT3_ACTION_NONE), "none") == 0);

  size_t nb, na;
  const struct swat3_action_bind *b = swat3_input_binds(&nb);
  const struct swat3_axis_bind *ax = swat3_input_axis_binds(&na);
  CHECK(na == 6);
  uint32_t mask = 0;
  for (size_t i = 0; i < nb; i++) {
    const uint32_t bit = SWAT3_ACTION_BIT(b[i].action);
    CHECK(bit && !(bit & (bit - 1u)) && !(mask & bit));
    mask |= bit;
  }
  CHECK(mask == 0xffffu);
  CHECK(!SWAT3_ACTION_BIT(SWAT3_ACTION_NONE));
  CHECK(!SWAT3_ACTION_BIT(SWAT3_ACTION_MOVE));
  CHECK(!SWAT3_ACTION_BIT(SWAT3_ACTION_LOOK));

  int have_axis[SWAT3_AXIS_AIM_STEP + 1] = { 0 };
  for (size_t i = 0; i < na; i++)
    have_axis[ax[i].use] = 1;
  CHECK(have_axis[SWAT3_AXIS_MOVE_X] && have_axis[SWAT3_AXIS_MOVE_Y]);
  CHECK(have_axis[SWAT3_AXIS_LOOK_X] && have_axis[SWAT3_AXIS_LOOK_Y]);
  CHECK(have_axis[SWAT3_AXIS_FIRE] && have_axis[SWAT3_AXIS_AIM_STEP]);

  /* Baseline actions are pad-reachable; zoom and ammo use the CON keys. */
  const int digital = SWAT3_ACTION_RUN - SWAT3_ACTION_FIRE + 1 + 3;
  CHECK(nb == (size_t)digital);
  for (enum swat3_action a = SWAT3_ACTION_FIRE; a <= SWAT3_ACTION_RUN; a++) {
    int found = 0, pad_ok = 0;
    for (size_t i = 0; i < nb; i++) {
      if (b[i].action != a)
        continue;
      found = 1;
      CHECK(b[i].key || b[i].mouse_button || b[i].pad_button != -1);
      if (b[i].pad_button != -1)
        pad_ok = 1;
    }
    CHECK(found);
    if (a == SWAT3_ACTION_FIRE)
      pad_ok = pad_ok || have_axis[SWAT3_AXIS_FIRE];
    if (a == SWAT3_ACTION_AIM_STEP)
      pad_ok = pad_ok || have_axis[SWAT3_AXIS_AIM_STEP];
    CHECK(pad_ok); /* "all actions reachable" on the controller (§4.1) */
  }
  CHECK(b[nb - 3].action == SWAT3_ACTION_ZOOM && b[nb - 3].key == SDL_SCANCODE_N);
  CHECK(b[nb - 2].action == SWAT3_ACTION_AMMO1 && b[nb - 2].key == SDL_SCANCODE_F11);
  CHECK(b[nb - 1].action == SWAT3_ACTION_AMMO2 && b[nb - 1].key == SDL_SCANCODE_F12);
  swat3_input_shutdown();
  return 0;
}

/* Mouse+KB and controller paths: held actions, move vector, look deltas. */
static int test_paths(void)
{
  reset_input(SWAT3_AIM_ASSIST_OFF, 1, 1, 0.15f, 0.15f);

  /* keyboard: digital action + WASD move */
  key(SDL_SCANCODE_R, 1);
  struct swat3_input_state s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD));
  key(SDL_SCANCODE_R, 0);
  key(SDL_SCANCODE_W, 1);
  s = tick();
  CHECK(s.actions == 0);
  CHECK(s.move_x == 0.0f && s.move_y == 1.0f);

  /* mouse: button action + raw counts through the shared scale */
  mouse_button(SDL_BUTTON_LEFT, 1);
  mouse_button(SDL_BUTTON_RIGHT, 1);
  mouse_motion(3, 4);
  s = tick();
  CHECK(s.actions == (SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE) |
                      SWAT3_ACTION_BIT(SWAT3_ACTION_AIM_STEP)));
  CHECK(s.look_dx == 3.0f && s.look_dy == 4.0f);
  mouse_button(SDL_BUTTON_LEFT, 0);
  mouse_button(SDL_BUTTON_RIGHT, 0);
  s = tick();
  CHECK(s.actions == 0 && s.look_dx == 0.0f && s.look_dy == 0.0f);

  /* controller: button, sticks, trigger threshold */
  pad_button(SDL_CONTROLLER_BUTTON_X, 1);
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000);
  s = tick();
  CHECK(s.actions == (SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD) |
                      SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE)));
  CHECK(swat3_input_active_device() == SWAT3_DEVICE_CONTROLLER);
  pad_button(SDL_CONTROLLER_BUTTON_X, 0);
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1000); /* below threshold */
  pad_axis(SDL_CONTROLLER_AXIS_LEFTX, 16384);       /* half deflection */
  pad_axis(SDL_CONTROLLER_AXIS_RIGHTY, -32767);     /* full up */
  s = tick();
  CHECK(s.actions == 0);
  CHECK(s.move_x > 0.35f && s.move_x < 0.45f);      /* deadzone-rescaled */
  CHECK(s.move_y == 0.0f);
  CHECK(s.look_dy < -7.9f);                         /* full stick: ~-8 counts */

  /* aim_assist=auto resolves per active device */
  reset_input(SWAT3_AIM_ASSIST_AUTO, 1, 1, 0.15f, 0.15f);
  CHECK(swat3_input_assist_enabled() == 0);
  pad_button(SDL_CONTROLLER_BUTTON_A, 1);
  tick();
  CHECK(swat3_input_assist_enabled() == 1);
  pad_button(SDL_CONTROLLER_BUTTON_A, 0);
  tick();

  /* rebind: data-driven table swap, init resets it */
  CHECK(swat3_input_rebind(SWAT3_ACTION_FIRE, SDL_SCANCODE_T, 0, -1) == 0);
  CHECK(swat3_input_rebind(SWAT3_ACTION_MOVE, 0, 0, -1) == -1);
  key(SDL_SCANCODE_T, 1);
  s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE));
  swat3_input_shutdown();
  return 0;
}

/* §4.1 acceptance #1: with assist OFF the controller path's view deltas are
 * bit-identical to the mouse path for equivalent deltas (full deflection
 * values cross the Sint16 quantization exactly; arbitrary values are
 * covered by the pure-stage pipeline check in test_assist_comfort). */
static int test_parity_assist_off(void)
{
  static const float sens[2] = { 1.0f, 1.5f };
  static const int dir[4][2] = { { 32767, 0 }, { -32767, 0 },
                                 { 0, 32767 }, { 0, -32767 } };

  for (int k = 0; k < 2; k++) {
    for (int d = 0; d < 4; d++) {
      /* controller path */
      reset_input(SWAT3_AIM_ASSIST_OFF, sens[k], sens[k], 0.15f, 0.15f);
      pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, dir[d][0]);
      pad_axis(SDL_CONTROLLER_AXIS_RIGHTY, dir[d][1]);
      struct swat3_input_state pad = tick();

      /* mouse path: full deflection == RATE counts, same shared scale */
      reset_input(SWAT3_AIM_ASSIST_OFF, sens[k], sens[k], 0.15f, 0.15f);
      mouse_motion((int)((float)dir[d][0] / 32767.0f * SWAT3_STICK_RATE),
                   (int)((float)dir[d][1] / 32767.0f * SWAT3_STICK_RATE));
      struct swat3_input_state mse = tick();

      CHECK(pad.actions == mse.actions);
      CHECK(pad.move_x == mse.move_x && pad.move_y == mse.move_y);
      CHECK(pad.look_dx == mse.look_dx && pad.look_dy == mse.look_dy);
      CHECK(pad.look_dx == (float)((int)((float)dir[d][0] / 32767.0f * SWAT3_STICK_RATE)) * sens[k]);
      swat3_input_shutdown();
    }
  }

  /* the mouse path itself is never deadzoned or assisted: sub-deadzone
   * counts still produce exact native deltas */
  reset_input(SWAT3_AIM_ASSIST_ON, 1, 1, 0.5f, 0.5f);
  mouse_motion(1, -1);
  struct swat3_input_state s = tick();
  CHECK(s.look_dx == 1.0f && s.look_dy == -1.0f);
  swat3_input_shutdown();
  return 0;
}

/* §4.1 acceptance #2: assist ON changes comfort, never outcomes. The
 * assisted tap lands on pose A; A is exactly reachable with assist OFF
 * (passthrough identity), and the hit result depends only on the pose. */
static int test_assist_comfort(void)
{
  const float target[2] = { 0.05f, 0.0f };

  /* raw (unassisted) reference via the documented pure pipeline, same op
   * order as input.c's stick path */
  reset_input(SWAT3_AIM_ASSIST_ON, 1, 1, 0.15f, 0.15f);
  const float n = 16384.0f / 32767.0f; /* what apply_pad_axis normalizes to */
  float sx, sy, rdx, rdy, adx, ady, pdx, pdy;
  swat3_input_deadzone(n, 0.0f, 0.15f, &sx, &sy);
  swat3_input_map_look(sx * SWAT3_STICK_RATE, sy * SWAT3_STICK_RATE,
                       1.0f, 1.0f, &rdx, &rdy);
  swat3_input_assist_apply(1, target, rdx, rdy, &adx, &ady);

  /* event-level assisted tap == pure pipeline, bit-exact */
  swat3_input_set_assist_target(target);
  pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 16384);
  struct swat3_input_state s = tick();
  CHECK(s.look_dx == adx && s.look_dy == ady);

  /* assist did something: slow-down + magnetism pulled towards the target */
  CHECK(adx != rdx);
  CHECK(adx < rdx && adx > rdx * 0.5f);

  /* reachability with assist OFF: the passthrough identity proves an
   * unassisted input of exactly A lands on exactly A */
  swat3_input_assist_apply(0, target, adx, ady, &pdx, &pdy);
  CHECK(pdx == adx && pdy == ady);

  /* outcomes depend only on the final pose (L2 swaps in the real hit
   * test; the pose-only contract is what §4.1 pins) */
  CHECK(hit_test(adx, adx) == 1);
  CHECK(hit_test(pdx, adx) == 1);
  CHECK(hit_test(adx + 0.5f, adx) == 0);
  swat3_input_shutdown();

  /* with no target in view, assist ON is a no-op on the deltas */
  reset_input(SWAT3_AIM_ASSIST_ON, 1, 1, 0.15f, 0.15f);
  pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 16384);
  s = tick();
  CHECK(s.look_dx == rdx && s.look_dy == rdy);
  swat3_input_shutdown();
  return 0;
}

/* Pure passthrough bit-exactness (the parity anchor). */
static int test_stick_look_preview(void)
{
  reset_input(SWAT3_AIM_ASSIST_ON, 1.3f, 0.9f, 0.15f, 0.15f);
  swat3_input_set_assist_target((const float[2]){ 0.08f, -0.02f });
  pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 12000);
  pad_axis(SDL_CONTROLLER_AXIS_RIGHTY, -8000);

  const float dt_sec = 0.5f / (float)SWAT3_TICK_RATE_HZ;
  float dx, dy;
  swat3_input_poll_stick_look(dt_sec, &dx, &dy);
  struct swat3_input_state st = tick();
  const float tick_fraction = dt_sec * (float)SWAT3_TICK_RATE_HZ;
  CHECK(st.look_dx > 0.0f && st.look_dy < 0.0f);
  CHECK(dx == st.look_dx * tick_fraction && dy == st.look_dy * tick_fraction);
  swat3_input_shutdown();
  return 0;
}

static int test_passthrough(void)
{
  static const float v[] = { 0.0f, 1.0f, -3.5f, 0.1f, 1234.5f, -0.00001f };
  float ox, oy;
  for (size_t i = 0; i < sizeof v / sizeof v[0]; i++) {
    swat3_input_assist_apply(0, v, v[i], v[i], &ox, &oy);
    CHECK(ox == v[i] && oy == v[i]);
    swat3_input_assist_apply(1, NULL, v[i], v[i], &ox, &oy);
    CHECK(ox == v[i] && oy == v[i]);
  }
  /* deadzone edge: inside stays exactly zero, rim direction preserved */
  float zx, zy;
  swat3_input_deadzone(0.1f, -0.1f, 0.15f, &zx, &zy);
  CHECK(zx == 0.0f && zy == 0.0f);
  swat3_input_deadzone(1.0f, 0.0f, 0.15f, &zx, &zy);
  CHECK(zx == 1.0f && zy == 0.0f);
  /* diagonals: axes span their range independently, so r can exceed 1 —
   * the rescaled vector must stay inside the unit circle */
  swat3_input_deadzone(1.0f, 1.0f, 0.15f, &zx, &zy);
  CHECK(zx >= -1.0f && zx <= 1.0f && zy >= -1.0f && zy <= 1.0f);
  CHECK(zx * zx + zy * zy <= 1.0f + 1e-6f);
  CHECK(zx > 0.7f && zy > 0.7f); /* direction preserved */
  return 0;
}

/* Determinism groundwork (D-009): the same scripted input sequence yields
 * bit-identical tick states — L0-5 hashes exactly this replay property. */
static int test_determinism(void)
{
  struct swat3_input_state run[2][4];
  for (int r = 0; r < 2; r++) {
    reset_input(SWAT3_AIM_ASSIST_ON, 1.3f, 0.9f, 0.2f, 0.2f);
    swat3_input_set_assist_target((const float[2]){ 0.08f, -0.02f });
    key(SDL_SCANCODE_W, 1);
    key(SDL_SCANCODE_Q, 1);
    mouse_motion(2, 3);
    run[r][0] = tick();
    pad_axis(SDL_CONTROLLER_AXIS_LEFTX, 9000);
    pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 12000);
    run[r][1] = tick();
    mouse_motion(-1, 2);
    pad_button(SDL_CONTROLLER_BUTTON_DPAD_UP, 1);
    pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000);
    run[r][2] = tick();
    key(SDL_SCANCODE_W, 0);
    pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 0);
    mouse_motion(5, -5);
    run[r][3] = tick();
    swat3_input_shutdown();
  }
  CHECK(memcmp(run[0], run[1], sizeof run[0]) == 0);
  return 0;
}

/* Review fixes: press+release pairs between two ticks are latched and
 * reach the sim exactly once; idle controller jitter inside the deadzones
 * never steals the active device from held keyboard movement. */
static int test_taps_and_noise(void)
{
  reset_input(SWAT3_AIM_ASSIST_OFF, 1, 1, 0.15f, 0.15f);

  key(SDL_SCANCODE_R, 1);
  key(SDL_SCANCODE_R, 0);
  struct swat3_input_state s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD));
  s = tick();
  CHECK(s.actions == 0); /* latched exactly once */
  mouse_button(SDL_BUTTON_LEFT, 1);
  mouse_button(SDL_BUTTON_LEFT, 0);
  s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE));
  pad_button(SDL_CONTROLLER_BUTTON_X, 1);
  pad_button(SDL_CONTROLLER_BUTTON_X, 0);
  s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD));
  s = tick();
  CHECK(s.actions == 0);

  /* trigger taps: crossing the threshold and releasing before the tick
   * is latched on the rising edge */
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000);
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1000);
  s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE));
  s = tick();
  CHECK(s.actions == 0);

  /* rebind while held: the old binding's held bit must not stick */
  key(SDL_SCANCODE_R, 1);
  s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD));
  CHECK(swat3_input_rebind(SWAT3_ACTION_RELOAD, SDL_SCANCODE_T, 0, -1) == 0);
  s = tick();
  CHECK(s.actions == 0); /* held state dropped with the old binding */
  key(SDL_SCANCODE_R, 0); /* release no longer matches: no-op */
  s = tick();
  CHECK(s.actions == 0);

  /* digital rebind must not cancel an unchanged trigger hold (trigger
   * bindings are the fixed §4.1 axis roles, not part of the bind table) */
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000);
  s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE));
  CHECK(swat3_input_rebind(SWAT3_ACTION_FIRE, SDL_SCANCODE_T, 0, -1) == 0);
  s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE)); /* still held */
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1000);        /* released */
  s = tick();
  CHECK(s.actions == 0);

  /* one action bound to both a pad button and the trigger axis: the two
   * physical sources hold independently, neither release clears the other */
  CHECK(swat3_input_rebind(SWAT3_ACTION_FIRE, 0, 0,
                           SDL_CONTROLLER_BUTTON_BACK) == 0);
  pad_button(SDL_CONTROLLER_BUTTON_BACK, 1);
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1000); /* trigger released */
  s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE)); /* button held */
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000);       /* trigger too */
  s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE));
  pad_button(SDL_CONTROLLER_BUTTON_BACK, 0); /* button released, trigger held */
  s = tick();
  CHECK(s.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE));
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1000);
  s = tick();
  CHECK(s.actions == 0);

  key(SDL_SCANCODE_W, 1);
  s = tick();
  CHECK(s.move_y == 1.0f);
  pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 1000);  /* |0.03| < dz 0.15 */
  pad_axis(SDL_CONTROLLER_AXIS_LEFTX, -2000);  /* |0.06| < dz 0.15 */
  s = tick();
  CHECK(swat3_input_active_device() == SWAT3_DEVICE_MOUSE_KB);
  CHECK(s.move_y == 1.0f && s.move_x == 0.0f);
  pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 20000); /* meaningful motion */
  s = tick();
  CHECK(swat3_input_active_device() == SWAT3_DEVICE_CONTROLLER);
  key(SDL_SCANCODE_W, 0);
  swat3_input_shutdown();

  /* D-004: touch is menus-only. SDL synthesizes mouse events from touch;
   * those must never reach gameplay actions or mouselook. */
  reset_input(SWAT3_AIM_ASSIST_OFF, 1, 1, 0.15f, 0.15f);
  SDL_Event t = mk(SDL_MOUSEBUTTONDOWN);
  t.button.button = SDL_BUTTON_LEFT;
  t.button.which = SDL_TOUCH_MOUSEID;
  feed(&t);
  t.type = SDL_MOUSEMOTION;
  t.motion.which = SDL_TOUCH_MOUSEID;
  t.motion.xrel = 7;
  t.motion.yrel = -7;
  feed(&t);
  s = tick();
  CHECK(s.actions == 0);
  CHECK(s.look_dx == 0.0f && s.look_dy == 0.0f);
  swat3_input_shutdown();
  return 0;
}

static int test_menu_transition(void)
{
  reset_input(SWAT3_AIM_ASSIST_AUTO, 1, 1, 0.15f, 0.15f);
  key(SDL_SCANCODE_W, 1);
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 22000);
  mouse_motion(9, 7);
  swat3_input_clear();
  /* Releases arriving after leaving a menu must not create reverse movement. */
  key(SDL_SCANCODE_W, 0);
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0);
  struct swat3_input_state s = tick();
  CHECK(s.actions == 0 && s.move_x == 0 && s.move_y == 0);
  CHECK(s.look_dx == 0 && s.look_dy == 0);
  pad_button(SDL_CONTROLLER_BUTTON_A, 1);
  CHECK(swat3_input_assist_enabled() == 1);
  struct swat3_settings cfg;
  swat3_settings_defaults(&cfg);
  cfg.aim_assist = SWAT3_AIM_ASSIST_OFF;
  swat3_input_set_settings(&cfg);
  CHECK(swat3_input_assist_enabled() == 0);
  key(SDL_SCANCODE_W, 1);
  CHECK(tick().move_y == 1.0f);
  swat3_input_shutdown();
  return 0;
}

static int test_keyboard_preferences(void)
{
  struct swat3_settings cfg;
  swat3_settings_defaults(&cfg);
  swat3_input_init(&cfg);
  key(SDL_SCANCODE_W, 1);
  key(SDL_SCANCODE_F, 1);
  struct swat3_input_state st = tick();
  CHECK(st.move_y == 1.f && (st.actions & SWAT3_ACTION_BIT(SWAT3_ACTION_USE)));

  cfg.key_override[SWAT3_KEY_MOVE_FORWARD] = SDL_SCANCODE_I;
  cfg.key_override[SWAT3_KEY_USE] = SDL_SCANCODE_J;
  swat3_input_set_settings(&cfg);
  key(SDL_SCANCODE_W, 0);
  key(SDL_SCANCODE_F, 0);
  key(SDL_SCANCODE_W, 1);
  key(SDL_SCANCODE_F, 1);
  st = tick();
  CHECK(st.move_y == 0.f && !(st.actions & SWAT3_ACTION_BIT(SWAT3_ACTION_USE)));

  key(SDL_SCANCODE_I, 1);
  key(SDL_SCANCODE_J, 1);
  st = tick();
  CHECK(st.move_y == 1.f && (st.actions & SWAT3_ACTION_BIT(SWAT3_ACTION_USE)));
  key(SDL_SCANCODE_J, 0);
  cfg.key_override[SWAT3_KEY_USE] = SWAT3_KEY_UNBOUND;
  swat3_input_set_settings(&cfg);
  key(SDL_SCANCODE_J, 1);
  CHECK(!(tick().actions & SWAT3_ACTION_BIT(SWAT3_ACTION_USE)));
  pad_button(SDL_CONTROLLER_BUTTON_A, 1);
  CHECK(tick().actions & SWAT3_ACTION_BIT(SWAT3_ACTION_USE));

  swat3_input_shutdown();
  swat3_input_init(&cfg);
  key(SDL_SCANCODE_I, 1);
  CHECK(tick().move_y == 1.f);
  swat3_input_shutdown();
  return 0;
}

static int test_controller_preferences(void)
{
  struct swat3_settings cfg;
  swat3_settings_defaults(&cfg);
  swat3_input_init(&cfg);
  pad_button(SDL_CONTROLLER_BUTTON_X, 1);
  CHECK(tick().actions == SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD));

  cfg.pad_override[SWAT3_PAD_USE] = SDL_CONTROLLER_BUTTON_X + 1;
  cfg.pad_override[SWAT3_PAD_RELOAD] = SDL_CONTROLLER_BUTTON_A + 1;
  cfg.pad_override[SWAT3_PAD_ORDER_WHEEL] = SWAT3_PAD_UNBOUND;
  swat3_input_set_settings(&cfg);
  CHECK(tick().actions == 0);
  pad_button(SDL_CONTROLLER_BUTTON_X, 0);
  CHECK(tick().actions == 0);
  pad_button(SDL_CONTROLLER_BUTTON_X, 1);
  CHECK(tick().actions == SWAT3_ACTION_BIT(SWAT3_ACTION_USE));
  pad_button(SDL_CONTROLLER_BUTTON_X, 0);
  pad_button(SDL_CONTROLLER_BUTTON_A, 1);
  CHECK(tick().actions == SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD));
  pad_button(SDL_CONTROLLER_BUTTON_A, 0);
  pad_button(SDL_CONTROLLER_BUTTON_B, 1);
  CHECK(tick().actions == 0);
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 22000);
  CHECK(tick().actions == SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE));
  swat3_input_shutdown();

  swat3_input_init(&cfg);
  pad_button(SDL_CONTROLLER_BUTTON_X, 1);
  CHECK(tick().actions == SWAT3_ACTION_BIT(SWAT3_ACTION_USE));
  swat3_input_shutdown();
  return 0;
}

static int test_window_focus(void)
{
  reset_input(SWAT3_AIM_ASSIST_OFF, 1, 1, .15f, .15f);
  key(SDL_SCANCODE_W, 1);
  key(SDL_SCANCODE_R, 1);
  key(SDL_SCANCODE_R, 0);
  mouse_button(SDL_BUTTON_LEFT, 1);
  mouse_motion(12, -9);
  pad_axis(SDL_CONTROLLER_AXIS_LEFTY, -16000);
  pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 16000);
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 22000);

  SDL_Event focus = mk(SDL_WINDOWEVENT);
  focus.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
  feed(&focus);
  struct swat3_input_state st = tick();
  CHECK(!st.actions && !st.move_x && !st.move_y && !st.look_dx && !st.look_dy);

  key(SDL_SCANCODE_R, 1);
  mouse_button(SDL_BUTTON_LEFT, 1);
  mouse_motion(100, 100);
  pad_axis(SDL_CONTROLLER_AXIS_LEFTY, -16000);
  pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 22000);
  pad_button(SDL_CONTROLLER_BUTTON_X, 1);
  st = tick();
  CHECK(!st.actions && !st.move_x && !st.move_y && !st.look_dx && !st.look_dy);

  focus.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
  feed(&focus);
  st = tick();
  CHECK(!st.actions && !st.move_x && !st.move_y && !st.look_dx && !st.look_dy);

  key(SDL_SCANCODE_W, 1);
  key(SDL_SCANCODE_R, 1);
  key(SDL_SCANCODE_R, 0);
  mouse_motion(8, -5);
  st = tick();
  CHECK(st.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD));
  CHECK(st.move_y == 1.f && st.look_dx > 0.f && st.look_dy < 0.f);
  swat3_input_shutdown();
  return 0;
}

#if SDL_VERSION_ATLEAST(2, 0, 14)
static void controller_device(Uint32 type, int which)
{
  SDL_Event e = mk(type);
  e.cdevice.which = which;
  feed(&e);
}

static void controller_axis(SDL_JoystickID which, int axis, int value)
{
  SDL_Event e = mk(SDL_CONTROLLERAXISMOTION);
  e.caxis.which = which;
  e.caxis.axis = (Uint8)axis;
  e.caxis.value = (Sint16)value;
  feed(&e);
}

static void controller_button(SDL_JoystickID which, int button)
{
  SDL_Event e = mk(SDL_CONTROLLERBUTTONDOWN);
  e.cbutton.which = which;
  e.cbutton.button = (Uint8)button;
  feed(&e);
}

static int attach_controller(void)
{
  const int index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,
                                              SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
  if (index >= 0)
    controller_device(SDL_CONTROLLERDEVICEADDED, index);
  return index;
}

static int test_controller_disconnect(void)
{
  reset_input(SWAT3_AIM_ASSIST_AUTO, 1, 1, .15f, .15f);
  if (SDL_NumJoysticks() != 0) {
    swat3_input_shutdown();
    return 0; /* Avoid opening another local controller during this fixture. */
  }

  int first = attach_controller();
  CHECK(first >= 0 && SDL_IsGameController(first));
  SDL_JoystickID first_id = SDL_JoystickGetDeviceInstanceID(first);
  CHECK(first_id >= 0);
  key(SDL_SCANCODE_W, 1);
  key(SDL_SCANCODE_R, 1);
  key(SDL_SCANCODE_R, 0);
  mouse_button(SDL_BUTTON_RIGHT, 1);
  mouse_button(SDL_BUTTON_RIGHT, 0);
  controller_axis(first_id, SDL_CONTROLLER_AXIS_LEFTX, 30000);
  controller_axis(first_id, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 22000);
  controller_button(first_id, SDL_CONTROLLER_BUTTON_X);
  CHECK(!SDL_JoystickDetachVirtual(first));
  controller_device(SDL_CONTROLLERDEVICEREMOVED, first_id);
  struct swat3_input_state st = tick();
  CHECK(st.actions == (SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD) | SWAT3_ACTION_BIT(SWAT3_ACTION_AIM_STEP)));
  CHECK(st.move_y == 1.f && st.move_x == 0.f && !swat3_input_assist_enabled());
  controller_button(first_id, SDL_CONTROLLER_BUTTON_X);
  controller_axis(first_id, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 22000);
  st = tick();
  CHECK(!st.actions && st.move_y == 1.f);
  key(SDL_SCANCODE_W, 0);

  first = attach_controller();
  const int second = attach_controller();
  CHECK(first >= 0 && second >= 0);
  first_id = SDL_JoystickGetDeviceInstanceID(first);
  const SDL_JoystickID second_id = SDL_JoystickGetDeviceInstanceID(second);
  CHECK(first_id >= 0 && second_id >= 0 && first_id != second_id);
  controller_button(second_id, SDL_CONTROLLER_BUTTON_X);
  controller_axis(second_id, SDL_CONTROLLER_AXIS_LEFTX, 30000);
  st = tick();
  CHECK(!st.actions && st.move_x == 0.f);

  controller_axis(first_id, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 23000);
  CHECK(tick().actions == SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE));
  CHECK(!SDL_JoystickDetachVirtual(first));
  controller_device(SDL_CONTROLLERDEVICEREMOVED, first_id);
  CHECK(!tick().actions);
  controller_button(first_id, SDL_CONTROLLER_BUTTON_X);
  CHECK(!tick().actions);
  controller_axis(second_id, SDL_CONTROLLER_AXIS_LEFTX, 28000);
  controller_button(second_id, SDL_CONTROLLER_BUTTON_X);
  st = tick();
  CHECK(st.actions == SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD) && st.move_x > .5f);
  CHECK(SDL_JoystickGetDeviceInstanceID(0) == second_id);
  CHECK(!SDL_JoystickDetachVirtual(0));
  controller_device(SDL_CONTROLLERDEVICEREMOVED, second_id);
  CHECK(!tick().actions);
  swat3_input_shutdown();
  return 0;
}
#endif

int main(void)
{
  if (test_menu_transition())
    return 1;
  if (test_keyboard_preferences() || test_controller_preferences())
    return 1;
  if (test_tables())
    return 1;
  if (test_paths())
    return 1;
  if (test_parity_assist_off())
    return 1;
  if (test_assist_comfort())
    return 1;
  if (test_stick_look_preview())
    return 1;
  if (test_passthrough())
    return 1;
  if (test_determinism())
    return 1;
#if SDL_VERSION_ATLEAST(2, 0, 14)
  if (test_controller_disconnect())
    return 1;
#endif
  if (test_window_focus())
    return 1;
  if (test_taps_and_noise())
    return 1;
  printf("input: all tests passed\n");
  return 0;
}
