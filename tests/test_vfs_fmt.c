/* SPDX-License-Identifier: GPL-3.0-or-later */
/* L1 gate: TDD suite for VFS (PKZIP store/deflate + case-insensitive lookup)
 * and FMT readers (.dat, .sse, .bmp, .tga, .scn, .gsm, .cmp, .wav). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fmt/fmt.h"
#include "vfs/vfs.h"

#define CHECK(cond) do { \
  if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    return 1; \
  } \
} while (0)

static void put_u16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_u32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void put_f32(uint8_t *p, float f) { uint32_t u; memcpy(&u, &f, 4); put_u32(p, u); }

static int test_ccm(void)
{
  uint8_t data[2 * 72 + 4] = {0};
  uint8_t *second = data + 72;
  data[0] = 0x80;
  put_u16(data + 0x34, UINT16_MAX);
  second[0x2c] = 0xaa;
  second[0x33] = 0xcc;
  put_u16(second + 0x34, 5);
  put_u16(second + 0x3a, 0x1234);
  put_u32(second + 0x44, 0x89abcdefu);
  put_u32(second + 72, 0x3925348fu);

  struct swat3_ccm map;
  struct swat3_ccm_cube cube;
  CHECK(swat3_fmt_load_ccm(data, sizeof data, &map) == 0 && map.ncubes == 2);
  CHECK(swat3_ccm_get_cube(&map, 0, &cube) == 0);
  CHECK(cube.groups[0][0] == 0x80 && cube.cell_idx == -1);
  CHECK(swat3_ccm_get_cube(&map, 1, &cube) == 0);
  CHECK(cube.groups[4][8] == 0xaa && cube.bytes_2d[6] == 0xcc);
  CHECK(cube.cell_idx == 5 && cube.words_36[2] == 0x1234 &&
        cube.words_3c[2] == 0x89abcdefu);
  CHECK(swat3_ccm_get_cube(&map, 2, &cube) != 0);
  CHECK(swat3_fmt_load_ccm(data, 3, &map) != 0);
  CHECK(swat3_fmt_load_ccm(data, sizeof data - 1, &map) != 0);
  CHECK(swat3_fmt_load_ccm(data + 1, sizeof data - 1, &map) != 0);
  data[sizeof data - 1] ^= 1u;
  CHECK(swat3_fmt_load_ccm(data, sizeof data, &map) != 0);
  CHECK(swat3_ccm_get_cube(&map, 0, &cube) != 0);
  data[sizeof data - 1] ^= 1u;
  CHECK(swat3_fmt_load_ccm(second + 72, 4, &map) == 0 && map.ncubes == 0);
  return 0;
}

static size_t put_entity_property(uint8_t *data, const char *key, const char *val)
{
  size_t key_size = strlen(key) + 1, val_size = strlen(val) + 1;
  put_u16(data, (uint16_t)key_size);
  put_u16(data + 2, (uint16_t)val_size);
  memcpy(data + 4, key, key_size);
  memcpy(data + 4 + key_size, val, val_size);
  return 4 + key_size + val_size;
}

static int test_scn_entities(void)
{
  static const struct {
    int32_t model_idx;
    const char *classname, *key, *value;
  } entities[] = {
    { 0, "worldspawn", "flowrate", "2" },
    { -1, "cell", "cell_index", "1" },
    { -1, "func_portal", "solidref_index", "2" },
    { 1, "Door", "PairedDoor", "next_door" },
    { -1, "swt_start", "EntryPort", "1" },
    { -1, "char_start", "StartingMode", "2" },
    { -1, "waypointnode", "VisibleNodes", "one two" },
    { -1, "threatnode", "TargetName", "threat" },
    { -1, "soundent", "SoundName", "ambient" },
    { -1, "light", "Cells", "entry hall" },
    { -1, "light_spot", "HotSpot", "15" },
    { -1, "light_ambient", "Color", "1 2 3" },
    { 1, "Trigger", "Target", "light" },
    { -1, "unknown", "custom", "" },
  };
  char long_value[UINT16_MAX];
  memset(long_value, 'v', sizeof long_value - 1);
  long_value[sizeof long_value - 2] = '!';
  long_value[sizeof long_value - 1] = '\0';
  const char *long_key = "LongerThanThirtyOneCharactersInTheKey";
  enum { catalog_count = sizeof entities / sizeof entities[0], extra_pairs = 30 };
  uint8_t data[sizeof long_value + 2048] = {0};
  size_t at = 0xc0;
  memcpy(data, "NCSM", 4);
  put_u32(data + 4, 0x10du);
  put_u32(data + 0x0c, catalog_count + 2);
  put_u32(data + 0x14, 0x98);
  put_u32(data + 0x18, 40);
  put_u32(data + 0x1c, (uint32_t)at);
  put_u32(data + 0x20, 40);
  put_u32(data + at + 0x24, 40);
  at += 40;
  put_u32(data + 0x28, (uint32_t)at);
  for (size_t i = 0; i < sizeof entities / sizeof entities[0]; i++) {
    put_u32(data + at, 2);
    put_u32(data + at + 4, (uint32_t)entities[i].model_idx);
    at += 8;
    at += put_entity_property(data + at, "classname", entities[i].classname);
    at += put_entity_property(data + at, entities[i].key, entities[i].value);
  }

  put_u32(data + at, extra_pairs);
  put_u32(data + at + 4, UINT32_MAX);
  at += 8;
  at += put_entity_property(data + at, "Repeated", "first");
  at += put_entity_property(data + at, "rEPEATED", "second");
  at += put_entity_property(data + at, "Empty", "");
  at += put_entity_property(data + at, "EMPTY", "ignored by lookup");
  put_u16(data + at, 6); /* zero-byte value, also exposed as an empty string */
  memcpy(data + at + 4, "bytes", 6);
  at += 10;
  put_u16(data + at, 0); /* absent key still has a stored value */
  put_u16(data + at + 2, 3);
  memcpy(data + at + 4, "x\0y", 3); /* embedded and missing terminal NUL */
  at += 7;
  for (size_t i = 6; i < extra_pairs - 1; i++)
    at += put_entity_property(data + at, "padding", "");
  at += put_entity_property(data + at, long_key, long_value);
  at += 8; /* an entity with zero pairs */
  put_u32(data + 0x40, (uint32_t)at);

  struct swat3_scn scene;
  CHECK(swat3_fmt_load_scn(data, at, &scene) == 0);
  memset(data, 0, at); /* scene keeps its own copy */
  CHECK(scene.nentities == catalog_count + 2);
  for (size_t i = 0; i < catalog_count; i++) {
    const struct swat3_scn_entity *entity = &scene.entities[i];
    CHECK(entity->model_idx == entities[i].model_idx);
    const char *classname = swat3_scn_ent_get(entity, "CLASSNAME");
    const char *value = swat3_scn_ent_get(entity, entities[i].key);
    CHECK(classname && !strcmp(classname, entities[i].classname));
    CHECK(value && !strcmp(value, entities[i].value));
  }
  const struct swat3_scn_entity *extra = &scene.entities[catalog_count];
  CHECK(extra->model_idx == -1 && extra->nkv == extra_pairs);
  CHECK(swat3_scn_ent_get(extra, "REPEATED") == extra->kv[0].val);
  CHECK(!strcmp(extra->kv[0].val, "first") && !strcmp(extra->kv[1].val, "second"));
  CHECK(swat3_scn_ent_get(extra, "empty") == extra->kv[2].val);
  CHECK(extra->kv[2].val_len == 1 && !*extra->kv[2].val);
  CHECK(swat3_scn_ent_get(extra, "bytes") == extra->kv[4].val);
  CHECK(extra->kv[4].val_len == 0 && !*extra->kv[4].val);
  CHECK(!extra->kv[5].key && extra->kv[5].val_len == 3);
  CHECK(!memcmp(extra->kv[5].val, "x\0y", 4));
  CHECK(!swat3_scn_ent_get(extra, "") && !swat3_scn_ent_get(extra, "missing"));
  const struct swat3_scn_kv *last = &extra->kv[extra_pairs - 1];
  CHECK(last->val_len == sizeof long_value);
  CHECK(swat3_scn_ent_get(extra, long_key) == last->val);
  CHECK(!memcmp(last->val, long_value, sizeof long_value));
  CHECK(!extra[1].nkv && !extra[1].kv);
  swat3_fmt_free_scn(&scene);
  return 0;
}

