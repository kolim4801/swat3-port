/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "render/sky.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef __aarch64__
#include <arm_neon.h>
#endif

enum sky_side { SKY_FRONT, SKY_BACK, SKY_RIGHT, SKY_LEFT, SKY_UP, SKY_DOWN, SKY_SIDES };
enum { SKY_CACHE_CUBES = 4, SKY_NAME_CAP = 96 };

struct sky_cube {
  char name[SKY_NAME_CAP];
  uint64_t used;
  int loaded;
  struct swat3_image faces[SKY_SIDES];
};

struct sky_screen_plane {
  float dx, dy, bias;
};

struct sky_view_portal {
  uint32_t next, next_inbound;
  uint16_t source, destination;
  float distance, left, right, top, bottom;
  struct sky_screen_plane rate, edge[4];
  unsigned span_row; /* One plus the last row evaluated. */
  float span_left, span_right, row_rate;
};

enum sky_cell_backdrop { INHERITED_SKY, CAMERA_SKY, ALTERNATE_SKY };

struct sky_view_cell {
  uint32_t first_portal, first_inbound, first_pixel, pending_next; /* One-based links. */
  uint8_t sky, may_find_alternate;
  float left, right, top, bottom;
};

struct sky_view {
  struct sky_view_portal *portals;
  struct sky_view_cell *cells;
  uint32_t *next_pixel;
  size_t portal_cap, cell_cap, pixel_cap;
  uint32_t portal_count;
};

struct swat3_sky_cache {
  struct sky_view view;
  uint64_t clock;
  struct sky_cube cubes[SKY_CACHE_CUBES];
};

static void clear_cube(struct sky_cube *cube)
{
  for (size_t side = 0; side < SKY_SIDES; side++)
    swat3_fmt_free_image(&cube->faces[side]);
  memset(cube, 0, sizeof *cube);
}

void swat3_sky_cache_free(struct swat3_sky_cache *skies)
{
  if (!skies)
    return;
  for (size_t i = 0; i < SKY_CACHE_CUBES; i++)
    clear_cube(&skies->cubes[i]);
  free(skies->view.portals);
  free(skies->view.cells);
  free(skies->view.next_pixel);
  free(skies);
}

