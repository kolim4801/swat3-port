/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "render/decals.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "core/loop.h"
#include "core/scene_effects.h"
#include "vfs/vfs.h"

enum sprite_orientation {
  SPRITE_UNSUPPORTED, SPRITE_FACING, SPRITE_UPRIGHT, SPRITE_XFORM,
  SPRITE_VOLUME_C2, SPRITE_VOLUME_C3
};

static int fixed_sprite(enum sprite_orientation orientation)
{
  return orientation == SPRITE_XFORM || orientation == SPRITE_VOLUME_C2 ||
         orientation == SPRITE_VOLUME_C3;
}

struct decal_definition {
  char id[64], name[96];
  struct swat3_decal_material material;
  int alias, frames, tried;
  enum sprite_orientation orientation;
  float interval, radius;
  int repeat, current_frame;
  const struct swat3_image *frame_image;
  int frame_has_alpha;
};

struct scene_sprite {
  struct decal_definition *def, *replacement_def;
  struct swat3_vec3 pos, right, up;
  const char *replacement;
  uint32_t entity;
  float extent;
  int startup_visible;
};

struct visible_sprite {
  const struct scene_sprite *sprite;
  struct decal_definition *def;
  struct swat3_vec3 pos;
  float depth;
  uint64_t start_tick;
};

struct swat3_decal_materials {
  struct decal_definition *defs;
  size_t count, capacity;
  uint64_t revision;
  char map[32];
  const struct swat3_scn *scene;
  struct scene_sprite *sprites;
  struct visible_sprite *visible;
  size_t nsprites;
};

static int parse_number(const char *text, float min, float max, float *out)
{
  char *end;
  const float value = strtof(text, &end);
  if (end == text || *end || !isfinite(value) || value < min || value > max)
    return 0;
  *out = value;
  return 1;
}

static int read_alias(const char *args, char *out, size_t capacity)
{
  if (*args != '(')
    return 0;
  const char *arg = args + 1;
  while (*arg && *arg != ')') {
    while (isspace((unsigned char)*arg))
      arg++;
    const char *end = arg + strcspn(arg, ",)");
    const char *equals = memchr(arg, '=', (size_t)(end - arg));
    if (equals) {
      const char *key_end = equals;
      while (key_end > arg && isspace((unsigned char)key_end[-1]))
        key_end--;
      if (key_end - arg == 6 && !strncasecmp(arg, "sprite", 6)) {
        const char *value = equals + 1, *last = end;
        while (value < last && isspace((unsigned char)*value))
          value++;
        while (last > value && isspace((unsigned char)last[-1]))
          last--;
        const size_t len = (size_t)(last - value);
        if (!len || len >= capacity)
          return 0;
        memcpy(out, value, len);
        out[len] = '\0';
        return 1;
      }
    }
    arg = *end == ',' ? end + 1 : end;
  }
  return 0;
}

static struct decal_definition *find_def(struct swat3_decal_materials *defs, const char *id, int alias)
{
  for (size_t i = 0; i < defs->count; i++)
    if (alias == defs->defs[i].alias && !strcasecmp(id, defs->defs[i].id))
      return &defs->defs[i];
  return NULL;
}

