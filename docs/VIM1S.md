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
