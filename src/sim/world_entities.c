/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/world_entities.h"
#include "core/log.h"
#include "render/raster3d.h"
#include "sim/physics_fx.h"
#include "sim/sim.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DT (1.0f / 30.0f)
#define RAD (3.14159265358979323846f / 180.0f)
#define POSITION_LIMIT 1e6f
#define PARAMETER_LIMIT 1e5f

enum { SWAT3_WORLD_EXPL_SHOOTABLE = 4u };

typedef struct swat3_vec3 vec3;

static int finite_vec(vec3 v)
{
  return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static int bounded_vec(vec3 v, float limit)
{
  return fabsf(v.x) <= limit && fabsf(v.y) <= limit && fabsf(v.z) <= limit;
}

static struct swat3_world_entity_snap entity_snap(const struct swat3_world_entity *e)
{
  return (struct swat3_world_entity_snap){
    .timer = e->timer,
    .yaw = e->yaw, .pitch = e->pitch, .velocity = e->velocity,
    .progress = e->progress, .pos = e->pos,
    .alerted = (uint16_t)e->alerted,
    .state = (uint8_t)e->state, .active = (uint8_t)e->active,
    .destroyed = (uint8_t)e->destroyed,
    .locked_actor = e->kind == SWAT3_WORLD_ZAPPER ? (int16_t)e->data.zapper.locked_actor : 0,
    .direction = e->kind == SWAT3_WORLD_MOVER ? (int8_t)e->data.mover.direction : 0,
    .camera_phase = e->kind == SWAT3_WORLD_CAMERA ? (uint8_t)e->data.camera.phase : 0,
    .rat_heading = e->kind == SWAT3_WORLD_RAT ? e->yaw_rad : 0.f
  };
}

void swat3_world_entities_save_snap(const struct swat3_world_entities *we,
                                    struct swat3_world_entities_snap *out)
{
  if (!out)
    return;
  memset(out, 0, sizeof *out);
  if (!we)
    return;
  out->rng = we->rng;
  out->count = we->count <= SWAT3_WORLD_SNAP_CAP ? (uint16_t)we->count : SWAT3_WORLD_SNAP_CAP;
  for (size_t i = 0; i < out->count; ++i)
    out->items[i] = entity_snap(&we->entities[i]);
}

int swat3_world_entities_load_snap(struct swat3_world_entities *we,
                                    const struct swat3_world_entities_snap *snap)
{
  if (!snap || snap->count > SWAT3_WORLD_SNAP_CAP ||
      snap->count != (we ? we->count : 0))
    return -1;
  if (!we)
    return 0;
  for (size_t i = 0; i < snap->count; ++i) {
    const struct swat3_world_entity_snap *it = &snap->items[i];
    const enum swat3_world_kind kind = we->entities[i].kind;
    if (!bounded_vec(it->pos, POSITION_LIMIT) || !(fabsf(it->yaw) <= PARAMETER_LIMIT) ||
        !(fabsf(it->pitch) <= 360.f) || !(fabsf(it->velocity) <= PARAMETER_LIMIT) ||
        !(fabsf(it->rat_heading) <= 1e4f) || !isfinite(it->progress) ||
        it->progress < 0.f || it->progress > 1.f || it->state > 3 ||
        it->direction < -1 || it->direction > 1 || it->locked_actor < -2 ||
        it->active > 1 || it->destroyed > 1 || it->camera_phase > 1u ||
        (kind == SWAT3_WORLD_MOVER && (it->state > 2 || it->direction == 0)) ||
        (kind == SWAT3_WORLD_EXPLOSION &&
         (it->state > 2 ||
          (it->state > 0 && (!(we->entities[i].flags & SWAT3_WORLD_EXPL_SHOOTABLE) ||
                             !it->destroyed || it->active)) ||
          (it->state == 2 && !we->entities[i].target[0]))) ||
        (kind == SWAT3_WORLD_ZAPPER && (it->state > 2 || it->locked_actor >= SWAT3_MAX_NPCS)))
      return -1;
  }
  we->rng = snap->rng;
  we->nbursts = 0;
  for (size_t i = 0; i < we->count; ++i) {
    struct swat3_world_entity *e = &we->entities[i];
    const struct swat3_world_entity_snap *s = &snap->items[i];
    e->state = s->state;
    e->active = s->active;
    e->destroyed = s->destroyed;
    e->alerted = s->alerted;
    e->timer = s->timer;
    e->yaw = e->prev_yaw = s->yaw;
    e->pitch = e->prev_pitch = s->pitch;
    e->velocity = s->velocity;
    e->progress = e->prev_progress = s->progress;
    e->pos = s->pos;
    switch (e->kind) {
    case SWAT3_WORLD_MOVER: e->data.mover.direction = s->direction; break;
    case SWAT3_WORLD_CAMERA: e->data.camera.phase = s->camera_phase; break;
    case SWAT3_WORLD_ZAPPER: e->data.zapper.locked_actor = s->locked_actor; break;
    case SWAT3_WORLD_RAT: e->yaw_rad = s->rat_heading; break;
    default: break;
    }
  }
  return 0;
}

uint64_t swat3_world_entities_hash(const struct swat3_world_entities *we, uint64_t h)
{
  if (!we || !we->count || we->count > SWAT3_WORLD_MAX_ENTITIES)
    return h;
  struct swat3_replay r = { .h = h };
  swat3_replay_mix_u32(&r, 0xb0, we->rng);
  swat3_replay_mix_u32(&r, 0xb1, (uint32_t)we->count);
  for (size_t i = 0; i < we->count; ++i) {
    const struct swat3_world_entity_snap s = entity_snap(&we->entities[i]);
    swat3_replay_mix_u8(&r, 0xb2, s.state);
    swat3_replay_mix_u8(&r, 0xb3, s.active);
    swat3_replay_mix_u8(&r, 0xb4, s.destroyed);
    swat3_replay_mix_u32(&r, 0xb5, s.alerted);
    swat3_replay_mix_u32(&r, 0xb6, s.timer);
    swat3_replay_mix_i32(&r, 0xb7, s.locked_actor);
    swat3_replay_mix_i32(&r, 0xb8, s.direction);
    swat3_replay_mix_f32(&r, 0xb9, s.yaw);
    swat3_replay_mix_f32(&r, 0xba, s.pitch);
    swat3_replay_mix_f32(&r, 0xbb, s.velocity);
    swat3_replay_mix_f32(&r, 0xbc, s.progress);
    swat3_replay_mix_f32(&r, 0xbd, s.pos.x);
    swat3_replay_mix_f32(&r, 0xbd, s.pos.y);
    swat3_replay_mix_f32(&r, 0xbd, s.pos.z);
    swat3_replay_mix_f32(&r, 0xbe, s.rat_heading);
    swat3_replay_mix_u8(&r, 0xbf, s.camera_phase);
  }
  return swat3_replay_digest(&r);
}

static vec3 add(vec3 a, vec3 b)
{
  return (vec3){a.x + b.x, a.y + b.y, a.z + b.z};
}

static vec3 scale(vec3 v, float s)
{
  return (vec3){v.x * s, v.y * s, v.z * s};
}

static vec3 sub(vec3 a, vec3 b)
{
  return add(a, scale(b, -1.0f));
}

static float dot(vec3 a, vec3 b)
{
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

static float length(vec3 v)
{
  return hypotf(hypotf(v.x, v.y), v.z);
}

static vec3 unit(vec3 v, vec3 fallback)
{
  float n = length(v);
  return n > 0.0001f && isfinite(n) ? scale(v, 1.0f / n) : fallback;
}

static float clamp(float x, float lo, float hi)
{
  return fminf(hi, fmaxf(lo, x));
}

static float approach(float value, float goal, float amount)
{
  return value + clamp(goal - value, -amount, amount);
}

static vec3 forward(float yaw, float pitch)
{
  return (vec3){cosf(yaw) * cosf(pitch), sinf(pitch), sinf(yaw) * cosf(pitch)};
}

static int equal(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    unsigned char x = (unsigned char)*a++, y = (unsigned char)*b++;
    if (x >= 'A' && x <= 'Z')
      x += 'a' - 'A';
    if (y >= 'A' && y <= 'Z')
      y += 'a' - 'A';
    if (x != y)
      return 0;
  }
  return *a == *b;
}

static void copy_key(char *out, size_t cap, const struct swat3_scn_entity *ent, const char *key)
{
  const char *s = swat3_scn_ent_get(ent, key);
  const size_t len = s ? strlen(s) : 0;
  if (len == 0 || len >= cap)
    out[0] = '\0';
  else
    memcpy(out, s, len + 1);
}

static float number(const struct swat3_scn_entity *ent, const char *key, float fallback)
{
  const char *s = swat3_scn_ent_get(ent, key);
  if (!s)
    return fallback;
  char *end;
  float value = strtof(s, &end);
  return end != s && isfinite(value) ? clamp(value, -PARAMETER_LIMIT, PARAMETER_LIMIT) : fallback;
}

static vec3 clamp_position(vec3 v)
{
  return (vec3){clamp(v.x, -POSITION_LIMIT, POSITION_LIMIT),
                clamp(v.y, -POSITION_LIMIT, POSITION_LIMIT),
                clamp(v.z, -POSITION_LIMIT, POSITION_LIMIT)};
}

static vec3 vector(const struct swat3_scn_entity *ent, const char *key, vec3 fallback)
{
  const char *s = swat3_scn_ent_get(ent, key);
  if (!s)
    return fallback;
  float values[3];
  for (size_t i = 0; i < sizeof values / sizeof values[0]; ++i) {
    char *end;
    values[i] = strtof(s, &end);
    if (end == s || !isfinite(values[i]))
      return fallback;
    s = end;
  }
  return clamp_position((vec3){values[0], values[1], values[2]});
}

static unsigned ticks(float seconds)
{
  return (unsigned)ceilf(clamp(seconds, 0, 3600) * 30.0f);
}

static int submodel(const struct swat3_scn *scn, const struct swat3_scn_entity *ent)
{
  const char *model = swat3_scn_ent_get(ent, "model");
  long index = ent->model_idx;
  if (model && model[0] == '*') {
    char *end;
    index = strtol(model + 1, &end, 10);
    if (end == model + 1 || *end)
      return -1;
  }
  return index > 0 && index <= INT_MAX && (unsigned long)index <= scn->nsubmodels
         && scn->submodels ? (int)(index - 1) : -1;
}

static vec3 travel_vector(const struct swat3_scn *scn, const struct swat3_world_entity *e)
{
  if (e->target[0]) {
    for (size_t i = 0; i < scn->nentities; ++i) {
      const struct swat3_scn_entity *target = &scn->entities[i];
      if (equal(e->target, swat3_scn_ent_get(target, "TargetName"))) {
        vec3 delta = sub(vector(target, "origin", e->pos), e->pos);
        const float distance = length(delta);
        if (isfinite(distance) && distance > 0.001f)
          return delta;
      }
    }
  }
  return (vec3){0, fmaxf(0, e->bmax.y - e->bmin.y), 0};
}

void swat3_world_entities_reset(struct swat3_world_entities *we)
{
  if (!we)
    return;
  memset(we, 0, sizeof(*we));
  we->rng = UINT32_C(0x9e3779b9);
}

void swat3_world_entities_collect(struct swat3_world_entities *we, const struct swat3_scn *scn)
{
  static const char *const classes[] = {
    "Mover", "fan", "DiscoBall", "SwingDoor", "SecurityCam", "Zapper",
    "Info_Explosion", "Info_Effect", "Launcher", "Rain", "Rat", "LitActor"
  };
  swat3_world_entities_reset(we);
  if (!we || !scn || !scn->entities)
    return;
  for (size_t i = 0; i < scn->nentities; ++i) {
    const struct swat3_scn_entity *ent = &scn->entities[i];
    const char *classname = swat3_scn_ent_get(ent, "classname");
    size_t kind = 0;
    while (kind < sizeof(classes) / sizeof(classes[0]) && !equal(classname, classes[kind]))
      ++kind;
    if (kind == sizeof(classes) / sizeof(classes[0]))
      continue;
    if (we->count == SWAT3_WORLD_MAX_ENTITIES) {
      swat3_log(SWAT3_LOG_WARN, "world_entities",
                "entity cap %u reached; skipping remaining world entities",
                (unsigned)SWAT3_WORLD_MAX_ENTITIES);
      break;
    }
    struct swat3_world_entity *e = &we->entities[we->count++];
    e->kind = (enum swat3_world_kind)kind;
    e->submodel = submodel(scn, ent);
    const char *spawnflags = swat3_scn_ent_get(ent, "spawnflags");
    long long flags = spawnflags ? strtoll(spawnflags, NULL, 10) : 0;
    if (flags < 0)
      flags = 0;
    e->flags = (unsigned long long)flags > UINT_MAX ? UINT_MAX : (unsigned)flags;
    e->active = 1;
    copy_key(e->name, sizeof e->name, ent, "TargetName");
    copy_key(e->target, sizeof e->target, ent, "Target");
    vec3 center = {0};
    if (e->submodel >= 0) {
      const struct swat3_scn_submodel *brush = &scn->submodels[e->submodel];
      if (bounded_vec(brush->bmin, POSITION_LIMIT) &&
          bounded_vec(brush->bmax, POSITION_LIMIT) &&
          brush->bmin.x <= brush->bmax.x && brush->bmin.y <= brush->bmax.y &&
          brush->bmin.z <= brush->bmax.z) {
        e->bmin = brush->bmin;
        e->bmax = brush->bmax;
        center = add(scale(e->bmin, 0.5f), scale(e->bmax, 0.5f));
      } else {
        e->submodel = -1;
      }
    }
    e->pos = vector(ent, "origin", center);
    e->home_pos = e->pos;
    vec3 angles = vector(ent, "angles", (vec3){0, number(ent, "angle", 0), 0});
    e->yaw_rad = angles.y * RAD;
    e->pitch_rad = angles.x * RAD;
    e->dir = unit(vector(ent, "dir", (vec3){0}), forward(e->yaw_rad, e->pitch_rad));
    if (swat3_scn_ent_get(ent, "dir")) {
      e->yaw_rad = atan2f(e->dir.z, e->dir.x);
      e->pitch_rad = asinf(clamp(e->dir.y, -1.f, 1.f));
    }
    e->color = vector(ent, "LightColor", (vec3){1, 1, 1});
    if (fmaxf(e->color.x, fmaxf(e->color.y, e->color.z)) > 1)
      e->color = scale(e->color, 1.0f / 255.0f);
    if (e->submodel < 0) {
      vec3 extent = {16, 16, 16};
      e->bmin = vector(ent, "bmin", sub(e->pos, extent));
      e->bmax = vector(ent, "bmax", add(e->pos, extent));
    }

    switch (e->kind) {
    case SWAT3_WORLD_MOVER:
      e->state = (int)clamp(number(ent, "State", 0), 0, 2);
      e->progress = e->prev_progress = e->state == 2 ? 1 : 0;
      e->data.mover.direction = e->state == 2 ? -1 : 1;
      e->data.mover.travel = travel_vector(scn, e);
      e->data.mover.speed = fabsf(number(ent, "Speed", 64));
      break;
    case SWAT3_WORLD_FAN:
    case SWAT3_WORLD_DISCO:
      e->dir = unit(vector(ent, "RotationAxis", (vec3){0, 1, 0}), (vec3){0, 1, 0});
      e->state = (int)clamp(number(ent, "State", 0), 0, 3);
      e->data.rotor.speed = number(ent, "RunAngleVel", 90);
      e->data.rotor.up = fmaxf(0, number(ent, "SpinUp", 1));
      e->data.rotor.down = fmaxf(0, number(ent, "SpinDown", 1));
      e->data.rotor.collide = number(ent, "CollideActors", 0) != 0;
      copy_key(e->data.rotor.corona, sizeof e->data.rotor.corona, ent, "CoronaName");
      if (e->state >= 2)
        e->velocity = e->data.rotor.speed;
      break;
    case SWAT3_WORLD_SWING_DOOR:
      e->data.door.min = fminf(0, number(ent, "MinAngle", -90));
      e->data.door.max = fmaxf(0, number(ent, "MaxAngle", 90));
      e->data.door.speed = fabsf(number(ent, "Speed", 120));
      e->data.door.damping = fmaxf(0, number(ent, "Dampening", 6));
      break;
    case SWAT3_WORLD_CAMERA:
      e->active = !(e->flags & 16u);
      e->data.camera.yaw_range = clamp(fabsf(number(ent, "YawRange", 90)), 0, 180);
      e->data.camera.yaw_speed = fabsf(number(ent, "YawSpeed", 45));
      e->data.camera.pitch_range = clamp(fabsf(number(ent, "PitchRange", 30)), 0, 90);
      e->data.camera.pitch_speed = fabsf(number(ent, "PitchSpeed", 45));
      e->data.camera.cone = clamp(number(ent, "LightCone", 45), 1, 180);
      e->data.camera.scan_ticks = ticks(number(ent, "ScanTime", 0));
      copy_key(e->data.camera.corona, sizeof e->data.camera.corona, ent, "Corona");
      break;
    case SWAT3_WORLD_ZAPPER:
      e->active = !(e->flags & 1u);
      e->data.zapper.damage = fmaxf(0, number(ent, "HealthLoss", 10));
      e->data.zapper.range = fmaxf(0, number(ent, "Range", 128));
      e->data.zapper.fov = clamp(number(ent, "Fov", 90), 0, 360);
      e->data.zapper.fire = ticks(number(ent, "FireDelay", 0.25f));
      e->data.zapper.reset = ticks(number(ent, "ResetDelay", 1));
      e->data.zapper.locked_actor = -2;
      break;
    case SWAT3_WORLD_EXPLOSION:
      e->data.explosion.damage = fmaxf(0, number(ent, "Damage", 100));
      e->data.explosion.radius = fmaxf(0, number(ent, "Radius", 128));
      break;
    case SWAT3_WORLD_EFFECT:
      e->active = (e->flags & 1u) != 0;
      copy_key(e->data.effect.resource, sizeof e->data.effect.resource, ent, "Effect");
      break;
    case SWAT3_WORLD_LAUNCHER:
      copy_key(e->data.launcher.skin, sizeof e->data.launcher.skin, ent, "Skin");
      break;
    case SWAT3_WORLD_LIT_ACTOR:
      e->active = number(ent, "LightEnabled", 1) != 2;
      e->data.light.range = fmaxf(0, number(ent, "LightRange", 128));
      copy_key(e->data.light.model, sizeof e->data.light.model, ent, "Model");
      break;
    case SWAT3_WORLD_RAT:
      e->yaw_rad = remainderf(e->yaw_rad, 360.f * RAD);
      break;
    case SWAT3_WORLD_RAIN:
      break;
    }
  }
}

static int inside(vec3 p, vec3 lo, vec3 hi)
{
  return p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y &&
         p.z >= lo.z && p.z <= hi.z;
}

static int npc_alive(const struct swat3_npc *npc)
{
  return npc->active && npc->health > 0 && npc->state != SWAT3_NPC_INCAPACITATED;
}

static void damage_actor(int *health, struct swat3_injury_state *inj, float damage)
{
  if (*health <= 0 || !isfinite(damage) || damage <= 0)
    return;
  if (damage >= (float)*health) {
    *health = 0;
    inj->incap_lethal = 1;
  } else {
    *health -= (int)damage;
  }
}

static void damage_npc(struct swat3_npc *npc, float damage)
{
  damage_actor(&npc->health, &npc->inj, damage);
  if (npc->health == 0)
    npc->state = SWAT3_NPC_INCAPACITATED;
}

static float wrap_yaw(float yaw)
{
  yaw = fmodf(yaw, 360.0f);
  return yaw < 0 ? yaw + 360.0f : yaw;
}

static float yaw_delta(float from, float to)
{
  return remainderf(to - from, 360.0f);
}

static struct swat3_world_fx_burst *push_burst(
                       struct swat3_world_entities *we, enum swat3_world_fx_kind kind,
                       vec3 pos, vec3 vel, float radius, vec3 color, unsigned ttl)
{
  if (we->nbursts >= SWAT3_WORLD_MAX_BURSTS) {
    we->nbursts = SWAT3_WORLD_MAX_BURSTS - 1;
    memmove(we->bursts, we->bursts + 1, we->nbursts * sizeof(we->bursts[0]));
  }
  struct swat3_world_fx_burst *burst = &we->bursts[we->nbursts++];
  *burst = (struct swat3_world_fx_burst){
    .pos = pos, .vel = vel, .radius = radius, .r = color.x, .g = color.y, .b = color.z,
    .ttl_ticks = ttl, .max_ticks = ttl, .kind = kind
  };
  return burst;
}

static void push_launcher_burst(struct swat3_world_entities *we,
                                const struct swat3_world_entity *e)
{
  const char *skin = e->data.launcher.skin;
  char name[sizeof e->data.launcher.skin];
  size_t i = 0;
  for (; i + 1 < sizeof name && skin[i]; ++i)
    name[i] = (char)tolower((unsigned char)skin[i]);
  name[i] = '\0';

  enum swat3_world_fx_kind kind = SWAT3_WORLD_FX_PUFF;
  vec3 color = e->color;
  float radius = 24.f;
  unsigned ttl = 24;
  if (strstr(name, "flash") || strstr(name, "stun")) {
    kind = SWAT3_WORLD_FX_EXPLOSION;
    color = (vec3){1.f, 1.f, 1.f};
    radius = 112.f;
    ttl = 6;
  } else if (strstr(name, "gas") || strstr(name, "cs") || strstr(name, "tear")) {
    color = (vec3){.50f, .68f, .33f};
    radius = 72.f;
    ttl = 64;
  } else if (strstr(name, "fire") || strstr(name, "flare")) {
    kind = SWAT3_WORLD_FX_EXPLOSION;
    color = (vec3){1.f, .48f, .14f};
    radius = 64.f;
    ttl = 42;
  } else if (strstr(name, "smoke")) {
    color = (vec3){.42f, .42f, .42f};
    radius = 88.f;
    ttl = 80;
  }
  struct swat3_world_fx_burst *burst =
      push_burst(we, kind, e->pos, scale(e->dir, 120), radius, color, ttl);
  snprintf(burst->skin, sizeof burst->skin, "%.*s", (int)(sizeof burst->skin - 1), skin);
}

static void push_spark(struct swat3_world_entities *we, vec3 pos)
{
  push_burst(we, SWAT3_WORLD_FX_SPARK, pos, (vec3){0}, 64, (vec3){0.45f, 0.7f, 1}, 8);
}

static int emit_target(const struct swat3_world_entity *e, char targets[][SWAT3_WORLD_TARGET_CAP],
                       size_t *count, size_t max_count)
{
  if (!e->target[0] || !targets || !count || *count >= max_count)
    return 0;
  memcpy(targets[*count], e->target, sizeof(e->target));
  ++*count;
  return 1;
}

static int move_if_clear(const struct swat3_sim *sim, vec3 *pos, vec3 next)
{
  if (!finite_vec(*pos) || !finite_vec(next) ||
      swat3_sim_segment_blocked_by_wall(sim, *pos, next))
    return 0;
  *pos = next;
  return 1;
}

static void step_mover(struct swat3_world_entity *e, struct swat3_sim *sim)
{
  e->prev_progress = e->progress;
  if (!e->state)
    return;
  vec3 travel = e->data.mover.travel;
  float distance = length(travel);
  if (!isfinite(distance) || distance <= 0.0001f) {
    e->state = 0;
    return;
  }
  const float next_progress = clamp(e->prev_progress + e->data.mover.direction *
                                    e->data.mover.speed * DT / distance, 0, 1);
  const vec3 delta = scale(travel, next_progress - e->prev_progress);
  if (next_progress != e->prev_progress) {
    const vec3 cur = scale(travel, e->prev_progress);
    vec3 lo = add(e->bmin, cur);
    vec3 hi = add(e->bmax, cur);
    const float carry_tolerance = delta.y < 0.f ? 4.f : 2.f;
    lo.y = hi.y - carry_tolerance;
    hi.y += carry_tolerance;

    const vec3 next_ofs = scale(travel, next_progress);
    const vec3 sweep_lo = {
      fminf(e->bmin.x + cur.x, e->bmin.x + next_ofs.x) - 14.f,
      fminf(e->bmin.y + cur.y, e->bmin.y + next_ofs.y),
      fminf(e->bmin.z + cur.z, e->bmin.z + next_ofs.z) - 14.f
    };
    const vec3 sweep_hi = {
      fmaxf(e->bmax.x + cur.x, e->bmax.x + next_ofs.x) + 14.f,
      fmaxf(e->bmax.y + cur.y, e->bmax.y + next_ofs.y),
      fmaxf(e->bmax.z + cur.z, e->bmax.z + next_ofs.z) + 14.f
    };
    vec3 *actors[SWAT3_MAX_NPCS + 1];
    size_t nactors = 0;
    if (sim->player.health > 0)
      actors[nactors++] = &sim->player.pos;
    /* Remote co-op players (slots[1..9]) are stored in sim->npcs[]. */
    for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; ++i) {
      struct swat3_npc *npc = &sim->npcs[i];
      if (npc_alive(npc))
        actors[nactors++] = &npc->pos;
    }
    size_t nmoved = 0;
    for (size_t i = 0; i < nactors; ++i) {
      vec3 pos = *actors[i];
      if (!inside(pos, lo, hi) &&
          !(pos.x >= sweep_lo.x && pos.x <= sweep_hi.x &&
            pos.z >= sweep_lo.z && pos.z <= sweep_hi.z &&
            pos.y < sweep_hi.y && pos.y + 64.f > sweep_lo.y))
        continue;
      if (!move_if_clear(sim, &pos, add(pos, delta))) {
        if (e->flags & 2u)
          e->data.mover.direction = -e->data.mover.direction;
        else
          e->state = 0;
        return;
      }
      actors[nmoved++] = actors[i];
    }
    for (size_t i = 0; i < nmoved; ++i)
      *actors[i] = add(*actors[i], delta);
  }
  e->progress = next_progress;
  if ((e->data.mover.direction > 0 && e->progress >= 1) ||
      (e->data.mover.direction < 0 && e->progress <= 0))
    e->state = 0;
}

