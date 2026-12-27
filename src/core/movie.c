/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "core/movie.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef SWAT3_HAVE_LIBAV_HEADERS

int swat3_movie_available(void)
{
  return 0;
}

struct swat3_movie *swat3_movie_open(const char *path)
{
  (void)path;
  return NULL;
}

int swat3_movie_next_frame(struct swat3_movie *m, struct swat3_movie_frame *out,
                           swat3_movie_audio_fn audio_cb, void *audio_ctx)
{
  (void)m; (void)out; (void)audio_cb; (void)audio_ctx;
  return -1;
}

void swat3_movie_close(struct swat3_movie *m)
{
  (void)m;
}

#else

#include "core/lsan.h"
#include <dlfcn.h>
#ifdef __APPLE__
#include <stdio.h>
#endif
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>

#define STR_INNER(x) #x
#define STR(x) STR_INNER(x)
#ifdef __APPLE__
#define SONAME(lib, major) "lib" lib "." STR(major) ".dylib"
#else
#define SONAME(lib, major) "lib" lib ".so." STR(major)
#endif

#define MOVIE_MAX_DIM 1280u
#define MOVIE_AUDIO_CAP 65536u
#define MOVIE_STREAM_CAP 8u

static int is_bik_path(const char *path)
{
  size_t len = strlen(path);
  return len >= 4u && strcasecmp(path + len - 4u, ".bik") == 0;
}

#define FORMAT_API(X) \
  X(unsigned, avformat_version, (void)) \
  X(const AVInputFormat *, av_find_input_format, (const char *)) \
  X(AVFormatContext *, avformat_alloc_context, (void)) \
  X(int, avformat_open_input, (AVFormatContext **, const char *, const AVInputFormat *, AVDictionary **)) \
  X(int, avformat_find_stream_info, (AVFormatContext *, AVDictionary **)) \
  X(void, avformat_close_input, (AVFormatContext **)) \
  X(int, av_read_frame, (AVFormatContext *, AVPacket *))

#define CODEC_API(X) \
  X(unsigned, avcodec_version, (void)) \
  X(const AVCodec *, avcodec_find_decoder, (enum AVCodecID)) \
  X(const AVCodec *, avcodec_find_decoder_by_name, (const char *)) \
  X(AVCodecContext *, avcodec_alloc_context3, (const AVCodec *)) \
  X(int, avcodec_parameters_to_context, (AVCodecContext *, const AVCodecParameters *)) \
  X(int, avcodec_open2, (AVCodecContext *, const AVCodec *, AVDictionary **)) \
  X(void, avcodec_free_context, (AVCodecContext **)) \
  X(int, avcodec_send_packet, (AVCodecContext *, const AVPacket *)) \
  X(int, avcodec_receive_frame, (AVCodecContext *, AVFrame *)) \
  X(AVPacket *, av_packet_alloc, (void)) \
  X(void, av_packet_free, (AVPacket **)) \
  X(void, av_packet_unref, (AVPacket *))

#define UTIL_API(X) \
  X(unsigned, avutil_version, (void)) \
  X(AVFrame *, av_frame_alloc, (void)) \
  X(void, av_frame_free, (AVFrame **)) \
  X(void, av_frame_unref, (AVFrame *)) \
  X(int, av_dict_set, (AVDictionary **, const char *, const char *, int)) \
  X(void, av_dict_free, (AVDictionary **))

typedef struct {
  void *format;
  void *codec;
  void *util;
#define DECL(ret, name, args) ret (*name) args;
  FORMAT_API(DECL)
  CODEC_API(DECL)
  UTIL_API(DECL)
#undef DECL
} libav_api;

static void libav_unload(libav_api *a)
{
  if (a->format) dlclose(a->format);
  if (a->codec) dlclose(a->codec);
  if (a->util) dlclose(a->util);
  memset(a, 0, sizeof *a);
}

static libav_api g_libav;
static int g_libav_state; /* 0 = untried, 1 = loaded, -1 = unavailable */

