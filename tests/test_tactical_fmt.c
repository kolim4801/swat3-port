/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "fmt/fmt.h"
#include "fmt/mission.h"
#include "render/raster3d.h"
#include "vfs/vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { \
  fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; \
} } while (0)

static int synthetic_text(void)
{
  const char script[] =
    "Script {\r\nCmd prop Dispatch((1, 2), target) wait 4 // note\r\n"
    "Sleep 0.25\r\nStop\r\n}\r\n";
  const char malformed[] = "Script {\nCmd prop Dispatch((1, 2), target\n}\n";
  const char ui[] =
    "Menu\n{ Nxt Current Sent New\n"
    "1 2 0 text actor verb case before after 3 2 1 0 5\n"
    "1 2 0 other actor verb case before after 3 2 1 0 5 4\n}\n";
  const char chat[] = "{\n20\t1\tLabel with spaces\tFree text // here.\t\t4\n}\n";
  const char officers[] =
    "For example, a source preamble.\nOfficers {\n0 A 1 0 X face (0,0,0,0)\n}\n"
    "Strings {\nExample Last Name (Tag)\n[Officer_Bio]\n"
    "A brace } and // in prose.\nSecond line.\n[end]\n}\ne";
  struct swat3_mission_text doc;
  size_t line;

  CHECK(!swat3_fmt_parse_mission_text(script, sizeof script - 1, SWAT3_MOVE_SCRIPT, &doc, &line));
  CHECK(doc.nrows == 3 && doc.rows[0].nfields == 5);
  CHECK(!strcmp(doc.fields[2], "Dispatch((1, 2), target)"));
  swat3_fmt_free_mission_text(&doc);
  CHECK(swat3_fmt_parse_mission_text(malformed, sizeof malformed - 1, SWAT3_MOVE_SCRIPT, &doc, &line));
  CHECK(line == 2 && !doc.blocks && !doc.rows && !doc.storage);

  CHECK(!swat3_fmt_parse_mission_text(ui, sizeof ui - 1, SWAT3_TACTICAL_UI, &doc, &line));
  CHECK(doc.nrows == 2 && doc.rows[0].nfields == 14 && doc.rows[1].nfields == 15);
  CHECK(!strcmp(doc.fields[0], doc.fields[14]) && !strcmp(doc.fields[1], doc.fields[15]));
  swat3_fmt_free_mission_text(&doc);

  CHECK(!swat3_fmt_parse_mission_text(chat, sizeof chat - 1, SWAT3_CUSTOM_CHAT, &doc, &line));
  CHECK(doc.nrows == 1 && doc.rows[0].nfields == 6);
  CHECK(!strcmp(doc.fields[2], "Label with spaces") && !strcmp(doc.fields[3], "Free text // here."));
  CHECK(!strcmp(doc.fields[4], ""));
  swat3_fmt_free_mission_text(&doc);

  CHECK(!swat3_fmt_parse_mission_text(officers, sizeof officers - 1, SWAT3_OFFICERS, &doc, &line));
  CHECK(doc.nblocks == 2 && doc.nrows == 3 && doc.rows[2].line == 7);
  CHECK(!strcmp(doc.fields[8], "Last Name (Tag)"));
  CHECK(!strcmp(doc.fields[10], "A brace } and // in prose.\nSecond line."));
  swat3_fmt_free_mission_text(&doc);
  return 0;
}

static void le32(uint8_t *p, uint32_t n)
{
  for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(n >> (8 * i));
}

