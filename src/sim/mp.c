/* SPDX-License-Identifier: GPL-3.0-or-later */
/* mp: data-driven multiplayer modes (Co-op, Team Co-op, Deathmatch, Team DM,
 * Last Man Standing), mpmodels/MPModelArmor classes, CustomChat (20..24),
 * 10-Man Career progression graph, evac timers, respawns, and scoring. */
#define _POSIX_C_SOURCE 200809L
#include "sim/mp.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fmt/fmt.h"
#include "sim/sim.h"
#include "sim/text.h"

static char mp_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int mp_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (mp_lo(*a) != mp_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int mp_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle)
    return 0;
  size_t nl = strlen(needle);
  if (!nl)
    return 1;
  for (size_t i = 0; hay[i]; i++) {
    size_t k = 0;
    while (k < nl && hay[i + k] && mp_lo(hay[i + k]) == mp_lo(needle[k]))
      k++;
    if (k == nl)
      return 1;
  }
  return 0;
}

static void mp_copy(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0)
    return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t n = strlen(src);
  if (n >= cap)
    n = cap - 1u;
  memcpy(dst, src, n);
  dst[n] = '\0';
}

static uint32_t mp_rng(uint32_t *state)
{
  uint32_t z = (*state += 0x9e3779b9u);
  if (z == 0u)
    z = (*state += 0x9e3779b9u);
  z = (z ^ (z >> 16)) * 0x85ebca6bu;
  z = (z ^ (z >> 13)) * 0xc2b2ae35u;
  return z ^ (z >> 16);
}

static void add_default_models(struct swat3_mp_catalog *cat)
{
  static const struct {
    const char *id, *name, *armor;
    float speed;
    uint8_t goodguy;
  } k_defaults[10] = {
    { "swt_swt3", "Assaulter",  "Assaulter",  1.10f, 1u },
    { "swt_lgt",  "Guardian",   "Guardian",   1.15f, 1u },
    { "swt_mid",  "Operator",   "Operator",   0.96f, 1u },
    { "swt_hvy",  "Raider",     "Raider",     0.89f, 1u },
    { "swt_beef", "Enforcer",   "Enforcer",   0.94f, 1u },
    { "swt_tr1",  "Silencer",   "Silencer",   1.18f, 0u },
    { "swt_tr2",  "Prowler",    "Prowler",    1.05f, 0u },
    { "swt_tr3",  "Intruder",   "Intruder",   1.00f, 0u },
    { "swt_tr4",  "Predator",   "Predator",   0.90f, 0u },
    { "swt_tr5",  "Eliminator", "Eliminator", 0.89f, 0u }
  };
  cat->nmodels = 10u;
  for (size_t i = 0; i < 10u; i++) {
    mp_copy(cat->models[i].id, sizeof cat->models[i].id, k_defaults[i].id);
    mp_copy(cat->models[i].friendly_name, sizeof cat->models[i].friendly_name, k_defaults[i].name);
    mp_copy(cat->models[i].armor_class, sizeof cat->models[i].armor_class, k_defaults[i].armor);
    cat->models[i].speed_mult = k_defaults[i].speed;
    cat->models[i].goodguy = k_defaults[i].goodguy;
  }
}

static void resolve_model_name(const struct swat3_text_catalog *text, const char *raw,
                               const char *armor_fallback, char *out, size_t cap)
{
  if (raw && raw[0] == '$' && text) {
    const char *hit = swat3_text_find(text, raw + 1);
    if (hit && *hit) {
      mp_copy(out, cap, hit);
      return;
    }
  }
  if (raw && *raw && raw[0] != '$') {
    mp_copy(out, cap, raw);
    return;
  }
  mp_copy(out, cap, armor_fallback && *armor_fallback ? armor_fallback : (raw ? raw : ""));
}

static void load_mpmodels(struct swat3_mp_catalog *cat, struct swat3_vfs *vfs,
                          const struct swat3_text_catalog *text)
{
  uint8_t *buf = NULL;
  size_t len = 0;
  if (!vfs || swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/mpmodels.dat", &buf, &len) != 0) {
    add_default_models(cat);
    return;
  }
  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text((const char *)buf, len, SWAT3_MP_MODELS, &doc, NULL) != 0) {
    free(buf);
    add_default_models(cat);
    return;
  }
  free(buf);

  for (size_t b = 0; b < doc.nblocks; b++) {
    const struct swat3_mission_block *blk = &doc.blocks[b];
    if (blk->section != SWAT3_SECTION_MP_MODELS)
      continue;
    for (size_t r = 0; r < blk->nrows && cat->nmodels < SWAT3_MP_MAX_MODELS; r++) {
      const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
      if (row->nfields < 3)
        continue;
      const char *const *f = &doc.fields[row->first_field];
      struct swat3_mp_model_def *m = &cat->models[cat->nmodels++];
      memset(m, 0, sizeof *m);
      mp_copy(m->id, sizeof m->id, f[0]);
      m->goodguy = atoi(f[1]) ? 1u : 0u;
      m->speed_mult = 1.0f;
      resolve_model_name(text, f[2], m->id, m->friendly_name, sizeof m->friendly_name);
    }
  }
  for (size_t b = 0; b < doc.nblocks; b++) {
    const struct swat3_mission_block *blk = &doc.blocks[b];
    if (blk->section != SWAT3_SECTION_MP_MODEL_ARMOR)
      continue;
    for (size_t r = 0; r < blk->nrows; r++) {
      const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
      if (row->nfields < 3)
        continue;
      const char *const *f = &doc.fields[row->first_field];
      int idx = swat3_mp_model_find(cat, f[0]);
      if (idx < 0)
        continue;
      struct swat3_mp_model_def *m = &cat->models[idx];
      mp_copy(m->armor_class, sizeof m->armor_class, f[1]);
      if (m->friendly_name[0] == '$' || mp_ieq(m->friendly_name, m->id))
        resolve_model_name(text, m->friendly_name, m->armor_class,
                           m->friendly_name, sizeof m->friendly_name);
      char *end = NULL;
      float sp = strtof(f[2], &end);
      if (end != f[2] && isfinite(sp)) {
        if (sp < 0.50f) sp = 0.50f;
        else if (sp > 1.20f) sp = 1.20f;
        m->speed_mult = sp;
      }
    }
  }
  swat3_fmt_free_mission_text(&doc);
  if (cat->nmodels == 0)
    add_default_models(cat);
}

static void load_custom_chat(struct swat3_mp_catalog *cat, struct swat3_vfs *vfs)
{
  if (!vfs)
    return;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (swat3_vfs_slurp(vfs, "CustomChat.dat", &buf, &len) != 0 &&
      swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/CustomChat.dat", &buf, &len) != 0)
    return;

  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text((const char *)buf, len, SWAT3_CUSTOM_CHAT, &doc, NULL) != 0) {
    free(buf);
    return;
  }
  free(buf);

  for (size_t b = 0; b < doc.nblocks; b++) {
    const struct swat3_mission_block *blk = &doc.blocks[b];
    if (blk->section != SWAT3_SECTION_CUSTOM_CHAT)
      continue;
    for (size_t r = 0; r < blk->nrows; r++) {
      const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
      if (row->nfields < 6)
        continue;
      const char *const *f = &doc.fields[row->first_field];
      int category = atoi(f[0]);
      int slot = atoi(f[1]);
      int send_to = atoi(f[5]);
      if (category < SWAT3_CUSTOM_CHAT_CAT_MIN || category > SWAT3_CUSTOM_CHAT_CAT_MAX ||
          slot < 1 || slot > SWAT3_CUSTOM_CHAT_SLOTS)
        continue;
      if (send_to < SWAT3_CHAT_TO_TEAM || send_to > SWAT3_CHAT_TO_ALL)
        send_to = SWAT3_CHAT_TO_ALL;
      const char *audio = (!f[4][0] || mp_ieq(f[4], "NONE")) ? "" : f[4];
      (void)swat3_mp_custom_chat_set(cat, category, slot, f[2], f[3], audio, (uint8_t)send_to);
    }
  }
  swat3_fmt_free_mission_text(&doc);
}

static void load_10man_career(struct swat3_mp_catalog *cat, struct swat3_vfs *vfs)
{
  if (!vfs)
    return;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (swat3_vfs_slurp(vfs, "Campaigns/SWAT3 Tactical GOTY 10 Man Career.dat", &buf, &len) != 0) {
    struct swat3_vfs_listing list = {0};
    if (swat3_vfs_list(vfs, "campaigns", ".dat", &list) == 0) {
      for (size_t i = 0; i < list.count; i++) {
        if (mp_icontains(list.paths[i], "10 Man Career") &&
            swat3_vfs_slurp(vfs, list.paths[i], &buf, &len) == 0)
          break;
      }
      if (!buf && list.count > 0)
        (void)swat3_vfs_slurp(vfs, list.paths[0], &buf, &len);
      swat3_vfs_free_listing(&list);
    }
  }
  if (!buf)
    return;
  if (swat3_fmt_parse_campaign((const char *)buf, len, &cat->career_graph, NULL) == 0 &&
      cat->career_graph.nnodes > 0)
    cat->has_career_graph = 1;
  else
    swat3_fmt_free_campaign(&cat->career_graph);
  free(buf);
}

struct swat3_mp_catalog *swat3_mp_catalog_load(struct swat3_vfs *vfs,
                                                const struct swat3_text_catalog *text)
{
  struct swat3_mp_catalog *cat = calloc(1, sizeof *cat);
  if (!cat)
    return NULL;
  load_mpmodels(cat, vfs, text);
  load_custom_chat(cat, vfs);
  load_10man_career(cat, vfs);
  return cat;
}

void swat3_mp_catalog_free(struct swat3_mp_catalog *cat)
{
  if (!cat)
    return;
  if (cat->has_career_graph)
    swat3_fmt_free_campaign(&cat->career_graph);
  free(cat);
}

const struct swat3_mp_model_def *swat3_mp_model_get(const struct swat3_mp_catalog *cat,
                                                    size_t idx)
{
  if (!cat || idx >= cat->nmodels)
    return NULL;
  return &cat->models[idx];
}

int swat3_mp_model_find(const struct swat3_mp_catalog *cat, const char *id)
{
  if (!cat || !id || !*id)
    return -1;
  for (size_t i = 0; i < cat->nmodels; i++) {
    if (mp_ieq(cat->models[i].id, id))
      return (int)i;
  }
  return -1;
}

int swat3_mp_custom_chat_category(enum swat3_sim_mp_mode gamemode, int is_lead)
{
  if (gamemode == SWAT3_SIM_MP_DEATHMATCH || gamemode == SWAT3_SIM_MP_LAST_MAN_STANDING)
    return 22;
  if (swat3_mp_is_team_mode(gamemode))
    return is_lead ? 23 : 24;
  return is_lead ? 20 : 21;
}

const struct swat3_custom_chat_entry *swat3_mp_custom_chat_get(
    const struct swat3_mp_catalog *cat, int category, int slot_1based)
{
  if (!cat || category < SWAT3_CUSTOM_CHAT_CAT_MIN || category > SWAT3_CUSTOM_CHAT_CAT_MAX ||
      slot_1based < 1 || slot_1based > SWAT3_CUSTOM_CHAT_SLOTS)
    return NULL;
  return &cat->chat[category - SWAT3_CUSTOM_CHAT_CAT_MIN][slot_1based - 1];
}

int swat3_mp_custom_chat_set(struct swat3_mp_catalog *cat, int category, int slot_1based,
                             const char *menu_text, const char *chat_text,
                             const char *audio_file, uint8_t send_to)
{
  if (!cat || category < SWAT3_CUSTOM_CHAT_CAT_MIN || category > SWAT3_CUSTOM_CHAT_CAT_MAX ||
      slot_1based < 1 || slot_1based > SWAT3_CUSTOM_CHAT_SLOTS)
    return -1;
  struct swat3_custom_chat_entry *e =
      &cat->chat[category - SWAT3_CUSTOM_CHAT_CAT_MIN][slot_1based - 1];
  memset(e, 0, sizeof *e);
  mp_copy(e->menu_text, sizeof e->menu_text, menu_text);
  mp_copy(e->chat_text, sizeof e->chat_text, chat_text);
  mp_copy(e->audio_file, sizeof e->audio_file, audio_file);
  e->send_to = (send_to >= SWAT3_CHAT_TO_TEAM && send_to <= SWAT3_CHAT_TO_ALL)
             ? send_to : SWAT3_CHAT_TO_ALL;
  e->valid = (e->menu_text[0] != '\0' || e->chat_text[0] != '\0') ? 1u : 0u;
  return 0;
}

int swat3_mp_custom_chat_save(const struct swat3_mp_catalog *cat, const char *path)
{
  if (!cat || !path || !*path)
    return -1;
  char tmp[512];
  int tn = snprintf(tmp, sizeof tmp, "%s.tmp", path);
  if (tn <= 0 || (size_t)tn >= sizeof tmp)
    return -1;
  FILE *fp = fopen(tmp, "w");
  if (!fp)
    return -1;
  int err = fputs("{\n", fp) == EOF;
  for (int c = 0; !err && c < SWAT3_CUSTOM_CHAT_CATS; c++) {
    int cat_id = SWAT3_CUSTOM_CHAT_CAT_MIN + c;
    for (int s = 0; !err && s < SWAT3_CUSTOM_CHAT_SLOTS; s++) {
      const struct swat3_custom_chat_entry *e = &cat->chat[c][s];
      if (!e->valid)
        continue;
      if (fprintf(fp, "%d\t%d\t%s\t%s\t%s\t%u\n",
                  cat_id, s + 1, e->menu_text, e->chat_text,
                  e->audio_file[0] ? e->audio_file : "", (unsigned)e->send_to) < 0)
        err = 1;
    }
  }
  if (!err && fputs("}\n", fp) == EOF)
    err = 1;
  if (fclose(fp) != 0)
    err = 1;
  if (err || rename(tmp, path) != 0) {
    remove(tmp);
    return -1;
  }
  return 0;
}

int swat3_mp_npc_slot(const struct swat3_sim *sim, int npc_idx)
{
  if (!sim || npc_idx < 0 || (size_t)npc_idx >= sim->nnpcs)
    return -1;
  const struct swat3_npc *n = &sim->npcs[npc_idx];
  if (!n->active || n->role != SWAT3_ROLE_OFFICER)
    return -1;
  int slot = 1;
  for (int i = 0; i < npc_idx; i++) {
    if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      slot++;
  }
  return slot < 10 ? slot : -1;
}

static struct swat3_vec3 mp_slot_pos(const struct swat3_sim *sim, int slot)
{
  if (slot == 0)
    return sim->player.pos;
  int seen = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_OFFICER)
      continue;
    if (++seen == slot)
      return n->pos;
  }
  return sim->player.pos;
}

static struct swat3_npc *mp_slot_npc(struct swat3_sim *sim, int slot)
{
  if (!sim || slot < 1 || slot >= 10)
    return NULL;
  int seen = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_OFFICER)
      continue;
    if (++seen == slot)
      return n;
  }
  return NULL;
}

