/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tactical_hud: clean-room 5-role UI*.dat parser and role/mode HUD evaluator. */
#include "sim/tactical_hud.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/loop.h"
#include "core/settings.h"
#include "fmt/mission.h"
#include "input/input.h"
#include "sa/sa.h"
#include "sim/items.h"
#include "sim/sim.h"
#include "sim/text.h"
#include "vfs/vfs.h"

static void hud_copy(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0)
    return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t n = strlen(src);
  if (n >= cap)
    n = cap - 1u;
  memcpy(dst, src, n);
  dst[n] = '\0';
}

static char hud_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int hud_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (hud_lo(*a) != hud_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int hud_int(const char *s, int lo, int hi, int fallback)
{
  if (!s || !*s || hud_ieq(s, "NONE"))
    return fallback;
  char *end = NULL;
  long v = strtol(s, &end, 10);
  if (end == s || *end != '\0')
    return fallback;
  if (v < (long)lo) return lo;
  if (v > (long)hi) return hi;
  return (int)v;
}

const char *swat3_hud_role_filename(enum swat3_hud_role role)
{
  static const char *const files[SWAT3_HUD_ROLE_COUNT] = {
    [SWAT3_HUD_ROLE_OFFICER_LEAD] = "UIOfficerLead.dat",
    [SWAT3_HUD_ROLE_OFFICER]      = "UIOfficer.dat",
    [SWAT3_HUD_ROLE_DM]           = "UIDeathmatch.dat",
    [SWAT3_HUD_ROLE_DM_LEAD]      = "UIDMLead.dat",
    [SWAT3_HUD_ROLE_DM_OFFICER]   = "UIDMOfficer.dat"
  };
  return (unsigned)role < SWAT3_HUD_ROLE_COUNT ? files[role] : "UIOfficerLead.dat";
}

const char *swat3_hud_role_name(enum swat3_hud_role role)
{
  static const char *const names[SWAT3_HUD_ROLE_COUNT] = {
    [SWAT3_HUD_ROLE_OFFICER_LEAD] = "Element Lead",
    [SWAT3_HUD_ROLE_OFFICER]      = "Officer",
    [SWAT3_HUD_ROLE_DM]           = "Deathmatch",
    [SWAT3_HUD_ROLE_DM_LEAD]      = "TDM Lead",
    [SWAT3_HUD_ROLE_DM_OFFICER]   = "TDM Officer"
  };
  return (unsigned)role < SWAT3_HUD_ROLE_COUNT ? names[role] : "Element Lead";
}

enum swat3_hud_role swat3_hud_resolve_role(int local_slot, int match_mode, int force_subordinate)
{
  if (match_mode == 1)
    return SWAT3_HUD_ROLE_DM;
  const int sub = (local_slot > 0) || (force_subordinate != 0);
  if (match_mode == 2)
    return sub ? SWAT3_HUD_ROLE_DM_OFFICER : SWAT3_HUD_ROLE_DM_LEAD;
  return sub ? SWAT3_HUD_ROLE_OFFICER : SWAT3_HUD_ROLE_OFFICER_LEAD;
}

static int parse_role_buf(const char *data, size_t len, struct swat3_hud_role_table *rt)
{
  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text(data, len, SWAT3_TACTICAL_UI, &doc, NULL) != 0)
    return -1;
  for (size_t b = 0; b < doc.nblocks; b++) {
    const struct swat3_mission_block *blk = &doc.blocks[b];
    if (blk->section == SWAT3_SECTION_BUTTONS && blk->nrows > 0) {
      rt->nbuttons = 0;
      for (size_t r = 0; r < blk->nrows && rt->nbuttons < SWAT3_HUD_MAX_BUTTONS; r++) {
        const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
        if (row->nfields < 5u) continue;
        const char **f = &doc.fields[row->first_field];
        struct swat3_hud_button_def *dst = &rt->buttons[rt->nbuttons++];
        memset(dst, 0, sizeof *dst);
        hud_copy(dst->name, sizeof dst->name, f[0]);
        hud_copy(dst->item, sizeof dst->item, f[1]);
        dst->x_off = (int16_t)hud_int(f[2], -4096, 4096, 0);
        dst->y_off = (int16_t)hud_int(f[3], -4096, 4096, 0);
        dst->btn_type = (uint8_t)hud_int(f[4], 0, 2, 0);
      }
      rt->loaded = 1;
    } else if (blk->section == SWAT3_SECTION_INDICATORS && blk->nrows > 0) {
      rt->nindicators = 0;
      for (size_t r = 0; r < blk->nrows && rt->nindicators < SWAT3_HUD_MAX_INDICATORS; r++) {
        const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
        if (row->nfields < 13u) continue;
        const char **f = &doc.fields[row->first_field];
        struct swat3_hud_indicator_def *dst = &rt->indicators[rt->nindicators++];
        memset(dst, 0, sizeof *dst);
        hud_copy(dst->name, sizeof dst->name, f[0]);
        hud_copy(dst->sprite, sizeof dst->sprite, f[1]);
        dst->num_sprites = (uint8_t)hud_int(f[2], 0, 255, 0);
        dst->pos = (uint8_t)hud_int(f[3], 0, 9, 0);
        dst->x_off = (int16_t)hud_int(f[4], -4096, 4096, 0);
        dst->y_off = (int16_t)hud_int(f[5], -4096, 4096, 0);
        dst->frames = (uint8_t)hud_int(f[6], 0, 255, 0);
        dst->tenth_sec = (uint8_t)hud_int(f[7], 0, 255, 0);
        dst->repeat_frames = (uint8_t)hud_int(f[8], 0, 1, 0);
        hud_copy(dst->text_key, sizeof dst->text_key, f[9]);
        dst->font_style = (uint8_t)hud_int(f[10], 0, 15, 0);
        hud_copy(dst->sound, sizeof dst->sound, f[11]);
        dst->repeat_sound = (uint8_t)hud_int(f[12], 0, 1, 0);
      }
      rt->loaded = 1;
    } else if (blk->section == SWAT3_SECTION_MENU && blk->nrows > 0) {
      rt->nmenu = 0;
      for (size_t r = 0; r < blk->nrows && rt->nmenu < SWAT3_HUD_MAX_MENU_ROWS; r++) {
        const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
        if (row->nfields < 14u) continue;
        const char **f = &doc.fields[row->first_field];
        struct swat3_hud_menu_row *dst = &rt->menu[rt->nmenu++];
        memset(dst, 0, sizeof *dst);
        dst->menu_id = (uint16_t)hud_int(f[0], 0, 65535, 0);
        dst->button = (uint8_t)hud_int(f[1], 0, 9, 0);
        dst->next_menu = (uint16_t)hud_int(f[2], 0, 65535, 0);
        hud_copy(dst->text_key, sizeof dst->text_key, f[3]);
        hud_copy(dst->noun, sizeof dst->noun, f[4]);
        hud_copy(dst->verb, sizeof dst->verb, f[5]);
        hud_copy(dst->cue_case, sizeof dst->cue_case, f[6]);
        hud_copy(dst->cur_cmd, sizeof dst->cur_cmd, f[7]);
        hud_copy(dst->sent_cmd, sizeof dst->sent_cmd, f[8]);
        dst->team_sel = (uint8_t)hud_int(f[9], 0, 255, 3);
        dst->mode_mask = (uint8_t)hud_int(f[10], 0, 255, 3);
        dst->target = (uint8_t)hud_int(f[11], 0, 255, 0);
        dst->location = (uint8_t)hud_int(f[12], 0, 255, 3);
        dst->sent_to = (uint8_t)hud_int(f[13], 0, 255, 0);
        if (row->nfields >= 15u) {
          dst->has_mpo = 1;
          dst->mpo = (uint8_t)hud_int(f[14], 0, 255, 0);
        }
      }
      rt->loaded = 1;
    }
  }
  swat3_fmt_free_mission_text(&doc);
  return rt->loaded ? 0 : -1;
}

