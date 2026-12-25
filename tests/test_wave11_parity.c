/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wave 11 parity suite (PAR-D19, PAR-D22, PAR-D16, PAR-M7):
 * - Runtime Indeo 5 / AVI decoder & movie audio ring mixer + non-libav fallback
 * - Education screen (18 retail topics, MenuStrings keys, 12 videos, MissionW)
 * - Credits parser/screen (credits.dat 43 headings / 169 lines) & Career Medals
 * - Main Menu 5-button invariant + Debrief standalone 2-button invariant
 * - 10-man dual-entry-team Observer PiP & banner + D-009 sim invariance */
#define _POSIX_C_SOURCE 200809L
#include <SDL2/SDL_gamecontroller.h>
#include <SDL2/SDL_scancode.h>
#include <ctype.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "core/movie.h"
#include "core/replay.h"
#include "core/settings.h"
#include "fmt/fmt.h"
#include "fmt/shell.h"
#include "net/net.h"
#include "render/raster3d.h"
#include "sa/audio.h"
#include "sim/mp.h"
#include "sim/sim.h"
#include "sim/text.h"
#include "ui/career.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

#define CHECK(cond) do { \
  if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    return 1; \
  } \
} while (0)

static int ieq_str(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
      return 0;
    a++;
    b++;
  }
  return *a == *b;
}

static int tap_button_substr(struct swat3_ui *ui, struct swat3_sim *sim,
                             struct swat3_settings *st, struct swat3_canvas *c,
                             const char *substr)
{
  for (int i = 0; i < ui->nbtns; i++) {
    if (strstr(ui->btns[i].label, substr)) {
      float nx = ((float)ui->btns[i].x + (float)ui->btns[i].w * 0.5f) / (float)c->w;
      float ny = ((float)ui->btns[i].y + (float)ui->btns[i].h * 0.5f) / (float)c->h;
      return swat3_ui_pointer_tap(ui, sim, st, nx, ny);
    }
  }
  return 0;
}

static int canvas_differs_from(const struct swat3_canvas *c, uint32_t bg)
{
  const size_t n = (size_t)c->w * (size_t)c->h;
  for (size_t i = 0; i < n; i++) {
    if (c->fb[i] != bg)
      return 1;
  }
  return 0;
}

struct movie_audio_probe {
  size_t callbacks;
  size_t frames;
  unsigned last_rate;
  unsigned last_channels;
};

static void test_movie_audio_cb(void *ctx, const int16_t *pcm, size_t frames,
                                unsigned sample_rate, unsigned channels)
{
  struct movie_audio_probe *p = ctx;
  if (!p || !pcm || !frames)
    return;
  p->callbacks++;
  p->frames += frames;
  p->last_rate = sample_rate;
  p->last_channels = channels;
}

