# Format Specification — `.scn` and `.ccm` Mission Levels (FMT-4)

## Overview
Compiled 3D mission scenes (`Scenes.res/*.scn` and `Missions/*.zip:mission/*.scn`) use the `NCSM` (`0x4d53434e`, version `0x0000010d`) binary container storing static world polygons, BSP planes/nodes, 3D vertices, indexed texture coordinates, moving brush submodels (doors/fans), binary key-value entities (including the `cell` and `func_portal` Spatial Awareness graph), and lightmaps.

## Coordinate System
Inch-scale 3D coordinates `(X, Y, Z)` where **`+Y` is vertical UP** (e.g., 7-foot doors span `Y = 0 .. 84`; 1st floor `Y ≈ 0..128`, 2nd floor `Y ≈ 136..240`, 3rd floor/attic `Y ≈ 250..320`) and `(X, Z)` is the horizontal floor plane.

## Header Layout (`0x00 .. 0xBF`, 192 bytes, little-endian)
| Offset | Type | Meaning |
|---|---|---|
| `0x00` | `char[4]` | Magic `"NCSM"` (`0x4d53434e`) |
| `0x04` | `u32` | Format version (`0x0000010d`) |
| `0x08` | `u32` | Payload byte span |
| `0x0C` | `u32` | Complete entity count |
| `0x14` | `u32` | World `BSPModel` start (`0x98`) |
| `0x18` | `u32` | World `BSPModel` byte length (`geom_len`; ends at `0x98 + geom_len`) |
| `0x1C` | `u32` | Submodel lump offset (`sub_off`) |
| `0x20` | `u32` | Submodel lump byte length (`sub_len`; `sub_off + sub_len == ent_off`) |
| `0x28` | `u32` | Entity table offset (`ent_off`) |
| `0x30` | `u32` | Primary entity count (`nent_a`) |
| `0x3C` | `u32` | Light/surface link count (not entities) |
| `0x40` | `u32` | Light/surface link table and lightmap directory offset |
| `0x44` | `u32` | Auxiliary count; not the world lightmap block count |
| `0x98..0xBF` | `u32[10]` | World `BSPModel` 40-byte header (`[1]=nverts`, `[2]=nuvs`, `[3]=ncorners`, `[4]=nplanes`, `[5]=nnodes`, `[6]=npolys`, `[9]=model_byte_size`) |

## Unified `BSPModel` Stream Layout (World at `0x98` and Each Submodel at `sub_off`)
Every `BSPModel` starts with a 40-byte header (`[1]=nverts`, `[2]=nuvs`, `[3]=ncorners`, `[4]=nplanes`, `[5]=nnodes`, `[6]=npolys`, `[9]=model_byte_size`) followed immediately at `+0x28` by:
1. **Polygons (`npolys` variable-length records):**
   - `+0x00`: `char tex_name[32]` (NUL-padded basename resolved against mission/global textures).
   - `+0x20`: `f32 u_offset, v_offset`.
   - `+0x28`: `u16 surf_flags`, `u16 alpha_or_vis`.
   - `+0x2C`: `u16 lmap_w, lmap_h`.
   - `+0x30`: `u16 tex_w, tex_h`.
   - `+0x34`: `u32 first_corner` (index into the `ncorners` arrays).
   - `+0x38`: `u16 plane_idx`, `u16 num_verts`.
   - `+0x3C`: `u32 num_vcolor_styles` (`0..8`), `u32 cell_or_surf_id`, `u32 reserved`.
   - Followed immediately by `num_vcolor_styles * num_verts * 4` bytes of per-corner RGBA8 lightstyle colors.
2. **BSP Nodes (`nnodes * 16` bytes)**.
3. **Planes (`nplanes * 16` bytes):** `f32 nx, ny, nz, dist` (unit normal).
4. **3D Vertices (`nverts * 12` bytes):** `f32 x, y, z`.
5. **UV Pool (`nuvs * 8` bytes):** `f32 u, v` (normalized wrap-around texture coordinates).
6. **Corner Vertex Indices (`ncorners * 4` bytes):** `u32 vert_idx` (`0 .. nverts - 1`).
7. **Corner UV Indices (`ncorners * 4` bytes):** `u32 uv_idx` (`0 .. nuvs - 1`).

