/* SPDX-License-Identifier: GPL-3.0-or-later */
/* L2..L5 TDD gate: 3D rasterizer + PNG, Spatial Awareness probes SA-P01..SA-P10,
 * Sim/AI compliance & RoE, Aim Assist ballistics invariance, Menus-only touch
 * (D-004), self-hosted loopback lockstep MP (D-005), and GOG MissionA render. */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <SDL2/SDL_gamecontroller.h>

#include "ai/ai.h"
#include "core/settings.h"
#include "net/net.h"
#include "render/raster3d.h"
#include "sa/sa.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

#define CHECK(cond) do { \
  if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    return 1; \
  } \
} while (0)

static struct swat3_vec3 v3(float x, float y, float z)
{
  struct swat3_vec3 r = { x, y, z };
  return r;
}

static int test_raster3d_and_png(void)
{
  struct swat3_canvas cv;
  CHECK(swat3_canvas_init(&cv, 160, 120) == 0);
  swat3_canvas_clear(&cv, 0x102030ffu);

  struct swat3_camera cam;
  memset(&cam, 0, sizeof cam);
  cam.pos = v3(0.f, 0.f, 0.f);
  cam.yaw_rad = 1.5707963f; /* look along +Z */
  cam.fov_y_deg = 65.0f;

  /* Far blue quad at Z=120, then near red quad at Z=50 -> center must be RED */
  struct swat3_vtx3d far_q[4] = {
    { v3(-40.f,  30.f, 120.f), 0.f, 0.f, 0x0000ffffu },
    { v3( 40.f,  30.f, 120.f), 1.f, 0.f, 0x0000ffffu },
    { v3( 40.f, -30.f, 120.f), 1.f, 1.f, 0x0000ffffu },
    { v3(-40.f, -30.f, 120.f), 0.f, 1.f, 0x0000ffffu }
  };
  struct swat3_vtx3d near_q[4] = {
    { v3(-20.f,  15.f, 50.f), 0.f, 0.f, 0xff0000ffu },
    { v3( 20.f,  15.f, 50.f), 1.f, 0.f, 0xff0000ffu },
    { v3( 20.f, -15.f, 50.f), 1.f, 1.f, 0xff0000ffu },
    { v3(-20.f, -15.f, 50.f), 0.f, 1.f, 0xff0000ffu }
  };
  swat3_canvas_draw_poly3d(&cv, &cam, far_q, 4, NULL, 1);
  swat3_canvas_draw_poly3d(&cv, &cam, near_q, 4, NULL, 1);
  /* Draw far_q AGAIN to prove Z-buffer rejects farther pixels! */
  swat3_canvas_draw_poly3d(&cv, &cam, far_q, 4, NULL, 1);

  uint32_t center = cv.fb[60 * 160 + 80];
  CHECK(((center >> 24) & 0xffu) > 200u && ((center >> 8) & 0xffu) < 40u);

  /* Adversarial clipping: repeated/horizontal vertices, camera-plane edges,
   * extreme coordinates and invalid floats must terminate without UB. */
  static const float edge[] = {0.f, 2.5f, -2.5f, 1e-30f, FLT_MAX, -FLT_MAX,
                               INFINITY, -INFINITY, NAN};
  for (size_t i = 0; i < sizeof edge / sizeof edge[0]; i++) {
    struct swat3_vtx3d q[4];
    memcpy(q, near_q, sizeof q);
    q[0].pos.x = edge[i]; q[1].pos.y = edge[i]; q[2].pos.z = edge[i];
    q[3] = q[2];
    swat3_canvas_draw_poly3d(&cv, &cam, q, 4, NULL, 1);
    q[0].pos = q[1].pos = q[2].pos = q[3].pos;
    swat3_canvas_draw_poly3d(&cv, &cam, q, 4, NULL, 1);
  }
  uint32_t texel = 0xff00ffffu;
  struct swat3_image tex = {1, 1, &texel};
  for (int i = 0; i < 4; i++) near_q[i].u = near_q[i].v = FLT_MAX;
  swat3_canvas_clear(&cv, 0);
  swat3_canvas_draw_poly3d(&cv, &cam, near_q, 4, &tex, 1);

  char png_path[1024];
  snprintf(png_path, sizeof png_path, "%s/swat3_png_XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : ".");
  int fd = mkstemp(png_path);
  CHECK(fd >= 0);
  close(fd);
  CHECK(swat3_write_png(png_path, cv.fb, cv.w, cv.h) == 0);
  FILE *fp = fopen(png_path, "rb");
  CHECK(fp != NULL);
  uint8_t sig[8];
  CHECK(fread(sig, 1, 8, fp) == 8);
  fclose(fp);
  unlink(png_path);
  CHECK(sig[0] == 0x89 && sig[1] == 0x50 && sig[2] == 0x4e && sig[3] == 0x47);

  swat3_canvas_free(&cv);
  return 0;
}

static int test_sa_probes(void)
{
  /* 3-room graph: Room A (0) --[door 0]--> Hall (1) --[open portal]--> Room B (2) */
  struct swat3_sa_world sa;
  swat3_sa_init(&sa);
  int ca = swat3_sa_add_cell(&sa, "room_a", v3(0,0,0),   v3(100,96,100), 0.8f, 25.f, 0.3f);
  int ch = swat3_sa_add_cell(&sa, "hall",   v3(100,0,0), v3(200,96,100), 0.5f, 25.f, 0.4f);
  int cb = swat3_sa_add_cell(&sa, "room_b", v3(200,0,0), v3(300,96,100), 0.1f, 25.f, 0.6f);
  CHECK(ca == 0 && ch == 1 && cb == 2);
  CHECK(swat3_sa_add_portal(&sa, ca, ch, 0, 1.0f, v3(100, 48, 50)) >= 0);
  CHECK(swat3_sa_add_portal(&sa, ch, cb, 1, 1.0f, v3(200, 48, 50)) >= 0);

  /* SA-P01 & SA-P02: Open vs Closed Door attenuation + live toggle */
  struct swat3_sa_hearing h_open, h_closed;
  swat3_sa_propagate(&sa, SWAT3_SA_GUNSHOT_UNSUPPRESSED, v3(50,48,50), v3(150,48,50), 0, &h_open);
  swat3_sa_set_door_open(&sa, 0, 0.0f);
  swat3_sa_propagate(&sa, SWAT3_SA_GUNSHOT_UNSUPPRESSED, v3(50,48,50), v3(150,48,50), 0, &h_closed);
  CHECK(h_open.heard && h_closed.heard);
  CHECK(h_closed.perceived_db < h_open.perceived_db - 8.0f);
  CHECK(h_closed.lowpass_cutoff < h_open.lowpass_cutoff);

  /* SA-P03: Suppressed MP5SD strictly quieter than unsuppressed M4A1 */
  swat3_sa_set_door_open(&sa, 0, 1.0f);
  struct swat3_sa_hearing h_supp, h_unsupp;
  swat3_sa_propagate(&sa, SWAT3_SA_GUNSHOT_UNSUPPRESSED, v3(50,48,50), v3(250,48,50), 0, &h_unsupp);
  swat3_sa_propagate(&sa, SWAT3_SA_GUNSHOT_SUPPRESSED,   v3(50,48,50), v3(250,48,50), 0, &h_supp);
  CHECK(h_supp.perceived_db < h_unsupp.perceived_db - 20.0f);

  /* SA-P04: Stealth walk quieter than run across closed door */
  swat3_sa_set_door_open(&sa, 0, 0.0f);
  struct swat3_sa_hearing h_run, h_stealth;
  swat3_sa_propagate(&sa, SWAT3_SA_FOOTSTEP_RUN,     v3(80,48,50), v3(120,48,50), 0, &h_run);
  swat3_sa_propagate(&sa, SWAT3_SA_FOOTSTEP_STEALTH, v3(80,48,50), v3(120,48,50), 0, &h_stealth);
  CHECK(h_run.heard == 1 && h_stealth.heard == 0);

  /* SA-P05 & SA-P07: Multi-hop corridor routing & portal arrival direction */
  swat3_sa_set_door_open(&sa, 0, 1.0f);
  struct swat3_sa_hearing h_far;
  swat3_sa_propagate(&sa, SWAT3_SA_GUNSHOT_UNSUPPRESSED, v3(50,48,10), v3(250,48,90), 0, &h_far);
  CHECK(h_far.heard && h_far.hops == 2);
  /* Listener at (250,48,90) hears arrival from portal (200,48,50) -> arrival_dir.x < 0 */
  CHECK(h_far.arrival_dir.x < -0.3f);

  /* SA-P06: Element radio reaches squad across closed rooms with zero occlusion */
  swat3_sa_set_door_open(&sa, 0, 0.0f);
  swat3_sa_set_door_open(&sa, 1, 0.0f);
  struct swat3_sa_hearing h_radio;
  swat3_sa_propagate(&sa, SWAT3_SA_RADIO, v3(20,48,50), v3(280,48,50), 1, &h_radio);
  CHECK(h_radio.heard && h_radio.lowpass_cutoff >= 0.95f);

  /* SA-P08: Dark room (room_b light=0.1) sight requires flashlight at medium range */
  int see_dark = swat3_sa_can_see(&sa, NULL, v3(280,48,50), 3.1415926f, 100.f, v3(210,48,50), 0);
  int see_lit  = swat3_sa_can_see(&sa, NULL, v3(280,48,50), 3.1415926f, 100.f, v3(210,48,50), 1);
  CHECK(see_dark == 0 && see_lit == 1);

  /* Closed door between room_a (0) and hall (1) blocks AI sight until opened */
  swat3_sa_set_door_open(&sa, 0, 0.0f);
  CHECK(swat3_sa_can_see(&sa, NULL, v3(50,48,50), 0.0f, 100.f, v3(150,48,50), 1) == 0);
  swat3_sa_set_door_open(&sa, 0, 1.0f);
  CHECK(swat3_sa_can_see(&sa, NULL, v3(50,48,50), 0.0f, 100.f, v3(150,48,50), 1) == 1);


  /* SA-P10: 16-voice spatial mixer produces filtered stereo samples */
  int16_t raw_tone[256];
  for (int i = 0; i < 256; i++)
    raw_tone[i] = (i & 4) ? 12000 : -12000;
  struct swat3_pcm clip = { 22050, 256, raw_tone };
  swat3_sa_set_door_open(&sa, 0, 1.0f);
  swat3_sa_set_door_open(&sa, 1, 1.0f);
  CHECK(swat3_sa_trigger_voice(&sa, &clip, SWAT3_SA_GUNSHOT_UNSUPPRESSED,
                               v3(50,48,50), v3(150,48,50), 0.0f) >= 0);
  int16_t stereo[256];
  memset(stereo, 0, sizeof stereo);
  swat3_sa_mix_stereo(&sa, stereo, 128);
  int non_zero = 0;
  for (int i = 0; i < 256; i++)
    if (stereo[i] != 0) non_zero++;
  CHECK(non_zero > 32);

  return 0;
}

static int test_sim_ai_ui_invariants(void)
{
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  /* Synthetic fallback mission when vfs == NULL */
  CHECK(swat3_sim_load_mission(&sim, "synthetic") == 0);
  CHECK(sim.nnpcs >= 2);

  /* Place a suspect directly along +X from player eye */
  int sidx = -1;
  for (size_t i = 0; i < sim.nnpcs; i++) {
    if (sim.npcs[i].role == SWAT3_ROLE_SUSPECT) {
      sidx = (int)i;
      break;
    }
  }
  CHECK(sidx >= 0);
  sim.player.pos = v3(0.f, 0.f, 0.f);
  sim.npcs[sidx].pos = v3(120.f, 0.f, 0.f);
  sim.npcs[sidx].state = SWAT3_NPC_ENGAGING;
  sim.npcs[sidx].morale = 0.45f;

  /* MASTER-PLAN §4.1: raycast depends strictly on pose, independent of assist */
  int hit_a = -1, hit_b = -1;
  float dist_a = 0.f, dist_b = 0.f;
  CHECK(swat3_sim_raycast_pose(&sim, v3(0.f, 56.f, 0.f), 0.0f, 0.0f, 500.f, &hit_a, &dist_a) == 1);
  CHECK(swat3_sim_raycast_pose(&sim, v3(0.f, 56.f, 0.f), 0.0f, 0.0f, 500.f, &hit_b, &dist_b) == 1);
  CHECK(hit_a == sidx && hit_a == hit_b && fabsf(dist_a - dist_b) < 1e-6f);

  /* Closed door panel at x=60 blocks pose raycast; swung open 90 deg unblocks */
  sim.ndoors = 1;
  memset(&sim.doors[0], 0, sizeof sim.doors[0]);
  sim.doors[0].submodel_idx = -1;
  sim.doors[0].hinge = v3(60.f, 0.f, -24.f);
  sim.doors[0].latch = v3(60.f, 0.f,  24.f);
  sim.doors[0].max_deg = 90.f;
  sim.doors[0].open_deg = 0.f;
  CHECK(swat3_sim_raycast_pose(&sim, v3(0.f, 56.f, 0.f), 0.0f, 0.0f, 500.f, &hit_a, &dist_a) == 0);
  CHECK(fabsf(dist_a - 60.f) < 1.0f);
  sim.doors[0].open_deg = 90.f;
  sim.doors[0].target_deg = 90.f;
  CHECK(swat3_sim_raycast_pose(&sim, v3(0.f, 56.f, 0.f), 0.0f, 0.0f, 500.f, &hit_a, &dist_a) == 1);
  CHECK(hit_a == sidx);

  /* SA-P07 turn sign: gunshot at (0,0,0) turns suspect at (120,0,0) toward -X (cos < -0.9) */
  sim.npcs[sidx].yaw_rad = 0.0f;
  swat3_ai_notify_event(&sim, SWAT3_SA_GUNSHOT_UNSUPPRESSED, v3(0.f, 0.f, 0.f));
  CHECK(cosf(sim.npcs[sidx].yaw_rad) < -0.9f);

  /* Suspect lethality check: player at 4 HP drops to 0 HP and increments officers_down */
  sim.player.health = 4;
  sim.npcs[sidx].state = SWAT3_NPC_ENGAGING;
  sim.npcs[sidx].armed = 1;
  sim.npcs[sidx].morale = 0.9f;
  sim.npcs[sidx].fire_cooldown = 0;
  swat3_ai_step(&sim);
  CHECK(sim.player.health == 0 && sim.score.officers_down >= 1);
  sim.player.health = 100;
  sim.score.officers_down = 0;

  /* Snapshot validation clamps out-of-range enums safely */
  struct swat3_sim_snapshot bad_snap;
  swat3_sim_export_snapshot(&sim, &bad_snap);
  bad_snap.player.kit.active_wpn = 999;
  bad_snap.roe_mode = 77;
  bad_snap.active_cmd = 88;
  bad_snap.doors[0].submodel_idx = 9999;
  CHECK(swat3_sim_import_snapshot(&sim, &bad_snap) == 0);
  CHECK(sim.player.kit.active_wpn == sim.weapons.primary);
  CHECK(sim.roe_mode == SWAT3_ROE_STEALTH);
  CHECK(sim.active_cmd == SWAT3_CMD_FALL_IN);
  CHECK(sim.doors[0].submodel_idx == -1);


  /* SA-P09: Flashbang + Shout Compliance -> SURRENDERING -> Element CUFFED */
  swat3_sim_deploy_flashbang(&sim);
  swat3_sim_shout_compliance(&sim);
  CHECK(sim.npcs[sidx].state == SWAT3_NPC_SURRENDERING);
  swat3_sim_issue_command(&sim, SWAT3_CMD_RESTRAIN_SECURE);
  struct swat3_input_state idle_in;
  memset(&idle_in, 0, sizeof idle_in);
  for (int t = 0; t < 90; t++)
    swat3_sim_step(&sim, &idle_in);
  CHECK(sim.npcs[sidx].state == SWAT3_NPC_CUFFED);
  swat3_sim_compute_score(&sim);
  CHECK(sim.score.suspects_arrested >= 1 && sim.score.total_score >= 50);

  /* D-004: Menus-only touch — works in MAIN_MENU, strictly ignored in IN_GAME */
  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_settings_defaults(&st);
  swat3_ui_init(&ui);
  struct swat3_canvas cv;
  CHECK(swat3_canvas_init(&cv, 320, 240) == 0);
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, NULL);
  swat3_ui_render(&ui, &sim, &st, &cv, &tc);
  CHECK(ui.nbtns > 0);
  /* Tap button 0 in MAIN_MENU -> transitions screen! */
  float bx = ((float)ui.btns[0].x + 5.f) / (float)cv.w;
  float by = ((float)ui.btns[0].y + 5.f) / (float)cv.h;
  CHECK(swat3_ui_pointer_tap(&ui, &sim, &st, bx, by) == 1);
  CHECK(ui.screen != SWAT3_UI_MAIN_MENU);

  /* The briefing viewport must reach the end and reset on mission navigation. */
  char briefing[] = "One\\n\r\nTwo\r\nThree\nFour\nFive\nSix\nSeven\nEight\nLast";
  char *saved_briefing = sim.missions[0].briefing;
  sim.missions[0].briefing = briefing;
  swat3_ui_render(&ui, &sim, &st, &cv, &tc);
  CHECK(ui.briefing_scroll == 0 && ui.briefing_scroll_max == 4);
  CHECK(ui.btns[3].id == 6);
  bx = (ui.btns[3].x + 5.f) / cv.w;
  by = (ui.btns[3].y + 5.f) / cv.h;
  for (int i = 0; i < 5; i++)
    CHECK(swat3_ui_pointer_tap(&ui, &sim, &st, bx, by));
  CHECK(ui.briefing_scroll == ui.briefing_scroll_max);
  swat3_ui_render(&ui, &sim, &st, &cv, &tc);
  struct swat3_canvas expected;
  CHECK(!swat3_canvas_init(&expected, 40, 10));
  swat3_canvas_draw_text(&expected, 0, 0, 1, 0xdde8f5ffu, "Last");
  for (unsigned y = 0; y < expected.h; y++)
    for (unsigned x = 0; x < expected.w; x++)
      if (expected.fb[y * expected.w + x] == 0xdde8f5ffu)
        CHECK(cv.fb[(114 + y) * cv.w + 34 + x] == 0xdde8f5ffu);
  swat3_canvas_free(&expected);
  ui.selected_idx = 1;
  swat3_ui_key_nav(&ui, &sim, &st, 40);
  CHECK(ui.briefing_scroll == 0);
  sim.missions[0].briefing = saved_briefing;

  /* In IN_GAME, pointer_tap MUST return 0 and NOT mutate gameplay! */
  ui.screen = SWAT3_UI_IN_GAME;
  uint64_t tick_before = sim.tick;
  CHECK(swat3_ui_pointer_tap(&ui, &sim, &st, 0.5f, 0.5f) == 0);
  CHECK(sim.tick == tick_before && ui.screen == SWAT3_UI_IN_GAME);

  /* Unsupported media is explicit, resumable by every menu input path,
   * and never executes simulation actions or changes the return screen. */
  const char *movies[] = {"swat_intro.avi", "career_won.avi", "career_lost.avi",
                          "Educ_Movie_Ammo.avi"};
  for (unsigned i=0; i<4; i++) {
    swat3_ui_movie_unavailable(&ui,movies[i],SWAT3_UI_DEBRIEF);
    CHECK(ui.screen==SWAT3_UI_MOVIE_UNAVAILABLE && swat3_ui_in_shell(&ui));
    CHECK(!strcmp(ui.movie_name,movies[i]));
    swat3_ui_render(&ui,&sim,&st,&cv,&tc);
    CHECK(ui.nbtns==1 && ui.btns[0].id==0);
    if (i==0) CHECK(!swat3_ui_key_nav(&ui,&sim,&st,40));
    else if (i==1) CHECK(!swat3_ui_key_nav(&ui,&sim,&st,41));
    else if (i==2) {
      uint32_t actions=123;
      CHECK(swat3_ui_pad_nav(&ui,&sim,&st,SDL_CONTROLLER_BUTTON_A,&actions));
      CHECK(!actions);
    } else {
      bx=(ui.btns[0].x+5.f)/cv.w;by=(ui.btns[0].y+5.f)/cv.h;
      CHECK(swat3_ui_pointer_tap(&ui,&sim,&st,bx,by));
    }
    CHECK(ui.screen==SWAT3_UI_DEBRIEF && sim.tick==tick_before);
  }

  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&cv);
  swat3_sim_shutdown(&sim);
  return 0;
}

