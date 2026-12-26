/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sa/music.h"
#include "sa/audio.h"
#include "fmt/stream.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct swat3_music_track {
  uint8_t *encoded;
  size_t bytes;
  struct swat3_pcm_stream decoder;
  int16_t ring[SWAT3_MUSIC_RING];
  atomic_uint_fast64_t read,write,underruns;
  atomic_int eof;
  int active,loop;
  int fading_out;
  uint64_t loops,fade_left;
  float volume,gain,target,fade_out;
};
static void release(struct swat3_music_track *t)
{
  if(t){free(t->encoded);free(t);}
}
void swat3_music_reset(struct swat3_music *m)
{
  for(int i=0;i<2;i++)release(m->tracks[i]);
  memset(m,0,sizeof *m);
}
void swat3_music_collect(struct swat3_music *m)
{
  for(int i=0;i<2;i++)if(m->tracks[i]&&!m->tracks[i]->active) {
    release(m->tracks[i]);m->tracks[i]=NULL;
  }
}
int swat3_music_can_select(const struct swat3_music *m,const char *name)
{
  if(!strcmp(m->selected,name))return 0;
  /* Finish an overlapping fade before accepting the newest requested route.
   * This bounds storage to two streams, without cutting a third live track. */
  return !m->tracks[0]||!m->tracks[1];
}
static uint64_t fade_frames(float seconds)
{
  return (uint64_t)llround((double)seconds*SWAT3_AUDIO_RATE);
}
static void pump(struct swat3_music_track *t)
{
  uint64_t write=atomic_load_explicit(&t->write,memory_order_relaxed);
  uint64_t read=atomic_load_explicit(&t->read,memory_order_acquire);
  size_t space=SWAT3_MUSIC_RING-(size_t)(write-read);
  while(space&&!atomic_load_explicit(&t->eof,memory_order_relaxed)) {
    size_t at=(size_t)(write%SWAT3_MUSIC_RING),count=SWAT3_MUSIC_RING-at;
    if(count>space)count=space;
    size_t got=swat3_pcm_stream_read(&t->decoder,t->ring+at,count);
    write+=got;space-=got;
    atomic_store_explicit(&t->write,write,memory_order_release);
    if(got<count) {
      if(t->decoder.failed||!t->loop)atomic_store_explicit(&t->eof,1,memory_order_release);
      else {swat3_pcm_stream_rewind(&t->decoder);t->loops++;}
    }
  }
}
struct swat3_music_track *swat3_music_load(struct swat3_vfs *v,const char *map,
                           const char *base,float volume,int loop,float in,float out)
{
  if(!v||!map||!base||strlen(base)>=64||!isfinite(volume)||volume<0||volume>1||
     !isfinite(in)||!isfinite(out)||in<0||out<0||in>120||out>120)return NULL;
  struct swat3_music_track *t=calloc(1,sizeof *t);if(!t)return NULL;
  atomic_init(&t->read,0);atomic_init(&t->write,0);atomic_init(&t->eof,0);atomic_init(&t->underruns,0);
  char name[80];const char *extensions[]={"cmp","wav"};int valid=0;
  for(int i=0;i<2&&!valid;i++) {
    snprintf(name,sizeof name,"%s.%s",base,extensions[i]);
    if(!swat3_vfs_slurp_audio_limit(v,map,name,SWAT3_MUSIC_ENCODED_LIMIT,&t->encoded,&t->bytes)) {
      valid=!swat3_pcm_stream_init(&t->decoder,t->encoded,t->bytes,SWAT3_AUDIO_RATE);
      if(!valid){free(t->encoded);t->encoded=NULL;}
    }
  }
  if(!valid){release(t);return NULL;}
  t->active=1;t->loop=!!loop;t->volume=t->target=volume;
  t->fade_out=out;t->fade_left=fade_frames(in);t->gain=t->fade_left?0:volume;
  pump(t);
  if(t->decoder.failed){release(t);return NULL;}
  return t;
}
struct swat3_music_track *swat3_music_load_pcm(int16_t *owned_pcm,size_t nsamples,
                           uint32_t sample_rate,float volume,int loop,float in,float out)
{
  if(!owned_pcm||!nsamples||!isfinite(volume)||volume<0||volume>1||
     !isfinite(in)||!isfinite(out)||in<0||out<0||in>120||out>120)return NULL;
  struct swat3_music_track *t=calloc(1,sizeof *t);if(!t)return NULL;
  atomic_init(&t->read,0);atomic_init(&t->write,0);atomic_init(&t->eof,0);atomic_init(&t->underruns,0);
  if(swat3_pcm_stream_init_s16(&t->decoder,owned_pcm,nsamples,sample_rate,SWAT3_AUDIO_RATE)!=0) {
    free(t);
    return NULL;
  }
  t->encoded=(uint8_t *)owned_pcm;
  t->bytes=nsamples*sizeof *owned_pcm;
  t->active=1;t->loop=!!loop;t->volume=t->target=volume;
  t->fade_out=out;t->fade_left=fade_frames(in);t->gain=t->fade_left?0:volume;
  pump(t);
  if(t->decoder.failed){release(t);return NULL;}
  return t;
}
void swat3_music_select(struct swat3_music *m,struct swat3_music_track *next,const char *name)
{
  for(int i=0;i<2;i++)if(m->tracks[i]) {
    struct swat3_music_track *t=m->tracks[i];
    if(t->fading_out)continue;
    t->fading_out=1;
    t->target=0;t->fade_left=fade_frames(t->fade_out);
    if(!t->fade_left)t->active=0;
  }
  swat3_music_collect(m);
  for(int i=0;i<2;i++)if(!m->tracks[i]){m->tracks[i]=next;next=NULL;break;}
  release(next);snprintf(m->selected,sizeof m->selected,"%s",name);
}
void swat3_music_pump(struct swat3_music *m)
{
  for(int i=0;i<2;i++)if(m->tracks[i])pump(m->tracks[i]);
}
void swat3_music_mix(struct swat3_music *m,int16_t *lr,size_t frames)
{
  for(size_t f=0;f<frames;f++) {
    float value=0;
    for(int i=0;i<2;i++) {
      struct swat3_music_track *t=m->tracks[i];if(!t||!t->active)continue;
      if(t->fade_left) {
        t->gain+=(t->target-t->gain)/(float)t->fade_left;
        if(!--t->fade_left){t->gain=t->target;if(t->target==0){t->active=0;continue;}}
      }
      uint64_t read=atomic_load_explicit(&t->read,memory_order_relaxed);
      int eof=atomic_load_explicit(&t->eof,memory_order_acquire);
      uint64_t write=atomic_load_explicit(&t->write,memory_order_acquire);
      if(read==write) {
        if(eof)t->active=0;
        else atomic_fetch_add_explicit(&t->underruns,1,memory_order_relaxed);
        continue;
      }
      value+=t->ring[read%SWAT3_MUSIC_RING]*t->gain;
      atomic_store_explicit(&t->read,read+1,memory_order_release);
    }
    for(int ch=0;ch<2;ch++) {
      float mixed=lr[f*2+ch]+value;
      if(mixed>32767)mixed=32767;else if(mixed< -32768)mixed=-32768;
      lr[f*2+ch]=(int16_t)mixed;
    }
  }
}
struct swat3_music_stats swat3_music_stats(const struct swat3_music *m)
{
  struct swat3_music_stats s={0};
  for(int i=0;i<2;i++) {
    const struct swat3_music_track *t=m->tracks[i];if(!t)continue;
    s.streams+=t->active!=0;s.encoded_bytes+=t->bytes;s.loops+=t->loops;s.gain[i]=t->gain;
    s.buffered_frames+=(size_t)(atomic_load(&t->write)-atomic_load(&t->read));
    s.underruns+=atomic_load(&t->underruns);
  }
  return s;
}
