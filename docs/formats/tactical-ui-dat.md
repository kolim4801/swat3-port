# Tactical UI, multiplayer models and chat

The five role-specific UI files and `mpmodels.dat` live in
`SWATDATA/Data/Global/` in `Swatdata.res`. `CustomChat.dat` lives in
the loose install root. These tables use the format selectors in
`src/fmt/mission.h`. [PAR-R4 UI inventory](../plan/PAR-R4-DATA.md#uideathmatchdat)

| File | Buttons | Indicators | Menu |
|---|---:|---:|---:|
| `UIDeathmatch.dat` | 11 | 12 | 9 |
| `UIDMLead.dat` | 11 | 11 | 79 |
| `UIDMOfficer.dat` | 11 | 14 | 216 |
| `UIOfficer.dat` | 11 | 15 | 221 |
| `UIOfficerLead.dat` | 11 | 12 | 100 |

`Buttons` fields are button ID, item reference, signed X/Y offset from
center and type. The source types 0, 1 and 2 select a generic gun,
specific item and generic ammunition respectively.

`Indicators` fields are ID, sprite, sprite count, anchor, signed X/Y
offsets, frame count, time per frame in tenths of a second, repeat-frame
flag, text key, font style, sound and repeat flag.

`Menu` fields are current menu, button, next menu, display text key,
dialog noun, verb and case, required current command, sent command,
current-team selector, mode, target, location, recipients and an optional
new `MPO` field. Six rows carry that 15th field.
Each source has unquoted column captions on the opening-brace line
(`Next` or `Nxt`, followed by `Current Sent New`). The reader skips those
captions. Multiple rows may share a menu and button pair. PAR-G1 and
PAR-M4b own context matching and display behavior.

### Runtime HUD tables and role hints (`PAR-M4b`, `PAR-H8`)

- **`src/sim/tactical_hud.{h,c}`** loads all five `UI*.dat` tables into
  `sim->hud_cat` during `swat3_sim_init` (when `vfs != NULL`), applying any
  `mod*.dat` overrides (`modUIOfficerLead.dat`, etc.) in mount order. Total
  retail inventory across the five files: **55 `Buttons`** (11 per role),
  **64 `Indicators`** (12, 15, 12, 11, 14), and **625 `Menu` rows**
  (100, 221, 9, 79, 216).
- **Per-role indicator differences:** `Exit` appears in `UIOfficerLead`,
  `UIOfficer`, and `UIDeathmatch` and is omitted in `UIDMLead` and
  `UIDMOfficer`. `Compass`, `TargetObject`, and `TargetCharacter` appear only
  in `UIOfficer` and `UIDMOfficer`. `FlammableGas` uses `y_off = -80` in
  `UIDeathmatch` vs `-40` in officer/lead roles.
- **Tactical tray and hints (`src/ui/ui.{h,c}`):** `SWAT3_KEY_WEAPON_TRAY`
  (`B` default) toggles the centered 11-slot `Buttons` tray around `(cx +
  x_off, cy + y_off)`. `SWAT3_KEY_GUN1` (`F1`) and `SWAT3_KEY_GUN2` (`F2`)
  queue `SWAT3_ACTION_SWAP_WEAPON` deterministically when switching between
  primary and sidearm. Top/menu/bottom HUD hints adapt via
  `swat3_hud_format_role_hints` to the active role (`Element Leader`,
  `Officers`, `Deathmatch`, `Team Deathmatch`), RoE mode (`Stealth`/`Dynamic`),
  and active bindings.

`mpmodels.dat` contains ten `MPModels` rows of model ID, friendly-side
flag and display key, and ten `MPModelArmor` rows of model ID, armor class
and speed multiplier. The class links to a matching `*_armor.dat`.
See PAR-M1..M4 for selection and multiplayer behavior.

`CustomChat.dat` is a bare brace block with 45 six-column tab-separated
rows. Fields are channel/group, slot, short label, full line, sound
reference and a numeric flag. Spaces and `//` inside a prose column are
literal. The reader exposes the anonymous block as `CustomChat` and
keeps empty interior text columns. The original table uses groups 20
through 24 with slots 1 through 9 in each group.
