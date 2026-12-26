/* SPDX-License-Identifier: GPL-3.0-or-later */
/* SDL accelerated presentation: GLES2 on Linux and Metal on macOS. */
#include "render/backend.h"
#include "render/raster3d.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(__APPLE__) && !defined(_WIN32)
#define SDL_USE_BUILTIN_OPENGL_DEFINITIONS
#include <SDL2/SDL_opengles2.h>
#define DIRECT_GL(X) \
 X(PFNGLCREATESHADERPROC, CreateShader) X(PFNGLSHADERSOURCEPROC, ShaderSource) \
 X(PFNGLCOMPILESHADERPROC, CompileShader) X(PFNGLGETSHADERIVPROC, GetShaderiv) \
 X(PFNGLDELETESHADERPROC, DeleteShader) X(PFNGLCREATEPROGRAMPROC, CreateProgram) \
 X(PFNGLATTACHSHADERPROC, AttachShader) X(PFNGLBINDATTRIBLOCATIONPROC, BindAttribLocation) \
 X(PFNGLLINKPROGRAMPROC, LinkProgram) X(PFNGLGETPROGRAMIVPROC, GetProgramiv) \
 X(PFNGLDELETEPROGRAMPROC, DeleteProgram) X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation) \
 X(PFNGLGENBUFFERSPROC, GenBuffers) X(PFNGLBINDBUFFERPROC, BindBuffer) \
 X(PFNGLBUFFERDATAPROC, BufferData) X(PFNGLDELETEBUFFERSPROC, DeleteBuffers) \
 X(PFNGLVIEWPORTPROC, Viewport) X(PFNGLDISABLEPROC, Disable) \
 X(PFNGLACTIVETEXTUREPROC, ActiveTexture) X(PFNGLBINDTEXTUREPROC, BindTexture) \
 X(PFNGLUSEPROGRAMPROC, UseProgram) X(PFNGLUNIFORM1IPROC, Uniform1i) \
 X(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray) \
 X(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer) X(PFNGLDRAWARRAYSPROC, DrawArrays) \
 X(PFNGLDISABLEVERTEXATTRIBARRAYPROC, DisableVertexAttribArray) \
 X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer)
#endif

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

#include "core/log.h"
#include "core/lsan.h"

struct hud_band {
  unsigned left, right;
  uint8_t visible;
};

