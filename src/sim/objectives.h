/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_OBJECTIVES_H
#define SWAT3_OBJECTIVES_H

#include <stdint.h>

#include "fmt/fmt.h"
#include "fmt/mission.h"

struct swat3_vfs;
struct swat3_sim;

#define SWAT3_MAX_ARREST_OBJECTIVES 64
struct swat3_arrest_objective {
  uint64_t targets;
  unsigned required;
};

struct swat3_arrest_selector {
  char subject[32];
  unsigned required;
};

struct swat3_objective_strings {
  char officers_down[96];
  char officers_rescued[96];
  char rescue_downed_officer[96];
  char defused[96];
  char bomb_detonation[96];
  char prevent_failed[96];
  char require_complete[96];
};

enum swat3_scene_event_bit {
  SWAT3_EVT_DEFUSED_BOMB = 0,
  SWAT3_EVT_BOMB_EXPLODED = 1,
  SWAT3_EVT_HIT_PLANE = 2,
  SWAT3_EVT_KILLED_NONTHREAT = 3,
  SWAT3_EVT_EVACUATED = 4,
  SWAT3_EVT_CUSTOM_BASE = 8,
  SWAT3_MAX_SCENE_EVENTS = 12
};

struct swat3_objective_spec {
  uint64_t device_mask;
  uint64_t shot_device_mask;
  unsigned device_required;
  unsigned evidence_objective_required;
  uint16_t prevent_event_mask;
  uint16_t require_event_mask;
  uint16_t valor_event_mask;
  uint8_t valor_event_req[SWAT3_MAX_SCENE_EVENTS];
  char custom_events[4][32];
  struct swat3_arrest_selector arrests[SWAT3_MAX_ARREST_OBJECTIVES];
  unsigned narrests;
  struct swat3_arrest_selector rescues[SWAT3_MAX_ARREST_OBJECTIVES];
  unsigned nrescues;
  struct swat3_arrest_selector neutralizes[SWAT3_MAX_ARREST_OBJECTIVES];
  unsigned nneutralizes;
  struct swat3_objective_strings strings;
};

struct swat3_arrest_progress {
  unsigned fulfilled;
  int impossible;
};

int swat3_objectives_load(struct swat3_vfs *vfs, const struct swat3_scn *scn,
                           const char *map, int allow_loose,
                           const struct swat3_mission_text *scenario,
                           struct swat3_objective_spec *spec);
/* Bind the resolved rules to the initially living actors at deployment. */
void swat3_objectives_bind_arrests(struct swat3_sim *sim, const struct swat3_objective_spec *spec);
struct swat3_arrest_progress swat3_objectives_arrest_progress(const struct swat3_sim *sim);
struct swat3_arrest_progress swat3_objectives_rescue_progress(const struct swat3_sim *sim);
struct swat3_arrest_progress swat3_objectives_neutralize_progress(const struct swat3_sim *sim);
unsigned swat3_objectives_device_progress(const struct swat3_sim *sim);
int swat3_objectives_event_bit(const struct swat3_sim *sim, const char *event_name);
int swat3_objectives_is_mission_excluded(struct swat3_vfs *vfs, const char *event_mission,
                                         const char *event_name, const char *character_id,
                                         const char *candidate_mission);
void swat3_objectives_format_officer_counts(const struct swat3_sim *sim,
                                            int down, unsigned evacuated,
                                            char *out, size_t cap);
void swat3_objectives_format_rescue_officer(const struct swat3_sim *sim,
                                            const char *subject,
                                            char *out, size_t cap);

#endif
