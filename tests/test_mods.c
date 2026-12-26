/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "fmt/fmt.h"
#include "render/raster3d.h"
#include "sa/audio.h"
#include "sim/ballistics.h"
#include "sim/items.h"
#include "sim/sim.h"
#include "sim/text.h"
#include "ui/ui.h"
#include "vfs/mods.h"
#include "vfs/vfs.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { \
  fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, #x); \
  return 1; \
} } while (0)

struct sound_rec {
  int count;
  enum swat3_sa_event_kind last_kind;
  char last_msg[96];
};

static void record_sound(void *ctx, enum swat3_sa_event_kind kind,
                         struct swat3_vec3 pos, int weapon, const char *msg)
{
  (void)pos; (void)weapon;
  struct sound_rec *sr = ctx;
  sr->count++;
  sr->last_kind = kind;
  snprintf(sr->last_msg, sizeof sr->last_msg, "%s", msg ? msg : "");
}

static void put_le16(uint8_t *p, uint16_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}

static void put_le32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

static uint32_t crc32_ieee(const uint8_t *buf, size_t len)
{
  uint32_t c = 0xffffffffu;
  for (size_t i = 0; i < len; i++) {
    c ^= buf[i];
    for (int b = 0; b < 8; b++)
      c = (c & 1u) ? ((c >> 1) ^ 0xedb88320u) : (c >> 1);
  }
  return ~c;
}

struct zip_entry_spec {
  const char *name;
  const uint8_t *data;
  size_t len;
};

static int write_zip_file(const char *path, const struct zip_entry_spec *entries, size_t nentries)
{
  size_t total = 22u;
  for (size_t i = 0; i < nentries; i++) {
    size_t nl = strlen(entries[i].name);
    total += 30u + nl + entries[i].len + 46u + nl;
  }
  uint8_t *buf = calloc(1, total);
  if (!buf) return -1;
  size_t pos = 0;
  size_t *lhoff = calloc(nentries, sizeof *lhoff);
  if (!lhoff) { free(buf); return -1; }

  for (size_t i = 0; i < nentries; i++) {
    size_t nl = strlen(entries[i].name);
    uint32_t crc = crc32_ieee(entries[i].data, entries[i].len);
    lhoff[i] = pos;
    put_le32(buf + pos, 0x04034b50u);
    put_le16(buf + pos + 4, 20u);
    put_le32(buf + pos + 14, crc);
    put_le32(buf + pos + 18, (uint32_t)entries[i].len);
    put_le32(buf + pos + 22, (uint32_t)entries[i].len);
    put_le16(buf + pos + 26, (uint16_t)nl);
    memcpy(buf + pos + 30, entries[i].name, nl);
    if (entries[i].len > 0)
      memcpy(buf + pos + 30 + nl, entries[i].data, entries[i].len);
    pos += 30u + nl + entries[i].len;
  }

  size_t cd_off = pos;
  for (size_t i = 0; i < nentries; i++) {
    size_t nl = strlen(entries[i].name);
    uint32_t crc = crc32_ieee(entries[i].data, entries[i].len);
    put_le32(buf + pos, 0x02014b50u);
    put_le16(buf + pos + 4, 20u);
    put_le16(buf + pos + 6, 20u);
    put_le32(buf + pos + 16, crc);
    put_le32(buf + pos + 20, (uint32_t)entries[i].len);
    put_le32(buf + pos + 24, (uint32_t)entries[i].len);
    put_le16(buf + pos + 28, (uint16_t)nl);
    put_le32(buf + pos + 42, (uint32_t)lhoff[i]);
    memcpy(buf + pos + 46, entries[i].name, nl);
    pos += 46u + nl;
  }
  size_t cd_sz = pos - cd_off;
  put_le32(buf + pos, 0x06054b50u);
  put_le16(buf + pos + 8, (uint16_t)nentries);
  put_le16(buf + pos + 10, (uint16_t)nentries);
  put_le32(buf + pos + 12, (uint32_t)cd_sz);
  put_le32(buf + pos + 16, (uint32_t)cd_off);

  FILE *f = fopen(path, "wb");
  int ok = f && fwrite(buf, 1, total, f) == total;
  if (f && fclose(f) != 0) ok = 0;
  free(lhoff);
  free(buf);
  return ok ? 0 : -1;
}

