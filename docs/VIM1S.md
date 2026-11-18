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

On both architectures, two 36-tick engine replays matched for each catalog
(`cdead1bc3a909bc2` base, `fb1ad1b6cc7228de` stacked with `rifl_win70_blk`).
The 34,056-byte in-process Co-op snapshot preserved both players' input latches
and weapon state across a mid-burst join, including the modded officer's loadout.
Both peers agreed at each subsequent step through a weapon switch. The final
digests also agreed across architectures (`5edf01d5a71fe879` base,
`d7fc822732eab314` stacked). The stacked client rejected the base catalog signature.
`weapons` and `weapons_owner` passed on both architectures.

The QEMU samples ran in the inherited watchdog cgroup with unlimited CPU and
memory. The required systemd scope failed with `Operation not permitted` and
the cgroup mount was read-only. `ssh vim1s`, `board-ssh` and `board-cp` all hit
`socket: operation not permitted` at the local bridge. `gameplay_net` failed
to start its TCP listener. The cgroup and board measurements remain pending.

On a runner with system-scope access, use the static ARM64 build from §5 and
the private install path in `SWAT3_TEST_GAMEDATA`.

```bash
export TMPDIR=/srv/storage/tmp
cmake --build build-arm64-static --target weapon_bench
data=$SWAT3_TEST_GAMEDATA
mods=("$data/Mods/Classic Gunshots.zip" "$data/Mods/Commander Pack.zip"
      "$data/Mods/M79.zip" "$data/Mods/Tier_One_Pack.zip")
proxy=(systemd-run --scope --quiet -p MemoryMax=1600M -p CPUQuota=400% qemu-aarch64)
"${proxy[@]}" build-arm64-static/weapon_bench "$data"
"${proxy[@]}" build-arm64-static/weapon_bench "$data" "${mods[@]}"
```

Transfer `build-arm64-static/weapon_bench` via `board-cp push` and repeat both
invocations natively on the VIM1S with its private GOTY path.
