/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sa/audio.h"
#include "core/scene_effects.h"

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
#include "core/replay.h"
#include "fmt/swat4_ini.h"
#include "fmt/ue2pkg.h"
#include "net/net.h"
#include "net/voip.h"
#include "sa/dialog.h"
#include "sa/music.h"
#include "sim/char_anim.h"
#include "sim/items.h"

#define CLIP_CAP 128
#define EVENT_CAP 64
#define RADIO_CAP 64
#define AMBIENT_CAP 64
#define NEGATIVE_CAP 128
#define MUSIC_ROUTE_CAP (2*(SWAT3_SA_MAX_CELLS+1))
#define CACHE_SAMPLES (8u * 1024u * 1024u)
#define PREWARM_SAMPLES (2u * 1024u * 1024u)
#define PREWARM_CLIPS (CLIP_CAP * 3u / 4u)
#define PREWARM_ATTEMPTS 384u

enum clip_result { CLIP_OK, CLIP_INVALID, CLIP_RETRY };

struct ambient_source {
  const struct swat3_pcm *pcm;
  struct swat3_vec3 pos;
  float volume, min_range, max_range;
  int loop, voice, started;
  int cell_slot; /* -1 for positional and global emitters. */
  uint64_t silenced_by;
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
  int once, is_switch, switch_on;
};

struct dialog_entry {
  struct swat3_dialog_cue *cue;
  struct swat3_dialog *table;
  size_t index;
  unsigned depth;
  uint8_t priority;
  struct swat3_vec3 origin;
};

#define VOICE_QUEUE_SAMPLES (4u * SWAT3_VOIP_FRAME_SAMPLES)

struct voice_stream {
  int16_t pcm[VOICE_QUEUE_SAMPLES];
  size_t read, count;
  unsigned phase;
};

struct voice_audio {
  SDL_AudioDeviceID capture;
  int capture_tried, transmitting;
  struct voice_stream speakers[SWAT3_NET_MAX_PLAYERS];
};

struct swat3_audio {
  struct swat3_vfs *vfs;
  SDL_AudioDeviceID device;
  struct voice_audio *voice;
  struct swat3_audio_callback_stats callback_stats;
  uint64_t last_callback_start;
  int subsystem;
  int paused;
  int virtual_clock; /* Failed device open; offline mixing otherwise stays manual. */
  float sfx_gain, music_gain, dialog_gain;
  struct swat3_sa_world mixer;
  struct swat3_music music;
  struct swat3_music loading_music;
  int loading;
  SDL_Thread *loading_thread;
  SDL_atomic_t stop_loading;
  struct music_route {
    char name[64],wave[64];
    float volume,fade_in,fade_out;
    int loop;
  } music_routes[MUSIC_ROUTE_CAP];
  size_t nmusic_routes;
  char cell_music[SWAT3_SA_MAX_CELLS][2][64],default_music[2][64];
  char failed_music[64];
  struct swat3_dat_table global_sounds;
  struct swat3_dat_table sound_tables[SWAT3_SOUND_TABLE_COUNT];
  int has_sound_tables;
  int next_sound_variant;
  unsigned next_dialog_variant;
  uint64_t combat_music_until;
  int radio_actor_npc;
  struct { char name[64]; struct swat3_pcm pcm; int pinned, warmed; } clips[CLIP_CAP];
  size_t nclips;
  size_t cached_samples;
  unsigned prewarm_attempts;
  int prewarming, prewarm_ready;
  size_t prewarm_mission;
  uint64_t prewarm_generation;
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
  struct swat3_dialog dialog, shared_dialog, mission_dialog;
  struct dialog_trigger *triggers;
  size_t ntriggers;
  struct swat3_scene_sprite_state *sprite_states;
  uint32_t nsprite_states;
  uint64_t scene_signature;
  int scene_signature_ready;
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
  uint64_t scene_generation;
  uint64_t tick;
  struct ambient_source ambient[SWAT3_SA_MAX_CELLS + AMBIENT_CAP];
  size_t nambient, nroom_ambient;
  char s4_root[512];
  struct {
    char name[64];
    char target[128];
    char speaker[32];
    char caption[384];
    uint8_t is_uax;
  } *s4_specs;
  size_t ns4_specs, cap_s4_specs;
  struct {
    char name[64];
    uint32_t first_cue;
    uint16_t count;
  } *s4_convs;
  size_t ns4_convs, cap_s4_convs;
  struct swat3_dialog s4_dialog;
  struct swat3_dialog_cue s4_single_cues[RADIO_CAP];
  uint8_t s4_single_next;
  struct {
    char pkg[64];
    struct swat4_ue2_pkg uax;
    uint64_t use;
    int valid;
  } s4_uax[8];
  uint64_t s4_uax_seq;
  uint64_t npc_voice_cd[SWAT3_MAX_NPCS];
  int16_t *movie_ring;
  size_t movie_ring_cap;
  size_t movie_ring_r;
  size_t movie_ring_count;
  struct {
    uint64_t trigger_tick;
    struct swat3_vec3 pos;
    uint8_t is_shotgun;
  } pending_shells[EVENT_CAP];
  size_t npending_shells;
  int shell_swat4;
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

static size_t eviction_slot(struct swat3_audio *a)
{
  size_t warmed = a->nclips;
  for (size_t i = 0; i < a->nclips; i++) {
    if (!a->clips[i].pcm.samples || !evictable(a, i)) continue;
    if (!a->clips[i].warmed) return i;
    if (warmed == a->nclips) warmed = i;
  }
  return warmed;
}

static int s4_ieq(const char *a, const char *b)
{
  if (!a || !b) return 0;
  return SDL_strcasecmp(a, b) == 0;
}

static uint32_t s4_hash_ci(const char *s)
{
  uint32_t h = 2166136261u;
  for (; s && *s; s++) {
    unsigned char c = (unsigned char)*s;
    if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
    h = (h ^ c) * 16777619u;
  }
  return h;
}

static void s4_copy_str(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0) return;
  if (!src) { dst[0] = '\0'; return; }
  size_t n = strlen(src);
  if (n >= cap) n = cap - 1u;
  if (n > 0u) memcpy(dst, src, n);
  dst[n] = '\0';
}

static void s4_strip_tags(const char *src, char *dst, size_t cap)
{
  if (!dst || cap == 0) return;
  dst[0] = '\0';
  if (!src || !*src) return;
  size_t len = strlen(src);
  while (len >= 2u && src[0] == '"' && src[len - 1u] == '"') {
    src++;
    len -= 2u;
  }
  size_t o = 0;
  for (size_t i = 0; i < len && o + 1u < cap; i++) {
    if (src[i] == '[') {
      const char *cl = memchr(src + i, ']', len - i);
      if (cl && (src[i + 1] == 'c' || src[i + 1] == 'C' ||
                 src[i + 1] == 'b' || src[i + 1] == 'B' ||
                 src[i + 1] == '\\' || src[i + 1] == '/')) {
        i = (size_t)(cl - src);
        continue;
      }
    }
    char ch = (src[i] == '\r' || src[i] == '\n') ? ' ' : src[i];
    if (ch == ' ' && (o == 0 || dst[o - 1] == ' '))
      continue;
    dst[o++] = ch;
  }
  while (o > 0 && dst[o - 1] == ' ') o--;
  dst[o] = '\0';
}

static uint32_t s4_ht_find(const struct swat3_audio *a, const uint32_t *ht,
                           size_t hmask, const char *name)
{
  uint32_t idx = s4_hash_ci(name) & (uint32_t)hmask;
  while (ht[idx]) {
    uint32_t si = ht[idx] - 1u;
    if (s4_ieq(a->s4_specs[si].name, name))
      return ht[idx];
    idx = (idx + 1u) & (uint32_t)hmask;
  }
  return 0u;
}

static uint32_t s4_upsert_spec(struct swat3_audio *a, uint32_t *ht,
                               size_t hmask, const char *name)
{
  if (!name || !*name) return UINT32_MAX;
  uint32_t idx = s4_hash_ci(name) & (uint32_t)hmask;
  while (ht[idx]) {
    uint32_t si = ht[idx] - 1u;
    if (s4_ieq(a->s4_specs[si].name, name))
      return si;
    idx = (idx + 1u) & (uint32_t)hmask;
  }
  if (a->ns4_specs >= (hmask / 2u))
    return UINT32_MAX;
  if (a->ns4_specs == a->cap_s4_specs) {
    size_t nc = a->cap_s4_specs ? a->cap_s4_specs * 2u : 256u;
    void *grown = realloc(a->s4_specs, nc * sizeof *a->s4_specs);
    if (!grown) return UINT32_MAX;
    a->s4_specs = grown;
    a->cap_s4_specs = nc;
  }
  uint32_t si = (uint32_t)a->ns4_specs++;
  memset(&a->s4_specs[si], 0, sizeof a->s4_specs[si]);
  s4_copy_str(a->s4_specs[si].name, sizeof a->s4_specs[si].name, name);
  ht[idx] = si + 1u;
  return si;
}

static int s4_extract_KV_field(const char *line, const char *key, char *out, size_t cap)
{
  if (!line || !key || !out || cap == 0) return -1;
  size_t kl = strlen(key);
  for (const char *p = line; *p; p++) {
    if ((p == line || p[-1] == '(' || p[-1] == ',' || p[-1] == ' ') &&
        SDL_strncasecmp(p, key, kl) == 0 && p[kl] == '=') {
      const char *v = p + kl + 1u;
      if (*v == '"') {
        v++;
        const char *q = strchr(v, '"');
        size_t n = q ? (size_t)(q - v) : strlen(v);
        if (n >= cap) n = cap - 1u;
        memcpy(out, v, n);
        out[n] = '\0';
        return 0;
      }
      size_t n = 0;
      while (v[n] && v[n] != ',' && v[n] != ')' && v[n] != '\r' && v[n] != '\n')
        n++;
      while (n > 0 && v[n - 1] == ' ') n--;
      if (n >= cap) n = cap - 1u;
      memcpy(out, v, n);
      out[n] = '\0';
      return 0;
    }
  }
  return -1;
}

static int s4_slurp_rel_file(const char *root, const char *rel,
                             uint8_t **out_buf, size_t *out_len)
{
  char full[1024];
  if (swat4_resolve_path(root, rel, full, sizeof full) != 0)
    return -1;
  FILE *f = fopen(full, "rb");
  if (!f)
    return -1;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
  long sz = ftell(f);
  if (sz <= 0 || sz > 16L * 1024L * 1024L || fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    return -1;
  }
  uint8_t *buf = malloc((size_t)sz);
  if (!buf) { fclose(f); return -1; }
  size_t nr = fread(buf, 1, (size_t)sz, f);
  fclose(f);
  if (nr != (size_t)sz) { free(buf); return -1; }
  *out_buf = buf;
  *out_len = (size_t)sz;
  return 0;
}

static void s4_clear_uax_cache(struct swat3_audio *a)
{
  if (!a) return;
  for (size_t i = 0; i < sizeof a->s4_uax / sizeof a->s4_uax[0]; i++) {
    if (a->s4_uax[i].valid) {
      swat4_ue2_close(&a->s4_uax[i].uax);
      a->s4_uax[i].valid = 0;
      a->s4_uax[i].pkg[0] = '\0';
    }
  }
}

static const struct swat4_ue2_pkg *s4_get_uax_cached(struct swat3_audio *a, const char *pkg)
{
  if (!a || !a->s4_root[0] || !pkg || !*pkg)
    return NULL;
  size_t nslots = sizeof a->s4_uax / sizeof a->s4_uax[0];
  size_t lru = 0;
  for (size_t i = 0; i < nslots; i++) {
    if (a->s4_uax[i].valid && s4_ieq(a->s4_uax[i].pkg, pkg)) {
      a->s4_uax[i].use = ++a->s4_uax_seq;
      return &a->s4_uax[i].uax;
    }
    if (!a->s4_uax[i].valid) {
      lru = i;
      break;
    }
    if (a->s4_uax[i].use < a->s4_uax[lru].use)
      lru = i;
  }
  if (a->s4_uax[lru].valid) {
    swat4_ue2_close(&a->s4_uax[lru].uax);
    a->s4_uax[lru].valid = 0;
    a->s4_uax[lru].pkg[0] = '\0';
  }
  if (swat4_ue2_open_named(a->s4_root, pkg, ".uax", &a->s4_uax[lru].uax) != 0)
    return NULL;
  s4_copy_str(a->s4_uax[lru].pkg, sizeof a->s4_uax[lru].pkg, pkg);
  a->s4_uax[lru].use = ++a->s4_uax_seq;
  a->s4_uax[lru].valid = 1;
  return &a->s4_uax[lru].uax;
}

static int read_swat4_pcm(struct swat3_audio *a, const char *base, struct swat3_pcm *out)
{
  if (!a || !a->s4_root[0] || !base || !*base || !out)
    return -1;
  char target[128] = "";
  uint8_t is_uax = 0;
  int from_spec = 0;
  if (strncmp(base, "@S4:", 4) == 0) {
    char *end = NULL;
    unsigned long idx = strtoul(base + 4, &end, 10);
    if (end == base + 4 || *end || idx >= a->ns4_specs)
      return -1;
    s4_copy_str(target, sizeof target, a->s4_specs[idx].target);
    is_uax = a->s4_specs[idx].is_uax;
    from_spec = 1;
  } else {
    for (size_t i = 0; i < a->ns4_specs; i++) {
      if (s4_ieq(a->s4_specs[i].name, base)) {
        s4_copy_str(target, sizeof target, a->s4_specs[i].target);
        is_uax = a->s4_specs[i].is_uax;
        from_spec = 1;
        break;
      }
    }
    if (!target[0]) {
      size_t bl = strlen(base);
      int has_ogg = bl > 4u && s4_ieq(base + bl - 4u, ".ogg");
      int has_sep = strpbrk(base, "/\\") != NULL;
      int has_dot = strchr(base, '.') != NULL;
      if (!has_ogg && !has_sep && !has_dot)
        return -1;
      s4_copy_str(target, sizeof target, base);
      is_uax = !has_ogg && has_dot;
    }
  }
  if (!target[0])
    return -1;
  (void)from_spec;

  if (is_uax) {
    const char *dot = strchr(target, '.');
    if (!dot || dot == target || !dot[1])
      return -1;
    char pkg[64], obj[64];
    size_t pl = (size_t)(dot - target);
    if (pl >= sizeof pkg) pl = sizeof pkg - 1u;
    memcpy(pkg, target, pl);
    pkg[pl] = '\0';
    s4_copy_str(obj, sizeof obj, dot + 1);
    const struct swat4_ue2_pkg *upkg = s4_get_uax_cached(a, pkg);
    if (!upkg)
      return -1;
    size_t ei = 0;
    int ok = (swat4_ue2_find_export(upkg, obj, "Sound", &ei) == 0 ||
              swat4_ue2_find_export(upkg, obj, NULL, &ei) == 0) &&
             swat4_ue2_load_sound(upkg, ei, out) == 0;
    return ok ? 0 : -1;
  }

  for (size_t k = 0; target[k]; k++)
    if (target[k] == '\\') target[k] = '/';
  static const char *const k_prefixes[] = {
    "ContentExpansion/Sounds/", "Content/Sounds/", "ContentExpansion/", "Content/", ""
  };
  for (size_t p = 0; p < sizeof k_prefixes / sizeof k_prefixes[0]; p++) {
    char rel[320];
    snprintf(rel, sizeof rel, "%s%s", k_prefixes[p], target);
    uint8_t *buf = NULL;
    size_t len = 0;
    if (s4_slurp_rel_file(a->s4_root, rel, &buf, &len) == 0) {
      int rc = swat3_fmt_load_ogg(buf, len, out);
      free(buf);
      if (rc == 0 && out->sample_rate && out->nsamples)
        return 0;
      swat3_fmt_free_pcm(out);
    }
  }
  return -1;
}

