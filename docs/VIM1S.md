# Khadas VIM1S bring-up (minimum target)

Deploy, run and smoke-test swat3port on the **Khadas VIM1S** — Amlogic S905Y4
(4× Cortex-A35 ~2 GHz), 2 GB-class RAM, Mali-G31 MP2 via Panfrost/GLES, KMSDRM-capable.
This is the minimum hardware bar (MASTER-PLAN §7); budgets are proxy-measured from L2, device-confirmed at the L4
gate, regression gates (`perf-check`) afterwards (MASTER-PLAN §7). Family sibling of
`isleforge`/`realmrun` — same board, same precedents (`docs/VIM1S.md` there).

## 1. Board state (measured 2026-11-17)

The live board runs the **vim1s-console Buildroot 2025.02** image (kernel 7.0.0,
glibc userland): no native toolchain, no cmake, no cgroup filesystem. Two usable
SDL2 stacks on the device:

| Stack | Location | Drivers |
|---|---|---|
| Buildroot SDL2 2.30.0 | `/usr/lib/aarch64-linux-gnu/` | (runtime only, no headers) |
| Debian userland SDL2 2.30.0 | `/mnt/programs/usr/lib/aarch64-linux-gnu/` | kmsdrm/opengles2/wayland + Debian Mesa EGL/GLES2 |

Access from the build host: `ssh vim1s` / `board-ssh` / `board-cp push|pull`
(`DEVICE-SSH-ACCESS.md` in the organizer). HDMI: `card1-HDMI-A-1` connected
(`card0` has no connector → `SDL_KMSDRM_DEVICE_INDEX=1`).

So everything is **cross-built on the build host** and only run on the board.

## 2. Build path A — static musl (required smoke path)

Proven isleforge bring-up path (no loader dance, runs anywhere): musl.cc cross GCC
+ minimal **static SDL2 2.30.11** (dummy video/audio, software renderer — no
X11/Wayland/KMSDRM/GL), kept in `/srv/storage/tmp/ifbench/` on the build host:

```sh
# one-time pc overlay + toolchain file in /srv/storage/tmp/swat3-vim1s/
# (sdl2.pc with absolute -L/-I into ifbench/sysroot-musl; toolchain sets
#  aarch64-linux-musl-gcc, CMAKE_EXE_LINKER_FLAGS=-static)
cmake -S . -B /srv/storage/tmp/swat3-vim1s/build-musl -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=/srv/storage/tmp/swat3-vim1s/musl-toolchain.cmake \
  -DCMAKE_BUILD_TYPE=Release
cmake --build /srv/storage/tmp/swat3-vim1s/build-musl
```

Result: **1 633 888 B** static-pie, stripped (≤ 12 MB §7 budget). Under dummy video
the `--render auto` path logs `no opengles2 render driver` and falls back to the
software rasterizer by design (L0-3).

Cross-arch ctest (qemu-user binfmt is registered on the build host) under a VIM1S-class
cgroup scope — `systemd-run --scope -p MemoryMax=1600M -p CPUQuota=400%`:

```sh
SDL_VIDEODRIVER=dummy systemd-run --scope --quiet \
  -p MemoryMax=1600M -p CPUQuota=400% \
  ctest --test-dir /srv/storage/tmp/swat3-vim1s/build-musl -E "^render" --output-on-failure
```

`-E "^render"`: the GL-dependent `render`/`render_e2e_gles2` tests need the host
offscreen+EGL stack, absent from the static dummy-only SDL2 — **9/9 passed**
(L0-6, 2026-11-17), incl. `replay`/`replay_e2e` under aarch64+qemu.

## 3. Build path B — board SDL2 .so (KMSDRM/HDMI path)

