/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_FMT_MISSION_H
#define SWAT3_FMT_MISSION_H

#include <stddef.h>
#include <stdint.h>

#define SWAT3_MISSION_NO_INDEX SIZE_MAX

enum swat3_mission_format {
  SWAT3_MISSION_SSE,
  SWAT3_MISSION_INFO,
  SWAT3_MISSION_OBJECTIVES,
  SWAT3_MISSION_CHARACTERS,
  SWAT3_MISSION_SKINS,
  SWAT3_MISSION_EFFECTS,
  SWAT3_MISSION_SPRITES,
  SWAT3_GLOBAL_OBJECTIVES,
  SWAT3_GLOBAL_CHARACTERS,
  SWAT3_GLOBAL_SKINS,
  SWAT3_GUNS,
  SWAT3_AMMO,
  SWAT3_ITEMS,
  SWAT3_CLASS_DATA,
  SWAT3_CLASS_ARMOR,
  SWAT3_OFFICERS,
  SWAT3_CONFIG,
  SWAT3_ENTITY_TEMPLATES,
  SWAT3_SOUNDS,
  SWAT3_MOVE_SCRIPT,
  SWAT3_CAMO,
  SWAT3_TACTICAL_UI,
  SWAT3_MP_MODELS,
  SWAT3_CUSTOM_CHAT
};

enum swat3_mission_section {
  SWAT3_SECTION_MAP,
  SWAT3_SECTION_INFO,
  SWAT3_SECTION_OBJECTIVES,
  SWAT3_SECTION_SWAT_START,
  SWAT3_SECTION_TERR_START,
  SWAT3_SECTION_CHARACTERS,
  SWAT3_SECTION_ENTRYPOINTS,
  SWAT3_SECTION_MAP_LOAD_DATA,
  SWAT3_SECTION_MAPS,
  SWAT3_SECTION_STRINGS,
  SWAT3_SECTION_EXCLUDE_MISSION,
  SWAT3_SECTION_VALOR_EVENTS,
  SWAT3_SECTION_SKINS,
  SWAT3_SECTION_EFFECTS,
  SWAT3_SECTION_SPRITES,
  SWAT3_SECTION_GUNS,
  SWAT3_SECTION_AMMO_DEFS,
  SWAT3_SECTION_AMMO_BODY,
  SWAT3_SECTION_AMMO_MATERIALS,
  SWAT3_SECTION_ITEMS,
  SWAT3_SECTION_TRANSITIONS,
  SWAT3_SECTION_INVENTORY_ITEMS,
  SWAT3_SECTION_ANIMATIONS,
  SWAT3_SECTION_STATE_TABLE,
  SWAT3_SECTION_ARMOR_BODY,
  SWAT3_SECTION_OFFICERS,
  SWAT3_SECTION_ENTITIES,
  SWAT3_SECTION_SOUND_ENVIRONMENTS,
  SWAT3_SECTION_SOUNDS,
  SWAT3_SECTION_SCRIPT,
  SWAT3_SECTION_CAMOS,
  SWAT3_SECTION_CAMO_TEXTURES,
  SWAT3_SECTION_BUTTONS,
  SWAT3_SECTION_INDICATORS,
  SWAT3_SECTION_MENU,
  SWAT3_SECTION_MP_MODELS,
  SWAT3_SECTION_MP_MODEL_ARMOR,
  SWAT3_SECTION_CUSTOM_CHAT
};

struct swat3_mission_block {
  const char *name;
  enum swat3_mission_section section;
  size_t parent; /* SWAT3_MISSION_NO_INDEX for a top-level block */
  size_t first_row, nrows; /* rows directly inside this block */
};

struct swat3_mission_row {
  size_t line; /* 1-based physical line */
  size_t first_field, nfields; /* range in document.fields */
};

/* Rows and fields retain source order and spelling. Quoted/bracketed values
 * and tuples retain their delimiters. Field layouts are in docs/formats/
 * text-dat-sse.md and the PAR-R5d format notes. */
struct swat3_mission_text {
  size_t nblocks, nrows, nfields;
  struct swat3_mission_block *blocks;
  struct swat3_mission_row *rows;
  const char **fields;
  char *storage;
};

/* Readers own their output; the input buffer may be freed after the call.
 * On error return -1, leave output empty, and report the source line if known
 * (0 for argument/allocation errors). error_line may be NULL. */
int swat3_fmt_parse_mission_text(const char *text, size_t len,
                                enum swat3_mission_format format,
                                struct swat3_mission_text *out, size_t *error_line);
void swat3_fmt_free_mission_text(struct swat3_mission_text *doc);

enum swat3_campaign_target_kind {
  SWAT3_CAMPAIGN_NODE,
  SWAT3_CAMPAIGN_WIN,
  SWAT3_CAMPAIGN_LOSE
};

struct swat3_campaign_branch {
  uint32_t priority;
  size_t line;
  const char *condition, *subject; /* bracket delimiters retained */
  enum swat3_campaign_target_kind target;
  size_t node; /* index in graph.nodes for SWAT3_CAMPAIGN_NODE */
};

struct swat3_campaign_node {
  uint32_t id;
  size_t line;
  const char *scenario;
  size_t first_branch, nbranches;
};

struct swat3_campaign {
  size_t start, nnodes, nbranches; /* start is an index in nodes */
  struct swat3_campaign_node *nodes; /* playable nodes, in source order */
  struct swat3_campaign_branch *branches; /* sorted by ascending priority per node */
  char *storage;
};

int swat3_fmt_parse_campaign(const char *text, size_t len,
                            struct swat3_campaign *out, size_t *error_line);
void swat3_fmt_free_campaign(struct swat3_campaign *graph);

#endif