static void *dlopen_libav(const char *soname)
{
  void *handle = dlopen(soname, RTLD_NOW | RTLD_LOCAL);
#ifdef __APPLE__
  static const char *const prefixes[] = { "/opt/homebrew/lib", "/usr/local/lib" };
  for (size_t i = 0; !handle && i < sizeof prefixes / sizeof prefixes[0]; i++) {
    char path[128];
    int len = snprintf(path, sizeof path, "%s/%s", prefixes[i], soname);
    if (len >= 0 && (size_t)len < sizeof path)
      handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  }
#endif
  return handle;
}

static const libav_api *libav_get(void)
{
  if (g_libav_state == 1)
    return &g_libav;
  if (g_libav_state < 0)
    return NULL;
  memset(&g_libav, 0, sizeof g_libav);
  /* Transitive DSO DT_INIT constructors pulled in by libavcodec retain one-time global state. */
  swat3_lsan_external_begin();
  g_libav.util = dlopen_libav(SONAME("avutil", LIBAVUTIL_VERSION_MAJOR));
  g_libav.codec = dlopen_libav(SONAME("avcodec", LIBAVCODEC_VERSION_MAJOR));
  g_libav.format = dlopen_libav(SONAME("avformat", LIBAVFORMAT_VERSION_MAJOR));
  swat3_lsan_external_end();
  if (!g_libav.util || !g_libav.codec || !g_libav.format)
    goto missing;
  libav_api *a = &g_libav;
#define RESOLVE(handle, name) do { \
    void *symbol = dlsym(a->handle, #name); \
    if (!symbol) goto missing; \
    _Static_assert(sizeof symbol == sizeof a->name, "POSIX function pointers"); \
    memcpy(&a->name, &symbol, sizeof symbol); \
  } while (0);
#define FORMAT(ret, name, args) RESOLVE(format, name)
#define CODEC(ret, name, args) RESOLVE(codec, name)
#define UTIL(ret, name, args) RESOLVE(util, name)
  FORMAT_API(FORMAT)
  CODEC_API(CODEC)
  UTIL_API(UTIL)
#undef UTIL
#undef CODEC
#undef FORMAT
#undef RESOLVE
  if ((a->avformat_version() >> 16) != LIBAVFORMAT_VERSION_MAJOR ||
      (a->avcodec_version() >> 16) != LIBAVCODEC_VERSION_MAJOR ||
      (a->avutil_version() >> 16) != LIBAVUTIL_VERSION_MAJOR)
    goto missing;
  if (!a->av_find_input_format("avi") || !a->avcodec_find_decoder_by_name("indeo5"))
    goto missing;
  g_libav_state = 1;
  return &g_libav;
missing:
  libav_unload(&g_libav);
  g_libav_state = -1;
  return NULL;
}

struct swat3_movie {
  const libav_api *a;
  AVFormatContext *format;
  AVCodecContext *video_codec;
  AVCodecContext *audio_codec;
  AVPacket *packet;
  AVFrame *frame;
  unsigned w;
  unsigned h;
  AVRational frame_time;
  uint64_t clock_remainder;
  int video_index;
  int audio_index;
  int flushing;
  int eof;
  uint32_t *rgba;
  int16_t *audio;
};

static uint8_t clamp_u8(int v)
{
  return v < 0 ? 0u : (v > 255 ? 255u : (uint8_t)v);
}

static uint32_t yuv_to_rgba(uint8_t yv, uint8_t uv, uint8_t vv)
{
  int c = (int)yv - 16;
  int d = (int)uv - 128;
  int e = (int)vv - 128;
  uint8_t r = clamp_u8((298 * c + 409 * e + 128) >> 8);
  uint8_t g = clamp_u8((298 * c - 100 * d - 208 * e + 128) >> 8);
  uint8_t b = clamp_u8((298 * c + 516 * d + 128) >> 8);
  return ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | 0xffu;
}

