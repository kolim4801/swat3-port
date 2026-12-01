# Format Specification — `.gsm` Models and `.gsa` Animations (FMT-5)

## Overview
3D characters (`SWATDATA/Characters/**/*.GSM`) and weapons/tactical items (`SWATDATA/Items/**/*.GSM`) use the `GSM` (`v0x0405`) skeletal/rigid mesh container; animations (`*.GSA`) use the `GSA` (`v0x0402`) bone keyframe container.

## `.gsm` Binary Layout (little-endian)
1. **Header:** 16-byte format GUID, `u16 version` (`0x0405`), `u16 skeleton_count`, `u16 skeleton_id`, `u16 root_name_len`, then root name bytes.
2. **Skeleton (`u16 nbones`):** Each bone stores `u16 bone_id`, `u16 name_len`, name bytes, `i16 parent_idx` (`-1` for root), `f32 pos[3]`, `f32 quat[4]` (`x, y, z, w`). The old reader consumed the next ID as trailing metadata; this happened to align sequential single-skeleton owner files, but is not a general layout specification.
3. **Rigid Bone Vertex Ranges:** Sequence of 8-byte entries `(u16 bone_id, u16 start_vert, u32 vert_count)` while `bone_id < nbones`; skinned meshes terminate the table with a sentinel entry `bone_id == 0xeeee` carrying `(start_vert, blended_count)`.
4. **Rigid 3D Positions:** `u16 npos_rigid`, followed by `npos_rigid * 12` bytes of bone-local `f32 x, y, z`.
5. **Blended Skin Weights:** `u16 nblend`, `u32 blend_byte_len`, followed by `blend_byte_len` bytes (`nblend` records of `u16 nweights` + `nweights * (u16 rigid_pos_idx, f32 weight)`). Total model vertices `npos = npos_rigid + nblend`.
6. **UV Coordinates:** `u16 nuvs`, followed by `nuvs * 8` bytes of `f32 u, v`.
7. **Mesh Corners:** `u16 ncorners`, followed by `ncorners * 8` bytes of `(u16 uv_idx, u16 pos_idx, u16 nrm_idx, u16 flags)`.
8. **Triangles:** `u16 ntris`, followed by `ntris * 8` bytes of `(u16 c0, u16 c1, u16 c2, u16 tri_flags)`.
9. **Material Triangle Groups:** `u16 nmat_groups`, followed by `nmat_groups * 8` bytes of `(u16 mat_id, u16 start_tri, u32 tri_count)`.
10. **Vertex-Triangle Adjacency:** `u32 total_adj_u16s`, `u16 nlists`, followed by `nlists` variable-length lists (`u16 deg`, `deg * u16 tri_idx`).
11. **Textures:** `u16 ntextures`, then each `u16 path_length`, path bytes and two terminator bytes **outside** that length (confirmed on the owner's M4/officer assets). There is no second environment-path string.
12. **Materials:** separate count and material records: ID, length-prefixed name, map count, pairs of map-type/texture-ID, then 59 bytes of shading properties. Map type 1 selects diffuse texture. Materials and textures are not interchangeable indices.

## Authority and verified corrections (2026-11-17)

[furrycat's GSM format documentation](https://swat3.furrycat.net/gsm/gsm.html)
is the published format authority; no community implementation was imported.
The GOG probes confirm separate texture/material tables. Left-handed rotations
require conjugation for our column-vector matrices. Reconstructed characters
are Y-up; the old world renderer incorrectly used Z as height.

The previous 16-texture limit truncated the officer's 19-entry table. Capacity
is now 64 and diffuse material references resolve through the full table.
The reader supports the owner's sequential, parent-first single-skeleton layout;
unsupported IDs/hierarchies are rejected. Material opacity requires further work.

## GSA playback (2026-11-18)

[furrycat's animation tooling documentation](https://swat3.furrycat.net/gsm/gsmhacking.html)
describes animation events (`sound`, `itemsound`) and skeleton classes. The
linked dedicated GSA page remains unavailable. The layout below was independently
checked using private C probes on the owner's files, without importing any tool
implementation or original code. All **855 GSA files / 14,123 frames** in the
owner's Swatdata.res decode with exact end-of-stream consumption.

- Header: 16-byte magic, little-endian version `0x0401` or `0x0402`, two opaque
  bytes, `u16 fps`, two opaque bytes, then the GSM-style skeleton table. The
  tested files have one skeleton. SWT/TAC/BF1 classes have 52/37/34 bones.
- After the final bone: `u16 0xffff`, `u16 animated_count`, that many `u16` bone
  IDs, then `u16 frame_count`. A zero animated count selects every bone.
- Each frame: float position[3], orientation quaternion[4], root position[3],
  then one float XYZW quaternion[4] for each animated bone, in track order.
- Version 4.2 appends `u16 event_count` to each frame, then length-prefixed
  event strings (`u16 length`, bytes including the observed NUL terminator).
  Version 4.1 omits the entire event section. Events are validated/skipped;
  animation-linked sound dispatch remains open.

GSM now retains named bones, parent/local bind transforms, bone-local rigid
vertices, vertex ownership and blend weights. Skinning recomputes rigid
positions from the evaluated bone hierarchy before evaluating blended vertices.
Shared bind meshes remain immutable. GSA playback overlays only named tracks,
interpolating normalized quaternions along the short arc; endpoints clamp for
one-shot clips and wrap for loops. Frame orientation applies at the root.
Frame translation is left to deterministic locomotion; local root bob is visual.
GSM local offsets preserve model proportions when applying animation rotations.

The UI selects idle/walk from presentation position history, overlays rifle aim
using pitch, plays handcuff motion for nearby restraint orders, and selects
compliance, secured and death clips where available. It uses sim ticks for time,
without writing to the sim or consuming its RNG. Tests assert exact bind-pose
reconstruction, interpolation, weighted skinning, track isolation, visible
walk/aim/cuff frame differences and unchanged replay digests. Missing installs
still run synthetic decoder/skinning checks before reporting the integration skip.

## Grip tables and transitions (seventh pass, 2026-11-18)

Private C11 probes of the owner's models establish two consecutive tables after
materials: item grips, then character grippers. Each has a little-endian `u16`
count and records of `u16 name_length`, name bytes, twelve floats (three basis
vectors and origin), then a `u16` parent bone. The three current character meshes
have zero grips and three grippers; the M4 has two grips and zero grippers. The
officer's Grip1 binds to right hand bone 28, Grip2 to left hand bone 9, and Grip3
to spine bone 1. These are metadata observations, not original code.

The reader retains bounded tables and validates names, finite transforms, bone
indices and complete suffix consumption. Retail `.gsm` item `grips[]` store
pre-inverted item-bone → grip transforms. `swat3_gsm_attach_preinverted`
composes the evaluated character gripper, the stored item grip and the inverse
item bind bone in that order. Character `grippers[]` use forward transforms.
`shared/presentation/v1/gear/*.gsm` and forward callers use grip → item-bone
transforms with `swat3_gsm_attach`, which inverts the complete bind-space grip.
Both paths leave mesh assets immutable and output character model-space
vertices. World rendering retains the character's placement origin and bounds.
Owner-data tests check visible held weapon pixels, changes between walk and aim
poses, and M4 proximity to the aimed hand.

Class `*_data.dat` Transitions tables provide a default duration and exact
clip-pair overrides. The presentation layer blends supported state transitions
at fixed-tick elapsed times, with shortest-arc normalized quaternion blending.
Synthetic rendered tests cover the switch boundary, exact duration deadline,
same-tick redraw and unchanged sim hashes. Original scheduling, interrupted
blends, aim transitions, takeout/putaway, holstered items, reload link/unlink
events, per-NPC loadouts/skins and animation-linked sounds remain open. Static
table durations and these regressions do not establish original visual timing.

## 12-class animation catalog & bounded LRU GSA cache (`PAR-G11`)

Clean-room parsing covers all 12 character skeleton classes (`BF1`, `BG1`,
`BG2`, `BG3`, `FH1`, `FH2`, `KID`, `MH1`, `MH2`, `PRH`, `SWT`, `TAC`) from
`swatdata/data/classes/<cls>_data.dat` plus `mod<cls>_data.dat` overlays, loading
`Transitions`, `InventoryItems`, `Animations` (region `full`/`lower`/`upper`,
next-clip chaining), and `StateTable` using case-insensitive lookups.
`SKINS.DAT` prefixes (`lod0` / `id`) and skeleton bone counts (`52` SWT, `40`
KID, `37` BG*/MH*/TAC, `34` BF1/FH*/PRH) resolve each active character mesh to
its class, while meshes lacking a loaded matching skeleton fall back to the
core 3-role tables.

Decodability across all 821 authored class `.GSA` files is backed by a fixed
128-slot / 8 MiB LRU cache owned by `struct swat3_sim->anim_cat` outside
snapshots and replay hashes, protecting the 8 most recently accessed lookups
during multi-clip blend and upper-body sampling and caching missing entries.
Contextual clip selection chooses directional deaths (`Die_{F,B,L,R}`,
`CDie_*`, `Hide_*_Die`, with safe lay-down fallback for `KID`), flash shock
(`Flashock_*`), CS gas (`Overcome_*`), hit flinches (`Hit_0..3`/`CHit_*`),
hiding (`Hide_Closet`/`Hide_Cabinet`), one-shot `Comply` -> looping
`Comply_Base_0` chaining, secured (`Secure_Base_0`), officer cuffing, crouched
locomotion without double squishing, wounded walk (`Move_F_Slow_W`), fast vs
slow locomotion, and weapon-specific aim/reload overlays over `lower` bases.
