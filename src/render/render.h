/* SPDX-License-Identifier: GPL-3.0-or-later */
/* render: one scene API, two first-class present paths (MASTER-PLAN §4):
 * GLES2 (SDL_Renderer forced to "opengles2") and software rasterizer. */
#ifndef SWAT3_RENDER_H
#define SWAT3_RENDER_H

#include <stddef.h>
#include <stdint.h>

const char *swat3_render_component(void);

struct swat3_rgba8 {
  uint8_t r, g, b, a;
};

struct swat3_quad {
  int x, y;
  unsigned w, h;
  struct swat3_rgba8 c;
};

#define SWAT3_SCENE_MAX_QUADS 64
struct swat3_scene {
  unsigned w, h;
  struct swat3_rgba8 clear;
  unsigned nquads;
  struct swat3_quad quads[SWAT3_SCENE_MAX_QUADS];
  /* Optional full-frame 0xRRGGBBAA buffer (3D rasterizer + UI). When NULL,
   * backends draw clear + quads[] (preserving L0 test-pattern parity). */
  const uint32_t *fb;
  const uint32_t *world_fb;
  int hud_unchanged;
  unsigned world_gl_tex;
  unsigned world_w, world_h;
};

void swat3_scene_test_pattern(struct swat3_scene *s, unsigned w, unsigned h);

enum swat3_render_path {
  SWAT3_RENDER_GLES2,
  SWAT3_RENDER_SOFT,
  SWAT3_RENDER_AUTO
};

struct swat3_renderer;

/* Caller-owned SDL cleanup token. No engine allocation survives teardown.
 * The window remains owned by its creator, as with renderer_destroy(). */
struct swat3_renderer_present {
  void *sdl_renderer;
};

struct swat3_renderer *swat3_renderer_create(enum swat3_render_path path,
                                            void *sdl_window, unsigned w,
                                            unsigned h);
void swat3_renderer_destroy(struct swat3_renderer *r);
/* Consumes r (including its wrapper); only the SDL renderer/window stay live.
 * After an optional engine leak check, release the token, then the window.
 * Do not pass the consumed r to any API, including renderer_destroy(). */
struct swat3_renderer_present swat3_renderer_teardown(struct swat3_renderer *r);
void swat3_renderer_destroy_present(struct swat3_renderer_present *present);

int swat3_renderer_draw(struct swat3_renderer *r, const struct swat3_scene *s);
int swat3_renderer_readback(struct swat3_renderer *r, uint32_t *px, size_t n);
int swat3_renderer_present(struct swat3_renderer *r);
const char *swat3_renderer_name(const struct swat3_renderer *r);

#endif