static int visit_mod_ui_cb(const char *data, size_t len, void *ctx)
{
  (void)parse_role_buf(data, len, (struct swat3_hud_role_table *)ctx);
  return 0;
}

void swat3_tactical_hud_init(struct swat3_tactical_hud_catalog *cat)
{
  if (!cat) return;
  memset(cat, 0, sizeof *cat);
}

int swat3_tactical_hud_load(struct swat3_tactical_hud_catalog *cat, struct swat3_vfs *vfs)
{
  if (!cat) return -1;
  memset(cat, 0, sizeof *cat);
  if (!vfs) return 0;

  for (int i = 0; i < SWAT3_HUD_ROLE_COUNT; i++) {
    const char *fname = swat3_hud_role_filename((enum swat3_hud_role)i);
    char path[96];
    snprintf(path, sizeof path, "SWATDATA/Data/Global/%s", fname);
    uint8_t *buf = NULL;
    size_t len = 0;
    if (swat3_vfs_slurp(vfs, path, &buf, &len) != 0 &&
        swat3_vfs_slurp_basename(vfs, fname, &buf, &len) != 0)
      continue;
    if (buf) {
      (void)parse_role_buf((const char *)buf, len, &cat->roles[i]);
      free(buf);
    }
    char modname[48];
    snprintf(modname, sizeof modname, "mod%s", fname);
    (void)swat3_vfs_visit_basename(vfs, modname, visit_mod_ui_cb, &cat->roles[i]);
  }

  for (int i = 0; i < SWAT3_HUD_ROLE_COUNT; i++) {
    cat->total_buttons += cat->roles[i].nbuttons;
    cat->total_indicators += cat->roles[i].nindicators;
    cat->total_menu_rows += cat->roles[i].nmenu;
  }
  return 0;
}

const struct swat3_hud_role_table *swat3_hud_role_get(const struct swat3_tactical_hud_catalog *cat,
                                                       enum swat3_hud_role role)
{
  if (!cat || (unsigned)role >= SWAT3_HUD_ROLE_COUNT)
    return NULL;
  return cat->roles[role].loaded ? &cat->roles[role] : NULL;
}

const struct swat3_hud_indicator_def *swat3_hud_find_indicator(const struct swat3_hud_role_table *rt,
                                                                const char *name)
{
  if (!rt || !name) return NULL;
  for (size_t i = 0; i < rt->nindicators; i++)
    if (hud_ieq(rt->indicators[i].name, name))
      return &rt->indicators[i];
  return NULL;
}

const struct swat3_hud_button_def *swat3_hud_find_button(const struct swat3_hud_role_table *rt,
                                                          const char *name)
{
  if (!rt || !name) return NULL;
  for (size_t i = 0; i < rt->nbuttons; i++)
    if (hud_ieq(rt->buttons[i].name, name))
      return &rt->buttons[i];
  return NULL;
}

void swat3_hud_anchor_xy(uint8_t pos, int16_t x_off, int16_t y_off,
                         int canvas_w, int canvas_h, int elem_w, int elem_h,
                         int *out_x, int *out_y)
{
  int bx = 0, by = 0;
  switch (pos) {
  case SWAT3_HUD_POS_TOP_CENTER:    bx = (canvas_w - elem_w) / 2; by = 0; break;
  case SWAT3_HUD_POS_TOP_RIGHT:     bx = canvas_w - elem_w; by = 0; break;
  case SWAT3_HUD_POS_RIGHT_CENTER:  bx = canvas_w - elem_w; by = (canvas_h - elem_h) / 2; break;
  case SWAT3_HUD_POS_BOTTOM_RIGHT:  bx = canvas_w - elem_w; by = canvas_h - elem_h; break;
  case SWAT3_HUD_POS_BOTTOM_CENTER: bx = (canvas_w - elem_w) / 2; by = canvas_h - elem_h; break;
  case SWAT3_HUD_POS_BOTTOM_LEFT:   bx = 0; by = canvas_h - elem_h; break;
  case SWAT3_HUD_POS_LEFT_CENTER:   bx = 0; by = (canvas_h - elem_h) / 2; break;
  case SWAT3_HUD_POS_TOP_LEFT:      bx = 0; by = 0; break;
  case SWAT3_HUD_POS_CENTER:        bx = (canvas_w - elem_w) / 2; by = (canvas_h - elem_h) / 2; break;
  default:                          bx = 0; by = 0; break;
  }
  if (out_x) *out_x = bx + (int)x_off;
  if (out_y) *out_y = by + (int)y_off;
}

