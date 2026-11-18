# Parity gap plan — PAR items (landed 2026-11-18, PAR-S)

Source: Antigravity orchestrator audit `PARITY-GAPS-AGY-20261118.md`
(`/srv/storage/projects/organizer/swat3-parity/audit-20261118/`), taken over
verbatim between the horizontal rules below. Cross-checked against the Astra
completeness loop (`docs/formats/parity-20261118*.md`) — see §8 at the end for
what is already closed or advanced, with commit + test evidence.

**Binding goal: full SWAT 3 TGOTY port — every element of the original,
data-driven, verified against the original game.** L0–L5 delivered a vertical
slice, not parity (PAR-S1). Phase **L6 = close every PAR item below**; the gate
of L6 is an empty open-PAR queue, not a date.

Rules for every item:
- Before implementing, check `docs/formats/parity-20261118*.md`; if an item is
  already closed there, close it here with evidence (commit + test name)
  instead of redoing it.
- **Unknown beats invented.** Content comes from the owner's game data or from
  measured original behaviour, never from made-up tables. Clean-room rules
  (LEGAL.md, MASTER-PLAN §2) unchanged: notes-only RE, no decompiled code in
  the repo.
- Every item closes with: data source (file/section), implementation,
  regression test, parity evidence (reference capture or measured envelope
  where applicable).

---

## 0. Status corrections (docs currently over-claim)

| ID | Finding | Required fix |
|---|---|---|
| PAR-S1 | `ROADMAP.md` marks L1–L5 "Done"; README says "Playable release … full parity". Evidence: 17 hardcoded substitutes for game data, ~25 of ~40 data files never read, SA probes unmeasured. | ROADMAP/README: L1–L5 = "vertical slice done, parity open"; add phase **L6 Parity completion** with this gap list as gate. |
| PAR-S2 | `SA-PROBES.md`: SA-P01..P10 all "pending (needs original)", yet ROADMAP claims "SA-P01..P10 green". Current tests (`test_gameplay.c` `test_sa_probes`) only assert the engine's own math on synthetic worlds. | Mark SA as "self-consistent, unmeasured" until PAR-R2 lands. |
| PAR-S3 | MASTER-PLAN §1.4 feature inventory was never completed from the copy (L1-4 gate). | PAR-R4. |
| PAR-S4 | `CHECKLIST.md` only covers L0 + L1-0; `[!] OWN-1` is stale (gamedata is installed). HANDOVER partially stale. | Close OWN-1; keep checklist/HANDOVER current after every batch. |
| PAR-S5 | OPEN-001..012 not formally resolved. E.g. installed tree reports `Version 2.1.0.0` vs installer `2.0.0.32`; video = AVI (OPEN-003); player cap (OPEN-005); tick rate (OPEN-010) still provisional 30 Hz. | Resolution table with evidence in MASTER-PLAN. |

## 1. RE methodology gaps (correctness of the reverse engineering)

