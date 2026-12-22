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
int swat3_fmt_load_jpg(const uint8_t *buf, size_t len, struct swat3_image *out);
int swat3_fmt_load_image(const uint8_t *buf, size_t len, int colorkey_transparent,
                         struct swat3_image *out);
void swat3_fmt_free_image(struct swat3_image *img);

#define SWAT3_WAL_MIP_LEVELS 4
struct swat3_wal_mip {
  uint32_t w, h;
  const uint8_t *indices;
};
struct swat3_wal {
  char name[33], next_name[33];
  uint32_t flags, contents, value;
  struct swat3_wal_mip mips[SWAT3_WAL_MIP_LEVELS];
};

/* WAL mip indices borrow buf. The palette is external. */
int swat3_fmt_load_wal(const uint8_t *buf, size_t len, struct swat3_wal *out);
/* Expand mip 0 to top-down 0xRRGGBBAA using a 768-byte RGB palette (or grayscale fallback if NULL). */
int swat3_fmt_wal_to_image(const struct swat3_wal *wal, const uint8_t *palette_rgb768,
                           int colorkey_transparent, struct swat3_image *out);

struct swat3_jbf_entry {
  const char *name; /* name_len bytes, no terminator */
  uint32_t name_len, source_w, source_h, source_bits, source_bytes, timestamp, ordinal;
  uint32_t w, h; /* thumbnail dimensions */
  size_t stride, image_bytes; /* decoded, including row padding */
  const uint8_t *packed;
  size_t packed_bytes;
};
struct swat3_jbf {
  const char *directory; /* first NUL-terminated header string */
  struct swat3_jbf_entry *entries;
  size_t nentries;
};

/* JBF owns its entry array. Directory, names and packet data borrow buf. */
int swat3_fmt_load_jbf(const uint8_t *buf, size_t len, struct swat3_jbf *out);
void swat3_fmt_free_jbf(struct swat3_jbf *cache);
/* Decode the cached DIB indices in stored (bottom-up) order, with padding. */
int swat3_fmt_unpack_jbf_thumbnail(const struct swat3_jbf_entry *entry,
                                  uint8_t *indices, size_t cap);

/* ---- FMT-4: .scn (NCSM v0x10d) 3D mission scenes ------------------------ */
struct swat3_vec3 { float x, y, z; };
struct swat3_vec2 { float u, v; };
struct swat3_plane { float nx, ny, nz, dist; };

#define SWAT3_BSP_NO_INDEX UINT16_MAX
struct swat3_bsp_node {
  uint16_t plane_idx; /* SWAT3_BSP_NO_INDEX identifies a leaf */
  uint16_t word_02;
  union {
    struct { uint16_t first_child, second_child; } branch;
    struct { uint16_t polygon_count, first_polygon; } leaf;
  };
  uint16_t parent; /* SWAT3_BSP_NO_INDEX at the root */
  uint16_t cell_idx; /* leaf cell reference, or SWAT3_BSP_NO_INDEX */
  uint16_t word_0c, word_0e;
};

#define SWAT3_SCN_SURFACE_REFLECTIVE 0x0040u
#define SWAT3_SCN_SURFACE_PROP       0x1000u /* non-walkable StaticMesh furniture/prop */
#define SWAT3_SCN_SURFACE_NOCLIP     0x2000u /* non-blocking trim/frame/clutter StaticMesh */

struct swat3_scn_poly {
  char tex_name[80];
  float u_off, v_off;
  uint16_t flags, alpha;
  uint16_t lmap_w, lmap_h;
  uint16_t tex_w, tex_h;
  uint16_t num_verts;
  uint32_t first_corner;
  uint32_t plane_idx;
  uint32_t cell_id;
  uint8_t vcolor_rgba[4]; /* average/base vertex tint when vcolor styles > 0 */
  uint8_t has_vcolor, flowing;
  const uint8_t *lightmap_rgb; /* borrowed from scene lightmap_data; RGB8 */
};

/* Rigid scene brush transform around a world-space hinge. */
struct swat3_submodel_xfm {
  struct swat3_vec3 hinge;
  struct swat3_vec3 offset;
  float yaw_deg;
  uint8_t hidden;
  uint8_t has_pitch;
  float pitch_deg;
  /* Pitch axis when has_pitch is set, otherwise the single axis for yaw_deg. */
  struct swat3_vec3 axis;
};