static int button_util_id(const char *item)
{
  if (hud_ieq(item, "Flashbang")) return SWAT3_UTIL_FLASHBANG;
  if (hud_ieq(item, "CSGas"))     return SWAT3_UTIL_CSGAS;
  if (hud_ieq(item, "Chemlite") || hud_ieq(item, "Lightstick")) return SWAT3_UTIL_CHEMLITE;
  if (hud_ieq(item, "Semtex"))    return SWAT3_UTIL_SEMTEX;
  if (hud_ieq(item, "Toolkit"))   return SWAT3_UTIL_TOOLKIT;
  if (hud_ieq(item, "Handcuffs")) return SWAT3_UTIL_HANDCUFFS;
  if (hud_ieq(item, "OptiWand"))  return SWAT3_UTIL_OPTIWAND;
  return -1;
}

void swat3_hud_eval_button(const struct swat3_sim *sim, const struct swat3_player *local,
                           const struct swat3_hud_button_def *btn,
                           struct swat3_hud_button_state *out)
{
  if (!out) return;
  memset(out, 0, sizeof *out);
  if (!sim || !local || !btn) return;
  const struct swat3_kit *kit = &local->kit;
  char key[32];
  snprintf(key, sizeof key, "btn_%.24s", btn->name);
  const char *resolved = sim->text ? swat3_text_find(sim->text, key) : NULL;
  hud_copy(out->label, sizeof out->label, (resolved && *resolved) ? resolved : btn->name);

  if (btn->btn_type == 0) {
    const int is_pri = hud_ieq(btn->name, "gun1");
    const swat3_weapon_id wid = is_pri ? kit->primary_wpn : kit->sidearm;
    const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, wid);
    out->available = (uint8_t)(gun != NULL);
    out->active = (uint8_t)(out->available && kit->active_wpn == wid);
    if (gun) {
      out->count = (int32_t)kit->mag_ammo[kit->ammo_slot][wid];
      if (!resolved || !*resolved)
        hud_copy(out->label, sizeof out->label, gun->name);
      snprintf(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/%s.bmp",
               is_pri ? "ui_M4_primary" : "ui_1911_secondary");
    }
    if (!out->active && out->available)
      out->action = SWAT3_ACTION_BIT(SWAT3_ACTION_SWAP_WEAPON);
  } else if (btn->btn_type == 1) {
    const int uid = button_util_id(btn->item);
    static const char *const sprites[SWAT3_UTIL_COUNT] = {
      [SWAT3_UTIL_FLASHBANG] = "SWATDATA/UI/ui_Flashbang_redical.bmp",
      [SWAT3_UTIL_CSGAS]     = "SWATDATA/UI/ui_CS_redical.bmp",
      [SWAT3_UTIL_CHEMLITE]  = "SWATDATA/UI/ui_Glowstick_redical.bmp",
      [SWAT3_UTIL_SEMTEX]    = "SWATDATA/UI/ui_C2_redical.bmp",
      [SWAT3_UTIL_TOOLKIT]   = "SWATDATA/UI/ui_Picklock_redical.bmp",
      [SWAT3_UTIL_HANDCUFFS] = "SWATDATA/UI/ui_Hcuff_redical.bmp",
      [SWAT3_UTIL_OPTIWAND]  = "SWATDATA/UI/ui_optiwand_redical.bmp"
    };
    if (uid >= 0 && uid < SWAT3_UTIL_COUNT) {
      int cnt = (int)kit->util_counts[uid];
      if (uid == SWAT3_UTIL_FLASHBANG && kit->flashbangs > cnt)
        cnt = kit->flashbangs;
      out->count = (int32_t)cnt;
      out->available = (uint8_t)(cnt > 0);
      out->active = (uint8_t)(kit->active_util == (uint8_t)uid);
      out->action = SWAT3_ACT_EXT_UTIL_SELECT(uid);
      hud_copy(out->sprite_path, sizeof out->sprite_path, sprites[uid]);
    }
  } else {
    const int slot = hud_ieq(btn->name, "ammo2") ? 1 : 0;
    const swat3_weapon_id wid = kit->active_wpn;
    out->available = (uint8_t)(swat3_weapon_get(&sim->weapons, wid) != NULL);
    out->active = (uint8_t)(out->available && kit->ammo_slot == slot);
    if (out->available)
      out->count = (int32_t)(kit->mag_ammo[slot][wid] + kit->reserve_ammo[slot][wid]);
    out->action = slot == 0 ? SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO1)
                            : SWAT3_ACTION_BIT(SWAT3_ACTION_AMMO2);
    snprintf(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_F%d_greyed.bmp",
             slot == 0 ? 11 : 12);
  }
}

static int player_in_cs_gas(const struct swat3_sim *sim, const struct swat3_player *local)
{
  for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; i++) {
    const struct swat3_gas_cloud *gc = &sim->gas_clouds[i];
    if (!gc->active) continue;
    float dx = local->pos.x - gc->pos.x;
    float dy = local->pos.y - gc->pos.y;
    float dz = local->pos.z - gc->pos.z;
    if (dx * dx + dy * dy + dz * dz <= gc->radius * gc->radius)
      return 1;
  }
  return 0;
}

void swat3_hud_eval_indicator(const struct swat3_sim *sim, const struct swat3_player *local,
                              const struct swat3_hud_indicator_def *ind,
                              int canvas_w, int canvas_h, int elem_w, int elem_h,
                              int has_use_target, int target_kind,
                              int chat_open, int cmd_open,
                              struct swat3_hud_indicator_state *out)
{
  if (!out) return;
  memset(out, 0, sizeof *out);
  if (!sim || !local || !ind) return;
  out->font_style = ind->font_style;
  hud_copy(out->sound, sizeof out->sound, hud_ieq(ind->sound, "NONE") ? "" : ind->sound);
  swat3_hud_anchor_xy(ind->pos, ind->x_off, ind->y_off, canvas_w, canvas_h,
                      elem_w, elem_h, &out->x, &out->y);

  const uint64_t ticks_per_frame = ind->tenth_sec ? ((uint64_t)ind->tenth_sec * 3u) : 1u;
  const uint8_t anim_frame = (ind->frames > 1)
      ? (uint8_t)((sim->tick / (ticks_per_frame ? ticks_per_frame : 1u)) % ind->frames)
      : 0u;

