/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wave 8 audio parity tests (PAR-H5, PAR-H6, PAR-D14, PAR-D20):
 * - SOUNDS.DAT + flat legacy *_Sounds.dat wildcard/weapon/reload/door/material footsteps
 * - maps.dat entrypoint music fallback, 15s combat escalation hysteresis, shell music
 * - Radio dedup, priority-2 preemption, RANDOM_1..3 rotation, moving spatial speaker */
#define _POSIX_C_SOURCE 200809L
#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/replay.h"
#include "sa/audio.h"
#include "sim/ballistics.h"
#include "sim/roster.h"
#include "sim/sim.h"
#include "sim/weapons.h"

#define CHECK(x) do { \
  if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
    return 1; \
  } \
} while (0)

static void put32(uint8_t *b, uint32_t v)
{
  for (int i = 0; i < 4; i++)
    b[i] = (uint8_t)(v >> (8 * i));
}

static uint64_t sim_digest(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
}

static size_t peak_abs(const int16_t *lr, size_t frames, int ch)
{
  int best = 0;
  for (size_t i = 0; i < frames; i++) {
    int v = lr[i * 2u + (size_t)ch];
    if (v < 0) v = -v;
    if (v > best) best = v;
  }
  return (size_t)best;
}

static size_t sum_channel_abs(const int16_t *lr, size_t frames, int ch)
{
  size_t sum = 0;
  for (size_t i = 0; i < frames; i++) {
    int v = lr[i * 2u + (size_t)ch];
    sum += (size_t)(v < 0 ? -v : v);
  }
  return sum;
}

static uint8_t *make_zip_entry(const char *name, const void *data, size_t len, size_t *out_sz)
{
  size_t nl = strlen(name), cd = 30 + nl + len, total = cd + 46 + nl + 22;
  uint8_t *b = calloc(1, total);
  if (!b) return NULL;
  put32(b, 0x04034b50); b[4] = 20;
  put32(b + 18, (uint32_t)len); put32(b + 22, (uint32_t)len);
  b[26] = (uint8_t)nl;
  memcpy(b + 30, name, nl);
  memcpy(b + 30 + nl, data, len);
  put32(b + cd, 0x02014b50);
  put32(b + cd + 20, (uint32_t)len); put32(b + cd + 24, (uint32_t)len);
  b[cd + 28] = (uint8_t)nl;
  memcpy(b + cd + 46, name, nl);
  size_t end = cd + 46 + nl;
  put32(b + end, 0x06054b50);
  b[end + 8] = b[end + 10] = 1;
  put32(b + end + 12, (uint32_t)(46 + nl));
  put32(b + end + 16, (uint32_t)cd);
  *out_sz = total;
  return b;
}

static int mount_zip_mem_entry(struct swat3_vfs *v, const char *label, const char *entry_name,
                               const void *data, size_t len)
{
  size_t total = 0;
  uint8_t *z = make_zip_entry(entry_name, data, len, &total);
  CHECK(z);
  int rc = swat3_vfs_mount_zip_mem(v, z, total, label);
  free(z);
  CHECK(rc == 0);
  return 0;
}

static int mount_wave(struct swat3_vfs *v, const char *vpath, int16_t amp, unsigned period)
{
  enum { SAMPLES = 4410 };
  uint8_t wav[44 + SAMPLES * 2];
  memset(wav, 0, sizeof wav);
  memcpy(wav, "RIFF", 4); put32(wav + 4, (uint32_t)(sizeof wav - 8));
  memcpy(wav + 8, "WAVEfmt ", 8); put32(wav + 16, 16);
  wav[20] = 1; wav[22] = 1;
  put32(wav + 24, 22050); put32(wav + 28, 44100);
  wav[32] = 2; wav[34] = 16;
  memcpy(wav + 36, "data", 4); put32(wav + 40, SAMPLES * 2);
  for (size_t i = 0; i < SAMPLES; i++) {
    int16_t s = ((i / period) & 1u) ? amp : (int16_t)-amp;
    wav[44 + i * 2] = (uint8_t)s;
    wav[45 + i * 2] = (uint8_t)((uint16_t)s >> 8);
  }
  return mount_zip_mem_entry(v, vpath, vpath, wav, sizeof wav);
}

static int make_entities(struct swat3_scn *scene, uint32_t count)
{
  free(scene->entities);
  free(scene->entity_kv);
  scene->entities = calloc(count, sizeof *scene->entities);
  scene->entity_kv = calloc(count * 8u, sizeof *scene->entity_kv);
  CHECK(scene->entities && scene->entity_kv);
  for (uint32_t i = 0; i < count; i++)
    scene->entities[i].kv = scene->entity_kv + i * 8u;
  scene->nentities = count;
  return 0;
}

static void kv(struct swat3_scn_entity *e, const char *k, const char *v)
{
  if (e->nkv < 8u) {
    e->kv[e->nkv++] = (struct swat3_scn_kv){
      k, v, (uint16_t)(strlen(k) + 1u), (uint16_t)(strlen(v) + 1u)
    };
  }
}

static struct swat3_vfs *build_parity_vfs(void)
{
  struct swat3_vfs *v = swat3_vfs_create();
  if (!v) return NULL;
  static const char sounds_dat[] =
    "Sounds\n{\n"
    "  Movement_carpet1         w_carp_w  100 0 0 0\n"
    "  Movement_carpet1_Run     w_carp_r  100 0 0 0\n"
    "  Movement_Water_1         w_water   100 0 0 0\n"
    "  Movement_metal_1         w_metal   100 0 0 0\n"
    "  Movement_HardwoodFloor_1 w_hard    100 0 0 0\n"
    "  Movement_RugOverWood_1   w_rug     100 0 0 0\n"
    "  MagOut_M4                w_magout  100 0 0 0\n"
    "  MagIn_M4                 w_magin   100 0 0 0\n"
    "  NoAmmo_Rifle             w_dry     100 0 0 0\n"
    "  DropPistol1              w_drop_p  100 0 0 0\n"
    "  Bodyfall_1               w_body    100 0 0 0\n"
    "  bullet_glass0            w_glass   100 0 0 0\n"
    "  bullet_metal0            w_bmet    100 0 0 0\n"
    "  ric0                     w_ric     100 0 0 0\n"
    "  Picklock                 w_pick    100 0 0 0\n"
    "  PickLockDone             w_pdone   100 0 0 0\n"
    "  disarmed                 w_disarm  100 0 0 0\n"
    "  cuff                     w_cuff    100 0 0 0\n"
    "  Closetexit               w_closet  100 0 0 0\n"
    "  fb_throw                 w_fbth    100 0 0 0\n"
    "  csg_explode              w_csg     100 0 0 0\n"
    "  Semtex                   w_c2      100 0 0 0\n"
    "  ep_stealth               m_stealth  80 0 0 1 0 0\n"
    "  ep_dyn                   m_dyn      90 0 0 1 0 0\n"
    "  MedalMusic               m_medal    85 0 0 1 0 0\n"
    "  BriefingDay              m_brief    80 0 0 1 0 0\n"
    "}\n";
  if (mount_zip_mem_entry(v, "global_sounds", "SWATDATA/Data/Global/SOUNDS.DAT",
                          sounds_dat, sizeof sounds_dat - 1)) return NULL;

  /* Classic flat legacy rows without [Sounds] block header. */
  static const char legacy_dat[] =
    "{\n"
    "  extresdoor_startopening w_dopen   100 0 0 0\n"
    "  extresdoor_startclosing w_dclose  100 0 0 0\n"
    "  extresdoor_cantopen     w_dlock   100 0 0 0\n"
    "}\n";
  if (mount_zip_mem_entry(v, "legacy_sounds", "SWATDATA/Data/Mission/Sound/A_Sounds.dat",
                          legacy_dat, sizeof legacy_dat - 1)) return NULL;

