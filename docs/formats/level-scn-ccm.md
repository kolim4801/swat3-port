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
| `0x40` | `u32` | Cell/lightmap directory offset |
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

## Lightmap tail (2026-11-18 owner-corpus probe)

Correction: header `0x3c` counts 24-byte light/surface links; it is NOT an
additional entity count. Header `0x0c` is the complete entity count. Header
`0x44` is not the number of lightmap payload blocks. Each model header's word
7 (`+0x1c`) gives that model's block count.

Header `0x40` points immediately after the last entity record, beyond the
world and submodel geometry lumps. Skip `header[0x3c] * 24` link bytes there.
Then, for each model
(world followed by submodels), read one 28-byte record per polygon followed
by that model's payload blocks. Record fields: u16 atlas position, two unused
bytes, u32 byte offset within block, u16 block index, i16 atlas page, then
four f32 atlas UV scale/bias values. Each block is u32 byte length, u32 atlas
page count, then length bytes. Offset zero denotes no baked map; nonzero
offsets address tightly packed row-major RGB8 (`lmap_w * lmap_h * 3`).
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
Each entity stores `u32 num_kv`, `i32 model_idx` (`0` = `worldspawn`, `-1` = point entity, `>= 1` = submodel index), followed by `num_kv` pairs of `(u16 key_len, u16 val_len, char key[key_len], char val[val_len])` (lengths include NUL). Key classes: `worldspawn`, `cell`, `func_portal`, `Door`, `swt_start`, `char_start`, `waypointnode`, `threatnode`, `soundent`, `light`, `light_spot`, `light_ambient`, `Trigger`.