static size_t build_bmp24(uint8_t *out, size_t cap, int w, int h, uint8_t r, uint8_t g, uint8_t b)
{
  int stride = ((w * 3 + 3) / 4) * 4;
  size_t px_sz = (size_t)stride * (size_t)h;
  size_t total = 54u + px_sz;
  if (total > cap) return 0;
  memset(out, 0, total);
  out[0] = 'B'; out[1] = 'M';
  put_le32(out + 2, (uint32_t)total);
  put_le32(out + 10, 54u);
  put_le32(out + 14, 40u);
  put_le32(out + 18, (uint32_t)w);
  put_le32(out + 22, (uint32_t)h);
  put_le16(out + 26, 1u);
  put_le16(out + 28, 24u);
  put_le32(out + 34, (uint32_t)px_sz);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      uint8_t *p = out + 54u + (size_t)y * (size_t)stride + (size_t)x * 3u;
      p[0] = b; p[1] = g; p[2] = r;
    }
  }
  return total;
}

static size_t build_pcm_wav(uint8_t *out, size_t cap, size_t nsamples, int16_t val)
{
  size_t data_sz = nsamples * 2u;
  size_t total = 44u + data_sz;
  if (total > cap) return 0;
  memset(out, 0, total);
  memcpy(out, "RIFF", 4);
  put_le32(out + 4, (uint32_t)(total - 8u));
  memcpy(out + 8, "WAVEfmt ", 8);
  put_le32(out + 16, 16u);
  put_le16(out + 20, 1u);
  put_le16(out + 22, 1u);
  put_le32(out + 24, 22050u);
  put_le32(out + 28, 44100u);
  put_le16(out + 32, 2u);
  put_le16(out + 34, 16u);
  memcpy(out + 36, "data", 4);
  put_le32(out + 40, (uint32_t)data_sz);
  for (size_t i = 0; i < nsamples; i++)
    put_le16(out + 44u + i * 2u, (uint16_t)val);
  return total;
}

static int write_bin(const char *path, const uint8_t *buf, size_t len)
{
  FILE *f = fopen(path, "wb");
  if (!f) return -1;
  int ok = (fwrite(buf, 1, len, f) == len);
  if (fclose(f) != 0) ok = 0;
  return ok ? 0 : -1;
}