static void push_from_rotor(const struct swat3_world_entity *e,
                            const struct swat3_sim *sim, vec3 *pos, vec3 lo, vec3 hi)
{
  if (!inside(*pos, lo, hi))
    return;
  vec3 radial = sub(*pos, e->pos);
  radial.y = 0;
  vec3 direction = unit(radial, (vec3){1, 0, 0});
  move_if_clear(sim, pos, add(*pos, scale(direction, 30.f * DT)));
}

static void step_rotor(struct swat3_world_entity *e, struct swat3_sim *sim)
{
  e->prev_yaw = e->yaw;
  int running = e->state == 1 || e->state == 2;
  float goal = running ? e->data.rotor.speed : 0;
  float duration = running ? e->data.rotor.up : e->data.rotor.down;
  e->velocity = duration > 0
    ? approach(e->velocity, goal,
               (float)fmin(2.0 * PARAMETER_LIMIT,
                           (double)(fabsf(e->data.rotor.speed) * DT) / duration))
    : goal;
  if (e->velocity == goal)
    e->state = running ? 2 : 0;
  e->yaw += e->velocity * DT;
  if (fabsf(e->prev_yaw) > 36000.f) {
    float offset = truncf(e->prev_yaw / 360.f) * 360.f;
    e->prev_yaw -= offset;
    e->yaw -= offset;
  }
  if (!e->data.rotor.collide || !(fabsf(e->velocity) > 30.f))
    return;
  const vec3 margin = {12, 0, 12};
  const vec3 lo = sub(e->bmin, margin), hi = add(e->bmax, margin);
  if (sim->player.health > 0)
    push_from_rotor(e, sim, &sim->player.pos, lo, hi);
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; ++i) {
    struct swat3_npc *npc = &sim->npcs[i];
    if (npc_alive(npc))
      push_from_rotor(e, sim, &npc->pos, lo, hi);
  }
}