Submodels pack contiguously across `sub_off .. sub_off + sub_len`, each advancing by `hdr[9]` (`model_byte_size`). `Door` and `func_rotating` entities reference `model = 1..nsubmodels`.

## BSP nodes

The node table starts immediately after the last polygon and its lightstyle
colors. Each record contains eight little-endian `u16` words. The model's
node zero is the root. Index `0xffff` is the sentinel.

| Offset | Split node | Leaf (`+0x00 = 0xffff`) |
|---|---|---|
| `0x00` | Index into this model's plane table | Leaf sentinel |
| `0x02` | Zero in the corpus | Raw leaf word |
| `0x04` | First child node index | Polygon count |
| `0x06` | Second child node index | First polygon index, or `0xffff` for an empty leaf |
| `0x08` | Parent node index or `0xffff` for the root | Parent node index |
| `0x0a` | `0xffff` in the corpus | Cell index field or `0xffff` |
| `0x0c` | Zero in the corpus | Raw leaf word |
| `0x0e` | Zero in the corpus | Zero in the corpus |

All 28 world models and 2,269 brush models use this layout (803,255 nodes).
Their trees are stored in preorder. Each child points back to its parent,
and occupied leaves cover contiguous model-local polygon spans in order.
The reader `swat3_fmt_load_scn_bsp` retains the nodes for both model types
and checks plane and polygon bounds, forward child references and parent
links. The half-space polarity of the two child slots and the remaining
leaf words are open for PAR-D11/D12/G7.

## Compiled world cells and portals

After the corner index arrays, the compiler writes 36 bytes of texture
projection data per world polygon. A cell table follows in compiled cell
index order. World BSP header words 7 and 8 count serialized cells and
solid references. Each cell has a 76-byte header. Offsets 32 and 36
hold the counts of BSP leaf references and portal records. Leaf references
are little-endian `u16` node indices. The node must be a leaf assigned
to the corresponding cell.

Each portal has an 84-byte header followed by 12 bytes per corner.
The header has a 32-byte name, a `u32` neighbor at offset 32, a
four-float plane at offset 36, a `u32` corner count at offset 56,
and minimum and maximum XYZ bounds at offsets 60 and 72. Neighbor
`0xffff` represents a reflected surface. A record pointing to its own
cell describes an internal partition rather than a room transition.
A room-to-room passage occurs in both cells with equal bounds and
opposite plane normals. Across the installed corpus, all 1,865 such
passages have four finite, convex corners lying on the serialized plane
using `dot(normal, point) + d = 0`. The records use opposite winding
and place their outlines 0.04 inches apart along the normal. Each record's
normal points into its own room. The reader pairs their corners
and keeps the midpoint quad for the sky renderer. A missing or malformed quad leaves the room link available to
the existing Spatial Awareness graph.

The cell ends with a preorder box tree. Each box has six floats,
then two `u16` counts for child boxes and polygon references, then
its `u16` references. The next cell follows the complete tree.
The world model ends with 32 bytes per solid reference. Geometry
loading retains an owned table of reciprocal transitions and drops
the optional table as a unit if record bounds, leaf ownership or
reciprocity validation fails. The corpus contains 880 cells, 1,865
reciprocal room transitions, five internal partitions and 262 reflected-surface records across 28
scenes.

The original world and brush polygons use `dot(normal, position) + d = 0`
with the raw fourth plane field. In all 28 files, a face vertex satisfied
that equation within 0.2 inches for all 401,243 tested polygons. In 2,038
near-zero cases either sign met the tolerance. Some existing authored test scenes
store the right-hand distance instead. Sight rays and floor height queries
anchor plane equations at polygon vertices in both formats.

## Lightmap tail (2026-11-18 owner-corpus probe)

Correction: header `0x3c` counts 24-byte light/surface links; it is NOT an
additional entity count. Header `0x0c` is the complete entity count. Header
`0x44` is not the number of lightmap payload blocks. Each model header's word
7 (`+0x1c`) gives that model's block count.

