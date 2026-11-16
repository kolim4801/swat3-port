/* SPDX-License-Identifier: GPL-3.0-or-later */
/* core/loop: fixed-tick accumulator (L0-2) — the deterministic heartbeat
 * (ARCHITECTURE.md "deterministic sim", D-009). Pure math, no wall clock:
 * the platform layer feeds frame deltas, the same delta sequence always
 * yields the same tick sequence (L0-5 replay hashes build on this). */
#ifndef SWAT3_LOOP_H
#define SWAT3_LOOP_H

#include <stdint.h>

/* Tickrate as a documented constant (MASTER-PLAN §5 "Determinism").
 * OPEN-010: the final rate must be derived from the original game timing
 * during RE; 30 Hz is the documented provisional value (era-typical sim
 * rate, VIM1S budget headroom). Changing it is an owner decision entry. */
#define SWAT3_TICK_RATE_HZ 30
#define SWAT3_TICK_DT_SECONDS (1.0 / (double)SWAT3_TICK_RATE_HZ)

/* Hang guards: a single frame never bursts past MAX_CATCHUP ticks and never
 * feeds more than MAX_FRAME_DT seconds into the accumulator. */
#define SWAT3_TICK_MAX_CATCHUP 5
#define SWAT3_TICK_MAX_FRAME_DT 0.25

struct swat3_tick_clock {
  double acc;        /* leftover time towards the next tick, < DT (or == DT after clamp) */
  uint64_t tick;     /* completed ticks since reset */
  double alpha;      /* acc / DT in [0,1]: interpolation factor for rendering */
};

void swat3_tick_reset(struct swat3_tick_clock *c);

/* Advance by one frame delta (already clamped to MAX_FRAME_DT; <=0 is a
 * no-op). Runs at most MAX_CATCHUP ticks, then drops leftover backlog down
 * to DT so a stall cannot echo through later frames. Returns the number of
 * ticks to simulate; tick numbers for the callbacks are
 * c->tick - n + 1 .. c->tick. Updates c->alpha. */
unsigned swat3_tick_advance(struct swat3_tick_clock *c, double frame_dt);

double swat3_tick_alpha(const struct swat3_tick_clock *c);

#endif