static void step_door(struct swat3_world_entity *e, const struct swat3_sim *sim)
{
  e->prev_yaw = e->yaw;
  vec3 margin = {18, 18, 18};
  vec3 lo = sub(e->bmin, margin);
  vec3 hi = add(e->bmax, margin);
  const vec3 *actor = NULL;
  if (sim->player.health > 0 && inside(sim->player.pos, lo, hi))
    actor = &sim->player.pos;
  for (size_t i = 0; !actor && i < sim->nnpcs && i < SWAT3_MAX_NPCS; ++i) {
    const struct swat3_npc *npc = &sim->npcs[i];
    if (npc_alive(npc) && inside(npc->pos, lo, hi))
      actor = &npc->pos;
  }
  if (actor) {
    vec3 span = sub(e->bmax, e->bmin);
    vec3 center = scale(add(e->bmin, e->bmax), 0.5f);
    vec3 arm = sub(center, e->pos);
    vec3 normal = unit((vec3){-arm.z, 0, arm.x},
                       span.x >= span.z ? (vec3){0, 0, 1} : (vec3){1, 0, 0});
    e->velocity = dot(sub(*actor, center), normal) >= 0
      ? -e->data.door.speed : e->data.door.speed;
  }
  e->velocity -= 12.0f * e->yaw * DT;
  e->velocity *= expf(-e->data.door.damping * DT);
  e->velocity = clamp(e->velocity, -PARAMETER_LIMIT, PARAMETER_LIMIT);
  float next = e->yaw + e->velocity * DT;
  e->yaw = clamp(next, e->data.door.min, e->data.door.max);
  if (next != e->yaw)
    e->velocity = 0;
}

