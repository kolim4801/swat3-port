/* SPDX-License-Identifier: GPL-3.0-or-later */
/* L2..L5 TDD gate: 3D rasterizer + PNG, Spatial Awareness probes SA-P01..SA-P10,
 * Sim/AI compliance & RoE, Aim Assist ballistics invariance, Menus-only touch
 * (D-004), self-hosted loopback lockstep MP (D-005), and GOG MissionA render. */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <SDL2/SDL_gamecontroller.h>
#include <SDL2/SDL_scancode.h>
#include <SDL2/SDL_thread.h>
#include <SDL2/SDL_timer.h>

#include "ai/ai.h"
#include "core/settings.h"
#include "net/net.h"
#include "net/coop_snapshot.h"
#include "render/raster3d.h"
#include "render/decals.h"
#include "sa/audio.h"
#include "core/scene_effects.h"
#include "sa/sa.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

#define CHECK(cond) do { \
  if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    return 1; \
  } \
} while (0)

static struct swat3_vec3 v3(float x, float y, float z)
{
  struct swat3_vec3 r = { x, y, z };
  return r;
}

static int test_raster3d_and_png(void)
{
  struct swat3_canvas cv;
  CHECK(swat3_canvas_init(&cv, 160, 120) == 0);
  swat3_canvas_clear(&cv, 0x102030ffu);

  struct swat3_camera cam;
  memset(&cam, 0, sizeof cam);
  cam.pos = v3(0.f, 0.f, 0.f);
  cam.yaw_rad = 1.5707963f; /* look along +Z */
  cam.fov_y_deg = 65.0f;

  /* Far blue quad at Z=120, then near red quad at Z=50 -> center must be RED */
  struct swat3_vtx3d far_q[4] = {
    { v3(-40.f,  30.f, 120.f), 0.f, 0.f, 0x0000ffffu },
    { v3( 40.f,  30.f, 120.f), 1.f, 0.f, 0x0000ffffu },
    { v3( 40.f, -30.f, 120.f), 1.f, 1.f, 0x0000ffffu },
    { v3(-40.f, -30.f, 120.f), 0.f, 1.f, 0x0000ffffu }
  };
  struct swat3_vtx3d near_q[4] = {
    { v3(-20.f,  15.f, 50.f), 0.f, 0.f, 0xff0000ffu },
    { v3( 20.f,  15.f, 50.f), 1.f, 0.f, 0xff0000ffu },
    { v3( 20.f, -15.f, 50.f), 1.f, 1.f, 0xff0000ffu },
    { v3(-20.f, -15.f, 50.f), 0.f, 1.f, 0xff0000ffu }
  };
  swat3_canvas_draw_poly3d(&cv, &cam, far_q, 4, NULL, 1);
  swat3_canvas_draw_poly3d(&cv, &cam, near_q, 4, NULL, 1);
  /* Draw far_q AGAIN to prove Z-buffer rejects farther pixels! */
  swat3_canvas_draw_poly3d(&cv, &cam, far_q, 4, NULL, 1);

  uint32_t center = cv.fb[60 * 160 + 80];
  CHECK(((center >> 24) & 0xffu) > 200u && ((center >> 8) & 0xffu) < 40u);

  swat3_canvas_clear(&cv, 0x000000ffu);
  swat3_canvas_draw_poly3d(&cv, &cam, far_q, 4, NULL, 1);
  const size_t middle = 60 * 160 + 80;
  const float wall_depth = cv.zb[middle];
  uint32_t partial = 0xff000080u;
  const struct swat3_image decal = {1, 1, &partial};
  swat3_canvas_draw_decal(&cv, &cam, near_q, &decal, 128, 0);
  center = cv.fb[middle];
  CHECK((center >> 24) == 64 && ((center >> 8) & 255) == 191);
  CHECK(cv.zb[middle] == wall_depth);
  swat3_canvas_draw_decal(&cv, &cam, near_q, &decal, 128, 1);
  CHECK((cv.fb[middle] >> 24) == 128 && ((cv.fb[middle] >> 8) & 255) == 191);
  CHECK(cv.zb[middle] == wall_depth);
  swat3_canvas_draw_poly3d(&cv, &cam, near_q, 4, NULL, 1);
  center = cv.fb[middle];
  swat3_canvas_draw_decal(&cv, &cam, far_q, &decal, 255, 0);
  CHECK(cv.fb[middle] == center && cv.zb[middle] > wall_depth);

  /* Adversarial clipping: repeated/horizontal vertices, camera-plane edges,
   * extreme coordinates and invalid floats must terminate without UB. */
  static const float edge[] = {0.f, 2.5f, -2.5f, 1e-30f, FLT_MAX, -FLT_MAX,
                               INFINITY, -INFINITY, NAN};
  for (size_t i = 0; i < sizeof edge / sizeof edge[0]; i++) {
    struct swat3_vtx3d q[4];
    memcpy(q, near_q, sizeof q);
    q[0].pos.x = edge[i]; q[1].pos.y = edge[i]; q[2].pos.z = edge[i];
    q[3] = q[2];
    swat3_canvas_draw_poly3d(&cv, &cam, q, 4, NULL, 1);
    q[0].pos = q[1].pos = q[2].pos = q[3].pos;
    swat3_canvas_draw_poly3d(&cv, &cam, q, 4, NULL, 1);
  }
  uint32_t texel = 0xff00ffffu;
  struct swat3_image tex = {1, 1, &texel};
  for (int i = 0; i < 4; i++) near_q[i].u = near_q[i].v = FLT_MAX;
  swat3_canvas_clear(&cv, 0);
  swat3_canvas_draw_poly3d(&cv, &cam, near_q, 4, &tex, 1);

  char png_path[1024];
  snprintf(png_path, sizeof png_path, "%s/swat3_png_XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : ".");
  int fd = mkstemp(png_path);
  CHECK(fd >= 0);
  close(fd);
  CHECK(swat3_write_png(png_path, cv.fb, cv.w, cv.h) == 0);
  FILE *fp = fopen(png_path, "rb");
  CHECK(fp != NULL);
  uint8_t sig[8];
  CHECK(fread(sig, 1, 8, fp) == 8);
  fclose(fp);
  unlink(png_path);
  CHECK(sig[0] == 0x89 && sig[1] == 0x50 && sig[2] == 0x4e && sig[3] == 0x47);

  swat3_canvas_free(&cv);
  return 0;
}

static int write_sprite_fixture(const char *path, const void *data, size_t size)
{
  FILE *file = fopen(path, "wb");
  if (!file)
    return -1;
  const int written = fwrite(data, 1, size, file) == size;
  return fclose(file) == 0 && written ? 0 : -1;
}

static int make_test_sky(const char *root, const char *name, const uint32_t colors[6])
{
  static const char *const labels[] = {"fr", "bk", "rt", "lf", "up", "dn"};
  for (size_t i = 0; i < sizeof labels / sizeof labels[0]; i++) {
    char path[1150];
    const uint32_t rgba = colors[i];
    const uint8_t tga[22] = {0,0,2,0,0,0,0,0,0,0,0,0,1,0,1,0,32,40,
      (uint8_t)(rgba >> 8), (uint8_t)(rgba >> 16), (uint8_t)(rgba >> 24), 0};
    snprintf(path, sizeof path, "%s/mission/textures/skybox/%s_%s.tga", root, name, labels[i]);
    if (write_sprite_fixture(path, tga, sizeof tga)) return -1;
  }
  return 0;
}

static int test_skybox(void)
{
  static const char *const paths[] = {"mission", "mission/textures", "mission/textures/skybox"};
  char root[1024], path[1200];
  const char *tmp = getenv("TMPDIR");
  snprintf(root, sizeof root, "%s/swat3_sky_XXXXXX", tmp ? tmp : ".");
  CHECK(mkdtemp(root));
  for (size_t i = 0; i < sizeof paths / sizeof paths[0]; i++) {
    snprintf(path, sizeof path, "%s/%s", root, paths[i]);
    CHECK(!mkdir(path, 0700));
  }
  const uint32_t colors[] = {0xff1223ffu,0x33ff45ffu,0x5634ffffu,0x847223ffu,0xff55aaffu,0x254872ffu};
  const uint32_t second[] = {0x4455ccffu,0x4455ccffu,0x4455ccffu,0x4455ccffu,0x4455ccffu,0x4455ccffu};
  CHECK(!make_test_sky(root, "dawn", colors) && !make_test_sky(root, "late", second));
  const uint8_t broken[] = {1, 2, 3};
  snprintf(path, sizeof path, "%s/mission/textures/skybox/partial_fr.tga", root);
  CHECK(!write_sprite_fixture(path, broken, sizeof broken));

  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_tex_cache *cache = calloc(1, sizeof *cache);
  struct swat3_canvas canvas;
  CHECK(vfs && cache && !swat3_vfs_mount_dir(vfs, root) && !swat3_canvas_init(&canvas, 65, 65));
  swat3_tex_cache_init(cache, vfs);
  swat3_tex_cache_use_map(cache, "Garden");
  struct swat3_scn scene = {.skybox_name = "missing_", .default_skybox_name = "dawn"};
  const struct swat3_camera cameras[] = {
    {.fov_y_deg=90}, {.fov_y_deg=90,.yaw_rad=3.14159265f},
    {.fov_y_deg=90,.yaw_rad=-1.57079633f}, {.fov_y_deg=90,.yaw_rad=1.57079633f},
    {.fov_y_deg=90,.pitch_rad=1.57079633f}, {.fov_y_deg=90,.pitch_rad=-1.57079633f}
  };
  const size_t center = 32 * 65 + 32;
  for (size_t i = 0; i < sizeof cameras / sizeof cameras[0]; i++) {
    swat3_canvas_draw_scn(&canvas, &cameras[i], &scene, NULL, 0, cache);
    CHECK(canvas.fb[center] == colors[i] && canvas.zb[center] == 0);
  }
  struct swat3_camera translated = cameras[0];
  translated.pos = (struct swat3_vec3){42, 91, -321};
  swat3_canvas_draw_scn(&canvas, &translated, &scene, NULL, 0, cache);
  CHECK(canvas.fb[center] == colors[0] && cache->count == 0);
  canvas.skybox_name = "LATE";
  swat3_canvas_draw_scn(&canvas, &cameras[0], &scene, NULL, 0, cache);
  CHECK(canvas.fb[center] == second[0]);
  canvas.skybox_name = "partial";
  swat3_canvas_draw_scn(&canvas, &cameras[0], &scene, NULL, 0, cache);
  CHECK(canvas.fb[center] == colors[0]);

  struct swat3_vec3 vertices[] = {{10,-2,2}, {10,-2,-2}, {10,2,-2}, {10,2,2}};
  struct swat3_vec2 uv[4] = {{0}};
  uint32_t indices[] = {0,1,2,3};
  const uint8_t baked[] = {40, 201, 60};
  struct swat3_scn_poly panel = {
    .tex_name = "fixture/panel", .alpha = 255, .num_verts = 4, .lmap_w = 1, .lmap_h = 1, .lightmap_rgb = baked
  };
  scene.npolys = 1; scene.nverts = 4; scene.ncorners = 4;
  scene.polys = &panel; scene.verts = vertices; scene.indices = indices; scene.uvs = uv;
  swat3_canvas_draw_scn(&canvas, &cameras[0], &scene, NULL, 0, cache);
  CHECK(canvas.fb[center] == 0x28c93cffu && fabsf(canvas.zb[center] - .1f) < 1e-6f);
  CHECK(canvas.fb[32 * 65] == colors[0] && canvas.zb[32 * 65] == 0);
  panel.alpha = 128;
  swat3_canvas_draw_scn(&canvas, &cameras[0], &scene, NULL, 0, cache);
  CHECK(canvas.fb[center] == 0x936d2fffu && canvas.zb[center] == 0.f);
  panel.alpha = 255;
  scene.npolys = 0;
  /* Two openings share a single view. The right ray crosses a second
   * aperture after passing through a room with no assigned sky. */
  const uint32_t night[] = {0xa3406affu,0xa3406affu,0xa3406affu,0xa3406affu,0xa3406affu,0xa3406affu};
  CHECK(!make_test_sky(root, "night", night));
  const char *names[] = {"dawn", "late", NULL, "night", "partial"};
  struct swat3_scn_portal portals[] = {
    {.cell_a=0, .cell_b=1, .normal={-1,0,0}, .has_aperture=1,
     .aperture={{10,0,1},{10,4,6},{10,0,11},{10,-4,6}}},
    {.cell_a=0, .cell_b=2, .normal={-1,0,0}, .has_aperture=1,
     .aperture={{10,-4,-10},{10,4,-10},{10,4,-3},{10,-4,-3}}},
    {.cell_a=2, .cell_b=3, .normal={-1,0,0}, .has_aperture=1,
     .aperture={{20,-4,-9},{20,4,-9},{20,4,-15},{20,-4,-15}}},
    {.cell_a=0, .cell_b=4, .normal={-1,0,0}, .has_aperture=1,
     .aperture={{8,-3,-1},{8,3,-1},{8,3,1},{8,-3,1}}}
  };
  scene.compiled_portals = portals;
  scene.ncompiled_portals = sizeof portals / sizeof portals[0];
  scene.ncompiled_cells = sizeof names / sizeof names[0];
  scene.compiled_cell_skies = names;
  canvas.skybox_name = "dawn";
  canvas.skybox_cell = 1;
  const size_t left = 32 * 65 + 12, right = 32 * 65 + 52;
  const size_t corner = 22 * 65 + 4;
  swat3_canvas_draw_scn(&canvas, &cameras[0], &scene, NULL, 0, cache);
  CHECK(canvas.fb[left] == second[0] && canvas.fb[right] == night[0]);
  CHECK(canvas.fb[center] == colors[0] && canvas.fb[corner] == colors[0]);
  CHECK(canvas.zb[left] == 0 && canvas.zb[right] == 0);

  struct swat3_camera reversed = cameras[1];
  reversed.pos = (struct swat3_vec3){12, 0, 6};
  canvas.skybox_name = "late";
  canvas.skybox_cell = 2;
  swat3_canvas_draw_scn(&canvas, &reversed, &scene, NULL, 0, cache);
  CHECK(canvas.fb[center] == colors[1] && canvas.zb[center] == 0);
  canvas.skybox_name = "dawn";
  canvas.skybox_cell = 1;

  /* The closed side of this aperture retains the door/panel color. */
  for (size_t i = 0; i < sizeof vertices / sizeof vertices[0]; i++) {
    vertices[i].x = 5;
    vertices[i].z = 3 + .5f * vertices[i].z;
  }
  scene.npolys = 1;
  swat3_canvas_draw_scn(&canvas, &cameras[0], &scene, NULL, 0, cache);
  CHECK(canvas.fb[left] == 0x28c93cffu && fabsf(canvas.zb[left] - .2f) < 1e-6f);
  CHECK(canvas.fb[right] == night[0] && canvas.zb[right] == 0);
  scene.npolys = 0;

  /* A disconnected eye, such as a view outside the compiled room set,
   * continues to use the ordinary camera fallback. */
  canvas.skybox_cell = 0;
  swat3_canvas_draw_scn(&canvas, &cameras[0], &scene, NULL, 0, cache);
  CHECK(canvas.fb[left] == colors[0] && canvas.fb[right] == colors[0]);
  canvas.skybox_name = "partial";
  scene.compiled_cell_skies = NULL;
  scene.ncompiled_portals = 0;

  swat3_tex_cache_use_map(cache, "Valley");
  scene.default_skybox_name = NULL;
  swat3_canvas_draw_scn(&canvas, &cameras[0], &scene, NULL, 0, cache);
  CHECK(canvas.fb[center] != colors[0] && canvas.fb[center] != second[0]);
  swat3_canvas_free(&canvas);
  swat3_tex_cache_free(cache);
  free(cache);
  swat3_vfs_destroy(vfs);

  static const char *const labels[] = {"fr", "bk", "rt", "lf", "up", "dn"};
  static const char *const boxes[] = {"dawn", "late", "night"};
  for (size_t n = 0; n < sizeof boxes / sizeof boxes[0]; n++) {
    for (size_t s = 0; s < sizeof labels / sizeof labels[0]; s++) {
      snprintf(path, sizeof path, "%s/mission/textures/skybox/%s_%s.tga", root, boxes[n], labels[s]);
      CHECK(!unlink(path));
    }
  }
  snprintf(path, sizeof path, "%s/mission/textures/skybox/partial_fr.tga", root);
  CHECK(!unlink(path));
  for (size_t i = sizeof paths / sizeof paths[0]; i > 0; i--) {
    snprintf(path, sizeof path, "%s/%s", root, paths[i - 1]);
    CHECK(!rmdir(path));
  }
  CHECK(!rmdir(root));
  return 0;
}

static int test_translucent_bsp(void)
{
  char root[1024], path[1200];
  const char *tmp = getenv("TMPDIR");
  snprintf(root, sizeof root, "%s/swat3_glass_XXXXXX", tmp ? tmp : ".");
  CHECK(mkdtemp(root));
  snprintf(path, sizeof path, "%s/glass.tga", root);
  const uint8_t glass[] = {
    0,0,2,0,0,0,0,0,0,0,0,0,4,0,1,0,32,40,
    255,255,255,0, 255,255,255,128, 255,255,255,255, 255,255,255,15
  };
  CHECK(!write_sprite_fixture(path, glass, sizeof glass));
  struct swat3_canvas canvas;
  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_tex_cache *textures = calloc(1, sizeof *textures);
  CHECK(vfs && textures && !swat3_vfs_mount_dir(vfs, root) && !swat3_canvas_init(&canvas, 65, 65));
  swat3_tex_cache_init(textures, vfs);
  swat3_tex_cache_use_map(textures, "ColorLab");

  const uint8_t red[] = {255,0,0}, green[] = {0,255,0}, blue[] = {0,0,255};
  struct swat3_vec3 points[] = {
    {8,-3,3}, {8,-3,-3}, {8,3,-3}, {8,3,3},
    {16,-4,4}, {16,-4,-4}, {16,4,-4}, {16,4,4},
    {24,-9,9}, {24,-9,-9}, {24,9,-9}, {24,9,9}
  };
  struct swat3_vec2 uv[12] = {{0}};
  uint32_t indices[] = {0,1,2,3, 4,5,6,7, 8,9,10,11};
  struct swat3_scn_poly faces[] = {
    {.tex_name="fixture/near", .alpha=128, .num_verts=4, .lmap_w=1, .lmap_h=1, .lightmap_rgb=red},
    {.tex_name="fixture/far", .alpha=128, .num_verts=4, .first_corner=4, .lmap_w=1, .lmap_h=1, .lightmap_rgb=green},
    {.tex_name="fixture/back", .alpha=255, .num_verts=4, .first_corner=8, .lmap_w=1, .lmap_h=1, .lightmap_rgb=blue}
  };
  const struct swat3_camera camera = {.fov_y_deg=90};
  struct swat3_scn_submodel near = {.npolys=1, .polys=&faces[0], .nverts=12,
    .verts=points, .ncorners=12, .indices=indices, .uvs=uv};
  struct swat3_scn scene = {.npolys=2, .polys=&faces[1], .nverts=12, .verts=points,
    .ncorners=12, .indices=indices, .uvs=uv,
    .nsubmodels=1, .submodels=&near};
  const size_t center = 32 * 65 + 32;
  canvas.gpu_revision = 1;
  for (unsigned warm = 0; warm < 3; warm++) {
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    CHECK(canvas.fb[center] == 0x803f3fffu && fabsf(canvas.zb[center] - 1.f / 24.f) < 1e-6f);
  }
  const struct swat3_submodel_xfm turn = {.hinge={8,0,0}, .yaw_deg=90};
  swat3_canvas_draw_scn(&canvas, &camera, &scene, &turn, 1, textures);
  CHECK(canvas.fb[center] == 0x00807fffu && fabsf(canvas.zb[center] - 1.f / 24.f) < 1e-6f);

  struct swat3_vtx3d actor[] = {
    {{12,-1,1}, 0,0,0xffff00ffu}, {{12,-1,-1}, 0,0,0xffff00ffu},
    {{12,1,-1}, 0,0,0xffff00ffu}, {{12,1,1}, 0,0,0xffff00ffu}
  };
  swat3_canvas_draw_scn_opaque(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK(canvas.fb[center] == 0x0000ffffu);
  swat3_canvas_draw_poly3d(&canvas, &camera, actor, 4, NULL, 1);
  swat3_canvas_draw_scn_translucent(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK(canvas.fb[center] == 0xff7f00ffu && fabsf(canvas.zb[center] - 1.f / 12.f) < 1e-6f);
  for (size_t i = 0; i < 4; i++) actor[i].pos.x = 6;
  swat3_canvas_draw_scn_opaque(&canvas, &camera, &scene, NULL, 0, textures);
  swat3_canvas_draw_poly3d(&canvas, &camera, actor, 4, NULL, 1);
  swat3_canvas_draw_scn_translucent(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK(canvas.fb[center] == 0xffff00ffu && fabsf(canvas.zb[center] - 1.f / 6.f) < 1e-6f);

  canvas.gpu_revision = 0;
  scene.nsubmodels = 0;
  strcpy(faces[1].tex_name, "glass");
  faces[1].alpha = 255;
  faces[1].lightmap_rgb = red;
  const uint32_t samples[] = {0x0000ffffu, 0x80007fffu, 0xff0000ffu, 0x0000ffffu};
  for (size_t texel = 0; texel < 4; texel++) {
    for (size_t j = 4; j < 8; j++) uv[j].u = (texel + .5f) / 4.f;
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    CHECK(canvas.fb[center] == samples[texel]);
    CHECK(fabsf(canvas.zb[center] - (texel == 2 ? 1.f / 16.f : 1.f / 24.f)) < 1e-6f);
  }
  for (size_t j = 4; j < 8; j++) uv[j].u = .375f;
  faces[1].alpha = 128;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK(canvas.fb[center] == 0x4000bfffu && fabsf(canvas.zb[center] - 1.f / 24.f) < 1e-6f);

  for (size_t j = 4; j < 8; j++) uv[j].u = .625f;
  faces[1].alpha = 5;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK(canvas.fb[center] == 0x0500faffu && fabsf(canvas.zb[center] - 1.f / 24.f) < 1e-6f);

  for (size_t j = 4; j < 8; j++) uv[j].u = .375f;
  faces[1].flags = SWAT3_SCN_SURFACE_REFLECTIVE;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK(canvas.fb[center] == 0xff0000ffu && fabsf(canvas.zb[center] - 1.f / 16.f) < 1e-6f);

  faces[1].flags = 0;
  faces[1].alpha = 1;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK(canvas.fb[center] == 0x0000ffffu);

  /* A stationary animated pane can change while opaque depth and color
   * underneath it remain identical. Its blend must follow the phase. */
  canvas.gpu_revision = 2;
  faces[1].alpha = 255;
  faces[1].flowing = 1;
  scene.texture_flow_rate = 1.f;
  for (unsigned warm = 0; warm < 3; warm++) {
    swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
    CHECK(canvas.fb[center] == 0x80007fffu && fabsf(canvas.zb[center] - 1.f / 24.f) < 1e-6f);
  }
  canvas.scene_tick = 15;
  swat3_canvas_draw_scn(&canvas, &camera, &scene, NULL, 0, textures);
  CHECK(canvas.fb[center] == 0x0000ffffu && fabsf(canvas.zb[center] - 1.f / 24.f) < 1e-6f);

  swat3_canvas_free(&canvas);
  swat3_tex_cache_free(textures);
  free(textures);
  swat3_vfs_destroy(vfs);
  CHECK(!unlink(path) && !rmdir(root));
  return 0;
}

static int test_scene_sprite_animation(void)
{
  static const char *const dirs[] = {
    "SWATDATA", "SWATDATA/Data", "SWATDATA/Data/Global", "SWATDATA/Textures", "SWATDATA/Textures/GlobalSprites"
  };
  static const char *const files[] = {
    "SWATDATA/Data/Global/Sprites.dat", "SWATDATA/Textures/GlobalSprites/pulse0.tga",
    "SWATDATA/Textures/GlobalSprites/pulse1.tga", "SWATDATA/Textures/GlobalSprites/marker0.tga",
    "SWATDATA/Textures/GlobalSprites/marker1.tga"
  };
  static const char sprites[] = "Sprites\n{\n loop pulse 2 upright .2 1 36 36 0 255 normal\n"
                                " once pulse 2 xform .2 0 36 36 0 255 normal\n"
                                " cross marker 2 volume_c2 .2 1 36 36 0 255 blend\n"
                                " tripod marker 2 volume_c3 .2 1 36 36 0 255 normal\n}\n";
  uint8_t tga[22] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 32, 40, 0, 0, 255, 255};
  char root[1024], path[1200];
  const char *tmp = getenv("TMPDIR");
  snprintf(root, sizeof root, "%s/swat3_sprite_XXXXXX", tmp ? tmp : ".");
  CHECK(mkdtemp(root));
  for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
    snprintf(path, sizeof path, "%s/%s", root, dirs[i]);
    CHECK(!mkdir(path, 0700));
  }
  snprintf(path, sizeof path, "%s/%s", root, files[0]);
  CHECK(!write_sprite_fixture(path, sprites, sizeof sprites - 1));
  snprintf(path, sizeof path, "%s/%s", root, files[1]);
  CHECK(!write_sprite_fixture(path, tga, sizeof tga));
  tga[19] = 255;
  tga[20] = 0;
  snprintf(path, sizeof path, "%s/%s", root, files[2]);
  CHECK(!write_sprite_fixture(path, tga, sizeof tga));

  tga[21] = 96;
  snprintf(path, sizeof path, "%s/%s", root, files[4]);
  CHECK(!write_sprite_fixture(path, tga, sizeof tga));
  tga[19] = 0;
  tga[20] = 255;
  snprintf(path, sizeof path, "%s/%s", root, files[3]);
  CHECK(!write_sprite_fixture(path, tga, sizeof tga));

  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_tex_cache *cache = calloc(1, sizeof *cache);
  CHECK(vfs && cache && !swat3_vfs_mount_dir(vfs, root));
  swat3_tex_cache_init(cache, vfs);
  struct swat3_canvas canvas;
  CHECK(!swat3_canvas_init(&canvas, 80, 80));
  const struct swat3_camera camera = {.fov_y_deg = 60};
  struct swat3_scn_kv kv[] = {
    {.key = "classname", .val = "SpriteEnt"}, {.key = "sprite", .val = "LOOP"},
    {.key = "origin", .val = "100 0 0"}, {.key = "classname", .val = "spriteent"},
    {.key = "sprite", .val = "once"}, {.key = "origin", .val = "75 0 0"},
    {.key = "visible", .val = "0"}
  };
  struct swat3_scn_entity entities[] = {{.kv = kv, .nkv = 3}, {.kv = kv + 3, .nkv = 4}};
  const struct swat3_scn scene = {.entities = entities, .nentities = 2};
  const size_t center = 40 * 80 + 40;
  const uint64_t ticks[] = {0, 9, 14, 2};
  const uint32_t colors[] = {0xff0000ffu, 0x00ff00ffu, 0xff0000ffu, 0xff0000ffu};
  for (size_t i = 0; i < sizeof ticks / sizeof ticks[0]; i++) {
    swat3_canvas_clear(&canvas, 0x102030ffu);
    CHECK(swat3_canvas_draw_scene_sprites(&canvas, &camera, &scene, "", 1, ticks[i], NULL, cache) == 1);
    const uint32_t pixel = canvas.fb[center];
    CHECK(abs((int)(pixel >> 24) - (int)(colors[i] >> 24)) <= 1);
    CHECK(abs((int)((pixel >> 16) & 255) - (int)((colors[i] >> 16) & 255)) <= 1);
    CHECK(canvas.zb[center] == 0);
  }

  kv[1].val = "once";
  swat3_canvas_clear(&canvas, 0x102030ffu);
  CHECK(swat3_canvas_draw_scene_sprites(&canvas, &camera, &scene, "", 2, 30, NULL, cache) == 1);
  CHECK(((canvas.fb[center] >> 16) & 255) >= 254);
  swat3_canvas_clear(&canvas, 0x102030ffu);
  canvas.zb[center] = 1.f / 25.f;
  swat3_canvas_draw_scene_sprites(&canvas, &camera, &scene, "", 2, 30, NULL, cache);
  CHECK(canvas.fb[center] == 0x102030ffu && canvas.zb[center] == 1.f / 25.f);

  struct swat3_scn_kv volume[] = {
    {.key = "classname", .val = "SpriteEnt"}, {.key = "sprite", .val = "cross"},
    {.key = "origin", .val = "100 0 0"}, {.key = "angle", .val = "0"}
  };
  struct swat3_scn_entity volume_ent = {.kv = volume, .nkv = sizeof volume / sizeof volume[0]};
  const struct swat3_scn volume_scene = {.entities = &volume_ent, .nentities = 1};
  const float diagonal = .7853981634f;
  const struct swat3_camera side = {
    .pos = {100.f - 100.f * cosf(diagonal), 0, -100.f * sinf(diagonal)},
    .yaw_rad = diagonal, .fov_y_deg = 60
  };
  static const struct {
    const char *id, *angle;
    unsigned diagonal_view, red, green;
    uint64_t tick;
  } volume_steps[] = {
    {"cross", "0", 0, 96, 0, 0},
    {"cross", "0", 1, 156, 0, 0},
    {"cross", "45", 1, 96, 0, 0},
    {"tripod", "0", 0, 193, 0, 0},
    {"tripod", "0", 0, 0, 193, 9},
    {"tripod", "0", 0, 193, 0, 14}
  };
  for (size_t i = 0; i < sizeof volume_steps / sizeof volume_steps[0]; i++) {
    volume[1].val = volume_steps[i].id;
    volume[3].val = volume_steps[i].angle;
    const struct swat3_camera *view = volume_steps[i].diagonal_view ? &side : &camera;
    swat3_canvas_clear(&canvas, 0x000000ffu);
    CHECK(swat3_canvas_draw_scene_sprites(&canvas, view, &volume_scene, "", 3 + i,
                                         volume_steps[i].tick, NULL, cache) == 1);
    const uint32_t pixel = canvas.fb[center];
    CHECK(abs((int)(pixel >> 24) - (int)volume_steps[i].red) <= 3);
    CHECK(abs((int)((pixel >> 16) & 255) - (int)volume_steps[i].green) <= 3);
    CHECK(canvas.zb[center] == 0);
  }
  swat3_canvas_clear(&canvas, 0x000000ffu);
  canvas.zb[center] = 1.f / 25.f;
  swat3_canvas_draw_scene_sprites(&canvas, &camera, &volume_scene, "", 20, 0, NULL, cache);
  CHECK(canvas.fb[center] == 0x000000ffu && canvas.zb[center] == 1.f / 25.f);

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_audio *audio = swat3_audio_create(vfs);
  CHECK(sim && audio && !swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));
  struct swat3_scn_kv placement[] = {
    {.key = "classname", .val = "SpriteEnt"}, {.key = "sprite", .val = "once"},
    {.key = "targetname", .val = "Lamp"}, {.key = "origin", .val = "100 0 0"},
    {.key = "angle", .val = "0"}, {.key = "visible", .val = "0"}
  };
  struct swat3_scn_kv startup[] = {
    {.key = "classname", .val = "Info_Trigger"}, {.key = "state", .val = "1"},
    {.key = "TriggerDelay", .val = ".1"}, {.key = "target", .val = "lamp=show"}
  };
  struct swat3_scn_kv swtch[] = {
    {.key = "classname", .val = "Trigger_Switch"}, {.key = "spawnflags", .val = "16"},
    {.key = "Switch", .val = "0"}, {.key = "Target", .val = "lamb=hide, LAMP=(setSprite LOOP), driver"},
    {.key = "Target2", .val = "lamp=hide, lamp=(setsprite unclosed"}
  };
  struct swat3_scn_kv chained[] = {
    {.key = "classname", .val = "Info_Trigger"}, {.key = "targetname", .val = "driver"},
    {.key = "target", .val = "lamp=(setsprite once extra), lamp=show"}
  };
  struct swat3_scn_kv delayed[] = {
    {.key = "classname", .val = "Info_Trigger"}, {.key = "state", .val = "1"},
    {.key = "TriggerDelay", .val = "1"}, {.key = "target", .val = "marker=show"}
  };
  struct swat3_scn_kv marker[] = {
    {.key = "classname", .val = "SpriteEnt"}, {.key = "sprite", .val = "once"},
    {.key = "targetname", .val = "Marker"}, {.key = "origin", .val = "100 10000 0"},
    {.key = "visible", .val = "0"}
  };
  struct swat3_scn_entity scripted[] = {
    {.model_idx = -1, .kv = placement, .nkv = sizeof placement / sizeof placement[0]},
    {.model_idx = -1, .kv = startup, .nkv = sizeof startup / sizeof startup[0]},
    {.model_idx = 1, .kv = swtch, .nkv = sizeof swtch / sizeof swtch[0]},
    {.model_idx = -1, .kv = chained, .nkv = sizeof chained / sizeof chained[0]},
    {.model_idx = -1, .kv = delayed, .nkv = sizeof delayed / sizeof delayed[0]},
    {.model_idx = -1, .kv = marker, .nkv = sizeof marker / sizeof marker[0]}
  };
  struct swat3_scn_submodel bounds = {.bmin = {40, 0, -10}, .bmax = {50, 100, 10}};
  const struct swat3_scn saved_scn = sim->scn;
  sim->scn = (struct swat3_scn){.entities = scripted, .nentities = sizeof scripted / sizeof scripted[0],
                               .submodels = &bounds, .nsubmodels = 1};
  sim->scene_sink = swat3_audio_scene_event;
  sim->scene_ready = swat3_audio_scene_ready;
  sim->scene_ctx = audio;
  sim->loaded = 1;
  sim->player.pos = (struct swat3_vec3){0};
  sim->player.yaw_rad = sim->player.pitch_rad = 0;
  static const struct { uint64_t tick; int use; size_t drawn; uint32_t color; } steps[] = {
    {0, 0, 0, 0x102030ffu},
    {2, 0, 0, 0x102030ffu},
    {3, 0, 1, 0xff0000ffu},
    {20, 1, 1, 0xff0000ffu},
    {29, 0, 1, 0x00ff00ffu},
    {30, 1, 0, 0x102030ffu},
    {31, 1, 1, 0xff0000ffu},
    {40, 0, 1, 0x00ff00ffu},
    {0, 0, 0, 0x102030ffu},
    {3, 0, 1, 0xff0000ffu}
  };
  struct swat3_audio *joining = swat3_audio_create(vfs);
  struct swat3_scene_checkpoint *checkpoint = malloc(sizeof *checkpoint);
  CHECK(joining && checkpoint);
  size_t checkpoint_len = 0;
  for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++) {
    sim->tick = steps[i].tick;
    if (steps[i].use)
      swat3_sim_use_interact(sim);
    swat3_audio_update(audio, sim, 1, 0);
    const struct swat3_scene_sprite_state *state = swat3_audio_sprite_state(audio, sim);
    CHECK(state);
    if (sim->tick == 29) {
      checkpoint_len = swat3_audio_export_scene(audio, sim, checkpoint);
      CHECK(checkpoint_len > 0 && checkpoint_len < sizeof *checkpoint);
      CHECK(swat3_audio_import_scene(joining, sim, checkpoint, checkpoint_len - 1) != 0);
      marker[2].val = "different map";
      CHECK(swat3_audio_import_scene(joining, sim, checkpoint, checkpoint_len) != 0);
      marker[2].val = "Marker";
      CHECK(!swat3_audio_import_scene(joining, sim, checkpoint, checkpoint_len));
      CHECK(swat3_audio_scene_ready(joining, 2, SWAT3_AUDIO_USE, sim->tick));
      struct swat3_scene_checkpoint_entry *lamp = &checkpoint->entries[checkpoint->ntriggers];
      const uint16_t offset = lamp->offset;
      lamp->offset = UINT16_MAX;
      CHECK(swat3_audio_import_scene(joining, sim, checkpoint, checkpoint_len) != 0);
      lamp->offset = offset;
    } else if (sim->tick > 29) {
      if (steps[i].use)
        swat3_audio_activate(joining, 2, SWAT3_AUDIO_USE);
      swat3_audio_update(joining, sim, 1, 0);
    }
    if (sim->tick >= 29) {
      const struct swat3_scene_sprite_state *remote = swat3_audio_sprite_state(joining, sim);
      CHECK(remote && remote[0].visible == state[0].visible &&
            remote[0].changed_tick == state[0].changed_tick && remote[0].replacement_len == 4 &&
            !strncasecmp(remote[0].replacement, "loop", 4));
      CHECK(state[5].visible == (sim->tick >= 30));
      CHECK(remote[5].visible == state[5].visible);
      swat3_canvas_clear(&canvas, 0x102030ffu);
      CHECK(swat3_canvas_draw_scene_sprites(&canvas, &camera, &sim->scn, "", sim->scene_generation,
                                           sim->tick, remote, cache) == steps[i].drawn);
      CHECK(abs((int)((canvas.fb[center] >> 16) & 255) - (int)((steps[i].color >> 16) & 255)) <= 1);
    }
    swat3_canvas_clear(&canvas, 0x102030ffu);
    CHECK(swat3_canvas_draw_scene_sprites(&canvas, &camera, &sim->scn, "", sim->scene_generation,
                                         sim->tick, state, cache) == steps[i].drawn);
    const uint32_t pixel = canvas.fb[center];
    for (unsigned shift = 8; shift <= 24; shift += 8)
      CHECK(abs((int)((pixel >> shift) & 255) - (int)((steps[i].color >> shift) & 255)) <= 1);
    CHECK(canvas.zb[center] == 0);
  }
  sim->scene_generation++;
  CHECK(swat3_audio_sprite_state(audio, sim) == NULL);
  swtch[2].val = "1";
  swtch[4].val = " lamp ";
  swat3_audio_update(audio, sim, 1, 0);
  CHECK(swat3_audio_sprite_state(audio, sim)[0].visible == 0);
  sim->tick += 3;
  swat3_audio_update(audio, sim, 1, 0);
  CHECK(swat3_audio_sprite_state(audio, sim)[0].visible == 1);
  sim->tick++;
  swat3_sim_use_interact(sim);
  swat3_audio_update(audio, sim, 1, 0);
  CHECK(swat3_audio_sprite_state(audio, sim)[0].visible == 0);
  swat3_audio_destroy(audio);
  swat3_audio_destroy(joining);
  free(checkpoint);
  sim->scn = saved_scn;
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_canvas_free(&canvas);
  swat3_tex_cache_free(cache);
  free(cache);
  swat3_vfs_destroy(vfs);
  for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
    snprintf(path, sizeof path, "%s/%s", root, files[i]);
    CHECK(!unlink(path));
  }
  for (size_t i = sizeof dirs / sizeof dirs[0]; i > 0; i--) {
    snprintf(path, sizeof path, "%s/%s", root, dirs[i - 1]);
    CHECK(!rmdir(path));
  }
  CHECK(!rmdir(root));
  return 0;
}

