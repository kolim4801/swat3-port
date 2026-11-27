/* SPDX-License-Identifier: GPL-3.0-or-later */
/* SDL accelerated presentation: GLES2 on Linux and Metal on macOS. */
#include "render/backend.h"

#include <SDL2/SDL.h>
#include <stdlib.h>
#include <string.h>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && SDL_BYTEORDER == SDL_LIL_ENDIAN
#include <arm_neon.h>
#endif

#include "core/log.h"
#include "core/lsan.h"

struct stream_state {
  unsigned w, h;
  SDL_Renderer *ren;
  SDL_Texture *stream_tex;
  int streamed_frame;
};

static int stream_driver_index(const char *driver)
{
  int n = SDL_GetNumRenderDrivers();
  for (int i = 0; i < n; i++) {
    SDL_RendererInfo info;
    if (SDL_GetRenderDriverInfo(i, &info) == 0 && info.name &&
        SDL_strcasecmp(info.name, driver) == 0)
      return i;
  }
  return -1;
}

/* The byte-swap builtin lets the compiler convert multiple canvas words
 * to RGBA bytes at once. */
static void copy_rgba_row(uint8_t *restrict dst, const uint32_t *restrict src, unsigned width)
{
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
  memcpy(dst, src, (size_t)width * sizeof *src);
#else
  unsigned x = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
  for (; width - x >= 4u; x += 4u) {
    uint8x16_t px = vld1q_u8((const uint8_t *)(src + x));
    vst1q_u8(dst + (size_t)x * 4u, vrev32q_u8(px));
  }
#endif
  for (; x < width; x++) {
    const uint32_t rgba = __builtin_bswap32(src[x]);
    memcpy(dst + (size_t)x * sizeof rgba, &rgba, sizeof rgba);
  }
#endif
}

