/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sa/audio.h"

#include <SDL2/SDL.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "core/log.h"
#include "core/loop.h"
#include "sa/dialog.h"
#include "sa/music.h"
#include "sim/items.h"

#define CLIP_CAP 128
#define EVENT_CAP 64
#define RADIO_CAP 64
#define AMBIENT_CAP 64
#define NEGATIVE_CAP 128
#define MUSIC_ROUTE_CAP (2*(SWAT3_SA_MAX_CELLS+1))

enum clip_result { CLIP_OK, CLIP_INVALID, CLIP_RETRY };

struct ambient_source {
  const struct swat3_pcm *pcm;
  struct swat3_vec3 pos;
  float volume, min_range, max_range;
  int loop, voice, started;
  uint64_t generation;
};

struct audio_event {
  enum swat3_sa_event_kind kind;
  struct swat3_vec3 pos;
  int weapon;
  char message[96];
};

struct dialog_trigger {
  uint32_t entity;
  int flags, state, inside, activation;
  uint64_t due, delay, reset;
  int once;
};

struct dialog_entry {
  struct swat3_dialog_cue *cue;
  struct swat3_dialog *table;
  size_t index;
  unsigned depth;
};

struct swat3_audio {
  struct swat3_vfs *vfs;
  SDL_AudioDeviceID device;
  int subsystem;
  int virtual_clock; /* Failed device open; offline mixing otherwise stays manual. */
  struct swat3_sa_world mixer;
  struct swat3_music music;
  struct music_route {
    char name[64],wave[64];
    float volume,fade_in,fade_out;
    int loop;
  } music_routes[MUSIC_ROUTE_CAP];
  size_t nmusic_routes;
  char cell_music[SWAT3_SA_MAX_CELLS][2][64],default_music[2][64];
  char failed_music[64];
  struct { char name[64]; struct swat3_pcm pcm; int pinned; } clips[CLIP_CAP];
  size_t nclips;
  size_t cached_samples;
  char negative[NEGATIVE_CAP][64];
  size_t nnegative, negative_next;
  enum clip_result clip_result;
  uint64_t radio_retry;
  unsigned radio_attempts;
  /* One queue head may exceed the shared cache after three pressure misses.
   * Bounded by the decoder's 120-second limit (5,292,000 bytes); never shared
   * with ambient/effect voices, and replaced only after its voice finishes. */
  struct swat3_pcm radio_pcm;
  int radio_overflow;
  struct swat3_dialog dialog, mission_dialog;
  struct dialog_trigger *triggers;
  size_t ntriggers;
  struct { uint32_t entity; enum swat3_audio_activation cause; } activations[EVENT_CAP];
  size_t nactivations;
  struct swat3_audio_dialog_stats dialog_stats;
  char caption[512];
  char map[32];
  struct audio_event events[EVENT_CAP];
  size_t nevents;
  struct dialog_entry radio[RADIO_CAP], completed;
  int has_completed;
  size_t nradio;
  int radio_voice;
  uint64_t radio_generation;
  int playing;
  size_t mission;
  uint64_t tick;
  struct ambient_source ambient[AMBIENT_CAP];
  size_t nambient;
};

static void lock(struct swat3_audio *a)
{
  if (a->device) SDL_LockAudioDevice(a->device);
}

static void unlock(struct swat3_audio *a)
{
  if (a->device) SDL_UnlockAudioDevice(a->device);
}

/* Called with the device locked. Ambient sources retain their PCM even when
 * currently out of range; active voices and this update's ready cues pin it. */
static int evictable(struct swat3_audio *a,size_t slot)
{
  const struct swat3_pcm *pcm=&a->clips[slot].pcm;
  if(a->clips[slot].pinned)return 0;
  for(size_t i=0;i<a->nambient;i++)if(a->ambient[i].pcm==pcm)return 0;
  for(size_t i=0;i<SWAT3_SA_MAX_VOICES;i++)
    if(a->mixer.voices[i].active&&a->mixer.voices[i].pcm==pcm->samples)return 0;
  return 1;
}

static void evict(struct swat3_audio *a,size_t slot)
{
  a->cached_samples-=a->clips[slot].pcm.nsamples;
  swat3_fmt_free_pcm(&a->clips[slot].pcm);
  memset(&a->clips[slot],0,sizeof a->clips[slot]);
}

/* Readers return mono S16. Resample once, outside the callback/device lock.
 * Long loops are allowed within a shared 16 MiB decoded-PCM budget. */
