/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_COOP_SNAPSHOT_H
#define SWAT3_COOP_SNAPSHOT_H

#include "core/scene_effects.h"
#include "net/net.h"
#include "sim/sim.h"

struct swat3_coop_snapshot {
  struct swat3_sim_snapshot world;
  struct swat3_scene_checkpoint scene;
};

_Static_assert(sizeof(struct swat3_coop_snapshot) <= SWAT3_NET_MAX_SNAP,
               "co-op welcome snapshot exceeds the transport limit");
_Static_assert(offsetof(struct swat3_coop_snapshot, scene) == sizeof(struct swat3_sim_snapshot),
               "unexpected padding before scene checkpoint");
_Static_assert(sizeof(struct swat3_scene_checkpoint_entry) == 16 &&
               offsetof(struct swat3_scene_checkpoint, entries) == 24,
               "unexpected scene checkpoint layout");

#endif
