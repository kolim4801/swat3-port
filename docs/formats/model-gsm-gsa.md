# Format Specification — `.gsm` Models and `.gsa` Animations (FMT-5)

## Overview
3D characters (`SWATDATA/Characters/**/*.GSM`) and weapons/tactical items (`SWATDATA/Items/**/*.GSM`) use the `GSM` (`v0x0405`) skeletal/rigid mesh container; animations (`*.GSA`) use the `GSA` (`v0x0402`) bone keyframe container.

## `.gsm` Binary Layout (little-endian)
1. **Header:** 16-byte format GUID (`72 f6 63 1e 5e 47 d2 11 87 99 00 20 af e6 36 ee`), `u16 version` (`0x0405`), `u32 flags`, `u16 root_name_len`, `char root_name[root_name_len]`.
2. **Skeleton (`u32 nbones`):** Each bone stores `u16 name_len`, `char name[name_len]`, `i16 parent_idx` (`-1` for root), `f32 pos[3]`, `f32 quat[4]` (`x, y, z, w`), `u16 bone_meta`.
3. **Rigid Bone Vertex Ranges:** Sequence of 8-byte entries `(u16 bone_id, u16 start_vert, u32 vert_count)` while `bone_id < nbones`; skinned meshes terminate the table with a sentinel entry `bone_id == 0xeeee` carrying `(start_vert, blended_count)`.
4. **Rigid 3D Positions:** `u16 npos_rigid`, followed by `npos_rigid * 12` bytes of bone-local `f32 x, y, z`.
5. **Blended Skin Weights:** `u16 nblend`, `u32 blend_byte_len`, followed by `blend_byte_len` bytes (`nblend` records of `u16 nweights` + `nweights * (u16 rigid_pos_idx, f32 weight)`). Total model vertices `npos = npos_rigid + nblend`.
6. **UV Coordinates:** `u16 nuvs`, followed by `nuvs * 8` bytes of `f32 u, v`.
7. **Mesh Corners:** `u16 ncorners`, followed by `ncorners * 8` bytes of `(u16 uv_idx, u16 pos_idx, u16 nrm_idx, u16 flags)`.
8. **Triangles:** `u16 ntris`, followed by `ntris * 8` bytes of `(u16 c0, u16 c1, u16 c2, u16 tri_flags)`.
9. **Material Triangle Groups:** `u16 nmat_groups`, followed by `nmat_groups * 8` bytes of `(u16 mat_id, u16 start_tri, u32 tri_count)`.
10. **Vertex-Triangle Adjacency:** `u32 total_adj_u16s`, `u16 nlists`, followed by `nlists` variable-length lists (`u16 deg`, `deg * u16 tri_idx`).
11. **Material & Texture Table:** `u16 nmats`, followed for each material by two `u16`-length-prefixed strings (`diffuse_path`, `env_path`; diffuse basenames resolve via VFS `.bmp`), material shading parameters, and named attachment grip points (`Grip1`..`Grip3`).
