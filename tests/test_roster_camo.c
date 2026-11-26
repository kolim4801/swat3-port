/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_roster_camo: L2 PAR-H2/D7 & PAR-D5 tests for 67-officer career roster
 * (OFFICERS.DAT), character/skin/camo VFS overlays, two-stage CamoTexOverrides
 * & visor/race resolution, squad/officer editor UI, skinned 3D canvas pixel
 * delta, AI marksmanship cooldown scaling, snapshot sanitization, and GOG GOTY
 * owner validation. */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL2/SDL.h>

#include "core/replay.h"
#include "fmt/fmt.h"
#include "input/input.h"
#include "net/net.h"
#include "render/raster3d.h"
#include "sim/ballistics.h"
#include "sim/roster.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                                \
    }                                                                          \
  } while (0)

static const char *get_tmp_root(void)
{
  const char *t = getenv("TMPDIR");
  return (t && *t) ? t : "/srv/storage/tmp";
}

static int write_bytes_excl(const char *path, const void *data, size_t len)
{
  int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (fd < 0)
    return -1;
  const uint8_t *p = data;
  size_t off = 0;
  int err = 0;
  while (off < len) {
    ssize_t w = write(fd, p + off, len - off);
    if (w <= 0) {
      err = 1;
      break;
    }
    off += (size_t)w;
  }
  if (close(fd) != 0)
    err = 1;
  return err ? -1 : 0;
}

static int write_text_file(const char *path, const char *txt)
{
  return write_bytes_excl(path, txt, strlen(txt));
}

/* Minimal valid uncompressed 24-bit BGR BMP (4x4 solid color) for VFS tests. */
static int write_solid_bmp24(const char *path, uint8_t r, uint8_t g, uint8_t b)
{
  enum { W = 4, H = 4 };
  uint8_t buf[54 + W * H * 3];
  memset(buf, 0, sizeof buf);
  uint32_t fsz = (uint32_t)sizeof buf;
  uint32_t pix = W * H * 3;
  buf[0] = 'B';
  buf[1] = 'M';
  buf[2] = (uint8_t)(fsz & 0xffu);
  buf[3] = (uint8_t)((fsz >> 8) & 0xffu);
  buf[4] = (uint8_t)((fsz >> 16) & 0xffu);
  buf[5] = (uint8_t)((fsz >> 24) & 0xffu);
  buf[10] = 54;
  buf[14] = 40;
  buf[18] = W;
  buf[22] = H;
  buf[26] = 1;
  buf[28] = 24;
  buf[34] = (uint8_t)(pix & 0xffu);
  buf[35] = (uint8_t)((pix >> 8) & 0xffu);
  for (int i = 0; i < W * H; i++) {
    buf[54 + i * 3 + 0] = b;
    buf[54 + i * 3 + 1] = g;
    buf[54 + i * 3 + 2] = r;
  }
  return write_bytes_excl(path, buf, sizeof buf);
}

static uint64_t hash_sim(const struct swat3_sim *s)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(s, &r);
  return swat3_replay_digest(&r);
}

struct gsm_resolve_ctx {
  const struct swat3_roster_catalog *roster;
  struct swat3_vfs *vfs;
  int skin_idx;
  int camo_idx;
  const char *race;
  int elem_slot;
};

static const char *gsm_resolve_cb(const char *base_tex, char *scratch,
                                  size_t scratch_sz, void *user)
{
  const struct gsm_resolve_ctx *ctx = user;
  return swat3_roster_resolve_tex(ctx->roster, ctx->vfs, ctx->skin_idx,
                                  ctx->camo_idx, ctx->race, ctx->elem_slot,
                                  base_tex, scratch, scratch_sz);
}

static void put_le16(uint8_t *p, uint16_t v)
{
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void put_le32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
  p[2] = (uint8_t)((v >> 16) & 0xffu);
  p[3] = (uint8_t)((v >> 24) & 0xffu);
}

/* Single stored entry in an in-memory ZIP so swat3_vfs_slurp_mission and
 * mission SCN loads work hermetically without zip CLI tools. */
static int mount_zip_bytes(struct swat3_vfs *v, const char *label,
                           const char *name, const void *data, size_t len)
{
  size_t nl = strlen(name);
  size_t cd = 30u + nl + len;
  size_t total = cd + 46u + nl + 22u;
  if (nl >= 256u)
    return -1;
  uint8_t *b = calloc(1, total);
  if (!b)
    return -1;
  put_le32(b, 0x04034b50u);
  b[4] = 20;
  put_le32(b + 18, (uint32_t)len);
  put_le32(b + 22, (uint32_t)len);
  b[26] = (uint8_t)nl;
  memcpy(b + 30, name, nl);
  memcpy(b + 30 + nl, data, len);
  put_le32(b + cd, 0x02014b50u);
  put_le32(b + cd + 20, (uint32_t)len);
  put_le32(b + cd + 24, (uint32_t)len);
  b[cd + 28] = (uint8_t)nl;
  memcpy(b + cd + 46, name, nl);
  size_t end = cd + 46u + nl;
  put_le32(b + end, 0x06054b50u);
  b[end + 8] = 1;
  b[end + 10] = 1;
  put_le32(b + end + 12, (uint32_t)(46u + nl));
  put_le32(b + end + 16, (uint32_t)cd);
  int rc = swat3_vfs_mount_zip_mem(v, b, total, label);
  free(b);
  return rc;
}

static int mount_zip_entry(struct swat3_vfs *v, const char *label,
                           const char *name, const char *text)
{
  return mount_zip_bytes(v, label, name, text, strlen(text));
}

