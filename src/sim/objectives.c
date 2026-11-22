/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/objectives.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "sim/sim.h"
#include "vfs/vfs.h"

static int add_arrest_selector(struct swat3_objective_spec *spec, const char *subject,
                                unsigned count)
{
  if (!count || strlen(subject) >= sizeof spec->arrests[0].subject)
    return 0;
  unsigned i = 0;
  while (i < spec->narrests && strcasecmp(spec->arrests[i].subject, subject))
    i++;
  if (i == spec->narrests) {
    if (i == SWAT3_MAX_ARREST_OBJECTIVES)
      return -1;
    strcpy(spec->arrests[i].subject, subject);
    spec->narrests++;
  }
  if (count > spec->arrests[i].required)
    spec->arrests[i].required = count;
  return 0;
}

static int read_rows(const struct swat3_mission_text *doc, const char *block,
                      struct swat3_objective_spec *spec)
{
  for (size_t i = 0; i < doc->nblocks; i++) {
    const struct swat3_mission_block *b = &doc->blocks[i];
    if (b->section != SWAT3_SECTION_OBJECTIVES || strcasecmp(b->name, block))
      continue;
    for (size_t j = 0; j < b->nrows; j++) {
      const char *const *fields = &doc->fields[doc->rows[b->first_row + j].first_field];
      const unsigned long value = strtoul(fields[2], NULL, 10);
      const unsigned count = value > 64 ? 64 : (unsigned)value;
      if (!strcasecmp(fields[1], "Arrest")) {
        if (add_arrest_selector(spec, fields[0], count))
          return -1;
      } else if (!strcasecmp(fields[0], "Officer") && !strcasecmp(fields[1], "DefuseBombs") &&
                 count > spec->device_required) {
        spec->device_required = count;
      }
    }
    return 1;
  }
  return 0;
}

static int read_objectives(uint8_t *data, size_t len, enum swat3_mission_format format,
                            const char *block, struct swat3_objective_spec *spec)
{
  struct swat3_mission_text doc = {0};
  const int parsed = swat3_fmt_parse_mission_text((const char *)data, len, format, &doc, NULL);
  free(data);
  const int result = parsed == 0 ? read_rows(&doc, block, spec) : -1;
  swat3_fmt_free_mission_text(&doc);
  return result;
}