static const struct swat3_pcm *clip(struct swat3_audio *a, const char *base)
{
  if(a)a->clip_result=CLIP_INVALID;
  if (!a || !base || !*base) return NULL;
  for (size_t i = 0; i < a->nclips; i++)
    if (!strcmp(a->clips[i].name, base)) {a->clip_result=CLIP_OK;a->clips[i].pinned=1;return &a->clips[i].pcm;}
  for(size_t i=0;i<a->nnegative;i++)if(!strcmp(a->negative[i],base)) {
    a->dialog_stats.negative_hits++;return NULL;
  }
  if (!a->vfs) return NULL;
  a->dialog_stats.clip_load_attempts++;
  struct swat3_pcm src = {0};
  uint8_t *buf = NULL;
  size_t len = 0;
  char name[80];
  snprintf(name, sizeof name, "%s.cmp", base);
  int rc = -1;
  if (swat3_vfs_slurp_audio(a->vfs,a->map,name,&buf,&len) == 0) {
    rc = swat3_fmt_load_cmp(buf, len, &src);
    free(buf);
  }
  if (rc != 0) {
    snprintf(name, sizeof name, "%s.wav", base);
    if (swat3_vfs_slurp_audio(a->vfs,a->map,name,&buf,&len) == 0) {
      rc = swat3_fmt_load_wav(buf, len, &src);
      free(buf);
    }
  }
  if (rc != 0 || !src.sample_rate || !src.nsamples) {
    swat3_fmt_free_pcm(&src);
    goto invalid;
  }
  uint64_t count = (uint64_t)src.nsamples * SWAT3_AUDIO_RATE / src.sample_rate;
  if (!count || count > SWAT3_AUDIO_RATE * 120u) {
    swat3_fmt_free_pcm(&src);
    goto invalid;
  }
  struct swat3_pcm decoded={SWAT3_AUDIO_RATE,(size_t)count,NULL};
  decoded.samples = malloc((size_t)count * sizeof *decoded.samples);
  if (decoded.samples) {
    for (size_t i = 0; i < decoded.nsamples; i++) {
      uint64_t phase = (uint64_t)i * src.sample_rate;
      size_t at = (size_t)(phase / SWAT3_AUDIO_RATE);
      size_t next = at + 1 < src.nsamples ? at + 1 : at;
      int64_t frac = (int64_t)(phase % SWAT3_AUDIO_RATE);
      decoded.samples[i] = (int16_t)((src.samples[at] * (SWAT3_AUDIO_RATE - frac) +
                                  src.samples[next] * frac) / SWAT3_AUDIO_RATE);
    }
  }
  swat3_fmt_free_pcm(&src);
  a->clip_result=CLIP_RETRY;
  if(!decoded.samples)return NULL;
  lock(a);
  size_t slot=a->nclips;
  for(size_t i=0;i<a->nclips;i++)if(!a->clips[i].pcm.samples){slot=i;break;}
  if(slot==CLIP_CAP) {
    slot=0;while(slot<a->nclips&&!evictable(a,slot))slot++;
  }
  if(slot==a->nclips&&a->nclips==CLIP_CAP)goto full;
  if(slot==a->nclips)a->nclips++;
  else evict(a,slot);
  a->clips[slot].pinned=1;
  while(count>8u*1024u*1024u-a->cached_samples) {
    size_t i=0;
    while(i<a->nclips&&(!a->clips[i].pcm.samples||!evictable(a,i)))i++;
    if(i==a->nclips){a->clips[slot].pinned=0;goto full;}
    evict(a,i);
  }
  a->clips[slot].pcm=decoded;a->cached_samples+=(size_t)count;
  snprintf(a->clips[slot].name,sizeof a->clips[slot].name,"%s",base);
  a->clip_result=CLIP_OK;
  unlock(a);return &a->clips[slot].pcm;
full:
  if(a->radio_overflow) {
    swat3_fmt_free_pcm(&a->radio_pcm);
    a->radio_pcm=decoded;a->clip_result=CLIP_OK;
    unlock(a);return &a->radio_pcm;
  }
  unlock(a);swat3_fmt_free_pcm(&decoded);return NULL;
invalid:
  snprintf(a->negative[a->negative_next],sizeof a->negative[0],"%s",base);
  a->negative_next=(a->negative_next+1)%NEGATIVE_CAP;
  if(a->nnegative<NEGATIVE_CAP)a->nnegative++;
  return NULL;
}

static void load_table(struct swat3_audio *a, const char *map, const char *path,
                       struct swat3_dat_table *table)
{
  uint8_t *buf = NULL; size_t len = 0;
  int rc = map ? swat3_vfs_slurp_mission(a->vfs, map, path, &buf, &len)
               : swat3_vfs_slurp(a->vfs, path, &buf, &len);
  if (!rc) { (void)swat3_fmt_parse_dat((char *)buf, len, table); free(buf); }
}

/* Decode scene cues before locking the device. Tables are scoped to the
 * current mission archive: another mission's identically named DAT cannot win. */
static int asset_int(const char *text, int low, int high, int fallback)
{
  if(!text)return fallback;
  char *end;
  errno=0;
  long value=strtol(text,&end,10);
  if(end==text)return fallback;
  while(isspace((unsigned char)*end))end++;
  if(*end || (errno && errno!=ERANGE))return fallback;
  if(value<low)return low;
  if(value>high)return high;
  return (int)value;
}

static float asset_float(const char *text,float fallback)
{
  if(!text)return fallback;
  char *end;errno=0;float v=strtof(text,&end);
  if(end==text||errno||!isfinite(v))return fallback;
  while(isspace((unsigned char)*end))end++;
  return *end?fallback:v;
}

static void load_music_routes(struct swat3_audio *a,const struct swat3_sim *sim,
                               const struct swat3_dat_table tables[2])
{
  a->nmusic_routes=0;a->failed_music[0]=0;
  memset(a->cell_music,0,sizeof a->cell_music);memset(a->default_music,0,sizeof a->default_music);
  for(uint32_t i=0;i<sim->scn.nentities;i++) {
    const struct swat3_scn_entity *e=&sim->scn.entities[i];
    const char *cls=swat3_scn_ent_get(e,"classname");if(!cls)continue;
    char (*keys)[64]=NULL;
    if(!SDL_strcasecmp(cls,"worldspawn"))keys=a->default_music;
    else if(!SDL_strcasecmp(cls,"cell")) {
      const char *name=swat3_scn_ent_get(e,"targetname");
      for(int c=0;name&&c<sim->sa.ncells;c++)if(!SDL_strcasecmp(name,sim->sa.cells[c].name)) {
        keys=a->cell_music[c];break;
      }
    }
    if(keys)for(int mode=0;mode<2;mode++) {
      const char *key=swat3_scn_ent_get(e,mode?"dynamicmusic":"music");
      if(key&&strlen(key)<64)snprintf(keys[mode],64,"%s",key);
    }
  }
  for(int t=0;t<2;t++)for(size_t r=0;r<tables[t].nrows;r++) {
    const struct swat3_dat_row *row=&tables[t].rows[r];
    if(SDL_strcasecmp(row->block,"Sounds")||row->ncols<6||
       strlen(row->cols[0])>=64||strlen(row->cols[1])>=64)continue;
    int needed=0;
    for(int mode=0;mode<2;mode++) {
      needed|=!SDL_strcasecmp(a->default_music[mode],row->cols[0]);
      for(int c=0;c<sim->sa.ncells;c++)needed|=!SDL_strcasecmp(a->cell_music[c][mode],row->cols[0]);
    }
    if(!needed)continue;
    size_t at=0;
    while(at<a->nmusic_routes&&SDL_strcasecmp(a->music_routes[at].name,row->cols[0]))at++;
    if(at==MUSIC_ROUTE_CAP)continue;
    struct music_route route={0};
    snprintf(route.name,sizeof route.name,"%s",row->cols[0]);
    snprintf(route.wave,sizeof route.wave,"%s",row->cols[1]);
    route.volume=asset_float(row->cols[2],-1)/100;
    route.loop=asset_int(row->cols[5],0,1,0);
    route.fade_in=row->ncols>6?asset_float(row->cols[6],-1):0;
    route.fade_out=row->ncols>7?asset_float(row->cols[7],-1):0;
    if(route.volume<0||route.volume>1||route.fade_in<0||route.fade_out<0||
       route.fade_in>120||route.fade_out>120)continue;
    a->music_routes[at]=route;if(at==a->nmusic_routes)a->nmusic_routes++;
  }
}