static int synthetic_binary(void)
{
  uint8_t wal[185] = "example";
  memcpy(wal + 56, "next", 4);
  le32(wal + 32, 8);
  le32(wal + 36, 8);
  le32(wal + 40, 100);
  le32(wal + 44, 164);
  le32(wal + 48, 180);
  le32(wal + 52, 184);
  le32(wal + 88, 17);
  le32(wal + 92, 23);
  le32(wal + 96, 42);
  wal[184] = 255;
  struct swat3_wal image;
  CHECK(!swat3_fmt_load_wal(wal, sizeof wal, &image));
  CHECK(!strcmp(image.name, "example") && !strcmp(image.next_name, "next"));
  CHECK(image.flags == 17 && image.contents == 23 && image.value == 42);
  CHECK(image.mips[1].w == 4 && image.mips[1].h == 4 && image.mips[1].indices == wal + 164);
  CHECK(image.mips[3].w == 1 && image.mips[3].indices[0] == 255);
  CHECK(swat3_fmt_load_wal(wal, sizeof wal - 1, &image) && !image.mips[0].indices);
  le32(wal + 44, 163);
  CHECK(swat3_fmt_load_wal(wal, sizeof wal, &image));

  const char name[] = "a.bmp";
  const uint8_t packets[] = { 0x83, 7, 1, 0, 4, 1, 2, 3, 0 };
  const uint8_t expected[] = { 7, 7, 7, 0, 1, 2, 3, 0 };
  uint8_t jbf[1024 + 4 + sizeof name - 1 + 64 + sizeof packets] = "JASC BROWS FILE";
  jbf[16] = 1;
  jbf[18] = 3;
  le32(jbf + 19, 1);
  memcpy(jbf + 23, "dir", 3);
  le32(jbf + 1024, sizeof name - 1);
  memcpy(jbf + 1028, name, sizeof name - 1);
  uint8_t *meta = jbf + 1028 + sizeof name - 1;
  le32(meta, 9);
  le32(meta + 4, 6);
  le32(meta + 8, 24);
  uint8_t *dib = meta + 24;
  le32(dib, 40);
  le32(dib + 4, 3);
  le32(dib + 8, 2);
  le32(dib + 12, 0x00080001);
  le32(dib + 20, sizeof expected);
  memcpy(dib + 40, packets, sizeof packets);
  struct swat3_jbf cache;
  CHECK(!swat3_fmt_load_jbf(jbf, sizeof jbf, &cache));
  CHECK(cache.nentries == 1 && !strcmp(cache.directory, "dir"));
  const struct swat3_jbf_entry *e = cache.entries;
  CHECK(e->name_len == 5 && !memcmp(e->name, name, 5));
  CHECK(e->source_w == 9 && e->source_h == 6 && e->source_bits == 24);
  CHECK(e->w == 3 && e->h == 2 && e->stride == 4 && e->image_bytes == sizeof expected);
  uint8_t pixels[sizeof expected];
  CHECK(swat3_fmt_unpack_jbf_thumbnail(e, pixels, sizeof pixels - 1));
  CHECK(!swat3_fmt_unpack_jbf_thumbnail(e, pixels, sizeof pixels));
  CHECK(!memcmp(pixels, expected, sizeof pixels));
  swat3_fmt_free_jbf(&cache);
  CHECK(swat3_fmt_load_jbf(jbf, sizeof jbf - 1, &cache) && !cache.entries);
  dib[40] = 0x89;
  CHECK(swat3_fmt_load_jbf(jbf, sizeof jbf, &cache) && !cache.nentries);

  /* Minimal 10x6 Baseline SOF0 JPEG with APP13 thumbnail decoy + partial edge MCU clipping. */
  const uint8_t jpg_10x6[] = {
    0xff, 0xd8, /* SOI */
    0xff, 0xed, 0x00, 0x0c, 'P', 'h', 'o', 't', 0xff, 0xc0, 0x00, 0x03, 0x70, 0x70, /* APP13 */
    0xff, 0xdb, 0x00, 0x43, 0x00, /* DQT tq=0 pq=0, Q0=64 */
    64, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
     1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
     1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
     1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    0xff, 0xc0, 0x00, 0x0b, 8, 0, 6, 0, 10, 1, 1, 0x11, 0, /* SOF0: 10x6, 1 comp */
    0xff, 0xc4, 0x00, 0x27, /* DHT DC0 + AC0 */
    0x00, 1, 1, 0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0x00, 0x01,
    0x10, 1, 0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0x00,
    0xff, 0xda, 0x00, 0x08, 1, 1, 0x00, 0, 63, 0, /* SOS */
    0x2b, /* MCU0: DC=0 (128), EOB; MCU1: DC=+1 (+8 -> 136), EOB */
    0xff, 0xd9
  };
  struct swat3_image jimg = {0};
  CHECK(swat3_fmt_load_image(jpg_10x6, sizeof jpg_10x6, 0, &jimg) == 0);
  CHECK(jimg.w == 10u && jimg.h == 6u && jimg.px != NULL);
  CHECK((jimg.px[0] >> 24) == 128u && (jimg.px[7] >> 24) == 128u);
  CHECK((jimg.px[8] >> 24) == 136u && (jimg.px[9] >> 24) == 136u);
  CHECK((jimg.px[5u * 10u + 9u] >> 24) == 136u);
  swat3_fmt_free_image(&jimg);

  /* Progressive SOF2 and truncated JPEGs fail cleanly with zero leaks. */
  uint8_t bad_jpg[sizeof jpg_10x6];
  memcpy(bad_jpg, jpg_10x6, sizeof bad_jpg);
  CHECK(swat3_fmt_load_jpg(bad_jpg, sizeof bad_jpg - 3u, &jimg) != 0 && jimg.px == NULL);
  CHECK(bad_jpg[85] == 0xffu && bad_jpg[86] == 0xc0u);
  bad_jpg[86] = 0xc2u; /* SOF2 progressive marker */
  CHECK(swat3_fmt_load_jpg(bad_jpg, sizeof bad_jpg, &jimg) != 0 && jimg.px == NULL);

  /* Mounted VFS test: mission JPG + sample_1 WAL + WC.PAL + missing fallback. */
  const char *tmp_base = getenv("TMPDIR");
  if (!tmp_base || !*tmp_base)
    tmp_base = "/srv/storage/tmp";
  char root_tmpl[256];
  snprintf(root_tmpl, sizeof root_tmpl, "%s/swat3_d23_XXXXXX", tmp_base);
  char *root_dir = mkdtemp(root_tmpl);
  CHECK(root_dir != NULL);

  char d_mis[300], d_sw[300], d_tx[300], d_s1[300], d_tl[300], d_wc[300];
  char p_zip[340], p_wal[340], p_pal[340];
  snprintf(d_mis, sizeof d_mis, "%s/Missions", root_dir);
  snprintf(d_sw, sizeof d_sw, "%s/swatdata", root_dir);
  snprintf(d_tx, sizeof d_tx, "%s/swatdata/textures", root_dir);
  snprintf(d_s1, sizeof d_s1, "%s/swatdata/textures/sample_1", root_dir);
  snprintf(d_tl, sizeof d_tl, "%s/tools", root_dir);
  snprintf(d_wc, sizeof d_wc, "%s/tools/worldcraft", root_dir);
  CHECK(mkdir(d_mis, 0755) == 0 && mkdir(d_sw, 0755) == 0 && mkdir(d_tx, 0755) == 0 &&
        mkdir(d_s1, 0755) == 0 && mkdir(d_tl, 0755) == 0 && mkdir(d_wc, 0755) == 0);
  snprintf(p_zip, sizeof p_zip, "%s/jpgwal.zip", d_mis);
  snprintf(p_wal, sizeof p_wal, "%s/only_wal.wal", d_s1);
  snprintf(p_pal, sizeof p_pal, "%s/wc.pal", d_wc);

  /* Build a stored-ZIP archive containing mission/textures/wall_jpg.jpg. */
  {
    const char zname[] = "mission/textures/wall_jpg.jpg";
    const size_t nlen = sizeof zname - 1u;
    const size_t data_len = sizeof jpg_10x6;
    FILE *fp = fopen(p_zip, "wb");
    CHECK(fp != NULL);
    uint8_t lh[30] = { 0x50, 0x4b, 0x03, 0x04, 20, 0, 0, 0, 0, 0 };
    le32(lh + 18, (uint32_t)data_len);
    le32(lh + 22, (uint32_t)data_len);
    lh[26] = (uint8_t)(nlen & 0xffu);
    lh[27] = (uint8_t)(nlen >> 8);
    CHECK(fwrite(lh, 1, sizeof lh, fp) == sizeof lh);
    CHECK(fwrite(zname, 1, nlen, fp) == nlen);
    CHECK(fwrite(jpg_10x6, 1, data_len, fp) == data_len);
    uint32_t cd_off = (uint32_t)(sizeof lh + nlen + data_len);
    uint8_t cd[46] = { 0x50, 0x4b, 0x01, 0x02, 20, 0, 20, 0, 0, 0, 0, 0 };
    le32(cd + 20, (uint32_t)data_len);
    le32(cd + 24, (uint32_t)data_len);
    cd[28] = (uint8_t)(nlen & 0xffu);
    cd[29] = (uint8_t)(nlen >> 8);
    CHECK(fwrite(cd, 1, sizeof cd, fp) == sizeof cd);
    CHECK(fwrite(zname, 1, nlen, fp) == nlen);
    uint32_t cd_sz = (uint32_t)(sizeof cd + nlen);
    uint8_t eocd[22] = { 0x50, 0x4b, 0x05, 0x06 };
    eocd[8] = 1;
    eocd[10] = 1;
    le32(eocd + 12, cd_sz);
    le32(eocd + 16, cd_off);
    CHECK(fwrite(eocd, 1, sizeof eocd, fp) == sizeof eocd);
    fclose(fp);
  }
  /* Build a 8x8 WAL file with indices[0]=1, indices[1]=255 and write WC.PAL. */
  wal[100] = 1u;
  wal[101] = 255u;
  le32(wal + 44, 164u); /* restore valid mip 1 offset after invalid test above */
  {
    FILE *fp = fopen(p_wal, "wb");
    CHECK(fp && fwrite(wal, 1, sizeof wal, fp) == sizeof wal);
    fclose(fp);
    uint8_t pal768[768] = {0};
    pal768[1 * 3 + 0] = 20u; pal768[1 * 3 + 1] = 200u; pal768[1 * 3 + 2] = 40u;
    pal768[255 * 3 + 0] = 255u; pal768[255 * 3 + 1] = 0u; pal768[255 * 3 + 2] = 255u;
    fp = fopen(p_pal, "wb");
    CHECK(fp && fwrite(pal768, 1, sizeof pal768, fp) == sizeof pal768);
    fclose(fp);
  }

  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, root_dir) == 0);
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, vfs);
  swat3_tex_cache_use_map(&tc, "jpgwal");
  const struct swat3_tex_entry *e_jpg = swat3_tex_cache_world_entry(&tc, "wall_jpg");
  CHECK(e_jpg && !e_jpg->is_wal && e_jpg->img.w == 10u && e_jpg->img.h == 6u);
  const struct swat3_tex_entry *e_wal = swat3_tex_cache_world_entry(&tc, "only_wal");
  CHECK(e_wal && e_wal->is_wal && e_wal->wal_flags == 17u &&
        e_wal->img.w == 8u && e_wal->img.h == 8u);
  CHECK(e_wal->img.px[0] == ((20u << 24) | (200u << 16) | (40u << 8) | 0xffu));
  CHECK((e_wal->img.px[1] & 0xffu) == 0u);
  const struct swat3_tex_entry *e_miss = swat3_tex_cache_world_entry(&tc, "missing_mat_xyz");
  CHECK(e_miss && !e_miss->is_wal && e_miss->img.w == 32u && e_miss->img.h == 32u);
  swat3_tex_cache_free(&tc);
  swat3_vfs_destroy(vfs);

  unlink(p_zip); unlink(p_wal); unlink(p_pal);
  rmdir(d_wc); rmdir(d_tl); rmdir(d_s1); rmdir(d_tx); rmdir(d_sw); rmdir(d_mis); rmdir(root_dir);
  return 0;
}

