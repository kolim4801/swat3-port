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

## Map-by-map port baseline

The stock GOG compatibility suite in `tests/test_spatial_missions.c` pins
one passage per mission. Each probe records the in-port level and filter
response for a running-footstep event, verifies its arrival direction against
the portal, and exercises the player mixer, AI response, and scene sight
query. Each probe verifies the room at both measurement points. Door probes
check open and closed states. MissionA and Mission V use open passages.
Additional Mission V checks cross two physical door panels with the doors
closed and open. At all 53 stock entry points, the test verifies the lead's
position against the map, the floor and listening rooms, and the room's
reverb on a local sound. It then repeats 60 simulation ticks twice with
seed `0x53574154` and compares the resulting digests.

Every compiled room pair appears in the live room graph across the 28
installed maps. A compiled record supplies a link when the pair has none.
When mixing authored and compiled links, an additional opening requires
mapped floors on its two sides and a clear static ray. The regression with
one door and a second open passage rejects sample routes through a solid
wall, beyond the floor, or across a third room. Acoustic routing tracks the
opening used to enter each room and considers the final leg to the listener.
A three-room test covers a farther entrance with a shorter continuation.
The map load precomputes a fully open attenuation bound to speed that search.
The actual route uses the current opening of every door.

The fixture uses a controlled masking level between the measured open and
closed levels for the AI response check. Default masking, relative audio
energy, and directional output are checked separately. The probes pin the port's
response. Original-game thresholds and alert timing remain open under PAR-R2.

Run the full corpus from a build configured with
`-DSWAT3_TEST_GAMEDATA=<installed-gamedata-dir>` using
`ctest --test-dir <build-dir> -R "^spatial_missions_owner$" -V`. For one map, run
`SWAT3_TEST_GAMEDATA=<installed-gamedata-dir> <build-dir>/tests/test_spatial_missions --map MissionA`.

The 2026-11-20 run passed all 28 map probes on the physical VIM1S and the
x86-64 rootserver. The 53 entry-point replay digests matched across the two
platforms.
A separate official GOG installation attempt in a fresh Wine prefix exited
with code 40 after writing the game files. Booting those files still reached
the CD-key screen. The original reference measurements remain pending.

The Relay Annex fixture puts its door after 256 empty brush models to exercise
door movement, sight, audio and snapshot restore beyond the former model
limit. The installed training map loads all 145 authored doors. Its
installed-data test advances and restores the last door, runs the sight and
audio probe, and repeats all three training entries. The larger door table
changes the multiplayer snapshot size. Use the same build on the host and
each joining client.
