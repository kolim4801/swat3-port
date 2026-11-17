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
| `0x14` | `u32` | World `BSPModel` start (`0x98`) |
| `0x18` | `u32` | World `BSPModel` byte length (`geom_len`; ends at `0x98 + geom_len`) |
| `0x1C` | `u32` | Submodel lump offset (`sub_off`) |
| `0x20` | `u32` | Submodel lump byte length (`sub_len`; `sub_off + sub_len == ent_off`) |
| `0x28` | `u32` | Entity table offset (`ent_off`) |
| `0x30` | `u32` | Primary entity count (`nent_a`) |
| `0x3C` | `u32` | Secondary/light entity count (`nent_b`; total entities = `nent_a + nent_b`) |
| `0x40` | `u32` | Cell/lightmap directory offset |
| `0x44` | `u32` | Cell count (`ncells`) |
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

## Binary Entity Lump (`ent_off`, `nent_a + nent_b` entries)
Each entity stores `u32 num_kv`, `i32 model_idx` (`0` = `worldspawn`, `-1` = point entity, `>= 1` = submodel index), followed by `num_kv` pairs of `(u16 key_len, u16 val_len, char key[key_len], char val[val_len])` (lengths include NUL). Key classes: `worldspawn`, `cell`, `func_portal`, `Door`, `swt_start`, `char_start`, `waypointnode`, `threatnode`, `soundent`, `light`, `light_spot`, `light_ambient`, `Trigger`.
