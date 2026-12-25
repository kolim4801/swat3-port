/* SPDX-License-Identifier: GPL-3.0-or-later */
/* input (L0-4): mouse+keyboard and SDL GameController paths over the
 * data-driven mapping tables, producing one swat3_input_state per tick.
 * Events accumulate between ticks and are consumed at the tick boundary —
 * no wall clock, no RNG: the same event sequence yields the same tick
 * states (D-009; L0-5 replay hashes build on this). The aim assist stage
 * (assist.c) is applied to controller look deltas only; the mouse path is
 * original-faithful and never assisted (MASTER-PLAN §4.1). */
#include "input/input.h"

#include <SDL2/SDL.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"
#include "core/loop.h"

_Static_assert(SWAT3_ACTION_AMMO2 == SWAT3_DIRECT_ACTION_BITS - 1,
               "direct actions must occupy only the low 16 bits");

static const char *const g_action_names[SWAT3_ACTION_COUNT] = {
  "none",
  "fire", "aim_step", "reload", "swap_weapon", "order_wheel",
  "cmd_up", "cmd_down", "cmd_left", "cmd_right",
  "lean_left", "lean_right", "use", "run",
  [SWAT3_ACTION_AMMO1] = "ammo1",
  [SWAT3_ACTION_AMMO2] = "ammo2",
  [SWAT3_ACTION_ZOOM] = "zoom",
  [SWAT3_ACTION_MOVE] = "move",
  [SWAT3_ACTION_LOOK] = "look"
};

/* Data-driven default mapping (MASTER-PLAN §4.1 controller layout; the
 * keyboard/mouse set is provisional until the original bindings are RE'd
 * from the owner's copy — OPEN-011, L1). Table data, not code branches:
 * remapping swaps rows via swat3_input_rebind. */
static const struct {
  enum swat3_action action;
  enum swat3_key_binding binding;
  int mouse_button;
  enum swat3_pad_binding pad;
} g_binds_default[] = {
  { SWAT3_ACTION_FIRE,       SWAT3_KEY_FIRE,         SDL_BUTTON_LEFT,   SWAT3_PAD_NONE },
  { SWAT3_ACTION_AIM_STEP,   SWAT3_KEY_AIM_STEP,     SDL_BUTTON_RIGHT,  SWAT3_PAD_NONE },
  { SWAT3_ACTION_RELOAD,     SWAT3_KEY_RELOAD,       0,                 SWAT3_PAD_RELOAD },
  { SWAT3_ACTION_SWAP_WEAPON, SWAT3_KEY_SWAP_WEAPON,  0,                 SWAT3_PAD_SWAP_WEAPON },
  { SWAT3_ACTION_ORDER_WHEEL, SWAT3_KEY_ORDER_WHEEL,  0,                 SWAT3_PAD_ORDER_WHEEL },
  { SWAT3_ACTION_CMD_UP,     SWAT3_KEY_CMD_UP,       0,                 SWAT3_PAD_CMD_UP },
  { SWAT3_ACTION_CMD_DOWN,   SWAT3_KEY_CMD_DOWN,     0,                 SWAT3_PAD_CMD_DOWN },
  { SWAT3_ACTION_CMD_LEFT,   SWAT3_KEY_CMD_LEFT,     0,                 SWAT3_PAD_CMD_LEFT },
  { SWAT3_ACTION_CMD_RIGHT,  SWAT3_KEY_CMD_RIGHT,    0,                 SWAT3_PAD_CMD_RIGHT },
  { SWAT3_ACTION_LEAN_LEFT,  SWAT3_KEY_LEAN_LEFT,    0,                 SWAT3_PAD_LEAN_LEFT },
  { SWAT3_ACTION_LEAN_RIGHT, SWAT3_KEY_LEAN_RIGHT,   0,                 SWAT3_PAD_LEAN_RIGHT },
  { SWAT3_ACTION_USE,        SWAT3_KEY_USE,          0,                 SWAT3_PAD_USE },
  { SWAT3_ACTION_RUN,        SWAT3_KEY_RUN,          0,                 SWAT3_PAD_RUN },
  { SWAT3_ACTION_ZOOM,       SWAT3_KEY_ZOOM,         0,                 SWAT3_PAD_ZOOM },
  { SWAT3_ACTION_AMMO1,      SWAT3_KEY_AMMO1,        0,                 SWAT3_PAD_AMMO1 },
  { SWAT3_ACTION_AMMO2,      SWAT3_KEY_AMMO2,        0,                 SWAT3_PAD_AMMO2 }
};

/* Analog roles (fixed per §4.1): sticks and triggers; keyboard move axes
 * follow in g_key_axes. Mouse look/move need no table — they are the
 * native mouse path. */
static const struct swat3_axis_bind g_axis_binds[] = {
  { SDL_CONTROLLER_AXIS_LEFTX,        SWAT3_AXIS_MOVE_X },
  { SDL_CONTROLLER_AXIS_LEFTY,        SWAT3_AXIS_MOVE_Y },
  { SDL_CONTROLLER_AXIS_RIGHTX,       SWAT3_AXIS_LOOK_X },
  { SDL_CONTROLLER_AXIS_RIGHTY,       SWAT3_AXIS_LOOK_Y },
  { SDL_CONTROLLER_AXIS_TRIGGERRIGHT, SWAT3_AXIS_FIRE },
  { SDL_CONTROLLER_AXIS_TRIGGERLEFT,  SWAT3_AXIS_AIM_STEP }
};

/* Keyboard movement axes (axis 0 = x, 1 = y; +y = forward). */
static const struct { enum swat3_key_binding binding; int axis, sign; } g_key_axes[] = {
  { SWAT3_KEY_MOVE_FORWARD, 1, +1 },
  { SWAT3_KEY_MOVE_BACK,    1, -1 },
  { SWAT3_KEY_MOVE_LEFT,    0, -1 },
  { SWAT3_KEY_MOVE_RIGHT,   0, +1 }
};

/* Mutable shadow of g_binds_default (rebind edits it, init resets it). */
static struct swat3_action_bind g_binds[sizeof g_binds_default / sizeof g_binds_default[0]];