static void update_music(struct swat3_audio *a,const struct swat3_sim *sim,struct swat3_vec3 ear)
{
  if(a->virtual_clock)return;
  int mode=sim->roe_mode==SWAT3_ROE_DYNAMIC,cell=swat3_sa_cell_at(&sim->sa,ear);
  const char *name=cell>=0?a->cell_music[cell][mode]:"";
  if(!*name)name=a->default_music[mode];
  if(!SDL_strcasecmp(name,"none")||!strcmp(name,"0"))name="";
  lock(a);swat3_music_collect(&a->music);
  int select=swat3_music_can_select(&a->music,name);unlock(a);
  if(select&&(!*a->failed_music||strcmp(a->failed_music,name))) {
    const struct music_route *route=NULL;
    for(size_t i=0;i<a->nmusic_routes;i++)if(!SDL_strcasecmp(a->music_routes[i].name,name)) {
      route=&a->music_routes[i];break;
    }
    struct swat3_music_track *next=route?swat3_music_load(a->vfs,a->map,route->wave,
        route->volume,route->loop,route->fade_in,route->fade_out):NULL;
    if(!*name||next) {
      lock(a);swat3_music_select(&a->music,next,name);unlock(a);
      a->failed_music[0]=0;
    } else snprintf(a->failed_music,sizeof a->failed_music,"%s",name);
  }
  swat3_music_pump(&a->music);
}

static void load_ambient(struct swat3_audio *a, const struct swat3_sim *sim)
{
  a->nambient = 0;
  a->nmusic_routes=0;a->failed_music[0]=0;
  memset(a->cell_music,0,sizeof a->cell_music);memset(a->default_music,0,sizeof a->default_music);
  if (!a->vfs || sim->loaded != 1 || sim->current_mission >= sim->nmissions) return;
  struct swat3_dat_table tables[2] = {{0}};
  load_table(a, NULL, "SWATDATA/Data/Global/SOUNDS.DAT", &tables[0]);
  const char *map = sim->missions[sim->current_mission].map_name;
  if (strlen(map) == 8 && !SDL_strncasecmp(map, "mission", 7)) {
    char path[128];
    snprintf(path, sizeof path, "SWATDATA/Data/Mission/Sound/%c_Sounds.dat", map[7]);
    load_table(a, NULL, path, &tables[1]);
  } else load_table(a, map, "data/missionsounds.dat", &tables[1]);
  load_music_routes(a,sim,tables);
  for (uint32_t e = 0; e < sim->scn.nentities && a->nambient < AMBIENT_CAP; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    const char *cls = swat3_scn_ent_get(ent, "classname");
    const char *flags = swat3_scn_ent_get(ent, "spawnflags");
    const char *name = swat3_scn_ent_get(ent, "SoundName");
    const char *origin = swat3_scn_ent_get(ent, "origin");
    if (!cls || SDL_strcasecmp(cls, "soundent") || !(asset_int(flags,0,INT_MAX,0) & 1) || !name || !origin) continue;
    const struct swat3_dat_row *row = NULL;
    for (int t = 0; t < 2; t++) for (size_t r = 0; r < tables[t].nrows; r++)
      if (tables[t].rows[r].ncols >= 6 && !SDL_strcasecmp(tables[t].rows[r].cols[0], name)) row = &tables[t].rows[r];
    if (!row) continue;
    struct ambient_source b = {0}; b.voice = -1;
    if (sscanf(origin, "%f %f %f", &b.pos.x, &b.pos.y, &b.pos.z) != 3) continue;
    b.volume = strtof(row->cols[2], NULL) / 100.f;
    b.min_range = strtof(row->cols[3], NULL); b.max_range = strtof(row->cols[4], NULL);
    b.loop = asset_int(row->cols[5],0,1,0);
    if (!isfinite(b.volume) || !isfinite(b.min_range) || !isfinite(b.max_range) ||
        !isfinite(b.pos.x) || !isfinite(b.pos.y) || !isfinite(b.pos.z) ||
        b.volume < 0 || b.volume > 1 || b.min_range < 0 || b.max_range < b.min_range) continue;
    b.pcm = clip(a, row->cols[1]);
    if (b.pcm) a->ambient[a->nambient++] = b;
  }
  for (int t = 0; t < 2; t++) swat3_fmt_free_dat(&tables[t]);
}

/* A slot number alone ceases to identify a source as soon as it is recycled.
 * Check ownership before every update/stop and before waiting on a radio cue. */
static struct swat3_sa_voice *owned_voice(struct swat3_audio *a, int slot,
                                         uint64_t generation)
{
  if (slot < 0 || slot >= SWAT3_SA_MAX_VOICES) return NULL;
  struct swat3_sa_voice *v = &a->mixer.voices[slot];
  return v->active && v->generation == generation ? v : NULL;
}