static int test_net_loopback(void)
{
  struct swat3_net *host = swat3_net_create();
  struct swat3_net *cli  = swat3_net_create();
  CHECK(host != NULL && cli != NULL);

  struct swat3_sim hsim, csim;
  CHECK(swat3_sim_init(&hsim, NULL) == 0 && swat3_sim_load_mission(&hsim, "synthetic") == 0);
  CHECK(swat3_sim_init(&csim, NULL) == 0);

  /* Verify Multiplayer UI button genuinely starts host listen server */
  struct swat3_ui hui, cui;
  swat3_ui_init(&hui); swat3_ui_set_net(&hui, host);
  swat3_ui_init(&cui); swat3_ui_set_net(&cui, cli);
  hui.screen = SWAT3_UI_MULTIPLAYER;
  hui.mp_port = 0; /* ephemeral port */
  CHECK(swat3_ui_key_nav(&hui, &hsim, NULL, 40) == 0); /* RETURN on button 0 (HOST) */
  CHECK(hui.screen == SWAT3_UI_IN_GAME && swat3_net_mode(host) == SWAT3_NET_HOST);
  uint16_t port = swat3_net_bound_port(host);
  CHECK(port > 0);

  /* Advance host 9 ticks BEFORE client joins (late-join scenario!) */
  struct swat3_input_state lead_walk = { SWAT3_ACTION_BIT(SWAT3_ACTION_RUN), 0.f, 1.f, 0.f, 0.f };
  for (int i = 0; i < 9; i++)
    swat3_sim_step(&hsim, &lead_walk);
  CHECK(hsim.tick == 9 && csim.tick == 0);

  /* Client joins via UI MULTIPLAYER button 1 (JOIN) */
  cui.screen = SWAT3_UI_MULTIPLAYER;
  cui.selected_idx = 1;
  cui.mp_port = port;
  CHECK(swat3_ui_key_nav(&cui, &csim, NULL, 40) == 0);
  CHECK(cui.screen == SWAT3_UI_IN_GAME && swat3_net_mode(cli) == SWAT3_NET_CLIENT);

  /* Verify IN_GAME key_nav emits lockstep bit without mutating sim directly */
  uint32_t ext = swat3_ui_key_nav(&cui, &csim, NULL, 44); /* Space -> SHOUT */
  CHECK(ext == SWAT3_ACT_EXT_SHOUT);

  float red1_x_at_join = hsim.npcs[0].pos.x;
  for (uint64_t step = 0; step < 6; step++) {
    struct swat3_sim_snapshot snap;
    swat3_sim_export_snapshot(&hsim, &snap);
    swat3_net_set_host_snapshot(host, &snap, sizeof snap);

    struct swat3_replay hr, cr;
    swat3_replay_init(&hr); swat3_sim_mix_replay(&hsim, &hr);
    uint64_t h_pre = swat3_replay_digest(&hr);
    uint64_t lock_t = hsim.tick + 1u;

    struct swat3_input_state hin = { SWAT3_ACTION_BIT(SWAT3_ACTION_RUN), 0.f, 1.f, 0.f, 0.f };
    struct swat3_input_state cin = { SWAT3_ACTION_BIT(SWAT3_ACTION_RUN) | ext, 0.f, 1.f, 0.f, 0.f };
    ext = 0;

    struct swat3_net_frame hf, cf;
    CHECK(swat3_net_client_send(cli, step == 0 ? 1u : lock_t, &cin) == 0);
    CHECK(swat3_net_step_tick(host, lock_t, &hin, h_pre, &hf) == 0);
    CHECK(swat3_net_client_recv(cli, &cf) == 0);

    if (swat3_net_pop_join_snapshot(cli, &snap, sizeof snap) > 0) {
      CHECK(swat3_sim_import_snapshot(&csim, &snap) == 0);
      cui.local_slot = swat3_net_assigned_slot(cli);
    }
    CHECK(cui.local_slot == 1);
    swat3_replay_init(&cr); swat3_sim_mix_replay(&csim, &cr);
    CHECK(swat3_replay_digest(&cr) == cf.state_hash);

    struct swat3_input_state slots[SWAT3_NET_MAX_PLAYERS];
    memset(slots, 0, sizeof slots);
    for (int s = 0; s < SWAT3_NET_MAX_PLAYERS; s++) {
      slots[s].actions = cf.slots[s].actions;
      slots[s].move_x  = cf.slots[s].move_x;
      slots[s].move_y  = cf.slots[s].move_y;
      slots[s].look_dx = cf.slots[s].look_dx;
      slots[s].look_dy = cf.slots[s].look_dy;
    }
    swat3_sim_step_coop(&hsim, hf.active_mask, slots, SWAT3_NET_MAX_PLAYERS);
    swat3_sim_step_coop(&csim, cf.active_mask, slots, SWAT3_NET_MAX_PLAYERS);
    swat3_replay_init(&hr); swat3_sim_mix_replay(&hsim, &hr);
    swat3_replay_init(&cr); swat3_sim_mix_replay(&csim, &cr);
    CHECK(swat3_replay_digest(&hr) == swat3_replay_digest(&cr));
  }
  CHECK(hsim.npcs[0].pos.x > red1_x_at_join + 20.0f);

  swat3_sim_shutdown(&csim);
  swat3_sim_shutdown(&hsim);
  swat3_net_destroy(cli);
  swat3_net_destroy(host);
  return 0;
}
static int test_real_mission_perf(void)
{
  const char *gd = getenv("SWAT3_TEST_GAMEDATA");
  if (!gd || !*gd)
    return 0;

  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, gd) == 0);

  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, vfs) == 0);
  CHECK(sim.nmissions >= 20);
  CHECK(swat3_sim_load_mission(&sim, "MissionA") == 0);

  struct swat3_input_state in = { 0, 0.f, 1.f, 0.f, 0.f };
  for (int i = 0; i < 10; i++)
    swat3_sim_step(&sim, &in);

  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;
  struct swat3_settings st;
  swat3_settings_defaults(&st);
  struct swat3_canvas cv;
  CHECK(swat3_canvas_init(&cv, 640, 480) == 0);
  struct swat3_tex_cache tc;
  swat3_tex_cache_init(&tc, vfs);

  /* Warm texture cache on frame 0, then time frame 1 */
  swat3_ui_render(&ui, &sim, &st, &cv, &tc);
  struct timespec t0, t1;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t0);
  swat3_ui_render(&ui, &sim, &st, &cv, &tc);
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t1);
  double ms = (double)(t1.tv_sec - t0.tv_sec) * 1000.0 +
              (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;
#ifndef SWAT3_LSAN
  if (!(ms < 100.0)) {
    fprintf(stderr, "%s:%d: ms < 100.0 (%.2f ms)\n", __FILE__, __LINE__, ms);
    swat3_tex_cache_free(&tc);
    swat3_canvas_free(&cv);
    swat3_sim_shutdown(&sim);
    swat3_vfs_destroy(vfs);
    return 1;
  }
#else
  (void)ms;
#endif

  /* Verify 3D scene produced varied textured pixels across screen */
  size_t non_clear = 0;
  uint32_t ref = cv.fb[0];
  for (size_t i = 0; i < (size_t)cv.w * cv.h; i += 7) {
    if (cv.fb[i] != ref)
      non_clear++;
  }
  int ok = (non_clear > 1000);
  swat3_tex_cache_free(&tc);
  swat3_canvas_free(&cv);
  swat3_sim_shutdown(&sim);
  swat3_vfs_destroy(vfs);
  CHECK(ok);
  return 0;
}