static struct {
  int inited, window_unfocused;
  struct swat3_settings cfg;
  float mouse_dx, mouse_dy;      /* pending motion counts since last tick */
  uint32_t key_bits;             /* held digital actions via keys */
  uint32_t mouse_bits;           /* held digital actions via mouse buttons */
  uint32_t pad_btn_bits;         /* held via controller buttons */
  uint32_t pad_trig_bits;        /* held via trigger axes — separate from
                                    buttons: one action may be bound to both
                                    at once and the sources must not clear
                                    each other's holds */
  /* Keep taps until the next tick, even if both edges arrive first.
   * Each source can be released independently on rebind or unplug. */
  uint32_t key_presses, mouse_presses, pad_button_presses, pad_trigger_presses;
  float key_move[2];             /* accumulated keyboard vector per axis */
  uint8_t key_down[SDL_NUM_SCANCODES];
  float stick[4];                /* lx, ly, rx, ry, normalized -1..1 */
  enum swat3_input_device active;
  float target[2];
  int has_target;
  SDL_GameController *pad;
  SDL_JoystickID pad_instance;   /* of g.pad, matched on removal */
} g;

const char *swat3_input_component(void)
{
  return "input";
}

const char *swat3_action_name(enum swat3_action a)
{
  if ((unsigned)a >= (unsigned)SWAT3_ACTION_COUNT || !g_action_names[a])
    return "??";
  return g_action_names[a];
}

static const struct {
  int fallback;
  const char *label;
} key_defaults[SWAT3_KEY_COUNT] = {
#define SWAT3_KEY_ROW(id, ini, label, default_key) \
  [SWAT3_KEY_##id] = {SDL_SCANCODE_##default_key, label},
  SWAT3_KEY_BINDINGS(SWAT3_KEY_ROW)
#undef SWAT3_KEY_ROW
};

_Static_assert((int)SDL_NUM_SCANCODES == SWAT3_KEY_SCANCODE_LIMIT, "unexpected SDL scancode limit");

int swat3_input_key(const struct swat3_settings *settings, enum swat3_key_binding binding)
{
  if ((unsigned)binding >= SWAT3_KEY_COUNT)
    return SDL_SCANCODE_UNKNOWN;
  const int custom = settings ? settings->key_override[binding] : SWAT3_KEY_DEFAULT;
  if (custom == SWAT3_KEY_UNBOUND)
    return SDL_SCANCODE_UNKNOWN;
  if (custom > SWAT3_KEY_DEFAULT && custom < SDL_NUM_SCANCODES && custom != SDL_SCANCODE_ESCAPE)
    return custom;
  return key_defaults[binding].fallback;
}

const char *swat3_input_key_name(int scancode)
{
  if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_NUM_SCANCODES)
    return "?";
  const char *name = SDL_GetScancodeName((SDL_Scancode)scancode);
  return (name && *name) ? name : "?";
}

const char *swat3_input_key_label(enum swat3_key_binding binding)
{
  return (unsigned)binding < SWAT3_KEY_COUNT ? key_defaults[binding].label : "";
}

static const struct {
  int button;
  enum swat3_key_binding key;
} pad_defaults[SWAT3_PAD_COUNT] = {
#define SWAT3_PAD_ROW(id, ini, button) [SWAT3_PAD_##id] = {SDL_CONTROLLER_BUTTON_##button, SWAT3_KEY_##id},
  SWAT3_PAD_BINDINGS(SWAT3_PAD_ROW)
#undef SWAT3_PAD_ROW
};

_Static_assert(SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1 == SWAT3_PAD_BUTTON_COUNT,
               "unexpected SDL controller button indices");

int swat3_input_pad_button_allowed(int button)
{
  return button >= 0 && button < SWAT3_PAD_BUTTON_COUNT &&
         button != SDL_CONTROLLER_BUTTON_START && button != SDL_CONTROLLER_BUTTON_GUIDE;
}

int swat3_input_pad_button(const struct swat3_settings *settings, enum swat3_pad_binding binding)
{
  if ((unsigned)binding >= SWAT3_PAD_COUNT)
    return SDL_CONTROLLER_BUTTON_INVALID;
  const int custom = settings ? settings->pad_override[binding] : SWAT3_PAD_DEFAULT;
  if (custom == SWAT3_PAD_UNBOUND)
    return SDL_CONTROLLER_BUTTON_INVALID;
  if (custom > SWAT3_PAD_DEFAULT && swat3_input_pad_button_allowed(custom - 1))
    return custom - 1;
  return pad_defaults[binding].button;
}

const char *swat3_input_pad_name(int button)
{
  static const char *const names[SWAT3_PAD_BUTTON_COUNT] = {
    [SDL_CONTROLLER_BUTTON_A] = "A",
    [SDL_CONTROLLER_BUTTON_B] = "B",
    [SDL_CONTROLLER_BUTTON_X] = "X",
    [SDL_CONTROLLER_BUTTON_Y] = "Y",
    [SDL_CONTROLLER_BUTTON_BACK] = "Back",
    [SDL_CONTROLLER_BUTTON_LEFTSTICK] = "Left stick",
    [SDL_CONTROLLER_BUTTON_RIGHTSTICK] = "Right stick",
    [SDL_CONTROLLER_BUTTON_LEFTSHOULDER] = "LB",
    [SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = "RB",
    [SDL_CONTROLLER_BUTTON_DPAD_UP] = "D-pad Up",
    [SDL_CONTROLLER_BUTTON_DPAD_DOWN] = "D-pad Down",
    [SDL_CONTROLLER_BUTTON_DPAD_LEFT] = "D-pad Left",
    [SDL_CONTROLLER_BUTTON_DPAD_RIGHT] = "D-pad Right"
  };
  return swat3_input_pad_button_allowed(button) ? names[button] : "Unbound";
}

const char *swat3_input_pad_label(enum swat3_pad_binding binding)
{
  return (unsigned)binding < SWAT3_PAD_COUNT ? swat3_input_key_label(pad_defaults[binding].key) : "";
}

const struct swat3_action_bind *swat3_input_binds(size_t *n)
{
  if (n)
    *n = sizeof g_binds / sizeof g_binds[0];
  return g_binds;
}

const struct swat3_axis_bind *swat3_input_axis_binds(size_t *n)
{
  if (n)
    *n = sizeof g_axis_binds / sizeof g_axis_binds[0];
  return g_axis_binds;
}

int swat3_input_rebind(enum swat3_action a, int key, int mouse_button,
                       int pad_button)
{
  if (a == SWAT3_ACTION_NONE || (unsigned)a >= (unsigned)SWAT3_ACTION_COUNT)
    return -1;
  for (size_t i = 0; i < sizeof g_binds / sizeof g_binds[0]; i++) {
    if (g_binds[i].action == a) {
      /* A control held under the OLD binding would stick forever once the
       * table stops matching its release event — drop the held/latched
       * state of the rebindable sources along with the swap. Trigger axes
       * keep their holds: their bindings are the fixed §4.1 roles and are
       * untouched by this rebind. */
      uint32_t bit = SWAT3_ACTION_BIT(a);
      g.key_bits &= ~bit;
      g.mouse_bits &= ~bit;
      g.pad_btn_bits &= ~bit;
      g.key_presses &= ~bit;
      g.mouse_presses &= ~bit;
      g.pad_button_presses &= ~bit;
      g_binds[i].key = key;
      g_binds[i].mouse_button = mouse_button;
      g_binds[i].pad_button = pad_button;
      return 0;
    }
  }
  return -1; /* analog action: fixed §4.1 stick/mouse roles */
}

void swat3_input_init(const struct swat3_settings *settings)
{
  memset(&g, 0, sizeof g);
  g.cfg = settings ? *settings : (struct swat3_settings){ 0 };
  if (!settings)
    swat3_settings_defaults(&g.cfg); /* NULL = built-in defaults */
  for (size_t i = 0; i < sizeof g_binds / sizeof g_binds[0]; i++) {
    g_binds[i] = (struct swat3_action_bind){
      g_binds_default[i].action, swat3_input_key(&g.cfg, g_binds_default[i].binding),
      g_binds_default[i].mouse_button, swat3_input_pad_button(&g.cfg, g_binds_default[i].pad)
    };
  }

  /* Hot-plug support; failure is non-fatal (mouse+KB keep working and
   * synthetic events still drive tests headless). */
  if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0)
    swat3_log(SWAT3_LOG_WARN, "input", "gamecontroller subsystem: %s",
              SDL_GetError());

  g.inited = 1;
  swat3_log(SWAT3_LOG_INFO, "input",
            "init: %zu actions mapped, aim_assist=%s sens=%.2f/%.2f dz=%.2f/%.2f",
            sizeof g_binds / sizeof g_binds[0],
            swat3_aim_assist_name(g.cfg.aim_assist),
            g.cfg.sensitivity_x, g.cfg.sensitivity_y,
            g.cfg.deadzone_left, g.cfg.deadzone_right);
}

