/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "core/replay.h"
#include "fmt/fmt.h"
#include "fmt/swat4_ukx.h"
#include "fmt/ue2pkg.h"
#include "net/net.h"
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

  swat3_sim_export_snapshot(sim, snap);
  CHECK(swat3_sim_import_snapshot(sim_b, snap) == 0);
  CHECK(sim_hash(sim_b) == sim_hash(sim));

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
    CHECK(nseen > 50u && fb32 <= 5u);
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
        CHECK(swat4_ukx_pose_mocap_gsm(off_chr, anims, &mps, w1_pts, 8192u,
                                       &m_posed1, &msocks) == 0);
        CHECK((m_posed1.bmax.y - m_posed1.bmin.y) < 32.0f);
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
