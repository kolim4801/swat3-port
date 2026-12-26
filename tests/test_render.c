/* SPDX-License-Identifier: GPL-3.0-or-later */
/* L0-3 gate (MASTER-PLAN §8): check the native accelerated presenter
 * and the software rasterizer at 640x480, 641x481, and 800x600.
 * Part 1 needs no SDL video. Part 2 uses Cocoa Metal on macOS and
 * offscreen EGL GLES2 on Linux. */
#include <SDL2/SDL.h>
#include <math.h>
#include <stddef.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "render/render.h"
#include "render/raster3d.h"
#include "core/lsan.h"

#define CHECK(cond) do { if (!(cond)) { \
  fprintf(stderr, "FAIL %s:%d [%s]: %s\n", __FILE__, __LINE__, g_ctx, #cond); \
  return 1; } } while (0)

static const char *g_ctx = "init";

static const struct {
  unsigned w, h;
} k_res[] = {{640, 480}, {641, 481}, {800, 600}};

static const struct {
  enum swat3_render_path path;
  const char *name;
} k_paths[] = {
#if defined(__APPLE__)
  {SWAT3_RENDER_AUTO, "metal"},
  {SWAT3_RENDER_SOFT, "soft"},
#else
  {SWAT3_RENDER_GLES2, "gles2"},
  {SWAT3_RENDER_SOFT, "soft"},
  {SWAT3_RENDER_AUTO, "gles2"},
#endif
};

enum { PRESENT_CASES = SDL_arraysize(k_res) * SDL_arraysize(k_paths) };

/* 75%-amplitude bar order (spec: classic 8-bar, black last, clear border is
 * 26,26,30 so black stays distinguishable). */
static const unsigned char k_bars[8][3] = {
  { 191, 191, 191 }, { 191, 191, 0 }, { 0, 191, 191 }, { 0, 191, 0 },
  { 191, 0, 191 },   { 191, 0, 0 },   { 0, 0, 191 },   { 0, 0, 0 },
};

static int probe_is(const uint32_t *fb, unsigned w, unsigned x, unsigned y,
                    unsigned r, unsigned g, unsigned b)
{
  uint32_t p = fb[(size_t)y * w + x];
  return (p >> 24) == r && ((p >> 16) & 0xff) == (uint32_t)g &&
         ((p >> 8) & 0xff) == (uint32_t)b && (p & 0xff) == 255;
}

static int check_pattern(const uint32_t *fb, unsigned w, unsigned h)
{
  const unsigned m = 8, iw = w - 2 * m, ih = h - 2 * m;
  const unsigned bh = ih / 2, ty = m + ih / 2, rh = ih - ih / 2;

  /* clear border on all four corners */
  CHECK(probe_is(fb, w, 2, 2, 26, 26, 30));
  CHECK(probe_is(fb, w, w - 3, 2, 26, 26, 30));
  CHECK(probe_is(fb, w, 2, h - 3, 26, 26, 30));
  CHECK(probe_is(fb, w, w - 3, h - 3, 26, 26, 30));

  /* 8 bars, centers of the top half band */
  for (unsigned i = 0; i < 8; i++) {
    unsigned x = m + (2 * i + 1) * iw / 16, y = m + bh / 2;
    CHECK(probe_is(fb, w, x, y, k_bars[i][0], k_bars[i][1], k_bars[i][2]));
  }

  /* 16-step gray ramp (0,17,...,255), bottom half, step centers */
  static const unsigned jx[] = { 0, 7, 15 };
  for (unsigned k = 0; k < 3; k++) {
    unsigned j = jx[k];
    unsigned x = w / 2, y = ty + (2 * j + 1) * rh / 32;
    unsigned g = j * 255u / 15u;
    CHECK(probe_is(fb, w, x, y, g, g, g));
  }

  /* red 8x8 center marker */
  CHECK(probe_is(fb, w, w / 2, h / 2, 255, 0, 0));
  return 0;
}

/* Return before scanning so stale engine pointers in exercise stack frames
 * cannot keep a broken teardown's allocations reachable. */
