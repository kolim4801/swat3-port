/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sim: deterministic 30 Hz mission simulation, mission catalog, physics,
 * doors, weapons/ballistics (pure pose, never reading aim assist), and RoE. */
#include "sim/sim.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai/ai.h"
#include "core/loop.h"
#include "fmt/mission.h"
#include "fmt/shell.h"

_Static_assert(sizeof(struct swat3_sim_snapshot) <= 49152,
               "snapshot exceeds SWAT3_NET_MAX_SNAP");
_Static_assert(SWAT3_MAX_NPCS + 1 < 64,
               "skin_gsms cache must exceed max active actors");

const char *swat3_sim_component(void)
{
  return "sim";
}

static char sm_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int sm_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (sm_lo(*a) != sm_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int sm_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle)
    return 0;
  size_t nl = strlen(needle);
  for (size_t i = 0; hay[i]; i++) {
    size_t k = 0;
    while (k < nl && hay[i + k] && sm_lo(hay[i + k]) == sm_lo(needle[k]))
      k++;
    if (k == nl)
      return 1;
  }
  return 0;
}

static int sm_nonblocking_poly(const struct swat3_scn_poly *p, int skip_clip)
{
  if (p->alpha < 40u)
    return 1;
  const char *t = p->tex_name;
  if (skip_clip && sm_icontains(t, "clip"))
    return 1;
  return sm_ieq(t, "portal") || sm_ieq(t, "hint") || sm_ieq(t, "skip") ||
         sm_ieq(t, "origin") || sm_ieq(t, "null") || sm_ieq(t, "nodraw") ||
         sm_ieq(t, "default") || sm_icontains(t, "trigger") ||
         sm_icontains(t, "windowbox");
}


static int parse_v3(const char *s, struct swat3_vec3 *out)
{
  if (!s || !*s)
    return -1;
  float x = 0.f, y = 0.f, z = 0.f;
  if (sscanf(s, "%f %f %f", &x, &y, &z) == 3) {
    out->x = x; out->y = y; out->z = z;
    return 0;
  }
  return -1;
}

const char *swat3_cmd_name(enum swat3_elem_cmd c)
{
  switch (c) {
  case SWAT3_CMD_FALL_IN:         return "1. Fall In (Stack)";
  case SWAT3_CMD_MOVE_CLEAR:      return "2. Move & Clear";
  case SWAT3_CMD_OPEN_CLEAR:      return "3. Open & Clear";
  case SWAT3_CMD_BANG_CLEAR:      return "4. Bang & Clear";
  case SWAT3_CMD_COVER_HOLD:      return "5. Cover & Hold";
  case SWAT3_CMD_RESTRAIN_SECURE: return "6. Restrain & Evac";
  default:                        return "";
  }
}

void swat3_sim_emit_sound(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                           struct swat3_vec3 pos, int weapon, const char *radio)
{
  if (sim && sim->sound_sink)
    sim->sound_sink(sim->sound_ctx, kind, pos, weapon, radio);
}

void swat3_sim_push_radio(struct swat3_sim *sim, const char *msg)
{
  if (!sim || !msg)
    return;
  for (int i = 0; i < 3; i++)
    memcpy(sim->radio_log[i], sim->radio_log[i + 1], sizeof sim->radio_log[0]);
  snprintf(sim->radio_log[3], sizeof sim->radio_log[3], "%s", msg);
  swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, sim->player.pos, -1, msg);
}

static void try_load_gsm_asset(struct swat3_vfs *vfs, const char *name,
                               struct swat3_gsm *out, int *flag)
{
  *flag = 0;
  if (!vfs)
    return;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (swat3_vfs_slurp_basename(vfs, name, &buf, &len) == 0) {
    if (swat3_fmt_load_gsm(buf, len, out) == 0)
      *flag = 1;
    free(buf);
  }
}

static void load_character_anims(struct swat3_sim *sim)
{
  const struct swat3_gsm *meshes[]={&sim->gsm_officer,&sim->gsm_suspect,&sim->gsm_hostage};
  for(int role=0;role<3;role++) {
    unsigned bones=meshes[role]->nbones;
    const char *prefix=bones==52?"SWT":bones==37?"TAC":bones==34?"BF1":NULL;
    if(!prefix)continue;
    const char *suffix[]={"Base_0","Move_F_Slow",bones==52?"Rifle_Aim_High":"Rifle_Aim",
        "Rifle_Aim_Low", "Handcuffs_Use", "Comply", "Secure_Base_0", bones==52?"Base_Die":"Die_F"};
    char names[SWAT3_CHAR_ANIM_COUNT][96];
    for (int j=0;j<SWAT3_CHAR_ANIM_COUNT;j++)
      snprintf(names[j],sizeof names[j],"%s_%s",prefix,suffix[j]);
    char data_name[96];snprintf(data_name,sizeof data_name,"%s_data.dat",prefix);
    uint8_t *data=NULL;size_t data_len=0;
    if (!swat3_vfs_slurp_basename(sim->vfs,data_name,&data,&data_len)) {
      struct swat3_dat_table table;
      if (!swat3_fmt_parse_dat((const char *)data,data_len,&table)) {
        /* The default establishes the table; exact pairs override it even
         * if a mod places its default row after the pair-specific rows. */
        for (int pass=0;pass<2;pass++) for (size_t r=0;r<table.nrows;r++) {
          const struct swat3_dat_row *row=&table.rows[r];
          if (!sm_ieq(row->block,"Transitions") || row->ncols!=3) continue;
          int fallback=sm_ieq(row->cols[0],"default")&&sm_ieq(row->cols[1],"default");
          if (fallback != (pass==0)) continue;
          char *end=NULL;float seconds=strtof(row->cols[2],&end);
          if (!end || end==row->cols[2] || *end || !isfinite(seconds) || seconds<0 || seconds>10) continue;
          for (int from=0;from<SWAT3_CHAR_ANIM_COUNT;from++)
            for (int to=0;to<SWAT3_CHAR_ANIM_COUNT;to++)
              if (fallback || (sm_ieq(row->cols[0],names[from])&&sm_ieq(row->cols[1],names[to])))
                sim->character_transitions[role][from][to]=seconds;
        }
        swat3_fmt_free_dat(&table);
      }
      free(data);
    }
    for(int j=0;j<SWAT3_CHAR_ANIM_COUNT;j++) {
      if(bones==52&&(j==SWAT3_CHAR_COMPLY||j==SWAT3_CHAR_SECURED))continue;
      if(bones!=52&&j==SWAT3_CHAR_CUFF)continue;
      char name[96];snprintf(name,sizeof name,"%s_%s.GSA",prefix,suffix[j]);
      uint8_t *buf=NULL;size_t len=0;
      if(!swat3_vfs_slurp_basename(sim->vfs,name,&buf,&len)) {
        struct swat3_gsa *a=&sim->character_anims[role][j];
        if(!swat3_fmt_load_gsa(buf,len,a)&&a->nbones!=bones)swat3_fmt_free_gsa(a);
        free(buf);
      }
    }
  }
}

static struct swat3_mission_entry *find_mission(struct swat3_sim *sim, const char *map)
{
  for (size_t i = 0; i < sim->nmissions; i++) {
    if (sm_ieq(sim->missions[i].map_name, map))
      return &sim->missions[i];
  }
  return NULL;
}

static struct swat3_mission_entry *catalog_map(struct swat3_sim *sim, const char *map)
{
  struct swat3_mission_entry *m = find_mission(sim, map);
  if (m)
    return m;
  m = &sim->missions[sim->nmissions];
  if (!*map || strlen(map) >= sizeof m->map_name || strpbrk(map, "/\\"))
    return NULL;
  char scn[sizeof m->scn_file];
  snprintf(scn, sizeof scn, "%s.scn", map);
  if (!swat3_vfs_has_basename(sim->vfs, scn))
    return NULL;
  sim->nmissions++;
  snprintf(m->map_name, sizeof m->map_name, "%s", map);
  snprintf(m->scn_file, sizeof m->scn_file, "%s", scn);
  snprintf(m->slide_bmp, sizeof m->slide_bmp, "Loading_%s.bmp", map);
  return m;
}

static int catalog_set_briefing(struct swat3_mission_entry *m, const char *text)
{
  if (!text || !*text)
    return 0;
  size_t size = strlen(text) + 1;
  char *copy = malloc(size);
  if (!copy)
    return -1;
  memcpy(copy, text, size);
  free(m->briefing);
  m->briefing = copy;
  return 0;
}

static void catalog_set_bitmap(char *dest, size_t cap, const char *name)
{
  if (name[0] && strcmp(name, "0") && !sm_ieq(name, "default")) {
    const char *ext = strrchr(name, '.');
    snprintf(dest, cap, "%s%s", name, sm_ieq(ext, ".bmp") ? "" : ".bmp");
  }
}

static void catalog_map_labels(struct swat3_mission_entry *m,
                               const struct swat3_shell_strings *strings,
                               const char *short_key, const char *bitmap)
{
  const struct swat3_shell_string *title = swat3_shell_find_string(strings, short_key);
  if (title)
    snprintf(m->title, sizeof m->title, "%s", title->value);
  catalog_set_bitmap(m->estab_bmp, sizeof m->estab_bmp, bitmap);
}

static void catalog_read_strings(struct swat3_vfs *vfs, const char *path,
                                  struct swat3_shell_strings *out)
{
  uint8_t *data;
  size_t len;
  if (swat3_vfs_slurp(vfs, path, &data, &len) == 0) {
    swat3_fmt_parse_shell_strings((const char *)data, len, out, NULL);
    free(data);
  }
}

struct catalog_info {
  const char *map, *title, *briefing, *bitmap;
};

static struct catalog_info catalog_read_info(const struct swat3_mission_text *doc)
{
  struct catalog_info info = {0};
  for (size_t b = 0; b < doc->nblocks; b++) {
    const struct swat3_mission_block *block = &doc->blocks[b];
    if (block->section != SWAT3_SECTION_INFO)
      continue;
    for (size_t i = block->first_row; i < block->first_row + block->nrows; i++) {
      const char *const *fields = &doc->fields[doc->rows[i].first_field];
      if (sm_ieq(fields[0], "MapName"))
        info.map = fields[1];
      else if (sm_ieq(fields[0], "ShortName"))
        info.title = fields[1];
      else if (sm_ieq(fields[0], "[FullDesc]"))
        info.briefing = fields[1];
      else if (sm_ieq(fields[0], "Estab_Bmp"))
        info.bitmap = fields[1];
    }
  }
  return info;
}

static void catalog_info_title(struct swat3_mission_entry *m, const char *title)
{
  if (!title || !*title || sm_ieq(title, "n"))
    return;
  size_t len = strlen(title);
  if (len >= 2 && title[0] == '"' && title[len - 1] == '"') {
    title++;
    len -= 2;
  }
  if (len >= sizeof m->title)
    len = sizeof m->title - 1;
  memcpy(m->title, title, len);
  m->title[len] = '\0';
}

static int catalog_mission_info(struct swat3_vfs *vfs, struct swat3_mission_entry *m,
                                const struct swat3_shell_strings *strings)
{
  uint8_t *data;
  size_t len;
  if (swat3_vfs_slurp_mission(vfs, m->map_name, "data/missioninfo.dat", &data, &len))
    return 0;
  struct swat3_mission_text doc;
  int parsed = swat3_fmt_parse_mission_text((const char *)data, len,
                                            SWAT3_MISSION_INFO, &doc, NULL);
  free(data);
  if (parsed)
    return 0;

  int rc = 0;
  struct catalog_info info = catalog_read_info(&doc);
  if (sm_ieq(info.map, m->map_name)) {
    const char *const *load = NULL;
    for (size_t b = 0; b < doc.nblocks; b++) {
      const struct swat3_mission_block *block = &doc.blocks[b];
      for (size_t i = block->first_row; i < block->first_row + block->nrows; i++) {
        const char *const *fields = &doc.fields[doc.rows[i].first_field];
        if (!sm_ieq(fields[0], m->map_name))
          continue;
        if (block->section == SWAT3_SECTION_MAPS)
          catalog_map_labels(m, strings, fields[9], fields[10]);
        else if (block->section == SWAT3_SECTION_MAP_LOAD_DATA &&
                 (!load || !strcmp(fields[1], "0")))
          load = fields;
      }
    }
    if (load) {
      m->training = !strcmp(load[2], "1");
      catalog_set_bitmap(m->slide_bmp, sizeof m->slide_bmp, load[3]);
    }
    catalog_info_title(m, info.title);
    if (info.bitmap)
      catalog_set_bitmap(m->estab_bmp, sizeof m->estab_bmp, info.bitmap);
    rc = catalog_set_briefing(m, info.briefing);
  }
  swat3_fmt_free_mission_text(&doc);
  return rc;
}

static int catalog_scenario_fallbacks(struct swat3_sim *sim)
{
  for (size_t i = 0; i < sim->scenarios.count; i++) {
    const char *path = sim->scenarios.paths[i];
    uint8_t *data;
    size_t len;
    if (swat3_vfs_slurp(sim->vfs, path, &data, &len) != 0)
      continue;
    struct swat3_mission_text doc;
    int parsed = swat3_fmt_parse_mission_text((const char *)data, len,
                                              SWAT3_MISSION_SSE, &doc, NULL);
    free(data);
    if (parsed)
      continue;
    struct catalog_info info = catalog_read_info(&doc);
    struct swat3_mission_entry *m = find_mission(sim, info.map);
    int rc = 0;
    if (m) {
      if (!m->title[0])
        catalog_info_title(m, info.title);
      if (!m->briefing)
        rc = catalog_set_briefing(m, info.briefing);
    }
    swat3_fmt_free_mission_text(&doc);
    if (rc)
      return rc;
  }
  return 0;
}

static int load_catalog(struct swat3_sim *sim)
{
  struct swat3_vfs *vfs = sim->vfs;
  if (swat3_vfs_list(vfs, "scenarios", ".sse", &sim->scenarios) != 0 ||
      swat3_vfs_list(vfs, "campaigns", ".dat", &sim->campaigns) != 0 ||
      swat3_vfs_list(vfs, "mods", ".zip", &sim->mods) != 0)
    return -1;

  struct swat3_vfs_listing archives;
  if (swat3_vfs_list(vfs, "missions", ".zip", &archives) != 0)
    return -1;
  struct swat3_dat_table maps = {0};
  struct swat3_shell_strings strings = {0}, menu_strings = {0};
  uint8_t *data;
  size_t len;
  int rc = -1;
  if (swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/maps.dat", &data, &len) == 0) {
    int parsed = swat3_fmt_parse_dat((const char *)data, len, &maps);
    free(data);
    if (parsed != 0)
      goto done;
  }
  if (archives.count > SIZE_MAX - maps.nrows)
    goto done;
  size_t capacity = maps.nrows + archives.count;
  if (capacity) {
    sim->missions = calloc(capacity, sizeof *sim->missions);
    if (!sim->missions)
      goto done;
  }
  for (size_t i = 0; i < maps.nrows; i++) {
    const struct swat3_dat_row *row = &maps.rows[i];
    if (!sm_ieq(row->block, "MapLoadData") || row->ncols < 4 || sm_ieq(row->cols[0], "default"))
      continue;
    size_t before = sim->nmissions;
    struct swat3_mission_entry *m = catalog_map(sim, row->cols[0]);
    /* Keep the initial row as a fallback. Entry 0 owns the map-level metadata. */
    if (m && (sim->nmissions != before || strcmp(row->cols[1], "0") == 0)) {
      m->training = strcmp(row->cols[2], "1") == 0;
      catalog_set_bitmap(m->slide_bmp, sizeof m->slide_bmp, row->cols[3]);
    }
  }
  for (size_t i = 0; i < archives.count; i++) {
    const char *base = strrchr(archives.paths[i], '/') + 1;
    size_t name_len = strlen(base) - (sizeof ".zip" - 1);
    char map[sizeof sim->missions[0].map_name];
    if (name_len >= sizeof map)
      continue;
    memcpy(map, base, name_len);
    map[name_len] = '\0';
    catalog_map(sim, map);
  }
  catalog_read_strings(vfs, "strings.dat", &strings);
  catalog_read_strings(vfs, "SWATDATA/Data/Global/MenuStrings.dat", &menu_strings);
  for (size_t i = 0; i < maps.nrows; i++) {
    const struct swat3_dat_row *row = &maps.rows[i];
    if (!sm_ieq(row->block, "Maps") || row->ncols < 11)
      continue;
    struct swat3_mission_entry *m = find_mission(sim, row->cols[0]);
    if (m)
      catalog_map_labels(m, &strings, row->cols[9], row->cols[10]);
  }

  for (size_t i = 0; i < sim->nmissions; i++) {
    struct swat3_mission_entry *m = &sim->missions[i];
    /* Retail map briefings use MissionInfo plus the suffix of the map ID. */
    if (strlen(m->map_name) == sizeof "MissionA" - 1) {
      char key[sizeof "MissionInfoA"];
      snprintf(key, sizeof key, "%.7sInfo%c", m->map_name, m->map_name[7]);
      const struct swat3_shell_string *entry = swat3_shell_find_string(&menu_strings, key);
      if (entry && catalog_set_briefing(m, entry->value))
        goto done;
    }
    if (catalog_mission_info(vfs, m, &strings))
      goto done;
  }
  if (catalog_scenario_fallbacks(sim))
    goto done;
  for (size_t i = 0; i < sim->nmissions; i++) {
    struct swat3_mission_entry *m = &sim->missions[i];
    if (!m->title[0])
      snprintf(m->title, sizeof m->title, "%s", m->map_name);
  }
  rc = 0;

done:
  swat3_fmt_free_shell_strings(&menu_strings);
  swat3_fmt_free_shell_strings(&strings);
  swat3_fmt_free_dat(&maps);
  swat3_vfs_free_listing(&archives);
  return rc;
}