static int read_def(const struct swat3_dat_row *row, struct decal_definition *def)
{
  if (row->ncols < 3 || strlen(row->cols[0]) >= sizeof def->id)
    return 0;
  if (!strcasecmp(row->block, "Effects") &&
      (!strcasecmp(row->cols[1], "DecalEffect") ||
       !strcasecmp(row->cols[1], "SmokeEffect") ||
       !strcasecmp(row->cols[1], "SpriteExp"))) {
    if (!read_alias(row->cols[2], def->name, sizeof def->name))
      return 0;
    def->alias = 1;
  } else if (!strcasecmp(row->block, "Sprites") && row->ncols >= 11) {
    float frames, opacity;
    if (strlen(row->cols[1]) >= sizeof def->name ||
        !parse_number(row->cols[2], 1, 65535, &frames) || floorf(frames) != frames ||
        !parse_number(row->cols[6], 0.0001f, 65535, &def->material.width) ||
        !parse_number(row->cols[7], 0.0001f, 65535, &def->material.height) ||
        !parse_number(row->cols[9], 0, 255, &opacity))
      return 0;
    def->frames = (int)frames;
    def->current_frame = -1;
    def->repeat = !strcmp(row->cols[5], "1");
    (void)parse_number(row->cols[4], 0, 65535, &def->interval);
    (void)parse_number(row->cols[8], -65535, 65535, &def->radius);
    if (!strcasecmp(row->cols[3], "facing"))
      def->orientation = SPRITE_FACING;
    else if (!strcasecmp(row->cols[3], "upright"))
      def->orientation = SPRITE_UPRIGHT;
    else if (!strcasecmp(row->cols[3], "xform"))
      def->orientation = SPRITE_XFORM;
    else if (!strcasecmp(row->cols[3], "volume_c2"))
      def->orientation = SPRITE_VOLUME_C2;
    else if (!strcasecmp(row->cols[3], "volume_c3"))
      def->orientation = SPRITE_VOLUME_C3;
    def->material.opacity = (unsigned)opacity;
    def->material.additive = !strcasecmp(row->cols[10], "add") ||
                             !strcasecmp(row->cols[10], "corona");
    memcpy(def->name, row->cols[1], strlen(row->cols[1]) + 1);
  } else {
    return 0;
  }
  memcpy(def->id, row->cols[0], strlen(row->cols[0]) + 1);
  return 1;
}

static int append_defs(const char *data, size_t len, void *ctx)
{
  struct swat3_decal_materials *defs = ctx;
  struct swat3_dat_table table = {0};
  if (swat3_fmt_parse_dat(data, len, &table) != 0)
    return -1;

  int result = 0;
  for (size_t row = 0; row < table.nrows; row++) {
    struct decal_definition def = {0};
    if (!read_def(&table.rows[row], &def))
      continue;
    struct decal_definition *existing = find_def(defs, def.id, def.alias);
    if (existing) {
      *existing = def;
      continue;
    }
    if (defs->count == defs->capacity) {
      const size_t capacity = defs->capacity ? 2 * defs->capacity : 64;
      if (capacity > SIZE_MAX / sizeof *defs->defs) {
        result = -1;
        break;
      }
      struct decal_definition *next = realloc(defs->defs, capacity * sizeof *next);
      if (!next) {
        result = -1;
        break;
      }
      defs->defs = next;
      defs->capacity = capacity;
    }
    defs->defs[defs->count++] = def;
  }
  swat3_fmt_free_dat(&table);
  return result;
}

void swat3_decal_materials_free(struct swat3_decal_materials *materials)
{
  if (materials) {
    free(materials->visible);
    free(materials->sprites);
    free(materials->defs);
    free(materials);
  }
}

static struct swat3_decal_materials *load_materials(struct swat3_vfs *vfs, const char *map,
                                                      uint64_t revision)
{
  struct swat3_decal_materials *defs = calloc(1, sizeof *defs);
  if (!defs)
    return NULL;

  defs->revision = revision;
  snprintf(defs->map, sizeof defs->map, "%s", map);
  static const struct { const char *base, *mod, *mission; } sources[] = {
    {"SWATDATA/Data/Global/Sprites.dat", "modsprites.dat", "data/missionsprites.dat"},
    {"SWATDATA/Data/Global/Effects.dat", "modeffects.dat", "data/missioneffects.dat"}
  };
  for (size_t i = 0; i < sizeof sources / sizeof sources[0]; i++) {
    uint8_t *data = NULL;
    size_t len = 0;
    if (!swat3_vfs_slurp(vfs, sources[i].base, &data, &len)) {
      (void)append_defs((const char *)data, len, defs);
      free(data);
    }
    (void)swat3_vfs_visit_basename(vfs, sources[i].mod, append_defs, defs);
    if (i == 0 && strlen(map) == 8 && !strncasecmp(map, "Mission", 7)) {
      char path[80];
      snprintf(path, sizeof path, "SWATDATA/Data/Mission/Sprites/%c_sprites.dat", map[7]);
      if (!swat3_vfs_slurp(vfs, path, &data, &len)) {
        (void)append_defs((const char *)data, len, defs);
        free(data);
      }
    }
    if (*map && !swat3_vfs_slurp_mission(vfs, map, sources[i].mission, &data, &len)) {
      (void)append_defs((const char *)data, len, defs);
      free(data);
    }
  }
  return defs;
}

