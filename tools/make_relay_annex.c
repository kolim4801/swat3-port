/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "asset_writer.h"

#include "map_fixture.h"

#define FLOOR(x0, x1, cell, tint) \
  {MAP_MATERIAL("floor"), {0,1,0}, {{x0,0,-144},{x1,0,-144},{x1,0,144},{x0,0,144}}, tint, cell, 80}
#define ROOF(x0, x1, cell, tint) \
  {MAP_MATERIAL("ceiling"), {0,-1,0}, {{x0,120,-144},{x0,120,144},{x1,120,144},{x1,120,-144}}, tint, cell, 96}
#define XWALL(x, y0, y1, z0, z1, nx, cell, tint) \
  {MAP_MATERIAL("panel"), {nx,0,0}, {{x,y0,z0},{x,y1,z0},{x,y1,z1},{x,y0,z1}}, tint, cell, 120}
#define ZWALL(z, x0, x1, nz, cell, tint) \
  {MAP_MATERIAL("concrete"), {0,0,nz}, {{x0,0,z},{x1,0,z},{x1,120,z},{x0,120,z}}, tint, cell, 120}

static const struct face world[] = {
  FLOOR(-256, 0, 0, 0xc5cdd5ff),
  ROOF(-256, 0, 0, 0xcad1dcff),
  XWALL(-256, 0, 120, -144, 144, 1, 0, 0xc0ccdbff),
  ZWALL(-144, -256, 0, 1, 0, 0xb3becaff),
  ZWALL(144, -256, 0, -1, 0, 0xb9c6d0ff),
  XWALL(0, 0, 120, -144, -40, -1, 0, 0xc4d5e1ff),
  XWALL(0, 0, 120, 40, 144, -1, 0, 0xc4d5e1ff),
  XWALL(0, 94, 120, -40, 40, -1, 0, 0xc4d5e1ff),
  FLOOR(0, 256, 1, 0xe1d2bcff),
  ROOF(0, 256, 1, 0xd9d7c5ff),
  XWALL(256, 0, 120, -144, 144, -1, 1, 0xd6cbb7ff),
  ZWALL(-144, 0, 256, 1, 1, 0xd3c3b0ff),
  ZWALL(144, 0, 256, -1, 1, 0xd7cabaff)
};

static const struct map_fixture fixtures[] = {
  {174, 0, 66, 228, 69, 124, MAP_MATERIAL("rack"), 0xe2d9c7ff, 1},
  {172, 69, 65, 230, 73, 125, MAP_MATERIAL("steel"), 0xcfb89dff, 1},
  {-223, 0, -123, -182, 31, -66, MAP_MATERIAL("steel"), 0xc4ccd2ff, 0},
  {-227, 31, -126, -178, 39, -62, MAP_MATERIAL("console"), 0xc4d2deff, 0},
};

static const struct face door[] = {
  {MAP_MATERIAL("door"), {-1,0,0}, {{0,0,-40},{0,94,-40},{0,94,40},{0,0,40}},
   0xe5d2baff, UINT32_MAX, 0}
};

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

struct property { const char *key, *value; };
struct entity { int model; struct property properties[8]; };

#define COOP_START(point, entry) \
  {-1, {{"classname", "coop_start"}, {"origin", point}, {"Entry", entry}}}

