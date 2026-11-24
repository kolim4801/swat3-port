/* SPDX-License-Identifier: GPL-3.0-or-later */
/* platform (L0-2): SDL2 window + fixed-tick loop runner. Timing via
 * SDL_GetPerformanceCounter; frame deltas feed core/loop's accumulator
 * (clamped there — hang guards live with the determinism math). */
#include "platform/platform.h"

#include <SDL2/SDL.h>

#include "core/log.h"
#include "core/loop.h"
#include "core/lsan.h"

static SDL_Window *g_window;
static struct { swat3_event_sink_fn fn; void *ctx; } g_sink;

void swat3_platform_set_event_sink(swat3_event_sink_fn fn, void *ctx)
{
  g_sink.fn = fn;
  g_sink.ctx = ctx;
}

int swat3_platform_set_relative_mouse(int on)
{
  if (SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE) != 0) {
    swat3_log(SWAT3_LOG_WARN, "platform",
              "relative mouse mode %s unsupported: %s", on ? "on" : "off",
              SDL_GetError());
    return -1;
  }
  return 0;
}

const char *swat3_platform_component(void)
{
  return "platform";
}

int swat3_platform_init(void)
{
#if defined(__linux__) && defined(SDL_HINT_VIDEO_X11_FORCE_EGL)
  /* Under X11/Xwayland (including nested gamescope), SDL defaults to GLX for
   * OpenGL ES contexts unless told to use EGL, which prevents gpu_world from
   * sharing thread EGL state cleanly with the presentation renderer. */
  SDL_SetHintWithPriority(SDL_HINT_VIDEO_X11_FORCE_EGL, "1", SDL_HINT_DEFAULT);
#endif
  if (SDL_Init(SDL_INIT_VIDEO) != 0) {
    swat3_log(SWAT3_LOG_ERROR, "platform", "SDL_Init: %s", SDL_GetError());
    return -1;
  }
  return 0;
}

void swat3_platform_shutdown(void)
{
  swat3_platform_close_window();
  SDL_Quit();
}

int swat3_platform_open_window(int w, int h, int fullscreen)
{
  if (g_window)
    swat3_platform_close_window();

  Uint32 flags = SDL_WINDOW_RESIZABLE;
  if (fullscreen)
    flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;

  swat3_lsan_external_begin();
  g_window = SDL_CreateWindow("swat3port",
                              SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              w, h, flags);
  swat3_lsan_external_end();
  if (!g_window) {
    swat3_log(SWAT3_LOG_ERROR, "platform", "SDL_CreateWindow: %s",
              SDL_GetError());
    return -1;
  }
  return 0;
}

void swat3_platform_close_window(void)
{
  if (g_window) {
    swat3_lsan_external_begin();
    SDL_DestroyWindow(g_window);
    swat3_lsan_external_end();
    g_window = NULL;
  }
}

void *swat3_platform_window(void)
{
  return g_window;
}

int swat3_platform_run_loop(const struct swat3_loop_callbacks *cb,
                            uint64_t max_ticks)
{
  if (!g_window || !cb || !cb->tick || !cb->render) {
    swat3_log(SWAT3_LOG_ERROR, "platform",
              "run_loop: no window or incomplete callbacks");
    return -1;
  }

  struct swat3_tick_clock clk;
  swat3_tick_reset(&clk);
  Uint64 last = SDL_GetPerformanceCounter();
  double freq = (double)SDL_GetPerformanceFrequency();
  SDL_DisplayMode mode;
  int display = SDL_GetWindowDisplayIndex(g_window);
  int hz = 60;
  if (display >= 0 && SDL_GetCurrentDisplayMode(display, &mode) == 0 && mode.refresh_rate > 0)
    hz = mode.refresh_rate;
  if (hz < 30) hz = 30;
  int running = 1;

  while (running) {
    Uint64 now = SDL_GetPerformanceCounter();
    double dt = (double)(now - last) / freq;
    last = now;

    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      if (g_sink.fn)
        g_sink.fn(g_sink.ctx, &ev);
      if (ev.type == SDL_QUIT ||
          (ev.type == SDL_WINDOWEVENT &&
           ev.window.event == SDL_WINDOWEVENT_CLOSE))
        running = 0;
    }

    unsigned n = swat3_tick_advance(&clk, dt);
    uint64_t first = clk.tick - n; /* tick numbers this frame: first+1..first+n */
    /* Never deliver callbacks past max_ticks, even if the accumulator
     * caught up multiple ticks in one frame (--ticks 3 stops at tick 3). */
    if (max_ticks && first + n > max_ticks)
      n = (unsigned)(max_ticks - first);
    for (unsigned i = 0; i < n; i++)
      cb->tick(cb->ctx, first + 1u + i);
    const int rflags = cb->render(cb->ctx, swat3_tick_alpha(&clk));
    if (rflags & SWAT3_RENDER_SCENE_READY) {
      /* Mission preparation ends once its first frame is presented. */
      last = SDL_GetPerformanceCounter();
      clk.acc = 0.0;
      clk.alpha = 0.0;
    }

    if (max_ticks && clk.tick >= max_ticks)
      running = 0;

    /* During live gameplay, let VSync / VRR swap intervals pace frames
     * without an artificial 60 Hz delay ceiling. In idle/shell screens,
     * sleep the remaining slice so the desktop stays cool. */
    if (running && !(rflags & SWAT3_RENDER_ACTIVE)) {
      double elapsed = (double)(SDL_GetPerformanceCounter() - now) / freq;
      double remain_ms = (1.0 / (double)hz - elapsed) * 1000.0;
      if (remain_ms > 0.0)
        SDL_Delay((Uint32)remain_ms + 1u);
    }
  }
  return 0;
}