static const struct swat3_image *read_sprite(struct swat3_tex_cache *cache, const char *map,
                                             const struct decal_definition *def, int frame, int *native_alpha)
{
  const int qualified = strchr(def->name, '/') || strchr(def->name, '\\');
  const char *dot = strrchr(def->name, '.');
  const int explicit_ext = dot && (!strcasecmp(dot, ".tga") || !strcasecmp(dot, ".bmp"));
  const int stem = explicit_ext ? (int)(dot - def->name) : (int)strlen(def->name);
  char number[16] = "";
  if (def->frames > 1)
    snprintf(number, sizeof number, "%d", frame);
  const char *const extensions[] = {explicit_ext ? dot : native_alpha ? ".bmp" : ".tga",
                                     native_alpha ? ".tga" : ".bmp"};
  char legacy[4][64];
  static const char *const subdirs[] = {"sprites/", "decals/", "decal/", ""};
  for (size_t i = 0; i < sizeof subdirs / sizeof subdirs[0]; i++)
    snprintf(legacy[i], sizeof legacy[i], "SWATDATA/Textures/%s/%s", map, subdirs[i]);
  const struct { const char *folder, *scope; } sources[] = {
    {qualified ? "" : native_alpha ? "mission/textures/sprites/" : "mission/textures/", map},
    {native_alpha ? "mission/textures/" : "mission/textures/sprites/", map},
    {"textures/", map}, {"mission/textures/decals/", map}, {"mission/textures/decal/", map},
    {*map ? legacy[0] : NULL, NULL}, {*map ? legacy[1] : NULL, NULL},
    {*map ? legacy[2] : NULL, NULL}, {*map ? legacy[3] : NULL, NULL},
    {qualified ? "" : native_alpha ? "SWATDATA/Textures/GlobalSprites/" : "SWATDATA/Textures/GlobalDecals/", NULL},
    {native_alpha ? "SWATDATA/Textures/GlobalDecals/" : "SWATDATA/Textures/GlobalSprites/", NULL}
  };

  for (size_t i = 0; i < sizeof sources / sizeof sources[0]; i++) {
    const char *scope = sources[i].scope;
    if (!sources[i].folder || (scope && !*scope) || (qualified && *sources[i].folder))
      continue;
    for (size_t e = 0; e < (explicit_ext ? 1u : 2u); e++) {
      char path[128];
      const int n = snprintf(path, sizeof path, "%s%.*s%s%s", sources[i].folder,
                             stem, def->name, number, extensions[e]);
      if (n <= 0 || (size_t)n >= sizeof path)
        continue;
      const struct swat3_image *sprite = swat3_tex_cache_get_asset(cache, scope, path, 1);
      if (sprite) {
        if (native_alpha)
          *native_alpha = !strcasecmp(extensions[e], ".tga");
        return sprite;
      }
    }
  }
  return NULL;
}

static struct swat3_decal_materials *current_materials(struct swat3_tex_cache *cache,
                                                        const char *map, uint64_t revision)
{
  if (!cache || !cache->vfs || !map || strlen(map) >= 32)
    return NULL;
  struct swat3_decal_materials *defs = cache->decal_materials;
  if (!defs || defs->revision != revision || strcasecmp(defs->map, map)) {
    swat3_decal_materials_free(defs);
    cache->decal_materials = defs = load_materials(cache->vfs, map, revision);
  }
  return defs;
}

static int decal_is_white_backed(const struct swat3_image *im)
{
  if (!im || !im->px || im->w < 4u || im->h < 4u)
    return 0;
  const unsigned corners[4][2] = {
    { 0u, 0u }, { im->w - 1u, 0u }, { 0u, im->h - 1u }, { im->w - 1u, im->h - 1u }
  };
  for (int i = 0; i < 4; i++) {
    uint32_t px = im->px[(size_t)corners[i][1] * im->w + corners[i][0]];
    if (((px >> 24) & 0xffu) < 240u || ((px >> 16) & 0xffu) < 240u ||
        ((px >> 8) & 0xffu) < 240u || (px & 0xffu) < 240u)
      return 0;
  }
  /* Require dark interior ink so light emissives/dust aren't inverted. */
  const size_t n = (size_t)im->w * im->h;
  for (size_t i = 0; i < n; i++) {
    uint32_t px = im->px[i];
    unsigned lum = (((px >> 24) & 0xffu) + ((px >> 16) & 0xffu) + ((px >> 8) & 0xffu)) / 3u;
    if (lum < 180u)
      return 1;
  }
  return 0;
}

