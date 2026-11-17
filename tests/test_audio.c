/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Synthetic PCM + real mixer/device, sample-rate conversion and D-009 isolation. */
#define _POSIX_C_SOURCE 200809L
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sa/audio.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static void put32(uint8_t *b, uint32_t v)
{
  for (int i = 0; i < 4; i++) b[i] = (uint8_t)(v >> (8 * i));
}

static int write_wave(const char *dir, const char *name, uint32_t rate)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/%s.wav", dir, name);
  FILE *f = fopen(path, "wb");
  CHECK(f);
  uint8_t b[44 + 128];
  memset(b, 0, sizeof b);
  memcpy(b, "RIFF", 4); put32(b + 4, sizeof b - 8);
  memcpy(b + 8, "WAVEfmt ", 8); put32(b + 16, 16);
  b[20] = 1; b[22] = 1; put32(b + 24, rate); put32(b + 28, rate * 2);
  b[32] = 2; b[34] = 16; memcpy(b + 36, "data", 4); put32(b + 40, 128);
  for (int i = 0; i < 64; i++) {
    int16_t sample = (i & 4) ? 10000 : -10000;
    b[44 + i * 2] = (uint8_t)sample;
    b[45 + i * 2] = (uint8_t)((uint16_t)sample >> 8);
  }
  CHECK(fwrite(b, 1, sizeof b, f) == sizeof b);
  CHECK(fclose(f) == 0);
  return 0;
}

static uint64_t digest(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
}

/* Optional owner-data integration: no assets copied into the source tree. */
static int test_gamedata(void)
{
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  if (!root || !*root) return 0;
  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v && swat3_vfs_mount_gamedata(v, root) == 0);
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  CHECK(swat3_sim_load_mission(&sim, "synthetic") == 0);
  const enum swat3_sa_event_kind kinds[] = {
    SWAT3_SA_GUNSHOT_UNSUPPRESSED, SWAT3_SA_SHOUT, SWAT3_SA_RADIO
  };
  for (size_t k = 0; k < 4; k++) {
    struct swat3_audio *a = swat3_audio_create(v);
    CHECK(a);
    if (k == 3) swat3_audio_menu(a, 1);
    else {
      swat3_audio_event(a, kinds[k], sim.player.pos, SWAT3_WPN_M4A1,
                         k == 2 ? "Element: fall in" : NULL);
      swat3_audio_update(a, &sim, 1, 0);
    }
    uint64_t before = digest(&sim);
    int nonzero = 0;
    for (int j = 0; j < 32; j++) {
      int16_t lr[2048];
      swat3_audio_mix(a, lr, 1024);
      for (size_t i = 0; i < 2048; i++) nonzero |= lr[i] != 0;
    }
    CHECK(nonzero && digest(&sim) == before);
    swat3_audio_destroy(a);
  }
  swat3_sim_shutdown(&sim);
  swat3_vfs_destroy(v);
  return 0;
}

int main(void)
{
  char dir[256];
  snprintf(dir, sizeof dir, "%s/swat3_audio_XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : ".");
  CHECK(mkdtemp(dir));
  CHECK(write_wave(dir, "Click", 11025) == 0);
  CHECK(write_wave(dir, "Gunshot_AR15", 22050) == 0);
  CHECK(write_wave(dir, "Gunshot_MP5_SUP", 44100) == 0);
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_dir(vfs, dir) == 0);
  struct swat3_audio *a = swat3_audio_create(vfs);
  CHECK(a);
  int16_t lr[4096];
  swat3_audio_menu(a, 1);
  swat3_audio_mix(a, lr, 160);
  CHECK(lr[0] != 0 && lr[0] == lr[1]); /* Nonspatial menu channel. */
  CHECK(lr[127 * 2] != 0 && lr[128 * 2] == 0); /* 64 frames @ 11025 -> 128 @ 22050. */
  for (int i = 0; i < 160; i++) CHECK(lr[2 * i] == lr[2 * i + 1]);
  struct swat3_sim sim, control;
  CHECK(swat3_sim_init(&sim, NULL) == 0 && swat3_sim_init(&control, NULL) == 0);
  CHECK(swat3_sim_load_mission(&sim, "synthetic") == 0);
  CHECK(swat3_sim_load_mission(&control, "synthetic") == 0);
  sim.sa.cells[0].reverb = 0.0f;
  swat3_audio_update(a, &sim, 1, 0);
  uint64_t before = digest(&sim);
  swat3_audio_event(a, SWAT3_SA_GUNSHOT_SUPPRESSED, sim.player.pos, SWAT3_WPN_MP5SD, NULL);
  swat3_audio_update(a, &sim, 1, 0);
  swat3_audio_mix(a, lr, 64);
  CHECK(lr[0] != 0 && lr[31 * 2] != 0 && lr[32 * 2] == 0); /* Downsampling. */
  CHECK(digest(&sim) == before);
  /* Mixer never consumes or changes the sim's SA world/voices. */
  CHECK(sim.sa.voices[0].active == 0);

  sim.sound_sink = swat3_audio_event;
  sim.sound_ctx = a;
  for (int t = 0; t < 120; t++) {
    struct swat3_input_state in = {0};
    if (t % 9 == 0) in.actions = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
    if (t == 30) in.actions |= SWAT3_ACT_EXT_FLASHBANG;
    if (t == 60) in.actions |= SWAT3_ACT_EXT_SHOUT;
    swat3_sim_step(&sim, &in);
    swat3_sim_step(&control, &in);
    swat3_audio_update(a, &sim, 1, 0);
    swat3_audio_mix(a, lr, (size_t)(t * 31 % 2048)); /* Uneven callback scheduling. */
    CHECK(digest(&sim) == digest(&control));
  }
  /* Mission/menu transition must kill gameplay voices and reverb tails. */
  swat3_audio_event(a, SWAT3_SA_GUNSHOT_UNSUPPRESSED, sim.player.pos, 0, NULL);
  swat3_audio_update(a, &sim, 1, 0);
  swat3_audio_update(a, &sim, 0, 0);
  swat3_audio_mix(a, lr, 1024);
  for (int i = 0; i < 2048; i++) CHECK(lr[i] == 0);
  /* Exercise SDL callback lifetime, device locking and close-before-free. */
  CHECK(swat3_audio_open(a) == 0);
  for (int i = 0; i < 32; i++) swat3_audio_menu(a, 1);
  SDL_Delay(60);
  swat3_audio_destroy(a);
  swat3_sim_shutdown(&sim);
  swat3_sim_shutdown(&control);
  swat3_vfs_destroy(vfs);
  const char *files[] = {"Click", "Gunshot_AR15", "Gunshot_MP5_SUP"};
  for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.wav", dir, files[i]);
    CHECK(unlink(path) == 0);
  }
  CHECK(rmdir(dir) == 0);
  CHECK(test_gamedata() == 0);
  SDL_Quit();
  puts("test_audio OK");
  return 0;
}