  if (hud_ieq(ind->name, "HealthMeter")) {
    int hp = local->health;
    if (hp < 1) hp = 1;
    if (hp > 100) hp = 100;
    snprintf(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_EKG_%d0.BMP", (hp + 9) / 10);
    out->visible = 1;
    out->frame = anim_frame;
  } else if (hud_ieq(ind->name, "DeathMeter")) {
    out->visible = (uint8_t)(local->health <= 25);
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_redline.bmp");
    out->frame = anim_frame;
    out->active_sound = (uint8_t)(local->health > 0 && local->health <= 25);
  } else if (hud_ieq(ind->name, "FlammableGas")) {
    out->visible = (uint8_t)player_in_cs_gas(sim, local);
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_gas_strip.bmp");
    out->frame = anim_frame;
    out->active_sound = out->visible;
  } else if (hud_ieq(ind->name, "Exit")) {
    out->visible = (uint8_t)(sim->mission_exit_cell > 0);
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_EXIT.BMP");
    const char *txt = (sim->text && ind->text_key[0] && !hud_ieq(ind->text_key, "NONE"))
                    ? swat3_text_find(sim->text, ind->text_key) : NULL;
    hud_copy(out->text, sizeof out->text, (txt && *txt) ? txt : "Exit");
  } else if (hud_ieq(ind->name, "Mode")) {
    out->visible = 1;
    snprintf(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_Mode_%d.bmp",
             sim->roe_mode == SWAT3_ROE_DYNAMIC ? 2 : 1);
  } else if (hud_ieq(ind->name, "Progress")) {
    out->visible = (uint8_t)(local->kit.channel_kind != SWAT3_CHAN_NONE && local->kit.channel_ticks > 0);
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_Slider_strip.bmp");
    if (out->visible && ind->frames > 0) {
      const int is_c2 = local->kit.channel_kind == SWAT3_CHAN_SEMTEX;
      const double seconds = is_c2 ? sim->ballistics.cfg.c2_apply_time
                                   : sim->ballistics.cfg.toolkit_time;
      const double raw_ticks = seconds * SWAT3_TICK_RATE_HZ;
      int total_ticks = is_c2 ? 75 : 150;
      if (isfinite(raw_ticks) && raw_ticks > 0.0)
        total_ticks = raw_ticks <= 1.0 ? 1 : raw_ticks >= 1800.0 ? 1800 : (int)lround(raw_ticks);

      const int remaining = local->kit.channel_ticks;
      if (remaining < total_ticks)
        out->frame = (uint8_t)(((total_ticks - remaining) * ind->frames) / total_ticks);
    }
  } else if (hud_ieq(ind->name, "Throw")) {
    for (size_t i = 0; i < sim->nthrown; i++) {
      if (sim->thrown[i].active) {
        out->visible = 1;
        break;
      }
    }
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_Slider_strip.bmp");
    out->frame = anim_frame;
  } else if (hud_ieq(ind->name, "Compass")) {
    out->visible = 1;
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_compass1.bmp");
    if (ind->frames > 0) {
      float two_pi = 6.283185307f;
      float norm = fmodf(local->yaw_rad, two_pi);
      if (norm < 0.0f) norm += two_pi;
      out->frame = (uint8_t)(((unsigned)lroundf((norm / two_pi) * (float)ind->frames)) % ind->frames);
    }
  } else if (hud_ieq(ind->name, "DialogText")) {
    out->visible = 1;
  } else if (hud_ieq(ind->name, "Chat")) {
    out->visible = (uint8_t)(chat_open != 0);
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_Chat1.bmp");
  } else if (hud_ieq(ind->name, "CommandMenu")) {
    out->visible = (uint8_t)(cmd_open != 0);
  } else if (hud_ieq(ind->name, "TargetObject")) {
    out->visible = (uint8_t)(target_kind == 1);
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_target_obj.bmp");
    out->frame = anim_frame;
  } else if (hud_ieq(ind->name, "TargetCharacter")) {
    out->visible = (uint8_t)(target_kind >= 2);
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_target_char.bmp");
  } else if (hud_ieq(ind->name, "GenericUse")) {
    out->visible = (uint8_t)(has_use_target != 0);
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_Tick.bmp");
    out->frame = anim_frame;
  } else if (hud_ieq(ind->name, "InteractTick")) {
    out->visible = (uint8_t)(has_use_target != 0 || local->kit.channel_kind != SWAT3_CHAN_NONE);
    hud_copy(out->sprite_path, sizeof out->sprite_path, "SWATDATA/UI/ui_Interact_Tick.bmp");
    out->frame = anim_frame;
  }
}

static const char *hud_text_or(const struct swat3_sim *sim, const char *key, const char *fallback)
{
  if (sim && sim->text && key && *key) {
    const char *v = swat3_text_find(sim->text, key);
    if (v && *v) return v;
  }
  return fallback;
}

static const char *hint_key_name(const struct swat3_settings *settings, enum swat3_key_binding b)
{
  return swat3_input_key_name(swat3_input_key(settings, b));
}

void swat3_hud_format_role_hints(const struct swat3_sim *sim,
                                 const struct swat3_settings *settings,
                                 enum swat3_hud_role role,
                                 int flashlight_on,
                                 char *top_hdr, size_t top_cap,
                                 char *menu_hint, size_t menu_cap,
                                 char *bot_hint, size_t bot_cap)
{
  const int is_dyn = sim && sim->roe_mode == SWAT3_ROE_DYNAMIC;
  const char *mode_txt = hud_text_or(sim, is_dyn ? "StealthOff" : "StealthOn",
                                     is_dyn ? "DYNAMIC" : "STEALTH");

  const char *role_txt = hud_text_or(sim, "Leader", "ELEMENT LEAD");
  switch (role) {
  case SWAT3_HUD_ROLE_OFFICER_LEAD:
    role_txt = hud_text_or(sim, "Leader", "Element Leader");
    break;
  case SWAT3_HUD_ROLE_OFFICER:
    role_txt = hud_text_or(sim, "Officers", "OFFICERS");
    break;
  case SWAT3_HUD_ROLE_DM:
    role_txt = hud_text_or(sim, "prompt_free_for_all", "Deathmatch");
    break;
  case SWAT3_HUD_ROLE_DM_LEAD:
    role_txt = hud_text_or(sim, "prompt_team_deathmatch", "Team Deathmatch");
    break;
  case SWAT3_HUD_ROLE_DM_OFFICER:
    role_txt = hud_text_or(sim, "prompt_team_deathmatch", "Team Deathmatch");
    break;
  default:
    break;
  }

  if (top_hdr && top_cap > 0) {
    if (role == SWAT3_HUD_ROLE_DM) {
      snprintf(top_hdr, top_cap, "%.48s", role_txt);
    } else if (role == SWAT3_HUD_ROLE_DM_OFFICER) {
      snprintf(top_hdr, top_cap, "%.36s | %.20s | %.24s",
               role_txt, hud_text_or(sim, "Officers", "OFFICERS"), mode_txt);
    } else {
      snprintf(top_hdr, top_cap, "%.42s | MODE: %.28s", role_txt, mode_txt);
    }
  }

  if (menu_hint && menu_cap > 0) {
    menu_hint[0] = '\0';
    const struct swat3_hud_role_table *rt = sim && sim->hud_cat
                                          ? swat3_hud_role_get(sim->hud_cat, role) : NULL;
    if (rt && rt->nmenu > 0) {
      size_t used = 0;
      uint8_t seen_btn = 0;
      for (size_t i = 0; i < rt->nmenu && used + 12 < menu_cap; i++) {
        const struct swat3_hud_menu_row *mr = &rt->menu[i];
        if (mr->menu_id != 1 || mr->button < 1 || mr->button > 7)
          continue;
        const uint8_t bit = (uint8_t)(1u << mr->button);
        if (seen_btn & bit)
          continue;
        seen_btn |= bit;
        const char *lbl = hud_text_or(sim, mr->text_key, mr->text_key);
        int w = snprintf(menu_hint + used, menu_cap - used, "%s[%u] %.20s",
                         used ? " " : "", (unsigned)mr->button, lbl);
        if (w > 0 && (size_t)w < menu_cap - used)
          used += (size_t)w;
        else
          break;
      }
    }
    if (!menu_hint[0]) {
      if (role == SWAT3_HUD_ROLE_DM)
        snprintf(menu_hint, menu_cap, "[1] Compliance  [2] Custom Chat");
      else if (role == SWAT3_HUD_ROLE_OFFICER || role == SWAT3_HUD_ROLE_DM_OFFICER)
        snprintf(menu_hint, menu_cap, "[1] Leader  [2] Team  [3] Cover  [4] Report");
      else
        snprintf(menu_hint, menu_cap, "[1] Element  [2] Red  [3] Blue  [4] Report");
    }
  }

  if (bot_hint && bot_cap > 0) {
    enum swat3_key_binding shout = swat3_input_key(settings, SWAT3_KEY_SHOUT)
                                 ? SWAT3_KEY_SHOUT : SWAT3_KEY_ORDER_WHEEL;
    const char *comply_lbl = (role == SWAT3_HUD_ROLE_DM) ? "COMPLY" : "SHOUT";
    const char *use_key = hint_key_name(settings, SWAT3_KEY_USE);
    const char *fl_key = hint_key_name(settings, SWAT3_KEY_FLASHLIGHT);
    if (role == SWAT3_HUD_ROLE_DM) {
      snprintf(bot_hint, bot_cap, "[%.6s] %.8s  [%.6s] LIGHT %s",
               hint_key_name(settings, shout), comply_lbl,
               fl_key, flashlight_on ? "ON" : "OFF");
    } else if (role == SWAT3_HUD_ROLE_OFFICER || role == SWAT3_HUD_ROLE_DM_OFFICER) {
      snprintf(bot_hint, bot_cap, "[%.6s] %.8s  [%.6s] USE  [%.6s] LIGHT %s",
               hint_key_name(settings, SWAT3_KEY_COMMANDS), "RESPOND",
               use_key, fl_key, flashlight_on ? "ON" : "OFF");
    } else {
      snprintf(bot_hint, bot_cap, "[%.6s] %.8s  [%.6s] USE  [%.6s] LIGHT %s",
               hint_key_name(settings, shout), comply_lbl,
               use_key, fl_key, flashlight_on ? "ON" : "OFF");
    }
  }
}

static int hud_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle) return 0;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p; p++) {
    size_t k = 0;
    while (k < nl && p[k] && hud_lo(p[k]) == hud_lo(needle[k]))
      k++;
    if (k == nl)
      return 1;
  }
  return 0;
}

