/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "fmt/swat4_ini.h"
#include "fmt/ue2pkg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { \
  fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; \
} } while (0)

struct mem_buf {
  uint8_t *d;
  size_t len, cap;
};

static int mb_grow(struct mem_buf *b, size_t add)
{
  if (b->len + add <= b->cap)
    return 0;
  size_t ncap = b->cap ? b->cap * 2u : 256u;
  while (ncap < b->len + add)
    ncap *= 2u;
  uint8_t *nd = realloc(b->d, ncap);
  if (!nd)
    return -1;
  b->d = nd;
  b->cap = ncap;
  return 0;
}

static int mb_push(struct mem_buf *b, const void *src, size_t n)
{
  if (mb_grow(b, n) != 0)
    return -1;
  if (n > 0)
    memcpy(b->d + b->len, src, n);
  b->len += n;
  return 0;
}

static void mb_u8(struct mem_buf *b, uint8_t v) { mb_push(b, &v, 1); }
static void mb_u16(struct mem_buf *b, uint16_t v)
{
  uint8_t t[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
  mb_push(b, t, 2);
}
static void mb_u32(struct mem_buf *b, uint32_t v)
{
  uint8_t t[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
  mb_push(b, t, 4);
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
  if (u)
    b0 |= 0x40u;
  mb_u8(b, b0);
  while (u) {
    uint8_t bx = (uint8_t)(u & 0x7fu);
    u >>= 7;
    if (u)
      bx |= 0x80u;
    mb_u8(b, bx);
  }
}
static void mb_vengeance_prefix(struct mem_buf *b)
{
  mb_u32(b, 3u);
  mb_u32(b, 0u);
  mb_u32(b, 1u);
}

static int write_txt(const char *path, const char *s)
{
  FILE *f = fopen(path, "wb");
  if (!f) return -1;
  int rc = fputs(s, f);
  return fclose(f) || rc == EOF ? -1 : 0;
}

static int test_synthetic_ini_and_catalog(void)
{
  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/srv/storage/tmp";
  char root[320], cdir[340], cs[360], cm[360], edir[340], es[360], em[360];
  CHECK(snprintf(root, sizeof root, "%s/swat4ini-XXXXXX", tmp) < (int)sizeof root &&
        mkdtemp(root));
  snprintf(cdir, sizeof cdir, "%s/Content", root);
  snprintf(cs, sizeof cs, "%s/System", cdir);
  snprintf(cm, sizeof cm, "%s/Maps", cdir);
  snprintf(edir, sizeof edir, "%s/ContentExpansion", root);
  snprintf(es, sizeof es, "%s/System", edir);
  snprintf(em, sizeof em, "%s/Maps", edir);
  CHECK(!mkdir(cdir, 0700) && !mkdir(cs, 0700) && !mkdir(cm, 0700) &&
        !mkdir(edir, 0700) && !mkdir(es, 0700) && !mkdir(em, 0700));

  char p_mis_b[400], p_gui_b[400], p_mo_b[400], p_os_b[400], p_oi_b[400], p_ld_b[400], p_s4m[400];
  snprintf(p_mis_b, sizeof p_mis_b, "%s/SwatMissions.ini", cs);
  snprintf(p_gui_b, sizeof p_gui_b, "%s/DefSwatGUIState.ini", cs);
  snprintf(p_mo_b, sizeof p_mo_b, "%s/MissionObjectives.ini", cs);
  snprintf(p_os_b, sizeof p_os_b, "%s/ObjectiveSpecs.ini", cs);
  snprintf(p_oi_b, sizeof p_oi_b, "%s/ObjectiveSpecs.int", cs);
  snprintf(p_ld_b, sizeof p_ld_b, "%s/Leadership.ini", cs);
  snprintf(p_s4m, sizeof p_s4m, "%s/SP-Alpha.s4m", cm);

  char p_mis_e[400], p_gui_e[400], p_mo_e[400], p_os_e[400], p_oi_e[400], p_ld_e[400], p_s4m_e[400];
  snprintf(p_mis_e, sizeof p_mis_e, "%s/SwatMissions.ini", es);
  snprintf(p_gui_e, sizeof p_gui_e, "%s/DefSwatGUIState.ini", es);
  snprintf(p_mo_e, sizeof p_mo_e, "%s/MissionObjectives.ini", es);
  snprintf(p_os_e, sizeof p_os_e, "%s/ObjectiveSpecs.ini", es);
  snprintf(p_oi_e, sizeof p_oi_e, "%s/ObjectiveSpecs.int", es);
  snprintf(p_ld_e, sizeof p_ld_e, "%s/Leadership.ini", es);
  snprintf(p_s4m_e, sizeof p_s4m_e, "%s/SP-Beta.s4m", em);

  CHECK(!write_txt(p_s4m, "dummy") && !write_txt(p_s4m_e, "dummy"));
  CHECK(!write_txt(p_gui_b,
    "\xef\xbb\xbf[SwatGame.SwatGUIConfig]\r\n"
    "; sample campaign list\r\n"
    "LastMissionPlayedFriendlyName=\"Synth Training\"\r\n"
    "MissionName=\"SP-Alpha\"\r\n"
    "FriendlyName=\"Alpha Facility\"\r\n"));
  CHECK(!write_txt(p_mis_b,
    "[SP-Training]\r\nLoadingImage=material'gui_tex.load_tr'\r\n"
    "[SP-alpha]\r\nMapName=SP-Alpha\r\nThumbnail=Texture'gui_tex.thumb_a'\r\n"
    "EntryOptionTitle=North Gate \r\nEntryOptionTitle=South Alley\r\n"
    "BriefingText=Line one.\r\nBriefingText=|Line two.\r\n"));
  CHECK(!write_txt(p_mo_b,
    "[SP-Alpha]\r\nObjectiveName=Secure_Alpha\r\nObjectiveClass=SwatObjectives.Do_Special\r\n"));
  CHECK(!write_txt(p_os_b,
    "[Secure_Alpha]\r\nIsPrimaryObjective=true\r\nIsHidden=false\r\nTime=90\r\n"));
  CHECK(!write_txt(p_oi_b,
    "[Secure_Alpha]\r\nDescription=Complete the synthetic objective\r\n"));
  CHECK(!write_txt(p_ld_b,
    "[SwatGame.Procedures]\r\nProcedureClass=class'SwatProcedures.Procedure_CompleteMission'\r\n"
    "[SwatProcedures.Procedure_CompleteMission]\r\nBonus=40\r\nIsABonus=True\r\n"));

  CHECK(!write_txt(p_gui_e,
    "[SwatGame.SwatGUIConfig]\r\n"
    "MissionName=\"SP-Beta\"\r\n"
    "FriendlyName=\"Beta Station\"\r\n"
    "MissionEquipment=class'SwatEquipment.Stingray'\r\n"));
  CHECK(!write_txt(p_mis_e,
    "[SP-Beta]\r\nThumbnail=Texture'gui_tex2.thumb_b'\r\n"));
  CHECK(!write_txt(p_mo_e,
    "[SP-Beta]\r\nObjectiveName=Secure_Alpha\r\nObjectiveClass=SwatObjectives.Do_Special\r\n"));
  CHECK(!write_txt(p_os_e, ""));
  CHECK(!write_txt(p_oi_e, ""));
  CHECK(!write_txt(p_ld_e,
    "[SwatGame.Procedures]\r\nProcedureClass=class'SwatProcedures.Procedure_CompleteMission'\r\n"
    "ProcedureClass=class'SwatProcedures.Procedure_NoHostageKilled'\r\n"
    "[SwatProcedures.Procedure_CompleteMission]\r\nBonus=40\r\nIsABonus=True\r\n"
    "[SwatProcedures.Procedure_NoHostageKilled]\r\nPenaltyPerHostage=-15\r\n"));

  char resolved[512];
  CHECK(swat4_resolve_path(root, "content\\maps\\sp-alpha.S4M", resolved, sizeof resolved) == 0);
  CHECK(swat4_resolve_path(root, "content/../etc/passwd", resolved, sizeof resolved) != 0);

  struct swat4_catalog cat;
  CHECK(swat4_catalog_load(root, &cat) == 0);
  CHECK(cat.has_expansion == 1 && cat.nmissions == 3u && cat.nprocedures == 2u);
  const struct swat4_mission_info *ma = swat4_catalog_find_mission(&cat, "sp-alpha");
  const struct swat4_mission_info *mb = swat4_catalog_find_mission(&cat, "SP-BETA");
  CHECK(ma && mb);
  CHECK(strcmp(ma->friendly_name, "Alpha Facility") == 0);
  CHECK(strcmp(ma->thumbnail_pkg, "gui_tex") == 0 && strcmp(ma->thumbnail_obj, "thumb_a") == 0);
  CHECK(ma->nentries == 2 && strcmp(ma->entry_titles[0], "North Gate") == 0);
  CHECK(ma->nbriefing_lines == 2 && strcmp(ma->briefing_lines[1], "Line two.") == 0);
  CHECK(ma->nobjectives == 1 && ma->objectives[0].is_primary == 1 && ma->objectives[0].time_limit == 90);
  CHECK(strcmp(mb->unlock_equipment_class, "SwatEquipment.Stingray") == 0);
  CHECK(cat.procedures[0].is_bonus == 1 && cat.procedures[0].value == 40);
  CHECK(cat.procedures[1].is_bonus == 0 && cat.procedures[1].value == -15);
  swat4_catalog_free(&cat);

  unlink(p_s4m); unlink(p_s4m_e);
  unlink(p_mis_b); unlink(p_gui_b); unlink(p_mo_b); unlink(p_os_b); unlink(p_oi_b); unlink(p_ld_b);
  unlink(p_mis_e); unlink(p_gui_e); unlink(p_mo_e); unlink(p_os_e); unlink(p_oi_e); unlink(p_ld_e);
  rmdir(cm); rmdir(cs); rmdir(cdir);
  rmdir(em); rmdir(es); rmdir(edir);
  rmdir(root);
  return 0;
}

static int test_compact_index_vectors(void)
{
  static const int32_t vecs[] = { 0, 1, -1, 63, 64, -64, 8191, 8192, -8192, 16384, -1048576 };
  struct mem_buf b = {0};
  for (size_t i = 0; i < sizeof vecs / sizeof vecs[0]; i++) {
    b.len = 0;
    mb_ci(&b, vecs[i]);
    size_t pos = 0;
    int32_t got = 123456;
    CHECK(swat4_ue2_read_compact_index(b.d, b.len, &pos, &got) == 0);
    CHECK(pos == b.len && got == vecs[i]);
  }
  free(b.d);
  uint8_t trunc[2] = { 0x41u, 0x81u };
  size_t pos = 0;
  int32_t dummy = 0;
  CHECK(swat4_ue2_read_compact_index(trunc, sizeof trunc, &pos, &dummy) != 0);
  return 0;
}

static void prop_none(struct mem_buf *b, int32_t none_idx)
{
  mb_ci(b, none_idx);
}
static void prop_u8(struct mem_buf *b, int32_t name_idx, uint8_t val)
{
  mb_ci(b, name_idx);
  mb_u8(b, 0x01u); /* size_code=0 (1B), type=1 (Byte) */
  mb_u8(b, val);
}
static void prop_i32(struct mem_buf *b, int32_t name_idx, int32_t val)
{
  mb_ci(b, name_idx);
  mb_u8(b, 0x22u); /* size_code=2 (4B), type=2 (Int) */
  mb_u32(b, (uint32_t)val);
}
static void prop_bool(struct mem_buf *b, int32_t name_idx, int val)
{
  mb_ci(b, name_idx);
  mb_u8(b, (uint8_t)(0x03u | (val ? 0x80u : 0u)));
}
static void prop_obj(struct mem_buf *b, int32_t name_idx, int32_t ref)
{
  struct mem_buf tmp = {0};
  mb_ci(&tmp, ref);
  mb_ci(b, name_idx);
  mb_u8(b, 0x55u); /* size_code=5 (u8 len), type=5 (Object) */
  mb_u8(b, (uint8_t)tmp.len);
  mb_push(b, tmp.d, tmp.len);
  free(tmp.d);
}

static int test_shader_graph_depth_and_cycles(void)
{
  /* Parsed in-memory package tables with synthetic serialized export bodies. */
  char *names[] = {"None", "Shader", "ConstantColor", "Diffuse", "Opacity", "Color"};
  struct swat4_ue2_import imports[2] = {{.object_name = 1}, {.object_name = 2}};
  for (int graph = 0; graph < 3; graph++) {
    struct mem_buf body = {0};
    struct swat4_ue2_export exports[17] = {{0}};
    const int n = graph == 0 ? 17 : (graph == 1 ? 5 : 2);
    for (int i = 0; i < n; i++) {
      const int leaf = graph == 0 ? i >= 15 : (graph == 1 && i == 4);
      exports[i].class_idx = leaf ? -2 : -1;
      exports[i].object_name = leaf ? 2 : 1;
      exports[i].serial_offset = (int32_t)body.len;
      if (leaf) {
        mb_ci(&body, 5); /* Color: four-byte struct, BGRA */
        mb_u8(&body, 0x2au);
        mb_ci(&body, 5); /* struct name */
        mb_u32(&body, i == 16 ? 0x80404040u : 0xffa0b0c0u);
      } else if (graph == 0) {
        /* Eight diffuse shaders, each sharing a seven-wrapper opacity chain. */
        prop_obj(&body, 3, i < 7 ? i + 2 : (i == 7 ? 16 : (i < 14 ? i + 2 : 17)));
        if (i < 8) prop_obj(&body, 4, 9);
      } else if (graph == 1) {
        /* root -> two branches -> shared shader -> shared leaf */
        prop_obj(&body, 3, i == 0 ? 2 : (i < 3 ? 4 : 5));
        if (i == 0) prop_obj(&body, 4, 3);
      } else {
        prop_obj(&body, 3, i == 0 ? 2 : 1);
      }
      prop_none(&body, 0);
      exports[i].serial_size = (int32_t)(body.len - (size_t)exports[i].serial_offset);
    }
    struct swat4_ue2_pkg pkg = {
      .buf = body.d, .len = body.len, .names = names, .nnames = 6,
      .imports = imports, .nimports = 2, .exports = exports, .nexports = (size_t)n
    };
    struct swat3_image img = {0};
    int rc = swat4_ue2_load_texture_resolved(NULL, &pkg, 0, &img, 0);
    if (graph == 2) {
      CHECK(rc == -1 && img.px == NULL);
    } else {
      CHECK(rc == 0 && img.px != NULL && img.w == 4u && img.h == 4u);
      if (graph == 0) {
        CHECK(img.px[0] == 0xa0b0c040u); /* opacity wrappers force leaf opaque: RGB mask */
        CHECK(img.px[15] == img.px[0]);
      }
    }
    swat3_fmt_free_image(&img);
    free(body.d);
  }
  return 0;
}

static int test_shader_self_illum_and_color_modifier(void)
{
  enum {
    N_NONE, N_SHADER, N_CONSTANT, N_MODIFIER, N_DIFFUSE, N_ILLUM,
    N_ILLUM_MASK, N_MATERIAL, N_COLOR, N_ALPHA_BLEND, N_COUNT
  };
  char *names[] = {
    "None", "Shader", "ConstantColor", "ColorModifier", "Diffuse",
    "SelfIllumination", "SelfIlluminationMask", "Material", "Color", "AlphaBlend"
  };
  struct swat4_ue2_import imports[] = {
    {.object_name = N_SHADER}, {.object_name = N_CONSTANT}, {.object_name = N_MODIFIER}
  };
  const uint32_t leaf_colors[][3] = {
    {0xff204060u, 0xff804020u, 0x80808080u}, {0xffc86432u}, {0xffffffffu}
  };
  for (int graph = 0; graph < 3; graph++) {
    struct mem_buf body = {0};
    struct swat4_ue2_export exports[4] = {{0}};
    const int n = graph == 0 ? 4 : 2;
    for (int i = 0; i < n; i++) {
      exports[i].serial_offset = (int32_t)body.len;
      if (i > 0) {
        exports[i].class_idx = -2;
        exports[i].object_name = N_CONSTANT;
      } else if (graph == 0) {
        exports[i].class_idx = -1;
        exports[i].object_name = N_SHADER;
        prop_obj(&body, N_DIFFUSE, 2);
        prop_obj(&body, N_ILLUM, 3);
        prop_obj(&body, N_ILLUM_MASK, 4);
      } else {
        exports[i].class_idx = -3;
        exports[i].object_name = N_MODIFIER;
        prop_obj(&body, N_MATERIAL, 2);
        prop_bool(&body, N_ALPHA_BLEND, graph == 1);
      }
      if (i > 0 || graph != 0) {
        const uint32_t bgra = i > 0 ? leaf_colors[graph][i - 1]
                                    : (graph == 1 ? 0x8080ff80u : 0x40808080u);
        mb_ci(&body, N_COLOR);
        mb_u8(&body, 0x2au); /* four-byte struct, BGRA */
        mb_ci(&body, N_COLOR);
        mb_u32(&body, bgra);
      }
      prop_none(&body, N_NONE);
      exports[i].serial_size = (int32_t)(body.len - (size_t)exports[i].serial_offset);
    }
    struct swat4_ue2_pkg pkg = {
      .buf = body.d, .len = body.len, .names = names, .nnames = N_COUNT,
      .imports = imports, .nimports = 3, .exports = exports, .nexports = (size_t)n
    };
    struct swat3_image img = {0};
    const int rc = swat4_ue2_load_texture_resolved(NULL, &pkg, 0, &img, 0);
    const int valid = img.px != NULL && img.w == 4u && img.h == 4u;
    const uint32_t pixel = valid ? img.px[0] : 0u;
    swat3_fmt_free_image(&img);
    free(body.d);
    CHECK(rc == 0 && valid);

    const uint32_t r = pixel >> 24;
    const uint32_t g = (pixel >> 16) & 0xffu;
    const uint32_t b = (pixel >> 8) & 0xffu;
    const uint32_t a = pixel & 0xffu;
    if (graph == 0) {
      CHECK(r == 0x50u && g == 0x40u && b == 0x40u && a == 0xffu);
    } else if (graph == 1) {
      CHECK(r == 0x64u && g == 0x64u && b == 0x19u && a == 0x80u);
    } else {
      CHECK(r == 0x80u && g == 0x80u && b == 0x80u && a == 0xffu);
    }
  }
  return 0;
}

static int test_combiner_materials(void)
{
  enum {
    N_NONE, N_COMBINER, N_CONSTANT, N_TEXTURE, N_COLOR, N_FORMAT,
    N_MATERIAL1, N_MATERIAL2, N_MASK, N_COMBINE_OP, N_ALPHA_OP,
    N_INVERT, N_MODULATE2X, N_MODULATE4X, N_FALLBACK, N_COUNT
  };
  char *names[] = {
    "None", "Combiner", "ConstantColor", "Texture", "Color", "Format",
    "Material1", "Material2", "Mask", "CombineOperation", "AlphaOperation",
    "InvertMask", "Modulate2X", "Modulate4X", "FallbackMaterial"
  };
  struct swat4_ue2_import imports[] = {
    {.object_name = N_COMBINER}, {.object_name = N_CONSTANT},
    {.object_name = N_TEXTURE}
  };
  const uint32_t colors[] = {0xa0c85028u, 0x78b47846u, 0x401e3c5au};
  const uint32_t texels[] = {0x20102030u, 0x40405060u, 0x80708090u, 0xc0a0b0c0u};
  const uint32_t mixed_rgba[] = {0x39363640u, 0x5d5a5940u, 0x817e7d40u, 0xa5a2a140u};
  const uint32_t alias_rgba[] = {0x252b3320u, 0x5d5a5940u, 0x927c6b80u, 0xaf8664c0u};
  enum {
    CONSTANTS, MIXED_SIZES, ALIASED_MASK, MATERIAL2_ONLY,
    BROKEN_MATERIAL2, BROKEN_MATERIAL2_WITH_FALLBACK, UNUSED_BROKEN_MATERIAL2,
    ALL_BROKEN_NO_FALLBACK, NO_MASK, DIAMOND_DAG, DIAMOND_DAG_DISTINCT_REFS
  };
  const struct {
    uint8_t combine_op, alpha_op;
    uint32_t rgba;
    uint8_t invert, modulate, graph, check_world;
  } cases[] = {
    {0, 0, .rgba = 0xc8502840u, .check_world = 1},
    {1, 0, .rgba = 0xb4784640u},
    {2, 0, .rgba = 0x8d260b40u},
    {3, 0, .rgba = 0xffc86e40u},
    {4, 0, .rgba = 0x14000040u},
    {5, 0, .rgba = 0xc35a3040u},
    {6, 0, .rgba = 0xf56e3a40u},
    {7, 0, .rgba = 0x1e3c5a40u},
    {2, 0, .rgba = 0xff4b1640u, .modulate = 2},
    {2, 0, .rgba = 0xff972c40u, .modulate = 4},
    {5, 0, .rgba = 0xb96e3ebfu, .invert = 1},
    {0, 1, .rgba = 0xc850284bu},
    {0, 2, .rgba = 0xc85028ffu, .check_world = 1},
    {0, 3, .rgba = 0xc85028a0u},
    {0, 4, .rgba = 0xc8502878u},
    {5, 0, .graph = MIXED_SIZES},
    {5, 0, .graph = ALIASED_MASK},
    {0, 255, .rgba = 0xb4784678u, .graph = MATERIAL2_ONLY},
    {2, 0, .rgba = 0xc85028a0u, .graph = BROKEN_MATERIAL2},
    {2, 0, .rgba = 0x1e3c5a40u, .graph = BROKEN_MATERIAL2_WITH_FALLBACK},
    {0, 3, .rgba = 0xc85028a0u, .graph = UNUSED_BROKEN_MATERIAL2},
    {2, 0, .graph = ALL_BROKEN_NO_FALLBACK},
    {5, 0, .rgba = 0xbb693ba0u, .graph = NO_MASK},
    {5, 0, .rgba = 0xc15f335fu, .invert = 1, .graph = NO_MASK},
    {5, 0, .rgba = 0xc85028a0u, .graph = DIAMOND_DAG},
    {5, 0, .rgba = 0xc850285fu, .invert = 1, .graph = DIAMOND_DAG_DISTINCT_REFS},
  };

  for (size_t t = 0; t < sizeof cases / sizeof cases[0]; t++) {
    struct mem_buf body = {0};
    struct swat4_ue2_export exports[25] = {{0}};
    const unsigned graph = cases[t].graph;
    /* Two exports per level bypass same-reference reuse and exercise the memo. */
    const int dag_width = graph == DIAMOND_DAG ? 1 : graph == DIAMOND_DAG_DISTINCT_REFS ? 2 : 0;
    const int combiner_count = dag_width ? 12 * dag_width : 1;
    const int export_count = dag_width ? combiner_count + 1 : 4;
    const int use_textures = graph == MIXED_SIZES || graph == ALIASED_MASK;
    const int broken_material2 = graph == BROKEN_MATERIAL2 ||
                                 graph == BROKEN_MATERIAL2_WITH_FALLBACK ||
                                 graph == UNUSED_BROKEN_MATERIAL2 ||
                                 graph == ALL_BROKEN_NO_FALLBACK;
    const int use_fallback = graph == BROKEN_MATERIAL2_WITH_FALLBACK;
    for (int i = 0; i < export_count; i++) {
      exports[i].serial_offset = (int32_t)body.len;
      if (i < combiner_count) {
        exports[i].class_idx = -1;
        exports[i].object_name = N_COMBINER;
        if (dag_width) {
          const int next = (i / dag_width + 1) * dag_width;
          prop_obj(&body, N_MATERIAL1, next + 1);
          prop_obj(&body, N_MATERIAL2, next < combiner_count ? next + dag_width : next + 1);
          prop_obj(&body, N_MASK, next + 1);
        } else {
          if (graph != MATERIAL2_ONLY)
            prop_obj(&body, N_MATERIAL1, graph == ALL_BROKEN_NO_FALLBACK ? 5 : 2);
          prop_obj(&body, N_MATERIAL2,
                   graph == ALL_BROKEN_NO_FALLBACK ? 6 : broken_material2 ? 5 : 3);
          if (use_fallback)
            prop_obj(&body, N_FALLBACK, 4);
          if (graph != MATERIAL2_ONLY && graph != NO_MASK && !broken_material2)
            prop_obj(&body, N_MASK, graph == ALIASED_MASK ? 2 : 4);
        }
        if (graph == MATERIAL2_ONLY) {
          mb_ci(&body, N_COMBINE_OP);
          mb_u8(&body, 0x06u); /* one-byte Name with an invalid index */
          mb_ci(&body, N_COUNT);
        } else {
          prop_u8(&body, N_COMBINE_OP, cases[t].combine_op);
        }
        prop_u8(&body, N_ALPHA_OP, cases[t].alpha_op);
        prop_bool(&body, N_INVERT, i == 0 && cases[t].invert);
        prop_bool(&body, N_MODULATE2X, cases[t].modulate == 2);
        prop_bool(&body, N_MODULATE4X, cases[t].modulate == 4);
        prop_none(&body, N_NONE);
      } else if ((use_textures && i != 2) || (use_fallback && i == 3)) {
        exports[i].class_idx = -3;
        exports[i].object_name = N_TEXTURE;
        const unsigned side = i == 1 ? 2u : 1u;
        prop_u8(&body, N_FORMAT, SWAT4_TEXF_RGBA8);
        prop_none(&body, N_NONE);
        mb_ci(&body, 1); /* mip count */
        const size_t mip_end = body.len;
        mb_u32(&body, 0u);
        mb_ci(&body, (int32_t)(side * side * 4u));
        for (unsigned p = 0; p < side * side; p++)
          mb_u32(&body, i == 1 ? texels[p] : colors[2]);
        mb_patch32(&body, mip_end, (uint32_t)body.len);
        mb_u32(&body, side);
        mb_u32(&body, side);
      } else {
        exports[i].class_idx = -2;
        exports[i].object_name = N_CONSTANT;
        mb_ci(&body, N_COLOR);
        mb_u8(&body, 0x2au); /* four-byte struct, BGRA */
        mb_ci(&body, N_COLOR);
        mb_u32(&body, colors[dag_width ? 0 : i - 1]);
        prop_none(&body, N_NONE);
      }
      exports[i].serial_size = (int32_t)(body.len - (size_t)exports[i].serial_offset);
    }

    struct swat4_ue2_pkg pkg = {
      .buf = body.d, .len = body.len, .names = names, .nnames = N_COUNT,
      .imports = imports, .nimports = sizeof imports / sizeof imports[0],
      .exports = exports, .nexports = (size_t)export_count
    };
    for (unsigned world = 0; world <= cases[t].check_world; world++) {
      struct swat3_image img = {0};
      const int rc = world ? swat4_ue2_load_texture_world(NULL, &pkg, 0, &img, 0)
                           : swat4_ue2_load_texture_resolved(NULL, &pkg, 0, &img, 0);
      const unsigned side = use_fallback ? 1u : 4u;
      const int expect_failure = graph == ALL_BROKEN_NO_FALLBACK;
      int valid = expect_failure ? rc != 0
                                 : rc == 0 && img.px && img.w == side && img.h == side;
      for (unsigned p = 0; !expect_failure && valid && p < side * side; p++) {
        const unsigned quadrant = (p / 8u) * 2u + (p % 4u) / 2u;
        uint32_t expected = cases[t].rgba;
        if (graph == MIXED_SIZES)
          expected = mixed_rgba[quadrant];
        else if (graph == ALIASED_MASK)
          expected = alias_rgba[quadrant];
        valid = img.px[p] == expected;
      }
      swat3_fmt_free_image(&img);
      if (!valid) {
        fprintf(stderr, "Combiner case %zu (world=%u) failed\n", t, world);
        free(body.d);
        CHECK(valid);
      }
    }
    free(body.d);
  }
  return 0;
}

static int test_combiner_edge_cases(void)
{
  enum {
    N_NONE, N_COMBINER, N_CONSTANT, N_SHADER, N_TEXTURE, N_COLOR, N_MATERIAL,
    N_MATERIAL1, N_MATERIAL2, N_COMBINE_OP, N_FALLBACK, N_DIFFUSE, N_SELF_ILLUM,
    N_FORMAT, N_USIZE, N_VSIZE, N_ALPHA_TEXTURE, N_FINAL_BLEND, N_FB_BLENDING
  };
  char *names[] = {
    "None", "Combiner", "ConstantColor", "Shader", "Texture", "Color", "Material",
    "Material1", "Material2", "CombineOperation", "FallbackMaterial", "Diffuse",
    "SelfIllumination", "Format", "USize", "VSize", "bAlphaTexture",
    "FinalBlend", "FrameBufferBlending"
  };
  struct swat4_ue2_import imports[] = {
    {.object_name = N_COMBINER}, {.object_name = N_CONSTANT},
    {.object_name = N_SHADER}, {.object_name = N_TEXTURE},
    {.object_name = N_FINAL_BLEND}
  };
  enum {
    GENERIC, DEPTH, FULL_BUDGET, GREEN_FALLBACK, BROKEN_FALLBACK,
    DOWNSAMPLE, STREAM_DOWNSAMPLE, MEMO_PEAK, UNLIMITED_8192x4096,
    WORLD_FALLBACK_ALPHA, COMBINE_8192x4096, COMPLEMENTARY_BW,
    OPAQUE_WRAPPER_FALLBACK_ALPHA, OPAQUE_WRAPPER_FALLBACK_NO_ALPHA, GENERIC_MAT2_FIRST
  };
  for (int test = GENERIC; test <= GENERIC_MAT2_FIRST; test++) {
    struct mem_buf body = {0};
    struct swat4_ue2_export exports[70] = {{0}};
    const int downsample = test == DOWNSAMPLE || test == STREAM_DOWNSAMPLE;
    const int full_size = (test >= FULL_BUDGET && test <= BROKEN_FALLBACK) ||
                          test == MEMO_PEAK;
    const int world_alpha = test == WORLD_FALLBACK_ALPHA;
    const int wrapper_fallback = test == OPAQUE_WRAPPER_FALLBACK_ALPHA ||
                                 test == OPAQUE_WRAPPER_FALLBACK_NO_ALPHA;
    const int complementary = test == COMPLEMENTARY_BW;
    const int small_mip = world_alpha || wrapper_fallback || complementary;
    const unsigned mip_side = complementary ? 4u : 2u;
    const int wide_combine = test == COMBINE_8192x4096;
    const int count = test == GENERIC || test == UNLIMITED_8192x4096 || world_alpha ? 2 :
                      wide_combine || test >= COMPLEMENTARY_BW ? 3 :
                      test == DEPTH ? 67 : test == MEMO_PEAK ? 6 : 4;
    const unsigned width = small_mip ? mip_side : test == DOWNSAMPLE ? 4096u : 8192u;
    const unsigned height = small_mip ? mip_side : full_size ? 8192u : 4096u;
    for (int i = 0; i < count; i++) {
      exports[i].serial_offset = (int32_t)body.len;
      mb_vengeance_prefix(&body);
      if (i == 0 && (wrapper_fallback || test == GENERIC_MAT2_FIRST)) {
        exports[i].class_idx = -5;
        prop_u8(&body, N_FB_BLENDING, 0);
        if (wrapper_fallback) {
          prop_obj(&body, N_MATERIAL, 2);
        } else {
          prop_obj(&body, N_MATERIAL2, 3);
          prop_obj(&body, N_MATERIAL1, 2);
        }
        prop_none(&body, N_NONE);
      } else if (i == 0 || (wrapper_fallback && i == 1) || (test == DEPTH && i <= 2) ||
          (test == MEMO_PEAK && (i == 2 || i == 3))) {
        exports[i].class_idx = -1;
        if (test == GENERIC || test == UNLIMITED_8192x4096) {
          prop_obj(&body, N_MATERIAL, 2);
        } else if (world_alpha || wrapper_fallback) {
          prop_obj(&body, N_MATERIAL1, count + 1);
          prop_obj(&body, N_FALLBACK, count);
        } else if (complementary) {
          prop_u8(&body, N_COMBINE_OP, 2); /* Multiply */
          prop_obj(&body, N_MATERIAL1, 2);
          prop_obj(&body, N_MATERIAL2, 3);
        } else if (wide_combine) {
          prop_u8(&body, N_COMBINE_OP, 3); /* Add */
          /* Share one 32M-pixel input so input and output fit the 64M cap. */
          prop_obj(&body, N_MATERIAL1, 2);
          prop_obj(&body, N_MATERIAL2, 2);
          prop_obj(&body, N_FALLBACK, 3);
        } else if (test == MEMO_PEAK) {
          if (i == 0) {
            prop_u8(&body, N_COMBINE_OP, 3); /* Add */
            prop_obj(&body, N_MATERIAL1, 3);
            prop_obj(&body, N_MATERIAL2, 4);
          } else if (i == 2) {
            /* The invalid second reference falls back to black without a budget cutoff.
             * Its cached 4x4 output records the full decode peak. */
            prop_u8(&body, N_COMBINE_OP, 2);
            prop_obj(&body, N_MATERIAL1, 2);
            prop_obj(&body, N_MATERIAL2, count + 1);
            prop_obj(&body, N_FALLBACK, 5);
          } else {
            /* The retained black image leaves too little room for the cached peak. */
            prop_obj(&body, N_MATERIAL1, 3);
            prop_obj(&body, N_FALLBACK, 6);
          }
        } else if (i != 0) {
          prop_obj(&body, N_MATERIAL1, i + 2);
        } else {
          prop_u8(&body, N_COMBINE_OP, 2); /* Multiply */
          prop_obj(&body, N_MATERIAL1, downsample ? 3 : 2);
          prop_obj(&body, N_MATERIAL2, test == DEPTH ? 5 : downsample ? 2 : 3);
          if (test == DEPTH || test == GREEN_FALLBACK)
            prop_obj(&body, N_FALLBACK, count);
          else if (test == BROKEN_FALLBACK)
            prop_obj(&body, N_FALLBACK, count + 1);
        }
        prop_none(&body, N_NONE);
      } else if (test == DEPTH && i >= 4 && i <= 65) {
        exports[i].class_idx = -3;
        prop_obj(&body, N_DIFFUSE, i == 65 ? 2 : i + 2);
        /* Make the final Diffuse edge enter the recursive memo lookup. */
        if (i == 65)
          prop_obj(&body, N_SELF_ILLUM, 4);
        prop_none(&body, N_NONE);
      } else if (small_mip) {
        exports[i].class_idx = -4;
        prop_u8(&body, N_FORMAT, SWAT4_TEXF_RGBA8);
        prop_i32(&body, N_USIZE, (int32_t)mip_side);
        prop_i32(&body, N_VSIZE, (int32_t)mip_side);
        if (world_alpha || test == OPAQUE_WRAPPER_FALLBACK_ALPHA)
          prop_bool(&body, N_ALPHA_TEXTURE, 1);
        prop_none(&body, N_NONE);
        mb_ci(&body, 1);
        mb_vengeance_prefix(&body);
        mb_u32(&body, (uint32_t)(body.len + 5u));
        mb_u8(&body, 0);
        const size_t mip_end = body.len;
        mb_u32(&body, 0);
        mb_ci(&body, (int32_t)(mip_side * mip_side * 4u));
        for (unsigned p = 0; p < mip_side * mip_side; p++) {
          const unsigned red = (p / mip_side + p % mip_side + (unsigned)i) % 2u;
          mb_u32(&body, complementary ? (red ? 0xffff0000u : 0xff000000u) : 0x80ff0000u);
        }
        mb_patch32(&body, mip_end, (uint32_t)body.len);
        mb_u32(&body, mip_side);
        mb_u32(&body, mip_side);
        mb_u8(&body, complementary ? 2 : 1);
        mb_u8(&body, complementary ? 2 : 1);
      } else if (test >= FULL_BUDGET && test <= COMBINE_8192x4096 && i == 1) {
        exports[i].class_idx = -4;
        prop_u8(&body, N_FORMAT, SWAT4_TEXF_DXT1);
        prop_i32(&body, N_USIZE, (int32_t)width);
        prop_i32(&body, N_VSIZE, (int32_t)height);
        prop_none(&body, N_NONE);
        mb_ci(&body, 1); /* mip count */
        mb_vengeance_prefix(&body);
        mb_u32(&body, (uint32_t)(body.len + 5u)); /* lazy header offset */
        mb_u8(&body, 0);
        const size_t mip_end = body.len;
        mb_u32(&body, 0);
        const size_t mip_bytes = (width / 4u) * (height / 4u) * 8u;
        mb_ci(&body, (int32_t)mip_bytes);
        if (mb_grow(&body, mip_bytes) != 0) {
          free(body.d);
          return 1;
        }
        memset(body.d + body.len, 0, mip_bytes); /* opaque black DXT1 blocks */
        if (downsample) {
          /* Over solid red, one texel per block pair adds eight blue.
           * Full-box rounding yields zero blue and repeated 2x rounding yields one. */
          const uint8_t blocks[] = {
            0x01, 0xf8, 0x00, 0xf8, 0x54, 0x55, 0x55, 0x55,
            0x00, 0xf8, 0x00, 0xf8, 0x00, 0x00, 0x00, 0x00
          };
          for (size_t p = 0; p < mip_bytes; p += sizeof blocks)
            memcpy(body.d + body.len + p, blocks, sizeof blocks);
        }
        body.len += mip_bytes;
        mb_patch32(&body, mip_end, (uint32_t)body.len);
        mb_u32(&body, width);
        mb_u32(&body, height);
        mb_u8(&body, width == 8192u ? 13u : 12u);
        mb_u8(&body, height == 8192u ? 13u : 12u);
      } else {
        exports[i].class_idx = -2;
        mb_ci(&body, N_COLOR);
        mb_u8(&body, 0x2au); /* four-byte struct, BGRA */
        mb_ci(&body, N_COLOR);
        mb_u32(&body, downsample ? 0xffffffffu :
                      test == GENERIC_MAT2_FIRST && i == 1 ? 0xffff0000u :
                      test == MEMO_PEAK && i == 4 ? 0xff000000u :
                      test >= FULL_BUDGET ? 0xff00ff00u :
                      i == 66 ? 0xff0000ffu : 0xffff0000u);
        prop_none(&body, N_NONE);
      }
      exports[i].serial_size = (int32_t)(body.len - (size_t)exports[i].serial_offset);
    }

    struct swat4_ue2_pkg pkg = {
      .buf = body.d, .len = body.len, .licensee = 27,
      .names = names, .nnames = sizeof names / sizeof names[0],
      .imports = imports, .nimports = sizeof imports / sizeof imports[0],
      .exports = exports, .nexports = (size_t)count
    };
    const uint32_t expected[] = {
      0xff0000ffu, 0x0000ffffu, 0x000000ffu, 0x00ff00ffu, 0x000000ffu,
      0xff0000ffu, 0xff0000ffu, 0x000000ffu, 0x000000ffu,
      0xff000080u, 0x000000ffu, 0x000000ffu, 0xff000080u, 0xff0000ffu, 0x00ff00ffu
    };
    const unsigned max_dim = downsample ? 512u : complementary ? 2u : 0u;
    const int full_output = test == FULL_BUDGET || test == BROKEN_FALLBACK ||
                            test == UNLIMITED_8192x4096 || world_alpha || wide_combine ||
                            wrapper_fallback;
    const unsigned out_w = max_dim ? max_dim : full_output ? width : 4u;
    const unsigned out_h = test == STREAM_DOWNSAMPLE ? 256u : full_output ? height : out_w;
    struct swat3_image img = {0};
    const int rc = test == UNLIMITED_8192x4096 ?
                   swat4_ue2_load_texture(&pkg, 1, &img) :
                   world_alpha ? swat4_ue2_load_texture_world(NULL, &pkg, 0, &img, max_dim) :
                   swat4_ue2_load_texture_resolved(NULL, &pkg, 0, &img, max_dim);
    int valid = rc == 0 && img.px && img.w == out_w && img.h == out_h;
    for (size_t p = 0; valid && p < (size_t)out_w * out_h; p++)
      valid = img.px[p] == expected[test];
    if (valid && downsample) {
      struct swat3_image direct = {0};
      valid = swat4_ue2_load_texture_resolved(NULL, &pkg, 1, &direct, max_dim) == 0 &&
              direct.px && direct.w == img.w && direct.h == img.h &&
              memcmp(direct.px, img.px, (size_t)img.w * img.h * sizeof *img.px) == 0;
      swat3_fmt_free_image(&direct);
    }
    swat3_fmt_free_image(&img);
    if (valid && test == DEPTH) {
      valid = swat4_ue2_load_texture_resolved(NULL, &pkg, 4, &img, 0) != 0;
      swat3_fmt_free_image(&img);
    }
    free(body.d);
    if (!valid)
      fprintf(stderr, "Combiner edge case %d failed\n", test);
    CHECK(valid);
  }
  return 0;
}

static int test_ue2_export_lookup(void)
{
  /* The last two distinct names have the same folded hash. */
  const char *names[] = {"Outer", "Asset", "ASSET", "key_1s1lnkb", "key_16kmd7z"};
  struct mem_buf b = {0};
  for (int i = 0; i < 64; i++)
    mb_u8(&b, 0u);
  size_t name_off = b.len;
  for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
    size_t len = strlen(names[i]) + 1u;
    mb_ci(&b, (int32_t)len);
    mb_push(&b, names[i], len);
    mb_u32(&b, 0u);
  }
  size_t exp_off = b.len;
  for (int32_t i = 0; i < 5; i++) {
    mb_ci(&b, i == 2 ? 1 : 0); /* Export 0 supplies the second Asset's class. */
    mb_ci(&b, 0);
    mb_u32(&b, i == 2 ? 1u : 0u);
    mb_ci(&b, i);
    mb_u32(&b, 0u);
    mb_ci(&b, 0);
  }
  mb_patch32(&b, 0u, SWAT4_UE2_MAGIC);
  mb_patch32(&b, 4u, 129u | (27u << 16));
  mb_patch32(&b, 12u, 5u);
  mb_patch32(&b, 16u, (uint32_t)name_off);
  mb_patch32(&b, 20u, 5u);
  mb_patch32(&b, 24u, (uint32_t)exp_off);

  struct swat4_ue2_pkg pkg;
  CHECK(swat4_ue2_open_mem(b.d, b.len, &pkg) == 0);
  CHECK(pkg.export_index != NULL);
  struct swat4_ue2_pkg unindexed = pkg;
  unindexed.export_index = NULL;
  const struct swat4_ue2_pkg *variants[] = {&pkg, &unindexed};
  for (size_t i = 0; i < sizeof variants / sizeof variants[0]; i++) {
    const struct swat4_ue2_pkg *p = variants[i];
    size_t idx = 0;
    CHECK(swat4_ue2_find_export(p, "asset", NULL, &idx) == 0 && idx == 1);
    CHECK(swat4_ue2_find_export(p, "ASSET", "outer", &idx) == 0 && idx == 2);
    CHECK(swat4_ue2_find_export(p, "outer.Asset", NULL, &idx) == 0 && idx == 2);
    CHECK(swat4_ue2_find_export(p, "key_1s1lnkb", NULL, &idx) == 0 && idx == 3);
    CHECK(swat4_ue2_find_export(p, "KEY_16KMD7Z", NULL, &idx) == 0 && idx == 4);
    CHECK(swat4_ue2_find_export(p, "missing", NULL, &idx) == -1 && idx == 4);
  }
  swat4_ue2_close(&pkg);
  free(b.d);
  return 0;
}

static int test_synthetic_ue2_pkg(void)
{
  struct mem_buf b = {0};
  struct mem_buf edata = {0};
  size_t name_off = 0, imp_off = 0;
  uint32_t e_off[5] = {0}, e_sz[5] = {0};

  enum {
    N_NONE, N_ENGINE, N_PALCLS, N_TEXCLS, N_SHDCLS, N_SNDCLS,
    N_FMT, N_USZ, N_VSZ, N_PALPROP, N_MASKED, N_DIFFUSE,
    N_O_PAL, N_O_P8, N_O_DXT1, N_O_SHD, N_O_SND, N_WAV
  };
  const char *nlist[] = {
    "None", "Engine", "Palette", "Texture", "Shader", "Sound",
    "Format", "USize", "VSize", "Palette", "bMasked", "Diffuse",
    "pal0", "tex_p8", "tex_dxt1", "sh_p8", "snd0", "WAV"
  };
  for (int i = 0; i < 64; i++) mb_u8(&b, 0u);
  name_off = b.len;
  for (int i = 0; i < 18; i++) {
    int32_t sl = (int32_t)(strlen(nlist[i]) + 1u);
    mb_ci(&b, sl);
    mb_push(&b, nlist[i], (size_t)sl);
    mb_u32(&b, 0u);
  }
  imp_off = b.len;
  for (int i = 0; i < 4; i++) {
    mb_ci(&b, N_ENGINE);
    mb_ci(&b, N_NONE);
    mb_u32(&b, 0u);
    mb_ci(&b, N_PALCLS + i);
  }

  /* Precompute payload base assuming export table is appended at end. */
  /* 0: pal0 */
  e_off[0] = (uint32_t)(b.len + edata.len);
  mb_vengeance_prefix(&edata);
  prop_none(&edata, N_NONE);
  mb_ci(&edata, 2);
  mb_u8(&edata, 200); mb_u8(&edata, 10); mb_u8(&edata, 20); mb_u8(&edata, 255);
  mb_u8(&edata, 40);  mb_u8(&edata, 180); mb_u8(&edata, 60); mb_u8(&edata, 255);
  e_sz[0] = (uint32_t)(b.len + edata.len) - e_off[0];

  /* 1: tex_p8 (2x2 P8 masked: [0, 1, 1, 0]) */
  e_off[1] = (uint32_t)(b.len + edata.len);
  mb_vengeance_prefix(&edata);
  prop_u8(&edata, N_FMT, 0);
  prop_i32(&edata, N_USZ, 2);
  prop_i32(&edata, N_VSZ, 2);
  prop_bool(&edata, N_MASKED, 1);
  prop_obj(&edata, N_PALPROP, 1);
  prop_none(&edata, N_NONE);
  mb_ci(&edata, 1); /* mip_count = 1 */
  mb_vengeance_prefix(&edata);
  mb_u32(&edata, (uint32_t)(b.len + edata.len + 5u)); /* lazy_hdr_off */
  mb_u8(&edata, 0u);
  size_t eoo_patch1 = edata.len;
  mb_u32(&edata, 0u);
  mb_ci(&edata, 4);
  mb_u8(&edata, 0); mb_u8(&edata, 1); mb_u8(&edata, 1); mb_u8(&edata, 0);
  mb_patch32(&edata, eoo_patch1, (uint32_t)(b.len + edata.len));
  mb_u32(&edata, 2u); mb_u32(&edata, 2u); mb_u8(&edata, 1u); mb_u8(&edata, 1u);
  e_sz[1] = (uint32_t)(b.len + edata.len) - e_off[1];

  /* 2: sh_p8 (Shader Diffuse -> tex_p8 = ref 2) */
  e_off[2] = (uint32_t)(b.len + edata.len);
  mb_vengeance_prefix(&edata);
  prop_obj(&edata, N_DIFFUSE, 2);
  prop_none(&edata, N_NONE);
  e_sz[2] = (uint32_t)(b.len + edata.len) - e_off[2];

  /* 3: tex_dxt1 (4x4 DXT1 Format=3: c0=0xf800 (red), c1=0x001f (blue), lut=all 0) */
  e_off[3] = (uint32_t)(b.len + edata.len);
  mb_vengeance_prefix(&edata);
  prop_u8(&edata, N_FMT, 3);
  prop_i32(&edata, N_USZ, 4);
  prop_i32(&edata, N_VSZ, 4);
  prop_none(&edata, N_NONE);
  mb_ci(&edata, 1);
  mb_vengeance_prefix(&edata);
  mb_u32(&edata, (uint32_t)(b.len + edata.len + 5u));
  mb_u8(&edata, 0u);
  size_t eoo_patch2 = edata.len;
  mb_u32(&edata, 0u);
  mb_ci(&edata, 8);
  mb_u16(&edata, 0xf800u); mb_u16(&edata, 0x001fu); mb_u32(&edata, 0x00000000u);
  mb_patch32(&edata, eoo_patch2, (uint32_t)(b.len + edata.len));
  mb_u32(&edata, 4u); mb_u32(&edata, 4u); mb_u8(&edata, 2u); mb_u8(&edata, 2u);
  e_sz[3] = (uint32_t)(b.len + edata.len) - e_off[3];

  /* 4: snd0 (Sound with minimal 48-byte RIFF/WAVE) */
  e_off[4] = (uint32_t)(b.len + edata.len);
  mb_vengeance_prefix(&edata);
  prop_none(&edata, N_NONE);
  mb_ci(&edata, N_WAV);
  uint32_t wav_len = 48u;
  mb_u32(&edata, (uint32_t)(b.len + edata.len + 4u + 1u + wav_len));
  mb_ci(&edata, (int32_t)wav_len);
  mb_push(&edata, "RIFF", 4); mb_u32(&edata, 40u); mb_push(&edata, "WAVEfmt ", 8);
  mb_u32(&edata, 16u); mb_u16(&edata, 1u); mb_u16(&edata, 1u);
  mb_u32(&edata, 22050u); mb_u32(&edata, 44100u); mb_u16(&edata, 2u); mb_u16(&edata, 16u);
  mb_push(&edata, "data", 4); mb_u32(&edata, 4u); mb_u16(&edata, 1000u); mb_u16(&edata, 2000u);
  e_sz[4] = (uint32_t)(b.len + edata.len) - e_off[4];

  mb_push(&b, edata.d, edata.len);
  free(edata.d);

  size_t exp_off = b.len;
  int cls_refs[5] = { -1, -2, -3, -2, -4 };
  int name_refs[5] = { N_O_PAL, N_O_P8, N_O_SHD, N_O_DXT1, N_O_SND };
  for (int i = 0; i < 5; i++) {
    mb_ci(&b, cls_refs[i]);
    mb_ci(&b, 0);
    mb_u32(&b, 0u);
    mb_ci(&b, name_refs[i]);
    mb_u32(&b, 0x000f0004u);
    mb_ci(&b, (int32_t)e_sz[i]);
    mb_ci(&b, (int32_t)e_off[i]);
  }

  mb_patch32(&b, 0u, SWAT4_UE2_MAGIC);
  mb_patch32(&b, 4u, 129u | (27u << 16));
  mb_patch32(&b, 12u, 18u);
  mb_patch32(&b, 16u, (uint32_t)name_off);
  mb_patch32(&b, 20u, 5u);
  mb_patch32(&b, 24u, (uint32_t)exp_off);
  mb_patch32(&b, 28u, 4u);
  mb_patch32(&b, 32u, (uint32_t)imp_off);

  struct swat4_ue2_pkg pkg;
  CHECK(swat4_ue2_open_mem(b.d, b.len, &pkg) == 0);

  size_t idx = 0;
  struct swat3_image img = {0};
  struct swat3_image world = {0};
  const uint32_t masked_p8[] = {0xc80a1400u, 0x28b43cffu, 0x28b43cffu, 0xc80a1400u};
  CHECK(swat4_ue2_find_export(&pkg, "sh_p8", NULL, &idx) == 0);
  CHECK(swat4_ue2_load_texture(&pkg, idx, &img) == 0);
  CHECK(swat4_ue2_load_texture_world(NULL, &pkg, idx, &world, 0u) == 0);
  CHECK(img.w == 2u && img.h == 2u && img.px && img.px != world.px &&
        memcmp(img.px, masked_p8, sizeof masked_p8) == 0);
  swat3_fmt_free_image(&img);
  CHECK(world.w == 2u && world.h == 2u && world.px &&
        memcmp(world.px, masked_p8, sizeof masked_p8) == 0);
  swat3_fmt_free_image(&world);

  CHECK(swat4_ue2_find_export(&pkg, "TEX_DXT1", "Texture", &idx) == 0);
  CHECK(swat4_ue2_load_texture(&pkg, idx, &img) == 0);
  CHECK(img.w == 4u && img.h == 4u && img.px[0] == 0xff0000ffu && img.px[15] == 0xff0000ffu);
  swat3_fmt_free_image(&img);

  struct swat3_pcm pcm = {0};
  CHECK(swat4_ue2_find_export(&pkg, "snd0", "Sound", &idx) == 0);
  CHECK(swat4_ue2_load_sound(&pkg, idx, &pcm) == 0);
  CHECK(pcm.sample_rate == 22050u && pcm.nsamples == 2u && pcm.samples[0] == 1000 && pcm.samples[1] == 2000);
  swat3_fmt_free_pcm(&pcm);

  swat4_ue2_close(&pkg);
  free(b.d);

  /* Second compact synthetic package exercising L8, RGBA8(BGRA), DXT3, DXT5, V8U8, BC5. */
  const char *fnames[] = {
    "None", "Engine", "Texture", "Format", "USize", "VSize",
    "t_l8", "t_rgba", "t_dxt3", "t_dxt5", "t_v8u8", "t_bc5"
  };
  struct mem_buf b2 = {0}, ed2 = {0};
  uint32_t o2[6] = {0}, s2[6] = {0};
  for (int i = 0; i < 64; i++) mb_u8(&b2, 0u);
  size_t no2 = b2.len;
  for (int i = 0; i < 12; i++) {
    int32_t sl = (int32_t)(strlen(fnames[i]) + 1u);
    mb_ci(&b2, sl); mb_push(&b2, fnames[i], (size_t)sl); mb_u32(&b2, 0u);
  }
  size_t io2 = b2.len;
  mb_ci(&b2, 1); mb_ci(&b2, 0); mb_u32(&b2, 0u); mb_ci(&b2, 2); /* Texture import (-1) */
  const uint8_t fmts[6] = { 9, 5, 7, 8, 12, 13 };
  const uint32_t dims[6] = { 2, 2, 4, 4, 2, 4 };
  const uint32_t mbsz[6] = { 4, 16, 16, 16, 8, 16 };
  for (int t = 0; t < 6; t++) {
    o2[t] = (uint32_t)(b2.len + ed2.len);
    mb_vengeance_prefix(&ed2);
    prop_u8(&ed2, 3, fmts[t]);
    prop_i32(&ed2, 4, (int32_t)dims[t]);
    prop_i32(&ed2, 5, (int32_t)dims[t]);
    prop_none(&ed2, 0);
    mb_ci(&ed2, 1);
    mb_vengeance_prefix(&ed2);
    mb_u32(&ed2, (uint32_t)(b2.len + ed2.len + 5u));
    mb_u8(&ed2, 0u);
    size_t ep = ed2.len; mb_u32(&ed2, 0u);
    mb_ci(&ed2, (int32_t)mbsz[t]);
    if (fmts[t] == 9) {
      const uint8_t d[4] = { 10, 20, 30, 40 }; mb_push(&ed2, d, 4);
    } else if (fmts[t] == 5) {
      const uint8_t d[16] = { 30,20,10,255, 60,50,40,128, 0,0,0,255, 255,255,255,255 };
      mb_push(&ed2, d, 16);
    } else if (fmts[t] == 7) {
      /* DXT3: alpha row0=0x00ff (px0=255,px1=255), c0=0x07e0 (green), lut=0 */
      uint8_t d[16] = { 0xff, 0x00, 0,0, 0,0, 0,0, 0xe0, 0x07, 0x00, 0x00, 0,0,0,0 };
      mb_push(&ed2, d, 16);
    } else if (fmts[t] == 8) {
      /* DXT5: a0=200, a1=100, indices=0 (all a0), c0=0x001f (blue), lut=0 */
      uint8_t d[16] = { 200, 100, 0,0,0,0,0,0, 0x1f, 0x00, 0x00, 0x00, 0,0,0,0 };
      mb_push(&ed2, d, 16);
    } else if (fmts[t] == 12) {
      const uint8_t d[8] = { 0, (uint8_t)-10, 10, 0, 0,0, 0,0 };
      mb_push(&ed2, d, 8);
    } else {
      /* BC5: x0=x1=128, y0=y1=128 -> flat normal ~(128,128,255,255) */
      uint8_t d[16] = { 128, 128, 0,0,0,0,0,0, 128, 128, 0,0,0,0,0,0 };
      mb_push(&ed2, d, 16);
    }
    mb_patch32(&ed2, ep, (uint32_t)(b2.len + ed2.len));
    mb_u32(&ed2, dims[t]); mb_u32(&ed2, dims[t]); mb_u8(&ed2, 1u); mb_u8(&ed2, 1u);
    s2[t] = (uint32_t)(b2.len + ed2.len) - o2[t];
  }
  mb_push(&b2, ed2.d, ed2.len); free(ed2.d);
  size_t eo2 = b2.len;
  for (int t = 0; t < 6; t++) {
    mb_ci(&b2, -1); mb_ci(&b2, 0); mb_u32(&b2, 0u); mb_ci(&b2, 6 + t);
    mb_u32(&b2, 0x000f0004u); mb_ci(&b2, (int32_t)s2[t]); mb_ci(&b2, (int32_t)o2[t]);
  }
  mb_patch32(&b2, 0u, SWAT4_UE2_MAGIC);
  mb_patch32(&b2, 4u, 129u | (27u << 16));
  mb_patch32(&b2, 12u, 12u); mb_patch32(&b2, 16u, (uint32_t)no2);
  mb_patch32(&b2, 20u, 6u);  mb_patch32(&b2, 24u, (uint32_t)eo2);
  mb_patch32(&b2, 28u, 1u);  mb_patch32(&b2, 32u, (uint32_t)io2);

  struct swat4_ue2_pkg pkg2 = {0};
  CHECK(swat4_ue2_open_mem(b2.d, b2.len, &pkg2) == 0);
  CHECK(swat4_ue2_load_texture(&pkg2, 0, &img) == 0 && img.px[0] == 0x0a0a0affu && img.px[3] == 0x282828ffu);
  swat3_fmt_free_image(&img);
  CHECK(swat4_ue2_load_texture(&pkg2, 1, &img) == 0 && img.px[0] == 0x0a141effu && img.px[1] == 0x28323c80u);
  swat3_fmt_free_image(&img);
  CHECK(swat4_ue2_load_texture(&pkg2, 2, &img) == 0 && img.px[0] == 0x00ff00ffu && img.px[2] == 0x00ff0000u);
  swat3_fmt_free_image(&img);
  CHECK(swat4_ue2_load_texture(&pkg2, 3, &img) == 0 && img.px[0] == 0x0000ffc8u);
  swat3_fmt_free_image(&img);
  CHECK(swat4_ue2_load_texture(&pkg2, 4, &img) == 0 && img.px[0] == 0x8076ffffu);
  swat3_fmt_free_image(&img);
  CHECK(swat4_ue2_load_texture(&pkg2, 5, &img) == 0 && img.px[0] == 0x8080ffffu);
  swat3_fmt_free_image(&img);
  swat4_ue2_close(&pkg2);
  free(b2.d);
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

  struct swat4_catalog cat;
  CHECK(swat4_catalog_load(root, &cat) == 0);
  CHECK(cat.has_expansion == 1u);
  CHECK(cat.nmissions == 21u);
  for (size_t i = 0; i < cat.nmissions; i++) {
    struct stat st;
    CHECK(cat.missions[i].map_path[0] && stat(cat.missions[i].map_path, &st) == 0);
    if (cat.missions[i].campaign == SWAT4_CAMPAIGN_EXPANSION)
      CHECK(cat.missions[i].unlock_equipment_class[0] != '\0');
  }
  const struct swat4_mission_info *dna = swat4_catalog_find_mission(&cat, "Sp-DNA");
  const struct swat4_mission_info *fw = swat4_catalog_find_mission(&cat, "SP-FoodWall");
  const struct swat4_mission_info *arc = swat4_catalog_find_mission(&cat, "SP-Arcade");
  CHECK(dna && fw && arc);
  CHECK(fw->nobjectives >= 2u && fw->nentries >= 1u);
  CHECK(arc->nobjectives >= 3u && arc->nentries >= 2u);

  int found_complete = 0;
  for (size_t i = 0; i < cat.nprocedures; i++) {
    if (strcmp(cat.procedures[i].class_name, "Procedure_CompleteMission") == 0) {
      CHECK(cat.procedures[i].is_bonus == 1u && cat.procedures[i].value == 40);
      found_complete = 1;
    }
  }
  CHECK(found_complete);
  swat4_catalog_free(&cat);

  struct swat4_ue2_pkg uax = {0}, g1 = {0}, g2 = {0};
  CHECK(swat4_ue2_open_named(root, "SW_weapons", ".uax", &uax) == 0);
  size_t sidx = 0;
  CHECK(swat4_ue2_find_export(&uax, "SilencedMP5_3p_Fired1", "Sound", &sidx) == 0);
  struct swat3_pcm pcm = {0};
  CHECK(swat4_ue2_load_sound(&uax, sidx, &pcm) == 0);
  CHECK(pcm.sample_rate > 0u && pcm.nsamples > 100u);
  swat3_fmt_free_pcm(&pcm);
  swat4_ue2_close(&uax);

  CHECK(swat4_ue2_open_named(root, "gui_tex", ".utx", &g1) == 0);
  CHECK(swat4_ue2_open_named(root, "gui_tex2", ".utx", &g2) == 0);

  const struct { const struct swat4_ue2_pkg *pkg; const char *obj; } imgs[3] = {
    { &g1, "loading_training" },
    { &g1, "thumb_sp-Foodwall" },
    { &g2, "thumb_SP-Arcade" }
  };
  for (int i = 0; i < 3; i++) {
    size_t tidx = 0;
    struct swat3_image im = {0};
    CHECK(swat4_ue2_find_export(imgs[i].pkg, imgs[i].obj, NULL, &tidx) == 0);
    CHECK(swat4_ue2_load_texture(imgs[i].pkg, tidx, &im) == 0);
    CHECK(im.w >= 64u && im.h >= 64u && im.px != NULL);
    int varied = 0;
    for (size_t k = 1; k < (size_t)im.w * im.h; k++) {
      if (im.px[k] != im.px[0]) { varied = 1; break; }
    }
    CHECK(varied);
    swat3_fmt_free_image(&im);
  }
  /* Also decode a real Shader export referencing an in-package Texture. */
  size_t sh_idx = 0;
  struct swat3_image sh_im = {0};
  CHECK(swat4_ue2_find_export(&g2, "AR15_SniperScopeShader", "Shader", &sh_idx) == 0);
  CHECK(swat4_ue2_load_texture(&g2, sh_idx, &sh_im) == 0);
  CHECK(sh_im.w >= 64u && sh_im.h >= 64u && sh_im.px != NULL);
  swat3_fmt_free_image(&sh_im);

  swat4_ue2_close(&g1);
  swat4_ue2_close(&g2);

  /* Also verify P8, RGBA8, V8U8, and BC5 on real SWAT 4 textures. */
  const struct { const char *pkg_name; const char *obj; } extra[4] = {
    { "EditorSprites", "SwatMPStartCluster" },
    { "RedLibrary_Tex", "red_outofordersignor" },
    { "MetalShaders", "stainless_normal" },
    { "Barbershop_tex", "barb_metalnor" }
  };
  for (int i = 0; i < 4; i++) {
    struct swat4_ue2_pkg p = {0};
    size_t tidx = 0;
    struct swat3_image im = {0};
    CHECK(swat4_ue2_open_named(root, extra[i].pkg_name, ".utx", &p) == 0);
    CHECK(swat4_ue2_find_export(&p, extra[i].obj, "Texture", &tidx) == 0);
    CHECK(swat4_ue2_load_texture(&p, tidx, &im) == 0);
    CHECK(im.w >= 32u && im.h >= 32u && im.px != NULL);
    swat3_fmt_free_image(&im);
    swat4_ue2_close(&p);
  }
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "--owner") == 0)
    return test_owner_corpus();
  return test_synthetic_ini_and_catalog() ||
         test_compact_index_vectors() ||
         test_ue2_export_lookup() ||
         test_synthetic_ue2_pkg() ||
         test_shader_graph_depth_and_cycles() ||
         test_shader_self_illum_and_color_modifier() ||
         test_combiner_materials() ||
         test_combiner_edge_cases();
}