static int lightmap_frame(struct swat3_canvas *c, struct swat3_tex_cache *cache)
{
  uint8_t light[] = {0,0,0, 200,100,50, 0,0,0, 200,100,50};
  struct swat3_scn_poly poly = {0};
  strcpy(poly.tex_name, "test-wall");
  poly.num_verts=4; poly.alpha=255; poly.tex_w=poly.tex_h=128;
  poly.lmap_w=poly.lmap_h=2; poly.lightmap_rgb=light;
  struct swat3_vec3 verts[]={{64,32,32},{64,32,-32},{64,-32,-32},{64,-32,32}};
  struct swat3_vec2 uv[]={{0,0},{.25f,0},{.25f,.25f},{0,.25f}};
  uint32_t indices[]={0,1,2,3};
  struct swat3_scn scn={0};
  scn.npolys=1; scn.polys=&poly; scn.nverts=4; scn.verts=verts;
  scn.ncorners=4; scn.indices=indices; scn.uvs=uv;
  struct swat3_camera cam={0};cam.fov_y_deg=90;
  swat3_canvas_draw_scn(c,&cam,&scn,NULL,0, NULL);
  size_t mid=(size_t)(c->h/2)*c->w+c->w/2;
  CHECK((c->fb[mid-c->h/6]>>24)==0); /* no artificial minimum brightness */
  CHECK((c->fb[mid+c->h/6]>>24)==200);
  CHECK(((c->fb[mid+c->h/6]>>16)&255)==100);
  CHECK(((c->fb[mid+c->h/6]>>8)&255)==50);
  CHECK((c->fb[mid]>>24)>90 && (c->fb[mid]>>24)<110); /* bilinear */
  uint32_t center=c->fb[mid];
  struct swat3_scn_submodel brush = {
    .npolys = 1, .polys = &poly, .nverts = 4, .verts = verts,
    .ncorners = 4, .indices = indices, .uvs = uv,
    .bmin = {64, -32, -32}, .bmax = {64, 32, 32}
  };
  scn.npolys = 0;
  scn.nsubmodels = 1;
  scn.submodels = &brush;
  struct swat3_submodel_xfm xform = {0};
  swat3_canvas_draw_scn(c,&cam,&scn,&xform,1,NULL);
  CHECK(c->fb[mid]==center); /* brushes sample their polygon lightmap too */
  cam.flashlight_on=1;
  swat3_canvas_draw_scn(c,&cam,&scn,&xform,1,NULL);
  CHECK((c->fb[mid]>>24)>(center>>24));
  cam.flashlight_on=0;
  const struct swat3_image *texture=swat3_tex_cache_get(cache,"test-wall",1);
  CHECK(texture && texture->px);
  for (size_t i=0;i<(size_t)texture->w*texture->h;i++) texture->px[i]=0x804020ff;
  swat3_canvas_draw_scn(c,&cam,&scn,&xform,1,cache);
  CHECK((c->fb[mid+c->h/6]>>24)==100);
  CHECK(((c->fb[mid+c->h/6]>>16)&255)==25);
  CHECK(((c->fb[mid+c->h/6]>>8)&255)==6);

  const uint32_t textured_center = c->fb[mid];
  const float textured_depth = c->zb[mid];
  struct swat3_scn_submodel many[257] = {0};
  many[0] = brush;
  many[256] = brush;
  scn.nsubmodels = sizeof many / sizeof many[0];
  scn.submodels = many;
  xform.yaw_deg = 180.0f;
  swat3_canvas_draw_scn(c, &cam, &scn, &xform, 1, cache);
  CHECK(c->fb[mid] == textured_center && c->zb[mid] == textured_depth);

  /* The closed brush is behind the camera. Rotation brings it into view
   * after the first pass has already resolved its texture. */
  strcpy(poly.tex_name, "test-rotating-wall");
  for (size_t i = 0; i < 4; i++)
    verts[i].x = -64;
  brush.bmin.x = brush.bmax.x = -64;
  scn.nsubmodels = 1;
  scn.submodels = &brush;
  c->gpu_revision = 1;
  xform.yaw_deg = 0;
  const size_t before = cache->count;
  swat3_canvas_draw_scn(c, &cam, &scn, &xform, 1, cache);
  CHECK(c->zb[mid] == 0.f && cache->count == before + 1);
  swat3_canvas_draw_scn(c, &cam, &scn, &xform, 1, cache);
  CHECK(c->zb[mid] == 0.f && cache->count == before + 1);
  xform.yaw_deg = 180.0f;
  swat3_canvas_draw_scn(c, &cam, &scn, &xform, 1, cache);
  CHECK(fabsf(c->zb[mid] - textured_depth) < 1e-7f && cache->count == before + 1);

  xform.axis = (struct swat3_vec3){0.f, 2.f, 2.f};
  swat3_canvas_draw_scn(c, &cam, &scn, &xform, 1, cache);
  CHECK(fabsf(c->zb[mid] - textured_depth) < 1e-7f);

  xform = (struct swat3_submodel_xfm){.pitch_deg = 180.f};
  swat3_canvas_draw_scn(c, &cam, &scn, &xform, 1, cache);
  CHECK(fabsf(c->zb[mid] - textured_depth) < 1e-7f);

  xform.yaw_deg = 180.f;
  swat3_canvas_draw_scn(c, &cam, &scn, &xform, 1, cache);
  CHECK(c->zb[mid] == 0.f);
  c->gpu_revision = 0;
  return 0;
}