static int mp_slot_human(const struct swat3_sim *sim, int slot)
{
  if (slot == 0)
    return 1;
  const struct swat3_npc *n = mp_slot_npc((struct swat3_sim *)sim, slot);
  return n && n->human_controlled;
}

static int mp_slot_alive(const struct swat3_sim *sim, int slot)
{
  if (!sim || slot < 0 || slot >= 10)
    return 0;
  if (slot == 0)
    return sim->player.health > 0;
  const struct swat3_npc *n = mp_slot_npc((struct swat3_sim *)sim, slot);
  return n && n->health > 0 && n->state != SWAT3_NPC_INCAPACITATED;
}

static int mp_slot_arrestable(const struct swat3_sim *sim, int slot)
{
  if (slot == 0)
    return sim->player.health > 0 &&
           (sim->player.inj.gas_ticks > 0u || sim->player.health <= 35);
  const struct swat3_npc *n = mp_slot_npc((struct swat3_sim *)sim, slot);
  return n && n->health > 0 && n->state != SWAT3_NPC_CUFFED &&
         n->state != SWAT3_NPC_INCAPACITATED &&
         (n->inj.gas_ticks > 0u || n->health <= 35);
}

int swat3_mp_trigger_custom_chat(struct swat3_sim *sim, int sender_slot,
                                 int category, int slot_1based)
{
  if (!sim || !sim->mp_cat)
    return -1;
  const struct swat3_custom_chat_entry *e =
      swat3_mp_custom_chat_get(sim->mp_cat, category, slot_1based);
  if (!e || !e->valid || !e->chat_text[0])
    return -1;

  struct swat3_mp_catalog *cat = sim->mp_cat;
  if (cat->nchat_feed == 6u) {
    memmove(&cat->chat_feed[0], &cat->chat_feed[1], 5u * sizeof cat->chat_feed[0]);
    memmove(&cat->chat_feed_tick[0], &cat->chat_feed_tick[1], 5u * sizeof cat->chat_feed_tick[0]);
    cat->nchat_feed = 5u;
  }
  const char *scope = e->send_to == SWAT3_CHAT_TO_ALL ? ""
                    : e->send_to == SWAT3_CHAT_TO_OBSERVERS ? "[OBS] " : "[TEAM] ";
  const int pnum = (sender_slot >= 0 && sender_slot < 10) ? (sender_slot + 1) : 1;
  char *dst = cat->chat_feed[cat->nchat_feed];
  char line[160];
  snprintf(line, sizeof line, "%sP%d: %s", scope, pnum, e->chat_text);
  mp_copy(dst, sizeof cat->chat_feed[0], line);
  cat->chat_feed_tick[cat->nchat_feed] = sim->tick;
  cat->nchat_feed++;

  swat3_sim_push_radio(sim, dst);
  if (e->audio_file[0]) {
    char cue[48];
    snprintf(cue, sizeof cue, "@SFX:%.40s", e->audio_file);
    swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, mp_slot_pos(sim, sender_slot), -1, cue);
  }
  return 0;
}

size_t swat3_mp_career_start_node(const struct swat3_mp_catalog *cat)
{
  return (cat && cat->has_career_graph) ? cat->career_graph.start : 0u;
}

int swat3_mp_career_step_node(const struct swat3_mp_catalog *cat, size_t node_idx,
                              int success, size_t *out_next_node, int *out_outcome)
{
  if (out_next_node) *out_next_node = 0u;
  if (out_outcome) *out_outcome = 0;
  if (!cat || !cat->has_career_graph || node_idx >= cat->career_graph.nnodes)
    return -1;
  const struct swat3_campaign *g = &cat->career_graph;
  const struct swat3_campaign_node *node = &g->nodes[node_idx];
  const char *want = success ? "SUCCESSFUL" : "FAILED";
  for (size_t i = 0; i < node->nbranches; i++) {
    const struct swat3_campaign_branch *br = &g->branches[node->first_branch + i];
    if (!br->condition || !mp_icontains(br->condition, want))
      continue;
    if (br->target == SWAT3_CAMPAIGN_WIN) {
      if (out_outcome) *out_outcome = 1;
    } else if (br->target == SWAT3_CAMPAIGN_LOSE) {
      if (out_outcome) *out_outcome = -1;
    } else {
      if (out_outcome) *out_outcome = 0;
      if (out_next_node) *out_next_node = br->node;
    }
    return 0;
  }
  return -1;
}

int swat3_mp_career_scenario_index(const struct swat3_sim *sim, size_t node_idx)
{
  if (!sim || !sim->mp_cat || !sim->mp_cat->has_career_graph ||
      node_idx >= sim->mp_cat->career_graph.nnodes)
    return -1;
  const char *scen = sim->mp_cat->career_graph.nodes[node_idx].scenario;
  if (!scen || !*scen)
    return -1;
  for (size_t i = 0; i < sim->nscenario_defs; i++) {
    const struct swat3_scenario_entry *se = &sim->scenario_defs[i];
    if (mp_ieq(se->name, scen))
      return (int)i;
    const char *base = strrchr(se->vpath, '/');
    base = base ? base + 1 : se->vpath;
    size_t bl = strlen(base);
    if (bl > 4 && mp_ieq(base + bl - 4, ".sse"))
      bl -= 4;
    if (strlen(scen) == bl) {
      size_t k = 0;
      while (k < bl && mp_lo(base[k]) == mp_lo(scen[k]))
        k++;
      if (k == bl)
        return (int)i;
    }
  }
  return -1;
}

int swat3_mp_is_adversarial(const struct swat3_sim *sim)
{
  return sim && sim->mp.active_slots > 0 &&
         sim->mp.gamemode >= SWAT3_SIM_MP_DEATHMATCH &&
         sim->mp.gamemode < SWAT3_SIM_MP_MODE_COUNT;
}

float swat3_mp_slot_speed_mult(const struct swat3_sim *sim, int slot)
{
  if (!sim || !sim->mp_cat || sim->mp.active_slots == 0 ||
      slot < 0 || slot >= (int)sim->mp.active_slots)
    return 1.0f;
  const struct swat3_mp_model_def *m =
      swat3_mp_model_get(sim->mp_cat, sim->mp.slots[slot].model_idx);
  return (m && m->speed_mult > 0.f) ? m->speed_mult : 1.0f;
}

int swat3_mp_apply_slot_model(struct swat3_sim *sim, int slot, uint8_t model_idx)
{
  if (!sim || !sim->mp_cat || slot < 0 || slot >= 10)
    return -1;
  const struct swat3_mp_model_def *m = swat3_mp_model_get(sim->mp_cat, model_idx);
  if (!m)
    return -1;
  sim->mp.slots[slot].model_idx = model_idx;
  int armor_id = swat3_ballistics_find_armor(&sim->ballistics, m->armor_class);
  if (armor_id < 0)
    armor_id = sim->ballistics.armor_swt;
  int skin_idx = swat3_roster_find_skin(&sim->roster, m->id);

  if (slot == 0) {
    if (armor_id >= 0)
      sim->player.inj.armor_id = (uint8_t)armor_id;
    if (skin_idx >= 0)
      sim->player.skin_idx = (int16_t)skin_idx;
  } else {
    struct swat3_npc *o = mp_slot_npc(sim, slot);
    if (o) {
      if (armor_id >= 0)
        o->inj.armor_id = (uint8_t)armor_id;
      if (skin_idx >= 0)
        o->skin_idx = (int16_t)skin_idx;
      if (swat3_mp_is_team_mode(sim->mp.gamemode))
        o->friendly = (sim->mp.slots[slot].team == 0u) ? 1u : 0u;
      else
        o->friendly = 1u;
    }
  }
  return 0;
}

static size_t mp_pick_first_model_for_side(const struct swat3_mp_catalog *cat, int goodguy,
                                           int offset)
{
  if (!cat || cat->nmodels == 0)
    return 0u;
  size_t matches[SWAT3_MP_MAX_MODELS];
  size_t n = 0;
  for (size_t i = 0; i < cat->nmodels; i++) {
    if ((int)cat->models[i].goodguy == goodguy)
      matches[n++] = i;
  }
  return n > 0 ? matches[(size_t)offset % n] : (size_t)offset % cat->nmodels;
}

static int mp_finite_pos(struct swat3_vec3 p)
{
  return isfinite(p.x) && isfinite(p.y) && isfinite(p.z);
}

static float mp_dist2(struct swat3_vec3 a, struct swat3_vec3 b)
{
  float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
  return x * x + y * y + z * z;
}

static int mp_can_interact(const struct swat3_sim *sim, struct swat3_vec3 a,
                           struct swat3_vec3 b, float max_dist)
{
  const struct swat3_vec3 from = {a.x, a.y + 42.f, a.z};
  const struct swat3_vec3 to = {b.x, b.y + 24.f, b.z};
  /* The wall query excludes horizontal surfaces. */
  return fabsf(a.y - b.y) <= 64.f && mp_dist2(a, b) <= max_dist * max_dist &&
         !swat3_sim_segment_blocked_by_wall(sim, from, to) &&
         !swat3_sim_ray_blocked_opaque(sim, from, to);
}

static int mp_entity_pos(const struct swat3_scn_entity *ent, struct swat3_vec3 *p)
{
  const char *origin = swat3_scn_ent_get(ent, "origin");
  return origin && sscanf(origin, "%f %f %f", &p->x, &p->y, &p->z) == 3 && mp_finite_pos(*p);
}

static struct swat3_vec3 mp_floor_pos(const struct swat3_sim *sim, struct swat3_vec3 p)
{
  float y;
  if (swat3_sim_find_floor_y(sim, p.x, p.y + 20.f, p.z, &y) && fabsf(y - p.y) <= 96.f)
    p.y = y;
  return p;
}

static int mp_has_floor(const struct swat3_sim *sim, struct swat3_vec3 p)
{
  if (sim->loaded != 1 || sim->scn.npolys == 0u)
    return 1;
  float fy;
  return swat3_sim_find_floor_y(sim, p.x, p.y + 20.f, p.z, &fy) && fabsf(fy - p.y) <= 24.f;
}

static int mp_grid_reachable(const struct swat3_sim *sim, struct swat3_vec3 anchor,
                             struct swat3_vec3 target)
{
  static const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  struct mp_grid_node {
    struct swat3_vec3 pos;
    int gx, gy, gz;
    float g;
    double f;
    uint8_t closed;
  };
  if (!mp_finite_pos(anchor) || !mp_finite_pos(target))
    return 0;
  struct swat3_vec3 direct = mp_floor_pos(sim, anchor);
  if (!mp_finite_pos(direct))
    return 0;
  const struct swat3_vec3 start = direct;
  const double dx = (double)target.x - direct.x, dy = (double)target.y - direct.y;
  const double dz = (double)target.z - direct.z;
  const double horizontal_distance = hypot(dx, dz);
  const double distance = hypot(horizontal_distance, dy);
  if (!isfinite(distance) || distance > 16384.0)
    return 0;
  const int steps = horizontal_distance == 0.0 ? 1 :
                    (int)fmin(512.0, ceil(horizontal_distance / 24.0));
  for (int i = 0; i < steps; i++) {
    struct swat3_vec3 step = direct;
    const double tx = (double)target.x - direct.x, ty = (double)target.y - direct.y;
    const double tz = (double)target.z - direct.z;
    if (fabs(ty) <= 48.0 && hypot(hypot(tx, tz), ty) <= 48.0 &&
        swat3_sim_walk_ai(sim, &step, target.x - direct.x, target.z - direct.z, 36.f) &&
        fabs((double)step.y - target.y) <= 16.0)
      return 1;
    if (horizontal_distance == 0.0)
      break;
    const double length = fmin(24.0, horizontal_distance - i * 24.0);
    if (!swat3_sim_walk_ai(sim, &direct, (float)(dx / horizontal_distance * length),
                           (float)(dz / horizontal_distance * length), 36.f) ||
        !mp_finite_pos(direct))
      break;
  }

  struct mp_grid_node queue[512] = {{start, 0, (int)floor(fmax(-1e6, fmin(1e6, (double)start.y / 48.0))),
                                     0, 0.f, distance, 0u}};
  int tail = 1;
  for (int expanded = 0; expanded < 512; expanded++) {
    int best = -1;
    for (int j = 0; j < tail; j++) {
      if (!queue[j].closed && (best < 0 || queue[j].f < queue[best].f))
        best = j;
    }
    if (best < 0)
      break;
    queue[best].closed = 1u;
    const struct mp_grid_node cur = queue[best];
    const struct swat3_vec3 eye_cur = {cur.pos.x, cur.pos.y + 42.f, cur.pos.z};
    struct swat3_vec3 step = cur.pos;
    const double tx = (double)target.x - cur.pos.x, ty = (double)target.y - cur.pos.y;
    const double tz = (double)target.z - cur.pos.z;
    if (fabs(ty) <= 48.0 && hypot(hypot(tx, tz), ty) <= 48.0 &&
        swat3_sim_walk_ai(sim, &step, target.x - cur.pos.x, target.z - cur.pos.z, 36.f) &&
        fabs((double)step.y - target.y) <= 16.0)
      return 1;
    for (int i = 0; i < 4; i++) {
      const int gx = cur.gx + dirs[i][0], gz = cur.gz + dirs[i][1];
      const float g = cur.g + 32.f;
      struct swat3_vec3 next = cur.pos;
      if (!swat3_sim_walk_ai(sim, &next, 32.f * dirs[i][0], 32.f * dirs[i][1], 36.f) ||
          !mp_finite_pos(next))
        continue;
      const int gy = (int)floor(fmax(-1e6, fmin(1e6, (double)next.y / 48.0)));
      int node = -1;
      for (int j = 0; j < tail; j++) {
        if (queue[j].gx == gx && queue[j].gy == gy && queue[j].gz == gz) {
          node = j;
          break;
        }
      }
      if ((node >= 0 && g >= queue[node].g) || (node < 0 && tail >= 512))
        continue;
      const struct swat3_vec3 eye_next = {next.x, next.y + 42.f, next.z};
      if (!swat3_sim_segment_blocked_by_wall(sim, eye_cur, eye_next)) {
        const double tx = (double)target.x - next.x, ty = (double)target.y - next.y;
        const double tz = (double)target.z - next.z;
        if (node < 0)
          node = tail++;
        queue[node] = (struct mp_grid_node){next, gx, gy, gz, g,
                                          g + hypot(hypot(tx, tz), ty), 0u};
      }
    }
  }
  return 0;
}

static int mp_portal_traversable(const struct swat3_sim *sim,
                                 const struct swat3_sa_portal *portal)
{
  if (portal->door_idx < 0 || (size_t)portal->door_idx >= sim->ndoors)
    return 1;
  const struct swat3_door *d = &sim->doors[portal->door_idx];
  return !(!d->breached && !swat3_door_is_deleted(d) && fabsf(d->open_deg) < 25.f &&
           (swat3_door_is_trigger_only(d) ||
            ((d->door_flags & SWAT3_DOOR_SLIDING) &&
             (d->locked || (d->door_flags & SWAT3_DOOR_WEDGED)))));
}

