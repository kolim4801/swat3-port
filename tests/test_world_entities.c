/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "render/raster3d.h"
#include "sim/sim.h"
#include "sim/world_entities.h"

/* Keep the checks and the API calls they exercise enabled in release builds. */
#undef NDEBUG
#include <assert.h>
#include <string.h>

#define KV(k, v) { (k), (v), (uint16_t)(sizeof(k)-1), (uint16_t)(sizeof(v)-1) }
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define ENTITY(model, pairs) { (model), COUNT(pairs), (pairs) }

static void test_shootable_explosion(void)
{
  struct swat3_scn_kv pipe_a[] = {
    KV("classname", "Info_Explosion"), KV("TargetName", "pipe_a"),
    KV("Target", "alarm_a"), KV("origin", "0 16 0"),
    KV("Damage", "25"), KV("Radius", "128"), KV("spawnflags", "4")
  };
  struct swat3_scn_kv pipe_b[] = {
    KV("classname", "Info_Explosion"), KV("TargetName", "pipe_b"),
    KV("Target", "alarm_b"), KV("origin", "64 16 0"),
    KV("Damage", "20"), KV("Radius", "128"), KV("spawnflags", "4")
  };
  struct swat3_scn_entity entities[] = { ENTITY(0, pipe_a), ENTITY(0, pipe_b) };
  struct swat3_scn scn = { .nentities = COUNT(entities), .entities = entities };
  static struct swat3_world_entities we;
  struct swat3_sim sim = {0};
  swat3_world_entities_collect(&we, &scn);
  sim.loaded = 1;
  sim.player.pos = (struct swat3_vec3){0, 16, 0};
  sim.player.health = 100;

  const struct swat3_vec3 hit = {0, 16, 0};
  assert(swat3_world_entities_bullet_hit(&we, hit, 1.0f) == 1);
  assert(we.entities[0].destroyed == 1);
  assert(we.entities[0].active == 0);
  assert(we.entities[0].state == 1);
  assert(swat3_world_entities_bullet_hit(&we, hit, 1.0f) == 0);

  char fired[4][SWAT3_WORLD_TARGET_CAP] = {0};
  size_t nfired = 0;
  swat3_world_entities_step(&we, &sim, fired, &nfired, 0);
  assert(sim.player.health < 100);
  assert(we.entities[0].state == 2);
  assert(nfired == 0);

  int hp_after = sim.player.health;
  swat3_world_entities_step(&we, &sim, fired, &nfired, COUNT(fired));
  assert(sim.player.health == hp_after);
  assert(we.entities[0].state == 0);
  assert(nfired == 1);
  assert(strcmp(fired[0], "alarm_a") == 0);

  assert(swat3_world_entities_trigger(&we, &sim, "pipe_b", SWAT3_WORLD_ON) == 1);
  assert(we.entities[1].destroyed == 1);
  assert(we.entities[1].state == 2);
  assert(swat3_world_entities_trigger(&we, &sim, "pipe_b", SWAT3_WORLD_ON) == 0);
  nfired = 0;
  swat3_world_entities_step(&we, &sim, fired, &nfired, COUNT(fired));
  assert(we.entities[1].state == 0);
  assert(nfired == 1);
  assert(strcmp(fired[0], "alarm_b") == 0);

  struct swat3_world_entities_snap snap;
  swat3_world_entities_save_snap(&we, &snap);
  snap.items[0].destroyed = 0;
  snap.items[0].state = 1;
  assert(swat3_world_entities_load_snap(&we, &snap) == -1);
}

static void test_brush_camera_ray_slabs(void)
{
  static struct swat3_world_entities we;
  we.count = 2;
  we.entities[0] = (struct swat3_world_entity){
    .kind = SWAT3_WORLD_CAMERA, .submodel = 0, .active = 1,
    .bmin = {4, 0, -1}, .bmax = {6, 2, 1}
  };
  we.entities[1] = we.entities[0];
  we.entities[1].bmin.x = we.entities[1].bmax.x = 2;

  const struct swat3_vec3 left = {0, 0, 0}, right = {8, 0, 0};
  const struct swat3_vec3 before = {1, 0, 0}, edge = {2, 0, 0};
  assert(swat3_world_entities_bullet_ray(&we, left, before, 0) == 0);
  assert(swat3_world_entities_bullet_ray(&we, left, edge, 0) == 1);
  assert(!we.entities[0].destroyed && we.entities[1].destroyed);

  we.entities[1].destroyed = 0;
  we.entities[1].active = 1;
  assert(swat3_world_entities_bullet_ray(&we, right, left, 0) == 1);
  assert(we.entities[0].destroyed && !we.entities[1].destroyed);
}

