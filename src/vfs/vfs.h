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
int swat3_vfs_mount_zip_mem(struct swat3_vfs *v, const uint8_t *buf, size_t len,
                            const char *label);

/* Convenience: mount a full SWAT 3 gamedata root (Swatdata.res, Scenes.res,
 * Sound.res, plus loose root override). Returns 0 if at least one core layer
 * mounted cleanly. */
int swat3_vfs_mount_gamedata(struct swat3_vfs *v, const char *gamedata_dir);

/* Read an entire virtual path (case-insensitive, / and \ interchangeable)
 * into a freshly malloc'd buffer (*out_buf, NUL-terminated at (*out_buf)[*out_len]
 * for text convenience). Caller frees *out_buf. Returns 0 on success, -1 if missing/corrupt. */
int swat3_vfs_slurp(struct swat3_vfs *v, const char *vpath,
                    uint8_t **out_buf, size_t *out_len);
/* Resolve repeated data/mission*.dat names only inside <map>.zip. */
int swat3_vfs_slurp_mission(struct swat3_vfs *v, const char *map,
                            const char *vpath, uint8_t **out_buf, size_t *out_len);

/* Look up by basename (e.g. "a_kitstucco.bmp" or "missiona.scn"), optionally
 * matching extension-insensitively when vbase has no extension (tries .bmp,
 * .tga). Highest-priority mount wins. Returns 0 on hit. */
int swat3_vfs_slurp_basename(struct swat3_vfs *v, const char *basename,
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
