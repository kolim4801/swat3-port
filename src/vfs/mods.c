/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "vfs/mods.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"

static const char header[] = "SWAT3_MODS_V1\n";

static int read_order(struct swat3_mods *mods, size_t *missing)
{
  FILE *file = fopen(mods->profile, "r");
  if (!file)
    return errno == ENOENT ? 0 : -1;
  struct swat3_mod_order order = {0};
  char line[162];
  int ok = fgets(line, sizeof line, file) && !strcmp(line, header);

  while (ok && fgets(line, sizeof line, file)) {
    size_t n = strcspn(line, "\r\n");
    if (line[n] != '\n' || order.count == SWAT3_MOD_ORDER_MAX) {
      ok = 0;
      break;
    }
    line[n] = '\0';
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
  if (fputs(header, file) < 0)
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
