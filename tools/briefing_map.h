/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_BRIEFING_MAP_H
#define SWAT3_BRIEFING_MAP_H

#include <float.h>

enum { BRIEF_EDGE = 128 };
struct briefing_map {
  uint32_t pixels[BRIEF_EDGE][BRIEF_EDGE];
  float cx, cz, center_row, scale;
};

static int map_x(const struct briefing_map *m, float x)
{
  return (int)(64.5f + (x - m->cx) * m->scale);
}

static int map_z(const struct briefing_map *m, float z)
{
  return (int)(m->center_row + (z - m->cz) * m->scale);
}

static void map_rect(struct briefing_map *m, int x0, int z0, int x1, int z1,
                      uint32_t color)
{
  for (int z = z0; z <= z1; z++)
    for (int x = x0; x <= x1; x++)
      if (x >= 0 && x < BRIEF_EDGE && z >= 0 && z < BRIEF_EDGE)
        m->pixels[z][x] = color;
}

static void map_face(struct briefing_map *m, const struct face *face, int border,
                      uint32_t color)
{
  int x0 = BRIEF_EDGE, z0 = BRIEF_EDGE, x1 = 0, z1 = 0;
  for (unsigned k = 0; k < 4; k++) {
    int x = map_x(m, face->corners[k].x), z = map_z(m, face->corners[k].z);
    if (x < x0) x0 = x;
    if (x > x1) x1 = x;
    if (z < z0) z0 = z;
    if (z > z1) z1 = z;
  }
  map_rect(m, x0 - border, z0 - border, x1 + border, z1 + border, color);
}

static const char *map_property(const struct entity *ent, const char *key)
{
  for (size_t i = 0; i < COUNT(ent->properties) && ent->properties[i].key; i++)
    if (!strcmp(ent->properties[i].key, key))
      return ent->properties[i].value;
  return NULL;
}

static void map_exit(struct briefing_map *m, const struct scene_layout *layout,
                      float low, float high)
{
  const char *exit = NULL;
  for (size_t i = 0; i < layout->nentities && !exit; i++) {
    const struct entity *ent = &layout->entities[i];
    const char *kind = map_property(ent, "classname");
    if (kind && !strcmp(kind, "worldspawn"))
      exit = map_property(ent, "MissionExitCell");
  }
  if (!exit) return;
  for (size_t i = 0; i < layout->nentities; i++) {
    const struct entity *ent = &layout->entities[i];
    const char *kind = map_property(ent, "classname");
    const char *name = map_property(ent, "targetname");
    if (!kind || strcmp(kind, "cell") || !name || strcmp(name, exit))
      continue;
    const char *origin = map_property(ent, "origin");
    float x, y, z;
    if (!origin || sscanf(origin, "%f %f %f", &x, &y, &z) != 3 || y < low || y > high)
      return;
    int px = map_x(m, x), pz = map_z(m, z);
    map_rect(m, px - 3, pz - 3, px + 3, pz + 3, 0x85bdf9);
    map_rect(m, px - 2, pz - 2, px + 2, pz + 2, 0x13262f);
    return;
  }
}

static void map_entry(struct briefing_map *m, const struct entity *ent,
                      float low, float high)
{
  float x, y, z;
  const char *kind = map_property(ent, "classname");
  const char *origin = map_property(ent, "origin");
  const char *angle = map_property(ent, "angle");
  if (!kind || strcmp(kind, "swt_start") || !origin || sscanf(origin, "%f %f %f", &x, &y, &z) != 3)
    return;
  if (y < low || y > high) return;
  int px = map_x(m, x), pz = map_z(m, z);
  const uint32_t marker = 0x8ad5ae;
  map_rect(m, px - 2, pz - 2, px + 2, pz + 2, marker);
  if (angle && !strcmp(angle, "90"))
    map_rect(m, px, pz + 3, px, pz + 6, marker);
  else if (angle && !strcmp(angle, "180"))
    map_rect(m, px - 6, pz, px - 3, pz, marker);
  else if (angle && !strcmp(angle, "270"))
    map_rect(m, px, pz - 6, px, pz - 3, marker);
  else
    map_rect(m, px + 3, pz, px + 6, pz, marker);
}

