/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_spawning_special: PAR-H3/D10 & PAR-G10 tests for multi-entry swt_start,
 * char_start TargetName uniform RNG, .sse + BSP cell floor spawning, $CHAR_NAME_*
 * string resolution, sniper WIN70 optics, friendly armed security AI & RoE,
 * CS gas immunity, holstered idle flags, mission-local *_armor.dat overlays,
 * and 28-map / 8-scenario GOTY corpus validation. */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL2/SDL.h>

#include "core/replay.h"
#include "fmt/fmt.h"
#include "render/render.h"
#include "sim/ballistics.h"
#include "sim/items.h"
#include "sim/movescript.h"
#include "sim/objectives.h"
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
  if (t && *t)
    return t;
  return access("/srv/storage/tmp", W_OK | X_OK) == 0 ? "/srv/storage/tmp" : "/tmp";
}

static void put_le16(uint8_t *dst, uint16_t v)
{
  dst[0] = (uint8_t)(v & 0xffu);
  dst[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void put_le32(uint8_t *dst, uint32_t v)
{
  dst[0] = (uint8_t)(v & 0xffu);
  dst[1] = (uint8_t)((v >> 8) & 0xffu);
  dst[2] = (uint8_t)((v >> 16) & 0xffu);
  dst[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void put_f32(uint8_t *dst, float f)
{
  uint32_t u = 0;
  memcpy(&u, &f, 4);
  put_le32(dst, u);
}

static int write_bytes_excl(const char *path, const void *data, size_t len)
{
  int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (fd < 0)
    return -1;
  const uint8_t *p = data;
  size_t off = 0;
  while (off < len) {
    ssize_t w = write(fd, p + off, len - off);
    if (w <= 0) {
      close(fd);
      unlink(path);
      return -1;
    }
    off += (size_t)w;
  }
  return close(fd) == 0 ? 0 : -1;
}

static int write_str_excl(const char *path, const char *s)
{
  return write_bytes_excl(path, s, strlen(s));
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

struct scn_kv {
  const char *k;
  const char *v;
};

struct scn_ent_spec {
  int32_t model_idx;
  int nprops;
  struct scn_kv props[16];
};

struct scn_submodel_spec {
  float verts[4][3];
  float nx, ny, nz, dist;
  const char *tex_name;
};

/* Builds a minimal NCSM 0x10d SCN with a single BSP leaf floor quad
 * (-300..800 in X/Z at Y=0, leaf cell_idx = leaf_cell_idx), optional
 * 232-byte brush submodels, plus entities. */
static size_t build_test_scn_submodels(uint8_t *out, size_t cap, uint16_t leaf_cell_idx,
                                       const struct scn_submodel_spec *subs, uint32_t nsub,
                                       const struct scn_ent_spec *ents, uint32_t nents)
{
  const uint32_t bsp_off = 0x98u;
  const uint32_t bsp_len = 232u;
  const uint32_t sub_len = nsub * 232u;
  if (cap < 4096u + sub_len + (1u + nsub) * 28u || nents == 0)
    return 0;
  memset(out, 0, cap);

  size_t at = bsp_off;

  memcpy(out, "NCSM", 4);
  put_le32(out + 4, 0x10du);
  put_le32(out + 0x0c, nents);
  put_le32(out + 0x14, bsp_off);
  put_le32(out + 0x18, bsp_len);
  put_le32(out + 0x1c, bsp_off + bsp_len);
  put_le32(out + 0x20, sub_len);

  /* World BSP submodel header */
  put_le32(out + at + 0x04, 4u);  /* nverts */
  put_le32(out + at + 0x08, 1u);  /* nuvs */
  put_le32(out + at + 0x0c, 4u);  /* ncorners */
  put_le32(out + at + 0x10, 1u);  /* nplanes */
  put_le32(out + at + 0x14, 1u);  /* nnodes */
  put_le32(out + at + 0x18, 1u);  /* npolys */
  at += 40u;

  /* Poly 0: non-empty walkable floor quad */
  memcpy(out + at, "floor_test", 10);
  put_le32(out + at + 0x34, 0u);  /* first_corner */
  put_le16(out + at + 0x38, 0u);  /* plane_idx */
  put_le16(out + at + 0x3a, 4u);  /* num_verts */
  put_le32(out + at + 0x3c, 0u);  /* nstyles */
  put_le32(out + at + 0x40, UINT32_MAX);
  at += 72u;

  /* BSP node 0: leaf covering poly 0 with cell_idx = leaf_cell_idx */
  put_le16(out + at + 0x00, 0xffffu); /* leaf marker */
  put_le16(out + at + 0x04, 1u);      /* poly_count */
  put_le16(out + at + 0x06, 0u);      /* poly_first */
  put_le16(out + at + 0x08, 0xffffu); /* root parent */
  put_le16(out + at + 0x0a, leaf_cell_idx);
  at += 16u;

  /* Plane 0: upward normal Y = +1, dist = 0 */
  put_f32(out + at + 0x00, 0.0f);
  put_f32(out + at + 0x04, 1.0f);
  put_f32(out + at + 0x08, 0.0f);
  put_f32(out + at + 0x0c, 0.0f);
  at += 16u;

  /* 4 floor quad vertices */
  static const float qv[4][3] = {
    { -300.f, 0.f, -300.f },
    {  800.f, 0.f, -300.f },
    {  800.f, 0.f,  800.f },
    { -300.f, 0.f,  800.f }
  };
  for (int i = 0; i < 4; i++) {
    put_f32(out + at + 0, qv[i][0]);
    put_f32(out + at + 4, qv[i][1]);
    put_f32(out + at + 8, qv[i][2]);
    at += 12u;
  }

  /* 1 UV + 4 vertex indices + 4 UV indices */
  at += 8u;
  for (uint32_t i = 0; i < 4; i++) {
    put_le32(out + at, i);
    at += 4u;
  }
  at += 16u;

  /* Brush submodels (each 232 bytes, matching fmt.c parse_bsp_model) */
  for (uint32_t s = 0; s < nsub; s++) {
    const struct scn_submodel_spec *sm = &subs[s];
    const char *tn = (sm->tex_name && *sm->tex_name) ? sm->tex_name : "wall_test";
    size_t tnlen = strlen(tn);
    if (tnlen > 31u) tnlen = 31u;
    put_le32(out + at + 0x04, 4u);
    put_le32(out + at + 0x08, 1u);
    put_le32(out + at + 0x0c, 4u);
    put_le32(out + at + 0x10, 1u);
    put_le32(out + at + 0x14, 1u);
    put_le32(out + at + 0x18, 1u);
    put_le32(out + at + 0x24, 232u);
    at += 40u;

    memcpy(out + at, tn, tnlen);
    put_le32(out + at + 0x34, 0u);
    put_le16(out + at + 0x38, 0u);
    put_le16(out + at + 0x3a, 4u);
    put_le32(out + at + 0x3c, 0u);
    put_le32(out + at + 0x40, UINT32_MAX);
    at += 72u;

    put_le16(out + at + 0x00, 0xffffu);
    put_le16(out + at + 0x04, 1u);
    put_le16(out + at + 0x06, 0u);
    put_le16(out + at + 0x08, 0xffffu);
    put_le16(out + at + 0x0a, leaf_cell_idx);
    at += 16u;

    put_f32(out + at + 0x00, sm->nx);
    put_f32(out + at + 0x04, sm->ny);
    put_f32(out + at + 0x08, sm->nz);
    put_f32(out + at + 0x0c, sm->dist);
    at += 16u;

    for (int i = 0; i < 4; i++) {
      put_f32(out + at + 0, sm->verts[i][0]);
      put_f32(out + at + 4, sm->verts[i][1]);
      put_f32(out + at + 8, sm->verts[i][2]);
      at += 12u;
    }

    at += 8u;
    for (uint32_t i = 0; i < 4; i++) {
      put_le32(out + at, i);
      at += 4u;
    }
    at += 16u;
  }

  /* Entities section */
  put_le32(out + 0x28, (uint32_t)at);
  for (uint32_t e = 0; e < nents; e++) {
    if (at + 512u >= cap)
      return 0;
    put_le32(out + at, (uint32_t)ents[e].nprops);
    put_le32(out + at + 4, (uint32_t)ents[e].model_idx);
    at += 8u;
    for (int p = 0; p < ents[e].nprops; p++)
      at += put_scn_prop(out + at, ents[e].props[p].k, ents[e].props[p].v);
  }
  put_le32(out + 0x40, (uint32_t)at);
  /* Lightmap poly records (28 zero bytes per world + submodel poly) */
  at += (size_t)(1u + nsub) * 28u;
  return at;
}

static size_t build_test_scn(uint8_t *out, size_t cap, uint16_t leaf_cell_idx,
                             const struct scn_ent_spec *ents, uint32_t nents)
{
  return build_test_scn_submodels(out, cap, leaf_cell_idx, NULL, 0u, ents, nents);
}

static uint64_t digest_sim_state(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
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
  put_le16(out + 24, 1u);
  put_le16(out + 30, 0xffffu);
  put_le32(out + 56, 0x3f800000u);
  put_le16(out + 60, 1u);
  put_le32(out + 66, 1u);
  put_le16(out + 70, 0xeeeeu);
  put_le16(out + 78, 1u);
  return 106u;
}

static int sp_ieq(const char *a, const char *b)
{
  if (!a || !b) return 0;
  while (*a && *b) {
    char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
    char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
    if (ca != cb) return 0;
    a++; b++;
  }
  return *a == '\0' && *b == '\0';
}

static int sp_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle) return 0;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p; p++) {
    size_t i = 0;
    while (i < nl && p[i]) {
      char ca = (p[i] >= 'A' && p[i] <= 'Z') ? (char)(p[i] + 32) : p[i];
      char cb = (needle[i] >= 'A' && needle[i] <= 'Z') ? (char)(needle[i] + 32) : needle[i];
      if (ca != cb) break;
      i++;
    }
    if (i == nl) return 1;
  }
  return 0;
}

static const struct swat3_npc *find_npc_by_char(const struct swat3_sim *sim,
                                                const char *char_id)
{
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (n->active && n->char_id[0] && sp_ieq(n->char_id, char_id))
      return n;
  }
  return NULL;
}

static int find_npc_idx_by_name(const struct swat3_sim *sim, const char *name)
{
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (n->active && strcmp(n->name, name) == 0)
      return (int)i;
  }
  return -1;
}

static int weapon_ammo_idx(const struct swat3_sim *sim, swat3_weapon_id wid)
{
  const struct swat3_weapon *w = swat3_weapon_get(&sim->weapons, wid);
  if (w && w->ammo[0].type[0]) {
    int idx = swat3_ballistics_find_ammo(&sim->ballistics, w->ammo[0].type);
    if (idx >= 0)
      return idx;
  }
  int fb = swat3_ballistics_find_ammo(&sim->ballistics, "9mmFMJ");
  return (fb >= 0) ? fb : 0;
}

