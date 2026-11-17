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

int main(void)
{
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

      SDL_Window *win = SDL_CreateWindow(
          "swat3port-testpattern", 0, 0, (int)w, (int)h,
          SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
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
      swat3_renderer_destroy(ren);
      SDL_DestroyWindow(win);
    }
  }
  SDL_Quit();

  free(fb);
  free(fb2);
  puts("test_render OK");
  return 0;
}
