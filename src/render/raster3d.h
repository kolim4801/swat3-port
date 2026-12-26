/* SPDX-License-Identifier: GPL-3.0-or-later */
/* render/raster3d: perspective-correct Z-buffered 3D software rasterizer,
 * VFS texture cache, 2D Shell/HUD blitter + 8x8 font, and PNG writer. */
#ifndef SWAT3_RASTER3D_H
#define SWAT3_RASTER3D_H

#include <stddef.h>
#include <stdint.h>

#include "fmt/fmt.h"
#include "vfs/vfs.h"

struct swat3_gpu_world;
struct depth_sort_face;

struct swat3_canvas {
  unsigned w, h;
  uint32_t *fb; /* w * h top-down 0xRRGGBBAA */
  float *zb;    /* w * h inverse-depth 1/z (0 = far clear) */
  struct swat3_gpu_world *gpu_world; /* Borrowed by the main world canvas. */
  uint64_t gpu_revision; /* Scene generation, or 0 when unknown. */
  uint64_t scene_tick; /* Mission time for flowing world materials. */
  const char *skybox_name; /* Optional skybox for this camera's cell. */
  unsigned skybox_cell; /* One plus the compiled cell index, or zero if unknown. */
  uint32_t *face_priority; /* Optional original face order for depth ties. */
  float scene_flow_frac; /* Sub-tick interpolation [0, 1) added to scene_tick for water flow. */
  int gpu_dynamic_active; /* Opt in during a GPU dynamic pass. */
  int gpu_queue_only; /* Leave canvas pixels and depth untouched while queueing. */
  int hud_overlay_only;
  int hud_unchanged;
  unsigned world_gl_tex;
  struct depth_sort_face *depth_order_scratch;
  size_t depth_order_capacity;
};

int swat3_canvas_init(struct swat3_canvas *c, unsigned w, unsigned h);
void swat3_canvas_free(struct swat3_canvas *c);
void swat3_canvas_clear(struct swat3_canvas *c, uint32_t rgba);

#define SWAT3_MAX_DLIGHTS 8

struct swat3_dlight {
  struct swat3_vec3 pos;
  float radius;
  float r, g, b; /* 0..1 additive color scale */
};

struct swat3_actor_light {
  uint8_t active;
  float amb_r, amb_g, amb_b; /* 0..255 room ambient/fill color */
  float dir_r, dir_g, dir_b; /* 0..255 directional key light color */
  struct swat3_vec3 dir;     /* unit world vector toward dominant light */
  float floor_y;             /* detected floor Y beneath actor */
};

struct swat3_camera {
  struct swat3_vec3 pos;
  float yaw_rad;     /* 0 = +X, pi/2 = +Z (matches .scn angle deg * pi/180) */
  float pitch_rad;   /* positive = look up */
  float roll_rad;    /* lean roll */
  float fov_y_deg;   /* default 65 deg */
  int flashlight_on; /* dynamic tactical flashlight cone */
  uint8_t no_flash_shadow, dlight_shadows; /* zero keeps flashlight shadows only */
  float flash_blind; /* 0..1 flashbang screen bloom */
  int disable_lightmaps;
  int brightness;    /* -50..50 gamma/brightness adjustment */
  unsigned ndlights;
  struct swat3_dlight dlights[SWAT3_MAX_DLIGHTS];
  struct swat3_actor_light actor_light;
  int fog_enabled;
  float fog_start, fog_end;
  float fog_r, fog_g, fog_b; /* 0..1 atmospheric fog color */
};

struct swat3_camera_basis {
  struct swat3_vec3 pos;
  int has_clip_plane;
  struct swat3_vec3 clip_normal;
  float clip_dist;
  struct swat3_vec3 right, up, fwd;
  float focal_x, focal_y;
  float half_w, half_h;
  float viewport_half_h;
  int flashlight_on;
  uint8_t no_flash_shadow, dlight_shadows;
  int disable_lightmaps;
  int brightness;
  unsigned ndlights;
  struct swat3_dlight dlights[SWAT3_MAX_DLIGHTS];
  struct swat3_actor_light actor_light;
  int fog_enabled;
  float fog_start, fog_end;
  float fog_r, fog_g, fog_b; /* 0..1 atmospheric fog color */
};
void swat3_camera_basis_init(const struct swat3_canvas *c, const struct swat3_camera *camera,
                              struct swat3_camera_basis *basis);
void swat3_canvas_snapshot_depth_tiles(const struct swat3_canvas *c, float *tile_min_z,
                                       unsigned *out_cols, unsigned *out_rows, size_t max_tiles);
int swat3_canvas_aabb_visible(const struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                              struct swat3_vec3 bmin, struct swat3_vec3 bmax,
                              const float *tile_min_z, unsigned cols, unsigned rows);