static int test_movie_unit_and_ui_queue(void)
{
  CHECK(swat3_movie_open(NULL) == NULL);
  CHECK(swat3_movie_open("/nonexistent/swat3/movie.avi") == NULL);
  swat3_movie_close(NULL);

  struct swat3_audio *audio = swat3_audio_create(NULL);
  CHECK(audio != NULL);
  int16_t mono_pcm[512];
  for (size_t i = 0; i < 512; i++)
    mono_pcm[i] = (int16_t)((i & 1u) ? 9000 : -9000);
  swat3_audio_movie_push(audio, mono_pcm, 512u, 22050u, 1u);
  int16_t out[2048 * 2];
  swat3_audio_mix(audio, out, 1024u);
  int nonzero = 0;
  for (size_t i = 0; i < 1024u * 2u; i++) {
    if (out[i] != 0) {
      nonzero = 1;
      break;
    }
  }
  CHECK(nonzero == 1);
  swat3_audio_movie_clear(audio);
  swat3_audio_mix(audio, out, 1024u);
  for (size_t i = 0; i < 1024u * 2u; i++)
    CHECK(out[i] == 0);
  swat3_audio_destroy(audio);

  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&st);
  swat3_ui_queue_movie_pair(&ui, "sierra.avi", "swat_intro.avi", SWAT3_UI_MAIN_MENU);
  CHECK(ui.screen == SWAT3_UI_MOVIE_PLAYING);
  CHECK(ui.movie_pending_open == 1u);
  CHECK(strcmp(ui.movie_name, "sierra.avi") == 0);

  static const uint32_t k_rgba[4] = {
    0xff3030ffu, 0x30ff30ffu, 0x3030ffffu, 0xf2c94cffu
  };
  swat3_ui_set_movie_frame(&ui, k_rgba, 2u, 2u);
  struct swat3_canvas c_small, c_std;
  CHECK(swat3_canvas_init(&c_small, 320u, 240u) == 0);
  CHECK(swat3_canvas_init(&c_std, 640u, 480u) == 0);
  swat3_ui_render_world(&ui, NULL, &st, &c_small, NULL, NULL, NULL);
  swat3_ui_render_world(&ui, NULL, &st, &c_std, NULL, NULL, NULL);
  CHECK(canvas_differs_from(&c_small, 0x04070cffu));
  CHECK(canvas_differs_from(&c_std, 0x04070cffu));

  swat3_ui_advance_movie(&ui);
  CHECK(ui.screen == SWAT3_UI_MOVIE_PLAYING);
  CHECK(ui.movie_pending_open == 1u);
  CHECK(strcmp(ui.movie_name, "swat_intro.avi") == 0);
  CHECK(ui.movie_rgba == NULL);
  CHECK(swat3_ui_pointer_tap(&ui, NULL, &st, 0.5f, 0.5f) == 1);
  CHECK(ui.movie_skip_requested == 1u);
  ui.movie_skip_requested = 0u;
  CHECK(swat3_ui_key_nav(&ui, NULL, &st, SDL_SCANCODE_RETURN) == 0u);
  CHECK(ui.movie_skip_requested == 1u);
  swat3_ui_advance_movie(&ui);
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU);

  swat3_ui_movie_unavailable(&ui, "missing.avi", SWAT3_UI_EDUCATION);
  CHECK(ui.screen == SWAT3_UI_MOVIE_UNAVAILABLE);
  swat3_ui_render_world(&ui, NULL, &st, &c_std, NULL, NULL, NULL);
  CHECK(ui.nbtns == 1);
  CHECK(swat3_ui_key_nav(&ui, NULL, &st, SDL_SCANCODE_RETURN) == 0u);
  CHECK(ui.screen == SWAT3_UI_EDUCATION);

  swat3_canvas_free(&c_small);
  swat3_canvas_free(&c_std);
  return 0;
}

