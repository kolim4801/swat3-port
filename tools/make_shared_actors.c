/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Original Y-up character kit. Parts taper around an eight-sided profile.
 * Art coordinates are world units and the character faces local -Z. */
#include "asset_writer.h"
#include <math.h>
#include <stdlib.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

enum joint {
  ROOT, TORSO, HEAD, SHOULDER_L, ELBOW_L, SHOULDER_R, ELBOW_R,
  HIP_L, KNEE_L, HIP_R, KNEE_R, JOINTS
};
struct point3 { float x, y, z; };
struct joint_def { const char *name; uint16_t parent; struct point3 pivot; };
static const struct joint_def rig[JOINTS] = {
  [ROOT] = {"root", UINT16_MAX, {0,0,0}},
  [TORSO] = {"torso", ROOT, {0,33,0}},
  [HEAD] = {"head", TORSO, {0,57,0}},
  [SHOULDER_L] = {"shoulder_l", TORSO, {-10.5f,51,0}},
  [ELBOW_L] = {"elbow_l", SHOULDER_L, {-14,40,-1}},
  [SHOULDER_R] = {"shoulder_r", TORSO, {10.5f,51,0}},
  [ELBOW_R] = {"elbow_r", SHOULDER_R, {14,40,-1}},
  [HIP_L] = {"hip_l", ROOT, {-5,34,0}},
  [KNEE_L] = {"knee_l", HIP_L, {-5,17,0}},
  [HIP_R] = {"hip_r", ROOT, {5,34,0}},
  [KNEE_R] = {"knee_r", HIP_R, {5,17,0}},
};

enum material { CLOTH, LEGS, TRIM, SOLE, SKIN, SHELL, ACCENT, VISOR, FACE, ARMOR, MATERIALS };
static const char *const material_names[MATERIALS] = {
  "cloth", "legs", "trim", "sole", "skin", "shell", "accent", "visor", "face", "armor"
};
enum role { OFFICER, CIVILIAN, SUSPECT, ROLES };
static const char *const role_names[ROLES] = {"officer", "civilian", "suspect"};
static const uint32_t colors[ROLES][MATERIALS] = {
  {0x31414c,0x404a51,0x333d42,0x21272c,0xa77359,0x303d43,
   0x73aeb0,0x364b50,0xa77359,0x3a4b54},
  {0x526a73,0x3c4852,0x4b514e,0x363531,0xc08e68,0x45372e,
   0xe3aa51,0xc2c5b8,0xc08e68,0x5b6866},
  {0x805c4b,0x565850,0x484138,0x332b28,0x967050,0x56463f,
   0xaa9b83,0x9f8f78,0x967050,0x60554d},
};
struct part {
  uint16_t joint, material;
  float x, z, bottom, top;
  float lower_x, lower_z, upper_x, upper_z;
};
#define PART(j,m,x,z,lo,hi,x0,z0,x1,z1) {j,m,x,z,lo,hi,x0,z0,x1,z1}

#include "shared_gear_models.h"

static const struct part common[] = {
  PART(TORSO,LEGS, 0,0,31,38,8,5,9.5f,5.5f),
  PART(TORSO,CLOTH,0,0,35,56,8.5f,5.2f,10.4f,6.1f),
  PART(TORSO,TRIM, 0,.15f,54.8f,58.2f,4.0f,3.6f,3.6f,3.1f),
  PART(HEAD,SKIN, 0,.15f,54.5f,63,2.9f,2.65f,3.25f,2.95f),
  PART(HEAD,FACE, 0,0,60,70.2f,3.45f,3.32f,4.6f,4.42f),
  PART(HEAD,SKIN, 0,-4.02f,63,65.8f,1.02f,.84f,.57f,.46f),
  PART(HEAD,SHELL,0,.65f,66.5f,71,4.8f,4.7f,3.9f,3.6f),
  PART(TORSO,TRIM,0,0,32.5f,35.8f,9.6f,5.8f,9.6f,5.8f),
  PART(SHOULDER_L,CLOTH,-12,0,40,53,2.9f,2.9f,3.9f,4),
  PART(ELBOW_L,CLOTH,-14,-1.2f,30,41,2.2f,2.4f,2.8f,2.9f),
  PART(ELBOW_L,SKIN,-14,-1.3f,25.5f,31,2.1f,1.9f,2.3f,2.2f),
  PART(SHOULDER_R,CLOTH,12,0,40,53,2.9f,2.9f,3.9f,4),
  PART(ELBOW_R,CLOTH,14,-1.2f,30,41,2.2f,2.4f,2.8f,2.9f),
  PART(ELBOW_R,SKIN,14,-1.3f,25.5f,31,2.1f,1.9f,2.3f,2.2f),
  PART(HIP_L,LEGS,-5,0,16,35,3.6f,3.5f,4.5f,4.9f),
  PART(KNEE_L,LEGS,-5,0,5,18,3,2.8f,3.6f,3.7f),
  PART(KNEE_L,SOLE,-5,-2,0,7,3.2f,5,3,4.2f),
  PART(HIP_R,LEGS,5,0,16,35,3.6f,3.5f,4.5f,4.9f),
  PART(KNEE_R,LEGS,5,0,5,18,3,2.8f,3.6f,3.7f),
  PART(KNEE_R,SOLE,5,-2,0,7,3.2f,5,3,4.2f),
};