static void mp_reachable_cells(const struct swat3_sim *sim, int anchor_cell,
                               uint8_t reachable[SWAT3_SA_MAX_CELLS])
{
  const struct swat3_sa_world *sa = &sim->sa;
  int queue[SWAT3_SA_MAX_CELLS] = {anchor_cell};
  int tail = 1;
  reachable[anchor_cell] = 1u;
  for (int head = 0; head < tail; head++) {
    const int cell = queue[head];
    for (int i = 0; i < sa->nportals; i++) {
      const struct swat3_sa_portal *portal = &sa->portals[i];
      if (!mp_portal_traversable(sim, portal))
        continue;
      const int next = portal->cell_a == cell ? portal->cell_b
                     : portal->cell_b == cell ? portal->cell_a : -1;
      if (next >= 0 && next < sa->ncells && !reachable[next]) {
        reachable[next] = 1u;
        queue[tail++] = next;
      }
    }
  }
}

static int mp_portal_side_pos(const struct swat3_sim *sim,
                              const struct swat3_sa_portal *portal, int cell,
                              struct swat3_vec3 *out)
{
  const struct swat3_vec3 center = sim->sa.cells[cell].center;
  const float dx = center.x - portal->pos.x, dz = center.z - portal->pos.z;
  const float length = hypotf(dx, dz);
  const float x = length > 0.f ? dx / length : 0.f;
  const float z = length > 0.f ? dz / length : 0.f;
  const float offsets[][2] = {
    {0.f, 0.f}, {16.f * x, 16.f * z},
    {24.f, 0.f}, {-24.f, 0.f}, {0.f, 24.f}, {0.f, -24.f},
    {32.f * x, 32.f * z},
    {24.f, 24.f}, {-24.f, 24.f}, {24.f, -24.f}, {-24.f, -24.f},
    {40.f, 0.f}, {-40.f, 0.f}, {0.f, 40.f}, {0.f, -40.f},
    {48.f * x, 48.f * z},
    {40.f, 40.f}, {-40.f, 40.f}, {40.f, -40.f}, {-40.f, -40.f}
  };
  for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
    struct swat3_vec3 cand = {portal->pos.x + offsets[i][0], portal->pos.y,
                             portal->pos.z + offsets[i][1]};
    cand = mp_floor_pos(sim, cand);
    if (swat3_sim_walk_ai(sim, &cand, 0.f, 0.f, 0.f) && mp_has_floor(sim, cand) &&
        swat3_sa_cell_at(&sim->sa, cand) == cell) {
      *out = cand;
      return 1;
    }
  }
  return 0;
}

static int mp_portal_crossing_walkable(const struct swat3_sim *sim,
                                       const struct swat3_sa_portal *portal,
                                       struct swat3_vec3 from, struct swat3_vec3 to)
{
  const int closed_door = portal->door_idx >= 0 && (size_t)portal->door_idx < sim->ndoors &&
                          !sim->doors[portal->door_idx].breached &&
                          !swat3_door_is_deleted(&sim->doors[portal->door_idx]) &&
                          fabsf(sim->doors[portal->door_idx].open_deg) < 25.f;
  const float height_diff = fabsf(to.y - from.y);
  if (!closed_door)
    return mp_grid_reachable(sim, from, to) &&
           (height_diff <= 15.f || mp_grid_reachable(sim, to, from));

  if (height_diff > 15.f || mp_dist2(from, to) > 96.f * 96.f ||
      swat3_sim_segment_blocked_by_wall(sim, from, to))
    return 0;

  float fy;
  if (swat3_sim_find_floor_y(sim, from.x, from.y + 20.f, from.z, &fy)) {
    const struct swat3_vec3 mid = {0.5f * (from.x + to.x), fmaxf(from.y, to.y),
                                  0.5f * (from.z + to.z)};
    float my;
    return swat3_sim_find_floor_y(sim, mid.x, mid.y + 20.f, mid.z, &my) &&
           fabsf(my - from.y) <= 15.f && fabsf(my - to.y) <= 15.f;
  }
  return 1;
}

static int mp_portals_reachable(const struct swat3_sim *sim, int anchor_cell,
                                struct swat3_vec3 anchor, int target_cell,
                                struct swat3_vec3 target)
{
  const struct swat3_sa_world *sa = &sim->sa;
  /* The start plus one entry per portal direction bounds the queue. */
  struct mp_portal_entry {
    int cell;
    struct swat3_vec3 pos;
  } queue[2 * SWAT3_SA_MAX_PORTALS + 1] = {{anchor_cell, mp_floor_pos(sim, anchor)}};
  uint8_t visited[SWAT3_SA_MAX_PORTALS][2] = {{0}};
  int tail = 1;
  for (int head = 0; head < tail; head++) {
    const struct mp_portal_entry cur = queue[head];
    if (head > 0 && cur.cell == target_cell && mp_grid_reachable(sim, cur.pos, target))
      return 1;
    for (int i = 0; i < sa->nportals; i++) {
      const struct swat3_sa_portal *portal = &sa->portals[i];
      const int side = portal->cell_a == cur.cell ? 0 : portal->cell_b == cur.cell ? 1 : -1;
      if (side < 0 || visited[i][side] || !mp_portal_traversable(sim, portal))
        continue;
      const int next = side == 0 ? portal->cell_b : portal->cell_a;
      struct swat3_vec3 exit_pos, entry_pos;
      if (next >= 0 && next < sa->ncells &&
          mp_portal_side_pos(sim, portal, cur.cell, &exit_pos) &&
          mp_portal_side_pos(sim, portal, next, &entry_pos) &&
          mp_grid_reachable(sim, cur.pos, exit_pos) &&
          mp_portal_crossing_walkable(sim, portal, exit_pos, entry_pos)) {
        visited[i][side] = 1u;
        queue[tail++] = (struct mp_portal_entry){next, entry_pos};
      }
    }
  }
  return 0;
}

static int mp_pos_reachable(const struct swat3_sim *sim, int anchor_cell,
                            struct swat3_vec3 anchor,
                            const uint8_t reachable[SWAT3_SA_MAX_CELLS],
                            struct swat3_vec3 target)
{
  if (mp_grid_reachable(sim, anchor, target))
    return 1;
  if (anchor_cell < 0)
    return 0;
  const int cell = swat3_sa_cell_at(&sim->sa, target);
  if (cell < 0 || (reachable && !reachable[cell]))
    return 0;
  return mp_portals_reachable(sim, anchor_cell, anchor, cell, target);
}

static int mp_authored_pos_playable(const struct swat3_sim *sim, struct swat3_vec3 p,
                                    struct swat3_vec3 anchor, float max_dist)
{
  static const float offsets[][2] = {
    {0.f, 0.f},
    {32.f, 0.f}, {-32.f, 0.f}, {0.f, 32.f}, {0.f, -32.f},
    {22.f, 22.f}, {-22.f, 22.f}, {22.f, -22.f}, {-22.f, -22.f},
    {60.f, 0.f}, {-60.f, 0.f}, {0.f, 60.f}, {0.f, -60.f},
    {44.f, 44.f}, {-44.f, 44.f}, {44.f, -44.f}, {-44.f, -44.f},
    {76.f, 0.f}, {-76.f, 0.f}, {0.f, 76.f}, {0.f, -76.f},
    {56.f, 56.f}, {-56.f, 56.f}, {56.f, -56.f}, {-56.f, -56.f},
    {88.f, 0.f}, {-88.f, 0.f}, {0.f, 88.f}, {0.f, -88.f},
    {64.f, 64.f}, {-64.f, 64.f}, {64.f, -64.f}, {-64.f, -64.f}
  };
  if (!mp_finite_pos(p))
    return 0;
  const int anchor_cell = sim->sa.ncells > 0 && sim->sa.nportals > 0
                            ? swat3_sa_cell_at(&sim->sa, anchor) : -1;
  for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
    if (offsets[i][0] * offsets[i][0] + offsets[i][1] * offsets[i][1] >
        max_dist * max_dist)
      continue;
    struct swat3_vec3 chk = p;
    chk.x += offsets[i][0];
    chk.z += offsets[i][1];
    chk = mp_floor_pos(sim, chk);
    if (swat3_sim_walk_ai(sim, &chk, 0.f, 0.f, 0.f) && mp_has_floor(sim, chk) &&
        mp_can_interact(sim, chk, p, max_dist)) {
      if (mp_pos_reachable(sim, anchor_cell, anchor, NULL, chk))
        return 1;
    }
  }
  return 0;
}

#define MP_MAX_TEAM_STARTS 16

struct mp_team_start {
  struct swat3_vec3 pos;
  float yaw;
  uint32_t used_offsets;
};

static void mp_collect_team_starts(const struct swat3_sim *sim,
                                   struct mp_team_start starts[2][MP_MAX_TEAM_STARTS],
                                   int nstarts[2])
{
  for (uint32_t i = 0; i < sim->scn.nentities; i++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[i];
    if (!mp_ieq(swat3_scn_ent_get(ent, "classname"), "mp_team_start"))
      continue;
    const char *side = swat3_scn_ent_get(ent, "team");
    const int team = mp_ieq(side, "0") ? 0 : mp_ieq(side, "1") ? 1 : -1;
    struct swat3_vec3 pos;
    if (team < 0 || nstarts[team] >= MP_MAX_TEAM_STARTS || !mp_entity_pos(ent, &pos))
      continue;
    const char *angle = swat3_scn_ent_get(ent, "angle");
    float degrees = angle ? strtof(angle, NULL) : 0.f;
    starts[team][nstarts[team]++] = (struct mp_team_start){
      mp_floor_pos(sim, pos), isfinite(degrees) ? degrees * 0.01745329252f : 0.f, 0u
    };
  }
}

static int mp_spawn_overlaps(struct swat3_vec3 pos,
                             const struct swat3_vec3 *assigned, int nassigned)
{
  for (int i = 0; i < nassigned; i++) {
    const float dx = pos.x - assigned[i].x, dz = pos.z - assigned[i].z;
    if (dx * dx + dz * dz < 24.f * 24.f && fabsf(pos.y - assigned[i].y) <= 48.f)
      return 1;
  }
  return 0;
}

static int mp_team_start_pos(const struct swat3_sim *sim,
                             struct mp_team_start *starts, int count,
                             int primary, const struct swat3_vec3 *assigned,
                             int nassigned, struct swat3_vec3 *out, float *out_yaw)
{
  for (int cluster = 0; cluster < count; cluster++) {
    struct mp_team_start *start = &starts[(primary + cluster) % count];
    struct swat3_vec3 base = start->pos;
    if (swat3_sim_walk_ai(sim, &base, 0.f, 0.f, 0.f) &&
        !mp_spawn_overlaps(base, assigned, nassigned)) {
      *out = base;
      *out_yaw = start->yaw;
      return 1;
    }
  }

  static const float offsets[16][2] = {
    {24.f, 0.f}, {-24.f, 0.f}, {0.f, 24.f}, {0.f, -24.f},
    {17.f, 17.f}, {-17.f, 17.f}, {17.f, -17.f}, {-17.f, -17.f},
    {44.f, 0.f}, {-44.f, 0.f}, {0.f, 44.f}, {0.f, -44.f},
    {31.f, 31.f}, {-31.f, 31.f}, {31.f, -31.f}, {-31.f, -31.f}
  };
  for (int cluster = 0; cluster < count; cluster++) {
    struct mp_team_start *start = &starts[(primary + cluster) % count];
    for (int i = 0; i < 16; i++) {
      const uint32_t bit = 1u << i;
      struct swat3_vec3 cand = start->pos;
      /* Check entry into props as well as standing at the destination. */
      if ((start->used_offsets & bit) ||
          !swat3_sim_walk_ai(sim, &cand, offsets[i][0], offsets[i][1], 0.f) ||
          !swat3_sim_walk_ai(sim, &cand, 0.f, 0.f, 0.f) ||
          swat3_sim_segment_blocked_by_wall(sim, start->pos, cand) ||
          !swat3_sim_wall_clearance_ok(sim, start->pos, cand, 12.f) ||
          mp_spawn_overlaps(cand, assigned, nassigned))
        continue;
      start->used_offsets |= bit;
      *out_yaw = start->yaw;
      *out = cand;
      return 1;
    }
  }
  return 0;
}

static float mp_fallback_separation(struct swat3_vec3 pos, float d_anchor,
                                    const struct swat3_vec3 *placed, int count,
                                    float min_placed_dist2)
{
  float separation = d_anchor;
  for (int j = 0; j < count; j++) {
    const float d_placed = mp_dist2(pos, placed[j]);
    if (!(d_placed >= min_placed_dist2))
      return -1.f;
    separation = fminf(separation, d_placed);
  }
  return separation;
}