  static const char dlg_dat[] =
    "PLAYER ALL\n"
    "  CLR\n"
    "   1 R.PLAYER \"Clear.\"\n"
    "   DCLR0001.001\n"
    "RED_TEAM1 ALL\n"
    "  OFFICER_DOWN\n"
    "   1 R.RED_TEAM1 \"Man down!\"\n"
    "   DDOWN001.001\n"
    "ELEMENT RANDOM_1\n"
    "  NO_AMMO\n"
    "   1 R.ELEMENT \"Out R1\"\n"
    "   DNA10001.001\n"
    "ELEMENT RANDOM_2\n"
    "  NO_AMMO\n"
    "   1 R.ELEMENT \"Out R2\"\n"
    "   DNA20001.001\n"
    "ELEMENT RANDOM_3\n"
    "  NO_AMMO\n"
    "   1 R.ELEMENT \"Out R3\"\n"
    "   DNA30001.001\n"
    "SS1 ALL\n"
    "  SURRENDER\n"
    "   1 SS1 \"Don't shoot!\"\n"
    "   DSUS0001.001\n";
  if (mount_zip_mem_entry(v, "global_dlg", "SWATDATA/Data/Global/dialog.dat",
                          dlg_dat, sizeof dlg_dat - 1)) return NULL;

  static const char *const waves[] = {
    "w_carp_w", "w_carp_r", "w_water", "w_metal", "w_hard", "w_rug",
    "w_dopen", "w_dclose", "w_dlock", "w_magout", "w_magin", "w_dry",
    "w_drop_p", "w_body", "w_glass", "w_bmet", "w_ric", "w_pick",
    "w_pdone", "w_disarm", "w_cuff", "w_closet", "w_fbth", "w_csg", "w_c2",
    "m_stealth", "m_dyn", "m_medal", "m_brief",
    "DCLR0001001", "DDOWN001001", "DNA10001001", "DNA20001001", "DNA30001001", "DSUS0001001"
  };
  for (size_t i = 0; i < sizeof waves / sizeof waves[0]; i++) {
    char vp[64];
    snprintf(vp, sizeof vp, "%s.wav", waves[i]);
    if (mount_wave(v, vp, (int16_t)(4000 + (int)(i * 200)), (unsigned)(2 + (i % 7))))
      return NULL;
  }
  return v;
}