static int convert_video_frame(struct swat3_movie *m, const AVFrame *f)
{
  if (!f || f->width != (int)m->w || f->height != (int)m->h || !f->data[0])
    return -1;
  const unsigned w = m->w;
  const unsigned h = m->h;
  if (f->format == AV_PIX_FMT_YUV410P || f->format == AV_PIX_FMT_YUV420P ||
      f->format == AV_PIX_FMT_YUVA420P) {
    if (!f->data[1] || !f->data[2])
      return -1;
    const unsigned shift = (f->format == AV_PIX_FMT_YUV410P) ? 2u : 1u;
    for (unsigned y = 0; y < h; y++) {
      const uint8_t *yp = f->data[0] + (ptrdiff_t)y * (ptrdiff_t)f->linesize[0];
      const uint8_t *up = f->data[1] + (ptrdiff_t)(y >> shift) * (ptrdiff_t)f->linesize[1];
      const uint8_t *vp = f->data[2] + (ptrdiff_t)(y >> shift) * (ptrdiff_t)f->linesize[2];
      uint32_t *dst = m->rgba + (size_t)y * w;
      for (unsigned x = 0; x < w; x++)
        dst[x] = yuv_to_rgba(yp[x], up[x >> shift], vp[x >> shift]);
    }
    return 0;
  }
  if (f->format == AV_PIX_FMT_RGB24 || f->format == AV_PIX_FMT_BGR24) {
    const int bgr = (f->format == AV_PIX_FMT_BGR24);
    for (unsigned y = 0; y < h; y++) {
      const uint8_t *src = f->data[0] + (ptrdiff_t)y * (ptrdiff_t)f->linesize[0];
      uint32_t *dst = m->rgba + (size_t)y * w;
      for (unsigned x = 0; x < w; x++) {
        uint8_t r = src[x * 3u + (bgr ? 2u : 0u)];
        uint8_t g = src[x * 3u + 1u];
        uint8_t b = src[x * 3u + (bgr ? 0u : 2u)];
        dst[x] = ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | 0xffu;
      }
    }
    return 0;
  }
  if (f->format == AV_PIX_FMT_RGBA || f->format == AV_PIX_FMT_BGRA) {
    const int bgra = (f->format == AV_PIX_FMT_BGRA);
    for (unsigned y = 0; y < h; y++) {
      const uint8_t *src = f->data[0] + (ptrdiff_t)y * (ptrdiff_t)f->linesize[0];
      uint32_t *dst = m->rgba + (size_t)y * w;
      for (unsigned x = 0; x < w; x++) {
        uint8_t r = src[x * 4u + (bgra ? 2u : 0u)];
        uint8_t g = src[x * 4u + 1u];
        uint8_t b = src[x * 4u + (bgra ? 0u : 2u)];
        dst[x] = ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | 0xffu;
      }
    }
    return 0;
  }
  return -1;
}

static void emit_audio_frame(struct swat3_movie *m, const AVFrame *f,
                             swat3_movie_audio_fn audio_cb, void *audio_ctx)
{
  if (!audio_cb || !f || !m->audio)
    return;
#if LIBAVUTIL_VERSION_MAJOR >= 58
  const int channels = f->ch_layout.nb_channels;
#else
  const int channels = f->channels;
#endif
  if (channels < 1 || channels > 2 || f->nb_samples <= 0 ||
      (unsigned)f->nb_samples > MOVIE_AUDIO_CAP ||
      f->sample_rate <= 0 || f->sample_rate > 192000 || !f->extended_data)
    return;

  const int fmt = f->format;
  const int planar = (fmt == AV_SAMPLE_FMT_U8P || fmt == AV_SAMPLE_FMT_S16P ||
                      fmt == AV_SAMPLE_FMT_FLTP);
  for (int c = 0; c < channels; c++) {
    if (!f->extended_data[planar ? c : 0])
      return;
  }

  for (int n = 0; n < f->nb_samples; n++) {
    for (int c = 0; c < channels; c++) {
      size_t idx = planar ? (size_t)n : (size_t)n * (size_t)channels + (size_t)c;
      const uint8_t *src = f->extended_data[planar ? c : 0];
      int16_t s = 0;
      if (fmt == AV_SAMPLE_FMT_U8 || fmt == AV_SAMPLE_FMT_U8P) {
        s = (int16_t)(((int)src[idx] - 128) * 256);
      } else if (fmt == AV_SAMPLE_FMT_S16 || fmt == AV_SAMPLE_FMT_S16P) {
        memcpy(&s, src + idx * 2u, sizeof s);
      } else if (fmt == AV_SAMPLE_FMT_FLT || fmt == AV_SAMPLE_FMT_FLTP) {
        float fv = 0.0f;
        memcpy(&fv, src + idx * sizeof fv, sizeof fv);
        if (fv > 1.0f) fv = 1.0f;
        else if (fv < -1.0f) fv = -1.0f;
        s = (int16_t)(fv * 32767.0f);
      } else {
        return;
      }
      m->audio[(size_t)n * (size_t)channels + (size_t)c] = s;
    }
  }
  audio_cb(audio_ctx, m->audio, (size_t)f->nb_samples,
           (unsigned)f->sample_rate, (unsigned)channels);
}

