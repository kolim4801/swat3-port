/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "ai/ai.h"
#include "core/replay.h"
#include "fmt/fmt.h"
#include "fmt/swat4_ini.h"
#include "fmt/swat4_ukx.h"
#include "fmt/ue2pkg.h"
#include "net/net.h"
#include "render/decals.h"
#include "render/raster3d.h"
#include "sa/audio.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { \
  fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #x); \
  return 1; \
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
  uint32_t u = 0;
  memcpy(&u, &f, 4u);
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
  mb_ci(b, name_idx); mb_u8(b, 0x3au); mb_ci(b, vec_name);
  mb_f32(b, x); mb_f32(b, y); mb_f32(b, z);
}
static void prop_rot(struct mem_buf *b, int32_t name_idx, int32_t rot_name,
                     int32_t p, int32_t y, int32_t r)
{
  mb_ci(b, name_idx); mb_u8(b, 0x3au); mb_ci(b, rot_name);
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
  mb_ci(b, name_idx); mb_u8(b, 0x22u); mb_u32(b, (uint32_t)v);
}

static int write_file_bytes(const char *path, const void *d, size_t n)
{
  FILE *f = fopen(path, "wb");
  if (!f) return -1;
  size_t w = n ? fwrite(d, 1, n, f) : 0u;
  return fclose(f) || w != n ? -1 : 0;
}

static uint64_t sim_hash(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
}

static uint64_t coop_hash(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_coop_replay(sim, &r);
  return swat3_replay_digest(&r);
}

static void build_synth_uax(struct mem_buf *b)
{
  const char *names[] = { "None", "Engine", "Sound", "CueTest" };
  for (int i = 0; i < 64; i++) mb_u8(b, 0u);
  size_t noff = b->len;
  for (int i = 0; i < 4; i++) {
    int32_t sl = (int32_t)(strlen(names[i]) + 1u);
    mb_ci(b, sl); mb_push(b, names[i], (size_t)sl); mb_u32(b, 0u);
  }
  size_t ioff = b->len;
  mb_ci(b, 1); mb_ci(b, 0); mb_u32(b, 0u); mb_ci(b, 2); /* Sound (-1) */

  /* 44-byte RIFF WAVE + 4096 mono S16LE samples @ 22050 Hz */
  enum { NS = 4096 };
  struct mem_buf wav = {0};
  uint32_t data_bytes = NS * 2u;
  mb_push(&wav, "RIFF", 4u); mb_u32(&wav, 36u + data_bytes);
  mb_push(&wav, "WAVEfmt ", 8u); mb_u32(&wav, 16u);
  mb_u16(&wav, 1u); mb_u16(&wav, 1u); mb_u32(&wav, 22050u);
  mb_u32(&wav, 44100u); mb_u16(&wav, 2u); mb_u16(&wav, 16u);
  mb_push(&wav, "data", 4u); mb_u32(&wav, data_bytes);
  for (int i = 0; i < NS; i++)
    mb_u16(&wav, (uint16_t)(int16_t)(2400 * ((i & 16) ? 1 : -1)));

  size_t soff = b->len;
  mb_vprefix(b, 3u, 0u, 1u);
  mb_ci(b, 0); /* None */
  mb_ci(b, 0); /* ftype */
  mb_u32(b, (uint32_t)(soff + 16u + wav.len)); /* end_offset placeholder */
  mb_ci(b, (int32_t)wav.len);
  mb_push(b, wav.d, wav.len);
  free(wav.d);
  size_t ssz = b->len - soff;

  size_t eoff = b->len;
  mb_ci(b, -1); mb_ci(b, 0); mb_u32(b, 0u); mb_ci(b, 3);
  mb_u32(b, 0x00070001u); mb_ci(b, (int32_t)ssz); mb_ci(b, (int32_t)soff);

  mb_patch32(b, 0u, SWAT4_UE2_MAGIC);
  mb_patch32(b, 4u, 129u | (27u << 16));
  mb_patch32(b, 12u, 4u); mb_patch32(b, 16u, (uint32_t)noff);
  mb_patch32(b, 20u, 1u); mb_patch32(b, 24u, (uint32_t)eoff);
  mb_patch32(b, 28u, 1u); mb_patch32(b, 32u, (uint32_t)ioff);
}

static void build_synth_s4m(struct mem_buf *b)
{
  enum {
    N_NONE, N_ENGINE, N_MODELCLS, N_PSCLS, N_DOORCLS, N_ESCLS, N_ERCLS,
    N_VEC, N_ROT, N_LOC, N_ROTP,
    N_SPGRP, N_ARCHPROP, N_ARCHNAME, N_CHANCE, N_MIN, N_MAX, N_COUNT, N_IRANGE,
    N_GRPA, N_ARCH1, N_M1, N_PS0, N_D0, N_ES0, N_ER0
  };
  const char *names[] = {
    "None", "Engine", "Model", "SwatPlayerStart", "FoodWall_Standard_Door",
    "EnemySpawner", "EnemyRoster",
    "Vector", "Rotator", "Location", "Rotation",
    "SpawnerGroup", "Archetypes", "Archetype", "Chance", "Min", "Max", "Count", "IntegerRange",
    "GroupA", "SynthEnemy", "Model1", "PS0", "Door0", "ES0", "ER0"
  };
  for (int i = 0; i < 64; i++) mb_u8(b, 0u);
  size_t noff = b->len;
  for (int i = 0; i < 26; i++) {
    int32_t sl = (int32_t)(strlen(names[i]) + 1u);
    mb_ci(b, sl); mb_push(b, names[i], (size_t)sl); mb_u32(b, 0u);
  }
  size_t ioff = b->len;
  const int32_t cls_names[5] = { N_MODELCLS, N_PSCLS, N_DOORCLS, N_ESCLS, N_ERCLS };
  for (int i = 0; i < 5; i++) {
    mb_ci(b, N_ENGINE); mb_ci(b, N_NONE); mb_u32(b, 0u); mb_ci(b, cls_names[i]);
  }

  struct mem_buf ed = {0};
  uint32_t e_off[5] = {0}, e_sz[5] = {0};

  /* Exp 0: Model1 (large single open floor + room so officers & co-op fit) */
  e_off[0] = (uint32_t)(b->len + ed.len);
  mb_vprefix(&ed, 3u, 0u, 1u);
  mb_ci(&ed, N_NONE);
  for (int i = 0; i < 41; i++) mb_u8(&ed, 0u);
  mb_vprefix(&ed, 3u, 0u, 5u);
  mb_ci(&ed, 2);
  mb_f32(&ed, 1.f); mb_f32(&ed, 0.f); mb_f32(&ed, 0.f);
  mb_f32(&ed, 0.f); mb_f32(&ed, 1.f); mb_f32(&ed, 0.f);
  mb_ci(&ed, 8);
  const float pts[8][3] = {
    { -500.f, -500.f, 0.f }, { 0.f, -500.f, 0.f }, { 0.f, 500.f, 0.f }, { -500.f, 500.f, 0.f },
    { 500.f, -500.f, 0.f }, { 500.f, 500.f, 0.f },
    { 0.f, -500.f, 200.f }, { 0.f, 500.f, 200.f }
  };
  for (int i = 0; i < 8; i++) for (int k = 0; k < 3; k++) mb_f32(&ed, pts[i][k]);
  mb_ci(&ed, 3);
  const uint8_t nz0[3] = { 0, 1, 0 }, nz1[3] = { 0, 1, 1 };
  for (int n = 0; n < 3; n++) {
    mb_vprefix(&ed, 3u, 2u, 2u);
    mb_f32(&ed, n == 2 ? 1.f : 0.f); mb_f32(&ed, 0.f); mb_f32(&ed, n == 2 ? 0.f : 1.f); mb_f32(&ed, 0.f);
    for (int k = 0; k < 9; k++) mb_u8(&ed, 0u);
    mb_ci(&ed, n * 4); mb_ci(&ed, n);
    for (int k = 0; k < 5; k++) mb_ci(&ed, -1);
    for (int k = 0; k < 32; k++) mb_u8(&ed, 0u);
    mb_u8(&ed, nz0[n]); mb_u8(&ed, nz1[n]); mb_u8(&ed, 4u);
    for (int k = 35; k < 56; k++) mb_u8(&ed, 0u);
  }
  mb_ci(&ed, 3);
  const uint32_t sflags[3] = { 0u, 0u, 0x04000000u };
  for (int s = 0; s < 3; s++) {
    mb_vprefix(&ed, 3u, 1u, 1u);
    mb_ci(&ed, 0); mb_u32(&ed, sflags[s]);
    mb_ci(&ed, 0); mb_ci(&ed, 1); mb_ci(&ed, 0); mb_ci(&ed, 1); mb_ci(&ed, -1); mb_ci(&ed, -1);
    for (int k = 0; k < 20; k++) mb_u8(&ed, 0u);
  }
  mb_ci(&ed, 12);
  const uint16_t vidx[12] = { 0,1,2,3, 1,4,5,2, 1,2,7,6 };
  for (int v = 0; v < 12; v++) { mb_ci(&ed, vidx[v]); mb_ci(&ed, -1); }
  e_sz[0] = (uint32_t)(b->len + ed.len) - e_off[0];

  /* Exp 1: SwatPlayerStart (-200, 0, 64) */
  e_off[1] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_vec3(&ed, N_LOC, N_VEC, -200.f, 0.f, 64.f);
  prop_rot(&ed, N_ROTP, N_ROT, 0, 0, 0);
  mb_ci(&ed, N_NONE);
  e_sz[1] = (uint32_t)(b->len + ed.len) - e_off[1];

  /* Exp 2: Door (0, 0, 64) */
  e_off[2] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_vec3(&ed, N_LOC, N_VEC, 0.f, 0.f, 64.f);
  prop_rot(&ed, N_ROTP, N_ROT, 0, 16384, 0);
  mb_ci(&ed, N_NONE);
  e_sz[2] = (uint32_t)(b->len + ed.len) - e_off[2];

  /* Exp 3: EnemySpawner (220, 0, 64) */
  e_off[3] = (uint32_t)(b->len + ed.len);
  mb_stack_prefix(&ed);
  prop_vec3(&ed, N_LOC, N_VEC, 220.f, 0.f, 64.f);
  prop_obj_name(&ed, N_SPGRP, SWAT4_PROP_NAME, N_GRPA);
  mb_ci(&ed, N_NONE);
  e_sz[3] = (uint32_t)(b->len + ed.len) - e_off[3];

  /* Exp 4: EnemyRoster */
  e_off[4] = (uint32_t)(b->len + ed.len);
  mb_vprefix(&ed, 3u, 0u, 1u);
  prop_obj_name(&ed, N_SPGRP, SWAT4_PROP_NAME, N_GRPA);
  {
    struct mem_buf cb = {0};
    prop_int(&cb, N_MIN, 1); prop_int(&cb, N_MAX, 1); mb_ci(&cb, N_NONE);
    mb_ci(&ed, N_COUNT); mb_u8(&ed, 0x5au); mb_ci(&ed, N_IRANGE);
    mb_u8(&ed, (uint8_t)cb.len); mb_push(&ed, cb.d, cb.len); free(cb.d);

    struct mem_buf ab = {0};
    mb_ci(&ab, 1); prop_int(&ab, N_CHANCE, 100);
    prop_obj_name(&ab, N_ARCHNAME, SWAT4_PROP_NAME, N_ARCH1); mb_ci(&ab, N_NONE);
    mb_ci(&ed, N_ARCHPROP); mb_u8(&ed, 0x59u);
    mb_u8(&ed, (uint8_t)ab.len); mb_push(&ed, ab.d, ab.len); free(ab.d);
  }
  mb_ci(&ed, N_NONE);
  e_sz[4] = (uint32_t)(b->len + ed.len) - e_off[4];

  mb_push(b, ed.d, ed.len);
  free(ed.d);

  size_t exp_off = b->len;
  const int32_t cls_refs[5] = { -1, -2, -3, -4, -5 };
  const int32_t nrefs[5] = { N_M1, N_PS0, N_D0, N_ES0, N_ER0 };
  const uint32_t flags[5] = { 0x00070001u, 0x02070001u, 0x02070001u, 0x02070001u, 0x00070001u };
  for (int i = 0; i < 5; i++) {
    mb_ci(b, cls_refs[i]); mb_ci(b, 0); mb_u32(b, 0u); mb_ci(b, nrefs[i]);
    mb_u32(b, flags[i]); mb_ci(b, (int32_t)e_sz[i]); mb_ci(b, (int32_t)e_off[i]);
  }
  mb_patch32(b, 0u, SWAT4_UE2_MAGIC);
  mb_patch32(b, 4u, 129u | (27u << 16));
  mb_patch32(b, 12u, 26u); mb_patch32(b, 16u, (uint32_t)noff);
  mb_patch32(b, 20u, 5u);  mb_patch32(b, 24u, (uint32_t)exp_off);
  mb_patch32(b, 28u, 5u);  mb_patch32(b, 32u, (uint32_t)ioff);
}