static int test_campaign_texture_cache(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_ui *ui = calloc(1, sizeof *ui);
  struct swat3_tex_cache *cache = calloc(1, sizeof *cache);
  struct swat3_canvas canvas;
  struct swat3_settings settings;
  CHECK(sim && ui && cache);
  CHECK(!swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));
  CHECK(!swat3_canvas_init(&canvas, 160, 120));
  swat3_ui_init(ui);
  swat3_settings_defaults(&settings);
  swat3_tex_cache_init(cache, NULL);
  ui->screen = SWAT3_UI_IN_GAME;
  sim->loaded = 1;
  swat3_ui_render_world(ui, sim, &settings, &canvas, NULL, cache, NULL);

  for (unsigned i = 0; i < SWAT3_TEX_CACHE_MAX; i++) {
    char name[32];
    snprintf(name, sizeof name, "first-map-%u", i);
    CHECK(swat3_tex_cache_get(cache, name, 0));
  }
  CHECK(cache->count == SWAT3_TEX_CACHE_MAX);
  CHECK(!swat3_tex_cache_get(cache, "uncached-material", 0));

  ui->screen = SWAT3_UI_MISSION_MENU;
  swat3_ui_render_world(ui, sim, &settings, &canvas, NULL, cache, NULL);
  CHECK(cache->count == SWAT3_TEX_CACHE_MAX);
  ui->screen = SWAT3_UI_IN_GAME;
  sim->scene_generation++;
  swat3_ui_render_world(ui, sim, &settings, &canvas, NULL, cache, NULL);
  CHECK(cache->count == SWAT3_TEX_CACHE_MAX);

  snprintf(sim->missions[0].map_name, sizeof sim->missions[0].map_name, "next-map");
  sim->scene_generation++;
  swat3_ui_render_world(ui, sim, &settings, &canvas, NULL, cache, NULL);
  CHECK(cache->count < SWAT3_TEX_CACHE_MAX);
  CHECK(swat3_tex_cache_get(cache, "uncached-material", 0));

  swat3_tex_cache_free(cache);
  swat3_canvas_free(&canvas);
  swat3_sim_shutdown(sim);
  free(cache);
  free(ui);
  free(sim);
  return 0;
}