static int test_synthetic_mods(void)
{
  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/srv/storage/tmp";
  char root[320];
  CHECK(snprintf(root, sizeof root, "%s/swat3-mods-XXXXXX", tmp) < (int)sizeof root &&
        mkdtemp(root) != NULL);

  char cfg_dir[360], mods_dir[360], shell_dir[360];
  snprintf(cfg_dir, sizeof cfg_dir, "%s/cfg", root);
  snprintf(mods_dir, sizeof mods_dir, "%s/Mods", root);
  snprintf(shell_dir, sizeof shell_dir, "%s/Modshell", root);
  CHECK(mkdir(cfg_dir, 0755) == 0 && mkdir(mods_dir, 0755) == 0 &&
        mkdir(shell_dir, 0755) == 0);

  const char *old_xdg = getenv("XDG_CONFIG_HOME");
  char *saved_xdg = old_xdg ? strdup(old_xdg) : NULL;
  CHECK(!old_xdg || saved_xdg);
  CHECK(setenv("XDG_CONFIG_HOME", cfg_dir, 1) == 0);

  static const char base_ent[] =
    "Entities\n{\n"
    "  basefb Flashbang (skin=fb, bouncesound=bounce*, fuse=1.0, gravity=1.0)\n"
    "  Flashbang Flashbang (skin=fb, bouncesound=bounce*)\n"
    "}\n";
  static const char base_swt[] =
    "InventoryItems\n{\n"
    "  m4 TakeM4 PutM4 AimLowM4 AimHighM4 UseL UseM UseH GenL GenM GenH ReldM4 FastM4\n"
    "}\n";
  static const char base_str[] =
    "Strings\n{\n"
    "  mod_gun_name Base Gun Name\n"
    "}\n";
  static const char base_guns[] =
    "Guns\n{\n"
    "  m4 28 1 0.1 2 Gunshot_AR15 Gunshot_AR15 star flame (test,4,30) (alt,2,10) dry 3 1 3 (0,0,0) 1 0 1 1 1 1 1 1 1 $mod_gun_name\n"
    "}\n";
  static const char base_ammo[] =
    "AmmoDefs\n{\n"
    "  test 1.0 0 0 0 0 2800 100 $mod_gun_name\n"
    "  alt  1.0 0 0 0 0 2800 100 $mod_gun_name\n"
    "}\n"
    "AmmoVsBody\n{\n"
    "  test (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0)\n"
    "  alt  (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0) (50,0,0)\n"
    "}\n"
    "AmmoVsMaterials\n{\n"
    "  test (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0)\n"
    "  alt  (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0) (0,0,0)\n"
    "}\n";
  uint8_t base_wav[256];
  size_t base_wav_len = build_pcm_wav(base_wav, sizeof base_wav, 64u, 100);
  uint8_t mod_wav[256];
  size_t mod_wav_len = build_pcm_wav(mod_wav, sizeof mod_wav, 64u, 7777);

  struct zip_entry_spec core_entries[] = {
    { "SWATDATA/Data/Global/EntTemplates.dat", (const uint8_t *)base_ent, sizeof base_ent - 1 },
    { "SWATDATA/Data/Classes/swt_data.dat", (const uint8_t *)base_swt, sizeof base_swt - 1 },
    { "SWATDATA/strings.dat", (const uint8_t *)base_str, sizeof base_str - 1 },
    { "SWATDATA/Data/Global/guns.dat", (const uint8_t *)base_guns, sizeof base_guns - 1 },
    { "SWATDATA/Data/Global/ammodefs.dat", (const uint8_t *)base_ammo, sizeof base_ammo - 1 },
    { "Gunshot_MP5.wav", base_wav, base_wav_len }
  };
  char core_zip[384];
  snprintf(core_zip, sizeof core_zip, "%s/core.res", root);
  CHECK(write_zip_file(core_zip, core_entries, sizeof core_entries / sizeof core_entries[0]) == 0);

  uint8_t bmp_bg[64 * 1024];
  size_t bmp_bg_len = build_bmp24(bmp_bg, sizeof bmp_bg, 64, 64, 20, 40, 60);
  uint8_t bmp_btn[8192];
  size_t bmp_btn_len = build_bmp24(bmp_btn, sizeof bmp_btn, 32, 16, 40, 80, 120);
  uint8_t bmp_chk[2048];
  size_t bmp_chk_len = build_bmp24(bmp_chk, sizeof bmp_chk, 11, 11, 200, 180, 40);
  static const char *const bmp_names[] = {
    "Clear_Button_up.bmp", "Disable_Button_up.bmp", "Refresh_Button_up.bmp",
    "Save_Button_up.bmp", "Launch_Button_up.bmp", "Up_Arrow_up.bmp", "Down_Arrow_up.bmp"
  };
  char bp[420];
  snprintf(bp, sizeof bp, "%s/modscreenbackground.bmp", shell_dir);
  CHECK(write_bin(bp, bmp_bg, bmp_bg_len) == 0);
  snprintf(bp, sizeof bp, "%s/checkboxswatch.bmp", shell_dir);
  CHECK(write_bin(bp, bmp_chk, bmp_chk_len) == 0);
  for (size_t i = 0; i < sizeof bmp_names / sizeof bmp_names[0]; i++) {
    snprintf(bp, sizeof bp, "%s/%s", shell_dir, bmp_names[i]);
    CHECK(write_bin(bp, bmp_btn, bmp_btn_len) == 0);
  }

  static const char m1_ent[] =
    "Entities\n{\n"
    "  basefb Flashbang (skin=fb1, bouncesound=b1, fuse=2.0, gravity=0.5)\n"
    "  40cs CSGrenade (skin=40proj, bouncesound=bounce*, flysound=gunshot_cs, fuse=1.0, gravity=0.5)\n"
    "}\n";
  static const char m1_swt[] =
    "InventoryItems\n{\n"
    "  m4 TakeM4Mod PutM4 AimLowM4 AimHighM4 UseL UseM UseH GenL GenM GenH ReldM4\n"
    "  rifl_M79 TakeM79 PutM79 AimM79L AimM79H UseL UseM UseH GenL GenM GenH ReldM79 FastM79\n"
    "}\n";
  static const char m1_str[] =
    "Strings\n{\n"
    "  mod_gun_name Mod1 Title\n"
    "  m79_name Syn M79 Launcher\n"
    "}\n";
  static const char m1_guns[] =
    "Guns\n{\n"
    "  rifl_M79 28 1 0.5 4 Gunshot_GL0 Gunshot_GL0 star flame (_throw_40cs,6,1) (_throw_basefb,6,1) dry 1 1 3 (0,0,0) 1 0 1 1 1 1 1 1 1 $m79_name\n"
    "}\n";
  struct zip_entry_spec mod1_entries[] = {
    { "ModData/modEntTemplates.dat", (const uint8_t *)m1_ent, sizeof m1_ent - 1 },
    { "ModData/modswt_data.dat", (const uint8_t *)m1_swt, sizeof m1_swt - 1 },
    { "ModData/modstrings.dat", (const uint8_t *)m1_str, sizeof m1_str - 1 },
    { "ModData/modguns.dat", (const uint8_t *)m1_guns, sizeof m1_guns - 1 },
    { "Gunshot_MP5.wav", mod_wav, mod_wav_len }
  };
  char mod1_zip[384], mod2_zip[384], mod3_zip[384];
  snprintf(mod1_zip, sizeof mod1_zip, "%s/AlphaMod.zip", mods_dir);
  CHECK(write_zip_file(mod1_zip, mod1_entries, sizeof mod1_entries / sizeof mod1_entries[0]) == 0);

  static const char m2_str[] =
    "Strings\n{\n"
    "  mod_gun_name Mod2 Wins\n"
    "}\n";
  static const char m2_ent[] =
    "Entities\n{\n"
    "  40cs CSGrenade (skin=40proj2, bouncesound=bounce*, flysound=gunshot_cs2, fuse=0.5, gravity=0.25)\n"
    "}\n";
  struct zip_entry_spec mod2_entries[] = {
    { "modstrings.dat", (const uint8_t *)m2_str, sizeof m2_str - 1 },
    { "modEntTemplates.dat", (const uint8_t *)m2_ent, sizeof m2_ent - 1 }
  };
  snprintf(mod2_zip, sizeof mod2_zip, "%s/BetaMod.zip", mods_dir);
  CHECK(write_zip_file(mod2_zip, mod2_entries, sizeof mod2_entries / sizeof mod2_entries[0]) == 0);

  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_zip(vfs, core_zip) == 0 && swat3_vfs_mount_dir(vfs, root) == 0);

  struct swat3_mods mods = {0};
  CHECK(swat3_mods_open(&mods, vfs) == 0 && mods.files.count == 2u);

  snprintf(mod3_zip, sizeof mod3_zip, "%s/GammaMod.zip", mods_dir);
  CHECK(write_zip_file(mod3_zip, mod2_entries, 1u) == 0);
  CHECK(swat3_mods_refresh(&mods, vfs) == 0 && mods.files.count == 3u);

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, vfs) == 0);

  struct swat3_tex_cache tc = {0};
  swat3_tex_cache_init(&tc, vfs);
  struct swat3_canvas canvas = {0};
  CHECK(swat3_canvas_init(&canvas, 800u, 600u) == 0);
  struct swat3_settings st;
  swat3_settings_defaults(&st);
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.mods = &mods;
  swat3_ui_open_mods(&ui, SWAT3_UI_MAIN_MENU);
  swat3_ui_render(&ui, sim, &st, &canvas, &tc);
  CHECK(ui.screen == SWAT3_UI_MODS && ui.nbtns >= 9);

  CHECK(swat3_ui_pointer_tap(&ui, sim, &st,
        (ui.btns[0].x + 4) / 800.0f, (ui.btns[0].y + 4) / 600.0f) == 1);
  CHECK(swat3_ui_pointer_tap(&ui, sim, &st,
        (ui.btns[1].x + 4) / 800.0f, (ui.btns[1].y + 4) / 600.0f) == 1);
  CHECK(ui.mod_draft.count == 2u);

  swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_C);
  CHECK(ui.mod_draft.count == 0u);
  CHECK(swat3_mods_toggle(&ui.mod_draft, 0) == 0 && swat3_mods_toggle(&ui.mod_draft, 1) == 0);
  /* Selected row is 1 (BetaMod); pressing D disables row 1 leaving row 0 (AlphaMod) at rank 1 */
  swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_D);
  CHECK(ui.mod_draft.count == 1u && swat3_mods_rank(&ui.mod_draft, 0) == 1u);

  CHECK(swat3_mods_toggle(&ui.mod_draft, 1) == 0);
  CHECK(swat3_mods_rank(&ui.mod_draft, 0) == 1u && swat3_mods_rank(&ui.mod_draft, 1) == 2u);

  int launch_idx = -1;
  for (int i = 0; i < ui.nbtns; i++) {
    if (strcmp(ui.btns[i].label, "Launch") == 0) { launch_idx = i; break; }
  }
  CHECK(launch_idx >= 0);
  CHECK(swat3_ui_pointer_tap(&ui, sim, &st,
        (ui.btns[launch_idx].x + 4) / 800.0f, (ui.btns[launch_idx].y + 4) / 600.0f) == 1);
  CHECK(swat3_ui_consume_mod_apply(&ui) == 1);
  CHECK(mods.saved.count == 2u);
  swat3_ui_finish_mod_apply(&ui, NULL);
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU);

  swat3_sim_shutdown(sim);
  swat3_tex_cache_free(&tc);
  swat3_vfs_destroy(vfs);

  static const char crlf_profile[] = "SWAT3_MODS_V1\r\nmods/alphamod.zip\r\nmods/betamod.zip\r\n";
  CHECK(write_bin(mods.profile, (const uint8_t *)crlf_profile, sizeof crlf_profile - 1) == 0);
  swat3_mods_free(&mods);

  vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_zip(vfs, core_zip) == 0 && swat3_vfs_mount_dir(vfs, root) == 0);
  CHECK(swat3_mods_open(&mods, vfs) == 0 && mods.saved.count == 2u);
  swat3_mods_mount(&mods, vfs, root);
  CHECK(mods.active.count == 2u);
  CHECK(swat3_sim_init(sim, vfs) == 0);

  uint8_t *abuf = NULL;
  size_t alen = 0;
  CHECK(swat3_vfs_slurp_audio_limit(vfs, "synthetic", "Gunshot_MP5.wav", 65536u, &abuf, &alen) == 0);
  CHECK(alen == mod_wav_len && memcmp(abuf, mod_wav, mod_wav_len) == 0);
  free(abuf);

  CHECK(strcmp(swat3_text_find(sim->text, "mod_gun_name"), "Mod2 Wins") == 0);
  CHECK(strcmp(swat3_text_find(sim->text, "m79_name"), "Syn M79 Launcher") == 0);

  const struct swat3_inv_anim *ia_m4 = swat3_sim_find_inv_anim(sim, "m4");
  const struct swat3_inv_anim *ia_m79 = swat3_sim_find_inv_anim(sim, "rifl_M79");
  CHECK(ia_m4 && strcmp(ia_m4->take_out, "TakeM4Mod") == 0 &&
        strcmp(ia_m4->speed_reload, "ReldM4") == 0);
  CHECK(ia_m79 && strcmp(ia_m79->take_out, "TakeM79") == 0 &&
        strcmp(ia_m79->speed_reload, "FastM79") == 0);

  const struct swat3_ent_template *t40 = swat3_ent_templates_find(&sim->ent_templates, "40cs");
  CHECK(t40 && strcmp(t40->cls, "CSGrenade") == 0 &&
        fabsf(t40->fuse - 0.5f) < 0.01f && fabsf(t40->gravity - 0.25f) < 0.01f &&
        strcmp(t40->flysound, "gunshot_cs2") == 0);

  swat3_weapon_id m79_id = swat3_weapon_find(&sim->weapons, "rifl_M79");
  const struct swat3_weapon *m79 = swat3_weapon_get(&sim->weapons, m79_id);
  CHECK(m79 != NULL);
  struct sound_rec sr = {0};
  sim->sound_sink = record_sound;
  sim->sound_ctx = &sr;
  swat3_ballistics_fire(sim, -1, (struct swat3_vec3){0.f, 56.f, 0.f}, 0.f, 0.f, m79, 0, NULL);
  CHECK(sr.count >= 1 && strcmp(sr.last_msg, "gunshot_cs2") == 0);
  CHECK(sim->nthrown >= 1u && sim->thrown[0].active &&
        sim->thrown[0].kind == SWAT3_UTIL_CSGAS &&
        sim->thrown[0].fuse_ticks == 15u && sim->thrown[0].pad0 == 25u);
  for (int t = 0; t < 20; t++)
    swat3_items_step_world(sim);
  CHECK(!sim->thrown[0].active && sim->gas_clouds[0].active);

  swat3_sim_shutdown(sim);
  free(sim);
  swat3_canvas_free(&canvas);
  swat3_vfs_destroy(vfs);
  swat3_mods_free(&mods);

  unlink(mod1_zip); unlink(mod2_zip); unlink(mod3_zip); unlink(core_zip);
  snprintf(bp, sizeof bp, "%s/modscreenbackground.bmp", shell_dir); unlink(bp);
  snprintf(bp, sizeof bp, "%s/checkboxswatch.bmp", shell_dir); unlink(bp);
  for (size_t i = 0; i < sizeof bmp_names / sizeof bmp_names[0]; i++) {
    snprintf(bp, sizeof bp, "%s/%s", shell_dir, bmp_names[i]);
    unlink(bp);
  }
  char p2[420];
  snprintf(p2, sizeof p2, "%s/swat3port/mods.list", cfg_dir); unlink(p2);
  snprintf(p2, sizeof p2, "%s/swat3port", cfg_dir); rmdir(p2);
  rmdir(cfg_dir); rmdir(mods_dir); rmdir(shell_dir); rmdir(root);
  if (saved_xdg) { setenv("XDG_CONFIG_HOME", saved_xdg, 1); free(saved_xdg); }
  else unsetenv("XDG_CONFIG_HOME");
  return 0;
}