static int decal_is_modulate2x_backed(const struct swat3_image *im)
{
  if (!im || !im->px || im->w < 4u || im->h < 4u)
    return 0;
  const unsigned corners[4][2] = {
    { 0u, 0u }, { im->w - 1u, 0u }, { 0u, im->h - 1u }, { im->w - 1u, im->h - 1u }
  };
  for (int i = 0; i < 4; i++) {
    uint32_t px = im->px[(size_t)corners[i][1] * im->w + corners[i][0]];
    unsigned r = (px >> 24) & 0xffu, g = (px >> 16) & 0xffu, b = (px >> 8) & 0xffu;
    unsigned a = px & 0xffu;
    if (a < 240u || r < 110u || r > 144u || g < 110u || g > 144u || b < 110u || b > 144u)
      return 0;
  }
  const size_t n = (size_t)im->w * im->h;
  for (size_t i = 0; i < n; i++) {
    uint32_t px = im->px[i];
    unsigned lum = (((px >> 24) & 0xffu) + ((px >> 16) & 0xffu) + ((px >> 8) & 0xffu)) / 3u;
    if (lum < 96u)
      return 1;
  }
  return 0;
}

static int decal_is_black_emissive(const struct swat3_image *im)
{
  if (!im || !im->px || im->w < 4u || im->h < 4u)
    return 0;
  const unsigned corners[4][2] = {
    { 0u, 0u }, { im->w - 1u, 0u }, { 0u, im->h - 1u }, { im->w - 1u, im->h - 1u }
  };
  for (int i = 0; i < 4; i++) {
    uint32_t px = im->px[(size_t)corners[i][1] * im->w + corners[i][0]];
    unsigned r = (px >> 24) & 0xffu, g = (px >> 16) & 0xffu, b = (px >> 8) & 0xffu;
    if ((px & 0xffu) < 240u || r > 14u || g > 14u || b > 14u)
      return 0;
  }
  const size_t n = (size_t)im->w * im->h;
  for (size_t i = 0; i < n; i++) {
    uint32_t px = im->px[i];
    unsigned lum = (((px >> 24) & 0xffu) + ((px >> 16) & 0xffu) + ((px >> 8) & 0xffu)) / 3u;
    if (lum > 100u)
      return 1;
  }
  return 0;
}

static int d_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle)
    return 0;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p; p++) {
    if (!strncasecmp(p, needle, nl))
      return 1;
  }
  return 0;
}