static void draw_deck(struct briefing_map *m, const struct scene_layout *layout,
                      float level, float low, float high)
{
  for (size_t i = 0; i < layout->nworld; i++) {
    const struct face *f = &layout->world[i];
    const float y = f->corners[0].y;
    if (f->normal.y > .5f && y >= low && y <= high)
      map_face(m, f, 0, 0x244351u + (f->cell % 4) * 0x030302u);
  }
  for (size_t i = 0; i < layout->nworld; i++) {
    const struct face *f = &layout->world[i];
    if (f->normal.y != 0 || f->corners[0].y > level)
      continue;
    for (unsigned k = 1; k < 4; k++) {
      if (f->corners[k].y > level) {
        map_face(m, f, 1, 0x8cabb3);
        break;
      }
    }
  }
  for (size_t i = 0; i < layout->nfixtures; i++) {
    const struct map_fixture *box = &layout->fixtures[i];
    if (box->y0 >= low && box->y0 <= high)
      map_rect(m, map_x(m, box->x0), map_z(m, box->z0),
               map_x(m, box->x1), map_z(m, box->z1), 0x13262f);
  }
  for (size_t i = 0; i < layout->ndoors; i++) {
    const struct face *door = &layout->doors[i];
    if (door->corners[0].y >= low && door->corners[0].y <= high)
      map_face(m, door, 1, 0xe6ac66);
  }
  for (size_t i = 0; i < layout->nentities; i++)
    map_entry(m, &layout->entities[i], low, high);
  map_exit(m, layout, low, high);
}

static int make_briefing_map(const char *path, const struct scene_layout *layout)
{
  struct briefing_map m;
  float x0 = 1e20f, z0 = 1e20f, x1 = -1e20f, z1 = -1e20f;
  for (size_t i = 0; i < layout->nworld; i++) {
    for (unsigned k = 0; k < 4; k++) {
      struct vec3 p = layout->world[i].corners[k];
      if (p.x < x0) x0 = p.x;
      if (p.x > x1) x1 = p.x;
      if (p.z < z0) z0 = p.z;
      if (p.z > z1) z1 = p.z;
    }
  }
  float span = x1 - x0 > z1 - z0 ? x1 - x0 : z1 - z0;
  if (span <= 0)
    return -1;
  m.cx = (x0 + x1) * .5f;
  m.cz = (z0 + z1) * .5f;
  m.center_row = 64.5f;
  m.scale = 106.f / span;
  for (int z = 0; z < BRIEF_EDGE; z++)
    for (int x = 0; x < BRIEF_EDGE; x++)
      m.pixels[z][x] = (x % 8 == 0 && z % 8 == 0) ? 0x284758 : 0x112831;

  if (layout->upper_deck_y > 0) {
    const float middle = layout->upper_deck_y * .5f;
    if ((z1 - z0) * m.scale > 48)
      m.scale = 48.f / (z1 - z0);
    m.center_row = 31.5f;
    draw_deck(&m, layout, 0, -FLT_MAX, middle);
    m.center_row = 96.5f;
    draw_deck(&m, layout, layout->upper_deck_y, middle, FLT_MAX);
    map_rect(&m, 11, BRIEF_EDGE / 2, BRIEF_EDGE - 12, BRIEF_EDGE / 2, 0x4b6472);
  } else {
    draw_deck(&m, layout, 0, -FLT_MAX, FLT_MAX);
  }

  struct writer bmp = {0};
  bytes(&bmp, "BM", 2);
  u32(&bmp, 54 + BRIEF_EDGE * BRIEF_EDGE * 3);
  u32(&bmp, 0);
  u32(&bmp, 54);
  u32(&bmp, 40);
  u32(&bmp, BRIEF_EDGE);
  u32(&bmp, BRIEF_EDGE);
  u16(&bmp, 1);
  u16(&bmp, 24);
  zeroes(&bmp, 24);
  for (int z = BRIEF_EDGE - 1; z >= 0; z--) {
    for (int x = 0; x < BRIEF_EDGE; x++) {
      const uint32_t rgb = m.pixels[z][x];
      const uint8_t pixel[] = {(uint8_t)rgb, (uint8_t)(rgb >> 8), (uint8_t)(rgb >> 16)};
      bytes(&bmp, pixel, sizeof pixel);
    }
  }
  return write_file(path, &bmp);
}

#endif