/* Maximize separation from the anchor and any objectives already placed. */
static int mp_fallback_pos(const struct swat3_sim *sim,
                           struct swat3_vec3 anchor, float min_anchor_dist,
                           const struct swat3_vec3 *placed, int count,
                           float min_placed_dist, int spawn_spacing, struct swat3_vec3 *out)
{
  const struct swat3_sa_world *sa = &sim->sa;
  const int anchor_cell = swat3_sa_cell_at(sa, anchor);
  const int use_portals = anchor_cell >= 0 && sa->nportals > 0;
  uint8_t reachable[SWAT3_SA_MAX_CELLS] = {0};
  if (use_portals)
    mp_reachable_cells(sim, anchor_cell, reachable);

  const float min_anchor_dist2 = min_anchor_dist * min_anchor_dist;
  const float min_placed_dist2 = min_placed_dist * min_placed_dist;
  struct swat3_vec3 best = anchor;
  float separation = -1.f;
  int best_far = 0;
  for (int pass = 0; pass < (spawn_spacing ? 1 : 2); pass++) {
    for (int i = 0; i < sa->ncells; i++) {
      struct swat3_vec3 p = sa->cells[i].center;
      if ((use_portals && !reachable[i]) || !mp_finite_pos(p))
        continue;
      p = mp_floor_pos(sim, p);
      if (!swat3_sim_walk_ai(sim, &p, 0.f, 0.f, 0.f) || !mp_has_floor(sim, p))
        continue;
      if (spawn_spacing && mp_spawn_overlaps(p, placed, count))
        continue;
      if (!mp_pos_reachable(sim, use_portals ? anchor_cell : -1, anchor,
                            use_portals ? reachable : NULL, p))
        continue;
      const float d_anchor = mp_dist2(p, anchor);
      if (!(d_anchor > 0.f && d_anchor >= min_anchor_dist2))
        continue;
      const float d = mp_fallback_separation(p, d_anchor, placed, count, min_placed_dist2);
      if (d < 0.f)
        continue;
      if (!spawn_spacing && pass == 0 && (d_anchor < 128.f * 128.f || d < 64.f * 64.f))
        continue;
      const int far = d_anchor > 96.f * 96.f;
      if (spawn_spacing ? (separation < 0.f || d_anchor < separation) :
          ((pass == 1 && far > best_far) || (far == best_far && d > separation) ||
           (pass == 0 && d > separation))) {
        best = p;
        separation = spawn_spacing ? d_anchor : d;
        best_far = far;
      }
    }
    static const float offsets[][2] = {
      {320.f, 0.f}, {-320.f, 0.f}, {0.f, 320.f}, {0.f, -320.f},
      {220.f, 0.f}, {-220.f, 0.f}, {0.f, 220.f}, {0.f, -220.f},
      {160.f, 0.f}, {-160.f, 0.f}, {0.f, 160.f}, {0.f, -160.f},
      {112.f, 0.f}, {-112.f, 0.f}, {0.f, 112.f}, {0.f, -112.f},
      {112.f, 112.f}, {-112.f, 112.f}, {112.f, -112.f}, {-112.f, -112.f},
      {64.f, 0.f}, {-64.f, 0.f}, {0.f, 64.f}, {0.f, -64.f},
      {32.f, 0.f}, {-32.f, 0.f}, {0.f, 32.f}, {0.f, -32.f},
      {16.f, 0.f}, {-16.f, 0.f}, {0.f, 16.f}, {0.f, -16.f}
    };
    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
      if (!spawn_spacing && pass == 0 && i >= 20u)
        break;
      struct swat3_vec3 cand = anchor;
      cand.x += offsets[i][0];
      cand.z += offsets[i][1];
      cand = mp_floor_pos(sim, cand);
      if (!swat3_sim_walk_ai(sim, &cand, 0.f, 0.f, 0.f) || !mp_has_floor(sim, cand))
        continue;
      if (spawn_spacing && mp_spawn_overlaps(cand, placed, count))
        continue;
      if (!mp_pos_reachable(sim, use_portals ? anchor_cell : -1, anchor,
                            use_portals ? reachable : NULL, cand))
        continue;
      const float d_anchor = mp_dist2(cand, anchor);
      if (!(d_anchor > 0.f && d_anchor >= min_anchor_dist2))
        continue;
      const float d = mp_fallback_separation(cand, d_anchor, placed, count, min_placed_dist2);
      if (d < 0.f)
        continue;
      if (!spawn_spacing && pass == 0 && (d_anchor < 128.f * 128.f || d < 64.f * 64.f))
        continue;
      const int far = d_anchor > 96.f * 96.f;
      if (spawn_spacing ? (separation < 0.f || d_anchor < separation) :
          ((pass == 1 && far > best_far) || (far == best_far && d > separation) ||
           (pass == 0 && d > separation))) {
        best = cand;
        separation = spawn_spacing ? d_anchor : d;
        best_far = far;
      }
    }
    if (separation >= 0.f)
      break;
  }
  if (separation < 0.f)
    return -1;
  *out = best;
  return 0;
}

static int mp_fallback_pair(const struct swat3_sim *sim, struct swat3_vec3 anchor,
                            float min_sep, struct swat3_vec3 *out_a,
                            struct swat3_vec3 *out_b)
{
  if (mp_fallback_pos(sim, anchor, 0.f, NULL, 0, 0.f, 0, out_a) == 0) {
    if ((mp_fallback_pos(sim, *out_a, min_sep, out_a, 1, min_sep, 0, out_b) == 0 &&
         mp_authored_pos_playable(sim, *out_b, anchor, 96.f)) ||
        (mp_fallback_pos(sim, anchor, 0.f, out_a, 1, min_sep, 0, out_b) == 0 &&
         mp_authored_pos_playable(sim, *out_b, *out_a, 96.f)))
      return 0;
  }

  const struct swat3_sa_world *sa = &sim->sa;
  const int anchor_cell = sa->ncells > 0 ? swat3_sa_cell_at(sa, anchor) : -1;
  const int use_portals = anchor_cell >= 0 && sa->nportals > 0;
  uint8_t reachable[SWAT3_SA_MAX_CELLS] = {0};
  struct swat3_vec3 candidates[SWAT3_SA_MAX_CELLS];
  int count = 0;
  if (use_portals)
    mp_reachable_cells(sim, anchor_cell, reachable);
  for (int i = 0; i < sa->ncells; i++) {
    struct swat3_vec3 p = sa->cells[i].center;
    if ((use_portals && !reachable[i]) || !mp_finite_pos(p))
      continue;
    p = mp_floor_pos(sim, p);
    if (!swat3_sim_walk_ai(sim, &p, 0.f, 0.f, 0.f) || !mp_has_floor(sim, p))
      continue;
    if (!mp_pos_reachable(sim, use_portals ? anchor_cell : -1, anchor,
                          use_portals ? reachable : NULL, p)) {
      continue;
    }
    for (int j = 0; j < count; j++) {
      if (mp_dist2(candidates[j], p) >= min_sep * min_sep) {
        if (mp_authored_pos_playable(sim, p, candidates[j], 96.f)) {
          *out_a = candidates[j];
          *out_b = p;
          return 0;
        }
        if (mp_authored_pos_playable(sim, candidates[j], p, 96.f)) {
          *out_a = p;
          *out_b = candidates[j];
          return 0;
        }
      }
    }
    candidates[count++] = p;
  }
  return -1;
}

static int configure_swat4_objectives(const struct swat3_sim *sim,
                                      enum swat3_sim_mp_mode mode,
                                      const struct swat3_vec3 spawn_pos[10],
                                      int half,
                                      uint32_t *rng, struct swat4_mp_obj_state *obj)
{
  if (mode == SWAT3_SIM_MP_BARRICADED_SUSPECTS)
    return 0;
  if (mode == SWAT3_SIM_MP_VIP_ESCORT) {
    obj->vip_state = SWAT4_MP_VIP_FREE;
  } else if (mode == SWAT3_SIM_MP_SMASH_AND_GRAB) {
    obj->arrest_deduct_s = SWAT4_MP_ARREST_DEDUCT_S;
  }
  int have_goal = 0, have_case = 0;
  struct swat3_vec3 cases[32], goals[32];
  int ncases = 0, ngoals = 0;
  const struct swat3_vec3 anchor = spawn_pos[mode == SWAT3_SIM_MP_SMASH_AND_GRAB ? half :
                                            (mode == SWAT3_SIM_MP_VIP_ESCORT ? obj->vip_slot : 0)];
  uint32_t seen = 0;
  for (uint32_t i = 0; i < sim->scn.nentities; i++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[i];
    const char *name = swat3_scn_ent_get(ent, "classname");
    struct swat3_vec3 p;
    if (mode == SWAT3_SIM_MP_RAPID_DEPLOYMENT) {
      if (!mp_ieq(name, "mp_bomb_spawn") || !mp_entity_pos(ent, &p) ||
          !mp_authored_pos_playable(sim, p, anchor, 96.f))
        continue;
      /* Reservoir sampling keeps every spawn eligible with bounded storage. */
      uint32_t b = seen++;
      if (b >= SWAT3_MP_MAX_BOMBS)
        b = mp_rng(rng) % seen;
      if (b < SWAT3_MP_MAX_BOMBS)
        obj->bomb_pos[b] = p;
    } else if (mode == SWAT3_SIM_MP_VIP_ESCORT && !have_goal &&
               mp_ieq(name, "mp_vip_goal")) {
      if (mp_entity_pos(ent, &p) && mp_authored_pos_playable(sim, p, anchor, 96.f) &&
          mp_dist2(p, spawn_pos[obj->vip_slot]) >= 104.f * 104.f) {
        obj->goal_pos = p;
        have_goal = 1;
      }
    } else if (mode == SWAT3_SIM_MP_SMASH_AND_GRAB &&
               ((ncases < 32 && mp_ieq(name, "mp_case_spawn")) ||
                (ngoals < 32 && mp_ieq(name, "mp_case_goal"))) &&
               mp_entity_pos(ent, &p) &&
               mp_authored_pos_playable(sim, p, anchor,
                                        mp_ieq(name, "mp_case_spawn") ? 80.f : 96.f)) {
      if (ncases < 32 && mp_ieq(name, "mp_case_spawn"))
        cases[ncases++] = p;
      else if (ngoals < 32 && mp_ieq(name, "mp_case_goal"))
        goals[ngoals++] = p;
    }
  }
  if (mode == SWAT3_SIM_MP_RAPID_DEPLOYMENT) {
    obj->nbombs = (uint8_t)(seen > SWAT3_MP_MAX_BOMBS ? SWAT3_MP_MAX_BOMBS : seen);
    if (!seen) {
      obj->nbombs = 3u;
      for (int b = 0; b < obj->nbombs; b++)
        if (mp_fallback_pos(sim, spawn_pos[0], 0.f, obj->bomb_pos, b, 48.f,
                            0, &obj->bomb_pos[b]) != 0)
          return -1;
    }
  } else if (mode == SWAT3_SIM_MP_VIP_ESCORT) {
    if (!have_goal &&
        mp_fallback_pos(sim, spawn_pos[obj->vip_slot], 104.f, NULL, 0, 0.f,
                        0, &obj->goal_pos) != 0)
      return -1;
  } else {
    for (int i = 0; i < ncases && !have_case; i++) {
      for (int j = 0; j < ngoals; j++) {
        if (mp_dist2(cases[i], goals[j]) >= 184.f * 184.f &&
            mp_authored_pos_playable(sim, goals[j], cases[i], 96.f)) {
          obj->case_pos = cases[i];
          obj->goal_pos = goals[j];
          have_case = have_goal = 1;
          break;
        }
      }
    }
    for (int i = 0; i < ncases && !have_case; i++) {
      if (mp_fallback_pos(sim, cases[i], 184.f, &cases[i], 1, 184.f,
                          0, &obj->goal_pos) == 0) {
        obj->case_pos = cases[i];
        have_case = have_goal = 1;
      }
    }
    for (int j = 0; j < ngoals && !have_case; j++) {
      if (mp_fallback_pos(sim, anchor, 0.f, &goals[j], 1, 184.f,
                          0, &obj->case_pos) == 0 &&
          mp_authored_pos_playable(sim, goals[j], obj->case_pos, 96.f)) {
        obj->goal_pos = goals[j];
        have_case = have_goal = 1;
      }
    }
    if (!have_case &&
        mp_fallback_pair(sim, anchor, 184.f, &obj->case_pos, &obj->goal_pos) != 0)
      return -1;
    obj->case_home_pos = obj->case_pos;
  }
  return 0;
}

static int mp_config_slot_team(enum swat3_sim_mp_mode gamemode, int max_players, int slot)
{
  if (!swat3_mp_is_team_mode(gamemode))
    return 0;
  if (gamemode == SWAT3_SIM_MP_VIP_ESCORT && max_players == 3)
    return slot == 1 ? 1 : 0;
  return slot >= max_players / 2 ? 1 : 0;
}

int swat3_mp_configure(struct swat3_sim *sim, enum swat3_sim_mp_mode gamemode,
                       int max_players, int16_t max_score, uint16_t time_limit_s,
                       uint8_t max_lives, uint8_t flags)
{
  if (!sim || !sim->loaded || !sim->mp_cat || (unsigned)gamemode >= SWAT3_SIM_MP_MODE_COUNT)
    return -1;
  if (max_players < 2) max_players = 2;
  if (gamemode == SWAT3_SIM_MP_VIP_ESCORT && max_players < 3) max_players = 3;
  if (max_players > 10) max_players = 10;

  /* Slot preparation can activate officers before discovering a full NPC pool. */
  size_t available = SWAT3_MAX_NPCS - sim->nnpcs;
  for (size_t i = 0; i < sim->nnpcs; i++)
    available += sim->npcs[i].role == SWAT3_ROLE_OFFICER;
  if (available < (size_t)(max_players - 1))
    return -1;

  const int swat4_mode = swat3_mp_is_swat4_mode(gamemode);
  struct mp_team_start starts[2][MP_MAX_TEAM_STARTS];
  int nstarts[2] = {0};
  if (swat4_mode)
    mp_collect_team_starts(sim, starts, nstarts);

  struct swat3_vec3 spawn_pos[10] = {sim->player.pos};
  float spawn_yaw[10] = {sim->player.yaw_rad};
  int has_spawn[10] = {0};
  struct swat3_vec3 assigned[10];
  int nassigned = 0;
  int first_team1 = max_players / 2;
  for (int s = 0; s < max_players; s++) {
    if (mp_config_slot_team(gamemode, max_players, s) == 1) {
      first_team1 = s;
      break;
    }
  }
  if (swat4_mode && (nstarts[0] == 0 || nstarts[1] == 0)) {
    struct swat3_sim *preview = malloc(sizeof *preview);
    if (!preview)
      return -1;
    memcpy(preview, sim, sizeof *preview);
    preview->vfs = NULL;
    const int prepared = swat3_sim_prepare_mp_slots(preview, max_players);
    if (prepared == 0) {
      for (int s = 0; s < max_players; s++) {
        const int team = mp_config_slot_team(gamemode, max_players, s);
        if (nstarts[team] == 0) {
          spawn_pos[s] = mp_slot_pos(preview, s);
          assigned[nassigned++] = spawn_pos[s];
        }
      }
    }
    free(preview);
    if (prepared != 0)
      return -1;
  }
  int team_seen[2] = {0};
  for (int s = 0; s < max_players; s++) {
    const int team = mp_config_slot_team(gamemode, max_players, s);
    const int team_idx = team_seen[team]++;
    const int count = nstarts[team];
    if (count > 0) {
      const int primary = team_idx % count;
      if (!mp_team_start_pos(sim, starts[team], count, primary,
                             assigned, nassigned, &spawn_pos[s], &spawn_yaw[s])) {
        int found = 0;
        for (int i = 0; i < count; i++) {
          const int index = (primary + i) % count;
          if (mp_fallback_pos(sim, starts[team][index].pos, 0.f, assigned, nassigned,
                              24.f, 1, &spawn_pos[s]) == 0) {
            spawn_yaw[s] = starts[team][index].yaw;
            found = 1;
            break;
          }
        }
        if (!found)
          return -1;
      }
      assigned[nassigned++] = spawn_pos[s];
      has_spawn[s] = 1;
    }
  }

  uint32_t rng_copy = sim->rng_state;
  struct swat4_mp_obj_state next_obj = {
    .winner_team = 0xffu, .vip_slot = 0xffu, .case_carrier = 0xffu
  };
  if (gamemode == SWAT3_SIM_MP_VIP_ESCORT) {
    int human_swat[10];
    int n_human_swat = 0;
    /* Slot 0 hosts initially; connected SWAT clients persist across redeploys and inherit VIP on disconnect. */
    for (int s = 0; s < max_players; s++) {
      if (mp_config_slot_team(gamemode, max_players, s) == 0 && mp_slot_human(sim, s)) {
        human_swat[n_human_swat++] = s;
      }
    }
    next_obj.vip_slot = (uint8_t)human_swat[mp_rng(&rng_copy) % n_human_swat];
  }
  if (swat4_mode && configure_swat4_objectives(sim, gamemode, spawn_pos, first_team1, &rng_copy, &next_obj) != 0)
    return -1;
  if (swat3_sim_prepare_mp_slots(sim, max_players) != 0)
    return -1;

  sim->rng_state = rng_copy;
  memset(&sim->mp, 0, sizeof sim->mp);
  sim->mp.gamemode = (uint8_t)gamemode;
  sim->mp.flags = (uint8_t)(flags & ~SWAT3_MP_FLAG_MATCH_OVER);
  sim->mp.max_lives = max_lives;
  sim->mp.winner_slot = 0xffu;
  sim->mp.obj = next_obj;
  sim->mp.max_score = max_score < 0 ? 0 : max_score;
  sim->mp.time_limit_s = time_limit_s;
  if (time_limit_s == 0u &&
      (swat3_mp_is_timed_objective_mode(gamemode) ||
       (gamemode == SWAT3_SIM_MP_BARRICADED_SUSPECTS && sim->mp.max_score == 0)))
    sim->mp.time_limit_s = SWAT4_MP_DEFAULT_TIME_LIMIT_S;
  sim->mp.active_slots = (uint8_t)max_players;

  for (int s = 0; s < max_players; s++) {
    struct swat3_mp_slot_state *st = &sim->mp.slots[s];
    st->team = (uint8_t)mp_config_slot_team(gamemode, max_players, s);
    int want_good = st->team == 0u;
    st->model_idx = (uint8_t)mp_pick_first_model_for_side(sim->mp_cat, want_good, s);
    st->lives_left = (gamemode == SWAT3_SIM_MP_LAST_MAN_STANDING)
                   ? (uint8_t)(max_lives >= 250u ? 250u : (max_lives + 1u))
                   : 0u;
    (void)swat3_mp_apply_slot_model(sim, s, st->model_idx);
    if (has_spawn[s]) {
      struct swat3_npc *npc = mp_slot_npc(sim, s);
      if (s == 0) {
        sim->player.pos = spawn_pos[s];
        sim->player.yaw_rad = spawn_yaw[s];
      } else if (npc) {
        npc->pos = spawn_pos[s];
        npc->yaw_rad = spawn_yaw[s];
      }
    }
  }
  return 0;
}