/* 1. Asset-free unit tests for entrypoints, seeds, .sse, friendly/sniper AI & armor overlays */
static int test_asset_free_spawning_and_specials(void)
{
  char root[256], d_scen[300], d_dat[300], d_tex[300];
  snprintf(root, sizeof root, "%s/swat3-sp-XXXXXX", get_tmp_root());
  CHECK(mkdtemp(root) != NULL);
  snprintf(d_scen, sizeof d_scen, "%s/scenarios", root);
  snprintf(d_dat, sizeof d_dat, "%s/data", root);
  snprintf(d_tex, sizeof d_tex, "%s/textures", root);
  CHECK(mkdir(d_scen, 0700) == 0 && mkdir(d_dat, 0700) == 0 &&
        mkdir(d_tex, 0700) == 0);

  /* modguns adds scoped win70 sniper rifle (zoom = 4.0) */
  char p_guns[340], p_mc[340], p_str[340], p_arm[340];
  char p_scn_e[340], p_scn_empty[340], p_sse[340];
  snprintf(p_guns, sizeof p_guns, "%s/modguns.dat", root);
  snprintf(p_mc, sizeof p_mc, "%s/missioncharacters.dat", d_dat);
  snprintf(p_str, sizeof p_str, "%s/strings.dat", d_dat);
  snprintf(p_arm, sizeof p_arm, "%s/agt_armor.dat", d_dat);
  snprintf(p_scn_e, sizeof p_scn_e, "%s/testentry.scn", root);
  snprintf(p_scn_empty, sizeof p_scn_empty, "%s/testempty.scn", root);
  snprintf(p_sse, sizeof p_sse, "%s/testscen.sse", d_scen);

  const char *modguns_txt =
      "Guns\n{\n"
      "win70 40 1 .5 6 shot1 shot2 star flame (9mmFMJ,5,5) (0,0,0) dry 1 0 3 "
      "(1,2,3) 2 0 4 1.0 1 .6 0 1 1 $win70_name\n"
      "}\n";
  const char *mc_txt =
      "Characters\n{\n"
      "AGENT_TEST 5 10 5 1 1 default AGT $CHAR_NAME_TEST_AGENT\n"
      "LONG_KEY_CHAR 1 1 1 1 0 default default $CHAR_NAME_VERY_LONG_PREFIX_FOR_DISTINCT_KEY_CHECK_48\n"
      "}\n";
  const char *str_txt =
      "Strings\n{\n"
      "CHAR_NAME_TEST_AGENT Test_Agent_Display\n"
      "CHAR_NAME_VERY_LONG_PREFIX_FOR_DISTINCT_KEY_CHECK_48 Long_Key_Display\n"
      "}\n";
  const char *agt_armor_txt =
      "ArmorVsBody\n{\n"
      "Head 99 0 0 o_vest 0 o_vest 0\n"
      "Neck 99 0 0 o_vest 0 o_vest 0\n"
      "Chest 99 0 0 o_vest 0 o_vest 0\n"
      "Abdomen 99 0 0 o_vest 0 o_vest 0\n"
      "Pelvis 99 0 0 o_vest 0 o_vest 0\n"
      "RightShoulder 99 0 0 o_vest 0 o_vest 0\n"
      "RightElbow 99 0 0 o_vest 0 o_vest 0\n"
      "RightForearm 99 0 0 o_vest 0 o_vest 0\n"
      "RightHand 99 0 0 o_vest 0 o_vest 0\n"
      "LeftShoulder 99 0 0 o_vest 0 o_vest 0\n"
      "LeftElbow 99 0 0 o_vest 0 o_vest 0\n"
      "LeftForearm 99 0 0 o_vest 0 o_vest 0\n"
      "LeftHand 99 0 0 o_vest 0 o_vest 0\n"
      "RightThigh 99 0 0 o_vest 0 o_vest 0\n"
      "RightKnee 99 0 0 o_vest 0 o_vest 0\n"
      "RightShin 99 0 0 o_vest 0 o_vest 0\n"
      "RightFoot 99 0 0 o_vest 0 o_vest 0\n"
      "LeftThigh 99 0 0 o_vest 0 o_vest 0\n"
      "LeftKnee 99 0 0 o_vest 0 o_vest 0\n"
      "LeftShin 99 0 0 o_vest 0 o_vest 0\n"
      "LeftFoot 99 0 0 o_vest 0 o_vest 0\n"
      "}\n";
  const char *sse_txt =
      "Mission_Info\n{\nMapName testentry\nShortName T\n}\n"
      "SWAT_Start\n{\nEntry A\troom_alpha\nEntry B\troom_beta\n}\n"
      "Terr_Start\n{\nLower\troom_alpha\n}\n"
      "Characters\n{\n"
      "default AGENT_TEST [Alpha Guard] Arrest win70 50 1911 100 40 "
      "1 0 0 0 0 0 0 0 1 room_alpha\n"
      "}\n";

  CHECK(write_str_excl(p_guns, modguns_txt) == 0);
  CHECK(write_str_excl(p_mc, mc_txt) == 0);
  CHECK(write_str_excl(p_str, str_txt) == 0);
  CHECK(write_str_excl(p_arm, agt_armor_txt) == 0);
  CHECK(write_str_excl(p_sse, sse_txt) == 0);

  /* testentry.scn: BSP leaf cell_idx=11 mapped to cell "room_alpha", plus multi-port
   * swt_start (ports 0 & 1, pos 0,8,9,10,11,12), 2 TargetName groups (3 + 2 cands),
   * waypointnode inside room_alpha, plus Type=2/3/4 & holstered spawnflags=128. */
  struct scn_ent_spec e_ents[] = {
    { 0, 1, { {"classname", "worldspawn"} } },
    { -1, 3, { {"classname", "cell"}, {"cell_index", "11"}, {"targetname", "room_alpha"} } },
    { -1, 3, { {"classname", "cell"}, {"cell_index", "99"}, {"targetname", "room_beta"} } },
    /* Port 0 SWAT starts */
    { -1, 5, { {"classname", "swt_start"}, {"Origin", "0 0 0"}, {"angle", "0"}, {"EntryPort", "0"}, {"Position", "0"} } },
    { -1, 4, { {"classname", "swt_start"}, {"Origin", "-30 0 -15"}, {"EntryPort", "0"}, {"Position", "8"} } },
    { -1, 4, { {"classname", "swt_start"}, {"Origin", "-30 0 15"}, {"EntryPort", "0"}, {"Position", "9"} } },
    { -1, 4, { {"classname", "swt_start"}, {"Origin", "-60 0 -15"}, {"EntryPort", "0"}, {"Position", "10"} } },
    { -1, 4, { {"classname", "swt_start"}, {"Origin", "-60 0 15"}, {"EntryPort", "0"}, {"Position", "11"} } },
    /* Terrorist multiplayer starts (Position 12, 13) */
    { -1, 4, { {"classname", "swt_start"}, {"Origin", "250 0 50"}, {"EntryPort", "0"}, {"Position", "12"} } },
    { -1, 4, { {"classname", "swt_start"}, {"Origin", "310 0 50"}, {"EntryPort", "0"}, {"Position", "13"} } },
    /* Port 1 overrides only Pos 0 & Pos 8; Pos 9..11 must fall back to Port 0 */
    { -1, 5, { {"classname", "swt_start"}, {"Origin", "420 0 220"}, {"angle", "90"}, {"EntryPort", "1"}, {"Position", "0"} } },
    { -1, 4, { {"classname", "swt_start"}, {"Origin", "420 0 180"}, {"EntryPort", "1"}, {"Position", "8"} } },
    /* Waypointnode inside room_alpha floor quad (-300..800) for .sse Characters placement */
    { -1, 3, { {"classname", "waypointnode"}, {"Origin", "180 0 180"}, {"angle", "180"} } },
    /* Group A (3 candidates -> exactly 1 spawned): AGENT_TEST sniper + sidearm + CS immune */
    { -1, 11, { {"classname", "char_start"}, {"Origin", "100 0 0"}, {"TargetName", "grp_a"},
                {"Character", "AGENT_TEST"}, {"Type", "3"}, {"Health", "40"},
                {"Weapon", "16"}, {"AmmoPercent", "50"},
                {"Weapon2", "3"}, {"AmmoPercent2", "100"}, {"ImmuneToCSGas", "1"} } },
    { -1, 11, { {"classname", "char_start"}, {"Origin", "220 0 0"}, {"TargetName", "grp_a"},
                {"Character", "AGENT_TEST"}, {"Type", "3"}, {"Health", "40"},
                {"Weapon", "16"}, {"AmmoPercent", "50"},
                {"Weapon2", "3"}, {"AmmoPercent2", "100"}, {"ImmuneToCSGas", "1"} } },
    { -1, 11, { {"classname", "char_start"}, {"Origin", "340 0 0"}, {"TargetName", "grp_a"},
                {"Character", "AGENT_TEST"}, {"Type", "3"}, {"Health", "40"},
                {"Weapon", "16"}, {"AmmoPercent", "50"},
                {"Weapon2", "3"}, {"AmmoPercent2", "100"}, {"ImmuneToCSGas", "1"} } },
    /* Group B (2 candidates -> exactly 1 Type=2 Civilian spawned, holstered) */
    { -1, 6, { {"classname", "char_start"}, {"Origin", "40 0 400"}, {"TargetName", "grp_b"},
               {"Type", "2"}, {"spawnflags", "128"}, {"angle", "90"} } },
    { -1, 6, { {"classname", "char_start"}, {"Origin", "140 0 400"}, {"TargetName", "grp_b"},
               {"Type", "2"}, {"spawnflags", "128"}, {"angle", "90"} } }
  };

  uint8_t scn_buf[16384];
  size_t scn_len = build_test_scn(scn_buf, sizeof scn_buf, 11u,
                                  e_ents, (uint32_t)(sizeof e_ents / sizeof e_ents[0]));
  CHECK(scn_len > 0);
  CHECK(write_bytes_excl(p_scn_e, scn_buf, scn_len) == 0);

  /* testempty.scn: 0 char_start entities + interior cells (must NOT invent contacts) */
  struct scn_ent_spec empty_ents[] = {
    { 0, 1, { {"classname", "worldspawn"} } },
    { -1, 3, { {"classname", "cell"}, {"cell_index", "11"}, {"cell_name", "kitchen_cell"} } },
    { -1, 4, { {"classname", "swt_start"}, {"Origin", "0 0 0"}, {"EntryPort", "0"}, {"Position", "0"} } }
  };
  scn_len = build_test_scn(scn_buf, sizeof scn_buf, 11u,
                           empty_ents, (uint32_t)(sizeof empty_ents / sizeof empty_ents[0]));
  CHECK(scn_len > 0);
  {
    /* Valid BSP leaf propagates cell_idx=11, while invalid root node preserves raw cell_id=77 */
    uint8_t scn_bad[sizeof scn_buf];
    memcpy(scn_bad, scn_buf, scn_len);
    put_le32(scn_bad + 0xc0u + 0x40u, 77u);
    struct swat3_scn lscn = {0};
    CHECK(swat3_fmt_load_scn(scn_bad, scn_len, &lscn) == 0);
    CHECK(lscn.npolys == 1 && lscn.polys[0].cell_id == 11u);
    swat3_fmt_free_scn(&lscn);
    put_le16(scn_bad + 0x108u + 0x08u, 0u); /* corrupt root node parent != 0xffff */
    CHECK(swat3_fmt_load_scn_bsp(scn_bad, scn_len, &lscn) != 0);
    CHECK(swat3_fmt_load_scn(scn_bad, scn_len, &lscn) != 0);
    swat3_fmt_free_scn(&lscn);
  }
  CHECK(write_bytes_excl(p_scn_empty, scn_buf, scn_len) == 0);

  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(v && sim && snap && swat3_vfs_mount_dir(v, root) == 0);
  CHECK(swat3_sim_init(sim, v) == 0);
  uint64_t base_ball_sig = sim->ballistics.signature;
  uint64_t base_ros_sig = sim->roster.signature;

  /* A. Empty training SCN spawns ZERO contacts (4 officers only) */
  CHECK(swat3_sim_load_mission_ex(sim, "testempty", 0, 100u) == 0);
  CHECK(sim->nnpcs == 4);
  CHECK(sim->score.suspects_total == 0 &&
        sim->score.hostages_total == 0 &&
        sim->score.civilians_total == 0);
  swat3_sim_compute_score(sim);
  CHECK(sim->score.mission_complete == 0);

  /* B. Multi-entry swt_start (port 0 vs port 1 + port 0 fallback + terr_starts 12..13) */
  CHECK(swat3_sim_load_mission_ex(sim, "testentry", 0, 777u) == 0);
  CHECK(fabsf(sim->player.pos.x - 0.f) < 1.f && fabsf(sim->player.pos.z - 0.f) < 1.f);
  CHECK(fabsf(sim->npcs[0].pos.x - (-30.f)) < 1.f);
  CHECK(sim->nterr_starts == 2 && fabsf(sim->terr_starts[1].x - 310.f) < 1.f);

  /* Check mission armor & $CHAR_NAME_* string resolution & signature invariance */
  CHECK(sim->ballistics.signature == base_ball_sig);
  CHECK(sim->roster.signature == base_ros_sig);
  int agt_idx = swat3_ballistics_find_armor(&sim->ballistics, "AGT");
  CHECK(agt_idx >= 0 && (size_t)agt_idx >= sim->ballistics.base_narmors);
  CHECK(sim->ballistics.armors[agt_idx].zones[SWAT3_ZONE_CHEST].armor_pct == 99);

  /* Check 2 spawned TargetName groups -> 4 + 2 = 6 actors total */
  CHECK(sim->nnpcs == 6);
  CHECK(sim->score.suspects_total == 1);
  CHECK(sim->score.hostages_total == 0);
  CHECK(sim->score.civilians_total == 1);

  const struct swat3_npc *sniper = &sim->npcs[4];
  const struct swat3_npc *civ = &sim->npcs[5];
  int lk_ci = swat3_roster_find_char(&sim->roster, "LONG_KEY_CHAR");
  CHECK(lk_ci >= 0 && strcmp(sim->roster.chars[lk_ci].display_name, "Long_Key_Display") == 0 &&
        strcmp(sim->roster.chars[lk_ci].name_key,
               "CHAR_NAME_VERY_LONG_PREFIX_FOR_DISTINCT_KEY_CHECK_48") == 0);
  /* Refreshing global strings on base roster OR mission-only staged catalog preserves mission names */
  CHECK(swat3_roster_resolve_strings(&sim->roster, v) == 0);
  CHECK(strcmp(sim->roster.chars[lk_ci].display_name, "Long_Key_Display") == 0);
  {
    struct swat3_roster_catalog m_only;
    struct swat3_roster_catalog base_empty = {0};
    CHECK(swat3_roster_stage_mission_ex(&base_empty, v, "testentry", 1, &m_only) == 0);
    int mi = swat3_roster_find_char(&m_only, "LONG_KEY_CHAR");
    CHECK(mi >= 0 && strcmp(m_only.chars[mi].display_name, "Long_Key_Display") == 0);
    CHECK(swat3_roster_resolve_strings(&m_only, NULL) == 0);
    CHECK(strcmp(m_only.chars[mi].display_name, "Long_Key_Display") == 0);
    swat3_roster_free(&m_only);
    swat3_roster_free(&base_empty);
  }
  CHECK(sniper->role == SWAT3_ROLE_SUSPECT && sniper->health == 40);
  CHECK(strcmp(sniper->name, "Test_Agent_Display") == 0);
  CHECK(sniper->gas_immune == 1 && sniper->inj.armor_id == (uint8_t)agt_idx);
  swat3_weapon_id w_win70 = swat3_weapon_find(&sim->weapons, "win70");
  swat3_weapon_id w_1911 = swat3_weapon_find(&sim->weapons, "1911");
  CHECK(w_win70 != SWAT3_NO_WEAPON && w_1911 != SWAT3_NO_WEAPON);
  CHECK(sniper->primary_wpn == w_win70 && sniper->secondary_wpn == w_1911);
  CHECK(sniper->primary_ammo == 13u && sniper->secondary_ammo == 40u);
  CHECK(swat3_npc_active_weapon(sim, sniper) == w_win70);
  CHECK(civ->role == SWAT3_ROLE_CIVILIAN && civ->friendly == 1 &&
        (civ->spawn_flags & 128u) != 0u && !civ->armed);

  /* Determinism with same seed + snapshot round-trip preserving agt armor + mission replay */
  uint64_t dig_a1 = digest_sim_state(sim);
  float s_x1 = sniper->pos.x;
  swat3_sim_export_snapshot(sim, snap);
  CHECK(snap->selected_entry == 0 && snap->spawn_seed == 777u);
  CHECK(snap->mission_armor_signature != 0ULL);
  snap->mission_armor_signature ^= 1ULL;
  CHECK(swat3_sim_import_snapshot(sim, snap) != 0);
  snap->mission_armor_signature ^= 1ULL;
  CHECK(swat3_sim_import_snapshot(sim, snap) == 0);
  CHECK(sim->npcs[4].inj.armor_id == (uint8_t)agt_idx);
  CHECK(sim->npcs[5].role == SWAT3_ROLE_CIVILIAN);

  /* Re-load same seed -> bit-identical state */
  CHECK(swat3_sim_load_mission_ex(sim, "testentry", 0, 777u) == 0);
  CHECK(digest_sim_state(sim) == dig_a1 && fabsf(sim->npcs[4].pos.x - s_x1) < 0.01f);

  /* Port 1 loads player at (420, 220), Red 1 at (420, 180), Red 2 falls back to Port 0 (-30, 15) */
  CHECK(swat3_sim_load_mission_ex(sim, "testentry", 1, 777u) == 0);
  CHECK(fabsf(sim->player.pos.x - 420.f) < 1.f && fabsf(sim->player.pos.z - 220.f) < 1.f);
  CHECK(fabsf(sim->npcs[0].pos.x - 420.f) < 1.f && fabsf(sim->npcs[0].pos.z - 180.f) < 1.f);
  CHECK(fabsf(sim->npcs[1].pos.x - (-30.f)) < 1.f && fabsf(sim->npcs[1].pos.z - 15.f) < 1.f);

  const uint64_t port1_state = digest_sim_state(sim);
  sim->player.health = 60;
  CHECK(swat3_sim_restart_mission(sim, 0) == 0);
  CHECK(sim->selected_entry == 1 && sim->spawn_seed == 777u);
  CHECK(digest_sim_state(sim) == port1_state);

  /* Sweep seeds -> TargetName randomization picks >1 distinct grp_a X positions */
  int seen_x = 0;
  for (uint32_t sd = 1u; sd <= 32u; sd++) {
    CHECK(swat3_sim_load_mission_ex(sim, "testentry", 0, sd) == 0);
    float sx = sim->npcs[4].pos.x;
    if (fabsf(sx - 100.f) < 1.f) seen_x |= 1;
    else if (fabsf(sx - 220.f) < 1.f) seen_x |= 2;
    else if (fabsf(sx - 340.f) < 1.f) seen_x |= 4;
  }
  CHECK((seen_x & (seen_x - 1)) != 0);

  /* C. Mission rewind drops agt armor when loading non-agt mission */
  unlink(p_mc);
  unlink(p_arm);
  CHECK(swat3_sim_load_mission(sim, "testempty") == 0);
  CHECK(swat3_ballistics_find_armor(&sim->ballistics, "AGT") < 0);
  CHECK(sim->ballistics.narmors == sim->ballistics.base_narmors);

  /* D. Loose .sse scenario loading + BSP leaf cell_idx -> floor_cell resolution +
   *    Entry A (room_alpha swt_start + waypointnode NPC) */
  CHECK(swat3_sim_load_scenario(sim, "scenarios/testscen.sse", 0, 55u) == 0);
  CHECK(strcmp(sim->scenario_path, "scenarios/testscen.sse") == 0);
  CHECK(sim->nnpcs == 5);
  CHECK(strcmp(sim->npcs[4].name, "Alpha Guard") == 0);
  CHECK(sim->npcs[4].friendly == 1 && sim->score.suspects_total == 0);
  CHECK(swat3_sa_floor_cell_at(&sim->sa, &sim->scn, 180.f, 0.f, 180.f) == 0);
  CHECK(fabsf(sim->player.pos.x - 0.f) < 1.f);
  CHECK(swat3_sa_floor_cell_at(&sim->sa, &sim->scn, sim->npcs[4].pos.x, 0.f,
                               sim->npcs[4].pos.z) == 0);
  CHECK(fabsf(sim->npcs[4].pos.y) < 1.f &&
        (fabsf(sim->npcs[4].pos.x - 180.f) < 1.f ||
         fabsf(sim->npcs[4].pos.x - 100.f) < 1.f ||
         fabsf(sim->npcs[4].pos.x - 220.f) < 1.f ||
         fabsf(sim->npcs[4].pos.x - 340.f) < 1.f ||
         fabsf(sim->npcs[4].pos.x - 40.f) < 1.f ||
         fabsf(sim->npcs[4].pos.x - 140.f) < 1.f));
  CHECK(sim->nterr_starts == 1);

  const uint64_t scenario_start = digest_sim_state(sim);
  sim->player.health = 42;
  CHECK(swat3_sim_restart_mission(sim, 0) == 0);
  CHECK(!strcmp(sim->scenario_path, "scenarios/testscen.sse") && sim->spawn_seed == 55u);
  CHECK(digest_sim_state(sim) == scenario_start);

  /* Removing the backing fixture makes a retry fail without losing the live attempt. */
  char away[sizeof p_sse + sizeof ".away"];
  snprintf(away, sizeof away, "%s.away", p_sse);
  sim->player.health = 42;
  sim->roe_mode = SWAT3_ROE_DYNAMIC;
  const uint64_t before_failed_restart = digest_sim_state(sim);
  CHECK(rename(p_sse, away) == 0);
  const int reload_result = swat3_sim_restart_mission(sim, 0);
  CHECK(rename(away, p_sse) == 0 && reload_result != 0);
  CHECK(digest_sim_state(sim) == before_failed_restart);
  CHECK(swat3_sim_restart_mission(sim, 0) == 0);

  /* Verify snapshot round-trip reloads .sse scenario cleanly and rejects map/scenario mismatch */
  swat3_sim_export_snapshot(sim, snap);
  CHECK(strcmp(snap->scenario_path, "scenarios/testscen.sse") == 0);
  {
    struct swat3_sim *sim2 = calloc(1, sizeof *sim2);
    struct swat3_sim_snapshot bad_snap = *snap;
    snprintf(bad_snap.map_name, sizeof bad_snap.map_name, "testempty.scn");
    CHECK(sim2 && swat3_sim_init(sim2, v) == 0);
    CHECK(swat3_sim_import_snapshot(sim2, &bad_snap) != 0 && sim2->loaded == 0);
    CHECK(swat3_sim_import_snapshot(sim2, snap) == 0);
    CHECK(strcmp(sim2->scenario_path, "scenarios/testscen.sse") == 0);
    CHECK(sim2->nnpcs == 5 && sim2->npcs[4].friendly == 1);
    CHECK(swat3_sim_import_snapshot(sim2, &bad_snap) != 0);
    swat3_sim_shutdown(sim2);
    free(sim2);
  }

  /* Triangular floor polygon vs AABB + unmapped upper polygon & explicit cell_index check */
  {
    struct swat3_sa_world *t_sa = calloc(1, sizeof *t_sa);
    CHECK(t_sa);
    swat3_sa_init(t_sa);
    swat3_sa_add_cell(t_sa, "tri", (struct swat3_vec3){ -100, -10, -100 },
                      (struct swat3_vec3){ 20, 80, 20 }, 0.8f, 20.f, 0.2f);
    swat3_sa_add_cell(t_sa, "other", (struct swat3_vec3){ 40, -10, 40 },
                      (struct swat3_vec3){ 120, 80, 120 }, 0.8f, 20.f, 0.2f);
    t_sa->cells[0].cell_index = 11;
    t_sa->cells[1].cell_index = 22;
    struct swat3_vec3 verts[6] = {
      { -100.f, 0.f, -100.f }, { 100.f, 0.f, -100.f }, { -100.f, 0.f, 100.f },
      { -100.f, 12.f, -100.f }, { 100.f, 12.f, -100.f }, { -100.f, 12.f, 100.f }
    };
    uint32_t idx[6] = { 0u, 1u, 2u, 3u, 4u, 5u };
    struct swat3_plane planes[2] = {
      { 0.f, 1.f, 0.f, 0.f },
      { 0.f, 1.f, 0.f, 12.f }
    };
    struct swat3_scn_poly polys[2];
    memset(polys, 0, sizeof polys);
    snprintf(polys[0].tex_name, sizeof polys[0].tex_name, "floor_tri");
    polys[0].num_verts = 3u;
    polys[0].plane_idx = 0u;
    polys[0].first_corner = 0u;
    polys[0].cell_id = 11u;
    snprintf(polys[1].tex_name, sizeof polys[1].tex_name, "upper_unmapped");
    polys[1].num_verts = 3u;
    polys[1].plane_idx = 1u;
    polys[1].first_corner = 3u;
    polys[1].cell_id = 0u; /* unmatched BSP cell_id must NOT match slot 0 (cell_index 11) */
    struct swat3_scn t_scn = {0};
    t_scn.npolys = 2u; t_scn.polys = polys;
    t_scn.nplanes = 2u; t_scn.planes = planes;
    t_scn.nverts = 6u; t_scn.verts = verts;
    t_scn.ncorners = 6u; t_scn.indices = idx;
    CHECK(swat3_sa_floor_cell_at(t_sa, &t_scn, -60.f, 16.f, -60.f) == 0);
    CHECK(swat3_sa_floor_cell_at(t_sa, &t_scn, 80.f, 0.f, 80.f) == 1);
    /* Stacked mapped floor (cell 22 at y=12 above cell 11 at y=0): y_ref=0 stays on cell 0 */
    polys[1].cell_id = 22u;
    CHECK(swat3_sa_floor_cell_at(t_sa, &t_scn, -60.f, 0.f, -60.f) == 0);
    CHECK(swat3_sa_floor_cell_at(t_sa, &t_scn, -60.f, 12.f, -60.f) == 1);
    /* Deep basement floor (-200) must NOT beat step-up floor (+6) when y_ref = 0 */
    planes[0].dist = -200.f;
    planes[1].dist = 6.f;
    for (size_t i = 0; i < 3; i++) {
      verts[i].y = -200.f;
      verts[i + 3].y = 6.f;
    }
    CHECK(swat3_sa_floor_cell_at(t_sa, &t_scn, -60.f, 0.f, -60.f) == 1);

    /* Implicit cell entity before explicit cell_index="0" entity must not collide */
    struct swat3_scn_kv kv_explicit[] = {
      { "classname", "cell", 9, 4 },
      { "cell_index", "0", 10, 1 }
    };
    struct swat3_scn_kv kv_implicit[] = {
      { "classname", "cell", 9, 4 },
      { "targetname", "imp", 10, 3 }
    };
    struct swat3_scn_entity c_ents[2] = {
      { -1, 2, kv_implicit },
      { -1, 2, kv_explicit }
    };
    struct swat3_scn c_scn = {0};
    c_scn.nentities = 2;
    c_scn.entities = c_ents;
    struct swat3_sa_world *c_sa = calloc(1, sizeof *c_sa);
    CHECK(c_sa);
    swat3_sa_build_from_scn(c_sa, &c_scn);
    CHECK(c_sa->ncells == 2 && c_sa->cells[1].cell_index == 0 && c_sa->cells[0].cell_index == -1);
    free(c_sa);

    /* Unmapped upper-story floor (y=95) above lower-story floor (y=0) blocks lower match */
    swat3_sa_add_cell(t_sa, "upper", (struct swat3_vec3){ -100, 85, -100 },
                      (struct swat3_vec3){ 20, 180, 20 }, 0.8f, 20.f, 0.2f);
    t_sa->cells[2].cell_index = 33;
    planes[0].dist = 0.f;
    planes[1].dist = 95.f;
    for (size_t i = 0; i < 3; i++) {
      verts[i].y = 0.f;
      verts[i + 3].y = 95.f;
    }
    polys[1].cell_id = 999u; /* unmapped on upper floor */
    CHECK(swat3_sa_floor_cell_at(t_sa, &t_scn, -60.f, 95.f, -60.f) == 2);

    /* Unmapped floor underfoot (y=0) prevents mapped step above (+8) from winning */
    planes[0].dist = 0.f;
    polys[0].cell_id = 999u; /* unmapped underfoot */
    planes[1].dist = 8.f;
    for (size_t i = 3; i < 6; i++)
      verts[i].y = 8.f;
    polys[1].cell_id = 22u;  /* mapped overhead/step */
    CHECK(swat3_sa_floor_cell_at(t_sa, &t_scn, -60.f, 0.f, -60.f) == 0);
    free(t_sa);

    /* Thin vertical wall + OOB first_corner/num_verts span must not collapse or crash */
    struct swat3_vec3 w_verts[4] = {
      { 50.f, 0.f, 0.f }, { 50.f, 0.f, 100.f },
      { 50.f, 90.f, 100.f }, { 50.f, 90.f, 0.f }
    };
    uint32_t w_idx[4] = { 0u, 1u, 2u, 3u };
    struct swat3_scn_kv w_ckv[] = {
      { "classname", "cell", 9, 4 },
      { "cell_index", "7", 10, 1 },
      { "origin", "50 36 50", 6, 8 }
    };
    struct swat3_scn_entity w_cent = { -1, 3, w_ckv };
    struct swat3_scn_poly w_polys[2];
    memset(w_polys, 0, sizeof w_polys);
    w_polys[0].num_verts = 4u; w_polys[0].first_corner = 0u; w_polys[0].cell_id = 7u;
    w_polys[1].num_verts = 4u; w_polys[1].first_corner = 999u; w_polys[1].cell_id = 7u;
    struct swat3_scn w_scn = {0};
    w_scn.nentities = 1; w_scn.entities = &w_cent;
    w_scn.npolys = 2; w_scn.polys = w_polys;
    w_scn.nverts = 4; w_scn.verts = w_verts;
    w_scn.ncorners = 4; w_scn.indices = w_idx;
    struct swat3_sa_world *w_sa = calloc(1, sizeof *w_sa);
    CHECK(w_sa);
    swat3_sa_build_from_scn(w_sa, &w_scn);
    CHECK(w_sa->ncells == 1 &&
          w_sa->cells[0].bmax.x - w_sa->cells[0].bmin.x >= 63.9f &&
          w_sa->cells[0].bmax.y - w_sa->cells[0].bmin.y >= 95.9f &&
          w_sa->cells[0].bmax.z - w_sa->cells[0].bmin.z >= 99.9f);
    CHECK(swat3_sa_cell_at(w_sa, (struct swat3_vec3){ 40.f, 40.f, 50.f }) == 0);
    /* Non-shrinking room bounds preserve original [org-140..org+140] fallback coverage */
    CHECK(swat3_sa_cell_at(w_sa, (struct swat3_vec3){ -80.f, 40.f, 50.f }) == 0);
    CHECK(w_sa->cells[0].bmin.x <= -90.f + 1e-3f && w_sa->cells[0].bmax.x >= 190.f - 1e-3f);

    /* Origin-less cell centered at (2000,0,2000) via polys replaces dummy origin box instead of claiming 0 */
    struct swat3_scn_kv no_org_kv[2] = {
      { .key = "classname", .val = "cell", .key_len = 9u, .val_len = 4u },
      { .key = "targetname", .val = "far_room", .key_len = 10u, .val_len = 8u }
    };
    struct swat3_scn_entity no_org_ent = { .model_idx = -1, .nkv = 2u, .kv = no_org_kv };
    struct swat3_vec3 far_verts[4] = {
      { 1950.f, 0.f, 1950.f }, { 2050.f, 0.f, 1950.f },
      { 2050.f, 0.f, 2050.f }, { 1950.f, 0.f, 2050.f }
    };
    struct swat3_plane far_p = { 0.f, 1.f, 0.f, 0.f };
    struct swat3_scn_poly far_poly;
    memset(&far_poly, 0, sizeof far_poly);
    far_poly.num_verts = 4u; far_poly.first_corner = 0u; far_poly.cell_id = 0u;
    struct swat3_scn far_scn = {0};
    far_scn.nentities = 1u; far_scn.entities = &no_org_ent;
    far_scn.npolys = 1u; far_scn.polys = &far_poly;
    far_scn.nplanes = 1u; far_scn.planes = &far_p;
    far_scn.nverts = 4u; far_scn.verts = far_verts;
    far_scn.ncorners = 4u; far_scn.indices = w_idx;
    swat3_sa_build_from_scn(w_sa, &far_scn);
    CHECK(w_sa->ncells == 1 && w_sa->cells[0].bmin.x >= 1949.f);
    far_verts[0].x = NAN;
    swat3_sa_build_from_scn(w_sa, &far_scn);
    CHECK(!w_sa->floor_grid_valid);
    CHECK(swat3_sa_floor_cell_at(w_sa, &far_scn, 2000.f, 0.f, 2000.f) == 0);
    free(w_sa);

    /* Adjacent equal or slightly raised neighbor (y=+1): interior polygon beats 2" edge tolerance */
    struct swat3_sa_world *adj_sa = calloc(1, sizeof *adj_sa);
    CHECK(adj_sa);
    swat3_sa_init(adj_sa);
    swat3_sa_add_cell(adj_sa, "a", (struct swat3_vec3){ 0, -10, 0 }, (struct swat3_vec3){ 100, 80, 100 }, 0.8f, 20.f, 0.2f);
    swat3_sa_add_cell(adj_sa, "b", (struct swat3_vec3){ 100, -10, 0 }, (struct swat3_vec3){ 200, 80, 100 }, 0.8f, 20.f, 0.2f);
    struct swat3_vec3 av[8] = {
      { 0.f, 1.f, 0.f }, { 100.f, 1.f, 0.f }, { 100.f, 1.f, 100.f }, { 0.f, 1.f, 100.f },
      { 100.f, 0.f, 0.f }, { 200.f, 0.f, 0.f }, { 200.f, 0.f, 100.f }, { 100.f, 0.f, 100.f }
    };
    uint32_t ai[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u };
    struct swat3_plane ap[2] = {
      { 0.f, 1.f, 0.f, 1.f },
      { 0.f, 1.f, 0.f, 0.f }
    };
    struct swat3_scn_poly apolys[2];
    memset(apolys, 0, sizeof apolys);
    apolys[0].num_verts = 4u; apolys[0].plane_idx = 0u; apolys[0].first_corner = 0u; apolys[0].cell_id = 0u;
    apolys[1].num_verts = 4u; apolys[1].plane_idx = 1u; apolys[1].first_corner = 4u; apolys[1].cell_id = 1u;
    struct swat3_scn ascn = {0};
    ascn.npolys = 2u; ascn.polys = apolys;
    ascn.nplanes = 2u; ascn.planes = ap;
    ascn.nverts = 8u; ascn.verts = av;
    ascn.ncorners = 8u; ascn.indices = ai;
    CHECK(swat3_sa_floor_cell_at(adj_sa, &ascn, 101.f, 1.f, 50.f) == 1);
    free(adj_sa);

    /* Unmapped adjacent edge-tolerance floor (y=60, 1" outside) must NOT override interior mapped floor (y=0) */
    struct swat3_sa_world *u_sa = calloc(1, sizeof *u_sa);
    CHECK(u_sa);
    swat3_sa_init(u_sa);
    swat3_sa_add_cell(u_sa, "lower", (struct swat3_vec3){ 0, -10, 0 }, (struct swat3_vec3){ 100, 40, 100 }, 0.8f, 20.f, 0.2f);
    swat3_sa_add_cell(u_sa, "upper", (struct swat3_vec3){ 0, 50, 0 }, (struct swat3_vec3){ 100, 120, 100 }, 0.8f, 20.f, 0.2f);
    struct swat3_vec3 uv[8] = {
      { 0.f, 0.f, 0.f }, { 100.f, 0.f, 0.f }, { 100.f, 0.f, 100.f }, { 0.f, 0.f, 100.f },
      { 51.f, 60.f, 0.f }, { 150.f, 60.f, 0.f }, { 150.f, 60.f, 100.f }, { 51.f, 60.f, 100.f }
    };
    struct swat3_plane up[2] = {
      { 0.f, 1.f, 0.f, 0.f },
      { 0.f, 1.f, 0.f, 60.f }
    };
    struct swat3_scn_poly upolys[2];
    memset(upolys, 0, sizeof upolys);
    upolys[0].num_verts = 4u; upolys[0].plane_idx = 0u; upolys[0].first_corner = 0u; upolys[0].cell_id = 0u;
    upolys[1].num_verts = 4u; upolys[1].plane_idx = 1u; upolys[1].first_corner = 4u; upolys[1].cell_id = 999u;
    struct swat3_scn uscn = {0};
    uscn.npolys = 2u; uscn.polys = upolys;
    uscn.nplanes = 2u; uscn.planes = up;
    uscn.nverts = 8u; uscn.verts = uv;
    uscn.ncorners = 8u; uscn.indices = ai;
    CHECK(swat3_sa_floor_cell_at(u_sa, &uscn, 50.f, 61.f, 50.f) == 0);
    CHECK(swat3_sa_floor_cell_at(u_sa, &uscn, 60.f, 61.f, 50.f) == 1);

    /* Unmapped floor 32 units above lower mapped floor still occludes lower storey cleanly */
    uv[4].y = 32.f; uv[5].y = 32.f; uv[6].y = 32.f; uv[7].y = 32.f;
    up[1].dist = 32.f;
    u_sa->cells[0].bmax.y = 25.f;
    u_sa->cells[0].center.y = 7.5f;
    u_sa->cells[1].bmin.y = 20.f; u_sa->cells[1].bmax.y = 80.f;
    u_sa->cells[1].center.y = 50.f;
    CHECK(swat3_sa_floor_cell_at(u_sa, &uscn, 60.f, 33.f, 50.f) == 1);

    /* Lower exact unmapped floor (y=0) must NOT hide higher edge unmapped floor (y=95) against near edge (y=40) */
    struct swat3_sa_world *u2_sa = calloc(1, sizeof *u2_sa);
    CHECK(u2_sa);
    swat3_sa_init(u2_sa);
    swat3_sa_add_cell(u2_sa, "lower_mapped", (struct swat3_vec3){ 0, 20, 0 }, (struct swat3_vec3){ 100, 60, 100 }, 0.8f, 20.f, 0.2f);
    swat3_sa_add_cell(u2_sa, "upper_unm", (struct swat3_vec3){ 0, 80, 0 }, (struct swat3_vec3){ 100, 140, 100 }, 0.8f, 20.f, 0.2f);
    struct swat3_vec3 u2v[12] = {
      { 0.f, 0.f, 0.f }, { 100.f, 0.f, 0.f }, { 100.f, 0.f, 100.f }, { 0.f, 0.f, 100.f },
      { 0.f, 40.f, 0.f }, { 49.f, 40.f, 0.f }, { 49.f, 40.f, 100.f }, { 0.f, 40.f, 100.f },
      { 51.f, 95.f, 0.f }, { 100.f, 95.f, 0.f }, { 100.f, 95.f, 100.f }, { 51.f, 95.f, 100.f }
    };
    struct swat3_plane u2p[3] = {
      { 0.f, 1.f, 0.f, 0.f },
      { 0.f, 1.f, 0.f, 40.f },
      { 0.f, 1.f, 0.f, 95.f }
    };
    uint32_t u2i[12] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u };
    struct swat3_scn_poly u2polys[3];
    memset(u2polys, 0, sizeof u2polys);
    u2polys[0].num_verts = 4u; u2polys[0].plane_idx = 0u; u2polys[0].first_corner = 0u; u2polys[0].cell_id = 999u;
    u2polys[1].num_verts = 4u; u2polys[1].plane_idx = 1u; u2polys[1].first_corner = 4u; u2polys[1].cell_id = 0u;
    u2polys[2].num_verts = 4u; u2polys[2].plane_idx = 2u; u2polys[2].first_corner = 8u; u2polys[2].cell_id = 999u;
    struct swat3_scn u2scn = {0};
    u2scn.npolys = 3u; u2scn.polys = u2polys;
    u2scn.nplanes = 3u; u2scn.planes = u2p;
    u2scn.nverts = 12u; u2scn.verts = u2v;
    u2scn.ncorners = 12u; u2scn.indices = u2i;
    CHECK(swat3_sa_floor_cell_at(u2_sa, &u2scn, 50.f, 100.f, 50.f) == 1);

    /* Reserved cell_index="65535" (SWAT3_BSP_NO_INDEX) falls back to positional slot ID cleanly */
    struct swat3_scn_kv rkv[4] = {
      { .key = "classname", .val = "cell", .key_len = 9u, .val_len = 4u },
      { .key = "targetname", .val = "res_room", .key_len = 10u, .val_len = 8u },
      { .key = "origin", .val = "0 0 0", .key_len = 6u, .val_len = 5u },
      { .key = "cell_index", .val = "65535", .key_len = 10u, .val_len = 5u }
    };
    struct swat3_scn_entity rent = { .model_idx = -1, .nkv = 4u, .kv = rkv };
    struct swat3_scn rscn = {0};
    rscn.nentities = 1u; rscn.entities = &rent;
    swat3_sa_build_from_scn(u2_sa, &rscn);
    CHECK(u2_sa->ncells == 1 && u2_sa->cells[0].cell_index == 0);
    free(u2_sa);

    /* Explicit cell_index on one room must not disable positional IDs on unindexed rooms,
     * nor collide when an explicit cell_index claims another room's positional slot;
     * and exact polygon edges (x=100) must match interior priority against lower overlap */
    struct swat3_scn_kv bkv0[4] = {
      { .key = "classname", .val = "cell", .key_len = 9u, .val_len = 4u },
      { .key = "targetname", .val = "room_explicit", .key_len = 10u, .val_len = 13u },
      { .key = "origin", .val = "0 0 0", .key_len = 6u, .val_len = 5u },
      { .key = "cell_index", .val = "0", .key_len = 10u, .val_len = 1u }
    };
    struct swat3_scn_kv bkv1[3] = {
      { .key = "classname", .val = "cell", .key_len = 9u, .val_len = 4u },
      { .key = "targetname", .val = "room_unidx", .key_len = 10u, .val_len = 10u },
      { .key = "origin", .val = "500 0 0", .key_len = 6u, .val_len = 7u }
    };
    struct swat3_scn_kv bkv2[4] = {
      { .key = "classname", .val = "cell", .key_len = 9u, .val_len = 4u },
      { .key = "targetname", .val = "room_bad", .key_len = 10u, .val_len = 8u },
      { .key = "origin", .val = "1000 0 0", .key_len = 6u, .val_len = 8u },
      { .key = "cell_index", .val = "bad", .key_len = 10u, .val_len = 3u }
    };
    struct swat3_scn_entity bents[3] = {
      { .model_idx = -1, .nkv = 4u, .kv = bkv0 },
      { .model_idx = -1, .nkv = 3u, .kv = bkv1 },
      { .model_idx = -1, .nkv = 4u, .kv = bkv2 }
    };
    struct swat3_vec3 bv[12] = {
      { 450.f, 0.f, -50.f }, { 550.f, 0.f, -50.f }, { 550.f, 0.f, 50.f }, { 450.f, 0.f, 50.f },
      { 0.f, 10.f, 0.f }, { 100.f, 10.f, 0.f }, { 100.f, 10.f, 100.f }, { 0.f, 10.f, 100.f },
      { 0.f, 0.f, 0.f }, { 200.f, 0.f, 0.f }, { 200.f, 0.f, 100.f }, { 0.f, 0.f, 100.f }
    };
    uint32_t bi[12] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u };
    struct swat3_plane bp[3] = {
      { 0.f, 1.f, 0.f, 0.f },
      { 0.f, 1.f, 0.f, 10.f },
      { 0.f, 1.f, 0.f, 0.f }
    };
    struct swat3_scn_poly bpolys[3];
    memset(bpolys, 0, sizeof bpolys);
    bpolys[0].num_verts = 4u; bpolys[0].plane_idx = 0u; bpolys[0].first_corner = 0u; bpolys[0].cell_id = 1u;
    bpolys[1].num_verts = 4u; bpolys[1].plane_idx = 1u; bpolys[1].first_corner = 4u; bpolys[1].cell_id = 2u;
    bpolys[2].num_verts = 4u; bpolys[2].plane_idx = 2u; bpolys[2].first_corner = 8u; bpolys[2].cell_id = 0u;
    struct swat3_scn bscn = {0};
    bscn.nentities = 3u; bscn.entities = bents;
    bscn.npolys = 3u; bscn.polys = bpolys;
    bscn.nplanes = 3u; bscn.planes = bp;
    bscn.nverts = 12u; bscn.verts = bv;
    bscn.ncorners = 12u; bscn.indices = bi;
    struct swat3_sa_world *b_sa = calloc(1, sizeof *b_sa);
    CHECK(b_sa);
    swat3_sa_build_from_scn(b_sa, &bscn);
    CHECK(b_sa->ncells == 3 && b_sa->cells[0].cell_index == 0 &&
          b_sa->cells[1].cell_index == 1 && b_sa->cells[2].cell_index == 2);
    CHECK(swat3_sa_floor_cell_at(b_sa, &bscn, 500.f, 40.f, 0.f) == 1);
    /* Boundary edge x=100 (upper y=10, poly 1) must beat lower overlapping floor (y=0, poly 2) */
    CHECK(swat3_sa_floor_cell_at(b_sa, &bscn, 100.f, 10.f, 50.f) == 2);
    CHECK(swat3_sa_floor_cell_at(b_sa, &bscn, 0.f, 10.f, 50.f) == 2);
    CHECK(swat3_sa_floor_cell_at(b_sa, &bscn, 50.f, 10.f, 100.f) == 2);
    /* Post-build add_cell avoids aliasing claimed explicit cell_index yet assigns free cell_index */
    CHECK(swat3_sa_floor_cell_at(b_sa, &bscn, NAN, 10.f, 50.f) == -1);
    struct swat3_scn_kv ckv[4] = {
      { .key = "classname", .val = "cell", .key_len = 9u, .val_len = 4u },
      { .key = "targetname", .val = "claim3", .key_len = 10u, .val_len = 6u },
      { .key = "origin", .val = "0 0 0", .key_len = 6u, .val_len = 5u },
      { .key = "cell_index", .val = "3", .key_len = 10u, .val_len = 1u }
    };
    struct swat3_scn_entity cents[3] = {
      { .model_idx = -1, .nkv = 4u, .kv = ckv },
      { .model_idx = -1, .nkv = 3u, .kv = bkv1 },
      { .model_idx = -1, .nkv = 3u, .kv = bkv1 }
    };
    struct swat3_scn cscn = {0};
    cscn.nentities = 3u; cscn.entities = cents;
    struct swat3_sa_world *c_add_sa = calloc(1, sizeof *c_add_sa);
    CHECK(c_add_sa);
    swat3_sa_build_from_scn(c_add_sa, &cscn);
    int col_slot = swat3_sa_add_cell(c_add_sa, "clash3",
                                     (struct swat3_vec3){ 2000, 0, 2000 },
                                     (struct swat3_vec3){ 2100, 100, 2100 },
                                     0.5f, 20.f, 0.2f);
    CHECK(col_slot == 3 && c_add_sa->cells[col_slot].cell_index == -1);
    int free_slot = swat3_sa_add_cell(c_add_sa, "free4",
                                      (struct swat3_vec3){ 2200, 0, 2200 },
                                      (struct swat3_vec3){ 2300, 100, 2300 },
                                      0.5f, 20.f, 0.2f);
    CHECK(free_slot == 4 && c_add_sa->cells[free_slot].cell_index == 4);
    free(c_add_sa);
    CHECK(swat3_sa_floor_cell_at(b_sa, &bscn, 500.f, 40.f, 0.f) == 1);
    free(b_sa);

    /* Unmapped step floor at y=5 blocks higher mapped step at y=12 (y_ref=0) */
    struct swat3_sa_world *stepu_sa = calloc(1, sizeof *stepu_sa);
    CHECK(stepu_sa);
    swat3_sa_init(stepu_sa);
    swat3_sa_add_cell(stepu_sa, "unm_cell", (struct swat3_vec3){ 0, -10, 0 }, (struct swat3_vec3){ 100, 80, 100 }, 0.8f, 20.f, 0.2f);
    swat3_sa_add_cell(stepu_sa, "map_step", (struct swat3_vec3){ 0, 90, 0 }, (struct swat3_vec3){ 100, 180, 100 }, 0.8f, 20.f, 0.2f);
    struct swat3_vec3 su_v[8] = {
      { 0.f, 5.f, 0.f }, { 100.f, 5.f, 0.f }, { 100.f, 5.f, 100.f }, { 0.f, 5.f, 100.f },
      { 0.f, 12.f, 0.f }, { 100.f, 12.f, 0.f }, { 100.f, 12.f, 100.f }, { 0.f, 12.f, 100.f }
    };
    struct swat3_plane su_p[2] = {
      { 0.f, 1.f, 0.f, 5.f },
      { 0.f, 1.f, 0.f, 12.f }
    };
    struct swat3_scn_poly su_polys[2];
    memset(su_polys, 0, sizeof su_polys);
    su_polys[0].num_verts = 4u; su_polys[0].plane_idx = 0u; su_polys[0].first_corner = 0u; su_polys[0].cell_id = 999u;
    su_polys[1].num_verts = 4u; su_polys[1].plane_idx = 1u; su_polys[1].first_corner = 4u; su_polys[1].cell_id = 1u;
    struct swat3_scn su_scn = {0};
    su_scn.npolys = 2u; su_scn.polys = su_polys;
    su_scn.nplanes = 2u; su_scn.planes = su_p;
    su_scn.nverts = 8u; su_scn.verts = su_v;
    su_scn.ncorners = 8u; su_scn.indices = ai;
    CHECK(swat3_sa_floor_cell_at(stepu_sa, &su_scn, 50.f, 0.f, 50.f) == 0);
    free(stepu_sa);
    free(u_sa);

    /* Mixed map where cell 1 claims cell_index="0" must leave cell 0 unmapped (-1) not steal 0,
     * while cell 2 still gets its positional slot 2 */
    struct swat3_scn_entity ments[3] = {
      { .model_idx = -1, .nkv = 3u, .kv = bkv1 },
      { .model_idx = -1, .nkv = 4u, .kv = bkv0 },
      { .model_idx = -1, .nkv = 3u, .kv = bkv1 }
    };
    struct swat3_scn mscn = {0};
    mscn.nentities = 3u; mscn.entities = ments;
    struct swat3_sa_world m_sa;
    swat3_sa_build_from_scn(&m_sa, &mscn);
    CHECK(m_sa.ncells == 3 && m_sa.cells[0].cell_index == -1 &&
          m_sa.cells[1].cell_index == 0 && m_sa.cells[2].cell_index == 2);

    /* Exact interior hit in step (y=+8) or deep (y=-80) floor must beat near-below edge tolerance (y=0) */
    struct swat3_scn_kv ekv0[2] = {
      { .key = "classname", .val = "cell", .key_len = 9u, .val_len = 4u },
      { .key = "targetname", .val = "edge_near", .key_len = 10u, .val_len = 9u }
    };
    struct swat3_scn_kv ekv1[2] = {
      { .key = "classname", .val = "cell", .key_len = 9u, .val_len = 4u },
      { .key = "targetname", .val = "exact_other", .key_len = 10u, .val_len = 11u }
    };
    struct swat3_scn_entity eents[2] = {
      { .model_idx = -1, .nkv = 2u, .kv = ekv0 },
      { .model_idx = -1, .nkv = 2u, .kv = ekv1 }
    };
    struct swat3_vec3 sv[8] = {
      { 0.f, 0.f, 0.f }, { 100.f, 0.f, 0.f }, { 100.f, 0.f, 100.f }, { 0.f, 0.f, 100.f },
      { 100.f, 8.f, 0.f }, { 200.f, 8.f, 0.f }, { 200.f, 8.f, 100.f }, { 100.f, 8.f, 100.f }
    };
    struct swat3_plane sp[2] = {
      { 0.f, 1.f, 0.f, 0.f },
      { 0.f, 1.f, 0.f, 8.f }
    };
    struct swat3_scn_poly sp_polys[2];
    memset(sp_polys, 0, sizeof sp_polys);
    sp_polys[0].num_verts = 4u; sp_polys[0].plane_idx = 0u; sp_polys[0].first_corner = 0u; sp_polys[0].cell_id = 0u;
    sp_polys[1].num_verts = 4u; sp_polys[1].plane_idx = 1u; sp_polys[1].first_corner = 4u; sp_polys[1].cell_id = 1u;
    struct swat3_scn step_scn = {0};
    step_scn.nentities = 2u; step_scn.entities = eents;
    step_scn.npolys = 2u; step_scn.polys = sp_polys;
    step_scn.nplanes = 2u; step_scn.planes = sp;
    step_scn.nverts = 8u; step_scn.verts = sv;
    step_scn.ncorners = 8u; step_scn.indices = ai;
    swat3_sa_build_from_scn(&m_sa, &step_scn);
    CHECK(swat3_sa_floor_cell_at(&m_sa, &step_scn, 101.f, 0.f, 50.f) == 1);

    sv[4].y = -80.f; sv[5].y = -80.f; sv[6].y = -80.f; sv[7].y = -80.f;
    sp[1].dist = -80.f;
    swat3_sa_build_from_scn(&m_sa, &step_scn);
    CHECK(swat3_sa_floor_cell_at(&m_sa, &step_scn, 101.f, 0.f, 50.f) == 1);

    /* Malformed optional localization (data/strings.dat & modstrings.dat) must not reject valid mission */
    char mroot[256], mdat[300], m_mc[340], m_str[340], m_modstr[340];
    snprintf(mroot, sizeof mroot, "%s/swat3-badstr-XXXXXX", get_tmp_root());
    CHECK(mkdtemp(mroot) != NULL);
    snprintf(mdat, sizeof mdat, "%s/data", mroot);
    CHECK(mkdir(mdat, 0700) == 0);
    snprintf(m_mc, sizeof m_mc, "%s/missioncharacters.dat", mdat);
    snprintf(m_str, sizeof m_str, "%s/strings.dat", mdat);
    snprintf(m_modstr, sizeof m_modstr, "%s/modstrings.dat", mroot);
    CHECK(write_str_excl(m_mc,
        "Characters\n{\nTEST_SUS 1 1 1 1 1 default default $TEST_SUS_NAME\n}\n") == 0);
    CHECK(write_str_excl(m_str, "Strings\n{\nBROKEN_UNCLOSED") == 0);
    CHECK(write_str_excl(m_modstr, "Strings\n{\nBROKEN_MOD") == 0);
    struct swat3_vfs *mv = swat3_vfs_create();
    struct swat3_roster_catalog mcat = {0};
    struct swat3_roster_catalog mstaged = {0};
    CHECK(mv && swat3_vfs_mount_dir(mv, mroot) == 0);
    CHECK(swat3_roster_load(&mcat, NULL) == 0);
    CHECK(swat3_roster_stage_mission_ex(&mcat, mv, "badloc", 1, &mstaged) == 0);
    swat3_roster_commit_staged_mission(&mcat, &mstaged);
    int ts_idx = swat3_roster_find_char(&mcat, "TEST_SUS");
    CHECK(ts_idx >= 0 && strcmp(mcat.chars[ts_idx].display_name, "TEST_SUS_NAME") == 0);
    swat3_roster_free(&mstaged);
    swat3_roster_free(&mcat);
    swat3_vfs_destroy(mv);
    unlink(m_mc);
    unlink(m_str);
    unlink(m_modstr);

    /* Legacy-compatible signature ignores bytes past the 46-char $KEY prefix while resolving full key */
    CHECK(write_str_excl(m_mc,
        "Characters\n{\nK1 1 1 1 1 1 default default $CHAR_NAME_123456789012345678901234567890123456_A\n}\n") == 0);
    CHECK(write_str_excl(m_str,
        "Strings\n{\nCHAR_NAME_123456789012345678901234567890123456_A FullKeyAlpha\n"
        "CHAR_NAME_123456789012345678901234567890123456_B FullKeyBeta\n}\n") == 0);
    struct swat3_vfs *kv1 = swat3_vfs_create();
    struct swat3_roster_catalog kc1 = {0}, ks1 = {0};
    CHECK(kv1 && swat3_vfs_mount_dir(kv1, mroot) == 0 && swat3_roster_load(&kc1, NULL) == 0);
    CHECK(swat3_roster_stage_mission_ex(&kc1, kv1, "lk1", 1, &ks1) == 0);
    swat3_roster_commit_staged_mission(&kc1, &ks1);
    int k1i = swat3_roster_find_char(&kc1, "K1");
    CHECK(k1i >= 0 && strcmp(kc1.chars[k1i].display_name, "FullKeyAlpha") == 0);
    uint64_t msig_a = kc1.mission_signature;
    swat3_roster_free(&ks1);
    swat3_vfs_destroy(kv1);

    unlink(m_mc);
    CHECK(write_str_excl(m_mc,
        "Characters\n{\nK1 1 1 1 1 1 default default $CHAR_NAME_123456789012345678901234567890123456_B\n}\n") == 0);
    struct swat3_vfs *kv2 = swat3_vfs_create();
    struct swat3_roster_catalog kc2 = {0}, ks2 = {0};
    CHECK(kv2 && swat3_vfs_mount_dir(kv2, mroot) == 0 && swat3_roster_load(&kc2, NULL) == 0);
    CHECK(swat3_roster_stage_mission_ex(&kc2, kv2, "lk2", 1, &ks2) == 0);
    swat3_roster_commit_staged_mission(&kc2, &ks2);
    int k2i = swat3_roster_find_char(&kc2, "K1");
    CHECK(k2i >= 0 && strcmp(kc2.chars[k2i].display_name, "FullKeyBeta") == 0);
    CHECK(kc2.mission_signature == msig_a);
    swat3_roster_free(&ks2);
    swat3_roster_free(&kc1);
    swat3_roster_free(&kc2);
    swat3_vfs_destroy(kv2);

    unlink(m_mc);
    unlink(m_str);

    /* Camo $KEY localization resolves display name while keeping locale-independent compatibility signature */
    char msw[320], msd[340], msg[360], mcamo[380], mstr_g[380];
    snprintf(msw, sizeof msw, "%s/swatdata", mroot);
    snprintf(msd, sizeof msd, "%s/data", msw);
    snprintf(msg, sizeof msg, "%s/global", msd);
    snprintf(mcamo, sizeof mcamo, "%s/camo.dat", msg);
    snprintf(mstr_g, sizeof mstr_g, "%s/strings.dat", mroot);
    CHECK(mkdir(msw, 0700) == 0 && mkdir(msd, 0700) == 0 && mkdir(msg, 0700) == 0);
    CHECK(write_str_excl(mcamo,
        "Camos\n{\ncw 1 cb.bmp $CAMO_SIG_TEST_KEY\n}\n") == 0);
    CHECK(write_str_excl(mstr_g, "Strings\n{\nCAMO_SIG_TEST_KEY Localized Camo A\n}\n") == 0);
    struct swat3_vfs *cv1 = swat3_vfs_create();
    struct swat3_roster_catalog ccat1 = {0};
    CHECK(cv1 && swat3_vfs_mount_dir(cv1, mroot) == 0 && swat3_roster_load(&ccat1, cv1) == 0);
    int ci1 = swat3_roster_find_camo(&ccat1, "cw");
    CHECK(ci1 >= 0 && strcmp(ccat1.camos[ci1].name, "Localized Camo A") == 0 &&
          ccat1.camos[ci1].compat_untrimmed_literal == 0);
    uint64_t csig_ws = ccat1.signature;
    swat3_roster_free(&ccat1);
    swat3_vfs_destroy(cv1);

    unlink(mstr_g);
    CHECK(write_str_excl(mstr_g, "Strings\n{\nCAMO_SIG_TEST_KEY Localized Camo B\n}\n") == 0);
    struct swat3_vfs *cv2 = swat3_vfs_create();
    struct swat3_roster_catalog ccat2 = {0};
    CHECK(cv2 && swat3_vfs_mount_dir(cv2, mroot) == 0 && swat3_roster_load(&ccat2, cv2) == 0);
    int ci2 = swat3_roster_find_camo(&ccat2, "cw");
    CHECK(ci2 >= 0 && strcmp(ccat2.camos[ci2].name, "Localized Camo B") == 0 &&
          ccat2.signature == csig_ws);
    swat3_roster_free(&ccat2);
    swat3_vfs_destroy(cv2);
    unlink(mcamo);
    unlink(mstr_g);
    rmdir(msg);
    rmdir(msd);
    rmdir(msw);

    rmdir(mdat);
    rmdir(mroot);
  }

  /* E. Asset-free tactical gameplay checks: CS gas immunity, two-weapon evidence drop,
   *    friendly armed security AI vs hostile suspect, RoE penalty & shout compliance,
   *    and holstered UI rendering with CIVILIAN role (no out-of-bounds anim read). */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(sim->nnpcs == 4); /* Red1, Blue1, suspect[2], hostage[3] */
  sim->player.pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;
  sim->npcs[0].pos = (struct swat3_vec3){ -60.f, 0.f, -20.f };
  sim->npcs[1].pos = (struct swat3_vec3){ -60.f, 0.f, 20.f };

  /* Setup npcs[2] = gas-immune two-weapon sniper at (2800, 0, 0) (> 2400" base trace limit) */
  struct swat3_npc *sn = &sim->npcs[2];
  sn->pos = (struct swat3_vec3){ 2800.f, 0.f, 0.f };
  sn->yaw_rad = 3.1415926f;
  sn->health = 100;
  sn->morale = 0.90f;
  sn->gas_immune = 1u;
  sn->primary_wpn = w_win70;
  sn->secondary_wpn = w_1911;
  sn->primary_ammo = 3u;
  sn->secondary_ammo = 8u;
  sn->armed = 1;
  sn->state = SWAT3_NPC_IDLE;

  /* Add an active CS gas cloud over sniper & non-immune civ */
  sim->ngas_clouds = 1;
  sim->gas_clouds[0].active = 1;
  sim->gas_clouds[0].pos = sn->pos;
  sim->gas_clouds[0].radius = 128.f;
  sim->gas_clouds[0].ticks_left = 30;
  sim->npcs[3].gas_immune = 0u;
  sim->npcs[3].pos = (struct swat3_vec3){ 2820.f, 0.f, 0.f };

  struct swat3_input_state idle_in;
  memset(&idle_in, 0, sizeof idle_in);
  /* Scoped WIN70 sniper must spot & hit player beyond 2400" while remaining gas-immune */
  for (int t = 0; t < 15; t++)
    swat3_sim_step(sim, &idle_in);
  CHECK(sn->inj.gas_ticks == 0 && sim->npcs[3].inj.gas_ticks > 0);
  CHECK(sn->state == SWAT3_NPC_ENGAGING && sim->player.health < 100);

  /* Two-weapon evidence drop even after ammo depletion clears armed (and idempotent repeat) */
  sn->primary_ammo = 0u;
  sn->secondary_ammo = 0u;
  sn->armed = 0;
  size_t drops_before = sim->ndrops;
  swat3_sim_drop_npc_weapons(sim, sn);
  CHECK(sim->ndrops == drops_before + 2u && !sn->armed);
  swat3_sim_drop_npc_weapons(sim, sn);
  CHECK(sim->ndrops == drops_before + 2u);

  /* Drop saturation preserves rejected weapon slot and armed flag */
  sim->ndrops = SWAT3_MAX_DROPS - 1u;
  sn->armed = 1;
  sn->primary_wpn = sim->weapons.primary;
  sn->secondary_wpn = sim->weapons.sidearm;
  sn->primary_ammo = 5u;
  sn->secondary_ammo = 7u;
  swat3_sim_drop_npc_weapons(sim, sn);
  CHECK(sim->ndrops == SWAT3_MAX_DROPS &&
        sn->primary_wpn == SWAT3_NO_WEAPON && sn->primary_ammo == 0u &&
        sn->secondary_wpn == sim->weapons.sidearm && sn->secondary_ammo == 7u &&
        sn->armed == 1);

  /* Add friendly security guard (npcs[4]) & hostile suspect (npcs[5]) in fresh line */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  sim->player.pos = (struct swat3_vec3){ -900.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.f;
  sim->npcs[0].pos = (struct swat3_vec3){ -940.f, 0.f, -20.f };
  sim->npcs[1].pos = (struct swat3_vec3){ -940.f, 0.f, 20.f };
  /* Put hostage far away so hostage != blocking LOF, add friendly guard + nearby hostile */
  sim->npcs[3].role = SWAT3_ROLE_CIVILIAN;
  sim->npcs[3].spawn_flags = 128u;
  sim->npcs[3].pos = (struct swat3_vec3){ 400.f, 0.f, 400.f };
  sim->npcs[2].pos = (struct swat3_vec3){ 180.f, 0.f, 0.f }; /* hostile suspect */
  sim->npcs[2].morale = 0.90f;
  sim->score.suspects_total = 1;
  sim->score.hostages_total = 0;
  sim->score.civilians_total = 1;

  struct swat3_npc *fg = &sim->npcs[sim->nnpcs++];
  memset(fg, 0, sizeof *fg);
  fg->active = 1;
  fg->role = SWAT3_ROLE_SUSPECT;
  fg->friendly = 1u;
  fg->state = SWAT3_NPC_IDLE;
  fg->pos = (struct swat3_vec3){ 40.f, 0.f, 60.f };
  fg->yaw_rad = 0.f;
  fg->health = 100;
  fg->morale = 0.70f;
  fg->armed = 1;
  fg->primary_wpn = sim->weapons.suspect;
  fg->primary_ammo = 15u;

  /* 1) Friendly guard engages hostile suspect, NOT player; SWAT officer does NOT shoot fg */
  for (int t = 0; t < 45; t++)
    swat3_sim_step(sim, &idle_in);
  CHECK(fg->state == SWAT3_NPC_ENGAGING || sim->npcs[2].health < 100);
  CHECK(sim->score.roe_penalties == 0);
  CHECK(sim->player.health == 100);

  /* 2) Hostile killing friendly guard does NOT set mission_failed */
  {
    int s_ammo = weapon_ammo_idx(sim, sim->weapons.suspect);
    int pre_roe = sim->score.roe_penalties;
    fg->health = 5;
    swat3_ballistics_apply_hit(sim, 2, (int)(fg - sim->npcs), s_ammo,
                               SWAT3_ZONE_HEAD, 100.f, 1.0f, fg->pos,
                               (struct swat3_vec3){ 0.f, 1.f, 0.f });
    CHECK(fg->state == SWAT3_NPC_INCAPACITATED);
    CHECK(sim->score.mission_failed == 0 && sim->score.roe_penalties == pre_roe);
  }

  /* 3) SWAT shooting friendly guard DOES charge RoE; SWAT shout makes friendly comply & drop */
  fg->state = SWAT3_NPC_IDLE;
  fg->health = 100;
  fg->armed = 1;
  fg->primary_ammo = 15u;
  {
    int p_ammo = weapon_ammo_idx(sim, sim->weapons.primary);
    int pre_roe = sim->score.roe_penalties;
    swat3_ballistics_apply_hit(sim, -1, (int)(fg - sim->npcs), p_ammo,
                               SWAT3_ZONE_CHEST, 80.f, 1.0f, fg->pos,
                               (struct swat3_vec3){ 0.f, 1.f, 0.f });
    CHECK(sim->score.roe_penalties >= pre_roe + 25);
  }
  sim->player.pos = (struct swat3_vec3){ fg->pos.x - 40.f, fg->pos.y, fg->pos.z };
  swat3_sim_shout_compliance(sim);
  CHECK(fg->state == SWAT3_NPC_SURRENDERING && !fg->armed);

  /* F. Render check with CIVILIAN role (no OOB character_anims[3] read), holstered idle,
   *    and failed scenario launch must NOT transition into IN_GAME. */
  {
    struct swat3_canvas cv;
    struct swat3_tex_cache tc;
    CHECK(sim->nscenario_defs > 0);
    struct swat3_ui *ui = calloc(1, sizeof *ui);
    CHECK(ui != NULL);
    int cv_ok = (swat3_canvas_init(&cv, 320, 240) == 0);
    if (!cv_ok) free(ui);
    CHECK(cv_ok);
    swat3_tex_cache_init(&tc, v);
    swat3_ui_init(ui);
    ui->screen = SWAT3_UI_IN_GAME;
    swat3_ui_render(ui, sim, NULL, &cv, &tc);

    char saved_vpath[96];
    snprintf(saved_vpath, sizeof saved_vpath, "%s", sim->scenario_defs[0].vpath);
    snprintf(sim->scenario_defs[0].vpath, sizeof sim->scenario_defs[0].vpath,
             "scenarios/does_not_exist.sse");
    ui->screen = SWAT3_UI_MISSION_SELECT;
    ui->scenario_cursor = 1;
    swat3_ui_render(ui, sim, NULL, &cv, &tc);
    int tapped = 0;
    for (int bi = 0; bi < ui->nbtns; bi++) {
      if (ui->btns[bi].id == 3) {
        swat3_ui_pointer_tap(ui, sim, NULL,
                             ((float)ui->btns[bi].x + (float)ui->btns[bi].w * 0.5f) / (float)cv.w,
                             ((float)ui->btns[bi].y + (float)ui->btns[bi].h * 0.5f) / (float)cv.h);
        tapped = 1;
        break;
      }
    }
    int ui_ok = (ui->screen == SWAT3_UI_MISSION_SELECT);
    snprintf(sim->scenario_defs[0].vpath, sizeof sim->scenario_defs[0].vpath, "%s", saved_vpath);
    free(ui);
    swat3_tex_cache_free(&tc);
    swat3_canvas_free(&cv);
    CHECK(tapped && ui_ok);
  }

  /* G. Round-3 review regressions: sparse entrypoints, terr_start precedence,
   *    finite suspect ammo on snapshot import, hostile-vs-guard LOF bystander guard,
   *    and armor/loose-VFS traversal rejection. */
  {
    CHECK(swat3_ballistics_load_mission_armor(&sim->ballistics, v, "testentry", "../agt", 1) < 0);
    CHECK(swat3_ballistics_load_mission_armor(&sim->ballistics, v, "testentry", "a/b", 1) < 0);
    CHECK(swat3_ballistics_load_mission_armor(&sim->ballistics, v, "testentry", "a\\b", 1) < 0);

    /* Finite suspect ammo invariant on snapshot import */
    CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
    CHECK(sim->nnpcs >= 4);
    sim->npcs[2].armed = 1;
    sim->npcs[2].primary_wpn = SWAT3_NO_WEAPON;
    sim->npcs[2].secondary_wpn = SWAT3_NO_WEAPON;
    sim->npcs[2].primary_ammo = 0;
    sim->npcs[2].secondary_ammo = 0;
    swat3_sim_export_snapshot(sim, snap);
    CHECK(swat3_sim_import_snapshot(sim, snap) == 0);
    CHECK(sim->npcs[2].primary_wpn == sim->weapons.suspect &&
          sim->npcs[2].primary_ammo > 0u);
    sim->npcs[2].armed = 1;
    sim->npcs[2].primary_ammo = 0;
    sim->npcs[2].secondary_ammo = 0;
    swat3_sim_export_snapshot(sim, snap);
    CHECK(swat3_sim_import_snapshot(sim, snap) == 0);
    CHECK(sim->npcs[2].armed == 0);

    /* Hostile suspect does not engage friendly guard through a civilian/bystander */
    CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
    sim->player.pos = (struct swat3_vec3){ -1000.f, 0.f, 0.f };
    sim->npcs[0].pos = (struct swat3_vec3){ -1040.f, 0.f, -20.f };
    sim->npcs[1].pos = (struct swat3_vec3){ -1040.f, 0.f, 20.f };
    sim->npcs[2].pos = (struct swat3_vec3){ 0.f, 0.f, 0.f };
    sim->npcs[2].yaw_rad = 3.14159f;
    sim->npcs[2].morale = 0.90f;
    sim->npcs[3].pos = (struct swat3_vec3){ 100.f, 0.f, 0.f }; /* bystander between hostile & guard */
    struct swat3_npc *g2 = &sim->npcs[sim->nnpcs++];
    memset(g2, 0, sizeof *g2);
    g2->active = 1;
    g2->role = SWAT3_ROLE_SUSPECT;
    g2->friendly = 1u;
    g2->state = SWAT3_NPC_IDLE;
    g2->pos = (struct swat3_vec3){ 220.f, 0.f, 0.f };
    g2->health = 100;
    g2->armed = 1;
    g2->primary_wpn = sim->weapons.suspect;
    g2->primary_ammo = 10u;
    struct swat3_input_state z_in;
    memset(&z_in, 0, sizeof z_in);
    for (int t = 0; t < 10; t++)
      swat3_sim_step(sim, &z_in);
    CHECK(g2->health == 100);

    /* Sparse entrypoint ports {0, 2} + terr_start EntryPort precedence over later EntryPort=0 */
    char sroot[256], d_swat[300], d_data[320], d_glob[340], d_mis[300];
    snprintf(sroot, sizeof sroot, "%s/swat3-ep-XXXXXX", get_tmp_root());
    CHECK(mkdtemp(sroot) != NULL);
    snprintf(d_swat, sizeof d_swat, "%s/swatdata", sroot);
    snprintf(d_data, sizeof d_data, "%s/data", d_swat);
    snprintf(d_glob, sizeof d_glob, "%s/global", d_data);
    snprintf(d_mis, sizeof d_mis, "%s/missions", sroot);
    CHECK(mkdir(d_swat, 0700) == 0 && mkdir(d_data, 0700) == 0 &&
          mkdir(d_glob, 0700) == 0 && mkdir(d_mis, 0700) == 0);
    char p_maps[384], p_mzip[384], p_mscn[384];
    snprintf(p_maps, sizeof p_maps, "%s/maps.dat", d_glob);
    snprintf(p_mzip, sizeof p_mzip, "%s/missiona.scn", sroot);
    snprintf(p_mscn, sizeof p_mscn, "%s/MissionA.zip", d_mis);
    const char *maps_txt =
        "Maps\n{\n"
        "MissionA 0 1 0 missiona.scn 0 0 0 0 SparseMap SparseMap\n"
        "}\n"
        "MapLoadData\n{\n"
        "MissionA 0 0 0 0 0 0 0\n"
        "MissionA 2 0 0 0 0 0 0\n"
        "}\n";
    CHECK(write_bytes_excl(p_maps, (const uint8_t *)maps_txt, strlen(maps_txt)) == 0);
    CHECK(write_bytes_excl(p_mscn, (const uint8_t *)"", 0) == 0); /* harmless zero-entry stub skipped/overridden */
    struct scn_ent_spec sp_ents[] = {
      { 0, 1, { {"classname", "worldspawn"} } },
      { -1, 4, { {"classname", "swt_start"}, {"Origin", "10 0 10"}, {"EntryPort", "0"}, {"Position", "0"} } },
      { -1, 4, { {"classname", "swt_start"}, {"Origin", "700 0 700"}, {"EntryPort", "2"}, {"Position", "0"} } },
      { -1, 4, { {"classname", "swt_start"}, {"Origin", "550 0 550"}, {"EntryPort", "2"}, {"Position", "12"} } },
      { -1, 4, { {"classname", "swt_start"}, {"Origin", "50 0 50"}, {"EntryPort", "0"}, {"Position", "12"} } }
    };
    size_t sp_len = build_test_scn(scn_buf, sizeof scn_buf, 11u,
                                   sp_ents, (uint32_t)(sizeof sp_ents / sizeof sp_ents[0]));
    CHECK(sp_len > 0 && write_bytes_excl(p_mzip, scn_buf, sp_len) == 0);
    struct swat3_vfs *sv = swat3_vfs_create();
    struct swat3_sim *ssim = calloc(1, sizeof *ssim);
    CHECK(sv && ssim && swat3_vfs_mount_dir(sv, sroot) == 0);
    CHECK(swat3_sim_init(ssim, sv) == 0);
    CHECK(ssim->nmissions == 1 && ssim->missions[0].nentrypoints == 2);
    CHECK(ssim->missions[0].entrypoints[0].port == 0 &&
          ssim->missions[0].entrypoints[1].port == 2);
    CHECK(swat3_sim_load_mission_ex(ssim, "MissionA", 1, 1u) == 0);
    CHECK(fabsf(ssim->player.pos.x - 700.f) < 1.f);
    CHECK(ssim->nterr_starts == 1 && fabsf(ssim->terr_starts[0].x - 550.f) < 1.f);
    swat3_sim_shutdown(ssim);
    free(ssim);
    swat3_vfs_destroy(sv);
    unlink(p_maps); unlink(p_mzip); unlink(p_mscn);
    rmdir(d_mis); rmdir(d_glob); rmdir(d_data); rmdir(d_swat); rmdir(sroot);
  }

  free(snap);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);

  unlink(p_guns); unlink(p_mc); unlink(p_str); unlink(p_arm);
  unlink(p_scn_e); unlink(p_scn_empty); unlink(p_sse);
  rmdir(d_tex); rmdir(d_dat); rmdir(d_scen); rmdir(root);
  return 0;
}

