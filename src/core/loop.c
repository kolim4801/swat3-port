/* SPDX-License-Identifier: GPL-3.0-or-later */
/* core/loop (L0-2): fixed-tick accumulator, deterministic by construction. */
#include "core/loop.h"

#include <string.h>

void swat3_tick_reset(struct swat3_tick_clock *c)
{
  memset(c, 0, sizeof *c);
}

unsigned swat3_tick_advance(struct swat3_tick_clock *c, double frame_dt)
{
  if (frame_dt <= 0.0) {
    c->alpha = c->acc / SWAT3_TICK_DT_SECONDS;
    return 0;
  }
  if (frame_dt > (double)SWAT3_TICK_MAX_FRAME_DT)
    frame_dt = (double)SWAT3_TICK_MAX_FRAME_DT;

  c->acc += frame_dt;
  unsigned n = 0;
  while (n < SWAT3_TICK_MAX_CATCHUP && c->acc >= SWAT3_TICK_DT_SECONDS) {
    c->acc -= SWAT3_TICK_DT_SECONDS;
    c->tick++;
    n++;
  }
  /* The frame delta clamp bounds the backlog. Drop whole pending ticks and
   * preserve the fractional time for interpolation and the next frame. */
  while (c->acc >= SWAT3_TICK_DT_SECONDS)
    c->acc -= SWAT3_TICK_DT_SECONDS;

  c->alpha = c->acc / SWAT3_TICK_DT_SECONDS;
  return n;
}

double swat3_tick_alpha(const struct swat3_tick_clock *c)
{
  return c->alpha;
}
