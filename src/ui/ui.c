/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ui: SWAT 3 Shell screens, Tactical 3D HUD + Element Command Tree, and
 * strict menus-only touch enforcement (D-004). */
#include "ui/ui.h"
#include "core/loop.h"
#include <SDL2/SDL_gamecontroller.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *swat3_ui_component(void)
{
  return "ui";
}

void swat3_ui_init(struct swat3_ui *ui)
{
  if (!ui)
    return;
  memset(ui, 0, sizeof *ui);
  ui->screen = SWAT3_UI_MAIN_MENU;
  ui->roster_return = SWAT3_UI_ARMORY;
  ui->chosen_primary = SWAT3_NO_WEAPON;
  ui->chosen_sidearm = SWAT3_NO_WEAPON;
  ui->chosen_roe = SWAT3_ROE_STEALTH;
  ui->cmd_menu_open = 0;
  snprintf(ui->mp_ip, sizeof ui->mp_ip, "127.0.0.1");
  ui->mp_port = 27960;
  snprintf(ui->mp_status, sizeof ui->mp_status,
           "Self-hosted listen/join ready (TCP :27960 / LAN UDP :27963)");
}

static char ui_lo(char ch)
{
  return (ch >= 'A' && ch <= 'Z') ? (char)(ch + ('a' - 'A')) : ch;
}

static int ui_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (ui_lo(*a) != ui_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static void format_face_bmp(const char *mugshot, char *out, size_t cap)
{
  if (!out || cap == 0)
    return;
  if (!mugshot || !*mugshot || ui_ieq(mugshot, "default")) {
    snprintf(out, cap, "FACE01.BMP");
    return;
  }
  if (strchr(mugshot, '.')) {
    snprintf(out, cap, "%s", mugshot);
    return;
  }
  size_t n = strlen(mugshot);
  if (n + 5 > cap) n = (cap > 5) ? (cap - 5) : 0;
  memcpy(out, mugshot, n);
  memcpy(out + n, ".bmp", 5);
}

static void armory_face_rect(int c_w, int c_h, int f,
                             int *fx, int *fy, int *fw, int *fh)
{
  int pad = 24;
  int y0 = c_h / 2 + 10;
  int fy0 = pad + 48;
  int max_fh = y0 - fy0 - 6;
  int h = (max_fh > 64) ? 64 : max_fh;
  if (h < 16) h = 16;
  int w = h * 50 / 64;
  int gap = (c_w >= 640) ? 8 : 4;
  int max_strip = c_w * 48 / 100 - pad - 14;
  if (max_strip > 0 && 4 * w + 3 * gap > max_strip) {
    w = (max_strip - 3 * gap) / 4;
    if (w < 12) w = 12;
  }
  *fx = pad + 14 + f * (w + gap);
  *fy = fy0;
  *fw = w;
  *fh = h;
}

static int officer_edit_max_years(const struct swat3_sim *sim, int officer_id)
{
  int mx = 40;
  if (sim && officer_id >= 1 && officer_id < SWAT3_ROSTER_COUNT) {
    int by = sim->roster.base_officers
           ? (int)sim->roster.base_officers[officer_id].years
           : (sim->roster.officers ? (int)sim->roster.officers[officer_id].years : 0);
    if (by > mx)
      mx = by;
  }
  return mx;
}

static void begin_edit_officer(struct swat3_ui *ui, const struct swat3_sim *sim,
                               int officer_id)
{
  ui->edit_officer_id = officer_id;
  ui->edit_field = 0;
  ui->edit_can_combine = 0;
  ui->edit_first[0] = '\0';
  ui->edit_last[0] = '\0';
  ui->edit_nick[0] = '\0';
  ui->edit_years = 0;
  ui->edit_race_idx = 0;
  if (!sim || !sim->roster.officers || officer_id < 1 || officer_id >= SWAT3_ROSTER_COUNT)
    return;
  const struct swat3_officer_def *o = &sim->roster.officers[officer_id];
  snprintf(ui->edit_first, sizeof ui->edit_first, "%s", o->first);
  snprintf(ui->edit_last, sizeof ui->edit_last, "%s", o->last);
  snprintf(ui->edit_nick, sizeof ui->edit_nick, "%s", o->nick);
  ui->edit_years = (int)o->years;
  size_t rcnt = 0;
  const char *const *races = swat3_roster_races(&rcnt);
  for (size_t i = 0; i < rcnt; i++) {
    if (ui_ieq(o->race, races[i])) {
      ui->edit_race_idx = (int)i;
      break;
    }
  }
}

static void edit_backspace(struct swat3_ui *ui)
{
  ui->edit_can_combine = 0;
  char *buf = (ui->edit_field == 1) ? ui->edit_first
            : (ui->edit_field == 2) ? ui->edit_nick : ui->edit_last;
  size_t len = strlen(buf);
  if (len > 0)
    buf[len - 1] = '\0';
}

static size_t decode_utf8_cp(const char *s, uint32_t *out_cp)
{
  const unsigned char *p = (const unsigned char *)s;
  if (p[0] < 0x80u) {
    *out_cp = p[0];
    return 1u;
  }
  if ((p[0] & 0xe0u) == 0xc0u && (p[1] & 0xc0u) == 0x80u) {
    uint32_t cp = ((uint32_t)(p[0] & 0x1fu) << 6) | (uint32_t)(p[1] & 0x3fu);
    if (cp >= 0x80u) {
      *out_cp = cp;
      return 2u;
    }
  } else if ((p[0] & 0xf0u) == 0xe0u &&
             (p[1] & 0xc0u) == 0x80u && (p[2] & 0xc0u) == 0x80u) {
    uint32_t cp = ((uint32_t)(p[0] & 0x0fu) << 12) |
                  ((uint32_t)(p[1] & 0x3fu) << 6) |
                  (uint32_t)(p[2] & 0x3fu);
    if (cp >= 0x800u && (cp < 0xd800u || cp > 0xdfffu)) {
      *out_cp = cp;
      return 3u;
    }
  } else if ((p[0] & 0xf8u) == 0xf0u && (p[1] & 0xc0u) == 0x80u &&
             (p[2] & 0xc0u) == 0x80u && (p[3] & 0xc0u) == 0x80u) {
    uint32_t cp = ((uint32_t)(p[0] & 0x07u) << 18) |
                  ((uint32_t)(p[1] & 0x3fu) << 12) |
                  ((uint32_t)(p[2] & 0x3fu) << 6) |
                  (uint32_t)(p[3] & 0x3fu);
    if (cp >= 0x10000u && cp <= 0x10ffffu) {
      *out_cp = cp;
      return 4u;
    }
  }
  *out_cp = 0xfffdu;
  return 1u;
}

static unsigned char compose_combining_cp1252(unsigned char prev, uint32_t mark)
{
  static const struct {
    uint16_t mark;
    unsigned char base;
    unsigned char composed;
  } rules[] = {
    { 0x0300u, 'A', 0xc0u }, { 0x0300u, 'E', 0xc8u }, { 0x0300u, 'I', 0xccu },
    { 0x0300u, 'O', 0xd2u }, { 0x0300u, 'U', 0xd9u },
    { 0x0300u, 'a', 0xe0u }, { 0x0300u, 'e', 0xe8u }, { 0x0300u, 'i', 0xecu },
    { 0x0300u, 'o', 0xf2u }, { 0x0300u, 'u', 0xf9u },
    { 0x0301u, 'A', 0xc1u }, { 0x0301u, 'E', 0xc9u }, { 0x0301u, 'I', 0xcdu },
    { 0x0301u, 'O', 0xd3u }, { 0x0301u, 'U', 0xdau }, { 0x0301u, 'Y', 0xddu },
    { 0x0301u, 'a', 0xe1u }, { 0x0301u, 'e', 0xe9u }, { 0x0301u, 'i', 0xedu },
    { 0x0301u, 'o', 0xf3u }, { 0x0301u, 'u', 0xfau }, { 0x0301u, 'y', 0xfdu },
    { 0x0302u, 'A', 0xc2u }, { 0x0302u, 'E', 0xcau }, { 0x0302u, 'I', 0xceu },
    { 0x0302u, 'O', 0xd4u }, { 0x0302u, 'U', 0xdbu },
    { 0x0302u, 'a', 0xe2u }, { 0x0302u, 'e', 0xeau }, { 0x0302u, 'i', 0xeeu },
    { 0x0302u, 'o', 0xf4u }, { 0x0302u, 'u', 0xfbu },
    { 0x0303u, 'A', 0xc3u }, { 0x0303u, 'N', 0xd1u }, { 0x0303u, 'O', 0xd5u },
    { 0x0303u, 'a', 0xe3u }, { 0x0303u, 'n', 0xf1u }, { 0x0303u, 'o', 0xf5u },
    { 0x0308u, 'A', 0xc4u }, { 0x0308u, 'E', 0xcbu }, { 0x0308u, 'I', 0xcfu },
    { 0x0308u, 'O', 0xd6u }, { 0x0308u, 'U', 0xdcu }, { 0x0308u, 'Y', 0x9fu },
    { 0x0308u, 'a', 0xe4u }, { 0x0308u, 'e', 0xebu }, { 0x0308u, 'i', 0xefu },
    { 0x0308u, 'o', 0xf6u }, { 0x0308u, 'u', 0xfcu }, { 0x0308u, 'y', 0xffu },
    { 0x030au, 'A', 0xc5u }, { 0x030au, 'a', 0xe5u },
    { 0x030cu, 'S', 0x8au }, { 0x030cu, 'Z', 0x8eu },
    { 0x030cu, 's', 0x9au }, { 0x030cu, 'z', 0x9eu },
    { 0x0327u, 'C', 0xc7u }, { 0x0327u, 'c', 0xe7u }
  };
  for (size_t i = 0; i < sizeof rules / sizeof rules[0]; i++) {
    if ((uint32_t)rules[i].mark == mark && rules[i].base == prev)
      return rules[i].composed;
  }
  return 0u;
}

static unsigned char codepoint_to_cp1252(uint32_t cp)
{
  if (cp >= 0x20u && cp <= 0x7eu)
    return (unsigned char)cp;
  if (cp == 0x00a0u)
    return ' ';
  if (cp == 0x00a1u || cp == 0x00bfu ||
      (cp >= 0x00c0u && cp <= 0x00d6u) ||
      (cp >= 0x00d8u && cp <= 0x00f6u) ||
      (cp >= 0x00f8u && cp <= 0x00ffu))
    return (unsigned char)cp;
  static const struct {
    uint32_t cp;
    unsigned char ch;
  } map[] = {
    { 0x0152u, 0x8cu }, { 0x0153u, 0x9cu }, { 0x0160u, 0x8au },
    { 0x0161u, 0x9au }, { 0x0178u, 0x9fu }, { 0x017du, 0x8eu },
    { 0x017eu, 0x9eu }, { 0x2018u, '\'' },  { 0x2019u, '\'' },
    { 0x201cu, '"' },   { 0x201du, '"' },   { 0x2013u, '-' },
    { 0x2014u, '-' },
    { 0x0106u, 'C' },   { 0x0107u, 'c' },   { 0x010cu, 'C' },
    { 0x010du, 'c' },   { 0x0110u, 'D' },   { 0x0111u, 'd' },
    { 0x011au, 'E' },   { 0x011bu, 'e' },   { 0x011eu, 'G' },
    { 0x011fu, 'g' },   { 0x0130u, 'I' },   { 0x0131u, 'i' },
    { 0x0141u, 'L' },   { 0x0142u, 'l' },   { 0x0143u, 'N' },
    { 0x0144u, 'n' },   { 0x0158u, 'R' },   { 0x0159u, 'r' },
    { 0x015au, 'S' },   { 0x015bu, 's' },   { 0x015eu, 'S' },
    { 0x015fu, 's' },   { 0x016eu, 'U' },   { 0x016fu, 'u' },
    { 0x0179u, 'Z' },   { 0x017au, 'z' },   { 0x017bu, 'Z' },
    { 0x017cu, 'z' }
  };
  for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
    if (map[i].cp == cp)
      return map[i].ch;
  }
  return 0u;
}

int swat3_ui_text_input(struct swat3_ui *ui, const char *utf8_text)
{
  if (!ui || ui->screen != SWAT3_UI_EDIT_OFFICER)
    return 0;
  if (!utf8_text || !*utf8_text)
    return 1;
  char *buf = (ui->edit_field == 1) ? ui->edit_first
            : (ui->edit_field == 2) ? ui->edit_nick : ui->edit_last;
  size_t max_len = (ui->edit_field == 2) ? 32u : 20u;
  size_t len = strlen(buf);
  const char *p = utf8_text;
  while (*p) {
    uint32_t cp = 0;
    p += decode_utf8_cp(p, &cp);
    if (cp >= 0x0300u && cp <= 0x036fu) {
      if (ui->edit_can_combine && len > 0) {
        unsigned char comp = compose_combining_cp1252((unsigned char)buf[len - 1], cp);
        if (comp)
          buf[len - 1] = (char)comp;
      }
      ui->edit_can_combine = 0;
      continue;
    }
    unsigned char ch = codepoint_to_cp1252(cp);
    if (ch && len < max_len) {
      buf[len++] = (char)ch;
      buf[len] = '\0';
      ui->edit_can_combine = 1;
    } else {
      ui->edit_can_combine = 0;
    }
  }
  return 1;
}

void swat3_ui_set_net(struct swat3_ui *ui, struct swat3_net *net) { if (ui) ui->net = net; }
int swat3_ui_in_shell(const struct swat3_ui *ui)
{
  if (!ui)
    return 1;
  return ui->screen != SWAT3_UI_IN_GAME;
}

static void add_btn(struct swat3_ui *ui, int id, int x, int y, int w, int h,
                    const char *label)
{
  if (ui->nbtns >= 16)
    return;
  struct swat3_ui_btn *b = &ui->btns[ui->nbtns++];
  b->id = id;
  b->x = x; b->y = y; b->w = w; b->h = h;
  snprintf(b->label, sizeof b->label, "%s", label);
}

static void draw_text_clipped(struct swat3_canvas *c, int x, int y, int sc,
                              uint32_t col, int max_px, const char *text)
{
  if (!c || !text || !*text || sc <= 0 || max_px < 9 * sc)
    return;
  size_t max_chars = (size_t)((max_px - sc) / (8 * sc));
  if (max_chars == 0)
    return;
  size_t len = strlen(text);
  if (len <= max_chars) {
    swat3_canvas_draw_text(c, x, y, sc, col, text);
    return;
  }
  char buf[160];
  if (max_chars >= sizeof buf)
    max_chars = sizeof buf - 1;
  memcpy(buf, text, max_chars);
  buf[max_chars] = '\0';
  swat3_canvas_draw_text(c, x, y, sc, col, buf);
}

static void draw_btns(const struct swat3_ui *ui, struct swat3_canvas *c, int sc)
{
  for (int i = 0; i < ui->nbtns; i++) {
    const struct swat3_ui_btn *b = &ui->btns[i];
    int sel = (i == ui->selected_idx);
    uint32_t bg = sel ? 0x1d4a7ae6u : 0x0b1626d8u;
    uint32_t br = sel ? 0xf2c94cffu : 0x4b79a6ffu;
    uint32_t fg = sel ? 0xfff4c2ffu : 0xdde8f5ffu;
    swat3_canvas_fill_rect(c, b->x, b->y, b->w, b->h, bg);
    swat3_canvas_stroke_rect(c, b->x, b->y, b->w, b->h, br);
    int ty = b->y + (b->h - 8 * sc) / 2;
    int tx_pad = b->w < 170 ? 4 : 8;
    draw_text_clipped(c, b->x + tx_pad, ty, sc, fg, b->w - tx_pad - 2, b->label);
  }
}

