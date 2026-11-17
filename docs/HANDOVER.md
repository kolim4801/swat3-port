# Handover — swat3-port (start here)

**Stand:** `v0.1.0` playable release (`L0`–`L5` gates green), 2026-11-17.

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