static int find_door_by_target(const struct swat3_sim *sim, const char *tn)
{
  for (size_t di = 0; di < sim->ndoors; di++) {
    int ei = sim->door_ent_idx[di];
    if (ei < 0 || (uint32_t)ei >= sim->scn.nentities)
      continue;
    const char *v = swat3_scn_ent_get(&sim->scn.entities[ei], "TargetName");
    if (v && sp_ieq(v, tn))
      return (int)di;
  }
  return -1;
}

static int test_shoothouse_synthetic(void)
{
  char root[256], d_swat[300], d_dat[320], d_glob[340];
  snprintf(root, sizeof root, "%s/swat3-sh-XXXXXX", get_tmp_root());
  CHECK(mkdtemp(root) != NULL);
  snprintf(d_swat, sizeof d_swat, "%s/swatdata", root);
  snprintf(d_dat, sizeof d_dat, "%s/data", d_swat);
  snprintf(d_glob, sizeof d_glob, "%s/global", d_dat);
  CHECK(mkdir(d_swat, 0700) == 0 && mkdir(d_dat, 0700) == 0 && mkdir(d_glob, 0700) == 0);

  char p_maps[384], p_str[384], p_scn[384];
  snprintf(p_maps, sizeof p_maps, "%s/maps.dat", d_glob);
  snprintf(p_str, sizeof p_str, "%s/strings.dat", d_swat);
  snprintf(p_scn, sizeof p_scn, "%s/missionw.scn", root);

  const char *maps_txt =
      "Maps\n{\n"
      "MissionW 0 1 0 missionw.scn 0 0 0 0 ShootHouse Training\n"
      "}\n"
      "MapLoadData\n{\n"
      "MissionW 0 0 0 0 0 0 0\n"
      "}\n";
  const char *str_txt =
      "Strings\n{\n"
      "W_TRIG_TEST Stealth Hint Text\n"
      "W_TRIG_DYN Dynamic Hint Text\n"
      "}\n";
  CHECK(write_str_excl(p_maps, maps_txt) == 0);
  CHECK(write_str_excl(p_str, str_txt) == 0);

  struct scn_submodel_spec subs[9] = {
    /* 1: SlidingDoor X=100, Z=-50..50 */
    { { {100.f, 0.f, -50.f}, {100.f, 100.f, -50.f}, {100.f, 100.f, 50.f}, {100.f, 0.f, 50.f} },
      1.f, 0.f, 0.f, 100.f, "wall_test" },
    /* 2: USE button Trigger X=35..55, Z=-20..20 */
    { { {35.f, 0.f, -20.f}, {55.f, 0.f, 20.f}, {35.f, 80.f, -20.f}, {55.f, 80.f, 20.f} },
      1.f, 0.f, 0.f, 35.f, "trigger" },
    /* 3: Loser Door d_lose at X=250, Z=-180..-130 */
    { { {250.f, 0.f, -180.f}, {250.f, 90.f, -180.f}, {250.f, 90.f, -130.f}, {250.f, 0.f, -130.f} },
      1.f, 0.f, 0.f, 250.f, "wall_test" },
    /* 4: Loser func_solidref f_lose at X=260, Z=-180..-130 */
    { { {260.f, 0.f, -180.f}, {260.f, 90.f, -180.f}, {260.f, 90.f, -130.f}, {260.f, 0.f, -130.f} },
      1.f, 0.f, 0.f, 260.f, "wall_test" },
    /* 5: Hostile popup target e1 at X=160, Z=-20..20 */
    { { {160.f, 0.f, -20.f}, {160.f, 90.f, -20.f}, {160.f, 90.f, 20.f}, {160.f, 0.f, 20.f} },
      1.f, 0.f, 0.f, 160.f, "sh_target_bad" },
    /* 6: Shot Trigger enclosing e1 X=156..164, Z=-22..22 */
    { { {156.f, 0.f, -22.f}, {164.f, 0.f, 22.f}, {156.f, 90.f, -22.f}, {164.f, 90.f, 22.f} },
      1.f, 0.f, 0.f, 156.f, "trigger" },
    /* 7: Friendly no-shoot target n1 at X=160, Z=30..70 */
    { { {160.f, 0.f, 30.f}, {160.f, 90.f, 30.f}, {160.f, 90.f, 70.f}, {160.f, 0.f, 70.f} },
      1.f, 0.f, 0.f, 160.f, "sh_target_good" },
    /* 8: TutorialMsg touch trigger X=190..230, Z=-20..20 */
    { { {190.f, 0.f, -20.f}, {230.f, 0.f, 20.f}, {190.f, 80.f, -20.f}, {230.f, 80.f, 20.f} },
      1.f, 0.f, 0.f, 190.f, "trigger" },
    /* 9: Exit trigger X=270..310, Z=-20..20 */
    { { {270.f, 0.f, -20.f}, {310.f, 0.f, 20.f}, {270.f, 80.f, -20.f}, {310.f, 80.f, 20.f} },
      1.f, 0.f, 0.f, 270.f, "trigger" }
  };
  struct scn_ent_spec ents[] = {
    { 0, 1, { {"classname", "worldspawn"} } },
    { -1, 5, { {"classname", "swt_start"}, {"Origin", "10 0 0"}, {"angle", "0"}, {"EntryPort", "0"}, {"Position", "0"} } },
    { 1, 6, { {"classname", "SlidingDoor"}, {"TargetName", "slide1"}, {"Origin", "100 0 0"},
              {"Origin2", "100 0 200"}, {"CloseSpeed", "300"}, {"spawnflags", "64"} } },
    { 2, 3, { {"classname", "Trigger"}, {"spawnflags", "16"}, {"Target", "slide1=open"} } },
    { 3, 5, { {"classname", "Door"}, {"TargetName", "d_lose"}, {"Origin", "250 0 -180"},
              {"Origin2", "250 0 -130"}, {"MaxAngle", "90"} } },
    { 4, 2, { {"classname", "func_solidref"}, {"TargetName", "f_lose"} } },
    { 5, 7, { {"classname", "Door"}, {"TargetName", "e1"}, {"SoundType", "target"},
              {"Origin", "160 0 0"}, {"Origin2", "160 0 1"}, {"MaxAngle", "90"},
              {"CloseSpeed", "360"} } },
    { 6, 3, { {"classname", "Trigger"}, {"spawnflags", "72"}, {"Target", "e1=open"} } },
    { 7, 7, { {"classname", "Door"}, {"TargetName", "n1"}, {"SoundType", "target"},
              {"Origin", "160 0 50"}, {"Origin2", "160 0 51"}, {"MaxAngle", "90"},
              {"CloseSpeed", "360"} } },
    { 8, 4, { {"classname", "Trigger"}, {"spawnflags", "1"},
              {"TutorialMsg", "W_TRIG_TEST"}, {"TutorialMsgDynamic", "W_TRIG_DYN"} } },
    { 9, 2, { {"classname", "Trigger"}, {"spawnflags", "2064"} } },
    { -1, 5, { {"classname", "Trigger_Random"}, {"State", "1"}, {"TriggerDelay", "0"},
               {"Group", "grp_a"}, {"Target", "d_lose=delete,f_lose=delete"} } }
  };
  uint8_t *scn_buf = calloc(1, 65536u);
  CHECK(scn_buf != NULL);
  size_t scn_len = build_test_scn_submodels(scn_buf, 65536u, 0xffffu,
                                            subs, 9u, ents,
                                            (uint32_t)(sizeof ents / sizeof ents[0]));
  CHECK(scn_len > 0 && write_bytes_excl(p_scn, scn_buf, scn_len) == 0);
  free(scn_buf);

  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim *sim2 = calloc(1, sizeof *sim2);
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(v && sim && sim2 && snap && swat3_vfs_mount_dir(v, root) == 0);
  CHECK(swat3_sim_init(sim, v) == 0 && swat3_sim_init(sim2, v) == 0);
  CHECK(swat3_sim_load_mission_ex(sim, "MissionW", 0, 42u) == 0);

  /* Startup Trigger_Random deleted Door d_lose and func_solidref f_lose */
  int slide_idx = find_door_by_target(sim, "slide1");
  int dlose_idx = find_door_by_target(sim, "d_lose");
  int e1_idx = find_door_by_target(sim, "e1");
  int n1_idx = find_door_by_target(sim, "n1");
  CHECK(slide_idx >= 0 && dlose_idx >= 0 && e1_idx >= 0 && n1_idx >= 0);
  CHECK(swat3_door_is_deleted(&sim->doors[dlose_idx]));
  CHECK(sim->sub_xfms[2].hidden == 1u && sim->sub_xfms[3].hidden == 1u);

  /* Snapshot preserves hidden func_solidref on both fresh import and same_map fast path */
  swat3_sim_export_snapshot(sim, snap);
  sim->sub_xfms[3].hidden = 0u;
  CHECK(swat3_sim_import_snapshot(sim, snap) == 0 && sim->sub_xfms[3].hidden == 1u);
  CHECK(swat3_sim_import_snapshot(sim2, snap) == 0 && sim2->sub_xfms[3].hidden == 1u);
  CHECK(digest_sim_state(sim) == digest_sim_state(sim2));

  /* SlidingDoor (spawnflags=64) refuses manual USE, blocks walk, then opens via Trigger USE */
  sim->player.pos = (struct swat3_vec3){ 85.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.0f;
  swat3_sim_use_interact(sim);
  CHECK(sim->doors[slide_idx].target_deg == 0.0f);
  CHECK(swat3_sim_walk(sim, &(struct swat3_vec3){ 96.f, 0.f, 0.f }, 12.f, 0.f) == 0);

  sim->player.pos = (struct swat3_vec3){ 10.f, 0.f, 0.f };
  swat3_sim_step(sim, &(struct swat3_input_state){ .actions = SWAT3_ACTION_BIT(SWAT3_ACTION_USE) });
  CHECK(sim->doors[slide_idx].target_deg > 50.0f);
  for (int t = 0; t < 30; t++)
    swat3_sim_step(sim, &(struct swat3_input_state){0});
  CHECK(sim->sub_xfms[0].offset.z > 150.f);
  struct swat3_vec3 pass_pos = { 96.f, 0.f, 0.f };
  CHECK(swat3_sim_walk(sim, &pass_pos, 12.f, 0.f) != 0 && pass_pos.x > 102.f);

  /* Hostile popup target e1: shot sets targets_hit==1 and spawnflags=72 opens e1 */
  sim->player.pos = (struct swat3_vec3){ 110.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.0f;
  sim->player.pitch_rad = 0.0f;
  sim->player.kit.fire_cooldown = 0;
  swat3_sim_step(sim, &(struct swat3_input_state){ .actions = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE) });
  CHECK(sim->targets_hit == 1u && sim->noshoots_hit == 0u && sim->score.roe_penalties == 0);
  CHECK(sim->doors[e1_idx].target_deg > 45.0f);

  /* Friendly no-shoot target n1: shot sets noshoots_hit==1 & +25 RoE once */
  sim->player.pos = (struct swat3_vec3){ 110.f, 0.f, 50.f };
  for (int s = 0; s < 2; s++) {
    for (int w = 0; w < 6; w++)
      swat3_sim_step(sim, &(struct swat3_input_state){0});
    swat3_sim_step(sim, &(struct swat3_input_state){ .actions = SWAT3_ACTION_BIT(SWAT3_ACTION_FIRE) });
  }
  CHECK(sim->noshoots_hit == 1u && sim->score.roe_penalties == 25);

  /* TutorialMsg / TutorialMsgDynamic switch between Stealth and Dynamic & render in IN_GAME */
  sim->roe_mode = SWAT3_ROE_STEALTH;
  sim->player.pos = (struct swat3_vec3){ 210.f, 0.f, 0.f };
  swat3_sim_step(sim, &(struct swat3_input_state){0});
  CHECK(strcmp(sim->tutorial_text, "Stealth Hint Text") == 0);

  sim->player.pos = (struct swat3_vec3){ 110.f, 0.f, 0.f };
  swat3_sim_step(sim, &(struct swat3_input_state){ .actions = SWAT3_ACT_EXT_ROE });
  CHECK(sim->roe_mode == SWAT3_ROE_DYNAMIC);
  sim->player.pos = (struct swat3_vec3){ 210.f, 0.f, 0.f };
  swat3_sim_step(sim, &(struct swat3_input_state){0});
  CHECK(strcmp(sim->tutorial_text, "Dynamic Hint Text") == 0);

  /* Exit trigger completes MissionW -> DEBRIEF -> MISSION_SELECT + replay determinism */
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  struct swat3_canvas cv;
  struct swat3_tex_cache tc;
  CHECK(swat3_canvas_init(&cv, 640, 480) == 0);
  swat3_tex_cache_init(&tc, v);
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);

  sim->player.pos = (struct swat3_vec3){ 260.f, 0.f, 0.f };
  sim->player.yaw_rad = 0.0f;
  swat3_sim_step(sim, &(struct swat3_input_state){ .actions = SWAT3_ACTION_BIT(SWAT3_ACTION_USE) });
  CHECK(sim->exit_triggered == 1u && sim->score.mission_complete == 1 &&
        sim->score.mission_failed == 0);

  swat3_sim_export_snapshot(sim, snap);
  CHECK(swat3_sim_import_snapshot(sim2, snap) == 0);
  CHECK(digest_sim_state(sim) == digest_sim_state(sim2));

  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.screen == SWAT3_UI_DEBRIEF);
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  ui.selected_idx = 0;
  (void)swat3_ui_key_nav(&ui, sim, NULL, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT);

  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&cv);
  free(snap);
  swat3_sim_shutdown(sim);
  swat3_sim_shutdown(sim2);
  free(sim);
  free(sim2);
  swat3_vfs_destroy(v);
  unlink(p_maps); unlink(p_str); unlink(p_scn);
  rmdir(d_glob); rmdir(d_dat); rmdir(d_swat); rmdir(root);
  return 0;
}

