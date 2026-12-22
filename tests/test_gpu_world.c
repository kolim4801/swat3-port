/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "render/gpu_world.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); failed = 1; goto cleanup; } } while (0)

static void fill_flow_texture(struct swat3_tex_cache *textures, const char *name)
{
  const struct swat3_image *image = swat3_tex_cache_get_world(textures, name);
  if (!image) return;
  static const uint32_t colors[] = {0xff0000ffu, 0x00ff00ffu, 0x0000ffffu, 0xffffffffu};
  for (unsigned y = 0; y < image->h; y++)
    for (unsigned x = 0; x < image->w; x++)
      image->px[(size_t)y * image->w + x] = colors[x * 4 / image->w];
}

static int test_texture_flow(struct swat3_gpu_world *gpu, unsigned width, unsigned height)
{
  struct swat3_canvas canvas = {0};
  struct swat3_tex_cache *textures = calloc(1, sizeof *textures);
  int failed = 0;
  CHECK(textures);
  swat3_tex_cache_init(textures, NULL);
  CHECK(swat3_canvas_init(&canvas, width, height) == 0);
  fill_flow_texture(textures, "plaid_flowing");
  fill_flow_texture(textures, "plaid");

  struct swat3_vec3 world_verts[] = {{20,-6,6}, {20,-6,-6}, {20,6,-6}, {20,6,6}};
  struct swat3_vec3 brush_verts[] = {{10,-2,2}, {10,-2,-2}, {10,2,-2}, {10,2,2}};
  struct swat3_vec2 uv[] = {{.125f,.5f}, {.125f,.5f}, {.125f,.5f}, {.125f,.5f}};
  uint32_t indices[] = {0, 1, 2, 3};
  const uint8_t baked[] = {230,180,120, 10,20,30};
  struct swat3_scn_poly wall = {.tex_name = "plaid_flowing", .num_verts = 4, .alpha = 255,
    .lightmap_rgb = baked, .lmap_w = 2, .lmap_h = 1, .tex_w = 64, .tex_h = 16, .flowing = 1};
  struct swat3_scn_poly brush_face = wall;
  struct swat3_scn_submodel brush = {
    .npolys = 1, .polys = &brush_face, .nverts = 4, .verts = brush_verts,
    .ncorners = 4, .indices = indices, .uvs = uv
  };
  struct swat3_scn scene = {
    .npolys = 1, .polys = &wall, .nverts = 4, .verts = world_verts, .ncorners = 4,
    .indices = indices, .uvs = uv, .submodels = &brush, .texture_flow_rate = .5
  };
  const struct swat3_camera camera = {.fov_y_deg = 90};
  struct swat3_camera_basis view;
  swat3_camera_basis_init(&canvas, &camera, &view);
  const size_t center = width * (height / 2) + width / 2;
  const uint64_t ticks[] = {0, 15, 30, 60, 15};
  const double rates[] = {.5, .5, .5, .5, -.5};
  const uint32_t samples[] = {0xe60000ffu, 0x00b400ffu, 0x000078ffu, 0xe60000ffu, 0xe6b478ffu};
  canvas.gpu_revision = 50;
  for (unsigned use_gpu = 0; use_gpu <= (gpu != NULL); use_gpu++) {
    canvas.gpu_world = use_gpu ? gpu : NULL;
    canvas.gpu_revision++;
    for (size_t i = 0; i < sizeof ticks / sizeof ticks[0]; i++) {
      canvas.scene_tick = ticks[i];
      scene.texture_flow_rate = rates[i];
      swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
      if (use_gpu)
        CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &view, &scene, textures) == 0);
      CHECK(fabsf(canvas.zb[center] - .05f) < 1e-6f);
      for (unsigned shift = 8; shift <= 24; shift += 8)
        CHECK(abs((int)((canvas.fb[center] >> shift) & 255) - (int)((samples[i] >> shift) & 255)) <= 1);
    }
  }

  /* Ordinary materials stay fixed. Brush flow still runs under a static GPU world. */
  snprintf(wall.tex_name, sizeof wall.tex_name, "plaid");
  wall.flowing = 0;
  scene.texture_flow_rate = .5;
  canvas.scene_tick = 30;
  canvas.gpu_revision++;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK((canvas.fb[center] >> 16 & 255) == 0 && (canvas.fb[center] >> 24) >= 229);
  scene.nsubmodels = 1;
  canvas.gpu_revision++;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK((canvas.fb[center] >> 24) == 0 && (canvas.fb[center] >> 8 & 255) >= 119);
  CHECK(fabsf(canvas.zb[center] - .1f) < 1e-6f);

  if (gpu) {
    /* Rotating the brush behind the wall must work with a cached and a
     * freshly submitted static world, including at the full viewport size. */
    const uint64_t before = swat3_gpu_world_render_count(gpu);
    const struct swat3_submodel_xfm rotated = {.hinge={20.f, 0.f, 0.f}, .yaw_deg=180.f};
    swat3_canvas_draw_scn(&canvas, &camera, &scene, &rotated, 1, textures);
    CHECK(swat3_gpu_world_render_count(gpu) == before + 1);
    CHECK(fabsf(canvas.zb[center] - .05f) < 1e-6f);
    swat3_canvas_draw_scn(&canvas, &camera, &scene, &rotated, 1, textures);
    CHECK(swat3_gpu_world_render_count(gpu) == before + 1);
    struct swat3_camera shifted = camera;
    shifted.pos.z = .125f;
    swat3_canvas_draw_scn(&canvas, &shifted, &scene, &rotated, 1, textures);
    CHECK(swat3_gpu_world_render_count(gpu) == before + 2);
    CHECK(fabsf(canvas.zb[center] - .05f) < 1e-6f);
    CHECK((canvas.fb[center] >> 24) >= 229);

    struct swat3_vec3 geometry[8];
    for (unsigned i = 0; i < 4; i++) {
      geometry[i] = world_verts[i];
      geometry[i + 4] = brush_verts[i];
    }
    struct swat3_vec2 coords[] = {
      {.125f,.5f}, {.125f,.5f}, {.125f,.5f}, {.125f,.5f},
      {.125f,.5f}, {.125f,.5f}, {.125f,.5f}, {.125f,.5f}
    };
    uint32_t corners[] = {0, 1, 2, 3, 4, 5, 6, 7};
    struct swat3_scn_poly faces[] = {brush_face, wall};
    faces[1].first_corner = 4;
    scene.nsubmodels = 0;
    scene.verts = geometry;
    scene.nverts = 8;
    scene.uvs = coords;
    scene.indices = corners;
    scene.ncorners = 8;
    scene.polys = faces;
    scene.npolys = 2;

    /* Flowing geometry outside the view needs no new GPU render. */
    for (unsigned i = 0; i < 4; i++)
      geometry[i].z += 100.f;
    canvas.gpu_revision++;
    canvas.scene_tick = 0;
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    uint64_t count = swat3_gpu_world_render_count(gpu);
    CHECK(count > 0);
    const uint32_t foreground = canvas.fb[center];
    CHECK((foreground & 255u) == 255u);
    canvas.scene_tick = 15;
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    CHECK(swat3_gpu_world_render_count(gpu) == count && canvas.fb[center] == foreground);

    struct swat3_camera moved = camera;
    moved.pos.z = 100.f;
    swat3_canvas_draw_scn(&canvas, &moved, &scene, NULL, 0, textures);
    CHECK(swat3_gpu_world_render_count(gpu) == count + 1);
    CHECK((canvas.fb[center] >> 16 & 255) >= 179 && (canvas.fb[center] & 255) == 255);
    canvas.scene_tick = 30;
    swat3_canvas_draw_scn(&canvas, &moved, &scene, NULL, 0, textures);
    CHECK(swat3_gpu_world_render_count(gpu) == count + 2);
    CHECK((canvas.fb[center] >> 8 & 255) >= 119 && (canvas.fb[center] & 255) == 255);

    /* A nearer opaque face can cover the entire flowing surface. */
    for (unsigned i = 0; i < 4; i++) {
      geometry[i] = world_verts[i];
      geometry[i + 4].y *= 3.f;
      geometry[i + 4].z *= 3.f;
    }
    canvas.gpu_revision++;
    canvas.scene_tick = 15;
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    count = swat3_gpu_world_render_count(gpu);
    canvas.scene_tick = 30;
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    CHECK(swat3_gpu_world_render_count(gpu) == count && canvas.fb[center] == foreground);

    faces[1].alpha = 0;
    canvas.gpu_revision++;
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    CHECK((canvas.fb[center] >> 8 & 255) == 120 && (canvas.fb[center] & 255) == 255);
    count = swat3_gpu_world_render_count(gpu);
    canvas.scene_tick = 15;
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    CHECK(swat3_gpu_world_render_count(gpu) == count + 1);
    CHECK((canvas.fb[center] >> 16 & 255) == 180 && (canvas.fb[center] & 255) == 255);

    /* Animated cutouts can start completely clear and reveal new pixels. */
    const struct swat3_image *flow = swat3_tex_cache_get_world(textures, "plaid_flowing");
    CHECK(flow && flow->px);
    for (unsigned y = 0; y < flow->h; y++)
      for (unsigned x = 0; x < flow->w / 4; x++)
        flow->px[(size_t)y * flow->w + x] = 0x0000000fu;
    canvas.gpu_revision++;
    canvas.scene_tick = 0;
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    CHECK(canvas.zb[center] == 0.f);
    count = swat3_gpu_world_render_count(gpu);
    canvas.scene_tick = 30;
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    CHECK(swat3_gpu_world_render_count(gpu) == count + 1);
    CHECK((canvas.fb[center] >> 8 & 255) == 120 && (canvas.fb[center] & 255) == 255);
  }