static void adjust_slot_hp(struct swat3_sim *sim, int slot, int delta)
{
  if (!sim || slot < 0 || slot >= 10)
    return;
  if (slot == 0) {
    int hp = sim->player.health + delta;
    if (hp > 100) hp = 100;
    if (hp < 0) hp = 0;
    sim->player.health = hp;
    return;
  }
  struct swat3_npc *n = mp_slot_npc(sim, slot);
  if (!n || n->state == SWAT3_NPC_INCAPACITATED)
    return;
  int hp = n->health + delta;
  if (hp > 100) hp = 100;
  if (hp < 0) hp = 0;
  n->health = hp;
}

static int lms_remaining_combatants(const struct swat3_sim *sim, int *out_last_slot)
{
  if (out_last_slot) *out_last_slot = -1;
  int alive_players = 0;
  for (int s = 0; s < (int)sim->mp.active_slots && s < 10; s++) {
    if (mp_slot_alive(sim, s) || sim->mp.slots[s].lives_left > 0u) {
      alive_players++;
      if (out_last_slot) *out_last_slot = s;
    }
  }
  int active_suspects = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (n->active && n->role == SWAT3_ROLE_SUSPECT && n->armed &&
        n->state != SWAT3_NPC_CUFFED && n->state != SWAT3_NPC_INCAPACITATED)
      active_suspects++;
  }
  return alive_players + active_suspects;
}

static int16_t mp_score_add(int16_t score, int16_t points)
{
  int32_t sum = (int32_t)score + (int32_t)points;
  if (sum > INT16_MAX) sum = INT16_MAX;
  if (sum < INT16_MIN) sum = INT16_MIN;
  return (int16_t)sum;
}

static void award_team_points(struct swat3_mp_state *mp, int slot, int16_t points)
{
  struct swat3_mp_slot_state *st = &mp->slots[slot];
  st->score = mp_score_add(st->score, points);
  mp->team_score[st->team] = mp_score_add(mp->team_score[st->team], points);
}

static void finish_swat4_match(struct swat3_sim *sim, uint8_t team)
{
  sim->mp.obj.winner_team = team;
  sim->mp.flags |= SWAT3_MP_FLAG_MATCH_OVER;
  sim->score.mission_complete = 1;
  sim->score.mission_failed = 0;
}

static void drop_case(struct swat3_sim *sim)
{
  struct swat3_mp_state *mp = &sim->mp;
  struct swat4_mp_obj_state *obj = &mp->obj;
  const struct swat3_vec3 p = mp_slot_pos(sim, obj->case_carrier);
  struct swat3_vec3 anchor = obj->case_home_pos;
  struct swat3_vec3 grounded = p;
  struct swat3_vec3 cand;
  struct mp_team_start starts[2][MP_MAX_TEAM_STARTS];
  int nstarts[2] = {0};
  float yaw;
  int has_anchor = 0;
  mp_collect_team_starts(sim, starts, nstarts);
  for (int i = 0; i < nstarts[1]; i++) {
    struct swat3_vec3 pos;
    if (mp_team_start_pos(sim, &starts[1][i], 1, 0, NULL, 0, &pos, &yaw) &&
        !mp_can_interact(sim, pos, obj->goal_pos, 96.f) &&
        mp_authored_pos_playable(sim, obj->goal_pos, pos, 96.f)) {
      anchor = pos;
      has_anchor = 1;
      break;
    }
  }
  for (int pass = 0; pass < 2 && !has_anchor; pass++) {
    for (int s = 0; s < (int)mp->active_slots; s++) {
      struct swat3_vec3 pos = mp_slot_pos(sim, s);
      if ((pass || s != obj->case_carrier) && mp->slots[s].team == 1u &&
          mp_slot_alive(sim, s) && swat3_sim_walk_ai(sim, &pos, 0.f, 0.f, 0.f) &&
          mp_has_floor(sim, pos) &&
          !mp_can_interact(sim, pos, obj->goal_pos, 96.f) &&
          mp_authored_pos_playable(sim, obj->goal_pos, pos, 96.f)) {
        anchor = pos;
        has_anchor = 1;
        break;
      }
    }
  }
  if (!has_anchor) {
    for (uint32_t i = 0; i < sim->scn.nentities; i++) {
      const struct swat3_scn_entity *ent = &sim->scn.entities[i];
      const char *name = swat3_scn_ent_get(ent, "classname");
      struct swat3_vec3 pos;
      if (mp_ieq(name, "mp_case_spawn") && mp_entity_pos(ent, &pos) &&
          !mp_can_interact(sim, pos, obj->goal_pos, 96.f) &&
          mp_authored_pos_playable(sim, obj->goal_pos, pos, 96.f)) {
        anchor = pos;
        has_anchor = 1;
        break;
      }
    }
  }
  if (!has_anchor) {
    struct swat3_vec3 pos;
    if ((mp_fallback_pos(sim, obj->goal_pos, 184.f, &obj->goal_pos, 1, 184.f,
                         0, &pos) == 0 &&
         !mp_can_interact(sim, pos, obj->goal_pos, 96.f) &&
         mp_authored_pos_playable(sim, obj->goal_pos, pos, 96.f)) ||
        (mp_fallback_pos(sim, obj->goal_pos, 0.f, NULL, 0, 0.f, 1, &pos) == 0 &&
         !mp_can_interact(sim, pos, obj->goal_pos, 96.f) &&
         mp_authored_pos_playable(sim, obj->goal_pos, pos, 96.f)))
      anchor = pos;
  }
  if (mp_finite_pos(p)) {
    float fy = 0.f;
    if (swat3_sim_find_floor_y(sim, p.x, p.y + 20.f, p.z, &fy))
      grounded.y = fy;
    else if (sim->scn.npolys == 0u)
      grounded.y = 0.f;
  }
  if (mp_finite_pos(p) && mp_authored_pos_playable(sim, grounded, anchor, 80.f) &&
      mp_authored_pos_playable(sim, obj->goal_pos, grounded, 96.f))
    obj->case_pos = grounded;
  else if (mp_finite_pos(grounded) &&
           mp_fallback_pos(sim, grounded, 0.f, NULL, 0, 0.f, 1, &cand) == 0 &&
           !mp_can_interact(sim, cand, obj->goal_pos, 96.f) &&
           mp_authored_pos_playable(sim, cand, anchor, 80.f) &&
           mp_authored_pos_playable(sim, obj->goal_pos, cand, 96.f))
    obj->case_pos = cand;
  else if ((mp_fallback_pos(sim, anchor, 0.f, &obj->goal_pos, 1, 184.f,
                            0, &grounded) == 0 &&
            !mp_can_interact(sim, grounded, obj->goal_pos, 96.f) &&
            mp_authored_pos_playable(sim, obj->goal_pos, grounded, 96.f)) ||
           (mp_fallback_pos(sim, anchor, 0.f, NULL, 0, 0.f, 1, &grounded) == 0 &&
            !mp_can_interact(sim, grounded, obj->goal_pos, 96.f) &&
            mp_authored_pos_playable(sim, obj->goal_pos, grounded, 96.f)))
    obj->case_pos = grounded;
  else {
    int found = 0;
    for (uint32_t i = 0; i < sim->scn.nentities; i++) {
      const struct swat3_scn_entity *ent = &sim->scn.entities[i];
      const char *name = swat3_scn_ent_get(ent, "classname");
      struct swat3_vec3 pos;
      if (mp_ieq(name, "mp_case_spawn") && mp_entity_pos(ent, &pos) &&
          !mp_can_interact(sim, pos, obj->goal_pos, 96.f) &&
          mp_authored_pos_playable(sim, pos, anchor, 80.f) &&
          mp_authored_pos_playable(sim, obj->goal_pos, pos, 96.f)) {
        obj->case_pos = pos;
        found = 1;
        break;
      }
    }
    for (int i = 0; i < nstarts[1] && !found; i++) {
      struct swat3_vec3 pos;
      starts[1][i].used_offsets = 0u;
      if (mp_team_start_pos(sim, &starts[1][i], 1, 0, NULL, 0, &pos, &yaw) &&
          !mp_can_interact(sim, pos, obj->goal_pos, 96.f) &&
          mp_authored_pos_playable(sim, pos, anchor, 80.f) &&
          mp_authored_pos_playable(sim, obj->goal_pos, pos, 96.f)) {
        obj->case_pos = pos;
        found = 1;
        break;
      }
    }
    if (!found && mp_has_floor(sim, anchor) &&
        swat3_sim_walk_ai(sim, &anchor, 0.f, 0.f, 0.f)) {
      obj->case_pos = anchor;
      found = 1;
    }
    if (!found &&
        (mp_fallback_pos(sim, obj->goal_pos, 104.f, NULL, 0, 0.f, 0, &cand) == 0 ||
         mp_fallback_pos(sim, obj->goal_pos, 0.f, NULL, 0, 0.f, 0, &cand) == 0)) {
      obj->case_pos = cand;
      found = 1;
    }
    for (int pass = 0; pass < 2 && !found; pass++) {
      for (int i = 0; i < sim->sa.ncells && !found; i++) {
        struct swat3_vec3 cell = mp_floor_pos(sim, sim->sa.cells[i].center);
        if (!mp_finite_pos(cell) || !mp_has_floor(sim, cell) ||
            !swat3_sim_walk_ai(sim, &cell, 0.f, 0.f, 0.f))
          continue;
        if (mp_fallback_pos(sim, cell, 0.f, &obj->goal_pos, 1,
                            pass == 0 ? 104.f : 0.f, 0, &cand) == 0) {
          obj->case_pos = cand;
          found = 1;
        } else if (pass != 0 || mp_dist2(cell, obj->goal_pos) >= 104.f * 104.f) {
          obj->case_pos = cell;
          found = 1;
        }
      }
    }
  }
  obj->case_carrier = 0xffu;
  swat3_sim_push_radio(sim, "Briefcase dropped!");
}

