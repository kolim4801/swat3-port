/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sa/audio.h"

#include <SDL2/SDL.h>
#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "core/log.h"

#define CLIP_CAP 64
#define EVENT_CAP 64
#define RADIO_CAP 16

struct audio_event {
  enum swat3_sa_event_kind kind;
  struct swat3_vec3 pos;
  int weapon;
  char message[96];
};

struct swat3_audio {
  struct swat3_vfs *vfs;
  SDL_AudioDeviceID device;
  int subsystem;
  struct swat3_sa_world mixer;
  struct { char name[64]; struct swat3_pcm pcm; } clips[CLIP_CAP];
  size_t nclips;
  char *dialog;
  struct audio_event events[EVENT_CAP];
  size_t nevents;
  const struct swat3_pcm *radio[RADIO_CAP];
  size_t nradio;
  int radio_voice;
  int playing;
  size_t mission;
  uint64_t tick;
};

static void lock(struct swat3_audio *a)
{
  if (a->device) SDL_LockAudioDevice(a->device);
}

static void unlock(struct swat3_audio *a)
{
  if (a->device) SDL_UnlockAudioDevice(a->device);
}

/* Readers return mono S16. Resample once, outside the callback and device lock.
 * Keep each clip at most 16 seconds: this cache is for effects/dialog, not music. */
static const struct swat3_pcm *clip(struct swat3_audio *a, const char *base)
{
  if (!a || !base || !*base) return NULL;
  for (size_t i = 0; i < a->nclips; i++)
    if (!strcmp(a->clips[i].name, base)) return &a->clips[i].pcm;
  if (!a->vfs || a->nclips == CLIP_CAP) return NULL;
  size_t slot = a->nclips++;
  snprintf(a->clips[slot].name, sizeof a->clips[slot].name, "%s", base);
  struct swat3_pcm src = {0};
  uint8_t *buf = NULL;
  size_t len = 0;
  char name[80];
  snprintf(name, sizeof name, "%s.cmp", base);
  int rc = -1;
  if (swat3_vfs_slurp_basename(a->vfs, name, &buf, &len) == 0) {
    rc = swat3_fmt_load_cmp(buf, len, &src);
    free(buf);
  }
  if (rc != 0) {
    snprintf(name, sizeof name, "%s.wav", base);
    if (swat3_vfs_slurp_basename(a->vfs, name, &buf, &len) == 0) {
      rc = swat3_fmt_load_wav(buf, len, &src);
      free(buf);
    }
  }
  if (rc != 0 || !src.sample_rate || !src.nsamples) {
    swat3_fmt_free_pcm(&src);
    return NULL;
  }
  uint64_t count = (uint64_t)src.nsamples * SWAT3_AUDIO_RATE / src.sample_rate;
  if (!count || count > SWAT3_AUDIO_RATE * 16u) {
    swat3_fmt_free_pcm(&src);
    return NULL;
  }
  struct swat3_pcm *dst = &a->clips[slot].pcm;
  dst->samples = malloc((size_t)count * sizeof *dst->samples);
  if (dst->samples) {
    dst->sample_rate = SWAT3_AUDIO_RATE;
    dst->nsamples = (size_t)count;
    for (size_t i = 0; i < dst->nsamples; i++) {
      uint64_t phase = (uint64_t)i * src.sample_rate;
      size_t at = (size_t)(phase / SWAT3_AUDIO_RATE);
      size_t next = at + 1 < src.nsamples ? at + 1 : at;
      int64_t frac = (int64_t)(phase % SWAT3_AUDIO_RATE);
      dst->samples[i] = (int16_t)((src.samples[at] * (SWAT3_AUDIO_RATE - frac) +
                                  src.samples[next] * frac) / SWAT3_AUDIO_RATE);
    }
  }
  swat3_fmt_free_pcm(&src);
  return dst->samples ? dst : NULL;
}

/* Global dialog.dat: actor/mode header, event, speaker, then XXXXXXXX.NNN
 * waveform token. Only select identifiers; no original text/code is bundled. */