static int resolve_officer_skin(const struct swat3_roster_catalog *cat,
                                uint8_t officer_id, const char *team_fallback)
{
  if (cat && cat->officers && officer_id >= 1 && officer_id < SWAT3_ROSTER_COUNT) {
    const char *m = cat->officers[officer_id].model;
    if (m[0] && !sm_ieq(m, "swt")) {
      int sk = swat3_roster_find_skin(cat, m);
      if (sk >= 0)
        return sk;
    }
  }
  int sk = swat3_roster_find_skin(cat, team_fallback);
  if (sk < 0 && !sm_ieq(team_fallback, "swt_lgt"))
    sk = swat3_roster_find_skin(cat, "swt_lgt");
  return sk;
}

static uint8_t sanitize_swat_camo(const struct swat3_roster_catalog *cat,
                                  uint8_t cand)
{
  if (!cat || !cat->camos || cat->ncamos == 0)
    return SWAT3_CAMO_NONE;
  if (cand < cat->ncamos && cand < SWAT3_CAMO_NONE && cat->camos[cand].goodguy != 0)
    return cand;
  int good = swat3_roster_next_good_camo(cat, -1);
  return (good >= 0 && good < (int)SWAT3_CAMO_NONE)
         ? (uint8_t)good : SWAT3_CAMO_NONE;
}

static int16_t pack_skin_idx(int idx)
{
  return (idx >= 0 && (uint32_t)idx < (uint32_t)SWAT3_MAX_SKINS && idx <= INT16_MAX)
         ? (int16_t)idx : -1;
}

static uint8_t resolve_officer_armor(const struct swat3_sim *sim, uint8_t oid)
{
  int pa = -1;
  if (sim->roster.officers && oid < SWAT3_ROSTER_COUNT &&
      sim->roster.officers[oid].armor[0])
    pa = swat3_ballistics_find_armor(&sim->ballistics,
                                     sim->roster.officers[oid].armor);
  return (uint8_t)(pa >= 0 ? pa : sim->ballistics.armor_swt);
}

int swat3_sim_init(struct swat3_sim *sim, struct swat3_vfs *vfs)
{
  if (!sim)
    return -1;
  memset(sim, 0, sizeof *sim);
  sim->vfs = vfs;
  sim->rng_state = 0x53574154u;
  if (swat3_weapons_load(&sim->weapons, vfs) != 0 ||
      swat3_ballistics_load(&sim->ballistics, vfs) != 0 ||
      swat3_items_load(&sim->items, vfs) != 0 ||
      swat3_roster_load(&sim->roster, vfs) != 0) {
    swat3_sim_shutdown(sim);
    return -1;
  }
  sim->squad_id = 1;
  swat3_roster_select_squad(&sim->roster, 1, sim->squad_slots);
  sim->active_camo = sanitize_swat_camo(&sim->roster, 0);
  sim->player.officer_id = sim->squad_slots[0];
  sim->player.skin_idx = pack_skin_idx(resolve_officer_skin(&sim->roster,
                                                            sim->player.officer_id,
                                                            "swt_elem"));
  sim->player.inj.armor_id = resolve_officer_armor(sim, sim->player.officer_id);
  sim->player.kit.primary_wpn = sim->weapons.primary;
  sim->player.kit.active_wpn = sim->weapons.primary;
  sim->player.kit.sidearm = sim->weapons.sidearm;

  if (!vfs) {
    /* Synthetic mission entry for asset-free unit tests */
    sim->missions = calloc(1, sizeof *sim->missions);
    if (!sim->missions)
      return -1;
    struct swat3_mission_entry *m = &sim->missions[sim->nmissions++];
    snprintf(m->map_name, sizeof m->map_name, "synthetic");
    snprintf(m->scn_file, sizeof m->scn_file, "synthetic");
    snprintf(m->title, sizeof m->title, "Synthetic CQB Test House");
    if (catalog_set_briefing(m, "Unit test CQB house.")) {
      swat3_sim_shutdown(sim);
      return -1;
    }
    return 0;
  }

  if (load_catalog(sim) != 0) {
    swat3_sim_shutdown(sim);
    return -1;
  }

  /* Preload 3D character & weapon GSM meshes */
  try_load_gsm_asset(vfs, "SWT_BLUE_RIFL_HIGH.GSM", &sim->gsm_officer, &sim->has_gsm_officer);
  try_load_gsm_asset(vfs, "BG3_MAR_BRE_HIGH.GSM", &sim->gsm_suspect, &sim->has_gsm_suspect);
  if (!sim->has_gsm_suspect)
    try_load_gsm_asset(vfs, "BF1_ALL_BAI_HIGH.GSM", &sim->gsm_suspect, &sim->has_gsm_suspect);
  try_load_gsm_asset(vfs, "BF1_ALL_BAI_HIGH.GSM", &sim->gsm_hostage, &sim->has_gsm_hostage);

  for (size_t i = 0; i < sim->weapons.count; i++) {
    const struct swat3_weapon *gun = &sim->weapons.defs[i];
    char model[64];
    snprintf(model, sizeof model, "%s.gsm", gun->key);
    try_load_gsm_asset(vfs, model, &sim->gsm_wpns[i], &sim->has_gsm_wpn[i]);
    const char *alias = swat3_weapon_model(gun);
    if (!sim->has_gsm_wpn[i] && !sm_ieq(gun->key, alias)) {
      snprintf(model, sizeof model, "%s.gsm", alias);
      try_load_gsm_asset(vfs, model, &sim->gsm_wpns[i], &sim->has_gsm_wpn[i]);
    }
  }

  load_character_anims(sim);

  return 0;
}

static void clear_mission_skin_gsms(struct swat3_sim *sim)
{
  if (!sim)
    return;
  for (uint32_t i = 0; i < sim->nskin_gsms; i++)
    swat3_fmt_free_gsm(&sim->skin_gsms[i].gsm);
  sim->nskin_gsms = 0;
  sim->skin_gsm_cursor = 0;
}

void swat3_sim_shutdown(struct swat3_sim *sim)
{
  if (!sim)
    return;
  if (sim->loaded == 1)
    swat3_fmt_free_scn(&sim->scn);
  clear_mission_skin_gsms(sim);
  free(sim->skin_gsms);
  sim->skin_gsms = NULL;
  sim->cap_skin_gsms = 0;
  if (sim->has_gsm_officer) swat3_fmt_free_gsm(&sim->gsm_officer);
  if (sim->has_gsm_suspect) swat3_fmt_free_gsm(&sim->gsm_suspect);
  if (sim->has_gsm_hostage) swat3_fmt_free_gsm(&sim->gsm_hostage);
  for (size_t i = 0; i < sim->weapons.count; i++) {
    if (sim->has_gsm_wpn[i])
      swat3_fmt_free_gsm(&sim->gsm_wpns[i]);
  }
  for(int role=0;role<3;role++)for(int j=0;j<SWAT3_CHAR_ANIM_COUNT;j++)
    swat3_fmt_free_gsa(&sim->character_anims[role][j]);
  for (size_t i = 0; i < sim->nmissions; i++)
    free(sim->missions[i].briefing);
  free(sim->missions);
  swat3_vfs_free_listing(&sim->scenarios);
  swat3_vfs_free_listing(&sim->campaigns);
  swat3_vfs_free_listing(&sim->mods);
  swat3_roster_free(&sim->roster);
  memset(sim, 0, sizeof *sim);
}

static float find_floor_y(const struct swat3_scn *scn, float x, float y_ref, float z)
{
  if (!scn || scn->npolys == 0)
    return 0.0f;
  float best_y = -1e9f;
  for (uint32_t i = 0; i < scn->npolys; i++) {
    const struct swat3_scn_poly *p = &scn->polys[i];
    if (p->num_verts < 3 || p->plane_idx >= scn->nplanes)
      continue;
    const struct swat3_plane *pl = &scn->planes[p->plane_idx];
    if (fabsf(pl->ny) < 0.65f)
      continue;
    float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f, py_avg = 0.f;
    for (uint16_t k = 0; k < p->num_verts; k++) {
      struct swat3_vec3 v = scn->verts[scn->indices[p->first_corner + k]];
      if (v.x < x0) x0 = v.x;
      if (v.x > x1) x1 = v.x;
      if (v.z < z0) z0 = v.z;
      if (v.z > z1) z1 = v.z;
      py_avg += v.y;
    }
    py_avg /= (float)p->num_verts;
    if (x >= x0 - 8.f && x <= x1 + 8.f && z >= z0 - 8.f && z <= z1 + 8.f) {
      if (py_avg <= y_ref + 18.0f && py_avg > best_y)
        best_y = py_avg;
    }
  }
  return (best_y > -1e8f) ? best_y : 0.0f;
}

static void reset_kit(struct swat3_kit *kit, const struct swat3_weapon_catalog *catalog,
                      swat3_weapon_id primary, swat3_weapon_id sidearm)
{
  memset(kit, 0, sizeof *kit);
  kit->primary_wpn = swat3_weapon_get(catalog, primary) ? primary : catalog->primary;
  const struct swat3_weapon *secondary = swat3_weapon_get(catalog, sidearm);
  kit->sidearm = secondary && secondary->gun_class == SWAT3_GUN_PISTOL ? sidearm : catalog->sidearm;
  kit->active_wpn = kit->primary_wpn;
  kit->flashbangs = 4;
  kit->active_util = SWAT3_UTIL_FLASHBANG;
  kit->util_counts[SWAT3_UTIL_FLASHBANG] = 4;
  kit->util_counts[SWAT3_UTIL_CSGAS] = 2;
  kit->util_counts[SWAT3_UTIL_CHEMLITE] = 6;
  kit->util_counts[SWAT3_UTIL_SEMTEX] = 2;
  kit->util_counts[SWAT3_UTIL_TOOLKIT] = 1;
  kit->util_counts[SWAT3_UTIL_HANDCUFFS] = 4;
  kit->util_counts[SWAT3_UTIL_OPTIWAND] = 1;
  kit->channel_target = -1;
  for (size_t w = 0; w < catalog->count; w++) {
    for (int a = 0; a < 2; a++) {
      kit->mag_ammo[a][w] = catalog->defs[w].ammo[a].capacity;
      kit->reserve_ammo[a][w] = catalog->defs[w].ammo[a].reserve;
    }
  }
}

static void format_skin_lod0_gsm(char *dst, size_t cap,
                                 const struct swat3_roster_catalog *cat,
                                 int skin_idx)
{
  if (!dst || cap == 0)
    return;
  dst[0] = '\0';
  if (!cat || skin_idx < 0 || (uint32_t)skin_idx >= cat->nskins)
    return;
  const char *lod = cat->skins[skin_idx].lod0;
  if (!lod || !*lod || strcmp(lod, "0") == 0)
    return;
  size_t len = strlen(lod);
  int has_ext = (len >= 4 && sm_ieq(lod + len - 4, ".gsm"));
  snprintf(dst, cap, "%s%s", lod, has_ext ? "" : ".gsm");
}

static int is_skin_gsm_active(const struct swat3_sim *sim, const char *gsm_name)
{
  char tmp[64];
  format_skin_lod0_gsm(tmp, sizeof tmp, &sim->roster, (int)sim->player.skin_idx);
  if (tmp[0] && sm_ieq(tmp, gsm_name))
    return 1;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (!sim->npcs[i].active)
      continue;
    format_skin_lod0_gsm(tmp, sizeof tmp, &sim->roster, (int)sim->npcs[i].skin_idx);
    if (tmp[0] && sm_ieq(tmp, gsm_name))
      return 1;
  }
  return 0;
}

static void ensure_skin_gsm_cached(struct swat3_sim *sim, const char *gsm_name)
{
  if (!sim || !sim->vfs || !gsm_name || !*gsm_name)
    return;
  for (uint32_t i = 0; i < sim->nskin_gsms; i++) {
    if (sm_ieq(sim->skin_gsms[i].name, gsm_name))
      return;
  }
  struct swat3_gsm loaded;
  memset(&loaded, 0, sizeof loaded);
  int ok = 0;
  try_load_gsm_asset(sim->vfs, gsm_name, &loaded, &ok);
  if (!ok)
    return;
  if (sim->nskin_gsms >= 64u) {
    for (uint32_t step = 0; step < sim->nskin_gsms; step++) {
      uint32_t idx = (sim->skin_gsm_cursor + step) % sim->nskin_gsms;
      if (!is_skin_gsm_active(sim, sim->skin_gsms[idx].name)) {
        swat3_fmt_free_gsm(&sim->skin_gsms[idx].gsm);
        snprintf(sim->skin_gsms[idx].name, sizeof sim->skin_gsms[idx].name, "%s", gsm_name);
        sim->skin_gsms[idx].gsm = loaded;
        sim->skin_gsm_cursor = (idx + 1u) % sim->nskin_gsms;
        return;
      }
    }
    swat3_fmt_free_gsm(&loaded);
    return;
  }
  if (sim->nskin_gsms == sim->cap_skin_gsms) {
    uint32_t next_cap = sim->cap_skin_gsms ? sim->cap_skin_gsms * 2u : 8u;
    if (next_cap > 64u)
      next_cap = 64u;
    if (next_cap <= sim->cap_skin_gsms) {
      swat3_fmt_free_gsm(&loaded);
      return;
    }
    struct swat3_skin_gsm_entry *p =
        realloc(sim->skin_gsms, next_cap * sizeof *p);
    if (!p) {
      swat3_fmt_free_gsm(&loaded);
      return;
    }
    sim->skin_gsms = p;
    sim->cap_skin_gsms = next_cap;
  }
  struct swat3_skin_gsm_entry *e = &sim->skin_gsms[sim->nskin_gsms++];
  snprintf(e->name, sizeof e->name, "%s", gsm_name);
  e->gsm = loaded;
}

static void cache_skin_for_idx(struct swat3_sim *sim, int skin_idx)
{
  char gsm_name[64];
  format_skin_lod0_gsm(gsm_name, sizeof gsm_name, &sim->roster, skin_idx);
  if (gsm_name[0])
    ensure_skin_gsm_cached(sim, gsm_name);
}

static void refresh_lead_gear(struct swat3_sim *sim)
{
  int16_t lsk = pack_skin_idx(resolve_officer_skin(&sim->roster,
                                                   sim->player.officer_id,
                                                   "swt_elem"));
  sim->player.skin_idx = lsk;
  cache_skin_for_idx(sim, (int)lsk);
  sim->player.inj.armor_id = resolve_officer_armor(sim, sim->player.officer_id);
}

