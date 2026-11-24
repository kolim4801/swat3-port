/* SPDX-License-Identifier: GPL-3.0-or-later */
/* platform: SDL2 window, monotonic time, event pump + fixed-tick loop
 * runner driving core/loop (ARCHITECTURE.md: "SDL2, paths, KMSDRM-capable";
 * KMSDRM/opengles2 arrive with render/, L0-3). */
#ifndef SWAT3_PLATFORM_H
#define SWAT3_PLATFORM_H

#include <stdint.h>

/* Component id as listed in ARCHITECTURE.md / swat3_components(). */
const char *swat3_platform_component(void);

/* SDL_INIT_VIDEO + event subsystem. 0 on success, -1 on failure (logged). */
int swat3_platform_init(void);
void swat3_platform_shutdown(void);

/* Window (SDL_WINDOW_RESIZABLE, +FULLSCREEN_DESKTOP when fullscreen).
 * 0 on success, -1 on failure (logged). */
int swat3_platform_open_window(int w, int h, int fullscreen);
void swat3_platform_close_window(void);

/* The open SDL_Window* as void* (NULL when closed) — render/ backends
 * present into it; void* keeps this header SDL-free. */
void *swat3_platform_window(void);

/* Optional event sink, invoked for every polled SDL event before the
 * platform's own handling (input layer consumes them). The event is passed
 * as an opaque const void* (SDL_Event) — header stays SDL-free. */
typedef void (*swat3_event_sink_fn)(void *ctx, const void *sdl_event);
void swat3_platform_set_event_sink(swat3_event_sink_fn fn, void *ctx);

/* Relative mouse mode for the mouselook path (gameplay); menus switch it
 * back off when ui/ lands. 0 on success, -1 if the driver refuses (logged,
 * non-fatal — dummy/KMSDRM edge cases). */
int swat3_platform_set_relative_mouse(int on);

/* Render callback return flags (bitmask). */
#define SWAT3_RENDER_SCENE_READY 1 /* First frame of a new scene was presented. */
#define SWAT3_RENDER_ACTIVE      2 /* Interactive gameplay active; present continuously. */

/* Per-tick / per-frame callbacks of the fixed-tick loop. tickno starts at 1.
 * render() receives the interpolation alpha in [0,1]. Return a bitmask of
 * SWAT3_RENDER_* flags: set SWAT3_RENDER_SCENE_READY after presenting the
 * first frame of a new scene, and SWAT3_RENDER_ACTIVE while live rendering
 * should run at full display/VRR rate rather than idle menu pacing. */
struct swat3_loop_callbacks {
  void *ctx;
  void (*tick)(void *ctx, uint64_t tickno);
  int (*render)(void *ctx, double alpha);
};

/* Run the fixed-tick loop (SWAT3_TICK_RATE_HZ) until SDL quit / window
 * close, or until max_ticks ticks completed (0 = run until quit).
 * Returns 0, or -1 if called without an open window. */
int swat3_platform_run_loop(const struct swat3_loop_callbacks *cb,
                            uint64_t max_ticks);

#endif