struct swat3_tex_cache;
void swat3_scn_sample_actor_light(const struct swat3_scn *scn,
                                  struct swat3_vec3 foot_pos,
                                  int disable_lightmaps,
                                  struct swat3_actor_light *out);
void swat3_scn_sample_actor_light_cached(struct swat3_tex_cache *tc,
                                         const struct swat3_scn *scn,
                                         uint64_t revision,
                                         struct swat3_vec3 foot_pos,
                                         int disable_lightmaps,
                                         struct swat3_actor_light *out);
int swat3_bsp_face_drawable(const struct swat3_scn_poly *p);

/* Texture cache backed by VFS */
#define SWAT3_TEX_CACHE_MAX 1024
struct swat3_tex_entry {
  char name[128]; /* Shell paths exceed 63 bytes; never truncate cache keys. */
  struct swat3_image img;
  uint32_t hash;
  int loaded;
  int colorkey_mode;
  uint8_t has_opaque_alpha, has_partial_alpha, is_wal;
  uint32_t wal_flags, wal_contents, wal_value;
  int scope;
  char mission[32];
};
struct swat3_brush_material;
struct swat3_decal_materials;
struct swat3_floor_light_cache;
struct swat3_sky_cache;
struct swat3_translucent_scene;
struct swat4_tex_source;
struct swat4_ukx_mesh;
struct swat4_ukx_anim_set;

struct swat3_tex_cache {
  struct swat3_vfs *vfs;
  size_t count;
  uint16_t slots[2 * SWAT3_TEX_CACHE_MAX]; /* One-based indexes into entries. */
  struct swat3_tex_entry entries[SWAT3_TEX_CACHE_MAX];
  struct swat3_brush_material *brush_materials;
  struct swat3_decal_materials *decal_materials;
  struct swat3_floor_light_cache *floor_light_cache;
  struct swat3_sky_cache *sky_cache;
  struct swat3_translucent_scene *translucent_scene;
  const struct swat3_scn *brush_scene;
  uint64_t brush_revision;
  char active_map[32];
  uint8_t wal_palette[768];
  uint8_t wal_palette_checked, has_wal_palette;
  char swat4_root[512];
  struct swat4_tex_source *s4_src;
};

void swat3_tex_cache_init(struct swat3_tex_cache *tc, struct swat3_vfs *vfs);
void swat3_tex_cache_set_swat4(struct swat3_tex_cache *tc, const char *swat4_root);
void swat3_tex_cache_free(struct swat3_tex_cache *tc);
void swat3_tex_cache_prewarm_actor_light(struct swat3_tex_cache *tc,
                                        const struct swat3_scn *scn,
                                        uint64_t revision);
void swat3_tex_cache_prewarm_translucent(const struct swat3_scn *scene,
                                         uint64_t revision,
                                         struct swat3_tex_cache *tc,
                                         const struct swat3_image **out_imgs,
                                         size_t *out_count, size_t cap);
/* A different map retires its texture and material references before drawing.
 * Re-entering the same map keeps textures cached, even with a new scene revision. */
void swat3_tex_cache_use_map(struct swat3_tex_cache *tc, const char *map);
const struct swat3_image *swat3_tex_cache_get(struct swat3_tex_cache *tc,
                                              const char *name,
                                              int colorkey_mode);

/* BSP materials use the active map's mount scope. */
const struct swat3_image *swat3_tex_cache_get_world(struct swat3_tex_cache *tc, const char *name);
const struct swat3_gsm *swat3_tex_cache_get_world_gsm(struct swat3_tex_cache *tc, const char *name);
const struct swat3_tex_entry *swat3_tex_cache_world_entry(struct swat3_tex_cache *tc, const char *name);
/* Called for a drawable face with its resolved material, if available. */
int swat3_bsp_face_writes_depth(const struct swat3_scn_poly *poly, const struct swat3_tex_entry *entry);

/* Use an exact virtual path from the given mission archive, or the global VFS
 * when mission is NULL. Missing images do not take a texture cache slot. */
const struct swat3_image *swat3_tex_cache_get_asset(struct swat3_tex_cache *tc,
                                         const char *mission, const char *path, int colorkey_mode);
const struct swat3_image *swat3_tex_cache_get_swat4_ui(struct swat3_tex_cache *tc,
                                                       const char *pkg,
                                                       const char *obj);
const struct swat4_ukx_mesh *swat3_tex_cache_get_swat4_weapon_ukx(
    struct swat3_tex_cache *tc, const char *weapon_key);
const struct swat4_ukx_mesh *swat3_tex_cache_get_swat4_char_ukx(
    struct swat3_tex_cache *tc, int role, int variant);