static const struct part officer[] = {
  PART(TORSO,ARMOR,0,-2,38,54,9,6.2f,9.9f,6.3f),
  PART(TORSO,ARMOR,0,6,39,53,7.1f,3.3f,7.8f,4.3f),
  PART(TORSO,TRIM,-5,-8.3f,38,44,2.3f,1.7f,2.4f,1.7f),
  PART(TORSO,TRIM,0,-8.4f,38,44,2.1f,1.7f,2.4f,1.7f),
  PART(TORSO,TRIM,5,-8.3f,38,44,2.3f,1.7f,2.4f,1.7f),
  PART(TORSO,ACCENT,0,-8.35f,47.8f,50,4.3f,.5f,4.3f,.5f),
  PART(HEAD,SHELL,0,.25f,65.6f,71.1f,5.75f,5.25f,5.08f,4.7f),
  PART(HEAD,SHELL,0,.25f,70.7f,73.4f,5.1f,4.72f,3.1f,3.3f),
  PART(HEAD,VISOR,0,-4.9f,64.1f,66.8f,4.28f,.75f,4.55f,.98f),
  PART(HEAD,TRIM,-4.44f,.56f,62.3f,66.8f,.45f,1.05f,.93f,2.05f),
  PART(HEAD,TRIM,4.44f,.56f,62.3f,66.8f,.45f,1.05f,.93f,2.05f),
  PART(SHOULDER_L,ACCENT,-14.4f,0,47,50,.7f,2.5f,.7f,2.5f),
  PART(SHOULDER_R,ACCENT,14.4f,0,47,50,.7f,2.5f,.7f,2.5f),
  PART(KNEE_L,TRIM,-5,-3.3f,12,18,2.5f,1.2f,2.7f,1.3f),
  PART(KNEE_R,TRIM,5,-3.3f,12,18,2.5f,1.2f,2.7f,1.3f),
};
static const struct part civilian[] = {
  PART(TORSO,ACCENT,-5,-5.7f,41,55,1.45f,.75f,1.8f,.9f),
  PART(TORSO,ACCENT,5,-5.7f,41,55,1.45f,.75f,1.8f,.9f),
  PART(TORSO,ACCENT,0,5.4f,42,46,8.5f,1.3f,9.2f,1.45f),
  PART(TORSO,VISOR,0,-6.1f,45,49,1.55f,.5f,1.6f,.5f),
};
static const struct part suspect[] = {
  PART(TORSO,SHELL,0,3.25f,49,57,5.1f,2.4f,3.8f,2.5f),
  PART(TORSO,TRIM,0,-5.2f,38,54,.42f,.7f,.37f,.9f),
  PART(TORSO,ACCENT,5,-5.4f,42,43.2f,2.2f,.55f,2.2f,.55f),
  PART(HEAD,TRIM,0,.8f,68,72,5,4.6f,4.4f,4.25f),
  PART(HEAD,TRIM,0,-3.5f,67.6f,68.8f,4,3.8f,4,3.8f),
};

static const struct {
  const struct part *parts;
  size_t count;
} equipment[ROLES] = {
  {officer, COUNT(officer)}, {civilian, COUNT(civilian)}, {suspect, COUNT(suspect)}
};

