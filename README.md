# swat3-port

A clean-room, native C11/SDL2 engine for running the 1999/2001 tactical first-person
shooter **SWAT 3: Close Quarters Battle** ("Tactical Game of the Year Edition" / Elite
Edition content) natively from your own legally purchased **GOG copy** (`setup_swat3_tgoty_2.0.0.32.exe`).
Targets **Linux x86_64** and **Linux ARM64** (plus macOS development builds), with
first-class handheld support (**MSI Claw**) and the **Khadas VIM1S** as the verified
minimum hardware target.

> **Status:** Code parity complete across all **28 GOG SWAT 3 TGOTY missions** + optional
> **SWAT 4 Gold / Stetchkov** campaign, visual, mocap & lightmap bridge (`L0`–`L6` C11 engine:
> VFS, clean-room `.scn`/`.gsm`/`.gsa`/`.cmp`/`.dat`/`.sse`/`.bmp`/`.tga`/`.jpg`/`.ogg`/`.wav`/`.uax`/`.utx`/`.usx`/`.ukx`/`.s4m`
> readers, runtime `dlopen` Indeo 5 `.avi` video/audio with non-libav static fallback,
> perspective-correct Z-buffered 3D renderer + `opengles2` streaming + ES3 `gpu_world`,
> baked `.scn`/`.s4m` ray-cast lightmaps, `SWAT 3 GOTY` 1:1 graphical shell menus paired with
> 100% SWAT 4 in-game textures, `SwatFXtex`/`Coronas` decals (`MODULATE2X`), 3D `SWATgear_sm.usx`
> gear, UKX mocap animations, and floor contact shadows across both `.scn` and `.s4m` missions,
> cell-and-portal Spatial Awareness with adaptive AABB sight/LOS culling across up to
> `1,000,000`-poly scenes, 5-officer SWAT Element AI (`FALL_IN` breadcrumb/doorway recovery)
> & 625-row contextual command menus, authentic suspect Enemy AI (patrols, alert investigation,
> auto bursts, mag reloads, sidearm fallback, morale shock) & original `@NPC3`/`@S4VO` voices,
> zero-glitch all-73-map parity (28 `.scn` + 21 SP / 24 MP `.s4m`, grounded SWAT van deck &
> stoop spawns, `8192`/3.6M ES3 `gpu_world` caps), Education/`MissionW` training, Credits & Career Medals,
> suspect/civilian compliance & RoE scoring, Shell/HUD with menus-only touch and mapping-layer
> controller Aim Assist, and self-hosted 5/10-player Co-op, Team Co-op, Deathmatch, Team DM &
> LMS with dual-team Observer PiP, unlocked 60–120+ FPS sub-tick render interpolation & VRR
> `--vsync`/`--no-vsync` keeping the deterministic 30 Hz `D-009` simulation tick intact, and full
> original SWAT 3 audio parity). **74/74** tests pass in Release & ASan+UBSan+LSan (`2026-11-26`), **MSI Claw
> `[hw]`** (`gamescope -r 120 --adaptive-sync`, `--gpu-world --world-percent 70`) hits
> **117.15–119.46 FPS** in live Xbox360 pad + PipeWire playtests (`0` dropped frames, `0`
> late/over-budget audio callbacks, `PAR-V2` closed), and **physical Khadas VIM1S `[hw]`** passes
> native `--replay 300`, `28`-map/`53`-entry `sa_bench` (`1.225 ms/tick` slowest SA PASS), and
> live Wayland + Mali-G31 Panfrost ES3 + ALSA playback at **37.33–48.57 FPS** unlocked (`0` ALSA
> glitches, `PAR-V1` closed). Only original `swat.exe` SA envelope measurements (`PAR-R2`) and
> owner `D-006` tool scope (`PAR-OWN`) remain external (see [`ROADMAP.md`](ROADMAP.md) &
> [`docs/HANDOVER.md`](docs/HANDOVER.md)).

## Binding requirements (owner, 2026-11-17)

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

## Quick Start (3 Steps)

1. Obtain your legally purchased GOG offline installer (`setup_swat3_tgoty_2.0.0.32.exe`).
2. Verify SHA-256 manifests and extract game data into your user directory (never
   modifying your original copy):
   ```sh
   ./tools/install.sh --source /path/to/setup_swat3_tgoty_2.0.0.32.exe
   ```
3. Build and launch `swat3port`:
   ```sh
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build build
   ./build/swat3port
   ```

## Disclaimer

swat3-port is an independent fan project. It is **not affiliated with, endorsed by or
sponsored by** Sierra, Sierra Northwest, Activision, GOG or any rights holder. "SWAT 3"
and related marks belong to their owners and are used here only to describe
interoperability. **This repository contains zero game data, code, music, video, or
artwork.** See `LEGAL.md`.

## Licence

Code: GPL-3.0-or-later (`LICENSE`). Docs: CC BY 4.0 (`LICENSE-docs`). Game data: yours,
never redistributed.