static const struct entity entities[] = {
  {0, {{"classname", "worldspawn"},
       {"EntryRadio", "Dispatch: Technician at the relay room. Report their status."}}},
  {-1, {{"classname", "cell"}, {"targetname", "dispatch"}, {"cell_index", "0"},
        {"origin", "-128 40 0"}, {"NoiseLevel", "0"}, {"SoundEnvironment", "field_dry"}}},
  {-1, {{"classname", "cell"}, {"targetname", "relay"}, {"cell_index", "1"},
        {"origin", "128 40 0"}, {"NoiseLevel", "5"}, {"UseFlashlight", "1"}, {"SoundEnvironment", "field_service"}}},
  {1, {{"classname", "Door"}, {"origin", "0 0 -40"}, {"origin2", "0 0 40"},
       {"MaxAngle", "90"}}},
  {-1, {{"classname", "swt_start"}, {"origin", "-104 0 0"}, {"angle", "0"},
        {"EntryPort", "0"}, {"Position", "0"}}},
  {-1, {{"classname", "coop_start"}, {"origin", "-224 0 0"}}},
  {-1, {{"classname", "coop_start"}, {"origin", "-220 0 52"}}},
  {-1, {{"classname", "coop_start"}, {"origin", "-183 0 66"}}},
  {-1, {{"classname", "coop_start"}, {"origin", "-142 0 74"}}},
  {-1, {{"classname", "coop_start"}, {"origin", "-112 0 -62"}}},
  {-1, {{"classname", "char_start"}, {"origin", "134 0 6"}, {"angle", "180"},
        {"targetname", "Relay technician"}, {"Type", "2"}, {"Friendly", "1"}}}
};

#include "switchyard_scene.h"
#include "cooling_scene.h"
#include "telemetry_scene.h"
#include "freight_scene.h"
#include "signal_scene.h"
#include "generator_scene.h"
#include "east_gate_scene.h"

struct scene_layout {
  const struct face *world, *doors;
  size_t nworld, ndoors;
  const struct map_fixture *fixtures;
  size_t nfixtures;
  const struct entity *entities;
  size_t nentities;
  float upper_deck_y;
  const struct face *device;
};

static const struct scene_layout relay_layout = {
  world, door, COUNT(world), COUNT(door), fixtures, COUNT(fixtures), entities, COUNT(entities), 0, NULL
};
static const struct scene_layout switch_layout = {
  switch_world, switch_doors, COUNT(switch_world), COUNT(switch_doors),
  switch_fixtures, COUNT(switch_fixtures), switch_entities, COUNT(switch_entities), 0, NULL
};

static const struct scene_layout cooling_layout = {
  cooling_world, cooling_doors, COUNT(cooling_world), COUNT(cooling_doors),
  cooling_fixtures, COUNT(cooling_fixtures), cooling_entities, COUNT(cooling_entities), 0, NULL
};

static const struct scene_layout telemetry_layout = {
  telemetry_world, telemetry_doors, COUNT(telemetry_world), COUNT(telemetry_doors),
  telemetry_fixtures, COUNT(telemetry_fixtures), telemetry_entities, COUNT(telemetry_entities), 144, NULL
};

static const struct scene_layout freight_layout = {
  freight_world, freight_doors, COUNT(freight_world), COUNT(freight_doors),
  freight_fixtures, COUNT(freight_fixtures), freight_entities, COUNT(freight_entities), 0, NULL
};

static const struct scene_layout signal_layout = {
  signal_world, signal_doors, COUNT(signal_world), COUNT(signal_doors),
  signal_fixtures, COUNT(signal_fixtures), signal_entities, COUNT(signal_entities), 0, NULL
};

static const struct scene_layout generator_layout = {
  generator_world, generator_doors, COUNT(generator_world), COUNT(generator_doors),
  generator_fixtures, COUNT(generator_fixtures), generator_entities, COUNT(generator_entities),
  0, &generator_switch
};

static const struct scene_layout gate_layout = {
  gate_world, gate_doors, COUNT(gate_world), COUNT(gate_doors),
  gate_fixtures, COUNT(gate_fixtures), gate_entities, COUNT(gate_entities), 0, NULL
};

#include "briefing_map.h"

static void patch_u32(struct writer *w, size_t offset, uint32_t v)
{
  size_t end = w->end;
  w->end = offset;
  u32(w, v);
  w->end = end;
}

static void point(struct writer *w, struct vec3 p)
{
  f32(w, p.x);
  f32(w, p.y);
  f32(w, p.z);
}