static int find_mission_by_name(const struct swat3_sim *sim,
                                const char *map_name, size_t *out_idx)
{
  if (!sim || !map_name || !*map_name || !out_idx)
    return 0;
  for (size_t i = 0; i < sim->nmissions; i++) {
    if (sm_ieq(sim->missions[i].map_name, map_name) ||
        sm_ieq(sim->missions[i].scn_file, map_name)) {
      *out_idx = i;
      return 1;
    }
  }
  return 0;
}

static int resolve_mission_idx(const struct swat3_sim *sim,
                               const char *map_or_idx, size_t *out_idx)
{
  if (!sim || sim->nmissions == 0 || !out_idx)
    return 0;
  if (!map_or_idx || !*map_or_idx) {
    *out_idx = 0;
    return 1;
  }
  if (find_mission_by_name(sim, map_or_idx, out_idx))
    return 1;
  if (map_or_idx[0] >= '0' && map_or_idx[0] <= '9') {
    char *end = NULL;
    unsigned long idx = strtoul(map_or_idx, &end, 10);
    if (end && *end == '\0' && idx < sim->nmissions) {
      *out_idx = (size_t)idx;
      return 1;
    }
  }
  return 0;
}

static void ensure_valid_squad_and_camo(struct swat3_sim *sim)
{
  if (sim->squad_id < 1 || sim->squad_id > 6)
    sim->squad_id = 1;
  int valid_slots = 1;
  for (int s = 0; s < 5 && valid_slots; s++) {
    if (sim->squad_slots[s] < 1 || sim->squad_slots[s] >= SWAT3_ROSTER_COUNT)
      valid_slots = 0;
    for (int k = 0; k < s && valid_slots; k++) {
      if (sim->squad_slots[s] == sim->squad_slots[k])
        valid_slots = 0;
    }
  }
  if (!valid_slots)
    swat3_roster_select_squad(&sim->roster, sim->squad_id, sim->squad_slots);
  sim->active_camo = sanitize_swat_camo(&sim->roster, sim->active_camo);
}

static void apply_officer_npc_roster(struct swat3_sim *sim, struct swat3_npc *o,
                                     const char *slot_tag,
                                     const char *skin_fallback, uint8_t oid)
{
  const struct swat3_officer_def *od =
      (sim->roster.officers && oid < SWAT3_ROSTER_COUNT)
      ? &sim->roster.officers[oid] : NULL;
  if (od && od->last[0])
    snprintf(o->name, sizeof o->name, "%s %.20s", slot_tag, od->last);
  else
    snprintf(o->name, sizeof o->name, "%s Officer", slot_tag);
  o->officer_id = oid;
  o->skin_idx = pack_skin_idx(resolve_officer_skin(&sim->roster, oid, skin_fallback));
  if (o->active)
    cache_skin_for_idx(sim, (int)o->skin_idx);
  o->inj.armor_id = resolve_officer_armor(sim, oid);
}

void swat3_sim_sync_roster_selection(struct swat3_sim *sim)
{
  if (!sim)
    return;
  ensure_valid_squad_and_camo(sim);
  sim->player.officer_id = sim->squad_slots[0];
  refresh_lead_gear(sim);
  if (sim->loaded == 0)
    return;
  static const char *const slot_tags[4] = { "Red 1", "Red 2", "Blue 1", "Blue 2" };
  static const char *const slot_skins[4] = { "swt_red", "swt_red", "swt_blue", "swt_blue" };
  int ord = 0;
  for (size_t i = 0; i < sim->nnpcs && ord < 4; i++) {
    struct swat3_npc *o = &sim->npcs[i];
    if (o->role != SWAT3_ROLE_OFFICER)
      continue;
    int sl = (sim->loaded == 2 && ord == 1) ? 3 : (ord + 1);
    ord++;
    apply_officer_npc_roster(sim, o, slot_tags[sl - 1], slot_skins[sl - 1],
                             sim->squad_slots[sl]);
  }
}

static int format_scn_filename(const char *src, char *dst, size_t cap)
{
  if (!src || !*src || !dst || cap == 0 || strpbrk(src, "/\\"))
    return -1;
  size_t mlen = strlen(src);
  int has_scn = (mlen >= 4 && sm_ieq(src + mlen - 4, ".scn"));
  size_t extra = has_scn ? 0u : 4u;
  if (mlen + extra >= cap)
    return -1;
  memcpy(dst, src, mlen);
  if (extra)
    memcpy(dst + mlen, ".scn", 4);
  dst[mlen + extra] = '\0';
  return 0;
}

static int load_mission_checked(struct swat3_sim *sim, const char *map_or_idx,
                                int check_sig, uint64_t expected_sig)
{
  if (!sim)
    return -1;
  int is_synth = (!map_or_idx || !*map_or_idx)
               ? (!sim->vfs)
               : sm_ieq(map_or_idx, "synthetic");
  size_t midx = 0;
  char next_map[64] = { 0 };
  struct swat3_scn next_scn = { 0 };
  struct swat3_roster_catalog staged_roster;
  memset(&staged_roster, 0, sizeof staged_roster);
  if (is_synth) {
    if (check_sig && expected_sig != 0ULL)
      return -1;
  } else {
    if (!sim->vfs)
      return -1;
    char fallback_scn[64];
    const char *scn_name = NULL;
    char raw_map[64] = { 0 };
    int from_zip = 0;
    uint8_t *sbuf = NULL;
    size_t slen = 0;
    if (sim->nmissions > 0) {
      if (!resolve_mission_idx(sim, map_or_idx, &midx))
        return -1;
      scn_name = sim->missions[midx].scn_file;
      snprintf(next_map, sizeof next_map, "%s", sim->missions[midx].map_name);
      if (swat3_vfs_slurp_basename(sim->vfs, scn_name, &sbuf, &slen) != 0)
        return -1;
    } else {
      if (!map_or_idx || !*map_or_idx) {
        scn_name = "missiona.scn";
      } else {
        if (format_scn_filename(map_or_idx, fallback_scn, sizeof fallback_scn) != 0)
          return -1;
        scn_name = fallback_scn;
      }
      snprintf(next_map, sizeof next_map, "%s", scn_name);
      snprintf(raw_map, sizeof raw_map, "%s", scn_name);
      size_t rlen = strlen(raw_map);
      if (rlen > 4 && sm_ieq(raw_map + rlen - 4, ".scn"))
        raw_map[rlen - 4] = '\0';
      char zip_sub[80];
      snprintf(zip_sub, sizeof zip_sub, "mission/%.63s", scn_name);
      if (raw_map[0] &&
          (swat3_vfs_slurp_mission(sim->vfs, raw_map, zip_sub, &sbuf, &slen) == 0 ||
           swat3_vfs_slurp_mission(sim->vfs, raw_map, scn_name, &sbuf, &slen) == 0)) {
        from_zip = 1;
      } else if (swat3_vfs_slurp_basename(sim->vfs, scn_name, &sbuf, &slen) != 0) {
        return -1;
      }
    }
    int rc = swat3_fmt_load_scn(sbuf, slen, &next_scn);
    free(sbuf);
    if (rc != 0)
      return -1;
    const char *overlay_map = (sim->nmissions > 0 && midx < sim->nmissions)
                            ? sim->missions[midx].map_name : raw_map;
    int allow_loose = (sim->nmissions > 0 && midx < sim->nmissions) ? 0 : !from_zip;
    if (swat3_roster_stage_mission_ex(&sim->roster, sim->vfs, overlay_map,
                                      allow_loose, &staged_roster) != 0) {
      swat3_fmt_free_scn(&next_scn);
      return -1;
    }
    if (check_sig && staged_roster.mission_signature != expected_sig) {
      swat3_roster_free(&staged_roster);
      swat3_fmt_free_scn(&next_scn);
      return -1;
    }
  }

  swat3_roster_rewind_mission(&sim->roster);
  clear_mission_skin_gsms(sim);
  if (sim->loaded == 1) {
    swat3_fmt_free_scn(&sim->scn);
    sim->loaded = 0;
  }

  sim->ndoors = 0;
  memset(sim->doors, 0, sizeof sim->doors);
  sim->nnpcs = 0;
  memset(sim->npcs, 0, sizeof sim->npcs);
  sim->ndrops = 0;
  memset(sim->drops, 0, sizeof sim->drops);
  sim->disarmed_devices = 0;
  sim->nthrown = 0;
  memset(sim->thrown, 0, sizeof sim->thrown);
  sim->ngas_clouds = 0;
  memset(sim->gas_clouds, 0, sizeof sim->gas_clouds);
  sim->nchemlites = 0;
  memset(sim->chemlites, 0, sizeof sim->chemlites);
  sim->ndecals = 0;
  sim->decal_cursor = 0;
  memset(sim->decals, 0, sizeof sim->decals);
  memset(sim->sub_xfms, 0, sizeof sim->sub_xfms);
  memset(&sim->score, 0, sizeof sim->score);
  sim->prev_actions = 0;
  memset(sim->slot_prev_actions, 0, sizeof sim->slot_prev_actions);
  memset(sim->radio_log, 0, sizeof sim->radio_log);
  sim->loaded_map[0] = '\0';
  sim->tick = 0;
  sim->rng_state = 0x51a70003u;
  sim->flash_blind = 0.0f;
  sim->active_cmd = SWAT3_CMD_FALL_IN;

  ensure_valid_squad_and_camo(sim);

  swat3_weapon_id keep_pri = sim->player.kit.primary_wpn;
  swat3_weapon_id keep_sidearm = sim->player.kit.sidearm;
  memset(&sim->player, 0, sizeof sim->player);
  sim->player.health = 100;
  sim->player.officer_id = sim->squad_slots[0];
  refresh_lead_gear(sim);
  reset_kit(&sim->player.kit, &sim->weapons, keep_pri, keep_sidearm);

  if (is_synth) {
    swat3_sa_init(&sim->sa);
    swat3_sa_add_cell(&sim->sa, "entry",
                      (struct swat3_vec3){ -200, -10, -200 },
                      (struct swat3_vec3){  400, 120,  200 }, 0.85f, 22.f, 0.3f);
    sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
    sim->player.yaw_rad = 0.0f;

    /* 2 officers + 1 suspect + 1 hostage (roster-backed) */
    for (int i = 0; i < 2; i++) {
      struct swat3_npc *o = &sim->npcs[sim->nnpcs++];
      memset(o, 0, sizeof *o);
      o->active = 1;
      o->role = SWAT3_ROLE_OFFICER;
      o->state = SWAT3_NPC_IDLE;
      apply_officer_npc_roster(sim, o, i == 0 ? "Red 1" : "Blue 1",
                               i == 0 ? "swt_red" : "swt_blue",
                               sim->squad_slots[i == 0 ? 1 : 3]);
      o->pos = (struct swat3_vec3){ -40.f, 0.f, i == 0 ? -24.f : 24.f };
      o->health = 100;
      o->kit = sim->player.kit;
    }
    struct swat3_npc *sus = &sim->npcs[sim->nnpcs++];
    sus->active = 1;
    sus->role = SWAT3_ROLE_SUSPECT;
    sus->state = SWAT3_NPC_IDLE;
    sus->skin_idx = -1;
    snprintf(sus->name, sizeof sus->name, "Martin Brenner");
    sus->pos = (struct swat3_vec3){ 120.f, 0.f, 0.f };
    sus->yaw_rad = 3.1415926f;
    sus->health = 100;
    sus->morale = 0.65f;
    sus->armed = 1;
    sus->inj.armor_id = (uint8_t)sim->ballistics.armor_default;
    sim->score.suspects_total = 1;

    struct swat3_npc *hos = &sim->npcs[sim->nnpcs++];
    hos->active = 1;
    hos->role = SWAT3_ROLE_HOSTAGE;
    hos->state = SWAT3_NPC_IDLE;
    hos->skin_idx = -1;
    snprintf(hos->name, sizeof hos->name, "Alice Jenkins");
    hos->pos = (struct swat3_vec3){ 180.f, 0.f, 40.f };
    hos->health = 100;
    hos->morale = 0.20f;
    hos->inj.armor_id = (uint8_t)sim->ballistics.armor_default;
    sim->score.hostages_total = 1;

    snprintf(sim->loaded_map, sizeof sim->loaded_map, "synthetic");
    sim->loaded = 2;
    swat3_sim_push_radio(sim, "TOC to 10-David: Entry authorized. Maintain RoE.");
    return 0;
  }

  /* Match mission in catalog (infallibly commit staged mission overlay) */
  sim->current_mission = midx;
  snprintf(sim->loaded_map, sizeof sim->loaded_map, "%s", next_map);
  sim->scn = next_scn;
  swat3_roster_commit_staged_mission(&sim->roster, &staged_roster);
  refresh_lead_gear(sim);
  sim->loaded = 1;

  swat3_sa_build_from_scn(&sim->sa, &sim->scn);

  /* Extract Door entities */
  for (uint32_t e = 0; e < sim->scn.nentities && sim->ndoors < SWAT3_MAX_DOORS; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "Door"))
      continue;
    if (ent->model_idx < 1 || (uint32_t)ent->model_idx > sim->scn.nsubmodels || ent->model_idx > 256)
      continue;
    struct swat3_door *d = &sim->doors[sim->ndoors++];
    memset(d, 0, sizeof *d);
    d->submodel_idx = ent->model_idx - 1;
    parse_v3(swat3_scn_ent_get(ent, "Origin"), &d->hinge);
    if (parse_v3(swat3_scn_ent_get(ent, "Origin2"), &d->latch) != 0)
      d->latch = d->hinge;
    if ((d->latch.x - d->hinge.x) * (d->latch.x - d->hinge.x) +
        (d->latch.z - d->hinge.z) * (d->latch.z - d->hinge.z) < 4.0f) {
      const struct swat3_scn_submodel *sm = &sim->scn.submodels[d->submodel_idx];
      float best_d2 = 0.0f;
      for (uint32_t vi = 0; vi < sm->nverts; vi++) {
        float vx = sm->verts[vi].x - d->hinge.x;
        float vz = sm->verts[vi].z - d->hinge.z;
        float d2 = vx * vx + vz * vz;
        if (d2 > best_d2) {
          best_d2 = d2;
          d->latch.x = sm->verts[vi].x;
          d->latch.y = d->hinge.y;
          d->latch.z = sm->verts[vi].z;
        }
      }
    }
    const char *ma = swat3_scn_ent_get(ent, "MaxAngle");
    d->max_deg = ma ? (float)atof(ma) : 110.0f;
    if (fabsf(d->max_deg) < 30.0f)
      d->max_deg = 105.0f;
    const char *sf_s = swat3_scn_ent_get(ent, "spawnflags");
    unsigned long sf = sf_s ? strtoul(sf_s, NULL, 10) : 0ul;
    d->spawnflags = (uint16_t)(sf & 0xfffful);
    if (sf & 1ul) {
      d->open_deg = d->max_deg;
      d->target_deg = d->max_deg;
    }
    if (sf & 2ul)
      d->locked = 1;
    const char *th_s = swat3_scn_ent_get(ent, "Thickness");
    float th = th_s ? (float)atof(th_s) : 0.0f;
    if (!isfinite(th) || th < 0.0f) th = 0.0f;
    else if (th > 64.0f) th = 64.0f;
    if (sf & 16ul) {
      d->material = (uint8_t)SWAT3_MAT_GLASS;
      d->thickness_in = th > 0.f ? th : 0.5f;
    } else if (sf & 32ul) {
      d->material = (uint8_t)SWAT3_MAT_SHEET_METAL;
      d->thickness_in = th > 0.f ? th : 1.5f;
    } else {
      d->material = (uint8_t)SWAT3_MAT_WOOD;
      d->thickness_in = th > 0.f ? th : 2.0f;
    }
    sim->sub_xfms[d->submodel_idx].hinge = d->hinge;
    sim->sub_xfms[d->submodel_idx].yaw_deg = d->open_deg;
    if (fabsf(d->open_deg) > 1.f)
      swat3_sa_set_door_open(&sim->sa, (int)(sim->ndoors - 1), 1.0f);
  }

  /* Find swt_start Position="0" (player) + officer spawns */
  int found_start = 0;
  struct swat3_vec3 off_starts[4];
  int noff_starts = 0;
  for (uint32_t e = 0; e < sim->scn.nentities; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "swt_start"))
      continue;
    struct swat3_vec3 org = { 0, 0, 0 };
    if (parse_v3(swat3_scn_ent_get(ent, "origin"), &org) != 0)
      continue;
    const char *pos_s = swat3_scn_ent_get(ent, "Position");
    int pos_id = pos_s ? atoi(pos_s) : 0;
    const char *ang_s = swat3_scn_ent_get(ent, "angle");
    float ang_deg = ang_s ? (float)atof(ang_s) : 90.0f;

    float fy = find_floor_y(&sim->scn, org.x, org.y - 32.0f, org.z);
    if (!found_start || pos_id == 0) {
      sim->player.pos.x = org.x;
      sim->player.pos.y = fy;
      sim->player.pos.z = org.z;
      sim->player.yaw_rad = ang_deg * (3.14159265f / 180.0f);
      found_start = 1;
    } else if (noff_starts < 4) {
      off_starts[noff_starts] = (struct swat3_vec3){ org.x, fy, org.z };
      noff_starts++;
    }
  }

  /* Spawn 4-officer LAPD SWAT Element from selected squad roster */
  static const char *const slot_tags[4] = { "Red 1", "Red 2", "Blue 1", "Blue 2" };
  static const char *const slot_skins[4] = { "swt_red", "swt_red", "swt_blue", "swt_blue" };
  float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
  float rx = fz, rz = -fx;
  for (int i = 0; i < 4 && sim->nnpcs < SWAT3_MAX_NPCS; i++) {
    struct swat3_npc *o = &sim->npcs[sim->nnpcs++];
    memset(o, 0, sizeof *o);
    o->active = 1;
    o->role = SWAT3_ROLE_OFFICER;
    o->state = SWAT3_NPC_IDLE;
    apply_officer_npc_roster(sim, o, slot_tags[i], slot_skins[i],
                             sim->squad_slots[i + 1]);
    if (i < noff_starts) {
      o->pos = off_starts[i];
    } else {
      float back = 44.0f + (float)(i / 2) * 30.0f;
      float side = (i & 1) ? 24.0f : -24.0f;
      o->pos.x = sim->player.pos.x - fx * back + rx * side;
      o->pos.z = sim->player.pos.z - fz * back + rz * side;
      o->pos.y = find_floor_y(&sim->scn, o->pos.x, sim->player.pos.y, o->pos.z);
    }
    o->yaw_rad = sim->player.yaw_rad;
    o->health = 100;
    o->kit = sim->player.kit;
  }

  /* Spawn char_start entities + populate interior cells for full CQB sweep */
  for (uint32_t e = 0; e < sim->scn.nentities && sim->nnpcs < SWAT3_MAX_NPCS; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    if (!sm_ieq(swat3_scn_ent_get(ent, "classname"), "char_start"))
      continue;
    struct swat3_vec3 org = { 0, 0, 0 };
    if (parse_v3(swat3_scn_ent_get(ent, "origin"), &org) != 0)
      continue;
    struct swat3_npc *n = &sim->npcs[sim->nnpcs++];
    memset(n, 0, sizeof *n);
    n->active = 1;
    const char *tp = swat3_scn_ent_get(ent, "Type");
    int tval = tp ? atoi(tp) : 3;
    n->role = (tval == 1 || tval == 2) ? SWAT3_ROLE_HOSTAGE : SWAT3_ROLE_SUSPECT;
    n->state = SWAT3_NPC_IDLE;
    const char *ck = swat3_scn_ent_get(ent, "Character");
    const char *tn = swat3_scn_ent_get(ent, "TargetName");
    const char *sk_key = swat3_scn_ent_get(ent, "Skin");
    snprintf(n->name, sizeof n->name, "%s", tn ? tn : (ck ? ck : "Suspect"));
    n->pos.x = org.x;
    n->pos.z = org.z;
    n->pos.y = find_floor_y(&sim->scn, org.x, org.y - 24.f, org.z);
    const char *ang = swat3_scn_ent_get(ent, "angle");
    n->yaw_rad = (ang ? (float)atof(ang) : 270.0f) * (3.14159265f / 180.0f);
    n->health = 100;
    n->morale = (n->role == SWAT3_ROLE_SUSPECT) ? 0.62f : 0.15f;
    n->armed = (n->role == SWAT3_ROLE_SUSPECT);
    n->inj.armor_id = (uint8_t)sim->ballistics.armor_default;
    n->skin_idx = -1;
    int ci = swat3_roster_find_char(&sim->roster, ck ? ck : tn);
    if (ci >= 0) {
      const struct swat3_char_def *cd = &sim->roster.chars[ci];
      if (cd->display_name[0])
        snprintf(n->name, sizeof n->name, "%.31s", cd->display_name);
      const char *model_key = (sk_key && *sk_key) ? sk_key : cd->model;
      int si = swat3_roster_find_skin(&sim->roster, model_key);
      n->skin_idx = pack_skin_idx(si);
      cache_skin_for_idx(sim, (int)n->skin_idx);
      int ca = cd->armor[0] ? swat3_ballistics_find_armor(&sim->ballistics, cd->armor) : -1;
      if (ca >= 0)
        n->inj.armor_id = (uint8_t)ca;
      if (n->role == SWAT3_ROLE_SUSPECT && (cd->aggression > 0 || cd->stress > 0)) {
        float ag = (float)(cd->aggression > 10 ? 10 : cd->aggression);
        float st = (float)(cd->stress > 10 ? 10 : cd->stress);
        float m = 0.40f + 0.04f * ag - 0.015f * st;
        if (m < 0.25f) m = 0.25f;
        else if (m > 0.90f) m = 0.90f;
        n->morale = m;
      }
    } else if (sk_key && *sk_key) {
      int si = swat3_roster_find_skin(&sim->roster, sk_key);
      n->skin_idx = pack_skin_idx(si);
      cache_skin_for_idx(sim, (int)n->skin_idx);
    }
    if (n->role == SWAT3_ROLE_SUSPECT) sim->score.suspects_total++;
    else sim->score.hostages_total++;
  }

  /* Populate interior room contacts from SA cells if scenario spawns are < 4 */
  for (int c = 0; c < sim->sa.ncells &&
       (sim->score.suspects_total + sim->score.hostages_total) < 4 &&
       sim->nnpcs < SWAT3_MAX_NPCS; c++) {
    const char *cn = sim->sa.cells[c].name;
    if (strstr(cn, "outside") || strstr(cn, "porch") || strstr(cn, "view"))
      continue;
    struct swat3_vec3 cp = sim->sa.cells[c].center;
    float dx = cp.x - sim->player.pos.x, dz = cp.z - sim->player.pos.z;
    if (dx * dx + dz * dz < 160.f * 160.f)
      continue;

    struct swat3_npc *n = &sim->npcs[sim->nnpcs++];
    memset(n, 0, sizeof *n);
    n->active = 1;
    int is_hos = ((sim->score.suspects_total + sim->score.hostages_total) % 2 == 1);
    n->role = is_hos ? SWAT3_ROLE_HOSTAGE : SWAT3_ROLE_SUSPECT;
    n->state = SWAT3_NPC_IDLE;
    snprintf(n->name, sizeof n->name, "%s", is_hos ? "Resident Civilian" : "Armed Suspect");
    n->pos.x = cp.x;
    n->pos.z = cp.z;
    n->pos.y = find_floor_y(&sim->scn, cp.x, cp.y, cp.z);
    n->yaw_rad = atan2f(sim->player.pos.z - cp.z, sim->player.pos.x - cp.x);
    n->health = 100;
    n->morale = is_hos ? 0.15f : 0.58f;
    n->armed = !is_hos;
    n->inj.armor_id = (uint8_t)sim->ballistics.armor_default;
    if (is_hos) sim->score.hostages_total++;
    else sim->score.suspects_total++;
  }

  swat3_sim_push_radio(sim, "TOC to 10-David: High-Risk Warrant active. Proceed.");
  swat3_sim_push_radio(sim, "Red 1: Element stacked and ready on your command.");
  return 0;
}

