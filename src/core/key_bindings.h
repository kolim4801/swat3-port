/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_KEY_BINDINGS_H
#define SWAT3_KEY_BINDINGS_H

/* Stable INI identifiers and keyboard defaults. Consumers that only need
 * the identifiers can expand the table without including SDL. */
#define SWAT3_KEY_BINDINGS(X) \
  X(MOVE_FORWARD, move_forward, "Move forward", W) \
  X(MOVE_BACK, move_back, "Move backward", S) \
  X(MOVE_LEFT, move_left, "Move left", A) \
  X(MOVE_RIGHT, move_right, "Move right", D) \
  X(RUN, run, "Run", LSHIFT) \
  X(CROUCH, crouch, "Crouch", C) \
  X(LEAN_LEFT, lean_left, "Lean left", Q) \
  X(LEAN_RIGHT, lean_right, "Lean right", E) \
  X(USE, use, "Interact", F) \
  X(FLASHLIGHT, flashlight, "Flashlight", L) \
  X(FIRE, fire, "Fire", UNKNOWN) \
  X(AIM_STEP, aim_step, "Precise aim", UNKNOWN) \
  X(ZOOM, zoom, "Zoom", N) \
  X(RELOAD, reload, "Reload", R) \
  X(SWAP_WEAPON, swap_weapon, "Swap weapon", TAB) \
  X(AMMO1, ammo1, "Primary ammo type", F11) \
  X(AMMO2, ammo2, "Alternate ammo type", F12) \
  X(SHOUT, shout, "Call for compliance", SPACE) \
  X(COMMANDS, commands, "Open commands", TAB) \
  X(ORDER_WHEEL, order_wheel, "Compliance shortcut", SPACE) \
  X(CMD_UP, cmd_up, "Open and clear shortcut", UP) \
  X(CMD_DOWN, cmd_down, "Fall in shortcut", DOWN) \
  X(CMD_LEFT, cmd_left, "Restrain shortcut", LEFT) \
  X(CMD_RIGHT, cmd_right, "Bang and clear shortcut", RIGHT) \
  X(FALL_IN, fall_in, "Fall in", 1) \
  X(MOVE_CLEAR, move_clear, "Move and clear", 2) \
  X(OPEN_CLEAR, open_clear, "Open and clear", 3) \
  X(BANG_CLEAR, bang_clear, "Bang and clear", 4) \
  X(COVER_HOLD, cover_hold, "Cover and hold", 5) \
  X(RESTRAIN_SECURE, restrain_secure, "Restrain and secure", 6) \
  X(ROE, roe, "Toggle rules of engagement", 7) \
  X(FLASHBANG, flashbang, "Flashbang shortcut", G) \
  X(UTIL_FLASHBANG, util_flashbang, "Select flashbang", F3) \
  X(UTIL_GAS, util_gas, "Select gas", F4) \
  X(UTIL_LIGHT, util_light, "Select chem light", F5) \
  X(UTIL_CHARGE, util_charge, "Select charge", F6) \
  X(UTIL_TOOLKIT, util_toolkit, "Select toolkit", F7) \
  X(UTIL_HANDCUFFS, util_handcuffs, "Select handcuffs", F8) \
  X(UTIL_OPTIWAND, util_optiwand, "Select camera wand", F9) \
  X(UTIL_NEXT, util_next, "Next utility", RIGHTBRACKET) \
  X(UTIL_USE, util_use, "Use utility", V) \
  X(GUN1, gun1, "Primary weapon", F1) \
  X(GUN2, gun2, "Secondary weapon", F2) \
  X(WEAPON_TRAY, weapon_tray, "Weapon and item tray", B)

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