static const struct swat3_image *s4_decal_image(struct swat3_tex_cache *cache,
                                                const char *id, const char *sprite_name,
                                                int *out_force_add)
{
  if (!cache || !cache->swat4_root[0])
    return NULL;
  const char *key = (id && *id) ? id : sprite_name;
  if (!key || !*key)
    return NULL;

  uint32_t h = 2166136261u;
  for (const char *p = key; *p; p++)
    h = (h ^ (uint8_t)tolower((unsigned char)*p)) * 16777619u;

  const char *pkg = "SwatFXtex";
  const char *obj = NULL;
  int force_add = 0;

  if (d_icontains(key, "blood") || d_icontains(key, "bleed") ||
      d_icontains(key, "splat")) {
    static const char *const k_blood[4] = {
      "BloodSplat1", "BloodSplat2", "BloodSplat3", "BloodSplat4"
    };
    obj = k_blood[h & 3u];
  } else if (d_icontains(key, "wood")) {
    obj = (h & 1u) ? "BulletDecalWood2" : "BulletDecalWood1";
  } else if (d_icontains(key, "brick") || d_icontains(key, "conc") ||
             d_icontains(key, "cement") || d_icontains(key, "stone")) {
    obj = (h & 1u) ? "BulletDecalConcrete2" : "BulletDecalConcrete1";
  } else if (d_icontains(key, "glass")) {
    obj = (h & 1u) ? "BulletDecalGlass2" : "BulletDecalGlass1";
  } else if (d_icontains(key, "plaster") || d_icontains(key, "carpet") ||
             d_icontains(key, "mud") || d_icontains(key, "gravel")) {
    obj = "BulletDecalPlaster";
  } else if (d_icontains(key, "sheetmetal") || d_icontains(key, "bullet_ltl")) {
    obj = "BulletDecalThinMetal";
  } else if (d_icontains(key, "metal") || d_icontains(key, "steel")) {
    obj = (h & 1u) ? "BulletDecalThickMetal2" : "BulletDecalThickMetal";
  } else if (d_icontains(key, "bullet") || d_icontains(key, "buckshot") ||
             d_icontains(key, "vest") || d_icontains(key, "helmet")) {
    obj = "BulletDecalDefault";
  } else if (d_icontains(key, "blast") || d_icontains(key, "breaching")) {
    obj = "fbScorchMark";
  } else if (d_icontains(key, "gun_flash") || d_icontains(key, "muzflash")) {
    obj = (h & 1u) ? "MuzzleFlashFront" : "MuzzleFlash";
    force_add = 1;
  } else if (d_icontains(key, "cs_smoke") || d_icontains(key, "gas_smoke") ||
             d_icontains(key, "smoke")) {
    obj = "CloudWhite";
  } else if (d_icontains(key, "fb_spark") || d_icontains(key, "bullet_spark") ||
             d_icontains(key, "flame") || d_icontains(key, "flashbang") ||
             d_icontains(key, "semtex") || d_icontains(key, "cs_detonate")) {
    obj = "MuzzleFlashFront";
    force_add = 1;
  } else if (d_icontains(key, "corona")) {
    pkg = "Coronas";
    obj = "Corona1";
    force_add = 1;
  } else if (sprite_name && d_icontains(sprite_name, "flame")) {
    obj = "MuzzleFlashFront";
    force_add = 1;
  }

  if (!obj)
    return NULL;
  const struct swat3_image *im = swat3_tex_cache_get_swat4_ui(cache, pkg, obj);
  if (!im && !strcmp(pkg, "Coronas"))
    im = swat3_tex_cache_get_swat4_ui(cache, "SwatFXtex", "coronaFX1");
  if (im && out_force_add)
    *out_force_add = force_add;
  return im;
}

static void classify_decal_blend(const struct swat3_image *im, int force_add,
                                 unsigned *io_additive, unsigned *io_opacity)
{
  if (!im)
    return;
  if (force_add || decal_is_black_emissive(im)) {
    *io_additive = SWAT3_DECAL_BLEND_ADDITIVE;
    if (io_opacity && *io_opacity < 200u)
      *io_opacity = 220u;
    return;
  }
  if (decal_is_modulate2x_backed(im)) {
    *io_additive = SWAT3_DECAL_BLEND_MODULATE2X;
    return;
  }
  if (decal_is_white_backed(im)) {
    *io_additive = SWAT3_DECAL_BLEND_MULTIPLY;
  }
}

int swat3_decal_material(struct swat3_tex_cache *cache, const char *map, uint64_t revision,
                         const char *id, struct swat3_decal_material *out)
{
  if (!id || !*id || !out)
    return 0;
  struct swat3_decal_materials *defs = current_materials(cache, map, revision);
  if (!defs)
    return 0;
  struct decal_definition *alias = find_def(defs, id, 1);
  struct decal_definition *def = find_def(defs, alias ? alias->name : id, 0);
  if (!def)
    return 0;

  if (def->material.opacity && !def->tried) {
    int s4_add = 0;
    const struct swat3_image *s4 = s4_decal_image(cache, id, def->name, &s4_add);
    if (s4) {
      def->material.image = s4;
      unsigned add_mode = (unsigned)def->material.additive;
      unsigned op = def->material.opacity;
      classify_decal_blend(s4, s4_add, &add_mode, &op);
      def->material.additive = (int)add_mode;
      def->material.opacity = op;
    } else {
      def->material.image = read_sprite(cache, map, def, 0, NULL);
      if (def->material.additive == SWAT3_DECAL_BLEND_ALPHA &&
          decal_is_white_backed(def->material.image))
        def->material.additive = SWAT3_DECAL_BLEND_MULTIPLY;
    }
    def->tried = 1;
  }
  *out = def->material;
  return out->image || !out->opacity;
}