struct table_case {
  const char *file;
  enum swat3_mission_format format;
  size_t nblocks;
  size_t rows[4];
};

/* The shipped ammo and armor fields are whitespace-delimited, with each
 * tuple kept together. Compare every column in order against the raw row. */
static int check_ammo_source(const char *src, const struct swat3_mission_text *doc)
{
  size_t line = 1;
  for (size_t i = 0; i < doc->nrows; i++) {
    const struct swat3_mission_row *row = &doc->rows[i];
    CHECK(row->line >= line);
    while (line < row->line) {
      src = strpbrk(src, "\r\n");
      CHECK(src);
      if (src[0] == '\r' && src[1] == '\n') src++;
      src++;
      line++;
    }
    const char *field = src;
    for (size_t j = 0; j < row->nfields; j++) {
      field += strspn(field, " \t");
      size_t n = strcspn(field, " \t\r\n");
      const char *parsed = doc->fields[row->first_field + j];
      if (!n || strlen(parsed) != n || memcmp(field, parsed, n)) {
        fprintf(stderr, "Ammo/armor source line %zu, column %zu differs\n", line, j + 1);
        return 1;
      }
      field += n;
    }
    field += strspn(field, " \t");
    CHECK(!*field || *field == '\r' || *field == '\n' || !strncmp(field, "//", 2));
  }
  return 0;
}