static uint32_t next_frame_duration_ms(struct swat3_movie *m)
{
  AVRational tb = m->frame_time;
  if (tb.num <= 0 || tb.den <= 0)
    return 67u;
  uint64_t ticks = (uint64_t)tb.num * 1000u + m->clock_remainder;
  uint64_t ms = ticks / (unsigned)tb.den;
  m->clock_remainder = ticks % (unsigned)tb.den;
  return ms > UINT32_MAX ? UINT32_MAX : (ms ? (uint32_t)ms : 1u);
}

int swat3_movie_available(void)
{
  return libav_get() != NULL;
}

void swat3_movie_close(struct swat3_movie *m)
{
  if (!m)
    return;
  if (m->a) {
    if (m->a->av_packet_free) m->a->av_packet_free(&m->packet);
    if (m->a->av_frame_free) m->a->av_frame_free(&m->frame);
    if (m->a->avcodec_free_context) {
      m->a->avcodec_free_context(&m->video_codec);
      m->a->avcodec_free_context(&m->audio_codec);
    }
    if (m->a->avformat_close_input) m->a->avformat_close_input(&m->format);
  }
  free(m->rgba);
  free(m->audio);
  free(m);
}

struct swat3_movie *swat3_movie_open(const char *path)
{
  if (!path || !*path)
    return NULL;
  const libav_api *api = libav_get();
  if (!api)
    return NULL;
  struct swat3_movie *m = calloc(1, sizeof *m);
  if (!m)
    return NULL;
  m->a = api;
  m->video_index = m->audio_index = -1;

  AVDictionary *opts = NULL;
  m->format = m->a->avformat_alloc_context();
  if (!m->format)
    goto fail;
  m->format->max_streams = MOVIE_STREAM_CAP;
  if (m->a->av_dict_set(&opts, "protocol_whitelist", "file", 0) < 0)
    goto fail;

  const AVInputFormat *fmt = m->a->av_find_input_format(is_bik_path(path) ? "bink" : "avi");
  if (!fmt)
    goto fail;
  int rc = m->a->avformat_open_input(&m->format, path, fmt, &opts);
  m->a->av_dict_free(&opts);
  opts = NULL;
  if (rc < 0)
    goto fail;
  if (m->a->avformat_find_stream_info(m->format, NULL) < 0)
    goto fail;
  if (m->format->nb_streams == 0 || m->format->nb_streams > MOVIE_STREAM_CAP)
    goto fail;

  for (unsigned i = 0; i < m->format->nb_streams; i++) {
    const AVCodecParameters *cp = m->format->streams[i]->codecpar;
    if (cp->codec_type == AVMEDIA_TYPE_VIDEO && m->video_index < 0) {
      if (cp->width <= 0 || cp->height <= 0 ||
          (unsigned)cp->width > MOVIE_MAX_DIM || (unsigned)cp->height > MOVIE_MAX_DIM)
        goto fail;
      m->video_index = (int)i;
      m->w = (unsigned)cp->width;
      m->h = (unsigned)cp->height;
    } else if (cp->codec_type == AVMEDIA_TYPE_AUDIO && m->audio_index < 0) {
      m->audio_index = (int)i;
    }
  }
  if (m->video_index < 0)
    goto fail;

  const AVStream *vst = m->format->streams[m->video_index];
  AVRational fps = vst->r_frame_rate;
  if (fps.num <= 0 || fps.den <= 0)
    fps = vst->avg_frame_rate;
  if (fps.num > 0 && fps.den > 0) {
    m->frame_time.num = fps.den;
    m->frame_time.den = fps.num;
  } else {
    m->frame_time = vst->time_base;
  }