struct swat3_scn_submodel {
  uint32_t npolys, nplanes, nverts, ncorners, nnodes;
  struct swat3_bsp_node *nodes;
  struct swat3_scn_poly *polys;
  struct swat3_plane *planes;
  struct swat3_vec3 *verts;
  struct swat3_vec2 *uvs;
  uint32_t *indices;
  uint32_t *corner_rgba; /* per-corner 0xRRGGBBAA baked lightstyle color */
  struct swat3_vec3 bmin, bmax;
};

struct swat3_scn_kv {
  const char *key; /* NULL if the encoded key has zero bytes */
  const char *val;
  uint16_t key_len, val_len; /* encoded byte counts */
};
struct swat3_scn_entity {
  int32_t model_idx;
  uint32_t nkv;
  struct swat3_scn_kv *kv; /* view in file order */
};

struct swat3_scn_portal {
  uint16_t cell_a, cell_b; /* Compiled cell indices, with cell_a < cell_b. */
  struct swat3_vec3 normal, bmin, bmax;
  struct swat3_vec3 aperture[4];
  uint8_t has_aperture; /* Validated convex quad, ordered around the normal. */
};

struct swat3_prop_box { float x0, x1, y0, y1, z0, z1; };

struct swat3_scn {
  uint32_t npolys, nplanes, nverts, ncorners, nsubmodels, nentities, nnodes;
  struct swat3_bsp_node *nodes;
  struct swat3_scn_poly *polys;
  struct swat3_plane *planes;
  struct swat3_vec3 *verts;
  struct swat3_vec2 *uvs;
  uint32_t *indices;
  uint32_t *corner_rgba; /* per-corner 0xRRGGBBAA baked lightstyle color */
  struct swat3_scn_submodel *submodels;
  struct swat3_scn_portal *compiled_portals; /* Owned, excludes reflected surfaces. */
  size_t ncompiled_portals;
  uint32_t ncompiled_cells;
  const char **compiled_cell_skies; /* Owned index of borrowed names for multi-sky maps. */
  struct swat3_scn_entity *entities;
  struct swat3_scn_kv *entity_kv; /* owns the pairs and their string storage */
  size_t entity_bytes; /* allocated bytes for entities, pairs and strings */
  uint8_t *lightmap_data; /* owned tail storage; polygon views remain stable */
  size_t lightmap_bytes;
  struct swat3_prop_box *prop_boxes;
  uint32_t nprop_boxes;
  double texture_flow_rate; /* Diffuse U repeats per second. */
  const char *skybox_name, *default_skybox_name; /* Borrowed SCN property text. */
  struct swat3_vec3 bmin, bmax;
};

int swat3_fmt_load_scn(const uint8_t *buf, size_t len, struct swat3_scn *out);
/* Also retain the validated world and brush BSP nodes. Both loaders decode
 * the optional compiled portal table. The scene owns the returned arrays. */
int swat3_fmt_load_scn_bsp(const uint8_t *buf, size_t len, struct swat3_scn *out);
void swat3_fmt_free_scn(struct swat3_scn *scn);
/* ASCII case-insensitive first match in file order. Returned strings live
 * with the scene. An empty value is a valid match. */
const char *swat3_scn_ent_get(const struct swat3_scn_entity *e, const char *key);

/* ---- FMT-4: .ccm Cube Cell Map for AI navigation ------------------------ */
struct swat3_ccm {
  const uint8_t *data; /* borrows the immutable input buffer */
  size_t ncubes;
};

struct swat3_ccm_cube {
  uint8_t groups[5][9]; /* +0x00 .. +0x2c */
  uint8_t bytes_2d[7];
  int16_t cell_idx; /* -1 when unassigned */
  uint16_t words_36[3];
  uint32_t words_3c[3];
};

int swat3_fmt_load_ccm(const uint8_t *buf, size_t len, struct swat3_ccm *out);
int swat3_ccm_get_cube(const struct swat3_ccm *ccm, size_t index,
                      struct swat3_ccm_cube *out);

