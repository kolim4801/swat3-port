/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PAR-D17/D18: Swat.cfg, Options.con, Console.con->Pcontrol.con (81 bindings),
 * Keymap_*.con category filtering, channel volumes, invert_mouse, and D-003/D-004 invariants. */
#define _POSIX_C_SOURCE 200809L
#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/settings.h"
#include "input/input.h"
#include "render/raster3d.h"
#include "sa/audio.h"
#include "sa/music.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

#define CHECK(cond) do { if (!(cond)) { \
  fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
  return 1; } } while (0)

static void write_u16le(uint8_t *p, uint16_t v)
{
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void write_u32le(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
  p[2] = (uint8_t)((v >> 16) & 0xffu);
  p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void make_pcm16_wav(uint8_t *buf, size_t nframes, int16_t sample)
{
  uint32_t data_bytes = (uint32_t)(nframes * 2u);
  memcpy(buf, "RIFF", 4);
  write_u32le(buf + 4, 36u + data_bytes);
  memcpy(buf + 8, "WAVEfmt ", 8);
  write_u32le(buf + 16, 16u);
  write_u16le(buf + 20, 1u);
  write_u16le(buf + 22, 1u);
  write_u32le(buf + 24, SWAT3_AUDIO_RATE);
  write_u32le(buf + 28, SWAT3_AUDIO_RATE * 2u);
  write_u16le(buf + 32, 2u);
  write_u16le(buf + 34, 16u);
  memcpy(buf + 36, "data", 4);
  write_u32le(buf + 40, data_bytes);
  for (size_t i = 0; i < nframes; i++)
    write_u16le(buf + 44u + i * 2u, (uint16_t)sample);
}

static long peak_abs_pcm(const int16_t *lr, size_t frames)
{
  long peak = 0;
  for (size_t i = 0; i < frames * 2u; i++) {
    long v = lr[i] < 0 ? -(long)lr[i] : (long)lr[i];
    if (v > peak) peak = v;
  }
  return peak;
}

static int test_settings_and_swat_cfg(void)
{
  char dir[] = "./d18-prefs.XXXXXX";
  CHECK(mkdtemp(dir) != NULL);
  CHECK(setenv("XDG_CONFIG_HOME", dir, 1) == 0);
  char path[SWAT3_SETTINGS_PATH_SIZE], parent[SWAT3_SETTINGS_PATH_SIZE];
  CHECK(swat3_settings_preferences_path(path) == 0);
  snprintf(parent, sizeof parent, "%s/swat3port", dir);

  struct swat3_settings s, reloaded;
  swat3_settings_defaults(&s);
  CHECK(s.detail_level == 2 && s.lightmaps == 1 && s.brightness == 0);
  CHECK(s.sound_volume == 100 && s.music_volume == 100 && s.dialog_volume == 100);
  CHECK(s.blood == 1 && s.shoot_good_guys == 1 && s.difficulty == 1);
  CHECK(s.officer_ai == 1 && s.suspect_ai == 1 && s.invert_mouse == 0);

  const char cfg_txt[] =
    "res=1024 768\r\n"
    "blood=0\r\n"
    "lightmaps=0\r\n"
    "sound=45\r\n"
    "music=60\r\n"
    "dialog=75\r\n"
    "shootgoodguys=0\r\n"
    "difficulty=2\r\n"
    "invertmouse=1\r\n"
    "brightness=-15\r\n";
  CHECK(swat3_settings_load_swat_cfg_buf(&s, cfg_txt, sizeof cfg_txt - 1) == 0);
  CHECK(s.window_w == 1024 && s.window_h == 768);
  const char bad_height[] = "res=1280 nope\r\n";
  CHECK(swat3_settings_load_swat_cfg_buf(&s, bad_height, sizeof bad_height - 1) == 0);
  CHECK(s.window_w == 1024 && s.window_h == 768);
  const char bad_width[] = "res=nope 720\r\n";
  CHECK(swat3_settings_load_swat_cfg_buf(&s, bad_width, sizeof bad_width - 1) == 0);
  CHECK(s.window_w == 1024 && s.window_h == 768);
  CHECK(s.blood == 0 && s.lightmaps == 0 && s.shoot_good_guys == 0);
  CHECK(s.sound_volume == 45 && s.music_volume == 60 && s.dialog_volume == 75);
  CHECK(s.difficulty == 2 && s.invert_mouse == 1 && s.brightness == -15);
  s.detail_level = 1;
  s.officer_ai = 2;
  s.suspect_ai = 0;

  CHECK(swat3_settings_save_preferences(&s, path) == 0);
  swat3_settings_defaults(&reloaded);
  CHECK(swat3_settings_load_preferences(&reloaded, path) == 0);
  /* preferences keep window_w/h excluded */
  CHECK(reloaded.window_w == 800 && reloaded.window_h == 600);
  CHECK(reloaded.detail_level == 1 && reloaded.lightmaps == 0 && reloaded.brightness == -15);
  CHECK(reloaded.sound_volume == 45 && reloaded.music_volume == 60 && reloaded.dialog_volume == 75);
  CHECK(reloaded.blood == 0 && reloaded.shoot_good_guys == 0 && reloaded.difficulty == 2);
  CHECK(reloaded.officer_ai == 2 && reloaded.suspect_ai == 0 && reloaded.invert_mouse == 1);

  unlink(path);
  rmdir(parent);
  rmdir(dir);
  return 0;
}

static int test_invert_mouse_and_invariants(void)
{
  struct swat3_settings s;
  swat3_settings_defaults(&s);
  s.invert_mouse = 0;
  swat3_input_init(&s);

  SDL_Event ev;
  memset(&ev, 0, sizeof ev);
  ev.type = SDL_MOUSEMOTION;
  ev.motion.xrel = 12;
  ev.motion.yrel = -10;
  swat3_input_sdl_event(NULL, &ev);
  struct swat3_input_state normal;
  CHECK(swat3_input_tick(&normal) == 0);
  CHECK(fabsf(normal.look_dx - 12.0f) < 1e-5f && fabsf(normal.look_dy - (-10.0f)) < 1e-5f);

  s.invert_mouse = 1;
  swat3_input_set_settings(&s);
  swat3_input_sdl_event(NULL, &ev);
  struct swat3_input_state inv;
  CHECK(swat3_input_tick(&inv) == 0);
  CHECK(fabsf(inv.look_dx - 12.0f) < 1e-5f && fabsf(inv.look_dy - 10.0f) < 1e-5f);

  /* D-003: controller stick look is unaffected by invert_mouse and assist stays mapping-only */
  SDL_Event ax;
  memset(&ax, 0, sizeof ax);
  ax.type = SDL_CONTROLLERAXISMOTION;
  ax.caxis.which = SWAT3_INPUT_SYNTHETIC_CONTROLLER;
  ax.caxis.axis = SDL_CONTROLLER_AXIS_RIGHTY;
  ax.caxis.value = -20000;
  swat3_input_sdl_event(NULL, &ax);
  struct swat3_input_state pad_inv;
  CHECK(swat3_input_tick(&pad_inv) == 0);
  CHECK(pad_inv.look_dy < 0.0f);
  swat3_input_shutdown();

  /* D-004: touch pointer tap never triggers in IN_GAME */
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  CHECK(swat3_ui_pointer_tap(&ui, NULL, &s, 0.5f, 0.5f) == 0);
  return 0;
}

static int test_audio_channel_volumes(void)
{
  char dir[] = "./d18-audio.XXXXXX";
  CHECK(mkdtemp(dir) != NULL);

  uint8_t sfx_wav[44u + 128u * 2u], mus_wav[44u + 2048u * 2u];
  make_pcm16_wav(sfx_wav, 128u, 16000);
  make_pcm16_wav(mus_wav, 2048u, 16000);
  char wav_path[128], dlg_path[128], p1[128], p2[128];
  char cp_path[128], mus_path[128], dlg_file[128];
  snprintf(wav_path, sizeof wav_path, "%.32s/Click.wav", dir);
  FILE *f = fopen(wav_path, "wb");
  CHECK(f && fwrite(sfx_wav, 1, sizeof sfx_wav, f) == sizeof sfx_wav && fclose(f) == 0);

  snprintf(dlg_path, sizeof dlg_path, "%.32s/SWATDATA", dir);
  snprintf(p1, sizeof p1, "%.48s/Data", dlg_path);
  snprintf(p2, sizeof p2, "%.64s/Global", p1);
  CHECK(mkdir(dlg_path, 0700) == 0 && mkdir(p1, 0700) == 0 && mkdir(p2, 0700) == 0);

  snprintf(cp_path, sizeof cp_path, "%.32s/CLICK001001.wav", dir);
  snprintf(mus_path, sizeof mus_path, "%.32s/Track.wav", dir);
  snprintf(dlg_file, sizeof dlg_file, "%.80s/dialog.dat", p2);
  f = fopen(cp_path, "wb"); CHECK(f && fwrite(sfx_wav, 1, sizeof sfx_wav, f) == sizeof sfx_wav && fclose(f) == 0);
  f = fopen(mus_path, "wb"); CHECK(f && fwrite(mus_wav, 1, sizeof mus_wav, f) == sizeof mus_wav && fclose(f) == 0);
  f = fopen(dlg_file, "wb");
  CHECK(f != NULL);
  fputs("LEAD ALL\n  TEST\n   CLICK001.001 \"Radio line.\"\n", f);
  fclose(f);

  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_dir(vfs, dir) == 0);
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, vfs) == 0);
  struct swat3_audio *a = swat3_audio_create(vfs);
  CHECK(a != NULL);

  int16_t lr[512];
  swat3_audio_set_volumes(a, 100, 100, 100);
  swat3_audio_menu(a, 1);
  swat3_audio_mix(a, lr, 256);
  long peak_sfx_100 = peak_abs_pcm(lr, 256);
  CHECK(peak_sfx_100 > 1000);

  swat3_audio_set_volumes(a, 50, 100, 100);
  swat3_audio_menu(a, 1);
  swat3_audio_mix(a, lr, 256);
  long peak_sfx_50 = peak_abs_pcm(lr, 256);
  CHECK(peak_sfx_50 > 0 && peak_sfx_50 < peak_sfx_100);

  /* Radio/dialog volume */
  sim.tick++;
  swat3_audio_update(a, &sim, 1, 0);
  swat3_audio_set_volumes(a, 100, 100, 0);
  CHECK(swat3_audio_dialog(a, "LEAD", "TEST", "ALL") > 0);
  sim.tick++;
  swat3_audio_update(a, &sim, 1, 0);
  swat3_audio_mix(a, lr, 256);
  CHECK(peak_abs_pcm(lr, 256) == 0);
  swat3_audio_set_volumes(a, 100, 100, 100);
  CHECK(swat3_audio_dialog(a, "LEAD", "TEST", "ALL") > 0);
  sim.tick++;
  swat3_audio_update(a, &sim, 1, 0);
  swat3_audio_mix(a, lr, 256);
  CHECK(peak_abs_pcm(lr, 256) > 1000);

  /* Music volume scaling via loading stream */
  swat3_audio_set_volumes(a, 100, 50, 100);
  CHECK(swat3_audio_begin_loading(a, "Music", "Track") == 1);
  swat3_audio_mix(a, lr, 256);
  long peak_mus_50 = peak_abs_pcm(lr, 256);
  swat3_audio_set_volumes(a, 100, 0, 100);
  swat3_audio_mix(a, lr, 256);
  CHECK(peak_abs_pcm(lr, 256) == 0 && peak_mus_50 > 1000);
  swat3_audio_end_loading(a);

  swat3_audio_destroy(a);
  swat3_sim_shutdown(&sim);
  swat3_vfs_destroy(vfs);

  remove(dlg_file); remove(mus_path); remove(cp_path); remove(wav_path);
  rmdir(p2); rmdir(p1); rmdir(dlg_path); rmdir(dir);
  return 0;
}

