/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ui: SWAT 3 Shell screens, Tactical 3D HUD + Element Command Tree, and
 * strict menus-only touch enforcement (D-004). */
#include "ui/ui.h"
#include <SDL2/SDL_gamecontroller.h>

#include <math.h>
#include <stdio.h>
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
  ui->chosen_primary = SWAT3_WPN_M4A1;
  ui->chosen_roe = SWAT3_ROE_STEALTH;
  ui->cmd_menu_open = 0;
  snprintf(ui->mp_ip, sizeof ui->mp_ip, "127.0.0.1");
  ui->mp_port = 27960;
  snprintf(ui->mp_status, sizeof ui->mp_status,
           "Self-hosted listen/join ready (TCP :27960 / LAN UDP :27963)");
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
    swat3_canvas_draw_text(c, b->x + 12, ty, sc, fg, b->label);
  }
}

static void draw_wrapped_text(struct swat3_canvas *c, int x, int y, int max_w,
                              int scale, uint32_t col, const char *txt)
{
  char line[160];
  int max_cols = max_w / (8 * scale);
  if (max_cols < 12)
    max_cols = 12;
  if (max_cols > (int)sizeof(line) - 2)
    max_cols = (int)sizeof(line) - 2;
  int lp = 0, row = 0;
  const char *p = txt;
  while (*p && row < 11) {
    if (*p == '\n' || lp >= max_cols) {
      int split = lp;
      if (*p != '\n' && lp >= max_cols) {
        while (split > 10 && line[split - 1] != ' ')
          split--;
        if (split <= 10)
          split = lp;
      }
      char save = line[split];
      line[split] = '\0';
      swat3_canvas_draw_text(c, x, y + row * (10 * scale), scale, col, line);
      row++;
      line[split] = save;
      int rem = lp - split;
      if (rem > 0) {
        while (split < lp && line[split] == ' ') { split++; rem--; }
        memmove(line, line + split, (size_t)rem);
        lp = rem;
      } else {
        lp = 0;
      }
      if (*p == '\n')
        p++;
      continue;
    }
    line[lp++] = *p++;
  }
  if (lp > 0 && row < 11) {
    line[lp] = '\0';
    swat3_canvas_draw_text(c, x, y + row * (10 * scale), scale, col, line);
  }
}

