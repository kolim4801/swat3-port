/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Native Spatial Awareness budget probe for the locally installed maps. */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sim/sim.h"

#define LOAD_BUDGET_MS 5000.0
#define PROPAGATION_BUDGET_MS 1.5
#define SAMPLE_TICKS 120

static double now_ms(void)
{
  struct timespec time;
  clock_gettime(CLOCK_MONOTONIC, &time);
  return time.tv_sec * 1000.0 + time.tv_nsec / 1000000.0;
}

static double propagation_ms(const struct swat3_sa_world *sa, const struct swat3_vec3 *actors,
                             size_t count)
{
  double sum = 0;
  double start = now_ms();
  for (unsigned t = 0; t < SAMPLE_TICKS; t++) {
    size_t source = t % count;
    for (size_t listener = 0; listener < count; listener++) {
      if (listener == source)
        continue;
      struct swat3_sa_hearing hearing;
      swat3_sa_propagate(sa, SWAT3_SA_FOOTSTEP_RUN, actors[source], actors[listener], 0, &hearing);
      sum += hearing.perceived_db;
    }
  }
  return isfinite(sum) ? (now_ms() - start) / SAMPLE_TICKS : NAN;
}

static int measure_missions(struct swat3_sim *sim)
{
  double worst_load = 0, worst_mean = 0;
  size_t entries = 0;
  for (size_t m = 0; m < sim->nmissions; m++) {
    const struct swat3_mission_entry *mission = &sim->missions[m];
    unsigned count = mission->has_explicit_entrypoints ? mission->nentrypoints : 1;
    for (unsigned entry = 0; entry < count; entry++) {
      double start = now_ms();
      if (swat3_sim_load_mission_ex(sim, mission->map_name, (int)entry, 0u) != 0 ||
          (unsigned)sim->selected_entry != entry) {
        fprintf(stderr, "sa_bench: cannot load %s entry %u\n", mission->map_name, entry);
        return 1;
      }
      const double load_ms = now_ms() - start;
      struct swat3_vec3 actors[1 + SWAT3_MAX_NPCS] = {sim->player.pos};
      size_t active = 1;
      for (size_t i = 0; i < sim->nnpcs; i++)
        if (sim->npcs[i].active)
          actors[active++] = sim->npcs[i].pos;
      const double initial = propagation_ms(&sim->sa, actors, active);
      for (int door = 0; door < SWAT3_SA_MAX_DOORS; door++)
        if (sim->sa.door_tracked[door])
          swat3_sa_set_door_open(&sim->sa, door, 1.0f);
      const double open = propagation_ms(&sim->sa, actors, active);
      if (!isfinite(initial) || !isfinite(open)) {
        fprintf(stderr, "sa_bench: non-finite propagation in %s entry %u\n", mission->map_name, entry);
        return 1;
      }

      printf("%s entry %u: load %.1f ms, %zu queries/tick, initial %.3f ms/tick, open %.3f ms/tick\n",
             mission->map_name, entry, load_ms, active - 1, initial, open);
      worst_load = fmax(worst_load, load_ms);
      worst_mean = fmax(worst_mean, fmax(initial, open));
      entries++;
    }
  }
  if (!entries) {
    fprintf(stderr, "sa_bench: no missions to measure\n");
    return 1;
  }
  const int passed = worst_load <= LOAD_BUDGET_MS && worst_mean <= PROPAGATION_BUDGET_MS;
  printf("%zu maps, %zu entries, slowest load %.1f ms, slowest average %.3f ms/tick, SA budget %s\n",
         sim->nmissions, entries, worst_load, worst_mean, passed ? "PASS" : "FAIL");
  return passed ? 0 : 1;
}

int main(int argc, char **argv)
{
  if (argc < 2 || !argv[1][0] || !strncmp(argv[1], "--", 2) || argc % 2 != 0)
    goto usage;
  for (int i = 2; i < argc; i += 2)
    if (strcmp(argv[i], "--mission-pack") || !argv[i + 1][0] || !strncmp(argv[i + 1], "--", 2))
      goto usage;

  int status = 1;
  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  if (!vfs || !sim)
    goto done;
  if (swat3_vfs_mount_gamedata(vfs, argv[1]) != 0) {
    fprintf(stderr, "sa_bench: cannot mount game data '%s'\n", argv[1]);
    goto done;
  }
  for (int i = 2; i < argc; i += 2) {
    if (swat3_vfs_mount_mission_pack(vfs, argv[i + 1]) != 0) {
      fprintf(stderr, "sa_bench: cannot mount mission pack '%s'\n", argv[i + 1]);
      goto done;
    }
  }
  if (swat3_sim_init(sim, vfs) == 0) {
    status = measure_missions(sim);
    swat3_sim_shutdown(sim);
  }
done:
  swat3_vfs_destroy(vfs);
  free(sim);
  return status;

usage:
  fprintf(stderr, "usage: sa_bench GAMEDATA [--mission-pack DIRECTORY]...\n");
  return 2;
}