/* 1. Synthetic VFS: OFFICERS.DAT quirks, overlays, rewind & signature lock */
static int test_officers_overlays_and_rewind(void)
{
  char root[256], d_sd[280], d_dat[300], d_glob[320], d_tex[320];
  char d_mods[300], d_mod[320], d_modd[340];

  snprintf(root, sizeof root, "%s/swat3-rc-XXXXXX", get_tmp_root());
  CHECK(mkdtemp(root) != NULL);
  snprintf(d_sd, sizeof d_sd, "%s/swatdata", root);
  snprintf(d_dat, sizeof d_dat, "%s/data", d_sd);
  snprintf(d_glob, sizeof d_glob, "%s/global", d_dat);
  snprintf(d_tex, sizeof d_tex, "%s/textures", d_sd);
  snprintf(d_mods, sizeof d_mods, "%s/mods", root);
  snprintf(d_mod, sizeof d_mod, "%s/testmod", d_mods);
  snprintf(d_modd, sizeof d_modd, "%s/moddata", d_mod);

  CHECK(mkdir(d_sd, 0700) == 0);
  CHECK(mkdir(d_dat, 0700) == 0);
  CHECK(mkdir(d_glob, 0700) == 0);
  CHECK(mkdir(d_tex, 0700) == 0);
  CHECK(mkdir(d_mods, 0700) == 0);
  CHECK(mkdir(d_mod, 0700) == 0);
  CHECK(mkdir(d_modd, 0700) == 0);

  /* Build OFFICERS.DAT covering 0..66, Officer7 [Officer7_Bio]..[End], and
   * Officer41 trailing comma + callsign "(L7)". */
  char off_buf[24576];
  size_t used = 0;
  used += (size_t)snprintf(
      off_buf + used, sizeof off_buf - used,
      "Officers\n{\n"
      " 0 A 1 0 W default (0,0,0,0)\n");
  for (int id = 1; id < SWAT3_ROSTER_COUNT; id++) {
    int sq = ((id - 1) % 6) + 1;
    char rk = (id <= 6) ? 'E' : (id <= 12 ? 'S' : 'A');
    const char *rc = (id % 3 == 0) ? "H" : ((id % 2 == 0) ? "B" : "W");
    if (id == 41) {
      used += (size_t)snprintf(
          off_buf + used, sizeof off_buf - used,
          " 41 A 2 414141 W o41_f.bmp (0,1,0,0,)\n");
    } else if (id == 7) {
      used += (size_t)snprintf(
          off_buf + used, sizeof off_buf - used,
          " 7 A 1 100007 WG o7_f.bmp (1,0,1,0)\n");
    } else {
      used += (size_t)snprintf(
          off_buf + used, sizeof off_buf - used,
          " %d %c %d %d %s o%d_f.bmp (0,0,0,0)\n",
          id, rk, sq, 100000 + id, rc, id);
    }
    CHECK(used < sizeof off_buf - 256);
  }
  used += (size_t)snprintf(
      off_buf + used, sizeof off_buf - used,
      "}\nStrings\n{\n"
      " default default\n");
  for (int id = 1; id < SWAT3_ROSTER_COUNT; id++) {
    if (id == 41) {
      used += (size_t)snprintf(
          off_buf + used, sizeof off_buf - used,
          " Officer41_FirstName\tSampleFirst\n"
          " Officer41_LastName\tSampleLast (L7)\n"
          " Officer41_Nickname\tSAMPLE\n"
          " Officer41_Bio\tSingle line bio fallback check.\n");
    } else if (id == 7) {
      used += (size_t)snprintf(
          off_buf + used, sizeof off_buf - used,
          " Officer7_FirstName\tTessa\n"
          " Officer7_LastName\tVance\n"
          " Officer7_Nickname\tVANCE\n"
          " [Officer7_Bio]\n"
          "First bio line for unit.\n"
          "Second bio line.\n"
          " [End]\n");
    } else {
      used += (size_t)snprintf(
          off_buf + used, sizeof off_buf - used,
          " Officer%d_FirstName\tFirst%d\n"
          " Officer%d_LastName\tLast%d\n"
          " Officer%d_Nickname\tN%d\n",
          id, id, id, id, id, id);
    }
    CHECK(used < sizeof off_buf - 64);
  }
  used += (size_t)snprintf(off_buf + used, sizeof off_buf - used, "}\n");
  CHECK(used < sizeof off_buf);

  char p_off[380], p_chr[380], p_skn[380], p_cam[380], p_str[380];
  char p_mchr[380], p_mskn[380], p_mcam[380], p_mstr[380];
  snprintf(p_off, sizeof p_off, "%s/officers.dat", d_glob);
  snprintf(p_chr, sizeof p_chr, "%s/characters.dat", d_glob);
  snprintf(p_skn, sizeof p_skn, "%s/skins.dat", d_glob);
  snprintf(p_cam, sizeof p_cam, "%s/camo.dat", d_glob);
  snprintf(p_str, sizeof p_str, "%s/strings.dat", root);
  snprintf(p_mchr, sizeof p_mchr, "%s/modcharacters.dat", d_modd);
  snprintf(p_mskn, sizeof p_mskn, "%s/modskins.dat", d_modd);
  snprintf(p_mcam, sizeof p_mcam, "%s/modcamo.dat", d_modd);
  snprintf(p_mstr, sizeof p_mstr, "%s/modstrings.dat", d_mod);

  const char *chr_txt =
      "Characters\n{\n"
      " default 5 5 5 1 0 swt swt Default\n"
      " officer1 3 8 6 10 0 swt_elem swt LeadOne\n"
      " officer7 2 8 6 9 0 swt_elem swt Tessa Vance\n"
      " officer41 4 7 6 11 0 swt_lgt swt FortyOne\n"
      " susp_a 7 4 8 2 1 susp swt Suspect A\n"
      "}\n";
  const char *mchr_txt =
      "Characters\n{\n"
      " officer1 2 10 7 12 0 swt_elem swt_hvy ModLead\n"
      "}\n";
  const char *michr_txt =
      "Characters\n{\n"
      " mission_vip 1 3 1 5 0 vip_skin none Mission VIP\n"
      "}\n";

  const char *skn_txt =
      "Skins\n{\n"
      " swt_lgt swt_lgt_high.gsm swt_lgt_low.gsm boot 1 0 0 0 0 0 0 0 0 0 0\n"
      " swt_elem swt_elem_high.gsm swt_elem_low.gsm boot 1 0 0 0 0 0 0 0 0 0 0\n"
      " susp susp_high.gsm susp_low.gsm shoe 0 0 0 0 0 0 0 0 0 0 0\n"
      "}\n";
  const char *mskn_txt =
      "Skins\n{\n"
      " swt_lgt mod_lgt_high.gsm mod_lgt_low.gsm modboot 1 0 0 0 0 0 0 0 0 0 0\n"
      "}\n";
  const char *miskn_txt =
      "Skins\n{\n"
      " vip_skin vip_high.gsm vip_low.gsm shoe 0 0 0 0 0 0 0 0 0 0 0\n"
      "}\n";

  const char *cam_txt =
      "Camos\n{\n"
      " navy 1 swt_camo_navy.bmp $navycamo\n"
      " wood 1 swt_camo_wood.bmp $woodcamo\n"
      " city 1 swt_camo_city.bmp $citycamo\n"
      "}\n"
      "CamoTexOverrides\n{\n"
      " city swt_lgt SWT_LGT_VEST SWT_CITY_VEST\n"
      " navy swt_lgt SWT_NAVY_LGT_VEST SWT_NAVY_VEST\n"
      "}\n";
  const char *mcam_txt =
      "Camos\n{\n"
      " city 1 swt_camo_city2.bmp $untranslated_city\n"
      " blk 1 swt_camo_blk.bmp $blkcamo\n"
      "}\n"
      "CamoTexOverrides\n{\n"
      " blk swt_lgt SWT_BLK_LGT_VEST SWT_BLK_VEST\n"
      "}\n";
  const char *str_txt =
      "Strings\n{\n"
      " navycamo\tBase Navy\n"
      " woodcamo\tWoodland Green\n"
      " citycamo\tUrban City\n"
      "}\n";
  const char *mstr_txt =
      "Strings\n{\n"
      " navycamo\tMod Override Navy\n"
      " blkcamo\tTactical Black\n"
      "}\n";

  CHECK(write_text_file(p_off, off_buf) == 0);
  CHECK(write_text_file(p_chr, chr_txt) == 0);
  CHECK(write_text_file(p_skn, skn_txt) == 0);
  CHECK(write_text_file(p_cam, cam_txt) == 0);
  CHECK(write_text_file(p_str, str_txt) == 0);
  CHECK(write_text_file(p_mchr, mchr_txt) == 0);
  CHECK(write_text_file(p_mskn, mskn_txt) == 0);
  CHECK(write_text_file(p_mcam, mcam_txt) == 0);
  CHECK(write_text_file(p_mstr, mstr_txt) == 0);

  /* Populate BMPs needed for VFS existence checks & 3D pixel delta test */
  static const struct {
    const char *name;
    uint8_t r, g, b;
  } bmps[] = {
    { "SWT_CAMO_LEGS.bmp", 200, 30, 30 },
    { "SWT_NAVY_LEGS.bmp", 20, 40, 220 },
    { "SWT_WOOD_LEGS.bmp", 20, 180, 40 },
    { "SWT_CITY_VEST.bmp", 130, 130, 140 },
    { "SWT_NAVY_VEST.bmp", 10, 30, 160 },
    { "SWT_BLK_VEST.bmp", 30, 30, 35 },
    { "SWT_ELEM_VISOR.bmp", 220, 220, 40 },
    { "SWT_RED_VISOR.bmp", 220, 40, 40 },
    { "SWT_BLUE_VISOR.bmp", 40, 120, 220 },
    { "SWT_WHTBLU_FACE.bmp", 210, 180, 150 },
    { "SWT_WHTBRN_FACE.bmp", 205, 175, 145 },
    { "SWT_WHTGRN_FACE.bmp", 200, 175, 145 },
    { "SWT_BLK_FACE.bmp", 110, 75, 50 },
    { "SWT_HISP_FACE.bmp", 175, 135, 100 },
    { "SWT_ASIAN_FACE.bmp", 205, 175, 135 },
    { "SWT_WHT_FACE_EXP.bmp", 210, 180, 150 },
    { "SWT_HISP_FACE_EXP.bmp", 175, 135, 100 },
    { "SWT_ARMS_WHT.bmp", 210, 180, 150 },
    { "SWT_ARMS_BLK.bmp", 110, 75, 50 },
    { "SWT_ARMS_HISP.bmp", 175, 135, 100 },
    { "SWT_ARMS_ASIAN.bmp", 205, 175, 135 }
  };
  for (size_t i = 0; i < sizeof bmps / sizeof bmps[0]; i++) {
    char p_bmp[380];
    snprintf(p_bmp, sizeof p_bmp, "%s/%s", d_tex, bmps[i].name);
    CHECK(write_solid_bmp24(p_bmp, bmps[i].r, bmps[i].g, bmps[i].b) == 0);
  }

  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v && swat3_vfs_mount_dir(v, root) == 0 &&
        swat3_vfs_mount_dir(v, d_mod) == 0 &&
        swat3_vfs_mount_dir(v, d_tex) == 0);
  CHECK(mount_zip_entry(v, "missions/testmap.zip",
                        "data/missioncharacters.dat", michr_txt) == 0);
  CHECK(mount_zip_entry(v, "missions/testmap.zip",
                        "data/missionskins.dat", miskn_txt) == 0);

  struct swat3_roster_catalog cat;
  CHECK(swat3_roster_load(&cat, v) == 0);

  /* Officer 41 trailing comma + callsign "(L7)" + single-line Bio */
  CHECK(strcmp(cat.officers[41].first, "SampleFirst") == 0);
  CHECK(strcmp(cat.officers[41].last, "SampleLast") == 0);
  CHECK(strcmp(cat.officers[41].nick, "SAMPLE") == 0);
  CHECK(strcmp(cat.officers[41].callsign, "L7") == 0);
  CHECK(cat.officers[41].medals[0] == 0 && cat.officers[41].medals[1] == 1 &&
        cat.officers[41].medals[2] == 0 && cat.officers[41].medals[3] == 0);
  CHECK(strstr(cat.officers[41].bio, "Single line bio") != NULL);

  /* Officer 7 multi-line [Officer7_Bio]..[End] */
  CHECK(strcmp(cat.officers[7].last, "Vance") == 0);
  CHECK(strcmp(cat.officers[7].race, "WG") == 0);
  CHECK(strstr(cat.officers[7].bio, "First bio line") != NULL);
  CHECK(strstr(cat.officers[7].bio, "Second bio line") != NULL);

  /* Mod char/skin override merged into officer1 + latest reverse lookup */
  CHECK(cat.officers[1].marksmanship == 10);
  CHECK(strcmp(cat.officers[1].armor, "swt_hvy") == 0);
  int lgt_idx = swat3_roster_find_skin(&cat, "swt_lgt");
  CHECK(lgt_idx >= 0 && strcmp(cat.skins[lgt_idx].lod0, "mod_lgt_high.gsm") == 0);

  /* Camo + modcamo + modstrings override */
  int navy_idx = swat3_roster_find_camo(&cat, "navy");
  int wood_idx = swat3_roster_find_camo(&cat, "wood");
  int city_idx = swat3_roster_find_camo(&cat, "city");
  int blk_idx = swat3_roster_find_camo(&cat, "blk");
  CHECK(navy_idx >= 0 && wood_idx >= 0 && city_idx >= 0 && blk_idx >= 0);
  CHECK(strcmp(cat.camos[navy_idx].name, "Mod Override Navy") == 0);
  CHECK(strcmp(cat.camos[wood_idx].name, "Woodland Green") == 0);
  CHECK(strcmp(cat.camos[city_idx].name, "untranslated_city") == 0);
  CHECK(strcmp(cat.camos[blk_idx].name, "Tactical Black") == 0);

  /* Mission overlays append cleanly without changing global signature, then rewind */
  uint64_t base_sig = cat.signature;
  uint32_t base_nc = cat.base_nchars, base_ns = cat.base_nskins;
  CHECK(swat3_roster_find_char(&cat, "mission_vip") < 0);
  CHECK(swat3_roster_find_skin(&cat, "vip_skin") < 0);
  CHECK(swat3_roster_load_mission(&cat, v, "testmap") == 0);
  CHECK(cat.nchars > base_nc && cat.nskins > base_ns);
  CHECK(swat3_roster_find_char(&cat, "mission_vip") >= 0);
  CHECK(swat3_roster_find_skin(&cat, "vip_skin") >= 0);
  CHECK(cat.signature == base_sig && cat.mission_signature != 0);
  swat3_roster_rewind_mission(&cat);
  CHECK(cat.nchars == base_nc && cat.nskins == base_ns);
  CHECK(swat3_roster_find_char(&cat, "mission_vip") < 0);
  CHECK(swat3_roster_find_skin(&cat, "vip_skin") < 0);
  CHECK(cat.signature == base_sig && cat.mission_signature == 0);

  /* 2. Two-stage _CAMO_ -> CamoTexOverrides + visor + race face/arms + missing fallback */
  char out[64];
  /* Visors by slot (0=ELEM, 1..2=RED, 3..4=BLUE) */
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, navy_idx, "W", 0,
                                        "SWT_ELEM_VISOR.bmp", out, sizeof out),
               "SWT_ELEM_VISOR.bmp") == 0);
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, navy_idx, "W", 1,
                                        "SWT_ELEM_VISOR.bmp", out, sizeof out),
               "SWT_RED_VISOR.bmp") == 0);
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, navy_idx, "W", 3,
                                        "SWT_ELEM_VISOR.bmp", out, sizeof out),
               "SWT_BLUE_VISOR.bmp") == 0);

  /* Race faces (_FACE / _FACE_EXP) and arms */
  static const struct {
    const char *race;
    const char *want_face;
    const char *want_arms;
  } race_cases[] = {
    { "W",  "SWT_WHTBLU_FACE.bmp", "SWT_ARMS_WHT.bmp" },
    { "WB", "SWT_WHTBRN_FACE.bmp", "SWT_ARMS_WHT.bmp" },
    { "WG", "SWT_WHTGRN_FACE.bmp", "SWT_ARMS_WHT.bmp" },
    { "B",  "SWT_BLK_FACE.bmp",    "SWT_ARMS_BLK.bmp" },
    { "H",  "SWT_HISP_FACE.bmp",   "SWT_ARMS_HISP.bmp" },
    { "A",  "SWT_ASIAN_FACE.bmp",  "SWT_ARMS_ASIAN.bmp" }
  };
  for (size_t i = 0; i < sizeof race_cases / sizeof race_cases[0]; i++) {
    CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, navy_idx,
                                          race_cases[i].race, 1,
                                          "SWT_WHTBLU_FACE.bmp", out, sizeof out),
                 race_cases[i].want_face) == 0);
    CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, navy_idx,
                                          race_cases[i].race, 1,
                                          "SWT_ARMS_WHT.bmp", out, sizeof out),
                 race_cases[i].want_arms) == 0);
  }
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, navy_idx, "H", 2,
                                        "SWT_WHT_FACE_EXP.bmp", out, sizeof out),
               "SWT_HISP_FACE_EXP.bmp") == 0);

  /* Direct CamoTexOverrides hit (city + swt_lgt + SWT_LGT_VEST -> SWT_CITY_VEST.bmp) */
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, city_idx, "W", 1,
                                        "SWT_LGT_VEST.bmp", out, sizeof out),
               "SWT_CITY_VEST.bmp") == 0);

  /* Stage-1 _CAMO_ expansion hit (navy -> SWT_NAVY_LEGS.bmp) */
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, navy_idx, "W", 1,
                                        "SWT_CAMO_LEGS.bmp", out, sizeof out),
               "SWT_NAVY_LEGS.bmp") == 0);

  /* Stage-2 _CAMO_ -> CamoTexOverrides hit (SWT_CAMO_LGT_VEST -> SWT_BLK_LGT_VEST -> SWT_BLK_VEST.bmp) */
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, blk_idx, "W", 1,
                                        "SWT_CAMO_LGT_VEST.bmp", out, sizeof out),
               "SWT_BLK_VEST.bmp") == 0);
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, navy_idx, "W", 1,
                                        "SWT_CAMO_LGT_VEST.bmp", out, sizeof out),
               "SWT_NAVY_VEST.bmp") == 0);

  /* Missing target in VFS must fall back cleanly to base_tex */
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, blk_idx, "W", 1,
                                        "SWT_CAMO_LEGS.bmp", out, sizeof out),
               "SWT_CAMO_LEGS.bmp") == 0);
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_idx, city_idx, "W", 1,
                                        "SWT_CAMO_LEGS.bmp", out, sizeof out),
               "SWT_CAMO_LEGS.bmp") == 0);

  /* 3. Skinned 3D canvas pixel delta between Navy & Woodland camos */
  struct swat3_gsm gsm;
  memset(&gsm, 0, sizeof gsm);
  struct swat3_vec3 gverts[4] = {
    { -25.f, 10.f, 0.f }, { 25.f, 10.f, 0.f },
    {  25.f, 50.f, 0.f }, { -25.f, 50.f, 0.f }
  };
  struct swat3_vec2 guvs[4] = {
    { 0.f, 0.f }, { 1.f, 0.f }, { 1.f, 1.f }, { 0.f, 1.f }
  };
  struct swat3_gsm_corner gc[4] = {
    { 0, 0 }, { 1, 1 }, { 2, 2 }, { 3, 3 }
  };
  struct swat3_gsm_tri gt[4] = {
    { 0, 0, 1, 2 }, { 0, 0, 2, 3 }, { 0, 0, 2, 1 }, { 0, 0, 3, 2 }
  };
  gsm.npos = 4;
  gsm.nuvs = 4;
  gsm.ncorners = 4;
  gsm.ntris = 4;
  gsm.ntex = 1;
  gsm.pos = gverts;
  gsm.uvs = guvs;
  gsm.corners = gc;
  gsm.tris = gt;
  snprintf(gsm.tex_names[0], sizeof gsm.tex_names[0], "SWT_CAMO_LEGS.bmp");
  gsm.bmin = (struct swat3_vec3){ -30.f, 0.f, -5.f };
  gsm.bmax = (struct swat3_vec3){  30.f, 60.f, 5.f };

  struct swat3_canvas c1, c2;
  CHECK(swat3_canvas_init(&c1, 160, 120) == 0);
  CHECK(swat3_canvas_init(&c2, 160, 120) == 0);
  swat3_canvas_clear(&c1, 0x101018ffu);
  swat3_canvas_clear(&c2, 0x101018ffu);
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, v);
  struct swat3_camera cam = { 0 };
  cam.pos = (struct swat3_vec3){ -48.f, 30.f, 0.f };
  cam.fov_y_deg = 90.f;

  struct gsm_resolve_ctx gctx = { &cat, v, lgt_idx, navy_idx, "W", 1 };
  swat3_canvas_draw_gsm_world_skinned(&c1, &cam, &gsm,
                                      (struct swat3_vec3){ 0.f, 0.f, 0.f },
                                      0.f, 1.f, 0xffffffffu, &tc,
                                      gsm_resolve_cb, &gctx);
  gctx.camo_idx = wood_idx;
  swat3_canvas_draw_gsm_world_skinned(&c2, &cam, &gsm,
                                      (struct swat3_vec3){ 0.f, 0.f, 0.f },
                                      0.f, 1.f, 0xffffffffu, &tc,
                                      gsm_resolve_cb, &gctx);
  uint32_t mid_navy = c1.fb[(c1.h / 2) * c1.w + (c1.w / 2)];
  uint32_t mid_wood = c2.fb[(c2.h / 2) * c2.w + (c2.w / 2)];
  CHECK(mid_navy != 0x101018ffu && mid_wood != 0x101018ffu);
  CHECK(mid_navy != mid_wood);
  /* Navy is blue-dominant (B > G); Woodland is green-dominant (G > B) */
  CHECK(((mid_navy >> 8) & 0xffu) > ((mid_navy >> 16) & 0xffu));
  CHECK(((mid_wood >> 16) & 0xffu) > ((mid_wood >> 8) & 0xffu));

  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&c1);
  swat3_canvas_free(&c2);

  /* 4. Squad 1..6 distinct selection, non-duplicate cycling, edit/reject/reset */
  for (int sq = 1; sq <= 6; sq++) {
    uint8_t slots[5] = { 0 };
    swat3_roster_select_squad(&cat, sq, slots);
    for (int a = 0; a < 5; a++) {
      CHECK(slots[a] >= 1 && slots[a] < SWAT3_ROSTER_COUNT);
      for (int b = a + 1; b < 5; b++)
        CHECK(slots[a] != slots[b]);
    }
    CHECK(cat.officers[slots[0]].squad == (uint8_t)sq);
    CHECK(cat.officers[slots[0]].rank == 'E');
    for (int s = 0; s < 5; s++) {
      swat3_roster_cycle_slot(&cat, sq, slots, s, 1);
      swat3_roster_cycle_slot(&cat, sq, slots, s, -1);
      for (int a = 0; a < 5; a++)
        for (int b = a + 1; b < 5; b++)
          CHECK(slots[a] != slots[b]);
    }
  }

  /* Required first/last reject whitespace-only inputs without mutating; optional nick trims to "" */
  uint64_t before_edit = cat.signature;
  CHECK(swat3_roster_edit_apply(&cat, 7, "   \t  ", "\n   ", "  ", 22, "B") != 0);
  CHECK(strcmp(cat.officers[7].first, "Tessa") == 0);
  CHECK(strcmp(cat.officers[7].last, "Vance") == 0);
  CHECK(strcmp(cat.officers[7].race, "WG") == 0);
  CHECK(cat.officers[7].years == 9);
  CHECK(swat3_roster_edit_apply(&cat, 7, NULL, NULL, "  ", 22, "B") == 0);
  CHECK(strcmp(cat.officers[7].first, "Tessa") == 0);
  CHECK(strcmp(cat.officers[7].last, "Vance") == 0);
  CHECK(cat.officers[7].nick[0] == '\0');
  CHECK(cat.officers[7].years == 22);
  CHECK(strcmp(cat.officers[7].race, "B") == 0);
  CHECK(cat.signature == before_edit);

  CHECK(swat3_roster_edit_apply(&cat, 7, " Elena ", " Reyes-K ", "HAWKEYE",
                                -4, "A") == 0);
  CHECK(strcmp(cat.officers[7].first, "Elena") == 0);
  CHECK(strcmp(cat.officers[7].last, "Reyes-K") == 0);
  CHECK(strcmp(cat.officers[7].nick, "HAWKEYE") == 0);
  CHECK(cat.officers[7].years == 0);
  CHECK(strcmp(cat.officers[7].race, "A") == 0);

  CHECK(swat3_roster_edit_reset(&cat, 7) == 0);
  CHECK(strcmp(cat.officers[7].first, "Tessa") == 0);
  CHECK(strcmp(cat.officers[7].last, "Vance") == 0);
  CHECK(strcmp(cat.officers[7].race, "WG") == 0);
  CHECK(cat.officers[7].years == 9);
  CHECK(cat.signature == before_edit);

  swat3_roster_free(&cat);
  swat3_vfs_destroy(v);

  /* Remove temp synthetic tree */
  for (size_t i = 0; i < sizeof bmps / sizeof bmps[0]; i++) {
    char p_bmp[380];
    snprintf(p_bmp, sizeof p_bmp, "%s/%s", d_tex, bmps[i].name);
    unlink(p_bmp);
  }
  unlink(p_mstr);
  unlink(p_mcam);
  unlink(p_mskn);
  unlink(p_mchr);
  rmdir(d_modd);
  rmdir(d_mod);
  rmdir(d_mods);
  unlink(p_str);
  unlink(p_cam);
  unlink(p_skn);
  unlink(p_chr);
  unlink(p_off);
  rmdir(d_tex);
  rmdir(d_glob);
  rmdir(d_dat);
  rmdir(d_sd);
  rmdir(root);
  return 0;
}

