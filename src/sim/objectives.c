/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/objectives.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "sim/sim.h"
#include "vfs/vfs.h"

static int canon_event_bit(const char *name)
{
  if (!name || !*name)
    return -1;
  if (!strcasecmp(name, "DefusedBomb")) return SWAT3_EVT_DEFUSED_BOMB;
  if (!strcasecmp(name, "BombExploded")) return SWAT3_EVT_BOMB_EXPLODED;
  if (!strcasecmp(name, "HitPlane")) return SWAT3_EVT_HIT_PLANE;
  if (!strcasecmp(name, "KilledNonThreat")) return SWAT3_EVT_KILLED_NONTHREAT;
  if (!strcasecmp(name, "Evacuated")) return SWAT3_EVT_EVACUATED;
  return -1;
}

static int spec_event_bit(struct swat3_objective_spec *spec, const char *name, int allocate)
{
  int bit = canon_event_bit(name);
  if (bit >= 0 || !spec || !name || !*name)
    return bit;
  for (int i = 0; i < 4; i++) {
    if (spec->custom_events[i][0] && !strcasecmp(spec->custom_events[i], name))
      return SWAT3_EVT_CUSTOM_BASE + i;
  }
  if (!allocate || strlen(name) >= sizeof spec->custom_events[0])
    return -1;
  for (int i = 0; i < 4; i++) {
    if (!spec->custom_events[i][0]) {
      snprintf(spec->custom_events[i], sizeof spec->custom_events[i], "%s", name);
      return SWAT3_EVT_CUSTOM_BASE + i;
    }
  }
  return -1;
}

int swat3_objectives_event_bit(const struct swat3_sim *sim, const char *event_name)
{
  int bit = canon_event_bit(event_name);
  if (bit >= 0 || !sim || !event_name || !*event_name)
    return bit;
  for (int i = 0; i < 4; i++) {
    if (sim->custom_scene_events[i][0] && !strcasecmp(sim->custom_scene_events[i], event_name))
      return SWAT3_EVT_CUSTOM_BASE + i;
  }
  return -1;
}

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

static void collect_valor_rows(const struct swat3_mission_text *doc, const char *map,
                               struct swat3_objective_spec *spec)
{
  if (!doc || !map || !*map || !spec)
    return;
  for (size_t i = 0; i < doc->nblocks; i++) {
    const struct swat3_mission_block *b = &doc->blocks[i];
    if (b->section != SWAT3_SECTION_VALOR_EVENTS)
      continue;
    for (size_t j = 0; j < b->nrows; j++) {
      const struct swat3_mission_row *r = &doc->rows[b->first_row + j];
      if (r->nfields < 4)
        continue;
      const char *const *fields = &doc->fields[r->first_field];
      if (strcasecmp(fields[0], map) != 0)
        continue;
      int bit = spec_event_bit(spec, fields[1], 1);
      if (bit < 0 || bit >= SWAT3_MAX_SCENE_EVENTS)
        continue;
      unsigned long val = strtoul(fields[3], NULL, 10);
      uint8_t req = (uint8_t)(val == 0ul ? 1u : (val > 255ul ? 255u : (unsigned)val));
      spec->valor_event_mask |= (uint16_t)(1u << bit);
      if (req > spec->valor_event_req[bit])
        spec->valor_event_req[bit] = req;
    }
  }
}

