/* SPDX-License-Identifier: GPL-3.0-or-later */
/* L0-5 gate (D-009, BACKLOG "L0-5 determinism CI test (same-input =>
 * same-hash replay)"): the same scripted input sequence fed through the
 * REAL input layer (synthetic SDL events -> swat3_input_tick) hashes to a
 * bit-identical state digest across independent runs, and any change to
 * the input (a value, or which tick an event lands in) changes the hash.
 * The tick-clock side of a replay (same frame-dt rhythm => same tick
 * stream) is hashed the same way. The engine-level twin of this gate is
 * `swat3port --replay N` (ctest replay_e2e). */
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/loop.h"
#include "core/replay.h"
#include "core/settings.h"
#include "input/input.h"

#define CHECK(c) do { if (!(c)) { \
  fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } \
  while (0)

/* ---- helpers (same scripting style as test_input.c) ---------------------- */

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

static void reset_input(void)
{
  struct swat3_settings s;
  swat3_settings_defaults(&s);
  s.aim_assist = SWAT3_AIM_ASSIST_ON;
  s.sensitivity_x = 1.3f;
  s.sensitivity_y = 0.9f;
  s.deadzone_left = 0.2f;
  s.deadzone_right = 0.2f;
  swat3_input_init(&s);
}

/* One replay "recording": a fixed script of synthetic input, bucketed into
 * ticks, hashed tick by tick. variant selects which recording to play:
 * 0 = the reference script, 1 = one mouse delta perturbed,
 * 2 = same events as 0 but shifted one tick boundary (different bucketing).
 * Returns per-tick digests (for failure localization) and sets *final. */
#define SCRIPT_TICKS 6

static void play_script(int variant, uint64_t *per_tick, uint64_t *final)
{
  struct swat3_replay r;
  swat3_replay_init(&r);

  reset_input();
  /* assist target is sim-provided state: fixed deterministic schedule */
  swat3_input_set_assist_target((const float[2]){ 0.08f, -0.02f });

  for (uint64_t t = 1; t <= SCRIPT_TICKS; t++) {
    switch (t) {
    case 1:
      key(SDL_SCANCODE_W, 1);
      key(SDL_SCANCODE_Q, 1);
      if (variant != 2) /* variant 2: this event one tick later */
        mouse_motion(variant == 1 ? 3 : 2, 3); /* variant 1: one count off */
      break;
    case 2:
      pad_axis(SDL_CONTROLLER_AXIS_LEFTX, 9000);
      pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 12000);
      if (variant == 2)
        mouse_motion(2, 3);
      break;
    case 3:
      mouse_motion(-1, 2);
      pad_button(SDL_CONTROLLER_BUTTON_DPAD_UP, 1);
      pad_axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 20000);
      break;
    case 4:
      key(SDL_SCANCODE_W, 0);
      pad_axis(SDL_CONTROLLER_AXIS_RIGHTX, 0);
      mouse_motion(5, -5);
      break;
    case 5:
      pad_button(SDL_CONTROLLER_BUTTON_DPAD_UP, 0);
      pad_axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 22000);
      mouse_motion(0, 1);
      break;
    default:
      key(SDL_SCANCODE_Q, 0);
      pad_axis(SDL_CONTROLLER_AXIS_LEFTX, -6000);
      mouse_motion(-3, 0);
      break;
    }

    struct swat3_input_state in;
    if (swat3_input_tick(&in) != 0)
      exit(1);
    swat3_replay_mix_tick(&r, t, in.actions, in.move_x, in.move_y,
                          in.look_dx, in.look_dy);
    per_tick[t - 1] = swat3_replay_digest(&r);
  }
  *final = swat3_replay_digest(&r);
  swat3_input_shutdown();
}

/* ---- FNV-1a/64 known-answer vectors (draft-eastlake-fnv) -----------------
 * Guards the primitive itself: an accidental algorithm change breaks
 * replay hashes in ways a same-binary comparison would never show. */
static int test_fnv_vectors(void)
{
  static const struct { const char *in; uint64_t want; } v[] = {
    { "", 0xcbf29ce484222325ULL },
    { "a", 0xaf63dc4c8601ec8cULL },
    { "foobar", 0x85944171f73967e8ULL },
  };
  for (size_t i = 0; i < sizeof v / sizeof v[0]; i++) {
    struct swat3_replay r;
    swat3_replay_init(&r);
    swat3_replay_mix_mem(&r, v[i].in, strlen(v[i].in));
    CHECK(swat3_replay_digest(&r) == v[i].want);
  }
  return 0;
}