static int texture_cache_keys(void)
{
  struct swat3_tex_cache cache;
  swat3_tex_cache_init(&cache, NULL);
  const struct swat3_image *solid = swat3_tex_cache_get(&cache, "Panel", 0);
  const struct swat3_image *masked = swat3_tex_cache_get(&cache, "panel", 1);
  CHECK(solid && masked && solid != masked);
  CHECK(swat3_tex_cache_get(&cache, "PANEL", 0) == solid);
  CHECK(swat3_tex_cache_get(&cache, "PANEL", 1) == masked);
  CHECK(!swat3_tex_cache_get(&cache, "missing/material.bmp", 0));
  CHECK(!swat3_tex_cache_get(&cache, "MISSING/MATERIAL.BMP", 0));
  CHECK(cache.count == 3);
  for (size_t i = cache.count; i < SWAT3_TEX_CACHE_MAX; i++) {
    char key[48];
    snprintf(key, sizeof key, "missing/test%zu.bmp", i);
    CHECK(!swat3_tex_cache_get(&cache, key, 1));
  }
  CHECK(cache.count == SWAT3_TEX_CACHE_MAX);
  CHECK(!swat3_tex_cache_get(&cache, "another-panel", 0));
  CHECK(swat3_tex_cache_get(&cache, "panel", 0) == solid);
  CHECK(swat3_tex_cache_get(&cache, "panel", 1) == masked);
  swat3_tex_cache_free(&cache);
  CHECK(swat3_tex_cache_get(&cache, "another-panel", 0));
  CHECK(cache.count == 1);
  swat3_tex_cache_free(&cache);
  return 0;
}

static int depth_ordered_scene(void)
{
  struct swat3_vec3 vertices[] = {
    {20, -22, -22}, {20, 22, -22}, {20, 22, 22}, {20, -22, 22},
    {8, -22, -22}, {8, 22, -22}, {8, 22, 22}, {8, -22, 22}
  };
  uint32_t indices[] = {0, 1, 2, 3, 4, 5, 6, 7, 4, 5, 6, 7};
  struct swat3_vec2 uvs[12] = {0};
  uint32_t colors[] = {
    0x00ff00ff, 0x00ff00ff, 0x00ff00ff, 0x00ff00ff,
    0xff0000ff, 0xff0000ff, 0xff0000ff, 0xff0000ff,
    0x0000ffff, 0x0000ffff, 0x0000ffff, 0x0000ffff
  };
  struct swat3_scn_poly faces[260] = {0};
  for (size_t i = 0; i < sizeof faces / sizeof faces[0]; i++) {
    strcpy(faces[i].tex_name, "panel");
    faces[i].alpha = 255;
    faces[i].num_verts = 4;
  }
  faces[258].first_corner = 4;
  faces[259].first_corner = 8;
  struct swat3_scn scene = {
    .npolys = 3, .nverts = 8, .ncorners = 12,
    .polys = &faces[257], .verts = vertices, .uvs = uvs,
    .indices = indices, .corner_rgba = colors
  };
  const struct swat3_camera camera = {.fov_y_deg = 65.f};
  struct swat3_canvas reference, sorted;
  CHECK(swat3_canvas_init(&reference, 160, 90) == 0);
  CHECK(swat3_canvas_init(&sorted, 160, 90) == 0);
  swat3_canvas_draw_scn(&reference, &camera, &scene, NULL, 0, NULL);
  scene.npolys = sizeof faces / sizeof faces[0];
  scene.polys = faces;
  swat3_canvas_draw_scn(&sorted, &camera, &scene, NULL, 0, NULL);
  CHECK(sorted.face_priority != NULL);
  const size_t center = (size_t)reference.w * 45 + 80;
  CHECK((reference.fb[center] >> 24) > 245 && ((reference.fb[center] >> 16) & 255u) < 60);
  CHECK(((reference.fb[center] >> 8) & 255u) < 60);
  CHECK(fabsf(reference.zb[center] - 0.125f) < 1e-5f);
  size_t pixels = (size_t)reference.w * reference.h;
  CHECK(memcmp(reference.fb, sorted.fb, pixels * sizeof *sorted.fb) == 0);
  CHECK(memcmp(reference.zb, sorted.zb, pixels * sizeof *sorted.zb) == 0);

  const struct depth_sort_face *scratch = sorted.depth_order_scratch;
  const size_t capacity = sorted.depth_order_capacity;
  CHECK(scratch && capacity >= scene.npolys);
  scene.npolys--;
  scene.polys++;
  swat3_canvas_draw_scn(&sorted, &camera, &scene, NULL, 0, NULL);
  CHECK(sorted.depth_order_scratch == scratch && sorted.depth_order_capacity == capacity);
  CHECK(memcmp(reference.fb, sorted.fb, pixels * sizeof *sorted.fb) == 0);
  CHECK(memcmp(reference.zb, sorted.zb, pixels * sizeof *sorted.zb) == 0);
  swat3_canvas_free(&sorted);
  swat3_canvas_free(&reference);
  return 0;
}

static const char *record_mesh_material(const char *name, char *scratch, size_t size, void *user)
{
  (void)scratch;
  (void)size;
  int *count = user;
  ++*count;
  return name;
}

