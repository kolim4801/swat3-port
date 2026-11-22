/* SPDX-License-Identifier: GPL-3.0-or-later */
/* roster: 67-officer D-Platoon roster (OFFICERS.DAT), character & skin
 * tables (characters.dat / SKINS.DAT + mission/mod overlays), and camos
 * (camo.dat / modCamo.dat) with two-stage CamoTexOverrides resolution. */
#ifndef SWAT3_SIM_ROSTER_H
#define SWAT3_SIM_ROSTER_H

#include <stddef.h>
#include <stdint.h>

struct swat3_vfs;

#define SWAT3_ROSTER_COUNT 67
#define SWAT3_CAMO_NONE    255u
#define SWAT3_MAX_SKINS    32767u

struct swat3_officer_def {
  uint8_t  id;
  char     rank;      /* 'A' = Assaulter, 'S' = Sergeant, 'E' = Element Leader */
  uint8_t  squad;     /* 1..6 (0 for default) */
  char     race[4];   /* "W", "WB", "WG", "B", "H", "A" */
  uint32_t serial;
  uint8_t  medals[4]; /* valor, police medal, police star, unit citation */
  uint8_t  stress;
  uint8_t  marksmanship;
  uint8_t  aggression;
  uint8_t  years;
  char     mugshot[24];
  char     first[21];
  char     last[21];
  char     callsign[12];
  char     nick[33];
  char     model[24];
  char     armor[20];
  char     bio[640];
};

struct swat3_char_def {
  char    id[32];
  uint8_t stress;
  uint8_t marksmanship;
  uint8_t aggression;
  uint8_t years;
  uint8_t hostile;
  uint8_t is_mission;
  char    model[32];
  char    armor[24];
  char    name_key[96];
  char    display_name[48];
};

struct swat3_skin_def {
  char     id[32];
  char     lod0[40];
  char     lod1[40];
  char     footstep[20];
  uint8_t  gas_resistant;
  uint16_t face_metrics[10];
};

struct swat3_camo_def {
  char    id[16];
  uint8_t goodguy;
  uint8_t compat_untrimmed_literal;
  char    example_bmp[32];
  char    name_key[64];
  char    name[48];
};

struct swat3_camo_override {
  char camo[16];
  char skin[32];
  char src_tex[40];
  char dst_tex[40];
};

struct swat3_slot_profile {
  char    first[21];
  char    last[21];
  char    nick[33];
  char    race[4];
  uint8_t years;
};

/* Inline footprint kept <= 128 B so stack-allocated struct swat3_sim fits
 * test budgets cleanly; all tables live on the heap and are freed via free(). */
struct swat3_roster_catalog {
  struct swat3_officer_def   *officers;
  struct swat3_officer_def   *base_officers;
  struct swat3_char_def      *chars;
  struct swat3_skin_def      *skins;
  struct swat3_camo_def      *camos;
  struct swat3_camo_override *overrides;
  uint32_t nchars, cap_chars, base_nchars;
  uint32_t nskins, cap_skins, base_nskins;
  uint32_t ncamos, cap_camos;
  uint32_t noverrides, cap_overrides;
  uint64_t signature;
  uint64_t mission_signature;
};

int swat3_roster_load(struct swat3_roster_catalog *cat, struct swat3_vfs *vfs);
void swat3_roster_free(struct swat3_roster_catalog *cat);

void swat3_roster_rewind_mission(struct swat3_roster_catalog *cat);
int swat3_roster_load_mission(struct swat3_roster_catalog *cat,
                              struct swat3_vfs *vfs, const char *map_name);
int swat3_roster_probe_mission(const struct swat3_roster_catalog *base_cat,
                               struct swat3_vfs *vfs, const char *map_name,
                               uint64_t *out_sig);
int swat3_roster_stage_mission(struct swat3_roster_catalog *cat,
                               struct swat3_vfs *vfs, const char *map_name,
                               struct swat3_roster_catalog *out_staged);
int swat3_roster_stage_mission_ex(struct swat3_roster_catalog *cat,
                                  struct swat3_vfs *vfs, const char *map_name,
                                  int allow_loose,
                                  struct swat3_roster_catalog *out_staged);
void swat3_roster_commit_staged_mission(struct swat3_roster_catalog *cat,
                                        struct swat3_roster_catalog *staged);
int swat3_roster_resolve_strings(struct swat3_roster_catalog *cat,
                                 struct swat3_vfs *vfs);

int swat3_roster_find_char(const struct swat3_roster_catalog *cat, const char *id);
int swat3_roster_find_skin(const struct swat3_roster_catalog *cat, const char *id);
int swat3_roster_find_camo(const struct swat3_roster_catalog *cat, const char *id);
/* Returns next goodguy != 0 camo index (< SWAT3_CAMO_NONE), or -1 if none eligible. */
int swat3_roster_next_good_camo(const struct swat3_roster_catalog *cat, int cur);

void swat3_roster_select_squad(const struct swat3_roster_catalog *cat,
                               int squad_id, uint8_t out_slots[5]);
void swat3_roster_cycle_slot(const struct swat3_roster_catalog *cat,
                             int squad_id, uint8_t slots[5],
                             int slot_idx, int dir);

int swat3_roster_edit_apply(struct swat3_roster_catalog *cat, int officer_id,
                            const char *first, const char *last,
                            const char *nick, int years, const char *race);
int swat3_roster_edit_reset(struct swat3_roster_catalog *cat, int officer_id);
int swat3_roster_restore_slot_profile(struct swat3_roster_catalog *cat,
                                      int officer_id,
                                      const struct swat3_slot_profile *prof);

const char *swat3_roster_resolve_tex(const struct swat3_roster_catalog *cat,
                                     struct swat3_vfs *vfs,
                                     int skin_idx, int camo_idx,
                                     const char *race, int elem_slot,
                                     const char *base_tex,
                                     char *out_buf, size_t out_sz);

const char *const *swat3_roster_races(size_t *out_count);

#endif
