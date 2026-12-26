/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "vfs/mods.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"

static const char header[] = "SWAT3_MODS_V1";

static int strip_line_ending(char *line)
{
  size_t n = strcspn(line, "\r\n");
  if (line[n] != '\n' && !(line[n] == '\r' && line[n + 1] == '\n'))
    return -1;
  line[n] = '\0';
  return 0;
}

static int read_order(struct swat3_mods *mods, size_t *missing)
{
  FILE *file = fopen(mods->profile, "r");
  if (!file)
    return errno == ENOENT ? 0 : -1;
  struct swat3_mod_order order = {0};
  char line[162];
  int ok = fgets(line, sizeof line, file) && strip_line_ending(line) == 0 &&
           !strcmp(line, header);

  while (ok && fgets(line, sizeof line, file)) {
    if (strip_line_ending(line) != 0 || order.count == SWAT3_MOD_ORDER_MAX) {
      ok = 0;
      break;
    }
    size_t i = 0;
    while (i < mods->files.count && strcmp(line, mods->files.paths[i]))
      i++;
    if (i == mods->files.count) {
      (*missing)++;
    } else if (!swat3_mods_rank(&order, i)) {
      order.indices[order.count++] = i;
    }
  }
  ok = ok && !ferror(file);
  if (fclose(file) != 0 || !ok)
    return -1;
  mods->saved = order;
  return 0;
}

int swat3_mods_open(struct swat3_mods *mods, const struct swat3_vfs *vfs)
{
  if (!mods || !vfs)
    return -1;
  if (swat3_vfs_list(vfs, "mods", ".zip", &mods->files) != 0)
    return -1;
  size_t kept = 0;
  for (size_t i = 0; i < mods->files.count; i++) {
    char *entry = mods->files.paths[i];
    if (strpbrk(entry, "\r\n"))
      free(entry);
    else
      mods->files.paths[kept++] = entry;
  }
  mods->files.count = kept;
  size_t missing = 0;
  if (swat3_settings_config_path(mods->profile, "mods.list") != 0 ||
      read_order(mods, &missing) != 0)
    snprintf(mods->notice, sizeof mods->notice, "Could not read the saved mod list.");
  else if (missing)
    snprintf(mods->notice, sizeof mods->notice, "%zu saved mod archive(s) are missing.", missing);
  return 0;
}

static void remap_order_by_paths(const struct swat3_vfs_listing *old_files,
                                 const struct swat3_mod_order *old_order,
                                 const struct swat3_vfs_listing *new_files,
                                 struct swat3_mod_order *out_order)
{
  *out_order = (struct swat3_mod_order){0};
  if (!old_files || !old_order || !new_files)
    return;
  for (size_t i = 0; i < old_order->count; i++) {
    size_t old_idx = old_order->indices[i];
    if (old_idx >= old_files->count)
      continue;
    const char *path = old_files->paths[old_idx];
    for (size_t j = 0; j < new_files->count; j++) {
      if (!strcmp(path, new_files->paths[j]) && !swat3_mods_rank(out_order, j) &&
          out_order->count < SWAT3_MOD_ORDER_MAX) {
        out_order->indices[out_order->count++] = j;
        break;
      }
    }
  }
}

int swat3_mods_refresh(struct swat3_mods *mods, const struct swat3_vfs *vfs)
{
  if (!mods || !vfs)
    return -1;
  struct swat3_vfs_listing next_files = {0};
  if (swat3_vfs_list(vfs, "mods", ".zip", &next_files) != 0)
    return -1;
  size_t kept = 0;
  for (size_t i = 0; i < next_files.count; i++) {
    char *entry = next_files.paths[i];
    if (strpbrk(entry, "\r\n"))
      free(entry);
    else
      next_files.paths[kept++] = entry;
  }
  next_files.count = kept;

  struct swat3_mod_order next_saved = {0}, next_active = {0};
  remap_order_by_paths(&mods->files, &mods->saved, &next_files, &next_saved);
  remap_order_by_paths(&mods->files, &mods->active, &next_files, &next_active);
  swat3_vfs_free_listing(&mods->files);
  mods->files = next_files;
  mods->saved = next_saved;
  mods->active = next_active;
  snprintf(mods->notice, sizeof mods->notice, "Found %zu mod archive(s).", mods->files.count);
  return 0;
}

