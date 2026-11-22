/* SPDX-License-Identifier: GPL-3.0-or-later */
/* console: POD overlay console implementation; never mutates swat3_sim. */
#include "ui/console.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fmt/shell.h"
#include "input/input.h"
#include "render/raster3d.h"
#include "sim/sim.h"
#include "vfs/vfs.h"

static char con_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int con_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (con_lo(*a) != con_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int con_iprefix(const char *s, const char *pfx)
{
  while (*pfx) {
    if (!*s || con_lo(*s) != con_lo(*pfx))
      return 0;
    s++;
    pfx++;
  }
  return *s == '\0' || isspace((unsigned char)*s);
}

void swat3_console_init(struct swat3_console *con)
{
  if (!con)
    return;
  memset(con, 0, sizeof *con);
}

void swat3_console_print(struct swat3_console *con, const char *line)
{
  if (!con || !line)
    return;
  if (con->nlines == SWAT3_CONSOLE_LINES) {
    for (uint8_t i = 1; i < SWAT3_CONSOLE_LINES; i++)
      memcpy(con->lines[i - 1], con->lines[i], SWAT3_CONSOLE_LINE_CAP);
    con->nlines = SWAT3_CONSOLE_LINES - 1u;
  }
  snprintf(con->lines[con->nlines], SWAT3_CONSOLE_LINE_CAP, "%s", line);
  con->nlines++;
}

void swat3_console_toggle(struct swat3_console *con)
{
  if (!con)
    return;
  con->open = (uint8_t)!con->open;
  con->suppress_next_grave = con->open;
  if (con->open && con->nlines == 0)
    swat3_console_print(con, "Console (+~). Commands: help clear status screenshot showconsole mapkey run");
}

void swat3_console_backspace(struct swat3_console *con)
{
  if (!con || con->input_len == 0)
    return;
  con->input[--con->input_len] = '\0';
}

void swat3_console_text_input(struct swat3_console *con, const char *utf8_text)
{
  if (!con || !utf8_text)
    return;
  if (con->suppress_next_grave) {
    con->suppress_next_grave = 0;
    if ((utf8_text[0] == '`' || utf8_text[0] == '~') && utf8_text[1] == '\0')
      return;
  }
  for (const char *p = utf8_text; *p; p++) {
    unsigned char ch = (unsigned char)*p;
    if (ch < 32u || ch > 126u)
      continue;
    if ((size_t)con->input_len + 1u >= SWAT3_CONSOLE_INPUT_CAP)
      break;
    con->input[con->input_len++] = (char)ch;
    con->input[con->input_len] = '\0';
  }
}

static void inspect_con_buffer(struct swat3_console *con, const char *label,
                               const char *buf, size_t len)
{
  struct swat3_con_script sc;
  if (swat3_fmt_parse_con(buf, len, &sc, NULL) != 0) {
    char msg[SWAT3_CONSOLE_LINE_CAP];
    snprintf(msg, sizeof msg, "run %.48s: parse error", label);
    swat3_console_print(con, msg);
    return;
  }
  size_t nmap = 0, nrun = 0, nprompt = 0, nctrl = 0;
  int has_eprompt = 0, has_debug = 0;
  for (size_t i = 0; i < sc.ndirectives; i++) {
    const struct swat3_con_directive *d = &sc.directives[i];
    if (d->kind == SWAT3_CON_MAPKEY) {
      nmap++;
      if (d->value && (strstr(d->value, "god") || strstr(d->value, "debug") ||
                       strstr(d->value, "clip") || strstr(d->value, "win")))
        has_debug = 1;
    } else if (d->kind == SWAT3_CON_RUN) {
      nrun++;
    } else if (d->kind == SWAT3_CON_CONTROL) {
      nctrl++;
    } else if (d->kind == SWAT3_CON_PROMPT) {
      nprompt++;
      if (d->arg && con_ieq(d->arg, "EPrompt"))
        has_eprompt = 1;
    }
  }
  char msg[SWAT3_CONSOLE_LINE_CAP];
  if (has_eprompt) {
    snprintf(msg, sizeof msg, "[D-006] %.32s EPrompt (%zu ctrls): editor out of scope",
             label, nctrl);
    swat3_console_print(con, msg);
  } else {
    snprintf(msg, sizeof msg, "run %.36s: %zu mapkey, %zu run, %zu ctrl",
             label, nmap, nrun, nctrl);
    swat3_console_print(con, msg);
    if (has_debug || nprompt == 0) {
      if (con_ieq(label, "debug.con") || (has_debug && nmap > 0))
        swat3_console_print(con, "[D-006/D-009] debug cheats ignored to keep replay deterministic");
    }
  }
  swat3_fmt_free_con(&sc);
}

int swat3_console_submit(struct swat3_console *con,
                         const struct swat3_sim *sim,
                         struct swat3_settings *settings,
                         const char *line_override)
{
  if (!con)
    return -1;
  char raw[SWAT3_CONSOLE_INPUT_CAP];
  if (line_override) {
    snprintf(raw, sizeof raw, "%s", line_override);
  } else {
    snprintf(raw, sizeof raw, "%s", con->input);
    con->input_len = 0;
    con->input[0] = '\0';
  }
  const char *p = raw;
  while (*p && isspace((unsigned char)*p))
    p++;
  if (!*p)
    return 0;

  {
    char echo[SWAT3_CONSOLE_LINE_CAP];
    snprintf(echo, sizeof echo, "> %.90s", p);
    swat3_console_print(con, echo);
  }

  if (con_ieq(p, "help")) {
    swat3_console_print(con, "help clear status screenshot showconsole mapkey run <file.con>");
    return 0;
  }
  if (con_ieq(p, "clear")) {
    con->nlines = 0;
    return 0;
  }
  if (con_ieq(p, "showconsole")) {
    swat3_console_toggle(con);
    return 0;
  }
  if (con_ieq(p, "screenshot")) {
    con->screenshot_requested = 1;
    swat3_console_print(con, "Screenshot queued (-PRTSCN / PNG on next frame)");
    return 0;
  }
  if (con_ieq(p, "status")) {
    const char *map = (sim && sim->loaded == 1 && sim->current_mission < sim->nmissions)
                      ? sim->missions[sim->current_mission].map_name : "none";
    char msg[SWAT3_CONSOLE_LINE_CAP];
    snprintf(msg, sizeof msg, "map=%.28s tick=%llu res=%dx%d hud=%s",
             map, (unsigned long long)(sim ? sim->tick : 0u),
             settings ? settings->window_w : 0,
             settings ? settings->window_h : 0,
             (sim && sim->hud_cat) ? "UI*.dat" : "synthetic");
    swat3_console_print(con, msg);
    return 0;
  }
  if (con_iprefix(p, "mapkey")) {
    const char *arg = p + 6;
    while (*arg && isspace((unsigned char)*arg))
      arg++;
    if (!*arg) {
      swat3_console_print(con, "mapkey: Console.con->Pcontrol.con (+~ showconsole, -PRTSCN screenshot)");
      return 0;
    }
    char line_buf[192];
    snprintf(line_buf, sizeof line_buf,
             "# These can be set by player in keyboard mapping\n%s\n", p);
    struct swat3_pcontrol_table pc;
    if (swat3_input_parse_pcontrol_con(line_buf, strlen(line_buf), &pc) == 0) {
      if (settings)
        swat3_input_apply_pcontrol_defaults(settings, &pc);
      swat3_console_print(con, "mapkey: applied modifiable binding");
    } else {
      swat3_console_print(con, "mapkey: invalid syntax (expected mapkey +KEY \"action\")");
    }
    return 0;
  }
  if (con_iprefix(p, "run")) {
    const char *arg = p + 3;
    while (*arg && isspace((unsigned char)*arg))
      arg++;
    if (!*arg) {
      swat3_console_print(con, "Usage: run <script.con>");
      return 0;
    }
    if (!sim || !sim->vfs) {
      swat3_console_print(con, "run: VFS not loaded");
      return 0;
    }
    uint8_t *buf = NULL;
    size_t len = 0;
    char vpath[128];
    snprintf(vpath, sizeof vpath, "SWATDATA/ConFiles/%.80s", arg);
    if (swat3_vfs_slurp(sim->vfs, arg, &buf, &len) != 0 &&
        swat3_vfs_slurp(sim->vfs, vpath, &buf, &len) != 0 &&
        swat3_vfs_slurp_basename(sim->vfs, arg, &buf, &len) != 0) {
      char msg[SWAT3_CONSOLE_LINE_CAP];
      snprintf(msg, sizeof msg, "run: missing script '%.60s'", arg);
      swat3_console_print(con, msg);
      return 0;
    }
    inspect_con_buffer(con, arg, (const char *)buf, len);
    free(buf);
    return 0;
  }

  swat3_console_print(con, "Unknown command. Type 'help'.");
  return 0;
}

void swat3_console_render(const struct swat3_console *con, struct swat3_canvas *c)
{
  if (!con || !con->open || !c || !c->fb || c->w < 64 || c->h < 64)
    return;
  int sc = (c->w >= 1360) ? 2 : 1;
  int w = (int)c->w - 20 * sc;
  int h = (int)c->h / 2;
  if (h < 120 * sc) h = (int)c->h - 16 * sc;
  if (h > (int)c->h - 16 * sc) h = (int)c->h - 16 * sc;
  int x = 10 * sc, y = 8 * sc;
  swat3_canvas_fill_rect(c, x, y, w, h, 0x06101ee0u);
  swat3_canvas_stroke_rect(c, x, y, w, h, 0xf2c94cffu);
  swat3_canvas_draw_text(c, x + 6 * sc, y + 5 * sc, sc, 0xf2c94cffu,
                         "SWAT3 CONSOLE (+~ TO CLOSE | -PRTSCN SCREENSHOT)");
  int ly = y + 18 * sc;
  for (uint8_t i = 0; i < con->nlines && ly + 18 * sc < y + h; i++) {
    swat3_canvas_draw_text(c, x + 6 * sc, ly, sc, 0xd6e8f8ffu, con->lines[i]);
    ly += 10 * sc;
  }
  char prompt[SWAT3_CONSOLE_INPUT_CAP + 4];
  snprintf(prompt, sizeof prompt, "> %s_", con->input);
  swat3_canvas_draw_text(c, x + 6 * sc, y + h - 12 * sc, sc, 0x6fcf97ffu, prompt);
}