static int sprite_frame(const struct decal_definition *def, double seconds)
{
  if (def->frames <= 1 || def->interval <= 0 || seconds <= 0 || !isfinite(seconds))
    return 0;
  if (def->repeat)
    seconds = fmod(seconds, (double)def->frames * def->interval);
  const double frame = floor(seconds / def->interval);
  return frame >= def->frames ? def->frames - 1 : (int)frame;
}

static int load_s4_decal(struct swat3_tex_cache *cache, const char *id,
                         const struct decal_definition *def,
                         struct swat3_decal_material *out)
{
  int s4_add = 0;
  const struct swat3_image *s4 = s4_decal_image(cache, id, def->name, &s4_add);
  if (!s4)
    return 0;
  *out = def->material;
  out->image = s4;
  unsigned add_mode = (unsigned)out->additive;
  unsigned op = out->opacity ? out->opacity : 220u;
  classify_decal_blend(s4, s4_add, &add_mode, &op);
  out->additive = (int)add_mode;
  out->opacity = op;
  return 1;
}

int swat3_decal_sprite_frame(struct swat3_tex_cache *cache, const char *map, uint64_t revision,
                             const char *id, double age_seconds, struct swat3_decal_material *out)
{
  if (!id || !*id || !out)
    return 0;
  struct swat3_decal_materials *defs = current_materials(cache, map, revision);
  if (!defs)
    return 0;
  struct decal_definition *alias = find_def(defs, id, 1);
  struct decal_definition *def = find_def(defs, alias ? alias->name : id, 0);
  if (!def)
    return 0;
  /* SWAT 4 decal overrides are single-frame textures; preserve animated frame
   * progression for multi-frame sprites and fall back to SWAT 4 only if absent. */
  if (def->frames <= 1 && load_s4_decal(cache, id, def, out))
    return 1;
  const int frame = sprite_frame(def, age_seconds);
  if (def->current_frame != frame) {
    def->frame_image = read_sprite(cache, map, def, frame, &def->frame_has_alpha);
    def->current_frame = frame;
  }
  if (def->frame_image) {
    *out = def->material;
    out->image = def->frame_image;
    if (def->frame_has_alpha)
      out->opacity = 255u;
    return 1;
  }
  if (def->frames > 1 && load_s4_decal(cache, id, def, out))
    return 1;
  *out = def->material;
  out->image = NULL;
  return 0;
}

static int parse_origin(const char *text, struct swat3_vec3 *pos)
{
  char extra;
  return text && sscanf(text, " %f %f %f %c", &pos->x, &pos->y, &pos->z, &extra) == 3 &&
         isfinite(pos->x) && isfinite(pos->y) && isfinite(pos->z);
}

static void build_scene_sprites(struct swat3_decal_materials *defs, const struct swat3_scn *scene)
{
  free(defs->sprites);
  free(defs->visible);
  defs->scene = scene;
  defs->sprites = NULL;
  defs->visible = NULL;
  defs->nsprites = 0;
  size_t capacity = 0;
  for (uint32_t i = 0; i < scene->nentities; i++) {
    const struct swat3_scn_entity *ent = &scene->entities[i];
    const char *classname = swat3_scn_ent_get(ent, "classname");
    if (!classname || strcasecmp(classname, "spriteent"))
      continue;
    const char *visible = swat3_scn_ent_get(ent, "Visible");
    const char *target = swat3_scn_ent_get(ent, "TargetName");
    const char *id = swat3_scn_ent_get(ent, "Sprite");
    const int named = target && *target;
    struct scene_sprite sprite = {.def = id ? find_def(defs, id, 0) : NULL, .up = {0, 1, 0},
                                 .entity = i, .startup_visible = !visible || strcmp(visible, "0")};
    if ((!named && (!sprite.def || !sprite.def->orientation || !sprite.startup_visible)) ||
        !parse_origin(swat3_scn_ent_get(ent, "origin"), &sprite.pos))
      continue;

    if (named || fixed_sprite(sprite.def->orientation)) {
      float angle = 0;
      const char *heading = swat3_scn_ent_get(ent, "angle");
      if (heading)
        (void)parse_number(heading, -65535, 65535, &angle);
      if (angle == -1 || angle == -2) {
        sprite.right = (struct swat3_vec3){0, 0, -1};
        sprite.up = (struct swat3_vec3){angle == -1 ? -1.f : 1.f, 0, 0};
      } else {
        const float radians = angle * (3.14159265f / 180.f);
        sprite.right = (struct swat3_vec3){sinf(radians), 0, -cosf(radians)};
      }
    }
    if (sprite.def)
      sprite.extent = .5f * hypotf(sprite.def->material.width, sprite.def->material.height);
    if (defs->nsprites == capacity) {
      capacity = capacity ? capacity * 2 : 32;
      struct scene_sprite *next = realloc(defs->sprites, capacity * sizeof *next);
      if (!next)
        break;
      defs->sprites = next;
    }
    defs->sprites[defs->nsprites++] = sprite;
  }
  if (defs->nsprites)
    defs->visible = malloc(defs->nsprites * sizeof *defs->visible);
}