/* 2. Full UI state machine: Armory <-> Roster <-> Edit <-> Confirm Reset */
static int test_roster_ui_flow(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);

  struct swat3_canvas cv;
  CHECK(swat3_canvas_init(&cv, 640, 480) == 0);
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, NULL);
  struct swat3_ui ui;
  swat3_ui_init(&ui);

  /* Navigation: MISSION_SELECT -> R key -> ROSTER -> Esc -> MISSION_SELECT */
  ui.screen = SWAT3_UI_MISSION_SELECT;
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 21) == 0);
  CHECK(ui.screen == SWAT3_UI_ROSTER && ui.roster_return == SWAT3_UI_MISSION_SELECT);
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 41) == 0);
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT);

  /* ARMORY -> R key -> ROSTER -> Esc -> ARMORY -> Pad X -> ROSTER */
  ui.screen = SWAT3_UI_ARMORY;
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 21) == 0);
  CHECK(ui.screen == SWAT3_UI_ROSTER && ui.roster_return == SWAT3_UI_ARMORY);
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 41) == 0);
  CHECK(ui.screen == SWAT3_UI_ARMORY);

  uint32_t act = 99;
  CHECK(swat3_ui_pad_nav(&ui, sim, NULL, SDL_CONTROLLER_BUTTON_X, &act) == 1);
  CHECK(act == 0 && ui.screen == SWAT3_UI_ROSTER);
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 41) == 0);
  CHECK(ui.screen == SWAT3_UI_ARMORY);

  /* Armory face mugshot pointer tap above y0 (slot 0 center (63,96) on 640x480) */
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, 63.f / 640.f, 96.f / 480.f) == 1);
  CHECK(ui.screen == SWAT3_UI_ROSTER && ui.roster_return == SWAT3_UI_ARMORY &&
        ui.roster_slot == 1);

  /* Inside ROSTER: verify 11 buttons, squad cycle, slot cycle, camo cycle */
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  CHECK(ui.nbtns == 11);
  uint8_t sq_before = sim->squad_id;
  float bx = (ui.btns[0].x + ui.btns[0].w * 0.5f) / (float)cv.w;
  float by = (ui.btns[0].y + ui.btns[0].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(sim->squad_id != sq_before);

  uint8_t slot1_before = sim->squad_slots[1];
  bx = (ui.btns[2].x + ui.btns[2].w * 0.5f) / (float)cv.w;
  by = (ui.btns[2].y + ui.btns[2].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(sim->squad_slots[1] != slot1_before);
  for (int a = 0; a < 5; a++)
    for (int b = a + 1; b < 5; b++)
      CHECK(sim->squad_slots[a] != sim->squad_slots[b]);

  /* Changing squad/slot with a mission loaded updates spawned officers + survives snapshot */
  CHECK(sim->player.officer_id == sim->squad_slots[0]);
  CHECK(sim->npcs[0].officer_id == sim->squad_slots[1]);
  CHECK(sim->npcs[1].officer_id == sim->squad_slots[3]);
  {
    struct swat3_sim *csim = calloc(1, sizeof *csim);
    struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
    CHECK(csim && snap && swat3_sim_init(csim, NULL) == 0);
    swat3_sim_export_snapshot(sim, snap);
    CHECK(swat3_sim_import_snapshot(csim, snap) == 0);
    CHECK(csim->npcs[0].officer_id == sim->squad_slots[1]);
    CHECK(csim->npcs[1].officer_id == sim->squad_slots[3]);
    CHECK(hash_sim(sim) == hash_sim(csim));
    free(snap);
    swat3_sim_shutdown(csim);
    free(csim);
  }

  uint8_t camo_before = sim->active_camo;
  bx = (ui.btns[6].x + ui.btns[6].w * 0.5f) / (float)cv.w;
  by = (ui.btns[6].y + ui.btns[6].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(sim->active_camo != camo_before);

  /* Open EDIT OFFICER for inspected slot */
  ui.roster_slot = 1;
  uint8_t edit_oid = sim->squad_slots[1];
  char orig_last[21];
  snprintf(orig_last, sizeof orig_last, "%s", sim->roster.officers[edit_oid].last);

  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  bx = (ui.btns[8].x + ui.btns[8].w * 0.5f) / (float)cv.w;
  by = (ui.btns[8].y + ui.btns[8].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_EDIT_OFFICER && ui.edit_officer_id == edit_oid);

  /* Render EDIT OFFICER, verify physical scancodes do not type QWERTY letters,
   * input mixed case + punctuation via swat3_ui_text_input, and Cancel */
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  CHECK(ui.nbtns == 10);
  for (int i = 0; i < 24; i++)
    CHECK(swat3_ui_key_nav(&ui, sim, NULL, 42) == 0); /* Backspace */
  CHECK(ui.edit_last[0] == '\0');
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 4) == 0);  /* SDL_SCANCODE_A must not type 'A' */
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 29) == 0); /* SDL_SCANCODE_Z must not type 'Z' */
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 44) == 0); /* SDL_SCANCODE_SPACE must not type ' ' */
  CHECK(ui.edit_last[0] == '\0');
  CHECK(swat3_ui_text_input(&ui, "mcCoy-d'Art") == 1);
  CHECK(strcmp(ui.edit_last, "mcCoy-d'Art") == 0);

  /* Cancel (btn 8) must NOT mutate roster; text_input returns 0 outside EDIT_OFFICER */
  bx = (ui.btns[8].x + ui.btns[8].w * 0.5f) / (float)cv.w;
  by = (ui.btns[8].y + ui.btns[8].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_ROSTER);
  CHECK(strcmp(sim->roster.officers[edit_oid].last, orig_last) == 0);
  CHECK(swat3_ui_text_input(&ui, "Ignored") == 0);

  /* Re-enter EDIT OFFICER, verify NFC + NFD UTF-8 -> CP1252 accented names, exact user case,
   * distinct canvas glyph rendering, Accept (btn 7), and snapshot roundtrip preservation */
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  bx = (ui.btns[8].x + ui.btns[8].w * 0.5f) / (float)cv.w;
  by = (ui.btns[8].y + ui.btns[8].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_EDIT_OFFICER);
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  for (int i = 0; i < 24; i++)
    (void)swat3_ui_key_nav(&ui, sim, NULL, 42);
  CHECK(swat3_ui_text_input(&ui, "Jos\xc3\xa9-Mar\xc3\xad" "a") == 1);
  CHECK(strcmp(ui.edit_last, "Jos\xe9-Mar\xed" "a") == 0);
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 43) == 0); /* Tab -> First Name (field 1) */
  CHECK(ui.edit_field == 1);
  for (int i = 0; i < 24; i++)
    (void)swat3_ui_key_nav(&ui, sim, NULL, 42);
  CHECK(swat3_ui_text_input(&ui, "Mu\xcc\x88ller") == 1); /* NFD Combining Diaeresis */
  CHECK(strcmp(ui.edit_first, "M\xfcller") == 0);
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 43) == 0); /* Tab -> Nickname (field 2) */
  CHECK(ui.edit_field == 2);
  for (int i = 0; i < 36; i++)
    (void)swat3_ui_key_nav(&ui, sim, NULL, 42);
  CHECK(swat3_ui_text_input(&ui, "FRAN\xc3\x87OIS") == 1);
  CHECK(strcmp(ui.edit_nick, "FRAN\xc7OIS") == 0);

  /* Canvas draws CP1252 accented glyph distinctly from both plain ASCII 'e' and space */
  {
    struct swat3_canvas cg_acc, cg_asc, cg_spc;
    CHECK(swat3_canvas_init(&cg_acc, 48, 24) == 0 &&
          swat3_canvas_init(&cg_asc, 48, 24) == 0 &&
          swat3_canvas_init(&cg_spc, 48, 24) == 0);
    swat3_canvas_clear(&cg_acc, 0x050505ffu);
    swat3_canvas_clear(&cg_asc, 0x050505ffu);
    swat3_canvas_clear(&cg_spc, 0x050505ffu);
    swat3_canvas_draw_text(&cg_acc, 4, 6, 1, 0xffffffffu, "Jos\xe9");
    swat3_canvas_draw_text(&cg_asc, 4, 6, 1, 0xffffffffu, "Jose");
    swat3_canvas_draw_text(&cg_spc, 4, 6, 1, 0xffffffffu, "Jos ");
    CHECK(memcmp(cg_acc.fb, cg_asc.fb, 48u * 24u * sizeof(uint32_t)) != 0);
    CHECK(memcmp(cg_acc.fb, cg_spc.fb, 48u * 24u * sizeof(uint32_t)) != 0);

    /* Common CP1252 symbols (e.g. degree 0xB0 / multiply 0xD7) render distinctly from spaces */
    swat3_canvas_clear(&cg_acc, 0x050505ffu);
    swat3_canvas_clear(&cg_spc, 0x050505ffu);
    swat3_canvas_draw_text(&cg_acc, 4, 6, 1, 0xffffffffu, "A\xb0\xd7");
    swat3_canvas_draw_text(&cg_spc, 4, 6, 1, 0xffffffffu, "A  ");
    CHECK(memcmp(cg_acc.fb, cg_spc.fb, 48u * 24u * sizeof(uint32_t)) != 0);
    swat3_canvas_free(&cg_acc);
    swat3_canvas_free(&cg_asc);
    swat3_canvas_free(&cg_spc);
  }

  /* Every UTF-8 codepoint accepted by swat3_ui_text_input as a non-space byte
   * must paint visible non-background pixels; dropped full-field base chars must
   * never let a trailing combining mark mutate the previous stored character. */
  {
    struct swat3_ui tui;
    swat3_ui_init(&tui);
    tui.screen = SWAT3_UI_EDIT_OFFICER;
    tui.edit_field = 0;

    struct swat3_canvas gc;
    CHECK(swat3_canvas_init(&gc, 12, 12) == 0);
    static const uint32_t extra_cps[] = {
      0x2013u, 0x2014u, 0x2018u, 0x2019u, 0x201cu, 0x201du
    };
    size_t ntotal = (0x024fu - 0x21u + 1u) + sizeof extra_cps / sizeof extra_cps[0];
    for (size_t idx = 0; idx < ntotal; idx++) {
      uint32_t cp = (idx <= (0x024fu - 0x21u))
                  ? (0x21u + (uint32_t)idx)
                  : extra_cps[idx - (0x024fu - 0x21u + 1u)];
      char u8[5];
      if (cp < 0x80u) {
        u8[0] = (char)cp; u8[1] = '\0';
      } else if (cp < 0x800u) {
        u8[0] = (char)(0xc0u | (cp >> 6));
        u8[1] = (char)(0x80u | (cp & 0x3fu));
        u8[2] = '\0';
      } else {
        u8[0] = (char)(0xe0u | (cp >> 12));
        u8[1] = (char)(0x80u | ((cp >> 6) & 0x3fu));
        u8[2] = (char)(0x80u | (cp & 0x3fu));
        u8[3] = '\0';
      }
      tui.edit_last[0] = '\0';
      tui.edit_can_combine = 0;
      CHECK(swat3_ui_text_input(&tui, u8) == 1);
      if (tui.edit_last[0] && (unsigned char)tui.edit_last[0] != ' ') {
        swat3_canvas_clear(&gc, 0x050505ffu);
        swat3_canvas_draw_text(&gc, 2, 2, 1, 0xffffffffu, tui.edit_last);
        int visible = 0;
        for (size_t p = 0; p < 12u * 12u; p++) {
          if (gc.fb[p] != 0x050505ffu) { visible = 1; break; }
        }
        CHECK(visible == 1);
      }
    }
    swat3_canvas_free(&gc);

    /* Full-field NFD combining guard vs 19-char normal NFD composition */
    tui.edit_last[0] = '\0';
    tui.edit_can_combine = 0;
    CHECK(swat3_ui_text_input(&tui, "1234567890123456789a") == 1);
    CHECK(swat3_ui_text_input(&tui, "e\xcc\x81") == 1);
    CHECK(swat3_ui_text_input(&tui, "\xcc\x81") == 1);
    CHECK(strcmp(tui.edit_last, "1234567890123456789a") == 0);

    tui.edit_last[0] = '\0';
    tui.edit_can_combine = 0;
    CHECK(swat3_ui_text_input(&tui, "1234567890123456789") == 1);
    CHECK(swat3_ui_text_input(&tui, "e\xcc\x81") == 1);
    CHECK(strcmp(tui.edit_last, "1234567890123456789\xe9") == 0);
  }

  bx = (ui.btns[7].x + ui.btns[7].w * 0.5f) / (float)cv.w;
  by = (ui.btns[7].y + ui.btns[7].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_ROSTER);
  CHECK(strcmp(sim->roster.officers[edit_oid].last, "Jos\xe9-Mar\xed" "a") == 0);
  CHECK(strcmp(sim->roster.officers[edit_oid].first, "M\xfcller") == 0);
  CHECK(strcmp(sim->roster.officers[edit_oid].nick, "FRAN\xc7OIS") == 0);

  /* Accented profile survives snapshot export/import */
  {
    struct swat3_sim *as = calloc(1, sizeof *as);
    struct swat3_sim_snapshot *sn = calloc(1, sizeof *sn);
    CHECK(as && sn && swat3_sim_init(as, NULL) == 0);
    swat3_sim_export_snapshot(sim, sn);
    CHECK(swat3_sim_import_snapshot(as, sn) == 0);
    CHECK(strcmp(as->roster.officers[edit_oid].last, "Jos\xe9-Mar\xed" "a") == 0);
    CHECK(strcmp(as->roster.officers[edit_oid].first, "M\xfcller") == 0);
    CHECK(strcmp(as->roster.officers[edit_oid].nick, "FRAN\xc7OIS") == 0);
    free(sn);
    swat3_sim_shutdown(as);
    free(as);
  }

  /* Trigger CONFIRM_DEL_OFFICER: stale roster hitboxes must NOT fire before redraw */
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  float sq_bx = (ui.btns[0].x + ui.btns[0].w * 0.5f) / (float)cv.w;
  float sq_by = (ui.btns[0].y + ui.btns[0].h * 0.5f) / (float)cv.h;
  bx = (ui.btns[9].x + ui.btns[9].w * 0.5f) / (float)cv.w;
  by = (ui.btns[9].y + ui.btns[9].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_CONFIRM_DEL_OFFICER);
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, sq_bx, sq_by) == 0);
  CHECK(ui.screen == SWAT3_UI_CONFIRM_DEL_OFFICER);
  CHECK(strcmp(sim->roster.officers[edit_oid].last, "Jos\xe9-Mar\xed" "a") == 0);
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  CHECK(ui.nbtns == 2);
  bx = (ui.btns[1].x + ui.btns[1].w * 0.5f) / (float)cv.w;
  by = (ui.btns[1].y + ui.btns[1].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_ROSTER);
  CHECK(strcmp(sim->roster.officers[edit_oid].last, "Jos\xe9-Mar\xed" "a") == 0);

  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  bx = (ui.btns[9].x + ui.btns[9].w * 0.5f) / (float)cv.w;
  by = (ui.btns[9].y + ui.btns[9].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_CONFIRM_DEL_OFFICER);
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  bx = (ui.btns[0].x + ui.btns[0].w * 0.5f) / (float)cv.w;
  by = (ui.btns[0].y + ui.btns[0].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_ROSTER);
  CHECK(strcmp(sim->roster.officers[edit_oid].last, orig_last) == 0);

  /* Preserve catalog years > 40 across unrelated edits, and keep editor open on invalid Save */
  uint8_t saved_orig_years = sim->roster.base_officers[edit_oid].years;
  sim->roster.base_officers[edit_oid].years = 55;
  sim->roster.officers[edit_oid].years = 55;
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  bx = (ui.btns[8].x + ui.btns[8].w * 0.5f) / (float)cv.w;
  by = (ui.btns[8].y + ui.btns[8].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_EDIT_OFFICER && ui.edit_years == 55);
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  /* Select Nickname (btn 2), set "Vet", then empty Last Name -> Accept must stay open */
  ui.edit_field = 2;
  for (int i = 0; i < 34; i++)
    (void)swat3_ui_key_nav(&ui, sim, NULL, 42);
  CHECK(swat3_ui_text_input(&ui, "Vet") == 1);
  CHECK(strcmp(ui.edit_nick, "Vet") == 0);
  ui.edit_field = 0;
  for (int i = 0; i < 24; i++)
    (void)swat3_ui_key_nav(&ui, sim, NULL, 42);
  CHECK(ui.edit_last[0] == '\0');
  bx = (ui.btns[7].x + ui.btns[7].w * 0.5f) / (float)cv.w;
  by = (ui.btns[7].y + ui.btns[7].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_EDIT_OFFICER);
  CHECK(strcmp(ui.edit_nick, "Vet") == 0 && ui.edit_years == 55);
  CHECK(strcmp(sim->roster.officers[edit_oid].last, orig_last) == 0);
  /* Provide valid last name -> Accept succeeds and preserves years == 55 */
  CHECK(swat3_ui_text_input(&ui, "Reyes") == 1);
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_ROSTER);
  CHECK(strcmp(sim->roster.officers[edit_oid].last, "Reyes") == 0);
  CHECK(strcmp(sim->roster.officers[edit_oid].nick, "Vet") == 0);
  CHECK(sim->roster.officers[edit_oid].years == 55);
  sim->roster.base_officers[edit_oid].years = saved_orig_years;
  CHECK(swat3_roster_edit_reset(&sim->roster, edit_oid) == 0);

  /* Return to ARMORY + exercise IN_GAME HUD render cleanly */
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  bx = (ui.btns[10].x + ui.btns[10].w * 0.5f) / (float)cv.w;
  by = (ui.btns[10].y + ui.btns[10].h * 0.5f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.screen == SWAT3_UI_ARMORY);

  ui.screen = SWAT3_UI_IN_GAME;
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);

  /* Compact 320x240 bounds check + live inspection panel delta + narrow column non-spill */
  struct swat3_canvas cv_small;
  CHECK(swat3_canvas_init(&cv_small, 320, 240) == 0);
  static const enum swat3_ui_screen compact_screens[3] = {
    SWAT3_UI_ROSTER, SWAT3_UI_EDIT_OFFICER, SWAT3_UI_CONFIRM_DEL_OFFICER
  };
  for (size_t sc_i = 0; sc_i < 3; sc_i++) {
    ui.screen = compact_screens[sc_i];
    swat3_ui_render(&ui, sim, NULL, &cv_small, &tc);
    CHECK(ui.nbtns > 0);
    for (int bi = 0; bi < ui.nbtns; bi++) {
      const struct swat3_ui_btn *b = &ui.btns[bi];
      CHECK(b->x >= 0 && b->y >= 0 && b->x + b->w <= 320 && b->y + b->h <= 240);
    }
  }
  ui.screen = SWAT3_UI_ROSTER;
  ui.roster_slot = 0;
  swat3_ui_render(&ui, sim, NULL, &cv_small, &tc);
  uint64_t rhs_hash0 = 0x811c9dc5u;
  for (unsigned y = 20; y < 220; y++) {
    for (unsigned x = 172; x < 310; x++)
      rhs_hash0 = (rhs_hash0 ^ cv_small.fb[y * 320u + x]) * 16777619u;
  }
  bx = (ui.btns[7].x + ui.btns[7].w * 0.5f) / (float)cv_small.w;
  by = (ui.btns[7].y + ui.btns[7].h * 0.5f) / (float)cv_small.h;
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, bx, by) == 1);
  CHECK(ui.roster_slot == 1);
  swat3_ui_render(&ui, sim, NULL, &cv_small, &tc);
  uint64_t rhs_hash1 = 0x811c9dc5u;
  for (unsigned y = 20; y < 220; y++) {
    for (unsigned x = 172; x < 310; x++)
      rhs_hash1 = (rhs_hash1 ^ cv_small.fb[y * 320u + x]) * 16777619u;
  }
  CHECK(rhs_hash0 != rhs_hash1);

  /* Long officer + camo names must NEVER spill past button border or right panel boundary */
  {
    ui.screen = SWAT3_UI_ROSTER;
    ui.roster_slot = 1;
    uint8_t long_oid = sim->squad_slots[1];
    char saved_camo[sizeof sim->roster.camos[0].name];
    int cam_i = (int)sim->active_camo;
    CHECK(cam_i >= 0 && (uint32_t)cam_i < sim->roster.ncamos);
    snprintf(saved_camo, sizeof saved_camo, "%s", sim->roster.camos[cam_i].name);

    static const unsigned dims[2][2] = { { 320, 240 }, { 520, 400 } };
    for (int d = 0; d < 2; d++) {
      unsigned cw = dims[d][0], ch = dims[d][1];
      struct swat3_canvas cb_short, cb_long;
      CHECK(swat3_canvas_init(&cb_short, cw, ch) == 0 &&
            swat3_canvas_init(&cb_long, cw, ch) == 0);
      swat3_canvas_clear(&cb_short, 0x020408ffu);
      swat3_canvas_clear(&cb_long, 0x020408ffu);

      CHECK(swat3_roster_edit_apply(&sim->roster, long_oid,
                                    "A", "B", "C", 5, "W") == 0);
      snprintf(sim->roster.camos[cam_i].name, sizeof sim->roster.camos[cam_i].name, "N");
      swat3_ui_render(&ui, sim, NULL, &cb_short, &tc);

      CHECK(swat3_roster_edit_apply(&sim->roster, long_oid,
                                    "Maximilian-Alexander",
                                    "Montgomery-Wetherby",
                                    "UNSTOPPABLE-TACTICAL-SPEARHEAD!!",
                                    18, "W") == 0);
      snprintf(sim->roster.camos[cam_i].name, sizeof sim->roster.camos[cam_i].name,
               "Metropolitan Extended Urban Tactical Camouflage");
      swat3_ui_render(&ui, sim, NULL, &cb_long, &tc);

      int compact_m = (cw < 520u);
      int mpad = (ch >= 400u) ? 20 : 6;
      int min_x = mpad + (cw >= 480u ? 12 : 4);
      int mlw = compact_m ? (((int)cw - min_x - mpad - 4) * 52 / 100)
                          : (((int)cw - mpad * 2) * 48 / 100);
      if (!compact_m && mlw < 180) mlw = 180;
      int gut_x0 = min_x + mlw;
      int mrx = min_x + (compact_m ? 6 : 12) + mlw;
      int mrw = (int)cw - mpad - mrx - (compact_m ? 4 : 10);
      int right_x0 = mrx + mrw;
      int mry0 = mpad + (ch >= 400u ? 26 : 14);
      for (int y = mry0; y < (int)ch - mpad - 1; y++) {
        for (int x = gut_x0; x < mrx; x++)
          CHECK(cb_long.fb[(unsigned)y * cw + (unsigned)x] ==
                cb_short.fb[(unsigned)y * cw + (unsigned)x]);
        for (int x = right_x0; x < (int)cw - mpad - 1; x++)
          CHECK(cb_long.fb[(unsigned)y * cw + (unsigned)x] ==
                cb_short.fb[(unsigned)y * cw + (unsigned)x]);
      }
      swat3_canvas_free(&cb_short);
      swat3_canvas_free(&cb_long);
    }
    snprintf(sim->roster.camos[cam_i].name, sizeof sim->roster.camos[cam_i].name,
             "%s", saved_camo);
    CHECK(swat3_roster_edit_reset(&sim->roster, long_oid) == 0);
  }

  /* 320x240 and 200x180 EDIT_OFFICER must keep end of full-length names & nicknames visible */
  {
    static const unsigned edims[2][2] = { { 320, 240 }, { 200, 180 } };
    for (int d = 0; d < 2; d++) {
      unsigned ew = edims[d][0], eh = edims[d][1];
      struct swat3_canvas ca, cb;
      CHECK(swat3_canvas_init(&ca, ew, eh) == 0 && swat3_canvas_init(&cb, ew, eh) == 0);
      struct swat3_ui eui;
      swat3_ui_init(&eui);
      eui.screen = SWAT3_UI_EDIT_OFFICER;
      eui.edit_officer_id = 1;
      eui.edit_years = 10;
      eui.edit_race_idx = 0;

      eui.edit_field = 0;
      snprintf(eui.edit_first, sizeof eui.edit_first, "First");
      snprintf(eui.edit_nick, sizeof eui.edit_nick, "Nick");
      snprintf(eui.edit_last, sizeof eui.edit_last, "AAAAAAAAAAAAAAAAAAAX");
      swat3_canvas_clear(&ca, 0x050505ffu);
      swat3_ui_render(&eui, sim, NULL, &ca, &tc);
      snprintf(eui.edit_last, sizeof eui.edit_last, "AAAAAAAAAAAAAAAAAAAZ");
      swat3_canvas_clear(&cb, 0x050505ffu);
      swat3_ui_render(&eui, sim, NULL, &cb, &tc);
      CHECK(memcmp(ca.fb, cb.fb, (size_t)ew * eh * sizeof(uint32_t)) != 0);

      eui.edit_field = 2;
      snprintf(eui.edit_last, sizeof eui.edit_last, "Last");
      snprintf(eui.edit_nick, sizeof eui.edit_nick, "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBX");
      swat3_canvas_clear(&ca, 0x050505ffu);
      swat3_ui_render(&eui, sim, NULL, &ca, &tc);
      snprintf(eui.edit_nick, sizeof eui.edit_nick, "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBZ");
      swat3_canvas_clear(&cb, 0x050505ffu);
      swat3_ui_render(&eui, sim, NULL, &cb, &tc);
      CHECK(memcmp(ca.fb, cb.fb, (size_t)ew * eh * sizeof(uint32_t)) != 0);

      swat3_canvas_free(&ca);
      swat3_canvas_free(&cb);
    }
  }
  swat3_canvas_free(&cv_small);

  /* The stock Armory layout exposes both outer roster slots. */
  static const uint8_t gear_bg[54 + 4 * 12] = {
    'B', 'M', sizeof gear_bg, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0,
    40, 0, 0, 0, 4, 0, 0, 0, 4, 0, 0, 0, 1, 0, 24, 0
  };
  struct swat3_vfs *gear_vfs = swat3_vfs_create();
  CHECK(gear_vfs && mount_zip_bytes(gear_vfs, "gear.res",
      "SWATDATA/Shellart/Metro/Gear/Gear_background.bmp", gear_bg, sizeof gear_bg) == 0);
  struct swat3_canvas gear_cv;
  CHECK(swat3_canvas_init(&gear_cv, 800, 600) == 0);
  struct swat3_tex_cache gear_tc;
  swat3_tex_cache_init(&gear_tc, gear_vfs);
  ui.screen = SWAT3_UI_ARMORY;
  swat3_ui_render(&ui, sim, NULL, &gear_cv, &gear_tc);
  CHECK(ui.armory_has_bg == 1u);
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, (80.f + 25.f) / 800.f,
                             (34.f + 32.f) / 600.f) == 1);
  CHECK(ui.screen == SWAT3_UI_ROSTER && ui.roster_slot == 0);
  CHECK(swat3_ui_key_nav(&ui, sim, NULL, 41) == 0);
  CHECK(ui.screen == SWAT3_UI_ARMORY);
  swat3_ui_render(&ui, sim, NULL, &gear_cv, &gear_tc);
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, (596.f + 25.f) / 800.f,
                             (34.f + 32.f) / 600.f) == 1);
  CHECK(ui.screen == SWAT3_UI_ROSTER && ui.roster_slot == 4);
  swat3_tex_cache_free(&gear_tc);
  swat3_canvas_free(&gear_cv);
  swat3_vfs_destroy(gear_vfs);

  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&cv);
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