Header `0x40` points immediately after the last entity record, beyond the
world and submodel geometry lumps. Skip `header[0x3c] * 24` link bytes there.
For each model (world followed by submodels), read one 28-byte record per
polygon followed by that model's payload blocks.

| Record offset | Type | Meaning |
|---|---|---|
| `0x00` | `u16` | Atlas position |
| `0x02` | 2 bytes | Unused by the RGB reader |
| `0x04` | `u32` | Byte offset within the block, with zero denoting no baked map |
| `0x08` | `u16` | Block index |
| `0x0a` | `i16` | Atlas page |
| `0x0c` | `f32[4]` | Atlas UV scale/bias |

Each block starts with a `u32` byte length and `u32` atlas page count, followed
by the declared byte payload. Mapped polygon offsets address tightly packed
row-major RGB8 rectangles (`lmap_w * lmap_h * 3`).
The final model's records and blocks end at EOF.
The page/atlas packing is not needed when sampling the polygon's RGB rectangle.
All 28 shipped scenes have blocks on the world model only. A brush with zero
blocks references the world table. If a brush declares its own blocks, its
records use that brush's table.
Local lightmap coordinates derive from texture UVs:
`(u * tex_w - u_offset) / 16`, `(v * tex_h - v_offset) / 16`.
These agree with the stored atlas transforms on all 379,756 mapped polygons
in the 28-scene corpus (including submodels); bilinear sampling
uses texel centers and clamps to the rectangle. Exact original filter/gamma
and switched light contributions remain behavioral acceptance work.

Evidence: private C header/tail probes, and read-only examination of the
original PE's record lengths and stream traversal. No original instructions
or implementation were imported. MissionA has 6,981 world surfaces and 18
world payload blocks. Its first surface is 7x4 RGB, offset 1 in block 7;
the next surface starts at 85, exactly 84 RGB bytes later.
The runtime retains one owned tail allocation (64 MiB input cap), with borrowed
polygon RGB views. The largest shipped tail is MissionE's 8,466,453 bytes.
The renderer replaces the vertex-color approximation on mapped surfaces,
modulates diffuse RGB by bilinearly filtered light RGB, and adds flashlight
illumination before modulation. It does not clamp shadow illumination to the
old 42/255 floor. Software and SDL GLES2 presentation consume the same result.

## Binary Entity Lump (`ent_off`, header `0x0c` entries)

Each record starts with `u32 num_kv` and `i32 model_idx`. Zero selects the
world model, positive IDs select one-based brush models, and `-1` denotes
an entity without a brush submodel. Then read `num_kv` pairs of
`(u16 key_len, u16 val_len, char key[key_len], char val[val_len])`, including
the terminating NULs. The scene owns the ordered pairs and their complete
encoded strings. A missing terminator is appended in memory. Lookup is
ASCII case-insensitive and returns the first matching pair, including an
empty value. A zero-byte key is retained with its value and skipped by
lookup. Names and custom classes are data.

