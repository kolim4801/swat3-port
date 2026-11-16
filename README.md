# swat3-port

A clean-room, native Linux/macOS engine for running the 1999/2001 tactical first-person
shooter **SWAT 3: Close Quarters Battle** ("Tactical Game of the Year Edition" / Elite
Edition content) natively, from your own legally purchased **GOG copy**. Targets Linux
**x86_64** and **ARM64** and **macOS**, with first-class handheld support (MSI Claw) and
the **Khadas VIM1S as the minimum hardware target**.

> **Status:** bootstrap / planning. No playable build yet. Start at `docs/HANDOVER.md`,
> full plan: `docs/plan/MASTER-PLAN.md`.

## Binding requirements (owner, 2026-11-17)

1. **Full feature parity** with the owner's GOG copy (Elite Edition: all missions,
   career, self-hosted multiplayer). Nothing the original game can do may be missing.
2. **Only additions allowed:** game **controller support**, **aim assist** (toggleable
   on/off in settings; helps controller aiming), **touch input for menus only** (no
   touch in gameplay). Any other addition needs explicit owner approval (D-006).
3. **Multiplayer is pure self-hosted:** one instance hosts, others join by
   **IP address + port** (plus LAN discovery where the original had it). No master
   server, no accounts, no matchmaking, no online services of ours (D-005).
4. **The signature Spatial Awareness system must be preserved** (sound propagation
   through level geometry + AI perception + procedural audio mixing) — dedicated
   workstream `SA-*` with behavioral parity probes.
5. **Minimum target VIM1S** (4× Cortex-A35, Mali-G31, GLES 2/3 only, 2 GB RAM,
   KMSDRM-capable): measurable budgets are acceptance criteria (MASTER-PLAN §7).

## How it will work

1. Buy the game (GOG `setup_swat3_*.exe` — Tactical Game of the Year Edition).
2. Run the installer (family style: verify every file against SHA-256 manifests in
   `manifests/`, extract into your data dir, never touch the original install).
3. Start `swat3port`.

## Disclaimer

swat3-port is an independent fan project. It is **not affiliated with, endorsed by or
sponsored by** Sierra, Sierra Northwest, Activision, GOG or any rights holder. "SWAT 3"
and related marks belong to their owners and are used here only to say which game this
engine is compatible with. **This repository contains no game data, code, music, video
or artwork.** You need your own copy of the game. See `LEGAL.md`.

## Build (once there is code)

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build && ctest --test-dir build --output-on-failure
```

## Documents

`docs/HANDOVER.md` (start here) · `docs/plan/MASTER-PLAN.md` (the plan) ·
`ARCHITECTURE.md` · `ROADMAP.md` · `BACKLOG.md` · `DECISIONS.md` · `LEGAL.md`.

## Licence

Code: GPL-3.0-or-later (`LICENSE`). Docs: CC BY 4.0 (`LICENSE-docs`). Game data: yours,
never redistributed.