/* Build a minimal valid in-memory PKZIP with one STORE entry and one DEFLATE entry. */
static size_t build_test_zip(uint8_t *out)
{
  const char *n1 = "SWATDATA/Data/Global/test.dat";
  const char *d1 = "Guns\r\n{\r\n\tm4 36 1 0.09 2.5 (223,10,30)\r\n}\r\n";
  size_t nl1 = strlen(n1), dl1 = strlen(d1);

  /* Raw RFC 1951 fixed-Huffman deflate block for "HELLO SWAT3" (11 bytes) */
  /* Or uncompressed deflate block: BFINAL=1, BTYPE=00 -> byte 0x01, len=11, ~len=0xfff4 */
  const char *n2 = "Scenes/hello.txt";
  const char *plain2 = "HELLO SWAT3";
  uint8_t def2[16];
  def2[0] = 0x01; /* final, stored block inside deflate */
  put_u16(def2 + 1, 11);
  put_u16(def2 + 3, (uint16_t)~11u);
  memcpy(def2 + 5, plain2, 11);
  size_t nl2 = strlen(n2), cl2 = 16, ul2 = 11;

  size_t o = 0;
  size_t lh1 = o;
  put_u32(out + o, 0x04034b50u); put_u16(out + o + 4, 20); put_u16(out + o + 6, 0);
  put_u16(out + o + 8, 0); put_u16(out + o + 10, 0); put_u16(out + o + 12, 0);
  put_u32(out + o + 14, 0); put_u32(out + o + 18, (uint32_t)dl1); put_u32(out + o + 22, (uint32_t)dl1);
  put_u16(out + o + 26, (uint16_t)nl1); put_u16(out + o + 28, 0);
  o += 30; memcpy(out + o, n1, nl1); o += nl1; memcpy(out + o, d1, dl1); o += dl1;

  size_t lh2 = o;
  put_u32(out + o, 0x04034b50u); put_u16(out + o + 4, 20); put_u16(out + o + 6, 0);
  put_u16(out + o + 8, 8); put_u16(out + o + 10, 0); put_u16(out + o + 12, 0);
  put_u32(out + o + 14, 0); put_u32(out + o + 18, (uint32_t)cl2); put_u32(out + o + 22, (uint32_t)ul2);
  put_u16(out + o + 26, (uint16_t)nl2); put_u16(out + o + 28, 0);
  o += 30; memcpy(out + o, n2, nl2); o += nl2; memcpy(out + o, def2, cl2); o += cl2;

  size_t cd_off = o;
  /* CD 1 */
  memset(out + o, 0, 46);
  put_u32(out + o, 0x02014b50u); put_u16(out + o + 10, 0);
  put_u32(out + o + 20, (uint32_t)dl1); put_u32(out + o + 24, (uint32_t)dl1);
  put_u16(out + o + 28, (uint16_t)nl1); put_u32(out + o + 42, (uint32_t)lh1);
  o += 46; memcpy(out + o, n1, nl1); o += nl1;
  /* CD 2 */
  memset(out + o, 0, 46);
  put_u32(out + o, 0x02014b50u); put_u16(out + o + 10, 8);
  put_u32(out + o + 20, (uint32_t)cl2); put_u32(out + o + 24, (uint32_t)ul2);
  put_u16(out + o + 28, (uint16_t)nl2); put_u32(out + o + 42, (uint32_t)lh2);
  o += 46; memcpy(out + o, n2, nl2); o += nl2;

  size_t cd_sz = o - cd_off;
  memset(out + o, 0, 22);
  put_u32(out + o, 0x06054b50u);
  put_u16(out + o + 8, 2); put_u16(out + o + 10, 2);
  put_u32(out + o + 12, (uint32_t)cd_sz); put_u32(out + o + 16, (uint32_t)cd_off);
  o += 22;
  return o;
}

