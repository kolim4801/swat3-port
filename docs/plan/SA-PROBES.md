# Spatial Awareness — behavioral probe matrix (grows during L1/L2)

Parity contract (D-011): parity is defined by these measured envelopes, not by extracted
internal constants. Each probe: run on the original (owner's copy), record numbers
(alert latency, audible distance, tier behavior), then assert the reimplementation stays
within tolerance in the sim test harness.

> **Status (2026-11-18, PAR-S2): self-consistent, unmeasured.** The engine passes its
> own SA probe tests on synthetic worlds (`test_gameplay.c` `test_sa_probes`) — that is
> self-consistency, **not** parity. No probe has been measured on the original yet;
> "green" claims for SA-P01..P10 are void until the measured envelopes land via PAR-R2
> (reference harness, n≥3).

## Probe scenarios

| ID | Scenario | Measure | Status |
|---|---|---|---|
| SA-P01 | Gunshot in room A, target NPC in adjacent room B, door A–B **open** | alert latency, alert distance | pending (needs original) |
| SA-P02 | Same, door **closed** (wall path) | alert latency/occurrence, audio muffle tier | pending |
| SA-P03 | Gunshot same room, varying distance | audible radius per room material | pending |
| SA-P04 | Footsteps at distance × material matrix | audible-set membership | pending |
| SA-P05 | Door open/close while sound propagates | perception update latency | pending |
| SA-P06 | Sight: dark corner vs lit corner | acquisition range | pending |
| SA-P07 | Sight: through doorway vs window vs wall | LOS rules | pending |
| SA-P08 | Radio chatter through walls (element scope) | always-audible semantics | pending |
| SA-P09 | Suspect hears approach → takes cover/surrender thresholds | morale/compliance interaction | pending |
| SA-P10 | Audio mix: distant gunshot through open door (player ears) | muffle/echo tier audible result | pending |

## Measurement protocol (original)

Scripted play on the owner's copy (Windows VM or careful manual test plans), fixed
scenario maps, repeated n≥3 per cell; record video + notes; reduce to envelope numbers
into this table. Disassembly may complement, but committed conclusions stay behavioral.

## Reimplementation tests

Each SA-Pxx becomes a sim-harness test with the level mocked from FMT-4 data
(portals/materials) and scripted stimulus/response assertions. CI runs the full matrix
per SA commit (L3+). A regression in any green probe = bug (AGENTS rule 7).