/* 3. AI marksmanship cooldown scaling (m=2 vs m=10) */
static int run_ai_marksmanship_case(uint8_t marks, int *out_cd)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);

  int oi = -1, si = -1;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER && oi < 0)
      oi = (int)i;
    else if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_SUSPECT && si < 0)
      si = (int)i;
  }
  CHECK(oi >= 0 && si >= 0);

  /* Isolate one officer facing one armed suspect in open view */
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if ((int)i != oi && (int)i != si)
      sim->npcs[i].active = 0;
  }
  sim->ndoors = 0;
  sim->active_cmd = SWAT3_CMD_COVER_HOLD;
  sim->player.pos = (struct swat3_vec3){ -400.f, 0.f, -400.f };
  sim->npcs[oi].pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->npcs[oi].yaw_rad = 0.f;
  sim->npcs[oi].fire_cooldown = 0;
  sim->npcs[oi].stun_sec = 0.f;
  sim->npcs[oi].inj.gas_ticks = 0;
  sim->npcs[oi].inj.arm_injury = 0;
  uint8_t oid = sim->npcs[oi].officer_id;
  CHECK(oid >= 1 && oid < SWAT3_ROSTER_COUNT);
  sim->roster.officers[oid].marksmanship = marks;

  sim->npcs[si].pos = (struct swat3_vec3){ 120.f, 0.f, 0.f };
  sim->npcs[si].state = SWAT3_NPC_ENGAGING;
  sim->npcs[si].armed = 1;
  sim->npcs[si].fire_cooldown = 500;
  sim->npcs[si].stun_sec = 0.f;

  struct swat3_input_state in = { 0 };
  swat3_sim_step(sim, &in);
  *out_cd = sim->npcs[oi].fire_cooldown;
  CHECK(*out_cd > 0);

  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

