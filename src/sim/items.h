/* SPDX-License-Identifier: GPL-3.0-or-later */
/* items: tactical utilities from Items.dat / moditems.dat (Flashbang, CSGas,
 * Chemlite, Semtex/C2, Toolkit, Handcuffs, OptiWand) and config.dat timers. */
#ifndef SWAT3_SIM_ITEMS_H
#define SWAT3_SIM_ITEMS_H

#include <stddef.h>
#include <stdint.h>

#include "fmt/fmt.h"

struct swat3_sim;
struct swat3_vfs;
struct swat3_text_catalog;

/* Pcontrol.con default utility slot order (+F3 .. +F9). */
enum swat3_util_id {
  SWAT3_UTIL_FLASHBANG = 0,
  SWAT3_UTIL_CSGAS     = 1,
  SWAT3_UTIL_CHEMLITE  = 2,
  SWAT3_UTIL_SEMTEX    = 3,
  SWAT3_UTIL_TOOLKIT   = 4,
  SWAT3_UTIL_HANDCUFFS = 5,
  SWAT3_UTIL_OPTIWAND  = 6,
  SWAT3_UTIL_COUNT     = 7
};

/* Extended SWAT 4 tactical utility slots packed into kit.stingers / kit.wedges
 * without expanding util_counts[7] inside swat3_sim_snapshot. */
#define SWAT3_EXT_UTIL_STINGER 7
#define SWAT3_EXT_UTIL_WEDGE   8
#define SWAT3_EXT_UTIL_TOTAL   9

enum swat3_chan_kind {
  SWAT3_CHAN_NONE = 0,
  SWAT3_CHAN_SEMTEX = 1,
  SWAT3_CHAN_TOOLKIT_DOOR = 2,
  SWAT3_CHAN_TOOLKIT_DEVICE = 3
};

enum swat3_item_style {
  SWAT3_ITEM_IMMEDIATE = 0,
  SWAT3_ITEM_DELAYED = 1,
  SWAT3_ITEM_THROWN = 2,
  SWAT3_ITEM_USE_AFTER_DELAY = 3
};

#define SWAT3_MAX_ITEMS      128
#define SWAT3_MAX_THROWN     8
#define SWAT3_MAX_GAS_CLOUDS 6
#define SWAT3_MAX_CHEMLITES  16

struct swat3_item_def {
  char key[48];
  char display_name[48];
  char sprite[48];
  char reticle[48];
  char dim_reticle[48];
  char sel_reticle[48];
  int use_counter;
  int style;
};

struct swat3_item_catalog {
  uint64_t signature;
  struct swat3_item_def defs[SWAT3_MAX_ITEMS];
  size_t count;
  int util_idx[SWAT3_UTIL_COUNT]; /* index in defs[] or -1 */
};

struct swat3_ent_template {
  char name[32];
  char cls[24];
  char skin[32];
  char bouncesound[32];
  char flysound[32];
  char flyeffect[32];
  float fuse;
  float gravity;
  float elasticity;
  float effectdist;
  uint8_t linktype;
  uint8_t dropped;
};

struct swat3_ent_template_catalog {
  struct swat3_ent_template *entries;
  size_t count;
  size_t cap;
};

/* Explicitly-aligned POD world utility state inside swat3_sim_snapshot. */
struct swat3_thrown_item {
  uint8_t active;
  uint8_t kind;       /* enum swat3_util_id */
  uint8_t owner_slot; /* 0 = lead, 1..9 = co-op */
  uint8_t pad0;
  struct swat3_vec3 pos;
  struct swat3_vec3 vel;
  uint16_t fuse_ticks;
  uint16_t pad1;
};

struct swat3_gas_cloud {
  uint8_t active;
  uint8_t pad0[3];
  struct swat3_vec3 pos;
  float radius;
  uint16_t ticks_left;
  uint16_t pad1;
};

struct swat3_chemlite {
  uint8_t active;
  uint8_t pad0[3];
  struct swat3_vec3 pos;
};

int swat3_items_load(struct swat3_item_catalog *cat, struct swat3_vfs *vfs);
int swat3_items_load_with_text(struct swat3_item_catalog *cat, struct swat3_vfs *vfs,
                               const struct swat3_text_catalog *text);
const struct swat3_item_def *swat3_items_find(const struct swat3_item_catalog *cat,
                                              const char *key);
int swat3_ent_templates_load(struct swat3_ent_template_catalog *cat, struct swat3_vfs *vfs);
void swat3_ent_templates_free(struct swat3_ent_template_catalog *cat);
const struct swat3_ent_template *swat3_ent_templates_find(const struct swat3_ent_template_catalog *cat,
                                                          const char *name);
int swat3_items_spawn_thrown_ex(struct swat3_sim *sim, int kind, int owner_slot,
                                struct swat3_vec3 pos, struct swat3_vec3 dir,
                                float speed, float gravity_scale, uint16_t fuse_ticks);
const char *swat3_util_name(enum swat3_util_id id);
const char *swat3_items_util_display_name(const struct swat3_item_catalog *cat,
                                          enum swat3_util_id id);

void swat3_items_detonate_flashbang(struct swat3_sim *sim, struct swat3_vec3 pos);
void swat3_items_detonate_stinger(struct swat3_sim *sim, struct swat3_vec3 pos);
void swat3_items_spawn_gas(struct swat3_sim *sim, struct swat3_vec3 pos);
void swat3_items_spawn_pepper_cloud(struct swat3_sim *sim, struct swat3_vec3 pos);
int swat3_items_deploy_wedge(struct swat3_sim *sim, int owner_slot);

/* Returns 1 when an active OptiWand mirror camera pose is resolved without
 * opening the door or modifying sim state (safe inside renderer). */
int swat3_items_optiwand_camera(const struct swat3_sim *sim, int slot,
                                struct swat3_vec3 eye, float yaw_rad,
                                struct swat3_vec3 *out_pos,
                                float *out_yaw_rad);

int swat3_items_is_toolkit_device(const struct swat3_scn *scn,
                                    const struct swat3_scn_entity *ent);
/* Legacy Trigger_Device ordinals lead the list. Toolkit switches follow. */
unsigned swat3_items_list_toolkit_devices(const struct swat3_scn *scn, uint32_t *entities, unsigned limit);
int swat3_items_resolve_device_ordinal(const struct swat3_sim *sim, int target_ord,
                                     uint32_t *out_ent_idx);
struct swat3_vec3 swat3_items_clamp_los(const struct swat3_sim *sim,
                                        struct swat3_vec3 from,
                                        struct swat3_vec3 to);

void swat3_items_step_actor(struct swat3_sim *sim, int owner_slot,
                            uint32_t actions, uint32_t prev_actions);
void swat3_items_step_world(struct swat3_sim *sim);

#endif