/* ---- FMT-5: .gsm (v0x405) 3D character & weapon meshes ------------------ */
struct swat3_gsm_tri {
  uint16_t mat_id;
  uint16_t c0, c1, c2;
};
struct swat3_gsm_corner {
  uint16_t pos_idx;
  uint16_t uv_idx;
};
#define SWAT3_MAX_BONES 256
struct swat3_bone {
  char name[64];
  int16_t parent;
  struct swat3_vec3 pos;
  float quat[4];
};
struct swat3_bone_pose {
  struct swat3_vec3 pos;
  float quat[4];
};
struct swat3_gsm_grip {
  char name[64];
  float axes[12]; /* three basis vectors, then origin; bone-local */
  uint16_t bone;
};
struct swat3_bone_name_index;

struct swat3_gsm {
  char root_name[32];
  uint32_t nbones, npos, nuvs, ncorners, ntris, ntex;
  struct swat3_vec3 *pos; /* transformed to model root space */
  struct swat3_vec2 *uvs;
  struct swat3_gsm_corner *corners;
  struct swat3_gsm_tri *tris;
  char tex_names[64][64]; /* diffuse basenames indexed by material ID */
  uint32_t mat_rgba[64];  /* fallback RGBA color when tex is missing */
  struct swat3_vec3 bmin, bmax;
  struct swat3_bone *bones;
  struct swat3_bone_name_index *bone_names;
  uint32_t nrigid;
  struct swat3_vec3 *local_pos;
  uint16_t *vertex_bone;
  uint8_t *blend_stream;
  size_t blend_size;
  uint8_t skin_validated;
  uint16_t ngrips, ngrippers;
  struct swat3_gsm_grip *grips, *grippers;
};
int swat3_fmt_load_gsm(const uint8_t *buf, size_t len, struct swat3_gsm *out);
void swat3_fmt_free_gsm(struct swat3_gsm *m);
/* Presentation only: caller owns the pose/output; shared bind mesh is immutable. */
void swat3_gsm_bind_pose(const struct swat3_gsm *m, struct swat3_bone_pose *pose);
int swat3_gsm_skin(const struct swat3_gsm *m, const struct swat3_bone_pose *pose,
                    struct swat3_vec3 *positions, size_t capacity);
/* Align an item's named grip with the character's evaluated gripper.
 * Output stays in character model space; shared meshes remain immutable. */
int swat3_gsm_attach(const struct swat3_gsm *character,
                      const struct swat3_bone_pose *pose,
                      const struct swat3_gsm *item, const char *grip,
                      struct swat3_vec3 *positions, size_t capacity);
/* Variant of swat3_gsm_attach for retail .gsm item meshes whose item grips[]
 * already store pre-inverted item-bone -> grip transforms (avoiding double
 * inversion). Character grippers[] remain forward; shared meshes remain immutable. */
int swat3_gsm_attach_preinverted(const struct swat3_gsm *character,
                                  const struct swat3_bone_pose *pose,
                                  const struct swat3_gsm *item, const char *grip,
                                  struct swat3_vec3 *positions, size_t capacity);

struct swat3_gsa_frame {
  struct swat3_vec3 position, root_position;
  float orientation[4];
};
struct swat3_gsa {
  uint16_t nbones, ntracks, nframes, fps;
  struct swat3_bone *bones;
  uint16_t *tracks;
  struct swat3_gsa_frame *frames;
  float *rotations; /* frame-major, ntracks XYZW quaternions per frame */
};
int swat3_fmt_load_gsa(const uint8_t *buf, size_t len, struct swat3_gsa *out);
void swat3_fmt_free_gsa(struct swat3_gsa *a);
/* Overlay only named tracks on an existing pose, for locomotion + upper body. */
int swat3_gsa_sample(const struct swat3_gsa *a, const struct swat3_gsm *m,
                      double seconds, int loop, struct swat3_bone_pose *pose);

/* ---- FMT-6: .cmp (DNSE) & .wav 16-bit mono PCM audio -------------------- */
struct swat3_pcm {
  uint32_t sample_rate;
  size_t nsamples;
  int16_t *samples;
};
int swat3_fmt_load_cmp(const uint8_t *buf, size_t len, struct swat3_pcm *out);
int swat3_fmt_load_wav(const uint8_t *buf, size_t len, struct swat3_pcm *out);
int swat3_fmt_load_ogg(const uint8_t *buf, size_t len, struct swat3_pcm *out);
void swat3_fmt_free_pcm(struct swat3_pcm *p);

#endif
