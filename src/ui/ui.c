/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
/* ui: SWAT 3 Shell screens, Tactical 3D HUD + Element Command Tree, and
 * strict menus-only touch enforcement (D-004). */
#include "ui/ui.h"
#include "ai/ai.h"
#include "fmt/swat4_ukx.h"
#include "sim/char_anim.h"
#include "render/decals.h"
#include "render/gpu_world.h"
#include "render/sky.h"
#include "core/loop.h"
#include "sim/mp.h"
#include "sim/objectives.h"
#include "sim/physics_fx.h"
#include "sim/text.h"
#include "sim/world_entities.h"
#include <SDL2/SDL_gamecontroller.h>
#include <SDL2/SDL_keyboard.h>
#include <SDL2/SDL_scancode.h>
#include <SDL2/SDL_timer.h>

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

_Static_assert((int)SWAT3_MP_COOP == (int)SWAT3_SIM_MP_COOP &&
               (int)SWAT3_MP_TEAM_COOP == (int)SWAT3_SIM_MP_TEAM_COOP &&
               (int)SWAT3_MP_DEATHMATCH == (int)SWAT3_SIM_MP_DEATHMATCH &&
               (int)SWAT3_MP_TEAM_DEATHMATCH == (int)SWAT3_SIM_MP_TEAM_DEATHMATCH &&
               (int)SWAT3_MP_LAST_MAN_STANDING == (int)SWAT3_SIM_MP_LAST_MAN_STANDING &&
               (int)SWAT3_MP_BARRICADED_SUSPECTS == (int)SWAT3_SIM_MP_BARRICADED_SUSPECTS &&
               (int)SWAT3_MP_VIP_ESCORT == (int)SWAT3_SIM_MP_VIP_ESCORT &&
               (int)SWAT3_MP_RAPID_DEPLOYMENT == (int)SWAT3_SIM_MP_RAPID_DEPLOYMENT &&
               (int)SWAT3_MP_SMASH_AND_GRAB == (int)SWAT3_SIM_MP_SMASH_AND_GRAB &&
               (int)SWAT3_MP_MODE_COUNT == (int)SWAT3_SIM_MP_MODE_COUNT,
               "MP gamemode enums must match between net.h and mp.h");

const char *swat3_ui_component(void)
{
  return "ui";
}

static const char *ui_util_label(const struct swat3_sim *sim, enum swat3_util_id id)
{
  return (sim && sim->vfs) ? swat3_items_util_display_name(&sim->items, id)
                           : swat3_util_name(id);
}

static const char *ui_con_label(const struct swat3_sim *sim, const char *token,
                                const char *fallback, char *scratch, size_t cap)
{
  if (!sim || !sim->text)
    return fallback ? fallback : (token ? token : "");
  const char *hit = swat3_text_find(sim->text, token);
  if (hit && *hit)
    return hit;
  return fallback ? fallback
                  : swat3_text_resolve_con_label(sim->text, token, scratch, cap);
}

enum swat3_hud_role swat3_ui_active_hud_role(const struct swat3_ui *ui, const struct swat3_sim *sim)
{
  int slot = ui ? ui->local_slot : 0;
  const int mode = ui ? (int)ui->hud_match_mode : 0;
  const int sub = (ui && ui->hud_force_subordinate) ||
                  (sim && sim->cmd_state.player_subordinate);
  if (sim && sim->mp.active_slots > 0u &&
      (sim->mp.gamemode == SWAT3_SIM_MP_COOP ||
       sim->mp.gamemode == SWAT3_SIM_MP_TEAM_COOP ||
       swat3_mp_is_team_mode(sim->mp.gamemode)) &&
      slot >= 0 && slot < (int)sim->mp.active_slots) {
    int leader = swat3_mp_element_leader_slot(sim, sim->mp.slots[slot].team);
    if (leader == slot)
      slot = 0;
    else if (slot == 0)
      slot = 1;
  }
  return swat3_hud_resolve_role(slot, mode, sub);
}

void swat3_ui_set_hud_mode(struct swat3_ui *ui, int match_mode, int force_subordinate)
{
  if (!ui)
    return;
  ui->hud_match_mode = (uint8_t)(match_mode < 0 ? 0 : (match_mode > 2 ? 2 : match_mode));
  ui->hud_force_subordinate = (uint8_t)(force_subordinate != 0);
}

static int game_view_officer(const struct swat3_ui *ui, const struct swat3_sim *sim);

void swat3_ui_set_look_preview(struct swat3_ui *ui, float yaw_delta, float pitch_delta)
{
  if (!ui)
    return;
  ui->look_preview_yaw = yaw_delta;
  ui->look_preview_pitch = pitch_delta;
}

static float clamp_look_pitch(float pitch)
{
  if (pitch > 1.22f) return 1.22f;
  if (pitch < -1.22f) return -1.22f;
  return pitch;
}

void swat3_ui_sync_interp_look(struct swat3_ui *ui, float yaw_delta, float pitch_delta)
{
  if (!ui || !ui->interp.valid)
    return;
  ui->interp.player_yaw += yaw_delta;
  ui->interp.player_pitch = clamp_look_pitch(ui->interp.player_pitch + pitch_delta);
}

void swat3_ui_init(struct swat3_ui *ui)
{
  if (!ui)
    return;
  memset(ui, 0, sizeof *ui);
  ui->screen = SWAT3_UI_MAIN_MENU;
  ui->roster_return = SWAT3_UI_ARMORY;
  ui->launch_seed = 0x51a70003u;
  ui->chosen_primary = SWAT3_NO_WEAPON;
  ui->chosen_sidearm = SWAT3_NO_WEAPON;
  ui->chosen_chemlites = -1;
  ui->chosen_roe = SWAT3_ROE_STEALTH;
  ui->cmd_menu_open = 0;
  ui->cmd_menu_id = 1u;
  ui->cmd_menu_team = 2u;
  ui->cmd_pending_valid = 0u;
  ui->mp_port = SWAT3_NET_DEFAULT_PORT;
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

static void armory_portrait_rect(int c_w, int c_h, int has_bg, int slot,
                                 int *fx, int *fy, int *fw, int *fh)
{
  if (has_bg && c_w >= 640 && c_h >= 400) {
    static const int slot_x800[5] = { 80, 209, 338, 467, 596 };
    *fx = slot_x800[slot] * c_w / 800;
    *fy = 34 * c_h / 600;
    *fw = 50 * c_w / 800;
    *fh = 64 * c_h / 600;
  } else {
    armory_face_rect(c_w, c_h, slot > 0 ? slot - 1 : 0, fx, fy, fw, fh);
  }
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

static int network_keypad(const struct swat3_ui *ui)
{
  return ui->screen == SWAT3_UI_JOIN_ADDRESS || ui->screen == SWAT3_UI_HOST_PORT;
}

int swat3_ui_accepts_text(const struct swat3_ui *ui)
{
  return ui && (ui->console.open || ui->screen == SWAT3_UI_EDIT_OFFICER || network_keypad(ui));
}

int swat3_ui_text_input(struct swat3_ui *ui, const char *utf8_text)
{
  if (!ui)
    return 0;
  if (ui->console.open) {
    swat3_console_text_input(&ui->console, utf8_text);
    return 1;
  }
  if (network_keypad(ui)) {
    if (utf8_text) {
      const int port = ui->screen == SWAT3_UI_HOST_PORT;
      char *draft = port ? ui->mp_port_text : ui->mp_join_address;
      const size_t limit = port ? sizeof ui->mp_port_text : sizeof ui->mp_join_address;
      const size_t used = strlen(draft);
      const size_t added = strlen(utf8_text);
      if (added && added < limit - used &&
          strspn(utf8_text, port ? "0123456789" : "0123456789.:") == added) {
        memcpy(draft + used, utf8_text, added + 1);
        ui->mp_status[0] = '\0';
      }
    }
    return 1;
  }
  if (ui->screen != SWAT3_UI_EDIT_OFFICER)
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

enum {
  MP_HOST,
  MP_HOST_TEN,
  MP_JOIN_DIRECT,
  MP_BACK,
  MP_LAN_FIRST
};

enum {
  KEYPAD_COLUMNS = 4, KEYPAD_ROWS = 4,
  KEYPAD_DELETE = 3, KEYPAD_CLEAR = 7,
  JOIN_CONNECT = 14, JOIN_CANCEL = 15, PORT_SAVE = 12, PORT_CANCEL = 13
};

static const char *const join_keys[] = {
  "1", "2", "3", "Delete",
  "4", "5", "6", "Clear",
  "7", "8", "9", ".",
  "0", ":", "Connect", "Back"
};

static const char *const port_keys[] = {
  "1", "2", "3", "Delete",
  "4", "5", "6", "Clear",
  "7", "8", "9", "0",
  "Save", "Back"
};

static int keypad_count(const struct swat3_ui *ui)
{
  return ui->screen == SWAT3_UI_HOST_PORT ? (int)(sizeof port_keys / sizeof port_keys[0])
                                        : (int)(sizeof join_keys / sizeof join_keys[0]);
}

static void move_keypad_focus(struct swat3_ui *ui, int dx, int dy)
{
  const int count = keypad_count(ui);
  int key = ui->selected_idx;
  do {
    const int row = (key / KEYPAD_COLUMNS + dy + KEYPAD_ROWS) % KEYPAD_ROWS;
    const int column = (key % KEYPAD_COLUMNS + dx + KEYPAD_COLUMNS) % KEYPAD_COLUMNS;
    key = row * KEYPAD_COLUMNS + column;
  } while (key >= count);
  ui->selected_idx = key;
}

enum {
  HOST_START, HOST_MISSION_PREV, HOST_MISSION_NEXT, HOST_ENTRY,
  HOST_MODE, HOST_MODEL, HOST_SCENARIO, HOST_RULES,
  HOST_PORT, HOST_INPUT_BUFFER, HOST_BACK, HOST_SETUP_CONTROLS
};

static void open_join_address(struct swat3_ui *ui)
{
  ui->mp_join_address[0] = '\0';
  if (ui->mp_last_port)
    snprintf(ui->mp_join_address, sizeof ui->mp_join_address, "%s:%u",
             ui->mp_last_ip, ui->mp_last_port);
  ui->mp_status[0] = '\0';
  ui->screen = SWAT3_UI_JOIN_ADDRESS;
  ui->selected_idx = ui->mp_last_port ? JOIN_CONNECT : 0;
}

void swat3_ui_note_join(struct swat3_ui *ui, const char *ip, uint16_t port)
{
  const size_t len = strlen(ip);
  if (len >= sizeof ui->mp_last_ip)
    return;
  memmove(ui->mp_last_ip, ip, len + 1);
  ui->mp_last_port = port;
}

void swat3_ui_return_to_lobby(struct swat3_ui *ui, const char *notice)
{
  swat3_net_disconnect(ui->net);
  ui->helmetcam_mode = 0;
  ui->screen = SWAT3_UI_MULTIPLAYER;
  ui->selected_idx = ui->mp_last_port ? MP_JOIN_DIRECT : MP_HOST;
  ui->coop_action = SWAT3_UI_COOP_STAY;
  ui->nbtns = 0;
  ui->btns_screen = ui->screen;
  ui->local_slot = 0;
  ui->cmd_menu_open = 0;
  ui->cmd_selected = 0;
  ui->cmd_menu_id = 1u;
  ui->cmd_menu_team = 2u;
  ui->cmd_pending_valid = 0u;
  ui->scoreboard_open = 0u;
  ui->mp_observing = 0u;
  snprintf(ui->mp_status, sizeof ui->mp_status, "%s", notice);
}

int swat3_ui_poll_lan(struct swat3_ui *ui, uint16_t udp_port, uint32_t now_ms)
{
  const int browsing = ui->screen == SWAT3_UI_MULTIPLAYER;
  size_t count;
  const struct swat3_net_lan_host *hosts = swat3_net_lan_hosts(ui->net, &count);
  struct swat3_net_lan_host selected = {0};
  if (browsing && ui->selected_idx >= MP_LAN_FIRST &&
      (size_t)(ui->selected_idx - MP_LAN_FIRST) < count)
    selected = hosts[ui->selected_idx - MP_LAN_FIRST];

  if (!swat3_net_lan_poll(ui->net, browsing, udp_port, now_ms) || !browsing)
    return 0;

  /* A row may have shifted or been replaced. Keep focus on the same endpoint. */
  if (ui->selected_idx >= MP_LAN_FIRST) {
    hosts = swat3_net_lan_hosts(ui->net, &count);
    ui->selected_idx = MP_BACK;
    for (size_t i = 0; i < count; i++) {
      if (hosts[i].beacon.tcp_port == selected.beacon.tcp_port &&
          !strcmp(hosts[i].ip, selected.ip)) {
        ui->selected_idx = MP_LAN_FIRST + (int)i;
        break;
      }
    }
  }
  ui->nbtns = 0;
  return 1;
}
int swat3_ui_in_shell(const struct swat3_ui *ui)
{
  if (!ui)
    return 1;
  return ui->screen != SWAT3_UI_IN_GAME;
}

int swat3_ui_sniper_viewport_active(const struct swat3_ui *ui, const struct swat3_sim *sim)
{
  if (ui->screen != SWAT3_UI_IN_GAME || ui->helmetcam_mode < 3 || ui->helmetcam_mode > 4)
    return -1;
  const int slot = ui->helmetcam_mode - 3;
  return sim->snipers[slot].active ? slot : -1;
}

void swat3_ui_cycle_helmetcam_mode(struct swat3_ui *ui, const struct swat3_sim *sim)
{
  if (ui->screen != SWAT3_UI_IN_GAME) {
    ui->helmetcam_mode = 0;
    return;
  }
  do {
    ui->helmetcam_mode = (ui->helmetcam_mode + 1) % 5;
  } while (ui->helmetcam_mode >= 3 && swat3_ui_sniper_viewport_active(ui, sim) < 0);
}

void swat3_ui_helmetcam_secondary(struct swat3_ui *ui, struct swat3_sim *sim)
{
  if (ui->screen != SWAT3_UI_IN_GAME)
    return;
  const int slot = swat3_ui_sniper_viewport_active(ui, sim);
  if (slot >= 0)
    swat4_sim_sniper_cycle_zoom(sim, slot);
  else if (ui->helmetcam_mode == 1)
    ui->helmetcam_officer = (ui->helmetcam_officer + 1) % 4;
}

static int binding_screen(enum swat3_ui_screen screen)
{
  return screen == SWAT3_UI_KEY_BINDINGS || screen == SWAT3_UI_PAD_BINDINGS;
}

int swat3_ui_in_mission_menu(const struct swat3_ui *ui)
{
  return ui && (ui->screen == SWAT3_UI_MISSION_MENU || ui->screen == SWAT3_UI_CONFIRM_RESTART ||
                (ui->options_return == SWAT3_UI_MISSION_MENU &&
                 (ui->screen == SWAT3_UI_OPTIONS || binding_screen(ui->screen))));
}

static void add_btn(struct swat3_ui *ui, int id, int x, int y, int w, int h,
                    const char *label)
{
  if (ui->nbtns >= 24)
    return;
  struct swat3_ui_btn *b = &ui->btns[ui->nbtns++];
  b->id = id;
  b->x = x; b->y = y; b->w = w; b->h = h;
  snprintf(b->label, sizeof b->label, "%.*s", (int)sizeof b->label - 1, label);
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

static void draw_btn_range(const struct swat3_ui *ui, struct swat3_canvas *c,
                           int sc, int first_idx)
{
  for (int i = first_idx; i < ui->nbtns; i++) {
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

static void draw_btns(const struct swat3_ui *ui, struct swat3_canvas *c, int sc)
{
  draw_btn_range(ui, c, sc, 0);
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
    if (c && row >= scroll && row - scroll < visible) {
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
      return_to >= SWAT3_UI_MOVIE_UNAVAILABLE) {
    if (!(ui && name && *name &&
          (return_to == SWAT3_UI_EDUCATION || return_to == SWAT3_UI_DEBRIEF ||
           return_to == SWAT3_UI_MAIN_MENU)))
      return;
  }
  snprintf(ui->movie_name, sizeof ui->movie_name, "%s", name);
  ui->movie_return = return_to;
  ui->movie_pending_open = 0u;
  ui->movie_skip_requested = 0u;
  ui->movie_queue_len = 0;
  ui->movie_queue_idx = 0;
  ui->movie_rgba = NULL;
  ui->screen = SWAT3_UI_MOVIE_UNAVAILABLE;
  ui->selected_idx = ui->nbtns = 0;
  ui->btns_screen = ui->screen;
}

void swat3_ui_queue_movie(struct swat3_ui *ui, const char *name,
                          enum swat3_ui_screen return_to)
{
  if (!ui || !name || !*name)
    return;
  memset(ui->movie_queue, 0, sizeof ui->movie_queue);
  snprintf(ui->movie_queue[0], sizeof ui->movie_queue[0], "%s", name);
  ui->movie_queue_len = 1;
  ui->movie_queue_idx = 0;
  snprintf(ui->movie_name, sizeof ui->movie_name, "%s", ui->movie_queue[0]);
  ui->movie_return = return_to;
  ui->movie_pending_open = 1u;
  ui->movie_skip_requested = 0u;
  ui->movie_rgba = NULL;
  ui->movie_w = ui->movie_h = 0u;
  ui->screen = SWAT3_UI_MOVIE_PLAYING;
  ui->selected_idx = ui->nbtns = 0;
  ui->btns_screen = ui->screen;
}

void swat3_ui_queue_movie_pair(struct swat3_ui *ui, const char *first,
                               const char *second,
                               enum swat3_ui_screen return_to)
{
  if (!ui) return;
  if (!first || !*first) {
    swat3_ui_queue_movie(ui, second, return_to);
    return;
  }
  if (!second || !*second) {
    swat3_ui_queue_movie(ui, first, return_to);
    return;
  }
  memset(ui->movie_queue, 0, sizeof ui->movie_queue);
  snprintf(ui->movie_queue[0], sizeof ui->movie_queue[0], "%s", first);
  snprintf(ui->movie_queue[1], sizeof ui->movie_queue[1], "%s", second);
  ui->movie_queue_len = 2;
  ui->movie_queue_idx = 0;
  snprintf(ui->movie_name, sizeof ui->movie_name, "%s", ui->movie_queue[0]);
  ui->movie_return = return_to;
  ui->movie_pending_open = 1u;
  ui->movie_skip_requested = 0u;
  ui->movie_rgba = NULL;
  ui->movie_w = ui->movie_h = 0u;
  ui->screen = SWAT3_UI_MOVIE_PLAYING;
  ui->selected_idx = ui->nbtns = 0;
  ui->btns_screen = ui->screen;
}

void swat3_ui_set_movie_frame(struct swat3_ui *ui, const uint32_t *rgba,
                              unsigned w, unsigned h)
{
  if (!ui) return;
  ui->movie_rgba = rgba;
  ui->movie_w = w;
  ui->movie_h = h;
}

void swat3_ui_advance_movie(struct swat3_ui *ui)
{
  if (!ui) return;
  ui->movie_skip_requested = 0u;
  ui->movie_rgba = NULL;
  ui->movie_w = ui->movie_h = 0u;
  if (ui->movie_queue_idx + 1 < ui->movie_queue_len) {
    ui->movie_queue_idx++;
    snprintf(ui->movie_name, sizeof ui->movie_name, "%s",
             ui->movie_queue[ui->movie_queue_idx]);
    ui->movie_pending_open = 1u;
    ui->screen = SWAT3_UI_MOVIE_PLAYING;
  } else {
    ui->movie_pending_open = 0u;
    ui->movie_queue_len = 0;
    ui->movie_queue_idx = 0;
    ui->screen = ui->movie_return;
  }
  ui->selected_idx = ui->nbtns = 0;
  ui->btns_screen = ui->screen;
}

struct educ_topic_def {
  const char *title;
  const char *text_key;
  const char *movie;
  const char *fallback;
};

static const struct educ_topic_def k_education_topics[] = {
  {"LAPD D-Platoon History", "EducationHistoryText", NULL,
   "Founded in 1967, LAPD Metropolitan Division D-Platoon handles high-risk barricaded suspects, hostages, and rapid deployment across Los Angeles."},
  {"Element Organization", "EducationStructureText", NULL,
   "A 5-officer SWAT Element splits into Red and Blue 2-man fireteams led by the Element Leader with coordinated cover and entry drills."},
  {"Use of Force & RoE", "EducationForceText", "Educ_Movie_Force.avi",
   "Officers escalate from verbal commands to less-lethal tools before deadly force. Unauthorized shots incur severe RoE penalties."},
  {"Deadly Force Policy", "EducationDeadlyForceText", "Educ_Movie_DeadlyForce.avi",
   "Deadly force is authorized only when a suspect poses an immediate lethal threat to officers or innocent civilians."},
  {"Commendations & Medals", "EducationCommendationsText", NULL,
   "Exceptional performance in Career assignments awards the Medal of Valor, Police Medal, Police Star, and Unit Citation."},
  {"Incident Fundamentals", "EducationIncidentFundamentalsText", NULL,
   "Isolate and contain the perimeter, control all subjects inside, secure dropped weapons, and report status to TOC."},
  {"Stealth Mode Tactics", "EducationStealthText", "Educ_Movie_Stealth.avi",
   "Stealth mode prioritizes silent movement, disciplined cover angles, and surprise before initiating entry."},
  {"Stealth Hallway Movement", "EducationHallwaysText", "Educ_Movie_StealthHall.avi",
   "Watch cross-corridors and open doorways in teams while covering all angles along hallways."},
  {"Tactical Flashlights", "EducationFlashlightsText", "Educ_Movie_Flashlight.avi",
   "Toggle flashlights selectively: illumination reveals dark corners and suspects but also telegraphs your approach."},
  {"Slicing the Pie", "EducationSlicingThePieText", "Educ_Movie_Pie.avi",
   "Clear rooms incrementally around door jambs in controlled arcs before crossing the threshold."},
  {"Leaning & Cover", "EducationLeaningText", "Educ_Movie_Lean.avi",
   "Lean left or right past corners to inspect threats while minimizing body exposure to hostile fire."},
  {"Dynamic Entry Tactics", "EducationDynamicText", "Educ_Movie_Dynamic.avi",
   "Dynamic mode deploys speed, flashbangs/CS gas, and decisive breaching to overwhelm armed opposition."},
  {"Subject Evacuation", "EducationEvacuationText", "Educ_Movie_Evac.avi",
   "Handcuff compliant or incapacitated subjects, confiscate weapons, and call TOC for evacuation."},
  {"Tactical Reload", "EducationTacticalReloadText", "Educ_Movie_TactLoad.avi",
   "Swap partial magazines into pouches to retain remaining ammunition for extended operations."},
  {"Speed Reload", "EducationSpeedReloadText", "Educ_Movie_Speedload.avi",
   "Double-tap reload to drop the active magazine immediately and chamber a fresh magazine faster under fire."},
  {"Ammunition Selection", "EducationAmmoTypeText", "Educ_Movie_Ammo.avi",
   "Match FMJ (armor penetration), JHP (unarmored stopping power), buckshot, and less-lethal beanbags to mission RoE."},
  {"Tactical Aids & Tools", "EducationTacticalAidsText", NULL,
   "Use OptiWand under closed doors, Toolkit on locks/devices, C2/Semtex on locked doors, CS gas, and chemlites to mark cleared rooms."},
  {"Communications & Orders", "EducationCommunicationText", NULL,
   "Use the contextual command menu (1-9) to order Red, Blue, or Element teams to Stack, Mirror, Pick Lock, Breach, Cover, and Secure."},
  {"Lightsticks & Chemlites", NULL, NULL,
   "Throw glowing green Lightsticks/Chemlites with [V] to mark cleared rooms and doorways. Carry 0-16 from the Armory or gain +2 via Ammo Bandolier."},
  {"Close-Quarters Compliance Shove", NULL, NULL,
   "Press [X] for a close-range LOS-checked compliance shove to stagger non-compliant suspects and trigger morale shock without violating RoE on armed threats."},
  {"Lighting & Performance Presets", NULL, NULL,
   "Toggle Flash Shadows (ON/OFF) and Dynamic Light Shadows (OFF/1/2) in Options. Keep Dynamic Light Shadows OFF for 30+ FPS on Khadas VIM1S; raise to 1 or 2 on desktop/handhelds."},
  {"Quick Mission Maker & Presets", NULL, NULL,
   "Press [Q] on Mission Select to customize suspects (1-24), civilians (0-16), and difficulty on any map. Save/load presets with [S]/[L] or --quick-mission-file."}
};

size_t swat3_ui_education_count(void)
{
  return sizeof k_education_topics / sizeof k_education_topics[0];
}

const char *swat3_ui_education_title(size_t idx)
{
  return idx < swat3_ui_education_count() ? k_education_topics[idx].title : "";
}

const char *swat3_ui_education_text_key(size_t idx)
{
  return idx < swat3_ui_education_count() ? k_education_topics[idx].text_key : "";
}

const char *swat3_ui_education_movie(size_t idx)
{
  return idx < swat3_ui_education_count() ? k_education_topics[idx].movie : NULL;
}

void swat3_ui_open_education(struct swat3_ui *ui)
{
  if (!ui) return;
  ui->educ_scroll = 0;
  ui->screen = SWAT3_UI_EDUCATION;
  ui->selected_idx = ui->nbtns = 0;
  ui->btns_screen = ui->screen;
}

void swat3_ui_open_credits(struct swat3_ui *ui)
{
  if (!ui) return;
  ui->credits_scroll = 0;
  ui->screen = SWAT3_UI_CREDITS;
  ui->selected_idx = ui->nbtns = 0;
  ui->btns_screen = ui->screen;
}

enum { EDUC_PREV = 0, EDUC_NEXT = 1, EDUC_MOVIE = 2, EDUC_TRAINING = 3, EDUC_BACK = 4 };

static int education_buttons_list(const struct swat3_ui *ui, int ids[5])
{
  size_t ntopics = swat3_ui_education_count();
  size_t cur = ui && ntopics ? ((size_t)ui->educ_cursor % ntopics) : 0u;
  int n = 0;
  ids[n++] = EDUC_PREV;
  ids[n++] = EDUC_NEXT;
  if (k_education_topics[cur].movie)
    ids[n++] = EDUC_MOVIE;
  ids[n++] = EDUC_TRAINING;
  ids[n++] = EDUC_BACK;
  return n;
}

static void main_footer_rect(int w, int h, int which, int *rx, int *ry, int *rw, int *rh)
{
  int bw = w < 420 ? (w - 28) / 2 : 148;
  int bh = h < 320 ? 16 : 20;
  int y = h - bh - 6;
  *rw = bw;
  *rh = bh;
  *ry = y;
  *rx = which == 0 ? 10 : (w - bw - 10);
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

static int has_network_session(const struct swat3_ui *ui)
{
  return ui->net && swat3_net_mode(ui->net) != SWAT3_NET_OFF;
}

enum { COOP_DEBRIEF_ADVANCE, COOP_DEBRIEF_RETRY, COOP_DEBRIEF_LEAVE };

static int can_advance_coop(const struct swat3_sim *sim)
{
  if (!sim || sim->loaded != 1)
    return 0;
  if (sim->mp.flags & SWAT3_MP_FLAG_CAREER_10) {
    size_t next_node = 0u;
    int outcome = 0;
    if (swat3_mp_career_step_node(sim->mp_cat, sim->mp.career_node,
                                  sim->score.mission_complete,
                                  &next_node, &outcome) != 0)
      return 0;
    return outcome == 0 && swat3_mp_career_scenario_index(sim, next_node) >= 0;
  }
  if (swat3_mp_is_adversarial(sim))
    return 0;
  return sim->score.mission_complete &&
         sim->current_mission + 1 < swat3_sim_career_count(sim);
}

static int coop_debrief_buttons(const struct swat3_ui *ui, const struct swat3_sim *sim, int ids[3])
{
  int count = 0;
  if (ui->net && swat3_net_mode(ui->net) == SWAT3_NET_HOST) {
    if (can_advance_coop(sim))
      ids[count++] = COOP_DEBRIEF_ADVANCE;
    ids[count++] = COOP_DEBRIEF_RETRY;
  }
  ids[count++] = COOP_DEBRIEF_LEAVE;
  return count;
}

static int is_offline_career(const struct swat3_ui *ui)
{
  return ui->career_active && !has_network_session(ui);
}

void swat3_ui_show_debrief(struct swat3_ui *ui, const struct swat3_sim *sim)
{
  if (is_offline_career(ui))
    swat3_career_finish(&ui->career, sim);
  ui->helmetcam_mode = 0;
  ui->screen = SWAT3_UI_DEBRIEF;
  ui->selected_idx = 0;
  ui->nbtns = 0;
  ui->btns_screen = ui->screen;
}

static int career_complete(const struct swat3_ui *ui, const struct swat3_sim *sim)
{
  return ui->career_active && sim && ui->career.next >= swat3_sim_career_count(sim);
}

static void select_career_assignment(struct swat3_ui *ui)
{
  ui->mission_cursor = ui->career.next;
  ui->briefing_scroll = 0;
  ui->entry_cursor = 0;
  ui->scenario_cursor = 0;
}

static const char *active_swat_camo_name(const struct swat3_sim *sim,
                                         const char *fallback)
{
  int idx = active_swat_camo_idx(sim);
  return idx >= 0 ? sim->roster.camos[idx].name : fallback;
}

static int load_selected_mission(const struct swat3_ui *ui, struct swat3_sim *sim)
{
  if (!sim)
    return 0;
  if (ui->career_active)
    swat3_sim_set_quick_mission(sim, NULL);
  if (ui->scenario_cursor > 0 && (size_t)(ui->scenario_cursor - 1) < sim->nscenario_defs)
    return swat3_sim_load_scenario(sim, sim->scenario_defs[ui->scenario_cursor - 1].vpath,
                                  ui->entry_cursor, ui->launch_seed);
  if (sim->nmissions && ui->mission_cursor >= sim->nmissions)
    return -1;
  const char *map = sim->nmissions ? sim->missions[ui->mission_cursor].map_name : "synthetic";
  return swat3_sim_load_mission_ex(sim, map, ui->entry_cursor, ui->launch_seed);
}

static const struct swat3_mission_entry *host_mission(const struct swat3_ui *ui,
                                                        const struct swat3_sim *sim)
{
  return sim && ui->mission_cursor < sim->nmissions ? &sim->missions[ui->mission_cursor] : NULL;
}

static const struct swat3_scenario_entry *host_scenario(const struct swat3_ui *ui,
                                                        const struct swat3_sim *sim)
{
  return sim && ui->scenario_cursor > 0 && (size_t)ui->scenario_cursor <= sim->nscenario_defs
       ? &sim->scenario_defs[ui->scenario_cursor - 1] : NULL;
}

static unsigned host_entry_count(const struct swat3_ui *ui, const struct swat3_sim *sim)
{
  const struct swat3_scenario_entry *scenario = host_scenario(ui, sim);
  const struct swat3_mission_entry *mission = host_mission(ui, sim);
  const unsigned count = scenario ? scenario->nstarts : mission ? mission->nentrypoints : 0;
  return count ? count : 1;
}

static int host_setup_buttons(const struct swat3_ui *ui, const struct swat3_sim *sim, int ids[HOST_SETUP_CONTROLS])
{
  int count = 0;
  ids[count++] = HOST_START;
  if (sim && sim->nmissions > 1) {
    ids[count++] = HOST_MISSION_PREV;
    ids[count++] = HOST_MISSION_NEXT;
  }
  if (host_entry_count(ui, sim) > 1)
    ids[count++] = HOST_ENTRY;
  ids[count++] = HOST_MODE;
  if (sim && sim->mp_cat && sim->mp_cat->nmodels > 0u)
    ids[count++] = HOST_MODEL;
  ids[count++] = HOST_RULES;
  if (sim && sim->nscenario_defs && ui->mp_host_players == SWAT3_NET_DEFAULT_PLAYERS &&
      ui->mp_gamemode <= SWAT3_MP_TEAM_COOP)
    ids[count++] = HOST_SCENARIO;
  ids[count++] = HOST_PORT;
  ids[count++] = HOST_INPUT_BUFFER;
  ids[count++] = HOST_BACK;
  return count;
}

static void start_coop_host(struct swat3_ui *ui, struct swat3_sim *sim)
{
  const enum swat3_mp_gamemode mode = (enum swat3_mp_gamemode)(
      ui->mp_gamemode < SWAT3_MP_MODE_COUNT ? ui->mp_gamemode : SWAT3_MP_COOP);
  const int players = ui->mp_host_players;
  const int mp_custom = (mode != SWAT3_MP_COOP || ui->mp_career_10 || ui->mp_assumable_ai ||
                         ui->mp_model_idx > 0u || ui->mp_life_support || ui->mp_max_lives > 0u ||
                         ui->mp_max_score > 0 || ui->mp_time_limit_s > 0u);
  int loaded_ok = -1;
  if (ui->mp_career_10 && mode <= SWAT3_MP_TEAM_COOP && sim && sim->mp_cat &&
      sim->mp_cat->has_career_graph) {
    size_t snode = swat3_mp_career_start_node(sim->mp_cat);
    int sc_idx = swat3_mp_career_scenario_index(sim, snode);
    if (sc_idx >= 0 && (size_t)sc_idx < sim->nscenario_defs)
      loaded_ok = swat3_sim_load_scenario(sim, sim->scenario_defs[sc_idx].vpath, 0, 0);
  }
  if (loaded_ok != 0 && load_selected_mission(ui, sim) != 0) {
    snprintf(ui->mp_status, sizeof ui->mp_status, "Mission could not load");
    return;
  }
  if (!mp_custom && players == SWAT3_NET_MAX_PLAYERS &&
      swat3_sim_prepare_ten_player_coop(sim) != 0) {
    snprintf(ui->mp_status, sizeof ui->mp_status, "No ten-player deployment at this entry");
    return;
  }
  if (mp_custom && sim) {
    uint8_t flags = 0u;
    if (ui->mp_life_support) flags |= SWAT3_MP_FLAG_LIFE_SUPPORT;
    if (ui->mp_assumable_ai) flags |= SWAT3_MP_FLAG_ASSUMABLE_AI;
    if (ui->mp_career_10) flags |= SWAT3_MP_FLAG_CAREER_10;
    if (swat3_mp_configure(sim, (enum swat3_sim_mp_mode)mode, players,
                           ui->mp_max_score, ui->mp_time_limit_s,
                           ui->mp_max_lives, flags) != 0) {
      snprintf(ui->mp_status, sizeof ui->mp_status, "Could not configure MP squad");
      return;
    }
    if (ui->mp_career_10)
      sim->mp.career_node = (uint8_t)swat3_mp_career_start_node(sim->mp_cat);
    if (ui->mp_model_idx > 0u)
      (void)swat3_mp_apply_slot_model(sim, 0, ui->mp_model_idx);
  }
  const char *map = sim ? sim->loaded_map : "synthetic";
  if (swat3_net_host_buffered(ui->net, ui->mp_port, players, mode, map,
                               ui->mp_input_buffer) != 0) {
    snprintf(ui->mp_status, sizeof ui->mp_status, "Could not listen on TCP port %u", ui->mp_port);
    return;
  }
  ui->local_slot = 0;
  ui->mp_observing = 0u;
  ui->scoreboard_open = 0u;
  swat3_ui_set_hud_mode(ui,
      (mode == SWAT3_MP_DEATHMATCH || mode == SWAT3_MP_LAST_MAN_STANDING) ? 1
      : (swat3_mp_is_team_mode((enum swat3_sim_mp_mode)mode) ? 2 : 0), 0);
  snprintf(ui->mp_status, sizeof ui->mp_status, "Hosting %d-player %s on TCP port %u",
           players, swat3_net_gamemode_name(mode), swat3_net_bound_port(ui->net));
  ui->screen = SWAT3_UI_IN_GAME;
}

static swat3_weapon_id saved_weapon(const struct swat3_weapon_catalog *weapons,
                                    const char *key, int sidearm)
{
  swat3_weapon_id id = swat3_weapon_find(weapons, key);
  const struct swat3_weapon *weapon = swat3_weapon_get(weapons, id);
  return weapon && (weapon->gun_class == SWAT3_GUN_PISTOL) == sidearm ? id : SWAT3_NO_WEAPON;
}

int swat3_ui_load_career(struct swat3_ui *ui, struct swat3_sim *sim, const char *path)
{
  if (swat3_career_load(&ui->career, sim, path) != 0)
    return -1;
  const struct swat3_career_loadout *loadout = &ui->career.loadout;
  if (!loadout->squad)
    return 0;
  ui->chosen_primary = saved_weapon(&sim->weapons, loadout->primary, 0);
  ui->chosen_sidearm = saved_weapon(&sim->weapons, loadout->sidearm, 1);
  ui->chosen_roe = (enum swat3_roe_mode)loadout->roe;
  sim->squad_id = loadout->squad;
  memcpy(sim->squad_slots, loadout->officers, sizeof sim->squad_slots);
  int camo = swat3_roster_find_camo(&sim->roster, loadout->camo);
  if (camo >= 0 && camo < (int)SWAT3_CAMO_NONE && sim->roster.camos[camo].goodguy)
    sim->active_camo = (uint8_t)camo;
  swat3_sim_sync_roster_selection(sim);
  return 0;
}

static void store_deployment_loadout(struct swat3_ui *ui, const struct swat3_sim *sim,
                                      const char *camo)
{
  struct swat3_career_loadout loadout = {.squad = sim->squad_id, .roe = ui->chosen_roe};
  memcpy(loadout.officers, sim->squad_slots, sizeof loadout.officers);
  const struct swat3_weapon *primary = swat3_weapon_get(&sim->weapons, sim->player.kit.primary_wpn);
  const struct swat3_weapon *sidearm = swat3_weapon_get(&sim->weapons, sim->player.kit.sidearm);
  if (primary)
    strcpy(loadout.primary, primary->key);
  if (sidearm)
    strcpy(loadout.sidearm, sidearm->key);
  strcpy(loadout.camo, camo);
  ui->career.loadout = loadout;
}

static void deploy_selected_mission(struct swat3_ui *ui, struct swat3_sim *sim)
{
  if (ui->screen == SWAT3_UI_HOST_SETUP) {
    start_coop_host(ui, sim);
    return;
  }
  if (sim) {
    swat3_weapon_id primary = sim->player.kit.primary_wpn;
    swat3_weapon_id sidearm = sim->player.kit.sidearm;
    enum swat3_roe_mode roe = sim->roe_mode;
    char camo[sizeof ui->career.loadout.camo] = "";
    int camo_idx = active_swat_camo_idx(sim);
    if (ui->career_active && camo_idx >= 0)
      strcpy(camo, sim->roster.camos[camo_idx].id);
    sim->player.kit.primary_wpn = ui->chosen_primary;
    sim->player.kit.sidearm = ui->chosen_sidearm;
    sim->roe_mode = ui->chosen_roe;
    if (load_selected_mission(ui, sim) != 0) {
      sim->player.kit.primary_wpn = primary;
      sim->player.kit.sidearm = sidearm;
      sim->roe_mode = roe;
      ui->launch_failed = 1;
      return;
    }
    if (ui->chosen_chemlites >= 0)
      sim->player.kit.util_counts[SWAT3_UTIL_CHEMLITE] = (uint8_t)ui->chosen_chemlites;
    if (ui->career_active)
      store_deployment_loadout(ui, sim, camo);
    swat3_sim_set_subordinate_mode(sim, ui->hud_force_subordinate != 0);
  }
  ui->screen = SWAT3_UI_IN_GAME;
}

static void request_deployment(struct swat3_ui *ui, struct swat3_sim *sim)
{
  if (ui->defer_deployment && sim) {
    ui->deployment_return = ui->screen;
    ui->screen = SWAT3_UI_LOADING_MISSION;
  } else {
    deploy_selected_mission(ui, sim);
  }
}

void swat3_ui_finish_deployment(struct swat3_ui *ui, struct swat3_sim *sim)
{
  if (ui->screen != SWAT3_UI_LOADING_MISSION)
    return;
  ui->screen = ui->deployment_return;
  deploy_selected_mission(ui, sim);
  ui->selected_idx = 0;
  ui->nbtns = 0;
  ui->btns_screen = ui->screen;
}

const char *swat3_ui_loading_cue(const struct swat3_ui *ui, const struct swat3_sim *sim,
                                 const char **map)
{
  *map = "";
  if (!sim || ui->screen != SWAT3_UI_LOADING_MISSION ||
      (ui->scenario_cursor > 0 && (size_t)(ui->scenario_cursor - 1) < sim->nscenario_defs) ||
      ui->mission_cursor >= sim->nmissions)
    return NULL;

  const struct swat3_mission_entry *mission = &sim->missions[ui->mission_cursor];
  *map = mission->map_name;
  if (!mission->nentrypoints)
    return NULL;
  const int selected = ui->entry_cursor >= 0 && ui->entry_cursor < mission->nentrypoints
                       ? ui->entry_cursor : 0;
  const struct swat3_entrypoint_def *entry = &mission->entrypoints[selected];
  return ui->chosen_roe == SWAT3_ROE_DYNAMIC ? entry->dynamic_music : entry->stealth_music;
}

enum option_button {
  OPTION_ASSIST,
  OPTION_FULLSCREEN,
  OPTION_SENSITIVITY_X,
  OPTION_SENSITIVITY_Y,
  OPTION_DEADZONE_LEFT,
  OPTION_DEADZONE_RIGHT,
  OPTION_FLASH_SHADOWS,
  OPTION_DLIGHT_SHADOWS,
  OPTION_VOIP,
  OPTION_APPLY,
  OPTION_DISCARD,
  OPTION_KEYS,
  OPTION_PAD,
  OPTION_MODS,
  OPTION_COUNT,
  OPTION_TAB1_SOUND_VOL,
  OPTION_TAB1_DIALOG_VOL,
  OPTION_TAB1_MUSIC_VOL,
  OPTION_TAB1_DIFFICULTY,
  OPTION_TAB1_INVERT_MOUSE,
  OPTION_TAB1_BLOOD,
  OPTION_TAB1_BRIGHTNESS,
  OPTION_TAB1_DETAIL,
  OPTION_TAB1_LIGHTMAPS,
  OPTION_TAB1_SHOOT_GG,
  OPTION_TAB1_OFFICER_AI,
  OPTION_TAB1_SUSPECT_AI
};

static const int k_tab1_option_ids[] = {
  OPTION_TAB1_SOUND_VOL,
  OPTION_TAB1_DIALOG_VOL,
  OPTION_TAB1_MUSIC_VOL,
  OPTION_TAB1_DIFFICULTY,
  OPTION_TAB1_INVERT_MOUSE,
  OPTION_TAB1_BLOOD,
  OPTION_TAB1_BRIGHTNESS,
  OPTION_TAB1_DETAIL,
  OPTION_TAB1_LIGHTMAPS,
  OPTION_TAB1_SHOOT_GG,
  OPTION_TAB1_OFFICER_AI,
  OPTION_TAB1_SUSPECT_AI,
  OPTION_APPLY,
  OPTION_DISCARD
};

static int option_count(const struct swat3_ui *ui)
{
  if (ui->options_tab)
    return (int)(sizeof k_tab1_option_ids / sizeof k_tab1_option_ids[0]);
  return OPTION_COUNT - !(ui->mods && ui->options_return == SWAT3_UI_MAIN_MENU);
}

static int option_id_at(const struct swat3_ui *ui, int idx)
{
  if (ui->options_tab) {
    int n = option_count(ui);
    return (idx >= 0 && idx < n) ? k_tab1_option_ids[idx] : OPTION_APPLY;
  }
  return idx;
}

enum {
  MOD_ROWS_PER_PAGE = 6,
  MOD_PREV = MOD_ROWS_PER_PAGE,
  MOD_NEXT,
  MOD_SAVE,
  MOD_BACK,
  MOD_MOVE_UP,
  MOD_MOVE_DOWN,
  MOD_CLEAR,
  MOD_DISABLE,
  MOD_REFRESH,
  MOD_LAUNCH
};

static size_t mods_on_page(const struct swat3_ui *ui)
{
  if (!ui->mods)
    return 0;
  const size_t remaining = ui->mods->files.count - ui->mod_page * MOD_ROWS_PER_PAGE;
  return remaining < MOD_ROWS_PER_PAGE ? remaining : MOD_ROWS_PER_PAGE;
}

static int mod_button_ids(const struct swat3_ui *ui, int ids[MOD_LAUNCH + 1])
{
  const int rows = (int)mods_on_page(ui);
  int count = 0;
  for (int i = 0; i < rows; i++)
    ids[count++] = i;
  if (ui->mod_page)
    ids[count++] = MOD_PREV;
  if (ui->mods && (ui->mod_page + 1) * MOD_ROWS_PER_PAGE < ui->mods->files.count)
    ids[count++] = MOD_NEXT;
  if (rows)
    ids[count++] = MOD_SAVE;
  ids[count++] = MOD_BACK;
  return count;
}

static void select_mod_screen(struct swat3_ui *ui, enum swat3_ui_screen screen, int selection)
{
  ui->screen = ui->btns_screen = screen;
  ui->selected_idx = selection;
  ui->nbtns = 0;
}

void swat3_ui_open_mods(struct swat3_ui *ui, enum swat3_ui_screen return_to)
{
  ui->mod_page = 0;
  ui->mod_focus_row = 0;
  ui->mod_apply_requested = 0;
  ui->mod_launch_requested = 0;
  ui->mod_return = return_to;
  ui->mod_status[0] = '\0';
  if (ui->mods)
    ui->mod_draft = ui->mods->saved;
  select_mod_screen(ui, SWAT3_UI_MODS, 0);
}

int swat3_ui_consume_mod_apply(struct swat3_ui *ui)
{
  if (!ui || !ui->mod_apply_requested)
    return 0;
  ui->mod_apply_requested = 0;
  return 1;
}

void swat3_ui_finish_mod_apply(struct swat3_ui *ui, const char *error)
{
  if (!ui)
    return;
  if (error && *error) {
    snprintf(ui->mod_status, sizeof ui->mod_status, "%s", error);
    ui->mod_launch_requested = 0;
    return;
  }
  snprintf(ui->mod_status, sizeof ui->mod_status, "Applied %zu active mod(s).",
           ui->mods ? ui->mods->active.count : 0u);
  if (ui->mod_launch_requested) {
    ui->mod_launch_requested = 0;
    if (ui->screen == SWAT3_UI_MODS)
      select_mod_screen(ui, ui->mod_return,
                        ui->mod_return == SWAT3_UI_OPTIONS ? OPTION_MODS : 0);
  }
}

static void sanitize_mod_draft(struct swat3_ui *ui)
{
  if (!ui || !ui->mods)
    return;
  struct swat3_mod_order cleaned = {0};
  for (size_t i = 0; i < ui->mod_draft.count; i++) {
    size_t idx = ui->mod_draft.indices[i];
    if (idx < ui->mods->files.count && !swat3_mods_rank(&cleaned, idx) &&
        cleaned.count < SWAT3_MOD_ORDER_MAX)
      cleaned.indices[cleaned.count++] = idx;
  }
  ui->mod_draft = cleaned;
  size_t pages = (ui->mods->files.count + MOD_ROWS_PER_PAGE - 1u) / MOD_ROWS_PER_PAGE;
  if (pages == 0u) ui->mod_page = 0u;
  else if (ui->mod_page >= pages) ui->mod_page = pages - 1u;
  int rows = (int)mods_on_page(ui);
  if (rows <= 0) ui->mod_focus_row = 0;
  else if (ui->mod_focus_row >= rows) ui->mod_focus_row = rows - 1;
}

static size_t mod_target_index(const struct swat3_ui *ui)
{
  int row = ui->mod_focus_row;
  if (row < 0) row = 0;
  return ui->mod_page * MOD_ROWS_PER_PAGE + (size_t)row;
}

static void mod_action(struct swat3_ui *ui, const struct swat3_sim *sim, int id)
{
  if (id == MOD_BACK) {
    ui->mod_launch_requested = 0;
    select_mod_screen(ui, ui->mod_return, ui->mod_return == SWAT3_UI_OPTIONS ? OPTION_MODS : 0);
  } else if (id == MOD_PREV || id == MOD_NEXT) {
    if (id == MOD_PREV && ui->mod_page > 0)
      ui->mod_page--;
    else if (id == MOD_NEXT)
      ui->mod_page++;
    ui->mod_focus_row = 0;
    select_mod_screen(ui, SWAT3_UI_MODS, 0);
  } else if (id == MOD_SAVE || id == MOD_LAUNCH) {
    const int failed = !ui->mods || swat3_mods_save(ui->mods, &ui->mod_draft) != 0;
    if (failed) {
      snprintf(ui->mod_status, sizeof ui->mod_status, "Could not save your mod order.");
    } else {
      ui->mod_apply_requested = 1;
      ui->mod_launch_requested = (uint8_t)(id == MOD_LAUNCH);
      snprintf(ui->mod_status, sizeof ui->mod_status, "Saved. Restart to apply.");
    }
  } else if (id == MOD_CLEAR) {
    swat3_mods_clear(&ui->mod_draft);
    snprintf(ui->mod_status, sizeof ui->mod_status, "Cleared draft mod selection.");
  } else if (id == MOD_DISABLE) {
    if (ui->mods && mod_target_index(ui) < ui->mods->files.count) {
      (void)swat3_mods_disable(&ui->mod_draft, mod_target_index(ui));
      snprintf(ui->mod_status, sizeof ui->mod_status, "Unsaved changes.");
    }
  } else if (id == MOD_MOVE_UP || id == MOD_MOVE_DOWN) {
    if (ui->mods && mod_target_index(ui) < ui->mods->files.count) {
      const size_t index = mod_target_index(ui);
      const size_t rank = swat3_mods_rank(&ui->mod_draft, index);
      swat3_mods_move(&ui->mod_draft, index, id == MOD_MOVE_UP);
      if (rank != swat3_mods_rank(&ui->mod_draft, index))
        snprintf(ui->mod_status, sizeof ui->mod_status, "Unsaved changes.");
    }
  } else if (id == MOD_REFRESH) {
    if (ui->mods && sim && sim->vfs && swat3_mods_refresh(ui->mods, sim->vfs) == 0) {
      ui->mod_draft = ui->mods->saved;
      sanitize_mod_draft(ui);
      select_mod_screen(ui, SWAT3_UI_MODS, 0);
    } else {
      snprintf(ui->mod_status, sizeof ui->mod_status, "Could not refresh Mods folder.");
    }
  } else if (id >= 0 && id < MOD_ROWS_PER_PAGE) {
    ui->mod_focus_row = id;
    const size_t index = ui->mod_page * MOD_ROWS_PER_PAGE + (size_t)id;
    if (ui->mods && index < ui->mods->files.count) {
      if (swat3_mods_toggle(&ui->mod_draft, index) == 0)
        snprintf(ui->mod_status, sizeof ui->mod_status, "Unsaved changes.");
      else
        snprintf(ui->mod_status, sizeof ui->mod_status, "Up to %d mods can be enabled.", SWAT3_MOD_ORDER_MAX);
    }
  }
}

static void mod_key(struct swat3_ui *ui, const struct swat3_sim *sim, int scancode)
{
  int ids[MOD_LAUNCH + 1];
  int count = 0;
  if (ui->btns_screen == SWAT3_UI_MODS && ui->nbtns > 0 && ui->nbtns <= (int)(sizeof ids / sizeof ids[0])) {
    count = ui->nbtns;
    for (int i = 0; i < count; i++)
      ids[i] = ui->btns[i].id;
  } else {
    count = mod_button_ids(ui, ids);
  }
  if (count <= 0)
    return;
  if (ui->selected_idx < 0 || ui->selected_idx >= count)
    ui->selected_idx = 0;
  const int id = ids[ui->selected_idx];
  if (id >= 0 && id < MOD_ROWS_PER_PAGE)
    ui->mod_focus_row = id;
  switch (scancode) {
  case SDL_SCANCODE_ESCAPE:
    mod_action(ui, sim, MOD_BACK);
    break;
  case SDL_SCANCODE_UP:
    ui->selected_idx = (ui->selected_idx + count - 1) % count;
    if (ids[ui->selected_idx] >= 0 && ids[ui->selected_idx] < MOD_ROWS_PER_PAGE)
      ui->mod_focus_row = ids[ui->selected_idx];
    break;
  case SDL_SCANCODE_DOWN:
    ui->selected_idx = (ui->selected_idx + 1) % count;
    if (ids[ui->selected_idx] >= 0 && ids[ui->selected_idx] < MOD_ROWS_PER_PAGE)
      ui->mod_focus_row = ids[ui->selected_idx];
    break;
  case SDL_SCANCODE_RETURN:
    mod_action(ui, sim, id);
    break;
  case SDL_SCANCODE_C:
    mod_action(ui, sim, MOD_CLEAR);
    break;
  case SDL_SCANCODE_D:
  case SDL_SCANCODE_DELETE:
  case SDL_SCANCODE_BACKSPACE:
    mod_action(ui, sim, MOD_DISABLE);
    break;
  case SDL_SCANCODE_R:
  case SDL_SCANCODE_F5:
    mod_action(ui, sim, MOD_REFRESH);
    break;
  case SDL_SCANCODE_LEFT:
  case SDL_SCANCODE_RIGHT:
    if (id < MOD_ROWS_PER_PAGE) {
      const size_t index = ui->mod_page * MOD_ROWS_PER_PAGE + (size_t)id;
      const size_t rank = swat3_mods_rank(&ui->mod_draft, index);
      swat3_mods_move(&ui->mod_draft, index, scancode == SDL_SCANCODE_LEFT);
      if (rank != swat3_mods_rank(&ui->mod_draft, index))
        snprintf(ui->mod_status, sizeof ui->mod_status, "Unsaved changes.");
    }
    break;
  }
}

enum {
  MISSION_MENU_RESUME,
  MISSION_MENU_OPTIONS,
  MISSION_MENU_RESTART,
  MISSION_MENU_ASSUME_AI,
  MISSION_MENU_OBSERVE,
  MISSION_MENU_END,
  MISSION_MENU_COUNT
};

static int local_actor_down(const struct swat3_ui *ui, const struct swat3_sim *sim)
{
  if (!ui || !sim)
    return 0;
  int idx = game_view_officer(ui, sim);
  if (idx >= 0)
    return sim->npcs[idx].health <= 0 || sim->npcs[idx].state == SWAT3_NPC_INCAPACITATED;
  return sim->player.health <= 0;
}

static int can_assume_ai(const struct swat3_ui *ui, const struct swat3_sim *sim)
{
  return has_network_session(ui) && sim && local_actor_down(ui, sim) &&
         swat3_mp_assume_ai_slot(sim, ui->local_slot) >= 0;
}

static int can_observe_mp(const struct swat3_ui *ui, const struct swat3_sim *sim)
{
  return has_network_session(ui) && sim && local_actor_down(ui, sim);
}

static int can_restart_mission(const struct swat3_ui *ui, const struct swat3_sim *sim)
{
  return sim && sim->loaded && sim->loaded_map[0] && !has_network_session(ui);
}

static int mission_menu_buttons_list(const struct swat3_ui *ui,
                                     const struct swat3_sim *sim,
                                     int ids[MISSION_MENU_COUNT])
{
  int count = 0;
  ids[count++] = MISSION_MENU_RESUME;
  ids[count++] = MISSION_MENU_OPTIONS;
  if (can_restart_mission(ui, sim))
    ids[count++] = MISSION_MENU_RESTART;
  if (can_assume_ai(ui, sim))
    ids[count++] = MISSION_MENU_ASSUME_AI;
  if (can_observe_mp(ui, sim))
    ids[count++] = MISSION_MENU_OBSERVE;
  ids[count++] = MISSION_MENU_END;
  return count;
}

static int can_restart_debrief(const struct swat3_ui *ui, const struct swat3_sim *sim)
{
  return can_restart_mission(ui, sim) &&
         (!ui->career_active || (ui->career.next == sim->current_mission && !career_complete(ui, sim)));
}

static void restart_mission(struct swat3_ui *ui, struct swat3_sim *sim, uint32_t seed)
{
  if (ui->career_active)
    swat3_sim_set_quick_mission(sim, NULL);
  if (swat3_sim_restart_mission(sim, seed) != 0) {
    ui->launch_failed = 1;
    return;
  }
  ui->launch_seed = sim->spawn_seed;
  ui->cmd_menu_open = 0;
  ui->cmd_selected = 0;
  ui->cmd_menu_id = 1u;
  ui->cmd_menu_team = 2u;
  ui->cmd_pending_valid = 0u;
  ui->radio_caption[0] = 0;
  swat3_sim_set_subordinate_mode(sim, ui->hud_force_subordinate != 0);
  ui->anim_valid = 0;
  ui->screen = SWAT3_UI_IN_GAME;
}

static void begin_options(struct swat3_ui *ui, const struct swat3_settings *settings)
{
  if (settings)
    ui->options_draft = *settings;
  else
    swat3_settings_defaults(&ui->options_draft);
  ui->options_editing = 1;
  ui->options_tab = 0;
  ui->keymap_cat = 0;
  ui->key_page = ui->key_capture = 0;
  ui->options_save_requested = 0;
  ui->options_error[0] = '\0';
}

static void leave_options(struct swat3_ui *ui)
{
  ui->options_editing = 0;
  ui->options_save_requested = 0;
  ui->options_error[0] = '\0';
  ui->screen = ui->options_return;
  ui->selected_idx = 0;
  ui->nbtns = 0;
  ui->btns_screen = ui->screen;
}

const struct swat3_settings *swat3_ui_pending_options(const struct swat3_ui *ui)
{
  return ui && ui->options_save_requested ? &ui->options_draft : NULL;
}

void swat3_ui_finish_options(struct swat3_ui *ui, const char *error)
{
  if (!ui || !ui->options_save_requested)
    return;
  if (error) {
    ui->options_save_requested = 0;
    snprintf(ui->options_error, sizeof ui->options_error, "%s", error);
  } else {
    leave_options(ui);
  }
}

static float step_option(float value, float step, float low, float high)
{
  float next = value + step;
  if (next < low)
    return high;
  if (next > high)
    return low;
  return next;
}

static int step_int_opt(int value, int step, int low, int high)
{
  int next = value + step;
  if (next < low) return low;
  if (next > high) return high;
  return next;
}

static void adjust_option(struct swat3_ui *ui, int id, int direction)
{
  struct swat3_settings *draft = &ui->options_draft;
  switch (id) {
  case OPTION_ASSIST:
    draft->aim_assist = (enum swat3_aim_assist)((draft->aim_assist + 3 + direction) % 3);
    break;
  case OPTION_FULLSCREEN:
    draft->fullscreen = !draft->fullscreen;
    break;
  case OPTION_SENSITIVITY_X:
    draft->sensitivity_x = step_option(draft->sensitivity_x, direction * .25f, .05f, 10.f);
    break;
  case OPTION_SENSITIVITY_Y:
    draft->sensitivity_y = step_option(draft->sensitivity_y, direction * .25f, .05f, 10.f);
    break;
  case OPTION_DEADZONE_LEFT:
    draft->deadzone_left = step_option(draft->deadzone_left, direction * .05f, 0.f, .5f);
    break;
  case OPTION_DEADZONE_RIGHT:
    draft->deadzone_right = step_option(draft->deadzone_right, direction * .05f, 0.f, .5f);
    break;
  case OPTION_FLASH_SHADOWS:
    draft->flashlight_shadows = !draft->flashlight_shadows;
    break;
  case OPTION_DLIGHT_SHADOWS:
    draft->dlight_shadows = (draft->dlight_shadows + 3 + direction) % 3;
    break;
  case OPTION_VOIP:
    draft->voip_enabled = !draft->voip_enabled;
    break;
  case OPTION_TAB1_SOUND_VOL:
    draft->sound_volume = step_int_opt(draft->sound_volume, direction * 5, 0, 100);
    break;
  case OPTION_TAB1_DIALOG_VOL:
    draft->dialog_volume = step_int_opt(draft->dialog_volume, direction * 5, 0, 100);
    break;
  case OPTION_TAB1_MUSIC_VOL:
    draft->music_volume = step_int_opt(draft->music_volume, direction * 5, 0, 100);
    break;
  case OPTION_TAB1_DIFFICULTY:
    draft->difficulty = (draft->difficulty + 3 + direction) % 3;
    break;
  case OPTION_TAB1_INVERT_MOUSE:
    draft->invert_mouse = !draft->invert_mouse;
    break;
  case OPTION_TAB1_BLOOD:
    draft->blood = !draft->blood;
    break;
  case OPTION_TAB1_BRIGHTNESS:
    draft->brightness = step_int_opt(draft->brightness, direction * 5, -50, 50);
    break;
  case OPTION_TAB1_DETAIL:
    draft->detail_level = (draft->detail_level + 3 + direction) % 3;
    break;
  case OPTION_TAB1_LIGHTMAPS:
    draft->lightmaps = !draft->lightmaps;
    break;
  case OPTION_TAB1_SHOOT_GG:
    draft->shoot_good_guys = !draft->shoot_good_guys;
    break;
  case OPTION_TAB1_OFFICER_AI:
    draft->officer_ai = (draft->officer_ai + 3 + direction) % 3;
    break;
  case OPTION_TAB1_SUSPECT_AI:
    draft->suspect_ai = (draft->suspect_ai + 3 + direction) % 3;
    break;
  default:
    return;
  }
  ui->options_error[0] = '\0';
}

enum {
  KEYS_PER_PAGE = 6,
  KEY_PREVIOUS = SWAT3_KEY_COUNT,
  KEY_NEXT,
  KEY_RESET,
  KEY_BACK
};

static const char *key_con_btn_token(enum swat3_key_binding b)
{
  static const char *const map[SWAT3_KEY_COUNT] = {
    [SWAT3_KEY_MOVE_FORWARD] = "btn_up",
    [SWAT3_KEY_MOVE_BACK] = "btn_down",
    [SWAT3_KEY_MOVE_LEFT] = "btn_left",
    [SWAT3_KEY_MOVE_RIGHT] = "btn_right",
    [SWAT3_KEY_RUN] = "btn_movefast",
    [SWAT3_KEY_CROUCH] = "btn_crouch",
    [SWAT3_KEY_LEAN_LEFT] = "btn_llean",
    [SWAT3_KEY_LEAN_RIGHT] = "btn_rlean",
    [SWAT3_KEY_USE] = "btn_usegeneric",
    [SWAT3_KEY_FLASHLIGHT] = "btn_flashlight",
    [SWAT3_KEY_FIRE] = "btn_fire",
    [SWAT3_KEY_ZOOM] = "btn_zoom",
    [SWAT3_KEY_RELOAD] = "btn_reload",
    [SWAT3_KEY_AMMO1] = "btn_ammo1",
    [SWAT3_KEY_AMMO2] = "btn_ammo2",
    [SWAT3_KEY_SHOUT] = "btn_comply",
    [SWAT3_KEY_COMMANDS] = "btn_cmdmenu",
    [SWAT3_KEY_FALL_IN] = "btn_uicommand0",
    [SWAT3_KEY_MOVE_CLEAR] = "btn_uicommand1",
    [SWAT3_KEY_OPEN_CLEAR] = "btn_uicommand2",
    [SWAT3_KEY_BANG_CLEAR] = "btn_uicommand3",
    [SWAT3_KEY_COVER_HOLD] = "btn_uicommand4",
    [SWAT3_KEY_RESTRAIN_SECURE] = "btn_uicommand5",
    [SWAT3_KEY_FLASHBANG] = "btn_flashbang",
    [SWAT3_KEY_UTIL_FLASHBANG] = "btn_flashbang",
    [SWAT3_KEY_UTIL_GAS] = "btn_csgas",
    [SWAT3_KEY_UTIL_LIGHT] = "btn_chemlite",
    [SWAT3_KEY_UTIL_CHARGE] = "btn_semtex",
    [SWAT3_KEY_UTIL_TOOLKIT] = "btn_toolkit",
    [SWAT3_KEY_UTIL_HANDCUFFS] = "btn_handcuffs",
    [SWAT3_KEY_UTIL_OPTIWAND] = "btn_optiwand",
    [SWAT3_KEY_GUN1] = "btn_gun1",
    [SWAT3_KEY_GUN2] = "btn_gun2",
    [SWAT3_KEY_MELEE] = NULL /* Use the binding's built-in label. */
  };
  return (unsigned)b < SWAT3_KEY_COUNT ? map[b] : NULL;
}

static int active_key_bindings(const struct swat3_ui *ui, enum swat3_key_binding out[SWAT3_KEY_COUNT])
{
  if (ui->keymap_cat >= 1 && ui->keymap_cat <= SWAT3_KMCAT_COUNT) {
    return (int)swat3_input_key_cat_bindings(
        (enum swat3_keymap_cat_id)(ui->keymap_cat - 1u), out, SWAT3_KEY_COUNT);
  }
  for (int i = 0; i < SWAT3_KEY_COUNT; i++)
    out[i] = (enum swat3_key_binding)i;
  return SWAT3_KEY_COUNT;
}

static int binding_count(const struct swat3_ui *ui)
{
  if (ui->screen == SWAT3_UI_PAD_BINDINGS)
    return (int)SWAT3_PAD_COUNT;
  enum swat3_key_binding list[SWAT3_KEY_COUNT];
  return active_key_bindings(ui, list);
}

static int binding_id_at(const struct swat3_ui *ui, int slot)
{
  if (ui->screen == SWAT3_UI_PAD_BINDINGS)
    return slot;
  enum swat3_key_binding list[SWAT3_KEY_COUNT];
  const int count = active_key_bindings(ui, list);
  return (slot >= 0 && slot < count) ? (int)list[slot] : 0;
}

static int binding_pages(const struct swat3_ui *ui)
{
  return (binding_count(ui) + KEYS_PER_PAGE - 1) / KEYS_PER_PAGE;
}

static void back_to_options(struct swat3_ui *ui)
{
  ui->selected_idx = ui->screen == SWAT3_UI_PAD_BINDINGS ? OPTION_PAD : OPTION_KEYS;
  ui->screen = SWAT3_UI_OPTIONS;
  ui->nbtns = 0;
  ui->btns_screen = ui->screen;
  ui->key_capture = 0;
  ui->options_error[0] = '\0';
}

static int keys_on_page(const struct swat3_ui *ui)
{
  const int left = binding_count(ui) - ui->key_page * KEYS_PER_PAGE;
  return left < KEYS_PER_PAGE ? left : KEYS_PER_PAGE;
}

static void key_page_action(struct swat3_ui *ui, int id)
{
  const int limit = ui->screen == SWAT3_UI_PAD_BINDINGS ? (int)SWAT3_PAD_COUNT : (int)SWAT3_KEY_COUNT;
  ui->options_error[0] = '\0';
  if (id >= 0 && id < limit) {
    ui->key_capture = id + 1;
  } else {
    ui->key_capture = 0;
    if (id == KEY_BACK) {
      back_to_options(ui);
    } else if (id == KEY_RESET) {
      if (ui->screen == SWAT3_UI_PAD_BINDINGS)
        memset(ui->options_draft.pad_override, 0, sizeof ui->options_draft.pad_override);
      else
        memset(ui->options_draft.key_override, 0, sizeof ui->options_draft.key_override);
    } else if (id == KEY_PREVIOUS || id == KEY_NEXT) {
      const int offset = id == KEY_PREVIOUS ? -1 : 1;
      const int pages = binding_pages(ui);
      ui->key_page = (ui->key_page + pages + offset) % pages;
      ui->selected_idx = 0;
      ui->nbtns = 0;
    }
  }
}

static void capture_key(struct swat3_ui *ui, int scancode)
{
  struct swat3_settings *draft = &ui->options_draft;
  const enum swat3_key_binding binding = (enum swat3_key_binding)(ui->key_capture - 1);
  ui->options_error[0] = '\0';
  if (scancode == SDL_SCANCODE_ESCAPE) {
    ui->key_capture = 0;
    return;
  }
  if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_NUM_SCANCODES)
    return;
  if (scancode == SDL_SCANCODE_BACKSPACE) {
    draft->key_override[binding] = SWAT3_KEY_UNBOUND;
  } else if (scancode != swat3_input_key(draft, binding)) {
    for (int id = 0; id < SWAT3_KEY_COUNT; id++) {
      if (swat3_input_key(draft, (enum swat3_key_binding)id) == scancode) {
        snprintf(ui->options_error, sizeof ui->options_error, "Already bound to %s",
                 swat3_input_key_label((enum swat3_key_binding)id));
        return;
      }
    }
    draft->key_override[binding] = scancode;
  }
  ui->key_capture = 0;
}

static void capture_pad(struct swat3_ui *ui, int button)
{
  struct swat3_settings *draft = &ui->options_draft;
  const enum swat3_pad_binding binding = (enum swat3_pad_binding)(ui->key_capture - 1);
  ui->options_error[0] = '\0';
  if (button == SDL_CONTROLLER_BUTTON_START) {
    ui->key_capture = 0;
    return;
  }
  if (!swat3_input_pad_button_allowed(button)) {
    snprintf(ui->options_error, sizeof ui->options_error, "That button is reserved");
    return;
  }
  const int previous = swat3_input_pad_button(draft, binding);
  if (button != previous) {
    for (int id = 0; id < SWAT3_PAD_COUNT; id++) {
      const enum swat3_pad_binding other = (enum swat3_pad_binding)id;
      if (swat3_input_pad_button(draft, other) == button) {
        draft->pad_override[id] = previous >= 0 ? previous + 1 : SWAT3_PAD_UNBOUND;
        snprintf(ui->options_error, sizeof ui->options_error, "Swapped with %s",
                 swat3_input_pad_label(other));
        break;
      }
    }
    draft->pad_override[binding] = button + 1;
  }
  ui->key_capture = 0;
}

static void clear_pad_binding(struct swat3_ui *ui)
{
  const int row = ui->selected_idx;
  if (ui->key_capture)
    ui->options_draft.pad_override[ui->key_capture - 1] = SWAT3_PAD_UNBOUND;
  else if (row >= 0 && row < keys_on_page(ui))
    ui->options_draft.pad_override[ui->key_page * KEYS_PER_PAGE + row] = SWAT3_PAD_UNBOUND;
  ui->key_capture = 0;
  ui->options_error[0] = '\0';
}

static void join_session(struct swat3_ui *ui, struct swat3_sim *sim,
                         const char *ip, uint16_t port)
{
  const int result = swat3_net_join(ui->net, ip, port);
  if (result != 0) {
    if (ui->screen == SWAT3_UI_JOIN_ADDRESS)
      snprintf(ui->mp_status, sizeof ui->mp_status, "%s",
               result == SWAT3_NET_TIMED_OUT ? "Connection timed out" : "Could not connect");
    else
      snprintf(ui->mp_status, sizeof ui->mp_status, "%s %s:%u",
               result == SWAT3_NET_TIMED_OUT ? "Connection timed out to" : "Connect failed to",
               ip, port);
    return;
  }
  swat3_ui_note_join(ui, ip, port);
  ui->local_slot = swat3_net_assigned_slot(ui->net);
  snprintf(ui->mp_status, sizeof ui->mp_status,
           "Connected to %s:%u (syncing mission snapshot)", ip, port);
  if (sim && sim->loaded == 0) {
    const char *mn = sim->nmissions > 0
                   ? sim->missions[ui->mission_cursor % sim->nmissions].map_name : "synthetic";
    (void)swat3_sim_load_mission_ex(sim, mn, ui->entry_cursor, ui->launch_seed);
  }
  ui->screen = SWAT3_UI_IN_GAME;
}

static void activate_btn(struct swat3_ui *ui, struct swat3_sim *sim,
                         struct swat3_settings *st, int btn_id)
{
  enum swat3_ui_screen before = ui->screen;
  ui->launch_failed = 0;
  switch (ui->screen) {
  case SWAT3_UI_MOVIE_UNAVAILABLE:
    if (btn_id == 0) ui->screen = ui->movie_return;
    break;
  case SWAT3_UI_MAIN_MENU:
    if (btn_id == 0 || btn_id == 1 || btn_id == 2) {
      if (ui->career_active) {
        ui->mission_cursor = 0;
        ui->briefing_scroll = 0;
        ui->entry_cursor = 0;
        ui->scenario_cursor = 0;
      }
      ui->career_active = btn_id == 1;
      if (ui->career_active) {
        if (sim)
          swat3_sim_set_quick_mission(sim, NULL);
        select_career_assignment(ui);
      }
      ui->screen = btn_id == 2 ? SWAT3_UI_MULTIPLAYER : SWAT3_UI_MISSION_SELECT;
    }
    else if (btn_id == 3) {
      begin_options(ui, st);
      ui->options_return = SWAT3_UI_MAIN_MENU;
      ui->screen = SWAT3_UI_OPTIONS;
    }
    else if (btn_id == 4) ui->screen = SWAT3_UI_QUIT_REQUESTED;
    ui->selected_idx = 0;
    break;

  case SWAT3_UI_MISSION_SELECT:
    if (career_complete(ui, sim)) {
      if (btn_id == 4)
        ui->screen = SWAT3_UI_MAIN_MENU;
      break;
    }
    if (ui->career_active && (btn_id == 0 || btn_id == 1 || btn_id == 8))
      break;
    if (ui->career_active && (btn_id == 2 || btn_id == 3)) {
      ui->preparing_squad = 1;
      ui->roster_return = SWAT3_UI_MISSION_SELECT;
      ui->roster_slot = 0;
      ui->screen = SWAT3_UI_ROSTER;
      break;
    }
    if ((btn_id == 0 || btn_id == 1) && sim && sim->nmissions > 0) {
      size_t step = btn_id == 0 ? sim->nmissions - 1 : 1;
      ui->mission_cursor = (ui->mission_cursor + step) % sim->nmissions;
      ui->briefing_scroll = 0;
      ui->briefing_tab = 0;
      ui->entry_cursor = 0;
      ui->scenario_cursor = 0;
    } else if (btn_id == 5 && ui->briefing_scroll > 0)
      ui->briefing_scroll--;
    else if (btn_id == 6 && ui->briefing_scroll < ui->briefing_scroll_max)
      ui->briefing_scroll++;
    else if (btn_id == 7 && sim && sim->vfs) {
      int nent = 1;
      if (ui->scenario_cursor > 0 &&
          (size_t)(ui->scenario_cursor - 1) < sim->nscenario_defs) {
        uint8_t ns = sim->scenario_defs[ui->scenario_cursor - 1].nstarts;
        nent = ns > 0 ? (int)ns : 1;
      } else if (sim->nmissions > 0) {
        uint8_t ne = sim->missions[ui->mission_cursor % sim->nmissions].nentrypoints;
        nent = ne > 0 ? (int)ne : 1;
      }
      ui->entry_cursor = (ui->entry_cursor + 1) % nent;
    } else if (btn_id == 8 && sim && sim->vfs && sim->nscenario_defs > 0) {
      ui->scenario_cursor = (ui->scenario_cursor + 1) % (int)(sim->nscenario_defs + 1);
      ui->entry_cursor = 0;
      ui->briefing_tab = 0;
    } else if (btn_id == 9) {
      ui->briefing_tab = (ui->briefing_tab + 1) & 3;
      ui->briefing_scroll = 0;
    } else if (btn_id == 2)
      ui->screen = SWAT3_UI_ARMORY;
    else if (btn_id == 3) {
      request_deployment(ui, sim);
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
    } else if (btn_id == 5 && sim && sim->vfs) {
      int nent = 1;
      if (ui->scenario_cursor > 0 &&
          (size_t)(ui->scenario_cursor - 1) < sim->nscenario_defs) {
        uint8_t ns = sim->scenario_defs[ui->scenario_cursor - 1].nstarts;
        nent = ns > 0 ? (int)ns : 1;
      } else if (sim->nmissions > 0) {
        uint8_t ne = sim->missions[ui->mission_cursor % sim->nmissions].nentrypoints;
        nent = ne > 0 ? (int)ne : 1;
      }
      ui->entry_cursor = (ui->entry_cursor + 1) % nent;
    }
    else if (btn_id == 6)
      ui->chosen_chemlites = ((ui->chosen_chemlites < 0 ? 6 : ui->chosen_chemlites) + 2) % 18;
    else if (btn_id == 1)
      ui->chosen_roe = (ui->chosen_roe == SWAT3_ROE_STEALTH) ? SWAT3_ROE_DYNAMIC : SWAT3_ROE_STEALTH;
    else if (btn_id == 2) {
      request_deployment(ui, sim);
    } else if (btn_id == 3) {
      ui->screen = SWAT3_UI_MISSION_SELECT;
    }
    break;

  case SWAT3_UI_MULTIPLAYER:
    if (btn_id == MP_HOST || btn_id == MP_HOST_TEN) {
      ui->mp_host_players = btn_id == MP_HOST_TEN ? SWAT3_NET_MAX_PLAYERS : SWAT3_NET_DEFAULT_PLAYERS;
      if (!host_mission(ui, sim))
        ui->mission_cursor = 0;
      if (ui->mp_host_players == SWAT3_NET_MAX_PLAYERS && ui->scenario_cursor) {
        ui->scenario_cursor = 0;
        ui->entry_cursor = 0;
      }
      ui->entry_cursor %= (int)host_entry_count(ui, sim);
      ui->mp_status[0] = '\0';
      ui->screen = SWAT3_UI_HOST_SETUP;
    } else if (btn_id == MP_JOIN_DIRECT) {
      open_join_address(ui);
    } else if (btn_id == MP_BACK) {
      ui->screen = SWAT3_UI_MAIN_MENU;
    } else if (btn_id >= MP_LAN_FIRST) {
      size_t count;
      const struct swat3_net_lan_host *hosts = swat3_net_lan_hosts(ui->net, &count);
      const size_t row = (size_t)(btn_id - MP_LAN_FIRST);
      if (row >= count)
        break;
      const struct swat3_net_lan_host *host = &hosts[row];
      if (host->beacon.gamemode >= SWAT3_MP_MODE_COUNT) {
        snprintf(ui->mp_status, sizeof ui->mp_status, "This host is running an unavailable mode");
      } else if (host->beacon.cur_players == host->beacon.max_players) {
        snprintf(ui->mp_status, sizeof ui->mp_status, "This session is full");
      } else {
        ui->mp_gamemode = host->beacon.gamemode;
        swat3_ui_set_hud_mode(ui,
                              (ui->mp_gamemode == SWAT3_MP_DEATHMATCH ||
                               ui->mp_gamemode == SWAT3_MP_LAST_MAN_STANDING) ? 1
                              : (swat3_mp_is_team_mode(ui->mp_gamemode) ? 2 : 0),
                              0);
        join_session(ui, sim, host->ip, host->beacon.tcp_port);
      }
    }
    break;

  case SWAT3_UI_HOST_SETUP:
    ui->mp_status[0] = '\0';
    if (btn_id == HOST_START) {
      request_deployment(ui, sim);
    } else if ((btn_id == HOST_MISSION_PREV || btn_id == HOST_MISSION_NEXT) && sim && sim->nmissions > 1) {
      const size_t step = btn_id == HOST_MISSION_PREV ? sim->nmissions - 1 : 1;
      ui->mission_cursor = (ui->mission_cursor + step) % sim->nmissions;
      ui->entry_cursor = 0;
      ui->scenario_cursor = 0;
      ui->nbtns = 0;
    } else if (btn_id == HOST_ENTRY) {
      ui->entry_cursor = (ui->entry_cursor + 1) % (int)host_entry_count(ui, sim);
    } else if (btn_id == HOST_MODE) {
      ui->mp_gamemode = (uint8_t)((ui->mp_gamemode + 1u) % SWAT3_MP_MODE_COUNT);
      ui->nbtns = 0;
    } else if (btn_id == HOST_MODEL && sim && sim->mp_cat && sim->mp_cat->nmodels > 0u) {
      ui->mp_model_idx = (uint8_t)((ui->mp_model_idx + 1u) % sim->mp_cat->nmodels);
      ui->nbtns = 0;
    } else if (btn_id == HOST_RULES) {
      if (ui->mp_gamemode <= SWAT3_MP_TEAM_COOP) {
        if (!ui->mp_assumable_ai && !ui->mp_career_10) {
          ui->mp_assumable_ai = 1u;
        } else if (ui->mp_assumable_ai && !ui->mp_career_10) {
          ui->mp_career_10 = 1u;
        } else {
          ui->mp_assumable_ai = 0u;
          ui->mp_career_10 = 0u;
        }
      } else if (ui->mp_gamemode == SWAT3_MP_LAST_MAN_STANDING) {
        if (ui->mp_max_lives == 0u && !ui->mp_life_support) {
          ui->mp_max_lives = 2u;
        } else if (ui->mp_max_lives > 0u && !ui->mp_life_support) {
          ui->mp_life_support = 1u;
        } else if (ui->mp_max_lives > 0u && ui->mp_life_support) {
          ui->mp_max_lives = 0u;
        } else {
          ui->mp_life_support = 0u;
        }
      } else {
        if (ui->mp_max_score == 0) ui->mp_max_score = 5;
        else if (ui->mp_max_score < 20) ui->mp_max_score = (int16_t)(ui->mp_max_score * 2);
        else ui->mp_max_score = 0;
      }
      ui->nbtns = 0;
    } else if (btn_id == HOST_SCENARIO && sim && sim->nscenario_defs) {
      ui->scenario_cursor = (ui->scenario_cursor + 1) % (int)(sim->nscenario_defs + 1);
      ui->entry_cursor = 0;
      ui->nbtns = 0;
      int ids[HOST_SETUP_CONTROLS];
      const int count = host_setup_buttons(ui, sim, ids);
      for (int i = 0; i < count; i++) {
        if (ids[i] == HOST_SCENARIO)
          ui->selected_idx = i;
      }
    } else if (btn_id == HOST_PORT) {
      snprintf(ui->mp_port_text, sizeof ui->mp_port_text, "%u", ui->mp_port);
      ui->screen = SWAT3_UI_HOST_PORT;
    } else if (btn_id == HOST_INPUT_BUFFER) {
      ui->mp_input_buffer = ui->mp_input_buffer < SWAT3_NET_MAX_INPUT_BUFFER
                          ? ui->mp_input_buffer + 3u : 0u;
    } else if (btn_id == HOST_BACK) {
      ui->screen = SWAT3_UI_MULTIPLAYER;
      ui->selected_idx = ui->mp_host_players == SWAT3_NET_MAX_PLAYERS ? MP_HOST_TEN : MP_HOST;
    }
    break;

  case SWAT3_UI_HOST_PORT:
  case SWAT3_UI_JOIN_ADDRESS: {
    const int port_edit = ui->screen == SWAT3_UI_HOST_PORT;
    char *draft = port_edit ? ui->mp_port_text : ui->mp_join_address;
    if (btn_id == (port_edit ? PORT_CANCEL : JOIN_CANCEL)) {
      ui->screen = port_edit ? SWAT3_UI_HOST_SETUP : SWAT3_UI_MULTIPLAYER;
      ui->selected_idx = port_edit ? 0 : MP_JOIN_DIRECT;
      ui->mp_status[0] = '\0';
    } else if (port_edit && btn_id == PORT_SAVE) {
      if (swat3_net_parse_port(draft, &ui->mp_port) == 0) {
        ui->screen = SWAT3_UI_HOST_SETUP;
        ui->mp_status[0] = '\0';
      } else {
        snprintf(ui->mp_status, sizeof ui->mp_status, "Use a port from 1 to 65535");
      }
    } else if (!port_edit && btn_id == JOIN_CONNECT) {
      char ip[SWAT3_NET_IPV4_TEXT];
      uint16_t port;
      if (swat3_net_parse_endpoint(draft, ip, &port) == 0)
        join_session(ui, sim, ip, port);
      else
        snprintf(ui->mp_status, sizeof ui->mp_status, "Check the IPv4 address and port");
    } else if (btn_id == KEYPAD_DELETE || btn_id == KEYPAD_CLEAR) {
      const size_t len = strlen(draft);
      draft[btn_id == KEYPAD_DELETE && len ? len - 1 : 0] = '\0';
      ui->mp_status[0] = '\0';
    } else if (btn_id >= 0 && btn_id < keypad_count(ui)) {
      swat3_ui_text_input(ui, port_edit ? port_keys[btn_id] : join_keys[btn_id]);
    }
    break;
  }

  case SWAT3_UI_MISSION_MENU:
    if (btn_id == MISSION_MENU_RESUME) {
      ui->screen = SWAT3_UI_IN_GAME;
    } else if (btn_id == MISSION_MENU_OPTIONS) {
      begin_options(ui, st);
      ui->options_return = SWAT3_UI_MISSION_MENU;
      ui->screen = SWAT3_UI_OPTIONS;
    } else if (btn_id == MISSION_MENU_RESTART && can_restart_mission(ui, sim)) {
      ui->screen = SWAT3_UI_CONFIRM_RESTART;
    } else if (btn_id == MISSION_MENU_ASSUME_AI && can_assume_ai(ui, sim)) {
      int next_s = swat3_mp_assume_ai_slot(sim, ui->local_slot);
      if (next_s >= 0) {
        ui->local_slot = next_s;
        ui->mp_observing = 0u;
        ui->screen = SWAT3_UI_IN_GAME;
      }
    } else if (btn_id == MISSION_MENU_OBSERVE && can_observe_mp(ui, sim)) {
      ui->mp_observing = 1u;
      const int max_s = (sim && sim->mp.active_slots > 0u) ? (int)sim->mp.active_slots : 5;
      const int team_start = (ui->mp_observe_team && max_s > 5) ? 5 : 0;
      const int team_end = (max_s > 5 && !ui->mp_observe_team) ? 5 : max_s;
      int next_s = (int)ui->mp_observe_slot + 1;
      if (next_s < team_start || next_s >= team_end)
        next_s = team_start;
      ui->mp_observe_slot = (uint8_t)next_s;
      ui->screen = SWAT3_UI_IN_GAME;
    } else if (btn_id == MISSION_MENU_END) {
      if (has_network_session(ui)) {
        const int hosting = swat3_net_mode(ui->net) == SWAT3_NET_HOST;
        swat3_ui_return_to_lobby(ui, hosting ? "Session ended" : "Left session");
      } else {
        if (sim && !sim->score.mission_complete && !swat3_sim_empty_training_complete(sim))
          swat3_sim_abort_mission(sim);
        swat3_ui_show_debrief(ui, sim);
      }
    }
    break;

  case SWAT3_UI_CONFIRM_RESTART:
    if (btn_id == 0)
      ui->screen = SWAT3_UI_MISSION_MENU;
    else if (btn_id == 1 && can_restart_mission(ui, sim))
      restart_mission(ui, sim, 0);
    break;

  case SWAT3_UI_OPTIONS:
    if (!ui->options_editing)
      begin_options(ui, st);
    if (btn_id == OPTION_APPLY) {
      ui->options_save_requested = 1;
    } else if (btn_id == OPTION_DISCARD) {
      leave_options(ui);
    } else if (btn_id == OPTION_MODS && option_count(ui) == OPTION_COUNT) {
      swat3_ui_open_mods(ui, SWAT3_UI_OPTIONS);
      return;
    } else if (btn_id == OPTION_KEYS || btn_id == OPTION_PAD) {
      ui->screen = btn_id == OPTION_PAD ? SWAT3_UI_PAD_BINDINGS : SWAT3_UI_KEY_BINDINGS;
      ui->key_page = ui->key_capture = 0;
    } else {
      adjust_option(ui, btn_id, 1);
    }
    break;

  case SWAT3_UI_MODS:
    mod_action(ui, sim, btn_id);
    return;

  case SWAT3_UI_KEY_BINDINGS:
  case SWAT3_UI_PAD_BINDINGS:
    key_page_action(ui, btn_id);
    break;

  case SWAT3_UI_DEBRIEF:
    if (has_network_session(ui) || (sim && sim->mp.active_slots > 0u)) {
      if (btn_id == COOP_DEBRIEF_LEAVE) {
        const int hosting = ui->net && swat3_net_mode(ui->net) == SWAT3_NET_HOST;
        swat3_ui_return_to_lobby(ui, hosting ? "Session ended" : "Left session");
      } else if (ui->net && swat3_net_mode(ui->net) == SWAT3_NET_HOST) {
        if (btn_id == COOP_DEBRIEF_ADVANCE && can_advance_coop(sim))
          ui->coop_action = SWAT3_UI_COOP_ADVANCE;
        else if (btn_id == COOP_DEBRIEF_RETRY)
          ui->coop_action = SWAT3_UI_COOP_RETRY;
      }
      break;
    }
    if (btn_id == 0) {
      if (ui->career_active) {
        if (is_offline_career(ui))
          swat3_career_finish_training(&ui->career, sim);
        select_career_assignment(ui);
      } else if (sim && sim->nmissions > 0) {
        ui->mission_cursor = (ui->mission_cursor + 1u) % sim->nmissions;
      }
      ui->entry_cursor = 0;
      ui->scenario_cursor = 0;
      ui->screen = SWAT3_UI_MISSION_SELECT;
    } else if (btn_id == 2 && can_restart_debrief(ui, sim)) {
      /* Standalone debrief restarts advance the spawn variant. Career retries
       * and pause-menu restarts keep the currently deployed variant. */
      uint32_t seed = 0;
      if (!ui->career_active) {
        seed = sim->spawn_seed * 1664525u + 1013904223u;
        if (!seed)
          seed = 0x51a70003u;
      }
      restart_mission(ui, sim, seed);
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
      if (ui->preparing_squad)
        ui->screen = SWAT3_UI_ARMORY;
      else
        ui->screen = (ui->roster_return == SWAT3_UI_MISSION_SELECT)
                     ? SWAT3_UI_MISSION_SELECT : SWAT3_UI_ARMORY;
      ui->preparing_squad = 0;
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

  case SWAT3_UI_EDUCATION: {
    size_t ntopics = swat3_ui_education_count();
    size_t cur = ntopics ? ((size_t)ui->educ_cursor % ntopics) : 0u;
    if (btn_id == EDUC_PREV && ntopics > 0u) {
      ui->educ_cursor = (int)((cur + ntopics - 1u) % ntopics);
      ui->educ_scroll = 0;
    } else if (btn_id == EDUC_NEXT && ntopics > 0u) {
      ui->educ_cursor = (int)((cur + 1u) % ntopics);
      ui->educ_scroll = 0;
    } else if (btn_id == EDUC_MOVIE && k_education_topics[cur].movie) {
      swat3_ui_queue_movie(ui, k_education_topics[cur].movie, SWAT3_UI_EDUCATION);
    } else if (btn_id == EDUC_TRAINING && sim) {
      const char *train = "MissionW";
      int found = 0;
      for (size_t i = 0; i < sim->nmissions; i++) {
        if (ui_ieq(sim->missions[i].map_name, "MissionW")) {
          train = sim->missions[i].map_name;
          found = 1;
          break;
        }
      }
      if (!found && sim->nmissions > 0)
        train = sim->missions[0].map_name;
      if (ui->career_active)
        swat3_sim_set_quick_mission(sim, NULL);
      if (swat3_sim_load_mission(sim, found || sim->nmissions ? train : "synthetic") == 0) {
        ui->cmd_menu_open = 0;
        ui->screen = SWAT3_UI_IN_GAME;
      } else {
        ui->launch_failed = 1;
      }
    } else if (btn_id == EDUC_BACK) {
      ui->screen = SWAT3_UI_MAIN_MENU;
    }
    break;
  }

  case SWAT3_UI_CREDITS:
    if (btn_id == 0 && ui->credits_scroll > 0)
      ui->credits_scroll -= 3;
    else if (btn_id == 1)
      ui->credits_scroll += 3;
    else if (btn_id == 2)
      ui->screen = SWAT3_UI_MAIN_MENU;
    break;

  default:
    break;
  }
  if (ui->screen != before) {
    if (ui->screen != SWAT3_UI_MULTIPLAYER && ui->screen != SWAT3_UI_JOIN_ADDRESS)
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
  if (ui->screen == SWAT3_UI_MOVIE_PLAYING) {
    ui->movie_skip_requested = 1u;
    return 1;
  }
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
  if (ui->screen == SWAT3_UI_MAIN_MENU) {
    int px = (int)(norm_x * (float)w);
    int py = (int)(norm_y * (float)h);
    int fx, fy, fw, fh;
    main_footer_rect(w, h, 0, &fx, &fy, &fw, &fh);
    if (px >= fx && px <= fx + fw && py >= fy && py <= fy + fh) {
      swat3_ui_open_education(ui);
      return 1;
    }
    main_footer_rect(w, h, 1, &fx, &fy, &fw, &fh);
    if (px >= fx && px <= fx + fw && py >= fy && py <= fy + fh) {
      swat3_ui_open_credits(ui);
      return 1;
    }
  }
  if (ui->screen == SWAT3_UI_ARMORY) {
    int px = (int)(norm_x * (float)w);
    int py = (int)(norm_y * (float)h);
    const int stock_slots = ui->armory_has_bg && w >= 640 && h >= 400;
    for (int slot = (stock_slots ? 0 : 1); slot < 5; slot++) {
      int fx, fy, fw, fh;
      armory_portrait_rect(w, h, ui->armory_has_bg, slot, &fx, &fy, &fw, &fh);
      if (px >= fx && px <= fx + fw && py >= fy && py <= fy + fh) {
        ui->roster_slot = slot;
        ui->roster_return = SWAT3_UI_ARMORY;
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
  if (!(binding_screen(ui->screen) && ui->key_capture)) {
    if (scancode == SDL_SCANCODE_GRAVE) {
      swat3_console_toggle(&ui->console);
      return 0;
    }
    if (ui->console.open) {
      if (scancode == SDL_SCANCODE_ESCAPE)
        ui->console.open = 0;
      else if (scancode == SDL_SCANCODE_RETURN || scancode == SDL_SCANCODE_KP_ENTER)
        (void)swat3_console_submit(&ui->console, sim, settings, NULL);
      else if (scancode == SDL_SCANCODE_BACKSPACE)
        swat3_console_backspace(&ui->console);
      return 0;
    }
  }
  if (ui->screen == SWAT3_UI_MOVIE_PLAYING) {
    if (scancode == SDL_SCANCODE_ESCAPE || scancode == SDL_SCANCODE_SPACE ||
        scancode == SDL_SCANCODE_RETURN || scancode == SDL_SCANCODE_KP_ENTER)
      ui->movie_skip_requested = 1u;
    return 0;
  }
  if (ui->screen == SWAT3_UI_LOADING_MISSION)
    return 0;
  if (ui->screen == SWAT3_UI_MODS) {
    mod_key(ui, sim, scancode);
    return 0;
  }
  if (network_keypad(ui)) {
    const int port = ui->screen == SWAT3_UI_HOST_PORT;
    if (scancode == SDL_SCANCODE_RETURN || scancode == SDL_SCANCODE_KP_ENTER)
      activate_btn(ui, sim, settings, port ? PORT_SAVE : JOIN_CONNECT);
    else if (scancode == SDL_SCANCODE_ESCAPE)
      activate_btn(ui, sim, settings, port ? PORT_CANCEL : JOIN_CANCEL);
    else if (scancode == SDL_SCANCODE_BACKSPACE)
      activate_btn(ui, sim, settings, KEYPAD_DELETE);
    else if (scancode == SDL_SCANCODE_DELETE)
      activate_btn(ui, sim, settings, KEYPAD_CLEAR);
    else if (scancode == SDL_SCANCODE_LEFT)
      move_keypad_focus(ui, -1, 0);
    else if (scancode == SDL_SCANCODE_RIGHT)
      move_keypad_focus(ui, 1, 0);
    else if (scancode == SDL_SCANCODE_UP)
      move_keypad_focus(ui, 0, -1);
    else if (scancode == SDL_SCANCODE_DOWN)
      move_keypad_focus(ui, 0, 1);
    return 0;
  }
  if (ui->screen == SWAT3_UI_HOST_SETUP && scancode == SDL_SCANCODE_ESCAPE) {
    activate_btn(ui, sim, settings, HOST_BACK);
    return 0;
  }
  /* In IN_GAME, NEVER mutate sim directly: return extended action bits so they
   * flow deterministically through lockstep & replay! */
  if (ui->screen == SWAT3_UI_IN_GAME) {
    if (scancode == SDL_SCANCODE_ESCAPE) {
      ui->helmetcam_mode = 0;
      ui->screen = SWAT3_UI_MISSION_MENU;
      ui->selected_idx = 0;
      ui->nbtns = 0;
      ui->btns_screen = ui->screen;
      return 0;
    }
    if (scancode <= SDL_SCANCODE_UNKNOWN)
      return 0;
    if (scancode == SDL_SCANCODE_TAB &&
        (has_network_session(ui) || (sim && sim->mp.active_slots > 0u))) {
      ui->scoreboard_open = (uint8_t)!ui->scoreboard_open;
      return 0;
    }
    if (ui->mp_observing && sim && sim->mp.active_slots > 0u) {
      const int max_s = (int)sim->mp.active_slots;
      const int tstart = (ui->mp_observe_team && max_s > 5) ? 5 : 0;
      const int tend = (max_s > 5 && !ui->mp_observe_team) ? 5 : max_s;
      const int tlen = tend - tstart;
      if (scancode == SDL_SCANCODE_LEFTBRACKET && tlen > 0) {
        int pos = (int)ui->mp_observe_slot - tstart;
        if (pos < 0 || pos >= tlen) pos = 0;
        ui->mp_observe_slot = (uint8_t)(tstart + ((pos + tlen - 1) % tlen));
        return 0;
      }
      if (scancode == SDL_SCANCODE_RIGHTBRACKET && tlen > 0) {
        int pos = (int)ui->mp_observe_slot - tstart;
        if (pos < 0 || pos >= tlen) pos = 0;
        ui->mp_observe_slot = (uint8_t)(tstart + ((pos + 1) % tlen));
        return 0;
      }
      if (scancode == SDL_SCANCODE_BACKSLASH && max_s > 5) {
        ui->mp_observe_team = (uint8_t)!ui->mp_observe_team;
        ui->mp_observe_slot = (uint8_t)(ui->mp_observe_team ? 5u : 0u);
        return 0;
      }
      if (scancode == SDL_SCANCODE_V) {
        ui->mp_observe_dual = (uint8_t)!ui->mp_observe_dual;
        return 0;
      }
    }
    if (scancode == swat3_input_key(settings, SWAT3_KEY_COMMANDS)) {
      ui->cmd_menu_open = !ui->cmd_menu_open;
      ui->cmd_menu_id = 1u;
      ui->cmd_menu_team = 2u;
      return 0;
    }
    if (ui->cmd_menu_open && ui->cmd_menu_id >= SWAT3_CUSTOM_CHAT_CAT_MIN &&
        ui->cmd_menu_id <= SWAT3_CUSTOM_CHAT_CAT_MAX && sim && sim->mp_cat) {
      int digit = -1;
      if (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_9)
        digit = scancode - SDL_SCANCODE_1;
      else if (scancode == SDL_SCANCODE_0 || scancode == SDL_SCANCODE_BACKSPACE) {
        ui->cmd_menu_id = 1u;
        if (scancode == SDL_SCANCODE_0)
          ui->cmd_menu_open = 0;
        return 0;
      }
      if (digit >= 0 && digit < SWAT3_CUSTOM_CHAT_SLOTS) {
        (void)swat3_mp_trigger_custom_chat(sim, ui->local_slot, (int)ui->cmd_menu_id, digit + 1);
        ui->cmd_menu_open = 0;
        ui->cmd_menu_id = 1u;
        return 0;
      }
    }
    if (ui->cmd_menu_open && ui->cmd_menu_id > 0u && sim && sim->hud_cat) {
      int digit = -1;
      if (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_9)
        digit = scancode - SDL_SCANCODE_1;
      else if (scancode == SDL_SCANCODE_0 || scancode == SDL_SCANCODE_BACKSPACE) {
        if (ui->cmd_menu_id > 1u)
          ui->cmd_menu_id = 1u;
        else
          ui->cmd_menu_open = 0;
        return 0;
      }
      if (digit >= 0 && digit < 9) {
        enum swat3_hud_role hrole = swat3_ui_active_hud_role(ui, sim);
        const struct swat3_hud_role_table *rt = swat3_hud_role_get(sim->hud_cat, hrole);
        if (rt && rt->nmenu > 0u) {
          struct swat3_hud_menu_ctx mctx;
          const struct swat3_hud_menu_row *slots[9];
          swat3_hud_menu_build_ctx(sim, hrole, ui->cmd_menu_id, ui->cmd_menu_team,
                                   has_network_session(ui), &mctx);
          swat3_hud_menu_resolve(rt, &mctx, slots);
          if (slots[digit]) {
            const struct swat3_hud_menu_row *row = slots[digit];
            if (row->team_sel <= 2u)
              ui->cmd_menu_team = row->team_sel;
            if (row->next_menu > 0u) {
              ui->cmd_menu_id = row->next_menu;
              return 0;
            }
            ui->cmd_pending_row = *row;
            ui->cmd_pending_valid = 1u;
            ui->cmd_menu_open = 0;
            ui->cmd_menu_id = 1u;
            return swat3_hud_menu_row_legacy_action(row);
          }
        }
      }
    }
    if (scancode == swat3_input_key(settings, SWAT3_KEY_WEAPON_TRAY)) {
      ui->weapon_tray_open = (uint8_t)!ui->weapon_tray_open;
      return 0;
    }
    if (sim && (scancode == swat3_input_key(settings, SWAT3_KEY_GUN1) ||
                scancode == swat3_input_key(settings, SWAT3_KEY_GUN2))) {
      const int want_pri = (scancode == swat3_input_key(settings, SWAT3_KEY_GUN1));
      const int idx = game_view_officer(ui, sim);
      const struct swat3_kit *kit = idx >= 0 ? &sim->npcs[idx].kit : &sim->player.kit;
      const swat3_weapon_id target = want_pri ? kit->primary_wpn : kit->sidearm;
      return (kit->active_wpn != target && swat3_weapon_get(&sim->weapons, target))
             ? SWAT3_ACTION_BIT(SWAT3_ACTION_SWAP_WEAPON) : 0u;
    }
    static const struct {
      enum swat3_key_binding binding;
      uint32_t action;
    } shortcuts[] = {
      {SWAT3_KEY_FALL_IN, SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_FALL_IN)},
      {SWAT3_KEY_MOVE_CLEAR, SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_MOVE_CLEAR)},
      {SWAT3_KEY_OPEN_CLEAR, SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_OPEN_CLEAR)},
      {SWAT3_KEY_BANG_CLEAR, SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_BANG_CLEAR)},
      {SWAT3_KEY_COVER_HOLD, SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_COVER_HOLD)},
      {SWAT3_KEY_RESTRAIN_SECURE, SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_RESTRAIN_SECURE)},
      {SWAT3_KEY_ROE, SWAT3_ACT_EXT_ROE},
      {SWAT3_KEY_FLASHLIGHT, SWAT3_ACT_EXT_FLASHLIGHT},
      {SWAT3_KEY_CROUCH, SWAT3_ACT_EXT_CROUCH},
      {SWAT3_KEY_FLASHBANG, SWAT3_ACT_EXT_FLASHBANG},
      {SWAT3_KEY_SHOUT, SWAT3_ACT_EXT_SHOUT},
      {SWAT3_KEY_MELEE, SWAT3_ACT_EXT_MELEE},
      {SWAT3_KEY_UTIL_NEXT, SWAT3_ACT_EXT_UTIL_NEXT},
      {SWAT3_KEY_UTIL_USE, SWAT3_ACT_EXT_UTIL_USE},
      {SWAT3_KEY_UTIL_FLASHBANG, SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_FLASHBANG)},
      {SWAT3_KEY_UTIL_GAS, SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_CSGAS)},
      {SWAT3_KEY_UTIL_LIGHT, SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_CHEMLITE)},
      {SWAT3_KEY_UTIL_CHARGE, SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_SEMTEX)},
      {SWAT3_KEY_UTIL_TOOLKIT, SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_TOOLKIT)},
      {SWAT3_KEY_UTIL_HANDCUFFS, SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_HANDCUFFS)},
      {SWAT3_KEY_UTIL_OPTIWAND, SWAT3_ACT_EXT_UTIL_SELECT(SWAT3_UTIL_OPTIWAND)}
    };
    for (size_t i = 0; i < sizeof shortcuts / sizeof shortcuts[0]; i++)
      if (scancode == swat3_input_key(settings, shortcuts[i].binding))
        return shortcuts[i].action;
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
  if (ui->screen == SWAT3_UI_MISSION_SELECT && !ui->career_active && sim) {
    struct swat3_quick_mission qm = sim->quick_mission;
    if (scancode == SDL_SCANCODE_S || scancode == SDL_SCANCODE_L) {
      char path[SWAT3_SETTINGS_PATH_SIZE];
      const int save = scancode == SDL_SCANCODE_S;
      const int ok = swat3_settings_config_path(path, "quick_mission.ini") == 0 &&
                     (save ? swat3_quick_mission_save(path, &qm)
                           : swat3_quick_mission_load(path, &qm)) == 0;
      if (ok && !save)
        swat3_sim_set_quick_mission(sim, &qm);
      ui->quick_mission_status = save ? (ok ? "SAVED" : "SAVE FAILED")
                                     : (ok ? "LOADED" : "LOAD FAILED");
      return 0;
    } else if (scancode == SDL_SCANCODE_Q) {
      if (!qm.enabled && !qm.suspect_count)
        qm = (struct swat3_quick_mission){1, 6, 4, 1};
      else
        qm.enabled = !qm.enabled;
    } else if (qm.enabled && (scancode == SDL_SCANCODE_LEFTBRACKET || scancode == SDL_SCANCODE_MINUS)) {
      if (qm.suspect_count > 1) qm.suspect_count--;
    } else if (qm.enabled && (scancode == SDL_SCANCODE_RIGHTBRACKET || scancode == SDL_SCANCODE_EQUALS)) {
      if (qm.suspect_count < 24) qm.suspect_count++;
    } else if (qm.enabled && scancode == SDL_SCANCODE_COMMA) {
      if (qm.civilian_count > 0) qm.civilian_count--;
    } else if (qm.enabled && scancode == SDL_SCANCODE_PERIOD) {
      if (qm.civilian_count < 16) qm.civilian_count++;
    } else if (qm.enabled && scancode == SDL_SCANCODE_K) {
      qm.difficulty = (qm.difficulty + 1u) % 4u;
    } else {
      goto mission_select_keys_done;
    }
    ui->quick_mission_status = NULL;
    swat3_sim_set_quick_mission(sim, &qm);
    return 0;
  }
mission_select_keys_done:
  if (ui->screen == SWAT3_UI_MISSION_SELECT && scancode == SDL_SCANCODE_TAB) {
    ui->briefing_tab = (ui->briefing_tab + 1) & 3;
    ui->briefing_scroll = 0;
    return 0;
  }
  if ((ui->screen == SWAT3_UI_ARMORY ||
       (ui->screen == SWAT3_UI_MISSION_SELECT && !ui->career_active)) &&
      scancode == 21) {
    ui->roster_return = ui->screen;
    ui->screen = SWAT3_UI_ROSTER;
    ui->selected_idx = 0;
    ui->nbtns = 0;
    ui->btns_screen = ui->screen;
    return 0;
  }

  int active_btns = (ui->nbtns > 0 && ui->btns_screen == ui->screen) ? ui->nbtns : 0;
  if (binding_screen(ui->screen)) {
    if (ui->screen == SWAT3_UI_PAD_BINDINGS && scancode == SDL_SCANCODE_BACKSPACE) {
      clear_pad_binding(ui);
    } else if (ui->key_capture) {
      if (ui->screen == SWAT3_UI_KEY_BINDINGS)
        capture_key(ui, scancode);
      else if (scancode == SDL_SCANCODE_ESCAPE)
        capture_pad(ui, SDL_CONTROLLER_BUTTON_START);
    } else if (scancode == SDL_SCANCODE_ESCAPE) {
      back_to_options(ui);
    } else if (ui->screen == SWAT3_UI_KEY_BINDINGS && scancode == SDL_SCANCODE_TAB) {
      ui->keymap_cat = (uint8_t)((ui->keymap_cat + 1u) & 3u);
      ui->key_page = 0;
      ui->selected_idx = 0;
      ui->nbtns = 0;
      ui->options_error[0] = '\0';
    } else if (ui->screen == SWAT3_UI_KEY_BINDINGS && scancode == SDL_SCANCODE_F10) {
      if (sim && sim->vfs) {
        uint8_t *cbuf = NULL;
        size_t clen = 0;
        char run_script[64] = "pcontrol.con";
        if (swat3_vfs_slurp(sim->vfs, "SWATDATA/ConFiles/Console.con", &cbuf, &clen) == 0) {
          (void)swat3_input_parse_console_con((const char *)cbuf, clen, run_script);
          free(cbuf);
        }
        char pc_path[128];
        snprintf(pc_path, sizeof pc_path, "SWATDATA/ConFiles/%.64s", run_script);
        uint8_t *pbuf = NULL;
        size_t plen = 0;
        if (swat3_vfs_slurp(sim->vfs, pc_path, &pbuf, &plen) == 0) {
          struct swat3_pcontrol_table pc;
          if (swat3_input_parse_pcontrol_con((const char *)pbuf, plen, &pc) == 0) {
            swat3_input_apply_pcontrol_defaults(&ui->options_draft, &pc);
            snprintf(ui->options_error, sizeof ui->options_error,
                     "Applied %.48s (%zu binds)", run_script, pc.count);
          }
          free(pbuf);
        }
      }
    } else if (scancode == SDL_SCANCODE_LEFT || scancode == SDL_SCANCODE_RIGHT) {
      key_page_action(ui, scancode == SDL_SCANCODE_LEFT ? KEY_PREVIOUS : KEY_NEXT);
    } else {
      const int page_size = keys_on_page(ui);
      const int count = page_size + 4;
      if (scancode == SDL_SCANCODE_UP)
        ui->selected_idx = (ui->selected_idx + count - 1) % count;
      else if (scancode == SDL_SCANCODE_DOWN)
        ui->selected_idx = (ui->selected_idx + 1) % count;
      else if (scancode == SDL_SCANCODE_RETURN) {
        const int id = ui->selected_idx < page_size
                         ? binding_id_at(ui, ui->key_page * KEYS_PER_PAGE + ui->selected_idx)
                         : KEY_PREVIOUS + ui->selected_idx - page_size;
        key_page_action(ui, id);
      }
    }
    return 0;
  }
  if (ui->screen == SWAT3_UI_OPTIONS) {
    if (scancode == SDL_SCANCODE_ESCAPE) {
      leave_options(ui);
      return 0;
    }
    if (scancode == SDL_SCANCODE_TAB) {
      if (!ui->options_editing)
        begin_options(ui, settings);
      ui->options_tab = !ui->options_tab;
      ui->selected_idx = 0;
      ui->nbtns = 0;
      ui->options_error[0] = '\0';
      return 0;
    }
    if (scancode == SDL_SCANCODE_LEFT || scancode == SDL_SCANCODE_RIGHT) {
      if (!ui->options_editing)
        begin_options(ui, settings);
      const int id = active_btns && ui->selected_idx >= 0 && ui->selected_idx < active_btns
                   ? ui->btns[ui->selected_idx].id : option_id_at(ui, ui->selected_idx);
      adjust_option(ui, id, scancode == SDL_SCANCODE_LEFT ? -1 : 1);
      return 0;
    }
  }
  if (ui->screen == SWAT3_UI_MISSION_MENU && scancode == SDL_SCANCODE_ESCAPE) {
    activate_btn(ui, sim, settings, MISSION_MENU_RESUME);
    return 0;
  }
  if (ui->screen == SWAT3_UI_CONFIRM_RESTART && scancode == SDL_SCANCODE_ESCAPE) {
    activate_btn(ui, sim, settings, 0);
    return 0;
  }
  int mm_ids[MISSION_MENU_COUNT];
  const int mission_menu_count = mission_menu_buttons_list(ui, sim, mm_ids);
  if (ui->screen == SWAT3_UI_MAIN_MENU) {
    if (scancode == SDL_SCANCODE_E) {
      swat3_ui_open_education(ui);
      return 0;
    }
    if (scancode == SDL_SCANCODE_C) {
      swat3_ui_open_credits(ui);
      return 0;
    }
  }
  if (ui->screen == SWAT3_UI_DEBRIEF && is_offline_career(ui) &&
      scancode == SDL_SCANCODE_M) {
    const char *m_avi = ui->career.last_awarded_medal
        ? swat3_career_medal_movie(ui->career.last_awarded_medal)
        : (career_complete(ui, sim) ? "career_won.avi"
           : (sim && sim->score.mission_failed ? "career_lost.avi" : NULL));
    if (m_avi) {
      swat3_ui_queue_movie(ui, m_avi, SWAT3_UI_DEBRIEF);
      return 0;
    }
  }
  if (ui->screen == SWAT3_UI_EDUCATION) {
    if (scancode == SDL_SCANCODE_PAGEUP || scancode == SDL_SCANCODE_LEFT) {
      if (ui->educ_scroll > 0) ui->educ_scroll -= 2;
      return 0;
    }
    if (scancode == SDL_SCANCODE_PAGEDOWN || scancode == SDL_SCANCODE_RIGHT) {
      if (ui->educ_scroll < ui->educ_scroll_max) ui->educ_scroll += 2;
      return 0;
    }
  }
  if (ui->screen == SWAT3_UI_CREDITS) {
    if (scancode == SDL_SCANCODE_PAGEUP || scancode == SDL_SCANCODE_LEFT) {
      if (ui->credits_scroll > 0) ui->credits_scroll -= 3;
      return 0;
    }
    if (scancode == SDL_SCANCODE_PAGEDOWN || scancode == SDL_SCANCODE_RIGHT) {
      ui->credits_scroll += 3;
      return 0;
    }
  }
  int educ_ids[5];
  const int educ_count = ui->screen == SWAT3_UI_EDUCATION
                       ? education_buttons_list(ui, educ_ids) : 0;
  size_t lan_count = 0;
  if (ui->screen == SWAT3_UI_MULTIPLAYER)
    swat3_net_lan_hosts(ui->net, &lan_count);
  int coop_ids[3];
  const int coop_count = ui->screen == SWAT3_UI_DEBRIEF &&
                         (has_network_session(ui) || (sim && sim->mp.active_slots > 0u))
                       ? coop_debrief_buttons(ui, sim, coop_ids) : 0;
  int host_ids[HOST_SETUP_CONTROLS];
  const int host_count = ui->screen == SWAT3_UI_HOST_SETUP ? host_setup_buttons(ui, sim, host_ids) : 0;
  int count = active_btns > 0 ? active_btns : host_count ? host_count : coop_count ? coop_count :
              ui->screen == SWAT3_UI_MISSION_MENU ? mission_menu_count :
              ui->screen == SWAT3_UI_CONFIRM_RESTART ? 2 :
              ui->screen == SWAT3_UI_DEBRIEF ? 2 + can_restart_debrief(ui, sim) :
              ui->screen == SWAT3_UI_MULTIPLAYER ? MP_LAN_FIRST + (int)lan_count :
              ui->screen == SWAT3_UI_MOVIE_UNAVAILABLE ? 1 :
              ui->screen == SWAT3_UI_EDUCATION ? educ_count :
              ui->screen == SWAT3_UI_CREDITS ? 3 :
              ui->screen == SWAT3_UI_OPTIONS ? option_count(ui) :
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
  } else if (scancode == 40) {
    int id = active_btns > 0 ? ui->btns[ui->selected_idx].id : ui->selected_idx;
    if (!active_btns && ui->screen == SWAT3_UI_OPTIONS)
      id = option_id_at(ui, ui->selected_idx);
    if (!active_btns && coop_count)
      id = coop_ids[id];
    if (!active_btns && host_count)
      id = host_ids[id];
    if (!active_btns && educ_count && id >= 0 && id < educ_count)
      id = educ_ids[id];
    if (!active_btns && ui->screen == SWAT3_UI_MISSION_MENU && id >= 0 && id < mission_menu_count)
      id = mm_ids[id];
    activate_btn(ui, sim, settings, id);
  } else if (scancode == 41) {
    if (coop_count)
      return 0;
    if (ui->screen == SWAT3_UI_EDIT_OFFICER || ui->screen == SWAT3_UI_CONFIRM_DEL_OFFICER)
      ui->screen = SWAT3_UI_ROSTER;
    else if (ui->screen == SWAT3_UI_ROSTER) {
      ui->screen = (ui->roster_return == SWAT3_UI_ARMORY ||
                    ui->roster_return == SWAT3_UI_MISSION_SELECT)
                   ? ui->roster_return : SWAT3_UI_MAIN_MENU;
      ui->preparing_squad = 0;
    } else if (ui->screen == SWAT3_UI_MOVIE_UNAVAILABLE)
      ui->screen = ui->movie_return;
    else
      ui->screen = SWAT3_UI_MAIN_MENU;
    ui->selected_idx = 0;
    ui->nbtns = 0;
    ui->btns_screen = ui->screen;
  }
  return 0;
}

int swat3_ui_consume_menu_cmd(struct swat3_ui *ui, struct swat3_sim *sim)
{
  if (!ui || !sim || !ui->cmd_pending_valid)
    return 0;
  ui->cmd_pending_valid = 0u;
  return swat3_sim_exec_menu_row(sim, &ui->cmd_pending_row, ui->cmd_menu_team);
}

static const struct {
  const char *label;
  uint32_t action;
} command_extras[] = {
  {"7. Toggle RoE", SWAT3_ACT_EXT_ROE},
  {"8. Flashlight", SWAT3_ACT_EXT_FLASHLIGHT},
  {"9. Crouch", SWAT3_ACT_EXT_CROUCH},
  {"10. Flashbang", SWAT3_ACT_EXT_FLASHBANG}
};

enum {
  COMMAND_UTILITY = SWAT3_CMD_COUNT + sizeof command_extras / sizeof command_extras[0],
  COMMAND_MENU_COUNT
};

int swat3_ui_pad_nav(struct swat3_ui *ui, struct swat3_sim *sim,
                    struct swat3_settings *settings, int button, uint32_t *actions)
{
  if (!ui || !actions) return 0;
  *actions = 0;
  if (ui->screen == SWAT3_UI_IN_GAME) {
    if (button == SDL_CONTROLLER_BUTTON_START) {
      *actions = swat3_ui_key_nav(ui, sim, settings, SDL_SCANCODE_ESCAPE);
    } else if (ui->cmd_menu_open && button == SDL_CONTROLLER_BUTTON_DPAD_UP) {
      ui->cmd_selected = (ui->cmd_selected + COMMAND_MENU_COUNT - 1) % COMMAND_MENU_COUNT;
    } else if (ui->cmd_menu_open && button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
      ui->cmd_selected = (ui->cmd_selected + 1) % COMMAND_MENU_COUNT;
    } else if (ui->cmd_menu_open && button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
      *actions = SWAT3_ACT_EXT_UTIL_NEXT;
      ui->cmd_selected = COMMAND_UTILITY;
    } else if (ui->cmd_menu_open && button == SDL_CONTROLLER_BUTTON_A) {
      int k = ui->cmd_selected;
      if (k >= 0 && k < SWAT3_CMD_COUNT)
        *actions = SWAT3_ACT_EXT_CMD_BIT(k);
      else if (k >= SWAT3_CMD_COUNT && k < COMMAND_UTILITY)
        *actions = command_extras[k - SWAT3_CMD_COUNT].action;
      else if (k == COMMAND_UTILITY)
        *actions = SWAT3_ACT_EXT_UTIL_USE;
      ui->cmd_menu_open = 0;
    } else if (ui->cmd_menu_open && button == SDL_CONTROLLER_BUTTON_B) {
      ui->cmd_menu_open = 0;
    } else if (button >= 0 && button == swat3_input_pad_button(settings, SWAT3_PAD_COMMANDS)) {
      ui->cmd_menu_open = !ui->cmd_menu_open;
      if (ui->cmd_menu_open)
        ui->cmd_menu_id = 0u;
    } else if (button >= 0 && button == swat3_input_pad_button(settings, SWAT3_PAD_FLASHLIGHT)) {
      *actions = SWAT3_ACT_EXT_FLASHLIGHT;
    } else if (button >= 0 && button == swat3_input_pad_button(settings, SWAT3_PAD_CROUCH)) {
      *actions = SWAT3_ACT_EXT_CROUCH;
    } else if (ui->mp_observing && sim && sim->mp.active_slots > 5u &&
               button == SDL_CONTROLLER_BUTTON_Y) {
      ui->mp_observe_team = (uint8_t)!ui->mp_observe_team;
      ui->mp_observe_slot = (uint8_t)(ui->mp_observe_team ? 5u : 0u);
    } else return 0;
    return 1;
  }
  if (ui->screen == SWAT3_UI_MOVIE_PLAYING) {
    if (button == SDL_CONTROLLER_BUTTON_A || button == SDL_CONTROLLER_BUTTON_B ||
        button == SDL_CONTROLLER_BUTTON_START || button == SDL_CONTROLLER_BUTTON_BACK)
      ui->movie_skip_requested = 1u;
    return 1;
  }
  if (ui->screen == SWAT3_UI_MAIN_MENU) {
    if (button == SDL_CONTROLLER_BUTTON_X) {
      swat3_ui_open_education(ui);
      return 1;
    }
    if (button == SDL_CONTROLLER_BUTTON_Y) {
      swat3_ui_open_credits(ui);
      return 1;
    }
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
  if (binding_screen(ui->screen) && ui->key_capture) {
    if (ui->screen == SWAT3_UI_PAD_BINDINGS)
      capture_pad(ui, button);
    else if (button == SDL_CONTROLLER_BUTTON_B || button == SDL_CONTROLLER_BUTTON_BACK)
      capture_key(ui, SDL_SCANCODE_ESCAPE);
    return 1;
  }
  if (ui->screen == SWAT3_UI_PAD_BINDINGS && button == SDL_CONTROLLER_BUTTON_Y) {
    clear_pad_binding(ui);
    return 1;
  }
  if (network_keypad(ui) && button == SDL_CONTROLLER_BUTTON_A) {
    activate_btn(ui, sim, settings, ui->selected_idx);
    return 1;
  }
  if ((ui->screen == SWAT3_UI_OPTIONS || ui->screen == SWAT3_UI_MODS ||
       network_keypad(ui) || binding_screen(ui->screen)) &&
      (button == SDL_CONTROLLER_BUTTON_DPAD_LEFT || button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) {
    *actions = swat3_ui_key_nav(ui, sim, settings,
        button == SDL_CONTROLLER_BUTTON_DPAD_LEFT ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT);
    return 1;
  }
  if (ui->screen == SWAT3_UI_CONFIRM_RESTART && button == SDL_CONTROLLER_BUTTON_START) {
    activate_btn(ui, sim, settings, 0);
    return 1;
  }
  if (ui->screen == SWAT3_UI_MISSION_MENU && button == SDL_CONTROLLER_BUTTON_START) {
    activate_btn(ui, sim, settings, MISSION_MENU_RESUME);
    return 1;
  }
  int key = button == SDL_CONTROLLER_BUTTON_DPAD_UP ? 82
          : button == SDL_CONTROLLER_BUTTON_DPAD_DOWN ? 81
          : button == SDL_CONTROLLER_BUTTON_A || button == SDL_CONTROLLER_BUTTON_START ? 40
          : button == SDL_CONTROLLER_BUTTON_B || button == SDL_CONTROLLER_BUTTON_BACK ? 41 : 0;
  if (key) *actions = swat3_ui_key_nav(ui, sim, settings, key);
  return 1;
}

static void shell_art_rect(const struct swat3_canvas *c, int *x, int *y,
                           int *w, int *h)
{
  *w = (int)c->w;
  *h = (int)c->h;
  if ((int64_t)*w * 3 > (int64_t)*h * 4)
    *w = (int)((int64_t)*h * 4 / 3);
  else
    *h = (int)((int64_t)*w * 3 / 4);
  *x = ((int)c->w - *w) / 2;
  *y = ((int)c->h - *h) / 2;
}

static int draw_shell_bg(struct swat3_canvas *c, struct swat3_tex_cache *tc,
                         const char *vpath)
{
  const struct swat3_image *bg = tc ? swat3_tex_cache_get(tc, vpath, 0) : NULL;
  if (bg && bg->w && bg->h) {
    int x, y, w, h;
    shell_art_rect(c, &x, &y, &w, &h);
    if (w != (int)c->w || h != (int)c->h)
      swat3_canvas_clear(c, 0x000000ffu);
    swat3_canvas_blit_scaled(c, bg, x, y, w, h, 0);
    return 1;
  }
  swat3_canvas_clear(c, 0x0b1524ffu);
  return 0;
}

/* Original UI strips use horizontal frames; the font's first row marks the
 * glyph boundaries, including the leading sentinel and space. Never draw markers. */
static void hud_region(struct swat3_canvas *c, const struct swat3_image *im,
                        int sx, int sy, int w, int h, int dx, int dy)
{
  if (!c || !c->fb || !c->w || !c->h || !im || !im->px ||
      sx < 0 || sy < 0 || w <= 0 || h <= 0 ||
      (int64_t)sx + w > (int64_t)im->w || (int64_t)sy + h > (int64_t)im->h)
    return;
  const int64_t right = (int64_t)dx + w;
  const int64_t bottom = (int64_t)dy + h;
  if ((int64_t)dx >= (int64_t)c->w || (int64_t)dy >= (int64_t)c->h ||
      right <= 0 || bottom <= 0)
    return;
  const int64_t x0 = dx < 0 ? -(int64_t)dx : 0;
  const int64_t y0 = dy < 0 ? -(int64_t)dy : 0;
  const int64_t x1 = right > (int64_t)c->w ? (int64_t)c->w - dx : w;
  const int64_t y1 = bottom > (int64_t)c->h ? (int64_t)c->h - dy : h;
  if (x0 >= x1 || y0 >= y1)
    return;
  for (int64_t y = y0; y < y1; y++) {
    const uint32_t *src = im->px + (size_t)((int64_t)sy + y) * im->w + (size_t)((int64_t)sx + x0);
    uint32_t *dst = c->fb + (size_t)((int64_t)dy + y) * c->w + (size_t)((int64_t)dx + x0);
    for (int64_t x = x0; x < x1; x++, src++, dst++) {
      const uint32_t p = *src;
      const uint32_t a = p & 255u;
      if (a == 0u)
        continue;
      if (a == 255u) {
        *dst = p;
        continue;
      }
      const uint32_t q = *dst;
      const uint32_t inv = 255u - a;
      uint32_t rb = ((p >> 8) & 0xff00ffu) * a + ((q >> 8) & 0xff00ffu) * inv;
      const uint32_t green = ((p >> 16) & 255u) * a + ((q >> 16) & 255u) * inv;
      rb = (rb + 0x10001u + ((rb >> 8) & 0xff00ffu)) & 0xff00ff00u;
      *dst = rb | (((green + 1u + (green >> 8)) >> 8) << 16) | 255u;
    }
  }
}

static int hud_font_marks(const struct swat3_image *font, uint32_t marks[228], size_t *out_n)
{
  if (!font || !font->px || font->h < 2)
    return 0;
  size_t count = 0;
  for (unsigned i = 0; i < font->w && count < 228u; i++) {
    if ((font->px[i] & 0xffu) && (font->px[i] >> 8))
      marks[count++] = i;
  }
  if (count < 220u || count > 227u)
    return 0;
  if (out_n)
    *out_n = count;
  return 1;
}

static unsigned hud_font_glyph_span(const uint32_t *marks, size_t nmarks,
                                    uint8_t ch, unsigned *out_start)
{
  if (ch == 0x20u) {
    if (out_start)
      *out_start = marks[0];
    unsigned spw = marks[1] - marks[0];
    if (spw >= 4u)
      return spw;
    if (nmarks > 34u) {
      unsigned half = (marks[34] - marks[33] + 1u) / 2u;
      return half >= 4u ? half : 4u;
    }
    return 4u;
  }
  if (ch < 0x21u || ch > 0x7Eu)
    return 0u;
  size_t k = (size_t)(ch - 32u);
  if (k + 1u >= nmarks)
    return 0u;
  if (out_start)
    *out_start = marks[k];
  return marks[k + 1u] - marks[k];
}

static void hud_text_with_marks(struct swat3_canvas *c, const struct swat3_image *font,
                                 const uint32_t *marks, size_t nmarks,
                                 int x, int y, const char *text)
{
  if (!nmarks) {
    swat3_canvas_draw_text(c, x, y, 1, 0xd6e8f8ffu, text);
    return;
  }
  for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
    unsigned start = 0;
    unsigned w = hud_font_glyph_span(marks, nmarks, *p, &start);
    if (!w) {
      x += 4;
      continue;
    }
    if (*p != 0x20u)
      hud_region(c, font, (int)start, 1, (int)w, (int)font->h - 1, x, y);
    x += (int)w;
  }
}

static inline void hud_text(struct swat3_canvas *c, const struct swat3_image *font,
                             int x, int y, const char *text)
{
  uint32_t marks[228];
  size_t nmarks = 0;
  hud_font_marks(font, marks, &nmarks);
  hud_text_with_marks(c, font, marks, nmarks, x, y, text);
}

struct hud_ray_result { int hit_res, hit_npc; float hit_dist; };

static struct hud_ray_result hud_reticle_ray(const struct swat3_sim *sim,
                                              const struct swat3_camera *cam)
{
  static struct {
    const struct swat3_sim *sim;
    uint64_t generation, tick;
    struct swat3_vec3 pos;
    float yaw, pitch;
    int valid;
    struct hud_ray_result result;
  } cache;
  if (!cam) return (struct hud_ray_result){0, -1, 0.0f};
  if (!cache.valid || cache.sim != sim || cache.generation != sim->scene_generation ||
      cache.tick != sim->tick || memcmp(&cache.pos, &cam->pos, sizeof cache.pos) ||
      memcmp(&cache.yaw, &cam->yaw_rad, sizeof cache.yaw) ||
      memcmp(&cache.pitch, &cam->pitch_rad, sizeof cache.pitch)) {
    cache.sim = sim; cache.generation = sim->scene_generation; cache.tick = sim->tick;
    cache.pos = cam->pos; cache.yaw = cam->yaw_rad; cache.pitch = cam->pitch_rad;
    cache.result = (struct hud_ray_result){0, -1, 0.0f};
    cache.result.hit_res = swat3_sim_raycast_npc_pose(sim, cam->pos, cam->yaw_rad,
        cam->pitch_rad, 420.0f, &cache.result.hit_npc, &cache.result.hit_dist);
    cache.valid = 1;
  }
  return cache.result;
}

static uint64_t hud_hash(uint64_t hash, const void *data, size_t size)
{
  const unsigned char *p = data;
  while (size--) { hash ^= *p++; hash *= UINT64_C(1099511628211); }
  return hash;
}

struct hud_band_scan { const struct swat3_canvas *canvas; uint8_t occupied[64]; };
static void hud_scan_bands(unsigned begin, unsigned end, void *arg)
{
  struct hud_band_scan *scan = arg;
  const struct swat3_canvas *c = scan->canvas;
  for (unsigned band = begin; band < end; band++) {
    unsigned y = band * 16u, rows = c->h - y;
    if (rows > 16u) rows = 16u;
    const uint32_t *p = c->fb + (size_t)y * c->w;
    size_t n = (size_t)rows * c->w, i = 0;
    int found = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    uint32x4_t acc = vdupq_n_u32(0), mask = vdupq_n_u32(255u);
    for (; i + 4 <= n; i += 4) acc = vorrq_u32(acc, vandq_u32(vld1q_u32(p + i), mask));
#if defined(__aarch64__)
    found = vmaxvq_u32(acc) != 0;
#else
    uint32x2_t pair = vorr_u32(vget_low_u32(acc), vget_high_u32(acc));
    found = (vget_lane_u32(pair, 0) | vget_lane_u32(pair, 1)) != 0;
#endif
#endif
    for (; !found && i < n; i++) found = (p[i] & 255u) != 0;
    scan->occupied[band] = (uint8_t)found;
  }
}

static int render_asset_hud(struct swat3_ui *ui, const struct swat3_sim *sim,
                            const struct swat3_player *local,
                            const struct swat3_camera *cam,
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
  const struct swat3_hud_role_table *rt = sim->hud_cat
      ? swat3_hud_role_get(sim->hud_cat, swat3_ui_active_hud_role(ui, sim)) : NULL;
  if(!font||!ekg||!ret||(!rt && !mode))return 0;

  static const struct swat3_image *cached_font;
  static const void *cached_px;
  static unsigned cached_w, cached_h;
  static uint32_t marks[228];
  static size_t nmarks;
  if (cached_font != font || cached_px != font->px ||
      cached_w != font->w || cached_h != font->h) {
    cached_font = font;
    cached_px = font->px;
    cached_w = font->w;
    cached_h = font->h;
    nmarks = 0;
    hud_font_marks(font, marks, &nmarks);
  }
  int dialog_x = 8, dialog_y = (int)c->h - 120;
  if (rt) {
    const struct hud_ray_result ray = hud_reticle_ray(sim, cam);
    int hit_npc = ray.hit_npc;
    float hit_dist = ray.hit_dist;
    int hit_res = ray.hit_res;
    int target_kind = 0;
    int has_use = (kit->channel_kind != SWAT3_CHAN_NONE);
    if (hit_res == 1 &&
        hit_npc >= 0 && (size_t)hit_npc < sim->nnpcs) {
      target_kind = 2;
      if (hit_dist <= 96.0f && sim->npcs[hit_npc].state == SWAT3_NPC_SURRENDERING)
        has_use = 1;
    }
    if (!target_kind) {
      for (size_t d = 0; d < sim->ndrops; d++) {
        if (!sim->drops[d].active || sim->drops[d].secured) continue;
        float dx = sim->drops[d].pos.x - local->pos.x;
        float dy = sim->drops[d].pos.y - local->pos.y;
        float dz = sim->drops[d].pos.z - local->pos.z;
        if (dx * dx + dy * dy + dz * dz <= 96.0f * 96.0f) {
          target_kind = 1;
          has_use = 1;
          break;
        }
      }
    }
    for (size_t i = 0; i < rt->nindicators; i++) {
      const struct swat3_hud_indicator_def *ind = &rt->indicators[i];
      struct swat3_hud_indicator_state ist;
      swat3_hud_eval_indicator(sim, local, ind, (int)c->w, (int)c->h, 0, 0,
                               has_use, target_kind, 0, ui->cmd_menu_open, &ist);
      if (ui_ieq(ind->name, "DialogText")) {
        dialog_x = ist.x > 0 ? ist.x : 8;
        dialog_y = ist.y;
        continue;
      }
      if (!ist.visible || ui_ieq(ind->name, "CommandMenu"))
        continue;
      const struct swat3_image *im = ist.sprite_path[0]
          ? swat3_tex_cache_get(tc, ist.sprite_path, 1) : NULL;
      if (im && im->w > 0 && im->h > 0) {
        unsigned fcnt = ind->frames > 1 ? (unsigned)ind->frames : 1u;
        int fw = (fcnt > 1 && im->w >= fcnt && (im->w % fcnt) == 0)
               ? (int)(im->w / fcnt)
               : ((fcnt > 1 && im->w > im->h) ? (int)(im->w / fcnt) : (int)im->w);
        if (fw < 1) fw = (int)im->w;
        int eh = (int)im->h;
        swat3_hud_anchor_xy(ind->pos, ind->x_off, ind->y_off, (int)c->w, (int)c->h,
                            fw, eh, &ist.x, &ist.y);
        int fidx = (fw < (int)im->w && fcnt > 1) ? (int)(ist.frame % fcnt) : 0;
        hud_region(c, im, fidx * fw, 0, fw, eh, ist.x, ist.y);
        if (ui_ieq(ind->name, "Exit") && ist.text[0])
          hud_text_with_marks(c, font, marks, nmarks, ist.x, ist.y + eh + 2, ist.text);
      } else {
        if (c->w < 72 || c->h < 12)
          continue;
        swat3_hud_anchor_xy(ind->pos, ind->x_off, ind->y_off, (int)c->w, (int)c->h,
                            72, 12, &ist.x, &ist.y);
        if (ist.x < 0) ist.x = 0;
        if (ist.y < 0) ist.y = 0;
        if (ist.x > (int)c->w - 72) ist.x = (int)c->w - 72;
        if (ist.y > (int)c->h - 12) ist.y = (int)c->h - 12;
        swat3_canvas_fill_rect(c, ist.x, ist.y, 72, 12, 0x081322d8u);
        swat3_canvas_stroke_rect(c, ist.x, ist.y, 72, 12, 0xf2c94cffu);
        swat3_canvas_draw_text(c, ist.x + 3, ist.y + 3, 1, 0xf2c94cffu,
                               ist.text[0] ? ist.text : ind->name);
      }
    }
  } else {
    /* Legacy synthetic UIOfficerLead fixture path (no hud_cat loaded):
     * HealthMeter = right center (two frames, 1 second), Mode = bottom right. */
    int ew=(int)ekg->w/2, eh=(int)ekg->h;
    hud_region(c,ekg,(int)((sim->tick/30)%2)*ew,0,ew,eh,(int)c->w-ew,((int)c->h-eh)/2);
    swat3_canvas_blit_scaled(c,mode,(int)c->w-(int)mode->w,(int)c->h-(int)mode->h,(int)mode->w,(int)mode->h,1);
  }
  swat3_canvas_blit_scaled(c,ret,((int)c->w-(int)ret->w)/2,((int)c->h-(int)ret->h)/2,(int)ret->w,(int)ret->h,1);
  snprintf(text,sizeof text,"%.96s  %d / %d",gun->name,
      kit->mag_ammo[kit->ammo_slot][kit->active_wpn],kit->reserve_ammo[kit->ammo_slot][kit->active_wpn]);
  hud_text_with_marks(c,font,marks,nmarks,(int)c->w-250,(int)c->h-23,text);
  snprintf(text,sizeof text,"FLASHBANGS: %d",kit->flashbangs);
  hud_text_with_marks(c,font,marks,nmarks,(int)c->w-250,(int)c->h-42,text);
  if(ui->radio_caption[0]) {
    /* Measure the same atlas advances that hud_text draws. A narrow glyph
     * must not wrap at the old fixed nine-pixel character estimate. */
    const char *p=ui->radio_caption;
    unsigned width=c->w>16?c->w-16:1;
    for(int row=0;*p&&row<4;row++) {
      while(*p==' ')p++;
      size_t n=0,space=0;unsigned used=0;
      while(p[n]&&p[n]!='\n'&&n<sizeof ui->radio_caption-1) {
        unsigned ch=(unsigned char)p[n],advance=8;
        if(nmarks) {
          unsigned sp = hud_font_glyph_span(marks, nmarks, (uint8_t)ch, NULL);
          advance = sp ? sp : 4u;
        }
        if(n&&used+advance>width)break;
        used+=advance;if(p[n]==' ')space=n;n++;
      }
      if(p[n]&&p[n]!='\n'&&space)n=space;
      char line[512];memcpy(line,p,n);line[n]=0;
      hud_text_with_marks(c,font,marks,nmarks,dialog_x,dialog_y+row*19,line);p+=n;
      if(*p=='\n')p++;
    }
  } else for(int i=1;i<4;i++)
    hud_text_with_marks(c,font,marks,nmarks,dialog_x,dialog_y+(i-1)*19,sim->radio_log[i]);
  if (ui->weapon_tray_open && rt && rt->nbuttons > 0) {
    const int tcx = (int)c->w / 2, tcy = (int)c->h / 2;
    for (size_t i = 0; i < rt->nbuttons; i++) {
      const struct swat3_hud_button_def *btn = &rt->buttons[i];
      struct swat3_hud_button_state bst;
      swat3_hud_eval_button(sim, local, btn, &bst);
      int bx = tcx + btn->x_off - 42;
      int by = tcy + btn->y_off - 12;
      if (bx < 4) bx = 4;
      if (by < 4) by = 4;
      if (bx + 84 > (int)c->w - 4) bx = (int)c->w - 88;
      if (by + 24 > (int)c->h - 4) by = (int)c->h - 28;
      uint32_t edge = bst.active ? 0xf2c94cffu : (bst.available ? 0x56ccf2ffu : 0x506070ffu);
      swat3_canvas_fill_rect(c, bx, by, 84, 24, 0x071220d8u);
      swat3_canvas_stroke_rect(c, bx, by, 84, 24, edge);
      const struct swat3_image *bim = bst.sprite_path[0]
          ? swat3_tex_cache_get(tc, bst.sprite_path, 1) : NULL;
      if (bim && bim->w > 0 && bim->h > 0)
        swat3_canvas_blit_scaled(c, bim, bx + 2, by + 2, 20, 20, 1);
      char btxt[40];
      snprintf(btxt, sizeof btxt, "%.9s:%d", btn->name, (int)bst.count);
      swat3_canvas_draw_text(c, bx + 24, by + 8, 1, edge, btxt);
    }
  }
  return 1;
}

struct shell_button {
  int id, x, y;
  const char *sprite;
};

static int shell_button_images(const struct swat3_ui *ui, struct swat3_tex_cache *tc,
                               const struct shell_button *buttons, unsigned count,
                               const struct swat3_image **images)
{
  if (!tc || !tc->vfs || count>16 || ui->nbtns+(int)count>16) return 0;
  for (unsigned i=0;i<count;i++) {
    const struct swat3_image *im = swat3_tex_cache_get(tc, buttons[i].sprite, 1);
    if (!im || !im->w || im->w % 3 || !im->h) return 0;
    if (images) images[i] = im;
  }
  return 1;
}

static int shell_buttons_ready(const struct swat3_ui *ui, struct swat3_tex_cache *tc,
                               const struct shell_button *buttons, unsigned count)
{
  return shell_button_images(ui, tc, buttons, count, NULL);
}

static int shell_buttons(struct swat3_ui *ui, struct swat3_canvas *c,
                           struct swat3_tex_cache *tc,
                           const struct shell_button *buttons, unsigned count)
{
  const struct swat3_image *images[16];
  if (!shell_button_images(ui, tc, buttons, count, images)) return 0;
  int art_x, art_y, art_w, art_h;
  shell_art_rect(c, &art_x, &art_y, &art_w, &art_h);
  for (unsigned i=0;i<count;i++) {
    const struct swat3_image *im=images[i];unsigned fw=im->w/3;
    unsigned sx=ui->selected_idx==ui->nbtns?fw:0;
    int x=art_x+buttons[i].x*art_w/800,y=art_y+buttons[i].y*art_h/600;
    int w=(int)fw*art_w/800,h=(int)im->h*art_h/600;
    add_btn(ui,buttons[i].id,x,y,w,h,"");
    swat3_canvas_blit_region_scaled(c,im,sx,0,fw,im->h,x,y,w,h,1);
  }
  return 1;
}

static void draw_modshell_btn(struct swat3_ui *ui, struct swat3_canvas *c,
                              struct swat3_tex_cache *tc, int id,
                              int x, int y, int w, int h,
                              const char *tex_base, const char *fallback)
{
  const int sel = (ui->nbtns == ui->selected_idx);
  char path[128];
  snprintf(path, sizeof path, "Modshell/%s_%s.bmp", tex_base, sel ? "flyby" : "up");
  const struct swat3_image *im = tc ? swat3_tex_cache_get(tc, path, 1) : NULL;
  if (!im) {
    snprintf(path, sizeof path, "Modshell/%s_up.bmp", tex_base);
    im = tc ? swat3_tex_cache_get(tc, path, 1) : NULL;
  }
  add_btn(ui, id, x, y, w, h, fallback);
  if (im) {
    swat3_canvas_blit_scaled(c, im, x, y, w, h, 1);
    if (sel)
      swat3_canvas_stroke_rect(c, x, y, w, h, 0xf2c94cffu);
  } else {
    draw_btn_range(ui, c, 1, ui->nbtns - 1);
  }
}

static int render_asset_modshell(struct swat3_ui *ui, struct swat3_canvas *c,
                                 struct swat3_tex_cache *tc)
{
  if (!tc || !tc->vfs)
    return 0;
  const struct swat3_image *bg = swat3_tex_cache_get(tc, "Modshell/modscreenbackground.bmp", 0);
  if (!bg)
    return 0;

  swat3_canvas_clear(c, 0x081322ffu);
  const int dw = (int)c->w >= 640 ? 332 : ((int)c->w * 332) / 640;
  const int dh = (int)c->h >= 520 ? 507 : ((int)c->h - 12);
  const int dx = ((int)c->w - dw) / 2;
  const int dy = ((int)c->h - dh) / 2;
  swat3_canvas_blit_scaled(c, bg, dx, dy, dw, dh, 0);

  const int sx = (20 * dw) / 332;
  const int lw = (264 * dw) / 332;
  const int rh = (24 * dh) / 507;
  const int y_list = dy + (56 * dh) / 507;
  swat3_canvas_draw_text(c, dx + sx, dy + (16 * dh) / 507, 1, 0xf2c94cffu, "MODS");
  const char *status = ui->mod_status[0] ? ui->mod_status : ui->mods ? ui->mods->notice : "";
  if (*status)
    draw_text_clipped(c, dx + sx, dy + (34 * dh) / 507, 1, 0xdde8f5ffu, dw - 2 * sx, status);

  const int rows = (int)mods_on_page(ui);
  const struct swat3_image *chk = swat3_tex_cache_get(tc, "Modshell/checkboxswatch.bmp", 1);
  for (int i = 0; i < rows; i++) {
    const size_t index = ui->mod_page * MOD_ROWS_PER_PAGE + (size_t)i;
    const size_t rank = swat3_mods_rank(&ui->mod_draft, index);
    const char *name = ui->mods->files.paths[index] + 5;
    const int ry = y_list + i * (rh + 3);
    char label[112];
    if (rank)
      snprintf(label, sizeof label, "%2zu  %.78s", rank, name);
    else
      snprintf(label, sizeof label, "Off %.78s", name);
    add_btn(ui, i, dx + sx, ry, lw, rh, label);
    draw_btn_range(ui, c, 1, ui->nbtns - 1);
    if (rank && chk)
      swat3_canvas_blit_scaled(c, chk, dx + sx + 4, ry + (rh - 11) / 2, 11, 11, 1);
  }

  const int ax = dx + sx + lw + 6;
  const int aw = (21 * dw) / 332;
  const int ah = (18 * dh) / 507;
  draw_modshell_btn(ui, c, tc, MOD_MOVE_UP, ax, y_list + 4, aw, ah, "Up_Arrow", "UP");
  draw_modshell_btn(ui, c, tc, MOD_MOVE_DOWN, ax, y_list + ah + 12, aw, ah, "Down_Arrow", "DN");

  if (ui->mod_page)
    draw_modshell_btn(ui, c, tc, MOD_PREV, dx + sx, dy + (254 * dh) / 507, 70, 20, "Prev", "PREV");
  if (ui->mods && (ui->mod_page + 1) * MOD_ROWS_PER_PAGE < ui->mods->files.count)
    draw_modshell_btn(ui, c, tc, MOD_NEXT, dx + sx + 80, dy + (254 * dh) / 507, 70, 20, "Next", "NEXT");

  const int bw = (121 * dw) / 332;
  const int bh = (25 * dh) / 507;
  const int col1 = dx + (34 * dw) / 332;
  const int col2 = dx + (177 * dw) / 332;
  const int row1 = dy + (330 * dh) / 507;
  const int row2 = dy + (370 * dh) / 507;
  const int row3 = dy + (414 * dh) / 507;
  draw_modshell_btn(ui, c, tc, MOD_CLEAR,   col1, row1, bw, bh, "Clear_Button",   "Clear");
  draw_modshell_btn(ui, c, tc, MOD_DISABLE, col2, row1, bw, bh, "Disable_Button", "Disable");
  draw_modshell_btn(ui, c, tc, MOD_REFRESH, col1, row2, bw, bh, "Refresh_Button", "Refresh");
  draw_modshell_btn(ui, c, tc, MOD_SAVE,    col2, row2, bw, bh, "Save_Button",    "Save");
  draw_modshell_btn(ui, c, tc, MOD_LAUNCH,  col1, row3, bw, bh, "Launch_Button",  "Launch");
  add_btn(ui, MOD_BACK, col2, row3, bw, bh, "Back");
  draw_btn_range(ui, c, 1, ui->nbtns - 1);
  return 1;
}

static void draw_main_footer_badges(struct swat3_canvas *c, struct swat3_tex_cache *tc)
{
  int rx, ry, rw, rh;
  main_footer_rect((int)c->w, (int)c->h, 0, &rx, &ry, &rw, &rh);
  const struct swat3_image *edu = (tc && tc->vfs)
      ? swat3_tex_cache_get(tc, "SWATDATA/Shellart/Metro/MissionMap/Education.bmp", 1) : NULL;
  if (edu && edu->w >= 3u && (edu->w % 3u) == 0u && edu->h) {
    unsigned fw = edu->w / 3u;
    int dh = rh + 4;
    int dw = (int)fw * dh / (int)edu->h;
    if (dw > rw) { dw = rw; dh = (int)edu->h * dw / (int)fw; }
    swat3_canvas_blit_region_scaled(c, edu, 0u, 0u, fw, edu->h,
                                    rx, ry + (rh - dh) / 2, dw, dh, 1);
  } else {
    swat3_canvas_fill_rect(c, rx, ry, rw, rh, 0x0b1626d8u);
    swat3_canvas_stroke_rect(c, rx, ry, rw, rh, 0x4b79a6ffu);
    draw_text_clipped(c, rx + 6, ry + (rh - 8) / 2, 1, 0x9ec5e8ffu, rw - 10, "[E] EDUCATION");
  }
  main_footer_rect((int)c->w, (int)c->h, 1, &rx, &ry, &rw, &rh);
  const struct swat3_image *crd = (tc && tc->vfs)
      ? swat3_tex_cache_get(tc, "SWATDATA/Shellart/Options/Op_credits_button.bmp", 1) : NULL;
  if (crd && crd->w >= 4u && (crd->w % 4u) == 0u && crd->h) {
    unsigned fw = crd->w / 4u;
    int dh = rh + 4;
    int dw = (int)fw * dh / (int)crd->h;
    if (dw > rw) { dw = rw; dh = (int)crd->h * dw / (int)fw; }
    swat3_canvas_blit_region_scaled(c, crd, 0u, 0u, fw, crd->h,
                                    rx + rw - dw, ry + (rh - dh) / 2, dw, dh, 1);
  } else {
    swat3_canvas_fill_rect(c, rx, ry, rw, rh, 0x0b1626d8u);
    swat3_canvas_stroke_rect(c, rx, ry, rw, rh, 0x4b79a6ffu);
    draw_text_clipped(c, rx + 6, ry + (rh - 8) / 2, 1, 0x9ec5e8ffu, rw - 10, "[C] CREDITS");
  }
}

static int render_asset_main(struct swat3_ui *ui, struct swat3_canvas *c,
                             struct swat3_tex_cache *tc)
{
  if(!tc||!tc->vfs)return 0;
  if (!draw_shell_bg(c, tc, "SWATDATA/Shellart/MainMenu/menumenu_background.bmp"))
    return 0;
  /* Main_Main's 800x600 anchors, using the installed main-menu art set. */
  const struct shell_button buttons[]={
    {0,278,182,"SWATDATA/Shellart/MainMenu/MM_mission_button.bmp"},
    {1,256,218,ui->career.next ? "SWATDATA/Shellart/MainMenu/MM_restcareer_button.bmp"
                               : "SWATDATA/Shellart/MainMenu/MM_newcareer_button.bmp"},
    {2,179,253,"SWATDATA/Shellart/MainMenu/MM_multi_button.bmp"},
    {3,73,71,"SWATDATA/Shellart/MainMenu/MM_eagle_button.bmp"},
    {4,179,289,"SWATDATA/Shellart/MainMenu/MM_overout_button.bmp"}};
  int ok = shell_buttons(ui,c,tc,buttons,5);
  if (ok)
    draw_main_footer_badges(c, tc);
  return ok;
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
                        const struct swat3_decal_material *material)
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
  if (material)
    swat3_canvas_draw_decal(c, cam, q, material->image, material->opacity, material->additive);
  else
    swat3_canvas_draw_poly3d(c, cam, q, 4, NULL, 1);
}

/* Keep an actor visible in authored missions before a character asset is bound. */
static void draw_placeholder_actor(struct swat3_canvas *c, const struct swat3_camera *cam,
                                   const struct swat3_npc *npc)
{
  const struct swat3_vec3 right = {sinf(cam->yaw_rad), 0, -cosf(cam->yaw_rad)};
  const struct swat3_vec3 up = {0, 1, 0};
  struct swat3_vec3 body = npc->pos;
  int lowered = npc->crouched || npc->state == SWAT3_NPC_SURRENDERING || npc->state == SWAT3_NPC_CUFFED;
  if (npc->state == SWAT3_NPC_INCAPACITATED) {
    body.y += 8.f;
    draw_quad3d(c, cam, body, right, up, 23.f, 7.f, 0x56616bffu, NULL);
    return;
  }
  body.y += lowered ? 19.f : 29.f;
  uint32_t coat = npc->role == SWAT3_ROLE_OFFICER ? 0x397d91ffu :
                  npc->role == SWAT3_ROLE_SUSPECT ? 0x94705affu : 0xc2a46bffu;
  float torso = lowered ? 16.f : 21.f;
  draw_quad3d(c, cam, body, right, up, 14.f, torso, coat, NULL);
  body.y += torso + 8.f;
  draw_quad3d(c, cam, body, right, up, 8.f, 8.f, 0xd6b6a0ffu, NULL);
}

static void push_dlight(struct swat3_camera *cam, struct swat3_vec3 pos,
                        float radius, float r, float g, float b, int cull)
{
  if (!cam || cam->ndlights >= SWAT3_MAX_DLIGHTS || radius <= 0.f)
    return;
  if (cull) {
    float dx = pos.x - cam->pos.x, dy = pos.y - cam->pos.y;
    float dz = pos.z - cam->pos.z, range = radius + 420.f;
    if (dx * dx + dy * dy + dz * dz > range * range)
      return;
  }
  cam->dlights[cam->ndlights++] = (struct swat3_dlight){
    .pos = pos, .radius = radius, .r = r, .g = g, .b = b
  };
}

static void collect_world_dlights(const struct swat3_sim *sim,
                                  int self_npc_idx,
                                  const struct swat3_player *local,
                                  const struct swat3_weapon *gun,
                                  struct swat3_camera *cam)
{
  if (!sim || !cam)
    return;
  for (size_t i = 0; i < SWAT3_MAX_VFX_BURSTS; i++) {
    const struct swat3_vfx_burst *vb = &sim->vfx[i];
    if (!vb->active || sim->tick < vb->start_tick ||
        sim->tick - vb->start_tick >= vb->duration_ticks)
      continue;
    if (vb->kind != SWAT3_VFX_FLASHBANG && vb->kind != SWAT3_VFX_SEMTEX &&
        vb->kind != SWAT3_VFX_CS_DETONATE)
      continue;
    float frac = 1.0f - (float)(sim->tick - vb->start_tick) / (float)vb->duration_ticks;
    struct swat3_vec3 lp = { vb->pos.x, vb->pos.y + 18.f, vb->pos.z };
    if (vb->kind == SWAT3_VFX_FLASHBANG)
      push_dlight(cam, lp, 260.f, 0.95f * frac, 0.90f * frac, 0.65f * frac, sim->loaded == 1);
    else if (vb->kind == SWAT3_VFX_SEMTEX)
      push_dlight(cam, lp, 240.f, 1.0f * frac, 0.68f * frac, 0.30f * frac, sim->loaded == 1);
    else if (sim->tick - vb->start_tick < 10u)
      push_dlight(cam, lp, 140.f, 0.45f * frac, 0.55f * frac, 0.40f * frac, sim->loaded == 1);
  }
  if (local && local->kit.muzzle_flash_ticks > 0 && gun && gun->flash_mul > 0.f) {
    struct swat3_vec3 mp = {
      cam->pos.x + cosf(cam->yaw_rad) * 28.f,
      cam->pos.y - 4.f,
      cam->pos.z + sinf(cam->yaw_rad) * 28.f
    };
    float scale = fminf(1.2f, 0.7f * gun->flash_mul);
    push_dlight(cam, mp, 160.f, scale, 0.78f * scale, 0.40f * scale, 0);
  }
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED || n->kit.muzzle_flash_ticks <= 0)
      continue;
    struct swat3_vec3 mp = {
      n->pos.x + cosf(n->yaw_rad) * 24.f,
      n->pos.y + (n->crouched ? 34.f : 48.f),
      n->pos.z + sinf(n->yaw_rad) * 24.f
    };
    push_dlight(cam, mp, 140.f, 0.85f, 0.65f, 0.32f, sim->loaded == 1);
  }
  for (size_t i = 0; i < sim->nchemlites && i < SWAT3_MAX_CHEMLITES; i++) {
    const struct swat3_chemlite *cl = &sim->chemlites[i];
    if (!cl->active)
      continue;
    push_dlight(cam, (struct swat3_vec3){ cl->pos.x, cl->pos.y + 8.f, cl->pos.z },
                110.f, 0.22f, 0.95f, 0.35f, sim->loaded == 1);
  }
  for (size_t i = 0; i < SWAT3_MAX_THROWN; i++) {
    const struct swat3_thrown_item *ti = &sim->thrown[i];
    if (ti->active && ti->kind == SWAT3_UTIL_CHEMLITE)
      push_dlight(cam, ti->pos, 110.f, 0.22f, 0.95f, 0.35f, sim->loaded == 1);
  }
  /* Teammate tactical weapon flashlights illuminate walls, floors & suspects */
  if (sim->loaded == 1 && cam->ndlights < SWAT3_MAX_DLIGHTS) {
    for (size_t i = 0; i < sim->nnpcs && cam->ndlights < SWAT3_MAX_DLIGHTS; i++) {
      if ((int)i == self_npc_idx)
        continue;
      const struct swat3_npc *n = &sim->npcs[i];
      if (!n->active || n->role != SWAT3_ROLE_OFFICER ||
          n->state == SWAT3_NPC_INCAPACITATED || !n->flashlight_on)
        continue;
      swat3_weapon_id wid = swat3_npc_active_weapon(sim, n);
      const struct swat3_weapon *ng = swat3_weapon_get(&sim->weapons, wid);
      if (!ng || !ng->flashlight)
        continue;
      float cdx = n->pos.x - cam->pos.x, cdz = n->pos.z - cam->pos.z;
      if (cdx * cdx + cdz * cdz > 900.0f * 900.0f)
        continue;
      float cp = cosf(n->pitch_rad), sp = sinf(n->pitch_rad);
      float fx = cosf(n->yaw_rad) * cp, fz = sinf(n->yaw_rad) * cp;
      struct swat3_vec3 muz = {
        n->pos.x + fx * 20.0f,
        n->pos.y + (n->crouched ? 34.0f : 48.0f),
        n->pos.z + fz * 20.0f
      };
      struct swat3_vec3 far_pt = {
        muz.x + fx * 130.0f,
        muz.y + sp * 130.0f - 10.0f,
        muz.z + fz * 130.0f
      };
      struct swat3_vec3 hit = swat3_items_clamp_los(sim, muz, far_pt);
      struct swat3_vec3 spot = {
        hit.x - fx * 8.0f, hit.y + 4.0f, hit.z - fz * 8.0f
      };
      push_dlight(cam, spot, 155.0f, 0.56f, 0.53f, 0.44f, 1);
    }
  }
  if (sim->loaded == 1 && sim->world_entities && cam->ndlights < SWAT3_MAX_DLIGHTS)
    swat3_world_entities_collect_dlights(sim->world_entities, cam->pos,
                                        cam->dlights, &cam->ndlights, SWAT3_MAX_DLIGHTS);
}

static void draw_actor_floor_shadow(struct swat3_canvas *c,
                                    const struct swat3_camera *cam,
                                    const struct swat3_actor_light *al,
                                    struct swat3_vec3 pos,
                                    float rx, float rz, float strength)
{
  if (!c || !cam || cam->disable_lightmaps || rx <= 0.0f || rz <= 0.0f ||
      strength <= 0.0f)
    return;
  if (al && (!al->active || fabsf(al->floor_y - pos.y) > 18.0f))
    return;

  /* Compile-time 16x16 radial-Gaussian shadow decal texture (thread-safe). */
#define SWAT3_SH_PX(r2) \
  ((r2) < 225u ? (0x05070b00u | (((225u - (r2)) * (225u - (r2)) * 255u + 25312u) / 50625u)) : 0x05070b00u)
#define SWAT3_SH_ROW(dy2) \
  SWAT3_SH_PX((dy2) + 210u), SWAT3_SH_PX((dy2) + 159u), SWAT3_SH_PX((dy2) + 116u), SWAT3_SH_PX((dy2) + 80u), \
  SWAT3_SH_PX((dy2) + 51u),  SWAT3_SH_PX((dy2) + 29u),  SWAT3_SH_PX((dy2) + 13u),  SWAT3_SH_PX((dy2) + 3u),  \
  SWAT3_SH_PX((dy2) + 3u),   SWAT3_SH_PX((dy2) + 13u),  SWAT3_SH_PX((dy2) + 29u),  SWAT3_SH_PX((dy2) + 51u), \
  SWAT3_SH_PX((dy2) + 80u),  SWAT3_SH_PX((dy2) + 116u), SWAT3_SH_PX((dy2) + 159u), SWAT3_SH_PX((dy2) + 210u)
  static uint32_t k_shadow_px[16 * 16] = {
    SWAT3_SH_ROW(210u), SWAT3_SH_ROW(159u), SWAT3_SH_ROW(116u), SWAT3_SH_ROW(80u),
    SWAT3_SH_ROW(51u),  SWAT3_SH_ROW(29u),  SWAT3_SH_ROW(13u),  SWAT3_SH_ROW(3u),
    SWAT3_SH_ROW(3u),   SWAT3_SH_ROW(13u),  SWAT3_SH_ROW(29u),  SWAT3_SH_ROW(51u),
    SWAT3_SH_ROW(80u),  SWAT3_SH_ROW(116u), SWAT3_SH_ROW(159u), SWAT3_SH_ROW(210u)
  };
#undef SWAT3_SH_ROW
#undef SWAT3_SH_PX
  static const struct swat3_image sh = { 16u, 16u, k_shadow_px };

  float fy = (al && al->active) ? al->floor_y : pos.y;
  float room_lum = 140.0f;
  float dir_x = -0.45f, dir_z = -0.55f;
  if (al && al->active) {
    room_lum = (al->amb_r + al->amb_g + al->dir_r + al->dir_g) * 0.5f;
    dir_x = -al->dir.x;
    dir_z = -al->dir.z;
  }
  float dl = hypotf(dir_x, dir_z);
  float ax_x = 1.0f, ax_z = 0.0f;
  if (dl > 1e-3f) {
    ax_x = dir_x / dl;
    ax_z = dir_z / dl;
  }
  float px_x = -ax_z, px_z = ax_x;

  struct swat3_camera sh_cam = *cam;
  sh_cam.ndlights = 0u;
  sh_cam.flashlight_on = 0;

  /* Stronger cast shadows under bright lights; subtle contact AO in dark rooms */
  float lum_k = 0.42f + 0.58f * fminf(1.0f, room_lum * (1.0f / 180.0f));
  unsigned op_cast = (unsigned)fminf(175.0f, 118.0f * strength * lum_k);
  unsigned op_ao   = (unsigned)fminf(165.0f, 108.0f * strength * (0.60f + 0.40f * lum_k));

  if (op_cast >= 8u) {
    float shift = (0.35f + 0.45f * dl) * rz;
    float cx = pos.x + ax_x * shift;
    float cz = pos.z + ax_z * shift;
    float y = fy + 0.36f;
    float sx = rx * 1.15f, sz = rz * 1.48f;
    struct swat3_vtx3d q[4] = {
      { { cx - px_x * sx - ax_x * sz, y, cz - px_z * sx - ax_z * sz }, 0.0f, 0.0f, 0xffffffffu },
      { { cx + px_x * sx - ax_x * sz, y, cz + px_z * sx - ax_z * sz }, 1.0f, 0.0f, 0xffffffffu },
      { { cx + px_x * sx + ax_x * sz, y, cz + px_z * sx + ax_z * sz }, 1.0f, 1.0f, 0xffffffffu },
      { { cx - px_x * sx + ax_x * sz, y, cz - px_z * sx + ax_z * sz }, 0.0f, 1.0f, 0xffffffffu }
    };
    swat3_canvas_draw_decal(c, &sh_cam, q, &sh, op_cast, 0);
  }
  if (op_ao >= 8u) {
    float y = fy + 0.42f;
    float sx = rx * 0.80f, sz = rz * 0.80f;
    struct swat3_vtx3d q[4] = {
      { { pos.x - sx, y, pos.z - sz }, 0.0f, 0.0f, 0xffffffffu },
      { { pos.x + sx, y, pos.z - sz }, 1.0f, 0.0f, 0xffffffffu },
      { { pos.x + sx, y, pos.z + sz }, 1.0f, 1.0f, 0xffffffffu },
      { { pos.x - sx, y, pos.z + sz }, 0.0f, 1.0f, 0xffffffffu }
    };
    swat3_canvas_draw_decal(c, &sh_cam, q, &sh, op_ao, 0);
  }
}

static void draw_effect_billboard(struct swat3_canvas *c, const struct swat3_camera *cam,
                                  struct swat3_tex_cache *tc, const char *map,
                                  uint64_t revision, const char *sprite_id, double age,
                                  struct swat3_vec3 pos, struct swat3_vec3 right,
                                  struct swat3_vec3 up, float hx, float hy,
                                  float alpha_scale, uint32_t fallback_rgba)
{
  struct swat3_decal_material mat;
  const float fade = fmaxf(0.f, fminf(1.f, alpha_scale));
  if (swat3_decal_sprite_frame(tc, map, revision, sprite_id, age, &mat)) {
    unsigned scaled = (unsigned)(mat.opacity * fade);
    if (scaled) {
      mat.opacity = scaled;
      draw_quad3d(c, cam, pos, right, up,
                  hx > 0.f ? hx : mat.width * 0.5f,
                  hy > 0.f ? hy : mat.height * 0.5f,
                  0xffffffffu, &mat);
    }
    return;
  }
  mat = (struct swat3_decal_material){.opacity = (unsigned)((fallback_rgba & 0xffu) * fade)};
  if (mat.opacity)
    draw_quad3d(c, cam, pos, right, up, hx, hy, fallback_rgba | 0xffu, &mat);
}

static int is_swat4_visual(const struct swat3_sim *sim, const struct swat3_tex_cache *tc);

static uint32_t world_fx_color(float r, float g, float b)
{
  return ((uint32_t)(255.f * fmaxf(0.f, fminf(1.f, r))) << 24) |
         ((uint32_t)(255.f * fmaxf(0.f, fminf(1.f, g))) << 16) |
         ((uint32_t)(255.f * fmaxf(0.f, fminf(1.f, b))) << 8) | 255u;
}

static float world_rain_sample(uint32_t *seed)
{
  *seed = *seed * UINT32_C(1664525) + UINT32_C(1013904223);
  return (float)(*seed >> 16) / 65536.f;
}

static void draw_world_entities_fx(const struct swat3_sim *sim,
                                   const struct swat3_camera *cam,
                                   struct swat3_canvas *c,
                                   struct swat3_tex_cache *tc, const char *map,
                                   struct swat3_vec3 right, struct swat3_vec3 up)
{
  const struct swat3_world_entities *we = sim->world_entities;
  for (size_t i = 0; i < we->nbursts; i++) {
    const struct swat3_world_fx_burst *burst = &we->bursts[i];
    if (!burst->ttl_ticks || !burst->max_ticks)
      continue;
    float fade = (float)burst->ttl_ticks / burst->max_ticks;
    int puff = burst->kind == SWAT3_WORLD_FX_PUFF;
    int spark = burst->kind == SWAT3_WORLD_FX_SPARK;
    float radius = burst->radius * (spark ? .12f : .45f) * (1.f - .8f * fade);
    struct swat3_decal_material mat = {
      .image = tc && burst->skin[0] ? swat3_tex_cache_get(tc, burst->skin, 0) : NULL,
      .opacity = (unsigned)((puff ? 105.f : 220.f) * fade), .additive = !puff
    };
    if (is_swat4_visual(sim, tc)) {
      const struct swat3_image *s4_img = spark
          ? swat3_tex_cache_get_swat4_ui(tc, "SwatFXtex", "spark1")
          : swat3_tex_cache_get_swat4_ui(tc, "SwatFXtex", "CloudWhite");
      if (s4_img)
        mat.image = s4_img;
    }
    draw_quad3d(c, cam, burst->pos, right, up, radius, radius * (spark ? 1.8f : 1.f),
                world_fx_color(burst->r, burst->g, burst->b), &mat);
  }

  unsigned rain_budget = 48;
  for (size_t i = 0; i < we->count; i++) {
    const struct swat3_world_entity *e = &we->entities[i];
    if (e->destroyed || (!e->active && e->kind != SWAT3_WORLD_LIT_ACTOR))
      continue;
    switch (e->kind) {
    case SWAT3_WORLD_EFFECT: {
      const char *resource = e->data.effect.resource;
      char name[sizeof e->data.effect.resource];
      size_t k = 0;
      for (; k + 1 < sizeof name && resource[k]; ++k)
        name[k] = (char)tolower((unsigned char)resource[k]);
      name[k] = '\0';

      struct swat3_decal_material mat = {0};
      if (tc && resource[0]) {
        mat.image = swat3_tex_cache_get(tc, resource, 0);
        if (!mat.image)
          mat.image = swat3_tex_cache_get_asset(tc, map, resource, 0);
      }

      uint32_t color = world_fx_color(e->color.x, e->color.y, e->color.z);
      unsigned period = 120;
      float spread = 4.f, rise = 12.f, size = 2.f, growth = 1.f;
      float aspect = 1.f, opacity = 72.f;
      const int fire = strstr(name, "fire") || strstr(name, "flame");
      if (fire) {
        color = 0xff9a42ffu;
        mat.additive = 1;
        period = 36;
        spread = 2.f;
        rise = 9.f;
        size = 3.f;
        growth = -1.f;
        aspect = 1.6f;
        opacity = 200.f;
      } else if (strstr(name, "smoke") || strstr(name, "steam") || strstr(name, "mist")) {
        color = 0xd3dce2ffu;
        period = 150;
        spread = 6.f;
        rise = 22.f;
        size = 3.f;
        growth = 5.f;
        opacity = 96.f;
      } else if (strstr(name, "spark") || strstr(name, "elec")) {
        color = 0xc5e4ffffu;
        mat.additive = 1;
        period = 18;
        spread = 10.f;
        rise = 4.f;
        size = 1.4f;
        growth = -0.8f;
        aspect = 1.8f;
        opacity = 240.f;
      } else if (strstr(name, "blood") || strstr(name, "water") || strstr(name, "drip")) {
        color = 0x9bb7d5ffu;
        period = 54;
        spread = 1.f;
        rise = -20.f;
        size = 0.6f;
        growth = 0.f;
        aspect = 2.5f;
        opacity = 160.f;
      }

      const float phase = (float)(sim->tick % period) / (float)period;
      for (unsigned j = 0; j < 3; j++) {
        float age = fmodf(phase + j / 3.f, 1.f);
        float angle = 6.2831853f * (phase + j / 3.f);
        float height = rise * (rise < 0.f ? age * age : age);
        struct swat3_vec3 pos = {
          e->pos.x + spread * age * cosf(angle), e->pos.y + height,
          e->pos.z + spread * age * sinf(angle)
        };
        float flicker = fire ? 0.75f + 0.25f * sinf(7.f * angle) : 1.f;
        float radius = size + growth * age;
        mat.opacity = (unsigned)(opacity * (1.f - age) * flicker);
        draw_quad3d(c, cam, pos, right, up, radius, radius * aspect, color, &mat);
      }
      break;
    }
    case SWAT3_WORLD_RAIN: {
      const float cell_size = 64.f;
      const float range = 420.f;
      const float height = e->bmax.y - e->bmin.y;
      if (!rain_budget || height <= 0.f || !isfinite(cam->pos.x) || !isfinite(cam->pos.z))
        break;
      struct swat3_camera_basis basis;
      swat3_camera_basis_init(c, cam, &basis);
      const struct swat3_vec3 fwd = basis.fwd;
      const int cell_x = (int)fmax(-1000000.0, fmin(1000000.0, floor((double)cam->pos.x / 64.0)));
      const int cell_z = (int)fmax(-1000000.0, fmin(1000000.0, floor((double)cam->pos.z / 64.0)));
      const struct swat3_decal_material mat = { .opacity = 105 };
      const float fall = (float)(sim->tick % 120u) / 30.f;
      for (int dz = -4; dz <= 4 && rain_budget; dz++) {
        const int iz = cell_z + dz;
        for (int dx = -4; dx <= 4 && rain_budget; dx++) {
          const int ix = cell_x + dx;
          for (unsigned drop = 0; drop < 2 && rain_budget; drop++) {
            uint32_t seed = ((uint32_t)ix * UINT32_C(73856093)) ^
                            ((uint32_t)iz * UINT32_C(19349663)) ^
                            (drop * UINT32_C(83492791));
            const float x = ((float)ix + world_rain_sample(&seed)) * cell_size;
            const float z = ((float)iz + world_rain_sample(&seed)) * cell_size;
            if (x < e->bmin.x || x > e->bmax.x || z < e->bmin.z || z > e->bmax.z)
              continue;
            const float phase = world_rain_sample(&seed);
            const float y = e->bmax.y - height * fmodf(phase + fall, 1.f);
            const float rx = x - cam->pos.x, ry = y - cam->pos.y, rz = z - cam->pos.z;
            if (rx * rx + ry * ry + rz * rz > (range - 6.f) * (range - 6.f) ||
                !(rx * fwd.x + ry * fwd.y + rz * fwd.z > 4.f))
              continue;
            const float half_height = fminf(5.f, fminf(y - e->bmin.y, e->bmax.y - y));
            const struct swat3_vec3 pos = { x, y, z };
            draw_quad3d(c, cam, pos, right, up, .35f, half_height, 0x9bb7d5ffu, &mat);
            rain_budget--;
          }
        }
      }
      break;
    }
    case SWAT3_WORLD_LIT_ACTOR:
      if (e->submodel < 0 &&
          !swat3_tex_cache_get_world_gsm(tc, e->data.light.model)) {
        const struct swat3_decal_material mat = { .opacity = 64 };
        const uint32_t color = e->active
                               ? world_fx_color(e->color.x, e->color.y, e->color.z)
                               : 0x484C52FFu;
        draw_quad3d(c, cam, e->pos, right, up, 3.f, 1.5f, color, &mat);
      }
      break;
    case SWAT3_WORLD_RAT: {
      struct swat3_vec3 along = { cosf(e->yaw_rad), 0.f, sinf(e->yaw_rad) };
      struct swat3_vec3 across = { -along.z, 0.f, along.x };
      struct swat3_vec3 pos = e->pos;
      pos.y += 1.5f;
      draw_quad3d(c, cam, pos, across, along, 1.5f, 3.5f, 0x292321ffu, NULL);
      draw_quad3d(c, cam, pos, along, up, 3.5f, 1.3f, 0x332a27ffu, NULL);
      break;
    }
    case SWAT3_WORLD_CAMERA:
    case SWAT3_WORLD_DISCO: {
      if (e->kind == SWAT3_WORLD_DISCO && !(fabsf(e->velocity) > 1.0f))
        break;
      const char *corona = e->kind == SWAT3_WORLD_CAMERA
                          ? e->data.camera.corona : e->data.rotor.corona;
      if (corona[0]) {
        const struct swat3_decal_material halo = { .opacity = 48, .additive = 1 };
        const struct swat3_decal_material core = { .opacity = 150, .additive = 1 };
        uint32_t color = world_fx_color(e->color.x, e->color.y, e->color.z);
        draw_quad3d(c, cam, e->pos, right, up, 4.f, 4.f, color, &halo);
        draw_quad3d(c, cam, e->pos, right, up, 1.5f, 1.5f, color, &core);
      }
      break;
    }
    default:
      break;
    }
  }
}

static struct swat3_vec3 interp_v3(struct swat3_vec3 a, struct swat3_vec3 b, float t);

static void draw_physics_fx_particles(const struct swat3_sim *sim,
                                     const struct swat3_camera *cam,
                                     struct swat3_canvas *c,
                                     struct swat3_tex_cache *tc, float t)
{
  if (!sim->physics_fx)
    return;

  const struct swat3_image *cloud_muzzle = tc
      ? swat3_tex_cache_get_swat4_ui(tc, "SwatFXtex", "CloudB") : NULL;
  const struct swat3_image *cloud_smoke = tc
      ? swat3_tex_cache_get_swat4_ui(tc, "SwatFXtex", "CloudWhite") : NULL;
  const struct swat3_image *s4_spark = tc ? swat3_tex_cache_get_swat4_ui(tc, "SwatFXtex", "spark1") : NULL;
  if (!s4_spark && tc) s4_spark = swat3_tex_cache_get_swat4_ui(tc, "SwatFXtex", "spark2");
  static uint32_t cloud_pixels[64 * 64];
  static struct swat3_image cloud = {64, 64, cloud_pixels};
  static int cloud_ready;
  if (!cloud_ready && (!cloud_muzzle || !cloud_smoke)) {
    /* Overlapping soft lobes with a feathered radial edge. */
    for (int y = 0; y < 64; ++y) {
      for (int x = 0; x < 64; ++x) {
        float nx = ((float)x - 31.5f) / 31.5f;
        float ny = ((float)y - 31.5f) / 31.5f;
        float radial = fmaxf(0.f, 1.f - nx * nx - ny * ny);
        float lobe1 = fmaxf(0.f, 1.f - 1.8f *
            ((nx + 0.28f) * (nx + 0.28f) + (ny + 0.10f) * (ny + 0.10f)));
        float lobe2 = fmaxf(0.f, 1.f - 2.4f *
            ((nx - 0.25f) * (nx - 0.25f) + (ny + 0.12f) * (ny + 0.12f)));
        float lobe3 = fmaxf(0.f, 1.f - 3.f *
            ((nx + 0.02f) * (nx + 0.02f) + (ny - 0.32f) * (ny - 0.32f)));
        float density = 0.5f * lobe1 * lobe1 + 0.3f * lobe2 * lobe2 +
                        0.2f * lobe3 * lobe3;
        float feather = radial * radial * (3.f - 2.f * radial);
        uint32_t a = (uint32_t)(255.f * fminf(1.f, 1.6f * density * feather));
        cloud_pixels[y * 64 + x] = 0xffffff00u | a;
      }
    }
    cloud_ready = 1;
  }

  struct swat3_camera_basis basis;
  swat3_camera_basis_init(c, cam, &basis);
  for (size_t i = 0; i < SWAT3_MAX_PARTICLES; ++i) {
    const struct swat3_particle *p = &sim->physics_fx->particles[i];
    if (!p->active || !p->ttl_ticks || !p->max_ticks)
      continue;

    const struct swat3_vec3 pos = t < 1.f ? interp_v3(p->render_prev_pos, p->pos, t) : p->pos;
    const float life = (float)p->ttl_ticks / p->max_ticks;
    const float cs = cosf(p->rot_rad), sn = sinf(p->rot_rad);
    const struct swat3_vec3 right = {
      basis.right.x * cs + basis.up.x * sn,
      basis.right.y * cs + basis.up.y * sn,
      basis.right.z * cs + basis.up.z * sn
    };
    const struct swat3_vec3 up = {
      basis.up.x * cs - basis.right.x * sn,
      basis.up.y * cs - basis.right.y * sn,
      basis.up.z * cs - basis.right.z * sn
    };
    struct swat3_decal_material mat = {0};
    float opacity = p->alpha * life;
    float hx = p->size, hy = p->size;
    const float dx = pos.x - cam->pos.x, dy = pos.y - cam->pos.y, dz = pos.z - cam->pos.z;
    float cam_dist = sqrtf(dx * dx + dy * dy + dz * dz);
    float near_fade = cam_dist < 16.0f ? fmaxf(0.0f, (cam_dist - 4.0f) / 12.0f) : 1.0f;
    switch (p->kind) {
    case SWAT3_PARTICLE_SPARK:
      mat.image = s4_spark ? s4_spark : &cloud;
      mat.additive = 1;
      hx *= 0.65f;
      hy *= 1.25f;
      opacity *= near_fade * 0.85f;
      break;
    case SWAT3_PARTICLE_GLASS:
      mat.image = cloud_smoke ? cloud_smoke : &cloud;
      hx *= 0.55f;
      hy *= 0.55f;
      opacity *= (0.35f + 0.45f * cs * cs) * near_fade;
      break;
    case SWAT3_PARTICLE_CS_GAS:
    case SWAT3_PARTICLE_SMOKE:
      mat.image = cloud_smoke ? cloud_smoke : &cloud;
      opacity *= fminf(1.f, 8.f * (1.f - life));
      if (cloud_smoke)
        opacity *= 1.35f;
      opacity *= near_fade;
      break;
    case SWAT3_PARTICLE_MUZZLE_SMOKE:
      mat.image = cloud_muzzle ? cloud_muzzle : &cloud;
      opacity = p->alpha * (life * life) * fminf(1.f, 6.f * (1.f - life));
      if (cloud_muzzle)
        opacity *= 1.35f;
      opacity *= near_fade;
      break;
    }
    mat.opacity = (unsigned)(255.f * fmaxf(0.f, fminf(1.f, opacity)));
    if (mat.opacity)
      draw_quad3d(c, cam, pos, right, up, hx, hy,
                  world_fx_color(p->r, p->g, p->b), &mat);
  }
}

static void draw_karma_props(const struct swat3_sim *sim, const struct swat3_camera *cam,
                             struct swat3_canvas *c, float t)
{
  if (!sim->physics_fx || !sim->physics_fx->props)
    return;

  for (size_t i = 0; i < sim->physics_fx->nprops; ++i) {
    const struct swat3_karma_prop *p = &sim->physics_fx->props[i];
    if (!p->active)
      continue;

    const struct swat3_vec3 pos = t < 1.f ? interp_v3(p->render_prev_pos, p->pos, t) : p->pos;
    struct swat3_vec3 rx, ry, rz;
    swat3_karma_prop_basis(p, &rx, &ry, &rz);
    const struct swat3_vec3 axes[3] = {rx, ry, rz};
    const float half[3] = {p->half_extents.x, p->half_extents.y, p->half_extents.z};
    struct swat3_vec3 rgb;
    switch (p->kind) {
    case SWAT3_KARMA_GLASS:
      rgb = (struct swat3_vec3){0.26f, 0.48f, 0.24f};
      break;
    case SWAT3_KARMA_ELECTRONICS:
      rgb = p->broken ? (struct swat3_vec3){0.20f, 0.21f, 0.23f}
                      : (struct swat3_vec3){0.52f, 0.54f, 0.56f};
      break;
    case SWAT3_KARMA_BOX:
    default:
      rgb = (struct swat3_vec3){0.62f, 0.48f, 0.32f};
      break;
    }

    for (size_t axis = 0; axis < 3; ++axis) {
      size_t right_axis = (axis + 1) % 3, up_axis = (axis + 2) % 3;
      for (int sign = -1; sign <= 1; sign += 2) {
        float offset = sign * half[axis];
        const struct swat3_vec3 center = {
          pos.x + axes[axis].x * offset,
          pos.y + axes[axis].y * offset,
          pos.z + axes[axis].z * offset
        };
        const struct swat3_vec3 right = {
          sign * axes[right_axis].x, sign * axes[right_axis].y, sign * axes[right_axis].z
        };
        float shade = axis == 1 ? (sign > 0 ? 1.0f : 0.65f) : 0.85f;
        draw_quad3d(c, cam, center, right, axes[up_axis], half[right_axis], half[up_axis],
                    world_fx_color(rgb.x * shade, rgb.y * shade, rgb.z * shade), NULL);
      }
    }
  }
}

static void draw_world_utility_fx(const struct swat3_sim *sim,
                                  const struct swat3_settings *settings,
                                  const struct swat3_camera *cam,
                                  struct swat3_canvas *c,
                                  struct swat3_tex_cache *tc,
                                  const struct swat3_submodel_xfm *sub_xfms,
                                  size_t nsub_xfms, float t)
{
  const char *map = sim->current_mission < sim->nmissions ? sim->missions[sim->current_mission].map_name : "";
  const int allow_blood = !settings || settings->blood;
  struct swat3_vec3 cam_r = { sinf(cam->yaw_rad), 0.f, -cosf(cam->yaw_rad) };
  struct swat3_vec3 cam_u = { 0.f, 1.f, 0.f };

  if (sim->world_entities && (sim->world_entities->count || sim->world_entities->nbursts))
    draw_world_entities_fx(sim, cam, c, tc, map, cam_r, cam_u);
  draw_karma_props(sim, cam, c, t);
  draw_physics_fx_particles(sim, cam, c, tc, t);

  for (size_t i = 0; i < SWAT3_MAX_DECALS; i++) {
    const struct swat3_decal *dc = &sim->decals[i];
    if (!dc->active) continue;
    if (!allow_blood &&
        (strstr(dc->sprite, "bleed") || strstr(dc->sprite, "blood") ||
         strstr(dc->sprite, "splatter") ||
         (dc->mat == SWAT3_MAT_DEFAULT && !strstr(dc->sprite, "vest") &&
          !strstr(dc->sprite, "smoke") && !strstr(dc->sprite, "blast"))))
      continue;
    struct swat3_vec3 base_pos = dc->pos;
    struct swat3_vec3 n = dc->normal;
    if (dc->door_idx >= 0) {
      if ((size_t)dc->door_idx >= sim->ndoors)
        continue;
      const struct swat3_door *dr = &sim->doors[dc->door_idx];
      if (swat3_door_is_deleted(dr))
        continue;
      const struct swat3_submodel_xfm *xfm =
          (sub_xfms && dr->submodel_idx >= 0 && (size_t)dr->submodel_idx < nsub_xfms)
          ? &sub_xfms[dr->submodel_idx] : NULL;
      if (dr->door_flags & SWAT3_DOOR_SLIDING) {
        struct swat3_vec3 ofs = xfm ? xfm->offset : swat3_door_offset(dr);
        base_pos.x += ofs.x; base_pos.y += ofs.y; base_pos.z += ofs.z;
      } else {
        float deg = xfm ? xfm->yaw_deg : dr->open_deg;
        if (fabsf(deg) > 0.05f) {
          float rad = deg * (3.14159265f / 180.0f);
          float co = cosf(rad), sn = sinf(rad);
          float dx = base_pos.x - dr->hinge.x, dz = base_pos.z - dr->hinge.z;
          base_pos.x = dr->hinge.x + dx * co - dz * sn;
          base_pos.z = dr->hinge.z + dx * sn + dz * co;
          float nx = n.x, nz = n.z;
          n.x = nx * co - nz * sn;
          n.z = nx * sn + nz * co;
        }
      }
    }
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
      base_pos.x + n.x * 0.6f, base_pos.y + n.y * 0.6f, base_pos.z + n.z * 0.6f
    };
    struct swat3_decal_material material;
    if (swat3_decal_material(tc, map, sim->scene_generation, dc->sprite, &material)) {
      if (material.opacity)
        draw_quad3d(c, cam, pos, t, b, material.width * .5f, material.height * .5f, 0xffffffffu,
                    &material);
      continue;
    }
    uint32_t col = 0x282624ffu;
    if (dc->mat == SWAT3_MAT_DEFAULT)
      col = strstr(dc->sprite, "vest") ? 0x383842ffu : 0xa81c1cffu;
    else if (strstr(dc->sprite, "c2") || strstr(dc->sprite, "blast"))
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
    const struct swat3_gsm *chem_gm = is_swat4_visual(sim, tc)
        ? swat3_tex_cache_get_swat4_gear_gsm(tc, "GlowstickThrown") : NULL;
    if (chem_gm) {
      struct swat3_vec3 gp = { cl->pos.x, cl->pos.y + 1.5f, cl->pos.z };
      swat3_canvas_draw_gsm_world(c, cam, chem_gm, gp, (float)i * 0.9f, 0.55f, 0x80ff80ffu, tc);
    } else {
      struct swat3_vec3 cp = { cl->pos.x, cl->pos.y + 1.5f, cl->pos.z };
      struct swat3_vec3 sx = { 1.f, 0.f, 0.f }, sz = { 0.f, 0.f, 1.f };
      draw_quad3d(c, cam, cp, sx, sz, 3.5f, 0.8f, 0x4cff72ffu, NULL);
    }
    draw_effect_billboard(c, cam, tc, map, sim->scene_generation,
                          "corona_small", 0.0,
                          (struct swat3_vec3){ cl->pos.x, cl->pos.y + 6.f, cl->pos.z },
                          cam_r, cam_u, 14.f, 14.f, 0.65f, 0x38d05860u);
  }

  for (size_t i = 0; i < SWAT3_MAX_THROWN; i++) {
    const struct swat3_thrown_item *ti = &sim->thrown[i];
    if (!ti->active) continue;
    const struct swat3_vec3 pos = t < 1.f ? interp_v3(sim->thrown_render[i].prev_pos, ti->pos, t)
                                         : ti->pos;
    if (ti->kind == SWAT3_UTIL_CHEMLITE) {
      draw_quad3d(c, cam, pos, cam_r, cam_u, 3.5f, 0.8f, 0x38ff70ffu, NULL);
      continue;
    }
    const struct swat3_gsm *tgm = is_swat4_visual(sim, tc)
        ? swat3_tex_cache_get_swat4_gear_gsm(
            tc, (ti->kind == SWAT3_UTIL_CSGAS) ? "CSgasGrenadeThrown" : "FlashbangThrown")
        : NULL;
    if (tgm) {
      swat3_canvas_draw_gsm_world(c, cam, tgm, pos, (float)i * 1.1f, 0.65f, 0xffffffffu, tc);
    } else {
      uint32_t col = (ti->kind == SWAT3_UTIL_CSGAS) ? 0x8fd8a0ffu : 0xd8dde4ffu;
      draw_quad3d(c, cam, pos, cam_r, cam_u, 2.0f, 2.0f, col, NULL);
    }
  }

  if (is_swat4_visual(sim, tc)) {
    const struct swat3_gsm *c2_gm = NULL;
    for (size_t di = 0; di < sim->ndoors; di++) {
      const struct swat3_door *dr = &sim->doors[di];
      if (!swat3_door_is_deleted(dr) && dr->c2_planted) {
        if (!c2_gm) c2_gm = swat3_tex_cache_get_swat4_gear_gsm(tc, "C2chargeDoor");
        if (c2_gm) {
          struct swat3_vec3 mid = swat3_door_midpoint(sim, dr);
          float dyaw = atan2f(dr->latch.z - dr->hinge.z, dr->latch.x - dr->hinge.x);
          swat3_canvas_draw_gsm_world(c, cam, c2_gm, mid, dyaw, 1.0f, 0xffffffffu, tc);
        }
      }
    }
  }

  for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; i++) {
    const struct swat3_gas_cloud *gc = &sim->gas_clouds[i];
    if (!gc->active) continue;
    static const float ox[5] = { 0.f, -0.35f, 0.35f, -0.18f, 0.22f };
    static const float oz[5] = { 0.f,  0.25f, -0.25f, -0.32f, 0.30f };
    const double age = gc->ticks_left <= 300u ? (double)(300u - gc->ticks_left) / SWAT3_TICK_RATE_HZ : 0.0;
    const float fade = gc->ticks_left < 45u ? (float)gc->ticks_left / 45.f : 1.0f;
    for (int k = 0; k < 5; k++) {
      struct swat3_vec3 mp = {
        gc->pos.x + gc->radius * ox[k],
        gc->pos.y + 24.f + 6.f * (float)(k & 1),
        gc->pos.z + gc->radius * oz[k]
      };
      draw_effect_billboard(c, cam, tc, map, sim->scene_generation,
                            (k & 1) ? "gas_smoke" : "cs_smoke", age,
                            mp, cam_r, cam_u, gc->radius * 0.26f, 26.f,
                            0.62f * fade, 0xb8d4c288u);
    }
  }

  for (size_t i = 0; i < SWAT3_MAX_VFX_BURSTS; i++) {
    const struct swat3_vfx_burst *vb = &sim->vfx[i];
    if (!vb->active || sim->tick < vb->start_tick ||
        sim->tick - vb->start_tick >= vb->duration_ticks)
      continue;
    if (!allow_blood && vb->kind == SWAT3_VFX_BLOOD_SPRAY)
      continue;
    const double age = (double)(sim->tick - vb->start_tick) / (double)SWAT3_TICK_RATE_HZ;
    const float frac = 1.0f - (float)(sim->tick - vb->start_tick) / (float)vb->duration_ticks;
    if (vb->kind == SWAT3_VFX_FLASHBANG || vb->kind == SWAT3_VFX_SEMTEX ||
        vb->kind == SWAT3_VFX_CS_DETONATE) {
      float rad = 22.f + (1.f - frac) * 34.f;
      struct swat3_vec3 mp = { vb->pos.x, vb->pos.y + 18.f + (1.f - frac) * 14.f, vb->pos.z };
      draw_effect_billboard(c, cam, tc, map, sim->scene_generation, vb->sprite, age,
                            mp, cam_r, cam_u, rad, rad, frac * 0.85f,
                            vb->kind == SWAT3_VFX_SEMTEX ? 0xd8a050a0u : 0xe4e8d890u);
      if (vb->kind != SWAT3_VFX_CS_DETONATE && frac > 0.4f) {
        draw_effect_billboard(c, cam, tc, map, sim->scene_generation, "fb_spark2", age,
                              mp, cam_r, cam_u, 16.f, 16.f, frac, 0xffe480c0u);
      }
    } else if (vb->kind == SWAT3_VFX_BULLET_SPARK || vb->kind == SWAT3_VFX_BLOOD_SPRAY) {
      struct swat3_vec3 mp = {
        vb->pos.x + vb->normal.x * 2.f,
        vb->pos.y + vb->normal.y * 2.f,
        vb->pos.z + vb->normal.z * 2.f
      };
      draw_effect_billboard(c, cam, tc, map, sim->scene_generation, vb->sprite, age,
                            mp, cam_r, cam_u, 4.f, 4.f, frac,
                            vb->kind == SWAT3_VFX_BLOOD_SPRAY ? 0xb01818d0u : 0xffcc60d0u);
    }
  }

  const struct swat3_image *s4_flash = is_swat4_visual(sim, tc)
      ? swat3_tex_cache_get_swat4_ui(tc, "SwatFXtex", "MuzzleFlashFront")
      : NULL;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED || n->kit.muzzle_flash_ticks <= 0)
      continue;
    struct swat3_vec3 mp = {
      n->pos.x + cosf(n->yaw_rad) * 24.f,
      n->pos.y + (n->crouched ? 34.f : 48.f),
      n->pos.z + sinf(n->yaw_rad) * 24.f
    };
    if (s4_flash) {
      struct swat3_decal_material fmat = {
        .image = s4_flash, .additive = 1, .opacity = 240
      };
      draw_quad3d(c, cam, mp, cam_r, cam_u, 9.f, 9.f, 0xffffffffu, &fmat);
    } else {
      draw_effect_billboard(c, cam, tc, map, sim->scene_generation, "gun_flashA", 0.0,
                            mp, cam_r, cam_u, 8.f, 8.f, 0.90f, 0xffd068d0u);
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
  uint64_t scene_generation;
};

static const char *resolve_npc_tex_cb(const char *base_tex,
                                      char *scratch, size_t scratch_sz,
                                      void *user)
{
  const struct npc_tex_ctx *ctx = user;
  if (!ctx)
    return base_tex;
  static struct {
    int valid, skin, camo, slot;
    char base[128], race[16], out[128];
  } cache[256];
  static uint64_t generation;
  static const struct swat3_roster_catalog *roster;
  static const struct swat3_vfs *vfs;
  if (generation != ctx->scene_generation || roster != ctx->roster || vfs != ctx->vfs) {
    memset(cache, 0, sizeof cache);
    generation = ctx->scene_generation;
    roster = ctx->roster;
    vfs = ctx->vfs;
  }
  const char *race = ctx->race ? ctx->race : "";
  if (!base_tex || !scratch || scratch_sz < 128 || strlen(base_tex) >= 128 || strlen(race) >= 16)
    return swat3_roster_resolve_tex(ctx->roster, ctx->vfs, ctx->skin_idx,
                                    ctx->camo_idx, ctx->race, ctx->elem_slot,
                                    base_tex, scratch, scratch_sz);
  uint32_t hash = 2166136261u;
  for (const unsigned char *p = (const unsigned char *)base_tex; *p; p++)
    hash = (hash ^ *p) * 16777619u;
  for (const unsigned char *p = (const unsigned char *)race; *p; p++)
    hash = (hash ^ *p) * 16777619u;
  hash = (hash ^ (uint32_t)ctx->skin_idx) * 16777619u;
  hash = (hash ^ (uint32_t)ctx->camo_idx) * 16777619u;
  hash = (hash ^ (uint32_t)ctx->elem_slot) * 16777619u;
  unsigned slot = hash & 255u;
  if (!cache[slot].valid || cache[slot].skin != ctx->skin_idx ||
      cache[slot].camo != ctx->camo_idx || cache[slot].slot != ctx->elem_slot ||
      strcmp(cache[slot].base, base_tex) || strcmp(cache[slot].race, race)) {
    const char *resolved = swat3_roster_resolve_tex(ctx->roster, ctx->vfs, ctx->skin_idx,
                                                    ctx->camo_idx, ctx->race, ctx->elem_slot,
                                                    base_tex, scratch, scratch_sz);
    if (strlen(resolved) >= sizeof cache[slot].out)
      return resolved;
    cache[slot].valid = 1;
    cache[slot].skin = ctx->skin_idx;
    cache[slot].camo = ctx->camo_idx;
    cache[slot].slot = ctx->elem_slot;
    strcpy(cache[slot].base, base_tex);
    strcpy(cache[slot].race, race);
    strcpy(cache[slot].out, resolved);
  }
  strcpy(scratch, cache[slot].out);
  return scratch;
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
  out->scene_generation = sim->scene_generation;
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

static const char *resolve_s4_npc_tex_cb(const char *base_tex, char *scratch,
                                         size_t scratch_sz, void *user);
static const char *s4_equip_tex_for_weapon(const char *wkey, const char **out_pkg);
static const uint32_t *s4_get_border_keyed_pixels(const struct swat3_image *im);

static const char *s4_npc_weapon_key(const struct swat3_sim *sim, const struct swat3_npc *n)
{
  const int show_wpn =
      n->state != SWAT3_NPC_SURRENDERING &&
      n->state != SWAT3_NPC_CUFFED &&
      n->state != SWAT3_NPC_INCAPACITATED &&
      (n->role == SWAT3_ROLE_OFFICER ||
       (n->armed && !((n->spawn_flags & 128u) && n->state == SWAT3_NPC_IDLE)));
  if (!show_wpn) return NULL;
  const swat3_weapon_id wid = swat3_npc_active_weapon(sim, n);
  const struct swat3_weapon *wdef = swat3_weapon_get(&sim->weapons, wid);
  return (wdef && wdef->key[0])
       ? wdef->key
       : (n->role == SWAT3_ROLE_OFFICER ? "mp5" : "ak47");
}

static void prewarm_add_img(const struct swat3_image *img, const struct swat3_image **imgs,
                            size_t *count, size_t cap)
{
  if (!img || *count >= cap) return;
  for (size_t i = 0; i < *count; i++)
    if (imgs[i] == img) return;
  imgs[(*count)++] = img;
}

static void prewarm_mesh_ex(const struct swat3_gsm *mesh, struct swat3_tex_cache *tc,
                            swat3_gsm_tex_resolve_fn resolve_fn, void *resolve_user,
                            const struct swat3_image **imgs, size_t *count, size_t cap)
{
  if (!mesh) return;
  for (uint32_t i = 0; i < mesh->ntex && i < 64; i++) {
    char scratch[128];
    const char *name = mesh->tex_names[i];
    if (!*name) continue;
    if (resolve_fn) name = resolve_fn(name, scratch, sizeof scratch, resolve_user);
    prewarm_add_img(swat3_tex_cache_get(tc, name, 0), imgs, count, cap);
  }
}

void swat3_ui_prewarm_mission(struct swat3_ui *ui, const struct swat3_sim *sim,
                               struct swat3_tex_cache *tc, struct swat3_gpu_world *gpu_world)
{
  static uint64_t last_gen;
  static const struct swat3_sim *last_sim;
  (void)ui;
  if (!sim || sim->loaded != 1 || (last_sim == sim && last_gen == sim->scene_generation)) return;
  last_sim = sim; last_gen = sim->scene_generation;
  if (tc && sim->current_mission < sim->nmissions &&
      sim->missions[sim->current_mission].map_name[0])
    swat3_tex_cache_use_map(tc, sim->missions[sim->current_mission].map_name);
  swat3_sim_prepare_opaque_ray_grid(sim);
  swat3_ai_prewarm(sim);
  swat3_raster_prewarm_mirrors(&sim->scn, sim->scene_generation);
  if (gpu_world) swat3_gpu_world_prewarm(gpu_world, sim->scene_generation, &sim->scn, tc);
  if (!tc) return;
  swat3_tex_cache_prewarm_actor_light(tc, &sim->scn, sim->scene_generation);
  const struct swat3_image *imgs[512];
  const size_t cap = sizeof imgs / sizeof imgs[0];
  size_t count = 0;
  const struct swat3_image *sky_faces[6];
  if (swat3_sky_get_faces(tc, &sim->scn, sim->scn.skybox_name, sky_faces)) {
    for (size_t s = 0; s < 6; s++)
      prewarm_add_img(sky_faces[s], imgs, &count, cap);
  }
  const swat3_weapon_id player_weapons[] = {
    sim->player.kit.primary_wpn, sim->player.kit.sidearm, sim->player.kit.active_wpn
  };
  int off_ord = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active) continue;
    const int slot = n->role == SWAT3_ROLE_OFFICER ? ++off_ord : -1;
    struct npc_tex_ctx ctx;
    init_npc_tex_ctx(sim, tc, n, slot, &ctx);
    prewarm_mesh_ex(swat3_sim_npc_mesh(sim, n), tc, resolve_npc_tex_cb, &ctx, imgs, &count, cap);
    prewarm_mesh_ex(swat3_sim_weapon_mesh(sim, swat3_npc_active_weapon(sim, n)),
                     tc, NULL, NULL, imgs, &count, cap);
  }
  for (size_t i = 0; i < sizeof player_weapons / sizeof player_weapons[0]; i++)
    prewarm_mesh_ex(swat3_sim_weapon_mesh(sim, player_weapons[i]), tc, NULL, NULL, imgs, &count, cap);
  if (sim->world_entities) {
    for (size_t i = 0; i < sim->world_entities->count; i++) {
      const struct swat3_world_entity *e = &sim->world_entities->entities[i];
      if (e->kind == SWAT3_WORLD_LIT_ACTOR && !e->destroyed && e->submodel < 0 && e->data.light.model[0])
        prewarm_mesh_ex(swat3_tex_cache_get_world_gsm(tc, e->data.light.model),
                         tc, NULL, NULL, imgs, &count, cap);
    }
  }
  if (is_swat4_visual(sim, tc)) {
    (void)swat3_tex_cache_get_swat4_char_anims(tc);
    (void)swat3_tex_cache_get_swat4_fp_hand_anims(tc);
    const struct swat4_ukx_mesh *fp_hand = swat3_tex_cache_get_swat4_fp_hand_ukx(tc);
    if (fp_hand)
      prewarm_mesh_ex(&fp_hand->gsm, tc, NULL, NULL, imgs, &count, cap);
    prewarm_mesh_ex(swat3_tex_cache_get_swat4_gear_gsm(tc, "SWATkevlarHelmetGoggles"),
                     tc, NULL, NULL, imgs, &count, cap);
    for (size_t i = 0; i < sizeof player_weapons / sizeof player_weapons[0]; i++) {
      const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, player_weapons[i]);
      if (gun && gun->key[0]) {
        const struct swat4_ukx_mesh *wu = swat3_tex_cache_get_swat4_weapon_ukx(tc, gun->key);
        if (wu)
          prewarm_mesh_ex(&wu->gsm, tc, NULL, NULL, imgs, &count, cap);
      }
    }

    int s4_off_ord = 0;
    for (size_t i = 0; i < sim->nnpcs; i++) {
      const struct swat3_npc *n = &sim->npcs[i];
      if (!n->active) continue;
      int slot = (n->role == SWAT3_ROLE_OFFICER) ? ++s4_off_ord : -1;
      const int s4_var = (slot >= 0) ? slot : ((int)n->officer_id + (n->skin_idx > 0 ? (int)n->skin_idx : 0));
      const struct swat4_ukx_mesh *ukx = swat3_tex_cache_get_swat4_char_ukx(tc, (int)n->role, s4_var);
      if (ukx)
        prewarm_mesh_ex(&ukx->gsm, tc, resolve_s4_npc_tex_cb, &slot, imgs, &count, cap);
      const char *wkey = s4_npc_weapon_key(sim, n);
      if (wkey)
        prewarm_mesh_ex(swat3_tex_cache_get_swat4_3p_weapon_gsm(tc, wkey),
                         tc, NULL, NULL, imgs, &count, cap);
    }

    static const char *const fx[] = {
      "CloudB", "CloudWhite", "spark1", "spark2", "MuzzleFlashFront", "MuzzleFlash"
    };
    for (size_t i = 0; i < sizeof fx / sizeof fx[0]; i++)
      prewarm_add_img(swat3_tex_cache_get_swat4_ui(tc, "SwatFXtex", fx[i]), imgs, &count, cap);

    prewarm_add_img(swat3_tex_cache_get_swat4_ui(tc, "HUD", "M4Reticle"), imgs, &count, cap);
    prewarm_add_img(swat3_tex_cache_get_swat4_ui(tc, "gui_Tex", "hud_stand0"), imgs, &count, cap);
    prewarm_add_img(swat3_tex_cache_get_swat4_ui(tc, "gui_Tex", "hud_stand3"), imgs, &count, cap);
    static const char *const alive[] = { "swat_R1", "swat_R2", "swat_B1", "swat_B2" };
    for (size_t i = 0; i < sizeof alive / sizeof alive[0]; i++) {
      const struct swat3_image *img = swat3_tex_cache_get_swat4_ui(tc, "gui_Tex", alive[i]);
      prewarm_add_img(img, imgs, &count, cap);
      (void)s4_get_border_keyed_pixels(img);
    }
    const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, sim->player.kit.active_wpn);
    const char *epkg = "gui_Tex";
    const char *eobj = s4_equip_tex_for_weapon(gun ? gun->key : NULL, &epkg);
    const struct swat3_image *eim = swat3_tex_cache_get_swat4_ui(tc, epkg, eobj);
    prewarm_add_img(eim, imgs, &count, cap);
    (void)s4_get_border_keyed_pixels(eim);
  }
  swat3_tex_cache_prewarm_translucent(&sim->scn, sim->scene_generation, tc, imgs, &count, cap);
  if (gpu_world) swat3_gpu_world_prewarm_textures(gpu_world, imgs, count);
}

static const char *npc_slot_status(const struct swat3_sim *sim, uint8_t oid)
{
  if (!sim || !oid)
    return "--";
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (n->active && n->role == SWAT3_ROLE_OFFICER && n->officer_id == oid) {
      if (n->health <= 0 || n->state == SWAT3_NPC_INCAPACITATED)
        return n->reported_toc ? "EVAC" : "DWN";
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

enum { SHARED_GEAR_VERTICES = 512 };

static int gear_upright(const struct swat3_gsm *mesh, struct swat3_gsm *display,
                         struct swat3_vec3 vertices[SHARED_GEAR_VERTICES])
{
  if (!mesh || mesh->npos > SHARED_GEAR_VERTICES)
    return -1;
  *display = *mesh;
  for (uint32_t i = 0; i < mesh->npos; i++) {
    const struct swat3_vec3 p = mesh->pos[i];
    vertices[i] = (struct swat3_vec3){p.x, p.z, p.y};
  }
  display->pos = vertices;
  display->bmin = (struct swat3_vec3){mesh->bmin.x, mesh->bmin.z, mesh->bmin.y};
  display->bmax = (struct swat3_vec3){mesh->bmax.x, mesh->bmax.z, mesh->bmax.y};
  return 0;
}

static void draw_gear_pick(struct swat3_canvas *c, struct swat3_tex_cache *tc,
                            const struct swat3_gsm *mesh, const char *label,
                            int x, int y, int w, int h)
{
  if (w < 24 || h < 32)
    return;
  struct swat3_gsm display;
  struct swat3_vec3 vertices[SHARED_GEAR_VERTICES];
  if (gear_upright(mesh, &display, vertices))
    return;
  struct swat3_canvas preview;
  if (swat3_canvas_init(&preview, (unsigned)w, (unsigned)h))
    return;
  float length = display.bmax.z - display.bmin.z;
  float height = display.bmax.y - display.bmin.y;
  float distance = fmaxf(length * ((float)h / w) * 1.65f, height * 2.0f);
  const struct swat3_camera cam = {.pos = {-distance - 1, height * .55f, 0},
                                    .fov_y_deg = 45};
  swat3_canvas_clear(&preview, 0x40535bffu);
  swat3_canvas_draw_gsm_world(&preview, &cam, &display, (struct swat3_vec3){0},
                              1.24f, 1, 0xffffffffu, tc);
  swat3_canvas_draw_text(&preview, 6, 6, 1, 0xa8c6d0ffu, label);
  const struct swat3_image frame = {preview.w, preview.h, preview.fb};
  swat3_canvas_blit_scaled(c, &frame, x, y, w, h, 0);
  swat3_canvas_stroke_rect(c, x, y, w, h, 0x43616dffu);
  swat3_canvas_free(&preview);
}

static void draw_armory_officer(struct swat3_canvas *c, struct swat3_tex_cache *tc,
                                 const struct swat3_gsm *mesh, int element,
                                 int x, int y, int w, int h)
{
  struct swat3_canvas portrait;
  if (swat3_canvas_init(&portrait, (unsigned)w, (unsigned)h))
    return;
  const float height = mesh->bmax.y - mesh->bmin.y;
  const struct swat3_camera cam = {.pos = {-height * .32f, height * .89f, 0},
                                    .fov_y_deg = 40};
  uint32_t edge = element < 2 ? 0xc48578ffu : 0x72a9c5ffu;
  swat3_canvas_clear(&portrait, 0x37474bffu);
  swat3_canvas_draw_gsm_world(&portrait, &cam, mesh, (struct swat3_vec3){0},
                              3.14159265f, 1, 0xffffffffu, tc);
  const struct swat3_image frame = {portrait.w, portrait.h, portrait.fb};
  swat3_canvas_blit_scaled(c, &frame, x, y, w, h, 0);
  swat3_canvas_stroke_rect(c, x, y, w, h, edge);
  swat3_canvas_free(&portrait);
}

static const char *key_hint(const struct swat3_settings *settings, enum swat3_key_binding binding)
{
  const char *name = SDL_GetScancodeName((SDL_Scancode)swat3_input_key(settings, binding));
  return name && *name ? name : "--";
}

static void set_camera_sky(struct swat3_canvas *canvas, const struct swat3_sim *sim,
                           struct swat3_vec3 eye)
{
  const int slot = swat3_sa_perception_cell_at(&sim->sa, eye);
  const struct swat3_sa_cell *cell = slot >= 0 ? &sim->sa.cells[slot] : NULL;
  canvas->skybox_name = (sim->scn.default_skybox_name && cell) ? cell->skybox_name : NULL;
  canvas->skybox_cell = cell && cell->cell_index >= 0 ? (unsigned)cell->cell_index + 1 : 0;
}

static int officer_npc_for_slot(const struct swat3_sim *sim, int slot)
{
  if (!sim || slot <= 0)
    return -1;
  int off_seen = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    if (sim->npcs[i].active && sim->npcs[i].role == SWAT3_ROLE_OFFICER) {
      off_seen++;
      if (off_seen == slot)
        return (int)i;
    }
  }
  return -1;
}

static int game_view_officer(const struct swat3_ui *ui, const struct swat3_sim *sim)
{
  /* Resolve camera pose for active view slot (observer or local_slot). */
  int slot = ui ? ui->local_slot : 0;
  if (ui && ui->mp_observing)
    slot = (int)ui->mp_observe_slot;
  return officer_npc_for_slot(sim, slot);
}

static float interp_f(float a, float b, float t) { return a + (b - a) * t; }

static struct swat3_vec3 interp_v3(struct swat3_vec3 a, struct swat3_vec3 b, float t)
{
  return (struct swat3_vec3){
    a.x + (b.x - a.x) * t,
    a.y + (b.y - a.y) * t,
    a.z + (b.z - a.z) * t
  };
}

static float interp_angle(float a, float b, float t)
{
  const float two_pi = 6.28318530717958647692f;
  const float pi = 3.14159265358979323846f;
  float d = fmodf(b - a, two_pi);
  if (d > pi) d -= two_pi;
  else if (d < -pi) d += two_pi;
  return a + d * t;
}

static int interp_within_reach(struct swat3_vec3 a, struct swat3_vec3 b)
{
  const float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
  return dx * dx + dy * dy + dz * dz <= 96.0f * 96.0f;
}

void swat3_ui_capture_interp_prev(struct swat3_ui *ui, const struct swat3_sim *sim)
{
  if (!ui || !sim || sim->loaded != 1)
    return;
  ui->interp.valid = 1u;
  ui->interp.mission = sim->current_mission;
  ui->interp.scene_generation = sim->scene_generation;
  ui->interp.capture_tick = sim->tick;
  ui->interp.player_pos = sim->player.pos;
  ui->interp.player_yaw = sim->player.yaw_rad;
  ui->interp.player_pitch = sim->player.pitch_rad;
  ui->interp.player_lean = sim->player.lean;
  ui->interp.player_walk_phase = sim->player.walk_phase;
  ui->interp.player_recoil = sim->player.kit.recoil;
  ui->interp.player_crouched = (uint8_t)(sim->player.crouched ? 1u : 0u);
  for (size_t i = 0; i < SWAT3_MAX_NPCS; i++) {
    if (i < sim->nnpcs && sim->npcs[i].active) {
      ui->interp.npcs[i].active = 1u;
      ui->interp.npcs[i].pos = sim->npcs[i].pos;
      ui->interp.npcs[i].yaw_rad = sim->npcs[i].yaw_rad;
      ui->interp.npcs[i].pitch_rad = sim->npcs[i].pitch_rad;
      ui->interp.npcs[i].lean = sim->npcs[i].lean;
      ui->interp.npcs[i].recoil = sim->npcs[i].kit.recoil;
      ui->interp.npcs[i].crouched = (uint8_t)(sim->npcs[i].crouched ? 1u : 0u);
    } else {
      ui->interp.npcs[i].active = 0u;
    }
  }
  const size_t nd = sim->ndoors <= SWAT3_MAX_DOORS ? sim->ndoors : SWAT3_MAX_DOORS;
  ui->interp.ndoors = (uint32_t)nd;
  for (size_t d = 0; d < nd; d++)
    ui->interp.door_open_deg[d] = sim->doors[d].open_deg;
}

static void resolve_camera_from_view(const struct swat3_sim *sim,
                                     struct swat3_vec3 base_pos, float eye_h,
                                     float yaw_rad, float pitch_rad, float lean,
                                     const struct swat3_kit *kit, int flashlight,
                                     struct swat3_camera *cam)
{
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, kit->active_wpn);
  if (!gun)
    gun = &sim->weapons.defs[sim->weapons.primary];
  *cam = (struct swat3_camera){0};
  const float rx = sinf(yaw_rad), rz = -cosf(yaw_rad);
  struct swat3_vec3 eye_origin = { base_pos.x, base_pos.y + eye_h, base_pos.z };
  struct swat3_vec3 desired = {
    base_pos.x + rx * lean * 12.0f,
    base_pos.y + eye_h,
    base_pos.z + rz * lean * 12.0f
  };
  cam->pos = (fabsf(lean) > 0.01f)
      ? swat3_sim_trace_camera(sim, eye_origin, desired, 6.0f)
      : eye_origin;
  cam->yaw_rad = yaw_rad;
  cam->pitch_rad = pitch_rad + kit->recoil * (3.14159265f / 180.f);
  cam->roll_rad = lean * 0.1396f;
  cam->flash_blind = sim->flash_blind;
  cam->flashlight_on = flashlight && gun->flashlight;
  cam->fov_y_deg = kit->zoomed
      ? atanf(tanf(65.f * (3.14159265f / 360.f)) / gun->zoom) * (360.f / 3.14159265f)
      : 65.f;
}

static void resolve_game_camera(const struct swat3_sim *sim, int self_npc_idx,
                                struct swat3_camera *cam)
{
  const struct swat3_npc *officer = self_npc_idx >= 0 ? &sim->npcs[self_npc_idx] : NULL;
  if (officer) {
    resolve_camera_from_view(sim, officer->pos, officer->crouched ? 38.0f : 58.0f,
                             officer->yaw_rad, officer->pitch_rad, officer->lean,
                             &officer->kit, officer->flashlight_on, cam);
  } else {
    resolve_camera_from_view(sim, sim->player.pos, sim->player.crouched ? 38.0f : 60.0f,
                             sim->player.yaw_rad, sim->player.pitch_rad, sim->player.lean,
                             &sim->player.kit, sim->player.flashlight_on, cam);
  }
}

void swat3_ui_game_camera(const struct swat3_ui *ui, const struct swat3_sim *sim,
                          struct swat3_camera *camera)
{
  resolve_game_camera(sim, game_view_officer(ui, sim), camera);
}

static int is_swat4_visual(const struct swat3_sim *sim, const struct swat3_tex_cache *tc)
{
  return sim && sim->swat4_cat != NULL && tc && tc->swat4_root[0] != '\0';
}

static int mission_has_atmospheric_fog(const struct swat3_sim *sim)
{
  if (sim->current_mission < sim->nmissions) {
    const char *file = sim->missions[sim->current_mission].scn_file;
    const size_t len = strlen(file);
    if (len >= 4 && ui_ieq(file + len - 4, ".s4m"))
      return 1;
  }
  if ((sim->scn.skybox_name && sim->scn.skybox_name[0]) ||
      (sim->scn.default_skybox_name && sim->scn.default_skybox_name[0]))
    return 1;
  if (sim->world_entities) {
    for (size_t i = 0; i < sim->world_entities->count; ++i) {
      const struct swat3_world_entity *e = &sim->world_entities->entities[i];
      if (e->kind == SWAT3_WORLD_RAIN && e->active && !e->destroyed)
        return 1;
    }
  }
  return 0;
}

static const struct swat3_image *s4_find_gui_tex(struct swat3_tex_cache *tc, const char *name)
{
  if (!tc || !name || !*name)
    return NULL;
  const struct swat3_image *im = swat3_tex_cache_get_swat4_ui(tc, "gui_Tex", name);
  if (!im)
    im = swat3_tex_cache_get_swat4_ui(tc, "gui_tex2", name);
  return im;
}

static const char *s4_equip_tex_for_weapon(const char *wkey, const char **out_pkg)
{
  static const struct { const char *key; const char *pkg; const char *tex; } k_eq[] = {
    { "M4A1MG", "gui_Tex", "equip_m4a1" },
    { "M4MG", "gui_Tex", "equip_m4a1" },
    { "coltm4a1", "gui_Tex", "equip_m4a1" },
    { "m4", "gui_Tex", "equip_m4a1" },
    { "m4a1", "gui_Tex", "equip_m4a1" },
    { "m4_s", "gui_Tex", "equip_m4a1" }, { "m4_c", "gui_Tex", "equip_m4a1" }, { "m4_sc", "gui_Tex", "equip_m4a1" },
    { "m4_a", "gui_Tex", "equip_m4a1" }, { "m4_as", "gui_Tex", "equip_m4a1" }, { "m4_ac", "gui_Tex", "equip_m4a1" }, { "m4_asc", "gui_Tex", "equip_m4a1" },
    { "m4_r", "gui_Tex", "equip_m4a1" }, { "m4_rs", "gui_Tex", "equip_m4a1" }, { "m4_rc", "gui_Tex", "equip_m4a1" }, { "m4_rsc", "gui_Tex", "equip_m4a1" },
    { "m4_apt", "gui_Tex", "equip_m4a1" }, { "m4_apts", "gui_Tex", "equip_m4a1" }, { "m4_aptc", "gui_Tex", "equip_m4a1" }, { "m4_aptsc", "gui_Tex", "equip_m4a1" },
    { "MP5SMG", "gui_Tex", "equip_mp5" },
    { "BadguyMP5SMG", "gui_Tex", "equip_mp5" },
    { "HK53SMG", "gui_Tex", "equip_mp5" },
    { "mp5a4", "gui_Tex", "equip_mp5" },
    { "mp5", "gui_Tex", "equip_mp5" },
    { "mp5a2_a", "gui_Tex", "equip_mp5" }, { "mp5a3", "gui_Tex", "equip_mp5" }, { "mp5a3_a", "gui_Tex", "equip_mp5" },
    { "SilencedMP5SMG", "gui_Tex", "equip_mp5silenced" },
    { "BadguySilencedMP5SMG", "gui_Tex", "equip_mp5silenced" },
    { "mp5sd", "gui_Tex", "equip_mp5silenced" },
    { "mp5s", "gui_Tex", "equip_mp5silenced" },
    { "mp5sda2_a", "gui_Tex", "equip_mp5silenced" }, { "mp5sda3", "gui_Tex", "equip_mp5silenced" }, { "mp5sda3_a", "gui_Tex", "equip_mp5silenced" },
    { "G36kMG", "gui_Tex", "equip_G36K" },
    { "BadGuyG36kMG", "gui_Tex", "equip_G36K" },
    { "g36_r3", "gui_Tex", "equip_G36K" },
    { "g36_r3c", "gui_Tex", "equip_G36K" },
    { "aug", "gui_Tex", "equip_G36K" },
    { "UMP45SMG", "gui_Tex", "equip_Ump" },
    { "BadguyUMP45SMG", "gui_Tex", "equip_Ump" },
    { "ump45", "gui_Tex", "equip_Ump" },
    { "ump45_a", "gui_Tex", "equip_Ump" },
    { "M1Super90SG", "gui_Tex", "equip_m1super90" },
    { "m1super90", "gui_Tex", "equip_m1super90" },
    { "M4Super90SG", "gui_Tex", "equip_m4super90" },
    { "BadguyM4Super90SG", "gui_Tex", "equip_m4super90" },
    { "benelli", "gui_Tex", "equip_m4super90" },
    { "NovaPumpSG", "gui_Tex", "equip_novapump" },
    { "Pump1SG", "gui_Tex", "equip_novapump" },
    { "Pump2RifleGripSG", "gui_Tex", "equip_novapump" },
    { "benellim4", "gui_Tex", "equip_novapump" },
    { "1187", "gui_Tex", "equip_novapump" },
    { "LessLethalSG", "gui_Tex", "equip_lesslethal" },
    { "BreachingSG", "gui_Tex", "equip_breachingshotgun" },
    { "CSBallLauncher", "gui_Tex", "equip_pepperballgun" },
    { "AK47MG", "gui_Tex", "equip_AK47" },
    { "AK74MG", "gui_Tex", "equip_AK47" },
    { "AK74suMG", "gui_Tex", "equip_AK47" },
    { "ak47", "gui_Tex", "equip_AK47" },
    { "UZISMG", "gui_Tex", "equip_Uzi" },
    { "IngramHG", "gui_Tex", "equip_Uzi" },
    { "uzi", "gui_Tex", "equip_Uzi" },
    { "ColtM1911HG", "gui_Tex", "equip_1911" },
    { "BadguyColtM1911HG", "gui_Tex", "equip_1911" },
    { "VIPColtM1911HG", "gui_Tex", "equip_1911" },
    { "m1911", "gui_Tex", "equip_1911" },
    { "1911", "gui_Tex", "equip_1911" },
    { "mk23_s", "gui_Tex", "equip_1911" },
    { "Glock9mmHG", "gui_Tex", "Equip_9mmPistol" },
    { "BerettaM9HG", "gui_Tex", "Equip_9mmPistol" },
    { "USP40HG", "gui_Tex", "Equip_9mmPistol" },
    { "ScorpionHG", "gui_Tex", "Equip_9mmPistol" },
    { "glock_hip", "gui_Tex", "Equip_9mmPistol" },
    { "Glock_shld", "gui_Tex", "Equip_9mmPistol" },
    { "Glock_ankle", "gui_Tex", "Equip_9mmPistol" },
    { "CZ75", "gui_Tex", "Equip_9mmPistol" },
    { "Makarov", "gui_Tex", "Equip_9mmPistol" },
    { "scorpion", "gui_Tex", "Equip_9mmPistol" },
    { "PythonRevolverHG", "gui_Tex", "equip_Python" },
    { "Taser", "gui_Tex", "equip_taser" },
    { "Stingray", "gui_Tex", "equip_taser" },
    { "ColtAccurizedRifle", "gui_tex2", "equip_AR15SD" },
    { "ar15", "gui_tex2", "equip_AR15SD" },
    { "win70", "gui_tex2", "equip_AR15SD" },
    { "m1a_w", "gui_tex2", "equip_AR15SD" },
    { "m1a_s", "gui_tex2", "equip_AR15SD" },
    { "m1a_f", "gui_tex2", "equip_AR15SD" },
    { "DesertEagleHG", "gui_tex2", "equip_DE" },
    { "FNP90SMG", "gui_tex2", "equip_p90" },
    { "HK69GrenadeLauncher", "gui_tex2", "equip_HK69" },
    { "SAWMG", "gui_tex2", "equip_SAW" },
    { "BadguySAWMG", "gui_tex2", "equip_SAW" },
    { "TEC9SMG", "gui_tex2", "equip_Tec9" }
  };
  if (wkey && *wkey) {
    for (size_t i = 0; i < sizeof k_eq / sizeof k_eq[0]; i++) {
      if (ui_ieq(wkey, k_eq[i].key)) {
        if (out_pkg) *out_pkg = k_eq[i].pkg;
        return k_eq[i].tex;
      }
    }
  }
  if (out_pkg) *out_pkg = "gui_Tex";
  return "equip_m4a1";
}

static void s4_map_suffix(const char *map_name, char *out, size_t cap)
{
  const char *s = map_name ? map_name : "";
  if (strlen(s) > 3 && (s[0] == 'S' || s[0] == 's') &&
      (s[1] == 'P' || s[1] == 'p') && s[2] == '-')
    s += 3;
  size_t i = 0;
  while (s[i] && i + 1 < cap) {
    char c = s[i];
    out[i++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
  }
  out[i] = '\0';
}

static const struct swat3_image *s4_find_thumb_tex(struct swat3_tex_cache *tc, const char *map_name)
{
  if (!tc || !map_name || !*map_name)
    return NULL;
  char key[96];
  snprintf(key, sizeof key, "Thumb_%s", map_name);
  const struct swat3_image *im = s4_find_gui_tex(tc, key);
  if (im)
    return im;
  char suf[64];
  s4_map_suffix(map_name, suf, sizeof suf);
  snprintf(key, sizeof key, "Thumb_SP-%s", suf);
  return s4_find_gui_tex(tc, key);
}

static const struct swat3_image *s4_find_floorplan_tex(struct swat3_tex_cache *tc, const char *map_name)
{
  if (!tc || !map_name || !*map_name)
    return NULL;
  char key[96];
  snprintf(key, sizeof key, "Floorplan_%s", map_name);
  const struct swat3_image *im = s4_find_gui_tex(tc, key);
  if (im)
    return im;
  char suf[64];
  s4_map_suffix(map_name, suf, sizeof suf);
  snprintf(key, sizeof key, "floorplan_%s", suf);
  return s4_find_gui_tex(tc, key);
}

static const char *resolve_s4_npc_tex_cb(const char *base_tex,
                                         char *scratch, size_t scratch_sz,
                                         void *user)
{
  const int *elem_slot = user;
  if (!base_tex || !elem_slot || *elem_slot < 1 || *elem_slot > 4)
    return base_tex;
  static const char *const k_body[5] = {
    "SWATofficerTex.SWATelementLead",
    "SWATofficerTex.SWATredOne",
    "SWATofficerTex.SWATredTwo",
    "SWATofficerTex.SWATblueOne",
    "SWATofficerTex.SWATblueTwo"
  };
  static const char *const k_patch[5] = {
    "SWATofficerTex.ElementLead",
    "SWATofficerTex.RedOne",
    "SWATofficerTex.RedTwo",
    "SWATofficerTex.BlueOne",
    "SWATofficerTex.BlueTwo"
  };
  if (strstr(base_tex, "SWATelementLead") || strstr(base_tex, "swat_elementlead")) {
    snprintf(scratch, scratch_sz, "%s", k_body[*elem_slot]);
    return scratch;
  }
  if (strstr(base_tex, "ElementLead")) {
    snprintf(scratch, scratch_sz, "%s", k_patch[*elem_slot]);
    return scratch;
  }
  return base_tex;
}

static int s4_map_hit_dir(uint8_t ai_flags)
{
  /* swat3_ballistics_apply_hit encodes hdir: 0=front, 1=back, 2=right(dr<0), 3=left. */
  unsigned raw = ((unsigned)ai_flags & SWAT3_AI_FLAG_HIT_DIR_MASK) >> SWAT3_AI_FLAG_HIT_DIR_SHIFT;
  return (raw == 0u) ? 0 : (raw == 1u) ? 2 : (raw == 2u) ? 1 : 3;
}

struct s4_npc_pose_job {
  const struct swat4_ukx_mesh *ukx;
  const struct swat4_ukx_anim_set *anims;
  const struct swat3_gsm *helm;
  const struct swat3_gsm *wpn3p;
  struct swat4_ukx_mocap_params mp;
  double time_sec;
  struct swat4_ukx_pose_blend *blend;
  enum swat4_ukx_pose_kind fallback_pose;
  float fallback_phase;
  float pitch_rad;
  struct swat3_vec3 pos;
  float yaw_rad;
  int elem_slot;
  int show_helm;
  int show_wpn;
  uint32_t tint;
  struct swat3_camera ncam;
  struct swat3_gsm posed_gsm, helm_gsm, wpn_gsm;
  int posed_ok, helm_ok, wpn_ok;
};

static int s4_prepare_npc_pose_job(struct swat3_tex_cache *tc, const struct swat3_sim *sim,
                                   const struct swat3_ui *ui, int npc_idx,
                                   const struct swat3_npc *n, int elem_slot, int moving,
                                   uint64_t tick, float sub_back,
                                   struct swat4_ukx_pose_blend *blend, uint32_t tint,
                                   const struct swat3_camera *ncam,
                                   struct s4_npc_pose_job *out)
{
  if (!ncam || !tc || !sim || !n)
    return -1;
  int var = (elem_slot >= 0) ? elem_slot : ((int)n->officer_id + (n->skin_idx > 0 ? (int)n->skin_idx : 0));
  const struct swat4_ukx_mesh *ukx = swat3_tex_cache_get_swat4_char_ukx(tc, (int)n->role, var);
  if (!ukx || ukx->npoints == 0 || ukx->npoints > 8192u ||
      ukx->nbones == 0 || ukx->nbones > 128u)
    return -1;

  const char *wkey = s4_npc_weapon_key(sim, n);
  int active_cuffing = 0;
  const double cont_tick = (double)tick - (double)sub_back;
  *out = (struct s4_npc_pose_job){
    .ukx = ukx,
    .anims = swat3_tex_cache_get_swat4_char_anims(tc),
    .time_sec = cont_tick / (double)SWAT3_TICK_RATE_HZ,
    .blend = blend,
    .pitch_rad = n->pitch_rad,
    .pos = n->pos,
    .yaw_rad = n->yaw_rad,
    .elem_slot = elem_slot,
    .tint = tint,
    .ncam = *ncam
  };
  if (out->anims) {
    const int valid_ai = (ui != NULL && npc_idx >= 0 && (size_t)npc_idx < SWAT3_MAX_NPCS);
    const double hz = (double)SWAT3_TICK_RATE_HZ;
    const double time_sec = out->time_sec;
    float stride_cyc = valid_ai
                     ? ((ui->anim[npc_idx].stride_dist - sub_back * ui->anim[npc_idx].last_step_d) / 54.0f)
                     : ((float)(cont_tick - (double)(tick - (tick % 36u))) / 36.0f + (float)(elem_slot > 0 ? elem_slot : 0) * 0.27f);
    float idle_s = (float)time_sec + (float)(valid_ai ? npc_idx : elem_slot) * 1.37f;
    float state_s = 2.0f + (float)time_sec;
    if (valid_ai && cont_tick > (double)ui->anim[npc_idx].started)
      state_s = (float)((cont_tick - (double)ui->anim[npc_idx].started) / hz);
    else if (npc_idx == -1 && ui != NULL && cont_tick >= (double)ui->lead_anim_started)
      state_s = (float)((cont_tick - (double)ui->lead_anim_started) / hz);

    int cuffing = (valid_ai && n->role == SWAT3_ROLE_OFFICER &&
                   ui->anim[npc_idx].cuff_consumed &&
                   tick >= ui->anim[npc_idx].cuff_started &&
                   (tick - ui->anim[npc_idx].cuff_started) < 60u);
    if (cuffing && cont_tick > (double)ui->anim[npc_idx].cuff_started)
      state_s = (float)((cont_tick - (double)ui->anim[npc_idx].cuff_started) / hz);
    active_cuffing = cuffing;

    int low_ready = 0;
    if (n->role == SWAT3_ROLE_OFFICER) {
      int tm = (elem_slot >= 3) ? 1 : 0;
      uint8_t ord = sim->cmd_state.team_order[tm];
      if (ord == SWAT3_ORDER_NONE)
        ord = sim->cmd_state.elem_order;
      const int combat_alert =
          sim->roe_mode == SWAT3_ROE_DYNAMIC ||
          n->state == SWAT3_NPC_ALERTED ||
          n->state == SWAT3_NPC_ENGAGING ||
          n->kit.muzzle_flash_ticks > 0 ||
          n->kit.reload_ticks > 0 ||
          n->fire_cooldown > 0 ||
          fabsf(n->pitch_rad) > 0.05f ||
          ord == SWAT3_ORDER_MOVE_CLEAR ||
          (ord >= SWAT3_ORDER_OPEN_CLEAR && ord <= SWAT3_ORDER_COVER_HOLD);
      if (!moving && !combat_alert)
        low_ready = 1;
    } else if (n->role == SWAT3_ROLE_SUSPECT) {
      if (n->state == SWAT3_NPC_IDLE || n->state == SWAT3_NPC_PATROL)
        low_ready = 1;
    }

    const unsigned anim_ev = ((unsigned)n->ai_flags & SWAT3_AI_FLAG_ANIM_EV_MASK) >> SWAT3_AI_FLAG_ANIM_EV_SHIFT;
    const int is_stun = (n->stun_sec > 0.05f);
    const int is_tased = (is_stun && anim_ev == 1u && n->inj.gas_ticks == 0u);
    const int is_gas = (n->inj.gas_ticks > 0u);
    int hit_flinch = 0;
    float hit_flinch_sec = 0.0f;
    if (valid_ai && ui->anim[npc_idx].hit_ev_tick > 0u &&
        tick >= ui->anim[npc_idx].hit_ev_tick &&
        (tick - ui->anim[npc_idx].hit_ev_tick) < 16u &&
        n->state != SWAT3_NPC_INCAPACITATED) {
      hit_flinch = 1;
      hit_flinch_sec = (float)(fmax(0.0, cont_tick - (double)ui->anim[npc_idx].hit_ev_tick) / hz);
    }

    const int ai_reloading = (valid_ai && sim->npc_reload_ticks[npc_idx] > 0u);
    const int is_reloading = (n->kit.reload_ticks > 0 || ai_reloading);
    float reload_sec = 0.0f;
    if (is_reloading) {
      if (valid_ai && ui->anim[npc_idx].reload_started > 0u &&
          cont_tick >= (double)ui->anim[npc_idx].reload_started)
        reload_sec = (float)((cont_tick - (double)ui->anim[npc_idx].reload_started) / hz);
      else if (n->kit.reload_ticks > 0)
        reload_sec = fmaxf(0.0f, (float)(45 - n->kit.reload_ticks) / 30.0f);
      else
        reload_sec = fmaxf(0.0f, (float)(48 - (int)sim->npc_reload_ticks[npc_idx]) / 30.0f);
    }

    int is_firing = (n->kit.muzzle_flash_ticks > 0);
    float fire_sec = 0.0f;
    if (valid_ai && ui->anim[npc_idx].fire_started > 0u &&
        tick >= ui->anim[npc_idx].fire_started &&
        (tick - ui->anim[npc_idx].fire_started) < 8u) {
      is_firing = 1;
      fire_sec = (float)(fmax(0.0, cont_tick - (double)ui->anim[npc_idx].fire_started) / hz);
    }

    int hit_dir = s4_map_hit_dir(n->ai_flags);
    int was_crouched = n->crouched ? 1 : 0;
    int was_complying = 0;
    if (n->state == SWAT3_NPC_INCAPACITATED) {
      if (valid_ai) {
        hit_dir = (int)ui->anim[npc_idx].death_hit_dir;
        was_crouched = (int)ui->anim[npc_idx].death_was_crouched;
        was_complying = (int)ui->anim[npc_idx].death_was_complying;
      } else if (npc_idx == -1 && ui != NULL) {
        hit_dir = (int)ui->lead_death_hit_dir;
        was_crouched = (int)ui->lead_death_was_crouched;
        was_complying = (int)ui->lead_death_was_complying;
      }
    }

    out->mp = (struct swat4_ukx_mocap_params){
      .role = (int)n->role,
      .state = (int)n->state,
      .roe_dynamic = (sim->roe_mode == SWAT3_ROE_DYNAMIC),
      .low_ready = low_ready,
      .crouched = n->crouched ? 1 : 0,
      .moving = moving ? 1 : 0,
      .running = (valid_ai && ui->anim[npc_idx].fast_moving) ? 1 : 0,
      .cuffing = cuffing,
      .limping = (n->inj.leg_injury > 25u) ? 1 : 0,
      .stunned = (is_stun && !is_tased && !is_gas) ? 1 : 0,
      .gassed = is_gas,
      .tased = is_tased,
      .hit_dir = hit_dir,
      .was_crouched = was_crouched,
      .was_complying = was_complying,
      .hit_flinch = hit_flinch,
      .hit_flinch_sec = hit_flinch_sec,
      .reloading = is_reloading,
      .reload_sec = reload_sec,
      .firing = is_firing,
      .fire_sec = fire_sec,
      .variant_seed = (uint32_t)((npc_idx >= 0 ? npc_idx : 99) * 2654435761u) ^ (uint32_t)n->officer_id,
      .move_dir = valid_ai ? (enum swat4_ukx_move_dir)ui->anim[npc_idx].s4_move_dir
                           : SWAT4_UKX_DIR_FWD,
      .stride_cycles = stride_cyc,
      .idle_sec = idle_s,
      .state_sec = state_s,
      .aim_pitch_rad = n->pitch_rad,
      .weapon_key = wkey
    };
  }

  const int stealth_officer = (n->role == SWAT3_ROLE_OFFICER &&
                               sim->roe_mode == SWAT3_ROE_STEALTH);
  enum swat4_ukx_pose_kind pk = SWAT4_UKX_POSE_READY;
  if (n->state == SWAT3_NPC_INCAPACITATED) pk = SWAT4_UKX_POSE_PRONE;
  else if (n->state == SWAT3_NPC_SURRENDERING) pk = SWAT4_UKX_POSE_SURRENDER;
  else if (n->state == SWAT3_NPC_CUFFED) pk = SWAT4_UKX_POSE_CUFFED;
  else if (n->crouched) pk = SWAT4_UKX_POSE_CROUCH;
  else if (stealth_officer) pk = moving ? SWAT4_UKX_POSE_STEALTH_WALK : SWAT4_UKX_POSE_STEALTH;
  else if (moving) pk = SWAT4_UKX_POSE_WALK;
  out->fallback_pose = pk;
  if (moving) {
    double ph_t = fmod(fmax(0.0, cont_tick + (double)(elem_slot > 0 ? elem_slot * 9 : 0)), 36.0);
    out->fallback_phase = (float)ph_t * 0.34906585f;
  }

  out->show_helm = n->role == SWAT3_ROLE_OFFICER;
  out->show_wpn = wkey && !active_cuffing;
  if (out->show_helm)
    out->helm = swat3_tex_cache_get_swat4_gear_gsm(tc, "SWATkevlarHelmetGoggles");
  if (out->show_wpn)
    out->wpn3p = swat3_tex_cache_get_swat4_3p_weapon_gsm(tc, wkey);
  return 0;
}

static struct {
  struct swat3_vec3 *posed_pts; /* cap * 8192 */
  struct swat3_vec3 *helm_pts;  /* cap * 4096 */
  struct swat3_vec3 *wpn_pts;   /* cap * 4096 */
  size_t cap;
  int atexit_registered;
} s4_pose_pool;

static void s4_pose_pool_cleanup(void)
{
  free(s4_pose_pool.posed_pts);
  free(s4_pose_pool.helm_pts);
  free(s4_pose_pool.wpn_pts);
  s4_pose_pool.posed_pts = NULL;
  s4_pose_pool.helm_pts = NULL;
  s4_pose_pool.wpn_pts = NULL;
  s4_pose_pool.cap = 0;
}

static int s4_pose_pool_reserve(size_t need)
{
  if (need <= s4_pose_pool.cap)
    return 0;
  if (need > SIZE_MAX / 8192u / sizeof(struct swat3_vec3))
    return -1;
  if (!s4_pose_pool.atexit_registered) {
    if (atexit(s4_pose_pool_cleanup) != 0)
      return -1;
    s4_pose_pool.atexit_registered = 1;
  }

  /* Allocate replacements as a group so a partial failure leaves the pool intact. */
  struct swat3_vec3 *posed_pts = realloc(NULL, need * 8192u * sizeof *posed_pts);
  struct swat3_vec3 *helm_pts = realloc(NULL, need * 4096u * sizeof *helm_pts);
  struct swat3_vec3 *wpn_pts = realloc(NULL, need * 4096u * sizeof *wpn_pts);
  if (!posed_pts || !helm_pts || !wpn_pts) {
    free(posed_pts);
    free(helm_pts);
    free(wpn_pts);
    return -1;
  }
  s4_pose_pool_cleanup();
  s4_pose_pool.posed_pts = posed_pts;
  s4_pose_pool.helm_pts = helm_pts;
  s4_pose_pool.wpn_pts = wpn_pts;
  s4_pose_pool.cap = need;
  return 0;
}

struct s4_npc_pose_ctx {
  struct s4_npc_pose_job *jobs;
  struct swat3_vec3 *posed_pts;
  struct swat3_vec3 *helm_pts;
  struct swat3_vec3 *wpn_pts;
  unsigned count;
};

static void s4_npc_pose_worker(unsigned begin, unsigned end, void *arg)
{
  const struct s4_npc_pose_ctx *ctx = arg;
  for (unsigned k = begin; k < end; k++) {
    struct s4_npc_pose_job *job = &ctx->jobs[k];
    struct swat3_vec3 *p_pts = ctx->posed_pts + (size_t)k * 8192u;
    struct swat3_vec3 *h_pts = ctx->helm_pts + (size_t)k * 4096u;
    struct swat3_vec3 *w_pts = ctx->wpn_pts + (size_t)k * 4096u;
    struct swat4_ukx_sockets sockets;
    job->posed_ok = job->helm_ok = job->wpn_ok = 0;

    int posed_ok = job->anims &&
        swat4_ukx_pose_mocap_gsm_blended(job->ukx, job->anims, &job->mp,
            job->time_sec, job->blend, p_pts, 8192u, &job->posed_gsm, &sockets) == 0;
    if (!posed_ok)
      posed_ok = swat4_ukx_pose_gsm_ex(job->ukx, job->fallback_pose,
          job->fallback_phase, job->pitch_rad, p_pts, 8192u, &job->posed_gsm, &sockets) == 0;
    if (!posed_ok)
      continue;
    job->posed_ok = 1;

    if (job->show_helm && job->helm && sockets.valid &&
        swat4_ukx_transform_head_gear(job->helm, &sockets, &job->posed_gsm,
            h_pts, 4096u, &job->helm_gsm) == 0)
      job->helm_ok = 1;
    if (job->show_wpn && job->wpn3p && sockets.valid &&
        swat4_ukx_transform_hand_weapon(job->wpn3p, &sockets, job->pitch_rad,
            &job->posed_gsm, w_pts, 4096u, &job->wpn_gsm) == 0)
      job->wpn_ok = 1;
  }
}

static void s4_npc_pose_ranges(unsigned begin, unsigned end, void *arg)
{
  const struct s4_npc_pose_ctx *ctx = arg;
  /* The raster pool can have more than four threads. Submit four ranges. */
  s4_npc_pose_worker((unsigned)((uint64_t)ctx->count * begin / 4u),
                     (unsigned)((uint64_t)ctx->count * end / 4u), arg);
}

static void s4_draw_npc_pose_job(struct swat3_canvas *c, struct swat3_tex_cache *tc,
                                 struct s4_npc_pose_job *job)
{
  if (!job->posed_ok)
    return;
  swat3_canvas_draw_gsm_world_skinned(c, &job->ncam, &job->posed_gsm, job->pos,
      job->yaw_rad, 1.0f, job->tint, tc, resolve_s4_npc_tex_cb, &job->elem_slot);
  if (job->helm_ok)
    swat3_canvas_draw_gsm_world(c, &job->ncam, &job->helm_gsm, job->pos,
        job->yaw_rad, 1.0f, job->tint, tc);
  if (job->wpn_ok)
    swat3_canvas_draw_gsm_world(c, &job->ncam, &job->wpn_gsm, job->pos,
        job->yaw_rad, 1.0f, job->tint, tc);
}

static int s4_pose_draw_npc_serial(struct swat3_canvas *c, struct swat3_tex_cache *tc,
                                   struct s4_npc_pose_job *job)
{
  struct swat3_vec3 posed_pts[8192], helm_pts[4096], wpn_pts[4096];
  struct s4_npc_pose_ctx pctx = {job, posed_pts, helm_pts, wpn_pts, 1u};
  s4_npc_pose_worker(0, 1, &pctx);
  s4_draw_npc_pose_job(c, tc, job);
  return job->posed_ok;
}

static int draw_s4_npc_ukx_ex(struct swat3_canvas *c, const struct swat3_camera *cam,
                              struct swat3_tex_cache *tc, const struct swat3_sim *sim,
                              const struct swat3_ui *ui, int npc_idx,
                              const struct swat3_npc *n, int elem_slot,
                              int moving, uint64_t tick, float sub_back,
                              struct swat4_ukx_pose_blend *blend, uint32_t tint)
{
  struct s4_npc_pose_job job;
  if (!c || s4_prepare_npc_pose_job(tc, sim, ui, npc_idx, n, elem_slot, moving,
                                   tick, sub_back, blend, tint, cam, &job) != 0)
    return 0;
  return s4_pose_draw_npc_serial(c, tc, &job);
}

static int draw_s4_npc_ukx(struct swat3_canvas *c, const struct swat3_camera *cam,
                           struct swat3_tex_cache *tc, const struct swat3_sim *sim,
                           const struct swat3_ui *ui, int npc_idx,
                           const struct swat3_npc *n, int elem_slot,
                           int moving, uint64_t tick, float sub_back, uint32_t tint)
{
  return draw_s4_npc_ukx_ex(c, cam, tc, sim, ui, npc_idx, n, elem_slot, moving,
                            tick, sub_back, NULL, tint);
}

static void s4_blit_keyed_reticle(struct swat3_canvas *c, const struct swat3_image *im,
                                  int dx, int dy, int dw, int dh)
{
  if (!c || !c->fb || !im || !im->px || !im->w || !im->h || dw <= 0 || dh <= 0)
    return;
  for (int py = 0; py < dh; py++) {
    int cy = dy + py;
    if (cy < 0 || cy >= (int)c->h) continue;
    unsigned sy = ((unsigned)py * im->h) / (unsigned)dh;
    const uint32_t *srow = im->px + (size_t)sy * im->w;
    uint32_t *drow = c->fb + (size_t)cy * c->w;
    for (int px = 0; px < dw; px++) {
      int cx = dx + px;
      if (cx < 0 || cx >= (int)c->w) continue;
      unsigned sx = ((unsigned)px * im->w) / (unsigned)dw;
      uint32_t sp = srow[sx];
      uint32_t r = (sp >> 24) & 0xffu, g = (sp >> 16) & 0xffu, b = (sp >> 8) & 0xffu, a = sp & 0xffu;
      uint32_t lum = (r > g ? (r > b ? r : b) : (g > b ? g : b));
      if (a < 24u || lum < 24u)
        continue;
      drow[cx] = sp | 0xffu;
    }
  }
}

static int s4_is_border_bg(uint32_t sp, int allow_grey)
{
  uint32_t a = sp & 0xffu;
  if (a <= 24u)
    return 1;
  uint32_t r = (sp >> 24) & 0xffu, g = (sp >> 16) & 0xffu, b = (sp >> 8) & 0xffu;
  uint32_t mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
  uint32_t mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
  uint32_t min_l = allow_grey ? 148u : 224u;
  uint32_t max_sat = allow_grey ? 20u : 28u;
  return (mn >= min_l && (mx - mn) <= max_sat);
}

static uint32_t s4_blend_rgba(uint32_t dst, uint32_t src, uint32_t a)
{
  uint32_t sr = (src >> 24) & 0xffu, sg = (src >> 16) & 0xffu, sb = (src >> 8) & 0xffu;
  uint32_t dr = (dst >> 24) & 0xffu, dg = (dst >> 16) & 0xffu, db = (dst >> 8) & 0xffu;
  uint32_t ia = 255u - a;
  uint32_t or_ = (sr * a + dr * ia) / 255u;
  uint32_t og  = (sg * a + dg * ia) / 255u;
  uint32_t ob  = (sb * a + db * ia) / 255u;
  return (or_ << 24) | (og << 16) | (ob << 8) | 0xffu;
}

static struct s4_border_key_entry {
  const struct swat3_image *im;
  const uint32_t *src_px;
  unsigned w, h;
  uint64_t sig;
  uint64_t last_use;
  uint32_t *keyed_px;
} s4_border_key_cache[16];

static void s4_border_key_cache_cleanup(void)
{
  for (size_t i = 0; i < sizeof s4_border_key_cache / sizeof s4_border_key_cache[0]; i++)
    free(s4_border_key_cache[i].keyed_px);
}

static const uint32_t *s4_get_border_keyed_pixels(const struct swat3_image *im)
{
  static int registered;
  static uint64_t use_clock;
  if (!im || !im->px || !im->w || !im->h || im->w > (512u * 512u) / im->h)
    return NULL;
  const unsigned w = im->w, h = im->h;
  const int allow_grey = (w > h && w >= 256u);
  const size_t n = (size_t)w * h;
  const uint32_t *src_px = im->px;
  const uint64_t prime = UINT64_C(1099511628211);
  uint64_t sig = (UINT64_C(14695981039346656037) ^ src_px[0]) * prime;
  sig = (sig ^ src_px[n / 2]) * prime;
  sig = (sig ^ src_px[n - 1]) * prime;
  struct s4_border_key_entry *lru = &s4_border_key_cache[0];
  for (size_t i = 0; i < sizeof s4_border_key_cache / sizeof s4_border_key_cache[0]; i++) {
    struct s4_border_key_entry *entry = &s4_border_key_cache[i];
    if (entry->im == im && entry->src_px == src_px && entry->w == w && entry->h == h &&
        entry->sig == sig) {
      entry->last_use = ++use_clock;
      return entry->keyed_px;
    }
    if (entry->last_use < lru->last_use)
      lru = entry;
  }
  if (!registered) {
    if (atexit(s4_border_key_cache_cleanup) != 0)
      return NULL;
    registered = 1;
  }
  uint8_t *bg = calloc(n, sizeof *bg);
  uint32_t *q = malloc(n * sizeof *q);
  uint32_t *keyed_px = malloc(n * sizeof *keyed_px);
  if (!bg || !q || !keyed_px) {
    free(bg);
    free(q);
    free(keyed_px);
    return NULL;
  }
  free(lru->keyed_px);
  size_t head = 0, tail = 0;
  for (unsigned m = 0; m <= 4u && m * 4u < w && m * 4u < h; m += 2u) {
    for (unsigned x = m; x < w - m; x++) {
      size_t top = (size_t)m * w + x;
      size_t bot = (size_t)(h - 1u - m) * w + x;
      if (!bg[top] && s4_is_border_bg(im->px[top], allow_grey)) { bg[top] = 1u; q[tail++] = (uint32_t)top; }
      if (!bg[bot] && s4_is_border_bg(im->px[bot], allow_grey)) { bg[bot] = 1u; q[tail++] = (uint32_t)bot; }
    }
    for (unsigned y = m + 1u; y + 1u + m < h; y++) {
      size_t lft = (size_t)y * w + m;
      size_t rgt = (size_t)y * w + (w - 1u - m);
      if (!bg[lft] && s4_is_border_bg(im->px[lft], allow_grey)) { bg[lft] = 1u; q[tail++] = (uint32_t)lft; }
      if (!bg[rgt] && s4_is_border_bg(im->px[rgt], allow_grey)) { bg[rgt] = 1u; q[tail++] = (uint32_t)rgt; }
    }
  }
  while (head < tail) {
    uint32_t cur = q[head++];
    unsigned cx = cur % w, cy = cur / w;
    if (cx > 0u && !bg[cur - 1u] && s4_is_border_bg(im->px[cur - 1u], allow_grey)) { bg[cur - 1u] = 1u; q[tail++] = cur - 1u; }
    if (cx + 1u < w && !bg[cur + 1u] && s4_is_border_bg(im->px[cur + 1u], allow_grey)) { bg[cur + 1u] = 1u; q[tail++] = cur + 1u; }
    if (cy > 0u && !bg[cur - w] && s4_is_border_bg(im->px[cur - w], allow_grey)) { bg[cur - w] = 1u; q[tail++] = cur - w; }
    if (cy + 1u < h && !bg[cur + w] && s4_is_border_bg(im->px[cur + w], allow_grey)) { bg[cur + w] = 1u; q[tail++] = cur + w; }
  }

  for (unsigned sy = 0; sy < h; sy++) {
    const size_t row = (size_t)sy * w;
    const uint8_t *brow = bg + row;
    for (unsigned sx = 0; sx < w; sx++) {
      const size_t i = row + sx;
      uint32_t sp = src_px[i];
      uint32_t a = sp & 0xffu;
      if (brow[sx] || a == 0u) {
        keyed_px[i] = 0;
        continue;
      }
      uint32_t r = (sp >> 24) & 0xffu, g = (sp >> 16) & 0xffu, b = (sp >> 8) & 0xffu;
      uint32_t mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
      uint32_t mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
      int touches_bg = ((sx > 0u && brow[sx - 1u]) || (sx + 1u < w && brow[sx + 1u]) ||
                        (sy > 0u && bg[(size_t)(sy - 1u) * w + sx]) ||
                        (sy + 1u < h && bg[(size_t)(sy + 1u) * w + sx]));
      if (touches_bg && mn >= (allow_grey ? 128u : 180u) && (mx - mn) <= 36u)
        a = (a * 80u) / 255u;
      keyed_px[i] = (sp & 0xffffff00u) | a;
    }
  }
  free(q);
  free(bg);
  *lru = (struct s4_border_key_entry){
    .im = im, .src_px = src_px, .w = w, .h = h, .sig = sig,
    .last_use = ++use_clock, .keyed_px = keyed_px
  };
  return keyed_px;
}

static void s4_blit_border_keyed(struct swat3_canvas *c, const struct swat3_image *im,
                                 int dx, int dy, int dw, int dh)
{
  if (!c || !c->fb || !im || !im->px || !im->w || !im->h || dw <= 0 || dh <= 0)
    return;
  const uint32_t *keyed_px = s4_get_border_keyed_pixels(im);
  if (!keyed_px) {
    swat3_canvas_blit_scaled(c, im, dx, dy, dw, dh, 1);
    return;
  }
  const unsigned w = im->w, h = im->h;
  for (int py = 0; py < dh; py++) {
    int cy = dy + py;
    if (cy < 0 || cy >= (int)c->h) continue;
    size_t sy = (size_t)py * h / (unsigned)dh;
    const uint32_t *srow = keyed_px + sy * w;
    uint32_t *drow = c->fb + (size_t)cy * c->w;
    for (int px = 0; px < dw; px++) {
      int cx = dx + px;
      if (cx < 0 || cx >= (int)c->w) continue;
      size_t sx = (size_t)px * w / (unsigned)dw;
      uint32_t sp = srow[sx];
      uint32_t a = sp & 0xffu;
      if (a >= 254u)
        drow[cx] = sp | 0xffu;
      else if (a > 0u)
        drow[cx] = s4_blend_rgba(drow[cx], sp, a);
    }
  }
}

static int render_swat4_hud(const struct swat3_sim *sim, const struct swat3_player *local,
                            struct swat3_canvas *c, struct swat3_tex_cache *tc,
                            int sc, int pad, int by, int progress_end_x)
{
  int cx = (int)c->w / 2, cy = (int)c->h / 2;
  const char *ret_name = "M4Reticle";
  if (local->kit.channel_kind == SWAT3_CHAN_TOOLKIT_DOOR ||
      local->kit.channel_kind == SWAT3_CHAN_TOOLKIT_DEVICE ||
      local->kit.channel_kind == SWAT3_CHAN_SEMTEX)
    ret_name = "ToolReticle";
  else if (local->kit.active_util == SWAT3_UTIL_FLASHBANG || local->kit.active_util == SWAT3_UTIL_CSGAS)
    ret_name = "FlashbangReticle";
  const struct swat3_image *ret = swat3_tex_cache_get_swat4_ui(tc, "HUD", ret_name);
  if (!ret)
    ret = swat3_tex_cache_get_swat4_ui(tc, "HUD", "M4Reticle");
  if (ret && ret->w && ret->h) {
    int rw = 36 * sc, rh = 36 * sc;
    s4_blit_keyed_reticle(c, ret, cx - rw / 2, cy - rh / 2, rw, rh);
  } else {
    swat3_canvas_fill_rect(c, cx - 9 * sc, cy, 5 * sc, sc, 0xf2c94ce0u);
    swat3_canvas_fill_rect(c, cx + 5 * sc, cy, 5 * sc, sc, 0xf2c94ce0u);
    swat3_canvas_fill_rect(c, cx, cy - 9 * sc, sc, 5 * sc, 0xf2c94ce0u);
    swat3_canvas_fill_rect(c, cx, cy + 5 * sc, sc, 5 * sc, 0xf2c94ce0u);
    swat3_canvas_fill_rect(c, cx, cy, sc, sc, 0xffffffffu);
  }

  /* Bottom-left stance silhouette right beside progress panel if viewport allows */
  const struct swat3_image *stance = swat3_tex_cache_get_swat4_ui(
      tc, "gui_Tex", local->crouched ? "hud_stand3" : "hud_stand0");
  int st_x = progress_end_x + 6 * sc;
  if (stance && stance->w && stance->h && st_x + 42 * sc < (int)c->w - 290 * sc) {
    int st_w = 36 * sc, st_h = 40 * sc, st_y = by - 8 * sc;
    swat3_canvas_fill_rect(c, st_x, st_y, st_w, st_h, 0x081322c8u);
    swat3_canvas_stroke_rect(c, st_x, st_y, st_w, st_h, 0x3b6e9effu);
    swat3_canvas_blit_scaled(c, stance, st_x + 2 * sc, st_y + 2 * sc,
                             st_w - 4 * sc, st_h - 4 * sc, 1);
  }

  /* Bottom-right SWAT 4 equipment preview thumbnail above ammo panel */
  swat3_weapon_id w = local->kit.active_wpn;
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, w);
  const char *epkg = "gui_Tex";
  const char *eobj = s4_equip_tex_for_weapon(gun ? gun->key : NULL, &epkg);
  const struct swat3_image *eim = swat3_tex_cache_get_swat4_ui(tc, epkg, eobj);
  if (eim && eim->w && eim->h && (int)c->h >= 240) {
    int iw = 96 * sc, ih = 38 * sc;
    int ix = (int)c->w - iw - pad;
    int iy = by - (local->kit.active_util < SWAT3_EXT_UTIL_TOTAL ? 18 : 4) * sc - ih;
    if (iy > pad + 70 * sc) {
      swat3_canvas_fill_rect(c, ix, iy, iw, ih, 0x081322c8u);
      swat3_canvas_stroke_rect(c, ix, iy, iw, ih, 0xf2c94c88u);
      s4_blit_border_keyed(c, eim, ix + 2 * sc, iy + 2 * sc,
                           iw - 4 * sc, ih - 4 * sc);
    }
  }
  return 0;
}

static void s4_draw_top_element_bar(const struct swat3_sim *sim, struct swat3_canvas *c,
                                    struct swat3_tex_cache *tc, int sc, int start_x,
                                    int pad, int right_limit_x)
{
  static const char *const k_alive[4] = { "swat_R1", "swat_R2", "swat_B1", "swat_B2" };
  static const char *const k_down[4]  = { "swat_r1_off", "swat_r2_off", "swat_b1_off", "swat_b2_off" };
  int sz = 24 * sc, gap = 3 * sc;
  if (start_x + 4 * sz + 3 * gap > right_limit_x)
    return;
  int down[4] = {0};
  int oi = 0;
  for (size_t i = 0; i < sim->nnpcs && oi < 4; i++) {
    if (!sim->npcs[i].active || sim->npcs[i].role != SWAT3_ROLE_OFFICER)
      continue;
    down[oi++] = (sim->npcs[i].health <= 0 || sim->npcs[i].state == SWAT3_NPC_INCAPACITATED);
  }
  for (int i = 0; i < 4; i++) {
    int bx = start_x + i * (sz + gap);
    const struct swat3_image *im = swat3_tex_cache_get_swat4_ui(
        tc, "gui_Tex", down[i] ? k_down[i] : k_alive[i]);
    swat3_canvas_fill_rect(c, bx, pad, sz, sz, 0x081322d0u);
    if (im && im->w && im->h)
      s4_blit_border_keyed(c, im, bx + sc, pad + sc, sz - 2 * sc, sz - 2 * sc);
    swat3_canvas_stroke_rect(c, bx, pad, sz, sz, (i < 2) ? 0xe06050ffu : 0x56ccf2ffu);
  }
}

static struct {
  int active;
  unsigned frames, direct_frames;
  uint64_t mirror, submit, actors, occl, hud, hud_start, tris, skin, draw_gsm;
} draw_profile;

static int actor_occluded_by_wall_impl(const struct swat3_sim *sim,
                                  const struct swat3_camera_basis *cb,
                                  struct swat3_vec3 center, float rx, float ry)
{
  if (!sim || sim->loaded != 1) return 0;
  const struct swat3_vec3 points[3] = {
    center,
    {center.x + cb->right.x * rx, center.y + ry, center.z + cb->right.z * rx},
    {center.x - cb->right.x * rx, center.y - ry * 0.5f, center.z - cb->right.z * rx}
  };
  for (int i = 0; i < 3; i++)
    if (!swat3_sim_ray_blocked_opaque(sim, cb->pos, points[i])) return 0;
  return 1;
}


static int actor_farther_than_120(struct swat3_vec3 a, struct swat3_vec3 b)
{
  const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
  return x*x + y*y + z*z > 120.f * 120.f;
}

struct lit_occl_item { size_t index; struct swat3_vec3 center; float radius; };
struct lit_occl_ctx {
  const struct swat3_sim *sim;
  const struct swat3_camera_basis *basis;
  const struct lit_occl_item *items;
  uint8_t *occluded;
};
static void lit_occl_worker(unsigned begin, unsigned end, void *arg)
{
  struct lit_occl_ctx *ctx = arg;
  for (unsigned j = begin; j < end; ++j) {
    const struct lit_occl_item *item = &ctx->items[j];
    ctx->occluded[item->index] = (uint8_t)actor_occluded_by_wall_impl(
        ctx->sim, ctx->basis, item->center, item->radius * .7f, item->radius * .7f);
  }
}

static void draw_lit_actor_meshes_basis(struct swat3_canvas *c,
                                        const struct swat3_camera_basis *cb,
                                        const struct swat3_sim *sim,
                                        struct swat3_tex_cache *tc,
                                        const float *vis_tiles,
                                        unsigned actor_cols, unsigned actor_rows)
{
  static struct lit_cache_entry {
    const struct swat3_gsm *gsm;
    float radius;
    const struct swat3_image *mat_tex[64];
    uint8_t resolved;
  } cache[SWAT3_WORLD_MAX_ENTITIES];
  static const struct swat3_world_entities *last_we;
  static const struct swat3_tex_cache *last_tc;
  static uint64_t last_generation;
  static size_t last_count;
  const struct swat3_world_entities *we = sim->world_entities;
  if (!we) return;
  if (last_we != we || last_tc != tc || last_generation != sim->scene_generation ||
      last_count != we->count) {
    memset(cache, 0, sizeof cache);
    last_we = we; last_tc = tc; last_generation = sim->scene_generation; last_count = we->count;
  }
  static size_t visible[SWAT3_WORLD_MAX_ENTITIES];
  static struct lit_occl_item items[SWAT3_WORLD_MAX_ENTITIES];
  uint8_t occluded[SWAT3_WORLD_MAX_ENTITIES] = {0};
  unsigned nvisible = 0, nitems = 0;
  for (size_t i = 0; i < we->count && i < SWAT3_WORLD_MAX_ENTITIES; ++i) {
    const struct swat3_world_entity *e = &we->entities[i];
    if (e->kind != SWAT3_WORLD_LIT_ACTOR || e->destroyed || e->submodel >= 0 ||
        !e->data.light.model[0]) continue;
    struct lit_cache_entry *entry = &cache[i];
    if (!entry->resolved) {
      entry->gsm = swat3_tex_cache_get_world_gsm(tc, e->data.light.model);
      entry->resolved = 1;
      if (entry->gsm) {
        float max_r2 = 64.f * 64.f;
        if (entry->gsm->pos) for (uint32_t v = 0; v < entry->gsm->npos; ++v) {
          const struct swat3_vec3 p = entry->gsm->pos[v];
          max_r2 = fmaxf(max_r2, p.x*p.x + p.y*p.y + p.z*p.z);
        }
        entry->radius = sqrtf(max_r2);
        for (uint32_t m = 0; m < entry->gsm->ntex && m < 64; ++m)
          if (entry->gsm->tex_names[m][0])
            entry->mat_tex[m] = swat3_tex_cache_get(tc, entry->gsm->tex_names[m], 0);
      }
    }
    if (!entry->gsm) continue;
    const float r = entry->radius;
    if (!swat3_canvas_aabb_visible(c, cb,
          (struct swat3_vec3){e->pos.x-r, e->pos.y-r, e->pos.z-r},
          (struct swat3_vec3){e->pos.x+r, e->pos.y+r, e->pos.z+r},
          vis_tiles, actor_cols, actor_rows)) continue;
    visible[nvisible++] = i;
    if (!vis_tiles && actor_farther_than_120(e->pos, cb->pos))
      items[nitems++] = (struct lit_occl_item){i, e->pos, r};
  }
  if (nitems) {
    swat3_sim_prepare_opaque_ray_grid(sim);
    struct lit_occl_ctx occl = {sim, cb, items, occluded};
    uint64_t start = draw_profile.active ? SDL_GetPerformanceCounter() : 0;
    swat3_raster_parallel_for(nitems, lit_occl_worker, &occl);
    if (draw_profile.active) draw_profile.occl += SDL_GetPerformanceCounter() - start;
  }
  if (c->gpu_queue_only && c->gpu_world && c->gpu_dynamic_active) {
    static struct swat3_gpu_gsm_item batch[SWAT3_WORLD_MAX_ENTITIES];
    size_t nbatch = 0;
    for (unsigned j = 0; j < nvisible; ++j) {
      size_t i = visible[j];
      if (occluded[i]) continue;
      const struct swat3_world_entity *e = &we->entities[i];
      struct swat3_gpu_gsm_item *item = &batch[nbatch++];
      memset(item, 0, sizeof *item);
      item->gsm = cache[i].gsm; item->foot_pos = e->pos; item->yaw_rad = e->yaw_rad;
      item->scale_y = 1.f; item->tint_rgba = 0xffffffffu;
      memcpy(item->mat_tex, cache[i].mat_tex, sizeof item->mat_tex);
    }
    swat3_canvas_draw_gsm_world_batch(c, cb, batch, nbatch);
  } else {
    for (unsigned j = 0; j < nvisible; ++j) {
      size_t i = visible[j];
      if (occluded[i]) continue;
      const struct swat3_world_entity *e = &we->entities[i];
      swat3_canvas_draw_gsm_world_basis(c, cb, cache[i].gsm, e->pos, e->yaw_rad,
                                       1.f, 0xffffffffu, tc, NULL, NULL);
    }
  }
}

struct mirror_actor_ctx {
  const struct swat3_sim *sim;
  struct swat3_tex_cache *tc;
  const struct swat3_ui *ui;
  const struct swat3_player *player;
  int have_interp;
  float interp_frac;
};

static int interp_npc_available(const struct swat3_ui *ui, size_t i,
                                const struct swat3_npc *n, int have_interp)
{
  return have_interp && i < SWAT3_MAX_NPCS && ui->interp.npcs[i].active &&
         interp_within_reach(ui->interp.npcs[i].pos, n->pos);
}

static void draw_mirror_actors(struct swat3_canvas *sub,
                               const struct swat3_camera_basis *rcb, void *user);

static void render_pip_world(struct swat3_canvas *pip, const struct swat3_sim *sim,
                             const struct swat3_ui *ui,
                             const struct swat3_camera *pcam, const char *map,
                             struct swat3_tex_cache *tc,
                             const struct swat3_scene_sprite_state *sprite_states,
                             const struct swat3_submodel_xfm *sub_xfms,
                             int skip_npc_idx, int draw_player_mesh)
{
  const struct swat3_submodel_xfm *xfms = sub_xfms ? sub_xfms : sim->sub_xfms;
  if (sim->loaded == 1) {
    pip->scene_tick = sim->tick;
    pip->gpu_revision = sim->scene_generation;
    set_camera_sky(pip, sim, pcam->pos);
    swat3_canvas_draw_scn_opaque(pip, pcam, &sim->scn,
                                 xfms, sim->scn.nsubmodels, tc);
  } else {
    swat3_canvas_clear(pip, 0x10221cffu);
  }
  struct swat3_camera_basis cb;
  swat3_camera_basis_init(pip, pcam, &cb);
  draw_lit_actor_meshes_basis(pip, &cb, sim, tc, NULL, 0, 0);
  int s4_vis = is_swat4_visual(sim, tc);
  const struct swat3_gsm *pip_lead_gm = swat3_sim_player_mesh(sim);
  if (draw_player_mesh) {
    struct swat3_camera lcam = *pcam;
    if (sim->loaded == 1 && !pcam->disable_lightmaps) {
      swat3_scn_sample_actor_light_cached(tc, &sim->scn, sim->scene_generation,
                                          sim->player.pos, 0,
                                          &lcam.actor_light);
      draw_actor_floor_shadow(pip, pcam, &lcam.actor_light, sim->player.pos,
                              15.0f, 15.0f, 0.95f);
    }
    struct swat3_npc lead_npc = {0};
    lead_npc.active = 1;
    lead_npc.role = SWAT3_ROLE_OFFICER;
    lead_npc.state = sim->player.health <= 0 ? SWAT3_NPC_INCAPACITATED : SWAT3_NPC_IDLE;
    lead_npc.pos = sim->player.pos;
    lead_npc.yaw_rad = sim->player.yaw_rad;
    lead_npc.pitch_rad = sim->player.pitch_rad;
    lead_npc.crouched = (uint8_t)(sim->player.crouched ? 1u : 0u);
    lead_npc.kit = sim->player.kit;
    lead_npc.officer_id = sim->player.officer_id;
    lead_npc.skin_idx = sim->player.skin_idx;
    if (!(s4_vis && draw_s4_npc_ukx(pip, &lcam, tc, sim, ui, -1, &lead_npc, 0, 0, sim->tick, 0.0f, 0xffffffffu)) &&
        pip_lead_gm) {
      float sy_lead = sim->player.crouched ? 0.65f : 1.0f;
      uint8_t lid = sim->player.officer_id;
      const char *lrace = (sim->roster.officers && lid < SWAT3_ROSTER_COUNT)
                          ? sim->roster.officers[lid].race : "W";
      struct npc_tex_ctx pctx = {
        &sim->roster, tc ? tc->vfs : sim->vfs, sim->player.skin_idx,
        active_swat_camo_idx(sim), lrace, 0, sim->scene_generation
      };
      swat3_canvas_draw_gsm_world_skinned(pip, &lcam, pip_lead_gm, sim->player.pos,
                                          sim->player.yaw_rad, sy_lead, 0xffffffffu, tc,
                                          resolve_npc_tex_cb, &pctx);
    }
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
    if ((int)i == skip_npc_idx) continue;
    struct swat3_camera ncam = *pcam;
    if (sim->loaded == 1 && !pcam->disable_lightmaps) {
      swat3_scn_sample_actor_light_cached(tc, &sim->scn, sim->scene_generation,
                                          n->pos, 0,
                                          &ncam.actor_light);
      float srx = (n->state == SWAT3_NPC_INCAPACITATED) ? 22.0f : 15.0f;
      float srz = (n->state == SWAT3_NPC_INCAPACITATED) ? 22.0f : 15.0f;
      draw_actor_floor_shadow(pip, pcam, &ncam.actor_light, n->pos, srx, srz, 0.90f);
    }
    int pip_moving = (ui && ui->anim_valid && i < SWAT3_MAX_NPCS)
                   ? ui->anim[i].moving : 0;
    if (s4_vis && draw_s4_npc_ukx(pip, &ncam, tc, sim, ui, (int)i, n, cur_slot,
                                  pip_moving, sim->tick, 0.0f, 0xffffffffu))
      continue;
    const struct swat3_gsm *gm = swat3_sim_npc_mesh(sim, n);
    if (gm) {
      struct npc_tex_ctx ntx;
      init_npc_tex_ctx(sim, tc, n, cur_slot, &ntx);
      float sy_n = n->crouched ? 0.65f :
        (n->state == SWAT3_NPC_SURRENDERING || n->state == SWAT3_NPC_CUFFED)
                   ? 0.62f : 1.0f;
      swat3_canvas_draw_gsm_world_skinned(pip, &ncam, gm, n->pos, n->yaw_rad,
                                          sy_n, 0xd8f0d8ffu, tc,
                                          resolve_npc_tex_cb, &ntx);
    }
  }
  if (sim->loaded == 1) {
    struct mirror_actor_ctx mctx = {.sim = sim, .tc = tc, .player = &sim->player};
    swat3_canvas_draw_scn_mirrors_ex(pip, pcam, &sim->scn, xfms, sim->scn.nsubmodels,
                                     tc, draw_mirror_actors, &mctx);
    swat3_canvas_draw_scn_translucent(pip, pcam, &sim->scn, xfms, sim->scn.nsubmodels, tc);
  }
  if (map)
    swat3_canvas_draw_scene_sprites(pip, pcam, &sim->scn, map,
                                    sim->scene_generation, sim->tick, sprite_states, tc);
}

static void draw_mirror_actors(struct swat3_canvas *sub,
                               const struct swat3_camera_basis *rcb, void *user)
{
  const struct mirror_actor_ctx *ctx = user;
  const struct swat3_sim *sim = ctx->sim;
  struct swat3_tex_cache *tc = ctx->tc;
  draw_lit_actor_meshes_basis(sub, rcb, sim, tc, NULL, 0, 0);
  int off_ord = 0;
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active)
      continue;
    const int cur_off_slot = n->role == SWAT3_ROLE_OFFICER ? ++off_ord : -1;
    const struct swat3_gsm *gm = swat3_sim_npc_mesh(sim, n);
    if (gm) {
      const int down = n->health <= 0 || n->state == SWAT3_NPC_INCAPACITATED;
      float sy = down ? 0.35f : (n->crouched ? 0.65f : 1.0f);
      struct swat3_vec3 pos = n->pos;
      float yaw = n->yaw_rad;
      if (interp_npc_available(ctx->ui, i, n, ctx->have_interp)) {
        pos = interp_v3(ctx->ui->interp.npcs[i].pos, pos, ctx->interp_frac);
        yaw = interp_angle(ctx->ui->interp.npcs[i].yaw_rad, yaw, ctx->interp_frac);
      }
      if (!swat3_canvas_aabb_visible(sub, rcb,
          (struct swat3_vec3){pos.x - 56.f, pos.y - 16.f, pos.z - 56.f},
          (struct swat3_vec3){pos.x + 56.f, pos.y + 112.f, pos.z + 56.f},
          NULL, 0, 0))
        continue;
      if (ctx->ui && ctx->ui->anim[i].skinned.pos) {
        gm = &ctx->ui->anim[i].skinned;
        sy = ctx->ui->anim[i].mirror_scale;
      }
      struct npc_tex_ctx tctx;
      init_npc_tex_ctx(sim, tc, n, cur_off_slot, &tctx);
      swat3_canvas_draw_gsm_world_basis(sub, rcb, gm, pos, yaw,
                                        sy, 0xE8E8ECFFu, tc, resolve_npc_tex_cb, &tctx);
    }
  }
  const struct swat3_gsm *lead_gm = swat3_sim_player_mesh(sim);
  if (lead_gm) {
    const uint8_t lid = sim->player.officer_id;
    const char *race = (sim->roster.officers && lid < SWAT3_ROSTER_COUNT)
                       ? sim->roster.officers[lid].race : "W";
    struct npc_tex_ctx pctx = {
      &sim->roster, tc ? tc->vfs : sim->vfs, sim->player.skin_idx,
      active_swat_camo_idx(sim), race, 0, sim->scene_generation
    };
    swat3_canvas_draw_gsm_world_basis(sub, rcb, lead_gm, ctx->player->pos,
                                      ctx->player->yaw_rad, ctx->player->crouched ? 0.65f : 1.0f,
                                      0xE8E8ECFFu, tc, resolve_npc_tex_cb, &pctx);
  }
}

struct actor_light_prewarm {
  const struct swat3_ui *ui;
  const struct swat3_sim *sim;
  struct swat3_tex_cache *tc;
  struct swat3_vec3 player_pos;
  float t;
  int have_interp;
  int self_npc_idx;
  int player_visible;
};

static void prewarm_actor_lights(void *data)
{
  const struct actor_light_prewarm *ctx = data;
  struct swat3_actor_light light;
  if (ctx->player_visible)
    swat3_scn_sample_actor_light_cached(ctx->tc, &ctx->sim->scn,
                                        ctx->sim->scene_generation, ctx->player_pos, 0, &light);
}

 struct deferred_shadow {
  struct swat3_vec3 pos;
  float rx, rz, strength;
  struct swat3_actor_light light;
};

struct deferred_ragdoll {
  size_t index;
  int officer_slot;
  uint32_t tint;
  struct swat3_actor_light light;
};

struct world_actor_ctx {
  struct swat3_canvas *c;
  struct swat3_ui *ui;
  const struct swat3_sim *sim;
  struct swat3_tex_cache *tc;
  const struct swat3_camera *cam;
  const struct swat3_camera_basis *basis;
  const struct swat3_submodel_xfm *draw_xfms;
  const struct swat3_settings *settings;
  const char *map;
  const struct swat3_scene_sprite_state *sprite_states;
  const struct swat3_player *player;
  double cont_tick;
  float t, sub_back;
  int have_interp, self_npc_idx, local_dead, s4_vis;
  int ran, cache_mirror_poses, direct_gpu;
  const struct swat3_player *view_player;
  const struct swat3_weapon *view_gun;
  swat3_weapon_id view_weapon;
  struct deferred_shadow shadows[SWAT3_MAX_NPCS + 1 + SWAT3_MAX_DROPS];
  unsigned nshadows;
  struct deferred_ragdoll ragdolls[SWAT3_MAX_NPCS];
  unsigned nragdolls;
  struct {
    size_t index;
    struct swat3_vec3 pos;
  } placeholders[SWAT3_MAX_NPCS];
  unsigned nplaceholders;
  int profile;
  uint64_t lit_tris, npc_tris, trans_tris, fx_tris, vm_tris;
};

static uint64_t world_profile_count(const struct world_actor_ctx *ctx)
{
  return ctx->profile && ctx->c->gpu_world
       ? swat3_gpu_world_dynamic_tri_count(ctx->c->gpu_world) : 0;
}

static void world_actor_shadow(struct world_actor_ctx *ctx, const struct swat3_actor_light *light,
                               struct swat3_vec3 pos, float rx, float rz, float strength)
{
  if (ctx->c->gpu_queue_only && !ctx->direct_gpu)
    ctx->shadows[ctx->nshadows++] = (struct deferred_shadow){pos, rx, rz, strength, *light};
  else
    draw_actor_floor_shadow(ctx->c, ctx->cam, light, pos, rx, rz, strength);
}

static void draw_world_ragdoll(const struct world_actor_ctx *ctx, const struct swat3_camera *cam,
                               const struct swat3_gsm *gm, const struct swat3_ragdoll *rg,
                               size_t index, int officer_slot, uint32_t tint)
{
  struct npc_tex_ctx ntx;
  init_npc_tex_ctx(ctx->sim, ctx->tc, &ctx->sim->npcs[index], officer_slot, &ntx);
  swat3_canvas_draw_gsm_world_ragdoll(ctx->c, cam, gm, rg->pelvis_pos,
                                    rg->yaw_rad, rg->pitch_rad, rg->roll_rad,
                                    tint, ctx->tc, resolve_npc_tex_cb, &ntx);
}

static int scene_has_mirror(const struct swat3_sim *sim)
{
  static struct {
    int loaded;
    uint64_t generation;
    const struct swat3_scn_poly *polys;
    uint32_t npolys;
    int reflective;
  } mirror_scene;
  if (mirror_scene.loaded != sim->loaded || mirror_scene.generation != sim->scene_generation ||
      mirror_scene.polys != sim->scn.polys || mirror_scene.npolys != sim->scn.npolys) {
    mirror_scene.loaded = sim->loaded;
    mirror_scene.generation = sim->scene_generation;
    mirror_scene.polys = sim->scn.polys;
    mirror_scene.npolys = sim->scn.npolys;
    mirror_scene.reflective = 0;
    if (sim->loaded == 1 && sim->scn.polys) {
      for (uint32_t i = 0; i < sim->scn.npolys; ++i) {
        if (sim->scn.polys[i].flags & SWAT3_SCN_SURFACE_REFLECTIVE) {
          mirror_scene.reflective = 1;
          break;
        }
      }
    }
  }
  return mirror_scene.reflective;
}

static struct {
  int loaded, failed, atexit_registered;
  uint64_t generation;
  const struct swat3_scn_poly *polys;
  uint32_t npolys, count;
  size_t cap;
  struct gpu_mirror_face {
    struct swat3_vec3 center, normal;
    float radius, dist;
    int plane;
    uint32_t poly;
  } *faces;
} gpu_mirror_cache;

static void gpu_mirror_cache_cleanup(void)
{
  free(gpu_mirror_cache.faces);
}

static int queue_gpu_mirrors(struct swat3_gpu_world *gpu, const struct swat3_sim *sim,
                              const struct swat3_camera_basis *cb)
{
  const struct swat3_scn *s = &sim->scn;
  if (gpu_mirror_cache.loaded != sim->loaded || gpu_mirror_cache.generation != sim->scene_generation ||
      gpu_mirror_cache.polys != s->polys || gpu_mirror_cache.npolys != s->npolys) {
    gpu_mirror_cache.loaded = sim->loaded;
    gpu_mirror_cache.generation = sim->scene_generation;
    gpu_mirror_cache.polys = s->polys;
    gpu_mirror_cache.npolys = s->npolys;
    gpu_mirror_cache.count = 0;
    gpu_mirror_cache.failed = 0;
    if (sim->loaded == 1 && s->polys) for (uint32_t i = 0; i < s->npolys; i++) {
      const struct swat3_scn_poly *p = &s->polys[i];
      if (!(p->flags & SWAT3_SCN_SURFACE_REFLECTIVE) || !s->indices || !s->verts ||
          p->num_verts < 3 || p->first_corner > s->ncorners ||
          p->num_verts > s->ncorners - p->first_corner) continue;
      /* Apply the BSP material filter without its 24-corner raster limit. */
      struct swat3_scn_poly drawable;
      const struct swat3_scn_poly *filter = p;
      if (p->num_verts > 24) {
        drawable = *p;
        drawable.num_verts = 24;
        filter = &drawable;
      }
      if (!swat3_bsp_face_drawable(filter)) continue;
      double x = 0, y = 0, z = 0;
      uint16_t k;
      for (k = 0; k < p->num_verts; k++) {
        uint32_t vi = s->indices[p->first_corner + k];
        if (vi >= s->nverts) break;
        x += s->verts[vi].x; y += s->verts[vi].y; z += s->verts[vi].z;
      }
      if (k != p->num_verts) continue;
      if (gpu_mirror_cache.count == gpu_mirror_cache.cap) {
        const size_t max_cap = SIZE_MAX / sizeof *gpu_mirror_cache.faces;
        const size_t old_cap = gpu_mirror_cache.cap;
        size_t cap = old_cap <= max_cap / 2 ? old_cap * 2 : max_cap;
        if (!cap) cap = 16;
        if (cap > s->npolys) cap = s->npolys;
        if (cap <= old_cap || cap > max_cap ||
            (!gpu_mirror_cache.atexit_registered && atexit(gpu_mirror_cache_cleanup) != 0)) {
          gpu_mirror_cache.failed = 1;
          break;
        }
        gpu_mirror_cache.atexit_registered = 1;
        struct gpu_mirror_face *faces = realloc(gpu_mirror_cache.faces, cap * sizeof *faces);
        if (!faces) {
          gpu_mirror_cache.failed = 1;
          break;
        }
        gpu_mirror_cache.faces = faces;
        gpu_mirror_cache.cap = cap;
      }
      struct gpu_mirror_face *face = &gpu_mirror_cache.faces[gpu_mirror_cache.count++];
      *face = (struct gpu_mirror_face){.poly = i, .center = {x / k, y / k, z / k}};
      for (k = 0; k < p->num_verts; k++) {
        struct swat3_vec3 v = s->verts[s->indices[p->first_corner + k]];
        float dx = v.x - face->center.x, dy = v.y - face->center.y;
        float dz = v.z - face->center.z;
        face->radius = fmaxf(face->radius, sqrtf(dx*dx + dy*dy + dz*dz));
      }
      face->plane = s->planes && p->plane_idx < s->nplanes;
      if (face->plane) {
        const struct swat3_plane *pl = &s->planes[p->plane_idx];
        face->normal = (struct swat3_vec3){pl->nx, pl->ny, pl->nz};
        face->dist = pl->dist;
      }
    }
  }
  if (gpu_mirror_cache.failed) return 0;
  struct mirror_candidate {
    uint32_t face_idx;
    double dist_sq;
    struct swat3_vec3 normal;
    float dist;
  } top[4];
  unsigned ntop = 0;
  const float width = 2.f * cb->half_w, height = 2.f * cb->half_h;
  if (gpu_mirror_cache.count > 0) swat3_sim_prepare_opaque_ray_grid(sim);
  for (uint32_t i = 0; i < gpu_mirror_cache.count; i++) {
    const struct gpu_mirror_face *face = &gpu_mirror_cache.faces[i];
    if (!face->plane) continue;
    const struct swat3_vec3 v = face->center;
    const double x = (double)v.x - cb->pos.x, y = (double)v.y - cb->pos.y, z = (double)v.z - cb->pos.z;
    const float r = face->radius + 0.01f;
    if (!isfinite(x + y + z + r)) continue;
    const double dist_sq = x*x + y*y + z*z;
    if (dist_sq > 640.0 * 640.0) continue;
    struct swat3_vec3 n = face->normal;
    if (n.x * cb->pos.x + n.y * cb->pos.y + n.z * cb->pos.z < face->dist - 0.01f) continue;
    const double depth = x*cb->fwd.x + y*cb->fwd.y + z*cb->fwd.z;
    const double right = x*cb->right.x + y*cb->right.y + z*cb->right.z;
    const double up = x*cb->up.x + y*cb->up.y + z*cb->up.z;
    if (!(cb->focal_x > 0.f && cb->focal_y > 0.f && width > 0.f && height > 0.f)) continue;
    const double h = cb->half_w / cb->focal_x, vscale = cb->half_h / cb->focal_y;
    if (depth + r < 2.499 || fabs(right) > depth*h + r*sqrt(1+h*h) ||
        fabs(up) > depth*vscale + r*sqrt(1+vscale*vscale)) continue;
    const struct swat3_scn_poly *p = &s->polys[face->poly];
    float len = sqrtf(n.x*n.x + n.y*n.y + n.z*n.z);
    if (!isfinite(len) || !(len > 0.f)) continue;
    n.x /= len; n.y /= len; n.z /= len;
    float dist = face->dist / len;
    if (!isfinite(dist)) continue;
    struct swat3_vec3 points[3] = {v, s->verts[s->indices[p->first_corner]],
      s->verts[s->indices[p->first_corner + p->num_verts / 2]]};
    int blocked = 1;
    for (int j = 0; j < 3; j++) {
      points[j].x += 1.5f * n.x; points[j].y += 1.5f * n.y; points[j].z += 1.5f * n.z;
      if (!swat3_sim_ray_blocked_opaque(sim, cb->pos, points[j])) { blocked = 0; break; }
    }
    if (blocked) continue;
    if (p->num_verts > 32) return 0;
    unsigned j = ntop;
    while (j > 0 && (top[j-1].dist_sq > dist_sq ||
           (top[j-1].dist_sq == dist_sq && top[j-1].face_idx > i))) {
      if (j < 4) top[j] = top[j-1];
      j--;
    }
    if (j < 4) {
      top[j] = (struct mirror_candidate){i, dist_sq, n, dist};
      if (ntop < 4) ntop++;
    }
  }
  if (!gpu) return 1;
  for (unsigned i = 0; i < ntop; i++) {
    const struct mirror_candidate *candidate = &top[i];
    const struct swat3_scn_poly *p = &s->polys[gpu_mirror_cache.faces[candidate->face_idx].poly];
    struct swat3_vec3 n = candidate->normal;
    float dist = candidate->dist;
    struct swat3_camera_basis reflected = *cb;
    reflected.has_clip_plane = 1;
    reflected.clip_normal = n;
    reflected.clip_dist = dist;
    struct swat3_vec3 *vectors[] = {&reflected.pos, &reflected.right, &reflected.up, &reflected.fwd};
    for (int j = 0; j < 4; j++) {
      struct swat3_vec3 *a = vectors[j];
      float d = 2.f * (a->x*n.x + a->y*n.y + a->z*n.z - (j == 0 ? dist : 0.f));
      a->x -= d*n.x; a->y -= d*n.y; a->z -= d*n.z;
    }
    reflected.focal_x *= 128.f / width; reflected.half_w *= 128.f / width;
    reflected.focal_y *= 128.f / height; reflected.half_h *= 128.f / height;
    struct swat3_vec3 verts[32];
    for (uint16_t j = 0; j < p->num_verts; j++) verts[j] = s->verts[s->indices[p->first_corner+j]];
    swat3_gpu_world_queue_mirror(gpu, &reflected, verts, p->num_verts, .55f);
  }
  return 1;
}

struct npc_occl_item { size_t index; struct swat3_vec3 center; };
struct npc_occl_ctx {
  const struct swat3_sim *sim;
  const struct swat3_camera_basis *basis;
  const struct npc_occl_item *items;
  uint8_t *occluded;
};

static void npc_occl_worker(unsigned begin, unsigned end, void *arg)
{
  struct npc_occl_ctx *ctx = arg;
  for (unsigned j = begin; j < end; ++j)
    ctx->occluded[ctx->items[j].index] = (uint8_t)actor_occluded_by_wall_impl(
        ctx->sim, ctx->basis, ctx->items[j].center, 22.f, 30.f);
}

static void draw_world_actors(struct world_actor_ctx *ctx, const float *vis_tiles,
                              unsigned actor_cols, unsigned actor_rows)
{
  struct swat3_canvas *c = ctx->c;
  struct swat3_ui *ui = ctx->ui;
  const struct swat3_sim *sim = ctx->sim;
  struct swat3_tex_cache *tc = ctx->tc;
  const struct swat3_camera cam = *ctx->cam;
  const double cont_tick = ctx->cont_tick;
  const float t = ctx->t, sub_back = ctx->sub_back;
  const int have_interp = ctx->have_interp, self_npc_idx = ctx->self_npc_idx;
  const int local_dead = ctx->local_dead;
  const int s4_vis = ctx->s4_vis;
  const int reset_anim = !ui->anim_valid || ui->anim_mission != sim->current_mission || sim->tick < ui->anim_tick;
  /* When rendering as a Co-op Officer (local_slot > 0), draw Host Lead in world */
  const struct swat3_gsm *lead_gm = swat3_sim_player_mesh(sim);
  if (self_npc_idx >= 0 || local_dead) {
    if (local_dead && self_npc_idx < 0) {
      ui->lead_anim_started = ui->death_cam_start_tick;
      ui->lead_death_was_crouched = ui->death_cam_was_crouched;
      ui->lead_death_hit_dir = ui->death_cam_hit_dir;
      ui->lead_last_state = SWAT3_NPC_INCAPACITATED;
    }
    struct swat3_camera lcam = cam;
    if (sim->loaded == 1 && !cam.disable_lightmaps) {
      swat3_scn_sample_actor_light_cached(tc, &sim->scn, sim->scene_generation,
                                          ctx->player->pos, 0,
                                          &lcam.actor_light);
      world_actor_shadow(ctx, &lcam.actor_light, ctx->player->pos, 15.5f, 15.5f, 1.0f);
    }
    struct swat3_npc lead_npc = {0};
    lead_npc.active = 1;
    lead_npc.role = SWAT3_ROLE_OFFICER;
    lead_npc.state = sim->player.health <= 0 ? SWAT3_NPC_INCAPACITATED : SWAT3_NPC_IDLE;
    lead_npc.pos = ctx->player->pos;
    lead_npc.yaw_rad = ctx->player->yaw_rad;
    lead_npc.pitch_rad = ctx->player->pitch_rad;
    lead_npc.crouched = (uint8_t)(sim->player.crouched ? 1u : 0u);
    lead_npc.kit = sim->player.kit;
    lead_npc.officer_id = sim->player.officer_id;
    lead_npc.skin_idx = sim->player.skin_idx;
    if (reset_anim) {
      ui->lead_anim_started = sim->tick;
      ui->lead_last_state = (int)lead_npc.state;
      ui->lead_death_was_crouched = 0u;
      ui->lead_death_was_complying = 0u;
      ui->lead_death_hit_dir = 0u;
      memset(&ui->lead_s4_blend, 0, sizeof ui->lead_s4_blend);
    } else if ((int)lead_npc.state != ui->lead_last_state) {
      if (lead_npc.state == SWAT3_NPC_INCAPACITATED && ui->lead_last_state != SWAT3_NPC_INCAPACITATED) {
        ui->lead_death_was_crouched = sim->player.crouched ? 1u : 0u;
        ui->lead_death_was_complying = 0u;
        ui->lead_death_hit_dir = 0u;
      }
      ui->lead_anim_started = sim->tick;
      ui->lead_last_state = (int)lead_npc.state;
    }
    if (!(s4_vis && draw_s4_npc_ukx_ex(c, &lcam, tc, sim, ui, -1, &lead_npc, 0, 0, sim->tick, sub_back, (local_dead && self_npc_idx < 0) ? &ui->death_cam_s4_blend : &ui->lead_s4_blend, 0xffffffffu)) &&
        lead_gm) {
      float sy_lead = sim->player.crouched ? 0.65f : 1.0f;
      uint8_t lid = sim->player.officer_id;
      const char *lrace = (sim->roster.officers && lid < SWAT3_ROSTER_COUNT)
                          ? sim->roster.officers[lid].race : "W";
      struct npc_tex_ctx pctx = {
        &sim->roster, tc ? tc->vfs : sim->vfs, sim->player.skin_idx,
        active_swat_camo_idx(sim), lrace, 0, sim->scene_generation
      };
      uint64_t draw_start = draw_profile.active ? SDL_GetPerformanceCounter() : 0;
      swat3_canvas_draw_gsm_world_skinned(c, &lcam, lead_gm, ctx->player->pos,
                                          ctx->player->yaw_rad, sy_lead, 0xffffffffu,
                                          tc, resolve_npc_tex_cb, &pctx);
      if (draw_profile.active) draw_profile.draw_gsm += SDL_GetPerformanceCounter() - draw_start;
    }
  }

  int prev_state[SWAT3_MAX_NPCS];
  ctx->cache_mirror_poses = !ctx->direct_gpu && scene_has_mirror(sim);
  const int gpu_batch_npcs = c->gpu_queue_only && c->gpu_world && c->gpu_dynamic_active &&
                             !s4_vis && !ctx->cache_mirror_poses;
  static struct swat3_gpu_gsm_item npc_batch[SWAT3_MAX_NPCS];
  static struct swat3_bone_pose npc_poses[SWAT3_MAX_NPCS][SWAT3_MAX_BONES];
  static struct s4_npc_pose_job s4_jobs[SWAT3_MAX_NPCS];
  size_t nnpc_batch = 0;
  size_t ns4_jobs = 0;
  for (size_t k = 0; k < sim->nnpcs && k < SWAT3_MAX_NPCS; k++)
    prev_state[k] = reset_anim ? (int)sim->npcs[k].state : ui->anim[k].last_state;
  int off_ord = 0;
  uint64_t profile_start = world_profile_count(ctx);
  uint8_t npc_occluded[SWAT3_MAX_NPCS] = {0};
  if (!vis_tiles && sim->loaded == 1) {
    struct npc_occl_item items[SWAT3_MAX_NPCS];
    unsigned nitems = 0;
    swat3_sim_prepare_opaque_ray_grid(sim);
    for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; ++i) {
      const struct swat3_npc *n = &sim->npcs[i];
      if (!n->active || (int)i == self_npc_idx) continue;
      struct swat3_vec3 pos = n->pos;
      if (interp_npc_available(ui, i, n, have_interp))
        pos = interp_v3(ui->interp.npcs[i].pos, n->pos, t);
      if (!actor_farther_than_120(pos, ctx->basis->pos)) continue;
      if (c->gpu_queue_only && c->gpu_world && c->gpu_dynamic_active && sim->sa.ncells > 0) {
        int npc_cell = swat3_sa_perception_cell_at(&sim->sa,
            (struct swat3_vec3){pos.x, pos.y + 38.f, pos.z});
        if (npc_cell >= 0 && !swat3_gpu_world_cell_visible(c->gpu_world, (uint32_t)npc_cell)) {
          npc_occluded[i] = 1;
          continue;
        }
      }
      const struct swat3_ragdoll *rg = NULL;
      if (n->state == SWAT3_NPC_INCAPACITATED && sim->physics_fx)
        rg = swat3_physics_fx_find_ragdoll(sim->physics_fx, (int)i);
      const int ragdoll = rg && rg->active;
      const struct swat3_vec3 v = ragdoll ? rg->pelvis_pos : pos;
      const float r = ragdoll ? 60.f : 56.f;
      if (!swat3_canvas_aabb_visible(c, ctx->basis,
          (struct swat3_vec3){v.x-r, v.y-(ragdoll ? 40.f : 16.f), v.z-r},
          (struct swat3_vec3){v.x+r, v.y+112.f, v.z+r}, NULL, actor_cols, actor_rows)) continue;
      items[nitems++] = (struct npc_occl_item){i, {pos.x, pos.y + 38.f, pos.z}};
    }
    struct npc_occl_ctx occl = {sim, ctx->basis, items, npc_occluded};
    uint64_t start = draw_profile.active ? SDL_GetPerformanceCounter() : 0;
    if (nitems >= 4) swat3_raster_parallel_for(nitems, npc_occl_worker, &occl);
    else npc_occl_worker(0, nitems, &occl);
    if (draw_profile.active) draw_profile.occl += SDL_GetPerformanceCounter() - start;
  }
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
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
    struct swat3_npc n_interp = *n;
    if (interp_npc_available(ui, i, n, have_interp)) {
      n_interp.pos = interp_v3(ui->interp.npcs[i].pos, n->pos, t);
      n_interp.yaw_rad = interp_angle(ui->interp.npcs[i].yaw_rad, n->yaw_rad, t);
      n_interp.pitch_rad = interp_f(ui->interp.npcs[i].pitch_rad, n->pitch_rad, t);
      n_interp.lean = interp_f(ui->interp.npcs[i].lean, n->lean, t);
    }
    const struct swat3_ragdoll *rg = NULL;
    if (n->state == SWAT3_NPC_INCAPACITATED && sim->physics_fx)
      rg = swat3_physics_fx_find_ragdoll(sim->physics_fx, (int)i);
    const struct swat3_vec3 vis_pos = rg && rg->active ? rg->pelvis_pos : n_interp.pos;
    const int npc_vis = swat3_canvas_aabb_visible(c, ctx->basis,
        (struct swat3_vec3){vis_pos.x - (rg && rg->active ? 60.f : 56.f),
                            vis_pos.y - (rg && rg->active ? 40.f : 16.f),
                            vis_pos.z - (rg && rg->active ? 60.f : 56.f)},
        (struct swat3_vec3){vis_pos.x + (rg && rg->active ? 60.f : 56.f),
                            vis_pos.y + 112.f,
                            vis_pos.z + (rg && rg->active ? 60.f : 56.f)},
        vis_tiles, actor_cols, actor_rows);
    if (npc_occluded[i]) continue;
    struct swat3_camera ncam = cam;
    if (npc_vis && sim->loaded == 1 && !cam.disable_lightmaps) {
      swat3_scn_sample_actor_light_cached(tc, &sim->scn, sim->scene_generation,
                                          n_interp.pos, 0,
                                          &ncam.actor_light);
      float srx = (n->state == SWAT3_NPC_INCAPACITATED) ? 24.0f
                : (n->crouched || n->state == SWAT3_NPC_SURRENDERING ||
                   n->state == SWAT3_NPC_CUFFED) ? 17.5f : 15.5f;
      float srz = (n->state == SWAT3_NPC_INCAPACITATED) ? 24.0f : 16.0f;
      world_actor_shadow(ctx, &ncam.actor_light, n_interp.pos, srx, srz, 1.0f);
    }
    const struct swat3_gsm *gm = swat3_sim_npc_mesh(sim, n);
    if (s4_vis && !(gm && rg && rg->active)) {
      int s4_var = (cur_off_slot >= 0)
                 ? cur_off_slot
                 : ((int)n->officer_id + (n->skin_idx > 0 ? (int)n->skin_idx : 0));
      if (swat3_tex_cache_get_swat4_char_ukx(tc, (int)n->role, s4_var) != NULL) {
        if (reset_anim) {
          ui->anim[i].pos = n->pos;
          ui->anim[i].vis_pos = n->pos;
          ui->anim[i].vis_yaw = n->yaw_rad;
          ui->anim[i].vis_valid = 1u;
          ui->anim[i].vel_x = 0.0f;
          ui->anim[i].vel_z = 0.0f;
          ui->anim[i].moving = 0;
          ui->anim[i].fast_moving = 0;
          ui->anim[i].move_hold = 0u;
          ui->anim[i].dir_hold = 0u;
          ui->anim[i].last_step_d = 0.0f;
          ui->anim[i].stride_dist = (float)i * 19.0f;
          ui->anim[i].s4_move_dir = (uint8_t)SWAT4_UKX_DIR_FWD;
          ui->anim[i].started = sim->tick;
          ui->anim[i].cuff_consumed = 0;
          ui->anim[i].cuff_started = 0;
          ui->anim[i].last_state = (int)n->state;
          ui->anim[i].last_health = n->health;
          ui->anim[i].hit_ev_tick = 0u;
          ui->anim[i].reload_started = 0u;
          ui->anim[i].fire_started = 0u;
          ui->anim[i].death_was_crouched = 0u;
          ui->anim[i].death_was_complying = 0u;
          ui->anim[i].death_hit_dir = 0u;
          memset(&ui->anim[i].s4_blend, 0, sizeof ui->anim[i].s4_blend);
        } else {
          if ((int)n->state != prev_state[i]) {
            if (n->state == SWAT3_NPC_INCAPACITATED && prev_state[i] != SWAT3_NPC_INCAPACITATED) {
              ui->anim[i].death_was_crouched = n->crouched ? 1u : 0u;
              ui->anim[i].death_was_complying = (prev_state[i] == SWAT3_NPC_SURRENDERING) ? 1u : 0u;
              ui->anim[i].death_hit_dir = (uint8_t)s4_map_hit_dir(n->ai_flags);
            }
            ui->anim[i].started = sim->tick;
          }
          ui->anim[i].last_state = (int)n->state;
          if (ui->anim[i].cuff_consumed &&
              sim->tick >= ui->anim[i].cuff_started + 60u)
            ui->anim[i].cuff_consumed = 0;
          if (sim->tick != ui->anim_tick) {
            if (n->health < ui->anim[i].last_health && n->state != SWAT3_NPC_INCAPACITATED)
              ui->anim[i].hit_ev_tick = sim->tick;
            ui->anim[i].last_health = n->health;

            if (n->kit.reload_ticks > 0 || sim->npc_reload_ticks[i] > 0u) {
              if (ui->anim[i].reload_started == 0u)
                ui->anim[i].reload_started = sim->tick;
            } else {
              ui->anim[i].reload_started = 0u;
            }

            if (n->kit.muzzle_flash_ticks > 0) {
              if (ui->anim[i].fire_started == 0u || sim->tick >= ui->anim[i].fire_started + 6u)
                ui->anim[i].fire_started = sim->tick;
            } else if (ui->anim[i].fire_started > 0u && sim->tick >= ui->anim[i].fire_started + 8u) {
              ui->anim[i].fire_started = 0u;
            }

            float dx = n->pos.x - ui->anim[i].pos.x;
            float dz = n->pos.z - ui->anim[i].pos.z;
            float dt_t = (float)(sim->tick - ui->anim_tick);
            if (dt_t < 1.0f) dt_t = 1.0f;
            float inst_vx = dx / dt_t, inst_vz = dz / dt_t;
            ui->anim[i].vel_x = 0.30f * inst_vx + 0.70f * ui->anim[i].vel_x;
            ui->anim[i].vel_z = 0.30f * inst_vz + 0.70f * ui->anim[i].vel_z;
            float filt_spd = hypotf(ui->anim[i].vel_x, ui->anim[i].vel_z);

            if (filt_spd > 0.75f) {
              ui->anim[i].moving = 1;
              ui->anim[i].move_hold = 6u;
            } else if (ui->anim[i].move_hold > 0u) {
              ui->anim[i].move_hold--;
              ui->anim[i].moving = (ui->anim[i].move_hold > 0u) ? 1 : 0;
            } else {
              ui->anim[i].moving = 0;
            }
            ui->anim[i].fast_moving = filt_spd > 3.2f;
            ui->anim[i].last_step_d = ui->anim[i].moving ? filt_spd : 0.0f;

            if (!ui->anim[i].vis_valid || (ui->anim[i].vis_pos.x - n->pos.x)*(ui->anim[i].vis_pos.x - n->pos.x) + (ui->anim[i].vis_pos.y - n->pos.y)*(ui->anim[i].vis_pos.y - n->pos.y) + (ui->anim[i].vis_pos.z - n->pos.z)*(ui->anim[i].vis_pos.z - n->pos.z) > 48.0f * 48.0f) {
              ui->anim[i].vis_pos = n->pos;
              ui->anim[i].vis_yaw = n->yaw_rad;
              ui->anim[i].vis_valid = 1u;
            } else {
              float pos_alpha = (n->state == SWAT3_NPC_INCAPACITATED) ? 0.55f : 0.28f;
              float yaw_alpha = (n->state == SWAT3_NPC_ENGAGING) ? 0.32f : 0.16f;
              ui->anim[i].vis_pos = interp_v3(ui->anim[i].vis_pos, n->pos, pos_alpha);
              ui->anim[i].vis_yaw = interp_angle(ui->anim[i].vis_yaw, n->yaw_rad, yaw_alpha);
            }

            if (ui->anim[i].moving) {
              ui->anim[i].stride_dist += filt_spd;
              if (filt_spd > 0.45f) {
                float fx = cosf(n->yaw_rad), fz = sinf(n->yaw_rad);
                float rx = fz, rz = -fx;
                float df = ui->anim[i].vel_x * fx + ui->anim[i].vel_z * fz;
                float dr = ui->anim[i].vel_x * rx + ui->anim[i].vel_z * rz;
                uint8_t cand_dir = (fabsf(df) >= fabsf(dr) * 0.78f)
                                 ? (uint8_t)(df >= 0.0f ? SWAT4_UKX_DIR_FWD : SWAT4_UKX_DIR_BWD)
                                 : (uint8_t)(dr >= 0.0f ? SWAT4_UKX_DIR_RIGHT : SWAT4_UKX_DIR_LEFT);
                if (cand_dir == ui->anim[i].s4_move_dir) {
                  ui->anim[i].dir_hold = 7u;
                } else if (ui->anim[i].dir_hold > 0u) {
                  ui->anim[i].dir_hold--;
                } else {
                  ui->anim[i].s4_move_dir = cand_dir;
                  ui->anim[i].dir_hold = 7u;
                }
              }
            }
            ui->anim[i].pos = n->pos;
            if (n->role == SWAT3_ROLE_OFFICER && !n->human_controlled &&
                n->state != SWAT3_NPC_INCAPACITATED) {
              for (size_t j = 0; j < sim->nnpcs && j < SWAT3_MAX_NPCS; j++) {
                const struct swat3_npc *tgt = &sim->npcs[j];
                if (!tgt->active || tgt->role == SWAT3_ROLE_OFFICER)
                  continue;
                if (tgt->state == SWAT3_NPC_CUFFED &&
                    prev_state[j] != SWAT3_NPC_CUFFED) {
                  float d2 = (tgt->pos.x - n->pos.x) * (tgt->pos.x - n->pos.x) +
                             (tgt->pos.z - n->pos.z) * (tgt->pos.z - n->pos.z);
                  if (d2 <= 46.0f * 46.0f) {
                    size_t nearest = i;
                    float best_d2 = d2;
                    for (size_t m = 0; m < sim->nnpcs; m++) {
                      const struct swat3_npc *peer = &sim->npcs[m];
                      if (!peer->active || peer->human_controlled ||
                          peer->role != SWAT3_ROLE_OFFICER ||
                          peer->state == SWAT3_NPC_INCAPACITATED)
                        continue;
                      float px = tgt->pos.x - peer->pos.x;
                      float pz = tgt->pos.z - peer->pos.z;
                      float pd2 = px * px + pz * pz;
                      if (pd2 < best_d2 || (pd2 == best_d2 && m < nearest)) {
                        nearest = m;
                        best_d2 = pd2;
                      }
                    }
                    if (nearest == i) {
                      ui->anim[i].cuff_consumed = 1;
                      ui->anim[i].cuff_started = sim->tick;
                    }
                  }
                }
              }
            }
          }
        }
        if (ui->anim[i].vis_valid) {
          n_interp.pos = ui->anim[i].vis_pos;
          n_interp.yaw_rad = ui->anim[i].vis_yaw;
        }

        if (!npc_vis)
          continue;
        if (s4_prepare_npc_pose_job(tc, sim, ui, (int)i, &n_interp, cur_off_slot,
                                    ui->anim[i].moving, sim->tick, sub_back,
                                    &ui->anim[i].s4_blend, 0xffffffffu, &ncam,
                                    &s4_jobs[ns4_jobs]) == 0) {
          ns4_jobs++;
          continue;
        }
      }
    }
    uint32_t tint = 0xffffffffu;
    if (n->role == SWAT3_ROLE_OFFICER) {
      tint = 0xffffffffu;
    } else if (swat3_role_is_noncombatant(n->role)) {
      tint = 0xf0e4d8ffu;
    } else if (n->friendly) {
      tint = 0x90d0e8ffu;
    } else {
      tint = (n->state == SWAT3_NPC_CUFFED) ? 0x90d898ffu : 0xe8d0c0ffu;
    }
    if (gm) {
      if (rg && rg->active) {
        if (npc_vis) {
          if (c->gpu_queue_only) {
            ctx->ragdolls[ctx->nragdolls++] = (struct deferred_ragdoll){
              i, cur_off_slot, tint, ncam.actor_light
            };
          } else {
            draw_world_ragdoll(ctx, &ncam, gm, rg, i, cur_off_slot, tint);
          }
        }
        continue;
      }
      struct npc_tex_ctx ntx;
      init_npc_tex_ctx(sim, tc, n, cur_off_slot, &ntx);
      if(reset_anim) {
        ui->anim[i].pos=n->pos;ui->anim[i].moving=0;
        ui->anim[i].fast_moving=0;ui->anim[i].last_health=n->health;
        ui->anim[i].hit_ev_tick=0;ui->anim[i].cls_idx=-1;
        ui->anim[i].kind=-1;ui->anim[i].started=sim->tick;
        ui->anim[i].previous_kind=-1;
        ui->anim[i].cuff_consumed=0;
        ui->anim[i].clip_name[0]='\0';ui->anim[i].prev_clip_name[0]='\0';
        ui->anim[i].upper_clip_name[0]='\0';
        ui->anim[i].clip_started=sim->tick;ui->anim[i].prev_clip_started=sim->tick;
        ui->anim[i].upper_started=sim->tick;
        ui->anim[i].clip_loop=0;ui->anim[i].prev_clip_loop=0;
        ui->anim[i].comply_done=0;
        ui->anim[i].death_bones=0;
      } else if(sim->tick!=ui->anim_tick) {
        float dx=n->pos.x-ui->anim[i].pos.x,dz=n->pos.z-ui->anim[i].pos.z;
        float dist2=dx*dx+dz*dz;
        float dt_ticks=(float)(sim->tick-ui->anim_tick);
        if(dt_ticks<1.0f)dt_ticks=1.0f;
        ui->anim[i].moving=dist2>.01f;
        ui->anim[i].fast_moving=(dist2/(dt_ticks*dt_ticks))>(3.2f*3.2f);
        ui->anim[i].pos=n->pos;
        if(n->health<ui->anim[i].last_health&&n->state!=SWAT3_NPC_INCAPACITATED)
          ui->anim[i].hit_ev_tick=sim->tick;
        ui->anim[i].last_health=n->health;
      }
      int kind=ui->anim[i].moving?SWAT3_CHAR_WALK:SWAT3_CHAR_IDLE;
      if(n->state==SWAT3_NPC_SURRENDERING)kind=SWAT3_CHAR_COMPLY;
      if(n->state==SWAT3_NPC_CUFFED)kind=SWAT3_CHAR_SECURED;
      if(n->state==SWAT3_NPC_INCAPACITATED)kind=SWAT3_CHAR_DIE;
      int cuff_restarted=0;
      if(reset_anim||ui->anim_command_generation!=sim->command_generation||
         sim->active_cmd!=SWAT3_CMD_RESTRAIN_SECURE)ui->anim[i].cuff_consumed=0;
      if(n->role==SWAT3_ROLE_OFFICER&&!n->human_controlled&&n->state!=SWAT3_NPC_INCAPACITATED&&
         sim->active_cmd==SWAT3_CMD_RESTRAIN_SECURE) {
        for(size_t j=0;!ui->anim[i].cuff_consumed&&j<sim->nnpcs;j++) {
          const struct swat3_npc *target=&sim->npcs[j];
          float dx=target->pos.x-n->pos.x,dz=target->pos.z-n->pos.z;
          if(target->active&&target->role!=SWAT3_ROLE_OFFICER&&
             (target->state==SWAT3_NPC_SURRENDERING||
              (!reset_anim&&j<SWAT3_MAX_NPCS&&target->state==SWAT3_NPC_CUFFED&&prev_state[j]!=SWAT3_NPC_CUFFED))&&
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
              if(ui->anim[i].kind==SWAT3_CHAR_CUFF) {
                ui->anim[i].started=sim->tick;
                cuff_restarted=1;
              }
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
      int used_crouch_clip=0;
      int anim_role = (n->role == SWAT3_ROLE_OFFICER) ? 0
                    : (n->role == SWAT3_ROLE_SUSPECT ? 1 : 2);
      int show_weapon = (n->role == SWAT3_ROLE_OFFICER) ||
                        (n->armed && !((n->spawn_flags & 128u) &&
                                       n->state == SWAT3_NPC_IDLE));
      swat3_weapon_id weapon = swat3_npc_active_weapon(sim, n);
      const struct swat3_weapon *npc_gun = swat3_weapon_get(&sim->weapons, weapon);
      int cls_idx = (!sim->has_shared_characters && sim->anim_cat)
                  ? swat3_anim_resolve_class(sim->anim_cat, &sim->roster,
                                             (int)n->skin_idx, n->role, gm)
                  : -1;
      if(gm->bones&&gm->npos<=8192&&n->role>=SWAT3_ROLE_OFFICER&&n->role<=SWAT3_ROLE_CIVILIAN) {
        struct swat3_anim_selection sel;
        int use_upper_clip = 0;
        if (cls_idx >= 0) {
          if (n->state != SWAT3_NPC_SURRENDERING) {
            ui->anim[i].comply_done = 0u;
          } else if (!ui->anim[i].comply_done) {
            size_t cl = strlen(ui->anim[i].clip_name);
            if (cl >= 7u && ui_ieq(ui->anim[i].clip_name + cl - 7u, "_Comply")) {
              const struct swat3_gsa *cg = swat3_anim_get_gsa(sim->anim_cat,
                                                              ui->anim[i].clip_name,
                                                              (uint16_t)gm->nbones);
              if (cg && cg->fps > 0 &&
                  (double)(sim->tick - ui->anim[i].clip_started) / SWAT3_TICK_RATE_HZ >=
                  (double)cg->nframes / cg->fps)
                ui->anim[i].comply_done = 1u;
            }
          }
          int hit_flinch = (ui->anim[i].hit_ev_tick > 0 &&
                            sim->tick >= ui->anim[i].hit_ev_tick &&
                            (sim->tick - ui->anim[i].hit_ev_tick) < 12u);
          swat3_anim_select_clips(sim->anim_cat, cls_idx, n,
                                  npc_gun ? npc_gun->key : NULL,
                                  ui->anim[i].moving, ui->anim[i].fast_moving,
                                  kind == SWAT3_CHAR_CUFF, ui->anim[i].comply_done,
                                  hit_flinch, show_weapon, &sel);
          if (cuff_restarted || ui->anim[i].cls_idx != cls_idx ||
              !ui_ieq(ui->anim[i].clip_name, sel.base_clip)) {
            ui->anim[i].death_bones = 0;
            memcpy(ui->anim[i].prev_clip_name, ui->anim[i].clip_name,
                   sizeof ui->anim[i].prev_clip_name);
            ui->anim[i].prev_clip_name[sizeof ui->anim[i].prev_clip_name - 1] = '\0';
            ui->anim[i].prev_clip_started = ui->anim[i].clip_started;
            ui->anim[i].prev_clip_loop = ui->anim[i].clip_loop;
            ui->anim[i].cls_idx = cls_idx;
            memcpy(ui->anim[i].clip_name, sel.base_clip,
                   sizeof ui->anim[i].clip_name);
            ui->anim[i].clip_name[sizeof ui->anim[i].clip_name - 1] = '\0';
            ui->anim[i].clip_started = sim->tick;
            ui->anim[i].clip_loop = sel.base_loop;
          }
          use_upper_clip = sel.upper_clip[0] && kind != SWAT3_CHAR_DIE;
          if (use_upper_clip) {
            if (!ui_ieq(ui->anim[i].upper_clip_name, sel.upper_clip)) {
              memcpy(ui->anim[i].upper_clip_name, sel.upper_clip,
                     sizeof ui->anim[i].upper_clip_name);
              ui->anim[i].upper_clip_name[sizeof ui->anim[i].upper_clip_name - 1] = '\0';
              ui->anim[i].upper_started = sim->tick;
            }
          } else {
            ui->anim[i].upper_clip_name[0] = '\0';
          }
        }
        /* Preserve clip timing across culling and capture a death pose once. */
        if (!npc_vis && (kind != SWAT3_CHAR_DIE || ui->anim[i].death_bones == gm->nbones ||
                         ui->anim[i].death_bones == UINT_MAX))
          continue;
        uint64_t skin_start = draw_profile.active ? SDL_GetPerformanceCounter() : 0;
        swat3_gsm_bind_pose(gm,pose);
        if (cls_idx >= 0) {
          double secs = (cont_tick > (double)ui->anim[i].clip_started
                         ? (cont_tick - (double)ui->anim[i].clip_started)
                         : 0.0) / SWAT3_TICK_RATE_HZ;
          const struct swat3_gsa *cur = sel.base_clip[0]
              ? swat3_anim_get_gsa(sim->anim_cat, sel.base_clip, (uint16_t)gm->nbones)
              : NULL;
          animated = cur ? (swat3_gsa_sample(cur, gm, secs, sel.base_loop, pose) == 0) : 0;
          if (animated)
            used_crouch_clip = (int)sel.base_is_crouch;
          if (animated && kind != SWAT3_CHAR_DIE && ui->anim[i].prev_clip_name[0]) {
            float duration = swat3_anim_transition_time(sim->anim_cat, cls_idx,
                                                          ui->anim[i].prev_clip_name,
                                                          sel.base_clip);
            if (duration > 0.f && secs < duration) {
              const struct swat3_gsa *old = swat3_anim_get_gsa(sim->anim_cat,
                                                               ui->anim[i].prev_clip_name,
                                                               (uint16_t)gm->nbones);
              if (old) {
                struct swat3_bone_pose from[SWAT3_MAX_BONES];
                swat3_gsm_bind_pose(gm, from);
                double at = (double)(ui->anim[i].clip_started -
                                     ui->anim[i].prev_clip_started) / SWAT3_TICK_RATE_HZ;
                if (!swat3_gsa_sample(old, gm, at, ui->anim[i].prev_clip_loop, from))
                  blend_pose(pose, from, gm->nbones, (float)(secs / duration));
              }
            }
          }
          if (kind == SWAT3_CHAR_DIE && !animated && ui->anim[i].death_bones == gm->nbones) {
            memcpy(pose, ui->anim[i].death_pose, gm->nbones * sizeof *pose);
            animated = 1;
          }
          if (!animated && kind != SWAT3_CHAR_DIE) {
            double fallback_secs = (cont_tick > (double)ui->anim[i].started
                                    ? (cont_tick - (double)ui->anim[i].started)
                                    : 0.0) / SWAT3_TICK_RATE_HZ;
            const struct swat3_gsa *fb = &sim->character_anims[anim_role][kind];
            animated = swat3_gsa_sample(fb, gm, fallback_secs,
                                        kind == SWAT3_CHAR_IDLE || kind == SWAT3_CHAR_WALK ||
                                        kind == SWAT3_CHAR_SECURED, pose) == 0;
          }
          if (use_upper_clip) {
            const struct swat3_gsa *up = swat3_anim_get_gsa(sim->anim_cat, sel.upper_clip,
                                                            (uint16_t)gm->nbones);
            if (up && up->fps) {
              double aim_frac = (up->nframes >= 3)
                              ? fmin(1.0, fmax(0.0, 0.5 + (double)n_interp.pitch_rad / 2.4))
                              : fmin(1.0, fabs((double)n_interp.pitch_rad) / 1.2);
              double ut = sel.upper_is_aim
                        ? aim_frac * (up->nframes - 1) / up->fps
                        : ((cont_tick > (double)ui->anim[i].upper_started
                            ? (cont_tick - (double)ui->anim[i].upper_started)
                            : 0.0) / SWAT3_TICK_RATE_HZ);
              animated |= swat3_gsa_sample(up, gm, ut, 0, pose) == 0;
            }
          }
        } else {
          double secs = (cont_tick > (double)ui->anim[i].started
                         ? (cont_tick - (double)ui->anim[i].started)
                         : 0.0) / SWAT3_TICK_RATE_HZ;
          const struct swat3_gsa *a = &sim->character_anims[anim_role][kind];
          animated=swat3_gsa_sample(a,gm,secs,kind==SWAT3_CHAR_IDLE||kind==SWAT3_CHAR_WALK||
                                                  kind==SWAT3_CHAR_SECURED,pose)==0;
          int previous=ui->anim[i].previous_kind;
          if (animated && kind!=SWAT3_CHAR_DIE && previous>=0 && previous<SWAT3_CHAR_ANIM_COUNT) {
            float duration=sim->character_transitions[anim_role][previous][kind];
            if (duration>0 && secs<duration) {
              struct swat3_bone_pose from[SWAT3_MAX_BONES];
              swat3_gsm_bind_pose(gm,from);
              double at=(double)(ui->anim[i].started-ui->anim[i].previous_started)/SWAT3_TICK_RATE_HZ;
              const struct swat3_gsa *old=&sim->character_anims[anim_role][previous];
              if (!swat3_gsa_sample(old,gm,at,previous==SWAT3_CHAR_IDLE||previous==SWAT3_CHAR_WALK||
                                                     previous==SWAT3_CHAR_SECURED,from))
                blend_pose(pose,from,gm->nbones,(float)(secs/duration));
            }
          }
          if(kind==SWAT3_CHAR_DIE&&!animated&&ui->anim[i].death_bones==gm->nbones) {
            memcpy(pose,ui->anim[i].death_pose,gm->nbones*sizeof *pose);
            animated=1;
          }
          if((kind==SWAT3_CHAR_IDLE||kind==SWAT3_CHAR_WALK)&&show_weapon) {
            a=&sim->character_anims[anim_role][n_interp.pitch_rad>=0?SWAT3_CHAR_AIM_HIGH:SWAT3_CHAR_AIM_LOW];
            if(a->fps) {
              double aim_frac = (a->nframes >= 3)
                              ? fmin(1.0, fmax(0.0, 0.5 + (double)n_interp.pitch_rad / 2.4))
                              : fmin(1.0, fabs((double)n_interp.pitch_rad) / 1.2);
              double aim = aim_frac * (a->nframes - 1) / a->fps;
              animated|=swat3_gsa_sample(a,gm,aim,0,pose)==0;
            }
          }
        }
        if (!npc_vis) {
          if (animated)
            memcpy(ui->anim[i].death_pose, pose, gm->nbones * sizeof *pose);
          if (draw_profile.active) draw_profile.skin += SDL_GetPerformanceCounter() - skin_start;
          /* A missing clip can be retried by the visible path. */
          ui->anim[i].death_bones = animated ? gm->nbones : UINT_MAX;
          continue;
        }
        if (!gpu_batch_npcs) animated=animated&&swat3_gsm_skin(gm,pose,vertices,8192)==0;
        if (draw_profile.active) draw_profile.skin += SDL_GetPerformanceCounter() - skin_start;
        if(animated) {
          posed.pos=vertices;
          if(kind==SWAT3_CHAR_DIE) {
            memcpy(ui->anim[i].death_pose,pose,gm->nbones*sizeof *pose);
            ui->anim[i].death_bones=gm->nbones;
          }
        }
      }
      if (!npc_vis)
        continue;
      /* With no usable death frame, lay the fallback mesh on the ground.
       * Never pass a standing bind pose to the corpse renderer. */
      if(kind==SWAT3_CHAR_DIE&&!animated && !gpu_batch_npcs) {
        if(!gm->pos||gm->npos>8192)continue;
        for(uint32_t j=0;j<gm->npos;j++) {
          vertices[j]=gm->pos[j];
          vertices[j].y=gm->bmin.y+gm->pos[j].z-gm->bmin.z;
          vertices[j].z=(gm->bmin.z+gm->bmax.z)*.5f+gm->pos[j].y-gm->bmin.y;
        }
        posed.pos=vertices;
      }
      const int fallback_low = !animated && (n->state == SWAT3_NPC_SURRENDERING || n->state == SWAT3_NPC_CUFFED);
      const float sy = (n->crouched && !used_crouch_clip) ? 0.65f : (fallback_low ? 0.62f : 1.f);
      if (ctx->cache_mirror_poses) {
        free(ui->anim[i].mirror_vertices);
        ui->anim[i].mirror_vertices = NULL;
        ui->anim[i].skinned = posed;
        ui->anim[i].mirror_scale = sy;
        if (posed.pos == vertices) {
          const size_t bytes = (size_t)posed.npos * sizeof *vertices;
          struct swat3_vec3 *copy = bytes ? malloc(bytes) : NULL;
          if (copy)
            memcpy(copy, vertices, bytes);
          ui->anim[i].mirror_vertices = copy;
          ui->anim[i].skinned.pos = copy;
        }
      }
      if (gpu_batch_npcs) {
        struct swat3_gpu_gsm_item *batch_item = &npc_batch[nnpc_batch++];
        memset(batch_item, 0, sizeof *batch_item);
        batch_item->gsm = gm; batch_item->foot_pos = n_interp.pos;
        batch_item->yaw_rad = n_interp.yaw_rad; batch_item->scale_y = sy;
        batch_item->tint_rgba = tint; batch_item->actor_light = ncam.actor_light;
        for (uint32_t m = 0; m < gm->ntex && m < 64; ++m) {
          if (!gm->tex_names[m][0]) continue;
          char scratch[128];
          const char *name = resolve_npc_tex_cb(gm->tex_names[m], scratch, sizeof scratch, &ntx);
          if (!name || !*name) name = gm->tex_names[m];
          batch_item->mat_tex[m] = swat3_tex_cache_get(tc, name, 0);
        }
        batch_item->is_corpse_fallback = (kind == SWAT3_CHAR_DIE && !animated);
        const struct swat3_gsm *item = swat3_sim_weapon_mesh(sim, weapon);
        if (show_weapon && item && npc_gun && gm->bones &&
            (kind == SWAT3_CHAR_IDLE || kind == SWAT3_CHAR_WALK)) {
          if (!animated) swat3_gsm_bind_pose(gm, pose);
          batch_item->attach_item = item;
          snprintf(batch_item->attach_grip, sizeof batch_item->attach_grip, "Grip%d",
                   sim->has_shared_equipment ? 0 : npc_gun->grip);
          batch_item->attach_preinverted = !sim->has_shared_equipment;
          for (uint32_t m = 0; m < item->ntex && m < 64; ++m)
            if (item->tex_names[m][0])
              batch_item->attach_tex[m] = swat3_tex_cache_get(tc, item->tex_names[m], 0);
        }
        if (animated || batch_item->attach_item) {
          memcpy(npc_poses[i], pose, gm->nbones * sizeof *pose);
          batch_item->pose_gsm = gm; batch_item->pose = npc_poses[i];
          batch_item->pose_nbones = gm->nbones;
        }
        continue;
      }
      uint64_t draw_start = draw_profile.active ? SDL_GetPerformanceCounter() : 0;
      swat3_canvas_draw_gsm_world_skinned(c,&ncam,&posed,n_interp.pos,n_interp.yaw_rad,sy,tint,tc,
                                          resolve_npc_tex_cb,&ntx);
      if (draw_profile.active) draw_profile.draw_gsm += SDL_GetPerformanceCounter() - draw_start;
      /* Match the weapon's authored grip to the evaluated hand gripper.
       * Keep the character's origin/bounds: recentering the item would undo
       * the attachment. No weapon or pose state is written to the sim. */
      const struct swat3_gsm *item = swat3_sim_weapon_mesh(sim, weapon);
      if (show_weapon && item && npc_gun && gm->bones &&
          (kind == SWAT3_CHAR_IDLE || kind == SWAT3_CHAR_WALK)) {
        if (!animated) {
          swat3_gsm_bind_pose(gm,pose);
        }
        char grip[16];
        snprintf(grip, sizeof grip, "Grip%d", sim->has_shared_equipment ? 0 : npc_gun->grip);
        int attached_ok = sim->has_shared_equipment
          ? !swat3_gsm_attach(gm,pose,item,grip,vertices,8192)
          : !swat3_gsm_attach_preinverted(gm,pose,item,grip,vertices,8192);
        if (attached_ok) {
          struct swat3_gsm attached = *item;
          attached.pos = vertices; attached.bmin = gm->bmin; attached.bmax = gm->bmax;
          draw_start = draw_profile.active ? SDL_GetPerformanceCounter() : 0;
          swat3_canvas_draw_gsm_world(c,&ncam,&attached,n_interp.pos,n_interp.yaw_rad,sy,tint,tc);
          if (draw_profile.active) draw_profile.draw_gsm += SDL_GetPerformanceCounter() - draw_start;
        }
      }
    } else if (npc_vis) {
      if (c->gpu_queue_only) {
        ctx->placeholders[ctx->nplaceholders].index = i;
        ctx->placeholders[ctx->nplaceholders++].pos = n_interp.pos;
      } else {
        draw_placeholder_actor(c, &ncam, &n_interp);
      }
    }
  }
  if (ns4_jobs > 0) {
    if (s4_pose_pool_reserve(ns4_jobs) == 0) {
      struct s4_npc_pose_ctx pctx = {
        s4_jobs, s4_pose_pool.posed_pts, s4_pose_pool.helm_pts,
        s4_pose_pool.wpn_pts, (unsigned)ns4_jobs
      };
      if (ns4_jobs > 4)
        swat3_raster_parallel_for(4u, s4_npc_pose_ranges, &pctx);
      else if (ns4_jobs >= 2)
        swat3_raster_parallel_for((unsigned)ns4_jobs, s4_npc_pose_worker, &pctx);
      else
        s4_npc_pose_worker(0, 1, &pctx);
      for (size_t k = 0; k < ns4_jobs; k++)
        s4_draw_npc_pose_job(c, tc, &s4_jobs[k]);
    } else {
      for (size_t k = 0; k < ns4_jobs; k++)
        s4_pose_draw_npc_serial(c, tc, &s4_jobs[k]);
    }
  }
  if (nnpc_batch) {
    uint64_t start = draw_profile.active ? SDL_GetPerformanceCounter() : 0;
    swat3_canvas_draw_gsm_world_batch(c, ctx->basis, npc_batch, nnpc_batch);
    if (draw_profile.active) {
      uint64_t elapsed = SDL_GetPerformanceCounter() - start;
      draw_profile.skin += elapsed; draw_profile.draw_gsm += elapsed;
    }
  }
  ctx->npc_tris += world_profile_count(ctx) - profile_start;
  ui->anim_valid=1;ui->anim_tick=sim->tick;ui->anim_mission=sim->current_mission;
  ui->anim_command_generation=sim->command_generation;
  for(size_t i=0;i<sim->nnpcs && i<SWAT3_MAX_NPCS;i++)ui->anim[i].last_state=sim->npcs[i].state;
  profile_start = world_profile_count(ctx);
  draw_lit_actor_meshes_basis(c, ctx->basis, sim, tc, vis_tiles, actor_cols, actor_rows);
  ctx->lit_tris += world_profile_count(ctx) - profile_start;

  for (size_t d = 0; d < sim->ndrops; d++) {
    if (!sim->drops[d].active || sim->drops[d].secured)
      continue;
    struct swat3_camera dcam = cam;
    if (sim->loaded == 1 && !cam.disable_lightmaps) {
      swat3_scn_sample_actor_light_cached(tc, &sim->scn, sim->scene_generation,
                                          sim->drops[d].pos, 0,
                                          &dcam.actor_light);
      world_actor_shadow(ctx, &dcam.actor_light, sim->drops[d].pos, 11.5f, 7.5f, 0.85f);
    }
    if (s4_vis) {
      const struct swat3_weapon *dgun = swat3_weapon_get(&sim->weapons, sim->drops[d].wpn);
      const struct swat3_gsm *s4_drop = swat3_tex_cache_get_swat4_3p_weapon_gsm(
          tc, (dgun && dgun->key[0]) ? dgun->key : "ak47");
      struct swat3_vec3 drop_pts[4096];
      struct swat3_gsm drop_gsm;
      if (s4_drop && swat4_ukx_transform_floor_drop(s4_drop, drop_pts, 4096u, &drop_gsm) == 0) {
        swat3_canvas_draw_gsm_world(c, &dcam, &drop_gsm, sim->drops[d].pos,
                                    0.5f + (float)d * 0.7f, 1.0f, 0xe0e0e0ffu, tc);
        continue;
      }
    }
    const struct swat3_gsm *item = swat3_sim_weapon_mesh(sim, sim->drops[d].wpn);
    if (item) {
      struct swat3_gsm display;
      struct swat3_vec3 vertices[SHARED_GEAR_VERTICES];
      if (sim->has_shared_equipment && !gear_upright(item, &display, vertices))
        item = &display;
      swat3_canvas_draw_gsm_world(c, &dcam, item, sim->drops[d].pos, .5f, .6f, 0xd0d0d0ffu, tc);
    }
  }
}

static void in_flight_world_actors(void *ud)
{
  struct world_actor_ctx *ctx = ud;
  uint64_t timing_start = draw_profile.active ? SDL_GetPerformanceCounter() : 0;
  ctx->ran = 1;
  ctx->c->gpu_queue_only = 1;
  draw_world_actors(ctx, NULL, 0, 0);
  uint64_t profile_start = world_profile_count(ctx);
  if (ctx->direct_gpu) {
    queue_gpu_mirrors(ctx->c->gpu_world, ctx->sim, ctx->basis);
    swat3_canvas_draw_scn_translucent(ctx->c, ctx->cam, &ctx->sim->scn,
                                      ctx->draw_xfms, ctx->sim->scn.nsubmodels, ctx->tc);
    ctx->trans_tris += world_profile_count(ctx) - profile_start;
    profile_start = world_profile_count(ctx);
    draw_world_utility_fx(ctx->sim, ctx->settings, ctx->cam, ctx->c, ctx->tc,
                          ctx->draw_xfms, ctx->sim->scn.nsubmodels, ctx->t);
    if (ctx->map)
      swat3_canvas_draw_scene_sprites(ctx->c, ctx->cam, &ctx->sim->scn, ctx->map,
                                    ctx->sim->scene_generation, ctx->sim->tick,
                                    ctx->sprite_states, ctx->tc);
    ctx->fx_tris += world_profile_count(ctx) - profile_start;
  }
  profile_start = world_profile_count(ctx);
  if (ctx->direct_gpu && !ctx->local_dead) {
    const struct swat3_player *p = ctx->view_player;
    const struct swat3_weapon *gun = ctx->view_gun;
    struct swat3_actor_light light = {0};
    if (!ctx->cam->disable_lightmaps)
      swat3_scn_sample_actor_light_cached(ctx->tc, &ctx->sim->scn,
                                          ctx->sim->scene_generation, p->pos, 0, &light);

    float bx = sinf(p->walk_phase) * 0.35f;
    float by_walk = -fabsf(cosf(p->walk_phase)) * 0.25f;
    float by_bob = by_walk - (p->kit.reload_ticks > 0 ? 3.5f : 0.0f);
    const struct swat4_ukx_mesh *s4_wpn = ctx->s4_vis
        ? swat3_tex_cache_get_swat4_weapon_ukx(ctx->tc, gun->key) : NULL;
    if (s4_wpn && s4_wpn->gsm.ntris > 0) {
      const struct swat4_ukx_mesh *s4_fp_hand = swat3_tex_cache_get_swat4_fp_hand_ukx(ctx->tc);
      const struct swat4_ukx_anim_set *s4_fp_anims = swat3_tex_cache_get_swat4_fp_hand_anims(ctx->tc);
      int fp_drawn = 0;
      if (s4_fp_hand && s4_fp_anims && s4_fp_hand->npoints > 0u && s4_wpn->npoints > 0u) {
        struct swat3_vec3 *fp_pts = malloc((s4_fp_hand->npoints + s4_wpn->npoints) * sizeof *fp_pts);
        if (fp_pts) {
          struct swat3_gsm hand_gsm, wpn_gsm;
          struct swat3_vec3 muzzle_cam;
          float time_sec = (float)(((double)ctx->sim->tick +
                                   (double)(ctx->have_interp ? ctx->t : 0.f)) /
                                   (double)SWAT3_TICK_RATE_HZ);
          if (swat4_ukx_pose_fp_viewmodel(
                  s4_fp_hand, s4_fp_anims, s4_wpn, gun->key, time_sec, bx, by_walk,
                  p->kit.recoil, p->kit.reload_ticks > 0, p->kit.muzzle_flash_ticks > 0,
                  fp_pts, s4_fp_hand->npoints, &hand_gsm,
                  fp_pts + s4_fp_hand->npoints, s4_wpn->npoints, &wpn_gsm, &muzzle_cam) == 0) {
            swat3_canvas_draw_swat4_viewmodel_lit(
                ctx->c, ctx->cam, &hand_gsm, &wpn_gsm, muzzle_cam,
                p->kit.muzzle_flash_ticks > 0 ? gun->flash_mul : 0.f,
                &light, ctx->cam->flashlight_on, ctx->tc);
            fp_drawn = 1;
          }
          free(fp_pts);
        }
      }
      if (!fp_drawn) {
        swat3_canvas_draw_gsm_viewmodel_lit(
            ctx->c, &s4_wpn->gsm, bx, by_bob, p->kit.recoil / 5.f,
            0.0f, (struct swat3_vec3){0},
            p->kit.muzzle_flash_ticks > 0 ? gun->flash_mul : 0.f,
            &light, ctx->cam->flashlight_on, ctx->tc);
      }
    } else {
      const struct swat3_gsm *vm = swat3_sim_weapon_mesh(ctx->sim, ctx->view_weapon);
      if (vm) {
        swat3_canvas_draw_gsm_viewmodel_lit(
            ctx->c, vm, bx, by_bob, p->kit.recoil / 5.f,
            ctx->sim->has_shared_equipment ? 0 : gun->length,
            ctx->sim->has_shared_equipment ? (struct swat3_vec3){0} : gun->render_offset,
            p->kit.muzzle_flash_ticks > 0 ? gun->flash_mul : 0.f,
            &light, ctx->cam->flashlight_on, ctx->tc);
      }
    }
  }
  ctx->vm_tris += world_profile_count(ctx) - profile_start;
  ctx->c->gpu_queue_only = 0;
  if (!ctx->c->gpu_dynamic_active) {
    swat3_gpu_world_begin_dynamic(ctx->c->gpu_world);
    ctx->ran = 0;
  }
  if (draw_profile.active) draw_profile.actors += SDL_GetPerformanceCounter() - timing_start;
}

static void draw_deferred_world_actors(const struct world_actor_ctx *ctx)
{
  for (unsigned i = 0; i < ctx->nshadows; i++) {
    const struct deferred_shadow *s = &ctx->shadows[i];
    draw_actor_floor_shadow(ctx->c, ctx->cam, &s->light, s->pos, s->rx, s->rz, s->strength);
  }
  for (unsigned i = 0; i < ctx->nragdolls; i++) {
    const struct deferred_ragdoll *d = &ctx->ragdolls[i];
    const struct swat3_ragdoll *rg = swat3_physics_fx_find_ragdoll(ctx->sim->physics_fx, (int)d->index);
    const struct swat3_gsm *gm = swat3_sim_npc_mesh(ctx->sim, &ctx->sim->npcs[d->index]);
    struct swat3_camera cam = *ctx->cam;
    cam.actor_light = d->light;
    draw_world_ragdoll(ctx, &cam, gm, rg, d->index, d->officer_slot, d->tint);
  }
  for (unsigned i = 0; i < ctx->nplaceholders; i++) {
    struct swat3_npc npc = ctx->sim->npcs[ctx->placeholders[i].index];
    npc.pos = ctx->placeholders[i].pos;
    draw_placeholder_actor(ctx->c, ctx->cam, &npc);
  }
}

static void draw_world_marker(struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                              struct swat3_vec3 world_pos, uint32_t color, const char *label)
{
  const struct swat3_vec3 delta = {world_pos.x - cb->pos.x, world_pos.y + 28.f - cb->pos.y,
                                   world_pos.z - cb->pos.z};
  const float dist_in = sqrtf(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
  if (!isfinite(dist_in) || c->w <= 16u || c->h <= 24u)
    return;

  const float depth = delta.x * cb->fwd.x + delta.y * cb->fwd.y + delta.z * cb->fwd.z;
  const float half_w = 0.5f * (float)c->w, half_h = 0.5f * (float)c->h;
  const float span_x = half_w - 8.f, span_y = half_h - 8.f;
  const float dx = (delta.x * cb->right.x + delta.y * cb->right.y + delta.z * cb->right.z) *
                   (cb->focal_x * half_w / cb->half_w);
  const float dy = -(delta.x * cb->up.x + delta.y * cb->up.y + delta.z * cb->up.z) *
                   (cb->focal_y * half_h / cb->half_h);
  /* Intersect the screen-space direction with the inset viewport. */
  const float edge = fmaxf(fabsf(dx) / span_x, fabsf(dy) / span_y);
  const float scale = fmaxf(depth, edge);
  int x = (int)lroundf(half_w), y = (int)lroundf(half_h);
  if (scale > 0.f) {
    x = (int)lroundf(half_w + dx / scale);
    y = (int)lroundf(half_h + dy / scale);
  } else {
    y = (int)c->h - 8;
  }

  char tag[32];
  snprintf(tag, sizeof tag, "[%s %.0fm]", label, dist_in * 0.0254f);
  const int tag_w = (int)strlen(tag) * 8 + 4;
  const int tag_x = SDL_max(2, SDL_min(x - tag_w / 2, (int)c->w - tag_w - 2));
  const int tag_y = y + 18 <= (int)c->h ? y + 6 : y - 18;
  swat3_canvas_fill_rect(c, x - 4, y - 4, 9, 9, 0x080c10ffu);
  swat3_canvas_fill_rect(c, x - 2, y - 2, 5, 5, color);
  swat3_canvas_fill_rect(c, tag_x, tag_y, tag_w, 12, 0x080c10eeu);
  swat3_canvas_draw_text(c, tag_x + 2, tag_y + 2, 1, color, tag);
}

static void draw_swat4_mp_objective_markers(struct swat3_canvas *c,
                                            const struct swat3_camera_basis *cb,
                                            const struct swat3_sim *sim, int local_slot)
{
  const struct swat4_mp_obj_state *obj = &sim->mp.obj;
  const uint8_t local_team = (local_slot >= 0 && local_slot < (int)sim->mp.active_slots)
                           ? sim->mp.slots[local_slot].team : 0u;
  switch (sim->mp.gamemode) {
  case SWAT3_SIM_MP_RAPID_DEPLOYMENT: {
    static const char *const labels[] = {"B1", "B2", "B3", "B4", "B5"};
    for (unsigned b = 0; b < obj->nbombs && b < sizeof labels / sizeof labels[0]; b++) {
      if (!(obj->bomb_defused_mask & (1u << b)))
        draw_world_marker(c, cb, obj->bomb_pos[b], 0xff6b6bffu, labels[b]);
    }
    break;
  }
  case SWAT3_SIM_MP_VIP_ESCORT:
    draw_world_marker(c, cb, obj->goal_pos, 0x6fcf97ffu, "EXIT");
    if (local_team == 0u && obj->vip_slot != (uint8_t)local_slot &&
        obj->vip_slot < sim->mp.active_slots) {
      const int npc = officer_npc_for_slot(sim, obj->vip_slot);
      if (obj->vip_slot == 0u)
        draw_world_marker(c, cb, sim->player.pos, 0xf2c94cffu, "VIP");
      else if (npc >= 0)
        draw_world_marker(c, cb, sim->npcs[npc].pos, 0xf2c94cffu, "VIP");
    }
    break;
  case SWAT3_SIM_MP_SMASH_AND_GRAB:
    draw_world_marker(c, cb, obj->goal_pos, 0x6fcf97ffu, "EXIT");
    if (obj->case_carrier == 0xffu ||
        (local_team == 1u && obj->case_carrier != (uint8_t)local_slot))
      draw_world_marker(c, cb, obj->case_pos, 0xf2c94cffu, "CASE");
    break;
  default:
    break;
  }
}

static void render_in_game(struct swat3_ui *ui, const struct swat3_sim *sim,
                           const struct swat3_settings *settings,
                           struct swat3_canvas *output, struct swat3_canvas *world,
                           struct swat3_tex_cache *tc,
                           const struct swat3_scene_sprite_state *sprite_states,
                           double alpha)
{
  output->world_gl_tex = 0;
  if (!sim) {
    ui->hud_cache_valid = 0;
    ui->hud_band_mask_valid = 0;
    output->hud_unchanged = 0;
    swat3_canvas_clear(output, 0x101820ffu);
    return;
  }
  if (alpha < 0.0) alpha = 0.0;
  else if (alpha > 1.0) alpha = 1.0;
  const int have_interp = ui->interp.valid && sim->loaded == 1 &&
                          ui->interp.mission == sim->current_mission &&
                          ui->interp.scene_generation == sim->scene_generation &&
                          ui->interp.capture_tick + 1u == sim->tick &&
                          alpha < 1.0;
  const float t = have_interp ? (float)alpha : 1.0f;
  const float sub_back = have_interp ? (1.0f - t) : 0.0f;
  const double cont_tick = (double)sim->tick - (double)sub_back;

  struct swat3_canvas *c = world ? world : output;
  const char *map = sim->loaded == 1 && sim->current_mission < sim->nmissions
                     ? sim->missions[sim->current_mission].map_name : NULL;
  if (map)
    swat3_tex_cache_use_map(tc, map);

  struct swat3_player ip_player = sim->player;
  float player_eye_h = sim->player.crouched ? 38.0f : 60.0f;
  if (have_interp && interp_within_reach(ui->interp.player_pos, sim->player.pos)) {
    ip_player.pos = interp_v3(ui->interp.player_pos, sim->player.pos, t);
    ip_player.yaw_rad = interp_angle(ui->interp.player_yaw, sim->player.yaw_rad, t);
    ip_player.pitch_rad = interp_f(ui->interp.player_pitch, sim->player.pitch_rad, t);
    ip_player.lean = interp_f(ui->interp.player_lean, sim->player.lean, t);
    ip_player.walk_phase = interp_angle(ui->interp.player_walk_phase, sim->player.walk_phase, t);
    ip_player.kit.recoil = interp_f(ui->interp.player_recoil, sim->player.kit.recoil, t);
    player_eye_h = interp_f(ui->interp.player_crouched ? 38.0f : 60.0f, player_eye_h, t);
  }

  const int self_npc_idx = game_view_officer(ui, sim);
  struct swat3_player local = ip_player;
  float local_eye_h = player_eye_h;
  if (self_npc_idx < 0 && sim->player.health > 0 &&
      (ui->look_preview_yaw != 0.0f || ui->look_preview_pitch != 0.0f)) {
    local.yaw_rad += ui->look_preview_yaw;
    local.pitch_rad = clamp_look_pitch(local.pitch_rad + ui->look_preview_pitch);
  }
  if (self_npc_idx >= 0) {
    const struct swat3_npc *me = &sim->npcs[self_npc_idx];
    local.pos = me->pos;
    local.yaw_rad = me->yaw_rad;
    local.pitch_rad = me->pitch_rad;
    local.lean = me->lean;
    local.health = me->health;
    local.kit = me->kit;
    local.flashlight_on = me->flashlight_on;
    local.walk_phase = 0.f;
    local_eye_h = me->crouched ? 38.0f : 58.0f;
    if (have_interp && (size_t)self_npc_idx < SWAT3_MAX_NPCS &&
        ui->interp.npcs[self_npc_idx].active &&
        interp_within_reach(ui->interp.npcs[self_npc_idx].pos, me->pos)) {
      local.pos = interp_v3(ui->interp.npcs[self_npc_idx].pos, me->pos, t);
      local.yaw_rad = interp_angle(ui->interp.npcs[self_npc_idx].yaw_rad, me->yaw_rad, t);
      local.pitch_rad = interp_f(ui->interp.npcs[self_npc_idx].pitch_rad, me->pitch_rad, t);
      local.lean = interp_f(ui->interp.npcs[self_npc_idx].lean, me->lean, t);
      local.kit.recoil = interp_f(ui->interp.npcs[self_npc_idx].recoil, me->kit.recoil, t);
      local_eye_h = interp_f(ui->interp.npcs[self_npc_idx].crouched ? 38.0f : 58.0f, local_eye_h, t);
    }
  }
  if (!swat3_weapon_get(&sim->weapons, local.kit.active_wpn))
    local.kit.active_wpn = sim->weapons.primary;
  swat3_weapon_id w = local.kit.active_wpn;
  const struct swat3_weapon *gun = &sim->weapons.defs[w];
  struct swat3_camera cam;
  resolve_camera_from_view(sim, local.pos, local_eye_h, local.yaw_rad, local.pitch_rad,
                           local.lean, &local.kit, local.flashlight_on, &cam);
  cam.no_flash_shadow = (uint8_t)(settings && !settings->flashlight_shadows);
  cam.dlight_shadows = (uint8_t)(settings ? (settings->dlight_shadows < 0 ? 0 :
                                           settings->dlight_shadows > 2 ? 2 : settings->dlight_shadows) : 0);

  const int reset_anim_early = !ui->anim_valid || ui->anim_mission != sim->current_mission || sim->tick < ui->anim_tick;
  const int local_dead = (sim->loaded == 1 && local.health <= 0);
  if (reset_anim_early || !local_dead) {
    ui->death_cam_active = 0;
    memset(&ui->death_cam_s4_blend, 0, sizeof ui->death_cam_s4_blend);
  } else if (!ui->death_cam_active) {
    ui->death_cam_active = 1;
    ui->death_cam_start_tick = sim->tick;
    ui->death_cam_start_yaw = local.yaw_rad;
    ui->death_cam_was_crouched = (self_npc_idx >= 0 ? sim->npcs[self_npc_idx].crouched : (uint8_t)(sim->player.crouched ? 1u : 0u));
    ui->death_cam_hit_dir = 0u;
    ui->death_cam_killer_valid = 0u;
    int nearest_idx = -1;
    float nearest_dist2 = 1e30f;
    for (size_t i = 0; i < sim->nnpcs; i++) {
      const struct swat3_npc *n = &sim->npcs[i];
      if (n->active && n->role == SWAT3_ROLE_SUSPECT && n->state != SWAT3_NPC_INCAPACITATED) {
        float dx = n->pos.x - local.pos.x, dy = n->pos.y - local.pos.y, dz = n->pos.z - local.pos.z;
        float dist2 = dx * dx + dy * dy + dz * dz;
        if (dist2 < nearest_dist2) {
          nearest_dist2 = dist2;
          nearest_idx = (int)i;
        }
      }
    }
    if (nearest_idx >= 0) {
      ui->death_cam_killer_valid = 1u;
      ui->death_cam_killer_pos = sim->npcs[nearest_idx].pos;
    }
  }

  if (local_dead && ui->death_cam_active) {
    float elapsed = (float)fmax(0.0, (cont_tick - (double)ui->death_cam_start_tick) / (double)SWAT3_TICK_RATE_HZ);
    float a = fminf(1.0f, elapsed / 2.0f);
    float u = a * a * (3.0f - 2.0f * a);
    float dist = 54.0f + (190.0f - 54.0f) * u;
    float start_yaw = ui->death_cam_start_yaw + 3.14159265f;
    float end_yaw = ui->death_cam_killer_valid
        ? atan2f(ui->death_cam_killer_pos.z - local.pos.z, ui->death_cam_killer_pos.x - local.pos.x)
        : (start_yaw + 0.65f);
    float cyaw = interp_angle(start_yaw, end_yaw, u);
    float cpitch = -0.06f + (-0.4375f - (-0.06f)) * u;
    float ccp = cosf(cpitch), scp = sinf(cpitch);
    struct swat3_vec3 anchor = { local.pos.x, local.pos.y + 12.0f, local.pos.z };
    struct swat3_vec3 desired_cam = {
      anchor.x - cosf(cyaw) * ccp * dist,
      anchor.y - scp * dist,
      anchor.z - sinf(cyaw) * ccp * dist
    };
    cam.pos = swat3_sim_trace_camera_boom(sim, anchor, desired_cam, 10.0f);
    if (cam.pos.y < local.pos.y + 10.0f) cam.pos.y = local.pos.y + 10.0f;
    cam.yaw_rad = cyaw; cam.pitch_rad = cpitch; cam.roll_rad = 0.0f; cam.fov_y_deg = 65.0f;
  }

  cam.disable_lightmaps = (settings && !settings->lightmaps) ? 1 : 0;
  cam.brightness = settings ? settings->brightness : 0;
  if (mission_has_atmospheric_fog(sim)) {
    cam.fog_enabled = 1;
    cam.fog_start = 420.f;
    cam.fog_end = 2600.f;
    cam.fog_r = 0.08f;
    cam.fog_g = 0.09f;
    cam.fog_b = 0.11f;
  }
  collect_world_dlights(sim, self_npc_idx, &local, gun, &cam);

  struct swat3_submodel_xfm xfms_stack[512];
  struct swat3_submodel_xfm *xfms_heap = NULL;
  const struct swat3_submodel_xfm *draw_xfms = sim->sub_xfms;
  int submodels_moving = 0;
  if (sim->sub_xfms && sim->scn.nsubmodels > 0) {
    const int world_xfms = sim->world_entities && sim->world_entities->count > 0;
    int doors_moved = 0;
    const size_t nd = !have_interp ? 0 :
        (sim->ndoors < ui->interp.ndoors ? sim->ndoors : (size_t)ui->interp.ndoors);
    for (size_t d = 0; d < nd; d++) {
      const struct swat3_door *dr = &sim->doors[d];
      if (!swat3_door_is_deleted(dr) && dr->submodel_idx >= 0 &&
          (uint32_t)dr->submodel_idx < sim->scn.nsubmodels &&
          fabsf(dr->open_deg - ui->interp.door_open_deg[d]) > 1e-4f) {
        doors_moved = 1;
        break;
      }
    }
    submodels_moving = doors_moved || world_xfms;
    if (submodels_moving) {
      struct swat3_submodel_xfm *dst = NULL;
      if (sim->scn.nsubmodels <= (sizeof xfms_stack / sizeof xfms_stack[0])) {
        dst = xfms_stack;
      } else {
        xfms_heap = malloc((size_t)sim->scn.nsubmodels * sizeof *xfms_heap);
        dst = xfms_heap;
      }
      if (dst) {
        memcpy(dst, sim->sub_xfms, (size_t)sim->scn.nsubmodels * sizeof *dst);
        for (size_t d = 0; d < nd; d++) {
          const struct swat3_door *dr = &sim->doors[d];
          if (swat3_door_is_deleted(dr) || dr->submodel_idx < 0 ||
              (uint32_t)dr->submodel_idx >= sim->scn.nsubmodels)
            continue;
          const float prev_deg = ui->interp.door_open_deg[d];
          if (fabsf(dr->open_deg - prev_deg) <= 1e-4f)
            continue;
          const float deg = interp_f(prev_deg, dr->open_deg, t);
          struct swat3_submodel_xfm *xfm = &dst[dr->submodel_idx];
          if ((dr->door_flags & SWAT3_DOOR_SLIDING) && fabsf(dr->max_deg) > 1.0f) {
            const float frac = deg / dr->max_deg;
            xfm->offset = (struct swat3_vec3){
              (dr->latch.x - dr->hinge.x) * frac,
              (dr->latch.y - dr->hinge.y) * frac,
              (dr->latch.z - dr->hinge.z) * frac
            };
          } else if (!(dr->door_flags & SWAT3_DOOR_SLIDING)) {
            xfm->yaw_deg = deg;
          }
        }
        if (world_xfms)
          swat3_world_entities_fill_submodel_xfms(sim->world_entities, dst,
                                                sim->scn.nsubmodels, t);
        draw_xfms = dst;
      }
    }
  }

  static int dyn_profile = -1;
  if (dyn_profile < 0) dyn_profile = getenv("SWAT3_DYN_PROFILE") != NULL;
  draw_profile.active = dyn_profile;
  const int s4_vis = is_swat4_visual(sim, tc);
  struct swat3_camera_basis cb;
  swat3_camera_basis_init(c, &cam, &cb);
  const int direct_gpu = c != output && output->hud_overlay_only && sim->loaded == 1 &&
      c->gpu_world && swat3_gpu_world_can_present_direct(c->gpu_world) &&
      c->gpu_dynamic_active && (!settings || settings->brightness == 0) &&
      queue_gpu_mirrors(NULL, sim, &cb);
  if (c->gpu_world) {
    swat3_gpu_world_set_skip_readback(c->gpu_world, direct_gpu);
    if (direct_gpu) swat3_gpu_world_set_clear_color(c->gpu_world, 0.10f, 0.15f, 0.21f);
  }
  struct world_actor_ctx actors = {
    .profile = 0,
    .c = c, .ui = ui, .sim = sim, .tc = tc, .cam = &cam, .basis = &cb,
    .player = &ip_player, .cont_tick = cont_tick, .t = t, .sub_back = sub_back,
    .have_interp = have_interp, .self_npc_idx = self_npc_idx, .local_dead = local_dead,
    .s4_vis = s4_vis, .direct_gpu = direct_gpu,
    .draw_xfms = draw_xfms, .settings = settings, .map = map, .sprite_states = sprite_states,
    .view_player = direct_gpu ? &ip_player : &local, .view_gun = gun, .view_weapon = w
  };
  if (c->gpu_world && c->gpu_dynamic_active)
    swat3_gpu_world_begin_dynamic(c->gpu_world);

  float actor_tiles[2048];
  unsigned actor_cols = 0, actor_rows = 0;
  if (sim->loaded == 1) {
    c->gpu_revision = sim->scene_generation;
    c->scene_tick = (have_interp && sim->tick > 0u) ? (sim->tick - 1u) : sim->tick;
    c->scene_flow_frac = have_interp ? t : 0.f;
    set_camera_sky(c, sim, cam.pos);
    static struct swat3_camera previous_cam;
    static const struct swat3_sim *previous_sim;
    static uint64_t previous_generation;
    static int previous_valid;
    const int view_moved = !previous_valid || previous_sim != sim ||
        previous_generation != sim->scene_generation ||
        previous_cam.pos.x != cam.pos.x || previous_cam.pos.y != cam.pos.y ||
        previous_cam.pos.z != cam.pos.z || previous_cam.yaw_rad != cam.yaw_rad ||
        previous_cam.pitch_rad != cam.pitch_rad || previous_cam.roll_rad != cam.roll_rad ||
        previous_cam.fov_y_deg != cam.fov_y_deg ||
        previous_cam.flashlight_on != cam.flashlight_on ||
        previous_cam.no_flash_shadow != cam.no_flash_shadow ||
        previous_cam.dlight_shadows != cam.dlight_shadows ||
        previous_cam.disable_lightmaps != cam.disable_lightmaps;
    previous_cam = cam;
    previous_sim = sim;
    previous_generation = sim->scene_generation;
    previous_valid = 1;
    const int overlap_actors = c->gpu_world && c->gpu_dynamic_active &&
                               (direct_gpu || view_moved || submodels_moving ||
                                (cam.dlight_shadows && cam.ndlights));
    const uint64_t world_renders = overlap_actors ? swat3_gpu_world_render_count(c->gpu_world) : 0;
    struct actor_light_prewarm prewarm = {
      ui, sim, tc, ip_player.pos, t, have_interp, self_npc_idx,
      self_npc_idx >= 0 || local_dead
    };
    void (*cpu_pass)(void *) = overlap_actors ? in_flight_world_actors :
                               (cam.disable_lightmaps ? NULL : prewarm_actor_lights);
    uint64_t submit_start = dyn_profile ? SDL_GetPerformanceCounter() : 0;
    uint64_t actors_before = draw_profile.actors;
    swat3_gpu_world_clear_mirrors(c->gpu_world);
    swat3_canvas_draw_scn_opaque_ex(
        c, &cam, &sim->scn,
        draw_xfms, sim->scn.nsubmodels, tc, cpu_pass,
        overlap_actors ? (void *)&actors : (void *)&prewarm);
    if (dyn_profile) draw_profile.submit += SDL_GetPerformanceCounter() - submit_start -
                                             (draw_profile.actors - actors_before);
    if (actors.ran && swat3_gpu_world_render_count(c->gpu_world) == world_renders) {
      /* The GPU failed after the callback. Draw the actors over the CPU world. */
      swat3_gpu_world_begin_dynamic(c->gpu_world);
      c->gpu_dynamic_active = 0;
      actors.ran = 0;
      actors.direct_gpu = 0;
    }
    if (c->gpu_world) swat3_gpu_world_set_skip_readback(c->gpu_world, 0);
    if (!actors.ran)
      swat3_canvas_snapshot_depth_tiles(c, actor_tiles, &actor_cols, &actor_rows, 2048);
  } else {
    swat3_canvas_clear(c, 0x1a2636ffu);
  }

  const int gpu_dynamic_active = c->gpu_dynamic_active;
  if (direct_gpu && actors.ran && c->gpu_dynamic_active) {
    output->world_gl_tex = swat3_gpu_world_color_texture(c->gpu_world);
    free(xfms_heap);
    goto world_done;
  }
  if (actors.ran) {
    /* Finish the frame on the composited canvas, including the viewmodel. */
    c->gpu_dynamic_active = 0;
    draw_deferred_world_actors(&actors);
  } else {
    const float *vis_tiles = (actor_cols && actor_rows) ? actor_tiles : NULL;
    draw_world_actors(&actors, vis_tiles, actor_cols, actor_rows);
  }

  if (sim->loaded == 1) {
    struct mirror_actor_ctx mctx = {
      .sim = sim, .tc = tc, .ui = ui,
      .player = self_npc_idx < 0 ? &local : &ip_player,
      .have_interp = have_interp, .interp_frac = t
    };
    swat3_canvas_draw_scn_mirrors_ex(c, &cam, &sim->scn, draw_xfms, sim->scn.nsubmodels,
                                     tc, draw_mirror_actors, &mctx);
    if (actors.cache_mirror_poses) {
      for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; ++i) {
        free(ui->anim[i].mirror_vertices);
        ui->anim[i].mirror_vertices = NULL;
        ui->anim[i].skinned.pos = NULL;
      }
    }
    uint64_t trans_start = world_profile_count(&actors);
    swat3_canvas_draw_scn_translucent(c, &cam, &sim->scn, draw_xfms, sim->scn.nsubmodels, tc);
    actors.trans_tris += world_profile_count(&actors) - trans_start;
  }
  uint64_t fx_start = world_profile_count(&actors);
  draw_world_utility_fx(sim, settings, &cam, c, tc, draw_xfms, sim->scn.nsubmodels, t);
  free(xfms_heap);
  xfms_heap = NULL;

  if (map)
    swat3_canvas_draw_scene_sprites(c, &cam, &sim->scn, map,
                                  sim->scene_generation, sim->tick, sprite_states, tc);

  actors.fx_tris += world_profile_count(&actors) - fx_start;
  uint64_t vm_start = world_profile_count(&actors);
  struct swat3_actor_light vm_light = {0};
  if (sim->loaded == 1 && !cam.disable_lightmaps)
    swat3_scn_sample_actor_light_cached(tc, &sim->scn, sim->scene_generation,
                                        local.pos, 0, &vm_light);

  if (!local_dead) {
    float bx = sinf(local.walk_phase) * 0.35f;
    float by_walk = -fabsf(cosf(local.walk_phase)) * 0.25f;
    float by_bob = by_walk - (local.kit.reload_ticks > 0 ? 3.5f : 0.0f);
    const struct swat4_ukx_mesh *s4_wpn = s4_vis
        ? swat3_tex_cache_get_swat4_weapon_ukx(tc, gun->key) : NULL;
    if (s4_wpn && s4_wpn->gsm.ntris > 0) {
      const struct swat4_ukx_mesh *s4_fp_hand = swat3_tex_cache_get_swat4_fp_hand_ukx(tc);
      const struct swat4_ukx_anim_set *s4_fp_anims = swat3_tex_cache_get_swat4_fp_hand_anims(tc);
      int fp_drawn = 0;
      if (s4_fp_hand && s4_fp_anims && s4_fp_hand->npoints > 0u && s4_wpn->npoints > 0u) {
        struct swat3_vec3 *fp_pts = malloc((s4_fp_hand->npoints + s4_wpn->npoints) * sizeof *fp_pts);
        if (fp_pts) {
          struct swat3_gsm hand_gsm, wpn_gsm;
          struct swat3_vec3 muzzle_cam;
          float time_sec = (float)(((double)sim->tick + (double)(have_interp ? t : 0.f)) /
                                   (double)SWAT3_TICK_RATE_HZ);
          if (swat4_ukx_pose_fp_viewmodel(
                  s4_fp_hand, s4_fp_anims, s4_wpn, gun->key, time_sec, bx, by_walk,
                  local.kit.recoil, local.kit.reload_ticks > 0, local.kit.muzzle_flash_ticks > 0,
                  fp_pts, s4_fp_hand->npoints, &hand_gsm,
                  fp_pts + s4_fp_hand->npoints, s4_wpn->npoints, &wpn_gsm, &muzzle_cam) == 0) {
            swat3_canvas_draw_swat4_viewmodel_lit(
                c, &cam, &hand_gsm, &wpn_gsm, muzzle_cam,
                local.kit.muzzle_flash_ticks > 0 ? gun->flash_mul : 0.f,
                &vm_light, cam.flashlight_on, tc);
            fp_drawn = 1;
          }
          free(fp_pts);
        }
      }
      if (!fp_drawn) {
        swat3_canvas_draw_gsm_viewmodel_lit(
            c, &s4_wpn->gsm, bx, by_bob, local.kit.recoil / 5.f,
            0.0f, (struct swat3_vec3){0},
            local.kit.muzzle_flash_ticks > 0 ? gun->flash_mul : 0.f,
            &vm_light, cam.flashlight_on, tc);
      }
    } else {
      const struct swat3_gsm *viewmodel = swat3_sim_weapon_mesh(sim, w);
      if (viewmodel) {
        swat3_canvas_draw_gsm_viewmodel_lit(
            c, viewmodel, bx, by_bob, local.kit.recoil / 5.f,
            sim->has_shared_equipment ? 0 : gun->length,
            sim->has_shared_equipment ? (struct swat3_vec3){0} : gun->render_offset,
            local.kit.muzzle_flash_ticks > 0 ? gun->flash_mul : 0.f,
            &vm_light, cam.flashlight_on, tc);
      }
    }
  }
  actors.vm_tris += world_profile_count(&actors) - vm_start;
  if (actors.ran)
    c->gpu_dynamic_active = gpu_dynamic_active;
  if (!actors.ran && c->gpu_world && c->gpu_dynamic_active) {
    if (swat3_gpu_world_flush_dynamic(c->gpu_world, c, &cb) != 0)
      c->gpu_dynamic_active = 0;
  }

  if (settings && settings->brightness != 0)
    swat3_canvas_apply_brightness(c, settings->brightness);
world_done:
  output->hud_unchanged = 0;
  if (dyn_profile) {
    draw_profile.hud_start = SDL_GetPerformanceCounter();
    draw_profile.direct_frames += (unsigned)direct_gpu;
    draw_profile.tris += c->gpu_world ? swat3_gpu_world_dynamic_tri_count(c->gpu_world) : 0;
  }
  const struct swat3_npc *downed_npc = NULL;
  if (sim->loaded == 1 && sim->score.officers_down > 0) {
    for (size_t i = 0; i < sim->nnpcs; i++) {
      const struct swat3_npc *n = &sim->npcs[i];
      if (n->active && n->role == SWAT3_ROLE_OFFICER &&
          n->state == SWAT3_NPC_INCAPACITATED && !n->reported_toc) {
        downed_npc = n;
        break;
      }
    }
  }
  const int sniper_slot = swat3_ui_sniper_viewport_active(ui, sim);
  const int sa_cell = s4_vis ? swat3_sa_perception_cell_at(&sim->sa, cam.pos) : -1;
  const enum swat3_hud_role hud_role = swat3_ui_active_hud_role(ui, sim);
  char mp_objective[48] = "";
  if (sim && sim->mp.active_slots > 0u && swat3_mp_is_swat4_mode(sim->mp.gamemode)) {
    const struct swat4_mp_obj_state *obj = &sim->mp.obj;
    switch (sim->mp.gamemode) {
    case SWAT3_SIM_MP_BARRICADED_SUSPECTS:
      snprintf(mp_objective, sizeof mp_objective, "SWAT %d - %d SUSPECTS",
               (int)sim->mp.team_score[0], (int)sim->mp.team_score[1]);
      break;
    case SWAT3_SIM_MP_VIP_ESCORT: {
      if (obj->vip_slot >= sim->mp.active_slots) {
        snprintf(mp_objective, sizeof mp_objective, "VIP PENDING");
        break;
      }
      const unsigned vip = (unsigned)obj->vip_slot + 1u;
      if (obj->vip_state == SWAT4_MP_VIP_CAPTURED) {
        const unsigned secs = ((unsigned)obj->vip_hold_ticks + SWAT3_TICK_RATE_HZ - 1u) /
                              SWAT3_TICK_RATE_HZ;
        snprintf(mp_objective, sizeof mp_objective, "VIP P%u HELD %02u:%02u",
                 vip, secs / 60u, secs % 60u);
      } else {
        const char *state = obj->vip_state == SWAT4_MP_VIP_EXEC_READY ? "EXECUTE"
                          : obj->vip_state == SWAT4_MP_VIP_ESCAPED ? "ESCAPED"
                          : obj->vip_state == SWAT4_MP_VIP_KILLED ? "DOWN" : "FREE";
        snprintf(mp_objective, sizeof mp_objective, "VIP P%u %s", vip, state);
      }
      break;
    }
    case SWAT3_SIM_MP_RAPID_DEPLOYMENT:
      snprintf(mp_objective, sizeof mp_objective, "BOMBS DEFUSED %u/%u",
               (unsigned)obj->bombs_defused, (unsigned)obj->nbombs);
      break;
    case SWAT3_SIM_MP_SMASH_AND_GRAB:
      if (obj->case_carrier == 0xffu)
        snprintf(mp_objective, sizeof mp_objective, "CASE: DROPPED");
      else
        snprintf(mp_objective, sizeof mp_objective, "CASE: P%u",
                 (unsigned)obj->case_carrier + 1u);
      break;
    }
  }
  const int objective_markers = ui->screen == SWAT3_UI_IN_GAME && sim->mp.active_slots > 0u &&
      swat3_mp_is_timed_objective_mode(sim->mp.gamemode);
  /* The projected markers depend on the live camera even when HUD text is unchanged. */
  const int can_skip = output->hud_overlay_only && c != output && !objective_markers &&
      ui->screen == SWAT3_UI_IN_GAME && !ui->console.open &&
      !ui->cmd_menu_open && !ui->weapon_tray_open && !ui->scoreboard_open &&
      !local.kit.optiwand_active && ui->helmetcam_mode == 0 && sniper_slot < 0 &&
      !(ui->mp_observing && ui->mp_observe_dual) && sim->flash_blind <= 0.001f;
  uint64_t hud_sig = UINT64_C(14695981039346656037);
#define HUD_HASH(x) (hud_sig = hud_hash(hud_sig, &(x), sizeof(x)))
#define HUD_HASH_STR(s) do { \
    const char *hud_str = (s); \
    size_t hud_len = strlen(hud_str); \
    HUD_HASH(hud_len); \
    hud_sig = hud_hash(hud_sig, hud_str, hud_len); \
  } while (0)
  if (can_skip) {
    HUD_HASH(output->w); HUD_HASH(output->h); HUD_HASH(sim->loaded);
    HUD_HASH(sim->scene_generation); HUD_HASH(ui->screen); HUD_HASH(ui->local_slot);
    HUD_HASH(s4_vis); HUD_HASH(hud_role); HUD_HASH(self_npc_idx); HUD_HASH(local_dead);
    HUD_HASH(ui->mp_observing); HUD_HASH(ui->mp_observe_slot); HUD_HASH(ui->mp_observe_team);
    HUD_HASH_STR(mp_objective);
    if (ui->mp_observing) HUD_HASH(sim->mp.active_slots);
    int network_session = has_network_session(ui);
    HUD_HASH(network_session);
    if (network_session) {
      int capacity = swat3_net_host_capacity(ui->net);
      int gamemode = swat3_net_gamemode(ui->net);
      HUD_HASH(capacity); HUD_HASH(gamemode);
    }
    HUD_HASH(local.health); HUD_HASH(local.crouched); HUD_HASH(local.lean);
    HUD_HASH(local.flashlight_on); HUD_HASH(local.kit.active_wpn); HUD_HASH(local.kit.ammo_slot);
    int a = local.kit.ammo_slot, weapon = (int)local.kit.active_wpn;
    if (a >= 0 && a < 2 && weapon >= 0 && weapon < SWAT3_MAX_WEAPONS) {
      HUD_HASH(local.kit.mag_ammo[a][weapon]); HUD_HASH(local.kit.reserve_ammo[a][weapon]);
    }
    HUD_HASH(local.kit.flashbangs); HUD_HASH(local.kit.stingers); HUD_HASH(local.kit.wedges);
    HUD_HASH(local.kit.zoomed); HUD_HASH(local.kit.active_util);
    if (local.kit.active_util < SWAT3_UTIL_COUNT)
      HUD_HASH(local.kit.util_counts[local.kit.active_util]);
    HUD_HASH(local.kit.channel_kind); HUD_HASH(local.kit.channel_ticks);
    int reloading = local.kit.reload_ticks > 0;
    HUD_HASH(reloading); HUD_HASH(local.inj);
    int s4_officers = 0;
    for (size_t i = 0; i < sim->nnpcs; i++) {
      const struct swat3_npc *n = &sim->npcs[i];
      if (!n->active || n->role != SWAT3_ROLE_OFFICER) continue;
      if (n->officer_id >= 1 && n->officer_id <= 4) {
        HUD_HASH(n->officer_id); HUD_HASH(n->health); HUD_HASH(n->state); HUD_HASH(n->reported_toc);
      }
      if (s4_vis && s4_officers++ < 4) {
        int down = n->health <= 0 || n->state == SWAT3_NPC_INCAPACITATED;
        HUD_HASH(down);
      }
    }
    HUD_HASH(sim->roe_mode); HUD_HASH(sim->active_cmd); HUD_HASH(sim->score);
    HUD_HASH(sim->mission_aborted); HUD_HASH(sim->scene_event_mask); HUD_HASH(sim->prevent_event_mask);
    HUD_HASH(sim->disarmed_devices); HUD_HASH(sim->required_devices);
    HUD_HASH(sim->device_objective_mask); HUD_HASH(sim->device_objective_required);
    HUD_HASH(sim->narrest_objectives); HUD_HASH(sim->nrescue_objectives); HUD_HASH(sim->nneutralize_objectives);
    const struct swat3_arrest_progress arrests = swat3_objectives_arrest_progress(sim);
    const struct swat3_arrest_progress rescues = swat3_objectives_rescue_progress(sim);
    const struct swat3_arrest_progress neuts = swat3_objectives_neutralize_progress(sim);
    HUD_HASH(arrests.fulfilled); HUD_HASH(arrests.impossible);
    HUD_HASH(rescues.fulfilled); HUD_HASH(rescues.impossible);
    HUD_HASH(neuts.fulfilled); HUD_HASH(neuts.impossible);
    HUD_HASH(sim->evidence_required); HUD_HASH(sim->targets_hit); HUD_HASH(sim->noshoots_hit);
    int downed_index = downed_npc ? (int)(downed_npc - sim->npcs) + 1 : 0;
    HUD_HASH(downed_index);
    if (downed_npc) HUD_HASH_STR(downed_npc->name);
    HUD_HASH(sim->cmd_state.player_subordinate); HUD_HASH(sim->cmd_state.ai_lead_order);
    HUD_HASH(sim->mission_exit_cell);
    if (sim->mission_exit_cell > 0 && sim->mission_exit_cell <= sim->sa.ncells)
      HUD_HASH_STR(sim->sa.cells[sim->mission_exit_cell - 1].name);
    if (local.kit.channel_kind != SWAT3_CHAN_NONE && local.kit.channel_ticks > 0) {
      HUD_HASH(sim->ballistics.cfg.c2_apply_time); HUD_HASH(sim->ballistics.cfg.toolkit_time);
    }
    HUD_HASH_STR(ui->radio_caption);
    for (int i = 1; i < 4; i++) HUD_HASH_STR(sim->radio_log[i]);
    HUD_HASH_STR(sim->tutorial_text);
    if (sim->mp_cat) {
      size_t start = sim->mp_cat->nchat_feed > 4u ? sim->mp_cat->nchat_feed - 4u : 0u;
      for (size_t i = start; i < sim->mp_cat->nchat_feed; i++) {
        if (sim->tick >= sim->mp_cat->chat_feed_tick[i] &&
            sim->tick - sim->mp_cat->chat_feed_tick[i] <= 300u)
          HUD_HASH_STR(sim->mp_cat->chat_feed[i]);
      }
    }
    int have_settings = settings != NULL;
    HUD_HASH(have_settings);
    if (settings) {
      HUD_HASH(settings->key_override[SWAT3_KEY_SHOUT]);
      HUD_HASH(settings->key_override[SWAT3_KEY_ORDER_WHEEL]);
      HUD_HASH(settings->key_override[SWAT3_KEY_USE]);
      HUD_HASH(settings->key_override[SWAT3_KEY_FLASHLIGHT]);
      HUD_HASH(settings->key_override[SWAT3_KEY_COMMANDS]);
      HUD_HASH(settings->key_override[SWAT3_KEY_UTIL_TOOLKIT]);
      HUD_HASH(settings->key_override[SWAT3_KEY_UTIL_USE]);
      HUD_HASH(settings->pad_override[SWAT3_PAD_COMMANDS]);
    }
    if (s4_vis) {
      HUD_HASH(sa_cell);
      if (sa_cell >= 0) {
        unsigned light_pct = (unsigned)lroundf(sim->sa.cells[sa_cell].light_level * 100.0f);
        int noise_db_i = (int)lroundf(sim->sa.cells[sa_cell].noise_db);
        HUD_HASH(light_pct); HUD_HASH(noise_db_i);
        HUD_HASH_STR(sim->sa.cells[sa_cell].name);
      }
    } else {
      const struct hud_ray_result ray = hud_reticle_ray(sim, &cam);
      int target_kind = 0;
      int has_use = local.kit.channel_kind != SWAT3_CHAN_NONE;
      if (ray.hit_res == 1 && ray.hit_npc >= 0 && (size_t)ray.hit_npc < sim->nnpcs) {
        target_kind = 2;
        if (ray.hit_dist <= 96.0f && sim->npcs[ray.hit_npc].state == SWAT3_NPC_SURRENDERING)
          has_use = 1;
      }
      if (!target_kind) for (size_t d = 0; d < sim->ndrops; d++) {
        if (!sim->drops[d].active || sim->drops[d].secured) continue;
        float dx = sim->drops[d].pos.x - local.pos.x;
        float dy = sim->drops[d].pos.y - local.pos.y;
        float dz = sim->drops[d].pos.z - local.pos.z;
        if (dx * dx + dy * dy + dz * dz <= 96.0f * 96.0f) {
          target_kind = 1; has_use = 1; break;
        }
      }
      HUD_HASH(target_kind); HUD_HASH(has_use);
      const struct swat3_hud_role_table *rt = sim->hud_cat
          ? swat3_hud_role_get(sim->hud_cat, hud_role) : NULL;
      if (rt) {
        for (size_t i = 0; i < rt->nindicators; i++) {
          struct swat3_hud_indicator_state ist;
          swat3_hud_eval_indicator(sim, &local, &rt->indicators[i],
              (int)output->w, (int)output->h, 0, 0, has_use, target_kind, 0, ui->cmd_menu_open, &ist);
          HUD_HASH(ist.visible);
          if (ist.visible) {
            HUD_HASH(ist.frame); HUD_HASH(ist.x); HUD_HASH(ist.y);
            HUD_HASH_STR(ist.text); HUD_HASH_STR(ist.sprite_path);
          }
        }
      } else {
        uint32_t frame = (uint32_t)((sim->tick / 30u) & 1u);
        HUD_HASH(frame);
      }
    }
    if (ui->hud_cache_valid && ui->hud_cache_sig == hud_sig) {
      output->hud_unchanged = 1;
      return;
    }
  }
#undef HUD_HASH_STR
#undef HUD_HASH
  if (c != output) {
    if (output->hud_overlay_only) {
      if (ui->hud_cache_valid && ui->hud_band_mask_valid && output->h <= 1024) {
        unsigned nbands = (output->h + 15u) / 16u;
        for (unsigned band = 0; band < nbands; band++) if (ui->hud_nonempty_bands & (UINT64_C(1) << band)) {
          unsigned y = band * 16u, rows = output->h - y;
          if (rows > 16u) rows = 16u;
          memset(output->fb + (size_t)y * output->w, 0, (size_t)rows * output->w * sizeof *output->fb);
        }
      } else {
        memset(output->fb, 0, (size_t)output->w * output->h * sizeof *output->fb);
      }
    } else {
      const struct swat3_image scene = {c->w, c->h, c->fb};
      swat3_canvas_blit_scaled(output, &scene, 0, 0, (int)output->w, (int)output->h, 0);
    }
    c = output;
  } else output->hud_overlay_only = 0;

  /* Both bottom panels plus margins must fit before doubling the glyphs. */
  int asset_hud = s4_vis ? 0 : render_asset_hud(ui, sim, &local, &cam, c, tc);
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
        render_pip_world(&pip, sim, ui, &ow_cam, map, tc, sprite_states,
                         draw_xfms, self_npc_idx, self_npc_idx >= 0);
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
  if (ui->mp_observing && ui->mp_observe_dual && sim->mp.active_slots > 5u) {
    const unsigned max_s = sim->mp.active_slots;
    const int alt_team = !ui->mp_observe_team;
    const int alt_start = alt_team ? 5 : 0;
    const int alt_end = alt_team ? (int)max_s : 5;
    int alt_slot = alt_start;
    for (int s = alt_start; s < alt_end; s++) {
      int idx = officer_npc_for_slot(sim, s);
      if (idx >= 0 && sim->npcs[idx].health > 0) {
        alt_slot = s;
        break;
      }
    }
    const int alt_npc = officer_npc_for_slot(sim, alt_slot);
    if (alt_npc >= 0 || alt_slot == 0) {
      unsigned pw = c->w >= 640 ? (unsigned)(160 * sc) : c->w / 4;
      unsigned ph = c->h >= 480 ? (unsigned)(108 * sc) : c->h / 4;
      struct swat3_canvas pip;
      if (pw >= 16 && ph >= 16 && swat3_canvas_init(&pip, pw, ph) == 0) {
        struct swat3_camera alt_cam;
        resolve_game_camera(sim, alt_npc, &alt_cam);
        alt_cam.no_flash_shadow = cam.no_flash_shadow;
        alt_cam.dlight_shadows = cam.dlight_shadows;
        alt_cam.disable_lightmaps = cam.disable_lightmaps;
        alt_cam.brightness = cam.brightness;
        render_pip_world(&pip, sim, ui, &alt_cam, map, tc, sprite_states, draw_xfms, alt_npc, alt_npc >= 0);
        struct swat3_image pimg = { pip.w, pip.h, pip.fb };
        int px = (int)c->w - (int)pw - pad;
        int py = (c->w >= 640) ? (pad + 60 * sc) : pad;
        swat3_canvas_blit_scaled(c, &pimg, px, py, (int)pw, (int)ph, 0);
        swat3_canvas_stroke_rect(c, px, py, (int)pw, (int)ph,
                                 alt_team ? 0x56ccf2ffu : 0xff6b6bffu);
        char tag[32];
        snprintf(tag, sizeof tag, "TEAM %c P%d", alt_team ? 'B' : 'A', alt_slot + 1);
        draw_text_clipped(c, px + 4 * sc, py + 4 * sc, sc, 0xf2c94cffu,
                          (int)pw - 8 * sc, tag);
        swat3_canvas_free(&pip);
      }
    }
  }

  /* sniper_slot is shared with the HUD cache decision. */
  if (sniper_slot >= 0) {
    const struct swat4_sniper_slot *sn = &sim->snipers[sniper_slot];
    const int pw = (int)fminf(440 * sc, c->w * 6u / 10u);
    const int ph = (int)fminf(300 * sc, c->h * 55u / 100u);
    struct swat3_canvas pip;
    if (pw >= 16 && ph >= 16 && swat3_canvas_init(&pip, pw, ph) == 0) {
      const struct swat3_camera sniper_cam = {
        .pos = sn->pos, .yaw_rad = sn->yaw_rad, .pitch_rad = sn->pitch_rad,
        .fov_y_deg = 65.0f / fmaxf(1.0f, sn->zoom),
        .disable_lightmaps = cam.disable_lightmaps, .brightness = cam.brightness
      };
      render_pip_world(&pip, sim, ui, &sniper_cam, map, tc, sprite_states, draw_xfms, -1, 1);
      const struct swat3_image image = {pip.w, pip.h, pip.fb};
      const int px = ((int)c->w - pw) / 2, py = ((int)c->h - ph) / 2;
      const int cx = px + pw / 2, cy = py + ph / 2;
      const uint32_t color = 0x56f278ffu;
      swat3_canvas_blit_scaled(c, &image, px, py, pw, ph, 0);
      swat3_canvas_stroke_rect(c, px, py, pw, ph, color);
      swat3_canvas_fill_rect(c, cx - 6 * sc, cy, 12 * sc + 1, 1, color);
      swat3_canvas_fill_rect(c, cx, cy - 6 * sc, 1, 12 * sc + 1, color);
      char label[32];
      snprintf(label, sizeof label, "SIERRA %d  %.0fx", sniper_slot + 1, sn->zoom);
      draw_text_clipped(c, px + 4 * sc, py + 4 * sc, sc, color, pw - 8 * sc, label);
      draw_text_clipped(c, px + 4 * sc, py + 14 * sc, sc, color, pw - 8 * sc,
                        sn->sighted_idx >= 0 ? "CONTACT" : "CLEAR");
      draw_text_clipped(c, px + 4 * sc, py + ph - 12 * sc, sc, color, pw - 8 * sc,
                        "[PgDn] ZOOM  [PgUp] VIEW");
      swat3_canvas_free(&pip);
    }
  } else if (ui->helmetcam_mode == 1 || ui->helmetcam_mode == 2) {
    const int grid = ui->helmetcam_mode == 2;
    const int gap = 4 * sc;
    const int pw = (int)fminf((grid ? 120 : 180) * sc,
                             ((int)c->w - 2 * pad - grid * gap) / (1 + grid));
    const int ph = (int)fminf((grid ? 84 : 120) * sc,
                             ((int)c->h - 2 * pad - grid * gap) / (1 + grid));
    struct swat3_canvas pip;
    if (pw >= 16 && ph >= 16 && swat3_canvas_init(&pip, pw, ph) == 0) {
      const int right = (int)c->w - pad - pw;
      for (int tile = 0; tile < (grid ? 4 : 1); tile++) {
        const int officer = grid ? tile : ui->helmetcam_officer;
        const int idx = officer_npc_for_slot(sim, officer + 1);
        const int px = right - (grid && tile % 2 == 0 ? pw + gap : 0);
        const int py = pad + (tile / 2) * (ph + gap);
        const uint32_t color = officer < 2 ? 0xff6b6bffu : 0x56ccf2ffu;
        const char *status = "NO SIGNAL";
        if (idx >= 0) {
          struct swat3_camera helmet_cam;
          resolve_game_camera(sim, idx, &helmet_cam);
          helmet_cam.disable_lightmaps = cam.disable_lightmaps;
          helmet_cam.brightness = cam.brightness;
          render_pip_world(&pip, sim, ui, &helmet_cam, map, tc, sprite_states, draw_xfms, idx, 1);
          const struct swat3_image image = {pip.w, pip.h, pip.fb};
          swat3_canvas_blit_scaled(c, &image, px, py, pw, ph, 0);
          status = sim->npcs[idx].health > 0 &&
                   sim->npcs[idx].state != SWAT3_NPC_INCAPACITATED ? "OK" : "DOWN";
        } else {
          swat3_canvas_fill_rect(c, px, py, pw, ph, 0x10221cffu);
        }
        swat3_canvas_stroke_rect(c, px, py, pw, ph, color);
        char label[32];
        snprintf(label, sizeof label, "%s%s %d [%s]", grid ? "" : "HELMETCAM ",
                 officer < 2 ? "RED" : "BLU", officer % 2 + 1, status);
        draw_text_clipped(c, px + 4 * sc, py + 4 * sc, sc, color, pw - 8 * sc, label);
      }
      swat3_canvas_free(&pip);
    }
  }

  const int event_failed = (sim->scene_event_mask &
                            ((uint16_t)(1u << SWAT3_EVT_BOMB_EXPLODED) | sim->prevent_event_mask)) != 0;
  const int objective_rows = (mp_objective[0] != '\0') +
                             (sim->device_objective_required > 0) +
                             (sim->narrest_objectives > 0) +
                             (sim->nrescue_objectives > 0) +
                             (sim->nneutralize_objectives > 0) +
                             ((sim->targets_hit > 0 || sim->noshoots_hit > 0) ? 1 : 0) +
                             ((sim->mission_aborted || event_failed) ? 1 : 0) +
                             (downed_npc != NULL);
  const int status_width = ((int)c->w - pad * 2 < 348 * sc) ? ((int)c->w - pad * 2) : 348 * sc;

  const int status_height = (64 + 12 * (objective_rows + (s4_vis ? 1 : 0))) * sc;
  swat3_canvas_fill_rect(c, pad, pad, status_width, status_height, 0x081322c8u);
  swat3_canvas_stroke_rect(c, pad, pad, status_width, status_height, 0x3b6e9effu);
  if (s4_vis) {
    int rw_top = 300 * sc;
    int rx0_top = (int)c->w - rw_top - pad;
    s4_draw_top_element_bar(sim, c, tc, sc, pad + status_width + 4 * sc, pad, rx0_top - 4 * sc);
  }

  char top_hdr[96], menu_hint[160], bot_hint[160];
  swat3_hud_format_role_hints(sim, settings, hud_role, cam.flashlight_on,
                              top_hdr, sizeof top_hdr,
                              menu_hint, sizeof menu_hint,
                              bot_hint, sizeof bot_hint);
  char hdr[96];
  if (self_npc_idx >= 0) {
    snprintf(hdr, sizeof hdr, "SLOT %d | %.80s", ui->local_slot, top_hdr);
  } else {
    snprintf(hdr, sizeof hdr, "%s", top_hdr);
  }
  draw_text_clipped(c, pad + 6 * sc, pad + 6 * sc, sc,
                    sim->roe_mode == SWAT3_ROE_DYNAMIC ? 0xff9f43ffu : 0x56ccf2ffu,
                    status_width - 12 * sc, hdr);
  if (ui->mp_observing && sim->mp.active_slots > 0u) {
    char ob[96];
    const char team_id = (sim->mp.active_slots > 5u && ui->mp_observe_slot >= 5u) ? 'B' : 'A';
    snprintf(ob, sizeof ob, "OBS TEAM %c P%u HP:%d%% | [[/]] SLOT%s%s",
             team_id, (unsigned)ui->mp_observe_slot + 1u, local.health,
             sim->mp.active_slots > 5u ? " [\\] TEAM [V] DUAL" : "",
             ui->mp_observe_dual ? " [PIP]" : "");
    int obw = (int)c->w - pad * 2;
    if (obw > 340 * sc) obw = 340 * sc;
    int obx = (int)c->w >= 980 ? ((int)c->w - obw) / 2 : pad;
    int oby = ((int)c->w >= 980 && !local.kit.optiwand_active) ? pad
              : (pad + status_height + (ui->cmd_menu_open ? 136 * sc : 6 * sc));
    if (oby + 14 * sc < (int)c->h - 40 * sc) {
      swat3_canvas_fill_rect(c, obx, oby, obw, 14 * sc, 0x081322d8u);
      swat3_canvas_stroke_rect(c, obx, oby, obw, 14 * sc, 0xf2c94cffu);
      draw_text_clipped(c, obx + 5 * sc, oby + 3 * sc, sc, 0xf2c94cffu, obw - 10 * sc, ob);
    }
  }
  char red_ln[96], blu_ln[96];
  format_hud_elem_pair(sim, 1, "RED 1", 2, "RED 2", red_ln, sizeof red_ln);
  format_hud_elem_pair(sim, 3, "BLU 1", 4, "BLU 2", blu_ln, sizeof blu_ln);
  draw_text_clipped(c, pad + 6 * sc, pad + 20 * sc, sc, 0x6fcf97ffu,
                    status_width - 12 * sc, red_ln);
  draw_text_clipped(c, pad + 6 * sc, pad + 32 * sc, sc, 0x56ccf2ffu,
                    status_width - 12 * sc, blu_ln);
  snprintf(hdr, sizeof hdr, "ORDER: %s", swat3_cmd_name(sim->active_cmd));
  draw_text_clipped(c, pad + 6 * sc, pad + 46 * sc, sc, 0xf2c94cffu,
                    status_width - 12 * sc, hdr);
  int objective_y = pad + 60 * sc;
  if (mp_objective[0]) {
    draw_text_clipped(c, pad + 6 * sc, objective_y, sc, 0xf2c94cffu,
                      status_width - 12 * sc, mp_objective);
    objective_y += 12 * sc;
  }
  if (s4_vis) {
    const struct swat3_sa_cell *scell = (sa_cell >= 0) ? &sim->sa.cells[sa_cell] : NULL;
    snprintf(hdr, sizeof hdr, "SA: %.16s | L:%u%% N:%.0fdB",
             scell && scell->name[0] ? scell->name : "ext",
             scell ? (unsigned)lroundf(scell->light_level * 100.0f) : 0u,
             scell ? (double)scell->noise_db : 0.0);
    draw_text_clipped(c, pad + 6 * sc, objective_y, sc, 0x56f278ffu,
                      status_width - 12 * sc, hdr);
    objective_y += 12 * sc;
  }
  if (sim->device_objective_required) {
    const unsigned done = swat3_objectives_device_progress(sim);
    const unsigned required = sim->device_objective_required;
    snprintf(hdr, sizeof hdr, "DEVICES DISABLED %u/%u", done > required ? required : done, required);
    uint32_t color = done >= required ? 0x6fcf97ffu : 0xf2c94cffu;
    swat3_canvas_draw_text(c, pad + 6 * sc, objective_y, sc, color, hdr);
    objective_y += 12 * sc;
  }
  if (sim->narrest_objectives) {
    const struct swat3_arrest_progress arrests = swat3_objectives_arrest_progress(sim);
    snprintf(hdr, sizeof hdr, "ARREST OBJECTIVES %u/%u", arrests.fulfilled, sim->narrest_objectives);
    const uint32_t color = arrests.fulfilled == sim->narrest_objectives ? 0x6fcf97ffu : 0xf2c94cffu;
    swat3_canvas_draw_text(c, pad + 6 * sc, objective_y, sc, color, hdr);
    objective_y += 12 * sc;
  }
  if (sim->nrescue_objectives) {
    const struct swat3_arrest_progress rescues = swat3_objectives_rescue_progress(sim);
    snprintf(hdr, sizeof hdr, "RESCUE OBJECTIVES %u/%u", rescues.fulfilled, sim->nrescue_objectives);
    const uint32_t color = rescues.impossible ? 0xff6b6bffu
                         : (rescues.fulfilled == sim->nrescue_objectives ? 0x6fcf97ffu : 0xf2c94cffu);
    swat3_canvas_draw_text(c, pad + 6 * sc, objective_y, sc, color, hdr);
    objective_y += 12 * sc;
  }
  if (sim->nneutralize_objectives) {
    const struct swat3_arrest_progress neuts = swat3_objectives_neutralize_progress(sim);
    snprintf(hdr, sizeof hdr, "NEUTRALIZE %u/%u", neuts.fulfilled, sim->nneutralize_objectives);
    const uint32_t color = neuts.fulfilled == sim->nneutralize_objectives ? 0x6fcf97ffu : 0xf2c94cffu;
    swat3_canvas_draw_text(c, pad + 6 * sc, objective_y, sc, color, hdr);
    objective_y += 12 * sc;
  }
  if (sim->targets_hit || sim->noshoots_hit) {
    snprintf(hdr, sizeof hdr, "TARGETS HIT %u   NO-SHOOT %u",
             (unsigned)sim->targets_hit, (unsigned)sim->noshoots_hit);
    const uint32_t color = sim->noshoots_hit ? 0xff6b6bffu : 0x6fcf97ffu;
    swat3_canvas_draw_text(c, pad + 6 * sc, objective_y, sc, color, hdr);
    objective_y += 12 * sc;
  }
  if (sim->mission_aborted || event_failed) {
    const char *fmsg = sim->mission_aborted ? "MISSION ABORTED"
                     : (sim->scene_event_mask & (1u << SWAT3_EVT_BOMB_EXPLODED)) ? "BOMB DETONATED - FAILED"
                     : "CRITICAL EVENT - FAILED";
    swat3_canvas_draw_text(c, pad + 6 * sc, objective_y, sc, 0xff6b6bffu, fmsg);
    objective_y += 12 * sc;
  }
  if (downed_npc) {
    swat3_objectives_format_rescue_officer(sim, downed_npc->name, hdr, sizeof hdr);
    draw_text_clipped(c, pad + 6 * sc, objective_y, sc, 0xff9f43ffu,
                      (int)c->w - (pad + 12 * sc), hdr);
  }

  /* Top-right: Live TOC Radio Feed */
  int rw = 300 * sc;
  int rx0 = (int)c->w - rw - pad;
  if (!asset_hud && rx0 > pad + 352 * sc) {
    swat3_canvas_fill_rect(c, rx0, pad, rw, 64 * sc, 0x081322c0u);
    swat3_canvas_stroke_rect(c, rx0, pad, rw, 64 * sc, 0x2d5378ffu);
    int ry = pad + 6 * sc;
    if (ui->radio_caption[0]) {
      draw_wrapped_text(c, rx0 + 6 * sc, ry, rw - 12 * sc, sc, 0xd6e8f8ffu,
                        ui->radio_caption, 0, 5);
    } else {
      int rem_rows = 5;
      for (int i = 1; i < 4 && rem_rows > 0; i++) {
        if (sim->radio_log[i][0]) {
          int take = rem_rows < 2 ? rem_rows : 2;
          /* Preserve both lines of the newest entry when all three wrap. */
          if (i == 2 && rem_rows == 3 &&
              draw_wrapped_text(NULL, 0, 0, rw - 12 * sc, sc, 0,
                                sim->radio_log[3], 0, 2) > 1)
            take = 1;
          int total = draw_wrapped_text(c, rx0 + 6 * sc, ry, rw - 12 * sc, sc,
                                        0xd6e8f8ffu, sim->radio_log[i], 0, take);
          int drawn = total < take ? total : take;
          rem_rows -= drawn;
          ry += drawn * (10 * sc) + 2 * sc;
        }
      }
    }
  }
  if (!asset_hud && sim->tutorial_text[0]) {
    const int have_right = (rx0 > pad + 352 * sc);
    const int tw = have_right ? rw : (((int)c->w - pad * 2 >= 320 * sc) ? 316 * sc : ((int)c->w - pad * 2));
    const int tx = have_right ? rx0 : pad;
    const int ty = have_right ? (pad + 72 * sc) : (pad + status_height + 6 * sc);
    if ((have_right || !ui->cmd_menu_open) && tw >= 120 && ty + 68 * sc < (int)c->h - 54 * sc) {
      swat3_canvas_fill_rect(c, tx, ty, tw, 64 * sc, 0x081322d8u);
      swat3_canvas_stroke_rect(c, tx, ty, tw, 64 * sc, 0xf2c94cffu);
      draw_wrapped_text(c, tx + 6 * sc, ty + 6 * sc, tw - 12 * sc, sc, 0xf2e8cfffu,
                        sim->tutorial_text, 0, 5);
    }
  }

  if (ui->cmd_menu_open) {
    int cy = pad + status_height + 12 * sc;
    const int menu_h = 122 * sc;
    const int row_y = cy + 16 * sc;
    const int row_h = 9 * sc;
    swat3_canvas_fill_rect(c, pad, cy, 218 * sc, menu_h, 0x071220c0u);
    swat3_canvas_stroke_rect(c, pad, cy, 218 * sc, menu_h, 0x4b79a6ffu);
    const struct swat3_hud_role_table *crt = sim->hud_cat
        ? swat3_hud_role_get(sim->hud_cat, hud_role) : NULL;
    if (ui->cmd_menu_id >= SWAT3_CUSTOM_CHAT_CAT_MIN &&
        ui->cmd_menu_id <= SWAT3_CUSTOM_CHAT_CAT_MAX && sim->mp_cat) {
      snprintf(hdr, sizeof hdr, "CUSTOM CHAT %u", (unsigned)ui->cmd_menu_id);
      draw_text_clipped(c, pad + 6 * sc, cy + 5 * sc, sc, 0xf2c94cffu, 206 * sc, hdr);
      for (int sidx = 0; sidx < SWAT3_CUSTOM_CHAT_SLOTS; sidx++) {
        const struct swat3_custom_chat_entry *ce =
            swat3_mp_custom_chat_get(sim->mp_cat, (int)ui->cmd_menu_id, sidx + 1);
        if (!ce || !ce->valid || !ce->menu_text[0])
          continue;
        char row_str[64];
        snprintf(row_str, sizeof row_str, "%d. %.32s", sidx + 1, ce->menu_text);
        draw_text_clipped(c, pad + 6 * sc, row_y + sidx * row_h, sc,
                          0xc8d8e8ffu, 206 * sc, row_str);
      }
      draw_text_clipped(c, pad + 6 * sc, cy + menu_h - 8 * sc, sc,
                        0x9ec5e8ffu, 206 * sc, "[1-9] SEND  [0] CLOSE");
    } else if (ui->cmd_menu_id > 0u && crt && crt->nmenu > 0u) {
      struct swat3_hud_menu_ctx mctx;
      const struct swat3_hud_menu_row *slots[9];
      swat3_hud_menu_build_ctx(sim, hud_role, ui->cmd_menu_id ? ui->cmd_menu_id : 1u,
                               ui->cmd_menu_team, has_network_session(ui), &mctx);
      swat3_hud_menu_resolve(crt, &mctx, slots);
      if (sim->cmd_state.player_subordinate) {
        snprintf(hdr, sizeof hdr, "AI LEAD: %.22s",
                 swat3_tac_order_name((enum swat3_tac_order)sim->cmd_state.ai_lead_order));
      } else {
        const char *tname = (mctx.selected_team == 0u) ? "RED"
                          : (mctx.selected_team == 1u) ? "BLUE" : "ELEMENT";
        snprintf(hdr, sizeof hdr, "MENU %u | %s", (unsigned)mctx.menu_id, tname);
      }
      draw_text_clipped(c, pad + 6 * sc, cy + 5 * sc, sc, 0xf2c94cffu, 206 * sc, hdr);
      for (int sidx = 0; sidx < 9; sidx++) {
        if (!slots[sidx]) continue;
        const char *raw_lbl = (sim->text && slots[sidx]->text_key[0])
                            ? swat3_text_find(sim->text, slots[sidx]->text_key) : NULL;
        const char *lbl = (raw_lbl && *raw_lbl) ? raw_lbl : slots[sidx]->text_key;
        char row_str[96];
        snprintf(row_str, sizeof row_str, "%d. %.32s", sidx + 1, lbl);
        uint32_t cc = (sidx == 0) ? 0xf2c94cffu : 0xc8d8e8ffu;
        draw_text_clipped(c, pad + 6 * sc, row_y + sidx * row_h, sc, cc, 206 * sc, row_str);
      }
      draw_text_clipped(c, pad + 6 * sc, cy + menu_h - 8 * sc, sc,
                        0x9ec5e8ffu, 206 * sc,
                        mctx.menu_id > 1u ? "[1-9] SELECT  [0] BACK" : "[1-9] SELECT  [0] CLOSE");
    } else {
      const int commands_button = swat3_input_pad_button(settings, SWAT3_PAD_COMMANDS);
      const char *key = key_hint(settings, SWAT3_KEY_COMMANDS);
      if (commands_button >= 0)
        snprintf(hdr, sizeof hdr, "COMMANDS [%.9s/%.10s]", key,
                 commands_button == SDL_CONTROLLER_BUTTON_BACK ? "BACK" : swat3_input_pad_name(commands_button));
      else
        snprintf(hdr, sizeof hdr, "COMMANDS [%.9s]", key);
      draw_text_clipped(c, pad + 6 * sc, cy + 5 * sc, sc, 0xf2c94cffu, 206 * sc, hdr);
      for (int k = 0; k < COMMAND_UTILITY; k++) {
        uint32_t cc = ui->cmd_selected == k ? 0xf2c94cffu : 0xc8d8e8ffu;
        const char *label = k < SWAT3_CMD_COUNT ? swat3_cmd_name((enum swat3_elem_cmd)k)
                                               : command_extras[k - SWAT3_CMD_COUNT].label;
        swat3_canvas_draw_text(c, pad + 6 * sc, row_y + k * row_h, sc, cc, label);
      }
      snprintf(hdr, sizeof hdr, "USE %s", ui_util_label(sim, (enum swat3_util_id)local.kit.active_util));
      uint32_t utility_color = ui->cmd_selected == COMMAND_UTILITY ? 0xf2c94cffu : 0xc8d8e8ffu;
      swat3_canvas_draw_text(c, pad + 6 * sc, row_y + COMMAND_UTILITY * row_h, sc,
                             utility_color, hdr);
      draw_text_clipped(c, pad + 6 * sc, cy + menu_h - 8 * sc, sc,
                        0x9ec5e8ffu, 206 * sc, "[RIGHT] NEXT UTILITY");
    }
  }

  /* Center Aimpoint / Tactical Crosshair */
  int cx = (int)c->w / 2, cy = (int)c->h / 2;
  int by = (int)c->h - 42 * sc;
  if (!local_dead) {
    if (s4_vis) {
      (void)render_swat4_hud(sim, &local, c, tc, sc, pad, by, pad + 360 * sc);
    } else if (!asset_hud) {
      swat3_canvas_fill_rect(c, cx - 10 * sc, cy, 6 * sc, sc, 0x56f278e0u);
      swat3_canvas_fill_rect(c, cx + 5 * sc,  cy, 6 * sc, sc, 0x56f278e0u);
      swat3_canvas_fill_rect(c, cx, cy - 10 * sc, sc, 6 * sc, 0x56f278e0u);
      swat3_canvas_fill_rect(c, cx, cy + 5 * sc,  sc, 6 * sc, 0x56f278e0u);
      swat3_canvas_fill_rect(c, cx, cy, sc, sc, 0xff5252ffu);
    }
  } else {
    int v_thick = 16 * sc;
    swat3_canvas_fill_rect(c, 0, 0, c->w, v_thick, 0x60080868u);
    swat3_canvas_fill_rect(c, 0, (int)c->h - v_thick, c->w, v_thick, 0x60080868u);
    swat3_canvas_fill_rect(c, 0, v_thick, v_thick, (int)c->h - 2 * v_thick, 0x60080868u);
    swat3_canvas_fill_rect(c, (int)c->w - v_thick, v_thick, v_thick, (int)c->h - 2 * v_thick, 0x60080868u);

    const char *banner = "OFFICER DOWN - MISSION FAILED  [R] RESTART  [ESC] MENU";
    int banner_len = (int)strlen(banner);
    int char_w = 6 * sc;
    int banner_w = banner_len * char_w;
    int bx = cx - banner_w / 2;
    int by_pos = pad + 78 * sc;
    swat3_canvas_fill_rect(c, bx - 12 * sc, by_pos - 6 * sc, banner_w + 24 * sc, 20 * sc, 0x800000d0u);
    swat3_canvas_stroke_rect(c, bx - 12 * sc, by_pos - 6 * sc, banner_w + 24 * sc, 20 * sc, 0xff3030ffu);
    draw_text_clipped(c, bx, by_pos, sc, 0xffffffffu, c->w, banner);
  }

  /* Bottom-left: Mission & Arrest Progress */
  int objective_row = 12 * sc * ((sim->evidence_required != 0) + (sim->required_devices != 0) +
                                 (sim->mission_exit_cell != 0));
  int progress_y = by - objective_row;
  /* 43 glyphs including LIGHT:OFF, plus inset/shadow/border. */
  swat3_canvas_fill_rect(c, pad, progress_y, 360 * sc, 32 * sc + objective_row, 0x081322c8u);
  swat3_canvas_stroke_rect(c, pad, progress_y, 360 * sc, 32 * sc + objective_row, 0x3b6e9effu);
  snprintf(hdr, sizeof hdr, "SUSPECTS: %d/%d  CIVILIANS: %d/%d",
           sim->score.suspects_arrested + sim->score.suspects_neutralized,
           sim->score.suspects_total,
           sim->score.hostages_rescued + sim->score.civilians_rescued,
           sim->score.hostages_total + sim->score.civilians_total);
  swat3_canvas_draw_text(c, pad + 6 * sc, progress_y + 6 * sc, sc, 0xe2eef8ffu, hdr);
  int detail_y = progress_y + 18 * sc;
  if (sim->evidence_required) {
    snprintf(hdr, sizeof hdr, "EVIDENCE: %d/%d  [%.9s] SECURE", sim->score.evidence_secured,
             sim->evidence_required, key_hint(settings, SWAT3_KEY_USE));
    swat3_canvas_draw_text(c, pad + 6 * sc, detail_y, sc, 0xf2c94cffu, hdr);
    detail_y += 12 * sc;
  }
  if (sim->required_devices) {
    int ready = (sim->disarmed_devices & sim->required_devices) == sim->required_devices;
    snprintf(hdr, sizeof hdr, ready ? "EQUIPMENT SECURED" : "SECURE EQUIPMENT [%.7s/%.7s]",
             key_hint(settings, SWAT3_KEY_UTIL_TOOLKIT), key_hint(settings, SWAT3_KEY_UTIL_USE));
    draw_text_clipped(c, pad + 6 * sc, detail_y, sc, 0xf2c94cffu, 348 * sc, hdr);
    detail_y += 12 * sc;
  }
  if (sim->mission_exit_cell > 0 && sim->mission_exit_cell <= sim->sa.ncells) {
    const char *exit_name = sim->sa.cells[sim->mission_exit_cell - 1].name;
    snprintf(hdr, sizeof hdr, "EXTRACTION %s", exit_name);
    draw_text_clipped(c, pad + 6 * sc, detail_y, sc, 0xf2c94cffu, 348 * sc, hdr);
  }
  draw_text_clipped(c, pad + 6 * sc, by + 18 * sc, sc, 0x9ec5e8ffu, 348 * sc, bot_hint);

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

    if (c->h >= 240 && local.kit.active_util < SWAT3_EXT_UTIL_TOTAL) {
      int uy = by - 15 * sc;
      swat3_canvas_fill_rect(c, ax, uy, aw, 13 * sc, 0x081322c0u);
      swat3_canvas_stroke_rect(c, ax, uy, aw, 13 * sc, 0x2d5378ffu);
      if (local.kit.active_util == SWAT3_EXT_UTIL_STINGER) {
        snprintf(hdr, sizeof hdr, "UTIL: Stinger x%u", (unsigned)local.kit.stingers);
      } else if (local.kit.active_util == SWAT3_EXT_UTIL_WEDGE) {
        snprintf(hdr, sizeof hdr, "UTIL: Door Wedge x%u",
                 (unsigned)(local.kit.wedges & 0x7fu));
      } else {
        snprintf(hdr, sizeof hdr, "UTIL: %s x%u%s",
                 ui_util_label(sim, (enum swat3_util_id)local.kit.active_util),
                 (unsigned)local.kit.util_counts[local.kit.active_util],
                 (local.kit.active_util == SWAT3_UTIL_OPTIWAND && local.kit.optiwand_active)
                 ? " [ON]" : "");
      }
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

  if (ui->weapon_tray_open && !asset_hud) {
    const struct swat3_hud_role_table *rt = sim->hud_cat
        ? swat3_hud_role_get(sim->hud_cat, hud_role) : NULL;
    if (rt && rt->nbuttons > 0) {
      for (size_t i = 0; i < rt->nbuttons; i++) {
        const struct swat3_hud_button_def *btn = &rt->buttons[i];
        struct swat3_hud_button_state bst;
        swat3_hud_eval_button(sim, &local, btn, &bst);
        int bx = cx + btn->x_off - 42;
        int tby = cy + btn->y_off - 10;
        if (bx < 4) bx = 4;
        if (tby < 4) tby = 4;
        if (bx + 84 > (int)c->w - 4) bx = (int)c->w - 88;
        if (tby + 20 > (int)c->h - 4) tby = (int)c->h - 24;
        uint32_t edge = bst.active ? 0xf2c94cffu : (bst.available ? 0x56ccf2ffu : 0x506070ffu);
        swat3_canvas_fill_rect(c, bx, tby, 84, 20, 0x071220d8u);
        swat3_canvas_stroke_rect(c, bx, tby, 84, 20, edge);
        char btxt[40];
        snprintf(btxt, sizeof btxt, "%.9s:%d", btn->name, (int)bst.count);
        draw_text_clipped(c, bx + 4, tby + 6, 1, edge, 76, btxt);
      }
    } else {
      int tw = 240 * sc, th = 30 * sc;
      int tx = cx - tw / 2, ty = cy - th / 2;
      swat3_canvas_fill_rect(c, tx, ty, tw, th, 0x071220d8u);
      swat3_canvas_stroke_rect(c, tx, ty, tw, th, 0xf2c94cffu);
      snprintf(hdr, sizeof hdr, "[%s] PRI  [%s] SEC  BANG:%d",
               key_hint(settings, SWAT3_KEY_GUN1), key_hint(settings, SWAT3_KEY_GUN2),
               local.kit.flashbangs);
      draw_text_clipped(c, tx + 6 * sc, ty + 11 * sc, sc, 0xf2c94cffu, tw - 12 * sc, hdr);
    }
  }

  if (!asset_hud && sim->mp_cat && sim->mp_cat->nchat_feed > 0u) {
    int shown = 0;
    size_t start = sim->mp_cat->nchat_feed > 4u ? sim->mp_cat->nchat_feed - 4u : 0u;
    for (size_t i = start; i < sim->mp_cat->nchat_feed; i++) {
      if (sim->tick >= sim->mp_cat->chat_feed_tick[i] &&
          sim->tick - sim->mp_cat->chat_feed_tick[i] <= 300u) {
        int fy = progress_y - 12 * sc * (shown + 1);
        if (fy >= pad + status_height + 4 * sc) {
          draw_text_clipped(c, pad, fy, sc, 0x9ec5e8ffu, (int)c->w - 2 * pad,
                            sim->mp_cat->chat_feed[i]);
          shown++;
        }
      }
    }
  }

  if (objective_markers)
    draw_swat4_mp_objective_markers(c, &cb, sim, ui->local_slot);

  if (ui->scoreboard_open && (has_network_session(ui) || sim->mp.active_slots > 0u)) {
    const int sb_sc = (c->h >= 420 && sc > 1) ? 2 : 1;
    int order[SWAT3_NET_MAX_PLAYERS];
    size_t nslots = 0u;
    if (sim->mp.active_slots > 0u) {
      swat3_mp_rank_slots(sim, order, &nslots);
    } else {
      int cap = has_network_session(ui) ? swat3_net_host_capacity(ui->net) : 5;
      if (cap < 2) cap = 2;
      if (cap > SWAT3_NET_MAX_PLAYERS) cap = SWAT3_NET_MAX_PLAYERS;
      nslots = (size_t)cap;
      for (size_t i = 0; i < nslots; i++)
        order[i] = (int)i;
    }
    const enum swat3_mp_gamemode sb_mode = (enum swat3_mp_gamemode)(
        sim->mp.active_slots > 0u
        ? (sim->mp.gamemode < SWAT3_MP_MODE_COUNT ? sim->mp.gamemode : SWAT3_SIM_MP_COOP)
        : swat3_net_gamemode(ui->net));
    const int is_team = swat3_mp_is_team_mode((enum swat3_sim_mp_mode)sb_mode);
    const int is_swat4 = swat3_mp_is_swat4_mode((enum swat3_sim_mp_mode)sb_mode);
    const int is_lms = sb_mode == SWAT3_MP_LAST_MAN_STANDING;
    const int max_rows = (int)c->h < 280 ? 5 : 10;
    const int vis_rows = (int)nslots < max_rows ? (int)nslots : max_rows;
    const int sb_w = SDL_min((int)c->w - 16, 300 * sb_sc);
    const int row_h = 11 * sb_sc;
    const int hdr_h = (is_team ? 26 : 16) * sb_sc;
    const int sb_h = hdr_h + (vis_rows + 2) * row_h + 6 * sb_sc;
    const int sbx = ((int)c->w - sb_w) / 2;
    const int sby = ((int)c->h - sb_h) / 2;
    swat3_canvas_fill_rect(c, sbx, sby, sb_w, sb_h, 0x071220e8u);
    swat3_canvas_stroke_rect(c, sbx, sby, sb_w, sb_h, 0xf2c94cffu);
    snprintf(hdr, sizeof hdr, "%s  %02u:%02u",
             swat3_net_gamemode_name(sb_mode),
             (unsigned)(sim->mp.match_sec / 60u),
             (unsigned)(sim->mp.match_sec % 60u));
    draw_text_clipped(c, sbx + 6 * sb_sc, sby + 4 * sb_sc, sb_sc,
                      0xf2c94cffu, sb_w - 12 * sb_sc, hdr);
    int ycur = sby + 16 * sb_sc;
    if (is_team) {
      snprintf(hdr, sizeof hdr, is_swat4 ? "SWAT %d - %d SUSPECTS" : "GOOD: %d   BAD: %d",
               (int)sim->mp.team_score[0], (int)sim->mp.team_score[1]);
      draw_text_clipped(c, sbx + 6 * sb_sc, ycur, sb_sc, 0x56ccf2ffu, sb_w - 12 * sb_sc, hdr);
      ycur += 10 * sb_sc;
    }
    draw_text_clipped(c, sbx + 6 * sb_sc, ycur, sb_sc, 0x9ec5e8ffu, sb_w - 12 * sb_sc,
                      is_lms ? "PLY  TEAM  ALIVE  LIVES  EVAC"
                             : "PLY  TEAM  SCORE  K/D    EVAC");
    ycur += row_h;
    for (int r = 0; r < vis_rows; r++) {
      const int sl = order[r];
      const struct swat3_mp_slot_state *st = &sim->mp.slots[sl];
      const char *tstr = is_swat4 ? (st->team ? "SUSP" : "SWAT")
                       : is_team ? (st->team ? "BAD " : "GOOD") : "SWAT";
      if (is_lms) {
        snprintf(hdr, sizeof hdr, "P%-2d  %s  %4us  %5u  %4u",
                 sl + 1, tstr, (unsigned)st->alive_sec,
                 (unsigned)st->lives_left, (unsigned)st->evacs);
      } else {
        snprintf(hdr, sizeof hdr, "P%-2d  %s  %5d  %u/%-3u %4u",
                 sl + 1, tstr, (int)st->score,
                 (unsigned)st->good_kills, (unsigned)st->deaths,
                 (unsigned)st->evacs);
      }
      uint32_t col = (sl == ui->local_slot) ? 0xf2c94cffu : 0xdde8f5ffu;
      draw_text_clipped(c, sbx + 6 * sb_sc, ycur + r * row_h, sb_sc, col,
                        sb_w - 12 * sb_sc, hdr);
    }
  }
  if (output->hud_overlay_only && can_skip) {
    ui->hud_nonempty_bands = 0;
    if (output->h <= 1024) {
      unsigned nbands = (output->h + 15u) / 16u;
      struct hud_band_scan scan = { .canvas = output, .occupied = {0} };
      swat3_raster_parallel_for(nbands, hud_scan_bands, &scan);
      for (unsigned i = 0; i < nbands; i++)
        if (scan.occupied[i]) ui->hud_nonempty_bands |= UINT64_C(1) << i;
    }
    ui->hud_cache_sig = hud_sig;
    ui->hud_cache_valid = 1;
    ui->hud_band_mask_valid = output->h <= 1024;
  } else {
    ui->hud_cache_valid = 0;
    ui->hud_band_mask_valid = 0;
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

static void render_mission_menu(struct swat3_ui *ui, const struct swat3_sim *sim,
                                struct swat3_canvas *c, struct swat3_tex_cache *tc)
{
  const int network = has_network_session(ui);
  const int confirm = ui->screen == SWAT3_UI_CONFIRM_RESTART;
  int mm_ids[MISSION_MENU_COUNT];
  const int mm_count = mission_menu_buttons_list(ui, sim, mm_ids);
  const int scale = c->w >= 640 && c->h >= 360 ? 2 : 1;
  const struct swat3_image *prompt_bg = (tc && tc->vfs)
      ? swat3_tex_cache_get(tc, confirm
          ? "SWATDATA/Shellart/Prompts/YesNo/YesNoPrompt.bmp"
          : "SWATDATA/Shellart/Prompts/Quit/Quit_background.bmp", 1)
      : NULL;
  const int width = prompt_bg
      ? SDL_min((int)c->w * 9 / 10, (int)prompt_bg->w * (c->w >= 1200 ? 2 : 1))
      : ((int)c->w < 200 * scale ? (int)c->w * 9 / 10 : 200 * scale);
  const int height = prompt_bg
      ? SDL_max((int)prompt_bg->h * (c->h >= 900 ? 2 : 1),
                (confirm ? 110 : 28 * mm_count + 48))
      : ((confirm ? 80 : 20 * mm_count + 38) * scale);
  const int x = ((int)c->w - width) / 2;
  const int y = ((int)c->h - height) / 2;
  const int pad = prompt_bg ? (width >= 260 ? 20 : 12) : 8 * scale;
  const int row = prompt_bg ? (y + (confirm ? height * 58 / 100 : 40)) : (y + 32 * scale);
  const int row_width = width - 2 * pad;
  const int row_height = prompt_bg ? SDL_min(24, (height - (row - y) - 14) / (confirm ? 1 : mm_count) - 4) : 17 * scale;

  swat3_canvas_fill_rect(c, 0, 0, (int)c->w, (int)c->h, 0x060d1878u);
  if (prompt_bg) {
    swat3_canvas_blit_scaled(c, prompt_bg, x, y, width, height, 1);
  } else {
    swat3_canvas_fill_rect(c, x, y, width, height, 0x081322f8u);
    swat3_canvas_stroke_rect(c, x, y, width, height, 0x4b79a6ffu);
  }
  const char *title = confirm ? "RESTART MISSION?" : network ? "SESSION MENU" : "MISSION PAUSED";
  draw_text_clipped(c, x + pad, y + (prompt_bg ? 12 : pad), prompt_bg ? 1 : scale,
                    0xf2c94cffu, row_width, title);
  const char *hint = confirm ? (ui->launch_failed ? "Could not reload."
                                                 : "Attempt will reset.")
                             : network ? "The session is still running." : NULL;
  if (hint)
    draw_text_clipped(c, x + pad, y + (prompt_bg ? 26 : 20 * scale), 1, 0xdde8f5ffu, row_width, hint);
  if (confirm) {
    int cw = (row_width - 12) / 2;
    const struct swat3_image *no_s = (tc && tc->vfs)
        ? swat3_tex_cache_get(tc, "SWATDATA/Shellart/Prompts/YesNo/NO_STRIP.BMP", 1) : NULL;
    const struct swat3_image *yes_s = (tc && tc->vfs)
        ? swat3_tex_cache_get(tc, "SWATDATA/Shellart/Prompts/YesNo/Yes_strip.bmp", 1) : NULL;
    if (prompt_bg && no_s && yes_s && no_s->w % 3u == 0u && yes_s->w % 3u == 0u) {
      int bw = (int)(no_s->w / 3u), bh = (int)no_s->h;
      int bx0 = x + pad + (cw - bw) / 2;
      int bx1 = x + pad + cw + 12 + (cw - bw) / 2;
      add_btn(ui, 0, bx0, row, bw, bh, "");
      swat3_canvas_blit_region_scaled(c, no_s, ui->selected_idx == 0 ? (no_s->w / 3u) : 0u,
                                      0u, no_s->w / 3u, no_s->h, bx0, row, bw, bh, 1);
      add_btn(ui, 1, bx1, row, bw, bh, "");
      swat3_canvas_blit_region_scaled(c, yes_s, ui->selected_idx == 1 ? (yes_s->w / 3u) : 0u,
                                      0u, yes_s->w / 3u, yes_s->h, bx1, row, bw, bh, 1);
      return;
    }
    add_btn(ui, 0, x + pad, row, row_width, row_height, "CANCEL");
    add_btn(ui, 1, x + pad, row + 20 * scale, row_width, row_height, "RESTART");
  } else {
    const char *end_label = !network ? "END MISSION" :
                            swat3_net_mode(ui->net) == SWAT3_NET_HOST ? "END SESSION" : "LEAVE SESSION";
    int step_y = prompt_bg ? (row_height + 4) : (20 * scale);
    for (int i = 0; i < mm_count; i++) {
      const char *lbl = "RESUME";
      if (mm_ids[i] == MISSION_MENU_OPTIONS) lbl = "OPTIONS";
      else if (mm_ids[i] == MISSION_MENU_RESTART) lbl = "RESTART MISSION";
      else if (mm_ids[i] == MISSION_MENU_ASSUME_AI) lbl = "ASSUME AI";
      else if (mm_ids[i] == MISSION_MENU_OBSERVE) lbl = "OBSERVE";
      else if (mm_ids[i] == MISSION_MENU_END) lbl = end_label;
      add_btn(ui, mm_ids[i], x + pad, row + step_y * i, row_width, row_height, lbl);
    }
  }
  draw_btns(ui, c, prompt_bg ? 1 : scale);
}

static void draw_coop_report_row(struct swat3_canvas *canvas, int x, int y, int width, int height,
                                  const char *name, const struct swat3_officer_report *report,
                                  const char *status, int local)
{
  const int offsets[] = {0, width * 40 / 100, width * 56 / 100,
                        width * 72 / 100, width * 85 / 100, width};
  char custody[6], evidence[6], devices[6];
  const char *columns[] = {"Officer", "Custody", "Evidence", "Devices", "State"};
  if (width < 400) {
    columns[1] = "Held";
    columns[2] = "Evid.";
    columns[3] = "Dev.";
  }
  if (report) {
    snprintf(custody, sizeof custody, "%u", (unsigned)report->custody);
    snprintf(evidence, sizeof evidence, "%u", (unsigned)report->evidence);
    snprintf(devices, sizeof devices, "%u", (unsigned)report->devices);
    columns[0] = name;
    columns[1] = custody;
    columns[2] = evidence;
    columns[3] = devices;
    columns[4] = status;
  }
  if (!report || local)
    swat3_canvas_fill_rect(canvas, x, y, width, height, report ? 0x214057ffu : 0x12263bffu);
  const uint32_t color = !report ? 0x9ec5e8ffu : local ? 0xf2c94cffu : 0xdde8f5ffu;
  const int text_y = y + (height - 8) / 2;
  for (size_t i = 0; i < sizeof columns / sizeof columns[0]; i++)
    draw_text_clipped(canvas, x + offsets[i] + 2, text_y, 1, color,
                      offsets[i + 1] - offsets[i] - 3, columns[i]);
}

static void draw_coop_officer_report(struct swat3_canvas *canvas, const struct swat3_ui *ui,
                                     const struct swat3_sim *sim, int x, int y, int width, int row)
{
  char lead[32] = "Lead";
  const unsigned lead_id = sim->player.officer_id;
  if (sim->roster.officers && lead_id && lead_id < SWAT3_ROSTER_COUNT &&
      sim->roster.officers[lead_id].last[0])
    snprintf(lead, sizeof lead, "%.30s", sim->roster.officers[lead_id].last);

  draw_coop_report_row(canvas, x, y, width, row, NULL, NULL, NULL, 0);
  y += row;
  const int lead_health = sim->player.health;
  draw_coop_report_row(canvas, x, y, width, row, lead, &sim->player.report,
                       lead_health <= 0 ? "Down" : lead_health < 100 ? "Hurt" : "Fit", ui->local_slot == 0);
  int slot = 0;
  for (size_t i = 0; i < sim->nnpcs && slot + 1 < SWAT3_NET_MAX_PLAYERS; i++) {
    const struct swat3_npc *officer = &sim->npcs[i];
    if (!officer->active || officer->role != SWAT3_ROLE_OFFICER)
      continue;
    slot++;
    y += row;
    const int down = officer->health <= 0 || officer->state == SWAT3_NPC_INCAPACITATED;
    draw_coop_report_row(canvas, x, y, width, row, officer->name, &officer->report,
                         down ? "Down" : officer->health < 100 ? "Hurt" : "Fit", ui->local_slot == slot);
  }
}

int swat3_ui_key_up(struct swat3_ui *ui, const struct swat3_settings *settings,
                    int scancode)
{
  (void)settings;
  if (!ui)
    return 0;
  if (scancode == SDL_SCANCODE_PRINTSCREEN) {
    ui->console.screenshot_requested = 1;
    return 1;
  }
  return 0;
}

int swat3_ui_consume_screenshot(struct swat3_ui *ui, char *out_name, size_t cap)
{
  if (!ui || !ui->console.screenshot_requested)
    return 0;
  ui->console.screenshot_requested = 0;
  ui->console.screenshot_seq++;
  if (out_name && cap > 0)
    snprintf(out_name, cap, "swat3shot_%04u.png", (unsigned)ui->console.screenshot_seq);
  return 1;
}

void swat3_ui_render_world_interp(struct swat3_ui *ui, const struct swat3_sim *sim,
                                 const struct swat3_settings *settings,
                                 struct swat3_canvas *c, struct swat3_canvas *world,
                                 struct swat3_tex_cache *tc,
                                 const struct swat3_scene_sprite_state *sprite_states,
                                 double alpha)
{
  if (!ui || !c)
    return;
  c->world_gl_tex = 0;
  if (!c->hud_overlay_only || ui->screen != SWAT3_UI_IN_GAME || ui->console.open) {
    ui->hud_cache_valid = 0;
    ui->hud_band_mask_valid = 0;
  }
  if (ui->screen != SWAT3_UI_IN_GAME)
    c->hud_overlay_only = 0;
  ui->nbtns = 0;
  ui->btns_screen = ui->screen;
  if (ui->last_w != (int)c->w || ui->last_h != (int)c->h)
    ui->briefing_scroll = 0;
  ui->last_w = (int)c->w;
  ui->last_h = (int)c->h;

  if (ui->screen == SWAT3_UI_IN_GAME || ui->screen == SWAT3_UI_MISSION_MENU ||
      ui->screen == SWAT3_UI_CONFIRM_RESTART) {
    render_in_game(ui, sim, settings, c, world, tc, sprite_states, alpha);
    if (ui->screen != SWAT3_UI_IN_GAME)
      render_mission_menu(ui, sim, c, tc);
  if (ui->console.open)
    swat3_console_render(&ui->console, c);
  if (draw_profile.active) {
    draw_profile.hud += SDL_GetPerformanceCounter() - draw_profile.hud_start;
    if (++draw_profile.frames == 30) {
      double ms = 1000.0 / (double)SDL_GetPerformanceFrequency() / 30.0;
      fprintf(stderr, "SWAT3_DRAW_PROFILE frames=30 mirror_ms=%.3f gpu_submit_ms=%.3f actors_ms=%.3f skin_ms=%.3f draw_gsm_ms=%.3f occl_ms=%.3f hud_ms=%.3f direct_frames=%u avg_dyn_tris=%.1f\n",
              draw_profile.mirror * ms, draw_profile.submit * ms, draw_profile.actors * ms,
              draw_profile.skin * ms, draw_profile.draw_gsm * ms,
              draw_profile.occl * ms, draw_profile.hud * ms, draw_profile.direct_frames,
              (double)draw_profile.tris / 30.0);
      memset(&draw_profile, 0, sizeof draw_profile);
    }
    draw_profile.active = 0;
  }
  return;
}

int sc = (c->w >= 640) ? 2 : 1;
  int bx = (int)c->w / 10;
  int bw = (int)c->w * 56 / 100;
  if (bw < 140) bw = (int)c->w - 20;
  int bh = 22 * sc;

  if (ui->screen == SWAT3_UI_MOVIE_PLAYING) {
    swat3_canvas_clear(c, 0x04070cffu);
    if (ui->movie_rgba && ui->movie_w > 0 && ui->movie_h > 0) {
      int maxw = (int)c->w;
      int maxh = (int)c->h > 24 ? (int)c->h - 20 : (int)c->h;
      int dw = maxw;
      int dh = (int)(((int64_t)dw * (int64_t)ui->movie_h) / (int)ui->movie_w);
      if (dh > maxh) {
        dh = maxh;
        dw = (int)(((int64_t)dh * (int64_t)ui->movie_w) / (int)ui->movie_h);
      }
      if (dw < 1) dw = 1;
      if (dh < 1) dh = 1;
      int dx = ((int)c->w - dw) / 2;
      int dy = (maxh - dh) / 2;
      int sx0 = dx < 0 ? -dx : 0;
      int sy0 = dy < 0 ? -dy : 0;
      int sx1 = dx + dw > (int)c->w ? (int)c->w - dx : dw;
      int sy1 = dy + dh > (int)c->h ? (int)c->h - dy : dh;
      for (int py = sy0; py < sy1; py++) {
        const unsigned iy = ((unsigned)py * ui->movie_h) / (unsigned)dh;
        const uint32_t *src = ui->movie_rgba + (size_t)iy * (size_t)ui->movie_w;
        uint32_t *dst = c->fb + (size_t)(dy + py) * (size_t)c->w + (size_t)dx;
        for (int px = sx0; px < sx1; px++) {
          const unsigned ix = ((unsigned)px * ui->movie_w) / (unsigned)dw;
          dst[px] = src[ix];
        }
      }
    } else {
      draw_text_clipped(c, 16, (int)c->h / 2 - 8, 1, 0xf2c94cffu, (int)c->w - 32,
                        ui->movie_name[0] ? ui->movie_name : "LOADING MOVIE...");
    }
    draw_text_clipped(c, 10, (int)c->h - 14, 1, 0xa8ccf0ffu, (int)c->w - 20,
                      "PRESS ESC / ENTER / SPACE OR CLICK TO SKIP");
  } else if (ui->screen == SWAT3_UI_MOVIE_UNAVAILABLE) {
    swat3_canvas_clear(c, 0x081322ff);
    swat3_canvas_draw_text(c, bx, (int)c->h/4, sc, 0xf2c94cff,
                           "MOVIE UNAVAILABLE");
    draw_wrapped_text(c, bx, (int)c->h/4 + 30*sc, (int)c->w-2*bx,
                  1, 0xdde8f5ff, ui->movie_name, 0, 11);
    draw_wrapped_text(c, bx, (int)c->h/2, (int)c->w-2*bx,
                  1, 0xdde8f5ff, "This movie cannot be played. You can continue without it.", 0, 11);
    add_btn(ui, 0, bx, (int)c->h*3/4, bw, bh, "CONTINUE");
    draw_btns(ui,c,sc);
  } else if (ui->screen == SWAT3_UI_EDUCATION) {
    if (!draw_shell_bg(c, tc, "SWATDATA/Shellart/Education/Educ_M_Background.bmp"))
      (void)draw_shell_bg(c, tc, "SWATDATA/Shellart/MainMenu/menumenu_background.bmp");
    int epad = (int)c->h >= 360 ? 18 : 6;
    int ebh = (int)c->h >= 360 ? 22 : 16;
    int in_x = epad + 10;
    int in_w = (int)c->w - epad * 2 - 20;
    swat3_canvas_fill_rect(c, epad, epad, (int)c->w - epad * 2, (int)c->h - epad * 2, 0x081322c8u);
    swat3_canvas_stroke_rect(c, epad, epad, (int)c->w - epad * 2, (int)c->h - epad * 2, 0x4b79a6ffu);
    draw_text_clipped(c, in_x, epad + 6, sc, 0xf2c94cffu, in_w, "TACTICAL EDUCATION");
    size_t ntopics = swat3_ui_education_count();
    size_t cur = ntopics ? ((size_t)ui->educ_cursor % ntopics) : 0u;
    char hdr_buf[128];
    snprintf(hdr_buf, sizeof hdr_buf, "[%zu/%zu] %s", cur + 1u, ntopics,
             k_education_topics[cur].title);
    int top_y = epad + 10 + 11 * sc;
    draw_text_clipped(c, in_x, top_y, 1, 0x6fcf97ffu, in_w, hdr_buf);
    const char *body = (sim && sim->text)
        ? swat3_text_find(sim->text, k_education_topics[cur].text_key) : NULL;
    if (!body || !*body)
      body = k_education_topics[cur].fallback;
    int row2_y = (int)c->h - epad - ebh - 6;
    int row1_y = row2_y - ebh - 5;
    int text_y = top_y + 14;
    int text_h = row1_y - text_y - 6;
    int max_lines = text_h > 11 ? text_h / 11 : 1;
    int rows = draw_wrapped_text(c, in_x, text_y, in_w, 1, 0xdde8f5ffu, body,
                                 ui->educ_scroll, max_lines);
    ui->educ_scroll_max = rows > max_lines ? (rows - max_lines) : 0;
    if (ui->educ_scroll > ui->educ_scroll_max)
      ui->educ_scroll = ui->educ_scroll_max;
    int ids[5];
    int nb = education_buttons_list(ui, ids);
    int top_cnt = (nb > 2) ? (nb - 2) : nb;
    int w_top = (in_w - (top_cnt - 1) * 6) / (top_cnt > 0 ? top_cnt : 1);
    for (int i = 0; i < top_cnt; i++) {
      const char *lbl = ids[i] == EDUC_PREV ? "< PREV"
                      : ids[i] == EDUC_NEXT ? "NEXT >" : "PLAY VIDEO";
      add_btn(ui, ids[i], in_x + i * (w_top + 6), row1_y, w_top, ebh, lbl);
    }
    int bot_cnt = nb - top_cnt;
    if (bot_cnt > 0) {
      int w_bot = (in_w - (bot_cnt - 1) * 6) / bot_cnt;
      for (int i = 0; i < bot_cnt; i++) {
        int id = ids[top_cnt + i];
        const char *lbl = (id == EDUC_TRAINING)
            ? ((int)c->w >= 400 ? "TRAINING (MISSIONW)" : "TRAINING") : "BACK";
        add_btn(ui, id, in_x + i * (w_bot + 6), row2_y, w_bot, ebh, lbl);
      }
    }
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_CREDITS) {
    if (!draw_shell_bg(c, tc, "SWATDATA/Shellart/Prompts/Credits/credits_background.bmp"))
      (void)draw_shell_bg(c, tc, "SWATDATA/Shellart/MainMenu/menumenu_background.bmp");
    int cpad = (int)c->h >= 360 ? 18 : 6;
    int cbh = (int)c->h >= 360 ? 22 : 16;
    int in_x = cpad + 10;
    int in_w = (int)c->w - cpad * 2 - 20;
    swat3_canvas_fill_rect(c, cpad, cpad, (int)c->w - cpad * 2, (int)c->h - cpad * 2, 0x081322c8u);
    swat3_canvas_stroke_rect(c, cpad, cpad, (int)c->w - cpad * 2, (int)c->h - cpad * 2, 0x4b79a6ffu);
    draw_text_clipped(c, in_x, cpad + 6, sc, 0xf2c94cffu, in_w, "SWAT 3 CREDITS");
    int list_y = cpad + 12 + 11 * sc;
    int btn_y = (int)c->h - cpad - cbh - 6;
    int vis_rows = (btn_y - list_y - 6) / 11;
    if (vis_rows < 3) vis_rows = 3;
    static const struct { uint8_t heading; const char *text; } k_builtin_credits[] = {
      {1, "SWAT 3: CLOSE QUARTERS BATTLE (GOTY)"},
      {0, "Sierra Studios / Sierra Northwest (1999-2001)"},
      {0, "LAPD Metropolitan Division D-Platoon Consultants"},
      {1, "SWAT3-PORT & SWAT 4 GOLD CLEAN-ROOM C11 ENGINE"},
      {0, "Pure C11 / SDL2 / Software + GLES2 Rasterizer"},
      {0, "Linux x86_64 & Khadas VIM1S ARM64 Cross-Platform"},
      {0, "4-5-Player SWAT3 Co-op & 10-Man SWAT4 Gold Support"},
      {0, "Software Indeo 5 / AVI Decoder via Runtime libav"}
    };
    const int use_retail = (sim && sim->has_credits && sim->credits.nlines > 0u);
    const size_t total = use_retail
        ? sim->credits.nlines
        : (sizeof k_builtin_credits / sizeof k_builtin_credits[0]);
    int max_scroll = ((int)total > vis_rows) ? ((int)total - vis_rows) : 0;
    if (ui->credits_scroll < 0) ui->credits_scroll = 0;
    if (ui->credits_scroll > max_scroll) ui->credits_scroll = max_scroll;
    for (int r = 0; r < vis_rows && (size_t)(ui->credits_scroll + r) < total; r++) {
      size_t idx = (size_t)(ui->credits_scroll + r);
      const int is_hdr = use_retail
          ? (sim->credits.lines[idx].kind == SWAT3_CREDIT_HEADING)
          : (int)k_builtin_credits[idx].heading;
      const char *ln_txt = use_retail
          ? sim->credits.lines[idx].text : k_builtin_credits[idx].text;
      if (ln_txt && *ln_txt)
        draw_text_clipped(c, in_x, list_y + r * 11, 1,
                          is_hdr ? 0xf2c94cffu : 0xdde8f5ffu, in_w, ln_txt);
    }
    int w3 = (in_w - 12) / 3;
    add_btn(ui, 0, in_x, btn_y, w3, cbh, "UP");
    add_btn(ui, 1, in_x + w3 + 6, btn_y, w3, cbh, "DOWN");
    add_btn(ui, 2, in_x + (w3 + 6) * 2, btn_y, w3, cbh, "BACK");
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_LOADING_MISSION) {
    const char *map_n = (sim && ui->mission_cursor < sim->nmissions)
                        ? sim->missions[ui->mission_cursor].map_name : "";
    const char *title = "";
    if (sim && ui->scenario_cursor > 0 && (size_t)(ui->scenario_cursor - 1) < sim->nscenario_defs)
      title = sim->scenario_defs[ui->scenario_cursor - 1].name;
    else if (sim && ui->mission_cursor < sim->nmissions)
      title = sim->missions[ui->mission_cursor].title;
    const int is_night = (map_n && (strstr(map_n, "Night") || strstr(map_n, "night") ||
        !ui_ieq(map_n, "missiona")) && !ui_ieq(map_n, "SP-Training") && !ui_ieq(map_n, "MissionW"));
    const char *van_path = is_night ? "SWATDATA/Shellart/PreAssault/swat_van_NIGHT.bmp"
                                    : "SWATDATA/Shellart/PreAssault/swat_van_DAY.bmp";
    if (!draw_shell_bg(c, tc, van_path))
      (void)draw_shell_bg(c, tc, "SWATDATA/Shellart/PreAssault/PreBriefing/PreBrief_background.bmp");
    const int bar_h = 68;
    const struct swat3_image *bullet = (tc && tc->vfs)
        ? swat3_tex_cache_get(tc, "SWATDATA/Shellart/Load_Bullet.bmp", 1) : NULL;
    swat3_canvas_fill_rect(c, 0, (int)c->h - bar_h, (int)c->w, bar_h, 0x060b12d4u);
    swat3_canvas_stroke_rect(c, 12, (int)c->h - bar_h + 6, (int)c->w - 24, bar_h - 12, 0x4b79a6ffu);
    int tx = 22;
    if (bullet && bullet->w && bullet->h) {
      swat3_canvas_blit_scaled(c, bullet, tx, (int)c->h - bar_h + (bar_h - (int)bullet->h) / 2,
                               (int)bullet->w, (int)bullet->h, 1);
      tx += (int)bullet->w + 10;
    }
    draw_text_clipped(c, tx, (int)c->h - bar_h + 14, sc, 0xf2c94cffu,
                      (int)c->w - tx - 22, "LOADING MISSION");
    draw_text_clipped(c, tx, (int)c->h - bar_h + 38, 1, 0xdde8f5ffu,
                      (int)c->w - tx - 22, title);
  } else if (ui->screen == SWAT3_UI_MAIN_MENU) {
    if (render_asset_main(ui, c, tc))
      return;
    draw_shell_bg(c, tc, "SWATDATA/Shellart/MainMenu/menumenu_background.bmp");
    swat3_canvas_fill_rect(c, bx - 10, (int)c->h / 10, (int)c->w - bx * 2 + 20,
                           34 * sc, 0x091628d8u);
    swat3_canvas_stroke_rect(c, bx - 10, (int)c->h / 10, (int)c->w - bx * 2 + 20,
                             34 * sc, 0xf2c94cffu);
    draw_text_clipped(c, bx, (int)c->h / 10 + 6 * sc, sc, 0xf2c94cffu,
                      (int)c->w - bx * 2, "SWAT 3: CLOSE QUARTERS BATTLE (GOTY)");
    draw_text_clipped(c, bx, (int)c->h / 10 + 19 * sc, 1, 0xa8ccf0ffu,
                      (int)c->w - bx * 2,
                      "LAPD METROPOLITAN DIVISION D-PLATOON | NATIVE LINUX X86_64 & ARM64 PORT");

    int y0 = (int)c->h * 32 / 100;
    char mission_label[64];
    snprintf(mission_label, sizeof mission_label, "SINGLE MISSION (%zu)",
             sim ? sim->nmissions : 0u);
    add_btn(ui, 0, bx, y0, bw, bh, mission_label);
    const char *career_label = "CAREER MODE (D-PLATOON)";
    if (ui->career.next)
      career_label = sim && ui->career.next >= swat3_sim_career_count(sim) ? "CAREER RESULTS"
                                                            : "RESUME CAREER";
    add_btn(ui, 1, bx, y0 + 1 * (bh + 8), bw, bh, career_label);
    add_btn(ui, 2, bx, y0 + 2 * (bh + 8), bw, bh, "SELF-HOSTED CO-OP / LAN");
    add_btn(ui, 3, bx, y0 + 3 * (bh + 8), bw, bh, "TACTICAL & INPUT OPTIONS");
    add_btn(ui, 4, bx, y0 + 4 * (bh + 8), bw, bh, "OVER AND OUT (EXIT)");
    draw_btns(ui, c, sc > 1 ? 2 : 1);
    draw_main_footer_badges(c, tc);
  } else if (ui->screen == SWAT3_UI_MISSION_SELECT) {
    const int s4_vis = is_swat4_visual(sim, tc);
    const int has_bg = draw_shell_bg(c, tc, "SWATDATA/Shellart/PreAssault/PreBriefing/PreBrief_background.bmp");
    const struct swat3_mission_entry *me =
        (sim && sim->nmissions > 0) ? &sim->missions[ui->mission_cursor % sim->nmissions] : NULL;

    int pad = has_bg && (int)c->w >= 640 && (int)c->h >= 400 ? ((int)c->w * 46 / 800) : 20;
    int top_pad = has_bg && (int)c->w >= 640 && (int)c->h >= 400 ? ((int)c->h * 46 / 600) : pad;
    int bot_edge = has_bg && (int)c->w >= 640 && (int)c->h >= 400 ? ((int)c->h * 484 / 600) : ((int)c->h - pad);
    swat3_canvas_fill_rect(c, pad, top_pad, (int)c->w - pad * 2, bot_edge - top_pad,
                           has_bg ? 0x081322c4u : 0x081322ddU);
    swat3_canvas_stroke_rect(c, pad, top_pad, (int)c->w - pad * 2, bot_edge - top_pad, 0x4b79a6ffu);
    if (career_complete(ui, sim)) {
      char results[96];
      swat3_canvas_draw_text(c, pad + 14, top_pad + 12, sc, 0xf2c94cffu,
                             sim->nmissions ? "CAREER COMPLETE" : "NO ASSIGNMENTS AVAILABLE");
      if (sim->nmissions) {
        snprintf(results, sizeof results, "%zu ASSIGNMENTS COMPLETED   TOTAL SCORE %d",
                 ui->career.next, ui->career.total_score);
        swat3_canvas_draw_text(c, pad + 14, top_pad + 46, 1, 0x6fcf97ffu, results);
      }
      if (ui->career.save_failed)
        swat3_canvas_draw_text(c, pad + 14, top_pad + 64, 1, 0xff9f43ffu,
                               "CAREER PROGRESS COULD NOT BE SAVED");
      add_btn(ui, 4, pad + 14, bot_edge - bh - 10, bw, bh, "BACK TO MAIN MENU");
      draw_btns(ui, c, 1);
      return;
    }
    int tab_w = (int)c->w >= 480 ? 172 : 128;
    const char *b_title = "MISSION BRIEFING & DISPATCH";
    int title_max = (int)c->w - pad * 2 - tab_w - 28;
    int title_sc = (sc > 1 && title_max >= (int)strlen(b_title) * 16) ? sc : 1;
    draw_text_clipped(c, pad + 14, top_pad + 12, title_sc, 0xf2c94cffu, title_max, b_title);
    if (ui->launch_failed)
      draw_text_clipped(c, pad + 14, top_pad + 27, 1, 0xff9f43ffu, (int)c->w - pad * 2 - 28,
                        "MISSION COULD NOT LOAD");

    static const struct shell_button brief_buttons[]={
      {2,522,509,"SWATDATA/Shellart/PreAssault/PreBriefing/PreGear_button.bmp"},
      {3,630,509,"SWATDATA/Shellart/PreAssault/PreBriefing/PreAD_button.bmp"},
      {4,59,529,"PreBrief_Metro_button.bmp"}};
    const unsigned brief_count = sizeof brief_buttons / sizeof brief_buttons[0];
    /* Mission navigation and briefing scroll can add four buttons before the shell buttons. */
    int have_brief_shell = !ui->career_active && ui->nbtns + 4 + (int)brief_count <= 16 &&
                          shell_buttons_ready(ui, tc, brief_buttons, brief_count);
    int by0 = bot_edge - (bh + 6) * (have_brief_shell ? 2 : 3) - 6;
    int hw = ((int)c->w - pad * 2 - 36) / 2;
    if (!ui->career_active) {
      add_btn(ui, 0, pad + 14, by0, hw, bh, "< PREV MISSION");
      add_btn(ui, 1, pad + 22 + hw, by0, hw, bh, "NEXT MISSION >");
    }
    ui->briefing_scroll_max = 0;
    if (me) {
      int left = pad + 14;
      int title_y = top_pad + 38;
      const struct swat3_campaign_chapter *chapter = ui->career_active
          ? swat3_sim_career_chapter(sim, ui->mission_cursor) : NULL;
      if (chapter) {
        char line[112];
        size_t number = (size_t)(chapter - sim->chapters) + 1;
        snprintf(line, sizeof line, "CHAPTER %zu / %zu  %s", number, sim->nchapters, chapter->title);
        draw_text_clipped(c, left, title_y, 1, 0xa4c3dbffu, (int)c->w - 2 * left, line);
        title_y += 14;
        if (number > 1 && chapter->first == ui->mission_cursor) {
          if (ui->career.last_score >= 0)
            snprintf(line, sizeof line, "PREVIOUS ASSIGNMENT RATING  %d / 100",
                     ui->career.last_score);
          else
            snprintf(line, sizeof line, "CAREER SCORE CARRIED FORWARD  %d",
                     ui->career.total_score);
          draw_text_clipped(c, left, title_y, 1, 0xa4c3dbffu, (int)c->w - 2 * left, line);
          title_y += 14;
        }
      }
      int title_rows = draw_wrapped_text(c, left, title_y, (int)c->w - 2 * left,
                                        1, 0x6fcf97ffu, me->title, 0, 4);
      int top = title_y + 6 + title_rows * 10;
      int sw = (int)c->w * 34 / 100;
      const char *bitmap = me->estab_bmp[0] ? me->estab_bmp : me->slide_bmp;
      const int have_s3_slide = tc && *bitmap && swat3_vfs_has_basename(tc->vfs, bitmap);
      const struct swat3_image *s4_thumb = (!have_s3_slide && s4_vis) ? s4_find_thumb_tex(tc, me->map_name) : NULL;
      const struct swat3_image *s4_plan = (!have_s3_slide && s4_vis) ? s4_find_floorplan_tex(tc, me->map_name) : NULL;
      const struct swat3_image *sl = have_s3_slide
          ? swat3_tex_cache_get(tc, bitmap, 0)
          : ((s4_thumb || s4_plan)
             ? ((ui->briefing_tab == 3 && s4_plan) ? s4_plan : (s4_thumb ? s4_thumb : s4_plan))
             : NULL);
      int sx = sl ? (int)c->w - sw - pad - 16 : (int)c->w - left;
      int visible = (by0 - top - 4) / 10;
      const char *brief_txt = (ui->scenario_cursor == 0 && ui->briefing_tab >= 1 &&
                               ui->briefing_tab <= 3 && me->intel_tabs[ui->briefing_tab - 1])
                            ? me->intel_tabs[ui->briefing_tab - 1]
                            : me->briefing;
      if (visible > 0) {
        int rows = draw_wrapped_text(c, left, top, sx - left - 8, 1, 0xdde8f5ffu,
                                     brief_txt, ui->briefing_scroll, visible);
        if (rows > visible) {
          ui->briefing_scroll_max = rows - visible;
          add_btn(ui, 5, sx, by0 - 24, sw / 2 - 2, 20, "UP");
          add_btn(ui, 6, sx + sw / 2 + 2, by0 - 24, sw / 2 - 2, 20, "DOWN");
        }
      }
      if (sl && sl->w && sl->h) {
        int available = by0 - top - (ui->briefing_scroll_max ? 28 : 4);
        if (!have_s3_slide && s4_vis && s4_thumb && s4_plan && ui->briefing_tab != 3 && available >= 150) {
          int h1 = (available - 8) / 2;
          int w1 = sw;
          int h1s = w1 * (int)s4_thumb->h / (int)s4_thumb->w;
          if (h1s > h1) { h1s = h1; w1 = h1s * (int)s4_thumb->w / (int)s4_thumb->h; }
          if (w1 > 0 && h1s > 0) {
            swat3_canvas_blit_scaled(c, s4_thumb, sx, top, w1, h1s, 0);
            swat3_canvas_stroke_rect(c, sx, top, w1, h1s, 0xf2c94cffu);
          }
          int top2 = top + h1s + 6;
          int h2 = available - h1s - 6;
          int w2 = sw;
          int h2s = w2 * (int)s4_plan->h / (int)s4_plan->w;
          if (h2s > h2) { h2s = h2; w2 = h2s * (int)s4_plan->w / (int)s4_plan->h; }
          if (w2 > 0 && h2s > 0) {
            swat3_canvas_blit_scaled(c, s4_plan, sx, top2, w2, h2s, 0);
            swat3_canvas_stroke_rect(c, sx, top2, w2, h2s, 0x56ccf2ffu);
          }
        } else {
          int sh = sw * (int)sl->h / (int)sl->w;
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
    }

    draw_btns(ui,c,1);

    int used_shell = have_brief_shell && shell_buttons(ui, c, tc, brief_buttons, brief_count);
    if (!used_shell) {
      int first_action = ui->nbtns;
      add_btn(ui, 2, pad + 14, by0 + bh + 6, hw, bh,
              ui->career_active ? "REVIEW SQUAD" : "ARMORY & ELEMENT KIT");
      if (!ui->career_active)
        add_btn(ui, 3, pad + 22 + hw, by0 + bh + 6, hw, bh, "DEPLOY ELEMENT >>");
      add_btn(ui, 4, pad + 14, by0 + (bh + 6) * 2, hw, bh, "BACK TO MAIN MENU");
      draw_btn_range(ui, c, 1, first_action);
    }
    if (sim && sim->vfs) {
      int first_extra = ui->nbtns;
      char elbl[96];
      if (ui->scenario_cursor > 0 &&
          (size_t)(ui->scenario_cursor - 1) < sim->nscenario_defs) {
        const struct swat3_scenario_entry *se = &sim->scenario_defs[ui->scenario_cursor - 1];
        uint8_t ns = se->nstarts > 0 ? se->nstarts : 1u;
        int ei = ui->entry_cursor >= 0 ? (ui->entry_cursor % ns) : 0;
        snprintf(elbl, sizeof elbl, "EP %d/%u: %.20s",
                 ei + 1, (unsigned)ns,
                 se->start_labels[ei][0] ? se->start_labels[ei] : "Start");
      } else if (me) {
        uint8_t ne = me->nentrypoints > 0 ? me->nentrypoints : 1u;
        int ei = ui->entry_cursor >= 0 ? (ui->entry_cursor % ne) : 0;
        snprintf(elbl, sizeof elbl, "EP %d/%u: %.20s",
                 ei + 1, (unsigned)ne,
                 me->entrypoints[ei].short_label[0] ? me->entrypoints[ei].short_label : "Entry");
      } else {
        snprintf(elbl, sizeof elbl, "ENTRY %d", ui->entry_cursor + 1);
      }
      int ex_x = used_shell ? (pad + 14) : (pad + 22 + hw);
      int ex_y = used_shell ? (by0 + bh + 6) : (by0 + (bh + 6) * 2);
      int has_scenarios = !ui->career_active && sim->nscenario_defs > 0;
      int ew = has_scenarios ? (hw * 58 / 100) : hw;
      add_btn(ui, 7, ex_x, ex_y, ew, bh, elbl);
      if (has_scenarios) {
        char slbl[96];
        if (ui->scenario_cursor == 0)
          snprintf(slbl, sizeof slbl, "MODE: STANDARD");
        else
          snprintf(slbl, sizeof slbl, "SSE: %.24s",
                   sim->scenario_defs[ui->scenario_cursor - 1].name);
        add_btn(ui, 8, ex_x + ew + 4, ex_y, hw - ew - 4, bh, slbl);
      }
      draw_btn_range(ui, c, 1, first_extra);
    }
    if (sim && sim->vfs && me && !career_complete(ui, sim) && ui->scenario_cursor == 0) {
      static const char *const k_tab_lbls[4] = {
        "INTEL: BRIEF [TAB]", "INTEL: 911/EV [TAB]", "INTEL: WHO [TAB]", "INTEL: LOC [TAB]"
      };
      int ti = (ui->briefing_tab >= 0 && ui->briefing_tab <= 3) ? ui->briefing_tab : 0;
      int first_tab = ui->nbtns;
      add_btn(ui, 9, (int)c->w - pad - tab_w - 10, top_pad + 6, tab_w, 20, k_tab_lbls[ti]);
      draw_btn_range(ui, c, 1, first_tab);
    }
    if (!ui->career_active && sim) {
      static const char *const difficulty[] = {"EASY", "NORMAL", "HARD", "ELITE"};
      char status[72];
      const struct swat3_quick_mission *qm = &sim->quick_mission;
      if (qm->enabled)
        snprintf(status, sizeof status, "[Q] QUICK MISSION  %u SUSPECTS  %u CIVS  %s",
                 (unsigned)qm->suspect_count, (unsigned)qm->civilian_count,
                 difficulty[qm->difficulty < 4 ? qm->difficulty : 3]);
      else
        snprintf(status, sizeof status, "[Q] QUICK MISSION: OFF");
      const int width = (int)c->w - pad * 2;
      swat3_canvas_fill_rect(c, pad, (int)c->h - 28, width, 26, 0x081322ffu);
      swat3_canvas_stroke_rect(c, pad, (int)c->h - 28, width, 26, 0x4b79a6ffu);
      draw_text_clipped(c, pad + 4, (int)c->h - 24, 1, 0xf2c94cffu, width - 8, status);
      snprintf(status, sizeof status, "[S] SAVE PRESET  [L] LOAD PRESET%s%s",
               ui->quick_mission_status ? "  " : "",
               ui->quick_mission_status ? ui->quick_mission_status : "");
      draw_text_clipped(c, pad + 4, (int)c->h - 13, 1, 0x9ec5e8ffu, width - 8, status);
    }
    if (used_shell) return;
  } else if (ui->screen == SWAT3_UI_ARMORY) {
    const int s4_vis = is_swat4_visual(sim, tc);
    const int has_bg = draw_shell_bg(c, tc, "SWATDATA/Shellart/Metro/Gear/Gear_background.bmp");
    ui->armory_has_bg = (uint8_t)(!(sim && sim->has_shared_characters) && has_bg &&
                                  (int)c->w >= 640 && (int)c->h >= 400);
    int pad = 24;
    int top_box = has_bg && (int)c->w >= 640 && (int)c->h >= 400 ? ((int)c->h * 120 / 600) : pad;
    int bot_box = has_bg && (int)c->w >= 640 && (int)c->h >= 400 ? ((int)c->h * 484 / 600) : ((int)c->h - pad);
    if (!has_bg) {
      swat3_canvas_fill_rect(c, pad, top_box, (int)c->w - pad * 2, bot_box - top_box, 0x081322d8u);
      swat3_canvas_stroke_rect(c, pad, top_box, (int)c->w - pad * 2, bot_box - top_box, 0x4b79a6ffu);
      swat3_canvas_draw_text(c, pad + 14, top_box + 14, sc, 0xf2c94cffu,
                             "D-PLATOON ARMORY & ELEMENT LOADOUT");
      if (ui->launch_failed)
        swat3_canvas_draw_text(c, pad + 14, top_box + 34, 1, 0xff9f43ffu, "MISSION COULD NOT LOAD");
      else
        swat3_canvas_draw_text(c, pad + 14, top_box + 34, 1, 0x9ec5e8ffu,
                               c->w >= 640
                               ? "TACTICAL KIT: BANGx4 CSx2 CHEMx6 C2x2 | TOOLKIT CUFFS OPTIWAND"
                               : "KIT: BANGx4 CSx2 C2x2 TOOLKIT");
    } else {
      swat3_canvas_fill_rect(c, pad, top_box, (int)c->w - pad * 2, bot_box - top_box, 0x081322b8u);
      swat3_canvas_stroke_rect(c, pad, top_box, (int)c->w - pad * 2, bot_box - top_box, 0x4b79a688u);
      if (ui->launch_failed)
        swat3_canvas_draw_text(c, pad + 14, top_box + 10, 1, 0xff9f43ffu, "MISSION COULD NOT LOAD");
    }

    swat3_weapon_id primary = ui->chosen_primary;
    swat3_weapon_id sidearm = ui->chosen_sidearm;
    const struct swat3_weapon_catalog *weapons = sim ? &sim->weapons : NULL;
    if (weapons && primary == SWAT3_NO_WEAPON) primary = weapons->primary;
    if (weapons && sidearm == SWAT3_NO_WEAPON) sidearm = weapons->sidearm;
    const char *preview = swat3_weapon_preview(swat3_weapon_get(weapons, primary));
    const struct swat3_image *wb = NULL;
    if (tc && preview && (!sim || !sim->has_shared_equipment)) {
      char path[96];
      snprintf(path, sizeof path, "SWATDATA/Shellart/Metro/Gear/gear_%s_Beauty.bmp", preview);
      wb = swat3_tex_cache_get(tc, path, 1);
    }
    if (sim && sim->has_shared_equipment) {
      int iy = top_box + 14;
      int iw = ((int)c->w * 44 / 100 - 8) / 2;
      int ih = (int)c->h / 2 - iy + 2;
      if (ih > iw * 4 / 5)
        ih = iw * 4 / 5;
      int ix = (int)c->w - pad - 14 - 2 * iw - 8;
      draw_gear_pick(c, tc, swat3_sim_weapon_mesh(sim, primary), "PRIMARY", ix, iy, iw, ih);
      draw_gear_pick(c, tc, swat3_sim_weapon_mesh(sim, sidearm), "SIDEARM", ix + iw + 8, iy, iw, ih);
    } else if (wb) {
      int iw = (int)c->w * 38 / 100, ih = iw * 5 / 8;
      int ix = (int)c->w - iw - pad - 18, iy = top_box + (has_bg ? 18 : 54);
      if (iy + ih > (int)c->h / 2)
        ih = (int)c->h / 2 - iy;
      if (iw > 24 && ih > 24) {
        swat3_canvas_fill_rect(c, ix, iy, iw, ih, 0x0b1626e8u);
        swat3_canvas_blit_scaled(c, wb, ix, iy, iw, ih, 1);
        swat3_canvas_stroke_rect(c, ix, iy, iw, ih, 0xf2c94cffu);
      }
    } else if (s4_vis) {
      const struct swat3_weapon *pg = swat3_weapon_get(weapons, primary);
      const struct swat3_weapon *sg = swat3_weapon_get(weapons, sidearm);
      const char *ppkg = "gui_Tex", *spkg = "gui_Tex";
      const char *pobj = s4_equip_tex_for_weapon(pg ? pg->key : NULL, &ppkg);
      const char *sobj = s4_equip_tex_for_weapon(sg ? sg->key : NULL, &spkg);
      const struct swat3_image *pim = swat3_tex_cache_get_swat4_ui(tc, ppkg, pobj);
      const struct swat3_image *sim_i = swat3_tex_cache_get_swat4_ui(tc, spkg, sobj);
      int iy = top_box + (has_bg ? 18 : 53);
      int iw = ((int)c->w * 44 / 100 - 8) / 2;
      int ih = (int)c->h / 2 - iy + 2;
      if (ih > iw * 4 / 5) ih = iw * 4 / 5;
      int ix = (int)c->w - pad - 14 - 2 * iw - 8;
      if (pim && iw >= 24 && ih >= 24) {
        swat3_canvas_fill_rect(c, ix, iy, iw, ih, 0x0b1626e8u);
        s4_blit_border_keyed(c, pim, ix + 4, iy + 14, iw - 8, ih - 18);
        swat3_canvas_stroke_rect(c, ix, iy, iw, ih, 0xf2c94cffu);
        draw_text_clipped(c, ix + 6, iy + 4, 1, 0x9ec5e8ffu, iw - 12, "PRIMARY");
      }
      if (sim_i && iw >= 24 && ih >= 24) {
        swat3_canvas_fill_rect(c, ix + iw + 8, iy, iw, ih, 0x0b1626e8u);
        s4_blit_border_keyed(c, sim_i, ix + iw + 12, iy + 14, iw - 8, ih - 18);
        swat3_canvas_stroke_rect(c, ix + iw + 8, iy, iw, ih, 0x56ccf2ffu);
        draw_text_clipped(c, ix + iw + 14, iy + 4, 1, 0x9ec5e8ffu, iw - 12, "SIDEARM");
      }
    }

    for (int slot = ui->armory_has_bg ? 0 : 1; slot < 5; slot++) {
      int fx0, fy0, fw, fh;
      armory_portrait_rect((int)c->w, (int)c->h, ui->armory_has_bg, slot, &fx0, &fy0, &fw, &fh);
      if (sim && sim->has_shared_characters) {
        const struct swat3_gsm *officer = swat3_sim_player_mesh(sim);
        if (officer)
          draw_armory_officer(c, tc, officer, slot - 1, fx0, fy0, fw, fh);
        continue;
      }
      uint8_t oid = sim ? sim->squad_slots[slot] : 0;
      const char *mug = (sim && sim->roster.officers && oid < SWAT3_ROSTER_COUNT)
                        ? sim->roster.officers[oid].mugshot : NULL;
      char mpath[32];
      format_face_bmp(mug, mpath, sizeof mpath);
      const struct swat3_image *fi = tc ? swat3_tex_cache_get(tc, mpath, 0) : NULL;
      if (fi)
        swat3_canvas_blit_scaled(c, fi, fx0, fy0, fw, fh, 0);
      if (!ui->armory_has_bg)
        swat3_canvas_stroke_rect(c, fx0, fy0, fw, fh, 0x56ccf2ffu);
    }
    if (sim && (int)c->h >= 300) {
      int rfx, rfy, rfw, rfh;
      armory_face_rect((int)c->w, (int)c->h, 0, &rfx, &rfy, &rfw, &rfh);
      int ry_info = has_bg ? (top_box + 22) : (rfy + rfh + 4);
      if (ry_info + 14 < (int)c->h / 2 + 10) {
        const char *cname = active_swat_camo_name(sim, "Navy");
        char rinfo[96];
        snprintf(rinfo, sizeof rinfo, "SQUAD %u | %.16s | [R] ROSTER",
                 (unsigned)sim->squad_id, cname);
        draw_text_clipped(c, pad + 14, ry_info, 1, 0x9ec5e8ffu,
                          (int)c->w / 2 - pad - 18, rinfo);
      }
    }

    char wlbl[112], slbl[112], rlbl[96];
    snprintf(wlbl, sizeof wlbl, "PRIMARY: %.102s", swat3_weapon_name(weapons, primary));
    snprintf(slbl, sizeof slbl, "SIDEARM: %.102s", swat3_weapon_name(weapons, sidearm));
    snprintf(rlbl, sizeof rlbl, "ASSAULT POSTURE: %s",
             ui->chosen_roe == SWAT3_ROE_DYNAMIC ? "DYNAMIC" : "STEALTH");
    int y0 = (int)c->h / 2 + 10;
    if (sim && sim->has_shared_equipment) {
      int fit = ((int)c->h - pad - y0 - 4 * 8) / 5;
      if (fit > 0 && bh > fit)
        bh = fit;
    } else if (has_bg && (int)c->h >= 400) {
      int fit = (bot_box - 10 - y0 - 2 * 8) / 3;
      if (fit > 0 && bh > fit)
        bh = fit;
    }
    int ew = (int)c->w - pad * 2 - bw - 82;
    if (ew < 120) ew = 120;
    int left_w = (int)c->w - 2 * (pad + 14) - ew - 8;
    if (left_w > bw + 60) left_w = bw + 60;
    add_btn(ui, 0, pad + 14, y0, left_w, bh, wlbl);
    add_btn(ui, 1, pad + 14, y0 + bh + 8, left_w, bh, rlbl);
    add_btn(ui, 4, pad + 14, y0 + (bh + 8) * 2, left_w, bh, slbl);
    static const struct shell_button gear_buttons[]={
      {2,364,515,"SWATDATA/Shellart/Metro/AD.BMP"},
      {3,39,515,"SWATDATA/Shellart/Metro/MAP.BMP"}};
    draw_btns(ui,c,1);
    int used_shell = shell_buttons(ui,c,tc,gear_buttons,2);
    if (!used_shell) {
      add_btn(ui, 2, pad + 14, y0 + (bh + 8) * 3, left_w, bh, "LAUNCH MISSION >>");
      add_btn(ui, 3, pad + 14, y0 + (bh + 8) * 4, left_w, bh, "BACK TO BRIEFING");
      draw_btn_range(ui, c, 1, ui->nbtns - 2);
    }
    int first_chemlite = ui->nbtns;
    char clbl[32];
    snprintf(clbl, sizeof clbl, "%s: %d", s4_vis ? "LIGHTSTICKS" : "CHEMLITES",
             ui->chosen_chemlites < 0 ? 6 : ui->chosen_chemlites);
    add_btn(ui, 6, (int)c->w - pad - 14 - ew, y0, ew, bh, clbl);
    draw_btn_range(ui, c, 1, first_chemlite);
    if (sim && sim->vfs) {
      int first_extra = ui->nbtns;
      char elbl[96];
      if (ui->scenario_cursor > 0 &&
          (size_t)(ui->scenario_cursor - 1) < sim->nscenario_defs) {
        const struct swat3_scenario_entry *se = &sim->scenario_defs[ui->scenario_cursor - 1];
        uint8_t ns = se->nstarts > 0 ? se->nstarts : 1u;
        int ei = ui->entry_cursor >= 0 ? (ui->entry_cursor % ns) : 0;
        snprintf(elbl, sizeof elbl, "EP %d/%u: %.22s", ei + 1, (unsigned)ns,
                 se->start_labels[ei][0] ? se->start_labels[ei] : "Start");
      } else if (sim->nmissions > 0) {
        const struct swat3_mission_entry *me = &sim->missions[ui->mission_cursor % sim->nmissions];
        uint8_t ne = me->nentrypoints > 0 ? me->nentrypoints : 1u;
        int ei = ui->entry_cursor >= 0 ? (ui->entry_cursor % ne) : 0;
        snprintf(elbl, sizeof elbl, "EP %d/%u: %.22s", ei + 1, (unsigned)ne,
                 me->entrypoints[ei].short_label[0] ? me->entrypoints[ei].short_label : "Entry");
      } else {
        snprintf(elbl, sizeof elbl, "ENTRY %d", ui->entry_cursor + 1);
      }
      add_btn(ui, 5, (int)c->w - pad - 14 - ew, y0 + bh + 8, ew, bh, elbl);
      draw_btn_range(ui, c, 1, first_extra);
      if (sim->text && !used_shell && (int)c->w >= 640 && (int)c->h >= 420) {
        const struct swat3_weapon *pgun = swat3_weapon_get(weapons, primary);
        char label_buf[96], wdesc[512];
        const char *ptitle = pgun
          ? ui_con_label(sim, pgun->name_key, swat3_weapon_name(weapons, primary), label_buf, sizeof label_buf)
          : "";
        (void)ptitle;
        if (pgun) {
          swat3_weapon_desc(pgun, sim->text, wdesc, sizeof wdesc);
          if (wdesc[0]) {
            (void)draw_wrapped_text(c, (int)c->w - pad - 14 - ew,
                                    y0 + (bh + 8) * 2 + 4, ew, 1,
                                    0xc8d8e8ffu, wdesc, 0, 5);
          }
        }
      }
    }
    if (used_shell) return;
  } else if (ui->screen == SWAT3_UI_HOST_SETUP) {
    const char *mode_name = swat3_net_gamemode_name((enum swat3_mp_gamemode)(
        ui->mp_gamemode < SWAT3_MP_MODE_COUNT ? ui->mp_gamemode : SWAT3_MP_COOP));
    const struct swat3_mp_model_def *mdef = (sim && sim->mp_cat)
        ? swat3_mp_model_get(sim->mp_cat, ui->mp_model_idx) : NULL;
    char mode_lbl[40], model_lbl[40], rules_lbl[56];
    snprintf(mode_lbl, sizeof mode_lbl, "Mode: %.30s", mode_name);
    snprintf(model_lbl, sizeof model_lbl, "Class: %.30s", mdef ? mdef->friendly_name : "Default");
    if (ui->mp_gamemode <= SWAT3_MP_TEAM_COOP) {
      snprintf(rules_lbl, sizeof rules_lbl, "Rules: AI=%s 10Man=%s",
               ui->mp_assumable_ai ? "ON" : "OFF", ui->mp_career_10 ? "ON" : "OFF");
    } else if (ui->mp_gamemode == SWAT3_MP_LAST_MAN_STANDING) {
      snprintf(rules_lbl, sizeof rules_lbl, "LMS: Lives=%u LifeSup=%s",
               (unsigned)ui->mp_max_lives + 1u, ui->mp_life_support ? "ON" : "OFF");
    } else if (ui->mp_gamemode == SWAT3_MP_BARRICADED_SUSPECTS) {
      snprintf(rules_lbl, sizeof rules_lbl, "Score=%d Time=%us",
               (int)ui->mp_max_score,
               (ui->mp_time_limit_s == 0u && ui->mp_max_score == 0)
                   ? SWAT4_MP_DEFAULT_TIME_LIMIT_S : (unsigned)ui->mp_time_limit_s);
    } else if (swat3_mp_is_swat4_mode(ui->mp_gamemode)) {
      snprintf(rules_lbl, sizeof rules_lbl, "Time=%us",
               ui->mp_time_limit_s ? (unsigned)ui->mp_time_limit_s : SWAT4_MP_DEFAULT_TIME_LIMIT_S);
    } else {
      snprintf(rules_lbl, sizeof rules_lbl, "Limit: Score=%d Time=%us",
               (int)ui->mp_max_score, (unsigned)ui->mp_time_limit_s);
    }

    const int pad = c->w >= 640 ? 24 : 12;
    const int width = (int)c->w - 2 * pad;
    const int y0 = 78;
    const int row = SDL_min(36, ((int)c->h - y0 - pad) / 6);
    const int height = row - 4;
    const int half = (width - 8) / 2;
    const struct swat3_mission_entry *mission = host_mission(ui, sim);
    const struct swat3_scenario_entry *scenario = host_scenario(ui, sim);
    const unsigned entries = host_entry_count(ui, sim);
    const unsigned entry = (unsigned)ui->entry_cursor % entries;
    if (draw_shell_bg(c, tc, "SWATDATA/Shellart/Multiplayer/LanUI/Call_Up/Callup_Lan_back.bmp"))
      swat3_canvas_fill_rect(c, pad - 6, 8, width + 12, (int)c->h - 16, 0x081322c4u);
    char title[48], address[24], entrance[96], buffer[32];
    snprintf(title, sizeof title, "HOST %dP %.24s", ui->mp_host_players, mode_name);
    swat3_canvas_draw_text(c, pad, 14, sc, 0xf2c94cffu, title);
    const char *name = scenario ? scenario->name : mission ? mission->title : "Synthetic mission";
    draw_text_clipped(c, pad, 40, 1, 0xdde8f5ffu, width, name);
    if (ui->mp_status[0])
      draw_text_clipped(c, pad, 58, 1, 0xff9f43ffu, width, ui->mp_status);
    const char *entry_label = scenario && entry < scenario->nstarts ? scenario->start_labels[entry]
                            : mission && entry < mission->nentrypoints ? mission->entrypoints[entry].short_label
                            : "";
    snprintf(entrance, sizeof entrance, "Entry %u/%u%s%s", entry + 1, entries,
             *entry_label ? "  " : "", entry_label);
    snprintf(address, sizeof address, "TCP port %u", ui->mp_port);
    if (ui->mp_input_buffer)
      snprintf(buffer, sizeof buffer, "Input buffer %u ticks", ui->mp_input_buffer);
    else
      snprintf(buffer, sizeof buffer, "Input buffer off");
    int ids[HOST_SETUP_CONTROLS];
    const int count = host_setup_buttons(ui, sim, ids);
    const int have_scen = (sim && sim->nscenario_defs && ui->mp_host_players == SWAT3_NET_DEFAULT_PLAYERS);
    const struct { int x, y, w; const char *text; } controls[] = {
      [HOST_START] = {pad, y0 + 5 * row, half, "Start hosting"},
      [HOST_MISSION_PREV] = {pad, y0, half, "Previous mission"},
      [HOST_MISSION_NEXT] = {pad + half + 8, y0, half, "Next mission"},
      [HOST_ENTRY] = {pad, y0 + row, have_scen ? half : width, entrance},
      [HOST_SCENARIO] = {pad + half + 8, y0 + row, half, scenario ? "Scenario" : "Standard mission"},
      [HOST_MODE] = {pad, y0 + 2 * row, half, mode_lbl},
      [HOST_MODEL] = {pad + half + 8, y0 + 2 * row, half, model_lbl},
      [HOST_RULES] = {pad, y0 + 3 * row, width, rules_lbl},
      [HOST_PORT] = {pad, y0 + 4 * row, half, address},
      [HOST_INPUT_BUFFER] = {pad + half + 8, y0 + 4 * row, half, buffer},
      [HOST_BACK] = {pad + half + 8, y0 + 5 * row, half, "Back"},
    };
    if (entries == 1)
      draw_text_clipped(c, pad, y0 + row + 4, 1, 0xdde8f5ffu, have_scen ? half : width, entrance);
    for (int i = 0; i < count; i++) {
      const int id = ids[i];
      add_btn(ui, id, controls[id].x, controls[id].y, controls[id].w, height, controls[id].text);
    }
    draw_btns(ui, c, 1);
  } else if (network_keypad(ui)) {
    const int port = ui->screen == SWAT3_UI_HOST_PORT;
    const int pad = c->w >= 640 ? 24 : 12;
    const int width = (int)c->w - 2 * pad;
    const int keypad_width = width < 440 ? width : 440;
    const int key_width = (keypad_width - 8 * (KEYPAD_COLUMNS - 1)) / KEYPAD_COLUMNS;
    const int row_space = ((int)c->h - 92 - pad) / KEYPAD_ROWS;
    const int row_height = row_space < 44 ? row_space : 44;
    if (draw_shell_bg(c, tc, "SWATDATA/Shellart/Multiplayer/LanUI/Call_Up/Callup_Lan_back.bmp"))
      swat3_canvas_fill_rect(c, pad - 6, 8, width + 12, (int)c->h - 16, 0x081322c4u);
    swat3_canvas_draw_text(c, pad, 16, sc, 0xf2c94cffu, port ? "HOST PORT" : "DIRECT JOIN");
    swat3_canvas_fill_rect(c, pad, 42, keypad_width, 28, 0x182b3dffu);
    const char *draft = port ? ui->mp_port_text : ui->mp_join_address;
    draw_text_clipped(c, pad + 8, 52, 1, 0xdde8f5ffu, keypad_width - 16,
                      *draft ? draft : port ? "TCP port" : "IPv4 address or IP:port");
    if (ui->mp_status[0])
      draw_text_clipped(c, pad, 76, 1, 0xff9f43ffu, width, ui->mp_status);
    for (int i = 0; i < keypad_count(ui); i++) {
      const int x = pad + (i % KEYPAD_COLUMNS) * (key_width + 8);
      const int y = 92 + (i / KEYPAD_COLUMNS) * row_height;
      add_btn(ui, i, x, y, key_width, row_height - 5, port ? port_keys[i] : join_keys[i]);
    }
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_MULTIPLAYER) {
    const int pad = c->w >= 640 ? 24 : 12;
    const int width = (int)c->w - 2 * pad;
    if (draw_shell_bg(c, tc, "SWATDATA/Shellart/Multiplayer/LanUI/Call_Up/Callup_Lan_back.bmp"))
      swat3_canvas_fill_rect(c, pad - 6, 8, width + 12, (int)c->h - 16, 0x081322c4u);
    const int action_width = (width - 24) / 5;
    const int next_action = action_width + 8;
    swat3_canvas_draw_text(c, pad, 16, sc, 0xf2c94cffu, "MULTIPLAYER");
    if (ui->mp_status[0])
      draw_text_clipped(c, pad, 43, 1, 0xdde8f5ffu, width, ui->mp_status);
    add_btn(ui, MP_HOST, pad, 64, action_width, 29, "Host 5");
    add_btn(ui, MP_HOST_TEN, pad + next_action, 64, action_width, 29, "Host 10");
    add_btn(ui, MP_JOIN_DIRECT, pad + 2 * next_action, 64, 2 * action_width, 29, "Direct join");
    add_btn(ui, MP_BACK, pad + 3 * next_action + action_width, 64, action_width, 29, "Back");

    swat3_canvas_draw_text(c, pad, 109, 1, 0xf2c94cffu, "LAN SESSIONS");
    size_t count;
    const struct swat3_net_lan_host *hosts = swat3_net_lan_hosts(ui->net, &count);
    if (!count) {
      const char *status = swat3_net_lan_listening(ui->net)
                         ? "Searching for local hosts..." : "LAN listener unavailable";
      swat3_canvas_draw_text(c, pad, 133, 1, 0xdde8f5ffu, status);
    }
    const int max_row = ((int)c->h - 127 - 12) / SWAT3_NET_LAN_MAX_HOSTS;
    const int row = max_row > 33 ? 33 : max_row;
    for (size_t i = 0; i < count; i++) {
      const struct swat3_net_lan_host *host = &hosts[i];
      const struct swat3_net_lan_beacon *b = &host->beacon;
      const char *mode = b->gamemode >= SWAT3_MP_MODE_COUNT ? "Unknown"
                       : b->cur_players == b->max_players ? "Full"
                       : swat3_net_gamemode_name((enum swat3_mp_gamemode)b->gamemode);
      char label[112];
      snprintf(label, sizeof label, "%u/%u %s  %.20s  %s:%u  %.20s",
               b->cur_players, b->max_players, mode,
               b->map_name[0] ? b->map_name : "Unknown map", host->ip, b->tcp_port, b->server_name);
      add_btn(ui, MP_LAN_FIRST + (int)i, pad, 127 + (int)i * row, width, row - 3, label);
    }
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_MODS) {
    if (render_asset_modshell(ui, c, tc))
      return;
    swat3_canvas_clear(c, 0x081322ffu);
    const int pad = c->w >= 640 ? 24 : 12;
    const int width = (int)c->w - 2 * pad;
    const int y0 = pad + 58;
    int ids[MOD_LAUNCH + 1];
    const int count = mod_button_ids(ui, ids);
    const int available = ((int)c->h - y0 - 12) / count;
    const int row = available > 31 ? 31 : available;
    swat3_canvas_draw_text(c, pad, pad, sc, 0xf2c94cffu, "MODS");
    draw_text_clipped(c, pad, pad + 25, 1, 0xdde8f5ffu, width,
                      ui->mods ? "Enter to toggle. Left/right to reorder. Higher numbers load last."
                               : "No ZIP archives found in Mods.");
    const char *status = ui->mod_status[0] ? ui->mod_status : ui->mods ? ui->mods->notice : "";
    if (*status)
      draw_text_clipped(c, pad, pad + 39, 1, 0xf2c94cffu, width, status);

    for (int i = 0; i < count; i++) {
      const int id = ids[i];
      char label[112];
      if (id < MOD_ROWS_PER_PAGE) {
        const size_t index = ui->mod_page * MOD_ROWS_PER_PAGE + (size_t)id;
        const size_t rank = swat3_mods_rank(&ui->mod_draft, index);
        const char *name = ui->mods->files.paths[index] + 5;
        const char *running = swat3_mods_rank(&ui->mods->active, index) ? "  [active]" : "";
        if (rank)
          snprintf(label, sizeof label, "%2zu  %.78s%s", rank, name, running);
        else
          snprintf(label, sizeof label, "Off  %.78s%s", name, running);
      } else {
        const char *action = id == MOD_PREV ? "Previous page" : id == MOD_NEXT ? "Next page"
                           : id == MOD_SAVE ? "Save for next launch" : "Back";
        snprintf(label, sizeof label, "%s", action);
      }
      add_btn(ui, id, pad, y0 + row * i, width, row - 4, label);
    }
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_OPTIONS) {
    const int pad = c->w >= 640 ? 24 : 12;
    if (draw_shell_bg(c, tc, "SWATDATA/Shellart/Options/Op_background.bmp"))
      swat3_canvas_fill_rect(c, pad - 8, pad - 8, (int)c->w - 2 * pad + 16,
                             (int)c->h - 2 * pad + 12, 0x081322c0u);
    const int y0 = pad + 42;
    const int count = option_count(ui);
    const int available = ((int)c->h - y0 - 20) / count;
    const int row = available > 37 ? 37 : available;
    const int width = (int)c->w - 2 * pad;
    const struct swat3_settings *options = ui->options_editing ? &ui->options_draft : settings;
    struct swat3_settings defaults;
    if (!options) {
      swat3_settings_defaults(&defaults);
      options = &defaults;
    }
    if (ui->options_tab == 0) {
      swat3_canvas_draw_text(c, pad, pad, sc, 0xf2c94cffu, count == OPTION_COUNT ? "OPTIONS" : "DISPLAY AND CONTROLS");
      char label[OPTION_COUNT][72];
      snprintf(label[OPTION_ASSIST], sizeof label[0], "Controller aim assist  %s",
               swat3_aim_assist_name(options->aim_assist));
      snprintf(label[OPTION_FULLSCREEN], sizeof label[0], "Fullscreen  %s", options->fullscreen ? "on" : "off");
      snprintf(label[OPTION_SENSITIVITY_X], sizeof label[0], "Horizontal sensitivity  %.2f", (double)options->sensitivity_x);
      snprintf(label[OPTION_SENSITIVITY_Y], sizeof label[0], "Vertical sensitivity  %.2f", (double)options->sensitivity_y);
      snprintf(label[OPTION_DEADZONE_LEFT], sizeof label[0], "Left stick deadzone  %.2f", (double)options->deadzone_left);
      snprintf(label[OPTION_DEADZONE_RIGHT], sizeof label[0], "Right stick deadzone  %.2f", (double)options->deadzone_right);
      snprintf(label[OPTION_FLASH_SHADOWS], sizeof label[0], "FLASH SHADOWS: %s",
               options->flashlight_shadows ? "ON" : "OFF");
      const char *const dlight_levels[] = {"OFF", "1", "2"};
      snprintf(label[OPTION_DLIGHT_SHADOWS], sizeof label[0], "DLIGHT SHADOWS: %s",
               dlight_levels[options->dlight_shadows]);
      snprintf(label[OPTION_VOIP], sizeof label[0], "LAN VOIP: %s",
               options->voip_enabled ? "ON" : "OFF");
      snprintf(label[OPTION_APPLY], sizeof label[0], "Apply and return");
      snprintf(label[OPTION_DISCARD], sizeof label[0], "Discard changes");
      snprintf(label[OPTION_KEYS], sizeof label[0], "Keyboard bindings");
      snprintf(label[OPTION_PAD], sizeof label[0], "Controller bindings");
      snprintf(label[OPTION_MODS], sizeof label[0], "Mods");
      for (int id = 0; id < count; id++)
        add_btn(ui, id, pad, y0 + row * id, width, row - 5, label[id]);
    } else {
      char scratch[4][64];
      const char *const det_keys[3] = {"pref_detail_low", "pref_detail_med", "pref_detail_high"};
      const char *const det_def[3] = {"LOW", "MEDIUM", "HIGH"};
      const char *const dif_keys[3] = {"pref_diff_easy", "pref_diff_med", "pref_diff_hard"};
      const char *const dif_def[3] = {"EASY", "MEDIUM", "HARD"};
      const char *detail_lbl = ui_con_label(sim, det_keys[options->detail_level % 3],
                                            det_def[options->detail_level % 3], scratch[0], sizeof scratch[0]);
      const char *diff_lbl = ui_con_label(sim, dif_keys[options->difficulty % 3],
                                          dif_def[options->difficulty % 3], scratch[1], sizeof scratch[1]);
      const char *inv_lbl = ui_con_label(sim, options->invert_mouse ? "pref_inv_mouse_on" : "pref_inv_mouse_off",
                                         options->invert_mouse ? "ON" : "OFF", scratch[2], sizeof scratch[2]);
      const char *blood_lbl = ui_con_label(sim, options->blood ? "pref_blood_on" : "pref_blood_off",
                                           options->blood ? "ON" : "OFF", scratch[3], sizeof scratch[3]);
      swat3_canvas_draw_text(c, pad, pad, sc, 0xf2c94cffu, "AUDIO AND GAMEPLAY [TAB]");
      for (int i = 0; i < count; i++) {
        const int id = k_tab1_option_ids[i];
        char label[72];
        switch (id) {
        case OPTION_TAB1_SOUND_VOL:   snprintf(label, sizeof label, "Sound volume  %d%%", options->sound_volume); break;
        case OPTION_TAB1_DIALOG_VOL:  snprintf(label, sizeof label, "Dialog volume  %d%%", options->dialog_volume); break;
        case OPTION_TAB1_MUSIC_VOL:   snprintf(label, sizeof label, "Music volume  %d%%", options->music_volume); break;
        case OPTION_TAB1_DIFFICULTY:  snprintf(label, sizeof label, "Difficulty  %.24s", diff_lbl); break;
        case OPTION_TAB1_INVERT_MOUSE:snprintf(label, sizeof label, "Invert mouse  %.16s", inv_lbl); break;
        case OPTION_TAB1_BLOOD:       snprintf(label, sizeof label, "Blood  %.16s", blood_lbl); break;
        case OPTION_TAB1_BRIGHTNESS:  snprintf(label, sizeof label, "Brightness  %d", options->brightness); break;
        case OPTION_TAB1_DETAIL:      snprintf(label, sizeof label, "Detail level  %.24s", detail_lbl); break;
        case OPTION_TAB1_LIGHTMAPS:   snprintf(label, sizeof label, "Lightmaps  %s", options->lightmaps ? "on" : "off"); break;
        case OPTION_TAB1_SHOOT_GG:    snprintf(label, sizeof label, "Friendly fire  %s", options->shoot_good_guys ? "on" : "off"); break;
        case OPTION_TAB1_OFFICER_AI:  snprintf(label, sizeof label, "Officer AI  %s", det_def[options->officer_ai % 3]); break;
        case OPTION_TAB1_SUSPECT_AI:  snprintf(label, sizeof label, "Suspect AI  %s", det_def[options->suspect_ai % 3]); break;
        case OPTION_APPLY:            snprintf(label, sizeof label, "Apply and return"); break;
        default:                      snprintf(label, sizeof label, "Discard changes"); break;
        }
        add_btn(ui, id, pad, y0 + row * i, width, row - 5, label);
      }
    }
    draw_btns(ui, c, 1);
    draw_text_clipped(c, pad, y0 + row * count + 6, 1,
                      ui->options_error[0] ? 0xf2c94cffu : 0xdde8f5ffu, width,
                      ui->options_error[0] ? ui->options_error : "Left or right to adjust  |  Tab switches page");
  } else if (binding_screen(ui->screen)) {
    const int pad_bindings = ui->screen == SWAT3_UI_PAD_BINDINGS;
    const int pad = c->w >= 640 ? 24 : 12;
    if (draw_shell_bg(c, tc, "SWATDATA/Shellart/KeyMapping/KeyMap_background.bmp"))
      swat3_canvas_fill_rect(c, pad - 8, pad - 8, (int)c->w - 2 * pad + 16,
                             (int)c->h - 2 * pad + 12, 0x081322c0u);
    const int width = (int)c->w - 2 * pad;
    const int row = c->h >= 400 ? 30 : 23;
    const int y0 = pad + 38;
    static const char *const km_cat_names[] = {"ALL", "MOVE", "WEAPONS", "MISC"};
    char title[48];
    if (pad_bindings)
      snprintf(title, sizeof title, "CONTROLLER  %d/%d", ui->key_page + 1, binding_pages(ui));
    else if (ui->keymap_cat == 0)
      snprintf(title, sizeof title, "KEYBOARD  %d/%d", ui->key_page + 1, binding_pages(ui));
    else
      snprintf(title, sizeof title, "KEYBOARD %s  %d/%d",
               km_cat_names[ui->keymap_cat & 3u], ui->key_page + 1, binding_pages(ui));
    swat3_canvas_draw_text(c, pad, pad, sc, 0xf2c94cffu, title);
    const int count = keys_on_page(ui);
    for (int i = 0; i < count; i++) {
      const int id = binding_id_at(ui, ui->key_page * KEYS_PER_PAGE + i);
      char action_buf[64];
      const char *action;
      if (pad_bindings) {
        action = swat3_input_pad_label((enum swat3_pad_binding)id);
      } else {
        const char *fb = swat3_input_key_label((enum swat3_key_binding)id);
        const char *tok = key_con_btn_token((enum swat3_key_binding)id);
        action = tok ? ui_con_label(sim, tok, fb, action_buf, sizeof action_buf) : fb;
      }
      const char *name = pad_bindings ?
          swat3_input_pad_name(swat3_input_pad_button(&ui->options_draft, (enum swat3_pad_binding)id)) :
          SDL_GetScancodeName((SDL_Scancode)swat3_input_key(&ui->options_draft, (enum swat3_key_binding)id));
      if (!name || !*name)
        name = "Unbound";
      if (ui->key_capture == id + 1)
        name = pad_bindings ? "Press a button" : "Press a key";
      char label[80];
      snprintf(label, sizeof label, "%s  [%s]", action, name);
      add_btn(ui, id, pad, y0 + row * i, width, row - 4, label);
    }
    add_btn(ui, KEY_PREVIOUS, pad, y0 + row * count, width, row - 4, "Previous page");
    add_btn(ui, KEY_NEXT, pad, y0 + row * (count + 1), width, row - 4, "Next page");
    add_btn(ui, KEY_RESET, pad, y0 + row * (count + 2), width, row - 4,
            pad_bindings ? "Restore controller defaults" : "Restore keyboard defaults");
    add_btn(ui, KEY_BACK, pad, y0 + row * (count + 3), width, row - 4, "Back to options");
    draw_btns(ui, c, 1);
    const char *help;
    if (pad_bindings)
      help = ui->key_capture ? "Press a button. Start cancels." : "A to bind. Y clears selected button.";
    else
      help = ui->key_capture ? "Backspace clears. Escape cancels." : "Select an action to bind a key";
    draw_text_clipped(c, pad, y0 + row * (count + 4) + 4, 1,
                        ui->options_error[0] ? 0xf2c94cffu : 0xdde8f5ffu, width,
                        ui->options_error[0] ? ui->options_error : help);
  } else if (ui->screen == SWAT3_UI_DEBRIEF &&
             (has_network_session(ui) || (sim && sim->mp.active_slots > 0u))) {
    const int pad = c->w >= 640 ? 24 : 12;
    const int width = (int)c->w - 2 * pad;
    const int is_adv = sim && swat3_mp_is_adversarial(sim);
    const int is_career_10 = sim && !is_adv && (sim->mp.flags & SWAT3_MP_FLAG_CAREER_10);
    swat3_canvas_clear(c, 0x081322ffu);
    if (is_adv) {
      char title[64];
      const enum swat3_mp_gamemode dm_mode = (enum swat3_mp_gamemode)(
          sim->mp.gamemode < SWAT3_MP_MODE_COUNT ? sim->mp.gamemode : SWAT3_SIM_MP_DEATHMATCH);
      const int is_swat4 = swat3_mp_is_swat4_mode((enum swat3_sim_mp_mode)dm_mode);
      snprintf(title, sizeof title, "MATCH DEBRIEF - %s", swat3_net_gamemode_name(dm_mode));
      draw_text_clipped(c, pad, pad, sc, 0xf2c94cffu, width, title);
      const char *map = sim->current_mission < sim->nmissions
                      ? sim->missions[sim->current_mission].title : sim->loaded_map;
      const int compact = c->h < 320;
      const int map_y = pad + (compact ? 15 : 30);
      const int line = compact ? 13 : 20;
      draw_text_clipped(c, pad, map_y, 1, 0xdde8f5ffu, width, map);
      char banner[96];
      if (is_swat4) {
        const char *result = sim->mp.obj.winner_team == 0u ? "SWAT WINS"
                           : sim->mp.obj.winner_team == 1u ? "SUSPECTS WIN" : "DRAW";
        snprintf(banner, sizeof banner, "%s   SWAT %d - %d SUSPECTS   (%02u:%02u)",
                 result, (int)sim->mp.team_score[0], (int)sim->mp.team_score[1],
                 (unsigned)(sim->mp.match_sec / 60u), (unsigned)(sim->mp.match_sec % 60u));
      } else if (dm_mode == SWAT3_MP_TEAM_DEATHMATCH) {
        const char *win_team = sim->mp.team_score[0] >= sim->mp.team_score[1] ? "GOOD GUYS" : "BAD GUYS";
        snprintf(banner, sizeof banner, "%s WIN   GOOD %d - %d BAD   (%02u:%02u)",
                 win_team, (int)sim->mp.team_score[0], (int)sim->mp.team_score[1],
                 (unsigned)(sim->mp.match_sec / 60u), (unsigned)(sim->mp.match_sec % 60u));
      } else if (sim->mp.winner_slot < sim->mp.active_slots) {
        snprintf(banner, sizeof banner, "WINNER: PLAYER %u   (%02u:%02u)",
                 (unsigned)sim->mp.winner_slot + 1u,
                 (unsigned)(sim->mp.match_sec / 60u), (unsigned)(sim->mp.match_sec % 60u));
      } else {
        snprintf(banner, sizeof banner, "MATCH COMPLETE   (%02u:%02u)",
                 (unsigned)(sim->mp.match_sec / 60u), (unsigned)(sim->mp.match_sec % 60u));
      }
      draw_text_clipped(c, pad, map_y + line, 1, 0x6fcf97ffu, width, banner);
      int order[SWAT3_NET_MAX_PLAYERS];
      size_t nslots = 0u;
      swat3_mp_rank_slots(sim, order, &nslots);
      const int table_y = map_y + 2 * line + 4;
      const int max_rows = compact ? 6 : SWAT3_NET_MAX_PLAYERS;
      const int row_h = compact ? 11 : 16;
      const int is_lms = dm_mode == SWAT3_MP_LAST_MAN_STANDING;
      draw_text_clipped(c, pad, table_y, 1, 0x9ec5e8ffu, width,
                        is_lms ? "RANK  SLOT  CLASS         ALIVE   LIVES  EVAC"
                               : "RANK  SLOT  TEAM   SCORE  KILLS  DEATHS EVAC");
      for (size_t i = 0; i < nslots && (int)i < max_rows; i++) {
        const int sl = order[i];
        const struct swat3_mp_slot_state *st = &sim->mp.slots[sl];
        const struct swat3_mp_model_def *md =
            sim->mp_cat ? swat3_mp_model_get(sim->mp_cat, st->model_idx) : NULL;
        char row_txt[128];
        if (is_lms) {
          snprintf(row_txt, sizeof row_txt, "#%-3zu  P%-3d  %-12.12s  %4us   %4u   %3u",
                   i + 1u, sl + 1, md ? md->friendly_name : "SWAT",
                   (unsigned)st->alive_sec, (unsigned)st->lives_left, (unsigned)st->evacs);
        } else {
          const char *tn = is_swat4 ? (st->team ? "SUSP" : "SWAT")
                         : dm_mode == SWAT3_MP_TEAM_DEATHMATCH
                         ? (st->team ? "BAD" : "GOOD") : "DM";
          snprintf(row_txt, sizeof row_txt, "#%-3zu  P%-3d  %-5.5s  %5d  %5u  %5u  %3u",
                   i + 1u, sl + 1, tn, (int)st->score,
                   (unsigned)st->good_kills, (unsigned)st->deaths, (unsigned)st->evacs);
        }
        uint32_t col = (sl == ui->local_slot) ? 0xf2c94cffu : 0xdde8f5ffu;
        draw_text_clipped(c, pad, table_y + row_h * (int)(i + 1u), 1, col, width, row_txt);
      }
    } else {
      swat3_canvas_draw_text(c, pad, pad, sc, 0xf2c94cffu,
                             is_career_10 ? "10-MAN CAREER DEBRIEF" : "CO-OP DEBRIEF");
      if (sim) {
        const char *map = sim->current_mission < sim->nmissions
                        ? sim->missions[sim->current_mission].title : sim->loaded_map;
        const int compact = c->h < 320;
        const int map_y = pad + (compact ? 15 : 30);
        const int line = compact ? 13 : 20;
        draw_text_clipped(c, pad, map_y, 1, 0xdde8f5ffu, width, map);
        const int success = sim->score.mission_complete;
        const char *result = success ? "MISSION COMPLETE" : "MISSION FAILED";
        if (is_career_10) {
          size_t next_node = 0u;
          int outcome = 0;
          if (swat3_mp_career_step_node(sim->mp_cat, sim->mp.career_node, success,
                                        &next_node, &outcome) == 0) {
            result = outcome > 0 ? "CAMPAIGN COMPLETE"
                   : outcome < 0 ? "CAREER FAILED" : result;
          }
        } else if (success && sim->current_mission + 1 == swat3_sim_career_count(sim)) {
          result = "CAMPAIGN COMPLETE";
        }
        swat3_canvas_draw_text(c, pad, map_y + line, 1, success ? 0x6fcf97ffu : 0xff9f43ffu, result);
        char score[80];
        snprintf(score, sizeof score, width < 400 ? "Score %d/100  Rescued %d  Evid. %d"
                                                  : "Leadership %d/100   Rescued %d   Evidence %d",
                 sim->score.total_score, sim->score.hostages_rescued + sim->score.civilians_rescued,
                 sim->score.evidence_secured);
        draw_text_clipped(c, pad, map_y + 2 * line, 1, 0xdde8f5ffu, width, score);
        const int table_y = map_y + 3 * line + 2;
        const int table_w = width < 630 ? width : 630;
        const int row = SDL_min(22, ((int)c->h - pad - 50 - table_y) / (SWAT3_NET_MAX_PLAYERS + 1));
        draw_coop_officer_report(c, ui, sim, pad, table_y, table_w, row);
      }
    }
    int ids[3];
    const int count = coop_debrief_buttons(ui, sim, ids);
    const int y = (int)c->h - pad - 30;
    const int button_width = (width - 8 * (count - 1)) / count;
    if (ui->launch_failed)
      draw_text_clipped(c, pad, y - 20, 1, 0xff9f43ffu, width, "Could not load the mission");
    const int compact = button_width < 116;
    const int hosting = ui->net && swat3_net_mode(ui->net) == SWAT3_NET_HOST;
    const char *leave = hosting ? (compact ? "End" : "End session")
                                : (compact ? "Leave" : "Leave session");
    const char *const labels[] = {compact ? "Next" : "Next mission", "Retry", leave};
    for (int i = 0; i < count; i++)
      add_btn(ui, ids[i], pad + (button_width + 8) * i, y, button_width, 30, labels[ids[i]]);
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_DEBRIEF) {
    const int has_bg = draw_shell_bg(c, tc,
      sim && (sim->score.mission_failed || sim->player.health <= 0) ?
      "SWATDATA/Shellart/Debrief/Debrief_Failed_Backg.bmp":
      "SWATDATA/Shellart/Debrief/Debrief_Succ_Backg.bmp");
    const int s3_layout = (has_bg && (int)c->w >= 640 && (int)c->h >= 480);
    if (s3_layout && sim && sim->roster.officers) {
      static const int dx800[5] = { 318, 255, 384, 513, 642 };
      static const int dy600[5] = {  70, 174, 174, 174, 174 };
      for (int s = 0; s < 5; s++) {
        uint8_t oid = sim->squad_slots[s];
        const char *mug = oid < SWAT3_ROSTER_COUNT ? sim->roster.officers[oid].mugshot : NULL;
        char mpath[32];
        format_face_bmp(mug, mpath, sizeof mpath);
        const struct swat3_image *fi = tc ? swat3_tex_cache_get(tc, mpath, 0) : NULL;
        if (fi) {
          swat3_canvas_blit_scaled(c, fi, dx800[s] * (int)c->w / 800,
                                   dy600[s] * (int)c->h / 600,
                                   48 * (int)c->w / 800, 58 * (int)c->h / 600, 0);
        }
      }
    }
    static const struct shell_button debrief_buttons[]={
      {0,650,519,"SWATDATA/Shellart/Debrief/Debrief_Metro_button.bmp"},
      {2,650,480,"SWATDATA/Shellart/Debrief/Debrief_Restart_button.bmp"}};
    const int have_debrief_shell = (!ui->career_active && can_restart_debrief(ui, sim) &&
                                    shell_buttons_ready(ui, tc, debrief_buttons, 2));
    const int compact = s3_layout && !have_debrief_shell;
    int pad = 28;
    int box_y = s3_layout ? ((int)c->h * 246 / 600) : pad;
    int box_h = s3_layout ? ((int)c->h * 224 / 600) : ((int)c->h / 2);
    swat3_canvas_fill_rect(c, pad, box_y, (int)c->w - pad * 2, box_h,
                           has_bg ? 0x081322ccu : 0x081322e0u);
    swat3_canvas_stroke_rect(c, pad, box_y, (int)c->w - pad * 2, box_h, 0xf2c94cffu);
    int btn_y = box_y + box_h - bh - 10;
    int text_x = pad + 16;
    int text_w = (int)c->w - pad * 2 - 32;
    const char *heading = "LAPD D-PLATOON AFTER-ACTION DEBRIEFING REPORT";
    int heading_sc = compact && text_w < 16 * (int)strlen(heading) + 2 ? 1 : sc;
    swat3_canvas_draw_text(c, text_x, box_y + 12, heading_sc, 0xf2c94cffu, heading);
    /* The 480px layout fits seven detail rows beside the main score. */
    int detail_x = compact ? text_x + text_w / 2 + 16 : text_x;
    int detail_w = text_w - (detail_x - text_x);
    int score_w = compact ? detail_x - text_x - 8 : text_w;
    int status_y = box_y + 40;
    int line_step = compact ? 15 : 18;
    int status_step = compact ? 12 : 14;
    if (sim) {
      char ln[192];
      int ly = box_y + (s3_layout ? 40 : 54);
      snprintf(ln, sizeof ln, compact ? "Arrested: %d / %d"
                                      : "Suspects Restrained (Alive) : %d / %d",
               sim->score.suspects_arrested, sim->score.suspects_total);
      draw_text_clipped(c, text_x, ly, 1, 0x6fcf97ffu, score_w, ln); ly += line_step;
      snprintf(ln, sizeof ln, compact ? "Incapacitated: %d"
                                      : "Suspects Incapacitated      : %d",
               sim->score.suspects_neutralized);
      draw_text_clipped(c, text_x, ly, 1, 0xdde8f5ffu, score_w, ln); ly += line_step;
      snprintf(ln, sizeof ln, compact ? "Civilians Safe: %d / %d"
                                      : "Civilians Rescued Unharmed  : %d / %d",
               sim->score.hostages_rescued + sim->score.civilians_rescued,
               sim->score.hostages_total + sim->score.civilians_total);
      draw_text_clipped(c, text_x, ly, 1, 0x56ccf2ffu, score_w, ln); ly += line_step;
      snprintf(ln, sizeof ln, compact ? "Evidence / TOC: %d / %d"
                                      : "Weapons Secured / TOC Evacs : %d / %d",
               sim->score.evidence_secured, sim->score.toc_reports);
      draw_text_clipped(c, text_x, ly, 1, 0xdde8f5ffu, score_w, ln); ly += line_step;
      unsigned evac = swat3_sim_officers_evacuated(sim);
      if (sim->score.officers_injured || sim->score.officers_down || evac) {
        if (compact) {
          snprintf(ln, sizeof ln, "Down:%d Evac:%u Inj:%d",
                   sim->score.officers_down, evac, sim->score.officers_injured);
        } else {
          char off_cnt[160];
          swat3_objectives_format_officer_counts(sim, sim->score.officers_down,
                                                 evac, off_cnt, sizeof off_cnt);
          snprintf(ln, sizeof ln, "%s   Injured: %d", off_cnt, sim->score.officers_injured);
        }
        draw_text_clipped(c, detail_x, compact ? status_y : ly, 1,
                          sim->score.officers_down ? 0xff6b6bffu : 0xf2c94cffu,
                          detail_w, ln);
        if (compact) status_y += status_step;
        else ly += line_step;
      }
      if (sim->targets_hit || sim->noshoots_hit) {
        snprintf(ln, sizeof ln, compact ? "Targets:%u No-Shoot:%u"
                                      : "Shoot-House Targets Hit     : %u   No-Shoot Hits: %u",
                 (unsigned)sim->targets_hit, (unsigned)sim->noshoots_hit);
        draw_text_clipped(c, detail_x, compact ? status_y : ly, 1,
                          sim->noshoots_hit ? 0xff6b6bffu : 0x6fcf97ffu, detail_w, ln);
        if (compact) status_y += status_step;
        else ly += line_step;
      }
      snprintf(ln, sizeof ln, compact ? "RoE Penalty: -%d pts"
                                      : "Rules of Engagement Penalty : -%d pts",
               sim->score.roe_penalties);
      draw_text_clipped(c, text_x, ly, 1, 0xff9f43ffu, score_w, ln); ly += compact ? 16 : 22;
      snprintf(ln, sizeof ln, compact ? "RATING: %d/100 (%s)"
                                      : "LEADERSHIP RATING: %d / 100  (%s)",
               sim->score.total_score,
               compact ? (sim->score.total_score >= 85 ? "DIST." : "QUAL.")
                       : (sim->score.total_score >= 85 ? "DISTINGUISHED" : "QUALIFIED"));
      if (compact)
        draw_text_clipped(c, text_x, ly, 1, 0xf2c94cffu, score_w, ln);
      else
        swat3_canvas_draw_text(c, text_x, ly, sc, 0xf2c94cffu, ln);
      if (!compact) status_y = ly + 18;
      if (sim->mission_aborted) {
        swat3_canvas_draw_text(c, detail_x, status_y, 1, 0xff6b6bffu, "MISSION ABORTED");
        status_y += status_step;
      } else if (sim->scene_event_mask & (1u << SWAT3_EVT_BOMB_EXPLODED)) {
        draw_text_clipped(c, detail_x, status_y, 1, 0xff6b6bffu, detail_w,
                          sim->objective_strings.bomb_detonation[0]
                              ? sim->objective_strings.bomb_detonation
                              : "BOMB DETONATION");
        status_y += status_step;
      } else if (sim->scene_event_mask & sim->prevent_event_mask) {
        draw_text_clipped(c, detail_x, status_y, 1, 0xff6b6bffu, detail_w,
                          sim->objective_strings.prevent_failed[0]
                              ? sim->objective_strings.prevent_failed
                              : "CRITICAL PREVENTED EVENT OCCURRED");
        status_y += status_step;
      }
      if (sim->valor_earned) {
        swat3_canvas_draw_text(c, detail_x, status_y, 1, 0x6fcf97ffu, "VALOR EVENT AWARDED");
        status_y += status_step;
      }
      if (swat3_objectives_arrest_progress(sim).impossible) {
        draw_text_clipped(c, detail_x, status_y, 1, 0xff9f43ffu, detail_w,
                          compact ? "ARREST OBJ IMPOSSIBLE"
                                  : "REQUIRED ARREST NO LONGER POSSIBLE");
        status_y += status_step;
      }
    }
    if (have_debrief_shell) {
      if (ui->launch_failed)
        swat3_canvas_draw_text(c, text_x, box_y + (s3_layout ? 30 : 34),
                               1, 0xff9f43ffu, "COULD NOT RELOAD THE MISSION");
      shell_buttons(ui, c, tc, debrief_buttons, 2);
      return;
    }
    int y0 = (int)c->h - pad - (bh + 10) * 3 - 8;
    if (ui->career_active && (ui->career.medals_mask || ui->career.last_awarded_medal)) {
      char mbuf[160];
      size_t mpos = 0;
      snprintf(mbuf, sizeof mbuf, "MEDALS:");
      mpos = strlen(mbuf);
      for (int m = 1; m <= 4 && mpos + 32 < sizeof mbuf; m++) {
        if (ui->career.medals_mask & (uint8_t)(1u << (m - 1))) {
          int w = snprintf(mbuf + mpos, sizeof mbuf - mpos, " [%s]", swat3_career_medal_name(m));
          if (w > 0) mpos += (size_t)w;
        }
      }
      if (ui->career.last_awarded_medal >= 1 && ui->career.last_awarded_medal <= 4 &&
          mpos + 18 < sizeof mbuf) {
        snprintf(mbuf + mpos, sizeof mbuf - mpos, "  [M] PLAY VIDEO");
      }
      draw_text_clipped(c, text_x, compact ? box_y + 30 : y0 - 28, 1, 0xf2c94cffu, text_w, mbuf);
    }
    int has_r = can_restart_debrief(ui, sim);
    int n_fb = has_r ? 3 : 2;
    int fb_gap = 8;
    int fb_w = compact ? (text_w - fb_gap * (n_fb - 1)) / n_fb : bw + 40;
    const int narrow_btn = compact && fb_w < 187;
    const char *next_action = narrow_btn ? "NEXT MISSION >>" : "NEXT ASSIGNMENT >>";
    if (career_complete(ui, sim))
      next_action = narrow_btn ? "CAREER RESULTS" : "VIEW CAREER RESULTS";
    else if (is_offline_career(ui) && swat3_career_can_finish_training(&ui->career, sim))
      next_action = narrow_btn ? "END TRAINING >>" : "COMPLETE TRAINING >>";
    else if (ui->career_active) {
      const struct swat3_campaign_chapter *next = swat3_sim_career_chapter(sim, ui->career.next);
      if (ui->career.next <= ui->mission_cursor)
        next_action = narrow_btn ? "TO BRIEFING" : "RETURN TO BRIEFING";
      else if (next && next->first == ui->career.next)
        next_action = narrow_btn ? "NEXT CHAPTER >>" : "BEGIN NEXT CHAPTER >>";
    }
    if (ui->launch_failed) {
      draw_text_clipped(c, detail_x, compact ? status_y : y0 - 40,
                        1, 0xff9f43ffu, detail_w, compact ? "MISSION RELOAD FAILED"
                                                           : "COULD NOT RELOAD THE MISSION");
      status_y += status_step;
    }
    if (ui->career_active && ui->career.save_failed)
      draw_text_clipped(c, detail_x, compact ? status_y : y0 - 16,
                        1, 0xff9f43ffu, detail_w, compact ? "CAREER SAVE FAILED"
                                                           : "CAREER PROGRESS COULD NOT BE SAVED");
    const char *labels[] = {
        next_action,
        narrow_btn ? "RETURN TO HQ" : "RETURN TO HEADQUARTERS",
        ui->career_active ? (narrow_btn ? "RETRY SETUP" : "RETRY SAME SETUP")
                          : (narrow_btn ? "RESTART" : "RESTART MISSION")
    };
    for (int i = 0; i < n_fb; i++)
      add_btn(ui, i, text_x + (compact ? i * (fb_w + fb_gap) : 0),
              compact ? btn_y : y0 + i * (bh + 10), fb_w, bh, labels[i]);
    draw_btns(ui, c, 1);
  } else if (ui->screen == SWAT3_UI_ROSTER) {
    const int has_bg = draw_shell_bg(c, tc, "SWATDATA/Shellart/Metro/Element/Element_background.bmp");
    int compact = ((int)c->w < 520);
    int pad = (int)c->h >= 400 ? 20 : 6;
    int in_x = pad + ((int)c->w >= 480 ? 12 : 4);
    swat3_canvas_fill_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2,
                           has_bg ? 0x081322c4u : 0x081322e0u);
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
            ui->preparing_squad ? "CONTINUE TO LOADOUT" :
            (compact ? "BACK" : "BACK TO LOADOUT"));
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
  if (ui->console.open)
    swat3_console_render(&ui->console, c);
}

void swat3_ui_render_world(struct swat3_ui *ui, const struct swat3_sim *sim,
                          const struct swat3_settings *settings,
                          struct swat3_canvas *c, struct swat3_canvas *world,
                          struct swat3_tex_cache *tc,
                          const struct swat3_scene_sprite_state *sprite_states)
{
  swat3_ui_render_world_interp(ui, sim, settings, c, world, tc, sprite_states, 1.0);
}

void swat3_ui_render(struct swat3_ui *ui, const struct swat3_sim *sim,
                     const struct swat3_settings *settings,
                     struct swat3_canvas *c, struct swat3_tex_cache *tc)
{
  swat3_ui_render_world(ui, sim, settings, c, NULL, tc, NULL);
}
