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

## Vengeance `.s4m` Level & `.usx` StaticMesh Geometry (`SWAT4-3`, `src/fmt/swat4_s4m.{h,c}`)

### `AActor` `RF_HasStack` (`0x02000000`) Header

Serialized level actors (`ZoneInfo`, `SwatPlayerStart`, `SwatOfficerStart`,
`StaticMeshActor`, `EnemySpawner`, `HostageSpawner`, `SwatDoor` subclasses) set
`object_flags & 0x02000000`. Before UE2 Tagged Properties, their export payload
begins with:

- `48` bytes: Vengeance object prefix `(3, 0, 1)` + `FStateFrame` prefix `(3, 0, 1)` + frame state/probe mask/latent action
- `4` × `FCompactIndex` (`Offset`, state node/object refs)
- `5` zero bytes, `1` × `FCompactIndex` (`-1`), and `4` zero bytes

### Coordinate Conversion (`SwatPawn.ini` -> `swat3port`)

- UE2 uses `Z`-up with standing `2 * CollisionHeight = 128.0` UU and eye height `112.0` UU; `swat3port` uses `Y`-up with `70.0"` standing height (`SWAT4_UU_TO_INCHES = 70.0 / 128.0`).
- `(x_s3, y_s3, z_s3) = (x_ue * S, z_ue * S, y_ue * S)`. Swapping `Y` and `Z` flips winding, so polygon vertex corners are emitted in reverse order.
- UE2 `Rotator (Pitch, Yaw, Roll)` scales `65536` units per full turn (`yaw_rad = Yaw * 2*pi / 65536`, matching `swat3_camera` `+X -> +Z`).

### World `UModel` BSP Binary Layout

After properties (`"None"`), the largest `Model` export in each `.s4m` holds:

1. `UPrimitive`: `FBox` (`25`B) + `FSphere` (`16`B).
2. `12`-byte header `(3, 0, 5)`.
3. `Vectors`: `FCompactIndex nvec`, `nvec * FVector` (`12`B).
4. `Points`: `FCompactIndex npts`, `npts * FVector` (`12`B).
5. `Nodes`: `FCompactIndex nnodes`, each `FBspNode` = `12`B `(3,2,2)` + `FPlane` (`16`B) + `u64 ZoneMask` + `u8 NodeFlags` + `7` × `FCompactIndex` (`iVertPool`, `iSurf`, `iBack`, `iFront`, `iPlane`, `iCollisionBound`, `iRenderBound`) + `56`B tail (`iZone[0]` at `+32`, `iZone[1]` at `+33`, `NumVertices` at `+34`).
6. `Surfs`: `FCompactIndex nsurfs`, each `FBspSurf` = `12`B `(3,1,1)` + `FCompactIndex Material` + `u32 PolyFlags` + `6` × `FCompactIndex` (`pBase`, `vNormal`, `vTextureU`, `vTextureV`, `iBrushPoly`, `Actor`) + `FPlane` (`16`B) + `f32 LightMapScale`. `PolyFlags & 0x04000000` (`PF_Portal`) marks zone portal planes when `iZone[0] != iZone[1]`.
7. `Verts`: `FCompactIndex nverts`, each `FVert` = `2` × `FCompactIndex` (`pVertex`, `iSide`).

### `.usx` `StaticMesh` Binary Layout

After properties (`Materials` array -> section material names):

1. `UPrimitive` (`41`B) + `12`B `(3, 2, 1)` + `FCompactIndex nsec` + `nsec * 14`B section descriptors (`u32 flags, u16 first_index, u16 min_v, u16 max_v, u16 unk, u16 num_faces`) + `25`B internal `FBox`.
2. `VertexStream`: `12`B `(3, 0, 1)` + `FCompactIndex nverts` + `nverts * 24`B (`FVector pos, FVector normal`) + `u32 revision`.
3. `TangentStream`: `FCompactIndex ntangents` (`0` or `nverts`) + `ntangents * 24`B.
4. `ColorStream` & `AlphaStream`: `FCompactIndex n` + `n * 4`B + `u32 revision` each.
5. `UVStreams`: `FCompactIndex nsets` + per set `(FCompactIndex nuvs + nuvs * 8B + u32 coord_idx + u32 revision)`.
6. `FRawIndexBuffer`: `FCompactIndex nindices` + `nindices * u16`.