static int test_ui_options_tab1_and_keymap_cats(void)
{
  struct swat3_ui ui;
  struct swat3_settings s;
  struct swat3_canvas c;
  swat3_settings_defaults(&s);
  swat3_ui_init(&ui);
  CHECK(swat3_canvas_init(&c, 800, 600) == 0);

  /* Open options from Main Menu (4th item) */
  for (int i = 0; i < 3; i++)
    swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_DOWN);
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_OPTIONS && ui.options_tab == 0);

  /* TAB -> Audio & Gameplay tab */
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_TAB);
  CHECK(ui.options_tab == 1);
  swat3_ui_render(&ui, NULL, &s, &c, NULL);
  CHECK(ui.nbtns == 14 && strstr(ui.btns[0].label, "Sound volume"));
  CHECK(strstr(ui.btns[4].label, "Invert mouse"));

  /* Adjust sound volume down (-5) and invert_mouse on (row 4) */
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_LEFT);
  CHECK(ui.options_draft.sound_volume == 95);
  for (int i = 0; i < 4; i++)
    swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_DOWN);
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_RIGHT);
  CHECK(ui.options_draft.invert_mouse == 1);

  /* Switch back to tab 0 -> Keyboard bindings -> TAB category cycle */
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_TAB);
  CHECK(ui.options_tab == 0);
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_UP);
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_UP);
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_KEY_BINDINGS && ui.keymap_cat == 0);
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_TAB);
  CHECK(ui.keymap_cat == 1);
  swat3_ui_render(&ui, NULL, &s, &c, NULL);
  CHECK(ui.nbtns > 4 && strstr(ui.btns[0].label, "Move forward"));
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_TAB);
  CHECK(ui.keymap_cat == 2);
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_TAB);
  CHECK(ui.keymap_cat == 3);
  swat3_ui_key_nav(&ui, NULL, &s, SDL_SCANCODE_TAB);
  CHECK(ui.keymap_cat == 0);

  /* Synthetic Console.con + Pcontrol.con */
  char target[64] = "";
  const char con[] = "# boot\r\nrun pcontrol.con\r\n";
  CHECK(swat3_input_parse_console_con(con, sizeof con - 1, target) == 0);
  CHECK(strcmp(target, "pcontrol.con") == 0);
  const char pcon[] =
    "# This group is not modifiable\n"
    "mapkey +1 \"btn +uicommand0\"\n"
    "mapkey -PRTSCN \"screenshot\"\n"
    "# These can be set by player in keyboard mapping\n"
    "mapkey +UP \"btn +up\";\n"
    "mapkey +RMOUSE \"btn +movefast\";\n";
  struct swat3_pcontrol_table pc;
  CHECK(swat3_input_parse_pcontrol_con(pcon, sizeof pcon - 1, &pc) == 0);
  CHECK(pc.count == 4 && pc.entries[0].modifiable == 0 && pc.entries[1].is_release == 1);
  CHECK(pc.entries[1].sdl_scancode == SDL_SCANCODE_PRINTSCREEN);
  CHECK(pc.entries[2].modifiable == 1 && pc.entries[2].sdl_scancode == SDL_SCANCODE_UP);
  CHECK(pc.entries[3].sdl_mouse_btn == SDL_BUTTON_RIGHT);
  swat3_input_apply_pcontrol_defaults(&s, &pc);
  CHECK(s.key_override[SWAT3_KEY_MOVE_FORWARD] == SDL_SCANCODE_UP);

  swat3_canvas_free(&c);
  return 0;
}