enum {
  SIDES = 8, NPOS = SIDES * 2, NTRIS = SIDES * 2 + (SIDES - 2) * 2,
  TEXTURE_EDGE = 64, DEFAULT_UVS = 4, FACE_UVS_PER_RING = SIDES + 1
};
static const uint8_t face_columns[FACE_UVS_PER_RING] = {1,33,38,42,47,52,56,60,62};
static const float outline[SIDES][2] = {
  {-.65f,-1},{.65f,-1},{1,-.65f},{1,.65f},
  {.65f,1},{-.65f,1},{-1,.65f},{-1,-.65f}
};

static const float body_outline[SIDES][2] = {
  {-.52f,-1},{.52f,-1},{1,-.48f},{1,.48f},
  {.52f,1},{-.52f,1},{-1,.48f},{-1,-.48f}
};

static void str16(struct writer *w, const char *str)
{
  u16(w, (uint16_t)strlen(str));
  bytes(w, str, strlen(str));
}

static void xyz(struct writer *w, struct point3 p)
{
  f32(w,p.x);
  f32(w,p.y);
  f32(w,p.z);
}

static void bone_table(struct writer *w, uint16_t count)
{
  u16(w, count);
  for (uint16_t i = 0; i < count; i++) {
    const struct joint_def *j = &rig[i];
    u16(w, i);
    str16(w, j->name);
    u16(w, j->parent);
    struct point3 p = j->pivot;
    if (j->parent != UINT16_MAX) {
      const struct point3 base = rig[j->parent].pivot;
      p.x -= base.x; p.y -= base.y; p.z -= base.z;
    }
    xyz(w, p);
    zeroes(w, 3 * sizeof(float));
    f32(w, 1);
  }
}

static void material_name(char name[32], enum role role, enum material material)
{
  snprintf(name, 32, "sp1_%s_%s.bmp", role_names[role], material_names[material]);
}

static void write_part_vertices(struct writer *w, const struct part *part)
{
  const struct point3 joint = rig[part->joint].pivot;
  const float (*profile)[2] = part->joint == ROOT ? outline : body_outline;
  for (unsigned h = 0; h < 2; h++) {
    float width = h ? part->upper_x : part->lower_x;
    float depth = h ? part->upper_z : part->lower_z;
    float y = h ? part->top : part->bottom;
    for (unsigned side = 0; side < SIDES; side++) {
      xyz(w, (struct point3){
        part->x + width * profile[side][0] - joint.x,
        y - joint.y, part->z + depth * profile[side][1] - joint.z});
    }
  }
}

struct triangle { uint16_t p[3], uv[3]; };

static void append_part_faces(struct triangle *tris, uint16_t p, int face)
{
  size_t t = 0;
  for (uint16_t i = 0; i < SIDES; i++) {
    uint16_t n = (i + 1) % SIDES;
    uint16_t a = face ? DEFAULT_UVS + i : 0;
    uint16_t b = face ? a + 1 : 1;
    uint16_t c = face ? a + FACE_UVS_PER_RING : 2;
    uint16_t d = face ? c + 1 : 3;
    tris[t++] = (struct triangle){{p+i,p+n,p+i+SIDES},{a,b,c}};
    tris[t++] = (struct triangle){{p+n,p+n+SIDES,p+i+SIDES},{b,d,c}};
  }
  /* Sample the upper back of the head for the caps. */
  uint16_t cap = face ? DEFAULT_UVS + FACE_UVS_PER_RING + 4 : 0;
  for (uint16_t i = 1; i + 1 < SIDES; i++) {
    tris[t++] = (struct triangle){{p,p+i+1,p+i},{cap,face ? cap : 3,face ? cap : 2}};
    tris[t++] = (struct triangle){{p+SIDES,p+i+SIDES,p+i+1+SIDES},{cap,face ? cap : 1,face ? cap : 3}};
  }
}

static void write_grip(struct writer *w, int hand)
{
  static const float display_axes[9] = {1,0,0,0,1,0,0,0,1};
  static const float hand_axes[9] = {-1,0,0,0,0,1,0,1,0};
  const float *axes = hand ? hand_axes : display_axes;
  str16(w, "Grip0");
  for (unsigned i = 0; i < 9; i++)
    f32(w, axes[i]);
  xyz(w, hand ? (struct point3){0,-11.5f,-.35f}
              : (struct point3){0,0,-1.9f});
  u16(w, hand ? ELBOW_R : ROOT);
}

