/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat4_ini: clean-room SWAT 4: Gold Edition INI/INT catalog & case-insensitive path resolver. */
#ifndef SWAT3_FMT_SWAT4_INI_H
#define SWAT3_FMT_SWAT4_INI_H

#include <stddef.h>
#include <stdint.h>

/* Resolve a `/` or `\` relative path beneath root ASCII case-insensitively.
 * Rejects `..` components. Returns 0 on hit and writes NUL-terminated path to out. */
int swat4_resolve_path(const char *root, const char *rel, char *out, size_t cap);

struct swat4_ini_kv {
  char *key;
  char *val;
};

struct swat4_ini_section {
  char *name;
  struct swat4_ini_kv *kvs;
  size_t nkvs, cap;
};

struct swat4_ini {
  struct swat4_ini_section *sections;
  size_t nsections, cap;
};

int swat4_ini_parse(const char *text, size_t len, struct swat4_ini *out);
int swat4_ini_load_file(const char *path, struct swat4_ini *out);
void swat4_ini_free(struct swat4_ini *ini);

const struct swat4_ini_section *swat4_ini_find_section(const struct swat4_ini *ini,
                                                       const char *name);
const char *swat4_ini_get(const struct swat4_ini_section *sec, const char *key);
size_t swat4_ini_get_all(const struct swat4_ini_section *sec, const char *key,
                         const char **out_vals, size_t max_vals);

/* Parse Unreal object reference like `Texture'gui_tex.thumb_sp-Foodwall'` or
 * `class'SwatEquipment.Stingray'` into cls, pkg, obj buffers. */
int swat4_parse_objref(const char *raw, char *cls, size_t cls_cap,
                       char *pkg, size_t pkg_cap, char *obj, size_t obj_cap);

enum swat4_campaign_id {
  SWAT4_CAMPAIGN_TRAINING = 0,
  SWAT4_CAMPAIGN_BASE = 1,
  SWAT4_CAMPAIGN_EXPANSION = 2
};

struct swat4_objective_spec {
  char name[64];
  char obj_class[64];
  char description[256];
  uint8_t is_primary;
  uint8_t is_hidden;
  int32_t time_limit;
};

struct swat4_mission_info {
  char map_name[48];
  char friendly_name[96];
  char map_path[512];
  char thumbnail_pkg[48], thumbnail_obj[64];
  char loading_pkg[48], loading_obj[64];
  char unlock_equipment_class[64];
  char entry_titles[2][64];
  uint8_t nentries;
  enum swat4_campaign_id campaign;
  uint8_t campaign_index;
  struct swat4_objective_spec objectives[16];
  size_t nobjectives;
  char **briefing_lines;
  size_t nbriefing_lines;
};

struct swat4_procedure_spec {
  char class_name[64];
  char description[192];
  int32_t value;
  int32_t total_bonus;
  double per_enemy_fraction;
  uint8_t is_bonus;
};

struct swat4_catalog {
  char root[512];
  uint8_t has_expansion;
  struct swat4_mission_info *missions;
  size_t nmissions;
  struct swat4_mission_info *mp_missions;
  size_t nmp_missions;
  struct swat4_procedure_spec procedures[32];
  size_t nprocedures;
};

int swat4_catalog_load(const char *install_root, struct swat4_catalog *out);
void swat4_catalog_free(struct swat4_catalog *cat);
const struct swat4_mission_info *swat4_catalog_find_mission(const struct swat4_catalog *cat,
                                                            const char *map_name);
const struct swat4_mission_info *swat4_catalog_find_mp_mission(const struct swat4_catalog *cat,
                                                               const char *map_name);

#endif
