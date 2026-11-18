# swat3-port — Master Plan (bootstrap draft, 2026-11-17)

Clean-room native engine for **SWAT 3: Close Quarters Battle** — owner's copy: GOG
**"Tactical Game of the Year Edition"** (2001; Elite Edition content). Family sibling of
`isleforge` (Anno 1503) and `realmrun` (Warlords III). Planning pass: GLM, off-peak
(astra planning was cancelled in-session; this document follows the same structure).

Facts marked **OPEN-nnn** must be verified against the owner's copy or reliable sources
before they are relied upon. Unknown beats invented.

---

## 0. Binding owner requirements (2026-11-17)

| # | Requirement |
|---|---|
| R-1 | **Full feature parity** with the owner's GOG copy (Elite Edition content). No element/capability of the original may be missing. The feature inventory (§1.4) is the parity source of truth and hard gate at L5. |
| R-2 | **Only additions allowed:** (a) controller support, (b) aim assist — toggleable on/off in settings, input-mapping layer only, (c) touch input for **menus only** (no touch gameplay). Anything else: explicit owner approval first (D-006). |
| R-3 | **Multiplayer = pure self-hosted** (Elite modes preserved): in-process listen server, join by **IP:port**, LAN discovery. No master server, no accounts, no matchmaking, no online services of ours (D-005). Over the internet, host port-forwarding or a user-run VPN (WireGuard/Tailscale) is the user's concern, outside the engine. |
| R-4 | **Spatial Awareness preserved** — the signature sound-propagation + AI-perception + procedural-audio system gets a dedicated workstream (§5) with behavioral parity probes. |
| R-5 | **Minimum hardware target: Khadas VIM1S** (§7 budgets are acceptance criteria). Resource-saving is a hard requirement. |
| R-6 | Platforms exactly like the family: **Linux x86_64, Linux ARM64, macOS**; handheld first-class (MSI Claw reference configs, controller, menus-touch). |

---

## 1. Game & source inventory

### 1.1 Editions / release timeline (verified)

- **SWAT 3: Close Quarters Battle** — Sierra Northwest, released Nov 1999,
  **single-player only**.
- **Tactical Game of the Year Edition** — 2000/2001 (GOG sells this title; the GOG build
  ships the Elite-patched codebase — **OPEN-001**: confirm exact engine version/build in
  the GOG installer).
- **Elite Edition** — 2001: added **multiplayer** (all mission maps, co-op and
  adversarial modes, player cap unconfirmed — draft said 5, 10-man data point
  OPEN-005 — LAN/Internet incl. join-by-IP), new missions and
  refinements.

### 1.2 Engine facts (to confirm)

- Custom internal 3D engine of the Direct3D 6/7 era; low-poly characters/levels sized
  for P200-class hardware. Whether the original shipped a software rendering mode is
  **OPEN-002** (check exe + GOG readme; several 1999 Sierra titles did).
- Famous **Spatial Awareness** system: sound events (gunshots, footsteps, doors, radio)
  propagate through level geometry with material/room-dependent occlusion and echo; NPCs
  perceive sight (with light levels) and sound; audio is mixed procedurally from the
  environment. Internal model parameters unknown → RE probes (§5).
- Cutscene codec and container: **OPEN-003** (era-typical candidates: Smacker/BINK/AVI —
  decide from actual files; realmrun precedent: optional runtime FFmpeg via dlopen).
- Data layout: **OPEN-004** — archive/container formats, level, model, animation, audio,
  texture, AI/script data formats all to be identified from the GOG copy (§3).

### 1.3 Community RE landscape (survey task FMT-0)

Survey done (FMT-0, 2026-11-17) — results and sources in
`docs/formats/research-notes.md`. **Correction:** SEF (SWAT: Elite Force) is a
**SWAT 4: TSS mod** inspired by SWAT 3, *not* part of the SWAT 3 ecosystem. SWAT 3's
own ecosystem (swat3lastresort.org, swat3reunited.com, GameBanana/ModDB; historical
10-david.com), the community tool inventory (SCN/GSM/CMP/cellgroups/…), multiplayer
observations and prior-art findings are documented there. Rules: read/digest
publications for facts; **never copy their code or data into this repo**; note licences.