static const struct sky_cube *get_cube(struct swat3_tex_cache *textures, const char *name)
{
  if (!name)
    return NULL;
  while (isspace((unsigned char)*name)) name++;
  size_t len = strlen(name);
  while (len && isspace((unsigned char)name[len - 1])) len--;
  const char *dot = memchr(name, '.', len);
  if (!len || len >= SKY_NAME_CAP || strcspn(name, "/\\:") < len ||
      (dot && !textures->swat4_root[0]))
    return NULL;

  if (!textures->sky_cache) {
    textures->sky_cache = calloc(1, sizeof *textures->sky_cache);
    if (!textures->sky_cache)
      return NULL;
  }
  struct swat3_sky_cache *cache = textures->sky_cache;
  struct sky_cube *oldest = &cache->cubes[0];
  for (size_t i = 0; i < SKY_CACHE_CUBES; i++) {
    struct sky_cube *cube = &cache->cubes[i];
    if (cube->used && strlen(cube->name) == len && !strncasecmp(cube->name, name, len)) {
      cube->used = ++cache->clock;
      return cube->loaded ? cube : NULL;
    }
    if (cube->used < oldest->used)
      oldest = cube;
  }

  clear_cube(oldest);
  int loaded = 1;
  char s4_mapped[80] = "";
  const char *src_name = name;
  size_t src_len = len;
  const char *src_dot = dot;
  if (!src_dot && textures->swat4_root[0]) {
    char low[SKY_NAME_CAP];
    for (size_t i = 0; i < len; i++)
      low[i] = (char)tolower((unsigned char)name[i]);
    low[len] = '\0';
    if (strstr(low, "night") || strstr(low, "dark") ||
        strstr(low, "moon") || strstr(low, "eve"))
      snprintf(s4_mapped, sizeof s4_mapped, "Outdoors_Tex.sil_starsky");
    else if (strstr(low, "dusk") || strstr(low, "sunset"))
      snprintf(s4_mapped, sizeof s4_mapped, "Outdoors_Tex.out_sky_sunsetcity01");
    else
      snprintf(s4_mapped, sizeof s4_mapped, "Sky.sky_cityblue01");
    src_name = s4_mapped;
    src_len = strlen(s4_mapped);
    src_dot = strchr(s4_mapped, '.');
  }
  if (src_dot && src_dot > src_name && (size_t)(src_dot - src_name) + 1u < src_len) {
    char pkg[64], obj[64];
    size_t pl = (size_t)(src_dot - src_name);
    size_t ol = src_len - pl - 1u;
    if (pl >= sizeof pkg || ol >= sizeof obj) {
      loaded = 0;
    } else {
      memcpy(pkg, src_name, pl); pkg[pl] = '\0';
      memcpy(obj, src_dot + 1, ol); obj[ol] = '\0';
      const struct swat3_image *sky_im = swat3_tex_cache_get_swat4_ui(textures, pkg, obj);
      if (!sky_im || !sky_im->px || !sky_im->w || !sky_im->h) {
        loaded = 0;
      } else {
        const char *top_name = (strstr(obj, "starsky") != NULL) ? "sil_starsky_top" : "sky_top01";
        const struct swat3_image *top_im = swat3_tex_cache_get_swat4_ui(textures, pkg, top_name);
        if (!top_im)
          top_im = swat3_tex_cache_get_swat4_ui(textures, "Sky", "sky_top01");
        const int dark_sky = strstr(obj, "dark") != NULL || strstr(obj, "Dark") != NULL ||
                             strstr(obj, "starsky") != NULL;
        for (size_t s = 0; s < SKY_SIDES; s++) {
          const struct swat3_image *src = (s == SKY_UP && top_im && top_im->px) ? top_im
                                        : (s == SKY_DOWN) ? NULL : sky_im;
          if (src) {
            size_t nb = (size_t)src->w * src->h * sizeof(uint32_t);
            uint32_t *copy = malloc(nb);
            if (!copy) { loaded = 0; break; }
            memcpy(copy, src->px, nb);
            if (s == SKY_UP && dark_sky && top_im == src) {
              size_t npx = (size_t)src->w * src->h;
              for (size_t p = 0; p < npx; p++) {
                uint32_t c = copy[p];
                uint32_t r = ((c >> 24) & 0xffu) / 5u;
                uint32_t g = ((c >> 16) & 0xffu) / 4u;
                uint32_t b = ((c >> 8)  & 0xffu) / 3u;
                copy[p] = (r << 24) | (g << 16) | (b << 8) | 0xffu;
              }
            }
            oldest->faces[s] = (struct swat3_image){ src->w, src->h, copy };
          } else {
            uint32_t *solid = malloc(4u * sizeof(uint32_t));
            if (!solid) { loaded = 0; break; }
            uint32_t col = dark_sky ? 0x0e1218ffu : 0x262e38ffu;
            solid[0] = solid[1] = solid[2] = solid[3] = col;
            oldest->faces[s] = (struct swat3_image){ 2u, 2u, solid };
          }
        }
        if (!loaded)
          clear_cube(oldest);
      }
    }
  } else {
    static const char *const labels[SKY_SIDES] = {"fr", "bk", "rt", "lf", "up", "dn"};
    const char *separator = name[len - 1] == '_' ? "" : "_";
    for (size_t i = 0; i < SKY_SIDES; i++) {
      char path[128];
      const int count = snprintf(path, sizeof path, "mission/textures/skybox/%.*s%s%s",
                                 (int)len, name, separator, labels[i]);
      uint8_t *raw = NULL;
      size_t bytes = 0;
      loaded = textures->vfs && count > 0 && (size_t)count < sizeof path &&
        !swat3_vfs_slurp_world_texture(textures->vfs, textures->active_map, path, &raw, &bytes) &&
        !swat3_fmt_load_image(raw, bytes, 0, &oldest->faces[i]);
      free(raw);
      if (!loaded) {
        clear_cube(oldest);
        break;
      }
    }
  }
  memcpy(oldest->name, name, len);
  oldest->used = ++cache->clock;
  oldest->loaded = loaded;
  return loaded ? oldest : NULL;
}