static int mesh_depth_visibility(void)
{
  struct swat3_canvas canvas;
  CHECK(swat3_canvas_init(&canvas, 64, 64) == 0);
  swat3_canvas_clear(&canvas, 0x111213ffu);
  struct swat3_vec3 verts[] = {{-5, -5, 0}, {5, -5, 0}, {0, 5, 0}};
  struct swat3_gsm_corner corners[] = {{0, 0}, {1, 0}, {2, 0}};
  struct swat3_gsm_tri triangles[] = {{.c0 = 0, .c1 = 1, .c2 = 2}};
  struct swat3_gsm mesh = {
    .npos = 3, .ncorners = 3, .ntris = 1, .ntex = 1,
    .pos = verts, .corners = corners, .tris = triangles,
    .bmin = {-5, -5, 0}, .bmax = {5, 5, 0}
  };
  snprintf(mesh.tex_names[0], sizeof mesh.tex_names[0], "actor");
  const struct swat3_camera camera = {.pos = {0, 5, 0}, .fov_y_deg = 65.0f};
  const struct swat3_vec3 origin = {20, 0, 0};
  struct swat3_tex_cache cache;
  swat3_tex_cache_init(&cache, NULL);
  for (size_t i = 0; i < (size_t)canvas.w * canvas.h; i++)
    canvas.zb[i] = 0.2f;
  int materials = 0;
  const size_t center = 32u * canvas.w + 32u;
  swat3_canvas_draw_gsm_world_skinned(&canvas, &camera, &mesh, origin, 0.f, 1.f, 0xffffffffu,
                                       &cache, record_mesh_material, &materials);
  CHECK(materials == 1 && canvas.fb[center] == 0x111213ffu && canvas.zb[center] == 0.2f);

  /* A single opening in the depth buffer must still expose the mesh. */
  canvas.zb[center] = 0.f;
  swat3_canvas_draw_gsm_world_skinned(&canvas, &camera, &mesh, origin, 0.f, 1.f, 0xffffffffu,
                                       &cache, record_mesh_material, &materials);
  CHECK(materials == 2 && canvas.fb[center] != 0x111213ffu);
  CHECK(fabsf(canvas.zb[center] - 0.05f) < 1e-6f);
  CHECK(canvas.fb[center + 1] == 0x111213ffu && canvas.zb[center + 1] == 0.2f);
  swat3_tex_cache_free(&cache);
  swat3_canvas_free(&canvas);
  return 0;
}

static int mesh_cached_and_large_draw(void)
{
  struct swat3_canvas cached, uncached;
  CHECK(swat3_canvas_init(&cached, 64, 64) == 0);
  CHECK(swat3_canvas_init(&uncached, 64, 64) == 0);
  enum { LARGE_MESH_POSITIONS = 8193 };
  struct swat3_vec3 *verts = calloc(LARGE_MESH_POSITIONS, sizeof *verts);
  CHECK(verts);
  /* One vertex is behind the near plane. Both front vertices extend beyond
   * opposite viewport sides. Only referenced positions participate in the draw. */
  verts[0] = (struct swat3_vec3){-8, -2, -1.5f};
  verts[1] = (struct swat3_vec3){8, -2, -1.5f};
  verts[2] = (struct swat3_vec3){0, 2, 1.5f};
  struct swat3_gsm_corner corners[] = {{0, 0}, {1, 0}, {2, 0}};
  struct swat3_gsm_tri triangles[] = {{.c0 = 0, .c1 = 1, .c2 = 2}};
  struct swat3_gsm mesh = {.npos = 3, .ncorners = 3, .ntris = 1,
                          .pos = verts, .corners = corners, .tris = triangles,
                          .bmin = {-8, -2, -1.5f}, .bmax = {8, 2, 1.5f}};
  const struct swat3_camera camera = {.pos = {0, 2, 0}, .fov_y_deg = 65.0f};
  const struct swat3_vec3 origin = {3, 0, 0};
  swat3_canvas_draw_gsm_world(&cached, &camera, &mesh, origin, 0.f, 1.f, 0xffffffffu, NULL);
  mesh.npos = LARGE_MESH_POSITIONS;
  swat3_canvas_draw_gsm_world(&uncached, &camera, &mesh, origin, 0.f, 1.f, 0xffffffffu, NULL);
  unsigned pixels = 0;
  for (size_t i = 0; i < (size_t)cached.w * cached.h; i++)
    pixels += cached.zb[i] > 0.f;
  CHECK(pixels > 0);
  const size_t count = (size_t)cached.w * cached.h;
  CHECK(!memcmp(cached.fb, uncached.fb, count * sizeof *cached.fb));
  CHECK(!memcmp(cached.zb, uncached.zb, count * sizeof *cached.zb));
  free(verts);
  swat3_canvas_free(&uncached);
  swat3_canvas_free(&cached);
  return 0;
}

static int overlapping_scaled_blit(void)
{
  struct swat3_canvas canvas;
  CHECK(swat3_canvas_init(&canvas, 8, 8) == 0);
  uint32_t expected[64];
  for (unsigned i = 0; i < 64; i++)
    expected[i] = canvas.fb[i] = i * 0xf25613u;
  /* The source image is a view into the destination. Keep the ordered reads
   * even when an output row repeats a source row. */
  const struct swat3_image alias = {3, 2, canvas.fb + 8};
  for (unsigned y = 0; y < 5; y++)
    for (unsigned x = 0; x < 5; x++)
      expected[(y + 1) * 8 + x + 1] = expected[8 + (y * 2 / 5) * 3 + x * 3 / 5] | 0xffu;
  swat3_canvas_blit_scaled(&canvas, &alias, 1, 1, 5, 5, 0);
  CHECK(!memcmp(canvas.fb, expected, sizeof expected));
  swat3_canvas_free(&canvas);
  return 0;
}