static size_t text_break(const char *p)
{
  if (*p == '\r')
    return p[1] == '\n' ? 2 : 1;
  if (*p == '\n')
    return 1;
  if (*p == '\\' && p[1] == 'n')
    return 2;
  return 0;
}

static int draw_wrapped_text(struct swat3_canvas *c, int x, int y, int max_w,
                              int scale, uint32_t col, const char *txt,
                              int scroll, int visible)
{
  if (!txt || max_w < 9 * scale || visible <= 0)
    return 0;
  char line[160];
  size_t cols = (size_t)((max_w - scale) / (8 * scale));
  if (cols == 0)
    return 0;
  if (cols >= sizeof line)
    cols = sizeof line - 1;
  int row = 0;
  while (*txt) {
    size_t n = 0, gap = 0;
    while (n < cols && txt[n] && !text_break(txt + n)) {
      if (txt[n] == ' ' || txt[n] == '\t')
        gap = n;
      n++;
    }
    size_t brk = text_break(txt + n);
    const char *next = txt + n + brk;
    if (brk && txt[n] == '\\') {
      /* A physical line break after a literal one just wraps the DAT source. */
      const char *end = next + strspn(next, " \t");
      if (*end == '\n' || *end == '\r')
        next = end + text_break(end);
    } else if (!brk && *next) {
      if (*next != ' ' && *next != '\t' && gap)
        next = txt + (n = gap);
      next += strspn(next, " \t");
    }
    if (row >= scroll && row - scroll < visible) {
      for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)txt[i];
        if (ch == 0x91 || ch == 0x92) /* Windows-1252 quotes in the source */
          ch = '\'';
        line[i] = ch == '\t' ? ' ' : (char)ch;
      }
      line[n] = '\0';
      swat3_canvas_draw_text(c, x, y + (row - scroll) * (10 * scale),
                             scale, col, line);
    }
    row++;
    txt = next;
  }
  return row;
}

void swat3_ui_movie_unavailable(struct swat3_ui *ui, const char *name,
                                enum swat3_ui_screen return_to)
{
  if (!ui || !name || !*name || return_to < SWAT3_UI_MAIN_MENU ||
      return_to >= SWAT3_UI_MOVIE_UNAVAILABLE) return;
  snprintf(ui->movie_name, sizeof ui->movie_name, "%s", name);
  ui->movie_return = return_to;
  ui->screen = SWAT3_UI_MOVIE_UNAVAILABLE;
  ui->selected_idx = ui->nbtns = 0;
  ui->btns_screen = ui->screen;
}

static int active_swat_camo_idx(const struct swat3_sim *sim)
{
  if (!sim || !sim->roster.camos ||
      sim->active_camo >= sim->roster.ncamos ||
      sim->active_camo >= SWAT3_CAMO_NONE ||
      sim->roster.camos[sim->active_camo].goodguy == 0)
    return -1;
  return (int)sim->active_camo;
}

static const char *active_swat_camo_name(const struct swat3_sim *sim,
                                         const char *fallback)
{
  int idx = active_swat_camo_idx(sim);
  return idx >= 0 ? sim->roster.camos[idx].name : fallback;
}

static void activate_btn(struct swat3_ui *ui, struct swat3_sim *sim,
                         struct swat3_settings *st, int btn_id)
{
  enum swat3_ui_screen before = ui->screen;
  switch (ui->screen) {
  case SWAT3_UI_MOVIE_UNAVAILABLE:
    if (btn_id == 0) ui->screen = ui->movie_return;
    break;
  case SWAT3_UI_MAIN_MENU:
    if (btn_id == 0) ui->screen = SWAT3_UI_MISSION_SELECT;
    else if (btn_id == 1) { ui->career_stage = 0; ui->mission_cursor = 0; ui->screen = SWAT3_UI_MISSION_SELECT; }
    else if (btn_id == 2) ui->screen = SWAT3_UI_MULTIPLAYER;
    else if (btn_id == 3) ui->screen = SWAT3_UI_OPTIONS;
    else if (btn_id == 4) ui->screen = SWAT3_UI_QUIT_REQUESTED;
    ui->selected_idx = 0;
    break;

  case SWAT3_UI_MISSION_SELECT:
    if ((btn_id == 0 || btn_id == 1) && sim && sim->nmissions > 0) {
      size_t step = btn_id == 0 ? sim->nmissions - 1 : 1;
      ui->mission_cursor = (ui->mission_cursor + step) % sim->nmissions;
      ui->briefing_scroll = 0;
    } else if (btn_id == 5 && ui->briefing_scroll > 0)
      ui->briefing_scroll--;
    else if (btn_id == 6 && ui->briefing_scroll < ui->briefing_scroll_max)
      ui->briefing_scroll++;
    else if (btn_id == 2)
      ui->screen = SWAT3_UI_ARMORY;
    else if (btn_id == 3) {
      if (sim) {
        sim->player.kit.primary_wpn = ui->chosen_primary;
        sim->player.kit.sidearm = ui->chosen_sidearm;
        sim->roe_mode = ui->chosen_roe;
        const char *mn = (sim->nmissions > 0) ? sim->missions[ui->mission_cursor].map_name : "synthetic";
        swat3_sim_load_mission(sim, mn);
      }
      ui->screen = SWAT3_UI_IN_GAME;
    } else if (btn_id == 4) {
      ui->screen = SWAT3_UI_MAIN_MENU;
    }
    break;

  case SWAT3_UI_ARMORY:
    if (btn_id == 0 && sim) {
      swat3_weapon_id current = ui->chosen_primary == SWAT3_NO_WEAPON ?
                               sim->weapons.primary : ui->chosen_primary;
      ui->chosen_primary = swat3_weapon_next(&sim->weapons, current, 0);
    } else if (btn_id == 4 && sim) {
      swat3_weapon_id current = ui->chosen_sidearm == SWAT3_NO_WEAPON ?
                               sim->weapons.sidearm : ui->chosen_sidearm;
      ui->chosen_sidearm = swat3_weapon_next(&sim->weapons, current, 1);
    }
    else if (btn_id == 1)
      ui->chosen_roe = (ui->chosen_roe == SWAT3_ROE_STEALTH) ? SWAT3_ROE_DYNAMIC : SWAT3_ROE_STEALTH;
    else if (btn_id == 2) {
      if (sim) {
        sim->player.kit.primary_wpn = ui->chosen_primary;
        sim->player.kit.sidearm = ui->chosen_sidearm;
        sim->roe_mode = ui->chosen_roe;
        const char *mn = (sim->nmissions > 0) ? sim->missions[ui->mission_cursor].map_name : "synthetic";
        swat3_sim_load_mission(sim, mn);
      }
      ui->screen = SWAT3_UI_IN_GAME;
    } else if (btn_id == 3) {
      ui->screen = SWAT3_UI_MISSION_SELECT;
    }
    break;

  case SWAT3_UI_MULTIPLAYER:
    if (btn_id == 0) {
      const char *mn = (sim && sim->nmissions > 0)
                       ? sim->missions[ui->mission_cursor].map_name : "synthetic";
      if (!ui->net || swat3_net_host(ui->net, ui->mp_port, 5,
                                     SWAT3_MP_COOP, mn) != 0) {
        snprintf(ui->mp_status, sizeof ui->mp_status,
                 "Failed to bind TCP listen server on port %u", ui->mp_port);
        break;
      }
      struct swat3_net_lan_beacon b;
      memset(&b, 0, sizeof b);
      snprintf(b.server_name, sizeof b.server_name, "SWAT3 Co-op");
      snprintf(b.map_name, sizeof b.map_name, "%s", mn);
      b.tcp_port = swat3_net_bound_port(ui->net);
      b.cur_players = 1;
      b.max_players = 5;
      b.gamemode = (uint8_t)SWAT3_MP_COOP;
      (void)swat3_net_lan_send_beacon(0, &b);
      ui->local_slot = 0;
      snprintf(ui->mp_status, sizeof ui->mp_status,
               "Hosting 5-Officer Co-op on 0.0.0.0:%u", b.tcp_port);
      if (sim)
        (void)swat3_sim_load_mission(sim, mn);
      ui->screen = SWAT3_UI_IN_GAME;
    } else if (btn_id == 1) {
      if (!ui->net || swat3_net_join(ui->net, ui->mp_ip, ui->mp_port) != 0) {
        snprintf(ui->mp_status, sizeof ui->mp_status,
                 "Connect failed: no host at %s:%u", ui->mp_ip, ui->mp_port);
        break;
      }
      ui->local_slot = swat3_net_assigned_slot(ui->net);
      snprintf(ui->mp_status, sizeof ui->mp_status,
               "Connected to %s:%u (syncing mission snapshot...)",
               ui->mp_ip, ui->mp_port);
      if (sim && sim->loaded == 0) {
        const char *mn = (sim->nmissions > 0)
                         ? sim->missions[ui->mission_cursor].map_name : "synthetic";
        (void)swat3_sim_load_mission(sim, mn);
      }
      ui->screen = SWAT3_UI_IN_GAME;
    } else if (btn_id == 2) {
      ui->screen = SWAT3_UI_MAIN_MENU;
    }
    break;

  case SWAT3_UI_OPTIONS:
    if (btn_id == 0 && st)
      st->aim_assist = (enum swat3_aim_assist)(((int)st->aim_assist + 1) % 3);
    else if (btn_id == 1 && st)
      st->fullscreen = !st->fullscreen;
    else if (btn_id == 2)
      ui->screen = SWAT3_UI_MAIN_MENU;
    break;

  case SWAT3_UI_DEBRIEF:
    if (btn_id == 0) {
      if (sim && sim->nmissions > 0)
        ui->mission_cursor = (ui->mission_cursor + 1u) % sim->nmissions;
      ui->screen = SWAT3_UI_MISSION_SELECT;
    } else if (btn_id == 2) {
      if (sim) {
        const char *map=sim->current_mission<sim->nmissions?
          sim->missions[sim->current_mission].map_name:"synthetic";
        if (!swat3_sim_load_mission(sim,map)) ui->screen=SWAT3_UI_IN_GAME;
      }
    } else if (btn_id == 1) {
      ui->screen = SWAT3_UI_MAIN_MENU;
    }
    break;

  case SWAT3_UI_ROSTER:
    if (btn_id == 0 && sim && sim->roster.officers) {
      sim->squad_id = (uint8_t)((sim->squad_id % 6u) + 1u);
      swat3_roster_select_squad(&sim->roster, sim->squad_id, sim->squad_slots);
      swat3_sim_sync_roster_selection(sim);
    } else if (btn_id >= 1 && btn_id <= 5 && sim && sim->roster.officers) {
      int sl = btn_id - 1;
      ui->roster_slot = sl;
      swat3_roster_cycle_slot(&sim->roster, sim->squad_id, sim->squad_slots, sl, 1);
      swat3_sim_sync_roster_selection(sim);
    } else if (btn_id == 6 && sim) {
      int next = swat3_roster_next_good_camo(&sim->roster, (int)sim->active_camo);
      sim->active_camo = (next >= 0 && next < (int)SWAT3_CAMO_NONE)
                         ? (uint8_t)next : (uint8_t)SWAT3_CAMO_NONE;
      swat3_sim_sync_roster_selection(sim);
    } else if (btn_id == 7) {
      ui->roster_slot = (ui->roster_slot + 1) % 5;
    } else if (btn_id == 8 && sim && sim->roster.officers) {
      int sl = (ui->roster_slot >= 0 && ui->roster_slot < 5) ? ui->roster_slot : 0;
      begin_edit_officer(ui, sim, sim->squad_slots[sl]);
      ui->screen = SWAT3_UI_EDIT_OFFICER;
    } else if (btn_id == 9 && sim && sim->roster.officers) {
      int sl = (ui->roster_slot >= 0 && ui->roster_slot < 5) ? ui->roster_slot : 0;
      ui->edit_officer_id = sim->squad_slots[sl];
      ui->screen = SWAT3_UI_CONFIRM_DEL_OFFICER;
    } else if (btn_id == 10) {
      ui->screen = (ui->roster_return == SWAT3_UI_ARMORY ||
                    ui->roster_return == SWAT3_UI_MISSION_SELECT)
                   ? ui->roster_return : SWAT3_UI_ARMORY;
    }
    break;

  case SWAT3_UI_EDIT_OFFICER:
    if (btn_id >= 0 && btn_id <= 2) {
      if (ui->edit_field != btn_id)
        ui->edit_can_combine = 0;
      ui->edit_field = btn_id;
    } else if (btn_id == 3) {
      if (ui->edit_years > 0) ui->edit_years--;
    } else if (btn_id == 4) {
      int mx = officer_edit_max_years(sim, ui->edit_officer_id);
      if (ui->edit_years < mx) ui->edit_years++;
    } else if (btn_id == 5 || btn_id == 6) {
      size_t rcnt = 0;
      (void)swat3_roster_races(&rcnt);
      if (rcnt > 0) {
        int step = (btn_id == 5) ? ((int)rcnt - 1) : 1;
        ui->edit_race_idx = (ui->edit_race_idx + step) % (int)rcnt;
      }
    } else if (btn_id == 7) {
      if (sim) {
        size_t rcnt = 0;
        const char *const *races = swat3_roster_races(&rcnt);
        const char *race = (races && ui->edit_race_idx >= 0 && (size_t)ui->edit_race_idx < rcnt)
                           ? races[ui->edit_race_idx] : "W";
        if (swat3_roster_edit_apply(&sim->roster, ui->edit_officer_id,
                                    ui->edit_first, ui->edit_last,
                                    ui->edit_nick, ui->edit_years, race) == 0) {
          swat3_sim_sync_roster_selection(sim);
          ui->screen = SWAT3_UI_ROSTER;
        }
      }
    } else if (btn_id == 8) {
      ui->screen = SWAT3_UI_ROSTER;
    } else if (btn_id == 9) {
      ui->screen = SWAT3_UI_CONFIRM_DEL_OFFICER;
    }
    break;

  case SWAT3_UI_CONFIRM_DEL_OFFICER:
    if (btn_id == 0 && sim &&
        swat3_roster_edit_reset(&sim->roster, ui->edit_officer_id) == 0)
      swat3_sim_sync_roster_selection(sim);
    if (btn_id == 0 || btn_id == 1)
      ui->screen = SWAT3_UI_ROSTER;
    break;

  default:
    break;
  }
  if (ui->screen != before) {
    ui->selected_idx = 0;
    ui->nbtns = 0;
    ui->btns_screen = ui->screen;
    ui->briefing_scroll = 0;
  }
}

