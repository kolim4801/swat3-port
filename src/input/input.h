/* SPDX-License-Identifier: GPL-3.0-or-later */
/* input: mouse+keyboard path, data-driven SDL GameController mapping table,
 * aim assist strictly in the mapping layer (MASTER-PLAN §4.1, R-2/D-003/
 * D-004). The layer's ONLY outputs are per-tick action states and view
 * deltas: assist converts stick motion into view deltas and there is
 * deliberately no path from here into sim/ballistics — bullet origin,
 * spread, recoil and hit tests never see the assist stage. */
#ifndef SWAT3_INPUT_H
#define SWAT3_INPUT_H

#include <stddef.h>
#include <stdint.h>

#include "core/settings.h"

/* Component id as listed in ARCHITECTURE.md / swat3_components(). */
const char *swat3_input_component(void);

/* ---- Gameplay actions (MASTER-PLAN §4.1) --------------------------------
 * Provisional L0 set covering the §4.1 controller layout (dual-stick move/
 * aim, triggers fire/aim-step, face reload/swap/order-wheel, d-pad element
 * commands, bumpers lean). The exact original action/bind inventory is RE'd
 * from the owner's copy in L1 (OPEN-011) — the table below is data, so the
 * L1 findings extend it without touching code paths. */
/* The upper 16 bits belong to simulation commands and equipment. */
#define SWAT3_DIRECT_ACTION_BITS 16

enum swat3_action {
  SWAT3_ACTION_NONE = 0,
  /* digital (bitmask in swat3_input_state.actions) */
  SWAT3_ACTION_FIRE,
  SWAT3_ACTION_AIM_STEP,     /* raised-weapon precise aim */
  SWAT3_ACTION_RELOAD,
  SWAT3_ACTION_SWAP_WEAPON,
  SWAT3_ACTION_ORDER_WHEEL,
  SWAT3_ACTION_CMD_UP,       /* d-pad element commands */
  SWAT3_ACTION_CMD_DOWN,
  SWAT3_ACTION_CMD_LEFT,
  SWAT3_ACTION_CMD_RIGHT,
  SWAT3_ACTION_LEAN_LEFT,    /* bumpers */
  SWAT3_ACTION_LEAN_RIGHT,
  SWAT3_ACTION_USE,          /* doors / interact */
  SWAT3_ACTION_RUN,          /* walk/run modifier */
  SWAT3_ACTION_AMMO1,
  SWAT3_ACTION_AMMO2,
  SWAT3_ACTION_ZOOM = SWAT3_DIRECT_ACTION_BITS, /* encoded in bit 0 */
  /* Analog actions use the move/look fields. */
  SWAT3_ACTION_MOVE,         /* left stick / WASD vector */
  SWAT3_ACTION_LOOK,         /* right stick / mouse deltas */
  SWAT3_ACTION_COUNT
};

#define SWAT3_ACTION_BIT(a) \
  ((a) == SWAT3_ACTION_ZOOM ? UINT32_C(1) : \
   ((a) > SWAT3_ACTION_NONE && (a) < SWAT3_ACTION_ZOOM ? UINT32_C(1) << (a) : UINT32_C(0)))

/* Stable string id per action ("fire", "move", ...). */
const char *swat3_action_name(enum swat3_action a);
int swat3_input_key(const struct swat3_settings *settings, enum swat3_key_binding binding);
const char *swat3_input_key_name(int scancode);
const char *swat3_input_key_label(enum swat3_key_binding binding);
int swat3_input_pad_button(const struct swat3_settings *settings, enum swat3_pad_binding binding);
int swat3_input_pad_button_allowed(int button);
const char *swat3_input_pad_name(int button);
const char *swat3_input_pad_label(enum swat3_pad_binding binding);

/* ---- Data-driven mapping tables ------------------------------------------
 * One row per digital action: which physical control fires it on each
 * device. Values are SDL constants as plain ints so this header stays
 * SDL-free: key = SDL_Scancode (0 unbound), mouse_button = SDL_BUTTON_x
 * (0 unbound), pad_button = SDL_GameControllerButton (-1 unbound; triggers
 * bind via the axis table below). Code never branches on hardware — it
 * scans the table. Saved preferences override the keyboard column. */
struct swat3_action_bind {
  enum swat3_action action;
  int key;
  int mouse_button;
  int pad_button;
};