static void clear_pad_state(void)
{
  g.pad_btn_bits = g.pad_trig_bits = g.pad_button_presses = g.pad_trigger_presses = 0;
  memset(g.stick, 0, sizeof g.stick);
}

void swat3_input_clear(void)
{
  g.key_bits = g.mouse_bits = g.key_presses = g.mouse_presses = 0;
  clear_pad_state();
  memset(g.key_move, 0, sizeof g.key_move);
  memset(g.key_down, 0, sizeof g.key_down);
  g.mouse_dx = g.mouse_dy = 0.0f;
  g.has_target = 0;
}

void swat3_input_set_settings(const struct swat3_settings *settings)
{
  if (!settings)
    return;
  if (memcmp(settings->key_override, g.cfg.key_override, sizeof g.cfg.key_override) != 0) {
    for (size_t i = 0; i < sizeof g_binds / sizeof g_binds[0]; i++) {
      const enum swat3_key_binding binding = g_binds_default[i].binding;
      if (g.cfg.key_override[binding] != settings->key_override[binding])
        g_binds[i].key = swat3_input_key(settings, binding);
    }
    /* A release for an old binding cannot retire its former held state. */
    g.key_bits = g.key_presses = 0;
    memset(g.key_down, 0, sizeof g.key_down);
    memset(g.key_move, 0, sizeof g.key_move);
  }
  if (memcmp(settings->pad_override, g.cfg.pad_override, sizeof g.cfg.pad_override) != 0) {
    for (size_t i = 0; i < sizeof g_binds / sizeof g_binds[0]; i++) {
      const enum swat3_pad_binding binding = g_binds_default[i].pad;
      if (swat3_input_pad_button(settings, binding) != swat3_input_pad_button(&g.cfg, binding))
        g_binds[i].pad_button = swat3_input_pad_button(settings, binding);
    }
    /* Drop buttons held under the old layout. Trigger holds stay independent. */
    g.pad_btn_bits = g.pad_button_presses = 0;
  }
  g.cfg = *settings;
}

void swat3_input_shutdown(void)
{
  if (g.pad) {
    SDL_GameControllerClose(g.pad);
    g.pad = NULL;
  }
  if (g.inited)
    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
  memset(&g, 0, sizeof g);
}

static void apply_key(int scancode, int down)
{
  if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_NUM_SCANCODES || g.key_down[scancode] == down)
    return;
  g.key_down[scancode] = (uint8_t)down;
  for (size_t i = 0; i < sizeof g_binds / sizeof g_binds[0]; i++) {
    if (g_binds[i].key == scancode) {
      uint32_t bit = SWAT3_ACTION_BIT(g_binds[i].action);
      if (down) {
        g.key_bits |= bit;
        g.key_presses |= bit;
      } else {
        g.key_bits &= ~bit;
      }
    }
  }
  for (size_t i = 0; i < sizeof g_key_axes / sizeof g_key_axes[0]; i++) {
    if (swat3_input_key(&g.cfg, g_key_axes[i].binding) == scancode)
      g.key_move[g_key_axes[i].axis] += down ? g_key_axes[i].sign
                                             : -g_key_axes[i].sign;
  }
}

static void apply_mouse_button(int button, int down)
{
  for (size_t i = 0; i < sizeof g_binds / sizeof g_binds[0]; i++) {
    if (g_binds[i].mouse_button == button) {
      uint32_t bit = SWAT3_ACTION_BIT(g_binds[i].action);
      if (down) {
        g.mouse_bits |= bit;
        g.mouse_presses |= bit;
      } else {
        g.mouse_bits &= ~bit;
      }
    }
  }
}

static void apply_pad_button(int button, int down)
{
  for (size_t i = 0; i < sizeof g_binds / sizeof g_binds[0]; i++) {
    if (g_binds[i].pad_button == button) {
      uint32_t bit = SWAT3_ACTION_BIT(g_binds[i].action);
      if (down) {
        g.pad_btn_bits |= bit;
        g.pad_button_presses |= bit;
        g.active = SWAT3_DEVICE_CONTROLLER;
      } else {
        g.pad_btn_bits &= ~bit;
      }
    }
  }
}