static void update_ambient(struct swat3_audio *a, struct swat3_vec3 ear, float yaw)
{
  unsigned active = 0;
  for (size_t i = 0; i < a->nambient; i++) {
    struct ambient_source *b = &a->ambient[i];
    struct swat3_sa_voice *v = owned_voice(a, b->voice, b->generation);
    float dx = b->pos.x-ear.x, dy = b->pos.y-ear.y, dz = b->pos.z-ear.z;
    float dist = sqrtf(dx*dx+dy*dy+dz*dz), gain = b->volume;
    if (b->max_range > 0 && dist > b->min_range)
      gain *= b->max_range > b->min_range ? fmaxf(0, (b->max_range-dist)/(b->max_range-b->min_range)) : 0;
    if (gain <= 0 || active >= 8) { if(v)v->active=0; b->voice=-1; continue; }
    if (!v && (!b->started || b->loop)) {
      int free_slot = 0;
      for(int k=0;k<SWAT3_SA_MAX_VOICES;k++)free_slot+=!a->mixer.voices[k].active;
      if (!free_slot) continue;
      b->voice = swat3_sa_trigger_voice(&a->mixer,b->pcm,SWAT3_SA_RADIO,ear,ear,yaw);
      if(b->voice<0)continue;
      v=&a->mixer.voices[b->voice];v->loop=b->loop;b->started=1;
      b->generation=v->generation;
    }
    if (!v) continue;
    active++;
    struct swat3_sa_hearing h;
    swat3_sa_propagate(&a->mixer,SWAT3_SA_DOOR,b->pos,ear,0,&h);
    if (b->max_range > 0) {
      float direct_db = 68.f - 6.f*log2f(1.f+dist/56.f);
      gain *= powf(10.f, fminf(0.f,h.perceived_db-direct_db)/20.f);
    }
    float pan = b->max_range > 0 ? h.arrival_dir.x*sinf(yaw)-h.arrival_dir.z*cosf(yaw) : 0;
    pan=fmaxf(-1,fminf(1,pan));
    v->gain_l=gain*(.75f-.5f*pan);v->gain_r=gain*(.75f+.5f*pan);
    v->lowpass_cutoff=b->max_range>0?h.lowpass_cutoff:1;
    v->reverb_send=b->max_range>0?h.reverb_mix*.35f:0;
  }
}

static size_t queue_dialog(struct swat3_audio *a,const char *noun,
                            const char *verb,const char *variant,unsigned depth,
                            int prepend)
{
  if(!a)return 0;
  struct swat3_dialog *tables[]={&a->mission_dialog,&a->dialog};
  size_t queued=0;
  for(size_t t=0;t<2;t++) {
    size_t found=0;
    for(size_t i=0;i<tables[t]->count;i++)
      found+=swat3_dialog_matches(&tables[t]->cues[i],noun,verb,variant)!=0;
    if(found>RADIO_CAP-a->nradio)return 0; /* Whole sequence, or no enqueue. */
    if (prepend && found) memmove(a->radio+found,a->radio,a->nradio*sizeof a->radio[0]);
    size_t at=prepend?0:a->nradio;
    for(size_t i=0;i<tables[t]->count;i++) {
      struct swat3_dialog_cue *cue=&tables[t]->cues[i];
      if(!swat3_dialog_matches(cue,noun,verb,variant))continue;
      a->radio[at++]=(struct dialog_entry){cue,tables[t],i,depth};
      queued++;a->dialog_stats.queued++;
    }
    a->nradio+=found;
    if(found)break; /* Mission-specific sequences replace global ones. */
  }
  return queued;
}

size_t swat3_audio_dialog(struct swat3_audio *a,const char *noun,
                           const char *verb,const char *variant)
{
  return queue_dialog(a,noun,verb,variant,0,0);
}

/* Expand source-ordered follow-on requests only after their preceding cue
 * finishes (also after a missing cue). No recursive execution, sim writes or
 * callback work. Eight nested requests bound cycles across update calls. */
static void finish_dialog(struct swat3_audio *a)
{
  if (!a->has_completed) return;
  struct dialog_entry done=a->completed;
  a->has_completed=0;
  for (size_t i=done.table->ninstructions;i>0;i--) {
    const struct swat3_dialog_instruction *s=&done.table->instructions[i-1];
    if (s->after_cue!=done.index) continue;
    if (done.depth>=8) { a->dialog_stats.script_dropped++; continue; }
    size_t count=queue_dialog(a,s->noun,s->verb,s->variant,done.depth+1,1);
    if (count) a->dialog_stats.script_requests++;
    else a->dialog_stats.script_dropped++;
  }
}

static int dialog_actor(const struct swat3_dialog_cue *cue,
                          const struct swat3_sim *sim, struct swat3_vec3 *pos)
{
  /* R is the table's radio delivery marker. Other delivery variants still
   * need original behavioral probes; route only an exact named actor. */
  if (cue->delivery[0]=='R' && (!cue->delivery[1] || cue->delivery[1]==' ' || cue->delivery[1]=='.')) return 0;
  for (size_t i=0;i<sim->nnpcs;i++) {
    const struct swat3_npc *n=&sim->npcs[i];
    if (n->active && n->state!=SWAT3_NPC_INCAPACITATED &&
        !SDL_strcasecmp(cue->speaker,n->name)) { *pos=n->pos; return 1; }
  }
  return 0;
}

struct swat3_audio_dialog_stats swat3_audio_dialog_stats(const struct swat3_audio *a)
{
  return a?a->dialog_stats:(struct swat3_audio_dialog_stats){0};
}

const char *swat3_audio_caption(const struct swat3_audio *a)
{
  return a?a->caption:"";
}

void swat3_audio_activate(struct swat3_audio *a,uint32_t entity,
                           enum swat3_audio_activation cause)
{
  if(!a||a->nactivations==EVENT_CAP||
     (cause!=SWAT3_AUDIO_TARGET&&cause!=SWAT3_AUDIO_SHOT&&
      cause!=SWAT3_AUDIO_USE&&cause!=SWAT3_AUDIO_TOOLKIT))return;
  a->activations[a->nactivations].entity=entity;
  a->activations[a->nactivations++].cause=cause;
}

