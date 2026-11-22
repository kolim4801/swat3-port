# SWAT 4: Gold Edition Data Formats & UE2 Package Container (`SWAT4-1`, `SWAT4-2`)

Clean-room specification of the on-disk text catalogs (`Content/System/*.ini`,
`ContentExpansion/System/*.ini`, `*.int`) and Unreal Engine 2 / Vengeance
binary packages (`.utx`, `.uax`, `.usx`, `.s4m`) observed in official
*SWAT 4: Gold Edition* data.

## Directory Layout & Case-Insensitive Resolution

A Gold Edition installation contains two layered content trees under the
installation root:

- `Content/`: base *SWAT 4* (`System/`, `Maps/`, `Textures/`, `Sounds/`,
  `StaticMeshes/`, `Animations/`).
- `ContentExpansion/`: *The Stetchkov Syndicate* expansion with matching
  subdirectories plus localized speech under `LocalizedContent/int/Sounds/`.

INI keys frequently mix casing relative to Linux filenames (`Texture'gui_tex.thumb_sp-Foodwall'`
targets `Content/Textures/gui_Tex.utx`; `[Sp-DNA]` targets `Content/Maps/SP-DNA.s4m`).
`swat4_resolve_path` walks each `/` or `\` path component from the root using
direct lookup first and `readdir` ASCII case-insensitive matching on miss,
rejecting `..` traversal segments.

## Multi-Value INI / INT Configuration Schema (`src/fmt/swat4_ini.{h,c}`)

Configuration and localization files use CRLF text with `;` line comments,
`[Section]` headers (matched ASCII case-insensitively; repeated headers merge in
file order), `Key=Value` pairs, `|` paragraph continuation markers, and `|`-less
or quoted `Type'Package.Object'` object references. Unlike standard single-key
INI readers, ordered repeated keys inside a section (`MissionName`,
`FriendlyName`, `MissionEquipment`, `MissionDescription`, `BriefingText`,
`ObjectiveName`, `ObjectiveClass`, `ProcedureClass`, `EntryOptionTitle`,
`SuspectName`) are preserved in file order.

Key system tables loaded by `swat4_catalog_load`:

| File | Purpose |
|---|---|
| `DefSwatGUIState.ini` (`[SwatGame.SwatGUIConfig]`) | Ordered base campaign (`13` SP missions, `SP-FoodWall`..`SP-DNA`), expansion campaign (`7` Stetchkov missions, `SP-Arcade`..`SP-Warehouse` with `MissionEquipment` unlocks), and `CompleteMissionList` (`20` SP missions) |
| `SwatMissions.ini` (`[SP-*]`) | Per-mission `MapName`, `Thumbnail`, `LoadingImage`, `EntryOptionTitle`, `BriefingText` |
| `SP-*.int` (`[LevelSummary]`) | Localized `Title` fallback for missions (`SP-Training` + campaign maps) |
| `MissionObjectives.ini` | Ordered `ObjectiveName` / `ObjectiveClass` pairs per map section |
| `ObjectiveSpecs.ini` & `ObjectiveSpecs.int` | `IsPrimaryObjective`, `IsHidden`, `Time`, `Description` per `ObjectiveName` |
| `Leadership.ini` (`[SwatGame.Procedures]`) | Scoring rules (`17` base / `19` expansion): bonuses via `Bonus` or `TotalBonus` + `PerEnemyBonusFraction` with `IsABonus=True`, penalties via `PenaltyPer*` (`Procedure_CompleteMission` grants `Bonus=40`) |

## UE2 / Vengeance Binary Packages (`src/fmt/ue2pkg.{h,c}`)

### 64-Byte Package Header

| Offset | Type | Field |
|---|---|---|
| `0x00` | `u32` | Signature `0x9E2A83C1` |
| `0x04` | `u16` | Package version (`129` in SWAT 4 / Stetchkov) |
| `0x06` | `u16` | Licensee version (`27`) |
| `0x08` | `u32` | Package flags |
| `0x0C` | `u32` | Name count (`name_count`) |
| `0x10` | `u32` | Name table offset (`0x40`) |
| `0x14` | `u32` | Export count |
| `0x18` | `u32` | Export table offset |
| `0x1C` | `u32` | Import count |
| `0x20` | `u32` | Import table offset |
| `0x24` | `u8[16]` | Package GUID |
| `0x34` | `u32` | Generation count (`u32[2]` export/name pairs follow) |

### `FCompactIndex` Encoding

- Byte 0: bit 7 (`0x80`) = sign, bit 6 (`0x40`) = continuation, bits 5..0 = bits 0..5.
- Bytes 1..4 (while prior continuation bit was set): bit 7 (`0x80`) = continuation,
  bits 6..0 = next 7 bits (up to 35 value bits).

### Name, Import, and Export Tables

- **Name entry:** `FCompactIndex slen`, `char[slen]` NUL-terminated ASCII name, `u32 flags`.
- **Import entry:** `FCompactIndex class_pkg`, `FCompactIndex class_name`, `i32 outer_idx`, `FCompactIndex object_name`.
- **Export entry:** `FCompactIndex class_idx` (`< 0` import, `> 0` export, `0` = Class), `FCompactIndex super_idx`, `i32 outer_idx`, `FCompactIndex object_name`, `u32 object_flags`, `FCompactIndex serial_size`, and (when `serial_size > 0`) `FCompactIndex serial_offset`.

### Vengeance Export Prefix & UE2 Tagged Properties

In packages with `licensee >= 25`, serialized non-Class exports without
`RF_HasStack` (`0x02000000`) start at `serial_offset` with a 12-byte prefix
(`u32[3] = {3, 0, 1}`), followed by UE2 Tagged Properties until name `"None"`:

- `FCompactIndex prop_name`: `"None"` terminates the property block.
- `u8 info`: `type = info & 0x0F`, `size_code = (info >> 4) & 0x07`, `arr_or_bool = (info & 0x80) != 0`.
- When `type == 10` (`StructProperty`), `FCompactIndex struct_name` precedes size.
- `size_code`: `0->1`, `1->2`, `2->4`, `3->12`, `4->16`, `5->u8`, `6->u16`, `7->u32`.
- When `type == 3` (`BoolProperty`), the boolean value is `(info & 0x80) != 0` and 0 payload bytes follow.
- Otherwise when `(info & 0x80) != 0`, a 1-, 2-, or 4-byte UE2 array index precedes the `size`-byte payload (`<0x80` = 1B, `0x80..0xBF` = 2B, `0xC0..0xFF` = 4B).

### Export Body Payloads (`USound`, `UPalette`, `UTexture`, `Shader` wrappers)

- **`USound` (`.uax`):** After `"None"`, `FCompactIndex sound_type`, `u32 end_offset`,
  `FCompactIndex wav_bytes`, and `wav_bytes` of standard `RIFF....WAVE` PCM data
  decoded via `swat3_fmt_load_wav`.
- **Material Wrappers (`Shader`, `FinalBlend`, `Combiner`, `Tex*`):** `swat4_ue2_load_texture`
  follows `Diffuse`, `Material`, `Material1`, or `FallbackMaterial` `ObjectProperty`
  references (up to 4 hops) down to the underlying `Texture` export.
- **`UPalette` (`.utx`):** After `"None"`, `FCompactIndex count` (`<= 256`) and
  `count * 4` RGBA bytes.
- **`UTexture` (`.utx`):** Properties provide `Format`, `USize`, `VSize`, `Palette`,
  and `bMasked`. After `"None"` lies `FCompactIndex mip_count`. Each Vengeance `FMipmap`
  consists of a 12-byte `(3, 0, 1)` prefix + `u32 lazy_hdr_off` + `u8 0x00`, followed at
  `lazy_hdr_off` by `u32 end_offset`, `FCompactIndex mip_bytes`, raw mip data, and
  `u32 width`, `u32 height`, `u8 u_bits`, `u8 v_bits`.
- **Supported Texture Formats:**
  - `0` (`P8`): 8-bit palette indices into `UPalette` (index `0` transparent when `bMasked`).
  - `3` (`DXT1`): 8-byte S3TC blocks (opaque 4-stop or 1-bit punch-through alpha).
  - `4` (`RGB8`), `5` (`RGBA8` stored little-endian `B,G,R,A`), `9` (`L8`).
  - `7` (`DXT3`), `8` (`DXT5`): 16-byte alpha + color S3TC blocks.
  - `12` (`V8U8`), `13` (`BC5`/`3Dc`): 2-channel signed/block normal maps expanded to RGBA.

## Verification

```sh
export TMPDIR=/srv/storage/tmp
export SWAT4_TEST_GAMEDATA=/srv/storage/games/swat4-gold
ctest --test-dir build -R '^swat4_fmt' --output-on-failure
```