static void apply_pad_axis(int axis, Sint16 value)
{
  float n = (float)value / 32767.0f;
  for (size_t i = 0; i < sizeof g_axis_binds / sizeof g_axis_binds[0]; i++) {
    if (g_axis_binds[i].axis != axis)
      continue;
    switch (g_axis_binds[i].use) {
    case SWAT3_AXIS_MOVE_X: g.stick[0] = n; break;
    case SWAT3_AXIS_MOVE_Y: g.stick[1] = n; break;
    case SWAT3_AXIS_LOOK_X: g.stick[2] = n; break;
    case SWAT3_AXIS_LOOK_Y: g.stick[3] = n; break;
    case SWAT3_AXIS_FIRE:
    case SWAT3_AXIS_AIM_STEP: {
      /* Triggers are analog buttons with a press threshold; the rising
       * edge latches the tap like a digital button. */
      uint32_t bit = SWAT3_ACTION_BIT(g_axis_binds[i].use == SWAT3_AXIS_FIRE
                                          ? SWAT3_ACTION_FIRE
                                          : SWAT3_ACTION_AIM_STEP);
      if (value >= SWAT3_TRIGGER_ON) {
        if (!(g.pad_trig_bits & bit))
          g.pad_trigger_presses |= bit;
        g.pad_trig_bits |= bit;
      } else {
        g.pad_trig_bits &= ~bit;
      }
      break;
    }
    }
  }

  /* Only meaningful activity selects the controller: idle jitter inside the
   * deadzones must not switch devices (a resting pad would otherwise
   * suppress held WASD movement in the tick). */
  int meaningful = 0;
  float lx = g.stick[0], ly = g.stick[1], rx = g.stick[2], ry = g.stick[3];
  if (axis == SDL_CONTROLLER_AXIS_LEFTX || axis == SDL_CONTROLLER_AXIS_LEFTY)
    meaningful = sqrtf(lx * lx + ly * ly) > g.cfg.deadzone_left;
  else if (axis == SDL_CONTROLLER_AXIS_RIGHTX || axis == SDL_CONTROLLER_AXIS_RIGHTY)
    meaningful = sqrtf(rx * rx + ry * ry) > g.cfg.deadzone_right;
  else
    meaningful = value >= SWAT3_TRIGGER_ON; /* triggers */
  if (meaningful)
    g.active = SWAT3_DEVICE_CONTROLLER;
}

/* Seed held state from a freshly (re-)opened pad: SDL only delivers
 * change events, so inputs already held at open time (a tilted stick, a
 * squeezed trigger on an adopted pad) would stay invisible until their
 * next change. */
static void poll_pad_state(void)
{
  for (size_t i = 0; i < sizeof g_binds / sizeof g_binds[0]; i++) {
    if (g_binds[i].pad_button == -1)
      continue;
    if (SDL_GameControllerGetButton(
            g.pad, (SDL_GameControllerButton)g_binds[i].pad_button))
      g.pad_btn_bits |= SWAT3_ACTION_BIT(g_binds[i].action);
  }
  if (g.pad_btn_bits)
    g.active = SWAT3_DEVICE_CONTROLLER;
  for (size_t i = 0; i < sizeof g_axis_binds / sizeof g_axis_binds[0]; i++)
    apply_pad_axis(g_axis_binds[i].axis,
                   SDL_GameControllerGetAxis(
                       g.pad, (SDL_GameControllerAxis)g_axis_binds[i].axis));
}

static int open_pad_at(int device_index)
{
  g.pad = SDL_GameControllerOpen(device_index);
  if (!g.pad)
    return -1;
  SDL_Joystick *j = SDL_GameControllerGetJoystick(g.pad);
  g.pad_instance = j ? SDL_JoystickInstanceID(j) : -1;
  if (g.pad_instance < 0) {
    SDL_GameControllerClose(g.pad);
    g.pad = NULL;
    return -1;
  }
  swat3_log(SWAT3_LOG_INFO, "input", "controller: %s",
            SDL_GameControllerName(g.pad) ? SDL_GameControllerName(g.pad)
                                          : "unnamed");
  if (!g.window_unfocused)
    poll_pad_state();
  return 0;
}

int swat3_input_accepts_controller(int32_t instance)
{
  return instance == SWAT3_INPUT_SYNTHETIC_CONTROLLER ||
         (g.pad && g.pad_instance == instance);
}

void swat3_input_sdl_event(void *ctx, const void *sdl_event)
{
  (void)ctx;
  if (!g.inited || !sdl_event)
    return;
  const SDL_Event *e = sdl_event;
  if (e->type == SDL_WINDOWEVENT) {
    if (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
      g.window_unfocused = 1;
      swat3_input_clear();
    } else if (e->window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
      g.window_unfocused = 0;
    }
    return;
  }
  if (g.window_unfocused && e->type != SDL_CONTROLLERDEVICEADDED &&
      e->type != SDL_CONTROLLERDEVICEREMOVED)
    return;

  switch (e->type) {
  case SDL_MOUSEMOTION:
    /* D-004: touch exists in menus only. SDL synthesizes mouse events
     * from touch by default (SDL_HINT_TOUCH_MOUSE_EVENTS) — ui/ consumes
     * those for menu taps; the gameplay input layer must ignore them. */
    if (e->motion.which == SDL_TOUCH_MOUSEID)
      break;
    g.mouse_dx += (float)e->motion.xrel;
    g.mouse_dy += (float)e->motion.yrel;
    g.active = SWAT3_DEVICE_MOUSE_KB;
    break;
  case SDL_MOUSEBUTTONDOWN:
    if (e->button.which == SDL_TOUCH_MOUSEID)
      break; /* D-004: menus-only touch, see above */
    apply_mouse_button(e->button.button, 1);
    g.active = SWAT3_DEVICE_MOUSE_KB;
    break;
  case SDL_MOUSEBUTTONUP:
    if (e->button.which == SDL_TOUCH_MOUSEID)
      break; /* D-004: menus-only touch, see above */
    apply_mouse_button(e->button.button, 0);
    break;
  case SDL_KEYDOWN:
    if (!e->key.repeat) /* held state is already tracked */
      apply_key(e->key.keysym.scancode, 1);
    g.active = SWAT3_DEVICE_MOUSE_KB;
    break;
  case SDL_KEYUP:
    apply_key(e->key.keysym.scancode, 0);
    break;
  case SDL_CONTROLLERDEVICEADDED:
    /* Open the first pad; real devices only — tests feed raw events.
     * (cdevice.which is the device index on ADDED.) */
    if (!g.pad && open_pad_at(e->cdevice.which) != 0)
      swat3_log(SWAT3_LOG_DEBUG, "input",
                "controller add (which=%d) not openable: %s",
                (int)e->cdevice.which, SDL_GetError());
    break;
  case SDL_CONTROLLERDEVICEREMOVED:
    /* Only close OUR pad: with two pads connected, removing the unopened
     * one must not drop the active controller. If ours went away, adopt a
     * remaining one so play continues. */
    if (g.pad && e->cdevice.which == g.pad_instance) {
      SDL_GameControllerClose(g.pad);
      g.pad = NULL;
      g.pad_instance = -1;
      clear_pad_state();
      if (g.active == SWAT3_DEVICE_CONTROLLER)
        g.active = SWAT3_DEVICE_MOUSE_KB;
      for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (!SDL_IsGameController(i))
          continue;
        if (SDL_JoystickGetDeviceInstanceID(i) == e->cdevice.which)
          continue; /* the device just removed */
        if (open_pad_at(i) == 0)
          break;
      }
    }
    break;
  case SDL_CONTROLLERBUTTONDOWN:
    if (!swat3_input_accepts_controller(e->cbutton.which))
      break;
    apply_pad_button(e->cbutton.button, 1);
    g.active = SWAT3_DEVICE_CONTROLLER;
    break;
  case SDL_CONTROLLERBUTTONUP:
    if (!swat3_input_accepts_controller(e->cbutton.which))
      break;
    apply_pad_button(e->cbutton.button, 0);
    break;
  case SDL_CONTROLLERAXISMOTION:
    if (!swat3_input_accepts_controller(e->caxis.which))
      break;
    apply_pad_axis(e->caxis.axis, e->caxis.value);
    break;
  default:
    break;
  }
}