void swat3_audio_scene_event(void *ctx,uint32_t entity,unsigned cause)
{
  swat3_audio_activate(ctx,entity,(enum swat3_audio_activation)cause);
}

int swat3_audio_scene_ready(void *ctx,uint32_t entity,unsigned cause,uint64_t tick)
{
  const struct swat3_audio *a=ctx;
  if(!a)return 0;
  for(size_t i=0;i<a->ntriggers;i++) {
    const struct dialog_trigger *t=&a->triggers[i];
    if(t->entity!=entity)continue;
    if(!(t->flags&cause)|| (t->state!=0&&!(t->state==2&&tick>=t->due)))return 0;
    /* A notification already accepted this tick has claimed this trigger. */
    for(size_t j=0;j<a->nactivations;j++)if(a->activations[j].entity==entity)return 0;
    return 1;
  }
  return 0;
}

static double asset_seconds(const char *text,double fallback)
{
  if(!text)return fallback;
  char *end;errno=0;double v=strtod(text,&end);
  if(end==text)return fallback;
  while(isspace((unsigned char)*end))end++;
  if(*end||errno||!isfinite(v))return fallback;
  return fmax(-1,fmin(3600,v));
}

static void trigger_dialog(struct swat3_audio *a,const struct swat3_scn_entity *e,int dynamic)
{
  const char *request=swat3_scn_ent_get(e,dynamic?"DynamicDialog":"Dialog");
  char noun[32],verb[32],variant[32],extra[2];
  if(request&&sscanf(request,"%31s %31s %31s %1s",noun,verb,variant,extra)==3)
    (void)swat3_audio_dialog(a,noun,verb,variant);
}

static void load_mission_dialog(struct swat3_audio *a,const struct swat3_sim *sim)
{
  swat3_dialog_free(&a->mission_dialog);free(a->triggers);a->triggers=NULL;a->ntriggers=0;
  a->nactivations=0;
  memset(&a->dialog_stats,0,sizeof a->dialog_stats);a->caption[0]=0;
  if(!a->vfs||sim->current_mission>=sim->nmissions)return;
  const char *map=sim->missions[sim->current_mission].map_name;
  uint8_t *buf=NULL;size_t len=0;
  int rc=swat3_vfs_slurp_mission(a->vfs,map,"data/missiondialog.dat",&buf,&len);
  if(rc&&strlen(map)==8&&!SDL_strncasecmp(map,"mission",7)) {
    char path[128];
    snprintf(path,sizeof path,"SWATDATA/Data/Mission/Dialog/%c_dialog.dat",map[7]);
    rc=swat3_vfs_slurp(a->vfs,path,&buf,&len);
  }
  if(!rc){(void)swat3_dialog_parse((char *)buf,len,&a->mission_dialog);free(buf);}
  a->dialog_stats.mission_cues=a->mission_dialog.count;
  if(sim->scn.nentities&&sim->scn.nentities<=8192)
    a->triggers=calloc(sim->scn.nentities,sizeof *a->triggers);
  for(uint32_t i=0;a->triggers&&i<sim->scn.nentities;i++) {
    const struct swat3_scn_entity *e=&sim->scn.entities[i];
    const char *cls=swat3_scn_ent_get(e,"classname");
    if(!cls||(SDL_strcasecmp(cls,"Trigger")&&SDL_strcasecmp(cls,"Info_Trigger")&&
              SDL_strcasecmp(cls,"Trigger_Device")))continue;
    struct dialog_trigger *t=&a->triggers[a->ntriggers++];t->entity=i;
    t->flags=asset_int(swat3_scn_ent_get(e,"spawnflags"),0,INT_MAX,0);
    t->state=asset_int(swat3_scn_ent_get(e,"State"),0,3,0);
    t->delay=(uint64_t)ceil(fmax(0,asset_seconds(swat3_scn_ent_get(e,"TriggerDelay"),0))*SWAT3_TICK_RATE_HZ);
    double reset=asset_seconds(swat3_scn_ent_get(e,"ResetDelay"),0);
    t->once=reset<0;t->reset=(uint64_t)ceil(fmax(0,reset)*SWAT3_TICK_RATE_HZ);
    t->due=sim->tick+(t->state==2?t->reset:t->delay);
  }
  for (int ord = 0; ord < 64 && sim->disarmed_devices != 0ULL; ord++) {
    if ((sim->disarmed_devices & (1ULL << (unsigned)ord)) == 0ULL) continue;
    uint32_t ent_idx = 0;
    if (swat3_items_resolve_device_ordinal(sim, ord, &ent_idx) &&
        swat3_audio_scene_ready(a, ent_idx, SWAT3_AUDIO_TOOLKIT, sim->tick))
      swat3_audio_activate(a, ent_idx, SWAT3_AUDIO_TOOLKIT);
  }
  (void)swat3_audio_dialog(a,"ENTER_MISSION","ALL",map);
  /* Older missions without a startup entity keep their entry exchange in
   * HIGHGROUND/START_MISSION. An explicit delayed trigger takes precedence. */
  int scripted_start=0;
  for(size_t i=0;i<a->ntriggers;i++) {
    const struct swat3_scn_entity *e=&sim->scn.entities[a->triggers[i].entity];
    const char *s=swat3_scn_ent_get(e,sim->roe_mode==SWAT3_ROE_DYNAMIC?"DynamicDialog":"Dialog");
    if(s) {
      char noun[32],verb[32],variant[32];
      if(sscanf(s,"%31s %31s %31s",noun,verb,variant)==3&&!SDL_strcasecmp(variant,"START_MISSION"))scripted_start=1;
    }
  }
  if(!scripted_start)(void)swat3_audio_dialog(a,"HIGHGROUND","ALL","START_MISSION");
}

