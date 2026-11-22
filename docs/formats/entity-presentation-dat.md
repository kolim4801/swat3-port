# Entity and presentation tables

These files are in `SWATDATA/Data/Global/` in `Swatdata.res`. They use
the common structured reader in `src/fmt/mission.h`. IDs, references,
tuple delimiters and numeric spellings are kept in source order. See the
common grammar and corpus verification instructions for details.
[Gameplay table grammar](gameplay-tables-dat.md)

| File and section | Records | Ordered fields |
|---|---:|---|
| `EntTemplates.dat` → `Entities` | 37 | Template ID, entity class, argument tuple |
| `EFFECTS.DAT` → `Effects` | 288 | Effect ID, effect class, argument tuple |
| `SOUNDS.DAT` → `SoundEnvironments` | 6 | Environment ID, echo count, amplitude, decay, delay in seconds |
| `SOUNDS.DAT` → `Sounds` | 302 | Sound ID, clip, volume, minimum distance, maximum distance, loop, fade-in, fade-out, preload |
| `SKINS.DAT` → `Skins` | 271 | Skin ID, high-detail model, low-detail model, optional footstep and gas-resistance pair, optional five face metric pairs |
| `Sprites.dat` → `Sprites` | 176 | Sprite ID, base texture, frame count, type, frequency, repeat, width, height, radius, alpha, alpha mode, optional intensity |
| `movescript.dat` → `Script` | 26 | One directive per row, as described below |
| `camo.dat` → `Camos` | 12 | Camo ID, friendly-side flag, example bitmap, display string key |
| `camo.dat` → `CamoTexOverrides` | 154 | Camo ID, skin, original texture, replacement texture |

Entity and effect tuples contain comma-separated assignments or are empty.
Grouped arguments and values containing spaces remain intact in the tuple.
Class-specific interpretation belongs to PAR-D11 and PAR-D13. Sound IDs can
repeat even with different clip names. Keep both occurrences in file order
for PAR-D14.

The global skin table has 3-, 5- and 15-field rows. The five X/Y pairs in
the long form give eye destination and size, mouth destination and size,
and face texture size. The mission skin table uses the 5- and 15-field
forms. Sprite dimensions and radius are authored in inches. The effect and
sprite profiles also read their mission variants.
[Mission overlay notes](text-dat-sse.md#missionskinsdat)

Movement script directives have the forms `Cmd target action [wait timeout]`,
`Sleep duration` and `Stop`. The brackets here indicate optional syntax.
An action can be a bare command or a call with grouped parameters such as
`Action(0, target)`. The timeout and duration keep their source spelling.
See [movescript.dat runner and corpus audit](movescript-dat.md) (`PAR-D15`).
