/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_MUSIC_H
#define SWAT3_MUSIC_H
#include "vfs/vfs.h"
#define SWAT3_MUSIC_RING 32768u
#define SWAT3_MUSIC_ENCODED_LIMIT (8u*1024u*1024u)
struct swat3_music_track;
struct swat3_music {
  struct swat3_music_track *tracks[2];
  char selected[64];
};
struct swat3_music_stats {
  unsigned streams;
  size_t encoded_bytes, buffered_frames;
  uint64_t loops, underruns;
  float gain[2];
};
/* The audio owner serializes control/mix with its device lock. Pump alone is
 * SPSC-safe against mix: no file I/O, allocation or decoder work in callback. */
void swat3_music_reset(struct swat3_music *m);
void swat3_music_collect(struct swat3_music *m);
int swat3_music_can_select(const struct swat3_music *m,const char *name);
struct swat3_music_track *swat3_music_load(struct swat3_vfs *v,const char *map,
                           const char *base,float volume,int loop,float in,float out);
/* Takes ownership of owned_pcm (malloc'd mono S16 buffer). */
struct swat3_music_track *swat3_music_load_pcm(int16_t *owned_pcm,size_t nsamples,
                           uint32_t sample_rate,float volume,int loop,float in,float out);
/* Call only after can_select; NULL selects silence. Ownership transfers. */
void swat3_music_select(struct swat3_music *m,struct swat3_music_track *next,const char *name);
void swat3_music_pump(struct swat3_music *m);
void swat3_music_mix(struct swat3_music *m,int16_t *lr,size_t frames);
struct swat3_music_stats swat3_music_stats(const struct swat3_music *m);
#endif
