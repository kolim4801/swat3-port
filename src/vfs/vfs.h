/* SPDX-License-Identifier: GPL-3.0-or-later */
/* vfs: read-only case-insensitive VFS over loose directories and PKZIP
 * (.res / .zip) containers (MASTER-PLAN §3 FMT-1, docs/formats/archive-res-zip.md). */
#ifndef SWAT3_VFS_H
#define SWAT3_VFS_H

#include <stddef.h>
#include <stdint.h>

const char *swat3_vfs_component(void);

struct swat3_vfs;

struct swat3_vfs *swat3_vfs_create(void);
void swat3_vfs_destroy(struct swat3_vfs *v);

/* Mount a loose directory or a PKZIP (.res/.zip) archive. Later mounts win
 * over earlier mounts (mount core .res first, mission .zip next, mods/loose
 * last). Returns 0 on success, -1 on error. */
int swat3_vfs_mount_dir(struct swat3_vfs *v, const char *dir_path);
int swat3_vfs_mount_zip(struct swat3_vfs *v, const char *zip_path);
/* Mark an explicitly enabled archive as an override for scoped textures. */
int swat3_vfs_mount_mod_zip(struct swat3_vfs *v, const char *zip_path);
int swat3_vfs_mount_zip_mem(struct swat3_vfs *v, const uint8_t *buf, size_t len,
                            const char *label);

/* Mount the core archives, the discovered mission ZIP archives and the
 * loose root override. Returns 0 if at least one layer mounted cleanly. */
int swat3_vfs_mount_gamedata(struct swat3_vfs *v, const char *gamedata_dir);
/* Mount a supplemental data directory without rediscovering existing mission ZIPs. */
int swat3_vfs_mount_mission_pack(struct swat3_vfs *v, const char *pack_dir);

/* Visit the last matching file per mounted layer, in increasing priority.
 * The callback borrows data for the duration of the call. */
int swat3_vfs_visit_basename(struct swat3_vfs *v, const char *basename,
                             int (*visit)(const char *, size_t, void *), void *ctx);

/* The same visit restricted to an exact virtual path. */
int swat3_vfs_visit_path(struct swat3_vfs *v, const char *path,
                         int (*visit)(const char *, size_t, void *), void *ctx);

struct swat3_vfs_listing {
  size_t count;
  char **paths;
};

/* List direct files under a top-level virtual directory with the given suffix.
 * Paths are normalized, sorted and unique across loose and archive mounts.
 * A missing directory yields an empty list. Free with swat3_vfs_free_listing. */
int swat3_vfs_list(const struct swat3_vfs *v, const char *dir, const char *suffix,
                   struct swat3_vfs_listing *out);
void swat3_vfs_free_listing(struct swat3_vfs_listing *listing);
/* Mount a normalized Mods listing entry, streaming a loose ZIP directly. */
int swat3_vfs_mount_mod_archive(struct swat3_vfs *v, const char *root, const char *entry);


/* Read an entire virtual path (case-insensitive, / and \ interchangeable)
 * into a freshly malloc'd buffer (*out_buf, NUL-terminated at (*out_buf)[*out_len]
 * for text convenience). Caller frees *out_buf. Returns 0 on success, -1 if missing/corrupt. */
int swat3_vfs_slurp(struct swat3_vfs *v, const char *vpath,
                    uint8_t **out_buf, size_t *out_len);
/* Resolve repeated data/mission*.dat names only inside <map>.zip. */
int swat3_vfs_slurp_mission(struct swat3_vfs *v, const char *map,
                            const char *vpath, uint8_t **out_buf, size_t *out_len);
/* Read the legacy per-mission sound table from the core data. */
int swat3_vfs_slurp_legacy_mission_sounds(struct swat3_vfs *v, const char *map,
                                   uint8_t **out_buf, size_t *out_len);
/* Like swat3_vfs_slurp_mission, but if <map>.zip has no match, also checks
 * loose directory mounts and non-.zip (.res) archives while still skipping
 * other <other>.zip mission archives. */
int swat3_vfs_slurp_mission_loose(struct swat3_vfs *v, const char *map,
                                  const char *vpath, uint8_t **out_buf,
                                  size_t *out_len);

/* Look up by basename (e.g. "a_kitstucco.bmp" or "missiona.scn"), optionally
 * matching extension-insensitively when vbase has no extension (tries .bmp,
 * .tga). Highest-priority mount wins. Returns 0 on hit. */
int swat3_vfs_slurp_basename(struct swat3_vfs *v, const char *basename,
                             uint8_t **out_buf, size_t *out_len);
/* Check for an indexed basename (with extension) without reading its payload. */
int swat3_vfs_has_basename(struct swat3_vfs *v, const char *basename);
/* Resolve a normalized basename to a readable filesystem path inside loose mounts. */
int swat3_vfs_resolve_loose_basename(const struct swat3_vfs *v, const char *basename,
                                     char *out_path, size_t out_cap);
/* World materials use enabled/loose overrides, the active mission archive,
 * then its classic directory and shared archives. Other mission archives
 * supply legacy cross-mission references only as a last resort. */
int swat3_vfs_slurp_world_texture(struct swat3_vfs *v, const char *map, const char *name,
                                  uint8_t **out_buf, size_t *out_len);
/* Audio basenames honor loose/mod/core overrides but exclude other missions. */
int swat3_vfs_slurp_audio(struct swat3_vfs *v, const char *map,
                           const char *basename, uint8_t **out_buf, size_t *out_len);
/* Bound both archive scratch and encoded output before allocation. */
int swat3_vfs_slurp_audio_limit(struct swat3_vfs *v, const char *map,
                           const char *basename, size_t limit,
                           uint8_t **out_buf, size_t *out_len);

/* Pure RFC 1951 raw Deflate decompressor (exposed for unit tests). */
int swat3_vfs_inflate(const uint8_t *src, size_t src_len,
                      uint8_t *dst, size_t dst_cap, size_t *out_len);

#endif
