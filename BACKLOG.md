# Backlog (epics → slices land in the watchdog checklist)

## EPIC: L0-BOOT (bootstrap, asset-free)
- L0-1 CMake/Ninja skeleton, C11, test harness, `check-clean`/`perf-check` targets
- L0-2 platform/: SDL2 window, fixed-tick loop, logging, settings ini
- L0-3 render/: scene API, GLES2 present path, software rasterizer stub, test-pattern scene
- L0-4 input/: mouse+keyboard, controller mapping tables, aim-assist settings plumbing (ini)
- L0-5 determinism CI test (same-input ⇒ same-hash replay)

## EPIC: L1-FMT (source & formats; needs owner GOG copy)
- L1-0 FMT-0 community RE survey → docs/formats/research-notes.md
- L1-1 manifests: installer + installed-tree sha256 (isleforge classifier style)
- L1-2 FMT-1 archive/container RE + VFS reader
- L1-3 FMT-2 text/config/script RE + typed readers
- L1-4 feature inventory completion from the copy (§1.4)
- L1-5 FMT-3 textures; L1-6 FMT-4 geometry/levels incl. portal graph; L1-7 FMT-5 models/anims; L1-8 FMT-6 audio + SA metadata; L1-9 FMT-7 video

## EPIC: L2-MISSION (first real mission)
- geometry/texture load, player movement/collision/lean, weapon basics, HUD, proxy budgets

## EPIC: L3-SP (full single-player)
- element AI + command tree; suspect/civilian morale/compliance; arrest/scoring/report;
  mission scripting; menus/career; difficulty; audio + SA v1; aim-assist acceptance tests; menus-touch

## EPIC: L4-SA-DEV (SA parity + devices)
- SA probe matrix green; cutscenes; software parity; VIM1S on-device gate; Claw configs

## EPIC: L5-MP (self-hosted multiplayer)
- listen server, IP:port join, LAN discovery, lockstep over fixed tick, co-op + adversarial modes

## Owner-blocked
- **OWN-1:** provide GOG offline installer (`setup_swat3_*.exe`) or installed folder
  for manifests + format RE (L1+ depends on this; L0 does not).