static void write_mesh(struct writer *w, enum role role, const struct part *const *parts,
                        uint16_t n, const uint16_t *joints, uint16_t bone_count)
{
  static const uint8_t signature[] = {
    0x72,0xf6,0x63,0x1e,0x5e,0x47,0xd2,0x11,0x87,0x99,0,0x20,0xaf,0xe6,0x36,0xee
  };
  bytes(w, signature, sizeof signature);
  u16(w, 0x0405);
  u16(w, 1);
  u16(w, 0);
  str16(w, "root");
  bone_table(w, bone_count);
  u16(w, bone_count);
  uint16_t first = 0;
  for (uint16_t j = 0; j < bone_count; j++) {
    if (joints[j] == first)
      continue;
    u16(w, j);
    u16(w, (uint16_t)(first * NPOS));
    u32(w, (uint32_t)(joints[j] - first) * NPOS);
    first = joints[j];
  }
  u16(w, 0xeeee);
  u16(w, (uint16_t)(n * NPOS));
  u32(w, 0);
  u16(w, (uint16_t)(n * NPOS));
  for (uint16_t i = 0; i < n; i++)
    write_part_vertices(w, parts[i]);
  u16(w, 0); /* rigid joint segments, no blend records */
  u32(w, 0);
  const int character = bone_count > 1;
  u16(w, DEFAULT_UVS + (character ? 2 * FACE_UVS_PER_RING : 0));
  static const float uv[4][2] = {{0,0},{.97f,0},{0,.97f},{.97f,.97f}};
  for (unsigned i = 0; i < COUNT(uv); i++) {
    f32(w, uv[i][0]);
    f32(w, uv[i][1]);
  }
  if (character)
    for (unsigned top = 0; top < 2; top++)
      for (unsigned i = 0; i < FACE_UVS_PER_RING; i++) {
        f32(w, (face_columns[i] + .5f) / TEXTURE_EDGE);
        f32(w, (top ? .5f : TEXTURE_EDGE - 1.5f) / TEXTURE_EDGE);
      }
  u16(w, (uint16_t)(n * NTRIS * 3));
  for (uint16_t i = 0; i < n; i++) {
    struct triangle tris[NTRIS];
    append_part_faces(tris, (uint16_t)(i * NPOS), parts[i]->material == FACE);
    for (unsigned j = 0; j < NTRIS; j++) {
      for (unsigned k = 0; k < 3; k++) {
        u16(w, tris[j].uv[k]);
        u16(w, tris[j].p[k]);
        u32(w, 0);
      }
    }
  }
  u16(w, (uint16_t)(n * NTRIS));
  for (uint16_t t = 0; t < n * NTRIS; t++) {
    u16(w, (uint16_t)(3*t));
    u16(w, (uint16_t)(3*t+1));
    u16(w, (uint16_t)(3*t+2));
    u16(w, 0);
  }
  u16(w, n);
  for (uint16_t i = 0; i < n; i++) {
    u16(w, parts[i]->material);
    u16(w, (uint16_t)(i * NTRIS));
    u32(w, NTRIS);
  }
  u32(w, 0); /* adjacency unused */
  u16(w, 0);
  u16(w, MATERIALS);
  for (uint16_t m = 0; m < MATERIALS; m++) {
    char name[32];
    material_name(name, role, (enum material)m);
    str16(w, name);
    u16(w, 0);
  }
  u16(w, MATERIALS);
  for (uint16_t m = 0; m < MATERIALS; m++) {
    u16(w, m);
    str16(w, material_names[m]);
    u16(w, 1);
    u16(w, 1); /* diffuse map */
    u16(w, m);
    zeroes(w, 59);
  }
  const int is_item = bone_count == 1;
  u16(w, is_item ? 1 : 0);
  if (is_item)
    write_grip(w, 0);
  u16(w, !is_item && role != CIVILIAN ? 1 : 0);
  if (!is_item && role != CIVILIAN)
    write_grip(w, 1);
}

static void write_model(struct writer *w, enum role role)
{
  const struct part *parts[COUNT(common) + COUNT(officer)];
  uint16_t n = 0;
  uint16_t joints[JOINTS] = {0};
  for (uint16_t j = 0; j < JOINTS; j++) {
    for (size_t i = 0; i < COUNT(common); i++)
      if (common[i].joint == j)
        parts[n++] = &common[i];
    for (size_t i = 0; i < equipment[role].count; i++)
      if (equipment[role].parts[i].joint == j)
        parts[n++] = &equipment[role].parts[i];
    joints[j] = n;
  }
  write_mesh(w, role, parts, n, joints, JOINTS);
}

