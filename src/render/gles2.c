/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GLES2 present path (L0-3): SDL_Renderer with the driver explicitly forced
 * to "opengles2" (AGENTS.md rule 4 / MASTER-PLAN §4 — first-class on
 * Mali-G31/Panfrost, llvmpipe via the offscreen driver headless). Uses only
 * the SDL 2D renderer API; the dedicated shader/3D scene path grows from
 * here without touching the scene API. */
#include "render/backend.h"

#include <SDL2/SDL.h>
#include <stdlib.h>

#include "core/log.h"

struct gles2_state {
  unsigned w, h;
  SDL_Renderer *ren;
};

/* Find the opengles2 driver by name instead of mutating the process-global
 * SDL_HINT_RENDER_DRIVER (an explicit index is side-effect free). */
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
  /* Clip to the allocated dimensions: the window is resizable and the live
   * render target may be larger — reading all of it would overflow px. */
  SDL_Rect r = { 0, 0, (int)st->w, (int)st->h };
  if (SDL_RenderReadPixels(st->ren, &r, SDL_PIXELFORMAT_RGBA8888, px,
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

static void gles2_destroy(void *v)
{
  struct gles2_state *st = v;
  if (!st)
    return;
  if (st->ren)
    SDL_DestroyRenderer(st->ren);
  free(st);
}

const struct swat3_backend_ops swat3_gles2_ops = {
  "gles2", gles2_draw, gles2_readback, gles2_present, gles2_destroy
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
  SDL_Renderer *ren = SDL_CreateRenderer((SDL_Window *)sdl_window, idx, 0);
  if (!ren) {
    swat3_log(SWAT3_LOG_WARN, "render/gles2",
              "opengles2 renderer unavailable: %s", SDL_GetError());
    return NULL;
  }
  struct gles2_state *st = calloc(1, sizeof *st);
  if (!st) {
    SDL_DestroyRenderer(ren);
    return NULL;
  }
  st->w = w;
  st->h = h;
  st->ren = ren;
  return st;
}