static unsigned cube_coordinate(float value, unsigned size)
{
  if (!(value > 0.f)) return 0;
  if (value >= 1.f) return size - 1;
  const unsigned texel = (unsigned)(value * (float)size);
  return texel < size ? texel : size - 1;
}

static uint32_t cube_pixel(const struct sky_cube *cube, float x, float y, float z)
{
  const float ax = fabsf(x), ay = fabsf(y), az = fabsf(z);
  enum sky_side side;
  float horizontal, vertical, extent;
  /* The legacy art is horizontally mirrored on its four side faces
   * relative to the camera basis. Its top and bottom faces flip V. */
  if (ax >= ay && ax >= az) {
    side = x >= 0 ? SKY_FRONT : SKY_BACK;
    horizontal = x >= 0 ? z : -z;
    vertical = -y;
    extent = ax;
  } else if (az >= ay) {
    side = z >= 0 ? SKY_LEFT : SKY_RIGHT;
    horizontal = z >= 0 ? -x : x;
    vertical = -y;
    extent = az;
  } else {
    side = y >= 0 ? SKY_UP : SKY_DOWN;
    horizontal = -z;
    vertical = y >= 0 ? -x : x;
    extent = ay;
  }
  const struct swat3_image *face = &cube->faces[side];
  const float scale = .5f / extent;
  const unsigned u = cube_coordinate(.5f + horizontal * scale, face->w);
  const unsigned v = cube_coordinate(.5f + vertical * scale, face->h);
  return face->px[(size_t)v * face->w + u] | 255u;
}

