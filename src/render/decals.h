/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_RENDER_DECALS_H
#define SWAT3_RENDER_DECALS_H

#include <stdint.h>

#include "render/raster3d.h"

struct swat3_decal_material {
  const struct swat3_image *image;
  float width, height;
  unsigned opacity;
  int additive; /* enum swat3_decal_blend: 0=alpha, 1=additive, 2=multiply */
};

int swat3_decal_material(struct swat3_tex_cache *cache, const char *map, uint64_t revision,
                         const char *id, struct swat3_decal_material *out);
int swat3_decal_sprite_frame(struct swat3_tex_cache *cache, const char *map, uint64_t revision,
                             const char *id, double age_seconds,
                             struct swat3_decal_material *out);
struct swat3_scene_sprite_state;
/* Optional states have one entry per entity in the specified scene. */
size_t swat3_canvas_draw_scene_sprites(struct swat3_canvas *canvas,
                                       const struct swat3_camera *camera,
                                       const struct swat3_scn *scene, const char *map,
                                       uint64_t revision, uint64_t tick,
                                       const struct swat3_scene_sprite_state *states,
                                       struct swat3_tex_cache *cache);
void swat3_decal_materials_free(struct swat3_decal_materials *materials);

#endif
