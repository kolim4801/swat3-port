# swat3-port — Agent Rules (binding)

Clean-room native port of SWAT 3: CQB (owner's GOG "Tactical Game of the Year Edition",
Elite Edition content) to Linux x86_64/ARM64 + macOS. Minimum hardware target: Khadas
VIM1S. Family sibling of `isleforge` / `realmrun` — follow their conventions.

## Non-negotiable rules

1. **Clean-room discipline:** never copy, paste, commit or link original code or
   decompiler output. Disassembly/Ghidra work happens for *notes only*
   (docs/formats/*.md). No game assets in the repo, ever. The parity source of truth is
   the owner's GOG copy + the feature inventory in `docs/plan/MASTER-PLAN.md` §1.
2. **Full feature parity required.** Nothing SWAT 3 can do may be missing. The ONLY
   additions allowed are: (a) controller support, (b) aim assist (settings toggle,
   mapping-layer only — never touches sim/ballistics/hit determination), (c) touch for
   **menus only**. Everything else needs explicit owner approval first (DECISIONS D-006).
3. **Multiplayer = self-hosted only:** in-process listen server, join by `IP:port`,
   LAN broadcast discovery. No master server / accounts / matchmaking / online services.
4. **Language & deps:** C11 only (no C++ core), SDL2 (2D/renderer API, opengles2 driver
   on ARM, KMSDRM-capable), CMake + Ninja, clang/gcc. **No Python** anywhere (family
   rule). New dependencies need a written size/licence justification in DECISIONS.md.
5. **VIM1S budgets are acceptance criteria** (MASTER-PLAN §7): measure before merging
   perf-relevant work; cgroup-limited ARM64 proxy first, real VIM1S confirmation at the
   gate. Never regress a budget without an owner-approved decision entry.
6. **Deterministic sim from day one:** fixed tick, no unseeded RNG in sim paths, replay-
   friendly state. This is the base for the L5 multiplayer milestone.
7. **Spatial Awareness is the signature feature** — behavioral parity probes
   (`docs/plan/SA-PROBES.md`) must pass; a refactor that degrades SA behavior is a bug.
8. **Pre-commit gate:** before every `git commit`, let the hook review the staged diff
   — strictly **codex-oauth + gpt-6.1-sol** (hook Regelstand a3-2026-11-15; DeepSeek is
   retired from all policies/hooks since 2026-11-17). Only a confirmed `VERDICT: FAIL`
   blocks; API/network outages warn but do not block. Bypass only consciously via
   `SKIP_REVIEW_GATE=1`; with `--no-verify` run the confirming review manually first.
9. **One repo = one agent.** No concurrent writers. Watchdog workers: stay within the
   tool-call/time caps, keep `check-clean` green, follow the slice in CHECKLIST.md.
10. **Never build in `/tmp`** (7.9 GB tmpfs): use `build/` in-repo or `/srv/storage/tmp`.

## Repo map

- `docs/plan/MASTER-PLAN.md` — the plan (inventory, RE methodology, architecture, SA
  workstream, AI workstream, input/aim-assist, budgets, roadmap L0..L5, risks).
- `docs/formats/` — clean-room RE notes per file format (notes only, no decomp code).
- `docs/plan/SA-PROBES.md` — spatial awareness behavioral probe scenarios.
- `manifests/` — SHA-256 manifests for the owner's GOG edition (installer + installed
  tree, isleforge style). `tools/` — C11 format dumpers and installer helpers.
- Checklists live in the organizer watchdog (`organizer/watchdog/checklists/swat3-port.md`);
  `CHECKLIST.md` here is a live symlink, not committed.
