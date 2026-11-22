/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Synthetic cues for game playback. No recorded source material. */
#include "asset_writer.h"
#include <math.h>

struct effect {
  const char *name;
  unsigned samples, seed;
  float peak, tone, damping, decay;
};

static const struct effect effects[] = {
  {"Gunshot_AR15", 4650, 1271, .70f, 135, .23f, 33},
  {"Gunshot_MP5", 3620, 7854, .64f, 179, .29f, 42},
  {"Gunshot_MP5_SUP", 2040, 7122, .46f, 450, .51f, 55},
  {"Gunshot_BenelliM1", 5880, 3088, .79f, 101, .19f, 27},
  {"Gunshot_Colt45", 4210, 1421, .74f, 158, .22f, 38},
  {"Gunshot_Flashbang", 3910, 1234, .72f, 274, .36f, 49},
  {"Gunshot_Semtex", 6230, 4591, .70f, 71, .15f, 24},
  {"Structural_FrontDoorOpen_1", 3060, 2780, .35f, 104, .14f, 32},
  {"Movement_HardwoodFloor_1", 2800, 9773, .47f, 117, .24f, 29},
  {"Movement_RugOverWood_1", 2360, 3109, .30f, 62, .13f, 33},
  {"Click", 850, 7692, .24f, 1120, .60f, 133},
  {"Rollover", 625, 3228, .18f, 990, .62f, 161},
};

static void render_effect(struct writer *w, const struct effect *fx)
{
  enum { RATE = 22050 };
  bytes(w, "RIFF", 4);
  u32(w, 36 + 2 * fx->samples);
  bytes(w, "WAVEfmt ", 8);
  u32(w, 16);
  u16(w, 1);
  u16(w, 1);
  u32(w, RATE);
  u32(w, 2 * RATE);
  u16(w, 2);
  u16(w, 16);
  bytes(w, "data", 4);
  u32(w, 2 * fx->samples);

  uint32_t seed = fx->seed;
  float filtered = 0;
  for (unsigned i = 0; i < fx->samples; i++) {
    seed = seed * 1664525u + 1013904223u;
    float noise = (float)(seed >> 16) / 32767.5f - 1;
    filtered += fx->damping * (noise - filtered);
    float t = (float)i / RATE;
    float tone = sinf(6.28318531f * fx->tone * t);
    float tail = expf(-fx->decay * t);
    float transient = expf(-400 * t);
    float fade = (float)(fx->samples - i) / (float)fx->samples;
    float signal = (.60f * filtered + .24f * tone) * tail + .35f * noise * transient;
    int16_t sample = (int16_t)(signal * fade * fx->peak * 32767.f);
    u16(w, (uint16_t)sample);
  }
}

static int render_voice(const char *path, const char *voice, const char *words)
{
  size_t len = strlen(words);
  unsigned samples = 8820u + (unsigned)(len < 48u ? len : 48u) * 320u;
  uint32_t seed = 2166136261u;
  for (size_t i = 0; i < len; i++)
    seed = (seed ^ (uint8_t)words[i]) * 16777619u;
  if (seed == 0u)
    seed = 1u;
  struct effect fx = {
    path,
    samples,
    seed,
    0.42f,
    strcmp(voice, "awb") == 0 ? 124.0f : 168.0f,
    0.28f,
    3.5f,
  };
  struct writer wav = {0};
  render_effect(&wav, &fx);
  return write_file(path, &wav);
}

int main(int argc, char **argv)
{
  if (argc == 5 && strcmp(argv[1], "--voice") == 0)
    return render_voice(argv[2], argv[3], argv[4]);
  if (argc != 2) {
    fprintf(stderr, "Usage: %s audio-directory | %s --voice output.wav voice words\n",
            argv[0], argv[0]);
    return 2;
  }
  for (size_t i = 0; i < sizeof effects / sizeof effects[0]; i++) {
    struct writer wav = {0};
    render_effect(&wav, &effects[i]);
    char path[1024];
    int n = snprintf(path, sizeof path, "%s/%s.wav", argv[1], effects[i].name);
    if (n < 0 || (size_t)n >= sizeof path || write_file(path, &wav))
      return 1;
  }
  return 0;
}