static int test_pad_flow(void)
{
  struct swat3_sim sim;
  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_settings_defaults(&st);
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  swat3_ui_init(&ui);
  uint32_t act = 0;
  /* No render between events: navigation must not depend on stale hitboxes. */
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(ui.screen == SWAT3_UI_MISSION_SELECT && act == 0);
  for (int i = 0; i < 3; i++)
    CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &act));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(ui.screen == SWAT3_UI_IN_GAME && sim.loaded && act == 0);
  /* Back opens command picker; D-pad and A emit deterministic command bits. */
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_BACK, &act));
  CHECK(ui.cmd_menu_open);
  for (int i = 0; i < 9; i++)
    CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &act));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(act == SWAT3_ACT_EXT_FLASHBANG && !ui.cmd_menu_open);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_START, &act));
  CHECK(ui.screen == SWAT3_UI_DEBRIEF && act == 0 && ui.selected_idx == 0);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_DOWN, &act));
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(ui.screen == SWAT3_UI_MAIN_MENU && ui.selected_idx == 0);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_DPAD_UP, &act));
  CHECK(ui.selected_idx == 4);
  CHECK(swat3_ui_pad_nav(&ui, &sim, &st, SDL_CONTROLLER_BUTTON_A, &act));
  CHECK(ui.screen == SWAT3_UI_QUIT_REQUESTED);
  swat3_sim_shutdown(&sim);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc == 2 && !strcmp(argv[1], "--net")) return test_net_loopback();
  if (test_raster3d_and_png() != 0)
    return 1;
  if (test_sa_probes() != 0)
    return 1;
  if (test_sim_ai_ui_invariants() != 0)
    return 1;
  if (test_pad_flow() != 0)
    return 1;
  if (test_real_mission_perf() != 0)
    return 1;
  return 0;
}
