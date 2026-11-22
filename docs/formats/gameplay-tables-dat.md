# Gameplay tables

These layouts come from the installed English GOG GOTY edition. Global
tables live under `SWATDATA/Data/Global/` and class tables under
`SWATDATA/Data/Classes/` in `Swatdata.res`. The VFS resolves these paths
case-insensitively. [PAR-R4 corpus inventory](../plan/PAR-R4-DATA.md#equipment-characters-and-ui-tables)

`swat3_fmt_parse_mission_text` in `src/fmt/mission.h` takes a file format
selector and returns named blocks and source-ordered rows with 1-based
physical line numbers. Its output owns the field strings. Section names
match case-insensitively. The reader accepts CRLF, LF and CR, skips
blank lines and recognizes `//` comments outside quotes. Balanced
parentheses, quoted fields and bracketed labels retain their delimiters.
A function name joined to a parenthesized argument list is one field,
including spaces and nested groups. Numeric fields are exposed in their
original spelling. Each row layout specifies how to interpret them.

## Equipment

`guns.dat` uses `Guns` (46 rows). Its 26 fields in order are type, length,
grip, fire delay in seconds, recoil in degrees, primary and secondary sound,
starburst and flame sprites, primary and secondary ammunition tuples, dry
sound, rounds per burst, class, bound radius, render offset XYZ, muzzle
velocity multiplier, suppressed flag, zoom factor, inertia, sound multiplier,
muzzle flash multiplier, flashlight flag, chest-link flag, SWAT selection
flag and display string key. The source comments describe a magazine
tuple as `(type, max magazines, rounds per magazine)`
and the magazine-free form as `(type, rounds in gun, max rounds)`. Resolving
string keys and applying the fields in the simulation belong to PAR-D1.

`ammodefs.dat` has three sections keyed by ammunition type. Each contains
11 rows.

| Section | Fields in order |
|---|---|
| `AmmoDefs` | Type, point-blank multiplier, signed armor-piercing percentage, less-lethal flag, breaching flag, buckshot flag, muzzle velocity in feet per second, sound volume, display key |
| `AmmoVsBody` | Type followed by 21 `(health %, skill %, wound size)` tuples |
| `AmmoVsMaterials` | Type followed by 12 `(density %, entry decal, exit decal)` tuples |

Body column order starts with head, neck, chest, abdomen and pelvis, then
right shoulder/elbow/forearm/hand, left shoulder/elbow/forearm/hand,
right thigh/knee/shin/foot and left thigh/knee/shin/foot. Material order is
default, liquid, mud, gravel, plaster, carpet, glass, wood, creaky wood,
brick, sheet metal and steel. Decal `0` denotes an empty reference.
PAR-D2 owns runtime behavior and original-game comparison.

`Items.dat` uses `Items` (43 rows). Each row has the ID, use-counter flag,
sprite, primary and secondary ammunition sprites, normal/dimmed/selected
reticles, zoom and dimmed zoom reticles, and use style. Source styles
0 through 3 are immediate, delayed, thrown and use after delay. PAR-D3 owns
loadout and item behavior.

## Class tables

The 12 global `*_data.dat` files share four tables. The 13 `*_armor.dat`
files add a separate armor table. References such as `0` and `default`
are preserved for the caller.

| Section | Ordered fields |
|---|---|
| `Transitions` | From animation, to animation, duration |
| `InventoryItems` | Item, take out, put away, low/high aim, low/mid/high item use, low/mid/high generic use, reload, optional speed reload |
| `Animations` | Animation, next animation, region, type, priority, motion tuple, sound, on-time handler, done handler, cancelled handler, timers tuple |
| `StateTable` | State, event, handler, optional next state |
| `ArmorVsBody` | Body zone, armor percentage, LTL entry/exit, small wound entry/exit, large wound entry/exit |

Animation handlers may have attached parenthesized arguments and may contain
spaces. The build covers the tables used by PAR-D4 and PAR-H9/G11.

## Character and officer records

`characters.dat` has 360 `Characters` records. The eight required fields
are ID, stress, marksmanship, aggression, experience, hostility, model and
armor. An optional display name takes the rest of a physical line. The
four `data/missioncharacters.dat` overlays in AbandonedGOTY, CivilUnrest,
MissionUGOTY and MissionZGOTY use the same columns with a display name.
AbandonedGOTY and CivilUnrest use two opening braces and one closing brace.
CivilUnrest line 8 contains two records. The second is recognized at a
column gap followed by ID, five integers, model, armor and display name.
Both rows preserve line 8. The original executable's tolerance remains
part of reference verification. [Mission overlay notes](text-dat-sse.md#missioncharactersdat)

`OFFICERS.DAT` has 67 `Officers` records, including ID 0 as the default.
Each row has ID, rank, squad, serial, race code, mugshot and a tuple of
four medal counts in the order valor, police medal, police star and unit
citation. The `Strings` section has 265 entries. Inline keys take the
remainder of the line as their value. Bracketed biography keys start a
verbatim body terminated by case-insensitive `[End]`. The reader tolerates
the file's unmarked example before the first section and its final `e`
after the `Strings` section. PAR-H2/D7 and PAR-H3/D10 own roster and mission
consumers.

`config.dat` has 139 `Strings` entries including the `default` sentinel.
A key is followed by the value through the end of the row, with comments
removed. Signed values, decimal spellings and nonnumeric sentinels are
preserved. Interpretation belongs to PAR-R3/H11.

`tactical_fmt` verifies the common reader with synthetic inputs.
`tactical_fmt_owner` verifies section counts against the private GOG files.
`mission_fmt_owner` verifies the four overlays and distinguishes the two
source records on CivilUnrest line 8.

## Entity templates and mod merge semantics (`PAR-D21`)

Mod archives (`Mods/*.zip`) mount after core archives and mission packs
so basename/VFS lookups prefer the last enabled mod archive. Table loaders
apply uniform override/extend semantics in mount order:

- `EntTemplates.dat` and overlaid `modEntTemplates.dat` parse `Entities` rows
  `(instance_name, class, (key=val, ...))` (`fuse`, `gravity`, `elasticity`,
  `skin`, `bouncesound`, `flysound`, `flyeffect`, `effectdist`, `linktype`,
  `dropped`). Matching `instance_name` updates in place; new names append.
  Launcher ammo `_throw_<template>` resolves class (`Flashbang`/`CSGrenade`/
  `Chemlite`), `flysound`, and optional timed `fuse` + `gravity` scale.
- `SWATDATA/Data/Classes/swt_data.dat` and `modswt_data.dat` merge `InventoryItems`
  rows (`12` or `13` fields; optional trailing speed reload defaults to reload).
- `Modshell/*.bmp` textures (`modscreenbackground.bmp` `332x507`, action buttons
  `121x25`, arrows `21x18`, `checkboxswatch.bmp` `11x11`) drive the graphical
  selector when available, falling back to vector layout otherwise.
