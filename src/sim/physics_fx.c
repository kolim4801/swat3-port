/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/physics_fx.h"
#include "sim/sim.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <strings.h>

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

void swat3_physics_fx_init(struct swat3_physics_fx *pfx)
{
  if (!pfx)
    return;
  *pfx = (struct swat3_physics_fx){0};
  pfx->rng = UINT32_C(0x9e3779b9);
}

void swat3_physics_fx_destroy(struct swat3_physics_fx *pfx)
{
  if (!pfx)
    return;
  free(pfx->props);
  swat3_physics_fx_init(pfx);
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

static int segment_box(vec3 start, vec3 delta, vec3 bmin, vec3 bmax, float *entry)
{
  const float origin[] = {start.x, start.y, start.z};
  const float direction[] = {delta.x, delta.y, delta.z};
  const float lower[] = {bmin.x, bmin.y, bmin.z};
  const float upper[] = {bmax.x, bmax.y, bmax.z};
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
  if (!pfx || !(damage > 0.f))
    return 0;

  vec3 delta = sub(end, start);
  struct swat3_breakable *hit = NULL;
  float best = 2.f;
  for (size_t i = 0; i < pfx->nbreakables && i < SWAT3_MAX_BREAKABLES; ++i) {
    struct swat3_breakable *panel = &pfx->breakables[i];
    float entry;
    if (!panel->shattered &&
        segment_box(start, delta, panel->bmin, panel->bmax, &entry) && entry < best) {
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
  if (!pfx || !(radius >= 0.f))
    return;
  for (size_t i = 0; i < pfx->nbreakables && i < SWAT3_MAX_BREAKABLES; ++i) {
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

static int finite_vec(vec3 v)
{
  return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static int parse_prop_vec(const char *s, vec3 *out)
{
  if (!s)
    return 0;
  float values[3];
  for (size_t i = 0; i < 3; ++i) {
    char *end;
    values[i] = strtof(s, &end);
    if (end == s || !isfinite(values[i]) || (i < 2 && !isspace((unsigned char)*end)))
      return 0;
    s = end;
  }
  while (isspace((unsigned char)*s))
    ++s;
  if (*s)
    return 0;
  *out = (vec3){values[0], values[1], values[2]};
  return 1;
}

static float wrap_rad(double rad)
{
  return (float)remainder(rad, 6.28318530717958647692);
}

static void normalize_prop_quat(float *x, float *y, float *z, float *w)
{
  float len2 = *x * *x + *y * *y + *z * *z + *w * *w;
  if (!(len2 > 1e-12f)) {
    *x = *y = *z = 0.f;
    *w = 1.f;
    return;
  }
  float inv_len = 1.f / sqrtf(len2);
  *x *= inv_len;
  *y *= inv_len;
  *z *= inv_len;
  *w *= inv_len;
}

static void prop_extents(vec3 extents, vec3 rx, vec3 ry, vec3 rz,
                         vec3 *out_ext, float *out_radius);

void swat3_physics_fx_collect_props(struct swat3_physics_fx *pfx, const struct swat3_scn *scn)
{
  if (!pfx)
    return;
  pfx->nprops = 0;
  if (!scn || !scn->entities)
    return;

  static const struct swat3_karma_prop defaults[] = {
    [SWAT3_KARMA_GLASS] = {
      .half_extents = {2.5f, 5.5f, 2.5f}, .mass = 0.6f, .hp = 8.f
    },
    [SWAT3_KARMA_ELECTRONICS] = {
      .half_extents = {7.5f, 7.5f, 7.5f}, .mass = 3.5f, .hp = 25.f
    },
    [SWAT3_KARMA_BOX] = {
      .half_extents = {8.f, 6.f, 8.f}, .mass = 1.8f, .hp = 35.f
    }
  };
  const double deg_to_rad = 3.14159265358979323846 / 180.0;
  for (uint32_t i = 0; i < scn->nentities; ++i) {
    const struct swat3_scn_entity *ent = &scn->entities[i];
    if (!ent->kv)
      continue;
    const char *classname = swat3_scn_ent_get(ent, "classname");
    vec3 pos;
    if (!classname || strcasecmp(classname, "karma_prop") ||
        !parse_prop_vec(swat3_scn_ent_get(ent, "origin"), &pos) ||
        fabsf(pos.x) > 1e5f || fabsf(pos.y) > 1e5f || fabsf(pos.z) > 1e5f)
      continue;

    const char *name = swat3_scn_ent_get(ent, "kind");
    enum swat3_karma_kind kind = SWAT3_KARMA_BOX;
    if (name && !strcasecmp(name, "glass"))
      kind = SWAT3_KARMA_GLASS;
    else if (name && !strcasecmp(name, "electronics"))
      kind = SWAT3_KARMA_ELECTRONICS;

    if (pfx->nprops == pfx->cap_props) {
      const size_t max_props = SIZE_MAX / sizeof *pfx->props;
      if (pfx->cap_props == max_props)
        break;
      size_t cap = pfx->cap_props > max_props / 2 ? max_props : pfx->cap_props * 2;
      if (cap == 0)
        cap = max_props < 16 ? max_props : 16;
      struct swat3_karma_prop *props = realloc(pfx->props, cap * sizeof *props);
      if (!props)
        break;
      pfx->props = props;
      pfx->cap_props = cap;
    }
    struct swat3_karma_prop *p = &pfx->props[pfx->nprops++];
    *p = defaults[kind];
    p->kind = kind;
    p->pos = pos;
    p->render_prev_pos = pos;
    /* Match SWAT 4 KActor bWakeOnLevelStart=false: rest at authored table/bar pose until disturbed. */
    p->active = p->asleep = 1;
    vec3 prop_scale;
    if (parse_prop_vec(swat3_scn_ent_get(ent, "scale"), &prop_scale) &&
        prop_scale.x > 0.f && prop_scale.y > 0.f && prop_scale.z > 0.f) {
      prop_scale.x = fmaxf(0.25f, fminf(4.0f, prop_scale.x));
      prop_scale.y = fmaxf(0.25f, fminf(4.0f, prop_scale.y));
      prop_scale.z = fmaxf(0.25f, fminf(4.0f, prop_scale.z));
      p->half_extents.x *= prop_scale.x;
      p->half_extents.y *= prop_scale.y;
      p->half_extents.z *= prop_scale.z;
      p->mass = fmaxf(0.2f, fminf(20.f, p->mass * prop_scale.x * prop_scale.y * prop_scale.z));
    }
    p->qw = 1.f;
    vec3 angles;
    if (parse_prop_vec(swat3_scn_ent_get(ent, "angles"), &angles)) {
      float pitch = 0.5f * wrap_rad((double)angles.x * deg_to_rad);
      float yaw = 0.5f * wrap_rad((double)angles.y * deg_to_rad);
      float roll = 0.5f * wrap_rad((double)angles.z * deg_to_rad);
      float cp = cosf(pitch), sp = sinf(pitch);
      float cy = cosf(yaw), sy = sinf(yaw);
      float cr = cosf(roll), sr = sinf(roll);
      p->qx = cy * sp * cr + sy * cp * sr;
      p->qy = sy * cp * cr - cy * sp * sr;
      p->qz = cy * cp * sr - sy * sp * cr;
      p->qw = cy * cp * cr + sy * sp * sr;
      normalize_prop_quat(&p->qx, &p->qy, &p->qz, &p->qw);
    }
    vec3 rx, ry, rz;
    vec3 init_ext;
    swat3_karma_prop_basis(p, &rx, &ry, &rz);
    prop_extents(p->half_extents, rx, ry, rz, &init_ext, NULL);
    p->floor_y = pos.y - init_ext.y;
  }
}

static float clamp_spin(float speed)
{
  return fmaxf(-12.f, fminf(12.f, speed));
}

static void wake_prop(struct swat3_karma_prop *p)
{
  p->asleep = 0;
  p->quiet_ticks = 0;
}

static void apply_prop_damage(struct swat3_physics_fx *pfx, struct swat3_karma_prop *p,
                              vec3 hit_pos, vec3 impulse_dir, float damage)
{
  if (p->broken)
    return;
  p->hp -= damage;
  if (p->hp > 0.f)
    return;
  p->hp = 0.f;
  p->broken = 1;
  if (p->kind == SWAT3_KARMA_GLASS) {
    p->active = 0;
    swat3_physics_fx_emit_glass_shards(pfx, hit_pos, impulse_dir, 12);
  } else if (p->kind == SWAT3_KARMA_ELECTRONICS) {
    swat3_physics_fx_emit_sparks(pfx, hit_pos, scale(unit(impulse_dir), -1.f), 8);
    swat3_physics_fx_emit_smoke(pfx, hit_pos, 12.f, 3);
  } else {
    p->active = 0;
    swat3_physics_fx_emit_smoke(pfx, hit_pos, 10.f, 4);
  }
}

void swat3_karma_prop_basis(const struct swat3_karma_prop *p, vec3 *rx, vec3 *ry, vec3 *rz)
{
  float x = p->qx, y = p->qy, z = p->qz, w = p->qw;
  *rx = (vec3){1.f - 2.f * (y * y + z * z), 2.f * (x * y + w * z), 2.f * (x * z - w * y)};
  *ry = (vec3){2.f * (x * y - w * z), 1.f - 2.f * (x * x + z * z), 2.f * (y * z + w * x)};
  *rz = (vec3){2.f * (x * z + w * y), 2.f * (y * z - w * x), 1.f - 2.f * (x * x + y * y)};
}

static void prop_extents(vec3 extents, vec3 rx, vec3 ry, vec3 rz,
                         vec3 *out_ext, float *out_radius)
{
  *out_ext = (vec3){
    fabsf(rx.x) * extents.x + fabsf(ry.x) * extents.y + fabsf(rz.x) * extents.z,
    fabsf(rx.y) * extents.x + fabsf(ry.y) * extents.y + fabsf(rz.y) * extents.z,
    fabsf(rx.z) * extents.x + fabsf(ry.z) * extents.y + fabsf(rz.z) * extents.z
  };
  if (out_radius)
    *out_radius = hypotf(out_ext->x, out_ext->z);
}

uint32_t swat3_physics_fx_next_pellet_id(struct swat3_physics_fx *pfx)
{
  if (!pfx)
    return 0u;
  const uint32_t auto_base = UINT32_C(0x80000000);
  if (pfx->next_pellet_id < auto_base || ++pfx->next_pellet_id == 0u) {
    if (pfx->next_pellet_id == 0u) {
      for (size_t i = 0; i < pfx->nprops; ++i)
        if (pfx->props[i].last_hit_pellet >= auto_base)
          pfx->props[i].last_hit_pellet = 0u;
    }
    pfx->next_pellet_id = auto_base + 1u;
  }
  return pfx->next_pellet_id;
}

int swat3_physics_fx_bullet_prop(struct swat3_physics_fx *pfx, vec3 start, vec3 end,
                                float damage, uint32_t pellet_id)
{
  if (!pfx || !finite_vec(start) || !finite_vec(end) || !isfinite(damage) || damage < 0.f)
    return 0;
  vec3 delta = sub(end, start);
  double length = hypot(hypot(delta.x, delta.y), delta.z);
  if (!(length > 1e-6))
    return 0;
  if (!finite_vec(delta))
    return 0;

  uint32_t auto_id = 0u;
  if (pellet_id == 0u) {
    if (++pfx->next_auto_pellet_id == 0u) {
      for (size_t i = 0; i < pfx->nprops; ++i)
        pfx->props[i].last_hit_auto = 0u;
      pfx->next_auto_pellet_id = 1u;
    }
    auto_id = pfx->next_auto_pellet_id;
  }
  vec3 dir = {delta.x / length, delta.y / length, delta.z / length};
  float cur_dmg = damage;
  int applied = 0;
  while (cur_dmg >= 0.5f) {
    struct swat3_karma_prop *p = NULL;
    float best_entry = INFINITY;
    for (size_t i = 0; i < pfx->nprops; ++i) {
      struct swat3_karma_prop *candidate = &pfx->props[i];
      if (!candidate->active || (pellet_id != 0u ? candidate->last_hit_pellet == pellet_id
                                                    : candidate->last_hit_auto == auto_id))
        continue;
      vec3 rx, ry, rz;
      swat3_karma_prop_basis(candidate, &rx, &ry, &rz);
      vec3 rel = sub(start, candidate->pos);
      vec3 local_start = {dot(rel, rx), dot(rel, ry), dot(rel, rz)};
      vec3 local_delta = {dot(delta, rx), dot(delta, ry), dot(delta, rz)};
      float entry;
      if (segment_box(local_start, local_delta, scale(candidate->half_extents, -1.f),
                      candidate->half_extents, &entry) && entry < best_entry) {
        p = candidate;
        best_entry = entry;
      }
    }
    if (!p)
      break;
    if (pellet_id != 0u)
      p->last_hit_pellet = pellet_id;
    else
      p->last_hit_auto = auto_id;
    vec3 hit_pos = add(start, scale(delta, best_entry));
    wake_prop(p);
    float mass = fmaxf(0.4f, p->mass);
    float dmg_scale = fminf(1.f, cur_dmg / 10.f);
    float impulse = fminf(260.f, (40.f * dmg_scale + cur_dmg * 4.5f) / mass);
    p->vel = add(p->vel, scale(dir, impulse));
    p->vel.y += 35.f * dmg_scale / mass;

    vec3 offset = sub(hit_pos, p->pos);
    vec3 torque = {offset.y * dir.z - offset.z * dir.y,
                   offset.z * dir.x - offset.x * dir.z,
                   offset.x * dir.y - offset.y * dir.x};
    p->ang_vel.x = clamp_spin(p->ang_vel.x + torque.x);
    p->ang_vel.y = clamp_spin(p->ang_vel.y + torque.y);
    p->ang_vel.z = clamp_spin(p->ang_vel.z + torque.z);
    apply_prop_damage(pfx, p, hit_pos, dir, cur_dmg);
    cur_dmg *= 0.72f;
    ++applied;
  }
  return applied;
}

void swat3_physics_fx_blast_props(struct swat3_physics_fx *pfx, const struct swat3_sim *sim,
                                 vec3 center, float radius)
{
  if (!pfx || !finite_vec(center) || !isfinite(radius) || radius <= 0.f)
    return;
  for (size_t i = 0; i < pfx->nprops; ++i) {
    struct swat3_karma_prop *p = &pfx->props[i];
    if (!p->active)
      continue;
    vec3 offset = sub(p->pos, center);
    double dist = hypot(hypot(offset.x, offset.y), offset.z);
    if (dist >= radius || (sim && swat3_sim_segment_blocked_by_wall(sim, center, p->pos)))
      continue;

    float falloff = 1.f - (float)(dist / radius);
    float mass = fmaxf(0.4f, p->mass);
    float impulse = (160.f * falloff) / mass;
    vec3 dir = dist > 0.0
      ? (vec3){offset.x / dist, offset.y / dist, offset.z / dist} : (vec3){0};
    wake_prop(p);
    p->vel = add(p->vel, scale(dir, impulse));
    p->vel.y += impulse;
    p->ang_vel.x = clamp_spin(p->ang_vel.x - dir.z * 6.f * falloff);
    p->ang_vel.y = clamp_spin(p->ang_vel.y + 3.f * falloff);
    p->ang_vel.z = clamp_spin(p->ang_vel.z + dir.x * 6.f * falloff);
    apply_prop_damage(pfx, p, p->pos, dir, 50.f * falloff);
  }
}

void swat3_physics_fx_bump_props(struct swat3_physics_fx *pfx, const struct swat3_sim *sim,
                                vec3 actor_pos, vec3 actor_vel)
{
  if (!pfx || !finite_vec(actor_pos) || !finite_vec(actor_vel) ||
      actor_vel.x * actor_vel.x + actor_vel.z * actor_vel.z <= 16.f)
    return;
  vec3 prev_pos = {actor_pos.x - actor_vel.x * dt, actor_pos.y - actor_vel.y * dt,
                   actor_pos.z - actor_vel.z * dt};
  vec3 step = {actor_pos.x - prev_pos.x, 0.f, actor_pos.z - prev_pos.z};
  float step_sq = dot(step, step);
  for (size_t i = 0; i < pfx->nprops; ++i) {
    struct swat3_karma_prop *p = &pfx->props[i];
    if (!p->active)
      continue;
    float radius;
    vec3 rx, ry, rz, ext;
    swat3_karma_prop_basis(p, &rx, &ry, &rz);
    prop_extents(p->half_extents, rx, ry, rz, &ext, &radius);
    if (p->pos.y + ext.y < actor_pos.y - 4.f || p->pos.y - ext.y > actor_pos.y + 68.f)
      continue;
    vec3 from_prev = {p->pos.x - prev_pos.x, 0.f, p->pos.z - prev_pos.z};
    if (actor_vel.x * from_prev.x + actor_vel.z * from_prev.z <= 0.f)
      continue;
    float t = step_sq > 0.f ? fmaxf(0.f, fminf(1.f, dot(from_prev, step) / step_sq)) : 0.f;
    vec3 closest = add(prev_pos, scale(step, t));
    vec3 offset = {p->pos.x - closest.x, 0.f, p->pos.z - closest.z};
    float reach = 18.f + radius;
    if (dot(offset, offset) >= reach * reach)
      continue;
    vec3 actor_pt = {closest.x, fmaxf(actor_pos.y, fminf(p->pos.y, actor_pos.y + 64.f)),
                     closest.z};
    vec3 rel = sub(actor_pt, p->pos);
    float lx = dot(rel, rx), ly = dot(rel, ry), lz = dot(rel, rz);
    float dx = fmaxf(0.f, fabsf(lx) - p->half_extents.x);
    float dy = fmaxf(0.f, fabsf(ly) - p->half_extents.y);
    float dz = fmaxf(0.f, fabsf(lz) - p->half_extents.z);
    if (dx * dx + dy * dy + dz * dz >= 18.f * 18.f)
      continue;
    vec3 actor_at_prop_height = {actor_pos.x, p->pos.y, actor_pos.z};
    if (sim && swat3_sim_segment_blocked_by_wall(sim, actor_at_prop_height, p->pos))
      continue;

    vec3 outward = unit(offset);
    float mass = fmaxf(0.5f, p->mass);
    vec3 vel = add(p->vel, add(scale(actor_vel, 0.45f / mass), scale(outward, 8.f / mass)));
    if (!finite_vec(vel))
      continue;
    wake_prop(p);
    p->vel = vel;
    p->ang_vel.y = clamp_spin(p->ang_vel.y + 2.f / mass);
    p->ang_vel.z = clamp_spin(p->ang_vel.z + outward.x * 3.f / mass);
  }
}

static int prop_wall_blocked(const struct swat3_sim *sim, vec3 from, vec3 to,
                             struct swat3_obb obb)
{
  if (!sim)
    return 0;
  return swat3_sim_obb_blocked_by_world(sim, from, to, obb);
}

static void step_karma_prop(struct swat3_physics_fx *pfx, struct swat3_karma_prop *p,
                            const struct swat3_sim *sim)
{
  if (!p->active || p->asleep)
    return;

  p->vel.y -= 380.f * dt;
  p->vel = scale(p->vel, 0.985f);
  double speed_sq = (double)p->vel.x * p->vel.x + (double)p->vel.y * p->vel.y +
                    (double)p->vel.z * p->vel.z;
  if (speed_sq > 800.0 * 800.0)
    p->vel = scale(p->vel, (float)(800.0 / sqrt(speed_sq)));
  vec3 next = add(p->pos, scale(p->vel, dt));

  p->ang_vel.x = clamp_spin(p->ang_vel.x);
  p->ang_vel.y = clamp_spin(p->ang_vel.y);
  p->ang_vel.z = clamp_spin(p->ang_vel.z);
  float x = p->qx, y = p->qy, z = p->qz, w = p->qw;
  const float q0[4] = {x, y, z, w};
  float wx = p->ang_vel.x, wy = p->ang_vel.y, wz = p->ang_vel.z;
  float half_dt = 0.5f * dt;
  struct swat3_karma_prop candidate = {
    .qx = x + half_dt * (wx * w + wy * z - wz * y),
    .qy = y + half_dt * (wy * w + wz * x - wx * z),
    .qz = z + half_dt * (wz * w + wx * y - wy * x),
    .qw = w - half_dt * (wx * x + wy * y + wz * z)
  };
  normalize_prop_quat(&candidate.qx, &candidate.qy, &candidate.qz, &candidate.qw);
  vec3 prev_rx, prev_ry, prev_rz;
  swat3_karma_prop_basis(p, &prev_rx, &prev_ry, &prev_rz);
  vec3 he = p->half_extents;
  const struct swat3_obb prev_obb = {prev_rx, prev_ry, prev_rz, he};
  vec3 prev_ext, new_ext;
  prop_extents(he, prev_rx, prev_ry, prev_rz, &prev_ext, NULL);
  float prev_half_h = prev_ext.y;
  vec3 rx, ry, rz;
  swat3_karma_prop_basis(&candidate, &rx, &ry, &rz);
  prop_extents(he, rx, ry, rz, &new_ext, NULL);
  const float qdot = x * candidate.qx + y * candidate.qy +
                     z * candidate.qz + w * candidate.qw;
  const float sign = qdot < 0.f ? -1.f : 1.f;
  struct swat3_karma_prop midpoint = {
    .qx = x + sign * candidate.qx,
    .qy = y + sign * candidate.qy,
    .qz = z + sign * candidate.qz,
    .qw = w + sign * candidate.qw
  };
  normalize_prop_quat(&midpoint.qx, &midpoint.qy, &midpoint.qz, &midpoint.qw);
  vec3 mid_rx, mid_ry, mid_rz;
  swat3_karma_prop_basis(&midpoint, &mid_rx, &mid_ry, &mid_rz);
  const float dtheta = sqrtf(dot(p->ang_vel, p->ang_vel)) * dt;
  const float box_r = sqrtf(dot(he, he));
  const float arc_pad = box_r * 2.f * sinf(0.25f * fminf(dtheta, 3.14159265f));
  const struct swat3_obb rot_obb = {
    mid_rx, mid_ry, mid_rz, {he.x + arc_pad, he.y + arc_pad, he.z + arc_pad}
  };
  struct swat3_obb active_obb = {rx, ry, rz, he};
  vec3 ext = new_ext;
  int rot_blocked = 0;
  if (prop_wall_blocked(sim, p->pos, p->pos, rot_obb)) {
    rot_blocked = 1;
    active_obb = prev_obb;
    ext = prev_ext;
    p->ang_vel = scale(p->ang_vel, -0.35f);
  } else {
    p->qx = candidate.qx;
    p->qy = candidate.qy;
    p->qz = candidate.qz;
    p->qw = candidate.qw;
  }
  const struct swat3_obb sweep_obb = rot_blocked ? prev_obb : rot_obb;
  const float q1[4] = {p->qx, p->qy, p->qz, p->qw};
  const struct swat3_obb_sweep sweep = {
    {q0[0], q0[1], q0[2], q0[3]}, {q1[0], q1[1], q1[2], q1[3]}, he
  };
  const float sweep_pad = rot_blocked ? 0.f : arc_pad;
  float half_h = ext.y;
  if (sim && next.y != p->pos.y &&
      prop_wall_blocked(sim, p->pos, (vec3){p->pos.x, next.y, p->pos.z}, sweep_obb)) {
    float lo = p->pos.y, hi = next.y;
    for (int i = 0; i < 5; ++i) {
      float mid = lo + 0.5f * (hi - lo);
      if (prop_wall_blocked(sim, p->pos, (vec3){p->pos.x, mid, p->pos.z}, sweep_obb))
        hi = mid;
      else
        lo = mid;
    }
    next.y = lo;
    p->vel.y = (p->vel.y < -35.f || p->vel.y > 0.f) ? -p->vel.y * 0.35f : 0.f;
  }
  if (prop_wall_blocked(sim, p->pos, next, sweep_obb)) {
    vec3 slide_x = {next.x, next.y, p->pos.z};
    vec3 slide_z = {p->pos.x, next.y, next.z};
    int blocked_x = prop_wall_blocked(sim, p->pos, slide_x, sweep_obb);
    int blocked_z = prop_wall_blocked(sim, p->pos, slide_z, sweep_obb);
    if (!blocked_x && !blocked_z)
      blocked_z = 1; /* Prefer X when either slide avoids the diagonal hit. */
    if (blocked_x) {
      next.x = p->pos.x;
      p->ang_vel.z += p->vel.x * 0.035f;
      p->vel.x *= -0.35f;
    }
    if (blocked_z) {
      next.z = p->pos.z;
      p->ang_vel.x -= p->vel.z * 0.035f;
      p->vel.z *= -0.35f;
    }
    if (prop_wall_blocked(sim, p->pos, next, sweep_obb)) {
      next = p->pos;
      p->vel = scale(p->vel, -0.35f);
    }
  }

  float cand_y = p->floor_y;
  float support_y = cand_y + half_h;
  float land_t = 1.f;
  int has_floor = sim == NULL;
  if (sim) {
    if (next.x != p->pos.x || next.z != p->pos.z) {
      const float clear_bottom = fmaxf(p->pos.y - prev_half_h, next.y - half_h);
      const float clear_top = fmaxf(p->pos.y + prev_half_h, next.y + half_h);
      float step_y;
      if (swat3_sim_obb_find_floor_y(sim, p->pos, next, sweep, prev_half_h,
                                    sweep_pad, clear_bottom + 2.f, clear_top, &step_y, NULL)) {
        next.x = p->pos.x;
        next.z = p->pos.z;
        p->vel.x *= -0.35f;
        p->vel.z *= -0.35f;
      }
    }

    const float min_he = fminf(he.x, fminf(he.y, he.z));
    const float ref_bottom = (rot_blocked || dtheta <= 1e-4f)
      ? fmaxf(p->pos.y - prev_half_h, next.y - half_h)
      : fmaxf(p->pos.y, next.y) - min_he;
    if (swat3_sim_obb_find_floor_y(sim, p->pos, next, sweep, prev_half_h,
                                  sweep_pad, -1e9f, ref_bottom + 2.f, &cand_y, &land_t)) {
      support_y = cand_y + half_h;
      has_floor = 1;
    }
  }
  float void_y = (sim && sim->scn.nverts > 0 && isfinite(sim->scn.bmin.y))
                 ? sim->scn.bmin.y - 1024.f : -101024.f;
  if (!has_floor && next.y < void_y) {
    p->active = 0;
    return;
  }
  if (has_floor && (land_t < 1.f || next.y <= support_y)) {
    if (land_t < 1.f) {
      next.x = p->pos.x + (next.x - p->pos.x) * land_t;
      next.z = p->pos.z + (next.z - p->pos.z) * land_t;
      const float land_sign = rot_blocked ? 1.f : sign;
      p->qx = q0[0] + (land_sign * q1[0] - q0[0]) * land_t;
      p->qy = q0[1] + (land_sign * q1[1] - q0[1]) * land_t;
      p->qz = q0[2] + (land_sign * q1[2] - q0[2]) * land_t;
      p->qw = q0[3] + (land_sign * q1[3] - q0[3]) * land_t;
      normalize_prop_quat(&p->qx, &p->qy, &p->qz, &p->qw);
      swat3_karma_prop_basis(p, &rx, &ry, &rz);
      active_obb = (struct swat3_obb){rx, ry, rz, he};
      prop_extents(he, rx, ry, rz, &ext, NULL);
      half_h = ext.y;
      support_y = cand_y + half_h;
    }
    if (p->kind == SWAT3_KARMA_GLASS && !p->broken && p->vel.y < -220.f) {
      p->broken = 1;
      p->active = 0;
      swat3_physics_fx_emit_glass_shards(pfx, next, p->vel, 10);
      return;
    }
    float target_y = support_y;
    const vec3 landing_pos = {next.x, target_y, next.z};
    if (sim && (land_t < 1.f || target_y > next.y) &&
        prop_wall_blocked(sim, landing_pos, landing_pos, active_obb)) {
      p->qx = x;
      p->qy = y;
      p->qz = z;
      p->qw = w;
      p->ang_vel = (vec3){0};
      p->vel = (vec3){0};
      next = p->pos;
      target_y = p->pos.y;
      half_h = prev_half_h;
      support_y = p->pos.y;
    }
    next.y = target_y;
    p->floor_y = support_y - half_h;
    p->vel.y = p->vel.y < -35.f ? -p->vel.y * 0.32f :
               (p->vel.y > 0.f ? p->vel.y * 0.5f : 0.f);
    p->vel.x *= 0.78f;
    p->vel.z *= 0.78f;
    p->ang_vel = scale(p->ang_vel, 0.72f);
  }

  p->pos = next;

  float spin_sq = dot(p->ang_vel, p->ang_vel);
  if (has_floor && dot(p->vel, p->vel) < 4.f && spin_sq < 0.05f &&
      p->pos.y <= support_y + 0.5f) {
    if (++p->quiet_ticks >= 6) {
      p->asleep = 1;
      p->vel = (vec3){0};
      p->ang_vel = (vec3){0};
    }
  } else {
    p->quiet_ticks = 0;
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
  particle.render_prev_pos = particle.pos;
  particle.max_ticks = particle.ttl_ticks;
  particle.rot_rad = random01(pfx) * 6.2831853f;
  particle.rot_vel = (2.f * random01(pfx) - 1.f) * 4.f;
  size_t slot = pfx->next_particle;
  if (!pfx->particles[slot].active) {
    /* Step in slot order so each particle gets the same RNG draws as before. */
    size_t i = pfx->nactive_particles++;
    while (i > 0 && pfx->active_particle_slots[i - 1] > slot) {
      pfx->active_particle_slots[i] = pfx->active_particle_slots[i - 1];
      --i;
    }
    pfx->active_particle_slots[i] = (uint16_t)slot;
  }
  pfx->particles[slot] = particle;
  pfx->next_particle = (slot + 1) % SWAT3_MAX_PARTICLES;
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
      .r = 0.55f, .g = 0.55f, .b = 0.55f, .alpha = 0.36f, .ttl_ticks = 75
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
    .vel = add(add(scale(unit(dir), 24.f), (vec3){0.f, 5.f, 0.f}),
               scale(random_offset(pfx), 4.f)),
    .size = 1.15f, .grow_rate = 5.5f,
    .r = 0.78f, .g = 0.78f, .b = 0.78f, .alpha = 0.24f, .ttl_ticks = 22
  });
  emit_particle(pfx, (struct swat3_particle){
    .kind = SWAT3_PARTICLE_MUZZLE_SMOKE, .pos = pos,
    .vel = add(add(scale(unit(dir), 8.f), (vec3){0.f, 9.f, 0.f}),
               scale(random_offset(pfx), 3.f)),
    .size = 0.85f, .grow_rate = 4.0f,
    .r = 0.80f, .g = 0.80f, .b = 0.80f, .alpha = 0.18f, .ttl_ticks = 32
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
  } else if (p->kind == SWAT3_PARTICLE_MUZZLE_SMOKE) {
    vec3 turbulence = scale(random_offset(pfx), 10.f);
    turbulence.y += 10.f;
    p->vel = add(scale(p->vel, 0.92f), scale(turbulence, dt));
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
  p->render_prev_pos = p->pos;
  p->pos = next;
  p->size += p->grow_rate * dt;
  p->rot_rad += p->rot_vel * dt;
}

void swat3_physics_fx_step(struct swat3_physics_fx *pfx, const struct swat3_sim *sim)
{
  if (!pfx)
    return;
  for (size_t i = 0; i < pfx->nprops; ++i) {
    pfx->props[i].render_prev_pos = pfx->props[i].pos;
    step_karma_prop(pfx, &pfx->props[i], sim);
  }

  for (size_t i = 0; i < SWAT3_MAX_RAGDOLLS; ++i)
    if (pfx->ragdolls[i].active)
      step_ragdoll(&pfx->ragdolls[i], sim);

  size_t live = 0;
  for (size_t i = 0; i < pfx->nactive_particles; ++i) {
    uint16_t slot = pfx->active_particle_slots[i];
    struct swat3_particle *particle = &pfx->particles[slot];
    step_particle(pfx, particle, sim);
    if (particle->active)
      pfx->active_particle_slots[live++] = slot;
  }
  pfx->nactive_particles = live;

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