/* Canonical encoding: same bits in => same bytes regardless of the typed
 * helper; different domain tags never collide. */
static int test_canonical_bytes(void)
{
  struct swat3_replay a, b;
  swat3_replay_init(&a);
  swat3_replay_init(&b);
  swat3_replay_mix_i32(&a, 'i', -2);
  swat3_replay_mix_u32(&b, 'i', 0xfffffffeu);
  CHECK(swat3_replay_digest(&a) == swat3_replay_digest(&b));

  float f = 1.0f;
  uint32_t fbits;
  memcpy(&fbits, &f, sizeof fbits);
  swat3_replay_init(&a);
  swat3_replay_init(&b);
  swat3_replay_mix_f32(&a, 'f', 1.0f);
  swat3_replay_mix_u32(&b, 'f', fbits);
  CHECK(swat3_replay_digest(&a) == swat3_replay_digest(&b));

  swat3_replay_init(&a);
  swat3_replay_init(&b);
  swat3_replay_mix_u32(&a, 'x', 1);
  swat3_replay_mix_u32(&b, 'y', 1);
  CHECK(swat3_replay_digest(&a) != swat3_replay_digest(&b));
  return 0;
}

/* THE L0-5 property: two independent runs (fresh input layer each) over
 * the same script hash identically — per tick and in total. */
static int test_same_input_same_hash(void)
{
  uint64_t run[2][SCRIPT_TICKS], fin[2];
  for (int r = 0; r < 2; r++)
    play_script(0, run[r], &fin[r]);
  for (int t = 0; t < SCRIPT_TICKS; t++)
    CHECK(run[0][t] == run[1][t]);
  CHECK(fin[0] == fin[1]);
  return 0;
}

/* Negative controls: the hash is a faithful state fingerprint, not a
 * constant — one changed input count, or the same events landing in
 * different tick buckets, must change it. */
static int test_perturbations(void)
{
  uint64_t ref[SCRIPT_TICKS], ref_fin;
  uint64_t v[SCRIPT_TICKS], v_fin;
  play_script(0, ref, &ref_fin);
  play_script(1, v, &v_fin);
  CHECK(v_fin != ref_fin);
  play_script(2, v, &v_fin);
  CHECK(v_fin != ref_fin);
  return 0;
}

/* Tick-clock side of a replay (core/loop): the same frame-dt rhythm yields
 * the same tick stream, including the catchup-clamp paths; a clearly
 * different rhythm yields a different stream. The sim state hash never
 * sees frame dt — only the ticks it produces. */
static void play_clock(const double *dts, size_t n, uint64_t *final)
{
  struct swat3_replay r;
  struct swat3_tick_clock c;
  swat3_replay_init(&r);
  swat3_tick_reset(&c);
  for (size_t i = 0; i < n; i++) {
    unsigned ticks = swat3_tick_advance(&c, dts[i]);
    swat3_replay_mix_u32(&r, 'N', ticks);
    swat3_replay_mix_u64(&r, 'C', c.tick);
  }
  *final = swat3_replay_digest(&r);
}

static int test_clock_replay(void)
{
  /* irregular rhythm incl. stall (>MAX_FRAME_DT -> clamp) and burst
   * (>MAX_CATCHUP ticks of backlog in one frame) */
  static const double dts[] = {
    SWAT3_TICK_DT_SECONDS, 0.003, 0.25, 0.25, 0.001, 0.07,
    SWAT3_TICK_DT_SECONDS * 7, 0.02, 0.25, SWAT3_TICK_DT_SECONDS, 0.0
  };
  enum { N = sizeof dts / sizeof dts[0] };
  uint64_t a, b, other;
  play_clock(dts, N, &a);
  play_clock(dts, N, &b);
  CHECK(a == b);

  /* different rhythm: steady one-tick frames vs the irregular one */
  double steady[N];
  for (size_t i = 0; i < N; i++)
    steady[i] = SWAT3_TICK_DT_SECONDS;
  play_clock(steady, N, &other);
  CHECK(other != a);
  return 0;
}

int main(void)
{
  if (test_fnv_vectors())
    return 1;
  if (test_canonical_bytes())
    return 1;
  if (test_same_input_same_hash())
    return 1;
  if (test_perturbations())
    return 1;
  if (test_clock_replay())
    return 1;
  puts("replay: ok");
  return 0;
}
