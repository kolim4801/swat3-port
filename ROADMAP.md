# Roadmap

Phases and gates (`docs/plan/MASTER-PLAN.md` §8). Status re-graded 2026-11-18
(PAR-S1): L1–L5 delivered a **vertical slice** on original data — parity is
**open**; the binding gap queue is `docs/plan/PARITY-GAPS-AGY-20261118.md`.

| Phase | Scope | Gate | Status |
|---|---|---|---|
| **L0 Bootstrap** | CMake/Ninja C11 harness, SDL2 platform + 30 Hz fixed-tick loop, GLES2 + software present backends, input + mapping-only aim assist, replay hash | 11/11 tests + VIM1S L0-6 smoke green | **Done (2026-11-17)** |
| **L1 Source & formats** | GOG `2.0.0.32` SHA-256 manifests, clean-room format specs (`docs/formats/`), PKZIP/Deflate VFS, `.dat`/`.sse`/`.bmp`/`.tga`/`.scn`/`.gsm`/`.cmp`/`.wav` readers, `tools/install.sh` | `test_vfs_fmt` + `test_install` + `check-clean` green | **Vertical slice (2026-11-17)** — formats for ~15 of ~40 data families; PAR-R5 open |
| **L2 First real mission** | 3D perspective-correct Z-buffered `.scn` + `.gsm` renderer, rotating `Door` submodels, player physics/lean/weapons, tactical HUD | `MissionA` walkable & playable >30 fps | **Vertical slice (2026-11-17)** — invented lore/roster/weapons stand in for data; PAR-H1..H11 open |
| **L3 Full SP gameplay** | All 28 GOG missions, 4-man SWAT Element AI & command tree (`1`–`6`), flashbang/shout morale & arrest/RoE scoring, Shell screens, menus-only touch | Full SP flow + Aim Assist & Touch invariants green | **Vertical slice (2026-11-17)** — 6 of the full command tree, generic AI/objectives/scoring; PAR-G*/PAR-D* open |
| **L4 SA parity & devices** | Cell-and-portal Spatial Awareness (`SA-P01`..`SA-P10`), 16-voice low-pass/reverb mixer, MSI Claw (`x86_64`) & Khadas VIM1S (`ARM64`) hardware verification | `SA-P01`..`SA-P10` green; Claw + VIM1S verified | **Vertical slice (2026-11-17)** — SA **self-consistent, unmeasured** (PAR-S2 → PAR-R2); video playback open (PAR-D19); only L0 verified on VIM1S (PAR-V1) |
| **L5 Self-hosted MP** | In-process TCP listen server (`--host`), `IP:port` join (`--join`), UDP LAN discovery (`:27963`), deterministic `FNV-1a/64` lockstep | Loopback & LAN Co-op lockstep verified | **Vertical slice (2026-11-17)** — co-op lockstep works; 10-player/adversarial modes/chat open (PAR-M1..M5) |
| **L6 Parity completion** | Close every PAR item in `docs/plan/PARITY-GAPS-AGY-20261118.md` (RE harness PAR-R1/R2, data-driven everything PAR-H/D, gameplay PAR-G, MP PAR-M, budgets PAR-V) | **All PAR items closed with evidence (data source + implementation + regression test + parity evidence); zero open PAR rows** | **Open** (queue started 2026-11-18) |