static int integral_step_alpha_blit(void)
{
  struct swat3_canvas canvas;
  CHECK(swat3_canvas_init(&canvas, 4, 2) == 0);
  uint32_t pixels[] = {
    0xffffffffu, 0xffffffffu, 0xffffffffu, 0x12345600u, 0xffffffffu,
    0xff000080u, 0xffffffffu, 0x00ff00ffu, 0xffffffffu
  };
  const struct swat3_image image = {9, 1, pixels};
  swat3_canvas_clear(&canvas, 0x0000ff80u);
  swat3_canvas_blit_region_scaled(&canvas, &image, 1, 0, 8, 1, -1, 0, 4, 2, 1);
  const uint32_t expected[] = {0x0000ff80u, 0xaa0055c0u, 0x00ff00ffu, 0x0000ff80u};
  CHECK(!memcmp(canvas.fb, expected, sizeof expected));
  CHECK(!memcmp(canvas.fb + 4, expected, sizeof expected));
  swat3_canvas_free(&canvas);
  return 0;
}

static int exercise(SDL_Window **windows, struct swat3_renderer_present *present)
{
  g_ctx = "texture cache keys";
  CHECK(texture_cache_keys() == 0);
  g_ctx = "depth-ordered visible faces";
  CHECK(depth_ordered_scene() == 0);
  g_ctx = "mesh hidden by existing depth";
  CHECK(mesh_depth_visibility() == 0);
  g_ctx = "large mesh and near-plane clipping";
  CHECK(mesh_cached_and_large_draw() == 0);
  g_ctx = "overlapping scaled image";
  CHECK(overlapping_scaled_blit() == 0);
  g_ctx = "integral-step alpha blit";
  CHECK(integral_step_alpha_blit() == 0);
  /* Cropped strip sampling, clipping and invalid source regions. */
  struct swat3_canvas crop;CHECK(swat3_canvas_init(&crop,4,2)==0);
  uint32_t strip[]={0xff0000ff,0xff0000ff,0x00ff00ff,0x0000ffff};
  struct swat3_image image_strip={4,1,strip};
  swat3_canvas_clear(&crop,0x112233ff);
  swat3_canvas_blit_region_scaled(&crop,&image_strip,2,0,2,1,-2,0,4,2,0);
  CHECK(crop.fb[0]==0x0000ffff&&crop.fb[1]==0x0000ffff&&crop.fb[2]==0x112233ff);
  swat3_canvas_blit_region_scaled(&crop,&image_strip,3,0,2,1,0,0,4,2,0);
  CHECK(crop.fb[0]==0x0000ffff&&crop.fb[2]==0x112233ff);
  strip[2] = 0x00ff0030;
  strip[3] = 0x0000ff00;
  swat3_canvas_blit_region_scaled(&crop,&image_strip,2,0,2,1,0,0,4,2,0);
  const uint32_t doubled[] = {0x00ff00ff,0x00ff00ff,0x0000ffff,0x0000ffff};
  CHECK(!memcmp(crop.fb, doubled, sizeof doubled));
  CHECK(!memcmp(crop.fb + 4, doubled, sizeof doubled));
  swat3_canvas_free(&crop);
  const size_t nres = SDL_arraysize(k_res);
  const size_t maxpx = 800u * 600u;

  uint32_t *fb = malloc(maxpx * sizeof *fb);
  uint32_t *fb2 = malloc(maxpx * sizeof *fb2);
  CHECK(fb && fb2);

  /* --- part 1: pure software path, no SDL video --- */
  for (size_t r = 0; r < nres; r++) {
    unsigned w = k_res[r].w, h = k_res[r].h;
    g_ctx = "scene";
    struct swat3_scene s;
    swat3_scene_test_pattern(&s, w, h);
    CHECK(s.w == w && s.h == h && s.nquads == 25);
    struct swat3_scene s2;
    swat3_scene_test_pattern(&s2, w, h);
    /* compare the used prefix only — quad slots beyond nquads stay
     * uninitialized by design (builder writes, never reads them) */
    size_t used = offsetof(struct swat3_scene, quads) +
                  s.nquads * sizeof s.quads[0];
    CHECK(memcmp(&s, &s2, used) == 0); /* deterministic build */

    g_ctx = "soft headless";
    struct swat3_renderer *ren =
        swat3_renderer_create(SWAT3_RENDER_SOFT, NULL, w, h);
    CHECK(ren && !strcmp(swat3_renderer_name(ren), "soft"));
    CHECK(swat3_renderer_draw(ren, &s) == 0);
    CHECK(swat3_renderer_readback(ren, fb, maxpx) == 0);
    CHECK(swat3_renderer_present(ren) == 0); /* headless: no-op, not error */
    CHECK(swat3_renderer_draw(ren, &s) == 0); /* redraw -> identical bits */
    CHECK(swat3_renderer_readback(ren, fb2, maxpx) == 0);
    CHECK(memcmp(fb, fb2, (size_t)w * h * sizeof *fb) == 0);
    g_ctx = "soft headless pattern";
    CHECK(check_pattern(fb, w, h) == 0);
    swat3_renderer_destroy(ren);
  }

  /* --- part 2: both paths through SDL --- */
  CHECK(SDL_Init(SDL_INIT_VIDEO) == 0);
  for (size_t p = 0; p < SDL_arraysize(k_paths); p++) {
    for (size_t r = 0; r < nres; r++) {
      unsigned w = k_res[r].w, h = k_res[r].h;
      char ctx[32];
      snprintf(ctx, sizeof ctx, "%s %ux%u", k_paths[p].name, w, h);
      g_ctx = ctx;

      swat3_lsan_external_begin();
      SDL_Window *win = SDL_CreateWindow(
          "swat3port-testpattern", 0, 0, (int)w, (int)h,
          SDL_WINDOW_HIDDEN);
      swat3_lsan_external_end();
      CHECK(win != NULL);
      struct swat3_renderer *ren =
          swat3_renderer_create(k_paths[p].path, win, w, h);
      CHECK(ren != NULL);
      CHECK(!strcmp(swat3_renderer_name(ren), k_paths[p].name));
      struct swat3_scene s;
      swat3_scene_test_pattern(&s, w, h);
      CHECK(swat3_renderer_draw(ren, &s) == 0);
      CHECK(swat3_renderer_readback(ren, fb, maxpx) == 0);
      CHECK(check_pattern(fb, w, h) == 0);
      CHECK(swat3_renderer_present(ren) == 0);
      /* Moving streamed framebuffer: exercise row pitch, RGBA channel order,
       * complete replacement after present, and alpha-independent RGB. The
       * original test-pattern only exercised SDL rectangles, never uploads. */
      for (unsigned frame = 0; frame < 8; frame++) {
        for (unsigned y = 0; y < h; y++) {
          for (unsigned x = 0; x < w; x++) {
            unsigned red = (x + frame * 37u) & 255u;
            unsigned green = (y + frame * 53u) & 255u;
            unsigned blue = ((x ^ y) + frame * 71u) & 255u;
            fb[(size_t)y*w+x] = red<<24 | green<<16 | blue<<8 | ((x + frame) & 255u);
          }
        }
        s.fb = fb;
        CHECK(swat3_renderer_draw(ren, &s) == 0);
        CHECK(swat3_renderer_readback(ren, fb2, maxpx) == 0);
        for (size_t i = 0; i < (size_t)w*h; i++)
          CHECK((fb[i] >> 8) == (fb2[i] >> 8));
        CHECK(swat3_renderer_present(ren) == 0);
      }
      /* The production GL path also owns a CPU canvas and decoded cache.
       * Exercise their allocations, then free them before the strict check. */
      struct swat3_canvas canvas;
      struct swat3_tex_cache cache;
      CHECK(swat3_canvas_init(&canvas, w, h) == 0);
      swat3_tex_cache_init(&cache, NULL);
      const struct swat3_image *image = swat3_tex_cache_get(&cache, "synthetic", 0);
      CHECK(image && image->px);
      swat3_canvas_blit_scaled(&canvas, image, 0, 0, (int)w, (int)h, 0);
      s.fb = canvas.fb;
      CHECK(swat3_renderer_draw(ren, &s) == 0);
      CHECK(swat3_renderer_readback(ren, fb2, maxpx) == 0);
      CHECK(memcmp(canvas.fb, fb2, (size_t)w * h * sizeof *fb2) == 0);
      CHECK(swat3_renderer_present(ren) == 0);
      CHECK(lightmap_frame(&canvas,&cache) == 0);
      CHECK(swat3_renderer_draw(ren, &s) == 0);
      CHECK(swat3_renderer_readback(ren, fb2, maxpx) == 0);
      CHECK(memcmp(canvas.fb, fb2, (size_t)w * h * sizeof *fb2) == 0);
      CHECK(swat3_renderer_present(ren) == 0);
      if (p == 0 && r == 1) {
        g_ctx = "composited HUD dirty columns";
        const uint32_t world = 0xff0000ffu;
        const size_t count = (size_t)w * h;
        const size_t from[] = {15u * w + 27u, 16u * w + 33u, count - 5u};
        const size_t to[] = {from[0] + 3u, from[1] - 2u, count - 1u};
        memset(canvas.fb, 0, count * sizeof *canvas.fb);
        for (size_t j = 0; j < SDL_arraysize(from); j++) {
          canvas.fb[from[j]] = 0x00ff0080u;
          canvas.fb[from[j] - 8u] = 0x0000ffffu;
        }
        struct swat3_scene composite = s;
        composite.world_fb = &world;
        composite.world_w = composite.world_h = 1;
        CHECK(swat3_renderer_draw(ren, &composite) == 0);
        CHECK(swat3_renderer_readback(ren, fb, maxpx) == 0);
        CHECK(swat3_renderer_present(ren) == 0);
        for (size_t j = 0; j < SDL_arraysize(from); j++) {
          CHECK(fb[from[j]] != world && fb[to[j]] == world);
          CHECK(fb[from[j] - 8u] == 0x0000ffffu);
          canvas.fb[to[j]] = canvas.fb[from[j]];
          canvas.fb[from[j]] = 0;
          fb[to[j]] = fb[from[j]];
          fb[from[j]] = world;
        }
        CHECK(swat3_renderer_draw(ren, &composite) == 0);
        CHECK(swat3_renderer_readback(ren, fb2, maxpx) == 0);
        CHECK(memcmp(fb, fb2, count * sizeof *fb) == 0);
        CHECK(swat3_renderer_present(ren) == 0);
      }
      if (p == 0 && r == 0) {
        const int sizes[][2] = {{(int)w * 2, (int)h + 37}, {(int)w / 2, (int)h / 2}};
        for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
          g_ctx = "accelerated readback after output resize";
          int out_w = sizes[i][0], out_h = sizes[i][1];
          SDL_SetWindowSize(win, out_w, out_h);
          SDL_PumpEvents();
          int actual_w, actual_h;
          CHECK(SDL_GetRendererOutputSize(SDL_GetRenderer(win), &actual_w, &actual_h) == 0);
          CHECK(actual_w == out_w && actual_h == out_h);
          CHECK(swat3_renderer_draw(ren, &s) == 0);
          CHECK(swat3_renderer_readback(ren, fb2, maxpx) == 0);
          CHECK(memcmp(canvas.fb, fb2, (size_t)w * h * sizeof *fb2) == 0);
          CHECK(SDL_GetRenderTarget(SDL_GetRenderer(win)) == NULL);
          CHECK(swat3_renderer_present(ren) == 0);

          g_ctx = "composited HUD after output resize";
          const uint32_t world = 0xff0000ffu;
          memset(fb, 0, (size_t)w * h * sizeof *fb);
          for (size_t j = (size_t)w * (h - 16u); j < (size_t)w * h; j++)
            fb[j] = 0x00ff00ffu;
          struct swat3_scene composite = s;
          composite.fb = fb;
          composite.world_fb = &world;
          composite.world_w = composite.world_h = 1;
          SDL_Renderer *presenter = SDL_GetRenderer(win);
          /* A texture provides a drawable of the requested size on offscreen SDL. */
          SDL_Texture *drawable = SDL_CreateTexture(presenter, SDL_PIXELFORMAT_ABGR8888,
                                                    SDL_TEXTUREACCESS_TARGET, out_w, out_h);
          CHECK(drawable != NULL);
          CHECK(SDL_SetRenderTarget(presenter, drawable) == 0);
          CHECK(swat3_renderer_draw(ren, &composite) == 0);
          const SDL_Rect top = {out_w - 1, 0, 1, 1};
          const SDL_Rect bottom = {out_w - 1, out_h - 1, 1, 1};
          uint32_t pixel;
          CHECK(SDL_RenderReadPixels(presenter, &top, SDL_PIXELFORMAT_RGBA8888,
                                     &pixel, sizeof pixel) == 0);
          CHECK(pixel == world);
          CHECK(SDL_RenderReadPixels(presenter, &bottom, SDL_PIXELFORMAT_RGBA8888,
                                     &pixel, sizeof pixel) == 0);
          CHECK(pixel == 0x00ff00ffu);
          CHECK(SDL_SetRenderTarget(presenter, NULL) == 0);
          SDL_DestroyTexture(drawable);
        }
      }
      swat3_tex_cache_free(&cache);
      swat3_canvas_free(&canvas);
      windows[p * nres + r] = win;
      present[p * nres + r] = swat3_renderer_teardown(ren);
    }
  }
  free(fb);
  free(fb2);
  return 0;
}