static int hud_ends_with_ci(const char *s, const char *suf)
{
  if (!s || !suf) return 0;
  size_t sl = strlen(s), fl = strlen(suf);
  if (sl < fl) return 0;
  return hud_ieq(s + (sl - fl), suf);
}

enum swat3_tac_order swat3_hud_sent_cmd_to_order(const char *sent_cmd)
{
  if (!sent_cmd || !*sent_cmd) return SWAT3_ORDER_NONE;
  if (hud_ieq(sent_cmd, "FallIn")) return SWAT3_ORDER_FALL_IN;
  if (hud_ieq(sent_cmd, "Clear") || hud_ieq(sent_cmd, "Search") ||
      hud_ieq(sent_cmd, "SearchLeft") || hud_ieq(sent_cmd, "SearchRight") ||
      hud_ieq(sent_cmd, "SearchCont"))
    return SWAT3_ORDER_MOVE_CLEAR;
  if (hud_ieq(sent_cmd, "Stack")) return SWAT3_ORDER_STACK;
  if (hud_ieq(sent_cmd, "TryDoor")) return SWAT3_ORDER_TRY_DOOR;
  if (hud_ieq(sent_cmd, "PickLock")) return SWAT3_ORDER_PICK_LOCK;
  if (hud_ieq(sent_cmd, "Mirror")) return SWAT3_ORDER_MIRROR;
  if (hud_ieq(sent_cmd, "StackClear")) return SWAT3_ORDER_OPEN_CLEAR;
  if (hud_ieq(sent_cmd, "BangClear")) return SWAT3_ORDER_BANG_CLEAR;
  if (hud_ieq(sent_cmd, "StackGasClear") || hud_ieq(sent_cmd, "GasClear"))
    return SWAT3_ORDER_GAS_CLEAR;
  if (hud_ieq(sent_cmd, "BreachClear")) return SWAT3_ORDER_BREACH_CLEAR;
  if (hud_ieq(sent_cmd, "BreachBang")) return SWAT3_ORDER_BREACH_BANG;
  if (hud_ieq(sent_cmd, "BreachGasClear")) return SWAT3_ORDER_BREACH_GAS;
  if (hud_ieq(sent_cmd, "Cover")) return SWAT3_ORDER_COVER_HOLD;
  if (hud_ieq(sent_cmd, "Restrain")) return SWAT3_ORDER_RESTRAIN_SECURE;
  if (hud_ieq(sent_cmd, "Disable")) return SWAT3_ORDER_DISABLE;
  if (hud_ieq(sent_cmd, "DeployBang")) return SWAT3_ORDER_DEPLOY_BANG;
  if (hud_ieq(sent_cmd, "DeployGas")) return SWAT3_ORDER_DEPLOY_GAS;
  if (hud_ieq(sent_cmd, "DeployC2")) return SWAT3_ORDER_DEPLOY_C2;
  if (hud_ieq(sent_cmd, "DeployChem")) return SWAT3_ORDER_DEPLOY_CHEM;
  if (hud_ieq(sent_cmd, "DeploySlug")) return SWAT3_ORDER_DEPLOY_SLUG;
  return SWAT3_ORDER_NONE;
}