static const struct swat3_pcm *dialog(struct swat3_audio *a, const char *actor,
                                     const char *event, int stealth)
{
  if (!a->dialog) return NULL;
  int header = 0, matched = 0;
  for (const char *p = a->dialog; *p;) {
    const char *end = strchr(p, '\n');
    size_t len = end ? (size_t)(end - p) : strlen(p);
    char line[256], one[64] = "", two[64] = "";
    size_t n = len < sizeof line - 1 ? len : sizeof line - 1;
    memcpy(line, p, n); line[n] = 0;
    (void)sscanf(line, "%63s %63s", one, two);
    if (line[0] && !isspace((unsigned char)line[0])) {
      header = !strcmp(one, actor) &&
          (!strcmp(two, "ALL") || !strcmp(two, stealth ? "STEALTH" : "DYNAMIC") ||
           !strcmp(two, "ARMED"));
      matched = 0;
    } else if (header && !strcmp(one, event)) {
      matched = 1;
    } else if (matched && strlen(one) == 12 && one[8] == '.') {
      char base[16];
      memcpy(base, one, 8); memcpy(base + 8, one + 9, 4);
      return clip(a, base);
    }
    p = end ? end + 1 : p + len;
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
  if (vfs && swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/dialog.dat", &buf, &len) == 0)
    a->dialog = (char *)buf;
  return a;
}

void swat3_audio_mix(struct swat3_audio *a, int16_t *lr, size_t frames)
{
  if (!lr) return;
  memset(lr, 0, frames * 2 * sizeof *lr);
  if (a) swat3_sa_mix_stereo(&a->mixer, lr, frames);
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
  SDL_PauseAudioDevice(a->device, 0);
  swat3_log(SWAT3_LOG_INFO, "audio", "%s: %d Hz stereo, 16 SA voices",
            SDL_GetCurrentAudioDriver(), SWAT3_AUDIO_RATE);
  return 0;
fail:
  swat3_log(SWAT3_LOG_WARN, "audio", "playback unavailable: %s", SDL_GetError());
  return -1;
}

void swat3_audio_destroy(struct swat3_audio *a)
{
  if (!a) return;
  /* Join callback before freeing any voice or PCM storage. */
  if (a->device) SDL_CloseAudioDevice(a->device);
  if (a->subsystem) SDL_QuitSubSystem(SDL_INIT_AUDIO);
  for (size_t i = 0; i < a->nclips; i++) swat3_fmt_free_pcm(&a->clips[i].pcm);
  free(a->dialog);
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
  case SWAT3_SA_GUNSHOT_UNSUPPRESSED: {
    static const char *const shots[] = {"Gunshot_AR15", "Gunshot_MP5",
      "Gunshot_MP5_SUP", "Gunshot_BenelliM1", "Gunshot_Colt45", "Gunshot_Flashbang"};
    return clip(a, shots[e->weapon >= 0 && e->weapon < SWAT3_WPN_COUNT ? e->weapon : 0]);
  }
  case SWAT3_SA_GUNSHOT_SUPPRESSED: return clip(a, "Gunshot_MP5_SUP");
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
    return key ? dialog(a, actor, key, stealth) : NULL;
  }
  }
  return NULL;
}

void swat3_audio_update(struct swat3_audio *a, const struct swat3_sim *sim,
                       int playing, int local_slot)
{
  if (!a || !sim) return;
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
  const struct swat3_pcm *ready[EVENT_CAP];
  for (size_t i = 0; i < a->nevents; i++)
    ready[i] = playing ? event_clip(a, &a->events[i], sim->roe_mode == SWAT3_ROE_STEALTH) : NULL;
  lock(a);
  if (playing != a->playing || sim->current_mission != a->mission || sim->tick < a->tick) {
    swat3_sa_init(&a->mixer);
    a->nradio = 0;
    a->radio_voice = -1;
  }
  a->playing = playing; a->mission = sim->current_mission; a->tick = sim->tick;
  if (playing) {
    a->mixer.ncells = sim->sa.ncells;
    a->mixer.nportals = sim->sa.nportals;
    memcpy(a->mixer.cells, sim->sa.cells, sizeof a->mixer.cells);
    memcpy(a->mixer.portals, sim->sa.portals, sizeof a->mixer.portals);
    memcpy(a->mixer.door_tracked, sim->sa.door_tracked, sizeof a->mixer.door_tracked);
    memcpy(a->mixer.door_open, sim->sa.door_open, sizeof a->mixer.door_open);
    for (size_t i = 0; i < a->nevents; i++) {
      if (a->events[i].kind == SWAT3_SA_RADIO) {
        if (ready[i] && a->nradio < RADIO_CAP) a->radio[a->nradio++] = ready[i];
      } else {
        swat3_sa_trigger_voice(&a->mixer, ready[i], a->events[i].kind,
                                a->events[i].pos, ear, yaw);
      }
    }
    if (a->nradio && (a->radio_voice < 0 || !a->mixer.voices[a->radio_voice].active)) {
      a->radio_voice = swat3_sa_trigger_voice(&a->mixer, a->radio[0], SWAT3_SA_RADIO,
                                              ear, ear, yaw);
      memmove(a->radio, a->radio + 1, (--a->nradio) * sizeof a->radio[0]);
    }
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
