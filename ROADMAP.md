# Roadmap

Phases and gates (`docs/plan/MASTER-PLAN.md` §8).

| Phase | Scope | Gate | Status |
|---|---|---|---|
| **L0 Bootstrap** | CMake/Ninja C11 harness, SDL2 platform + 30 Hz fixed-tick loop, GLES2 + software present backends, input + mapping-only aim assist, replay hash | 11/11 tests + VIM1S L0-6 smoke green | **Done (2026-11-17)** |
| **L1 Source & formats** | GOG `2.0.0.32` SHA-256 manifests, clean-room format specs (`docs/formats/`), PKZIP/Deflate VFS, `.dat`/`.sse`/`.bmp`/`.tga`/`.scn`/`.gsm`/`.cmp`/`.wav` readers, `tools/install.sh` | `test_vfs_fmt` + `test_install` + `check-clean` green | **Done (2026-11-17)** |
| **L2 First real mission** | 3D perspective-correct Z-buffered `.scn` + `.gsm` renderer, rotating `Door` submodels, player physics/lean/weapons, tactical HUD | `MissionA` walkable & playable >30 fps | **Done (2026-11-17)** |
| **L3 Full SP gameplay** | All 28 GOG missions, 4-man SWAT Element AI & command tree (`1`–`6`), flashbang/shout morale & arrest/RoE scoring, Shell screens, menus-only touch | Full SP flow + Aim Assist & Touch invariants green | **Done (2026-11-17)** |
| **L4 SA parity & devices** | Cell-and-portal Spatial Awareness (`SA-P01`..`SA-P10`), 16-voice low-pass/reverb mixer, MSI Claw (`x86_64`) & Khadas VIM1S (`ARM64`) hardware verification | `SA-P01`..`SA-P10` green; Claw + VIM1S verified | **Done (2026-11-17)** |
| **L5 Self-hosted MP** | In-process TCP listen server (`--host`), `IP:port` join (`--join`), UDP LAN discovery (`:27963`), deterministic `FNV-1a/64` lockstep | Loopback & LAN Co-op lockstep verified | **Done (2026-11-17)** |
