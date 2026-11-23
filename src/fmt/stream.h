/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_PCM_STREAM_H
#define SWAT3_PCM_STREAM_H
#include <stddef.h>
#include <stdint.h>

/* Borrowed encoded data, constant decoder state, no decoded-clip allocation.
 * Sequential mono S16 output at the requested rate; rewind resets predictors
 * and fractional resampling phase, as required for gapless loops. */
struct swat3_pcm_stream {
  const uint8_t *data;
  size_t bytes, samples, output_samples, output_pos, decoded, byte_pos;
  uint32_t rate, output_rate, bits;
  uint64_t bit_pos;
  int format, channels, depth, nbits, width, step, acc, failed;
  int16_t previous, current;
};
int swat3_pcm_stream_init(struct swat3_pcm_stream *s,const uint8_t *data,
                         size_t bytes,uint32_t output_rate);
int swat3_pcm_stream_init_s16(struct swat3_pcm_stream *s,const int16_t *pcm,
                             size_t nsamples,uint32_t input_rate,uint32_t output_rate);
void swat3_pcm_stream_rewind(struct swat3_pcm_stream *s);
size_t swat3_pcm_stream_read(struct swat3_pcm_stream *s,int16_t *out,size_t count);
#endif
