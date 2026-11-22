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
#include <math.h>
#include <string.h>

#include "core/log.h"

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
  swat3_input_map_look(g.mouse_dx, g.mouse_dy, g.cfg.sensitivity_x,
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
