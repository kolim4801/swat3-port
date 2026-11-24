# Handover — Wave 12 Parity, Lighting, Mocap & Device Verification (2026-11-24)

## Current State (`main`)

- **Engine & Parity Status:** Code parity across Waves 1–12 (`L0`–`L6`) is complete in strict C11 (`-Wall -Wextra -Wpedantic`, zero Python, zero bundled game assets).
  - **SWAT 3 TGOTY (`28` missions + `8` Field Pack missions):** PKZIP/Deflate VFS + 4 shipped mod overlays (`Mods/*.zip`), full `MENU.DAT` / `.con` / Shellart bitmap font UI, 67-officer `OFFICERS.DAT` career roster & medals, 46/81 `guns.dat` weapons, 21-zone `ammodefs.dat`/armor ballistics, 7 tactical utilities, `movescript.dat`, 12-class 855-GSA character animation LRU, 625-row contextual command tree (`UIOfficerLead.dat` / `UIOfficer.dat`) with subordinate AI leader mode, `config.dat`-driven suspect/civilian behavioral FSM, runtime `dlopen` Indeo 5 `.avi` playback + `18` Education lessons + `MissionW` shoot-house, DNSE/IMA `.cmp` + WAV streaming audio & dialog arbitration, and self-hosted 5/10-player TCP/UDP lockstep (`Co-op`, `Team Co-op`, `DM`, `TDM`, `LMS`, `mpmodels.dat`, Custom Chat, Assumable AI, dual-team Observer PiP).
  - **SWAT 4 Gold / Stetchkov Bridge (`21` `.s4m` missions = `49` retail / `56` unified career missions):** Clean-room UE2 v129/27 `.utx`/`.uax`/`.usx`/`.ukx`/`.s4m` loaders (`docs/formats/swat4-gold-data.md`), UKX `SkeletalMesh` 3D characters, 1st/3rd-person weapons & `SWATkevlarHelmetGoggles` aligned via authored `AttachCoords` (`GripRhand`, `GripRhandSG`, `HeadGear`), UE2 `MeshAnimation` motion-captured locomotion & upper/lower body aim welding, Irrational `StaticMeshInstance` `(3, 2, 5)` raytraced vertex colors, spatial-grid ray-cast `.s4m` BSP `lightmap_rgb` baker (`<= 64x64` tent-filtered patches), 3D room-responsive actor/viewmodel `N dot L` shading, radial-Gaussian floor contact shadows, LOS-clamped teammate flashlights, and smart single-officer auto-cuff / 3-officer overwatch room clearing.
  - **Dense-Scene Performance (`> 65,535` Polygons):** `uint32_t` Spatial Awareness floor-grid polygon indices (`sa.h`), `256`-face SA sight-block AABB culling (`prepare_sight_blocks`), and `16`-face `sim->trace_blocks` AABB culling across AI door LOS, flashlight/item LOS, thrown-item wall/floor queries, and interact raycasts (`14.3×–19.6×` faster `sim_cpu` on `SP-FoodWall.s4m`, preserving bit-exact SWAT 3 replay digests).

## Verification Summary (2026-11-24)

- **Host CI (`x86_64`):** `74/74` Release `ctest` PASS, `74/74` ASan+UBSan+LSan `ctest` PASS, `./tools/check-clean.sh` `clean`. Both `x86_64` and `qemu-aarch64` match `--replay 300` digest `8c35f757fdf08a60`.
- **Unlocked FPS, Sub-Tick Render Interpolation, VRR & Original SWAT 3 Audio Parity (2026-11-24):**
  - Removed 30 Hz render skip (`main.c`) and 60 Hz display clamp (`platform.c`), added `--no-vsync` / `--vsync` (`gles2.c`), implemented render-only sub-tick camera/player/co-op-officer/door-submodel/NPC/viewmodel/water-flow interpolation (`ui.h`/`ui.c`) leaving `D-009` 30 Hz sim & lockstep bit-exact, added compile-time shadow LUT & viewmodel material cache, and fixed dropped `SWAT3_SA_RADIO` `@SFX:`/`VO` clips, weapon-family reload fallbacks, SWAT 4 weapon shot fallbacks on SWAT 3 maps, `@DOOR:close` (`*_stopclosing` / `Structural_FrontDoorClose_1`), SWAT 3 shell music/clicks vs SWAT 4 overrides, and delayed `shell_bounce*`/`sgshell_bounce*` casing drops (`audio.c`).
