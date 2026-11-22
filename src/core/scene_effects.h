/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_SCENE_EFFECTS_H
#define SWAT3_SCENE_EFFECTS_H

#include <stdint.h>

#define SWAT3_SCENE_MAX_ENTITIES 8192u

/* Per SCN entity. Names borrow the loaded scene's immutable property text. */
struct swat3_scene_sprite_state {
  const char *target;
  const char *replacement;
  uint64_t changed_tick;
  uint16_t replacement_source, replacement_offset;
  uint8_t replacement_len, visible;
};

/* The co-op welcome payload contains only the populated prefix. Trigger
 * entries come first, followed by named sprite entries in scene order. */
struct swat3_scene_checkpoint_entry {
  uint64_t tick;
  uint16_t entity, source, offset;
  uint8_t length, state;
};

struct swat3_scene_checkpoint {
  uint64_t scene_signature, tick;
  uint32_t ntriggers, nsprites;
  struct swat3_scene_checkpoint_entry entries[SWAT3_SCENE_MAX_ENTITIES];
};

#endif
