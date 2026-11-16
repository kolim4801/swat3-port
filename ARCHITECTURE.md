# Architecture (bootstrap draft, 2026-11-17)

Detailed design: `docs/plan/MASTER-PLAN.md` (§4 engine, §5 Spatial Awareness,
§4.1 input/aim assist, §6 self-hosted MP). Decisions: `DECISIONS.md`.

## Components
```
swat3port-install  (installer, first-class deliverable)
  ├─ source detect: GOG setup_swat3_*.exe (Inno Setup) or installed game folder
  ├─ verify: SHA-256 per file against manifests/<edition>.sha256 (+ installed-tree manifest)
  ├─ extract: unpack into $XDG_DATA_HOME/swat3port/gamedata (copy/reflink, never in place)
  └─ settings step: defaults from config/defaults/settings.ini (handheld), --non-interactive
swat3port  (engine)
  ├─ core/      fixed-tick deterministic loop, settings, logging, math
  ├─ vfs/       read-only case-insensitive VFS (mmap big / heap small, zero-copy ranges)
  ├─ fmt/       format readers per docs/formats/*.md
  ├─ render/    GLES2/3 first-class + software rasterizer fallback, one scene API;
  │             internal 640x480/800x600-class, output fit/integer/linear/nearest
  ├─ sim/       player, element, suspects/civilians, weapons, doors/world, mission scripts
  ├─ ai/        command stack, perception blackboard, morale/compliance behaviors
  ├─ sa/        Spatial Awareness: propagation (portal graph), perception, procedural mixer
  ├─ ui/        menus (mouse/controller/menus-touch), HUD, mission report
  ├─ input/     mouse+keyboard, controller mapping, aim assist (mapping layer only)
  ├─ net/       self-hosted MP: in-process listen server, IP:port join, LAN discovery
  └─ platform/  SDL2, paths, KMSDRM-capable
```

Language: **C11** only, CMake + Ninja, clang/gcc, SDL2; optional runtime-only FFmpeg
(dlopen) for cutscene video. Platforms: Linux x86_64/ARM64 (Wayland/X11/KMSDRM via SDL),
macOS.

## Binding cross-cutting rules

- **Deterministic sim:** fixed tick, seeded+logged RNG, no wall-clock in sim (MP-ready).
- **Aim assist = input mapping layer only**; assist OFF ⇒ behavior identical to the
  original mouse path (acceptance-tested).
- **Touch exists only in ui/ menus**; no gameplay touch handlers (D-004).
- **VIM1S budgets (MASTER-PLAN §7) are regression gates** from L2 on.
- Renderer: 1999-era scenes are light for Mali-G31; software path shares the scene API
  (family rule), used headless/CI and as fallback.
