# Spawning, Entrypoints & Special Units (PAR-H3 / PAR-D10 / PAR-G10)

Clean-room specification of entrypoints, scenario/standard contact spawning, character localization, special unit traits, and mission-local armor overlays in *SWAT 3: Close Quarters Battle (Tactical GOTY 2.1.0.0)*.

## 1. Entrypoints & Player / Element Placement

### 1.1 Entrypoint Catalog Metadata
Each mission supports up to `SWAT3_MAX_ENTRYPOINTS` (`8`) entry ports resolved from three sources during catalog load:
- `SWATDATA/Data/Global/maps.dat`:
  - `MapLoadData` rows specify `(map_name, port, training, slide_bmp, estab_bmp, ...)` with entry `0` supplying map-level fallback metadata.
  - `Maps` rows bind mission titles and establishment bitmaps.
- `SWATDATA/Data/Global/MenuStrings.dat`:
  - Entry labels look up `<Map><port>` and short labels look up `<Map><port>Short`.
- Per-mission `missioninfo.dat` (`Info` + `Entrypoints` blocks):
  - Supplies per-port `port`, `training`, `label`, `short_label`, `estab_bmp`, `estab_txt`, stealth/dynamic music stems, and `first_slide` bitmap.

Observed multi-entry standard missions in the 28-map GOTY corpus include:
- 3 entrypoints: `MissionE`, `MissionW` (ports `0, 1, 2`).
- 4 entrypoints: `MissionJ`, `MissionT` (ports `0, 1, 2, 3`).

### 1.2 Standard `swt_start` Placement (`.scn`)
When loading a standard mission at `entry_idx`:
1. `entry_idx` maps to the `entrypoints[entry_idx % nentrypoints].port` entry port (default `0`).
2. `swt_start` entities match `EntryPort == want_port` first, mapping FGD `Position` to simulation slots:
   - `Position == 0`: Element Lead (player).
   - `Position == 8..11`: Element officers (`Red 1`, `Red 2`, `Blue 1`, `Blue 2`).
   - `Position == 12..16`: Multiplayer / terrorist start slots stored in `sim->terr_starts[pos - 12]`.
3. Any SWAT slot `0..4` missing from `want_port` falls back to `EntryPort == 0` for the same `Position`. Remaining officer slots without explicit entities form up behind the Element Lead at valid SCN floor heights (`find_floor_y`).

---

## 2. Standard Contact Spawning (`char_start`)

### 2.1 Group Randomization & Clean Empty Training Maps
- On standard SCN loads, `char_start` entities are grouped case-insensitively by `TargetName` (falling back to `Character`, or treated as a singleton when both are absent).
- For each unique group, a seeded per-run PRNG (SplitMix32 with golden-ratio increment and full 32-bit avalanche mix initialized from `configured_spawn_seed` or `spawn_seed`, default `0x51a70003u`) selects **exactly one** candidate entity uniformly (`next_spawn_rng % grp_cnt[g]`).
- Same `(map, entry, seed)` produces bit-identical spawns and replay hashes; distinct seeds sample across alternate positions per `TargetName` group.
- Missions with zero `char_start` entities (notably `MissionW`, with 16 `swt_start` entities across 3 entryports) spawn **only** the 4 SWAT Element officers (`nnpcs == 4`); no synthetic SA-cell contacts are injected.
- Peak unique `TargetName` count across the 28-map GOTY corpus is `58` groups (`MissionY`), yielding `4 + 58 = 62 <= SWAT3_MAX_NPCS (64)` total actors.

### 2.2 FGD Entity Keys on `char_start`
- `Type`:
  - `2`: `SWAT3_ROLE_CIVILIAN` (non-combatant bystander, unarmed, RoE-protected, included in civilian totals/rescues).
  - `3`: `SWAT3_ROLE_SUSPECT` (armed suspect unless `Friendly != 0`).
  - `4` (or legacy `1`): `SWAT3_ROLE_HOSTAGE` (non-combatant hostage).
- `Weapon` / `Weapon2`: numeric FGD indices `0..16` (`0`=none, `1`=m4, `2`=mp5, `3`=1911, `4`=benelli, `5`=Glock_hip, `6`=Glock_shld, `7`=Glock_ankle, `8`=AK47, `9`=UZI, `10`=AR15, `11`=CZ75, `12`=Scorpion, `13`=AUG, `14`=1187, `15`=Makarov, `16`=WIN70) or weapon string keys (`swat3_weapon_find` also resolves `winchester70`, `steyr_aug`, `1187_shotgun`).
- `AmmoPercent` / `AmmoPercent2`: scales magazine + reserve round counts for primary and secondary weapons. When primary ammo reaches `0`, combat AI switches to `secondary_wpn`; surrendering/incapacitating an armed contact drops loaded weapons with `ammo > 0` as evidence (`SWAT3_MAX_DROPS = 64`).
- `Health`: clamped to `[1, 2000]` (`default 100`, accommodating `Health=1000` on `AGENT_SMITH` in `AbandonedGOTY.scn`).
- `Friendly`: non-zero marks friendly armed security (see §4.2).
- `ImmuneToCSGas`: non-zero (alongside skin `gas_resistant != 0`) grants immunity to CS gas stun/coughing ticks.
- `StartingMode`: stored (`0..6`), with `2` initializing `SWAT3_NPC_PATROL`.
- `spawnflags & 128`: renders the contact visually holstered while in `SWAT3_NPC_IDLE`.

---

## 3. Scenario Loading (`.sse`) & BSP Leaf Cell Mapping

