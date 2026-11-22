# Structured scenario and mission text (FMT-2)

The reference corpus is the installed English GOG GOTY edition in
`manifests/gog-2.0.0.32-en-installed.sha256`. See [PAR-R4 data inventory](../plan/PAR-R4-DATA.md)
for the campaign route and archive inventory. The owner's bundled ModHQ
Scenario Editor, Characters, Skins and mission DAT guides and the table
comments supply field meanings where available.

## Reader conventions

`swat3_fmt_parse_mission_text` in [mission.h](../../src/fmt/mission.h) takes a
file kind, bytes and length. It returns named blocks, their parent indices,
physical line numbers for rows and ordered fields. The reader owns field
storage. It accepts CRLF and LF, spaces and tabs, and `//` line comments outside
double quotes. Structural braces occupy their own line, except that an opener
can follow the block name on the same line. A row occupies one physical line
unless specified below. Quoted strings, bracketed labels and parenthesized
tuples hold whitespace and retain their delimiters. Parenthesized tuples may
nest. Identifiers retain spelling and block keywords are case-insensitive.

Grammars below describe the order of fields. `rest` consumes the remaining
trimmed line, including embedded whitespace. Decimal unsigned fields use
digits 0–9. Missing fields, unterminated groups and invalid block boundaries
fail the read with the source line. The two documented extra-brace variants
are accepted for their respective overlays. `swat3_fmt_free_mission_text`
releases the result. The existing flat DAT reader remains suitable for
simple tables, and the SSE summary reader provides fixed-size catalog fields.

## Scenarios (`Scenarios/*.sse`)

| Block | Record layout |
|---|---|
| `Mission_Info` | `key rest` for `MapName`, `ShortName` and `LoadingText`; `[FullDesc]` followed by prose and a line containing `[End]` |
| `Objectives` | `subject action count [message-key]`, with decimal count |
| `SWAT_Start` | Display label, one or more tabs, then one or more cell IDs |
| `Terr_Start` | Same record layout as `SWAT_Start` |
| `Characters` | `model id [display name] action primary primary-ammo secondary secondary-ammo health flags[9] cell-id+` |

`MapName` refers to map data, while the scenario basename is used by the
campaign. The FullDesc record has two fields, its marker and the body between
the marker lines. Paragraphs, embedded punctuation, physical line endings and
literal `\n` sequences are retained. The loading field is separate.

Objective subjects are categories (such as `Suspect` and `Hostage`) or
character IDs. Objectives state the action and required count. A character's
action describes its individual role and can be `None`. Keep joins by
character ID and preserve source order.

An entry row names a selectable entry and lists its cells in order. An entry
can cover several cells. SWAT and terrorist entries are distinct ordered
lists. A character record carries its own ordered set of candidate start
cells. The installed files contain 60 character rows and up to 23 cell IDs in
one row. The editor guide confirms randomized choice when several character
start locations are enabled. The cell list contains no numeric weights. The
three 0–100 numeric fields are initial primary ammunition, secondary
ammunition and health percentages, as identified by the bundled editor guide.
The next nine fields are serialized 0/1 values. The guide describes behavior
toggles including CS immunity, weapon drawing and startup behaviors. Field
positions for those toggles and the runtime randomization distribution still
need reference evidence in PAR-H3/D10. The reader retains all nine values and
every candidate cell for that work.

## Campaigns (`Campaigns/*.dat`)

Each block name is a decimal node ID. Block 0 has one row,
`[NONE] start-id`. For every other block, the first row is an unquoted
scenario basename (including spaces and punctuation), followed by one or more
branches:

```text
priority [condition label] [subject label] target
```

A target is a playable node ID, `[WIN]` or `[LOSE]`.
Conditions and subjects are separate, with `[NONE]` used for the subject
of an overall scenario result. The editor guide describes evaluating
conditions by increasing priority and choosing the first match. Additional
objective conditions use the same branch layout.

`swat3_fmt_parse_campaign` resolves numeric targets and the root start ID to
indices, keeps playable nodes in source order and sorts each node's branches
by ascending priority, preserving the source order of ties. Duplicate node
IDs, missing start information and unresolved targets are errors. The seven
playable nodes in the GOG campaign all have an explicit failure edge to
`[LOSE]`; its last success edge reaches `[WIN]`. The five-person base
career order resides in `maps.dat`. Use `swat3_fmt_free_campaign` to release
the graph.

## Mission-local DAT overlays

Paths are relative to each mission ZIP and usually begin with `data/`.
Resolve them in the selected archive, using case-insensitive VFS lookup.
The Worldcraft sample has loose versions of the info, objectives and
sprite files.

### `missioninfo.dat`

The outer block is named for the map. Its children carry the following data.

| Child | Record layout |
|---|---|
| `Mission_Info` | `key rest` and the same `[FullDesc]` … `[End]` prose record as SSE |
| `Entrypoints` | `entry-number display-label-rest`, with decimal entry index |
| `MapLoadData` | `map entry-number training estab-bitmap estab-text stealth-music dynamic-music (slides)` |
| `Maps` | `map timeframe (leader) (red1) (red2) (blue1) (blue2) (medals) playable short-name-key small-estab-bitmap` |