int swat3_input_has_focus(void)
{
  return !g.window_unfocused;
}

enum swat3_input_device swat3_input_active_device(void)
{
  return g.active;
}

int swat3_input_assist_enabled(void)
{
  switch (g.cfg.aim_assist) {
  case SWAT3_AIM_ASSIST_OFF: return 0;
  case SWAT3_AIM_ASSIST_ON:  return 1;
  case SWAT3_AIM_ASSIST_AUTO: return g.active == SWAT3_DEVICE_CONTROLLER;
  }
  return 0;
}

void swat3_input_set_assist_target(const float *offset_xy)
{
  if (offset_xy) {
    g.target[0] = offset_xy[0];
    g.target[1] = offset_xy[1];
    g.has_target = 1;
  } else {
    g.has_target = 0;
  }
}

void swat3_input_poll_stick_look(float dt_sec, float *out_dx, float *out_dy)
{
  if (out_dx) *out_dx = 0.0f;
  if (out_dy) *out_dy = 0.0f;
  if (!out_dx || !out_dy || !g.inited || g.window_unfocused ||
      g.active != SWAT3_DEVICE_CONTROLLER || dt_sec <= 0.0f)
    return;
  float x, y, dx, dy;
  swat3_input_deadzone(g.stick[2], g.stick[3], g.cfg.deadzone_right, &x, &y);
  const float mag = sqrtf(x * x + y * y);
  const float scale = (0.35f + 0.65f * mag) * SWAT3_STICK_RATE *
                      (float)SWAT3_TICK_RATE_HZ * dt_sec;
  swat3_input_map_look(x * scale, y * scale, g.cfg.sensitivity_x,
                       g.cfg.sensitivity_y, &dx, &dy);
  swat3_input_assist_apply(swat3_input_assist_enabled(),
                           g.has_target ? g.target : NULL, dx, dy, out_dx, out_dy);
}

void swat3_input_peek_look(float *out_dx, float *out_dy)
{
  if (out_dx) *out_dx = 0.0f;
  if (out_dy) *out_dy = 0.0f;
  if (!out_dx || !out_dy || !g.inited || g.window_unfocused)
    return;
  float mdx, mdy;
  const float raw_my = g.cfg.invert_mouse ? -g.mouse_dy : g.mouse_dy;
  /* Mouse look is never aim-assisted, so these match the next tick's angles. */
  swat3_input_map_look(g.mouse_dx, raw_my, g.cfg.sensitivity_x,
                       g.cfg.sensitivity_y, &mdx, &mdy);
  *out_dx = mdx;
  *out_dy = mdy;
}

int swat3_input_tick(struct swat3_input_state *out)
{
  if (!g.inited || !out)
    return -1;
  memset(out, 0, sizeof *out);
  if (g.window_unfocused)
    return 0;
  out->actions = g.key_bits | g.mouse_bits | g.pad_btn_bits |
                 g.pad_trig_bits | g.key_presses | g.mouse_presses |
                 g.pad_button_presses | g.pad_trigger_presses;
  g.key_presses = g.mouse_presses = g.pad_button_presses = g.pad_trigger_presses = 0;

  /* Move: stick (deadzone'd, SDL stick-up = -1 inverted to +y = forward)
   * when a controller drives, otherwise the WASD vector. */
  if (g.active == SWAT3_DEVICE_CONTROLLER) {
    float x, y;
    swat3_input_deadzone(g.stick[0], g.stick[1], g.cfg.deadzone_left, &x, &y);
    out->move_x = x;
    out->move_y = -y;
  } else {
    out->move_x = g.key_move[0] != 0.0f ? (g.key_move[0] > 0.0f ? 1.0f : -1.0f) : 0.0f;
    out->move_y = g.key_move[1] != 0.0f ? (g.key_move[1] > 0.0f ? 1.0f : -1.0f) : 0.0f;
  }

  /* Look: mouse counts are always honored, original-faithful, never
   * assisted. Stick look = rate * SWAT3_STICK_RATE through the shared
   * scale, then the assist stage (mapping layer only). Fixed summation
   * order keeps the result deterministic. */
  float mdx, mdy;
  const float raw_my = g.cfg.invert_mouse ? -g.mouse_dy : g.mouse_dy;
  swat3_input_map_look(g.mouse_dx, raw_my, g.cfg.sensitivity_x,
                       g.cfg.sensitivity_y, &mdx, &mdy);
  g.mouse_dx = 0.0f;
  g.mouse_dy = 0.0f;
  out->look_dx = mdx;
  out->look_dy = mdy;

  if (g.active == SWAT3_DEVICE_CONTROLLER) {
    float sx, sy, rdx, rdy, adx, ady;
    swat3_input_deadzone(g.stick[2], g.stick[3], g.cfg.deadzone_right, &sx, &sy);
    swat3_input_map_look(sx * SWAT3_STICK_RATE, sy * SWAT3_STICK_RATE,
                         g.cfg.sensitivity_x, g.cfg.sensitivity_y, &rdx, &rdy);
    swat3_input_assist_apply(swat3_input_assist_enabled(),
                             g.has_target ? g.target : NULL,
                             rdx, rdy, &adx, &ady);
    out->look_dx += adx;
    out->look_dy += ady;
  }
  return 0;
}

static char con_lo(char ch)
{
  return (ch >= 'A' && ch <= 'Z') ? (char)(ch + ('a' - 'A')) : ch;
}

static int con_ieq(const char *a, const char *b)
{
  if (!a || !b) return 0;
  while (*a && *b) {
    if (con_lo(*a) != con_lo(*b)) return 0;
    a++; b++;
  }
  return *a == '\0' && *b == '\0';
}

