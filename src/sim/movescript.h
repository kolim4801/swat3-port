/* SPDX-License-Identifier: GPL-3.0-or-later */
/* movescript: clean-room reader & deterministic runner for SWATDATA/Data/Global/movescript.dat. */
#ifndef SWAT3_SIM_MOVESCRIPT_H
#define SWAT3_SIM_MOVESCRIPT_H

#include <stddef.h>
#include <stdint.h>

#include "fmt/fmt.h"

struct swat3_sim;
struct swat3_vfs;

enum swat3_movescript_op {
  SWAT3_MS_CMD = 0,
  SWAT3_MS_SLEEP = 1,
  SWAT3_MS_STOP = 2
};

struct swat3_movescript_step {
  uint8_t op;
  float sleep_sec;
  float wait_sec;
  char target[32];
  char verb[32];
  char arg1[32];
  char arg2[32];
};

struct swat3_movescript {
  struct swat3_movescript_step *steps;
  size_t nsteps;
};

struct swat3_movescript_runner {
  size_t pc;
  uint32_t wait_ticks;
  uint32_t move_ticks_left;
  int16_t move_actor_idx; /* -2 = none, -1 = lead player, >=0 = sim->npcs[idx] */
  struct swat3_vec3 move_goal;
  uint8_t active;
  uint8_t stopped;
  uint32_t executed_cmds;
  uint32_t resolved_targets;
  uint32_t unresolved_targets;
};

int swat3_movescript_parse(const char *text, size_t len, struct swat3_movescript *out);
int swat3_movescript_load_vfs(struct swat3_vfs *vfs, const char *map_opt,
                              struct swat3_movescript *out);
void swat3_movescript_free(struct swat3_movescript *ms);

void swat3_movescript_start(struct swat3_movescript_runner *r);
/* Advance runner by one simulation tick (tick_hz == 0 defaults to 30).
 * Returns 1 while active/sleeping/moving, 0 when stopped or complete. */
int swat3_movescript_tick(struct swat3_movescript_runner *r,
                          const struct swat3_movescript *ms,
                          struct swat3_sim *sim, uint32_t tick_hz);

#endif