static void step_swat4_objectives(struct swat3_sim *sim)
{
  struct swat3_mp_state *mp = &sim->mp;
  struct swat4_mp_obj_state *obj = &mp->obj;
  if (mp->gamemode == SWAT3_SIM_MP_VIP_ESCORT) {
    int vip_reassigned = 0;
    if (obj->vip_state != SWAT4_MP_VIP_ESCAPED &&
        obj->vip_state != SWAT4_MP_VIP_KILLED &&
        (obj->vip_slot >= mp->active_slots || !mp_slot_human(sim, obj->vip_slot))) {
      int eligible[10];
      int n_eligible = 0;
      int near_exit[10];
      int n_near = 0;
      for (int s = 0; s < mp->active_slots; s++) {
        if (mp->slots[s].team == 0u && mp_slot_human(sim, s) && mp_slot_alive(sim, s) &&
            !mp->slots[s].respawn_ticks && !swat3_mp_slot_restrained(sim, s)) {
          const struct swat3_vec3 pos = mp_slot_pos(sim, s);
          if (mp_dist2(pos, obj->goal_pos) >= 104.f * 104.f &&
              mp_authored_pos_playable(sim, obj->goal_pos, pos, 96.f))
            eligible[n_eligible++] = s;
          else
            near_exit[n_near++] = s;
        }
      }
      if (obj->vip_state != SWAT4_MP_VIP_FREE) {
        struct swat3_npc *old_vip = mp_slot_npc(sim, obj->vip_slot);
        if (old_vip && old_vip->state == SWAT3_NPC_CUFFED)
          old_vip->state = SWAT3_NPC_IDLE;
        obj->vip_state = SWAT4_MP_VIP_FREE;
        obj->vip_hold_ticks = 0u;
      }
      obj->vip_slot = 0xffu;
      if (n_eligible > 0) {
        obj->vip_slot = (uint8_t)eligible[mp_rng(&sim->rng_state) % n_eligible];
        vip_reassigned = 1;
      } else if (n_near > 0) {
        int cand = near_exit[mp_rng(&sim->rng_state) % n_near];
        struct swat3_npc *npc = cand == 0 ? NULL : mp_slot_npc(sim, cand);
        struct mp_team_start starts[2][MP_MAX_TEAM_STARTS];
        int nstarts[2] = {0};
        struct swat3_vec3 assigned[10], new_pos;
        int nassigned = 0, found = 0;
        float new_yaw = cand == 0 ? sim->player.yaw_rad : (npc ? npc->yaw_rad : 0.f);
        for (int s = 0; s < mp->active_slots && s < 10; s++)
          if (s != cand && mp_slot_alive(sim, s) && !mp->slots[s].respawn_ticks)
            assigned[nassigned++] = mp_slot_pos(sim, s);
        mp_collect_team_starts(sim, starts, nstarts);
        for (int i = 0; i < nstarts[0] && !found; i++)
          found = mp_team_start_pos(sim, &starts[0][i], 1, 0, assigned, nassigned,
                                    &new_pos, &new_yaw) &&
                  mp_dist2(new_pos, obj->goal_pos) >= 104.f * 104.f &&
                  mp_authored_pos_playable(sim, obj->goal_pos, new_pos, 96.f);
        if (!found) {
          new_yaw = cand == 0 ? sim->player.yaw_rad : (npc ? npc->yaw_rad : 0.f);
          found = (mp_fallback_pos(sim, obj->goal_pos, 104.f, assigned, nassigned,
                                   24.f, 1, &new_pos) == 0 &&
                   mp_authored_pos_playable(sim, obj->goal_pos, new_pos, 96.f)) ||
                  (mp_fallback_pos(sim, mp_slot_pos(sim, cand), 0.f, assigned, nassigned,
                                   24.f, 1, &new_pos) == 0 &&
                   mp_dist2(new_pos, obj->goal_pos) >= 104.f * 104.f &&
                   mp_authored_pos_playable(sim, obj->goal_pos, new_pos, 96.f));
        }
        if (found && (cand == 0 || npc) &&
            mp_dist2(new_pos, obj->goal_pos) >= 104.f * 104.f &&
            mp_authored_pos_playable(sim, obj->goal_pos, new_pos, 96.f)) {
          if (cand == 0) {
            sim->player.pos = new_pos;
            sim->player.yaw_rad = new_yaw;
          } else {
            npc->pos = new_pos;
            npc->yaw_rad = new_yaw;
          }
          obj->vip_slot = (uint8_t)cand;
          vip_reassigned = 1;
        }
      }
    }
    int vip = obj->vip_slot;
    if ((obj->vip_state == SWAT4_MP_VIP_CAPTURED ||
         obj->vip_state == SWAT4_MP_VIP_EXEC_READY) && vip < mp->active_slots) {
      const struct swat3_vec3 vip_pos = mp_slot_pos(sim, vip);
      int human_rescuer = 0, suspect_guard = 0;
      for (int s = 0; s < mp->active_slots && s < 10; s++) {
        if (s != vip && mp->slots[s].team == 0u && mp_slot_human(sim, s) &&
            mp_slot_alive(sim, s) && !mp->slots[s].respawn_ticks &&
            !swat3_mp_slot_restrained(sim, s))
          human_rescuer = 1;
        if (mp->slots[s].team == 1u && mp_slot_alive(sim, s) &&
            !mp->slots[s].respawn_ticks && !swat3_mp_slot_restrained(sim, s) &&
            mp_can_interact(sim, mp_slot_pos(sim, s), vip_pos, 96.f))
          suspect_guard = 1;
      }
      if (!human_rescuer && !suspect_guard) {
        for (int s = 0; s < mp->active_slots && s < 10; s++) {
          if (s == vip || mp->slots[s].team != 0u || mp_slot_human(sim, s) ||
              !mp_slot_alive(sim, s) || mp->slots[s].respawn_ticks ||
              swat3_mp_slot_restrained(sim, s))
            continue;
          struct swat3_npc *npc = mp_slot_npc(sim, s);
          if (!npc)
            continue;
          if (mp_can_interact(sim, mp_slot_pos(sim, s), vip_pos, 96.f)) {
            (void)swat3_mp_on_use(sim, s, 1);
            break;
          }
          const float dx = vip_pos.x - npc->pos.x;
          const float dz = vip_pos.z - npc->pos.z;
          const float d = sqrtf(dx * dx + dz * dz);
          if (d > 0.f)
            (void)swat3_sim_walk_ai(sim, &npc->pos, dx / d * 4.f, dz / d * 4.f, 0.f);
        }
      }
    }
    if (obj->vip_state == SWAT4_MP_VIP_CAPTURED) {
      if (obj->vip_hold_ticks > 0u)
        obj->vip_hold_ticks--;
      if (!obj->vip_hold_ticks) {
        obj->vip_state = SWAT4_MP_VIP_EXEC_READY;
        swat3_sim_push_radio(sim, "2:00 hold complete - VIP may be executed!");
      }
    } else if (!vip_reassigned && obj->vip_state == SWAT4_MP_VIP_FREE && vip < mp->active_slots &&
               mp_slot_human(sim, vip) && mp_slot_alive(sim, vip) && mp_can_interact(sim, mp_slot_pos(sim, vip), obj->goal_pos, 96.f)) {
      award_team_points(mp, vip, 10);
      obj->vip_state = SWAT4_MP_VIP_ESCAPED;
      finish_swat4_match(sim, 0u);
    }
  } else if (mp->gamemode == SWAT3_SIM_MP_SMASH_AND_GRAB) {
    int any_human_suspect = 0;
    for (int s = 0; s < mp->active_slots; s++) {
      if (mp->slots[s].team == 1u && mp_slot_human(sim, s)) {
        any_human_suspect = 1;
        break;
      }
    }
    const int picking_up = obj->case_carrier == 0xffu;
    if (picking_up) {
      for (int s = 0; s < mp->active_slots; s++) {
        if (mp->slots[s].team == 1u && (!any_human_suspect || mp_slot_human(sim, s)) &&
            !mp->slots[s].respawn_ticks && mp_slot_alive(sim, s) &&
            mp_can_interact(sim, mp_slot_pos(sim, s), obj->case_pos, 80.f)) {
          obj->case_carrier = (uint8_t)s;
          swat3_sim_push_radio(sim, "Suspects have the briefcase!");
          break;
        }
      }
    }
    int carrier = obj->case_carrier;
    if (carrier == 0xff)
      goto done;
    if (carrier >= mp->active_slots || mp->slots[carrier].team != 1u ||
        (any_human_suspect && !mp_slot_human(sim, carrier)) || !mp_slot_alive(sim, carrier)) {
      drop_case(sim);
      goto done;
    }
    obj->case_pos = mp_slot_pos(sim, carrier);
    if (!picking_up && mp_can_interact(sim, obj->case_pos, obj->goal_pos, 96.f)) {
      award_team_points(mp, carrier, 10);
      finish_swat4_match(sim, 1u);
    }
  }
done:
  for (unsigned b = 0; b < obj->nbombs && b < SWAT3_MP_MAX_BOMBS; b++) {
    if (!(obj->bomb_defused_mask & (1u << b)) && !(obj->bomb_tick_mask & (1u << b)))
      obj->bomb_defuse_ticks[b] = 0u;
  }
  obj->bomb_tick_mask = 0u;
}

static void check_mp_victory(struct swat3_sim *sim)
{
  struct swat3_mp_state *mp = &sim->mp;
  if (mp->active_slots == 0 || (mp->flags & SWAT3_MP_FLAG_MATCH_OVER))
    return;

  const int time_expired = mp->time_limit_s > 0u && mp->match_sec >= mp->time_limit_s;
  if (swat3_mp_is_swat4_mode(mp->gamemode)) {
    if (mp->gamemode == SWAT3_SIM_MP_BARRICADED_SUSPECTS) {
      int swat = mp->team_score[0], suspects = mp->team_score[1];
      if (time_expired || (mp->max_score > 0 && (swat >= mp->max_score || suspects >= mp->max_score)))
        finish_swat4_match(sim, swat == suspects ? 0xffu : (swat > suspects ? 0u : 1u));
    } else if (mp->gamemode == SWAT3_SIM_MP_RAPID_DEPLOYMENT && mp->obj.nbombs &&
               mp->obj.bombs_defused >= mp->obj.nbombs) {
      finish_swat4_match(sim, 0u);
    } else if (time_expired) {
      finish_swat4_match(sim, mp->gamemode == SWAT3_SIM_MP_SMASH_AND_GRAB ? 0u : 1u);
    }
    return;
  }
  if (mp->gamemode == SWAT3_SIM_MP_DEATHMATCH && mp->max_score > 0) {
    for (int s = 0; s < (int)mp->active_slots; s++) {
      if (mp->slots[s].score >= mp->max_score) {
        mp->flags |= SWAT3_MP_FLAG_MATCH_OVER;
        mp->winner_slot = (uint8_t)s;
        sim->score.mission_complete = 1;
        sim->score.mission_failed = 0;
        return;
      }
    }
  } else if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH) {
    if ((mp->max_score > 0 &&
         (mp->team_score[0] >= mp->max_score || mp->team_score[1] >= mp->max_score)) ||
        (time_expired && mp->team_score[0] != mp->team_score[1])) {
      uint8_t win_team = (mp->team_score[0] >= mp->team_score[1]) ? 0u : 1u;
      mp->flags |= SWAT3_MP_FLAG_MATCH_OVER;
      int best_s = 0xff;
      int16_t best_sc = INT16_MIN;
      for (int s = 0; s < (int)mp->active_slots; s++) {
        if (mp->slots[s].team == win_team && (best_s == 0xff || mp->slots[s].score > best_sc)) {
          best_sc = mp->slots[s].score;
          best_s = s;
        }
      }
      mp->winner_slot = (uint8_t)best_s;
      sim->score.mission_complete = 1;
      sim->score.mission_failed = 0;
      return;
    }
  } else if (mp->gamemode == SWAT3_SIM_MP_LAST_MAN_STANDING && mp->active_slots >= 2u) {
    int last_slot = -1;
    if (lms_remaining_combatants(sim, &last_slot) <= 1) {
      int order[10];
      size_t count = 0;
      swat3_mp_rank_slots(sim, order, &count);
      mp->flags |= SWAT3_MP_FLAG_MATCH_OVER;
      mp->winner_slot = last_slot >= 0 ? (uint8_t)last_slot
                      : (count > 0 ? (uint8_t)order[0] : 0xffu);
      sim->score.mission_complete = 1;
      sim->score.mission_failed = 0;
      return;
    }
  }

  if (time_expired) {
    int order[10];
    size_t count = 0;
    swat3_mp_rank_slots(sim, order, &count);
    mp->flags |= SWAT3_MP_FLAG_MATCH_OVER;
    mp->winner_slot = count > 0 ? (uint8_t)order[0] : 0xffu;
    sim->score.mission_complete = 1;
    sim->score.mission_failed = 0;
  }
}

void swat3_mp_on_damage(struct swat3_sim *sim, int shooter_slot, int target_slot,
                        int target_npc_idx, int dmg)
{
  if (!swat3_mp_is_adversarial(sim) || (sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER))
    return;
  if (sim->mp.gamemode != SWAT3_SIM_MP_LAST_MAN_STANDING ||
      shooter_slot < 0 || shooter_slot >= (int)sim->mp.active_slots)
    return;

  if (target_npc_idx >= 0 && (size_t)target_npc_idx < sim->nnpcs) {
    const struct swat3_npc *t = &sim->npcs[target_npc_idx];
    if (t->role != SWAT3_ROLE_OFFICER &&
        (swat3_role_is_noncombatant(t->role) || !t->armed)) {
      adjust_slot_hp(sim, shooter_slot, -15);
      if (!mp_slot_alive(sim, shooter_slot)) {
        if (shooter_slot > 0) {
          struct swat3_npc *sn = mp_slot_npc(sim, shooter_slot);
          if (sn) {
            sn->health = 0;
            sn->state = SWAT3_NPC_INCAPACITATED;
          }
        }
        swat3_mp_on_incap(sim, -1, shooter_slot, -1);
      }
      return;
    }
  }
  if ((sim->mp.flags & SWAT3_MP_FLAG_LIFE_SUPPORT) && dmg > 0) {
    int valid_leech = (target_slot >= 0 && target_slot != shooter_slot) ||
                      (target_npc_idx >= 0 && (size_t)target_npc_idx < sim->nnpcs &&
                       sim->npcs[target_npc_idx].role == SWAT3_ROLE_SUSPECT &&
                       sim->npcs[target_npc_idx].armed);
    if (valid_leech) {
      int heal = (dmg + 1) / 2;
      if (heal < 1) heal = 1;
      adjust_slot_hp(sim, shooter_slot, heal);
    }
  }
}

void swat3_mp_on_incap(struct swat3_sim *sim, int shooter_slot, int target_slot,
                       int target_npc_idx)
{
  if (!swat3_mp_is_adversarial(sim) || (sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER))
    return;
  struct swat3_mp_state *mp = &sim->mp;

  const int have_shooter = shooter_slot >= 0 && shooter_slot < (int)mp->active_slots;
  const int have_target = target_slot >= 0 && target_slot < (int)mp->active_slots;

  if (swat3_mp_is_swat4_mode(mp->gamemode)) {
    if (have_target && mp->slots[target_slot].respawn_ticks > 0u)
      return;
    if (have_shooter && (have_target || (target_npc_idx >= 0 && (size_t)target_npc_idx < sim->nnpcs))) {
      struct swat3_mp_slot_state *shooter = &mp->slots[shooter_slot];
      int enemy = have_target ? shooter->team != mp->slots[target_slot].team
                              : shooter->team == 0u &&
                                sim->npcs[target_npc_idx].role == SWAT3_ROLE_SUSPECT &&
                                sim->npcs[target_npc_idx].armed;
      award_team_points(mp, shooter_slot, enemy ? 1 : -3);
      uint8_t *kills = enemy ? &shooter->good_kills : &shooter->bad_kills;
      if (*kills < UINT8_MAX)
        (*kills)++;
    }
    if (have_target) {
      struct swat3_mp_slot_state *victim = &mp->slots[target_slot];
      if (victim->deaths < UINT8_MAX)
        victim->deaths++;
      if (mp->gamemode == SWAT3_SIM_MP_VIP_ESCORT && target_slot == mp->obj.vip_slot) {
        int premature = have_shooter && mp->slots[shooter_slot].team == 1u &&
                        mp->obj.vip_state != SWAT4_MP_VIP_EXEC_READY;
        mp->obj.vip_state = SWAT4_MP_VIP_KILLED;
        finish_swat4_match(sim, premature ? 0u : 1u);
        return;
      }
      if (mp->gamemode == SWAT3_SIM_MP_SMASH_AND_GRAB && target_slot == mp->obj.case_carrier)
        drop_case(sim);
      victim->respawn_ticks = SWAT3_MP_RESPAWN_TICKS;
    }
    check_mp_victory(sim);
    return;
  }

  if (have_shooter) {
    int valid = 0;
    if (have_target) {
      if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH)
        valid = mp->slots[shooter_slot].team != mp->slots[target_slot].team;
      else
        valid = shooter_slot != target_slot;
    } else if (target_npc_idx >= 0 && (size_t)target_npc_idx < sim->nnpcs) {
      const struct swat3_npc *t = &sim->npcs[target_npc_idx];
      int armed_sus = (t->role == SWAT3_ROLE_SUSPECT && t->armed);
      if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH)
        valid = (mp->slots[shooter_slot].team == 0u) && armed_sus;
      else
        valid = armed_sus;
    }

    if (mp->gamemode != SWAT3_SIM_MP_LAST_MAN_STANDING) {
      struct swat3_mp_slot_state *st = &mp->slots[shooter_slot];
      const int16_t points = valid ? 1 : -1;
      if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH)
        award_team_points(mp, shooter_slot, points);
      else
        st->score = mp_score_add(st->score, points);
      if (valid) {
        if (st->good_kills < 255u)
          st->good_kills++;
      } else {
        if (st->bad_kills < 255u)
          st->bad_kills++;
      }
    }
  }

  if (have_target) {
    struct swat3_mp_slot_state *vs = &mp->slots[target_slot];
    if (vs->deaths < 255u)
      vs->deaths++;
    if (mp->gamemode == SWAT3_SIM_MP_LAST_MAN_STANDING) {
      if (vs->lives_left > 0u)
        vs->lives_left--;
      vs->respawn_ticks = vs->lives_left > 0u ? (uint8_t)SWAT3_MP_RESPAWN_TICKS : 0u;
    } else {
      if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH)
        award_team_points(mp, target_slot, -1);
      else
        vs->score = mp_score_add(vs->score, -1);
      vs->respawn_ticks = (uint8_t)SWAT3_MP_RESPAWN_TICKS;
    }
  }

  check_mp_victory(sim);
}

