/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GLES2 present path: SDL_Renderer explicitly forced to "opengles2"
 * (Mali-G31/Panfrost on VIM1S, Mesa on MSI Claw, llvmpipe offscreen on CI). */
#include "render/backend.h"

#include <SDL2/SDL.h>
#include <stdlib.h>

#include "core/log.h"
#include "core/lsan.h"

struct gles2_state {
  unsigned w, h;
  SDL_Renderer *ren;
  SDL_Texture *stream_tex;
};

static int gles2_driver_index(void)
{
  int n = SDL_GetNumRenderDrivers();
  for (int i = 0; i < n; i++) {
    SDL_RendererInfo info;
    if (SDL_GetRenderDriverInfo(i, &info) == 0 && info.name &&
        SDL_strcasecmp(info.name, "opengles2") == 0)
      return i;
  }
  return -1;
}

static int gles2_draw(void *v, const struct swat3_scene *s)
{
  struct gles2_state *st = v;
  if (s->w != st->w || s->h != st->h) {
    swat3_log(SWAT3_LOG_ERROR, "render/gles2",
              "scene %ux%u does not match target %ux%u", s->w, s->h, st->w,
              st->h);
    return -1;
  }
  if (s->fb) {
    /* OpenGL ES 2.0 native GL_RGBA byte-order is SDL_PIXELFORMAT_ABGR8888
     * on little-endian hosts ([R, G, B, A] in memory). */
    if (!st->stream_tex) {
      st->stream_tex = SDL_CreateTexture(
          st->ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING,
          (int)st->w, (int)st->h);
      if (!st->stream_tex) {
        swat3_log(SWAT3_LOG_ERROR, "render/gles2",
                  "SDL_CreateTexture: %s", SDL_GetError());
        return -1;
      }
      /* A framebuffer is an opaque replacement, including pixels whose
       * source alpha happens to be zero. Never blend with the previous frame. */
      if (SDL_SetTextureBlendMode(st->stream_tex, SDL_BLENDMODE_NONE) != 0)
        return -1;
#if SDL_VERSION_ATLEAST(2, 0, 12)
      if (SDL_SetTextureScaleMode(st->stream_tex, SDL_ScaleModeNearest) != 0)
        return -1;
#endif
    }
    void *dst_pixels = NULL;
    int pitch = 0;
    if (SDL_LockTexture(st->stream_tex, NULL, &dst_pixels, &pitch) != 0) {
      swat3_log(SWAT3_LOG_ERROR, "render/gles2",
                "SDL_LockTexture: %s", SDL_GetError());
      return -1;
    }
    for (unsigned y = 0; y < st->h; y++) {
      const uint32_t *src = s->fb + (size_t)y * st->w;
      uint8_t *dst = (uint8_t *)dst_pixels + (size_t)y * (size_t)pitch;
      for (unsigned x = 0; x < st->w; x++) {
        uint32_t px = src[x]; /* 0xRRGGBBAA */
        dst[x * 4u + 0] = (uint8_t)((px >> 24) & 0xffu);
        dst[x * 4u + 1] = (uint8_t)((px >> 16) & 0xffu);
        dst[x * 4u + 2] = (uint8_t)((px >> 8)  & 0xffu);
        dst[x * 4u + 3] = (uint8_t)(px & 0xffu);
      }
    }
    SDL_UnlockTexture(st->stream_tex);
    if (SDL_RenderCopy(st->ren, st->stream_tex, NULL, NULL) != 0) {
      swat3_log(SWAT3_LOG_ERROR, "render/gles2",
                "SDL_RenderCopy: %s", SDL_GetError());
      return -1;
    }
    return 0;
  }

  SDL_SetRenderDrawBlendMode(st->ren, SDL_BLENDMODE_NONE);
  if (SDL_SetRenderDrawColor(st->ren, s->clear.r, s->clear.g, s->clear.b,
                             s->clear.a) != 0 ||
      SDL_RenderClear(st->ren) != 0) {
    swat3_log(SWAT3_LOG_ERROR, "render/gles2", "clear: %s", SDL_GetError());
    return -1;
  }
  for (unsigned i = 0; i < s->nquads; i++) {
    const struct swat3_quad *q = &s->quads[i];
    SDL_Rect r = { q->x, q->y, (int)q->w, (int)q->h };
    if (SDL_SetRenderDrawColor(st->ren, q->c.r, q->c.g, q->c.b, q->c.a) != 0 ||
        SDL_RenderFillRect(st->ren, &r) != 0) {
      swat3_log(SWAT3_LOG_ERROR, "render/gles2", "fill quad %u: %s", i,
                SDL_GetError());
      return -1;
    }
  }
  return 0;
}

static int gles2_readback(void *v, uint32_t *px, size_t n)
{
  struct gles2_state *st = v;
  if (n < (size_t)st->w * st->h)
    return -1;
  SDL_Rect rect = { 0, 0, (int)st->w, (int)st->h };
  if (SDL_RenderReadPixels(st->ren, &rect, SDL_PIXELFORMAT_RGBA8888, px,
                           (int)(st->w * sizeof(uint32_t))) != 0) {
    swat3_log(SWAT3_LOG_ERROR, "render/gles2", "SDL_RenderReadPixels: %s",
              SDL_GetError());
    return -1;
  }
  return 0;
}

static int gles2_present(void *v)
{
  struct gles2_state *st = v;
  SDL_RenderPresent(st->ren);
  return 0;
}

static void *gles2_teardown(void *v)
{
  struct gles2_state *st = v;
  if (!st)
    return NULL;
  if (st->stream_tex)
    SDL_DestroyTexture(st->stream_tex);
  SDL_Renderer *ren = st->ren;
  free(st);
  return ren;
}

const struct swat3_backend_ops swat3_gles2_ops = {
  "gles2", gles2_draw, gles2_readback, gles2_present, gles2_teardown
};

void *swat3_gles2_create(void *sdl_window, unsigned w, unsigned h)
{
  if (!sdl_window)
    return NULL;
  int idx = gles2_driver_index();
  if (idx < 0) {
    swat3_log(SWAT3_LOG_WARN, "render/gles2",
              "SDL build has no opengles2 render driver");
    return NULL;
  }
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
  swat3_lsan_external_begin();
  SDL_Renderer *ren = SDL_CreateRenderer((SDL_Window *)sdl_window, idx, SDL_RENDERER_PRESENTVSYNC);
  if (!ren) /* Headless/older drivers may not expose swap interval support. */
    ren = SDL_CreateRenderer((SDL_Window *)sdl_window, idx, 0);
  swat3_lsan_external_end();
  if (!ren) {
    swat3_log(SWAT3_LOG_WARN, "render/gles2",
              "opengles2 renderer unavailable: %s", SDL_GetError());
    return NULL;
  }
  struct gles2_state *st = calloc(1, sizeof *st);
  if (!st) {
    swat3_lsan_external_begin();
    SDL_DestroyRenderer(ren);
    swat3_lsan_external_end();
    return NULL;
  }
  st->w = w;
  st->h = h;
  st->ren = ren;
  return st;
}
