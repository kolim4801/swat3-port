# Handover — Wave 12 Parity, Lighting, Mocap & Device Verification (2026-11-24)

## Current State (`main`)

- **Engine & Parity Status:** Code parity across Waves 1–12 (`L0`–`L6`) is complete in strict C11 (`-Wall -Wextra -Wpedantic`, zero Python, zero bundled game assets).
  - **SWAT 3 TGOTY (`28` missions + `8` Field Pack missions):** PKZIP/Deflate VFS + 4 shipped mod overlays (`Mods/*.zip`), full `MENU.DAT` / `.con` / Shellart bitmap font UI, 67-officer `OFFICERS.DAT` career roster & medals, 46/81 `guns.dat` weapons, 21-zone `ammodefs.dat`/armor ballistics, 7 tactical utilities, `movescript.dat`, 12-class 855-GSA character animation LRU, 625-row contextual command tree (`UIOfficerLead.dat` / `UIOfficer.dat`) with subordinate AI leader mode, `config.dat`-driven suspect/civilian behavioral FSM, runtime `dlopen` Indeo 5 `.avi` playback + `18` Education lessons + `MissionW` shoot-house, DNSE/IMA `.cmp` + WAV streaming audio & dialog arbitration, and self-hosted 5/10-player TCP/UDP lockstep (`Co-op`, `Team Co-op`, `DM`, `TDM`, `LMS`, `mpmodels.dat`, Custom Chat, Assumable AI, dual-team Observer PiP).
  - **SWAT 4 Gold / Stetchkov Bridge (`21` `.s4m` missions = `49` retail / `56` unified career missions):** Clean-room UE2 v129/27 `.utx`/`.uax`/`.usx`/`.ukx`/`.s4m` loaders (`docs/formats/swat4-gold-data.md`), UKX `SkeletalMesh` 3D characters, 1st/3rd-person weapons & `SWATkevlarHelmetGoggles` aligned via authored `AttachCoords` (`GripRhand`, `GripRhandSG`, `HeadGear`), UE2 `MeshAnimation` motion-captured locomotion & upper/lower body aim welding, Irrational `StaticMeshInstance` `(3, 2, 5)` raytraced vertex colors, spatial-grid ray-cast `.s4m` BSP `lightmap_rgb` baker (`<= 64x64` tent-filtered patches), 3D room-responsive actor/viewmodel `N dot L` shading, radial-Gaussian floor contact shadows, LOS-clamped teammate flashlights, and smart single-officer auto-cuff / 3-officer overwatch room clearing.
  - **Dense-Scene Performance (`> 65,535` Polygons):** `uint32_t` Spatial Awareness floor-grid polygon indices (`sa.h`), `256`-face SA sight-block AABB culling (`prepare_sight_blocks`), and `16`-face `sim->trace_blocks` AABB culling across AI door LOS, flashlight/item LOS, thrown-item wall/floor queries, and interact raycasts (`14.3×–19.6×` faster `sim_cpu` on `SP-FoodWall.s4m`, preserving bit-exact SWAT 3 replay digests).

## Verification Summary (2026-11-24)