enum swat3_axis_use {
  SWAT3_AXIS_MOVE_X,         /* left stick */
  SWAT3_AXIS_MOVE_Y,
  SWAT3_AXIS_LOOK_X,         /* right stick */
  SWAT3_AXIS_LOOK_Y,
  SWAT3_AXIS_FIRE,           /* right trigger, analog with threshold */
  SWAT3_AXIS_AIM_STEP        /* left trigger */
};

struct swat3_axis_bind {
  int axis;                  /* SDL_GameControllerAxis */
  enum swat3_axis_use use;
};

/* Current mapping tables (mutable shadow — rebind edits it, init resets). */
const struct swat3_action_bind *swat3_input_binds(size_t *n);
const struct swat3_axis_bind *swat3_input_axis_binds(size_t *n);

/* Rebind one action (0 = unbind a column's device). 0 on success, -1 on an
 * unknown action. Analog MOVE/LOOK cannot be rebound here — their sources
 * are the fixed §4.1 stick/mouse roles. */
int swat3_input_rebind(enum swat3_action a, int key, int mouse_button,
                       int pad_button);

/* ---- Paths & lifecycle --------------------------------------------------- */

enum swat3_input_device {
  SWAT3_DEVICE_MOUSE_KB = 0,
  SWAT3_DEVICE_CONTROLLER = 1
};

/* Stick position is a rate: full deflection = this many view counts per
 * tick. Provisional tuning constant — final feel is derived against the
 * original mouse path during RE (OPEN-011). The §4.1 parity test shares it
 * (same constant, same op order ⇒ bit-identical products). */
#define SWAT3_STICK_RATE 8.0f

/* Trigger fires the bound action at/above this raw SDL axis value. */
#define SWAT3_TRIGGER_ON 16384

/* Per-tick output — the ONLY thing the sim consumes from this layer.
 * look_dx/dy are view deltas AFTER mapping (sensitivity, and for controller
 * input the assist stage); with assist OFF they are bit-identical to the
 * raw mouse path for equivalent deltas (§4.1 acceptance, tests/test_input.c). */
struct swat3_input_state {
  uint32_t actions;          /* SWAT3_ACTION_BIT mask, digital actions */
  float move_x, move_y;      /* deadzone-applied move vector, y = forward */
  float look_dx, look_dy;    /* view delta this tick (see above) */
};

/* Init from settings (NULL = built-in defaults). Opens the SDL game
 * controller subsystem; controller hot-plug handled via events. */
void swat3_input_init(const struct swat3_settings *settings);
void swat3_input_shutdown(void);
/* Menu/game transitions: discard held controls and taps, retain device/binds. */
void swat3_input_clear(void);
/* Apply menu settings without reopening the pad or losing bindings. */
void swat3_input_set_settings(const struct swat3_settings *settings);

/* Platform event sink: call for every polled SDL event (opaque SDL_Event*).
 * Signature matches swat3_platform_set_event_sink. Accumulates into the
 * pending tick state — deterministic: same event sequence, same ticks. */
void swat3_input_sdl_event(void *ctx, const void *sdl_event);
/* Replays feed controller events without an attached SDL device. */
enum { SWAT3_INPUT_SYNTHETIC_CONTROLLER = -1 };
int swat3_input_accepts_controller(int32_t instance);

/* Window focus gates gameplay and menu input. Hot-plug events still run. */
int swat3_input_has_focus(void);

/* Consume pending events into the tick's input state (call once per tick,
 * from the tick callback). Returns 0, or -1 when not initialized. */
int swat3_input_tick(struct swat3_input_state *out);

/* Last device that produced input (drives aim_assist=auto). */
enum swat3_input_device swat3_input_active_device(void);

/* Resolved assist state: off/on as configured, auto = controller active. */
int swat3_input_assist_enabled(void);

/* Screen-space offset of the best target from the crosshair (2 floats),
 * provided by the sim/render layer each tick; NULL = no target. Read-only
 * input to the assist stage — it only shapes view deltas. */
void swat3_input_set_assist_target(const float *offset_xy);

/* ---- Pure mapping-layer stages (assist.c, no SDL) ------------------------
 * Exposed for the §4.1 acceptance tests and later tuning. Pure float math,
 * no RNG, no wall clock: same inputs ⇒ bit-identical outputs (D-009). */