The counts and model IDs below come from all 28 compiled scenes. Property
names were checked against the compiled pairs and the owner's Worldcraft
FGD. Related classes are listed in the [full corpus audit](parity-20261118.md#every-mission-entity-class).

| Compiled class | Count | Model ID | Representative properties and role |
|---|---:|---:|---|
| `worldspawn` | 28 | 0 | Scene-wide `flowrate`, `dynamicmusic`, `sky` |
| `cell` | 880 | −1 | Spatial Awareness room `cell_index`, `AssociatedCell`, `Multilevels`, `SoundEnvironment`, `LightLevel`, `MustCrouch` |
| `func_portal` | 1,871 | −1 | Portal geometry refers to a separate solid via `solidref_index`. Also carries `TargetName` and `spawnflags` |
| `Door` | 906 | >0 | Moving brush with rotation, timing and link properties such as `MaxAngle`, `PairedDoor`, `CloseDelay`, `OpenTarget` |
| `swt_start` | 272 | −1 | SWAT placement by `origin`, `angle`, `EntryPort`, `Position` |
| `char_start` | 4,970 | −1 | Character placement and defaults such as `Type`, `Skin`, `Weapon`, `StartingMode` |
| `waypointnode` | 5,355 | −1 | Named path point with `VisibleNodes`, `IgnoredNodes`, `StopNode`, `EscapeNode`, `CoverNode` |
| `threatnode` | 112 | −1 | Named AI threat marker with `origin`, `angle`, `TargetName` |
| `soundent` | 460 | −1 | Sound emitter with `SoundName`, `origin`, `spawnflags` |
| `light` | 5,586 | −1 | Point light with `Color`, `Enabled`, `Style`, `StartRange`, `EndRange`, `Cells` |
| `light_spot` | 2,598 | −1 | Spotlight with `HotSpot`, `Falloff`, light properties and `Target` |
| `light_ambient` | 80 | −1 | Ambient light with `Color`, `Enabled`, `Cells` |
| `Trigger` | 835 | >0 | Brush trigger with `Target`, `TriggerDelay`, `ResetDelay`, `State`, and optional dialog, sound or effect |

## CCM Cube Cell Map

The 17 core `Scenes.res` members and 11 mission ZIP members each pair a
`.ccm` with the same-stem `.scn`. The original calls the file a **Cube Cell
Map** and checks it during AI initialization. Its path validation and
waypoint diagnostics refer to cubes inside named scene cells. The original
checks the trailer at the expected offset computed from the scene's cube
grids. This makes CCM a precomputed AI navigation grid associated with the
SCN's cells. SCN geometry and BSP supply the separate geometric data.

A CCM contains consecutive 72-byte cube records starting at byte zero,
followed by the little-endian `u32` trailer `0x3925348f`. It has no header.
A standalone reader obtains the count from `(size - 4) / 72`. MissionA has
866 records, MissionE has 87,164, and the 28 files contain 631,591 in total.

| Cube offset | Type | Meaning |
|---|---|---|
| `0x00` | `u8[5][9]` | Five nine-byte data groups, beginning at `0x00`, `0x09`, `0x12`, `0x1b` and `0x24` |
| `0x2d` | `u8[7]` | Further cube data |
| `0x34` | `i16` | AI cell reference, with `-1` as the unset sentinel |
| `0x36` | `u16[3]` | Raw cube words |
| `0x3c` | `u32[3]` | Raw cube words |

`swat3_fmt_load_ccm` checks the exact record stride and trailer, then returns
a borrowed view. `swat3_ccm_get_cube` checks the requested index and decodes
the record without struct overlays or host-endian reads. The source buffer
must remain live and immutable while the view is in use. Grid dimensions
and partitioning come from the paired scene. The cube data bit meanings,
movement rules and compatibility checks against a specific scene remain
for the AI navigation follow-up.

## Verification

The asset-free `vfs_fmt` fixtures cover the CCM stride, trailer and fields,
world and brush BSP nodes, malformed references, all catalogued classes,
and world/local/shared lightmap payloads. With `SWAT3_TEST_GAMEDATA` set,
they additionally load the MissionA pair through the VFS.
`tools/parity_probe.c` accepts extracted private SCN and CCM members for
corpus checks. It compares decoded lightmap counts with the raw directory,
and entity model IDs, pair order, encoded lengths, bytes and first-match
lookup with an independent walk of the raw records. In-memory fixtures
exercise a 65,534-byte value, a key longer than 31 bytes, duplicates,
empty values and input buffer lifetime.

Across 28 GOG scenes, all 49,690 entities and 312,841 pairs matched on
x86_64 and ARM64/QEMU. The raw records include 27 repeated keys,
24 empty values and five values longer than 127 bytes, with a maximum
of 299 bytes. The requested entity allocations total 13,481,616 bytes
across the corpus (formerly 191,207,120 bytes). The largest single scene,
MissionJ, uses 1,039,263 bytes (formerly 15,211,144 bytes). These sizes cover
the entity array, pairs and strings and exclude allocator overhead.
