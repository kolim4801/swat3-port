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
  if (gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH)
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

static int mp_slot_alive(const struct swat3_sim *sim, int slot)
{
  if (!sim || slot < 0 || slot >= 10)
    return 0;
  if (slot == 0)
    return sim->player.health > 0;
  const struct swat3_npc *n = mp_slot_npc((struct swat3_sim *)sim, slot);
  return n && n->health > 0 && n->state != SWAT3_NPC_INCAPACITATED;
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
      if (sim->mp.gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH)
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

int swat3_mp_configure(struct swat3_sim *sim, enum swat3_sim_mp_mode gamemode,
                       int max_players, int16_t max_score, uint16_t time_limit_s,
                       uint8_t max_lives, uint8_t flags)
{
  if (!sim || !sim->mp_cat || (unsigned)gamemode >= SWAT3_SIM_MP_MODE_COUNT)
    return -1;
  if (max_players < 2) max_players = 2;
  if (max_players > 10) max_players = 10;
  if (swat3_sim_prepare_mp_slots(sim, max_players) != 0)
    return -1;

  memset(&sim->mp, 0, sizeof sim->mp);
  sim->mp.gamemode = (uint8_t)gamemode;
  sim->mp.flags = (uint8_t)(flags & ~SWAT3_MP_FLAG_MATCH_OVER);
  sim->mp.max_lives = max_lives;
  sim->mp.winner_slot = 0xffu;
  sim->mp.max_score = max_score < 0 ? 0 : max_score;
  sim->mp.time_limit_s = time_limit_s;
  sim->mp.active_slots = (uint8_t)max_players;

  const int half = max_players / 2;
  for (int s = 0; s < max_players; s++) {
    struct swat3_mp_slot_state *st = &sim->mp.slots[s];
    st->team = (gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH && s >= half) ? 1u : 0u;
    int want_good = (gamemode != SWAT3_SIM_MP_TEAM_DEATHMATCH || st->team == 0u);
    st->model_idx = (uint8_t)mp_pick_first_model_for_side(sim->mp_cat, want_good, s);
    st->lives_left = (gamemode == SWAT3_SIM_MP_LAST_MAN_STANDING)
                   ? (uint8_t)(max_lives >= 250u ? 250u : (max_lives + 1u))
                   : 0u;
    (void)swat3_mp_apply_slot_model(sim, s, st->model_idx);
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

static void check_mp_victory(struct swat3_sim *sim)
{
  struct swat3_mp_state *mp = &sim->mp;
  if (mp->active_slots == 0 || (mp->flags & SWAT3_MP_FLAG_MATCH_OVER))
    return;

  const int time_expired = mp->time_limit_s > 0u && mp->match_sec >= mp->time_limit_s;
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
      if (valid) {
        mp->slots[shooter_slot].score++;
        if (mp->slots[shooter_slot].good_kills < 255u)
          mp->slots[shooter_slot].good_kills++;
        if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH)
          mp->team_score[mp->slots[shooter_slot].team]++;
      } else {
        mp->slots[shooter_slot].score--;
        if (mp->slots[shooter_slot].bad_kills < 255u)
          mp->slots[shooter_slot].bad_kills++;
        if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH)
          mp->team_score[mp->slots[shooter_slot].team]--;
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
      vs->score--;
      if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH)
        mp->team_score[vs->team]--;
      vs->respawn_ticks = (uint8_t)SWAT3_MP_RESPAWN_TICKS;
    }
  }

  check_mp_victory(sim);
}

void swat3_mp_on_restrain(struct swat3_sim *sim, int owner_slot, int npc_idx)
{
  if (!swat3_mp_is_adversarial(sim) || (sim->mp.flags & SWAT3_MP_FLAG_MATCH_OVER))
    return;
  if (owner_slot < 0 || owner_slot >= (int)sim->mp.active_slots ||
      npc_idx < 0 || (size_t)npc_idx >= sim->nnpcs)
    return;
  struct swat3_mp_state *mp = &sim->mp;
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
  const struct swat3_vec3 pos = pick_mp_respawn_pos(sim, slot);
  if (slot == 0) {
    uint8_t armor = sim->player.inj.armor_id;
    memset(&sim->player.inj, 0, sizeof sim->player.inj);
    sim->player.inj.armor_id = armor;
    sim->player.health = 100;
    sim->player.pos = pos;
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
        os->score += 2;
      } else if (mp->gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH) {
        os->score += 2;
        mp->team_score[os->team] += 2;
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
    return 0;
  int max_slots = sim->mp.active_slots > 0 ? (int)sim->mp.active_slots : 10;
  for (int s = 0; s < max_slots && s < 10; s++) {
    if (sim->mp.active_slots > 0 &&
        sim->mp.gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH &&
        sim->mp.slots[s].team != team)
      continue;
    if (mp_slot_alive(sim, s))
      return s;
  }
  return 0;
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
  if (mp->winner_slot >= 10u && mp->winner_slot != 0xffu)
    mp->winner_slot = 0xffu;
  if (mp->match_subtick >= 30u)
    mp->match_subtick %= 30u;
  if (mp->max_score < 0)
    mp->max_score = 0;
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
}
