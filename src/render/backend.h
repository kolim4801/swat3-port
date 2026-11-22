/* SPDX-License-Identifier: GPL-3.0-or-later */
/* render internal: backend vtable shared by gles2.c and soft.c. Not installed,
 * not part of the public scene API. */
#ifndef SWAT3_RENDER_BACKEND_H
#define SWAT3_RENDER_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#include "render/render.h"

struct swat3_backend_ops {
  const char *name;
  int (*draw)(void *state, const struct swat3_scene *s);
  int (*readback)(void *state, uint32_t *px, size_t n);
  int (*present)(void *state);
  /* Free engine state/textures, return the live SDL renderer (or NULL). */
  void *(*teardown)(void *state);
};

/* Creation returns NULL on failure (reason logged). soft_create tolerates
 * sdl_window == NULL (headless/CI mode: rasterize + readback only). */
void *swat3_gles2_create(void *sdl_window, unsigned w, unsigned h);
void *swat3_soft_create(void *sdl_window, unsigned w, unsigned h);

extern const struct swat3_backend_ops swat3_gles2_ops;
extern const struct swat3_backend_ops swat3_soft_ops;

#if defined(__APPLE__)
void *swat3_metal_create(void *sdl_window, unsigned w, unsigned h);
extern const struct swat3_backend_ops swat3_metal_ops;
#endif

#endif