static int run_owner(void)
{
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  if (!root || !*root) {
    printf("SKIP options_keymap_owner: SWAT3_TEST_GAMEDATA not set\n");
    return 77;
  }
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, root) == 0);

  /* 1. Retail Swat.cfg */
  char cfg_path[1024];
  snprintf(cfg_path, sizeof cfg_path, "%s/Swat.cfg", root);
  struct swat3_settings s;
  swat3_settings_defaults(&s);
  CHECK(swat3_settings_load_swat_cfg(&s, cfg_path) == 0);
  CHECK(s.window_w == 640 && s.window_h == 480);

  /* 2. Console.con -> Pcontrol.con (81 bindings) */
  uint8_t *buf = NULL;
  size_t len = 0;
  char run_script[64] = "";
  CHECK(swat3_vfs_slurp(vfs, "SWATDATA/ConFiles/Console.con", &buf, &len) == 0);
  CHECK(swat3_input_parse_console_con((const char *)buf, len, run_script) == 0);
  free(buf);
  CHECK(SDL_strcasecmp(run_script, "pcontrol.con") == 0);

  CHECK(swat3_vfs_slurp(vfs, "SWATDATA/ConFiles/Pcontrol.con", &buf, &len) == 0);
  struct swat3_pcontrol_table pc;
  CHECK(swat3_input_parse_pcontrol_con((const char *)buf, len, &pc) == 0);
  free(buf);
  CHECK(pc.count == 81u);
  size_t fixed_cnt = 0, player_cnt = 0;
  int saw_lmouse = 0, saw_prt = 0, saw_next = 0;
  for (size_t i = 0; i < pc.count; i++) {
    if (pc.entries[i].modifiable) player_cnt++; else fixed_cnt++;
    if (pc.entries[i].sdl_mouse_btn == SDL_BUTTON_LEFT) saw_lmouse = 1;
    if (pc.entries[i].sdl_scancode == SDL_SCANCODE_PRINTSCREEN && pc.entries[i].is_release) saw_prt = 1;
    if (pc.entries[i].sdl_scancode == SDL_SCANCODE_PAGEDOWN) saw_next = 1;
    CHECK(pc.entries[i].sdl_scancode != SDL_SCANCODE_UNKNOWN || pc.entries[i].sdl_mouse_btn != 0);
  }
  CHECK(fixed_cnt == 12u && player_cnt == 69u && saw_lmouse && saw_prt && saw_next);

  /* 3. Options.con (46 controls) & Keymap_{move,weapons,misc}.con (34, 44, 46) */
  CHECK(swat3_vfs_slurp(vfs, "SWATDATA/ConFiles/Options.con", &buf, &len) == 0);
  CHECK(swat3_input_count_con_controls((const char *)buf, len) == 46u);
  free(buf);

  static const struct { const char *path; size_t expected_ctrls; size_t min_rows; } km[3] = {
    {"SWATDATA/ConFiles/Keymap_move.con", 34u, 14u},
    {"SWATDATA/ConFiles/Keymap_weapons.con", 44u, 19u},
    {"SWATDATA/ConFiles/Keymap_misc.con", 46u, 18u}
  };
  for (int i = 0; i < 3; i++) {
    struct swat3_keymap_prompt kp;
    CHECK(swat3_vfs_slurp(vfs, km[i].path, &buf, &len) == 0);
    CHECK(swat3_input_parse_keymap_con((const char *)buf, len, &kp) == 0);
    free(buf);
    CHECK(kp.total_controls == km[i].expected_ctrls && kp.nrows >= km[i].min_rows);
  }

  /* 4. Live UI F10 Pcontrol default apply through swat3_sim */
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, vfs) == 0);
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_OPTIONS;
  swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_UP);
  swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_UP);
  swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_RETURN);
  CHECK(ui.screen == SWAT3_UI_KEY_BINDINGS);
  swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_F10);
  CHECK(swat3_input_key(&ui.options_draft, SWAT3_KEY_MOVE_FORWARD) == SDL_SCANCODE_UP);

  swat3_sim_shutdown(&sim);
  swat3_vfs_destroy(vfs);
  printf("options_keymap_owner: Pcontrol=81 (12+69), Options=46, Keymaps=34/44/46, Swat.cfg=640x480 OK\n");
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && !strcmp(argv[1], "--owner"))
    return run_owner();
  CHECK(!test_settings_and_swat_cfg());
  CHECK(!test_invert_mouse_and_invariants());
  CHECK(!test_audio_channel_volumes());
  CHECK(!test_ui_options_tab1_and_keymap_cats());
  return 0;
}