static int test_materials_doors_and_sfx(void)
{
  struct swat3_vfs *v = build_parity_vfs();
  CHECK(v);
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && !swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));

  /* Build 4 floor patches with different material classes + 1 door entity. */
  static const char *const texs[] = {
    "carpet_blue", "water_pool", "steel_plate", "wood_plank"
  };
  const size_t nverts = 16;
  free(sim->scn.verts); free(sim->scn.indices); free(sim->scn.planes); free(sim->scn.polys);
  sim->scn.verts = calloc(nverts, sizeof *sim->scn.verts);
  sim->scn.indices = calloc(nverts, sizeof *sim->scn.indices);
  sim->scn.planes = calloc(1, sizeof *sim->scn.planes);
  sim->scn.polys = calloc(4, sizeof *sim->scn.polys);
  CHECK(sim->scn.verts && sim->scn.indices && sim->scn.planes && sim->scn.polys);
  *sim->scn.planes = (struct swat3_plane){0.f, 1.f, 0.f, 0.f};
  for (uint32_t p = 0; p < 4; p++) {
    float x0 = (float)p * 100.f - 40.f, x1 = x0 + 80.f;
    uint32_t base = p * 4u;
    sim->scn.verts[base + 0] = (struct swat3_vec3){x0, 0.f, -40.f};
    sim->scn.verts[base + 1] = (struct swat3_vec3){x1, 0.f, -40.f};
    sim->scn.verts[base + 2] = (struct swat3_vec3){x1, 0.f,  40.f};
    sim->scn.verts[base + 3] = (struct swat3_vec3){x0, 0.f,  40.f};
    for (uint32_t k = 0; k < 4; k++)
      sim->scn.indices[base + k] = base + k;
    sim->scn.polys[p].num_verts = 4;
    sim->scn.polys[p].first_corner = base;
    sim->scn.polys[p].cell_id = 0;
    snprintf(sim->scn.polys[p].tex_name, sizeof sim->scn.polys[p].tex_name, "%s", texs[p]);
  }
  free(sim->floor_surfaces);
  sim->floor_surfaces = NULL;
  sim->nfloor_surfaces = 0;
  free(sim->floor_grid);
  sim->floor_grid = NULL;
  sim->scn.nverts = sim->scn.ncorners = (uint32_t)nverts;
  sim->scn.nplanes = 1;
  sim->scn.npolys = 4;

  /* Rebuild floor surfaces via scenario entity door setup + floor classification check. */
  CHECK(swat3_sim_floor_material(sim, (struct swat3_vec3){  0.f, 32.f, 0.f}) == SWAT3_MAT_CARPET);
  CHECK(swat3_sim_floor_material(sim, (struct swat3_vec3){100.f, 32.f, 0.f}) == SWAT3_MAT_LIQUID);
  CHECK(swat3_sim_floor_material(sim, (struct swat3_vec3){200.f, 32.f, 0.f}) == SWAT3_MAT_STEEL);
  CHECK(swat3_sim_floor_material(sim, (struct swat3_vec3){300.f, 32.f, 0.f}) == SWAT3_MAT_WOOD);

  /* Register one door with SoundType=extresdoor near origin. */
  CHECK(make_entities(&sim->scn, 1) == 0);
  kv(&sim->scn.entities[0], "classname", "func_door");
  kv(&sim->scn.entities[0], "SoundType", "extresdoor");
  sim->ndoors = 1;
  memset(&sim->doors[0], 0, sizeof sim->doors[0]);
  sim->doors[0].submodel_idx = -1;
  sim->doors[0].hinge = (struct swat3_vec3){0.f, 0.f, 0.f};
  sim->doors[0].latch = (struct swat3_vec3){20.f, 0.f, 0.f};
  sim->door_ent_idx[0] = 0;
  CHECK(swat3_sim_door_sound_type(sim, (struct swat3_vec3){10.f, 0.f, 0.f}) != NULL);
  CHECK(!strcasecmp(swat3_sim_door_sound_type(sim, (struct swat3_vec3){10.f, 0.f, 0.f}), "extresdoor"));

  struct swat3_audio *a = swat3_audio_create(v);
  CHECK(a);
  CHECK(sim->nmissions >= 1u && sim->missions != NULL);
  snprintf(sim->missions[0].map_name, sizeof sim->missions[0].map_name, "MissionA");
  sim->loaded = 1;
  sim->sa.cells[0].reverb = 0.f;
  swat3_audio_update(a, sim, 1, 0);

  /* Per-material carpet run vs walk vs water vs steel + door SoundType flat legacy. */
  int16_t lr[256], drain[2048];
  const struct {
    enum swat3_sa_event_kind kind;
    struct swat3_vec3 pos;
    const char *msg;
  } events[] = {
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f, 32.f, 0.f}, NULL},
    {SWAT3_SA_FOOTSTEP_RUN,     {  0.f, 32.f, 0.f}, NULL},
    {SWAT3_SA_FOOTSTEP_RUN,     {100.f, 32.f, 0.f}, NULL},
    {SWAT3_SA_FOOTSTEP_RUN,     {200.f, 32.f, 0.f}, NULL},
    {SWAT3_SA_DOOR,             { 10.f,  0.f, 0.f}, "@DOOR:open"},
    {SWAT3_SA_DOOR,             { 10.f,  0.f, 0.f}, "@DOOR:close"},
    {SWAT3_SA_DOOR,             { 10.f,  0.f, 0.f}, "@DOOR:cantopen"},
    {SWAT3_SA_BREACH_C2,        {  0.f,  0.f, 0.f}, NULL},
    {SWAT3_SA_FLASHBANG,        {  0.f,  0.f, 0.f}, "csg_explode"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "MagOut_M4"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "MagIn_M4"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "NoAmmo_Rifle"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "DropPistol*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "Bodyfall_*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "bullet_glass*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "bullet_metal*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "ric*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "Picklock"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "PickLockDone"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "disarmed"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "cuff"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "Closetexit"},
    {SWAT3_SA_FOOTSTEP_STEALTH, {  0.f,  0.f, 0.f}, "fb_throw"},
  };
  for (size_t i = 0; i < sizeof events / sizeof events[0]; i++) {
    for (int d = 0; d < 6; d++)
      swat3_audio_mix(a, drain, 1024);
    sim->tick += 30;
    sim->player.pos = events[i].pos;
    uint64_t h0 = sim_digest(sim);
    swat3_audio_event(a, events[i].kind, events[i].pos, -1, events[i].msg);
    swat3_audio_update(a, sim, 1, 0);
    swat3_audio_mix(a, lr, 128);
    CHECK(peak_abs(lr, 128, 0) > 100);
    CHECK(sim_digest(sim) == h0);
  }

  /* Verify carpet run uses w_carp_r (distinct from w_carp_w) using exact mixed samples. */
  int16_t carp_w[64], carp_r[64];
  for (int d = 0; d < 6; d++)
    swat3_audio_mix(a, drain, 1024);
  sim->tick += 30;
  sim->player.pos = (struct swat3_vec3){0.f, 32.f, 0.f};
  swat3_audio_event(a, SWAT3_SA_FOOTSTEP_STEALTH, sim->player.pos, -1, NULL);
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_mix(a, carp_w, 32);
  for (int d = 0; d < 6; d++)
    swat3_audio_mix(a, drain, 1024);
  sim->tick += 30;
  swat3_audio_event(a, SWAT3_SA_FOOTSTEP_RUN, sim->player.pos, -1, NULL);
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_mix(a, carp_r, 32);
  CHECK(memcmp(carp_w, carp_r, sizeof carp_w) != 0);

  swat3_audio_destroy(a);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_music_escalation_and_shell(void)
{
  struct swat3_vfs *v = build_parity_vfs();
  CHECK(v);
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && !swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));

  /* Populate mission[0] entrypoint music while worldspawn omits music keys. */
  CHECK(sim->nmissions >= 1u && sim->missions != NULL);
  snprintf(sim->missions[0].map_name, sizeof sim->missions[0].map_name, "synthetic");
  sim->missions[0].nentrypoints = 1;
  snprintf(sim->missions[0].entrypoints[0].stealth_music,
           sizeof sim->missions[0].entrypoints[0].stealth_music, "ep_stealth");
  snprintf(sim->missions[0].entrypoints[0].dynamic_music,
           sizeof sim->missions[0].entrypoints[0].dynamic_music, "ep_dyn");
  sim->loaded = 1;
  sim->current_mission = 0;
  sim->roe_mode = SWAT3_ROE_STEALTH;
  CHECK(make_entities(&sim->scn, 1) == 0);
  kv(&sim->scn.entities[0], "classname", "worldspawn");

  struct swat3_audio *a = swat3_audio_create(v);
  CHECK(a);

  /* Shell music plays MedalMusic / BriefingDay only while playing == 0. */
  int16_t shell_lr[512];
  swat3_audio_shell_music(a, "MedalMusic");
  swat3_audio_mix(a, shell_lr, 256);
  CHECK(peak_abs(shell_lr, 256, 0) > 1000);
  swat3_audio_shell_music(a, "none");
  swat3_audio_mix(a, shell_lr, 256);
  CHECK(peak_abs(shell_lr, 256, 0) == 0);

  /* Enter gameplay -> entrypoint stealth music plays. */
  sim->tick = 10;
  swat3_audio_update(a, sim, 1, 0);
  int16_t stealth_lr[512], dyn_lr[512];
  swat3_audio_mix(a, stealth_lr, 256);
  CHECK(peak_abs(stealth_lr, 256, 0) > 1000);

  /* Gunfire escalates stealth -> dynamic music even in STEALTH RoE for 15s (450 ticks). */
  sim->tick++;
  swat3_audio_event(a, SWAT3_SA_GUNSHOT_UNSUPPRESSED, sim->player.pos, -1, NULL);
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_mix(a, dyn_lr, 256);
  CHECK(peak_abs(dyn_lr, 256, 0) > 1000);
  CHECK(memcmp(stealth_lr, dyn_lr, sizeof dyn_lr) != 0);

  /* At tick + 400 (< 450 ticks): still holding dynamic music. */
  sim->tick += 400;
  swat3_audio_update(a, sim, 1, 0);
  int16_t hold_lr[512];
  swat3_audio_mix(a, hold_lr, 256);
  CHECK(peak_abs(hold_lr, 256, 0) > 1000);
  CHECK(memcmp(hold_lr, stealth_lr, sizeof hold_lr) != 0);

  /* Beyond 15s hysteresis window: reverts cleanly to stealth music. */
  sim->tick += 60;
  swat3_audio_update(a, sim, 1, 0);
  int16_t revert_lr[512];
  swat3_audio_mix(a, revert_lr, 256);
  CHECK(peak_abs(revert_lr, 256, 0) > 1000);

  swat3_audio_destroy(a);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_dialog_arbitration_and_spatial(void)
{
  struct swat3_vfs *v = build_parity_vfs();
  CHECK(v);
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && !swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));
  sim->sa.cells[0].reverb = 0.f;
  sim->player.pos = (struct swat3_vec3){0.f, 0.f, 0.f};
  sim->player.yaw_rad = 0.f;

  /* Configure suspect NPC skin 0 with 3-char class prefix "SS1". */
  CHECK(sim->roster.skins && sim->roster.nskins >= 1u);
  snprintf(sim->roster.skins[0].id, sizeof sim->roster.skins[0].id, "ss1_a");
  snprintf(sim->roster.skins[0].lod0, sizeof sim->roster.skins[0].lod0, "ss1_lod0.gsm");
  sim->nnpcs = 1;
  sim->npcs[0].active = 1;
  sim->npcs[0].role = SWAT3_ROLE_SUSPECT;
  sim->npcs[0].state = SWAT3_NPC_IDLE;
  sim->npcs[0].skin_idx = 0;
  sim->npcs[0].pos = (struct swat3_vec3){0.f, 0.f, 120.f};
  snprintf(sim->npcs[0].name, sizeof sim->npcs[0].name, "Suspect0");

  struct swat3_audio *a = swat3_audio_create(v);
  CHECK(a);
  swat3_audio_update(a, sim, 1, 0);

  /* 1. Routine dedup + Priority-2 preemption of queued routine CLR. */
  sim->tick++;
  swat3_audio_event(a, SWAT3_SA_RADIO, sim->player.pos, -1, "@DLG:PLAYER:CLR:ALL");
  swat3_audio_event(a, SWAT3_SA_RADIO, sim->player.pos, -1, "@DLG:PLAYER:CLR:ALL");
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Clear.") == 0);
  CHECK(swat3_audio_dialog_stats(a).queued == 1); /* Duplicate CLR skipped. */

  /* A repeat during playback must not put another copy on the queue. */
  sim->tick++;
  swat3_audio_event(a, SWAT3_SA_RADIO, sim->player.pos, -1, "@DLG:PLAYER:CLR:ALL");
  swat3_audio_update(a, sim, 1, 0);
  CHECK(swat3_audio_dialog_stats(a).queued == 1);

  /* An urgent report still preempts distinct queued routine chatter. */
  sim->tick++;
  swat3_audio_event(a, SWAT3_SA_RADIO, sim->npcs[0].pos, -1, "@DLG:SS1:SURRENDER:ALL");
  swat3_audio_event(a, SWAT3_SA_RADIO, sim->player.pos, -1, "@DLG:RED_TEAM1:OFFICER_DOWN:ALL");
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Clear.") == 0);
  int16_t lr[512], drain[2048];
  for (int d = 0; d < 6; d++)
    swat3_audio_mix(a, drain, 1024); /* Finish 4410-sample Clear. wave */
  sim->tick += 30;
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Man down!") == 0);

  /* Flush remaining playback. */
  for (int d = 0; d < 6; d++)
    swat3_audio_mix(a, drain, 1024);
  sim->tick += 30;
  swat3_audio_update(a, sim, 1, 0);
  CHECK(swat3_audio_dialog_stats(a).started == 2);

  /* Once the original has finished, the same cue can play again. */
  swat3_audio_event(a, SWAT3_SA_RADIO, sim->player.pos, -1, "@DLG:PLAYER:CLR:ALL");
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Clear.") == 0);

  /* 2. RANDOM_1..3 rotation across repeated NO_AMMO:* events. */
  char caps[3][64];
  for (int r = 0; r < 3; r++) {
    for (int d = 0; d < 6; d++)
      swat3_audio_mix(a, drain, 1024);
    sim->tick += 30;
    swat3_audio_event(a, SWAT3_SA_RADIO, sim->player.pos, -1, "@DLG:ELEMENT:NO_AMMO:*");
    swat3_audio_update(a, sim, 1, 0);
    snprintf(caps[r], sizeof caps[r], "%s", swat3_audio_caption(a));
    CHECK(strncmp(caps[r], "Out R", 5) == 0);
  }
  CHECK(strcmp(caps[0], caps[1]) != 0 && strcmp(caps[1], caps[2]) != 0 && strcmp(caps[0], caps[2]) != 0);

  /* 3. Moving 3-char class speaker panning: start on left (+Z) then move right (-Z). */
  for (int d = 0; d < 6; d++)
    swat3_audio_mix(a, drain, 1024);
  sim->tick += 30;
  swat3_audio_update(a, sim, 1, 0);
  sim->tick++;
  sim->npcs[0].pos = (struct swat3_vec3){0.f, 0.f, 120.f};
  swat3_audio_event(a, SWAT3_SA_RADIO, sim->npcs[0].pos, -1, "@DLG:SS1:SURRENDER:ALL");
  swat3_audio_update(a, sim, 1, 0);
  CHECK(strcmp(swat3_audio_caption(a), "Don't shoot!") == 0);
  CHECK(swat3_audio_dialog_stats(a).actor_lines >= 1);
  swat3_audio_mix(a, lr, 256);
  size_t left_l = sum_channel_abs(lr, 256, 0), left_r = sum_channel_abs(lr, 256, 1);
  CHECK(left_l > left_r);

  sim->tick++;
  sim->npcs[0].pos = (struct swat3_vec3){0.f, 0.f, -120.f};
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_mix(a, lr, 256);
  size_t right_l = sum_channel_abs(lr, 256, 0), right_r = sum_channel_abs(lr, 256, 1);
  CHECK(right_r > right_l);

  /* Enemy class missing verb must never fall back to SWAT ELEMENT. */
  size_t q_before = swat3_audio_dialog_stats(a).queued;
  sim->tick += 30;
  uint64_t h0 = sim_digest(sim);
  swat3_audio_event(a, SWAT3_SA_RADIO, sim->npcs[0].pos, -1, "@DLG:SS1:CLR:*");
  swat3_audio_update(a, sim, 1, 0);
  CHECK(swat3_audio_dialog_stats(a).queued == q_before);
  CHECK(sim_digest(sim) == h0);

  swat3_audio_destroy(a);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_swat4_blue_two_radio(struct swat3_sim *sim)
{
  /* Generated 440 Hz Vorbis tone for the loose SWAT 4 voice loader. */
  static const char tone[] =
    "\x4f\x67\x67\x53\x00\x02\x00\x00\x00\x00\x00\x00\x00\x00\x3f\xe8\xce\x70\x00\x00"
    "\x00\x00\x8d\xd4\xf5\x74\x01\x1e\x01\x76\x6f\x72\x62\x69\x73\x00\x00\x00\x00\x01"
    "\x40\x1f\x00\x00\x00\x00\x00\x00\xb0\x36\x00\x00\x00\x00\x00\x00\x99\x01\x4f\x67"
    "\x67\x53\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x3f\xe8\xce\x70\x01\x00\x00\x00"
    "\xdb\x62\xf1\xdf\x0b\x3f\xff\xff\xff\xff\xff\xff\xff\xff\xff\xb5\x03\x76\x6f\x72"
    "\x62\x69\x73\x0c\x00\x00\x00\x4c\x61\x76\x66\x36\x31\x2e\x37\x2e\x31\x30\x33\x01"
    "\x00\x00\x00\x1f\x00\x00\x00\x65\x6e\x63\x6f\x64\x65\x72\x3d\x4c\x61\x76\x63\x36"
    "\x31\x2e\x31\x39\x2e\x31\x30\x31\x20\x6c\x69\x62\x76\x6f\x72\x62\x69\x73\x01\x05"
    "\x76\x6f\x72\x62\x69\x73\x12\x42\x43\x56\x01\x00\x00\x01\x00\x0c\x52\x14\x21\x25"
    "\x19\x53\x4a\x63\x08\x95\x52\x52\x29\x05\x1d\x63\x50\x5b\x47\x1d\x63\xd4\x39\x46"
    "\x21\x64\x10\x53\x88\x49\x19\xa5\x7b\x4f\x2a\x95\x58\x4a\xc8\x11\x52\x58\x29\x45"
    "\x1d\x53\x4c\x53\x49\x95\x52\x96\x29\x45\x1d\x63\x14\x53\x48\x21\x53\xd6\x31\x65"
    "\xa1\x73\x14\x4b\x86\x49\x09\x25\x6c\x4d\xae\x74\x16\x4b\xe8\x99\x63\x96\x31\x46"
    "\x1d\x63\xce\x5a\x4a\x9d\x63\xd6\x31\x45\x1d\x63\x52\x52\x49\xa1\x73\x18\x3a\x66"
    "\x25\x64\x14\x3a\x46\xc5\xe8\x62\x7c\x30\x3a\x95\xa2\x42\x28\xbe\xc7\xde\x52\xe9"
    "\x2d\x85\x8a\x5b\x8a\xbd\xd7\x1a\x53\xeb\x2d\x84\x18\x4b\x69\xc1\x08\x61\x73\xed"
    "\xb5\xd5\xdc\x4a\x6a\xc5\x18\x63\x8c\x31\xc6\xc5\xe2\x53\x28\x82\xd0\x90\x55\x00"
    "\x00\x01\x00\x00\x40\x04\x01\x42\x43\x56\x01\x00\x0a\x00\x00\xc2\x50\x0c\x45\x51"
    "\x80\xd0\x90\x55\x00\x40\x06\x00\x80\x00\x14\x45\x71\x14\xc7\x71\x1c\x47\x92\x24"
    "\xcb\x02\x42\x43\x56\x01\x00\x40\x00\x00\x02\x00\x00\x28\x8e\xe1\x28\x92\x23\x49"
    "\x92\x64\x59\x96\x65\x59\x96\xa6\x79\x96\xa8\xb9\xaa\x2f\xfb\xae\x2e\xeb\xae\xed"
    "\xea\xba\x0e\x84\x86\xac\x04\x00\xc8\x00\x00\x18\x86\x21\x87\xde\x49\xcc\x90\x53"
    "\x90\x49\x26\x29\x55\xcc\x39\x08\xa1\xf5\x0e\x39\xe5\x14\x64\xd2\x52\xc6\x98\x62"
    "\x8c\x51\xce\x90\x53\x0c\x31\x05\x31\x86\xd0\x29\x85\x10\xd4\x4e\x39\xa5\x0c\x22"
    "\x08\x43\x48\x9d\x64\xce\x20\x4b\x3d\xe8\xe0\x62\xe7\x38\x10\x1a\xb2\x22\x00\x88"
    "\x02\x00\x00\x8c\x41\x8c\x21\xc6\x90\x73\x0c\x4a\x06\x21\x72\x8e\x49\xc8\x20\x44"
    "\xce\x39\x29\x9d\x94\x4c\x4a\x28\xad\xb4\x96\x49\x09\x2d\x95\xd6\x22\xe7\x9c\x94"
    "\x4e\x4a\x26\xa5\xb4\x16\x52\xcb\xa4\x94\xd6\x42\x2b\x05\x00\x00\x04\x38\x00\x00"
    "\x04\x58\x08\x85\x86\xac\x08\x00\xa2\x00\x00\x10\x83\x90\x52\x48\x29\xc4\x94\x62"
    "\x4e\x31\x87\x94\x52\x8e\x29\xc7\x90\x52\xcc\x39\xc5\x98\x72\x8c\x31\xe8\x20\x54"
    "\xcc\x31\xc8\x1c\x84\x48\x29\xc5\x18\x73\x4e\x39\xe6\x20\x64\x0c\x2a\xe6\x1c\x84"
    "\x0c\x32\x01\x00\x00\x01\x0e\x00\x00\x01\x16\x42\xa1\x21\x2b\x02\x80\x38\x01\x00"
    "\x83\x24\x69\x9a\xa5\x69\xa2\x68\x69\x9a\x28\x7a\xa6\xa8\xaa\xa2\x28\xaa\xaa\xe5"
    "\x79\xa6\xe9\x99\xa6\xaa\x7a\xa2\xa9\xaa\xa6\xaa\xba\xae\xa9\xaa\xae\x6c\x79\x9e"
    "\x69\x7a\xa6\xa8\xaa\x9e\x29\xaa\xaa\xa9\xaa\xae\x6b\xaa\xaa\xeb\x8a\xaa\x6a\xcb"
    "\xa6\xab\xda\xb6\xe9\xaa\xb6\xec\xca\xb2\x6e\xbb\xb2\xac\xdb\x9e\xaa\xca\xb6\xa9"
    "\xba\xb2\x6e\xaa\xae\x6d\xbb\xb2\x6c\xeb\xae\x2c\xdb\xba\xe4\x79\xaa\xea\x99\xa6"
    "\xeb\x7a\xa6\xe9\xba\xaa\xeb\xda\xb2\xea\xba\xb2\xed\x99\xa6\xeb\x8a\xaa\x2b\xdb"
    "\xa6\xeb\xca\xb2\xeb\xca\xb6\xad\xca\xb2\xae\x6b\xa6\xe9\xba\xa2\xab\xda\xae\xa9"
    "\xba\xb2\xed\xca\xae\x6d\xbb\xb2\xac\xfb\xa6\xeb\xea\xb6\xea\xca\xba\xae\xca\xb2"
    "\xee\xdb\xb6\xae\xfb\xb2\xad\x0b\xbb\xe8\xba\xb6\xae\xca\xae\xae\xab\xb2\xac\xeb"
    "\xb2\x2d\xeb\xb6\x6c\xdb\x42\xc9\xf3\x54\xd5\x33\x4d\xd7\xf5\x4c\xd3\x75\x55\xd7"
    "\xb5\x6d\xd5\x75\x6d\x5b\x33\x4d\xd7\x35\x5d\x57\x96\x45\xd5\x75\x65\xd5\x95\x75"
    "\x5d\x75\x65\x5b\xf7\x4c\xd3\x75\x4d\x57\x95\x65\xd3\x55\x65\x59\x95\x65\xdd\x76"
    "\x65\x57\x97\x45\xd7\xb5\x6d\x55\x96\x7d\x5d\x75\x65\x5f\x97\x6d\xdd\xf7\x65\x59"
    "\xd7\x7d\xd3\x75\x75\x5b\x95\x65\xdb\x57\x65\x59\xf7\x65\x5d\xf7\x85\x59\xb7\x7d"
    "\xdd\x53\x55\x5b\x37\x5d\x57\xd7\x4d\xd7\xd5\x7d\x5b\xd7\x7d\x61\xb6\x6d\xdf\x17"
    "\x5d\x57\xd7\x55\xd9\xd6\x85\x55\x96\x75\xdf\xd6\x7d\x65\x98\x75\x9d\x30\xba\xae"
    "\xae\xab\xb6\xec\xeb\xaa\x2c\xeb\xbe\xae\xeb\xc6\x30\xeb\xba\x30\xac\xba\x6d\xfc"
    "\xae\xad\x0b\xc3\xab\xeb\xc6\xb1\xeb\xbe\xae\xdc\xbe\x8f\x6a\xdb\xbe\xf0\xea\xb6"
    "\x31\xbc\xba\x6e\x1c\xbb\xb0\x1b\xbf\xed\xfb\xc6\xb1\xa9\xaa\x6d\x9b\xae\xab\xeb"
    "\xa6\x2b\xeb\xba\x6c\xeb\xbe\x6f\xeb\xba\x71\x8c\xae\xab\xeb\xaa\x2c\xfb\xba\xea"
    "\xca\xbe\x6f\xeb\xba\xf0\xeb\xbe\x2f\x0c\xa3\xeb\xea\xba\x2a\xcb\xba\xb0\xda\xb2"
    "\xaf\xcb\xba\x2e\x0c\xbb\xae\x1b\xc3\x6a\xdb\xc2\xee\xda\xba\x70\xcc\xb2\x2e\x0c"
    "\xb7\xef\x2b\xc7\xaf\x0b\x43\xd5\xb6\x85\xe1\xd5\x75\xa3\xab\xdb\xc6\x6f\x0b\xc3"
    "\xd2\x37\x76\xbe\x00\x00\x80\x01\x07\x00\x80\x00\x13\xca\x40\xa1\x21\x2b\x02\x80"
    "\x38\x01\x00\x06\x21\x08\x15\x63\x10\x2a\xc6\x20\x84\x10\x52\x0a\x21\xa4\x54\x31"
    "\x06\x21\x63\x0e\x4a\xc6\x1c\x94\x10\x4a\x49\x21\x94\xd2\x2a\xc6\x20\x64\x8e\x49"
    "\xc8\x1c\x93\x10\x4a\x68\xa9\x94\xd0\x4a\x28\xa5\xa5\x50\x4a\x4b\xa1\x94\xd6\x52"
    "\x6a\x2d\xa6\xd4\x5a\x0c\xa1\xb4\x14\x4a\x69\xad\x94\xd2\x5a\x6a\x29\xb6\xd4\x52"
    "\x6c\x15\x63\x10\x32\xe7\xa4\x64\x8e\x49\x28\xa5\xb4\x56\x4a\x69\x29\x73\x4c\x4a"
    "\xc6\xa0\xa4\x0e\x42\x2a\xa5\xa4\xd2\x4a\x49\xad\x65\xce\x49\xc9\xa0\xa3\xd2\x39"
    "\x48\xa9\xa4\xd2\x52\x49\xa9\xb5\x50\x4a\x6b\xa1\x94\xd6\x4a\x4a\xb1\xa5\xd2\x4a"
    "\x6d\xad\xc5\x1a\x4a\x69\x2d\xa4\xd2\x5a\x49\xa9\xb5\xd4\x52\x6d\xad\xb5\x5a\x23"
    "\xc6\x20\x64\x8c\x41\xc9\x9c\x93\x52\x4a\x49\xa9\x94\xd2\x5a\xe6\x9c\x94\x0e\x3a"
    "\x2a\x99\x83\x92\x4a\x29\xa9\x95\x92\x52\xac\x98\x93\xd2\x41\x28\x25\x83\x8c\x4a"
    "\x49\xa5\xb5\x92\x4a\x2b\xa1\x94\xd6\x4a\x4a\xb1\x85\x52\x5a\x6b\xad\xd5\x98\x52"
    "\x4b\x35\x94\x92\x5a\x49\xa9\xc5\x50\x4a\x6b\xad\xb5\x1a\x53\x2b\x35\x85\x50\x52"
    "\x0b\xa5\xb4\x16\x4a\x69\xad\xb5\x56\x6b\x6a\x2d\xb6\x50\x42\x6b\xa1\xa4\x16\x4b"
    "\x2a\x31\xb5\x16\x63\x6d\xad\xc5\x18\x4a\x69\xad\xa4\x12\x5b\x29\xa9\xc5\x16\x5b"
    "\x8d\xad\xb5\x58\x53\x4b\x35\x96\x92\x62\x6c\xad\xd5\xd8\x4a\x2d\x39\xd6\x5a\x6b"
    "\x4a\x2d\xd6\xd2\x52\x8c\xad\xb5\x98\x5b\x4c\xb9\xc5\x58\x6b\x0d\x25\xb4\x16\x4a"
    "\x69\xad\x94\xd2\x5a\x4a\xad\xc5\xd6\x5a\xad\xa1\x94\xd6\x4a\x2a\xb1\x95\x92\x5a"
    "\x6c\xad\xd5\xd8\x5a\x8c\x35\x94\xd2\x62\x29\x29\xb5\x90\x4a\x6c\xad\xb5\x58\x5b"
    "\x6c\x35\xa6\x96\x62\x6c\xb1\xd5\x58\x52\x8b\x31\xc6\x58\x73\x4b\xb5\xd5\x94\x5a"
    "\x8b\xad\xb5\x58\x4b\x2b\x35\xc6\x18\x6b\x6e\x35\xe5\x52\x00\x00\xc0\x80\x03\x00"
    "\x40\x80\x09\x65\xa0\xd0\x90\x95\x00\x40\x14\x00\x00\x60\x0c\x63\x8c\x41\x68\x14"
    "\x72\xcc\x39\x29\x8d\x52\xce\x39\x27\x25\x73\x0e\x42\x08\x29\x65\xce\x41\x08\x21"
    "\xa5\xce\x39\x08\xa5\xb4\xd4\x39\x07\xa1\x94\x94\x42\x29\x29\xa5\x14\x5b\x28\x25"
    "\xa5\xd6\x5a\x2c\x00\x00\xa0\xc0\x01\x00\x20\xc0\x06\x4d\x89\xc5\x01\x0a\x0d\x59"
    "\x09\x00\x44\x01\x00\x20\xc6\x28\xc5\x18\x84\xc6\x20\xa5\x18\x83\xd0\x18\xa3\x14"
    "\x63\x10\x2a\xa5\x18\x73\x0e\x42\xa5\x14\x63\xce\x41\xc8\x18\x73\xce\x41\x29\x19"
    "\x63\xce\x41\x27\x25\x84\x10\x42\x29\xa5\x84\x10\x42\x28\xa5\x94\x02\x00\x00\x0a"
    "\x1c\x00\x00\x02\x6c\xd0\x94\x58\x1c\xa0\xd0\x90\x15\x01\x40\x14\x00\x00\x60\x0c"
    "\x62\x0c\x31\x86\x20\x74\x52\x3a\x29\x11\x84\x4c\x4a\x27\xa5\x91\x12\x5a\x0b\x29"
    "\x65\x96\x4a\x8a\x25\xc6\xcc\x5a\x89\xad\xc4\xd8\x48\x09\xad\x85\xd6\x32\x6b\x25"
    "\xc6\xd2\x62\x46\xad\xc4\x58\x62\x2a\x00\x00\xec\xc0\x01\x00\xec\xc0\x42\x28\x34"
    "\x64\x25\x00\x90\x07\x00\x40\x18\xa3\x14\x63\xce\x39\x67\x10\x62\xcc\x39\x08\x21"
    "\x34\x08\x31\xe6\x1c\x84\x10\x2a\xc6\x9c\x73\x0e\x42\x08\x15\x63\xce\x39\x07\x21"
    "\x84\xce\x39\xe7\x20\x84\x10\x42\xe7\x9c\x73\x10\x42\x08\xa1\x83\x10\x42\x08\xa5"
    "\x94\xd2\x41\x08\x21\x84\x52\x4a\xe9\x20\x84\x10\x42\x29\xa5\x74\x10\x42\x08\xa1"
    "\x94\x52\x0a\x00\x00\x2a\x70\x00\x00\x08\xb0\x51\x64\x73\x82\x91\xa0\x42\x43\x56"
    "\x02\x00\x79\x00\x00\x80\x31\x4a\x39\x27\x25\xa5\x46\x29\xc6\x20\xa4\x14\x5b\xa3"
    "\x14\x63\x10\x52\x6a\xad\x62\x0c\x42\x4a\xad\xc5\x58\x31\x06\x21\xa5\xd6\x62\xec"
    "\x20\xa4\xd4\x5a\x8c\xb5\x76\x10\x52\x6a\x2d\xc6\x5a\x43\x4a\xad\xc5\x58\x6b\xce"
    "\x21\xa5\xd6\x62\xac\x35\xd7\xd4\x5a\x8c\xb5\xe6\xdc\x7b\x6a\x2d\xc6\x5a\x73\xce"
    "\xb9\x00\x00\xdc\x05\x07\x00\xb0\x03\x1b\x45\x36\x27\x18\x09\x2a\x34\x64\x25\x00"
    "\x90\x07\x00\x40\x20\xa4\x14\x63\x8c\x39\x87\x94\x62\x8c\x31\xe7\x9c\x43\x4a\x31"
    "\xc6\x98\x73\xce\x29\xc6\x18\x73\xce\x39\xe7\x14\x63\x8c\x39\xe7\x9c\x73\x8c\x31"
    "\xe7\x9c\x73\xce\x39\xc6\x98\x73\xce\x39\xe7\x9c\x73\xce\x39\xe7\xa0\x83\x90\x39"
    "\xe7\x9c\x73\xd0\x41\xe8\x9c\x73\xce\x39\x08\x21\x74\xce\x39\xe7\x1c\x84\x10\x0a"
    "\x00\x00\x2a\x70\x00\x00\x08\xb0\x51\x64\x73\x82\x91\xa0\x42\x43\x56\x02\x00\xe1"
    "\x00\x00\x80\x31\x94\x52\x4a\x29\xa5\x94\x52\x4a\xa8\xa3\x94\x52\x4a\x29\xa5\x94"
    "\x52\x02\x21\xa5\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94"
    "\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94"
    "\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94"
    "\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94"
    "\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94"
    "\x52\x4a\x29\xa5\x94\x52\x4a\x29\x95\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x94\x52"
    "\x4a\x29\xa5\x00\x20\xdf\x0a\x07\x00\xff\x07\x1b\x67\x58\x49\x3a\x2b\x1c\x0d\x2e"
    "\x34\x64\x25\x00\x10\x0e\x00\x00\x18\xc3\x18\x84\x8c\x39\x27\x25\xa5\x86\x31\x08"
    "\xa5\x74\x4e\x4a\x49\x25\x35\x8c\x41\x28\xa5\x73\x12\x52\x4a\x29\x83\xd0\x5a\x6a"
    "\xa5\xa4\xd2\x52\x4a\x19\x84\x94\x62\x0b\x21\x95\x94\x5a\x0a\xa5\xb4\x56\x6b\x29"
    "\xa9\xb5\x94\x52\x28\x29\xc5\x1a\x4b\x4a\xa9\xa5\xd6\x32\xe7\x24\xa4\x92\x5a\x4b"
    "\xad\xb6\x98\x39\x07\xa5\xa4\xd6\x5a\x6a\xad\xc5\x10\x42\x4a\xb1\xb5\xd6\x52\x6b"
    "\xb1\x75\x52\x52\x49\xad\xb5\xd6\x5a\x6d\x2d\xa4\x94\x5a\x6b\x2d\xc6\xd6\x62\x6c"
    "\x25\xa5\x96\x5a\x6b\xa9\xc5\xd6\x5a\x4c\xa9\xb5\x16\x5b\x4b\x2d\xc6\xd6\x62\x4b"
    "\xad\xc5\xd8\x62\x8b\x31\xc6\x1a\x0b\x00\xe0\x6e\x70\x00\x80\x48\xb0\x71\x86\x95"
    "\xa4\xb3\xc2\xd1\xe0\x42\x43\x56\x02\x00\x21\x01\x00\x04\x32\x4a\x39\xe7\x9c\x83"
    "\x10\x42\x08\x21\x52\x8a\x31\xe7\xa0\x83\x10\x42\x08\x21\x44\x4a\x31\xe6\x9c\x83"
    "\x10\x42\x08\x21\x84\x8c\x31\xe7\x20\x84\x10\x42\x08\xa1\x94\x90\x31\xe6\x1c\x84"
    "\x10\x42\x08\x21\x84\x52\x3a\xe7\x20\x84\x50\x4a\x09\xa5\x94\x52\x4a\xe7\x1c\x84"
    "\x10\x42\x08\xa5\x94\x52\x4a\x09\x21\x84\x10\x42\x28\xa5\x94\x52\x4a\x29\x21\x84"
    "\x10\x4a\x29\xa5\x94\x52\x4a\x29\x25\x84\x10\x42\x28\xa5\x94\x52\x4a\x29\xa5\x84"
    "\x10\x42\x28\xa5\x94\x52\x4a\x29\xa5\x94\x10\x42\x28\xa5\x94\x52\x4a\x29\xa5\x94"
    "\x12\x42\x08\xa1\x94\x52\x4a\x29\xa5\x94\x52\x42\x08\xa5\x94\x52\x4a\x29\xa5\x94"
    "\x52\x4a\x28\x21\x84\x52\x4a\x29\xa5\x94\x52\x4a\x09\x25\x94\x52\x4a\x29\xa5\x94"
    "\x52\x4a\x29\x21\x94\x52\x4a\x29\xa5\x94\x52\x4a\x29\xa5\x00\x00\x80\x03\x07\x00"
    "\x80\x00\x23\xe8\x24\xa3\xca\x22\x6c\x34\xe1\xc2\x03\x10\x00\x00\x00\x02\x00\x02"
    "\x4c\x00\x81\x01\x82\x82\x51\x08\x02\x84\x11\x08\x00\x00\x00\x00\x00\x08\x00\xf8"
    "\x00\x00\x48\x0a\x80\x88\x88\x68\xe6\x0c\x0e\x10\x12\x14\x16\x18\x1a\x1c\x1e\x20"
    "\x22\x24\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x04\x4f\x67\x67\x53\x00"
    "\x04\x20\x03\x00\x00\x00\x00\x00\x00\x3f\xe8\xce\x70\x02\x00\x00\x00\x4c\xe4\xb6"
    "\x20\x05\x12\x10\x10\x11\x0d\x9e\x98\x99\x75\xe5\x0d\xec\x2b\x00\x00\x00\xa2\xa2"
    "\xd2\x8c\x8d\xbf\x00\xa6\x99\x99\xb3\x93\x57\x00\xb0\x05\x00\x00\x00\x00\x88\x70"
    "\x09\xa2\x99\x99\x75\xe5\x15\x00\x28\x00\x00\x00\x00\x80\xb0\x52\x00\x9e\xd0\x50"
    "\x78\xcd\x1b\xb8\x00\x00\x00\xa0\x5c\x34\x2c\xff\x3f\x03\x86\xcc\x8d\xff\xaf\x16"
    "\x00\x00\x90\xb7\x5f\xe6\x01";

  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp)
    tmp = ".";
  char root[1024], voice_dir[1048], path[1096];
  int len = snprintf(root, sizeof root, "%s/s4-radio-XXXXXX", tmp);
  CHECK(len > 0 && (size_t)len < sizeof root && mkdtemp(root));
  snprintf(voice_dir, sizeof voice_dir, "%s/OfficerBlueTwo", root);
  /* "Falling in." uses the generic acknowledgement cue. */
  snprintf(path, sizeof path, "%s/b2_CommandResponseRoger_1.ogg", voice_dir);
  FILE *file = mkdir(voice_dir, 0700) == 0 ? fopen(path, "wb") : NULL;
  int written = 0;
  if (file) {
    written = fwrite(tone, 1, sizeof tone - 1u, file) == sizeof tone - 1u;
    if (fclose(file) != 0)
      written = 0;
  }

  struct swat3_audio *audio = written ? swat3_audio_create(NULL) : NULL;
  int mounted = audio && swat3_audio_mount_swat4(audio, root) == 0;
  int blue_one_peak = 0, blue_two_peak = 0;
  if (mounted) {
    int16_t lr[512];
    sim->swat4.flags |= SWAT4_SIM_ACTIVE;
    swat3_audio_update(audio, sim, 1, 0);
    swat3_audio_event(audio, SWAT3_SA_RADIO, sim->player.pos, -1, "Blue 1: Falling in.");
    swat3_audio_update(audio, sim, 1, 0);
    swat3_audio_mix(audio, lr, 256);
    blue_one_peak = peak_abs(lr, 256, 0);
    sim->tick += 30;
    swat3_audio_event(audio, SWAT3_SA_RADIO, sim->player.pos, -1, "Blue 2: Falling in.");
    swat3_audio_update(audio, sim, 1, 0);
    swat3_audio_mix(audio, lr, 256);
    blue_two_peak = peak_abs(lr, 256, 0);
  }
  swat3_audio_destroy(audio);
  int removed_clip = unlink(path);
  int removed_voice_dir = rmdir(voice_dir);
  int removed_root = rmdir(root);
  CHECK(mounted);
  CHECK(removed_clip == 0 && removed_voice_dir == 0 && removed_root == 0);
  CHECK(blue_one_peak == 0);
  CHECK(blue_two_peak > 100);
  return 0;
}