### `StaticMeshInstance` Vertex Lighting & `.s4m` BSP Ray-Cast Lightmap Baker (`src/fmt/swat4_s4m.c`)

- **`StaticMeshInstance` (`(3, 2, 5)` prefix):** Each placed `StaticMeshActor` references a per-instance export carrying Irrational Games' raytraced vertex `ColorStream` (`nverts * 4`B `B,G,R,A` in `MODULATE2X` scale where `128` = `1.0x` diffuse). `decode_smi_colors` maps those colors into `out->scn.corner_rgba` so indoor/outdoor props preserve baked cyan/sodium/sconce bounce and occlusion.
- **Level Light & Zone Collectors:** `collect_lights_and_zones` walks `Light`, `SpotLight`, `Sunlight` (or `LightEffect == 20` `LE_Sunlight`), and `ZoneInfo` exports, converting UE2 `LightHue`/`LightSaturation`/`LightBrightness`/`LightRadius`/`LightCone` and zone `AmbientBrightness`/`AmbientHue`/`AmbientSaturation` into linear RGB emitters.
- **Spatial-Grid Shadow Raycaster & `lightmap_rgb` Baker:** `bake_s4_lighting` indexes static world triangles in a `32x32` XZ spatial grid (`s4_occluder_grid`), traces shadow rays across point, spotlight, and full-scene-diagonal sun emitters with exact 3D closest-point-on-triangle sample clamping (`closest_pt_on_tri`), steps `tex_w`/`tex_h` so `lmap_w x lmap_h <= 64x64` covers the full polygon UV span, applies a `3x3` tent penumbra filter, and packs RGB8 patches into `out->scn.lightmap_data`.

## `.ukx` `SkeletalMesh`, `AttachCoords` Sockets & `MeshAnimation` Mocap (`src/fmt/swat4_ukx.{h,c}`)

### `USkeletalMesh` (`MeshVersion = 2`)

- **Materials & Lazy Geometry Arrays:** After `UPrimitive` (`41`B) and `9`B header lies `FCompactIndex nmaterials` (`ObjectProperty` refs resolved via `swat4_ue2_resolve_material_name`), followed by `RefSkeleton` (`FMeshBone`: `FCompactIndex name`, `u32 flags`, `FQuat orientation`, `FVector position`, `f32 length`, `FVector size`, `i32 num_children`, `i32 parent_index`) and four contiguous `TLazyArray` blocks validated by exact byte-stride checks (`Points` `12`B, `Wedges` `10`B, `Faces` `8`B, `Influences` `8`B).
- **`AttachCoords` Socket Alignment:** Parses authored `AttachAliases` (`GripRhand`, `GripRhandSG`, `GripBack`, `HeadGear`) `AttachBone` + `FCoords` (`Origin`, `XAxis`, `YAxis`, `ZAxis`) tables so 3rd-person `.usx` weapons (`SWATgear_sm.usx`) and `SWATkevlarHelmetGoggles` lock onto posed `Bip01` hands and heads without floating offsets.

### `UMeshAnimation` (`AnimVersion = 0`, `SWATMaleAnimation.ukx`)

- **`RefBones` & `Moves` (`MotionChunk` + `AnalogTrack`):** Each `MeshAnimation` export (`SWATmovement`, `SWATaimPoses`, `SWATfidgets`, `SWATaction`, `SwatHostage`) serializes `RefBones` followed by per-sequence `MotionChunk` headers and per-bone `AnalogTrack` keyframe arrays (`Flags`, `KeyQuat` `16`B, `KeyPos` `12`B, `KeyTime` `4`B) plus `FMeshAnimSeq` metadata (`Name`, `Groups`, `StartFrame`, `NumFrames`, `Rate`).
- **Upper/Lower Body Mocap Blending:** `swat4_ukx_pose_mocap_gsm` evaluates distance-synchronized lower-body locomotion (`sWalkFWD_stealth`, `sWalkFWD_dynamic`, directional strafes/backsteps, `cWalkFWD_stealth`, `sWalkFWDlimp`) and welds weapon-specific upper-body stances (`LowReady_*`, `AimCenter_M4`/`SMG`/`UMP`/`SG`/`HG`/`MG`, `cAimCenter_*`, `sCuffSP`, `sGetCuffedMP`, `cComply`) at `Bip01_Spine` with quaternion NLERP.

