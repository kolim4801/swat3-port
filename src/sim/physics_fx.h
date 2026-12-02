/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_PHYSICS_FX_H
#define SWAT3_PHYSICS_FX_H

#include "fmt/fmt.h"

#define SWAT3_MAX_RAGDOLLS 32
#define SWAT3_MAX_BREAKABLES 64
#define SWAT3_MAX_PARTICLES 384

struct swat3_sim;

struct swat3_verlet_particle {
  struct swat3_vec3 pos, prev_pos;
};

struct swat3_ragdoll {
  int npc_idx;
  uint8_t active, settled, quiet_ticks;
  uint32_t age_ticks;
  float floor_y;
  struct swat3_verlet_particle pelvis, chest, head, lhand, rhand;
  struct swat3_vec3 pelvis_pos;
  float pitch_rad, roll_rad, yaw_rad, drop_y;
  float standing_pelvis_y;
};

struct swat3_breakable {
  uint32_t submodel_idx;
  struct swat3_vec3 bmin, bmax;
  float hp;
  uint8_t shattered;
};

enum swat3_particle_kind {
  SWAT3_PARTICLE_CS_GAS,
  SWAT3_PARTICLE_SMOKE,
  SWAT3_PARTICLE_SPARK,
  SWAT3_PARTICLE_MUZZLE_SMOKE,
  SWAT3_PARTICLE_GLASS
};

struct swat3_particle {
  struct swat3_vec3 pos, vel;
  float size, grow_rate;
  float r, g, b, alpha;
  float rot_rad, rot_vel;
  uint16_t ttl_ticks, max_ticks;
  enum swat3_particle_kind kind;
  uint8_t active;
};

struct swat3_physics_fx {
  struct swat3_ragdoll ragdolls[SWAT3_MAX_RAGDOLLS];
  struct swat3_breakable breakables[SWAT3_MAX_BREAKABLES];
  struct swat3_particle particles[SWAT3_MAX_PARTICLES];
  size_t nbreakables, next_particle;
  uint32_t rng;
  uint8_t gas_ticks;
};

void swat3_physics_fx_reset(struct swat3_physics_fx *pfx);
void swat3_physics_fx_collect_glass(struct swat3_physics_fx *pfx,
                                   const struct swat3_scn *scn);
void swat3_physics_fx_step(struct swat3_physics_fx *pfx, const struct swat3_sim *sim);
void swat3_physics_fx_spawn_ragdoll(struct swat3_physics_fx *pfx, int npc_idx,
                                   struct swat3_vec3 foot_pos, float yaw_rad,
                                   struct swat3_vec3 impulse_dir, float impulse_mag,
                                   float floor_y);
struct swat3_ragdoll *swat3_physics_fx_find_ragdoll(struct swat3_physics_fx *pfx, int npc_idx);
/* Damage the first intact panel on the segment. Return 1 when it shatters. */
int swat3_physics_fx_bullet_glass(struct swat3_physics_fx *pfx, struct swat3_vec3 start,
                                 struct swat3_vec3 end, float damage);
void swat3_physics_fx_blast_glass(struct swat3_physics_fx *pfx, struct swat3_vec3 center,
                                 float radius);
void swat3_physics_fx_apply_submodels(const struct swat3_physics_fx *pfx,
                                      struct swat3_submodel_xfm *sub_xfms, size_t nxfms);

void swat3_physics_fx_emit_cs_gas(struct swat3_physics_fx *pfx, struct swat3_vec3 pos,
                                 size_t count);
void swat3_physics_fx_emit_smoke(struct swat3_physics_fx *pfx, struct swat3_vec3 pos,
                                float radius, size_t count);
void swat3_physics_fx_emit_sparks(struct swat3_physics_fx *pfx, struct swat3_vec3 pos,
                                 struct swat3_vec3 dir, size_t count);
void swat3_physics_fx_emit_muzzle_smoke(struct swat3_physics_fx *pfx, struct swat3_vec3 pos,
                                       struct swat3_vec3 dir);
void swat3_physics_fx_emit_glass_shards(struct swat3_physics_fx *pfx, struct swat3_vec3 pos,
                                       struct swat3_vec3 dir, size_t count);

#endif