  const AVCodec *vc = m->a->avcodec_find_decoder(vst->codecpar->codec_id);
  if (!vc)
    goto fail;
  m->video_codec = m->a->avcodec_alloc_context3(vc);
  if (!m->video_codec ||
      m->a->avcodec_parameters_to_context(m->video_codec, vst->codecpar) < 0)
    goto fail;
  m->video_codec->thread_count = 1;
  if (m->a->avcodec_open2(m->video_codec, vc, NULL) < 0)
    goto fail;

  if (m->audio_index >= 0) {
    const AVCodecParameters *acp = m->format->streams[m->audio_index]->codecpar;
    const AVCodec *ac = m->a->avcodec_find_decoder(acp->codec_id);
    if (ac) {
      m->audio_codec = m->a->avcodec_alloc_context3(ac);
      if (m->audio_codec &&
          m->a->avcodec_parameters_to_context(m->audio_codec, acp) >= 0) {
        m->audio_codec->thread_count = 1;
        if (m->a->avcodec_open2(m->audio_codec, ac, NULL) < 0)
          m->a->avcodec_free_context(&m->audio_codec);
      } else {
        m->a->avcodec_free_context(&m->audio_codec);
      }
    }
  }

  m->packet = m->a->av_packet_alloc();
  m->frame = m->a->av_frame_alloc();
  m->rgba = calloc((size_t)m->w * (size_t)m->h, sizeof *m->rgba);
  m->audio = malloc(MOVIE_AUDIO_CAP * 2u * sizeof *m->audio);
  if (!m->packet || !m->frame || !m->rgba || !m->audio)
    goto fail;
  return m;

fail:
  m->a->av_dict_free(&opts);
  swat3_movie_close(m);
  return NULL;
}

static void drain_audio(struct swat3_movie *m, swat3_movie_audio_fn audio_cb, void *audio_ctx)
{
  if (!m->audio_codec)
    return;
  while (m->a->avcodec_receive_frame(m->audio_codec, m->frame) == 0) {
    emit_audio_frame(m, m->frame, audio_cb, audio_ctx);
    m->a->av_frame_unref(m->frame);
  }
}

int swat3_movie_next_frame(struct swat3_movie *m, struct swat3_movie_frame *out,
                           swat3_movie_audio_fn audio_cb, void *audio_ctx)
{
  if (!m || !out)
    return -1;
  memset(out, 0, sizeof *out);
  if (m->eof)
    return 0;

  for (;;) {
    int vr = m->a->avcodec_receive_frame(m->video_codec, m->frame);
    if (vr == 0) {
      int crc = convert_video_frame(m, m->frame);
      m->a->av_frame_unref(m->frame);
      if (crc != 0)
        return -1;
      out->rgba = m->rgba;
      out->w = m->w;
      out->h = m->h;
      out->duration_ms = next_frame_duration_ms(m);
      return 1;
    }
    if (vr != AVERROR(EAGAIN)) {
      m->eof = 1;
      return vr == AVERROR_EOF ? 0 : -1;
    }
    if (m->flushing) {
      m->eof = 1;
      return 0;
    }

    int rr = m->a->av_read_frame(m->format, m->packet);
    if (rr < 0) {
      m->flushing = 1;
      (void)m->a->avcodec_send_packet(m->video_codec, NULL);
      if (m->audio_codec) {
        (void)m->a->avcodec_send_packet(m->audio_codec, NULL);
        drain_audio(m, audio_cb, audio_ctx);
      }
      continue;
    }

    if (m->packet->stream_index == m->video_index) {
      if (m->a->avcodec_send_packet(m->video_codec, m->packet) < 0) {
        m->a->av_packet_unref(m->packet);
        return -1;
      }
    } else if (m->packet->stream_index == m->audio_index && m->audio_codec) {
      if (m->a->avcodec_send_packet(m->audio_codec, m->packet) == 0)
        drain_audio(m, audio_cb, audio_ctx);
    }
    m->a->av_packet_unref(m->packet);
  }
}

#endif