static int sees_actor(const struct swat3_world_entity *e, const struct swat3_sim *sim,
                      vec3 pos, vec3 dir, float range, float cone)
{
  vec3 delta = sub(pos, e->pos);
  return dot(delta, delta) <= range * range &&
         dot(dir, unit(delta, dir)) >= cosf(cone * 0.5f * RAD) &&
         !swat3_sim_ray_blocked_opaque(sim, e->pos, pos);
}

static vec3 camera_dir(const struct swat3_world_entity *e)
{
  return forward(e->yaw_rad + e->yaw * RAD, e->pitch_rad + e->pitch * RAD);
}

static void step_camera(struct swat3_world_entity *e, const struct swat3_sim *sim,
                        char fired_targets[][SWAT3_WORLD_TARGET_CAP], size_t *nfired,
                        size_t max_fired)
{
  if (e->alerted == 2 && emit_target(e, fired_targets, nfired, max_fired))
    e->alerted = 1;
  e->prev_yaw = e->yaw;
  e->prev_pitch = e->pitch;
  if (e->destroyed || !e->active)
    return;
  float yr = e->data.camera.yaw_range;
  float pr = e->data.camera.pitch_range;
  float ys = e->data.camera.yaw_speed * DT;
  float ps = e->data.camera.pitch_speed * DT;
  const vec3 *actor = NULL;
  if (!(e->flags & 2u)) {
    const float range = 512.f;
    const vec3 dir = camera_dir(e);
    float nearest_sq = INFINITY;
    if (sim->player.health > 0 && bounded_vec(sim->player.pos, POSITION_LIMIT) &&
        sees_actor(e, sim, sim->player.pos, dir, range, e->data.camera.cone)) {
      const vec3 delta = sub(sim->player.pos, e->pos);
      nearest_sq = dot(delta, delta);
      actor = &sim->player.pos;
    }
    for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; ++i) {
      const struct swat3_npc *n = &sim->npcs[i];
      if (!n->active || n->role != SWAT3_ROLE_OFFICER || n->health <= 0 ||
          !bounded_vec(n->pos, POSITION_LIMIT))
        continue;
      const vec3 delta = sub(n->pos, e->pos);
      const float distance_sq = dot(delta, delta);
      if (distance_sq < nearest_sq &&
          sees_actor(e, sim, n->pos, dir, range, e->data.camera.cone)) {
        nearest_sq = distance_sq;
        actor = &n->pos;
      }
    }
  }
  if (actor) {
    vec3 delta = sub(*actor, e->pos);
    float horizontal = hypotf(delta.x, delta.z);
    if (horizontal > 0.0001f) {
      float yaw = yaw_delta(e->yaw_rad / RAD, atan2f(delta.z, delta.x) / RAD);
      e->yaw = approach(e->yaw, clamp(yaw, -yr, yr), ys);
    }
    if (dot(delta, delta) > 0.0001f) {
      float pitch = (atan2f(delta.y, horizontal) - e->pitch_rad) / RAD;
      e->pitch = approach(e->pitch, clamp(pitch, -pr, pr), ps);
    }
    if (e->alerted == 0)
      e->alerted = (!e->target[0] || emit_target(e, fired_targets, nfired, max_fired)) ? 1 : 2;
    return;
  }
  if (!(e->flags & 4u)) {
    if (e->timer) {
      --e->timer;
    } else {
      float goal = e->data.camera.phase ? -yr : yr;
      e->yaw = approach(e->yaw, goal, ys);
      if (e->yaw == goal) {
        e->data.camera.phase ^= 1u;
        e->timer = e->data.camera.scan_ticks;
      }
    }
    e->pitch = approach(e->pitch, 0, ps);
  }
}

