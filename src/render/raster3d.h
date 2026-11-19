/* SPDX-License-Identifier: GPL-3.0-or-later */
/* render/raster3d: perspective-correct Z-buffered 3D software rasterizer,
 * VFS texture cache, 2D Shell/HUD blitter + 8x8 font, and PNG writer. */
#ifndef SWAT3_RASTER3D_H
#define SWAT3_RASTER3D_H

#include <stddef.h>
#include <stdint.h>

#include "fmt/fmt.h"
#include "vfs/vfs.h"

struct swat3_canvas {
  unsigned w, h;
  uint32_t *fb; /* w * h top-down 0xRRGGBBAA */
  float *zb;    /* w * h inverse-depth 1/z (0 = far clear) */
};

int swat3_canvas_init(struct swat3_canvas *c, unsigned w, unsigned h);
void swat3_canvas_free(struct swat3_canvas *c);
void swat3_canvas_clear(struct swat3_canvas *c, uint32_t rgba);

struct swat3_camera {
  struct swat3_vec3 pos;
  float yaw_rad;     /* 0 = +X, pi/2 = +Z (matches .scn angle deg * pi/180) */
  float pitch_rad;   /* positive = look up */
  float roll_rad;    /* lean roll */
  float fov_y_deg;   /* default 65 deg */
  int flashlight_on; /* dynamic tactical flashlight cone */
  float flash_blind; /* 0..1 flashbang screen bloom */
};

/* Texture cache backed by VFS */
#define SWAT3_TEX_CACHE_MAX 1024
struct swat3_tex_entry {
  char name[128]; /* Shell paths exceed 63 bytes; never truncate cache keys. */
  struct swat3_image img;
  int loaded;
  int colorkey_mode;
};
struct swat3_tex_cache {
  struct swat3_vfs *vfs;
  size_t count;
  struct swat3_tex_entry entries[SWAT3_TEX_CACHE_MAX];
};

void swat3_tex_cache_init(struct swat3_tex_cache *tc, struct swat3_vfs *vfs);
void swat3_tex_cache_free(struct swat3_tex_cache *tc);
const struct swat3_image *swat3_tex_cache_get(struct swat3_tex_cache *tc,
                                              const char *name,
                                              int colorkey_mode);

/* Submodel dynamic transform (e.g. rotating Door around hinge_pos by yaw_deg) */
struct swat3_submodel_xfm {
  struct swat3_vec3 hinge;
  float yaw_deg;
};

/* Low-level 3D convex polygon draw (used by SCN, GSM, and unit tests) */
struct swat3_vtx3d {
  struct swat3_vec3 pos;
  float u, v;
  uint32_t rgba; /* 0xRRGGBBAA vertex light color */
};

void swat3_canvas_draw_poly3d(struct swat3_canvas *c,
                              const struct swat3_camera *cam,
                              const struct swat3_vtx3d *verts, int nverts,
                              const struct swat3_image *tex, int double_sided);

/* High-level 3D world & mesh rendering */
void swat3_canvas_draw_scn(struct swat3_canvas *c,
                           const struct swat3_camera *cam,
                           const struct swat3_scn *scn,
                           const struct swat3_submodel_xfm *sub_xfms,
                           struct swat3_tex_cache *tc);

typedef const char *(*swat3_gsm_tex_resolve_fn)(const char *base_tex,
                                                char *scratch, size_t scratch_sz,
                                                void *user);

void swat3_canvas_draw_gsm_world_skinned(struct swat3_canvas *c,
                                         const struct swat3_camera *cam,
                                         const struct swat3_gsm *gsm,
                                         struct swat3_vec3 foot_pos,
                                         float yaw_rad, float scale_y,
                                         uint32_t tint_rgba,
                                         struct swat3_tex_cache *tc,
                                         swat3_gsm_tex_resolve_fn resolve_tex,
                                         void *resolve_user);

void swat3_canvas_draw_gsm_world(struct swat3_canvas *c,
                                 const struct swat3_camera *cam,
                                 const struct swat3_gsm *gsm,
                                 struct swat3_vec3 foot_pos,
                                 float yaw_rad, float scale_y,
                                 uint32_t tint_rgba,
                                 struct swat3_tex_cache *tc);

void swat3_canvas_draw_gsm_viewmodel(struct swat3_canvas *c,
                                     const struct swat3_gsm *gsm,
                                     float bob_x, float bob_y,
                                     float recoil, float length, struct swat3_vec3 render_offset,
                                     float muzzle_flash,
                                     struct swat3_tex_cache *tc);

/* 2D UI & HUD primitives */
void swat3_canvas_fill_rect(struct swat3_canvas *c, int x, int y, int w, int h,
                            uint32_t rgba);
void swat3_canvas_stroke_rect(struct swat3_canvas *c, int x, int y, int w, int h,
                              uint32_t rgba);
void swat3_canvas_blit_scaled(struct swat3_canvas *c,
                              const struct swat3_image *img,
                              int dx, int dy, int dw, int dh, int alpha_blend);
void swat3_canvas_blit_region_scaled(struct swat3_canvas *c,
                              const struct swat3_image *img,
                              unsigned sx, unsigned sy, unsigned sw, unsigned sh,
                              int dx, int dy, int dw, int dh, int alpha_blend);
void swat3_canvas_draw_text(struct swat3_canvas *c, int x, int y, int scale,
                            uint32_t rgba, const char *text);

/* Lossless PNG writer (pure C11, zero external libraries) */
#include <stdio.h>
/* Writes to an already-open stream; caller owns and closes the stream. */
int swat3_write_png_stream(FILE *fp, const uint32_t *rgba_px,
                           unsigned w, unsigned h);
int swat3_write_png(const char *path, const uint32_t *rgba_px,
                    unsigned w, unsigned h);

#endif
