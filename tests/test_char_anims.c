/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Regression tests for 12-class *_data.dat catalog, bounded LRU GSA cache,
 * and contextual character pose selection/blending (PAR-G11). */
#include "fmt/swat4_ukx.h"
#include "sim/char_anim.h"
#include "sim/sim.h"
#include "ui/ui.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do {                                                        \
  if (!(c)) {                                                                \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);             \
    return 1;                                                                \
  }                                                                          \
} while (0)

static int ieq_s(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static uint64_t digest(const struct swat3_sim *s)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(s, &r);
  return swat3_replay_digest(&r);
}

static void wr16(uint8_t *p, uint16_t v)
{
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void wr32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
  p[2] = (uint8_t)((v >> 16) & 0xffu);
  p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void wrf32(uint8_t *p, float f)
{
  uint32_t u = 0;
  memcpy(&u, &f, 4);
  wr32(p, u);
}

struct zip_entry_spec {
  const char *name;
  const uint8_t *data;
  size_t len;
};

/* Build an uncompressed store PKZIP archive in memory for VFS unit tests. */
static int build_zip(const struct zip_entry_spec *entries, size_t nentries,
                     uint8_t **out_buf, size_t *out_len)
{
  size_t total = 22u;
  for (size_t i = 0; i < nentries; i++) {
    size_t nl = strlen(entries[i].name);
    total += 30u + nl + entries[i].len + 46u + nl;
  }
  uint8_t *buf = calloc(1, total);
  if (!buf)
    return -1;
  uint32_t *offs = calloc(nentries ? nentries : 1u, sizeof *offs);
  if (!offs) {
    free(buf);
    return -1;
  }

  size_t o = 0;
  for (size_t i = 0; i < nentries; i++) {
    offs[i] = (uint32_t)o;
    size_t nl = strlen(entries[i].name);
    wr32(buf + o, 0x04034b50u);
    wr16(buf + o + 4, 20);
    wr32(buf + o + 18, (uint32_t)entries[i].len);
    wr32(buf + o + 22, (uint32_t)entries[i].len);
    wr16(buf + o + 26, (uint16_t)nl);
    o += 30u;
    memcpy(buf + o, entries[i].name, nl);
    o += nl;
    if (entries[i].len > 0)
      memcpy(buf + o, entries[i].data, entries[i].len);
    o += entries[i].len;
  }

  size_t cd_off = o;
  for (size_t i = 0; i < nentries; i++) {
    size_t nl = strlen(entries[i].name);
    wr32(buf + o, 0x02014b50u);
    wr16(buf + o + 4, 20);
    wr16(buf + o + 6, 20);
    wr32(buf + o + 20, (uint32_t)entries[i].len);
    wr32(buf + o + 24, (uint32_t)entries[i].len);
    wr16(buf + o + 28, (uint16_t)nl);
    wr32(buf + o + 42, offs[i]);
    o += 46u;
    memcpy(buf + o, entries[i].name, nl);
    o += nl;
  }
  size_t cd_sz = o - cd_off;
  wr32(buf + o, 0x06054b50u);
  wr16(buf + o + 8, (uint16_t)nentries);
  wr16(buf + o + 10, (uint16_t)nentries);
  wr32(buf + o + 12, (uint32_t)cd_sz);
  wr32(buf + o + 16, (uint32_t)cd_off);
  o += 22u;

  free(offs);
  *out_buf = buf;
  *out_len = o;
  return 0;
}

/* Build a valid 1-bone v0x0402 synthetic GSA with non-identity root rotation. */
static size_t build_synth_gsa(uint8_t *out, size_t cap, float qz, float qw)
{
  static const uint8_t magic[16] = {
    0xcf,0xd0,0x09,0xa8,0x2a,0x1f,0xd2,0x11,
    0x87,0x49,0,0x20,0xaf,0xe6,0x36,0xee
  };
  const char *bname = "root";
  const size_t bn = 4u;
  /* 30 hdr + (2 + 4 + 4 + 2 + 28) bones + 4 track hdr + 2 trk + 2 nframes + 40+16+2 frame */
  const size_t need = 30u + 2u + 4u + bn + 30u + 4u + 2u + 2u + 40u + 16u + 2u;
  if (cap < need)
    return 0u;
  memset(out, 0, need);
  size_t o = 0;
  memcpy(out + o, magic, 16u);
  wr16(out + 16u, 0x0402u);
  wr16(out + 20u, 15u);
  wr16(out + 24u, 1u);
  wr16(out + 28u, 0u);
  o = 30u;
  wr16(out + o, 1u); o += 2u; /* nbones */
  wr16(out + o, 0u); wr16(out + o + 2u, (uint16_t)bn); o += 4u;
  memcpy(out + o, bname, bn); o += bn;
  wr16(out + o, 0xffffu); o += 2u; /* parent = -1 */
  wrf32(out + o + 24u, 1.0f); /* bind quat w */
  o += 28u;
  wr16(out + o, 0xffffu); wr16(out + o + 2u, 1u); o += 4u;
  wr16(out + o, 0u); o += 2u; /* track 0 */
  wr16(out + o, 1u); o += 2u; /* nframes = 1 */
  wrf32(out + o + 24u, 1.0f); /* frame orientation w */
  o += 40u;
  wrf32(out + o + 8u, qz);
  wrf32(out + o + 12u, qw);
  o += 16u;
  wr16(out + o, 0u); /* events = 0 */
  o += 2u;
  return o;
}

static int test_parsing_and_selection(void)
{
  const char *tac_dat =
    "Transitions\n{\n"
    "  default default 0.15\n"
    "  TAC_Base_0 TAC_Move_F_Slow 0.25\n"
    "}\n"
    "InventoryItems\n{\n"
    "  Glock_Hip TAC_Rem 0 TAC_Hgun_Aim_Low TAC_Hgun_Aim a b c g1 g2 g3 TAC_HGun_Reld\n"
    "  AK47 0 0 TAC_Rifle_Aim_Low TAC_Rifle_Aim a b c g1 g2 g3 TAC_Rifle_Reld\n"
    "}\n"
    "Animations\n{\n"
    "  TAC_Base_0 0 lower 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_CBase_0 0 lower 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Move_F_Slow TAC_Move_F_Slow lower 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Move_F_Fast TAC_Move_F_Fast lower 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Move_F_Slow_W TAC_Move_F_Slow_W lower 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_CMove_F_Slow TAC_CMove_F_Slow lower 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_CMove_F_Fast TAC_CMove_F_Fast lower 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Comply 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Comply_Base_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Secure_Base_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Hide_Cabinet 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Hide_Closet 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Hide_Cabinet_Die 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Hide_Closet_Die 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Flashock_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Flashock_1 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_CFlashock_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Comply_Flashock_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Secure_Flashock_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Overcome_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Overcome_1 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_COvercome_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Comply_Overcome_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Secure_Overcome_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Hit_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Hit_2 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_CHit_2 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Comply_Hit_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Secure_Hit_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Die_F 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Die_B 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Die_L 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Die_R 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_CDie_B 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_HGun_Aim 0 upper 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_HGun_Aim_Low 0 upper 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_HGun_Reld 0 upper 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Rifle_Aim 0 upper 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Rifle_Aim_Low 0 upper 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  TAC_Rifle_Reld 0 upper 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "}\n"
    "StateTable\n{\n"
    "  Standing stop PlayBase(TAC_Base)\n"
    "}\n";
  const char *mod_tac =
    "Transitions\n{\n"
    "  TAC_Base_0 TAC_Move_F_Slow 0.33\n"
    "}\n";
  const char *swt_dat =
    "Transitions\n{\n  default default 0.20\n}\n"
    "InventoryItems\n{\n"
    "  M4 SWT_Rifle_TakeOut SWT_Rifle_PutAway SWT_Rifle_Aim_Low SWT_Rifle_Aim_High a b c g1 g2 g3 SWT_Rifle_Reld_Tac SWT_M4_Reld_fast\n"
    "}\n"
    "Animations\n{\n"
    "  SWT_Base_0 0 lower 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  SWT_Handcuffs_Use 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  SWT_Rifle_Aim_Low 0 upper 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  SWT_Rifle_Aim_High 0 upper 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "  SWT_Rifle_Reld_Tac 0 upper 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n"
    "}\n";
  const char *kid_dat =
    "Transitions\n{\n  default default 0.10\n}\n"
    "InventoryItems\n{\n  None 0 0 0 0 0 0 0 0 0 0 0\n}\n"
    "Animations\n{\n  KID_Base_0 0 full 0 0 (0,0,0,0,0,0,0,0,0) 0 0 0 0 ()\n}\n";

  struct zip_entry_spec files[4] = {
    {"SWATDATA/Data/Classes/TAC_data.dat", (const uint8_t *)tac_dat, strlen(tac_dat)},
    {"SWATDATA/Data/Classes/modTAC_data.dat", (const uint8_t *)mod_tac, strlen(mod_tac)},
    {"SWATDATA/Data/Classes/SWT_data.dat", (const uint8_t *)swt_dat, strlen(swt_dat)},
    {"SWATDATA/Data/Classes/KID_data.dat", (const uint8_t *)kid_dat, strlen(kid_dat)}
  };
  uint8_t *zip_buf = NULL;
  size_t zip_len = 0;
  CHECK(build_zip(files, 4u, &zip_buf, &zip_len) == 0);
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_zip_mem(vfs, zip_buf, zip_len, "synth") == 0);

  struct swat3_anim_catalog *cat = calloc(1, sizeof *cat);
  CHECK(cat && swat3_anim_catalog_load(cat, vfs) == 0);
  CHECK(cat->classes[SWAT3_ACLS_TAC].loaded);
  CHECK(cat->classes[SWAT3_ACLS_SWT].loaded);
  CHECK(cat->classes[SWAT3_ACLS_KID].loaded);
  CHECK(!cat->classes[SWAT3_ACLS_BF1].loaded);

  /* Case-insensitive class prefix resolution + transitions + mod override */
  CHECK(swat3_anim_class_from_prefix("tac_mask") == SWAT3_ACLS_TAC);
  CHECK(swat3_anim_class_from_prefix("SWT_Blue_Rifl") == SWAT3_ACLS_SWT);
  CHECK(swat3_anim_class_from_prefix("glock_hip") == -1);
  CHECK(fabsf(swat3_anim_transition_time(cat, SWAT3_ACLS_TAC,
                                         "tac_base_0", "TAC_MOVE_F_SLOW") - 0.33f) < 0.001f);
  CHECK(fabsf(swat3_anim_transition_time(cat, SWAT3_ACLS_TAC,
                                         "TAC_Base_0", "TAC_Base_0") - 0.15f) < 0.001f);
  /* InventoryItems spelling BF1_Hgun_Aim vs Animations TAC_HGun_Aim */
  CHECK(swat3_anim_find_inv(cat, SWAT3_ACLS_TAC, "glock_shld") != NULL);
  CHECK(swat3_anim_find_anim(cat, SWAT3_ACLS_TAC, "tac_hgun_aim") != NULL);

  struct swat3_anim_selection sel;
  struct swat3_npc n = {0};
  n.active = 1;
  n.role = SWAT3_ROLE_SUSPECT;
  n.state = SWAT3_NPC_IDLE;
  n.health = 100;
  n.armed = 1;

  /* Standing idle + aim low vs high + reload */
  n.pitch_rad = 0.2f;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Base_0") && sel.base_loop == 1 && sel.base_is_crouch == 0);
  CHECK(ieq_s(sel.upper_clip, "TAC_Rifle_Aim") && sel.upper_is_aim == 1);

  n.pitch_rad = -0.3f;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "Glock_ankle", 0, 0, 0, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.upper_clip, "TAC_HGun_Aim_Low") && sel.upper_is_aim == 1);

  n.kit.reload_ticks = 20;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.upper_clip, "TAC_Rifle_Reld") && sel.upper_is_aim == 0);
  n.kit.reload_ticks = 0;

  /* Crouch + fast move + wounded walk */
  n.crouched = 1;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_CBase_0") && sel.base_is_crouch == 1);
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 1, 1, 0, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_CMove_F_Fast") && sel.base_is_crouch == 1);
  n.crouched = 0;

  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 1, 1, 0, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Move_F_Fast"));
  n.health = 25;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 1, 1, 0, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Move_F_Slow_W"));
  n.health = 100;

  /* Hiding closet vs cabinet (full-body => no upper overlay) */
  n.ai_mode = SWAT3_AI_MODE_HIDING;
  n.ai_flags = 0u;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Hide_Cabinet") && sel.upper_clip[0] == '\0');
  n.ai_flags = SWAT3_AI_FLAG_HIDE_CLOSET;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Hide_Closet") && sel.upper_clip[0] == '\0');

  /* Comply -> Comply_Base_0 -> Secure_Base_0 */
  n.ai_mode = SWAT3_AI_MODE_NORMAL;
  n.ai_flags = 0u;
  n.state = SWAT3_NPC_SURRENDERING;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 0, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Comply") && sel.base_loop == 0);
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 1, 0, 0, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Comply_Base_0") && sel.base_loop == 1);
  n.state = SWAT3_NPC_CUFFED;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 0, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Secure_Base_0") && sel.base_loop == 1);

  /* Hit flinch + flash + gas across standing/crouched/comply/secured */
  n.state = SWAT3_NPC_IDLE;
  n.ai_flags = (uint8_t)(2u << SWAT3_AI_FLAG_HIT_DIR_SHIFT);
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 1, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Hit_2") && sel.base_loop == 0);
  n.crouched = 1;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 1, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_CHit_2") && sel.base_is_crouch == 1);
  n.crouched = 0;

  n.stun_sec = 2.0f;
  n.ai_flags = (uint8_t)(2u << SWAT3_AI_FLAG_ANIM_EV_SHIFT) | 1u;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Flashock_1"));
  n.ai_flags = (uint8_t)(3u << SWAT3_AI_FLAG_ANIM_EV_SHIFT);
  n.state = SWAT3_NPC_SURRENDERING;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 0, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Comply_Overcome_0"));
  n.stun_sec = 0.0f;

  /* Directional deaths + hiding deaths + KID missing-death empty clip fallback */
  n.state = SWAT3_NPC_INCAPACITATED;
  n.ai_flags = (uint8_t)(1u << SWAT3_AI_FLAG_HIT_DIR_SHIFT); /* Back */
  n.crouched = 1;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 0, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_CDie_B") && sel.base_is_crouch == 1);
  n.crouched = 0;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 0, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Die_B"));
  n.ai_mode = SWAT3_AI_MODE_HIDING;
  n.ai_flags = SWAT3_AI_FLAG_HIDE_CLOSET;
  swat3_anim_select_clips(cat, SWAT3_ACLS_TAC, &n, "AK47", 0, 0, 0, 0, 0, 0, &sel);
  CHECK(ieq_s(sel.base_clip, "TAC_Hide_Closet_Die"));

  swat3_anim_select_clips(cat, SWAT3_ACLS_KID, &n, NULL, 0, 0, 0, 0, 0, 0, &sel);
  CHECK(sel.base_clip[0] == '\0');

  /* Officer Handcuffs_Use */
  n.state = SWAT3_NPC_IDLE;
  n.role = SWAT3_ROLE_OFFICER;
  n.ai_mode = SWAT3_AI_MODE_NORMAL;
  swat3_anim_select_clips(cat, SWAT3_ACLS_SWT, &n, "M4", 0, 0, 1, 0, 0, 1, &sel);
  CHECK(ieq_s(sel.base_clip, "SWT_Handcuffs_Use") && sel.upper_clip[0] == '\0');

  swat3_anim_catalog_free(cat);
  free(cat);
  swat3_vfs_destroy(vfs);
  free(zip_buf);
  return 0;
}

