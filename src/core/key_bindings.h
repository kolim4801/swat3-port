/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_KEY_BINDINGS_H
#define SWAT3_KEY_BINDINGS_H

/* Stable INI identifiers and keyboard defaults. Consumers that only need
 * the identifiers can expand the table without including SDL. */
#define SWAT3_KEY_BINDINGS(ROW) \
  ROW(MOVE_FORWARD, move_forward, "Move forward", W) \
  ROW(MOVE_BACK, move_back, "Move backward", S) \
  ROW(MOVE_LEFT, move_left, "Move left", A) \
  ROW(MOVE_RIGHT, move_right, "Move right", D) \
  ROW(RUN, run, "Run", LSHIFT) \
  ROW(CROUCH, crouch, "Crouch", C) \
  ROW(LEAN_LEFT, lean_left, "Lean left", Q) \
  ROW(LEAN_RIGHT, lean_right, "Lean right", E) \
  ROW(USE, use, "Interact", F) \
  ROW(FLASHLIGHT, flashlight, "Flashlight", L) \
  ROW(FIRE, fire, "Fire", UNKNOWN) \
  ROW(AIM_STEP, aim_step, "Precise aim", UNKNOWN) \
  ROW(ZOOM, zoom, "Zoom", N) \
  ROW(RELOAD, reload, "Reload", R) \
  ROW(SWAP_WEAPON, swap_weapon, "Swap weapon", TAB) \
  ROW(AMMO1, ammo1, "Primary ammo type", F11) \
  ROW(AMMO2, ammo2, "Alternate ammo type", F12) \
  ROW(SHOUT, shout, "Call for compliance", SPACE) \
  ROW(COMMANDS, commands, "Open commands", TAB) \
  ROW(ORDER_WHEEL, order_wheel, "Compliance shortcut", SPACE) \
  ROW(CMD_UP, cmd_up, "Open and clear shortcut", UP) \
  ROW(CMD_DOWN, cmd_down, "Fall in shortcut", DOWN) \
  ROW(CMD_LEFT, cmd_left, "Restrain shortcut", LEFT) \
  ROW(CMD_RIGHT, cmd_right, "Bang and clear shortcut", RIGHT) \
  ROW(FALL_IN, fall_in, "Fall in", 1) \
  ROW(MOVE_CLEAR, move_clear, "Move and clear", 2) \
  ROW(OPEN_CLEAR, open_clear, "Open and clear", 3) \
  ROW(BANG_CLEAR, bang_clear, "Bang and clear", 4) \
  ROW(COVER_HOLD, cover_hold, "Cover and hold", 5) \
  ROW(RESTRAIN_SECURE, restrain_secure, "Restrain and secure", 6) \
  ROW(ROE, roe, "Toggle rules of engagement", 7) \
  ROW(FLASHBANG, flashbang, "Flashbang shortcut", G) \
  ROW(UTIL_FLASHBANG, util_flashbang, "Select flashbang", F3) \
  ROW(UTIL_GAS, util_gas, "Select gas", F4) \
  ROW(UTIL_LIGHT, util_light, "Select chem light", F5) \
  ROW(UTIL_CHARGE, util_charge, "Select charge", F6) \
  ROW(UTIL_TOOLKIT, util_toolkit, "Select toolkit", F7) \
  ROW(UTIL_HANDCUFFS, util_handcuffs, "Select handcuffs", F8) \
  ROW(UTIL_OPTIWAND, util_optiwand, "Select camera wand", F9) \
  ROW(UTIL_NEXT, util_next, "Next utility", RIGHTBRACKET) \
  ROW(UTIL_USE, util_use, "Use utility", V) \
  ROW(GUN1, gun1, "Primary weapon", F1) \
  ROW(GUN2, gun2, "Secondary weapon", F2) \
  ROW(WEAPON_TRAY, weapon_tray, "Weapon and item tray", B) \
  ROW(MELEE, melee, "Melee compliance shove", X)

enum swat3_key_binding {
#define SWAT3_KEY_ENUM(id, ini, label, default_key) SWAT3_KEY_##id,
  SWAT3_KEY_BINDINGS(SWAT3_KEY_ENUM)
#undef SWAT3_KEY_ENUM
  SWAT3_KEY_COUNT
};

enum {
  SWAT3_KEY_DEFAULT = 0,
  SWAT3_KEY_UNBOUND = -1,
  SWAT3_KEY_SCANCODE_LIMIT = 512
};

/* Gameplay buttons. Menu navigation and the trigger/stick axes are fixed. */
#define SWAT3_PAD_BINDINGS(ROW) \
  ROW(USE, use, A) \
  ROW(ORDER_WHEEL, order_wheel, B) \
  ROW(RELOAD, reload, X) \
  ROW(SWAP_WEAPON, swap_weapon, Y) \
  ROW(LEAN_LEFT, lean_left, LEFTSHOULDER) \
  ROW(LEAN_RIGHT, lean_right, RIGHTSHOULDER) \
  ROW(RUN, run, LEFTSTICK) \
  ROW(FLASHLIGHT, flashlight, RIGHTSTICK) \
  ROW(COMMANDS, commands, BACK) \
  ROW(CMD_UP, cmd_up, DPAD_UP) \
  ROW(CMD_DOWN, cmd_down, DPAD_DOWN) \
  ROW(CMD_LEFT, cmd_left, DPAD_LEFT) \
  ROW(CMD_RIGHT, cmd_right, DPAD_RIGHT) \
  ROW(CROUCH, crouch, INVALID) \
  ROW(ZOOM, zoom, INVALID) \
  ROW(AMMO1, ammo1, INVALID) \
  ROW(AMMO2, ammo2, INVALID)

enum swat3_pad_binding {
#define SWAT3_PAD_ENUM(id, ini, button) SWAT3_PAD_##id,
  SWAT3_PAD_BINDINGS(SWAT3_PAD_ENUM)
#undef SWAT3_PAD_ENUM
  SWAT3_PAD_COUNT,
  SWAT3_PAD_NONE = -1
};

enum {
  SWAT3_PAD_DEFAULT = 0,
  SWAT3_PAD_UNBOUND = -1,
  SWAT3_PAD_BUTTON_COUNT = 15
};

#endif