static int touches(const struct swat3_scn_submodel *m,struct swat3_vec3 p)
{
  return p.x+16>=m->bmin.x&&p.x-16<=m->bmax.x&&
         p.y+64>=m->bmin.y&&p.y<=m->bmax.y&&
         p.z+16>=m->bmin.z&&p.z-16<=m->bmax.z;
}

static void update_dialog_triggers(struct swat3_audio *a,const struct swat3_sim *sim,
                                   int local_slot)
{
  size_t ready[EVENT_CAP],nready=0;
  for(size_t i=0;i<a->ntriggers;i++) {
    struct dialog_trigger *t=&a->triggers[i];
    const struct swat3_scn_entity *e=&sim->scn.entities[t->entity];
    int inside=0;
    if(e->model_idx>0&&(uint32_t)e->model_idx<=sim->scn.nsubmodels) {
      const struct swat3_scn_submodel *m=&sim->scn.submodels[e->model_idx-1];
      inside=(t->flags&1)&&touches(m,sim->player.pos);
      int officer_slot=0;
      for(size_t j=0;j<sim->nnpcs&&!inside;j++) {
        const struct swat3_npc *n=&sim->npcs[j];
        if(n->active&&n->role==SWAT3_ROLE_OFFICER)officer_slot++;
        int player=n->human_controlled||(local_slot>0&&officer_slot==local_slot);
        int bit=n->role==SWAT3_ROLE_OFFICER?(player?1:2):
                n->role==SWAT3_ROLE_SUSPECT?4:128|256;
        if(n->active&&n->state!=SWAT3_NPC_INCAPACITATED&&(t->flags&bit))inside=touches(m,n->pos);
      }
    }
    if(t->state==2&&sim->tick>=t->due)t->state=0;
    int activate=inside&&!t->inside,cause=0;
    for(size_t j=0;j<a->nactivations;j++) {
      if(a->activations[j].entity==t->entity&&
         (!a->activations[j].cause||(t->flags&a->activations[j].cause))) {
        activate=1;cause=a->activations[j].cause;break;
      }
    }
    if(t->state==0&&activate){t->state=1;t->due=sim->tick+t->delay;t->activation=cause;}
    if(t->state==1&&sim->tick>=t->due&&nready<EVENT_CAP)ready[nready++]=i;
    t->inside=inside;
  }
  /* A bounded worklist handles forward/backward target chains in the same
   * update. Overflow remains in state 1 for a later tick; cycles cannot
   * rearm a trigger that has already entered its reset/disabled state. */
  for(size_t r=0;r<nready;r++) {
    struct dialog_trigger *t=&a->triggers[ready[r]];
    if(t->state!=1||sim->tick<t->due)continue;
    const struct swat3_scn_entity *e=&sim->scn.entities[t->entity];
    trigger_dialog(a,e,sim->roe_mode==SWAT3_ROE_DYNAMIC);a->dialog_stats.triggers++;
    t->state=t->once?3:2;t->due=sim->tick+t->reset;
    const char *cls=swat3_scn_ent_get(e,"classname");
    const char *target=swat3_scn_ent_get(e,cls&&!SDL_strcasecmp(cls,"Trigger_Device")&&
                    t->activation==SWAT3_AUDIO_TOOLKIT?"Target2":"target");
    if(!target||!*target)continue;
    for(size_t j=0;j<a->ntriggers;j++) {
      struct dialog_trigger *next=&a->triggers[j];
      const char *name=swat3_scn_ent_get(&sim->scn.entities[next->entity],"targetname");
      if(next->state||!name||SDL_strcasecmp(name,target))continue;
      next->state=1;next->due=sim->tick+next->delay;next->activation=0;
      if(next->due<=sim->tick&&nready<EVENT_CAP)ready[nready++]=j;
    }
  }
}

/* A sound effect may select the first line; radio requests enqueue the whole
 * sequence through swat3_audio_dialog instead. */
static const struct swat3_pcm *dialog(struct swat3_audio *a, const char *actor,
                                     const char *event, int stealth)
{
  const struct swat3_dialog *tables[]={&a->mission_dialog,&a->dialog};
  for(size_t t=0;t<2;t++)for(size_t i=0;i<tables[t]->count;i++) {
    const struct swat3_dialog_cue *cue=&tables[t]->cues[i];
    if(swat3_dialog_matches(cue,actor,event,stealth?"STEALTH":"DYNAMIC")||
       swat3_dialog_matches(cue,actor,event,"ALL")||swat3_dialog_matches(cue,actor,event,"ARMED")) {
      return clip(a,cue->wave);
    }
  }
  return NULL;
}

struct swat3_audio *swat3_audio_create(struct swat3_vfs *vfs)
{
  struct swat3_audio *a = calloc(1, sizeof *a);
  if (!a) return NULL;
  a->vfs = vfs;
  a->radio_voice = -1;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (vfs && swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/dialog.dat", &buf, &len) == 0) {
    (void)swat3_dialog_parse((char *)buf,len,&a->dialog);free(buf);
  }
  return a;
}

void swat3_audio_mix(struct swat3_audio *a, int16_t *lr, size_t frames)
{
  if (!lr) return;
  memset(lr, 0, frames * 2 * sizeof *lr);
  if (a) {
    swat3_sa_mix_stereo(&a->mixer, lr, frames);
    swat3_music_mix(&a->music,lr,frames);
  }
}

static void callback(void *ctx, Uint8 *stream, int bytes)
{
  memset(stream, 0, (size_t)bytes);
  swat3_audio_mix(ctx, (int16_t *)stream, (size_t)bytes / (2 * sizeof(int16_t)));
}