static void test_camera_wall_occlusion(void)
{
  struct swat3_scn_kv camera[] = {
    KV("classname", "SecurityCam"), KV("origin", "0 64 0"),
    KV("Target", "alarm"), KV("LightCone", "120"), KV("spawnflags", "4")
  };
  struct swat3_scn_entity entity = ENTITY(0, camera);
  static struct swat3_plane plane = { .nx = 1, .dist = 32 };
  static struct swat3_scn_poly wall = {
    .tex_name = "concrete", .alpha = 255, .num_verts = 4
  };
  static struct swat3_vec3 verts[] = {
    {32, 16, -24}, {32, 56, -24}, {32, 56, 24}, {32, 16, 24}
  };
  static uint32_t indices[] = {0, 1, 2, 3};
  static struct swat3_sim sim = {
    .loaded = 1,
    .scn = {
      .nplanes = 1, .planes = &plane, .npolys = 1, .polys = &wall,
      .nverts = COUNT(verts), .verts = verts,
      .ncorners = COUNT(indices), .indices = indices
    }
  };
  static struct swat3_world_entities we;
  const struct swat3_scn scn = { .nentities = 1, .entities = &entity };
  char fired[1][SWAT3_WORLD_TARGET_CAP];

  for (int remote = 0; remote <= 1; ++remote) {
    sim.player.health = remote ? 0 : 100;
    sim.nnpcs = remote ? 1u : 0u;
    sim.npcs[0].active = 1;
    sim.npcs[0].role = SWAT3_ROLE_OFFICER;
    sim.npcs[0].health = 100;
    struct swat3_vec3 *pos = remote ? &sim.npcs[0].pos : &sim.player.pos;
    *pos = (struct swat3_vec3){64, 0, 0};
    swat3_world_entities_collect(&we, &scn);

    size_t nfired = 0;
    swat3_world_entities_step(&we, &sim, fired, &nfired, COUNT(fired));
    assert(nfired == 0);

    pos->y = 64;
    swat3_world_entities_step(&we, &sim, fired, &nfired, COUNT(fired));
    assert(nfired == 1 && strcmp(fired[0], "alarm") == 0);
  }
}