void swat3_mods_free(struct swat3_mods *mods)
{
  swat3_vfs_free_listing(&mods->files);
  *mods = (struct swat3_mods){0};
}

void swat3_mods_mount(struct swat3_mods *mods, struct swat3_vfs *vfs, const char *root)
{
  size_t failed = 0;
  mods->active.count = 0;
  for (size_t i = 0; i < mods->saved.count; i++) {
    const size_t index = mods->saved.indices[i];
    const char *path = mods->files.paths[index];
    if (swat3_vfs_mount_mod_archive(vfs, root, path) == 0) {
      mods->active.indices[mods->active.count++] = index;
      swat3_log(SWAT3_LOG_INFO, "mods", "enabled %s", path);
    } else {
      failed++;
      swat3_log(SWAT3_LOG_WARN, "mods", "could not mount %s", path);
    }
  }
  if (failed)
    snprintf(mods->notice, sizeof mods->notice, "%zu saved mod archive(s) could not open.", failed);
}

static int write_order(FILE *file, const void *data)
{
  const struct swat3_mods *mods = data;
  if (fprintf(file, "%s\n", header) < 0)
    return -1;
  for (size_t i = 0; i < mods->saved.count; i++) {
    if (fprintf(file, "%s\n", mods->files.paths[mods->saved.indices[i]]) < 0)
      return -1;
  }
  return 0;
}

int swat3_mods_save(struct swat3_mods *mods, const struct swat3_mod_order *order)
{
  if (order->count > SWAT3_MOD_ORDER_MAX)
    return -1;
  for (size_t i = 0; i < order->count; i++)
    if (order->indices[i] >= mods->files.count ||
        swat3_mods_rank(order, order->indices[i]) != i + 1)
      return -1;

  struct swat3_mods next = *mods;
  next.saved = *order;
  if (swat3_settings_write_atomic(mods->profile, write_order, &next) != 0)
    return -1;
  mods->saved = *order;
  return 0;
}

size_t swat3_mods_rank(const struct swat3_mod_order *order, size_t index)
{
  for (size_t i = 0; i < order->count; i++)
    if (order->indices[i] == index)
      return i + 1;
  return 0;
}

void swat3_mods_clear(struct swat3_mod_order *order)
{
  if (order)
    order->count = 0;
}

int swat3_mods_disable(struct swat3_mod_order *order, size_t index)
{
  if (!order)
    return -1;
  const size_t rank = swat3_mods_rank(order, index);
  if (!rank)
    return 0;
  memmove(order->indices + rank - 1, order->indices + rank,
          (order->count - rank) * sizeof order->indices[0]);
  order->count--;
  return 0;
}

int swat3_mods_toggle(struct swat3_mod_order *order, size_t index)
{
  const size_t rank = swat3_mods_rank(order, index);
  if (rank) {
    memmove(order->indices + rank - 1, order->indices + rank,
            (order->count - rank) * sizeof order->indices[0]);
    order->count--;
  } else {
    if (order->count == SWAT3_MOD_ORDER_MAX)
      return -1;
    order->indices[order->count++] = index;
  }
  return 0;
}

void swat3_mods_move(struct swat3_mod_order *order, size_t index, int earlier)
{
  const size_t rank = swat3_mods_rank(order, index);
  if (!rank || (earlier && rank == 1) || (!earlier && rank == order->count))
    return;
  const size_t other = earlier ? rank - 2 : rank;
  order->indices[rank - 1] = order->indices[other];
  order->indices[other] = index;
}