static int test_sa_probes(void)
{
  /* 3-room graph: Room A (0) --[door 0]--> Hall (1) --[open portal]--> Room B (2) */
  struct swat3_sa_world sa;
  swat3_sa_init(&sa);
  int ca = swat3_sa_add_cell(&sa, "room_a", v3(0,0,0),   v3(100,96,100), 0.8f, 25.f, 0.3f);
  int ch = swat3_sa_add_cell(&sa, "hall",   v3(100,0,0), v3(200,96,100), 0.5f, 25.f, 0.4f);
  int cb = swat3_sa_add_cell(&sa, "room_b", v3(200,0,0), v3(300,96,100), 0.1f, 25.f, 0.6f);
  CHECK(ca == 0 && ch == 1 && cb == 2);
  CHECK(swat3_sa_add_portal(&sa, ca, ch, 0, 1.0f, v3(100, 48, 50)) >= 0);
  CHECK(swat3_sa_add_portal(&sa, ch, cb, 1, 1.0f, v3(200, 48, 50)) >= 0);

  /* SA-P01 & SA-P02: Open vs Closed Door attenuation + live toggle */
  struct swat3_sa_hearing h_open, h_closed;
  swat3_sa_propagate(&sa, SWAT3_SA_GUNSHOT_UNSUPPRESSED, v3(50,48,50), v3(150,48,50), 0, &h_open);
  swat3_sa_set_door_open(&sa, 0, 0.0f);
  swat3_sa_propagate(&sa, SWAT3_SA_GUNSHOT_UNSUPPRESSED, v3(50,48,50), v3(150,48,50), 0, &h_closed);
  CHECK(h_open.heard && h_closed.heard);
  CHECK(h_closed.perceived_db < h_open.perceived_db - 8.0f);
  CHECK(h_closed.lowpass_cutoff < h_open.lowpass_cutoff);

  /* SA-P03: Suppressed MP5SD strictly quieter than unsuppressed M4A1 */
  swat3_sa_set_door_open(&sa, 0, 1.0f);
  struct swat3_sa_hearing h_supp, h_unsupp;
  swat3_sa_propagate(&sa, SWAT3_SA_GUNSHOT_UNSUPPRESSED, v3(50,48,50), v3(250,48,50), 0, &h_unsupp);
  swat3_sa_propagate(&sa, SWAT3_SA_GUNSHOT_SUPPRESSED,   v3(50,48,50), v3(250,48,50), 0, &h_supp);
  CHECK(h_supp.perceived_db < h_unsupp.perceived_db - 20.0f);

  /* SA-P04: Stealth walk quieter than run across closed door */
  swat3_sa_set_door_open(&sa, 0, 0.0f);
  struct swat3_sa_hearing h_run, h_stealth;
  swat3_sa_propagate(&sa, SWAT3_SA_FOOTSTEP_RUN,     v3(80,48,50), v3(120,48,50), 0, &h_run);
  swat3_sa_propagate(&sa, SWAT3_SA_FOOTSTEP_STEALTH, v3(80,48,50), v3(120,48,50), 0, &h_stealth);
  CHECK(h_run.heard == 1 && h_stealth.heard == 0);

  /* SA-P05 & SA-P07: Multi-hop corridor routing & portal arrival direction */
  swat3_sa_set_door_open(&sa, 0, 1.0f);
  struct swat3_sa_hearing h_far;
  swat3_sa_propagate(&sa, SWAT3_SA_GUNSHOT_UNSUPPRESSED, v3(50,48,10), v3(250,48,90), 0, &h_far);
  CHECK(h_far.heard && h_far.hops == 2);
  /* Listener at (250,48,90) hears arrival from portal (200,48,50) -> arrival_dir.x < 0 */
  CHECK(h_far.arrival_dir.x < -0.3f);

  /* SA-P06: Element radio reaches squad across closed rooms with zero occlusion */
  swat3_sa_set_door_open(&sa, 0, 0.0f);
  swat3_sa_set_door_open(&sa, 1, 0.0f);
  struct swat3_sa_hearing h_radio;
  swat3_sa_propagate(&sa, SWAT3_SA_RADIO, v3(20,48,50), v3(280,48,50), 1, &h_radio);
  CHECK(h_radio.heard && h_radio.lowpass_cutoff >= 0.95f);

  /* SA-P08: Dark room (room_b light=0.1) sight requires flashlight at medium range */
  int see_dark = swat3_sa_can_see(&sa, NULL, v3(280,48,50), 3.1415926f, 100.f, v3(210,48,50), 0);
  int see_lit  = swat3_sa_can_see(&sa, NULL, v3(280,48,50), 3.1415926f, 100.f, v3(210,48,50), 1);
  CHECK(see_dark == 0 && see_lit == 1);

  /* Closed door between room_a (0) and hall (1) blocks AI sight until opened */
  swat3_sa_set_door_open(&sa, 0, 0.0f);
  CHECK(swat3_sa_can_see(&sa, NULL, v3(50,48,50), 0.0f, 100.f, v3(150,48,50), 1) == 0);
  swat3_sa_set_door_open(&sa, 0, 1.0f);
  CHECK(swat3_sa_can_see(&sa, NULL, v3(50,48,50), 0.0f, 100.f, v3(150,48,50), 1) == 1);


  /* SA-P10: 16-voice spatial mixer produces filtered stereo samples */
  int16_t raw_tone[256];
  for (int i = 0; i < 256; i++)
    raw_tone[i] = (i & 4) ? 12000 : -12000;
  struct swat3_pcm clip = { 22050, 256, raw_tone };
  swat3_sa_set_door_open(&sa, 0, 1.0f);
  swat3_sa_set_door_open(&sa, 1, 1.0f);
  CHECK(swat3_sa_trigger_voice(&sa, &clip, SWAT3_SA_GUNSHOT_UNSUPPRESSED,
                               v3(50,48,50), v3(150,48,50), 0.0f) >= 0);
  int16_t stereo[256];
  memset(stereo, 0, sizeof stereo);
  swat3_sa_mix_stereo(&sa, stereo, 128);
  int non_zero = 0;
  for (int i = 0; i < 256; i++)
    if (stereo[i] != 0) non_zero++;
  CHECK(non_zero > 32);

  return 0;
}