static void con_copy_cstr(char *dst, size_t cap, const char *src, size_t n)
{
  if (!dst || cap == 0) return;
  if (!src) { dst[0] = '\0'; return; }
  if (n >= cap) n = cap - 1u;
  memcpy(dst, src, n);
  dst[n] = '\0';
}

int swat3_input_scancode_from_con_key(const char *token, int *out_mouse_btn)
{
  if (out_mouse_btn)
    *out_mouse_btn = 0;
  if (!token || !*token)
    return SDL_SCANCODE_UNKNOWN;
  const char *k = (token[0] == '+' || token[0] == '-') ? token + 1 : token;
  if (!*k && (token[0] == '+' || token[0] == '-') && token[1] == '\0')
    k = token; /* "+-" or "--" where key itself was '+' or '-' stripped above -> handle "+-" below */
  if ((token[0] == '+' || token[0] == '-') && (token[1] == '+' || token[1] == '-') && !token[2])
    k = token + 1;

  if (k[0] && !k[1]) {
    unsigned char ch = (unsigned char)k[0];
    if (ch >= 'a' && ch <= 'z') ch = (unsigned char)(ch - ('a' - 'A'));
    if (ch >= 'A' && ch <= 'Z') return SDL_SCANCODE_A + (int)(ch - 'A');
    if (ch >= '1' && ch <= '9') return SDL_SCANCODE_1 + (int)(ch - '1');
    if (ch == '0') return SDL_SCANCODE_0;
    if (ch == '~' || ch == '`') return SDL_SCANCODE_GRAVE;
    if (ch == ']') return SDL_SCANCODE_RIGHTBRACKET;
    if (ch == '[') return SDL_SCANCODE_LEFTBRACKET;
    if (ch == '+') return SDL_SCANCODE_EQUALS;
    if (ch == '-') return SDL_SCANCODE_MINUS;
    if (ch == '*') return SDL_SCANCODE_KP_MULTIPLY;
    if (ch == '/') return SDL_SCANCODE_SLASH;
    if (ch == '\'') return SDL_SCANCODE_APOSTROPHE;
  }
  if ((k[0] == 'F' || k[0] == 'f') && isdigit((unsigned char)k[1])) {
    long fn = strtol(k + 1, NULL, 10);
    if (fn >= 1 && fn <= 12) return SDL_SCANCODE_F1 + (int)(fn - 1);
  }
  static const struct { const char *tok; int sc; } map[] = {
    {"PRTSCN", SDL_SCANCODE_PRINTSCREEN},
    {"TAB", SDL_SCANCODE_TAB},
    {"ESC", SDL_SCANCODE_ESCAPE},
    {"UP", SDL_SCANCODE_UP},
    {"DOWN", SDL_SCANCODE_DOWN},
    {"LEFT", SDL_SCANCODE_LEFT},
    {"RIGHT", SDL_SCANCODE_RIGHT},
    {"NEXT", SDL_SCANCODE_PAGEDOWN},
    {"PRIOR", SDL_SCANCODE_PAGEUP},
    {"INS", SDL_SCANCODE_INSERT},
    {"HOME", SDL_SCANCODE_HOME},
    {"DEL", SDL_SCANCODE_DELETE},
    {"END", SDL_SCANCODE_END},
    {"BSLASH", SDL_SCANCODE_BACKSLASH},
    {"SPACE", SDL_SCANCODE_SPACE},
    {"DIVIDE", SDL_SCANCODE_KP_DIVIDE},
    {"MINUS", SDL_SCANCODE_KP_MINUS},
    {"RETURN", SDL_SCANCODE_RETURN},
    {"SHIFT", SDL_SCANCODE_LSHIFT},
    {"CTRL", SDL_SCANCODE_LCTRL},
    {"CAPSLOCK", SDL_SCANCODE_CAPSLOCK},
    {"PAUSE", SDL_SCANCODE_PAUSE}
  };
  for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
    if (con_ieq(k, map[i].tok)) return map[i].sc;

  if (out_mouse_btn) {
    if (con_ieq(k, "LMOUSE")) *out_mouse_btn = SDL_BUTTON_LEFT;
    else if (con_ieq(k, "RMOUSE")) *out_mouse_btn = SDL_BUTTON_RIGHT;
    else if (con_ieq(k, "MMOUSE")) *out_mouse_btn = SDL_BUTTON_MIDDLE;
  }
  return SDL_SCANCODE_UNKNOWN;
}

static size_t next_con_line(const char *text, size_t len, size_t *pos, char *out, size_t cap)
{
  size_t p = *pos;
  if (p >= len) return 0u;
  size_t e = p;
  while (e < len && text[e] != '\r' && text[e] != '\n') e++;
  size_t n = e - p;
  if (n >= cap) n = cap - 1u;
  memcpy(out, text + p, n);
  out[n] = '\0';
  while (e < len && (text[e] == '\r' || text[e] == '\n')) e++;
  *pos = e;
  return 1u;
}

int swat3_input_parse_console_con(const char *text, size_t len, char run_out[64])
{
  if (run_out) run_out[0] = '\0';
  if (!text) return -1;
  size_t pos = 0;
  char line[256];
  while (next_con_line(text, len, &pos, line, sizeof line)) {
    char *p = line;
    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p || *p == '#' || (p[0] == '/' && p[1] == '/')) continue;
    if (SDL_strncasecmp(p, "run", 3) == 0 && isspace((unsigned char)p[3])) {
      p += 3;
      while (*p && isspace((unsigned char)*p)) p++;
      char *q = p;
      while (*q && !isspace((unsigned char)*q) && *q != ';') q++;
      if (q > p) {
        con_copy_cstr(run_out, 64u, p, (size_t)(q - p));
        return 0;
      }
    }
  }
  return -1;
}