static int test_planar_mirror_reflection(void)
{
  struct swat3_vec3 vertices[] = {
    {64, -32, -32}, {64, -32, 32}, {64, 32, 32}, {64, 32, -32},
    {-64, -48, -48}, {-64, 48, -48}, {-64, 48, 48}, {-64, -48, 48}
  };
  uint32_t indices[] = {0, 1, 2, 3, 4, 5, 6, 7};
  struct swat3_vec2 uvs[8] = {0};
  uint32_t colors[] = {
    0x405060FFu, 0x405060FFu, 0x405060FFu, 0x405060FFu,
    0xFF2020FFu, 0xFF2020FFu, 0xFF2020FFu, 0xFF2020FFu
  };
  struct swat3_scn_poly faces[] = {
    {.first_corner = 0, .num_verts = 4, .alpha = 255,
     .flags = SWAT3_SCN_SURFACE_REFLECTIVE, .tex_name = "mirror_glass"},
    {.first_corner = 4, .num_verts = 4, .alpha = 255, .flags = 0, .tex_name = "red_wall"}
  };
  const struct swat3_scn scene = {
    .npolys = 2, .nverts = 8, .ncorners = 8,
    .polys = faces, .verts = vertices, .uvs = uvs,
    .indices = indices, .corner_rgba = colors
  };
  const struct swat3_camera camera = {
    .pos = {0, 0, 0}, .yaw_rad = 0, .pitch_rad = 0, .fov_y_deg = 65.f
  };
  struct swat3_canvas canvas;
  CHECK(swat3_canvas_init(&canvas, 96, 96) == 0);
  swat3_canvas_draw_scn_opaque(&canvas, &camera, &scene, NULL, 0, NULL);
  swat3_canvas_draw_scn_mirrors(&canvas, &camera, &scene, NULL, 0, NULL);

  const size_t center = 48 * canvas.w + 48;
  const uint32_t pixel = canvas.fb[center];
  canvas.gpu_revision = 1;
  swat3_raster_prewarm_mirrors(&scene, canvas.gpu_revision);
  swat3_canvas_draw_scn_opaque(&canvas, &camera, &scene, NULL, 0, NULL);
  swat3_canvas_draw_scn_mirrors(&canvas, &camera, &scene, NULL, 0, NULL);
  CHECK(canvas.fb[center] == pixel);

  faces[0].flags = 0;
  canvas.gpu_revision++;
  swat3_raster_prewarm_mirrors(&scene, canvas.gpu_revision);
  swat3_canvas_draw_scn_opaque(&canvas, &camera, &scene, NULL, 0, NULL);
  const uint32_t wall = canvas.fb[center];
  swat3_canvas_draw_scn_mirrors(&canvas, &camera, &scene, NULL, 0, NULL);
  CHECK(wall != pixel && canvas.fb[center] == wall);
  const unsigned r = pixel >> 24;
  const unsigned g = (pixel >> 16) & 255u;
  const unsigned b = (pixel >> 8) & 255u;
  swat3_canvas_free(&canvas);
  CHECK(r > 140 && r > g + 60 && r > b + 60);
  return 0;
}