/* Radial stick deadzone with rescale: inside dz -> 0, else magnitude
 * remapped dz..1 -> 0..1, direction preserved. */
void swat3_input_deadzone(float x, float y, float dz, float *ox, float *oy);

/* The ONE shared look scale: mouse counts and stick-rate counts multiply
 * the same per-axis sensitivity. Parity anchor of the §4.1 acceptance
 * test — do not add path-specific factors here. */
void swat3_input_map_look(float raw_dx, float raw_dy, float sens_x,
                          float sens_y, float *ox, float *oy);
void swat3_input_peek_look(float *out_dx, float *out_dy);
void swat3_input_poll_stick_look(float dt_sec, float *out_dx, float *out_dy);

/* §4.1 assist forms, applied to view deltas ONLY (never bullet origin,
 * spread, recoil, hit tests): (1) per-axis sensitivity = swat3_input_map_
 * look above, (2) target slow-down within a small radius, (3) soft
 * magnetism (fractional pull towards the target, only while the player
 * already aims — assist shapes motion, it never creates motion). With
 * enabled == 0 or no target the inputs pass through bit-identically. */
struct swat3_assist_params {
  float slowdown_radius;     /* fraction of half viewport around crosshair */
  float slowdown_factor;     /* delta scale near the target (1 = none) */
  float magnetism;           /* fractional pull per tick (0..1) */
};

const struct swat3_assist_params *swat3_input_assist_params(void);
void swat3_input_assist_apply(int enabled, const float *target_xy,
                              float in_dx, float in_dy,
                              float *out_dx, float *out_dy);

/* ---- Retail CON keymaps: Console.con -> Pcontrol.con & Keymap_*.con ------- */

#define SWAT3_PCONTROL_MAX 96
#define SWAT3_KEYMAP_MAX_ROWS 32

struct swat3_pcontrol_entry {
  char key_spec[16];    /* signed token, e.g. "+UP", "-PRTSCN", "+LMOUSE" */
  uint8_t is_release;   /* '-' prefix = 1, '+' prefix = 0 */
  uint8_t modifiable;   /* 0 for fixed header group, 1 for player group */
  int sdl_scancode;     /* SDL_Scancode or 0 when mouse-only/unknown */
  int sdl_mouse_btn;    /* SDL_BUTTON_LEFT/RIGHT/MIDDLE or 0 */
  char command[48];     /* unquoted action string, e.g. "btn +up" */
};

struct swat3_pcontrol_table {
  struct swat3_pcontrol_entry entries[SWAT3_PCONTROL_MAX];
  size_t count;
};

enum swat3_keymap_cat_id {
  SWAT3_KMCAT_MOVE = 0,
  SWAT3_KMCAT_WEAPONS = 1,
  SWAT3_KMCAT_MISC = 2,
  SWAT3_KMCAT_COUNT = 3
};

struct swat3_keymap_row {
  char action_token[32]; /* suffix after keymap_btn_key_, e.g. "movefast" */
  char label_key[48];    /* e.g. "#keymap_btn_name_movefast" */
  int cmd_id;            /* numeric CON button ID (21005..21056) */
  int port_binding;      /* enum swat3_key_binding or -1 if unmapped */
};

struct swat3_keymap_prompt {
  char prompt_id[32];
  size_t total_controls; /* total promptctrl directives in the .con file */
  struct swat3_keymap_row rows[SWAT3_KEYMAP_MAX_ROWS];
  size_t nrows;
};

int swat3_input_scancode_from_con_key(const char *token, int *out_mouse_btn);
int swat3_input_parse_console_con(const char *text, size_t len, char run_out[64]);
int swat3_input_parse_pcontrol_con(const char *text, size_t len,
                                   struct swat3_pcontrol_table *out);
void swat3_input_apply_pcontrol_defaults(struct swat3_settings *s,
                                         const struct swat3_pcontrol_table *pc);
int swat3_input_parse_keymap_con(const char *text, size_t len,
                                 struct swat3_keymap_prompt *out);
size_t swat3_input_count_con_controls(const char *text, size_t len);
size_t swat3_input_key_cat_bindings(enum swat3_keymap_cat_id cat,
                                    enum swat3_key_binding *out, size_t cap);

#endif
