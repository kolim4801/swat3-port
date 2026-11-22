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
};

struct swat3_objective_spec {
  uint64_t device_mask;
  unsigned device_required;
  struct swat3_arrest_selector arrests[SWAT3_MAX_ARREST_OBJECTIVES];
  unsigned narrests;
  struct swat3_arrest_selector rescues[SWAT3_MAX_ARREST_OBJECTIVES];
  unsigned nrescues;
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
unsigned swat3_objectives_device_progress(const struct swat3_sim *sim);
void swat3_objectives_format_officer_counts(const struct swat3_sim *sim,
                                            int down, unsigned evacuated,
                                            char *out, size_t cap);
void swat3_objectives_format_rescue_officer(const struct swat3_sim *sim,
                                            const char *subject,
                                            char *out, size_t cap);

#endif
