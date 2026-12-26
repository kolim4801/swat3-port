/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_SKY_H
#define SWAT3_SKY_H

#include "render/raster3d.h"

void swat3_sky_cache_free(struct swat3_sky_cache *skies);
int swat3_sky_get_faces(struct swat3_tex_cache *textures,
                        const struct swat3_scn *scene, const char *skybox_name,
                        const struct swat3_image *out_faces[6]);
void swat3_canvas_draw_sky(struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                           const struct swat3_scn *scene, struct swat3_tex_cache *textures);

#endif