static int test_swat3_audio_parity_regressions(void)
{
  struct swat3_vfs *v = build_parity_vfs();
  CHECK(v);
  static const char extra_dat[] =
    "Sounds\n{\n"
    "  shell_bounce1               w_brass   80 0 0 0\n"
    "  sgshell_bounce1             w_shell   80 0 0 0\n"
    "  Structural_FrontDoorClose_1 w_fdclose 100 0 0 0\n"
    "  Click                       w_click   100 0 0 0\n"
    "  Rollover                    w_roll    100 0 0 0\n"
    "}\n";
  CHECK(!mount_zip_mem_entry(v, "extra_sounds", "modsounds.dat",
                             extra_dat, sizeof extra_dat - 1));
  CHECK(!mount_wave(v, "w_brass.wav", 6200, 3u));
  CHECK(!mount_wave(v, "w_shell.wav", 5400, 4u));
  CHECK(!mount_wave(v, "Structural_FrontDoorClose_1.wav", 4800, 5u));
  CHECK(!mount_wave(v, "Click.wav", 7000, 2u));
  CHECK(!mount_wave(v, "Rollover.wav", 5000, 2u));

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && !swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));
  CHECK(sim->nmissions >= 1u && sim->missions != NULL);
  snprintf(sim->missions[0].map_name, sizeof sim->missions[0].map_name, "MissionA");
  sim->loaded = 1;
  sim->sa.cells[0].reverb = 0.f;

  struct swat3_audio *a = swat3_audio_create(v);
  CHECK(a);
  swat3_audio_set_shell_swat4(a, 0);
  int16_t lr[512], drain[2048];
  swat3_audio_shell_music(a, "BriefingDay");
  swat3_audio_mix(a, lr, 256);
  CHECK(peak_abs(lr, 256, 0) > 100);
  swat3_audio_shell_music(a, "none");
  swat3_audio_menu(a, 1);
  swat3_audio_mix(a, lr, 256);
  CHECK(peak_abs(lr, 256, 0) > 100);
  for (int d = 0; d < 4; d++)
    swat3_audio_mix(a, drain, 1024);

  swat3_audio_update(a, sim, 1, 0);

  /* 1. SWAT3_SA_RADIO @SFX: event must actually play PCM instead of being skipped. */
  sim->tick += 30;
  swat3_audio_event(a, SWAT3_SA_RADIO, sim->player.pos, -1, "@SFX:cuff");
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_mix(a, lr, 128);
  CHECK(peak_abs(lr, 128, 0) > 100);
  for (int d = 0; d < 4; d++)
    swat3_audio_mix(a, drain, 1024);

  /* 2. Unknown rifle reload keys fall back cleanly to MagOut_M4 / MagIn_M4. */
  sim->tick += 30;
  swat3_audio_event(a, SWAT3_SA_FOOTSTEP_STEALTH, sim->player.pos, -1, "MagOut_CustomCarbine");
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_mix(a, lr, 128);
  CHECK(peak_abs(lr, 128, 0) > 100);
  for (int d = 0; d < 4; d++)
    swat3_audio_mix(a, drain, 1024);

  sim->tick += 30;
  swat3_audio_event(a, SWAT3_SA_FOOTSTEP_STEALTH, sim->player.pos, -1, "MagIn_CustomCarbine");
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_mix(a, lr, 128);
  CHECK(peak_abs(lr, 128, 0) > 100);
  for (int d = 0; d < 4; d++)
    swat3_audio_mix(a, drain, 1024);

  /* 3. @DOOR:close without door SoundType falls back to Structural_FrontDoorClose_1. */
  sim->tick += 30;
  swat3_audio_event(a, SWAT3_SA_DOOR, sim->player.pos, -1, "@DOOR:close");
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_mix(a, lr, 128);
  CHECK(peak_abs(lr, 128, 0) > 100);
  for (int d = 0; d < 4; d++)
    swat3_audio_mix(a, drain, 1024);

  /* 4. Unsuppressed shot schedules delayed shell_bounce* without mutating sim. */
  sim->tick += 30;
  swat3_audio_event(a, SWAT3_SA_GUNSHOT_UNSUPPRESSED, sim->player.pos, -1, "NoSuchGun");
  swat3_audio_update(a, sim, 1, 0);
  for (int d = 0; d < 8; d++)
    swat3_audio_mix(a, drain, 1024); /* Drain shot decay cleanly. */
  sim->tick += 20; /* Trigger delayed shell bounce (10..14 ticks after shot). */
  uint64_t h0 = sim_digest(sim);
  swat3_audio_update(a, sim, 1, 0);
  swat3_audio_mix(a, lr, 128);
  CHECK(peak_abs(lr, 128, 0) > 100);
  CHECK(sim_digest(sim) == h0);

  swat3_audio_destroy(a);
  CHECK(test_swat4_blue_two_radio(sim) == 0);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_owner_retail_audio_parity(const char *root)
{
  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(v && sim && !swat3_vfs_mount_gamedata(v, root));
  CHECK(!swat3_sim_init(sim, v));

  struct swat3_audio *a = swat3_audio_create(v);
  CHECK(a);

  /* 1. Shell/debrief retail tracks resolve non-zero PCM outside gameplay. */
  static const char *const shell_cues[] = {
    "BriefingDay", "BriefingNight", "MedalMusic", "Closing_Credits"
  };
  int16_t lr[1024];
  for (size_t i = 0; i < sizeof shell_cues / sizeof shell_cues[0]; i++) {
    swat3_audio_shell_music(a, shell_cues[i]);
    swat3_audio_mix(a, lr, 512);
    CHECK(peak_abs(lr, 512, 0) > 0);
  }
  swat3_audio_shell_music(a, "none");

  /* 2. All retail guns with audible sound_mul resolve non-zero shot PCM. */
  CHECK(!swat3_sim_load_mission(sim, "MissionA"));
  swat3_audio_update(a, sim, 1, 0);
  size_t guns_checked = 0;
  for (size_t wi = 0; wi < sim->weapons.count; wi++) {
    const swat3_weapon_id id = (swat3_weapon_id)wi;
    const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, id);
    if (!gun || gun->sound_mul <= 0.f || !gun->shot[0][0])
      continue;
    sim->tick += 60;
    swat3_audio_event(a, gun->suppressed ? SWAT3_SA_GUNSHOT_SUPPRESSED : SWAT3_SA_GUNSHOT_UNSUPPRESSED,
                      sim->player.pos, id, gun->shot[0]);
    swat3_audio_update(a, sim, 1, 0);
    swat3_audio_mix(a, lr, 256);
    if (peak_abs(lr, 256, 0) == 0) {
      fprintf(stderr, "Missing retail shot audio for weapon[%d]=%s (shot=%s)\n",
              id, gun->key, gun->shot[0]);
      return 1;
    }
    guns_checked++;
  }
  CHECK(guns_checked >= 35u);

  /* 3. Retail tactical / environment SFX keys all produce non-zero PCM. */
  static const struct {
    enum swat3_sa_event_kind kind;
    const char *msg;
  } sfx_keys[] = {
    {SWAT3_SA_FOOTSTEP_STEALTH, "Picklock"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "PickLockDone"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "disarmed"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "cuff"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "Closetexit"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "Bodyfall_*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "DropPistol*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "DropRifle*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "fb_throw"},
    {SWAT3_SA_FLASHBANG,        NULL},
    {SWAT3_SA_FLASHBANG,        "csg_explode"},
    {SWAT3_SA_BREACH_C2,        NULL},
    {SWAT3_SA_FOOTSTEP_STEALTH, "bullet_glass*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "bullet_metal*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "ric*"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "NoAmmo_Pistol"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "NoAmmo_Rifle"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "NoAmmo_Shotgun"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "Load_1187"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "Magin_Benelli"},
    {SWAT3_SA_FOOTSTEP_STEALTH, "Rack_1187"},
  };
  for (size_t i = 0; i < sizeof sfx_keys / sizeof sfx_keys[0]; i++) {
    sim->tick += 120;
    swat3_audio_event(a, sfx_keys[i].kind, sim->player.pos, -1, sfx_keys[i].msg);
    swat3_audio_update(a, sim, 1, 0);
    swat3_audio_mix(a, lr, 256);
    if (peak_abs(lr, 256, 0) == 0) {
      fprintf(stderr, "Missing retail SFX key[%zu]=%s\n", i, sfx_keys[i].msg ? sfx_keys[i].msg : "<default>");
      return 1;
    }
  }

  /* 3b. Original SWAT 3 NPC & squad SHOUT cues produce non-zero PCM on MissionA. */
  {
    static const char *const vo_cues[] = {
      "@NPC3:BG1:ENCOUNTER",
      "@NPC3:MH1:SURRENDER",
      "@NPC3:FH1:HOSTAGE",
      "@SHOUT:1"
    };
    CHECK(!swat3_sim_load_mission(sim, "MissionA"));
    for (size_t vi = 0; vi < sizeof vo_cues / sizeof vo_cues[0]; vi++) {
      sim->tick += 120;
      swat3_audio_event(a, SWAT3_SA_SHOUT, sim->player.pos, -1, vo_cues[vi]);
      swat3_audio_update(a, sim, 1, 0);
      swat3_audio_mix(a, lr, 256);
      if (peak_abs(lr, 256, 0) == 0) {
        fprintf(stderr, "Missing retail voice parity cue[%zu]=%s\n", vi, vo_cues[vi]);
        return 1;
      }
    }
  }

  /* 4. All retail missions start stealth music cleanly via scene/maps.dat/legacy tables. */
  CHECK(sim->nmissions == 28u);
  for (size_t m = 0; m < sim->nmissions; m++) {
    CHECK(!swat3_sim_load_mission(sim, sim->missions[m].map_name));
    sim->roe_mode = SWAT3_ROE_STEALTH;
    swat3_audio_update(a, sim, 1, 0);
    swat3_audio_mix(a, lr, 512);
    if (peak_abs(lr, 512, 0) == 0) {
      fprintf(stderr, "Silent retail stealth music on %s\n", sim->missions[m].map_name);
      return 1;
    }
  }

  swat3_audio_destroy(a);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  return 0;
}

int main(int argc, char **argv)
{
  int owner = argc > 1 && !strcmp(argv[1], "--owner");
  if (!owner) {
    CHECK(!test_materials_doors_and_sfx());
    CHECK(!test_music_escalation_and_shell());
    CHECK(!test_dialog_arbitration_and_spatial());
    CHECK(!test_swat3_audio_parity_regressions());
    puts("test_audio_parity OK");
    return 0;
  }
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  if (!root || !*root) {
    puts("test_audio_parity --owner SKIP");
    return 77;
  }
  CHECK(!test_owner_retail_audio_parity(root));
  puts("test_audio_parity --owner OK");
  return 0;
}