int swat3_ui_pointer_tap(struct swat3_ui *ui, struct swat3_sim *sim,
                         struct swat3_settings *settings,
                         float norm_x, float norm_y)
{
  if (!ui || !swat3_ui_in_shell(ui))
    return 0;
  int w = ui->last_w > 0 ? ui->last_w
                         : ((settings && settings->window_w > 0) ? settings->window_w : 800);
  int h = ui->last_h > 0 ? ui->last_h
                         : ((settings && settings->window_h > 0) ? settings->window_h : 600);
  if (ui->btns_screen == ui->screen) {
    for (int i = 0; i < ui->nbtns; i++) {
      const struct swat3_ui_btn *b = &ui->btns[i];
      int px = (int)(norm_x * (float)w);
      int py = (int)(norm_y * (float)h);
      if (px >= b->x && px <= b->x + b->w && py >= b->y && py <= b->y + b->h) {
        int bid = b->id;
        ui->selected_idx = i;
        activate_btn(ui, sim, settings, bid);
        return 1;
      }
    }
  }
  if (ui->screen == SWAT3_UI_ARMORY) {
    int px = (int)(norm_x * (float)w);
    int py = (int)(norm_y * (float)h);
    for (int f = 0; f < 4; f++) {
      int fx, fy, fw, fh;
      armory_face_rect(w, h, f, &fx, &fy, &fw, &fh);
      if (px >= fx && px <= fx + fw && py >= fy && py <= fy + fh) {
        ui->roster_return = SWAT3_UI_ARMORY;
        ui->roster_slot = f + 1;
        ui->screen = SWAT3_UI_ROSTER;
        ui->selected_idx = 0;
        ui->nbtns = 0;
        ui->btns_screen = ui->screen;
        return 1;
      }
    }
  }
  return 0;
}

uint32_t swat3_ui_key_nav(struct swat3_ui *ui, struct swat3_sim *sim,
                          struct swat3_settings *settings, int scancode)
{
  if (!ui)
    return 0;
  /* In IN_GAME, NEVER mutate sim directly: return extended action bits so they
   * flow deterministically through lockstep & replay! */
  if (ui->screen == SWAT3_UI_IN_GAME) {
    if (scancode == 41) {
      ui->screen = SWAT3_UI_DEBRIEF;
      ui->selected_idx = 0;
      ui->nbtns = 0;
      ui->btns_screen = ui->screen;
      return 0;
    }
    if (scancode == 43) {
      ui->cmd_menu_open = !ui->cmd_menu_open;
      return 0;
    }
    if (scancode >= 30 && scancode <= 35)
      return SWAT3_ACT_EXT_CMD_BIT(scancode - 30);
    if (scancode == 36)
      return SWAT3_ACT_EXT_ROE;
    if (scancode == 9)
      return SWAT3_ACT_EXT_FLASHLIGHT;
    if (scancode == 6)
      return SWAT3_ACT_EXT_CROUCH;
    if (scancode == 10)
      return SWAT3_ACT_EXT_FLASHBANG;
    if (scancode == 44)
      return SWAT3_ACT_EXT_SHOUT;
    if (scancode >= 60 && scancode <= 66)
      return SWAT3_ACT_EXT_UTIL_SELECT(scancode - 60);
    if (scancode == 48)
      return SWAT3_ACT_EXT_UTIL_NEXT;
    if (scancode == 25)
      return SWAT3_ACT_EXT_UTIL_USE;
    return 0;
  }

  if (ui->screen == SWAT3_UI_EDIT_OFFICER) {
    if (scancode == 42 || scancode == 76) {
      edit_backspace(ui);
      return 0;
    }
    if (scancode == 43) {
      ui->edit_field = (ui->edit_field + 1) % 3;
      ui->edit_can_combine = 0;
      ui->selected_idx = ui->edit_field;
      return 0;
    }
  }
  if ((ui->screen == SWAT3_UI_ARMORY || ui->screen == SWAT3_UI_MISSION_SELECT) &&
      scancode == 21) {
    ui->roster_return = ui->screen;
    ui->screen = SWAT3_UI_ROSTER;
    ui->selected_idx = 0;
    ui->nbtns = 0;
    ui->btns_screen = ui->screen;
    return 0;
  }

  int active_btns = (ui->nbtns > 0 && ui->btns_screen == ui->screen) ? ui->nbtns : 0;
  int count = active_btns > 0 ? active_btns :
              ui->screen == SWAT3_UI_MOVIE_UNAVAILABLE ? 1 :
              ui->screen == SWAT3_UI_ROSTER ? 11 :
              ui->screen == SWAT3_UI_EDIT_OFFICER ? 10 :
              ui->screen == SWAT3_UI_CONFIRM_DEL_OFFICER ? 2 :
              ui->screen == SWAT3_UI_MAIN_MENU || ui->screen == SWAT3_UI_MISSION_SELECT ? 5
            : ui->screen == SWAT3_UI_ARMORY ? 4
            : 3;
  if (ui->selected_idx < 0 || ui->selected_idx >= count) ui->selected_idx = 0;
  if (scancode == 82) {
    ui->selected_idx = (ui->selected_idx + count - 1) % count;
    if (ui->screen == SWAT3_UI_EDIT_OFFICER) {
      int sel_id = active_btns > 0 ? ui->btns[ui->selected_idx].id : ui->selected_idx;
      if (sel_id >= 0 && sel_id <= 2 && ui->edit_field != sel_id) {
        ui->edit_field = sel_id;
        ui->edit_can_combine = 0;
      }
    }
  } else if (scancode == 81) {
    ui->selected_idx = (ui->selected_idx + 1) % count;
    if (ui->screen == SWAT3_UI_EDIT_OFFICER) {
      int sel_id = active_btns > 0 ? ui->btns[ui->selected_idx].id : ui->selected_idx;
      if (sel_id >= 0 && sel_id <= 2 && ui->edit_field != sel_id) {
        ui->edit_field = sel_id;
        ui->edit_can_combine = 0;
      }
    }
  } else if (scancode == 40)
    activate_btn(ui, sim, settings, active_btns > 0 ? ui->btns[ui->selected_idx].id : ui->selected_idx);
  else if (scancode == 41) {
    if (ui->screen == SWAT3_UI_EDIT_OFFICER || ui->screen == SWAT3_UI_CONFIRM_DEL_OFFICER)
      ui->screen = SWAT3_UI_ROSTER;
    else if (ui->screen == SWAT3_UI_ROSTER)
      ui->screen = (ui->roster_return == SWAT3_UI_ARMORY ||
                    ui->roster_return == SWAT3_UI_MISSION_SELECT)
                   ? ui->roster_return : SWAT3_UI_MAIN_MENU;
    else if (ui->screen == SWAT3_UI_MOVIE_UNAVAILABLE)
      ui->screen = ui->movie_return;
    else
      ui->screen = SWAT3_UI_MAIN_MENU;
    ui->selected_idx = 0;
    ui->nbtns = 0;
    ui->btns_screen = ui->screen;
  }
  return 0;
}

int swat3_ui_pad_nav(struct swat3_ui *ui, struct swat3_sim *sim,
                    struct swat3_settings *settings, int button, uint32_t *actions)
{
  if (!ui || !actions) return 0;
  *actions = 0;
  if (ui->screen == SWAT3_UI_IN_GAME) {
    if (button == SDL_CONTROLLER_BUTTON_START) {
      *actions = swat3_ui_key_nav(ui, sim, settings, 41);
      ui->selected_idx = 0;
      ui->nbtns = 0;
    } else if (button == SDL_CONTROLLER_BUTTON_BACK) {
      ui->cmd_menu_open = !ui->cmd_menu_open;
    } else if (button == SDL_CONTROLLER_BUTTON_RIGHTSTICK) {
      *actions = SWAT3_ACT_EXT_FLASHLIGHT;
    } else if (ui->cmd_menu_open && button == SDL_CONTROLLER_BUTTON_DPAD_UP) {
      ui->cmd_selected = (ui->cmd_selected + 9) % 10;
    } else if (ui->cmd_menu_open && button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
      ui->cmd_selected = (ui->cmd_selected + 1) % 10;
    } else if (ui->cmd_menu_open && button == SDL_CONTROLLER_BUTTON_A) {
      static const uint32_t extra[] = {SWAT3_ACT_EXT_ROE, SWAT3_ACT_EXT_FLASHLIGHT,
                                      SWAT3_ACT_EXT_CROUCH, SWAT3_ACT_EXT_FLASHBANG};
      int k = ui->cmd_selected;
      if (k >= 0 && k < 10)
        *actions = k < SWAT3_CMD_COUNT ? SWAT3_ACT_EXT_CMD_BIT(k) : extra[k - SWAT3_CMD_COUNT];
      ui->cmd_menu_open = 0;
    } else if (ui->cmd_menu_open && button == SDL_CONTROLLER_BUTTON_B) {
      ui->cmd_menu_open = 0;
    } else return 0;
    return 1;
  }
  if ((ui->screen == SWAT3_UI_ARMORY || ui->screen == SWAT3_UI_MISSION_SELECT) &&
      button == SDL_CONTROLLER_BUTTON_X) {
    ui->roster_return = ui->screen;
    ui->screen = SWAT3_UI_ROSTER;
    ui->selected_idx = 0;
    ui->nbtns = 0;
    ui->btns_screen = ui->screen;
    return 1;
  }
  int key = button == SDL_CONTROLLER_BUTTON_DPAD_UP ? 82
          : button == SDL_CONTROLLER_BUTTON_DPAD_DOWN ? 81
          : button == SDL_CONTROLLER_BUTTON_A || button == SDL_CONTROLLER_BUTTON_START ? 40
          : button == SDL_CONTROLLER_BUTTON_B || button == SDL_CONTROLLER_BUTTON_BACK ? 41 : 0;
  if (key) *actions = swat3_ui_key_nav(ui, sim, settings, key);
  return 1;
}

static void draw_shell_bg(struct swat3_canvas *c, struct swat3_tex_cache *tc,
                          const char *vpath)
{
  const struct swat3_image *bg = tc ? swat3_tex_cache_get(tc, vpath, 0) : NULL;
  if (bg) {
    swat3_canvas_blit_scaled(c, bg, 0, 0, (int)c->w, (int)c->h, 0);
    swat3_canvas_fill_rect(c, 0, 0, (int)c->w, (int)c->h, 0x060d1868u);
  } else {
    swat3_canvas_clear(c, 0x0b1524ffu);
  }
}

/* Original UI strips use horizontal frames; the font's first row marks the
 * glyph boundaries, including the leading sentinel and space. Never draw markers. */
static void hud_region(struct swat3_canvas *c, const struct swat3_image *im,
                        int sx, int sy, int w, int h, int dx, int dy)
{
  if (!im || !im->px || sx < 0 || sy < 0 || w < 0 || h < 0 ||
      sx+w > (int)im->w || sy+h > (int)im->h) return;
  for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
    uint32_t p=im->px[(size_t)(sy+y)*im->w+(unsigned)(sx+x)];
    if(p&255u)swat3_canvas_fill_rect(c,dx+x,dy+y,1,1,p);
  }
}

static int hud_font_edges(const struct swat3_image *font, unsigned ends[223])
{
  if(!font || !font->px || font->h<2)return 0;
  unsigned count=0;
  for(unsigned i=0;i<font->w&&count<223;i++)
    if((font->px[i]&0xffffff00u)==0x37370000u)ends[count++]=i;
  return count==223;
}

static void hud_text(struct swat3_canvas *c, const struct swat3_image *font,
                      int x, int y, const char *text)
{
  unsigned ends[223];
  if(!hud_font_edges(font,ends)){swat3_canvas_draw_text(c,x,y,1,0xd6e8f8ffu,text);return;}
  for(const unsigned char *p=(const unsigned char*)text;*p;p++) {
    if(*p<32||*p>253){x+=4;continue;}
    unsigned g=*p-31, start=ends[g-1]+1, w=ends[g]-start+1;
    hud_region(c,font,(int)start,1,(int)w,(int)font->h-1,x,y);
    x+=(int)w;
  }
}

static int render_asset_hud(struct swat3_ui *ui, const struct swat3_sim *sim,
                            const struct swat3_player *local,
                            struct swat3_canvas *c, struct swat3_tex_cache *tc)
{
  if(!tc||!tc->vfs)return 0;
  const struct swat3_image *font=swat3_tex_cache_get(tc,"SWATDATA/UI/ui_Hel_11pt_blue.bmp",1);
  char name[128], text[128];
  int health=local->health; if(health<1)health=1;if(health>100)health=100;
  snprintf(name,sizeof name,"SWATDATA/UI/ui_EKG_%d0.BMP",(health+9)/10);
  const struct swat3_image *ekg=swat3_tex_cache_get(tc,name,1);
  const struct swat3_image *mode=swat3_tex_cache_get(tc,sim->roe_mode==SWAT3_ROE_STEALTH?
      "SWATDATA/UI/ui_Mode_1.bmp":"SWATDATA/UI/ui_Mode_2.bmp",1);
  const struct swat3_kit *kit = &local->kit;
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, kit->active_wpn);
  if (!gun) return 0;
  const char *reticle = gun->reticle;
  if (kit->zoomed && gun->zoom_reticle[0] && strcmp(gun->zoom_reticle, "NONE"))
    reticle = gun->zoom_reticle;
  if (!*reticle || !strcmp(reticle, "NONE")) reticle = "ui_Aimpoint_redical";
  snprintf(name,sizeof name,"SWATDATA/UI/%s.bmp",reticle);
  const struct swat3_image *ret=swat3_tex_cache_get(tc,name,1);
  if(!font||!ekg||!mode||!ret)return 0;
  /* UIOfficerLead.dat: HealthMeter = right center (two frames, 1 second),
   * Mode = bottom right, DialogText = bottom left with -120 Y offset. */
  int ew=(int)ekg->w/2, eh=(int)ekg->h;
  hud_region(c,ekg,(int)((sim->tick/30)%2)*ew,0,ew,eh,(int)c->w-ew,((int)c->h-eh)/2);
  swat3_canvas_blit_scaled(c,mode,(int)c->w-(int)mode->w,(int)c->h-(int)mode->h,(int)mode->w,(int)mode->h,1);
  swat3_canvas_blit_scaled(c,ret,((int)c->w-(int)ret->w)/2,((int)c->h-(int)ret->h)/2,(int)ret->w,(int)ret->h,1);
  snprintf(text,sizeof text,"%.96s  %d / %d",gun->name,
      kit->mag_ammo[kit->ammo_slot][kit->active_wpn],kit->reserve_ammo[kit->ammo_slot][kit->active_wpn]);
  hud_text(c,font,(int)c->w-250,(int)c->h-23,text);
  snprintf(text,sizeof text,"FLASHBANGS: %d",kit->flashbangs);
  hud_text(c,font,(int)c->w-250,(int)c->h-42,text);
  if(ui->radio_caption[0]) {
    /* Measure the same atlas advances that hud_text draws. A narrow glyph
     * must not wrap at the old fixed nine-pixel character estimate. */
    const char *p=ui->radio_caption;
    unsigned edges[223];int metrics=hud_font_edges(font,edges);
    unsigned width=c->w>16?c->w-16:1;
    for(int row=0;*p&&row<4;row++) {
      while(*p==' ')p++;
      size_t n=0,space=0;unsigned used=0;
      while(p[n]&&p[n]!='\n'&&n<sizeof ui->radio_caption-1) {
        unsigned ch=(unsigned char)p[n],advance=8;
        if(metrics)advance=ch>=32&&ch<=253?edges[ch-31]-edges[ch-32]:4;
        if(n&&used+advance>width)break;
        used+=advance;if(p[n]==' ')space=n;n++;
      }
      if(p[n]&&p[n]!='\n'&&space)n=space;
      char line[512];memcpy(line,p,n);line[n]=0;
      hud_text(c,font,8,(int)c->h-120+row*19,line);p+=n;
      if(*p=='\n')p++;
    }
  } else for(int i=1;i<4;i++)hud_text(c,font,8,(int)c->h-120+(i-1)*19,sim->radio_log[i]);
  return 1;
}

