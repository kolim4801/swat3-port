/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "render/raster3d.h"
#include "sim/sim.h"

/* Real-time watchdog is deliberately outside the renderer/sim. A stuck frame
 * must terminate the test, not merely fail a clock check it can never reach. */
static void timeout_frame(int sig)
{
  (void)sig;
  static const char msg[] = "FAIL: raster frame exceeded 5 second watchdog\n";
  (void)write(STDERR_FILENO, msg, sizeof msg - 1);
  _exit(1);
}
static uint32_t rng = 0x36c0ffeeu;
static uint64_t digest(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
}
static double now_ms(void)
{
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}
static float unit(void)
{
  rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
  return (float)(rng >> 8) / 16777216.f;
}
int main(void)
{
  const char *gd = getenv("SWAT3_TEST_GAMEDATA");
  if (!gd || !*gd) { puts("SKIP: set SWAT3_TEST_GAMEDATA to owner's GOG install"); return 77; }
  struct sigaction sa = {0};
  sa.sa_handler = timeout_frame;
  sigemptyset(&sa.sa_mask);
  if (sigaction(SIGALRM, &sa, NULL)) return 1;
  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_canvas c;
  if (!vfs || !sim || swat3_vfs_mount_gamedata(vfs, gd) ||
      swat3_sim_init(sim, vfs) || swat3_canvas_init(&c, 800, 600)) return 1;
  if (sim->nmissions != 28) { fprintf(stderr,"expected 28 missions, got %zu\n",sim->nmissions); return 1; }
  double worst_ms = 0;
  for (size_t m = 0; m < sim->nmissions; m++) {
    if (swat3_sim_load_mission(sim, sim->missions[m].map_name)) return 1;
    unsigned lightmapped = 0;
    for (uint32_t p = 0; p < sim->scn.npolys; p++)
      lightmapped += sim->scn.polys[p].lightmap_rgb != NULL;
    if (!lightmapped) { fprintf(stderr,"mission has no decoded lightmaps\n"); return 1; }
    struct swat3_tex_cache tc;
    swat3_tex_cache_init(&tc, vfs);
    swat3_tex_cache_use_map(&tc, sim->missions[m].map_name);
    uint64_t before = digest(sim);
    fprintf(stderr,"%s: models officer=%d suspect=%d civilian=%d\n", sim->missions[m].map_name,
            sim->has_gsm_officer, sim->has_gsm_suspect, sim->has_gsm_hostage);
    for (unsigned f = 0; f < 48; f++) {
      struct swat3_camera cam = {0};
      cam.pos = sim->player.pos; cam.pos.y += 60.f;
      cam.yaw_rad = (float)f * 0.785398163f;
      if (f >= 8) {
        /* Spawn neighbourhood, exact scene vertices, then whole scene bounds. */
        if (f < 24) {
          cam.pos.x += (unit() - .5f) * 512.f;
          cam.pos.z += (unit() - .5f) * 512.f;
        } else if (f < 32 && sim->scn.nverts) {
          cam.pos = sim->scn.verts[(uint32_t)(unit() * sim->scn.nverts)];
        } else {
          cam.pos.x = sim->scn.bmin.x + unit() * (sim->scn.bmax.x - sim->scn.bmin.x);
          cam.pos.y = sim->scn.bmin.y + unit() * (sim->scn.bmax.y - sim->scn.bmin.y);
          cam.pos.z = sim->scn.bmin.z + unit() * (sim->scn.bmax.z - sim->scn.bmin.z);
        }
        cam.yaw_rad = unit() * 6.2831853f;
        cam.pitch_rad = (unit() - .5f) * 3.14159265f;
        cam.roll_rad = (unit() - .5f) * .5f;
      }
      cam.fov_y_deg = f < 8 ? 65.f : 11.f + unit() * 138.f;
      cam.flashlight_on = f & 1;
      fprintf(stderr,"  frame %u seed %08x\n", f, rng);
      alarm(5);
      double start = now_ms();
      swat3_canvas_draw_scn(&c, &cam, &sim->scn,
          sim->sub_xfms, sim->scn.nsubmodels, &tc);
      for (size_t n = 0; n < sim->nnpcs; n++) {
        const struct swat3_gsm *gm = sim->npcs[n].role == SWAT3_ROLE_OFFICER ? &sim->gsm_officer :
            sim->npcs[n].role == SWAT3_ROLE_HOSTAGE ? &sim->gsm_hostage : &sim->gsm_suspect;
        swat3_canvas_draw_gsm_world(&c, &cam, gm, sim->npcs[n].pos,
            sim->npcs[n].yaw_rad, 1.f, 0xffffffffu, &tc);
      }
      alarm(0);
      double ms = now_ms() - start;
      if (ms > worst_ms) worst_ms = ms;
      if (ms >= 5000.0 || digest(sim) != before) {
        fprintf(stderr, "FAIL: frame %.2f ms or D-009 state changed\n", ms);
        return 1;
      }
    }
    swat3_tex_cache_free(&tc);
  }
  swat3_canvas_free(&c); swat3_sim_shutdown(sim); free(sim); swat3_vfs_destroy(vfs);
  printf("PASS: 28 missions x 48 seeded frames at 800x600; worst %.2f ms; D-009 unchanged\n", worst_ms);
  return 0;
}