static int test_lru_cache_and_eviction(void)
{
  const size_t total_clips = SWAT3_ANIM_CACHE_SLOTS + 12u;
  uint8_t gsa_bytes[160];
  size_t gsa_len = build_synth_gsa(gsa_bytes, sizeof gsa_bytes, 0.70710678f, 0.70710678f);
  CHECK(gsa_len > 0u);

  struct zip_entry_spec *specs = calloc(total_clips, sizeof *specs);
  char (*names)[48] = calloc(total_clips, sizeof *names);
  CHECK(specs && names);
  for (size_t i = 0; i < total_clips; i++) {
    snprintf(names[i], sizeof names[i], "SYN_Clip_%03zu.GSA", i);
    specs[i].name = names[i];
    specs[i].data = gsa_bytes;
    specs[i].len = gsa_len;
  }

  uint8_t *zip_buf = NULL;
  size_t zip_len = 0;
  CHECK(build_zip(specs, total_clips, &zip_buf, &zip_len) == 0);
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_zip_mem(vfs, zip_buf, zip_len, "lru") == 0);

  struct swat3_anim_catalog *cat = calloc(1, sizeof *cat);
  CHECK(cat && swat3_anim_catalog_load(cat, vfs) == 0);

  for (size_t i = 0; i < total_clips; i++) {
    char key[32];
    snprintf(key, sizeof key, "SYN_Clip_%03zu", i);
    const struct swat3_gsa *g = swat3_anim_get_gsa(cat, key, 1u);
    CHECK(g != NULL && g->nbones == 1u);
  }
  CHECK(cat->cache_misses == total_clips);
  CHECK(cat->cache_evictions == 12u);
  CHECK(cat->cache_bytes <= SWAT3_ANIM_CACHE_MAX_BYTES);

  /* Recent lookup hits cache; missing clip caches miss cleanly. */
  const struct swat3_gsa *recent = swat3_anim_get_gsa(cat, "SYN_Clip_139", 1u);
  CHECK(recent != NULL && cat->cache_hits == 1u);
  CHECK(swat3_anim_get_gsa(cat, "SYN_Missing", 1u) == NULL);
  uint32_t misses_after = cat->cache_misses;
  CHECK(swat3_anim_get_gsa(cat, "SYN_Missing", 1u) == NULL);
  CHECK(cat->cache_misses == misses_after); /* negative hit */

  swat3_anim_catalog_free(cat);
  free(cat);
  swat3_vfs_destroy(vfs);
  free(zip_buf);
  free(specs);
  free(names);
  return 0;
}