int swat3_sim_load_mission(struct swat3_sim *sim, const char *map_or_idx)
{
  return load_mission_checked(sim, map_or_idx, 0, 0ULL);
}

int swat3_sim_raycast_pose(const struct swat3_sim *sim,
                           struct swat3_vec3 eye, float yaw_rad, float pitch_rad,
                           float max_dist, int *out_npc_idx, float *out_dist)
{
  if (out_npc_idx) *out_npc_idx = -1;
  if (out_dist) *out_dist = max_dist;
  if (!sim)
    return 0;

  float cp = cosf(pitch_rad), sp = sinf(pitch_rad);
  struct swat3_vec3 dir = { cosf(yaw_rad) * cp, sp, sinf(yaw_rad) * cp };

  /* Find nearest wall hit first */
  float wall_t = max_dist;
  if (sim->loaded == 1) {
    for (uint32_t i = 0; i < sim->scn.npolys; i++) {
      const struct swat3_scn_poly *p = &sim->scn.polys[i];
      if (p->num_verts < 3 || p->plane_idx >= sim->scn.nplanes || sm_nonblocking_poly(p, 1))
        continue;
      const struct swat3_plane *pl = &sim->scn.planes[p->plane_idx];
      float denom = pl->nx * dir.x + pl->ny * dir.y + pl->nz * dir.z;
      if (fabsf(denom) < 1e-4f)
        continue;
      float num = pl->dist - (pl->nx * eye.x + pl->ny * eye.y + pl->nz * eye.z);
      float t = num / denom;
      if (t <= 0.01f || t >= wall_t)
        continue;
      struct swat3_vec3 hp = {
        eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t
      };
      float x0 = 1e30f, y0 = 1e30f, z0 = 1e30f;
      float x1 = -1e30f, y1 = -1e30f, z1 = -1e30f;
      for (uint16_t k = 0; k < p->num_verts; k++) {
        struct swat3_vec3 v = sim->scn.verts[sim->scn.indices[p->first_corner + k]];
        if (v.x < x0) x0 = v.x;
        if (v.x > x1) x1 = v.x;
        if (v.y < y0) y0 = v.y;
        if (v.y > y1) y1 = v.y;
        if (v.z < z0) z0 = v.z;
        if (v.z > z1) z1 = v.z;
      }
      if (hp.x >= x0 - 2.f && hp.x <= x1 + 2.f &&
          hp.y >= y0 - 2.f && hp.y <= y1 + 2.f &&
          hp.z >= z0 - 2.f && hp.z <= z1 + 2.f)
        wall_t = t;
    }
  }

  /* Ray vs Door panels (rotated hinge->latch span + closed submodel geometry) */
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    float vx0 = d->latch.x - d->hinge.x;
    float vz0 = d->latch.z - d->hinge.z;
    if (vx0 * vx0 + vz0 * vz0 > 1.0f) {
      float rad = d->open_deg * (3.14159265f / 180.0f);
      float ca = cosf(rad), sa_a = sinf(rad);
      float vx = vx0 * ca - vz0 * sa_a;
      float vz = vx0 * sa_a + vz0 * ca;
      float det = vx * dir.z - vz * dir.x;
      if (fabsf(det) > 1e-4f) {
        float dx0 = d->hinge.x - eye.x;
        float dz0 = d->hinge.z - eye.z;
        float t = (vx * dz0 - vz * dx0) / det;
        float u = (dir.x * dz0 - dir.z * dx0) / det;
        float hy = eye.y + dir.y * t;
        if (t > 0.01f && t < wall_t && u >= -0.05f && u <= 1.05f &&
            hy >= d->hinge.y - 4.0f && hy <= d->hinge.y + 88.0f)
          wall_t = t;
      }
    }
    if (sim->loaded == 1 && fabsf(d->open_deg) < 25.0f &&
        d->submodel_idx >= 0 && (uint32_t)d->submodel_idx < sim->scn.nsubmodels) {
      const struct swat3_scn_submodel *sm = &sim->scn.submodels[d->submodel_idx];
      for (uint32_t i = 0; i < sm->npolys; i++) {
        const struct swat3_scn_poly *p = &sm->polys[i];
        if (p->num_verts < 3 || p->plane_idx >= sm->nplanes || sm_nonblocking_poly(p, 1))
          continue;
        const struct swat3_plane *pl = &sm->planes[p->plane_idx];
        float denom = pl->nx * dir.x + pl->ny * dir.y + pl->nz * dir.z;
        if (fabsf(denom) < 1e-4f)
          continue;
        float num = pl->dist - (pl->nx * eye.x + pl->ny * eye.y + pl->nz * eye.z);
        float t = num / denom;
        if (t <= 0.01f || t >= wall_t)
          continue;
        struct swat3_vec3 hp = {
          eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t
        };
        float x0 = 1e30f, y0 = 1e30f, z0 = 1e30f;
        float x1 = -1e30f, y1 = -1e30f, z1 = -1e30f;
        for (uint16_t k = 0; k < p->num_verts; k++) {
          uint32_t vi = sm->indices[p->first_corner + k];
          if (vi >= sm->nverts)
            continue;
          struct swat3_vec3 v = sm->verts[vi];
          if (v.x < x0) x0 = v.x;
          if (v.x > x1) x1 = v.x;
          if (v.y < y0) y0 = v.y;
          if (v.y > y1) y1 = v.y;
          if (v.z < z0) z0 = v.z;
          if (v.z > z1) z1 = v.z;
        }
        if (hp.x >= x0 - 2.f && hp.x <= x1 + 2.f &&
            hp.y >= y0 - 2.f && hp.y <= y1 + 2.f &&
            hp.z >= z0 - 2.f && hp.z <= z1 + 2.f)
          wall_t = t;
      }
    }
  }

  /* Ray vs NPC cylinder (radius 18", height 68" standing / 44" kneeling) */
  int best_idx = -1;
  float best_t = wall_t;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    float ox = n->pos.x - eye.x, oz = n->pos.z - eye.z;
    float h_dot = ox * dir.x + oz * dir.z;
    float d2 = dir.x * dir.x + dir.z * dir.z;
    if (d2 < 1e-5f || h_dot <= 0.f)
      continue;
    float t = h_dot / d2;
    if (t >= best_t)
      continue;
    struct swat3_vec3 hp = {
      eye.x + dir.x * t, eye.y + dir.y * t, eye.z + dir.z * t
    };
    float rx = hp.x - n->pos.x, rz = hp.z - n->pos.z;
    float rad = 18.5f;
    float top = (n->state == SWAT3_NPC_SURRENDERING || n->state == SWAT3_NPC_CUFFED)
                ? (n->pos.y + 46.0f) : (n->pos.y + 70.0f);
    if (rx * rx + rz * rz <= rad * rad &&
        hp.y >= n->pos.y - 4.0f && hp.y <= top) {
      best_t = t;
      best_idx = (int)i;
    }
  }

  if (out_dist) *out_dist = best_t;
  if (best_idx >= 0) {
    if (out_npc_idx) *out_npc_idx = best_idx;
    return 1;
  }
  return 0;
}

void swat3_sim_shout_compliance(struct swat3_sim *sim)
{
  if (!sim)
    return;
  swat3_sim_push_radio(sim, "10-David: LAPD SWAT! Drop your weapon! Hands up!");
  swat3_ai_notify_event(sim, SWAT3_SA_SHOUT, sim->player.pos);
}

void swat3_sim_deploy_flashbang(struct swat3_sim *sim)
{
  if (!sim || sim->player.kit.flashbangs <= 0)
    return;
  sim->player.kit.flashbangs--;
  sim->player.kit.util_counts[SWAT3_UTIL_FLASHBANG] =
    (uint8_t)sim->player.kit.flashbangs;
  struct swat3_vec3 eye = {
    sim->player.pos.x,
    sim->player.pos.y + (sim->player.crouched ? 38.0f : 60.0f),
    sim->player.pos.z
  };
  float deploy_dist = 110.0f;
  (void)swat3_sim_raycast_pose(sim, eye, sim->player.yaw_rad, 0.0f,
                               110.0f, NULL, &deploy_dist);
  if (deploy_dist < 110.0f)
    deploy_dist = (deploy_dist > 8.0f) ? (deploy_dist - 8.0f)
                                       : fmaxf(0.0f, deploy_dist * 0.5f);
  struct swat3_vec3 b_orig = {
    sim->player.pos.x,
    sim->player.pos.y + 24.0f,
    sim->player.pos.z
  };
  struct swat3_vec3 bpos = {
    sim->player.pos.x + cosf(sim->player.yaw_rad) * deploy_dist,
    sim->player.pos.y + 24.0f,
    sim->player.pos.z + sinf(sim->player.yaw_rad) * deploy_dist
  };
  bpos = swat3_items_clamp_los(sim, b_orig, bpos);
  swat3_sim_push_radio(sim, "10-David: Deploying Flashbang - clear the threshold!");
  swat3_items_detonate_flashbang(sim, bpos);
}