static int check_ammo_sections(const struct swat3_mission_text *doc)
{
  static const enum swat3_mission_section sections[] = {
    SWAT3_SECTION_AMMO_DEFS, SWAT3_SECTION_AMMO_BODY, SWAT3_SECTION_AMMO_MATERIALS
  };
  static const size_t widths[] = {9, 1 + 21, 1 + 12};
  for (size_t i = 0; i < 3; i++) {
    const struct swat3_mission_block *block = &doc->blocks[i];
    CHECK(block->section == sections[i]);
    for (size_t j = 0; j < block->nrows; j++)
      CHECK(doc->rows[block->first_row + j].nfields == widths[i]);
  }

  const struct swat3_mission_block *defs = &doc->blocks[0];
  for (size_t i = 0; i < defs->nrows; i++) {
    const char *type = doc->fields[doc->rows[defs->first_row + i].first_field];
    for (size_t j = 0; j < 3; j++) {
      const struct swat3_mission_block *block = &doc->blocks[j];
      size_t matches = 0;
      for (size_t k = 0; k < block->nrows; k++) {
        const char *key = doc->fields[doc->rows[block->first_row + k].first_field];
        matches += !strcmp(type, key);
      }
      if (matches != 1)
        fprintf(stderr, "%s: %zu records for %s\n", block->name, matches, type);
      CHECK(matches == 1);
    }
  }
  return 0;
}

