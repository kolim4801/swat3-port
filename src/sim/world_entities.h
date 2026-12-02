/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_WORLD_ENTITIES_H
#define SWAT3_WORLD_ENTITIES_H

#include "fmt/fmt.h"

struct swat3_dlight;
struct swat3_sim;

#define SWAT3_WORLD_MAX_ENTITIES 128
#define SWAT3_WORLD_MAX_BURSTS 128
#define SWAT3_WORLD_TARGET_CAP 128
#define SWAT3_WORLD_SNAP_CAP SWAT3_WORLD_MAX_ENTITIES

enum swat3_world_kind {
  SWAT3_WORLD_MOVER, SWAT3_WORLD_FAN, SWAT3_WORLD_DISCO,
  SWAT3_WORLD_SWING_DOOR, SWAT3_WORLD_CAMERA, SWAT3_WORLD_ZAPPER,
  SWAT3_WORLD_EXPLOSION, SWAT3_WORLD_EFFECT, SWAT3_WORLD_LAUNCHER,
  SWAT3_WORLD_RAIN, SWAT3_WORLD_RAT, SWAT3_WORLD_LIT_ACTOR
};

enum swat3_world_fx_kind {
  SWAT3_WORLD_FX_SPARK, SWAT3_WORLD_FX_EXPLOSION, SWAT3_WORLD_FX_PUFF
};

enum swat3_world_trigger_mode {
  SWAT3_WORLD_TOGGLE, SWAT3_WORLD_ON, SWAT3_WORLD_OFF
};

struct swat3_world_fx_burst {
  struct swat3_vec3 pos, vel;
  float radius, r, g, b;
  unsigned ttl_ticks, max_ticks;
  enum swat3_world_fx_kind kind;
  char skin[32];
};

struct swat3_world_entity {
  enum swat3_world_kind kind;
  int submodel, state, active, destroyed, alerted;
  unsigned flags, timer;
  char name[SWAT3_WORLD_TARGET_CAP], target[SWAT3_WORLD_TARGET_CAP];
  struct swat3_vec3 pos, bmin, bmax, dir, color, home_pos;
  float yaw_rad, pitch_rad;
  float yaw, prev_yaw, pitch, prev_pitch, velocity;
  float progress, prev_progress;
  union {
    struct { struct swat3_vec3 travel; float speed; int direction; } mover;
    struct { float speed, up, down; int collide; char corona[64]; } rotor;
    struct { float min, max, speed, damping; } door;
    struct {
      float yaw_range, yaw_speed, pitch_range, pitch_speed, cone;
      unsigned scan_ticks, phase;
      char corona[64];
    } camera;
    struct {
      float damage, range, fov;
      unsigned fire, reset;
      int locked_actor; /* -2: none, -1: player, >= 0: NPC index */
    } zapper;
    struct { float damage, radius; } explosion;
    struct { char resource[64]; } effect;
    struct { char skin[64]; } launcher;
    struct { float range; char model[64]; } light;
  } data;
};

struct swat3_world_entities {
  uint32_t rng;
  size_t count, nbursts;
  struct swat3_world_entity entities[SWAT3_WORLD_MAX_ENTITIES];
  struct swat3_world_fx_burst bursts[SWAT3_WORLD_MAX_BURSTS];
};

struct swat3_world_entity_snap {
  uint32_t timer;
  float yaw, pitch, velocity, progress, rat_heading;
  struct swat3_vec3 pos;
  uint16_t alerted;
  int16_t locked_actor;
  uint8_t state, active, destroyed, camera_phase;
  int8_t direction;
  uint8_t reserved[3];
};

struct swat3_world_entities_snap {
  uint32_t rng;
  uint16_t count, reserved;
  struct swat3_world_entity_snap items[SWAT3_WORLD_SNAP_CAP];
};

void swat3_world_entities_save_snap(const struct swat3_world_entities *we,
                                    struct swat3_world_entities_snap *out);
int swat3_world_entities_load_snap(struct swat3_world_entities *we,
                                    const struct swat3_world_entities_snap *snap);
uint64_t swat3_world_entities_hash(const struct swat3_world_entities *we, uint64_t h);
void swat3_world_entities_reset(struct swat3_world_entities *we);
void swat3_world_entities_collect(struct swat3_world_entities *we, const struct swat3_scn *scn);
void swat3_world_entities_step(struct swat3_world_entities *we, struct swat3_sim *sim,
                               char fired_targets[][SWAT3_WORLD_TARGET_CAP], size_t *nfired, size_t max_fired);
int swat3_world_entities_trigger(struct swat3_world_entities *we, struct swat3_sim *sim,
                                 const char *targetname, int mode);
int swat3_world_entities_bullet_ray(struct swat3_world_entities *we,
                                    struct swat3_vec3 start, struct swat3_vec3 end,
                                    float hit_radius);
int swat3_world_entities_bullet_ray_los(struct swat3_world_entities *we,
                                       const struct swat3_sim *sim,
                                       struct swat3_vec3 start, struct swat3_vec3 end,
                                       float hit_radius);
int swat3_world_entities_bullet_hit(struct swat3_world_entities *we, struct swat3_vec3 hit_pos,
                                    float hit_radius);
void swat3_world_entities_fill_submodel_xfms(const struct swat3_world_entities *we,
                                             struct swat3_submodel_xfm *xfms, size_t nxfms,
                                             float frac);
void swat3_world_entities_collect_dlights(const struct swat3_world_entities *we,
                                          struct swat3_vec3 cam_pos, struct swat3_dlight *out,
                                          unsigned *count, unsigned max_count);

#endif