static int test_actor_light_prewarm(void)
{
  g_ctx = "mission actor light prewarm";
  struct swat3_tex_cache *tc = calloc(1, sizeof *tc);
  CHECK(tc);
  swat3_tex_cache_init(tc, NULL);
  struct swat3_vec3 verts[] = {{0, 0, 0}, {0, 0, 16}, {16, 0, 0}};
  struct swat3_vec2 uvs[3] = {0};
  uint32_t indices[] = {0, 1, 2};
  struct swat3_scn_poly poly = {.tex_name = "floor", .alpha = 255, .num_verts = 3};
  const struct swat3_scn scene = {
    .npolys = 1, .nverts = 3, .ncorners = 3,
    .polys = &poly, .verts = verts, .uvs = uvs, .indices = indices
  };
  const struct swat3_vec3 foot = {4, 12, 4};
  struct swat3_actor_light first, next;
  swat3_tex_cache_prewarm_actor_light(tc, &scene, 1);
  const int prepared = tc->floor_light_cache != NULL;
  swat3_scn_sample_actor_light_cached(tc, &scene, 1, foot, 0, &first);
  for (size_t i = 0; i < 3; i++)
    verts[i].y = 8.f;
  swat3_tex_cache_prewarm_actor_light(tc, &scene, 2);
  swat3_scn_sample_actor_light_cached(tc, &scene, 2, foot, 0, &next);
  swat3_tex_cache_free(tc);
  free(tc);
  CHECK(prepared);
  CHECK(first.active && first.floor_y == 0.f);
  CHECK(next.active && next.floor_y == 8.f);
  return 0;
}

