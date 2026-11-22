/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_con_trace: PAR-D26 Console.con -> Pcontrol.con, debug.con and 12
 * edit_*.con EPrompt reference trace + public +~ console & -PRTSCN hook. */
#include <SDL2/SDL_scancode.h>
#include <SDL2/SDL_stdinc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/replay.h"
#include "core/settings.h"
#include "fmt/shell.h"
#include "input/input.h"
#include "render/raster3d.h"
#include "sim/sim.h"
#include "ui/console.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

#define CHECK(c) do { \
  if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
    return 1; \
  } \
} while (0)

static uint64_t sim_digest(const struct swat3_sim *s)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(s, &r);
  return swat3_replay_digest(&r);
}

static int ci_eq_n(const char *a, const char *b, size_t n)
{
  for (size_t i = 0; i < n; i++) {
    unsigned char ca = (unsigned char)a[i];
    unsigned char cb = (unsigned char)b[i];
    if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
    if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
    if (ca != cb)
      return 0;
  }
  return 1;
}

static int ci_contains_n(const char *hay, size_t hay_len, const char *needle)
{
  if (!hay || !needle || !*needle)
    return 0;
  size_t nlen = strlen(needle);
  if (hay_len < nlen)
    return 0;
  for (size_t i = 0; i + nlen <= hay_len; i++) {
    if (ci_eq_n(hay + i, needle, nlen))
      return 1;
  }
  return 0;
}

static int ci_contains(const char *hay, const char *needle)
{
  return hay ? ci_contains_n(hay, strlen(hay), needle) : 0;
}

static int script_references(const struct swat3_con_script *sc, const char *needle)
{
  for (size_t i = 0; i < sc->ndirectives; i++) {
    const struct swat3_con_directive *d = &sc->directives[i];
    if (ci_contains(d->arg, needle)) return 1;
    if (ci_contains(d->id, needle)) return 1;
    if (ci_contains(d->value, needle)) return 1;
  }
  return 0;
}

static int test_public_console_and_prtscrn(void)
{
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, NULL) == 0);
  struct swat3_settings s;
  swat3_settings_defaults(&s);
  struct swat3_ui ui;
  swat3_ui_init(&ui);
  ui.screen = SWAT3_UI_IN_GAME;

  const uint64_t before = sim_digest(&sim);

  /* Key-down on PRINTSCREEN must NOT trigger (-PRTSCN is release-edge only) */
  char shot[64] = "";
  CHECK(swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_PRINTSCREEN) == 0u);
  CHECK(swat3_ui_consume_screenshot(&ui, shot, sizeof shot) == 0);

  /* Key-release (-PRTSCN) queues PNG filename */
  CHECK(swat3_ui_key_up(&ui, &s, SDL_SCANCODE_PRINTSCREEN) == 1);
  CHECK(swat3_ui_consume_screenshot(&ui, shot, sizeof shot) == 1);
  CHECK(strcmp(shot, "swat3shot_0001.png") == 0);
  CHECK(swat3_ui_consume_screenshot(&ui, shot, sizeof shot) == 0);

  /* +~ opens console and suppresses the trailing grave character */
  CHECK(ui.console.open == 0 && swat3_ui_accepts_text(&ui) == 0);
  CHECK(swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_GRAVE) == 0u);
  CHECK(ui.console.open == 1 && swat3_ui_accepts_text(&ui) == 1);
  CHECK(swat3_ui_text_input(&ui, "`") == 1);
  CHECK(ui.console.input_len == 0);

  /* Typing + RETURN executes public commands without mutating sim */
  CHECK(swat3_ui_text_input(&ui, "screenshot") == 1);
  CHECK(strcmp(ui.console.input, "screenshot") == 0);
  CHECK(swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_RETURN) == 0u);
  CHECK(swat3_ui_consume_screenshot(&ui, shot, sizeof shot) == 1);
  CHECK(strcmp(shot, "swat3shot_0002.png") == 0);

  CHECK(swat3_console_submit(&ui.console, &sim, &s, "status") == 0);
  CHECK(swat3_console_submit(&ui.console, &sim, &s, "help") == 0);
  CHECK(ui.console.nlines >= 2);

  /* Rendered console overlay alters framebuffer pixels */
  struct swat3_canvas c;
  CHECK(swat3_canvas_init(&c, 800, 600) == 0);
  uint32_t *closed_fb = malloc(800u * 600u * sizeof *closed_fb);
  CHECK(closed_fb != NULL);
  ui.console.open = 0;
  swat3_ui_render(&ui, &sim, &s, &c, NULL);
  memcpy(closed_fb, c.fb, 800u * 600u * sizeof *closed_fb);
  ui.console.open = 1;
  swat3_ui_render(&ui, &sim, &s, &c, NULL);
  CHECK(memcmp(closed_fb, c.fb, 800u * 600u * sizeof *closed_fb) != 0);

  /* Closing via ESC + ensuring sim digest invariance */
  CHECK(swat3_ui_key_nav(&ui, &sim, &s, SDL_SCANCODE_ESCAPE) == 0u);
  CHECK(ui.console.open == 0);
  CHECK(sim_digest(&sim) == before);

  free(closed_fb);
  swat3_canvas_free(&c);
  swat3_sim_shutdown(&sim);
  return 0;
}

