# Handover — swat3-port (start here)

**Stand:** `v0.1.0`, 2026-11-17. Baseline `95a98f4` was owner-playtested on
the MSI Claw today. Audio/pacing/pad changes below are an **uncommitted candidate**;
required full test, commit and device gates remain blocked in this sandbox.

## What this is
Clean-room native C11/SDL2 port of **SWAT 3: Close Quarters Battle (Tactical Game of the
Year Edition)** (`setup_swat3_tgoty_2.0.0.32.exe`, engine baseline `2.1.0.0` with all 28
original + Elite/GOTY missions) for **Linux x86_64** (MSI Claw handheld) and **Linux
ARM64** (Khadas VIM1S minimum target).

## Completed architecture (`src/`)
- `core/`: 30 Hz deterministic fixed-tick accumulator, INI settings, `FNV-1a/64` replay digest.
- `vfs/`: Case-insensitive read-only VFS over `.res`/`.zip` PKZIP archives (`Missions/*.zip`
  auto-mounted) with built-in pure-C11 RFC 1951 raw Deflate.
- `fmt/`: Clean-room binary/text readers per `docs/formats/*.md` (`.dat`, `.sse`, `.bmp`,
  `.tga`, `.scn` `NCSM v0x10d` world + submodels + entities, `.gsm` `v0x0405` skeletal/rigid
  3D meshes, `.cmp` `DNSE` DPCM audio, `.wav`).
- `render/`: Dual first-class backends (`opengles2` streaming `ABGR8888` texture + `soft`)
  fed by `raster3d.c` (16-pixel perspective-correct Z-buffered 3D world/door/character/viewmodel
  rasterizer, tactical flashlight cone, 8×8 HUD font, lossless PNG writer).
- `sa/`: Cell-and-portal Spatial Awareness (`SA-P01`..`SA-P10`), dynamic door occlusion,
  light-level/flashlight AI visibility, squad radio, 16-voice stereo low-pass/reverb mixer.
- `sim/` & `ai/`: All 28 missions, player CQB movement/lean/doors/weapons/flashbangs,
  pose-only ballistics, 4-man SWAT Element command AI, suspect morale/surrender/cuffing,
  and LAPD D-Platoon RoE Leadership scoring.
- `ui/`: Authentic `SWATDATA/Shellart/` Shell menus, Tactical HUD, and strict menus-only
  touch (`D-004`).
- `net/`: Purely self-hosted TCP lockstep server/client + UDP LAN discovery (`D-005`).

## Verification commands
```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
ctest --test-dir build --output-on-failure
cmake -S . -B build-san -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSWAT3_SANITIZE=ON && cmake --build build-san
ctest --test-dir build-san --output-on-failure
```

## Resumed audio/pacing work (2026-11-17)

* `src/sa/audio.{c,h}` opens an optional SDL2 stereo audio device and drives the
  existing 16-voice SA mixer from its callback. The callback owns a presentation
  mixer; it never reads/writes the simulation. Main-thread events load/cache
  owner CMP/WAV files through VFS, resample to 22050 Hz and play menu clicks,
  weapon fire, movement, doors, flashbangs, shouted commands and mapped squad
  radio cues selected from the owner's `dialog.dat`. Device failure is nonfatal.
  Shutdown joins the callback before freeing PCM. Original ambient/music and
  complete dialog cue parity still require further verification/coverage.
* Presentation requests vsync, sleeps for the remaining display interval
  (30–60 Hz cap), and redraws gameplay on simulation changes instead of every
  polling pass. Idle menus redraw on events. The fixed simulation tick is
  still 30 Hz. Claw CPU savings have not been measured on this candidate.
* SDL controller buttons now reach menu navigation and the in-game command
  picker. Regression coverage exercises shell → mission → command picker →
  debrief → headquarters → exit without intervening renders. Local mission
  completion/death opens debrief. Transitions discard held/tapped input;
  late key releases cannot create phantom movement. Aim-assist menu settings
  update the mapping immediately. Touch remains menus-only.
* The lower-left HUD panel now accommodates the full `LIGHT:OFF` row including
  inset and glyph shadow. At 800×600 the last row has bottom clearance; soft
  and GLES2 captures match. These are host captures, not new Claw captures.
* `tools/make-release.sh` now includes `cmake/` so its bundled source can run
  the CMake test checks. Current x86_64 and ARM64 candidate archives/checksums
  are regenerated in ignored `dist/`; the ARM static fallback is glibc.
* Deployment, controller controls and launcher details are in [CLAW.md](CLAW.md).
  ARM fallback rebuild details and remaining gates are in [VIM1S.md](VIM1S.md).

## Candidate verification and blockers

| Check | Current result |
|---|---|
| Release full ctest | 15/16 pass; `gameplay_net` fails under socket denial |
| ASan + UBSan full ctest | 15/16 pass with `ASAN_OPTIONS=detect_leaks=0`; same network failure |
| LeakSanitizer | Cannot run in this ptrace-restricted environment; rerun normally outside it |
| SA probes, input, pad flow, audio, VFS, clean-room | Pass in both host builds |
| Owner-data audio integration | CMP gunfire, shouted command, radio and menu click all produce nonzero PCM; digest unchanged |
| Real AbandonedGOTY replay, 300 ticks | Audio on and failed-device runs both `cbd66c58298953e7 MATCH` |
| ARM64 cross builds | Current source rebuilt, shared and static SDL2 link paths |
| ARM64 qemu ctest, excluding GLES tests | 13/14 pass unconfined; same network failure |
| ARM64 static smoke / replay | `--ticks 60` succeeds; `--replay 300` gives `8c35f757fdf08a60 MATCH` |
| ARM64 shared smoke | `--ticks 60` succeeds under qemu with SDK SDL2 |
| Required cgroup scope | System-bus access denied; no candidate budget confirmation |
| SSH Claw / VIM1S | Socket creation denied; no redeploy or on-board smoke performed |
| Git staging / commits | `.git/index.lock`: read-only filesystem; no commit hashes or hook verdict |

The network test was split out of `gameplay` as `gameplay_net`, retaining the
same assertions, and `audio` was added: there are now 16 host tests. No failing
test is marked skipped. Full green Release + sanitizer runs are still required
before committing. Run the normal sanitizer suite with leak detection enabled
in a suitable environment; the restricted run is not a replacement for it.

Evidence outside Git: `/srv/storage/tmp/swat3-verify/` contains
`release-ctest.log`, `asan-ctest.log`, `audio-gamedata.log`,
`replay-audio-{on,off}.log`, `arm64-ctest.log`, `arm64-{smoke,replay}.log`,
`arm64-shared-smoke.log`, `hud-{soft,gles2}-800x600.png` and
`hud-{soft,gles2}-light-off.png`. Previous `claw-shell.png`, `claw-ingame.png`
and `claw-ready.png` belong to the verified baseline, not this candidate.

Next acceptance actions: rerun full tests with sockets/LSan available, restore
the standard ARM toolchain and run the cgroup/device gates, redeploy and listen/
playtest on the Claw while leaving it running at the shell, then commit through
the normal review hook. This session did not stop the owner's running game.