cleanup:
  if (textures) {
    swat3_tex_cache_free(textures);
    free(textures);
  }
  swat3_canvas_free(&canvas);
  return failed;
}

struct opaque_overlay_fixture {
  struct swat3_canvas *canvas;
  size_t pixel;
  float depth;
  unsigned calls;
};

static void draw_overlay_fixture(void *data)
{
  struct opaque_overlay_fixture *fixture = data;
  struct swat3_canvas *canvas = fixture->canvas;
  const size_t pixel = fixture->pixel;
  canvas->fb[pixel - 1] = canvas->fb[pixel] = canvas->fb[pixel + 1] = 0x00ff00ffu;
  canvas->zb[pixel - 1] = fixture->depth * .5f;
  canvas->zb[pixel] = fixture->depth;
  canvas->zb[pixel + 1] = fixture->depth * 2.f;
  fixture->calls++;
}

static int test_gpu_dynamic_meshes(void)
{
  enum { WIDTH = 128, HEIGHT = 96 };
  struct swat3_gpu_world *gpu = swat3_gpu_world_create(WIDTH, HEIGHT);
  if (!gpu)
    return 0;

  int failed = 0;
  struct swat3_canvas canvas = {0};
  const struct swat3_scn scene = {0};
  const struct swat3_camera camera = {.fov_y_deg = 90};
  struct swat3_camera_basis basis;
  const struct swat3_gpu_mesh_vtx world[] = {
    {8, -2, 6, 0, 0, 1, 0, 0, 1},
    {8, -2, 2, 1, 0, 1, 0, 0, 1},
    {8,  2, 4, 0, 1, 1, 0, 0, 1}
  };
  const struct swat3_gpu_mesh_vtx decal[] = {
    {8, -2,  1, 0, 0, 0, 1, 0, 0.5f},
    {8, -2, -1, 1, 0, 0, 1, 0, 0.5f},
    {8,  2, -1, 1, 1, 0, 1, 0, 0.5f},
    {8, -2,  1, 0, 0, 0, 1, 0, 0.5f},
    {8,  2, -1, 1, 1, 0, 1, 0, 0.5f},
    {8,  2,  1, 0, 1, 0, 1, 0, 0.5f}
  };
  const struct swat3_gpu_mesh_vtx viewmodel[] = {
    {2, -2, 8, 0, 0, 0, 0, 1, 1},
    {6, -2, 8, 1, 0, 0, 0, 1, 1},
    {4,  2, 8, 0, 1, 0, 0, 1, 1}
  };

  CHECK(swat3_canvas_init(&canvas, WIDTH, HEIGHT) == 0);
  canvas.gpu_world = gpu;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, NULL);
  swat3_canvas_clear(&canvas, 0x000000ffu);
  swat3_camera_basis_init(&canvas, &camera, &basis);
  swat3_gpu_world_begin_dynamic(gpu);
  CHECK(swat3_gpu_world_queue_tris(gpu, world, 3, NULL, SWAT3_GPU_BLEND_OPAQUE, 1, 0) == 0);
  CHECK(swat3_gpu_world_queue_tris(gpu, decal, 6, NULL, SWAT3_GPU_BLEND_ALPHA, 0, 0) == 0);
  CHECK(swat3_gpu_world_queue_tris(gpu, viewmodel, 3, NULL, SWAT3_GPU_BLEND_OPAQUE, 1, 1) == 0);
  const int rc = swat3_gpu_world_flush_dynamic(gpu, &canvas, &basis);
  CHECK(rc == 0);
  CHECK(swat3_gpu_world_dynamic_tri_count(gpu) >= 4);

  /* Each submission contributes a different color to the black framebuffer. */
  uint32_t colors = 0;
  for (size_t i = 0; i < WIDTH * HEIGHT; i++)
    colors |= canvas.fb[i];
  CHECK((colors & 0xff000000u) && (colors & 0x00ff0000u) && (colors & 0x0000ff00u));