### 1.4 Feature inventory (parity source of truth)

Current owner-data audit: [2026-11-18 inventory and gap queue](../formats/parity-20261118.md).
It expands this bootstrap table with all 28 compiled scenes, entity classes,
media codecs, command/options tables and verified ten-player/adversarial modes.
Its unresolved rows are required parity work; the historical rows below must
not be interpreted as the complete feature surface or as acceptance evidence.

To be completed in L1 **from the owner's copy** (menus walked, manual + install tree
extracted) — template below, every row gets `RE phase` + `status`. Initial rows from
verified public facts; uncertain cells stay OPEN until checked in-game:

| Area | Feature (Elite/GOTY baseline) | Phase | Status |
|---|---|---|---|
| Modes | Single-element mission play (select mission/scenario) | L2/L3 | planned |
| Modes | Element-lead **career mode** (progression, ratings) | L3 | planned |
| Modes | **Elite multiplayer**: co-op + adversarial (deathmatch/team/team-co-op; exact mode list **OPEN-005**; player cap unconfirmed — plan draft said 5, but the official 2.0 missions update mentions 10-man play/career, see `docs/formats/research-notes.md` §5), self-hosted | L5 | planned |
| Missions | Original + Elite mission set with briefings (count/variants **OPEN-006**) | L2 (first), L3 (all) | planned |
| Player | First-person movement, lean, speed control, weapon fire/reload/switch | L2 | planned |
| Element | AI officer element (2 officers + player lead; callsigns, formations) | L3 | planned |
| Element | Contextual command interface (open/breach, clear, cover, restrict/disperse, cuff, etc. — full command tree to extract in-game) | L3 | planned |
| Suspects/Civs | Morale/compliance AI: surrender, hostage compliance, panic, fights/surrender decisions | L3 | planned |
| Arrest | Handcuff/report-down mechanics, secure evidence/hostages | L3 | planned |
| Scoring | Mission report & scoring (per-officer, per-suspect, rules-of-engagement) | L3 | planned |
| Weapons | Period loadout (subguns/carbines/pistols/shotgun; LTL options — exact list **OPEN-007**), kit/loadout selection per mission | L2/L3 | planned |
| Audio | Procedural/positional audio incl. **Spatial Awareness** propagation + radio chatter | L3/L4 | planned |
| Video | Mission briefing/intro cutscenes (codec OPEN-003), skippable | L4 | planned |
| UI | Menus, HUD (element status, ammo, objectives), settings/options screens, difficulty levels | L2 (HUD) / L3 (menus) | planned |
| MP | Self-hosted listen server + join by IP:port + LAN discovery; deterministic sim base | L5 | planned |
| Input | Mouse + keyboard (as original) | L2 | planned |
| Input | **Controller support + aim assist (settings toggle)** — new, D-003/D-004 | L2 (mapping), L3 (assist polish) | planned (addition) |
| Input | Touch for **menus only** (D-004) | L3 | planned (addition) |

Gate rule: **L5 = every inventory row shipped.** New rows discovered during RE get added
here with OPEN id first, then planned.

---

## 2. Clean-room RE methodology & legal discipline

- **Notes-only workflow:** Ghidra/radare2/x86dbg on the owner's copy are used to
  *understand* formats and behavior; conclusions are written as prose + structs +
  protocol descriptions into `docs/formats/*.md`. **No decompiled code, pseudocode dumps,
  or binary snippets are committed.** Named-function maps stay in private working notes,
  not the repo.
- **Black-box first, disassembly second:** probe observable behavior (menus, gameplay,
  network captures on loopback, file dumps) before opening the disassembler; most format
  facts for 1999 engines fall out of file structure + controlled perturbation tests
  (flip bytes, observe).