int swat3_input_parse_pcontrol_con(const char *text, size_t len,
                                   struct swat3_pcontrol_table *out)
{
  if (!out) return -1;
  memset(out, 0, sizeof *out);
  if (!text) return -1;
  size_t pos = 0;
  uint8_t modifiable = 0;
  char line[512];
  while (next_con_line(text, len, &pos, line, sizeof line)) {
    char *p = line;
    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p) continue;
    if (*p == '#' || (p[0] == '/' && p[1] == '/')) {
      if (strstr(p, "modifiable") == NULL && strstr(p, "set by player") != NULL)
        modifiable = 1;
      continue;
    }
    if (SDL_strncasecmp(p, "mapkey", 6) != 0 || !isspace((unsigned char)p[6]))
      continue;
    if (out->count >= SWAT3_PCONTROL_MAX)
      break;
    p += 6;
    while (*p && isspace((unsigned char)*p)) p++;
    char *ks = p;
    while (*p && !isspace((unsigned char)*p)) p++;
    if (p == ks) continue;
    size_t kslen = (size_t)(p - ks);
    while (*p && isspace((unsigned char)*p)) p++;
    char *cmd = p;
    size_t cmdlen = 0;
    if (*cmd == '"') {
      cmd++;
      char *close = strchr(cmd, '"');
      cmdlen = close ? (size_t)(close - cmd) : strlen(cmd);
    } else {
      char *end = cmd + strlen(cmd);
      while (end > cmd && (isspace((unsigned char)end[-1]) || end[-1] == ';')) end--;
      cmdlen = (size_t)(end - cmd);
    }
    struct swat3_pcontrol_entry *e = &out->entries[out->count++];
    con_copy_cstr(e->key_spec, sizeof e->key_spec, ks, kslen);
    e->is_release = (uint8_t)(e->key_spec[0] == '-');
    e->modifiable = modifiable;
    e->sdl_scancode = swat3_input_scancode_from_con_key(e->key_spec, &e->sdl_mouse_btn);
    con_copy_cstr(e->command, sizeof e->command, cmd, cmdlen);
  }
  return out->count > 0 ? 0 : -1;
}

static int map_action_token_to_binding(const char *tok)
{
  static const struct {
    const char *token;
    enum swat3_key_binding binding;
  } tbl[] = {
    {"up", SWAT3_KEY_MOVE_FORWARD},
    {"down", SWAT3_KEY_MOVE_BACK},
    {"left", SWAT3_KEY_MOVE_LEFT},
    {"right", SWAT3_KEY_MOVE_RIGHT},
    {"movefast", SWAT3_KEY_RUN},
    {"crouch", SWAT3_KEY_CROUCH},
    {"crsttoggle", SWAT3_KEY_CROUCH},
    {"llean", SWAT3_KEY_LEAN_LEFT},
    {"templeanleft", SWAT3_KEY_LEAN_LEFT},
    {"rlean", SWAT3_KEY_LEAN_RIGHT},
    {"templeanright", SWAT3_KEY_LEAN_RIGHT},
    {"usegeneric", SWAT3_KEY_USE},
    {"flashlight", SWAT3_KEY_FLASHLIGHT},
    {"fire", SWAT3_KEY_FIRE},
    {"zoom", SWAT3_KEY_ZOOM},
    {"reload", SWAT3_KEY_RELOAD},
    {"ammo1", SWAT3_KEY_AMMO1},
    {"ammo2", SWAT3_KEY_AMMO2},
    {"gun1", SWAT3_KEY_GUN1},
    {"gun2", SWAT3_KEY_GUN2},
    {"comply", SWAT3_KEY_SHOUT},
    {"cmdmenu", SWAT3_KEY_COMMANDS},
    {"collapsecmdmenu", SWAT3_KEY_COMMANDS},
    {"flashbang", SWAT3_KEY_UTIL_FLASHBANG},
    {"csgas", SWAT3_KEY_UTIL_GAS},
    {"chemlite", SWAT3_KEY_UTIL_LIGHT},
    {"semtex", SWAT3_KEY_UTIL_CHARGE},
    {"toolkit", SWAT3_KEY_UTIL_TOOLKIT},
    {"handcuffs", SWAT3_KEY_UTIL_HANDCUFFS},
    {"optiwand", SWAT3_KEY_UTIL_OPTIWAND},
    {"uicommand0", SWAT3_KEY_FALL_IN},
    {"uicommand1", SWAT3_KEY_MOVE_CLEAR},
    {"uicommand2", SWAT3_KEY_OPEN_CLEAR},
    {"uicommand3", SWAT3_KEY_BANG_CLEAR},
    {"uicommand4", SWAT3_KEY_COVER_HOLD},
    {"uicommand5", SWAT3_KEY_RESTRAIN_SECURE}
  };
  for (size_t i = 0; i < sizeof tbl / sizeof tbl[0]; i++)
    if (con_ieq(tok, tbl[i].token)) return (int)tbl[i].binding;
  return -1;
}

void swat3_input_apply_pcontrol_defaults(struct swat3_settings *s,
                                         const struct swat3_pcontrol_table *pc)
{
  if (!s || !pc) return;
  static const struct {
    const char *cmd;
    enum swat3_key_binding binding;
  } map[] = {
    {"btn +up", SWAT3_KEY_MOVE_FORWARD},
    {"btn +down", SWAT3_KEY_MOVE_BACK},
    {"btn +left", SWAT3_KEY_MOVE_LEFT},
    {"btn +right", SWAT3_KEY_MOVE_RIGHT},
    {"btn +crouch", SWAT3_KEY_CROUCH},
    {"btn +llean", SWAT3_KEY_LEAN_LEFT},
    {"btn +rlean", SWAT3_KEY_LEAN_RIGHT},
    {"btn +usegeneric", SWAT3_KEY_USE},
    {"btn +flashlight", SWAT3_KEY_FLASHLIGHT},
    {"btn +reload", SWAT3_KEY_RELOAD},
    {"btn +zoom", SWAT3_KEY_ZOOM},
    {"btn +ammo1", SWAT3_KEY_AMMO1},
    {"btn +ammo2", SWAT3_KEY_AMMO2},
    {"btn +gun1", SWAT3_KEY_GUN1},
    {"btn gun1", SWAT3_KEY_GUN1},
    {"btn +gun2", SWAT3_KEY_GUN2},
    {"btn gun2", SWAT3_KEY_GUN2},
    {"btn +cmdmenu", SWAT3_KEY_COMMANDS},
    {"btn +flashbang", SWAT3_KEY_UTIL_FLASHBANG},
    {"btn +csgas", SWAT3_KEY_UTIL_GAS},
    {"btn +chemlite", SWAT3_KEY_UTIL_LIGHT},
    {"btn +semtex", SWAT3_KEY_UTIL_CHARGE},
    {"btn +toolkit", SWAT3_KEY_UTIL_TOOLKIT},
    {"btn +handcuffs", SWAT3_KEY_UTIL_HANDCUFFS},
    {"btn +optiwand", SWAT3_KEY_UTIL_OPTIWAND},
    {"btn +uicommand0", SWAT3_KEY_FALL_IN},
    {"btn +uicommand1", SWAT3_KEY_MOVE_CLEAR},
    {"btn +uicommand2", SWAT3_KEY_OPEN_CLEAR},
    {"btn +uicommand3", SWAT3_KEY_BANG_CLEAR},
    {"btn +uicommand4", SWAT3_KEY_COVER_HOLD},
    {"btn +uicommand5", SWAT3_KEY_RESTRAIN_SECURE}
  };
  for (size_t i = 0; i < pc->count; i++) {
    const struct swat3_pcontrol_entry *e = &pc->entries[i];
    if (e->sdl_scancode <= SDL_SCANCODE_UNKNOWN || e->sdl_scancode >= SDL_NUM_SCANCODES ||
        e->sdl_scancode == SDL_SCANCODE_ESCAPE)
      continue;
    for (size_t m = 0; m < sizeof map / sizeof map[0]; m++) {
      if (con_ieq(e->command, map[m].cmd)) {
        s->key_override[map[m].binding] = e->sdl_scancode;
        break;
      }
    }
  }
}