static float sprite_dot(struct swat3_vec3 a, struct swat3_vec3 b)
{
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

static size_t visible_sprites(struct swat3_decal_materials *defs,
                              const struct swat3_camera_basis *cam,
                              const struct swat3_scene_sprite_state *states)
{
  if (!defs->visible)
    return 0;
  size_t n = 0;
  const float horizontal = cam->half_w / cam->focal_x;
  const float vertical = cam->half_h / cam->focal_y;
  for (size_t i = 0; i < defs->nsprites; i++) {
    struct scene_sprite *sprite = &defs->sprites[i];
    const struct swat3_scene_sprite_state *state = states ? &states[sprite->entity] : NULL;
    const int controlled = state && state->target;
    if (!(controlled ? state->visible != 0 : sprite->startup_visible))
      continue;

    struct decal_definition *def = sprite->def;
    uint64_t start_tick = 0;
    if (controlled && state->replacement) {
      if (sprite->replacement != state->replacement) {
        char id[sizeof def->id];
        sprite->replacement = state->replacement;
        sprite->replacement_def = NULL;
        if (state->replacement_len < sizeof id) {
          memcpy(id, state->replacement, state->replacement_len);
          id[state->replacement_len] = 0;
          sprite->replacement_def = find_def(defs, id, 0);
        }
      }
      if (sprite->replacement_def) {
        def = sprite->replacement_def;
        start_tick = state->changed_tick;
      }
    }
    if (!def || !def->orientation)
      continue;

    struct swat3_vec3 pos = sprite->pos;
    struct swat3_vec3 rel = {pos.x - cam->pos.x, pos.y - cam->pos.y, pos.z - cam->pos.z};
    if (!fixed_sprite(def->orientation) && def->radius) {
      const float distance = sqrtf(sprite_dot(rel, rel));
      if (distance > 0) {
        const float shift = def->radius / distance;
        rel.x *= 1.f - shift;
        rel.y *= 1.f - shift;
        rel.z *= 1.f - shift;
        pos = (struct swat3_vec3){cam->pos.x + rel.x, cam->pos.y + rel.y, cam->pos.z + rel.z};
      }
    }
    const float z = sprite_dot(rel, cam->fwd);
    const float extent = .01f + (def == sprite->def ? sprite->extent :
                                .5f * hypotf(def->material.width, def->material.height));
    if (!isfinite(z) || z + extent <= 0 ||
        fabsf(sprite_dot(rel, cam->right)) - extent > (z + extent) * horizontal ||
        fabsf(sprite_dot(rel, cam->up)) - extent > (z + extent) * vertical)
      continue;
    defs->visible[n++] = (struct visible_sprite){sprite, def, pos, z, start_tick};
  }
  return n;
}

static int far_to_near(const void *left, const void *right)
{
  const struct visible_sprite *a = left, *b = right;
  if (a->depth != b->depth)
    return a->depth > b->depth ? -1 : 1;
  return (a->sprite > b->sprite) - (a->sprite < b->sprite);
}

static void draw_scene_sprite(struct swat3_canvas *canvas, const struct swat3_camera *camera,
                               const struct swat3_camera_basis *basis, const struct visible_sprite *visible,
                               const struct decal_definition *def, unsigned opacity)
{
  struct swat3_vec3 right = visible->sprite->right, up = visible->sprite->up;
  if (def->orientation == SPRITE_FACING) {
    right = basis->right;
    up = basis->up;
  } else if (def->orientation == SPRITE_UPRIGHT) {
    const float x = visible->pos.x - camera->pos.x, z = visible->pos.z - camera->pos.z;
    const float length = hypotf(x, z);
    right = length > 0 ? (struct swat3_vec3){z / length, 0, -x / length} : basis->right;
  }
  struct swat3_vec3 axes[3] = {right};
  unsigned nplanes = 1;
  if (def->orientation == SPRITE_VOLUME_C2 || def->orientation == SPRITE_VOLUME_C3) {
    const struct swat3_vec3 across = {
      up.y * right.z - up.z * right.y,
      up.z * right.x - up.x * right.z,
      up.x * right.y - up.y * right.x
    };
    if (def->orientation == SPRITE_VOLUME_C2) {
      axes[nplanes++] = across;
    } else {
      /* The three planes share an origin and are spaced at 60 degrees. */
      for (int sign = 1; sign >= -1; sign -= 2) {
        const float side = sign * .8660254f;
        axes[nplanes++] = (struct swat3_vec3){.5f * right.x + side * across.x,
                                             .5f * right.y + side * across.y,
                                             .5f * right.z + side * across.z};
      }
    }
  }

  static const float uvs[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
  const struct swat3_vec3 pos = visible->pos;
  for (unsigned plane = 0; plane < nplanes; plane++) {
    struct swat3_vtx3d vertices[4];
    const struct swat3_vec3 axis = axes[plane];
    for (unsigned i = 0; i < 4; i++) {
      const float u = uvs[i][0], v = uvs[i][1];
      const float x = (u - .5f) * def->material.width, y = (.5f - v) * def->material.height;
      vertices[i] = (struct swat3_vtx3d){
        {pos.x + x * axis.x + y * up.x, pos.y + x * axis.y + y * up.y,
         pos.z + x * axis.z + y * up.z}, u, v, 0xffffffffu
      };
    }
    swat3_canvas_draw_decal(canvas, camera, vertices, def->frame_image, opacity, def->material.additive);
  }
}

size_t swat3_canvas_draw_scene_sprites(struct swat3_canvas *canvas,
                                       const struct swat3_camera *camera,
                                       const struct swat3_scn *scene, const char *map,
                                       uint64_t revision, uint64_t tick,
                                       const struct swat3_scene_sprite_state *states,
                                       struct swat3_tex_cache *cache)
{
  if (!canvas || !canvas->fb || !canvas->zb || !camera || !scene || !scene->nentities || !scene->entities)
    return 0;
  struct swat3_decal_materials *defs = current_materials(cache, map, revision);
  if (!defs)
    return 0;
  if (defs->scene != scene)
    build_scene_sprites(defs, scene);
  if (!defs->nsprites)
    return 0;

  struct swat3_camera_basis basis;
  swat3_camera_basis_init(canvas, camera, &basis);
  const size_t count = visible_sprites(defs, &basis, states);
  if (count > 1)
    qsort(defs->visible, count, sizeof *defs->visible, far_to_near);
  size_t drawn = 0;
  for (size_t i = 0; i < count; i++) {
    struct decal_definition *def = defs->visible[i].def;
    const uint64_t start = defs->visible[i].start_tick;
    const double seconds = tick >= start ? (double)(tick - start) / SWAT3_TICK_RATE_HZ : 0.;
    const int frame = sprite_frame(def, seconds);
    if (def->current_frame != frame) {
      def->frame_image = read_sprite(cache, map, def, frame, &def->frame_has_alpha);
      def->current_frame = frame;
    }
    const unsigned opacity = def->frame_has_alpha ? 255u : def->material.opacity;
    if (def->frame_image && opacity) {
      draw_scene_sprite(canvas, camera, &basis, &defs->visible[i], def, opacity);
      drawn++;
    }
  }
  return drawn;
}