## Equipment, Less-Lethal Arsenal & Leadership RoE (`SWAT4-4`, `src/sim/swat4_equip.{h,c}`)

- **Equipment Catalogs:** `Content/System/SwatEquipment.ini` and
  `ContentExpansion/System/SwatEquipment.ini` declare `[SwatEquipment.*]`,
  `[SwatDesignerEquipment.*]`, and `[SwatProtectiveEquipment.*]` sections with
  multi-value `PlayerAmmoOption=`, `EnemyUsesAmmo=`, `MagazineSize=`, `Range=` (converted
  from UU via `70 / 128`), `ZoomedFOV=`, `RecoilMagnitude=`, and less-lethal stun durations.
- **Extended Snapshot-Safe Utilities & State:** `struct swat3_kit` reuses its 2 padding bytes
  as `stingers` (`0..16`) and `wedges` (bits `0..6`: `0..16`, bit `7` `0x80`: `AmmoBandolier`),
  and `struct swat3_sim_snapshot` appends the 20-byte `struct swat4_sim_state` (`team_cmd[2]`,
  `team_target_xz[2][2]`, `hold_cmd[3]`, `hold_target_xz[2]`, `sniper_state`, `roe_unauth`,
  `flags`) within the 96 KiB lockstep budget (`<= 98304` B). `SWAT3_DOOR_WEDGED` (`bit 5`)
  blocks manual/AI opening until cleared by `SWAT3_UTIL_TOOLKIT` (refunding 1 wedge),
  `SWAT3_UTIL_SEMTEX`, or breaching shotgun.
- **100-Point Leadership Evaluation:** `swat4_score_evaluate` evaluates `[SwatGame.Procedures]`
  and `[SwatProcedures.Procedure_*]` rules from `Leadership.ini` across the four difficulty
  thresholds (`Easy=0`, `Normal=50`, `Hard=75`, `Elite=95`), tracking non-lethal
  `unauth_force` (low nibble of `roe_unauth`) and `unauth_deadly_force` (high nibble).

## Audio, UE2 Textures, Teams, Sierra Overwatch & 56-Mission Integration (`SWAT4-5`)

- **Ogg Vorbis & `.uax` Radio (`src/fmt/ogg.c`, `src/sa/audio.{h,c}`):**
  `swat3_audio_mount_swat4` indexes `Speakers.ini`, `Conversations.ini`, `SoundEffects.ini`,
  and `SoundEffectsConfig.int` (base + `ContentExpansion`) into `s4_specs[]` / `s4_dialog`,
  loading `.ogg` voice streams via `swat3_fmt_load_ogg` (`libvorbisfile` when present on
  target, OggS/Vorbis framing fallback for static cross-builds) and `.uax` `USound` WAV
  cues via `ue2pkg`, emitting `"Speaker: Caption"` subtitles via `swat3_audio_caption`.
- **UE2 Texture Cache (`src/render/raster3d.{h,c}`):** `swat3_tex_cache_set_swat4` resolves
  both `Package.Texture` names and bare `.s4m` BSP/StaticMesh material names through the active
  map's `.s4m` exports/import chain into bounded LRU `.utx` packages (`<= 8` open).
- **Teams, Stetchkov Go-Code, Sierra Sniper & Unified Career (`src/sim/sim.{h,c}`, `src/ai/ai.c`):**
  `swat3_sim_mount_swat4` is opt-in (`--swat4 <dir>`, `[paths] swat4_gamedata`, or
  `SWAT4_GAMEDATA`) so standalone SWAT 3 and Field Pack careers remain unchanged when absent.
  When mounted alongside SWAT 3 + Field Packs, `swat3_sim_career_count` exposes the full
  56-mission unified career (`28` SWAT 3 + `8` Field Packs + `13` SWAT 4 + `7` Stetchkov) plus
  unlisted `SP-Training`; `swat4_sim_issue_team_command`, `swat4_sim_execute_go_code`,
  `swat4_sim_configure_sniper`/`engage`, and floor-cell 10-player co-op run across `.s4m` maps.

## Verification

```sh
export TMPDIR=/srv/storage/tmp
export SWAT3_TEST_GAMEDATA=/root/.local/share/swat3port/gamedata
export SWAT4_TEST_GAMEDATA=/srv/storage/games/swat4-gold
ctest --test-dir build -R '^swat4_(fmt|s4m|equip|sim)' --output-on-failure
```
