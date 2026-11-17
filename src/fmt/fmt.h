/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fmt: clean-room format readers per docs/formats/ (FMT-2..FMT-6). */
#ifndef SWAT3_FMT_H
#define SWAT3_FMT_H

#include <stddef.h>
#include <stdint.h>

const char *swat3_fmt_component(void);

/* ---- FMT-2: .dat / .sse structured text --------------------------------- */
#define SWAT3_DAT_MAX_COLS 32
struct swat3_dat_row {
  char block[32];
  int ncols;
  char *cols[SWAT3_DAT_MAX_COLS];
};
struct swat3_dat_table {
  size_t nrows, cap;
  struct swat3_dat_row *rows;
};
int swat3_fmt_parse_dat(const char *text, size_t len, struct swat3_dat_table *out);
void swat3_fmt_free_dat(struct swat3_dat_table *t);

struct swat3_sse_info {
  char map_name[32];
  char short_name[16];
  char title[96];
  char full_desc[1024];
};
int swat3_fmt_parse_sse(const char *text, size_t len, const char *filename_hint,
                        struct swat3_sse_info *out);

/* ---- FMT-3: .bmp / .tga images -> 0xRRGGBBAA ---------------------------- */
struct swat3_image {
  unsigned w, h;
  uint32_t *px; /* top-down 0xRRGGBBAA (matches swat3_renderer_readback) */
};
int swat3_fmt_load_bmp(const uint8_t *buf, size_t len, int colorkey_transparent,
                       struct swat3_image *out);
int swat3_fmt_load_tga(const uint8_t *buf, size_t len, struct swat3_image *out);
int swat3_fmt_load_image(const uint8_t *buf, size_t len, int colorkey_transparent,
                         struct swat3_image *out);
void swat3_fmt_free_image(struct swat3_image *img);

/* ---- FMT-4: .scn (NCSM v0x10d) 3D mission scenes ------------------------ */
struct swat3_vec3 { float x, y, z; };
struct swat3_vec2 { float u, v; };
struct swat3_plane { float nx, ny, nz, dist; };

struct swat3_scn_poly {
  char tex_name[32];
  float u_off, v_off;
  uint16_t flags, alpha;
  uint16_t lmap_w, lmap_h;
  uint16_t tex_w, tex_h;
  uint32_t first_corner;
  uint16_t plane_idx;
  uint16_t num_verts;
  uint32_t cell_id;
  uint8_t vcolor_rgba[4]; /* average/base vertex tint when vcolor styles > 0 */
  uint8_t has_vcolor;
};

struct swat3_scn_submodel {
  uint32_t npolys, nplanes, nverts, ncorners;
  struct swat3_scn_poly *polys;
  struct swat3_plane *planes;
  struct swat3_vec3 *verts;
  struct swat3_vec2 *uvs;
  uint32_t *indices;
  uint32_t *corner_rgba; /* per-corner 0xRRGGBBAA baked lightstyle color */
  struct swat3_vec3 bmin, bmax;
};

#define SWAT3_ENT_MAX_KV 24
struct swat3_scn_kv {
  char key[32];
  char val[128];
};
struct swat3_scn_entity {
  int32_t model_idx;
  uint32_t nkv;
  struct swat3_scn_kv kv[SWAT3_ENT_MAX_KV];
};

struct swat3_scn {
  uint32_t npolys, nplanes, nverts, ncorners, nsubmodels, nentities;
  struct swat3_scn_poly *polys;
  struct swat3_plane *planes;
  struct swat3_vec3 *verts;
  struct swat3_vec2 *uvs;
  uint32_t *indices;
  uint32_t *corner_rgba; /* per-corner 0xRRGGBBAA baked lightstyle color */
  struct swat3_scn_submodel *submodels;
  struct swat3_scn_entity *entities;
  struct swat3_vec3 bmin, bmax;
};

int swat3_fmt_load_scn(const uint8_t *buf, size_t len, struct swat3_scn *out);
void swat3_fmt_free_scn(struct swat3_scn *scn);
const char *swat3_scn_ent_get(const struct swat3_scn_entity *e, const char *key);

/* ---- FMT-5: .gsm (v0x405) 3D character & weapon meshes ------------------ */
struct swat3_gsm_tri {
  uint16_t mat_id;
  uint16_t c0, c1, c2;
};
struct swat3_gsm_corner {
  uint16_t pos_idx;
  uint16_t uv_idx;
};
struct swat3_gsm {
  char root_name[32];
  uint32_t nbones, npos, nuvs, ncorners, ntris, ntex;
  struct swat3_vec3 *pos; /* transformed to model root space */
  struct swat3_vec2 *uvs;
  struct swat3_gsm_corner *corners;
  struct swat3_gsm_tri *tris;
  char tex_names[16][64]; /* basenames indexed by mat_id */
  struct swat3_vec3 bmin, bmax;
};
int swat3_fmt_load_gsm(const uint8_t *buf, size_t len, struct swat3_gsm *out);
void swat3_fmt_free_gsm(struct swat3_gsm *m);

/* ---- FMT-6: .cmp (DNSE) & .wav 16-bit mono PCM audio -------------------- */
struct swat3_pcm {
  uint32_t sample_rate;
  size_t nsamples;
  int16_t *samples;
};
int swat3_fmt_load_cmp(const uint8_t *buf, size_t len, struct swat3_pcm *out);
int swat3_fmt_load_wav(const uint8_t *buf, size_t len, struct swat3_pcm *out);
void swat3_fmt_free_pcm(struct swat3_pcm *p);

#endif