static int test_trigger_cause_and_sched_synthetic(void)
{
  char root[256], d_swat[300], d_dat[320], d_glob[340];
  snprintf(root, sizeof root, "%s/swat3-tr-XXXXXX", get_tmp_root());
  CHECK(mkdtemp(root) != NULL);
  snprintf(d_swat, sizeof d_swat, "%s/swatdata", root);
  snprintf(d_dat, sizeof d_dat, "%s/data", d_swat);
  snprintf(d_glob, sizeof d_glob, "%s/global", d_dat);
  CHECK(mkdir(d_swat, 0700) == 0 && mkdir(d_dat, 0700) == 0 && mkdir(d_glob, 0700) == 0);

  char p_maps[384], p_scn[384];
  snprintf(p_maps, sizeof p_maps, "%s/maps.dat", d_glob);
  snprintf(p_scn, sizeof p_scn, "%s/missiontr.scn", root);
  CHECK(write_str_excl(p_maps,
        "Maps\n{\nMissionTR 0 1 0 missiontr.scn 0 0 0 0 TrigTest TrigTest\n}\n"
        "MapLoadData\n{\nMissionTR 0 0 0 0 0 0 0\n}\n") == 0);

  /* 4 doors: d_wrong, d_right, d_r0, d_r100 */
  struct scn_submodel_spec subs[4];
  for (int i = 0; i < 4; i++) {
    float x = 120.f + (float)i * 40.f;
    subs[i] = (struct scn_submodel_spec){
      { {x, 0.f, -20.f}, {x, 90.f, -20.f}, {x, 90.f, 20.f}, {x, 0.f, 20.f} },
      1.f, 0.f, 0.f, x, "wall_test"
    };
  }
  struct scn_ent_spec ents[42];
  size_t ne = 0;
  ents[ne++] = (struct scn_ent_spec){ 0, 1, { {"classname", "worldspawn"} } };
  ents[ne++] = (struct scn_ent_spec){ -1, 4, { {"classname", "swt_start"}, {"Origin", "0 0 0"}, {"EntryPort", "0"}, {"Position", "0"} } };
  ents[ne++] = (struct scn_ent_spec){ 1, 5, { {"classname", "Door"}, {"TargetName", "d_wrong"}, {"Origin", "120 0 -20"}, {"Origin2", "120 0 20"}, {"MaxAngle", "90"} } };
  ents[ne++] = (struct scn_ent_spec){ 2, 5, { {"classname", "Door"}, {"TargetName", "d_right"}, {"Origin", "160 0 -20"}, {"Origin2", "160 0 20"}, {"MaxAngle", "90"} } };
  ents[ne++] = (struct scn_ent_spec){ 3, 5, { {"classname", "Door"}, {"TargetName", "d_r0"}, {"Origin", "200 0 -20"}, {"Origin2", "200 0 20"}, {"MaxAngle", "90"} } };
  ents[ne++] = (struct scn_ent_spec){ 4, 5, { {"classname", "Door"}, {"TargetName", "d_r100"}, {"Origin", "240 0 -20"}, {"Origin2", "240 0 20"}, {"MaxAngle", "90"} } };
  ents[ne++] = (struct scn_ent_spec){ -1, 7, {
    {"classname", "Trigger_Device"}, {"TargetName", "dev_del"}, {"spawnflags", "32"},
    {"TriggerDelay", "0.2"}, {"ResetDelay", "-1"}, {"Target", "d_wrong=open"}, {"Target2", "d_right=open"}
  } };
  ents[ne++] = (struct scn_ent_spec){ -1, 7, {
    {"classname", "Trigger_Random"}, {"TargetName", "rnd0"}, {"State", "0"},
    {"ResetDelay", "-1"}, {"Chance", "0"}, {"Target", "d_wrong=open"}, {"Target2", "d_r0=open"}
  } };
  ents[ne++] = (struct scn_ent_spec){ -1, 7, {
    {"classname", "Trigger_Random"}, {"TargetName", "rnd100"}, {"State", "0"},
    {"ResetDelay", "-1"}, {"Chance", "100"}, {"Target", "d_r100=open"}, {"Target2", "d_wrong=open"}
  } };
  static char sat_names[30][12];
  for (int s = 0; s < 30; s++) {
    snprintf(sat_names[s], sizeof sat_names[s], "sat_%d", s);
    ents[ne++] = (struct scn_ent_spec){ -1, 5, {
      {"classname", "Info_Trigger"}, {"TargetName", sat_names[s]},
      {"TriggerDelay", "0.2"}, {"ResetDelay", "0.2"}, {"Target", "d_right=open"}
    } };
  }
  uint8_t *scn_buf = calloc(1, 65536u);
  CHECK(scn_buf != NULL);
  size_t scn_len = build_test_scn_submodels(scn_buf, 65536u, 0xffffu, subs, 4u, ents, (uint32_t)ne);
  CHECK(scn_len > 0 && write_bytes_excl(p_scn, scn_buf, scn_len) == 0);
  free(scn_buf);

  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(v && sim && swat3_vfs_mount_dir(v, root) == 0 && swat3_sim_init(sim, v) == 0);
  CHECK(swat3_sim_load_mission_ex(sim, "MissionTR", 0, 1u) == 0);

  uint32_t dev_ent = 6u;
  swat3_sim_notify_trigger_entity(sim, dev_ent, 32u);
  for (int t = 0; t < 8; t++)
    swat3_sim_step(sim, &(struct swat3_input_state){0});
  int w_idx = find_door_by_target(sim, "d_wrong");
  int r_idx = find_door_by_target(sim, "d_right");
  int r0_idx = find_door_by_target(sim, "d_r0");
  int r100_idx = find_door_by_target(sim, "d_r100");
  CHECK(w_idx >= 0 && r_idx >= 0 && r0_idx >= 0 && r100_idx >= 0);
  CHECK(sim->doors[w_idx].target_deg == 0.0f && sim->doors[r_idx].target_deg > 50.0f);

  swat3_sim_notify_trigger_entity(sim, 7u, 0u);
  swat3_sim_notify_trigger_entity(sim, 8u, 0u);
  CHECK(sim->doors[w_idx].target_deg == 0.0f);
  CHECK(sim->doors[r0_idx].target_deg > 50.0f && sim->doors[r100_idx].target_deg > 50.0f);

  /* Saturate scheduler (>24 simultaneous triggers): no entry stays stuck in pending(1)/cooldown(2) */
  for (uint32_t ei = 9u; ei < 39u; ei++)
    swat3_sim_notify_trigger_entity(sim, ei, 0u);
  for (int t = 0; t < 20; t++)
    swat3_sim_step(sim, &(struct swat3_input_state){0});
  for (size_t ti = 0; ti < sim->nsim_triggers; ti++) {
    uint8_t st = sim->trig_state[ti] & SWAT3_TRIG_STATE_MASK;
    CHECK(st == 0u || st == 3u);
  }

  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  unlink(p_maps); unlink(p_scn);
  rmdir(d_glob); rmdir(d_dat); rmdir(d_swat); rmdir(root);
  return 0;
}