static int zapper_sees(const struct swat3_world_entity *e, const struct swat3_sim *sim,
                       vec3 pos)
{
  return sees_actor(e, sim, pos, e->dir, e->data.zapper.range, e->data.zapper.fov);
}

static void step_zapper(struct swat3_world_entities *we, struct swat3_world_entity *e,
                       struct swat3_sim *sim, char fired_targets[][SWAT3_WORLD_TARGET_CAP],
                       size_t *nfired, size_t max_fired)
{
  const int emitted = e->alerted > 0 && emit_target(e, fired_targets, nfired, max_fired);
  if (emitted)
    e->alerted--;
  if (!e->active)
    return;
  if (e->timer)
    --e->timer;
  if (e->state == 2 && e->timer)
    return;
  if (e->state == 2)
    e->state = 0;

  int actor = -2;
  float nearest_sq = INFINITY;
  if (sim->player.health > 0 && zapper_sees(e, sim, sim->player.pos)) {
    const vec3 offset = sub(sim->player.pos, e->pos);
    nearest_sq = dot(offset, offset);
    actor = -1;
  }
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; ++i) {
    struct swat3_npc *npc = &sim->npcs[i];
    const vec3 offset = sub(npc->pos, e->pos);
    const float distance_sq = dot(offset, offset);
    if (distance_sq < nearest_sq && npc_alive(npc) && zapper_sees(e, sim, npc->pos)) {
      nearest_sq = distance_sq;
      actor = (int)i;
    }
  }
  if (actor == -2) {
    e->timer = 0;
    e->state = 0;
    e->data.zapper.locked_actor = -2;
    return;
  }
  if (!e->state || actor != e->data.zapper.locked_actor) {
    e->state = 1;
    e->timer = e->data.zapper.fire;
    e->data.zapper.locked_actor = actor;
  }
  if (e->timer)
    return;
  if (actor == -1)
    damage_actor(&sim->player.health, &sim->player.inj, e->data.zapper.damage);
  else
    damage_npc(&sim->npcs[actor], e->data.zapper.damage);
  push_spark(we, actor == -1 ? sim->player.pos : sim->npcs[actor].pos);
  e->state = 2;
  e->timer = e->data.zapper.reset ? e->data.zapper.reset : 1;
  if (e->target[0] && (emitted || !emit_target(e, fired_targets, nfired, max_fired)) &&
      e->alerted < 1024)
    e->alerted++;
}