static int test_sim_ai_ui_invariants(void)
{
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  /* Synthetic fallback mission when vfs == NULL */
  CHECK(swat3_sim_load_mission(&sim, "synthetic") == 0);
  CHECK(sim.nnpcs >= 2);

  /* Place a suspect directly along +X from player eye */
  int sidx = -1;
  for (size_t i = 0; i < sim.nnpcs; i++) {
    if (sim.npcs[i].role == SWAT3_ROLE_SUSPECT) {
      sidx = (int)i;
      break;
    }
  }
  CHECK(sidx >= 0);
  sim.player.pos = v3(0.f, 0.f, 0.f);
  sim.npcs[sidx].pos = v3(120.f, 0.f, 0.f);
  sim.npcs[sidx].state = SWAT3_NPC_ENGAGING;
  sim.npcs[sidx].morale = 0.45f;

  /* MASTER-PLAN §4.1: raycast depends strictly on pose, independent of assist */
  int hit_a = -1, hit_b = -1;
  float dist_a = 0.f, dist_b = 0.f;
  CHECK(swat3_sim_raycast_pose(&sim, v3(0.f, 56.f, 0.f), 0.0f, 0.0f, 500.f, &hit_a, &dist_a) == 1);
  CHECK(swat3_sim_raycast_pose(&sim, v3(0.f, 56.f, 0.f), 0.0f, 0.0f, 500.f, &hit_b, &dist_b) == 1);
  CHECK(hit_a == sidx && hit_a == hit_b && fabsf(dist_a - dist_b) < 1e-6f);

  /* Closed door panel at x=60 blocks pose raycast; swung open 90 deg unblocks */
  sim.ndoors = 1;
  memset(&sim.doors[0], 0, sizeof sim.doors[0]);
  sim.doors[0].submodel_idx = -1;
  sim.doors[0].hinge = v3(60.f, 0.f, -24.f);
  sim.doors[0].latch = v3(60.f, 0.f,  24.f);
  sim.doors[0].max_deg = 90.f;
  sim.doors[0].open_deg = 0.f;
  CHECK(swat3_sim_raycast_pose(&sim, v3(0.f, 56.f, 0.f), 0.0f, 0.0f, 500.f, &hit_a, &dist_a) == 0);
  CHECK(fabsf(dist_a - 60.f) < 1.0f);
  sim.doors[0].open_deg = 90.f;
  sim.doors[0].target_deg = 90.f;
  CHECK(swat3_sim_raycast_pose(&sim, v3(0.f, 56.f, 0.f), 0.0f, 0.0f, 500.f, &hit_a, &dist_a) == 1);
  CHECK(hit_a == sidx);

  /* SA-P07 turn sign: gunshot at (0,0,0) turns suspect at (120,0,0) toward -X (cos < -0.9) */
  sim.npcs[sidx].yaw_rad = 0.0f;
  swat3_ai_notify_event(&sim, SWAT3_SA_GUNSHOT_UNSUPPRESSED, v3(0.f, 0.f, 0.f));
  CHECK(cosf(sim.npcs[sidx].yaw_rad) < -0.9f);

  /* Suspect lethality check: player at 4 HP drops to 0 HP and increments officers_down */
  sim.player.health = 4;
  sim.npcs[sidx].state = SWAT3_NPC_ENGAGING;
  sim.npcs[sidx].armed = 1;
  sim.npcs[sidx].morale = 0.9f;
  sim.npcs[sidx].fire_cooldown = 0;
  swat3_ai_step(&sim);
  CHECK(sim.player.health == 0 && sim.score.officers_down >= 1);
  sim.player.health = 100;
  sim.score.officers_down = 0;

  /* Snapshot validation clamps out-of-range enums safely */
  struct swat3_sim_snapshot bad_snap;
  swat3_sim_export_snapshot(&sim, &bad_snap);
  bad_snap.player.kit.active_wpn = 999;
  bad_snap.roe_mode = 77;
  bad_snap.active_cmd = 88;
  bad_snap.doors[0].submodel_idx = 9999;
  CHECK(swat3_sim_import_snapshot(&sim, &bad_snap) == 0);
  CHECK(sim.player.kit.active_wpn == sim.weapons.primary);
  CHECK(sim.roe_mode == SWAT3_ROE_STEALTH);
  CHECK(sim.active_cmd == SWAT3_CMD_FALL_IN);
  CHECK(sim.doors[0].submodel_idx == -1);


  /* SA-P09: Flashbang + Shout Compliance -> SURRENDERING -> Element CUFFED */
  swat3_sim_deploy_flashbang(&sim);
  swat3_sim_shout_compliance(&sim);
  CHECK(sim.npcs[sidx].state == SWAT3_NPC_SURRENDERING);
  swat3_sim_issue_command(&sim, SWAT3_CMD_RESTRAIN_SECURE);
  struct swat3_input_state idle_in;
  memset(&idle_in, 0, sizeof idle_in);
  for (int t = 0; t < 90; t++)
    swat3_sim_step(&sim, &idle_in);
  CHECK(sim.npcs[sidx].state == SWAT3_NPC_CUFFED);
  swat3_sim_compute_score(&sim);
  CHECK(sim.score.suspects_arrested >= 1 && sim.score.total_score >= 50);

  /* D-004: Menus-only touch — works in MAIN_MENU, strictly ignored in IN_GAME */
  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_settings_defaults(&st);
  swat3_ui_init(&ui);
  struct swat3_canvas cv;
  CHECK(swat3_canvas_init(&cv, 320, 240) == 0);
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, NULL);
  swat3_ui_render(&ui, &sim, &st, &cv, &tc);
  CHECK(ui.nbtns > 0);
  /* Tap button 0 in MAIN_MENU -> transitions screen! */
  float bx = ((float)ui.btns[0].x + 5.f) / (float)cv.w;
  float by = ((float)ui.btns[0].y + 5.f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, &sim, &st, bx, by) == 1);
  CHECK(ui.screen != SWAT3_UI_MAIN_MENU);

  /* The briefing viewport must reach the end and reset on mission navigation. */
  char briefing[] = "One\\n\r\nTwo\r\nThree\nFour\nFive\nSix\nSeven\nEight\nLast";
  char *saved_briefing = sim.missions[0].briefing;
  sim.missions[0].briefing = briefing;
  swat3_ui_render(&ui, &sim, &st, &cv, &tc);
  CHECK(ui.briefing_scroll == 0 && ui.briefing_scroll_max == 4);
  CHECK(ui.btns[3].id == 6);
  bx = (ui.btns[3].x + 5.f) / cv.w;
  by = (ui.btns[3].y + 5.f) / cv.h;
  for (int i = 0; i < 5; i++)
    CHECK(swat3_ui_pointer_tap(&ui, &sim, &st, bx, by));
  CHECK(ui.briefing_scroll == ui.briefing_scroll_max);
  swat3_ui_render(&ui, &sim, &st, &cv, &tc);
  struct swat3_canvas expected;
  CHECK(!swat3_canvas_init(&expected, 40, 10));
  swat3_canvas_draw_text(&expected, 0, 0, 1, 0xdde8f5ffu, "Last");
  for (unsigned y = 0; y < expected.h; y++)
    for (unsigned x = 0; x < expected.w; x++)
      if (expected.fb[y * expected.w + x] == 0xdde8f5ffu)
        CHECK(cv.fb[(114 + y) * cv.w + 34 + x] == 0xdde8f5ffu);
  swat3_canvas_free(&expected);
  ui.selected_idx = 1;
  swat3_ui_key_nav(&ui, &sim, &st, 40);
  CHECK(ui.briefing_scroll == 0);
  sim.missions[0].briefing = saved_briefing;

  /* In IN_GAME, pointer_tap MUST return 0 and NOT mutate gameplay! */
  ui.screen = SWAT3_UI_IN_GAME;
  uint64_t tick_before = sim.tick;
  CHECK(swat3_ui_pointer_tap(&ui, &sim, &st, 0.5f, 0.5f) == 0);
  CHECK(sim.tick == tick_before && ui.screen == SWAT3_UI_IN_GAME);

  /* Unsupported media is explicit, resumable by every menu input path,
   * and never executes simulation actions or changes the return screen. */
  const char *movies[] = {"swat_intro.avi", "career_won.avi", "career_lost.avi",
                          "Educ_Movie_Ammo.avi"};
  for (unsigned i=0; i<4; i++) {
    swat3_ui_movie_unavailable(&ui,movies[i],SWAT3_UI_DEBRIEF);
    CHECK(ui.screen==SWAT3_UI_MOVIE_UNAVAILABLE && swat3_ui_in_shell(&ui));
    CHECK(!strcmp(ui.movie_name,movies[i]));
    swat3_ui_render(&ui,&sim,&st,&cv,&tc);
    CHECK(ui.nbtns==1 && ui.btns[0].id==0);
    if (i==0) CHECK(!swat3_ui_key_nav(&ui,&sim,&st,40));
    else if (i==1) CHECK(!swat3_ui_key_nav(&ui,&sim,&st,41));
    else if (i==2) {
      uint32_t actions=123;
      CHECK(swat3_ui_pad_nav(&ui,&sim,&st,SDL_CONTROLLER_BUTTON_A,&actions));
      CHECK(!actions);
    } else {
      bx=(ui.btns[0].x+5.f)/cv.w;by=(ui.btns[0].y+5.f)/cv.h;
      CHECK(swat3_ui_pointer_tap(&ui,&sim,&st,bx,by));
    }
    CHECK(ui.screen==SWAT3_UI_DEBRIEF && sim.tick==tick_before);
  }

  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&cv);
  swat3_sim_shutdown(&sim);
  return 0;
}

static int wait_for_beacon(struct swat3_ui *ui, uint16_t discovery_port,
                           uint32_t now_ms, uint16_t host_port, int *changed)
{
  const struct timespec delay = { .tv_nsec = 1000000 };
  for (int attempt = 0; attempt < 200; attempt++) {
    *changed |= swat3_ui_poll_lan(ui, discovery_port, now_ms);
    size_t count;
    const struct swat3_net_lan_host *seen = swat3_net_lan_hosts(ui->net, &count);
    for (size_t i = 0; i < count; i++) {
      if (seen[i].beacon.tcp_port == host_port && seen[i].last_seen_ms == now_ms)
        return 0;
    }
    nanosleep(&delay, NULL);
  }
  return -1;
}

