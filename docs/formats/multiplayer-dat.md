# Multiplayer Data Tables, Game Modes, and Protocol (`PAR-M1..M5`)

SWAT 3 GOTY multiplayer loads three data tables into `sim->mp_cat` (`src/sim/mp.{h,c}`) and replicates authoritative match state across up to 10 peers over wire protocol v10 (`src/net/net.{h,c}`).

## 1. Character Classes (`SWATDATA/Data/Global/mpmodels.dat`)

`mpmodels.dat` contains two blocks parsed by `SWAT3_MP_MODELS`:

| Block | Fields | Purpose |
|---|---|---|
| `MPModels` | `id, goodguy (1/0), display_key` | 10 retail multiplayer models (`swt_swt3`, `swt_lgt`, `swt_mid`, `swt_hvy`, `swt_beef`, `swt_tr1..swt_tr5`) |
| `MPModelArmor` | `id, armor_class, speed_mult` | Binds each model to a 21-zone `*_armor.dat` class and movement multiplier (`0.89..1.18`) |

- `swat3_mp_apply_slot_model` resolves `armor_class` via `swat3_ballistics_find_armor` (`inj.armor_id`) and visual skin via `swat3_roster_find_skin` (`skin_idx`).
- `swat3_mp_slot_speed_mult` scales slot 0 movement in `swat3_sim_step_ex` / `swat3_sim_step_coop` and officer slots `1..9` in `swat3_sim_step_coop`.
- Default fallback (`swat3_mp_catalog_load` without mounted assets) seeds all 10 classes (`Assaulter`, `Guardian`, `Operator`, `Raider`, `Enforcer`, `Silencer`, `Prowler`, `Intruder`, `Predator`, `Eliminator`).

## 2. Custom Chat (`CustomChat.dat` / `SWATDATA/Data/Global/CustomChat.dat`)

45 tab-separated entries across categories `20..24` and slots `1..9`:

| Category | Mode / Role (`swat3_mp_custom_chat_category`) |
|---|---|
| `20` | Co-op / Team Co-op — Element Lead |
| `21` | Co-op / Team Co-op — Officer |
| `22` | Deathmatch / Last Man Standing |
| `23` | Team Deathmatch — Element Lead |
| `24` | Team Deathmatch — Officer |

- Columns: `category`, `slot (1..9)`, `menu_text`, `chat_text`, `audio_file` (or `NONE`), `send_to` (`1=Team`, `2=Team2`, `3=Observers`, `4=All`).
- `swat3_mp_custom_chat_save` persists edits atomically via `<path>.tmp` + `rename()`.
- `swat3_mp_trigger_custom_chat` pushes formatted chat lines (`[TEAM]`/`[OBS]` + `P<slot>:`) to `cat->chat_feed` and `sim->radio`, and emits `@SFX:<audio_file>` (`SWAT3_SA_RADIO`) when `audio_file` is present.

## 3. 10-Man Career (`Campaigns/SWAT3 Tactical GOTY 10 Man Career.dat`)

7-node mission progression graph loaded into `mp_cat->career_graph`:
- Entry node `swat3_mp_career_start_node` resolves to an `.sse` scenario via `swat3_mp_career_scenario_index`.
- `swat3_mp_career_step_node` evaluates `SUCCESSFUL` / `FAILED` branches to advance scenarios (`outcome == 0`), win (`outcome == 1` / `SWAT3_CAMPAIGN_WIN`), or fail (`outcome == -1` / `SWAT3_CAMPAIGN_LOSE`).
- Supported in Co-op / Team Co-op via `--mp-career-10` or Host Setup (`Rules`), across up to 10 slots (`swat3_sim_prepare_mp_slots`).

## 4. Multiplayer Modes & Rules (`enum swat3_mp_gamemode`, `0..4`)

| Mode | Enum | Rules Implemented (`src/sim/mp.c`, `ballistics.c`, `ai.c`, `ui.c`) |
|---|---|---|
| Co-op | `0` | Classic 2–10p co-op, RoE enforcement, 10-Man Career, Assumable AI, Observe, Leader succession |
| Team Co-op | `1` | Split Good-Guy fireteam co-op with per-team chat categories (`20`/`21`) and TDM/Team Co-op rules |
| Deathmatch | `2` | Free-for-all, +1 kill / -1 self or unarmed/noncombatant / -1 death + 3s respawn, 20s evac (+2 pts, stealable by nearby rival), `max_score` & `time_limit_s` |
| Team Deathmatch | `3` | Good Guys (`team=0`, `friendly=1`) vs Bad Guys (`team=1`, `friendly=0`); AI suspects ignore team 1; FF -1; enemy proximity frees cuffed captives (`Evac` canceled) |
| Last Man Standing | `4` | Configurable `max_lives` (`lives_left = max_lives + 1`), optional Life Support (`-1 HP/s` drain + combatant damage leech + evac full heal), `-15 HP` unarmed/civilian penalty, survival-time ranking, auto-win at `<= 1` combatant |

## 5. Lockstep & Wire Protocol v10

- `struct swat3_mp_state` (`172` bytes POD) is embedded in `struct swat3_sim_snapshot` (`98480 <= 98816` bytes), synced on late join (`swat3_net_set_host_snapshot` / `pop_join_snapshot`), sanitized on import (`swat3_mp_sanitize`), and hashed inside `swat3_sim_mix_coop_replay()` while keeping single-player `swat3_sim_mix_replay()` (`D-009`) unchanged when `active_slots == 0`.
- Wire protocol bumped from v9 -> v10 (`WIRE_CLIENT_HELLO=0x535741543343000a`, `WIRE_MAGIC_WELCOME=0x5357333a`), validating `gamemode < SWAT3_MP_MODE_COUNT`.
- `swat3_net_lan_send_beacon()` mirrors UDP discovery beacons to `INADDR_LOOPBACK` in addition to broadcast/subnet broadcast, and `lan_update_host()` deduplicates local IPv4 aliases per TCP port (vital alongside `docker0`/virtual bridges).