static int ensure_dir(const char *path)
{
  struct stat st;
  if (stat(path, &st) == 0)
    return S_ISDIR(st.st_mode) ? 0 : -1;
  return mkdir(path, 0700);
}

static int test_synthetic_swat4_sim(void)
{
  /* Invalid Ogg Vorbis bytes must be rejected cleanly. */
  struct swat3_pcm bad_pcm = {0};
  const uint8_t junk[16] = "NOT_OGG_VORBIS!";
  CHECK(swat3_fmt_load_ogg(junk, sizeof junk, &bad_pcm) != 0);

  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/srv/storage/tmp";
  char root[256], cdir[280], cs[300], cm[300], csnd[300], cedir[280], ces[300], p[360];
  CHECK(snprintf(root, sizeof root, "%s/s4sim-XXXXXX", tmp) < (int)sizeof root && mkdtemp(root));
  snprintf(cdir, sizeof cdir, "%s/Content", root);
  snprintf(cs, sizeof cs, "%s/System", cdir);
  snprintf(cm, sizeof cm, "%s/Maps", cdir);
  snprintf(csnd, sizeof csnd, "%s/Sounds", cdir);
  snprintf(cedir, sizeof cedir, "%s/ContentExpansion", root);
  snprintf(ces, sizeof ces, "%s/System", cedir);
  CHECK(ensure_dir(cdir) == 0 && ensure_dir(cs) == 0 &&
        ensure_dir(cm) == 0 && ensure_dir(csnd) == 0 &&
        ensure_dir(cedir) == 0 && ensure_dir(ces) == 0);

  const char *missions_ini =
    "[SwatGame.SwatMissionInfo]\n"
    "[SP-SynTest]\nFriendlyName=\"Synthetic Entry\"\nMapFile=SP-SynTest.s4m\n"
    "[SP-SynExp]\nFriendlyName=\"Synthetic Exp\"\nMapFile=SP-SynExp.s4m\n";
  const char *gui_b =
    "[SwatGame.SwatGUIConfig]\nMissionName=SP-SynTest\nFriendlyName=\"Synthetic Entry\"\n";
  const char *gui_e =
    "[SwatGame.SwatGUIConfig]\nMissionName=SP-SynExp\nFriendlyName=\"Synthetic Exp\"\n";
  const char *empty_ini = "";
  const char *eq_ini =
    "[SwatEquipment.M4A1MG]\nFriendlyName=\"Carbine\"\nPlayerAmmoOption=SwatAmmo.M4A1MG_FMJ\nMagazineSize=30\n"
    "[SwatEquipment.ColtM1911HG]\nFriendlyName=\"Pistol\"\nPlayerAmmoOption=SwatAmmo.ColtM1911HG_FMJ\nMagazineSize=8\n"
    "[SwatDesignerEquipment.SynthEnemy]\nPrimaryWeapon=SwatEquipment.M4A1MG\n";
  const char *spk_ini =
    "[IGSoundEffectsSubsystem.Speakers]\n"
    "Speaker=(SpeakerId=dis,SpeakerString=\"Dispatch\",PreFormatting=\"[c=ffff00][b]\",PostFormatting=\"[\\b]\")\n";
  const char *sfx_ini =
    "[SynCue_1]\n"
    "FlaggedSounds=(SoundToPlay=Sound'SynSnd.CueTest',Flag=0)\n"
    "Speaker=dis\n"
    "Caption=[b]Confirm entry.[/b]\n";
  const char *conv_ini =
    "[SwatGame.ConversationManager]\n"
    "[SynConv]\nLine=(Speaker=dis,Speech=SynCue_1)\n";

  snprintf(p, sizeof p, "%s/SwatMissions.ini", cs); CHECK(write_file_bytes(p, missions_ini, strlen(missions_ini)) == 0);
  snprintf(p, sizeof p, "%s/DefSwatGUIState.ini", cs); CHECK(write_file_bytes(p, gui_b, strlen(gui_b)) == 0);
  snprintf(p, sizeof p, "%s/MissionObjectives.ini", cs); CHECK(write_file_bytes(p, empty_ini, 0) == 0);
  snprintf(p, sizeof p, "%s/ObjectiveSpecs.ini", cs); CHECK(write_file_bytes(p, empty_ini, 0) == 0);
  snprintf(p, sizeof p, "%s/ObjectiveSpecs.int", cs); CHECK(write_file_bytes(p, empty_ini, 0) == 0);
  snprintf(p, sizeof p, "%s/Leadership.ini", cs); CHECK(write_file_bytes(p, empty_ini, 0) == 0);
  snprintf(p, sizeof p, "%s/SwatEquipment.ini", cs); CHECK(write_file_bytes(p, eq_ini, strlen(eq_ini)) == 0);
  snprintf(p, sizeof p, "%s/Speakers.ini", cs); CHECK(write_file_bytes(p, spk_ini, strlen(spk_ini)) == 0);
  snprintf(p, sizeof p, "%s/SoundEffects.ini", cs); CHECK(write_file_bytes(p, sfx_ini, strlen(sfx_ini)) == 0);
  snprintf(p, sizeof p, "%s/Conversations.ini", cs); CHECK(write_file_bytes(p, conv_ini, strlen(conv_ini)) == 0);

  snprintf(p, sizeof p, "%s/DefSwatGUIState.ini", ces); CHECK(write_file_bytes(p, gui_e, strlen(gui_e)) == 0);
  snprintf(p, sizeof p, "%s/SwatMissions.ini", ces); CHECK(write_file_bytes(p, empty_ini, 0) == 0);
  snprintf(p, sizeof p, "%s/MissionObjectives.ini", ces); CHECK(write_file_bytes(p, empty_ini, 0) == 0);
  snprintf(p, sizeof p, "%s/ObjectiveSpecs.ini", ces); CHECK(write_file_bytes(p, empty_ini, 0) == 0);
  snprintf(p, sizeof p, "%s/ObjectiveSpecs.int", ces); CHECK(write_file_bytes(p, empty_ini, 0) == 0);
  snprintf(p, sizeof p, "%s/Leadership.ini", ces); CHECK(write_file_bytes(p, empty_ini, 0) == 0);
  snprintf(p, sizeof p, "%s/SwatEquipment.ini", ces); CHECK(write_file_bytes(p, empty_ini, 0) == 0);

  struct mem_buf s4b = {0}, uaxb = {0};
  build_synth_s4m(&s4b);
  build_synth_uax(&uaxb);
  snprintf(p, sizeof p, "%s/SP-SynTest.s4m", cm); CHECK(write_file_bytes(p, s4b.d, s4b.len) == 0);
  snprintf(p, sizeof p, "%s/SP-SynExp.s4m", cm); CHECK(write_file_bytes(p, s4b.d, s4b.len) == 0);
  snprintf(p, sizeof p, "%s/SynSnd.uax", csnd); CHECK(write_file_bytes(p, uaxb.d, uaxb.len) == 0);
  free(s4b.d);
  free(uaxb.d);

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim *sim_b = calloc(1, sizeof *sim_b);
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(sim && sim_b && snap);
  CHECK(swat3_sim_init(sim, NULL) == 0);
  CHECK(swat3_sim_mount_swat4(sim, root) == 0);
  CHECK(swat3_sim_init(sim_b, NULL) == 0);
  CHECK(swat3_sim_mount_swat4(sim_b, root) == 0);
  CHECK(swat3_sim_career_count(sim) == 2u);
  CHECK(swat3_sim_career_chapter(sim, 0) &&
        strcmp(swat3_sim_career_chapter(sim, 0)->title, "SWAT 4") == 0);
  CHECK(swat3_sim_career_chapter(sim, 1) &&
        strcmp(swat3_sim_career_chapter(sim, 1)->title, "The Stetchkov Syndicate") == 0);

  struct swat3_audio *audio = swat3_audio_create(NULL);
  CHECK(audio != NULL);
  CHECK(swat3_audio_mount_swat4(audio, root) == 0);
  sim->sound_sink = swat3_audio_event;
  sim->sound_ctx = audio;

  CHECK(swat3_sim_load_mission(sim, "SP-SynTest") == 0);
  CHECK((sim->swat4.flags & SWAT4_SIM_ACTIVE) != 0u);
  CHECK(sim->loaded == 1 && sim->nnpcs >= 5u);
  CHECK(sim->score.suspects_total >= 1);

  /* Audio conversation + caption + PCM mixing */
  swat3_sim_emit_sound(sim, SWAT3_SA_RADIO, sim->player.pos, -1, "@SWAT4:SynConv");
  struct swat3_input_state idle = {0};
  swat3_sim_step(sim, &idle);
  swat3_audio_update(audio, sim, 1, 0);
  int16_t lr[1024] = {0};
  swat3_audio_mix(audio, lr, 512);
  const char *cap = swat3_audio_caption(audio);
  CHECK(cap && strstr(cap, "Dispatch: Confirm entry.") != NULL);
  int nz = 0;
  for (int i = 0; i < 1024; i++) {
    if (lr[i] != 0) nz++;
  }
  CHECK(nz > 10);

  /* Locate Red 1, Blue 1, and suspect */
  int red1 = -1, blue1 = -1, sus = -1;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (!sim->npcs[i].active) continue;
    if (sim->npcs[i].role == SWAT3_ROLE_OFFICER) {
      int sl = swat3_sim_officer_slot_of_npc(sim, i);
      if (sl == 1) red1 = (int)i;
      if (sl == 3) blue1 = (int)i;
    } else if (sim->npcs[i].role == SWAT3_ROLE_SUSPECT && sus < 0) {
      sus = (int)i;
    }
  }
  CHECK(red1 >= 0 && blue1 >= 0 && sus >= 0);

  /* Red Move vs Blue Hold on Zulu Go-Code */
  sim->player.yaw_rad = 0.0f;
  swat4_sim_issue_team_command(sim, SWAT4_TEAM_BLUE, SWAT3_CMD_COVER_HOLD, 0);
  swat4_sim_issue_team_command(sim, SWAT4_TEAM_RED, SWAT3_CMD_MOVE_CLEAR, 0);
  float red_x0 = sim->npcs[red1].pos.x;
  float blue_x0 = sim->npcs[blue1].pos.x;
  for (int t = 0; t < 20; t++)
    swat3_sim_step(sim, &idle);
  CHECK(sim->npcs[red1].pos.x > red_x0 + 10.0f);
  CHECK(fabsf(sim->npcs[blue1].pos.x - blue_x0) < 1.0f);

  /* Queue Blue on Zulu -> Blue stays stationary until Go-Code fires */
  swat4_sim_issue_team_command(sim, SWAT4_TEAM_BLUE, SWAT3_CMD_MOVE_CLEAR, 1);
  blue_x0 = sim->npcs[blue1].pos.x;
  for (int t = 0; t < 15; t++)
    swat3_sim_step(sim, &idle);
  CHECK(fabsf(sim->npcs[blue1].pos.x - blue_x0) < 1.0f);
  CHECK(swat4_sim_execute_go_code(sim) >= 1);
  for (int t = 0; t < 20; t++)
    swat3_sim_step(sim, &idle);
  CHECK(sim->npcs[blue1].pos.x > blue_x0 + 10.0f);

  /* Sierra 1 Sniper Overwatch sighting + engage */
  struct swat3_vec3 sp_vantage = {
    sim->npcs[sus].pos.x - 40.0f,
    sim->npcs[sus].pos.y + 80.0f,
    sim->npcs[sus].pos.z
  };
  CHECK(swat4_sim_configure_sniper(sim, sp_vantage) == 0);
  swat3_sim_step(sim, &idle);
  CHECK((sim->swat4.sniper_state & 2u) != 0u && sim->sniper_sighted_idx == sus);
  CHECK(swat4_sim_sniper_engage(sim) == 0);
  CHECK(sim->npcs[sus].health < 100);

  /* 10-player co-op + Snapshot roundtrip & deterministic hash match */
  CHECK(swat3_sim_prepare_ten_player_coop(sim) == 0);
  int offs = 0;
  for (size_t i = 0; i < sim->nnpcs; i++)
    if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER) offs++;
  CHECK(offs == 9);
  struct swat3_input_state slots[10];
  memset(slots, 0, sizeof slots);
  swat3_sim_step_coop(sim, 0x3ffu, slots, 10);

  size_t active = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (!sim->npcs[i].active)
      continue;
    active++;
    sim->npc_has_alert[i] = 1u;
    sim->npc_reload_ticks[i] = 120u;
    sim->npc_burst_left[i] = 7u;
    sim->npc_shots_in_mag[i] = 95u;
    sim->npc_patrol_pause[i] = 200u;
    sim->npc_alert_pos[i] = active == 1u
        ? (struct swat3_vec3){ 50000.5f, 32.25f, -40000.75f }
        : (struct swat3_vec3){ 16.0f * active, 32.0f, -48.0f };
  }
  CHECK(active >= 10u);
  swat3_sim_export_snapshot(sim, snap);
  CHECK(swat3_sim_import_snapshot(sim_b, snap) == 0);
  CHECK(sim_b->nnpcs == sim->nnpcs);
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (!sim->npcs[i].active)
      continue;
    CHECK(sim_b->npcs[i].active);
    CHECK(sim_b->npc_has_alert[i] == sim->npc_has_alert[i]);
    CHECK(sim_b->npc_reload_ticks[i] == 120u);
    CHECK(sim_b->npc_burst_left[i] == 7u);
    CHECK(sim_b->npc_shots_in_mag[i] == 95u);
    CHECK(sim_b->npc_patrol_pause[i] == 200u);
    CHECK(sim_b->npc_alert_pos[i].x == sim->npc_alert_pos[i].x);
    CHECK(sim_b->npc_alert_pos[i].y == sim->npc_alert_pos[i].y);
    CHECK(sim_b->npc_alert_pos[i].z == sim->npc_alert_pos[i].z);
  }
  CHECK(sim_hash(sim_b) == sim_hash(sim));
  CHECK(coop_hash(sim_b) == coop_hash(sim));

  /* A combat snapshot restores AI state in both empty and same-map receivers. */
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  swat3_sim_set_difficulty(sim, 1);
  const struct swat3_input_state walk = { .move_y = 1.0f };
  for (int t = 0; t < 30 && sim->player_trail_count < 2u; t++)
    swat3_sim_step(sim, &walk);
  CHECK(sim->player_trail_count >= 2u);
  sim->npc_reload_ticks[2] = 18u;
  sim->npc_burst_left[2] = 2u;
  sim->npc_shots_in_mag[2] = 11u;
  sim->npc_patrol_pause[2] = 9u;
  sim->npc_has_alert[2] = 1u;
  sim->npc_alert_pos[2] = sim->player.pos;
  sim->officer_stuck_ticks[0] = 45u;
  swat3_sim_export_snapshot(sim, snap);

  struct swat3_sim *fresh = calloc(1, sizeof *fresh);
  CHECK(fresh && swat3_sim_init(fresh, NULL) == 0);
  CHECK(swat3_sim_mount_swat4(fresh, root) == 0 && fresh->loaded == 0);
  CHECK(swat3_sim_load_mission(sim_b, "synthetic") == 0);
  sim_b->npc_reload_ticks[2] = 4u;
  sim_b->npc_burst_left[2] = 1u;
  sim_b->officer_stuck_ticks[0] = 77u;
  sim_b->npc_has_alert[2] = 0u;
  CHECK(swat3_sim_import_snapshot(fresh, snap) == 0);
  CHECK(swat3_sim_import_snapshot(sim_b, snap) == 0);
  CHECK(sim_hash(sim) == sim_hash(fresh));
  CHECK(sim_hash(sim) == sim_hash(sim_b));
  CHECK(coop_hash(sim) == coop_hash(fresh));
  CHECK(coop_hash(sim) == coop_hash(sim_b));
  for (int t = 0; t < 60; t++) {
    swat3_sim_step(sim, &idle);
    swat3_sim_step(fresh, &idle);
    swat3_sim_step(sim_b, &idle);
  }
  CHECK(sim_hash(sim) == sim_hash(fresh));
  CHECK(sim_hash(sim) == sim_hash(sim_b));
  CHECK(coop_hash(sim) == coop_hash(fresh));
  CHECK(coop_hash(sim) == coop_hash(sim_b));
  swat3_sim_shutdown(fresh);
  free(fresh);

  /* Reloading the synthetic mission resets transient AI state. */
  sim->npc_reload_ticks[2] = 18u;
  sim->npc_burst_left[2] = 2u;
  sim->npc_shots_in_mag[2] = 11u;
  sim->npc_patrol_pause[2] = 9u;
  sim->npc_has_alert[2] = 1u;
  sim->officer_stuck_ticks[0] = 45u;
  sim->player_trail_count = 2u;
  CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
  CHECK(sim->npc_reload_ticks[2] == 0u);
  CHECK(sim->npc_burst_left[2] == 0u);
  CHECK(sim->npc_shots_in_mag[2] == 0u);
  CHECK(sim->npc_patrol_pause[2] == 0u);
  CHECK(sim->npc_has_alert[2] == 0u);
  CHECK(sim->officer_stuck_ticks[0] == 0u);
  CHECK(sim->player_trail_count == 1u);

  swat3_audio_destroy(audio);
  swat3_sim_shutdown(sim);
  swat3_sim_shutdown(sim_b);
  free(snap);
  free(sim_b);
  free(sim);

  const char *sys_f[] = {
    "SwatMissions.ini", "DefSwatGUIState.ini", "MissionObjectives.ini",
    "ObjectiveSpecs.ini", "ObjectiveSpecs.int", "Leadership.ini",
    "SwatEquipment.ini", "Speakers.ini", "SoundEffects.ini", "Conversations.ini"
  };
  for (size_t i = 0; i < 10; i++) {
    snprintf(p, sizeof p, "%s/%s", cs, sys_f[i]); unlink(p);
  }
  const char *exp_f[] = {
    "DefSwatGUIState.ini", "SwatMissions.ini", "MissionObjectives.ini",
    "ObjectiveSpecs.ini", "ObjectiveSpecs.int", "Leadership.ini", "SwatEquipment.ini"
  };
  for (size_t i = 0; i < 7; i++) {
    snprintf(p, sizeof p, "%s/%s", ces, exp_f[i]); unlink(p);
  }
  snprintf(p, sizeof p, "%s/SP-SynTest.s4m", cm); unlink(p);
  snprintf(p, sizeof p, "%s/SP-SynExp.s4m", cm); unlink(p);
  snprintf(p, sizeof p, "%s/SynSnd.uax", csnd); unlink(p);
  rmdir(cm); rmdir(cs); rmdir(csnd); rmdir(cdir);
  rmdir(ces); rmdir(cedir); rmdir(root);
  return 0;
}