static int test_lan_browser(void)
{
  const int probe = socket(AF_INET, SOCK_DGRAM, 0);
  CHECK(probe >= 0);
  struct sockaddr_in local = {0};
  local.sin_family = AF_INET;
  local.sin_addr.s_addr = htonl(INADDR_ANY);
  socklen_t local_size = sizeof local;
  CHECK(bind(probe, (struct sockaddr *)&local, sizeof local) == 0);
  CHECK(getsockname(probe, (struct sockaddr *)&local, &local_size) == 0);
  const uint16_t discovery_port = ntohs(local.sin_port);

  struct swat3_net *host = swat3_net_create();
  struct swat3_net *other = swat3_net_create();
  struct swat3_net *client = swat3_net_create();
  CHECK(host && other && client);
  CHECK(swat3_net_host(host, 0, 5, SWAT3_MP_COOP, "synthetic") == 0);
  CHECK(swat3_net_host(other, 0, 5, SWAT3_MP_COOP, "OtherMap") == 0);
  const uint16_t host_port = swat3_net_bound_port(host);
  const uint16_t other_port = swat3_net_bound_port(other);

  struct swat3_ui ui;
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  swat3_ui_init(&ui);
  swat3_ui_set_net(&ui, client);
  ui.screen = SWAT3_UI_MULTIPLAYER;

  /* Drain the first announcement before starting the browser. Delivery of
   * a broadcast can lag behind sendto, including on the local interface. */
  swat3_net_lan_poll(host, 0, discovery_port, 1000);
  struct pollfd first_announcement = {.fd = probe, .events = POLLIN};
  CHECK(poll(&first_announcement, 1, 2000) == 1);
  struct swat3_net_lan_beacon missed;
  CHECK(swat3_net_lan_recv_beacon(probe, &missed, NULL, 0) == 0);
  CHECK(missed.tcp_port == host_port);
  close(probe);
  swat3_ui_poll_lan(&ui, discovery_port, 1999);
  size_t count = 0;
  swat3_net_lan_hosts(client, &count);
  CHECK(count == 0);
  int changed = 0;
  swat3_net_lan_poll(other, 0, discovery_port, 1999);
  CHECK(wait_for_beacon(&ui, discovery_port, 2000, other_port, &changed) == 0 && changed);
  changed = 0;
  swat3_net_lan_poll(host, 0, discovery_port, 2000);
  CHECK(wait_for_beacon(&ui, discovery_port, 2000, host_port, &changed) == 0 && changed);
  const struct swat3_net_lan_host *seen = swat3_net_lan_hosts(client, &count);
  CHECK(count == 2 && seen[0].beacon.tcp_port == other_port && seen[1].beacon.tcp_port == host_port);
  CHECK(!strcmp(seen[1].beacon.map_name, "synthetic"));
  CHECK(seen[1].beacon.cur_players == 1 && seen[1].beacon.max_players == 5);

  struct swat3_canvas canvas;
  CHECK(swat3_canvas_init(&canvas, 640, 320) == 0);
  swat3_ui_render(&ui, &sim, NULL, &canvas, NULL);
  CHECK(ui.nbtns == 6 && strstr(ui.btns[5].label, "synthetic"));
  CHECK(ui.btns[5].y + ui.btns[5].h <= (int)canvas.h);
  for (int i = 0; i < 5; i++)
    swat3_ui_key_nav(&ui, &sim, NULL, SDL_SCANCODE_DOWN);
  CHECK(ui.selected_idx == 5);

  /* Repeated beacons refresh time without duplicating a row. */
  changed = 0;
  swat3_net_lan_poll(host, 0, discovery_port, 3000);
  CHECK(wait_for_beacon(&ui, discovery_port, 3000, host_port, &changed) == 0 && !changed);
  CHECK(swat3_net_lan_hosts(client, &count)[1].beacon.tcp_port == host_port && count == 2);
  swat3_net_disconnect(other);
  swat3_net_lan_poll(other, 0, discovery_port, 6200);
  changed = 0;
  swat3_net_lan_poll(host, 0, discovery_port, 6200);
  CHECK(wait_for_beacon(&ui, discovery_port, 6200, host_port, &changed) == 0 && changed);
  CHECK(swat3_net_lan_hosts(client, &count)[0].beacon.tcp_port == host_port && count == 1);
  CHECK(ui.selected_idx == 4);

  uint32_t actions;
  CHECK(swat3_ui_pad_nav(&ui, &sim, NULL, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(ui.screen == SWAT3_UI_IN_GAME && swat3_net_mode(client) == SWAT3_NET_CLIENT);
  CHECK(swat3_net_bound_port(client) == host_port && !actions);
  swat3_ui_poll_lan(&ui, discovery_port, 6201);
  swat3_net_lan_hosts(client, &count);
  CHECK(count == 0);

  swat3_canvas_free(&canvas);
  swat3_sim_shutdown(&sim);
  swat3_net_destroy(client);
  swat3_net_destroy(other);
  swat3_net_destroy(host);
  return 0;
}

struct net_tick_call {
  struct swat3_net *net;
  uint64_t tick;
  struct swat3_net_frame frame;
  int result;
};

static int SDLCALL run_net_tick(void *args)
{
  struct net_tick_call *call = args;
  const struct swat3_input_state neutral = {0};
  call->result = swat3_net_step_tick(call->net, call->tick, &neutral, 0, &call->frame);
  return 0;
}

static int test_initial_join_waits_for_hello(void)
{
  struct swat3_net *host = swat3_net_create();
  struct swat3_net *ready = swat3_net_create();
  struct swat3_net *starting = swat3_net_create();
  CHECK(host && ready && starting);
  CHECK(!swat3_net_host(host, 0, 3, SWAT3_MP_COOP, "synthetic"));
  const uint16_t port = swat3_net_bound_port(host);
  const struct swat3_input_state neutral = {0};
  struct swat3_net_frame frame;

  CHECK(!swat3_net_join(ready, "127.0.0.1", port));
  CHECK(!swat3_net_client_send(ready, 1, &neutral));
  CHECK(!swat3_net_step_tick(host, 1, &neutral, 0, &frame));
  CHECK(!swat3_net_client_recv(ready, &frame) && frame.active_mask == 3);

  CHECK(!swat3_net_join(starting, "127.0.0.1", port));
  CHECK(!swat3_net_client_send(ready, 2, &neutral));
  CHECK(!swat3_net_step_tick(host, 2, &neutral, 0, &frame) && frame.active_mask == 3);
  CHECK(!swat3_net_client_recv(ready, &frame) && frame.active_mask == 3);
  CHECK(swat3_net_connected_peers(host) == 1);

  SDL_Delay(900);
  CHECK(!swat3_net_client_send(ready, 3, &neutral));
  CHECK(!swat3_net_client_send(starting, 1, &neutral));
  CHECK(!swat3_net_step_tick(host, 3, &neutral, 0, &frame) && frame.active_mask == 7);
  CHECK(!swat3_net_client_recv(starting, &frame) && frame.active_mask == 7 && frame.tickno == 3);
  CHECK(!swat3_net_client_recv(ready, &frame) && frame.active_mask == 7);
  CHECK(swat3_net_assigned_slot(starting) == 2 && swat3_net_connected_peers(host) == 2);
  swat3_net_destroy(starting);
  swat3_net_destroy(ready);
  swat3_net_destroy(host);
  return 0;
}

static int test_cold_join_preserves_peers(void)
{
  struct swat3_net *host = swat3_net_create();
  struct swat3_net *ready = swat3_net_create();
  struct swat3_net *loading = swat3_net_create();
  CHECK(host && ready && loading);
  CHECK(!swat3_net_host(host, 0, 3, SWAT3_MP_COOP, "synthetic"));
  const uint16_t port = swat3_net_bound_port(host);
  const struct swat3_input_state neutral = {0};
  const uint64_t snapshot = 1;
  struct swat3_net_frame frame;
  swat3_net_set_host_snapshot(host, &snapshot, sizeof snapshot);

  CHECK(!swat3_net_join(ready, "127.0.0.1", port));
  CHECK(!swat3_net_client_send(ready, 1, &neutral));
  CHECK(!swat3_net_step_tick(host, 1, &neutral, 0, &frame));
  CHECK(!swat3_net_client_recv(ready, &frame) && frame.active_mask == 3);

  CHECK(!swat3_net_join(loading, "127.0.0.1", port));
  CHECK(!swat3_net_client_send(ready, 2, &neutral));
  CHECK(!swat3_net_client_send(loading, 1, &neutral));
  CHECK(!swat3_net_step_tick(host, 2, &neutral, 0, &frame));
  CHECK(!swat3_net_client_recv(ready, &frame) && frame.active_mask == 7);
  CHECK(!swat3_net_client_recv(loading, &frame) && frame.active_mask == 7);

  struct net_tick_call host_tick = {.net = host, .tick = 3}, ready_tick = {.net = ready, .tick = 3};
  SDL_Thread *host_thread = SDL_CreateThread(run_net_tick, "test-host", &host_tick);
  SDL_Thread *ready_thread = SDL_CreateThread(run_net_tick, "test-peer", &ready_tick);
  CHECK(host_thread && ready_thread);
  SDL_Delay(900); /* A renderer or mission reload can exceed the normal input deadline. */
  const int loaded = swat3_net_step_tick(loading, 3, &neutral, 0, &frame);
  SDL_WaitThread(host_thread, NULL);
  SDL_WaitThread(ready_thread, NULL);
  CHECK(!loaded && !host_tick.result && !ready_tick.result);
  CHECK(frame.active_mask == 7 && host_tick.frame.active_mask == 7 &&
        ready_tick.frame.active_mask == 7);
  swat3_net_destroy(loading);
  swat3_net_destroy(ready);
  swat3_net_destroy(host);
  return 0;
}

static int test_ready_peer_survives_timeouts(void)
{
  struct swat3_net *host = swat3_net_create();
  CHECK(host && !swat3_net_host(host, 0, 4, SWAT3_MP_COOP, "synthetic"));
  const uint16_t port = swat3_net_bound_port(host);
  const struct swat3_input_state neutral = {0};
  struct swat3_net *peers[3];
  for (unsigned i = 0; i < 3; i++) {
    peers[i] = swat3_net_create();
    CHECK(peers[i] && !swat3_net_join(peers[i], "127.0.0.1", port));
    CHECK(!swat3_net_client_send(peers[i], 1, &neutral));
  }
  struct swat3_net_frame frame;
  CHECK(!swat3_net_step_tick(host, 1, &neutral, 0, &frame) && frame.active_mask == 15u);
  for (unsigned i = 0; i < 3; i++) {
    CHECK(!swat3_net_client_recv(peers[i], &frame));
    CHECK(swat3_net_assigned_slot(peers[i]) == (int)i + 1);
  }

  /* Slots 1 and 2 have no input this tick. Slot 3 stays connected. */
  struct net_tick_call host_tick = {.net = host, .tick = 2};
  struct net_tick_call ready_tick = {.net = peers[2], .tick = 2};
  SDL_Thread *host_thread = SDL_CreateThread(run_net_tick, "test-host", &host_tick);
  SDL_Thread *ready_thread = SDL_CreateThread(run_net_tick, "test-peer", &ready_tick);
  CHECK(host_thread && ready_thread);
  SDL_WaitThread(host_thread, NULL);
  SDL_WaitThread(ready_thread, NULL);
  CHECK(!host_tick.result && !ready_tick.result);
  CHECK(host_tick.frame.active_mask == 9u && ready_tick.frame.active_mask == 9u);
  CHECK(swat3_net_connected_peers(host) == 1);

  for (unsigned i = 0; i < 3; i++)
    swat3_net_destroy(peers[i]);
  swat3_net_destroy(host);
  return 0;
}

static int test_buffered_inputs(void)
{
  enum { BUFFER = 3 };
  const unsigned transition_frames[] = {0, 2, 8};
  const uint64_t snapshot = 7;

  for (size_t scenario = 0; scenario < sizeof transition_frames / sizeof transition_frames[0]; scenario++) {
    struct swat3_net *host = swat3_net_create();
    struct swat3_net *client = swat3_net_create();
    CHECK(host && client);
    CHECK(swat3_net_host_buffered(host, 0, 3, SWAT3_MP_COOP, "synthetic",
                                  SWAT3_NET_MAX_INPUT_BUFFER + 1) != 0);
    CHECK(!swat3_net_host_buffered(host, 0, 3, SWAT3_MP_COOP, "synthetic", BUFFER));
    CHECK(!swat3_net_join(client, "127.0.0.1", swat3_net_bound_port(host)));
    swat3_net_set_host_snapshot(host, &snapshot, sizeof snapshot);

    for (unsigned epoch = 0; epoch < 2; epoch++) {
      const unsigned last = epoch ? 8 : transition_frames[scenario];
      const uint64_t tick = epoch ? 1 : 41; /* A finished mission can repeat the same sim tick. */
      const unsigned offset = epoch ? 200 : 100;
      for (unsigned i = 0; i <= last; i++) {
        const struct swat3_input_state host_in = {.actions = offset + i};
        const struct swat3_input_state peer_in = {.actions = offset + 10 + i, .look_dx = (float)i};
        const int redeploy = !epoch && i == last;
        if (redeploy)
          CHECK(!swat3_net_request_redeploy(host));
        CHECK(!swat3_net_client_send(client, tick, &peer_in));

        struct swat3_net_frame host_frame, peer_frame;
        CHECK(!swat3_net_step_tick(host, tick, &host_in, 73, &host_frame));
        CHECK(host_frame.active_mask == 3 && host_frame.redeploy == redeploy);
        CHECK(host_frame.slots[0].actions == (i >= BUFFER ? offset + i - BUFFER : 0));
        CHECK(host_frame.slots[1].actions == (i > BUFFER ? offset + 10 + i - BUFFER : 0));
        CHECK(host_frame.slots[1].look_dx == (i > BUFFER ? (float)(i - BUFFER) : 0.f));
        CHECK(!swat3_net_client_recv(client, &peer_frame));
        CHECK(peer_frame.active_mask == host_frame.active_mask && peer_frame.redeploy == redeploy);
        CHECK(peer_frame.tickno == tick && peer_frame.state_hash == 73);
        CHECK(peer_frame.slots[0].actions == host_frame.slots[0].actions);
        CHECK(peer_frame.slots[1].actions == host_frame.slots[1].actions);
        CHECK(peer_frame.slots[1].look_dx == host_frame.slots[1].look_dx);
        uint64_t imported = 0;
        CHECK(swat3_net_pop_join_snapshot(client, &imported, sizeof imported) == (i == 0));
        if (i == 0)
          CHECK(imported == snapshot && swat3_net_assigned_slot(client) == 1);
      }
    }
    swat3_net_destroy(client);
    swat3_net_destroy(host);
  }
  return 0;
}

static int test_net_timeout(void)
{
  struct swat3_net *host = swat3_net_create();
  struct swat3_net *client = swat3_net_create();
  CHECK(host && client);
  CHECK(swat3_net_host(host, 0, 5, SWAT3_MP_COOP, "synthetic") == 0);
  const uint16_t port = swat3_net_bound_port(host);
  const struct swat3_input_state neutral = {0};
  struct swat3_net_frame frame;

  /* A listening server that never advances lockstep leaves the welcome pending. */
  CHECK(swat3_net_join(client, "127.0.0.1", port) == 0);
  CHECK(swat3_net_step_tick(client, 1, &neutral, 0, &frame) == SWAT3_NET_TIMED_OUT);
  CHECK(swat3_net_mode(client) == SWAT3_NET_OFF);

  /* Restart the host and connect a silent client. The host retains its own slot. */
  CHECK(swat3_net_host(host, port, 5, SWAT3_MP_COOP, "synthetic") == 0);
  CHECK(swat3_net_join(client, "127.0.0.1", port) == 0);
  CHECK(swat3_net_step_tick(host, 1, &neutral, 0, &frame) == 0);
  CHECK(frame.active_mask == 1u && swat3_net_connected_peers(host) == 0);
  CHECK(swat3_net_step_tick(client, 1, &neutral, 0, &frame) < 0);
  CHECK(swat3_net_mode(client) == SWAT3_NET_OFF);

  swat3_net_destroy(client);
  swat3_net_destroy(host);
  return 0;
}

static int test_net_desync(void)
{
  struct swat3_net *host = swat3_net_create();
  struct swat3_net *cli = swat3_net_create();
  CHECK(host != NULL && cli != NULL);

  struct swat3_sim hsim, csim;
  CHECK(swat3_sim_init(&hsim, NULL) == 0 && swat3_sim_load_mission(&hsim, "synthetic") == 0);
  CHECK(swat3_sim_init(&csim, NULL) == 0);

  struct swat3_ui cui;
  swat3_ui_init(&cui);
  swat3_ui_set_net(&cui, cli);

  CHECK(swat3_net_host(host, 0, 5, SWAT3_MP_COOP, "synthetic") == 0);
  const uint16_t port = swat3_net_bound_port(host);
  CHECK(port > 0);
  CHECK(swat3_net_join(cli, "127.0.0.1", port) == 0);

  const struct swat3_input_state neutral = {0};
  struct swat3_sim_snapshot snap;
  swat3_sim_export_snapshot(&hsim, &snap);
  swat3_net_set_host_snapshot(host, &snap, sizeof snap);

  struct swat3_replay hr, cr;
  swat3_replay_init(&hr);
  swat3_sim_mix_coop_replay(&hsim, &hr);
  struct swat3_net_frame hf, cf;
  CHECK(swat3_net_client_send(cli, csim.tick + 1u, &neutral) == 0);
  CHECK(swat3_net_step_tick(host, hsim.tick + 1u, &neutral, swat3_replay_digest(&hr), &hf) == 0);
  CHECK(swat3_net_client_recv(cli, &cf) == 0);
  CHECK(swat3_net_pop_join_snapshot(cli, &snap, sizeof snap) == 1);
  CHECK(swat3_sim_import_snapshot(&csim, &snap) == 0);
  swat3_replay_init(&cr);
  swat3_sim_mix_coop_replay(&csim, &cr);
  CHECK(swat3_replay_digest(&cr) == cf.state_hash);

  struct swat3_input_state slots[SWAT3_NET_MAX_PLAYERS];
  memset(slots, 0, sizeof slots);
  for (int s = 0; s < SWAT3_NET_MAX_PLAYERS; s++) {
    slots[s].actions = cf.slots[s].actions;
    slots[s].move_x = cf.slots[s].move_x;
    slots[s].move_y = cf.slots[s].move_y;
    slots[s].look_dx = cf.slots[s].look_dx;
    slots[s].look_dy = cf.slots[s].look_dy;
  }
  swat3_sim_step_coop(&hsim, hf.active_mask, slots, SWAT3_NET_MAX_PLAYERS);
  swat3_sim_step_coop(&csim, cf.active_mask, slots, SWAT3_NET_MAX_PLAYERS);

  /* Diverge host state before hashing tick 2 so the client detects lockstep desync. */
  hsim.player.pos.x += 12.0f;
  swat3_replay_init(&hr);
  swat3_sim_mix_coop_replay(&hsim, &hr);
  swat3_replay_init(&cr);
  swat3_sim_mix_coop_replay(&csim, &cr);
  CHECK(swat3_net_client_send(cli, csim.tick + 1u, &neutral) == 0);
  CHECK(swat3_net_step_tick(host, hsim.tick + 1u, &neutral, swat3_replay_digest(&hr), &hf) == 0);
  CHECK(swat3_net_client_recv(cli, &cf) == 0);
  CHECK(cf.state_hash != swat3_replay_digest(&cr));

  cui.screen = SWAT3_UI_IN_GAME;
  cui.local_slot = swat3_net_assigned_slot(cli);
  swat3_ui_return_to_lobby(&cui, "Disconnected: lockstep state mismatch with host");
  CHECK(swat3_net_mode(cli) == SWAT3_NET_OFF && cui.screen == SWAT3_UI_MULTIPLAYER);
  CHECK(strstr(cui.mp_status, "mismatch") != NULL);

  /* Host releases the disconnected slot and welcomes a clean rejoin. */
  CHECK(swat3_net_step_tick(host, hsim.tick + 1u, &neutral, 0, &hf) == 0);
  CHECK(hf.active_mask == 1u && swat3_net_connected_peers(host) == 0);

  swat3_sim_export_snapshot(&hsim, &snap);
  swat3_net_set_host_snapshot(host, &snap, sizeof snap);
  swat3_replay_init(&hr);
  swat3_sim_mix_coop_replay(&hsim, &hr);
  CHECK(swat3_net_join(cli, "127.0.0.1", port) == 0);
  CHECK(swat3_net_client_send(cli, csim.tick + 1u, &neutral) == 0);
  CHECK(swat3_net_step_tick(host, hsim.tick + 1u, &neutral, swat3_replay_digest(&hr), &hf) == 0);
  CHECK(swat3_net_client_recv(cli, &cf) == 0);
  CHECK(cf.active_mask == 3u && swat3_net_connected_peers(host) == 1);
  CHECK(swat3_net_pop_join_snapshot(cli, &snap, sizeof snap) == 1);
  CHECK(swat3_sim_import_snapshot(&csim, &snap) == 0);
  swat3_replay_init(&cr);
  swat3_sim_mix_coop_replay(&csim, &cr);
  CHECK(swat3_replay_digest(&cr) == cf.state_hash);

  swat3_sim_shutdown(&csim);
  swat3_sim_shutdown(&hsim);
  swat3_net_destroy(cli);
  swat3_net_destroy(host);
  return 0;
}

static int test_scene_checkpoint_net(void)
{
  struct swat3_net *host = swat3_net_create(), *client = swat3_net_create();
  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_audio *lead = swat3_audio_create(vfs), *joining = swat3_audio_create(vfs);
  struct swat3_sim *hsim = calloc(1, sizeof *hsim), *csim = calloc(1, sizeof *csim);
  struct swat3_coop_snapshot *packet = malloc(sizeof *packet);
  CHECK(host && client && vfs && lead && joining && hsim && csim && packet);
  CHECK(!swat3_sim_init(hsim, NULL) && !swat3_sim_load_mission(hsim, "synthetic"));
  CHECK(!swat3_sim_init(csim, NULL) && !swat3_sim_load_mission(csim, "synthetic"));
  const struct swat3_scn host_start = hsim->scn, client_start = csim->scn;

  struct swat3_scn_kv light[] = {
    {.key = "classname", .val = "SpriteEnt"}, {.key = "targetname", .val = "lamp"},
    {.key = "visible", .val = "0"}
  };
  char on[] = "lamp=(setsprite quartz), lamp=show";
  char off[] = "lamp=(setsprite amber), lamp=hide";
  char client_on[sizeof on], client_off[sizeof off];
  memcpy(client_on, on, sizeof on);
  memcpy(client_off, off, sizeof off);
  struct swat3_scn_kv host_switch[] = {
    {.key = "classname", .val = "Trigger_Switch"}, {.key = "spawnflags", .val = "16"},
    {.key = "Target", .val = on}, {.key = "Target2", .val = off}
  };
  struct swat3_scn_kv client_switch[sizeof host_switch / sizeof host_switch[0]];
  memcpy(client_switch, host_switch, sizeof host_switch);
  client_switch[2].val = client_on;
  client_switch[3].val = client_off;

  struct swat3_scn_entity host_entities[] = {
    {.model_idx = -1, .kv = light, .nkv = sizeof light / sizeof light[0]},
    {.model_idx = -1, .kv = host_switch, .nkv = sizeof host_switch / sizeof host_switch[0]}
  };
  struct swat3_scn_entity client_entities[2];
  memcpy(client_entities, host_entities, sizeof host_entities);
  client_entities[1].kv = client_switch;
  hsim->scn = (struct swat3_scn){.entities = host_entities, .nentities = 2};
  csim->scn = (struct swat3_scn){.entities = client_entities, .nentities = 2};
  swat3_audio_update(lead, hsim, 1, 0);
  swat3_audio_update(joining, csim, 1, 1);
  CHECK(!swat3_net_host(host, 0, 2, SWAT3_MP_COOP, "synthetic"));
  const uint16_t port = swat3_net_bound_port(host);
  const struct swat3_input_state neutral = {0};
  const size_t scene_offset = offsetof(struct swat3_coop_snapshot, scene);

  for (int pass = 0; pass < 2; pass++) {
    hsim->tick += 11;
    CHECK(swat3_audio_scene_ready(lead, 1, SWAT3_AUDIO_USE, hsim->tick));
    swat3_audio_activate(lead, 1, SWAT3_AUDIO_USE);
    swat3_audio_update(lead, hsim, 1, 0);
    swat3_sim_export_snapshot(hsim, &packet->world);
    const size_t scene_length = swat3_audio_export_scene(lead, hsim, &packet->scene);
    CHECK(scene_length == 24 + 2 * 16);
    swat3_net_set_host_snapshot(host, packet, scene_offset + scene_length);

    struct swat3_replay host_hash, local_hash;
    swat3_replay_init(&host_hash);
    swat3_sim_mix_replay(hsim, &host_hash);
    struct swat3_net_frame frame;
    CHECK(!swat3_net_join(client, "127.0.0.1", port));
    CHECK(!swat3_net_client_send(client, csim->tick + 1, &neutral));
    CHECK(!swat3_net_step_tick(host, hsim->tick + 1, &neutral, swat3_replay_digest(&host_hash), &frame));
    CHECK(!swat3_net_client_recv(client, &frame));
    CHECK(swat3_net_assigned_slot(client) == 1);

    size_t bytes = 0;
    memset(packet, 0, sizeof *packet);
    CHECK(swat3_net_take_join_snapshot(client, packet, sizeof *packet, &bytes) == 1);
    CHECK(bytes == scene_offset + scene_length);
    size_t consumed = 1;
    CHECK(swat3_net_take_join_snapshot(client, packet, sizeof *packet, &consumed) == 0 && !consumed);
    CHECK(!swat3_sim_import_snapshot(csim, &packet->world));
    CHECK(frame.tickno == csim->tick + 1);
    CHECK(!swat3_audio_import_scene(joining, csim, &packet->scene, bytes - scene_offset));
    swat3_replay_init(&local_hash);
    swat3_sim_mix_replay(csim, &local_hash);
    CHECK(swat3_replay_digest(&local_hash) == frame.state_hash);

    const struct swat3_scene_sprite_state *remote = swat3_audio_sprite_state(joining, csim);
    CHECK(remote && remote[0].visible == !pass && remote[0].changed_tick == hsim->tick);
    const char *local_text = pass ? strstr(client_off, "amber") : strstr(client_on, "quartz");
    CHECK(local_text && remote[0].replacement == local_text);
    if (!pass) {
      csim->tick++;
      CHECK(swat3_audio_scene_ready(joining, 1, SWAT3_AUDIO_USE, csim->tick));
      swat3_audio_activate(joining, 1, SWAT3_AUDIO_USE);
      swat3_audio_update(joining, csim, 1, 1);
      CHECK(!swat3_audio_sprite_state(joining, csim)[0].visible);
    }
    swat3_net_disconnect(client);
    CHECK(!swat3_net_step_tick(host, hsim->tick + 1, &neutral, 0, &frame));
  }
  hsim->scn = host_start;
  csim->scn = client_start;
  swat3_audio_destroy(joining);
  swat3_audio_destroy(lead);
  swat3_sim_shutdown(hsim);
  swat3_sim_shutdown(csim);
  swat3_vfs_destroy(vfs);
  swat3_net_destroy(host);
  swat3_net_destroy(client);
  free(hsim);
  free(csim);
  free(packet);
  return 0;
}

static int test_join_addresses(void)
{
  char ip[SWAT3_NET_IPV4_TEXT];
  uint16_t port;
  CHECK(!swat3_net_parse_endpoint("127.0.0.1", ip, &port));
  CHECK(!strcmp(ip, "127.0.0.1") && port == SWAT3_NET_DEFAULT_PORT);
  CHECK(!swat3_net_parse_endpoint("255.123.123.123:65535", ip, &port));
  CHECK(!strcmp(ip, "255.123.123.123") && port == 65535);
  CHECK(!swat3_net_parse_endpoint("192.0.2.41:1", ip, &port));
  CHECK(!strcmp(ip, "192.0.2.41") && port == 1);

  const char *invalid[] = {
    "", "127.0.0.1:", "127.0.0.1:0", "127.0.0.1:65536", "127.0.0.1:100000",
    "127.0.0.1:1tail", "127.0.0.1:+1", "127.0.0.1:1:2", "127.0.0.1: 1",
    "127.0.0.1 ", "999.0.0.1:27960", "::1", ":27960", "localhost"
  };
  for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
    CHECK(swat3_net_parse_endpoint(invalid[i], ip, &port) != 0);
    CHECK(!strcmp(ip, "192.0.2.41") && port == 1);
  }
  return 0;
}

static int tap_join_key(struct swat3_ui *ui, struct swat3_sim *sim, const char *label)
{
  for (int i = 0; i < ui->nbtns; i++) {
    const struct swat3_ui_btn *button = &ui->btns[i];
    if (!strcmp(button->label, label))
      return swat3_ui_pointer_tap(ui, sim, NULL,
          (button->x + button->w * 0.5f) / ui->last_w,
          (button->y + button->h * 0.5f) / ui->last_h);
  }
  return 0;
}

static int test_net_loopback(void)
{
  struct swat3_net *host = swat3_net_create();
  struct swat3_net *cli  = swat3_net_create();
  CHECK(host != NULL && cli != NULL);

  struct swat3_sim hsim, csim;
  CHECK(swat3_sim_init(&hsim, NULL) == 0 && swat3_sim_load_mission(&hsim, "synthetic") == 0);
  CHECK(swat3_sim_init(&csim, NULL) == 0);

  /* Verify Multiplayer UI button genuinely starts host listen server */
  struct swat3_ui hui, cui;
  swat3_ui_init(&hui); swat3_ui_set_net(&hui, host);
  swat3_ui_init(&cui); swat3_ui_set_net(&cui, cli);
  hui.screen = SWAT3_UI_MULTIPLAYER;
  hui.mp_port = 0; /* ephemeral port */
  CHECK(swat3_ui_key_nav(&hui, &hsim, NULL, 40) == 0); /* RETURN on button 0 (HOST) */
  CHECK(hui.screen == SWAT3_UI_HOST_SETUP && swat3_net_mode(host) == SWAT3_NET_OFF);
  CHECK(!swat3_ui_key_nav(&hui, &hsim, NULL, SDL_SCANCODE_RETURN));
  CHECK(hui.screen == SWAT3_UI_IN_GAME && swat3_net_mode(host) == SWAT3_NET_HOST);
  uint16_t port = swat3_net_bound_port(host);
  CHECK(port > 0);

  /* Advance host 9 ticks BEFORE client joins (late-join scenario!) */
  struct swat3_input_state lead_walk = { SWAT3_ACTION_BIT(SWAT3_ACTION_RUN), 0.f, 1.f, 0.f, 0.f };
  for (int i = 0; i < 9; i++)
    swat3_sim_step(&hsim, &lead_walk);
  CHECK(hsim.tick == 9 && csim.tick == 0);

  /* Client joins via the direct connection button. */
  cui.screen = SWAT3_UI_MULTIPLAYER;
  cui.selected_idx = 2;
  CHECK(!swat3_ui_key_nav(&cui, &csim, NULL, SDL_SCANCODE_RETURN));
  CHECK(cui.screen == SWAT3_UI_JOIN_ADDRESS && !cui.mp_join_address[0]);
  CHECK(!swat3_ui_key_nav(&cui, &csim, NULL, SDL_SCANCODE_RETURN));
  CHECK(cui.screen == SWAT3_UI_JOIN_ADDRESS && cui.mp_status[0]);
  CHECK(swat3_net_mode(cli) == SWAT3_NET_OFF);
  CHECK(swat3_ui_text_input(&cui, "bad address") && !cui.mp_join_address[0]);
  CHECK(swat3_ui_text_input(&cui, "127.0.0"));
  struct swat3_canvas keypad;
  CHECK(!swat3_canvas_init(&keypad, 320, 240));
  swat3_ui_render(&cui, &csim, NULL, &keypad, NULL);
  CHECK(cui.nbtns == 16);
  CHECK(tap_join_key(&cui, &csim, "."));
  CHECK(tap_join_key(&cui, &csim, "1"));
  CHECK(tap_join_key(&cui, &csim, ":"));
  char port_text[6];
  snprintf(port_text, sizeof port_text, "%u", (unsigned)port);
  CHECK(swat3_ui_text_input(&cui, port_text));
  CHECK(tap_join_key(&cui, &csim, "Connect"));
  swat3_canvas_free(&keypad);
  CHECK(cui.screen == SWAT3_UI_IN_GAME && swat3_net_mode(cli) == SWAT3_NET_CLIENT);

  /* Verify IN_GAME key_nav emits lockstep bit without mutating sim directly */
  uint32_t ext = swat3_ui_key_nav(&cui, &csim, NULL, 44); /* Space -> SHOUT */
  CHECK(ext == SWAT3_ACT_EXT_SHOUT);

  float red1_x_at_join = hsim.npcs[0].pos.x;
  for (uint64_t step = 0; step < 6; step++) {
    struct swat3_sim_snapshot snap;
    swat3_sim_export_snapshot(&hsim, &snap);
    swat3_net_set_host_snapshot(host, &snap, sizeof snap);

    struct swat3_replay hr, cr;
    swat3_replay_init(&hr); swat3_sim_mix_replay(&hsim, &hr);
    uint64_t h_pre = swat3_replay_digest(&hr);
    uint64_t lock_t = hsim.tick + 1u;

    struct swat3_input_state hin = { SWAT3_ACTION_BIT(SWAT3_ACTION_RUN), 0.f, 1.f, 0.f, 0.f };
    struct swat3_input_state cin = { SWAT3_ACTION_BIT(SWAT3_ACTION_RUN), 0.f, 1.f, 0.f, 0.f };
    if (step <= 1) {
      hin.actions |= SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO2) |
                     SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_OPTIWAND);
      cin.actions |= ext | SWAT3_ACTION_BIT(SWAT3_ACTION_ZOOM) | SWAT3_ACT_EXT_UTIL_NEXT;
    }

    struct swat3_net_frame hf, cf;
    CHECK(swat3_net_client_send(cli, step == 0 ? 1u : lock_t, &cin) == 0);
    CHECK(swat3_net_step_tick(host, lock_t, &hin, h_pre, &hf) == 0);
    CHECK(swat3_net_client_recv(cli, &cf) == 0);
    CHECK((hf.active_mask & 3u) == 3u && (cf.active_mask & 3u) == 3u);
    CHECK(cf.slots[0].actions == hin.actions);
    CHECK(cf.slots[1].actions == (step ? cin.actions : 0));
    CHECK(cf.slots[1].move_y == (step ? cin.move_y : 0.f));

    if (swat3_net_pop_join_snapshot(cli, &snap, sizeof snap) > 0) {
      CHECK(swat3_sim_import_snapshot(&csim, &snap) == 0);
      cui.local_slot = swat3_net_assigned_slot(cli);
    }
    CHECK(cui.local_slot == 1);
    swat3_replay_init(&cr); swat3_sim_mix_replay(&csim, &cr);
    CHECK(swat3_replay_digest(&cr) == cf.state_hash);

    struct swat3_input_state slots[SWAT3_NET_MAX_PLAYERS];
    memset(slots, 0, sizeof slots);
    for (int s = 0; s < SWAT3_NET_MAX_PLAYERS; s++) {
      slots[s].actions = cf.slots[s].actions;
      slots[s].move_x  = cf.slots[s].move_x;
      slots[s].move_y  = cf.slots[s].move_y;
      slots[s].look_dx = cf.slots[s].look_dx;
      slots[s].look_dy = cf.slots[s].look_dy;
    }
    swat3_sim_step_coop(&hsim, hf.active_mask, slots, SWAT3_NET_MAX_PLAYERS);
    swat3_sim_step_coop(&csim, cf.active_mask, slots, SWAT3_NET_MAX_PLAYERS);
    swat3_replay_init(&hr); swat3_sim_mix_replay(&hsim, &hr);
    swat3_replay_init(&cr); swat3_sim_mix_replay(&csim, &cr);
    CHECK(swat3_replay_digest(&hr) == swat3_replay_digest(&cr));
  }
  CHECK(hsim.npcs[0].pos.x > red1_x_at_join + 20.0f);
  CHECK(!swat3_ui_key_nav(&cui, &csim, NULL, SDL_SCANCODE_ESCAPE));
  CHECK(cui.screen == SWAT3_UI_MISSION_MENU && swat3_net_mode(cli) == SWAT3_NET_CLIENT);
  CHECK(!swat3_ui_key_nav(&cui, &csim, NULL, SDL_SCANCODE_UP));
  CHECK(!swat3_ui_key_nav(&cui, &csim, NULL, SDL_SCANCODE_RETURN));
  CHECK(cui.screen == SWAT3_UI_MULTIPLAYER && swat3_net_mode(cli) == SWAT3_NET_OFF);
  CHECK(swat3_net_mode(host) == SWAT3_NET_HOST);
  CHECK(cui.selected_idx == 2);

  struct swat3_net_frame frame;
  const struct swat3_input_state neutral = {0};
  CHECK(swat3_net_step_tick(host, hsim.tick + 1, &neutral, 0, &frame) == 0);
  CHECK(frame.active_mask == 1u && swat3_net_connected_peers(host) == 0);
  swat3_sim_step(&hsim, &lead_walk);
  CHECK(hsim.tick > csim.tick);

  /* Rejoin the same endpoint after setting a different port for future hosts. */
  cui.mp_port = 0;
  CHECK(!swat3_ui_key_nav(&cui, &csim, NULL, SDL_SCANCODE_RETURN));
  CHECK(cui.screen == SWAT3_UI_JOIN_ADDRESS && cui.mp_last_port == port);
  const size_t address_len = strlen(cui.mp_join_address);
  uint32_t actions;
  CHECK(swat3_ui_pad_nav(&cui, &csim, NULL, SDL_CONTROLLER_BUTTON_DPAD_LEFT, &actions));
  CHECK(swat3_ui_pad_nav(&cui, &csim, NULL, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(strlen(cui.mp_join_address) == address_len + 1);
  CHECK(swat3_ui_pad_nav(&cui, &csim, NULL, SDL_CONTROLLER_BUTTON_B, &actions));
  CHECK(cui.screen == SWAT3_UI_MULTIPLAYER && cui.mp_last_port == port);
  CHECK(!swat3_ui_key_nav(&cui, &csim, NULL, SDL_SCANCODE_RETURN));
  CHECK(strlen(cui.mp_join_address) == address_len);
  CHECK(swat3_ui_pad_nav(&cui, &csim, NULL, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(cui.screen == SWAT3_UI_IN_GAME && swat3_net_bound_port(cli) == port);
  struct swat3_sim_snapshot sync;
  swat3_sim_export_snapshot(&hsim, &sync);
  swat3_net_set_host_snapshot(host, &sync, sizeof sync);
  struct swat3_replay pre;
  swat3_replay_init(&pre);
  swat3_sim_mix_replay(&hsim, &pre);
  CHECK(swat3_net_client_send(cli, csim.tick + 1, &neutral) == 0);
  CHECK(swat3_net_step_tick(host, hsim.tick + 1, &neutral, swat3_replay_digest(&pre), &frame) == 0);
  CHECK(frame.active_mask == 3u && swat3_net_connected_peers(host) == 1);
  CHECK(swat3_net_client_recv(cli, &frame) == 0);
  CHECK(swat3_net_assigned_slot(cli) == 1);
  CHECK(swat3_net_pop_join_snapshot(cli, &sync, sizeof sync) == 1);
  CHECK(swat3_sim_import_snapshot(&csim, &sync) == 0 && csim.tick == hsim.tick);
  swat3_replay_init(&pre);
  swat3_sim_mix_replay(&csim, &pre);
  CHECK(swat3_replay_digest(&pre) == frame.state_hash);

  swat3_net_disconnect(host);
  CHECK(swat3_net_step_tick(cli, csim.tick + 1, &neutral, 0, &frame) < 0);
  CHECK(swat3_net_mode(cli) == SWAT3_NET_OFF);
  cui.cmd_menu_open = 1;
  swat3_ui_return_to_lobby(&cui, "Disconnected");
  CHECK(cui.screen == SWAT3_UI_MULTIPLAYER && cui.selected_idx == 2);
  CHECK(!cui.local_slot && !cui.cmd_menu_open && cui.mp_last_port == port);

  swat3_sim_shutdown(&csim);
  swat3_sim_shutdown(&hsim);
  swat3_net_destroy(cli);
  swat3_net_destroy(host);
  return 0;
}
static int test_real_mission_perf(void)
{
  const char *gd = getenv("SWAT3_TEST_GAMEDATA");
  if (!gd || !*gd)
    return 0;

  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, gd) == 0);

  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, vfs) == 0);
  CHECK(sim.nmissions >= 20);
  CHECK(swat3_sim_load_mission(&sim, "MissionA") == 0);

  struct swat3_input_state in = { 0, 0.f, 1.f, 0.f, 0.f };
  for (int i = 0; i < 10; i++)
    swat3_sim_step(&sim, &in);

  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  struct swat3_settings st;
  swat3_settings_defaults(&st);
  struct swat3_canvas cv;
  CHECK(swat3_canvas_init(&cv, 640, 480) == 0);
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, vfs);

  /* Warm texture cache on frame 0, then time frame 1 */
  swat3_ui_render(&ui, &sim, &st, &cv, &tc);
  struct timespec t0, t1;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t0);
  swat3_ui_render(&ui, &sim, &st, &cv, &tc);
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t1);
  double ms = (double)(t1.tv_sec - t0.tv_sec) * 1000.0 +
              (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;
#ifndef SWAT3_LSAN
  if (!(ms < 100.0)) {
    fprintf(stderr, "%s:%d: ms < 100.0 (%.2f ms)\n", __FILE__, __LINE__, ms);
    swat3_tex_cache_free(&tc);
    swat3_canvas_free(&cv);
    swat3_sim_shutdown(&sim);
    swat3_vfs_destroy(vfs);
    return 1;
  }
#else
  (void)ms;
#endif

  /* Verify 3D scene produced varied textured pixels across screen */
  size_t non_clear = 0;
  uint32_t ref = cv.fb[0];
  for (size_t i = 0; i < (size_t)cv.w * cv.h; i += 7) {
    if (cv.fb[i] != ref)
      non_clear++;
  }
  int ok = (non_clear > 1000);
  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&cv);
  swat3_sim_shutdown(&sim);
  swat3_vfs_destroy(vfs);
  CHECK(ok);
  return 0;
}