int swat3_audio_open(struct swat3_audio *a)
{
  if (!a) return -1;
  if (a->device) return 0;
  if (!a->subsystem) {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) goto fail;
    a->subsystem = 1;
  }
  SDL_AudioSpec want;
  SDL_zero(want);
  want.freq = SWAT3_AUDIO_RATE;
  want.format = AUDIO_S16SYS;
  want.channels = 2;
  want.samples = 512;
  want.callback = callback;
  want.userdata = a;
  a->device = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
  if (!a->device) goto fail;
  a->virtual_clock = 0;
  SDL_PauseAudioDevice(a->device, 0);
  swat3_log(SWAT3_LOG_INFO, "audio", "%s: %d Hz stereo, 16 SA voices",
            SDL_GetCurrentAudioDriver(), SWAT3_AUDIO_RATE);
  return 0;
fail:
  a->virtual_clock = 1;
  swat3_log(SWAT3_LOG_WARN, "audio", "playback unavailable: %s", SDL_GetError());
  return -1;
}

void swat3_audio_destroy(struct swat3_audio *a)
{
  if (!a) return;
  /* Join callback before freeing any voice or PCM storage. */
  if (a->device) SDL_CloseAudioDevice(a->device);
  if (a->subsystem) SDL_QuitSubSystem(SDL_INIT_AUDIO);
  swat3_music_reset(&a->music);
  for (size_t i = 0; i < a->nclips; i++) swat3_fmt_free_pcm(&a->clips[i].pcm);
  swat3_fmt_free_pcm(&a->radio_pcm);
  swat3_dialog_free(&a->dialog);swat3_dialog_free(&a->mission_dialog);free(a->triggers);
  free(a);
}

void swat3_audio_event(void *ctx, enum swat3_sa_event_kind kind,
                      struct swat3_vec3 pos, int weapon, const char *message)
{
  struct swat3_audio *a = ctx;
  if (!a || a->nevents == EVENT_CAP) return;
  struct audio_event *e = &a->events[a->nevents++];
  e->kind = kind; e->pos = pos; e->weapon = weapon;
  snprintf(e->message, sizeof e->message, "%s", message ? message : "");
}

static const struct swat3_pcm *event_clip(struct swat3_audio *a,
                                         const struct audio_event *e, int stealth)
{
  switch (e->kind) {
  case SWAT3_SA_GUNSHOT_UNSUPPRESSED:
  case SWAT3_SA_GUNSHOT_SUPPRESSED: {
    const struct swat3_pcm *shot = e->message[0] ? clip(a, e->message) : NULL;
    return shot ? shot : clip(a, e->kind == SWAT3_SA_GUNSHOT_SUPPRESSED
                              ? "Gunshot_MP5_SUP" : "Gunshot_AR15");
  }
  case SWAT3_SA_BREACH_C2: return clip(a, "Gunshot_Semtex");
  case SWAT3_SA_FLASHBANG: return clip(a, "Gunshot_Flashbang");
  case SWAT3_SA_DOOR: return clip(a, "Structural_FrontDoorOpen_1");
  case SWAT3_SA_FOOTSTEP_RUN: return clip(a, "Movement_HardwoodFloor_1");
  case SWAT3_SA_FOOTSTEP_STEALTH: return clip(a, "Movement_RugOverWood_1");
  case SWAT3_SA_SHOUT: return dialog(a, "PLAYER", "SUS_COMPLY_1", stealth);
  case SWAT3_SA_RADIO: {
    const char *m = e->message;
    const char *key = NULL, *actor = "ELEMENT";
    if (strstr(m, "fall in")) key = "FALL_IN";
    else if (strstr(m, "move and clear")) key = "CLR";
    else if (strstr(m, "open and clear")) key = "STK_INT_TRY_DOR";
    else if (strstr(m, "bang and clear")) key = "BANG_CLR";
    else if (strstr(m, "hold and cover")) key = "COVER";
    else if (strstr(m, "restrain and secure")) key = "RESTRAIN";
    else if (strstr(m, "Suspect down")) key = "SUSPECT_DOWN";
    else if (strstr(m, "Suspect dropping")) key = "SUS_COMPLIED";
    else if (strstr(m, "cuffed") || strstr(m, "restrained")) key = "SUS_SECURED";
    else if (strstr(m, "Civilian safe")) key = "CIVI_SECURED";
    else if (strstr(m, "10-David is down")) key = "OFFICER_DOWN";
    else if (strstr(m, "stacked and ready")) key = "FALL_IN_REPLY";
    if(key&&!swat3_audio_dialog(a,actor,key,stealth?"STEALTH":"DYNAMIC")&&
       !swat3_audio_dialog(a,actor,key,"ALL"))
      (void)swat3_audio_dialog(a,actor,key,"ARMED");
    return NULL;
  }
  }
  return NULL;
}