void swat3_mp_on_restrain(struct swat3_sim *sim, int owner_slot, int npc_idx)
{
  if (!swat3_mp_is_adversarial(sim) || (sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER))
    return;
  if (owner_slot < 0 || owner_slot >= (int)sim->mp.active_slots || owner_slot >= 10 ||
      npc_idx < 0 || (size_t)npc_idx >= sim->nnpcs ||
      swat3_mp_slot_restrained(sim, owner_slot))
    return;
  struct swat3_mp_state *mp = &sim->mp;
  if (swat3_mp_is_swat4_mode(mp->gamemode)) {
    int tslot = swat3_mp_npc_slot(sim, npc_idx);
    if (tslot >= 0)
      swat3_mp_on_arrest_slot(sim, owner_slot, tslot);
    else if (mp->slots[owner_slot].team == 0u && sim->npcs[npc_idx].role == SWAT3_ROLE_SUSPECT) {
      award_team_points(mp, owner_slot, 5);
      check_mp_victory(sim);
    }
    return;
  }

  size_t free_idx = SWAT3_MP_MAX_EVACS;
  for (size_t i = 0; i < SWAT3_MP_MAX_EVACS; i++) {
    if (mp->evacs[i].ticks_left > 0u && mp->evacs[i].npc_idx == (uint8_t)npc_idx) {
      mp->evacs[i].owner_slot = (uint8_t)owner_slot;
      mp->evacs[i].ticks_left = SWAT3_MP_EVAC_TICKS;
      return;
    }
    if (mp->evacs[i].ticks_left == 0u && free_idx == SWAT3_MP_MAX_EVACS)
      free_idx = i;
  }
  if (free_idx == SWAT3_MP_MAX_EVACS)
    free_idx = 0u;
  mp->evacs[free_idx] = (struct swat3_mp_evac_timer){
    .npc_idx = (uint8_t)npc_idx,
    .owner_slot = (uint8_t)owner_slot,
    .ticks_left = SWAT3_MP_EVAC_TICKS
  };
}

int swat3_mp_on_arrest_slot(struct swat3_sim *sim, int arrester_slot, int target_slot)
{
  if (!sim || !swat3_mp_is_swat4_mode(sim->mp.gamemode) ||
      sim->mp.active_slots == 0u || (sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER))
    return -1;
  struct swat3_mp_state *mp = &sim->mp;
  if (arrester_slot < 0 || arrester_slot >= mp->active_slots ||
      target_slot < 0 || target_slot >= mp->active_slots || target_slot >= 10 ||
      !mp_slot_alive(sim, arrester_slot) || swat3_mp_slot_restrained(sim, arrester_slot) ||
      !mp_slot_alive(sim, target_slot) ||
      mp->slots[target_slot].respawn_ticks > 0u ||
      mp->slots[arrester_slot].team == mp->slots[target_slot].team)
    return -1;

  struct swat4_mp_obj_state *obj = &mp->obj;
  struct swat3_npc *target = mp_slot_npc(sim, target_slot);
  if ((target && (target->state == SWAT3_NPC_CUFFED ||
                  target->state == SWAT3_NPC_INCAPACITATED)) ||
      (mp->gamemode == SWAT3_SIM_MP_VIP_ESCORT && target_slot == (int)obj->vip_slot &&
       obj->vip_state != SWAT4_MP_VIP_FREE))
    return -1;

  uint8_t team = mp->slots[arrester_slot].team;
  award_team_points(mp, arrester_slot, 5);
  if (mp->slots[arrester_slot].evacs < UINT8_MAX)
    mp->slots[arrester_slot].evacs++;

  if (mp->gamemode == SWAT3_SIM_MP_VIP_ESCORT && team == 1u &&
      target_slot == (int)obj->vip_slot && obj->vip_state == SWAT4_MP_VIP_FREE) {
    obj->vip_state = SWAT4_MP_VIP_CAPTURED;
    obj->vip_hold_ticks = SWAT4_MP_VIP_HOLD_TICKS;
    award_team_points(mp, arrester_slot, 5);
    if (target)
      target->state = SWAT3_NPC_CUFFED;
    swat3_sim_push_radio(sim, "VIP captured! Hold for 2:00");
  } else {
    mp->slots[target_slot].respawn_ticks = SWAT3_MP_RESPAWN_TICKS;
    if (target) {
      target->stun_sec = 0.f;
      target->state = SWAT3_NPC_CUFFED;
    }
  }
  if (mp->gamemode == SWAT3_SIM_MP_SMASH_AND_GRAB && team == 0u &&
      mp->slots[target_slot].team == 1u) {
    if (target_slot == (int)obj->case_carrier)
      drop_case(sim);
    uint32_t deduct = obj->arrest_deduct_s ? obj->arrest_deduct_s : SWAT4_MP_ARREST_DEDUCT_S;
    uint32_t elapsed = mp->match_sec + deduct;
    uint32_t limit = mp->time_limit_s > 0u ? mp->time_limit_s : UINT16_MAX;
    mp->match_sec = (uint16_t)(elapsed > limit ? limit : elapsed);
    swat3_sim_push_radio(sim, "Suspect arrested - 30s deducted!");
  }
  check_mp_victory(sim);
  return 0;
}

int swat3_mp_slot_restrained(const struct swat3_sim *sim, int slot)
{
  return sim && sim->mp.active_slots > 0u &&
         swat3_mp_is_swat4_mode(sim->mp.gamemode) &&
         slot >= 0 && slot < (int)sim->mp.active_slots &&
         (sim->mp.slots[slot].respawn_ticks > 0u ||
          (sim->mp.gamemode == SWAT3_SIM_MP_VIP_ESCORT &&
           slot == (int)sim->mp.obj.vip_slot &&
           (sim->mp.obj.vip_state == SWAT4_MP_VIP_CAPTURED ||
            sim->mp.obj.vip_state == SWAT4_MP_VIP_EXEC_READY)));
}

static int mp_aiming_at_door_over_bomb(const struct swat3_sim *sim, int actor_slot,
                                       struct swat3_vec3 bomb_pos)
{
  const struct swat3_vec3 apos = mp_slot_pos(sim, actor_slot);
  const struct swat3_npc *npc = mp_slot_npc((struct swat3_sim *)sim, actor_slot);
  const float yaw = npc ? npc->yaw_rad : sim->player.yaw_rad;
  const float fx = cosf(yaw), fz = sinf(yaw);
  const float bdx = bomb_pos.x - apos.x, bdz = bomb_pos.z - apos.z;
  const float blen = hypotf(bdx, bdz);
  const float bomb_dot = blen > 4.f ? (bdx * fx + bdz * fz) / blen : 0.f;
  for (size_t i = 0; i < sim->ndoors; i++) {
    if (swat3_door_is_trigger_only(&sim->doors[i]) ||
        swat3_door_is_deleted(&sim->doors[i]) || sim->doors[i].breached)
      continue;
    struct swat3_vec3 mid = swat3_door_midpoint(sim, &sim->doors[i]);
    float dx = mid.x - apos.x, dz = mid.z - apos.z;
    float dy = fabsf(mid.y - apos.y);
    float d2 = dx * dx + dz * dz;
    if (dy >= 72.f || d2 >= 125.f * 125.f ||
        swat3_sim_segment_blocked_by_wall(sim, apos, mid))
      continue;
    const float dlen = hypotf(dx, dz);
    const float door_dot = dlen > 1e-3f ? (dx * fx + dz * fz) / dlen : 1.f;
    if (door_dot > 0.5f && door_dot > bomb_dot + 0.1f)
      return 1;
  }
  return 0;
}

int swat3_mp_on_use(struct swat3_sim *sim, int actor_slot, int just_pressed)
{
  if (!sim || !swat3_mp_is_swat4_mode(sim->mp.gamemode) ||
      sim->mp.active_slots == 0u || (sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER))
    return 0;
  struct swat3_mp_state *mp = &sim->mp;
  if (actor_slot < 0 || actor_slot >= mp->active_slots || !mp_slot_alive(sim, actor_slot) ||
      swat3_mp_slot_restrained(sim, actor_slot))
    return 0;

  struct swat4_mp_obj_state *obj = &mp->obj;
  struct swat3_vec3 apos = mp_slot_pos(sim, actor_slot);
  uint8_t team = mp->slots[actor_slot].team;
  if (just_pressed && mp->gamemode == SWAT3_SIM_MP_VIP_ESCORT && team == 0u &&
      actor_slot != (int)obj->vip_slot &&
      (obj->vip_state == SWAT4_MP_VIP_CAPTURED || obj->vip_state == SWAT4_MP_VIP_EXEC_READY) &&
      obj->vip_slot < mp->active_slots &&
      mp_can_interact(sim, apos, mp_slot_pos(sim, obj->vip_slot), 96.f)) {
    obj->vip_state = SWAT4_MP_VIP_FREE;
    obj->vip_hold_ticks = 0u;
    struct swat3_npc *vip = mp_slot_npc(sim, obj->vip_slot);
    if (vip)
      vip->state = SWAT3_NPC_IDLE;
    award_team_points(mp, actor_slot, 10);
    swat3_sim_push_radio(sim, "VIP released!");
    return 1;
  }
  if (mp->gamemode == SWAT3_SIM_MP_RAPID_DEPLOYMENT && team == 0u) {
    int best = -1;
    float best_dist = 0.f;
    for (unsigned b = 0; b < obj->nbombs && b < SWAT3_MP_MAX_BOMBS; b++) {
      if ((obj->bomb_defused_mask & (1u << b)) ||
          !mp_can_interact(sim, apos, obj->bomb_pos[b], 96.f))
        continue;
      const float dist = mp_dist2(apos, obj->bomb_pos[b]);
      if (best < 0 ||
          ((obj->bomb_tick_mask & (1u << best)) && !(obj->bomb_tick_mask & (1u << b))) ||
          (((obj->bomb_tick_mask >> best) & 1u) == ((obj->bomb_tick_mask >> b) & 1u) &&
           dist < best_dist)) {
        best = (int)b;
        best_dist = dist;
      }
    }
    if (best >= 0) {
      if (mp_aiming_at_door_over_bomb(sim, actor_slot, obj->bomb_pos[best]))
        return 0;
      const unsigned b = (unsigned)best;
      if (obj->bomb_tick_mask & (1u << b))
        return 1;
      obj->bomb_tick_mask |= (uint8_t)(1u << b);
      if (++obj->bomb_defuse_ticks[b] >= SWAT4_MP_BOMB_DEFUSE_TICKS) {
        obj->bomb_defuse_ticks[b] = SWAT4_MP_BOMB_DEFUSE_TICKS;
        obj->bomb_defused_mask |= (uint8_t)(1u << b);
        obj->bombs_defused++;
        award_team_points(mp, actor_slot, 10);
        swat3_sim_push_radio(sim, "Bomb defused!");
        check_mp_victory(sim);
      }
      return 1;
    }
  }
  if (!just_pressed)
    return 0;
  for (int s = 0; s < mp->active_slots && s < 10; s++) {
    if (mp->slots[s].team == team || mp->slots[s].respawn_ticks > 0u)
      continue;
    const int capture_vip = mp->gamemode == SWAT3_SIM_MP_VIP_ESCORT && team == 1u &&
                            s == (int)obj->vip_slot && obj->vip_state == SWAT4_MP_VIP_FREE;
    if ((capture_vip ? mp_slot_alive(sim, s) : mp_slot_arrestable(sim, s)) &&
        mp_can_interact(sim, apos, mp_slot_pos(sim, s), 72.f) &&
        swat3_mp_on_arrest_slot(sim, actor_slot, s) == 0)
      return 1;
  }
  return 0;
}

int swat3_mp_on_use_tick(struct swat3_sim *sim, int actor_slot)
{
  return swat3_mp_on_use(sim, actor_slot, 1);
}

static void refill_kit_ammo(struct swat3_kit *kit, const struct swat3_weapon_catalog *cat)
{
  const float res_mul = (kit->wedges & 0x80u) ? 1.5f : 1.0f;
  swat3_weapon_id ws[2] = { kit->primary_wpn, kit->sidearm };
  for (int i = 0; i < 2; i++) {
    const struct swat3_weapon *gun = swat3_weapon_get(cat, ws[i]);
    if (!gun)
      continue;
    for (int a = 0; a < 2; a++) {
      kit->mag_ammo[a][ws[i]] = gun->ammo[a].capacity;
      uint32_t res = (uint32_t)(gun->ammo[a].reserve * res_mul);
      kit->reserve_ammo[a][ws[i]] = (uint16_t)(res > UINT16_MAX ? UINT16_MAX : res);
    }
  }
}

static struct swat3_vec3 pick_mp_respawn_pos(struct swat3_sim *sim, int slot)
{
  struct swat3_vec3 candidates[16];
  size_t n = 0;
  for (uint8_t i = 0; i < sim->nterr_starts && i < 5u && n < 16u; i++)
    candidates[n++] = sim->terr_starts[i];
  if (sim->sa.ncells > 0) {
    size_t ncells = (size_t)sim->sa.ncells;
    size_t step = ncells / 6u;
    if (step == 0u) step = 1u;
    for (size_t c = 0; c < ncells && n < 16u; c += step)
      candidates[n++] = sim->sa.cells[c].center;
  }
  if (n > 0) {
    size_t idx = (size_t)(mp_rng(&sim->rng_state) % (uint32_t)n);
    struct swat3_vec3 p = candidates[idx];
    float ang = (float)(slot * 0.6283185f);
    p.x += cosf(ang) * 18.f;
    p.z += sinf(ang) * 18.f;
    return p;
  }
  struct swat3_vec3 p = sim->player.pos;
  p.x += (float)((slot & 3) * 28);
  p.z += (float)((slot >> 2) * 28);
  return p;
}

