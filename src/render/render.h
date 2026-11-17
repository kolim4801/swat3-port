/* SPDX-License-Identifier: GPL-3.0-or-later */
/* render: one scene API, two first-class present paths (ARCHITECTURE per
 * MASTER-PLAN §4): GLES2 (SDL_Renderer, driver forced — Mali-G31/Panfrost on
 * VIM1S, llvmpipe/offscreen on CI) and an in-engine software rasterizer
 * (headless/CI/debug + worst-case fallback; family rule). L0-3: internal
 * resolution == window resolution; output scaling (fit/integer/nearest/
 * linear) arrives with the real 3D path. Header stays SDL-free: the platform
 * layer owns the window and hands it over as void*. */
#ifndef SWAT3_RENDER_H
#define SWAT3_RENDER_H

#include <stddef.h>
#include <stdint.h>

/* Component id as listed in ARCHITECTURE.md / swat3_components(). */
const char *swat3_render_component(void);

/* Straight RGBA8, byte components (packed MSB->LSB as 0xRRGGBBAA). */
struct swat3_rgba8 {
  uint8_t r, g, b, a;
};

/* Flat colored quad — the L0 scene primitive (grows into the 3D scene graph
 * with the real renderer; geometry stays backend-agnostic either way). */
struct swat3_quad {
  int x, y; /* top-left in scene pixel space */
  unsigned w, h;
  struct swat3_rgba8 c;
};

/* Resolution-bound scene: clear color + paint-order quad list. Static
 * capacity keeps scenes alloc-free and replay-friendly (L0 pattern: 25). */
#define SWAT3_SCENE_MAX_QUADS 64
struct swat3_scene {
  unsigned w, h;
  struct swat3_rgba8 clear;
  unsigned nquads;
  struct swat3_quad quads[SWAT3_SCENE_MAX_QUADS];
};

/* Deterministic, asset-free test pattern (MASTER-PLAN §8 L0 gate): clear
 * border, 8x 75%-amplitude color bars over the top half, 16-step gray ramp
 * over the bottom half, red 8x8 center marker. Same w/h -> bit-identical
 * scene, so both present paths (and future replay hashes) share one truth. */
void swat3_scene_test_pattern(struct swat3_scene *s, unsigned w, unsigned h);

/* Present paths. AUTO = GLES2, falling back to SOFT when unavailable
 * (dummy video driver, EGL-less CI) — software stays first-class. */
enum swat3_render_path {
  SWAT3_RENDER_GLES2,
  SWAT3_RENDER_SOFT,
  SWAT3_RENDER_AUTO
};

/* Opaque renderer (backend state + ops, defined in render.c). */
struct swat3_renderer;

/* Create a renderer for the given SDL_Window* (as void*; NULL is allowed
 * for SWAT3_RENDER_SOFT: headless rasterize/readback without presenting).
 * Returns NULL on failure (AUTO never fails unless SOFT cannot allocate). */
struct swat3_renderer *swat3_renderer_create(enum swat3_render_path path,
                                            void *sdl_window, unsigned w,
                                            unsigned h);
void swat3_renderer_destroy(struct swat3_renderer *r);

/* Rasterize the scene (scene and renderer resolutions must match). */
int swat3_renderer_draw(struct swat3_renderer *r, const struct swat3_scene *s);

/* Read back the drawn frame as w*h top-down 0xRRGGBBAA pixels. Valid
 * between draw() and present() (GL backbuffer content is undefined after
 * a swap). Software path reads the engine framebuffer directly. */
int swat3_renderer_readback(struct swat3_renderer *r, uint32_t *px, size_t n);

/* Put the drawn frame on screen (no-op-with-warning in headless soft mode). */
int swat3_renderer_present(struct swat3_renderer *r);

/* Active backend name ("gles2" / "soft") — AUTO reports what it picked. */
const char *swat3_renderer_name(const struct swat3_renderer *r);

#endif