struct shell_button {
  int id, x, y;
  const char *sprite;
};

static int shell_buttons(struct swat3_ui *ui, struct swat3_canvas *c,
                           struct swat3_tex_cache *tc,
                           const struct shell_button *buttons, unsigned count)
{
  if (!tc || !tc->vfs || count>16 || ui->nbtns+(int)count>16) return 0;
  const struct swat3_image *images[16];
  for (unsigned i=0;i<count;i++) {
    images[i]=swat3_tex_cache_get(tc,buttons[i].sprite,1);
    if (!images[i] || !images[i]->w || images[i]->w%3 || !images[i]->h) return 0;
  }
  for (unsigned i=0;i<count;i++) {
    const struct swat3_image *im=images[i];unsigned fw=im->w/3;
    unsigned sx=ui->selected_idx==ui->nbtns?fw:0;
    int x=buttons[i].x*(int)c->w/800,y=buttons[i].y*(int)c->h/600;
    int w=(int)fw*(int)c->w/800,h=(int)im->h*(int)c->h/600;
    add_btn(ui,buttons[i].id,x,y,w,h,"");
    swat3_canvas_blit_region_scaled(c,im,sx,0,fw,im->h,x,y,w,h,1);
  }
  return 1;
}

static int render_asset_main(struct swat3_ui *ui, struct swat3_canvas *c,
                             struct swat3_tex_cache *tc)
{
  if(!tc||!tc->vfs)return 0;
  const struct swat3_image *bg=swat3_tex_cache_get(tc,"SWATDATA/Shellart/MainMenu/menumenu_background.bmp",0);
  if(!bg)return 0;
  /* Main_Main's 800x600 anchors, using the installed main-menu art set. */
  static const struct shell_button buttons[]={
    {0,278,182,"SWATDATA/Shellart/MainMenu/MM_mission_button.bmp"},
    {1,256,218,"SWATDATA/Shellart/MainMenu/MM_newcareer_button.bmp"},
    {2,179,253,"SWATDATA/Shellart/MainMenu/MM_multi_button.bmp"},
    {3,73,71,"SWATDATA/Shellart/MainMenu/MM_eagle_button.bmp"},
    {4,179,289,"SWATDATA/Shellart/MainMenu/MM_overout_button.bmp"}};
  swat3_canvas_blit_scaled(c,bg,0,0,(int)c->w,(int)c->h,0);
  return shell_buttons(ui,c,tc,buttons,5);
}

static void blend_pose(struct swat3_bone_pose *pose,
                         const struct swat3_bone_pose *from, unsigned count, float t)
{
  for (unsigned i=0;i<count;i++) {
    float dot=0,length=0;
    for (unsigned k=0;k<4;k++) dot+=from[i].quat[k]*pose[i].quat[k];
    for (unsigned k=0;k<4;k++) {
      pose[i].quat[k]=from[i].quat[k]*(1-t)+pose[i].quat[k]*(dot<0?-t:t);
      length+=pose[i].quat[k]*pose[i].quat[k];
    }
    if (length>1e-12f) for (unsigned k=0;k<4;k++) pose[i].quat[k]/=sqrtf(length);
    pose[i].pos.x=from[i].pos.x*(1-t)+pose[i].pos.x*t;
    pose[i].pos.y=from[i].pos.y*(1-t)+pose[i].pos.y*t;
    pose[i].pos.z=from[i].pos.z*(1-t)+pose[i].pos.z*t;
  }
}

static void draw_quad3d(struct swat3_canvas *c, const struct swat3_camera *cam,
                        struct swat3_vec3 center, struct swat3_vec3 right,
                        struct swat3_vec3 up, float hx, float hy, uint32_t rgba,
                        const struct swat3_image *tex)
{
  struct swat3_vtx3d q[4];
  q[0] = (struct swat3_vtx3d){
    { center.x - right.x * hx - up.x * hy,
      center.y - right.y * hx - up.y * hy,
      center.z - right.z * hx - up.z * hy }, 0.f, 0.f, rgba };
  q[1] = (struct swat3_vtx3d){
    { center.x + right.x * hx - up.x * hy,
      center.y + right.y * hx - up.y * hy,
      center.z + right.z * hx - up.z * hy }, 1.f, 0.f, rgba };
  q[2] = (struct swat3_vtx3d){
    { center.x + right.x * hx + up.x * hy,
      center.y + right.y * hx + up.y * hy,
      center.z + right.z * hx + up.z * hy }, 1.f, 1.f, rgba };
  q[3] = (struct swat3_vtx3d){
    { center.x - right.x * hx + up.x * hy,
      center.y - right.y * hx + up.y * hy,
      center.z - right.z * hx + up.z * hy }, 0.f, 1.f, rgba };
  swat3_canvas_draw_poly3d(c, cam, q, 4, tex, 1);
}

static void draw_world_utility_fx(const struct swat3_sim *sim,
                                  const struct swat3_camera *cam,
                                  struct swat3_canvas *c,
                                  struct swat3_tex_cache *tc)
{
  (void)tc;
  struct swat3_vec3 cam_r = { sinf(cam->yaw_rad), 0.f, -cosf(cam->yaw_rad) };
  struct swat3_vec3 cam_u = { 0.f, 1.f, 0.f };

  for (size_t i = 0; i < SWAT3_MAX_DECALS; i++) {
    const struct swat3_decal *dc = &sim->decals[i];
    if (!dc->active) continue;
    struct swat3_vec3 n = dc->normal;
    float nl = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
    if (nl < 1e-4f) { n = (struct swat3_vec3){ 0.f, 1.f, 0.f }; nl = 1.f; }
    n.x /= nl; n.y /= nl; n.z /= nl;
    struct swat3_vec3 ref = (fabsf(n.y) < 0.9f) ? (struct swat3_vec3){ 0.f, 1.f, 0.f }
                                               : (struct swat3_vec3){ 1.f, 0.f, 0.f };
    struct swat3_vec3 t = {
      ref.y * n.z - ref.z * n.y,
      ref.z * n.x - ref.x * n.z,
      ref.x * n.y - ref.y * n.x
    };
    float tl = sqrtf(t.x * t.x + t.y * t.y + t.z * t.z);
    if (tl < 1e-4f) { t = cam_r; tl = 1.f; }
    t.x /= tl; t.y /= tl; t.z /= tl;
    struct swat3_vec3 b = {
      n.y * t.z - n.z * t.y,
      n.z * t.x - n.x * t.z,
      n.x * t.y - n.y * t.x
    };
    struct swat3_vec3 pos = {
      dc->pos.x + n.x * 0.6f, dc->pos.y + n.y * 0.6f, dc->pos.z + n.z * 0.6f
    };
    uint32_t col = 0x282624ffu;
    if (dc->mat == SWAT3_MAT_DEFAULT)
      col = strstr(dc->sprite, "vest") ? 0x383842ffu : 0xa81c1cffu;
    else if (strstr(dc->sprite, "c2"))
      col = 0x22201effu;
    else if (dc->mat == SWAT3_MAT_GLASS)
      col = 0xc8e4f0ffu;
    else if (dc->is_exit)
      col = 0x1c1a18ffu;
    draw_quad3d(c, cam, pos, t, b, 2.5f, 2.5f, col, NULL);
  }

  for (size_t i = 0; i < sim->nchemlites && i < SWAT3_MAX_CHEMLITES; i++) {
    const struct swat3_chemlite *cl = &sim->chemlites[i];
    if (!cl->active) continue;
    struct swat3_vec3 cp = { cl->pos.x, cl->pos.y + 1.5f, cl->pos.z };
    struct swat3_vec3 sx = { 1.f, 0.f, 0.f }, sz = { 0.f, 0.f, 1.f };
    draw_quad3d(c, cam, cp, sx, sz, 3.5f, 0.8f, 0x4cff72ffu, NULL);
  }

  for (size_t i = 0; i < SWAT3_MAX_THROWN; i++) {
    const struct swat3_thrown_item *ti = &sim->thrown[i];
    if (!ti->active) continue;
    uint32_t col = (ti->kind == SWAT3_UTIL_CSGAS) ? 0x8fd8a0ffu : 0xd8dde4ffu;
    draw_quad3d(c, cam, ti->pos, cam_r, cam_u, 2.0f, 2.0f, col, NULL);
  }

  for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; i++) {
    const struct swat3_gas_cloud *gc = &sim->gas_clouds[i];
    if (!gc->active) continue;
    static const float ox[3] = { 0.f, -0.35f, 0.35f };
    static const float oz[3] = { 0.f,  0.25f, -0.25f };
    for (int k = 0; k < 3; k++) {
      struct swat3_vec3 mp = {
        gc->pos.x + gc->radius * ox[k],
        gc->pos.y + 32.f,
        gc->pos.z + gc->radius * oz[k]
      };
      draw_quad3d(c, cam, mp, cam_r, cam_u, gc->radius * 0.25f, 24.f, 0xb8d4c2ffu, NULL);
    }
  }
}

struct npc_tex_ctx {
  const struct swat3_roster_catalog *roster;
  struct swat3_vfs *vfs;
  int skin_idx;
  int camo_idx;
  const char *race;
  int elem_slot;
};

static const char *resolve_npc_tex_cb(const char *base_tex,
                                      char *scratch, size_t scratch_sz,
                                      void *user)
{
  const struct npc_tex_ctx *ctx = user;
  if (!ctx)
    return base_tex;
  return swat3_roster_resolve_tex(ctx->roster, ctx->vfs, ctx->skin_idx,
                                  ctx->camo_idx, ctx->race, ctx->elem_slot,
                                  base_tex, scratch, scratch_sz);
}

static int npc_elem_slot(const struct swat3_sim *sim,
                         const struct swat3_npc *n, int fallback_ord)
{
  if (sim && n && n->officer_id >= 1 && n->officer_id < SWAT3_ROSTER_COUNT) {
    for (int s = 0; s < 5; s++) {
      if (sim->squad_slots[s] == n->officer_id)
        return s;
    }
  }
  if (n) {
    if (strncmp(n->name, "Red 1", 5) == 0)  return 1;
    if (strncmp(n->name, "Red 2", 5) == 0)  return 2;
    if (strncmp(n->name, "Blue 1", 6) == 0) return 3;
    if (strncmp(n->name, "Blue 2", 6) == 0) return 4;
  }
  return (fallback_ord >= 1 && fallback_ord <= 4) ? fallback_ord : 1;
}

static void init_npc_tex_ctx(const struct swat3_sim *sim,
                             struct swat3_tex_cache *tc,
                             const struct swat3_npc *n,
                             int fallback_ord, struct npc_tex_ctx *out)
{
  memset(out, 0, sizeof *out);
  out->roster = &sim->roster;
  out->vfs = tc ? tc->vfs : sim->vfs;
  out->skin_idx = (int)n->skin_idx;
  out->camo_idx = -1;
  out->elem_slot = -1;
  if (n->role == SWAT3_ROLE_OFFICER) {
    int slot = npc_elem_slot(sim, n, fallback_ord);
    uint8_t oid = n->officer_id ? n->officer_id
                : ((slot >= 0 && slot < 5) ? sim->squad_slots[slot] : 0);
    out->camo_idx = active_swat_camo_idx(sim);
    out->elem_slot = slot;
    if (sim->roster.officers && oid < SWAT3_ROSTER_COUNT)
      out->race = sim->roster.officers[oid].race;
  }
}

static const char *npc_slot_status(const struct swat3_sim *sim, uint8_t oid)
{
  if (!sim || !oid)
    return "--";
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (n->active && n->role == SWAT3_ROLE_OFFICER && n->officer_id == oid) {
      if (n->health <= 0 || n->state == SWAT3_NPC_INCAPACITATED)
        return "DWN";
      return (n->health < 100) ? "INJ" : "OK";
    }
  }
  return "--";
}

static void upper_clip(const char *src, char *dst, size_t cap)
{
  if (!dst || cap == 0)
    return;
  size_t i = 0;
  if (src) {
    while (i + 1 < cap && src[i]) {
      char ch = src[i];
      if (ch >= 'a' && ch <= 'z') ch = (char)(ch - ('a' - 'A'));
      dst[i++] = ch;
    }
  }
  dst[i] = '\0';
}

static void format_hud_elem_pair(const struct swat3_sim *sim,
                                 int slot_a, const char *tag_a,
                                 int slot_b, const char *tag_b,
                                 char *out, size_t cap)
{
  char na[12] = "OFF", nb[12] = "OFF";
  const char *sa = "--", *sb = "--";
  if (sim && sim->roster.officers) {
    uint8_t oa = (slot_a >= 0 && slot_a < 5) ? sim->squad_slots[slot_a] : 0;
    uint8_t ob = (slot_b >= 0 && slot_b < 5) ? sim->squad_slots[slot_b] : 0;
    if (oa < SWAT3_ROSTER_COUNT && sim->roster.officers[oa].last[0])
      upper_clip(sim->roster.officers[oa].last, na, 8);
    if (ob < SWAT3_ROSTER_COUNT && sim->roster.officers[ob].last[0])
      upper_clip(sim->roster.officers[ob].last, nb, 8);
    sa = npc_slot_status(sim, oa);
    sb = npc_slot_status(sim, ob);
  }
  snprintf(out, cap, "%s %-7s [%-3s] %s %-7s [%-3s]",
           tag_a, na, sa, tag_b, nb, sb);
}

static void render_in_game(struct swat3_ui *ui, const struct swat3_sim *sim,
                           struct swat3_canvas *c, struct swat3_tex_cache *tc)
{
  if (!sim) {
    swat3_canvas_clear(c, 0x101820ffu);
    return;
  }