static int test_owner_swat4_sim(int argc, char **argv)
{
  const char *s3 = getenv("SWAT3_TEST_GAMEDATA");
  if (!s3 || !*s3) return 77;
  const char *s4 = getenv("SWAT4_TEST_GAMEDATA");
  if (!s4 || !*s4) {
    struct stat st;
    if (stat("/srv/storage/games/swat4-gold/Content/System/SwatMissions.ini", &st) == 0)
      s4 = "/srv/storage/games/swat4-gold";
    else
      return 77;
  }
  CHECK(argc == 4); /* --owner RelayRecovery ServiceCorridor */

  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, s3) == 0);
  CHECK(swat3_vfs_mount_mission_pack(vfs, argv[2]) == 0);
  CHECK(swat3_vfs_mount_mission_pack(vfs, argv[3]) == 0);

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim *sim_b = calloc(1, sizeof *sim_b);
  struct swat3_sim_snapshot *snap = calloc(1, sizeof *snap);
  CHECK(sim && sim_b && snap);
  CHECK(swat3_sim_init(sim, vfs) == 0);
  CHECK(swat3_sim_prepend_campaign(sim, "Installed Missions") == 0);
  CHECK(swat3_sim_career_count(sim) == 36u);

  CHECK(swat3_sim_mount_swat4(sim, s4) == 0);
  CHECK(swat3_sim_career_count(sim) == 56u);
  CHECK(sim->nmissions >= 57u);
  CHECK(swat3_sim_career_chapter(sim, 36) &&
        strcmp(swat3_sim_career_chapter(sim, 36)->title, "SWAT 4") == 0);
  CHECK(swat3_sim_career_chapter(sim, 49) &&
        strcmp(swat3_sim_career_chapter(sim, 49)->title, "The Stetchkov Syndicate") == 0);

  struct swat3_vfs *vfs_b = swat3_vfs_create();
  CHECK(vfs_b && swat3_vfs_mount_gamedata(vfs_b, s3) == 0);
  CHECK(swat3_vfs_mount_mission_pack(vfs_b, argv[2]) == 0);
  CHECK(swat3_vfs_mount_mission_pack(vfs_b, argv[3]) == 0);
  CHECK(swat3_sim_init(sim_b, vfs_b) == 0);
  CHECK(swat3_sim_prepend_campaign(sim_b, "Installed Missions") == 0);
  CHECK(swat3_sim_mount_swat4(sim_b, s4) == 0);

  struct swat3_audio *audio = swat3_audio_create(vfs);
  CHECK(audio != NULL && swat3_audio_mount_swat4(audio, s4) == 0);
  sim->sound_sink = swat3_audio_event;
  sim->sound_ctx = audio;

  struct swat3_tex_cache *tc = calloc(1, sizeof *tc);
  struct swat3_canvas canvas = {0};
  CHECK(tc && swat3_canvas_init(&canvas, 320u, 240u) == 0);
  swat3_tex_cache_init(tc, vfs);
  swat3_tex_cache_set_swat4(tc, s4);

  /* Load SP-Training, SP-FoodWall (Base), and SP-Arcade (Stetchkov Expansion) */
  static const char *const k_maps[3] = { "SP-Training", "SP-FoodWall", "SP-Arcade" };
  struct swat3_input_state idle = {0};
  for (int mi = 0; mi < 3; mi++) {
    CHECK(swat3_sim_load_mission(sim, k_maps[mi]) == 0);
    CHECK((sim->swat4.flags & SWAT4_SIM_ACTIVE) != 0u);
    CHECK(sim->loaded == 1 && sim->sa.ncells >= 1);
    swat3_tex_cache_use_map(tc, sim->loaded_map);
    swat3_canvas_clear(&canvas, 0x101820ffu);
    struct swat3_camera cam = {
      .pos = { sim->player.pos.x, sim->player.pos.y + 60.0f, sim->player.pos.z },
      .yaw_rad = sim->player.yaw_rad, .pitch_rad = 0.0f, .fov_y_deg = 65.0f
    };
    swat3_canvas_draw_scn(&canvas, &cam, &sim->scn, sim->sub_xfms,
                          sim->scn.nsubmodels, tc);
    int nonbg = 0;
    for (size_t p = 0; p < 320u * 240u; p++)
      if (canvas.zb[p] > 0.0f) nonbg++;
    CHECK(nonbg >= 500);
    if (mi == 0) {
      swat3_sim_step(sim, &idle);
      swat3_audio_update(audio, sim, 1, 0);
      int16_t lr[1024] = {0};
      swat3_audio_mix(audio, lr, 512);
      const char *cap = swat3_audio_caption(audio);
      CHECK(cap && cap[0] != '\0');
    }
  }
  CHECK(tc->count > 0u);

  /* Verify Red/Blue/Zulu, Sierra Sniper, 10P co-op & snapshot on SP-Arcade */
  CHECK(sim->score.suspects_total >= 1);
  swat4_sim_issue_team_command(sim, SWAT4_TEAM_RED, SWAT3_CMD_OPEN_CLEAR, 0);
  swat4_sim_issue_team_command(sim, SWAT4_TEAM_BLUE, SWAT3_CMD_MOVE_CLEAR, 1);
  for (int t = 0; t < 10; t++)
    swat3_sim_step(sim, &idle);
  CHECK(swat4_sim_execute_go_code(sim) >= 1);
  CHECK(swat3_sim_prepare_ten_player_coop(sim) == 0);

  swat3_sim_export_snapshot(sim, snap);
  CHECK(swat3_sim_import_snapshot(sim_b, snap) == 0);
  CHECK(sim_hash(sim_b) == sim_hash(sim));

  /* Verify SWAT 4 world texture resolution, 3D UKX weapons/characters, L/R handedness,
   * FALL_IN 180-degree turn stability, and ledge-drop AI walk guard on SP-FoodWall. */
  CHECK(swat3_sim_load_mission(sim, "SP-FoodWall") == 0);
  CHECK(sim->scn.nplanes > 65535u && sim->scn.npolys > 70000u);
  for (uint32_t pi = 0; pi < sim->scn.npolys; pi++)
    CHECK(sim->scn.polys[pi].plane_idx < sim->scn.nplanes);
  CHECK(sim->scn.polys[70000].plane_idx >= 65536u);
  swat3_tex_cache_use_map(tc, sim->loaded_map);
  {
    char seen[512][80];
    size_t nseen = 0, fb32 = 0;
    for (uint32_t pi = 0; pi < sim->scn.npolys && nseen < 512u; pi++) {
      const char *tn = sim->scn.polys[pi].tex_name;
      if (!tn[0] || !swat3_bsp_face_drawable(&sim->scn.polys[pi]))
        continue;
      int dup = 0;
      for (size_t s = 0; s < nseen; s++) {
        if (strcasecmp(seen[s], tn) == 0) { dup = 1; break; }
      }
      if (dup)
        continue;
      snprintf(seen[nseen++], sizeof seen[0], "%s", tn);
      const struct swat3_tex_entry *te = swat3_tex_cache_world_entry(tc, tn);
      CHECK(te != NULL && te->img.w > 0u && te->img.h > 0u);
      if (te->img.w <= 32u && te->img.h <= 32u)
        fb32++;
    }
    /* Full un-truncated 256k-poly SP-FoodWall exposes ~368 unique materials including
     * 9 genuine retail 32x32 flat-white/switch/cable .utx textures + ms_ultra_dull_shader. */
    CHECK(nseen > 200u && fb32 <= 16u);
  }
  {
    const struct swat4_ukx_mesh *wpn = swat3_tex_cache_get_swat4_weapon_ukx(tc, "M4A1MG");
    CHECK(wpn != NULL && wpn->gsm.ntris > 500u);
    const struct swat4_ukx_mesh *chr = swat3_tex_cache_get_swat4_char_ukx(
        tc, SWAT3_ROLE_OFFICER, 1);
    CHECK(chr != NULL && chr->gsm.ntris > 500u && chr->npoints <= 8192u);
    struct swat3_vec3 *posed_pts = calloc(8192u, sizeof *posed_pts);
    CHECK(posed_pts != NULL);
    struct swat3_gsm posed = {0};
    CHECK(swat4_ukx_pose_gsm(chr, SWAT4_UKX_POSE_READY, 0.0f, 0.0f,
                             posed_pts, 8192u, &posed) == 0);
    CHECK(posed.ntris > 500u && (posed.bmax.y - posed.bmin.y) > 40.0f);
    free(posed_pts);
  }
  {
    swat3_sim_issue_command(sim, SWAT3_CMD_FALL_IN);
    for (int t = 0; t < 20; t++)
      swat3_sim_step(sim, &idle);
    struct swat3_vec3 before[4] = {0};
    size_t noff = 0;
    for (size_t i = 0; i < sim->nnpcs && noff < 4u; i++) {
      if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER)
        before[noff++] = sim->npcs[i].pos;
    }
    CHECK(noff == 4u);
    for (int t = 0; t < 16; t++) {
      struct swat3_input_state turn_in = { .look_dx = 43.6332f };
      swat3_sim_step(sim, &turn_in);
    }
    for (int t = 0; t < 40; t++)
      swat3_sim_step(sim, &idle);
    size_t idx = 0;
    for (size_t i = 0; i < sim->nnpcs && idx < 4u; i++) {
      if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER) {
        float mv = hypotf(sim->npcs[i].pos.x - before[idx].x,
                          sim->npcs[i].pos.z - before[idx].z);
        CHECK(mv <= 36.0f);
        idx++;
      }
    }
    /* Real >18" porch-to-yard drop guard check on MissionA (walk succeeds, walk_ai blocks) */
    CHECK(swat3_sim_load_mission(sim, "MissionA") == 0);
    swat3_tex_cache_use_map(tc, sim->loaded_map);
    {
      const struct swat3_tex_entry *sid = swat3_tex_cache_world_entry(tc, "a_siding");
      const struct swat3_tex_entry *lwn = swat3_tex_cache_world_entry(tc, "a_lawn");
      const struct swat3_tex_entry *wfl = swat3_tex_cache_world_entry(tc, "a_woodfloor2");
      const struct swat3_tex_entry *dor = swat3_tex_cache_world_entry(tc, "a_door");
      CHECK(sid && sid->img.w >= 128u && sid->img.h >= 128u);
      CHECK(lwn && lwn->img.w >= 128u && lwn->img.h >= 128u);
      CHECK(wfl && wfl->img.w >= 128u && wfl->img.h >= 128u);
      CHECK(dor && dor->img.w >= 128u && dor->img.h >= 128u);
      const struct swat4_ukx_mesh *mp5 = swat3_tex_cache_get_swat4_weapon_ukx(tc, "mp5");
      const struct swat4_ukx_mesh *sg  = swat3_tex_cache_get_swat4_weapon_ukx(tc, "benelli");
      const struct swat4_ukx_mesh *hg  = swat3_tex_cache_get_swat4_weapon_ukx(tc, "1911");
      CHECK(mp5 && mp5->gsm.ntris > 500u);
      CHECK(sg  && sg->gsm.ntris > 500u && sg != mp5);
      CHECK(hg  && hg->gsm.ntris > 300u && hg != mp5);

      /* Verify 3rd-person SWATgear_sm helmets, weapons, Stealth pose & sockets */
      const struct swat3_gsm *helm = swat3_tex_cache_get_swat4_gear_gsm(
          tc, "SWATkevlarHelmetGoggles");
      const struct swat3_gsm *w3_m4  = swat3_tex_cache_get_swat4_3p_weapon_gsm(tc, "m4");
      const struct swat3_gsm *w3_mp5 = swat3_tex_cache_get_swat4_3p_weapon_gsm(tc, "mp5");
      const struct swat3_gsm *w3_sg  = swat3_tex_cache_get_swat4_3p_weapon_gsm(tc, "benelli");
      const struct swat3_gsm *w3_hg  = swat3_tex_cache_get_swat4_3p_weapon_gsm(tc, "1911");
      const struct swat3_gsm *w3_ak  = swat3_tex_cache_get_swat4_3p_weapon_gsm(tc, "ak47");
      CHECK(helm && helm->ntris > 500u);
      CHECK(w3_m4  && w3_m4->ntris > 300u);
      CHECK(w3_mp5 && w3_mp5->ntris > 300u && w3_mp5 != w3_m4);
      CHECK(w3_sg  && w3_sg->ntris > 300u  && w3_sg  != w3_m4);
      CHECK(w3_hg  && w3_hg->ntris > 100u  && w3_hg  != w3_m4);
      CHECK(w3_ak  && w3_ak->ntris > 300u  && w3_ak  != w3_m4);

      const struct swat4_ukx_mesh *off_chr = swat3_tex_cache_get_swat4_char_ukx(
          tc, SWAT3_ROLE_OFFICER, 1);
      struct swat3_vec3 *c_pts = calloc(8192u, sizeof *c_pts);
      struct swat3_vec3 *g_pts = calloc(4096u, sizeof *g_pts);
      CHECK(off_chr && c_pts && g_pts);
      struct swat3_gsm c_posed = {0}, g_posed = {0};
      struct swat4_ukx_sockets socks = {0};
      CHECK(swat4_ukx_pose_gsm_ex(off_chr, SWAT4_UKX_POSE_STEALTH, 0.0f, 0.1f,
                                  c_pts, 8192u, &c_posed, &socks) == 0);
      CHECK(socks.valid == 1);
      CHECK(swat4_ukx_transform_head_gear(helm, &socks, &c_posed,
                                          g_pts, 4096u, &g_posed) == 0);
      CHECK(g_posed.ntris == helm->ntris && g_posed.pos[0].y > 45.0f);
      CHECK(swat4_ukx_transform_hand_weapon(w3_m4, &socks, 0.1f, &c_posed,
                                            g_pts, 4096u, &g_posed) == 0);
      CHECK(g_posed.ntris == w3_m4->ntris);
      CHECK(swat4_ukx_transform_floor_drop(w3_ak, g_pts, 4096u, &g_posed) == 0);
      CHECK((g_posed.bmax.y - g_posed.bmin.y) < 12.0f);

      const struct swat4_ukx_anim_set *anims = swat3_tex_cache_get_swat4_char_anims(tc);
      CHECK(anims != NULL && anims->nseqs >= 50u);
      CHECK(off_chr->sock_grip.valid == 1u && off_chr->sock_grip_sg.valid == 1u &&
            off_chr->sock_head.valid == 1u);
      struct swat3_vec3 *w0_pts = calloc(8192u, sizeof *w0_pts);
      struct swat3_vec3 *w1_pts = calloc(8192u, sizeof *w1_pts);
      CHECK(w0_pts && w1_pts);
      struct swat4_ukx_mocap_params mp0 = {
        .role = SWAT3_ROLE_OFFICER, .state = SWAT3_NPC_IDLE,
        .moving = 1, .move_dir = SWAT4_UKX_DIR_FWD,
        .stride_cycles = 0.0f, .weapon_key = "m4"
      };
      struct swat4_ukx_mocap_params mp1 = mp0;
      mp1.stride_cycles = 0.45f;
      struct swat3_gsm m_posed0 = {0}, m_posed1 = {0};
      struct swat4_ukx_sockets msocks = {0};
      CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mp0, w0_pts, 8192u, &m_posed0, &msocks) == 0);
      CHECK(msocks.valid == 1 && msocks.has_grip_q == 1 && msocks.has_wpn_coords == 1);
      CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mp1, w1_pts, 8192u, &m_posed1, &msocks) == 0);
      float max_stride_delta = 0.0f;
      for (uint32_t vi = 0; vi < off_chr->npoints; vi++) {
        float dv = hypotf(w0_pts[vi].z - w1_pts[vi].z, w0_pts[vi].y - w1_pts[vi].y);
        if (dv > max_stride_delta) max_stride_delta = dv;
      }
      CHECK(max_stride_delta > 8.0f);

      /* Verify natural 2-handed forward alignment (-Z_gsm is character forward):
       * muzzle extends forward of r_hand_gsm, buttstock sits behind r_hand_gsm,
       * and long-gun foregrip passes directly through l_hand_gsm (< 4.5"). */
      const struct { const char *key; const struct swat3_gsm *mesh; int two_hand_long; } k_chk[] = {
        { "m4",      w3_m4,  1 },
        { "mp5",     w3_mp5, 1 },
        { "benelli", w3_sg,  1 },
        { "ak47",    w3_ak,  1 },
        { "1911",    w3_hg,  0 }
      };
      for (size_t wi = 0; wi < sizeof k_chk / sizeof k_chk[0]; wi++) {
        for (int lr = 0; lr <= 1; lr++) {
          struct swat4_ukx_mocap_params mpw = {
            .role = (wi == 3u) ? SWAT3_ROLE_SUSPECT : SWAT3_ROLE_OFFICER,
            .state = lr ? SWAT3_NPC_IDLE : SWAT3_NPC_ENGAGING,
            .roe_dynamic = !lr, .low_ready = lr, .moving = !lr,
            .move_dir = SWAT4_UKX_DIR_FWD, .stride_cycles = 0.25f,
            .weapon_key = k_chk[wi].key
          };
          CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mpw, w1_pts, 8192u,
                                         &m_posed1, &msocks) == 0);
          CHECK(swat4_ukx_transform_hand_weapon(k_chk[wi].mesh, &msocks, 0.0f,
                                                &m_posed1, g_pts, 4096u, &g_posed) == 0);
          float min_z = 1e9f, max_z = -1e9f, min_lhand_d = 1e9f;
          for (uint32_t vi = 0; vi < k_chk[wi].mesh->npos; vi++) {
            if (g_pts[vi].z < min_z) min_z = g_pts[vi].z;
            if (g_pts[vi].z > max_z) max_z = g_pts[vi].z;
            float dx = g_pts[vi].x - msocks.l_hand_gsm.x;
            float dy = g_pts[vi].y - msocks.l_hand_gsm.y;
            float dz = g_pts[vi].z - msocks.l_hand_gsm.z;
            float d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (d < min_lhand_d) min_lhand_d = d;
          }
          /* Muzzle (-Z_gsm) must extend well ahead of trigger hand; never backwards. */
          CHECK(min_z < msocks.r_hand_gsm.z - 4.0f);
          if (k_chk[wi].two_hand_long) {
            CHECK(max_z > msocks.r_hand_gsm.z + 4.0f);
            CHECK(min_lhand_d < 4.5f);
          } else {
            CHECK(min_lhand_d < 5.0f);
          }
        }
      }
      /* Verify ALERTED, SURRENDERING, CUFFED, and INCAPACITATED enum mappings. */
      {
        struct swat4_ukx_mocap_params mps = {
          .role = SWAT3_ROLE_SUSPECT, .state = SWAT3_NPC_ALERTED,
          .moving = 1, .move_dir = SWAT4_UKX_DIR_FWD,
          .stride_cycles = 0.35f, .weapon_key = "ak47"
        };
        CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mps, w1_pts, 8192u,
                                       &m_posed1, &msocks) == 0);
        CHECK(swat4_ukx_transform_hand_weapon(w3_ak, &msocks, 0.0f,
                                              &m_posed1, g_pts, 4096u, &g_posed) == 0);
        CHECK(g_posed.bmin.z < msocks.r_hand_gsm.z - 8.0f);

        mps.state = SWAT3_NPC_INCAPACITATED;
        mps.state_sec = 2.40f;
        CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mps, w1_pts, 8192u,
                                       &m_posed1, &msocks) == 0);
        CHECK((m_posed1.bmax.y - m_posed1.bmin.y) < 32.0f);

        /* Regression: 2-stage death fall (sDieFront -> Incapacitated01) collapses
         * smoothly onto the floor, crouched idle holds cFidgetLOWER steady, and
         * surrender/cuffed states stay kneeling instead of popping standing. */
        struct swat4_ukx_mocap_params mp_die = {
          .role = SWAT3_ROLE_SUSPECT, .state = SWAT3_NPC_INCAPACITATED,
          .hit_dir = 0, .state_sec = 0.05f, .variant_seed = 0u
        };
        CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mp_die, w1_pts, 8192u,
                                       &m_posed1, &msocks) == 0);
        float h_start = m_posed1.bmax.y - m_posed1.bmin.y;
        mp_die.state_sec = 2.40f;
        CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mp_die, w1_pts, 8192u,
                                       &m_posed1, &msocks) == 0);
        float h_end = m_posed1.bmax.y - m_posed1.bmin.y;
        CHECK(h_start > 45.0f && h_end < 20.0f && h_end < h_start * 0.45f);

        struct swat4_ukx_mocap_params mp_cr = {
          .role = SWAT3_ROLE_OFFICER, .state = SWAT3_NPC_IDLE,
          .crouched = 1, .idle_sec = 0.8f, .weapon_key = "m4"
        };
        CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mp_cr, w1_pts, 8192u,
                                       &m_posed1, &msocks) == 0);
        float h_cr1 = m_posed1.bmax.y - m_posed1.bmin.y;
        mp_cr.idle_sec = 2.0f;
        CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mp_cr, w1_pts, 8192u,
                                       &m_posed1, &msocks) == 0);
        float h_cr2 = m_posed1.bmax.y - m_posed1.bmin.y;
        CHECK(h_cr1 < 56.0f && h_cr2 < 56.0f && fabsf(h_cr1 - h_cr2) < 6.0f);

        struct swat4_ukx_mocap_params mp_sur = {
          .role = SWAT3_ROLE_SUSPECT, .state = SWAT3_NPC_SURRENDERING,
          .state_sec = 2.60f, .idle_sec = 2.60f
        };
        CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mp_sur, w1_pts, 8192u,
                                       &m_posed1, &msocks) == 0);
        CHECK((m_posed1.bmax.y - m_posed1.bmin.y) < 59.0f);

        struct swat4_ukx_mocap_params mp_cuf = {
          .role = SWAT3_ROLE_SUSPECT, .state = SWAT3_NPC_CUFFED,
          .state_sec = 2.40f, .idle_sec = 2.40f
        };
        CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mp_cuf, w1_pts, 8192u,
                                       &m_posed1, &msocks) == 0);
        CHECK((m_posed1.bmax.y - m_posed1.bmin.y) < 56.0f);

        /* Crossfade blend transitions smoothly across states without failing. */
        struct swat4_ukx_pose_blend bl = {0};
        struct swat4_ukx_mocap_params mp_b = {
          .role = SWAT3_ROLE_OFFICER, .state = SWAT3_NPC_IDLE, .weapon_key = "m4"
        };
        CHECK(swat4_ukx_pose_mocap_gsm_blended(off_chr, anims, &mp_b, 1.0, &bl,
                                               w1_pts, 8192u, &m_posed1, &msocks) == 0);
        mp_b.crouched = 1;
        CHECK(swat4_ukx_pose_mocap_gsm_blended(off_chr, anims, &mp_b, 1.05, &bl,
                                               w1_pts, 8192u, &m_posed1, &msocks) == 0);
        CHECK(bl.blend_t < 0.99f);
        CHECK(swat4_ukx_pose_mocap_gsm_blended(off_chr, anims, &mp_b, 1.25, &bl,
                                               w1_pts, 8192u, &m_posed1, &msocks) == 0);
        CHECK(bl.blend_t >= 0.99f);
      }
      free(w1_pts);
      free(w0_pts);

      free(g_pts);
      free(c_pts);
    }
    struct swat3_vec3 porch_a = { -148.0f, -8.0f, -408.0f };
    struct swat3_vec3 porch_b = porch_a;
    CHECK(swat3_sim_walk(sim, &porch_a, 0.0f, -40.0f) == 1 && porch_a.y < -26.0f);
    CHECK(swat3_sim_walk_ai(sim, &porch_b, 0.0f, -40.0f, 18.0f) == 0);

    /* Regression: SP-FoodWall swing doors match mesh dims (~87" tall) & lit SA cells exist. */
    CHECK(swat3_sim_load_mission(sim, "SP-FoodWall") == 0);
    {
      int door_ok = 0;
      for (size_t di = 0; di < sim->ndoors; di++) {
        const struct swat3_door *dr = &sim->doors[di];
        if (swat3_door_is_deleted(dr) || swat3_door_is_trigger_only(dr) ||
            (dr->door_flags & SWAT3_DOOR_SLIDING))
          continue;
        if (dr->submodel_idx < 0 || (uint32_t)dr->submodel_idx >= sim->scn.nsubmodels)
          continue;
        const struct swat3_scn_submodel *sm = &sim->scn.submodels[dr->submodel_idx];
        if (sm->nverts < 4u)
          continue;
        float miny = 1e9f, maxy = -1e9f;
        for (uint32_t vi = 0; vi < sm->nverts; vi++) {
          if (sm->verts[vi].y < miny) miny = sm->verts[vi].y;
          if (sm->verts[vi].y > maxy) maxy = sm->verts[vi].y;
        }
        float dh = maxy - miny;
        float dw = hypotf(dr->latch.x - dr->hinge.x, dr->latch.z - dr->hinge.z);
        CHECK(dh >= 50.0f && dh <= 98.0f);
        CHECK(dw >= 28.0f && dw <= 96.0f);
        if (sm->nverts >= 16u) {
          CHECK(dh >= 78.0f && dh <= 98.0f);
          door_ok++;
        }
      }
      CHECK(door_ok >= 10);

      int lit_cells = 0;
      for (int ci = 0; ci < sim->sa.ncells; ci++) {
        if (sim->sa.cells[ci].light_level >= 0.70f)
          lit_cells++;
      }
      CHECK(lit_cells >= 1);
    }
  }

  /* Regression: 1:1 SWAT 3 shell menus remain active even with SWAT 4 mounted,
   * while MissionA uses upgraded SWAT 4 world textures and SwatFXtex decals. */
  CHECK(swat3_sim_load_mission(sim, "MissionA") == 0);
  swat3_tex_cache_use_map(tc, sim->loaded_map);
  {
    struct swat3_canvas shell_c = {0};
    struct swat3_ui *shell_ui = calloc(1, sizeof *shell_ui);
    struct swat3_settings shell_st;
    CHECK(shell_ui && swat3_canvas_init(&shell_c, 800u, 600u) == 0);
    swat3_ui_init(shell_ui);
    swat3_settings_defaults(&shell_st);

    shell_ui->career.next = 1;
    shell_ui->screen = SWAT3_UI_MAIN_MENU;
    swat3_ui_render(shell_ui, sim, &shell_st, &shell_c, tc);
    const struct swat3_image *mm_bg =
        swat3_tex_cache_get(tc, "SWATDATA/Shellart/MainMenu/menumenu_background.bmp", 0);
    CHECK(mm_bg && mm_bg->px && shell_ui->nbtns == 5);
    CHECK(shell_c.fb[0] == mm_bg->px[0]);

    shell_ui->screen = SWAT3_UI_MISSION_SELECT;
    swat3_ui_render(shell_ui, sim, &shell_st, &shell_c, tc);
    const struct swat3_image *pb_bg =
        swat3_tex_cache_get(tc, "SWATDATA/Shellart/PreAssault/PreBriefing/PreBrief_background.bmp", 0);
    CHECK(pb_bg && pb_bg->px && shell_ui->nbtns >= 5 && shell_c.fb[0] == pb_bg->px[0]);

    shell_ui->screen = SWAT3_UI_ARMORY;
    swat3_ui_render(shell_ui, sim, &shell_st, &shell_c, tc);
    const struct swat3_image *gr_bg =
        swat3_tex_cache_get(tc, "SWATDATA/Shellart/Metro/Gear/Gear_background.bmp", 0);
    CHECK(gr_bg && gr_bg->px && shell_ui->nbtns >= 5 && shell_c.fb[0] == gr_bg->px[0]);

    shell_ui->screen = SWAT3_UI_OPTIONS;
    swat3_ui_render(shell_ui, sim, &shell_st, &shell_c, tc);
    const struct swat3_image *op_bg =
        swat3_tex_cache_get(tc, "SWATDATA/Shellart/Options/Op_background.bmp", 0);
    CHECK(op_bg && op_bg->px && shell_ui->nbtns >= 8 && shell_c.fb[0] == op_bg->px[0]);

    shell_ui->screen = SWAT3_UI_DEBRIEF;
    swat3_ui_render(shell_ui, sim, &shell_st, &shell_c, tc);
    CHECK(shell_ui->nbtns == 2);

    swat3_canvas_free(&shell_c);
    free(shell_ui);
  }
  {
    int upgraded = 0;
    for (uint32_t pi = 0; pi < sim->scn.npolys; pi++) {
      const struct swat3_scn_poly *p = &sim->scn.polys[pi];
      if (!swat3_bsp_face_drawable(p) || p->alpha < 255u)
        continue;
      const struct swat3_image *im = swat3_tex_cache_get_world(tc, p->tex_name);
      if (im && im->w >= 128u && im->h >= 128u)
        upgraded++;
    }
    CHECK(upgraded >= 100);

    struct swat3_decal_material dm_scorch = {0}, dm_blood = {0}, dm_flash = {0};
    CHECK(swat3_decal_material(tc, sim->loaded_map, sim->scene_generation,
                               "fb_blast", &dm_scorch) &&
          dm_scorch.image && dm_scorch.additive == SWAT3_DECAL_BLEND_MODULATE2X);
    CHECK(swat3_decal_material(tc, sim->loaded_map, sim->scene_generation,
                               "bleed_sm", &dm_blood) &&
          dm_blood.image && dm_blood.image->px &&
          (dm_blood.image->px[0] & 0xffu) == 0u &&
          dm_blood.additive == SWAT3_DECAL_BLEND_ALPHA);
    CHECK(swat3_decal_sprite_frame(tc, sim->loaded_map, sim->scene_generation,
                                   "gun_flashA", 0.0, &dm_flash) &&
          dm_flash.image && dm_flash.additive == SWAT3_DECAL_BLEND_ADDITIVE);
  }

  /* Regressions: opaque UE2 materials/cubemap, SWAT van & stoop grounded spawns,
   * zero "None" polys or void doors, FALL_IN teammate walk-out, Enemy AI & @S4VO voices. */
  {
    CHECK(swat3_sim_load_mission_ex(sim, "SP-FoodWall", 0, 0u) == 0);
    swat3_tex_cache_use_map(tc, sim->loaded_map);
    const struct swat3_tex_entry *bw = swat3_tex_cache_world_entry(tc, "Bar_Tex.bar_wall01_shader");
    const struct swat3_tex_entry *bc = swat3_tex_cache_world_entry(tc, "Bar_Tex.bar_chairred_shader");
    CHECK(bw && bw->img.px && bw->has_opaque_alpha && !bw->has_partial_alpha);
    CHECK(bc && bc->img.px && bc->has_opaque_alpha && !bc->has_partial_alpha);
    const struct swat3_image *cenv = swat3_tex_cache_get_world(tc, "AutoGarage_Tex.repo_catwalk_cubemap_env");
    CHECK(cenv && cenv->px && cenv->w > 32u && cenv->h > 32u);

    /* Van deck & rear ramp keep player and officers well above the -87.5" street. */
    CHECK(sim->player.pos.y >= -75.0f && sim->player.pos.y <= -55.0f);
    for (size_t oi = 0; oi < 4u && oi < sim->nnpcs; oi++) {
      CHECK(sim->npcs[oi].role == SWAT3_ROLE_OFFICER);
      CHECK(sim->npcs[oi].pos.y >= -75.0f && sim->npcs[oi].pos.y <= -55.0f);
    }

    /* Advance player down rear ramp onto street and verify FALL_IN officers follow cleanly. */
    for (int t = 0; t < 45; t++) {
      struct swat3_input_state walk_in = { .move_y = 1.0f };
      swat3_sim_step(sim, &walk_in);
    }
    swat3_sim_issue_command(sim, SWAT3_CMD_FALL_IN);
    for (int t = 0; t < 90; t++)
      swat3_sim_step(sim, &idle);
    for (size_t oi = 0; oi < sim->nnpcs; oi++) {
      if (!sim->npcs[oi].active || sim->npcs[oi].role != SWAT3_ROLE_OFFICER ||
          sim->npcs[oi].state == SWAT3_NPC_INCAPACITATED)
        continue;
      float od = hypotf(sim->npcs[oi].pos.x - sim->player.pos.x,
                        sim->npcs[oi].pos.z - sim->player.pos.z);
      CHECK(od <= 240.0f);
    }

    /* Original SWAT 4 @S4VO officer / suspect / hostage voices render non-zero PCM. */
    static const char *const k_s4_vo[] = {
      "@S4VO:OfficerRedOne:AnnouncedSpottedOfficer",
      "@S4VO:MaleSuspect1:AnnouncedNonCompliant",
      "@S4VO:FemaleHostage1:AnnouncedCompliant"
    };
    for (size_t vi = 0; vi < sizeof k_s4_vo / sizeof k_s4_vo[0]; vi++) {
      sim->tick += 120;
      swat3_audio_event(audio, SWAT3_SA_SHOUT, sim->player.pos, -1, k_s4_vo[vi]);
      swat3_audio_update(audio, sim, 1, 0);
      int16_t pcm[512] = {0};
      swat3_audio_mix(audio, pcm, 256);
      int16_t peak = 0;
      for (size_t s = 0; s < 512u; s++) {
        int16_t a = pcm[s] < 0 ? (int16_t)-pcm[s] : pcm[s];
        if (a > peak) peak = a;
      }
      CHECK(peak > 0);
    }

    /* Grounded spawns across SWAT 4 + Stetchkov maps, zero "None" polys, zero void doors. */
    static const struct { const char *map; int ep; } k_chk_maps[] = {
      { "SP-FoodWall", 0 },
      { "SP-Tenement", 0 },
      { "SP-Tenement", 1 },
      { "SP-HalfwayHouse", 0 },
      { "SP-Hotel", 0 },
      { "SP-Hotel", 1 },
      { "SP-AutoGarage", 1 },
      { "SP-Training", 0 },
      { "SP-DNA", 0 }
    };
    for (size_t mi = 0; mi < sizeof k_chk_maps / sizeof k_chk_maps[0]; mi++) {
      CHECK(swat3_sim_load_mission_ex(sim, k_chk_maps[mi].map, k_chk_maps[mi].ep, 0u) == 0);
      struct swat3_vec3 gp = sim->player.pos;
      CHECK(swat3_sim_walk_ai(sim, &gp, 0.0f, 0.0f, 0.0f) == 1 &&
            fabsf(gp.y - sim->player.pos.y) <= 4.5f);
      for (size_t ni = 0; ni < sim->nnpcs; ni++) {
        if (!sim->npcs[ni].active || sim->npcs[ni].state == SWAT3_NPC_INCAPACITATED)
          continue;
        struct swat3_vec3 np = sim->npcs[ni].pos;
        CHECK(swat3_sim_walk_ai(sim, &np, 0.0f, 0.0f, 0.0f) == 1 &&
              fabsf(np.y - sim->npcs[ni].pos.y) <= 4.5f);
      }
      if (strcmp(k_chk_maps[mi].map, "SP-Tenement") == 0) {
        if (k_chk_maps[mi].ep == 1)
          CHECK(sim->player.pos.y > -224.0f);

        static const char *const world_classes[] = {
          "Mover", "fan", "DiscoBall", "SwingDoor", "SecurityCam", "Zapper",
          "Info_Explosion", "Info_Effect", "Launcher", "Rain", "Rat", "LitActor"
        };
        size_t eligible_count = 0;
        for (size_t ei = 0; ei < sim->scn.nentities; ei++) {
          const char *classname = swat3_scn_ent_get(&sim->scn.entities[ei], "classname");
          if (!classname)
            continue;
          for (size_t ci = 0; ci < sizeof world_classes / sizeof world_classes[0]; ci++) {
            if (strcasecmp(classname, world_classes[ci]) == 0) {
              eligible_count++;
              break;
            }
          }
        }
        CHECK(sim->world_entities != NULL && sim->world_entities->count == 136u);
        CHECK(sim->world_entities->count == eligible_count);

        swat3_sim_export_snapshot(sim, snap);
        CHECK(snap->world_snap.count == 136u);
        CHECK(swat3_sim_load_mission_ex(sim_b, k_chk_maps[mi].map, k_chk_maps[mi].ep, 0u) == 0);
        CHECK(swat3_sim_import_snapshot(sim_b, snap) == 0);
        CHECK(sim_b->world_entities != NULL && sim_b->world_entities->count == 136u);
        CHECK(sim_hash(sim_b) == sim_hash(sim));
        CHECK(coop_hash(sim_b) == coop_hash(sim));

        if (k_chk_maps[mi].ep == 0) {
          const struct swat3_world_entity *explosion = &sim->world_entities->entities[135];
          int hits = 0;
          CHECK(explosion->kind == SWAT3_WORLD_EXPLOSION && explosion->destroyed == 0);
          for (int hit = 0; hit < 16 && !explosion->destroyed; hit++)
            hits += swat3_world_entities_bullet_hit(sim->world_entities, explosion->pos, 0.0f) == 1;
          CHECK(hits > 0);
          CHECK(explosion->destroyed == 1);
          swat3_sim_export_snapshot(sim, snap);
          CHECK(swat3_sim_import_snapshot(sim_b, snap) == 0);
          CHECK(sim_b->world_entities->entities[135].destroyed == 1);
          CHECK(sim_hash(sim_b) == sim_hash(sim));
        }
      }
      if (strcmp(k_chk_maps[mi].map, "SP-HalfwayHouse") == 0)
        CHECK(sim->player.pos.y > -115.0f);
      if (strcmp(k_chk_maps[mi].map, "SP-Training") == 0) {
        for (uint32_t pi = 0; pi < sim->scn.npolys; pi++) {
          if (!swat3_bsp_face_drawable(&sim->scn.polys[pi]))
            continue;
          CHECK(strcasecmp(sim->scn.polys[pi].tex_name, "None") != 0);
        }
      }
      if (strcmp(k_chk_maps[mi].map, "SP-DNA") == 0) {
        struct swat3_vec3 bmin = { 1e9f, 1e9f, 1e9f }, bmax = { -1e9f, -1e9f, -1e9f };
        for (uint32_t vi = 0; vi < sim->scn.nverts; vi++) {
          struct swat3_vec3 v = sim->scn.verts[vi];
          if (v.x < bmin.x) bmin.x = v.x; if (v.x > bmax.x) bmax.x = v.x;
          if (v.y < bmin.y) bmin.y = v.y; if (v.y > bmax.y) bmax.y = v.y;
          if (v.z < bmin.z) bmin.z = v.z; if (v.z > bmax.z) bmax.z = v.z;
        }
        CHECK(sim->scn.nverts > 0u);
        for (size_t di = 0; di < sim->ndoors; di++) {
          const struct swat3_door *dr = &sim->doors[di];
          if (swat3_door_is_deleted(dr) || swat3_door_is_trigger_only(dr))
            continue;
          CHECK(dr->hinge.x >= bmin.x - 256.0f && dr->hinge.x <= bmax.x + 256.0f);
          CHECK(dr->hinge.y >= bmin.y - 256.0f && dr->hinge.y <= bmax.y + 256.0f);
          CHECK(dr->hinge.z >= bmin.z - 256.0f && dr->hinge.z <= bmax.z + 256.0f);
        }
      }
    }

    /* Authentic Enemy AI regressions: patrol, gunshot alert, auto bursts/reload/swap, cover shout. */
    CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
    swat3_sim_set_difficulty(sim, 1);
    sim->player.pos = (struct swat3_vec3){ 900.0f, 0.0f, 900.0f };
    sim->npcs[0].pos = (struct swat3_vec3){ 900.0f, 0.0f, 940.0f };
    sim->npcs[1].pos = (struct swat3_vec3){ 940.0f, 0.0f, 900.0f };
    sim->npcs[2].pos = (struct swat3_vec3){ -100.0f, 0.0f, -100.0f };
    sim->npcs[2].yaw_rad = 0.0f;
    sim->npcs[2].state = SWAT3_NPC_PATROL;
    sim->npcs[2].ai_mode = SWAT3_AI_MODE_NORMAL;
    sim->npcs[2].starting_mode = 0u;
    sim->npc_patrol_pause[2] = 0u;
    struct swat3_vec3 pat0 = sim->npcs[2].pos;
    for (int t = 0; t < 20; t++) swat3_sim_step(sim, &idle);
    CHECK(hypotf(sim->npcs[2].pos.x - pat0.x, sim->npcs[2].pos.z - pat0.z) > 5.0f);
    CHECK(fabsf(sim->npcs[2].pos.y) <= 4.5f);

    CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
    swat3_sim_set_difficulty(sim, 1);
    sim->player.pos = (struct swat3_vec3){ 900.0f, 0.0f, 900.0f };
    sim->npcs[0].pos = (struct swat3_vec3){ 900.0f, 0.0f, 940.0f };
    sim->npcs[1].pos = (struct swat3_vec3){ 940.0f, 0.0f, 900.0f };
    sim->npcs[2].pos = (struct swat3_vec3){ 220.0f, 0.0f, 0.0f };
    sim->npcs[2].state = SWAT3_NPC_IDLE;
    sim->npcs[2].ai_mode = SWAT3_AI_MODE_NORMAL;
    swat3_ai_notify_event(sim, SWAT3_SA_GUNSHOT_UNSUPPRESSED, (struct swat3_vec3){ 0.0f, 0.0f, 0.0f });
    CHECK(sim->npc_has_alert[2] == 1u && sim->npcs[2].state >= SWAT3_NPC_ALERTED);

    CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
    swat3_sim_set_difficulty(sim, 1);
    sim->npcs[0].pos = (struct swat3_vec3){ 1200.0f, 0.0f, 1200.0f };
    sim->npcs[1].pos = (struct swat3_vec3){ 1200.0f, 0.0f, 1240.0f };
    sim->npcs[0].fire_cooldown = 500;
    sim->npcs[1].fire_cooldown = 500;
    sim->player.pos = (struct swat3_vec3){ 0.0f, 0.0f, 0.0f };
    sim->player.health = 500;
    sim->npcs[2].pos = (struct swat3_vec3){ 0.0f, 0.0f, 180.0f };
    sim->npcs[2].yaw_rad = -1.5707963f;
    sim->npcs[2].state = SWAT3_NPC_ENGAGING;
    sim->npcs[2].armed = 1;
    sim->npcs[2].morale = 0.95f;
    sim->npcs[2].primary_wpn = sim->weapons.primary;
    sim->npcs[2].primary_ammo = 2u;
    sim->npcs[2].secondary_wpn = sim->weapons.sidearm;
    sim->npcs[2].secondary_ammo = 8u;
    sim->npcs[2].fire_cooldown = 0;
    sim->npc_reload_ticks[2] = 0u;
    sim->npc_burst_left[2] = 0u;
    int saw_burst = 0, saw_reload = 0, saw_swap = 0;
    for (int t = 0; t < 25; t++) {
      swat3_sim_step(sim, &idle);
      if (sim->npc_burst_left[2] > 0u) saw_burst = 1;
      if (sim->npc_reload_ticks[2] > 0u) saw_reload = 1;
      if (sim->npcs[2].primary_ammo == 0u &&
          swat3_npc_active_weapon(sim, &sim->npcs[2]) == sim->npcs[2].secondary_wpn)
        saw_swap = 1;
    }
    CHECK(saw_burst && saw_reload && saw_swap);

    CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
    swat3_sim_set_difficulty(sim, 1);
    sim->player.pos = (struct swat3_vec3){ -220.0f, 0.0f, 0.0f };
    sim->npcs[0].pos = (struct swat3_vec3){ 1200.0f, 0.0f, 1200.0f };
    sim->npcs[1].pos = (struct swat3_vec3){ 1200.0f, 0.0f, 1240.0f };
    sim->npcs[2].pos = (struct swat3_vec3){ 0.0f, 0.0f, 0.0f };
    sim->npcs[2].morale = 0.90f;
    sim->npcs[2].state = SWAT3_NPC_IDLE;
    swat3_ai_notify_event(sim, SWAT3_SA_SHOUT, sim->player.pos);
    float drop_solo = 0.90f - sim->npcs[2].morale;

    CHECK(swat3_sim_load_mission(sim, "synthetic") == 0);
    swat3_sim_set_difficulty(sim, 1);
    sim->player.pos = (struct swat3_vec3){ -220.0f, 0.0f, 0.0f };
    sim->npcs[0].pos = (struct swat3_vec3){ -220.0f, 0.0f, -40.0f };
    sim->npcs[1].pos = (struct swat3_vec3){ -220.0f, 0.0f,  40.0f };
    sim->npcs[2].pos = (struct swat3_vec3){ 0.0f, 0.0f, 0.0f };
    sim->npcs[2].morale = 0.90f;
    sim->npcs[2].state = SWAT3_NPC_IDLE;
    swat3_ai_notify_event(sim, SWAT3_SA_SHOUT, sim->player.pos);
    float drop_cover = 0.90f - sim->npcs[2].morale;
    CHECK(drop_cover > drop_solo + 0.05f);
  }

  static const char *const mp_entity_classes[] = {
    "mp_bomb_spawn", "mp_vip_goal", "mp_case_spawn", "mp_case_goal", "mp_team_start"
  };
  static const struct {
    const char *name;
    unsigned minimum[sizeof mp_entity_classes / sizeof mp_entity_classes[0]];
  } mp_maps[] = {
    { "MP-Foodwall",  { 3, 1, 0, 0, 2 } },
    { "MP-Arcade",    { 3, 1, 1, 1, 2 } }
  };
  CHECK(swat4_catalog_find_mp_mission(sim->swat4_cat, "MP-Tenement") != NULL);
  CHECK(swat4_catalog_find_mp_mission(sim->swat4_cat, "MP-Warehouse") != NULL);
  for (size_t mi = 0; mi < sizeof mp_maps / sizeof mp_maps[0]; mi++) {
    CHECK(swat3_sim_load_mission(sim, mp_maps[mi].name) == 0);
    CHECK(sim->loaded == 1 && (sim->swat4.flags & SWAT4_SIM_ACTIVE));
    for (size_t ci = 0; ci < sizeof mp_entity_classes / sizeof mp_entity_classes[0]; ci++) {
      if (!mp_maps[mi].minimum[ci])
        continue;
      unsigned count = 0;
      for (uint32_t ei = 0; ei < sim->scn.nentities; ei++) {
        const char *cls = swat3_scn_ent_get(&sim->scn.entities[ei], "classname");
        if (cls && strcmp(cls, mp_entity_classes[ci]) == 0)
          count++;
      }
      CHECK(count >= mp_maps[mi].minimum[ci]);
    }
  }

  static const enum swat3_sim_mp_mode mp_modes[] = {
    SWAT3_SIM_MP_BARRICADED_SUSPECTS, SWAT3_SIM_MP_VIP_ESCORT,
    SWAT3_SIM_MP_RAPID_DEPLOYMENT, SWAT3_SIM_MP_SMASH_AND_GRAB
  };
  const struct swat3_input_state mp_idle[6] = {0};
  CHECK(swat3_sim_load_mission(sim_b, "MP-Arcade") == 0);
  for (size_t mi = 0; mi < sizeof mp_modes / sizeof mp_modes[0]; mi++) {
    CHECK(swat3_mp_configure(sim, mp_modes[mi], 6, 50, 180, 0, 0) == 0);
    CHECK(sim->mp.active_slots == 6u);
    swat3_sim_step_coop(sim, 0x3fu, mp_idle, 6);
    swat3_sim_export_snapshot(sim, snap);
    CHECK(swat3_sim_import_snapshot(sim_b, snap) == 0);
    CHECK(sim_hash(sim_b) == sim_hash(sim));
    CHECK(coop_hash(sim_b) == coop_hash(sim));
  }

  swat3_tex_cache_free(tc);
  swat3_canvas_free(&canvas);
  free(tc);
  swat3_audio_destroy(audio);
  swat3_sim_shutdown(sim);
  swat3_sim_shutdown(sim_b);
  swat3_vfs_destroy(vfs);
  swat3_vfs_destroy(vfs_b);
  free(snap);
  free(sim_b);
  free(sim);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "--owner") == 0)
    return test_owner_swat4_sim(argc, argv);
  return test_synthetic_swat4_sim();
}