struct parallel_range_probe {
  atomic_uint invalid;
  atomic_uint visits[17];
};

static void record_parallel_range(unsigned begin, unsigned end, void *ctx)
{
  struct parallel_range_probe *probe = ctx;
  if (begin >= end || end > SDL_arraysize(probe->visits)) {
    atomic_fetch_add_explicit(&probe->invalid, 1, memory_order_relaxed);
    return;
  }
  for (unsigned i = begin; i < end; i++)
    atomic_fetch_add_explicit(&probe->visits[i], 1, memory_order_relaxed);
}

static int test_parallel_ranges(void)
{
  g_ctx = "parallel range dispatch";
  const unsigned counts[] = {4, 17, 2, 1, 0, 3};
  for (unsigned repeat = 0; repeat < 8; repeat++) {
    for (size_t batch = 0; batch < SDL_arraysize(counts); batch++) {
      const unsigned count = counts[batch];
      struct parallel_range_probe probe = {0};
      swat3_raster_parallel_for(count, record_parallel_range, &probe);
      CHECK(atomic_load_explicit(&probe.invalid, memory_order_relaxed) == 0);
      for (unsigned i = 0; i < SDL_arraysize(probe.visits); i++)
        CHECK(atomic_load_explicit(&probe.visits[i], memory_order_relaxed) == (i < count));
    }
  }
  return 0;
}

int main(void)
{
  CHECK(test_parallel_ranges() == 0);
  CHECK(test_planar_mirror_reflection() == 0);
  CHECK(test_actor_light_prewarm() == 0);
  SDL_Window *windows[PRESENT_CASES] = { NULL };
  struct swat3_renderer_present present[PRESENT_CASES] = { { NULL } };
  int rc = exercise(windows, present);
  if (!rc) swat3_lsan_engine_check("test_render");
  for (size_t i = 0; i < PRESENT_CASES; i++) {
    swat3_renderer_destroy_present(&present[i]);
    /* SDL cleanup is idempotent; the token no longer owns the renderer. */
    swat3_renderer_destroy_present(&present[i]);
    swat3_lsan_external_begin();
    SDL_DestroyWindow(windows[i]);
    swat3_lsan_external_end();
  }
  SDL_Quit();
  if (!rc) puts("test_render OK");
  return rc;
}