static void activate_btn(struct swat3_ui *ui, struct swat3_sim *sim,
                         struct swat3_settings *st, int btn_id)
{
  enum swat3_ui_screen before = ui->screen;
  switch (ui->screen) {
  case SWAT3_UI_MAIN_MENU:
    if (btn_id == 0) ui->screen = SWAT3_UI_MISSION_SELECT;
    else if (btn_id == 1) { ui->career_stage = 0; ui->mission_cursor = 0; ui->screen = SWAT3_UI_MISSION_SELECT; }
    else if (btn_id == 2) ui->screen = SWAT3_UI_MULTIPLAYER;
    else if (btn_id == 3) ui->screen = SWAT3_UI_OPTIONS;
    else if (btn_id == 4) ui->screen = SWAT3_UI_QUIT_REQUESTED;
    ui->selected_idx = 0;
    break;

  case SWAT3_UI_MISSION_SELECT:
    if (btn_id == 0 && sim && sim->nmissions > 0)
      ui->mission_cursor = (ui->mission_cursor + sim->nmissions - 1u) % sim->nmissions;
    else if (btn_id == 1 && sim && sim->nmissions > 0)
      ui->mission_cursor = (ui->mission_cursor + 1u) % sim->nmissions;
    else if (btn_id == 2)
      ui->screen = SWAT3_UI_ARMORY;
    else if (btn_id == 3) {
      if (sim) {
        sim->player.primary_wpn = ui->chosen_primary;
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
    if (btn_id == 0)
      ui->chosen_primary = (enum swat3_weapon_id)(((int)ui->chosen_primary + 1) % 4);
    else if (btn_id == 1)
      ui->chosen_roe = (ui->chosen_roe == SWAT3_ROE_STEALTH) ? SWAT3_ROE_DYNAMIC : SWAT3_ROE_STEALTH;
    else if (btn_id == 2) {
      if (sim) {
        sim->player.primary_wpn = ui->chosen_primary;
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
    } else if (btn_id == 1) {
      ui->screen = SWAT3_UI_MAIN_MENU;
    }
    break;

  default:
    break;
  }
  if (ui->screen != before) {
    ui->selected_idx = 0;
    ui->nbtns = 0;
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
  for (int i = 0; i < ui->nbtns; i++) {
    const struct swat3_ui_btn *b = &ui->btns[i];
    int px = (int)(norm_x * (float)w);
    int py = (int)(norm_y * (float)h);
    if (px >= b->x && px <= b->x + b->w && py >= b->y && py <= b->y + b->h) {
      ui->selected_idx = i;
      activate_btn(ui, sim, settings, b->id);
      return 1;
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
    return 0;
  }

  int count = ui->screen == SWAT3_UI_MAIN_MENU || ui->screen == SWAT3_UI_MISSION_SELECT ? 5
            : ui->screen == SWAT3_UI_ARMORY ? 4
            : ui->screen == SWAT3_UI_DEBRIEF ? 2 : 3;
  if (ui->selected_idx < 0 || ui->selected_idx >= count) ui->selected_idx = 0;
  if (scancode == 82)
    ui->selected_idx = (ui->selected_idx + count - 1) % count;
  else if (scancode == 81)
    ui->selected_idx = (ui->selected_idx + 1) % count;
  else if (scancode == 40)
    activate_btn(ui, sim, settings, ui->selected_idx);
  else if (scancode == 41) {
    ui->screen = SWAT3_UI_MAIN_MENU;
    ui->selected_idx = 0;
    ui->nbtns = 0;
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

  struct swat3_camera cam;
  memset(&cam, 0, sizeof cam);
  if (self_npc_idx >= 0) {
    const struct swat3_npc *me = &sim->npcs[self_npc_idx];
    cam.pos.x = me->pos.x;
    cam.pos.y = me->pos.y + 58.0f;
    cam.pos.z = me->pos.z;
    cam.yaw_rad = me->yaw_rad;
    cam.pitch_rad = me->pitch_rad;
    cam.fov_y_deg = 65.0f;
    cam.flashlight_on = 1;
    cam.flash_blind = sim->flash_blind;
  } else {
    float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
    float rx = fz, rz = -fx;
    float eye_h = sim->player.crouched ? 38.0f : 60.0f;
    cam.pos.x = sim->player.pos.x + rx * sim->player.lean * 12.0f;
    cam.pos.y = sim->player.pos.y + eye_h;
    cam.pos.z = sim->player.pos.z + rz * sim->player.lean * 12.0f;
    cam.yaw_rad = sim->player.yaw_rad;
    cam.pitch_rad = sim->player.pitch_rad + sim->player.recoil * 0.04f;
    cam.roll_rad = sim->player.lean * 0.11f;
    cam.fov_y_deg = 65.0f;
    cam.flashlight_on = sim->player.flashlight_on;
    cam.flash_blind = sim->flash_blind;
  }

  if (sim->loaded == 1) {
    swat3_canvas_draw_scn(
        c, &cam, &sim->scn,
        (const struct swat3_submodel_xfm *)sim->sub_xfms, tc);
  } else {
    swat3_canvas_clear(c, 0x1a2636ffu);
  }

  /* When rendering as a Co-op Officer (local_slot > 0), draw Host Lead in world */
  if (self_npc_idx >= 0 && sim->has_gsm_officer) {
    float sy_lead = sim->player.crouched ? 0.65f : 1.0f;
    swat3_canvas_draw_gsm_world(c, &cam, &sim->gsm_officer, sim->player.pos,
                                sim->player.yaw_rad, sy_lead, 0xffffffffu, tc);
  }

  for (size_t i = 0; i < sim->nnpcs; i++) {
    if ((int)i == self_npc_idx)
      continue;
    const struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    const struct swat3_gsm *gm = NULL;
    uint32_t tint = 0xffffffffu;
    if (n->role == SWAT3_ROLE_OFFICER && sim->has_gsm_officer) {
      gm = &sim->gsm_officer;
      tint = 0xffffffffu;
    } else if (n->role == SWAT3_ROLE_HOSTAGE && sim->has_gsm_hostage) {
      gm = &sim->gsm_hostage;
      tint = 0xf0e4d8ffu;
    } else if (sim->has_gsm_suspect) {
      gm = &sim->gsm_suspect;
      tint = (n->state == SWAT3_NPC_CUFFED) ? 0x90d898ffu : 0xe8d0c0ffu;
    }
    float sy = (n->state == SWAT3_NPC_SURRENDERING ||
                n->state == SWAT3_NPC_CUFFED) ? 0.62f : 1.0f;
    if (gm)
      swat3_canvas_draw_gsm_world(c, &cam, gm, n->pos, n->yaw_rad, sy, tint, tc);
  }

  for (size_t d = 0; d < sim->ndrops; d++) {
    if (sim->drops[d].active && !sim->drops[d].secured &&
        sim->has_gsm_wpn[SWAT3_WPN_MP5]) {
      swat3_canvas_draw_gsm_world(c, &cam, &sim->gsm_wpns[SWAT3_WPN_MP5],
                                  sim->drops[d].pos, 0.5f, 0.6f, 0xd0d0d0ffu, tc);
    }
  }

  enum swat3_weapon_id w = sim->player.active_wpn;
  if (sim->has_gsm_wpn[w]) {
    float bx = sinf(sim->player.walk_phase) * 0.35f;
    float by = -fabsf(cosf(sim->player.walk_phase)) * 0.25f -
               (sim->player.reload_ticks > 0 ? 3.5f : 0.0f);
    swat3_canvas_draw_gsm_viewmodel(
        c, &sim->gsm_wpns[w], bx, by,
        self_npc_idx >= 0 ? 0.0f : sim->player.recoil,
        self_npc_idx >= 0 ? 0 : (sim->player.muzzle_flash_ticks > 0), tc);
  }

  /* Both bottom panels plus margins must fit before doubling the glyphs. */
  int sc = (c->w >= 1360) ? 2 : 1;
  int pad = 10 * sc;

  swat3_canvas_fill_rect(c, pad, pad, 316 * sc, 64 * sc, 0x081322c8u);
  swat3_canvas_stroke_rect(c, pad, pad, 316 * sc, 64 * sc, 0x3b6e9effu);
  char hdr[96];
  if (self_npc_idx >= 0) {
    snprintf(hdr, sizeof hdr, "CO-OP SLOT %d | MODE: %s",
             ui->local_slot,
             sim->roe_mode == SWAT3_ROE_DYNAMIC ? "DYNAMIC" : "STEALTH");
  } else {
    snprintf(hdr, sizeof hdr, "10-DAVID | MODE: %s",
             sim->roe_mode == SWAT3_ROE_DYNAMIC ? "DYNAMIC" : "STEALTH");
  }
  swat3_canvas_draw_text(c, pad + 6 * sc, pad + 6 * sc, sc,
                         sim->roe_mode == SWAT3_ROE_DYNAMIC ? 0xff9f43ffu : 0x56ccf2ffu, hdr);
  swat3_canvas_draw_text(c, pad + 6 * sc, pad + 20 * sc, sc, 0x6fcf97ffu,
                         "RED 1 RAMIREZ [OK]  RED 2 JACKSON [OK]");

  swat3_canvas_draw_text(c, pad + 6 * sc, pad + 32 * sc, sc, 0x56ccf2ffu,
                         "BLU 1 FISK    [OK]  BLU 2 GIRARD  [OK]");
  snprintf(hdr, sizeof hdr, "ORDER: %s", swat3_cmd_name(sim->active_cmd));
  swat3_canvas_draw_text(c, pad + 6 * sc, pad + 46 * sc, sc, 0xf2c94cffu, hdr);

  /* Top-right: Live TOC Radio Feed */
  int rw = 300 * sc;
  int rx0 = (int)c->w - rw - pad;
  if (rx0 > pad + 320 * sc) {
    swat3_canvas_fill_rect(c, rx0, pad, rw, 54 * sc, 0x081322c0u);
    swat3_canvas_stroke_rect(c, rx0, pad, rw, 54 * sc, 0x2d5378ffu);
    int ry = pad + 6 * sc;
    for (int i = 1; i < 4; i++) {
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
  swat3_canvas_fill_rect(c, cx - 10 * sc, cy, 6 * sc, sc, 0x56f278e0u);
  swat3_canvas_fill_rect(c, cx + 5 * sc,  cy, 6 * sc, sc, 0x56f278e0u);
  swat3_canvas_fill_rect(c, cx, cy - 10 * sc, sc, 6 * sc, 0x56f278e0u);
  swat3_canvas_fill_rect(c, cx, cy + 5 * sc,  sc, 6 * sc, 0x56f278e0u);
  swat3_canvas_fill_rect(c, cx, cy, sc, sc, 0xff5252ffu);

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
  int aw = 276 * sc;
  int ax = (int)c->w - aw - pad;
  swat3_canvas_fill_rect(c, ax, by, aw, 32 * sc, 0x081322c8u);
  swat3_canvas_stroke_rect(c, ax, by, aw, 32 * sc, 0x3b6e9effu);
  swat3_canvas_draw_text(c, ax + 6 * sc, by + 6 * sc, sc, 0xf2c94cffu,
                         swat3_weapon_name(w));
  snprintf(hdr, sizeof hdr, "AMMO %02d/%03d | BANG:%d | HP:%d%%",
           sim->player.mag_ammo[w], sim->player.reserve_ammo[w],
           sim->player.mag_ammo[SWAT3_WPN_FLASHBANG], sim->player.health);
  swat3_canvas_draw_text(c, ax + 6 * sc, by + 18 * sc, sc, 0xe2eef8ffu, hdr);
}

void swat3_ui_render(struct swat3_ui *ui, const struct swat3_sim *sim,
                     const struct swat3_settings *settings,
                     struct swat3_canvas *c,
                     struct swat3_tex_cache *tc)
{
  if (!ui || !c)
    return;
  ui->nbtns = 0;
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

  if (ui->screen == SWAT3_UI_MAIN_MENU) {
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

    if (me) {
      char mhdr[128];
      snprintf(mhdr, sizeof mhdr, "[%zu/%zu] %s",
               ui->mission_cursor + 1u, sim->nmissions, me->title);
      swat3_canvas_draw_text(c, pad + 14, pad + 38, 1, 0x6fcf97ffu, mhdr);
      draw_wrapped_text(c, pad + 14, pad + 58, (int)c->w * 52 / 100, 1,
                        0xdde8f5ffu, me->briefing);
      if (tc && me->slide_bmp[0]) {
        const struct swat3_image *sl = swat3_tex_cache_get(tc, me->slide_bmp, 0);
        if (sl) {
          int sw = (int)c->w * 34 / 100, sh = sw * 3 / 4;
          int sx = (int)c->w - sw - pad - 16, sy = pad + 52;
          swat3_canvas_blit_scaled(c, sl, sx, sy, sw, sh, 0);
          swat3_canvas_stroke_rect(c, sx, sy, sw, sh, 0xf2c94cffu);
        }
      }
    }

    int by0 = (int)c->h - pad - (bh + 6) * 3 - 6;
    int hw = ((int)c->w - pad * 2 - 36) / 2;
    add_btn(ui, 0, pad + 14, by0, hw, bh, "< PREV MISSION");
    add_btn(ui, 1, pad + 22 + hw, by0, hw, bh, "NEXT MISSION >");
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

    static const char * const beauty[4] = {
      "SWATDATA/Shellart/Metro/Gear/gear_M4_Beauty.bmp",
      "SWATDATA/Shellart/Metro/Gear/gear_MP5_Beauty.bmp",
      "SWATDATA/Shellart/Metro/Gear/gear_MP5_Beauty.bmp",
      "SWATDATA/Shellart/Metro/Gear/gear_Benn_Beauty.bmp"
    };
    const struct swat3_image *wb = tc ? swat3_tex_cache_get(tc, beauty[ui->chosen_primary % 4], 1) : NULL;
    if (wb) {
      int iw = (int)c->w * 38 / 100, ih = iw * 5 / 8;
      int ix = (int)c->w - iw - pad - 18, iy = pad + 54;
      swat3_canvas_fill_rect(c, ix, iy, iw, ih, 0x0b1626f0u);
      swat3_canvas_blit_scaled(c, wb, ix, iy, iw, ih, 1);
      swat3_canvas_stroke_rect(c, ix, iy, iw, ih, 0xf2c94cffu);
    }

    /* Element officer face portraits */
    static const char * const faces[4] = {
      "FACE01.BMP", "FACE02.BMP", "FACE03.BMP", "FACE04.BMP"
    };
    for (int f = 0; f < 4; f++) {
      const struct swat3_image *fi = tc ? swat3_tex_cache_get(tc, faces[f], 0) : NULL;
      if (fi) {
        int fx0 = pad + 14 + f * 66, fy0 = pad + 54;
        swat3_canvas_blit_scaled(c, fi, fx0, fy0, 56, 68, 0);
        swat3_canvas_stroke_rect(c, fx0, fy0, 56, 68, 0x56ccf2ffu);
      }
    }

    char wlbl[96], rlbl[96];
    snprintf(wlbl, sizeof wlbl, "PRIMARY: %s", swat3_weapon_name(ui->chosen_primary));
    snprintf(rlbl, sizeof rlbl, "ASSAULT POSTURE: %s",
             ui->chosen_roe == SWAT3_ROE_DYNAMIC ? "DYNAMIC" : "STEALTH");
    int y0 = (int)c->h / 2 + 10;
    add_btn(ui, 0, pad + 14, y0, bw + 60, bh, wlbl);
    add_btn(ui, 1, pad + 14, y0 + bh + 8, bw + 60, bh, rlbl);
    add_btn(ui, 2, pad + 14, y0 + (bh + 8) * 2, bw + 60, bh, "LAUNCH MISSION >>");
    add_btn(ui, 3, pad + 14, y0 + (bh + 8) * 3, bw + 60, bh, "BACK TO BRIEFING");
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
    draw_shell_bg(c, tc, "SWATDATA/Shellart/Debrief/Debrief_Succ_Backg.bmp");
    int pad = 28;
    swat3_canvas_fill_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0x081322e0u);
    swat3_canvas_stroke_rect(c, pad, pad, (int)c->w - pad * 2, (int)c->h - pad * 2, 0xf2c94cffu);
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
    int y0 = (int)c->h - pad - (bh + 10) * 2 - 8;
    add_btn(ui, 0, pad + 16, y0, bw + 40, bh, "NEXT ASSIGNMENT >>");
    add_btn(ui, 1, pad + 16, y0 + bh + 10, bw + 40, bh, "RETURN TO HEADQUARTERS");
    draw_btns(ui, c, 1);
  }
}
