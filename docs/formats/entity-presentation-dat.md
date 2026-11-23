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

## Wave 9 Presentation VFX, Lightmaps, Brightness, and GLES2 Parity (`PAR-D13`, `PAR-H10`, `PAR-V3`)

- **Animated Sprites & Effects (`Sprites.dat` / `EFFECTS.DAT`):** `src/render/decals.{h,c}` parses `DecalEffect`, `SmokeEffect`, and `SpriteExp` aliases (`sprite=...`), treats `corona` alpha mode as additive alongside `add`, and resolves animated frames by effect age (`swat3_decal_sprite_frame`).
- **Presentation VFX Ring (`struct swat3_vfx_burst`):** Excluded from `swat3_sim_snapshot` (`98304` B), `swat3_npc` (`1252` B), and D-009 replay hashes. Records transient detonation clouds/sparks (`fb_smoke`, `fb_spark2`, `semtex_smoke`, `cs_smoke`), metallic sparks/smoke puffs (`bullet_spark`, `smokepuff`), and unarmored/bleed blood spray (`blood_drop_sm0`). Floor detonation marks use retail `fb_blast` / `semtex_blast` IDs, while `settings->blood == 0` suppresses all blood decals and blood spray bursts.
- **Viewmodel & World Muzzle Flashes / Chemlites:** First-person viewmodels composite `GlobalSprites/9mm_blastB` additively when available (procedural cross fallback on synthetic VFS), NPCs render `gun_flashA` world billboards, and chemlites add `corona_small` additive coronas.
- **Lightmaps, Brightness Gamma, and Dynamic Lights (`PAR-H10`, `PAR-V3`):** `struct swat3_camera` exposes `disable_lightmaps` (`!settings->lightmaps`), `brightness` (`[-50, 50]` LUT gamma applied to the 3D world canvas before HUD rendering), and up to `8` quadratic-attenuated point `dlights` (flashbang/C2/CS detonations, player/NPC muzzle flashes, active chemlites), evaluated consistently across both the CPU span rasterizer (`src/render/raster3d.c`) and the GLES3 compute/shader world renderer (`src/render/gpu_world.c`).