static void record_dlg_sink(void *ctx, enum swat3_sa_event_kind kind,
                            struct swat3_vec3 pos, int weapon, const char *radio)
{
  (void)pos; (void)weapon;
  char *out = ctx;
  if (kind == SWAT3_SA_RADIO && radio && strncmp(radio, "@DLG:", 5) == 0 && !out[0])
    snprintf(out, 128, "%s", radio);
}

static int test_objectives_timers_events_synthetic(void)
{
  char root[256], d_swat[300], d_dat[320], d_glob[340];
  snprintf(root, sizeof root, "%s/swat3-d9-XXXXXX", get_tmp_root());
  CHECK(mkdtemp(root) != NULL);
  snprintf(d_swat, sizeof d_swat, "%s/swatdata", root);
  snprintf(d_dat, sizeof d_dat, "%s/data", d_swat);
  snprintf(d_glob, sizeof d_glob, "%s/global", d_dat);
  CHECK(mkdir(d_swat, 0700) == 0 && mkdir(d_dat, 0700) == 0 && mkdir(d_glob, 0700) == 0);

  char p_maps[384], p_menu[384], p_obj[384], p_scn[384];
  snprintf(p_maps, sizeof p_maps, "%s/maps.dat", d_glob);
  snprintf(p_menu, sizeof p_menu, "%s/MenuStrings.dat", d_glob);
  snprintf(p_obj, sizeof p_obj, "%s/objectives.dat", d_glob);
  snprintf(p_scn, sizeof p_scn, "%s/missionx.scn", root);

  const char *maps_txt =
      "Maps\n{\n"
      "MissionX 0 1 0 missionx.scn 0 0 0 0 SynthOps SynthOps\n"
      "}\n"
      "MapLoadData\n{\n"
      "MissionX 0 0 0 0 0 0 0\n"
      "}\n";
  const char *menu_txt =
      "Strings\n{\n"
      "[MissionInfoX]\nSynthetic mission summary\n[End]\n"
      "[Career_CrimeInfoX]\nSynthetic crime brief\n[End]\n"
      "[EventTime_1X]\n12:00\n[End]\n"
      "[Event_desc_1X]\nPerimeter established\n[End]\n"
      "[EventAction_1X]\nElement staged\n[End]\n"
      "[DemandTime_1X]\n12:05\n[End]\n"
      "[Demand_1X]\nClear area\n[End]\n"
      "[DemandAction_1X]\nHold line\n[End]\n"
      "[Witness_Name_1X]\nReporter A\n[End]\n"
      "[Witness_relation_1X]\nGuard\n[End]\n"
      "[Witness_info_1X]\nSaw two armed subjects\n[End]\n"
      "[Career_Suspects_1X]\nUnknown subject\n[End]\n"
      "[Career_Hostages_1X]\nCivilian worker\n[End]\n"
      "[Career_LocationTarget_1X]\nAnnex interior\n[End]\n"
      "[Career_Weapons_1X]\nStandard carbines\n[End]\n"
      "}\n";
  const char *obj_txt =
      "Objectives_MissionX\n{\n"
      "SUS_ONE Neutralize 1\n"
      "CIV_ONE Save 1\n"
      "Officer SecureEvidence 99\n"
      "HitPlane PreventEvents 1\n"
      "CustomEv RequireEvents 1\n"
      "}\n"
      "Strings\n{\n"
      "Defused Synth bomb safe\n"
      "BombDetonation Synth blast\n"
      "PreventEventsOccurred Synth fail event\n"
      "}\n"
      "ExcludeMission\n{\n"
      "MissionG HitPlane 0 MissionX\n"
      "}\n"
      "ValorEvents\n{\n"
      "MissionX Evacuated 0 1\n"
      "}\n";
  CHECK(write_str_excl(p_maps, maps_txt) == 0);
  CHECK(write_str_excl(p_menu, menu_txt) == 0);
  CHECK(write_str_excl(p_obj, obj_txt) == 0);

  struct scn_submodel_spec subs[3];
  for (int i = 0; i < 3; i++) {
    float x = 140.f + (float)i * 40.f;
    subs[i] = (struct scn_submodel_spec){
      { {x, 0.f, -20.f}, {x, 90.f, -20.f}, {x, 90.f, 20.f}, {x, 0.f, 20.f} },
      1.f, 0.f, 0.f, x, "wall_test"
    };
  }
  struct scn_ent_spec ents[] = {
    { 0, 1, { {"classname", "worldspawn"} } },
    { -1, 4, { {"classname", "swt_start"}, {"Origin", "0 0 0"}, {"EntryPort", "0"}, {"Position", "0"} } },
    { -1, 5, { {"classname", "char_start"}, {"Origin", "100 0 0"}, {"Type", "3"},
               {"Character", "SUS_ONE"}, {"Weapon", "m4"} } },
    { -1, 4, { {"classname", "char_start"}, {"Origin", "80 0 60"}, {"Type", "2"},
               {"Character", "CIV_ONE"} } },
    { 1, 5, { {"classname", "Door"}, {"TargetName", "d_tm"}, {"Origin", "140 0 -20"},
              {"Origin2", "140 0 20"}, {"MaxAngle", "90"} } },
    { 2, 5, { {"classname", "Door"}, {"TargetName", "d_cg1"}, {"Origin", "180 0 -20"},
              {"Origin2", "180 0 20"}, {"MaxAngle", "90"} } },
    { 3, 5, { {"classname", "Door"}, {"TargetName", "d_cg2"}, {"Origin", "220 0 -20"},
              {"Origin2", "220 0 20"}, {"MaxAngle", "90"} } },
    { -1, 5, { {"classname", "timer"}, {"TargetName", "t_loop"}, {"Frequency", "0.1"},
               {"RandomAddTime", "0.05"}, {"Target", "d_tm=open,cg_1"} } },
    { -1, 3, { {"classname", "info_commandgroup"}, {"TargetName", "cg_1"},
               {"Target", "d_cg1=open,d_cg2=open"} } },
    { -1, 5, { {"classname", "Info_Trigger"}, {"TargetName", "trig_req"},
               {"Dialog", "red_team sus_complied all"},
               {"ResetDelay", "-1"},
               {"Target", "gameeventsender=(event CustomEv),gameeventsender=(event Evacuated)"} } },
    { -1, 4, { {"classname", "Info_Trigger"}, {"TargetName", "trig_fail"},
               {"ResetDelay", "-1"}, {"Target", "gameeventsender=(event HitPlane)"} } },
    { -1, 5, { {"classname", "Info_Trigger"}, {"TargetName", "trig_long"},
               {"State", "1"}, {"TriggerDelay", "2500"}, {"Target", "d_tm=close"} } }
  };
  uint8_t *scn_buf = calloc(1, 65536u);
  CHECK(scn_buf != NULL);
  size_t scn_len = build_test_scn_submodels(scn_buf, 65536u, 0xffffu, subs, 3u,
                                            ents, (uint32_t)(sizeof ents / sizeof ents[0]));
  CHECK(scn_len > 0 && write_bytes_excl(p_scn, scn_buf, scn_len) == 0);
  free(scn_buf);

  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim *sim2 = calloc(1, sizeof *sim2);
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(v && sim && sim2 && snap && swat3_vfs_mount_dir(v, root) == 0);
  CHECK(swat3_sim_init(sim, v) == 0 && swat3_sim_init(sim2, v) == 0);
  CHECK(sim->nmissions == 1 && sim->missions[0].intel_tabs[0] != NULL &&
        sim->missions[0].intel_tabs[1] != NULL && sim->missions[0].intel_tabs[2] != NULL);
  CHECK(strstr(sim->missions[0].intel_tabs[0], "Perimeter established") != NULL);
  CHECK(strstr(sim->missions[0].intel_tabs[0], "Reporter A") != NULL);
  CHECK(swat3_objectives_is_mission_excluded(v, "MissionG", "HitPlane", "0", "MissionX") == 1);
  CHECK(swat3_objectives_is_mission_excluded(v, "MissionG", "HitPlane", "0", "MissionA") == 0);

  /* UI Briefing Intel Tab button id=9 & TAB key cycle 0..3 -> 0 */
  struct swat3_ui ui;
  struct swat3_canvas cv;
  struct swat3_tex_cache tc;
  CHECK(swat3_canvas_init(&cv, 640, 480) == 0);
  swat3_tex_cache_init(&tc, v);
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_MISSION_SELECT;
  CHECK(ui.briefing_tab == 0);
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  int tab_btn = -1;
  for (int i = 0; i < ui.nbtns; i++) {
    if (ui.btns[i].id == 9) { tab_btn = i; break; }
  }
  CHECK(tab_btn >= 0);
  CHECK(swat3_ui_pointer_tap(&ui, sim, NULL,
                             (ui.btns[tab_btn].x + 4.f) / (float)cv.w,
                             (ui.btns[tab_btn].y + 4.f) / (float)cv.h) == 1);
  CHECK(ui.briefing_tab == 1);
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  (void)swat3_ui_key_nav(&ui, sim, NULL, SDL_SCANCODE_TAB);
  CHECK(ui.briefing_tab == 2);
  (void)swat3_ui_key_nav(&ui, sim, NULL, SDL_SCANCODE_TAB);
  CHECK(ui.briefing_tab == 3);
  (void)swat3_ui_key_nav(&ui, sim, NULL, SDL_SCANCODE_TAB);
  CHECK(ui.briefing_tab == 0);

  CHECK(swat3_sim_load_mission_ex(sim, "MissionX", 0, 77u) == 0);
  CHECK(sim->nneutralize_objectives == 1 && sim->nrescue_objectives == 1);
  CHECK(sim->evidence_required > 0 && sim->evidence_required < 99);
  CHECK(sim->prevent_event_mask != 0 && sim->require_event_mask != 0);

  /* Long 22-bit trigger delay (2500s = 75,000 ticks > 65535) scheduled cleanly without overflow */
  int saw_long = 0;
  for (size_t k = 0; k < SWAT3_MAX_TRIG_SCHED; k++) {
    uint32_t rem = ((uint32_t)(sim->trig_sched[k].state_hi >> 2) << 16) |
                   (uint32_t)sim->trig_sched[k].rem_lo;
    if (rem > 70000u)
      saw_long = 1;
  }
  CHECK(saw_long);

  /* timer fires and fans out via info_commandgroup */
  for (int t = 0; t < 10; t++)
    swat3_sim_step(sim, &(struct swat3_input_state){0});
  int dt = find_door_by_target(sim, "d_tm");
  int dc1 = find_door_by_target(sim, "d_cg1");
  int dc2 = find_door_by_target(sim, "d_cg2");
  CHECK(dt >= 0 && dc1 >= 0 && dc2 >= 0);
  CHECK(sim->doors[dt].target_deg > 50.0f &&
        sim->doors[dc1].target_deg > 50.0f && sim->doors[dc2].target_deg > 50.0f);

  /* Incapacitating SUS_ONE satisfies Neutralize, restraining CIV_ONE satisfies Save */
  char dlg_cap[128] = "";
  sim->sound_ctx = dlg_cap;
  sim->sound_sink = record_dlg_sink;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].role == SWAT3_ROLE_SUSPECT) {
      sim->npcs[i].health = 0;
      sim->npcs[i].state = SWAT3_NPC_INCAPACITATED;
      swat3_sim_drop_npc_weapons(sim, &sim->npcs[i]);
    } else if (sim->npcs[i].role == SWAT3_ROLE_CIVILIAN) {
      sim->npcs[i].state = SWAT3_NPC_CUFFED;
    }
  }
  for (size_t di = 0; di < sim->ndrops; di++)
    swat3_sim_secure_drop(sim, &sim->drops[di], &sim->player.report);
  swat3_sim_compute_score(sim);
  /* CustomEv still required before mission_complete == 1 */
  CHECK(!sim->score.mission_complete && !sim->score.mission_failed);

  /* Fire trig_req -> emits @DLG:, sets CustomEv & Valor Evacuated -> completes mission */
  swat3_sim_notify_trigger_entity(sim, 9u, 0u);
  swat3_sim_compute_score(sim);
  CHECK(strstr(dlg_cap, "@DLG:RED_TEAM:SUS_COMPLIED:ALL") != NULL);
  CHECK(sim->valor_earned != 0 && sim->score.mission_complete == 1 && !sim->score.mission_failed);

  /* Snapshot & replay preserve neutralize/event/valor/22-bit sched */
  swat3_sim_export_snapshot(sim, snap);
  CHECK(swat3_sim_import_snapshot(sim2, snap) == 0);
  CHECK(digest_sim_state(sim) == digest_sim_state(sim2));

  /* Fire PreventEvents HitPlane -> mission_failed */
  swat3_sim_notify_trigger_entity(sim, 10u, 0u);
  swat3_sim_compute_score(sim);
  CHECK(sim->score.mission_failed == 1 && sim->score.mission_complete == 0);

  /* Reload fresh, test Pause Menu Abort -> Restart clears mission_aborted */
  CHECK(swat3_sim_load_mission_ex(sim, "MissionX", 0, 77u) == 0);
  ui.screen = SWAT3_UI_IN_GAME;
  (void)swat3_ui_key_nav(&ui, sim, NULL, SDL_SCANCODE_ESCAPE);
  CHECK(ui.screen == SWAT3_UI_MISSION_MENU);
  ui.selected_idx = 3; /* End Mission */
  (void)swat3_ui_key_nav(&ui, sim, NULL, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_DEBRIEF && sim->mission_aborted == 1u &&
        sim->score.mission_failed == 1 && sim->score.mission_complete == 0);
  swat3_ui_render(&ui, sim, NULL, &cv, &tc);
  CHECK(swat3_sim_restart_mission(sim, 0) == 0 && sim->mission_aborted == 0u);

  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&cv);
  free(snap);
  swat3_sim_shutdown(sim);
  swat3_sim_shutdown(sim2);
  free(sim);
  free(sim2);
  swat3_vfs_destroy(v);
  unlink(p_maps); unlink(p_menu); unlink(p_obj); unlink(p_scn);
  rmdir(d_glob); rmdir(d_dat); rmdir(d_swat); rmdir(root);
  return 0;
}