static int read_rows(const struct swat3_mission_text *doc, const char *block,
                      struct swat3_objective_spec *spec)
{
  for (size_t i = 0; i < doc->nblocks; i++) {
    const struct swat3_mission_block *b = &doc->blocks[i];
    if (b->section != SWAT3_SECTION_OBJECTIVES || strcasecmp(b->name, block))
      continue;
    for (size_t j = 0; j < b->nrows; j++) {
      const struct swat3_mission_row *r = &doc->rows[b->first_row + j];
      if (r->nfields < 3)
        continue;
      const char *const *fields = &doc->fields[r->first_field];
      const unsigned long value = strtoul(fields[2], NULL, 10);
      const unsigned count = value > 64 ? 64 : (unsigned)value;
      if (!strcasecmp(fields[1], "Arrest")) {
        if (add_selector(spec->arrests, &spec->narrests, fields[0], count))
          return -1;
      } else if (!strcasecmp(fields[1], "Neutralize")) {
        if (add_selector(spec->neutralizes, &spec->nneutralizes, fields[0], count))
          return -1;
      } else if (!strcasecmp(fields[1], "Rescue") || !strcasecmp(fields[1], "Save")) {
        if (add_selector(spec->rescues, &spec->nrescues, fields[0], count))
          return -1;
      } else if (!strcasecmp(fields[0], "Officer") && !strcasecmp(fields[1], "DefuseBombs") &&
                 count > spec->device_required) {
        spec->device_required = count;
      } else if (!strcasecmp(fields[0], "Officer") && !strcasecmp(fields[1], "SecureEvidence")) {
        const unsigned ev = value > 255ul ? 255u : (unsigned)value;
        if (ev > spec->evidence_objective_required)
          spec->evidence_objective_required = ev;
      } else if (!strcasecmp(fields[1], "PreventEvents") && count > 0u) {
        int bit = spec_event_bit(spec, fields[0], 1);
        if (bit >= 0)
          spec->prevent_event_mask |= (uint16_t)(1u << bit);
      } else if (!strcasecmp(fields[1], "RequireEvents") && count > 0u) {
        int bit = spec_event_bit(spec, fields[0], 1);
        if (bit >= 0)
          spec->require_event_mask |= (uint16_t)(1u << bit);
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
      else if (!out->defused[0] && !strcasecmp(k, "Defused"))
        snprintf(out->defused, sizeof out->defused, "%s", v);
      else if (!out->bomb_detonation[0] && !strcasecmp(k, "BombDetonation"))
        snprintf(out->bomb_detonation, sizeof out->bomb_detonation, "%s", v);
      else if (!out->prevent_failed[0] && !strcasecmp(k, "PreventEventsOccurred"))
        snprintf(out->prevent_failed, sizeof out->prevent_failed, "%s", v);
      else if (!out->require_complete[0] && !strcasecmp(k, "RequiredEventsOccurred"))
        snprintf(out->require_complete, sizeof out->require_complete, "%s", v);
    }
  }
}

static int read_objectives(uint8_t *data, size_t len, enum swat3_mission_format format,
                            const char *map, const char *block,
                            struct swat3_objective_spec *spec)
{
  struct swat3_mission_text doc = {0};
  const int parsed = swat3_fmt_parse_mission_text((const char *)data, len, format, &doc, NULL);
  free(data);
  if (parsed == 0) {
    collect_strings(&doc, &spec->strings);
    if (!spec->valor_event_mask)
      collect_valor_rows(&doc, map, spec);
  }
  const int result = parsed == 0 ? read_rows(&doc, block, spec) : -1;
  swat3_fmt_free_mission_text(&doc);
  return result;
}

static int load_objectives(struct swat3_vfs *vfs, const char *map, int allow_loose,
                            const struct swat3_mission_text *scenario, struct swat3_objective_spec *spec)
{
  if (scenario) {
    collect_valor_rows(scenario, map, spec);
    return read_rows(scenario, "Objectives", spec);
  }
  uint8_t *data = NULL;
  size_t len = 0;
  int have_local_rows = 0;
  static const char local[] = "data/missionobjectives.dat";
  if ((allow_loose ? swat3_vfs_slurp_mission_loose(vfs, map, local, &data, &len) :
                     swat3_vfs_slurp_mission(vfs, map, local, &data, &len)) == 0) {
    const int rc = read_objectives(data, len, SWAT3_MISSION_OBJECTIVES, map, "Objectives", spec);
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
    if (parsed == 0) {
      collect_strings(&gdoc, &spec->strings);
      if (!spec->valor_event_mask)
        collect_valor_rows(&gdoc, map, spec);
    }
    swat3_fmt_free_mission_text(&gdoc);
    return 0;
  }
  char block[sizeof "Objectives_" + 64];
  snprintf(block, sizeof block, "Objectives_%s", map);
  return read_objectives(data, len, SWAT3_GLOBAL_OBJECTIVES, map, block, spec);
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
  if (!spec->device_required || !scn)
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
  if (available == 0u && spec->device_required > 0u) {
    for (uint32_t i = 0; i < scn->nentities; i++) {
      const struct swat3_scn_entity *ent = &scn->entities[i];
      const char *cls = swat3_scn_ent_get(ent, "classname");
      const char *sf_s = swat3_scn_ent_get(ent, "spawnflags");
      if (!cls || strcasecmp(cls, "Trigger") != 0 || !sf_s)
        continue;
      const unsigned long sf = strtoul(sf_s, NULL, 10);
      if ((sf & (1024ul | 8ul)) == (1024ul | 8ul) &&
          (signals_disabled_device(swat3_scn_ent_get(ent, "Target")) ||
           signals_disabled_device(swat3_scn_ent_get(ent, "Target2")))) {
        spec->shot_device_mask = UINT64_C(1) << 63;
        break;
      }
    }
  }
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
  return (actor->char_id[0] && !strcasecmp(actor->char_id, subject)) ||
         (actor->name[0] && !strcasecmp(actor->name, subject));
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
  return (actor->char_id[0] && !strcasecmp(actor->char_id, subject)) ||
         (actor->name[0] && !strcasecmp(actor->name, subject));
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
  sim->has_arrest_selectors = (spec->narrests + spec->nrescues + spec->nneutralizes) != 0;
  bind_selector_group(sim, spec->arrests, spec->narrests, 0,
                      sim->arrest_objectives, &sim->narrest_objectives);
  bind_selector_group(sim, spec->rescues, spec->nrescues, 1,
                      sim->rescue_objectives, &sim->nrescue_objectives);
  bind_selector_group(sim, spec->neutralizes, spec->nneutralizes, 0,
                      sim->neutralize_objectives, &sim->nneutralize_objectives);
}

static struct swat3_arrest_progress eval_goal_group(const struct swat3_sim *sim,
                                                    const struct swat3_arrest_objective *goals,
                                                    unsigned ngoals, int mode)
{
  struct swat3_arrest_progress progress = {0};
  if (!ngoals)
    return progress;
  uint64_t available = 0, done = 0;
  for (size_t i = 0; i < sim->nnpcs && i < 64u && i < SWAT3_MAX_NPCS; i++) {
    const struct swat3_npc *actor = &sim->npcs[i];
    const uint64_t bit = UINT64_C(1) << i;
    if (mode == 2) {
      if (actor->active) {
        available |= bit;
        if (actor->state == SWAT3_NPC_CUFFED || actor->state == SWAT3_NPC_INCAPACITATED)
          done |= bit;
      }
      continue;
    }
    const int avail = mode == 1 ? can_be_rescued(actor) : can_be_restrained(actor);
    if (avail) {
      available |= bit;
      if (mode == 1 ? actor_is_rescued(actor) : (actor->state == SWAT3_NPC_CUFFED))
        done |= bit;
    }
  }
  for (unsigned i = 0; i < ngoals; i++) {
    const struct swat3_arrest_objective *goal = &goals[i];
    if (mode != 2 && count_bits(goal->targets & available) < goal->required)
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

struct swat3_arrest_progress swat3_objectives_neutralize_progress(const struct swat3_sim *sim)
{
  return eval_goal_group(sim, sim->neutralize_objectives, sim->nneutralize_objectives, 2);
}

int swat3_objectives_is_mission_excluded(struct swat3_vfs *vfs, const char *event_mission,
                                         const char *event_name, const char *character_id,
                                         const char *candidate_mission)
{
  if (!vfs || !event_mission || !event_name || !candidate_mission)
    return 0;
  uint8_t *data = NULL;
  size_t len = 0u;
  if (swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/objectives.dat", &data, &len) != 0)
    return 0;
  struct swat3_mission_text doc = {0};
  const int parsed = swat3_fmt_parse_mission_text((const char *)data, len,
                                                  SWAT3_GLOBAL_OBJECTIVES, &doc, NULL);
  free(data);
  if (parsed != 0)
    return 0;
  int excluded = 0;
  for (size_t i = 0; i < doc.nblocks && !excluded; i++) {
    const struct swat3_mission_block *b = &doc.blocks[i];
    if (b->section != SWAT3_SECTION_EXCLUDE_MISSION)
      continue;
    for (size_t j = 0; j < b->nrows; j++) {
      const struct swat3_mission_row *r = &doc.rows[b->first_row + j];
      if (r->nfields < 4)
        continue;
      const char *const *f = &doc.fields[r->first_field];
      if (strcasecmp(f[0], event_mission) == 0 &&
          strcasecmp(f[1], event_name) == 0 &&
          strcasecmp(f[3], candidate_mission) == 0 &&
          (!strcmp(f[2], "0") || (character_id && strcasecmp(f[2], character_id) == 0))) {
        excluded = 1;
        break;
      }
    }
  }
  swat3_fmt_free_mission_text(&doc);
  return excluded;
}
