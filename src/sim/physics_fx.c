/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/physics_fx.h"
#include "sim/sim.h"

#include <math.h>

typedef struct swat3_vec3 vec3;
static const float dt = 1.f / 30.f;

static vec3 add(vec3 a, vec3 b)
{
  return (vec3){a.x + b.x, a.y + b.y, a.z + b.z};
}

static vec3 sub(vec3 a, vec3 b)
{
  return (vec3){a.x - b.x, a.y - b.y, a.z - b.z};
}

static vec3 scale(vec3 a, float s)
{
  return (vec3){a.x * s, a.y * s, a.z * s};
}

static float dot(vec3 a, vec3 b)
{
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

static vec3 unit(vec3 v)
{
  float length = sqrtf(dot(v, v));
  return length > 0.0001f ? scale(v, 1.f / length) : (vec3){0};
}

static float random01(struct swat3_physics_fx *pfx)
{
  pfx->rng = pfx->rng * UINT32_C(1664525) + UINT32_C(1013904223);
  return (float)(pfx->rng >> 8) * (1.f / 16777216.f);
}

static vec3 random_offset(struct swat3_physics_fx *pfx)
{
  float x = random01(pfx);
  float y = random01(pfx);
  float z = random01(pfx);
  return (vec3){2.f * x - 1.f, 2.f * y - 1.f, 2.f * z - 1.f};
}

void swat3_physics_fx_reset(struct swat3_physics_fx *pfx)
{
  *pfx = (struct swat3_physics_fx){0};
  pfx->rng = UINT32_C(0x9e3779b9);
}

struct swat3_ragdoll *swat3_physics_fx_find_ragdoll(struct swat3_physics_fx *pfx, int npc_idx)
{
  for (size_t i = 0; i < SWAT3_MAX_RAGDOLLS; ++i)
    if (pfx->ragdolls[i].active && pfx->ragdolls[i].npc_idx == npc_idx)
      return &pfx->ragdolls[i];
  return NULL;
}

static void update_pose(struct swat3_ragdoll *body)
{
  vec3 up = sub(body->chest.pos, body->pelvis.pos);
  vec3 shoulders = sub(body->rhand.pos, body->lhand.pos);
  if (shoulders.x * shoulders.x + shoulders.z * shoulders.z > 1.f)
    body->yaw_rad = atan2f(-shoulders.x, shoulders.z);
  float c = cosf(body->yaw_rad), s = sinf(body->yaw_rad);
  float front = up.x * c + up.z * s;
  float side = -up.x * s + up.z * c;
  body->pitch_rad = atan2f(front, up.y);
  body->roll_rad = atan2f(side, hypotf(front, up.y));
  body->pelvis_pos = body->pelvis.pos;
  body->drop_y = fmaxf(0.f, body->standing_pelvis_y - body->pelvis.pos.y);
}

void swat3_physics_fx_spawn_ragdoll(struct swat3_physics_fx *pfx, int npc_idx,
                                   vec3 foot_pos, float yaw_rad, vec3 impulse_dir,
                                   float impulse_mag, float floor_y)
{
  struct swat3_ragdoll *body = swat3_physics_fx_find_ragdoll(pfx, npc_idx);
  if (!body) {
    body = &pfx->ragdolls[0];
    for (size_t i = 0; i < SWAT3_MAX_RAGDOLLS; ++i) {
      struct swat3_ragdoll *candidate = &pfx->ragdolls[i];
      if (!candidate->active) {
        body = candidate;
        break;
      }
      if (candidate->age_ticks > body->age_ticks)
        body = candidate;
    }
  }

  vec3 pelvis = add(foot_pos, (vec3){0, 34.f, 0});
  vec3 chest = add(foot_pos, (vec3){0, 52.f, 0});
  vec3 head = add(foot_pos, (vec3){0, 66.f, 0});
  const float reach = sqrtf(22.f * 22.f - 8.f * 8.f);
  vec3 side = {-sinf(yaw_rad) * reach, 0, cosf(yaw_rad) * reach};
  vec3 hand_height = add(chest, (vec3){0, -8.f, 0});
  vec3 left = sub(hand_height, side), right = add(hand_height, side);
  vec3 impulse = scale(impulse_dir, impulse_mag);
  /* Give an otherwise symmetric fall a slight backward tilt. */
  vec3 tip = impulse;
  if (hypotf(tip.x, tip.z) < 1.f)
    tip = add(tip, (vec3){-8.f * cosf(yaw_rad), 0, -8.f * sinf(yaw_rad)});
  *body = (struct swat3_ragdoll){
    .npc_idx = npc_idx, .active = 1, .floor_y = floor_y,
    .pelvis = {pelvis, pelvis}, .chest = {chest, sub(chest, scale(impulse, dt))},
    .head = {head, sub(head, scale(tip, dt))},
    .lhand = {left, left}, .rhand = {right, right},
    .yaw_rad = yaw_rad, .standing_pelvis_y = pelvis.y
  };
  update_pose(body);
}

static void constrain(struct swat3_verlet_particle *a, struct swat3_verlet_particle *b,
                      float length, int limit_only)
{
  vec3 delta = sub(b->pos, a->pos);
  float distance = sqrtf(dot(delta, delta));
  if (limit_only && distance <= length)
    return;
  vec3 correction = distance > 0.0001f
    ? scale(delta, 0.5f * (1.f - length / distance))
    : (vec3){0, -0.5f * length, 0};
  a->pos = add(a->pos, correction);
  b->pos = sub(b->pos, correction);
}

static void step_ragdoll(struct swat3_ragdoll *body, const struct swat3_sim *sim)
{
  if (body->age_ticks < UINT32_MAX)
    ++body->age_ticks;
  if (body->settled) {
    update_pose(body);
    return;
  }

  struct swat3_verlet_particle *points[] = {
    &body->pelvis, &body->chest, &body->head, &body->lhand, &body->rhand
  };
  vec3 old[5];
  float floor = body->floor_y + 4.f;
  for (size_t i = 0; i < 5; ++i) {
    struct swat3_verlet_particle *p = points[i];
    old[i] = p->pos;
    p->pos = add(p->pos, scale(sub(p->pos, p->prev_pos), 0.985f));
    p->pos.y -= 380.f * dt * dt;
  }

  for (int iteration = 0; iteration < 3; ++iteration) {
    constrain(&body->pelvis, &body->chest, 18.f, 0);
    constrain(&body->chest, &body->head, 14.f, 0);
    constrain(&body->chest, &body->lhand, 22.f, 0);
    constrain(&body->chest, &body->rhand, 22.f, 0);
    constrain(&body->pelvis, &body->head, 32.f, 1);
    for (size_t i = 0; i < 5; ++i) {
      struct swat3_verlet_particle *p = points[i];
      p->pos.y = fmaxf(floor, p->pos.y);
      if (sim && swat3_sim_segment_blocked_by_wall(sim, old[i], p->pos))
        p->pos = old[i];
      p->pos.y = fmaxf(floor, p->pos.y);
    }
  }

  float max_motion_sq = 0.f;
  for (size_t i = 0; i < 5; ++i) {
    struct swat3_verlet_particle *p = points[i];
    vec3 motion = sub(p->pos, old[i]);
    max_motion_sq = fmaxf(max_motion_sq, dot(motion, motion));
    if (p->pos.y <= floor) {
      motion = scale(motion, 0.55f);
      motion.y = fmaxf(0.f, motion.y);
    }
    p->prev_pos = sub(p->pos, motion);
  }
  if (max_motion_sq < 0.04f && body->pelvis.pos.y < floor + 8.f) {
    if (++body->quiet_ticks >= 8) {
      body->settled = 1;
      for (size_t i = 0; i < 5; ++i)
        points[i]->prev_pos = points[i]->pos;
    }
  } else {
    body->quiet_ticks = 0;
  }
  update_pose(body);
}

void swat3_physics_fx_collect_glass(struct swat3_physics_fx *pfx,
                                   const struct swat3_scn *scn)
{
  pfx->nbreakables = 0;
  if (!scn)
    return;

  for (uint32_t i = 0; i < scn->nsubmodels && pfx->nbreakables < SWAT3_MAX_BREAKABLES; ++i) {
    const struct swat3_scn_submodel *model = &scn->submodels[i];
    for (uint32_t j = 0; j < model->npolys; ++j) {
      if (swat3_ballistics_classify_texture(model->polys[j].tex_name, NULL) != SWAT3_MAT_GLASS)
        continue;
      pfx->breakables[pfx->nbreakables++] = (struct swat3_breakable){
        .submodel_idx = i, .bmin = model->bmin, .bmax = model->bmax, .hp = 20.f
      };
      break;
    }
  }
}

static int segment_box(vec3 start, vec3 delta, const struct swat3_breakable *panel,
                       float *entry)
{
  const float origin[] = {start.x, start.y, start.z};
  const float direction[] = {delta.x, delta.y, delta.z};
  const float lower[] = {panel->bmin.x, panel->bmin.y, panel->bmin.z};
  const float upper[] = {panel->bmax.x, panel->bmax.y, panel->bmax.z};
  float enter = 0.f, leave = 1.f;
  for (size_t i = 0; i < 3; ++i) {
    if (direction[i] == 0.f) {
      if (origin[i] < lower[i] || origin[i] > upper[i])
        return 0;
      continue;
    }
    float a = (lower[i] - origin[i]) / direction[i];
    float b = (upper[i] - origin[i]) / direction[i];
    enter = fmaxf(enter, fminf(a, b));
    leave = fminf(leave, fmaxf(a, b));
    if (enter > leave)
      return 0;
  }
  *entry = enter;
  return 1;
}

static void shatter(struct swat3_physics_fx *pfx, struct swat3_breakable *panel,
                    vec3 pos, vec3 dir)
{
  panel->hp = 0.f;
  panel->shattered = 1;
  swat3_physics_fx_emit_glass_shards(pfx, pos, dir, 14);
}

int swat3_physics_fx_bullet_glass(struct swat3_physics_fx *pfx, vec3 start,
                                 vec3 end, float damage)
{
  if (!(damage > 0.f))
    return 0;

  vec3 delta = sub(end, start);
  struct swat3_breakable *hit = NULL;
  float best = 2.f;
  for (size_t i = 0; i < pfx->nbreakables; ++i) {
    struct swat3_breakable *panel = &pfx->breakables[i];
    float entry;
    if (!panel->shattered && segment_box(start, delta, panel, &entry) && entry < best) {
      hit = panel;
      best = entry;
    }
  }
  if (!hit)
    return 0;
  hit->hp -= damage;
  if (hit->hp > 0.f)
    return 0;
  shatter(pfx, hit, add(start, scale(delta, best)), delta);
  return 1;
}

void swat3_physics_fx_blast_glass(struct swat3_physics_fx *pfx, vec3 center, float radius)
{
  if (!(radius >= 0.f))
    return;
  for (size_t i = 0; i < pfx->nbreakables; ++i) {
    struct swat3_breakable *panel = &pfx->breakables[i];
    if (panel->shattered)
      continue;
    vec3 nearest = {
      fminf(fmaxf(center.x, panel->bmin.x), panel->bmax.x),
      fminf(fmaxf(center.y, panel->bmin.y), panel->bmax.y),
      fminf(fmaxf(center.z, panel->bmin.z), panel->bmax.z)
    };
    vec3 delta = sub(nearest, center);
    if (dot(delta, delta) <= radius * radius)
      shatter(pfx, panel, nearest, delta);
  }
}

void swat3_physics_fx_apply_submodels(const struct swat3_physics_fx *pfx,
                                      struct swat3_submodel_xfm *sub_xfms, size_t nxfms)
{
  for (size_t i = 0; i < pfx->nbreakables; ++i) {
    const struct swat3_breakable *panel = &pfx->breakables[i];
    if (panel->shattered && panel->submodel_idx < nxfms)
      sub_xfms[panel->submodel_idx].hidden = 1;
  }
}

static void emit_particle(struct swat3_physics_fx *pfx, struct swat3_particle particle)
{
  particle.active = 1;
  particle.max_ticks = particle.ttl_ticks;
  particle.rot_rad = random01(pfx) * 6.2831853f;
  particle.rot_vel = (2.f * random01(pfx) - 1.f) * 4.f;
  pfx->particles[pfx->next_particle] = particle;
  pfx->next_particle = (pfx->next_particle + 1) % SWAT3_MAX_PARTICLES;
}

void swat3_physics_fx_emit_cs_gas(struct swat3_physics_fx *pfx, vec3 pos, size_t count)
{
  for (size_t i = 0; i < count; ++i) {
    vec3 drift = random_offset(pfx);
    emit_particle(pfx, (struct swat3_particle){
      .kind = SWAT3_PARTICLE_CS_GAS,
      .pos = add(pos, scale(drift, 6.f)),
      .vel = add(scale(drift, 12.f), (vec3){0.f, 8.f, 0.f}),
      .size = 10.f, .grow_rate = 16.f,
      .r = 0.83f, .g = 0.86f, .b = 0.78f, .alpha = 0.42f, .ttl_ticks = 90
    });
  }
}

void swat3_physics_fx_emit_smoke(struct swat3_physics_fx *pfx, vec3 pos,
                                float radius, size_t count)
{
  for (size_t i = 0; i < count; ++i) {
    vec3 drift = random_offset(pfx);
    emit_particle(pfx, (struct swat3_particle){
      .kind = SWAT3_PARTICLE_SMOKE,
      .pos = add(pos, scale(drift, fmaxf(0.f, radius) * 0.5f)),
      .vel = add(scale(drift, 10.f), (vec3){0.f, 12.f, 0.f}),
      .size = fmaxf(4.f, radius * 0.25f), .grow_rate = 20.f,
      .r = 0.55f, .g = 0.55f, .b = 0.55f, .alpha = 0.5f, .ttl_ticks = 75
    });
  }
}

void swat3_physics_fx_emit_sparks(struct swat3_physics_fx *pfx, vec3 pos,
                                 vec3 dir, size_t count)
{
  vec3 launch = scale(unit(dir), 95.f);
  for (size_t i = 0; i < count; ++i) {
    vec3 spread = random_offset(pfx);
    emit_particle(pfx, (struct swat3_particle){
      .kind = SWAT3_PARTICLE_SPARK, .pos = pos,
      .vel = add(launch, scale(spread, 65.f)),
      .size = 1.4f, .r = 1.f, .g = 0.68f, .b = 0.24f, .alpha = 1.f,
      .ttl_ticks = 18
    });
  }
}

void swat3_physics_fx_emit_muzzle_smoke(struct swat3_physics_fx *pfx, vec3 pos, vec3 dir)
{
  emit_particle(pfx, (struct swat3_particle){
    .kind = SWAT3_PARTICLE_MUZZLE_SMOKE, .pos = pos,
    .vel = add(scale(unit(dir), 38.f), (vec3){0.f, 7.f, 0.f}),
    .size = 3.f, .grow_rate = 14.f,
    .r = 0.72f, .g = 0.72f, .b = 0.72f, .alpha = 0.45f, .ttl_ticks = 22
  });
}

void swat3_physics_fx_emit_glass_shards(struct swat3_physics_fx *pfx, vec3 pos,
                                       vec3 dir, size_t count)
{
  vec3 launch = add(scale(unit(dir), 55.f), (vec3){0.f, 35.f, 0.f});
  for (size_t i = 0; i < count; ++i) {
    vec3 spread = random_offset(pfx);
    emit_particle(pfx, (struct swat3_particle){
      .kind = SWAT3_PARTICLE_GLASS, .pos = pos,
      .vel = add(launch, scale(spread, 75.f)),
      .size = 1.5f + random01(pfx) * 2.f,
      .r = 0.76f, .g = 0.88f, .b = 0.96f, .alpha = 0.86f, .ttl_ticks = 42
    });
  }
}

static void step_particle(struct swat3_physics_fx *pfx, struct swat3_particle *p,
                          const struct swat3_sim *sim)
{
  if (p->ttl_ticks == 0 || --p->ttl_ticks == 0) {
    p->active = 0;
    return;
  }

  if (p->kind == SWAT3_PARTICLE_SPARK || p->kind == SWAT3_PARTICLE_GLASS) {
    p->vel.y -= 380.f * dt;
  } else {
    vec3 turbulence = scale(random_offset(pfx), 18.f);
    turbulence.y += 8.f;
    p->vel = add(scale(p->vel, 0.97f), scale(turbulence, dt));
  }

  vec3 next = add(p->pos, scale(p->vel, dt));
  float floor_y;
  if (sim && swat3_sim_find_floor_y(sim, next.x, fmaxf(p->pos.y, next.y), next.z, &floor_y)
      && next.y < floor_y + 1.f) {
    next.y = floor_y + 1.f;
    p->vel.x *= 0.65f;
    p->vel.z *= 0.65f;
    if (p->vel.y < 0.f)
      p->vel.y *= -0.35f;
  }
  p->pos = next;
  p->size += p->grow_rate * dt;
  p->rot_rad += p->rot_vel * dt;
}

void swat3_physics_fx_step(struct swat3_physics_fx *pfx, const struct swat3_sim *sim)
{
  for (size_t i = 0; i < SWAT3_MAX_RAGDOLLS; ++i)
    if (pfx->ragdolls[i].active)
      step_ragdoll(&pfx->ragdolls[i], sim);

  for (size_t i = 0; i < SWAT3_MAX_PARTICLES; ++i)
    if (pfx->particles[i].active)
      step_particle(pfx, &pfx->particles[i], sim);

  if (sim && ++pfx->gas_ticks >= 6) {
    pfx->gas_ticks = 0;
    for (size_t i = 0; i < SWAT3_MAX_GAS_CLOUDS; ++i) {
      const struct swat3_gas_cloud *cloud = &sim->gas_clouds[i];
      if (!cloud->active || cloud->pad0[0])
        continue;
      vec3 offset = scale(random_offset(pfx), fmaxf(0.f, cloud->radius) * 0.35f);
      offset.y = 4.f + fabsf(offset.y) * 0.25f;
      swat3_physics_fx_emit_cs_gas(pfx, add(cloud->pos, offset), 2);
    }
  }
}