/* Presentation observation of the same pose/occlusion used by gameplay. This
 * does not change the raycast result, consume RNG, or alter an interaction. */
static void notify_trigger_ray(struct swat3_sim *sim,struct swat3_vec3 eye,
                                float yaw,float pitch,float limit,unsigned cause)
{
  if(!sim->scene_sink||sim->loaded!=1)return;
  float origin[3]={eye.x,eye.y,eye.z};
  float cp=cosf(pitch),dir[3]={cosf(yaw)*cp,sinf(pitch),sinf(yaw)*cp};
  int nearest=-1;float distance=limit;
  for(uint32_t i=0;i<sim->scn.nentities;i++) {
    const struct swat3_scn_entity *e=&sim->scn.entities[i];
    const char *cls=swat3_scn_ent_get(e,"classname"),*flags=swat3_scn_ent_get(e,"spawnflags");
    if((!sm_ieq(cls,"Trigger")&&!sm_ieq(cls,"Trigger_Device"))||!flags||
       e->model_idx<=0||(uint32_t)e->model_idx>sim->scn.nsubmodels)continue;
    char *end;unsigned long bits=strtoul(flags,&end,10);
    while(*end==' '||*end=='\t')end++;
    if(end==flags||*end||*flags=='-'||bits>0x7fffffffUL||!(bits&cause))continue;
    const struct swat3_scn_submodel *m=&sim->scn.submodels[e->model_idx-1];
    float low[3]={m->bmin.x,m->bmin.y,m->bmin.z},high[3]={m->bmax.x,m->bmax.y,m->bmax.z};
    float enter=0,leave=distance;int intersects=1;
    for(int axis=0;axis<3;axis++) {
      if(!isfinite(low[axis])||!isfinite(high[axis])||low[axis]>high[axis]){intersects=0;break;}
      if(fabsf(dir[axis])<1e-6f) {
        if(origin[axis]<low[axis]||origin[axis]>high[axis]){intersects=0;break;}
      } else {
        float a=(low[axis]-origin[axis])/dir[axis],b=(high[axis]-origin[axis])/dir[axis];
        if(a>b){float swap=a;a=b;b=swap;}
        enter=fmaxf(enter,a);leave=fminf(leave,b);
        if(enter>leave){intersects=0;break;}
      }
    }
    if(intersects&&(nearest<0||enter<distance)) {
      if(sim->scene_ready&&!sim->scene_ready(sim->scene_ctx,i,cause,sim->tick))continue;
      nearest=(int)i;distance=enter;
    }
  }
  if(nearest>=0)sim->scene_sink(sim->scene_ctx,(uint32_t)nearest,cause);
}

static void notify_trigger_use(struct swat3_sim *sim,struct swat3_vec3 pos,float yaw,float pitch,float height)
{
  if(!sim->scene_sink)return;
  pos.y+=height;float distance=125;
  (void)swat3_sim_raycast_pose(sim,pos,yaw,pitch,distance,NULL,&distance);
  notify_trigger_ray(sim,pos,yaw,pitch,distance,16);
}

void swat3_sim_use_interact(struct swat3_sim *sim)
{
  if (!sim)
    return;
  notify_trigger_use(sim,sim->player.pos,sim->player.yaw_rad,sim->player.pitch_rad,
                     sim->player.crouched?38:60);
  /* 1. Restrain nearby surrendering suspect/hostage */
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER ||
        n->state != SWAT3_NPC_SURRENDERING)
      continue;
    float dx = n->pos.x - sim->player.pos.x, dz = n->pos.z - sim->player.pos.z;
    if (dx * dx + dz * dz <= 92.f * 92.f) {
      n->state = SWAT3_NPC_CUFFED;
      n->reported_toc = 1;
      sim->score.toc_reports++;
      swat3_sim_push_radio(sim, "10-David to TOC: Subject cuffed and ready for evac.");
      return;
    }
  }
  /* 2. Secure nearby dropped weapon evidence */
  for (size_t i = 0; i < sim->ndrops; i++) {
    if (sim->drops[i].active && !sim->drops[i].secured) {
      float dx = sim->drops[i].pos.x - sim->player.pos.x;
      float dz = sim->drops[i].pos.z - sim->player.pos.z;
      if (dx * dx + dz * dz <= 88.f * 88.f) {
        sim->drops[i].secured = 1;
        sim->score.evidence_secured++;
        swat3_sim_push_radio(sim, "10-David to TOC: Weapon secured for evidence.");
        return;
      }
    }
  }
  /* 3. Toggle nearest Door within 120 inches */
  int best_d = -1;
  float best_dist2 = 125.f * 125.f;
  for (size_t i = 0; i < sim->ndoors; i++) {
    struct swat3_vec3 mid = {
      0.5f * (sim->doors[i].hinge.x + sim->doors[i].latch.x),
      sim->doors[i].hinge.y,
      0.5f * (sim->doors[i].hinge.z + sim->doors[i].latch.z)
    };
    float dx = mid.x - sim->player.pos.x, dz = mid.z - sim->player.pos.z;
    float dy = fabsf(mid.y - sim->player.pos.y);
    float d2 = dx * dx + dz * dz;
    if (dy < 72.f && d2 < best_dist2) {
      best_dist2 = d2;
      best_d = (int)i;
    }
  }
  if (best_d >= 0) {
    struct swat3_door *d = &sim->doors[best_d];
    if (d->locked && fabsf(d->target_deg) < 5.0f) {
      swat3_sim_push_radio(sim, "10-David: Door is locked - use Toolkit or C2.");
      return;
    }
    d->target_deg = (fabsf(d->target_deg) < 5.0f) ? d->max_deg : 0.0f;
    swat3_ai_notify_event(sim, SWAT3_SA_DOOR, d->hinge);
  }
}

void swat3_sim_issue_command(struct swat3_sim *sim, enum swat3_elem_cmd cmd)
{
  if (!sim || cmd < 0 || cmd >= SWAT3_CMD_COUNT)
    return;
  sim->active_cmd = cmd;
  sim->command_generation++;
  sim->cmd_target.x = sim->player.pos.x + cosf(sim->player.yaw_rad) * 165.0f;
  sim->cmd_target.y = sim->player.pos.y;
  sim->cmd_target.z = sim->player.pos.z + sinf(sim->player.yaw_rad) * 165.0f;

  switch (cmd) {
  case SWAT3_CMD_FALL_IN:
    swat3_sim_push_radio(sim, "10-David: Element, fall in on me.");
    break;
  case SWAT3_CMD_MOVE_CLEAR:
    swat3_sim_push_radio(sim, "10-David: Element, move and clear!");
    break;
  case SWAT3_CMD_OPEN_CLEAR:
    swat3_sim_push_radio(sim, "10-David: Element, open and clear!");
    break;
  case SWAT3_CMD_BANG_CLEAR:
    swat3_sim_push_radio(sim, "10-David: Element, bang and clear!");
    break;
  case SWAT3_CMD_COVER_HOLD:
    swat3_sim_push_radio(sim, "10-David: Element, hold and cover this sector.");
    break;
  case SWAT3_CMD_RESTRAIN_SECURE:
    swat3_sim_push_radio(sim, "10-David: Element, restrain and secure all contacts.");
    break;
  default:
    break;
  }
}

void swat3_sim_toggle_flashlight(struct swat3_sim *sim)
{
  if (!sim)
    return;
  sim->player.flashlight_on = !sim->player.flashlight_on;
}

static void select_weapon(const struct swat3_weapon_catalog *weapons, struct swat3_kit *kit,
                          swat3_weapon_id wpn)
{
  if (wpn == kit->active_wpn || !swat3_weapon_get(weapons, wpn))
    return;
  kit->active_wpn = wpn;
  kit->ammo_slot = 0;
  kit->zoomed = 0;
  kit->reload_ticks = 0;
  kit->burst_left = 0;
  kit->muzzle_flash_ticks = 0;
  kit->recoil = 0.f;
}

void swat3_sim_select_weapon(struct swat3_sim *sim, swat3_weapon_id wpn)
{
  if (sim)
    select_weapon(&sim->weapons, &sim->player.kit, wpn);
}

/* Returns the weapon only on ticks that discharged a round. */
static const struct swat3_weapon *step_kit(const struct swat3_weapon_catalog *weapons,
                                           struct swat3_kit *kit, uint32_t pressed,
                                           float *pitch_kick)
{
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_SWAP_WEAPON)) {
    swat3_weapon_id next = kit->active_wpn == kit->sidearm ? kit->primary_wpn : kit->sidearm;
    select_weapon(weapons, kit, next);
  }
  swat3_weapon_id w = kit->active_wpn;
  const struct swat3_weapon *gun = swat3_weapon_get(weapons, w);
  if (!gun)
    return NULL;
  if ((pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_ZOOM)) && gun->zoom > 1.f)
    kit->zoomed = !kit->zoomed;
  int ammo = kit->ammo_slot;
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO1)) ammo = 0;
  if ((pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO2)) && gun->ammo[1].capacity) ammo = 1;
  if (ammo != kit->ammo_slot) {
    kit->ammo_slot = ammo;
    kit->reload_ticks = kit->burst_left = 0;
  }
  uint16_t *mag = &kit->mag_ammo[ammo][w];
  uint16_t *reserve = &kit->reserve_ammo[ammo][w];
  int missing = (int)gun->ammo[ammo].capacity - *mag;
  if ((pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_RELOAD)) &&
      !kit->reload_ticks && *reserve && missing > 0) {
    kit->reload_ticks = 28;
    kit->burst_left = 0;
  }
  if (kit->reload_ticks > 0 && --kit->reload_ticks == 0 && missing > 0) {
    int rounds = missing < *reserve ? missing : *reserve;
    *mag += (uint16_t)rounds;
    *reserve -= (uint16_t)rounds;
  }
  if (kit->fire_cooldown > 0) kit->fire_cooldown--;
  if (kit->muzzle_flash_ticks > 0) kit->muzzle_flash_ticks--;
  kit->recoil *= 1.f - 0.28f / fmaxf(1.f, gun->inertia);
  if (kit->reload_ticks || !*mag) {
    kit->burst_left = 0;
    return NULL;
  }
  if ((pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE)) && !kit->fire_cooldown && !kit->burst_left)
    kit->burst_left = gun->burst;
  if (!kit->burst_left || kit->fire_cooldown)
    return NULL;
  (*mag)--;
  kit->burst_left--;
  if (!*mag) kit->burst_left = 0;
  kit->fire_cooldown = (int)fmaxf(1.f, ceilf(gun->fire_delay * SWAT3_TICK_RATE_HZ));
  kit->muzzle_flash_ticks = gun->flash_mul > 0.f ? 1 : 0;
  *pitch_kick = kit->recoil * (3.14159265f / 180.f);
  kit->recoil = gun->recoil_deg;
  return gun;
}

static int blocked_by_door_or_wall(const struct swat3_sim *sim,
                                   struct swat3_vec3 cur, struct swat3_vec3 nxt)
{
  /* Check closed doors */
  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *d = &sim->doors[i];
    if (fabsf(d->open_deg) > 35.0f)
      continue;
    if (fabsf(nxt.y - d->hinge.y) > 72.0f)
      continue;
    float vx = d->latch.x - d->hinge.x, vz = d->latch.z - d->hinge.z;
    float l2 = vx * vx + vz * vz;
    if (l2 < 1.0f)
      continue;
    float t = ((nxt.x - d->hinge.x) * vx + (nxt.z - d->hinge.z) * vz) / l2;
    if (t >= -0.05f && t <= 1.05f) {
      float px = d->hinge.x + vx * t, pz = d->hinge.z + vz * t;
      float dx = nxt.x - px, dz = nxt.z - pz;
      if (dx * dx + dz * dz < 14.0f * 14.0f)
        return 1;
    }
  }
  if (sim->loaded != 1)
    return 0;

  /* Check vertical wall planes along eye/chest segment */
  struct swat3_vec3 a = { cur.x, cur.y + 38.0f, cur.z };
  struct swat3_vec3 b = { nxt.x, nxt.y + 38.0f, nxt.z };
  for (uint32_t i = 0; i < sim->scn.npolys; i++) {
    const struct swat3_scn_poly *p = &sim->scn.polys[i];
    if (p->num_verts < 3 || p->plane_idx >= sim->scn.nplanes || sm_nonblocking_poly(p, 0))
      continue;
    const struct swat3_plane *pl = &sim->scn.planes[p->plane_idx];
    if (fabsf(pl->ny) > 0.45f)
      continue;
    float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist;
    float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist;
    if ((d0 >= 10.0f && d1 < 10.0f) || (d0 <= -10.0f && d1 > -10.0f)) {
      float x0 = 1e30f, y0 = 1e30f, z0 = 1e30f;
      float x1 = -1e30f, y1 = -1e30f, z1 = -1e30f;
      for (uint16_t k = 0; k < p->num_verts; k++) {
        struct swat3_vec3 v = sim->scn.verts[sim->scn.indices[p->first_corner + k]];
        if (v.x < x0) x0 = v.x;
        if (v.x > x1) x1 = v.x;
        if (v.y < y0) y0 = v.y;
        if (v.y > y1) y1 = v.y;
        if (v.z < z0) z0 = v.z;
        if (v.z > z1) z1 = v.z;
      }
      if (b.x >= x0 - 12.f && b.x <= x1 + 12.f &&
          b.y >= y0 && b.y <= y1 &&
          b.z >= z0 - 12.f && b.z <= z1 + 12.f)
        return 1;
    }
  }
  return 0;
}

