/* SPDX-License-Identifier: GPL-3.0-or-later */
/* char_anim: 12-class *_data.dat animation catalog, bounded LRU GSA cache,
 * and contextual pose selection/transition timing for character meshes. */
#ifndef SWAT3_CHAR_ANIM_H
#define SWAT3_CHAR_ANIM_H

#include "sim/sim.h"

#include <stddef.h>
#include <stdint.h>

#define SWAT3_ANIM_NAME_MAX 40u
#define SWAT3_ANIM_CACHE_SLOTS 128u
#define SWAT3_ANIM_CACHE_MAX_BYTES (8u * 1024u * 1024u)
#define SWAT3_ANIM_LRU_PROTECT 8u

enum swat3_anim_class {
  SWAT3_ACLS_BF1 = 0,
  SWAT3_ACLS_BG1,
  SWAT3_ACLS_BG2,
  SWAT3_ACLS_BG3,
  SWAT3_ACLS_FH1,
  SWAT3_ACLS_FH2,
  SWAT3_ACLS_KID,
  SWAT3_ACLS_MH1,
  SWAT3_ACLS_MH2,
  SWAT3_ACLS_PRH,
  SWAT3_ACLS_SWT,
  SWAT3_ACLS_TAC,
  SWAT3_ACLS_COUNT
};

enum swat3_anim_region {
  SWAT3_AREG_FULL = 0,
  SWAT3_AREG_LOWER = 1,
  SWAT3_AREG_UPPER = 2
};

struct swat3_anim_trans {
  char from[SWAT3_ANIM_NAME_MAX];
  char to[SWAT3_ANIM_NAME_MAX];
  float seconds;
};

struct swat3_anim_inv {
  char item[32];
  char take_out[SWAT3_ANIM_NAME_MAX];
  char put_away[SWAT3_ANIM_NAME_MAX];
  char aim_low[SWAT3_ANIM_NAME_MAX];
  char aim_high[SWAT3_ANIM_NAME_MAX];
  char use_low[SWAT3_ANIM_NAME_MAX];
  char use_med[SWAT3_ANIM_NAME_MAX];
  char use_high[SWAT3_ANIM_NAME_MAX];
  char reload[SWAT3_ANIM_NAME_MAX];
  char speed_reload[SWAT3_ANIM_NAME_MAX];
};

struct swat3_anim_def {
  char name[SWAT3_ANIM_NAME_MAX];
  char next[SWAT3_ANIM_NAME_MAX];
  uint8_t region;
  uint8_t type;
  uint8_t priority;
  uint8_t pad;
  char sound[32];
};

struct swat3_anim_state_row {
  char state[40];
  char event[32];
  char action[48];
  char next_state[40];
};

struct swat3_anim_class_data {
  char prefix[4];
  uint8_t loaded;
  uint16_t expected_bones;
  float default_transition;
  struct swat3_anim_trans *trans;
  size_t ntrans, cap_trans;
  struct swat3_anim_inv *inv;
  size_t ninv, cap_inv;
  struct swat3_anim_def *anims;
  size_t nanims, cap_anims;
  struct swat3_anim_state_row *states;
  size_t nstates, cap_states;
};

struct swat3_anim_cache_slot {
  char key[SWAT3_ANIM_NAME_MAX];
  uint64_t last_use;
  size_t bytes;
  uint8_t occupied;
  uint8_t valid;
  struct swat3_gsa gsa;
};

struct swat3_anim_catalog {
  struct swat3_vfs *vfs;
  struct swat3_anim_class_data classes[SWAT3_ACLS_COUNT];
  struct swat3_anim_cache_slot cache[SWAT3_ANIM_CACHE_SLOTS];
  uint64_t lru_clock;
  size_t cache_bytes;
  uint32_t cache_hits;
  uint32_t cache_misses;
  uint32_t cache_evictions;
};

struct swat3_anim_selection {
  char base_clip[SWAT3_ANIM_NAME_MAX];
  char upper_clip[SWAT3_ANIM_NAME_MAX];
  uint8_t base_loop;
  uint8_t base_is_crouch;
  uint8_t upper_is_aim;
  uint8_t base_region;
};

const char *swat3_anim_class_prefix(int cls_idx);
int swat3_anim_class_from_prefix(const char *s);

int swat3_anim_catalog_load(struct swat3_anim_catalog *cat, struct swat3_vfs *vfs);
void swat3_anim_catalog_free(struct swat3_anim_catalog *cat);

int swat3_anim_resolve_class(const struct swat3_anim_catalog *cat,
                             const struct swat3_roster_catalog *roster,
                             int skin_idx, enum swat3_npc_role role,
                             const struct swat3_gsm *gm);

const struct swat3_anim_def *swat3_anim_find_anim(const struct swat3_anim_catalog *cat,
                                                  int cls_idx, const char *name);
const struct swat3_anim_inv *swat3_anim_find_inv(const struct swat3_anim_catalog *cat,
                                                 int cls_idx, const char *weapon_key);
float swat3_anim_transition_time(const struct swat3_anim_catalog *cat, int cls_idx,
                                 const char *from_clip, const char *to_clip);

const struct swat3_gsa *swat3_anim_get_gsa(struct swat3_anim_catalog *cat,
                                           const char *clip_name,
                                           uint16_t expected_bones);

void swat3_anim_select_clips(const struct swat3_anim_catalog *cat, int cls_idx,
                             const struct swat3_npc *n, const char *weapon_key,
                             int moving, int fast_move, int cuff_active,
                             int comply_done, int hit_flinch_active,
                             int show_weapon, struct swat3_anim_selection *out);

#endif
