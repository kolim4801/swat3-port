/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_MAP_FIXTURE_H
#define SWAT3_MAP_FIXTURE_H
#include <stdint.h>

#define SHARED_MAPS "shared/maps/v1/"
#define MAP_MATERIAL(name) SHARED_MAPS name ".bmp"

struct vec3 { float x, y, z; };

struct face {
  const char *material;
  struct vec3 normal;
  struct vec3 corners[4];
  uint32_t color;
  uint32_t cell;
  float span;
};

struct map_fixture {
  float x0, y0, z0, x1, y1, z1;
  const char *front;
  uint32_t color, cell;
};

/* The front faces the aisle from the negative X side. The same six faces
 * provide collision and visibility when written into a mission scene. */
static void fixture_faces(struct face out[6], const struct map_fixture *fixture)
{
  const float x0 = fixture->x0, x1 = fixture->x1;
  const float y0 = fixture->y0, y1 = fixture->y1;
  const float z0 = fixture->z0, z1 = fixture->z1;
  const uint32_t color = fixture->color, cell = fixture->cell;
  out[0] = (struct face){fixture->front, {-1,0,0},
                        {{x0,y0,z0},{x0,y1,z0},{x0,y1,z1},{x0,y0,z1}}, color, cell, 0};
  out[1] = (struct face){MAP_MATERIAL("steel"), {1,0,0},
                        {{x1,y0,z1},{x1,y1,z1},{x1,y1,z0},{x1,y0,z0}}, color, cell, 0};
  out[2] = (struct face){MAP_MATERIAL("steel"), {0,0,-1},
                        {{x1,y0,z0},{x1,y1,z0},{x0,y1,z0},{x0,y0,z0}}, color, cell, 0};
  out[3] = (struct face){MAP_MATERIAL("steel"), {0,0,1},
                        {{x0,y0,z1},{x0,y1,z1},{x1,y1,z1},{x1,y0,z1}}, color, cell, 0};
  out[4] = (struct face){MAP_MATERIAL("steel"), {0,1,0},
                        {{x0,y1,z0},{x1,y1,z0},{x1,y1,z1},{x0,y1,z1}}, color, cell, 0};
  out[5] = (struct face){MAP_MATERIAL("steel"), {0,-1,0},
                        {{x0,y0,z1},{x1,y0,z1},{x1,y0,z0},{x0,y0,z0}}, color, cell, 0};
}
#endif
