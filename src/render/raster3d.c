/* SPDX-License-Identifier: GPL-3.0-or-later */
/* render/raster3d: perspective-correct Z-buffered 3D software rasterizer,
 * VFS texture cache, 2D Shell/HUD blitter + 8x8 ASCII font, and PNG writer. */
#define _POSIX_C_SOURCE 200809L
#include "render/raster3d.h"
#include "render/decals.h"
#include "render/gpu_world.h"
#include "render/sky.h"
#include "core/grid_ray.h"
#include "core/loop.h"
#include "core/log.h"
#include "fmt/swat4_ini.h"
#include "fmt/swat4_s4m.h"
#include "fmt/swat4_ukx.h"
#include "fmt/ue2pkg.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#if !defined(_WIN32)
#include <pthread.h>
#endif
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

#define GPU_DYNAMIC_WARN_ONCE() do { static atomic_flag warned = ATOMIC_FLAG_INIT; if (!atomic_flag_test_and_set(&warned)) { swat3_log(SWAT3_LOG_WARN, "gpu-world", "%s:%d: dynamic GPU rendering disabled", __func__, __LINE__); } } while (0)

struct translucent_face {
  const struct swat3_scn_poly *poly;
  const struct swat3_image *texture;
  struct swat3_vec3 center;
  struct swat3_vec3 bmin, bmax;
  float radius;
  uint32_t model; /* Zero for the world model, otherwise one-based. */
};

struct translucent_draw {
  const struct translucent_face *face;
  float depth;
};

struct translucent_view {
  struct swat3_camera camera;
  struct swat3_submodel_xfm *transforms;
  uint32_t *pixels;
  float *depth;
  size_t pixel_capacity, transform_capacity, transform_count;
  unsigned w, h;
  float phase;
  int animated, valid;
};

struct world_gsm_entry {
  struct world_gsm_entry *next;
  struct swat3_gsm mesh;
  char name[];
};

struct swat3_translucent_scene {
  struct translucent_view view;
  const struct swat3_scn *scene;
  uint64_t revision;
  struct translucent_face *faces;
  uint32_t *bucket_offsets;
  uint32_t ncells, nbuckets;
  struct swat3_vec3 unassigned_bmin[16], unassigned_bmax[16];
  uint8_t unassigned_has[16];
  struct translucent_draw *visible;
  size_t count, capacity, visible_capacity;
  struct world_gsm_entry *world_meshes;
  char world_mesh_map[32];
  char world_mesh_misses[64][64];
  unsigned world_mesh_miss_next;
};

static void free_world_meshes(struct swat3_translucent_scene *cache)
{
  while (cache->world_meshes) {
    struct world_gsm_entry *entry = cache->world_meshes;
    cache->world_meshes = entry->next;
    swat3_fmt_free_gsm(&entry->mesh);
    free(entry);
  }
}

static void free_translucent_scene(struct swat3_translucent_scene *cache)
{
  free(cache->faces);
  free(cache->bucket_offsets);
  free(cache->visible);
  free(cache->view.pixels);
  free(cache->view.depth);
  free(cache->view.transforms);
  free_world_meshes(cache);
}

static char r_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int r_ieq(const char *a, const char *b)
{
  while (*a && *b) {
    if (r_lo(*a) != r_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

/* Internal UI entry point. Use the returned mesh before another lookup can evict it. */
const struct swat3_gsm *swat3_tex_cache_get_world_gsm(struct swat3_tex_cache *tc,
                                                    const char *name)
{
  if (!name || !*name)
    return NULL;
  if (!tc || !tc->vfs)
    return NULL;
  if (!tc->translucent_scene)
    tc->translucent_scene = calloc(1, sizeof *tc->translucent_scene);
  if (!tc->translucent_scene)
    return NULL;
  struct swat3_translucent_scene *cache = tc->translucent_scene;
  size_t map_len = 0;
  while (map_len < sizeof tc->active_map && tc->active_map[map_len])
    map_len++;
  size_t matched = 0;
  while (matched < map_len && matched < sizeof cache->world_mesh_map &&
         r_lo(cache->world_mesh_map[matched]) == r_lo(tc->active_map[matched]))
    matched++;
  if (matched != map_len || matched == sizeof cache->world_mesh_map ||
      cache->world_mesh_map[matched] != '\0') {
    free_world_meshes(cache);
    memset(cache->world_mesh_misses, 0, sizeof cache->world_mesh_misses);
    cache->world_mesh_miss_next = 0;
    const size_t len = map_len < sizeof cache->world_mesh_map - 1
                           ? map_len : sizeof cache->world_mesh_map - 1;
    memcpy(cache->world_mesh_map, tc->active_map, len);
    cache->world_mesh_map[len] = '\0';
  }
  for (unsigned i = 0; i < 64u; i++)
    if (r_ieq(cache->world_mesh_misses[i], name))
      return NULL;
  struct world_gsm_entry **head = &cache->world_meshes;
  struct world_gsm_entry **tail = head;
  unsigned count = 0;
  for (struct world_gsm_entry **link = head; *link; link = &(*link)->next, count++) {
    struct world_gsm_entry *entry = *link;
    if (r_ieq(entry->name, name)) {
      *link = entry->next;
      entry->next = *head;
      *head = entry;
      return &entry->mesh;
    }
    tail = link;
  }

  const size_t name_len = strlen(name);
  if (name_len >= SIZE_MAX - sizeof(struct world_gsm_entry))
    return NULL;
  const size_t name_bytes = name_len + 1;
  struct world_gsm_entry *e = calloc(1, sizeof *e + name_bytes);
  if (!e)
    return NULL;
  memcpy(e->name, name, name_bytes);
  uint8_t *data = NULL;
  size_t len = 0;
  int found = tc->active_map[0] &&
              swat3_vfs_slurp_mission(tc->vfs, tc->active_map, name, &data, &len) == 0;
  if (!found)
    found = swat3_vfs_slurp(tc->vfs, name, &data, &len) == 0;
  if (!found || swat3_fmt_load_gsm(data, len, &e->mesh) != 0) {
    swat3_fmt_free_gsm(&e->mesh);
    free(data);
    data = NULL;
    len = 0;
    if (swat3_vfs_slurp_basename(tc->vfs, name, &data, &len) == 0 &&
        swat3_fmt_load_gsm(data, len, &e->mesh) != 0)
      swat3_fmt_free_gsm(&e->mesh);
  }
  free(data);
  if (!e->mesh.ntris) {
    if (name_len < sizeof cache->world_mesh_misses[0]) {
      memcpy(cache->world_mesh_misses[cache->world_mesh_miss_next], name, name_bytes);
      cache->world_mesh_miss_next = (cache->world_mesh_miss_next + 1u) % 64u;
    }
    swat3_fmt_free_gsm(&e->mesh);
    free(e);
    return NULL;
  }
  if (count >= 64u) {
    struct world_gsm_entry *victim = *tail;
    *tail = NULL;
    swat3_fmt_free_gsm(&victim->mesh);
    free(victim);
  }
  e->next = *head;
  *head = e;
  return &e->mesh;
}

static int r_icontains(const char *hay, const char *nd)
{
  size_t nl = strlen(nd);
  if (nl == 0)
    return 1;
  for (size_t i = 0; hay[i]; i++) {
    size_t k = 0;
    while (k < nl && hay[i + k] && r_lo(hay[i + k]) == r_lo(nd[k]))
      k++;
    if (k == nl)
      return 1;
  }
  return 0;
}

int swat3_canvas_init(struct swat3_canvas *c, unsigned w, unsigned h)
{
  if (!c || w == 0 || h == 0 || w > 4096 || h > 4096)
    return -1;
  if ((size_t)w > SIZE_MAX / h || (size_t)w * h > SIZE_MAX / sizeof *c->fb)
    return -1;
  const size_t pixels = (size_t)w * h;
  if (pixels > SIZE_MAX / sizeof *c->zb || pixels > SIZE_MAX / sizeof *c->face_priority)
    return -1;
  memset(c, 0, sizeof *c);
  c->fb = calloc(pixels, sizeof *c->fb);
  c->zb = calloc(pixels, sizeof *c->zb);
  c->face_priority = malloc(pixels * sizeof *c->face_priority);
  if (!c->fb || !c->zb || !c->face_priority) {
    swat3_canvas_free(c);
    return -1;
  }
  memset(c->face_priority, 0xff, pixels * sizeof *c->face_priority);
  c->w = w;
  c->h = h;
  return 0;
}

void swat3_canvas_free(struct swat3_canvas *c)
{
  if (!c)
    return;
  free(c->fb);
  free(c->zb);
  free(c->face_priority);
  free(c->depth_order_scratch);
  memset(c, 0, sizeof *c);
}

struct clear_canvas_job { struct swat3_canvas *c; uint32_t rgba; };

static void clear_canvas_rows(unsigned y0, unsigned y1, void *ctx)
{
  const struct clear_canvas_job *job = ctx;
  struct swat3_canvas *c = job->c;
  size_t start = (size_t)y0 * c->w, n = (size_t)(y1 - y0) * c->w;
  for (size_t i = start; i < start + n; i++) {
    c->fb[i] = job->rgba;
    c->zb[i] = 0.0f;
  }
  if (c->face_priority)
    memset(c->face_priority + start, 0xff, n * sizeof *c->face_priority);
}

void swat3_canvas_clear(struct swat3_canvas *c, uint32_t rgba)
{
  if (!c || !c->fb || !c->zb)
    return;
  struct clear_canvas_job job = { c, rgba };
  if (c->w >= 256 && c->h >= 256)
    swat3_raster_parallel_rows(0, c->h, clear_canvas_rows, &job);
  else
    clear_canvas_rows(0, c->h, &job);
}

/* ---- Texture cache ------------------------------------------------------ */

_Static_assert((SWAT3_TEX_CACHE_MAX & (SWAT3_TEX_CACHE_MAX - 1)) == 0,
               "Texture cache index requires a power of two");
_Static_assert(SWAT3_TEX_CACHE_MAX <= UINT16_MAX, "Texture cache entries must fit the index");


static void tex_cache_free_s4(struct swat3_tex_cache *tc);

void swat3_tex_cache_init(struct swat3_tex_cache *tc, struct swat3_vfs *vfs)
{
  if (!tc)
    return;
  memset(tc, 0, sizeof *tc);
  tc->vfs = vfs;
}

void swat3_tex_cache_set_swat4(struct swat3_tex_cache *tc, const char *swat4_root)
{
  if (!tc)
    return;
  if (!swat4_root)
    swat4_root = "";
  if (strcmp(tc->swat4_root, swat4_root) != 0)
    tex_cache_free_s4(tc);
  snprintf(tc->swat4_root, sizeof tc->swat4_root, "%s", swat4_root);
}

static void free_floor_light_cache(struct swat3_floor_light_cache *fc);

void swat3_tex_cache_free(struct swat3_tex_cache *tc)
{
  if (!tc)
    return;
  tex_cache_free_s4(tc);
  for (size_t i = 0; i < tc->count; i++) {
    if (tc->entries[i].loaded)
      swat3_fmt_free_image(&tc->entries[i].img);
  }
  free(tc->brush_materials);
  swat3_decal_materials_free(tc->decal_materials);
  free_floor_light_cache(tc->floor_light_cache);
  free(tc->floor_light_cache);
  swat3_sky_cache_free(tc->sky_cache);
  if (tc->translucent_scene) {
    free_translucent_scene(tc->translucent_scene);
    free(tc->translucent_scene);
  }
  memset(tc, 0, sizeof *tc);
}

void swat3_tex_cache_use_map(struct swat3_tex_cache *tc, const char *map)
{
  if (!tc || !map || !*map || r_ieq(tc->active_map, map))
    return;
  const size_t len = strlen(map);
  if (len >= sizeof tc->active_map)
    return;

  char active_map[sizeof tc->active_map];
  memcpy(active_map, map, len + 1);
  struct swat3_vfs *vfs = tc->vfs;
  char s4_root[sizeof tc->swat4_root];
  memcpy(s4_root, tc->swat4_root, sizeof s4_root);
  uint8_t pal[768];
  uint8_t checked = tc->wal_palette_checked;
  uint8_t has_pal = tc->has_wal_palette;
  if (has_pal)
    memcpy(pal, tc->wal_palette, sizeof pal);
  swat3_tex_cache_free(tc);
  tc->vfs = vfs;
  memcpy(tc->swat4_root, s4_root, sizeof tc->swat4_root);
  tc->wal_palette_checked = checked;
  tc->has_wal_palette = has_pal;
  if (has_pal)
    memcpy(tc->wal_palette, pal, sizeof pal);
  memcpy(tc->active_map, active_map, len + 1);
}

struct swat4_tex_pkg {
  char name[64];
  struct swat4_ue2_pkg pkg;
  int failed;
  uint64_t last_use;
};

enum { SWAT4_UTX_CACHE = 32, SWAT4_UKX_CACHE = 32, SWAT4_GEAR_CACHE = 32 };

struct swat4_ukx_slot {
  char pkg[48];
  char obj[48];
  int is_viewmodel;
  int failed;
  struct swat4_ukx_mesh mesh;
};

struct swat4_gear_slot {
  char obj[48];
  int failed;
  struct swat3_gsm gsm;
};

struct swat4_tex_source {
  char map_name[48];
  struct swat4_ue2_pkg map_pkg;
  int map_tried;
  struct swat4_ue2_pkg gear_pkg;
  int gear_tried;
  struct swat4_tex_pkg utx[SWAT4_UTX_CACHE];
  size_t nutx;
  struct swat4_ukx_slot ukx[SWAT4_UKX_CACHE];
  size_t nukx;
  struct swat4_gear_slot gear[SWAT4_GEAR_CACHE];
  size_t ngear;
  struct swat4_ukx_anim_set char_anims;
  int char_anims_tried;
  int char_anims_ok;
  struct swat4_ukx_anim_set fp_hand_anims;
  int fp_hand_anims_tried;
  int fp_hand_anims_ok;
  uint64_t clock;
};

static void tex_cache_free_s4(struct swat3_tex_cache *tc)
{
  if (!tc || !tc->s4_src)
    return;
  struct swat4_tex_source *s = tc->s4_src;
  swat4_ue2_close(&s->map_pkg);
  swat4_ue2_close(&s->gear_pkg);
  for (size_t i = 0; i < s->nutx; i++)
    swat4_ue2_close(&s->utx[i].pkg);
  for (size_t i = 0; i < s->nukx; i++)
    swat4_ukx_free_mesh(&s->ukx[i].mesh);
  for (size_t i = 0; i < s->ngear; i++)
    swat3_fmt_free_gsm(&s->gear[i].gsm);
  if (s->char_anims_ok)
    swat4_ukx_free_anim_set(&s->char_anims);
  if (s->fp_hand_anims_ok)
    swat4_ukx_free_anim_set(&s->fp_hand_anims);
  free(s);
  tc->s4_src = NULL;
}

static const struct swat4_ue2_pkg *get_s4_pkg(struct swat3_tex_cache *tc,
                                              const char *pkg_name)
{
  if (!tc || !tc->swat4_root[0] || !pkg_name || !*pkg_name)
    return NULL;
  if (!tc->s4_src) {
    tc->s4_src = calloc(1, sizeof *tc->s4_src);
    if (!tc->s4_src)
      return NULL;
  }
  struct swat4_tex_source *s = tc->s4_src;
  s->clock++;
  for (size_t i = 0; i < s->nutx; i++) {
    if (r_ieq(s->utx[i].name, pkg_name)) {
      s->utx[i].last_use = s->clock;
      return s->utx[i].failed ? NULL : &s->utx[i].pkg;
    }
  }
  size_t slot = s->nutx;
  if (slot == SWAT4_UTX_CACHE) {
    slot = 0u;
    for (size_t i = 1; i < SWAT4_UTX_CACHE; i++) {
      if (s->utx[i].last_use < s->utx[slot].last_use)
        slot = i;
    }
    swat4_ue2_close(&s->utx[slot].pkg);
  } else {
    s->nutx++;
  }
  struct swat4_tex_pkg *up = &s->utx[slot];
  memset(up, 0, sizeof *up);
  snprintf(up->name, sizeof up->name, "%s", pkg_name);
  up->last_use = s->clock;
  if (swat4_ue2_open_named(tc->swat4_root, pkg_name, ".utx", &up->pkg) != 0 &&
      swat4_ue2_open_named(tc->swat4_root, pkg_name, ".s4m", &up->pkg) != 0) {
    up->failed = 1;
    return NULL;
  }
  return &up->pkg;
}

static int try_load_swat4_tex(struct swat3_tex_cache *tc, const char *name,
                              const char *mission, unsigned max_dim,
                              int world_mode, struct swat3_image *out)
{
  if (!tc || !tc->swat4_root[0] || !name || !*name || !out)
    return -1;
  int (*loader)(const char *, const struct swat4_ue2_pkg *, size_t,
                struct swat3_image *, unsigned) =
      world_mode ? swat4_ue2_load_texture_world : swat4_ue2_load_texture_resolved;
  const char *dot = strchr(name, '.');
  if (dot && dot > name && dot[1]) {
    char pkg[64];
    size_t plen = (size_t)(dot - name);
    if (plen >= sizeof pkg) plen = sizeof pkg - 1u;
    memcpy(pkg, name, plen);
    pkg[plen] = '\0';
    const struct swat4_ue2_pkg *p = get_s4_pkg(tc, pkg);
    size_t ei = 0;
    if (p && swat4_ue2_find_export(p, dot + 1, NULL, &ei) == 0 &&
        loader(tc->swat4_root, p, ei, out, max_dim) == 0)
      return 0;
    return -1;
  }

  const char *map = (mission && *mission) ? mission : tc->active_map;
  if (!map || !*map)
    return -1;
  if (!tc->s4_src) {
    tc->s4_src = calloc(1, sizeof *tc->s4_src);
    if (!tc->s4_src)
      return -1;
  }
  struct swat4_tex_source *s = tc->s4_src;
  if (!r_ieq(s->map_name, map)) {
    swat4_ue2_close(&s->map_pkg);
    memset(&s->map_pkg, 0, sizeof s->map_pkg);
    snprintf(s->map_name, sizeof s->map_name, "%s", map);
    s->map_tried = 0;
  }
  if (!s->map_tried) {
    s->map_tried = 1;
    if (swat4_ue2_open_named(tc->swat4_root, map, ".s4m", &s->map_pkg) != 0)
      memset(&s->map_pkg, 0, sizeof s->map_pkg);
  }
  const struct swat4_ue2_pkg *mp = s->map_pkg.nexports ? &s->map_pkg : NULL;
  if (!mp)
    return -1;

  size_t ei = 0;
  if (swat4_ue2_find_export(mp, name, NULL, &ei) == 0 &&
      loader(tc->swat4_root, mp, ei, out, max_dim) == 0)
    return 0;

  for (size_t ii = 0; ii < mp->nimports; ii++) {
    const char *on = swat4_ue2_name(mp, mp->imports[ii].object_name);
    if (!on || !r_ieq(on, name))
      continue;
    const char *cn = swat4_ue2_name(mp, mp->imports[ii].class_name);
    if (!cn || (!r_ieq(cn, "Texture") && !r_ieq(cn, "Shader") &&
                !r_ieq(cn, "TexPanner") && !r_ieq(cn, "TexScaler") &&
                !r_ieq(cn, "TexRotator") && !r_ieq(cn, "TexOscillator") &&
                !r_ieq(cn, "TexEnvMap") && !r_ieq(cn, "Cubemap") &&
                !r_ieq(cn, "Combiner") && !r_ieq(cn, "ColorModifier") &&
                !r_ieq(cn, "FinalBlend") && !r_ieq(cn, "MaterialSequence")))
      continue;
    const char *rp = swat4_ue2_obj_package(mp, -(int32_t)ii - 1);
    const struct swat4_ue2_pkg *up = rp ? get_s4_pkg(tc, rp) : NULL;
    if (up && swat4_ue2_find_export(up, name, NULL, &ei) == 0 &&
        loader(tc->swat4_root, up, ei, out, max_dim) == 0)
      return 0;
  }
  return -1;
}

static void ensure_wal_palette(struct swat3_tex_cache *tc)
{
  if (!tc || !tc->vfs || tc->wal_palette_checked)
    return;
  tc->wal_palette_checked = 1;
  uint8_t *buf = NULL;
  size_t len = 0;
  int ok = swat3_vfs_slurp(tc->vfs, "tools/worldcraft/wc.pal", &buf, &len);
  if (ok != 0)
    ok = swat3_vfs_slurp_basename(tc->vfs, "wc.pal", &buf, &len);
  if (ok == 0 && buf && len >= 768u) {
    memcpy(tc->wal_palette, buf, 768u);
    tc->has_wal_palette = 1;
  }
  free(buf);
}

static void upgrade_s3_world_tex_to_s4(struct swat3_tex_cache *tc,
                                       const char *name,
                                       uint32_t wal_flags,
                                       struct swat3_image *img)
{
  if (!tc || !tc->swat4_root[0] || !name || !*name || !img || !img->px ||
      !img->w || !img->h || strchr(name, '.') != NULL)
    return;
  if ((wal_flags & (0x4u | 0x10u | 0x20u | 0x80u)) != 0u)
    return;
  if (r_ieq(name, "clip") || r_ieq(name, "black") || r_ieq(name, "transparent") ||
      r_ieq(name, "trigger") || r_ieq(name, "origin") || r_ieq(name, "hint") ||
      r_ieq(name, "skip"))
    return;

  const size_t npx = (size_t)img->w * img->h;
  double sum_r = 0.0, sum_g = 0.0, sum_b = 0.0;
  size_t n_vis = 0, n_trans = 0;
  for (size_t i = 0; i < npx; i++) {
    uint32_t c = img->px[i];
    uint32_t a = c & 0xffu;
    if (a >= 16u && a < 248u)
      return; /* Preserve true translucent glass/alpha fades intact. */
    if (a < 16u) {
      n_trans++;
      continue;
    }
    sum_r += (double)((c >> 24) & 0xffu);
    sum_g += (double)((c >> 16) & 0xffu);
    sum_b += (double)((c >> 8) & 0xffu);
    n_vis++;
  }
  if (n_vis == 0u)
    return;
  const float or_r = (float)(sum_r / (double)n_vis);
  const float or_g = (float)(sum_g / (double)n_vis);
  const float or_b = (float)(sum_b / (double)n_vis);

  static const char *const k_keep[] = {
    "water", "mirror", "flolense", "light_spot", "fire", "windowbox", "portal"
  };
  for (size_t i = 0; i < sizeof k_keep / sizeof k_keep[0]; i++) {
    if (r_icontains(name, k_keep[i]))
      return;
  }

  uint32_t h = 2166136261u;
  for (const char *p = name; *p; p++)
    h = (h ^ (uint8_t)r_lo(*p)) * 16777619u;

  const char *cands[4] = { NULL, NULL, NULL, NULL };
  size_t ncands = 0;
  unsigned max_dim = 256u;

  if ((r_icontains(name, "door") && !r_icontains(name, "doortrim") &&
       !r_icontains(name, "doorframe")) ||
      r_icontains(name, "dor1") || r_icontains(name, "fencedr") ||
      r_icontains(name, "sheddoor") || r_icontains(name, "frigdoor")) {
    if (r_icontains(name, "metal") || r_icontains(name, "steel") ||
        r_icontains(name, "iron") || r_icontains(name, "frig") ||
        r_icontains(name, "fence")) {
      cands[0] = "Doors_Tex.door_door_metal";
      cands[1] = "Doors_Tex.door_metaldoor05";
      cands[2] = "Doors_Tex.door_silmetaldoor";
      ncands = 3u;
    } else {
      cands[0] = "Doors_Tex.door_door01";
      cands[1] = "Doors_Tex.door_door04";
      cands[2] = "Doors_Tex.door_door05";
      cands[3] = "Doors_Tex.door_ten_frontdoor";
      ncands = 4u;
    }
  } else if (r_icontains(name, "doortrim") || r_icontains(name, "doorframe")) {
    cands[0] = "Doors_Tex.door_doorframe01"; cands[1] = "Doors_Tex.door_vip_doorframe";
    ncands = 2u;
  } else if (r_icontains(name, "shrub") || r_icontains(name, "ivey") ||
             r_icontains(name, "ivy") || r_icontains(name, "bush") ||
             r_icontains(name, "hedge") || r_icontains(name, "plant") ||
             r_icontains(name, "tree") || r_icontains(name, "foliage")) {
    cands[0] = "Outdoors_Tex.out_cityplant"; cands[1] = "Silence_Tex.sil_bushdry";
    cands[2] = "Con_Tex.con_grass";
    ncands = 3u;
  } else if (r_icontains(name, "tarpe") || r_icontains(name, "tarp") ||
             r_icontains(name, "awning") || r_icontains(name, "canvas")) {
    cands[0] = "Outdoors_Tex.out_fencetarp"; cands[1] = "Silence_Tex.sil_bedcourtain";
    ncands = 2u;
  } else if (r_icontains(name, "lawn") || r_icontains(name, "gras")) {
    cands[0] = "Con_Tex.con_grass"; cands[1] = "Silence_Tex.sil_trgrass";
    ncands = 2u;
  } else if (r_icontains(name, "yard") || r_icontains(name, "dirt") || r_icontains(name, "mud")) {
    cands[0] = "Con_Tex.con_dirtpatch"; cands[1] = "Silence_Tex.sil_rockgrass";
    ncands = 2u;
  } else if (r_icontains(name, "street") || r_icontains(name, "paving") || r_icontains(name, "asphalt")) {
    cands[0] = "Outdoors_Tex.out_street08"; cands[1] = "Outdoors_Tex.out_asphalt02";
    ncands = 2u;
  } else if (r_icontains(name, "sidewalk") || r_icontains(name, "walkway")) {
    cands[0] = "Outdoors_Tex.out_sidewalk01";
    ncands = 1u;
  } else if (r_icontains(name, "brick") || r_icontains(name, "stone") || r_icontains(name, "stn")) {
    cands[0] = "Outdoors_Tex.out_brickwall01"; cands[1] = "Con_Tex.con_brickwall";
    cands[2] = "RedLibrary_Tex.red_brick"; cands[3] = "Silence_Tex.sil_rockwall";
    ncands = 4u;
  } else if (r_icontains(name, "cement") || r_icontains(name, "conc") ||
             r_icontains(name, "ramp") || r_icontains(name, "garage")) {
    cands[0] = "Con_Tex.con_concrete"; cands[1] = "VIP_Tex.vip_cement01";
    cands[2] = "Outdoors_Tex.concretewall";
    ncands = 3u;
  } else if (r_icontains(name, "siding") || r_icontains(name, "eaves") || r_icontains(name, "shutter")) {
    cands[0] = "Silence_Tex.sil_woodwall01"; cands[1] = "Silence_Tex.sil_wood01";
    ncands = 2u;
  } else if (r_icontains(name, "fence")) {
    cands[0] = "Silence_Tex.sil_fence01"; cands[1] = "Repo_Tex.repo_fence";
    ncands = 2u;
  } else if (r_icontains(name, "roof") || r_icontains(name, "rood") || r_icontains(name, "barreltile")) {
    cands[0] = "Silence_Tex.sil_roofing"; cands[1] = "Repo_Tex.repo_roof";
    ncands = 2u;
  } else if (r_icontains(name, "stucco")) {
    cands[0] = "Tenement_Tex.ten_stucco"; cands[1] = "Bar_Tex.bstucco";
    cands[2] = "Barbershop_tex.bshopstucco";
    ncands = 3u;
  } else if (r_icontains(name, "woodfloor") || r_icontains(name, "wdfloor") ||
             r_icontains(name, "slatfloor") || r_icontains(name, "oakfl") ||
             r_icontains(name, "flr") || r_icontains(name, "floor") ||
             r_icontains(name, "tread")) {
    cands[0] = "Tenement_Tex.ten_woodfloor01"; cands[1] = "Silence_Tex.sil_woodfloor02";
    cands[2] = "RedLibrary_Tex.red_wood_floor02"; cands[3] = "Bar_Tex.bar_woodfloor";
    ncands = 4u;
  } else if (r_icontains(name, "marb")) {
    cands[0] = "Hotel.hot_creammarble"; cands[1] = "Jewel_Tex.jewel_creammarble01";
    ncands = 2u;
  } else if (r_icontains(name, "bathtile") || r_icontains(name, "walltile") ||
             r_icontains(name, "bathfloor") || r_icontains(name, "bath2") ||
             r_icontains(name, "bathaccent")) {
    cands[0] = "Hotel.hot_bathroom_walltile"; cands[1] = "RedLibrary_Tex.red_bathroom_walltile";
    cands[2] = "Tenement_Tex.ten_bathfloor";
    ncands = 3u;
  } else if (r_icontains(name, "toilet") || r_icontains(name, "porcel")) {
    cands[0] = "Silence_Tex.sil_bathtoilet"; cands[1] = "Silence_Tex.sil_bathsink";
    ncands = 2u;
  } else if (r_icontains(name, "tile") || r_icontains(name, "kitchenfloor")) {
    cands[0] = "Bar_Tex.bar_floortile"; cands[1] = "Tenement_Tex.ten_tile01";
    cands[2] = "Silence_Tex.sil_tile01"; cands[3] = "Con_Tex.con_tile";
    ncands = 4u;
  } else if (r_icontains(name, "carp") || r_icontains(name, "shag") ||
             r_icontains(name, "rugs") || r_icontains(name, "couch") ||
             r_icontains(name, "sofa") || r_icontains(name, "futon") ||
             r_icontains(name, "mattress") || r_icontains(name, "quilt") ||
             r_icontains(name, "sheet") || r_icontains(name, "bed")) {
    cands[0] = "Hotel.hot_roomcarpet"; cands[1] = "Silence_Tex.sil_carpet01";
    cands[2] = "Silence_Tex.sil_carpet02"; cands[3] = "VIP_Tex.vip_carpet01";
    ncands = 4u;
  } else if (r_icontains(name, "curtain") || r_icontains(name, "drape") ||
             r_icontains(name, "blind") || r_icontains(name, "towel") ||
             r_icontains(name, "bathmat") || r_icontains(name, "entrymat") ||
             r_icontains(name, "weave") || r_icontains(name, "cloth") ||
             r_icontains(name, "laundry") || r_icontains(name, "shirt") ||
             r_icontains(name, "shade")) {
    cands[0] = "Silence_Tex.sil_bathcurt"; cands[1] = "Silence_Tex.sil_bedcourtain";
    cands[2] = "Silence_Tex.sil_bathrugs"; cands[3] = "Silence_Tex.sil_bedsheet1";
    ncands = 4u;
  } else if (r_icontains(name, "wallpap") || r_icontains(name, "stairpap") ||
             r_icontains(name, "papr")) {
    cands[0] = "Hotel.hot_wallpaper01"; cands[1] = "Bar_Tex.bar_paperwall";
    cands[2] = "Silence_Tex.sil_wall04";
    ncands = 3u;
  } else if (r_icontains(name, "paneling") || r_icontains(name, "wainscot") ||
             r_icontains(name, "walbrds") || r_icontains(name, "sidepanel") ||
             r_icontains(name, "drpanel") || r_icontains(name, "kitpanel")) {
    cands[0] = "Silence_Tex.sil_cavewoodpanel"; cands[1] = "Jewel_Tex.jewelwall01panel";
    ncands = 2u;
  } else if (r_icontains(name, "ceiling") || r_icontains(name, "porchclg")) {
    cands[0] = "Hotel.hot_ceiling"; cands[1] = "Silence_Tex.sil_ceiling01";
    cands[2] = "AMC_Tex.amc_ceiling";
    ncands = 3u;
  } else if (r_icontains(name, "ply") || r_icontains(name, "crate") || r_icontains(name, "box")) {
    cands[0] = "Repo_Tex.repo_plywood"; cands[1] = "Con_Tex.con_plywood";
    ncands = 2u;
  } else if (r_icontains(name, "cabinet") || r_icontains(name, "dresser") ||
             r_icontains(name, "cornrunit") || r_icontains(name, "stove") ||
             r_icontains(name, "oven") || r_icontains(name, "frig") ||
             r_icontains(name, "wshing") || r_icontains(name, "dryer")) {
    cands[0] = "Furniture_Tex.cabinet_01"; cands[1] = "Silence_Tex.sil_cabinet_basement";
    cands[2] = "Furniture_Tex.stove"; cands[3] = "Silence_Tex.sil_kitchenwood";
    ncands = 4u;
  } else if (r_icontains(name, "trim") || r_icontains(name, "wallbase") ||
             r_icontains(name, "furnt") || r_icontains(name, "table") ||
             r_icontains(name, "desk") || r_icontains(name, "cab") ||
             r_icontains(name, "oak") || r_icontains(name, "teak") ||
             r_icontains(name, "maple") || r_icontains(name, "mohagny") ||
             r_icontains(name, "wood") || r_icontains(name, "bark") ||
             r_icontains(name, "beam") || r_icontains(name, "slat") ||
             r_icontains(name, "louvers") || r_icontains(name, "stool") ||
             r_icontains(name, "chair") || r_icontains(name, "wicker") ||
             r_icontains(name, "cane") || r_icontains(name, "book") ||
             r_icontains(name, "fanblade")) {
    cands[0] = "RedLibrary_Tex.red_furnwood"; cands[1] = "Hotel.hot_furnwood";
    cands[2] = "Silence_Tex.sil_kitchenwood"; cands[3] = "Silence_Tex.sil_wood02";
    ncands = 4u;
  } else if (r_icontains(name, "clock")) {
    cands[0] = "wall_Tex.wall_clock"; ncands = 1u;
  } else if (r_icontains(name, "calendar")) {
    cands[0] = "wall_Tex.wall_calendars"; ncands = 1u;
  } else if (r_icontains(name, "switch") || r_icontains(name, "outlet")) {
    cands[0] = "wall_Tex.wall_lightswitch"; ncands = 1u;
  } else if (r_icontains(name, "circuit") || r_icontains(name, "fuse")) {
    cands[0] = "wall_Tex.wall_fusebox"; ncands = 1u;
  } else if (r_icontains(name, "lamp")) {
    cands[0] = "wall_Tex.wall_ceilinglamp"; ncands = 1u;
  } else if (r_icontains(name, "acunit") || r_icontains(name, "furnc") || r_icontains(name, "wtrheat")) {
    cands[0] = "Silence_Tex.sil_air_conditioner"; ncands = 1u;
  } else if (r_icontains(name, "pict") || r_icontains(name, "painting") ||
             r_icontains(name, "poster") || r_icontains(name, "babypict")) {
    cands[0] = "Silence_Tex.sil_badart"; cands[1] = "Silence_Tex.sil_10commandments";
    ncands = 2u;
  } else if (r_icontains(name, "railing") || r_icontains(name, "wrought") ||
             r_icontains(name, "wrtiron") || r_icontains(name, "iron") ||
             r_icontains(name, "grate") || r_icontains(name, "brass")) {
    cands[0] = "Doors_Tex.door_iron_black"; cands[1] = "Silence_Tex.sil_brass";
    ncands = 2u;
  } else if (r_icontains(name, "steel") || r_icontains(name, "metal") ||
             r_icontains(name, "shmtl") || r_icontains(name, "airduct") ||
             r_icontains(name, "conduit") || r_icontains(name, "vent") ||
             r_icontains(name, "correg")) {
    cands[0] = "Doors_Tex.door_door_metal"; cands[1] = "Outdoors_Tex.out_metalplate";
    ncands = 2u;
  } else if (r_icontains(name, "glass") || r_icontains(name, "window")) {
    cands[0] = "Silence_Tex.sil_bath_glass01"; cands[1] = "Silence_Tex.sil_basementwindow01";
    ncands = 2u;
  } else if (r_icontains(name, "plaster") || r_icontains(name, "plast") ||
             r_icontains(name, "paint") || r_icontains(name, "wall") ||
             r_icontains(name, "white") || r_icontains(name, "baren") ||
             r_icontains(name, "default") || r_icontains(name, "kitcolor") ||
             r_icontains(name, "rosette")) {
    cands[0] = "Hotel.hot_plaster"; cands[1] = "Jewel_Tex.jewel_paintedwall";
    cands[2] = "Silence_Tex.sil_wall01"; cands[3] = "Con_Tex.con_wall01";
    ncands = 4u;
  } else {
    /* Color-matched catch-all so every remaining opaque SWAT 3 texture gets crisp SWAT 4 detail. */
    if (or_g > or_r + 12.0f && or_g > or_b + 12.0f) {
      cands[0] = "Con_Tex.con_grass"; cands[1] = "Silence_Tex.sil_bushdry";
      ncands = 2u;
    } else if (or_r > or_b + 20.0f && or_g > or_b + 8.0f) {
      cands[0] = "RedLibrary_Tex.red_furnwood"; cands[1] = "Silence_Tex.sil_wood02";
      ncands = 2u;
    } else if (fabsf(or_r - or_b) <= 14.0f && (or_r + or_g + or_b) * (1.0f / 3.0f) < 135.0f) {
      cands[0] = "Con_Tex.con_concrete"; cands[1] = "Outdoors_Tex.concretewall";
      ncands = 2u;
    } else {
      cands[0] = "Hotel.hot_plaster"; cands[1] = "Tenement_Tex.ten_stucco";
      cands[2] = "Jewel_Tex.jewel_paintedwall";
      ncands = 3u;
    }
  }

  if (ncands == 0u)
    return;

  struct swat3_image s4_img = {0};
  for (size_t k = 0; k < ncands; k++) {
    const char *pick = cands[(h + k) % ncands];
    if (pick && try_load_swat4_tex(tc, pick, NULL, max_dim, 1, &s4_img) == 0 &&
        s4_img.px && s4_img.w && s4_img.h)
      break;
    swat3_fmt_free_image(&s4_img);
  }
  if (!s4_img.px || !s4_img.w || !s4_img.h)
    return;

  const size_t sn = (size_t)s4_img.w * s4_img.h;
  double sr = 0.0, sg = 0.0, sb = 0.0;
  for (size_t i = 0; i < sn; i++) {
    uint32_t c = s4_img.px[i];
    sr += (double)((c >> 24) & 0xffu);
    sg += (double)((c >> 16) & 0xffu);
    sb += (double)((c >> 8) & 0xffu);
  }
  float mr = (float)(sr / (double)sn); if (mr < 18.0f) mr = 18.0f;
  float mg = (float)(sg / (double)sn); if (mg < 18.0f) mg = 18.0f;
  float mb = (float)(sb / (double)sn); if (mb < 18.0f) mb = 18.0f;
  float kr = 0.35f + 0.65f * (or_r / mr);
  float kg = 0.35f + 0.65f * (or_g / mg);
  float kb = 0.35f + 0.65f * (or_b / mb);
  if (kr < 0.42f) kr = 0.42f; else if (kr > 1.65f) kr = 1.65f;
  if (kg < 0.42f) kg = 0.42f; else if (kg > 1.65f) kg = 1.65f;
  if (kb < 0.42f) kb = 0.42f; else if (kb > 1.65f) kb = 1.65f;

  for (unsigned y = 0; y < s4_img.h; y++) {
    unsigned oy = (n_trans > 0u) ? ((y * img->h) / s4_img.h) : 0u;
    for (unsigned x = 0; x < s4_img.w; x++) {
      size_t i = (size_t)y * s4_img.w + x;
      if (n_trans > 0u) {
        unsigned ox = (x * img->w) / s4_img.w;
        if ((img->px[(size_t)oy * img->w + ox] & 0xffu) < 128u) {
          s4_img.px[i] = 0x00000000u;
          continue;
        }
      }
      uint32_t c = s4_img.px[i];
      int r = (int)((float)((c >> 24) & 0xffu) * kr + 0.5f);
      int g = (int)((float)((c >> 16) & 0xffu) * kg + 0.5f);
      int b = (int)((float)((c >> 8) & 0xffu) * kb + 0.5f);
      if (r < 0) r = 0; else if (r > 255) r = 255;
      if (g < 0) g = 0; else if (g > 255) g = 255;
      if (b < 0) b = 0; else if (b > 255) b = 255;
      s4_img.px[i] = ((uint32_t)r << 24) | ((uint32_t)g << 16) |
                     ((uint32_t)b << 8) | 0xffu;
    }
  }

  free(img->px);
  *img = s4_img;
}

static void make_fallback_tex(const char *name, struct swat3_image *out)
{
  uint32_t h = 2166136261u;
  for (const char *p = name; *p; p++)
    h = (h ^ (uint8_t)r_lo(*p)) * 16777619u;
  uint8_t br = (uint8_t)(110 + (h & 63u));
  uint8_t bg = (uint8_t)(105 + ((h >> 8) & 63u));
  uint8_t bb = (uint8_t)(98 + ((h >> 16) & 63u));

  out->w = 32;
  out->h = 32;
  out->px = malloc(32u * 32u * sizeof(uint32_t));
  if (!out->px)
    return;
  for (unsigned y = 0; y < 32; y++) {
    for (unsigned x = 0; x < 32; x++) {
      int mortar = (y % 8 == 0) || (((x + ((y / 8) & 1u) * 8u) % 16u) == 0);
      int d = mortar ? -22 : (int)(((x * 7u + y * 13u) & 15u) - 7);
      int r = (int)br + d, g = (int)bg + d, b = (int)bb + d;
      if (r < 20) r = 20; else if (r > 245) r = 245;
      if (g < 20) g = 20; else if (g > 245) g = 245;
      if (b < 20) b = 20; else if (b > 245) b = 245;
      out->px[y * 32u + x] = ((uint32_t)r << 24) | ((uint32_t)g << 16) |
                             ((uint32_t)b << 8) | 0xffu;
    }
  }
}

enum texture_scope { TEXTURE_UNSCOPED, TEXTURE_EXACT, TEXTURE_WORLD };

static const struct swat3_tex_entry *get_texture(struct swat3_tex_cache *tc, const char *name,
                            int colorkey_mode, enum texture_scope scope, const char *mission)
{
  if (!tc || !name || !*name || (mission && strlen(mission) >= sizeof tc->entries[0].mission))
    return NULL;

  uint32_t hash = 2166136261u ^ (uint32_t)colorkey_mode ^ ((uint32_t)scope * 0x95afb65eu);
  if (mission)
    for (const char *p = mission; *p; p++)
      hash = (hash ^ (uint8_t)r_lo(*p)) * 16777619u;
  size_t length = 0;
  while (name[length]) {
    if (length + 1 == sizeof tc->entries[0].name)
      return NULL;
    hash = (hash ^ (uint8_t)r_lo(name[length])) * 16777619u;
    length++;
  }

  const size_t slot_mask = 2 * SWAT3_TEX_CACHE_MAX - 1;
  size_t slot = hash & slot_mask;
  while (tc->slots[slot]) {
    const struct swat3_tex_entry *hit = &tc->entries[tc->slots[slot] - 1];
    if (hit->hash == hash && hit->colorkey_mode == colorkey_mode && hit->scope == (int)scope &&
        r_ieq(hit->name, name) && r_ieq(hit->mission, mission ? mission : ""))
      return hit->loaded ? hit : NULL;
    slot = (slot + 1) & slot_mask;
  }
  if (tc->count >= SWAT3_TEX_CACHE_MAX)
    return NULL;

  struct swat3_image image = {0};
  uint8_t is_wal = 0;
  uint32_t wal_flags = 0, wal_contents = 0, wal_value = 0;
  const int is_s4_ui = (scope == TEXTURE_EXACT && strncmp(name, "@s4ui:", 6) == 0);
  const int has_path = strchr(name, '/') || strchr(name, '\\');
  if (tc->vfs && !is_s4_ui) {
    uint8_t *buf = NULL;
    size_t len = 0;
    int ok = -1;
    if (scope == TEXTURE_WORLD)
      ok = swat3_vfs_slurp_world_texture(tc->vfs, mission, name, &buf, &len);
    else if (mission)
      ok = swat3_vfs_slurp_mission(tc->vfs, mission, name, &buf, &len);
    else if (scope == TEXTURE_EXACT || has_path)
      ok = swat3_vfs_slurp(tc->vfs, name, &buf, &len);
    if (ok != 0 && scope == TEXTURE_UNSCOPED)
      ok = swat3_vfs_slurp_basename(tc->vfs, name, &buf, &len);
    if (ok == 0 && buf) {
      if (swat3_fmt_load_image(buf, len, colorkey_mode, &image) != 0) {
        struct swat3_wal wal;
        if (swat3_fmt_load_wal(buf, len, &wal) == 0) {
          ensure_wal_palette(tc);
          const uint8_t *pal = tc->has_wal_palette ? tc->wal_palette : NULL;
          if (swat3_fmt_wal_to_image(&wal, pal, colorkey_mode, &image) == 0) {
            is_wal = 1;
            wal_flags = wal.flags;
            wal_contents = wal.contents;
            wal_value = wal.value;
          }
        }
      }
      free(buf);
    }
  }
  int loaded_from_s4_world = 0;
  int decoded = image.px != NULL;
  if (decoded && scope == TEXTURE_WORLD && tc->swat4_root[0] && !has_path)
    upgrade_s3_world_tex_to_s4(tc, name, wal_flags, &image);
  if (!image.px && tc->swat4_root[0]) {
    if (is_s4_ui)
      (void)try_load_swat4_tex(tc, name + 6, NULL, 0u, 0, &image);
    else if (!has_path) {
      (void)try_load_swat4_tex(tc, name, mission, 256u, scope == TEXTURE_WORLD, &image);
      if (scope == TEXTURE_WORLD && image.px)
        loaded_from_s4_world = 1;
    }
    decoded = image.px != NULL;
  }
  if (!image.px && scope == TEXTURE_EXACT)
    return NULL;
  if (!image.px && !has_path && scope == TEXTURE_WORLD && tc->swat4_root[0]) {
    const char *fb = "Con_Tex.con_concrete";
    if (r_icontains(name, "plumbing") || r_icontains(name, "pipe"))
      fb = "MetalShaders.ms_ultra_dull_shader";
    else if (r_icontains(name, "roof") || r_icontains(name, "rooe"))
      fb = "Outdoors_Tex.concretewall";
    if (try_load_swat4_tex(tc, fb, NULL, 256u, 1, &image) != 0 &&
        strcmp(fb, "Con_Tex.con_concrete") != 0)
      (void)try_load_swat4_tex(tc, "Con_Tex.con_concrete", NULL, 256u, 1, &image);
    decoded = image.px != NULL;
    if (decoded)
      loaded_from_s4_world = 1;
  }
  if (!image.px && !has_path)
    make_fallback_tex(name, &image);

  struct swat3_tex_entry *e = &tc->entries[tc->count++];
  tc->slots[slot] = (uint16_t)tc->count;
  e->hash = hash;
  memcpy(e->name, name, length + 1);
  if (mission)
    memcpy(e->mission, mission, strlen(mission) + 1);
  e->scope = scope;
  e->img = image;
  e->loaded = image.px != NULL;
  e->colorkey_mode = colorkey_mode;
  e->is_wal = is_wal;
  e->wal_flags = wal_flags;
  e->wal_contents = wal_contents;
  e->wal_value = wal_value;
  if (decoded && colorkey_mode && scope != TEXTURE_EXACT) {
    const size_t count = (size_t)image.w * image.h;
    size_t a0 = 0, a_partial = 0, a255 = 0;
    for (size_t i = 0; i < count; i++) {
      const unsigned alpha = image.px[i] & 255u;
      if (alpha == 0u) a0++;
      else if (alpha == 255u) a255++;
      else if (alpha >= 16u) a_partial++;
    }
    if (loaded_from_s4_world && a_partial > 0u &&
        a0 * 100u >= count && a255 * 10u >= count && a_partial * 10u <= count * 3u) {
      for (size_t i = 0; i < count; i++) {
        uint32_t a = ((image.px[i] & 0xffu) >= 128u) ? 255u : 0u;
        image.px[i] = (image.px[i] & 0xffffff00u) | a;
      }
      a_partial = 0u;
    }
    e->has_opaque_alpha = (a255 > 0u);
    e->has_partial_alpha = (a_partial > 0u);
  } else {
    e->has_opaque_alpha = e->loaded;
  }
  return e->loaded ? e : NULL;
}

static const struct swat3_image *entry_image(const struct swat3_tex_entry *entry)
{
  return entry ? &entry->img : NULL;
}

const struct swat3_tex_entry *swat3_tex_cache_world_entry(struct swat3_tex_cache *tc, const char *name)
{
  if (tc && tc->active_map[0])
    return get_texture(tc, name, 1, TEXTURE_WORLD, tc->active_map);
  return get_texture(tc, name, 1, TEXTURE_UNSCOPED, NULL);
}

const struct swat3_image *swat3_tex_cache_get(struct swat3_tex_cache *tc,
                                             const char *name, int colorkey_mode)
{
  return entry_image(get_texture(tc, name, colorkey_mode, TEXTURE_UNSCOPED, NULL));
}

const struct swat3_image *swat3_tex_cache_get_world(struct swat3_tex_cache *tc, const char *name)
{
  return entry_image(swat3_tex_cache_world_entry(tc, name));
}

const struct swat3_image *swat3_tex_cache_get_asset(struct swat3_tex_cache *tc,
                                     const char *mission, const char *path, int colorkey_mode)
{
  return entry_image(get_texture(tc, path, colorkey_mode, TEXTURE_EXACT, mission));
}

const struct swat3_image *swat3_tex_cache_get_swat4_ui(struct swat3_tex_cache *tc,
                                                       const char *pkg,
                                                       const char *obj)
{
  if (!tc || !tc->swat4_root[0] || !pkg || !*pkg || !obj || !*obj)
    return NULL;
  char key[128];
  int n = snprintf(key, sizeof key, "@s4ui:%s.%s", pkg, obj);
  if (n <= 0 || (size_t)n >= sizeof key)
    return NULL;
  return entry_image(get_texture(tc, key, 0, TEXTURE_EXACT, NULL));
}

static const struct swat4_ukx_mesh *get_or_load_s4_ukx(struct swat3_tex_cache *tc,
                                                       const char *pkg,
                                                       const char *obj,
                                                       int is_viewmodel)
{
  if (!tc || !tc->swat4_root[0] || !pkg || !*pkg)
    return NULL;
  if (!tc->s4_src) {
    tc->s4_src = calloc(1, sizeof *tc->s4_src);
    if (!tc->s4_src)
      return NULL;
  }
  struct swat4_tex_source *s = tc->s4_src;
  const char *on = (obj && *obj) ? obj : "";
  for (size_t i = 0; i < s->nukx; i++) {
    if (s->ukx[i].is_viewmodel == is_viewmodel &&
        r_ieq(s->ukx[i].pkg, pkg) && r_ieq(s->ukx[i].obj, on))
      return s->ukx[i].failed ? NULL : &s->ukx[i].mesh;
  }
  if (s->nukx >= SWAT4_UKX_CACHE)
    return NULL;
  struct swat4_ukx_slot *sl = &s->ukx[s->nukx++];
  memset(sl, 0, sizeof *sl);
  snprintf(sl->pkg, sizeof sl->pkg, "%s", pkg);
  snprintf(sl->obj, sizeof sl->obj, "%s", on);
  sl->is_viewmodel = is_viewmodel;
  if (swat4_ukx_load_mesh(tc->swat4_root, pkg, on[0] ? on : NULL,
                          is_viewmodel, &sl->mesh) != 0) {
    sl->failed = 1;
    return NULL;
  }
  return &sl->mesh;
}

const struct swat4_ukx_mesh *swat3_tex_cache_get_swat4_weapon_ukx(
    struct swat3_tex_cache *tc, const char *weapon_key)
{
  const char *pkg = "FP_M4A1mg";
  if (weapon_key && *weapon_key) {
    static const struct { const char *key; const char *ukx; } k_map[] = {
      { "M4A1MG", "FP_M4A1mg" }, { "M4MG", "FP_M4A1mg" }, { "coltm4a1", "FP_M4A1mg" },
      { "m4", "FP_M4A1mg" }, { "m4a1", "FP_M4A1mg" },
      { "m4_s", "FP_M4A1mg" }, { "m4_c", "FP_M4A1mg" }, { "m4_sc", "FP_M4A1mg" },
      { "m4_a", "FP_M4A1mg" }, { "m4_as", "FP_M4A1mg" }, { "m4_ac", "FP_M4A1mg" }, { "m4_asc", "FP_M4A1mg" },
      { "m4_r", "FP_M4A1mg" }, { "m4_rs", "FP_M4A1mg" }, { "m4_rc", "FP_M4A1mg" }, { "m4_rsc", "FP_M4A1mg" },
      { "m4_apt", "FP_M4A1mg" }, { "m4_apts", "FP_M4A1mg" }, { "m4_aptc", "FP_M4A1mg" }, { "m4_aptsc", "FP_M4A1mg" },
      { "ColtAccurizedRifle", "FP_AR_15SD" }, { "ar15", "FP_AR_15SD" }, { "win70", "FP_AR_15SD" },
      { "m1a_w", "FP_AR_15SD" }, { "m1a_s", "FP_AR_15SD" }, { "m1a_f", "FP_AR_15SD" },
      { "AK47MG", "FP_AK47" }, { "AK74MG", "FP_AK47" }, { "AK74suMG", "FP_AK47" }, { "ak47", "FP_AK47" },
      { "G36kMG", "FP_G36k" }, { "BadGuyG36kMG", "FP_G36k" }, { "g36_r3", "FP_G36k" }, { "g36_r3c", "FP_G36k" }, { "aug", "FP_G36k" },
      { "SAWMG", "fp_SAW" }, { "BadguySAWMG", "fp_SAW" }, { "FNP90SMG", "fp_fnp90" },
      { "UZISMG", "FP_uzi" }, { "IngramHG", "FP_uzi" }, { "uzi", "FP_uzi" }, { "TEC9SMG", "fp_tec9" },
      { "SilencedMP5SMG", "FP_mp5SMGsilenced" }, { "BadguySilencedMP5SMG", "FP_mp5SMGsilenced" },
      { "mp5sd", "FP_mp5SMGsilenced" }, { "mp5s", "FP_mp5SMGsilenced" },
      { "mp5sda2_a", "FP_mp5SMGsilenced" }, { "mp5sda3", "FP_mp5SMGsilenced" }, { "mp5sda3_a", "FP_mp5SMGsilenced" },
      { "MP5SMG", "FP_mp5SMG" }, { "BadguyMP5SMG", "FP_mp5SMG" },
      { "HK53SMG", "FP_mp5SMG" }, { "mp5a4", "FP_mp5SMG" }, { "mp5", "FP_mp5SMG" },
      { "mp5a2_a", "FP_mp5SMG" }, { "mp5a3", "FP_mp5SMG" }, { "mp5a3_a", "FP_mp5SMG" },
      { "UMP45SMG", "FP_UMPsmg" }, { "BadguyUMP45SMG", "FP_UMPsmg" }, { "ump45", "FP_UMPsmg" }, { "ump45_a", "FP_UMPsmg" },
      { "M1Super90SG", "FP_m1super90" }, { "m1super90", "FP_m1super90" },
      { "M4Super90SG", "FP_m4super90sg" }, { "BadguyM4Super90SG", "FP_m4super90sg" }, { "benelli", "FP_m4super90sg" },
      { "NovaPumpSG", "FP_NovaPumpShotgun" }, { "Pump1SG", "FP_NovaPumpShotgun" },
      { "Pump2RifleGripSG", "FP_NovaPumpShotgun" }, { "LessLethalSG", "FP_NovaPumpShotgun" },
      { "benellim4", "FP_NovaPumpShotgun" }, { "1187", "FP_NovaPumpShotgun" },
      { "BreachingSG", "FP_BreachingSG" },
      { "CSBallLauncher", "FP_paintball" }, { "HK69GrenadeLauncher", "FP_HK69" },
      { "ColtM1911HG", "FP_coltHG" }, { "BadguyColtM1911HG", "FP_coltHG" },
      { "VIPColtM1911HG", "FP_coltHG" }, { "m1911", "FP_coltHG" }, { "1911", "FP_coltHG" }, { "mk23_s", "FP_coltHG" },
      { "Glock9mmHG", "FP_9mmPistol" }, { "BerettaM9HG", "FP_9mmPistol" },
      { "USP40HG", "FP_9mmPistol" }, { "ScorpionHG", "FP_9mmPistol" },
      { "glock_hip", "FP_9mmPistol" }, { "Glock_shld", "FP_9mmPistol" }, { "Glock_ankle", "FP_9mmPistol" },
      { "CZ75", "FP_9mmPistol" }, { "Makarov", "FP_9mmPistol" }, { "scorpion", "FP_9mmPistol" },
      { "PythonRevolverHG", "FP_Revolver" }, { "DesertEagleHG", "fp_deserteagle" },
      { "Taser", "FP_taser" }, { "Stingray", "FP_taser" }
    };
    for (size_t i = 0; i < sizeof k_map / sizeof k_map[0]; i++) {
      if (r_ieq(weapon_key, k_map[i].key)) {
        pkg = k_map[i].ukx;
        break;
      }
    }
  }
  const struct swat4_ukx_mesh *m = get_or_load_s4_ukx(tc, pkg, NULL, 1);
  if (!m && !r_ieq(pkg, "FP_M4A1mg"))
    m = get_or_load_s4_ukx(tc, "FP_M4A1mg", NULL, 1);
  return m;
}

const struct swat4_ukx_mesh *swat3_tex_cache_get_swat4_char_ukx(
    struct swat3_tex_cache *tc, int role, int variant)
{
  static const char *const k_civs[] = { "MaleCasual1", "MaleCasual2", "MaleCasual3", "MaleDoctor" };
  static const char *const k_susp[] = { "MaleGang1", "MaleCasualArmor" };
  const char *mesh = "SwatOfficer";
  if (role == 0 /* SWAT3_ROLE_OFFICER */) {
    mesh = (variant == 99) ? "SWATheavy" : "SwatOfficer";
  } else if (role == 1 /* SWAT3_ROLE_SUSPECT */) {
    mesh = k_susp[(unsigned)variant % 2u];
  } else {
    mesh = k_civs[(unsigned)variant % 4u];
  }
  const struct swat4_ukx_mesh *m = get_or_load_s4_ukx(tc, "SWATMaleAnimation", mesh, 0);
  if (!m)
    m = get_or_load_s4_ukx(tc, "SWATMaleAnimation", "SwatOfficer", 0);
  return m;
}

const struct swat4_ukx_anim_set *swat3_tex_cache_get_swat4_char_anims(
    struct swat3_tex_cache *tc)
{
  if (!tc || !tc->swat4_root[0])
    return NULL;
  if (!tc->s4_src) {
    tc->s4_src = calloc(1, sizeof *tc->s4_src);
    if (!tc->s4_src)
      return NULL;
  }
  struct swat4_tex_source *s = tc->s4_src;
  if (!s->char_anims_tried) {
    s->char_anims_tried = 1;
    s->char_anims_ok = (swat4_ukx_load_anim_set(tc->swat4_root,
                                                "SWATMaleAnimation",
                                                &s->char_anims) == 0);
  }
  return s->char_anims_ok ? &s->char_anims : NULL;
}

const struct swat4_ukx_mesh *swat3_tex_cache_get_swat4_fp_hand_ukx(struct swat3_tex_cache *tc)
{
  return get_or_load_s4_ukx(tc, "FP_Hand", NULL, 1);
}

const struct swat4_ukx_anim_set *swat3_tex_cache_get_swat4_fp_hand_anims(struct swat3_tex_cache *tc)
{
  if (!tc || !tc->swat4_root[0])
    return NULL;
  if (!tc->s4_src) {
    tc->s4_src = calloc(1, sizeof *tc->s4_src);
    if (!tc->s4_src)
      return NULL;
  }
  struct swat4_tex_source *s = tc->s4_src;
  if (!s->fp_hand_anims_tried) {
    s->fp_hand_anims_tried = 1;
    s->fp_hand_anims_ok = (swat4_ukx_load_fp_anim_set(tc->swat4_root, "FP_Hand",
                                                    &s->fp_hand_anims) == 0);
  }
  return s->fp_hand_anims_ok ? &s->fp_hand_anims : NULL;
}

const struct swat3_gsm *swat3_tex_cache_get_swat4_gear_gsm(
    struct swat3_tex_cache *tc, const char *mesh_name)
{
  if (!tc || !tc->swat4_root[0] || !mesh_name || !*mesh_name)
    return NULL;
  if (!tc->s4_src) {
    tc->s4_src = calloc(1, sizeof *tc->s4_src);
    if (!tc->s4_src)
      return NULL;
  }
  struct swat4_tex_source *s = tc->s4_src;
  for (size_t i = 0; i < s->ngear; i++) {
    if (r_ieq(s->gear[i].obj, mesh_name))
      return s->gear[i].failed ? NULL : &s->gear[i].gsm;
  }
  if (s->ngear >= SWAT4_GEAR_CACHE)
    return NULL;
  if (!s->gear_tried) {
    s->gear_tried = 1;
    if (swat4_ue2_open_named(tc->swat4_root, "SWATgear_sm", ".usx", &s->gear_pkg) != 0)
      memset(&s->gear_pkg, 0, sizeof s->gear_pkg);
  }
  struct swat4_gear_slot *sl = &s->gear[s->ngear++];
  memset(sl, 0, sizeof *sl);
  snprintf(sl->obj, sizeof sl->obj, "%s", mesh_name);
  size_t exp_idx = SIZE_MAX;
  if (!s->gear_pkg.nexports ||
      swat4_ue2_find_export(&s->gear_pkg, mesh_name, "StaticMesh", &exp_idx) != 0) {
    sl->failed = 1;
    return NULL;
  }
  struct swat4_usx_mesh um = {0};
  if (swat4_usx_load_mesh(&s->gear_pkg, exp_idx, &um) != 0 ||
      um.nverts == 0 || um.nverts > 4096u || um.nindices < 3u) {
    swat4_usx_free_mesh(&um);
    sl->failed = 1;
    return NULL;
  }
  uint32_t total_tris = 0;
  for (size_t sec = 0; sec < um.nsections; sec++)
    total_tris += um.sections[sec].num_faces;
  if (total_tris == 0u)
    total_tris = (uint32_t)(um.nindices / 3u);

  struct swat3_gsm *g = &sl->gsm;
  g->npos = (uint32_t)um.nverts;
  g->nuvs = (uint32_t)um.nverts;
  g->ncorners = (uint32_t)um.nverts;
  g->ntris = total_tris;
  g->pos = calloc(um.nverts, sizeof *g->pos);
  g->uvs = calloc(um.nverts, sizeof *g->uvs);
  g->corners = calloc(um.nverts, sizeof *g->corners);
  g->tris = calloc(total_tris, sizeof *g->tris);
  if (!g->pos || !g->uvs || !g->corners || !g->tris) {
    swat4_usx_free_mesh(&um);
    swat3_fmt_free_gsm(g);
    sl->failed = 1;
    return NULL;
  }
  for (size_t i = 0; i < um.nverts; i++) {
    g->pos[i] = um.pos[i]; /* raw UE2 coordinates transformed by attachment helpers */
    g->uvs[i] = um.uv[i];
    g->corners[i] = (struct swat3_gsm_corner){ (uint16_t)i, (uint16_t)i };
  }
  g->bmin = um.bmin;
  g->bmax = um.bmax;
  uint32_t tw = 0;
  if (um.nsections > 0) {
    for (size_t sec = 0; sec < um.nsections && g->ntex < 64u; sec++) {
      uint16_t mid = (uint16_t)g->ntex++;
      snprintf(g->tex_names[mid], sizeof g->tex_names[mid], "%.63s",
               um.sections[sec].material_name);
      g->mat_rgba[mid] = 0x242830ffu;
      size_t base = um.sections[sec].first_index;
      uint16_t nf = um.sections[sec].num_faces;
      for (uint16_t f = 0; f < nf && tw < total_tris && base + (size_t)f * 3u + 2u < um.nindices; f++) {
        uint16_t i0 = um.indices[base + (size_t)f * 3u + 0u];
        uint16_t i1 = um.indices[base + (size_t)f * 3u + 1u];
        uint16_t i2 = um.indices[base + (size_t)f * 3u + 2u];
        if (i0 < um.nverts && i1 < um.nverts && i2 < um.nverts)
          g->tris[tw++] = (struct swat3_gsm_tri){ mid, i0, i1, i2 };
      }
    }
  } else {
    g->ntex = 1u;
    snprintf(g->tex_names[0], sizeof g->tex_names[0], "SwatGearTex.Rifle_m4");
    g->mat_rgba[0] = 0x242830ffu;
    for (size_t k = 0; k + 2u < um.nindices && tw < total_tris; k += 3u) {
      uint16_t i0 = um.indices[k], i1 = um.indices[k + 1u], i2 = um.indices[k + 2u];
      if (i0 < um.nverts && i1 < um.nverts && i2 < um.nverts)
        g->tris[tw++] = (struct swat3_gsm_tri){ 0u, i0, i1, i2 };
    }
  }
  g->ntris = tw;
  swat4_usx_free_mesh(&um);
  if (g->ntris == 0u) {
    swat3_fmt_free_gsm(g);
    sl->failed = 1;
    return NULL;
  }
  return g;
}

const struct swat3_gsm *swat3_tex_cache_get_swat4_3p_weapon_gsm(
    struct swat3_tex_cache *tc, const char *weapon_key)
{
  const char *mesh = "SMG_mp5Flashlight";
  if (weapon_key && *weapon_key) {
    static const struct { const char *key; const char *obj; } k_3p[] = {
      { "M4A1MG", "MG_m4Flashlight" }, { "M4MG", "MG_m4Flashlight" },
      { "coltm4a1", "MG_m4Flashlight" }, { "m4", "MG_m4Flashlight" }, { "m4a1", "MG_m4Flashlight" },
      { "m4_s", "MG_m4Flashlight" }, { "m4_c", "MG_m4Flashlight" }, { "m4_sc", "MG_m4Flashlight" },
      { "m4_a", "MG_m4Flashlight" }, { "m4_as", "MG_m4Flashlight" }, { "m4_ac", "MG_m4Flashlight" }, { "m4_asc", "MG_m4Flashlight" },
      { "m4_r", "MG_m4Flashlight" }, { "m4_rs", "MG_m4Flashlight" }, { "m4_rc", "MG_m4Flashlight" }, { "m4_rsc", "MG_m4Flashlight" },
      { "m4_apt", "MG_m4Flashlight" }, { "m4_apts", "MG_m4Flashlight" }, { "m4_aptc", "MG_m4Flashlight" }, { "m4_aptsc", "MG_m4Flashlight" },
      { "ColtAccurizedRifle", "MG_sr25" }, { "ar15", "MG_m4" }, { "win70", "MG_sr25" },
      { "m1a_w", "MG_sr25" }, { "m1a_s", "MG_sr25" }, { "m1a_f", "MG_sr25" },
      { "AK47MG", "MG_ak47" }, { "AK74MG", "MG_ak74" }, { "AK74suMG", "MG_ak74su" }, { "ak47", "MG_ak47" },
      { "G36kMG", "MG_g36k" }, { "BadGuyG36kMG", "MG_g36k" }, { "g36_r3", "MG_g36k" }, { "g36_r3c", "MG_g36k" }, { "aug", "MG_g36ka4" },
      { "SAWMG", "MG_m4Flashlight" }, { "BadguySAWMG", "MG_ak47" }, { "FNP90SMG", "SMG_ump45flashlight" },
      { "UZISMG", "SMG_uzi" }, { "IngramHG", "HG_Ingram" }, { "uzi", "SMG_uzi" }, { "TEC9SMG", "HG_Ingram" },
      { "SilencedMP5SMG", "SMG_mp5FlashlightSilenced" }, { "BadguySilencedMP5SMG", "SMG_mp5Silenced" },
      { "mp5sd", "SMG_mp5FlashlightSilenced" }, { "mp5s", "SMG_mp5FlashlightSilenced" },
      { "mp5sda2_a", "SMG_mp5FlashlightSilenced" }, { "mp5sda3", "SMG_mp5FlashlightSilenced" }, { "mp5sda3_a", "SMG_mp5FlashlightSilenced" },
      { "MP5SMG", "SMG_mp5Flashlight" }, { "BadguyMP5SMG", "SMG_mp5" },
      { "HK53SMG", "SMG_hk53" }, { "mp5a4", "SMG_mp5Flashlight" }, { "mp5", "SMG_mp5Flashlight" },
      { "mp5a2_a", "SMG_mp5Flashlight" }, { "mp5a3", "SMG_mp5Flashlight" }, { "mp5a3_a", "SMG_mp5Flashlight" },
      { "UMP45SMG", "SMG_ump45flashlight" }, { "BadguyUMP45SMG", "SMG_ump45" }, { "ump45", "SMG_ump45flashlight" }, { "ump45_a", "SMG_ump45flashlight" },
      { "M1Super90SG", "SG_m1super90Flashlight" }, { "m1super90", "SG_m1super90Flashlight" },
      { "M4Super90SG", "SG_m4super90Flashlight" }, { "BadguyM4Super90SG", "SG_m4super90" },
      { "benelli", "SG_m4super90Flashlight" }, { "benellim4", "SG_m4super90Flashlight" },
      { "NovaPumpSG", "SG_NovaPump" }, { "Pump1SG", "SG_Pump1" },
      { "Pump2RifleGripSG", "SG_Pump2RifleGrip" }, { "1187", "SG_Pump2RifleGrip" },
      { "LessLethalSG", "SG_LessLethalTraining" }, { "BreachingSG", "BreachingSG" },
      { "CSBallLauncher", "paintballGun" }, { "HK69GrenadeLauncher", "MG_g36k" },
      { "ColtM1911HG", "HG_1911Flashlight" }, { "BadguyColtM1911HG", "HG_1911" },
      { "VIPColtM1911HG", "HG_1911" }, { "m1911", "HG_1911Flashlight" }, { "1911", "HG_1911Flashlight" }, { "mk23_s", "HG_1911Flashlight" },
      { "Glock9mmHG", "HG_9mm" }, { "glock_hip", "HG_9mm" }, { "Glock_shld", "HG_9mm" }, { "Glock_ankle", "HG_9mm" },
      { "CZ75", "HG_9mm" }, { "Makarov", "HG_9mm" },
      { "BerettaM9HG", "HG_BerettaM9" }, { "USP40HG", "HG_USP40" },
      { "ScorpionHG", "HG_Scorpion" }, { "scorpion", "HG_Scorpion" },
      { "PythonRevolverHG", "HG_Python" }, { "DesertEagleHG", "HG_Python" },
      { "Taser", "Taser" }, { "Stingray", "Taser" }
    };
    for (size_t i = 0; i < sizeof k_3p / sizeof k_3p[0]; i++) {
      if (r_ieq(weapon_key, k_3p[i].key)) {
        mesh = k_3p[i].obj;
        break;
      }
    }
  }
  const struct swat3_gsm *g = swat3_tex_cache_get_swat4_gear_gsm(tc, mesh);
  if (!g && !r_ieq(mesh, "MG_m4Flashlight"))
    g = swat3_tex_cache_get_swat4_gear_gsm(tc, "MG_m4Flashlight");
  return g;
}

/* ---- 3D Camera & Perspective-Correct Span Rasterizer -------------------- */

static const float camera_near = 2.5f;

void swat3_camera_basis_init(const struct swat3_canvas *c,
                            const struct swat3_camera *cam,
                            struct swat3_camera_basis *b)
{
  if (!c || !cam || !b) return;
  *b = (struct swat3_camera_basis){0};
  b->pos = cam->pos;
  float cy = cosf(cam->yaw_rad), sy = sinf(cam->yaw_rad);
  float cp = cosf(cam->pitch_rad), sp = sinf(cam->pitch_rad);

  /* Forward: yaw=0 -> +X, yaw=pi/2 -> +Z; +Y is world up */
  b->fwd.x = cy * cp;
  b->fwd.y = sp;
  b->fwd.z = sy * cp;

  /* Right in Worldcraft/Direct3D compass: (sin(yaw), 0, -cos(yaw)) */
  struct swat3_vec3 r0 = { sy, 0.0f, -cy };
  /* Up = Right x Forward (or WorldUp orthogonalized): */
  struct swat3_vec3 u0 = {
    -cy * sp,
    cp,
    -sy * sp
  };

  if (fabsf(cam->roll_rad) > 1e-4f) {
    float cr = cosf(cam->roll_rad), sr = sinf(cam->roll_rad);
    b->right.x = r0.x * cr + u0.x * sr;
    b->right.y = r0.y * cr + u0.y * sr;
    b->right.z = r0.z * cr + u0.z * sr;
    b->up.x = -r0.x * sr + u0.x * cr;
    b->up.y = -r0.y * sr + u0.y * cr;
    b->up.z = -r0.z * sr + u0.z * cr;
  } else {
    b->right = r0;
    b->up = u0;
  }

  float fov = (cam->fov_y_deg > 1.f && cam->fov_y_deg < 150.f)
              ? cam->fov_y_deg : 65.0f;
  float tan_half = tanf(fov * (3.14159265f / 360.0f));
  b->half_w = 0.5f * (float)c->w;
  b->half_h = 0.5f * (float)c->h;
  b->viewport_half_h = b->half_h;
  b->focal_y = b->half_h / tan_half;
  b->focal_x = b->focal_y;
  b->flashlight_on = cam->flashlight_on;
  b->no_flash_shadow = cam->no_flash_shadow;
  b->dlight_shadows = cam->dlight_shadows;
  b->disable_lightmaps = cam->disable_lightmaps;
  b->brightness = cam->brightness;
  b->fog_enabled = cam->fog_enabled;
  b->fog_start = cam->fog_start;
  b->fog_end = cam->fog_end;
  b->fog_r = cam->fog_r;
  b->fog_g = cam->fog_g;
  b->fog_b = cam->fog_b;
  b->ndlights = cam->ndlights <= SWAT3_MAX_DLIGHTS ? cam->ndlights : SWAT3_MAX_DLIGHTS;
  if (b->ndlights)
    memcpy(b->dlights, cam->dlights, b->ndlights * sizeof b->dlights[0]);
  b->actor_light = cam->actor_light;
}

static struct swat3_vec3 unproject_world_pt(const struct swat3_camera_basis *cb,
                                            float px, float py, float z)
{
  const float cx = (px - cb->half_w) * (z / cb->focal_x);
  const float cy = (cb->half_h - py) * (z / cb->focal_y);
  return (struct swat3_vec3){
    cb->pos.x + cx * cb->right.x + cy * cb->up.x + z * cb->fwd.x,
    cb->pos.y + cx * cb->right.y + cy * cb->up.y + z * cb->fwd.y,
    cb->pos.z + cx * cb->right.z + cy * cb->up.z + z * cb->fwd.z
  };
}

static void eval_dlights(const struct swat3_camera_basis *cb, struct swat3_vec3 wp,
                         float *lr, float *lg, float *lb)
{
  const unsigned ndlights = cb->ndlights <= SWAT3_MAX_DLIGHTS ? cb->ndlights : SWAT3_MAX_DLIGHTS;
  for (unsigned i = 0; i < ndlights; i++) {
    const struct swat3_dlight *dl = &cb->dlights[i];
    if (dl->radius <= 0.f)
      continue;
    const float dx = wp.x - dl->pos.x, dy = wp.y - dl->pos.y, dz = wp.z - dl->pos.z;
    const float d2 = dx * dx + dy * dy + dz * dz;
    const float r2 = dl->radius * dl->radius;
    if (d2 >= r2)
      continue;
    float att = 1.0f - sqrtf(d2) / dl->radius;
    att *= att;
    *lr += dl->r * 255.0f * att;
    *lg += dl->g * 255.0f * att;
    *lb += dl->b * 255.0f * att;
  }
}

struct cvtx {
  float cx, cy, cz;
  float u, v;
  float r, g, b;
};

struct pvtx {
  float sx, sy;
  float inv_z;
  float uz, vz;
  float rz, gz, bz;
};

struct lightmap_cell {
  size_t index;
  float top[3], bottom[3], top_span[3], bottom_span[3];
};

static void sample_lightmap(const struct swat3_scn_poly *p, struct lightmap_cell *cell,
                           float u, float v, float *r, float *g, float *b)
{
  float x = (u * p->tex_w - p->u_off) * (1.f / 16.f) - 0.5f;
  float y = (v * p->tex_h - p->v_off) * (1.f / 16.f) - 0.5f;
  /* Clamp before integer conversion, including overflow from hostile UVs. */
  const float xmax = (float)p->lmap_w - 1, ymax = (float)p->lmap_h - 1;
  if (!(x > 0)) x = 0; else if (x > xmax) x = xmax;
  if (!(y > 0)) y = 0; else if (y > ymax) y = ymax;
  const unsigned ix = (unsigned)x, iy = (unsigned)y;
  const size_t index = (size_t)iy * p->lmap_w + ix;
  if (cell->index != index) {
    const size_t vertical = iy + 1 < p->lmap_h ? p->lmap_w : 0;
    const size_t horizontal = ix + 1 < p->lmap_w ? 3 : 0;
    const uint8_t *top = p->lightmap_rgb + index * 3;
    const uint8_t *bottom = top + vertical * 3;
    cell->index = index;
    for (unsigned k = 0; k < 3; k++) {
      cell->top[k] = top[k];
      cell->bottom[k] = bottom[k];
      cell->top_span[k] = top[k + horizontal] - top[k];
      cell->bottom_span[k] = bottom[k + horizontal] - bottom[k];
    }
  }
  const float fx = x - ix, fy = y - iy;
  float rgb[3];
  for (unsigned k = 0; k < 3; k++) {
    const float top = cell->top[k] + cell->top_span[k] * fx;
    const float bottom = cell->bottom[k] + cell->bottom_span[k] * fx;
    rgb[k] = top + (bottom - top) * fy;
  }
  *r = rgb[0]; *g = rgb[1]; *b = rgb[2];
}

enum {
  DECAL_ADDITIVE = 1u << 8,
  BSP_OPAQUE_TEXELS = 1u << 9,
  BSP_BLEND_TEXELS = 1u << 10,
  DECAL_MULTIPLY = 1u << 11,
  DECAL_MODULATE2X = 1u << 12,
  BSP_DEPTH_TIE_BREAK = 1u << 13
};


static uint32_t blend_px(uint32_t dst, uint32_t src);

static uint32_t add_decal_px(uint32_t dst, unsigned r, unsigned g, unsigned b, unsigned a)
{
  r = (dst >> 24) + r * a / 255u;
  g = ((dst >> 16) & 255u) + g * a / 255u;
  b = ((dst >> 8) & 255u) + b * a / 255u;
  return ((r > 255u ? 255u : r) << 24) | ((g > 255u ? 255u : g) << 16) |
         ((b > 255u ? 255u : b) << 8) | 255u;
}

static uint32_t mul_decal_px(uint32_t dst, unsigned tr, unsigned tg, unsigned tb, unsigned a)
{
  if (!a) return dst;
  /* Normalize [0..250] -> [0..255] on unlit texel so white background stays crisp. */
  unsigned nr = (tr >= 250u) ? 255u : (tr * 255u / 250u);
  unsigned ng = (tg >= 250u) ? 255u : (tg * 255u / 250u);
  unsigned nb = (tb >= 250u) ? 255u : (tb * 255u / 250u);
  unsigned dr = (dst >> 24) & 255u;
  unsigned dg = (dst >> 16) & 255u;
  unsigned db = (dst >> 8) & 255u;
  unsigned inv = 255u - a;
  unsigned rr = (dr * inv + ((dr * nr + 127u) / 255u) * a + 127u) / 255u;
  unsigned gg = (dg * inv + ((dg * ng + 127u) / 255u) * a + 127u) / 255u;
  unsigned bb = (db * inv + ((db * nb + 127u) / 255u) * a + 127u) / 255u;
  return (rr << 24) | (gg << 16) | (bb << 8) | 255u;
}

static uint32_t mod2x_decal_px(uint32_t dst, unsigned tr, unsigned tg, unsigned tb, unsigned a)
{
  if (!a) return dst;
  unsigned dr = (dst >> 24) & 255u;
  unsigned dg = (dst >> 16) & 255u;
  unsigned db = (dst >> 8) & 255u;
  unsigned mr = (dr * tr) >> 7; if (mr > 255u) mr = 255u;
  unsigned mg = (dg * tg) >> 7; if (mg > 255u) mg = 255u;
  unsigned mb = (db * tb) >> 7; if (mb > 255u) mb = 255u;
  if (a >= 254u)
    return (mr << 24) | (mg << 16) | (mb << 8) | 255u;
  unsigned inv = 255u - a;
  unsigned rr = (dr * inv + mr * a + 127u) / 255u;
  unsigned gg = (dg * inv + mg * a + 127u) / 255u;
  unsigned bb = (db * inv + mb * a + 127u) / 255u;
  return (rr << 24) | (gg << 16) | (bb << 8) | 255u;
}

static inline float fast_fractf(float x)
{
  if (x >= -32768.0f && x <= 32768.0f) {
    int i = (int)x;
    if (x < (float)i)
      i--;
    return x - (float)i;
  }
  return x - floorf(x);
}

static void raster_tri_projected_band(struct swat3_canvas *c,
                                 const struct swat3_camera_basis *cb,
                                 const struct pvtx *v0,
                                 const struct pvtx *v1,
                                 const struct pvtx *v2,
                                 const struct swat3_image *tex,
                                 const struct swat3_scn_poly *lightmap,
                                 uint32_t face, unsigned overlay, float flow_u, int clip_y0, int clip_y1)
{
  const int depth_tie_break = (overlay & BSP_DEPTH_TIE_BREAK) != 0u;
  overlay &= ~BSP_DEPTH_TIE_BREAK;
  if (face == UINT32_MAX && c->gpu_world)
    face = SWAT3_FOREGROUND_OWNER;

  /* Sort vertices by sy ascending: a.sy <= b.sy <= d.sy */
  const struct pvtx *a = v0, *b = v1, *d = v2, *tmp;
  if (a->sy > b->sy) { tmp = a; a = b; b = tmp; }
  if (b->sy > d->sy) { tmp = b; b = d; d = tmp; }
  if (a->sy > b->sy) { tmp = a; a = b; b = tmp; }

  float total_h = d->sy - a->sy;
  if (total_h < 0.001f)
    return;

  const int y_start = (int)fmax(clip_y0, fmin(c->h, fmax(0.0, ceilf(a->sy - 0.5f))));
  const int y_end = (int)fmin(clip_y1, fmin(c->h, fmax(0.0, ceilf(d->sy - 0.5f)))) - 1;
  if (y_start > y_end)
    return;

  const unsigned opacity = overlay & 255u;
  const unsigned min_alpha = opacity && !(overlay & BSP_BLEND_TEXELS) ? 1u : 16u;

  const float inv_255 = 1.0f / 255.0f;
  const int has_overlay = (overlay != 0u);
  unsigned tw = tex && tex->w <= INT_MAX ? tex->w : 0;
  unsigned th = tex && tex->h <= INT_MAX ? tex->h : 0;
  const uint32_t *tpx = tw && th && (size_t)tw <= SIZE_MAX / sizeof *tex->px / th
    ? tex->px : NULL;
  const int fog = cb->fog_enabled && cb->fog_end > cb->fog_start;
  struct lightmap_cell light = {.index = SIZE_MAX};

  for (int y = y_start; y <= y_end; y++) {
    float py = (float)y + 0.5f;
    float ta = (py - a->sy) / total_h;
    if (ta < 0.f) ta = 0.f; else if (ta > 1.f) ta = 1.f;

    int second_half = (py >= b->sy) && (d->sy - b->sy > 0.0005f);
    float tb;
    const struct pvtx *s0, *s1;
    if (second_half) {
      tb = (py - b->sy) / (d->sy - b->sy);
      s0 = b; s1 = d;
    } else {
      float denom = b->sy - a->sy;
      tb = (denom > 0.0005f) ? ((py - a->sy) / denom) : 0.0f;
      s0 = a; s1 = b;
    }
    if (tb < 0.f) tb = 0.f; else if (tb > 1.f) tb = 1.f;

    struct pvtx el, er;
    el.sx    = a->sx    + (d->sx    - a->sx)    * ta;
    el.inv_z = a->inv_z + (d->inv_z - a->inv_z) * ta;
    el.uz    = a->uz    + (d->uz    - a->uz)    * ta;
    el.vz    = a->vz    + (d->vz    - a->vz)    * ta;
    el.rz    = a->rz    + (d->rz    - a->rz)    * ta;
    el.gz    = a->gz    + (d->gz    - a->gz)    * ta;
    el.bz    = a->bz    + (d->bz    - a->bz)    * ta;

    er.sx    = s0->sx    + (s1->sx    - s0->sx)    * tb;
    er.inv_z = s0->inv_z + (s1->inv_z - s0->inv_z) * tb;
    er.uz    = s0->uz    + (s1->uz    - s0->uz)    * tb;
    er.vz    = s0->vz    + (s1->vz    - s0->vz)    * tb;
    er.rz    = s0->rz    + (s1->rz    - s0->rz)    * tb;
    er.gz    = s0->gz    + (s1->gz    - s0->gz)    * tb;
    er.bz    = s0->bz    + (s1->bz    - s0->bz)    * tb;

    if (el.sx > er.sx) {
      struct pvtx sw = el; el = er; er = sw;
    }
    float span_w = er.sx - el.sx;
    if (span_w < 0.001f)
      continue;

    const int x_start = (int)fmin(c->w, fmax(0.0, ceilf(el.sx - 0.5f)));
    const int x_end = (int)fmin(c->w, fmax(0.0, ceilf(er.sx - 0.5f))) - 1;
    if (x_start > x_end)
      continue;

    float inv_span = 1.0f / span_w;
    float d_invz = (er.inv_z - el.inv_z) * inv_span;
    float d_uz   = (er.uz    - el.uz)    * inv_span;
    float d_vz   = (er.vz    - el.vz)    * inv_span;
    float d_rz   = (er.rz    - el.rz)    * inv_span;
    float d_gz   = (er.gz    - el.gz)    * inv_span;
    float d_bz   = (er.bz    - el.bz)    * inv_span;

    float step0 = ((float)x_start + 0.5f) - el.sx;
    float cur_iz = el.inv_z + d_invz * step0;
    float cur_uz = el.uz    + d_uz   * step0;
    float cur_vz = el.vz    + d_vz   * step0;
    float cur_rz = el.rz    + d_rz   * step0;
    float cur_gz = el.gz    + d_gz   * step0;
    float cur_bz = el.bz    + d_bz   * step0;

    uint32_t *fb_row = c->fb + (size_t)y * c->w;
    float *zb_row = c->zb + (size_t)y * c->w;
    uint32_t *priority = c->face_priority ? c->face_priority + (size_t)y * c->w : NULL;

    /* Counted spans: progress never depends on the inner pixel loop. */
    for (int base = x_start; base <= x_end;) {
      int chunk = x_end - base + 1;
      if (chunk > 16)
        chunk = 16;

      float z0 = (cur_iz > 1e-6f) ? (1.0f / cur_iz) : 1e6f;
      float u0 = cur_uz * z0, v0_c = cur_vz * z0;
      float r0 = cur_rz * z0, g0 = cur_gz * z0, b0 = cur_bz * z0;

      float end_iz = cur_iz + d_invz * (float)chunk;
      float z1 = (end_iz > 1e-6f) ? (1.0f / end_iz) : z0;
      float u1 = (cur_uz + d_uz * (float)chunk) * z1;
      float v1_c = (cur_vz + d_vz * (float)chunk) * z1;
      float r1 = (cur_rz + d_rz * (float)chunk) * z1;
      float g1 = (cur_gz + d_gz * (float)chunk) * z1;
      float b1 = (cur_bz + d_bz * (float)chunk) * z1;

      float inv_c = 1.0f / (float)chunk;
      float su = (u1 - u0) * inv_c, sv = (v1_c - v0_c) * inv_c;
      float sr = (r1 - r0) * inv_c, sg = (g1 - g0) * inv_c, sb = (b1 - b0) * inv_c;

      float dlr = 0.f, dlg = 0.f, dlb = 0.f, sdlr = 0.f, sdlg = 0.f, sdlb = 0.f;
      if (cb->ndlights > 0u) {
        const struct swat3_vec3 wp0 = unproject_world_pt(cb, (float)base + 0.5f, py, z0);
        eval_dlights(cb, wp0, &dlr, &dlg, &dlb);
        if (chunk > 1) {
          const struct swat3_vec3 wp1 = unproject_world_pt(cb, (float)(base + chunk - 1) + 0.5f, py, z1);
          float dlr1 = 0.f, dlg1 = 0.f, dlb1 = 0.f;
          eval_dlights(cb, wp1, &dlr1, &dlg1, &dlb1);
          const float inv_d = 1.0f / (float)(chunk - 1);
          sdlr = (dlr1 - dlr) * inv_d;
          sdlg = (dlg1 - dlg) * inv_d;
          sdlb = (dlb1 - dlb) * inv_d;
        }
      }

      float u = u0, v = v0_c, r = r0, g = g0, b_col = b0;
      for (int k = 0; k < chunk; k++) {
        int x = base + k;
        if (cur_iz > zb_row[x] ||
            (depth_tie_break && priority && cur_iz == zb_row[x] &&
             cur_iz > 0.f && face < priority[x])) {
          uint32_t tr = 255u, tg = 255u, tb_c = 255u, ta_c = 255u;
          if (tpx && tw > 0 && th > 0) {
            const float diffuse_u = u + flow_u;
            if (!isfinite(diffuse_u) || !isfinite(v))
              goto skip_px;
            /* Reduce before conversion: very large UVs must not overflow int. */
            float wu = fast_fractf(diffuse_u), wv = fast_fractf(v);
            unsigned tx = (unsigned)(wu * (float)tw);
            unsigned ty = (unsigned)(wv * (float)th);
            if (tx >= tw) tx = 0;
            if (ty >= th) ty = 0;
            uint32_t texel = tpx[(size_t)ty * tw + tx];
            ta_c = texel & 0xffu;
            if (ta_c < min_alpha || ((overlay & BSP_OPAQUE_TEXELS) && ta_c < 255u))
              goto skip_px;
            tr = (texel >> 24) & 0xffu;
            tg = (texel >> 16) & 0xffu;
            tb_c = (texel >> 8) & 0xffu;
            if (has_overlay) {
              if ((overlay & DECAL_MULTIPLY) && tr >= 250u && tg >= 250u && tb_c >= 250u)
                goto skip_px;
              if ((overlay & DECAL_MODULATE2X) &&
                  tr >= 120u && tr <= 134u &&
                  tg >= 120u && tg <= 134u &&
                  tb_c >= 120u && tb_c <= 134u)
                goto skip_px;
            }
          }
          if (has_overlay) {
            if ((overlay & BSP_BLEND_TEXELS) && opacity == 255u && ta_c == 255u)
              goto skip_px;
            if (overlay & DECAL_MULTIPLY) {
              unsigned eff_op = (opacity * ta_c + 127u) / 255u;
              if (!eff_op)
                goto skip_px;
              fb_row[x] = mul_decal_px(fb_row[x], tr, tg, tb_c, eff_op);
              goto skip_px;
            }
            if (overlay & DECAL_MODULATE2X) {
              unsigned eff_op = (opacity * ta_c + 127u) / 255u;
              if (!eff_op)
                goto skip_px;
              fb_row[x] = mod2x_decal_px(fb_row[x], tr, tg, tb_c, eff_op);
              goto skip_px;
            }
          }

          if (!opacity) {
            zb_row[x] = cur_iz;
            if (priority)
              priority[x] = face;
          }
          float lr = r, lg = g, lb = b_col;
          if (lightmap)
            sample_lightmap(lightmap, &light, u, v, &lr, &lg, &lb);
          if (cb->ndlights > 0u) {
            lr += dlr;
            lg += dlg;
            lb += dlb;
          }
          if (cb->flashlight_on && cur_iz > 1.0f / 760.0f) {
            float rx = ((float)x + 0.5f - cb->half_w) / cb->focal_x;
            float ry = (cb->half_h - ((float)y + 0.5f)) / cb->focal_y;
            float ray_len = sqrtf(rx * rx + ry * ry + 1.0f);
            float cos_a = 1.0f / ray_len;
            if (cos_a > 0.84f && cur_iz > ray_len / 760.0f) {
              float t = fminf(1.0f, fmaxf(0.0f, (cos_a - 0.84f) / (0.965f - 0.84f)));
              float cone = t * t * (3.0f - 2.0f * t);
              float dist = ray_len / cur_iz;
              float d_att = fminf(1.0f, fmaxf(0.0f, 1.0f - dist / 760.0f));
              float spot = cone * d_att * d_att;
              lr += 210.0f * spot;
              lg += 200.0f * spot;
              lb += 170.0f * spot;
            }
          }

          float cr = (float)tr * lr * inv_255;
          float cg = (float)tg * lg * inv_255;
          float cb_c = (float)tb_c * lb * inv_255;
          int fr = cr > 0.f ? (cr < 255.f ? (int)cr : 255) : 0;
          int fg = cg > 0.f ? (cg < 255.f ? (int)cg : 255) : 0;
          int fb = cb_c > 0.f ? (cb_c < 255.f ? (int)cb_c : 255) : 0;
          if (fog) {
            const float amount = fminf(0.85f, fmaxf(0.f, (1.f / cur_iz - cb->fog_start) /
                                                         (cb->fog_end - cb->fog_start)));
            cr = fminf(255.f, fmaxf(0.f, cr));
            cg = fminf(255.f, fmaxf(0.f, cg));
            cb_c = fminf(255.f, fmaxf(0.f, cb_c));
            fr = (int)(cr + (255.f * cb->fog_r - cr) * amount);
            fg = (int)(cg + (255.f * cb->fog_g - cg) * amount);
            fb = (int)(cb_c + (255.f * cb->fog_b - cb_c) * amount);
          }
          const uint32_t rgb = ((uint32_t)fr << 24) | ((uint32_t)fg << 16) | ((uint32_t)fb << 8);
          if (!opacity) {
            fb_row[x] = rgb | 255u;
          } else {
            const unsigned alpha = (ta_c * opacity + 127u) / 255u;
            fb_row[x] = overlay & DECAL_ADDITIVE ? add_decal_px(fb_row[x], (unsigned)fr, (unsigned)fg, (unsigned)fb, alpha)
                                      : blend_px(fb_row[x], rgb | alpha);
          }
        }
      skip_px:
        cur_iz += d_invz;
        cur_uz += d_uz; cur_vz += d_vz;
        cur_rz += d_rz; cur_gz += d_gz; cur_bz += d_bz;
        u += su; v += sv;
        r += sr; g += sg; b_col += sb;
        dlr += sdlr; dlg += sdlg; dlb += sdlb;
      }
      base += chunk;
    }
  }
}

enum {
  DEPTH_TILE_SIZE = 16,
  DEPTH_ORDER_MIN_FACES = 256,
  BRUSH_DEPTH_MIN_MODELS = 4,
  BRUSH_DEPTH_MAX_TILES = 2048
};

struct depth_tiles {
  unsigned columns, rows;
  float *min_z;
};

static float tile_min_inv_z(const struct swat3_canvas *c, unsigned x0, unsigned x1,
                            unsigned y0, unsigned y1)
{
  float min_z = c->zb[(size_t)y0 * c->w + x0];
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
  for (unsigned y = y0; min_z > 0.f && y < y1; y++) {
    const float *depth = c->zb + (size_t)y * c->w;
    unsigned x = x0;
    for (; x1 - x >= 16u; x += 16u) {
      float32x4_t vmin = vminq_f32(
          vminq_f32(vld1q_f32(depth + x), vld1q_f32(depth + x + 4u)),
          vminq_f32(vld1q_f32(depth + x + 8u), vld1q_f32(depth + x + 12u)));
#ifdef __aarch64__
      float rmin = vminvq_f32(vmin);
#else
      float32x2_t p = vpmin_f32(vget_low_f32(vmin), vget_high_f32(vmin));
      p = vpmin_f32(p, p);
      float rmin = vget_lane_f32(p, 0);
#endif
      if (isnan(rmin)) {
        for (unsigned k = 0; k < 16u; k++)
          if (depth[x + k] < min_z)
            min_z = depth[x + k];
      } else if (rmin < min_z) {
        min_z = rmin;
      }
    }
    for (; x < x1; x++) {
      if (depth[x] < min_z)
        min_z = depth[x];
    }
  }
#else
  for (unsigned y = y0; min_z > 0.f && y < y1; y++) {
    const float *depth = c->zb + (size_t)y * c->w;
    for (unsigned x = x0; x < x1; x++) {
      if (depth[x] < min_z)
        min_z = depth[x];
    }
  }
#endif
  return min_z;
}

struct depth_rows_ctx { const struct swat3_canvas *c; unsigned cols; float *min_z_out; };

static void raster_parallel_rows_min(unsigned start, unsigned end,
                                     void (*fn)(unsigned, unsigned, void *),
                                     void *ctx, unsigned minimum);

static void depth_tile_rows(unsigned start, unsigned end, void *arg)
{
  struct depth_rows_ctx *ctx = arg;
  const struct swat3_canvas *c = ctx->c;
  unsigned cols = ctx->cols;
  float *min_z_out = ctx->min_z_out;
  for (unsigned ty = start; ty < end; ty++) {
    unsigned y0 = ty * DEPTH_TILE_SIZE;
    unsigned y1 = y0 + DEPTH_TILE_SIZE < c->h ? y0 + DEPTH_TILE_SIZE : c->h;
    for (unsigned tx = 0; tx < cols; tx++) {
      unsigned x0 = tx * DEPTH_TILE_SIZE;
      unsigned x1 = x0 + DEPTH_TILE_SIZE < c->w ? x0 + DEPTH_TILE_SIZE : c->w;
      min_z_out[(size_t)ty * cols + tx] = tile_min_inv_z(c, x0, x1, y0, y1);
    }
  }
}

static void fill_depth_tiles(const struct swat3_canvas *c, unsigned cols, unsigned rows, float *out)
{
  struct depth_rows_ctx ctx = {c, cols, out};
  if (rows >= 8) raster_parallel_rows_min(0, rows, depth_tile_rows, &ctx, 8);
  else depth_tile_rows(0, rows, &ctx);
}

void swat3_canvas_snapshot_depth_tiles(const struct swat3_canvas *c, float *out,
                                       unsigned *out_cols, unsigned *out_rows, size_t max_tiles)
{
  if (!out_cols || !out_rows) return;
  *out_cols = *out_rows = 0;
  if (!c || !c->zb || !out || !c->w || !c->h) return;
  unsigned cols = (c->w - 1) / DEPTH_TILE_SIZE + 1;
  unsigned rows = (c->h - 1) / DEPTH_TILE_SIZE + 1;
  if ((size_t)cols > max_tiles / rows) return;
  fill_depth_tiles(c, cols, rows, out);
  *out_cols = cols;
  *out_rows = rows;
}

int swat3_canvas_aabb_visible(const struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                              struct swat3_vec3 bmin, struct swat3_vec3 bmax,
                              const float *tiles, unsigned cols, unsigned rows)
{
  if (!c || !cb || !c->w || !c->h || !(cb->focal_x > 0) || !(cb->focal_y > 0)) return 1;
  if (!isfinite(bmin.x) || !isfinite(bmin.y) || !isfinite(bmin.z) ||
      !isfinite(bmax.x) || !isfinite(bmax.y) || !isfinite(bmax.z) ||
      bmin.x > bmax.x || bmin.y > bmax.y || bmin.z > bmax.z) return 1;
  double xmin = INFINITY, xmax = -INFINITY, ymin = INFINITY, ymax = -INFINITY;
  double minz = INFINITY, maxz = -INFINITY;
  double xs[8], ys[8], zs[8];
  for (unsigned i = 0; i < 8; i++) {
    double x = (double)((i & 1) ? bmax.x : bmin.x) - cb->pos.x;
    double y = (double)((i & 2) ? bmax.y : bmin.y) - cb->pos.y;
    double z = (double)((i & 4) ? bmax.z : bmin.z) - cb->pos.z;
    xs[i] = x*cb->right.x + y*cb->right.y + z*cb->right.z;
    ys[i] = x*cb->up.x + y*cb->up.y + z*cb->up.z;
    zs[i] = x*cb->fwd.x + y*cb->fwd.y + z*cb->fwd.z;
    if (!isfinite(xs[i]) || !isfinite(ys[i]) || !isfinite(zs[i])) return 1;
    minz = fmin(minz, zs[i]); maxz = fmax(maxz, zs[i]);
  }
  if (maxz < camera_near - 0.0001) return 0;
  if (minz <= camera_near + 0.0001) return 1;
  for (unsigned i = 0; i < 8; i++) {
    double x = cb->half_w + cb->focal_x * xs[i] / zs[i];
    double y = cb->half_h - cb->focal_y * ys[i] / zs[i];
    if (!isfinite(x) || !isfinite(y)) return 1;
    xmin = fmin(xmin, x); xmax = fmax(xmax, x);
    ymin = fmin(ymin, y); ymax = fmax(ymax, y);
  }
  /* Expand for projection and rasterization rounding. */
  xmin -= 1; xmax += 1; ymin -= 1; ymax += 1;
  if (xmax < 0 || xmin >= c->w || ymax < 0 || ymin >= c->h) return 0;
  if (!tiles || cols != (c->w - 1) / DEPTH_TILE_SIZE + 1 ||
      rows != (c->h - 1) / DEPTH_TILE_SIZE + 1) return 1;
  unsigned x0 = (unsigned)fmin(fmax(xmin, 0), c->w - 1) / DEPTH_TILE_SIZE;
  unsigned x1 = (unsigned)fmin(fmax(xmax, 0), c->w - 1) / DEPTH_TILE_SIZE;
  unsigned y0 = (unsigned)fmin(fmax(ymin, 0), c->h - 1) / DEPTH_TILE_SIZE;
  unsigned y1 = (unsigned)fmin(fmax(ymax, 0), c->h - 1) / DEPTH_TILE_SIZE;
  double near = (1.0 / minz) * 1.001 + 1e-7;
  for (unsigned y = y0; y <= y1; y++)
    for (unsigned x = x0; x <= x1; x++)
      if (!(tiles[(size_t)y * cols + x] > near)) return 1;
  return 0;
}

static void snapshot_tile_depth(const struct swat3_canvas *c, struct depth_tiles *tiles)
{
  fill_depth_tiles(c, tiles->columns, tiles->rows, tiles->min_z);
}

static int behind_depth_tiles(const struct swat3_canvas *c, const struct depth_tiles *tiles,
                              const struct pvtx *polygon, int count)
{
  float xmin = polygon[0].sx, xmax = xmin;
  float ymin = polygon[0].sy, ymax = ymin;
  float near = polygon[0].inv_z;
  for (int i = 1; i < count; i++) {
    const struct pvtx *p = &polygon[i];
    xmin = fminf(xmin, p->sx);
    xmax = fmaxf(xmax, p->sx);
    ymin = fminf(ymin, p->sy);
    ymax = fmaxf(ymax, p->sy);
    near = fmaxf(near, p->inv_z);
  }
  /* Perspective inverse depth is affine on the screen. Leave room for
   * interpolation rounding even across the widest supported canvas. */
  near = near * 1.001f + 1e-7f;
  const double last_x = (double)(c->w - 1);
  const double last_y = (double)(c->h - 1);
  unsigned left = (unsigned)fmin(fmax(xmin, 0.0), last_x) / DEPTH_TILE_SIZE;
  unsigned right = (unsigned)fmin(fmax(xmax, 0.0), last_x) / DEPTH_TILE_SIZE;
  unsigned top = (unsigned)fmin(fmax(ymin, 0.0), last_y) / DEPTH_TILE_SIZE;
  unsigned bottom = (unsigned)fmin(fmax(ymax, 0.0), last_y) / DEPTH_TILE_SIZE;
  for (unsigned y = top; y <= bottom; y++)
    for (unsigned x = left; x <= right; x++)
      if (tiles->min_z[(size_t)y * tiles->columns + x] <= near)
        return 0;
  return 1;
}

static double raster_dot(struct swat3_vec3 a, struct swat3_vec3 b)
{
  return (double)a.x * b.x + (double)a.y * b.y + (double)a.z * b.z;
}

static int raster_finite_vec(struct swat3_vec3 v)
{
  return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static int project_cam_poly(const struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                            const struct cvtx *in_v, int nv, struct pvtx pv[40])
{
  if (nv < 3 || nv > 28 || !c->w || !c->h || c->w > INT_MAX || c->h > INT_MAX)
    return 0;
  /* Clip in camera space, including the four viewport planes. Clamping each
   * projected vertex separately distorts geometry and texture interpolation.
   * Reject non-finite input before any float-to-int conversion in scan setup. */
  double planes[6][4] = {
    {0, 0, 1, -camera_near},
    {cb->focal_x, 0, cb->half_w, 0},
    {-cb->focal_x, 0, (double)c->w - cb->half_w, 0},
    {0, cb->focal_y, (double)c->h - cb->half_h, 0},
    {0, -cb->focal_y, cb->half_h, 0},
    {0}
  };
  const int use_clip_plane = cb->has_clip_plane &&
    raster_finite_vec(cb->clip_normal) && isfinite(cb->clip_dist);
  const unsigned nplanes = use_clip_plane ? 6u : 5u;
  if (use_clip_plane) {
    /* Express the world plane in camera space so every attribute uses
     * the same edge interpolation as the viewport and near planes. */
    planes[5][0] = raster_dot(cb->clip_normal, cb->right);
    planes[5][1] = raster_dot(cb->clip_normal, cb->up);
    planes[5][2] = raster_dot(cb->clip_normal, cb->fwd);
    planes[5][3] = raster_dot(cb->clip_normal, cb->pos) - cb->clip_dist + 1e-3f;
  }
  unsigned outside_all = (1u << nplanes) - 1;
  unsigned outside_any = 0;
  for (int i = 0; i < nv; i++) {
    const struct cvtx *v = &in_v[i];
    if (!isfinite(v->cx) || !isfinite(v->cy) || !isfinite(v->cz) ||
        !isfinite(v->u) || !isfinite(v->v) || !isfinite(v->r) ||
        !isfinite(v->g) || !isfinite(v->b))
      return 0;
    unsigned mask = 0;
    for (unsigned p = 0; p < nplanes; p++) {
      const double distance = planes[p][0]*v->cx + planes[p][1]*v->cy + planes[p][2]*v->cz + planes[p][3];
      if (distance < 0)
        mask |= 1u << p;
    }
    outside_all &= mask;
    outside_any |= mask;
  }
  if (outside_all)
    return 0;

  struct cvtx work[2][40];
  const struct cvtx *clp = in_v;
  int nc = nv;
  if (outside_any) {
    memcpy(work[0], in_v, (size_t)nv * sizeof *in_v);
    int src = 0;
    for (unsigned p = 0; p < nplanes; p++, src ^= 1) {
      int count = 0;
      for (int i = 0; i < nc; i++) {
        const struct cvtx *a = &work[src][i], *b = &work[src][i + 1 < nc ? i + 1 : 0];
        double da = planes[p][0]*a->cx + planes[p][1]*a->cy + planes[p][2]*a->cz + planes[p][3];
        double db = planes[p][0]*b->cx + planes[p][1]*b->cy + planes[p][2]*b->cz + planes[p][3];
        if (da >= 0) {
          if (count == 40) return 0;
          work[src ^ 1][count++] = *a;
        }
        if ((da > 0 && db < 0) || (da < 0 && db > 0)) {
          if (count == 40) return 0;
          double t = da / (da - db);
          struct cvtx *m = &work[src ^ 1][count++];
#define INTERP(field) m->field = (float)((1.0 - t)*a->field + t*b->field)
          INTERP(cx); INTERP(cy); INTERP(cz); INTERP(u); INTERP(v);
          INTERP(r); INTERP(g); INTERP(b);
#undef INTERP
        }
      }
      nc = count;
      if (nc < 3) return 0;
    }
    clp = work[src];
  }
  for (int i = 0; i < nc; i++) {
    if (!(clp[i].cz >= camera_near * 0.5f) || !isfinite(clp[i].cz))
      return 0;
    float iz = 1.0f / clp[i].cz;
    pv[i].inv_z = iz;
    pv[i].sx = cb->half_w + clp[i].cx * cb->focal_x * iz;
    pv[i].sy = cb->half_h - clp[i].cy * cb->focal_y * iz;
    if (!isfinite(pv[i].sx) || !isfinite(pv[i].sy)) return 0;
    /* Only roundoff remains after clipping; constrain before integer setup. */
    pv[i].sx = fminf((float)c->w, fmaxf(0.f, pv[i].sx));
    pv[i].sy = fminf((float)c->h, fmaxf(0.f, pv[i].sy));
    pv[i].uz = clp[i].u * iz;
    pv[i].vz = clp[i].v * iz;
    pv[i].rz = clp[i].r * iz;
    pv[i].gz = clp[i].g * iz;
    pv[i].bz = clp[i].b * iz;
  }
  return nc;
}

static void raster_tri_projected(struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                                 const struct pvtx *a, const struct pvtx *b, const struct pvtx *d,
                                 const struct swat3_image *tex, const struct swat3_scn_poly *lightmap,
                                 uint32_t face, unsigned overlay, float flow_u)
{
  raster_tri_projected_band(c, cb, a, b, d, tex, lightmap, face, overlay, flow_u, 0, (int)c->h);
}

struct gsm_raster_tri { struct pvtx pv[3]; const struct swat3_image *tex; uint32_t owner; };
struct gsm_raster_batch {
  struct swat3_canvas *c;
  const struct swat3_camera_basis *cb;
  struct gsm_raster_tri tris[128];
  unsigned count;
};
static void raster_gsm_band(unsigned y0, unsigned y1, void *arg)
{
  const struct gsm_raster_batch *batch = arg;
  for (unsigned i = 0; i < batch->count; i++) {
    const struct gsm_raster_tri *t = &batch->tris[i];
    raster_tri_projected_band(batch->c, batch->cb, &t->pv[0], &t->pv[1], &t->pv[2],
                              t->tex, NULL, t->owner, 0, 0.f, (int)y0, (int)y1);
  }
}
static void flush_gsm_raster(struct gsm_raster_batch *batch)
{
  if (batch->count >= 32 && batch->c->h >= 64 && batch->c->h <= INT_MAX)
    swat3_raster_parallel_rows(0, batch->c->h, raster_gsm_band, batch);
  else
    raster_gsm_band(0, batch->c->h, batch);
  batch->count = 0;
}
static void queue_gsm_raster(struct gsm_raster_batch *batch, const struct cvtx cv[3],
                             const struct swat3_image *tex, uint32_t owner)
{
  struct pvtx pv[40];
  int count = project_cam_poly(batch->c, batch->cb, cv, 3, pv);
  for (int i = 1; i + 1 < count; i++) {
    if (batch->count == 128) flush_gsm_raster(batch);
    struct gsm_raster_tri *t = &batch->tris[batch->count++];
    t->pv[0] = pv[0]; t->pv[1] = pv[i]; t->pv[2] = pv[i + 1];
    t->tex = tex; t->owner = owner;
  }
}

static void draw_cam_poly(struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                          const struct cvtx *in_v, int nv,
                          const struct swat3_image *tex,
                          const struct swat3_scn_poly *lightmap, uint32_t face,
                          const struct depth_tiles *tiles, unsigned overlay, float flow_u)
{
  struct pvtx pv[40];
  const int nc = project_cam_poly(c, cb, in_v, nv, pv);
  if (!nc)
    return;
  if (tiles && behind_depth_tiles(c, tiles, pv, nc))
    return;
  /* Scan conversion sorts each triangle's edges, so either winding works. */
  for (int i = 1; i + 1 < nc; i++)
    raster_tri_projected(c, cb, &pv[0], &pv[i], &pv[i + 1], tex, lightmap, face, overlay, flow_u);
}

static void draw_world_poly_basis(struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                             const struct swat3_vtx3d *verts, int nverts,
                             const struct swat3_image *tex, unsigned overlay)
{
  if (!c || !c->fb || !c->zb || !cb || !verts || nverts < 3 || nverts > 24)
    return;

  struct cvtx cv[24];
  for (int i = 0; i < nverts; i++) {
    float dx = verts[i].pos.x - cb->pos.x;
    float dy = verts[i].pos.y - cb->pos.y;
    float dz = verts[i].pos.z - cb->pos.z;
    cv[i].cx = dx * cb->right.x + dy * cb->right.y + dz * cb->right.z;
    cv[i].cy = dx * cb->up.x    + dy * cb->up.y    + dz * cb->up.z;
    cv[i].cz = dx * cb->fwd.x   + dy * cb->fwd.y   + dz * cb->fwd.z;
    cv[i].u = verts[i].u;
    cv[i].v = verts[i].v;
    cv[i].r = (float)((verts[i].rgba >> 24) & 0xffu);
    cv[i].g = (float)((verts[i].rgba >> 16) & 0xffu);
    cv[i].b = (float)((verts[i].rgba >> 8)  & 0xffu);
  }
  draw_cam_poly(c, cb, cv, nverts, tex, NULL, UINT32_MAX, NULL, overlay, 0.f);
}

static void draw_world_poly(struct swat3_canvas *c, const struct swat3_camera *cam,
                            const struct swat3_vtx3d *verts, int nverts,
                            const struct swat3_image *tex, unsigned overlay)
{
  if (!c || !cam)
    return;
  struct swat3_camera_basis cb;
  swat3_camera_basis_init(c, cam, &cb);
  draw_world_poly_basis(c, &cb, verts, nverts, tex, overlay);
}

void swat3_canvas_draw_poly3d_basis(struct swat3_canvas *c,
                                    const struct swat3_camera_basis *cb,
                                    const struct swat3_vtx3d *verts, int nverts)
{
  if (!c || !cb ||
      !c->w || !c->h || c->w > INT_MAX || c->h > INT_MAX ||
      (size_t)c->w > SIZE_MAX / sizeof *c->fb / c->h ||
      !(cb->focal_x > 0.f) || !isfinite(cb->focal_x) ||
      !(cb->focal_y > 0.f) || !isfinite(cb->focal_y))
    return;
  draw_world_poly_basis(c, cb, verts, nverts, NULL, 0);
}

void swat3_canvas_draw_poly3d(struct swat3_canvas *c, const struct swat3_camera *cam,
                              const struct swat3_vtx3d *verts, int nverts,
                              const struct swat3_image *tex, int double_sided)
{
  (void)double_sided;
  draw_world_poly(c, cam, verts, nverts, tex, 0);
}

void swat3_canvas_draw_decal(struct swat3_canvas *c, const struct swat3_camera *cam,
                            const struct swat3_vtx3d verts[4], const struct swat3_image *tex,
                            unsigned opacity, int additive)
{
  if (opacity && opacity <= 255) {
    unsigned mode = (additive == SWAT3_DECAL_BLEND_MODULATE2X) ? DECAL_MODULATE2X
                  : (additive == SWAT3_DECAL_BLEND_MULTIPLY) ? DECAL_MULTIPLY
                  : (additive ? DECAL_ADDITIVE : 0u);
    if (c && c->gpu_world && c->gpu_dynamic_active && c->fb && c->zb && cam && verts) {
      const enum swat3_gpu_blend blend =
          mode == DECAL_MODULATE2X ? SWAT3_GPU_BLEND_MODULATE2X :
          mode == DECAL_MULTIPLY ? SWAT3_GPU_BLEND_MULTIPLY :
          mode == DECAL_ADDITIVE ? SWAT3_GPU_BLEND_ADDITIVE : SWAT3_GPU_BLEND_ALPHA;
      const unsigned corners[] = {0, 1, 2, 0, 2, 3};
      struct swat3_gpu_mesh_vtx mesh[6];
      for (size_t i = 0; i < 6; i++) {
        const struct swat3_vtx3d *v = &verts[corners[i]];
        mesh[i] = (struct swat3_gpu_mesh_vtx){
          v->pos.x, v->pos.y, v->pos.z, v->u, v->v,
          ((v->rgba >> 24) & 0xffu) / 255.0f,
          ((v->rgba >> 16) & 0xffu) / 255.0f,
          ((v->rgba >> 8) & 0xffu) / 255.0f, opacity / 255.0f
        };
      }
      if (swat3_gpu_world_queue_tris(c->gpu_world, mesh, 6, tex, blend, 0, 0) == 0)
        return;
    }
    if (c && c->gpu_queue_only) {
      GPU_DYNAMIC_WARN_ONCE();      c->gpu_dynamic_active = 0;
      return;
    }
    draw_world_poly(c, cam, verts, 4, tex, opacity | mode);
  }
}

static int is_tool_tex(const char *tname)
{
  if (!tname || !*tname)
    return 1;
  return r_ieq(tname, "clip") || r_ieq(tname, "hint") || r_ieq(tname, "skip") ||
         r_ieq(tname, "null") || r_ieq(tname, "origin") ||
         r_icontains(tname, "nodraw") || r_icontains(tname, "trigger") ||
         r_icontains(tname, "portal") || r_icontains(tname, "windowbox") || r_icontains(tname, "default");
}

struct depth_sort_face {
  const struct swat3_image *texture;
  float near;
  uint32_t index;
};

static int depth_order(const void *left, const void *right)
{
  const struct depth_sort_face *a = left, *b = right;
  if (a->near < b->near) return -1;
  if (a->near > b->near) return 1;
  return (a->index > b->index) - (a->index < b->index);
}

int swat3_bsp_face_drawable(const struct swat3_scn_poly *p)
{
  return p->num_verts >= 3 && p->num_verts <= 24 && p->alpha > 1 &&
         !is_tool_tex(p->tex_name) && !r_icontains(p->tex_name, "sky");
}

int swat3_bsp_face_writes_depth(const struct swat3_scn_poly *poly, const struct swat3_tex_entry *entry)
{
  /* Mirror surfaces provide the base color and depth for compositing. */
  return (poly->flags & SWAT3_SCN_SURFACE_REFLECTIVE) ||
         (poly->alpha >= 255u && (!entry || entry->has_opaque_alpha));
}

struct swat3_brush_material {
  const struct swat3_image *texture;
  int drawable;
};

static void load_brush_materials(struct swat3_tex_cache *tc, const struct swat3_scn *scene)
{
  free(tc->brush_materials);
  tc->brush_materials = NULL;
  size_t faces = 0;
  for (uint32_t i = 0; i < scene->nsubmodels; i++) {
    const struct swat3_scn_submodel *brush = &scene->submodels[i];
    if ((brush->npolys && !brush->polys) ||
        brush->npolys > SIZE_MAX / sizeof *tc->brush_materials - faces)
      return;
    faces += brush->npolys;
  }
  if (!faces)
    return;
  tc->brush_materials = malloc(faces * sizeof *tc->brush_materials);
  if (!tc->brush_materials)
    return;

  /* Take texture slots in the same scene order as the uncached pass. */
  struct swat3_brush_material *material = tc->brush_materials;
  for (uint32_t i = 0; i < scene->nsubmodels; i++) {
    const struct swat3_scn_submodel *brush = &scene->submodels[i];
    for (uint32_t face = 0; face < brush->npolys; face++, material++) {
      const struct swat3_scn_poly *poly = &brush->polys[face];
      const int drawable = swat3_bsp_face_drawable(poly);
      const struct swat3_tex_entry *entry = drawable ? swat3_tex_cache_world_entry(tc, poly->tex_name) : NULL;
      material->drawable = drawable && swat3_bsp_face_writes_depth(poly, entry);
      material->texture = entry_image(entry);
    }
  }
}

static int brush_rotates(const struct swat3_submodel_xfm *xfm)
{
  if (!xfm || !raster_finite_vec(xfm->hinge))
    return 0;
  return (isfinite(xfm->pitch_deg) && xfm->pitch_deg != 0.f) ||
         (isfinite(xfm->yaw_deg) &&
          ((xfm->has_pitch || xfm->axis.x || xfm->axis.y || xfm->axis.z)
              ? xfm->yaw_deg != 0.f
              : fabsf(xfm->yaw_deg) > 0.05f));
}

static int brush_translates(const struct swat3_submodel_xfm *xfm)
{
  return xfm && raster_finite_vec(xfm->offset) &&
         (fabsf(xfm->offset.x) > 1e-5f || fabsf(xfm->offset.y) > 1e-5f ||
          fabsf(xfm->offset.z) > 1e-5f);
}

struct brush_rotation swat3_brush_rotation(const struct swat3_submodel_xfm *xfm)
{
  struct brush_rotation rotation = {0};
  if (!xfm)
    return rotation;
  if (brush_rotates(xfm)) {
    const float yaw = isfinite(xfm->yaw_deg) ? xfm->yaw_deg : 0.f;
    const float radians = yaw * (3.14159265f / 180.f);
    rotation.hinge = xfm->hinge;
    rotation.cosine = cosf(radians);
    rotation.sine = sinf(radians);
    rotation.active = 1;
    const double x = xfm->axis.x, y = xfm->axis.y, z = xfm->axis.z;
    const double axis_squared = x * x + y * y + z * z;
    const int has_axis = axis_squared > 0.0 && isfinite(axis_squared);
    if (has_axis) {
      const double scale = 1.0 / sqrt(axis_squared);
      rotation.axis = (struct swat3_vec3){x * scale, y * scale, z * scale};
    } else {
      rotation.axis.z = 1.f;
    }
    rotation.has_axis = has_axis && !xfm->has_pitch;
    if (isfinite(xfm->pitch_deg) && xfm->pitch_deg != 0.f) {
      rotation.pitch_axis = xfm->has_pitch ? rotation.axis : (struct swat3_vec3){0.f, 0.f, 1.f};
      const float pitch = xfm->pitch_deg * (3.14159265f / 180.f);
      rotation.pitch_cosine = cosf(pitch);
      rotation.pitch_sine = sinf(pitch);
      rotation.has_pitch = 1;
    }
  }
  if (brush_translates(xfm)) {
    rotation.offset = xfm->offset;
    rotation.has_offset = 1;
  }
  return rotation;
}

static inline struct swat3_vec3 rotate_brush_point(struct swat3_vec3 point,
                                            const struct brush_rotation *rotation)
{
  if (rotation->active) {
    float x = point.x - rotation->hinge.x;
    float z = point.z - rotation->hinge.z;
    if (rotation->has_pitch) {
      const struct swat3_vec3 a = rotation->pitch_axis;
      const float y = point.y - rotation->hinge.y;
      const float pc = rotation->pitch_cosine, ps = rotation->pitch_sine;
      const float along = (a.x * x + a.y * y + a.z * z) * (1.f - pc);
      point.y = rotation->hinge.y + y * pc + (a.z * x - a.x * z) * ps + a.y * along;
      const float pitched_x = x * pc + (a.y * z - a.z * y) * ps + a.x * along;
      z = z * pc + (a.x * y - a.y * x) * ps + a.z * along;
      x = pitched_x;
    }
    const float co = rotation->cosine, sn = rotation->sine;
    if (rotation->has_axis) {
      const struct swat3_vec3 a = rotation->axis;
      const float y = point.y - rotation->hinge.y;
      const float along = (a.x * x + a.y * y + a.z * z) * (1.f - co);
      point.x = rotation->hinge.x + x * co + (a.y * z - a.z * y) * sn + a.x * along;
      point.y = rotation->hinge.y + y * co + (a.z * x - a.x * z) * sn + a.y * along;
      point.z = rotation->hinge.z + z * co + (a.x * y - a.y * x) * sn + a.z * along;
    } else {
      point.x = rotation->hinge.x + x * co - z * sn;
      point.z = rotation->hinge.z + x * sn + z * co;
    }
  }
  if (rotation->has_offset) {
    point.x += rotation->offset.x;
    point.y += rotation->offset.y;
    point.z += rotation->offset.z;
  }
  return point;
}

static struct swat3_scn_submodel world_geometry(const struct swat3_scn *scene)
{
  return (struct swat3_scn_submodel){
    .npolys = scene->npolys, .polys = scene->polys,
    .nplanes = scene->nplanes, .planes = scene->planes,
    .nverts = scene->nverts, .verts = scene->verts,
    .ncorners = scene->ncorners, .indices = scene->indices,
    .uvs = scene->uvs, .corner_rgba = scene->corner_rgba
  };
}

static int bsp_face_has_corners(const struct swat3_scn_submodel *model,
                                const struct swat3_scn_poly *p)
{
  return model->nverts && model->verts && model->indices &&
         p->num_verts >= 3 && p->num_verts <= 24 &&
         p->first_corner <= model->ncorners &&
         p->num_verts <= model->ncorners - p->first_corner;
}

static void draw_bsp_face(struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                          const struct swat3_scn_submodel *model, const struct swat3_scn_poly *p,
                          const struct brush_rotation *rotation, const struct swat3_image *tex,
                          uint32_t face, const struct depth_tiles *occlusion, unsigned overlay,
                          float flow_u)
{
  if (!model->uvs || !bsp_face_has_corners(model, p))
    return;
  /* Directional shading boost + baked per-corner lightmap color */
  float dir_shade = 1.05f;
  if (model->planes && p->plane_idx < model->nplanes) {
    const struct swat3_plane *pl = &model->planes[p->plane_idx];
    dir_shade = 0.82f + 0.25f * fabsf(pl->ny) + 0.12f * fabsf(pl->nx);
  }

  struct cvtx cv[24];
  int any_front = 0;
  const int xform = rotation->active || rotation->has_offset;

  for (uint16_t k = 0; k < p->num_verts; k++) {
    uint32_t ci = p->first_corner + k;
    const uint32_t vi = model->indices[ci];
    if (vi >= model->nverts)
      return;
    const struct swat3_vec3 wp = xform ? rotate_brush_point(model->verts[vi], rotation)
                                      : model->verts[vi];
    float dx = wp.x - cb->pos.x;
    float dy = wp.y - cb->pos.y;
    float dz = wp.z - cb->pos.z;
    cv[k].cx = dx * cb->right.x + dy * cb->right.y + dz * cb->right.z;
    cv[k].cy = dx * cb->up.x    + dy * cb->up.y    + dz * cb->up.z;
    cv[k].cz = dx * cb->fwd.x   + dy * cb->fwd.y   + dz * cb->fwd.z;
    if (!isfinite(cv[k].cx) || !isfinite(cv[k].cy) || !isfinite(cv[k].cz))
      return;
    if (cv[k].cz >= camera_near)
      any_front = 1;
    cv[k].u = model->uvs[ci].u;
    cv[k].v = model->uvs[ci].v;

    uint32_t lc = model->corner_rgba ? model->corner_rgba[ci] : 0xdcdcdcffu;
    float r = (float)((lc >> 24) & 0xffu) * dir_shade * 1.25f;
    float g = (float)((lc >> 16) & 0xffu) * dir_shade * 1.25f;
    float b = (float)((lc >> 8)  & 0xffu) * dir_shade * 1.25f;
    if (r < 22.f) r = 22.f; else if (r > 255.f) r = 255.f;
    if (g < 22.f) g = 22.f; else if (g > 255.f) g = 255.f;
    if (b < 24.f) b = 24.f; else if (b > 255.f) b = 255.f;
    cv[k].r = r; cv[k].g = g; cv[k].b = b;
  }
  const int has_lightmap = !cb->disable_lightmaps && p->lightmap_rgb &&
    p->lmap_w && p->lmap_h && (size_t)p->lmap_w <= SIZE_MAX / 3u / p->lmap_h;
  if (any_front)
    draw_cam_poly(c, cb, cv, p->num_verts, tex,
                  has_lightmap ? p : NULL,
                  face, occlusion, overlay, p->flowing ? flow_u : 0.f);
}

static void draw_bsp_polys(struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                           const struct swat3_scn_submodel *model,
                           const struct swat3_submodel_xfm *xfm,
                           struct swat3_tex_cache *tc, int world, int reorder, int skip_geometry,
                           const struct swat3_brush_material *materials, float flow_u,
                           uint32_t skip_world_poly, const struct depth_tiles *ext_occlusion)
{
  const uint32_t npolys = model->npolys;
  const struct swat3_scn_poly *polys = model->polys;
  if (!polys)
    return;
  const struct brush_rotation rotation = swat3_brush_rotation(xfm);
  const int xform = rotation.active || rotation.has_offset;

  struct depth_sort_face *order = NULL;
  if (reorder && npolys && c->face_priority && sizeof *order <= SIZE_MAX / npolys) {
    if (npolys > c->depth_order_capacity) {
      struct depth_sort_face *grown = realloc(c->depth_order_scratch,
                                             (size_t)npolys * sizeof *grown);
      if (grown) {
        c->depth_order_scratch = grown;
        c->depth_order_capacity = npolys;
      }
    }
    if (npolys <= c->depth_order_capacity)
      order = c->depth_order_scratch;
  }

  struct depth_tiles tiles = {
    (c->w + DEPTH_TILE_SIZE - 1) / DEPTH_TILE_SIZE,
    (c->h + DEPTH_TILE_SIZE - 1) / DEPTH_TILE_SIZE, NULL
  };
  uint32_t next_snapshot = 32;
  const struct depth_tiles *occlusion = ext_occlusion;
  uint32_t drawable = npolys;
  if (order) {
    drawable = 0;
    for (uint32_t i = 0; i < npolys; i++) {
      const struct swat3_scn_poly *p = &polys[i];
      if ((world && !xfm && i == skip_world_poly) ||
          !swat3_bsp_face_drawable(p))
        continue;
      /* Reserve/load materials in file order even when the cache is full. */
      const struct swat3_tex_entry *entry = swat3_tex_cache_world_entry(tc, p->tex_name);
      if (!swat3_bsp_face_writes_depth(p, entry) || !bsp_face_has_corners(model, p))
        continue;
      float near = 1e30f, far = -1e30f;
      for (uint16_t k = 0; k < p->num_verts; k++) {
        const uint32_t ix = model->indices[p->first_corner + k];
        if (ix >= model->nverts) {
          far = -1e30f;
          break;
        }
        struct swat3_vec3 v = xform ? rotate_brush_point(model->verts[ix], &rotation)
                                    : model->verts[ix];
        float depth = (v.x - cb->pos.x) * cb->fwd.x +
                      (v.y - cb->pos.y) * cb->fwd.y +
                      (v.z - cb->pos.z) * cb->fwd.z;
        if (!isfinite(depth)) {
          far = -1e30f;
          break;
        }
        if (depth < near) near = depth;
        if (depth > far) far = depth;
      }
      if (far < camera_near)
        continue;
      order[drawable++] = (struct depth_sort_face){entry_image(entry), near, i};
    }
    qsort(order, drawable, sizeof *order, depth_order);
    tiles.min_z = malloc((size_t)tiles.columns * tiles.rows * sizeof *tiles.min_z);
  }

  for (uint32_t i = 0; i < drawable; i++) {
    if (tiles.min_z && i == next_snapshot) {
      snapshot_tile_depth(c, &tiles);
      occlusion = &tiles;
      next_snapshot *= 4;
    }
    const uint32_t index = order ? order[i].index : i;
    const struct swat3_scn_poly *p = &polys[index];
    if (world && !xfm && index == skip_world_poly)
      continue;
    if (!order && !(materials ? materials[index].drawable : swat3_bsp_face_drawable(p)))
      continue;

    const struct swat3_tex_entry *entry = order || materials ? NULL : swat3_tex_cache_world_entry(tc, p->tex_name);
    if (skip_geometry || (!order && !materials && !swat3_bsp_face_writes_depth(p, entry)))
      continue;
    const struct swat3_image *tex = order ? order[i].texture
                                  : materials ? materials[index].texture : entry_image(entry);
    unsigned filter = p->flags & SWAT3_SCN_SURFACE_REFLECTIVE ? 0u : BSP_OPAQUE_TEXELS;
    if (order)
      filter |= BSP_DEPTH_TIE_BREAK;
    draw_bsp_face(c, cb, model, p, &rotation, tex,
                  world && c->face_priority ? index : UINT32_MAX, occlusion, filter, flow_u);
  }
  free(tiles.min_z);
}

struct frustum_plane {
  double x, y, z, offset, scale;
};

static struct frustum_plane screen_plane(struct swat3_vec3 axis, double focal,
                                          struct swat3_vec3 forward, double half)
{
  return (struct frustum_plane){
    focal * axis.x + half * forward.x,
    focal * axis.y + half * forward.y,
    focal * axis.z + half * forward.z, 0, fabs(focal) + fabs(half)
  };
}

static int brush_has_bounds(const struct swat3_scn_submodel *brush)
{
  const struct swat3_vec3 lo = brush->bmin, hi = brush->bmax;
  return lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z &&
         (lo.x < hi.x || lo.y < hi.y || lo.z < hi.z);
}

static int brush_outside(const struct swat3_scn_submodel *brush,
                         const struct swat3_submodel_xfm *xf,
                         const struct swat3_camera_basis *camera,
                         const struct frustum_plane planes[5])
{
  if (brush_rotates(xf))
    return 0;
  if (!brush_has_bounds(brush))
    return 0;
  struct swat3_vec3 lower = brush->bmin, upper = brush->bmax;
  if (brush_translates(xf)) {
    lower.x += xf->offset.x; lower.y += xf->offset.y; lower.z += xf->offset.z;
    upper.x += xf->offset.x; upper.y += xf->offset.y; upper.z += xf->offset.z;
  }
  const double min_x = (double)lower.x - camera->pos.x;
  const double min_y = (double)lower.y - camera->pos.y;
  const double min_z = (double)lower.z - camera->pos.z;
  const double max_x = (double)upper.x - camera->pos.x;
  const double max_y = (double)upper.y - camera->pos.y;
  const double max_z = (double)upper.z - camera->pos.z;
  /* Bound roundoff before combining the camera axes into a plane normal. */
  const double tolerance = 0.000002 * (fabs(min_x) + fabs(max_x) + fabs(min_y) +
                                       fabs(max_y) + fabs(min_z) + fabs(max_z) + 1.0);
  for (unsigned i = 0; i < 5; i++) {
    const struct frustum_plane p = planes[i];
    const double x = p.x * (p.x < 0 ? min_x : max_x);
    const double y = p.y * (p.y < 0 ? min_y : max_y);
    const double z = p.z * (p.z < 0 ? min_z : max_z);
    /* The support point is the furthest corner toward the inside. */
    if (x + y + z + p.offset < -tolerance * p.scale)
      return 1;
  }
  return 0;
}

struct brush_range {
  double low, high;
};

static struct brush_range brush_camera_range(const struct swat3_scn_submodel *brush,
                                              struct swat3_vec3 eye, struct swat3_vec3 axis)
{
  const double x0 = ((double)brush->bmin.x - eye.x) * axis.x;
  const double x1 = ((double)brush->bmax.x - eye.x) * axis.x;
  const double y0 = ((double)brush->bmin.y - eye.y) * axis.y;
  const double y1 = ((double)brush->bmax.y - eye.y) * axis.y;
  const double z0 = ((double)brush->bmin.z - eye.z) * axis.z;
  const double z1 = ((double)brush->bmax.z - eye.z) * axis.z;
  const double margin = 0.000002 * (fabs(x0) + fabs(x1) + fabs(y0) + fabs(y1) +
                                    fabs(z0) + fabs(z1) + 1.0);
  return (struct brush_range){
    fmin(x0, x1) + fmin(y0, y1) + fmin(z0, z1) - margin,
    fmax(x0, x1) + fmax(y0, y1) + fmax(z0, z1) + margin
  };
}

static int brush_behind_world(const struct swat3_canvas *canvas,
                               const struct swat3_camera_basis *camera,
                               const struct swat3_scn_submodel *brush,
                               const struct swat3_submodel_xfm *xf,
                               const struct depth_tiles *tiles)
{
  if (brush_rotates(xf) || brush_translates(xf))
    return 0;
  if (!brush_has_bounds(brush))
    return 0;
  const struct brush_range z = brush_camera_range(brush, camera->pos, camera->fwd);
  if (!(z.low >= camera_near && z.high < INFINITY))
    return 0;
  const struct brush_range x = brush_camera_range(brush, camera->pos, camera->right);
  const struct brush_range y = brush_camera_range(brush, camera->pos, camera->up);
  const double left = camera->half_w + camera->focal_x * x.low / (x.low < 0 ? z.low : z.high);
  const double right = camera->half_w + camera->focal_x * x.high / (x.high > 0 ? z.low : z.high);
  const double top = camera->half_h - camera->focal_y * y.high / (y.high > 0 ? z.low : z.high);
  const double bottom = camera->half_h - camera->focal_y * y.low / (y.low < 0 ? z.low : z.high);
  if (!isfinite(left) || !isfinite(right) || !isfinite(top) || !isfinite(bottom))
    return 0;
  /* Include an extra pixel on each side so float conversion and scanline
   * rounding cannot reduce the coverage being tested. */
  const double max_x = (double)canvas->w - 1.0, max_y = (double)canvas->h - 1.0;
  const struct pvtx bounds[] = {
    {.sx = (float)fmin(max_x, fmax(0.0, left - 1.0)),
     .sy = (float)fmin(max_y, fmax(0.0, top - 1.0)), .inv_z = (float)(1.0 / z.low)},
    {.sx = (float)fmin(max_x, fmax(0.0, right + 1.0)),
     .sy = (float)fmin(max_y, fmax(0.0, bottom + 1.0)), .inv_z = 0}
  };
  return behind_depth_tiles(canvas, tiles, bounds, 2);
}

float swat3_world_flow_phase_f(const struct swat3_scn *scene, uint64_t tick, float frac)
{
  if (!scene || !scene->texture_flow_rate || !isfinite(scene->texture_flow_rate))
    return 0.f;
  const double cont = (double)tick + (isfinite(frac) ? (double)frac : 0.0);
  if (cont <= 0.0)
    return 0.f;
  const double per_tick = fmod(scene->texture_flow_rate / SWAT3_TICK_RATE_HZ, 1.0);
  const double phase = fmod(per_tick * cont, 1.0);
  return (float)(phase < 0.0 ? phase + 1.0 : phase);
}

float swat3_world_flow_phase(const struct swat3_scn *scene, uint64_t tick)
{
  return swat3_world_flow_phase_f(scene, tick, 0.f);
}

struct opaque_brush_pass {
  struct swat3_canvas *c;
  const struct swat3_camera_basis *camera;
  const struct swat3_scn *scn;
  const struct swat3_submodel_xfm *sub_xfms;
  size_t nsub_xfms;
  struct swat3_tex_cache *tc;
  float flow_u;
};

static void draw_brushes(struct opaque_brush_pass *pass, int static_gpu)
{
  struct swat3_canvas *c = pass->c;
  const struct swat3_camera_basis cb = *pass->camera;
  const struct swat3_scn *scn = pass->scn;
  const struct swat3_submodel_xfm *sub_xfms = pass->sub_xfms;
  const size_t nsub_xfms = pass->nsub_xfms;
  struct swat3_tex_cache *tc = pass->tc;
  const float flow_u = pass->flow_u;
  const struct frustum_plane planes[] = {
    {cb.fwd.x, cb.fwd.y, cb.fwd.z, -camera_near, 1},
    screen_plane(cb.right, cb.focal_x, cb.fwd, cb.half_w),
    screen_plane(cb.right, -cb.focal_x, cb.fwd, (double)c->w - cb.half_w),
    screen_plane(cb.up, cb.focal_y, cb.fwd, (double)c->h - cb.half_h),
    screen_plane(cb.up, -cb.focal_y, cb.fwd, cb.half_h)
  };
  /* Reuse the GPU world depth for dense maps at handheld resolutions. */
  float small_tiles[BRUSH_DEPTH_MAX_TILES];
  struct depth_tiles brush_tiles = {
    (c->w + DEPTH_TILE_SIZE - 1) / DEPTH_TILE_SIZE,
    (c->h + DEPTH_TILE_SIZE - 1) / DEPTH_TILE_SIZE, NULL
  };
  if (static_gpu && scn->nsubmodels >= BRUSH_DEPTH_MIN_MODELS &&
      (size_t)brush_tiles.columns * brush_tiles.rows <= sizeof small_tiles / sizeof small_tiles[0]) {
    brush_tiles.min_z = small_tiles;
    snapshot_tile_depth(c, &brush_tiles);
  }
  const int track_brushes = tc && c->gpu_revision;
  const int materials_touched = track_brushes && tc->brush_scene == scn &&
                                tc->brush_revision == c->gpu_revision;
  if (track_brushes && !materials_touched)
    load_brush_materials(tc, scn);
  const struct swat3_brush_material *materials = track_brushes ? tc->brush_materials : NULL;
  for (uint32_t s = 0; s < scn->nsubmodels; s++) {
    const struct swat3_scn_submodel *sm = &scn->submodels[s];
    const struct swat3_brush_material *brush_materials = materials;
    if (!sm->npolys)
      continue;
    if (materials)
      materials += sm->npolys;
    const struct swat3_submodel_xfm *xf = sub_xfms && s < nsub_xfms ? &sub_xfms[s] : NULL;
    const int hidden = (xf && xf->hidden) || brush_outside(sm, xf, &cb, planes) ||
                        (brush_tiles.min_z && brush_behind_world(c, &cb, sm, xf, &brush_tiles));
    /* The first pass resolves all materials in file order. Later passes can
     * skip a hidden brush because the texture cache never evicts. */
    if (hidden && (!tc || materials_touched || brush_materials))
      continue;
    draw_bsp_polys(c, &cb, sm, xf, tc, 0, 0, hidden, brush_materials, flow_u,
                   UINT32_MAX, brush_tiles.min_z ? &brush_tiles : NULL);
  }
  if (track_brushes) {
    tc->brush_scene = scn;
    tc->brush_revision = c->gpu_revision;
  }
}

static void paint_world_backdrop(struct swat3_canvas *c)
{
  /* Reset ownership before either world path can dispatch CPU brushes. */
  if (c->face_priority)
    memset(c->face_priority, 0xff, (size_t)c->w * c->h * sizeof *c->face_priority);
  /* California afternoon / dusk sky gradient for exterior windows & porches */
  for (unsigned y = 0; y < c->h; y++) {
    float t = (float)y / (float)c->h;
    uint8_t r, g, b;
    if (t < 0.55f) {
      float u = t / 0.55f;
      r = (uint8_t)(48.f + 95.f * u);
      g = (uint8_t)(78.f + 102.f * u);
      b = (uint8_t)(128.f + 92.f * u);
    } else {
      r = 46; g = 44; b = 42;
    }
    uint32_t col = ((uint32_t)r << 24) | ((uint32_t)g << 16) |
                   ((uint32_t)b << 8) | 0xffu;
    uint32_t *row = c->fb + (size_t)y * c->w;
    float *zr = c->zb + (size_t)y * c->w;
    for (unsigned x = 0; x < c->w; x++) {
      row[x] = col;
      zr[x] = 0.0f;
    }
  }
}

static int draw_scn_opaque(struct swat3_canvas *c,
                           const struct swat3_camera *cam,
                           const struct swat3_scn *scn,
                           const struct swat3_submodel_xfm *sub_xfms,
                           size_t nsub_xfms,
                           struct swat3_tex_cache *tc,
                           void (*in_flight_cpu)(void *), void *in_flight_ctx)
{
  if (!c || !c->fb || !c->zb || !cam || !scn ||
      !c->w || !c->h || c->w > INT_MAX || c->h > INT_MAX ||
      (size_t)c->w > SIZE_MAX / sizeof *c->fb / c->h ||
      (size_t)c->w > SIZE_MAX / sizeof *c->zb / c->h ||
      (c->face_priority && (size_t)c->w > SIZE_MAX / sizeof *c->face_priority / c->h) ||
      (scn->nsubmodels && !scn->submodels))
    return 0;

  const int direct_active = swat3_gpu_world_is_direct_active(c->gpu_world);
  if (!direct_active)
    paint_world_backdrop(c);

  struct swat3_camera_basis cb;
  swat3_camera_basis_init(c, cam, &cb);

  const float flow_u = swat3_world_flow_phase_f(scn, c->scene_tick, c->scene_flow_frac);
  struct opaque_brush_pass brushes = {
    .c = c, .camera = &cb, .scn = scn, .sub_xfms = sub_xfms,
    .nsub_xfms = nsub_xfms, .tc = tc, .flow_u = flow_u
  };
  swat3_gpu_world_set_submodels(c->gpu_world, sub_xfms, nsub_xfms);
  if (c->gpu_world) {
    if (direct_active) {
      const struct swat3_image *sky_faces[6] = {0};
      const int has_sky = swat3_sky_get_faces(tc, scn, c->skybox_name, sky_faces);
      swat3_gpu_world_set_sky_faces(c->gpu_world, has_sky ? sky_faces : NULL);
    } else {
      swat3_gpu_world_set_sky_faces(c->gpu_world, NULL);
    }
  }
  const int static_gpu = c->gpu_world &&
    swat3_gpu_world_draw_interleaved(c->gpu_world, c->gpu_revision, c, &cb, scn, tc,
                                     in_flight_cpu, in_flight_ctx) == 0;
  if (!static_gpu) {
    if (direct_active)
      paint_world_backdrop(c);
    const struct swat3_scn_submodel world = world_geometry(scn);
    draw_bsp_polys(c, &cb, &world, NULL, tc, 1, scn->npolys >= DEPTH_ORDER_MIN_FACES,
                   0, NULL, flow_u, UINT32_MAX, NULL);
  }
  if (scn->nsubmodels && (!static_gpu || !swat3_gpu_world_has_submodels(c->gpu_world)))
    draw_brushes(&brushes, static_gpu);

  if (!(direct_active && static_gpu))
    swat3_canvas_draw_sky(c, &cb, scn, tc);
  return 1;
}

static uint32_t flash_blind_color(const struct swat3_camera *cam)
{
  if (cam->flash_blind > 0.0f) {
    float fb_a = cam->flash_blind > 0.92f ? 0.92f : cam->flash_blind;
    return 0xfff8e800u | (uint32_t)(fb_a * 255.0f);
  }
  return 0;
}

static void draw_flash_blind(struct swat3_canvas *c, const struct swat3_camera *cam)
{
  swat3_canvas_fill_rect(c, 0, 0, (int)c->w, (int)c->h, flash_blind_color(cam));
}

void swat3_canvas_draw_scn_opaque_ex(struct swat3_canvas *c,
                           const struct swat3_camera *cam,
                           const struct swat3_scn *scn,
                           const struct swat3_submodel_xfm *sub_xfms,
                           size_t nsub_xfms,
                           struct swat3_tex_cache *tc,
                           void (*in_flight_cpu)(void *), void *in_flight_ctx)
{
  if (draw_scn_opaque(c, cam, scn, sub_xfms, nsub_xfms, tc, in_flight_cpu, in_flight_ctx))
    draw_flash_blind(c, cam);
}

void swat3_canvas_draw_scn_opaque(struct swat3_canvas *c,
                           const struct swat3_camera *cam,
                           const struct swat3_scn *scn,
                           const struct swat3_submodel_xfm *sub_xfms,
                           size_t nsub_xfms, struct swat3_tex_cache *tc)
{
  swat3_canvas_draw_scn_opaque_ex(c, cam, scn, sub_xfms, nsub_xfms, tc, NULL, NULL);
}

static void draw_scn_translucent_basis(struct swat3_canvas *canvas,
                                       const struct swat3_camera_basis *basis,
                                       const struct swat3_camera *camera,
                                       const struct swat3_scn *scene,
                                       const struct swat3_submodel_xfm *transforms,
                                       size_t transform_count, struct swat3_tex_cache *textures,
                                       uint32_t skip_world_poly);

static _Thread_local struct {
  const struct swat3_scn *scene;
  uint64_t revision;
  uint32_t faces[64];
  unsigned nfaces;
  int overflow;
} raster_mirrors;

void swat3_raster_prewarm_mirrors(const struct swat3_scn *scene, uint64_t revision)
{
  if (!scene || !scene->polys ||
      (revision && raster_mirrors.scene == scene && raster_mirrors.revision == revision))
    return;
  raster_mirrors.scene = scene;
  raster_mirrors.revision = revision;
  raster_mirrors.nfaces = 0;
  raster_mirrors.overflow = 0;
  for (uint32_t i = 0; i < scene->npolys; i++) {
    if (!(scene->polys[i].flags & SWAT3_SCN_SURFACE_REFLECTIVE))
      continue;
    if (raster_mirrors.nfaces == sizeof raster_mirrors.faces / sizeof raster_mirrors.faces[0]) {
      raster_mirrors.overflow = 1;
      break;
    }
    raster_mirrors.faces[raster_mirrors.nfaces++] = i;
  }
}

void swat3_canvas_draw_scn_mirrors(struct swat3_canvas *c,
                                  const struct swat3_camera *cam,
                                  const struct swat3_scn *scn,
                                  const struct swat3_submodel_xfm *sub_xfms,
                                  size_t nsub_xfms, struct swat3_tex_cache *tc)
{
  swat3_canvas_draw_scn_mirrors_ex(c, cam, scn, sub_xfms, nsub_xfms, tc, NULL, NULL);
}

void swat3_canvas_draw_scn_mirrors_ex(struct swat3_canvas *c,
                                     const struct swat3_camera *cam,
                                     const struct swat3_scn *scn,
                                     const struct swat3_submodel_xfm *sub_xfms,
                                     size_t nsub_xfms, struct swat3_tex_cache *tc,
                                     swat3_mirror_extra_fn extra_pass, void *extra_user)
{
  if (!c || !c->fb || !c->zb || !cam || !scn ||
      !scn->polys || !scn->indices || !scn->verts ||
      !c->w || !c->h || (size_t)c->w > SIZE_MAX / sizeof *c->fb / c->h ||
      (size_t)c->w > SIZE_MAX / sizeof *c->zb / c->h ||
      (c->face_priority && (size_t)c->w > SIZE_MAX / sizeof *c->face_priority / c->h) ||
      c->w > INT_MAX || c->h > INT_MAX || (scn->nsubmodels && !scn->submodels))
    return;
  swat3_raster_prewarm_mirrors(scn, c->gpu_revision);
  if (!raster_mirrors.nfaces && !raster_mirrors.overflow) return;

  enum { MAX_MIRRORS = 4, MAX_CANDIDATES = 64 };
  struct mirror_face {
    uint32_t face_idx;
    struct swat3_vec3 normal;
    float dist;
    double range_sq;
  } mirrors[MAX_CANDIDATES];
  unsigned count = 0;
  const uint32_t face_count = raster_mirrors.overflow ? scn->npolys : raster_mirrors.nfaces;
  for (uint32_t candidate = 0; candidate < face_count; candidate++) {
    const uint32_t i = raster_mirrors.overflow ? candidate : raster_mirrors.faces[candidate];
    const struct swat3_scn_poly *p = &scn->polys[i];
    if (!(p->flags & SWAT3_SCN_SURFACE_REFLECTIVE) || !swat3_bsp_face_drawable(p) ||
        p->first_corner > scn->ncorners || p->num_verts > scn->ncorners - p->first_corner)
      continue;

    const uint32_t *indices = scn->indices + p->first_corner;
    double cx = 0.0, cy = 0.0, cz = 0.0;
    uint16_t k = 0;
    for (; k < p->num_verts && indices[k] < scn->nverts; k++) {
      const struct swat3_vec3 v = scn->verts[indices[k]];
      cx += v.x;
      cy += v.y;
      cz += v.z;
    }
    if (k != p->num_verts)
      continue;
    const double dx = cx / k - cam->pos.x;
    const double dy = cy / k - cam->pos.y;
    const double dz = cz / k - cam->pos.z;
    const double range_sq = dx * dx + dy * dy + dz * dz;
    if (!(isfinite(range_sq) && range_sq <= 640.0 * 640.0) ||
        (count == MAX_CANDIDATES && range_sq >= mirrors[count - 1].range_sq))
      continue;

    const struct swat3_vec3 origin = scn->verts[indices[0]];
    const int has_plane = scn->planes && p->plane_idx < scn->nplanes;
    double nx = 0.0, ny = 0.0, nz = 0.0;
    double nd = 0.0;
    if (has_plane) {
      const struct swat3_plane *plane = &scn->planes[p->plane_idx];
      nx = plane->nx;
      ny = plane->ny;
      nz = plane->nz;
      nd = plane->dist;
    } else {
      for (k = 1; k + 1 < p->num_verts; k++) {
        const struct swat3_vec3 a = scn->verts[indices[k]], b = scn->verts[indices[k + 1]];
        const double ux = (double)a.x - origin.x;
        const double uy = (double)a.y - origin.y;
        const double uz = (double)a.z - origin.z;
        const double vx = (double)b.x - origin.x;
        const double vy = (double)b.y - origin.y;
        const double vz = (double)b.z - origin.z;
        nx = uy * vz - uz * vy;
        ny = uz * vx - ux * vz;
        nz = ux * vy - uy * vx;
        if (nx * nx + ny * ny + nz * nz > 0.0)
          break;
      }
    }
    const double len = sqrt(nx * nx + ny * ny + nz * nz);
    if (!(len > 0.0) || !isfinite(len))
      continue;
    nx /= len;
    ny /= len;
    nz /= len;
    nd = has_plane ? nd / len : nx * origin.x + ny * origin.y + nz * origin.z;
    if (!isfinite(nd) || fabs(nd) > FLT_MAX)
      continue;
    const struct swat3_vec3 n = {(float)nx, (float)ny, (float)nz};
    const float d = (float)nd;
    if (!(raster_dot(n, cam->pos) > d + 0.5f))
      continue;

    unsigned slot = count < MAX_CANDIDATES ? count++ : MAX_CANDIDATES - 1;
    while (slot && range_sq < mirrors[slot - 1].range_sq) {
      mirrors[slot] = mirrors[slot - 1];
      slot--;
    }
    mirrors[slot] = (struct mirror_face){i, n, d, range_sq};
  }
  if (!count)
    return;

  struct swat3_camera_basis cb;
  swat3_camera_basis_init(c, cam, &cb);
  const struct swat3_scn_submodel world = world_geometry(scn);
  const float flow_u = swat3_world_flow_phase_f(scn, c->scene_tick, c->scene_flow_frac);
  unsigned rendered = 0;
  for (unsigned i = 0; i < count && rendered < MAX_MIRRORS; i++) {
    const uint32_t face_idx = mirrors[i].face_idx;
    const struct swat3_scn_poly *p = &scn->polys[face_idx];
    const struct swat3_vec3 n = mirrors[i].normal;
    const float d = mirrors[i].dist;
    struct cvtx cv[24] = {0};
    if (p->num_verts < 3 || p->num_verts > sizeof(cv) / sizeof(cv[0]) ||
        p->first_corner > scn->ncorners || p->num_verts > scn->ncorners - p->first_corner)
      continue;
    const uint32_t *indices = scn->indices + p->first_corner;
    uint16_t corner = 0;
    for (; corner < p->num_verts && indices[corner] < scn->nverts; corner++) {
      const struct swat3_vec3 v = scn->verts[indices[corner]];
      const double dx = (double)v.x - cb.pos.x;
      const double dy = (double)v.y - cb.pos.y;
      const double dz = (double)v.z - cb.pos.z;
      const double cx = dx * cb.right.x + dy * cb.right.y + dz * cb.right.z;
      const double cy = dx * cb.up.x + dy * cb.up.y + dz * cb.up.z;
      const double cz = dx * cb.fwd.x + dy * cb.fwd.y + dz * cb.fwd.z;
      if (!isfinite(dx) || fabs(dx) > (double)FLT_MAX ||
          !isfinite(dy) || fabs(dy) > (double)FLT_MAX ||
          !isfinite(dz) || fabs(dz) > (double)FLT_MAX ||
          !isfinite(cx) || fabs(cx) > (double)FLT_MAX ||
          !isfinite(cy) || fabs(cy) > (double)FLT_MAX ||
          !isfinite(cz) || fabs(cz) > (double)FLT_MAX)
        break;
      cv[corner].cx = (float)cx;
      cv[corner].cy = (float)cy;
      cv[corner].cz = (float)cz;
    }
    if (corner != p->num_verts)
      continue;
    struct pvtx pv[40];
    const int nv = project_cam_poly(c, &cb, cv, p->num_verts, pv);
    if (!nv)
      continue;

    float min_x = pv[0].sx, max_x = min_x, min_y = pv[0].sy, max_y = min_y;
    int k = 0;
    for (; k < nv && isfinite(pv[k].sx) && isfinite(pv[k].sy); k++) {
      min_x = fminf(min_x, pv[k].sx);
      max_x = fmaxf(max_x, pv[k].sx);
      min_y = fminf(min_y, pv[k].sy);
      max_y = fmaxf(max_y, pv[k].sy);
    }
    if (k != nv)
      continue;
    /* Pixel bounds are half-open. Clamp before converting to int. */
    const int x0 = (int)fmin((int)c->w, fmax(0, floorf(min_x)));
    const int x1 = (int)fmin((int)c->w, fmax(0, ceilf(max_x)));
    const int y0 = (int)fmin((int)c->h, fmax(0, floorf(min_y)));
    const int y1 = (int)fmin((int)c->h, fmax(0, ceilf(max_y)));
    if (x0 >= x1 || y0 >= y1)
      continue;
    const unsigned mw = (unsigned)(x1 - x0), mh = (unsigned)(y1 - y0);
    if (mw > 1024u || mh > 1024u ||
        (size_t)mw > SIZE_MAX / sizeof *c->fb / mh ||
        (size_t)mw > SIZE_MAX / sizeof *c->zb / mh ||
        (size_t)mw > SIZE_MAX / sizeof *c->face_priority / mh)
      continue;
    uint8_t *mask = calloc((size_t)mw * mh, sizeof *mask);
    if (!mask)
      continue;

    int visible = 0;
    for (int k = 1; k + 1 < nv; k++) {
      const struct pvtx a = pv[0], b = pv[k], v = pv[k + 1];
      const float ux = b.sx - a.sx, uy = b.sy - a.sy;
      const float vx = v.sx - a.sx, vy = v.sy - a.sy;
      const float area = ux * vy - uy * vx;
      if (!isfinite(area) || area == 0.f)
        continue;
      /* Orient all three edge functions so interior samples are positive. */
      const float sign = area < 0.f ? -1.f : 1.f;
      for (int y = y0; y < y1; y++) {
        const float dy = (float)y + 0.5f - a.sy;
        for (int x = x0; x < x1; x++) {
          const float dx = (float)x + 0.5f - a.sx;
          const float wb = sign * (dx * vy - dy * vx);
          const float wc = sign * (ux * dy - uy * dx);
          const float wa = fabsf(area) - wb - wc;
          if (wa < 0.f || wb < 0.f || wc < 0.f)
            continue;
          const float inv_z = (wa * a.inv_z + wb * b.inv_z + wc * v.inv_z) / fabsf(area);
          const size_t idx = (size_t)y * c->w + x;
          const float depth = c->zb[idx];
          const uint32_t owner = c->face_priority ? c->face_priority[idx] : UINT32_MAX;
          if (!(inv_z > 0.f && isfinite(inv_z) && depth > 0.f && isfinite(depth)))
            continue;
          if (c->gpu_world) {
            if (owner == SWAT3_FOREGROUND_OWNER ||
                depth > inv_z + 1e-6f + 1e-5f * inv_z ||
                fabsf(inv_z - depth) > 1e-6f + 2e-4f * inv_z ||
                (owner != face_idx && owner != UINT32_MAX))
              continue;
          } else if (owner != face_idx &&
                     (c->face_priority || fabsf(inv_z - depth) > 1e-6f + 5e-4f * inv_z)) {
            continue;
          }
          mask[(size_t)(y - y0) * mw + (x - x0)] = 1;
          visible = 1;
        }
      }
    }

    struct swat3_canvas sub;
    if (!visible || swat3_canvas_init(&sub, mw, mh) != 0) {
      free(mask);
      continue;
    }
    if (sub.w != mw || sub.h != mh) {
      swat3_canvas_free(&sub);
      free(mask);
      continue;
    }
    swat3_canvas_clear(&sub, 0x10141800u);
    sub.gpu_world = NULL;
    sub.scene_tick = c->scene_tick;
    sub.scene_flow_frac = c->scene_flow_frac;
    sub.gpu_revision = c->gpu_revision;
    /* The parent owns the skybox name. The subcanvas only borrows it. */
    sub.skybox_name = c->skybox_name;
    sub.skybox_cell = 0;

    struct swat3_camera_basis rcb = cb;
    struct swat3_vec3 *vectors[] = {&rcb.pos, &rcb.fwd, &rcb.up, &rcb.right};
    int valid_basis = 1;
    for (unsigned j = 0; j < sizeof vectors / sizeof vectors[0]; j++) {
      struct swat3_vec3 *v = vectors[j];
      const double offset = 2.0 * (raster_dot(n, *v) - (j == 0 ? d : 0.0));
      const double vx = v->x - offset * n.x;
      const double vy = v->y - offset * n.y;
      const double vz = v->z - offset * n.z;
      if (!(isfinite(vx) && fabs(vx) <= (double)FLT_MAX &&
            isfinite(vy) && fabs(vy) <= (double)FLT_MAX &&
            isfinite(vz) && fabs(vz) <= (double)FLT_MAX)) {
        valid_basis = 0;
        break;
      }
      *v = (struct swat3_vec3){(float)vx, (float)vy, (float)vz};
    }
    rcb.half_w -= (float)x0;
    rcb.half_h -= (float)y0;
    /* Keep geometry on the original camera's side of the mirror plane. */
    rcb.has_clip_plane = 1;
    rcb.clip_normal = n;
    rcb.clip_dist = d;
    if (!valid_basis) {
      swat3_canvas_free(&sub);
      free(mask);
      continue;
    }
    rendered++;

    if (!c->gpu_world ||
        swat3_gpu_world_render_subview(c->gpu_world, c->gpu_revision, &sub, &rcb, scn, tc) != 0) {
      /* The software BSP rasterizer accepts either projected winding. */
      draw_bsp_polys(&sub, &rcb, &world, NULL, tc, 1, 0, 0, NULL, flow_u, face_idx, NULL);
      struct opaque_brush_pass brushes = {
        .c = &sub, .camera = &rcb, .scn = scn, .sub_xfms = sub_xfms,
        .nsub_xfms = nsub_xfms, .tc = tc, .flow_u = flow_u
      };
      draw_brushes(&brushes, 1);
    }
    swat3_canvas_draw_sky(&sub, &rcb, scn, tc);
    if (extra_pass)
      extra_pass(&sub, &rcb, extra_user);
    draw_scn_translucent_basis(&sub, &rcb, NULL, scn, sub_xfms, nsub_xfms, tc, face_idx);
    const uint32_t flash = flash_blind_color(cam);

    for (unsigned y = 0; y < mh; y++) {
      uint32_t *dst = c->fb + (size_t)(y0 + y) * c->w + x0;
      for (unsigned x = 0; x < mw; x++) {
        const size_t j = (size_t)y * mw + x;
        const unsigned sa = sub.fb[j] & 0xffu;
        if (mask[j] && sa > 0u) {
          const unsigned a = (sa * 199u + 127u) / 255u;
          const uint32_t reflected = blend_px(sub.fb[j], flash);
          dst[x] = blend_px(dst[x], (reflected & 0xffffff00u) | a);
        }
      }
    }
    free(mask);
    swat3_canvas_free(&sub);
  }
}

static int collect_translucent_faces(struct swat3_translucent_scene *cache,
                                     const struct swat3_scn_submodel *model, uint32_t model_index,
                                     struct swat3_tex_cache *textures)
{
  if (!model->polys || !model->indices || !model->verts || !model->uvs || !model->nverts)
    return 0;
  for (uint32_t i = 0; i < model->npolys; i++) {
    const struct swat3_scn_poly *poly = &model->polys[i];
    if (!swat3_bsp_face_drawable(poly) || (poly->flags & SWAT3_SCN_SURFACE_REFLECTIVE))
      continue;
    if (poly->num_verts < 3u || poly->num_verts > 24u) continue;
    const struct swat3_tex_entry *entry = swat3_tex_cache_world_entry(textures, poly->tex_name);
    if (poly->alpha >= 255u && (!entry || !entry->has_partial_alpha))
      continue;
    if (poly->first_corner > model->ncorners ||
        poly->num_verts > model->ncorners - poly->first_corner)
      continue;

    struct swat3_vec3 center = {0}, points[24] = {{0}};
    uint16_t j = 0;
    for (; j < poly->num_verts; j++) {
      const uint32_t index = model->indices[poly->first_corner + j];
      if (index >= model->nverts)
        break;
      points[j] = model->verts[index];
      center.x += points[j].x;
      center.y += points[j].y;
      center.z += points[j].z;
    }
    if (j != poly->num_verts)
      continue;
    const float weight = 1.f / poly->num_verts;
    center.x *= weight;
    center.y *= weight;
    center.z *= weight;
    if (!isfinite(center.x) || !isfinite(center.y) || !isfinite(center.z))
      continue;
    struct swat3_vec3 bmin = points[0], bmax = points[0];
    float radius_squared = 0.f;
    for (uint16_t j = 0; j < poly->num_verts; j++) {
      const float x = points[j].x - center.x, y = points[j].y - center.y, z = points[j].z - center.z;
      radius_squared = fmaxf(radius_squared, x*x + y*y + z*z);
      bmin.x = fminf(bmin.x, points[j].x);
      bmin.y = fminf(bmin.y, points[j].y);
      bmin.z = fminf(bmin.z, points[j].z);
      bmax.x = fmaxf(bmax.x, points[j].x);
      bmax.y = fmaxf(bmax.y, points[j].y);
      bmax.z = fmaxf(bmax.z, points[j].z);
    }
    if (cache->count == cache->capacity) {
      if (cache->capacity > SIZE_MAX / 2 / sizeof *cache->faces)
        return -1;
      const size_t size = cache->capacity ? 2 * cache->capacity : 32;
      struct translucent_face *faces = realloc(cache->faces, size * sizeof *faces);
      if (!faces)
        return -1;
      cache->faces = faces;
      cache->capacity = size;
    }
    cache->faces[cache->count++] = (struct translucent_face){
      poly, entry_image(entry), center, bmin, bmax, sqrtf(radius_squared), model_index
    };
  }
  return 0;
}

static void bucket_translucent_faces(struct swat3_translucent_scene *cache)
{
  if (!cache->count || cache->count > UINT32_MAX)
    return;

  uint32_t ncells = 0;
  for (size_t i = 0; i < cache->count; i++) {
    const struct translucent_face *face = &cache->faces[i];
    const uint32_t cell = face->poly->cell_id;
    if (!face->model && cell < 512u && cell >= ncells)
      ncells = cell + 1u;
  }
  const uint32_t nbuckets = ncells + 16u + 1u;
  uint32_t *offsets = calloc((size_t)nbuckets + 1u, sizeof *offsets);
  struct translucent_face *sorted = malloc(cache->count * sizeof *sorted);
  uint32_t *bucket_of = malloc(cache->count * sizeof *bucket_of);
  if (!offsets || !sorted || !bucket_of) {
    free(offsets);
    free(sorted);
    free(bucket_of);
    return;
  }

  double min_x = INFINITY, max_x = -INFINITY, min_z = INFINITY, max_z = -INFINITY;
  size_t unassigned_count = 0;
  for (size_t i = 0; i < cache->count; i++) {
    const struct translucent_face *face = &cache->faces[i];
    if (face->model || face->poly->cell_id < ncells)
      continue;
    min_x = fmin(min_x, face->bmin.x);
    max_x = fmax(max_x, face->bmax.x);
    min_z = fmin(min_z, face->bmin.z);
    max_z = fmax(max_z, face->bmax.z);
    unassigned_count++;
  }

  double ua_ox = min_x, ua_oz = min_z;
  double ua_span_x = max_x - min_x, ua_span_z = max_z - min_z;
  if (unassigned_count >= 64u) {
    double sx[2048], sz[2048];
    const size_t sample_count = unassigned_count < 2048u ? unassigned_count : 2048u;
    size_t ns = 0, unassigned_index = 0;
    for (size_t i = 0; i < cache->count && ns < sample_count; i++) {
      const struct translucent_face *face = &cache->faces[i];
      if (face->model || face->poly->cell_id < ncells)
        continue;
      if (unassigned_index++ == (uint64_t)ns * unassigned_count / sample_count) {
        sx[ns] = face->center.x;
        sz[ns] = face->center.z;
        ns++;
      }
    }
    swat3_grid_focus_range(sx, ns, min_x, max_x, &ua_ox, &ua_span_x);
    swat3_grid_focus_range(sz, ns, min_z, max_z, &ua_oz, &ua_span_z);
  }
  const double inv_x = ua_span_x > 0.0 ? 4.0 / ua_span_x : 0.0;
  const double inv_z = ua_span_z > 0.0 ? 4.0 / ua_span_z : 0.0;

  for (size_t i = 0; i < cache->count; i++) {
    const struct translucent_face *face = &cache->faces[i];
    uint32_t bucket;
    if (face->model) {
      bucket = ncells + 16u;
    } else if (face->poly->cell_id < ncells) {
      bucket = face->poly->cell_id;
    } else {
      const uint32_t gx = (uint32_t)fmin(3.0, fmax(0.0, (face->center.x - ua_ox) * inv_x));
      const uint32_t gz = (uint32_t)fmin(3.0, fmax(0.0, (face->center.z - ua_oz) * inv_z));
      const uint32_t q = gz * 4u + gx;
      bucket = ncells + q;
      struct swat3_vec3 *lo = &cache->unassigned_bmin[q];
      struct swat3_vec3 *hi = &cache->unassigned_bmax[q];
      if (cache->unassigned_has[q]) {
        lo->x = fminf(lo->x, face->bmin.x);
        lo->y = fminf(lo->y, face->bmin.y);
        lo->z = fminf(lo->z, face->bmin.z);
        hi->x = fmaxf(hi->x, face->bmax.x);
        hi->y = fmaxf(hi->y, face->bmax.y);
        hi->z = fmaxf(hi->z, face->bmax.z);
      } else {
        *lo = face->bmin;
        *hi = face->bmax;
        cache->unassigned_has[q] = 1u;
      }
    }
    bucket_of[i] = bucket;
    offsets[bucket + 1u]++;
  }

  for (uint32_t b = 1; b <= nbuckets; b++)
    offsets[b] += offsets[b - 1u];
  uint32_t cursor[512u + 16u + 1u];
  memcpy(cursor, offsets, nbuckets * sizeof *cursor);
  for (size_t i = 0; i < cache->count; i++)
    sorted[cursor[bucket_of[i]]++] = cache->faces[i];

  free(bucket_of);
  free(cache->faces);
  cache->faces = sorted;
  cache->capacity = cache->count;
  cache->bucket_offsets = offsets;
  cache->ncells = ncells;
  cache->nbuckets = nbuckets;
}

static int prepare_translucent_scene(struct swat3_translucent_scene *cache,
                                       const struct swat3_scn *scene, uint64_t revision,
                                       const struct swat3_scn_submodel *world,
                                       struct swat3_tex_cache *textures)
{
  if (revision && cache->scene == scene && cache->revision == revision)
    return 0;
  cache->scene = NULL;
  cache->count = 0;
  cache->ncells = 0;
  cache->nbuckets = 0;
  memset(cache->unassigned_has, 0, sizeof cache->unassigned_has);
  free(cache->bucket_offsets);
  cache->bucket_offsets = NULL;
  cache->view.w = 0;
  cache->view.valid = 0;
  cache->view.animated = 0;
  if (collect_translucent_faces(cache, world, 0, textures))
    return -1;
  for (uint32_t m = 0; m < scene->nsubmodels; m++)
    if (collect_translucent_faces(cache, &scene->submodels[m], m + 1, textures))
      return -1;
  if (cache->visible_capacity < cache->count) {
    if (cache->count > SIZE_MAX / sizeof *cache->visible)
      return -1;
    struct translucent_draw *visible = realloc(cache->visible, cache->count * sizeof *visible);
    if (!visible)
      return -1;
    cache->visible = visible;
    cache->visible_capacity = cache->count;
  }
  bucket_translucent_faces(cache);
  cache->scene = scene;
  cache->revision = revision;
  return 0;
}

void swat3_tex_cache_prewarm_translucent(const struct swat3_scn *scene,
                                         uint64_t revision,
                                         struct swat3_tex_cache *tc,
                                         const struct swat3_image **out_imgs,
                                         size_t *out_count, size_t cap)
{
  if (!scene || !tc || !out_imgs || !out_count) return;
  if (!tc->translucent_scene)
    tc->translucent_scene = calloc(1, sizeof *tc->translucent_scene);
  if (!tc->translucent_scene) return;
  const struct swat3_scn_submodel world = world_geometry(scene);
  prepare_translucent_scene(tc->translucent_scene, scene, revision, &world, tc);
  for (size_t i = 0; i < tc->translucent_scene->count && *out_count < cap; i++) {
    const struct translucent_face *face = &tc->translucent_scene->faces[i];
    if (!face->texture) continue;
    size_t j = 0;
    for (; j < *out_count; j++)
      if (out_imgs[j] == face->texture) break;
    if (j == *out_count) out_imgs[(*out_count)++] = face->texture;
  }
}

static int translucent_order(const void *left, const void *right)
{
  const struct translucent_draw *a = left, *b = right;
  if (a->depth > b->depth) return -1;
  if (a->depth < b->depth) return 1;
  /* Preserve collection order for equal-depth faces after bucketing. */
  if (a->face->model != b->face->model)
    return a->face->model < b->face->model ? -1 : 1;
  return (a->face->poly > b->face->poly) - (a->face->poly < b->face->poly);
}

static int translucent_order_gpu(const void *left, const void *right)
{
  const struct translucent_draw *a = left, *b = right;
  const float da = floorf(a->depth), db = floorf(b->depth);
  if (da > db) return -1;
  if (da < db) return 1;
  if (a->face->texture != b->face->texture)
    return (uintptr_t)a->face->texture < (uintptr_t)b->face->texture ? -1 : 1;
  if (a->face->model != b->face->model)
    return a->face->model < b->face->model ? -1 : 1;
  return (a->face->poly > b->face->poly) - (a->face->poly < b->face->poly);
}

static const struct swat3_submodel_xfm *face_transform(const struct translucent_face *face,
          const struct swat3_submodel_xfm *transforms, size_t count)
{
  return transforms && face->model && face->model <= count ? &transforms[face->model - 1] : NULL;
}

static int draw_translucent_faces(struct swat3_canvas *canvas, const struct swat3_camera_basis *camera,
                                     const struct swat3_scn *scene, const struct swat3_scn_submodel *world,
                                     const struct swat3_submodel_xfm *transforms, size_t transform_count,
                                     struct swat3_translucent_scene *cache, float phase,
                                     const struct swat3_scn_poly *excluded_world_face)
{
  const float horizontal = fmaxf(camera->half_w, canvas->w - camera->half_w) / camera->focal_x;
  const float vertical = fmaxf(camera->half_h, canvas->h - camera->half_h) / camera->focal_y;
  const float horizontal_scale = sqrtf(1.f + horizontal * horizontal);
  const float vertical_scale = sqrtf(1.f + vertical * vertical);
  float small_tiles[BRUSH_DEPTH_MAX_TILES];
  struct depth_tiles tiles = {
    (canvas->w + DEPTH_TILE_SIZE - 1) / DEPTH_TILE_SIZE,
    (canvas->h + DEPTH_TILE_SIZE - 1) / DEPTH_TILE_SIZE, NULL
  };
  if (!canvas->gpu_queue_only && cache->count > 16 && tiles.rows &&
      tiles.columns <= (sizeof small_tiles / sizeof small_tiles[0]) / tiles.rows) {
    tiles.min_z = small_tiles;
    snapshot_tile_depth(canvas, &tiles);
  }
  size_t count = 0;
  int animated = 0;
  const int gpu = canvas->gpu_queue_only && canvas->gpu_world && canvas->gpu_dynamic_active;
  const int bucketed = gpu && cache->bucket_offsets && cache->nbuckets > 0;
  const uint32_t nbuckets = bucketed ? cache->nbuckets : 1u;
  for (uint32_t b = 0; b < nbuckets; b++) {
    if (bucketed) {
      if (b < cache->ncells && !swat3_gpu_world_cell_visible(canvas->gpu_world, b))
        continue;
      if (b >= cache->ncells && b < cache->ncells + 16u) {
        const uint32_t q = b - cache->ncells;
        if (!cache->unassigned_has[q] ||
            !swat3_canvas_aabb_visible(canvas, camera, cache->unassigned_bmin[q],
                                       cache->unassigned_bmax[q], NULL, 0, 0))
          continue;
      }
    }

    const size_t start = bucketed ? cache->bucket_offsets[b] : 0;
    const size_t end = bucketed ? cache->bucket_offsets[b + 1u] : cache->count;
    for (size_t i = start; i < end; i++) {
      const struct translucent_face *face = &cache->faces[i];
      if (!face->model && face->poly == excluded_world_face)
        continue;
      if (gpu && !bucketed && !face->model &&
          !swat3_gpu_world_cell_visible(canvas->gpu_world, face->poly->cell_id))
        continue;
      const int cached_world = bucketed && !face->model;
      const struct swat3_submodel_xfm *xf = cached_world ? NULL :
          face_transform(face, transforms, transform_count);
      if (xf && xf->hidden)
        continue;
      const struct brush_rotation rotation = cached_world ? (struct brush_rotation){0} :
          swat3_brush_rotation(xf);
      const struct swat3_vec3 center = cached_world ? face->center :
          rotate_brush_point(face->center, &rotation);
      const float x = center.x - camera->pos.x, y = center.y - camera->pos.y, z = center.z - camera->pos.z;
      const float depth = x * camera->fwd.x + y * camera->fwd.y + z * camera->fwd.z;
      if (depth + face->radius < camera_near)
        continue;
      const float cx = x * camera->right.x + y * camera->right.y + z * camera->right.z;
      const float cy = x * camera->up.x + y * camera->up.y + z * camera->up.z;
      if (!isfinite(depth) || fabsf(cx) > depth * horizontal + face->radius * horizontal_scale ||
          fabsf(cy) > depth * vertical + face->radius * vertical_scale)
        continue;
      struct swat3_vec3 lo = face->bmin, hi = face->bmax;
      if (!cached_world) {
        const struct swat3_scn_submodel *model = face->model ? &scene->submodels[face->model - 1] : world;
        lo = (struct swat3_vec3){INFINITY, INFINITY, INFINITY};
        hi = (struct swat3_vec3){-INFINITY, -INFINITY, -INFINITY};
        for (uint16_t j = 0; j < face->poly->num_verts; j++) {
          const struct swat3_vec3 v = rotate_brush_point(
              model->verts[model->indices[face->poly->first_corner + j]], &rotation);
          lo.x = fminf(lo.x, v.x); lo.y = fminf(lo.y, v.y); lo.z = fminf(lo.z, v.z);
          hi.x = fmaxf(hi.x, v.x); hi.y = fmaxf(hi.y, v.y); hi.z = fmaxf(hi.z, v.z);
        }
      }
      if (!swat3_canvas_aabb_visible(canvas, camera, lo, hi, NULL, 0, 0))
        continue;
      animated |= face->poly->flowing;
      if (tiles.min_z && !swat3_canvas_aabb_visible(canvas, camera, lo, hi, tiles.min_z,
                                     tiles.columns, tiles.rows))
        continue;
      cache->visible[count++] = (struct translucent_draw){face, depth};
    }
  }
  if (!count)
    return animated;
  qsort(cache->visible, count, sizeof *cache->visible,
        (gpu && count > 64u) ? translucent_order_gpu : translucent_order);
  for (size_t i = 0; i < count; i++) {
    const struct translucent_face *face = cache->visible[i].face;
    const struct swat3_scn_submodel *model = face->model ? &scene->submodels[face->model - 1] : world;
    const struct brush_rotation rotation = gpu && !face->model ? (struct brush_rotation){0} :
        swat3_brush_rotation(face_transform(face, transforms, transform_count));
    const unsigned opacity = face->poly->alpha < 255u ? face->poly->alpha : 255u;
    if (gpu) {
      const struct swat3_scn_poly *p = face->poly;
      if (!model->uvs || p->num_verts < 3 || p->num_verts > 32)
        continue;
      struct swat3_gpu_mesh_vtx tris[30 * 3];
      size_t n = 0;
      for (uint16_t j = 1; j + 1 < p->num_verts; j++) {
        const uint16_t corners[3] = {0, j, (uint16_t)(j + 1)};
        for (unsigned k = 0; k < 3; k++) {
          const uint32_t ci = p->first_corner + corners[k];
          struct swat3_vec3 v = model->verts[model->indices[ci]];
          if (face->model)
            v = rotate_brush_point(v, &rotation);
          tris[n++] = (struct swat3_gpu_mesh_vtx){v.x, v.y, v.z,
            model->uvs[ci].u + (p->flowing ? phase : 0.f), model->uvs[ci].v,
            1.f, 1.f, 1.f, opacity / 255.f};
        }
      }
      swat3_gpu_world_queue_tris(canvas->gpu_world, tris, n, face->texture,
                                 SWAT3_GPU_BLEND_ALPHA, 0, 0);
    } else {
      draw_bsp_face(canvas, camera, model, face->poly, &rotation, face->texture,
                    UINT32_MAX, tiles.min_z ? &tiles : NULL, opacity | BSP_BLEND_TEXELS, phase);
    }
  }
  return animated;
}

static int same_translucent_view(const struct translucent_view *view, const struct swat3_canvas *canvas,
                                 const struct swat3_camera *camera)
{
  const struct swat3_camera *before = &view->camera;
  if (view->w != canvas->w || view->h != canvas->h ||
      before->pos.x != camera->pos.x || before->pos.y != camera->pos.y ||
      before->pos.z != camera->pos.z || before->yaw_rad != camera->yaw_rad ||
      before->pitch_rad != camera->pitch_rad || before->roll_rad != camera->roll_rad ||
      before->fov_y_deg != camera->fov_y_deg || before->flashlight_on != camera->flashlight_on ||
      before->disable_lightmaps != camera->disable_lightmaps ||
      before->fog_enabled != camera->fog_enabled ||
      (before->fog_enabled && (before->fog_start != camera->fog_start ||
                               before->fog_end != camera->fog_end ||
                               before->fog_r != camera->fog_r || before->fog_g != camera->fog_g ||
                               before->fog_b != camera->fog_b)) ||
      before->ndlights != camera->ndlights)
    return 0;
  for (unsigned i = 0; i < before->ndlights && i < SWAT3_MAX_DLIGHTS; i++) {
    const struct swat3_dlight *a = &before->dlights[i], *b = &camera->dlights[i];
    if (a->pos.x != b->pos.x || a->pos.y != b->pos.y || a->pos.z != b->pos.z ||
        a->radius != b->radius || a->r != b->r || a->g != b->g || a->b != b->b)
      return 0;
  }
  return 1;
}

static int reserve_translucent_view(struct translucent_view *view, size_t count, size_t transform_count)
{
  if (count > view->pixel_capacity) {
    uint32_t *pixels = realloc(view->pixels, 2 * count * sizeof *pixels);
    if (!pixels)
      return -1;
    view->pixels = pixels;
    float *depth = realloc(view->depth, count * sizeof *depth);
    if (!depth)
      return -1;
    view->depth = depth;
    view->pixel_capacity = count;
  }
  if (transform_count > view->transform_capacity) {
    struct swat3_submodel_xfm *transforms = realloc(view->transforms, transform_count * sizeof *transforms);
    if (!transforms)
      return -1;
    view->transforms = transforms;
    view->transform_capacity = transform_count;
  }
  return 0;
}

/* A stationary view can reuse the finished blend only when the opaque
 * pixels and depth still match, including any independently moving actors. */
static void draw_translucent_view(struct swat3_canvas *canvas, const struct swat3_camera *camera,
                                  const struct swat3_scn *scene, const struct swat3_scn_submodel *world,
                                  const struct swat3_submodel_xfm *transforms, size_t transform_count,
                                  struct swat3_translucent_scene *cache)
{
  struct translucent_view *view = &cache->view;
  const size_t count = (size_t)canvas->w * canvas->h;
  const size_t color_bytes = count * sizeof *canvas->fb, depth_bytes = count * sizeof *canvas->zb;
  const size_t transform_bytes = transform_count * sizeof *transforms;
  const float phase = swat3_world_flow_phase_f(scene, canvas->scene_tick, canvas->scene_flow_frac);
  const int stationary = same_translucent_view(view, canvas, camera);
  const int phase_changed = view->animated && view->phase != phase;
  if (stationary && view->valid && !phase_changed && view->transform_count == transform_count &&
      (!transform_bytes || !memcmp(view->transforms, transforms, transform_bytes)) &&
      !memcmp(view->pixels, canvas->fb, color_bytes) &&
      !memcmp(view->depth, canvas->zb, depth_bytes)) {
    memcpy(canvas->fb, view->pixels + count, color_bytes);
    return;
  }

  /* Keep the buffer bounded at larger software viewports. */
  const int remember = stationary && !phase_changed && canvas->gpu_revision && count <= 1024u * 1024u &&
                       !reserve_translucent_view(view, count, transform_count);
  view->w = canvas->w;
  view->h = canvas->h;
  view->camera = *camera;
  view->phase = phase;
  view->valid = 0;
  if (remember) {
    memcpy(view->pixels, canvas->fb, color_bytes);
    memcpy(view->depth, canvas->zb, depth_bytes);
    if (transform_bytes)
      memcpy(view->transforms, transforms, transform_bytes);
    view->transform_count = transform_count;
  }

  struct swat3_camera_basis basis;
  swat3_camera_basis_init(canvas, camera, &basis);
  view->animated = draw_translucent_faces(canvas, &basis, scene, world, transforms, transform_count, cache, phase, NULL);
  if (remember) {
    memcpy(view->pixels + count, canvas->fb, color_bytes);
    view->valid = 1;
  }
}

static void draw_scn_translucent_basis(struct swat3_canvas *canvas,
                                       const struct swat3_camera_basis *basis,
                                       const struct swat3_camera *camera,
                                       const struct swat3_scn *scene,
                                       const struct swat3_submodel_xfm *transforms,
                                       size_t transform_count, struct swat3_tex_cache *textures,
                                       uint32_t skip_world_poly)
{
  if (!canvas || !canvas->fb || !canvas->zb || (!basis && !camera) || !scene ||
      (scene->nsubmodels && !scene->submodels) ||
      !canvas->w || !canvas->h || canvas->w > INT_MAX || canvas->h > INT_MAX ||
      (size_t)canvas->w > SIZE_MAX / sizeof *canvas->fb / canvas->h ||
      (size_t)canvas->w > SIZE_MAX / sizeof *canvas->zb / canvas->h ||
      (canvas->face_priority &&
       (size_t)canvas->w > SIZE_MAX / sizeof *canvas->face_priority / canvas->h) ||
      (basis && (!(basis->focal_x > 0.f) || !isfinite(basis->focal_x) ||
                 !(basis->focal_y > 0.f) || !isfinite(basis->focal_y))))
    return;
  if (!transforms)
    transform_count = 0;
  if (transform_count > scene->nsubmodels)
    transform_count = scene->nsubmodels;
  if (transform_count > SIZE_MAX / sizeof *transforms)
    return;

  struct swat3_translucent_scene scratch = {0};
  if (textures && !textures->translucent_scene)
    textures->translucent_scene = calloc(1, sizeof *textures->translucent_scene);
  struct swat3_translucent_scene *cache = textures && textures->translucent_scene
    ? textures->translucent_scene : &scratch;
  /* Rebuilding face data also invalidates the cached main view. */
  if (basis && (!canvas->gpu_revision || cache->scene != scene ||
                cache->revision != canvas->gpu_revision))
    cache = &scratch;
  const struct swat3_scn_submodel world = world_geometry(scene);
  if (!prepare_translucent_scene(cache, scene, canvas->gpu_revision, &world, textures) && cache->count) {
    if (basis || (canvas->gpu_queue_only && canvas->gpu_world && canvas->gpu_dynamic_active)) {
      struct swat3_camera_basis computed;
      if (!basis) {
        swat3_camera_basis_init(canvas, camera, &computed);
        basis = &computed;
      }
      const struct swat3_scn_poly *excluded_world_face =
        skip_world_poly < world.npolys ? &world.polys[skip_world_poly] : NULL;
      const float phase = swat3_world_flow_phase_f(scene, canvas->scene_tick, canvas->scene_flow_frac);
      draw_translucent_faces(canvas, basis, scene, &world, transforms, transform_count, cache, phase,
                             excluded_world_face);
    } else {
      draw_translucent_view(canvas, camera, scene, &world, transforms, transform_count, cache);
    }
  }
  free_translucent_scene(&scratch);
}

void swat3_canvas_draw_scn_translucent(struct swat3_canvas *canvas, const struct swat3_camera *camera,
                                        const struct swat3_scn *scene,
                                        const struct swat3_submodel_xfm *transforms,
                                        size_t transform_count, struct swat3_tex_cache *textures)
{
  if (!canvas || !canvas->fb || !canvas->zb || !camera || !scene)
    return;
  draw_scn_translucent_basis(canvas, NULL, camera, scene, transforms, transform_count, textures, UINT32_MAX);
}

void swat3_canvas_draw_scn(struct swat3_canvas *canvas, const struct swat3_camera *camera,
                            const struct swat3_scn *scene,
                            const struct swat3_submodel_xfm *transforms,
                            size_t transform_count, struct swat3_tex_cache *textures)
{
  if (!draw_scn_opaque(canvas, camera, scene, transforms, transform_count, textures, NULL, NULL))
    return;
  struct swat3_camera mirror_camera = *camera;
  mirror_camera.flash_blind = 0.f;
  swat3_canvas_draw_scn_mirrors(canvas, &mirror_camera, scene, transforms, transform_count, textures);
  swat3_canvas_draw_scn_translucent(canvas, camera, scene, transforms, transform_count, textures);
  draw_flash_blind(canvas, camera);
}

enum {
  FLOOR_GRID_N = 64,
  FLOOR_GRID_CELLS = FLOOR_GRID_N * FLOOR_GRID_N,
  FLOOR_GRID_MAX_REFS = 256
};

struct floor_tri_entry {
  uint32_t poly_idx;
  uint32_t c0, c1, c2;
  float tx0, tx1, tz0, tz1, ty_min, ty_max;
  uint8_t gx0, gx1, gz0, gz1;
};

struct swat3_floor_light_cache {
  const struct swat3_scn *scene;
  const struct swat3_scn_poly *polys;
  const struct swat3_vec3 *verts;
  const uint32_t *indices;
  const struct swat3_vec2 *uvs;
  const uint8_t *lightmap_data;
  uint64_t revision;
  uint32_t npolys, nverts, ncorners;
  float min_x, min_z, inv_cw, inv_cd;
  struct floor_tri_entry *tris;
  size_t ntris;
  uint32_t *cell_tris;
  uint32_t *overflow_tris;
  uint32_t noverflow;
  int grid_ready;
  uint32_t cell_head[FLOOR_GRID_CELLS];
  uint32_t cell_count[FLOOR_GRID_CELLS];
  struct {
    struct swat3_vec3 pos;
    struct swat3_actor_light light;
    int disable_lightmaps;
    int valid;
  } actor[64];
};

static void free_floor_light_cache(struct swat3_floor_light_cache *fc)
{
  if (!fc)
    return;
  free(fc->tris);
  free(fc->cell_tris);
  free(fc->overflow_tris);
  memset(fc, 0, sizeof *fc);
}

static int floor_grid_idx(float coord, float min_c, float inv_step)
{
  float f = (coord - min_c) * inv_step;
  if (!(f > 0.0f))
    return 0;
  if (f >= (float)(FLOOR_GRID_N - 1))
    return FLOOR_GRID_N - 1;
  return (int)f;
}

static int floor_grid_cell(const struct swat3_floor_light_cache *fc, float x, float z)
{
  return floor_grid_idx(z, fc->min_z, fc->inv_cd) * FLOOR_GRID_N +
         floor_grid_idx(x, fc->min_x, fc->inv_cw);
}

static int compare_floor_coord(const void *a, const void *b)
{
  float x = *(const float *)a, y = *(const float *)b;
  return (x > y) - (x < y);
}

static void floor_grid_axis(const struct swat3_floor_light_cache *fc, float *ends,
                            int z_axis, float *origin, float *inv_step)
{
  for (size_t i = 0; i < fc->ntris; i++) {
    const struct floor_tri_entry *ft = &fc->tris[i];
    ends[2 * i]     = z_axis ? ft->tz0 : ft->tx0;
    ends[2 * i + 1] = z_axis ? ft->tz1 : ft->tx1;
  }
  size_t count = 2 * fc->ntris;
  qsort(ends, count, sizeof *ends, compare_floor_coord);
  size_t trim = count / 20;
  *origin = ends[trim] - 2.0f;
  *inv_step = (float)(FLOOR_GRID_N /
                     fmax(64.0, (double)ends[count - 1 - trim] - ends[trim] + 4.0));
}

static int floor_tri_cell_refs(const struct floor_tri_entry *ft)
{
  return (ft->gx1 - ft->gx0 + 1) * (ft->gz1 - ft->gz0 + 1);
}

static int build_floor_grid(struct swat3_floor_light_cache *fc)
{
  if (!fc->ntris)
    return 0;
  float *ends = malloc(fc->ntris * 2 * sizeof *ends);
  if (!ends)
    return -1;
  floor_grid_axis(fc, ends, 0, &fc->min_x, &fc->inv_cw);
  floor_grid_axis(fc, ends, 1, &fc->min_z, &fc->inv_cd);
  free(ends);

  uint32_t overflow = 0;
  for (size_t i = 0; i < fc->ntris; i++) {
    struct floor_tri_entry *ft = &fc->tris[i];
    ft->gx0 = (uint8_t)floor_grid_idx(ft->tx0, fc->min_x, fc->inv_cw);
    ft->gx1 = (uint8_t)floor_grid_idx(ft->tx1, fc->min_x, fc->inv_cw);
    ft->gz0 = (uint8_t)floor_grid_idx(ft->tz0, fc->min_z, fc->inv_cd);
    ft->gz1 = (uint8_t)floor_grid_idx(ft->tz1, fc->min_z, fc->inv_cd);
    if (floor_tri_cell_refs(ft) > FLOOR_GRID_MAX_REFS) {
      overflow++;
      continue;
    }
    for (int gz = ft->gz0; gz <= ft->gz1; gz++)
      for (int gx = ft->gx0; gx <= ft->gx1; gx++)
        fc->cell_count[gz * FLOOR_GRID_N + gx]++;
  }

  uint32_t total_refs = 0;
  for (int c = 0; c < FLOOR_GRID_CELLS; c++) {
    if (fc->cell_count[c] > UINT32_MAX - total_refs)
      return 0;
    fc->cell_head[c] = total_refs;
    total_refs += fc->cell_count[c];
    fc->cell_count[c] = 0;
  }
  if (total_refs && SIZE_MAX / total_refs < sizeof *fc->cell_tris)
    return 0;
  if (total_refs)
    fc->cell_tris = malloc((size_t)total_refs * sizeof *fc->cell_tris);
  if (overflow)
    fc->overflow_tris = malloc((size_t)overflow * sizeof *fc->overflow_tris);
  if ((total_refs && !fc->cell_tris) || (overflow && !fc->overflow_tris)) {
    free(fc->cell_tris);
    free(fc->overflow_tris);
    fc->cell_tris = NULL;
    fc->overflow_tris = NULL;
    return -1;
  }
  for (size_t i = 0; i < fc->ntris; i++) {
    const struct floor_tri_entry *ft = &fc->tris[i];
    if (floor_tri_cell_refs(ft) > FLOOR_GRID_MAX_REFS) {
      fc->overflow_tris[fc->noverflow++] = (uint32_t)i;
      continue;
    }
    for (int gz = ft->gz0; gz <= ft->gz1; gz++) {
      for (int gx = ft->gx0; gx <= ft->gx1; gx++) {
        int c = gz * FLOOR_GRID_N + gx;
        fc->cell_tris[fc->cell_head[c] + fc->cell_count[c]++] = (uint32_t)i;
      }
    }
  }
  fc->grid_ready = 1;
  return 0;
}

static void floor_tri_height_bounds(struct floor_tri_entry *ft, float y0, float y1, float y2)
{
  float lo = fminf(y0, fminf(y1, y2));
  float hi = fmaxf(y0, fmaxf(y1, y2));
  float scale = fmaxf(fabsf(lo), fabsf(hi));
  /* At most two weights can be negative, down to -0.02 each. Include
   * that extrapolation and rounding of the weights and interpolated Y. */
  if (scale <= 1e35f && ft->tx0 >= -1e15f && ft->tx1 <= 1e15f &&
      ft->tz0 >= -1e15f && ft->tz1 <= 1e15f) {
    float pad = 0.041f * (hi - lo) + (16.0f * FLT_EPSILON) * scale + 16.0f * FLT_MIN;
    ft->ty_min = lo - pad;
    ft->ty_max = hi + pad;
  } else {
    /* Extreme coordinates can overflow the sampler's intermediate arithmetic. */
    ft->ty_min = -INFINITY;
    ft->ty_max = INFINITY;
  }
}

static int is_floor_poly_candidate(const struct swat3_scn *scn,
                                   const struct swat3_scn_poly *p)
{
  if (!swat3_bsp_face_drawable(p) || p->alpha < 180u ||
      p->first_corner > scn->ncorners || p->num_verts > scn->ncorners - p->first_corner)
    return 0;
  if (p->plane_idx < scn->nplanes && scn->planes)
    return scn->planes[p->plane_idx].ny >= 0.48f;
  return 1;
}

static int is_upward_floor_tri(const struct swat3_scn *scn,
                               const struct swat3_scn_poly *p,
                               struct swat3_vec3 v0,
                               struct swat3_vec3 v1,
                               struct swat3_vec3 v2)
{
  struct swat3_vec3 e1 = { v1.x - v0.x, v1.y - v0.y, v1.z - v0.z };
  struct swat3_vec3 e2 = { v2.x - v0.x, v2.y - v0.y, v2.z - v0.z };
  struct swat3_vec3 cr = {
    e1.y * e2.z - e1.z * e2.y,
    e1.z * e2.x - e1.x * e2.z,
    e1.x * e2.y - e1.y * e2.x
  };
  if (fabsf(cr.y) < 1e-3f)
    return 0;
  if (p->plane_idx < scn->nplanes && scn->planes)
    return scn->planes[p->plane_idx].ny >= 0.48f;
  float len = sqrtf(cr.x * cr.x + cr.y * cr.y + cr.z * cr.z);
  return len > 1e-3f && (fabsf(cr.y) / len) >= 0.48f;
}

static void publish_floor_cache_id(struct swat3_floor_light_cache *fc,
                                   const struct swat3_scn *scn,
                                   uint64_t revision)
{
  fc->scene = scn;
  fc->polys = scn->polys;
  fc->verts = scn->verts;
  fc->indices = scn->indices;
  fc->uvs = scn->uvs;
  fc->lightmap_data = scn->lightmap_data;
  fc->revision = revision;
  fc->npolys = scn->npolys;
  fc->nverts = scn->nverts;
  fc->ncorners = scn->ncorners;
}

static int prepare_floor_light_cache(struct swat3_floor_light_cache *fc,
                                     const struct swat3_scn *scn,
                                     uint64_t revision)
{
  if (!fc || !revision || !scn || !scn->polys || !scn->verts || !scn->indices ||
      !scn->uvs || !scn->npolys || !scn->nverts || !scn->ncorners)
    return -1;
  if (fc->scene == scn && fc->revision == revision &&
      fc->polys == scn->polys && fc->verts == scn->verts &&
      fc->indices == scn->indices && fc->uvs == scn->uvs &&
      fc->lightmap_data == scn->lightmap_data &&
      fc->npolys == scn->npolys && fc->nverts == scn->nverts &&
      fc->ncorners == scn->ncorners)
    return 0;

  free_floor_light_cache(fc);
  size_t max_tris = 0;
  for (uint32_t pi = 0; pi < scn->npolys; pi++) {
    const struct swat3_scn_poly *p = &scn->polys[pi];
    if (!is_floor_poly_candidate(scn, p))
      continue;
    max_tris += (size_t)(p->num_verts - 2u);
  }
  if (!max_tris) {
    publish_floor_cache_id(fc, scn, revision);
    return 0;
  }

  fc->tris = malloc(max_tris * sizeof *fc->tris);
  if (!fc->tris) {
    free_floor_light_cache(fc);
    return -1;
  }

  for (uint32_t pi = 0; pi < scn->npolys; pi++) {
    const struct swat3_scn_poly *p = &scn->polys[pi];
    if (!is_floor_poly_candidate(scn, p))
      continue;
    uint32_t c0 = p->first_corner, i0 = scn->indices[c0];
    if (i0 >= scn->nverts) continue;
    struct swat3_vec3 v0 = scn->verts[i0];
    if (!isfinite(v0.x) || !isfinite(v0.y) || !isfinite(v0.z)) continue;
    for (uint16_t k = 1u; k + 1u < p->num_verts; k++) {
      uint32_t c1 = c0 + k, c2 = c0 + k + 1u;
      uint32_t i1 = scn->indices[c1], i2 = scn->indices[c2];
      if (i1 >= scn->nverts || i2 >= scn->nverts) continue;
      struct swat3_vec3 v1 = scn->verts[i1], v2 = scn->verts[i2];
      if (!isfinite(v1.x) || !isfinite(v1.y) || !isfinite(v1.z) ||
          !isfinite(v2.x) || !isfinite(v2.y) || !isfinite(v2.z))
        continue;
      if (!is_upward_floor_tri(scn, p, v0, v1, v2))
        continue;
      struct floor_tri_entry *ft = &fc->tris[fc->ntris++];
      ft->poly_idx = pi;
      ft->c0 = c0; ft->c1 = c1; ft->c2 = c2;
      ft->tx0 = fminf(v0.x, fminf(v1.x, v2.x)) - 0.5f;
      ft->tx1 = fmaxf(v0.x, fmaxf(v1.x, v2.x)) + 0.5f;
      ft->tz0 = fminf(v0.z, fminf(v1.z, v2.z)) - 0.5f;
      ft->tz1 = fmaxf(v0.z, fmaxf(v1.z, v2.z)) + 0.5f;
      floor_tri_height_bounds(ft, v0.y, v1.y, v2.y);
    }
  }

  if (!fc->ntris) {
    free_floor_light_cache(fc);
  } else if (build_floor_grid(fc) < 0) {
    free_floor_light_cache(fc);
    return -1;
  }
  publish_floor_cache_id(fc, scn, revision);
  return 0;
}

static void eval_floor_tri_sample(const struct swat3_scn *scn,
                                  const struct swat3_scn_poly *p,
                                  uint32_t c0, uint32_t c1, uint32_t c2,
                                  float x, float y_ref, float z,
                                  int disable_lightmaps,
                                  float *best_y, int *found,
                                  float *out_r, float *out_g, float *out_b,
                                  float *out_fy)
{
  if (c0 >= scn->ncorners || c1 >= scn->ncorners || c2 >= scn->ncorners)
    return;
  uint32_t i0 = scn->indices[c0], i1 = scn->indices[c1], i2 = scn->indices[c2];
  if (i0 >= scn->nverts || i1 >= scn->nverts || i2 >= scn->nverts)
    return;
  struct swat3_vec3 v0 = scn->verts[i0];
  struct swat3_vec3 v1 = scn->verts[i1];
  struct swat3_vec3 v2 = scn->verts[i2];
  float min_x = fminf(v0.x, fminf(v1.x, v2.x)) - 0.5f;
  float max_x = fmaxf(v0.x, fmaxf(v1.x, v2.x)) + 0.5f;
  if (x < min_x || x > max_x)
    return;
  float min_z = fminf(v0.z, fminf(v1.z, v2.z)) - 0.5f;
  float max_z = fmaxf(v0.z, fmaxf(v1.z, v2.z)) + 0.5f;
  if (z < min_z || z > max_z)
    return;
  float d00 = v1.x - v0.x, d01 = v2.x - v0.x;
  float d10 = v1.z - v0.z, d11 = v2.z - v0.z;
  float det = d00 * d11 - d01 * d10;
  if (fabsf(det) < 1e-3f)
    return;
  float inv = 1.0f / det;
  float px = x - v0.x, pz = z - v0.z;
  float w1 = (px * d11 - d01 * pz) * inv;
  float w2 = (d00 * pz - px * d10) * inv;
  float w0 = 1.0f - w1 - w2;
  if (w0 < -0.02f || w1 < -0.02f || w2 < -0.02f)
    return;
  float fy = w0 * v0.y + w1 * v1.y + w2 * v2.y;
  if (fy > y_ref + 28.0f || fy < y_ref - 120.0f || fy < *best_y)
    return;
  *best_y = fy;
  *found = 1;
  if (out_fy)
    *out_fy = fy;
  if (!disable_lightmaps && p->lightmap_rgb && p->lmap_w && p->lmap_h &&
      p->tex_w && p->tex_h) {
    float u = w0 * scn->uvs[c0].u + w1 * scn->uvs[c1].u + w2 * scn->uvs[c2].u;
    float v = w0 * scn->uvs[c0].v + w1 * scn->uvs[c1].v + w2 * scn->uvs[c2].v;
    struct lightmap_cell cell = { .index = SIZE_MAX };
    sample_lightmap(p, &cell, u, v, out_r, out_g, out_b);
  } else if (scn->corner_rgba) {
    uint32_t lc0 = scn->corner_rgba[c0];
    uint32_t lc1 = scn->corner_rgba[c1];
    uint32_t lc2 = scn->corner_rgba[c2];
    float r = (w0 * (float)((lc0 >> 24) & 0xffu) +
               w1 * (float)((lc1 >> 24) & 0xffu) +
               w2 * (float)((lc2 >> 24) & 0xffu)) * 1.20f;
    float g = (w0 * (float)((lc0 >> 16) & 0xffu) +
               w1 * (float)((lc1 >> 16) & 0xffu) +
               w2 * (float)((lc2 >> 16) & 0xffu)) * 1.20f;
    float b = (w0 * (float)((lc0 >> 8)  & 0xffu) +
               w1 * (float)((lc1 >> 8)  & 0xffu) +
               w2 * (float)((lc2 >> 8)  & 0xffu)) * 1.20f;
    *out_r = fminf(255.0f, fmaxf(28.0f, r));
    *out_g = fminf(255.0f, fmaxf(28.0f, g));
    *out_b = fminf(255.0f, fmaxf(32.0f, b));
  } else {
    *out_r = 160.0f; *out_g = 160.0f; *out_b = 160.0f;
  }
}

static int sample_scn_floor_at(const struct swat3_floor_light_cache *fc,
                               const struct swat3_scn *scn, float x, float y_ref,
                               float z, int disable_lightmaps, float *out_r,
                               float *out_g, float *out_b, float *out_fy)
{
  if (!scn || !scn->polys || !scn->verts || !scn->indices || !scn->uvs)
    return 0;
  float best_y = -1e30f;
  int found = 0;

  if (fc && fc->scene == scn) {
    if (!fc->grid_ready)
      return 0;
    int c = floor_grid_cell(fc, x, z);
    uint32_t cell = fc->cell_head[c], end = cell + fc->cell_count[c];
    uint32_t overflow = 0;
    /* Visit both lists in scene order so equal heights retain the same winner. */
    while (cell < end || overflow < fc->noverflow) {
      uint32_t ti;
      if (cell < end && (overflow == fc->noverflow ||
                         fc->cell_tris[cell] < fc->overflow_tris[overflow]))
        ti = fc->cell_tris[cell++];
      else
        ti = fc->overflow_tris[overflow++];
      if (ti >= fc->ntris)
        continue;
      const struct floor_tri_entry *ft = &fc->tris[ti];
      /* tx0..tz1 use the same min - 0.5f/max + 0.5f AABB rejected by
       * eval_floor_tri_sample() before barycentrics, so this cannot reject an accepted point. */
      if (x < ft->tx0 || x > ft->tx1 || z < ft->tz0 || z > ft->tz1 ||
          ft->ty_min > y_ref + 28.0f || ft->ty_max < y_ref - 120.0f || ft->ty_max < best_y)
        continue;
      if (ft->poly_idx >= scn->npolys)
        continue;
      eval_floor_tri_sample(scn, &scn->polys[ft->poly_idx], ft->c0, ft->c1, ft->c2,
                            x, y_ref, z, disable_lightmaps, &best_y, &found,
                            out_r, out_g, out_b, out_fy);
    }
    return found;
  }
  for (uint32_t pi = 0; pi < scn->npolys; pi++) {
    const struct swat3_scn_poly *p = &scn->polys[pi];
    if (!is_floor_poly_candidate(scn, p))
      continue;
    uint32_t c0 = p->first_corner;
    if (scn->indices[c0] >= scn->nverts)
      continue;
    struct swat3_vec3 v0 = scn->verts[scn->indices[c0]];
    for (uint16_t k = 1u; k + 1u < p->num_verts; k++) {
      uint32_t c1 = c0 + k, c2 = c0 + k + 1u;
      if (scn->indices[c1] >= scn->nverts || scn->indices[c2] >= scn->nverts)
        continue;
      if (!is_upward_floor_tri(scn, p, v0, scn->verts[scn->indices[c1]],
                               scn->verts[scn->indices[c2]]))
        continue;
      eval_floor_tri_sample(scn, p, c0, c1, c2, x, y_ref, z, disable_lightmaps,
                            &best_y, &found, out_r, out_g, out_b, out_fy);
    }
  }
  return found;
}

static struct swat3_floor_light_cache *get_floor_light_cache(struct swat3_tex_cache *tc,
                                                             const struct swat3_scn *scn,
                                                             uint64_t revision)
{
  if (!tc || !revision)
    return NULL;
  if (!tc->floor_light_cache)
    tc->floor_light_cache = calloc(1, sizeof *tc->floor_light_cache);
  if (!tc->floor_light_cache)
    return NULL;
  if (prepare_floor_light_cache(tc->floor_light_cache, scn, revision) != 0)
    return NULL;
  return tc->floor_light_cache;
}

void swat3_tex_cache_prewarm_actor_light(struct swat3_tex_cache *tc,
                                        const struct swat3_scn *scn,
                                        uint64_t revision)
{
  if (scn && scn->npolys)
    (void)get_floor_light_cache(tc, scn, revision);
}

void swat3_scn_sample_actor_light_cached(struct swat3_tex_cache *tc,
                                         const struct swat3_scn *scn,
                                         uint64_t revision,
                                         struct swat3_vec3 foot_pos,
                                         int disable_lightmaps,
                                         struct swat3_actor_light *out)
{
  if (!out)
    return;
  memset(out, 0, sizeof *out);
  out->floor_y = foot_pos.y;
  out->dir = (struct swat3_vec3){ 0.30f, 0.88f, 0.36f };
  if (!scn || !scn->npolys || !isfinite(foot_pos.x) ||
      !isfinite(foot_pos.y) || !isfinite(foot_pos.z))
    return;

  struct swat3_floor_light_cache *fc = get_floor_light_cache(tc, scn, revision);

  unsigned slot = 0;
  if (fc) {
    /* Hash two-inch buckets, but compare the exact position: interpolation
     * and floor selection can change even within a single bucket. */
    float bucket[3] = { floorf(foot_pos.x * 0.5f), floorf(foot_pos.y * 0.5f),
                        floorf(foot_pos.z * 0.5f) };
    uint32_t bits[3];
    memcpy(bits, bucket, sizeof bits);
    for (unsigned i = 0; i < 3; i++) {
      bits[i] ^= bits[i] >> 16;
      bits[i] *= 0x7feb352du;
      bits[i] ^= bits[i] >> 15;
    }
    slot = (bits[0] * 0x9e3779b1u ^ bits[1] * 0x85ebca6bu ^
            bits[2] * 0xc2b2ae35u ^ (uint32_t)disable_lightmaps) & 63u;
    if (fc->actor[slot].valid &&
        fc->actor[slot].disable_lightmaps == disable_lightmaps &&
        memcmp(&fc->actor[slot].pos, &foot_pos, sizeof foot_pos) == 0) {
      *out = fc->actor[slot].light;
      return;
    }
  }

  float cr = 135.0f, cg = 138.0f, cb_v = 144.0f, fy = foot_pos.y;
  if (!sample_scn_floor_at(fc, scn, foot_pos.x, foot_pos.y, foot_pos.z,
                           disable_lightmaps, &cr, &cg, &cb_v, &fy)) {
    goto cache_result;
  }

  out->active = 1u;
  out->floor_y = fy;

  /* 5-tap spatial filter + 2D lightmap luminance gradient for directional light */
  static const float k_off[4][2] = {
    { 26.0f, 0.0f }, { -26.0f, 0.0f }, { 0.0f, 26.0f }, { 0.0f, -26.0f }
  };
  float sum_r = cr * 2.0f, sum_g = cg * 2.0f, sum_b = cb_v * 2.0f, wsum = 2.0f;
  float lum_c = (cr + cg + cb_v) * (1.0f / 3.0f);
  float lum_xp = lum_c, lum_xn = lum_c, lum_zp = lum_c, lum_zn = lum_c;
  for (int i = 0; i < 4; i++) {
    float sr = cr, sg = cg, sb = cb_v;
    if (sample_scn_floor_at(fc, scn, foot_pos.x + k_off[i][0], fy + 4.0f,
                            foot_pos.z + k_off[i][1], disable_lightmaps,
                            &sr, &sg, &sb, NULL)) {
      sum_r += sr; sum_g += sg; sum_b += sb; wsum += 1.0f;
      float lm = (sr + sg + sb) * (1.0f / 3.0f);
      if (i == 0) lum_xp = lm;
      else if (i == 1) lum_xn = lm;
      else if (i == 2) lum_zp = lm;
      else lum_zn = lm;
    }
  }
  float lr = sum_r / wsum, lg = sum_g / wsum, lb = sum_b / wsum;
  float gx = (lum_xp - lum_xn) * 0.85f;
  float gz = (lum_zp - lum_zn) * 0.85f;
  if (fabsf(gx) < 3.0f && fabsf(gz) < 3.0f) {
    gx = 16.0f;
    gz = 19.0f;
  }
  float dy = 56.0f;
  float dlen = sqrtf(gx * gx + dy * dy + gz * gz);
  if (dlen > 1e-4f)
    out->dir = (struct swat3_vec3){ gx / dlen, dy / dlen, gz / dlen };

  /* Split local room illumination into cool shadow fill + directional highlight */
  out->amb_r = fminf(185.0f, fmaxf(16.0f, lr * 0.46f + 10.0f));
  out->amb_g = fminf(188.0f, fmaxf(18.0f, lg * 0.46f + 12.0f));
  out->amb_b = fminf(195.0f, fmaxf(22.0f, lb * 0.48f + 16.0f));
  out->dir_r = fminf(220.0f, fmaxf(14.0f, lr * 0.82f + 10.0f));
  out->dir_g = fminf(220.0f, fmaxf(14.0f, lg * 0.82f + 10.0f));
  out->dir_b = fminf(220.0f, fmaxf(12.0f, lb * 0.80f + 9.0f));
cache_result:
  if (fc) {
    fc->actor[slot].pos = foot_pos;
    fc->actor[slot].light = *out;
    fc->actor[slot].disable_lightmaps = disable_lightmaps;
    fc->actor[slot].valid = 1;
  }
}

void swat3_scn_sample_actor_light(const struct swat3_scn *scn,
                                  struct swat3_vec3 foot_pos,
                                  int disable_lightmaps,
                                  struct swat3_actor_light *out)
{
  swat3_scn_sample_actor_light_cached(NULL, scn, 0u, foot_pos, disable_lightmaps, out);
}

struct gsm_tilt { float cp, sp, cr, sr; };

struct gsm_camera_vertex {
  struct swat3_vec3 pos;
  struct swat3_vec3 wpos;
  float shade;
  unsigned outside;
};

static struct gsm_camera_vertex gsm_camera_vertex(const struct swat3_canvas *c,
                                                  const struct swat3_camera_basis *cb,
                                                  const struct swat3_gsm *gsm,
                                                  struct swat3_vec3 gp,
                                                  struct swat3_vec3 foot_pos, float fx, float fz,
                                                  float cx_m, float cz_m, float scale_y,
                                                  const struct gsm_tilt *tilt)
{
  float lat = gp.x - cx_m;
  float fwd = -(gp.z - cz_m);
  const float up = (gp.y - gsm->bmin.y) * scale_y;
  float posed_up = up;
  if (tilt) {
    const float pelvis_up = up - 34.f;
    /* Simulation roll tilts toward +side, opposite the GSM lateral axis. */
    const float rolled_up = pelvis_up * tilt->cr + lat * tilt->sr;
    lat = lat * tilt->cr - pelvis_up * tilt->sr;
    posed_up = rolled_up * tilt->cp - fwd * tilt->sp;
    fwd = fwd * tilt->cp + rolled_up * tilt->sp;
  }
  const struct swat3_vec3 wp = {
    foot_pos.x + lat * fz + fwd * fx,
    foot_pos.y + posed_up,
    foot_pos.z + lat * (-fx) + fwd * fz
  };
  const float dx = wp.x - cb->pos.x;
  const float dy = wp.y - cb->pos.y;
  const float dz = wp.z - cb->pos.z;
  float h_frac = up * (1.0f / 60.0f);
  if (h_frac < 0.0f) h_frac = 0.0f;
  else if (h_frac > 1.0f) h_frac = 1.0f;
  struct gsm_camera_vertex vertex = {
    .pos = {
      dx * cb->right.x + dy * cb->right.y + dz * cb->right.z,
      dx * cb->up.x    + dy * cb->up.y    + dz * cb->up.z,
      dx * cb->fwd.x   + dy * cb->fwd.y   + dz * cb->fwd.z
    },
    .wpos = wp,
    .shade = 0.84f + 0.16f * h_frac
  };
  const float x = cb->focal_x * vertex.pos.x;
  const float y = cb->focal_y * vertex.pos.y;
  const float w = cb->half_w * vertex.pos.z;
  const float h = cb->half_h * vertex.pos.z;
  vertex.outside = (unsigned)(x + w < 0.0f) | ((unsigned)(-x + (c->w - cb->half_w) * vertex.pos.z < 0.0f) << 1) |
                   ((unsigned)(y + (c->h - cb->half_h) * vertex.pos.z < 0.0f) << 2) | ((unsigned)(-y + h < 0.0f) << 3);
  return vertex;
}

static int gsm_behind_depth(const struct swat3_canvas *canvas,
                            const struct swat3_camera_basis *camera,
                            const struct gsm_camera_vertex *vertices, uint32_t count)
{
  if (!canvas->zb)
    return 0;
  float x0 = INFINITY, y0 = INFINITY, z0 = INFINITY;
  float x1 = -INFINITY, y1 = -INFINITY, z1 = -INFINITY;
  for (uint32_t i = 0; i < count; i++) {
    const struct swat3_vec3 p = vertices[i].pos;
    if (p.z < camera_near || !isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z))
      return 0;
    if (p.x < x0) x0 = p.x;
    if (p.y < y0) y0 = p.y;
    if (p.z < z0) z0 = p.z;
    if (p.x > x1) x1 = p.x;
    if (p.y > y1) y1 = p.y;
    if (p.z > z1) z1 = p.z;
  }

  /* Project a conservative box. Mixed near-plane meshes use normal clipping. */
  const double left = camera->half_w + (double)camera->focal_x * x0 / (x0 < 0 ? z0 : z1);
  const double right = camera->half_w + (double)camera->focal_x * x1 / (x1 > 0 ? z0 : z1);
  const double top = camera->half_h - (double)camera->focal_y * y1 / (y1 > 0 ? z0 : z1);
  const double bottom = camera->half_h - (double)camera->focal_y * y0 / (y0 < 0 ? z0 : z1);
  /* Cover scan conversion roundoff and inverse-depth interpolation error. */
  const unsigned min_x = (unsigned)fmin((double)canvas->w, fmax(0.0, floor(left) - 1.0));
  const unsigned max_x = (unsigned)fmin((double)canvas->w, fmax(0.0, ceil(right) + 1.0));
  const unsigned min_y = (unsigned)fmin((double)canvas->h, fmax(0.0, floor(top) - 1.0));
  const unsigned max_y = (unsigned)fmin((double)canvas->h, fmax(0.0, ceil(bottom) + 1.0));
  const float nearest = (1.0f / z0) * 1.001f + 1e-7f;
  for (unsigned y = min_y; y < max_y; y++) {
    const float *depth = canvas->zb + (size_t)y * canvas->w;
    for (unsigned x = min_x; x < max_x; x++)
      if (!(depth[x] > nearest))
        return 0;
  }
  return 1;
}

enum { GSM_BATCH_VERTICES = 1536 };

struct gsm_mesh_batch {
  struct swat3_gpu_mesh_vtx gpu[GSM_BATCH_VERTICES];
  struct cvtx cpu[GSM_BATCH_VERTICES];
  const struct swat3_image *tex;
  size_t count;
  uint32_t material;
};

/* A positive result requests the software fallback. */
static int queue_gsm_batch(struct swat3_canvas *c, const struct gsm_mesh_batch *batch,
                          int viewmodel)
{
  if (!batch->count)
    return 0;
  if (swat3_gpu_world_queue_tris(c->gpu_world, batch->gpu, batch->count, batch->tex,
                                SWAT3_GPU_BLEND_OPAQUE, 1, viewmodel) == 0)
    return 0;
  if (c->gpu_queue_only) {
    GPU_DYNAMIC_WARN_ONCE();    c->gpu_dynamic_active = 0;
    return -1;
  }
  return 1;
}

static int submit_gsm_batch(struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                           struct gsm_mesh_batch *batch, int viewmodel)
{
  const int result = queue_gsm_batch(c, batch, viewmodel);
  if (result < 0)
    return -1;
  if (result > 0) {
    const uint32_t owner = viewmodel ? UINT32_MAX : SWAT3_FOREGROUND_OWNER;
    for (size_t i = 0; i < batch->count; i += 3)
      draw_cam_poly(c, cb, &batch->cpu[i], 3, batch->tex, NULL, owner, NULL, 0, 0.f);
  }
  batch->count = 0;
  return 0;
}

static struct swat3_gpu_mesh_vtx pack_gsm_vertex(struct swat3_vec3 pos, const struct cvtx *v)
{
  return (struct swat3_gpu_mesh_vtx){
    pos.x, pos.y, pos.z, v->u, v->v, v->r / 255.0f, v->g / 255.0f, v->b / 255.0f, 1.0f
  };
}

static int append_gsm_triangle(struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                              struct gsm_mesh_batch *batch, const struct cvtx cv[3],
                              const struct swat3_vec3 world_pos[3],
                              const struct swat3_image *tex, uint32_t material)
{
  const int viewmodel = world_pos == NULL;
  if (batch->count &&
      (batch->count == GSM_BATCH_VERTICES || batch->material != material || batch->tex != tex) &&
      submit_gsm_batch(c, cb, batch, viewmodel) != 0)
    return -1;
  batch->material = material;
  batch->tex = tex;
  for (size_t i = 0; i < 3; i++) {
    const struct cvtx *v = &cv[i];
    const struct swat3_vec3 pos = viewmodel ? (struct swat3_vec3){v->cx, v->cy, v->cz}
                                             : world_pos[i];
    const size_t j = batch->count++;
    batch->gpu[j] = pack_gsm_vertex(pos, v);
    batch->cpu[j] = *v;
  }
  return 0;
}

static float gsm_specular(struct swat3_vec3 normal, struct swat3_vec3 view,
                          struct swat3_vec3 light, float rim)
{
  const struct swat3_vec3 half_vec = {view.x + light.x, view.y + light.y, view.z + light.z};
  const float length = sqrtf((float)raster_dot(half_vec, half_vec));
  const float nh = length > 0.f
      ? fminf(1.f, fmaxf(0.f, (float)raster_dot(normal, half_vec) / length)) : 0.f;
  const float nh2 = nh * nh;
  const float nh4 = nh2 * nh2;
  const float nh8 = nh4 * nh4;
  return nh8 * nh8 * 0.22f + rim;
}

struct gsm_world_shading {
  const struct swat3_camera_basis *cb;
  const struct swat3_gsm *gsm;
  struct swat3_vec3 cl_up, cl_dir;
  float amb_r, amb_g, amb_b, dir_r, dir_g, dir_b;
  float tr, tg, tb;
};

static void shade_gsm_triangle(const struct gsm_world_shading *shading, const uint16_t cs[3],
                               const struct gsm_camera_vertex vertex[3],
                               const struct swat3_image *tex, uint32_t mid, struct cvtx cv[3],
                               struct swat3_gpu_mesh_vtx gpu[3])
{
  const struct swat3_camera_basis *cb = shading->cb;
  const struct swat3_gsm *gsm = shading->gsm;

  /* Scan conversion accepts either winding. Face the normal toward the
   * camera so a reflected basis also shades the visible side correctly. */
  struct swat3_vec3 e1 = {
    vertex[1].pos.x - vertex[0].pos.x,
    vertex[1].pos.y - vertex[0].pos.y,
    vertex[1].pos.z - vertex[0].pos.z
  };
  struct swat3_vec3 e2 = {
    vertex[2].pos.x - vertex[0].pos.x,
    vertex[2].pos.y - vertex[0].pos.y,
    vertex[2].pos.z - vertex[0].pos.z
  };
  struct swat3_vec3 cn = {
    e1.y * e2.z - e1.z * e2.y,
    e1.z * e2.x - e1.x * e2.z,
    e1.x * e2.y - e1.y * e2.x
  };
  float nlen = sqrtf(cn.x * cn.x + cn.y * cn.y + cn.z * cn.z);
  if (nlen > 1e-5f) {
    cn.x /= nlen; cn.y /= nlen; cn.z /= nlen;
    if (cn.x * vertex[0].pos.x + cn.y * vertex[0].pos.y + cn.z * vertex[0].pos.z > 0.0f) {
      cn.x = -cn.x; cn.y = -cn.y; cn.z = -cn.z;
    }
  } else {
    cn = (struct swat3_vec3){ 0.0f, 0.7f, -0.7f };
  }
  const struct swat3_vec3 cl_dir = shading->cl_dir, cl_up = shading->cl_up;
  float ndotl = cn.x * cl_dir.x + cn.y * cl_dir.y + cn.z * cl_dir.z;
  if (ndotl < 0.0f)
    ndotl = 0.0f;
  float hemi = 0.5f + 0.5f * (cn.x * cl_up.x + cn.y * cl_up.y + cn.z * cl_up.z);
  float rim = 1.0f - fabsf(cn.z);
  rim = rim * rim * 0.16f;
  float tri_r = shading->amb_r * (0.66f + 0.34f * hemi) + shading->dir_r * (0.86f * ndotl + rim);
  float tri_g = shading->amb_g * (0.66f + 0.34f * hemi) + shading->dir_g * (0.86f * ndotl + rim);
  float tri_b = shading->amb_b * (0.66f + 0.34f * hemi) + shading->dir_b * (0.86f * ndotl + rim);

  /* Keep the original GSM lighting when the atmospheric effects are off. */
  if (cb->fog_enabled) {
    const struct swat3_vec3 center = {
      (vertex[0].pos.x + vertex[1].pos.x + vertex[2].pos.x) / 3.f,
      (vertex[0].pos.y + vertex[1].pos.y + vertex[2].pos.y) / 3.f,
      (vertex[0].pos.z + vertex[1].pos.z + vertex[2].pos.z) / 3.f
    };
    const float length = sqrtf((float)raster_dot(center, center));
    if (length > 0.f) {
      const struct swat3_vec3 view = {-center.x / length, -center.y / length,
                                     -center.z / length};
      const float edge = fmaxf(0.f, 1.f - fabsf((float)raster_dot(cn, view)));
      const float fresnel = edge * edge * edge * 0.14f;
      const float spec = gsm_specular(cn, view, cl_dir, fresnel);
      tri_r += shading->dir_r * spec;
      tri_g += shading->dir_g * spec;
      tri_b += shading->dir_b * spec;
      if (cb->flashlight_on && center.z > camera_near && center.z < 650.f) {
        const float x = center.x * cb->focal_x / center.z;
        const float y = center.y * cb->focal_y / center.z;
        const float radius = 0.44f * (cb->viewport_half_h > 0.f ? cb->viewport_half_h : cb->half_h);
        if (radius > 0.f) {
          const float spot = fmaxf(0.f, 1.f - (x * x + y * y) / (radius * radius)) *
                             (1.f - center.z / 650.f);
          const float shine = spot * gsm_specular(cn, view, view, fresnel);
          tri_r += 190.f * shine;
          tri_g += 182.f * shine;
          tri_b += 155.f * shine;
        }
      }
    }
  }

  float dlr = 0.f, dlg = 0.f, dlb = 0.f;
  if (cb->ndlights > 0u) {
    struct swat3_vec3 mid_wp = {
      (vertex[0].wpos.x + vertex[1].wpos.x + vertex[2].wpos.x) * (1.0f / 3.0f),
      (vertex[0].wpos.y + vertex[1].wpos.y + vertex[2].wpos.y) * (1.0f / 3.0f),
      (vertex[0].wpos.z + vertex[1].wpos.z + vertex[2].wpos.z) * (1.0f / 3.0f)
    };
    eval_dlights(cb, mid_wp, &dlr, &dlg, &dlb);
  }
  float mr = 1.0f, mg = 1.0f, mb = 1.0f;
  if (!tex) {
    uint32_t flat = (mid < 64u && gsm->mat_rgba[mid]) ? gsm->mat_rgba[mid] : 0x384048ffu;
    mr = (float)((flat >> 24) & 0xffu) / 255.0f;
    mg = (float)((flat >> 16) & 0xffu) / 255.0f;
    mb = (float)((flat >> 8)  & 0xffu) / 255.0f;
  }
  const float tr_gpu = shading->tr * (1.0f / 255.0f);
  const float tg_gpu = shading->tg * (1.0f / 255.0f);
  const float tb_gpu = shading->tb * (1.0f / 255.0f);
  for (int k = 0; k < 3; k++) {
    const struct swat3_gsm_corner *corner = &gsm->corners[cs[k]];
    const struct swat3_vec2 uv = gsm->uvs && corner->uv_idx < gsm->nuvs
        ? gsm->uvs[corner->uv_idx] : (struct swat3_vec2){0};
    const struct swat3_vec3 pos = vertex[k].pos;
    const float ao = vertex[k].shade;
    float sr = (tri_r * ao + dlr) * shading->tr * mr;
    float sg = (tri_g * ao + dlg) * shading->tg * mg;
    float sb_v = (tri_b * ao + dlb) * shading->tb * mb;
    if (sr > 255.f) sr = 255.f;
    if (sg > 255.f) sg = 255.f;
    if (sb_v > 255.f) sb_v = 255.f;
if (cv) cv[k] = (struct cvtx){pos.x, pos.y, pos.z, uv.u, uv.v, sr, sg, sb_v};
    if (gpu) {
      const struct swat3_vec3 wp = vertex[k].wpos;
      gpu[k] = (struct swat3_gpu_mesh_vtx){wp.x, wp.y, wp.z, uv.u, uv.v,
        fminf(1.f, (tri_r * ao + dlr) * tr_gpu * mr),
        fminf(1.f, (tri_g * ao + dlg) * tg_gpu * mg),
        fminf(1.f, (tri_b * ao + dlb) * tb_gpu * mb), 1.f};
    }
  }
}

struct gsm_par_tri {
  struct swat3_gpu_mesh_vtx v[3];
  const struct swat3_image *tex;
  uint8_t valid;
};

struct gsm_shade_job {
  const struct gsm_world_shading *shading;
  const struct gsm_camera_vertex *camera_vertices;
  const struct swat3_image *const *mat_tex;
  struct gsm_par_tri *out;
};

static int gsm_cached_triangle(const struct gsm_shade_job *job, const uint16_t cs[3],
                               struct gsm_camera_vertex vertex[3])
{
  const struct swat3_gsm *gsm = job->shading->gsm;
  int front = 0;
  unsigned outside = 15u;
  for (int k = 0; k < 3; k++) {
    if (cs[k] >= gsm->ncorners)
      return 0;
    const uint16_t pos = gsm->corners[cs[k]].pos_idx;
    if (pos >= gsm->npos)
      return 0;
    vertex[k] = job->camera_vertices[pos];
    front |= vertex[k].pos.z >= camera_near;
    outside &= vertex[k].outside;
  }
  return front && !outside;
}

static void gsm_shade_tris_rows(unsigned t0, unsigned t1, void *arg)
{
  const struct gsm_shade_job *job = arg;
  const struct swat3_gsm *gsm = job->shading->gsm;
  for (unsigned t = t0; t < t1; t++) {
    struct gsm_par_tri *out = &job->out[t];
    out->valid = 0;
    const struct swat3_gsm_tri *tri = &gsm->tris[t];
    const uint16_t cs[3] = {tri->c0, tri->c1, tri->c2};
    struct gsm_camera_vertex vertex[3];
    if (!gsm_cached_triangle(job, cs, vertex))
      continue;

    const uint32_t mid = tri->mat_id;
    out->tex = mid < 64u ? job->mat_tex[mid] : NULL;
    shade_gsm_triangle(job->shading, cs, vertex, out->tex, mid, NULL, out->v);
    out->valid = 1;
  }
}

static int submit_gsm_parallel_batch(struct swat3_canvas *c, const struct swat3_camera_basis *cb,
                                    struct gsm_mesh_batch *batch, const struct gsm_shade_job *job,
                                    uint32_t first, uint32_t end)
{
  const int result = queue_gsm_batch(c, batch, 0);
  if (result < 0)
    return -1;
  if (result > 0) {
    /* Regenerate the original camera-space vertices for software rasterization. */
    const struct swat3_gsm *gsm = job->shading->gsm;
    for (uint32_t t = first; t < end; t++) {
      if (!job->out[t].valid)
        continue;
      const struct swat3_gsm_tri *tri = &gsm->tris[t];
      const uint16_t cs[3] = {tri->c0, tri->c1, tri->c2};
      struct gsm_camera_vertex vertex[3];
      if (!gsm_cached_triangle(job, cs, vertex))
        continue;
      struct cvtx cv[3];
      shade_gsm_triangle(job->shading, cs, vertex, batch->tex, tri->mat_id, cv, NULL);
      draw_cam_poly(c, cb, cv, 3, batch->tex, NULL, SWAT3_FOREGROUND_OWNER, NULL, 0, 0.f);
    }
  }
  batch->count = 0;
  return 0;
}

static const struct swat3_image *resolve_gsm_material(struct swat3_tex_cache *tc, const char *name,
                                                      swat3_gsm_tex_resolve_fn resolve_tex,
                                                      void *resolve_user)
{
  char resolved_buf[128];
  if (resolve_tex) {
    const char *resolved = resolve_tex(name, resolved_buf, sizeof resolved_buf, resolve_user);
    if (resolved && *resolved)
      name = resolved;
  }
  return swat3_tex_cache_get(tc, name, 0);
}

struct gsm_projection_job {
  const struct swat3_canvas *c;
  const struct swat3_camera_basis *cb;
  const struct swat3_gsm *gsm;
  struct swat3_vec3 foot_pos;
  float fx, fz, cx_m, cz_m, scale_y;
  const struct gsm_tilt *tilt;
  struct gsm_camera_vertex *vertices;
};

static void gsm_project_rows(unsigned start, unsigned end, void *arg)
{
  const struct gsm_projection_job *job = arg;
  for (unsigned i = start; i < end; i++)
    job->vertices[i] = gsm_camera_vertex(job->c, job->cb, job->gsm, job->gsm->pos[i],
                                         job->foot_pos, job->fx, job->fz, job->cx_m,
                                         job->cz_m, job->scale_y, job->tilt);
}

struct gsm_thread_scratch {
  struct gsm_camera_vertex camera[8192];
  struct swat3_vec3 skin[8192];
};

#if !defined(_WIN32)
static pthread_key_t gsm_scratch_key;
static pthread_once_t gsm_scratch_once = PTHREAD_ONCE_INIT;
static int gsm_scratch_ready;
static void gsm_scratch_cleanup(void)
{
  if (gsm_scratch_ready) {
    void *p = pthread_getspecific(gsm_scratch_key);
    free(p);
    pthread_setspecific(gsm_scratch_key, NULL);
  }
}
static void gsm_scratch_init(void)
{
  if (pthread_key_create(&gsm_scratch_key, free) == 0) {
    if (atexit(gsm_scratch_cleanup) == 0) gsm_scratch_ready = 1;
    else pthread_key_delete(gsm_scratch_key);
  }
}
static struct gsm_thread_scratch *gsm_scratch_get(void)
{
  pthread_once(&gsm_scratch_once, gsm_scratch_init);
  if (!gsm_scratch_ready) return NULL;
  struct gsm_thread_scratch *p = pthread_getspecific(gsm_scratch_key);
  if (!p) {
    p = malloc(sizeof *p);
    if (p && pthread_setspecific(gsm_scratch_key, p) != 0) { free(p); return NULL; }
  }
  return p;
}
#else
static struct gsm_thread_scratch *gsm_scratch_get(void) { return NULL; }
#endif

static struct gsm_world_shading gsm_shading_init(const struct swat3_camera_basis *cb,
 const struct swat3_gsm *gsm, uint32_t tint_rgba)
{
  float tr = (float)((tint_rgba >> 24) & 0xffu) / 255.0f;
  float tg = (float)((tint_rgba >> 16) & 0xffu) / 255.0f;
  float tb = (float)((tint_rgba >> 8) & 0xffu) / 255.0f;
  struct swat3_vec3 cl_up = { cb->right.y, cb->up.y, cb->fwd.y };
  struct swat3_vec3 cl_dir = { 0.36f, 0.64f, -0.68f };
  float amb_r = 148.0f, amb_g = 151.0f, amb_b = 156.0f;
  float dir_r = 96.0f,  dir_g = 94.0f,  dir_b = 90.0f;
  if (cb->actor_light.active && !cb->disable_lightmaps) {
    struct swat3_vec3 wd = cb->actor_light.dir;
    cl_dir = (struct swat3_vec3){
      wd.x * cb->right.x + wd.y * cb->right.y + wd.z * cb->right.z,
      wd.x * cb->up.x    + wd.y * cb->up.y    + wd.z * cb->up.z,
      wd.x * cb->fwd.x   + wd.y * cb->fwd.y   + wd.z * cb->fwd.z
    };
    float cl_len = sqrtf(cl_dir.x * cl_dir.x + cl_dir.y * cl_dir.y + cl_dir.z * cl_dir.z);
    if (cl_len > 1e-4f) {
      cl_dir.x /= cl_len; cl_dir.y /= cl_len; cl_dir.z /= cl_len;
    }
    amb_r = cb->actor_light.amb_r;
    amb_g = cb->actor_light.amb_g;
    amb_b = cb->actor_light.amb_b;
    dir_r = cb->actor_light.dir_r;
    dir_g = cb->actor_light.dir_g;
    dir_b = cb->actor_light.dir_b;
  }
  return (struct gsm_world_shading){
    .cb = cb, .gsm = gsm, .cl_up = cl_up, .cl_dir = cl_dir,
    .amb_r = amb_r, .amb_g = amb_g, .amb_b = amb_b,
    .dir_r = dir_r, .dir_g = dir_g, .dir_b = dir_b,
    .tr = tr, .tg = tg, .tb = tb
  };
}

static void draw_gsm_world_basis(struct swat3_canvas *c,
                                         const struct swat3_camera_basis *basis,
                                         const struct swat3_gsm *gsm,
                                         struct swat3_vec3 foot_pos,
                                         float yaw_rad, float scale_y,
                                         uint32_t tint_rgba,
                                         struct swat3_tex_cache *tc,
                                         swat3_gsm_tex_resolve_fn resolve_tex,
                                         void *resolve_user, const struct gsm_tilt *tilt)
{
  if (!c || !c->fb || !c->zb || !basis || !gsm || !gsm->pos || !gsm->tris || !gsm->corners)
    return;
  const struct swat3_camera_basis cb = *basis;
  struct swat3_camera_basis tri_cb = cb;
  tri_cb.ndlights = 0u; /* Dynamic lights are folded into the vertex colors. */
  const int gpu_dynamic = c->gpu_world && c->gpu_dynamic_active;
  if (c->gpu_queue_only && !gpu_dynamic) {
    GPU_DYNAMIC_WARN_ONCE();    c->gpu_dynamic_active = 0;
    return;
  }
  struct gsm_mesh_batch batch;
  batch.count = 0;
  struct gsm_raster_batch raster_batch = {.c = c, .cb = &tri_cb, .count = 0};

  float fx = cosf(yaw_rad), fz = sinf(yaw_rad);
  float cx_m = 0.5f * (gsm->bmin.x + gsm->bmax.x);
  float cz_m = 0.5f * (gsm->bmin.z + gsm->bmax.z);
  /* Positions are shared across triangles and UV seams. Cache their
   * camera coordinates and viewport tests for this draw of the posed mesh. */
  enum { MAX_CACHED_POSITIONS = 8192 };
  struct gsm_thread_scratch *scratch = gsm_scratch_get();
  struct gsm_camera_vertex *camera_vertices = scratch ? scratch->camera : NULL;
  const int cached = camera_vertices && gsm->npos && gsm->npos <= MAX_CACHED_POSITIONS;
  unsigned outside_mesh = 15u;
  int mesh_front = 0;
  if (cached) {
    const struct gsm_projection_job job = {
      c, &cb, gsm, foot_pos, fx, fz, cx_m, cz_m, scale_y, tilt, camera_vertices
    };
    gsm_project_rows(0, gsm->npos, (void *)&job);
    for (uint32_t i = 0; i < gsm->npos; i++) {
      outside_mesh &= camera_vertices[i].outside;
      mesh_front |= camera_vertices[i].pos.z >= camera_near;
    }
    if (!mesh_front)
      return;
  }
  const int hidden = cached && (outside_mesh || (!c->gpu_queue_only && gsm_behind_depth(c, &cb, camera_vertices, gsm->npos)));

  uint8_t mat_ready[64] = { 0 };
  const struct swat3_image *mat_tex[64] = { 0 };

  const struct gsm_world_shading shading = gsm_shading_init(&cb, gsm, tint_rgba);

  if (gpu_dynamic && !hidden && cached && gsm->ntris >= 512) {
    const size_t ntris = gsm->ntris;
    struct gsm_par_tri *out = ntris <= SIZE_MAX / sizeof *out
        ? malloc(ntris * sizeof *out) : NULL;
    if (out) {
      if (tc) {
        for (uint32_t t = 0; t < gsm->ntris; t++) {
          const uint32_t mid = gsm->tris[t].mat_id;
          if (mid < 64u && mid < gsm->ntex && !mat_ready[mid] && gsm->tex_names[mid][0]) {
            mat_tex[mid] = resolve_gsm_material(tc, gsm->tex_names[mid], resolve_tex, resolve_user);
            mat_ready[mid] = 1;
          }
        }
      }

      struct gsm_shade_job job = {
        .shading = &shading, .camera_vertices = camera_vertices, .mat_tex = mat_tex, .out = out
      };
      swat3_raster_parallel_rows(0, gsm->ntris, gsm_shade_tris_rows, &job);

      uint32_t first = 0, t;
      for (t = 0; t < gsm->ntris; t++) {
        if (!out[t].valid)
          continue;
        const uint32_t mid = gsm->tris[t].mat_id;
        if (batch.count && (batch.count == GSM_BATCH_VERTICES ||
                            batch.material != mid || batch.tex != out[t].tex) &&
            submit_gsm_parallel_batch(c, &tri_cb, &batch, &job, first, t) != 0)
          break;
        if (!batch.count) {
          first = t;
          batch.material = mid;
          batch.tex = out[t].tex;
        }
        memcpy(&batch.gpu[batch.count], out[t].v, sizeof out[t].v);
        batch.count += 3;
      }
      if (t == gsm->ntris)
        submit_gsm_parallel_batch(c, &tri_cb, &batch, &job, first, t);
      free(out);
      return;
    }
  }

  for (uint32_t t = 0; t < gsm->ntris; t++) {
    const struct swat3_gsm_tri *tri = &gsm->tris[t];
    const uint32_t mid = (uint32_t)tri->mat_id;
    /* Hidden triangles can only affect the first lookup of a material. */
    if (hidden && (!tc || mid >= 64u || mid >= gsm->ntex ||
                   mat_ready[mid] || !gsm->tex_names[mid][0]))
      continue;
    uint16_t cs[3] = { tri->c0, tri->c1, tri->c2 };
    if (cs[0] >= gsm->ncorners || cs[1] >= gsm->ncorners || cs[2] >= gsm->ncorners)
      continue;
    struct gsm_camera_vertex vertex[3];
    int front = 0, bad_pos = 0;
    unsigned outside = 15u;
    for (int k = 0; k < 3; k++) {
      const uint16_t pos = gsm->corners[cs[k]].pos_idx;
      if (pos >= gsm->npos) {
        bad_pos = 1;
        break;
      }
      vertex[k] = cached ? camera_vertices[pos]
                         : gsm_camera_vertex(c, &cb, gsm, gsm->pos[pos],
                                              foot_pos, fx, fz, cx_m, cz_m, scale_y, tilt);
      front |= vertex[k].pos.z >= camera_near;
      outside &= vertex[k].outside;
    }
    if (bad_pos || !front)
      continue;

    const struct swat3_image *tex = NULL;
    if (tc && mid < 64u && mid < gsm->ntex && gsm->tex_names[mid][0]) {
      if (!mat_ready[mid]) {
        mat_tex[mid] = resolve_gsm_material(tc, gsm->tex_names[mid], resolve_tex, resolve_user);
        mat_ready[mid] = 1;
      }
      tex = mat_tex[mid];
    }
    /* Preserve material lookup order even when a triangle is off screen. */
    if (hidden || outside)
      continue;

    struct cvtx cv[3];
    shade_gsm_triangle(&shading, cs, vertex, tex, mid, cv, NULL);
    if (gpu_dynamic) {
      const struct swat3_vec3 world_pos[] = {vertex[0].wpos, vertex[1].wpos, vertex[2].wpos};
      if (append_gsm_triangle(c, &tri_cb, &batch, cv, world_pos, tex, mid) != 0)
        return;
    } else {
      queue_gsm_raster(&raster_batch, cv, tex, SWAT3_FOREGROUND_OWNER);
    }
  }
  if (gpu_dynamic)
    submit_gsm_batch(c, &tri_cb, &batch, 0);
  else
    flush_gsm_raster(&raster_batch);
}

struct gsm_batch_output {
  size_t offset, count;
};
struct gsm_batch_bucket {
  const struct swat3_image *tex;
  size_t offset, count, next;
};

/* The render thread owns these buffers and waits for every batch job. */
static struct gsm_batch_output *batch_out;
static struct swat3_gpu_mesh_vtx *batch_verts, *packed_verts;
static const struct swat3_image **batch_tex;
static struct gsm_batch_bucket *batch_buckets;
static uint16_t *batch_bucket_ids;
static size_t batch_bucket_id_cap;
static size_t batch_out_cap, batch_vert_cap, batch_tex_cap, packed_vert_cap, batch_bucket_cap;
static int batch_atexit_registered;

static void gsm_batch_cleanup(void)
{
  free(batch_out);
  free(batch_verts);
  free(batch_tex);
  free(packed_verts);
  free(batch_buckets);
  free(batch_bucket_ids);
  batch_bucket_ids = NULL;
  batch_bucket_id_cap = 0;
}

static void *gsm_batch_reserve(void *buffer, size_t *cap, size_t need, size_t elem_size)
{
  if (need <= *cap) return buffer;
  const size_t max_cap = SIZE_MAX / elem_size;
  if (need > max_cap) return NULL;
  size_t new_cap = *cap <= max_cap / 2 ? *cap * 2 : max_cap;
  if (new_cap < need) new_cap = need;
  void *grown = realloc(buffer, new_cap * elem_size);
  if (grown) *cap = new_cap;
  return grown;
}

static size_t gsm_batch_bucket_index(const struct swat3_image *tex, size_t nbuckets)
{
  size_t i = 0;
  while (i < nbuckets && batch_buckets[i].tex != tex) ++i;
  return i;
}

struct gsm_batch_job {
  const struct swat3_canvas *c;
  const struct swat3_camera_basis *cb;
  const struct swat3_gpu_gsm_item *items;
  struct gsm_batch_output *out;
  struct swat3_gpu_mesh_vtx *verts;
  const struct swat3_image **tex;
};

static void gsm_batch_mesh(const struct gsm_batch_job *job, const struct swat3_gpu_gsm_item *item,
                           const struct swat3_camera_basis *cb, const struct swat3_gsm *gsm,
                           const struct swat3_image *const *textures,
                           struct gsm_camera_vertex *camera, struct gsm_batch_output *out)
{
  if (!gsm || !gsm->pos || !gsm->tris || !gsm->corners) return;
  const float fx = cosf(item->yaw_rad), fz = sinf(item->yaw_rad);
  const float cx = .5f * (gsm->bmin.x + gsm->bmax.x);
  const float cz = .5f * (gsm->bmin.z + gsm->bmax.z);
  const int cached = camera && gsm->npos <= 8192;
  if (cached) {
    const struct gsm_projection_job projection = {job->c, cb, gsm, item->foot_pos, fx, fz,
                                                   cx, cz, item->scale_y, NULL, camera};
    gsm_project_rows(0, gsm->npos, (void *)&projection);
  }
  const struct gsm_world_shading shading = gsm_shading_init(cb, gsm, item->tint_rgba);
  for (uint32_t t = 0; t < gsm->ntris; ++t) {
    const struct swat3_gsm_tri *tri = &gsm->tris[t];
    const uint16_t cs[3] = {tri->c0, tri->c1, tri->c2};
    struct gsm_camera_vertex v[3];
    unsigned outside = 15u;
    int front = 0, bad = 0;
    for (unsigned k = 0; k < 3; ++k) {
      if (cs[k] >= gsm->ncorners || gsm->corners[cs[k]].pos_idx >= gsm->npos) { bad = 1; break; }
      const uint16_t p = gsm->corners[cs[k]].pos_idx;
      v[k] = cached ? camera[p] : gsm_camera_vertex(job->c, cb, gsm, gsm->pos[p],
                                                      item->foot_pos, fx, fz, cx, cz,
                                                      item->scale_y, NULL);
      outside &= v[k].outside;
      front |= v[k].pos.z >= camera_near;
    }
    if (bad || outside || !front) continue;
    const struct swat3_image *tex = tri->mat_id < 64 ? textures[tri->mat_id] : NULL;
const size_t index = out->offset + out->count++;
job->tex[index] = tex;
struct cvtx cv[3];
shade_gsm_triangle(&shading, cs, v, tex, tri->mat_id,
                   job->c->gpu_queue_only ? NULL : cv, job->verts + index * 3);
if (!job->c->gpu_queue_only) {
  struct swat3_camera_basis tri_cb = *cb;
  tri_cb.ndlights = 0;
  draw_cam_poly((struct swat3_canvas *)job->c, &tri_cb, cv, 3, tex, NULL,
                SWAT3_FOREGROUND_OWNER, NULL, 0, 0.f);
}
  }
}

static void gsm_batch_worker(unsigned begin, unsigned end, void *arg)
{
  struct gsm_batch_job *job = arg;
  struct gsm_thread_scratch *scratch = gsm_scratch_get();
  struct gsm_camera_vertex *camera = scratch ? scratch->camera : NULL;
  struct swat3_vec3 *skin = scratch ? scratch->skin : malloc(sizeof scratch->skin);
  for (unsigned i = begin; i < end; ++i) {
    const struct swat3_gpu_gsm_item *item = &job->items[i];
    if (!item->gsm) continue;
    struct swat3_camera_basis cb = *job->cb;
    cb.actor_light = item->actor_light;
    struct swat3_gsm posed = *item->gsm;
    if (skin && item->pose_gsm && item->pose && item->pose_nbones >= item->pose_gsm->nbones &&
        item->pose_gsm->npos <= 8192 && item->pose_gsm->npos == posed.npos &&
        swat3_gsm_skin(item->pose_gsm, item->pose, skin, 8192) == 0) posed.pos = skin;
    else if (item->is_corpse_fallback) {
      if (!skin || !posed.pos || posed.npos > 8192) continue;
      for (uint32_t j = 0; j < posed.npos; ++j) {
        skin[j] = posed.pos[j];
        skin[j].y = posed.bmin.y + posed.pos[j].z - posed.bmin.z;
        skin[j].z = (posed.bmin.z + posed.bmax.z) * .5f + posed.pos[j].y - posed.bmin.y;
      }
      posed.pos = skin;
    }
    gsm_batch_mesh(job, item, &cb, &posed, item->mat_tex, camera, &job->out[i]);
    if (skin && item->attach_item && item->pose_gsm && item->pose &&
        item->pose_nbones >= item->pose_gsm->nbones && item->attach_grip[0] &&
        item->attach_item->npos <= 8192) {
      char grip[sizeof item->attach_grip + 1];
      memcpy(grip, item->attach_grip, sizeof item->attach_grip);
      grip[sizeof item->attach_grip] = 0;
      int result = item->attach_preinverted
        ? swat3_gsm_attach_preinverted(item->pose_gsm, item->pose, item->attach_item, grip, skin, 8192)
        : swat3_gsm_attach(item->pose_gsm, item->pose, item->attach_item, grip, skin, 8192);
      if (!result) {
        struct swat3_gsm attached = *item->attach_item;
        attached.pos = skin; attached.bmin = item->pose_gsm->bmin; attached.bmax = item->pose_gsm->bmax;
        gsm_batch_mesh(job, item, &cb, &attached, item->attach_tex, camera, &job->out[i]);
      }
    }
  }
  if (!scratch) free(skin);
}

void swat3_canvas_draw_gsm_world_batch(struct swat3_canvas *c,
                                       const struct swat3_camera_basis *cb,
                                       const struct swat3_gpu_gsm_item *items, size_t nitems)
{
  if (!c || !cb || !items || !nitems || !c->gpu_world || !c->gpu_dynamic_active) return;
  if (nitems > UINT_MAX) goto fail;
  if (!batch_atexit_registered) {
    if (atexit(gsm_batch_cleanup) != 0) goto fail;
    batch_atexit_registered = 1;
  }
  struct gsm_batch_output *out = gsm_batch_reserve(batch_out, &batch_out_cap, nitems, sizeof *out);
  if (!out) goto fail;
  batch_out = out;
  size_t total = 0;
  for (size_t i = 0; i < nitems; ++i) {
    out[i] = (struct gsm_batch_output){.offset = total};
    const size_t n = items[i].gsm ? items[i].gsm->ntris : 0;
    const size_t attached = items[i].attach_item ? items[i].attach_item->ntris : 0;
    if (n > SIZE_MAX - total || attached > SIZE_MAX - total - n) goto fail;
    total += n + attached;
  }
  if (!total) return;
  if (total > SIZE_MAX / (3 * sizeof *batch_verts)) goto fail;
  struct swat3_gpu_mesh_vtx *verts = gsm_batch_reserve(batch_verts, &batch_vert_cap,
                                                      total * 3, sizeof *verts);
  if (!verts) goto fail;
  batch_verts = verts;
  const struct swat3_image **tex = gsm_batch_reserve(batch_tex, &batch_tex_cap, total, sizeof *tex);
  if (!tex) goto fail;
  batch_tex = tex;
  struct gsm_batch_job job = {c, cb, items, out, verts, tex};
  if (!c->gpu_queue_only || (nitems == 1 && total < 512)) gsm_batch_worker(0, (unsigned)nitems, &job);
  else swat3_raster_parallel_for((unsigned)nitems, gsm_batch_worker, &job);
  if (!c->gpu_queue_only || !c->gpu_dynamic_active) return;

  uint16_t *ids = gsm_batch_reserve(batch_bucket_ids, &batch_bucket_id_cap, total, sizeof *ids);
  if (!ids) goto fail;
  batch_bucket_ids = ids;

  size_t nbuckets = 0;
  uint16_t htab[256];
  memset(htab, 0xFF, sizeof htab);
  size_t last_b = SIZE_MAX;
  const struct swat3_image *last_tex = NULL;
  for (size_t i = 0; i < nitems; ++i) {
    const size_t end = out[i].offset + out[i].count;
    for (size_t j = out[i].offset; j < end; ++j) {
      size_t b;
      size_t hslot = 0;
      if (last_b != SIZE_MAX && tex[j] == last_tex) {
        b = last_b;
      } else if (nbuckets < 192) {
        hslot = (size_t)(((uint64_t)(uintptr_t)tex[j] * UINT64_C(11400714819323198485)) >> 56);
        while (htab[hslot] != UINT16_MAX && batch_buckets[htab[hslot]].tex != tex[j])
          hslot = (hslot + 1u) & 255u;
        b = htab[hslot] == UINT16_MAX ? nbuckets : htab[hslot];
      } else {
        b = gsm_batch_bucket_index(tex[j], nbuckets);
      }
      if (b == nbuckets) {
        if (nbuckets >= 65534) goto fail;
        struct gsm_batch_bucket *buckets = gsm_batch_reserve(batch_buckets, &batch_bucket_cap,
                                                             nbuckets + 1, sizeof *buckets);
        if (!buckets) goto fail;
        batch_buckets = buckets;
        if (nbuckets < 192) htab[hslot] = (uint16_t)b;
        batch_buckets[nbuckets++] = (struct gsm_batch_bucket){.tex = tex[j]};
      }
      last_tex = tex[j];
      last_b = b;
      batch_bucket_ids[j] = (uint16_t)b;
      ++batch_buckets[b].count;
    }
  }
  size_t packed_count = 0;
  for (size_t b = 0; b < nbuckets; ++b) {
    batch_buckets[b].next = batch_buckets[b].offset = packed_count;
    packed_count += batch_buckets[b].count;
  }
  if (!packed_count) return;
  struct swat3_gpu_mesh_vtx *packed = gsm_batch_reserve(packed_verts, &packed_vert_cap,
                                                       packed_count * 3, sizeof *packed);
  if (!packed) goto fail;
  packed_verts = packed;
  for (size_t i = 0; i < nitems; ++i) {
    const size_t end = out[i].offset + out[i].count;
    for (size_t j = out[i].offset; j < end;) {
      const uint16_t b = batch_bucket_ids[j];
      size_t run_end = j + 1;
      while (run_end < end && batch_bucket_ids[run_end] == b) ++run_end;
      const size_t run_len = run_end - j;
      struct gsm_batch_bucket *bucket = &batch_buckets[b];
      memcpy(packed + bucket->next * 3, verts + j * 3, run_len * 3 * sizeof *packed);
      bucket->next += run_len;
      j = run_end;
    }
  }
  for (size_t b = 0; b < nbuckets && c->gpu_dynamic_active; ++b) {
    const struct gsm_batch_bucket *bucket = &batch_buckets[b];
    if (swat3_gpu_world_queue_tris(c->gpu_world, packed + bucket->offset * 3, bucket->count * 3,
                                   bucket->tex, SWAT3_GPU_BLEND_OPAQUE, 1, 0) != 0)
      goto fail;
  }
  return;

fail:
  GPU_DYNAMIC_WARN_ONCE();  c->gpu_dynamic_active = 0;
}

void swat3_canvas_draw_gsm_world_skinned(struct swat3_canvas *c,
                                         const struct swat3_camera *cam,
                                         const struct swat3_gsm *gsm,
                                         struct swat3_vec3 foot_pos,
                                         float yaw_rad, float scale_y,
                                         uint32_t tint_rgba,
                                         struct swat3_tex_cache *tc,
                                         swat3_gsm_tex_resolve_fn resolve_tex,
                                         void *resolve_user)
{
  if (!c || !cam)
    return;
  struct swat3_camera_basis cb;
  swat3_camera_basis_init(c, cam, &cb);
  draw_gsm_world_basis(c, &cb, gsm, foot_pos, yaw_rad, scale_y, tint_rgba,
                       tc, resolve_tex, resolve_user, NULL);
}

void swat3_canvas_draw_gsm_world_ragdoll(struct swat3_canvas *c,
                                        const struct swat3_camera *cam,
                                        const struct swat3_gsm *gsm,
                                        struct swat3_vec3 pelvis_pos,
                                        float yaw_rad, float pitch_rad, float roll_rad,
                                        uint32_t tint_rgba,
                                        struct swat3_tex_cache *tc,
                                        swat3_gsm_tex_resolve_fn resolve_tex,
                                        void *resolve_user)
{
  if (!c || !cam)
    return;
  struct swat3_camera_basis cb;
  swat3_camera_basis_init(c, cam, &cb);
  const struct gsm_tilt tilt = { cosf(pitch_rad), sinf(pitch_rad),
                                cosf(roll_rad), sinf(roll_rad) };
  draw_gsm_world_basis(c, &cb, gsm, pelvis_pos, yaw_rad, 1.f, tint_rgba,
                       tc, resolve_tex, resolve_user, &tilt);
}

void swat3_canvas_draw_gsm_world_basis(struct swat3_canvas *c,
                                       const struct swat3_camera_basis *cb,
                                       const struct swat3_gsm *gsm,
                                       struct swat3_vec3 foot_pos,
                                       float yaw_rad, float scale_y,
                                       uint32_t tint_rgba,
                                       struct swat3_tex_cache *tc,
                                       swat3_gsm_tex_resolve_fn resolve_tex,
                                       void *resolve_user)
{
  if (!c || !c->fb || !c->zb || !cb || !gsm ||
      !c->w || !c->h || c->w > INT_MAX || c->h > INT_MAX ||
      (size_t)c->w > SIZE_MAX / sizeof *c->fb / c->h ||
      !(cb->focal_x > 0.f) || !isfinite(cb->focal_x) ||
      !(cb->focal_y > 0.f) || !isfinite(cb->focal_y))
    return;
  draw_gsm_world_basis(c, cb, gsm, foot_pos, yaw_rad, scale_y, tint_rgba,
                       tc, resolve_tex, resolve_user, NULL);
}

void swat3_canvas_draw_gsm_world(struct swat3_canvas *c,
                                 const struct swat3_camera *cam,
                                 const struct swat3_gsm *gsm,
                                 struct swat3_vec3 foot_pos,
                                 float yaw_rad, float scale_y,
                                 uint32_t tint_rgba,
                                 struct swat3_tex_cache *tc)
{
  swat3_canvas_draw_gsm_world_skinned(c, cam, gsm, foot_pos, yaw_rad, scale_y,
                                      tint_rgba, tc, NULL, NULL);
}

void swat3_canvas_draw_gsm_viewmodel_lit(struct swat3_canvas *c,
                                         const struct swat3_gsm *gsm,
                                         float bob_x, float bob_y,
                                         float recoil, float length,
                                         struct swat3_vec3 render_offset,
                                         float muzzle_flash,
                                         const struct swat3_actor_light *light,
                                         int flashlight_on,
                                         struct swat3_tex_cache *tc)
{
  if (!c || !c->fb || !c->zb || !gsm || !gsm->pos || !gsm->tris || !gsm->corners)
    return;
  const int gpu_dynamic = c->gpu_world && c->gpu_dynamic_active;
  if (c->gpu_queue_only && !gpu_dynamic) {
    GPU_DYNAMIC_WARN_ONCE();    c->gpu_dynamic_active = 0;
    return;
  }
  if (!c->gpu_queue_only)
    memset(c->zb, 0, (size_t)c->w * c->h * sizeof *c->zb);

  struct swat3_camera vcam;
  memset(&vcam, 0, sizeof vcam);
  vcam.yaw_rad = 1.5707963f; /* +Z forward */
  vcam.fov_y_deg = 60.0f;
  struct swat3_camera_basis cb;
  swat3_camera_basis_init(c, &vcam, &cb);

  float env_r = 1.0f, env_g = 1.0f, env_b = 1.02f;
  if (light && light->active) {
    float rr = (light->amb_r + light->dir_r * 0.75f) * (1.0f / 215.0f);
    float rg = (light->amb_g + light->dir_g * 0.75f) * (1.0f / 215.0f);
    float rb = (light->amb_b + light->dir_b * 0.75f) * (1.0f / 215.0f);
    float fl_bounce = flashlight_on ? 0.24f : 0.0f;
    env_r = fminf(1.12f, 0.36f + 0.68f * rr + fl_bounce);
    env_g = fminf(1.12f, 0.36f + 0.68f * rg + fl_bounce * 0.96f);
    env_b = fminf(1.14f, 0.38f + 0.68f * rb + fl_bounce * 0.88f);
  }

  enum { VM_MAT_CACHE = 64 };
  const struct swat3_image *mat_tex[VM_MAT_CACHE] = {0};
  uint8_t mat_ready[VM_MAT_CACHE] = {0};
  struct gsm_mesh_batch batch;
  batch.count = 0;
  struct gsm_raster_batch raster_batch = {.c = c, .cb = &cb, .count = 0};

  for (uint32_t t = 0; t < gsm->ntris; t++) {
    const struct swat3_gsm_tri *tri = &gsm->tris[t];
    const struct swat3_image *tex = NULL;
    if (tc && tri->mat_id < gsm->ntex && gsm->tex_names[tri->mat_id][0]) {
      if (tri->mat_id < VM_MAT_CACHE) {
        if (!mat_ready[tri->mat_id]) {
          mat_tex[tri->mat_id] = swat3_tex_cache_get(tc, gsm->tex_names[tri->mat_id], 0);
          mat_ready[tri->mat_id] = 1u;
        }
        tex = mat_tex[tri->mat_id];
      } else {
        tex = swat3_tex_cache_get(tc, gsm->tex_names[tri->mat_id], 0);
      }
    }

    uint16_t cs[3] = { tri->c0, tri->c1, tri->c2 };
    if (cs[0] >= gsm->ncorners || cs[1] >= gsm->ncorners || cs[2] >= gsm->ncorners)
      continue;
    if (gsm->corners[cs[0]].pos_idx >= gsm->npos ||
        gsm->corners[cs[1]].pos_idx >= gsm->npos ||
        gsm->corners[cs[2]].pos_idx >= gsm->npos)
      continue;
    struct cvtx cv[3];
    float gp_z[3];
    for (int k = 0; k < 3; k++) {
      const struct swat3_gsm_corner *cor = &gsm->corners[cs[k]];
      struct swat3_vec3 gp = gsm->pos[cor->pos_idx];
      gp_z[k] = gp.z;
      /* Place weapon in lower-right shoulder stance pointing toward crosshair */
      float x = 5.4f + gp.x * 0.85f + bob_x - (-gp.y) * 0.14f;
      float y = -5.6f + gp.z * 0.85f + bob_y + recoil * 1.4f + (-gp.y) * 0.06f;
      float z = 8.0f + (-gp.y) * 0.82f - recoil * 2.5f;
      if (z < 3.0f)
        z = 3.0f;
      cv[k].cx = x;
      cv[k].cy = y;
      cv[k].cz = z;
      if (gsm->uvs && cor->uv_idx < gsm->nuvs) {
        cv[k].u = gsm->uvs[cor->uv_idx].u;
        cv[k].v = gsm->uvs[cor->uv_idx].v;
      } else {
        cv[k].u = cv[k].v = 0.0f;
      }
    }
    struct swat3_vec3 e1 = { cv[1].cx - cv[0].cx, cv[1].cy - cv[0].cy, cv[1].cz - cv[0].cz };
    struct swat3_vec3 e2 = { cv[2].cx - cv[0].cx, cv[2].cy - cv[0].cy, cv[2].cz - cv[0].cz };
    struct swat3_vec3 cn = {
      e1.y * e2.z - e1.z * e2.y,
      e1.z * e2.x - e1.x * e2.z,
      e1.x * e2.y - e1.y * e2.x
    };
    float nlen = sqrtf(cn.x * cn.x + cn.y * cn.y + cn.z * cn.z);
    float facet = 0.82f;
    if (nlen > 1e-5f) {
      cn.x /= nlen; cn.y /= nlen; cn.z /= nlen;
      if (cn.x * cv[0].cx + cn.y * cv[0].cy + cn.z * cv[0].cz > 0.0f) {
        cn.x = -cn.x; cn.y = -cn.y; cn.z = -cn.z;
      }
      float nd = fmaxf(0.0f, -0.35f * cn.x + 0.78f * cn.y - 0.52f * cn.z);
      facet = 0.56f + 0.54f * nd;
    }
    for (int k = 0; k < 3; k++) {
      float base = (192.0f + gp_z[k] * 4.0f) * facet;
      float flash_add = 68.0f * muzzle_flash;
      float sr = fminf(255.0f, fmaxf(44.0f, base * env_r + flash_add));
      float sg = fminf(255.0f, fmaxf(44.0f, base * env_g + flash_add * 0.88f));
      float sb_v = fminf(255.0f, fmaxf(48.0f, base * env_b + flash_add * 0.62f));
      if (!tex) {
        uint32_t flat = (tri->mat_id < 64u && gsm->mat_rgba[tri->mat_id])
                      ? gsm->mat_rgba[tri->mat_id] : 0x383d44ffu;
        cv[k].r = sr * (float)((flat >> 24) & 0xffu) / 255.0f;
        cv[k].g = sg * (float)((flat >> 16) & 0xffu) / 255.0f;
        cv[k].b = sb_v * (float)((flat >> 8)  & 0xffu) / 255.0f;
      } else {
        cv[k].r = sr; cv[k].g = sg; cv[k].b = sb_v;
      }
    }
    if (gpu_dynamic) {
      if (append_gsm_triangle(c, &cb, &batch, cv, NULL, tex, tri->mat_id) != 0)
        return;
    } else {
      queue_gsm_raster(&raster_batch, cv, tex, UINT32_MAX);
    }
  }
  if (gpu_dynamic)
    submit_gsm_batch(c, &cb, &batch, 1);
  else
    flush_gsm_raster(&raster_batch);

  if (!c->gpu_queue_only && muzzle_flash > 0.f) {
    float barrel = fmaxf(-gsm->bmin.y, length - render_offset.z);
    float x = 5.4f + bob_x - barrel * 0.14f + render_offset.x;
    float y = -5.6f + bob_y + recoil * 1.4f + barrel * 0.06f + render_offset.y;
    float z = fmaxf(3.f, 8.f + barrel * 0.82f - recoil * 2.5f);
    int mx = (int)(cb.half_w + x * cb.focal_x / z);
    int my = (int)(cb.half_h - y * cb.focal_y / z);
    const float flash_mul = fminf(muzzle_flash, 2.f);
    const struct swat3_image *blast = tc
        ? swat3_tex_cache_get_asset(tc, NULL, "SWATDATA/Textures/GlobalSprites/9mm_blastB.bmp", 1)
        : NULL;
    if (!blast && tc)
      blast = swat3_tex_cache_get_asset(tc, NULL, "SWATDATA/Textures/GlobalSprites/9mm_blastB.tga", 1);
    if (blast && blast->px && blast->w && blast->h) {
      const int dw = (int)fmaxf(4.f, c->h * 0.16f * flash_mul);
      const int dh = (int)fmaxf(4.f, (float)dw * (float)blast->h / (float)blast->w);
      const int x0 = mx - dw / 2, y0 = my - dh / 2;
      const unsigned intensity = (unsigned)(fminf(1.f, 0.75f * flash_mul) * 255.f);
      for (int py = 0; py < dh; py++) {
        const int dy = y0 + py;
        if (dy < 0 || dy >= (int)c->h)
          continue;
        const unsigned sy = (unsigned)py * blast->h / (unsigned)dh;
        uint32_t *drow = c->fb + (size_t)dy * c->w;
        const uint32_t *srow = blast->px + (size_t)sy * blast->w;
        for (int px_i = 0; px_i < dw; px_i++) {
          const int dx = x0 + px_i;
          if (dx < 0 || dx >= (int)c->w)
            continue;
          const uint32_t sp = srow[(unsigned)px_i * blast->w / (unsigned)dw];
          const unsigned sa = ((sp & 0xffu) * intensity + 127u) / 255u;
          if (sa)
            drow[dx] = add_decal_px(drow[dx], (sp >> 24) & 0xffu,
                                    (sp >> 16) & 0xffu, (sp >> 8) & 0xffu, sa);
        }
      }
    } else {
      int r = (int)fmaxf(1.f, c->h * 0.055f * flash_mul);
      swat3_canvas_fill_rect(c, mx - r * 2, my - r / 3, r * 4, (r * 2) / 3, 0xffd860c0u);
      swat3_canvas_fill_rect(c, mx - r / 3, my - r * 2, (r * 2) / 3, r * 4, 0xfff090c0u);
      swat3_canvas_fill_rect(c, mx - r, my - r, r * 2, r * 2, 0xffffe0d8u);
    }
  }
}

static void draw_swat4_vm_gsm(struct swat3_canvas *c,
                               const struct swat3_camera_basis *cb,
                               const struct swat3_gsm *gsm,
                               float env_r, float env_g, float env_b,
                               float muzzle_flash, float gpu_sx, float gpu_sy,
                               struct swat3_tex_cache *tc)
{
  if (!gsm || !gsm->pos || !gsm->tris || !gsm->corners)
    return;
  enum { VM_MAT_CACHE = 64 };
  const struct swat3_image *mat_tex[VM_MAT_CACHE] = {0};
  uint8_t mat_ready[VM_MAT_CACHE] = {0};
  const int gpu_dynamic = c->gpu_world && c->gpu_dynamic_active;
  if (c->gpu_queue_only && !gpu_dynamic) {
    GPU_DYNAMIC_WARN_ONCE();    c->gpu_dynamic_active = 0;
    return;
  }
  struct gsm_mesh_batch batch;
  batch.count = 0;

  for (uint32_t t = 0; t < gsm->ntris; t++) {
    const struct swat3_gsm_tri *tri = &gsm->tris[t];
    const struct swat3_image *tex = NULL;
    if (tc && tri->mat_id < gsm->ntex && gsm->tex_names[tri->mat_id][0]) {
      if (tri->mat_id < VM_MAT_CACHE) {
        if (!mat_ready[tri->mat_id]) {
          mat_tex[tri->mat_id] = swat3_tex_cache_get(tc, gsm->tex_names[tri->mat_id], 0);
          mat_ready[tri->mat_id] = 1u;
        }
        tex = mat_tex[tri->mat_id];
      } else {
        tex = swat3_tex_cache_get(tc, gsm->tex_names[tri->mat_id], 0);
      }
    }

    uint16_t cs[3] = { tri->c0, tri->c1, tri->c2 };
    if (cs[0] >= gsm->ncorners || cs[1] >= gsm->ncorners || cs[2] >= gsm->ncorners)
      continue;
    if (gsm->corners[cs[0]].pos_idx >= gsm->npos ||
        gsm->corners[cs[1]].pos_idx >= gsm->npos ||
        gsm->corners[cs[2]].pos_idx >= gsm->npos)
      continue;
    struct cvtx cv[3];
    for (int k = 0; k < 3; k++) {
      const struct swat3_gsm_corner *cor = &gsm->corners[cs[k]];
      struct swat3_vec3 gp = gsm->pos[cor->pos_idx];
      cv[k].cx = gp.x;
      cv[k].cy = gp.y;
      cv[k].cz = gp.z;
      if (gsm->uvs && cor->uv_idx < gsm->nuvs) {
        cv[k].u = gsm->uvs[cor->uv_idx].u;
        cv[k].v = gsm->uvs[cor->uv_idx].v;
      } else {
        cv[k].u = cv[k].v = 0.0f;
      }
    }
    struct swat3_vec3 e1 = { cv[1].cx - cv[0].cx, cv[1].cy - cv[0].cy, cv[1].cz - cv[0].cz };
    struct swat3_vec3 e2 = { cv[2].cx - cv[0].cx, cv[2].cy - cv[0].cy, cv[2].cz - cv[0].cz };
    struct swat3_vec3 cn = {
      e1.y * e2.z - e1.z * e2.y,
      e1.z * e2.x - e1.x * e2.z,
      e1.x * e2.y - e1.y * e2.x
    };
    float nlen = sqrtf(cn.x * cn.x + cn.y * cn.y + cn.z * cn.z);
    float facet = 0.82f;
    if (nlen > 1e-5f) {
      cn.x /= nlen; cn.y /= nlen; cn.z /= nlen;
      if (cn.x * cv[0].cx + cn.y * cv[0].cy + cn.z * cv[0].cz > 0.0f) {
        cn.x = -cn.x; cn.y = -cn.y; cn.z = -cn.z;
      }
      float nd = fmaxf(0.0f, -0.35f * cn.x + 0.78f * cn.y - 0.52f * cn.z);
      facet = 0.56f + 0.54f * nd;
    }
    for (int k = 0; k < 3; k++) {
      float base = (192.0f + fmaxf(-12.0f, fminf(8.0f, cv[k].cy)) * 2.5f) * facet;
      float flash_add = 68.0f * muzzle_flash;
      float sr = fminf(255.0f, fmaxf(44.0f, base * env_r + flash_add));
      float sg = fminf(255.0f, fmaxf(44.0f, base * env_g + flash_add * 0.88f));
      float sb_v = fminf(255.0f, fmaxf(48.0f, base * env_b + flash_add * 0.62f));
      if (!tex) {
        uint32_t flat = (tri->mat_id < 64u && gsm->mat_rgba[tri->mat_id])
                      ? gsm->mat_rgba[tri->mat_id] : 0x383d44ffu;
        cv[k].r = sr * (float)((flat >> 24) & 0xffu) / 255.0f;
        cv[k].g = sg * (float)((flat >> 16) & 0xffu) / 255.0f;
        cv[k].b = sb_v * (float)((flat >> 8)  & 0xffu) / 255.0f;
      } else {
        cv[k].r = sr; cv[k].g = sg; cv[k].b = sb_v;
      }
    }
    if (gpu_dynamic) {
      struct cvtx cv_gpu[3];
      memcpy(cv_gpu, cv, sizeof cv_gpu);
      for (int k = 0; k < 3; k++) {
        cv_gpu[k].cx *= gpu_sx;
        cv_gpu[k].cy *= gpu_sy;
      }
      if (append_gsm_triangle(c, cb, &batch, cv_gpu, NULL, tex, tri->mat_id) != 0)
        return;
      /* Queue failures draw with the viewmodel basis and unscaled coordinates. */
      memcpy(&batch.cpu[batch.count - 3u], cv, sizeof cv);
    } else {
      draw_cam_poly(c, cb, cv, 3, tex, NULL, UINT32_MAX, NULL, 0, 0.f);
    }
  }
  if (gpu_dynamic)
    submit_gsm_batch(c, cb, &batch, 1);
}

void swat3_canvas_draw_swat4_viewmodel_lit(struct swat3_canvas *c,
                                           const struct swat3_camera *world_cam,
                                           const struct swat3_gsm *hand_gsm,
                                           const struct swat3_gsm *wpn_gsm,
                                           struct swat3_vec3 muzzle_cam,
                                           float muzzle_flash,
                                           const struct swat3_actor_light *light,
                                           int flashlight_on,
                                           struct swat3_tex_cache *tc)
{
  if (!c || !c->fb || !c->zb || !c->w || !c->h)
    return;
  if (!c->gpu_queue_only)
    memset(c->zb, 0, (size_t)c->w * c->h * sizeof *c->zb);

  struct swat3_camera vcam;
  memset(&vcam, 0, sizeof vcam);
  vcam.yaw_rad = 1.5707963f;
  /* SwatPawn.ini FirstPersonFOV is horizontal. */
  vcam.fov_y_deg = 2.0f * atanf(tanf(85.0f * 0.5f * 3.14159265f / 180.0f) *
                                ((float)c->h / (float)c->w)) * (180.0f / 3.14159265f);
  struct swat3_camera_basis cb;
  swat3_camera_basis_init(c, &vcam, &cb);
  float gpu_sx = 1.0f, gpu_sy = 1.0f;
  if (c->gpu_world && c->gpu_dynamic_active && world_cam) {
    struct swat3_camera_basis wcb;
    swat3_camera_basis_init(c, world_cam, &wcb);
    gpu_sx = cb.focal_x / wcb.focal_x;
    gpu_sy = cb.focal_y / wcb.focal_y;
  }

  float env_r = 1.0f, env_g = 1.0f, env_b = 1.02f;
  if (light && light->active) {
    float rr = (light->amb_r + light->dir_r * 0.75f) * (1.0f / 215.0f);
    float rg = (light->amb_g + light->dir_g * 0.75f) * (1.0f / 215.0f);
    float rb = (light->amb_b + light->dir_b * 0.75f) * (1.0f / 215.0f);
    float fl_bounce = flashlight_on ? 0.24f : 0.0f;
    env_r = fminf(1.12f, 0.36f + 0.68f * rr + fl_bounce);
    env_g = fminf(1.12f, 0.36f + 0.68f * rg + fl_bounce * 0.96f);
    env_b = fminf(1.14f, 0.38f + 0.68f * rb + fl_bounce * 0.88f);
  }
  draw_swat4_vm_gsm(c, &cb, hand_gsm, env_r, env_g, env_b, muzzle_flash, gpu_sx, gpu_sy, tc);
  draw_swat4_vm_gsm(c, &cb, wpn_gsm, env_r, env_g, env_b, muzzle_flash, gpu_sx, gpu_sy, tc);

  if (!c->gpu_queue_only && muzzle_flash > 0.f && muzzle_cam.z > 2.5f) {
    int mx = (int)(cb.half_w + muzzle_cam.x * cb.focal_x / muzzle_cam.z);
    int my = (int)(cb.half_h - muzzle_cam.y * cb.focal_y / muzzle_cam.z);
    const float flash_mul = fminf(muzzle_flash, 2.f);
    const struct swat3_image *blast = tc
        ? swat3_tex_cache_get_swat4_ui(tc, "SwatFXtex", "MuzzleFlashFront") : NULL;
    if (!blast && tc)
      blast = swat3_tex_cache_get_swat4_ui(tc, "SwatFXtex", "MuzzleFlash");
    if (!blast && tc)
      blast = swat3_tex_cache_get_asset(tc, NULL, "SWATDATA/Textures/GlobalSprites/9mm_blastB.bmp", 1);
    if (!blast && tc)
      blast = swat3_tex_cache_get_asset(tc, NULL, "SWATDATA/Textures/GlobalSprites/9mm_blastB.tga", 1);
    if (blast && blast->px && blast->w && blast->h) {
      const int dw = (int)fmaxf(4.f, c->h * 0.16f * flash_mul);
      const int dh = (int)fmaxf(4.f, (float)dw * (float)blast->h / (float)blast->w);
      const int x0 = mx - dw / 2, y0 = my - dh / 2;
      const unsigned intensity = (unsigned)(fminf(1.f, 0.75f * flash_mul) * 255.f);
      for (int py = 0; py < dh; py++) {
        const int dy = y0 + py;
        if (dy < 0 || dy >= (int)c->h)
          continue;
        const unsigned sy = (unsigned)py * blast->h / (unsigned)dh;
        uint32_t *drow = c->fb + (size_t)dy * c->w;
        const uint32_t *srow = blast->px + (size_t)sy * blast->w;
        for (int px_i = 0; px_i < dw; px_i++) {
          const int dx = x0 + px_i;
          if (dx < 0 || dx >= (int)c->w)
            continue;
          const uint32_t sp = srow[(unsigned)px_i * blast->w / (unsigned)dw];
          const unsigned sa = ((sp & 0xffu) * intensity + 127u) / 255u;
          if (sa)
            drow[dx] = add_decal_px(drow[dx], (sp >> 24) & 0xffu,
                                    (sp >> 16) & 0xffu, (sp >> 8) & 0xffu, sa);
        }
      }
    } else {
      int r = (int)fmaxf(1.f, c->h * 0.055f * flash_mul);
      swat3_canvas_fill_rect(c, mx - r * 2, my - r / 3, r * 4, (r * 2) / 3, 0xffd860c0u);
      swat3_canvas_fill_rect(c, mx - r / 3, my - r * 2, (r * 2) / 3, r * 4, 0xfff090c0u);
      swat3_canvas_fill_rect(c, mx - r, my - r, r * 2, r * 2, 0xffffe0d8u);
    }
  }
}

void swat3_canvas_draw_gsm_viewmodel(struct swat3_canvas *c,
                                     const struct swat3_gsm *gsm,
                                     float bob_x, float bob_y,
                                     float recoil, float length,
                                     struct swat3_vec3 render_offset,
                                     float muzzle_flash,
                                     struct swat3_tex_cache *tc)
{
  swat3_canvas_draw_gsm_viewmodel_lit(c, gsm, bob_x, bob_y, recoil, length,
                                      render_offset, muzzle_flash, NULL, 0, tc);
}

void swat3_canvas_apply_brightness(struct swat3_canvas *c, int brightness)
{
  if (!c || !c->fb || brightness == 0)
    return;
  if (brightness < -50) brightness = -50;
  else if (brightness > 50) brightness = 50;
  const float gamma = powf(2.0f, -(float)brightness / 50.0f);
  uint8_t lut[256];
  lut[0] = 0u;
  lut[255] = 255u;
  for (int i = 1; i < 255; i++) {
    int v = (int)lroundf(255.0f * powf((float)i / 255.0f, gamma));
    if (v < 0) v = 0; else if (v > 255) v = 255;
    lut[i] = (uint8_t)v;
  }
  const size_t n = (size_t)c->w * c->h;
  for (size_t i = 0; i < n; i++) {
    const uint32_t px = c->fb[i];
    c->fb[i] = ((uint32_t)lut[(px >> 24) & 0xffu] << 24) |
               ((uint32_t)lut[(px >> 16) & 0xffu] << 16) |
               ((uint32_t)lut[(px >> 8) & 0xffu] << 8) |
               (px & 0xffu);
  }
}

/* ---- 2D UI & HUD primitives + 8x8 ASCII bitmap font --------------------- */

static inline uint32_t blend_pre_rgb(uint32_t dst, uint32_t src_rb, uint32_t src_g,
                                     uint32_t inverse)
{
  /* Red and blue each occupy a 16-bit lane. For these products,
   * floor(x / 255) equals (x + 1 + (x >> 8)) >> 8. */
  const uint32_t lanes = 0x00ff00ffu;
  uint32_t rb = src_rb + ((dst >> 8) & lanes) * inverse;
  rb += 0x00010001u + ((rb >> 8) & lanes);
  const uint32_t green = src_g + ((dst >> 16) & 255u) * inverse;
  return (rb & 0xff00ff00u) | (((green + 1u + (green >> 8)) >> 8) << 16) | 255u;
}

static inline uint32_t blend_over_alpha(uint32_t dst, uint32_t src)
{
  const uint32_t a = src & 0xffu, da = dst & 0xffu;
  if (a == 0u)
    return dst;
  if (a == 255u || da == 0u)
    return src;
  const uint32_t lanes = 0x00ff00ffu;
  if (da == 255u)
    return blend_pre_rgb(dst, ((src >> 8) & lanes) * a,
                         ((src >> 16) & 255u) * a, 255u - a);
  const uint32_t back = (da * (255u - a) + 127u) / 255u;
  const uint32_t out_a = a + back;
  uint32_t out = out_a;
  for (unsigned shift = 8; shift <= 24; shift += 8) {
    const uint32_t sc = (src >> shift) & 255u, dc = (dst >> shift) & 255u;
    out |= ((sc * a + dc * back + out_a / 2u) / out_a) << shift;
  }
  return out;
}

static uint32_t blend_px(uint32_t dst, uint32_t src)
{
  return blend_over_alpha(dst, src);
}

void swat3_canvas_fill_rect(struct swat3_canvas *c, int x, int y, int w, int h,
                            uint32_t rgba)
{
  const uint32_t a = rgba & 0xffu;
  /* Matches blend_px: alpha == 0 leaves dst unchanged. */
  if (a == 0u || !c || !c->fb || !c->w || !c->h || w <= 0 || h <= 0)
    return;
  const int64_t right = (int64_t)x + w;
  const int64_t bottom = (int64_t)y + h;
  if ((int64_t)x >= (int64_t)c->w || (int64_t)y >= (int64_t)c->h ||
      right <= 0 || bottom <= 0)
    return;
  const unsigned x0 = x < 0 ? 0u : (unsigned)x;
  const unsigned y0 = y < 0 ? 0u : (unsigned)y;
  const unsigned x1 = right > (int64_t)c->w ? c->w : (unsigned)right;
  const unsigned y1 = bottom > (int64_t)c->h ? c->h : (unsigned)bottom;
  if (x0 >= x1 || y0 >= y1)
    return;
  if (a == 255u) {
    for (unsigned py = y0; py < y1; py++) {
      uint32_t *row = c->fb + (size_t)py * c->w;
      for (unsigned px = x0; px < x1; px++)
        row[px] = rgba;
    }
    return;
  }
  if (c->hud_overlay_only) {
    for (unsigned py = y0; py < y1; py++) {
      uint32_t *row = c->fb + (size_t)py * c->w;
      for (unsigned px = x0; px < x1; px++)
        row[px] = blend_over_alpha(row[px], rgba);
    }
    return;
  }
  const uint32_t inverse = 255u - a;
  const uint32_t lanes = 0x00ff00ffu;
  const uint32_t src_rb = ((rgba >> 8) & lanes) * a;
  const uint32_t src_g = ((rgba >> 16) & 255u) * a;
  for (unsigned py = y0; py < y1; py++) {
    uint32_t *row = c->fb + (size_t)py * c->w;
    for (unsigned px = x0; px < x1; px++)
      row[px] = blend_pre_rgb(row[px], src_rb, src_g, inverse);
  }
}

void swat3_canvas_stroke_rect(struct swat3_canvas *c, int x, int y, int w, int h,
                              uint32_t rgba)
{
  swat3_canvas_fill_rect(c, x, y, w, 1, rgba);
  swat3_canvas_fill_rect(c, x, y + h - 1, w, 1, rgba);
  swat3_canvas_fill_rect(c, x, y, 1, h, rgba);
  swat3_canvas_fill_rect(c, x + w - 1, y, 1, h, rgba);
}

void swat3_canvas_blit_scaled(struct swat3_canvas *c,
                              const struct swat3_image *img,
                              int dx, int dy, int dw, int dh, int alpha_blend)
{
  if (img) swat3_canvas_blit_region_scaled(c,img,0,0,img->w,img->h,dx,dy,dw,dh,alpha_blend);
}

static int blit_buffers_disjoint(const struct swat3_canvas *dst, const struct swat3_image *src)
{
  const uintptr_t a = (uintptr_t)dst->fb;
  const uintptr_t b = (uintptr_t)src->px;
  /* Divide the address gap instead of multiplying untrusted image dimensions. */
  if (a < b)
    return (b - a) / sizeof *dst->fb / dst->w >= dst->h;
  return (a - b) / sizeof *src->px / src->w >= src->h;
}

struct blit_job {
  struct swat3_canvas *c;
  const struct swat3_image *img;
  const unsigned *columns;
  unsigned sy, sh, sx, sw, count;
  int dy, dh, x0, y0, y1, five_for_two, twenty_for_seven;
};

static void blit_band(const struct blit_job *job)
{
  struct swat3_canvas *c = job->c;
  const struct swat3_image *img = job->img;
  const unsigned *columns = job->columns;
  const unsigned sy = job->sy, sh = job->sh, sx = job->sx, sw = job->sw, count = job->count;
  const int dy = job->dy, dh = job->dh, x0 = job->x0;
  const int five_for_two = job->five_for_two, twenty_for_seven = job->twenty_for_seven;
  /* Nearest-neighbor upscaling often repeats the entire source row. */
  const uint32_t *previous = NULL;
  unsigned previous_y = 0;
  for (int y = job->y0; y < job->y1; y++) {
    const unsigned iy = sy + (unsigned)(((int64_t)y - dy) * sh / dh);
    uint32_t *drow = c->fb + (size_t)y * c->w + x0;
    if (previous && iy == previous_y) {
      memcpy(drow, previous, (size_t)count * sizeof *drow);
    } else {
      const uint32_t *srow = img->px + (size_t)iy * img->w;
      if (five_for_two) {
        /* An exact 2.5x expansion uses three pixels, then two. */
        for (unsigned x = 0, out = 0; x < sw; x += 2, out += 5) {
          const uint32_t first = srow[sx + x] | 0xffu;
          const uint32_t second = srow[sx + x + 1] | 0xffu;
          drow[out] = drow[out + 1] = drow[out + 2] = first;
          drow[out + 3] = drow[out + 4] = second;
        }
      } else if (twenty_for_seven) {
        /* An exact 20/7 expansion (~2.857x) repeats 3,3,3,3,3,3,2 pixels. */
        for (unsigned x = 0, out = 0; x < sw; x += 7, out += 20) {
          const uint32_t p0 = srow[sx + x] | 0xffu;
          const uint32_t p1 = srow[sx + x + 1] | 0xffu;
          const uint32_t p2 = srow[sx + x + 2] | 0xffu;
          const uint32_t p3 = srow[sx + x + 3] | 0xffu;
          const uint32_t p4 = srow[sx + x + 4] | 0xffu;
          const uint32_t p5 = srow[sx + x + 5] | 0xffu;
          const uint32_t p6 = srow[sx + x + 6] | 0xffu;
          drow[out] = drow[out + 1] = drow[out + 2] = p0;
          drow[out + 3] = drow[out + 4] = drow[out + 5] = p1;
          drow[out + 6] = drow[out + 7] = drow[out + 8] = p2;
          drow[out + 9] = drow[out + 10] = drow[out + 11] = p3;
          drow[out + 12] = drow[out + 13] = drow[out + 14] = p4;
          drow[out + 15] = drow[out + 16] = drow[out + 17] = p5;
          drow[out + 18] = drow[out + 19] = p6;
        }
      } else {
        for (unsigned x = 0; x < count; x++)
          drow[x] = srow[columns[x]] | 0xffu;
      }
      previous = drow;
      previous_y = iy;
    }
  }
}

#if !defined(_WIN32)
static struct {
  pthread_mutex_t mutex, submit;
  pthread_cond_t start, done;
  pthread_t threads[7];
  struct { unsigned y0, y1; } jobs[7];
  void (*fn)(unsigned, unsigned, void *);
  void *ctx;
  unsigned pending, remaining, created;
  int stop, ready;
} blit_pool = { .mutex = PTHREAD_MUTEX_INITIALIZER, .submit = PTHREAD_MUTEX_INITIALIZER,
                .start = PTHREAD_COND_INITIALIZER, .done = PTHREAD_COND_INITIALIZER };
static pthread_once_t blit_once = PTHREAD_ONCE_INIT;
static _Thread_local int in_parallel_job = 0;

static void *blit_worker(void *arg)
{
  (void)arg;
  pthread_mutex_lock(&blit_pool.mutex);
  for (;;) {
    while (!blit_pool.stop && !blit_pool.pending)
      pthread_cond_wait(&blit_pool.start, &blit_pool.mutex);
    if (blit_pool.stop) break;
    const unsigned index = --blit_pool.pending;
    const unsigned y0 = blit_pool.jobs[index].y0, y1 = blit_pool.jobs[index].y1;
    void (*fn)(unsigned, unsigned, void *) = blit_pool.fn;
    void *ctx = blit_pool.ctx;
    pthread_mutex_unlock(&blit_pool.mutex);
    in_parallel_job = 1;
    fn(y0, y1, ctx);
    in_parallel_job = 0;
    pthread_mutex_lock(&blit_pool.mutex);
    if (--blit_pool.remaining == 0) pthread_cond_signal(&blit_pool.done);
  }
  pthread_mutex_unlock(&blit_pool.mutex);
  return NULL;
}

static void blit_pool_shutdown(void)
{
  pthread_mutex_lock(&blit_pool.mutex);
  blit_pool.stop = 1;
  pthread_cond_broadcast(&blit_pool.start);
  pthread_mutex_unlock(&blit_pool.mutex);
  for (unsigned i = 0; i < blit_pool.created; i++) pthread_join(blit_pool.threads[i], NULL);
}

static void blit_pool_init(void)
{
  const long cpus = sysconf(_SC_NPROCESSORS_ONLN);
  if (cpus < 2) return;
  const unsigned workers = cpus > 8 ? 7 : (unsigned)(cpus - 1);
  for (unsigned i = 0; i < workers; i++) {
    if (pthread_create(&blit_pool.threads[i], NULL, blit_worker, NULL) != 0) {
      blit_pool_shutdown();
      return;
    }
    blit_pool.created++;
  }
  if (atexit(blit_pool_shutdown) != 0) { blit_pool_shutdown(); return; }
  blit_pool.ready = 1;
}

#endif

static void raster_parallel_rows_min(unsigned start, unsigned end,
                                     void (*fn)(unsigned, unsigned, void *),
                                     void *ctx, unsigned minimum)
{
  if (!fn || end <= start) return;
#if !defined(_WIN32)
  if (in_parallel_job) { fn(start, end, ctx); return; }
  if (end - start >= minimum) {
    pthread_once(&blit_once, blit_pool_init);
    if (blit_pool.ready) {
      pthread_mutex_lock(&blit_pool.submit);
      pthread_mutex_lock(&blit_pool.mutex);
      const unsigned height = end - start;
      const unsigned n = height > blit_pool.created ? blit_pool.created : height - 1;
      blit_pool.fn = fn;
      blit_pool.ctx = ctx;
      for (unsigned i = 0; i < n; i++) {
        blit_pool.jobs[i].y0 = start + (unsigned)((uint64_t)height * i / (n + 1));
        blit_pool.jobs[i].y1 = start + (unsigned)((uint64_t)height * (i + 1) / (n + 1));
      }
      /* Leave one nonempty range for the caller and wake only workers with work. */
      blit_pool.pending = blit_pool.remaining = n;
      if (n == blit_pool.created)
        pthread_cond_broadcast(&blit_pool.start);
      else
        for (unsigned i = 0; i < n; i++) pthread_cond_signal(&blit_pool.start);
      pthread_mutex_unlock(&blit_pool.mutex);
      in_parallel_job = 1;
      fn(start + (unsigned)((uint64_t)height * n / (n + 1)), end, ctx);
      in_parallel_job = 0;
      pthread_mutex_lock(&blit_pool.mutex);
      while (blit_pool.remaining) pthread_cond_wait(&blit_pool.done, &blit_pool.mutex);
      pthread_mutex_unlock(&blit_pool.mutex);
      pthread_mutex_unlock(&blit_pool.submit);
      return;
    }
  }
#endif
  (void)minimum;
  fn(start, end, ctx);
}

void swat3_raster_parallel_for(unsigned count,
                               void (*fn)(unsigned, unsigned, void *), void *ctx)
{
  raster_parallel_rows_min(0, count, fn, ctx, 1);
}

void swat3_raster_parallel_rows(unsigned start, unsigned end,
                                void (*fn)(unsigned, unsigned, void *), void *ctx)
{
  raster_parallel_rows_min(start, end, fn, ctx, 32);
}

static void blit_rows(unsigned y0, unsigned y1, void *ctx)
{
  struct blit_job job = *(const struct blit_job *)ctx;
  job.y0 = (int)y0;
  job.y1 = (int)y1;
  blit_band(&job);
}

void swat3_canvas_blit_region_scaled(struct swat3_canvas *c,
                              const struct swat3_image *img,
                              unsigned sx, unsigned sy, unsigned sw, unsigned sh,
                              int dx, int dy, int dw, int dh, int alpha_blend)
{
  if (!c || !c->fb || !img || !img->px || dw <= 0 || dh <= 0 ||
      !sw || !sh || sx>img->w || sy>img->h || sw>img->w-sx || sh>img->h-sy)
    return;
  int x0 = dx < 0 ? 0 : dx;
  int y0 = dy < 0 ? 0 : dy;
  int64_t right = (int64_t)dx + dw, bottom = (int64_t)dy + dh;
  int x1 = right > (int)c->w ? (int)c->w : (int)right;
  int y1 = bottom > (int)c->h ? (int)c->h : (int)bottom;
  /* The gameplay upscaler duplicates opaque pixels at an exact 2:1 ratio. */
  if (!alpha_blend && x0 == dx && y0 == dy && x1 == right && y1 == bottom &&
      (uint64_t)dw == 2ull * sw && (uint64_t)dh == 2ull * sh) {
    for (unsigned y = 0; y < sh; y++) {
      const uint32_t *srow = img->px + (size_t)(sy + y) * img->w + sx;
      uint32_t *drow = c->fb + ((size_t)dy + 2u * y) * c->w + dx;
      for (unsigned x = 0; x < sw; x++) {
        const uint32_t pixel = srow[x] | 0xffu;
        drow[2u * x] = pixel;
        drow[2u * x + 1] = pixel;
      }
      memcpy(drow + c->w, drow, (size_t)dw * sizeof *drow);
    }
    return;
  }
  if (x0 >= x1 || y0 >= y1)
    return;
  const unsigned out_w = (unsigned)dw;
  const uint64_t offset = (uint64_t)((int64_t)x0 - dx) * sw;
  const unsigned first_ix = sx + (unsigned)(offset / out_w);
  const unsigned first_fraction = (unsigned)(offset % out_w);
  const unsigned step = sw / out_w;
  const unsigned fraction_step = sw % out_w;
  enum { MAX_BLIT_COLUMNS = 4096 };
  const unsigned count = (unsigned)(x1 - x0);
  if (!alpha_blend && count <= MAX_BLIT_COLUMNS && blit_buffers_disjoint(c, img)) {
    const int five_for_two = count == out_w && (uint64_t)sw * 5 == (uint64_t)out_w * 2;
    const int twenty_for_seven = count == out_w && (uint64_t)sw * 20 == (uint64_t)out_w * 7;
    unsigned columns[MAX_BLIT_COLUMNS];
    if (!five_for_two && !twenty_for_seven) {
      unsigned ix = first_ix, fraction = first_fraction;
      for (unsigned x = 0; x < count; x++) {
        columns[x] = ix;
        ix += step;
        fraction += fraction_step;
        if (fraction >= out_w) {
          fraction -= out_w;
          ix++;
        }
      }
    }
    const struct blit_job job = {c, img, columns, sy, sh, sx, sw, count,
                                 dy, dh, x0, y0, y1, five_for_two, twenty_for_seven};
    if (y1 - y0 >= 64 && count >= 320)
      swat3_raster_parallel_rows((unsigned)y0, (unsigned)y1, blit_rows, (void *)&job);
    else
      blit_band(&job);
    return;
  }
  for (int py = y0; py < y1; py++) {
    const unsigned iy = sy + (unsigned)(((int64_t)py - dy) * sh / dh);
    const uint32_t *srow = img->px + (size_t)iy * img->w;
    uint32_t *drow = c->fb + (size_t)py * c->w;
    if (alpha_blend && fraction_step == 0u) {
      /* Integral source steps need no fractional carry. */
      for (unsigned ix = first_ix, px = (unsigned)x0;
           px < (unsigned)x1; px++, ix += step)
        drow[px] = blend_px(drow[px], srow[ix]);
      continue;
    }
    unsigned ix = first_ix, fraction = first_fraction;
    for (int px = x0; px < x1; px++) {
      const uint32_t sp = srow[ix];
      drow[px] = alpha_blend ? blend_px(drow[px], sp) : (sp | 0xffu);
      ix += step;
      fraction += fraction_step;
      if (fraction >= out_w) {
        fraction -= out_w;
        ix++;
      }
    }
  }
}

/* Compact 8x8 clean-room ASCII bitmap glyphs (printable 32..126) */
static const uint8_t font8x8[95][8] = {
  {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* ' ' */
  {0x18,0x3c,0x3c,0x18,0x18,0x00,0x18,0x00}, /* '!' */
  {0x6c,0x6c,0x24,0x00,0x00,0x00,0x00,0x00}, /* '"' */
  {0x6c,0xfe,0x6c,0x6c,0xfe,0x6c,0x00,0x00}, /* '#' */
  {0x18,0x7e,0x58,0x7c,0x1a,0x7c,0x18,0x00}, /* '$' */
  {0xc6,0xcc,0x18,0x30,0x66,0xc6,0x00,0x00}, /* '%' */
  {0x38,0x6c,0x38,0x76,0xdc,0xcc,0x76,0x00}, /* '&' */
  {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, /* ''' */
  {0x0c,0x18,0x30,0x30,0x30,0x18,0x0c,0x00}, /* '(' */
  {0x30,0x18,0x0c,0x0c,0x0c,0x18,0x30,0x00}, /* ')' */
  {0x00,0x66,0x3c,0xff,0x3c,0x66,0x00,0x00}, /* '*' */
  {0x00,0x18,0x18,0x7e,0x18,0x18,0x00,0x00}, /* '+' */
  {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, /* ',' */
  {0x00,0x00,0x00,0x7e,0x00,0x00,0x00,0x00}, /* '-' */
  {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, /* '.' */
  {0x06,0x0c,0x18,0x30,0x60,0xc0,0x00,0x00}, /* '/' */
  {0x7c,0xc6,0xce,0xd6,0xe6,0xc6,0x7c,0x00}, /* '0' */
  {0x18,0x38,0x18,0x18,0x18,0x18,0x7e,0x00}, /* '1' */
  {0x7c,0xc6,0x06,0x1c,0x70,0xc6,0xfe,0x00}, /* '2' */
  {0x7c,0xc6,0x06,0x3c,0x06,0xc6,0x7c,0x00}, /* '3' */
  {0x1c,0x3c,0x6c,0xcc,0xfe,0x0c,0x1e,0x00}, /* '4' */
  {0xfe,0xc0,0xfc,0x06,0x06,0xc6,0x7c,0x00}, /* '5' */
  {0x38,0x60,0xc0,0xfc,0xc6,0xc6,0x7c,0x00}, /* '6' */
  {0xfe,0xc6,0x0c,0x18,0x30,0x30,0x30,0x00}, /* '7' */
  {0x7c,0xc6,0xc6,0x7c,0xc6,0xc6,0x7c,0x00}, /* '8' */
  {0x7c,0xc6,0xc6,0x7e,0x06,0x0c,0x78,0x00}, /* '9' */
  {0x00,0x18,0x18,0x00,0x18,0x18,0x00,0x00}, /* ':' */
  {0x00,0x18,0x18,0x00,0x18,0x18,0x30,0x00}, /* ';' */
  {0x0c,0x18,0x30,0x60,0x30,0x18,0x0c,0x00}, /* '<' */
  {0x00,0x00,0x7e,0x00,0x7e,0x00,0x00,0x00}, /* '=' */
  {0x30,0x18,0x0c,0x06,0x0c,0x18,0x30,0x00}, /* '>' */
  {0x7c,0xc6,0x0c,0x18,0x18,0x00,0x18,0x00}, /* '?' */
  {0x7c,0xc6,0xde,0xde,0xdc,0xc0,0x7c,0x00}, /* '@' */
  {0x38,0x6c,0xc6,0xc6,0xfe,0xc6,0xc6,0x00}, /* 'A' */
  {0xfc,0x66,0x66,0x7c,0x66,0x66,0xfc,0x00}, /* 'B' */
  {0x3c,0x66,0xc0,0xc0,0xc0,0x66,0x3c,0x00}, /* 'C' */
  {0xf8,0x6c,0x66,0x66,0x66,0x6c,0xf8,0x00}, /* 'D' */
  {0xfe,0x62,0x68,0x78,0x68,0x62,0xfe,0x00}, /* 'E' */
  {0xfe,0x62,0x68,0x78,0x68,0x60,0xf0,0x00}, /* 'F' */
  {0x3c,0x66,0xc0,0xc0,0xce,0x66,0x3e,0x00}, /* 'G' */
  {0xc6,0xc6,0xc6,0xfe,0xc6,0xc6,0xc6,0x00}, /* 'H' */
  {0x3c,0x18,0x18,0x18,0x18,0x18,0x3c,0x00}, /* 'I' */
  {0x1e,0x0c,0x0c,0x0c,0xcc,0xcc,0x78,0x00}, /* 'J' */
  {0xe6,0x66,0x6c,0x78,0x6c,0x66,0xe6,0x00}, /* 'K' */
  {0xf0,0x60,0x60,0x60,0x62,0x66,0xfe,0x00}, /* 'L' */
  {0xc6,0xee,0xfe,0xd6,0xc6,0xc6,0xc6,0x00}, /* 'M' */
  {0xc6,0xe6,0xf6,0xde,0xce,0xc6,0xc6,0x00}, /* 'N' */
  {0x7c,0xc6,0xc6,0xc6,0xc6,0xc6,0x7c,0x00}, /* 'O' */
  {0xfc,0x66,0x66,0x7c,0x60,0x60,0xf0,0x00}, /* 'P' */
  {0x7c,0xc6,0xc6,0xc6,0xd6,0xde,0x7c,0x06}, /* 'Q' */
  {0xfc,0x66,0x66,0x7c,0x6c,0x66,0xe6,0x00}, /* 'R' */
  {0x7c,0xc6,0xc0,0x7c,0x06,0xc6,0x7c,0x00}, /* 'S' */
  {0x7e,0x5a,0x18,0x18,0x18,0x18,0x3c,0x00}, /* 'T' */
  {0xc6,0xc6,0xc6,0xc6,0xc6,0xc6,0x7c,0x00}, /* 'U' */
  {0xc6,0xc6,0xc6,0xc6,0x6c,0x38,0x10,0x00}, /* 'V' */
  {0xc6,0xc6,0xc6,0xd6,0xfe,0xee,0xc6,0x00}, /* 'W' */
  {0xc6,0xc6,0x6c,0x38,0x6c,0xc6,0xc6,0x00}, /* 'X' */
  {0x66,0x66,0x66,0x3c,0x18,0x18,0x3c,0x00}, /* 'Y' */
  {0xfe,0xc6,0x8c,0x18,0x32,0x66,0xfe,0x00}, /* 'Z' */
  {0x3c,0x30,0x30,0x30,0x30,0x30,0x3c,0x00}, /* '[' */
  {0xc0,0x60,0x30,0x18,0x0c,0x06,0x00,0x00}, /* '\' */
  {0x3c,0x0c,0x0c,0x0c,0x0c,0x0c,0x3c,0x00}, /* ']' */
  {0x10,0x38,0x6c,0xc6,0x00,0x00,0x00,0x00}, /* '^' */
  {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xff}, /* '_' */
  {0x30,0x18,0x0c,0x00,0x00,0x00,0x00,0x00}, /* '`' */
  {0x00,0x00,0x78,0x0c,0x7c,0xcc,0x76,0x00}, /* 'a' */
  {0xe0,0x60,0x7c,0x66,0x66,0x66,0xdc,0x00}, /* 'b' */
  {0x00,0x00,0x7c,0xc6,0xc0,0xc6,0x7c,0x00}, /* 'c' */
  {0x1c,0x0c,0x7c,0xcc,0xcc,0xcc,0x76,0x00}, /* 'd' */
  {0x00,0x00,0x7c,0xc6,0xfe,0xc0,0x7c,0x00}, /* 'e' */
  {0x3c,0x66,0x60,0xf8,0x60,0x60,0xf0,0x00}, /* 'f' */
  {0x00,0x00,0x76,0xcc,0xcc,0x7c,0x0c,0xf8}, /* 'g' */
  {0xe0,0x60,0x6c,0x76,0x66,0x66,0xe6,0x00}, /* 'h' */
  {0x18,0x00,0x38,0x18,0x18,0x18,0x3c,0x00}, /* 'i' */
  {0x06,0x00,0x0e,0x06,0x06,0x66,0x66,0x3c}, /* 'j' */
  {0xe0,0x60,0x66,0x6c,0x78,0x6c,0xe6,0x00}, /* 'k' */
  {0x38,0x18,0x18,0x18,0x18,0x18,0x3c,0x00}, /* 'l' */
  {0x00,0x00,0xec,0xfe,0xd6,0xc6,0xc6,0x00}, /* 'm' */
  {0x00,0x00,0xdc,0x66,0x66,0x66,0x66,0x00}, /* 'n' */
  {0x00,0x00,0x7c,0xc6,0xc6,0xc6,0x7c,0x00}, /* 'o' */
  {0x00,0x00,0xdc,0x66,0x66,0x7c,0x60,0xf0}, /* 'p' */
  {0x00,0x00,0x76,0xcc,0xcc,0x7c,0x0c,0x1e}, /* 'q' */
  {0x00,0x00,0xdc,0x76,0x60,0x60,0xf0,0x00}, /* 'r' */
  {0x00,0x00,0x7e,0xc0,0x7c,0x06,0xfc,0x00}, /* 's' */
  {0x30,0x30,0xfc,0x30,0x30,0x36,0x1c,0x00}, /* 't' */
  {0x00,0x00,0xcc,0xcc,0xcc,0xcc,0x76,0x00}, /* 'u' */
  {0x00,0x00,0xc6,0xc6,0xc6,0x6c,0x38,0x00}, /* 'v' */
  {0x00,0x00,0xc6,0xc6,0xd6,0xfe,0x6c,0x00}, /* 'w' */
  {0x00,0x00,0xc6,0x6c,0x38,0x6c,0xc6,0x00}, /* 'x' */
  {0x00,0x00,0xc6,0xc6,0xc6,0x7e,0x06,0xfc}, /* 'y' */
  {0x00,0x00,0xfe,0x8c,0x18,0x32,0xfe,0x00}, /* 'z' */
  {0x0e,0x18,0x18,0x70,0x18,0x18,0x0e,0x00}, /* '{' */
  {0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, /* '|' */
  {0x70,0x18,0x18,0x0e,0x18,0x18,0x70,0x00}, /* '}' */
  {0x76,0xdc,0x00,0x00,0x00,0x00,0x00,0x00}  /* '~' */
};

enum glyph_accent {
  ACC_NONE = 0,
  ACC_GRAVE,
  ACC_ACUTE,
  ACC_CIRC,
  ACC_TILDE,
  ACC_UML,
  ACC_RING,
  ACC_CARON,
  ACC_CEDILLA,
  ACC_SLASH
};

static const uint8_t *cp1252_base_rows(unsigned char uc, uint8_t out[8],
                                       enum glyph_accent *acc, int *upper)
{
  *acc = ACC_NONE;
  *upper = 0;
  char base = '\0';
  switch (uc) {
  case 0x8A: base = 'S'; *acc = ACC_CARON; *upper = 1; break;
  case 0x8C: { static const uint8_t g[8]={0x7e,0xc8,0xc8,0xfc,0xc8,0xc8,0x7e,0x00}; return g; }
  case 0x8E: base = 'Z'; *acc = ACC_CARON; *upper = 1; break;
  case 0x91: case 0x92: return font8x8['\'' - 32];
  case 0x93: case 0x94: return font8x8['"' - 32];
  case 0x96: case 0x97: return font8x8['-' - 32];
  case 0x9A: base = 's'; *acc = ACC_CARON; break;
  case 0x9C: { static const uint8_t g[8]={0x00,0x00,0xec,0xaa,0xbe,0xa8,0xee,0x00}; return g; }
  case 0x9E: base = 'z'; *acc = ACC_CARON; break;
  case 0x9F: base = 'Y'; *acc = ACC_UML; *upper = 1; break;
  case 0xA0: return font8x8[0];
  case 0xA1: { static const uint8_t g[8]={0x18,0x00,0x18,0x18,0x3c,0x3c,0x18,0x00}; return g; }
  case 0xAB: { static const uint8_t g[8]={0x00,0x33,0x66,0xcc,0x66,0x33,0x00,0x00}; return g; }
  case 0xB0: { static const uint8_t g[8]={0x38,0x44,0x44,0x38,0x00,0x00,0x00,0x00}; return g; }
  case 0xB1: { static const uint8_t g[8]={0x18,0x18,0x7e,0x18,0x18,0x00,0x7e,0x00}; return g; }
  case 0xB7: { static const uint8_t g[8]={0x00,0x00,0x00,0x18,0x18,0x00,0x00,0x00}; return g; }
  case 0xBB: { static const uint8_t g[8]={0x00,0xcc,0x66,0x33,0x66,0xcc,0x00,0x00}; return g; }
  case 0xBF: { static const uint8_t g[8]={0x18,0x00,0x18,0x18,0x30,0xc6,0x7c,0x00}; return g; }
  case 0xC0: base = 'A'; *acc = ACC_GRAVE; *upper = 1; break;
  case 0xC1: base = 'A'; *acc = ACC_ACUTE; *upper = 1; break;
  case 0xC2: base = 'A'; *acc = ACC_CIRC;  *upper = 1; break;
  case 0xC3: base = 'A'; *acc = ACC_TILDE; *upper = 1; break;
  case 0xC4: base = 'A'; *acc = ACC_UML;   *upper = 1; break;
  case 0xC5: base = 'A'; *acc = ACC_RING;  *upper = 1; break;
  case 0xC6: { static const uint8_t g[8]={0x3e,0x68,0xc8,0xfe,0xc8,0xc8,0xce,0x00}; return g; }
  case 0xC7: base = 'C'; *acc = ACC_CEDILLA; *upper = 1; break;
  case 0xC8: base = 'E'; *acc = ACC_GRAVE; *upper = 1; break;
  case 0xC9: base = 'E'; *acc = ACC_ACUTE; *upper = 1; break;
  case 0xCA: base = 'E'; *acc = ACC_CIRC;  *upper = 1; break;
  case 0xCB: base = 'E'; *acc = ACC_UML;   *upper = 1; break;
  case 0xCC: base = 'I'; *acc = ACC_GRAVE; *upper = 1; break;
  case 0xCD: base = 'I'; *acc = ACC_ACUTE; *upper = 1; break;
  case 0xCE: base = 'I'; *acc = ACC_CIRC;  *upper = 1; break;
  case 0xCF: base = 'I'; *acc = ACC_UML;   *upper = 1; break;
  case 0xD0: { static const uint8_t g[8]={0xf8,0x6c,0x66,0xf6,0x66,0x6c,0xf8,0x00}; return g; }
  case 0xD1: base = 'N'; *acc = ACC_TILDE; *upper = 1; break;
  case 0xD2: base = 'O'; *acc = ACC_GRAVE; *upper = 1; break;
  case 0xD3: base = 'O'; *acc = ACC_ACUTE; *upper = 1; break;
  case 0xD4: base = 'O'; *acc = ACC_CIRC;  *upper = 1; break;
  case 0xD5: base = 'O'; *acc = ACC_TILDE; *upper = 1; break;
  case 0xD6: base = 'O'; *acc = ACC_UML;   *upper = 1; break;
  case 0xD7: { static const uint8_t g[8]={0x00,0x42,0x24,0x18,0x18,0x24,0x42,0x00}; return g; }
  case 0xD8: base = 'O'; *acc = ACC_SLASH; *upper = 1; break;
  case 0xD9: base = 'U'; *acc = ACC_GRAVE; *upper = 1; break;
  case 0xDA: base = 'U'; *acc = ACC_ACUTE; *upper = 1; break;
  case 0xDB: base = 'U'; *acc = ACC_CIRC;  *upper = 1; break;
  case 0xDC: base = 'U'; *acc = ACC_UML;   *upper = 1; break;
  case 0xDD: base = 'Y'; *acc = ACC_ACUTE; *upper = 1; break;
  case 0xDE: { static const uint8_t g[8]={0xc0,0xf8,0xcc,0xcc,0xf8,0xc0,0xc0,0x00}; return g; }
  case 0xDF: { static const uint8_t g[8]={0x3c,0x66,0x66,0x7c,0x66,0x66,0xdc,0x00}; return g; }
  case 0xE0: base = 'a'; *acc = ACC_GRAVE; break;
  case 0xE1: base = 'a'; *acc = ACC_ACUTE; break;
  case 0xE2: base = 'a'; *acc = ACC_CIRC;  break;
  case 0xE3: base = 'a'; *acc = ACC_TILDE; break;
  case 0xE4: base = 'a'; *acc = ACC_UML;   break;
  case 0xE5: base = 'a'; *acc = ACC_RING;  break;
  case 0xE6: { static const uint8_t g[8]={0x00,0x00,0x7c,0x16,0x7e,0xd8,0x7e,0x00}; return g; }
  case 0xE7: base = 'c'; *acc = ACC_CEDILLA; break;
  case 0xE8: base = 'e'; *acc = ACC_GRAVE; break;
  case 0xE9: base = 'e'; *acc = ACC_ACUTE; break;
  case 0xEA: base = 'e'; *acc = ACC_CIRC;  break;
  case 0xEB: base = 'e'; *acc = ACC_UML;   break;
  case 0xEC: base = 'i'; *acc = ACC_GRAVE; break;
  case 0xED: base = 'i'; *acc = ACC_ACUTE; break;
  case 0xEE: base = 'i'; *acc = ACC_CIRC;  break;
  case 0xEF: base = 'i'; *acc = ACC_UML;   break;
  case 0xF0: { static const uint8_t g[8]={0x70,0x2c,0x18,0x7c,0xc6,0xc6,0x7c,0x00}; return g; }
  case 0xF1: base = 'n'; *acc = ACC_TILDE; break;
  case 0xF2: base = 'o'; *acc = ACC_GRAVE; break;
  case 0xF3: base = 'o'; *acc = ACC_ACUTE; break;
  case 0xF4: base = 'o'; *acc = ACC_CIRC;  break;
  case 0xF5: base = 'o'; *acc = ACC_TILDE; break;
  case 0xF6: base = 'o'; *acc = ACC_UML;   break;
  case 0xF7: { static const uint8_t g[8]={0x00,0x18,0x00,0x7e,0x00,0x18,0x00,0x00}; return g; }
  case 0xF8: base = 'o'; *acc = ACC_SLASH; break;
  case 0xF9: base = 'u'; *acc = ACC_GRAVE; break;
  case 0xFA: base = 'u'; *acc = ACC_ACUTE; break;
  case 0xFB: base = 'u'; *acc = ACC_CIRC;  break;
  case 0xFC: base = 'u'; *acc = ACC_UML;   break;
  case 0xFD: base = 'y'; *acc = ACC_ACUTE; break;
  case 0xFE: { static const uint8_t g[8]={0xe0,0x60,0x7c,0x66,0x66,0x7c,0x60,0xf0}; return g; }
  case 0xFF: base = 'y'; *acc = ACC_UML;   break;
  default: { static const uint8_t notdef[8]={0x7e,0x42,0x42,0x42,0x42,0x42,0x7e,0x00}; return notdef; }
  }
  const uint8_t *b = font8x8[(unsigned char)base - 32];
  if (*upper && *acc != ACC_CEDILLA && *acc != ACC_SLASH) {
    out[0] = 0; out[1] = 0;
    out[2] = b[0]; out[3] = b[1]; out[4] = b[3]; out[5] = b[5]; out[6] = b[6];
    out[7] = 0;
  } else {
    memcpy(out, b, 8);
    if (base == 'i')
      out[0] = 0;
  }
  return out;
}

static const uint8_t *resolve_glyph_rows(unsigned char uc, uint8_t scratch[8])
{
  if (uc >= 32u && uc <= 126u)
    return font8x8[uc - 32u];
  enum glyph_accent acc = ACC_NONE;
  int upper = 0;
  const uint8_t *r = cp1252_base_rows(uc, scratch, &acc, &upper);
  if (r != scratch)
    return r;
  switch (acc) {
  case ACC_GRAVE:   scratch[0] = 0x30; scratch[1] = 0x18; break;
  case ACC_ACUTE:   scratch[0] = 0x0c; scratch[1] = 0x18; break;
  case ACC_CIRC:    scratch[0] = 0x18; scratch[1] = 0x3c; break;
  case ACC_TILDE:   scratch[0] = 0x76; scratch[1] = 0xdc; break;
  case ACC_UML:     scratch[0] = 0x66; scratch[1] = 0x00; break;
  case ACC_RING:    scratch[0] = 0x18; scratch[1] = 0x24; break;
  case ACC_CARON:   scratch[0] = 0x6c; scratch[1] = 0x38; break;
  case ACC_CEDILLA: scratch[6] |= 0x18; scratch[7] = 0x30; break;
  case ACC_SLASH:
    if (upper) {
      scratch[0] |= 0x06; scratch[1] |= 0x0c; scratch[2] |= 0x18;
      scratch[3] |= 0x30; scratch[4] |= 0x60; scratch[5] |= 0xc0;
      scratch[6] |= 0x80;
    } else {
      scratch[1] |= 0x06; scratch[2] |= 0x0c; scratch[3] |= 0x18;
      scratch[4] |= 0x30; scratch[5] |= 0x60; scratch[6] |= 0xc0;
    }
    break;
  default: break;
  }
  return scratch;
}

static void draw_glyph(struct swat3_canvas *c, int x, int y, int s,
                       uint32_t col, char ch)
{
  const uint32_t a = col & 0xffu;
  if (a == 0u)
    return;
  unsigned char uc = (unsigned char)ch;
  if (uc < 32u || uc == 127u)
    return;
  uint8_t scratch[8];
  const uint8_t *rows = resolve_glyph_rows(uc, scratch);
  if (s == 1) {
    if (!c || !c->fb || !c->w || !c->h)
      return;
    const int64_t right = (int64_t)x + 8;
    const int64_t bottom = (int64_t)y + 8;
    if ((int64_t)x >= (int64_t)c->w || (int64_t)y >= (int64_t)c->h ||
        right <= 0 || bottom <= 0)
      return;
    const int rx0 = x < 0 ? -x : 0;
    const int ry0 = y < 0 ? -y : 0;
    const int rx1 = right > (int64_t)c->w ? (int)((int64_t)c->w - x) : 8;
    const int ry1 = bottom > (int64_t)c->h ? (int)((int64_t)c->h - y) : 8;
    if (rx0 >= rx1 || ry0 >= ry1)
      return;
    const uint32_t inverse = 255u - a;
    const uint32_t lanes = 0x00ff00ffu;
    const uint32_t src_rb = ((col >> 8) & lanes) * a;
    const uint32_t src_g = ((col >> 16) & 255u) * a;
    for (int ry = ry0; ry < ry1; ry++) {
      const uint8_t bits = rows[ry];
      if (!bits)
        continue;
      uint32_t *row = c->fb + (size_t)((int64_t)y + ry) * c->w;
      for (int rx = rx0; rx < rx1; rx++) {
        if (!(bits & (0x80u >> rx)))
          continue;
        const size_t px = (size_t)((int64_t)x + rx);
        if (a == 255u) {
          row[px] = col;
        } else {
          row[px] = c->hud_overlay_only ? blend_over_alpha(row[px], col) :
                    blend_pre_rgb(row[px], src_rb, src_g, inverse);
        }
      }
    }
    return;
  }
  for (int ry = 0; ry < 8; ry++) {
    uint8_t bits = rows[ry];
    if (!bits)
      continue;
    for (int rx = 0; rx < 8; rx++) {
      if (bits & (0x80u >> rx))
        swat3_canvas_fill_rect(c, x + rx * s, y + ry * s, s, s, col);
    }
  }
}

void swat3_canvas_draw_text(struct swat3_canvas *c, int x, int y, int scale,
                            uint32_t rgba, const char *text)
{
  if (!c || !text || scale <= 0)
    return;
  int cx = x, cy = y;
  uint32_t shadow = 0x05070ad0u;
  for (const char *p = text; *p; p++) {
    if (*p == '\n') {
      cx = x;
      cy += 10 * scale;
      continue;
    }
    if (*p != ' ') {
      draw_glyph(c, cx + scale, cy + scale, scale, shadow, *p);
      draw_glyph(c, cx, cy, scale, rgba, *p);
    }
    cx += 8 * scale;
  }
}

/* ---- Lossless PNG Writer (uncompressed zlib stored blocks + CRC32) ------ */

static uint32_t crc32_calc(const uint8_t *buf, size_t len)
{
  uint32_t crc = 0xffffffffu;
  for (size_t i = 0; i < len; i++) {
    crc ^= buf[i];
    for (int b = 0; b < 8; b++)
      crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

static void put_be32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

static int write_png_chunk(FILE *fp, const char type[4],
                           const uint8_t *data, uint32_t len)
{
  uint8_t len_b[4], crc_b[4];
  put_be32(len_b, len);
  if (fwrite(len_b, 1, 4, fp) != 4)
    return -1;
  uint8_t *tmp = malloc(4u + len);
  if (!tmp)
    return -1;
  memcpy(tmp, type, 4);
  if (len > 0)
    memcpy(tmp + 4, data, len);
  uint32_t crc = crc32_calc(tmp, 4u + len);
  int ok = (fwrite(tmp, 1, 4u + len, fp) == 4u + len);
  free(tmp);
  if (!ok)
    return -1;
  put_be32(crc_b, crc);
  return fwrite(crc_b, 1, 4, fp) == 4 ? 0 : -1;
}

int swat3_write_png_stream(FILE *fp, const uint32_t *rgba_px,
                    unsigned w, unsigned h)
{
  if (!fp || !rgba_px || w == 0 || h == 0 || w > 4096 || h > 4096)
    return -1;

  size_t raw_row = 1u + (size_t)w * 4u;
  size_t raw_len = raw_row * h;
  size_t nblocks = (raw_len + 65534u) / 65535u;
  size_t zlen = 2u + nblocks * 5u + raw_len + 4u;
  uint8_t *zbuf = malloc(zlen);
  if (!zbuf)
    return -1;

  size_t zp = 0;
  zbuf[zp++] = 0x78; /* zlib CMF */
  zbuf[zp++] = 0x01; /* FLG (no preset dict, check bits) */

  uint32_t s1 = 1u, s2 = 0u;
  size_t rem = raw_len;
  unsigned cur_y = 0;
  size_t row_pos = 0;

  while (rem > 0) {
    uint16_t bsz = rem > 65535u ? 65535u : (uint16_t)rem;
    uint16_t nbsz = (uint16_t)~bsz;
    zbuf[zp++] = (rem <= 65535u) ? 0x01 : 0x00;
    zbuf[zp++] = (uint8_t)(bsz & 0xffu);
    zbuf[zp++] = (uint8_t)(bsz >> 8);
    zbuf[zp++] = (uint8_t)(nbsz & 0xffu);
    zbuf[zp++] = (uint8_t)(nbsz >> 8);

    for (uint16_t i = 0; i < bsz; i++) {
      uint8_t byte;
      if (row_pos == 0) {
        byte = 0; /* filter type 0 (None) */
      } else {
        unsigned x = (unsigned)((row_pos - 1u) >> 2);
        unsigned c = (unsigned)((row_pos - 1u) & 3u);
        uint32_t px = rgba_px[(size_t)cur_y * w + x];
        byte = (uint8_t)((px >> (24u - c * 8u)) & 0xffu);
      }
      zbuf[zp++] = byte;
      s1 = (s1 + byte) % 65521u;
      s2 = (s2 + s1) % 65521u;
      row_pos++;
      if (row_pos == raw_row) {
        row_pos = 0;
        cur_y++;
      }
    }
    rem -= bsz;
  }
  put_be32(zbuf + zp, (s2 << 16) | s1);
  zp += 4u;

  static const uint8_t sig[8] = { 0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a };
  uint8_t ihdr[13] = { 0 };
  put_be32(ihdr + 0, w);
  put_be32(ihdr + 4, h);
  ihdr[8] = 8; /* bit depth */
  ihdr[9] = 6; /* RGBA */

  int rc = 0;
  if (fwrite(sig, 1, 8, fp) != 8 ||
      write_png_chunk(fp, "IHDR", ihdr, 13) != 0 ||
      write_png_chunk(fp, "IDAT", zbuf, (uint32_t)zp) != 0 ||
      write_png_chunk(fp, "IEND", NULL, 0) != 0)
    rc = -1;

  free(zbuf);
  return rc;
}

int swat3_write_png(const char *path, const uint32_t *rgba_px,
                    unsigned w, unsigned h)
{
  if(!path||!rgba_px||!w||!h||w>4096||h>4096)return -1;
  /* Encode beside the destination, then atomically replace it. All encoder,
   * allocation and stream failures leave the previous capture untouched. */
  size_t len=strlen(path);
  if(len>SIZE_MAX-8)return -1;
  char *pending=malloc(len+8);
  if(!pending)return -1;
  snprintf(pending,len+8,"%s.XXXXXX",path);
  int fd=mkstemp(pending);
  if(fd<0){free(pending);return -1;}
  char iobuf[512];
  FILE *fp=fdopen(fd,"wb");
  if(!fp){close(fd);unlink(pending);free(pending);return -1;}
  if(setvbuf(fp,iobuf,_IOFBF,sizeof iobuf)!=0){
    fclose(fp);unlink(pending);free(pending);return -1;
  }
  int rc=swat3_write_png_stream(fp,rgba_px,w,h);
  if(fclose(fp))rc=-1;
  if(!rc&&rename(pending,path))rc=-1;
  if(rc)unlink(pending);
  free(pending);
  return rc;
}