const struct swat4_ukx_anim_set *swat3_tex_cache_get_swat4_char_anims(
    struct swat3_tex_cache *tc);
const struct swat4_ukx_mesh *swat3_tex_cache_get_swat4_fp_hand_ukx(struct swat3_tex_cache *tc);
const struct swat4_ukx_anim_set *swat3_tex_cache_get_swat4_fp_hand_anims(struct swat3_tex_cache *tc);
const struct swat3_gsm *swat3_tex_cache_get_swat4_gear_gsm(
    struct swat3_tex_cache *tc, const char *mesh_name);
const struct swat3_gsm *swat3_tex_cache_get_swat4_3p_weapon_gsm(
    struct swat3_tex_cache *tc, const char *weapon_key);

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

void swat3_canvas_draw_poly3d_basis(struct swat3_canvas *c,
                                    const struct swat3_camera_basis *cb,
                                    const struct swat3_vtx3d *verts, int nverts);

enum swat3_decal_blend {

  SWAT3_DECAL_BLEND_ALPHA = 0,
  SWAT3_DECAL_BLEND_ADDITIVE = 1,
  SWAT3_DECAL_BLEND_MULTIPLY = 2,
  SWAT3_DECAL_BLEND_MODULATE2X = 3
};

/* World-space alpha/additive/multiply/mod2x overlay. Tests depth without writing it. */
void swat3_canvas_draw_decal(struct swat3_canvas *c, const struct swat3_camera *cam,
                            const struct swat3_vtx3d verts[4], const struct swat3_image *tex,
                            unsigned opacity, int additive);

/* Diffuse U phase, wrapped to one repeat at a fixed or interpolated simulation tick. */
float swat3_world_flow_phase(const struct swat3_scn *scene, uint64_t tick);
float swat3_world_flow_phase_f(const struct swat3_scn *scene, uint64_t tick, float frac);

/* High-level 3D world & mesh rendering */
void swat3_canvas_draw_scn(struct swat3_canvas *c,
                           const struct swat3_camera *cam,
                           const struct swat3_scn *scn,
                           const struct swat3_submodel_xfm *sub_xfms,
                           size_t nsub_xfms,
                           struct swat3_tex_cache *tc);
/* Insert depth-writing objects between these passes when drawing a live view. */
void swat3_canvas_draw_scn_opaque_ex(struct swat3_canvas *c,
                           const struct swat3_camera *cam,
                           const struct swat3_scn *scn,
                           const struct swat3_submodel_xfm *sub_xfms,
                           size_t nsub_xfms, struct swat3_tex_cache *tc,
                           void (*in_flight_cpu)(void *), void *in_flight_ctx);
void swat3_canvas_draw_scn_opaque(struct swat3_canvas *c,
                           const struct swat3_camera *cam,
                           const struct swat3_scn *scn,
                           const struct swat3_submodel_xfm *sub_xfms,
                           size_t nsub_xfms,
                           struct swat3_tex_cache *tc);
/* Prepare the mirror list on the thread that will draw the scene. */
void swat3_raster_prewarm_mirrors(const struct swat3_scn *scene, uint64_t revision);
void swat3_canvas_draw_scn_mirrors(struct swat3_canvas *c,
                                 const struct swat3_camera *cam,
                                 const struct swat3_scn *scn,
                                 const struct swat3_submodel_xfm *sub_xfms,
                                 size_t nsub_xfms,
                                 struct swat3_tex_cache *tc);
typedef void (*swat3_mirror_extra_fn)(struct swat3_canvas *sub,
                                     const struct swat3_camera_basis *rcb,
                                     void *user);
void swat3_canvas_draw_scn_mirrors_ex(struct swat3_canvas *c,
                                     const struct swat3_camera *cam,
                                     const struct swat3_scn *scn,
                                     const struct swat3_submodel_xfm *sub_xfms,
                                     size_t nsub_xfms,
                                     struct swat3_tex_cache *tc,
                                     swat3_mirror_extra_fn extra_pass,
                                     void *extra_user);
void swat3_canvas_draw_scn_translucent(struct swat3_canvas *c,
                           const struct swat3_camera *cam,
                           const struct swat3_scn *scn,
                           const struct swat3_submodel_xfm *sub_xfms,
                           size_t nsub_xfms,
                           struct swat3_tex_cache *tc);

typedef const char *(*swat3_gsm_tex_resolve_fn)(const char *base_tex,
                                                char *scratch, size_t scratch_sz,
                                                void *user);