static void step_rat(struct swat3_world_entities *we, struct swat3_world_entity *e,
                     const struct swat3_sim *sim)
{
  e->bmin = e->pos;
  vec3 away = {0};
  int fleeing = 0;
  if (bounded_vec(sim->player.pos, POSITION_LIMIT)) {
    away = sub(e->pos, sim->player.pos);
    fleeing = dot(away, away) < 96.0f * 96.0f;
  }
  if (!e->timer) {
    we->rng = we->rng * UINT32_C(1664525) + UINT32_C(1013904223);
    e->yaw = (float)(we->rng >> 16) * (360.0f / 65536.0f);
    e->timer = 30;
  }
  --e->timer;
  vec3 heading = forward(e->yaw_rad, 0);
  float goal = e->yaw;
  if (fleeing) {
    away.y = 0;
    away = unit(away, heading);
    goal = atan2f(away.z, away.x) / RAD;
  }
  float turn = fleeing ? 12 : 4;
  e->yaw_rad += clamp(yaw_delta(e->yaw_rad / RAD, goal), -turn, turn) * RAD;
  e->yaw_rad = remainderf(e->yaw_rad, 360.0f * RAD);
  vec3 next = add(e->pos, scale(forward(e->yaw_rad, 0), (fleeing ? 96 : 32) * DT));
  if (!fleeing) {
    vec3 offset = sub(next, e->home_pos);
    float distance = length(offset);
    if (!isfinite(distance)) {
      e->timer = 0;
      return;
    }
    if (distance > 120)
      next = add(e->home_pos, scale(offset, 120 / distance));
  }
  if (!move_if_clear(sim, &e->pos, clamp_position(next)))
    e->timer = 0;
}

static void trigger_explosion(struct swat3_world_entities *we,
                              const struct swat3_world_entity *e, struct swat3_sim *sim);

void swat3_world_entities_step(struct swat3_world_entities *we, struct swat3_sim *sim,
                              char fired_targets[][SWAT3_WORLD_TARGET_CAP], size_t *nfired, size_t max_fired)
{
  if (!we || !sim)
    return;
  size_t kept = 0;
  for (size_t i = 0; i < we->nbursts && i < SWAT3_WORLD_MAX_BURSTS; ++i) {
    struct swat3_world_fx_burst burst = we->bursts[i];
    if (!burst.ttl_ticks)
      continue;
    burst.pos = add(burst.pos, scale(burst.vel, DT));
    if (--burst.ttl_ticks)
      we->bursts[kept++] = burst;
  }
  we->nbursts = kept;

  for (size_t i = 0; i < we->count && i < SWAT3_WORLD_MAX_ENTITIES; ++i) {
    struct swat3_world_entity *e = &we->entities[i];
    switch (e->kind) {
    case SWAT3_WORLD_MOVER: step_mover(e, sim); break;
    case SWAT3_WORLD_FAN:
    case SWAT3_WORLD_DISCO: step_rotor(e, sim); break;
    case SWAT3_WORLD_SWING_DOOR: step_door(e, sim); break;
    case SWAT3_WORLD_CAMERA:
      step_camera(e, sim, fired_targets, nfired, max_fired);
      break;
    case SWAT3_WORLD_ZAPPER:
      step_zapper(we, e, sim, fired_targets, nfired, max_fired);
      break;
    case SWAT3_WORLD_RAT: step_rat(we, e, sim); break;
    case SWAT3_WORLD_EXPLOSION:
      if (e->state > 0 && (e->flags & SWAT3_WORLD_EXPL_SHOOTABLE) && e->destroyed) {
        int pending = e->state;
        if (pending == 1)
          trigger_explosion(we, e, sim);
        e->state = (e->target[0] && !emit_target(e, fired_targets, nfired, max_fired)) ? 2 : 0;
      } else {
        e->state = 0;
      }
      break;
    default: break;
    }
  }
}

static float explosion_damage(const struct swat3_world_entity *e, vec3 pos)
{
  float radius = e->data.explosion.radius;
  float distance = length(sub(pos, e->pos));
  if (distance > radius)
    return 0;
  float damage = e->data.explosion.damage;
  if (!(e->flags & 1u) && radius > 0)
    damage *= 1 - distance / radius;
  return damage;
}

static void trigger_explosion(struct swat3_world_entities *we,
                              const struct swat3_world_entity *e, struct swat3_sim *sim)
{
  vec3 target_pos = sim->player.pos;
  target_pos.y += 32.f;
  if (!swat3_sim_segment_blocked_by_wall(sim, e->pos, target_pos))
    damage_actor(&sim->player.health, &sim->player.inj, explosion_damage(e, sim->player.pos));
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; ++i) {
    struct swat3_npc *npc = &sim->npcs[i];
    target_pos = npc->pos;
    target_pos.y += 32.f;
    if (npc_alive(npc) && !swat3_sim_segment_blocked_by_wall(sim, e->pos, target_pos))
      damage_npc(npc, explosion_damage(e, npc->pos));
  }
  push_burst(we, SWAT3_WORLD_FX_EXPLOSION, e->pos, (vec3){0},
             e->data.explosion.radius, (vec3){1, 0.6f, 0.2f}, 18);
  if (sim->physics_fx && sim->physics_fx->nprops > 0)
    swat3_physics_fx_blast_props(sim->physics_fx, sim, e->pos, e->data.explosion.radius);
}

