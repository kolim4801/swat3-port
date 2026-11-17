/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Mapping-layer math: radial deadzone, the shared look scale, and the §4.1
 * aim assist forms. Pure functions — no SDL, no RNG, no wall clock: same
 * inputs on the same binary give bit-identical outputs (D-009; pinned by
 * the acceptance tests in tests/test_input.c). This is the ONLY place
 * assist exists; its outputs are view deltas and nothing else, so bullet
 * origin, spread, recoil and hit tests cannot observe it. */
#include "input/input.h"

#include <math.h>

/* Provisional tuning data (D-003 reserves aim_assist_strength; final feel
 * is tuned against the original once the sim harness can A/B it). */
static const struct swat3_assist_params g_assist = {
  0.10f,  /* slowdown_radius: 10 % of half viewport around the crosshair */
  0.50f,  /* slowdown_factor: half speed inside the radius */
  0.25f   /* magnetism: quarter of the remaining offset per tick */
};

const struct swat3_assist_params *swat3_input_assist_params(void)
{
  return &g_assist;
}

void swat3_input_deadzone(float x, float y, float dz, float *ox, float *oy)
{
  float r = sqrtf(x * x + y * y);
  if (r <= dz || r <= 0.0f) {
    *ox = 0.0f;
    *oy = 0.0f;
    return;
  }
  /* SDL axes span their full range independently, so diagonals reach
   * r > 1: clamp to the unit circle first (direction kept) or the rescale
   * below would amplify the excess beyond full deflection. */
  if (r > 1.0f) {
    x /= r;
    y /= r;
    r = 1.0f;
  }
  /* Remap magnitude dz..1 -> 0..1, keep the direction (unit vectors stay
   * reachable at the rim; nothing pops at the deadzone edge). */
  float k = (r - dz) / (1.0f - dz) / r;
  *ox = x * k;
  *oy = y * k;
}

void swat3_input_map_look(float raw_dx, float raw_dy, float sens_x,
                          float sens_y, float *ox, float *oy)
{
  /* One scale for both paths (mouse counts, stick-rate counts). The §4.1
   * parity test relies on identical multiplication order here. */
  *ox = raw_dx * sens_x;
  *oy = raw_dy * sens_y;
}

void swat3_input_assist_apply(int enabled, const float *target_xy,
                              float in_dx, float in_dy,
                              float *out_dx, float *out_dy)
{
  /* Assist OFF / no target in view: pass through untouched — bit-identical
   * to the original mouse path (acceptance property #1). */
  if (!enabled || !target_xy) {
    *out_dx = in_dx;
    *out_dy = in_dy;
    return;
  }

  const struct swat3_assist_params *p = swat3_input_assist_params();
  float dx = in_dx, dy = in_dy;
  float tx = target_xy[0], ty = target_xy[1];

  /* (2) target slow-down inside the screen-space radius. */
  if (sqrtf(tx * tx + ty * ty) <= p->slowdown_radius) {
    dx *= p->slowdown_factor;
    dy *= p->slowdown_factor;
  }

  /* (3) soft magnetism: fractional pull towards the target, only while the
   * player is already aiming — assist never moves the view on its own. */
  if (in_dx != 0.0f || in_dy != 0.0f) {
    dx += p->magnetism * tx;
    dy += p->magnetism * ty;
  }

  *out_dx = dx;
  *out_dy = dy;
}