void swat3_sim_step(struct swat3_sim *sim, const struct swat3_input_state *in)
{
  if (!sim || !in)
    return;
  sim->tick++;

  uint32_t prev_actions = sim->prev_actions;
  uint32_t pressed = in->actions & ~prev_actions;
  sim->prev_actions = in->actions;
  float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
  float rx = fz, rz = -fx;
  if (sim->player.health <= 0)
    goto step_world;

  /* Look rotation: +look_dx turns right (compass clockwise -> -yaw_rad? Wait:
   * in our compass basis right=(sin(yaw), 0, -cos(yaw)):
   * d(fwd)/d(yaw) = (-sin(yaw), 0, cos(yaw)) = -right!
   * So turning RIGHT (+look_dx) DECREASES yaw_rad!) */
  sim->player.yaw_rad   -= in->look_dx * 0.0045f;
  sim->player.pitch_rad -= in->look_dy * 0.0040f;
  if (sim->player.pitch_rad >  1.22f) sim->player.pitch_rad =  1.22f;
  if (sim->player.pitch_rad < -1.22f) sim->player.pitch_rad = -1.22f;

  /* Corner lean (-1..+1) */
  float tgt_lean = 0.0f;
  if (in->actions & SWAT3_ACTION_BIT(SWAT3_ACTION_LEAN_LEFT))  tgt_lean -= 1.0f;
  if (in->actions & SWAT3_ACTION_BIT(SWAT3_ACTION_LEAN_RIGHT)) tgt_lean += 1.0f;
  sim->player.lean += (tgt_lean - sim->player.lean) * 0.25f;

  /* Movement */
  fx = cosf(sim->player.yaw_rad); fz = sinf(sim->player.yaw_rad);
  rx = fz; rz = -fx;
  int running = (in->actions & SWAT3_ACTION_BIT(SWAT3_ACTION_RUN)) != 0;
  float spd = running ? 6.2f : 3.6f;
  if (sim->player.crouched)
    spd *= 0.6f;
  if (sim->player.inj.leg_injury > 0)
    spd *= 1.0f - 0.5f * ((float)sim->player.inj.leg_injury * 0.01f);

  float mx = fx * in->move_y + rx * in->move_x;
  float mz = fz * in->move_y + rz * in->move_x;
  float mlen = sqrtf(mx * mx + mz * mz);
  if (mlen > 0.01f) {
    if (mlen > 1.0f) { mx /= mlen; mz /= mlen; }
    struct swat3_vec3 cand = {
      sim->player.pos.x + mx * spd,
      sim->player.pos.y,
      sim->player.pos.z + mz * spd
    };
    if (!blocked_by_door_or_wall(sim, sim->player.pos, cand)) {
      sim->player.pos.x = cand.x;
      sim->player.pos.z = cand.z;
      if (sim->loaded == 1)
        sim->player.pos.y = find_floor_y(&sim->scn, cand.x, sim->player.pos.y, cand.z);
    }
    sim->player.walk_phase += running ? 0.34f : 0.20f;
    if ((sim->tick % 15u) == 0u) {
      swat3_ai_notify_event(sim, running ? SWAT3_SA_FOOTSTEP_RUN
                                         : SWAT3_SA_FOOTSTEP_STEALTH,
                            sim->player.pos);
    }
  }

  /* Edge-triggered actions */
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_USE))
    swat3_sim_use_interact(sim);
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_ORDER_WHEEL))
    swat3_sim_shout_compliance(sim);
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_CMD_UP))
    swat3_sim_issue_command(sim, SWAT3_CMD_OPEN_CLEAR);
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_CMD_RIGHT))
    swat3_sim_issue_command(sim, SWAT3_CMD_BANG_CLEAR);
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_CMD_DOWN))
    swat3_sim_issue_command(sim, SWAT3_CMD_FALL_IN);
  for (int ec = 0; ec < SWAT3_CMD_COUNT; ec++) {
    if (pressed & SWAT3_ACT_EXT_CMD_BIT(ec))
      swat3_sim_issue_command(sim, (enum swat3_elem_cmd)ec);
  }
  if (pressed & SWAT3_ACT_EXT_ROE) {
    sim->roe_mode = (sim->roe_mode == SWAT3_ROE_STEALTH) ? SWAT3_ROE_DYNAMIC : SWAT3_ROE_STEALTH;
  }
  if (pressed & SWAT3_ACT_EXT_FLASHLIGHT)
    swat3_sim_toggle_flashlight(sim);
  if (pressed & SWAT3_ACT_EXT_CROUCH)
    sim->player.crouched = !sim->player.crouched;
  if (pressed & SWAT3_ACT_EXT_FLASHBANG)
    swat3_sim_deploy_flashbang(sim);
  if (pressed & SWAT3_ACT_EXT_SHOUT)
    swat3_sim_shout_compliance(sim);
  if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_CMD_LEFT))
    swat3_sim_issue_command(sim, SWAT3_CMD_RESTRAIN_SECURE);

  sim->flash_blind *= 0.90f;
  swat3_items_step_actor(sim, 0, in->actions, prev_actions);
  struct swat3_kit *kit = &sim->player.kit;
  float pitch_kick;
  const struct swat3_weapon *gun = step_kit(&sim->weapons, kit, pressed, &pitch_kick);
  if (gun) {
    if (sim->player.inj.arm_injury > 0)
      kit->recoil *= 1.0f + 0.6f * ((float)sim->player.inj.arm_injury * 0.01f);
    swat3_ai_notify_gunshot(sim, kit, sim->player.pos);

    float eye_h = sim->player.crouched ? 38.0f : 60.0f;
    struct swat3_vec3 eye = {
      sim->player.pos.x + rx * sim->player.lean * 12.0f,
      sim->player.pos.y + eye_h,
      sim->player.pos.z + rz * sim->player.lean * 12.0f
    };
    float hit_dist = 2400.f;
    float shot_pitch = sim->player.pitch_rad + pitch_kick;
    swat3_ballistics_fire(sim, -1, eye, sim->player.yaw_rad, shot_pitch,
                          gun, kit->ammo_slot, &hit_dist);
    notify_trigger_ray(sim, eye, sim->player.yaw_rad, shot_pitch, hit_dist, 8);
  }

step_world:
  /* Animate rotating Door submodels & sync SA portal occlusion */
  for (size_t i = 0; i < sim->ndoors; i++) {
    struct swat3_door *d = &sim->doors[i];
    float diff = d->target_deg - d->open_deg;
    if (fabsf(diff) > 0.5f) {
      float step = (diff > 0.f) ? 6.0f : -6.0f;
      if (fabsf(step) > fabsf(diff))
        step = diff;
      d->open_deg += step;
    } else {
      d->open_deg = d->target_deg;
    }
    if (d->submodel_idx >= 0 && d->submodel_idx < 256)
      sim->sub_xfms[d->submodel_idx].yaw_deg = d->open_deg;
    float frac = (fabsf(d->max_deg) > 1.f)
                 ? (fabsf(d->open_deg) / fabsf(d->max_deg)) : 0.0f;
    swat3_sa_set_door_open(&sim->sa, (int)i, frac);
  }

  /* Step tactical world projectiles/clouds then advance AI */
  swat3_items_step_world(sim);
  swat3_ai_step(sim);

  /* Update Aim Assist screen-space target hint for next tick's controller look */
  float best_ang = 0.35f;
  float hint_xy[2] = { 0.f, 0.f };
  int have_hint = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role != SWAT3_ROLE_SUSPECT ||
        n->state == SWAT3_NPC_CUFFED || n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    float dx = n->pos.x - sim->player.pos.x;
    float dz = n->pos.z - sim->player.pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    if (d < 12.f || d > 900.f)
      continue;
    float tx = (dx * rx + dz * rz) / d;
    float tz = (dx * fx + dz * fz) / d;
    if (tz > 0.5f && fabsf(tx) < best_ang) {
      best_ang = fabsf(tx);
      hint_xy[0] = tx;
      hint_xy[1] = 0.0f;
      have_hint = 1;
    }
  }
  swat3_input_set_assist_target(have_hint ? hint_xy : NULL);

  swat3_sim_compute_score(sim);
}

static int clamp_score_cnt(int v, int hi)
{
  return v < 0 ? 0 : (v > hi ? hi : v);
}

void swat3_sim_compute_score(struct swat3_sim *sim)
{
  if (!sim)
    return;
  int s_arr = 0, s_neut = 0, h_resc = 0;
  int active_threats = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER)
      continue;
    if (n->role == SWAT3_ROLE_SUSPECT) {
      if (n->state == SWAT3_NPC_CUFFED) s_arr++;
      else if (n->state == SWAT3_NPC_INCAPACITATED) s_neut++;
      else active_threats++;
    } else if (n->role == SWAT3_ROLE_HOSTAGE) {
      if (n->state == SWAT3_NPC_CUFFED) h_resc++;
      else if (n->state != SWAT3_NPC_INCAPACITATED) active_threats++;
    }
  }
  sim->score.suspects_arrested = s_arr;
  sim->score.suspects_neutralized = s_neut;
  sim->score.hostages_rescued = h_resc;

  int s_tot = clamp_score_cnt(sim->score.suspects_total, 1024);
  int h_tot = clamp_score_cnt(sim->score.hostages_total, 1024);
  int total_contacts = s_tot + h_tot;
  int resolved = s_arr + s_neut + h_resc;
  int base = (total_contacts > 0) ? ((resolved * 75) / total_contacts) : 75;
  int64_t score64 = (int64_t)base +
                    (int64_t)s_arr * 12 +
                    (int64_t)h_resc * 8 +
                    (int64_t)clamp_score_cnt(sim->score.evidence_secured, 1024) * 5 -
                    (int64_t)clamp_score_cnt(sim->score.roe_penalties, 10000) -
                    (int64_t)clamp_score_cnt(sim->score.officers_down, 1024) * 20 -
                    (int64_t)clamp_score_cnt(sim->score.officers_injured, 1024) * 5;
  sim->score.mission_failed =
      (sim->player.health <= 0 || clamp_score_cnt(sim->score.hostages_killed, 1024) > 0) ? 1 : 0;
  if (score64 < 0 || sim->score.mission_failed) score64 = 0;
  if (score64 > 100) score64 = 100;
  sim->score.total_score = (int)score64;
  sim->score.mission_complete = (!sim->score.mission_failed &&
                                 total_contacts > 0 && active_threats == 0) ? 1 : 0;
}
static uint64_t sim_catalog_signature(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_replay_mix_u64(&r, 0x01, sim->weapons.signature);
  swat3_replay_mix_u64(&r, 0x02, sim->ballistics.signature);
  swat3_replay_mix_u64(&r, 0x03, sim->items.signature);
  swat3_replay_mix_u64(&r, 0x04, sim->roster.signature);
  return swat3_replay_digest(&r);
}

static void mix_kit(struct swat3_replay *r, const struct swat3_kit *kit, size_t count)
{
  swat3_replay_mix_i32(r, 0x2b, kit->active_wpn);
  swat3_replay_mix_i32(r, 0x2c, kit->primary_wpn);
  swat3_replay_mix_i32(r, 0x31, kit->sidearm);
  swat3_replay_mix_i32(r, 0x32, kit->ammo_slot);
  swat3_replay_mix_i32(r, 0x33, kit->flashbangs);
  swat3_replay_mix_i32(r, 0x34, kit->burst_left);
  swat3_replay_mix_i32(r, 0x35, kit->fire_cooldown);
  swat3_replay_mix_i32(r, 0x2f, kit->reload_ticks);
  swat3_replay_mix_i32(r, 0x36, kit->zoomed);
  swat3_replay_mix_f32(r, 0x38, kit->recoil);
  swat3_replay_mix_u8(r, 0x40, kit->active_util);
  swat3_replay_mix_u8(r, 0x41, kit->channel_kind);
  swat3_replay_mix_u8(r, 0x42, kit->optiwand_active);
  swat3_replay_mix_i32(r, 0x43, (int32_t)kit->channel_target);
  swat3_replay_mix_u32(r, 0x44, kit->channel_ticks);
  for (int u = 0; u < SWAT3_UTIL_COUNT; u++)
    swat3_replay_mix_u8(r, 0x45, kit->util_counts[u]);
  for (int a = 0; a < 2; a++) {
    for (size_t w = 0; w < count; w++) {
      uint32_t packed = (uint32_t)kit->mag_ammo[a][w] |
                        (uint32_t)kit->reserve_ammo[a][w] << 16;
      swat3_replay_mix_u32(r, 0x2d, packed);
    }
  }
}

static void mix_inj(struct swat3_replay *r, const struct swat3_injury_state *inj)
{
  swat3_replay_mix_u32(r, 0x46, inj->wounded_zones);
  swat3_replay_mix_u32(r, 0x47, ((uint32_t)inj->skill_loss << 16) |
                                ((uint32_t)inj->leg_injury << 8) |
                                (uint32_t)inj->arm_injury);
  swat3_replay_mix_u32(r, 0x48, ((uint32_t)inj->last_hit_zone << 24) |
                                ((uint32_t)inj->armor_id << 16) |
                                ((uint32_t)inj->gas_ticks << 8) |
                                (uint32_t)inj->incap_lethal);
}

void swat3_sim_mix_replay(const struct swat3_sim *sim, struct swat3_replay *r)
{
  if (!sim || !r)
    return;
  swat3_replay_mix_u64(r, 0x1f, sim->tick);
  swat3_replay_mix_f32(r, 0x20, sim->player.pos.x);
  swat3_replay_mix_f32(r, 0x21, sim->player.pos.y);
  swat3_replay_mix_f32(r, 0x22, sim->player.pos.z);
  swat3_replay_mix_f32(r, 0x23, sim->player.yaw_rad);
  swat3_replay_mix_f32(r, 0x24, sim->player.pitch_rad);
  swat3_replay_mix_i32(r, 0x25, sim->score.total_score);
  swat3_replay_mix_u64(r, 0x37, sim_catalog_signature(sim));
  swat3_replay_mix_u64(r, 0x6a, sim->roster.mission_signature);
  swat3_replay_mix_u64(r, 0x49, sim->disarmed_devices);
  swat3_replay_mix_u32(r, 0x53, sim->rng_state);
  swat3_replay_mix_u8(r, 0x63, sim->squad_id);
  for (int s = 0; s < 5; s++)
    swat3_replay_mix_u8(r, 0x64, sim->squad_slots[s]);
  if (sim->roster.officers) {
    for (int oid = 1; oid < SWAT3_ROSTER_COUNT; oid++) {
      const struct swat3_officer_def *o = &sim->roster.officers[oid];
      swat3_replay_mix_mem(r, o->first, strlen(o->first) + 1);
      swat3_replay_mix_mem(r, o->last, strlen(o->last) + 1);
      swat3_replay_mix_mem(r, o->nick, strlen(o->nick) + 1);
      swat3_replay_mix_mem(r, o->race, strlen(o->race) + 1);
      swat3_replay_mix_u8(r, 0x6b, o->years);
    }
  }
  swat3_replay_mix_u8(r, 0x65, sim->active_camo);
  swat3_replay_mix_u8(r, 0x66, sim->player.officer_id);
  swat3_replay_mix_i32(r, 0x67, (int32_t)sim->player.skin_idx);
  mix_kit(r, &sim->player.kit, sim->weapons.count);
  mix_inj(r, &sim->player.inj);
  for (size_t i = 0; i < sim->nnpcs; i++) {
    swat3_replay_mix_u8(r, 0x26, (uint8_t)sim->npcs[i].state);
    swat3_replay_mix_f32(r, 0x27, sim->npcs[i].pos.x);
    swat3_replay_mix_f32(r, 0x28, sim->npcs[i].pos.z);
    swat3_replay_mix_f32(r, 0x29, sim->npcs[i].yaw_rad);
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      mix_kit(r, &sim->npcs[i].kit, sim->weapons.count);
    mix_inj(r, &sim->npcs[i].inj);
    swat3_replay_mix_f32(r, 0x62, sim->npcs[i].stun_sec > 0.f ? sim->npcs[i].stun_sec : 0.f);
    swat3_replay_mix_u8(r, 0x68, sim->npcs[i].officer_id);
    swat3_replay_mix_i32(r, 0x69, (int32_t)sim->npcs[i].skin_idx);
    swat3_replay_mix_i32(r, 0x30, sim->npcs[i].health);
  }
  for (size_t d = 0; d < sim->ndoors; d++) {
    swat3_replay_mix_f32(r, 0x2a, sim->doors[d].open_deg);
    swat3_replay_mix_u8(r, 0x4a, sim->doors[d].locked);
    swat3_replay_mix_u8(r, 0x4b,
                        (uint8_t)(sim->doors[d].c2_planted | (sim->doors[d].bang_pending << 1)));
    swat3_replay_mix_i32(r, 0x4c, sim->doors[d].breached);
  }
  for (size_t i = 0; i < SWAT3_MAX_THROWN; i++) {
    swat3_replay_mix_u8(r, 0x4d, sim->thrown[i].active);
    if (sim->thrown[i].active) {
      swat3_replay_mix_u8(r, 0x54, sim->thrown[i].kind);
      swat3_replay_mix_u8(r, 0x55, sim->thrown[i].owner_slot);
      swat3_replay_mix_f32(r, 0x4e, sim->thrown[i].pos.x);
      swat3_replay_mix_f32(r, 0x56, sim->thrown[i].pos.y);
      swat3_replay_mix_f32(r, 0x61, sim->thrown[i].pos.z);
      swat3_replay_mix_f32(r, 0x57, sim->thrown[i].vel.x);
      swat3_replay_mix_f32(r, 0x58, sim->thrown[i].vel.y);
      swat3_replay_mix_f32(r, 0x59, sim->thrown[i].vel.z);
      swat3_replay_mix_u32(r, 0x4f, sim->thrown[i].fuse_ticks);
    }
  }
  for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; i++) {
    swat3_replay_mix_u8(r, 0x50, sim->gas_clouds[i].active);
    if (sim->gas_clouds[i].active) {
      swat3_replay_mix_f32(r, 0x5a, sim->gas_clouds[i].pos.x);
      swat3_replay_mix_f32(r, 0x5b, sim->gas_clouds[i].pos.y);
      swat3_replay_mix_f32(r, 0x5c, sim->gas_clouds[i].pos.z);
      swat3_replay_mix_f32(r, 0x5d, sim->gas_clouds[i].radius);
      swat3_replay_mix_u32(r, 0x51, sim->gas_clouds[i].ticks_left);
    }
  }
  for (size_t i = 0; i < SWAT3_MAX_CHEMLITES; i++) {
    swat3_replay_mix_u8(r, 0x52, sim->chemlites[i].active);
    if (sim->chemlites[i].active) {
      swat3_replay_mix_f32(r, 0x5e, sim->chemlites[i].pos.x);
      swat3_replay_mix_f32(r, 0x5f, sim->chemlites[i].pos.y);
      swat3_replay_mix_f32(r, 0x60, sim->chemlites[i].pos.z);
    }
  }
}