static float sky_dot(struct swat3_vec3 a, struct swat3_vec3 b)
{
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

static struct swat3_vec3 sky_cross(struct swat3_vec3 a, struct swat3_vec3 b)
{
  return (struct swat3_vec3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

/* The unnormalized camera ray is affine in screen coordinates. Evaluate
 * its dot product in screen space so neighboring pixels reuse row spans. */
static struct sky_screen_plane sky_screen_plane(const struct swat3_camera_basis *camera,
                                                  struct swat3_vec3 normal)
{
  const float x = sky_dot(camera->right, normal) / camera->focal_x;
  const float y = -sky_dot(camera->up, normal) / camera->focal_y;
  return (struct sky_screen_plane){x, y, sky_dot(camera->fwd, normal)
                                     - x * camera->half_w - y * camera->half_h};
}

static int project_aperture(struct sky_view_portal *view, const struct swat3_scn_portal *portal,
                             const struct swat3_camera_basis *camera)
{
  struct swat3_vec3 offsets[4], center = {0};
  float left = INFINITY, right = -INFINITY, top = INFINITY, bottom = -INFINITY;
  unsigned front = 0;
  for (size_t i = 0; i < 4; i++) {
    const struct swat3_vec3 p = portal->aperture[i];
    const struct swat3_vec3 v = {p.x - camera->pos.x, p.y - camera->pos.y, p.z - camera->pos.z};
    offsets[i] = v;
    center.x += v.x; center.y += v.y; center.z += v.z;
    const float z = sky_dot(camera->fwd, v);
    if (z <= .01f)
      continue;
    front++;
    const float x = camera->half_w + camera->focal_x * sky_dot(camera->right, v) / z;
    const float y = camera->half_h - camera->focal_y * sky_dot(camera->up, v) / z;
    left = fminf(left, x); right = fmaxf(right, x);
    top = fminf(top, y); bottom = fmaxf(bottom, y);
  }
  if (!front || (front == 4 && (right < .5f || bottom < .5f ||
                                 left > 2.f * camera->half_w - .5f ||
                                 top > 2.f * camera->half_h - .5f)))
    return 0;
  const float distance = sky_dot(portal->normal, offsets[0]);
  if (fabsf(distance) < .001f)
    return 0;
  *view = (struct sky_view_portal){.distance = distance, .rate = sky_screen_plane(camera, portal->normal),
    .left = front == 4 ? left : -INFINITY, .right = front == 4 ? right : INFINITY,
    .top = front == 4 ? top : -INFINITY, .bottom = front == 4 ? bottom : INFINITY};
  for (size_t i = 0; i < 4; i++) {
    struct swat3_vec3 edge = sky_cross(offsets[i], offsets[(i + 1) % 4]);
    if (sky_dot(edge, center) < 0.f)
      edge = (struct swat3_vec3){-edge.x, -edge.y, -edge.z};
    view->edge[i] = sky_screen_plane(camera, edge);
  }
  return 1;
}

/* Ignore sightlines which cannot reach a different backdrop. Crossing an
 * unnamed room can still carry an already-selected alternate onward. */
static void mark_sky_routes(struct sky_view *view, const struct swat3_scn *scene,
                             const struct sky_cube *cube)
{
  uint32_t pending = 0;
  for (uint32_t i = 0; i < scene->ncompiled_cells; i++) {
    const char *name = scene->compiled_cell_skies[i];
    if (!name)
      continue;
    struct sky_view_cell *cell = &view->cells[i];
    cell->sky = cube && !strcasecmp(name, cube->name) ? CAMERA_SKY : ALTERNATE_SKY;
    if (cell->sky == ALTERNATE_SKY) {
      cell->may_find_alternate = 1;
      cell->pending_next = pending;
      pending = i + 1;
    }
  }
  while (pending) {
    const struct sky_view_cell *cell = &view->cells[pending - 1];
    pending = cell->pending_next;
    for (uint32_t link = cell->first_inbound; link;) {
      const struct sky_view_portal *portal = &view->portals[link - 1];
      link = portal->next_inbound;
      struct sky_view_cell *source = &view->cells[portal->source];
      if (!source->may_find_alternate) {
        source->may_find_alternate = 1;
        source->pending_next = pending;
        pending = portal->source + 1;
      }
    }
  }
}

static int prepare_sky_view(struct sky_view *view, const struct swat3_scn *scene,
                             const struct swat3_canvas *canvas,
                             const struct swat3_camera_basis *camera,
                             const struct sky_cube *cube)
{
  if (!scene->compiled_cell_skies || !canvas->skybox_cell ||
      canvas->skybox_cell > scene->ncompiled_cells)
    return 0;
  if (view->portal_cap < scene->ncompiled_portals) {
    struct sky_view_portal *portals = realloc(view->portals, scene->ncompiled_portals * sizeof *portals);
    if (!portals)
      return 0;
    view->portals = portals;
    view->portal_cap = scene->ncompiled_portals;
  }
  if (view->cell_cap < scene->ncompiled_cells) {
    struct sky_view_cell *cells = realloc(view->cells, scene->ncompiled_cells * sizeof *cells);
    if (!cells)
      return 0;
    view->cells = cells;
    view->cell_cap = scene->ncompiled_cells;
  }
  memset(view->cells, 0, scene->ncompiled_cells * sizeof *view->cells);
  view->portal_count = 0;
  for (size_t i = 0; i < scene->ncompiled_portals; i++) {
    const struct swat3_scn_portal *portal = &scene->compiled_portals[i];
    struct sky_view_portal *projected = &view->portals[view->portal_count];
    if (!portal->has_aperture || portal->cell_a >= portal->cell_b ||
        portal->cell_b >= scene->ncompiled_cells ||
        !project_aperture(projected, portal, camera))
      continue;
    /* The compiled normal points from the portal into cell A. The eye
     * is on a fixed side, so a forward ray can only cross one way. */
    const int from_a = projected->distance < 0.f;
    projected->source = from_a ? portal->cell_a : portal->cell_b;
    projected->destination = from_a ? portal->cell_b : portal->cell_a;
    struct sky_view_cell *start = &view->cells[projected->source];
    struct sky_view_cell *end = &view->cells[projected->destination];
    projected->next_inbound = end->first_inbound;
    projected->next = start->first_portal;
    if (start->first_portal) {
      start->left = fminf(start->left, projected->left);
      start->right = fmaxf(start->right, projected->right);
      start->top = fminf(start->top, projected->top);
      start->bottom = fmaxf(start->bottom, projected->bottom);
    } else {
      start->left = projected->left;
      start->right = projected->right;
      start->top = projected->top;
      start->bottom = projected->bottom;
    }
    start->first_portal = ++view->portal_count;
    end->first_inbound = view->portal_count;
  }
  if (!view->cells[canvas->skybox_cell - 1].first_portal)
    return 0;
  mark_sky_routes(view, scene, cube);
  if (!view->cells[canvas->skybox_cell - 1].may_find_alternate)
    return 0;
  if (canvas->w == 0 || canvas->h == 0 ||
      (size_t)canvas->w > SIZE_MAX / sizeof(*view->next_pixel) / (size_t)canvas->h)
    return 0;
  const size_t count = (size_t)canvas->w * canvas->h;
  if (view->pixel_cap < count) {
    uint32_t *pixels = realloc(view->next_pixel, count * sizeof *pixels);
    if (!pixels)
      return 0;
    view->next_pixel = pixels;
    view->pixel_cap = count;
  }
  return 1;
}

static void sky_portal_row_span(struct sky_view_portal *portal, unsigned row)
{
  const float y = row + .5f;
  portal->span_row = row + 1;
  portal->span_left = portal->left;
  portal->span_right = portal->right;
  portal->row_rate = portal->rate.bias + portal->rate.dy * y;
  for (size_t edge = 0; edge < 4; edge++) {
    const struct sky_screen_plane p = portal->edge[edge];
    const float row_bias = p.bias + p.dy * y;
    if (p.dx > 0.f)
      portal->span_left = fmaxf(portal->span_left, -row_bias / p.dx);
    else if (p.dx < 0.f)
      portal->span_right = fminf(portal->span_right, -row_bias / p.dx);
    else if (row_bias < 0.f)
      portal->span_left = INFINITY;
  }
}

/* Follow connected apertures in distance order along this uncovered ray.
 * Unnamed rooms carry the last observed backdrop through to the next cell. */
static unsigned trace_sky_cell(struct sky_view *view, unsigned cell, unsigned column, unsigned row)
{
  const float x = column + .5f, y = row + .5f;
  unsigned chosen = 0;
  float crossed = 0.f;
  for (uint32_t step = 0; step < view->portal_count; step++) {
    const struct sky_view_cell *source = &view->cells[cell];
    if ((!chosen && !source->may_find_alternate) ||
        x < source->left || x > source->right || y < source->top || y > source->bottom)
      break;
    float nearest = INFINITY;
    unsigned next_room = cell;
    for (uint32_t link = source->first_portal; link;) {
      struct sky_view_portal *p = &view->portals[link - 1];
      link = p->next;
      if (x < p->left || x > p->right || y < p->top || y > p->bottom)
        continue;
      if (p->span_row != row + 1)
        sky_portal_row_span(p, row);
      if (x < p->span_left || x > p->span_right)
        continue;
      const float rate = p->row_rate + p->rate.dx * x;
      if (fabsf(rate) < 1e-8f)
        continue;
      const float t = p->distance / rate;
      if (!(t > crossed + .001f && t < nearest))
        continue;
      nearest = t;
      next_room = p->destination;
    }
    if (next_room == cell)
      break;
    cell = next_room;
    crossed = nearest;
    const uint8_t sky = view->cells[cell].sky;
    if (sky != INHERITED_SKY)
      chosen = sky == ALTERNATE_SKY ? cell + 1 : 0;
  }
  return chosen;
}

/* Draw a room's pixels together so a custom map with many different skies
 * does not repeatedly evict and reload textures as individual pixels change. */
static void paint_portal_skies(struct sky_view *view, struct swat3_canvas *canvas,
                                const struct swat3_camera_basis *camera,
                                const struct swat3_scn *scene, struct swat3_tex_cache *textures)
{
  for (uint32_t cell = 0; cell < scene->ncompiled_cells; cell++) {
    uint32_t link = view->cells[cell].first_pixel;
    if (!link)
      continue;
    const struct sky_cube *cube = get_cube(textures, scene->compiled_cell_skies[cell]);
    if (!cube)
      continue;
    while (link) {
      const uint32_t pixel = link - 1;
      const float x = (pixel % canvas->w + .5f - camera->half_w) / camera->focal_x;
      const float y = (camera->half_h - (pixel / canvas->w + .5f)) / camera->focal_y;
      canvas->fb[pixel] = cube_pixel(cube, camera->fwd.x + camera->right.x * x + camera->up.x * y,
          camera->fwd.y + camera->right.y * x + camera->up.y * y,
          camera->fwd.z + camera->right.z * x + camera->up.z * y);
      link = view->next_pixel[pixel];
    }
  }
}

int swat3_sky_get_faces(struct swat3_tex_cache *textures,
                        const struct swat3_scn *scene, const char *skybox_name,
                        const struct swat3_image *out_faces[6])
{
  if (!out_faces)
    return 0;
  for (size_t s = 0; s < SKY_SIDES; s++)
    out_faces[s] = NULL;
  if (!textures || !scene || (!textures->vfs && !textures->swat4_root[0]) ||
      !textures->active_map[0])
    return 0;

  const char *const names[] = {skybox_name, scene->skybox_name, scene->default_skybox_name};
  const struct sky_cube *cube = NULL;
  for (size_t i = 0; i < sizeof names / sizeof names[0] && !cube; i++)
    cube = get_cube(textures, names[i]);
  if (!cube)
    return 0;

  for (size_t s = 0; s < SKY_SIDES; s++)
    out_faces[s] = &cube->faces[s];
  return 1;
}

void swat3_canvas_draw_sky(struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                           const struct swat3_scn *scene, struct swat3_tex_cache *textures)
{
  const char *const names[] = {canvas->skybox_name, scene->skybox_name, scene->default_skybox_name};
  if (!textures || (!textures->vfs && !textures->swat4_root[0]) ||
      !textures->active_map[0] || (!names[0] && !names[1] && !names[2]))
    return;
  const size_t count = (size_t)canvas->w * canvas->h;
#ifdef __aarch64__
  /* A NaN must not cause an early return: the scalar scan below defines it. */
  float32x4_t min_z = vdupq_n_f32(INFINITY);
  size_t i = 0;
  for (; i + 4 <= count; i += 4)
    min_z = vminq_f32(min_z, vld1q_f32(canvas->zb + i));
  float minimum = vminvq_f32(min_z);
  for (; i < count; i++) {
    if (!(canvas->zb[i] > 0.f)) { minimum = 0.f; break; }
  }
  if (minimum > 0.f)
    return;
#endif
  size_t first = 0;

  while (first < count && canvas->zb[first] != 0.f) first++;
  if (first == count)
    return;

  const struct sky_cube *cube = NULL;
  for (size_t i = 0; i < sizeof names / sizeof names[0] && !cube; i++)
    cube = get_cube(textures, names[i]);
  struct sky_view *view = textures->sky_cache ? &textures->sky_cache->view : NULL;
  if (view && !prepare_sky_view(view, scene, canvas, camera, cube))
    view = NULL;
  if (!cube && !view)
    return;

  const float inv_x = 1.f / camera->focal_x, inv_y = 1.f / camera->focal_y;
  const struct swat3_vec3 xstep = {camera->right.x * inv_x, camera->right.y * inv_x,
                                   camera->right.z * inv_x};
  const unsigned first_y = (unsigned)(first / canvas->w);
  for (unsigned y = first_y; y < canvas->h; y++) {
    const unsigned start = y == first_y ? (unsigned)(first % canvas->w) : 0;
    const float top = (camera->half_h - (y + .5f)) * inv_y;
    const float left = start + .5f - camera->half_w;
    float dx = camera->fwd.x + camera->up.x * top + xstep.x * left;
    float dy = camera->fwd.y + camera->up.y * top + xstep.y * left;
    float dz = camera->fwd.z + camera->up.z * top + xstep.z * left;
    size_t pixel = (size_t)y * canvas->w + start;
    for (unsigned x = start; x < canvas->w; x++, pixel++) {
      if (canvas->zb[pixel] == 0.f) {
        if (cube)
          canvas->fb[pixel] = cube_pixel(cube, dx, dy, dz);
        if (view) {
          const unsigned room = trace_sky_cell(view, canvas->skybox_cell - 1, x, y);
          if (room) {
            view->next_pixel[pixel] = view->cells[room - 1].first_pixel;
            view->cells[room - 1].first_pixel = (uint32_t)pixel + 1;
          }
        }
      }
      dx += xstep.x; dy += xstep.y; dz += xstep.z;
    }
  }
  if (view)
    paint_portal_skies(view, canvas, camera, scene, textures);
}