static int test_loading_deployment(void)
{
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, NULL) == 0 && swat3_sim_load_mission(&sim, "synthetic") == 0);
  struct swat3_mission_entry *mission = &sim.missions[0];
  snprintf(mission->map_name, sizeof mission->map_name, "synthetic");
  mission->nentrypoints = 2;
  snprintf(mission->entrypoints[1].stealth_music, sizeof mission->entrypoints[1].stealth_music, "Calm");
  snprintf(mission->entrypoints[1].dynamic_music, sizeof mission->entrypoints[1].dynamic_music, "Alert");

  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.defer_deployment = 1;
  ui.screen = SWAT3_UI_ARMORY;
  ui.selected_idx = 2;
  ui.entry_cursor = 1;
  const uint64_t generation = sim.scene_generation;
  swat3_ui_key_nav(&ui, &sim, NULL, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_LOADING_MISSION && sim.scene_generation == generation);
  const char *map;
  CHECK(!strcmp(swat3_ui_loading_cue(&ui, &sim, &map), "Calm"));
  CHECK(!strcmp(map, "synthetic"));
  ui.chosen_roe = SWAT3_ROE_DYNAMIC;
  CHECK(!strcmp(swat3_ui_loading_cue(&ui, &sim, &map), "Alert"));
  swat3_ui_key_nav(&ui, &sim, NULL, SDL_SCANCODE_ESCAPE);
  CHECK(ui.screen == SWAT3_UI_LOADING_MISSION);
  swat3_ui_finish_deployment(&ui, &sim);
  CHECK(ui.screen == SWAT3_UI_IN_GAME && sim.tick == 0 && sim.scene_generation > generation);
  CHECK(sim.roe_mode == SWAT3_ROE_DYNAMIC);

  const uint64_t live_generation = sim.scene_generation;
  ui.screen = SWAT3_UI_ARMORY;
  ui.selected_idx = 2;
  ui.mission_cursor = sim.nmissions;
  swat3_ui_key_nav(&ui, &sim, NULL, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_LOADING_MISSION && !swat3_ui_loading_cue(&ui, &sim, &map));
  swat3_ui_finish_deployment(&ui, &sim);
  CHECK(ui.screen == SWAT3_UI_ARMORY && ui.launch_failed && sim.scene_generation == live_generation);
  swat3_sim_shutdown(&sim);
  return 0;
}

