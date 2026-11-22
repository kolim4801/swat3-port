/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Scene API and backend dispatch. AUTO prefers the native accelerated presenter. */
#include "render/render.h"

#include <stdlib.h>
#include <SDL2/SDL.h>

#include "core/log.h"
#include "core/lsan.h"
#include "render/backend.h"

const char *swat3_render_component(void)
{
  return "render";
}

struct swat3_renderer {
  const struct swat3_backend_ops *ops;
  void *state;
};

struct swat3_renderer *swat3_renderer_create(enum swat3_render_path path,
                                            void *sdl_window, unsigned w,
                                            unsigned h)
{
  struct swat3_renderer *r = calloc(1, sizeof *r);
  if (!r)
    return NULL;

#if defined(__APPLE__)
  if (path == SWAT3_RENDER_AUTO) {
    r->state = swat3_metal_create(sdl_window, w, h);
    if (r->state)
      r->ops = &swat3_metal_ops;
  }
#endif

  if (!r->ops && (path == SWAT3_RENDER_GLES2 || path == SWAT3_RENDER_AUTO)) {
    r->state = swat3_gles2_create(sdl_window, w, h);
    if (r->state) {
      r->ops = &swat3_gles2_ops;
    } else if (path == SWAT3_RENDER_GLES2) {
      free(r);
      return NULL;
    }
  }
  if (!r->ops) { /* SOFT, or AUTO after a GLES2 miss */
    r->state = swat3_soft_create(sdl_window, w, h);
    if (!r->state) {
      free(r);
      return NULL;
    }
    r->ops = &swat3_soft_ops;
    if (path == SWAT3_RENDER_AUTO)
      swat3_log(SWAT3_LOG_WARN, "render",
                "auto: falling back to software rasterizer");
  }
  return r;
}

struct swat3_renderer_present swat3_renderer_teardown(struct swat3_renderer *r)
{
  struct swat3_renderer_present present = { NULL };
  if (!r)
    return present;
  present.sdl_renderer = r->ops->teardown(r->state);
  free(r);
  return present;
}

void swat3_renderer_destroy_present(struct swat3_renderer_present *present)
{
  if (!present || !present->sdl_renderer)
    return;
  swat3_lsan_external_begin();
  SDL_DestroyRenderer(present->sdl_renderer);
  swat3_lsan_external_end();
  present->sdl_renderer = NULL;
}

void swat3_renderer_destroy(struct swat3_renderer *r)
{
  struct swat3_renderer_present present = swat3_renderer_teardown(r);
  swat3_renderer_destroy_present(&present);
}

int swat3_renderer_draw(struct swat3_renderer *r, const struct swat3_scene *s)
{
  return r->ops->draw(r->state, s);
}

int swat3_renderer_readback(struct swat3_renderer *r, uint32_t *px, size_t n)
{
  return r->ops->readback(r->state, px, n);
}

int swat3_renderer_present(struct swat3_renderer *r)
{
  return r->ops->present(r->state);
}

const char *swat3_renderer_name(const struct swat3_renderer *r)
{
  return r->ops->name;
}