cleanup:
  swat3_canvas_free(&canvas);
  swat3_gpu_world_destroy(gpu);
  return failed;
}

int main(void)
{
  enum { WIDTH = 65, HEIGHT = 64, CENTER = WIDTH * (HEIGHT / 2) + WIDTH / 2 };
  struct swat3_gpu_world *gpu = swat3_gpu_world_create(WIDTH, HEIGHT);
  if (test_texture_flow(gpu, WIDTH, HEIGHT)) {
    swat3_gpu_world_destroy(gpu);
    return 1;
  }
  if (!gpu)
    return getenv("SWAT3_REQUIRE_GPU_WORLD") ? 1 : 77;

  struct swat3_gpu_world *full = swat3_gpu_world_create(800, 450);
  swat3_gpu_world_enable_profiling(full);
  int full_failed = !full || test_texture_flow(full, 800, 450);
  const char *expect_packed = getenv("SWAT3_EXPECT_PACKED_READBACK");
  const struct swat3_gpu_world_timings full_timings = swat3_gpu_world_get_timings(full);
  if (expect_packed && (!!full_timings.packed_frames != (expect_packed[0] == '1'))) {
    fprintf(stderr, "expected packed readback mode %s, got %llu packed frames\n",
            expect_packed, (unsigned long long)full_timings.packed_frames);
    full_failed = 1;
  }
  swat3_gpu_world_destroy(full);
  if (full_failed) {
    swat3_gpu_world_destroy(gpu);
    return 1;
  }

  int failed = 0;
  struct swat3_canvas canvas = {0};
  struct swat3_tex_cache *textures = calloc(1, sizeof *textures);
  CHECK(textures);
  swat3_tex_cache_init(textures, NULL);
  CHECK(swat3_canvas_init(&canvas, WIDTH, HEIGHT) == 0);
  const uint8_t red[] = {220, 15, 30}, blue[] = {15, 30, 215};
  struct swat3_vec3 positions[] = {
    {20, -6, 6}, {20, -6, -6}, {20, 6, -6}, {20, 6, 6},
    {10, -2, 2}, {10, -2, -2}, {10, 2, -2}, {10, 2, 2}
  };
  struct swat3_vec2 uv[8] = {{0}};
  uint32_t indices[] = {0, 1, 2, 3, 4, 5, 6, 7};
  struct swat3_scn_poly polys[] = {
    {.tex_name = "testwall", .alpha = 255, .num_verts = 4, .lmap_w = 1, .lmap_h = 1, .lightmap_rgb = blue},
    {.tex_name = "testwall", .alpha = 255, .num_verts = 4, .first_corner = 4, .lmap_w = 1, .lmap_h = 1, .lightmap_rgb = red}
  };
  const struct swat3_scn scene = {
    .npolys = 2, .nverts = 8, .ncorners = 8, .verts = positions,
    .polys = polys, .uvs = uv, .indices = indices
  };
  const struct swat3_camera camera = {.fov_y_deg = 90};
  const struct swat3_camera_basis basis = {
    .right = {0, 0, -1}, .up = {0, 1, 0}, .fwd = {1, 0, 0},
    .focal_x = HEIGHT / 2.f, .focal_y = HEIGHT / 2.f, .half_w = WIDTH / 2.f, .half_h = HEIGHT / 2.f
  };
  canvas.gpu_world = gpu;
  canvas.gpu_revision = 1;
  CHECK(swat3_gpu_world_get_timings(gpu).frames == 0);
  swat3_gpu_world_enable_profiling(gpu);
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, NULL);
  CHECK(canvas.fb[CENTER] == 0xdc0f1effu);
  CHECK(fabsf(canvas.zb[CENTER] - 0.1f) < 1e-6f);
  CHECK(canvas.zb[0] == 0);
  CHECK(swat3_gpu_world_get_timings(gpu).frames == 1);

  struct swat3_vtx3d moving[] = {
    {{12, -2, 2}, 0, 0, 0x00ff00ffu}, {{12, -2, -2}, 0, 0, 0x00ff00ffu},
    {{12, 2, -2}, 0, 0, 0x00ff00ffu}, {{12, 2, 2}, 0, 0, 0x00ff00ffu}
  };
  swat3_canvas_draw_poly3d(&canvas, &camera, moving, 4, NULL, 1);
  CHECK(canvas.fb[CENTER] == 0xdc0f1effu);
  for (size_t i = 0; i < 4; i++)
    moving[i].pos.x = 7;
  swat3_canvas_draw_poly3d(&canvas, &camera, moving, 4, NULL, 1);
  CHECK(canvas.fb[CENTER] == 0x00ff00ffu);
  CHECK(fabsf(canvas.zb[CENTER] - 1.f / 7.f) < 1e-6f);

  /* Reusing the camera must restore the static wall after a CPU overlay and
   * leave the new background alone where the GPU has no geometry. */
  swat3_canvas_clear(&canvas, 0x203040ffu);
  canvas.zb[0] = .125f;
  canvas.zb[WIDTH - 1] = .25f;
  CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &basis, &scene, NULL) == 0);
  CHECK(canvas.fb[CENTER] == 0xdc0f1effu && canvas.fb[0] == 0x203040ffu);
  CHECK(canvas.zb[0] == .125f);
  CHECK(swat3_gpu_world_get_timings(gpu).frames == 1);
  CHECK(canvas.fb[WIDTH - 1] == 0x203040ffu && canvas.zb[WIDTH - 1] == .25f);
  CHECK(fabsf(canvas.zb[CENTER] - 0.1f) < 1e-6f);

  struct swat3_camera_basis changed = basis;
  changed.flashlight_on = 1;
  CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &changed, &scene, NULL) == 0);
  CHECK(canvas.fb[CENTER] != 0xdc0f1effu);
  CHECK(swat3_gpu_world_get_timings(gpu).frames == 2);
  changed = basis;
  changed.pos.x = -5.f;
  CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &changed, &scene, NULL) == 0);
  CHECK(canvas.fb[CENTER] == 0xdc0f1effu);
  CHECK(fabsf(canvas.zb[CENTER] - 1.f / 15.f) < 1e-6f);

  /* A fresh GPU frame can overlap nearer, equal and farther CPU geometry.
   * For an equal depth static world geometry keeps the original priority. */
  swat3_canvas_clear(&canvas, 0x203040ffu);
  CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &basis, &scene, NULL) == 0);
  struct opaque_overlay_fixture fixture = {&canvas, CENTER, canvas.zb[CENTER], 0};
  const uint32_t static_color = canvas.fb[CENTER];
  canvas.gpu_revision++;
  swat3_canvas_clear(&canvas, 0x203040ffu);
  CHECK(swat3_gpu_world_draw_interleaved(gpu, canvas.gpu_revision, &canvas, &basis,
                                       &scene, NULL, draw_overlay_fixture, &fixture) == 0);
  CHECK(fixture.calls == 1 && canvas.fb[CENTER - 1] == static_color && canvas.fb[CENTER] == static_color);
  CHECK(canvas.zb[CENTER] == fixture.depth && canvas.fb[CENTER + 1] == 0x00ff00ffu);
  CHECK(canvas.zb[CENTER + 1] == fixture.depth * 2.f);
  swat3_canvas_clear(&canvas, 0x203040ffu);
  CHECK(swat3_gpu_world_draw_interleaved(gpu, canvas.gpu_revision, &canvas, &basis,
                                       &scene, NULL, draw_overlay_fixture, &fixture) == 0);
  CHECK(fixture.calls == 1 && canvas.fb[CENTER + 1] == static_color);

  polys[1].alpha = 0;
  canvas.gpu_revision++;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, NULL);
  CHECK(canvas.fb[CENTER] == 0x0f1ed7ffu);
  CHECK(fabsf(canvas.zb[CENTER] - 0.05f) < 1e-6f);

  /* The previous two geometry checks could also pass on the CPU fallback. */
  CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &basis, &scene, NULL) == 0);

  const struct swat3_image *glass = swat3_tex_cache_get(textures, "glass", 1);
  CHECK(glass && glass->px);
  for (size_t i = 0; i < (size_t)glass->w * glass->h; i++)
    glass->px[i] = 0xff00ff0fu;
  polys[1] = (struct swat3_scn_poly){
    .tex_name = "glass", .alpha = 255, .num_verts = 4, .first_corner = 4
  };
  canvas.gpu_revision++;
  swat3_canvas_clear(&canvas, 0);
  CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &basis, &scene, textures) == 0);
  CHECK(fabsf(canvas.zb[CENTER] - 0.05f) < 1e-6f);

  const uint32_t backdrop = canvas.fb[CENTER];
  /* A partial texel leaves the opaque background intact in the GPU pass. */
  glass->px[0] = 0x00ff0010u;
  for (size_t i = 4; i < 8; i++)
    uv[i] = (struct swat3_vec2){-0x1p-30f, -0x1p-30f};
  canvas.gpu_revision++;
  CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &basis, &scene, textures) == 0);
  CHECK(canvas.fb[CENTER] == backdrop);
  CHECK(fabsf(canvas.zb[CENTER] - 0.05f) < 1e-6f);

  /* A tiny negative UV rounds up to the end of the tile in float32.
   * Opaque texels still wrap back to the tile's first pixel. */
  glass->px[0] = 0x00ff00ffu;
  canvas.gpu_revision++;
  swat3_canvas_clear(&canvas, 0);
  CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &basis, &scene, textures) == 0);
  CHECK(canvas.fb[CENTER] == 0x00ff00ffu);
  CHECK(fabsf(canvas.zb[CENTER] - 0.1f) < 1e-6f);

  polys[1].alpha = 128;
  const uint8_t white[] = {255,255,255};
  polys[1].lmap_w = polys[1].lmap_h = 1;
  polys[1].lightmap_rgb = white;
  for (size_t i = 4; i < 8; i++) uv[i] = (struct swat3_vec2){0,0};
  canvas.gpu_revision++;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
  const uint32_t expected = (((backdrop >> 24) * 127u / 255u) << 24) |
    ((((backdrop >> 16 & 255u) * 127u / 255u) + 128u) << 16) |
    (((backdrop >> 8 & 255u) * 127u / 255u) << 8) | 255u;
  CHECK(canvas.fb[CENTER] == expected);
  CHECK(fabsf(canvas.zb[CENTER] - 0.05f) < 1e-6f);

  polys[1].flags = SWAT3_SCN_SURFACE_REFLECTIVE;
  glass->px[0] = 0x00ff0010u;
  canvas.gpu_revision++;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK(canvas.fb[CENTER] == 0x00ff00ffu);
  CHECK(fabsf(canvas.zb[CENTER] - 0.1f) < 1e-6f);
  polys[1].flags = 0;
  polys[1].alpha = 255;

  positions[4].x = NAN;
  canvas.gpu_revision++;
  CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &basis, &scene, textures) != 0);
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, NULL);
  CHECK(canvas.fb[CENTER] == 0x0f1ed7ffu);
  CHECK(fabsf(canvas.zb[CENTER] - 0.05f) < 1e-6f);

  /* Exercise the dense brush pass with a panel fully covering nearby tiles.
   * Removing the panel must uncover the brush without reusing stale depth. */
  struct swat3_vec3 wall_vertices[] = {
    {10, -12, 12}, {10, -12, -12}, {10, 12, -12}, {10, 12, 12},
    {20, -12, 12}, {20, -12, -12}, {20, 12, -12}, {20, 12, 12}
  };
  struct swat3_vec3 brush_vertices[] = {
    {14, -1, 1}, {14, -1, -1}, {14, 1, -1}, {14, 1, 1}
  };
  struct swat3_scn_poly walls[] = {
    {.tex_name = "testwall", .alpha = 255, .num_verts = 4, .lmap_w = 1, .lmap_h = 1, .lightmap_rgb = red},
    {.tex_name = "testwall", .alpha = 255, .num_verts = 4, .first_corner = 4}
  };
  struct swat3_scn_poly brush_face = {
    .tex_name = "brush-test", .alpha = 255, .num_verts = 4
  };
  struct swat3_scn_submodel dense_brushes[96] = {{
    .npolys = 1, .polys = &brush_face,
    .nverts = 4, .verts = brush_vertices, .ncorners = 4, .indices = indices, .uvs = uv,
    .bmin = {14, -1, -1}, .bmax = {14, 1, 1}
  }};
  struct swat3_scn dense = scene;
  dense.verts = wall_vertices;
  dense.polys = walls;
  dense.nsubmodels = sizeof dense_brushes / sizeof dense_brushes[0];
  dense.submodels = dense_brushes;
  canvas.gpu_revision++;
  swat3_canvas_draw_scn(&canvas, &camera, &dense, NULL, 0, textures);
  CHECK(fabsf(canvas.zb[CENTER] - .1f) < 1e-6f);
  CHECK(swat3_gpu_world_draw(gpu, canvas.gpu_revision, &canvas, &basis, &dense, textures) == 0);

  walls[0].alpha = 0;
  canvas.gpu_revision++;
  swat3_canvas_draw_scn(&canvas, &camera, &dense, NULL, 0, textures);
  CHECK(fabsf(canvas.zb[CENTER] - 1.f / 14.f) < 1e-6f);

  /* A replacement scene can reuse the same address with different faces. */
  brush_face.alpha = 0;
  canvas.gpu_revision++;
  swat3_canvas_draw_scn(&canvas, &camera, &dense, NULL, 0, textures);
  CHECK(fabsf(canvas.zb[CENTER] - 1.f / 20.f) < 1e-6f);
cleanup:
  if (textures) {
    swat3_tex_cache_free(textures);
    free(textures);
  }
  swat3_canvas_free(&canvas);
  swat3_gpu_world_destroy(gpu);
  return failed || test_gpu_dynamic_meshes();
}
