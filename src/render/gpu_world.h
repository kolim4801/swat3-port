/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_GPU_WORLD_H
#define SWAT3_GPU_WORLD_H

#include <stdint.h>

#include "render/raster3d.h"

struct swat3_gpu_world;
void swat3_gpu_world_prewarm(struct swat3_gpu_world *g, uint64_t revision,
                             const struct swat3_scn *scene, struct swat3_tex_cache *textures);
void swat3_gpu_world_prewarm_textures(struct swat3_gpu_world *g,
                                      const struct swat3_image *const *images, size_t count);

#define SWAT3_FOREGROUND_OWNER (UINT32_MAX - 1u)

/* Shared by CPU brush drawing and ES3 brush uniform setup. */
struct brush_rotation {
  struct swat3_vec3 hinge, offset, axis, pitch_axis;
  float cosine, sine, pitch_cosine, pitch_sine;
  int active, has_axis, has_pitch, has_offset;
};

struct brush_rotation swat3_brush_rotation(const struct swat3_submodel_xfm *xfm);

struct swat3_gpu_mesh_vtx {
  float x, y, z;
  float u, v;
  float r, g, b, a;
};

enum swat3_gpu_blend {
  SWAT3_GPU_BLEND_OPAQUE = -1,
  SWAT3_GPU_BLEND_ALPHA = 0,
  SWAT3_GPU_BLEND_ADDITIVE = 1,
  SWAT3_GPU_BLEND_MULTIPLY = 2,
  SWAT3_GPU_BLEND_MODULATE2X = 3
};

void swat3_gpu_world_begin_dynamic(struct swat3_gpu_world *world);
void swat3_gpu_world_clear_mirrors(struct swat3_gpu_world *world);
int swat3_gpu_world_queue_mirror(struct swat3_gpu_world *world,
                                 const struct swat3_camera_basis *reflected,
                                 const struct swat3_vec3 *verts, int nverts, float alpha);
/* Vertex data is copied. Any texture must remain valid through flush. */
int swat3_gpu_world_queue_tris(struct swat3_gpu_world *world,
                              const struct swat3_gpu_mesh_vtx *verts, size_t nverts,
                              const struct swat3_image *tex, int blend_mode,
                              int depth_write, int is_viewmodel);
int swat3_gpu_world_flush_dynamic(struct swat3_gpu_world *world, struct swat3_canvas *canvas,
                                  const struct swat3_camera_basis *camera);
/* Triangles in successful flushes since the last begin. */
uint64_t swat3_gpu_world_dynamic_tri_count(const struct swat3_gpu_world *world);
/* One renderer per process, owned and used on the presentation thread. */
struct swat3_gpu_world *swat3_gpu_world_create(unsigned width, unsigned height);
void swat3_gpu_world_destroy(struct swat3_gpu_world *world);
int swat3_gpu_world_can_present_direct(const struct swat3_gpu_world *world);
int swat3_gpu_world_is_direct_active(const struct swat3_gpu_world *world);
unsigned swat3_gpu_world_color_texture(const struct swat3_gpu_world *world);
void swat3_gpu_world_set_skip_readback(struct swat3_gpu_world *world, int skip);
void swat3_gpu_world_set_clear_color(struct swat3_gpu_world *world, float r, float g, float b);
void swat3_gpu_world_set_sky_faces(struct swat3_gpu_world *world,
                                  const struct swat3_image *const faces[6]);
/* Copies the active transforms. Missing entries use the authored position. */
void swat3_gpu_world_set_submodels(struct swat3_gpu_world *world,
                                  const struct swat3_submodel_xfm *sub_xfms, size_t nsub_xfms);
int swat3_gpu_world_has_submodels(const struct swat3_gpu_world *world);
int swat3_gpu_world_cell_visible(const struct swat3_gpu_world *world, uint32_t cell_id);
/* Number of completed GPU renders, excluding cached composites. */
uint64_t swat3_gpu_world_render_count(const struct swat3_gpu_world *world);
/* Offscreen timing is opt-in. Cached composites are excluded from the averages.
 * The direct and packed readback averages each use only frames on that path. */
struct swat3_gpu_world_timings {
  uint64_t frames, packed_frames;
  double submit_ms, color_wait_ms, depth_read_ms, packed_wait_ms;
};
void swat3_gpu_world_enable_profiling(struct swat3_gpu_world *world);
struct swat3_gpu_world_timings swat3_gpu_world_get_timings(const struct swat3_gpu_world *world);
/* Render depth-writing scene geometry into the existing color and inverse-depth canvas.
 * The caller changes revision after each successful scene replacement. */
int swat3_gpu_world_draw(struct swat3_gpu_world *world, uint64_t revision,
                         struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                         const struct swat3_scn *scene, struct swat3_tex_cache *textures);

int swat3_gpu_world_render_subview(struct swat3_gpu_world *world, uint64_t revision,
                                   struct swat3_canvas *sub, const struct swat3_camera_basis *camera,
                                   const struct swat3_scn *scene, struct swat3_tex_cache *textures);

/* On a fresh render, run the CPU-only opaque pass after drawing the world.
 * The static world wins equal-depth ties when the results are combined.
 * Cached frames leave the CPU pass to the caller. On GPU failure the
 * caller restores its backdrop if the CPU pass ran. Direct presentation
 * renders every call into the shared color texture using the canvas dimensions
 * and scene timing. */
int swat3_gpu_world_draw_interleaved(struct swat3_gpu_world *world, uint64_t revision,
                                    struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                                    const struct swat3_scn *scene, struct swat3_tex_cache *textures,
                                    void (*cpu_pass)(void *), void *cpu_data);

#endif