  /* Resolve camera pose for local_slot (0 = Element Lead, 1..9 = Co-op Officer) */
  int self_npc_idx = -1;
  if (ui->local_slot > 0) {
    int off_seen = 0;
    for (size_t i = 0; i < sim->nnpcs; i++) {
      if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER) {
        off_seen++;
        if (off_seen == ui->local_slot) {
          self_npc_idx = (int)i;
          break;
        }
      }
    }
  }

  struct swat3_player local=sim->player;
  if(self_npc_idx>=0) {
    const struct swat3_npc *me=&sim->npcs[self_npc_idx];
    local.health = me->health;
    local.kit = me->kit;
    local.walk_phase = 0.f;
  }
  if (!swat3_weapon_get(&sim->weapons, local.kit.active_wpn))
    local.kit.active_wpn = sim->weapons.primary;
  swat3_weapon_id w = local.kit.active_wpn;
  const struct swat3_weapon *gun = &sim->weapons.defs[w];
  struct swat3_camera cam;
  memset(&cam, 0, sizeof cam);
  if (self_npc_idx >= 0) {
    const struct swat3_npc *me = &sim->npcs[self_npc_idx];
    cam.pos.x = me->pos.x;
    cam.pos.y = me->pos.y + 58.0f;
    cam.pos.z = me->pos.z;
    cam.yaw_rad = me->yaw_rad;
    cam.pitch_rad = me->pitch_rad;
    cam.flashlight_on = gun->flashlight;
    cam.flash_blind = sim->flash_blind;
  } else {
    float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
    float rx = fz, rz = -fx;
    float eye_h = sim->player.crouched ? 38.0f : 60.0f;
    cam.pos.x = sim->player.pos.x + rx * sim->player.lean * 12.0f;
    cam.pos.y = sim->player.pos.y + eye_h;
    cam.pos.z = sim->player.pos.z + rz * sim->player.lean * 12.0f;
    cam.yaw_rad = sim->player.yaw_rad;
    cam.pitch_rad = sim->player.pitch_rad;
    cam.roll_rad = sim->player.lean * 0.11f;
    cam.flashlight_on = sim->player.flashlight_on && gun->flashlight;
    cam.flash_blind = sim->flash_blind;
  }
  cam.pitch_rad += local.kit.recoil * (3.14159265f / 180.f);
  cam.fov_y_deg = local.kit.zoomed
      ? atanf(tanf(65.f * (3.14159265f / 360.f)) / gun->zoom) * (360.f / 3.14159265f)
      : 65.f;

  if (sim->loaded == 1) {
    swat3_canvas_draw_scn(
        c, &cam, &sim->scn,
        (const struct swat3_submodel_xfm *)sim->sub_xfms, tc);
  } else {
    swat3_canvas_clear(c, 0x1a2636ffu);
  }

  /* When rendering as a Co-op Officer (local_slot > 0), draw Host Lead in world */
  const struct swat3_gsm *lead_gm = swat3_sim_player_mesh(sim);
  if (self_npc_idx >= 0 && lead_gm) {
    float sy_lead = sim->player.crouched ? 0.65f : 1.0f;
    uint8_t lid = sim->player.officer_id;
    const char *lrace = (sim->roster.officers && lid < SWAT3_ROSTER_COUNT)
                        ? sim->roster.officers[lid].race : "W";
    struct npc_tex_ctx pctx = {
      &sim->roster, tc ? tc->vfs : sim->vfs, sim->player.skin_idx,
      active_swat_camo_idx(sim), lrace, 0
    };
    swat3_canvas_draw_gsm_world_skinned(c, &cam, lead_gm, sim->player.pos,
                                        sim->player.yaw_rad, sy_lead, 0xffffffffu,
                                        tc, resolve_npc_tex_cb, &pctx);
  }

  int reset_anim=!ui->anim_valid||ui->anim_mission!=sim->current_mission||sim->tick<ui->anim_tick;
  int off_ord = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active)
      continue;
    int cur_off_slot = -1;
    if (n->role == SWAT3_ROLE_OFFICER) {
      off_ord++;
      cur_off_slot = off_ord;
    }
    if ((int)i == self_npc_idx)
      continue;
    const struct swat3_gsm *gm = swat3_sim_npc_mesh(sim, n);
    uint32_t tint = 0xffffffffu;
    if (n->role == SWAT3_ROLE_OFFICER) {
      tint = 0xffffffffu;
    } else if (n->role == SWAT3_ROLE_HOSTAGE) {
      tint = 0xf0e4d8ffu;
    } else {
      tint = (n->state == SWAT3_NPC_CUFFED) ? 0x90d898ffu : 0xe8d0c0ffu;
    }
    if (gm) {
      struct npc_tex_ctx ntx;
      init_npc_tex_ctx(sim, tc, n, cur_off_slot, &ntx);
      if(reset_anim) {
        ui->anim[i].pos=n->pos;ui->anim[i].moving=0;
        ui->anim[i].kind=-1;ui->anim[i].started=sim->tick;
        ui->anim[i].previous_kind=-1;
        ui->anim[i].cuff_consumed=0;
        ui->anim[i].death_bones=0;
      } else if(sim->tick!=ui->anim_tick) {
        float dx=n->pos.x-ui->anim[i].pos.x,dz=n->pos.z-ui->anim[i].pos.z;
        ui->anim[i].moving=dx*dx+dz*dz>.01f;ui->anim[i].pos=n->pos;
      }
      int kind=ui->anim[i].moving?SWAT3_CHAR_WALK:SWAT3_CHAR_IDLE;
      if(n->state==SWAT3_NPC_SURRENDERING)kind=SWAT3_CHAR_COMPLY;
      if(n->state==SWAT3_NPC_CUFFED)kind=SWAT3_CHAR_SECURED;
      if(n->state==SWAT3_NPC_INCAPACITATED)kind=SWAT3_CHAR_DIE;
      if(reset_anim||ui->anim_command_generation!=sim->command_generation||
         sim->active_cmd!=SWAT3_CMD_RESTRAIN_SECURE)ui->anim[i].cuff_consumed=0;
      if(n->role==SWAT3_ROLE_OFFICER&&!n->human_controlled&&n->state!=SWAT3_NPC_INCAPACITATED&&
         sim->active_cmd==SWAT3_CMD_RESTRAIN_SECURE) {
        for(size_t j=0;!ui->anim[i].cuff_consumed&&j<sim->nnpcs;j++) {
          const struct swat3_npc *target=&sim->npcs[j];
          float dx=target->pos.x-n->pos.x,dz=target->pos.z-n->pos.z;
          if(target->active&&target->role!=SWAT3_ROLE_OFFICER&&
             (target->state==SWAT3_NPC_SURRENDERING||
              (!reset_anim&&target->state==SWAT3_NPC_CUFFED&&ui->anim[j].last_state!=SWAT3_NPC_CUFFED))&&
             dx*dx+dz*dz<=42*42) {
            /* Only the nearest available officer performs this restraint.
             * Stable index ordering resolves ties deterministically. */
            size_t nearest=i;float distance=dx*dx+dz*dz;
            for(size_t k=0;k<sim->nnpcs;k++) {
              const struct swat3_npc *other=&sim->npcs[k];
              if(!other->active||other->human_controlled||other->role!=SWAT3_ROLE_OFFICER||
                 other->state==SWAT3_NPC_INCAPACITATED)continue;
              float x=target->pos.x-other->pos.x,z=target->pos.z-other->pos.z;
              float d=x*x+z*z;
              if(d<distance||(d==distance&&k<nearest)){nearest=k;distance=d;}
            }
            if(nearest==i) {
              ui->anim[i].cuff_consumed=1;ui->anim[i].cuff_started=sim->tick;
              if(ui->anim[i].kind==SWAT3_CHAR_CUFF)ui->anim[i].started=sim->tick;
            }
          }
        }
        const struct swat3_gsa *cuff=&sim->character_anims[SWAT3_ROLE_OFFICER][SWAT3_CHAR_CUFF];
        if(ui->anim[i].cuff_consumed&&cuff->fps&&
           (double)(sim->tick-ui->anim[i].cuff_started)/SWAT3_TICK_RATE_HZ<
           (double)cuff->nframes/cuff->fps)kind=SWAT3_CHAR_CUFF;
      }
      if(ui->anim[i].kind!=kind) {
        ui->anim[i].death_bones=0;
        ui->anim[i].previous_kind=ui->anim[i].kind;
        ui->anim[i].previous_started=ui->anim[i].started;
        ui->anim[i].kind=kind;ui->anim[i].started=sim->tick;
      }
      struct swat3_bone_pose pose[SWAT3_MAX_BONES];
      struct swat3_vec3 vertices[8192];
      struct swat3_gsm posed=*gm;
      int animated=0;
      if(gm->bones&&gm->npos<=8192&&n->role>=SWAT3_ROLE_OFFICER&&n->role<=SWAT3_ROLE_HOSTAGE) {
        swat3_gsm_bind_pose(gm,pose);
        double secs=(double)(sim->tick-ui->anim[i].started)/SWAT3_TICK_RATE_HZ;
        const struct swat3_gsa *a=&sim->character_anims[n->role][kind];
        animated=swat3_gsa_sample(a,gm,secs,kind==SWAT3_CHAR_IDLE||kind==SWAT3_CHAR_WALK||
                                                kind==SWAT3_CHAR_SECURED,pose)==0;
        int previous=ui->anim[i].previous_kind;
        if (animated && kind!=SWAT3_CHAR_DIE && previous>=0 && previous<SWAT3_CHAR_ANIM_COUNT) {
          float duration=sim->character_transitions[n->role][previous][kind];
          if (duration>0 && secs<duration) {
            struct swat3_bone_pose from[SWAT3_MAX_BONES];
            swat3_gsm_bind_pose(gm,from);
            double at=(double)(ui->anim[i].started-ui->anim[i].previous_started)/SWAT3_TICK_RATE_HZ;
            const struct swat3_gsa *old=&sim->character_anims[n->role][previous];
            if (!swat3_gsa_sample(old,gm,at,previous==SWAT3_CHAR_IDLE||previous==SWAT3_CHAR_WALK||
                                                   previous==SWAT3_CHAR_SECURED,from))
              blend_pose(pose,from,gm->nbones,(float)(secs/duration));
          }
        }
        if(kind==SWAT3_CHAR_DIE&&!animated&&ui->anim[i].death_bones==gm->nbones) {
          memcpy(pose,ui->anim[i].death_pose,gm->nbones*sizeof *pose);
          animated=1;
        }
        if((kind==SWAT3_CHAR_IDLE||kind==SWAT3_CHAR_WALK)&&
           (n->role==SWAT3_ROLE_OFFICER||n->armed)) {
          a=&sim->character_anims[n->role][n->pitch_rad>=0?SWAT3_CHAR_AIM_HIGH:SWAT3_CHAR_AIM_LOW];
          if(a->fps) {
            double aim=fmin(1,fabs(n->pitch_rad)/1.2)*(a->nframes-1)/a->fps;
            animated|=swat3_gsa_sample(a,gm,aim,0,pose)==0;
          }
        }
        animated=animated&&swat3_gsm_skin(gm,pose,vertices,8192)==0;
        if(animated) {
          posed.pos=vertices;
          if(kind==SWAT3_CHAR_DIE) {
            memcpy(ui->anim[i].death_pose,pose,gm->nbones*sizeof *pose);
            ui->anim[i].death_bones=gm->nbones;
          }
        }
      }
      /* With no usable death frame, lay the fallback mesh on the ground.
       * Never pass a standing bind pose to the corpse renderer. */
      if(kind==SWAT3_CHAR_DIE&&!animated) {
        if(!gm->pos||gm->npos>8192)continue;
        for(uint32_t j=0;j<gm->npos;j++) {
          vertices[j]=gm->pos[j];
          vertices[j].y=gm->bmin.y+gm->pos[j].z-gm->bmin.z;
          vertices[j].z=(gm->bmin.z+gm->bmax.z)*.5f+gm->pos[j].y-gm->bmin.y;
        }
        posed.pos=vertices;
      }
      float sy=!animated&&(n->state==SWAT3_NPC_SURRENDERING||n->state==SWAT3_NPC_CUFFED)?.62f:1;
      swat3_canvas_draw_gsm_world_skinned(c,&cam,&posed,n->pos,n->yaw_rad,sy,tint,tc,
                                          resolve_npc_tex_cb,&ntx);
      /* Match the weapon's authored grip to the evaluated hand gripper.
       * Keep the character's origin/bounds: recentering the item would undo
       * the attachment. No weapon or pose state is written to the sim. */
      swat3_weapon_id weapon = n->role == SWAT3_ROLE_OFFICER ? n->kit.active_wpn
                                                            : sim->weapons.suspect;
      const struct swat3_weapon *npc_gun = swat3_weapon_get(&sim->weapons, weapon);
      if ((n->role == SWAT3_ROLE_OFFICER || n->armed) &&
          (kind == SWAT3_CHAR_IDLE || kind == SWAT3_CHAR_WALK) &&
          gm->bones && npc_gun && sim->has_gsm_wpn[weapon]) {
        const struct swat3_gsm *item = &sim->gsm_wpns[weapon];
        if (!animated) swat3_gsm_bind_pose(gm,pose);
        char grip[16];
        snprintf(grip, sizeof grip, "Grip%d", npc_gun->grip);
        if (!swat3_gsm_attach(gm,pose,item,grip,vertices,8192)) {
          struct swat3_gsm attached = *item;
          attached.pos = vertices; attached.bmin = gm->bmin; attached.bmax = gm->bmax;
          swat3_canvas_draw_gsm_world(c,&cam,&attached,n->pos,n->yaw_rad,sy,tint,tc);
        }
      }
    }
  }
  ui->anim_valid=1;ui->anim_tick=sim->tick;ui->anim_mission=sim->current_mission;
  ui->anim_command_generation=sim->command_generation;
  for(size_t i=0;i<sim->nnpcs;i++)ui->anim[i].last_state=sim->npcs[i].state;

  for (size_t d = 0; d < sim->ndrops; d++) {
    swat3_weapon_id weapon = sim->drops[d].wpn;
    if (sim->drops[d].active && !sim->drops[d].secured &&
        swat3_weapon_get(&sim->weapons, weapon) && sim->has_gsm_wpn[weapon]) {
      swat3_canvas_draw_gsm_world(c, &cam, &sim->gsm_wpns[weapon],
                                  sim->drops[d].pos, 0.5f, 0.6f, 0xd0d0d0ffu, tc);
    }
  }

  draw_world_utility_fx(sim, &cam, c, tc);

  if (sim->has_gsm_wpn[w]) {
    float bx = sinf(local.walk_phase) * 0.35f;
    float by = -fabsf(cosf(local.walk_phase)) * 0.25f -
               (local.kit.reload_ticks > 0 ? 3.5f : 0.0f);
    swat3_canvas_draw_gsm_viewmodel(
        c, &sim->gsm_wpns[w], bx, by,
        local.kit.recoil / 5.f, gun->length, gun->render_offset,
        local.kit.muzzle_flash_ticks > 0 ? gun->flash_mul : 0.f, tc);
  }

  /* Both bottom panels plus margins must fit before doubling the glyphs. */
  int asset_hud=render_asset_hud(ui,sim,&local,c,tc);
  int sc = (c->w >= 1360) ? 2 : 1;
  int pad = 10 * sc;

  if (local.kit.optiwand_active) {
    struct swat3_vec3 ow_pos = cam.pos;
    float ow_yaw = cam.yaw_rad;
    if (swat3_items_optiwand_camera(sim, ui->local_slot, cam.pos, cam.yaw_rad,
                                    &ow_pos, &ow_yaw)) {
      unsigned pw = c->w >= 640 ? (unsigned)(160 * sc) : c->w / 4;
      unsigned ph = c->h >= 480 ? (unsigned)(112 * sc) : c->h / 4;
      struct swat3_canvas pip;
      if (pw >= 16 && ph >= 16 && swat3_canvas_init(&pip, pw, ph) == 0) {
        struct swat3_camera ow_cam = cam;
        ow_cam.pos = ow_pos;
        ow_cam.yaw_rad = ow_yaw;
        ow_cam.pitch_rad = 0.0f;
        ow_cam.roll_rad = 0.0f;
        ow_cam.fov_y_deg = 75.0f;
        ow_cam.flashlight_on = 1;
        if (sim->loaded == 1) {
          swat3_canvas_draw_scn(&pip, &ow_cam, &sim->scn,
                                (const struct swat3_submodel_xfm *)sim->sub_xfms, tc);
        } else {
          swat3_canvas_clear(&pip, 0x10221cffu);
        }
        const struct swat3_gsm *pip_lead_gm = swat3_sim_player_mesh(sim);
        if (self_npc_idx >= 0 && pip_lead_gm) {
          float sy_lead = sim->player.crouched ? 0.65f : 1.0f;
          uint8_t lid = sim->player.officer_id;
          const char *lrace = (sim->roster.officers && lid < SWAT3_ROSTER_COUNT)
                              ? sim->roster.officers[lid].race : "W";
          struct npc_tex_ctx pctx = {
            &sim->roster, tc ? tc->vfs : sim->vfs, sim->player.skin_idx,
            active_swat_camo_idx(sim), lrace, 0
          };
          swat3_canvas_draw_gsm_world_skinned(&pip, &ow_cam, pip_lead_gm, sim->player.pos,
                                              sim->player.yaw_rad, sy_lead, 0xffffffffu, tc,
                                              resolve_npc_tex_cb, &pctx);
        }
        int pip_off = 0;
        for (size_t i = 0; i < sim->nnpcs; i++) {
          const struct swat3_npc *n = &sim->npcs[i];
          if (!n->active) continue;
          int cur_slot = -1;
          if (n->role == SWAT3_ROLE_OFFICER) {
            pip_off++;
            cur_slot = pip_off;
          }
          if ((int)i == self_npc_idx) continue;
          const struct swat3_gsm *gm = swat3_sim_npc_mesh(sim, n);
          if (gm) {
            struct npc_tex_ctx ntx;
            init_npc_tex_ctx(sim, tc, n, cur_slot, &ntx);
            float sy_n = (n->state == SWAT3_NPC_SURRENDERING || n->state == SWAT3_NPC_CUFFED)
                         ? 0.62f : 1.0f;
            swat3_canvas_draw_gsm_world_skinned(&pip, &ow_cam, gm, n->pos, n->yaw_rad,
                                                sy_n, 0xd8f0d8ffu, tc,
                                                resolve_npc_tex_cb, &ntx);
          }
        }
        struct swat3_image pimg = { pip.w, pip.h, pip.fb };
        int px = ((int)c->w - (int)pw) / 2;
        int py = pad;
        swat3_canvas_blit_scaled(c, &pimg, px, py, (int)pw, (int)ph, 0);
        swat3_canvas_stroke_rect(c, px, py, (int)pw, (int)ph, 0x56f278ffu);
        swat3_canvas_draw_text(c, px + 4 * sc, py + 4 * sc, sc, 0x56f278ffu, "OPTIWAND");
        swat3_canvas_free(&pip);
      }
    }
  }

  swat3_canvas_fill_rect(c, pad, pad, 316 * sc, 64 * sc, 0x081322c8u);
  swat3_canvas_stroke_rect(c, pad, pad, 316 * sc, 64 * sc, 0x3b6e9effu);
  char hdr[96];
  if (self_npc_idx >= 0) {
    snprintf(hdr, sizeof hdr, asset_hud?"CO-OP SLOT %d":"CO-OP SLOT %d | MODE: %s",
             ui->local_slot,
             sim->roe_mode == SWAT3_ROE_DYNAMIC ? "DYNAMIC" : "STEALTH");
  } else {
    snprintf(hdr, sizeof hdr, asset_hud?"10-DAVID":"10-DAVID | MODE: %s",
             sim->roe_mode == SWAT3_ROE_DYNAMIC ? "DYNAMIC" : "STEALTH");
  }
  swat3_canvas_draw_text(c, pad + 6 * sc, pad + 6 * sc, sc,
                         sim->roe_mode == SWAT3_ROE_DYNAMIC ? 0xff9f43ffu : 0x56ccf2ffu, hdr);
  char red_ln[96], blu_ln[96];
  format_hud_elem_pair(sim, 1, "RED 1", 2, "RED 2", red_ln, sizeof red_ln);
  format_hud_elem_pair(sim, 3, "BLU 1", 4, "BLU 2", blu_ln, sizeof blu_ln);
  swat3_canvas_draw_text(c, pad + 6 * sc, pad + 20 * sc, sc, 0x6fcf97ffu, red_ln);
  swat3_canvas_draw_text(c, pad + 6 * sc, pad + 32 * sc, sc, 0x56ccf2ffu, blu_ln);
  snprintf(hdr, sizeof hdr, "ORDER: %s", swat3_cmd_name(sim->active_cmd));
  swat3_canvas_draw_text(c, pad + 6 * sc, pad + 46 * sc, sc, 0xf2c94cffu, hdr);

  /* Top-right: Live TOC Radio Feed */
  int rw = 300 * sc;
  int rx0 = (int)c->w - rw - pad;
  if (!asset_hud && rx0 > pad + 320 * sc) {
    swat3_canvas_fill_rect(c, rx0, pad, rw, 54 * sc, 0x081322c0u);
    swat3_canvas_stroke_rect(c, rx0, pad, rw, 54 * sc, 0x2d5378ffu);
    int ry = pad + 6 * sc;
    for (int i = 1; i < 4; i++) {
      if(ui->radio_caption[0]) {
        if(i==1)swat3_canvas_draw_text(c,rx0+6*sc,ry,sc,0xd6e8f8ffu,ui->radio_caption);
        break;
      }
      if (sim->radio_log[i][0]) {
        char clip_r[40];
        snprintf(clip_r, sizeof clip_r, "%.35s", sim->radio_log[i]);
        swat3_canvas_draw_text(c, rx0 + 6 * sc, ry, sc, 0xd6e8f8ffu, clip_r);
        ry += 14 * sc;
      }
    }
  }

  /* Left-middle: Classic SWAT 3 Element Command Menu */
  if (ui->cmd_menu_open) {
    int cy = pad + 76 * sc;
    swat3_canvas_fill_rect(c, pad, cy, 218 * sc, 122 * sc, 0x071220c0u);
    swat3_canvas_stroke_rect(c, pad, cy, 218 * sc, 122 * sc, 0x4b79a6ffu);
    swat3_canvas_draw_text(c, pad + 6 * sc, cy + 5 * sc, sc, 0xf2c94cffu,
                           "COMMANDS [TAB/BACK] A:OK");
    for (int k = 0; k < 10; k++) {
      static const char *const extra[] = {"7. Toggle RoE", "8. Flashlight", "9. Crouch", "10. Flashbang"};
      uint32_t cc = ui->cmd_selected == k ? 0xf2c94cffu : 0xc8d8e8ffu;
      swat3_canvas_draw_text(c, pad + 6 * sc, cy + (18 + k * 10) * sc, sc, cc,
                             k < SWAT3_CMD_COUNT ? swat3_cmd_name((enum swat3_elem_cmd)k) : extra[k - SWAT3_CMD_COUNT]);
    }
  }

  /* Center Aimpoint / Tactical Crosshair */
  int cx = (int)c->w / 2, cy = (int)c->h / 2;
  if(!asset_hud) {
    swat3_canvas_fill_rect(c, cx - 10 * sc, cy, 6 * sc, sc, 0x56f278e0u);
    swat3_canvas_fill_rect(c, cx + 5 * sc,  cy, 6 * sc, sc, 0x56f278e0u);
    swat3_canvas_fill_rect(c, cx, cy - 10 * sc, sc, 6 * sc, 0x56f278e0u);
    swat3_canvas_fill_rect(c, cx, cy + 5 * sc,  sc, 6 * sc, 0x56f278e0u);
    swat3_canvas_fill_rect(c, cx, cy, sc, sc, 0xff5252ffu);
  }

  /* Bottom-left: Mission & Arrest Progress */
  int by = (int)c->h - 42 * sc;
  /* 43 glyphs including LIGHT:OFF, plus inset/shadow/border. */
  swat3_canvas_fill_rect(c, pad, by, 360 * sc, 32 * sc, 0x081322c8u);
  swat3_canvas_stroke_rect(c, pad, by, 360 * sc, 32 * sc, 0x3b6e9effu);
  snprintf(hdr, sizeof hdr, "SUSPECTS: %d/%d  CIVILIANS: %d/%d",
           sim->score.suspects_arrested + sim->score.suspects_neutralized,
           sim->score.suspects_total,
           sim->score.hostages_rescued, sim->score.hostages_total);
  swat3_canvas_draw_text(c, pad + 6 * sc, by + 6 * sc, sc, 0xe2eef8ffu, hdr);
  snprintf(hdr, sizeof hdr, "[SPACE] SHOUT  [E] DOOR/CUFF  [F] LIGHT:%s",
           sim->player.flashlight_on ? "ON" : "OFF");
  swat3_canvas_draw_text(c, pad + 6 * sc, by + 18 * sc, sc, 0x9ec5e8ffu, hdr);

  /* Bottom-right: Active Weapon, Ammo, Flashbangs & Health */
  if(!asset_hud) {
    int aw = 276 * sc;
    int ax = (int)c->w - aw - pad;
    swat3_canvas_fill_rect(c, ax, by, aw, 32 * sc, 0x081322c8u);
    swat3_canvas_stroke_rect(c, ax, by, aw, 32 * sc, 0x3b6e9effu);
    swat3_canvas_draw_text(c, ax + 6 * sc, by + 6 * sc, sc, 0xf2c94cffu,
                         gun->name);
    snprintf(hdr, sizeof hdr, "AMMO %02d/%03d | BANG:%d | HP:%d%%",
           local.kit.mag_ammo[local.kit.ammo_slot][w],
           local.kit.reserve_ammo[local.kit.ammo_slot][w], local.kit.flashbangs, local.health);
    swat3_canvas_draw_text(c, ax + 6 * sc, by + 18 * sc, sc, 0xe2eef8ffu, hdr);

    if (c->h >= 240 && local.kit.active_util < SWAT3_UTIL_COUNT) {
      int uy = by - 15 * sc;
      swat3_canvas_fill_rect(c, ax, uy, aw, 13 * sc, 0x081322c0u);
      swat3_canvas_stroke_rect(c, ax, uy, aw, 13 * sc, 0x2d5378ffu);
      snprintf(hdr, sizeof hdr, "UTIL: %s x%u%s",
               swat3_util_name((enum swat3_util_id)local.kit.active_util),
               (unsigned)local.kit.util_counts[local.kit.active_util],
               (local.kit.active_util == SWAT3_UTIL_OPTIWAND && local.kit.optiwand_active)
               ? " [ON]" : "");
      swat3_canvas_draw_text(c, ax + 6 * sc, uy + 3 * sc, sc, 0x9ec5e8ffu, hdr);
    }
  }

  if (local.kit.channel_kind != SWAT3_CHAN_NONE && local.kit.channel_ticks > 0) {
    double cfg_sec = (local.kit.channel_kind == SWAT3_CHAN_SEMTEX)
                     ? (double)sim->ballistics.cfg.c2_apply_time
                     : (double)sim->ballistics.cfg.toolkit_time;
    int tot = (local.kit.channel_kind == SWAT3_CHAN_SEMTEX) ? 75 : 150;
    if (isfinite(cfg_sec) && cfg_sec > 0.0) {
      double raw = cfg_sec * (double)SWAT3_TICK_RATE_HZ;
      tot = (raw <= 1.0) ? 1 : (raw >= 1800.0) ? 1800 : (int)lround(raw);
    }
    if ((int)local.kit.channel_ticks > tot)
      tot = (int)local.kit.channel_ticks;
    int pct = ((tot - (int)local.kit.channel_ticks) * 100) / tot;
    if (pct < 0) pct = 0; else if (pct > 100) pct = 100;
    int bw = 160 * sc, bh = 12 * sc;
    int bx0 = cx - bw / 2, by0 = by - 32 * sc;
    swat3_canvas_fill_rect(c, bx0, by0, bw, bh, 0x081322d0u);
    swat3_canvas_fill_rect(c, bx0 + 2 * sc, by0 + 2 * sc,
                           ((bw - 4 * sc) * pct) / 100, bh - 4 * sc, 0x56f278ffu);
    swat3_canvas_stroke_rect(c, bx0, by0, bw, bh, 0xf2c94cffu);
  }
}

