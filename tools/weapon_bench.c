/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "core/loop.h"
#include "core/replay.h"
#include "net/net.h"
#include "sim/sim.h"
#include "vfs/vfs.h"

#define CHECK(condition) do { if (!(condition)) { \
  fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); return 1; \
} } while (0)

enum { TRIALS = 31 };

_Static_assert(sizeof(struct swat3_sim_snapshot) <= SWAT3_NET_MAX_SNAP,
               "weapon inventory must fit in a lockstep welcome");

static double timestamp_ms(clockid_t clock_id)
{
  struct timespec t;
  if (clock_gettime(clock_id, &t) != 0) {
    perror("clock_gettime");
    exit(EXIT_FAILURE);
  }
  return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

static int compare_samples(const void *a, const void *b)
{
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static void report(const char *operation, double samples[TRIALS])
{
  qsort(samples, TRIALS, sizeof samples[0], compare_samples);
  printf("%s (n=%d): median=%.6f ms max=%.6f ms\n",
         operation, TRIALS, samples[TRIALS / 2], samples[TRIALS - 1]);
}

static double timed_step(struct swat3_sim *sim, uint32_t actions)
{
  const struct swat3_input_state in = {.actions = actions};
  const double start = timestamp_ms(CLOCK_THREAD_CPUTIME_ID);
  swat3_sim_step(sim, &in);
  return timestamp_ms(CLOCK_THREAD_CPUTIME_ID) - start;
}

static uint64_t state_digest(const struct swat3_sim *sim)
{
  struct swat3_replay replay;
  swat3_replay_init(&replay);
  swat3_sim_mix_replay(sim, &replay);
  return swat3_replay_digest(&replay);
}

static int check_coop(struct swat3_sim *host, struct swat3_sim *client,
                      const struct swat3_sim_snapshot *initial, int interval,
                      swat3_weapon_id officer_weapon)
{
  CHECK(!swat3_sim_import_snapshot(host, initial));
  size_t officer = 0;
  while (officer < host->nnpcs &&
         (!host->npcs[officer].active || host->npcs[officer].role != SWAT3_ROLE_OFFICER))
    officer++;
  CHECK(officer < host->nnpcs);
  host->npcs[officer].kit.primary_wpn = officer_weapon;
  host->npcs[officer].kit.active_wpn = officer_weapon;

  const uint32_t fire = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
  const uint32_t swap = SWAT3_ACTION_BIT(SWAT3_ACTION_SWAP_WEAPON);
  struct swat3_input_state slots[2] = {{.actions = fire}, {.actions = fire}};
  const uint16_t officer_rounds = host->npcs[officer].kit.mag_ammo[0][officer_weapon];
  swat3_sim_step_coop(host, 3u, slots, 2);
  CHECK(host->npcs[officer].kit.mag_ammo[0][officer_weapon] + 1 == officer_rounds);
  CHECK(host->player.kit.burst_left > 0);
  const swat3_weapon_id primary = host->player.kit.active_wpn;
  const uint16_t player_rounds = host->player.kit.mag_ammo[0][primary];

  struct swat3_sim_snapshot snap;
  swat3_sim_export_snapshot(host, &snap);
  CHECK(!swat3_sim_import_snapshot(client, &snap));
  CHECK(state_digest(host) == state_digest(client));
  CHECK(client->prev_actions == fire && client->slot_prev_actions[1] == fire);

  /* Continue a burst across the join, then switch both players' loadouts. */
  for (int tick = 1; tick <= interval + 1; tick++) {
    if (tick == interval + 1)
      slots[0].actions = slots[1].actions = swap;
    swat3_sim_step_coop(host, 3u, slots, 2);
    swat3_sim_step_coop(client, 3u, slots, 2);
    CHECK(state_digest(host) == state_digest(client));
  }
  CHECK(client->player.kit.mag_ammo[0][primary] + 1 == player_rounds);
  CHECK(client->player.kit.active_wpn == client->player.kit.sidearm);
  CHECK(client->npcs[officer].kit.active_wpn == client->npcs[officer].kit.sidearm);
  printf("Co-op snapshot: %zu bytes, continued state=%016" PRIx64 "\n",
         sizeof snap, state_digest(client));
  return 0;
}

static int run(struct swat3_vfs *vfs, int stacked, uint64_t base_signature,
               struct swat3_sim *host, struct swat3_sim *client)
{
  const uint32_t fire = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE);
  const uint32_t swap = SWAT3_ACTION_BIT(SWAT3_ACTION_SWAP_WEAPON);
  double catalog[TRIALS], idle[TRIALS], swaps[TRIALS], bursts[TRIALS];
  CHECK(!swat3_sim_init(host, vfs) && !swat3_sim_init(client, vfs));
  CHECK(!swat3_sim_load_mission(host, "MissionA"));
  struct swat3_sim_snapshot initial;
  swat3_sim_export_snapshot(host, &initial);
  struct swat3_weapon_catalog probe;
  CHECK(!swat3_weapons_load(&probe, vfs));
  const swat3_weapon_id primary = host->player.kit.primary_wpn;
  const swat3_weapon_id sidearm = host->player.kit.sidearm;
  const struct swat3_weapon *gun = swat3_weapon_get(&host->weapons, primary);
  CHECK(gun && gun->burst > 1 && gun->ammo[0].capacity >= gun->burst);
  const int interval = (int)fmaxf(1.f, ceilf(gun->fire_delay * SWAT3_TICK_RATE_HZ));

  const swat3_weapon_id officer_weapon = stacked
    ? swat3_weapon_find(&host->weapons, "uziswt_s") : primary;
  CHECK(probe.count == (stacked ? 81u : 46u));
  CHECK(swat3_weapon_get(&host->weapons, officer_weapon));
  if (stacked) {
    struct swat3_sim_snapshot mismatched = initial;
    mismatched.weapon_signature = base_signature;
    CHECK(swat3_sim_import_snapshot(client, &mismatched) != 0);
  }

  for (int i = 0; i < TRIALS; i++) {
    const double start = timestamp_ms(CLOCK_MONOTONIC);
    CHECK(!swat3_weapons_load(&probe, vfs));
    catalog[i] = timestamp_ms(CLOCK_MONOTONIC) - start;
    CHECK(probe.signature == initial.weapon_signature);

    CHECK(!swat3_sim_import_snapshot(host, &initial));
    swaps[i] = timed_step(host, swap);
    CHECK(host->player.kit.active_wpn == sidearm);
    idle[i] = timed_step(host, 0);
    timed_step(host, swap);
    CHECK(host->player.kit.active_wpn == primary);

    const int last_shot = (gun->burst - 1) * interval;
    double shot_cpu_ms = 0;
    uint16_t ammo = gun->ammo[0].capacity;
    for (int tick = 0; tick <= last_shot; tick++) {
      double elapsed = timed_step(host, tick == 0 ? fire : 0);
      if (tick % interval == 0) {
        shot_cpu_ms += elapsed;
        ammo--;
      }
      CHECK(host->player.kit.mag_ammo[0][primary] == ammo);
    }
    CHECK(host->player.kit.burst_left == 0);
    bursts[i] = shot_cpu_ms / gun->burst;
  }

  printf("%s: %zu weapons, signature=%016" PRIx64 ", %d shots per burst, %d ticks between shots\n",
         stacked ? "stacked" : "base", probe.count, probe.signature, gun->burst, interval);
  report("warm catalog load wall time", catalog);
  report("idle tick CPU time", idle);
  report("switch tick CPU time", swaps);
  report("mean CPU time per shot tick within each burst", bursts);
  return check_coop(host, client, &initial, interval, officer_weapon);
}

int main(int argc, char **argv)
{
  if (argc != 2 && argc != 6) {
    fprintf(stderr, "usage: %s GAMEDATA [CLASSIC.zip COMMANDER.zip M79.zip TIER_ONE.zip]\n",
            argv[0]);
    return 2;
  }
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && !swat3_vfs_mount_gamedata(vfs, argv[1]));
  struct swat3_weapon_catalog base;
  CHECK(!swat3_weapons_load(&base, vfs) && base.count == 46);
  for (int i = 2; i < argc; i++)
    CHECK(!swat3_vfs_mount_zip(vfs, argv[i]));

  struct swat3_sim *host = calloc(1, sizeof *host);
  struct swat3_sim *client = calloc(1, sizeof *client);
  CHECK(host && client);
  int rc = run(vfs, argc > 2, base.signature, host, client);
  swat3_sim_shutdown(client);
  swat3_sim_shutdown(host);
  free(client);
  free(host);
  swat3_vfs_destroy(vfs);
  return rc;
}