static uint32_t mesh(struct writer *w, const struct face *faces, size_t count)
{
  size_t start = w->end;
  u32(w, 0);
  u32(w, (uint32_t)(count * 4)); /* vertices */
  u32(w, (uint32_t)(count * 4)); /* one UV per authored corner */
  u32(w, (uint32_t)(count * 4)); /* corners */
  u32(w, (uint32_t)count);       /* planes */
  u32(w, 0);                      /* no BSP traversal required */
  u32(w, (uint32_t)count);       /* faces */
  zeroes(w, 12);

  for (size_t i = 0; i < count; i++) {
    const struct face *f = &faces[i];
    size_t name_len = strlen(f->material);
    bytes(w, f->material, name_len);
    zeroes(w, 32 - name_len);
    zeroes(w, 10);
    u16(w, 255);
    zeroes(w, 4);
    u16(w, 128);
    u16(w, 128);
    u32(w, (uint32_t)(4 * i));
    u16(w, (uint16_t)i);
    u16(w, 4);
    u32(w, 1); /* one vertex color layer */
    u32(w, f->cell);
    u32(w, 0);
    uint8_t rgba[] = {(uint8_t)(f->color >> 24), (uint8_t)(f->color >> 16),
                      (uint8_t)(f->color >> 8), (uint8_t)f->color};
    for (int vertex = 0; vertex < 4; vertex++)
      bytes(w, rgba, sizeof rgba);
  }
  for (size_t i = 0; i < count; i++) {
    const struct face *f = &faces[i];
    struct vec3 n = f->normal;
    point(w, n);
    f32(w, n.x * f->corners[0].x + n.y * f->corners[0].y + n.z * f->corners[0].z);
  }
  for (size_t i = 0; i < count; i++)
    for (int vertex = 0; vertex < 4; vertex++)
      point(w, faces[i].corners[vertex]);
  for (size_t i = 0; i < count; i++) {
    const struct face *f = &faces[i];
    static const float fitted[4][2] = {{.01f,.99f},{.01f,.01f},{.99f,.01f},{.99f,.99f}};
    for (unsigned k = 0; k < 4; k++) {
      struct vec3 p = f->corners[k];
      float u = fitted[k][0], v = fitted[k][1];
      if (f->span > 0) {
        u = (f->normal.x != 0 ? p.z : p.x) / f->span;
        v = (f->normal.y != 0 ? p.z : -p.y) / f->span;
      }
      f32(w, u);
      f32(w, v);
    }
  }
  for (size_t i = 0; i < count * 4; i++)
    u32(w, (uint32_t)i);
  for (size_t i = 0; i < count * 4; i++)
    u32(w, (uint32_t)i);

  uint32_t len = (uint32_t)(w->end - start);
  patch_u32(w, start + 0x24, len);
  return len;
}

static void build_scene(struct writer *w, const struct scene_layout *layout)
{
  struct face assembled[128];
  size_t nfaces = layout->nworld + 6 * layout->nfixtures;
  if (nfaces > COUNT(assembled)) {
    w->failed = 1;
    return;
  }
  bytes(w, "NCSM", 4);
  u32(w, 0x10d);
  zeroes(w, 0x98 - w->end);
  patch_u32(w, 0x0c, (uint32_t)layout->nentities);
  patch_u32(w, 0x14, 0x98);
  memcpy(assembled, layout->world, layout->nworld * sizeof *assembled);
  for (size_t i = 0; i < layout->nfixtures; i++)
    fixture_faces(assembled + layout->nworld + i * 6, &layout->fixtures[i]);
  patch_u32(w, 0x18, mesh(w, assembled, nfaces));
  size_t brushes = w->end;
  patch_u32(w, 0x1c, (uint32_t)brushes);
  for (size_t i = 0; i < layout->ndoors; i++)
    mesh(w, layout->doors + i, 1);
  if (layout->device) mesh(w, layout->device, 1);
  patch_u32(w, 0x20, (uint32_t)(w->end - brushes));
  patch_u32(w, 0x28, (uint32_t)w->end);
  for (size_t i = 0; i < layout->nentities; i++) {
    const struct entity *e = &layout->entities[i];
    uint32_t n = 0;
    while (n < COUNT(e->properties) && e->properties[n].key)
      n++;
    u32(w, n);
    u32(w, (uint32_t)e->model);
    for (uint32_t j = 0; j < n; j++) {
      const struct property *p = &e->properties[j];
      size_t keys = strlen(p->key) + 1, values = strlen(p->value) + 1;
      u16(w, (uint16_t)keys);
      u16(w, (uint16_t)values);
      bytes(w, p->key, keys);
      bytes(w, p->value, values);
    }
  }
}