static int test_movescript_synthetic(void)
{
  /* Parse & malformed validation */
  struct swat3_movescript ms;
  const char bad1[] = "Script {\nMove unit_a MoveTo(wp1)\n}\n";
  CHECK(swat3_movescript_parse(bad1, sizeof bad1 - 1u, &ms) != 0);
  const char bad2[] = "Script {\nSleep not_a_num\n}\n";
  CHECK(swat3_movescript_parse(bad2, sizeof bad2 - 1u, &ms) != 0);

  char root[256], d_swat[300], d_dat[320], d_glob[340];
  snprintf(root, sizeof root, "%s/swat3-d15-XXXXXX", get_tmp_root());
  CHECK(mkdtemp(root) != NULL);
  snprintf(d_swat, sizeof d_swat, "%s/swatdata", root);
  snprintf(d_dat, sizeof d_dat, "%s/data", d_swat);
  snprintf(d_glob, sizeof d_glob, "%s/global", d_dat);
  CHECK(mkdir(d_swat, 0700) == 0 && mkdir(d_dat, 0700) == 0 && mkdir(d_glob, 0700) == 0);

  char p_maps[384], p_ms[384], p_scn[384];
  snprintf(p_maps, sizeof p_maps, "%s/maps.dat", d_glob);
  snprintf(p_ms, sizeof p_ms, "%s/movescript.dat", d_glob);
  snprintf(p_scn, sizeof p_scn, "%s/missionms.scn", root);

  const char *maps_txt =
      "Maps\n{\n"
      "MissionMS 0 1 0 missionms.scn 0 0 0 0 SynthOps SynthOps\n"
      "}\n"
      "MapLoadData\n{\n"
      "MissionMS 0 0 0 0 0 0 0\n"
      "}\n";
  const char *ms_txt =
      "Script\r\n{\r\n"
      "\tCmd\tunit_a\tsetitem(none)\r\n"
      "\tCmd\tunit_a\ttransitem(semtex)\twait\t5\r\n"
      "\tCmd\tunit_a\tMoveTo(wp_door)\twait\t5\r\n"
      "\tCmd\tunit_a\tuseitem(0, door1)\twait\t5\r\n"
      "\tCmd\tunit_a\tMoveTo(wp_cover)\twait\t5\r\n"
      "\tCmd\tunit_a\tuseitem(0, door1)\twait\t5\r\n"
      "\tCmd\tunit_a\tusegeneric(door2)\twait\t5\r\n"
      "\tSleep\t0.5\r\n"
      "\t// reset\r\n"
      "\tCmd\tdoor2\tclose\r\n"
      "\tStop\r\n"
      "}\r\n";
  CHECK(write_str_excl(p_maps, maps_txt) == 0);
  CHECK(write_str_excl(p_ms, ms_txt) == 0);

  struct scn_submodel_spec subs[2];
  for (int i = 0; i < 2; i++) {
    float x = 140.f + (float)i * 60.f;
    subs[i] = (struct scn_submodel_spec){
      { {x, 0.f, -20.f}, {x, 90.f, -20.f}, {x, 90.f, 20.f}, {x, 0.f, 20.f} },
      1.f, 0.f, 0.f, x, "wall_test"
    };
  }
  struct scn_ent_spec ents[] = {
    { 0, 1, { {"classname", "worldspawn"} } },
    { -1, 4, { {"classname", "swt_start"}, {"Origin", "-100 0 0"}, {"EntryPort", "0"}, {"Position", "0"} } },
    { -1, 4, { {"classname", "char_start"}, {"Origin", "0 0 0"}, {"Type", "3"}, {"TargetName", "unit_a"} } },
    { -1, 3, { {"classname", "info_null"}, {"TargetName", "wp_door"}, {"Origin", "76 0 0"} } },
    { -1, 3, { {"classname", "info_null"}, {"TargetName", "wp_cover"}, {"Origin", "20 0 0"} } },
    { 1, 6, { {"classname", "Door"}, {"TargetName", "door1"}, {"Origin", "140 0 -20"},
              {"Origin2", "140 0 20"}, {"MaxAngle", "90"}, {"spawnflags", "2"} } },
    { 2, 5, { {"classname", "Door"}, {"TargetName", "door2"}, {"Origin", "200 0 -20"},
              {"Origin2", "200 0 20"}, {"MaxAngle", "90"} } }
  };

  uint8_t *scn_buf = calloc(1, 65536u);
  CHECK(scn_buf != NULL);
  size_t scn_len = build_test_scn_submodels(scn_buf, 65536u, 0xffffu, subs, 2u,
                                            ents, (uint32_t)(sizeof ents / sizeof ents[0]));
  CHECK(scn_len > 0 && write_bytes_excl(p_scn, scn_buf, scn_len) == 0);
  free(scn_buf);

  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(v && sim && swat3_vfs_mount_dir(v, root) == 0);
  CHECK(swat3_sim_init(sim, v) == 0);
  CHECK(swat3_sim_load_mission_ex(sim, "MissionMS", 0, 1u) == 0);
  CHECK(swat3_movescript_load_vfs(v, "MissionMS", &ms) == 0 && ms.nsteps == 10u);

  int d1 = -1, d2 = -1;
  for (size_t di = 0; di < sim->ndoors; di++) {
    const char *tn = swat3_scn_ent_get(&sim->scn.entities[sim->door_ent_idx[di]], "TargetName");
    if (tn && sp_ieq(tn, "door1")) d1 = (int)di;
    if (tn && sp_ieq(tn, "door2")) d2 = (int)di;
  }
  CHECK(d1 >= 0 && d2 >= 0 && sim->doors[d1].locked == 1u);

  struct swat3_movescript_runner runner;
  swat3_movescript_start(&runner);

  int saw_planted = 0, saw_open_before_sleep_end = 0;
  for (int t = 0; t < 160; t++) {
    int cont = swat3_movescript_tick(&runner, &ms, sim, 30u);
    swat3_sim_step(sim, &(struct swat3_input_state){0});
    if (sim->doors[d1].c2_planted)
      saw_planted = 1;
    if (runner.wait_ticks > 0u && sim->doors[d2].target_deg > 50.f)
      saw_open_before_sleep_end = 1;
    if (!cont)
      break;
  }
  CHECK(saw_planted && saw_open_before_sleep_end);
  CHECK(runner.stopped == 1u && runner.executed_cmds == 8u &&
        runner.resolved_targets == 8u && runner.unresolved_targets == 0u);
  CHECK(sim->doors[d1].breached == 1 && !sim->doors[d1].locked &&
        sim->doors[d1].target_deg > 50.f);
  CHECK(sim->doors[d2].target_deg == 0.0f);

  swat3_movescript_free(&ms);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  unlink(p_maps); unlink(p_ms); unlink(p_scn);
  rmdir(d_glob); rmdir(d_dat); rmdir(d_swat); rmdir(root);
  return 0;
}