/* 4. Snapshot export/import roundtrip & invalid roster/camo sanitization */
static int test_snapshot_roundtrip_and_sanitize(void)
{
  struct swat3_sim *hsim = calloc(1, sizeof *hsim);
  struct swat3_sim *csim = calloc(1, sizeof *csim);
  CHECK(hsim && csim);
  CHECK(swat3_sim_init(hsim, NULL) == 0);
  CHECK(swat3_sim_init(csim, NULL) == 0);
  hsim->squad_id = 4;
  swat3_roster_select_squad(&hsim->roster, 4, hsim->squad_slots);
  hsim->active_camo = 2;
  uint64_t digest_before_edit = hash_sim(hsim);
  CHECK(swat3_roster_edit_apply(&hsim->roster, hsim->squad_slots[1],
                                "CustomFirst", "CustomLast", "NICKY", 17, "H") == 0);
  uint8_t s2_oid = hsim->squad_slots[2];
  hsim->roster.base_officers[s2_oid].years = 55; /* catalog >40 yrs */
  hsim->roster.officers[s2_oid].years = 55;
  csim->roster.base_officers[s2_oid].years = 55;
  CHECK(hash_sim(hsim) != digest_before_edit);
  CHECK(swat3_sim_load_mission(hsim, "synthetic") == 0);

  uint8_t unselected_oid = 0;
  for (uint8_t cand = 1; cand < SWAT3_ROSTER_COUNT && !unselected_oid; cand++) {
    int used = 0;
    for (int s = 0; s < 5; s++) {
      if (hsim->squad_slots[s] == cand) { used = 1; break; }
    }
    if (!used) unselected_oid = cand;
  }
  CHECK(unselected_oid >= 1);
  CHECK(swat3_roster_edit_apply(&hsim->roster, unselected_oid,
                                "CycledFirst", "CycledLast", "CYCLED", 14, "A") == 0);
  CHECK(swat3_roster_edit_apply(&csim->roster, unselected_oid,
                                "StaleFirst", "StaleLast", "STALE", 12, "B") == 0);

  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(snap != NULL);
  swat3_sim_export_snapshot(hsim, snap);
  CHECK(snap->squad_id == 4 && snap->active_camo == 2);
  for (int i = 0; i < 5; i++)
    CHECK(snap->squad_slots[i] == hsim->squad_slots[i]);

  CHECK(swat3_sim_import_snapshot(csim, snap) == 0);
  CHECK(csim->squad_id == 4 && csim->active_camo == 2);
  for (int i = 0; i < 5; i++)
    CHECK(csim->squad_slots[i] == hsim->squad_slots[i]);
  uint8_t slot1_oid = csim->squad_slots[1];
  CHECK(strcmp(csim->roster.officers[slot1_oid].first, "CustomFirst") == 0);
  CHECK(strcmp(csim->roster.officers[slot1_oid].last, "CustomLast") == 0);
  CHECK(strcmp(csim->roster.officers[slot1_oid].nick, "NICKY") == 0);
  CHECK(csim->roster.officers[slot1_oid].years == 17);
  CHECK(strcmp(csim->roster.officers[slot1_oid].race, "H") == 0);
  CHECK(csim->roster.officers[csim->squad_slots[2]].years == 55);
  /* Edits to cycled-out / unselected officers also replicate faithfully */
  CHECK(strcmp(csim->roster.officers[unselected_oid].first, "CycledFirst") == 0);
  CHECK(strcmp(csim->roster.officers[unselected_oid].last, "CycledLast") == 0);
  CHECK(strcmp(csim->roster.officers[unselected_oid].nick, "CYCLED") == 0);
  CHECK(hash_sim(hsim) == hash_sim(csim));

  /* Reject duplicate, Lead-colliding, and out-of-squad NPC officer IDs; reset bad slot profiles */
  swat3_sim_export_snapshot(hsim, snap);
  snap->npcs[0].active = 1;
  snap->npcs[0].role = SWAT3_ROLE_OFFICER;
  snap->npcs[0].officer_id = snap->squad_slots[1];
  snap->npcs[1].active = 1;
  snap->npcs[1].role = SWAT3_ROLE_OFFICER;
  snap->npcs[1].officer_id = snap->squad_slots[1]; /* duplicate of npcs[0] */
  CHECK(swat3_sim_import_snapshot(csim, snap) == 0);
  CHECK(csim->npcs[0].officer_id == csim->squad_slots[1]);
  CHECK(csim->npcs[1].officer_id == 0);

  snap->npcs[0].officer_id = snap->squad_slots[0]; /* overlaps Lead */
  snap->npcs[1].officer_id = unselected_oid;       /* outside selected squad */
  snprintf(snap->officer_profiles[snap->squad_slots[1]].race,
           sizeof snap->officer_profiles[snap->squad_slots[1]].race, "ZZ");
  CHECK(swat3_sim_import_snapshot(csim, snap) == 0);
  CHECK(csim->npcs[0].officer_id == 0 && csim->npcs[1].officer_id == 0);
  CHECK(strcmp(csim->roster.officers[csim->squad_slots[1]].last,
               csim->roster.base_officers[csim->squad_slots[1]].last) == 0);

  /* Corrupt snap roster/camo/skin_idx fields -> import_snapshot must sanitize cleanly */
  snap->squad_id = 99;
  snap->squad_slots[0] = 200;
  snap->squad_slots[1] = 200;
  snap->squad_slots[2] = 0;
  snprintf(snap->officer_profiles[1].race,
           sizeof snap->officer_profiles[1].race, "XX");
  snprintf(snap->officer_profiles[1].last,
           sizeof snap->officer_profiles[1].last,
           "PoisonedLast");
  snprintf(snap->officer_profiles[7].race,
           sizeof snap->officer_profiles[7].race, "XX");
  snprintf(snap->officer_profiles[7].last,
           sizeof snap->officer_profiles[7].last,
           "PoisonedLast");
  snap->active_camo = 250;
  snap->npcs[2].skin_idx = 30000;
  CHECK(swat3_sim_import_snapshot(csim, snap) == 0);
  CHECK(csim->squad_id >= 1 && csim->squad_id <= 6);
  CHECK(csim->active_camo == 0);
  CHECK(csim->roster.camos[csim->active_camo].goodguy != 0);
  CHECK(strcmp(csim->roster.officers[1].last, "PoisonedLast") != 0);
  CHECK(strcmp(csim->roster.officers[csim->squad_slots[0]].last, "PoisonedLast") != 0);
  CHECK(csim->npcs[2].skin_idx == -1 && swat3_sim_npc_mesh(csim, &csim->npcs[2]) == NULL);
  for (int a = 0; a < 5; a++) {
    CHECK(csim->squad_slots[a] >= 1 && csim->squad_slots[a] < SWAT3_ROSTER_COUNT);
    for (int b = a + 1; b < 5; b++)
      CHECK(csim->squad_slots[a] != csim->squad_slots[b]);
  }

  free(snap);
  swat3_sim_shutdown(hsim);
  swat3_sim_shutdown(csim);
  free(hsim);
  free(csim);
  return 0;
}

/* 5. Real GOG GOTY + 3 official mods verification (--owner) */
static int test_owner_gamedata(const char *gd)
{
  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v && swat3_vfs_mount_gamedata(v, gd) == 0);

  struct swat3_roster_catalog cat;
  CHECK(swat3_roster_load(&cat, v) == 0);
  printf("owner roster: chars=%u skins=%u camos=%u overrides=%u\n",
         cat.nchars, cat.nskins, cat.ncamos, cat.noverrides);

  CHECK(cat.nchars == 360);
  CHECK(cat.nskins == 271);
  CHECK(cat.ncamos == 12);
  CHECK(cat.noverrides == 154);

  /* Officer 7 multi-line bio + "(L7)", Officer 41 "(A41)" + trailing comma */
  for (int id = 1; id < SWAT3_ROSTER_COUNT; id++) {
    CHECK(cat.officers[id].first[0] != '\0');
    CHECK(cat.officers[id].last[0] != '\0');
    CHECK(strchr(cat.officers[id].last, '(') == NULL);
    CHECK(cat.officers[id].squad >= 1 && cat.officers[id].squad <= 6);
  }
  CHECK(strcmp(cat.officers[7].callsign, "L7") == 0);
  CHECK(strlen(cat.officers[7].bio) > 80);
  CHECK(strcmp(cat.officers[41].callsign, "A41") == 0);
  CHECK(cat.officers[41].medals[0] == 0 && cat.officers[41].medals[1] == 1 &&
        cat.officers[41].medals[2] == 0 && cat.officers[41].medals[3] == 0);

  for (int sq = 1; sq <= 6; sq++) {
    uint8_t slots[5];
    swat3_roster_select_squad(&cat, sq, slots);
    for (int a = 0; a < 5; a++) {
      CHECK(slots[a] >= 1 && slots[a] < SWAT3_ROSTER_COUNT);
      for (int b = a + 1; b < 5; b++)
        CHECK(slots[a] != slots[b]);
    }
  }

  /* Two-stage real VFS texture checks */
  int lgt_skin = swat3_roster_find_skin(&cat, "swt_lgt");
  int navy = swat3_roster_find_camo(&cat, "navy");
  int wood = swat3_roster_find_camo(&cat, "wood");
  CHECK(lgt_skin >= 0 && navy >= 0 && wood >= 0);

  char rbuf[64];
  CHECK(swat3_roster_resolve_tex(&cat, v, lgt_skin, navy, "W", 1,
                                 "SWT_CAMO_LEGS.bmp", rbuf, sizeof rbuf)[0]);
  CHECK(strcmp(rbuf, "SWT_CAMO_LEGS.bmp") != 0 &&
        swat3_vfs_has_basename(v, rbuf));

  CHECK(swat3_roster_resolve_tex(&cat, v, lgt_skin, wood, "W", 1,
                                 "SWT_CAMO_LGT_VEST.bmp", rbuf, sizeof rbuf)[0]);
  CHECK(swat3_vfs_has_basename(v, rbuf));

  CHECK(swat3_roster_resolve_tex(&cat, v, lgt_skin, wood, "W", 2,
                                 "SWT_CAMO_PARTS.bmp", rbuf, sizeof rbuf)[0]);
  CHECK(swat3_vfs_has_basename(v, rbuf));

  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_skin, navy, "H", 3,
                                        "SWT_WHTBLU_FACE.bmp", rbuf, sizeof rbuf),
               "SWT_HISP_FACE.bmp") == 0);
  CHECK(strcmp(swat3_roster_resolve_tex(&cat, v, lgt_skin, navy, "W", 3,
                                        "SWT_ELEM_VISOR.bmp", rbuf, sizeof rbuf),
               "SWT_BLUE_VISOR.bmp") == 0);

  /* Mission overlays keep signature invariant across AbandonedGOTY / CivilUnrest */
  uint64_t sig0 = cat.signature;
  static const char *const ov_maps[] = { "AbandonedGOTY", "CivilUnrest" };
  for (size_t i = 0; i < sizeof ov_maps / sizeof ov_maps[0]; i++) {
    CHECK(swat3_roster_load_mission(&cat, v, ov_maps[i]) == 0);
    CHECK(cat.signature == sig0);
  }
  swat3_roster_rewind_mission(&cat);
  CHECK(cat.nchars == 360 && cat.nskins == 271 && cat.signature == sig0);
  swat3_roster_free(&cat);

  /* 3-mod stack adds extra camos/chars/skins cleanly */
  static const char *const mod_zips[] = {
    "mods/commander pack.zip", "mods/m79.zip", "mods/tier_one_pack.zip"
  };
  for (size_t i = 0; i < sizeof mod_zips / sizeof mod_zips[0]; i++) {
    uint8_t *zip = NULL;
    size_t zlen = 0;
    CHECK(swat3_vfs_slurp(v, mod_zips[i], &zip, &zlen) == 0);
    int rc = swat3_vfs_mount_zip_mem(v, zip, zlen, mod_zips[i]);
    free(zip);
    CHECK(rc == 0);
  }
  CHECK(swat3_roster_load(&cat, v) == 0);
  printf("owner 3-mod roster: chars=%u skins=%u camos=%u overrides=%u\n",
         cat.nchars, cat.nskins, cat.ncamos, cat.noverrides);
  CHECK(cat.nchars >= 360 && cat.nskins >= 271 && cat.noverrides >= 154);
  CHECK(cat.ncamos > 12 && swat3_roster_find_camo(&cat, "blk") >= 0);
  swat3_roster_free(&cat);

  /* Full sim + UI Roster render on MissionA */
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, v) == 0);
  CHECK(swat3_sim_load_mission(sim, "MissionA") == 0);
  struct swat3_canvas cv;
  CHECK(swat3_canvas_init(&cv, 800, 600) == 0);
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, v);
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_ROSTER;
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  CHECK(ui.nbtns == 11);
  float cbx = (ui.btns[6].x + ui.btns[6].w * 0.5f) / (float)cv.w;
  float cby = (ui.btns[6].y + ui.btns[6].h * 0.5f) / (float)cv.h;
  for (int step = 0; step < 16; step++) {
    CHECK(swat3_ui_pointer_tap(&ui, sim, NULL, cbx, cby) == 1);
    CHECK(sim->active_camo < sim->roster.ncamos &&
          sim->roster.camos[sim->active_camo].goodguy != 0);
  }

  CHECK(swat3_sim_load_mission(sim, "AbandonedGOTY") == 0);
  CHECK(sim->nskin_gsms > 0 && sim->roster.mission_signature != 0);

  /* Fill GSM cache with unused entries -> eviction loads active officer mesh */
  for (uint32_t i = 0; i < sim->nskin_gsms; i++)
    swat3_fmt_free_gsm(&sim->skin_gsms[i].gsm);
  free(sim->skin_gsms);
  sim->skin_gsms = calloc(SWAT3_MAX_SKIN_GSMS, sizeof *sim->skin_gsms);
  CHECK(sim->skin_gsms != NULL);
  sim->cap_skin_gsms = SWAT3_MAX_SKIN_GSMS;
  sim->nskin_gsms = SWAT3_MAX_SKIN_GSMS;
  sim->skin_gsm_cursor = 0;
  for (uint32_t i = 0; i < SWAT3_MAX_SKIN_GSMS; i++)
    snprintf(sim->skin_gsms[i].name, sizeof sim->skin_gsms[i].name, "unused_%u.gsm", i);
  sim->squad_id = 1;
  swat3_roster_select_squad(&sim->roster, 1, sim->squad_slots);
  swat3_sim_sync_roster_selection(sim);
  CHECK(sim->nskin_gsms == SWAT3_MAX_SKIN_GSMS && sim->skin_gsm_cursor > 0);
  CHECK(swat3_sim_player_mesh(sim) != NULL &&
        swat3_sim_player_mesh(sim) != &sim->gsm_officer);

  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&cv);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  return 0;
}