static void append_str_bounded(char *out, size_t out_sz, size_t *pos, const char *s)
{
  if (!out || !out_sz || !pos || !s)
    return;
  while (*s && *pos + 1 < out_sz)
    out[(*pos)++] = *s++;
  out[*pos] = '\0';
}

static void format_edit_field_label(char *out, size_t out_sz,
                                    int btn_w, int focused,
                                    const char *full_prefix,
                                    const char *compact_prefix,
                                    const char *val, size_t field_max)
{
  if (!out || out_sz == 0)
    return;
  out[0] = '\0';
  if (!val)
    val = "";
  int tx_pad = btn_w < 170 ? 4 : 8;
  int max_px = btn_w - tx_pad - 2;
  size_t max_chars = (max_px > 1) ? (size_t)((max_px - 1) / 8) : 0u;
  const char *mark = focused ? "* " : "  ";
  const char *pfx = full_prefix;
  if (2u + strlen(full_prefix) + field_max > max_chars)
    pfx = compact_prefix;
  size_t hlen = strlen(mark) + strlen(pfx);
  size_t vlen = strlen(val);
  size_t pos = 0;
  if (max_chars > 0u && max_chars <= hlen + 1u) {
    size_t skip = (vlen > max_chars) ? (vlen - max_chars) : 0u;
    append_str_bounded(out, out_sz, &pos, val + skip);
    return;
  }
  append_str_bounded(out, out_sz, &pos, mark);
  append_str_bounded(out, out_sz, &pos, pfx);
  if (max_chars == 0u || hlen + vlen <= max_chars) {
    append_str_bounded(out, out_sz, &pos, val);
    return;
  }
  size_t vis_val = max_chars - hlen - 1u;
  size_t skip = (vlen > vis_val) ? (vlen - vis_val) : 0u;
  append_str_bounded(out, out_sz, &pos, "<");
  append_str_bounded(out, out_sz, &pos, val + skip);
}

void swat3_ui_render(struct swat3_ui *ui, const struct swat3_sim *sim,
                     const struct swat3_settings *settings,
                     struct swat3_canvas *c,
                     struct swat3_tex_cache *tc)
{
  if (!ui || !c)
    return;
  ui->nbtns = 0;
  ui->btns_screen = ui->screen;
  if (ui->last_w != (int)c->w || ui->last_h != (int)c->h)
    ui->briefing_scroll = 0;
  ui->last_w = (int)c->w;
  ui->last_h = (int)c->h;

  if (ui->screen == SWAT3_UI_IN_GAME) {
    render_in_game(ui, sim, c, tc);
    return;
  }

  int sc = (c->w >= 640) ? 2 : 1;
  int bx = (int)c->w / 10;
  int bw = (int)c->w * 56 / 100;
  if (bw < 140) bw = (int)c->w - 20;
  int bh = 22 * sc;