static int test_education_parity(void)
{
  CHECK(swat3_ui_education_count() == 22u);
  size_t movies = 0;
  int found_hallways = 0;
  for (size_t i = 0; i < swat3_ui_education_count(); i++) {
    const char *title = swat3_ui_education_title(i);
    const char *key = swat3_ui_education_text_key(i);
    const char *mov = swat3_ui_education_movie(i);
    CHECK(title && *title);
    if (key) {
      CHECK(*key);
      CHECK(strcmp(key, "EducationStealthHallwaysText") != 0);
      if (strcmp(key, "EducationHallwaysText") == 0)
        found_hallways = 1;
    }
    if (mov) {
      CHECK(strncmp(mov, "Educ_Movie_", 11) == 0);
      movies++;
    }
  }
  CHECK(found_hallways == 1);
  CHECK(movies == 12u);

  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim != NULL);
  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&st);

  struct swat3_canvas c_small, c_std;
  CHECK(swat3_canvas_init(&c_small, 320u, 240u) == 0);
  CHECK(swat3_canvas_init(&c_std, 640u, 480u) == 0);

  /* Preserve Main Menu 5-button invariant; [E] & footer badge open Education. */
  swat3_ui_render_world(&ui, sim, &st, &c_std, NULL, NULL, NULL);
  CHECK(ui.nbtns == 5);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_E) == 0u);
  CHECK(ui.screen == SWAT3_UI_EDUCATION);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_ESCAPE) == 0u);
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU);
  swat3_ui_render_world(&ui, sim, &st, &c_std, NULL, NULL, NULL);
  CHECK(swat3_ui_pointer_tap(&ui, sim, &st, 0.05f, 0.97f) == 1);
  CHECK(ui.screen == SWAT3_UI_EDUCATION);

  swat3_ui_render_world(&ui, sim, &st, &c_small, NULL, NULL, NULL);
  CHECK(ui.nbtns == 4);
  CHECK(tap_button_substr(&ui, sim, &st, &c_small, "NEXT") == 1);
  CHECK(ui.educ_cursor == 1);
  CHECK(tap_button_substr(&ui, sim, &st, &c_small, "NEXT") == 1);
  CHECK(ui.educ_cursor == 2); /* Use of Force & RoE has Educ_Movie_Force.avi */
  swat3_ui_render_world(&ui, sim, &st, &c_std, NULL, NULL, NULL);
  CHECK(ui.nbtns == 5);
  CHECK(tap_button_substr(&ui, sim, &st, &c_std, "PLAY VIDEO") == 1);
  CHECK(ui.screen == SWAT3_UI_MOVIE_PLAYING);
  CHECK(ui.movie_return == SWAT3_UI_EDUCATION);
  CHECK(strcmp(ui.movie_name, "Educ_Movie_Force.avi") == 0);
  swat3_ui_advance_movie(&ui);
  CHECK(ui.screen == SWAT3_UI_EDUCATION);

  struct swat3_canvas c_scroll;
  CHECK(swat3_canvas_init(&c_scroll, 180u, 150u) == 0);
  swat3_ui_render_world(&ui, sim, &st, &c_scroll, NULL, NULL, NULL);
  CHECK(ui.educ_scroll_max > 0);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_PAGEDOWN) == 0u);
  CHECK(ui.educ_scroll > 0);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_PAGEUP) == 0u);
  CHECK(ui.educ_scroll == 0);
  swat3_canvas_free(&c_scroll);

  swat3_ui_render_world(&ui, sim, &st, &c_std, NULL, NULL, NULL);
  CHECK(tap_button_substr(&ui, sim, &st, &c_std, "TRAINING") == 1);
  CHECK(ui.screen == SWAT3_UI_IN_GAME);
  CHECK(sim->loaded != 0);

  swat3_ui_open_education(&ui);
  swat3_ui_render_world(&ui, sim, &st, &c_std, NULL, NULL, NULL);
  CHECK(tap_button_substr(&ui, sim, &st, &c_std, "BACK") == 1);
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU);

  swat3_canvas_free(&c_small);
  swat3_canvas_free(&c_std);
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_credits_and_career_medals(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim != NULL);
  static const struct swat3_mission_entry maps[2] = {
    {.map_name = "m1"}, {.map_name = "m2"}
  };
  static const struct swat3_campaign_chapter chap = {
    .title = "Test Chapter", .first = 0
  };
  sim->missions = malloc(sizeof maps);
  sim->chapters = malloc(sizeof chap);
  CHECK(sim->missions && sim->chapters);
  memcpy(sim->missions, maps, sizeof maps);
  *sim->chapters = chap;
  sim->nmissions = 2u;
  sim->nchapters = 1u;
  sim->career_missions = 2u;

  static const char k_credits_txt[] =
      "[PROGRAMMING]\nAlex\nChris\n[DESIGN]\nSam\n";
  CHECK(swat3_fmt_parse_credits(k_credits_txt, sizeof k_credits_txt - 1u,
                                &sim->credits, NULL) == 0);
  sim->has_credits = 1;
  CHECK(sim->credits.nlines == 5u);
  CHECK(sim->credits.lines[0].kind == SWAT3_CREDIT_HEADING);
  CHECK(sim->credits.lines[1].kind == SWAT3_CREDIT_TEXT);

  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&st);
  struct swat3_canvas c_small, c_std;
  CHECK(swat3_canvas_init(&c_small, 320u, 240u) == 0);
  CHECK(swat3_canvas_init(&c_std, 640u, 480u) == 0);

  swat3_ui_render_world(&ui, sim, &st, &c_std, NULL, NULL, NULL);
  CHECK(ui.nbtns == 5);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_C) == 0u);
  CHECK(ui.screen == SWAT3_UI_CREDITS);
  swat3_ui_render_world(&ui, sim, &st, &c_small, NULL, NULL, NULL);
  CHECK(tap_button_substr(&ui, sim, &st, &c_small, "DOWN") == 1);
  CHECK(tap_button_substr(&ui, sim, &st, &c_small, "BACK") == 1);
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU);
  swat3_ui_render_world(&ui, sim, &st, &c_std, NULL, NULL, NULL);
  CHECK(swat3_ui_pointer_tap(&ui, sim, &st, 0.95f, 0.97f) == 1);
  CHECK(ui.screen == SWAT3_UI_CREDITS);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_ESCAPE) == 0u);
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU);

  /* Check legacy v1 save backwards-compat & medal award computation. */
  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp)
    tmp = "/srv/storage/tmp";
  char save_path[SWAT3_CAREER_PATH_SIZE];
  CHECK(snprintf(save_path, sizeof save_path, "%s/w11_career_%ld.dat",
                 tmp, (long)getpid()) < (int)sizeof save_path);
  struct swat3_replay prefix;
  swat3_replay_init(&prefix);
  swat3_replay_mix_mem(&prefix, "m1", 3u);
  FILE *f = fopen(save_path, "w");
  CHECK(f != NULL);
  CHECK(fprintf(f, "SWAT3PORT-CAREER 1\nm1\n%016" PRIx64 "\n88\n",
                swat3_replay_digest(&prefix)) > 0);
  CHECK(fclose(f) == 0);
  CHECK(swat3_career_load(&ui.career, sim, save_path) == 0);
  CHECK(ui.career.next == 1u && ui.career.medals_mask == 0u);
  CHECK(unlink(save_path) == 0);

  /* Preserve standalone Debrief 2-button invariant. */
  ui.career_active = 0;
  sim->loaded = 0;
  sim->loaded_map[0] = '\0';
  ui.screen = SWAT3_UI_DEBRIEF;
  swat3_ui_render_world(&ui, sim, &st, &c_std, NULL, NULL, NULL);
  CHECK(ui.nbtns == 2);

  /* Award Medals 1..3 cleanly on Mission 0 and Medal 4 upon Career finish. */
  swat3_ui_init(&ui);
  CHECK(swat3_career_load(&ui.career, sim, save_path) == 0);
  ui.career_active = 1;
  sim->loaded = 1;
  sim->current_mission = 0u;
  sim->player.health = 100;
  sim->score.mission_complete = 1;
  sim->score.total_score = 100;
  sim->score.suspects_total = 3;
  sim->score.suspects_arrested = 3;
  sim->score.officers_injured = 0;
  sim->score.officers_down = 0;
  swat3_ui_show_debrief(&ui, sim);
  CHECK(ui.screen == SWAT3_UI_DEBRIEF);
  CHECK((ui.career.medals_mask & 7u) == 7u);
  CHECK(ui.career.last_awarded_medal == 1u);
  CHECK(strcmp(swat3_career_medal_name(1), "Medal of Valor") == 0);
  CHECK(strcmp(swat3_career_medal_movie(1), "medal1_crop_final.avi") == 0);
  swat3_ui_render_world(&ui, sim, &st, &c_std, NULL, NULL, NULL);

  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_M) == 0u);
  CHECK(ui.screen == SWAT3_UI_MOVIE_PLAYING);
  CHECK(ui.movie_return == SWAT3_UI_DEBRIEF);
  CHECK(strcmp(ui.movie_name, "medal1_crop_final.avi") == 0);
  swat3_ui_advance_movie(&ui);
  CHECK(ui.screen == SWAT3_UI_DEBRIEF);

  sim->current_mission = 1u;
  sim->score.total_score = 80;
  swat3_ui_show_debrief(&ui, sim);
  CHECK((ui.career.medals_mask & 8u) == 8u);
  CHECK(ui.career.last_awarded_medal == 4u);
  CHECK(strcmp(swat3_career_medal_movie(4), "medal4_crop_final.avi") == 0);

  (void)unlink(save_path);
  swat3_canvas_free(&c_small);
  swat3_canvas_free(&c_std);
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_mp_observer_dual_team_parity(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  struct swat3_sim_snapshot *snap_before = calloc(1, sizeof *snap_before);
  struct swat3_sim_snapshot *snap_after = calloc(1, sizeof *snap_after);
  CHECK(sim && snap_before && snap_after);

  sim->mp.active_slots = 10u;
  sim->mp.gamemode = SWAT3_SIM_MP_TEAM_COOP;
  sim->player.health = 0; /* Local Host Lead is down so Observer activates. */
  sim->player.pos = (struct swat3_vec3){0.0f, 0.0f, 0.0f};
  sim->nnpcs = 9u;
  for (size_t i = 0; i < 9u; i++) {
    sim->npcs[i].active = 1;
    sim->npcs[i].role = SWAT3_ROLE_OFFICER;
    sim->npcs[i].health = 100;
    sim->npcs[i].pos = (struct swat3_vec3){(float)(i + 1u) * 40.0f, 0.0f, 20.0f};
    sim->npcs[i].yaw_rad = 0.2f * (float)i;
  }

  struct swat3_net *net = swat3_net_create();
  CHECK(net != NULL);
  CHECK(swat3_net_host(net, 0u, 10, SWAT3_MP_TEAM_COOP, "synthetic") == 0);

  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&st);
  swat3_ui_set_net(&ui, net);
  ui.local_slot = 0;
  ui.screen = SWAT3_UI_MISSION_MENU;

  struct swat3_canvas canvas;
  CHECK(swat3_canvas_init(&canvas, 640u, 480u) == 0);
  swat3_ui_render_world(&ui, sim, &st, &canvas, NULL, NULL, NULL);
  CHECK(tap_button_substr(&ui, sim, &st, &canvas, "OBSERVE") == 1);
  CHECK(ui.screen == SWAT3_UI_IN_GAME);
  CHECK(ui.mp_observing == 1u);
  CHECK(ui.mp_observe_slot < 5u);

  swat3_sim_export_snapshot(sim, snap_before);

  /* Cycle within Team A (slots 0..4), switch to Team B (slots 5..9), enable Dual PiP. */
  uint8_t s0 = ui.mp_observe_slot;
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_RIGHTBRACKET) == 0u);
  CHECK(ui.mp_observe_slot != s0 && ui.mp_observe_slot < 5u);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_BACKSLASH) == 0u);
  CHECK(ui.mp_observe_team == 1u && ui.mp_observe_slot == 5u);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_LEFTBRACKET) == 0u);
  CHECK(ui.mp_observe_slot == 9u);
  CHECK(swat3_ui_key_nav(&ui, sim, &st, SDL_SCANCODE_V) == 0u);
  CHECK(ui.mp_observe_dual == 1u);

  swat3_ui_render_world(&ui, sim, &st, &canvas, NULL, NULL, NULL);
  /* Dual-team top-right PiP renders cleanly without altering sim state (D-009). */
  CHECK(canvas_differs_from(&canvas, 0x1a2636ffu));
  struct swat3_camera cam;
  swat3_ui_game_camera(&ui, sim, &cam);
  swat3_sim_export_snapshot(sim, snap_after);
  CHECK(memcmp(snap_before, snap_after, sizeof *snap_before) == 0);

  /* Pad Y toggles Team A / Team B cleanly in observer mode. */
  uint32_t actions = 0u;
  CHECK(swat3_ui_pad_nav(&ui, sim, &st, SDL_CONTROLLER_BUTTON_Y, &actions) == 1);
  CHECK(ui.mp_observe_team == 0u && ui.mp_observe_slot == 0u);

  swat3_canvas_free(&canvas);
  swat3_net_destroy(net);
  free(snap_before);
  free(snap_after);
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