int swat3_world_entities_trigger(struct swat3_world_entities *we, struct swat3_sim *sim,
                                const char *targetname, int mode)
{
  if (!we || !sim || !targetname || !targetname[0] || mode < SWAT3_WORLD_TOGGLE || mode > SWAT3_WORLD_OFF)
    return 0;
  int triggered = 0;
  for (size_t i = 0; i < we->count && i < SWAT3_WORLD_MAX_ENTITIES; ++i) {
    struct swat3_world_entity *e = &we->entities[i];
    if (!equal(e->name, targetname))
      continue;

    switch (e->kind) {
    case SWAT3_WORLD_MOVER:
      if (mode == SWAT3_WORLD_ON) {
        e->data.mover.direction = 1;
        e->state = 1;
      } else if (mode == SWAT3_WORLD_OFF) {
        e->state = 0;
      } else if (e->state == 0 && e->progress >= 0.999f) {
        e->data.mover.direction = -1;
        e->state = 2;
      } else if (e->state == 0 && e->progress <= 0.001f) {
        e->data.mover.direction = 1;
        e->state = 1;
      } else if (e->flags & 2u) {
        if (e->progress <= 0)
          e->data.mover.direction = 1;
        else if (e->progress >= 1)
          e->data.mover.direction = -1;
        else
          e->data.mover.direction = -e->data.mover.direction;
        e->state = e->data.mover.direction > 0 ? 1 : 2;
      } else {
        e->state = e->state ? 0 : (e->data.mover.direction > 0 ? 1 : 2);
      }
      break;
    case SWAT3_WORLD_FAN:
    case SWAT3_WORLD_DISCO:
      e->state = (mode == SWAT3_WORLD_ON ||
                  (mode == SWAT3_WORLD_TOGGLE && (e->state == 0 || e->state == 3))) ? 1 : 3;
      break;
    case SWAT3_WORLD_CAMERA:
    case SWAT3_WORLD_ZAPPER:
    case SWAT3_WORLD_EFFECT:
    case SWAT3_WORLD_LIT_ACTOR:
    case SWAT3_WORLD_RAIN:
      e->active = mode == SWAT3_WORLD_TOGGLE ? !e->active : mode == SWAT3_WORLD_ON;
      break;
    case SWAT3_WORLD_EXPLOSION:
      if (mode == SWAT3_WORLD_OFF || e->destroyed)
        continue;
      if (e->flags & SWAT3_WORLD_EXPL_SHOOTABLE) {
        e->destroyed = 1;
        e->active = 0;
        e->state = e->target[0] ? 2 : 0;
      }
      trigger_explosion(we, e, sim);
      break;
    case SWAT3_WORLD_LAUNCHER:
      if (mode == SWAT3_WORLD_OFF)
        continue;
      push_launcher_burst(we, e);
      break;
    default:
      continue;
    }
    ++triggered;
  }
  return triggered;
}

static double segment_box_entry(vec3 start, vec3 delta, vec3 lo, vec3 hi)
{
  if (!finite_vec(lo) || !finite_vec(hi))
    return INFINITY;
  const double origin[] = {start.x, start.y, start.z};
  const double direction[] = {delta.x, delta.y, delta.z};
  const double lower[] = {lo.x, lo.y, lo.z};
  const double upper[] = {hi.x, hi.y, hi.z};
  double enter = 0, leave = 1;
  for (size_t axis = 0; axis < 3; ++axis) {
    if (lower[axis] > upper[axis])
      return INFINITY;
    if (direction[axis] == 0) {
      if (origin[axis] < lower[axis] || origin[axis] > upper[axis])
        return INFINITY;
      continue;
    }
    const int forward = direction[axis] > 0;
    const double near_bound = forward ? lower[axis] : upper[axis];
    const double far_bound = forward ? upper[axis] : lower[axis];
    enter = fmax(enter, (near_bound - origin[axis]) / direction[axis]);
    leave = fmin(leave, (far_bound - origin[axis]) / direction[axis]);
    if (enter > leave)
      return INFINITY;
  }
  return enter;
}

static vec3 camera_pitch_axis(float yaw)
{
  return (vec3){-sinf(yaw), 0.f, cosf(yaw)};
}

static vec3 camera_inverse_rotate(vec3 v, vec3 axis, float cy, float sy, float cp, float sp)
{
  /* The brush renderer applies pitch before yaw. Undo yaw first. */
  const vec3 unyawed = {v.x * cy + v.z * sy, v.y, v.z * cy - v.x * sy};
  const vec3 facing = {axis.z, 0.f, -axis.x};
  const float along = dot(unyawed, facing);
  vec3 result = add(unyawed, scale(facing, along * (cp - 1.f) + v.y * sp));
  result.y = v.y * cp - along * sp;
  return result;
}

int swat3_world_entities_bullet_ray_los(struct swat3_world_entities *we,
                                       const struct swat3_sim *sim,
                                       vec3 start, vec3 end, float hit_radius)
{
  if (!we || !finite_vec(start) || !finite_vec(end) ||
      !isfinite(hit_radius) || hit_radius < 0.f)
    return 0;
  const vec3 delta = sub(end, start);
  if (!finite_vec(delta))
    return 0;
  const double dx = delta.x, dy = delta.y, dz = delta.z;
  const double segment_sq = dx * dx + dy * dy + dz * dz;
  const double radius = (double)hit_radius + 10.0;
  struct swat3_world_entity *nearest = NULL;
  double nearest_t = INFINITY;
  for (size_t i = 0; i < we->count && i < SWAT3_WORLD_MAX_ENTITIES; ++i) {
    struct swat3_world_entity *e = &we->entities[i];
    if (e->destroyed ||
        (e->kind != SWAT3_WORLD_CAMERA &&
         !(e->kind == SWAT3_WORLD_EXPLOSION &&
           (e->flags & SWAT3_WORLD_EXPL_SHOOTABLE))))
      continue;
    double t = INFINITY;
    if (!finite_vec(e->pos))
      continue;
    if (e->submodel >= 0) {
      vec3 box_start = start;
      vec3 box_delta = delta;
      if (e->pitch != 0.f || fabsf(e->yaw) > 0.05f) {
        const float cy = cosf(e->yaw * RAD), sy = sinf(e->yaw * RAD);
        const float cp = cosf(e->pitch * RAD), sp = sinf(e->pitch * RAD);
        const vec3 axis = camera_pitch_axis(e->yaw_rad);
        box_start = add(e->pos, camera_inverse_rotate(sub(start, e->pos), axis, cy, sy, cp, sp));
        box_delta = camera_inverse_rotate(delta, axis, cy, sy, cp, sp);
      }
      if (finite_vec(box_start) && finite_vec(box_delta))
        t = segment_box_entry(box_start, box_delta, e->bmin, e->bmax);
    } else {
      const double x = (double)e->pos.x - start.x;
      const double y = (double)e->pos.y - start.y;
      const double z = (double)e->pos.z - start.z;
      const double along = x * dx + y * dy + z * dz;
      /* Keep the point camera's hit radius on the traced side of the impact. */
      if (sim && along > segment_sq)
        continue;
      if (x * x + y * y + z * z <= radius * radius) {
        t = 0;
      } else if (segment_sq > 0) {
        const double center_t = along / segment_sq;
        const double sx = x - center_t * dx, sy = y - center_t * dy, sz = z - center_t * dz;
        const double chord_sq = radius * radius - (sx * sx + sy * sy + sz * sz);
        if (center_t > 0 && chord_sq >= 0)
          t = fmin(t, fmax(0, center_t - sqrt(chord_sq / segment_sq)));
      }
    }
    if (t <= 1 && t < nearest_t) {
      const vec3 hit_point = add(start, scale(delta, (float)t));
      if (sim && (swat3_sim_segment_blocked_by_wall(sim, start, hit_point) ||
                  (e->submodel < 0 && swat3_sim_segment_blocked_by_wall(sim, start, e->pos))))
        continue;
      nearest = e;
      nearest_t = t;
    }
  }
  if (!nearest)
    return 0;
  if (nearest->kind == SWAT3_WORLD_EXPLOSION) {
    nearest->destroyed = 1;
    nearest->active = 0;
    nearest->state = 1;
  } else {
    nearest->destroyed = 1;
    nearest->active = 0;
  }
  push_spark(we, nearest->pos);
  return 1;
}

