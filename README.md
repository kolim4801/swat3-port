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
> baked `.scn`/`.s4m` ray-cast lightmaps, 3D room-lit actors & floor contact shadows,
> cell-and-portal Spatial Awareness with 3D sight/LOS AABB culling, 5-officer SWAT Element AI
> & 625-row contextual command menus, Education/`MissionW` training, Credits & Career Medals,
> suspect/civilian compliance & RoE scoring, Shell/HUD with menus-only touch and mapping-layer
> controller Aim Assist, and self-hosted 5/10-player Co-op, Team Co-op, Deathmatch, Team DM &
> LMS with dual-team Observer PiP). **74/74** tests pass in Release & ASan+UBSan+LSan, MSI Claw
> `[hw]` live `claw-swat3` Wayland/`gamescope`/ES3/PipeWire/controller playtest (`30.09 fps`,
> `0` dropped frames, `0` late/over-budget audio callbacks, `0.302 ms/tick` 28-map SA, `PAR-V2`
> closed) and ARM64 `[box]`/`[proxy]` benchmarks pass; only Wave 12 physical Khadas VIM1S
> re-confirmation under `vim1s_dev` (`PAR-V1`), original `swat.exe` SA envelope measurements
> (`PAR-R2`), and owner `D-006` tool scope (`PAR-OWN`) remain external (see
> [`ROADMAP.md`](ROADMAP.md) & [`docs/HANDOVER.md`](docs/HANDOVER.md)).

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