- **Probes over decomp for behavior:** for AI/spatial-audio behavior prefer scripted
  observation probes (§5.4) producing measurable numbers (alert distances, propagation
  tiers) over line-by-line code study.
- **Threat model (accidental copying):** (1) only the RE-notes owner reads disassembly;
  (2) implementers work from docs, not binaries; (3) all committed code written fresh in
  this repo; (4) golden fixtures are *derived data* (dumps of our documented structs from
  the owner's copy) used only in tests, never shipped; (5) `LEGAL.md` disclaimer pattern
  like the family repos.
- **Manifests (isleforge pattern):** `manifests/<edition>.sha256` for the GOG installer
  and `manifests/<edition>-installed.sha256` (required/optional/user-profile classes)
  for the installed tree. Installer (first-class deliverable, C11, no Python) verifies
  → extracts into `$XDG_DATA_HOME/swat3port/gamedata` (reflink/copy, never in place) →
  writes settings.

---

## 3. Format & asset RE strategy (FMT-*)

RE order (cheapest-to-highest-value first, dumpers in `tools/`, golden fixtures in
`tests/fixtures/` from the owner's copy only):

1. **FMT-1 Installer/archive layer:** GOG installer unpack (innoextract), then identify
   the game's own archive/container/pack formats; VFS reader (mmap-first, family style).
2. **FMT-2 Text/config/script data:** mission definitions, weapon/kit tables, AI
   parameters, strings/localization. Highest value for parity; usually plain or lightly
   encoded — dump with typed readers, document struct-by-struct.
3. **FMT-3 Textures & materials:** palette/encoded bitmap formats, mipmaps, transparency
   conventions.
4. **FMT-4 Geometry & levels:** world geometry, room/portal graph (critical input for
   SA — the spatial data the original ships per level), collision volumes, spawns,
   lights, doors, trigger/script volumes.
5. **FMT-5 Models & animation:** character models, skeleton/skinned or baked animation
   (**OPEN-008**), weapon models, first-person hands.
6. **FMT-6 Audio:** sample formats + the SA-relevant metadata (room materials,
   attenuation profiles, radio set). Codec **OPEN-009** (WAV-family likely; verify).
7. **FMT-7 Video:** cutscene container/codec (OPEN-003) → FFmpeg-dlopen runtime path
   (realmrun precedent, optional at runtime, never bundled).

Every format doc ends with: layout table, endianness, invariants, open questions,
dumper usage, and which inventory rows depend on it.

---

## 4. Engine architecture

```
swat3port-install   (installer: detect/verify/extract/settings — first-class)
swat3port           (engine)
  ├─ core/      fixed-tick deterministic sim loop, settings ini, logging, math
  ├─ vfs/       read-only case-insensitive VFS over gamedata (mmap big, heap small)
  ├─ fmt/       format readers per docs/formats/*.md
  ├─ render/    3D renderer: GLES2/3 first-class (Panfrost/Mali) + software rasterizer
  │             fallback with the same scene API; internal res 640x480/800x600-class,
  │             output scaling fit/integer/nearest/linear (family settings model)
  ├─ sim/       player, element, suspects/civilians, weapons/ballistics, doors/world,
  │             scripted mission events; fixed tick, replay-friendly
  ├─ ai/        element command stack, perception (sight/sound/radio), morale/compliance
  ├─ sa/        Spatial Awareness: room/portal sound propagation, perception channels,
  │             procedural audio mixer (SDL2 audio, voice budget)
  ├─ ui/        menus (mouse/controller/touch-nav), HUD, mission report screens
  ├─ input/     mouse+keyboard, SDL GameController mapping, aim assist (mapping layer
  │             only), menus-only touch; settings: assist on/off, per-axis sensitivity,
  │             deadzones
  ├─ net/       self-hosted MP: in-process listen server, IP:port join, LAN discovery,
  │             deterministic lockstep (§6)
  └─ platform/  SDL2 (not SDL3), paths, KMSDRM-capable, mac/linux differences
```

- **C11 only**, CMake + Ninja, SDL2, optional runtime-only FFmpeg (dlopen) for video.
- **Renderer:** 1999-era scene complexity is trivial for Mali-G31; budget numbers in §7.
  The software rasterizer is first-class (family rule, headless/CI/debug use and worst-
  case fallback), sharing the scene graph; not the default on GPU-equipped targets.
- **World streaming:** 1999 missions fit in memory as raw geometry; decode-on-demand +
  LRU caps for textures/animations (isleforge figuren-cache precedent). RSS guardrails
  from day one, no full-file loads.
- **Determinism:** fixed tick (rate **OPEN-010** — derive from original timing), all sim
  RNG seeded & logged, no wall-clock in sim, float policy documented (fixed-step
  accumulation; same binary replay). MP rides on this (§6).

## 4.1 Input & aim assist (binding R-2/D-003/D-004)

- Mouse + keyboard: original-faithful (mouselook + key actions; exact original bindings
  extracted in L1 from the copy's config/defaults, **OPEN-011**).
- Controller: full gameplay mapping (dual-stick: left move, right aim/look; triggers
  fire/aim-step; face buttons reload/swap/order-wheel; d-pad element commands; bumper
  lean). All actions reachable; mapping table data-driven, remappable like the family.
- **Aim assist lives ONLY in the input mapping layer:** converts stick motion → view
  deltas. Forms: (1) per-axis sensitivity curve, (2) target slow-down within a small
  screen-space radius of the crosshair, (3) soft magnetism (fractional pull) — never
  moves the bullet origin, never modifies spread/recoil/hit tests. Settings:
  `aim_assist=on|off` (**toggleable**, default on when a controller is the active device;
  `auto` alias), `aim_assist_strength` reserved for later (D-003), per-axis sensitivity,
  deadzones.
- **Acceptance tests:** assist OFF ⇒ view/hit outcomes bit-identical to the mouse path
  for equivalent input deltas; assist ON ⇒ a hit is always reachable with assist OFF at
  the same final crosshair pose (i.e. assist changes comfort, never outcomes). Tests run
  in the sim test harness with scripted input logs.
- Touch: **menus only** — tap = click, drag = scroll/navigate; no gameplay touch
  handlers exist at all (D-004).

---

## 5. Spatial Awareness workstream (SA-*) — signature feature

The reason SWAT 3 felt alive: enemies/officers/civilians *hear* the battle through the
building, and you *hear* it muffled and echoed through walls. Hard requirement R-4.

### 5.1 What to reverse-engineer

1. **Spatial data per level** (from FMT-4): room/portal graph (cells, portals/doors,
   windows), per-room material classes (absorption/reverb profiles), outdoor handling.
2. **Propagation model:** event → audible-region computation; attenuation by distance +
   portals crossed; occlusion tiers (direct / muffled-through-wall / through-open-door);
   echo/reverb treatment per room material (procedural mixing, not canned samples).
3. **AI perception channels:** sight (LOS + light levels + view cones), hearing
   (attenuation tiers + thresholds per sound class: gunshot, footsteps, door, voice,
   radio), radio (element chatter = instant, squad-scope). Reaction behaviors: alert,
   search-last-heard, take-cover, respond-to-command.

### 5.2 RE method (probes over decomp)

- Extract the spatial data with FMT-4 tools (portals/materials per level) — the data
  half of the model comes from files, not code.
- Behavioral probes on the original (scripted runs recorded with the owner's copy on a
  Windows VM or via hand-executed test plans): e.g. gunshot in room A with door to
  room B open vs closed vs wall-only — measure AI alert latency/distance in each case;
  footstep audibility at increasing distances/materials; sight acquisition in dark vs
  lit corners. Record numbers → acceptance envelopes.
- Where exact internal constants are unextractable, fit parameters to the measured
  envelopes and document deviation (**the probe pass criteria, not raw constants, define
  parity**).

### 5.3 Reimplementation design

- `sa/propagation.c`: level cell/portal graph at load; sound events are queued objects
  (class, emitter, power); per-tick BFS over portals with per-material tier attenuation
  producing a bounded "audible set" per event (A35-friendly: budgets in §7 — events are
  sparse; cap expanded cells/event).
- `sa/perception.c`: NPC hearing = audible-set membership vs thresholds → stimulus;
  sight = raycast + light-level lookup; radio = direct stimulus. Stimuli feed the same
  AI blackboard as commands/visuals (§ AI workstream).
- `sa/mixer.c`: SDL2 audio callback, fixed voice budget (default 16 voices, reduce to 8
  in low-RAM mode); per-voice: distance gain, stereo pan (cheap dot-product), material
  low-pass for occluded tiers, generated small-buffer reverb per room class (no IR
  loading); player radio/HUD voice always prioritized.

### 5.4 Acceptance probes (docs/plan/SA-PROBES.md holds the full matrix)

| Probe | Expected parity |
|---|---|
| Gunshot room A, door A–B open | NPC in B alerts ≈ like direct LOS case (original-measured envelope) |
| Gunshot room A, door closed, thin wall | NPC in B alerts later/never per original tier; audio muffled tier |
| Footsteps at distance/material matrix | audible-set matches original envelope within tolerance |
| Dark corner vs lit corner sight test | acquisition ranges match original envelope |
| Player hears own element radio through walls | radio unaffected by occlusion (original behavior) |

---

## 6. Self-hosted multiplayer (L5, binding R-3/D-005)

- Elite modes preserved: co-op (mission play together) and adversarial set
  (exact roster OPEN-005; player cap unconfirmed — plan draft said 5, official 2.0
  missions update mentions 10-man play/career, see `docs/formats/research-notes.md` §5).
- **Architecture: deterministic lockstep** over the fixed-tick sim (recommended: small
  player count, deterministic base from day one, LAN-first; input-delay 1–2 ticks).
  Transport: plain TCP (SDL_net or tiny own socket layer — decide D-0NN, no heavy deps);
  host = in-process listen server; join by `IP:port` entered in UI; LAN discovery via
  UDP broadcast (only where the original had server browsing — verify OPEN-012).
  No master server, no accounts, no matchmaking, no relays of ours.
- Integrity: per-tick input hash exchange to desync-check early; savegame/level
  handshake before start; disconnect = graceful host migration NOT in scope (original
  didn't have it — parity rules).
- Internet use: works over port-forwarding or user-run VPN; document it, don't build it.

---

## 7. VIM1S budgets (initial targets — verify at L2, gate at L4/L5)

Reference device: Khadas VIM1S (Amlogic S905Y4, 4× Cortex-A35 ~2 GHz, Mali-G31 MP2,
GLES 2/3 via Panfrost, 2 GB RAM, KMSDRM-capable). A 3D FPS needs more than the family's
2D ports — numbers set conservatively, measured at L2 proxy, confirmed on device:

| Budget | Target (initial) |
|---|---|
| RSS steady / peak, 800x450-class internal, gameplay | ≤ 192 MB / ≤ 384 MB |
| CPU gameplay (30 fps) | ≤ 60 % of one A35 core (sim+ai+sa), total ≤ 1.5 cores |
| SA propagation cost | ≤ 1.5 ms/tick average (bounded audible sets) |
| Renderer | ≤ 200 draw calls, ≤ 150 k tris/frame (1999-era scenes ≪ this); GPU frame ≤ 8 ms |
| Software rasterizer (fallback, 640x480) | ≤ 33 ms/frame on 2 A35 cores (functional parity target, not perf target) |
| Binaries (stripped, engine) | ≤ 12 MB, SDL2 dynamic |
| Startup → main menu / mission load | ≤ 5 s / ≤ 5 s |
| Install footprint beyond game data | ≤ 300 MB |
| Idle (menu) | ≈ 0 % CPU when nothing to draw, present only on change |

Measurement plan: cgroup-limited ARM64 proxy (family precedent) from L2; real VIM1S
runs at L4 gate; budgets are regression gates afterwards (`perf-check` target).

---

## 8. Roadmap L0..L6 (gates = acceptance criteria)

- **L0 — Bootstrap:** repo, build (CMake/Ninja, C11), test harness, platform layer
  (SDL2 window, fixed-tick loop, logging, settings ini), renderer skeleton (GLES2 +
  software stub behind one scene API), input skeleton (mouse/kb/controller tables +
  aim-assist settings plumbing), perf instrumentation. **Gate:** test-pattern scene
  renders via both paths on x86_64; budgets instrumented; `check-clean` green.
- **L1 — Source & formats:** owner GOG copy obtained (**blocked on owner** — offline
  installer or installed folder), manifests built, archive/container RE (FMT-1),
  text/config RE (FMT-2), community survey (FMT-0), complete feature inventory §1.4
  from the actual menus/manual. **Gate:** all required formats documented + dumper +
  fixtures; inventory complete with phases assigned.
- **L2 — First real mission:** load one original mission fully (geometry, textures,
  spawns via FMT-3/4/5), player movement/collision/lean, weapon basics + first-person
  hands, HUD basics, budgets measured on ARM64 proxy. **Gate:** walkable original
  mission solo, mouse-driven, 30+ fps on proxy at budget.
- **L3 — Full single-player gameplay:** element AI + full command tree, suspect/
  civilian morale/compliance/surrender, arrests/scoring/report, mission scripting,
  all-mission load, menus/career flow, difficulty levels, audio + SA v1 (propagation +
  perception + mixer), aim-assist acceptance tests, menus-touch. **Gate:** original SP
  campaign playable start-to-finish; SA probes pass; all SP inventory rows done.
- **L4 — SA parity + video + device budgets:** SA tuning vs measured envelopes
  (full probe matrix), cutscenes/video (FMT-7, skippable), software-rasterizer parity
  pass, VIM1S on-device budget confirmation, handheld configs (Claw). **Gate:** budgets
  green on VIM1S; SA probe matrix green; videos play.
- **L5 — Self-hosted multiplayer:** net/ (listen server, IP:port join, LAN discovery),
  lockstep on fixed-tick sim, co-op + adversarial modes, MP parity rows. **Gate:**
  loopback + LAN co-op lockstep holds ≥ 30 min without desync (5 clients; raised to
  10 at L6 per PAR-M5). *(Re-grade 2026-11-18, PAR-S1: L1–L5 shipped a **vertical
  slice** — original data loads, but hardcoded substitutes and unmeasured behaviour
  remain; not feature parity.)*
- **L6 — Parity completion** (added 2026-11-18, PAR-S): close every PAR item in
  [PARITY-GAPS-AGY-20261118.md](PARITY-GAPS-AGY-20261118.md) — original reference
  harness + measured SA envelopes (PAR-R1/R2), data-driven weapons/items/characters/
  missions/shell/audio (PAR-H*, PAR-D*), full command tree & AI behaviours (PAR-G*),
  10-player Elite MP (PAR-M*), full-content VIM1S/Claw budgets (PAR-V*), owner scope
  decisions D-006. **Gate: FEATURE PARITY COMPLETE — all PAR items closed with
  evidence (data source + implementation + regression test + parity evidence); zero
  open PAR rows; every §1.4 row shipped.**

## 9. Risks & open questions (top 10)

| # | Risk | Mitigation |
|---|---|---|
| 1 | No source available; RE cost underestimated | probes-first method, formats before behavior, community survey (FMT-0) reuses documented knowledge legally |
| 2 | Owner copy not yet available (blocks L1+) | L0 is asset-free; GOG download queued as owner task |
| 3 | Spatial-audio constants not extractable | parity defined by measured behavioral envelopes, not constants (§5.2) |
| 4 | MP protocol/behavior unknown | self-hosted lockstep does not need original protocol; parity = modes/features, not wire format |
| 5 | Panfrost/Mali quirks on VIM1S | GLES2-only path, software fallback first-class, on-device gate at L4 |
| 6 | Scope creep (featuring beyond original) | R-2 allowlist + D-006 approval rule; inventory is the scope |
| 7 | Legal accidental code copying | notes-only workflow, §2 threat model, review gate |
| 8 | Watchdog slices too big | every checklist item is a ≤1-session server-doable slice; plan doc is the reference |
| 9 | Determinism regressions breaking L5 MP | determinism CI test from L0 (same-input ⇒ same-hash replay) |
| 10 | Key-person/bus-factor | HANDOVER.md kept current after every slice (family rule) |

Open questions to resolve with the owner's copy in L1: OPEN-001..OPEN-012 as tagged
above — formally resolved 2026-11-18 (PAR-S5), see §9.1.

### 9.1 OPEN-001..012 resolution table (2026-11-18, PAR-S5)

Resolved from the owner's installed copy + the Astra completeness audit
(`docs/formats/parity-20261118.md`); residuals became PAR items.

| ID | Question | Resolution / evidence | Residual work |
|---|---|---|---|
| OPEN-001 | Exact engine version/build in the GOG installer | Installer `2.0.0.32`, installed tree reports `Version 2.1.0.0` — documented discrepancy; runtime baseline is the installed tree | none (recorded) |
| OPEN-002 | Did the original ship a software rendering mode? | **Unresolved** — not covered by the data audit; needs original observation | PAR-R1 |
| OPEN-003 | Cutscene codec/container | **Resolved:** AVI; all 24 files Indeo 5 (IV50); 18 carry audio (17× PCM16, `sierra` IMA ADPCM), 22.05 kHz; 240x180 / 96x128 / 640x480 | PAR-D19 decoder + wiring |
| OPEN-004 | Data layout (archive/container formats) | **Resolved:** `Swatdata.res`/`Scenes.res`/`Sound.res` + `Missions/*.zip` + loose DAT/CON families; complete inventory in parity-20261118.md | PAR-R5 (readers for unread families) |
| OPEN-005 | MP mode list + player cap | **Resolved:** ReadMe confirms 10 players, co-op, deathmatch, team deathmatch, last-man-standing, AI opponents, custom missions/careers | PAR-M1..M5 |
| OPEN-006 | Mission count/variants | **Resolved:** 28 missions (28 SCN/SSE, all load and rasterize) | PAR-R4 per-feature rows |
| OPEN-007 | Weapon list | **Resolved as data:** guns.dat = 46 entries, ammodefs.dat = 11, Items.dat = 43 | PAR-D1/D2/D3 |
| OPEN-008 | Character model/animation format | **Largely resolved:** GSM/GSA documented (community authority + own clean-room decoding), 855 GSA / 469 GSM; 2 low-detail GSM load failures remain | PAR-H9 / PAR-D24 |
| OPEN-009 | Audio codec | **Resolved:** CMP + WAV; readers, bounded streaming, loop/crossfade shipped | PAR-D20 behaviour rules |
| OPEN-010 | Sim tick rate | **Unresolved:** 30 Hz remains a documented provisional constant (`SWAT3_TICK_RATE_HZ`) | PAR-R1 (derive from original) |
| OPEN-011 | Original key bindings/defaults | **Source identified:** `Keymap_{misc,move,weapons}.con` + `Swat.cfg` keys | PAR-D17/D18 |
| OPEN-012 | Original LAN server browsing | DirectPlay indicia (`research-notes.md`); own UDP beacon (:27963) is the D-005-compliant self-hosted replacement | verify browsing UX via PAR-R1 |