static int test_owner_retail_wave11(void)
{
  const char *gd = getenv("SWAT3_TEST_GAMEDATA");
  if (!gd || !*gd || access(gd, F_OK) != 0)
    return 77;

  struct swat3_vfs *vfs = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(vfs && sim);
  CHECK(swat3_vfs_mount_gamedata(vfs, gd) == 0);
  CHECK(swat3_sim_init(sim, vfs) == 0);

  /* Verify retail credits.dat (43 headings, 169 text lines, >=212 total lines). */
  CHECK(sim->has_credits == 1);
  CHECK(sim->credits.nlines >= 212u);
  size_t headings = 0, text_lines = 0;
  for (size_t i = 0; i < sim->credits.nlines; i++) {
    if (sim->credits.lines[i].kind == SWAT3_CREDIT_HEADING)
      headings++;
    else if (sim->credits.lines[i].kind == SWAT3_CREDIT_TEXT)
      text_lines++;
  }
  CHECK(headings == 43u && text_lines == 169u);

  /* Verify all 18 MenuStrings Education keys resolve non-empty in retail data. */
  CHECK(sim->text != NULL);
  for (size_t i = 0; i < swat3_ui_education_count(); i++) {
    const char *key = swat3_ui_education_text_key(i);
    if (!key)
      continue;
    const char *val = swat3_text_find(sim->text, key);
    if (!val || !*val) {
      fprintf(stderr, "Missing retail MenuStrings key %s\n", key);
      swat3_sim_shutdown(sim);
      swat3_vfs_destroy(vfs);
      free(sim);
      return 1;
    }
  }

  /* Verify MissionW Training launches directly from SWAT3_UI_EDUCATION. */
  struct swat3_ui ui;
  struct swat3_settings st;
  struct swat3_canvas c_std;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&st);
  CHECK(swat3_canvas_init(&c_std, 640u, 480u) == 0);
  swat3_ui_open_education(&ui);
  swat3_ui_render_world(&ui, sim, &st, &c_std, NULL, NULL, NULL);
  CHECK(tap_button_substr(&ui, sim, &st, &c_std, "TRAINING") == 1);
  CHECK(ui.screen == SWAT3_UI_IN_GAME);
  CHECK(ieq_str(sim->loaded_map, "MissionW"));
  swat3_canvas_free(&c_std);

  /* Resolve & decode all 24 retail AVI files. */
  static const char *const k_retail_avis[24] = {
    "career_lost.avi",
    "career_won.avi",
    "default.avi",
    "Educ_Movie_Ammo.avi",
    "Educ_Movie_DeadlyForce.avi",
    "Educ_Movie_Dynamic.avi",
    "Educ_Movie_Evac.avi",
    "Educ_Movie_Flashlight.avi",
    "Educ_Movie_Force.avi",
    "Educ_Movie_Lean.avi",
    "Educ_Movie_Pie.avi",
    "Educ_Movie_Speedload.avi",
    "Educ_Movie_Stealth.avi",
    "Educ_Movie_StealthHall.avi",
    "Educ_Movie_TactLoad.avi",
    "explosion.avi",
    "medal1_crop_final.avi",
    "medal2_crop_final.avi",
    "medal3_crop_final.avi",
    "medal4_crop_final.avi",
    "Plane.avi",
    "PreMovie.avi",
    "sierra.avi",
    "swat_intro.avi"
  };

  const int have_libav = swat3_movie_available();
  struct movie_audio_probe audio_probe = {0};
  for (size_t i = 0; i < 24u; i++) {
    char path[1024];
    CHECK(swat3_vfs_resolve_loose_basename(vfs, k_retail_avis[i], path, sizeof path) == 0);
    if (have_libav) {
      struct swat3_movie *m = swat3_movie_open(path);
      if (!m) {
        fprintf(stderr, "Failed to open retail movie %s (%s)\n", k_retail_avis[i], path);
        swat3_sim_shutdown(sim);
        swat3_vfs_destroy(vfs);
        free(sim);
        return 1;
      }
      int decoded = 0;
      for (int f = 0; f < 5; f++) {
        struct swat3_movie_frame mf;
        int r = swat3_movie_next_frame(m, &mf, test_movie_audio_cb, &audio_probe);
        if (r == 0)
          break;
        if (r != 1 || mf.w == 0u || mf.h == 0u || !mf.rgba) {
          fprintf(stderr, "Decode failure on %s frame %d (rc=%d)\n", k_retail_avis[i], f, r);
          swat3_movie_close(m);
          swat3_sim_shutdown(sim);
          swat3_vfs_destroy(vfs);
          free(sim);
          return 1;
        }
        decoded++;
      }
      CHECK(decoded > 0);
      swat3_movie_close(m);
    }
  }
  if (have_libav)
    CHECK(audio_probe.frames > 0u);

  swat3_sim_shutdown(sim);
  swat3_vfs_destroy(vfs);
  free(sim);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "--owner") == 0)
    return test_owner_retail_wave11();
  if (test_movie_unit_and_ui_queue() != 0)
    return 1;
  if (test_education_parity() != 0)
    return 1;
  if (test_credits_and_career_medals() != 0)
    return 1;
  if (test_mp_observer_dual_team_parity() != 0)
    return 1;
  printf("wave11_parity: all checks passed (libav=%d)\n", swat3_movie_available());
  return 0;
}