enum swat3_sub_response swat3_hud_sent_cmd_to_sub_response(const char *sent_cmd)
{
  if (!sent_cmd || !*sent_cmd) return SWAT3_SUB_RESP_NONE;
  if (hud_ieq(sent_cmd, "InPosition")) return SWAT3_SUB_RESP_IN_POSITION;
  if (hud_ieq(sent_cmd, "CompleteOrder")) return SWAT3_SUB_RESP_COMPLETE;
  if (hud_ieq(sent_cmd, "AbortOrder") || hud_ends_with_ci(sent_cmd, "CmdNo"))
    return SWAT3_SUB_RESP_ABORT;
  if (hud_ieq(sent_cmd, "DoorLocked")) return SWAT3_SUB_RESP_DOOR_LOCKED;
  if (hud_ieq(sent_cmd, "DoorOpen")) return SWAT3_SUB_RESP_DOOR_OPEN;
  if (hud_ieq(sent_cmd, "EnterYes")) return SWAT3_SUB_RESP_ENTER_YES;
  if (hud_ieq(sent_cmd, "EnterNo")) return SWAT3_SUB_RESP_ENTER_NO;
  if (hud_ends_with_ci(sent_cmd, "Cmd")) return SWAT3_SUB_RESP_COMPLETE;
  return SWAT3_SUB_RESP_NONE;
}

const char *swat3_tac_order_to_officer_cur_cmd(enum swat3_tac_order order)
{
  switch (order) {
  case SWAT3_ORDER_NONE:            return "NoCmd";
  case SWAT3_ORDER_FALL_IN:         return "FallInCmd";
  case SWAT3_ORDER_MOVE_CLEAR:      return "ClearCmd";
  case SWAT3_ORDER_STACK:           return "StackCmd";
  case SWAT3_ORDER_TRY_DOOR:        return "TryDoorCmd";
  case SWAT3_ORDER_PICK_LOCK:       return "PickLockCmd";
  case SWAT3_ORDER_MIRROR:          return "MirrorCmd";
  case SWAT3_ORDER_OPEN_CLEAR:      return "ClearCmd";
  case SWAT3_ORDER_BANG_CLEAR:      return "BangCCmd";
  case SWAT3_ORDER_GAS_CLEAR:       return "GasCmd";
  case SWAT3_ORDER_BREACH_CLEAR:    return "BreachCmd";
  case SWAT3_ORDER_BREACH_BANG:     return "BreachBangCmd";
  case SWAT3_ORDER_BREACH_GAS:      return "BreachGasCmd";
  case SWAT3_ORDER_COVER_HOLD:      return "CoverCmd";
  case SWAT3_ORDER_RESTRAIN_SECURE: return "RestrainCmd";
  case SWAT3_ORDER_DISABLE:         return "DisableCmd";
  case SWAT3_ORDER_DEPLOY_BANG:     return "DeployBangCmd";
  case SWAT3_ORDER_DEPLOY_GAS:      return "DeployGasCmd";
  case SWAT3_ORDER_DEPLOY_C2:       return "DeployC2Cmd";
  case SWAT3_ORDER_DEPLOY_CHEM:     return "DeployChemCmd";
  case SWAT3_ORDER_DEPLOY_SLUG:     return "DeploySlugCmd";
  default:                          return "NoCmd";
  }
}

uint32_t swat3_hud_menu_row_legacy_action(const struct swat3_hud_menu_row *row)
{
  if (!row) return 0u;
  if (hud_ieq(row->sent_cmd, "Compliance"))
    return SWAT3_ACT_EXT_SHOUT;
  enum swat3_tac_order ord = swat3_hud_sent_cmd_to_order(row->sent_cmd);
  switch (ord) {
  case SWAT3_ORDER_FALL_IN:
    return SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_FALL_IN);
  case SWAT3_ORDER_MOVE_CLEAR:
    return SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_MOVE_CLEAR);
  case SWAT3_ORDER_OPEN_CLEAR:
  case SWAT3_ORDER_GAS_CLEAR:
  case SWAT3_ORDER_BREACH_CLEAR:
  case SWAT3_ORDER_BREACH_GAS:
    return SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_OPEN_CLEAR);
  case SWAT3_ORDER_BANG_CLEAR:
  case SWAT3_ORDER_BREACH_BANG:
    return SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_BANG_CLEAR);
  case SWAT3_ORDER_COVER_HOLD:
    return SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_COVER_HOLD);
  case SWAT3_ORDER_RESTRAIN_SECURE:
    return SWAT3_ACT_EXT_CMD_BIT(SWAT3_CMD_RESTRAIN_SECURE);
  default:
    return 0u;
  }
}

static uint8_t npc_to_menu_target(const struct swat3_npc *n)
{
  if (!n || !n->active) return SWAT3_HUD_TGT_NONE;
  if (n->role == SWAT3_ROLE_OFFICER) return SWAT3_HUD_TGT_OFFICER;
  if (n->role == SWAT3_ROLE_HOSTAGE) return SWAT3_HUD_TGT_HOSTAGE;
  if (n->role == SWAT3_ROLE_CIVILIAN) {
    if (hud_icontains(n->char_id, "child") || hud_icontains(n->name, "child"))
      return SWAT3_HUD_TGT_CHILD;
    return SWAT3_HUD_TGT_CIVILIAN;
  }
  return n->armed ? SWAT3_HUD_TGT_ARMED_SUSPECT : SWAT3_HUD_TGT_UNARMED_SUSPECT;
}