static int find_mod_idx(const struct swat3_mods *mods, const char *needle)
{
  for (size_t i = 0; i < mods->files.count; i++) {
    if (strstr(mods->files.paths[i], needle))
      return (int)i;
  }
  return -1;
}

static int test_owner_mods(void)
{
  const char *s3 = getenv("SWAT3_TEST_GAMEDATA");
  if (!s3 || !*s3) return 77;
  char test_probe[400];
  snprintf(test_probe, sizeof test_probe, "%s/Swatdata.res", s3);
  struct stat st;
  if (stat(test_probe, &st) != 0) return 77;

  struct swat3_vfs *base_vfs = swat3_vfs_create();
  CHECK(base_vfs && swat3_vfs_mount_gamedata(base_vfs, s3) == 0);
  struct swat3_mods mods = {0};
  CHECK(swat3_mods_open(&mods, base_vfs) == 0);

  int idx_cg = find_mod_idx(&mods, "classic gunshots.zip");
  int idx_cp = find_mod_idx(&mods, "commander pack.zip");
  int idx_m79 = find_mod_idx(&mods, "m79.zip");
  int idx_t1 = find_mod_idx(&mods, "tier_one_pack.zip");
  CHECK(idx_cg >= 0 && idx_cp >= 0 && idx_m79 >= 0 && idx_t1 >= 0);

  /* Baseline Gunshot_MP5.cmp from unmodded Sound.res */
  uint8_t *base_mp5 = NULL;
  size_t base_mp5_len = 0;
  CHECK(swat3_vfs_slurp_audio_limit(base_vfs, "missiona", "Gunshot_MP5.cmp",
                                    1048576u, &base_mp5, &base_mp5_len) == 0);
  struct swat3_sim *base_sim = calloc(1, sizeof *base_sim);
  CHECK(base_sim && swat3_sim_init(base_sim, base_vfs) == 0);
  size_t base_weapons = base_sim->weapons.count;
  size_t base_camos = base_sim->roster.ncamos;
  size_t base_tpls = base_sim->ent_templates.count;
  size_t base_anims = base_sim->ninv_anims;
  CHECK(base_tpls >= 30u && base_anims >= 20u);

  /* Mount all 4 shipped mods in canonical order: Classic Gunshots, Commander Pack, M79, Tier One */
  struct swat3_vfs *mvfs = swat3_vfs_create();
  CHECK(mvfs && swat3_vfs_mount_gamedata(mvfs, s3) == 0);
  CHECK(swat3_vfs_mount_mod_archive(mvfs, s3, mods.files.paths[idx_cg]) == 0);
  CHECK(swat3_vfs_mount_mod_archive(mvfs, s3, mods.files.paths[idx_cp]) == 0);
  CHECK(swat3_vfs_mount_mod_archive(mvfs, s3, mods.files.paths[idx_m79]) == 0);
  CHECK(swat3_vfs_mount_mod_archive(mvfs, s3, mods.files.paths[idx_t1]) == 0);

  /* 1. Classic Gunshots override */
  uint8_t *mod_mp5 = NULL;
  size_t mod_mp5_len = 0;
  CHECK(swat3_vfs_slurp_audio_limit(mvfs, "missiona", "Gunshot_MP5.cmp",
                                    1048576u, &mod_mp5, &mod_mp5_len) == 0);
  CHECK(mod_mp5_len == 8448u &&
        (mod_mp5_len != base_mp5_len || memcmp(mod_mp5, base_mp5, mod_mp5_len) != 0));
  struct swat3_pcm pcm = {0};
  CHECK(swat3_fmt_load_cmp(mod_mp5, mod_mp5_len, &pcm) == 0 && pcm.nsamples > 0);
  swat3_fmt_free_pcm(&pcm);
  free(base_mp5);
  free(mod_mp5);

  struct swat3_sim *msim = calloc(1, sizeof *msim);
  CHECK(msim && swat3_sim_init(msim, mvfs) == 0);
  CHECK(msim->weapons.count > base_weapons + 25u);
  CHECK(msim->roster.ncamos > base_camos);
  CHECK(msim->ent_templates.count >= base_tpls + 4u);
  CHECK(msim->ninv_anims > base_anims + 20u);

  /* 2. Commander Pack */
  CHECK(swat3_weapon_find(&msim->weapons, "g36_c") >= 0);
  CHECK(swat3_weapon_find(&msim->weapons, "smg2") >= 0);
  CHECK(swat3_weapon_find(&msim->weapons, "p7") >= 0);
  CHECK(swat3_sim_find_inv_anim(msim, "g36_c") != NULL);

  /* 3. M79 + EntTemplates timed launcher */
  swat3_weapon_id m79_id = swat3_weapon_find(&msim->weapons, "rifl_M79");
  CHECK(m79_id >= 0);
  const struct swat3_ent_template *tpl_40fb = swat3_ent_templates_find(&msim->ent_templates, "40flash");
  const struct swat3_ent_template *tpl_40cs = swat3_ent_templates_find(&msim->ent_templates, "40cs");
  CHECK(tpl_40fb && fabsf(tpl_40fb->fuse - 2.5f) < 0.01f && fabsf(tpl_40fb->gravity - 0.5f) < 0.01f);
  CHECK(tpl_40cs && fabsf(tpl_40cs->fuse - 1.0f) < 0.01f && fabsf(tpl_40cs->gravity - 0.5f) < 0.01f);
  CHECK(swat3_sim_find_inv_anim(msim, "rifl_M79") != NULL);
  CHECK(swat3_sim_load_mission(msim, msim->missions[0].map_name) == 0);
  const struct swat3_weapon *m79 = swat3_weapon_get(&msim->weapons, m79_id);
  CHECK(m79 != NULL);
  swat3_ballistics_fire(msim, -1,
                        (struct swat3_vec3){msim->player.pos.x, msim->player.pos.y + 56.f, msim->player.pos.z},
                        msim->player.yaw_rad, 0.f, m79, 0, NULL);
  CHECK(msim->nthrown >= 1u && msim->thrown[0].active &&
        msim->thrown[0].fuse_ticks == 75u && msim->thrown[0].pad0 == 50u);

  /* 4. Tier One Pack */
  CHECK(swat3_weapon_find(&msim->weapons, "rifl_50bmg") >= 0);
  CHECK(swat3_weapon_find(&msim->weapons, "rifl_SAW") >= 0);
  const struct swat3_ent_template *tpl_cs = swat3_ent_templates_find(&msim->ent_templates, "cs");
  CHECK(tpl_cs && strcmp(tpl_cs->flysound, "gunshot_cs") == 0);
  CHECK(swat3_sim_find_inv_anim(msim, "rifl_50bmg") != NULL);

  /* 5. Real Modshell bitmap UI render */
  struct swat3_tex_cache tc = {0};
  swat3_tex_cache_init(&tc, mvfs);
  struct swat3_canvas canvas = {0};
  CHECK(swat3_canvas_init(&canvas, 800u, 600u) == 0);
  struct swat3_settings cfg;
  swat3_settings_defaults(&cfg);
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.mods = &mods;
  swat3_ui_open_mods(&ui, SWAT3_UI_MAIN_MENU);
  swat3_ui_render(&ui, msim, &cfg, &canvas, &tc);
  CHECK(ui.nbtns >= 10);

  swat3_canvas_free(&canvas);
  swat3_tex_cache_free(&tc);
  swat3_sim_shutdown(base_sim);
  swat3_sim_shutdown(msim);
  free(base_sim);
  free(msim);
  swat3_vfs_destroy(base_vfs);
  swat3_vfs_destroy(mvfs);
  swat3_mods_free(&mods);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "--owner") == 0)
    return test_owner_mods();
  return test_synthetic_mods();
}