static int test_pad_flow(void)
{
  struct swat3_sim sim;
  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_settings_defaults(&st);
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  swat3_ui_init(&ui);
  uint32_t act = 0;
  /* No render between events: navigation must not depend on stale hitboxes. */
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT && act == 0);
  for (int i = 0; i < 3; i++)
    CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &act));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(ui.screen == SWAT3_UI_IN_GAME && sim.loaded && act == 0);
  /* Back opens command picker; D-pad and A emit deterministic command bits. */
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_BACK, &act));
  CHECK(ui.cmd_menu_open);
  for (int i = 0; i < 9; i++)
    CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &act));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(act == SWAT3_ACT_EXT_FLASHBANG && !ui.cmd_menu_open);
  uint64_t mission_tick = sim.tick;
  uint64_t mission_generation = sim.scene_generation;
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_START, &act));
  CHECK(swat3_ui_in_shell(&ui) && ui.screen != SWAT3_UI_DEBRIEF && act == 0);
  CHECK(ui.selected_idx == 0);
  const enum swat3_ui_screen mission_menu = ui.screen;
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &act));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(ui.screen == SWAT3_UI_OPTIONS && act == 0);
  CHECK(swat3_ui_key_nav(&ui, &sim, &st, SDL_SCANCODE_ESCAPE) == 0);
  CHECK(ui.screen == mission_menu);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_UP, &act));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_START, &act));
  CHECK(ui.screen == SWAT3_UI_IN_GAME && act == 0);

  CHECK(swat3_ui_key_nav(&ui, &sim, &st, SDL_SCANCODE_ESCAPE) == 0);
  CHECK(ui.screen == mission_menu);
  struct swat3_canvas canvas;
  CHECK(swat3_canvas_init(&canvas, 640, 480) == 0);
  swat3_ui_render(&ui, &sim, &st, &canvas, NULL);
  CHECK(ui.nbtns == 4 && !strcmp(ui.btns[0].label, "RESUME") && !strcmp(ui.btns[2].label, "RESTART MISSION"));
  const struct swat3_ui_btn resume = ui.btns[0];
  CHECK(swat3_ui_pointer_tap(&ui, &sim, &st,
                             (resume.x + resume.w / 2.f) / canvas.w,
                             (resume.y + resume.h / 2.f) / canvas.h));
  swat3_canvas_free(&canvas);
  CHECK(ui.screen == SWAT3_UI_IN_GAME);
  CHECK(sim.tick == mission_tick && sim.scene_generation == mission_generation);

  const swat3_weapon_id sidearm = sim.player.kit.sidearm;
  swat3_sim_set_deployment_view(&sim, sidearm, 1);
  struct swat3_replay initial, restarted;
  swat3_replay_init(&initial);
  swat3_sim_mix_replay(&sim, &initial);
  swat3_sim_step(&sim, &(struct swat3_input_state){0});
  sim.player.health = 42;
  sim.player.flashlight_on = 0;
  sim.player.kit.flashbangs = 0;
  sim.roe_mode = SWAT3_ROE_DYNAMIC;
  swat3_sim_select_weapon(&sim, sim.player.kit.primary_wpn);
  const uint64_t before_restart = sim.tick;

  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_START, &act));
  CHECK(ui.screen == mission_menu);
  for (int attempt = 0; attempt < 2; attempt++) {
    CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &act));
    CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &act));
    CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
    CHECK(ui.screen == SWAT3_UI_CONFIRM_RESTART && swat3_ui_in_mission_menu(&ui));
    CHECK(ui.selected_idx == 0 && sim.tick == before_restart && sim.player.health == 42);
    if (!attempt) {
      CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_START, &act));
      CHECK(ui.screen == mission_menu && sim.tick == before_restart);
    } else {
      CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &act));
      CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
    }
  }
  CHECK(ui.screen == SWAT3_UI_IN_GAME && sim.tick == 0 && sim.scene_generation > mission_generation);
  CHECK(sim.player.health == 100 && sim.player.flashlight_on && sim.player.kit.active_wpn == sidearm);
  swat3_replay_init(&restarted);
  swat3_sim_mix_replay(&sim, &restarted);
  CHECK(swat3_replay_digest(&restarted) == swat3_replay_digest(&initial));

  CHECK(swat3_ui_key_nav(&ui, &sim, &st, SDL_SCANCODE_ESCAPE) == 0);
  CHECK(swat3_ui_key_nav(&ui, &sim, &st, SDL_SCANCODE_UP) == 0);
  CHECK(swat3_ui_key_nav(&ui, &sim, &st, SDL_SCANCODE_RETURN) == 0);
  CHECK(ui.screen == SWAT3_UI_DEBRIEF && ui.selected_idx == 0);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &act));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU && ui.selected_idx == 0);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_UP, &act));
  CHECK(ui.selected_idx == 4);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(ui.screen == SWAT3_UI_QUIT_REQUESTED);
  swat3_sim_shutdown(&sim);
  return 0;
}

static int test_career_preparation(void)
{
  struct swat3_sim sim;
  struct swat3_ui ui;
  struct swat3_settings settings;
  swat3_settings_defaults(&settings);
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  swat3_ui_init(&ui);
  uint32_t actions = 0;
  CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &actions));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT);
  for (int i = 0; i < 3; i++)
    CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &actions));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(ui.screen == SWAT3_UI_ROSTER && sim.loaded == 0 && actions == 0);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_B, &actions));
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT);
  for (int i = 0; i < 2; i++)
    CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &actions));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(ui.screen == SWAT3_UI_ROSTER && sim.loaded == 0);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_UP, &actions));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(ui.screen == SWAT3_UI_ARMORY && sim.loaded == 0);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  swat3_weapon_id chosen = ui.chosen_primary;
  CHECK(chosen != SWAT3_NO_WEAPON);
  for (int i = 0; i < 2; i++)
    CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &actions));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(ui.screen == SWAT3_UI_IN_GAME && sim.loaded && actions == 0);
  CHECK(sim.player.kit.primary_wpn == chosen);
  swat3_sim_shutdown(&sim);
  return 0;
}