static int actor_has_util_or_fallback(const struct swat3_sim *sim, const struct swat3_kit *kit,
                                      enum swat3_util_id uid)
{
  if (!kit) return 0;
  if (kit->util_counts[uid] > 0) return 1;
  (void)sim;
  return 0;
}

void swat3_hud_menu_build_ctx(const struct swat3_sim *sim,
                              enum swat3_hud_role role,
                              uint16_t menu_id,
                              uint8_t selected_team,
                              int is_multiplayer,
                              struct swat3_hud_menu_ctx *out)
{
  if (!out) return;
  memset(out, 0, sizeof *out);
  out->role = role;
  out->menu_id = menu_id ? menu_id : 1u;
  out->selected_team = selected_team <= 2u ? selected_team : 2u;
  out->is_multiplayer = (uint8_t)(is_multiplayer != 0);
  hud_copy(out->active_order, sizeof out->active_order, "NoCmd");
  if (!sim) return;

  out->roe_mode = (uint8_t)(sim->roe_mode == SWAT3_ROE_DYNAMIC ? SWAT3_ROE_DYNAMIC : SWAT3_ROE_STEALTH);
  struct swat3_vec3 eye = sim->player.pos;
  eye.y += sim->player.crouched ? 38.0f : 60.0f;

  int hit_npc = -1;
  float hit_dist = 0.0f;
  if (swat3_sim_raycast_pose(sim, eye, sim->player.yaw_rad, sim->player.pitch_rad,
                             640.0f, &hit_npc, &hit_dist) == 0 &&
      hit_npc >= 0 && (size_t)hit_npc < sim->nnpcs) {
    out->target_kind = npc_to_menu_target(&sim->npcs[hit_npc]);
  }

  int cell = swat3_sa_cell_at(&sim->sa, sim->player.pos);
  if (cell >= 0 && cell < sim->sa.ncells) {
    const char *cname = sim->sa.cells[cell].name;
    if (hud_icontains(cname, "ext") || hud_icontains(cname, "outside") ||
        hud_icontains(cname, "yard") || hud_icontains(cname, "street") ||
        hud_icontains(cname, "alley") || hud_icontains(cname, "roof") ||
        hud_icontains(cname, "courtyard"))
      out->is_exterior = 1u;
  }

  const float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
  float best_d2 = 240.0f * 240.0f;
  int best_door = -1;
  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *d = &sim->doors[i];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d))
      continue;
    if (fabsf(d->hinge.y - sim->player.pos.y) >= 96.0f)
      continue;
    struct swat3_vec3 mid = swat3_door_midpoint(sim, d);
    float dx = mid.x - sim->player.pos.x;
    float dz = mid.z - sim->player.pos.z;
    float d2 = dx * dx + dz * dz;
    if (d2 > best_d2)
      continue;
    float dist = sqrtf(d2);
    if (dist > 4.0f && (dx * fx + dz * fz) / dist < 0.35f)
      continue;
    best_d2 = d2;
    best_door = (int)i;
  }
  if (best_door >= 0) {
    out->door_nearby = 1u;
    out->door_locked = (uint8_t)(sim->doors[best_door].locked != 0);
  }

  out->has_toolkit = (uint8_t)actor_has_util_or_fallback(sim, &sim->player.kit, SWAT3_UTIL_TOOLKIT);
  out->has_optiwand = (uint8_t)actor_has_util_or_fallback(sim, &sim->player.kit, SWAT3_UTIL_OPTIWAND);
  int oslot = 0;
  for (size_t i = 0; i < sim->nnpcs; i++) {
    const struct swat3_npc *o = &sim->npcs[i];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED)
      continue;
    int eff = swat3_sim_officer_slot_of_npc(sim, i);
    if (eff < 1) eff = oslot + 1;
    oslot++;
    int tidx = (eff == 3 || eff == 4) ? 1 : 0;
    if (out->selected_team == 2u || out->selected_team == (uint8_t)tidx) {
      if (o->kit.util_counts[SWAT3_UTIL_TOOLKIT] > 0) out->has_toolkit = 1u;
      if (o->kit.util_counts[SWAT3_UTIL_OPTIWAND] > 0) out->has_optiwand = 1u;
    }
  }

  if (sim->loaded == 1 && sim->scn.nentities > 0) {
    uint32_t devs[64];
    unsigned ndev = swat3_items_list_toolkit_devices(&sim->scn, devs, 64u);
    for (unsigned k = 0; k < ndev; k++) {
      if ((sim->disarmed_devices & (1ULL << k)) != 0ULL)
        continue;
      const char *orig = swat3_scn_ent_get(&sim->scn.entities[devs[k]], "Origin");
      float ox = 0.0f, oy = 0.0f, oz = 0.0f;
      if (orig && sscanf(orig, "%f %f %f", &ox, &oy, &oz) == 3) {
        float dx = ox - sim->player.pos.x, dz = oz - sim->player.pos.z;
        if (fabsf(oy - sim->player.pos.y) < 96.0f && dx * dx + dz * dz <= 320.0f * 320.0f) {
          out->has_device = 1u;
          break;
        }
      }
    }
  }

  if (out->selected_team <= 1u) {
    out->team_stacked = (uint8_t)(sim->cmd_state.team_order[out->selected_team] == SWAT3_ORDER_STACK ||
                                  (sim->cmd_state.team_flags[out->selected_team] & 1u) != 0u);
  } else {
    out->team_stacked = (uint8_t)(sim->cmd_state.elem_order == SWAT3_ORDER_STACK ||
                                  (sim->cmd_state.team_flags[0] & 1u) != 0u ||
                                  (sim->cmd_state.team_flags[1] & 1u) != 0u);
  }

  if (role == SWAT3_HUD_ROLE_OFFICER || role == SWAT3_HUD_ROLE_DM_OFFICER) {
    if (sim->player.kit.optiwand_active) {
      hud_copy(out->active_order, sizeof out->active_order, "OptiWand");
    } else if (sim->cmd_state.ai_lead_order > SWAT3_ORDER_NONE &&
               sim->cmd_state.ai_lead_order < SWAT3_ORDER_COUNT) {
      hud_copy(out->active_order, sizeof out->active_order,
               swat3_tac_order_to_officer_cur_cmd((enum swat3_tac_order)sim->cmd_state.ai_lead_order));
    } else {
      hud_copy(out->active_order, sizeof out->active_order, "NoCmd");
    }
  }
}