void swat3_audio_update(struct swat3_audio *a, const struct swat3_sim *sim,
                       int playing, int local_slot)
{
  if (!a || !sim) return;
  for(size_t i=0;i<a->nclips;i++)a->clips[i].pinned=0;
  struct swat3_vec3 ear = sim->player.pos;
  float yaw = sim->player.yaw_rad;
  int slot = 0;
  for (size_t i = 0; local_slot > 0 && i < sim->nnpcs; i++) {
    if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER &&
        ++slot == local_slot) {
      ear = sim->npcs[i].pos; yaw = sim->npcs[i].yaw_rad;
      break;
    }
  }
  /* Decode/cache on the main thread, before taking the device lock. */
  int changed = playing != a->playing || sim->current_mission != a->mission || sim->tick < a->tick;
  if(a->virtual_clock&&!changed&&playing&&sim->tick>a->tick) {
    /* No callback exists. Advance silent voices arithmetically in O(voices),
     * including long tick gaps, without decoding or mixing discarded PCM. */
    uint64_t ticks=sim->tick-a->tick;
    uint64_t frames=ticks>UINT64_MAX/(SWAT3_AUDIO_RATE/SWAT3_TICK_RATE_HZ)?UINT64_MAX:
      ticks*(SWAT3_AUDIO_RATE/SWAT3_TICK_RATE_HZ);
    for(size_t i=0;i<SWAT3_SA_MAX_VOICES;i++) {
      struct swat3_sa_voice *v=&a->mixer.voices[i];
      if(!v->active)continue;
      size_t left=v->nsamples-v->cursor;
      if(v->loop&&v->nsamples) v->cursor=(v->cursor+frames%v->nsamples)%v->nsamples;
      else if(frames>=left)v->active=0;
      else v->cursor+=(size_t)frames;
    }
  }
  if (changed) {
    for(size_t i=0;i<a->dialog.count;i++)a->dialog.cues[i].failed=0;
    lock(a);
    swat3_music_reset(&a->music);
    swat3_sa_init(&a->mixer); a->nradio = 0; a->radio_voice = -1;
    a->has_completed=0;memset(&a->completed,0,sizeof a->completed);
    unlock(a);
    for (size_t i = 0; i < a->nclips; i++) swat3_fmt_free_pcm(&a->clips[i].pcm);
    swat3_fmt_free_pcm(&a->radio_pcm);
    a->nclips = 0; a->cached_samples = 0; a->nambient = 0;
    a->nnegative=0;a->negative_next=0;a->radio_retry=0;a->radio_attempts=0;
    snprintf(a->map,sizeof a->map,"%s",sim->current_mission<sim->nmissions?sim->missions[sim->current_mission].map_name:"");
    if (playing) {load_mission_dialog(a,sim);load_ambient(a, sim);}
    else {
      swat3_dialog_free(&a->mission_dialog);free(a->triggers);a->triggers=NULL;a->ntriggers=0;
      memset(&a->dialog_stats,0,sizeof a->dialog_stats);a->caption[0]=0;
    }
  }
  if(playing){update_music(a,sim,ear);update_dialog_triggers(a,sim,local_slot);}
  a->nactivations=0;
  lock(a);
  int finished=!owned_voice(a,a->radio_voice,a->radio_generation);
  unlock(a);
  if (playing && finished) finish_dialog(a);
  const struct swat3_pcm *ready[EVENT_CAP];
  for (size_t i = 0; i < a->nevents; i++)
    ready[i] = playing ? event_clip(a, &a->events[i], sim->roe_mode == SWAT3_ROE_STEALTH) : NULL;
  /* Loading the next line is main-thread work. The callback only reads PCM. */
  const struct swat3_pcm *next_radio=NULL;
  lock(a);
  int radio_ready=playing&&a->nradio&&sim->tick>=a->radio_retry&&
                  !owned_voice(a,a->radio_voice,a->radio_generation);
  unlock(a);
  if(radio_ready&&!a->radio[0].cue->failed) {
    a->dialog_stats.load_attempts++;
    a->radio_overflow=a->radio_attempts>=2;
    next_radio=clip(a,a->radio[0].cue->wave);
    a->radio_overflow=0;
    if(!next_radio&&a->clip_result==CLIP_RETRY&&a->radio_attempts<2) {
      /* Try the shared budget twice, 30 ticks apart; on the third attempt
       * use the dedicated head PCM so pinned loops cannot starve the queue. */
      a->radio_attempts++;
      a->radio_retry=sim->tick+SWAT3_TICK_RATE_HZ;
      a->dialog_stats.cache_waits++;radio_ready=0;
    } else if(!next_radio&&a->clip_result==CLIP_RETRY) {
      /* Allocation failure even for the reserved head: drop this occurrence
       * after 60 ticks. Do not poison the cue or block later radio lines. */
      a->dialog_stats.failed++;
    } else if(!next_radio) {
      a->radio[0].cue->failed=1;
      a->dialog_stats.failed++;
    }
  }
  lock(a);
  a->playing = playing; a->mission = sim->current_mission; a->tick = sim->tick;
  if (playing) {
    a->mixer.ncells = sim->sa.ncells;
    a->mixer.nportals = sim->sa.nportals;
    memcpy(a->mixer.cells, sim->sa.cells, sizeof a->mixer.cells);
    memcpy(a->mixer.portals, sim->sa.portals, sizeof a->mixer.portals);
    memcpy(a->mixer.door_tracked, sim->sa.door_tracked, sizeof a->mixer.door_tracked);
    memcpy(a->mixer.door_open, sim->sa.door_open, sizeof a->mixer.door_open);
    update_ambient(a, ear, yaw);
    for (size_t i = 0; i < a->nevents; i++) {
      if (a->events[i].kind != SWAT3_SA_RADIO) {
        swat3_sa_trigger_voice(&a->mixer, ready[i], a->events[i].kind,
                                a->events[i].pos, ear, yaw);
      }
    }
    if (radio_ready && !owned_voice(a, a->radio_voice, a->radio_generation)) {
      struct swat3_vec3 source=ear;
      int actor=dialog_actor(a->radio[0].cue,sim,&source);
      a->radio_voice = swat3_sa_trigger_voice(&a->mixer, next_radio,
                                              actor?SWAT3_SA_SHOUT:SWAT3_SA_RADIO,
                                              source, ear, yaw);
      if (a->radio_voice >= 0) {
        a->radio_generation = a->mixer.voices[a->radio_voice].generation;
        a->dialog_stats.started++;
        if (actor) a->dialog_stats.actor_lines++;
        snprintf(a->caption,sizeof a->caption,"%s",a->radio[0].cue->text);
      }
      a->completed=a->radio[0];a->has_completed=1;
      memmove(a->radio, a->radio + 1, (--a->nradio) * sizeof a->radio[0]);
      a->radio_retry=0;
      a->radio_attempts=0;
    }
    if(!owned_voice(a,a->radio_voice,a->radio_generation))a->caption[0]=0;
  }
  unlock(a);
  a->nevents = 0;
}

void swat3_audio_menu(struct swat3_audio *a, int activate)
{
  if (!a) return;
  const struct swat3_pcm *pcm = clip(a, activate ? "Click" : "Rollover");
  struct swat3_vec3 zero = {0};
  lock(a);
  swat3_sa_trigger_voice(&a->mixer, pcm, SWAT3_SA_RADIO, zero, zero, 0.0f);
  unlock(a);
}