static int test_vfs_and_dat(void)
{
  uint8_t zip[1024];
  size_t zlen = build_test_zip(zip);
  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v != NULL);
  CHECK(swat3_vfs_mount_zip_mem(v, zip, zlen, "mem.res") == 0);

  uint8_t *buf = NULL;
  size_t len = 0;
  /* Case + slash normalization */
  CHECK(swat3_vfs_slurp(v, "swatdata\\data\\global\\TEST.DAT", &buf, &len) == 0);
  struct swat3_dat_table dt;
  CHECK(swat3_fmt_parse_dat((const char *)buf, len, &dt) == 0);
  CHECK(dt.nrows == 1);
  CHECK(strcmp(dt.rows[0].block, "Guns") == 0);
  CHECK(dt.rows[0].ncols == 6);
  CHECK(strcmp(dt.rows[0].cols[0], "m4") == 0);
  CHECK(strcmp(dt.rows[0].cols[5], "(223,10,30)") == 0);
  swat3_fmt_free_dat(&dt);
  free(buf);

  /* Deflate + basename lookup */
  CHECK(swat3_vfs_slurp_basename(v, "HELLO.TXT", &buf, &len) == 0);
  CHECK(len == 11 && memcmp(buf, "HELLO SWAT3", 11) == 0);
  free(buf);

  swat3_vfs_destroy(v);
  return 0;
}