static int stream_draw(void *v, const struct swat3_scene *s)
{
  struct stream_state *st = v;
  st->streamed_frame = 0;
  if (s->w != st->w || s->h != st->h) {
    swat3_log(SWAT3_LOG_ERROR, "render/stream",
              "scene %ux%u does not match target %ux%u", s->w, s->h, st->w,
              st->h);
    return -1;
  }
  if (s->fb) {
    /* Use RGBA bytes regardless of host integer endianness. */
    if (!st->stream_tex) {
      st->stream_tex = SDL_CreateTexture(
          st->ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
          (int)st->w, (int)st->h);
      if (!st->stream_tex) {
        swat3_log(SWAT3_LOG_ERROR, "render/stream",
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
      swat3_log(SWAT3_LOG_ERROR, "render/stream",
                "SDL_LockTexture: %s", SDL_GetError());
      return -1;
    }
    for (unsigned y = 0; y < st->h; y++) {
      const uint32_t *src = s->fb + (size_t)y * st->w;
      uint8_t *dst = (uint8_t *)dst_pixels + (size_t)y * (size_t)pitch;
      copy_rgba_row(dst, src, st->w);
    }
    SDL_UnlockTexture(st->stream_tex);
    if (SDL_RenderCopy(st->ren, st->stream_tex, NULL, NULL) != 0) {
      swat3_log(SWAT3_LOG_ERROR, "render/stream",
                "SDL_RenderCopy: %s", SDL_GetError());
      return -1;
    }
    st->streamed_frame = 1;
    return 0;
  }

  SDL_SetRenderDrawBlendMode(st->ren, SDL_BLENDMODE_NONE);
  if (SDL_SetRenderDrawColor(st->ren, s->clear.r, s->clear.g, s->clear.b,
                             s->clear.a) != 0 ||
      SDL_RenderClear(st->ren) != 0) {
    swat3_log(SWAT3_LOG_ERROR, "render/stream", "clear: %s", SDL_GetError());
    return -1;
  }
  for (unsigned i = 0; i < s->nquads; i++) {
    const struct swat3_quad *q = &s->quads[i];
    SDL_Rect r = { q->x, q->y, (int)q->w, (int)q->h };
    if (SDL_SetRenderDrawColor(st->ren, q->c.r, q->c.g, q->c.b, q->c.a) != 0 ||
        SDL_RenderFillRect(st->ren, &r) != 0) {
      swat3_log(SWAT3_LOG_ERROR, "render/stream", "fill quad %u: %s", i,
                SDL_GetError());
      return -1;
    }
  }
  return 0;
}

static int stream_readback(void *v, uint32_t *px, size_t n)
{
  struct stream_state *st = v;
  if (n < (size_t)st->w * st->h)
    return -1;
  SDL_Rect rect = { 0, 0, (int)st->w, (int)st->h };
  int output_w, output_h;
  if (SDL_GetRendererOutputSize(st->ren, &output_w, &output_h) != 0)
    return -1;

  SDL_Texture *capture = NULL;
  SDL_Texture *previous = SDL_GetRenderTarget(st->ren);
  int result = 0;
  if (st->streamed_frame && (output_w != rect.w || output_h != rect.h)) {
    /* Present scales to the window. Capture at the original scene resolution
     * so output scaling and fullscreen never crop or resample the image. */
    capture = SDL_CreateTexture(st->ren, SDL_PIXELFORMAT_ABGR8888,
                                SDL_TEXTUREACCESS_TARGET, rect.w, rect.h);
    if (!capture || SDL_SetRenderTarget(st->ren, capture) != 0 ||
        SDL_RenderCopy(st->ren, st->stream_tex, NULL, NULL) != 0)
      result = -1;
  }

  if (result == 0)
    result = SDL_RenderReadPixels(st->ren, &rect, SDL_PIXELFORMAT_RGBA8888,
                                 px, (int)(st->w * sizeof *px));
  if (result != 0)
    swat3_log(SWAT3_LOG_ERROR, "render/stream", "frame readback: %s", SDL_GetError());
  if (capture) {
    if (SDL_SetRenderTarget(st->ren, previous) != 0)
      result = -1;
    SDL_DestroyTexture(capture);
  }
  return result;
}

static int stream_present(void *v)
{
  struct stream_state *st = v;
  SDL_RenderPresent(st->ren);
  return 0;
}

static void *stream_teardown(void *v)
{
  struct stream_state *st = v;
  if (!st)
    return NULL;
  if (st->stream_tex)
    SDL_DestroyTexture(st->stream_tex);
  SDL_Renderer *ren = st->ren;
  free(st);
  return ren;
}

const struct swat3_backend_ops swat3_gles2_ops = {
  "gles2", stream_draw, stream_readback, stream_present, stream_teardown
};

static void *stream_create(void *sdl_window, unsigned w, unsigned h, const char *driver)
{
  if (!sdl_window)
    return NULL;
  int idx = stream_driver_index(driver);
  if (idx < 0) {
    swat3_log(SWAT3_LOG_WARN, "render/stream",
              "SDL build has no %s render driver", driver);
    return NULL;
  }
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
  const char *vsync_hint = SDL_GetHint(SDL_HINT_RENDER_VSYNC);
  const Uint32 ren_flags = (vsync_hint && !strcmp(vsync_hint, "0"))
                         ? 0u : SDL_RENDERER_PRESENTVSYNC;
  swat3_lsan_external_begin();
  SDL_Renderer *ren = SDL_CreateRenderer((SDL_Window *)sdl_window, idx, ren_flags);
  if (!ren && ren_flags) /* Headless/older drivers may not expose swap interval support. */
    ren = SDL_CreateRenderer((SDL_Window *)sdl_window, idx, 0);
  swat3_lsan_external_end();
  if (!ren) {
    swat3_log(SWAT3_LOG_WARN, "render/stream",
              "%s renderer unavailable: %s", driver, SDL_GetError());
    return NULL;
  }
  struct stream_state *st = calloc(1, sizeof *st);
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

void *swat3_gles2_create(void *sdl_window, unsigned w, unsigned h)
{
  return stream_create(sdl_window, w, h, "opengles2");
}

#if defined(__APPLE__)
const struct swat3_backend_ops swat3_metal_ops = {
  "metal", stream_draw, stream_readback, stream_present, stream_teardown
};

void *swat3_metal_create(void *sdl_window, unsigned w, unsigned h)
{
  return stream_create(sdl_window, w, h, "metal");
}
#endif