static uint32_t shade_rgb(uint32_t color, int shade)
{
  uint32_t out = 0;
  for (unsigned ch = 0; ch < 24; ch += 8) {
    int value = (int)((color >> ch) & 255u) + shade;
    if (value < 0) value = 0;
    if (value > 255) value = 255;
    out |= (uint32_t)value << ch;
  }
  return out;
}

static uint32_t face_pixel(enum role role, int x, int y, int grain)
{
  const uint32_t skin = colors[role][FACE];
  const uint32_t hair = colors[role][SHELL];
  const int side = abs(x - 17);
  const int temple = x < 34 ? side : 15;
  const uint32_t color = shade_rgb(skin, 14 - temple * 2 + y / 10 + grain);
  if (y < 8 + temple / 3 || (x > 37 && y < 28))
    return shade_rgb(hair, grain + y / 3);
  if (x >= 33)
    return shade_rgb(color, y < 39 ? -9 : 3);

  const int eye = x < 17 ? 10 : 24;
  const int eye_dx = abs(x - eye), eye_dy = abs(y - 26);
  if (eye_dx <= 5 && abs(y - 20 - eye_dx / 2) <= 1)
    return shade_rgb(hair, 8 + grain);
  if (5 * eye_dy + 2 * eye_dx <= 13) {
    if (eye_dx <= 2)
      return x == eye - 1 && y == 25 ? 0x85857a : shade_rgb(0x2c2926, grain);
    return shade_rgb(0x9a9186, -eye_dy * 4 + grain);
  }
  if (side <= 3 && y >= 28 && y < 40)
    return shade_rgb(color, 13 - 4 * side);
  if (y >= 39 && y <= 40 && (side == 2 || side == 3))
    return shade_rgb(color, -32);
  if (side <= 6 && y == 48 - (side / 5))
    return shade_rgb(skin, -42);
  if (side <= 4 && y == 50)
    return shade_rgb(skin, 5);
  if (role == SUSPECT && y > 49 + side / 3)
    return shade_rgb(color, -22 + 2 * grain);
  return color;
}

static uint32_t material_pixel(enum role role, enum material material, int x, int y)
{
  const uint32_t color = colors[role][material];
  const int grain = ((x * 11 + y * 17 + x * y * 7) % 11) - 5;
  const int weave = ((x ^ y) & 1) ? 3 : -3;
  if (material == FACE)
    return face_pixel(role, x, y, grain / 2);
  if (material == SKIN)
    return shade_rgb(color, (16 - abs(x - 32)) / 3 + grain / 2);
  if (material == VISOR)
    return shade_rgb(color, 20 - y / 4 + (y >= 12 && y <= 15 ? 25 : 0));
  if (material == ARMOR) {
    const int plate = x >= 10 && x <= 52 && y >= 6 && y <= 56;
    const int stitch = (x == 12 || x == 50) && y >= 8 && y <= 54 && y % 4 < 2;
    const int channel = y >= 32 && (y - 32) % 8 < 2 ? -14 : 0;
    return shade_rgb(color, weave + grain + channel + (plate ? 7 : -9) + (stitch ? 18 : 0));
  }
  const int edgeband = (material == CLOTH || material == TRIM || material == LEGS) &&
                       (x < 3 || x > 60) ? -11 : 0;
  const int stitch = (material == CLOTH || material == TRIM) &&
                     (x == 5 || x == 58) && y % 6 < 3 ? 12 : 0;
  const int fabric = material == SHELL ? 10 - abs(y - 25) / 2 : weave;
  return shade_rgb(color, grain + fabric + edgeband + stitch);
}

static void write_material(struct writer *w, enum role role, enum material material)
{
  bytes(w, "BM", 2);
  u32(w, 54 + TEXTURE_EDGE * TEXTURE_EDGE * 3);
  u32(w, 0);
  u32(w, 54);
  u32(w, 40);
  u32(w, TEXTURE_EDGE);
  u32(w, (uint32_t)-TEXTURE_EDGE); /* Rows are painted from the top down. */
  u16(w, 1);
  u16(w, 24);
  zeroes(w, 24);
  for (int y = 0; y < TEXTURE_EDGE; y++)
    for (int x = 0; x < TEXTURE_EDGE; x++) {
      const uint32_t rgb = material_pixel(role, material, x, y);
      const uint8_t pixel[] = {(uint8_t)rgb, (uint8_t)(rgb >> 8), (uint8_t)(rgb >> 16)};
      bytes(w, pixel, sizeof pixel);
    }
}