size_t swat3_input_count_con_controls(const char *text, size_t len)
{
  if (!text) return 0u;
  size_t pos = 0, n = 0;
  char line[1024];
  while (next_con_line(text, len, &pos, line, sizeof line)) {
    char *p = line;
    while (*p && isspace((unsigned char)*p)) p++;
    if (SDL_strncasecmp(p, "promptctrl", 10) == 0 && isspace((unsigned char)p[10]))
      n++;
  }
  return n;
}

int swat3_input_parse_keymap_con(const char *text, size_t len,
                                 struct swat3_keymap_prompt *out)
{
  if (!out) return -1;
  memset(out, 0, sizeof *out);
  if (!text) return -1;
  size_t pos = 0;
  char line[1024];
  while (next_con_line(text, len, &pos, line, sizeof line)) {
    char *p = line;
    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p || *p == '#' || (p[0] == '/' && p[1] == '/')) continue;
    if (SDL_strncasecmp(p, "prompt", 6) == 0 && isspace((unsigned char)p[6])) {
      p += 6;
      while (*p && isspace((unsigned char)*p)) p++;
      while (*p && !isspace((unsigned char)*p)) p++; /* class name */
      while (*p && isspace((unsigned char)*p)) p++;
      char *id = p;
      while (*p && !isspace((unsigned char)*p)) p++;
      if (p > id) con_copy_cstr(out->prompt_id, sizeof out->prompt_id, id, (size_t)(p - id));
      continue;
    }
    if (SDL_strncasecmp(p, "promptctrl", 10) != 0 || !isspace((unsigned char)p[10]))
      continue;
    out->total_controls++;
    char *btn = strstr(p, "keymap_btn_key_");
    if (!btn || out->nrows >= SWAT3_KEYMAP_MAX_ROWS)
      continue;
    btn += 15;
    char *btn_end = btn;
    while (*btn_end && !isspace((unsigned char)*btn_end) && *btn_end != ')') btn_end++;
    struct swat3_keymap_row *r = &out->rows[out->nrows++];
    char tok_tmp[32];
    con_copy_cstr(tok_tmp, sizeof tok_tmp, btn, (size_t)(btn_end - btn));
    con_copy_cstr(r->action_token, sizeof r->action_token, tok_tmp, sizeof tok_tmp);
    r->port_binding = map_action_token_to_binding(tok_tmp);
    char *par = strchr(btn_end, ')');
    r->cmd_id = par ? (int)strtol(par + 1, NULL, 10) : 0;
    char *lbl = strstr(p, "#keymap_btn_name_");
    if (lbl) {
      char *le = lbl;
      while (*le && !isspace((unsigned char)*le) && *le != ')') le++;
      con_copy_cstr(r->label_key, sizeof r->label_key, lbl, (size_t)(le - lbl));
    } else {
      snprintf(r->label_key, sizeof r->label_key, "btn_%s", tok_tmp);
    }
  }
  return out->total_controls > 0 ? 0 : -1;
}

size_t swat3_input_key_cat_bindings(enum swat3_keymap_cat_id cat,
                                    enum swat3_key_binding *out, size_t cap)
{
  static const enum swat3_key_binding k_move[] = {
    SWAT3_KEY_MOVE_FORWARD, SWAT3_KEY_MOVE_BACK, SWAT3_KEY_MOVE_LEFT, SWAT3_KEY_MOVE_RIGHT,
    SWAT3_KEY_RUN, SWAT3_KEY_CROUCH, SWAT3_KEY_LEAN_LEFT, SWAT3_KEY_LEAN_RIGHT
  };
  static const enum swat3_key_binding k_weapons[] = {
    SWAT3_KEY_FIRE, SWAT3_KEY_AIM_STEP, SWAT3_KEY_ZOOM, SWAT3_KEY_RELOAD,
    SWAT3_KEY_SWAP_WEAPON, SWAT3_KEY_AMMO1, SWAT3_KEY_AMMO2, SWAT3_KEY_FLASHLIGHT,
    SWAT3_KEY_FLASHBANG, SWAT3_KEY_UTIL_FLASHBANG, SWAT3_KEY_UTIL_GAS, SWAT3_KEY_UTIL_LIGHT,
    SWAT3_KEY_UTIL_CHARGE, SWAT3_KEY_UTIL_TOOLKIT, SWAT3_KEY_UTIL_HANDCUFFS, SWAT3_KEY_UTIL_OPTIWAND,
    SWAT3_KEY_GUN1, SWAT3_KEY_GUN2, SWAT3_KEY_WEAPON_TRAY, SWAT3_KEY_MELEE
  };
  static const enum swat3_key_binding k_misc[] = {
    SWAT3_KEY_USE, SWAT3_KEY_SHOUT, SWAT3_KEY_COMMANDS, SWAT3_KEY_ORDER_WHEEL,
    SWAT3_KEY_CMD_UP, SWAT3_KEY_CMD_DOWN, SWAT3_KEY_CMD_LEFT, SWAT3_KEY_CMD_RIGHT,
    SWAT3_KEY_FALL_IN, SWAT3_KEY_MOVE_CLEAR, SWAT3_KEY_OPEN_CLEAR, SWAT3_KEY_BANG_CLEAR,
    SWAT3_KEY_COVER_HOLD, SWAT3_KEY_RESTRAIN_SECURE, SWAT3_KEY_ROE,
    SWAT3_KEY_UTIL_NEXT, SWAT3_KEY_UTIL_USE
  };
  const enum swat3_key_binding *src = NULL;
  size_t n = 0;
  if (cat == SWAT3_KMCAT_MOVE) { src = k_move; n = sizeof k_move / sizeof k_move[0]; }
  else if (cat == SWAT3_KMCAT_WEAPONS) { src = k_weapons; n = sizeof k_weapons / sizeof k_weapons[0]; }
  else if (cat == SWAT3_KMCAT_MISC) { src = k_misc; n = sizeof k_misc / sizeof k_misc[0]; }
  if (!src) return 0u;
  if (out && cap > 0) {
    size_t w = n < cap ? n : cap;
    memcpy(out, src, w * sizeof *out);
  }
  return n;
}