static int write_cue(const char *dir, const char *name, int cue)
{
  char path[1024];
  int length = snprintf(path, sizeof path, "%s/%s.wav", dir, name);
  if (length < 0 || (size_t)length >= sizeof path)
    return 1;
  struct writer wave = {0};
  uint32_t count = 1200u;
  if (cue == 2) count = 2100u;
  if (cue == 3) count = 22050u;
  bytes(&wave, "RIFF", 4);
  u32(&wave, 36 + 2 * count);
  bytes(&wave, "WAVEfmt ", 8);
  u32(&wave, 16);
  u16(&wave, 1); /* PCM */
  u16(&wave, 1); /* mono */
  u32(&wave, 22050);
  u32(&wave, 44100);
  u16(&wave, 2);
  u16(&wave, 16);
  bytes(&wave, "data", 4);
  u32(&wave, 2 * count);
  uint32_t noise = 0x908b4e83u;
  for (uint32_t i = 0; i < count; i++) {
    if (cue == 3) {
      /* 50 Hz and 150 Hz components, with a continuous loop boundary. */
      int low = (int)(i % 441u);
      int high = (int)(i % 147u);
      if (low > 220) low = 441 - low;
      if (high > 73) high = 147 - high;
      int sample = 19 * (low - 110) + 17 * (high - 36);
      u16(&wave, (uint16_t)(int16_t)sample);
      continue;
    }
    noise = 1664525u * noise + 1013904223u;
    int signal = (int)(noise >> 24) - 128;
    int ring = (i % (cue == 2 ? 57u : 105u)) < 24u ? 70 : -70;
    int envelope = (int)(count - i);
    int sample = (signal + ring) * envelope / (cue == 1 ? 90 : 34);
    u16(&wave, (uint16_t)(int16_t)sample);
  }
  return wave.failed || write_file(path, &wave);
}

int main(int argc, char **argv)
{
  const struct scene_layout *layout = &relay_layout;
  if (argc >= 4) {
    if (!strcmp(argv[3], "switchyard")) layout = &switch_layout;
    else if (!strcmp(argv[3], "cooling")) layout = &cooling_layout;
    else if (!strcmp(argv[3], "telemetry")) layout = &telemetry_layout;
    else if (!strcmp(argv[3], "freight")) layout = &freight_layout;
    else if (!strcmp(argv[3], "signalvault")) layout = &signal_layout;
    else if (!strcmp(argv[3], "generator")) layout = &generator_layout;
    else if (!strcmp(argv[3], "eastgate")) layout = &gate_layout;
    else if (strcmp(argv[3], "relayannex")) layout = NULL;
  }
  if (argc < 3 || argc > 5 || !layout) {
    fprintf(stderr, "Usage: %s output.scn sound-directory [map [briefing.bmp]]\n", argv[0]);
    return 2;
  }
  struct writer scene = {0};
  build_scene(&scene, layout);
  if (scene.failed) {
    fputs("Authored scene exceeds the writer capacity\n", stderr);
    return 1;
  }
  if (write_file(argv[1], &scene) || (argc == 5 && make_briefing_map(argv[4], layout)))
    return 1;
  if (layout == &generator_layout)
    return write_cue(argv[2], "GeneratorLoop", 3);
  if (layout != &relay_layout)
    return 0;
  return write_cue(argv[2], "Movement_HardwoodFloor_1", 0) ||
         write_cue(argv[2], "Movement_RugOverWood_1", 1) ||
         write_cue(argv[2], "Structural_FrontDoorOpen_1", 2);
}