int swat3_audio_mount_swat4(struct swat3_audio *a, const char *swat4_root)
{
  if (!a || !swat4_root || !*swat4_root)
    return -1;
  s4_clear_uax_cache(a);
  swat3_dialog_free(&a->s4_dialog);
  s4_clear_uax_cache(a);
  free(a->s4_specs); a->s4_specs = NULL; a->ns4_specs = a->cap_s4_specs = 0;
  free(a->s4_convs); a->s4_convs = NULL; a->ns4_convs = a->cap_s4_convs = 0;
  a->s4_root[0] = '\0';
  a->shell_swat4 = 0;

  enum { S4_HT_CAP = 32768u, S4_MAX_SPK = 128u };
  uint32_t *ht = calloc(S4_HT_CAP, sizeof *ht);
  struct { char id[24]; char label[64]; } *spk = calloc(S4_MAX_SPK, sizeof *spk);
  size_t nspk = 0;
  if (!ht || !spk) { free(ht); free(spk); return -1; }

  /* 1. Speakers.ini (base + expansion) */
  static const char *const k_spk_files[] = {
    "Content/System/Speakers.ini", "ContentExpansion/System/Speakers.ini"
  };
  for (size_t fi = 0; fi < 2u; fi++) {
    char path[1024];
    struct swat4_ini ini = {0};
    if (swat4_resolve_path(swat4_root, k_spk_files[fi], path, sizeof path) != 0 ||
        swat4_ini_load_file(path, &ini) != 0)
      continue;
    const struct swat4_ini_section *sec = swat4_ini_find_section(&ini, "IGSoundEffectsSubsystem.Speakers");
    if (sec) {
      for (size_t k = 0; k < sec->nkvs; k++) {
        if (!s4_ieq(sec->kvs[k].key, "Speaker")) continue;
        char id[24] = "", raw_lbl[96] = "", lbl[64] = "";
        if (s4_extract_KV_field(sec->kvs[k].val, "SpeakerId", id, sizeof id) == 0 && id[0]) {
          (void)s4_extract_KV_field(sec->kvs[k].val, "SpeakerString", raw_lbl, sizeof raw_lbl);
          s4_strip_tags(raw_lbl, lbl, sizeof lbl);
          size_t hit = nspk;
          for (size_t s = 0; s < nspk; s++)
            if (s4_ieq(spk[s].id, id)) { hit = s; break; }
          if (hit == nspk && nspk < S4_MAX_SPK) nspk++;
          if (hit < S4_MAX_SPK) {
            s4_copy_str(spk[hit].id, sizeof spk[hit].id, id);
            s4_copy_str(spk[hit].label, sizeof spk[hit].label, lbl[0] ? lbl : id);
          }
        }
      }
    }
    swat4_ini_free(&ini);
  }

  /* 2. SoundEffects.ini + SoundEffectsConfig.int */
  static const char *const k_sfx_files[] = {
    "Content/System/SoundEffects.ini",
    "ContentExpansion/System/SoundEffects.ini",
    "Content/System/SoundEffectsConfig.int",
    "ContentExpansion/System/SoundEffectsConfig.int"
  };
  for (size_t fi = 0; fi < 4u; fi++) {
    char path[1024];
    struct swat4_ini ini = {0};
    if (swat4_resolve_path(swat4_root, k_sfx_files[fi], path, sizeof path) != 0 ||
        swat4_ini_load_file(path, &ini) != 0)
      continue;
    for (size_t si = 0; si < ini.nsections; si++) {
      const struct swat4_ini_section *sec = &ini.sections[si];
      if (!sec->name || !sec->name[0] || strchr(sec->name, '.') != NULL)
        continue;
      const char *stm = swat4_ini_get(sec, "Streams");
      const char *flg = swat4_ini_get(sec, "FlaggedSounds");
      if (!flg) flg = swat4_ini_get(sec, "Sounds");
      if (!flg) flg = swat4_ini_get(sec, "Sound");
      const char *cap_s = swat4_ini_get(sec, "Caption");
      const char *spk_s = swat4_ini_get(sec, "Speaker");
      if (!stm && !flg && !cap_s && !spk_s)
        continue;
      uint32_t sp = s4_upsert_spec(a, ht, S4_HT_CAP - 1u, sec->name);
      if (sp == UINT32_MAX) continue;
      if (stm && *stm) {
        s4_copy_str(a->s4_specs[sp].target, sizeof a->s4_specs[sp].target, stm);
        a->s4_specs[sp].is_uax = 0u;
      } else if (flg && *flg) {
        char ecls[32] = "", epkg[64] = "", eobj[64] = "";
        if (swat4_parse_objref(flg, ecls, sizeof ecls, epkg, sizeof epkg, eobj, sizeof eobj) == 0 &&
            epkg[0] && eobj[0]) {
          snprintf(a->s4_specs[sp].target, sizeof a->s4_specs[sp].target, "%s.%s", epkg, eobj);
          a->s4_specs[sp].is_uax = 1u;
        }
      }
      if (spk_s && *spk_s)
        s4_copy_str(a->s4_specs[sp].speaker, sizeof a->s4_specs[sp].speaker, spk_s);
      if (cap_s && *cap_s)
        s4_strip_tags(cap_s, a->s4_specs[sp].caption, sizeof a->s4_specs[sp].caption);
    }
    swat4_ini_free(&ini);
  }

  /* 3. Conversations.ini (base + expansion) -> s4_convs + s4_dialog.cues */
  size_t cue_cap = 0;
  static const char *const k_conv_files[] = {
    "Content/System/Conversations.ini",
    "ContentExpansion/System/Conversations.ini"
  };
  for (size_t fi = 0; fi < 2u; fi++) {
    char path[1024];
    struct swat4_ini ini = {0};
    if (swat4_resolve_path(swat4_root, k_conv_files[fi], path, sizeof path) != 0 ||
        swat4_ini_load_file(path, &ini) != 0)
      continue;
    for (size_t si = 0; si < ini.nsections; si++) {
      const struct swat4_ini_section *sec = &ini.sections[si];
      if (!sec->name || s4_ieq(sec->name, "SwatGame.ConversationManager"))
        continue;
      size_t first = a->s4_dialog.count;
      uint16_t cnt = 0;
      for (size_t k = 0; k < sec->nkvs; k++) {
        if (!s4_ieq(sec->kvs[k].key, "Line")) continue;
        char lspk[32] = "", lspeech[64] = "";
        (void)s4_extract_KV_field(sec->kvs[k].val, "Speaker", lspk, sizeof lspk);
        (void)s4_extract_KV_field(sec->kvs[k].val, "Speech", lspeech, sizeof lspeech);
        if (!lspeech[0] || s4_ieq(lspeech, "None"))
          continue;
        if (a->s4_dialog.count == cue_cap) {
          size_t nc = cue_cap ? cue_cap * 2u : 128u;
          void *grown = realloc(a->s4_dialog.cues, nc * sizeof *a->s4_dialog.cues);
          if (!grown) break;
          a->s4_dialog.cues = grown;
          cue_cap = nc;
        }
        struct swat3_dialog_cue *c = &a->s4_dialog.cues[a->s4_dialog.count++];
        memset(c, 0, sizeof *c);
        s4_copy_str(c->noun, sizeof c->noun, sec->name);
        s4_copy_str(c->verb, sizeof c->verb, lspeech);
        c->delivery[0] = 'R';
        uint32_t hit = s4_ht_find(a, ht, S4_HT_CAP - 1u, lspeech);
        const char *sp_id = lspk[0] ? lspk : (hit ? a->s4_specs[hit - 1u].speaker : "");
        const char *sp_lbl = sp_id;
        for (size_t s = 0; s < nspk; s++) {
          if (s4_ieq(spk[s].id, sp_id)) { sp_lbl = spk[s].label; break; }
        }
        s4_copy_str(c->speaker, sizeof c->speaker, sp_lbl);
        if (hit && (hit - 1u) < 1000000u)
          snprintf(c->wave, sizeof c->wave, "@S4:%u", (unsigned)(hit - 1u));
        const char *cap_txt = hit ? a->s4_specs[hit - 1u].caption : "";
        if (sp_lbl[0] && cap_txt[0])
          snprintf(c->text, sizeof c->text, "%s: %s", sp_lbl, cap_txt);
        else
          snprintf(c->text, sizeof c->text, "%s", cap_txt[0] ? cap_txt : (sp_lbl[0] ? sp_lbl : lspeech));
        cnt++;
      }
      if (cnt > 0u) {
        size_t hit_c = a->ns4_convs;
        for (size_t c = 0; c < a->ns4_convs; c++) {
          if (s4_ieq(a->s4_convs[c].name, sec->name)) { hit_c = c; break; }
        }
        if (hit_c == a->ns4_convs) {
          if (a->ns4_convs == a->cap_s4_convs) {
            size_t nc = a->cap_s4_convs ? a->cap_s4_convs * 2u : 64u;
            void *grown = realloc(a->s4_convs, nc * sizeof *a->s4_convs);
            if (!grown) break;
            a->s4_convs = grown;
            a->cap_s4_convs = nc;
          }
          a->ns4_convs++;
        }
        s4_copy_str(a->s4_convs[hit_c].name, sizeof a->s4_convs[hit_c].name, sec->name);
        a->s4_convs[hit_c].first_cue = (uint32_t)first;
        a->s4_convs[hit_c].count = cnt;
      }
    }
    swat4_ini_free(&ini);
  }

  free(spk);
  free(ht);
  s4_copy_str(a->s4_root, sizeof a->s4_root, swat4_root);
  a->shell_swat4 = 1;
  return 0;
}

void swat3_audio_set_shell_swat4(struct swat3_audio *a, int is_swat4)
{
  if (a)
    a->shell_swat4 = !!is_swat4;
}

int swat3_audio_swat4_conversation(struct swat3_audio *a, const char *conv_name)
{
  if (!a || !conv_name || !*conv_name || !a->s4_root[0])
    return 0;
  for (size_t i = 0; i < a->ns4_convs; i++) {
    if (!s4_ieq(a->s4_convs[i].name, conv_name))
      continue;
    uint16_t q = 0;
    for (uint16_t k = 0; k < a->s4_convs[i].count && a->nradio < RADIO_CAP; k++) {
      uint32_t ci = a->s4_convs[i].first_cue + k;
      if (ci >= a->s4_dialog.count) break;
      a->radio[a->nradio++] = (struct dialog_entry){
        .cue = &a->s4_dialog.cues[ci],
        .table = &a->s4_dialog,
        .index = ci
      };
      a->dialog_stats.queued++;
      q++;
    }
    return (int)q;
  }
  for (size_t i = 0; i < a->ns4_specs && i < 1000000u; i++) {
    if (!s4_ieq(a->s4_specs[i].name, conv_name))
      continue;
    if (a->nradio >= RADIO_CAP)
      return 0;
    struct swat3_dialog_cue *c = &a->s4_single_cues[a->s4_single_next % RADIO_CAP];
    a->s4_single_next = (uint8_t)((a->s4_single_next + 1u) % RADIO_CAP);
    memset(c, 0, sizeof *c);
    s4_copy_str(c->noun, sizeof c->noun, conv_name);
    c->delivery[0] = 'R';
    snprintf(c->wave, sizeof c->wave, "@S4:%u", (unsigned)i);
    s4_copy_str(c->speaker, sizeof c->speaker, a->s4_specs[i].speaker);
    if (a->s4_specs[i].speaker[0] && a->s4_specs[i].caption[0])
      snprintf(c->text, sizeof c->text, "%s: %s", a->s4_specs[i].speaker, a->s4_specs[i].caption);
    else
      snprintf(c->text, sizeof c->text, "%s",
               a->s4_specs[i].caption[0] ? a->s4_specs[i].caption : a->s4_specs[i].name);
    a->radio[a->nradio++] = (struct dialog_entry){
      .cue = c,
      .table = &a->s4_dialog
    };
    a->dialog_stats.queued++;
    return 1;
  }
  return 0;
}

#define SHARED_AUDIO "shared/presentation/v1/audio/"

enum sound_layer { MISSION_SOUND, SHARED_SOUND, LEGACY_SOUND };

static int read_pcm(struct swat3_audio *a, const char *base, enum sound_layer layer,
                    struct swat3_pcm *out)
{
  for (int wav = 0; wav < 2; wav++) {
    char path[128];
    const char *dir = layer == MISSION_SOUND ? "sound/" :
                      layer == SHARED_SOUND ? SHARED_AUDIO : "";
    int n = snprintf(path, sizeof path, "%s%s.%s", dir, base, wav ? "wav" : "cmp");
    if (n < 0 || (size_t)n >= sizeof path)
      return -1;
    uint8_t *data = NULL;
    size_t len = 0;
    int result;
    if (layer == MISSION_SOUND)
      result = swat3_vfs_slurp_mission(a->vfs, a->map, path, &data, &len);
    else if (layer == SHARED_SOUND)
      result = swat3_vfs_slurp(a->vfs, path, &data, &len);
    else
      result = swat3_vfs_slurp_audio(a->vfs, a->map, path, &data, &len);
    if (result != 0)
      continue;
    result = wav ? swat3_fmt_load_wav(data, len, out)
                 : swat3_fmt_load_cmp(data, len, out);
    free(data);
    if (result == 0 && out->sample_rate && out->nsamples)
      return 0;
    swat3_fmt_free_pcm(out);
  }
  return -1;
}

/* Readers return mono S16. Resample once, outside the callback/device lock.
 * Long loops are allowed within a shared 16 MiB decoded-PCM budget. */