  if (ui->screen == SWAT3_UI_MOVIE_UNAVAILABLE) {
    swat3_canvas_clear(c, 0x081322ff);
    swat3_canvas_draw_text(c, bx, (int)c->h/4, sc, 0xf2c94cff,
                           "MOVIE UNAVAILABLE");
    draw_wrapped_text(c, bx, (int)c->h/4 + 30*sc, (int)c->w-2*bx,
                  1, 0xdde8f5ff, ui->movie_name, 0, 11);
    draw_wrapped_text(c, bx, (int)c->h/2, (int)c->w-2*bx,
                  1, 0xdde8f5ff, "This movie cannot be played. You can continue without it.", 0, 11);
    add_btn(ui, 0, bx, (int)c->h*3/4, bw, bh, "CONTINUE");
    draw_btns(ui,c,sc);
  } else if (ui->screen == SWAT3_UI_MAIN_MENU) {
    if (render_asset_main(ui,c,tc)) return;
    draw_shell_bg(c, tc, "SWATDATA/Shellart/MainMenu/menumenu_background.bmp");
    swat3_canvas_fill_rect(c, bx - 10, (int)c->h / 10, (int)c->w - bx * 2 + 20,
                           34 * sc, 0x091628d8u);
    swat3_canvas_stroke_rect(c, bx - 10, (int)c->h / 10, (int)c->w - bx * 2 + 20,
                             34 * sc, 0xf2c94cffu);
    swat3_canvas_draw_text(c, bx, (int)c->h / 10 + 6 * sc, sc, 0xf2c94cffu,
                           "SWAT 3: CLOSE QUARTERS BATTLE (GOTY)");
    swat3_canvas_draw_text(c, bx, (int)c->h / 10 + 19 * sc, 1, 0xa8ccf0ffu,
                           "LAPD METROPOLITAN DIVISION D-PLATOON | NATIVE LINUX X86_64 & ARM64 PORT");

    int y0 = (int)c->h * 32 / 100;
    add_btn(ui, 0, bx, y0 + 0 * (bh + 8), bw, bh, "SINGLE MISSION (28 MAPS)");
    add_btn(ui, 1, bx, y0 + 1 * (bh + 8), bw, bh, "CAREER MODE (D-PLATOON)");
    add_btn(ui, 2, bx, y0 + 2 * (bh + 8), bw, bh, "SELF-HOSTED CO-OP / LAN");
    add_btn(ui, 3, bx, y0 + 3 * (bh + 8), bw, bh, "TACTICAL & INPUT OPTIONS");
    add_btn(ui, 4, bx, y0 + 4 * (bh + 8), bw, bh, "OVER AND OUT (EXIT)");
    draw_btns(ui, c, sc > 1 ? 2 : 1);
  } else if (ui->screen == SWAT3_UI_MISSION_SELECT) {
    draw_shell_bg(c, tc, "SWATDATA/Shellart/PreAssault/PreBriefing/PreBrief_background.bmp");
    const struct swat3_mission_entry *me =
        (sim && sim->nmissions > 0) ? &sim->missions[ui->mission_cursor % sim->nmissions] : NULL;

    int pad = 20;
    swat3_canvas_fill_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x081322ddU);
    swat3_canvas_stroke_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x4b79a6ffu);
    swat3_canvas_draw_text(c, pad + 14, pad + 12, sc, 0xf2c94cffu,
                           "LAPD TOC MISSION BRIEFING & DISPATCH");

    int by0 = (int)c->h - pad - (bh + 6) * 3 - 6;
    int hw = ((int)c->w - pad * 2 - 36) / 2;
    add_btn(ui, 0, pad + 14, by0, hw, bh, "< PREV MISSION");
    add_btn(ui, 1, pad + 22 + hw, by0, hw, bh, "NEXT MISSION >");
    ui->briefing_scroll_max = 0;
    if (me) {
      int left = pad + 14;
      int title_rows = draw_wrapped_text(c, left, pad + 38, (int)c->w - 2 * left,
                                        1, 0x6fcf97ffu, me->title, 0, 4);
      int top = pad + 44 + title_rows * 10;
      int sw = (int)c->w * 34 / 100;
      int sx = (int)c->w - sw - pad - 16;
      int visible = (by0 - top - 4) / 10;
      if (visible > 0) {
        int rows = draw_wrapped_text(c, left, top, sx - left - 8, 1, 0xdde8f5ffu,
                                     me->briefing, ui->briefing_scroll, visible);
        if (rows > visible) {
          ui->briefing_scroll_max = rows - visible;
          add_btn(ui, 5, sx, by0 - 24, sw / 2 - 2, 20, "UP");
          add_btn(ui, 6, sx + sw / 2 + 2, by0 - 24, sw / 2 - 2, 20, "DOWN");
        }
      }
      const char *bitmap = me->estab_bmp[0] ? me->estab_bmp : me->slide_bmp;
      const struct swat3_image *sl = swat3_tex_cache_get(tc, bitmap, 0);
      if (sl && sl->w && sl->h) {
        int sh = sw * (int)sl->h / (int)sl->w;
        int available = by0 - top - (ui->briefing_scroll_max ? 28 : 4);
        if (sh > available) {
          sh = available;
          sw = sh * (int)sl->w / (int)sl->h;
        }
        if (sw > 0 && sh > 0) {
          swat3_canvas_blit_scaled(c, sl, sx, top, sw, sh, 0);
          swat3_canvas_stroke_rect(c, sx, top, sw, sh, 0xf2c94cffu);
        }
      }
    }

    static const struct shell_button brief_buttons[]={
      {2,522,509,"SWATDATA/Shellart/PreAssault/PreBriefing/PreGear_button.bmp"},
      {3,630,509,"SWATDATA/Shellart/PreAssault/PreBriefing/PreAD_button.bmp"},
      {4,59,529,"PreBrief_Metro_button.bmp"}};
    draw_btns(ui,c,1);
    if (shell_buttons(ui,c,tc,brief_buttons,3)) return;
    add_btn(ui, 2, pad + 14, by0 + bh + 6, hw, bh, "ARMORY & ELEMENT KIT");
    add_btn(ui, 3, pad + 22 + hw, by0 + bh + 6, hw, bh, "DEPLOY ELEMENT >>");
    add_btn(ui, 4, pad + 14, by0 + (bh + 6) * 2, hw, bh, "BACK TO MAIN MENU");
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_ARMORY) {
    draw_shell_bg(c, tc, "SWATDATA/Shellart/Metro/Gear/Gear_background.bmp");
    int pad = 24;
    swat3_canvas_fill_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x081322d8u);
    swat3_canvas_stroke_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x4b79a6ffu);
    swat3_canvas_draw_text(c, pad + 14, pad + 14, sc, 0xf2c94cffu,
                           "D-PLATOON ARMORY & ELEMENT LOADOUT");
    swat3_canvas_draw_text(c, pad + 14, pad + 34, 1, 0x9ec5e8ffu,
                           c->w >= 640
                           ? "TACTICAL KIT: BANGx4 CSx2 CHEMx6 C2x2 | TOOLKIT CUFFS OPTIWAND"
                           : "KIT: BANGx4 CSx2 C2x2 TOOLKIT");

    swat3_weapon_id primary = ui->chosen_primary;
    swat3_weapon_id sidearm = ui->chosen_sidearm;
    const struct swat3_weapon_catalog *weapons = sim ? &sim->weapons : NULL;
    if (weapons && primary == SWAT3_NO_WEAPON) primary = weapons->primary;
    if (weapons && sidearm == SWAT3_NO_WEAPON) sidearm = weapons->sidearm;
    const char *preview = swat3_weapon_preview(swat3_weapon_get(weapons, primary));
    const struct swat3_image *wb = NULL;
    if (tc && preview) {
      char path[96];
      snprintf(path, sizeof path, "SWATDATA/Shellart/Metro/Gear/gear_%s_Beauty.bmp", preview);
      wb = swat3_tex_cache_get(tc, path, 1);
    }
    if (wb) {
      int iw = (int)c->w * 38 / 100, ih = iw * 5 / 8;
      int ix = (int)c->w - iw - pad - 18, iy = pad + 54;
      swat3_canvas_fill_rect(c, ix, iy, iw, ih, 0x0b1626f0u);
      swat3_canvas_blit_scaled(c, wb, ix, iy, iw, ih, 1);
      swat3_canvas_stroke_rect(c, ix, iy, iw, ih, 0xf2c94cffu);
    }

    /* Element officer face portraits (stay strictly above y0 so Armory buttons stay clear) */
    for (int f = 0; f < 4; f++) {
      int fx0, fy0, fw, fh;
      armory_face_rect((int)c->w, (int)c->h, f, &fx0, &fy0, &fw, &fh);
      uint8_t oid = sim ? sim->squad_slots[f + 1] : 0;
      const char *mug = (sim && sim->roster.officers && oid < SWAT3_ROSTER_COUNT)
                        ? sim->roster.officers[oid].mugshot : NULL;
      char mpath[32];
      format_face_bmp(mug, mpath, sizeof mpath);
      const struct swat3_image *fi = tc ? swat3_tex_cache_get(tc, mpath, 0) : NULL;
      if (fi) {
        swat3_canvas_blit_scaled(c, fi, fx0, fy0, fw, fh, 0);
        swat3_canvas_stroke_rect(c, fx0, fy0, fw, fh, 0x56ccf2ffu);
      }
    }
    if (sim && (int)c->h >= 300) {
      int rfx, rfy, rfw, rfh;
      armory_face_rect((int)c->w, (int)c->h, 0, &rfx, &rfy, &rfw, &rfh);
      if (rfy + rfh + 14 < (int)c->h / 2 + 10) {
        const char *cname = active_swat_camo_name(sim, "Navy");
        char rinfo[96];
        snprintf(rinfo, sizeof rinfo, "SQUAD %u | CAMO: %.24s | [R/TAP FACE: ROSTER]",
                 (unsigned)sim->squad_id, cname);
        draw_text_clipped(c, pad + 14, rfy + rfh + 4, 1, 0x9ec5e8ffu,
                          (int)c->w - pad * 2 - 28, rinfo);
      }
    }

    char wlbl[112], slbl[112], rlbl[96];
    snprintf(wlbl, sizeof wlbl, "PRIMARY: %.102s", swat3_weapon_name(weapons, primary));
    snprintf(slbl, sizeof slbl, "SIDEARM: %.102s", swat3_weapon_name(weapons, sidearm));
    snprintf(rlbl, sizeof rlbl, "ASSAULT POSTURE: %s",
             ui->chosen_roe == SWAT3_ROE_DYNAMIC ? "DYNAMIC" : "STEALTH");
    int y0 = (int)c->h / 2 + 10;
    add_btn(ui, 0, pad + 14, y0, bw + 60, bh, wlbl);
    add_btn(ui, 1, pad + 14, y0 + bh + 8, bw + 60, bh, rlbl);
    add_btn(ui, 4, pad + 14, y0 + (bh + 8) * 2, bw + 60, bh, slbl);
    static const struct shell_button gear_buttons[]={
      {2,364,515,"SWATDATA/Shellart/Metro/AD.BMP"},
      {3,39,515,"SWATDATA/Shellart/Metro/MAP.BMP"}};
    draw_btns(ui,c,1);
    if (shell_buttons(ui,c,tc,gear_buttons,2)) return;
    add_btn(ui, 2, pad + 14, y0 + (bh + 8) * 3, bw + 60, bh, "LAUNCH MISSION >>");
    add_btn(ui, 3, pad + 14, y0 + (bh + 8) * 4, bw + 60, bh, "BACK TO BRIEFING");
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_MULTIPLAYER) {
    draw_shell_bg(c, tc, "SWATDATA/Shellart/Multiplayer/LanUI/Call_Up/Callup_Lan_back.bmp");
    int pad = 28;
    swat3_canvas_fill_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x081322dcU);
    swat3_canvas_stroke_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x4b79a6ffu);
    swat3_canvas_draw_text(c, pad + 14, pad + 14, sc, 0xf2c94cffu,
                           "SELF-HOSTED CO-OP & LAN MULTIPLAYER (NO MASTER SERVER)");
    swat3_canvas_draw_text(c, pad + 14, pad + 48, 1, 0x6fcf97ffu, ui->mp_status);
    swat3_canvas_draw_text(c, pad + 14, pad + 68, 1, 0xdde8f5ffu,
                           "Modes: 5-Officer Co-op | 10-Player Team CQB | Direct IP:Port + LAN UDP :27963");
    int y0 = pad + 108;
    add_btn(ui, 0, pad + 14, y0, bw + 80, bh, "HOST CO-OP LISTEN SERVER (:27960) & DEPLOY");
    add_btn(ui, 1, pad + 14, y0 + bh + 10, bw + 80, bh, "JOIN DIRECT IP (127.0.0.1:27960)");
    add_btn(ui, 2, pad + 14, y0 + (bh + 10) * 2, bw + 80, bh, "BACK TO MAIN MENU");
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_OPTIONS) {
    draw_shell_bg(c, tc, "SWATDATA/Shellart/Options/Op_background.bmp");
    int pad = 28;
    swat3_canvas_fill_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x081322dcU);
    swat3_canvas_stroke_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x4b79a6ffu);
    swat3_canvas_draw_text(c, pad + 14, pad + 14, sc, 0xf2c94cffu,
                           "TACTICAL, CONTROLLER & RENDERING OPTIONS");
    char albl[96], flbl[96];
    snprintf(albl, sizeof albl, "CONTROLLER AIM ASSIST (MAPPING ONLY): %s",
             settings ? swat3_aim_assist_name(settings->aim_assist) : "auto");
    snprintf(flbl, sizeof flbl, "DISPLAY FULLSCREEN: %s  |  MENUS-ONLY TOUCH: ENABLED",
             (settings && settings->fullscreen) ? "ON" : "OFF");
    int y0 = pad + 68;
    add_btn(ui, 0, pad + 14, y0, bw + 120, bh, albl);
    add_btn(ui, 1, pad + 14, y0 + bh + 10, bw + 120, bh, flbl);
    add_btn(ui, 2, pad + 14, y0 + (bh + 10) * 2, bw + 120, bh, "SAVE & RETURN TO MAIN MENU");
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_DEBRIEF) {
    draw_shell_bg(c, tc, sim&&sim->player.health<=0?
      "SWATDATA/Shellart/Debrief/Debrief_Failed_Backg.bmp":
      "SWATDATA/Shellart/Debrief/Debrief_Succ_Backg.bmp");
    int pad = 28;
    swat3_canvas_fill_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h/2, 0x081322e0u);
    swat3_canvas_stroke_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h/2, 0xf2c94cffu);
    swat3_canvas_draw_text(c, pad + 16, pad + 16, sc, 0xf2c94cffu,
                           "LAPD D-PLATOON AFTER-ACTION DEBRIEFING REPORT");
    if (sim) {
      char ln[128];
      int ly = pad + 54;
      snprintf(ln, sizeof ln, "Suspects Restrained (Alive) : %d / %d",
               sim->score.suspects_arrested, sim->score.suspects_total);
      swat3_canvas_draw_text(c, pad + 16, ly, 1, 0x6fcf97ffu, ln); ly += 18;
      snprintf(ln, sizeof ln, "Suspects Incapacitated      : %d",
               sim->score.suspects_neutralized);
      swat3_canvas_draw_text(c, pad + 16, ly, 1, 0xdde8f5ffu, ln); ly += 18;
      snprintf(ln, sizeof ln, "Civilians Rescued Unharmed  : %d / %d",
               sim->score.hostages_rescued, sim->score.hostages_total);
      swat3_canvas_draw_text(c, pad + 16, ly, 1, 0x56ccf2ffu, ln); ly += 18;
      snprintf(ln, sizeof ln, "Weapons Secured / TOC Evacs : %d / %d",
               sim->score.evidence_secured, sim->score.toc_reports);
      swat3_canvas_draw_text(c, pad + 16, ly, 1, 0xdde8f5ffu, ln); ly += 18;
      snprintf(ln, sizeof ln, "Rules of Engagement Penalty : -%d pts",
               sim->score.roe_penalties);
      swat3_canvas_draw_text(c, pad + 16, ly, 1, 0xff9f43ffu, ln); ly += 24;
      snprintf(ln, sizeof ln, "LEADERSHIP RATING: %d / 100  (%s)",
               sim->score.total_score,
               sim->score.total_score >= 85 ? "DISTINGUISHED" : "QUALIFIED");
      swat3_canvas_draw_text(c, pad + 16, ly, sc, 0xf2c94cffu, ln);
    }
    static const struct shell_button debrief_buttons[]={
      {0,650,519,"SWATDATA/Shellart/Debrief/Debrief_Metro_button.bmp"},
      {2,650,480,"SWATDATA/Shellart/Debrief/Debrief_Restart_button.bmp"}};
    if (shell_buttons(ui,c,tc,debrief_buttons,2)) return;
    int y0 = (int)c->h - pad - (bh + 10) * 3 - 8;
    add_btn(ui, 0, pad + 16, y0, bw + 40, bh, "NEXT ASSIGNMENT >>");
    add_btn(ui, 1, pad + 16, y0 + bh + 10, bw + 40, bh, "RETURN TO HEADQUARTERS");
    add_btn(ui, 2, pad + 16, y0 + (bh + 10)*2, bw + 40, bh, "RESTART MISSION");
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_ROSTER) {
    draw_shell_bg(c, tc, "SWATDATA/Shellart/Metro/Element/Element_background.bmp");
    int compact = ((int)c->w < 520);
    int pad = (int)c->h >= 400 ? 20 : 6;
    int in_x = pad + ((int)c->w >= 480 ? 12 : 4);
    swat3_canvas_fill_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x081322e0u);
    swat3_canvas_stroke_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x4b79a6ffu);
    {
      int hdr_max = (int)c->w - pad - in_x - 4;
      const char *hdr = (int)c->w < 480 ? "D-PLATOON ROSTER & CAMO"
                                        : "D-PLATOON ELEMENT ROSTER & UNIFORM CAMO";
      int hsc = (sc > 1 && hdr_max >= 39 * 16 + 2) ? sc : 1;
      draw_text_clipped(c, in_x, pad + ((int)c->h >= 400 ? 10 : 4),
                        hsc, 0xf2c94cffu, hdr_max, hdr);
    }

    int inner_w = (int)c->w - in_x - pad - 4;
    int lw = compact ? (inner_w * 52 / 100) : (((int)c->w - pad * 2) * 48 / 100);
    if (!compact && lw < 180)
      lw = 180;
    int rbh = (int)c->h >= 480 ? 22 : ((int)c->h >= 360 ? 18 : 15);
    int gap = (int)c->h >= 400 ? 3 : 2;
    int ry0 = pad + ((int)c->h >= 400 ? (26 + (sc > 1 ? 8 : 0)) : 14);

    static const char *const slot_labels[5] = {
      "LEAD", "RED1", "RED2", "BLU1", "BLU2"
    };
    char blbl[112];
    unsigned sq_id = sim ? (unsigned)sim->squad_id : 1u;
    if (compact)
      snprintf(blbl, sizeof blbl, "SQUAD: %u (1-6)", sq_id);
    else
      snprintf(blbl, sizeof blbl, "SQUAD: %u (TAP CYCLE 1-6)", sq_id);
    add_btn(ui, 0, in_x, ry0, lw, rbh, blbl);

    for (int s = 0; s < 5; s++) {
      uint8_t oid = (sim && sim->squad_slots[s] < SWAT3_ROSTER_COUNT)
                    ? sim->squad_slots[s] : 0;
      const struct swat3_officer_def *o = (sim && sim->roster.officers)
                                        ? &sim->roster.officers[oid] : NULL;
      if (o && compact)
        snprintf(blbl, sizeof blbl, "%s:%c %.20s", slot_labels[s], o->rank, o->last);
      else if (o && o->nick[0])
        snprintf(blbl, sizeof blbl, "%s:%c %.20s \"%.32s\"",
                 slot_labels[s], o->rank, o->last, o->nick);
      else if (o)
        snprintf(blbl, sizeof blbl, "%s:%c %.20s", slot_labels[s], o->rank, o->last);
      else
        snprintf(blbl, sizeof blbl, "%s: #%u", slot_labels[s], (unsigned)oid);
      add_btn(ui, 1 + s, in_x, ry0 + (s + 1) * (rbh + gap), lw, rbh, blbl);
    }

    const char *cname = active_swat_camo_name(sim, "Default");
    snprintf(blbl, sizeof blbl, "CAMO: %.96s", cname);
    add_btn(ui, 6, in_x, ry0 + 6 * (rbh + gap), lw, rbh, blbl);

    int insp_slot = (ui->roster_slot >= 0 && ui->roster_slot < 5) ? ui->roster_slot : 0;
    if (compact)
      snprintf(blbl, sizeof blbl, "INSPECT: %s", slot_labels[insp_slot]);
    else
      snprintf(blbl, sizeof blbl, "INSPECT SLOT: %s", slot_labels[insp_slot]);
    add_btn(ui, 7, in_x, ry0 + 7 * (rbh + gap), lw, rbh, blbl);
    add_btn(ui, 8, in_x, ry0 + 8 * (rbh + gap), lw, rbh,
            compact ? "EDIT PROFILE" : "EDIT OFFICER PROFILE");
    add_btn(ui, 9, in_x, ry0 + 9 * (rbh + gap), lw, rbh,
            compact ? "RESET DEFAULT" : "RESET OFFICER DEFAULT");
    add_btn(ui, 10, in_x, ry0 + 10 * (rbh + gap), lw, rbh,
            compact ? "BACK" : "BACK TO LOADOUT");
    draw_btns(ui, c, 1);

    int rx = in_x + (compact ? 6 : 12) + lw;
    int rw = (int)c->w - pad - rx - (compact ? 4 : 10);
    if (rw >= 96 && sim && sim->roster.officers) {
      int r_right = rx + rw;
      uint8_t oid = sim->squad_slots[insp_slot];
      const struct swat3_officer_def *o = (oid < SWAT3_ROSTER_COUNT)
                                        ? &sim->roster.officers[oid] : &sim->roster.officers[0];
      char mpath[32];
      format_face_bmp(o->mugshot, mpath, sizeof mpath);
      const struct swat3_image *fi = tc ? swat3_tex_cache_get(tc, mpath, 0) : NULL;
      int iy = ry0;
      char info[128];
      if (compact) {
        int fw = 28, fh = 34;
        if (fi) {
          swat3_canvas_blit_scaled(c, fi, rx, iy, fw, fh, 0);
          swat3_canvas_stroke_rect(c, rx, iy, fw, fh, 0xf2c94cffu);
        }
        int tx = fi ? (rx + fw + 4) : rx;
        int beside_w = r_right - tx;
        snprintf(info, sizeof info, "%.20s", o->last);
        draw_text_clipped(c, tx, iy + 2, 1, 0xf2c94cffu, beside_w, info);
        snprintf(info, sizeof info, "%.20s", o->first);
        draw_text_clipped(c, tx, iy + 12, 1, 0xdde8f5ffu, beside_w, info);
        snprintf(info, sizeof info, "CS:%.8s RK:%c",
                 o->callsign[0] ? o->callsign : "-", o->rank);
        draw_text_clipped(c, tx, iy + 22, 1, 0x56ccf2ffu, beside_w, info);

        int dy = fi ? (iy + fh + 4) : (iy + 34);
        snprintf(info, sizeof info, "NICK:\"%.32s\"", o->nick);
        draw_text_clipped(c, rx, dy, 1, 0x6fcf97ffu, rw, info);
        snprintf(info, sizeof info, "SQ:%u YR:%u RC:%.3s",
                 (unsigned)o->squad, (unsigned)o->years, o->race);
        draw_text_clipped(c, rx, dy + 10, 1, 0xdde8f5ffu, rw, info);
        snprintf(info, sizeof info, "MK:%u ST:%u AG:%u",
                 (unsigned)o->marksmanship, (unsigned)o->stress, (unsigned)o->aggression);
        draw_text_clipped(c, rx, dy + 20, 1, 0x56ccf2ffu, rw, info);
        snprintf(info, sizeof info, "MED:%u/%u/%u/%u",
                 (unsigned)o->medals[0], (unsigned)o->medals[1],
                 (unsigned)o->medals[2], (unsigned)o->medals[3]);
        draw_text_clipped(c, rx, dy + 30, 1, 0xff9f43ffu, rw, info);

        int bio_y = dy + 42;
        int bio_rows = ((int)c->h - pad - bio_y - 4) / 10;
        if (bio_rows > 0)
          (void)draw_wrapped_text(c, rx, bio_y, rw, 1, 0xdde8f5ffu, o->bio, 0, bio_rows);
      } else {
        if (fi) {
          swat3_canvas_blit_scaled(c, fi, rx, iy, 64, 76, 0);
          swat3_canvas_stroke_rect(c, rx, iy, 64, 76, 0xf2c94cffu);
        }
        int tx = fi ? (rx + 72) : rx;
        int beside_w = r_right - tx;
        snprintf(info, sizeof info, "%.20s %.20s", o->first, o->last);
        draw_text_clipped(c, tx, iy + 2, 1, 0xf2c94cffu, beside_w, info);
        snprintf(info, sizeof info, "CS:%.8s  RK:%c  SQ:%u",
                 o->callsign[0] ? o->callsign : "-", o->rank, (unsigned)o->squad);
        draw_text_clipped(c, tx, iy + 16, 1, 0xdde8f5ffu, beside_w, info);
        snprintf(info, sizeof info, "SER:%06u YRS:%u",
                 (unsigned)o->serial, (unsigned)o->years);
        draw_text_clipped(c, tx, iy + 30, 1, 0xdde8f5ffu, beside_w, info);
        snprintf(info, sizeof info, "RC:%.3s MK:%u ST:%u AG:%u",
                 o->race, (unsigned)o->marksmanship,
                 (unsigned)o->stress, (unsigned)o->aggression);
        draw_text_clipped(c, tx, iy + 44, 1, 0x56ccf2ffu, beside_w, info);
        snprintf(info, sizeof info, "MED V:%u PM:%u PS:%u UC:%u",
                 (unsigned)o->medals[0], (unsigned)o->medals[1],
                 (unsigned)o->medals[2], (unsigned)o->medals[3]);
        draw_text_clipped(c, tx, iy + 58, 1, 0xff9f43ffu, beside_w, info);

        int nick_y = fi ? (iy + 80) : (iy + 72);
        snprintf(info, sizeof info, "NICK: \"%.32s\"", o->nick);
        draw_text_clipped(c, rx, nick_y, 1, 0x6fcf97ffu, rw, info);

        int bio_y = nick_y + 14;
        int bio_rows = ((int)c->h - pad - bio_y - 6) / 10;
        if (bio_rows > 0)
          (void)draw_wrapped_text(c, rx, bio_y, rw, 1, 0xdde8f5ffu, o->bio, 0, bio_rows);
      }
    }
  } else if (ui->screen == SWAT3_UI_EDIT_OFFICER) {
    draw_shell_bg(c, tc, "SWATDATA/Shellart/Metro/Element/Element_background.bmp");
    int pad = (int)c->h >= 400 ? 28 : 6;
    int in_x = pad + ((int)c->w >= 480 ? 14 : 4);
    swat3_canvas_fill_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x081322e4u);
    swat3_canvas_stroke_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0xf2c94cffu);
    {
      int hdr_max = (int)c->w - pad - in_x - 4;
      const char *hdr = (int)c->w < 480 ? "EDIT OFFICER PROFILE"
                                        : "EDIT OFFICER PROFILE (TYPE TEXT FOR SELECTED FIELD)";
      int hsc = (sc > 1 && hdr_max >= 50 * 16 + 2) ? sc : 1;
      draw_text_clipped(c, in_x, pad + ((int)c->h >= 400 ? 14 : 5),
                        hsc, 0xf2c94cffu, hdr_max, hdr);
    }
    size_t rcnt = 0;
    const char *const *races = swat3_roster_races(&rcnt);
    const char *rc_str = (races && ui->edit_race_idx >= 0 && (size_t)ui->edit_race_idx < rcnt)
                         ? races[ui->edit_race_idx] : "W";
    int ew = (int)c->w - in_x * 2;
    int ebh = (int)c->h >= 480 ? 24 : 18;
    int ey0 = pad + ((int)c->h >= 400 ? 42 : 16);
    int eg = (int)c->h >= 400 ? 4 : 3;
    char blbl[112];
    format_edit_field_label(blbl, sizeof blbl, ew, ui->edit_field == 0,
                            "LAST NAME (<=20) : ", "L:", ui->edit_last, 20u);
    add_btn(ui, 0, in_x, ey0, ew, ebh, blbl);
    format_edit_field_label(blbl, sizeof blbl, ew, ui->edit_field == 1,
                            "FIRST NAME (<=20): ", "F:", ui->edit_first, 20u);
    add_btn(ui, 1, in_x, ey0 + (ebh + eg), ew, ebh, blbl);
    format_edit_field_label(blbl, sizeof blbl, ew, ui->edit_field == 2,
                            "NICKNAME (<=32)  : ", "N:", ui->edit_nick, 32u);
    add_btn(ui, 2, in_x, ey0 + 2 * (ebh + eg), ew, ebh, blbl);

    int hgap = (int)c->w >= 480 ? 10 : 8;
    int hw = (ew - hgap) / 2;
    snprintf(blbl, sizeof blbl, "YEARS - (NOW: %d)", ui->edit_years);
    add_btn(ui, 3, in_x, ey0 + 3 * (ebh + eg), hw, ebh, blbl);
    snprintf(blbl, sizeof blbl, "YEARS + (0..%d)",
             officer_edit_max_years(sim, ui->edit_officer_id));
    add_btn(ui, 4, in_x + hgap + hw, ey0 + 3 * (ebh + eg), hw, ebh, blbl);

    snprintf(blbl, sizeof blbl, "RACE < (NOW: %s)", rc_str);
    add_btn(ui, 5, in_x, ey0 + 4 * (ebh + eg), hw, ebh, blbl);
    snprintf(blbl, sizeof blbl, "RACE >");
    add_btn(ui, 6, in_x + hgap + hw, ey0 + 4 * (ebh + eg), hw, ebh, blbl);

    add_btn(ui, 7, in_x, ey0 + 5 * (ebh + eg), hw, ebh, "ACCEPT CHANGES");
    add_btn(ui, 8, in_x + hgap + hw, ey0 + 5 * (ebh + eg), hw, ebh, "CANCEL");
    add_btn(ui, 9, in_x, ey0 + 6 * (ebh + eg), ew, ebh, "RESET TO DEFAULT");
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_CONFIRM_DEL_OFFICER) {
    draw_shell_bg(c, tc, "SWATDATA/Shellart/Metro/Element/Element_background.bmp");
    int pad = (int)c->w >= 480 ? 36 : 12;
    swat3_canvas_fill_rect(c, pad, (int)c->h / 4, (int)c->w - pad * 2, (int)c->h / 2, 0x081322eeu);
    swat3_canvas_stroke_rect(c, pad, (int)c->h / 4, (int)c->w - pad * 2, (int)c->h / 2, 0xff5252ffu);
    swat3_canvas_draw_text(c, pad + ((int)c->w >= 480 ? 16 : 8), (int)c->h / 4 + 18, sc, 0xf2c94cffu,
                           (int)c->w < 480 ? "RESTORE OFFICER TO DEFAULT?"
                                           : "RESTORE OFFICER TO DEFAULT RECORD?");
    int cw = ((int)c->w - pad * 2 - ((int)c->w >= 480 ? 44 : 28)) / 2;
    int cb_h = (int)c->h >= 400 ? bh : 20;
    int cy0 = (int)c->h / 2 + ((int)c->h >= 400 ? 12 : 8);
    int bx0 = pad + ((int)c->w >= 480 ? 16 : 8);
    int bx1 = pad + ((int)c->w >= 480 ? 28 : 20) + cw;
    add_btn(ui, 0, bx0, cy0, cw, cb_h, (int)c->w < 480 ? "YES - RESET" : "YES - RESET TO DEFAULT");
    add_btn(ui, 1, bx1, cy0, cw, cb_h, "NO - CANCEL");
    draw_btns(ui, c, 1);
  }
}