- **Host CI (`x86_64`):** `74/74` Release `ctest` PASS, `74/74` ASan+UBSan+LSan `ctest` PASS, `./tools/check-clean.sh` `clean`.
- **MSI Claw Handheld (`[hw]`, `Intel Core Ultra 7 258V` / `Mesa Intel(R) Graphics (LNL)`, `docs/CLAW.md`, `PAR-V2` Closed):**
  - Deployed stripped `x86_64` engine to `/home/michael/.local/bin/swat3port` (`SHA-256: dce5c4a8...`, including `SDL_HINT_VIDEO_X11_FORCE_EGL` for nested `gamescope` ES3 and gamepad command-picker highlight separation) and enabled `--gpu-world` by default in `/home/michael/.local/bin/claw-swat3` (`claw-swat3.bak-20261124` retained).
  - Live `claw-swat3 --profile` Wayland + `gamescope` (`800×600` fit-scaled to `1920×1200`) + PipeWire (`sof-hda-dsp Speaker` `[active]`) + Xbox360 pad playtest across `SP-FoodWall.s4m` and `MissionA`: `30.09 fps` (`0` dropped frames, `0.432` gameplay CPU cores), shell `1.9–2.0%` CPU (`139.2 MiB` RSS) + `gamescope` `0.4–2.9%` CPU (`60.6 MiB` RSS), in-mission `swat3port` `40.9–47.9%` of 1 core (`515.8–669.2 MiB` RSS) + `gamescope` `1.0–2.0%` CPU, and `1,681` PipeWire audio callbacks with `late_starts = 0` and `mix_over_budget = 0`. Relaunched and left ready at the Main Menu shell.
  - `sa_bench` (`28` GOG maps, `53` entrypoints): slowest load `150.5 ms`, slowest propagation `0.302 ms/tick` (**SA budget PASS**).
  - Headless ES3 `--gpu-world` determinism @ `800×600` (`49` missions mounted): `MissionA` `29.94 fps` fixed / `29.46 fps` moving replay (`3b80f2c3fb42ccaa` `MATCH`, `sim_cpu = 0.24 ms/tick`), `MissionY` `29.93 fps` fixed / `29.87 fps` moving replay (`6763d9e5a16f4602` `MATCH`, `0` skipped ticks, `sim_cpu = 0.21 ms/tick`), `SP-FoodWall` `29.43 fps` fixed / `27.44 fps` cold two-pass moving replay (`28a9b47ebeae2eb9` `MATCH`, `sim_cpu = 0.44 ms/tick`, `max = 2.22 ms`).
- **Khadas VIM1S ARM64 (`[box]` & `[proxy]`, `docs/VIM1S.md`):**
  - Cross-built dynamic (`build-arm64-current/swat3port`) and static (`build-arm64-static/swat3port`) ARM64 binaries packaged in `dist/swat3-port-0.1.0-arm64.tar.gz`.
  - `vim1s-vm` (`[box]`, 2× 2.0 GHz ARM64, 972 MiB RAM): `sa_bench` 8 maps / 9 entries `0.001 ms/tick` PASS; `swat3port-static --world-percent 40` (`320×240` → `800×600`) `10.06–11.90 ms/frame`, `0` dropped frames, `18.9–20.4 MiB` peak RSS; `--world-full` `800×600` `13.82 ms/frame`, `0` dropped frames.

## Remaining External / Owner-Gated Items

1. **`PAR-V1` (Physical Khadas VIM1S Wave 12 On-Board Re-Run):** Physical VIM1S was previously verified through Wave 9 (`docs/VIM1S.md`) and is currently booted into the production SPI NOR console OS (`ADR-0013`, SSH disabled by design). Booting from a `vim1s_dev` SD/USB image (`oowow_mode=0x1`) enables deploying `dist/swat3-port-0.1.0-arm64.tar.gz` and confirming live Mali-G31 Panfrost ES3 + ALSA cadence on Wave 12.
2. **`PAR-R2` (Original `swat.exe` `SA-P01`..`SA-P10` Envelope Measurements):** Side-by-side `MissionA` visual parity was verified against original `swat.exe` on Mac Wine VM `isle-x64`; automated `refcap` Wine harness on `aio-rs` (`docs/REFERENCE-HARNESS.md`) still stops at the `swat.exe` CD-key dialog unless pre-populated interactively, leaving `docs/plan/SA-PROBES.md` original envelope numbers open.
3. **`PAR-OWN` (`D-006` Auxiliary Tool Scope):** Owner decision whether standalone `Tactics.exe` (`Director .dxr` + `121` QuickTime `.mov`) or `ScenarioEd.exe` should ever be ported as separate companion viewers (`AccountWizard` remains out of scope per `D-005`).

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