struct stream_state {
  unsigned w, h;
  SDL_Renderer *ren;
  SDL_Texture *stream_tex;
  SDL_Texture *world_tex, *hud_tex;
  unsigned world_w, world_h;
  uint8_t *hud_strip_buf;
  size_t hud_strip_cap;
  uint32_t *hud_prev;
  struct hud_band *hud_bands;
  int hud_prev_valid;
  int composited_frame;
  int streamed_frame;
#if !defined(__APPLE__) && !defined(_WIN32)
#define DIRECT_FIELD(type, name) type name;
  DIRECT_GL(DIRECT_FIELD)
#undef DIRECT_FIELD
  GLuint direct_prog, direct_vbo;
  GLint direct_tex_loc;
#endif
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

struct stream_copy_context {
  const uint32_t *src;
  uint8_t *dst;
  size_t pitch;
  unsigned width, src_stride;
};

static void stream_copy_rows(unsigned y0, unsigned y1, void *opaque)
{
  const struct stream_copy_context *ctx = opaque;
  for (unsigned y = y0; y < y1; y++)
    copy_rgba_row(ctx->dst + (size_t)y * ctx->pitch,
                  ctx->src + (size_t)y * ctx->src_stride, ctx->width);
}

struct hud_diff_job {
  const uint32_t *src;
  uint32_t *prev;
  struct hud_band *bands;
  unsigned w, h;
  int full_upload;
};

static void hud_diff_bands_worker(unsigned b0, unsigned b1, void *opaque)
{
  struct hud_diff_job *job = opaque;
  for (unsigned b = b0; b < b1; b++) {
    unsigned y = b * 16u;
    unsigned rows = job->h - y < 16u ? job->h - y : 16u;
    size_t offset = (size_t)y * job->w;
    size_t bytes = (size_t)rows * job->w * sizeof *job->src;
    struct hud_band *band = &job->bands[b];
    band->left = job->full_upload ? 0u : job->w;
    band->right = job->full_upload ? job->w : 0u;
    if (!job->full_upload) {
      if (memcmp(job->prev + offset, job->src + offset, bytes) == 0) continue;
      /* Only compare pixels outside the columns already covered by this band. */
      for (unsigned row = 0; row < rows && (band->left || band->right < job->w); row++) {
        size_t pos = offset + (size_t)row * job->w;
        const uint32_t *src = job->src + pos, *prev = job->prev + pos;
        if (memcmp(src, prev, (size_t)band->left * sizeof *src) != 0) {
          unsigned x = 0;
          while (src[x] == prev[x]) x++;
          band->left = x;
        }
        if (band->left == job->w) continue;
        unsigned right = band->right;
        if (memcmp(src + right, prev + right, (size_t)(job->w - right) * sizeof *src) != 0) {
          unsigned x = job->w;
          while (src[x - 1u] == prev[x - 1u]) x--;
          band->right = x;
        }
      }
    }
    memcpy(job->prev + offset, job->src + offset, bytes);
    band->visible = 0;
    size_t i = offset, end = offset + (size_t)rows * job->w;
#if defined(__aarch64__) && (defined(__ARM_NEON) || defined(__ARM_NEON__))
    uint32x4_t alpha = vdupq_n_u32(0);
    for (; end - i >= 4u; i += 4u)
      alpha = vorrq_u32(alpha, vld1q_u32(job->src + i));
    if (vmaxvq_u32(vandq_u32(alpha, vdupq_n_u32(255u))))
      band->visible = 1;
#endif
    for (; !band->visible && i < end; i++)
      if (job->src[i] & 255u) band->visible = 1;
  }
}

static int stream_hud_bands(struct stream_state *st, const uint32_t *fb, int upload)
{
  const unsigned nbands = st->h / 16u + (st->h % 16u != 0);
  if (!st->hud_prev_valid && !fb) return -1;
  if (upload || !st->hud_prev_valid) {
    const struct hud_band *bands = st->hud_bands;
    struct hud_diff_job job = { fb, st->hud_prev, st->hud_bands,
                                st->w, st->h, !st->hud_prev_valid };
    if (nbands >= 8u && !job.full_upload)
      swat3_raster_parallel_for(nbands, hud_diff_bands_worker, &job);
    else
      hud_diff_bands_worker(0, nbands, &job);
    unsigned b = 0;
    while (b < nbands) {
      while (b < nbands && bands[b].left >= bands[b].right) b++;
      if (b == nbands) break;
      unsigned start = b * 16u;
      unsigned left = bands[b].left, right = bands[b].right;
      while (++b < nbands && bands[b].left < bands[b].right) {
        if (bands[b].left < left) left = bands[b].left;
        if (bands[b].right > right) right = bands[b].right;
      }
      unsigned y = b == nbands ? st->h : b * 16u;
      unsigned width = right - left;
      SDL_Rect rect = { (int)left, (int)start, (int)width, (int)(y - start) };
      struct stream_copy_context ctx = { fb + (size_t)start * st->w + left,
        st->hud_strip_buf, (size_t)width * 4u, width, st->w };
      swat3_raster_parallel_rows(0, y - start, stream_copy_rows, &ctx);
      if (SDL_UpdateTexture(st->hud_tex, &rect, st->hud_strip_buf, (int)ctx.pitch) != 0) {
        st->hud_prev_valid = 0;
        return -1;
      }
    }
    st->hud_prev_valid = 1;
  }
  SDL_Rect viewport;
  SDL_RenderGetViewport(st->ren, &viewport);
  for (unsigned b = 0; b < nbands;) {
    while (b < nbands && !st->hud_bands[b].visible) b++;
    if (b == nbands) break;
    unsigned start = b * 16u;
    while (b < nbands && st->hud_bands[b].visible) b++;
    unsigned end = b == nbands ? st->h : b * 16u;
    SDL_Rect src = { 0, (int)start, (int)st->w, (int)(end - start) };
    /* Scale both edges so consecutive bands share the same pixel boundary. */
    int top = (int)((int64_t)start * viewport.h / st->h);
    int bottom = (int)((int64_t)end * viewport.h / st->h);
    SDL_Rect dst = { 0, top, viewport.w, bottom - top };
    if (dst.h > 0 && SDL_RenderCopy(st->ren, st->hud_tex, &src, &dst) != 0)
      return -1;
  }
  return 0;
}

static int stream_prepare_hud(struct stream_state *st)
{
  if (!st->hud_tex) {
    st->hud_prev_valid = 0;
    st->hud_tex = SDL_CreateTexture(st->ren, SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STATIC, (int)st->w, (int)st->h);
    if (!st->hud_tex || SDL_SetTextureBlendMode(st->hud_tex, SDL_BLENDMODE_BLEND) != 0) return -1;
#if SDL_VERSION_ATLEAST(2, 0, 12)
    if (SDL_SetTextureScaleMode(st->hud_tex, SDL_ScaleModeNearest) != 0) return -1;
#endif
  }
  size_t cap = (size_t)st->w * st->h * 4u;
  if (!st->hud_prev) {
    st->hud_prev = malloc((size_t)st->w * st->h * sizeof *st->hud_prev);
    if (!st->hud_prev) return -1;
  }
  if (!st->hud_bands) {
    size_t nbands = st->h / 16u + (st->h % 16u != 0);
    st->hud_bands = malloc(nbands * sizeof *st->hud_bands);
    if (!st->hud_bands) return -1;
  }
  if (st->hud_strip_cap < cap) {
    uint8_t *buf = realloc(st->hud_strip_buf, cap);
    if (!buf) return -1;
    st->hud_strip_buf = buf; st->hud_strip_cap = cap;
  }
  return 0;
}

static int stream_composite(struct stream_state *st, const struct swat3_scene *s)
{
  if (!st->world_tex || st->world_w != s->world_w || st->world_h != s->world_h) {
    SDL_DestroyTexture(st->world_tex);
    st->world_tex = SDL_CreateTexture(st->ren, SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STREAMING, (int)s->world_w, (int)s->world_h);
    if (!st->world_tex) return -1;
    st->world_w = s->world_w; st->world_h = s->world_h;
    if (SDL_SetTextureBlendMode(st->world_tex, SDL_BLENDMODE_NONE) != 0) return -1;
#if SDL_VERSION_ATLEAST(2, 0, 12)
    if (SDL_SetTextureScaleMode(st->world_tex, SDL_ScaleModeNearest) != 0) return -1;
#endif
  }
  if (stream_prepare_hud(st) != 0) return -1;
  void *pixels; int pitch;
  if (SDL_LockTexture(st->world_tex, NULL, &pixels, &pitch) != 0) return -1;
  struct stream_copy_context ctx = { s->world_fb, pixels, (size_t)pitch,
                                     s->world_w, s->world_w };
  swat3_raster_parallel_rows(0, s->world_h, stream_copy_rows, &ctx);
  SDL_UnlockTexture(st->world_tex);
  if (SDL_RenderCopy(st->ren, st->world_tex, NULL, NULL) != 0) return -1;
  if (stream_hud_bands(st, s->fb, 1) != 0) return -1;
  st->composited_frame = 1;
  return 0;
}

#if !defined(__APPLE__) && !defined(_WIN32)
static int stream_direct_init(struct stream_state *st)
{
  if (st->direct_prog) return 0;
#define DIRECT_LOAD(type, name) do { \
  void *p = SDL_GL_GetProcAddress("gl" #name); \
  if (!p) return -1; \
  memcpy(&st->name, &p, sizeof st->name); \
} while (0);
  DIRECT_GL(DIRECT_LOAD)
#undef DIRECT_LOAD
  const char *src[] = {
    "attribute vec2 a_pos; varying vec2 v_uv; void main(){ v_uv = a_pos * 0.5 + 0.5; gl_Position = vec4(a_pos, 0.0, 1.0); }",
    "precision mediump float; varying vec2 v_uv; uniform sampler2D u_tex; void main(){ gl_FragColor = vec4(texture2D(u_tex, v_uv).rgb, 1.0); }"
  };
  GLuint shaders[2] = {0, 0}, prog = 0, vbo = 0;
  GLint ok = 0;
  for (int i = 0; i < 2; i++) {
    shaders[i] = st->CreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
    if (!shaders[i]) goto fail;
    st->ShaderSource(shaders[i], 1, &src[i], NULL);
    st->CompileShader(shaders[i]);
    st->GetShaderiv(shaders[i], GL_COMPILE_STATUS, &ok);
    if (!ok) goto fail;
  }
  prog = st->CreateProgram();
  if (!prog) goto fail;
  st->AttachShader(prog, shaders[0]); st->AttachShader(prog, shaders[1]);
  st->BindAttribLocation(prog, 0, "a_pos");
  st->LinkProgram(prog);
  st->GetProgramiv(prog, GL_LINK_STATUS, &ok);
  if (!ok) goto fail;
  st->direct_tex_loc = st->GetUniformLocation(prog, "u_tex");
  if (st->direct_tex_loc < 0) goto fail;
  const GLfloat vertices[] = {-1,-1, 1,-1, -1,1, 1,1};
  st->GenBuffers(1, &vbo);
  if (!vbo) goto fail;
  st->BindBuffer(GL_ARRAY_BUFFER, vbo);
  st->BufferData(GL_ARRAY_BUFFER, sizeof vertices, vertices, GL_STATIC_DRAW);
  st->BindBuffer(GL_ARRAY_BUFFER, 0);
  st->DeleteShader(shaders[0]); st->DeleteShader(shaders[1]);
  st->direct_prog = prog; st->direct_vbo = vbo;
  return 0;
fail:
  if (vbo) st->DeleteBuffers(1, &vbo);
  if (prog) st->DeleteProgram(prog);
  if (shaders[0]) st->DeleteShader(shaders[0]);
  if (shaders[1]) st->DeleteShader(shaders[1]);
  return -1;
}
#endif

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
    st->composited_frame = 0;
#if !defined(__APPLE__) && !defined(_WIN32)
    if (s->world_gl_tex) {
      if (SDL_RenderFlush(st->ren) != 0 || stream_prepare_hud(st) != 0 ||
          stream_direct_init(st) != 0) return -1;
      int out_w = (int)st->w, out_h = (int)st->h;
      if (SDL_GetRendererOutputSize(st->ren, &out_w, &out_h) != 0) {
        out_w = (int)st->w; out_h = (int)st->h;
      }
      st->BindFramebuffer(GL_FRAMEBUFFER, 0);
      st->Viewport(0, 0, out_w, out_h);
      st->Disable(GL_BLEND); st->Disable(GL_SCISSOR_TEST); st->Disable(GL_DEPTH_TEST);
      st->ActiveTexture(GL_TEXTURE0); st->BindTexture(GL_TEXTURE_2D, s->world_gl_tex);
      st->UseProgram(st->direct_prog); st->Uniform1i(st->direct_tex_loc, 0);
      st->BindBuffer(GL_ARRAY_BUFFER, st->direct_vbo);
      st->EnableVertexAttribArray(0);
      st->VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
      st->DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
      st->DisableVertexAttribArray(0); st->BindBuffer(GL_ARRAY_BUFFER, 0);
      st->BindTexture(GL_TEXTURE_2D, 0); st->UseProgram(0);
      if (stream_hud_bands(st, s->fb, !s->hud_unchanged) != 0) return -1;
      goto frame_done;
    }
#endif
    if (s->world_fb && s->world_w && s->world_h) {
      if (stream_composite(st, s) != 0) {
        swat3_log(SWAT3_LOG_ERROR, "render/stream", "composite: %s", SDL_GetError());
        return -1;
      }
      goto frame_done;
    }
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
    struct stream_copy_context ctx = { s->fb, dst_pixels, (size_t)pitch, st->w, st->w };
    swat3_raster_parallel_rows(0, st->h, stream_copy_rows, &ctx);
    SDL_UnlockTexture(st->stream_tex);
    if (SDL_RenderCopy(st->ren, st->stream_tex, NULL, NULL) != 0) {
      swat3_log(SWAT3_LOG_ERROR, "render/stream",
                "SDL_RenderCopy: %s", SDL_GetError());
      return -1;
    }
frame_done:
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
        SDL_RenderCopy(st->ren, st->composited_frame ? st->world_tex : st->stream_tex, NULL, NULL) != 0 ||
        (st->composited_frame && stream_hud_bands(st, NULL, 0) != 0))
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
#if !defined(__APPLE__) && !defined(_WIN32)
  if (st->direct_prog) st->DeleteProgram(st->direct_prog);
  if (st->direct_vbo) st->DeleteBuffers(1, &st->direct_vbo);
#endif
  if (st->stream_tex)
    SDL_DestroyTexture(st->stream_tex);
  if (st->world_tex) SDL_DestroyTexture(st->world_tex);
  if (st->hud_tex) SDL_DestroyTexture(st->hud_tex);
  free(st->hud_strip_buf);
  free(st->hud_prev);
  free(st->hud_bands);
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
  /* Activate SDL's renderer context before the GPU world probes sharing. */
  if (SDL_RenderClear(ren) != 0) {
    SDL_DestroyRenderer(ren);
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
