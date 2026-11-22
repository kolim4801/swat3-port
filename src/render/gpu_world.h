/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_GPU_WORLD_H
#define SWAT3_GPU_WORLD_H

#include "render/raster3d.h"

struct swat3_gpu_world;
/* One renderer per process, owned and used on the presentation thread. */
struct swat3_gpu_world *swat3_gpu_world_create(unsigned width, unsigned height);
void swat3_gpu_world_destroy(struct swat3_gpu_world *world);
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
/* Render the static geometry into the existing color and inverse-depth canvas.
 * The caller changes revision after each successful scene replacement. */
int swat3_gpu_world_draw(struct swat3_gpu_world *world, uint64_t revision,
                         struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                         const struct swat3_scn *scene, struct swat3_tex_cache *textures);

/* On a fresh render, run the CPU-only opaque pass before GPU readback.
 * The static world wins equal-depth ties when the results are combined.
 * Cached frames leave the CPU pass to the caller. On GPU failure the
 * caller restores its backdrop if the CPU pass ran. */
int swat3_gpu_world_draw_interleaved(struct swat3_gpu_world *world, uint64_t revision,
                                    struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                                    const struct swat3_scn *scene, struct swat3_tex_cache *textures,
                                    void (*cpu_pass)(void *), void *cpu_data);

#endif
