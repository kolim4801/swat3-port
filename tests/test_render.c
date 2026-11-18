/* SPDX-License-Identifier: GPL-3.0-or-later */
/* L0-3 gate (MASTER-PLAN §8): the deterministic test-pattern scene must
 * render via BOTH present paths — GLES2 (SDL opengles2 driver, real EGL
 * context through the offscreen video driver) and the in-engine software
 * rasterizer — at 640x480 and 800x600, bit-exact at every probe.
 * Expected colors/geometry are re-derived here on purpose: the test is the
 * spec, not an echo of scene.c. Run under SDL_VIDEODRIVER=offscreen.
 * Part 1 needs no SDL video at all (pure software path). */
#include <SDL2/SDL.h>
#include <stddef.h>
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
  swat3_canvas_draw_scn(c,&cam,&scn,NULL,NULL);
  size_t mid=(size_t)(c->h/2)*c->w+c->w/2;
  CHECK((c->fb[mid-c->h/6]>>24)==0); /* no artificial minimum brightness */
  CHECK((c->fb[mid+c->h/6]>>24)==200);
  CHECK(((c->fb[mid+c->h/6]>>16)&255)==100);
  CHECK(((c->fb[mid+c->h/6]>>8)&255)==50);
  CHECK((c->fb[mid]>>24)>90 && (c->fb[mid]>>24)<110); /* bilinear */
  uint32_t center=c->fb[mid];
  struct swat3_scn_submodel brush = {
    .npolys = 1, .polys = &poly, .nverts = 4, .verts = verts,
    .ncorners = 4, .indices = indices, .uvs = uv
  };
  scn.npolys = 0;
  scn.nsubmodels = 1;
  scn.submodels = &brush;
  struct swat3_submodel_xfm xform = {0};
  swat3_canvas_draw_scn(c,&cam,&scn,&xform,NULL);
  CHECK(c->fb[mid]==center); /* brushes sample their polygon lightmap too */
  cam.flashlight_on=1;
  swat3_canvas_draw_scn(c,&cam,&scn,&xform,NULL);
  CHECK((c->fb[mid]>>24)>(center>>24));
  cam.flashlight_on=0;
  const struct swat3_image *texture=swat3_tex_cache_get(cache,"test-wall",1);
  CHECK(texture && texture->px);
  for (size_t i=0;i<(size_t)texture->w*texture->h;i++) texture->px[i]=0x804020ff;
  swat3_canvas_draw_scn(c,&cam,&scn,&xform,cache);
  CHECK((c->fb[mid+c->h/6]>>24)==100);
  CHECK(((c->fb[mid+c->h/6]>>16)&255)==25);
  CHECK(((c->fb[mid+c->h/6]>>8)&255)==6);
  return 0;
}

static int exercise(SDL_Window **windows, struct swat3_renderer_present *present)
{
  /* Cropped strip sampling, clipping and invalid source regions. */
  struct swat3_canvas crop;CHECK(swat3_canvas_init(&crop,4,2)==0);
  uint32_t strip[]={0xff0000ff,0xff0000ff,0x00ff00ff,0x0000ffff};
  struct swat3_image image_strip={4,1,strip};
  swat3_canvas_clear(&crop,0x112233ff);
  swat3_canvas_blit_region_scaled(&crop,&image_strip,2,0,2,1,-2,0,4,2,0);
  CHECK(crop.fb[0]==0x0000ffff&&crop.fb[1]==0x0000ffff&&crop.fb[2]==0x112233ff);
  swat3_canvas_blit_region_scaled(&crop,&image_strip,3,0,2,1,0,0,4,2,0);
  CHECK(crop.fb[0]==0x0000ffff&&crop.fb[2]==0x112233ff);
  swat3_canvas_free(&crop);
  static const struct {
    unsigned w, h;
  } k_res[] = { { 640, 480 }, { 800, 600 } };
  const size_t nres = sizeof k_res / sizeof k_res[0];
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

  /* --- part 2: both paths through SDL (offscreen gives GLES2 real EGL) --- */
  CHECK(SDL_Init(SDL_INIT_VIDEO) == 0);
  static const enum swat3_render_path paths[] = {
    SWAT3_RENDER_GLES2, SWAT3_RENDER_SOFT, SWAT3_RENDER_AUTO
  };
  static const char *want_name[] = { "gles2", "soft", "gles2" };
  for (size_t p = 0; p < 3; p++) {
    for (size_t r = 0; r < nres; r++) {
      unsigned w = k_res[r].w, h = k_res[r].h;
      char ctx[32];
      snprintf(ctx, sizeof ctx, "%s %ux%u", want_name[p], w, h);
      g_ctx = ctx;

      swat3_lsan_external_begin();
      SDL_Window *win = SDL_CreateWindow(
          "swat3port-testpattern", 0, 0, (int)w, (int)h,
          SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
      swat3_lsan_external_end();
      CHECK(win != NULL);
      struct swat3_renderer *ren =
          swat3_renderer_create(paths[p], win, w, h);
      CHECK(ren != NULL);
      CHECK(!strcmp(swat3_renderer_name(ren), want_name[p]));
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

int main(void)
{
  SDL_Window *windows[6] = { NULL };
  struct swat3_renderer_present present[6] = { { NULL } };
  int rc = exercise(windows, present);
  if (!rc) swat3_lsan_engine_check("test_render");
  for (size_t i = 0; i < 6; i++) {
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