static int lead_menu_row_allowed(const struct swat3_hud_menu_ctx *ctx,
                                 const struct swat3_hud_menu_row *row,
                                 int *out_bonus)
{
  *out_bonus = 0;
  if (ctx->menu_id != 2u) {
    if (hud_ieq(row->cur_cmd, "OptiWand") && ctx->menu_id == 1u && !ctx->has_optiwand)
      return 0;
    if (hud_ieq(row->sent_cmd, "Disable") && ctx->has_device)
      *out_bonus = 8;
    return 1;
  }
  if (hud_ieq(row->cur_cmd, "PickLock")) {
    if (!ctx->door_nearby || !ctx->door_locked || !ctx->has_toolkit) return 0;
    *out_bonus = 12;
  } else if (hud_ieq(row->cur_cmd, "Mirror")) {
    if (!ctx->door_nearby || !ctx->team_stacked || !ctx->has_optiwand) return 0;
    *out_bonus = 8;
  } else if (hud_ieq(row->cur_cmd, "TryDoor")) {
    if (!ctx->door_nearby || !ctx->team_stacked) return 0;
    *out_bonus = 6;
  } else if (hud_ieq(row->cur_cmd, "Stack")) {
    if (!ctx->door_nearby) return 0;
    *out_bonus = 4;
  } else if (hud_ieq(row->cur_cmd, "StackClear")) {
    if (!ctx->door_nearby) return 0;
    *out_bonus = 6;
  } else if (hud_ieq(row->cur_cmd, "BreachBang") || hud_ieq(row->cur_cmd, "BreachClear")) {
    if (!ctx->door_nearby) return 0;
    *out_bonus = 6;
  } else if (hud_ieq(row->cur_cmd, "BangClear") || hud_ieq(row->cur_cmd, "Clear")) {
    *out_bonus = 2;
  } else if (hud_ieq(row->sent_cmd, "Disable") && ctx->has_device) {
    *out_bonus = 8;
  }
  return 1;
}

size_t swat3_hud_menu_resolve(const struct swat3_hud_role_table *rt,
                              const struct swat3_hud_menu_ctx *ctx,
                              const struct swat3_hud_menu_row *out_slots[9])
{
  if (out_slots) {
    for (int i = 0; i < 9; i++)
      out_slots[i] = NULL;
  }
  if (!rt || !ctx || !out_slots)
    return 0u;

  const uint8_t mode_bit = (ctx->roe_mode == SWAT3_ROE_DYNAMIC) ? 2u : 1u;
  const uint8_t loc_bit = ctx->is_exterior ? 2u : 1u;
  const int is_sub = (ctx->role == SWAT3_HUD_ROLE_OFFICER ||
                      ctx->role == SWAT3_HUD_ROLE_DM_OFFICER);
  const int is_lead = (ctx->role == SWAT3_HUD_ROLE_OFFICER_LEAD ||
                       ctx->role == SWAT3_HUD_ROLE_DM_LEAD);
  const char *sub_order = ctx->active_order[0] ? ctx->active_order : "NoCmd";

  int best_score[9];
  for (int i = 0; i < 9; i++)
    best_score[i] = -1;

  for (size_t i = 0; i < rt->nmenu; i++) {
    const struct swat3_hud_menu_row *mr = &rt->menu[i];
    if (mr->menu_id != ctx->menu_id || mr->button < 1u || mr->button > 9u)
      continue;
    if (mr->has_mpo && mr->mpo != 0u && !ctx->is_multiplayer)
      continue;
    if (hud_ieq(mr->cur_cmd, "Invalid"))
      continue;
    if ((mr->mode_mask & mode_bit) == 0u)
      continue;
    if ((mr->location & loc_bit) == 0u)
      continue;
    if (mr->target != 0u && mr->target != ctx->target_kind)
      continue;

    int bonus = 0;
    if (is_sub) {
      if (hud_ends_with_ci(mr->cur_cmd, "Cmd") ||
          hud_ieq(mr->cur_cmd, "NoCmd") ||
          hud_ieq(mr->cur_cmd, "OptiWand") ||
          hud_ieq(mr->cur_cmd, "Secured")) {
        if (!hud_ieq(mr->cur_cmd, sub_order))
          continue;
        bonus += 10;
      }
    } else if (is_lead) {
      if (!lead_menu_row_allowed(ctx, mr, &bonus))
        continue;
    }

    int score = bonus;
    if (mr->target != 0u)
      score += 32;
    if (mr->mode_mask == mode_bit)
      score += 16;
    if (mr->location == loc_bit)
      score += 8;

    size_t idx = (size_t)(mr->button - 1u);
    if (score > best_score[idx]) {
      best_score[idx] = score;
      out_slots[idx] = mr;
    }
  }

  size_t count = 0u;
  for (int i = 0; i < 9; i++) {
    if (out_slots[i] != NULL)
      count++;
  }
  return count;
}

int swat3_hud_menu_format_cue(const struct swat3_hud_menu_row *row,
                              uint8_t selected_team,
                              uint8_t roe_mode,
                              char *out_cue,
                              size_t cap)
{
  if (!out_cue || cap == 0u) return 0;
  out_cue[0] = '\0';
  if (!row || !row->noun[0] || !row->verb[0] ||
      hud_ieq(row->noun, "None") || hud_ieq(row->verb, "None"))
    return 0;

  const char *noun = row->noun;
  if (hud_ieq(noun, "Default") || hud_ieq(noun, "Defauit")) {
    noun = (selected_team == 0u) ? "RED_TEAM"
         : (selected_team == 1u) ? "BLUE_TEAM" : "ELEMENT";
  }

  const char *ccase = (row->cue_case[0] && !hud_ieq(row->cue_case, "None"))
                    ? row->cue_case : "ALL";
  if (hud_ieq(ccase, "Mode"))
    ccase = (roe_mode == SWAT3_ROE_DYNAMIC) ? "DYNAMIC" : "STEALTH";

  snprintf(out_cue, cap, "@DLG:%s:%s:%s", noun, row->verb, ccase);
  for (size_t i = 5u; out_cue[i]; i++) {
    if (out_cue[i] >= 'a' && out_cue[i] <= 'z')
      out_cue[i] = (char)(out_cue[i] - ('a' - 'A'));
  }
  return 1;
}
