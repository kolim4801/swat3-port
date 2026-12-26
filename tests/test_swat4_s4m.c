/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "fmt/swat4_s4m.h"
#include "render/raster3d.h"
#include "sa/sa.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { \
  fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; \
} } while (0)

struct mem_buf {
  uint8_t *d;
  size_t len, cap;
};

static void mb_grow(struct mem_buf *b, size_t add)
{
  if (b->len + add <= b->cap) return;
  size_t nc = b->cap ? b->cap * 2u : 256u;
  while (nc < b->len + add) nc *= 2u;
  uint8_t *nd = realloc(b->d, nc);
  if (nd) { b->d = nd; b->cap = nc; }
}
static void mb_push(struct mem_buf *b, const void *src, size_t n)
{
  mb_grow(b, n);
  if (b->d && n > 0) { memcpy(b->d + b->len, src, n); b->len += n; }
}
static void mb_u8(struct mem_buf *b, uint8_t v) { mb_push(b, &v, 1u); }
static void mb_u16(struct mem_buf *b, uint16_t v)
{
  uint8_t t[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
  mb_push(b, t, 2u);
}
static void mb_u32(struct mem_buf *b, uint32_t v)
{
  uint8_t t[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
  mb_push(b, t, 4u);
}
static void mb_f32(struct mem_buf *b, float f)
{
  uint32_t u = 0; memcpy(&u, &f, 4u);
  mb_u32(b, u);
}
static void mb_patch32(struct mem_buf *b, size_t off, uint32_t v)
{
  b->d[off + 0] = (uint8_t)v;
  b->d[off + 1] = (uint8_t)(v >> 8);
  b->d[off + 2] = (uint8_t)(v >> 16);
  b->d[off + 3] = (uint8_t)(v >> 24);
}
static void mb_ci(struct mem_buf *b, int32_t v)
{
  uint8_t neg = v < 0 ? 0x80u : 0u;
  uint32_t u = (uint32_t)(v < 0 ? -v : v);
  uint8_t b0 = (uint8_t)(neg | (u & 0x3fu));
  u >>= 6;
  if (u) b0 |= 0x40u;
  mb_u8(b, b0);
  while (u) {
    uint8_t bx = (uint8_t)(u & 0x7fu);
    u >>= 7;
    if (u) bx |= 0x80u;
    mb_u8(b, bx);
  }
}
static void mb_vprefix(struct mem_buf *b, uint32_t a, uint32_t x, uint32_t c)
{
  mb_u32(b, a); mb_u32(b, x); mb_u32(b, c);
}
static void mb_stack_prefix(struct mem_buf *b)
{
  for (int i = 0; i < 48; i++) mb_u8(b, 0u);
  mb_ci(b, 0); mb_ci(b, 0); mb_ci(b, 0); mb_ci(b, 0);
  for (int i = 0; i < 5; i++) mb_u8(b, 0u);
  mb_ci(b, -1);
  mb_u32(b, 0u);
}

static void prop_vec3(struct mem_buf *b, int32_t name_idx, int32_t vec_name,
                      float x, float y, float z)
{
  mb_ci(b, name_idx);
  mb_u8(b, 0x3au); /* size_code=3 (12B), type=10 (Struct) */
  mb_ci(b, vec_name);
  mb_f32(b, x); mb_f32(b, y); mb_f32(b, z);
}
static void prop_rot(struct mem_buf *b, int32_t name_idx, int32_t rot_name,
                     int32_t p, int32_t y, int32_t r)
{
  mb_ci(b, name_idx);
  mb_u8(b, 0x3au);
  mb_ci(b, rot_name);
  mb_u32(b, (uint32_t)p); mb_u32(b, (uint32_t)y); mb_u32(b, (uint32_t)r);
}
static void prop_obj_name(struct mem_buf *b, int32_t name_idx, uint8_t tp, int32_t ref)
{
  struct mem_buf t = {0};
  mb_ci(&t, ref);
  mb_ci(b, name_idx);
  mb_u8(b, (uint8_t)(0x50u | (tp & 0x0fu)));
  mb_u8(b, (uint8_t)t.len);
  mb_push(b, t.d, t.len);
  free(t.d);
}
static void prop_int(struct mem_buf *b, int32_t name_idx, int32_t v)
{
  mb_ci(b, name_idx);
  mb_u8(b, 0x22u);
  mb_u32(b, (uint32_t)v);
}

static int write_file_bytes(const char *path, const void *d, size_t n)
{
  FILE *f = fopen(path, "wb");
  if (!f) return -1;
  size_t w = n ? fwrite(d, 1, n, f) : 0u;
  return fclose(f) || w != n ? -1 : 0;
}

static void build_synth_usx(struct mem_buf *b)
{
  const char *names[] = { "None", "Engine", "StaticMesh", "PropBox" };
  for (int i = 0; i < 64; i++) mb_u8(b, 0u);
  size_t noff = b->len;
  for (int i = 0; i < 4; i++) {
    int32_t sl = (int32_t)(strlen(names[i]) + 1u);
    mb_ci(b, sl); mb_push(b, names[i], (size_t)sl); mb_u32(b, 0u);
  }
  size_t ioff = b->len;
  mb_ci(b, 1); mb_ci(b, 0); mb_u32(b, 0u); mb_ci(b, 2); /* StaticMesh (-1) */

  size_t soff = b->len;
  mb_vprefix(b, 3u, 0u, 1u);
  mb_ci(b, 0); /* None */
  /* UPrimitive FBox (25B) + FSphere (16B) */
  mb_f32(b, -16.f); mb_f32(b, -16.f); mb_f32(b, 0.f);
  mb_f32(b, 16.f); mb_f32(b, 16.f); mb_f32(b, 32.f); mb_u8(b, 1u);
  for (int i = 0; i < 4; i++) mb_f32(b, 0.f);
  mb_vprefix(b, 3u, 2u, 1u);
  mb_ci(b, 1); /* 1 section */
  mb_u32(b, 0u); mb_u16(b, 0u); mb_u16(b, 0u); mb_u16(b, 3u); mb_u16(b, 0u); mb_u16(b, 2u);
  for (int i = 0; i < 25; i++) mb_u8(b, 0u);
  mb_vprefix(b, 3u, 0u, 1u);
  mb_ci(b, 4); /* 4 verts */
  const float verts[4][6] = {
    { -16.f, -16.f, 32.f, 0.f, 0.f, 1.f },
    {  16.f, -16.f, 32.f, 0.f, 0.f, 1.f },
    {  16.f,  16.f, 32.f, 0.f, 0.f, 1.f },
    { -16.f,  16.f, 32.f, 0.f, 0.f, 1.f }
  };
  for (int i = 0; i < 4; i++)
    for (int k = 0; k < 6; k++) mb_f32(b, verts[i][k]);
  mb_u32(b, 1u);
  mb_ci(b, 0); /* 0 tangents */
  mb_ci(b, 0); mb_u32(b, 1u); /* color */
  mb_ci(b, 0); mb_u32(b, 1u); /* alpha */
  mb_ci(b, 1); mb_ci(b, 4); /* 1 UV set, 4 UVs */
  for (int i = 0; i < 4; i++) { mb_f32(b, (float)(i & 1)); mb_f32(b, (float)(i >> 1)); }
  mb_u32(b, 0u); mb_u32(b, 1u);
  mb_ci(b, 6); /* 6 indices = 2 tris */
  mb_u16(b, 0); mb_u16(b, 1); mb_u16(b, 2);
  mb_u16(b, 0); mb_u16(b, 2); mb_u16(b, 3);
  size_t ssz = b->len - soff;

  size_t eoff = b->len;
  mb_ci(b, -1); mb_ci(b, 0); mb_u32(b, 0u); mb_ci(b, 3);
  mb_u32(b, 0x000f0004u); mb_ci(b, (int32_t)ssz); mb_ci(b, (int32_t)soff);

  mb_patch32(b, 0u, SWAT4_UE2_MAGIC);
  mb_patch32(b, 4u, 129u | (27u << 16));
  mb_patch32(b, 12u, 4u); mb_patch32(b, 16u, (uint32_t)noff);
  mb_patch32(b, 20u, 1u); mb_patch32(b, 24u, (uint32_t)eoff);
  mb_patch32(b, 28u, 1u); mb_patch32(b, 32u, (uint32_t)ioff);
}

static void build_synth_s4m(struct mem_buf *b)
{
  enum {
    N_NONE, N_ENGINE, N_MODELCLS, N_PSCLS, N_DOORCLS, N_SMACLS, N_ESCLS, N_ERCLS,
    N_SMCLS, N_TESTSM, N_PROPBOX, N_VEC, N_ROT, N_LOC, N_ROTP, N_SMPROP,
    N_SPGRP, N_ARCHPROP, N_ARCHNAME, N_CHANCE, N_MIN, N_MAX, N_COUNT, N_IRANGE,
    N_GRPA, N_ARCH1, N_M1, N_PS0, N_D0, N_SMA0, N_ES0, N_ER0, N_PS1, N_ENTRYTYPE
  };
  const char *names[] = {
    "None", "Engine", "Model", "SwatPlayerStart", "FoodWall_Standard_Door",
    "StaticMeshActor", "EnemySpawner", "EnemyRoster",
    "StaticMesh", "Test_sm", "PropBox", "Vector", "Rotator",
    "Location", "Rotation", "StaticMesh", "SpawnerGroup", "Archetypes", "Archetype",
    "Chance", "Min", "Max", "Count", "IntegerRange",
    "GroupA", "SynthEnemy", "Model1", "PS0", "Door0", "SMA0", "ES0", "ER0",
    "PS1", "EntryType"
  };
  for (int i = 0; i < 64; i++) mb_u8(b, 0u);
  size_t noff = b->len;
  for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
    int32_t sl = (int32_t)(strlen(names[i]) + 1u);
    mb_ci(b, sl); mb_push(b, names[i], (size_t)sl); mb_u32(b, 0u);
  }
  /* Imports: -1=Model, -2=SwatPlayerStart, -3=Door, -4=StaticMeshActor, -5=EnemySpawner, -6=EnemyRoster, -7=Test_sm(Package), -8=Test_sm.PropBox(StaticMesh) */
  size_t ioff = b->len;
  const int32_t cls_names[6] = { N_MODELCLS, N_PSCLS, N_DOORCLS, N_SMACLS, N_ESCLS, N_ERCLS };
  for (int i = 0; i < 6; i++) {
    mb_ci(b, N_ENGINE); mb_ci(b, N_NONE); mb_u32(b, 0u); mb_ci(b, cls_names[i]);
  }
  mb_ci(b, N_ENGINE); mb_ci(b, N_NONE); mb_u32(b, 0u); mb_ci(b, N_TESTSM); /* -7 */
  mb_ci(b, N_ENGINE); mb_ci(b, N_SMCLS); mb_u32(b, -7); mb_ci(b, N_PROPBOX); /* -8 */

  struct mem_buf ed = {0};
  uint32_t e_off[7] = {0}, e_sz[7] = {0};

  /* Exp 0: Model1 (2 zones z=0 & z=1, 3 solid nodes + 1 PF_Portal node!) */
  e_off[0] = (uint32_t)(b->len + ed.len);
  mb_vprefix(&ed, 3u, 0u, 1u);
  mb_ci(&ed, N_NONE);
  for (int i = 0; i < 41; i++) mb_u8(&ed, 0u);
  mb_vprefix(&ed, 3u, 0u, 5u);
  mb_ci(&ed, 2); /* 2 vectors */
  mb_f32(&ed, 1.f); mb_f32(&ed, 0.f); mb_f32(&ed, 0.f);
  mb_f32(&ed, 0.f); mb_f32(&ed, 1.f); mb_f32(&ed, 0.f);
  mb_ci(&ed, 10); /* 10 points (z0 floor + back wall + z1 floor + portal mid) */
  const float pts[10][3] = {
    { -200.f, -200.f, 0.f }, { 0.f, -200.f, 0.f }, { 0.f, 200.f, 0.f }, { -200.f, 200.f, 0.f },
    { 200.f, -200.f, 0.f }, { 200.f, 200.f, 0.f },
    { 0.f, -200.f, 128.f }, { 0.f, 200.f, 128.f },
    { 200.f, -200.f, 128.f }, { 200.f, 200.f, 128.f }
  };
  for (int i = 0; i < 10; i++) for (int k = 0; k < 3; k++) mb_f32(&ed, pts[i][k]);
  mb_ci(&ed, 4); /* 4 nodes */
  const uint8_t nz0[4] = { 0, 1, 1, 0 }, nz1[4] = { 0, 1, 1, 1 };
  for (int n = 0; n < 4; n++) {
    mb_vprefix(&ed, 3u, 2u, 2u);
    mb_f32(&ed, n == 3 ? 1.f : 0.f); mb_f32(&ed, 0.f); mb_f32(&ed, n == 3 ? 0.f : 1.f); mb_f32(&ed, 0.f);
    for (int k = 0; k < 9; k++) mb_u8(&ed, 0u);
    mb_ci(&ed, n * 4); mb_ci(&ed, n);
    for (int k = 0; k < 5; k++) mb_ci(&ed, -1);
    for (int k = 0; k < 32; k++) mb_u8(&ed, 0u);
    mb_u8(&ed, nz0[n]); mb_u8(&ed, nz1[n]); mb_u8(&ed, 4u);
    for (int k = 35; k < 56; k++) mb_u8(&ed, 0u);
  }
  mb_ci(&ed, 4); /* 4 surfs */
  const uint32_t sflags[4] = { 0u, 0u, 0u, 0x04000000u };
  for (int s = 0; s < 4; s++) {
    mb_vprefix(&ed, 3u, 1u, 1u);
    mb_ci(&ed, 0); mb_u32(&ed, sflags[s]);
    mb_ci(&ed, 0); mb_ci(&ed, 1); mb_ci(&ed, 0); mb_ci(&ed, 1); mb_ci(&ed, -1); mb_ci(&ed, -1);
    for (int k = 0; k < 20; k++) mb_u8(&ed, 0u);
  }
  mb_ci(&ed, 16); /* 16 verts */
  const uint16_t vidx[16] = { 0,1,2,3, 1,4,5,2, 4,8,9,5, 1,2,7,6 };
  for (int v = 0; v < 16; v++) { mb_ci(&ed, vidx[v]); mb_ci(&ed, -1); }
  e_sz[0] = (uint32_t)(b->len + ed.len) - e_off[0];

  /* Exp 1: Secondary SwatPlayerStart, exported before the primary. */
  e_off[1] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_vec3(&ed, N_LOC, N_VEC, 120.f, 0.f, 64.f);
  prop_rot(&ed, N_ROTP, N_ROT, 0, 0, 0);
  mb_ci(&ed, N_ENTRYTYPE);
  mb_u8(&ed, SWAT4_PROP_BYTE);
  mb_u8(&ed, 1u);
  mb_ci(&ed, N_NONE);
  e_sz[1] = (uint32_t)(b->len + ed.len) - e_off[1];

  /* Exp 2: Door (0, 0, 64) */
  e_off[2] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_vec3(&ed, N_LOC, N_VEC, 0.f, 0.f, 64.f);
  prop_rot(&ed, N_ROTP, N_ROT, 0, 16384, 0);
  mb_ci(&ed, N_NONE);
  e_sz[2] = (uint32_t)(b->len + ed.len) - e_off[2];

  /* Exp 3: StaticMeshActor (Test_sm.PropBox at 80, 0, 0) */
  e_off[3] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_obj_name(&ed, N_SMPROP, SWAT4_PROP_OBJECT, -8);
  prop_vec3(&ed, N_LOC, N_VEC, 80.f, 0.f, 0.f);
  mb_ci(&ed, N_NONE);
  e_sz[3] = (uint32_t)(b->len + ed.len) - e_off[3];

  /* Exp 4: EnemySpawner (GroupA at 120, 0, 64) */
  e_off[4] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_vec3(&ed, N_LOC, N_VEC, 120.f, 0.f, 64.f);
  prop_obj_name(&ed, N_SPGRP, SWAT4_PROP_NAME, N_GRPA);
  mb_ci(&ed, N_NONE);
  e_sz[4] = (uint32_t)(b->len + ed.len) - e_off[4];

  /* Exp 5: EnemyRoster (GroupA -> SynthEnemy 100%) */
  e_off[5] = (uint32_t)(b->len + ed.len);
  mb_vprefix(&ed, 3u, 0u, 1u);
  prop_obj_name(&ed, N_SPGRP, SWAT4_PROP_NAME, N_GRPA);
  {
    struct mem_buf cb = {0};
    prop_int(&cb, N_MIN, 1);
    prop_int(&cb, N_MAX, 2);
    mb_ci(&cb, N_NONE);
    mb_ci(&ed, N_COUNT);
    mb_u8(&ed, 0x5au);
    mb_ci(&ed, N_IRANGE);
    mb_u8(&ed, (uint8_t)cb.len);
    mb_push(&ed, cb.d, cb.len);
    free(cb.d);

    struct mem_buf ab = {0};
    mb_ci(&ab, 1);
    prop_int(&ab, N_CHANCE, 100);
    prop_obj_name(&ab, N_ARCHNAME, SWAT4_PROP_NAME, N_ARCH1);
    mb_ci(&ab, N_NONE);
    mb_ci(&ed, N_ARCHPROP);
    mb_u8(&ed, 0x59u); /* size_code=5 (u8 len), type=9 (Array) */
    mb_u8(&ed, (uint8_t)ab.len);
    mb_push(&ed, ab.d, ab.len);
    free(ab.d);
  }
  mb_ci(&ed, N_NONE);
  e_sz[5] = (uint32_t)(b->len + ed.len) - e_off[5];

  /* Exp 6: Primary SwatPlayerStart with the default EntryType omitted. */
  e_off[6] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_vec3(&ed, N_LOC, N_VEC, -120.f, 0.f, 64.f);
  mb_ci(&ed, N_NONE);
  e_sz[6] = (uint32_t)(b->len + ed.len) - e_off[6];

  mb_push(b, ed.d, ed.len);
  free(ed.d);

  size_t exp_off = b->len;
  const int32_t cls_refs[7] = { -1, -2, -3, -4, -5, -6, -2 };
  const int32_t nrefs[7] = { N_M1, N_PS1, N_D0, N_SMA0, N_ES0, N_ER0, N_PS0 };
  const uint32_t flags[7] = {
    0x00070001u, 0x02070001u, 0x02070001u, 0x02070001u, 0x02070001u, 0x00070001u, 0x02070001u
  };
  for (int i = 0; i < 7; i++) {
    mb_ci(b, cls_refs[i]); mb_ci(b, 0); mb_u32(b, 0u); mb_ci(b, nrefs[i]);
    mb_u32(b, flags[i]); mb_ci(b, (int32_t)e_sz[i]); mb_ci(b, (int32_t)e_off[i]);
  }
  mb_patch32(b, 0u, SWAT4_UE2_MAGIC);
  mb_patch32(b, 4u, 129u | (27u << 16));
  mb_patch32(b, 12u, (uint32_t)(sizeof names / sizeof names[0]));
  mb_patch32(b, 16u, (uint32_t)noff);
  mb_patch32(b, 20u, 7u);  mb_patch32(b, 24u, (uint32_t)exp_off);
  mb_patch32(b, 28u, 8u);  mb_patch32(b, 32u, (uint32_t)ioff);
}

static void prop_f32(struct mem_buf *b, int32_t name_idx, float v)
{
  mb_ci(b, name_idx);
  mb_u8(b, 0x24u); /* size_code=2 (4B), type=4 (Float) */
  mb_f32(b, v);
}
static void prop_u8_val(struct mem_buf *b, int32_t name_idx, uint8_t v)
{
  mb_ci(b, name_idx);
  mb_u8(b, 0x01u); /* size_code=0 (1B), type=1 (Byte) */
  mb_u8(b, v);
}

static void build_synth_lit_s4m(struct mem_buf *b)
{
  enum {
    NL_NONE, NL_ENGINE, NL_MODELCLS, NL_PSCLS, NL_LIGHTCLS, NL_ZONECLS,
    NL_SMACLS, NL_SMICLS, NL_SMCLS, NL_TESTSM, NL_PROPBOX,
    NL_VEC, NL_ROT, NL_LOC, NL_ROTP, NL_SMPROP, NL_SMIPROP,
    NL_LBRIGHT, NL_LRAD, NL_AMBBRIGHT,
    NL_M1, NL_PS0, NL_L0, NL_Z0, NL_SMA0, NL_SMI0
  };
  const char *names[] = {
    "None", "Engine", "Model", "SwatPlayerStart", "Light", "ZoneInfo",
    "StaticMeshActor", "StaticMeshInstance", "StaticMesh", "Test_sm", "PropBox",
    "Vector", "Rotator", "Location", "Rotation", "StaticMesh", "StaticMeshInstance",
    "LightBrightness", "LightRadius", "AmbientBrightness",
    "Model1", "PS0", "Light0", "Zone0", "SMA0", "SMI0"
  };
  for (int i = 0; i < 64; i++) mb_u8(b, 0u);
  size_t noff = b->len;
  for (int i = 0; i < 26; i++) {
    int32_t sl = (int32_t)(strlen(names[i]) + 1u);
    mb_ci(b, sl); mb_push(b, names[i], (size_t)sl); mb_u32(b, 0u);
  }
  size_t ioff = b->len;
  const int32_t cls_names[6] = {
    NL_MODELCLS, NL_PSCLS, NL_LIGHTCLS, NL_ZONECLS, NL_SMACLS, NL_SMICLS
  };
  for (int i = 0; i < 6; i++) {
    mb_ci(b, NL_ENGINE); mb_ci(b, NL_NONE); mb_u32(b, 0u); mb_ci(b, cls_names[i]);
  }
  mb_ci(b, NL_ENGINE); mb_ci(b, NL_NONE); mb_u32(b, 0u); mb_ci(b, NL_TESTSM); /* -7 */
  mb_ci(b, NL_ENGINE); mb_ci(b, NL_SMCLS); mb_u32(b, -7); mb_ci(b, NL_PROPBOX); /* -8 */

  struct mem_buf ed = {0};
  uint32_t e_off[6] = {0}, e_sz[6] = {0};

  /* Exp 0: Model1 — lit floor (x=-200..0), solid opaque wall at x=0 (z=0..180),
   * and occluded floor behind the wall (x=0..200). */
  e_off[0] = (uint32_t)(b->len + ed.len);
  mb_vprefix(&ed, 3u, 0u, 1u);
  mb_ci(&ed, NL_NONE);
  for (int i = 0; i < 41; i++) mb_u8(&ed, 0u);
  mb_vprefix(&ed, 3u, 0u, 5u);
  mb_ci(&ed, 2);
  mb_f32(&ed, 1.f); mb_f32(&ed, 0.f); mb_f32(&ed, 0.f);
  mb_f32(&ed, 0.f); mb_f32(&ed, 1.f); mb_f32(&ed, 0.f);
  mb_ci(&ed, 8);
  const float pts[8][3] = {
    { -200.f, -200.f, 0.f }, { 0.f, -200.f, 0.f }, { 0.f, 200.f, 0.f }, { -200.f, 200.f, 0.f },
    { 200.f, -200.f, 0.f }, { 200.f, 200.f, 0.f },
    { 0.f, -200.f, 180.f }, { 0.f, 200.f, 180.f }
  };
  for (int i = 0; i < 8; i++) for (int k = 0; k < 3; k++) mb_f32(&ed, pts[i][k]);
  mb_ci(&ed, 3); /* 3 solid nodes: floor_lit, floor_shadow, solid_wall */
  for (int n = 0; n < 3; n++) {
    mb_vprefix(&ed, 3u, 2u, 2u);
    mb_f32(&ed, n == 2 ? -1.f : 0.f); mb_f32(&ed, 0.f); mb_f32(&ed, n == 2 ? 0.f : 1.f); mb_f32(&ed, 0.f);
    for (int k = 0; k < 9; k++) mb_u8(&ed, 0u);
    mb_ci(&ed, n * 4); mb_ci(&ed, n);
    for (int k = 0; k < 5; k++) mb_ci(&ed, -1);
    for (int k = 0; k < 32; k++) mb_u8(&ed, 0u);
    mb_u8(&ed, 0u); mb_u8(&ed, 0u); mb_u8(&ed, 4u);
    for (int k = 35; k < 56; k++) mb_u8(&ed, 0u);
  }
  mb_ci(&ed, 3);
  for (int s = 0; s < 3; s++) {
    mb_vprefix(&ed, 3u, 1u, 1u);
    mb_ci(&ed, 0); mb_u32(&ed, 0u);
    mb_ci(&ed, 0); mb_ci(&ed, 1); mb_ci(&ed, 0); mb_ci(&ed, 1); mb_ci(&ed, -1); mb_ci(&ed, -1);
    for (int k = 0; k < 20; k++) mb_u8(&ed, 0u);
  }
  mb_ci(&ed, 12);
  /* Winding in UE2->S3: (0,1,2,3) and (1,4,5,2) give +Y floor normal! */
  const uint16_t vidx[12] = { 0,1,2,3, 1,4,5,2, 1,2,7,6 };
  for (int v = 0; v < 12; v++) { mb_ci(&ed, vidx[v]); mb_ci(&ed, -1); }
  e_sz[0] = (uint32_t)(b->len + ed.len) - e_off[0];

  /* Exp 1: SwatPlayerStart (-100, 0, 64) */
  e_off[1] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_vec3(&ed, NL_LOC, NL_VEC, -100.f, 0.f, 64.f);
  mb_ci(&ed, NL_NONE);
  e_sz[1] = (uint32_t)(b->len + ed.len) - e_off[1];

  /* Exp 2: Bright Light at (-80, 0, 90) — blocked from x > 0 floor by solid wall at x=0! */
  e_off[2] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_vec3(&ed, NL_LOC, NL_VEC, -80.f, 0.f, 90.f);
  prop_f32(&ed, NL_LBRIGHT, 160.f);
  prop_f32(&ed, NL_LRAD, 32.f);
  mb_ci(&ed, NL_NONE);
  e_sz[2] = (uint32_t)(b->len + ed.len) - e_off[2];

  /* Exp 3: Dark ZoneInfo (AmbientBrightness = 8) */
  e_off[3] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_u8_val(&ed, NL_AMBBRIGHT, 8u);
  mb_ci(&ed, NL_NONE);
  e_sz[3] = (uint32_t)(b->len + ed.len) - e_off[3];

  /* Exp 4: StaticMeshActor referencing SMI0 (exp 6 -> ref +6) */
  e_off[4] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_obj_name(&ed, NL_SMPROP, SWAT4_PROP_OBJECT, -8);
  prop_obj_name(&ed, NL_SMIPROP, SWAT4_PROP_OBJECT, 6);
  prop_vec3(&ed, NL_LOC, NL_VEC, 120.f, 0.f, 0.f);
  mb_ci(&ed, NL_NONE);
  e_sz[4] = (uint32_t)(b->len + ed.len) - e_off[4];

  /* Exp 5 (1-based ref 6): StaticMeshInstance with 4 baked FColor vertices */
  e_off[5] = (uint32_t)(b->len + ed.len);
  mb_vprefix(&ed, 3u, 0u, 1u);
  mb_ci(&ed, NL_NONE);
  mb_vprefix(&ed, 3u, 2u, 5u);
  mb_ci(&ed, 4); /* 4 vertices matching PropBox */
  /* B, G, R, A: bright warm (R=112, G=90, B=40) */
  for (int k = 0; k < 4; k++) {
    mb_u8(&ed, 40u); mb_u8(&ed, 90u); mb_u8(&ed, 112u); mb_u8(&ed, 255u);
  }
  mb_u32(&ed, 2u);
  e_sz[5] = (uint32_t)(b->len + ed.len) - e_off[5];

  mb_push(b, ed.d, ed.len);
  free(ed.d);

  size_t exp_off = b->len;
  const int32_t cls_refs[6] = { -1, -2, -3, -4, -5, -6 };
  const int32_t nrefs[6] = { NL_M1, NL_PS0, NL_L0, NL_Z0, NL_SMA0, NL_SMI0 };
  const uint32_t flags[6] = {
    0x00070001u, 0x02070001u, 0x02070001u, 0x02070001u, 0x02070001u, 0x00070001u
  };
  for (int i = 0; i < 6; i++) {
    mb_ci(b, cls_refs[i]); mb_ci(b, 0); mb_u32(b, 0u); mb_ci(b, nrefs[i]);
    mb_u32(b, flags[i]); mb_ci(b, (int32_t)e_sz[i]); mb_ci(b, (int32_t)e_off[i]);
  }
  mb_patch32(b, 0u, SWAT4_UE2_MAGIC);
  mb_patch32(b, 4u, 129u | (27u << 16));
  mb_patch32(b, 12u, 26u); mb_patch32(b, 16u, (uint32_t)noff);
  mb_patch32(b, 20u, 6u);  mb_patch32(b, 24u, (uint32_t)exp_off);
  mb_patch32(b, 28u, 8u);  mb_patch32(b, 32u, (uint32_t)ioff);
}

static int poly_mean_lmap(const struct swat3_scn_poly *p)
{
  if (!p || !p->lightmap_rgb || !p->lmap_w || !p->lmap_h)
    return -1;
  size_t n = (size_t)p->lmap_w * p->lmap_h;
  uint64_t s = 0;
  for (size_t i = 0; i < n * 3u; i++)
    s += p->lightmap_rgb[i];
  return (int)(s / (n * 3u));
}

static int test_synthetic_s4m(void)
{
  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/srv/storage/tmp";
  char root[256], cdir[280], cs[300], cm[300], cu[300];
  CHECK(snprintf(root, sizeof root, "%s/s4s4m-XXXXXX", tmp) < (int)sizeof root && mkdtemp(root));
  snprintf(cdir, sizeof cdir, "%s/Content", root);
  snprintf(cs, sizeof cs, "%s/System", cdir);
  snprintf(cm, sizeof cm, "%s/Maps", cdir);
  snprintf(cu, sizeof cu, "%s/StaticMeshes", cdir);
  CHECK(!mkdir(cdir, 0700) && !mkdir(cs, 0700) && !mkdir(cm, 0700) && !mkdir(cu, 0700));

  const struct { const char *name; const char *body; } inis[] = {
    { "DefSwatGUIState.ini", "[SwatGame.SwatGUIConfig]\r\nMissionName=\"SP-Synth\"\r\nFriendlyName=\"Synth Level\"\r\n" },
    { "SwatMissions.ini", "[SP-Synth]\r\nMapName=SP-Synth\r\n" },
    { "MissionObjectives.ini", "[SP-Synth]\r\nObjectiveName=ObjA\r\nObjectiveClass=SwatObjectives.Do_Special\r\n" },
    { "ObjectiveSpecs.ini", "[ObjA]\r\nIsPrimaryObjective=true\r\n" },
    { "ObjectiveSpecs.int", "[ObjA]\r\nDescription=Synth Objective\r\n" },
    { "Leadership.ini", "[SwatGame.Procedures]\r\nProcedureClass=class'SwatProcedures.Procedure_CompleteMission'\r\n[SwatProcedures.Procedure_CompleteMission]\r\nBonus=40\r\nIsABonus=True\r\n" },
    { "EnemyArchetypes.ini", "[SynthEnemy]\r\nMorale=(Min=0.25,Max=0.50)\r\nAggressiveChance=0.5\r\nPrimaryWeapon=(Weapon=\"SwatEquipment.MP5\",Chance=100)\r\n" },
    { "HostageArchetypes.ini", "" }
  };
  char p[360];
  for (size_t i = 0; i < sizeof inis / sizeof inis[0]; i++) {
    snprintf(p, sizeof p, "%s/%s", cs, inis[i].name);
    CHECK(!write_file_bytes(p, inis[i].body, strlen(inis[i].body)));
  }

  struct mem_buf usx = {0}, s4m = {0};
  build_synth_usx(&usx);
  snprintf(p, sizeof p, "%s/Test_sm.usx", cu);
  CHECK(!write_file_bytes(p, usx.d, usx.len));
  free(usx.d);

  build_synth_s4m(&s4m);
  snprintf(p, sizeof p, "%s/SP-Synth.s4m", cm);
  CHECK(!write_file_bytes(p, s4m.d, s4m.len));
  free(s4m.d);

  struct swat4_catalog cat = {0};
  CHECK(swat4_catalog_load(root, &cat) == 0);
  const struct swat4_mission_info *mi = swat4_catalog_find_mission(&cat, "SP-Synth");
  CHECK(mi != NULL);

  struct swat4_s4m_mission m = {0};
  CHECK(swat4_s4m_load_mission(root, mi, 1, &m) == 0);
  CHECK(m.scn.npolys == 5u && m.scn.nsubmodels == 1u);
  CHECK(m.nentrypoints == 2u && m.ndoors == 1u && m.nspawners == 1u &&
        m.nrosters == 1u && m.narchetypes == 1u);
  CHECK(strcmp(m.entrypoints[0].label, "PS0") == 0);
  CHECK(strcmp(m.entrypoints[1].label, "PS1") == 0);
  CHECK(strcmp(m.archetypes[0].primary_weapon, "SwatEquipment.MP5") == 0);

  struct swat3_sa_world *sa = calloc(1, sizeof *sa);
  CHECK(sa != NULL);
  swat3_sa_build_from_scn(sa, &m.scn);
  CHECK(sa->ncells == 2 && sa->nportals >= 1);
  free(sa);

  struct swat3_canvas canvas = {0};
  CHECK(swat3_canvas_init(&canvas, 160u, 120u) == 0);
  swat3_canvas_clear(&canvas, 0x101820ffu);
  struct swat3_tex_cache *tc = calloc(1, sizeof *tc);
  CHECK(tc != NULL);
  swat3_tex_cache_init(tc, NULL);
  struct swat3_camera cam = {
    .pos = { m.entrypoints[0].pos.x, m.entrypoints[0].pos.y + 60.0f, m.entrypoints[0].pos.z },
    .yaw_rad = m.entrypoints[0].yaw_rad,
    .pitch_rad = -0.15f,
    .fov_y_deg = 65.0f
  };
  swat3_canvas_draw_scn(&canvas, &cam, &m.scn, NULL, 0, tc);
  int drawn = 0;
  for (size_t i = 0; i < 160u * 120u; i++) {
    if (canvas.zb[i] > 0.0f) drawn++;
  }
  CHECK(drawn >= 200);
  swat3_tex_cache_free(tc);
  free(tc);
  swat3_canvas_free(&canvas);

  swat4_s4m_free_mission(&m);

  /* Verify 2D baked lightmap + shadow wall occlusion + StaticMeshInstance colors */
  struct mem_buf lit_s4m = {0};
  build_synth_lit_s4m(&lit_s4m);
  snprintf(p, sizeof p, "%s/SP-Synth.s4m", cm);
  CHECK(!write_file_bytes(p, lit_s4m.d, lit_s4m.len));
  free(lit_s4m.d);

  struct swat4_s4m_mission mlit = {0};
  CHECK(swat4_s4m_load_mission(root, mi, 1, &mlit) == 0);
  CHECK(mlit.scn.lightmap_data != NULL && mlit.scn.npolys == 5u);
  int lit_floor_lum = poly_mean_lmap(&mlit.scn.polys[0]);
  int occ_floor_lum = poly_mean_lmap(&mlit.scn.polys[1]);
  CHECK(lit_floor_lum > 95 && occ_floor_lum >= 16 && occ_floor_lum < 48);
  CHECK(lit_floor_lum > occ_floor_lum + 55);
  /* StaticMeshInstance warm color (R > G > B) decoded onto PropBox tris */
  uint32_t sm_c = mlit.scn.corner_rgba[mlit.scn.polys[3].first_corner];
  unsigned sm_r = (sm_c >> 24) & 0xffu, sm_g = (sm_c >> 16) & 0xffu, sm_b = (sm_c >> 8) & 0xffu;
  CHECK(sm_r > 180u && sm_r > sm_g && sm_g > sm_b + 30u);
  swat4_s4m_free_mission(&mlit);

  swat4_catalog_free(&cat);

  snprintf(p, sizeof p, "%s/SP-Synth.s4m", cm); unlink(p);
  snprintf(p, sizeof p, "%s/Test_sm.usx", cu); unlink(p);
  for (size_t i = 0; i < sizeof inis / sizeof inis[0]; i++) {
    snprintf(p, sizeof p, "%s/%s", cs, inis[i].name); unlink(p);
  }
  rmdir(cu); rmdir(cm); rmdir(cs); rmdir(cdir); rmdir(root);
  return 0;
}

static int test_owner_corpus(void)
{
  const char *root = getenv("SWAT4_TEST_GAMEDATA");
  if (!root || !*root) {
    struct stat st;
    if (stat("/srv/storage/games/swat4-gold/Content/System/SwatMissions.ini", &st) == 0)
      root = "/srv/storage/games/swat4-gold";
    else
      return 77;
  }

  struct swat4_catalog cat = {0};
  CHECK(swat4_catalog_load(root, &cat) == 0);
  CHECK(cat.nmissions == 21u);

  struct swat3_sa_world *sa = calloc(1, sizeof *sa);
  struct swat3_tex_cache *tc = calloc(1, sizeof *tc);
  struct swat3_canvas canvas = {0};
  CHECK(sa && tc && swat3_canvas_init(&canvas, 320u, 240u) == 0);
  swat3_tex_cache_init(tc, NULL);

  for (size_t i = 0; i < cat.nmissions; i++) {
    const struct swat4_mission_info *mi = &cat.missions[i];
    int render_sm = (strcasecmp(mi->map_name, "SP-Training") == 0 ||
                     strcasecmp(mi->map_name, "SP-FoodWall") == 0 ||
                     strcasecmp(mi->map_name, "SP-DNA") == 0 ||
                     strcasecmp(mi->map_name, "SP-Arcade") == 0);
    struct swat4_s4m_mission m = {0};
    CHECK(swat4_s4m_load_mission(root, mi, render_sm, &m) == 0);
    swat3_sa_build_from_scn(sa, &m.scn);
    CHECK(m.scn.npolys >= 50u && m.scn.nverts >= 100u && m.scn.lightmap_data != NULL);
    CHECK(m.nentrypoints >= 1u && m.ndoors >= 1u && sa->ncells >= 1);
    if (mi->campaign != SWAT4_CAMPAIGN_TRAINING)
      CHECK(m.nspawners >= 4u && m.nrosters >= 1u && m.nobjectives >= 2u);

    if (render_sm) {
      swat3_canvas_clear(&canvas, 0x101820ffu);
      struct swat3_camera cam = {
        .pos = { m.entrypoints[0].pos.x, m.entrypoints[0].pos.y + 60.0f, m.entrypoints[0].pos.z },
        .yaw_rad = m.entrypoints[0].yaw_rad,
        .pitch_rad = 0.0f,
        .fov_y_deg = 65.0f
      };
      swat3_canvas_draw_scn(&canvas, &cam, &m.scn, NULL, 0, tc);
      int nonbg = 0;
      for (size_t p = 0; p < 320u * 240u; p++) {
        if (canvas.zb[p] > 0.0f) nonbg++;
      }
      CHECK(nonbg >= 500);
    }
    swat4_s4m_free_mission(&m);
  }

  swat3_tex_cache_free(tc);
  swat3_canvas_free(&canvas);
  free(tc);
  free(sa);
  swat4_catalog_free(&cat);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "--owner") == 0)
    return test_owner_corpus();
  return test_synthetic_s4m();
}