The `Mission_Info` fields include `MapName`, `ShortName`, `Version`,
`Dot_X/Y`, `ShortDesc`, the `ShortDesc_*` style and geometry fields,
`Estab_Bmp` and `LoadingText`. Short names, captions and loading text can
include spaces. `Entrypoints` uses the level's entry order. The map and entry
number together select one `MapLoadData` row. The training and playable
columns are 0/1 flags. The five role tuples and the medals tuple stay intact.

### `missionobjectives.dat` and global `objectives.dat`

Use the mission format for an overlay and the global format for
`SWATDATA/Data/Global/objectives.dat` inside `Swatdata.res`. An overlay
uses the plain `Objectives` name, whereas the global file has named
`Objectives_<map>` blocks. Both use the same record layout.

| Block | Record layout |
|---|---|
| `Objectives` or `Objectives_<map>` | `subject action count [message-key]` |
| `Strings` | `message-key template-rest`, preserving placeholders such as `%s` and `%d` |
| `ValorEvents` | `mission event character count`, with decimal count |
| `ExcludeMission` (global) | `event-mission event character excluded-mission` |

The objective subject can be a character ID or category, `Officer` for bomb
or evidence objectives, or an event ID for event objectives. Actions declared
by the global file are `Arrest`, `Neutralize`, `Rescue`, `Save`,
`DefuseBombs`, `SecureEvidence`, `PreventEvents` and `RequireEvents`.
Counts refer to characters, devices, evidence or event occurrences according
to the action. Objective counts and the optional message key are retained as
authored. The file comments describe runtime filtering of absent or initially
dead named characters and clamping device/evidence counts to available
instances. `ExcludeMission` maps events to career omissions and `ValorEvents`
describes medal triggers. A character field of `0` is a sentinel in those
event tables.

### `missioncharacters.dat`

`Characters` rows contain
`id stress marksmanship aggression experience hostility model armor display-name-rest`.
The five stats are decimal integers. Preserve the authored hostility value:
the overlays contain values beyond the nominal 0/1 documented in ModHQ.
AbandonedGOTY and CivilUnrest have a second opening brace and one closer.
CivilUnrest line 8 has two complete records on one physical line. A second
stat signature after a column gap identifies a new record; both records
retain the same source line number.

### `missionskins.dat`

`Skins` rows start with
`id high-lod low-lod footstep-base gas-resistant`.
A full row adds five ordered X/Y integer pairs, for eye destination and size,
mouth destination and size, and face texture size. Both the five-field and
fifteen-field forms occur in the GOG overlays.

### `missioneffects.dat`

`Effects` rows use `id class (arguments)`. Arguments are class-specific
comma-separated assignments. Values can contain spaces, and `MultiEffects`
uses numeric keys to name referenced effects. Other classes in the overlay
include `SoundEffect`, `SpriteExp`, `DecalEffect`, `LightFlash` and
`ShellCasing`. The reader retains the entire tuple, including grouped values.

### `missionsprites.dat`

`Sprites` rows use
`id base-texture frames type frequency repeat width height radius alpha alpha-mode [intensity]`.
Numbered animation textures use the base name plus a frame number. Types
include `facing`, `upright`, `xform` and level-specific volume types.
Width and height are in inches per the file comments. Repeat is 0/1, alpha
uses integer source values, and alpha modes include `normal`, `add`,
`blend` and `corona`. CivilUnrest has one stray closing brace after its
sprite table.

## Verification

`mission_fmt` uses original synthetic input for long lists, grouped text,
same-line roster rows, campaign resolution and malformed input.
`mission_fmt_owner` reads all eight shipped SSE files, the loose campaign,
global objectives, 41 mission overlays across the eleven mission ZIPs, and
three Worldcraft sample files via the VFS. It checks the campaign route and
the CivilUnrest record counts.

```sh
export TMPDIR=/srv/storage/tmp
cmake -S . -B build -DSWAT3_TEST_GAMEDATA=/path/to/private/install
cmake --build build --target test_mission_fmt
ctest --test-dir build -R '^mission_fmt' --output-on-failure
```

#### Toolkit objectives in the runtime

The mission loader binds `Officer DefuseBombs` to the count of Toolkit devices
that send the `DefusedBomb` event. A mission overlay takes precedence over
the global map block. A standalone scenario uses its own Objectives block.
The count is clamped to the number of usable tagged devices. The ordered
device indexes are shared by input, snapshots, and replay verification.
The tactical HUD shows progress when the count is positive.

The runtime recognizes Toolkit-enabled brush triggers. Their explicit
`enable` and `disable` targets let a switch change the state of a linked
trigger, including the objective device that begins disabled in Mission S.
The owner-data regression exercises this sequence via the application's
normal scene callbacks and verifies device counts on all 28 installed maps.

#### Arrest objectives in the runtime

Each `Arrest` row binds to the living actors who match its subject at
deployment. Named subjects use the character ID. Category subjects match
the corresponding role. Counts are capped at the eligible actors, and
a subject absent from the selected spawn creates no objective. The
Handcuffs action fulfills the objective when enough of those actors are
in custody. An objective fails when too few eligible actors remain.

The HUD tracks fulfilled arrest objectives. Snapshots rebuild the objective
bindings with the host's spawn seed. Replay digests include the effective
bindings. Installed-data tests cover 11 arrest targets in seven missions
and check the separate objectives in four scenarios.