static int check_armor_zones(const struct swat3_mission_text *doc)
{
  static const char *const zones[] = {
    "Head", "Neck", "Chest", "Abdomen", "Pelvis",
    "RightShoulder", "RightElbow", "RightForearm", "RightHand",
    "LeftShoulder", "LeftElbow", "LeftForearm", "LeftHand",
    "RightThigh", "RightKnee", "RightShin", "RightFoot",
    "LeftThigh", "LeftKnee", "LeftShin", "LeftFoot"
  };
  const struct swat3_mission_block *block = &doc->blocks[0];
  CHECK(block->section == SWAT3_SECTION_ARMOR_BODY);
  CHECK(block->nrows == sizeof zones / sizeof zones[0]);
  for (size_t i = 0; i < block->nrows; i++) {
    const struct swat3_mission_row *row = &doc->rows[block->first_row + i];
    CHECK(row->nfields == 8 && !strcmp(doc->fields[row->first_field], zones[i]));
  }
  return 0;
}

static int check_table(struct swat3_vfs *vfs, const char *directory, const struct table_case *test)
{
  char path[160];
  int n = snprintf(path, sizeof path, "%s%s", directory, test->file);
  CHECK(n > 0 && (size_t)n < sizeof path);
  uint8_t *buf;
  size_t len, line;
  CHECK(!swat3_vfs_slurp(vfs, path, &buf, &len));
  struct swat3_mission_text doc;
  int rc = swat3_fmt_parse_mission_text((const char *)buf, len, test->format, &doc, &line);
  if (!rc && (test->format == SWAT3_AMMO || test->format == SWAT3_CLASS_ARMOR))
    rc = check_ammo_source((const char *)buf, &doc);
  free(buf);
  if (rc) {
    fprintf(stderr, "%s: table check failed (parser error line %zu)\n", path, line);
    swat3_fmt_free_mission_text(&doc);
    return 1;
  }
  CHECK(doc.nblocks == test->nblocks);
  for (size_t i = 0; i < doc.nblocks; i++) {
    if (test->rows[i] && doc.blocks[i].nrows != test->rows[i])
      fprintf(stderr, "%s %s: %zu rows (expected %zu)\n",
              path, doc.blocks[i].name, doc.blocks[i].nrows, test->rows[i]);
    CHECK(!test->rows[i] || doc.blocks[i].nrows == test->rows[i]);
  }
  if (test->format == SWAT3_AMMO)
    rc = check_ammo_sections(&doc);
  if (test->format == SWAT3_CLASS_ARMOR)
    rc = check_armor_zones(&doc);
  if (rc) fprintf(stderr, "%s: unexpected ammo/armor layout\n", path);
  swat3_fmt_free_mission_text(&doc);
  return rc;
}

