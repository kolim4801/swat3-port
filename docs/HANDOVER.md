# Handover — swat3-port (start here)

**Stand:** bootstrap/planning, 2026-11-17. No playable build yet.

## What this is
Clean-room native port of SWAT 3: CQB (owner's GOG "Tactical Game of the Year Edition",
Elite content) to Linux x86_64/ARM64 + macOS; minimum target Khadas VIM1S. Full feature
parity required; only allowed additions: controller support, aim assist (settings
toggle), touch for menus. Multiplayer is pure self-hosted (host + join by IP:port,
LAN discovery). The signature Spatial Awareness system (sound propagation + AI
perception + procedural audio) must be preserved — SA-* workstream.

## Read in this order
1. `README.md` — binding requirements summary
2. `AGENTS.md` — binding rules for any agent working here
3. `docs/plan/MASTER-PLAN.md` — the plan (inventory, methodology, architecture, SA,
   budgets, roadmap L0..L5, risks)
4. `DECISIONS.md` — D-001..D-012 (esp. D-002 parity baseline, D-003/D-004 input
   additions, D-005 self-hosted MP, D-006 additions freeze)
5. `ROADMAP.md` / `BACKLOG.md` — phases + epics; slices live in the organizer watchdog
   checklist (`organizer/watchdog/checklists/swat3-port.md`), `CHECKLIST.md` here is a
   live symlink (not committed).

## Current state / next steps
- L0 slices (asset-free bootstrap) are queued in the watchdog checklist and dispatch
  off-peak (GLM) via `aio-project-watchdog`.
- **OWN-1 (owner-blocked):** GOG offline installer or installed folder needed for L1
  (manifests, format RE). Everything in L0 proceeds without it.
- SA probe scenarios: `docs/plan/SA-PROBES.md` (grows during L1/L2).

## Working rules (short form)
C11 + SDL2, no Python, deterministic fixed tick, budgets are gates, pre-commit gate
(hook: codex-oauth + gpt-6.1-sol; DeepSeek retired 2026-11-17) before every commit,
one repo = one agent, never build in `/tmp`, keep this file current.