static void respawn_mp_slot(struct swat3_sim *sim, int slot)
{
  struct swat3_vec3 pos;
  float yaw = 0.f;
  int team_spawn = 0;
  if (swat3_mp_is_swat4_mode(sim->mp.gamemode)) {
    struct mp_team_start starts[2][MP_MAX_TEAM_STARTS];
    int nstarts[2] = {0};
    struct swat3_vec3 assigned[10];
    int nassigned = 0;
    mp_collect_team_starts(sim, starts, nstarts);
    const int team = sim->mp.slots[slot].team;
    if (team < 2 && nstarts[team] > 0) {
      for (int s = 0; s < sim->mp.active_slots && s < 10; s++)
        if (s != slot && mp_slot_alive(sim, s) && !sim->mp.slots[s].respawn_ticks)
          assigned[nassigned++] = mp_slot_pos(sim, s);
      const int count = nstarts[team];
      const int primary = (int)(mp_rng(&sim->rng_state) % (uint32_t)count);
      for (int i = 0; i < count && !team_spawn; i++)
        team_spawn = mp_team_start_pos(sim, starts[team], count, (primary + i) % count,
                                       assigned, nassigned, &pos, &yaw);
      for (int i = 0; i < count && !team_spawn; i++) {
        const int index = (primary + i) % count;
        if (mp_fallback_pos(sim, starts[team][index].pos, 0.f, assigned,
                            nassigned, 24.f, 1, &pos) == 0) {
          yaw = starts[team][index].yaw;
          team_spawn = 1;
        }
      }
      if (!team_spawn) {
        sim->mp.slots[slot].respawn_ticks = 30u;
        return;
      }
    }
  }
  if (!team_spawn)
    pos = pick_mp_respawn_pos(sim, slot);
  if (slot == 0) {
    uint8_t armor = sim->player.inj.armor_id;
    memset(&sim->player.inj, 0, sizeof sim->player.inj);
    sim->player.inj.armor_id = armor;
    sim->player.health = 100;
    sim->player.pos = pos;
    if (team_spawn)
      sim->player.yaw_rad = yaw;
    sim->player.crouched = 0;
    sim->player.lean = 0.f;
    sim->player.kit.reload_ticks = 0;
    sim->player.kit.fire_cooldown = 0;
    sim->player.melee_cooldown = 0;
    refill_kit_ammo(&sim->player.kit, &sim->weapons);
    return;
  }
  struct swat3_npc *o = mp_slot_npc(sim, slot);
  if (!o)
    return;
  uint8_t armor = o->inj.armor_id;
  memset(&o->inj, 0, sizeof o->inj);
  o->inj.armor_id = armor;
  o->health = 100;
  o->state = SWAT3_NPC_IDLE;
  o->pos = pos;
  if (team_spawn)
    o->yaw_rad = yaw;
  o->crouched = 0;
  o->lean = 0.f;
  o->stun_sec = 0.f;
  o->reported_toc = 0;
  o->kit.reload_ticks = 0;
  o->kit.fire_cooldown = 0;
  sim->slot_melee_cooldown[slot] = 0;
  refill_kit_ammo(&o->kit, &sim->weapons);
}

static void step_evac_timers(struct swat3_sim *sim)
{
  struct swat3_mp_state *mp = &sim->mp;
  for (size_t e = 0; e < SWAT3_MP_MAX_EVACS; e++) {
    struct swat3_mp_evac_timer *ev = &mp->evacs[e];
    if (ev->ticks_left == 0u)
      continue;
    if (ev->npc_idx >= sim->nnpcs || !sim->npcs[ev->npc_idx].active ||
        sim->npcs[ev->npc_idx].state != SWAT3_NPC_CUFFED) {
      ev->ticks_left = 0u;
      continue;
    }
    struct swat3_npc *cuffed = &sim->npcs[ev->npc_idx];
    const float radius2 = 96.f * 96.f;
    if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH) {
      const uint8_t owner_team = ev->owner_slot < mp->active_slots
                               ? mp->slots[ev->owner_slot].team : 0u;
      int enemy_freed = 0;
      for (int s = 0; s < (int)mp->active_slots; s++) {
        if (!mp_slot_alive(sim, s) || mp->slots[s].team == owner_team)
          continue;
        struct swat3_vec3 sp = mp_slot_pos(sim, s);
        float dx = sp.x - cuffed->pos.x, dz = sp.z - cuffed->pos.z;
        if (fabsf(sp.y - cuffed->pos.y) <= 64.f && dx * dx + dz * dz <= radius2) {
          enemy_freed = 1;
          break;
        }
      }
      if (enemy_freed) {
        cuffed->state = SWAT3_NPC_IDLE;
        cuffed->reported_toc = 0;
        ev->ticks_left = 0u;
        swat3_sim_push_radio(sim, "Hostage/Suspect freed before evac!");
        continue;
      }
    } else {
      struct swat3_vec3 op = mp_slot_pos(sim, ev->owner_slot);
      float odx = op.x - cuffed->pos.x, odz = op.z - cuffed->pos.z;
      int owner_near = mp_slot_alive(sim, ev->owner_slot) &&
                       fabsf(op.y - cuffed->pos.y) <= 64.f &&
                       (odx * odx + odz * odz <= radius2);
      if (!owner_near) {
        for (int s = 0; s < (int)mp->active_slots; s++) {
          if (s == (int)ev->owner_slot || !mp_slot_alive(sim, s))
            continue;
          struct swat3_vec3 sp = mp_slot_pos(sim, s);
          float dx = sp.x - cuffed->pos.x, dz = sp.z - cuffed->pos.z;
          if (fabsf(sp.y - cuffed->pos.y) <= 64.f && dx * dx + dz * dz <= radius2) {
            ev->owner_slot = (uint8_t)s;
            ev->ticks_left = SWAT3_MP_EVAC_TICKS;
            break;
          }
        }
      }
    }

    ev->ticks_left--;
    if (ev->ticks_left == 0u && ev->owner_slot < mp->active_slots) {
      struct swat3_mp_slot_state *os = &mp->slots[ev->owner_slot];
      if (os->evacs < 255u)
        os->evacs++;
      if (mp->gamemode == SWAT3_SIM_MP_DEATHMATCH) {
        os->score = mp_score_add(os->score, 2);
      } else if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH) {
        award_team_points(mp, ev->owner_slot, 2);
      } else if (mp->gamemode == SWAT3_SIM_MP_LAST_MAN_STANDING) {
        adjust_slot_hp(sim, ev->owner_slot, 100);
      }
      cuffed->active = 0;
      check_mp_victory(sim);
    }
  }
}

void swat3_mp_step_tick(struct swat3_sim *sim)
{
  if (!sim || sim->mp.active_slots == 0 || (sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER))
    return;
  struct swat3_mp_state *mp = &sim->mp;

  if (++mp->match_subtick >= 30u) {
    mp->match_subtick = 0u;
    if (mp->match_sec < UINT16_MAX)
      mp->match_sec++;
    for (int s = 0; s < (int)mp->active_slots && s < 10; s++) {
      if (!mp_slot_alive(sim, s))
        continue;
      if (mp->slots[s].alive_sec < UINT16_MAX)
        mp->slots[s].alive_sec++;
      if (mp->gamemode == SWAT3_SIM_MP_LAST_MAN_STANDING &&
          (mp->flags & SWAT3_MP_FLAG_LIFE_SUPPORT)) {
        adjust_slot_hp(sim, s, -1);
        if (!mp_slot_alive(sim, s)) {
          if (s > 0) {
            struct swat3_npc *o = mp_slot_npc(sim, s);
            if (o) {
              o->health = 0;
              o->state = SWAT3_NPC_INCAPACITATED;
            }
          }
          swat3_mp_on_incap(sim, -1, s, -1);
          if (mp->flags & SWAT3_MP_FLAG_MATCH_OVER)
            return;
        }
      }
    }
  }

  if (swat3_mp_is_adversarial(sim)) {
    if (swat3_mp_is_swat4_mode(mp->gamemode))
      step_swat4_objectives(sim);
    else
      step_evac_timers(sim);
    for (int s = 0; s < (int)mp->active_slots && s < 10; s++) {
      if (mp->slots[s].respawn_ticks > 0u) {
        if (--mp->slots[s].respawn_ticks == 0u)
          respawn_mp_slot(sim, s);
      }
    }
    check_mp_victory(sim);
  }
}

int swat3_mp_assume_ai_slot(const struct swat3_sim *sim, int current_slot)
{
  if (!sim || !(sim->mp.flags & SWAT3_MP_FLAG_ASSUMABLE_AI))
    return -1;
  int seen = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_OFFICER)
      continue;
    int s = ++seen;
    if (s >= 10)
      break;
    if (s != current_slot && !n->human_controlled && n->health > 0 &&
        n->state != SWAT3_NPC_INCAPACITATED)
      return s;
  }
  return -1;
}

int swat3_mp_element_leader_slot(const struct swat3_sim *sim, uint8_t team)
{
  if (!sim)
    return -1;
  int max_slots = sim->mp.active_slots > 0 ? (int)sim->mp.active_slots : 10;
  for (int s = 0; s < max_slots && s < 10; s++) {
    if (sim->mp.active_slots > 0 &&
        swat3_mp_is_team_mode(sim->mp.gamemode) &&
        sim->mp.slots[s].team != team)
      continue;
    const struct swat3_npc *npc = s > 0 ? mp_slot_npc((struct swat3_sim *)sim, s) : NULL;
    if (mp_slot_alive(sim, s) && !swat3_mp_slot_restrained(sim, s) &&
        (s == 0 || (npc && npc->state != SWAT3_NPC_CUFFED)))
      return s;
  }
  return -1;
}

void swat3_mp_rank_slots(const struct swat3_sim *sim, int out_order[10], size_t *out_count)
{
  if (out_count) *out_count = 0;
  if (!sim || !out_order || !out_count)
    return;
  size_t n = sim->mp.active_slots > 0 ? sim->mp.active_slots : 0u;
  if (n > 10u) n = 10u;
  for (size_t i = 0; i < n; i++)
    out_order[i] = (int)i;

  const int is_lms = sim->mp.gamemode == SWAT3_SIM_MP_LAST_MAN_STANDING;
  for (size_t i = 0; i < n; i++) {
    for (size_t j = i + 1u; j < n; j++) {
      int a = out_order[i], b = out_order[j];
      int swap = 0;
      if (is_lms) {
        int a_alive = mp_slot_alive(sim, a);
        int b_alive = mp_slot_alive(sim, b);
        if (b_alive != a_alive) swap = b_alive > a_alive;
        else if (sim->mp.slots[b].alive_sec != sim->mp.slots[a].alive_sec)
          swap = sim->mp.slots[b].alive_sec > sim->mp.slots[a].alive_sec;
        else
          swap = sim->mp.slots[b].lives_left > sim->mp.slots[a].lives_left;
      } else {
        if (sim->mp.slots[b].score != sim->mp.slots[a].score)
          swap = sim->mp.slots[b].score > sim->mp.slots[a].score;
        else if (sim->mp.slots[b].good_kills != sim->mp.slots[a].good_kills)
          swap = sim->mp.slots[b].good_kills > sim->mp.slots[a].good_kills;
      }
      if (swap) {
        out_order[i] = b;
        out_order[j] = a;
      }
    }
  }
  *out_count = n;
}

void swat3_mp_sanitize(struct swat3_mp_state *mp)
{
  if (!mp)
    return;
  if (mp->gamemode >= SWAT3_SIM_MP_MODE_COUNT)
    mp->gamemode = SWAT3_SIM_MP_COOP;
  mp->flags &= 0x0Fu;
  if (mp->active_slots == 1u || mp->active_slots > 10u)
    mp->active_slots = 0u;
  if (mp->max_score < 0)
    mp->max_score = 0;
  if (mp->active_slots > 0u && mp->time_limit_s == 0u &&
      (swat3_mp_is_timed_objective_mode(mp->gamemode) ||
       (mp->gamemode == SWAT3_SIM_MP_BARRICADED_SUSPECTS && mp->max_score == 0)))
    mp->time_limit_s = SWAT4_MP_DEFAULT_TIME_LIMIT_S;
  if (mp->winner_slot >= 10u && mp->winner_slot != 0xffu)
    mp->winner_slot = 0xffu;
  if (mp->match_subtick >= 30u)
    mp->match_subtick %= 30u;
  memset(mp->pad, 0, sizeof mp->pad);
  for (int s = 0; s < 10; s++) {
    mp->slots[s].team = mp->slots[s].team ? 1u : 0u;
    if (mp->slots[s].model_idx >= SWAT3_MP_MAX_MODELS)
      mp->slots[s].model_idx = 0u;
    if (mp->slots[s].respawn_ticks > SWAT3_MP_RESPAWN_TICKS)
      mp->slots[s].respawn_ticks = SWAT3_MP_RESPAWN_TICKS;
  }
  for (size_t e = 0; e < SWAT3_MP_MAX_EVACS; e++) {
    if (mp->evacs[e].npc_idx >= SWAT3_MAX_NPCS ||
        mp->evacs[e].owner_slot >= 10u ||
        mp->evacs[e].ticks_left == 0u) {
      mp->evacs[e] = (struct swat3_mp_evac_timer){0};
    } else if (mp->evacs[e].ticks_left > SWAT3_MP_EVAC_TICKS) {
      mp->evacs[e].ticks_left = SWAT3_MP_EVAC_TICKS;
    }
  }

  struct swat4_mp_obj_state *obj = &mp->obj;
  obj->pad1 = 0u;
  obj->pad2 = 0u;
  if (obj->winner_team > 1u)
    obj->winner_team = 0xffu;
  if (obj->vip_slot >= 10u)
    obj->vip_slot = 0xffu;
  if (obj->case_carrier >= 10u)
    obj->case_carrier = 0xffu;
  if (obj->vip_state > SWAT4_MP_VIP_KILLED)
    obj->vip_state = SWAT4_MP_VIP_KILLED;
  if (obj->vip_hold_ticks > SWAT4_MP_VIP_HOLD_TICKS)
    obj->vip_hold_ticks = SWAT4_MP_VIP_HOLD_TICKS;
  if (obj->nbombs > SWAT3_MP_MAX_BOMBS)
    obj->nbombs = SWAT3_MP_MAX_BOMBS;
  obj->bomb_tick_mask &= (uint8_t)((1u << obj->nbombs) - 1u);
  obj->bomb_defused_mask &= (uint8_t)((1u << obj->nbombs) - 1u);
  obj->bombs_defused = 0u;
  for (unsigned b = 0; b < SWAT3_MP_MAX_BOMBS; b++) {
    obj->bombs_defused += (obj->bomb_defused_mask >> b) & 1u;
    if (obj->bomb_defuse_ticks[b] > SWAT4_MP_BOMB_DEFUSE_TICKS)
      obj->bomb_defuse_ticks[b] = SWAT4_MP_BOMB_DEFUSE_TICKS;
    if (!mp_finite_pos(obj->bomb_pos[b]))
      obj->bomb_pos[b] = (struct swat3_vec3){0};
  }
  if (!mp_finite_pos(obj->goal_pos))
    obj->goal_pos = (struct swat3_vec3){0};
  if (!mp_finite_pos(obj->case_pos))
    obj->case_pos = (struct swat3_vec3){0};
  if (!mp_finite_pos(obj->case_home_pos))
    obj->case_home_pos = (struct swat3_vec3){0};
}