int main(void)
{
  struct swat3_scn_kv mover[] = {
    KV("classname", "Mover"), KV("TargetName", "lift"), KV("State", "1")
  };
  struct swat3_scn_kv fan[] = {
    KV("classname", "fan"), KV("TargetName", "vent"), KV("State", "2"),
    KV("RotationAxis", "1 0 0")
  };
  struct swat3_scn_kv disco[] = {
    KV("classname", "DiscoBall"), KV("State", "2")
  };
  struct swat3_scn_kv door[] = { KV("classname", "SwingDoor") };
  struct swat3_scn_kv camera[] = {
    KV("classname", "SecurityCam"), KV("origin", "-64 16 -16"),
    KV("Target", "camera_alarm"), KV("spawnflags", "4")
  };
  struct swat3_scn_kv zapper[] = {
    KV("classname", "Zapper"), KV("origin", "-32 16 0"), KV("FireDelay", "0")
  };
  struct swat3_scn_kv explosion[] = {
    KV("classname", "Info_Explosion"), KV("TargetName", "blast"),
    KV("origin", "0 16 0"), KV("Damage", "20")
  };
  struct swat3_scn_kv effect[] = {
    KV("classname", "Info_Effect"), KV("TargetName", "effect")
  };
  struct swat3_scn_kv launcher[] = {
    KV("classname", "Launcher"), KV("TargetName", "launch")
  };
  struct swat3_scn_kv rain[] = { KV("classname", "Rain") };
  struct swat3_scn_kv rat[] = {
    KV("classname", "Rat"), KV("origin", "200 0 0")
  };
  struct swat3_scn_kv light[] = {
    KV("classname", "LitActor"), KV("TargetName", "lamp"),
    KV("LightEnabled", "2")
  };

  struct swat3_scn_entity entities[] = {
    ENTITY(1, mover), ENTITY(2, fan), ENTITY(3, disco), ENTITY(4, door),
    ENTITY(5, camera), ENTITY(6, zapper), ENTITY(0, explosion),
    ENTITY(0, effect), ENTITY(0, launcher), ENTITY(0, rain), ENTITY(0, rat),
    ENTITY(0, light)
  };
  struct swat3_scn_submodel subs[6] = {0};
  for (size_t i = 0; i < COUNT(subs); ++i) {
    subs[i].bmin = (struct swat3_vec3){-20, 0, -20};
    subs[i].bmax = (struct swat3_vec3){20, 16, 20};
  }
  subs[3].bmax.y = 48;
  subs[4].bmin = (struct swat3_vec3){-84, 8, -36};
  subs[4].bmax = (struct swat3_vec3){-44, 24, 4};
  struct swat3_scn scn = {
    .nsubmodels = COUNT(subs), .submodels = subs,
    .nentities = COUNT(entities), .entities = entities
  };
  static struct swat3_world_entities we;
  static struct swat3_sim sim;
  sim.loaded = 1;
  sim.player.pos = (struct swat3_vec3){0, 16, 0};
  sim.player.health = 100;

  swat3_world_entities_collect(&we, &scn);
  assert(we.count == 12);
  for (size_t i = 0; i < we.count; ++i)
    assert(we.entities[i].kind == (enum swat3_world_kind)i);

  const struct swat3_world_entity *lift = &we.entities[SWAT3_WORLD_MOVER];
  const struct swat3_world_entity *vent = &we.entities[SWAT3_WORLD_FAN];
  const struct swat3_world_entity *ball = &we.entities[SWAT3_WORLD_DISCO];
  const struct swat3_world_entity *swing = &we.entities[SWAT3_WORLD_SWING_DOOR];
  const struct swat3_world_entity *cam = &we.entities[SWAT3_WORLD_CAMERA];
  const struct swat3_world_entity *rodent = &we.entities[SWAT3_WORLD_RAT];

  char fired[8][SWAT3_WORLD_TARGET_CAP] = {0};
  size_t nfired = 0;
  swat3_world_entities_step(&we, &sim, fired, &nfired, COUNT(fired));
  assert(lift->progress > 0);
  assert(sim.player.pos.y > subs[0].bmax.y);
  assert(vent->yaw != 0 && ball->yaw != 0);
  assert(swing->yaw != 0);
  assert(cam->alerted && cam->yaw > 0 && cam->pitch > 0);
  assert(nfired == 1 && strcmp(fired[0], "camera_alarm") == 0);
  assert(sim.player.health == 90);
  assert(rodent->pos.x != rodent->home_pos.x ||
         rodent->pos.z != rodent->home_pos.z);

  struct swat3_submodel_xfm xfms[6] = {0};
  swat3_world_entities_fill_submodel_xfms(&we, xfms, COUNT(xfms), 1.0f);
  assert(xfms[0].offset.y > 0);
  assert(sim.player.pos.y == subs[0].bmax.y + xfms[0].offset.y);
  assert(xfms[1].yaw_deg == vent->yaw && xfms[1].axis.x == 1.0f);
  assert(xfms[2].yaw_deg == ball->yaw && xfms[2].axis.y == 1.0f);
  assert(xfms[3].yaw_deg == swing->yaw);
  assert(xfms[4].yaw_deg == cam->yaw && xfms[4].pitch_deg == cam->pitch);

  assert(swat3_world_entities_trigger(&we, &sim, "lift", SWAT3_WORLD_TOGGLE) == 1);
  assert(lift->state == 0);
  assert(swat3_world_entities_trigger(&we, &sim, "lift", SWAT3_WORLD_TOGGLE) == 1);
  assert(lift->state == 1);
  assert(swat3_world_entities_trigger(&we, &sim, "vent", SWAT3_WORLD_TOGGLE) == 1);
  assert(vent->state == 3);
  assert(swat3_world_entities_trigger(&we, &sim, "vent", SWAT3_WORLD_TOGGLE) == 1);
  assert(vent->state == 1);

  assert(!we.entities[SWAT3_WORLD_EFFECT].active);
  assert(swat3_world_entities_trigger(&we, &sim, "effect", SWAT3_WORLD_TOGGLE) == 1);
  assert(we.entities[SWAT3_WORLD_EFFECT].active);
  assert(!we.entities[SWAT3_WORLD_LIT_ACTOR].active);
  assert(swat3_world_entities_trigger(&we, &sim, "lamp", SWAT3_WORLD_TOGGLE) == 1);
  assert(we.entities[SWAT3_WORLD_LIT_ACTOR].active);

  int health = sim.player.health;
  size_t nbursts = we.nbursts;
  assert(swat3_world_entities_trigger(&we, &sim, "blast", SWAT3_WORLD_TOGGLE) == 1);
  assert(sim.player.health < health);
  assert(we.nbursts == nbursts + 1);
  assert(we.bursts[nbursts].kind == SWAT3_WORLD_FX_EXPLOSION);

  nbursts = we.nbursts;
  assert(swat3_world_entities_trigger(&we, &sim, "launch", SWAT3_WORLD_TOGGLE) == 1);
  assert(we.nbursts == nbursts + 1);
  assert(we.bursts[nbursts].kind == SWAT3_WORLD_FX_PUFF);

  assert(cam->active && !cam->destroyed);
  assert(swat3_world_entities_bullet_hit(&we, cam->pos, 1.0f) == 1);
  assert(cam->destroyed && !cam->active);

  struct swat3_dlight lights[8] = {0};
  unsigned nlights = 0;
  swat3_world_entities_collect_dlights(&we, sim.player.pos, lights, &nlights,
                                      COUNT(lights));
  assert(nlights >= 1);
  test_shootable_explosion();
  test_brush_camera_ray_slabs();
  test_camera_wall_occlusion();
  return 0;
}