static int test_options_flow(void)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  swat3_settings_defaults(&settings);
  swat3_ui_init(&ui);
  for (int i = 0; i < 3; i++)
    swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_DOWN);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_OPTIONS);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  CHECK(settings.aim_assist == SWAT3_AIM_ASSIST_AUTO);
  CHECK(swat3_ui_pending_options(&ui) == NULL);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_ESCAPE);
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU);

  for (int i = 0; i < 3; i++)
    swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_DOWN);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  uint32_t actions;
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  for (int i = 0; i < 9; i++)
    swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_DOWN);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  const struct swat3_settings *draft = swat3_ui_pending_options(&ui);
  CHECK(draft && draft->aim_assist == SWAT3_AIM_ASSIST_OFF);
  swat3_ui_finish_options(&ui, "Could not save preferences");
  CHECK(ui.screen == SWAT3_UI_OPTIONS && settings.aim_assist == SWAT3_AIM_ASSIST_AUTO);
  CHECK(swat3_ui_pending_options(&ui) == NULL);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  CHECK(swat3_ui_pending_options(&ui) != NULL);
  swat3_ui_finish_options(&ui, NULL);
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU);
  return 0;
}

static int test_mod_selector(void)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  struct swat3_canvas canvas;
  char *paths[] = { "mods/alpha.zip", "mods/beta.zip", "mods/c.zip", "mods/d.zip",
                    "mods/e.zip", "mods/f.zip", "mods/g.zip" };
  struct swat3_mods mods = {0};
  mods.files.paths = paths;
  mods.files.count = sizeof paths / sizeof paths[0];
  swat3_ui_init(&ui);
  swat3_settings_defaults(&settings);
  CHECK(!swat3_canvas_init(&canvas, 640, 360));
  ui.mods = &mods;
  for (int i = 0; i < 3; i++)
    swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_DOWN);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_OPTIONS);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_UP);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_MODS);
  swat3_ui_render(&ui, NULL, &settings, &canvas, NULL);
  CHECK(ui.nbtns == 9 && strstr(ui.btns[0].label, "alpha.zip"));
  uint32_t actions;
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions) && !actions);
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &actions));
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_DPAD_LEFT, &actions));
  CHECK(ui.mod_draft.count == 2 && swat3_mods_rank(&ui.mod_draft, 1) == 1);
  const struct swat3_ui_btn next = ui.btns[6];
  CHECK(swat3_ui_pointer_tap(&ui, NULL, &settings, (next.x + 1) / 640.0f, (next.y + 1) / 360.0f));
  CHECK(ui.mod_page == 1);
  swat3_ui_render(&ui, NULL, &settings, &canvas, NULL);
  CHECK(ui.nbtns == 4 && strstr(ui.btns[0].label, "g.zip"));
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_ESCAPE);
  CHECK(ui.screen == SWAT3_UI_OPTIONS && !mods.saved.count);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_MODS && !ui.mod_draft.count && !ui.mod_page);
  swat3_canvas_free(&canvas);
  return 0;
}

static int test_controller_bindings(void)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  struct swat3_canvas canvas;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&settings);
  CHECK(swat3_canvas_init(&canvas, 800, 450) == 0);
  ui.screen = SWAT3_UI_OPTIONS;
  swat3_ui_render(&ui, NULL, &settings, &canvas, NULL);
  CHECK(ui.nbtns > 0 && !strcmp(ui.btns[ui.nbtns - 1].label, "Controller bindings"));
  CHECK(ui.btns[ui.nbtns - 1].y + ui.btns[ui.nbtns - 1].h < (int)canvas.h);
  uint32_t actions;
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_DPAD_UP, &actions));
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(ui.screen == SWAT3_UI_PAD_BINDINGS);
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(ui.key_capture);
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_START, &actions));
  CHECK(!ui.key_capture && ui.screen == SWAT3_UI_PAD_BINDINGS);
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_X, &actions));
  CHECK(swat3_input_pad_button(&ui.options_draft, SWAT3_PAD_USE) == SDL_CONTROLLER_BUTTON_X);
  CHECK(swat3_input_pad_button(&ui.options_draft, SWAT3_PAD_RELOAD) == SDL_CONTROLLER_BUTTON_A);
  CHECK(swat3_input_pad_button(&settings, SWAT3_PAD_USE) == SDL_CONTROLLER_BUTTON_A);

  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &actions));
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_Y, &actions));
  CHECK(swat3_input_pad_button(&ui.options_draft, SWAT3_PAD_ORDER_WHEEL) == SDL_CONTROLLER_BUTTON_INVALID);

  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, &actions));
  CHECK(ui.key_page == 1);
  for (int i = 0; i < 2; i++)
    CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &actions));
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(swat3_input_pad_button(&ui.options_draft, SWAT3_PAD_COMMANDS) == SDL_CONTROLLER_BUTTON_A);
  CHECK(swat3_input_pad_button(&ui.options_draft, SWAT3_PAD_RELOAD) == SDL_CONTROLLER_BUTTON_BACK);
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_B, &actions));
  CHECK(ui.screen == SWAT3_UI_OPTIONS);
  for (int i = 0; i < 3; i++)
    CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_DPAD_UP, &actions));
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  const struct swat3_settings *draft = swat3_ui_pending_options(&ui);
  CHECK(draft);
  settings = *draft;
  swat3_ui_finish_options(&ui, NULL);
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU);

  ui.screen = SWAT3_UI_IN_GAME;
  CHECK(!swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_BACK, &actions));
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(ui.cmd_menu_open && actions == 0);
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(!ui.cmd_menu_open && actions == SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_FALL_IN));
  swat3_canvas_free(&canvas);
  return 0;
}

static int test_keyboard_capture(void)
{
  struct swat3_ui ui;
  struct swat3_settings settings;
  swat3_settings_defaults(&settings);
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_OPTIONS;
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_UP);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_UP);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_KEY_BINDINGS);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_S);
  CHECK(ui.key_capture && ui.options_error[0]);
  /* Menu controller shortcuts cannot be captured as keyboard keys. */
  uint32_t actions;
  CHECK(swat3_ui_pad_nav(&ui, NULL, &settings, SDL_CONTROLLER_BUTTON_A, &actions));
  CHECK(ui.key_capture && actions == 0);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_I);
  CHECK(!ui.key_capture && settings.key_override[SWAT3_KEY_MOVE_FORWARD] == SWAT3_KEY_DEFAULT);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_ESCAPE);
  CHECK(ui.screen == SWAT3_UI_OPTIONS);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_UP);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_UP);
  swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_RETURN);
  const struct swat3_settings *draft = swat3_ui_pending_options(&ui);
  CHECK(draft && swat3_input_key(draft, SWAT3_KEY_MOVE_FORWARD) == SDL_SCANCODE_I);
  settings = *draft;
  swat3_ui_finish_options(&ui, NULL);
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU);

  ui.screen = SWAT3_UI_IN_GAME;
  settings.key_override[SWAT3_KEY_FLASHLIGHT] = SDL_SCANCODE_J;
  CHECK(swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_L) == 0);
  CHECK(swat3_ui_key_nav(&ui, NULL, &settings, SDL_SCANCODE_J) == SWAT3_ACT_EXT_FLASHLIGHT);
  return 0;
}

static int test_corner_slide_favors_larger_component(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim);
  struct swat3_prop_box box = {
    .x0 = 9.0f, .x1 = 30.0f, .y0 = 0.0f, .y1 = 60.0f,
    .z0 = 9.0f, .z1 = 30.0f
  };
  sim->scn.prop_boxes = &box;
  sim->scn.nprop_boxes = 1;

  const struct swat3_vec3 start = { -0.25f, 0.0f, -0.25f };
  struct swat3_vec3 pos = start;
  CHECK(swat3_sim_walk(sim, &pos, 0.5f, 1.0f));
  CHECK(pos.x == start.x && pos.z == start.z + 1.0f);
  pos = start;
  CHECK(swat3_sim_walk(sim, &pos, 1.0f, 0.5f));
  CHECK(pos.x == start.x + 1.0f && pos.z == start.z);
  CHECK(swat3_sim_walk(sim, &pos, 0.5f, 1.0f));
  CHECK(pos.x == start.x + 1.5f && pos.z == start.z);

  free(sim);
  return 0;
}

static int test_lean_shot_wall_clearance(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && !swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));
  struct swat3_plane planes[] = {
    { -1.f, 0.f, 0.f, -50.f }, { 0.f, 0.f, 1.f, -8.f }
  };
  struct swat3_vec3 verts[] = {
    { 50.f, 0.f, -30.f }, { 50.f, 0.f, 30.f },
    { 50.f, 100.f, 30.f }, { 50.f, 100.f, -30.f },
    { -20.f, 0.f, -8.f }, { 20.f, 0.f, -8.f },
    { 20.f, 100.f, -8.f }, { -20.f, 100.f, -8.f }
  };
  uint32_t indices[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
  struct swat3_scn_poly polys[] = {
    { .tex_name = "steel_wall", .alpha = 255, .num_verts = 4 },
    { .tex_name = "steel_wall", .alpha = 255, .num_verts = 4,
      .plane_idx = 1, .first_corner = 4 }
  };
  sim->loaded = 1;
  sim->nnpcs = sim->ndoors = 0;
  const struct swat3_scn saved_scn = sim->scn;
  sim->scn = (struct swat3_scn){
    .planes = planes, .nplanes = 2, .verts = verts, .nverts = 8,
    .indices = indices, .ncorners = 8, .polys = polys, .npolys = 2
  };

  const struct swat3_input_state in = {
    .actions = SWAT3_ACTION_BIT(SWAT3_ACTION_LEAN_RIGHT) | SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE)
  };
  sim->player.lean = 1.0f;
  swat3_sim_step(sim, &in);
  CHECK(sim->ndecals > 0 && fabsf(sim->decals[0].pos.z + 2.0f) < 0.1f);

  sim->scn = saved_scn;
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_death_cam_wall_clearance(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim);
  struct swat3_plane plane = { -1.f, 0.f, 0.f, -100.f };
  struct swat3_vec3 verts[] = {
    { 100.f, 0.f, -30.f }, { 100.f, 0.f, 30.f },
    { 100.f, 100.f, 30.f }, { 100.f, 100.f, -30.f }
  };
  uint32_t indices[] = { 0, 1, 2, 3 };
  struct swat3_scn_poly poly = { .tex_name = "steel_wall", .alpha = 255, .num_verts = 4 };
  sim->loaded = 1;
  sim->scn = (struct swat3_scn){
    .planes = &plane, .nplanes = 1, .verts = verts, .nverts = 4,
    .indices = indices, .ncorners = 4, .polys = &poly, .npolys = 1
  };

  const struct swat3_vec3 anchor = v3(0.f, 12.f, 0.f);
  const float desired[] = { 89.f, 90.f, 99.9f, 100.f, 100.1f };
  for (size_t i = 0; i < sizeof desired / sizeof desired[0]; i++) {
    const struct swat3_vec3 eye = swat3_sim_trace_camera_boom(sim, anchor,
                                                           v3(desired[i], 12.f, 0.f), 10.f);
    CHECK(fabsf(eye.x - fminf(desired[i], 90.f)) < 0.001f);
    CHECK(eye.y == anchor.y && eye.z == anchor.z);
  }
  free(sim);
  return 0;
}

static int test_subtick_render_interpolation(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_ui *ui = calloc(1, sizeof *ui);
  CHECK(sim && ui);
  CHECK(!swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));
  struct swat3_settings st;
  swat3_settings_defaults(&st);
  swat3_ui_init(ui);
  ui->screen = SWAT3_UI_IN_GAME;
  sim->loaded = 1;

  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, NULL);
  struct swat3_canvas c0, c5, c1;
  CHECK(!swat3_canvas_init(&c0, 160, 120));
  CHECK(!swat3_canvas_init(&c5, 160, 120));
  CHECK(!swat3_canvas_init(&c1, 160, 120));

  struct swat3_input_state in = {0};
  in.move_y = 1.0f;
  in.look_dx = 16.0f;
  swat3_ui_capture_interp_prev(ui, sim);
  swat3_sim_step(sim, &in);

  struct swat3_replay r0, r1;
  swat3_replay_init(&r0);
  swat3_sim_mix_replay(sim, &r0);
  const uint64_t h0 = swat3_replay_digest(&r0);

  swat3_ui_render_world_interp(ui, sim, &st, &c0, NULL, &tc, NULL, 0.0);
  swat3_ui_render_world_interp(ui, sim, &st, &c5, NULL, &tc, NULL, 0.5);
  swat3_ui_render_world_interp(ui, sim, &st, &c1, NULL, &tc, NULL, 1.0);

  const size_t bytes = (size_t)c0.w * c0.h * sizeof *c0.fb;
  CHECK(memcmp(c0.fb, c5.fb, bytes) != 0);
  CHECK(memcmp(c5.fb, c1.fb, bytes) != 0);
  CHECK(memcmp(c0.fb, c1.fb, bytes) != 0);

  swat3_replay_init(&r1);
  swat3_sim_mix_replay(sim, &r1);
  CHECK(swat3_replay_digest(&r1) == h0);

  sim->player.pitch_rad = -1.2f;
  ui->interp.player_pitch = -0.2f;
  /* At alpha 0.75 the blended pitch plus either preview reaches the limit. */
  swat3_ui_set_look_preview(ui, 0.0f, -0.5f);
  swat3_ui_render_world_interp(ui, sim, &st, &c0, NULL, &tc, NULL, 0.75);
  swat3_ui_set_look_preview(ui, 0.0f, -2.0f);
  swat3_ui_render_world_interp(ui, sim, &st, &c5, NULL, &tc, NULL, 0.75);
  CHECK(memcmp(c0.fb, c5.fb, bytes) == 0);
  CHECK(sim->player.pitch_rad == -1.2f);

  swat3_canvas_free(&c0);
  swat3_canvas_free(&c5);
  swat3_canvas_free(&c1);
  swat3_tex_cache_free(&tc);
  swat3_sim_shutdown(sim);
  free(ui);
  free(sim);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc == 2 && !strcmp(argv[1], "--net")) return test_join_addresses() || test_lan_browser() || test_scene_checkpoint_net() || test_net_loopback() ||
    test_initial_join_waits_for_hello() || test_cold_join_preserves_peers() || test_ready_peer_survives_timeouts() || test_buffered_inputs() || test_net_timeout() || test_net_desync();
  if (test_raster3d_and_png() != 0)
    return 1;
  if (test_skybox() != 0 || test_translucent_bsp() != 0 || test_scene_sprite_animation() != 0)
    return 1;
  if (test_campaign_texture_cache() != 0)
    return 1;
  if (test_sa_probes() != 0)
    return 1;
  if (test_sim_ai_ui_invariants() != 0)
    return 1;
  if (test_career_preparation() != 0)
    return 1;
  if (test_controller_bindings() != 0)
    return 1;
  if (test_keyboard_capture() != 0)
    return 1;
  if (test_options_flow() != 0)
    return 1;
  if (test_mod_selector() != 0)
    return 1;
  if (test_loading_deployment() != 0)
    return 1;
  if (test_pad_flow() != 0)
    return 1;
  if (test_real_mission_perf() != 0)
    return 1;
  if (test_corner_slide_favors_larger_component() != 0)
    return 1;
  if (test_lean_shot_wall_clearance() != 0)
    return 1;
  if (test_death_cam_wall_clearance() != 0)
    return 1;
  if (test_subtick_render_interpolation() != 0)
    return 1;
  return 0;
}