static void npc_use_interact(struct swat3_sim *sim, struct swat3_npc *o)
{
  notify_trigger_use(sim,o->pos,o->yaw_rad,o->pitch_rad,58);
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER ||
        n->state != SWAT3_NPC_SURRENDERING)
      continue;
    float dx = n->pos.x - o->pos.x, dz = n->pos.z - o->pos.z;
    if (dx * dx + dz * dz <= 92.f * 92.f) {
      n->state = SWAT3_NPC_CUFFED;
      n->reported_toc = 1;
      sim->score.toc_reports++;
      return;
    }
  }
  int best_d = -1;
  float best_dist2 = 125.f * 125.f;
  for (size_t i = 0; i < sim->ndoors; i++) {
    struct swat3_vec3 mid = {
      0.5f * (sim->doors[i].hinge.x + sim->doors[i].latch.x),
      sim->doors[i].hinge.y,
      0.5f * (sim->doors[i].hinge.z + sim->doors[i].latch.z)
    };
    float dx = mid.x - o->pos.x, dz = mid.z - o->pos.z;
    float dy = fabsf(mid.y - o->pos.y);
    float d2 = dx * dx + dz * dz;
    if (dy < 72.f && d2 < best_dist2) {
      best_dist2 = d2;
      best_d = (int)i;
    }
  }
  if (best_d >= 0) {
    struct swat3_door *d = &sim->doors[best_d];
    if (d->locked && fabsf(d->target_deg) < 5.0f) {
      swat3_sim_push_radio(sim, "10-David: Door is locked - use Toolkit or C2.");
      return;
    }
    d->target_deg = (fabsf(d->target_deg) < 5.0f) ? d->max_deg : 0.0f;
    swat3_ai_notify_event(sim, SWAT3_SA_DOOR, d->hinge);
  }
}

void swat3_sim_step_coop(struct swat3_sim *sim, uint32_t active_mask,
                         const struct swat3_input_state *slots, size_t nslots)
{
  if (!sim || !slots || nslots == 0)
    return;

  size_t off_seen = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *o = &sim->npcs[i];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER)
      continue;
    size_t slot_id = off_seen + 1u;
    off_seen++;
    if (slot_id < nslots && slot_id < 10u &&
        (active_mask & (1u << slot_id)) != 0u) {
      const struct swat3_input_state *ci = &slots[slot_id];
      uint32_t prev_coop = sim->slot_prev_actions[slot_id];
      uint32_t pressed = ci->actions & ~prev_coop;
      sim->slot_prev_actions[slot_id] = ci->actions;
      if (o->health <= 0 || o->state == SWAT3_NPC_INCAPACITATED) {
        o->human_controlled = 1;
        swat3_items_step_actor(sim, (int)slot_id, ci->actions, prev_coop);
        continue;
      }
      o->human_controlled = 1;
      if (o->stun_sec > 0.0f || o->inj.gas_ticks > 0) {
        o->kit.channel_kind = SWAT3_CHAN_NONE;
        o->kit.channel_ticks = 0;
        o->kit.channel_target = -1;
        o->kit.optiwand_active = 0;
        if (o->kit.fire_cooldown > 0) o->kit.fire_cooldown--;
        if (o->kit.muzzle_flash_ticks > 0) o->kit.muzzle_flash_ticks--;
        o->kit.burst_left = 0;
        o->kit.reload_ticks = 0;
        o->kit.recoil *= 0.8f;
        continue;
      }
      o->yaw_rad   -= ci->look_dx * 0.0045f;
      o->pitch_rad -= ci->look_dy * 0.0040f;
      if (o->pitch_rad >  1.22f) o->pitch_rad =  1.22f;
      if (o->pitch_rad < -1.22f) o->pitch_rad = -1.22f;

      float fx = cosf(o->yaw_rad), fz = sinf(o->yaw_rad);
      float rx = fz, rz = -fx;
      float spd = (ci->actions & SWAT3_ACTION_BIT(SWAT3_ACTION_RUN)) ? 6.2f : 3.6f;
      if (o->inj.leg_injury > 0)
        spd *= 1.0f - 0.5f * ((float)o->inj.leg_injury * 0.01f);
      float mx = fx * ci->move_y + rx * ci->move_x;
      float mz = fz * ci->move_y + rz * ci->move_x;
      float ml = sqrtf(mx * mx + mz * mz);
      if (ml > 0.01f) {
        if (ml > 1.0f) { mx /= ml; mz /= ml; }
        struct swat3_vec3 cand = { o->pos.x + mx * spd, o->pos.y, o->pos.z + mz * spd };
        if (!blocked_by_door_or_wall(sim, o->pos, cand)) {
          o->pos.x = cand.x;
          o->pos.z = cand.z;
          if (sim->loaded == 1)
            o->pos.y = find_floor_y(&sim->scn, cand.x, o->pos.y, cand.z);
        }
      }
      if (pressed & SWAT3_ACTION_BIT(SWAT3_ACTION_USE))
        npc_use_interact(sim, o);
      if (pressed & (SWAT3_ACTION_BIT(SWAT3_ACTION_ORDER_WHEEL) | SWAT3_ACT_EXT_SHOUT))
        swat3_ai_notify_event(sim, SWAT3_SA_SHOUT, o->pos);
      if ((pressed & SWAT3_ACT_EXT_FLASHBANG)&&o->kit.flashbangs>0) {
        o->kit.flashbangs--;
        o->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)o->kit.flashbangs;
        struct swat3_vec3 o_eye_fb = { o->pos.x, o->pos.y + 58.f, o->pos.z };
        float deploy_dist = 110.0f;
        (void)swat3_sim_raycast_pose(sim, o_eye_fb, o->yaw_rad, 0.0f,
                                     110.0f, NULL, &deploy_dist);
        if (deploy_dist < 110.0f)
          deploy_dist = (deploy_dist > 8.0f) ? (deploy_dist - 8.0f)
                                             : fmaxf(0.0f, deploy_dist * 0.5f);
        struct swat3_vec3 b_orig = { o->pos.x, o->pos.y + 24.0f, o->pos.z };
        struct swat3_vec3 bpos = {
          o->pos.x + cosf(o->yaw_rad) * deploy_dist,
          o->pos.y + 24.0f,
          o->pos.z + sinf(o->yaw_rad) * deploy_dist
        };
        bpos = swat3_items_clamp_los(sim, b_orig, bpos);
        swat3_items_detonate_flashbang(sim, bpos);
      }
      swat3_items_step_actor(sim, (int)slot_id, ci->actions, prev_coop);

      float pitch_kick;
      const struct swat3_weapon *ogun = step_kit(&sim->weapons, &o->kit, pressed, &pitch_kick);
      if (ogun) {
        if (o->inj.arm_injury > 0)
          o->kit.recoil *= 1.0f + 0.6f * ((float)o->inj.arm_injury * 0.01f);
        swat3_ai_notify_gunshot(sim, &o->kit, o->pos);
        struct swat3_vec3 o_eye = { o->pos.x, o->pos.y + 58.f, o->pos.z };
        float hd = 2200.f;
        float shot_pitch = o->pitch_rad + pitch_kick;
        swat3_ballistics_fire(sim, (int)i, o_eye, o->yaw_rad, shot_pitch,
                              ogun, o->kit.ammo_slot, &hd);
        notify_trigger_ray(sim, o_eye, o->yaw_rad, shot_pitch, hd, 8);
      }
    } else {
      o->human_controlled = 0;
    }
  }

  swat3_sim_step(sim, &slots[0]);
}

void swat3_sim_export_snapshot(const struct swat3_sim *sim,
                               struct swat3_sim_snapshot *out)
{
  if (!sim || !out)
    return;
  memset(out, 0, sizeof *out);
  if (sim->loaded == 2) {
    snprintf(out->map_name, sizeof out->map_name, "synthetic");
  } else if (sim->loaded == 1) {
    if (sim->loaded_map[0])
      snprintf(out->map_name, sizeof out->map_name, "%s", sim->loaded_map);
    else if (sim->current_mission < sim->nmissions)
      snprintf(out->map_name, sizeof out->map_name, "%s",
               sim->missions[sim->current_mission].map_name);
  }
  out->tick = sim->tick;
  out->weapon_signature = sim_catalog_signature(sim);
  out->disarmed_devices = sim->disarmed_devices;
  out->rng_state = sim->rng_state;
  out->prev_actions = sim->prev_actions;
  memcpy(out->slot_prev_actions, sim->slot_prev_actions, sizeof out->slot_prev_actions);
  out->player = sim->player;
  out->roe_mode = (int32_t)sim->roe_mode;
  out->active_cmd = (int32_t)sim->active_cmd;
  out->cmd_target = sim->cmd_target;
  out->ndoors = (uint32_t)sim->ndoors;
  memcpy(out->doors, sim->doors, sizeof out->doors);
  out->nnpcs = (uint32_t)sim->nnpcs;
  memcpy(out->npcs, sim->npcs, sizeof out->npcs);
  out->ndrops = (uint32_t)sim->ndrops;
  memcpy(out->drops, sim->drops, sizeof out->drops);
  out->nthrown = (uint32_t)sim->nthrown;
  out->ngas_clouds = (uint32_t)sim->ngas_clouds;
  out->nchemlites = (uint32_t)sim->nchemlites;
  out->squad_id = sim->squad_id;
  memcpy(out->squad_slots, sim->squad_slots, sizeof out->squad_slots);
  out->active_camo = sim->active_camo;
  out->roster_pad = 0;
  out->mission_signature = sim->roster.mission_signature;
  if (sim->roster.officers) {
    for (int oid = 1; oid < SWAT3_ROSTER_COUNT; oid++) {
      const struct swat3_officer_def *o = &sim->roster.officers[oid];
      snprintf(out->officer_profiles[oid].first, sizeof out->officer_profiles[oid].first, "%s", o->first);
      snprintf(out->officer_profiles[oid].last, sizeof out->officer_profiles[oid].last, "%s", o->last);
      snprintf(out->officer_profiles[oid].nick, sizeof out->officer_profiles[oid].nick, "%s", o->nick);
      snprintf(out->officer_profiles[oid].race, sizeof out->officer_profiles[oid].race, "%s", o->race);
      out->officer_profiles[oid].years = o->years;
    }
  }
  memcpy(out->thrown, sim->thrown, sizeof out->thrown);
  memcpy(out->gas_clouds, sim->gas_clouds, sizeof out->gas_clouds);
  memcpy(out->chemlites, sim->chemlites, sizeof out->chemlites);
  out->score = sim->score;
}

static void sanitize_kit(struct swat3_kit *kit, const struct swat3_weapon_catalog *catalog)
{
  if (!swat3_weapon_get(catalog, kit->primary_wpn))
    kit->primary_wpn = catalog->primary;
  if (!swat3_weapon_get(catalog, kit->active_wpn))
    kit->active_wpn = kit->primary_wpn;
  const struct swat3_weapon *sidearm = swat3_weapon_get(catalog, kit->sidearm);
  if (!sidearm || sidearm->gun_class != SWAT3_GUN_PISTOL)
    kit->sidearm = catalog->sidearm;
  const struct swat3_weapon *gun = &catalog->defs[kit->active_wpn];
  kit->ammo_slot = kit->ammo_slot == 1 && gun->ammo[1].capacity > 0;
  kit->zoomed = kit->zoomed && gun->zoom > 1.f;
  if (kit->flashbangs < 0 || kit->flashbangs > 16) kit->flashbangs = 0;
  if (kit->active_util >= SWAT3_UTIL_COUNT) kit->active_util = SWAT3_UTIL_FLASHBANG;
  for (int u = 0; u < SWAT3_UTIL_COUNT; u++)
    if (kit->util_counts[u] > 16) kit->util_counts[u] = 16;
  kit->util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)kit->flashbangs;
  if (kit->channel_kind > SWAT3_CHAN_TOOLKIT_DEVICE) kit->channel_kind = SWAT3_CHAN_NONE;
  if (kit->channel_kind == SWAT3_CHAN_NONE) { kit->channel_ticks = 0; kit->channel_target = -1; }
  kit->optiwand_active = kit->optiwand_active ? 1 : 0;
  memset(kit->util_pad, 0, sizeof kit->util_pad);
  if (kit->burst_left < 0 || kit->burst_left >= gun->burst) kit->burst_left = 0;
  if (kit->fire_cooldown < 0 || kit->fire_cooldown > 60 * SWAT3_TICK_RATE_HZ)
    kit->fire_cooldown = 0;
  if (kit->reload_ticks < 0 || kit->reload_ticks >= 28) kit->reload_ticks = 0;
  if (kit->muzzle_flash_ticks != 1) kit->muzzle_flash_ticks = 0;
  if (!isfinite(kit->recoil) || kit->recoil < 0.f || kit->recoil > gun->recoil_deg * 2.f)
    kit->recoil = 0.f;
  for (int a = 0; a < 2; a++) {
    for (size_t w = 0; w < SWAT3_MAX_WEAPONS; w++) {
      const struct swat3_gun_ammo *ammo = &catalog->defs[w].ammo[a];
      if (kit->mag_ammo[a][w] > ammo->capacity) kit->mag_ammo[a][w] = ammo->capacity;
      if (kit->reserve_ammo[a][w] > ammo->reserve) kit->reserve_ammo[a][w] = ammo->reserve;
    }
  }
}

static void sanitize_inj(struct swat3_injury_state *inj,
                         const struct swat3_ballistics_catalog *bcat,
                         int fallback_armor)
{
  if (inj->armor_id >= bcat->narmors)
    inj->armor_id = (uint8_t)(fallback_armor >= 0 ? fallback_armor : 0);
  if (inj->skill_loss > 200) inj->skill_loss = 200;
  if (inj->leg_injury > 100) inj->leg_injury = 100;
  if (inj->arm_injury > 100) inj->arm_injury = 100;
  if (inj->last_hit_zone >= SWAT3_BODY_ZONE_COUNT) inj->last_hit_zone = SWAT3_ZONE_CHEST;
  if (inj->incap_lethal > 2) inj->incap_lethal = 1;
}

