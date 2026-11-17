/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Software rasterizer (L0-3 stub): flat RGBA8 framebuffer, integer fill,
 * paint-order overwrite — the headless/CI/debug path and worst-case fallback
 * (family rule: first-class, same scene API). Grows into the real sw path
 * (texturing, z, spans) without changing the backend contract. Present
 * uploads the framebuffer through an SDL software renderer; creation is
 * tolerated to fail (dummy/offscreen windows) — then we rasterize and
 * read back headless, present is a logged no-op. */
#include "render/backend.h"

#include <SDL2/SDL.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"

struct soft_state {
  unsigned w, h;
  uint32_t *fb; /* 0xRRGGBBAA, top-down */
  SDL_Renderer *ren;
  SDL_Texture *tex;
};

static uint32_t pack_rgba(const struct swat3_rgba8 *c)
{
  return (uint32_t)c->r << 24 | (uint32_t)c->g << 16 | (uint32_t)c->b << 8 |
         (uint32_t)c->a;
}

static void fill_rect(struct soft_state *st, const struct swat3_quad *q)
{
  long x0 = q->x, y0 = q->y;
  long x1 = x0 + (long)q->w, y1 = y0 + (long)q->h;
  if (x0 < 0)
    x0 = 0;
  if (y0 < 0)
    y0 = 0;
  if (x1 > (long)st->w)
    x1 = (long)st->w;
  if (y1 > (long)st->h)
    y1 = (long)st->h;
  uint32_t px = pack_rgba(&q->c);
  for (long y = y0; y < y1; y++) {
    uint32_t *row = st->fb + (size_t)y * st->w;
    for (long x = x0; x < x1; x++)
      row[x] = px;
  }
}

static int soft_draw(void *v, const struct swat3_scene *s)
{
  struct soft_state *st = v;
  if (s->w != st->w || s->h != st->h) {
    swat3_log(SWAT3_LOG_ERROR, "render/soft",
              "scene %ux%u does not match target %ux%u", s->w, s->h, st->w,
              st->h);
    return -1;
  }
  uint32_t clear = pack_rgba(&s->clear);
  size_t n = (size_t)st->w * st->h;
  for (size_t i = 0; i < n; i++)
    st->fb[i] = clear;
  for (unsigned i = 0; i < s->nquads; i++)
    fill_rect(st, &s->quads[i]);
  return 0;
}

static int soft_readback(void *v, uint32_t *px, size_t n)
{
  struct soft_state *st = v;
  if (n < (size_t)st->w * st->h)
    return -1;
  memcpy(px, st->fb, (size_t)st->w * st->h * sizeof *px);
  return 0;
}

static int soft_present(void *v)
{
  struct soft_state *st = v;
  if (!st->ren) {
    static unsigned warned;
    if (!warned) {
      swat3_log(SWAT3_LOG_WARN, "render/soft",
                "headless mode: no SDL renderer, frame not presented");
      warned = 1;
    }
    return 0;
  }
  if (SDL_UpdateTexture(st->tex, NULL, st->fb, (int)(st->w * sizeof(uint32_t))) != 0) {
    swat3_log(SWAT3_LOG_ERROR, "render/soft", "SDL_UpdateTexture: %s",
              SDL_GetError());
    return -1;
  }
  if (SDL_RenderCopy(st->ren, st->tex, NULL, NULL) != 0) {
    swat3_log(SWAT3_LOG_ERROR, "render/soft", "SDL_RenderCopy: %s",
              SDL_GetError());
    return -1;
  }
  SDL_RenderPresent(st->ren);
  return 0;
}

static void soft_destroy(void *v)
{
  struct soft_state *st = v;
  if (!st)
    return;
  if (st->tex)
    SDL_DestroyTexture(st->tex);
  if (st->ren)
    SDL_DestroyRenderer(st->ren);
  free(st->fb);
  free(st);
}

const struct swat3_backend_ops swat3_soft_ops = {
  "soft", soft_draw, soft_readback, soft_present, soft_destroy
};

void *swat3_soft_create(void *sdl_window, unsigned w, unsigned h)
{
  struct soft_state *st = calloc(1, sizeof *st);
  if (!st)
    return NULL;
  st->w = w;
  st->h = h;
  /* Reject dimensions whose framebuffer size would wrap size_t (public API —
   * callers may pass anything; the window path is bounded by SDL). */
  if (w == 0 || h == 0 || (size_t)h > SIZE_MAX / w / sizeof *st->fb) {
    swat3_log(SWAT3_LOG_ERROR, "render/soft", "invalid target %ux%u", w, h);
    free(st);
    return NULL;
  }
  st->fb = malloc((size_t)w * h * sizeof *st->fb);
  if (!st->fb) {
    free(st);
    return NULL;
  }
  if (sdl_window) {
    st->ren = SDL_CreateRenderer((SDL_Window *)sdl_window, -1,
                                 SDL_RENDERER_SOFTWARE);
    if (st->ren) {
      st->tex = SDL_CreateTexture(
          st->ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STREAMING,
          (int)w, (int)h);
      if (!st->tex) {
        swat3_log(SWAT3_LOG_WARN, "render/soft", "SDL_CreateTexture: %s",
                  SDL_GetError());
        SDL_DestroyRenderer(st->ren);
        st->ren = NULL;
      }
    } else {
      /* Not fatal: dummy/offscreen windows may lack a framebuffer —
       * rasterize + readback still work (headless/CI mode). */
      swat3_log(SWAT3_LOG_WARN, "render/soft",
                "no SDL software renderer (%s) — continuing headless",
                SDL_GetError());
    }
  }
  return st;
}