### 3.1 BSP Leaf `cell_id` & Floor Lookup (`swat3_sa_floor_cell_at`)
- During SCN load (`src/fmt/fmt.c`), world BSP tree traversal stamps each polygon's `cell_id` from leaf `cell_idx` (`SWAT3_BSP_NO_INDEX` ignored).
- `swat3_sa_build_from_scn` records each SCN `cell` entity's integer `cell_index` (supporting up to `SWAT3_SA_MAX_CELLS = 96`, `SWAT3_SA_MAX_PORTALS = 192`, accommodating up to 65 cells in `missionr.scn`) and refines cell AABBs against matching `cell_id` polygons.
- `swat3_sa_floor_cell_at` resolves the highest floor polygon below/near `(x, y_ref, z)` whose `cell_id` maps to an SA cell index (with AABB fallback when unindexed).

### 3.2 `.sse` Execution Flow (`swat3_sim_load_scenario`)
1. Parses `.sse` (`Mission_Info`, `SWAT_Start`, `Terr_Start`, `Characters`), extracting the target `.scn` map from `Mission_Info` (`MapName`).
2. `SWAT_Start`: selects row `(entry_idx % nrows)`, collects named SA cells, places Lead/Element from `swt_start` inside those cells, and falls back to `waypointnode`, `char_start`, or cell centers when an entry cell contains no `swt_start` (observed in `"Civil Unrest.sse"` `pool` and the `MissionC` `.sse` scenario `storage` cell).
3. `Terr_Start`: records up to 5 named cell floor centers in `sim->terr_starts`.
4. `Characters`: resolves each row's target cell list (columns `>= 18`), gathers `waypointnode`/`char_start` points inside those cells via `swat3_sa_floor_cell_at` (with spacing check `28"`, relaxed pass, and cell-center fallback), uniformly picks one candidate per RNG draw, and initializes role (`Rescue`->Hostage, `Arrest`/`Neutralize`->Suspect, else Civilian), bracket-stripped display name, primary/secondary weapons + ammo %, health, friendly flag, and gas immunity.

---

## 4. Special Units & Corpus Audit (`PAR-G10`)

Audited all 28 missions in the retail GOTY archive set for dedicated sniper or special-unit mechanics:

### 4.1 Snipers / Long-Range Optics (`Weapon=16`, `WIN70`)
- GOTY defines **no separate character type** for snipers. Instead, sniper units are standard `Type=3` (`SWAT3_ROLE_SUSPECT`) entities assigned `Weapon=16` (`WIN70` NPC rifle, `selectable=0`), such as `TEDDY_P` in `MissionJ.scn` (whose alternate spawn candidates carry either `AK47` or `WIN70`).
- Weapons with `zoom >= 2.0f` or matching `"win70"` extend AI target acquisition range from indoor SA-light limits out to `3000.0f` with direct geometry/door LOS (`ai_door_los`).

### 4.2 Friendly Armed Security (`Type=3, Friendly=1`)
- Present across `MissionN`, `MissionL`, `MissionY`, `MissionP`, and `MissionX` (`Friendly=1` with `hostile <= 1`).
- **Scoring & Threat Tracking:** Excluded from `suspects_total`, active-threat completion gating, and Aim Assist lock-on hints.
- **SWAT AI:** Element officers never target or fire on `friendly != 0` suspects.
- **Friendly AI:** Friendly security never fires on SWAT; instead scans for active, non-surrendering hostile suspects within `1100.0f` in clear unblocked LOS and engages with `swat3_npc_active_weapon`.
- **RoE & Compliance:** Shouting (`SWAT3_SA_SHOUT`) makes friendly guards immediately comply (`SWAT3_NPC_SURRENDERING`) and drop weapons; SWAT shooting a friendly guard with deadly force charges `roe_penalties += 25`; if a hostile terrorist kills a friendly guard, the mission does **not** auto-fail (unlike killing non-combatant hostages/civilians).

### 4.3 Mission-Local Armor Overlays & String Table Resolution
- **`$CHAR_NAME_*` Lookup:** `roster.c` preserves the raw `$CHAR_NAME_*` key (stripped of leading `'$'`) in `name_key` for canonical replay/mission signatures (`compute_signature`, `compute_mission_signature`) while resolving localized `display_name` values via global `strings.dat`/`modstrings.dat` and mission-local `data/strings.dat`.
- **`data/*_armor.dat` Overlays (`AbandonedGOTY.zip`):** `AbandonedGOTY` sets `Health=1000` on `AGENT_SMITH`'s `char_start` entity in `abandonedgoty.scn` alongside `hostile=40` (`H=40`) and `armor=AGT` in `data/missioncharacters.dat`, paired with mission-local `data/agt_armor.dat` (`99%` protection across all 21 anatomical zones).
- `load_mission_internal` rewinds mission armors (`swat3_ballistics_rewind_mission` back to `base_narmors`) before loading mission-local `data/<cls>_armor.dat` overlays (`swat3_ballistics_load_mission_armor`), ensuring deterministic replay, snapshot sanitization preservation, and zero spillover into subsequent missions.

---

## 5. Runtime Controls (`CLI`, `UI`, `Net/Replay`)
- CLI (`swat3port`): `--entry <idx>`, `--scenario <name_or_vpath>`, `--seed <u32>` (propagated through `--replay`).
- Shell UI (`MISSION_SELECT` / `ARMORY` when VFS-backed): cycles entrypoint (`ENTRY k/n`) and standard vs `.sse` scenario (`MODE: STANDARD` / `SSE: <name>`), advancing launch seed on debrief restart.
- Snapshots & Lockstep Replays (`SWAT3_NET_MAX_SNAP = 96 KiB`, `SWAT3_MAX_NPCS = 64`): serialize and hash `selected_entry`, `spawn_seed`, `scenario_path`, `role`, `friendly`, weapon/ammo slots, and mission-specific `armor_id`.