static int load_objectives(struct swat3_vfs *vfs, const char *map, int allow_loose,
                            const struct swat3_mission_text *scenario, struct swat3_objective_spec *spec)
{
  if (scenario)
    return read_rows(scenario, "Objectives", spec);
  uint8_t *data = NULL;
  size_t len = 0;
  static const char local[] = "data/missionobjectives.dat";
  if ((allow_loose ? swat3_vfs_slurp_mission_loose(vfs, map, local, &data, &len) :
                     swat3_vfs_slurp_mission(vfs, map, local, &data, &len)) == 0) {
    const int rc = read_objectives(data, len, SWAT3_MISSION_OBJECTIVES, "Objectives", spec);
    if (rc != 0)
      return rc;
  }
  if (swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/objectives.dat", &data, &len) != 0)
    return 0;
  char block[sizeof "Objectives_" + 64];
  snprintf(block, sizeof block, "Objectives_%s", map);
  return read_objectives(data, len, SWAT3_GLOBAL_OBJECTIVES, block, spec);
}

static int signals_disabled_device(const char *targets)
{
  if (!targets)
    return 0;
  static const char signal[] = "defusedbomb";
  for (const char *open = strchr(targets, '('); open; open = strchr(open + 1, '(')) {
    const char *cmd = open + 1;
    while (isspace((unsigned char)*cmd))
      cmd++;
    if (strncasecmp(cmd, "event", 5) || !isspace((unsigned char)cmd[5]))
      continue;
    const char *key = cmd + 5;
    while (isspace((unsigned char)*key))
      key++;
    if (strncasecmp(key, signal, sizeof signal - 1))
      continue;
    key += sizeof signal - 1;
    while (isspace((unsigned char)*key))
      key++;
    if (*key == ')')
      return 1;
  }
  return 0;
}

static unsigned count_bits(uint64_t mask)
{
  unsigned count = 0;
  for (; mask; mask &= mask - 1)
    count++;
  return count;
}

unsigned swat3_objectives_device_progress(const struct swat3_sim *sim)
{
  return count_bits(sim->disarmed_devices & sim->device_objective_mask);
}

int swat3_objectives_load(struct swat3_vfs *vfs, const struct swat3_scn *scn,
                           const char *map, int allow_loose,
                           const struct swat3_mission_text *scenario,
                           struct swat3_objective_spec *spec)
{
  memset(spec, 0, sizeof *spec);
  if (load_objectives(vfs, map, allow_loose, scenario, spec) < 0)
    return -1;
  if (!spec->device_required)
    return 0;

  uint32_t devices[64];
  const unsigned ndevices = swat3_items_list_toolkit_devices(scn, devices, 64);
  for (unsigned ordinal = 0; ordinal < ndevices; ordinal++) {
    const struct swat3_scn_entity *ent = &scn->entities[devices[ordinal]];
    const char *branch = swat3_items_is_toolkit_device(scn, ent) ? "Target2" : "Target";
    if (signals_disabled_device(swat3_scn_ent_get(ent, branch)))
      spec->device_mask |= UINT64_C(1) << ordinal;
  }
  /* Match global/mission objectives.dat runtime rules: clamp required device count
   * to usable defusable devices actually present in the loaded scene. */
  const unsigned available = count_bits(spec->device_mask);
  if (spec->device_required > available)
    spec->device_required = available;
  return 0;
}

static int can_be_restrained(const struct swat3_npc *actor)
{
  return actor->active && actor->role != SWAT3_ROLE_OFFICER && actor->health > 0 &&
         actor->state != SWAT3_NPC_INCAPACITATED;
}

static int matches_arrest_subject(const struct swat3_npc *actor, const char *subject)
{
  if (!strcasecmp(subject, "Suspect"))
    return actor->role == SWAT3_ROLE_SUSPECT && !actor->friendly;
  if (!strcasecmp(subject, "Hostage"))
    return actor->role == SWAT3_ROLE_HOSTAGE;
  if (!strcasecmp(subject, "Civilian"))
    return actor->role == SWAT3_ROLE_CIVILIAN;
  return !strcasecmp(actor->char_id, subject);
}

void swat3_objectives_bind_arrests(struct swat3_sim *sim, const struct swat3_objective_spec *spec)
{
  _Static_assert(SWAT3_MAX_NPCS <= 64, "arrest masks cover all mission actors");
  sim->narrest_objectives = 0;
  sim->has_arrest_selectors = spec->narrests != 0;
  for (unsigned i = 0; i < spec->narrests; i++) {
    const struct swat3_arrest_selector *selector = &spec->arrests[i];
    uint64_t targets = 0;
    for (size_t actor = 0; actor < sim->nnpcs; actor++) {
      const struct swat3_npc *n = &sim->npcs[actor];
      if (can_be_restrained(n) && matches_arrest_subject(n, selector->subject))
        targets |= UINT64_C(1) << actor;
    }
    /* Match objectives.dat runtime rules: skip selectors whose subject is absent
     * on this spawn seed and clamp count to currently eligible targets. */
    const unsigned available = count_bits(targets);
    if (!available)
      continue;
    unsigned count = selector->required;
    if (count > available)
      count = available;
    sim->arrest_objectives[sim->narrest_objectives++] = (struct swat3_arrest_objective){targets, count};
  }
}

struct swat3_arrest_progress swat3_objectives_arrest_progress(const struct swat3_sim *sim)
{
  struct swat3_arrest_progress progress = {0};
  if (!sim->narrest_objectives)
    return progress;
  uint64_t available = 0, cuffed = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *actor = &sim->npcs[i];
    if (can_be_restrained(actor)) {
      const uint64_t bit = UINT64_C(1) << i;
      available |= bit;
      if (actor->state == SWAT3_NPC_CUFFED)
        cuffed |= bit;
    }
  }
  for (unsigned i = 0; i < sim->narrest_objectives; i++) {
    const struct swat3_arrest_objective *goal = &sim->arrest_objectives[i];
    if (count_bits(goal->targets & available) < goal->required)
      progress.impossible = 1;
    if (count_bits(goal->targets & cuffed) >= goal->required)
      progress.fulfilled++;
  }
  return progress;
}
