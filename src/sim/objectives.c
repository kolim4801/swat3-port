/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/objectives.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "sim/sim.h"
#include "vfs/vfs.h"

static int add_selector(struct swat3_arrest_selector *list, unsigned *nlist,
                        const char *subject, unsigned count)
{
  if (!count || strlen(subject) >= sizeof list[0].subject)
    return 0;
  unsigned i = 0;
  while (i < *nlist && strcasecmp(list[i].subject, subject))
    i++;
  if (i == *nlist) {
    if (i == SWAT3_MAX_ARREST_OBJECTIVES)
      return -1;
    strcpy(list[i].subject, subject);
    (*nlist)++;
  }
  if (count > list[i].required)
    list[i].required = count;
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
        if (add_selector(spec->arrests, &spec->narrests, fields[0], count))
          return -1;
      } else if (!strcasecmp(fields[1], "Rescue")) {
        if (add_selector(spec->rescues, &spec->nrescues, fields[0], count))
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

static void collect_strings(const struct swat3_mission_text *doc,
                            struct swat3_objective_strings *out)
{
  if (!doc || !out)
    return;
  for (size_t i = 0; i < doc->nblocks; i++) {
    const struct swat3_mission_block *b = &doc->blocks[i];
    if (b->section != SWAT3_SECTION_STRINGS)
      continue;
    for (size_t j = 0; j < b->nrows; j++) {
      const struct swat3_mission_row *r = &doc->rows[b->first_row + j];
      if (r->nfields < 2 || !doc->fields[r->first_field + 1][0])
        continue;
      const char *k = doc->fields[r->first_field];
      const char *v = doc->fields[r->first_field + 1];
      if (!out->officers_down[0] && !strcasecmp(k, "OfficersDown"))
        snprintf(out->officers_down, sizeof out->officers_down, "%s", v);
      else if (!out->officers_rescued[0] && !strcasecmp(k, "OfficersRescued"))
        snprintf(out->officers_rescued, sizeof out->officers_rescued, "%s", v);
      else if (!out->rescue_downed_officer[0] && !strcasecmp(k, "RescueDownedOfficer"))
        snprintf(out->rescue_downed_officer, sizeof out->rescue_downed_officer, "%s", v);
    }
  }
}

static int read_objectives(uint8_t *data, size_t len, enum swat3_mission_format format,
                            const char *block, struct swat3_objective_spec *spec)
{
  struct swat3_mission_text doc = {0};
  const int parsed = swat3_fmt_parse_mission_text((const char *)data, len, format, &doc, NULL);
  free(data);
  if (parsed == 0)
    collect_strings(&doc, &spec->strings);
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
  int have_local_rows = 0;
  static const char local[] = "data/missionobjectives.dat";
  if ((allow_loose ? swat3_vfs_slurp_mission_loose(vfs, map, local, &data, &len) :
                     swat3_vfs_slurp_mission(vfs, map, local, &data, &len)) == 0) {
    const int rc = read_objectives(data, len, SWAT3_MISSION_OBJECTIVES, "Objectives", spec);
    if (rc < 0)
      return -1;
    have_local_rows = rc > 0;
  }
  data = NULL;
  len = 0;
  if (swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/objectives.dat", &data, &len) != 0)
    return 0;
  if (have_local_rows) {
    struct swat3_mission_text gdoc = {0};
    const int parsed = swat3_fmt_parse_mission_text((const char *)data, len, SWAT3_GLOBAL_OBJECTIVES, &gdoc, NULL);
    free(data);
    if (parsed == 0)
      collect_strings(&gdoc, &spec->strings);
    swat3_fmt_free_mission_text(&gdoc);
    return 0;
  }
  char block[sizeof "Objectives_" + 64];
  snprintf(block, sizeof block, "Objectives_%s", map);
  return read_objectives(data, len, SWAT3_GLOBAL_OBJECTIVES, block, spec);
}

static void format_sub_token(const char *tmpl, const char *token, const char *val,
                             char *out, size_t cap)
{
  if (!out || !cap)
    return;
  out[0] = '\0';
  const char *hit = tmpl ? strstr(tmpl, token) : NULL;
  if (!hit) {
    snprintf(out, cap, "%s", tmpl ? tmpl : "");
    return;
  }
  size_t prefix = (size_t)(hit - tmpl);
  size_t tok_len = strlen(token);
  if (prefix >= cap - 1u) {
    memcpy(out, tmpl, cap - 1u);
    out[cap - 1u] = '\0';
    return;
  }
  memcpy(out, tmpl, prefix);
  snprintf(out + prefix, cap - prefix, "%s%s", val ? val : "", hit + tok_len);
}

void swat3_objectives_format_officer_counts(const struct swat3_sim *sim,
                                            int down, unsigned evacuated,
                                            char *out, size_t cap)
{
  if (!out || !cap)
    return;
  const char *tmpl_d = sim ? sim->objective_strings.officers_down : "";
  const char *tmpl_r = sim ? sim->objective_strings.officers_rescued : "";
  char buf_d[96] = "", buf_r[96] = "", num[24];
  snprintf(num, sizeof num, "%d", down);
  if (tmpl_d[0] && strstr(tmpl_d, "%d"))
    format_sub_token(tmpl_d, "%d", num, buf_d, sizeof buf_d);
  else
    snprintf(buf_d, sizeof buf_d, "Downed Officers: %d", down);
  snprintf(num, sizeof num, "%u", evacuated);
  if (tmpl_r[0] && strstr(tmpl_r, "%d"))
    format_sub_token(tmpl_r, "%d", num, buf_r, sizeof buf_r);
  else
    snprintf(buf_r, sizeof buf_r, "Evacuated Officers: %u", evacuated);
  snprintf(out, cap, "%s   %s", buf_d, buf_r);
}

void swat3_objectives_format_rescue_officer(const struct swat3_sim *sim,
                                            const char *subject,
                                            char *out, size_t cap)
{
  if (!out || !cap)
    return;
  const char *tmpl = sim ? sim->objective_strings.rescue_downed_officer : "";
  const char *who = (subject && *subject) ? subject : "Officer";
  if (tmpl[0] && strstr(tmpl, "%s"))
    format_sub_token(tmpl, "%s", who, out, cap);
  else
    snprintf(out, cap, "Evacuate downed officer: %s", who);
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

static int can_be_rescued(const struct swat3_npc *actor)
{
  if (!actor->active)
    return 0;
  if (actor->role == SWAT3_ROLE_OFFICER)
    return actor->state == SWAT3_NPC_INCAPACITATED;
  if (actor->role == SWAT3_ROLE_SUSPECT && !actor->friendly)
    return 0;
  return actor->health > 0 && actor->state != SWAT3_NPC_INCAPACITATED;
}

static int actor_is_rescued(const struct swat3_npc *actor)
{
  if (actor->state == SWAT3_NPC_CUFFED)
    return 1;
  return actor->role == SWAT3_ROLE_OFFICER &&
         actor->state == SWAT3_NPC_INCAPACITATED && actor->reported_toc;
}

static int matches_rescue_subject(const struct swat3_npc *actor, const char *subject)
{
  if (!strcasecmp(subject, "Hostage"))
    return actor->role == SWAT3_ROLE_HOSTAGE;
  if (!strcasecmp(subject, "Civilian"))
    return actor->role == SWAT3_ROLE_CIVILIAN;
  return actor->char_id[0] && !strcasecmp(actor->char_id, subject);
}

static void bind_selector_group(const struct swat3_sim *sim,
                                const struct swat3_arrest_selector *selectors, unsigned nsel,
                                int is_rescue,
                                struct swat3_arrest_objective *goals, unsigned *ngoals)
{
  *ngoals = 0;
  for (unsigned i = 0; i < nsel; i++) {
    const struct swat3_arrest_selector *selector = &selectors[i];
    uint64_t targets = 0;
    for (size_t actor = 0; actor < sim->nnpcs; actor++) {
      const struct swat3_npc *n = &sim->npcs[actor];
      const int eligible = is_rescue ? can_be_rescued(n) : can_be_restrained(n);
      const int matches = is_rescue ? matches_rescue_subject(n, selector->subject)
                                    : matches_arrest_subject(n, selector->subject);
      if (eligible && matches)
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
    goals[(*ngoals)++] = (struct swat3_arrest_objective){targets, count};
  }
}

void swat3_objectives_bind_arrests(struct swat3_sim *sim, const struct swat3_objective_spec *spec)
{
  _Static_assert(SWAT3_MAX_NPCS <= 64, "arrest masks cover all mission actors");
  sim->has_arrest_selectors = (spec->narrests + spec->nrescues) != 0;
  bind_selector_group(sim, spec->arrests, spec->narrests, 0,
                      sim->arrest_objectives, &sim->narrest_objectives);
  bind_selector_group(sim, spec->rescues, spec->nrescues, 1,
                      sim->rescue_objectives, &sim->nrescue_objectives);
}

static struct swat3_arrest_progress eval_goal_group(const struct swat3_sim *sim,
                                                    const struct swat3_arrest_objective *goals,
                                                    unsigned ngoals, int is_rescue)
{
  struct swat3_arrest_progress progress = {0};
  if (!ngoals)
    return progress;
  uint64_t available = 0, done = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *actor = &sim->npcs[i];
    const int avail = is_rescue ? can_be_rescued(actor) : can_be_restrained(actor);
    if (avail) {
      const uint64_t bit = UINT64_C(1) << i;
      available |= bit;
      if (is_rescue ? actor_is_rescued(actor) : (actor->state == SWAT3_NPC_CUFFED))
        done |= bit;
    }
  }
  for (unsigned i = 0; i < ngoals; i++) {
    const struct swat3_arrest_objective *goal = &goals[i];
    if (count_bits(goal->targets & available) < goal->required)
      progress.impossible = 1;
    if (count_bits(goal->targets & done) >= goal->required)
      progress.fulfilled++;
  }
  return progress;
}

struct swat3_arrest_progress swat3_objectives_arrest_progress(const struct swat3_sim *sim)
{
  return eval_goal_group(sim, sim->arrest_objectives, sim->narrest_objectives, 0);
}

struct swat3_arrest_progress swat3_objectives_rescue_progress(const struct swat3_sim *sim)
{
  return eval_goal_group(sim, sim->rescue_objectives, sim->nrescue_objectives, 1);
}