static int test_bmp_and_scn_and_cmp(void)
{
  /* 2x2 24-bit BMP */
  uint8_t bmp[70];
  memset(bmp, 0, sizeof bmp);
  bmp[0] = 0x42; bmp[1] = 0x4d;
  put_u32(bmp + 2, 70); put_u32(bmp + 10, 54);
  put_u32(bmp + 14, 40); put_u32(bmp + 18, 2); put_u32(bmp + 22, 2);
  put_u16(bmp + 26, 1); put_u16(bmp + 28, 24);
  /* Bottom row: magenta (colorkey), blue; top row: red, green (BGR + 2B pad) */
  bmp[54] = 255; bmp[55] = 0;   bmp[56] = 255;
  bmp[57] = 255; bmp[58] = 0;   bmp[59] = 0;
  bmp[62] = 0;   bmp[63] = 0;   bmp[64] = 255;
  bmp[65] = 0;   bmp[66] = 255; bmp[67] = 0;

  struct swat3_image img;
  CHECK(swat3_fmt_load_bmp(bmp, sizeof bmp, 1, &img) == 0);
  CHECK(img.w == 2 && img.h == 2);
  CHECK(img.px[0] == 0xff0000ffu); /* top-left red */
  CHECK(img.px[1] == 0x00ff00ffu); /* top-right green */
  CHECK((img.px[2] & 0xffu) == 0u); /* bottom-left magenta -> alpha 0 */
  CHECK(img.px[3] == 0x0000ffffu); /* bottom-right blue */
  swat3_fmt_free_image(&img);

  /* Minimal NCSM .scn with 1 quad polygon, 4 verts, 4 uvs, 1 plane, 1 entity */
  uint8_t scn[1024];
  memset(scn, 0, sizeof scn);
  memcpy(scn, "NCSM", 4);
  put_u32(scn + 4, 0x10du);
  put_u32(scn + 0x14, 0x98u);
  put_u32(scn + 0x9c, 4); /* nverts */
  put_u32(scn + 0xa0, 4); /* nuvs */
  put_u32(scn + 0xa4, 4); /* ncorners */
  put_u32(scn + 0xa8, 1); /* nplanes */
  put_u32(scn + 0xac, 3); /* nnodes */
  put_u32(scn + 0xb0, 1); /* npolys */
  size_t o = 0xc0;
  strcpy((char *)(scn + o), "a_kitstucco");
  put_u16(scn + o + 48, 128); put_u16(scn + o + 50, 128);
  put_u32(scn + o + 52, 0); put_u16(scn + o + 56, 0); put_u16(scn + o + 58, 4);
  o += 72;
  size_t nodes_off = o;
  put_u16(scn + o + 4, 1); /* split on plane zero */
  put_u16(scn + o + 6, 2);
  put_u16(scn + o + 8, UINT16_MAX);
  put_u16(scn + o + 10, UINT16_MAX);
  o += 16;
  put_u16(scn + o, UINT16_MAX);
  put_u16(scn + o + 2, 0x8020);
  put_u16(scn + o + 4, 1); /* one polygon starting at zero */
  put_u16(scn + o + 10, 3);
  put_u16(scn + o + 12, 2);
  o += 16;
  put_u16(scn + o, UINT16_MAX);
  put_u16(scn + o + 6, UINT16_MAX); /* empty leaf */
  put_u16(scn + o + 10, UINT16_MAX);
  put_u16(scn + o + 12, UINT16_MAX);
  o += 16;
  /* 1 plane (0, 1, 0, 0) */
  put_f32(scn + o + 4, 1.0f); o += 16;
  /* 4 verts */
  put_f32(scn + o + 0, 0.f);  put_f32(scn + o + 4, 0.f); put_f32(scn + o + 8, 0.f); o += 12;
  put_f32(scn + o + 0, 64.f); put_f32(scn + o + 4, 0.f); put_f32(scn + o + 8, 0.f); o += 12;
  put_f32(scn + o + 0, 64.f); put_f32(scn + o + 4, 0.f); put_f32(scn + o + 8, 64.f); o += 12;
  put_f32(scn + o + 0, 0.f);  put_f32(scn + o + 4, 0.f); put_f32(scn + o + 8, 64.f); o += 12;
  /* 4 UVs */
  for (int i = 0; i < 4; i++) { put_f32(scn + o, (float)(i & 1)); put_f32(scn + o + 4, (float)(i >> 1)); o += 8; }
  /* 4 vert indices + 4 UV indices */
  for (uint32_t i = 0; i < 4; i++) { put_u32(scn + o, i); o += 4; }
  for (uint32_t i = 0; i < 4; i++) { put_u32(scn + o, i); o += 4; }
  put_u32(scn + 0x18, (uint32_t)(o - 0x98));
  put_u32(scn + 0xbc, (uint32_t)(o - 0x98));
  put_u32(scn + 0x1c, (uint32_t)o);
  put_u32(scn + 0x28, (uint32_t)o);
  size_t entity_off = o;
  put_u32(scn + 0x30, 1); /* 1 entity */
  put_u32(scn + o, 1); put_u32(scn + o + 4, 0xffffffffu); o += 8;
  put_u16(scn + o, 10); put_u16(scn + o + 2, 10); o += 4;
  memcpy(scn + o, "classname\0swt_start\0", 20); o += 20;

  struct swat3_scn lv;
  CHECK(swat3_fmt_load_scn(scn, o, &lv) == 0);
  CHECK(lv.npolys == 1 && lv.nverts == 4 && lv.nentities == 1);
  CHECK(lv.nnodes == 3 && !lv.nodes);
  CHECK(strcmp(swat3_scn_ent_get(&lv.entities[0], "classname"), "swt_start") == 0);
  swat3_fmt_free_scn(&lv);
  CHECK(swat3_fmt_load_scn_bsp(scn, o, &lv) == 0);
  CHECK(lv.nnodes == 3 && lv.nodes[0].plane_idx == 0);
  CHECK(lv.nodes[0].parent == SWAT3_BSP_NO_INDEX);
  CHECK(lv.nodes[0].branch.first_child == 1 && lv.nodes[0].branch.second_child == 2);
  CHECK(lv.nodes[1].leaf.polygon_count == 1 && lv.nodes[1].leaf.first_polygon == 0);
  CHECK(lv.nodes[1].cell_idx == 3 && lv.nodes[1].word_02 == 0x8020);
  CHECK(lv.nodes[1].word_0c == 2 && lv.nodes[1].parent == 0);
  CHECK(lv.nodes[2].leaf.polygon_count == 0 && lv.nodes[2].leaf.first_polygon == UINT16_MAX);
  swat3_fmt_free_scn(&lv);
  put_u16(scn + nodes_off, 1); /* bad plane */
  CHECK(swat3_fmt_load_scn_bsp(scn, o, &lv) != 0);
  put_u16(scn + nodes_off, 0);
  put_u16(scn + nodes_off + 4, 0); /* cycle */
  CHECK(swat3_fmt_load_scn_bsp(scn, o, &lv) != 0);
  put_u16(scn + nodes_off + 4, 1);
  put_u16(scn + nodes_off + 16 + 8, 1); /* bad backlink */
  CHECK(swat3_fmt_load_scn_bsp(scn, o, &lv) != 0);
  put_u16(scn + nodes_off + 16 + 8, 0);
  put_u16(scn + nodes_off + 16 + 6, 1); /* bad polygon range */
  CHECK(swat3_fmt_load_scn_bsp(scn, o, &lv) != 0);
  put_u16(scn + nodes_off + 16 + 6, 0);
  put_u32(scn + 0x0c, 16385);
  CHECK(swat3_fmt_load_scn(scn, o, &lv) != 0);
  put_u32(scn + 0x0c, 2);
  CHECK(swat3_fmt_load_scn(scn, o, &lv) != 0);
  put_u32(scn + 0x0c, 0);
  put_u32(scn + 0x28, (uint32_t)o + 1);
  CHECK(swat3_fmt_load_scn(scn, o, &lv) != 0);
  put_u32(scn + 0x28, 0xc0); /* inside world geometry */
  CHECK(swat3_fmt_load_scn(scn, o, &lv) != 0);
  put_u32(scn + 0x28, (uint32_t)entity_off);
  CHECK(swat3_fmt_load_scn(scn, o - 1, &lv) != 0);

  /* An empty directory can look valid even inside an empty world model. */
  uint8_t overlap[0xc0] = {0};
  memcpy(overlap, scn, 8);
  put_u32(overlap + 0x14, 0x98);
  put_u32(overlap + 0x18, 40);
  CHECK(swat3_fmt_load_scn(overlap, sizeof overlap, &lv) == 0);
  swat3_fmt_free_scn(&lv);
  put_u32(overlap + 0x40, 0x98);
  CHECK(swat3_fmt_load_scn(overlap, sizeof overlap, &lv) != 0);

  /* Header entity count is independent of primary entities and light links. */
  memcpy(scn + o, scn + o - 32, 32); o += 32;
  put_u32(scn + 0x0c, 2);
  put_u32(scn + 0x3c, 1);
  size_t lightmap_off = o;
  put_u32(scn + 0x40, (uint32_t)o);
  o += 24; /* one light/surface link */
  size_t record = o;
  put_u32(scn + 0xb4, 1); /* one world RGB payload block */
  put_u16(scn + 0xc0 + 44, 2); put_u16(scn + 0xc0 + 46, 2);
  put_u32(scn + record + 4, 1); /* zero is the no-map sentinel */
  o += 28;
  put_u32(scn + o, 13); put_u32(scn + o + 4, 1); o += 8;
  scn[o++] = 0;
  for (unsigned i = 0; i < 12; i++) scn[o++] = (uint8_t)(i * 19);
  CHECK(swat3_fmt_load_scn(scn, o, &lv) == 0);
  CHECK(lv.nentities == 2 && lv.polys[0].lightmap_rgb);
  CHECK(lv.polys[0].lightmap_rgb[11] == 209);
  scn[o-1] = 210; /* reader owns the payload, never borrows caller input */
  CHECK(lv.polys[0].lightmap_rgb[11] == 209);
  swat3_fmt_free_scn(&lv);
  /* With a lightmap directory present, header 0x0c is authoritative: a zero
   * entity count must not fall back to the legacy 0x30 field (garbage there
   * may neither reject the scene nor load undeclared entities). */
  put_u32(scn + 0x0c, 0);
  put_u32(scn + 0x30, 999);
  put_u32(scn + 0x28, (uint32_t)lightmap_off);
  CHECK(swat3_fmt_load_scn(scn, o, &lv) == 0);
  CHECK(lv.nentities == 0 && lv.polys[0].lightmap_rgb);
  swat3_fmt_free_scn(&lv);
  put_u32(scn + 0x0c, 2);
  put_u32(scn + 0x30, 1);
  put_u32(scn + 0x28, (uint32_t)entity_off);
  put_u32(scn + 0x40, 0xc0);
  CHECK(swat3_fmt_load_scn(scn, o, &lv) != 0);
  put_u32(scn + 0x40, (uint32_t)lightmap_off - 1); /* inside final entity */
  CHECK(swat3_fmt_load_scn(scn, o, &lv) != 0);
  put_u32(scn + 0x40, (uint32_t)lightmap_off + 1); /* after entity boundary */
  CHECK(swat3_fmt_load_scn(scn, o, &lv) != 0);
  put_u32(scn + 0x40, (uint32_t)lightmap_off);
  CHECK(swat3_fmt_load_scn(scn, o-1, &lv) != 0);
  put_u32(scn + record + 4, 2); /* rectangle extends beyond the block */
  CHECK(swat3_fmt_load_scn(scn, o, &lv) != 0);
  put_u32(scn + record + 4, 1);
  put_u16(scn + record + 8, 1); /* nonexistent block */
  CHECK(swat3_fmt_load_scn(scn, o, &lv) != 0);
  put_u16(scn + record + 8, 0);
  put_u16(scn + 0xc0 + 44, 65535);
  put_u16(scn + 0xc0 + 46, 65535);
  CHECK(swat3_fmt_load_scn(scn, o, &lv) != 0);
  put_u16(scn + 0xc0 + 44, 2);
  put_u16(scn + 0xc0 + 46, 2);

  /* Add a copy of the world brush with a different block at index zero. */
  size_t model_bytes = entity_off - 0x98;
  memmove(scn + entity_off + model_bytes, scn + entity_off, o - entity_off);
  memcpy(scn + entity_off, scn + 0x98, model_bytes);
  put_u32(scn + 0x20, (uint32_t)model_bytes);
  put_u32(scn + 0x28, (uint32_t)(entity_off + model_bytes));
  put_u32(scn + 0x40, (uint32_t)(lightmap_off + model_bytes));
  o += model_bytes;
  put_u32(scn + o + 4, 1);
  o += 28;
  put_u32(scn + o, 13);
  put_u32(scn + o + 4, 1);
  o += 9;
  memset(scn + o, 77, 12);
  o += 12;
  CHECK(swat3_fmt_load_scn_bsp(scn, o, &lv) == 0);
  CHECK(lv.nsubmodels == 1 && lv.submodels[0].npolys == 1);
  CHECK(lv.submodels[0].nnodes == 3 && lv.submodels[0].nodes[1].cell_idx == 3);
  CHECK(lv.polys[0].lightmap_rgb && lv.polys[0].lightmap_rgb[11] == 210);
  const uint8_t *brush_light = lv.submodels[0].polys[0].lightmap_rgb;
  CHECK(brush_light && brush_light[0] == 77 && brush_light[11] == 77);
  swat3_fmt_free_scn(&lv);
  CHECK(swat3_fmt_load_scn(scn, o - 1, &lv) != 0);
  put_u32(scn + entity_off + 0x1c, 0); /* shipped brushes borrow world blocks */
  CHECK(swat3_fmt_load_scn(scn, o - 21, &lv) == 0);
  CHECK(lv.submodels[0].polys[0].lightmap_rgb == lv.polys[0].lightmap_rgb);
  swat3_fmt_free_scn(&lv);

  /* Minimal DNSE .cmp: 4 silence samples (w=0, 4 zero sign bits -> 1 word) */
  uint8_t cmp[36];
  memset(cmp, 0, sizeof cmp);
  memcpy(cmp, "DNSE", 4);
  put_u32(cmp + 4, 0x100u);
  put_u32(cmp + 8, 4);
  put_u32(cmp + 12, 8); /* 4 samples * 2B */
  put_u32(cmp + 16, 22050);
  put_u32(cmp + 20, 16);
  struct swat3_pcm pcm;
  CHECK(swat3_fmt_load_cmp(cmp, sizeof cmp, &pcm) == 0);
  CHECK(pcm.sample_rate == 22050 && pcm.nsamples == 4);
  CHECK(pcm.samples[0] == 0 && pcm.samples[3] == 0);
  swat3_fmt_free_pcm(&pcm);

  /* Optional real GOG gamedata integration check when SWAT3_TEST_GAMEDATA is set */
  const char *gd = getenv("SWAT3_TEST_GAMEDATA");
  if (gd && *gd) {
    struct swat3_vfs *gv = swat3_vfs_create();
    CHECK(gv && swat3_vfs_mount_gamedata(gv, gd) == 0);
    uint8_t *mb = NULL; size_t ml = 0;
    CHECK(swat3_vfs_slurp(gv, "missiona.scn", &mb, &ml) == 0);
    struct swat3_scn ma;
    CHECK(swat3_fmt_load_scn_bsp(mb, ml, &ma) == 0);
    CHECK(ma.npolys == 6981 && ma.nverts == 9757 && ma.nsubmodels == 19);
    CHECK(ma.nentities == 304);
    CHECK(ma.nnodes == 14279 && ma.submodels[0].nnodes == 13);
    CHECK(ma.polys[0].lightmap_rgb && ma.submodels[0].polys[0].lightmap_rgb);
    CHECK(ma.submodels[0].nverts == 8 && ma.submodels[0].npolys == 6);
    swat3_fmt_free_scn(&ma);
    free(mb);

    struct swat3_ccm map;
    CHECK(swat3_vfs_slurp(gv, "missiona.ccm", &mb, &ml) == 0);
    CHECK(swat3_fmt_load_ccm(mb, ml, &map) == 0 && map.ncubes == 866);
    free(mb);

    CHECK(swat3_vfs_slurp(gv, "SWATDATA/Items/M4/M4.GSM", &mb, &ml) == 0);
    struct swat3_gsm m4;
    CHECK(swat3_fmt_load_gsm(mb, ml, &m4) == 0);
    CHECK(m4.npos == 125 && m4.ntris == 258 && strcmp(m4.tex_names[0], "M4.bmp") == 0);
    swat3_fmt_free_gsm(&m4);
    free(mb);

    CHECK(swat3_vfs_slurp_basename(gv, "BF1_ALL_BAI_HIGH.GSM", &mb, &ml) == 0);
    struct swat3_gsm bf1;
    CHECK(swat3_fmt_load_gsm(mb, ml, &bf1) == 0);
    CHECK(bf1.npos == 1129 && bf1.ntris == 914 && bf1.ntex == 9);
    swat3_fmt_free_gsm(&bf1);
    free(mb);

    CHECK(swat3_vfs_slurp(gv, "1911Holster.cmp", &mb, &ml) == 0);
    struct swat3_pcm hol;
    CHECK(swat3_fmt_load_cmp(mb, ml, &hol) == 0);
    CHECK(hol.sample_rate == 22050 && hol.nsamples == 20863);
    swat3_fmt_free_pcm(&hol);
    free(mb);
    swat3_vfs_destroy(gv);
  }
  return 0;
}

int main(void)
{
  if (test_ccm() != 0 || test_scn_entities() != 0)
    return 1;
  if (test_vfs_and_dat() != 0)
    return 1;
  if (test_bmp_and_scn_and_cmp() != 0)
    return 1;
  return 0;
}