realmrun-proven method: link dynamically against the board's own Debian SDL2
(mini sysroot pulled to the host: `/srv/storage/tmp/vim1s-sdl2-sysroot/`), exe
links `-Wl,--allow-shlib-undefined` (SDL2's deps exist only on the board). Runs
go through the **Debian loader** so libc/EGL/Mesa stay self-consistent:

```sh
L=/mnt/programs/lib/aarch64-linux-gnu/ld-linux-aarch64.so.1
P=/mnt/programs/usr/lib/aarch64-linux-gnu:/mnt/programs/lib/aarch64-linux-gnu:/usr/lib
SDL_VIDEODRIVER=kmsdrm SDL_KMSDRM_DEVICE_INDEX=1 \
  $L --library-path $P ./swat3port --render gles2 --ticks 60
```

Result: 68 256 B stripped; `backend gles2 @ 800x600, test pattern` on the real
HDMI scanout, `loop exit rc=0` (L0-6, 2026-11-17). "Could not restore CRTC" on
teardown is the known benign SDL KMSDRM shutdown message.

## 4. L0-6 board smoke results (2026-11-17)

| Check | Command | Result |
|---|---|---|
| Fixed-tick loop | `SDL_VIDEODRIVER=dummy ./swat3port --ticks 60` | rc=0, soft fallback under dummy |
| Determinism (D-009) | `./swat3port --replay 300` (×2) | `run1=8c35f757fdf08a60 run2=… MATCH`, digest identical qemu↔board (endianness-stable hash) |
| KMSDRM/HDMI test pattern | path B, `--render gles2 --ticks 60` | gles2 @ 800x600 presented on `card1-HDMI-A-1`, rc=0 |

Per §7, budgets are measured on the cgroup-limited
ARM64 proxy from L2, confirmed on this board at the L4 gate, and become regression
gates (`perf-check`) afterwards (family precedent).

## 5. Audio/pacing candidate rebuild (2026-11-17, board-verified same day)

The previous musl toolchain under `ifbench/` and board SDL2 sysroot are absent
from this resumed session. The stale `build-musl`/`build-sdl` executables must
not be used to package the current source. A fallback rebuild uses host
`aarch64-linux-gnu-gcc` and a fresh SDL2 2.30.11 SDK under
`/srv/storage/tmp/swat3-vim1s/sdk` (dummy video/audio, shared + static libraries).
This adds no engine dependency: the dynamic executable uses the device's SDL2
at runtime. The static fallback is **glibc**, not the previous musl build.
Its linker warns that SDL's optional `dlopen` path needs matching glibc shared
libraries; dummy-driver smoke/replay do not exercise that path.

Current source builds are `build-arm64-current/` (dynamic) and
`build-arm64-static/` (static). Local build plumbing is in
`build/arm64-current.cmake` and `build/arm64-pc-{shared,static}/sdl2.pc`.
The toolchain sets the system to Linux/aarch64, compiler to
`/usr/bin/aarch64-linux-gnu-gcc`, and CMake emulator to
`/usr/bin/qemu-aarch64;-L;/usr/aarch64-linux-gnu`. The static pkg-config overlay
resolves SDL2 to its `.a`; the shared overlay resolves its `.so`. Both omit SDK
rpaths. Configure with `CMAKE_SKIP_RPATH=ON`; add
`CMAKE_EXE_LINKER_FLAGS=-static` for the static build.

```sh
export TMPDIR=/srv/storage/tmp SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
cmake --build build-arm64-static
ctest --test-dir build-arm64-static -E '^render' --output-on-failure
qemu-aarch64 build-arm64-static/swat3port --ticks 60
qemu-aarch64 build-arm64-static/swat3port --replay 300
qemu-aarch64 -L /usr/aarch64-linux-gnu \
  -E LD_LIBRARY_PATH=/srv/storage/tmp/swat3-vim1s/sdk/lib \
  build-arm64-current/swat3port --ticks 60
```

Unconfined qemu ctest passes 14/14 applicable tests (re-run outside the
codex sandbox, sockets available; `gameplay_net` included; render tests stay
excluded for this dummy-only SDK). Static smoke exits rc=0; qemu replay is
`8c35f757fdf08a60` for both 300-tick runs, matching the historical board
digest. Dynamic smoke also exits successfully.

Completed 2026-11-17 evening (verification session): cgroup-scoped cross ctest
`systemd-run --scope -p MemoryMax=1600M -p CPUQuota=400%` passes 14/14. The
static candidate was deployed to the board as `/root/swat3port-candidate`
(ssh pipe, no sftp-server on Buildroot): on-board `--ticks 60` (dummy) rc=0,
on-board `--replay 300` twice → `run1=8c35f757fdf08a60 run2=… MATCH`, digest
identical qemu↔board↔historical L0-6. The audio/vsync candidate is
board-verified; minimum-hardware budgets per §7 remain the standing
`perf-check` regression gates.

Verified `PAR-V1a` (2026-11-18): deployed `dist/swat3-port-0.1.0-arm64.tar.gz`
(SHA-256 `05033eebc657e06e4e4422f818634954e2beb030031efb8323d346d33798fc19`) via
`board-cp` to an isolated staging directory under `/root` on VIM1S (removed and
verified absent after the run): static `bin/swat3port-static --ticks 60` (`rc=0`)
and `--replay 300` (`8c35f757fdf08a60 MATCH`) matched QEMU, and dynamic
`--render auto --replay 300` matched (`8c35f757fdf08a60`). Cgroup-scoped ARM64
static `ctest -E '^render|^raster_missions$'` (`MemoryMax=1600M`,
`CPUQuota=400%`) passes **24/24**, including `png_failure` (caller-scoped
`setvbuf` in `swat3_write_png` avoids optional stdio buffer allocations under
`-static` `libc.a`; `-Wl,--wrap=malloc` faults linker-wrapped `malloc` calls
only, so internal shared-`libc` allocations remain uninstrumented on dynamic
builds).

## 6. PAR-D1a weapon measurements (2026-11-18)

The Release `weapon_bench` target uses MissionA with the private GOTY install.
Each row uses 31 trials. Catalog wall time starts with the VFS already mounted
and warmed. Tick timings are thread CPU time for the whole simulation step.
Each burst sample averages the two ticks that discharge a round. The probe
checks both weapon switches and verifies that those shots are three 30 Hz
ticks apart. The mod order is Classic Gunshots, Commander Pack, M79, Tier One.

| Runner and catalog | Warm catalog load ms (median / max) | Switch tick ms (median / max) | Shot tick ms (median / max) |
|---|---:|---:|---:|
| x86_64, base (46) | 3.683 / 6.741 | 0.016 / 0.062 | 0.818 / 0.991 |
| x86_64, stacked (81) | 3.782 / 7.457 | 0.015 / 0.072 | 0.711 / 1.097 |
| ARM64 QEMU, base (46) | 24.903 / 28.055 | 0.125 / 2.386 | 7.730 / 9.016 |
| ARM64 QEMU, stacked (81) | 35.334 / 46.534 | 0.129 / 2.887 | 8.259 / 11.349 |
| ARM64 QEMU cgroup (`1600M`/`400%`), base (46) | 24.674 / 29.152 | 0.121 / 2.529 | 7.846 / 10.465 |
| ARM64 QEMU cgroup (`1600M`/`400%`), stacked (81) | 29.730 / 38.423 | 0.120 / 2.665 | 7.104 / 9.957 |
| Khadas VIM1S (native Cortex-A35, MissionA), base (46) | 14.624 / 14.748 | 0.041 / 0.071 | 6.695 / 6.721 |
| Khadas VIM1S (native Cortex-A35, MissionA), stacked (81) | 18.676 / 18.815 | 0.041 / 0.104 | 6.659 / 6.681 |
| Khadas VIM1S (native SD, `AbandonedGOTY`), base (46) | 21.887 / 22.821 | 16.411 / 16.486 | 7.844 / 8.042 |
| Khadas VIM1S (native SD, `AbandonedGOTY`), stacked (81) | 26.027 / 26.434 | 16.387 / 16.645 | 7.816 / 7.867 |

On x86_64, ARM64 cgroup QEMU, and native Khadas VIM1S (`MissionA`), two 36-tick
engine replays matched for each catalog (`cdead1bc3a909bc2` base,
`fb1ad1b6cc7228de` stacked with `rifl_win70_blk`), and the 34,056-byte Co-op
snapshot digests agreed bit-identically (`5edf01d5a71fe879` base,
`d7fc822732eab314` stacked; `14,604 KB` / `15,296 KB` RSS). On the VIM1S SD
card's read-only `/mnt/games/games/SWAT3/game-xdg/swat3port/gamedata` image
(`25.9M` `Scenes.res`, 11 missions, `MissionA` absent), `weapon_bench` falls back
to mission 0 (`AbandonedGOTY`) and measures `23,608 KB` (`64e2f756f8af2e8f`,
`4416 ms`) base and `24,180 KB` (`f33c349c3f58b42c`, `4807 ms`) stacked.
The stacked client rejects the base catalog signature. `weapons` and
`weapons_owner` pass across host and ARM64.

Commands used to repeat ARM64 cgroup (`systemd-run`) and native VIM1S runs
against `SWAT3_TEST_GAMEDATA` (VIM1S mounts `/mnt/games` read-only and rootfs in
RAM; the single-session board pipeline streams `weapon_bench` plus the complete
`33 MB` `Scenes.res` into an ephemeral `/root/.swat3-bench.*` directory while
symlinking `Swatdata.res` and reading `Mods/*.zip` directly off the read-only SD
partition, reproducing both the `MissionA` and as-installed SD rows without
writing to `/tmp`):

```bash
set -euo pipefail
export TMPDIR=/srv/storage/tmp
build="${BUILD_ARM64_STATIC:-build-arm64-static}"
cmake --build "$build" --target swat3port weapon_bench
data="${SWAT3_TEST_GAMEDATA:?set SWAT3_TEST_GAMEDATA}"
mods=("$data/Mods/Classic Gunshots.zip" "$data/Mods/Commander Pack.zip"
      "$data/Mods/M79.zip" "$data/Mods/Tier_One_Pack.zip")
proxy=(systemd-run --scope --quiet -p MemoryMax=1600M -p CPUQuota=400% qemu-aarch64)
"${proxy[@]}" "$build/weapon_bench" "$data"
"${proxy[@]}" "$build/weapon_bench" "$data" "${mods[@]}"

# Native Khadas VIM1S runs (1: full MissionA via Scenes.res + SD Swatdata.res;
# 2: read-only SD install as-is -> AbandonedGOTY fallback):
board_data="${VIM1S_GAMEDATA:-/mnt/games/games/SWAT3/game-xdg/swat3port/gamedata}"
[[ "$board_data" =~ ^/[A-Za-z0-9._/\ -]+$ ]]
tar -cf - -C "$build" weapon_bench -C "$data" Scenes.res | board-ssh "
  set -eu
  board_dir=\"\$(mktemp -d /root/.swat3-bench.XXXXXX)\"
  cleanup() {
    rc=\$?
    if ! rm -rf -- \"\$board_dir\" || test -e \"\$board_dir\"; then
      echo \"ERROR: failed to clean \$board_dir\" >&2
      rc=1
    fi
    exit \"\$rc\"
  }
  trap cleanup EXIT
  tar -xf - -C \"\$board_dir\"
  chmod 700 \"\$board_dir/weapon_bench\"
  mkdir \"\$board_dir/gd\"
  ln -s '$board_data/Swatdata.res' \"\$board_dir/gd/Swatdata.res\"
  ln -s \"\$board_dir/Scenes.res\" \"\$board_dir/gd/Scenes.res\"
  \"\$board_dir/weapon_bench\" \"\$board_dir/gd\"
  \"\$board_dir/weapon_bench\" \"\$board_dir/gd\" \
    '$board_data/Mods/Classic Gunshots.zip' \
    '$board_data/Mods/Commander Pack.zip' \
    '$board_data/Mods/M79.zip' '$board_data/Mods/Tier_One_Pack.zip'
  \"\$board_dir/weapon_bench\" '$board_data'
  \"\$board_dir/weapon_bench\" '$board_data' \
    '$board_data/Mods/Classic Gunshots.zip' \
    '$board_data/Mods/Commander Pack.zip' \
    '$board_data/Mods/M79.zip' '$board_data/Mods/Tier_One_Pack.zip'
"
```

## 7. PAR-W2a MissionJ load & memory budget (2026-11-18)

Measured against `MASTER-PLAN.md` §7 hardware gates (Khadas VIM1S: steady RSS
`<= 192 MB`, peak RSS `<= 384 MB`, stripped binary `<= 12 MB`) using `rusage_run` /
`rusage_run_arm64`. `PAR-W2` compacted SCN entity heap allocations from
`15,211,144 B` to `1,039,263 B` on `MissionJ` (`191,207,120 B` ->
`13,481,616 B` across the 28-SCN corpus); the 10-tick sample below verifies
peak RSS and binary size (`<= 384 MB` / `<= 12 MB`) and falls well under the
`192 MB` steady reference, while full sustained `>= 30 min` steady-state RSS
is gated in `PAR-M5/V1`.

| Run | Wall time (ms) | Peak RSS (KB / MB) | Budget / Digest |
|---|---:|---:|---|
| Stripped static ARM64 `swat3port` binary | — | 2,651,344 B (2.53 MB) | `<= 12 MB` PASS |
| ARM64 QEMU cgroup (`--mission MissionJ --screen ingame --ticks 10 --render soft`) | 5173.7 | 55,556 KB (54.25 MB) | `<= 384 MB` peak PASS (10-tick sample < 192 MB) |
| Khadas VIM1S native (`--ticks 60`, dummy) | 2131.7 | 10,744 KB (10.49 MB) | `<= 384 MB` peak PASS (< 192 MB sample) |
| Khadas VIM1S native (`--replay 300`, x2) | 20169.6 / 20166.2 | 10,744 KB (10.49 MB) | `8c35f757fdf08a60 MATCH` |
| Khadas VIM1S native (`MissionJ` SD GOTY, `--screen ingame --ticks 10 --render soft`) | 3042.2 | 42,596 KB (41.60 MB) | `<= 384 MB` peak PASS (10-tick sample < 192 MB) |

## Relay Annex on the running compositor

The ARM64 package launcher uses Wayland when the VIM1S compositor socket is
available. Use `bin/swat3port-vim1s` from the ARM64 package. It respects an
explicit `SDL_VIDEODRIVER` and falls back to KMSDRM at the console.

The original Relay Annex test mission started on the physical VIM1S with
the live compositor, GLES2 and ALSA stereo. A 120-tick run at 800×450
sampled about 88 MiB steady RSS and a 92 MiB high-water mark including
screenshot capture. The sampled ALSA device stayed in the running state
once playback started. The resizing regression verifies that GLES2
screenshots preserve the entire 800×450 canvas even when the compositor
changes the presented size.

The career and rescue tests also passed natively on the board. Measuring
GPU frame time, sim CPU cost, underruns across a complete interactive run,
and physical controls remains part of the full acceptance gate.

## Freight Records 30-minute run

The five-mission Freight Records build completed a bounded native run at
800×450 with SDL dummy video and audio and the software renderer. The run
was configured for 54,300 ticks and exited successfully in 1,810.43 seconds,
with a final framebuffer capture. All 90 resident-memory samples were
18,020 KiB, and the process peak was 22,108 KiB.

Total CPU time was 1,816.50 seconds, including software rendering and audio
mixing. That averages 1.003 cores over the run. The measurement does not
isolate simulation CPU time. The Wayland renderer, physical controls, and
ALSA playback need their own sustained acceptance run.

## Timing an ARM64 build

Add --profile to an engine command for a summary at exit. Use --ticks
for a fixed-duration mission or --replay for two repeatable passes
through the input path. In a solo run, sim_cpu_ms is the main thread's
CPU time in simulation, including AI and Spatial Awareness. Draw time
is elapsed time spent composing the view and submitting it to SDL.
Present time can include waiting for display synchronization. Neither
draw nor present time is an isolated GPU measurement.

Audio profiling counts frames, callbacks starting more than two buffer
periods apart, and mixing calls that exceeded their buffer period. The
counters identify scheduling and mixing problems. Inspect the actual ALSA
output separately when using a dummy device or interpreting device
underruns. The default engine run leaves these counters disabled.

The VIM1S launcher sets --world-percent 40. With an 800×450 output, the
3D view renders at 320×180 and scales to the original output. The HUD, menus
and briefings still draw at 800×450. Pass --world-half for 400×225 or
--world-full to keep the original 3D resolution. The profile reports
both resolutions and tests compare deterministic replays across scales.

### Signal Vault measurements on the physical board

| Wayland/ALSA at 800×450 output | 3D view | Mean draw time | Presented frames per second |
|---|---:|---:|---:|
| Full-resolution profile | 800×450 | 104.30 ms | 9.4 |
| Half-resolution profile with optimized copying | 400×225 | 36.46 ms | 26.7 |
| VIM1S launcher default | 320×180 | 30.16 ms | 29.4 |

The default ran for 180 simulation ticks, presented 179 frames and had
264 ALSA callbacks. No callback exceeded its mixing budget or started
more than two periods apart. Peak RSS was 94,004 KiB including startup
and screenshot capture. The separate offscreen Panfrost replay used
360 simulation calls across two passes. Simulation, AI and Spatial
Awareness took 64.46 ms of thread CPU in total. It presented 346 frames
in 12.16 seconds and both replay hashes matched the half-resolution
run. These measurements are scoped to Signal Vault and the sampled input.

The 30-minute offscreen Panfrost run encountered allocation errors in
its first pass. After 518 seconds and 15,397 simulation ticks, the test
was stopped. The process used at most 88,584 KiB of RSS. The Panfrost
client separately reported about 1.25 GiB of allocated buffers before
termination. Available system memory recovered when the process exited.
For unattended simulation use the dummy video driver and `--render soft`.

### Generator Hall on the physical board

The native campaign test completed all seven assignments in 8.22 seconds
with video disabled. All eight 90-tick replay cases matched the Linux
host. Generator Hall took 6 ms to load and averaged 0.008 ms per tick
for five propagation queries.

The Wayland/GLES2 build drew a 320×180 world into an 800×450 HUD in a
6.07-second run with ALSA. It presented 179 frames, about 29.5 per second,
with a mean draw time of 25.05 ms. ALSA completed 263 callbacks without
a late start or an over-budget mix.

A separate 30-minute Wayland/GLES2 run with ALSA completed two
27,000-tick passes through the Generator Hall replay. Both produced
`adc34af123fdeb69`. The game presented 53,676 frames at about 29.8 FPS.
It recorded no dropped frames, late starts, or over-budget mixes across
77,528 ALSA callbacks. Peak process RSS was 94,060 KiB. Across 119
samples, Panfrost reported between 144,740 and 145,892 KiB allocated,
with at most 16,868 KiB resident. Low-priority headless checks ran
during part of the session.

The subsequent controller build was exercised in the VIM1S game loop
with scripted SDL controller events. The test used the utility menu,
rescued the mechanic, shut down the generator, and reached the debrief
with Wayland and ALSA active.

### Room acoustics

The seven-mission campaign test checked timed reflections in all 20
rooms. On the VIM1S, a 512-frame mixer probe with 16 active voices
and three echoes per voice used 0.617 ms of thread CPU on average
and 0.636 ms at peak over 700 blocks. Each block has a 23.220 ms
time budget at 22,050 Hz.

The scripted Generator Hall playthrough completed with Wayland and
ALSA. The game presented 305 frames and processed 494 ALSA callbacks
without late starts or over-budget mixes. All eight 90-tick campaign
cases matched Linux with the current build. The propagation benchmark
averaged at most 0.011 ms per tick across the seven missions.

### East Gate Terminal

The eight-mission playthrough checks the acoustic impulse response in
all 23 rooms. East Gate Terminal took 6 ms to load and the five-query
propagation benchmark averaged 0.009 ms per tick on the VIM1S.

The scripted SDL input run secured the controller while in Dispatch,
then completed the mission in the Exit Platform cell. It presented
195 frames across 195 simulation updates before debrief, with a mean
draw time of 24.557 ms at 800×450 output and 320×180 world rendering.
The run recorded 349 ALSA callbacks without late starts or over-budget
mixes.

### Field Campaign Spatial Awareness benchmark

The probe accepts the same supplemental directories as the game and measures
each listed insertion, including both entrances to Signal Vault.

```sh
cmake --build <arm64-build-dir> --target sa_bench
./sa_bench field-campaign/packs/RelayRecovery \
  --mission-pack field-campaign/packs/ServiceCorridor
```

For each entry it measures scene load and two sets of 120 ticks. Each tick
rotates a footstep source among the player and active characters and measures
propagation to the other characters. The first set uses the mission's initial
door state. The second opens all tracked acoustic doors. The command exits
with a failure status if any load exceeds five seconds or either propagation
average exceeds 1.5 ms per tick.

The VIM1S run covered eight maps and nine entries from the unpacked Field
Campaign bundle. With the bundle in the board's temporary filesystem, the
slowest load was 6.9 ms. The slowest mean propagation was 0.011 ms per tick
across both door conditions. The campaign playthrough applies the separate
functional checks for sight, sound direction, NPC behavior and objectives.

The unpacked launcher also ran 150 simulation ticks per entry on the physical
Wayland compositor with GLES2 and ALSA, at 800×450 output and 320×180 world
resolution. The nine runs presented 149–150 frames each. There were no
reported draw or present failures and no late audio starts or callback mixes
over budget. The highest sampled process peak was 90,344 KiB. These runs
started at each insertion and complement the controller and objective
playthroughs.

The complete private SWAT 3 compatibility catalog loaded 28 maps and 53
entries. Its slowest case was the third entry of Mission T, with 858.0 ms
load and 1.448 ms per tick for 31 propagation queries with all tracked
doors open. The native and Linux runs covered the same entry list.

#### Ordered portal adjacency

Acoustic propagation traverses only the portals attached to each visited
room. The graph keeps insertion order so equally costly passages retain
their prior precedence. Door state still comes from the same portal records.

A paired VIM1S benchmark over 28 compatibility maps and 53 entries measured
a worst mean of 1.465 ms per tick before the indexing change and 1.216 ms
after it. The slowest entry in both runs was Mission T entry index 2. The
eight original maps and nine entries passed their benchmark at 0.012 ms per
tick or less. Before-and-after hashes of level, filter, reverb, direction,
and route length matched for all 62 entries on each of Linux and VIM1S.

#### Mission V compiled portals

The native compatibility suite checked 1,865 compiled room transitions
across the 28 installed missions. Mission V uses 42 of them and links
two to physical door panels. The two packaged 90-tick entry replays
matched x86-64. The native propagation probe averaged at most 0.267 ms
per tick for Mission V. The worst mean in the complete 53-entry
compatibility run was 1.256 ms per tick.

The stock Mission V scene fell below the 30 Hz visual target on the board.
In a 300-tick Wayland/GLES2 run, 320×180 world rendering averaged 153 ms per
frame and presentation averaged 0.51 ms. At 200×113, drawing still averaged
105 ms. Both used 800×450 output and ALSA. The preceding engine measured
154 ms per frame at 320×180 in the same mission.

#### Front-to-back world rasterization

The texture cache indexes names and color-key modes while keeping entry
addresses and allocation order stable. Whole polygons outside a common
clip plane are rejected early, and fully visible polygons project directly.
Larger scenes sort world faces by their nearest camera-space depth.
Overlapping faces at equal inverse depth use their original file order.
The rasterizer skips a polygon only when its projected bounds are covered
by nearer depth tiles with a conservative margin.

The native scene-only run compared three warmed spawn views per installed
mission at 320×180. All 84 color and depth hashes matched the prior
renderer. Mean drawing time across the 28 missions decreased from 110.4
to 72.7 ms per frame. Mission V dropped from 104.1 to 59.0 ms in that
probe. The 300-tick Wayland run, which also renders characters and the HUD,
dropped from about 153 to 91 ms of drawing per frame at the same
resolution. Mission V remains below the 30 Hz visual target.

#### OpenGL ES 3 world rendering

The VIM1S launcher draws static world geometry in a separate OpenGL ES 3
context. Pass `--gpu-world` when invoking the engine directly.
The GPU returns color and inverse depth to the canvas. The existing
renderer then draws moving doors and other submodels, characters, and
the HUD. The simulation still uses the original collision and acoustic
geometry. A missing ES 3 context or an unsupported scene automatically
falls back to the CPU. Pass `--cpu-world` to select the CPU path explicitly.

In two paired 180-tick Mission Y runs on the VIM1S, the CPU world path
reached 11.17–11.28 gameplay fps and the Mali-G31 path reached 28.84–28.91
fps. Both rendered at 320×180 world resolution and 800×450 output. The
replay digest matched in all four runs.

A four-view depth comparison per installed mission ran on both Linux and
the VIM1S. All 112 views on each system drew with ES 3, and rendering
preserved the simulation digest. On the board, 0.13% of pixels occupied
by geometry in either renderer differed in inverse depth by more than
2%. In the three warm views per map, static world rendering averaged
21.2 ms on ES 3 and 60.6 ms on the CPU at 320×180.

The 300-tick Mission V Wayland run at 800×450 output averaged 51.2 ms
per draw, down from 91.0 ms, and presented 206 frames in 11.94 seconds.
The first draw took 1.24 seconds, including 0.83 seconds to prepare and
upload the map. Full gameplay remains below the 30 Hz visual target on
this map. The software renderer is the reference for pixel-exact tests.

#### Indexed world geometry and reuse at a fixed viewpoint

The ES 3 world mesh uses indexed triangles so each polygon uploads one
vertex per corner. The renderer reuses its last color and depth readback
when the scene, camera, field of view, and flashlight are identical.
Moving doors, characters, and HUD elements use the current frame.

The VIM1S matched all 112 color and depth digests against the previous
ES 3 renderer across four views per installed mission. The per-mission
simulation digests also matched. With changing views, the mean warm
static-world draw fell from 21.3 to 19.9 ms across the 28 maps. At a
fixed viewpoint, the full Mission V run fell from 51.4 to 26.6 ms per
draw and presented 266 frames in 11.78 seconds. The 30 Hz visual target
remains open on the larger maps.

#### Character projection and scene scaling

The actor renderer transforms each posed mesh position once per draw. It
checks whether existing depth fully hides the projected mesh and preserves
material lookup order. Opaque nearest-neighbor scaling reuses source column
indices and repeated rows when the two buffers are disjoint. The launcher
still renders a 320×180 world at 800×450 output.

The physical Mission Y comparisons used Wayland, ALSA, and the optional ES 3
world path. The figures include scene upload. The moving camera test runs
the deterministic input replay twice.

| Mission Y run | Previous draw | Optimized draw | Previous fps | Optimized fps |
|---|---:|---:|---:|---:|
| 600 simulation ticks, fixed player view | 44.96 ms | 20.65 ms | 19.8 | 26.1 |
| Two 180-tick input replays | 74.70 ms | 39.71 ms | 8.5 | 15.6 |

Linux and VIM1S each matched 496 in-game color, depth, and replay probes
across 36 maps and 62 entries against their previous build.
The input replays produced the same simulation digest. Both runs reported
zero late audio callbacks and zero mixes over budget. Moving-camera
performance on larger maps remains below the 30 fps target.

#### Movement and impact checks

Movement tests a polygon plane before classifying its material. The
ballistics trace classifies a face once the impact reaches the polygon.
Both paths keep their original face order and use the same material
filters and door checks.

Linux comparison covered 15,872 moves and 992 traces in 62 entries across
36 maps. Every compared result matched, including 928 blocked moves,
361 impacts and per-entry replay digests. The cgroup-limited ARM64 proxy
also matched the movement checks across all 62 entries and the Mission Y
trace checks.

On the physical VIM1S, two 180-tick Mission Y replays at 320×180 world
resolution and 800×450 output took about 1.21 seconds of simulation CPU,
down from 3.95 seconds. The longest simulation tick fell from 109 to
44 ms. Presented frame rate rose from 15.6 to 20.6 fps across the same
replay, with the simulation digest unchanged. The fixed-view 600-tick
run presented 586 frames in 20.82 seconds (28.1 fps). ALSA reported zero
late audio callbacks in both tests.

#### Frame cadence during gameplay

The ES 3 path uploads positions separately from the world shading inputs.
On little-endian ARM64, it copies four pixels at a time from the color
and depth attachments. Actor meshes wholly behind the near plane end
early. Fully hidden meshes retain the order of their first material lookups.

With --profile, the gameplay FPS is the cadence of successful application
present calls within a scene. It tracks gaps and skipped simulation ticks
between those frames. Overall elapsed time and frame totals still include
mission loading and preparation.

In two 180-tick Mission Y replays on the VIM1S, average draw time fell
from 38.47 to 34.80–34.85 ms at 320×180 world resolution and 800×450
output. Gameplay cadence rose from 24.27 to 26.49–26.52 fps. The same
replay at --world-percent 30 (240×135 world) reached 28.28 fps. The
replay digest matched at both resolutions, and the launcher uses 40
percent by default.

Both Linux and the VIM1S matched 496 color, depth, and replay samples
across all 36 maps and 62 entrypoints. The native Spatial Awareness
benchmark measured a worst-case mean of 1.243 ms per tick. The Mission Y
profile also recorded an early frame gap of 261–268 ms. The first five
ticks spent about 128–129 ms in audio updates, including around 90 ms
loading ambient sources.

#### Archive lookup and first-frame timing

ZIP archives index normalized full paths and basenames at mount time.
Matching names still take the last entry in the winning archive, and
queries retain their existing loose-file and mission precedence. Audio
clips decoded at the mixer rate use the decoded PCM directly. The first
successful gameplay present establishes the new scene’s tick clock.
The 320×180 world uses the exact opaque 2.5× expansion to 800×450.

Across 36 maps and 62 entrypoints, Linux and VIM1S each matched the
previous build’s mixed PCM, captions and replay checks. On the VIM1S,
the total first-tick audio CPU over those entrypoints fell from 4.78 s
to 1.72 s. In Mission Y, the first GPU upload fell from 718 ms to
379–385 ms. Ambient initialization fell from about 90 to 22 ms, and the
longest gap between presented gameplay frames fell from about 270 to
162 ms. At 320×180 the two replay runs measured
27.57–27.61 gameplay fps. The 240×135 run reached 28.59 fps and used
the same replay digest.

#### Movement and AI sight geometry

Mission loading prepares compact floor and wall surfaces for movement.
The queries keep the original bounds, height thresholds, material rules,
and moving-door checks. The AI checks whether a segment reaches a face
before classifying the face material.

Across 36 maps and 62 entrypoints, both builds agreed on 15,872 movement
checks and 6,944 AI visibility checks. The installation tests compare
cached movement with decoded-scene queries and cover a known static wall
in Mission Y.

On the VIM1S, the longest Mission Y simulation tick fell from 42.8 ms
to 11.4–11.8 ms. Two runs of the 180-tick replay at 320×180 world
resolution and 800×450 output reached 28.60–28.72 gameplay fps, up
from 27.53. The 360-tick replay reached 28.18 fps at the same resolution.
At 240×135 the short replay reached 29.33 fps with the same digest.
The unpacked VIM1S package reached 28.73 fps at 320×180 and peaked
at about 132 MiB of resident memory during the sampled replay.

#### Frame upload to SDL

The GLES2 present path converts canvas words to RGBA in a vectorizable
loop. The test reads back moving frames at 641×481 alongside the two
even widths and checks pixel color and frame replacement.

In two paired 360-tick Mission Y runs on the VIM1S at 320×180 world
resolution and 800×450 output, average draw time fell from 34.74–35.02
ms to 33.33–33.50 ms. Gameplay cadence rose from 27.16–27.43 to
27.94–28.20 fps. All four replay digests matched. The unpacked release
reached 28.96 fps in the same replay and recorded no late starts or
over-budget audio callbacks. The propagation benchmark covered 36 maps
and 62 entry points. The slowest entry averaged 1.243 ms per tick.

## Campaign with an installed SWAT 3 copy

Run this command from the extracted Field Campaign bundle.

```sh
./start-vim1s.sh --with-installation "/path/to/SWAT3/gamedata"
```

The path is the directory the port already uses as SWAT 3 game data.
Choose Career Mode in the main menu. This launch puts the installed
missions in their existing catalog order before Relay Recovery and
Service Corridor. Briefing, roster, loadout, debrief, and saving work
across chapters. On a contact-free training map, open the debrief and
choose Complete Training to advance. Both launch modes enable OpenGL ES 3
world rendering by default.

The combined career has a separate automatic save. Run the same command
to resume it. Launching without `--with-installation` opens the eight
authored assignments as a standalone campaign. The bundle supplies
those mission packs and reads an installed copy from the given path.

### Brush visibility in dense scenes

The software brush pass keeps the first texture lookup in scene order. Once
the texture cache is warm for that scene, it skips unrotated brushes whose
bounds lie entirely outside the viewport or behind the near plane. Rotated
brushes still use the per-polygon clipper.

In a paired 240-tick Wayland/GLES2 replay at 320×180 world resolution and
800×450 output, the training map rose from 25.05 to 27.85 gameplay FPS.
Mean draw time fell from 37.87 to 32.25 ms. Mission Y and Mission V remained
within 0.1 FPS of the baseline. All three replay digests matched, and ALSA
recorded zero late starts or over-budget callbacks. The 30 FPS target is
still open.

Color, inverse depth, texture-cache counts, and simulation hashes matched
the baseline on 496 sampled views covering 36 maps and 62 entry points in
each Linux renderer.

### Brushes hidden by the world

On dense maps at handheld resolutions, the brush pass checks the minimum
inverse depth per screen tile after drawing the GPU world. It skips an
unrotated brush only when every tile in its padded projected bounds has
closer world geometry. Holes, intersecting bounds, and rotated brushes
continue through the existing renderer.

At 320×180 world resolution and 800×450 output, the training map rose from
24.80 to 26.34 FPS in a 90-tick replay and from 27.76 to 28.48 FPS in a
240-tick replay. Mean draw time in the longer run fell from 32.38 to
29.02 ms. The two replay digests matched their baselines. This leaves the
stable 30 FPS target open.

The Linux comparison matched color and inverse depth for 496 views in
each renderer. Another 48 GPU views matched on the VIM1S. A synthetic test
covers a brush becoming visible when the closer world panel is removed.

### Indexed BMP loading

Indexed bitmaps apply the color key once per palette entry. Plain and RLE
pixels then copy the resulting RGBA color by index. Missing palette entries
keep the same black and transparency rules.

On the VIM1S, decoding the training map’s 73 indexed BMPs took 11.08 ms
per pass, down from 26.57–26.62 ms. All decoded pixels matched across the
three color-key modes. In two 90-tick Wayland replays per build, the longest
draw fell from 452–453 ms to 433–440 ms. Replay hashes matched and gameplay
cadence stayed near 26 FPS in those short runs.

### Floor and wall movement queries

A bounded grid indexes the existing floor and wall bounds on the XZ plane.
Each query checks the relevant cell in scene order with the same height and
collision rules. Small or unsuitable scenes use the existing surface scan.

Linux comparison matched 15,872 movement results and replay traces across
36 maps and 62 entry points. On the VIM1S, 96,000 repeated training-map
probes across its three entries dropped from 8.24 s to 0.60 s of CPU time.
Each entry matched the previous movement and replay hashes.

### Static geometry traces

The simulation groups static faces in scene order and skips a group when the
trace cannot reach its bounds. The original face tests and tie order still
select hits. Dynamic doors and characters use their existing queries.

Linux comparison matched 3,968 traces across 36 maps and 62 entry points,
including hit distances, decals, and final simulation digests. On the VIM1S,
the training map replay reduced total simulation CPU from 519 ms to 380 ms
across two 240-tick runs. Cadence moved from 28.56 to 28.68 FPS with the same
replay digest and no late audio callbacks. The 30 FPS target remains open.

### Spatial Awareness door queries

Scene loading records door submodels in their original order. Sight queries
reuse that list and check the same projected row bounds as the polygon test.
Compiled and inferred passages reuse the same door IDs. Scenes without a
matching cache can still scan their entities directly.

The Linux comparison matched 17,856 line checks and the visibility results
across 36 maps and 62 entry points. CPU time for the line checks fell from
2.25 s to 1.85 s. Tests also cover both projected row axes, the 25% opening
threshold, missing models, and replacement scenes.

### Animation track lookup

Character meshes index bone names once when loaded. Sampling animations
uses the same names, first-match order, and pose interpolation.

Two paired VIM1S runs sampled 39,808 Mission Y poses each. CPU time fell from
1.07–1.08 seconds to 0.40–0.41 seconds, and the sampled pose hashes matched.
The 180-tick gameplay comparison remained near 29 FPS at 320×180 world
resolution and 800×450 output. The sustained 30 FPS target remains open.

### Wave 12 lighting, shadows, and 3D sight/LOS block culling (2026-11-24)

Wave 12 adds baked `.s4m` ray-cast BSP lightmaps, `StaticMeshInstance` vertex
colors, 3D room-responsive actor/viewmodel shading (`swat3_floor_light_cache`
`32×32` XZ floor grid), radial-Gaussian floor contact shadows, LOS-clamped
teammate flashlights, `uint32_t` SA floor-grid polygon indices above `65,535`
faces, `256`-face SA sight-block AABB culling (`prepare_sight_blocks`), and
`16`-face `sim->trace_blocks` AABB culling across AI door LOS, flashlight/item
LOS, thrown-item bounce/floor probes, and interact raycasts.

* **`[box]` ARM64 VM (`vim1s-vm`, 2× 2.0 GHz ARM64 cores, 972 MiB RAM):**
  * `sa_bench` across the 8-map / 9-entry Field Campaign: slowest load `1.1 ms`,
    slowest propagation `0.001 ms/tick` (**SA budget PASS**).
  * `swat3port-static` @ `--world-percent 40` (`320×240` → `800×600`, lightmaps +
    floor shadows + `--flashlight`, 600 ticks each on `relayannex`, `signalvault`,
    `eastgate`): `dropped = 0`, `draw_avg_ms = 10.06–11.90 ms/frame`,
    `gameplay_cpu_cores = 0.290–0.340`, `process_peak_rss_kib = 19,308–20,908 KiB`
    (`18.9–20.4 MiB`), `mix_over_budget = 0`.
  * `swat3port-static` @ `800×600 --world-full`: `dropped = 0`,
    `draw_avg_ms = 13.82 ms/frame`, `gameplay_cpu_cores = 0.384`,
    `process_peak_rss_kib = 20,692 KiB`.
* **`[hw]` Physical Khadas VIM1S status:** the board is currently flashed with
  the production SPI NOR console OS (`ADR-0013`), which omits `dropbear` SSH
  until booted from a `vim1s_dev` SD/USB image (`oowow_mode=0x1`). Re-running
  Wayland/KMSDRM + Mali-G31 Panfrost GLES2/ES3 timing on physical silicon with
  the Wave 12 build (`dist/swat3-port-0.1.0-arm64.tar.gz`) remains the open
  on-board hardware confirmation step (`PAR-V1`).

### Physical Khadas VIM1S hardware verification & unlocked FPS results (2026-11-24, `PAR-V1` closed)

Verified directly on the physical Khadas VIM1S (`Linux vim1s-console 7.0.0+ #3 SMP
PREEMPT aarch64`, `Buildroot 2025.02.19`, `/run/wayland-0` under
`vim1s-compositor`, Debian Mesa `Mali-G31 (Panfrost)` ES3, ALSA `plughw:0,0`
`axg-sound-card`) with full `28`-mission SWAT 3 GOTY assets:

* **On-board determinism (`--replay 300`, `swat3port-static`):**
  `run1=8c35f757fdf08a60 run2=8c35f757fdf08a60 MATCH` (matches QEMU and `x86_64`).
* **On-board Spatial Awareness (`sa_bench`, `28` retail maps, `53` entry points):**
  slowest load **`513.4 ms`** (`missiont` entry 0), slowest steady-state
  propagation **`1.225 ms/tick`** (`missiont` entry 2, `MissionY` `0.807 ms/tick`)
  — **`SA budget PASS`**.
* **Live Wayland + Mali-G31 Panfrost ES3 + ALSA `plughw:0,0` profiles (`240` ticks, `800×600` output unless noted):**

| Mission & options | World size | Gameplay FPS | Draw avg (ms) | Present avg (ms) | Peak RSS (KiB) | ALSA late / over-budget |
|---|---:|---:|---:|---:|---:|---|
| `MissionA --gpu-world --world-percent 25 --no-vsync` | 200×150 | **48.57 FPS** | 20.346 | 0.510 | — | `0 / 0` (`365` cb) |
| `MissionA --gpu-world --world-percent 30 --no-vsync` | 240×180 | **42.55 FPS** | 23.315 | 0.498 | — | `0 / 0` (`366` cb) |
| `MissionA --gpu-world --world-percent 35 --no-vsync` | 280×210 | **37.33 FPS** | 26.669 | 0.489 | — | `0 / 0` (`366` cb) |
| `MissionA --gpu-world --world-percent 35 --no-vsync --script interior` (moving, `148` ES3 renders) | 280×210 | **20.74 FPS** | 44.865 | 0.487 | — | `0 / 0` (`366` cb) |
| `MissionA --gpu-world --world-percent 40 --no-vsync` | 320×240 | **34.17 FPS** | 29.200 | 0.496 | 117,984 | `0 / 0` (`367` cb) |
| `MissionA --gpu-world --world-percent 40` (VSync 60 Hz) | 320×240 | 29.61 FPS | 29.951 | 4.651 | 120,200 | `0 / 0` (`371` cb) |
| `MissionA --gpu-world --world-percent 50` (VSync) | 400×300 | 26.08 FPS | 38.367 | 0.586 | 119,064 | `0 / 0` (`367` cb) |
| `MissionA --gpu-world --world-full` (VSync) | 800×600 | 9.84 FPS | 104.703 | 0.502 | 128,008 | `0 / 0` (`378` cb) |
| `MissionA --cpu-world --world-percent 40` | 320×240 | 9.59 FPS | 104.478 | 0.517 | 113,884 | `0 / 0` (`368` cb) |
| `MissionY --gpu-world --world-percent 40` | 320×240 | 19.78 FPS | 52.679 | 0.582 | 133,804 | `0 / 0` (`389` cb) |
| `AbandonedGOTY --gpu-world --world-percent 35 --no-vsync` | 280×210 | **47.87 FPS** | 20.991 | 0.494 | — | `0 / 0` (`380` cb) |
| `AbandonedGOTY --gpu-world --world-percent 40` (VSync) | 320×240 | 29.75 FPS | 23.055 | 11.932 | 127,660 | `0 / 0` (`384` cb) |
| `MissionA --gpu-world --world-percent 40 --no-vsync` (`640×480` out) | 256×192 | **43.88 FPS** | 22.635 | 0.479 | — | `0 / 0` (`366` cb) |

* **Persistent console deployment updated (`/mnt/games/games/SWAT3/`):** opened
  atomically via `/usr/sbin/storage-mount saves_open_rw`, updated stripped
  `bin/swat3port` (`1.3M`), `bin/swat3port-static` (`3.5M`), complete `32.3M`
  `28`-mission `Scenes.res`, and `launch.sh` (`--render gles2 --gpu-world --world-percent 35 --no-vsync`, backup at `launch.sh.bak-20261117`),
  then re-locked read-only via `saves_close_rw` (`/dev/mmcblk1p1 ext4 ro,noatime`).
  Screenshots verified cleanly on HDMI/Wayland (`vim1s_missiona.png`,
  `vim1s_missiona_wp35.png`, `vim1s_missiony.png`, `vim1s_abandoned.png`).

### SWAT 3 1:1 Menu Shell & Full In-Game SWAT 4 Visual / Mocap Update (2026-11-24, `[hw]`)

* Atomically updated stripped binaries under `/mnt/games/games/SWAT3/bin/` via `storage-mount saves_open_rw` / `saves_close_rw`:
  * `bin/swat3port` (`1,445,736` bytes, `SHA-256: dc8fe691aa1eb54030679310e9a58d0cc2193f39b7cb49d9f04f2dd7f38e4fd8`)
  * `bin/swat3port-static` (`3,700,144` bytes, `SHA-256: 1ff626cd374a4b60e5c09a4d1a65eeb5fa1a003ea88fc33ec49790efa6206a8d`)
* Hardware determinism re-verified on VIM1S after deployment (`MissionA --replay 300`):
  * Dynamic (`ld-linux-aarch64.so.1` + `/mnt/programs`): `run1=c71932cb8d2e4b21 run2=c71932cb8d2e4b21 MATCH`.
  * Static (`swat3port-static`): `run1=c71932cb8d2e4b21 run2=c71932cb8d2e4b21 MATCH`.

### All-73-Map Parity, Teammate Pathing, Voices & Enemy AI Overhaul Update (2026-11-26, `[hw]`)

* Atomically updated stripped binaries under `/mnt/games/games/SWAT3/bin/` via `board-cp push` (`saves_open_rw` / `saves_close_rw`):
  * `bin/swat3port` (`1,511,272` bytes, `SHA-256: cf57a97dbc25d42249f4c82f0a112e20d8b43bc7738313d907223f20e5264f3c`)
  * `bin/swat3port-static` (`3,700,144` bytes, `SHA-256: 0516322c997ae3c1f156d244232daedc9ad9ac6c4f6fcc9f9e588095e227953a`)
* Hardware determinism verified bit-identical to `x86_64` on VIM1S after deployment (`MissionA --replay 300`):
  * Dynamic (`ld-linux-aarch64.so.1` + `/mnt/programs`): `run1=a0191095b132649d run2=a0191095b132649d MATCH`.
  * Static (`swat3port-static`): `run1=a0191095b132649d run2=a0191095b132649d MATCH`.

### Khadas VIM1S 3P Grip Fix, CPU/GPU Pipeline Optimization & Suspect AI Parity (2026-11-27, `[hw]`)

* **Source revision:** pre-commit working tree on top of `6862644` (comprising the render, sim/HUD, and suspect AI changes subsequently split into commits `da6283c`, `e9a3caa`, and `c25c5a1`, plus the pre-refactor 3P retail `.gsm` grip fix).
* **Fixes & optimizations:**
  * Fixed floating 3rd-person `.gsm` weapons by removing double inversion of pre-inverted `item->grips[]`; commit `a20aaf1` later refactored this into `swat3_gsm_attach_preinverted` + `src/ui/ui.c` dispatch without changing the render/sim/AI paths measured below, and its hardware deployment is tracked in the 2026-12-01 section.
  * VIM1S CPU & Mali-G31 Panfrost optimization: indexed `swat3_sim_segment_blocked_by_wall` via `sim->wall_grid` with segment AABB culling, simplified ES3 world rendering to 2 contiguous Early-Z batches (`opaque_prog` without `discard` + `cutout_prog`, guarded by `if(ndlights>0)`), restored GPU/CPU brush overlap for `nsubmodels <= 32` (`BRUSH_OVERLAP_MAX_MODELS = 32`), added NEON `vrev32q_u8` / `tile_min_inv_z` / `twenty_for_seven` (`280×210` -> `800×600`) blitter paths, added depth-grid NPC/weapon pre-culling while preserving animation metadata and 1-shot death poses, and consolidated HUD font marking.
  * Restored SWAT 3/4 suspect tactical parity (no wallhacks, nearest-visible-SWAT targeting, bystander/hostage fire discipline, lateral cover seeking with `36.0f` step-down, directional door opening, 18-tick sidearm draw, room/LOS/acoustic accomplice alerting).
* **Host & QEMU verification:** Release `74/74` passed, ASan/UBSan `16/16` passed, `qemu-aarch64` `4/4` passed (`gameplay`, `spatial_awareness`, `swat4_sim`, `ai_behaviors`).
* **Atomically deployed stripped binaries under `/mnt/games/games/SWAT3/bin/` (`storage-mount saves_open_rw` / `saves_close_rw`, `/dev/mmcblk1p1 ext4 ro,noatime`):**
  * `bin/swat3port`: `1,511,272` bytes (`SHA-256: 4f7e1785f4e92e9d5f93591a1f8528de94c7e9b1b6053c4609ae5650f3a57413`)
  * `bin/swat3port-static`: `3,765,680` bytes (`SHA-256: d75ad778e6332da31e7c69ff9d9de283125cc288cfe73b01e6e9a0438b557cfe`)
* **Triple bit-identical determinism (`MissionA --replay 300`, `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`):**
  * `x86_64`: `run1=ad7200ed68da5eb9 run2=ad7200ed68da5eb9 MATCH`
  * VIM1S dynamic (`ld-linux-aarch64.so.1` + `/mnt/programs`): `run1=ad7200ed68da5eb9 run2=ad7200ed68da5eb9 MATCH`
  * VIM1S static (`swat3port-static`): `run1=ad7200ed68da5eb9 run2=ad7200ed68da5eb9 MATCH`
* **Live Wayland + Mali-G31 Panfrost + ALSA `plughw:0,0` benchmarks (`800×600 --render gles2 --gpu-world --no-vsync`, `dropped = 0`, ALSA `0 / 0`, SoC `43.4°C -> 44.3°C`):**

| Mission & options | World size | Before FPS | After FPS | Draw avg (ms) | Sim CPU (ms) | Peak RSS (KiB) | ALSA late / over-budget |
|---|---:|---:|---:|---:|---:|---:|---|
| `MissionA --world-percent 35` (`240`t) | 280×210 | 27.27 | **28.81** | 30.397 | 1006.182 | 116,284 | `0 / 0` (`371` cb) |
| `MissionA --script interior --world-percent 35` (`180`t) | 280×210 | 21.02 | **22.89** | 35.819 | 1221.122 | 116,432 | `0 / 0` (`285` cb) |
| `MissionA --script interior --world-percent 40` (`180`t) | 320×240 | — | **19.22** | 42.598 | 1240.933 | 116,904 | `0 / 0` (`287` cb) |
| `MissionB --script interior --world-percent 35` (`180`t) | 280×210 | 14.76 | **20.77** | 42.748 | 1253.154 | 133,512 | `0 / 0` (`303` cb) |
| `MissionY --script interior --world-percent 35` (`180`t) | 280×210 | 14.91 | **20.08** | 45.604 | 649.152 | 127,132 | `0 / 0` (`300` cb) |
| `AbandonedGOTY --world-percent 35` (`240`t) | 280×210 | — | **45.43** | 21.860 | 323.308 | 125,716 | `0 / 0` (`385` cb) |
| `AbandonedGOTY --script interior --world-percent 35` (`180`t) | 280×210 | — | **27.71** | 34.171 | 697.998 | 128,012 | `0 / 0` (`301` cb) |

### Final Commit Series & Release Packaging Verification (2026-12-01, [host/qemu])

* **Finalized commits on `main`** — `da6283c` (render/GLES2/GPU-world/rasterizer), `e9a3caa` (sim wall grid and HUD raycast/blitting), `c25c5a1` (SWAT 3/4 suspect AI parity, directed portal sound routing, v12 AI snapshot), and `a20aaf1` (`swat3_gsm_attach_preinverted` 3P retail GSM weapon grip fix).
* **Full test verification (`a20aaf1`)** — Host Release `74/74` passed, host ASan `74/74` passed (`198.74 s`), and `qemu-aarch64` `4/4` passed (`1.22 s` for `gameplay`, `spatial_awareness`, `swat4_sim`, and `ai_behaviors`).
* **3-way bit-identical determinism (`a20aaf1`, `MissionA --replay 300`)** — `run1=ad7200ed68da5eb9 run2=ad7200ed68da5eb9 MATCH` across `x86_64`, dynamic `arm64` (`qemu-aarch64`), and static `arm64` (`qemu-aarch64`).
* **Visual check (`a20aaf1`)** — `MissionA --script porch` (`800x600`, `--ticks 30`) verified that flanking SWAT officers held their M4 carbines in hand with no floating weapon geometry.
* **Cross-built ARM64 stripped binaries (`aarch64-linux-gnu-gcc`)** — The dynamic binary lists `libm.so.6`, `libSDL2-2.0.so.0`, and `libc.so.6` in `DT_NEEDED`. All imported `SDL_*` symbols are compatible with board SDL2 2.30.0.
* The 2026-12-02 `363a090` release below supersedes these local `dist/` snapshots.

  The stripped binaries are `swat3port` (dynamic, `1,576,888` bytes) and `swat3port-static` (static glibc, `3,765,600` bytes). Their SHA-256 digests follow.

  ```text
  6d6e4e6c9213c2ca0fe1502e64284ce749b2867c52e28c0e7dda5af2cc7b18bb  swat3port
  ebd6520050b718922cafc57e157b9d9d5d7846fb9a9e7066f3ed03d153d11270  swat3port-static
  ```
* **Hardware deployment status** — The Khadas VIM1S was unreachable during the 2026-12-01 `a20aaf1` packaging pass via the Cloudflare tunnel, Mac USB VM, and Wi-Fi. Live atomic installation of the `a20aaf1` stripped binaries to `/mnt/games/games/SWAT3/bin/` (`storage-mount saves_open_rw` / `saves_close_rw`) is pending board power-on.

### Full Parity Upgrade & Release Packaging Verification (2026-12-02, [host/qemu])

* **Commit `363a090` on `main`** added 12 SWAT 3 `.scn` world entity classes (`Mover`, `fan`, `DiscoBall`, `SwingDoor`, `SecurityCam`, `Zapper`, `Info_Explosion`, `Info_Effect`, `Launcher`, `Rain`, `Rat`, `LitActor`) with v13 lockstep snapshots, single-bounce planar mirror reflections, and a batched ES3 GPU dynamic actor/viewmodel/decal pass (`--gpu-actors`). Native widescreen flags `--hd` (`1280x720`) and `--fhd` (`1920x1080`) use a centered 4:3 shell layout. The commit also added articulated 5-point ragdoll collapse physics, breakable glass panels with shard particles, volumetric CS gas/smoke/spark/muzzle emitters, distance fog with Blinn-Phong/Fresnel specular shading, a live 4-officer Helmetcam PiP strip, a controllable Sierra 1/2 Sniper viewport (`PgUp`/`PgDn`), and SWAT 4 suspect tactics (fake surrender and re-arm, flee and hide, and hostage shield).
* **Full test verification (`363a090`)** — Host Release passed `77/77` (`71.12 s`). Host ASan passed `7/7` new or changed tests (`2.52 s` for `render`, `gpu_world`, `world_entities`, `physics_fx`, `swat4_tactics`, `ai_behaviors`, and `mp_parity`). `qemu-aarch64` passed `7/7` (`1.85 s` for `gameplay`, `spatial_awareness`, `swat4_sim`, `ai_behaviors`, `world_entities`, `physics_fx`, and `swat4_tactics`).
* **3-way bit-identical determinism (`363a090`, `MissionA --replay 300`)** — `run1=3227774a38e97eb6 run2=3227774a38e97eb6 MATCH` across `x86_64`, dynamic `arm64` (`qemu-aarch64`), and static `arm64` (`qemu-aarch64`).
* **Visual check (`363a090`)** — `MissionA --script porch --hd` (`1280x720`, ES3 GPU world and GPU dynamic actors/viewmodel on `llvmpipe`, `--ticks 30`) verified sharp 16:9 Hor+ framing, crisp HUD anchoring, and clean in-hand 3P weapon grips.
* **Authoritative `dist/` release tarballs and stripped ARM64 binaries (`363a090`)** — `tools/check-clean.sh` reported clean and `sha256sum -c` passed.
  * Stripped ARM64 binaries were `swat3port` (`1,708,336` bytes) and `swat3port-static` (`3,831,472` bytes).
  * Release tarballs were `dist/swat3-port-0.1.0-arm64.tar.gz` (`4,249,433` bytes) and `dist/swat3-port-0.1.0-x86_64.tar.gz` (`2,382,788` bytes).

  ```text
  5a8c554121e1fd1a47804e4a27ee51a085085879346b25ef9963f51035e9b8f6  swat3port
  f52d19abcddb2d18fb36f1a3447e086b2a2e475625b1e576d43ba8f08666f27f  swat3port-static
  6148e202be42571d9ec9ba3e320eddc15a23ea39697f14e199cc1356bb1a2c45  dist/swat3-port-0.1.0-arm64.tar.gz
  165b1073a83d80b519b468a885ec531a85f52aeafab7ed8430d839ca461ce30e  dist/swat3-port-0.1.0-x86_64.tar.gz
  ```

* **Hardware deployment status** — The Khadas VIM1S remained offline and unreachable during the 2026-12-02 `363a090` build and packaging pass. Atomic deployment of the `363a090` stripped binaries to `/mnt/games/games/SWAT3/bin/` (`storage-mount saves_open_rw` / `saves_close_rw`) is pending board power-on.

### SWAT 4 AI Tactics, UE2 Material Chains & Interactive World Actors Verification (2026-12-03, [host/qemu])

* **Commits on `main` (`ea634cd`..`992d8e6`)** —
  * `ea634cd` (plus preceding tactical AI commits): SWAT 3 & SWAT 4 tactical graph navigation (`PatrolPoint`, `CoverNode`, `EscapeNode`), doorway flanking/hold-angle logic, morale-driven surrender/fake-surrender/re-arm/hostage-shield archetypes, and lockstep snapshot v14.
  * `2f98792`: UE2 `Shader` `SelfIllumination` + `SelfIlluminationMask` composition in `src/fmt/ue2pkg.c`.
  * `86b7837`: UE2 `ColorModifier` tint and `AlphaBlend` material chain composition in `src/fmt/ue2pkg.c`.
  * `fd73a67`: Authentic SWAT 4 `.s4m` export for explosive props (`Tenement_PipeBomb`, `SwatBomb`, `BombBase` -> `Info_Explosion`) and security cameras (`SecurityCam`, `WallCam`).
  * `b4863b2`: Shootable SWAT 4 explosive prop detonation (`SWAT3_WORLD_EXPL_SHOOTABLE`, bit 2 `4u`), `Target` event emission with full-buffer retry, snapshot validation, and `collect_sim_triggers` wiring on SWAT 4 mission load (with regression tests in `tests/test_world_entities.c`).
  * `992d8e6`: Synthetic UE2 unit tests covering `Shader` masked `SelfIllumination` and `ColorModifier` tint/`AlphaBlend` (`tests/test_swat4_fmt.c`).
* **Full test verification (`992d8e6`)** —
  * Host Release (`build`): `78/78` passed (`76.65 s`, including `swat4_s4m_owner`, `swat4_sim_owner`, `spatial_missions_owner`, `raster_missions`, `swat4_fmt`, `world_entities`, `physics_fx`, `ai_tactics`, `ai_behaviors`, `swat4_tactics`).
  * Host ASan (`build-asan`): `11/11` targeted tests passed (`71.09 s`: `swat4_fmt`, `swat4_s4m`, `swat4_s4m_owner`, `swat4_sim`, `world_entities`, `physics_fx`, `ai_tactics`, `ai_behaviors`, `swat4_tactics`, `vfx_lighting`, `gameplay_net`).
  * ARM64 `qemu-aarch64` (`build-arm64-static`): `8/8` passed (`test_swat4_fmt`, `test_swat4_s4m`, `test_swat4_sim`, `test_world_entities`, `test_physics_fx`, `test_ai_tactics`, `test_ai_behaviors`, `test_swat4_tactics`).
* **3-way bit-identical determinism (`992d8e6`, `MissionA --replay 300`, `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`)** — `run1=8c35f757fdf08a60 run2=8c35f757fdf08a60 MATCH` across `x86_64`, dynamic `arm64` (`qemu-aarch64`), and static `arm64` (`qemu-aarch64`).
* **Authoritative `dist/` release tarballs and stripped ARM64 binaries (`992d8e6`)** — `tools/check-clean.sh .` reported clean and `sha256sum -c` passed for both `SHA256SUMS-x86_64` and `SHA256SUMS-arm64`.
  * Stripped ARM64 binaries: `swat3port` (`1,708,336` bytes) and `swat3port-static` (`3,897,008` bytes).
  * Release tarballs: `dist/swat3-port-0.1.0-arm64.tar.gz` (`4,321,419` bytes) and `dist/swat3-port-0.1.0-x86_64.tar.gz` (`2,429,701` bytes).

  ```text
  392fc515d7c98fa181c85f9aa579661653780c02b4bf0eca038968c55362f1f9  swat3port
  82d818a393f1ded478fc7bd8858155d946e7e074ebe92cd24190b715bc096990  swat3port-static
  93a23b1d3fecfbfcc3b71a98727fd8b980957f8c0e6b922c5014037200e265b5  dist/swat3-port-0.1.0-arm64.tar.gz
  72ddc7d360fe4cbd28e5fd558eb18cc29653b69ce2d1fae6d9e74c335037f3b5  dist/swat3-port-0.1.0-x86_64.tar.gz
  ```

* **Hardware deployment status** — `aio-remote status` reported `vim1s` `[OFFLINE]` during the 2026-12-03 `992d8e6` packaging pass. Stripped ARM64 binaries are staged at `/srv/storage/tmp/swat3-vim1s/stage/` ready for atomic deployment to `/mnt/games/games/SWAT3/bin/` (`storage-mount saves_open_rw` / `saves_close_rw`) once the board is powered on.

### UE2 Combiner & Karma Small-Prop Rigid-Body Physics Verification (2026-12-03, [host/qemu])

* **Commits on `main` (`0997dd5`..`cf7db02`)** —
  * `0997dd5`: UE2 `Combiner` multi-stage material blending (`CombineOperation`, `AlphaOperation`, `InvertMask`, `Modulate2X`/`4X`, `FallbackMaterial`, streaming box downsampling under 64M live pixel budget, DAG memoization) in `src/fmt/ue2pkg.c` with regression tests in `tests/test_swat4_fmt.c`.
  * `cf7db02`: Karma small-prop rigid-body physics (`src/sim/physics_fx.{c,h}`, `src/sim/sim.{c,h}`), `.s4m` export for destructible glass bottles, electronics, and cardboard boxes (`src/fmt/swat4_s4m.c`), ballistics/blast integration (`src/sim/ballistics.c`, `src/sim/items.c`, `src/sim/world_entities.c`), 3D prop renderer (`src/ui/ui.c`), and regression tests (`tests/test_physics_fx.c`).
* **Full test verification (`cf7db02`)** —
  * Host Release (`build`): `78/78` passed (`203.18 s`).
  * Host ASan (`build-asan`): `12/12` targeted tests passed (`144.06 s`: `gameplay_net`, `swat4_fmt`, `swat4_fmt_owner`, `swat4_s4m`, `swat4_s4m_owner`, `swat4_sim`, `ai_behaviors`, `vfx_lighting`, `world_entities`, `physics_fx`, `swat4_tactics`, `ai_tactics`).
  * ARM64 `qemu-aarch64` (`build-arm64-static`): `8/8` passed (`test_swat4_fmt`, `test_swat4_s4m`, `test_swat4_sim`, `test_world_entities`, `test_physics_fx`, `test_ai_tactics`, `test_ai_behaviors`, `test_swat4_tactics`).
* **3-way bit-identical determinism (`cf7db02`, `MissionA --replay 300`, `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`)** — `run1=8c35f757fdf08a60 run2=8c35f757fdf08a60 MATCH` across `x86_64`, dynamic `arm64` (`qemu-aarch64`), and static `arm64` (`qemu-aarch64`).
* **Authoritative `dist/` release tarballs and stripped ARM64 binaries (`cf7db02`)** — `tools/check-clean.sh .` reported clean and `sha256sum -c` passed for both `SHA256SUMS-x86_64` and `SHA256SUMS-arm64`.
  * Stripped ARM64 binaries: `swat3port` (`1,773,888` bytes) and `swat3port-static` (`3,962,544` bytes).
  * Release tarballs: `dist/swat3-port-0.1.0-arm64.tar.gz` (`4,441,889` bytes) and `dist/swat3-port-0.1.0-x86_64.tar.gz` (`2,510,843` bytes).

  ```text
  25f4625000f3d237320f53adeb41cf2a29a410448c7c73a21753a079dc0ee98c  swat3port
  42a0a734bca0cfe528a4941287612cd1111728502bb6fc385cee3ccd441216da  swat3port-static
  085e2e92148dd3385f14a3254d0a064d32493548ce65b2b500e012016e2d0bbf  dist/swat3-port-0.1.0-arm64.tar.gz
  e5eb1770e9b491af562129ea7366951ae8aa82fbe18cdac771a6e98e390a4daf  dist/swat3-port-0.1.0-x86_64.tar.gz
  ```

* **Hardware deployment status** — `aio-remote status` reported `vim1s` `[OFFLINE]` during the 2026-12-03 `cf7db02` packaging pass. Stripped ARM64 binaries are staged at `/srv/storage/tmp/swat3-vim1s/stage/` ready for atomic deployment to `/mnt/games/games/SWAT3/bin/` (`storage-mount saves_open_rw` / `saves_close_rw`) once the board is powered on.