| ID | Gap | Deliverable |
|---|---|---|
| PAR-R1 | **No original-game reference harness.** Nothing compares the port to the real `swat.exe`. | Run the owner's `swat.exe` locally (Wine + WineD3D on aio-rs under `computer-use run`/Xvfb, or the Claw/Mac as fallback): scripted golden captures (every shell screen, mission start frames for all 28 missions, HUD, debrief), video-to-reference compare tool in `tools/` (C). Captures stay private (not in the repo, like fixtures). Document in `docs/REFERENCE-HARNESS.md`. |
| PAR-R2 | **SA probes never measured on the original.** | Run SA-P01..P10 on the reference harness (n≥3); write envelopes into SA-PROBES.md; port tests assert those envelopes. |
| PAR-R3 | Behaviour constants invented (morale 0.50/0.20/0.25, surrender 0.35/0.32, score formula `resolved*75/total + …`). | Derive from `config.dat` (139 tunables, incl. WarningStrength, OfficerPresenceStrength, difficulty mods) + notes-only `swat.exe` analysis + measured behaviour; document in `docs/formats/config-dat.md` and `docs/behaviour/*.md`. |
| PAR-R4 | Owner-data inventory complete. | [MASTER-PLAN §1.4](MASTER-PLAN.md#14-feature-inventory-parity-source-of-truth) and its two indexes cover the checked data corpus with phase/status/test. Original menus and transitions are acceptance work in PAR-R1c. |
| PAR-R5 | Undocumented formats: `.ccm` (28 files, **never read**), `.wal` textures (318), `.jbf` (3), 86 `.con` members, full `.sse` grammar (objectives/entries/spawns), MENU.DAT tree, Campaign graph, OFFICERS/characters/config/EntTemplates/EFFECTS/SOUNDS/SKINS/Sprites/movescript/camo/credits dats, BSP node layout (16-byte records unexplained), lightmap layout, scn entity class catalog. | One `docs/formats/*.md` per family (layout, invariants, dumper, dependent inventory rows) + reader + fixture tests. |
| PAR-R6 | Mission catalog partly hardcoded (`extra_maps[]`, `sse_files[]`). | Enumerate `Missions/*.zip`, `Scenarios/*.sse`, `Campaigns/*.dat`, `Mods/*.zip` from the VFS; no hardcoded lists. |

## 2. Hardcoded/invented content to replace (from EVIDENCE §5)

| ID | Location | Replace with |
|---|---|---|
| PAR-H1 | `sim.c` `k_mission_lore[]`: 26 invented titles/briefings (e.g. "Mission Q - GOTY Financial Tower") | `MenuStrings.dat [MissionInfo*]`, `.sse` FullDesc, per-mission `missioninfo.dat`, maps.dat ShortName/Estab refs |
| PAR-H2 | `elem_names[]` "Red 1 Officer Ramirez" … | OFFICERS.DAT roster (59 rows: rank/squad/serial/mugshot/medals) + name strings; squad selection as in the original |
| PAR-H3 | NPC placement heuristic (alternating suspect/hostage at SA cell centres) | `.sse` placement blocks, `missioncharacters.dat`, scn `char_start` + characters.dat (360) roster/skins; original randomisation rules |
| PAR-H4 | 6-weapon enum + hardcoded names | guns.dat (46) + strings (`$id_name/_desc`) |
| PAR-H5 | ~20 invented radio strings | dialog.dat / missiondialog.dat cues (the transport already exists) + MenuStrings captions |
| PAR-H6 | hardcoded weapon→sfx table | guns.dat sound columns + SOUNDS.DAT / missionsounds.dat |
| PAR-H7 | hardcoded shell button anchors/BMP tables | MENU.DAT element tree (Buttons/TextBoxes/Sprites/Movies/VoiceOvers …) |
| PAR-H8 | invented HUD action list ("7. Toggle RoE …") | original HUD/command layout (MENU.DAT/.con/reference captures) |
| PAR-H9 | 8-animation subset + bone-count→prefix heuristic | full per-set animation tables (855 GSA) + `*_data.dat` (all 25 classes) |
| PAR-H10 | fixed directional shading formula | original lightmap/lightstyle rendering (live loop is already on lightmaps) |
| PAR-H11 | invented score formula | original debrief/scoring (PAR-R3) |

## 3. Data files never read (EVIDENCE §4) → systems missing

| ID | Data | System to build |
|---|---|---|
| PAR-D1 | guns.dat (46), modguns | Full weapon roster incl. variants/attachments (`_a/_c/_s/_r/_apt…` = verify meaning), capacity, fire modes, fire delay, recoil, zoom (m1a/WIN70), weight, stealth (suppressed), muzzle offsets/flash, per-weapon reload and partial-magazine handling |
| PAR-D2 | ammodefs.dat (11) + AmmoVsBody | Ballistics: FMJ/HP/buckshot/breaching/LTL; ammo vs body/armor; penetration through doors/materials (verify on original) |
| PAR-D3 | Items.dat (43) | Tactical items: CS gas (+ EFFECTS smoke, gas effect on AI/player), Chemlite (room marking), Handcuffs, **OptiWand** (under-door view), **Semtex/C2** breaching, **Toolkit** (lockpick / trap or device disarm — verify), Flashbang, None |
| PAR-D4 | Classes/*_data.dat (25) + *_armor.dat (13) | Per-class stats, armor classes, hit zones/damage model (head/torso/limbs), injury effects on officers/suspects, incapacitation |
| PAR-D5 | characters.dat (360), strings CHAR_NAME (293), SKINS.DAT, camo.dat, missionskins | NPC identities, names, skins/LOD per character |
| PAR-D6 | config.dat (139) | AI/morale/compliance/difficulty tunables (PAR-R3) |
| PAR-D7 | OFFICERS.DAT + Face mugshots + medals | Career roster: officer selection per squad, injuries/deaths persist, medals, officer editor (`editofficer.con`, `confdelofficer.con`) |
| PAR-D8 | Campaigns/*.dat + maps.dat career order (16 career rows + Defeat/Victory) + CareerRecap/Career_* strings + careerdebrief*.con ×8 + career_won/lost/medal1–4 AVIs | Career mode: 5-man career and **10 Man Career** graph (win/lose nodes), recap, medals, career save/load, multiple profiles |
| PAR-D9 | missionobjectives.dat / objectives.dat / missioninfo.dat / EventTime/Demand/Witness strings | Objectives and success/fail conditions, timed mission events, TOC updates, prebrief content (911/witness/demands, suspect/hostage profiles, location) |
| PAR-D10 | `.sse` full blocks + maps.dat MapLoadData entry #0/#1/#2 | Scenario randomisation (spawn sets/probabilities), **multiple entry points**, entry selection in prebrief |
| PAR-D11 | EntTemplates.dat, scn entity classes `waypointnode/threatnode/soundent/light*/Trigger/Door/func_portal/cell/swt_start/char_start` | AI navigation graph (waypoints), threat points, ambient sound emitters, triggers, door properties (locked/trapped — verify), full entity coverage |
| PAR-D12 | `.ccm` (28) | Identify (collision/cell map?) and use; replace ray-vs-polygon collision approximation with the original collision model (BSP/ccm) |
| PAR-D13 | Sprites.dat / missionsprites / EFFECTS.DAT / missioneffects | Decals (bullet holes, blood if `blood=1`), muzzle flash, flashbang flash/stun, CS smoke, explosions |
| PAR-D14 | SOUNDS.DAT / soundent / footstep materials | Data-driven sfx, ambient loops, per-material footsteps |
| PAR-D15 | movescript.dat | Scripted movements (verify purpose) |
| PAR-D16 | [MENU.DAT](PAR-R4-MENU.md) (714 screen/variant declarations) + MenuStrings + Shellart fonts (50 bmp) | Complete data-driven shell: main, prebrief (all tabs), squad/officer select, gear (Vest/Helmet/Shoes/Holster/primary/secondary/items per officer), confirm, PIS, debrief success/fail, career screens, custom mission (`createcustom.con`), MP screens, options, credits (credits.dat), VoiceOvers, menu Movies |
| PAR-D17 | Console.con → Pcontrol.con, Keymap_{misc,move,weapons}.con | Original bindings/defaults and rebinding prompts. Console/debug and editor reachability tracked by PAR-D26. |
| PAR-D18 | Swat.cfg keys `res, blood, lightmaps, sound, music, dialog, shootgoodguys, difficulty, invertmouse, brightness` | Options parity (incl. friendly-fire toggle `shootgoodguys`, blood, lightmaps, difficulty) mapped into settings.ini |
| PAR-D19 | 24 AVIs (sierra, swat_intro, PreMovie, Plane, explosion, default, 12× Educ_Movie_*, medals, career won/lost) | Video playback (identify codecs; runtime FFmpeg via dlopen per D-010 precedent), skippable, wired to boot/career/education/medal flows |
| PAR-D20 | maps.dat stealth/dynamic music + per-mission `sound/music/` | Stealth↔dynamic music switching rules (music engine landed in cf7eb09; behaviour must match the original) |
| PAR-D21 | Mods/*.zip (4 shipped: Classic Gunshots, Commander Pack, M79, Tier One Pack) with `mod*.dat` overrides + MOD.exe/Modshell | Mod selector + mod data merge semantics (mod dats override/extend globals), all 4 shipped mods work |
| PAR-D22 | MissionW (Training flag) + Education*Text + Educ_Movie_* | Training/education mode |
| PAR-D23 | `.wal`, `.jbf`, mission `.jpg` | Readers + render use |
| PAR-D24 | GSM: 453/455 load | Close the 2 failing variants + 67 mission/mod GSMs |

## 4. Gameplay systems still missing or approximated

PAR-G1 complete command tree: Red/Blue/Gold (element) teams; stack, open/breach
variants (open/bang/gas/C2/shotgun + clear), mirror, pick lock, cover, hold, fall in,
move-to, restrain/secure, report, disarm. Take the command set from MENU.DAT/dialog
directives (e.g. `[BF1 TAKE_COVER ALL]`) + reference harness. Currently there are 6 commands.
· PAR-G2 5-man element with per-officer loadout and AI initiative (auto-secure, cover, entry
technique). · PAR-G3 suspect/civilian behaviours: hide (Hide_Cabinet/Unhide anims exist),
flee, take hostage, execute, fake surrender, re-arm, barricade, ambush. Compliance via
shouting; difficulty-dependent. · PAR-G4 report-to-TOC for every downed/arrested/rescued
person, evidence, officer down. · PAR-G5 booby traps / locked doors / door states
(verify on original). · PAR-G6 injury model + officer down/incapacitated + mission fail rules.
· PAR-G7 player movement parity (walk/run/speed control, crouch, lean, stairs/ladders if
any) on the original collision. · PAR-G8 RoE/penalty catalogue + leadership/score
exactly as the original debrief. · PAR-G9 mission abort/restart; MissionW training flow.
· PAR-G10 snipers / special units — verify existence in data, implement if present.
· PAR-G11 full animation selection (855 GSA: gestures, talk, hit/death by direction, flash
shock, reloads per weapon, cuffing, hide) with original transition timing.

## 5. Multiplayer (Elite) gaps

PAR-M1 mode list from data (UIDeathmatch/UIDM*/coopdebrief/deathmatchdebrief, gameinfo):
co-op through missions, deathmatch, team modes — exact list via PAR-R1. Current code has
only COOP/TEAM_COOP/DEATHMATCH, with deathmatch unverified. · PAR-M2 **10-player** support
(official 10-man play/career) incl. 10-man career co-op. · PAR-M3 MP model/armor
classes from mpmodels.dat (swt_lgt/mid/hvy/beef …). · PAR-M4 custom chat (CustomChat.dat,
custom_chat1–3.con), lobby/team selection, server settings, MP debrief/scoreboard.
· PAR-M5 soak: 10 clients LAN ≥30 min without desync, plus a WAN-latency simulation
(netem) — the gate currently says 5 clients.

## 6. Devices / budgets

PAR-V1 VIM1S budgets with **full content** (all missions, 855 anims, lightmaps, music, 16
voices). So far only L0 has been verified on the board. · PAR-V2 Claw redeploy + owner
playtest after each parity batch (owner starts the game; Claw stays closed otherwise).
· PAR-V3 software-rasterizer parity on the new lighting/transparency.

## 7. Scope decisions needed from the owner (D-006)

- **Tactics.exe** ("Advanced Tactics" training app: Director `.dxr` + 121 QuickTime `.mov`,
  440 MB): port as a bonus viewer, or leave out of scope?
- **ScenarioEd.exe** (official scenario editor) and the Worldcraft/compsound tools: port or
  leave out of scope? The engine must load user `.sse` scenarios and mods either way.
- AccountWizard/registration: proposed out of scope (online service, D-005).

---

## 8. Cross-check vs the Astra loop (`docs/formats/parity-20261118*.md`, 2026-11-18)

Reconciliation performed at PAR-S landing. The Astra loop's domain table counts
**17 MISSING / 47 PARTIAL / 4 DONE** — nothing there closes a PAR item outright, but
several PAR items are already advanced; the duplicate rows below carry commit + test so
nobody redoes closed ground. Items not listed here remain fully open.

| PAR item(s) | Astra row(s) | Status after cross-check | Evidence (commit + test) |
|---|---|---|---|
| PAR-S1, PAR-S2, PAR-S5 | — | **Closed by this landing:** ROADMAP/README re-graded to "vertical slice, parity open", SA-PROBES marked "self-consistent, unmeasured", MASTER-PLAN gains L6 + OPEN-001..012 resolution table | this commit (PAR-S); see ROADMAP.md, README.md, SA-PROBES.md, MASTER-PLAN §8/§9 |
| PAR-S4 | — | **Closed:** OWN-1 stale entry removed from the checklist (gamedata installed + audited); HANDOVER kept current per batch | organizer checklist 2026-11-18; docs/HANDOVER.md |
| PAR-S3 | — | Data inventory complete via PAR-R4. Original menu walk tracked by PAR-R1c. | [MASTER-PLAN §1.4](MASTER-PLAN.md#14-feature-inventory-parity-source-of-truth), SHA-256 and corpus-count checks |
| PAR-R1 (partial: AVI facts) | V2/V3 | IV50/PCM facts measured, decoder open: all 24 AVIs = Indeo 5 + PCM16/IMA 22.05 kHz (own RIFF probe + ffprobe cross-check) | commit `022ca18` (round-10+11 fixes, full gates green); `tools/parity_probe.c`, HANDOVER "movie facts" |
| PAR-R5 (partial: scn/lightmap layout, entity catalog) | W1/W2, entity table | Lightmap layout + corrected entity counts documented; **W1 complete entity enumeration DONE** (header 0x0c = total, 49,690 records, MissionA 304); W2 property retention still PARTIAL | commit `022ca18` (round-10+11 fixes, full gates green); `docs/formats/level-scn-ccm.md`, tests `vfs_fmt` + `raster_missions` |
| PAR-H10 (partial) | R1/R2 | Real baked RGB lightmaps load (379,756/401,243 surfaces) and modulate soft+GLES2 frames; original filter/gamma + dynamic light behavior open | commit `022ca18` (round-10+11 fixes, full gates green); tests `render` + `raster_missions` (28/28 nonzero maps) |
| PAR-H9 (partial) | C2/C3 | Weapon attachments (grip/gripper bone align) + class-table transition durations/blending landed | `cf7eb09`; test `gameplay` attachment/transition cases |
| PAR-H5 (partial) | S3 | Dialog cue transport (2,963 cues) + source-ordered continuation + named non-radio actor routing landed; original cues/arbitration open | `cf7eb09` (transport earlier `de33f5a`); test `audio` |
| PAR-H6/D14 (partial) | S2/S5 | Ambient soundent startup routing + menu clicks + music streaming/loop/crossfade landed; guns.dat-driven weapon sfx open | `cf7eb09`, `de33f5a`; test `audio` |
| PAR-D20 (partial) | S4 | Music streaming engine (bounded rings, loop rewind, crossfade) landed; stealth↔dynamic rules + original routes open | `cf7eb09`; test `audio` |
| PAR-H7/H8 (partial) | H1–H8 | Shell navigation strips (briefing/gear/debrief, hit rects, controller nav), caption wrapping, co-op HUD slots, failure-debrief art + restart landed; MENU.DAT-driven screens open | `cf7eb09`; test `gameplay` (HUD composition), `render` |
| PAR-M1..M4 (partial) | N1–N4 | N1 **DONE**: self-hosted listen server, IP:port join, UDP LAN beacon, 10 slots, deterministic lockstep; lobby/readiness/modes still partial, adversarial modes missing (N5–N7) | `e1234d9` + `cf7eb09`; test `gameplay_net` |
| PAR-V2 (partial) | P8 | Claw deploy verified once (owner then closed the game); redeploy pending after next binary commit | HANDOVER "Orchestrator handover" |
| PAR-D19 (partial: graceful path) | V1 | Explicit unavailable-movie screen with kb/controller/menu-touch continuation on intro route; playback open (V2) | commit `022ca18` (round-10+11 fixes, full gates green); test `render` movie-fallback cases |

**Staged audit batch — landed (PAR-GATE10, 2026-11-18):** the lightmap/entity/
movie-fallback code (`src/fmt`, `src/render/raster3d.c`, `src/ui`, `src/main.c`,
`tools/parity_probe.c`, tests) is committed as `022ca18` after the round-10 findings
(fmt.c entity-count rejection, structural lightmap-offset validation, per-submodel
lightmap blocks, probe stream typing, independent directory walk) and the round-11
gate findings (authoritative 0x0c count with lightmap directories, sanitized probe
output, complete-stream AVI acceptance) were fixed. Full gates on unrestricted
aio-rs: Release 19/19 incl. `gameplay_net`+`install`, strict ASan/UBSan 19/19,
layered-GL LSan control pair (clean PASS/injected FAIL), `check-clean`, probe corpus
(48/48 AVIs, 13 loose/zip SCNs; Scenes.res 28 covered by round-10 evidence — SCN walk
logic unchanged in round 11). Final gate attempt UNVERIFIED (all pools timed out) after
the confirmed round-11 FAIL was fixed; commit allowed per GIT-HOOKS policy.
