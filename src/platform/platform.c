/* SPDX-License-Identifier: GPL-3.0-or-later */
/* platform (L0-2): SDL2 window + fixed-tick loop runner. Timing via
 * SDL_GetPerformanceCounter; frame deltas feed core/loop's accumulator
 * (clamped there — hang guards live with the determinism math). */
#include "platform/platform.h"

#include <SDL2/SDL.h>

#include "core/log.h"
#include "core/loop.h"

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

  g_window = SDL_CreateWindow("swat3port",
                              SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              w, h, flags);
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
    SDL_DestroyWindow(g_window);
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
  int running = 1;

  while (running) {
    Uint64 now = SDL_GetPerformanceCounter();
    double dt = (double)(now - last) / (double)SDL_GetPerformanceFrequency();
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
    cb->render(cb->ctx, swat3_tick_alpha(&clk));

    if (max_ticks && clk.tick >= max_ticks)
      running = 0;

    /* Frame pacing alongside the L0-3 present path (renderers without vsync
     * would hot-spin a core): sleep towards the next tick (bounded). Sim
     * determinism is unaffected — pacing only shapes the frame deltas the
     * accumulator already clamps. */
    double remain_ms = (SWAT3_TICK_DT_SECONDS - clk.acc) * 1000.0;
    Uint32 delay = remain_ms > 16.0 ? 16u : (Uint32)remain_ms;
    if (delay == 0)
      delay = 1u;
    SDL_Delay(delay);
  }
  return 0;
}