static int check_wal(struct swat3_vfs *vfs, const char *path)
{
  uint8_t *data;
  size_t len;
  CHECK(!swat3_vfs_slurp(vfs, path, &data, &len));
  struct swat3_wal wal;
  int rc = swat3_fmt_load_wal(data, len, &wal);
  if (rc) fprintf(stderr, "%s: invalid WAL\n", path);
  free(data);
  CHECK(!rc);
  return 0;
}

static int owner(struct swat3_vfs *vfs)
{
  static const struct table_case global[] = {
    { "guns.dat", SWAT3_GUNS, 1, {46} },
    { "ammodefs.dat", SWAT3_AMMO, 3, {11, 11, 11} },
    { "Items.dat", SWAT3_ITEMS, 1, {43} },
    { "characters.dat", SWAT3_GLOBAL_CHARACTERS, 1, {360} },
    { "OFFICERS.DAT", SWAT3_OFFICERS, 2, {67, 265} },
    { "config.dat", SWAT3_CONFIG, 1, {139} },
    { "EntTemplates.dat", SWAT3_ENTITY_TEMPLATES, 1, {37} },
    { "EFFECTS.DAT", SWAT3_MISSION_EFFECTS, 1, {288} },
    { "SOUNDS.DAT", SWAT3_SOUNDS, 2, {6, 302} },
    { "SKINS.DAT", SWAT3_GLOBAL_SKINS, 1, {271} },
    { "Sprites.dat", SWAT3_MISSION_SPRITES, 1, {176} },
    { "movescript.dat", SWAT3_MOVE_SCRIPT, 1, {26} },
    { "camo.dat", SWAT3_CAMO, 2, {12, 154} },
    { "UIDeathmatch.dat", SWAT3_TACTICAL_UI, 3, {11, 12, 9} },
    { "UIDMLead.dat", SWAT3_TACTICAL_UI, 3, {11, 11, 79} },
    { "UIDMOfficer.dat", SWAT3_TACTICAL_UI, 3, {11, 14, 216} },
    { "UIOfficer.dat", SWAT3_TACTICAL_UI, 3, {11, 15, 221} },
    { "UIOfficerLead.dat", SWAT3_TACTICAL_UI, 3, {11, 12, 100} },
    { "mpmodels.dat", SWAT3_MP_MODELS, 2, {10, 10} }
  };
  static const char *classes[] = {
    "bf1", "bg1", "bg2", "bg3", "fh1", "fh2", "kid", "mh1", "mh2", "prh", "swt", "tac"
  };
  static const char *armor[] = {
    "assaulter", "default", "eliminator", "enforcer", "guardian", "intruder", "operator",
    "predator", "prowler", "raider", "silencer", "swt", "tac"
  };
  static const struct { const char *path; size_t count; } caches[] = {
    { "SWATDATA/Shellart/Prompts/Restore/PSPBRWSE.JBF", 5 },
    { "SWATDATA/Textures/GlobalDecals/pspbrwse.jbf", 43 },
    { "SWATDATA/Textures/GlobalSprites/pspbrwse.jbf", 74 }
  };
  for (size_t i = 0; i < sizeof global / sizeof global[0]; i++)
    CHECK(!check_table(vfs, "SWATDATA/Data/Global/", &global[i]));
  for (size_t i = 0; i < sizeof classes / sizeof classes[0]; i++) {
    char file[32];
    snprintf(file, sizeof file, "%s_data.dat", classes[i]);
    struct table_case test = { file, SWAT3_CLASS_DATA, 4, {0} };
    CHECK(!check_table(vfs, "SWATDATA/Data/Classes/", &test));
  }
  for (size_t i = 0; i < sizeof armor / sizeof armor[0]; i++) {
    char file[32];
    snprintf(file, sizeof file, "%s_armor.dat", armor[i]);
    struct table_case test = { file, SWAT3_CLASS_ARMOR, 1, {21} };
    CHECK(!check_table(vfs, "SWATDATA/Data/Classes/", &test));
  }
  struct table_case chat = { "CustomChat.dat", SWAT3_CUSTOM_CHAT, 1, {45} };
  CHECK(!check_table(vfs, "", &chat));
  for (size_t i = 0; i < sizeof caches / sizeof caches[0]; i++) {
    uint8_t *data;
    size_t len;
    CHECK(!swat3_vfs_slurp(vfs, caches[i].path, &data, &len));
    struct swat3_jbf cache;
    CHECK(!swat3_fmt_load_jbf(data, len, &cache) && cache.nentries == caches[i].count);
    for (size_t j = 0; j < cache.nentries; j++) {
      const struct swat3_jbf_entry *e = &cache.entries[j];
      uint8_t *indices = malloc(e->image_bytes);
      CHECK(indices && e->ordinal == j);
      CHECK(!swat3_fmt_unpack_jbf_thumbnail(e, indices, e->image_bytes));
      free(indices);
    }
    swat3_fmt_free_jbf(&cache);
    free(data);
  }
  CHECK(!check_wal(vfs, "SWATDATA/Textures/sample_1/1_24inchflofix.wal"));

  /* PAR-D23 owner checks: archived Mission JPGs + sample_1 WAL + WC.PAL via tex cache. */
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, vfs);
  swat3_tex_cache_use_map(&tc, "civilunrest");
  const struct swat3_tex_entry *e_cu = swat3_tex_cache_world_entry(&tc, "city_conc02");
  CHECK(e_cu && !e_cu->is_wal && e_cu->img.w == 256u && e_cu->img.h == 256u);
  swat3_tex_cache_use_map(&tc, "missionk");
  const struct swat3_tex_entry *e_mk = swat3_tex_cache_world_entry(&tc, "door60s");
  CHECK(e_mk && !e_mk->is_wal && e_mk->img.w == 458u && e_mk->img.h == 200u);
  const struct swat3_tex_entry *e_w4 = swat3_tex_cache_world_entry(&tc, "1_walldec_4");
  CHECK(e_w4 && e_w4->is_wal && tc.has_wal_palette &&
        e_w4->img.w > 0u && e_w4->img.h > 0u);
  const struct swat3_tex_entry *e_grw = swat3_tex_cache_world_entry(&tc, "1_grate.wal");
  CHECK(e_grw && e_grw->is_wal && e_grw->img.w == 128u && e_grw->img.h == 128u);
  swat3_tex_cache_free(&tc);
  return 0;
}

static int wal_list(struct swat3_vfs *vfs)
{
  char path[512];
  size_t files = 0;
  while (fgets(path, sizeof path, stdin)) {
    size_t n = strcspn(path, "\r\n");
    CHECK(path[n]);
    path[n] = '\0';
    CHECK(!check_wal(vfs, path));
    files++;
  }
  CHECK(!ferror(stdin) && files == 318);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc == 1) return synthetic_text() || synthetic_binary();
  if (argc != 2 || (strcmp(argv[1], "--owner") && strcmp(argv[1], "--wal-list"))) return 2;
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  if (!root || !*root) return 77;
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && !swat3_vfs_mount_gamedata(vfs, root));
  int rc = !strcmp(argv[1], "--owner") ? owner(vfs) : wal_list(vfs);
  swat3_vfs_destroy(vfs);
  return rc;
}