- **MSI Claw Handheld (`[hw]`, `Intel Core Ultra 7 258V` / `Mesa Intel(R) Graphics (LNL)`, `docs/CLAW.md`, `PAR-V2` Closed):**
  - Deployed stripped `x86_64` engine to `/home/michael/.local/bin/swat3port` (`SHA-256: b95b80bc...`) and updated `/home/michael/.local/bin/claw-swat3` to `gamescope ... -r 120 --adaptive-sync` with `--gpu-world --world-percent 70` (`claw-swat3.bak-20261124-pre-vrr` retained).
  - Live Xbox360 pad + VRR + PipeWire playtests (`360` ticks each, continuous dual-stick aiming/walking, shooting, reloading, leaning, weapon swap): `SP-FoodWall.s4m` **`117.15 FPS`** (`1,409` frames, `0` dropped, `1,278` packed ES3 renders, `532` audio callbacks `0/0` late/over-budget); `MissionA` **`119.46 FPS`** (`1,436` frames, `0` dropped, `1,133` packed ES3 renders, `522` audio callbacks `0/0` late/over-budget); `SP-FoodWall` `--world-full` (`800×600`) **`102.26 FPS`**. Relaunched cleanly and idle at Main Menu shell.
  - `sa_bench` (`28` GOG maps, `53` entrypoints): slowest load `150.5 ms`, slowest propagation `0.302 ms/tick` (**SA budget PASS**).
- **Physical Khadas VIM1S ARM64 (`[hw]`, `docs/VIM1S.md`, `PAR-V1` Closed):**
  - Live on-device verification (`Linux vim1s-console 7.0.0+ #3`, Wayland `/run/wayland-0`, Mali-G31 Panfrost ES3, ALSA `plughw:0,0`): native `--replay 300` `8c35f757fdf08a60 MATCH`; 28-map / 53-entry `sa_bench` slowest load `513.4 ms`, slowest propagation `1.225 ms/tick` (**SA budget PASS**); unlocked `--gpu-world --no-vsync` **48.57 FPS** (`MissionA --world-percent 25`), **42.55 FPS** (`wp30`), **37.33 FPS** (`wp35`), **47.87 FPS** (`AbandonedGOTY wp35`), all with `0` dropped frames and `0` late/over-budget ALSA callbacks. Updated persistent `/mnt/games/games/SWAT3/` (`bin/swat3port`, `bin/swat3port-static`, complete 32.3 MiB 28-map `Scenes.res`, `launch.sh` `--gpu-world --world-percent 35 --no-vsync`, backup `.bak-20261117`) cleanly via `/usr/sbin/storage-mount saves_open_rw` and re-locked `/mnt/games` `ro,noatime`.

## Remaining External / Owner-Gated Items

1. **`PAR-R2` (Original `swat.exe` `SA-P01`..`SA-P10` Envelope Measurements):** Side-by-side `MissionA` visual parity was verified against original `swat.exe` on Mac Wine VM `isle-x64`; automated `refcap` Wine harness on `aio-rs` (`docs/REFERENCE-HARNESS.md`) still stops at the `swat.exe` CD-key dialog unless pre-populated interactively, leaving `docs/plan/SA-PROBES.md` original envelope numbers open.
2. **`PAR-OWN` (`D-006` Auxiliary Tool Scope):** Owner decision whether standalone `Tactics.exe` (`Director .dxr` + `121` QuickTime `.mov`) or `ScenarioEd.exe` should ever be ported as separate companion viewers (`AccountWizard` remains out of scope per `D-005`).

## Quick Rebuild & Gate Commands

```sh
export TMPDIR=/srv/storage/tmp
cmake --build build -j8
cmake --build build-san -j8
LP_NUM_THREADS=2 ctest --test-dir build --output-on-failure --timeout 180 -j4
LP_NUM_THREADS=2 ctest --test-dir build-san --output-on-failure --timeout 180 -j4
./tools/check-clean.sh .
```

Historical audit and gap inventories remain in [parity-20261118.md](formats/parity-20261118.md) and [PARITY-GAPS-AGY-20261118.md](plan/PARITY-GAPS-AGY-20261118.md).
