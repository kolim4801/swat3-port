/* SPDX-License-Identifier: GPL-3.0-or-later */
/* L1 gate: TDD suite for VFS (PKZIP store/deflate + case-insensitive lookup)
 * and FMT readers (.dat, .sse, .bmp, .tga, .scn, .gsm, .cmp, .wav). */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

static size_t write_compiled_portal(uint8_t *p, uint16_t room, uint32_t corners)
{
  put_u32(p + 32, room);
  put_f32(p + 36, room == 0 ? 1.f : -1.f);
  put_u32(p + 56, corners);
  put_f32(p + 60, 23.f);
  put_f32(p + 72, 25.f);
  put_f32(p + 76, 80.f);
  put_f32(p + 80, 40.f);
  put_f32(p + 48, room == 0 ? -24.02f : 23.98f);
  const float points[4][3] = {{0,0,0}, {0,80,0}, {0,80,40}, {0,0,40}};
  for (uint32_t i = 0; i < corners; i++)
    for (unsigned axis = 0; axis < 3; axis++)
      put_f32(p + 84 + 12 * i + 4 * axis, axis ? points[room == 0 ? i % 4 : (4 - i % 4) % 4][axis]
                                             : room == 0 ? 24.02f : 23.98f);
  return 84u + 12u * corners;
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

static int test_scn_compiled_portals(void)
{
  uint8_t scn[1550] = {0};
  memcpy(scn, "NCSM", 4);
  put_u32(scn + 4, 0x10du);
  put_u32(scn + 0x14, 0x98u);
  put_u32(scn + 0xa8, 1); /* one split plane */
  put_u32(scn + 0xac, 3); /* root, leaf A, leaf B */
  put_u32(scn + 0xb4, 2); /* two cells */
  put_u32(scn + 0xb8, 1); /* one solid reference */
  size_t at = 0xc0u;
  put_u16(scn + at + 4, 1);
  put_u16(scn + at + 6, 2);
  put_u16(scn + at + 8, UINT16_MAX);
  at += 16;
  for (uint16_t cell = 0; cell < 2; cell++, at += 16) {
    put_u16(scn + at, UINT16_MAX);
    put_u16(scn + at + 6, UINT16_MAX);
    put_u16(scn + at + 10, cell);
  }
  put_f32(scn + at, 1.f);
  at += 16;

  size_t first_leaf = at + 76;
  size_t first_portal = first_leaf + 2;
  put_u32(scn + at + 32, 1);
  put_u32(scn + at + 36, 3);
  at = first_leaf;
  put_u16(scn + at, 1);
  at += 2;
  at += write_compiled_portal(scn + at, 1, 4);
  at += write_compiled_portal(scn + at, UINT16_MAX, 6);
  at += write_compiled_portal(scn + at, 0, 4); /* same-room partition */
  size_t tree = at;
  put_u16(scn + at + 24, 1); /* root followed by one child */
  at += 2 * 28;

  put_u32(scn + at + 32, 1);
  put_u32(scn + at + 36, 1);
  at += 76;
  put_u16(scn + at, 2);
  at += 2;
  size_t back = at;
  at += write_compiled_portal(scn + at, 0, 4);
  at += 28 + 32; /* bounds tree root and solid reference */
  put_u32(scn + 0x18, (uint32_t)(at - 0x98));
  put_u32(scn + 0xbc, (uint32_t)(at - 0x98));
  put_u32(scn + 0x28, (uint32_t)at);
  put_u32(scn + 0x0c, 2);
  /* Entity order is deliberately reversed relative to the compiled cell index. */
  for (int id = 1; id >= 0; id--) {
    put_u32(scn + at, 3);
    put_u32(scn + at + 4, UINT32_MAX);
    at += 8;
    at += put_entity_property(scn + at, "classname", "cell");
    at += put_entity_property(scn + at, "cell_index", id ? " 1 " : "0");
    at += put_entity_property(scn + at, "SkyboxName", id ? "courtyard" : "terrace");
  }
  CHECK(at <= sizeof scn);

  struct swat3_scn scene;
  CHECK(swat3_fmt_load_scn(scn, at, &scene) == 0);
  CHECK(!scene.nodes && scene.ncompiled_portals == 1);
  CHECK(scene.compiled_portals[0].cell_a == 0 && scene.compiled_portals[0].cell_b == 1);
  CHECK(scene.compiled_portals[0].normal.x == -1.f);
  CHECK(scene.ncompiled_cells == 2 && scene.compiled_portals[0].has_aperture);
  CHECK(scene.compiled_portals[0].aperture[2].x == 24.f);
  CHECK(scene.compiled_portals[0].aperture[2].y == 80.f && scene.compiled_portals[0].aperture[2].z == 40.f);
  CHECK(scene.compiled_cell_skies && !strcmp(scene.compiled_cell_skies[0], "terrace"));
  CHECK(!strcmp(scene.compiled_cell_skies[1], "courtyard"));
  CHECK(scene.texture_flow_rate == 0.0);
  CHECK(scene.compiled_portals[0].bmin.x == 23.f && scene.compiled_portals[0].bmax.y == 80.f);
  swat3_fmt_free_scn(&scene);
  CHECK(swat3_fmt_load_scn_bsp(scn, at, &scene) == 0);
  CHECK(scene.nodes && scene.ncompiled_portals == 1);
  swat3_fmt_free_scn(&scene);

  put_u32(scn + first_portal + 84, 0x7fc00000); /* one invalid contour point */
  CHECK(swat3_fmt_load_scn(scn, at, &scene) == 0 && scene.ncompiled_portals == 1);
  CHECK(!scene.compiled_portals[0].has_aperture);
  swat3_fmt_free_scn(&scene);
  put_f32(scn + first_portal + 84, 23.98f);

  put_f32(scn + back + 84 + 8, 1.f); /* unequal contour despite the same stored bounds */
  CHECK(swat3_fmt_load_scn(scn, at, &scene) == 0 && scene.ncompiled_portals == 1);
  CHECK(!scene.compiled_portals[0].has_aperture);
  swat3_fmt_free_scn(&scene);
  put_f32(scn + back + 84 + 8, 0.f);

  put_u32(scn + first_portal + 56, UINT32_MAX);
  CHECK(swat3_fmt_load_scn(scn, at, &scene) == 0 && !scene.compiled_portals);
  swat3_fmt_free_scn(&scene);
  put_u32(scn + first_portal + 56, 4);
  put_u16(scn + first_leaf, 2);
  CHECK(swat3_fmt_load_scn(scn, at, &scene) == 0 && !scene.compiled_portals);
  swat3_fmt_free_scn(&scene);
  put_u16(scn + first_leaf, 1);
  put_u16(scn + tree + 24, UINT16_MAX);
  CHECK(swat3_fmt_load_scn(scn, at, &scene) == 0 && !scene.compiled_portals);
  swat3_fmt_free_scn(&scene);
  put_u16(scn + tree + 24, 1);
  put_f32(scn + back + 80, 42.f); /* reciprocal passage bounds must match */
  CHECK(swat3_fmt_load_scn(scn, at, &scene) == 0 && !scene.compiled_portals);
  swat3_fmt_free_scn(&scene);
  return 0;
}

static int test_scn_entities(void)
{
  static const struct {
    int32_t model_idx;
    const char *classname, *key, *value;
  } entities[] = {
    { 0, "worldspawn", "flowrate", " -0.5 " },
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
    put_u32(data + at, i < 2 ? 3 : 2);
    put_u32(data + at + 4, (uint32_t)entities[i].model_idx);
    at += 8;
    at += put_entity_property(data + at, "classname", entities[i].classname);
    at += put_entity_property(data + at, entities[i].key, entities[i].value);
    if (i == 0) at += put_entity_property(data + at, "sky", "cloudline_");
    if (i == 1) at += put_entity_property(data + at, "SkyboxName", "terrace");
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
  CHECK(scene.texture_flow_rate == -0.5);
  CHECK(scene.skybox_name && !strcmp(scene.skybox_name, "cloudline_"));
  CHECK(scene.default_skybox_name && !strcmp(scene.default_skybox_name, "terrace"));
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
static size_t build_test_zip(uint8_t *out, const char *n1, const char *d1, const char *n2)
{
  size_t nl1 = strlen(n1), dl1 = strlen(d1);

  /* Raw RFC 1951 fixed-Huffman deflate block for "HELLO SWAT3" (11 bytes) */
  /* Or uncompressed deflate block: BFINAL=1, BTYPE=00 -> byte 0x01, len=11, ~len=0xfff4 */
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

static int check_world_texture(struct swat3_vfs *vfs, const char *map, const char *name,
                                const char *expected)
{
  uint8_t *bytes = NULL;
  size_t len;
  const int found = swat3_vfs_slurp_world_texture(vfs, map, name, &bytes, &len) == 0;
  const int matches = expected ? found && len == strlen(expected) && !memcmp(bytes, expected, len)
                               : !found;
  free(bytes);
  return matches;
}

static int test_world_texture_scope(void)
{
  uint8_t zip[1024];
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs);
  size_t len = build_test_zip(zip, "SWATDATA/Textures/MissionE/panel.bmp", "classic",
                             "Shared/global.bmp");
  CHECK(!swat3_vfs_mount_zip_mem(vfs, zip, len, "Core.res"));
  len = build_test_zip(zip, "Mission/Textures/panel.bmp", "alpha",
                       "Mission/Textures/sprites/panel.bmp");
  CHECK(!swat3_vfs_mount_zip_mem(vfs, zip, len, "Missions/Alpha.zip"));
  len = build_test_zip(zip, "Mission/Textures/panel.bmp", "beta",
                       "Mission/Textures/beta_only.bmp");
  CHECK(!swat3_vfs_mount_zip_mem(vfs, zip, len, "Missions/Beta.zip"));

  len = build_test_zip(zip, "Mission/Textures/cross.tga", "canonical",
                       "Mission/Textures/sprites/cross.bmp");
  CHECK(!swat3_vfs_mount_zip_mem(vfs, zip, len, "Missions/Alpha.zip"));
  CHECK(check_world_texture(vfs, "Alpha", "Cross", "canonical"));
  CHECK(check_world_texture(vfs, "ALPHA", "Panel", "alpha"));
  CHECK(check_world_texture(vfs, "alpha", "Mission\\Textures\\PANEL.BMP", "alpha"));
  CHECK(check_world_texture(vfs, "beta", "panel", "beta"));
  CHECK(check_world_texture(vfs, "MissionE", "panel", "classic"));
  len = build_test_zip(zip, "Mission/Textures/global.bmp", "unrelated", "unused.txt");
  CHECK(!swat3_vfs_mount_zip_mem(vfs, zip, len, "Missions/Beta.zip"));
  CHECK(check_world_texture(vfs, "Alpha", "global", "HELLO SWAT3"));
  CHECK(check_world_texture(vfs, "Alpha", "beta_only", "HELLO SWAT3"));

  char file[] = "swat3_texture_mod.XXXXXX";
  const int fd = mkstemp(file);
  CHECK(fd >= 0);
  len = build_test_zip(zip, "ModAssets/Panel.tga", "mod", "unused.txt");
  CHECK(write(fd, zip, len) == (ssize_t)len && close(fd) == 0);
  CHECK(!swat3_vfs_mount_mod_zip(vfs, file));
  CHECK(!unlink(file));
  CHECK(check_world_texture(vfs, "Alpha", "panel", "mod"));
  CHECK(check_world_texture(vfs, "Alpha", "panel.bmp", "alpha"));
  CHECK(check_world_texture(vfs, "Other", "absent", NULL));

  swat3_vfs_destroy(vfs);
  return 0;
}

static int test_vfs_and_dat(void)
{
  uint8_t zip[1024];
  size_t zlen = build_test_zip(zip, "SWATDATA/Data/Global/test.dat",
                               "Guns\r\n{\r\n\tm4 36 1 0.09 2.5 (223,10,30)\r\n}\r\n", "Scenes/hello.txt");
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

  /* Two entries can share a basename. The last central-directory entry
   * wins a basename lookup, while a full path still selects its own entry. */
  zlen = build_test_zip(zip, "Older/HELLO.TXT", "first", "Scenes/hello.txt");
  CHECK(swat3_vfs_mount_zip_mem(v, zip, zlen, "Missions/Alpha.zip") == 0);
  CHECK(swat3_vfs_slurp_mission(v, "alpha", "older/hello.txt", &buf, &len) == 0);
  CHECK(len == 5 && memcmp(buf, "first", 5) == 0);
  free(buf);
  CHECK(swat3_vfs_slurp_basename(v, "hello.txt", &buf, &len) == 0);
  CHECK(len == 11 && memcmp(buf, "HELLO SWAT3", 11) == 0);
  free(buf);
  CHECK(swat3_vfs_slurp_audio_limit(v, "alpha", "Hello.txt", 5, &buf, &len) != 0);

  /* The most recent mount and the last exact duplicate both take priority. */
  zlen = build_test_zip(zip, "Scenes\\HELLO.TXT", "first", "Scenes/hello.txt");
  CHECK(swat3_vfs_mount_zip_mem(v, zip, zlen, "Missions/Beta.zip") == 0);
  CHECK(swat3_vfs_slurp(v, "scenes/hello.txt", &buf, &len) == 0);
  CHECK(len == 11 && memcmp(buf, "HELLO SWAT3", 11) == 0);
  free(buf);
  zlen = build_test_zip(zip, "Cue.wav", "alpha", "Scenes/hello.txt");
  CHECK(swat3_vfs_mount_zip_mem(v, zip, zlen, "Missions/Alpha.zip") == 0);
  zlen = build_test_zip(zip, "Cue.wav", "beta", "Scenes/hello.txt");
  CHECK(swat3_vfs_mount_zip_mem(v, zip, zlen, "Missions/Beta.zip") == 0);
  CHECK(swat3_vfs_slurp_audio(v, "alpha", "CUE.WAV", &buf, &len) == 0);
  CHECK(len == 5 && memcmp(buf, "alpha", 5) == 0);
  free(buf);
  CHECK(swat3_vfs_slurp_audio(v, "missing", "Cue.wav", &buf, &len) != 0);
  CHECK(swat3_vfs_slurp(v, "cue.wav", &buf, &len) == 0);
  CHECK(len == 4 && memcmp(buf, "beta", 4) == 0);
  free(buf);

  /* These filenames share a 32-bit hash but name distinct entries. */
  zlen = build_test_zip(zip, "Costarring.wav", "collision", "liquid.wav");
  CHECK(swat3_vfs_mount_zip_mem(v, zip, zlen, "Missions/Collision.zip") == 0);
  CHECK(swat3_vfs_slurp(v, "costarring.wav", &buf, &len) == 0);
  CHECK(len == 9 && memcmp(buf, "collision", 9) == 0);
  free(buf);
  CHECK(swat3_vfs_slurp_audio(v, "collision", "LIQUID.WAV", &buf, &len) == 0);
  CHECK(len == 11 && memcmp(buf, "HELLO SWAT3", 11) == 0);
  free(buf);

  swat3_vfs_destroy(v);
  return 0;
}

static int test_memory_zip_deflate(void)
{
  static const char name[] = "cue.wav";
  static const char expected[] = "HELLO SWAT3";
  uint8_t zip[1024];
  const size_t zip_len = build_test_zip(zip, "unused.txt", "", name);
  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v && swat3_vfs_mount_zip_mem(v, zip, zip_len, "Sfx.zip") == 0);

  uint8_t *first, *second;
  size_t len;
  CHECK(swat3_vfs_slurp_audio(v, "sfx", name, &first, &len) == 0);
  CHECK(len == sizeof expected - 1 && memcmp(first, expected, sizeof expected) == 0);
  first[0] = 0;
  CHECK(swat3_vfs_slurp_audio(v, "sfx", name, &second, &len) == 0);
  CHECK(len == sizeof expected - 1 && memcmp(second, expected, sizeof expected) == 0);
  CHECK(first[0] == 0);
  free(first);
  free(second);

  /* The second central-directory record advertises bytes beyond the archive. */
  const size_t record = zip_len - 22u - (46u + sizeof name - 1u);
  put_u32(zip + record + 20u, (uint32_t)zip_len);
  CHECK(swat3_vfs_mount_zip_mem(v, zip, zip_len, "Bad.zip") == 0);
  CHECK(swat3_vfs_slurp_audio(v, "bad", name, &second, &len) != 0);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_indexed_bmp(void)
{
  enum { PIXEL_OFFSET = 70 };
  uint8_t bmp[PIXEL_OFFSET + 16] = {'B', 'M'};
  put_u32(bmp + 2, sizeof bmp);
  put_u32(bmp + 10, PIXEL_OFFSET);
  put_u32(bmp + 14, 40);
  put_u32(bmp + 18, 5);
  put_u32(bmp + 22, 1);
  put_u16(bmp + 26, 1);
  put_u32(bmp + 46, 4);
  const uint8_t colors[] = {
    0, 0, 0, 0,        /* black */
    255, 0, 255, 0,    /* magenta */
    255, 255, 0, 0,    /* cyan */
    0, 0, 255, 0       /* red */
  };
  memcpy(bmp + 54, colors, sizeof colors);

  uint8_t *pixels = bmp + PIXEL_OFFSET;
  struct swat3_image img;
  const uint8_t depths[] = {1, 4, 8};
  for (size_t i = 0; i < sizeof depths / sizeof *depths; i++) {
    put_u16(bmp + 28, depths[i]);
    if (depths[i] == 1) {
      pixels[0] = 0x58; /* 0, 1, 0, 1, 1 */
    } else if (depths[i] == 4) {
      pixels[0] = 0x01;
      pixels[1] = 0x23;
      pixels[2] = 0xf0;
    } else {
      const uint8_t indices[] = {0, 1, 2, 3, 255};
      memcpy(pixels, indices, sizeof indices);
    }
    for (int colorkey = 0; colorkey < 3; colorkey++) {
      const uint32_t black = colorkey == 2 ? 0u : 255u;
      const uint32_t magenta = colorkey ? 0xff00ff00u : 0xff00ffffu;
      const uint32_t cyan = colorkey ? 0x00ffff00u : 0x00ffffffu;
      CHECK(!swat3_fmt_load_bmp(bmp, sizeof bmp, colorkey, &img));
      CHECK(img.w == 5 && img.h == 1);
      CHECK(img.px[0] == black && img.px[1] == magenta);
      if (depths[i] == 1) {
        CHECK(img.px[2] == black && img.px[3] == magenta && img.px[4] == magenta);
      } else {
        CHECK(img.px[2] == cyan && img.px[3] == 0xff0000ffu && img.px[4] == black);
      }
      swat3_fmt_free_image(&img);
    }
  }

  /* RLE8 includes a clipped repeat, a row break, a skipped pixel, and an
   * odd-length literal packet with its pad byte. Rows arrive bottom first. */
  put_u32(bmp + 22, 2);
  put_u32(bmp + 30, 1);
  const uint8_t rle[] = {7, 1, 0, 0, 0, 2, 1, 0, 0, 3, 2, 3, 255, 99, 0, 1};
  memcpy(pixels, rle, sizeof rle);
  CHECK(!swat3_fmt_load_bmp(bmp, sizeof bmp, 1, &img));
  CHECK(img.w == 5 && img.h == 2);
  CHECK(img.px[0] == 0 && img.px[1] == 0x00ffff00u && img.px[2] == 0xff0000ffu &&
        img.px[3] == 255u && img.px[4] == 0);
  for (size_t i = 5; i < 10; i++)
    CHECK(img.px[i] == 0xff00ff00u);
  swat3_fmt_free_image(&img);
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

  /* Well-formed BSP with a child stored before its parent (node 1 under 2),
   * plus a disconnected cycle with matching parent/child links (must fail). */
  uint8_t reordered[0xc0 + 40 + 72 + 5 * 16 + 2 * 16];
  memset(reordered, 0, sizeof reordered);
  memcpy(reordered, "NCSM", 4);
  put_u32(reordered + 4, 0x10du);
  put_u32(reordered + 0x14, 0x98u);
  size_t r_len = sizeof reordered - 0x98u;
  put_u32(reordered + 0x18, (uint32_t)r_len);
  put_u32(reordered + 0xbc, (uint32_t)r_len);
  put_u32(reordered + 0x1c, (uint32_t)sizeof reordered);
  put_u32(reordered + 0x28, (uint32_t)sizeof reordered);
  put_u32(reordered + 0xa8, 2); /* nplanes */
  put_u32(reordered + 0xac, 5); /* nnodes */
  put_u32(reordered + 0xb0, 1); /* npolys */
  strcpy((char *)(reordered + 0xc0), "a_kitstucco");
  size_t rn = 0xc0 + 72;
  /* Node 0: root branch -> (2, 4) */
  put_u16(reordered + rn + 4, 2); put_u16(reordered + rn + 6, 4);
  put_u16(reordered + rn + 8, UINT16_MAX); put_u16(reordered + rn + 10, UINT16_MAX);
  /* Node 1: leaf -> poly 0, cell 9, parent 2 (index 1 < parent 2) */
  put_u16(reordered + rn + 16, UINT16_MAX);
  put_u16(reordered + rn + 16 + 4, 1); put_u16(reordered + rn + 16 + 6, 0);
  put_u16(reordered + rn + 16 + 8, 2); put_u16(reordered + rn + 16 + 10, 9);
  /* Node 2: branch -> (1, 3), parent 0, plane 1 */
  put_u16(reordered + rn + 32, 1);
  put_u16(reordered + rn + 32 + 4, 1); put_u16(reordered + rn + 32 + 6, 3);
  put_u16(reordered + rn + 32 + 8, 0); put_u16(reordered + rn + 32 + 10, UINT16_MAX);
  /* Node 3: empty leaf, parent 2 */
  put_u16(reordered + rn + 48, UINT16_MAX);
  put_u16(reordered + rn + 48 + 6, UINT16_MAX);
  put_u16(reordered + rn + 48 + 8, 2); put_u16(reordered + rn + 48 + 10, UINT16_MAX);
  /* Node 4: empty leaf, parent 0 */
  put_u16(reordered + rn + 64, UINT16_MAX);
  put_u16(reordered + rn + 64 + 6, UINT16_MAX);
  put_u16(reordered + rn + 64 + 8, 0); put_u16(reordered + rn + 64 + 10, UINT16_MAX);
  CHECK(swat3_fmt_load_scn(reordered, sizeof reordered, &lv) == 0);
  CHECK(lv.polys[0].cell_id == 9u);
  swat3_fmt_free_scn(&lv);
  CHECK(swat3_fmt_load_scn_bsp(reordered, sizeof reordered, &lv) == 0);
  CHECK(lv.nnodes == 5 && lv.nodes[1].parent == 2u && lv.nodes[2].branch.first_child == 1u);
  swat3_fmt_free_scn(&lv);

  /* Disconnected 2-cycle {1,2} with root 0 turned into an empty leaf. */
  put_u16(reordered + rn, UINT16_MAX);
  put_u16(reordered + rn + 4, 0); put_u16(reordered + rn + 6, UINT16_MAX);
  put_u16(reordered + rn + 16, 0);
  put_u16(reordered + rn + 16 + 4, 2); put_u16(reordered + rn + 16 + 6, 3);
  put_u16(reordered + rn + 16 + 8, 2);
  put_u16(reordered + rn + 32 + 6, 4);
  put_u16(reordered + rn + 32 + 8, 1);
  put_u16(reordered + rn + 48 + 8, 1);
  put_u16(reordered + rn + 64 + 8, 2);
  CHECK(swat3_fmt_load_scn(reordered, sizeof reordered, &lv) != 0);
  CHECK(swat3_fmt_load_scn_bsp(reordered, sizeof reordered, &lv) != 0);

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

static int test_inflate_block_boundaries(void)
{
  /* A dynamic block with a one-bit end code, followed by a stored block.
   * Decoding the end code with lookahead can prefetch the stored length. */
  static const uint8_t mixed[] = {
    0x04, 0xc0, 0x81, 0x08, 0x00, 0x00, 0x00, 0x00, 0x20, 0xb6, 0xfd,
    0xa5, 0x1e, 0x03, 0x04, 0x00, 0xfb, 0xff, 0x74, 0x61, 0x69, 0x6c
  };
  /* The end code is available with fewer than nine input bits left. */
  static const uint8_t short_tail[] = {
    0x05, 0xc0, 0x81, 0x08, 0x00, 0x00, 0x00, 0x00, 0x20, 0xb6, 0xfd, 0xa5, 0x3e
  };
  uint8_t out[7];
  size_t size = 0;
  CHECK(!swat3_vfs_inflate(mixed, sizeof mixed, out, sizeof out, &size));
  CHECK(size == sizeof out && !memcmp(out, "AAAtail", sizeof out));
  CHECK(swat3_vfs_inflate(mixed, sizeof mixed - 1, out, sizeof out, &size) != 0);
  CHECK(swat3_vfs_inflate(mixed, sizeof mixed, out, sizeof out - 1, &size) != 0);
  CHECK(!swat3_vfs_inflate(short_tail, sizeof short_tail, out, sizeof out, &size));
  CHECK(size == 0);
  CHECK(swat3_vfs_inflate(short_tail, sizeof short_tail - 1, out, sizeof out, &size) != 0);
  return 0;
}

int main(void)
{
  if (test_ccm() != 0 || test_scn_entities() != 0 || test_scn_compiled_portals() != 0)
    return 1;
  if (test_world_texture_scope() != 0)
    return 1;
  if (test_vfs_and_dat() != 0 || test_memory_zip_deflate() != 0)
    return 1;
  if (test_inflate_block_boundaries() != 0)
    return 1;
  if (test_indexed_bmp() != 0 || test_bmp_and_scn_and_cmp() != 0)
    return 1;
  return 0;
}