int swat3_world_entities_bullet_ray(struct swat3_world_entities *we, vec3 start, vec3 end,
                                    float hit_radius)
{
  return swat3_world_entities_bullet_ray_los(we, NULL, start, end, hit_radius);
}

int swat3_world_entities_bullet_hit(struct swat3_world_entities *we, vec3 hit_pos,
                                    float hit_radius)
{
  return swat3_world_entities_bullet_ray(we, hit_pos, hit_pos, hit_radius);
}

static float lerp(float from, float to, float frac)
{
  return from + (to - from) * frac;
}

void swat3_world_entities_fill_submodel_xfms(const struct swat3_world_entities *we,
                                            struct swat3_submodel_xfm *xfms, size_t nxfms,
                                            float frac)
{
  if (!we || !xfms)
    return;
  frac = clamp(frac, 0, 1);
  for (size_t i = 0; i < we->count && i < SWAT3_WORLD_MAX_ENTITIES; ++i) {
    const struct swat3_world_entity *e = &we->entities[i];
    if (e->submodel < 0 || (size_t)e->submodel >= nxfms)
      continue;
    struct swat3_submodel_xfm *xfm = &xfms[e->submodel];
    switch (e->kind) {
    case SWAT3_WORLD_MOVER:
      xfm->offset = scale(e->data.mover.travel, lerp(e->prev_progress, e->progress, frac));
      break;
    case SWAT3_WORLD_FAN:
    case SWAT3_WORLD_DISCO:
      xfm->hinge = e->pos;
      xfm->axis = e->dir;
      xfm->yaw_deg = wrap_yaw(e->prev_yaw + (e->yaw - e->prev_yaw) * frac);
      break;
    case SWAT3_WORLD_SWING_DOOR:
      xfm->hinge = e->pos;
      xfm->yaw_deg = lerp(e->prev_yaw, e->yaw, frac);
      break;
    case SWAT3_WORLD_CAMERA:
      xfm->hinge = e->pos;
      xfm->has_pitch = 1;
      xfm->axis = camera_pitch_axis(e->yaw_rad);
      xfm->yaw_deg = lerp(e->prev_yaw, e->yaw, frac);
      xfm->pitch_deg = lerp(e->prev_pitch, e->pitch, frac);
      break;
    default:
      break;
    }
  }
}

static void insert_light(struct swat3_dlight *out, unsigned *count, unsigned first,
                         unsigned max_count, vec3 cam_pos, struct swat3_dlight light)
{
  vec3 delta = sub(light.pos, cam_pos);
  float distance_sq = dot(delta, delta);
  float range = light.radius + 420.f;
  if (distance_sq > range * range)
    return;
  unsigned i = *count;
  while (i > first) {
    delta = sub(out[i - 1].pos, cam_pos);
    if (dot(delta, delta) <= distance_sq)
      break;
    if (i < max_count)
      out[i] = out[i - 1];
    --i;
  }
  if (i < max_count) {
    out[i] = light;
    if (*count < max_count)
      ++*count;
  }
}

static vec3 cross(vec3 a, vec3 b)
{
  return (vec3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

void swat3_world_entities_collect_dlights(const struct swat3_world_entities *we,
                                         vec3 cam_pos, struct swat3_dlight *out,
                                         unsigned *count, unsigned max_count)
{
  if (!we || !out || !count)
    return;
  unsigned first = *count;
  if (first >= max_count)
    return;

  for (size_t i = 0; i < we->count && i < SWAT3_WORLD_MAX_ENTITIES; ++i) {
    const struct swat3_world_entity *e = &we->entities[i];
    if (e->kind == SWAT3_WORLD_LIT_ACTOR && e->active && e->data.light.range > 0) {
      insert_light(out, count, first, max_count, cam_pos, (struct swat3_dlight){
        e->pos, e->data.light.range, e->color.x, e->color.y, e->color.z
      });
    } else if (e->kind == SWAT3_WORLD_CAMERA && e->active && !e->destroyed && !(e->flags & 1u)) {
      vec3 pos = add(e->pos, scale(camera_dir(e), 48));
      insert_light(out, count, first, max_count, cam_pos, (struct swat3_dlight){
        pos, 128, e->color.x, e->color.y, e->color.z
      });
    } else if (e->kind == SWAT3_WORLD_DISCO && fabsf(e->velocity) > 1.0f) {
      vec3 axis = unit(e->dir, (vec3){0, 1, 0});
      vec3 ref = fabsf(axis.y) < 0.9f ? (vec3){0, 1, 0} : (vec3){0, 0, 1};
      vec3 u = unit(cross(axis, ref), (vec3){1, 0, 0});
      vec3 v = cross(axis, u);
      float yaw = e->yaw * RAD;
      vec3 offset = scale(add(scale(u, cosf(yaw)), scale(v, sinf(yaw))), 64);
      insert_light(out, count, first, max_count, cam_pos, (struct swat3_dlight){
        add(e->pos, offset), 96, 1, 0.2f, 0.45f
      });
      insert_light(out, count, first, max_count, cam_pos, (struct swat3_dlight){
        sub(e->pos, offset), 96, 0.25f, 0.45f, 1
      });
    }
  }

  for (size_t i = 0; i < we->nbursts && i < SWAT3_WORLD_MAX_BURSTS; ++i) {
    const struct swat3_world_fx_burst *burst = &we->bursts[i];
    if (!burst->ttl_ticks || (burst->kind != SWAT3_WORLD_FX_EXPLOSION &&
                             burst->kind != SWAT3_WORLD_FX_SPARK))
      continue;
    float fade = burst->max_ticks ? (float)burst->ttl_ticks / burst->max_ticks : 1;
    insert_light(out, count, first, max_count, cam_pos, (struct swat3_dlight){
      burst->pos, burst->radius, burst->r * fade, burst->g * fade, burst->b * fade
    });
  }
}
