# AI Behaviors, Configuration & Difficulty Tuning (`PAR-G3`)

Clean-room specification of suspect and civilian behavioral states, `config.dat` AI/difficulty tunables, and `char_start` spawn modifiers in *SWAT 3: Close Quarters Battle* + integrated *SWAT 4: Gold Edition*.

## 1. `config.dat` AI & Difficulty Parameters (`PAR-D6`)

Parsed during ballistics/catalog initialization (`src/sim/ballistics.c` -> `struct swat3_ballistics_config`) with GOTY defaults and overlay/mod override support, mixed into `ballistics.signature`:

| Key Category | Keys & GOTY Defaults | Runtime Effect |
|---|---|---|
| Fire Delay Multipliers | `FireDelayMult_{Easy,Med,Hard}` = `5`, `2`, `1` | Multiplies weapon `fire_delay` for suspect burst cadence when difficulty gating is active. |
| Suspect Reaction Delays | `SuspectFireDelay_{Easy,Med,Hard}` = `2.5`, `1.0`, `0.5` s | Initial aim/raise delay on first SWAT LOS acquisition (scaled by `0.70x` on SWAT 4 Elite and `0.65x` when barricaded). |
| Reaction Range Brackets | `SuspectReactionRange_{Short,Med}` = `250"`, `750"` | Range brackets scaling initial reaction delay (`1.0x` <= Short, `1.25x` <= Med, `1.50x` > Med). |
| AI Perception & Timers | `NotSeenDelay=5000` ms, `RestraintWait=10000` ms, `WarnDelay=6000` ms, `SeenDelay=5000` ms, `StateChangeDelay=10000` ms, `WaitForEvac=20000` ms, `WarningDropDelay=15000` ms, `StressDelay=4000` ms, `CanEscapeNow=600` s | Controls LOS memory expiry (`ENGAGING -> ALERTED`) and unrestrained fake-surrender recovery timers (`RestraintWait`). |
| Ranges & Weights | `WarningStrength=10`, `OfficerPresenceStrength=20`, `FiringBlindRange=240"`, `MaxViewRange=1500"` | Scales verbal compliance shout pressure and perception distances. |
| Attribute Modifiers | `{Easy,Hard}{Officer,Suspect,Civilian}{Agg,Stress,Mark}Mod` (`±2`, clamped `[0, 10]`) | Adjusts initial spawn morale (`characters.dat` `aggression`/`stress`), suspect shout resistance, and marksmanship. |

## 2. `char_start` Spawn Modes & Exclusions

- **`StartingMode` (`0..6`):**
  - `0` (*Default*): normal awareness (`SWAT3_NPC_IDLE`), eligible for opportunistic hostage-taking under pressure.
  - `1` (*Guard*) / `5` (*Stay*): initializes `SWAT3_AI_MODE_BARRICADED` (`0.65x` reaction time holding position).
  - `2` (*Hunt*): initializes `SWAT3_NPC_PATROL`, advancing toward acoustic stimuli (`SA-P07`).
  - `3` (*Attack*): heightened initial morale (`+0.08`) and acoustic pursuit toward threats.
  - `4` (*Flee*): initializes `SWAT3_AI_MODE_FLEEING`.
  - `6` (*Random*): filters allowed modes `0..5` against `spawnflags` bits `1..6` (`not Default`, `not Guard`, `not Hunt`, `not Attack`, `not Flee`, `not Stay`) and selects deterministically from `spawn_seed`.
- **`Hiding` Attribute:** non-empty (`cabinet`, `closet`, `bed`) initializes `SWAT3_AI_MODE_HIDING` crouched behind/inside cover (`SWAT3_AI_FLAG_HIDE_CLOSET` distinguishes closet animation variant).

## 3. Runtime Behavioral State Machine

All per-NPC behavioral fields fit inside existing alignment padding of `struct swat3_npc` (`1252` bytes), preserving the `98,304`-byte `struct swat3_sim_snapshot` ceiling:

- `ai_flags` (`uint8_t`, off `99`):
  - bits `0..3` (replay-hashed): `HAD_LOS` (`0x01`), `HIDE_CLOSET` (`0x02`), `WARNED` (`0x04`), `FAKE_USED` (`0x08`).
  - bits `4..7` (presentation animation hints): relative hit direction `0..3` (`Front/Back/Left/Right`, `0x30`) and stun/damage event code `1=hit, 2=flash, 3=gas` (`0xC0`).
- `ai_mode` (`uint8_t`, off `1203`): `NORMAL`, `HIDING`, `FLEEING`, `BARRICADED`, `HOSTAGE_TAKER`, `FAKE_SURRENDER`, `REARMING`.
- `ai_target_p1` (`uint8_t`, off `1206`) & `ai_timer` (`uint8_t`, off `1207`, `0.1` s deciseconds).

### State Transitions
1. **Hide / Unhide:** `HIDING` contacts remain crouched until SWAT closes within `110"` with clear LOS, shouts within `260"`, or a stun/damage event lands (`just_unhid` applies `+0.35` s reaction delay before firing; civilians surrender).
2. **Flee:** Unarmed/panicking contacts or `StartingMode=4` actors retreat away from nearest SWAT (with perpendicular wall-slide fallback). Reaching safe distance (`>520"`) or being cornered transitions suspects to `BARRICADED` (if armed) or `HIDING`.
3. **Hostage-Taking & Counterplay:** Armed non-friendly suspects with active difficulty near unrestrained noncombatants (`<=140"`, LOS) may enter `HOSTAGE_TAKER`, pulling the hostage forward as cover and counting down an execution timer when watched (`1` tick/tick `<120"`, `1` decisecond/tick otherwise). Flashbangs, stingers, CS gas, LTL, incapacitation, or morale break release the hostage safely.
4. **Fake Surrender & Re-arm:** High-resolve/Hard+ suspects or those carrying a concealed `secondary_wpn` may feign `SURRENDERING` (`FAKE_SURRENDER`, `armed=0`), counting down `RestraintWait` whenever unwatched by SWAT (`>180"` or out of FOV/LOS). Restraining confiscates any concealed weapon; waiting too long allows drawing the concealed sidearm or entering `REARMING` toward an unsecured dropped weapon (`drops[]`).

## 4. Difficulty Gate

`swat3_sim_set_difficulty(sim, diff)` sets `SWAT3_SIM_DIFF_SET` (`0x08`) + difficulty `0..3` inside `swat4.flags`, synchronizing `settings->difficulty` (`main.c`) deterministically through snapshots and replays while keeping un-configured synthetic test harnesses bit-identical.