struct swat3_gpu_gsm_item {
  const struct swat3_gsm *gsm;
  struct swat3_vec3 foot_pos;
  float yaw_rad, scale_y;
  uint32_t tint_rgba;
  struct swat3_actor_light actor_light;
  const struct swat3_image *mat_tex[64];
  const struct swat3_gsm *pose_gsm;
  const struct swat3_bone_pose *pose;
  uint32_t pose_nbones;
  uint8_t is_corpse_fallback;
  const struct swat3_gsm *attach_item;
  const struct swat3_image *attach_tex[64];
  char attach_grip[16];
  uint8_t attach_preinverted;
};
void swat3_canvas_draw_gsm_world_batch(struct swat3_canvas *c,
                                       const struct swat3_camera_basis *cb,
                                       const struct swat3_gpu_gsm_item *items,
                                       size_t nitems);

void swat3_canvas_draw_gsm_world_skinned(struct swat3_canvas *c,
                                         const struct swat3_camera *cam,
                                         const struct swat3_gsm *gsm,
                                         struct swat3_vec3 foot_pos,
                                         float yaw_rad, float scale_y,
                                         uint32_t tint_rgba,
                                         struct swat3_tex_cache *tc,
                                         swat3_gsm_tex_resolve_fn resolve_tex,
                                         void *resolve_user);

void swat3_canvas_draw_gsm_world_basis(struct swat3_canvas *c,
                                       const struct swat3_camera_basis *cb,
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

/* Tilt around the simulation pelvis, 34 units above the mesh's standing base. */
void swat3_canvas_draw_gsm_world_ragdoll(struct swat3_canvas *c,
                                        const struct swat3_camera *cam,
                                        const struct swat3_gsm *gsm,
                                        struct swat3_vec3 pelvis_pos,
                                        float yaw_rad, float pitch_rad, float roll_rad,
                                        uint32_t tint_rgba,
                                        struct swat3_tex_cache *tc,
                                        swat3_gsm_tex_resolve_fn resolve_tex,
                                        void *resolve_user);

void swat3_canvas_draw_gsm_viewmodel(struct swat3_canvas *c,
                                     const struct swat3_gsm *gsm,
                                     float bob_x, float bob_y,
                                     float recoil, float length, struct swat3_vec3 render_offset,
                                     float muzzle_flash,
                                     struct swat3_tex_cache *tc);
void swat3_canvas_draw_gsm_viewmodel_lit(struct swat3_canvas *c,
                                         const struct swat3_gsm *gsm,
                                         float bob_x, float bob_y,
                                         float recoil, float length,
                                         struct swat3_vec3 render_offset,
                                         float muzzle_flash,
                                         const struct swat3_actor_light *light,
                                         int flashlight_on,
                                         struct swat3_tex_cache *tc);

void swat3_canvas_draw_swat4_viewmodel_lit(struct swat3_canvas *c,
                                           const struct swat3_camera *world_cam,
                                           const struct swat3_gsm *hand_gsm,
                                           const struct swat3_gsm *wpn_gsm,
                                           struct swat3_vec3 muzzle_cam,
                                           float muzzle_flash,
                                           const struct swat3_actor_light *light,
                                           int flashlight_on,
                                           struct swat3_tex_cache *tc);

/* 2D UI & HUD primitives */
void swat3_canvas_fill_rect(struct swat3_canvas *c, int x, int y, int w, int h,
                            uint32_t rgba);
void swat3_canvas_stroke_rect(struct swat3_canvas *c, int x, int y, int w, int h,
                              uint32_t rgba);
void swat3_canvas_blit_scaled(struct swat3_canvas *c,
                              const struct swat3_image *img,
                              int dx, int dy, int dw, int dh, int alpha_blend);
void swat3_raster_parallel_rows(unsigned start, unsigned end,
                                void (*fn)(unsigned y0, unsigned y1, void *ctx), void *ctx);
void swat3_raster_parallel_for(unsigned count,
                               void (*fn)(unsigned, unsigned, void *), void *ctx);

void swat3_canvas_blit_region_scaled(struct swat3_canvas *c,
                              const struct swat3_image *img,
                              unsigned sx, unsigned sy, unsigned sw, unsigned sh,
                              int dx, int dy, int dw, int dh, int alpha_blend);
void swat3_canvas_draw_text(struct swat3_canvas *c, int x, int y, int scale,
                            uint32_t rgba, const char *text);
void swat3_canvas_apply_brightness(struct swat3_canvas *c, int brightness);

/* Lossless PNG writer (pure C11, zero external libraries) */
#include <stdio.h>
/* Writes to an already-open stream; caller owns and closes the stream. */
int swat3_write_png_stream(FILE *fp, const uint32_t *rgba_px,
                           unsigned w, unsigned h);
int swat3_write_png(const char *path, const uint32_t *rgba_px,
                    unsigned w, unsigned h);

#endif
