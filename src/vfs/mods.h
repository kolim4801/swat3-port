/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_MODS_H
#define SWAT3_MODS_H

#include "core/settings.h"
#include "vfs/vfs.h"

#define SWAT3_MOD_ORDER_MAX 32

struct swat3_mod_order {
  size_t count;
  size_t indices[SWAT3_MOD_ORDER_MAX];
};

struct swat3_mods {
  struct swat3_vfs_listing files;
  struct swat3_mod_order saved;
  struct swat3_mod_order active;
  char profile[SWAT3_SETTINGS_PATH_SIZE];
  char notice[96];
};

int swat3_mods_open(struct swat3_mods *mods, const struct swat3_vfs *vfs);
int swat3_mods_refresh(struct swat3_mods *mods, const struct swat3_vfs *vfs);
void swat3_mods_free(struct swat3_mods *mods);
void swat3_mods_mount(struct swat3_mods *mods, struct swat3_vfs *vfs, const char *root);
int swat3_mods_save(struct swat3_mods *mods, const struct swat3_mod_order *order);
size_t swat3_mods_rank(const struct swat3_mod_order *order, size_t index);
void swat3_mods_clear(struct swat3_mod_order *order);
int swat3_mods_disable(struct swat3_mod_order *order, size_t index);
int swat3_mods_toggle(struct swat3_mod_order *order, size_t index);
void swat3_mods_move(struct swat3_mod_order *order, size_t index, int earlier);

#endif