static size_t put_scn_prop(uint8_t *dst, const char *k, const char *v)
{
  uint16_t ks = (uint16_t)(strlen(k) + 1u);
  uint16_t vs = (uint16_t)(strlen(v) + 1u);
  put_le16(dst, ks);
  put_le16(dst + 2, vs);
  memcpy(dst + 4, k, ks);
  memcpy(dst + 4 + ks, v, vs);
  return 4u + ks + vs;
}

static size_t build_minimal_gsm(uint8_t out[106])
{
  static const uint8_t gsm_guid[16] = {
    0x72,0xf6,0x63,0x1e,0x5e,0x47,0xd2,0x11,
    0x87,0x99,0x00,0x20,0xaf,0xe6,0x36,0xee
  };
  memset(out, 0, 106);
  memcpy(out, gsm_guid, 16);
  put_le16(out + 16, 0x0405u);
  put_le16(out + 18, 1u);
  put_le16(out + 24, 1u);          /* nbones = 1 */
  put_le16(out + 30, 0xffffu);     /* bone 0 parent = -1 */
  put_le32(out + 56, 0x3f800000u); /* quat[3] = 1.0f */
  put_le16(out + 60, 1u);          /* 1 rigid range */
  put_le32(out + 66, 1u);          /* vcnt = 1 */
  put_le16(out + 70, 0xeeeeu);     /* terminator */
  put_le16(out + 78, 1u);          /* nr = 1 */
  return 106u;
}

static size_t build_minimal_char_scn(uint8_t *out, size_t cap, const char *char_id)
{
  if (cap < 512u)
    return 0;
  memset(out, 0, cap);
  size_t at = 0xc0;
  memcpy(out, "NCSM", 4);
  put_le32(out + 4, 0x10du);
  put_le32(out + 0x0c, 2u); /* worldspawn + char_start */
  put_le32(out + 0x14, 0x98u);
  put_le32(out + 0x18, 40u);
  put_le32(out + 0x1c, (uint32_t)at);
  put_le32(out + 0x20, 40u);
  put_le32(out + at + 0x24, 40u);
  at += 40u;
  put_le32(out + 0x28, (uint32_t)at);

  /* Entity 0: worldspawn */
  put_le32(out + at, 1u);
  put_le32(out + at + 4, 0u);
  at += 8u;
  at += put_scn_prop(out + at, "classname", "worldspawn");

  /* Entity 1: char_start */
  put_le32(out + at, 3u);
  put_le32(out + at + 4, UINT32_MAX);
  at += 8u;
  at += put_scn_prop(out + at, "classname", "char_start");
  at += put_scn_prop(out + at, "Origin", "100 0 0");
  at += put_scn_prop(out + at, "Character", char_id);

  put_le32(out + 0x40, (uint32_t)at);
  return at;
}

/* 6. Review regressions: mod-over-synthetic ordering, out-of-range officer ID,
 *    mission overlay rollback, .gsm extension dedup, and Blue/Red visor slots. */