static int test_synth_render_smoke(void)
{
  struct swat3_sim *s = calloc(1, sizeof *s);
  CHECK(s && swat3_sim_init(s, NULL) == 0 &&
        swat3_sim_load_mission(s, "synthetic") == 0);
  CHECK(s->nnpcs >= 2u);
  s->npcs[0].crouched = 1;
  s->npcs[1].state = SWAT3_NPC_SURRENDERING;

  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  struct swat3_canvas c;
  CHECK(swat3_canvas_init(&c, 320, 240) == 0);
  size_t bytes = 320u * 240u * sizeof *c.fb;
  uint32_t *fb0 = malloc(bytes);
  CHECK(fb0 != NULL);

  uint64_t before = digest(s);
  swat3_ui_render(&ui, s, NULL, &c, NULL);
  CHECK(digest(s) == before);
  memcpy(fb0, c.fb, bytes);
  swat3_ui_render(&ui, s, NULL, &c, NULL);
  CHECK(memcmp(fb0, c.fb, bytes) == 0);

  free(fb0);
  swat3_canvas_free(&c);
  swat3_sim_shutdown(s);
  free(s);
  return 0;
}

static int test_owner_retail_catalog_and_render(const char *gd)
{
  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *s = calloc(1, sizeof *s);
  CHECK(v && s && swat3_vfs_mount_gamedata(v, gd) == 0 && swat3_sim_init(s, v) == 0);
  CHECK(s->anim_cat != NULL);

  size_t total_trans = 0, total_inv = 0, total_anims = 0, total_states = 0;
  size_t total_gsas_decoded = 0;
  for (int c = 0; c < SWAT3_ACLS_COUNT; c++) {
    const struct swat3_anim_class_data *cd = &s->anim_cat->classes[c];
    CHECK(cd->loaded);
    total_trans += cd->ntrans;
    total_inv += cd->ninv;
    total_anims += cd->nanims;
    total_states += cd->nstates;
    for (size_t i = 0; i < cd->nanims; i++) {
      const struct swat3_gsa *g =
          swat3_anim_get_gsa(s->anim_cat, cd->anims[i].name, cd->expected_bones);
      CHECK(g != NULL);
      CHECK(g->nbones == cd->expected_bones);
      total_gsas_decoded++;
    }
  }
  printf("owner PAR-G11: 12 classes trans=%zu inv=%zu anims=%zu states=%zu gsas=%zu evictions=%u\n",
         total_trans, total_inv, total_anims, total_states,
         total_gsas_decoded, s->anim_cat->cache_evictions);
  CHECK(total_trans == 97u && total_inv == 113u &&
        total_anims == 821u && total_states == 978u);
  CHECK(total_gsas_decoded == 821u);
  CHECK(s->anim_cat->cache_evictions > 0u);
  CHECK(s->anim_cat->cache_bytes <= SWAT3_ANIM_CACHE_MAX_BYTES);

  /* Every SKINS.DAT character skin prefix resolves to its exact 0..11 class. */
  size_t char_skins = 0;
  for (uint32_t sk = 0; sk < s->roster.nskins; sk++) {
    int expected = swat3_anim_class_from_prefix(s->roster.skins[sk].lod0);
    if (expected < 0)
      expected = swat3_anim_class_from_prefix(s->roster.skins[sk].id);
    if (expected >= 0) {
      CHECK(s->anim_cat->classes[expected].loaded);
      char_skins++;
    }
  }
  CHECK(char_skins == 190u);

  /* Render MissionN (contains civilians, armed suspects, SWAT) across states
   * without mutating simulation state/digest. */
  CHECK(swat3_sim_load_mission(s, "MissionN") == 0);
  int susp = -1, civ = -1;
  for (size_t i = 0; i < s->nnpcs; i++) {
    if (!s->npcs[i].active) continue;
    if (susp < 0 && s->npcs[i].role == SWAT3_ROLE_SUSPECT) susp = (int)i;
    if (civ < 0 && swat3_role_is_noncombatant(s->npcs[i].role)) civ = (int)i;
  }
  CHECK(susp >= 0 && civ >= 0);

  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  struct swat3_canvas c;
  CHECK(swat3_canvas_init(&c, 400, 300) == 0);
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, v);
  size_t bytes = 400u * 300u * sizeof *c.fb;
  uint32_t *snap_fb = malloc(bytes);
  CHECK(snap_fb != NULL);

  s->npcs[susp].crouched = 1;
  s->npcs[civ].state = SWAT3_NPC_SURRENDERING;
  uint64_t before = digest(s);
  swat3_ui_render(&ui, s, NULL, &c, &tc);
  CHECK(digest(s) == before);
  memcpy(snap_fb, c.fb, bytes);
  swat3_ui_render(&ui, s, NULL, &c, &tc);
  CHECK(memcmp(snap_fb, c.fb, bytes) == 0);
  CHECK(ui.anim[susp].cls_idx >= 0);
  CHECK(ui.anim[civ].cls_idx >= 0);
  CHECK(ieq_s(ui.anim[civ].clip_name + 4, "Comply") ||
        ieq_s(ui.anim[civ].clip_name + 4, "Comply_Base_0"));

  /* Advance past Comply clip duration -> transitions cleanly to Comply_Base_0 */
  s->tick += 120u;
  s->npcs[susp].stun_sec = 3.0f;
  s->npcs[susp].ai_flags = (uint8_t)(2u << SWAT3_AI_FLAG_ANIM_EV_SHIFT);
  before = digest(s);
  swat3_ui_render(&ui, s, NULL, &c, &tc);
  CHECK(digest(s) == before);
  CHECK(ui.anim[civ].comply_done == 1u);
  s->tick += 1u;
  swat3_ui_render(&ui, s, NULL, &c, &tc);
  CHECK(ieq_s(ui.anim[civ].clip_name + 4, "Comply_Base_0"));

  /* Incapacitate suspect -> selects directional Die clip cleanly */
  s->npcs[susp].stun_sec = 0.0f;
  s->npcs[susp].state = SWAT3_NPC_INCAPACITATED;
  s->npcs[susp].ai_flags = (uint8_t)(1u << SWAT3_AI_FLAG_HIT_DIR_SHIFT);
  s->tick += 1u;
  before = digest(s);
  swat3_ui_render(&ui, s, NULL, &c, &tc);
  CHECK(digest(s) == before);
  CHECK(ui.anim[susp].death_bones > 0u);

  free(snap_fb);
  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&c);
  swat3_sim_shutdown(s);
  free(s);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_swat4_standing_surrender(const char *install_root)
{
  struct swat4_ukx_anim_set anims = {0};
  struct swat4_ukx_mesh mesh = {0};
  struct swat4_ukx_pose_blend blend = {0};
  struct swat3_vec3 positions[8192];
  struct swat3_gsm posed = {0};
  struct swat4_ukx_mocap_params params = {
    .role = SWAT3_ROLE_SUSPECT,
    .state = SWAT3_NPC_SURRENDERING,
    .state_sec = 0.25f,
  };

  CHECK(swat4_ukx_load_anim_set(install_root, "SWATMaleAnimation", &anims) == 0);
  CHECK(swat4_ukx_load_mesh(install_root, "SWATMaleAnimation", "SwatOfficer", 0, &mesh) == 0);
  int result = swat4_ukx_pose_mocap_gsm_blended(&mesh, &anims, &params, 0.25, &blend,
                                              positions, sizeof positions / sizeof positions[0],
                                              &posed, NULL);
  CHECK(result == 0);
  CHECK(ieq_s(blend.cur_lo, "sComply") && blend.cur_lo_loop == 0);

  memset(&blend, 0, sizeof blend);
  params.state = SWAT3_NPC_ENGAGING;
  params.hit_flinch = 1;
  params.hit_flinch_sec = 0.10f;
  CHECK(swat4_ukx_pose_mocap_gsm_blended(&mesh, &anims, &params, 1.0, &blend,
                                        positions, sizeof positions / sizeof positions[0],
                                        &posed, NULL) == 0);
  CHECK(blend.cur_up[0] && blend.cur_up_frame > 0.0f && blend.blend_t == 1.0f);
  const uint32_t flinch_sig = blend.active_sig;
  params.hit_flinch_sec = 0.0f;
  CHECK(swat4_ukx_pose_mocap_gsm_blended(&mesh, &anims, &params, 1.01, &blend,
                                        positions, sizeof positions / sizeof positions[0],
                                        &posed, NULL) == 0);
  CHECK(blend.active_sig == flinch_sig && blend.blend_t == 0.0f);
  CHECK(ieq_s(blend.prev_up, blend.cur_up) && blend.prev_up_frame > blend.cur_up_frame);

  /* The layered aim applies pitch in world space before the head transform. */
  memset(&blend, 0, sizeof blend);
  params.hit_flinch = 0;
  params.weapon_key = "m4";
  params.aim_pitch_rad = -0.25f;
  struct swat4_ukx_sockets low, high;
  CHECK(swat4_ukx_pose_mocap_gsm_blended(&mesh, &anims, &params, 1.5, &blend,
                                        positions, sizeof positions / sizeof positions[0],
                                        &posed, &low) == 0);
  CHECK(blend.cur_up[0] && blend.cur_is_aim && low.valid);
  params.aim_pitch_rad = 0.25f;
  CHECK(swat4_ukx_pose_mocap_gsm_blended(&mesh, &anims, &params, 1.5, NULL,
                                        positions, sizeof positions / sizeof positions[0],
                                        &posed, &high) == 0);
  CHECK(high.valid);
  const float *q = low.head_wq;
  float c = cosf(0.25f), s = sinf(0.25f);
  const float expected[4] = {
    c * q[0] + s * q[3], c * q[1] - s * q[2],
    c * q[2] + s * q[1], c * q[3] - s * q[0]
  };
  for (size_t i = 0; i < 4u; i++)
    CHECK(fabsf(high.head_wq[i] - expected[i]) < 1e-5f);

  swat4_ukx_free_mesh(&mesh);
  swat4_ukx_free_anim_set(&anims);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "--swat4-owner") == 0) {
    const char *gd = getenv("SWAT4_TEST_GAMEDATA");
    return gd && *gd ? test_swat4_standing_surrender(gd) : 77;
  }
  int owner_only = (argc > 1 && strcmp(argv[1], "--owner") == 0);
  if (!owner_only) {
    CHECK(test_parsing_and_selection() == 0);
    CHECK(test_lru_cache_and_eviction() == 0);
    CHECK(test_synth_render_smoke() == 0);
    return 0;
  }
  const char *gd = getenv("SWAT3_TEST_GAMEDATA");
  if (!gd || !*gd)
    return 77;
  return test_owner_retail_catalog_and_render(gd);
}
