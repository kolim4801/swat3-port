/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Streaming AVI (Indeo 5) and Bink (.bik) decoding via runtime dlopen of libav*. */
#ifndef SWAT3_MOVIE_H
#define SWAT3_MOVIE_H

#include <stddef.h>
#include <stdint.h>

struct swat3_movie;

struct swat3_movie_frame {
  const uint32_t *rgba; /* packed 0xRRGGBBAA top-down pixels */
  unsigned w;
  unsigned h;
  uint32_t duration_ms;
};

typedef void (*swat3_movie_audio_fn)(void *ctx, const int16_t *pcm,
                                     size_t frames, unsigned rate,
                                     unsigned channels);

/* Returns 1 when runtime libavformat/libavcodec/libavutil with avi+indeo5 exist. */
int swat3_movie_available(void);

/* Opens a loose AVI or Bink movie file for sequential frame/audio streaming. */
struct swat3_movie *swat3_movie_open(const char *path);

/* Decodes the next video frame (and any interleaved audio via audio_cb).
 * Returns 1 on decoded frame, 0 on EOF, or -1 on error. */
int swat3_movie_next_frame(struct swat3_movie *m, struct swat3_movie_frame *out,
                           swat3_movie_audio_fn audio_cb, void *audio_ctx);

/* Closes stream, codecs, and per-movie buffers cleanly. */
void swat3_movie_close(struct swat3_movie *m);

#endif