static int test_review_regressions(void)
{
  char root[256], d_sd[280], d_dat[300], d_glob[320], d_tex[320];
  snprintf(root, sizeof root, "%s/swat3-rr-XXXXXX", get_tmp_root());
  CHECK(mkdtemp(root) != NULL);
  snprintf(d_sd, sizeof d_sd, "%s/swatdata", root);
  snprintf(d_dat, sizeof d_dat, "%s/data", d_sd);
  snprintf(d_glob, sizeof d_glob, "%s/global", d_dat);
  snprintf(d_tex, sizeof d_tex, "%s/textures", d_sd);
  CHECK(mkdir(d_sd, 0700) == 0 && mkdir(d_dat, 0700) == 0 &&
        mkdir(d_glob, 0700) == 0 && mkdir(d_tex, 0700) == 0);

  /* Out-of-range ID 999 must not clamp to 66; no base chars/skins/camos exist */
  char p_off[380], p_mc[380], p_ms[380], p_mcam[380], p_mstr[380];
  char p_vred[380], p_vblue[380], p_velem[380], p_hface[380];
  snprintf(p_off, sizeof p_off, "%s/officers.dat", d_glob);
  snprintf(p_mc, sizeof p_mc, "%s/modcharacters.dat", d_glob);
  snprintf(p_ms, sizeof p_ms, "%s/modskins.dat", d_glob);
  snprintf(p_mcam, sizeof p_mcam, "%s/modcamo.dat", d_glob);
  snprintf(p_mstr, sizeof p_mstr, "%s/modstrings.dat", root);
  snprintf(p_vred, sizeof p_vred, "%s/SWT_RED_VISOR.bmp", d_tex);
  snprintf(p_vblue, sizeof p_vblue, "%s/SWT_BLUE_VISOR.bmp", d_tex);
  snprintf(p_velem, sizeof p_velem, "%s/SWT_ELEM_VISOR.bmp", d_tex);
  snprintf(p_hface, sizeof p_hface, "%s/SWT_HISP_FACE.bmp", d_tex);

  const char *off_oob =
      "Officers\n{\n"
      " 65 A 6 4294967295 W o65_f.bmp (4294967297,2,0,0)\n"
      " 66 A 6 666666 W o66_f.bmp (0,0,0,0)\n"
      " 999 E 1 999999 H bad_f.bmp (4,4,4,4)\n"
      "}\nStrings\n{\n"
      " Officer66_LastName\tRealLast66\n"
      "}\n";
  const char *mc_only =
      "Characters\n{\n"
      " officer1 1 9 8 15 0 swt_elem swt_hvy ModOnlyLead\n"
      " officer7 1 9 8 15 0 custom_lead_skin swt ModSquad1Lead\n"
      " officer19 1 9 8 5 0 custom_red_skin swt_hvy ModRed1\n"
      " test_gsm 5 6 5 3 1 enemy_mod tac Extension Test\n"
      "}\n";
  const char *ms_only =
      "Skins\n{\n"
      " swt_lgt custom_lgt.gsm custom_low.gsm boot 1 0 0 0 0 0 0 0 0 0 0\n"
      " custom_lead_skin custom_lead.gsm custom_lead_low.gsm boot 1 0 0 0 0 0 0 0 0 0 0\n"
      " custom_red_skin custom_red.gsm custom_red_low.gsm boot 1 0 0 0 0 0 0 0 0 0 0\n"
      " enemy_mod enemy_mesh.gsm enemy_low.gsm shoe 0 0 0 0 0 0 0 0 0 0 0\n"
      "}\n";
  const char *mcam_only =
      "Camos\n{\n"
      " opfor_urb 0 custom_urb.bmp $urbcamo\n"
      " navy 1 custom_navy.bmp $navycamo\n"
      " wood 1 custom_wood.bmp $woodcamo\n"
      "}\n";
  const char *mstr_only =
      "Strings\n{\n"
      " navycamo\tMod Navy Fallback Check\n"
      " woodcamo\tMod Wood Check\n"
      " urbcamo\tOpfor Urban Only\n"
      "}\n";

  CHECK(write_text_file(p_off, off_oob) == 0);
  CHECK(write_text_file(p_mc, mc_only) == 0);
  CHECK(write_text_file(p_ms, ms_only) == 0);
  CHECK(write_text_file(p_mcam, mcam_only) == 0);
  CHECK(write_text_file(p_mstr, mstr_only) == 0);
  CHECK(write_solid_bmp24(p_vred, 220, 20, 20) == 0);
  CHECK(write_solid_bmp24(p_vblue, 20, 40, 220) == 0);
  CHECK(write_solid_bmp24(p_velem, 220, 220, 20) == 0);
  CHECK(write_solid_bmp24(p_hface, 175, 135, 100) == 0);

  uint8_t gsm_min[106];
  CHECK(build_minimal_gsm(gsm_min) == 106u);
  uint8_t scn_buf[1024];
  size_t scn_len = build_minimal_char_scn(scn_buf, sizeof scn_buf, "test_gsm");
  CHECK(scn_len > 0);

  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v && swat3_vfs_mount_dir(v, root) == 0 && swat3_vfs_mount_dir(v, d_tex) == 0);
  CHECK(mount_zip_bytes(v, "meshes.res", "custom_lead.gsm", gsm_min, sizeof gsm_min) == 0);
  CHECK(mount_zip_entry(v, "core.res", "SWATDATA/Data/Global/Maps.dat",
                        "MapLoadData\n{\n"
                        " testgsm 0 0 LoadingSlide\n"
                        " badskin 0 0 LoadingSlide\n"
                        " leadskin 0 0 LoadingSlide\n"
                        "}\n") == 0);
  CHECK(mount_zip_entry(v, "core.res", "Scenarios/testgsm.sse",
                        "Mission_Info\n{\nMapName testgsm\nShortName \"GSM\"\n}\n") == 0);
  CHECK(mount_zip_entry(v, "core.res", "Scenarios/badskin.sse",
                        "Mission_Info\n{\nMapName badskin\nShortName \"BadSkin\"\n}\n") == 0);
  CHECK(mount_zip_entry(v, "core.res", "Scenarios/leadskin.sse",
                        "Mission_Info\n{\nMapName leadskin\nShortName \"LeadSkin\"\n}\n") == 0);
  CHECK(mount_zip_bytes(v, "missions/testgsm.zip", "testgsm.scn", scn_buf, scn_len) == 0);
  CHECK(mount_zip_bytes(v, "missions/badskin.zip", "badskin.scn", scn_buf, scn_len) == 0);
  CHECK(mount_zip_bytes(v, "missions/leadskin.zip", "leadskin.scn", scn_buf, scn_len) == 0);
  CHECK(mount_zip_entry(v, "missions/badskin.zip", "data/missioncharacters.dat",
                        "Characters\n{\n tmp_bad 1 1 1 1 1 susp tact Bad\n}\n") == 0);
  CHECK(mount_zip_entry(v, "missions/badskin.zip", "data/missionskins.dat",
                        "Skins\n{\n unclosed_skin_section\n") == 0);
  CHECK(mount_zip_entry(v, "missions/leadskin.zip", "data/missioncharacters.dat",
                        "Characters\n{\n officer9 4 10 2 18 0 swt default MissionLead\n}\n") == 0);
  CHECK(mount_zip_entry(v, "missions/leadskin.zip", "data/missionskins.dat",
                        "Skins\n{\n swt_elem mission_elem.gsm mission_elem_low.gsm boot 1 0 0 0 0 0 0 0 0 0 0\n}\n") == 0);

  /* Mod tables must override synthetic rows when base tables are absent */
  struct swat3_roster_catalog cat;
  CHECK(swat3_roster_load(&cat, v) == 0);
  CHECK(cat.officers[65].serial == UINT32_MAX);
  CHECK(cat.officers[65].medals[0] == 255u && cat.officers[65].medals[1] == 2u);
  CHECK(cat.officers[66].serial == 666666u);
  CHECK(strcmp(cat.officers[66].last, "RealLast66") == 0);
  CHECK(cat.officers[1].marksmanship == 9 && cat.officers[1].years == 15);
  int lgt_i = swat3_roster_find_skin(&cat, "swt_lgt");
  CHECK(lgt_i >= 0 && strcmp(cat.skins[lgt_i].lod0, "custom_lgt.gsm") == 0);
  int navy_i = swat3_roster_find_camo(&cat, "navy");
  CHECK(navy_i >= 0 && strcmp(cat.camos[navy_i].example_bmp, "custom_navy.bmp") == 0);
  CHECK(strcmp(cat.camos[navy_i].name, "Mod Navy Fallback Check") == 0);
  swat3_roster_free(&cat);

  /* Sim mission rollback on bad missionskins.dat + .gsm extension dedup on testgsm
   * + modded officer models + goodguy camo enforcement */
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, v) == 0);
  CHECK(sim->nmissions == 3);
  int urb_i = swat3_roster_find_camo(&sim->roster, "opfor_urb");
  CHECK(urb_i >= 0 && sim->roster.camos[urb_i].goodguy == 0);
  CHECK(sim->active_camo < sim->roster.ncamos &&
        sim->roster.camos[sim->active_camo].goodguy != 0);

  uint32_t base_chars = sim->roster.base_nchars;
  CHECK(swat3_sim_load_mission(sim, "badskin") != 0);
  CHECK(sim->loaded == 0 && sim->roster.nchars == base_chars);
  CHECK(swat3_roster_find_char(&sim->roster, "tmp_bad") < 0);

  CHECK(sim->squad_slots[0] == 7 && sim->squad_slots[1] == 19);
  CHECK(swat3_sim_load_mission(sim, "testgsm") == 0);
  CHECK(sim->loaded == 1);
  CHECK(sim->player.skin_idx >= 0 && (uint32_t)sim->player.skin_idx < sim->roster.nskins);
  CHECK(strcmp(sim->roster.skins[sim->player.skin_idx].lod0, "custom_lead.gsm") == 0);
  CHECK(sim->npcs[0].role == SWAT3_ROLE_OFFICER && sim->npcs[0].officer_id == 19);
  CHECK(sim->npcs[0].skin_idx >= 0 && (uint32_t)sim->npcs[0].skin_idx < sim->roster.nskins);
  CHECK(strcmp(sim->roster.skins[sim->npcs[0].skin_idx].lod0, "custom_red.gsm") == 0);
  int found_gsm = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].role == SWAT3_ROLE_SUSPECT && sim->npcs[i].skin_idx >= 0) {
      CHECK((uint32_t)sim->npcs[i].skin_idx < sim->roster.nskins);
      CHECK(strcmp(sim->roster.skins[sim->npcs[i].skin_idx].lod0, "enemy_mesh.gsm") == 0);
      found_gsm = 1;
    }
  }
  CHECK(found_gsm == 1);

  /* Failed load of badskin must NOT discard active testgsm; unknown maps never alias mission 0;
   * probe checks combined skin limit */
  CHECK(swat3_sim_load_mission(sim, "no_such_map") != 0);
  CHECK(swat3_sim_load_mission(sim, "99") != 0);
  CHECK(swat3_sim_load_mission(sim, "badskin") != 0);
  CHECK(sim->loaded == 1 && sim->current_mission < sim->nmissions &&
        strcmp(sim->missions[sim->current_mission].map_name, "testgsm") == 0);
  CHECK(sim->npcs[0].officer_id == 19);
  {
    struct swat3_roster_catalog full_base = sim->roster;
    full_base.base_nskins = SWAT3_MAX_SKINS;
    uint64_t dummy_sig = 0;
    CHECK(swat3_roster_probe_mission(&full_base, v, "leadskin", &dummy_sig) != 0);
  }

  /* Snapshot with unknown map_name must fail even when mission_signature == 0 matches mission 0 */
  {
    struct swat3_sim *msim = calloc(1, sizeof *msim);
    struct swat3_sim_snapshot *msnap = calloc(1, sizeof *msnap);
    CHECK(msim && msnap && swat3_sim_init(msim, v) == 0);
    swat3_sim_export_snapshot(msim, msnap);
    CHECK(msnap->map_name[0] == '\0');
    snprintf(msnap->map_name, sizeof msnap->map_name, "unknown_map_name");
    msnap->mission_signature = 0ULL;
    CHECK(swat3_sim_import_snapshot(msim, msnap) != 0);
    CHECK(msim->loaded == 0);
    snprintf(msnap->map_name, sizeof msnap->map_name, "0");
    CHECK(swat3_sim_import_snapshot(msim, msnap) != 0);
    CHECK(msim->loaded == 0);
    free(msnap);
    swat3_sim_shutdown(msim);
    free(msim);
  }

  /* Inactive NPCs must NOT pin skin_gsms entries against new active officer selection */
  {
    CHECK(swat3_sim_load_mission(sim, "testgsm") == 0);
    int em_idx_check = swat3_roster_find_skin(&sim->roster, "enemy_mod");
    CHECK(em_idx_check >= 0);
    for (uint32_t i = 0; i < sim->nskin_gsms; i++)
      swat3_fmt_free_gsm(&sim->skin_gsms[i].gsm);
    free(sim->skin_gsms);
    sim->skin_gsms = calloc(SWAT3_MAX_SKIN_GSMS, sizeof *sim->skin_gsms);
    CHECK(sim->skin_gsms != NULL);
    sim->cap_skin_gsms = SWAT3_MAX_SKIN_GSMS;
    sim->nskin_gsms = SWAT3_MAX_SKIN_GSMS;
    sim->skin_gsm_cursor = 0;
    snprintf(sim->skin_gsms[0].name, sizeof sim->skin_gsms[0].name, "enemy_mesh.gsm");
    for (uint32_t i = 1; i < SWAT3_MAX_SKIN_GSMS; i++)
      snprintf(sim->skin_gsms[i].name, sizeof sim->skin_gsms[i].name, "pinned_%u.gsm", i);

    sim->nnpcs = 6;
    for (size_t i = 0; i < sim->nnpcs; i++) {
      sim->npcs[i].active = 0;
      sim->npcs[i].role = SWAT3_ROLE_SUSPECT;
      sim->npcs[i].skin_idx = (int16_t)em_idx_check;
    }
    sim->player.skin_idx = -1;
    sim->squad_id = 1;
    swat3_roster_select_squad(&sim->roster, 1, sim->squad_slots);
    swat3_sim_sync_roster_selection(sim);
    CHECK(strcmp(sim->skin_gsms[0].name, "custom_lead.gsm") == 0);
    CHECK(swat3_sim_player_mesh(sim) == &sim->skin_gsms[0].gsm);

    /* Contrast: an ACTIVE NPC referencing slot 1 MUST keep slot 1 pinned across eviction */
    snprintf(sim->skin_gsms[1].name, sizeof sim->skin_gsms[1].name, "enemy_mesh.gsm");
    sim->npcs[0].active = 1;
    sim->skin_gsm_cursor = 1;
    sim->squad_id = 2;
    swat3_roster_select_squad(&sim->roster, 2, sim->squad_slots);
    /* Reassign slot[0] back to officer7 cleanly? Officer7 uses custom_lead.gsm which is in slot 0;
     * force miss for custom_lead.gsm while npcs[0] pins slot 1 */
    snprintf(sim->skin_gsms[0].name, sizeof sim->skin_gsms[0].name, "stale_0.gsm");
    sim->squad_id = 1;
    swat3_roster_select_squad(&sim->roster, 1, sim->squad_slots);
    swat3_sim_sync_roster_selection(sim);
    CHECK(strcmp(sim->skin_gsms[1].name, "enemy_mesh.gsm") == 0);
    CHECK(strcmp(sim->skin_gsms[2].name, "custom_lead.gsm") == 0);
  }

  /* Switch to squad 2 (generic "swt" Lead = officer9) -> mission override of
   * "swt_elem" + mission armor + mission_signature + restore_slot_profile preservation */
  sim->squad_id = 2;
  swat3_roster_select_squad(&sim->roster, 2, sim->squad_slots);
  CHECK(sim->squad_slots[0] == 9);
  CHECK(swat3_sim_load_mission(sim, "leadskin") == 0);
  CHECK(sim->player.skin_idx >= (int16_t)sim->roster.base_nskins);
  CHECK((uint32_t)sim->player.skin_idx < sim->roster.nskins);
  CHECK(strcmp(sim->roster.skins[sim->player.skin_idx].lod0, "mission_elem.gsm") == 0);
  CHECK(sim->player.inj.armor_id == (uint8_t)sim->ballistics.armor_default);
  CHECK(sim->ballistics.armor_default != sim->ballistics.armor_swt);
  CHECK(strcmp(sim->roster.officers[9].armor, "default") == 0 &&
        sim->roster.officers[9].marksmanship == 10);
  CHECK(sim->roster.mission_signature != 0ULL);

  struct swat3_sim *csim = calloc(1, sizeof *csim);
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(csim && snap && swat3_sim_init(csim, v) == 0);
  swat3_sim_export_snapshot(sim, snap);
  CHECK(snap->mission_signature == sim->roster.mission_signature);
  snap->mission_signature ^= 1ULL;
  CHECK(swat3_sim_import_snapshot(csim, snap) != 0);
  CHECK(csim->loaded == 0);
  snap->mission_signature ^= 1ULL;
  snap->active_camo = (uint8_t)urb_i;
  CHECK(swat3_sim_import_snapshot(csim, snap) == 0);
  CHECK(csim->active_camo != (uint8_t)urb_i &&
        csim->roster.camos[csim->active_camo].goodguy != 0);
  CHECK(csim->player.inj.armor_id == (uint8_t)csim->ballistics.armor_default);
  CHECK(strcmp(csim->roster.officers[9].armor, "default") == 0 &&
        csim->roster.officers[9].marksmanship == 10);

  /* Raw non-catalog SCN loaded outside Maps.dat / Scenarios SSE files replicates geometry,
   * loads companion mission characters/skins, ignores unrelated .zip mission tables,
   * and enforces mission_signature; empty-map snapshot unloads active receiver geometry. */
  {
    struct swat3_vfs *v_raw = swat3_vfs_create();
    CHECK(v_raw && mount_zip_bytes(v_raw, "raw.res", "raw_arena.scn", scn_buf, scn_len) == 0);
    CHECK(mount_zip_entry(v_raw, "raw.res", "data/missioncharacters.dat",
                          "Characters\n{\n test_gsm 4 8 6 5 1 raw_enemy_skin tac RawBoss\n}\n") == 0);
    CHECK(mount_zip_entry(v_raw, "raw.res", "data/missionskins.dat",
                          "Skins\n{\n raw_enemy_skin raw_enemy.gsm raw_enemy_low.gsm boot 0 0 0 0 0 0 0 0 0 0 0\n}\n") == 0);
    CHECK(mount_zip_entry(v_raw, "missions/other.zip", "data/missioncharacters.dat",
                          "Characters\n{\n test_gsm 1 1 1 1 1 wrong_skin tac WrongBoss\n}\n") == 0);
    struct swat3_sim *raw_host = calloc(1, sizeof *raw_host);
    struct swat3_sim *raw_cli = calloc(1, sizeof *raw_cli);
    struct swat3_sim_snapshot *raw_snap = calloc(1, sizeof *raw_snap);
    CHECK(raw_host && raw_cli && raw_snap);
    CHECK(swat3_sim_init(raw_host, v_raw) == 0 && swat3_sim_init(raw_cli, v_raw) == 0);
    CHECK(raw_host->nmissions == 0 && raw_cli->nmissions == 0);
    CHECK(swat3_sim_load_mission(raw_host, "raw_arena.scn") == 0);
    CHECK(raw_host->loaded == 1 && raw_host->roster.mission_signature != 0ULL);
    int found_raw_skin = 0;
    for (size_t i = 0; i < raw_host->nnpcs; i++) {
      if (raw_host->npcs[i].role == SWAT3_ROLE_SUSPECT && raw_host->npcs[i].skin_idx >= 0) {
        CHECK(strcmp(raw_host->roster.skins[raw_host->npcs[i].skin_idx].lod0,
                     "raw_enemy.gsm") == 0);
        found_raw_skin = 1;
      }
    }
    CHECK(found_raw_skin == 1);

    swat3_sim_export_snapshot(raw_host, raw_snap);
    CHECK(strcmp(raw_snap->map_name, "raw_arena.scn") == 0);
    CHECK(raw_snap->mission_signature == raw_host->roster.mission_signature);
    raw_snap->mission_signature ^= 1ULL;
    CHECK(swat3_sim_import_snapshot(raw_cli, raw_snap) != 0);
    CHECK(raw_cli->loaded == 0);
    raw_snap->mission_signature ^= 1ULL;
    CHECK(swat3_sim_import_snapshot(raw_cli, raw_snap) == 0);
    CHECK(raw_cli->loaded == 1 && raw_cli->scn.nentities == raw_host->scn.nentities);
    CHECK(raw_cli->roster.mission_signature == raw_host->roster.mission_signature);
    CHECK(hash_sim(raw_host) == hash_sim(raw_cli));

    /* Empty-map snapshot must reject nonzero mission_signature, and on 0ULL unload geometry */
    struct swat3_sim *raw_empty = calloc(1, sizeof *raw_empty);
    struct swat3_sim_snapshot *empty_snap = calloc(1, sizeof *empty_snap);
    CHECK(raw_empty && empty_snap && swat3_sim_init(raw_empty, v_raw) == 0);
    swat3_sim_export_snapshot(raw_empty, empty_snap);
    CHECK(empty_snap->map_name[0] == '\0' && empty_snap->mission_signature == 0ULL);
    empty_snap->mission_signature = raw_cli->roster.mission_signature;
    CHECK(swat3_sim_import_snapshot(raw_cli, empty_snap) != 0);
    CHECK(raw_cli->loaded == 1);
    empty_snap->mission_signature = 0ULL;
    empty_snap->disarmed_devices = 1ULL;
    empty_snap->ndoors = 1;
    empty_snap->doors[0].submodel_idx = 0;
    empty_snap->doors[0].thickness_in = 2.0f;
    CHECK(swat3_sim_import_snapshot(raw_cli, empty_snap) == 0);
    CHECK(raw_cli->loaded == 0 && raw_cli->scn.nentities == 0 &&
          raw_cli->loaded_map[0] == '\0' && raw_cli->disarmed_devices == 0ULL &&
          raw_cli->doors[0].submodel_idx == -1 && raw_cli->roster.mission_signature == 0ULL);

    free(empty_snap);
    swat3_sim_shutdown(raw_empty);
    free(raw_empty);
    snprintf(raw_snap->map_name, sizeof raw_snap->map_name, "missing_raw.scn");
    CHECK(swat3_sim_import_snapshot(raw_cli, raw_snap) != 0);
    free(raw_snap);
    swat3_sim_shutdown(raw_host);
    swat3_sim_shutdown(raw_cli);
    free(raw_host);
    free(raw_cli);
    swat3_vfs_destroy(v_raw);
  }

  /* Hostile-only camo catalog -> next_good_camo returns -1 and import sets SWAT3_CAMO_NONE */
  for (uint32_t ci = 0; ci < csim->roster.ncamos; ci++)
    csim->roster.camos[ci].goodguy = 0;
  CHECK(swat3_roster_next_good_camo(&csim->roster, -1) == -1);
  snap->active_camo = 0;
  CHECK(swat3_sim_import_snapshot(csim, snap) == 0);
  CHECK(csim->active_camo == SWAT3_CAMO_NONE);
  free(snap);
  swat3_sim_shutdown(csim);
  free(csim);

  /* UI Roster camo cycle skips opfor_urb (goodguy=0), and hostile-only -> SWAT3_CAMO_NONE */
  {
    struct swat3_canvas rcv;
    CHECK(swat3_canvas_init(&rcv, 640, 480) == 0);
    struct swat3_tex_cache rtc;
    swat3_tex_cache_init(&rtc, v);
    struct swat3_ui rui;
    swat3_ui_init(&rui);
    rui.screen = SWAT3_UI_ROSTER;
    swat3_ui_render(&rui, sim, NULL, &rcv, &rtc);
    float bx = (rui.btns[6].x + rui.btns[6].w * 0.5f) / (float)rcv.w;
    float by = (rui.btns[6].y + rui.btns[6].h * 0.5f) / (float)rcv.h;
    for (int step = 0; step < 6; step++) {
      CHECK(swat3_ui_pointer_tap(&rui, sim, NULL, bx, by) == 1);
      CHECK(sim->active_camo != (uint8_t)urb_i &&
            sim->roster.camos[sim->active_camo].goodguy != 0);
    }
    uint8_t saved_good[8] = { 0 };
    uint32_t nc = sim->roster.ncamos < 8u ? sim->roster.ncamos : 8u;
    for (uint32_t ci = 0; ci < nc; ci++) {
      saved_good[ci] = sim->roster.camos[ci].goodguy;
      sim->roster.camos[ci].goodguy = 0;
    }
    CHECK(swat3_ui_pointer_tap(&rui, sim, NULL, bx, by) == 1);
    CHECK(sim->active_camo == SWAT3_CAMO_NONE);
    for (uint32_t ci = 0; ci < nc; ci++)
      sim->roster.camos[ci].goodguy = saved_good[ci];
    sim->active_camo = 0;
    swat3_tex_cache_free(&rtc);
    swat3_canvas_free(&rcv);
  }

  /* Blue 1 visor color must stay BLUE even when Red 1 is dead/inactive, AND
   * per-NPC skin_gsms must match between main view and OptiWand PiP */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(strcmp(sim->roster.officers[9].armor, "swt") == 0);

  /* display_name affects base catalog signature; edit_apply/restore validation;
   * SWT_GASMASK_FACE preserved while SWT_GRN_VISOR/ethnic stems remap cleanly */
  {
    struct swat3_vfs *va = swat3_vfs_create(), *vb = swat3_vfs_create();
    CHECK(va && vb);
    CHECK(mount_zip_entry(va, "a.res", "SWATDATA/Data/Global/characters.dat",
                          "Characters\n{\n test_id 1 5 5 1 1 tac tac NameA\n}\n") == 0);
    CHECK(mount_zip_entry(vb, "b.res", "SWATDATA/Data/Global/characters.dat",
                          "Characters\n{\n test_id 1 5 5 1 1 tac tac NameB\n}\n") == 0);
    struct swat3_roster_catalog ca, cb;
    CHECK(swat3_roster_load(&ca, va) == 0 && swat3_roster_load(&cb, vb) == 0);
    CHECK(ca.signature != cb.signature);

    char bef_first[21], bef_race[4];
    snprintf(bef_first, sizeof bef_first, "%s", ca.officers[1].first);
    snprintf(bef_race, sizeof bef_race, "%s", ca.officers[1].race);
    CHECK(swat3_roster_edit_apply(&ca, 1, "NewName", NULL, NULL, 10, "ZZ") != 0);
    CHECK(strcmp(ca.officers[1].first, bef_first) == 0 &&
          strcmp(ca.officers[1].race, bef_race) == 0);
    CHECK(swat3_roster_edit_apply(&ca, 1, "   ", NULL, NULL, 10, "W") != 0);
    CHECK(strcmp(ca.officers[1].first, bef_first) == 0);

    /* Atomic failure in restore_slot_profile: failed calls never clobber valid officer */
    CHECK(swat3_roster_edit_apply(&ca, 1, "KeepMe", "KeepLast", "KEEP", 14, "W") == 0);
    struct swat3_slot_profile prof;
    memset(&prof, 0, sizeof prof);
    snprintf(prof.first, sizeof prof.first, "ValidFirst");
    snprintf(prof.last, sizeof prof.last, "ValidLast");
    memset(prof.race, 'W', sizeof prof.race); /* unterminated */
    prof.years = 15;
    CHECK(swat3_roster_restore_slot_profile(&ca, 1, &prof) != 0);
    CHECK(strcmp(ca.officers[1].first, "KeepMe") == 0);
    snprintf(prof.race, sizeof prof.race, "ZZ"); /* invalid race */
    CHECK(swat3_roster_restore_slot_profile(&ca, 1, &prof) != 0);
    CHECK(strcmp(ca.officers[1].first, "KeepMe") == 0);

    snprintf(prof.race, sizeof prof.race, "H");
    prof.years = 250; /* forged >40 when base != 250 */
    CHECK(swat3_roster_restore_slot_profile(&ca, 1, &prof) == 0);
    CHECK(ca.officers[1].years == 40u);

    /* Overlong space-padded truncation trims trailing spaces identically across apply/restore;
     * control characters are rejected by both without mutating the officer. */
    CHECK(swat3_roster_edit_apply(&ca, 1, "A                   B", "LastOk", "N", 12, "W") == 0);
    CHECK(strcmp(ca.officers[1].first, "A") == 0);
    memset(&prof, 0, sizeof prof);
    snprintf(prof.first, sizeof prof.first, "ValidA");
    snprintf(prof.last, sizeof prof.last, "ValidB");
    snprintf(prof.race, sizeof prof.race, "W");
    prof.years = 10;
    CHECK(swat3_roster_restore_slot_profile(&ca, 1, &prof) == 0);
    CHECK(swat3_roster_edit_apply(&ca, 1, "Bad\x01Name", NULL, NULL, 12, "W") != 0);
    CHECK(strcmp(ca.officers[1].first, "ValidA") == 0);
    snprintf(prof.first, sizeof prof.first, "Bad\x01Name");
    CHECK(swat3_roster_restore_slot_profile(&ca, 1, &prof) != 0);
    CHECK(strcmp(ca.officers[1].first, "ValidA") == 0);

    char tx[64];
    CHECK(strcmp(swat3_roster_resolve_tex(&sim->roster, v, 0, 0, "H", 3,
                                          "SWT_GASMASK_FACE.bmp", tx, sizeof tx),
                 "SWT_GASMASK_FACE.bmp") == 0);
    CHECK(strcmp(swat3_roster_resolve_tex(&sim->roster, v, 0, 0, "H", 3,
                                          "SWT_CAMO_FACE.bmp", tx, sizeof tx),
                 "SWT_CAMO_FACE.bmp") == 0);
    CHECK(strcmp(swat3_roster_resolve_tex(&sim->roster, v, 0, 0, "H", 3,
                                          "SWT_WHTBLU_FACE.bmp", tx, sizeof tx),
                 "SWT_HISP_FACE.bmp") == 0);
    CHECK(strcmp(swat3_roster_resolve_tex(&sim->roster, v, 0, 0, "H", 3,
                                          "SWT_GRN_VISOR.bmp", tx, sizeof tx),
                 "SWT_BLUE_VISOR.bmp") == 0);
    CHECK(strcmp(swat3_roster_resolve_tex(&sim->roster, v, 0, 0, "H", 3,
                                          "SWT_OR_VISOR.bmp", tx, sizeof tx),
                 "SWT_BLUE_VISOR.bmp") == 0);

    swat3_roster_free(&ca);
    swat3_roster_free(&cb);
    swat3_vfs_destroy(va);
    swat3_vfs_destroy(vb);
  }

  /* Localized camo display strings must NOT change roster catalog signature or reject snapshots */
  {
    struct swat3_vfs *ven = swat3_vfs_create(), *vfr = swat3_vfs_create();
    CHECK(ven && vfr);
    static const char *const cam_tbl = "Camos\n{\n navy 1 custom_navy.bmp $navycamo\n}\n";
    CHECK(mount_zip_entry(ven, "en.res", "SWATDATA/Data/Global/camo.dat", cam_tbl) == 0);
    CHECK(mount_zip_entry(ven, "en.res", "strings.dat",
                          "Strings\n{\n navycamo\tNavy Uniform\n}\n") == 0);
    CHECK(mount_zip_entry(vfr, "fr.res", "SWATDATA/Data/Global/camo.dat", cam_tbl) == 0);
    CHECK(mount_zip_entry(vfr, "fr.res", "strings.dat",
                          "Strings\n{\n navycamo\tUniforme Marine\n}\n") == 0);

    struct swat3_sim *sen = calloc(1, sizeof *sen);
    struct swat3_sim *sfr = calloc(1, sizeof *sfr);
    struct swat3_sim_snapshot *lsnap = calloc(1, sizeof *lsnap);
    CHECK(sen && sfr && lsnap);
    CHECK(swat3_sim_init(sen, ven) == 0 && swat3_sim_init(sfr, vfr) == 0);
    CHECK(strcmp(sen->roster.camos[0].name, "Navy Uniform") == 0);
    CHECK(strcmp(sfr->roster.camos[0].name, "Uniforme Marine") == 0);
    CHECK(sen->roster.signature == sfr->roster.signature);
    CHECK(swat3_sim_load_mission(sen, "synthetic") == 0);
    swat3_sim_export_snapshot(sen, lsnap);
    CHECK(swat3_sim_import_snapshot(sfr, lsnap) == 0);
    CHECK(sfr->loaded == 2);

    free(lsnap);
    swat3_sim_shutdown(sen);
    swat3_sim_shutdown(sfr);
    free(sen);
    free(sfr);
    swat3_vfs_destroy(ven);
    swat3_vfs_destroy(vfr);
  }

  /* Camo cap matches selector capacity (255 max, indices 0..254 selectable) */
  {
    char *cbuf = calloc(1, 8192);
    CHECK(cbuf != NULL);
    for (int pass = 0; pass < 2; pass++) {
      int limit = (pass == 0) ? 255 : 256;
      size_t off = (size_t)snprintf(cbuf, 8192, "Camos\n{\n");
      for (int c = 0; c < limit; c++) {
        off += (size_t)snprintf(cbuf + off, 8192 - off,
                                " c%d %d b%d $k%d\n", c, (c == 254) ? 1 : 0, c, c);
        CHECK(off < 8192u - 16u);
      }
      snprintf(cbuf + off, 8192 - off, "}\n");
      struct swat3_vfs *vc = swat3_vfs_create();
      CHECK(vc && mount_zip_entry(vc, "cam.res", "SWATDATA/Data/Global/camo.dat", cbuf) == 0);
      struct swat3_roster_catalog cc;
      int rc = swat3_roster_load(&cc, vc);
      if (pass == 0) {
        CHECK(rc == 0 && cc.ncamos == 255u);
        CHECK(swat3_roster_next_good_camo(&cc, 253) == 254);
        CHECK(swat3_roster_next_good_camo(&cc, 254) == 254);
        swat3_roster_free(&cc);
      } else {
        CHECK(rc != 0);
      }
      swat3_vfs_destroy(vc);
    }
    free(cbuf);
  }
  struct swat3_vec3 gverts[4] = {
    { -40.f,  0.f, 0.f }, { 40.f,  0.f, 0.f },
    {  40.f, 90.f, 0.f }, { -40.f, 90.f, 0.f }
  };
  struct swat3_vec2 guvs[4] = {
    { 0.f, 0.f }, { 1.f, 0.f }, { 1.f, 1.f }, { 0.f, 1.f }
  };
  struct swat3_gsm_corner gc[4] = {
    { 0, 0 }, { 1, 1 }, { 2, 2 }, { 3, 3 }
  };
  struct swat3_gsm_tri gt[4] = {
    { 0, 0, 1, 2 }, { 0, 0, 2, 3 }, { 0, 0, 2, 1 }, { 0, 0, 3, 2 }
  };
  memset(&sim->gsm_officer, 0, sizeof sim->gsm_officer);
  sim->gsm_officer.npos = 4;
  sim->gsm_officer.nuvs = 4;
  sim->gsm_officer.ncorners = 4;
  sim->gsm_officer.ntris = 4;
  sim->gsm_officer.ntex = 1;
  sim->gsm_officer.pos = gverts;
  sim->gsm_officer.uvs = guvs;
  sim->gsm_officer.corners = gc;
  sim->gsm_officer.tris = gt;
  snprintf(sim->gsm_officer.tex_names[0], sizeof sim->gsm_officer.tex_names[0],
           "SWT_ELEM_VISOR.bmp");
  sim->gsm_officer.bmin = (struct swat3_vec3){ -40.f, 0.f, -5.f };
  sim->gsm_officer.bmax = (struct swat3_vec3){  40.f, 95.f, 5.f };
  sim->has_gsm_officer = 1;

  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){ 24.f, 0.f, -20.f };
  sim->doors[0].latch = (struct swat3_vec3){ 24.f, 0.f,  20.f };
  sim->doors[0].max_deg = 90.f;

  sim->npcs[0].active = 0; /* Red 1 gone -> Blue 1 (npcs[1]) is first active */
  sim->npcs[1].pos = (struct swat3_vec3){ 52.f, 0.f, 0.f };
  sim->npcs[2].active = 0;
  sim->npcs[3].active = 0;
  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;
  sim->player.pitch_rad = 0.f;
  sim->player.kit.active_util = SWAT3_UTIL_OPTIWAND;
  sim->player.kit.optiwand_active = 1;

  struct swat3_canvas cv;
  CHECK(swat3_canvas_init(&cv, 640, 480) == 0);
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, v);
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  /* Clear sim->gsm_officer stack pointers before shutdown */
  memset(&sim->gsm_officer, 0, sizeof sim->gsm_officer);
  sim->has_gsm_officer = 0;

  /* Both main viewport (offset from center crosshair) & OptiWand PiP show BLUE visor */
  uint32_t vp_px = cv.fb[224u * 640u + 336u];
  uint32_t pip_px = cv.fb[66u * 640u + 320u];
  CHECK(((vp_px >> 8) & 0xffu) > ((vp_px >> 24) & 0xffu));
  CHECK(((pip_px >> 8) & 0xffu) > ((pip_px >> 24) & 0xffu));

  /* Per-NPC mission mesh parity: main view & OptiWand PiP both prefer skin_gsms over role mesh */
  memset(&sim->gsm_suspect, 0, sizeof sim->gsm_suspect);
  sim->gsm_suspect.npos = 4;
  sim->gsm_suspect.nuvs = 4;
  sim->gsm_suspect.ncorners = 4;
  sim->gsm_suspect.ntris = 4;
  sim->gsm_suspect.ntex = 1;
  sim->gsm_suspect.pos = gverts;
  sim->gsm_suspect.uvs = guvs;
  sim->gsm_suspect.corners = gc;
  sim->gsm_suspect.tris = gt;
  snprintf(sim->gsm_suspect.tex_names[0], sizeof sim->gsm_suspect.tex_names[0],
           "SWT_RED_VISOR.bmp");
  sim->gsm_suspect.bmin = sim->gsm_officer.bmin;
  sim->gsm_suspect.bmax = sim->gsm_officer.bmax;
  sim->has_gsm_suspect = 1;

  struct swat3_skin_gsm_entry custom_entry;
  memset(&custom_entry, 0, sizeof custom_entry);
  snprintf(custom_entry.name, sizeof custom_entry.name, "enemy_mesh.gsm");
  custom_entry.gsm = sim->gsm_suspect;
  snprintf(custom_entry.gsm.tex_names[0], sizeof custom_entry.gsm.tex_names[0],
           "SWT_ELEM_VISOR.bmp");
  free(sim->skin_gsms);
  sim->skin_gsms = calloc(1, sizeof *sim->skin_gsms);
  CHECK(sim->skin_gsms != NULL);
  sim->skin_gsms[0] = custom_entry;
  sim->nskin_gsms = 1;
  sim->cap_skin_gsms = 1;

  int em_idx = swat3_roster_find_skin(&sim->roster, "enemy_mod");
  CHECK(em_idx >= 0 && em_idx <= INT16_MAX);
  sim->npcs[1].active = 0;
  sim->npcs[2].active = 1;
  sim->npcs[2].pos = (struct swat3_vec3){ 52.f, 0.f, 0.f };
  sim->npcs[2].skin_idx = (int16_t)em_idx;
  CHECK(swat3_sim_npc_mesh(sim, &sim->npcs[2]) == &sim->skin_gsms[0].gsm);

  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  /* Clear stack mesh pointers before shutdown */
  sim->nskin_gsms = 0;
  memset(&sim->gsm_officer, 0, sizeof sim->gsm_officer);
  memset(&sim->gsm_suspect, 0, sizeof sim->gsm_suspect);
  sim->has_gsm_officer = 0;
  sim->has_gsm_suspect = 0;

  vp_px = cv.fb[224u * 640u + 336u];
  pip_px = cv.fb[66u * 640u + 320u];
  CHECK(((vp_px >> 16) & 0xffu) > (((vp_px >> 8) & 0xffu) * 2u));
  CHECK(((pip_px >> 16) & 0xffu) > (((pip_px >> 8) & 0xffu) * 2u));

  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&cv);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);

  unlink(p_off); unlink(p_mc); unlink(p_ms); unlink(p_mcam); unlink(p_mstr);
  unlink(p_vred); unlink(p_vblue); unlink(p_velem); unlink(p_hface);
  rmdir(d_tex); rmdir(d_glob); rmdir(d_dat); rmdir(d_sd); rmdir(root);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc >= 2 && strcmp(argv[1], "--owner") == 0) {
    const char *gd = getenv("SWAT3_TEST_GAMEDATA");
    if (!gd || !*gd)
      return 77;
    return test_owner_gamedata(gd);
  }
  CHECK(test_officers_overlays_and_rewind() == 0);
  CHECK(test_roster_ui_flow() == 0);

  int cd_low = 0, cd_high = 0;
  CHECK(run_ai_marksmanship_case(2, &cd_low) == 0);
  CHECK(run_ai_marksmanship_case(10, &cd_high) == 0);
  CHECK(cd_low > cd_high * 3);

  CHECK(test_snapshot_roundtrip_and_sanitize() == 0);
  CHECK(test_review_regressions() == 0);
  return 0;
}