static float joint_motion(enum joint joint, float step, float lift, int walking)
{
  if (!walking)
    return joint == TORSO ? .025f * step : 0;
  switch (joint) {
  case TORSO: return -.065f + .025f * lift;
  case HEAD: return .035f;
  case SHOULDER_L: return -.24f * step;
  case SHOULDER_R: return .24f * step;
  case ELBOW_L: return -.12f - .08f * step;
  case ELBOW_R: return -.12f + .08f * step;
  case HIP_L: return .30f * step;
  case HIP_R: return -.30f * step;
  case KNEE_L: return -.30f * fmaxf(0, lift);
  case KNEE_R: return -.30f * fmaxf(0, -lift);
  default: return 0;
  }
}

static void write_cycle(struct writer *w, int walking)
{
  static const uint8_t signature[] = {
    0xcf,0xd0,0x09,0xa8,0x2a,0x1f,0xd2,0x11,0x87,0x49,0,0x20,0xaf,0xe6,0x36,0xee
  };
  const unsigned samples = 12;
  bytes(w, signature, sizeof signature);
  u16(w, 0x0401);
  u16(w, 0);
  u16(w, walking ? 14 : 6);
  u16(w, 0);
  u16(w, 1);
  u16(w, 0);
  str16(w, "root");
  bone_table(w, JOINTS);
  u16(w, UINT16_MAX);
  u16(w, 0); /* One track for each rig joint, in order. */
  u16(w, samples);

  for (unsigned i = 0; i < samples; i++) {
    float phase = 6.28318531f * (float)i / (float)samples;
    float step = sinf(phase);
    float lift = cosf(phase);
    zeroes(w, 6 * sizeof(float));
    f32(w, 1); /* Root orientation. */
    xyz(w, (struct point3){0, walking ? .6f * fabsf(step) : .18f * (1 + lift), 0});
    for (enum joint j = ROOT; j < JOINTS; j++) {
      float a = .5f * joint_motion(j, step, lift, walking);
      f32(w, sinf(a));
      f32(w, 0);
      f32(w, 0);
      f32(w, cosf(a));
    }
  }
}

int main(int argc, char **argv)
{
  if (argc != 2) {
    fprintf(stderr, "Usage: %s shared-presentation-directory\n", argv[0]);
    return 2;
  }
  char path[1024];
  for (enum role r = OFFICER; r < ROLES; r++) {
    struct writer mesh = {0};
    write_model(&mesh, r);
    int n = snprintf(path, sizeof path, "%s/models/%s.gsm", argv[1], role_names[r]);
    if (n < 0 || (size_t)n >= sizeof path || write_file(path, &mesh))
      return 1;
    for (enum material m = CLOTH; m < MATERIALS; m++) {
      struct writer tex = {0};
      char name[32];
      write_material(&tex, r, m);
      material_name(name, r, m);
      n = snprintf(path, sizeof path, "%s/materials/%s", argv[1], name);
      if (n < 0 || (size_t)n >= sizeof path || write_file(path, &tex))
        return 1;
    }
  }
  for (size_t i = 0; i < COUNT(gear); i++) {
    struct writer mesh = {0};
    const struct part *parts[COUNT(carbine)];
    if (gear[i].count > COUNT(parts))
      return 1;
    uint16_t count = (uint16_t)gear[i].count;
    for (size_t j = 0; j < count; j++)
      parts[j] = &gear[i].parts[j];
    write_mesh(&mesh, OFFICER, parts, count, &count, 1);
    int n = snprintf(path, sizeof path, "%s/gear/%s.gsm", argv[1], gear[i].name);
    if (n < 0 || (size_t)n >= sizeof path || write_file(path, &mesh))
      return 1;
  }
  static const char *const cycles[] = {"idle", "walk"};
  for (int walking = 0; walking < 2; walking++) {
    struct writer anim = {0};
    write_cycle(&anim, walking);
    int n = snprintf(path, sizeof path, "%s/animations/%s.gsa", argv[1], cycles[walking]);
    if (n < 0 || (size_t)n >= sizeof path || write_file(path, &anim))
      return 1;
  }
  return 0;
}