int swat3_sim_import_snapshot(struct swat3_sim *sim,
                              const struct swat3_sim_snapshot *snap)
{
  if (!sim || !snap || snap->weapon_signature != sim_catalog_signature(sim))
    return -1;
  if (memchr(snap->map_name, 0, sizeof snap->map_name) == NULL)
    return -1;
  uint64_t prev_disarmed = sim->disarmed_devices;
  if (!snap->map_name[0]) {
    if (snap->mission_signature != 0ULL)
      return -1;
    swat3_roster_rewind_mission(&sim->roster);
    clear_mission_skin_gsms(sim);
    if (sim->loaded == 1)
      swat3_fmt_free_scn(&sim->scn);
    memset(&sim->scn, 0, sizeof sim->scn);
    swat3_sa_init(&sim->sa);
    memset(sim->sub_xfms, 0, sizeof sim->sub_xfms);
    memset(sim->decals, 0, sizeof sim->decals);
    sim->ndecals = 0;
    sim->decal_cursor = 0;
    sim->loaded = 0;
    sim->loaded_map[0] = '\0';
    sim->current_mission = 0;
    prev_disarmed = 0ULL;
  } else if (sm_ieq(snap->map_name, "synthetic")) {
    if (snap->mission_signature != 0ULL)
      return -1;
    if (sim->loaded != 2) {
      if (load_mission_checked(sim, "synthetic", 1, 0ULL) != 0)
        return -1;
      prev_disarmed = 0ULL;
    }
  } else {
    if (!sim->vfs)
      return -1;
    if (sim->nmissions > 0) {
      size_t midx = 0;
      if (!find_mission_by_name(sim, snap->map_name, &midx))
        return -1;
      if (sim->loaded == 1 && sim->current_mission == midx &&
          sm_ieq(sim->loaded_map, sim->missions[midx].map_name)) {
        if (sim->roster.mission_signature != snap->mission_signature)
          return -1;
      } else {
        if (load_mission_checked(sim, sim->missions[midx].map_name, 1,
                                 snap->mission_signature) != 0)
          return -1;
        prev_disarmed = 0ULL;
      }
    } else {
      char want_scn[64];
      if (format_scn_filename(snap->map_name, want_scn, sizeof want_scn) != 0)
        return -1;
      if (sim->loaded == 1 && sim->loaded_map[0] &&
          sm_ieq(sim->loaded_map, want_scn)) {
        if (sim->roster.mission_signature != snap->mission_signature)
          return -1;
      } else {
        if (load_mission_checked(sim, want_scn, 1, snap->mission_signature) != 0)
          return -1;
        prev_disarmed = 0ULL;
      }
    }
  }
  sim->tick = snap->tick;
  sim->disarmed_devices = snap->disarmed_devices;
  if (sim->loaded == 1) {
    uint64_t valid_mask = 0ULL;
    for (int ord = 0; ord < 64; ord++) {
      uint32_t ent_idx = 0;
      if (swat3_items_resolve_device_ordinal(sim, ord, &ent_idx))
        valid_mask |= (1ULL << (unsigned)ord);
    }
    sim->disarmed_devices &= valid_mask;
    uint64_t newly_disarmed = sim->disarmed_devices & ~prev_disarmed;
    for (int ord = 0; ord < 64; ord++) {
      if ((newly_disarmed & (1ULL << (unsigned)ord)) == 0ULL) continue;
      uint32_t ent_idx = 0;
      if (swat3_items_resolve_device_ordinal(sim, ord, &ent_idx) &&
          sim->scene_sink &&
          (!sim->scene_ready || sim->scene_ready(sim->scene_ctx, ent_idx, 32u, sim->tick)))
        sim->scene_sink(sim->scene_ctx, ent_idx, 32u);
    }
  } else {
    sim->disarmed_devices = 0ULL;
  }
  sim->rng_state = snap->rng_state;
  sim->prev_actions = snap->prev_actions;
  memcpy(sim->slot_prev_actions, snap->slot_prev_actions, sizeof sim->slot_prev_actions);

  sim->player = snap->player;
  sanitize_kit(&sim->player.kit, &sim->weapons);
  sanitize_inj(&sim->player.inj, &sim->ballistics, sim->ballistics.armor_swt);
  if (sim->player.health < 0) sim->player.health = 0;
  else if (sim->player.health > 100) sim->player.health = 100;
  sim->player.crouched = sim->player.crouched ? 1 : 0;
  sim->player.flashlight_on = sim->player.flashlight_on ? 1 : 0;
  sim->squad_id = (snap->squad_id >= 1 && snap->squad_id <= 6) ? snap->squad_id : 1;
  memcpy(sim->squad_slots, snap->squad_slots, sizeof sim->squad_slots);
  {
    int valid_slots = 1;
    for (int s = 0; s < 5 && valid_slots; s++) {
      if (sim->squad_slots[s] < 1 || sim->squad_slots[s] >= SWAT3_ROSTER_COUNT)
        valid_slots = 0;
      for (int k = 0; k < s && valid_slots; k++) {
        if (sim->squad_slots[s] == sim->squad_slots[k])
          valid_slots = 0;
      }
    }
    if (!valid_slots)
      swat3_roster_select_squad(&sim->roster, sim->squad_id, sim->squad_slots);
    for (int oid = 1; oid < SWAT3_ROSTER_COUNT; oid++) {
      if (swat3_roster_restore_slot_profile(&sim->roster, oid,
                                            &snap->officer_profiles[oid]) != 0)
        (void)swat3_roster_edit_reset(&sim->roster, oid);
    }
  }
  sim->active_camo = sanitize_swat_camo(&sim->roster, snap->active_camo);
  sim->roster_pad = 0;
  sim->player.officer_id = sim->squad_slots[0];
  sim->player.off_pad = 0;
  if (sim->player.skin_idx < -1 || (int32_t)sim->player.skin_idx >= (int32_t)sim->roster.nskins)
    sim->player.skin_idx = -1;
  cache_skin_for_idx(sim, (int)sim->player.skin_idx);

  sim->roe_mode = (snap->roe_mode == SWAT3_ROE_DYNAMIC)
                  ? SWAT3_ROE_DYNAMIC : SWAT3_ROE_STEALTH;
  sim->active_cmd = (snap->active_cmd >= 0 && snap->active_cmd < SWAT3_CMD_COUNT)
                    ? (enum swat3_elem_cmd)snap->active_cmd : SWAT3_CMD_FALL_IN;
  sim->cmd_target = snap->cmd_target;

  sim->ndoors = snap->ndoors <= SWAT3_MAX_DOORS ? snap->ndoors : SWAT3_MAX_DOORS;
  memset(sim->doors, 0, sizeof sim->doors);
  memcpy(sim->doors, snap->doors, sim->ndoors * sizeof(sim->doors[0]));
  for (size_t i = 0; i < sim->ndoors; i++) {
    struct swat3_door *d = &sim->doors[i];
    d->locked = d->locked ? 1 : 0;
    d->c2_planted = d->c2_planted ? 1 : 0;
    d->bang_pending = d->bang_pending ? 1 : 0;
    if (d->material >= SWAT3_MAT_COUNT) d->material = SWAT3_MAT_WOOD;
    if (!isfinite(d->thickness_in) || d->thickness_in <= 0.f)
      d->thickness_in = 2.0f;
    else if (d->thickness_in > 64.f)
      d->thickness_in = 64.0f;
    memset(d->door_pad, 0, sizeof d->door_pad);
    if (sim->loaded != 1 || d->submodel_idx < 0 || d->submodel_idx >= 256 ||
        (uint32_t)d->submodel_idx >= sim->scn.nsubmodels) {
      d->submodel_idx = -1;
    } else {
      sim->sub_xfms[d->submodel_idx].hinge = d->hinge;
      sim->sub_xfms[d->submodel_idx].yaw_deg = d->open_deg;
    }
    float frac = (fabsf(d->max_deg) > 1.f)
                 ? (fabsf(d->open_deg) / fabsf(d->max_deg)) : 0.0f;
    swat3_sa_set_door_open(&sim->sa, (int)i, frac);
  }

  sim->nnpcs = snap->nnpcs <= SWAT3_MAX_NPCS ? snap->nnpcs : SWAT3_MAX_NPCS;
  memset(sim->npcs, 0, sizeof sim->npcs);
  memcpy(sim->npcs, snap->npcs, sim->nnpcs * sizeof(sim->npcs[0]));
  /* Reserve unique squad_slots[1..4] IDs for active officers before inactive ones. */
  uint8_t slot_used[5] = { 1, 0, 0, 0, 0 };
  for (int pass = 0; pass < 2; pass++) {
    int want_active = (pass == 0);
    for (size_t i = 0; i < sim->nnpcs; i++) {
      struct swat3_npc *n = &sim->npcs[i];
      if (pass == 0) {
        n->active = n->active ? 1 : 0;
        if ((unsigned)n->role > SWAT3_ROLE_HOSTAGE)
          n->role = SWAT3_ROLE_SUSPECT;
      }
      if (n->role != SWAT3_ROLE_OFFICER) {
        n->officer_id = 0;
        continue;
      }
      if (n->active != want_active)
        continue;
      int matched = 0;
      for (int s = 1; s < 5; s++) {
        if (!slot_used[s] && n->officer_id == sim->squad_slots[s]) {
          slot_used[s] = 1;
          matched = 1;
          break;
        }
      }
      if (!matched)
        n->officer_id = 0;
    }
  }
  for (size_t i = 0; i < sim->nnpcs; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    n->name[sizeof(n->name) - 1] = 0;
    n->armed = n->armed ? 1 : 0;
    n->reported_toc = n->reported_toc ? 1 : 0;
    n->human_controlled = n->human_controlled ? 1 : 0;
    if ((unsigned)n->state > SWAT3_NPC_INCAPACITATED)
      n->state = SWAT3_NPC_IDLE;
    if (n->health < 0) n->health = 0;
    else if (n->health > 200) n->health = 200;
    if (!isfinite(n->stun_sec) || n->stun_sec < 0.f) n->stun_sec = 0.f;
    else if (n->stun_sec > 30.f) n->stun_sec = 30.f;
    if (n->fire_cooldown < 0) n->fire_cooldown = 0;
    n->off_pad = 0;
    if (n->skin_idx < -1 || (int32_t)n->skin_idx >= (int32_t)sim->roster.nskins)
      n->skin_idx = -1;
    if (n->role == SWAT3_ROLE_OFFICER) {
      n->armed = 0;
      sanitize_kit(&n->kit, &sim->weapons);
      sanitize_inj(&n->inj, &sim->ballistics, sim->ballistics.armor_swt);
    } else {
      n->officer_id = 0;
      sanitize_inj(&n->inj, &sim->ballistics, sim->ballistics.armor_default);
    }
    if (n->active)
      cache_skin_for_idx(sim, (int)n->skin_idx);
  }

  sim->ndrops = snap->ndrops <= SWAT3_MAX_DROPS ? snap->ndrops : SWAT3_MAX_DROPS;
  memset(sim->drops, 0, sizeof sim->drops);
  memcpy(sim->drops, snap->drops, sim->ndrops * sizeof(sim->drops[0]));
  for (size_t i = 0; i < sim->ndrops; i++) {
    sim->drops[i].active = sim->drops[i].active ? 1 : 0;
    sim->drops[i].secured = sim->drops[i].secured ? 1 : 0;
    if (!swat3_weapon_get(&sim->weapons, sim->drops[i].wpn))
      sim->drops[i].wpn = sim->weapons.suspect;
  }

  sim->nthrown = snap->nthrown <= SWAT3_MAX_THROWN ? snap->nthrown : SWAT3_MAX_THROWN;
  memcpy(sim->thrown, snap->thrown, sizeof sim->thrown);
  for (size_t i = 0; i < SWAT3_MAX_THROWN; i++) {
    struct swat3_thrown_item *ti = &sim->thrown[i];
    ti->active = ti->active ? 1 : 0;
    if (ti->kind >= SWAT3_UTIL_COUNT) ti->kind = SWAT3_UTIL_FLASHBANG;
    if (!isfinite(ti->pos.x) || !isfinite(ti->pos.y) || !isfinite(ti->pos.z) ||
        !isfinite(ti->vel.x) || !isfinite(ti->vel.y) || !isfinite(ti->vel.z)) {
      memset(ti, 0, sizeof *ti);
    } else {
      if (ti->fuse_ticks > 1800) ti->fuse_ticks = 1800;
      if (ti->active && ti->fuse_ticks == 0) ti->fuse_ticks = 1;
    }
    ti->pad0 = 0;
    ti->pad1 = 0;
  }
  sim->ngas_clouds = snap->ngas_clouds <= SWAT3_MAX_GAS_CLOUDS ? snap->ngas_clouds : SWAT3_MAX_GAS_CLOUDS;
  memcpy(sim->gas_clouds, snap->gas_clouds, sizeof sim->gas_clouds);
  for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; i++) {
    struct swat3_gas_cloud *gc = &sim->gas_clouds[i];
    gc->active = gc->active ? 1 : 0;
    if (!isfinite(gc->pos.x) || !isfinite(gc->pos.y) || !isfinite(gc->pos.z) ||
        !isfinite(gc->radius) || gc->radius <= 0.f || gc->radius > 4096.f) {
      memset(gc, 0, sizeof *gc);
    } else {
      if (gc->ticks_left > 1800) gc->ticks_left = 1800;
      if (gc->active && gc->ticks_left == 0) gc->ticks_left = 1;
    }
    memset(gc->pad0, 0, sizeof gc->pad0);
    gc->pad1 = 0;
  }
  sim->nchemlites = snap->nchemlites <= SWAT3_MAX_CHEMLITES ? snap->nchemlites : SWAT3_MAX_CHEMLITES;
  memcpy(sim->chemlites, snap->chemlites, sizeof sim->chemlites);
  for (size_t i = 0; i < SWAT3_MAX_CHEMLITES; i++) {
    struct swat3_chemlite *cl = &sim->chemlites[i];
    cl->active = cl->active ? 1 : 0;
    if (!isfinite(cl->pos.x) || !isfinite(cl->pos.y) || !isfinite(cl->pos.z))
      memset(cl, 0, sizeof *cl);
    memset(cl->pad0, 0, sizeof cl->pad0);
  }

  sim->score = snap->score;
  sim->score.suspects_total = clamp_score_cnt(sim->score.suspects_total, 1024);
  sim->score.suspects_arrested = clamp_score_cnt(sim->score.suspects_arrested, 1024);
  sim->score.suspects_neutralized = clamp_score_cnt(sim->score.suspects_neutralized, 1024);
  sim->score.suspects_killed = clamp_score_cnt(sim->score.suspects_killed, 1024);
  sim->score.hostages_total = clamp_score_cnt(sim->score.hostages_total, 1024);
  sim->score.hostages_rescued = clamp_score_cnt(sim->score.hostages_rescued, 1024);
  sim->score.hostages_injured = clamp_score_cnt(sim->score.hostages_injured, 1024);
  sim->score.hostages_killed = clamp_score_cnt(sim->score.hostages_killed, 1024);
  sim->score.officers_down = clamp_score_cnt(sim->score.officers_down, 1024);
  sim->score.officers_injured = clamp_score_cnt(sim->score.officers_injured, 1024);
  sim->score.evidence_total = clamp_score_cnt(sim->score.evidence_total, 1024);
  sim->score.evidence_secured = clamp_score_cnt(sim->score.evidence_secured, 1024);
  sim->score.toc_reports = clamp_score_cnt(sim->score.toc_reports, 1024);
  sim->score.roe_penalties = clamp_score_cnt(sim->score.roe_penalties, 10000);
  sim->score.total_score = clamp_score_cnt(sim->score.total_score, 100);
  sim->score.mission_complete = sim->score.mission_complete ? 1 : 0;
  sim->score.mission_failed = sim->score.mission_failed ? 1 : 0;
  swat3_sim_compute_score(sim);
  return 0;
}

static const struct swat3_gsm *find_skin_gsm(const struct swat3_sim *sim,
                                             const char *name)
{
  if (!sim || !name || !*name)
    return NULL;
  for (uint32_t i = 0; i < sim->nskin_gsms; i++) {
    if (sm_ieq(sim->skin_gsms[i].name, name))
      return &sim->skin_gsms[i].gsm;
  }
  return NULL;
}

const struct swat3_gsm *swat3_sim_player_mesh(const struct swat3_sim *sim)
{
  if (!sim)
    return NULL;
  char gsm_name[64];
  format_skin_lod0_gsm(gsm_name, sizeof gsm_name, &sim->roster,
                       (int)sim->player.skin_idx);
  const struct swat3_gsm *m = find_skin_gsm(sim, gsm_name);
  if (m)
    return m;
  return sim->has_gsm_officer ? &sim->gsm_officer : NULL;
}

const struct swat3_gsm *swat3_sim_npc_mesh(const struct swat3_sim *sim,
                                           const struct swat3_npc *n)
{
  if (!sim || !n)
    return NULL;
  char gsm_name[64];
  format_skin_lod0_gsm(gsm_name, sizeof gsm_name, &sim->roster,
                       (int)n->skin_idx);
  const struct swat3_gsm *m = find_skin_gsm(sim, gsm_name);
  if (m)
    return m;
  if (n->role == SWAT3_ROLE_OFFICER && sim->has_gsm_officer)
    return &sim->gsm_officer;
  if (n->role == SWAT3_ROLE_HOSTAGE && sim->has_gsm_hostage)
    return &sim->gsm_hostage;
  if (sim->has_gsm_suspect)
    return &sim->gsm_suspect;
  return NULL;
}