static int run_owner(void)
{
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  if (!root || !*root) {
    printf("SKIP con_trace_owner: SWAT3_TEST_GAMEDATA not set\n");
    return 77;
  }
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, root) == 0);

  static const char *const k_con_files[86] = {
    "Console.con", "Deathmatch.con", "Keymap_misc.con", "Keymap_move.con",
    "Keymap_weapons.con", "LanConnect.con", "LanLobby.con", "LanLogin.con",
    "LanOpsGear.con", "LanOpsGear2.con", "LanOpsMap.con", "LanOpsOps.con",
    "LanPassword.con", "MCLogin.con", "MCOpsGear.con", "MCOpsGear2.con",
    "MCOpsMap.con", "MCOpsOps.con", "NewCareer.con", "Options.con",
    "Pcontrol.con", "RestoreCareer.con", "careerdebrief.con", "careerdebrief_e1.con",
    "careerdebrief_e2.con", "careerdebrief_sp.con", "careerdebrief_sp_e1.con",
    "careerdebrief_sp_e2.con", "careerdebrief_sp_squad.con", "careerdebrief_squad.con",
    "careerlost.con", "careerwon.con", "confdelofficer.con", "coopdebrief.con",
    "coopdebrief_e1.con", "coopdebrief_e2.con", "createcustom.con", "custom_chat1.con",
    "custom_chat2.con", "custom_chat3.con", "deathmatchdebrief.con", "debug.con",
    "edit_button_props.con", "edit_confexit.con", "edit_container_props.con",
    "edit_edittext_props.con", "edit_newctrl.con", "edit_progress_props.con",
    "edit_pulldownmenu_props.con", "edit_semaphorebutton_props.con",
    "edit_sprite_props.con", "edit_text_props.con", "edit_textbutton_props.con",
    "edit_togglebutton_props.con", "editofficer.con", "gameinfo.con",
    "lancareer.con", "lancreatecareer.con", "lancreategame.con", "lanopschat.con",
    "lmsdebrief.con", "mp_loading.con", "newofficer.con", "teamdeathmatchdebrief.con",
    "teamdeathmatchdebrief1.con", "teamdeathmatchdebrief2.con", "woncallup.con",
    "woncareer.con", "wonchathost.con", "wonchatplayer.con", "wonchatstatus.con",
    "wonchgpassstatus.con", "woncomm.con", "woncreatecareer.con", "woncreategame.con",
    "woncreategamestatus.con", "woncreaterm.con", "wondownload.con", "wonhq.con",
    "wonjoingamestatus.con", "wonlogin.con", "wonloginstatus.con", "wonofficer.con",
    "wonpassword.con", "wonpickserver.con", "wonroompassword.con"
  };

  static const struct { const char *file; const char *id; size_t ctrls; } edit_specs[12] = {
    { "SWATDATA/ConFiles/edit_button_props.con",          "edit_button_props",          19u },
    { "SWATDATA/ConFiles/edit_confexit.con",              "edit_confexit",               5u },
    { "SWATDATA/ConFiles/edit_container_props.con",       "edit_container_props",        7u },
    { "SWATDATA/ConFiles/edit_edittext_props.con",        "edit_edittext_props",         7u },
    { "SWATDATA/ConFiles/edit_newctrl.con",               "edit_newctrl",               11u },
    { "SWATDATA/ConFiles/edit_progress_props.con",        "edit_text_props",             9u },
    { "SWATDATA/ConFiles/edit_pulldownmenu_props.con",    "edit_pulldownmenu_props",    11u },
    { "SWATDATA/ConFiles/edit_semaphorebutton_props.con", "edit_semaphorebutton_props",  9u },
    { "SWATDATA/ConFiles/edit_sprite_props.con",          "edit_sprite_props",          14u },
    { "SWATDATA/ConFiles/edit_text_props.con",            "edit_text_props",            15u },
    { "SWATDATA/ConFiles/edit_textbutton_props.con",      "edit_textbutton_props",       9u },
    { "SWATDATA/ConFiles/edit_togglebutton_props.con",    "edit_togglebutton_props",     7u }
  };

  /* Confirm 0 inbound references across all 85 ConFiles + lmsdebrief.con */
  for (size_t i = 0; i < 86u; i++) {
    char vpath[96];
    if (strcmp(k_con_files[i], "lmsdebrief.con") == 0)
      snprintf(vpath, sizeof vpath, "lmsdebrief.con");
    else
      snprintf(vpath, sizeof vpath, "SWATDATA/ConFiles/%s", k_con_files[i]);
    uint8_t *buf = NULL;
    size_t len = 0;
    CHECK(swat3_vfs_slurp(vfs, vpath, &buf, &len) == 0);
    struct swat3_con_script sc;
    CHECK(swat3_fmt_parse_con((const char *)buf, len, &sc, NULL) == 0);
    CHECK(!script_references(&sc, "debug.con"));
    for (size_t j = 0; j < sc.ndirectives; j++) {
      if (sc.directives[j].kind == SWAT3_CON_RUN) {
        CHECK(!ci_contains(sc.directives[j].arg, "debug"));
        CHECK(!ci_contains(sc.directives[j].arg, "edit_"));
      }
    }
    const int is_edit_file = !strncmp(k_con_files[i], "edit_", 5);
    if (!is_edit_file) {
      for (size_t e = 0; e < 12; e++) {
        CHECK(!script_references(&sc, edit_specs[e].file + 18)); /* edit_*.con */
        CHECK(!script_references(&sc, edit_specs[e].id));
      }
    }
    swat3_fmt_free_con(&sc);
    free(buf);
  }

  /* Confirm 0 inbound references in MENU.DAT */
  uint8_t *mbuf = NULL;
  size_t mlen = 0;
  CHECK(swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/MENU.DAT", &mbuf, &mlen) == 0);
  CHECK(!ci_contains_n((const char *)mbuf, mlen, "debug.con"));
  for (size_t e = 0; e < 12; e++) {
    CHECK(!ci_contains_n((const char *)mbuf, mlen, edit_specs[e].file + 18));
    CHECK(!ci_contains_n((const char *)mbuf, mlen, edit_specs[e].id));
  }
  free(mbuf);

  /* Verify debug.con (8 mapkeys, 0 controls) */
  uint8_t *buf = NULL;
  size_t len = 0;
  CHECK(swat3_vfs_slurp(vfs, "SWATDATA/ConFiles/debug.con", &buf, &len) == 0);
  struct swat3_con_script dbg;
  CHECK(swat3_fmt_parse_con((const char *)buf, len, &dbg, NULL) == 0);
  free(buf);
  size_t dbg_map = 0, dbg_ctrl = 0;
  for (size_t i = 0; i < dbg.ndirectives; i++) {
    if (dbg.directives[i].kind == SWAT3_CON_MAPKEY) dbg_map++;
    else if (dbg.directives[i].kind == SWAT3_CON_CONTROL) dbg_ctrl++;
  }
  CHECK(dbg_map == 8u && dbg_ctrl == 0u);
  swat3_fmt_free_con(&dbg);

  /* Verify all 12 edit_*.con are EPrompt with 0 mapkeys and exact control counts */
  for (size_t e = 0; e < 12; e++) {
    CHECK(swat3_vfs_slurp(vfs, edit_specs[e].file, &buf, &len) == 0);
    struct swat3_con_script sc;
    CHECK(swat3_fmt_parse_con((const char *)buf, len, &sc, NULL) == 0);
    free(buf);
    size_t nprompt = 0, nctrl = 0, nmap = 0;
    for (size_t i = 0; i < sc.ndirectives; i++) {
      if (sc.directives[i].kind == SWAT3_CON_PROMPT) {
        nprompt++;
        CHECK(sc.directives[i].arg && !SDL_strcasecmp(sc.directives[i].arg, "EPrompt"));
        CHECK(sc.directives[i].id && !SDL_strcasecmp(sc.directives[i].id, edit_specs[e].id));
      } else if (sc.directives[i].kind == SWAT3_CON_CONTROL) {
        nctrl++;
      } else if (sc.directives[i].kind == SWAT3_CON_MAPKEY) {
        nmap++;
      }
    }
    CHECK(nprompt == 1u && nctrl == edit_specs[e].ctrls && nmap == 0u);
    swat3_fmt_free_con(&sc);
  }

  /* Verify Console.con has +~ showconsole & -PRTSCN screenshot in Pcontrol.con */
  CHECK(swat3_vfs_slurp(vfs, "SWATDATA/ConFiles/Pcontrol.con", &buf, &len) == 0);
  struct swat3_pcontrol_table pc;
  CHECK(swat3_input_parse_pcontrol_con((const char *)buf, len, &pc) == 0);
  free(buf);
  int saw_console = 0, saw_shot = 0;
  for (size_t i = 0; i < pc.count; i++) {
    if (pc.entries[i].sdl_scancode == SDL_SCANCODE_GRAVE &&
        !SDL_strcasecmp(pc.entries[i].command, "showconsole"))
      saw_console = 1;
    if (pc.entries[i].sdl_scancode == SDL_SCANCODE_PRINTSCREEN &&
        pc.entries[i].is_release &&
        !SDL_strcasecmp(pc.entries[i].command, "screenshot"))
      saw_shot = 1;
  }
  CHECK(pc.count == 81u && saw_console && saw_shot);

  /* Run public console against live owner VFS while keeping sim deterministic */
  struct swat3_sim sim;
  CHECK(swat3_sim_init(&sim, vfs) == 0);
  struct swat3_settings s;
  swat3_settings_defaults(&s);
  struct swat3_console con;
  swat3_console_init(&con);
  const uint64_t before = sim_digest(&sim);
  CHECK(swat3_console_submit(&con, &sim, &s, "run pcontrol.con") == 0);
  CHECK(swat3_console_submit(&con, &sim, &s, "run debug.con") == 0);
  CHECK(swat3_console_submit(&con, &sim, &s, "run edit_button_props.con") == 0);
  CHECK(con.nlines >= 4 && strstr(con.lines[con.nlines - 1], "D-006"));
  CHECK(sim_digest(&sim) == before);

  swat3_sim_shutdown(&sim);
  swat3_vfs_destroy(vfs);
  printf("con_trace_owner: Console->Pcontrol=81 (+~ / -PRTSCN), debug=8, 12 edit_* EPrompt (0 inbound refs) OK\n");
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && !strcmp(argv[1], "--owner"))
    return run_owner();
  CHECK(!test_public_console_and_prtscrn());
  return 0;
}
