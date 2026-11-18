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
