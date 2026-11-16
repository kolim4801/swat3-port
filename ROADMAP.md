# Roadmap

Phases and gates; full detail in `docs/plan/MASTER-PLAN.md` §8. Slices land in the
organizer watchdog checklist (`watchdog/checklists/swat3-port.md`) as server-doable
units.

| Phase | Scope | Gate |
|---|---|---|
| **L0 Bootstrap** | build/test harness, platform layer, renderer skeleton (GLES2 + software stub), input skeleton incl. aim-assist settings plumbing, perf instrumentation | test-pattern scene via both render paths on x86_64; `check-clean` green; budgets instrumented |
| **L1 Source & formats** | owner GOG copy (**owner-blocked**), manifests, FMT-0 community survey, FMT-1 archive/container, FMT-2 text/config, complete feature inventory from the copy | every required format: doc + dumper + fixture; inventory §1.4 complete |
| **L2 First real mission** | load one original mission (FMT-3/4/5), player movement/collision/lean, weapon basics, HUD basics, ARM64 proxy budget measurement | walkable original mission solo, 30+ fps within budget on proxy |
| **L3 Full SP gameplay** | element AI + command tree, morale/compliance/surrender, arrests/scoring/report, mission scripting, menus/career, difficulty levels, audio + SA v1, aim-assist acceptance tests, menus-touch | SP campaign playable start-to-finish; SA probes pass; SP inventory rows done |
| **L4 SA parity & devices** | SA tuning vs measured envelopes, cutscenes (skippable), software-raster parity pass, VIM1S on-device budgets, Claw configs | VIM1S budgets green; SA probe matrix green; videos play |
| **L5 Self-hosted MP** | net/ listen server + IP:port join + LAN discovery, lockstep, co-op + adversarial modes | **FEATURE PARITY COMPLETE** (all inventory rows); 5 LAN clients, ≥30 min lockstep without desync |

Ordering rule: one playable real mission (L2) as early as possible; MP strictly last
(parity requirement, deterministic base built from L0).