/* 2. Full 28-map / 8-scenario GOTY corpus tests (--owner) */
static int test_owner_corpus(const char *gd)
{
  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(v && sim && snap && swat3_vfs_mount_gamedata(v, gd) == 0);
  CHECK(swat3_sim_init(sim, v) == 0);
  uint64_t base_ros_sig = sim->roster.signature;
  uint64_t base_ball_sig = sim->ballistics.signature;

  printf("owner catalog: missions=%zu scenarios=%zu base_armors=%zu\n",
         sim->nmissions, sim->nscenario_defs, sim->ballistics.base_narmors);
  CHECK(sim->nmissions >= 28u && sim->nscenario_defs >= 8u);

  /* 1. Entrypoints cataloged for MissionE/MissionW (>=3) and MissionJ/MissionT (>=4) */
  const char *me_chk[] = { "MissionE", "MissionW", "MissionJ", "MissionT" };
  uint8_t me_min[] = { 3u, 3u, 4u, 4u };
  for (size_t i = 0; i < 4; i++) {
    int found = 0;
    for (size_t m = 0; m < sim->nmissions; m++) {
      if (sp_ieq(sim->missions[m].map_name, me_chk[i])) {
        found = 1;
        CHECK(sim->missions[m].nentrypoints >= me_min[i]);
        break;
      }
    }
    CHECK(found);
  }

  /* MissionJ entrypoints 0..3 produce >= 2 distinct start coordinates */
  struct swat3_vec3 j_pos[4];
  int distinct_j = 0;
  for (int ep = 0; ep < 4; ep++) {
    CHECK(swat3_sim_load_mission_ex(sim, "MissionJ", ep, 111u) == 0);
    j_pos[ep] = sim->player.pos;
    CHECK(isfinite(j_pos[ep].x) && isfinite(j_pos[ep].y) && isfinite(j_pos[ep].z));
    for (int prev = 0; prev < ep; prev++) {
      if (fabsf(j_pos[ep].x - j_pos[prev].x) > 10.f ||
          fabsf(j_pos[ep].z - j_pos[prev].z) > 10.f) {
        distinct_j = 1;
        break;
      }
    }
  }
  CHECK(distinct_j);

  /* 2. MissionJ sniper TEDDY_P spawns with win70 on his rifle candidate */
  {
    int saw_win70 = 0;
    for (uint32_t sd = 1u; sd <= 32u && !saw_win70; sd++) {
      CHECK(swat3_sim_load_mission_ex(sim, "MissionJ", 0, sd) == 0);
      const struct swat3_npc *teddy = find_npc_by_char(sim, "TEDDY_P");
      CHECK(teddy != NULL && teddy->role == SWAT3_ROLE_SUSPECT && teddy->armed);
      swat3_weapon_id wid = swat3_npc_active_weapon(sim, teddy);
      const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, wid);
      CHECK(gun != NULL);
      if (sp_ieq(gun->key, "win70") && !gun->selectable)
        saw_win70 = 1;
    }
    CHECK(saw_win70);
  }

  /* 3. MissionW has 0 contacts, 3 working entrypoints, SlidingDoor, targets & Exit */
  {
    struct swat3_vec3 w_pos[3];
    for (int ep = 0; ep < 3; ep++) {
      CHECK(swat3_sim_load_mission_ex(sim, "MissionW", ep, 111u) == 0);
      w_pos[ep] = sim->player.pos;
      CHECK(sim->nnpcs == 4 && sim->score.suspects_total == 0 &&
            sim->score.hostages_total == 0 && sim->score.civilians_total == 0);
      CHECK(!sim->score.mission_complete);
      CHECK(swat3_sim_empty_training_complete(sim) == 1);
      for (int prev = 0; prev < ep; prev++)
        CHECK(hypotf(w_pos[ep].x - w_pos[prev].x, w_pos[ep].z - w_pos[prev].z) > 50.f);
    }
    /* Entrypoint 1 and Entrypoint 2 keep ALL 5 officers at that entrypoint */
    CHECK(swat3_sim_load_mission_ex(sim, "MissionW", 1, 111u) == 0);
    CHECK(sim->player.pos.y > 200.f);
    for (size_t i = 0; i < sim->nnpcs; i++)
      CHECK(sim->npcs[i].role == SWAT3_ROLE_OFFICER && sim->npcs[i].pos.y > 200.f);

    CHECK(swat3_sim_load_mission_ex(sim, "MissionW", 2, 111u) == 0);
    CHECK(sim->player.pos.x > 1350.f && sim->player.pos.y < -150.f);
    for (size_t i = 0; i < sim->nnpcs; i++)
      CHECK(sim->npcs[i].role == SWAT3_ROLE_OFFICER &&
            sim->npcs[i].pos.x > 1350.f && sim->npcs[i].pos.y < -150.f);

    /* Verify SlidingDoor, shoot/no-shoot targets & startup random deletes */
    int saw_slide = 0, saw_target = 0, saw_noshot = 0, saw_deleted = 0;
    for (size_t di = 0; di < sim->ndoors; di++) {
      const struct swat3_door *d = &sim->doors[di];
      if (d->door_flags & SWAT3_DOOR_SLIDING) saw_slide = 1;
      if (d->door_flags & SWAT3_DOOR_TARGET) saw_target = 1;
      if (d->door_flags & SWAT3_DOOR_NOSHOOT) saw_noshot = 1;
      if (d->door_flags & SWAT3_DOOR_DELETED) saw_deleted = 1;
    }
    CHECK(saw_slide && saw_target && saw_noshot && saw_deleted);

    /* Verify TutorialMsg resolves from GOTY strings.dat on player trigger touch */
    int tut_tested = 0;
    for (size_t ti = 0; ti < sim->nsim_triggers; ti++) {
      const struct swat3_sim_trigger_def *t = &sim->sim_triggers[ti];
      const struct swat3_scn_entity *e = &sim->scn.entities[t->entity];
      const char *tmsg = swat3_scn_ent_get(e, "TutorialMsg");
      if ((sim->trig_state[ti] & SWAT3_TRIG_STATE_MASK) == 0u &&
          (t->spawnflags & 1u) && t->delay_ticks == 0u &&
          tmsg && *tmsg && e->model_idx > 0 &&
          (uint32_t)e->model_idx <= sim->scn.nsubmodels) {
        const struct swat3_scn_submodel *m = &sim->scn.submodels[e->model_idx - 1];
        sim->player.pos.x = 0.5f * (m->bmin.x + m->bmax.x);
        sim->player.pos.y = m->bmin.y;
        sim->player.pos.z = 0.5f * (m->bmin.z + m->bmax.z);
        swat3_sim_step(sim, &(struct swat3_input_state){0});
        if (sim->tutorial_text[0] != '\0') {
          CHECK(strcmp(sim->tutorial_text, sim->tutorial_key) != 0);
          tut_tested = 1;
          break;
        }
      }
    }
    CHECK(tut_tested);

    /* Verify Exit trigger (spawnflags & 2064) USE completes MissionW -> Debrief */
    int exit_tested = 0;
    for (size_t ti = 0; ti < sim->nsim_triggers; ti++) {
      const struct swat3_sim_trigger_def *t = &sim->sim_triggers[ti];
      const struct swat3_scn_entity *e = &sim->scn.entities[t->entity];
      if ((t->spawnflags & 2048u) && (t->spawnflags & 16u) &&
          e->model_idx > 0 && (uint32_t)e->model_idx <= sim->scn.nsubmodels) {
        const struct swat3_scn_submodel *m = &sim->scn.submodels[e->model_idx - 1];
        float cx = 0.5f * (m->bmin.x + m->bmax.x);
        float cy = 0.5f * (m->bmin.y + m->bmax.y);
        float cz = 0.5f * (m->bmin.z + m->bmax.z);
        sim->player.pos = (struct swat3_vec3){ cx, cy - 60.f, cz };
        sim->player.yaw_rad = 0.0f;
        sim->player.pitch_rad = 0.0f;
        sim->trig_state[ti] &= (uint8_t)~SWAT3_TRIG_STATE_MASK;
        swat3_sim_step(sim, &(struct swat3_input_state){
          .actions = SWAT3_ACTION_BIT(SWAT3_ACTION_USE)
        });
        exit_tested = 1;
        break;
      }
    }
    CHECK(exit_tested && sim->exit_triggered == 1 && sim->score.mission_complete == 1);
    struct swat3_ui wui;
    swat3_ui_init(&wui);
    wui.screen = SWAT3_UI_IN_GAME;
    swat3_ui_show_debrief(&wui, sim);
    CHECK(wui.screen == SWAT3_UI_DEBRIEF);
    wui.selected_idx = 0;
    (void)swat3_ui_key_nav(&wui, sim, NULL, SDL_SCANCODE_RETURN);
    CHECK(wui.screen == SWAT3_UI_MISSION_SELECT);
  }

  /* 4. MissionY spawns all 58 unique TargetName groups cleanly (nnpcs == 62) & varies with seed */
  CHECK(swat3_sim_load_mission_ex(sim, "MissionY", 0, 1001u) == 0);
  CHECK(sim->nnpcs == 62 && sim->nnpcs <= SWAT3_MAX_NPCS);
  uint64_t ym_seed1 = digest_sim_state(sim);
  CHECK(swat3_sim_load_mission_ex(sim, "MissionY", 0, 1001u) == 0);
  CHECK(digest_sim_state(sim) == ym_seed1);
  CHECK(swat3_sim_load_mission_ex(sim, "MissionY", 0, 2002u) == 0);
  CHECK(sim->nnpcs == 62 && digest_sim_state(sim) != ym_seed1);

  /* 5. MissionN friendly armed security guards present & excluded from suspects_total */
  CHECK(swat3_sim_load_mission_ex(sim, "MissionN", 0, 333u) == 0);
  int n_friendly_sec = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].role == SWAT3_ROLE_SUSPECT && sim->npcs[i].friendly)
      n_friendly_sec++;
  }
  CHECK(n_friendly_sec >= 1);

  /* 6. All 8 .sse scenarios (including CivilUnrest.sse & MissionC.sse) load cleanly */
  int saw_cu = 0, saw_mc = 0;
  for (size_t s = 0; s < sim->nscenario_defs; s++) {
    const struct swat3_scenario_entry *se = &sim->scenario_defs[s];
    CHECK(swat3_sim_load_scenario(sim, se->vpath, 0, 444u) == 0);
    CHECK(sim->nnpcs > 4);
    for (size_t i = 0; i < sim->nnpcs; i++)
      CHECK(isfinite(sim->npcs[i].pos.x) && isfinite(sim->npcs[i].pos.y) &&
            isfinite(sim->npcs[i].pos.z));
    if (sp_icontains(se->vpath, "civil unrest")) saw_cu = 1;
    if (sp_ieq(se->map_name, "missionc")) saw_mc = 1;
  }
  CHECK(saw_cu && saw_mc);

  /* 7. $CHAR_NAME_* string resolution happened while roster.signature stays unchanged */
  int resolved_cnt = 0;
  for (uint32_t i = 0; i < sim->roster.nchars; i++) {
    const struct swat3_char_def *c = &sim->roster.chars[i];
    if (c->name_key[0] != '\0' && strcmp(c->display_name, c->name_key) != 0 &&
        c->display_name[0] != '$')
      resolved_cnt++;
  }
  CHECK(resolved_cnt > 0 && sim->roster.signature == base_ros_sig);

  /* 8. AbandonedGOTY AGENT_SMITH (health == 1000, agt 99% armor) + chest survivability + snapshot */
  CHECK(swat3_sim_load_mission(sim, "AbandonedGOTY") == 0);
  int agt_idx = swat3_ballistics_find_armor(&sim->ballistics, "agt");
  int def_idx = sim->ballistics.armor_default;
  int sm_idx = find_npc_idx_by_name(sim, "Agent_Smith");
  if (sm_idx < 0) {
    for (size_t i = 0; i < sim->nnpcs; i++) {
      if (sp_ieq(sim->npcs[i].char_id, "agent_smith")) {
        sm_idx = (int)i;
        break;
      }
    }
  }
  CHECK(agt_idx >= 0 && def_idx >= 0 && sm_idx >= 0);
  CHECK(sim->ballistics.armors[agt_idx].zones[SWAT3_ZONE_CHEST].armor_pct == 99);
  CHECK(sim->ballistics.signature == base_ball_sig);
  CHECK(sim->npcs[sm_idx].health == 1000 && sim->npcs[sm_idx].inj.armor_id == (uint8_t)agt_idx);

  swat3_weapon_id mp5_id = swat3_weapon_find(&sim->weapons, "mp5");
  int mp5_ammo = weapon_ammo_idx(sim, mp5_id);
  int pre_sm_hp = sim->npcs[sm_idx].health;
  swat3_ballistics_apply_hit(sim, -1, sm_idx, mp5_ammo,
                             SWAT3_ZONE_CHEST, 100.f, 1.0f,
                             sim->npcs[sm_idx].pos, (struct swat3_vec3){0, 1, 0});
  CHECK(sim->npcs[sm_idx].health > 0);
  int agt_post_hp = sim->npcs[sm_idx].health;

  /* Compare against an unarmored contact hit by the exact same round */
  int unarm_idx = -1;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if ((int)i != sm_idx && sim->npcs[i].role == SWAT3_ROLE_SUSPECT &&
        sim->npcs[i].inj.armor_id == (uint8_t)def_idx) {
      unarm_idx = (int)i;
      break;
    }
  }
  if (unarm_idx >= 0) {
    int un_pre = sim->npcs[unarm_idx].health;
    swat3_ballistics_apply_hit(sim, -1, unarm_idx, mp5_ammo,
                               SWAT3_ZONE_CHEST, 100.f, 1.0f,
                               sim->npcs[unarm_idx].pos, (struct swat3_vec3){0, 1, 0});
    CHECK((un_pre - sim->npcs[unarm_idx].health) > (pre_sm_hp - agt_post_hp));
  }

  /* Snapshot export/import into fresh sim preserves AbandonedGOTY + agt armor */
  swat3_sim_export_snapshot(sim, snap);
  {
    struct swat3_sim *sim2 = calloc(1, sizeof *sim2);
    CHECK(sim2 && swat3_sim_init(sim2, v) == 0);
    CHECK(swat3_sim_import_snapshot(sim2, snap) == 0);
    CHECK(swat3_ballistics_find_armor(&sim2->ballistics, "agt") == agt_idx);
    CHECK(sim2->npcs[sm_idx].inj.armor_id == (uint8_t)agt_idx);
    CHECK(sim2->npcs[sm_idx].health == agt_post_hp);
    swat3_sim_shutdown(sim2);
    free(sim2);
  }

  /* 9. PAR-D9 corpus checks: Neutralize, SecureEvidence, 22-bit timers, MissionQ shot bomb,
   *    MissionG PreventEvents, ExcludeMission, Intel Tabs, and Pause Abort/Restart */
  {
    /* MissionL: lowercase neutralize -> nneutralize_objectives >= 1, fulfilled by death or cuffing */
    CHECK(swat3_sim_load_mission_ex(sim, "MissionL", 0, 101u) == 0);
    CHECK(sim->nneutralize_objectives >= 1u);
    uint64_t l_t = sim->neutralize_objectives[0].targets;
    for (size_t i = 0; i < sim->nnpcs && i < 64; i++) {
      if (l_t & (UINT64_C(1) << i)) {
        sim->npcs[i].health = 0;
        sim->npcs[i].state = SWAT3_NPC_INCAPACITATED;
      }
    }
    struct swat3_arrest_progress lnp = swat3_objectives_neutralize_progress(sim);
    CHECK(!lnp.impossible && lnp.fulfilled >= 1u);

    /* MissionA: SecureEvidence 99 clamps to available drops/weapons (< 99) */
    CHECK(swat3_sim_load_mission_ex(sim, "MissionA", 0, 101u) == 0);
    CHECK(sim->evidence_required > 0 && sim->evidence_required < 99);

    /* MissionR, MissionS, MissionY: >50,000-tick bomb timer schedules without 16-bit truncation */
    const char *timed_maps[] = { "MissionR", "MissionS", "MissionY" };
    for (size_t mi = 0; mi < 3; mi++) {
      CHECK(swat3_sim_load_mission_ex(sim, timed_maps[mi], 0, 101u) == 0);
      int has_long_timer = 0;
      for (size_t k = 0; k < SWAT3_MAX_TRIG_SCHED; k++) {
        uint32_t rem = ((uint32_t)(sim->trig_sched[k].state_hi >> 2) << 16) |
                       (uint32_t)sim->trig_sched[k].rem_lo;
        if (rem > 50000u)
          has_long_timer = 1;
      }
      CHECK(has_long_timer);
    }

    /* MissionQ: shot-defused stop_plane (required_devices bit 63, device_objective_required == 0) */
    CHECK(swat3_sim_load_mission_ex(sim, "missionqgoty", 0, 101u) == 0);
    CHECK(sim->device_objective_required == 0u &&
          (sim->required_devices & (UINT64_C(1) << 63)) != 0ULL);
    uint32_t q_stop = UINT32_MAX;
    for (size_t ti = 0; ti < sim->nsim_triggers; ti++) {
      uint32_t ei = sim->sim_triggers[ti].entity;
      const char *tn = swat3_scn_ent_get(&sim->scn.entities[ei], "TargetName");
      if (tn && sp_ieq(tn, "stop_plane")) { q_stop = ei; break; }
    }
    CHECK(q_stop != UINT32_MAX);
    swat3_sim_notify_trigger_entity(sim, q_stop, 8u);
    CHECK((sim->scene_event_mask & (1u << SWAT3_EVT_DEFUSED_BOMB)) != 0u &&
          (sim->disarmed_devices & (UINT64_C(1) << 63)) != 0ULL);
    swat3_sim_export_snapshot(sim, snap);
    {
      struct swat3_sim *qpeer = calloc(1, sizeof *qpeer);
      CHECK(qpeer && swat3_sim_init(qpeer, v) == 0);
      CHECK(swat3_sim_import_snapshot(qpeer, snap) == 0);
      CHECK((qpeer->disarmed_devices & (UINT64_C(1) << 63)) != 0ULL);
      swat3_sim_shutdown(qpeer);
      free(qpeer);
    }

    /* MissionG: PreventEvents HitPlane fails mission when hitplane fires */
    CHECK(swat3_sim_load_mission_ex(sim, "MissionG", 0, 101u) == 0);
    CHECK((sim->prevent_event_mask & (1u << SWAT3_EVT_HIT_PLANE)) != 0u);
    uint32_t g_hp = UINT32_MAX;
    for (size_t ti = 0; ti < sim->nsim_triggers; ti++) {
      uint32_t ei = sim->sim_triggers[ti].entity;
      const char *tn = swat3_scn_ent_get(&sim->scn.entities[ei], "TargetName");
      if (tn && sp_ieq(tn, "hitplane")) { g_hp = ei; break; }
    }
    CHECK(g_hp != UINT32_MAX);
    swat3_sim_notify_trigger_entity(sim, g_hp, 0u);
    for (int w = 0; w < 220; w++)
      swat3_sim_step(sim, &(struct swat3_input_state){0});
    CHECK(sim->score.mission_failed == 1 && !sim->score.mission_complete);

    /* ExcludeMission checks */
    CHECK(swat3_objectives_is_mission_excluded(v, "MissionG", "HitPlane", "0", "MissionX") == 1);
    CHECK(swat3_objectives_is_mission_excluded(v, "MissionX", "KilledNonThreat", "PRES_IGOR", "Victory") == 1);
    CHECK(swat3_objectives_is_mission_excluded(v, "MissionG", "HitPlane", "0", "MissionA") == 0);

    /* All 28 missions have intel_tabs[0..2] populated & UI TAB / button 9 cycles cleanly */
    size_t g_idx = 0;
    for (size_t mi = 0; mi < sim->nmissions; mi++) {
      for (int t = 0; t < 3; t++)
        CHECK(sim->missions[mi].intel_tabs[t] != NULL && sim->missions[mi].intel_tabs[t][0] != '\0');
      if (sp_ieq(sim->missions[mi].map_name, "MissionG"))
        g_idx = mi;
    }
    struct swat3_ui oui;
    struct swat3_canvas ocv;
    struct swat3_tex_cache otc;
    CHECK(swat3_canvas_init(&ocv, 640, 480) == 0);
    swat3_tex_cache_init(&otc, v);
    swat3_ui_init(&oui);
    oui.screen = SWAT3_UI_MISSION_SELECT;
    oui.mission_cursor = g_idx;
    swat3_ui_render(&oui, sim, NULL, &ocv, &otc);
    int otab = -1;
    for (int i = 0; i < oui.nbtns; i++)
      if (oui.btns[i].id == 9) { otab = i; break; }
    CHECK(otab >= 0);
    CHECK(swat3_ui_pointer_tap(&oui, sim, NULL,
                               (oui.btns[otab].x + 4.f) / (float)ocv.w,
                               (oui.btns[otab].y + 4.f) / (float)ocv.h) == 1);
    CHECK(oui.briefing_tab == 1);
    swat3_ui_render(&oui, sim, NULL, &ocv, &otc);
    (void)swat3_ui_key_nav(&oui, sim, NULL, SDL_SCANCODE_TAB);
    CHECK(oui.briefing_tab == 2);
    swat3_tex_cache_free(&otc);
    swat3_canvas_free(&ocv);

    /* Pause Menu End Mission aborts incomplete MissionA; Restart clears mission_aborted */
    CHECK(swat3_sim_load_mission_ex(sim, "MissionA", 0, 101u) == 0);
    oui.screen = SWAT3_UI_IN_GAME;
    (void)swat3_ui_key_nav(&oui, sim, NULL, SDL_SCANCODE_ESCAPE);
    CHECK(oui.screen == SWAT3_UI_MISSION_MENU);
    oui.selected_idx = 3;
    (void)swat3_ui_key_nav(&oui, sim, NULL, SDL_SCANCODE_RETURN);
    CHECK(oui.screen == SWAT3_UI_DEBRIEF && sim->mission_aborted == 1u &&
          sim->score.mission_failed == 1);
    CHECK(swat3_sim_restart_mission(sim, 0) == 0 && sim->mission_aborted == 0u);
  }

  /* 10. PAR-D15 corpus check: load SWATDATA/Data/Global/movescript.dat (26 directives)
   *     and verify clean deterministic execution across Sleep/Stop without stalls. */
  {
    struct swat3_movescript gms;
    CHECK(swat3_movescript_load_vfs(v, "MissionA", &gms) == 0);
    CHECK(gms.nsteps == 26u);
    size_t n_cmd = 0, n_sleep = 0, n_stop = 0;
    for (size_t k = 0; k < gms.nsteps; k++) {
      if (gms.steps[k].op == SWAT3_MS_CMD) n_cmd++;
      else if (gms.steps[k].op == SWAT3_MS_SLEEP) n_sleep++;
      else if (gms.steps[k].op == SWAT3_MS_STOP) n_stop++;
    }
    CHECK(n_cmd == 21u && n_sleep == 4u && n_stop == 1u);

    CHECK(swat3_sim_load_mission_ex(sim, "MissionA", 0, 101u) == 0);
    struct swat3_movescript_runner gr;
    swat3_movescript_start(&gr);
    for (int t = 0; t < 120; t++) {
      int cont = swat3_movescript_tick(&gr, &gms, sim, 30u);
      swat3_sim_step(sim, &(struct swat3_input_state){0});
      if (!cont)
        break;
    }
    CHECK(gr.stopped == 1u && gr.executed_cmds == 21u);
    swat3_movescript_free(&gms);
  }

  free(snap);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  (void)build_minimal_gsm;
  return 0;
}

int main(int argc, char **argv)
{
  if (argc >= 2 && strcmp(argv[1], "--owner") == 0) {
    const char *gd = getenv("SWAT3_TEST_GAMEDATA");
    if (!gd || !*gd)
      return 77;
    return test_owner_corpus(gd);
  }
  CHECK(test_asset_free_spawning_and_specials() == 0);
  CHECK(test_shoothouse_synthetic() == 0);
  CHECK(test_trigger_cause_and_sched_synthetic() == 0);
  CHECK(test_objectives_timers_events_synthetic() == 0);
  CHECK(test_movescript_synthetic() == 0);
  return 0;
}
