# swat3-port — SWAT 3 + 4 Native 64-Bit Port (v0.7.0 Unified Release)

A clean-room ISO C11 & SDL2 (`GPL-3.0-or-later`) 64-bit engine for *SWAT 3: Close Quarters Battle* (Tactical GOTY / Elite Edition) and *SWAT 4: Gold Edition* (Base Game + *The Stetchkov Syndicate*), targeting Linux `x86_64`, Linux `ARM64`, handhelds (**MSI Claw**), and **Khadas VIM1S**.

## Clean-Room Disclaimer

`swat3-port` is `GPL-3.0-or-later` clean-room software. It ships **zero** original game data, artwork, maps, audio, dialogue, videos, or original executables.

- Required base copy: [SWAT 3: Tactical Game of the Year Edition on GOG.com](https://www.gog.com/en/game/swat_3_tactical_game_of_the_year_edition)
- Required for SWAT 4 visuals, mocap & 21 SP / 24 MP campaigns: [SWAT 4: Gold Edition on GOG.com](https://www.gog.com/en/game/swat_4_gold_edition)

This is an independent non-commercial preservation project by **Hedgehog Studios**, unaffiliated with Sierra, Sierra Northwest, Irrational Games, Activision, or GOG.com. See [LEGAL.md](LEGAL.md).

## Official Links (v0.7.0 Unified Release)

- Website, Screenshots & Downloads: [English](https://goodoldgames.dev/en/page/swat-3) · [Deutsch](https://goodoldgames.dev/de/page/swat-3-4-nativer-64-bit-taktik-cqb-port-in-entwicklung)
- [YouTube Deep-Dive](https://youtu.be/SesUoES5QSw) · [YouTube Short](https://youtube.com/shorts/RPu5Bd3odqk) · [GitHub Releases](https://github.com/kolim4801/swat3-port/releases/tag/v0.7.0)
- [Good Old Games Dev Portal](https://goodoldgames.dev)
- Minimum Hardware Target Guide: [Khadas VIM1S](https://goodoldgames.dev/en/page/khadas-vim1s)
- Bug Forum & Community Hub: [Bug Forum (`#bugreport`)](https://goodoldgames.dev/en/social/hashtag/bugreport?content_type=thread) · [Port Forum Hub](https://goodoldgames.dev/en/social)
- Support / Donate: [Donate & Support](https://goodoldgames.dev/en/page/donate)
- Public Source Repository: [kolim4801/swat3-port](https://github.com/kolim4801/swat3-port)

## What Our SWAT 3 + 4 Port Is About

1. **Authentic SWAT 3 Menu Shell, Squad Tactics, 1:1 Lethality & Cell Acoustics** — 1:1 SWAT 3 GOTY menu screens (*Main Menu*, *TOC Mission Briefing*, *D-Platoon Armory*, *After-Action Debrief*, *Roster*, *Options*, *Education*, *Credits*) at `800×600` and widescreen/handheld scales; 4-officer D-Platoon Element AI & contextual command tree (*Fall In*, *Move & Clear*, *Open & Clear*, *Bang & Clear*, *Gas & Clear*, *Breach & Clear*, *Restrain & Secure*) + strict LAPD RoE scoring; cell-and-portal Spatial Awareness (`SA-P01`..`SA-P10`) where gunfire/footsteps route through open doors/portals, suppressed MP5SD shots keep adjacent rooms calm, closed doors attenuate with live low-pass filtering, dark rooms require your flashlight, and original `@NPC3`/`@S4VO` voices play per speaker/posture; authentic lethal Suspect & Civilian AI with tactical waypoint graphs, doorway guarding/flanking, disciplined bursts with spread/reloads, morale shock, surrender/fake surrender, re-arming, hostage shields, and 1:1 SWAT 4 DeathCam.
2. **Full SWAT 4 Gold + The Stetchkov Syndicate Graphics, Mocap, 49-Mission Career & Collision Hardening** — Mounting SWAT 4 Gold alongside SWAT 3 GOTY upgrades 100% of in-game visuals (even inside classic SWAT 3 maps like *3743 Major Drive* / `MissionA`) to SWAT 4 UE2 textures, 3D `.ukx` characters/weapons, skeletal mocap animations, 3D `SWATgear_sm.usx` gear, and `SwatFXtex` decals (`MODULATE2X`) rotating with hinged doors; loads all 21 SWAT 4 & Stetchkov SP `.s4m` missions (+ 24 MP `.s4m` maps) alongside all 28 SWAT 3 GOTY missions into one unified **49-mission** career with baked 10" ray-cast BSP lightmaps, `StaticMeshInstance` vertex colors, radial-Gaussian floor contact shadows, UE2 `Shader`/`ColorModifier`/`Combiner` materials, Karma small-prop physics, shootable explosive `.s4m` props, and security cameras; full **49-mission collision audit** enforcing solid open doors, props, and low walls/planters (>14") with `16"/22"/44"` height checks and `0.25` sloped retaining-wall threshold.
3. **Unlocked 60–120+ FPS VRR, Hor+ Widescreen, 1080p/1440p GPU Readback & Self-Hosted Cross-Platform Co-op** — Surfaceless OpenGL ES 3 (`--gpu-world`) with packed 1080p/1440p compute readback and 4-pixel `x86_64` SSSE3 SIMD blit, unlocked 60–120+ Hz sub-tick render interpolation keeping the deterministic `30 Hz` simulation tick intact, Hor+ widescreen support, **`107–119 FPS`** on **MSI Claw** and **`30–55 FPS`** on **[Khadas VIM1S](https://goodoldgames.dev/en/page/khadas-vim1s)**; SDL2 GameController with mapping-layer Aim Assist (`off | on | auto`) and Menus-Only Touch; self-hosted `1–5` / `10`-player Co-op, Team Co-op, Deathmatch, Team DM & LMS via TCP lockstep `v16` (`--host 27960`, `--join IP:27960`, `--host-players 10` with field packs mounted for 10-player sessions, `--input-buffer 0..6`) and UDP LAN discovery (`:27963`) with zero master servers; use the same build on all peers; bit-identical `x86_64` / `ARM64` deterministic replays.

Version 0.4.1 includes a shadow-casting 3D flashlight cone in `--gpu-world` and a matching 3D view-space CPU fallback cone (without a CPU shadow map), throwable Lightsticks/Chemlites, native SWAT 4 `.bik` playback, and Quick Mission Maker. Press `Q` on Mission Select or launch with `--quick-mission suspects=6,civs=4,diff=normal`.

## Version 0.7.0

- **49/49 single-player missions at >= 30 FPS on Khadas VIM1S:** `800x600`, Mali-G31 Panfrost, `--render gles2 --gpu-world --world-percent 35 --no-vsync --flashlight`; `0` Panfrost GPU faults.
  - **28/28 SWAT 3 GOTY:** `34.65–167.59 FPS` across the full sweep. Post-optimization regression checks: `MissionA` `106.57 FPS`, `MissionH` `40.78 FPS`, `MissionN` `118.26 FPS`, `MissionT` `85.71 FPS`, and `MissionA --swat4` `86.92 FPS`.
  - **21/21 SWAT 4 Gold + The Stetchkov Syndicate:** `31.03–84.60 FPS`. FPS by mission: `SP-AutoGarage` 84.60, `SP-Arcade` 77.80, `SP-ConvenienceStore` 73.95, `SP-Hotel` 58.57, `SP-ArmsDeal` 58.47, `SP-FoodWall` 57.78, `SP-Tenement` 56.77, `SP-RedLibrary` 56.41, `SP-Casino` 55.13, `SP-Training` 54.32, `SP-Backstage` 52.53, `SP-Office` 45.17, `SP-HalfwayHouse` 45.09, `SP-Hospital` 44.41, `SP-Subway` 43.10, `SP-FairfaxResidence` 35.46, `SP-ABomb` 38.24, `SP-Warehouse` 35.08, `SP-DrugLab` 34.10, `SP-DNA` 36.86, `SP-JewelryHeist` 31.03.
- Spatial and rendering optimizations with zero visual loss: quantile core-focused spatial grids, door-panel AABB/reachability culling, parallel `.s4m` lighting bake (up to 4 threads), direct-GPU skybox pass with rear-face culling, dynamic opaque meshes in the flashlight shadow map with coalesced draws, 3x4 affine matrix skinning, parallel SWAT 4 `.ukx` NPC posing across up to 4 cores, cell-bucketed and GPU-batched translucent sorting, masked/cutout-dominant foliage alpha binarization, LRU-cached border-keyed SWAT 4 HUD icons, and full SWAT 4 `.ukx`/`.gsm`/`.utx`/HUD prewarming with map-scoped texture cache selection before upload.
- EAX 2.0-style stereo room reverb with 7 presets and smooth crossfade, carried forward from v0.6.0 and tuned.
- Updated `tools/install.sh` and `tools/install/swat3port-install.sh` to v0.7.0, supporting `--prefix`, `--source`, `--prebuilt`, `--yes`, and `--uninstall` while preserving user `settings.ini`.

Version 0.6.0 adds:

- Choosable `flashlight_shadows` (ON/OFF, `--no-flash-shadows`), `dlight_shadows` (OFF/1/2, default `0` keeps VIM1S at 30+ FPS, `--dlight-shadows`), and `voip_enabled` (OFF/ON, default `0`, `--voip`).
- EAX 2.0-style room-preset stereo reverb with seven acoustic environments, six early-reflection taps, smooth room crossfade, and HF damping.
- SWAT 4 `.s4m` objective binding into simulation objectives and Quick Mission preset save/load (`[S]`/`[L]`, `--quick-mission-file`).
- Pure-C11 G.711 μ-law self-hosted LAN/Co-op push-to-talk VOIP ([`src/net/voip.c`](src/net/voip.c)), using UDP port+1 and defaulting to OFF.
- Expanded native Education/Tactics lessons.

Version 0.5.0 adds:

- An Armory Chemlite / Lightstick carry-count widget (`0..16`) next to Primary/Entry.
- Stereo Schroeder/Moorer room reverb with damped comb feedback and allpass diffusion ([`src/sa/sa.c`](src/sa/sa.c)).
- Distance-culled world dynamic lights (`≤ 8` active nearby lights).
- Subtle texel-luminance micro-relief bump shading under the shadow-casting 3D GPU tactical flashlight with its `128×128` shadow map.

## Engineering Progress & Verification Summary (2026-12-16)

| Area | Progress & verification |
| --- | --- |
| Clean-Room VFS & SWAT 3/UE2 Container Loaders | Hardened UE2 package bounds and Windows-1252/UTF-16LE decoding. |
| 1:1 GOTY Shell / UE2 Combiner / Karma Physics / UKX Mocap / 49-Mission Collision Audit | Unified shell, materials, physics, mocap and collision coverage across the 49-mission career. |
| Authentic Enemy AI / Spatial Awareness / Lockstep `v16` | Tactical AI, cell-and-portal awareness and deterministic self-hosted multiplayer. |
| ES3 `--gpu-world` (1080p/1440p + SSSE3) & Multi-Arch Verification | `78/78` Host Release CTests passing (`100%`); bit-identical `--replay 300 --headless` (`8c35f757fdf08a60`) across `x86_64` and `ARM64`; full-port ASan+UBSan+LSan audit with 11 memory/bounds/overflow fixes; ARM64 `qemu-aarch64`; MSI Claw & Khadas VIM1S hardware verified. |
| Minimum-target baseline | Khadas VIM1S: 4× Cortex-A35, Mali-G31 Panfrost GLES2/ES3, KMSDRM; frame, memory, and binary-size budgets enforced via `perf-check`. |

## Multiplayer Menu & Binding Requirements

1. **Full feature parity** with the GOG Tactical GOTY / Elite Edition copy (all 28
   missions, career flow, self-hosted multiplayer).
2. **Only additions allowed:** game **controller support**, **aim assist** (toggleable
   `off`/`on`/`auto` strictly in the input mapping layer; never touches ballistics),
   and **touch input for menus only** (never gameplay — `D-004`, `D-006`).
3. **Multiplayer is pure self-hosted (`D-005`):** one instance hosts (`--host 27960`),
   others join by **`IP:port`** (`--join IP:27960`) plus UDP LAN discovery (`:27963`).
   Zero master servers, accounts, or online services. The default room holds
   five players. The field campaign supports ten players at every mission entry.
   Choose **Host 10** or add `--host-players 10` to the host command with the
   field packs mounted. From **Host 5** or **Host 10**, choose a mission, entry
   and TCP port before selecting **Start hosting**. Choose **Direct join** to
   enter an IPv4 address with an optional port. The menu accepts typing or its keypad and remembers the
   last joined address for the current app session. The host can advance or retry
   from the co-op debrief while the other players stay connected. Use the same
   build on all peers. Each joined officer can crouch and lean using the
   same bindings as the lead. Host setup offers a 3- or 6-tick input buffer for
   higher-latency sessions. It delays input for the host and clients. The
   buffer starts off. CLI hosts can choose 0–6 ticks with `--input-buffer`.
4. **Spatial Awareness (`SA-P01`..`SA-P10`):** dynamic cell-and-portal sound
   propagation, open/closed door occlusion & low-pass filtering, light-level and
   flashlight AI sight awareness, squad radio channel, and 16-voice spatial mixer.
5. **Minimum target Khadas VIM1S** (4× Cortex-A35, Mali-G31 Panfrost GLES2, KMSDRM):
   measurable frame, memory, and binary size budgets enforced via `perf-check`.

## Quick Start

1. Obtain your legally purchased GOG offline installer (`setup_swat3_tgoty_2.0.0.32.exe`).
2. Verify the SHA-256 manifests and extract the game data:
   ```sh
   ./tools/install.sh --source /path/to/setup_swat3_tgoty_2.0.0.32.exe
   ```
3. Build and launch:
   ```sh
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build build
   ./build/swat3port
   ```
   SWAT 3 GOTY runs standalone out of the box. To unlock optional SWAT 4 visuals, mocap, and 21 SP / 24 MP campaigns, launch with:
   ```sh
   ./build/swat3port --swat4 /path/to/swat4
   ```
   Or run `export SWAT4_DIR=/path/to/swat4`, pointing to your extracted GOG *SWAT 4: Gold Edition* install directory containing `Content/` (and optionally `ContentExpansion/`).

Prebuilt Linux `x86_64` and `ARM64` tarballs are available on the [SWAT 3 + 4 website](https://goodoldgames.dev/en/page/swat-3).

## Licence

Code: `GPL-3.0-or-later` ([LICENSE](LICENSE)). Docs: `CC BY 4.0` ([LICENSE-docs](LICENSE-docs)). Game data: yours, never redistributed.