static const struct swat3_pcm *clip(struct swat3_audio *a, const char *base)
{
  if(a)a->clip_result=CLIP_INVALID;
  if (!a || !base || !*base) return NULL;
  for (size_t i = 0; i < a->nclips; i++)
    if (!strcmp(a->clips[i].name, base)) {a->clip_result=CLIP_OK;if(!a->prewarming)a->clips[i].pinned=1;return &a->clips[i].pcm;}
  for(size_t i=0;i<a->nnegative;i++)if(!strcmp(a->negative[i],base)) {
    a->dialog_stats.negative_hits++;return NULL;
  }
  if (!a->vfs && !a->s4_root[0]) return NULL;
  if (a->prewarming) {
    size_t cached_clips = 0;
    for (size_t i = 0; i < a->nclips; i++)
      if (a->clips[i].pcm.samples) cached_clips++;
    if (a->prewarm_attempts >= PREWARM_ATTEMPTS ||
        cached_clips >= PREWARM_CLIPS || a->cached_samples >= PREWARM_SAMPLES)
      return NULL;
  }
  if (a->prewarming) a->prewarm_attempts++;
  a->dialog_stats.clip_load_attempts++;
  struct swat3_pcm src = {0};
  if (a->s4_root[0]) {
    if (read_swat4_pcm(a, base, &src) == 0)
      goto resamp;
    if (!a->vfs)
      goto invalid;
  }
  int layered = a->shared_dialog.count > 0 && !strpbrk(base, "/\\");
  enum sound_layer first = layered ? MISSION_SOUND : LEGACY_SOUND;
  for (enum sound_layer layer = first; layer <= LEGACY_SOUND; layer++)
    if (read_pcm(a, base, layer, &src) == 0)
      break;
  if (!src.samples)
    goto invalid;
resamp:;
  uint64_t count = (uint64_t)src.nsamples * SWAT3_AUDIO_RATE / src.sample_rate;
  if (!count || count > SWAT3_AUDIO_RATE * 120u) {
    swat3_fmt_free_pcm(&src);
    goto invalid;
  }
  if (a->prewarming && count > PREWARM_SAMPLES - a->cached_samples) {
    swat3_fmt_free_pcm(&src);
    a->clip_result = CLIP_RETRY;
    return NULL;
  }
  struct swat3_pcm decoded = src;
  if (src.sample_rate != SWAT3_AUDIO_RATE) {
    decoded = (struct swat3_pcm){SWAT3_AUDIO_RATE, (size_t)count, NULL};
    decoded.samples = malloc((size_t)count * sizeof *decoded.samples);
    if (decoded.samples) {
      if (src.sample_rate > SWAT3_AUDIO_RATE) {
        /* Anti-aliased box average when downsampling 44.1/48 kHz -> 22.05 kHz. */
        for (size_t i = 0; i < decoded.nsamples; i++) {
          size_t s0 = (size_t)(((uint64_t)i * src.sample_rate) / SWAT3_AUDIO_RATE);
          size_t s1 = (size_t)(((uint64_t)(i + 1u) * src.sample_rate) / SWAT3_AUDIO_RATE);
          if (s0 >= src.nsamples) s0 = src.nsamples - 1u;
          if (s1 <= s0) s1 = s0 + 1u;
          if (s1 > src.nsamples) s1 = src.nsamples;
          int64_t sum = 0;
          for (size_t k = s0; k < s1; k++)
            sum += src.samples[k];
          decoded.samples[i] = (int16_t)(sum / (int64_t)(s1 - s0));
        }
      } else {
        for (size_t i = 0; i < decoded.nsamples; i++) {
          uint64_t phase = (uint64_t)i * src.sample_rate;
          size_t at = (size_t)(phase / SWAT3_AUDIO_RATE);
          size_t next = at + 1 < src.nsamples ? at + 1 : at;
          int64_t frac = (int64_t)(phase % SWAT3_AUDIO_RATE);
          decoded.samples[i] = (int16_t)((src.samples[at] * (SWAT3_AUDIO_RATE - frac) +
                                      src.samples[next] * frac) / SWAT3_AUDIO_RATE);
        }
      }
    }
    swat3_fmt_free_pcm(&src);
  }
  a->clip_result=CLIP_RETRY;
  if(!decoded.samples)return NULL;
  lock(a);
  size_t slot=a->nclips;
  for(size_t i=0;i<a->nclips;i++)if(!a->clips[i].pcm.samples){slot=i;break;}
  if(slot==CLIP_CAP) slot=eviction_slot(a);
  if(slot==a->nclips&&a->nclips==CLIP_CAP)goto full;
  if(slot==a->nclips)a->nclips++;
  else evict(a,slot);
  a->clips[slot].pinned=1;
  while(count>CACHE_SAMPLES-a->cached_samples) {
    size_t i=eviction_slot(a);
    if(i==a->nclips){a->clips[slot].pinned=0;goto full;}
    evict(a,i);
  }
  a->clips[slot].pcm=decoded;a->cached_samples+=(size_t)count;
  if(a->prewarming)a->clips[slot].pinned=0;
  a->clips[slot].warmed = a->prewarming;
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

static int music_route_from_row(const struct swat3_dat_row *row, struct music_route *route)
{
  if (strlen(row->cols[0]) >= sizeof route->name || strlen(row->cols[1]) >= sizeof route->wave)
    return 0;
  route->volume = asset_float(row->cols[2], -1) / 100;
  route->loop = asset_int(row->cols[5], 0, 1, 0);
  route->fade_in = row->ncols > 6 ? asset_float(row->cols[6], -1) : 0;
  route->fade_out = row->ncols > 7 ? asset_float(row->cols[7], -1) : 0;
  if (route->volume < 0 || route->volume > 1 || route->fade_in < 0 ||
      route->fade_out < 0 || route->fade_in > 120 || route->fade_out > 120)
    return 0;
  snprintf(route->name, sizeof route->name, "%s", row->cols[0]);
  snprintf(route->wave, sizeof route->wave, "%s", row->cols[1]);
  return 1;
}

static int is_sounds_row(const struct swat3_dat_row *row, int allow_flat_legacy)
{
  return row->ncols >= 6 &&
         ((allow_flat_legacy && !row->block[0]) || !SDL_strcasecmp(row->block, "Sounds"));
}

static void free_audio_sound_tables(struct swat3_audio *a)
{
  if (!a || !a->has_sound_tables)
    return;
  for (int t = 0; t < SWAT3_SOUND_TABLE_COUNT; t++)
    swat3_fmt_free_dat(&a->sound_tables[t]);
  memset(a->sound_tables, 0, sizeof a->sound_tables);
  a->has_sound_tables = 0;
}

static void load_music_routes(struct swat3_audio *a,const struct swat3_sim *sim,
                               const struct swat3_dat_table tables[SWAT3_SOUND_TABLE_COUNT])
{
  a->nmusic_routes=0;a->failed_music[0]=0;
  memset(a->cell_music,0,sizeof a->cell_music);memset(a->default_music,0,sizeof a->default_music);
  int has_worldspawn = 0;
  for(uint32_t i=0;i<sim->scn.nentities;i++) {
    const struct swat3_scn_entity *e=&sim->scn.entities[i];
    const char *cls=swat3_scn_ent_get(e,"classname");if(!cls)continue;
    char (*keys)[64]=NULL;
    if(!SDL_strcasecmp(cls,"worldspawn")){keys=a->default_music;has_worldspawn=1;}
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
  if (has_worldspawn && sim->current_mission < sim->nmissions &&
      sim->missions[sim->current_mission].nentrypoints > 0u) {
    const struct swat3_mission_entry *me = &sim->missions[sim->current_mission];
    const size_t ei = sim->selected_entry < me->nentrypoints ? sim->selected_entry : 0u;
    const struct swat3_entrypoint_def *ep = &me->entrypoints[ei];
    if (!a->default_music[0][0] && ep->stealth_music[0])
      snprintf(a->default_music[0], sizeof a->default_music[0], "%s", ep->stealth_music);
    if (!a->default_music[1][0] && ep->dynamic_music[0])
      snprintf(a->default_music[1], sizeof a->default_music[1], "%s", ep->dynamic_music);
  }
  for(int t=0;t<SWAT3_SOUND_TABLE_COUNT;t++)for(size_t r=0;r<tables[t].nrows;r++) {
    const struct swat3_dat_row *row=&tables[t].rows[r];
    if(!is_sounds_row(row, t == SWAT3_SOUND_TABLE_LEGACY)||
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
    struct music_route route = {0};
    if (!music_route_from_row(row, &route))
      continue;
    a->music_routes[at]=route;if(at==a->nmusic_routes)a->nmusic_routes++;
  }
}

static struct swat3_music_track *load_swat4_ogg_music(struct swat3_audio *a,
                                                      const char *ogg_name,
                                                      float volume, int loop,
                                                      float fade_in, float fade_out)
{
  if (!a || !a->s4_root[0] || !ogg_name || !*ogg_name)
    return NULL;
  char rel[160];
  snprintf(rel, sizeof rel, "StreamingAudio/%.128s", ogg_name);
  struct swat3_pcm pcm = {0};
  if (read_swat4_pcm(a, rel, &pcm) != 0 || !pcm.samples || !pcm.nsamples) {
    swat3_fmt_free_pcm(&pcm);
    return NULL;
  }
  struct swat3_music_track *track = swat3_music_load_pcm(
      pcm.samples, pcm.nsamples, pcm.sample_rate, volume, loop, fade_in, fade_out);
  if (!track)
    swat3_fmt_free_pcm(&pcm);
  return track;
}

static void swat4_map_music_tracks(const char *map, const char **stealth, const char **dyn)
{
  static const struct { const char *map, *stealth, *dyn; } k_map_mus[] = {
    { "SP-Training",        "00-TrainA1.ogg",                 "00-TrainB1.ogg" },
    { "SP-FoodWall",        "01-Food1.ogg",                   "01-FoodDyn1.ogg" },
    { "SP-FairfaxResidence","02-Fairfax1.ogg",                "02-Fairfax1Dyn.ogg" },
    { "SP-ConvenienceStore","03-Conv1.ogg",                   "03-ConvDyn1.ogg" },
    { "SP-ABomb",           "04-Abomb1NeonDynamic.ogg",       "04-Abomb1NeonDynamic.ogg" },
    { "SP-AutoGarage",      "05-Auto1NeonStealth.ogg",        "05-AutoDyn1.ogg" },
    { "SP-RedLibrary",      "06-Red1DelightStealth.ogg",      "06-RedDyn1.ogg" },
    { "SP-Casino",          "07-Casino1.ogg",                 "07-CasinoDyn1.ogg" },
    { "SP-JewelryHeist",    "08-Jewel1.ogg",                  "08-JewelDyn1.ogg" },
    { "SP-Tenement",        "09-Tenement1.ogg",               "09-TenementDyn1.ogg" },
    { "SP-Hospital",        "10-Hosp1.ogg",                   "10-HospDyn1.ogg" },
    { "SP-ArmsDeal",        "11-Arms1OlveraStNightStealth.ogg","11-ArmsDyn1.ogg" },
    { "SP-Hotel",           "12-Hotel1.ogg",                  "12-HotelDyn1.ogg" },
    { "SP-DNA",             "13-Dna1CrosstownStealth.ogg",    "13-DnaDyn1.ogg" },
    { "SP-Arcade",          "ClubAmb.ogg",                    "06-RedDyn1.ogg" },
    { "SP-Backstage",       "07-Casino1.ogg",                 "07-CasinoDyn1.ogg" },
    { "SP-DrugLab",         "13-Dna1CrosstownStealth.ogg",    "13-DnaDyn1.ogg" },
    { "SP-HalfwayHouse",    "09-Tenement1.ogg",               "09-TenementDyn1.ogg" },
    { "SP-Office",          "12-Hotel1.ogg",                  "12-HotelDyn1.ogg" },
    { "SP-Subway",          "05-Auto1NeonStealth.ogg",        "05-AutoDyn1.ogg" },
    { "SP-Warehouse",       "11-Arms1OlveraStNightStealth.ogg","11-ArmsDyn1.ogg" }
  };
  for (size_t i = 0; i < sizeof k_map_mus / sizeof k_map_mus[0]; i++) {
    if (map && !SDL_strcasecmp(map, k_map_mus[i].map)) {
      *stealth = k_map_mus[i].stealth;
      *dyn = k_map_mus[i].dyn;
      return;
    }
  }
  *stealth = "01-Food1.ogg";
  *dyn = "01-FoodDyn1.ogg";
}

static void select_and_pump_music(struct swat3_audio *a, const char *name,
                                  const struct music_route *route,
                                  const char *map_ctx, int raw_fallback)
{
  lock(a);
  swat3_music_collect(&a->music);
  int select = swat3_music_can_select(&a->music, name);
  unlock(a);
  if (select && (!*a->failed_music || strcmp(a->failed_music, name))) {
    struct swat3_music_track *next = NULL;
    if (*name) {
      size_t nl = strlen(name);
      if (a->s4_root[0] && nl > 4u && s4_ieq(name + nl - 4u, ".ogg"))
        next = load_swat4_ogg_music(a, name, 0.50f, 1, 0.4f, 0.4f);
      else if (route)
        next = swat3_music_load(a->vfs, map_ctx, route->wave,
                                route->volume, route->loop, route->fade_in, route->fade_out);
      else if (raw_fallback)
        next = swat3_music_load(a->vfs, map_ctx, name, 0.85f, 1, 0.5f, 0.5f);
    }
    if (!*name || next) {
      lock(a);
      swat3_music_select(&a->music, next, name);
      unlock(a);
      a->failed_music[0] = 0;
    } else {
      snprintf(a->failed_music, sizeof a->failed_music, "%s", name);
    }
  }
  swat3_music_pump(&a->music);
}

static void update_music(struct swat3_audio *a,const struct swat3_sim *sim,struct swat3_vec3 ear)
{
  if(a->virtual_clock)return;
  int mode=sim->roe_mode==SWAT3_ROE_DYNAMIC || a->combat_music_until > sim->tick;
  if ((sim->swat4.flags & SWAT4_SIM_ACTIVE) != 0u && a->s4_root[0]) {
    const char *stealth = NULL, *dyn = NULL;
    swat4_map_music_tracks(a->map, &stealth, &dyn);
    const char *track_name = mode ? dyn : stealth;
    if (track_name && *track_name) {
      select_and_pump_music(a, track_name, NULL, a->map, 0);
      return;
    }
  }
  int cell=swat3_sa_perception_cell_at(&sim->sa,ear);
  const char *name=cell>=0?a->cell_music[cell][mode]:"";
  if(!*name)name=a->default_music[mode];
  if(!SDL_strcasecmp(name,"none")||!strcmp(name,"0"))name="";
  const struct music_route *route=NULL;
  for(size_t i=0;i<a->nmusic_routes;i++)if(!SDL_strcasecmp(a->music_routes[i].name,name)) {
    route=&a->music_routes[i];break;
  }
  select_and_pump_music(a, name, route, a->map, 0);
}

static const struct swat3_dat_row *find_sound_row(const struct swat3_dat_table tables[SWAT3_SOUND_TABLE_COUNT],
                                                  const char *name, int allow_flat_legacy)
{
  if (!name || !*name) return NULL;
  for (int t = SWAT3_SOUND_TABLE_COUNT - 1; t >= 0; t--) {
    for (size_t r = tables[t].nrows; r > 0; r--) {
      const struct swat3_dat_row *row = &tables[t].rows[r - 1];
      if (is_sounds_row(row, allow_flat_legacy && t == SWAT3_SOUND_TABLE_LEGACY) &&
          !SDL_strcasecmp(row->cols[0], name))
        return row;
    }
  }
  return NULL;
}

void swat3_audio_shell_music(struct swat3_audio *a, const char *cue)
{
  if (!a || a->virtual_clock || a->playing || a->loading)
    return;
  const char *name = cue ? cue : "";
  if (!SDL_strcasecmp(name, "none") || !strcmp(name, "0"))
    name = "";
  if (a->s4_root[0] && a->shell_swat4 && *name) {
    const char *s4_ogg = "Metagame_Music1.ogg";
    if (!SDL_strcasecmp(name, "MedalMusic"))
      s4_ogg = "Metagame_MusicCredits1.ogg";
    else if (!SDL_strcasecmp(name, "BriefingNight"))
      s4_ogg = "Metagame_MusicSniper1.ogg";
    select_and_pump_music(a, s4_ogg, NULL, "Music", 0);
    if (!a->failed_music[0])
      return;
  }
  struct music_route route = {0};
  const struct music_route *rptr = NULL;
  if (*name) {
    for (size_t r = a->global_sounds.nrows; r > 0; r--) {
      const struct swat3_dat_row *row = &a->global_sounds.rows[r - 1];
      if (is_sounds_row(row, 1) && !SDL_strcasecmp(row->cols[0], name) &&
          music_route_from_row(row, &route)) {
        rptr = &route;
        break;
      }
    }
  }
  select_and_pump_music(a, name, rptr, "Music", 1);
}

static int pump_loading(void *opaque)
{
  struct swat3_audio *a = opaque;
  while (!SDL_AtomicGet(&a->stop_loading)) {
    swat3_music_pump(&a->loading_music);
    SDL_Delay(8);
  }
  return 0;
}

void swat3_audio_end_loading(struct swat3_audio *a)
{
  if (!a || !a->loading)
    return;
  if (a->loading_thread) {
    SDL_AtomicSet(&a->stop_loading, 1);
    SDL_WaitThread(a->loading_thread, NULL);
    a->loading_thread = NULL;
  }
  lock(a);
  a->loading = 0;
  swat3_music_reset(&a->loading_music);
  unlock(a);
}

int swat3_audio_begin_loading(struct swat3_audio *a, const char *map, const char *cue)
{
  if (!a)
    return 0;
  swat3_audio_end_loading(a);

  struct swat3_music_track *track = NULL;
  if (!a->virtual_clock && a->vfs && map && *map && cue && *cue &&
      SDL_strcasecmp(cue, "none") && strcmp(cue, "0")) {
    struct swat3_dat_table tables[SWAT3_SOUND_TABLE_COUNT] = {{0}};
    swat3_sim_read_sound_tables(a->vfs, map, tables);
    const struct swat3_dat_row *row = find_sound_row(tables, cue, 1);
    struct music_route route = {0};
    if (row && music_route_from_row(row, &route))
      track = swat3_music_load(a->vfs, map, route.wave, route.volume,
                               route.loop, route.fade_in, route.fade_out);
    else if (!row)
      track = swat3_music_load(a->vfs, map, cue, 1, 0, 0, 0);
    for (int i = 0; i < SWAT3_SOUND_TABLE_COUNT; i++)
      swat3_fmt_free_dat(&tables[i]);
  }

  lock(a);
  a->loading = 1;
  if (track)
    swat3_music_select(&a->loading_music, track, cue);
  unlock(a);
  if (track && a->device) {
    SDL_AtomicSet(&a->stop_loading, 0);
    a->loading_thread = SDL_CreateThread(pump_loading, "swat3-loading-audio", a);
    if (!a->loading_thread)
      swat3_log(SWAT3_LOG_WARN, "audio", "could not start loading cue producer");
  }
  if (track)
    swat3_log(SWAT3_LOG_INFO, "audio", "loading cue %s", cue);
  return track != NULL;
}

static int read_ambient_settings(struct ambient_source *b, const struct swat3_dat_row *row)
{
  b->volume = strtof(row->cols[2], NULL) / 100.f;
  b->min_range = strtof(row->cols[3], NULL);
  b->max_range = strtof(row->cols[4], NULL);
  b->loop = asset_int(row->cols[5], 0, 1, 0);
  b->voice = -1;
  return isfinite(b->volume) && isfinite(b->min_range) && isfinite(b->max_range) &&
         b->volume >= 0 && b->volume <= 1 && b->min_range >= 0 && b->max_range >= b->min_range;
}

static void load_ambient(struct swat3_audio *a, const struct swat3_sim *sim)
{
  a->nambient = 0;
  a->nroom_ambient = 0;
  a->nmusic_routes=0;a->failed_music[0]=0;
  memset(a->cell_music,0,sizeof a->cell_music);memset(a->default_music,0,sizeof a->default_music);
  free_audio_sound_tables(a);
  if ((sim->swat4.flags & SWAT4_SIM_ACTIVE) != 0u && a->s4_root[0]) {
    const struct swat3_pcm *room = clip(a, "SW_ambients.RoomTone4S");
    if (room) {
      a->ambient[a->nambient++] = (struct ambient_source){
        .pcm = room,
        .volume = 0.14f,
        .loop = 1,
        .voice = -1,
        .cell_slot = -1
      };
    }
    return;
  }
  if (!a->vfs || sim->loaded != 1 || sim->current_mission >= sim->nmissions) return;
  struct swat3_dat_table tables[SWAT3_SOUND_TABLE_COUNT] = {{0}};
  swat3_sim_read_sound_tables(a->vfs, sim->missions[sim->current_mission].map_name, tables);
  load_music_routes(a,sim,tables);
  for (int cell = 0; cell < sim->sa.ncells; cell++) {
    const struct swat3_sa_cell *room = &sim->sa.cells[cell];
    if (room->has_reverb_preset) continue;
    const struct swat3_dat_row *row = find_sound_row(tables, room->sound_environment, 1);
    struct ambient_source b = {.cell_slot = cell};
    if (!row || !read_ambient_settings(&b, row) || b.volume == 0.0f) continue;
    b.min_range = b.max_range = 0.0f;
    b.pcm = clip(a, row->cols[1]);
    if (b.pcm) a->ambient[a->nambient++] = b;
  }
  a->nroom_ambient = a->nambient;
  const size_t limit = a->nroom_ambient + AMBIENT_CAP;
  for (uint32_t e = 0; e < sim->scn.nentities && a->nambient < limit; e++) {
    const struct swat3_scn_entity *ent = &sim->scn.entities[e];
    const char *cls = swat3_scn_ent_get(ent, "classname");
    const char *flags = swat3_scn_ent_get(ent, "spawnflags");
    const char *name = swat3_scn_ent_get(ent, "SoundName");
    const char *origin = swat3_scn_ent_get(ent, "origin");
    if (!cls || SDL_strcasecmp(cls, "soundent") || !(asset_int(flags,0,INT_MAX,0) & 1) || !name || !origin) continue;
    const struct swat3_dat_row *row = find_sound_row(tables, name, 1);
    struct ambient_source b = {.cell_slot = -1};
    if (!row || !read_ambient_settings(&b, row)) continue;
    if (sscanf(origin, "%f %f %f", &b.pos.x, &b.pos.y, &b.pos.z) != 3 ||
        !isfinite(b.pos.x) || !isfinite(b.pos.y) || !isfinite(b.pos.z)) continue;
    const char *cell = swat3_scn_ent_get(ent, "SilencedWithCell");
    if (cell && *cell) {
      for (int k = 0; k < sim->sa.ncells; k++) {
        if (SDL_strcasecmp(cell, sim->sa.cells[k].name)) continue;
        b.silenced_by = sim->sa.cells[k].noise_disabled_by;
        break;
      }
    }
    b.pcm = clip(a, row->cols[1]);
    if (b.pcm) a->ambient[a->nambient++] = b;
  }
  memcpy(a->sound_tables, tables, sizeof a->sound_tables);
  a->has_sound_tables = 1;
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

static void update_ambient(struct swat3_audio *a, const struct swat3_sa_world *acoustics,
                           struct swat3_vec3 ear, float yaw)
{
  const int listener_cell = a->nroom_ambient ? swat3_sa_perception_cell_at(acoustics, ear) : -1;
  unsigned active = 0;
  for (size_t i = 0; i < a->nambient; i++) {
    struct ambient_source *b = &a->ambient[i];
    struct swat3_sa_voice *v = owned_voice(a, b->voice, b->generation);
    if ((b->cell_slot >= 0 && b->cell_slot != listener_cell) ||
        (b->silenced_by & acoustics->disarmed_devices) != 0) {
      if (v) v->active = 0;
      b->voice = -1;
      b->started = 0;
      continue;
    }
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
    gain *= a->sfx_gain;
    if (b->max_range == 0.f) {
      v->gain_l = v->gain_r = .75f * gain;
      v->lowpass_cutoff = 1.f;
      v->reverb_send = 0.f;
      v->echo = (struct swat3_sa_echo){0};
      continue;
    }
    struct swat3_sa_hearing h;
    swat3_sa_propagate(acoustics,SWAT3_SA_DOOR,b->pos,ear,0,&h);
    float direct_db = 68.f - 6.f*log2f(1.f+dist/56.f);
    gain *= powf(10.f, fminf(0.f,h.perceived_db-direct_db)/20.f);
    float pan = h.arrival_dir.x*sinf(yaw)-h.arrival_dir.z*cosf(yaw);
    pan=fmaxf(-1,fminf(1,pan));
    v->gain_l=gain*(.75f-.5f*pan);v->gain_r=gain*(.75f+.5f*pan);
    v->lowpass_cutoff = h.lowpass_cutoff;
    v->reverb_send = h.reverb_mix * .35f;
    v->echo = h.echo;
  }
}

static size_t queue_variants_opts(struct swat3_audio *a, const char *noun,
                                   const char *verb, const char *const *variants,
                                   size_t nvariants, unsigned depth, int prepend,
                                   int dedup, uint8_t priority, struct swat3_vec3 origin)
{
  if (!a) return 0;
  struct swat3_dialog *tables[] = {&a->mission_dialog, &a->shared_dialog, &a->dialog};
  for (size_t t = 0; t < sizeof tables / sizeof tables[0]; t++) {
    struct swat3_dialog *table = tables[t];
    for (size_t v = 0; v < nvariants; v++) {
      const char *variant = variants[v];
      size_t found = 0;
      const struct swat3_dialog_cue *first_cue = NULL;
      for (size_t i = 0; i < table->count; i++) {
        if (swat3_dialog_matches(&table->cues[i], noun, verb, variant)) {
          if (!first_cue) first_cue = &table->cues[i];
          found++;
        }
      }
      if (!found)
        continue;
      if (dedup && priority < 2 && first_cue) {
        if (a->has_completed && a->completed.priority <= priority &&
            !SDL_strcasecmp(a->completed.cue->noun, first_cue->noun) &&
            !SDL_strcasecmp(a->completed.cue->verb, first_cue->verb)) {
          lock(a);
          const int on_air = owned_voice(a, a->radio_voice, a->radio_generation) != NULL;
          unlock(a);
          if (on_air)
            return found;
        }
        for (size_t q = 0; q < a->nradio; q++) {
          if (a->radio[q].priority <= priority &&
              !SDL_strcasecmp(a->radio[q].cue->noun, first_cue->noun) &&
              !SDL_strcasecmp(a->radio[q].cue->verb, first_cue->verb))
            return found;
        }
      }
      if (priority == 2 && !prepend) {
        size_t keep = 0;
        for (size_t q = 0; q < a->nradio; q++) {
          if (a->radio[q].priority > 0 || a->radio[q].depth > 0)
            a->radio[keep++] = a->radio[q];
        }
        a->nradio = keep;
      }
      if (found > RADIO_CAP - a->nradio)
        return 0;
      size_t at = prepend ? 0 : a->nradio;
      if (priority == 2 && !prepend) {
        at = 0;
        while (at < a->nradio && a->radio[at].priority >= 2)
          at++;
        if (at < a->nradio)
          memmove(a->radio + at + found, a->radio + at,
                  (a->nradio - at) * sizeof a->radio[0]);
      } else if (prepend && a->nradio) {
        memmove(a->radio + found, a->radio, a->nradio * sizeof a->radio[0]);
      }
      for (size_t i = 0; i < table->count; i++) {
        if (swat3_dialog_matches(&table->cues[i], noun, verb, variant))
          a->radio[at++] = (struct dialog_entry){&table->cues[i], table, i, depth, priority, origin};
      }
      a->nradio += found;
      a->dialog_stats.queued += found;
      return found;
    }
  }
  return 0;
}

static size_t queue_variants(struct swat3_audio *a, const char *noun,
                              const char *verb, const char *const *variants,
                              size_t nvariants, unsigned depth, int prepend)
{
  return queue_variants_opts(a, noun, verb, variants, nvariants, depth, prepend, 0, 0,
                             (struct swat3_vec3){0});
}

static size_t queue_dialog(struct swat3_audio *a, const char *noun, const char *verb,
                            const char *variant, unsigned depth, int prepend)
{
  return queue_variants(a, noun, verb, &variant, 1, depth, prepend);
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

static int dialog_actor(const struct swat3_dialog_cue *cue, struct swat3_vec3 origin,
                        const struct swat3_sim *sim, struct swat3_vec3 *pos, int *out_npc)
{
  if (out_npc)
    *out_npc = -1;
  /* R is the table's radio delivery marker. Other delivery variants still
   * need original behavioral probes; route only a live world speaker. */
  if (cue->delivery[0]=='R' && (!cue->delivery[1] || cue->delivery[1]==' ' || cue->delivery[1]=='.'))
    return 0;
  for (size_t i=0;i<sim->nnpcs;i++) {
    const struct swat3_npc *n=&sim->npcs[i];
    if (n->active && n->state!=SWAT3_NPC_INCAPACITATED &&
        !SDL_strcasecmp(cue->speaker,n->name)) {
      *pos=n->pos;
      if (out_npc) *out_npc = (int)i;
      return 1;
    }
  }
  if (strlen(cue->speaker) == 3u) {
    int best = -1;
    float best_d2 = 1e30f;
    for (size_t i = 0; i < sim->nnpcs; i++) {
      const struct swat3_npc *n = &sim->npcs[i];
      if (!n->active || n->state == SWAT3_NPC_INCAPACITATED ||
          n->skin_idx < 0 || (uint32_t)n->skin_idx >= sim->roster.nskins)
        continue;
      const struct swat3_skin_def *sk = &sim->roster.skins[n->skin_idx];
      const char *src = sk->lod0[0] ? sk->lod0 : sk->id;
      if (SDL_strncasecmp(src, cue->speaker, 3u) != 0 ||
          (src[3] != '_' && src[3] != '.' && src[3] != '\0'))
        continue;
      float dx = n->pos.x - origin.x, dy = n->pos.y - origin.y, dz = n->pos.z - origin.z;
      float d2 = dx * dx + dy * dy + dz * dz;
      if (best < 0 || d2 < best_d2) {
        best = (int)i;
        best_d2 = d2;
      }
    }
    if (best >= 0) {
      *pos = sim->npcs[best].pos;
      if (out_npc) *out_npc = best;
      return 1;
    }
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

static void clear_scene_sprite_states(struct swat3_audio *a)
{
  free(a->sprite_states);
  a->sprite_states = NULL;
  a->nsprite_states = 0;
}

const struct swat3_scene_sprite_state *swat3_audio_sprite_state(
    const struct swat3_audio *a, const struct swat3_sim *sim)
{
  if (!a || !sim || !a->playing || a->mission != sim->current_mission ||
      a->scene_generation != sim->scene_generation || a->tick > sim->tick ||
      a->nsprite_states != sim->scn.nentities)
    return NULL;
  return a->sprite_states;
}

static uint64_t checkpoint_scene_signature(const struct swat3_scn *scene)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_replay_mix_u32(&r, 1, scene->nentities);
  swat3_replay_mix_u32(&r, 2, scene->nsubmodels);
  for (uint32_t i = 0; i < scene->nentities; i++) {
    const struct swat3_scn_entity *ent = &scene->entities[i];
    swat3_replay_mix_i32(&r, 3, ent->model_idx);
    swat3_replay_mix_u32(&r, 4, ent->nkv);
    for (uint32_t j = 0; j < ent->nkv; j++) {
      const char *key = ent->kv[j].key ? ent->kv[j].key : "";
      const char *value = ent->kv[j].val ? ent->kv[j].val : "";
      swat3_replay_mix_mem(&r, key, strlen(key) + 1);
      swat3_replay_mix_mem(&r, value, strlen(value) + 1);
    }
  }
  for (uint32_t i = 0; i < scene->nsubmodels; i++) {
    const struct swat3_scn_submodel *m = &scene->submodels[i];
    const float bounds[] = {m->bmin.x, m->bmin.y, m->bmin.z, m->bmax.x, m->bmax.y, m->bmax.z};
    for (size_t j = 0; j < sizeof bounds / sizeof bounds[0]; j++)
      swat3_replay_mix_f32(&r, 5, bounds[j]);
  }
  return swat3_replay_digest(&r);
}

enum checkpoint_entity { CHECKPOINT_NONE, CHECKPOINT_TRIGGER, CHECKPOINT_SWITCH, CHECKPOINT_SPRITE };

static enum checkpoint_entity checkpoint_entity_kind(const struct swat3_scn_entity *ent)
{
  const char *classname = swat3_scn_ent_get(ent, "classname");
  if (!classname) return CHECKPOINT_NONE;
  if (!SDL_strcasecmp(classname, "Trigger_Switch")) return CHECKPOINT_SWITCH;
  if (!SDL_strcasecmp(classname, "Trigger") || !SDL_strcasecmp(classname, "Info_Trigger") ||
      !SDL_strcasecmp(classname, "Trigger_Device")) return CHECKPOINT_TRIGGER;
  if (!SDL_strcasecmp(classname, "SpriteEnt")) {
    const char *target = swat3_scn_ent_get(ent, "TargetName");
    if (target && *target) return CHECKPOINT_SPRITE;
  }
  return CHECKPOINT_NONE;
}

static void load_mission_dialog(struct swat3_audio *a, const struct swat3_sim *sim, int restoring)
{
  swat3_dialog_free(&a->mission_dialog);free(a->triggers);a->triggers=NULL;a->ntriggers=0;
  clear_scene_sprite_states(a);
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
  if (sim->scn.nentities && sim->scn.nentities <= SWAT3_SCENE_MAX_ENTITIES)
    a->triggers=calloc(sim->scn.nentities,sizeof *a->triggers);
  for(uint32_t i=0;a->triggers&&i<sim->scn.nentities;i++) {
    const struct swat3_scn_entity *e=&sim->scn.entities[i];
    const enum checkpoint_entity kind = checkpoint_entity_kind(e);
    if (kind == CHECKPOINT_NONE) continue;
    if (kind == CHECKPOINT_SPRITE) {
      if (!a->sprite_states)
        a->sprite_states = calloc(sim->scn.nentities, sizeof *a->sprite_states);
      if (a->sprite_states) {
        const char *visible = swat3_scn_ent_get(e, "Visible");
        a->nsprite_states = sim->scn.nentities;
        a->sprite_states[i].target = swat3_scn_ent_get(e, "TargetName");
        a->sprite_states[i].visible = !visible || strcmp(visible, "0");
      }
      continue;
    }
    const int is_switch = kind == CHECKPOINT_SWITCH;
    struct dialog_trigger *t=&a->triggers[a->ntriggers++];t->entity=i;
    t->is_switch = is_switch;
    t->switch_on = is_switch && asset_int(swat3_scn_ent_get(e, "Switch"), 0, 1, 0);
    t->flags=asset_int(swat3_scn_ent_get(e,"spawnflags"),0,INT_MAX,0);
    t->state=asset_int(swat3_scn_ent_get(e,"State"),0,3,0);
    t->delay=(uint64_t)ceil(fmax(0,asset_seconds(swat3_scn_ent_get(e,"TriggerDelay"),0))*SWAT3_TICK_RATE_HZ);
    double reset=asset_seconds(swat3_scn_ent_get(e,"ResetDelay"),0);
    t->once=reset<0;t->reset=(uint64_t)ceil(fmax(0,reset)*SWAT3_TICK_RATE_HZ);
    t->due=sim->tick+(t->state==2?t->reset:t->delay);
  }
  if (restoring && sim->tick) return;
  for (int ord = 0; ord < 64 && !restoring && sim->disarmed_devices != 0ULL; ord++) {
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

static void trim_target(const char **start, const char **end)
{
  while (*start < *end && isspace((unsigned char)**start)) (*start)++;
  while (*end > *start && isspace((unsigned char)(*end)[-1])) (*end)--;
}

static int target_matches(const char *name, const char *start, const char *end)
{
  return name && strlen(name) == (size_t)(end - start) &&
         !SDL_strncasecmp(name, start, (size_t)(end - start));
}

enum sprite_command { SPRITE_IGNORE, SPRITE_TOGGLE, SPRITE_SHOW, SPRITE_HIDE, SPRITE_REPLACE };
enum { SECOND_TARGET = 0x8000, SOURCE_ENTITY_MASK = 0x7fff };

static int sprite_replacement_id(const char *id, size_t length)
{
  return length > 0 && length < 64 && strcspn(id, " \t\r\n(),=") >= length;
}

static void route_sprite_target(struct swat3_audio *a, const char *start, const char *end,
                                const char *verb, const char *verb_end, uint64_t tick,
                                uint16_t source, const char *command_base)
{
  if (!a->sprite_states)
    return;
  enum sprite_command command = SPRITE_IGNORE;
  const char *replacement = NULL;
  size_t replacement_len = 0;
  if (!verb) {
    command = SPRITE_TOGGLE;
  } else if (target_matches("show", verb, verb_end)) {
    command = SPRITE_SHOW;
  } else if (target_matches("hide", verb, verb_end)) {
    command = SPRITE_HIDE;
  } else if (verb < verb_end && *verb == '(' && verb_end[-1] == ')') {
    verb++;
    verb_end--;
    trim_target(&verb, &verb_end);
    const char *word_end = verb;
    while (word_end < verb_end && !isspace((unsigned char)*word_end)) word_end++;
    if (target_matches("setsprite", verb, word_end)) {
      replacement = word_end;
      trim_target(&replacement, &verb_end);
      replacement_len = (size_t)(verb_end - replacement);
      if (sprite_replacement_id(replacement, replacement_len) &&
          (size_t)(replacement - command_base) <= UINT16_MAX)
        command = SPRITE_REPLACE;
    }
  }
  if (command == SPRITE_IGNORE)
    return;

  for (uint32_t i = 0; i < a->nsprite_states; i++) {
    struct swat3_scene_sprite_state *sprite = &a->sprite_states[i];
    if (!target_matches(sprite->target, start, end)) continue;
    switch (command) {
      case SPRITE_TOGGLE: sprite->visible = !sprite->visible; break;
      case SPRITE_SHOW: sprite->visible = 1; break;
      case SPRITE_HIDE: sprite->visible = 0; break;
      case SPRITE_REPLACE:
        sprite->replacement = replacement;
        sprite->replacement_len = (uint8_t)replacement_len;
        sprite->replacement_source = source;
        sprite->replacement_offset = (uint16_t)(replacement - command_base);
        sprite->changed_tick = tick;
        break;
      case SPRITE_IGNORE: break;
    }
  }
}

static void route_dialog_targets(struct swat3_audio *a, const struct swat3_sim *sim,
                                  const char *target, uint16_t source, size_t ready[EVENT_CAP], size_t *nready)
{
  const char *command_base = target;
  for (unsigned command = 0; target && *target && command < EVENT_CAP; command++) {
    const char *end = target;
    const char *equals = NULL;
    unsigned depth = 0;
    for (; *end; end++) {
      if (*end == ',' && !depth) break;
      if (*end == '=' && !depth && !equals) equals = end;
      if (*end == '(') depth++;
      else if (*end == ')' && depth) depth--;
    }
    const char *start = target;
    const char *name_end = equals ? equals : end;
    trim_target(&start, &name_end);
    target = *end ? end + 1 : end;
    if (start == name_end) continue;

    int enable = 0, disable = 0;
    const char *verb = equals ? equals + 1 : NULL;
    if (verb) trim_target(&verb, &end);
    route_sprite_target(a, start, name_end, verb, end, sim->tick, source, command_base);
    if (equals) {
      enable = target_matches("enable", verb, end);
      disable = target_matches("disable", verb, end);
      if (!enable && !disable)
        continue;
    }
    for (size_t j = 0; j < a->ntriggers; j++) {
      struct dialog_trigger *next = &a->triggers[j];
      const char *name = swat3_scn_ent_get(&sim->scn.entities[next->entity], "targetname");
      if (!target_matches(name, start, name_end)) continue;
      if (disable) {
        next->state = 3;
      } else if (enable) {
        if (next->state == 3) next->state = 0;
      } else if (next->state == 0) {
        next->state = 1;
        next->due = sim->tick + next->delay;
        next->activation = 0;
        if (next->due <= sim->tick && *nready < EVENT_CAP)
          ready[(*nready)++] = j;
      }
    }
  }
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
    const int toolkit = cls && !SDL_strcasecmp(cls, "Trigger_Device") &&
                        t->activation == SWAT3_AUDIO_TOOLKIT;
    if (t->is_switch)
      t->switch_on = !t->switch_on;
    const int second_target = toolkit || (t->is_switch && !t->switch_on);
    const char *target = swat3_scn_ent_get(e, second_target ? "Target2" : "Target");
    const uint16_t source = (uint16_t)(t->entity | (second_target ? SECOND_TARGET : 0));
    route_dialog_targets(a, sim, target, source, ready, &nready);
  }
}

/* A sound effect may select the first line; radio requests enqueue the whole
 * sequence through swat3_audio_dialog instead. */
static const struct swat3_pcm *dialog(struct swat3_audio *a, const char *actor,
                                     const char *event, int stealth)
{
  const struct swat3_dialog *tables[]={&a->mission_dialog,&a->shared_dialog,&a->dialog};
  for(size_t t=0;t<sizeof tables/sizeof tables[0];t++)for(size_t i=0;i<tables[t]->count;i++) {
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
  a->radio_actor_npc = -1;
  a->sfx_gain = 1.0f;
  a->music_gain = 1.0f;
  a->dialog_gain = 1.0f;
  uint8_t *buf = NULL;
  size_t len = 0;
  if (vfs && swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/SOUNDS.DAT", &buf, &len) == 0) {
    (void)swat3_fmt_parse_dat((const char *)buf, len, &a->global_sounds);
    free(buf);
  }
  if (vfs && swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/dialog.dat", &buf, &len) == 0) {
    (void)swat3_dialog_parse((char *)buf,len,&a->dialog);free(buf);
  }
  if (vfs && swat3_vfs_slurp(vfs, SHARED_AUDIO "dialog.dat", &buf, &len) == 0) {
    if (swat3_dialog_parse((char *)buf, len, &a->shared_dialog) != 0)
      swat3_log(SWAT3_LOG_WARN, "audio", "invalid shared dialogue table");
    free(buf);
  }
  return a;
}

static void mix_music_scaled(struct swat3_music *m, int16_t *lr, size_t frames, float gain)
{
  if (gain >= 0.999f) {
    swat3_music_mix(m, lr, frames);
    return;
  }
  size_t done = 0;
  int16_t tmp[512];
  while (done < frames) {
    size_t chunk = frames - done;
    if (chunk > 256u)
      chunk = 256u;
    memset(tmp, 0, chunk * 2u * sizeof tmp[0]);
    swat3_music_mix(m, tmp, chunk);
    if (gain > 0.001f) {
      for (size_t i = 0; i < chunk * 2u; i++) {
        float scaled = (float)lr[(done * 2u) + i] + (float)tmp[i] * gain;
        if (scaled > 32767.0f) scaled = 32767.0f;
        else if (scaled < -32768.0f) scaled = -32768.0f;
        lr[(done * 2u) + i] = (int16_t)scaled;
      }
    }
    done += chunk;
  }
}

void swat3_audio_movie_clear(struct swat3_audio *a)
{
  if (!a) return;
  lock(a);
  a->movie_ring_r = 0;
  a->movie_ring_count = 0;
  unlock(a);
}

void swat3_audio_movie_push(struct swat3_audio *a, const int16_t *pcm,
                            size_t frames, unsigned rate, unsigned channels)
{
  if (!a || !pcm || !frames || !rate || (channels != 1u && channels != 2u))
    return;
  lock(a);
  if (!a->movie_ring) {
    const size_t cap = 32768u;
    a->movie_ring = malloc(cap * 2u * sizeof *a->movie_ring);
    if (!a->movie_ring) {
      unlock(a);
      return;
    }
    a->movie_ring_cap = cap;
  }
  const size_t cap = a->movie_ring_cap;
  const size_t out_frames = (rate == (unsigned)SWAT3_AUDIO_RATE)
      ? frames
      : (size_t)(((uint64_t)frames * (uint64_t)SWAT3_AUDIO_RATE + rate / 2u) / rate);
  for (size_t i = 0; i < out_frames; i++) {
    int16_t l = 0, r = 0;
    if (rate == (unsigned)SWAT3_AUDIO_RATE) {
      l = pcm[i * channels];
      r = (channels == 2u) ? pcm[i * channels + 1u] : l;
    } else if (rate > (unsigned)SWAT3_AUDIO_RATE) {
      size_t s0 = (size_t)(((uint64_t)i * rate) / (unsigned)SWAT3_AUDIO_RATE);
      size_t s1 = (size_t)(((uint64_t)(i + 1u) * rate) / (unsigned)SWAT3_AUDIO_RATE);
      if (s0 >= frames) s0 = frames - 1u;
      if (s1 <= s0) s1 = s0 + 1u;
      if (s1 > frames) s1 = frames;
      int64_t sl = 0, sr = 0;
      for (size_t k = s0; k < s1; k++) {
        int16_t lv = pcm[k * channels];
        int16_t rv = (channels == 2u) ? pcm[k * channels + 1u] : lv;
        sl += lv;
        sr += rv;
      }
      l = (int16_t)(sl / (int64_t)(s1 - s0));
      r = (int16_t)(sr / (int64_t)(s1 - s0));
    } else {
      uint64_t phase = (uint64_t)i * rate;
      size_t s0 = (size_t)(phase / (unsigned)SWAT3_AUDIO_RATE);
      if (s0 >= frames) s0 = frames - 1u;
      size_t s1 = (s0 + 1u < frames) ? (s0 + 1u) : s0;
      int64_t frac = (int64_t)(phase % (unsigned)SWAT3_AUDIO_RATE);
      int32_t l0 = pcm[s0 * channels];
      int32_t l1 = pcm[s1 * channels];
      int32_t r0 = (channels == 2u) ? pcm[s0 * channels + 1u] : l0;
      int32_t r1 = (channels == 2u) ? pcm[s1 * channels + 1u] : l1;
      l = (int16_t)((l0 * ((int64_t)SWAT3_AUDIO_RATE - frac) + l1 * frac) / (int64_t)SWAT3_AUDIO_RATE);
      r = (int16_t)((r0 * ((int64_t)SWAT3_AUDIO_RATE - frac) + r1 * frac) / (int64_t)SWAT3_AUDIO_RATE);
    }
    if (a->movie_ring_count == cap) {
      a->movie_ring_r = (a->movie_ring_r + 1u) % cap;
      a->movie_ring_count--;
    }
    size_t wpos = (a->movie_ring_r + a->movie_ring_count) % cap;
    a->movie_ring[wpos * 2u + 0u] = l;
    a->movie_ring[wpos * 2u + 1u] = r;
    a->movie_ring_count++;
  }
  unlock(a);
}

void swat3_audio_update_voip(struct swat3_audio *a, struct swat3_voip *v, int talk)
{
  if (!a)
    return;
  if (!v) {
    struct voice_audio *voice = a->voice;
    if (voice) {
      lock(a);
      a->voice = NULL;
      unlock(a);
      if (voice->capture)
        SDL_CloseAudioDevice(voice->capture);
      free(voice);
    }
    return;
  }

  if (!a->voice && a->subsystem) {
    struct voice_audio *voice = calloc(1, sizeof *voice);
    lock(a);
    a->voice = voice;
    unlock(a);
  }
  struct voice_audio *voice = a->voice;
  int16_t pcm[SWAT3_VOIP_FRAME_SAMPLES];
  uint8_t slot;
  for (int i = 0; i < 32; i++) {
    size_t count = swat3_voip_recv_pcm(v, pcm, SWAT3_VOIP_FRAME_SAMPLES, &slot);
    if (!count)
      break;
    if (!voice || !a->device)
      continue;
    lock(a);
    struct voice_stream *stream = &voice->speakers[slot];
    if (!stream->count) {
      /* Give later packets one frame of playout slack. */
      memset(stream->pcm, 0, sizeof pcm);
      stream->read = 0;
      stream->count = SWAT3_VOIP_FRAME_SAMPLES;
      stream->phase = 0;
    }
    size_t total = stream->count + count;
    size_t overflow = total > VOICE_QUEUE_SAMPLES ? total - VOICE_QUEUE_SAMPLES : 0;
    size_t write = (stream->read + stream->count) % VOICE_QUEUE_SAMPLES;
    stream->read = (stream->read + overflow) % VOICE_QUEUE_SAMPLES;
    stream->count = total - overflow;
    for (size_t j = 0; j < count; j++)
      stream->pcm[(write + j) % VOICE_QUEUE_SAMPLES] = pcm[j];
    unlock(a);
  }

  if (!voice)
    return;
  if (talk && !voice->capture_tried) {
    SDL_AudioSpec want = {
      .freq = SWAT3_VOIP_RATE, .format = AUDIO_S16SYS, .channels = 1, .samples = 128
    };
    voice->capture_tried = 1;
    voice->capture = SDL_OpenAudioDevice(NULL, 1, &want, NULL, 0);
    if (!voice->capture)
      swat3_log(SWAT3_LOG_WARN, "voip", "microphone unavailable: %s", SDL_GetError());
  }
  if (!voice->capture)
    return;
  if (talk != voice->transmitting) {
    SDL_PauseAudioDevice(voice->capture, !talk);
    if (!talk)
      SDL_ClearQueuedAudio(voice->capture);
    voice->transmitting = talk;
  }
  if (talk) {
    Uint32 queued = SDL_GetQueuedAudioSize(voice->capture);
    while (queued > VOICE_QUEUE_SAMPLES * sizeof *pcm) {
      Uint32 drop = queued - VOICE_QUEUE_SAMPLES * sizeof *pcm;
      if (drop > sizeof pcm)
        drop = sizeof pcm;
      drop -= drop % sizeof *pcm;
      if (!drop || SDL_DequeueAudio(voice->capture, pcm, drop) < drop)
        break;
      queued = SDL_GetQueuedAudioSize(voice->capture);
    }
    for (size_t i = 0; i < VOICE_QUEUE_SAMPLES / SWAT3_VOIP_FRAME_SAMPLES &&
         SDL_GetQueuedAudioSize(voice->capture) >= sizeof pcm; i++) {
      if (SDL_DequeueAudio(voice->capture, pcm, sizeof pcm) != sizeof pcm)
        break;
      (void)swat3_voip_send_pcm(v, pcm, SWAT3_VOIP_FRAME_SAMPLES);
    }
  }
}

static void mix_voice(struct voice_audio *voice, int16_t *lr, size_t frames, float gain)
{
  for (size_t i = 0; i < frames; i++) {
    int32_t mono = 0;
    for (size_t slot = 0; slot < SWAT3_NET_MAX_PLAYERS; slot++) {
      struct voice_stream *stream = &voice->speakers[slot];
      if (!stream->count)
        continue;
      mono += stream->pcm[stream->read];
      stream->phase += SWAT3_VOIP_RATE;
      if (stream->phase >= SWAT3_AUDIO_RATE) {
        stream->phase -= SWAT3_AUDIO_RATE;
        stream->read = (stream->read + 1u) % VOICE_QUEUE_SAMPLES;
        stream->count--;
      }
    }
    int32_t sample = (int32_t)(mono * gain);
    for (size_t ch = 0; ch < 2; ch++) {
      int32_t mixed = lr[2u * i + ch] + sample;
      lr[2u * i + ch] = (int16_t)(mixed < INT16_MIN ? INT16_MIN :
                                   mixed > INT16_MAX ? INT16_MAX : mixed);
    }
  }
}

void swat3_audio_mix(struct swat3_audio *a, int16_t *lr, size_t frames)
{
  if (!lr) return;
  memset(lr, 0, frames * 2 * sizeof *lr);
  if (a && a->loading) {
    mix_music_scaled(&a->loading_music, lr, frames, a->music_gain);
  } else if (a && !a->paused) {
    swat3_sa_mix_stereo(&a->mixer, lr, frames);
    mix_music_scaled(&a->music, lr, frames, a->music_gain);
    if (a->movie_ring && a->movie_ring_count > 0u) {
      size_t n = frames < a->movie_ring_count ? frames : a->movie_ring_count;
      const float mgain = a->sfx_gain;
      for (size_t i = 0; i < n; i++) {
        size_t rpos = (a->movie_ring_r + i) % a->movie_ring_cap;
        float ml = (float)a->movie_ring[rpos * 2u + 0u] * mgain;
        float mr = (float)a->movie_ring[rpos * 2u + 1u] * mgain;
        float l = (float)lr[i * 2u + 0u] + ml;
        float r = (float)lr[i * 2u + 1u] + mr;
        if (l > 32767.0f) l = 32767.0f;
        else if (l < -32768.0f) l = -32768.0f;
        if (r > 32767.0f) r = 32767.0f;
        else if (r < -32768.0f) r = -32768.0f;
        lr[i * 2u + 0u] = (int16_t)l;
        lr[i * 2u + 1u] = (int16_t)r;
      }
      a->movie_ring_r = (a->movie_ring_r + n) % a->movie_ring_cap;
      a->movie_ring_count -= n;
    }
  }
  if (a && a->voice && !a->paused)
    mix_voice(a->voice, lr, frames, a->dialog_gain);
}

void swat3_audio_enable_callback_stats(struct swat3_audio *a)
{
  if (a && !a->device)
    a->callback_stats.frequency = SDL_GetPerformanceFrequency();
}

struct swat3_audio_callback_stats swat3_audio_get_callback_stats(struct swat3_audio *a)
{
  if (!a) return (struct swat3_audio_callback_stats){0};
  lock(a);
  const struct swat3_audio_callback_stats stats = a->callback_stats;
  unlock(a);
  return stats;
}

static void callback(void *ctx, Uint8 *stream, int bytes)
{
  struct swat3_audio *a = ctx;
  struct swat3_audio_callback_stats *stats = &a->callback_stats;
  const uint64_t start = stats->frequency ? SDL_GetPerformanceCounter() : 0;
  const size_t frames = (size_t)bytes / (2 * sizeof(int16_t));
  memset(stream, 0, (size_t)bytes);
  swat3_audio_mix(a, (int16_t *)stream, frames);
  if (!stats->frequency)
    return;
  const uint64_t budget = stats->frequency * frames / SWAT3_AUDIO_RATE;
  if (a->last_callback_start) {
    const uint64_t gap = start - a->last_callback_start;
    if (gap > stats->max_gap) stats->max_gap = gap;
    if (gap > 2 * budget) stats->late_starts++;
  }
  if (SDL_GetPerformanceCounter() - start > budget) stats->mix_over_budget++;
  a->last_callback_start = start;
  stats->callbacks++;
  stats->frames += frames;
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
  swat3_audio_end_loading(a);
  if (a->voice)
    swat3_audio_update_voip(a, NULL, 0);
  /* Join callback before freeing any voice or PCM storage. */
  if (a->device) SDL_CloseAudioDevice(a->device);
  if (a->subsystem) SDL_QuitSubSystem(SDL_INIT_AUDIO);
  swat3_music_reset(&a->music);
  for (size_t i = 0; i < a->nclips; i++) swat3_fmt_free_pcm(&a->clips[i].pcm);
  swat3_fmt_free_pcm(&a->radio_pcm);
  swat3_dialog_free(&a->dialog);swat3_dialog_free(&a->shared_dialog);
  swat3_dialog_free(&a->mission_dialog);free(a->triggers);
  swat3_dialog_free(&a->s4_dialog);
  s4_clear_uax_cache(a);
  free(a->s4_specs);
  free(a->s4_convs);
  free(a->movie_ring);
  clear_scene_sprite_states(a);
  free_audio_sound_tables(a);
  swat3_fmt_free_dat(&a->global_sounds);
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

static const struct swat3_dat_row *find_table_event_row(struct swat3_audio *a,
                                                        const struct swat3_dat_table *tables,
                                                        size_t ntables, int flat_idx,
                                                        const char *name)
{
  if (!name || !*name)
    return NULL;
  const char *star = strchr(name, '*');
  const size_t prefix = star ? (size_t)(star - name) : 0u;
  const char *suffix = star ? star + 1 : NULL;
  const struct swat3_dat_row *first = NULL, *next = NULL;
  int first_number = 0, next_number = 0;

  for (size_t t = ntables; t > 0; t--) {
    const int ti = (int)(t - 1u);
    const struct swat3_dat_table *tbl = &tables[ti];
    for (size_t i = tbl->nrows; i > 0; i--) {
      const struct swat3_dat_row *row = &tbl->rows[i - 1];
      if (!is_sounds_row(row, ti == flat_idx))
        continue;
      const char *key = row->cols[0];
      if (!star) {
        if (!SDL_strcasecmp(key, name))
          return row;
        continue;
      }
      if (SDL_strncasecmp(key, name, prefix) || !isdigit((unsigned char)key[prefix]))
        continue;
      const char *d = key + prefix;
      char digits[16];
      size_t nd = 0;
      while (isdigit((unsigned char)d[nd]) && nd < sizeof digits - 1) {
        digits[nd] = d[nd];
        nd++;
      }
      if (isdigit((unsigned char)d[nd]) || SDL_strcasecmp(d + nd, suffix))
        continue;
      digits[nd] = '\0';
      const int number = asset_int(digits, 0, INT_MAX, -1);
      if (number < 0)
        continue;
      if (!first || number < first_number) {
        first = row;
        first_number = number;
      }
      if (number >= a->next_sound_variant && (!next || number < next_number)) {
        next = row;
        next_number = number;
      }
    }
  }
  if (!first)
    return NULL;
  const int chosen = next ? next_number : first_number;
  a->next_sound_variant = chosen == INT_MAX ? 0 : chosen + 1;
  return next ? next : first;
}

static const struct swat3_dat_row *find_event_sound_row(struct swat3_audio *a, const char *name)
{
  if (a->has_sound_tables)
    return find_table_event_row(a, a->sound_tables, SWAT3_SOUND_TABLE_COUNT,
                                SWAT3_SOUND_TABLE_LEGACY, name);
  return find_table_event_row(a, &a->global_sounds, 1u, 0, name);
}

static const struct swat3_pcm *resolve_table_clip(struct swat3_audio *a, const char *name,
                                                  float *gain, int *muted)
{
  if (muted)
    *muted = 0;
  const struct swat3_dat_row *row = find_event_sound_row(a, name);
  if (!row)
    return NULL;
  const float volume = asset_float(row->cols[2], -1);
  if (volume == 0.f) {
    *gain = 0.f;
    if (muted)
      *muted = 1;
    return NULL;
  }
  if (volume > 0.f && volume <= 100.f) {
    const struct swat3_pcm *alias = clip(a, row->cols[1]);
    if (alias) {
      *gain = volume / 100.f;
      return alias;
    }
  }
  return NULL;
}

static const struct swat3_pcm *resolve_sound_clip(struct swat3_audio *a, const char *name,
                                                  float *gain)
{
  if (!name || !*name)
    return NULL;
  int muted = 0;
  const struct swat3_pcm *row_pcm = resolve_table_clip(a, name, gain, &muted);
  if (row_pcm || muted)
    return row_pcm;
  return strchr(name, '*') ? NULL : clip(a, name);
}

static const struct swat3_pcm *footstep_clip(struct swat3_audio *a, enum swat3_mat_class mat,
                                             int run, float *gain)
{
  const char *pat = NULL;
  const char *sec = NULL;
  const char *direct = NULL;
  switch (mat) {
  case SWAT3_MAT_CARPET:
    pat = run ? "Movement_carpet*_Run" : "Movement_carpet*";
    sec = "Movement_RugOverWood_*";
    direct = "Movement_carpet1";
    break;
  case SWAT3_MAT_LIQUID:
    pat = "Movement_Water_*";
    direct = "Movement_Water_1";
    break;
  case SWAT3_MAT_MUD:
    pat = "Movement_Mud_*";
    direct = "Movement_Mud_1";
    break;
  case SWAT3_MAT_GRAVEL:
    pat = "Movement_gravel*";
    direct = "Movement_gravel1";
    break;
  case SWAT3_MAT_CREAKY_WOOD:
    pat = "Movement_CrappyWoodFloor_*";
    direct = "Movement_CrappyWoodFloor_1";
    break;
  case SWAT3_MAT_BRICK:
    pat = "Movement_Brick*";
    direct = "Movement_Brick1";
    break;
  case SWAT3_MAT_SHEET_METAL:
    pat = "Movement_metalgrate*";
    sec = "Movement_metal_*";
    direct = "Movement_metalgrate1";
    break;
  case SWAT3_MAT_STEEL:
    pat = "Movement_metal_*";
    direct = "Movement_metal_1";
    break;
  default:
    pat = run ? "Movement_HardwoodFloor_*" : "Movement_RugOverWood_*";
    break;
  }
  int muted = 0;
  const struct swat3_pcm *pcm = pat ? resolve_table_clip(a, pat, gain, &muted) : NULL;
  if (pcm || muted)
    return pcm;
  if (sec) {
    pcm = resolve_table_clip(a, sec, gain, &muted);
    if (pcm || muted)
      return pcm;
  }
  if (direct && (a->has_sound_tables || a->global_sounds.nrows)) {
    pcm = clip(a, direct);
    if (pcm)
      return pcm;
  }
  return clip(a, run ? "Movement_HardwoodFloor_1" : "Movement_RugOverWood_1");
}

static int str_icontains_ci(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle)
    return 0;
  size_t nl = strlen(needle);
  for (size_t i = 0; hay[i]; i++) {
    if (SDL_strncasecmp(hay + i, needle, nl) == 0)
      return 1;
  }
  return 0;
}

static const struct swat3_pcm *resolve_first_sound_clip(struct swat3_audio *a,
                                                        const char *const *keys,
                                                        size_t count, float *gain)
{
  for (size_t i = 0; i < count; i++) {
    if (!keys[i])
      continue;
    const struct swat3_pcm *pcm = resolve_sound_clip(a, keys[i], gain);
    if (pcm || *gain == 0.f)
      return pcm;
  }
  return NULL;
}

static const struct swat3_pcm *sfx_message_clip(struct swat3_audio *a, const char *msg, float *gain)
{
  const struct swat3_pcm *pcm = resolve_sound_clip(a, msg, gain);
  if (pcm || *gain == 0.f)
    return pcm;
  if (a->has_sound_tables || a->global_sounds.nrows) {
    const int is_out = !SDL_strncasecmp(msg, "MagOut_", 7u);
    const int is_in = !SDL_strncasecmp(msg, "MagIn_", 6u);
    const int is_rack = !SDL_strncasecmp(msg, "Rack_", 5u);
    if (is_out || is_in || is_rack) {
      const char *wkey = msg + (is_out ? 7u : (is_in ? 6u : 5u));
      size_t fam = 0u; /* 0=M4/rifle, 1=MP5, 2=AK/AUG, 3=Glock/9mm, 4=1911, 5=Shotgun */
      if (str_icontains_ci(wkey, "mp5") || str_icontains_ci(wkey, "ump") || str_icontains_ci(wkey, "p90"))
        fam = 1u;
      else if (str_icontains_ci(wkey, "ak") || str_icontains_ci(wkey, "aug"))
        fam = 2u;
      else if (str_icontains_ci(wkey, "glock") || str_icontains_ci(wkey, "cz75") ||
               str_icontains_ci(wkey, "makarov") || str_icontains_ci(wkey, "9mm") ||
               str_icontains_ci(wkey, "m9"))
        fam = 3u;
      else if (str_icontains_ci(wkey, "1911") || str_icontains_ci(wkey, "mk23") ||
               str_icontains_ci(wkey, "colt") || str_icontains_ci(wkey, "deagle"))
        fam = 4u;
      else if (str_icontains_ci(wkey, "benelli") || str_icontains_ci(wkey, "1187") ||
               str_icontains_ci(wkey, "nova") || str_icontains_ci(wkey, "pump") ||
               str_icontains_ci(wkey, "breach"))
        fam = 5u;

      static const char *const k_out[6][3] = {
        { "MagOut_M4",   "M4MagOut",    NULL },
        { "MagOut_MP5",  "MP5MagOut",   "MagOut_M4" },
        { "MagOut_AK47", "AK47MagOut",  "MagOut_M4" },
        { "GlockMagOut", "MagOut_1911", "MagOut_M4" },
        { "MagOut_1911", "1911MagOut",  "MagOut_M4" },
        { "Load_1187",   "BenelliLoad", "MagOut_M4" }
      };
      static const char *const k_in[6][3] = {
        { "MagIn_M4",     "M4MagIn",     NULL },
        { "MagIn_MP5",    "MP5MagIn",    "MagIn_M4" },
        { "MagIn_AK47",   "AK47MagIn",   "MagIn_M4" },
        { "GlockMagIn",   "MagIn_mk23_s","MagIn_M4" },
        { "MagIn_mk23_s", "1911MagIn",   "MagIn_M4" },
        { "Load_1187",    "BenelliLoad", "MagIn_M4" }
      };
      static const char *const k_rack[6][3] = {
        { "Rack_M4",   "M4Rack",      "Rack_1187" },
        { "Rack_MP5",  "MP5Rack",     "Rack_1187" },
        { "Rack_AK47", "AK47Rack",    "Rack_1187" },
        { "Rack_1911", "1911Rack",    "Rack_1187" },
        { "Rack_1911", "1911Rack",    "Rack_1187" },
        { "Rack_1187", "BenelliRack", NULL }
      };
      const char *const *keys = is_out ? k_out[fam] : (is_in ? k_in[fam] : k_rack[fam]);
      return resolve_first_sound_clip(a, keys, 3u, gain);
    }
    if (!SDL_strncasecmp(msg, "Load_", 5u) || !SDL_strncasecmp(msg, "Magin_", 6u) ||
        !SDL_strncasecmp(msg, "Topload_", 8u)) {
      static const char *const k_sg[] = { "Load_1187", "Magin_Benelli", "BenelliLoad" };
      return resolve_first_sound_clip(a, k_sg, 3u, gain);
    }
  }
  return NULL;
}

static uint8_t dlg_priority(const char *verb)
{
  if (!verb || !*verb)
    return 0;
  if (!SDL_strcasecmp(verb, "OFFICER_DOWN") || !SDL_strcasecmp(verb, "SUSPECT_DOWN") ||
      !SDL_strcasecmp(verb, "BOMB_DETONATED") || !SDL_strcasecmp(verb, "OFFICER_INJURED") ||
      !SDL_strcasecmp(verb, "HOSTAGE_DOWN"))
    return 2;
  if (!SDL_strcasecmp(verb, "NO_AMMO") || !SDL_strcasecmp(verb, "FF_WARN") ||
      !SDL_strcasecmp(verb, "SHOT_OFFICER") || !SDL_strcasecmp(verb, "ABORT"))
    return 1;
  return 0;
}

static const struct swat3_pcm *s4_weapon_fire_clip(struct swat3_audio *a,
                                                    const struct swat3_weapon *gun,
                                                    int suppressed, unsigned var,
                                                    float *gain)
{
  const char *key = (gun && gun->key[0]) ? gun->key : "";
  const char *name = (gun && gun->name[0]) ? gun->name : "";
  const char *pick = "SW_weapons.M4A1_1p_Fired1";
  *gain = 0.90f;
  if (str_icontains_ci(key, "p90") || str_icontains_ci(name, "p90")) {
    pick = (var & 1u) ? "SWEXP_weapons.P90_FirstPerson_Fired2" : "SWEXP_weapons.P90_FirstPerson_Fired1";
  } else if (str_icontains_ci(key, "hk69") || str_icontains_ci(name, "hk69")) {
    pick = (var & 1u) ? "SWEXP_weapons.HK69GL_FirstPerson_Fired2" : "SWEXP_weapons.HK69GL_FirstPerson_Fired1";
  } else if (str_icontains_ci(key, "deagle") || str_icontains_ci(name, "desert eagle")) {
    pick = (var & 1u) ? "SWEXP_weapons.DesertEagle_FirstPerson_Fired2" : "SWEXP_weapons.DesertEagle_FirstPerson_Fired1";
  } else if (suppressed || str_icontains_ci(key, "sup") || str_icontains_ci(key, "mp5sd")) {
    pick = "SW_weapons.SilencedMP5_1p_Fired1";
    *gain = 0.72f;
  } else if (str_icontains_ci(key, "mp5") || str_icontains_ci(key, "ump") ||
             str_icontains_ci(name, "mp5") || str_icontains_ci(name, "ump")) {
    static const char *const k_mp5[3] = {
      "SW_weapons.MP5_1p_Fired1", "SW_weapons.MP5_1p_Fired2", "SW_weapons.MP5_1p_Fired3"
    };
    pick = k_mp5[var % 3u];
  } else if (str_icontains_ci(key, "g36") || str_icontains_ci(name, "g36")) {
    static const char *const k_g36[3] = {
      "SW_weapons.G36k_1p_Fired1", "SW_weapons.G36k_1p_Fired2", "SW_weapons.G36k_1p_Fired3"
    };
    pick = k_g36[var % 3u];
  } else if (str_icontains_ci(key, "ak") || str_icontains_ci(name, "ak")) {
    static const char *const k_ak[3] = {
      "SW_weapons.AK47_1p_Fired1", "SW_weapons.AK47_1p_Fired2", "SW_weapons.AK47_1p_Fired3"
    };
    pick = k_ak[var % 3u];
  } else if (str_icontains_ci(key, "nova") || str_icontains_ci(name, "nova") ||
             str_icontains_ci(key, "pump")) {
    pick = (var & 1u) ? "SW_weapons.NovaPump_1p_Fired2" : "SW_weapons.NovaPump_1p_Fired1";
  } else if (str_icontains_ci(key, "breach") || str_icontains_ci(name, "breaching")) {
    pick = "SW_weapons.BreachingSG_Fired1";
  } else if (str_icontains_ci(key, "benelli") || str_icontains_ci(key, "1187") ||
             str_icontains_ci(key, "m4super") || (gun && gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS)) {
    pick = (var & 1u) ? "SW_weapons.M4super90_1p_Fired2" : "SW_weapons.M4super90_1p_Fired1";
  } else if (str_icontains_ci(key, "9") || str_icontains_ci(key, "glock") ||
             str_icontains_ci(key, "m9") || str_icontains_ci(name, "9mm")) {
    pick = "SW_weapons.9mm_1p_Fired1";
  } else if (str_icontains_ci(key, "taser") || str_icontains_ci(name, "taser")) {
    pick = "SW_weapons.Taser_Fired1";
  } else if (str_icontains_ci(key, "pepper") || str_icontains_ci(key, "paint")) {
    pick = "SW_weapons.Paintball_Fired1";
  } else if (str_icontains_ci(key, "1911") || str_icontains_ci(key, "pistol") ||
             (gun && gun->gun_class == SWAT3_GUN_PISTOL)) {
    static const char *const k_1911[3] = {
      "SW_weapons.ColtM1911_1p_Fired1", "SW_weapons.ColtM1911_1p_Fired2", "SW_weapons.ColtM1911_1p_Fired3"
    };
    pick = k_1911[var % 3u];
  }
  const struct swat3_pcm *pcm = clip(a, pick);
  return pcm ? pcm : clip(a, "SW_weapons.M4A1_1p_Fired1");
}

static const char *s4_voice_prefix(const char *folder, const char **norm_folder)
{
  static const struct { const char *folder; const char *pfx; } k_map[] = {
    { "AlexJimenez",     "aj" },
    { "AliceJenkins",    "alj" },
    { "AllenKruse",      "ak" },
    { "AndrewTaronne",   "at" },
    { "CarlJennings",    "cj" },
    { "GaryAltman",      "ga" },
    { "GladysFairfax",   "gf" },
    { "HadeonKoshka",    "hk" },
    { "Highground",      "hg" },
    { "HyunJunPark",     "hjp" },
    { "JamesBettencourt","jb" },
    { "JeanTrouffant",   "jt" },
    { "LawrenceAdams",   "la" },
    { "LawrenceFairfax", "lf" },
    { "LianNiu",         "ln" },
    { "LouieBaccus",     "lb" },
    { "MelindaKline",    "mk" },
    { "Sierra1",         "s1" },
    { "Sierra2",         "s2" },
    { "SimonGowan",      "sg" },
    { "TeamLead",        "ld" },
    { "TheodoreStylins", "ts" },
    { "TOC",             "toc" },
    { "VIP",             "vip" },
    { "WarrenRooney",    "wr" },
    { "OfficerRedOne",   "r1" },
    { "OfficerRedTwo",   "r2" },
    { "OfficerBlueOne",  "b1" },
    { "OfficerBlueTwo",  "b2" },
    { "MaleSuspect1",    "ms1" },
    { "MaleSuspect2",    "ms2" },
    { "MaleSuspect3",    "ms3" },
    { "MaleSuspect4",    "ms4" },
    { "MaleHostage1",    "mh1" },
    { "MaleHostage2",    "mh2" },
    { "MaleHostage3",    "mh3" },
    { "FemaleHostage1",  "fh1" },
    { "FemaleHostage2",  "fh2" },
    { "FemaleHostage3",  "fh3" },
    { "FemaleHostage4",  "fh4" }
  };
  static const struct { const char *alias; const char *folder; const char *pfx; } k_alias[] = {
    { "MS1", "MaleSuspect1",   "ms1" }, { "MS2", "MaleSuspect2",   "ms2" },
    { "MS3", "MaleSuspect3",   "ms3" }, { "MS4", "MaleSuspect4",   "ms4" },
    { "MH1", "MaleHostage1",   "mh1" }, { "MH2", "MaleHostage2",   "mh2" },
    { "MH3", "MaleHostage3",   "mh3" },
    { "FH1", "FemaleHostage1", "fh1" }, { "FH2", "FemaleHostage2", "fh2" },
    { "FH3", "FemaleHostage3", "fh3" }, { "FH4", "FemaleHostage4", "fh4" }
  };
  if (!folder || !*folder)
    return NULL;
  for (size_t i = 0; i < sizeof k_map / sizeof k_map[0]; i++) {
    if (s4_ieq(folder, k_map[i].folder)) {
      if (norm_folder) *norm_folder = k_map[i].folder;
      return k_map[i].pfx;
    }
  }
  for (size_t i = 0; i < sizeof k_alias / sizeof k_alias[0]; i++) {
    if (s4_ieq(folder, k_alias[i].alias)) {
      if (norm_folder) *norm_folder = k_alias[i].folder;
      return k_alias[i].pfx;
    }
  }
  return NULL;
}

static const struct swat3_pcm *s4_pick_voice_clip(struct swat3_audio *a, const char *folder,
                                                   const char *ev, unsigned rot)
{
  const char *norm = NULL;
  const char *pfx = s4_voice_prefix(folder, &norm);
  if (!pfx || !norm || !ev || !*ev)
    return NULL;
  char path[128];
  unsigned v = (rot % 3u) + 1u;
  snprintf(path, sizeof path, "%s/%s_%s_%u.ogg", norm, pfx, ev, v);
  const struct swat3_pcm *pcm = clip(a, path);
  if (pcm || v == 1u)
    return pcm;
  snprintf(path, sizeof path, "%s/%s_%s_1.ogg", norm, pfx, ev);
  return clip(a, path);
}

static const struct swat3_pcm *s4_event_clip(struct swat3_audio *a, const struct swat3_sim *sim,
                                             const struct audio_event *e, int stealth, float *gain)
{
  const unsigned rot = a->next_dialog_variant++;
  (void)stealth;
  switch (e->kind) {
  case SWAT3_SA_GUNSHOT_UNSUPPRESSED:
  case SWAT3_SA_GUNSHOT_SUPPRESSED: {
    const struct swat3_weapon *gun = (e->weapon >= 0) ?
        swat3_weapon_get(&sim->weapons, (swat3_weapon_id)e->weapon) : NULL;
    return s4_weapon_fire_clip(a, gun, e->kind == SWAT3_SA_GUNSHOT_SUPPRESSED, rot, gain);
  }
  case SWAT3_SA_BREACH_C2:
    *gain = 0.95f;
    return clip(a, "SW_hits.ExploC2Charge1S");
  case SWAT3_SA_FLASHBANG:
    *gain = 0.92f;
    if (e->message[0] && str_icontains_ci(e->message, "csg"))
      return clip(a, "SW_hits.ExploGrenCS1");
    if (e->message[0] && str_icontains_ci(e->message, "sting"))
      return clip(a, "SW_hits.ExploGrenSting1S");
    return clip(a, "SW_hits.ExploGrenFlashbang1S");
  case SWAT3_SA_DOOR:
    *gain = 0.78f;
    if (!strcmp(e->message, "@DOOR:cantopen"))
      return clip(a, "SW_objects.DoorLocked1");
    if (!strcmp(e->message, "@DOOR:close"))
      return clip(a, (rot & 1u) ? "SW_objects.DoorClosed_Wood2" : "SW_objects.DoorClosed_Wood1");
    return clip(a, (rot & 1u) ? "SW_objects.DoorOpening_Wood2" : "SW_objects.DoorOpening_Wood1");
  case SWAT3_SA_FOOTSTEP_RUN:
  case SWAT3_SA_FOOTSTEP_STEALTH: {
    if (e->message[0]) {
      if (!SDL_strncasecmp(e->message, "MagOut_", 7u))
        return clip(a, "SW_weapons.M4A1_MagOut1");
      if (!SDL_strncasecmp(e->message, "MagIn_", 6u))
        return clip(a, "SW_weapons.M4A1_MagIn1");
      if (!SDL_strncasecmp(e->message, "Rack_", 5u) || !SDL_strncasecmp(e->message, "Bolt", 4u))
        return clip(a, "SW_weapons.M4A1_BoltClosed1");
      if (!SDL_strncasecmp(e->message, "NoAmmo", 6u))
        return clip(a, "SW_weapons.M4A1_EmptyFired1");
      const struct swat3_pcm *msg_pcm = clip(a, e->message);
      if (msg_pcm) return msg_pcm;
    }
    enum swat3_mat_class mat = swat3_sim_floor_material(sim, e->pos);
    *gain = (e->kind == SWAT3_SA_FOOTSTEP_RUN) ? 0.65f : 0.30f;
    char s4foot[64];
    if (mat == SWAT3_MAT_CARPET)
      snprintf(s4foot, sizeof s4foot, "SW_feet.ft_car_pc%u", (rot % 5u) + 1u);
    else if (mat == SWAT3_MAT_MUD || mat == SWAT3_MAT_GRAVEL || mat == SWAT3_MAT_BRICK)
      snprintf(s4foot, sizeof s4foot, "SW_feet.ft_dir_pc%u", (rot % 5u) + 1u);
    else
      snprintf(s4foot, sizeof s4foot, "SW_feet.ft_dir_scuff%u", (rot % 6u) + 1u);
    const struct swat3_pcm *pcm = clip(a, s4foot);
    return pcm ? pcm : clip(a, "SW_feet.ft_hwo_pc3");
  }
  case SWAT3_SA_SHOUT: {
    *gain = 0.88f;
    if (strncmp(e->message, "@S4VO:", 6) == 0) {
      char folder[32] = "", ev[48] = "";
      if (sscanf(e->message + 6, "%31[^:]:%47s", folder, ev) == 2) {
        int npc_idx = (e->weapon >= 0 && e->weapon < SWAT3_MAX_NPCS) ? e->weapon : -1;
        int urgent = (!strcmp(ev, "ReactedDown") || !strcmp(ev, "AnnouncedRestrained"));
        if (npc_idx >= 0 && !urgent && a->tick < a->npc_voice_cd[npc_idx])
          return NULL;
        const struct swat3_pcm *pcm = s4_pick_voice_clip(
            a, folder, ev, rot + (unsigned)(npc_idx >= 0 ? npc_idx : 0));
        if (!pcm && (!strcmp(ev, "ThreatenedHostage") || !strcmp(ev, "AnnouncedBarricade")))
          pcm = s4_pick_voice_clip(a, folder, "AnnouncedNonCompliant", rot);
        if (pcm && npc_idx >= 0)
          a->npc_voice_cd[npc_idx] = a->tick + 45u;
        return pcm;
      }
      return NULL;
    }
    if (strncmp(e->message, "@SHOUT:", 7) == 0) {
      int slot = atoi(e->message + 7);
      const char *folder = "TeamLead";
      if (slot == 1) folder = "OfficerRedOne";
      else if (slot == 2) folder = "OfficerRedTwo";
      else if (slot == 3) folder = "OfficerBlueOne";
      else if (slot == 4) folder = "OfficerBlueTwo";
      return s4_pick_voice_clip(a, folder, "CommandGeneralArrestThem", rot);
    }
    return s4_pick_voice_clip(a, "TeamLead", "CommandGeneralArrestThem", rot);
  }
  case SWAT3_SA_RADIO: {
    const char *m = e->message;
    if (strncmp(m, "@SFX:", 5) == 0) {
      if (!SDL_strncasecmp(m + 5, "MagOut_", 7u)) return clip(a, "SW_weapons.M4A1_MagOut1");
      if (!SDL_strncasecmp(m + 5, "MagIn_", 6u))  return clip(a, "SW_weapons.M4A1_MagIn1");
      if (!SDL_strncasecmp(m + 5, "Rack_", 5u))   return clip(a, "SW_weapons.M4A1_BoltClosed1");
      if (!SDL_strncasecmp(m + 5, "NoAmmo", 6u))  return clip(a, "SW_weapons.M4A1_EmptyFired1");
      if (!SDL_strcasecmp(m + 5, "cuff"))         return clip(a, "SW_weapons.Handcuffs_cuffing1");
    } else if (strncmp(m, "@DLG:", 5) != 0 && strncmp(m, "@SWAT4:", 7) != 0) {
      const char *folder = "TeamLead";
      const char *ev = NULL;
      if (strncmp(m, "TOC:", 4) == 0 || strncmp(m, "TOC ", 4) == 0) {
        folder = "TOC";
        if (str_icontains_ci(m, "bomb") || str_icontains_ci(m, "device") || str_icontains_ci(m, "disarm"))
          ev = "AllBombsDisarmed";
        else if (str_icontains_ci(m, "officer"))
          ev = "RepliedOfficerDown";
        else if (str_icontains_ci(m, "hostage") || str_icontains_ci(m, "civilian"))
          ev = str_icontains_ci(m, "injur") ? "RepliedInjHostageReported" : "RepliedHostageReported";
        else if (str_icontains_ci(m, "suspect"))
          ev = str_icontains_ci(m, "injur") ? "RepliedInjSuspectReported" : "RepliedSuspectReported";
        else if (str_icontains_ci(m, "fail"))
          ev = "MissionCompletedFailure";
        else if (str_icontains_ci(m, "complete") || str_icontains_ci(m, "success"))
          ev = "MissionCompletedSuccess";
        else if (str_icontains_ci(m, "Entry authorized"))
          ev = "RepliedMissionStart";
        else
          ev = "ContactedEntryTeam";
      } else if (strncmp(m, "Red 1:", 6) == 0 || strncmp(m, "Red 2:", 6) == 0 ||
                 strncmp(m, "Blue 1:", 7) == 0 || strncmp(m, "Blue 2:", 7) == 0 ||
                 strncmp(m, "Red ", 4) == 0 || strncmp(m, "Blue ", 5) == 0) {
        if (strncmp(m, "Red 2:", 6) == 0) folder = "OfficerRedTwo";
        else if (strncmp(m, "Blue 2:", 7) == 0) folder = "OfficerBlueTwo";
        else if (strncmp(m, "Blue 1:", 7) == 0 || strncmp(m, "Blue ", 5) == 0) folder = "OfficerBlueOne";
        else folder = "OfficerRedOne";
        if (str_icontains_ci(m, "fall in")) ev = "RepliedFallIn";
        else if (str_icontains_ci(m, "move")) ev = "RepliedMoveTo";
        else if (str_icontains_ci(m, "Suspect down")) ev = "ReportedDeadSuspect";
        else if (str_icontains_ci(m, "Civilian safe") || str_icontains_ci(m, "civilian"))
          ev = "ReportedCivilianSecured";
        else if (str_icontains_ci(m, "cuffed") || str_icontains_ci(m, "restrained") ||
                 str_icontains_ci(m, "secured"))
          ev = "ReportedSuspectSecured";
        else if (str_icontains_ci(m, "clear")) ev = "AnnouncedClear";
        else if (str_icontains_ci(m, "copy")) ev = "CommandResponseCopyThat";
        else ev = "CommandResponseRoger";
      } else {
        if (str_icontains_ci(m, "fall in"))               ev = "OrderedFallIn";
        else if (str_icontains_ci(m, "move and clear"))   ev = "OrderedMoveNClear";
        else if (str_icontains_ci(m, "open and clear"))   ev = "OrderedBreachNMakeEntry";
        else if (str_icontains_ci(m, "bang and clear"))   ev = "OrderedBangNClear";
        else if (str_icontains_ci(m, "gas and clear"))    ev = "OrderedGasnClear";
        else if (str_icontains_ci(m, "hold and cover"))   ev = "OrderedCover";
        else if (str_icontains_ci(m, "restrain"))         ev = "OrderedRestrain_suspect";
        else if (str_icontains_ci(m, "Suspect down"))     ev = "ReportedDeadSuspect";
        else if (str_icontains_ci(m, "cuffed") || str_icontains_ci(m, "restrained"))
                                                          ev = "ReportedSuspectSecured";
        else if (str_icontains_ci(m, "Civilian safe"))    ev = "ReportedCivilianSecured";
        else if (str_icontains_ci(m, "10-David is down") || str_icontains_ci(m, "Officer down"))
                                                          ev = "ReportedOfficerDownToTOC";
        else if (str_icontains_ci(m, "Hands up") || str_icontains_ci(m, "Drop your"))
                                                          ev = "CommandGeneralArrestThem";
      }
      if (ev) {
        *gain = 0.85f;
        const struct swat3_pcm *pcm = s4_pick_voice_clip(a, folder, ev, rot);
        if (pcm) return pcm;
      }
    }
    break;
  }
  default:
    break;
  }
  return NULL;
}

static const struct swat3_pcm *s3_pick_npc_clip(struct swat3_audio *a, const char *actor,
                                                 const char *verb, int stealth, unsigned rot)
{
  if (!a || !actor || !*actor || !verb || !*verb)
    return NULL;
  const struct swat3_dialog *tables[] = { &a->mission_dialog, &a->shared_dialog, &a->dialog };
  static const char *const k_rands[3] = { "RANDOM_1", "RANDOM_2", "RANDOM_3" };
  const char *vars[7] = {
    k_rands[rot % 3u], k_rands[(rot + 1u) % 3u], k_rands[(rot + 2u) % 3u],
    "RANDOM", stealth ? "STEALTH" : "DYNAMIC", "ALL", "ARMED"
  };
  for (size_t vi = 0; vi < sizeof vars / sizeof vars[0]; vi++) {
    for (size_t t = 0; t < sizeof tables / sizeof tables[0]; t++) {
      for (size_t i = 0; i < tables[t]->count; i++) {
        const struct swat3_dialog_cue *cue = &tables[t]->cues[i];
        if (swat3_dialog_matches(cue, actor, verb, vars[vi])) {
          const struct swat3_pcm *pcm = clip(a, cue->wave);
          if (pcm) return pcm;
        }
      }
    }
  }
  const char *waves[16];
  size_t nwaves = 0u;
  for (size_t t = 0; t < sizeof tables / sizeof tables[0] && nwaves < 16u; t++) {
    for (size_t i = 0; i < tables[t]->count && nwaves < 16u; i++) {
      const struct swat3_dialog_cue *cue = &tables[t]->cues[i];
      if (SDL_strcasecmp(cue->noun, actor) == 0 && SDL_strcasecmp(cue->verb, verb) == 0)
        waves[nwaves++] = cue->wave;
    }
  }
  for (size_t k = 0; k < nwaves; k++) {
    const struct swat3_pcm *pcm = clip(a, waves[(rot + k) % nwaves]);
    if (pcm) return pcm;
  }
  return NULL;
}

static const struct swat3_pcm *event_clip(struct swat3_audio *a, const struct swat3_sim *sim,
                                          const struct audio_event *e, int stealth, float *gain)
{
  if ((sim->swat4.flags & SWAT4_SIM_ACTIVE) != 0u && a->s4_root[0]) {
    const struct swat3_pcm *s4pcm = s4_event_clip(a, sim, e, stealth, gain);
    if (s4pcm)
      return s4pcm;
    *gain = 1.0f;
  }
  switch (e->kind) {
  case SWAT3_SA_GUNSHOT_UNSUPPRESSED:
  case SWAT3_SA_GUNSHOT_SUPPRESSED: {
    const struct swat3_weapon *gun = (e->weapon >= 0) ?
        swat3_weapon_get(&sim->weapons, (swat3_weapon_id)e->weapon) : NULL;
    if (e->message[0]) {
      const struct swat3_pcm *pcm = resolve_sound_clip(a, e->message, gain);
      if (pcm || *gain == 0.f)
        return pcm;
    } else if (gun && gun->shot[0][0] &&
               (e->kind == SWAT3_SA_GUNSHOT_UNSUPPRESSED || gun->suppressed)) {
      const struct swat3_pcm *pcm = resolve_sound_clip(a, gun->shot[0], gain);
      if (pcm || *gain == 0.f)
        return pcm;
    }
    if (a->s4_root[0] && gun) {
      const struct swat3_pcm *pcm = s4_weapon_fire_clip(
          a, gun, e->kind == SWAT3_SA_GUNSHOT_SUPPRESSED,
          a->next_dialog_variant++, gain);
      if (pcm)
        return pcm;
    }
    if (gun) {
      const char *fallback_key = NULL;
      const char *gk = gun->key;
      if (e->kind == SWAT3_SA_GUNSHOT_SUPPRESSED || gun->suppressed)
        fallback_key = str_icontains_ci(gk, "m4") ? "Gunshot_M4SUP"
                     : (str_icontains_ci(gk, "mk23") ? "Gunshot_Mark23SUP" : "Gunshot_MP5_SUP");
      else if (gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS)
        fallback_key = "Gunshot_BenelliM1";
      else if (str_icontains_ci(gk, "mp5"))
        fallback_key = "Gunshot_MP5";
      else if (str_icontains_ci(gk, "ump"))
        fallback_key = "Gunshot_UMP45";
      else if (str_icontains_ci(gk, "ak"))
        fallback_key = "Gunshot_AK47";
      else if (str_icontains_ci(gk, "g36"))
        fallback_key = "Gunshot_G36";
      else if (str_icontains_ci(gk, "glock") || str_icontains_ci(gk, "9mm") ||
               str_icontains_ci(gk, "m9") || str_icontains_ci(gk, "cz75"))
        fallback_key = "Gunshot_GLOCK";
      else if (gun->gun_class == SWAT3_GUN_PISTOL)
        fallback_key = "Gunshot_Colt45";
      if (fallback_key) {
        const struct swat3_pcm *pcm = resolve_sound_clip(a, fallback_key, gain);
        if (pcm || *gain == 0.f)
          return pcm;
      }
    }
    return clip(a, e->kind == SWAT3_SA_GUNSHOT_SUPPRESSED
                   ? "Gunshot_MP5_SUP" : "Gunshot_AR15");
  }
  case SWAT3_SA_BREACH_C2: {
    if (e->message[0]) {
      const struct swat3_pcm *pcm = resolve_sound_clip(a, e->message, gain);
      if (pcm || *gain == 0.f)
        return pcm;
    }
    int muted = 0;
    const struct swat3_pcm *pcm = resolve_table_clip(a, "Semtex", gain, &muted);
    if (pcm || muted)
      return pcm;
    return clip(a, "Gunshot_Semtex");
  }
  case SWAT3_SA_FLASHBANG: {
    if (e->message[0]) {
      const struct swat3_pcm *pcm = resolve_sound_clip(a, e->message, gain);
      if (pcm || *gain == 0.f)
        return pcm;
    }
    int muted = 0;
    const struct swat3_pcm *pcm = resolve_table_clip(a, "fb_explode", gain, &muted);
    if (pcm || muted)
      return pcm;
    return clip(a, "Gunshot_Flashbang");
  }
  case SWAT3_SA_DOOR: {
    const int closing = !strcmp(e->message, "@DOOR:close");
    const char *suffix = "startopening";
    if (!strcmp(e->message, "@DOOR:cantopen"))
      suffix = "cantopen";
    else if (closing)
      suffix = "startclosing";
    else if (e->message[0] && strncmp(e->message, "@DOOR:", 6u) != 0)
      return resolve_sound_clip(a, e->message, gain);
    const char *dtype = swat3_sim_door_sound_type(sim, e->pos);
    if (dtype && *dtype) {
      char key[72];
      snprintf(key, sizeof key, "%.48s_%s", dtype, suffix);
      const struct swat3_pcm *pcm = resolve_sound_clip(a, key, gain);
      if (pcm || *gain == 0.f)
        return pcm;
      if (closing) {
        snprintf(key, sizeof key, "%.48s_stopclosing", dtype);
        pcm = resolve_sound_clip(a, key, gain);
        if (pcm || *gain == 0.f)
          return pcm;
      }
    }
    return clip(a, closing ? "Structural_FrontDoorClose_1" : "Structural_FrontDoorOpen_1");
  }
  case SWAT3_SA_FOOTSTEP_RUN:
  case SWAT3_SA_FOOTSTEP_STEALTH:
    if (e->message[0])
      return sfx_message_clip(a, e->message, gain);
    return footstep_clip(a, swat3_sim_floor_material(sim, e->pos),
                         e->kind == SWAT3_SA_FOOTSTEP_RUN, gain);
  case SWAT3_SA_SHOUT: {
    *gain = 0.90f;
    if (strncmp(e->message, "@NPC3:", 6) == 0) {
      char cls[8] = "", verb[32] = "";
      if (sscanf(e->message + 6, "%7[^:]:%31s", cls, verb) == 2) {
        int npc_idx = (e->weapon >= 0 && e->weapon < SWAT3_MAX_NPCS) ? e->weapon : -1;
        int urgent = (!strcmp(verb, "DOWN") || !strcmp(verb, "OFFICER_DOWN") ||
                      !strcmp(verb, "RESTRAIN"));
        if (npc_idx >= 0 && !urgent && a->tick < a->npc_voice_cd[npc_idx])
          return NULL;
        const char *verbs[5] = { verb, NULL, NULL, NULL, NULL };
        size_t nv = 1u;
        if (!strcmp(verb, "NO_COMPLY"))      { verbs[1] = "ATTACK"; verbs[2] = "ENCOUNTER"; nv = 3u; }
        else if (!strcmp(verb, "SURRENDER")) { verbs[1] = "COMPLY_1"; verbs[2] = "COMPLY_2"; verbs[3] = "COMPLY_3"; nv = 4u; }
        else if (!strcmp(verb, "FLEE") || !strcmp(verb, "HIDE"))
                                             { verbs[1] = "ENCOUNTER"; verbs[2] = "NO_COMPLY"; nv = 3u; }
        else if (!strcmp(verb, "SHOT"))      { verbs[1] = "DOWN"; verbs[2] = "ATTACK"; nv = 3u; }
        else if (!strcmp(verb, "RESTRAIN"))  { verbs[1] = "COMPLY_1"; verbs[2] = "SURRENDER"; nv = 3u; }
        const char *actors[4] = { cls, NULL, NULL, NULL };
        size_t na = 1u;
        if (strcmp(cls, "TAC") != 0) {
          if (cls[1] == 'H') { actors[1] = (cls[0] == 'F') ? "FH1" : "MH1"; actors[2] = "MH2"; na = 3u; }
          else               { actors[1] = "BG1"; actors[2] = "BG2"; na = 3u; }
        }
        for (size_t ai = 0; ai < na; ai++) {
          for (size_t vi = 0; vi < nv; vi++) {
            const struct swat3_pcm *pcm = s3_pick_npc_clip(
                a, actors[ai], verbs[vi], stealth, a->next_dialog_variant++);
            if (pcm) {
              if (npc_idx >= 0)
                a->npc_voice_cd[npc_idx] = a->tick + 45u;
              return pcm;
            }
          }
        }
      }
      return NULL;
    }
    if (strncmp(e->message, "@SHOUT:", 7) == 0) {
      int slot = atoi(e->message + 7);
      const char *actor = (slot == 1) ? "RED_TEAM1"
                        : (slot == 2) ? "RED_TEAM2"
                        : (slot == 3) ? "BLUE_TEAM1"
                        : (slot == 4) ? "BLUE_TEAM2" : "PLAYER";
      const struct swat3_pcm *pcm = dialog(a, actor, "SUS_COMPLY_1", stealth);
      if (!pcm && (slot == 1 || slot == 2))
        pcm = dialog(a, "RED_TEAM", "SUS_COMPLY_1", stealth);
      else if (!pcm && (slot == 3 || slot == 4))
        pcm = dialog(a, "BLUE_TEAM", "SUS_COMPLY_1", stealth);
      return pcm ? pcm : dialog(a, "PLAYER", "SUS_COMPLY_1", stealth);
    }
    return dialog(a, "PLAYER", "SUS_COMPLY_1", stealth);
  }
  case SWAT3_SA_RADIO: {
    const char *m = e->message;
    if (strncmp(m, "@SWAT4:", 7) == 0) {
      (void)swat3_audio_swat4_conversation(a, m + 7);
      return NULL;
    }
    if (strncmp(m, "@SFX:", 5) == 0)
      return sfx_message_clip(a, m + 5, gain);
    if (strncmp(m, "@DLG:", 5) == 0) {
      char noun[32] = "", verb[32] = "", var[32] = "";
      if (sscanf(m + 5, "%31[^:]:%31[^:]:%31s", noun, verb, var) == 3) {
        const uint8_t prio = dlg_priority(verb);
        static const char *const rand_names[3] = {"RANDOM_1", "RANDOM_2", "RANDOM_3"};
        const unsigned rot = a->next_dialog_variant++ % 3u;
        const char *star_vars[5] = {
          stealth ? "STEALTH" : "DYNAMIC", "ALL",
          rand_names[rot], rand_names[(rot + 1u) % 3u], rand_names[(rot + 2u) % 3u]
        };
        const char *exact_vars[2] = {var, "ALL"};
        const int is_star = strcmp(var, "*") == 0;
        const char *const *vars = is_star ? star_vars : exact_vars;
        const size_t nvars = is_star ? 5u : 2u;
        size_t queued = queue_variants_opts(a, noun, verb, vars, nvars, 0, 0, 1, prio, e->pos);
        if (!queued && (!strcmp(noun, "RED_TEAM1") || !strcmp(noun, "RED_TEAM2")))
          queued = queue_variants_opts(a, "RED_TEAM", verb, vars, nvars, 0, 0, 1, prio, e->pos);
        else if (!queued && (!strcmp(noun, "BLUE_TEAM1") || !strcmp(noun, "BLUE_TEAM2")))
          queued = queue_variants_opts(a, "BLUE_TEAM", verb, vars, nvars, 0, 0, 1, prio, e->pos);
        if (!queued && strcmp(noun, "ELEMENT") != 0 && strlen(noun) != 3u)
          (void)queue_variants_opts(a, "ELEMENT", verb, vars, nvars, 0, 0, 1, prio, e->pos);
      }
      return NULL;
    }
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
    if (key) {
      const char *const variants[] = {stealth ? "STEALTH" : "DYNAMIC", "ALL", "ARMED"};
      const uint8_t prio = dlg_priority(key);
      if (a->shared_dialog.count)
        (void)queue_variants_opts(a, actor, key, variants, 3, 0, 0, 1, prio, e->pos);
      else
        for (size_t v = 0; v < 3; v++)
          if (queue_variants_opts(a, actor, key, &variants[v], 1, 0, 0, 1, prio, e->pos))
            break;
    }
    return NULL;
  }
  }
  return NULL;
}

static void reset_audio_scene(struct swat3_audio *a, const struct swat3_sim *sim,
                              int playing, int restoring);

void swat3_audio_prewarm_mission(struct swat3_audio *a, const struct swat3_sim *sim, int playing)
{
  if (!playing || !a || !sim || (!a->vfs && !a->s4_root[0])) return;
  if (a->prewarm_ready && a->playing && a->prewarm_mission == sim->current_mission &&
      a->prewarm_generation == sim->scene_generation) return;
  if (!a->playing || a->mission != sim->current_mission ||
      a->scene_generation != sim->scene_generation)
    reset_audio_scene(a, sim, 1, 0);

  lock(a);
  a->prewarm_ready = 0;
  for (size_t i = 0; i < a->nclips; i++) {
    if (a->clips[i].pcm.samples && evictable(a, i)) evict(a, i);
    else if (a->clips[i].pcm.samples) {
      a->clips[i].warmed = 0;
    }
  }
  while (a->nclips && !a->clips[a->nclips - 1].pcm.samples) a->nclips--;
  unlock(a);

  const struct swat3_audio_dialog_stats stats = a->dialog_stats;
  const int sound_variant = a->next_sound_variant;
  const unsigned dialog_variant = a->next_dialog_variant;
  a->prewarming = 1;
  a->prewarm_attempts = 0;
  const struct swat3_kit *kits[SWAT3_MAX_NPCS + 1];
  size_t nkits = 0;
  kits[nkits++] = &sim->player.kit;
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++)
    if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER)
      kits[nkits++] = &sim->npcs[i].kit;
  for (size_t i = 0; i < nkits; i++) {
    const swat3_weapon_id ids[] = { kits[i]->active_wpn, kits[i]->primary_wpn, kits[i]->sidearm };
    for (size_t j = 0; j < sizeof ids / sizeof ids[0]; j++) {
      const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, ids[j]);
      if (!gun) continue;
      float gain = 1.f;
      struct audio_event e = {0};
      e.kind = gun->suppressed ? SWAT3_SA_GUNSHOT_SUPPRESSED : SWAT3_SA_GUNSHOT_UNSUPPRESSED;
      e.weapon = ids[j];
      (void)event_clip(a, sim, &e, 0, &gain);
      for (size_t k = 0; k < 2; k++) { gain = 1.f; (void)resolve_sound_clip(a, gun->shot[k], &gain); }
      gain = 1.f; (void)sfx_message_clip(a, gun->dry[0] ? gun->dry :
          (gun->gun_class == SWAT3_GUN_PISTOL ? "NoAmmo_Pistol" :
           gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS ? "NoAmmo_Shotgun" : "NoAmmo_Rifle"), &gain);
      const char *prefixes[] = {"MagOut_", "MagIn_", "Rack_"};
      for (size_t k = 0; k < 3; k++) {
        char key[64];
        snprintf(key, sizeof key, "%s%.50s", prefixes[k], gun->key);
        gain = 1.f; (void)sfx_message_clip(a, key, &gain);
      }
    }
  }
  const char *keys[] = {"shell_bounce*", "sgshell_bounce*", "Semtex", "fb_explode",
    "bullet_glass*", "bullet_metal*", "ric*", "Gunshot_Semtex", "Gunshot_Flashbang",
    "Structural_FrontDoorOpen_1", "Structural_FrontDoorClose_1", "Load_1187", "Magin_Benelli",
    "SW_hits.ExploC2Charge1S", "SW_hits.ExploGrenCS1", "SW_hits.ExploGrenSting1S",
    "SW_hits.ExploGrenFlashbang1S", "SW_objects.DoorLocked1", "SW_objects.DoorClosed_Wood1",
    "SW_objects.DoorClosed_Wood2", "SW_objects.DoorOpening_Wood1", "SW_objects.DoorOpening_Wood2",
    "SW_weapons.M4A1_MagOut1", "SW_weapons.M4A1_MagIn1", "SW_weapons.M4A1_BoltClosed1",
    "SW_weapons.M4A1_EmptyFired1", "SW_feet.ft_hwo_pc3"};
  for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
    float gain = 1.f; (void)resolve_sound_clip(a, keys[i], &gain);
  }
  for (int mat = SWAT3_MAT_DEFAULT; mat <= SWAT3_MAT_STEEL; mat++)
    for (int run = 0; run < 2; run++) {
      float gain = 1.f; (void)footstep_clip(a, (enum swat3_mat_class)mat, run, &gain);
    }
  const struct swat3_dialog *tables[] = {&a->mission_dialog, &a->shared_dialog, &a->dialog};
  for (size_t t = 0; t < sizeof tables / sizeof tables[0]; t++)
    for (size_t i = 0; i < tables[t]->count; i++) {
      const struct swat3_dialog_cue *cue = &tables[t]->cues[i];
      if (str_icontains_ci(cue->noun, "TOC") || str_icontains_ci(cue->noun, "ELEMENT") ||
          str_icontains_ci(cue->verb, "COMPLY")) (void)clip(a, cue->wave);
    }
  a->next_sound_variant = sound_variant;
  a->next_dialog_variant = dialog_variant;
  a->dialog_stats = stats;
  a->prewarming = 0;
  a->prewarm_ready = 1;
  a->prewarm_mission = sim->current_mission;
  a->prewarm_generation = sim->scene_generation;
}

static void reset_audio_scene(struct swat3_audio *a, const struct swat3_sim *sim,
                              int playing, int restoring)
{
  for(size_t i=0;i<a->dialog.count;i++)a->dialog.cues[i].failed=0;
  for(size_t i=0;i<a->shared_dialog.count;i++)a->shared_dialog.cues[i].failed=0;
  for(size_t i=0;i<a->s4_dialog.count;i++)a->s4_dialog.cues[i].failed=0;
  lock(a);
  swat3_music_reset(&a->music);
  swat3_sa_init(&a->mixer); a->nradio = 0; a->radio_voice = -1; a->radio_actor_npc = -1;
  a->has_completed=0;memset(&a->completed,0,sizeof a->completed);
  unlock(a);
  a->prewarm_ready = 0;
  for (size_t i = 0; i < a->nclips; i++)
    swat3_fmt_free_pcm(&a->clips[i].pcm);
  swat3_fmt_free_pcm(&a->radio_pcm);
  a->nclips = 0; a->cached_samples = 0; a->nambient = 0;
  memset(a->npc_voice_cd, 0, sizeof a->npc_voice_cd);
  free_audio_sound_tables(a);
  a->next_sound_variant = 0;
  a->next_dialog_variant = 0;
  a->combat_music_until = 0;
  a->nnegative=0;a->negative_next=0;a->radio_retry=0;a->radio_attempts=0;
  a->npending_shells = 0;
  snprintf(a->map,sizeof a->map,"%s",sim->current_mission<sim->nmissions?sim->missions[sim->current_mission].map_name:"");
  if (playing) {load_mission_dialog(a, sim, restoring);load_ambient(a, sim);}
  else {
    swat3_dialog_free(&a->mission_dialog);free(a->triggers);a->triggers=NULL;a->ntriggers=0;
    clear_scene_sprite_states(a);
    memset(&a->dialog_stats,0,sizeof a->dialog_stats);a->caption[0]=0;
  }
  a->scene_signature_ready = 0;
  a->playing = playing;
  a->mission = sim->current_mission;
  a->scene_generation = sim->scene_generation;
  a->tick = sim->tick;
}

static size_t checkpoint_size(uint32_t count)
{
  return offsetof(struct swat3_scene_checkpoint, entries) +
         (size_t)count * sizeof(struct swat3_scene_checkpoint_entry);
}

size_t swat3_audio_export_scene(struct swat3_audio *a, const struct swat3_sim *sim,
                                struct swat3_scene_checkpoint *out)
{
  if (!a || !sim || !out) return 0;
  if (!a->playing || a->mission != sim->current_mission || a->tick != sim->tick ||
      a->scene_generation != sim->scene_generation)
    reset_audio_scene(a, sim, 1, 0);

  if (!a->scene_signature_ready) {
    a->scene_signature = checkpoint_scene_signature(&sim->scn);
    a->scene_signature_ready = 1;
  }
  out->scene_signature = a->scene_signature;
  out->tick = sim->tick;
  out->ntriggers = (uint32_t)a->ntriggers;
  uint32_t count = 0;
  for (size_t i = 0; i < a->ntriggers; i++) {
    const struct dialog_trigger *t = &a->triggers[i];
    out->entries[count++] = (struct swat3_scene_checkpoint_entry){
      .tick = t->due, .entity = (uint16_t)t->entity, .source = (uint16_t)t->activation,
      .state = (uint8_t)(t->state | (t->inside << 2) | (t->switch_on << 3))
    };
  }
  for (uint32_t i = 0; i < a->nsprite_states; i++) {
    const struct swat3_scene_sprite_state *s = &a->sprite_states[i];
    if (!s->target) continue;
    out->entries[count++] = (struct swat3_scene_checkpoint_entry){
      .tick = s->changed_tick, .entity = (uint16_t)i, .source = s->replacement_source,
      .offset = s->replacement_offset, .length = s->replacement_len, .state = s->visible
    };
  }
  out->nsprites = count - out->ntriggers;
  return checkpoint_size(count);
}

static const char *checkpoint_sprite_id(const struct swat3_scn *scene,
                                         const struct swat3_scene_checkpoint_entry *entry)
{
  const uint32_t entity = entry->source & SOURCE_ENTITY_MASK;
  if (entity >= scene->nentities) return NULL;
  const char *key = entry->source & SECOND_TARGET ? "Target2" : "Target";
  const char *base = swat3_scn_ent_get(&scene->entities[entity], key);
  if (!base) return NULL;
  const size_t size = strlen(base);
  if (entry->offset > size || entry->length > size - entry->offset)
    return NULL;
  const char *id = base + entry->offset;
  return sprite_replacement_id(id, entry->length) ? id : NULL;
}

static int checkpoint_entries_valid(const struct swat3_audio *a, const struct swat3_sim *sim,
                                     const struct swat3_scene_checkpoint *in)
{
  const uint32_t nentities = a->vfs && sim->current_mission < sim->nmissions &&
                             sim->scn.nentities <= SWAT3_SCENE_MAX_ENTITIES
                             ? sim->scn.nentities : 0;
  uint32_t triggers = 0, sprites = 0;
  for (uint32_t i = 0; i < nentities; i++) {
    const enum checkpoint_entity kind = checkpoint_entity_kind(&sim->scn.entities[i]);
    if (kind == CHECKPOINT_NONE) continue;
    if (kind == CHECKPOINT_SPRITE) {
      if (sprites >= in->nsprites) return 0;
      const struct swat3_scene_checkpoint_entry *e = &in->entries[in->ntriggers + sprites++];
      if (e->entity != i || e->state > 1 || e->tick > sim->tick)
        return 0;
      if (e->length ? !checkpoint_sprite_id(&sim->scn, e) : (e->source || e->offset || e->tick))
        return 0;
    } else {
      if (triggers >= in->ntriggers) return 0;
      const struct swat3_scene_checkpoint_entry *e = &in->entries[triggers++];
      if (e->entity != i || e->length || e->offset || e->state > 15 ||
          (kind != CHECKPOINT_SWITCH && (e->state & 8)) ||
          (e->source && e->source != SWAT3_AUDIO_SHOT && e->source != SWAT3_AUDIO_USE &&
           e->source != SWAT3_AUDIO_TOOLKIT))
        return 0;
    }
  }
  return triggers == in->ntriggers && sprites == in->nsprites;
}

int swat3_audio_import_scene(struct swat3_audio *a, const struct swat3_sim *sim,
                             const struct swat3_scene_checkpoint *in, size_t length)
{
  if (!a || !sim || !in || length < checkpoint_size(0) ||
      in->ntriggers > SWAT3_SCENE_MAX_ENTITIES ||
      in->nsprites > SWAT3_SCENE_MAX_ENTITIES - in->ntriggers ||
      length != checkpoint_size(in->ntriggers + in->nsprites) ||
      in->tick != sim->tick || in->scene_signature != checkpoint_scene_signature(&sim->scn) ||
      !checkpoint_entries_valid(a, sim, in))
    return -1;

  /* Clear events queued by the previous local session or by simulation
   * import. Pending trigger firings are restored from the host below. */
  a->nevents = 0;
  reset_audio_scene(a, sim, 1, 1);
  if (a->ntriggers != in->ntriggers || (in->nsprites && !a->sprite_states))
    return -1;
  a->scene_signature = in->scene_signature;
  a->scene_signature_ready = 1;
  for (uint32_t i = 0; i < in->ntriggers; i++) {
    struct dialog_trigger *t = &a->triggers[i];
    const struct swat3_scene_checkpoint_entry *e = &in->entries[i];
    t->due = e->tick;
    t->activation = e->source;
    t->state = e->state & 3;
    t->inside = (e->state >> 2) & 1;
    t->switch_on = (e->state >> 3) & 1;
  }
  for (uint32_t i = 0; i < in->nsprites; i++) {
    const struct swat3_scene_checkpoint_entry *e = &in->entries[in->ntriggers + i];
    struct swat3_scene_sprite_state *s = &a->sprite_states[e->entity];
    s->visible = e->state;
    s->changed_tick = e->tick;
    s->replacement_source = e->source;
    s->replacement_offset = e->offset;
    s->replacement_len = e->length;
    if (e->length) s->replacement = checkpoint_sprite_id(&sim->scn, e);
  }
  return 0;
}

static int gun_ejects_casing(const struct swat3_weapon *gun)
{
  if (!gun)
    return 1;
  const char *k = gun->key;
  const char *n = gun->name;
  return !str_icontains_ci(k, "taser") && !str_icontains_ci(n, "taser") &&
         !str_icontains_ci(k, "pepper") && !str_icontains_ci(n, "pepper") &&
         !str_icontains_ci(k, "paint") && !str_icontains_ci(n, "paint") &&
         !str_icontains_ci(k, "pb_") && !str_icontains_ci(k, "rocket") &&
         !str_icontains_ci(k, "hk69") && !str_icontains_ci(k, "cs");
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
  int changed = playing != a->playing || sim->current_mission != a->mission ||
                sim->scene_generation != a->scene_generation || sim->tick < a->tick;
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
  if (changed) reset_audio_scene(a, sim, playing, 0);
  if (playing) {
    for (size_t i = 0; i < a->nevents; i++) {
      enum swat3_sa_event_kind k = a->events[i].kind;
      if (k == SWAT3_SA_GUNSHOT_UNSUPPRESSED || k == SWAT3_SA_GUNSHOT_SUPPRESSED ||
          k == SWAT3_SA_BREACH_C2 || k == SWAT3_SA_FLASHBANG) {
        a->combat_music_until = sim->tick + 15u * SWAT3_TICK_RATE_HZ;
        break;
      }
    }
    if (a->has_sound_tables || a->global_sounds.nrows) {
      for (size_t i = 0; i < a->nevents && a->npending_shells < EVENT_CAP; i++) {
        enum swat3_sa_event_kind k = a->events[i].kind;
        if (k != SWAT3_SA_GUNSHOT_UNSUPPRESSED && k != SWAT3_SA_GUNSHOT_SUPPRESSED)
          continue;
        const struct swat3_weapon *gun = (a->events[i].weapon >= 0)
            ? swat3_weapon_get(&sim->weapons, (swat3_weapon_id)a->events[i].weapon)
            : NULL;
        if (!gun_ejects_casing(gun))
          continue;
        const uint64_t delay = 10u + ((uint64_t)a->next_sound_variant++ % 5u);
        size_t slot = a->npending_shells++;
        a->pending_shells[slot].trigger_tick = sim->tick + delay;
        a->pending_shells[slot].pos = a->events[i].pos;
        a->pending_shells[slot].is_shotgun =
            (uint8_t)(gun && gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS ? 1u : 0u);
      }
    }
    update_music(a,sim,ear);
    update_dialog_triggers(a,sim,local_slot);
  }
  a->nactivations=0;
  lock(a);
  int finished=!owned_voice(a,a->radio_voice,a->radio_generation);
  unlock(a);
  if (playing && finished) finish_dialog(a);
  const struct swat3_pcm *ready[EVENT_CAP];
  float gains[EVENT_CAP];
  for (size_t i = 0; i < a->nevents; i++) {
    gains[i] = 1.f;
    ready[i] = playing ? event_clip(a, sim, &a->events[i], sim->roe_mode == SWAT3_ROE_STEALTH, &gains[i]) : NULL;
  }
  const struct swat3_pcm *shell_ready[EVENT_CAP];
  struct swat3_vec3 shell_pos[EVENT_CAP];
  float shell_gains[EVENT_CAP];
  size_t nshells_due = 0;
  if (playing && a->npending_shells > 0) {
    size_t keep = 0;
    for (size_t i = 0; i < a->npending_shells; i++) {
      if (sim->tick >= a->pending_shells[i].trigger_tick) {
        float sg = 1.0f;
        const char *skey = a->pending_shells[i].is_shotgun ? "sgshell_bounce*" : "shell_bounce*";
        const struct swat3_pcm *spcm = resolve_sound_clip(a, skey, &sg);
        if (spcm && nshells_due < EVENT_CAP) {
          shell_ready[nshells_due] = spcm;
          shell_pos[nshells_due] = a->pending_shells[i].pos;
          shell_gains[nshells_due] = sg;
          nshells_due++;
        }
      } else {
        a->pending_shells[keep++] = a->pending_shells[i];
      }
    }
    a->npending_shells = keep;
  }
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
  a->tick = sim->tick;
  if (playing) {
    int listener_cell = swat3_sa_perception_cell_at(&sim->sa, ear);
    a->mixer.eax_active_preset = listener_cell >= 0
        ? sim->sa.cells[listener_cell].eax_preset : SWAT3_EAX_GENERIC;
    update_ambient(a, &sim->sa, ear, yaw);
    for (size_t i = 0; i < a->nevents; i++) {
      if (ready[i]) {
        const int is_radio_vo = (a->events[i].kind == SWAT3_SA_RADIO &&
                                 strncmp(a->events[i].message, "@SFX:", 5) != 0) ||
                                (a->events[i].kind == SWAT3_SA_SHOUT);
        const float vol = is_radio_vo ? a->dialog_gain : a->sfx_gain;
        const int voice = swat3_sa_trigger_voice_in_world(&a->mixer, &sim->sa, ready[i],
            a->events[i].kind, a->events[i].pos, ear, yaw);
        if (voice >= 0) {
          a->mixer.voices[voice].gain_l *= gains[i] * vol;
          a->mixer.voices[voice].gain_r *= gains[i] * vol;
        }
      }
    }
    for (size_t i = 0; i < nshells_due; i++) {
      const int voice = swat3_sa_trigger_voice_in_world(&a->mixer, &sim->sa, shell_ready[i],
          SWAT3_SA_FOOTSTEP_STEALTH, shell_pos[i], ear, yaw);
      if (voice >= 0) {
        a->mixer.voices[voice].gain_l *= shell_gains[i] * a->sfx_gain;
        a->mixer.voices[voice].gain_r *= shell_gains[i] * a->sfx_gain;
      }
    }
    if (radio_ready && !owned_voice(a, a->radio_voice, a->radio_generation)) {
      struct swat3_vec3 source=ear;
      int actor_npc = -1;
      int actor=dialog_actor(a->radio[0].cue, a->radio[0].origin, sim, &source, &actor_npc);
      a->radio_voice = swat3_sa_trigger_voice_in_world(&a->mixer, &sim->sa, next_radio,
                                                       actor ? SWAT3_SA_SHOUT : SWAT3_SA_RADIO,
                                                       source, ear, yaw);
      if (a->radio_voice >= 0) {
        a->mixer.voices[a->radio_voice].gain_l *= a->dialog_gain;
        a->mixer.voices[a->radio_voice].gain_r *= a->dialog_gain;
        a->radio_generation = a->mixer.voices[a->radio_voice].generation;
        a->radio_actor_npc = actor_npc;
        a->dialog_stats.started++;
        if (actor) a->dialog_stats.actor_lines++;
        snprintf(a->caption,sizeof a->caption,"%s",a->radio[0].cue->text);
      } else {
        a->radio_actor_npc = -1;
      }
      a->completed=a->radio[0];a->has_completed=1;
      memmove(a->radio, a->radio + 1, (--a->nradio) * sizeof a->radio[0]);
      a->radio_retry=0;
      a->radio_attempts=0;
    }
    struct swat3_sa_voice *rv = owned_voice(a, a->radio_voice, a->radio_generation);
    if (rv && a->radio_actor_npc >= 0 && (size_t)a->radio_actor_npc < sim->nnpcs) {
      const struct swat3_npc *spk = &sim->npcs[a->radio_actor_npc];
      if (spk->active && spk->state != SWAT3_NPC_INCAPACITATED) {
        struct swat3_sa_hearing h;
        swat3_sa_propagate(&sim->sa, SWAT3_SA_SHOUT, spk->pos, ear, 0, &h);
        float gain = (h.perceived_db - 22.0f) / 78.0f;
        if (gain < 0.05f) gain = 0.05f;
        if (gain > 1.0f) gain = 1.0f;
        gain *= a->dialog_gain;
        float rx = sinf(yaw), rz = -cosf(yaw);
        float pan = h.arrival_dir.x * rx + h.arrival_dir.z * rz;
        if (pan < -1.0f) pan = -1.0f;
        if (pan > 1.0f) pan = 1.0f;
        rv->gain_l = gain * (0.5f * (1.0f - pan) + 0.25f);
        rv->gain_r = gain * (0.5f * (1.0f + pan) + 0.25f);
        rv->lowpass_cutoff = h.lowpass_cutoff;
        rv->reverb_send = h.reverb_mix * 0.35f;
        rv->echo = h.echo;
      }
    }
    if(!rv) {
      a->radio_actor_npc = -1;
      a->caption[0]=0;
    }
  }
  unlock(a);
  a->nevents = 0;
}

void swat3_audio_set_paused(struct swat3_audio *a, int paused)
{
  if (!a || a->paused == !!paused) return;
  lock(a);
  a->paused = !!paused;
  unlock(a);
}

static float clamp_vol_gain(int vol)
{
  if (vol <= 0) return 0.0f;
  if (vol >= 100) return 1.0f;
  return (float)vol / 100.0f;
}

void swat3_audio_set_volumes(struct swat3_audio *a, int sound_vol, int music_vol, int dialog_vol)
{
  if (!a) return;
  lock(a);
  a->sfx_gain = clamp_vol_gain(sound_vol);
  a->music_gain = clamp_vol_gain(music_vol);
  a->dialog_gain = clamp_vol_gain(dialog_vol);
  unlock(a);
}

void swat3_audio_menu(struct swat3_audio *a, int activate)
{
  if (!a || a->paused) return;
  const struct swat3_pcm *pcm = NULL;
  if (a->s4_root[0] && a->shell_swat4)
    pcm = clip(a, activate ? "SW_meta.ui_BasicButton1" : "SW_meta.ui_MouseOver1");
  if (!pcm)
    pcm = clip(a, activate ? "Click" : "Rollover");
  struct swat3_vec3 zero = {0};
  lock(a);
  int v = swat3_sa_trigger_voice(&a->mixer, pcm, SWAT3_SA_RADIO, zero, zero, 0.0f);
  if (v >= 0) {
    a->mixer.voices[v].gain_l *= a->sfx_gain;
    a->mixer.voices[v].gain_r *= a->sfx_gain;
  }
  unlock(a);
}
