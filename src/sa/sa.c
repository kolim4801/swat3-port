/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sa: Spatial Awareness — cell-and-portal sound propagation, dynamic door
 * occlusion, light/sound AI perception, squad radio, and 16-voice mixer. */
#include "sa/sa.h"
#include "core/grid_ray.h"

#include <errno.h>
#include <limits.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#include <pthread.h>
static pthread_mutex_t world_grid_mutex = PTHREAD_MUTEX_INITIALIZER;
#endif

const char *swat3_sa_component(void)
{
  return "sa";
}

static uint64_t sa_fnv1a_u32(uint64_t hash, uint32_t value)
{
  for (int i = 0; i < 4; i++) {
    hash = (hash ^ (value & UINT32_C(0xff))) * UINT64_C(1099511628211);
    value >>= 8;
  }
  return hash;
}

static uint64_t sa_fnv1a_f32(uint64_t hash, float value)
{
  uint32_t bits = 0u;
  if (value != 0.0f)
    memcpy(&bits, &value, sizeof bits);
  return sa_fnv1a_u32(hash, bits);
}

static char sa_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int sa_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (sa_lo(*a) != sa_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == 0 && *b == 0;
}

static int sa_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle)
    return 0;
  size_t nl = strlen(needle);
  for (size_t i = 0; hay[i]; i++) {
    size_t k = 0;
    while (k < nl && hay[i + k] && sa_lo(hay[i + k]) == sa_lo(needle[k]))
      k++;
    if (k == nl)
      return 1;
  }
  return 0;
}

static uint8_t classify_eax_preset(const struct swat3_sa_cell *c)
{
  static const char *const words[][6] = {
    {"outdoor", "street", "porch", "yard", "roof", NULL},
    {"bath", "tile", "restroom", "shower", "kitchen", "concrete"},
    {"hall", "corridor", "stairs", "tunnel", "basement", NULL},
    {"theater", "auditorium", "lobby", "convention", "atrium", NULL},
    {"warehouse", "garage", "hangar", "factory", "bank", NULL}
  };
  static const uint8_t presets[] = {SWAT3_EAX_OUTDOOR, SWAT3_EAX_BATHROOM,
    SWAT3_EAX_HALLWAY, SWAT3_EAX_AUDITORIUM, SWAT3_EAX_WAREHOUSE};
  if (c->skybox_name && *c->skybox_name) return SWAT3_EAX_OUTDOOR;
  for (size_t i = 0; i < sizeof presets / sizeof presets[0]; i++)
    for (size_t j = 0; j < 6 && words[i][j]; j++)
      if (sa_icontains(c->name, words[i][j]) ||
          sa_icontains(c->sound_environment, words[i][j])) return presets[i];
  double volume = (double)(c->bmax.x - c->bmin.x) *
                  (c->bmax.y - c->bmin.y) * (c->bmax.z - c->bmin.z);
  return volume < 2e6 ? SWAT3_EAX_SMALL_ROOM : volume < 12e6 ? SWAT3_EAX_GENERIC :
         volume < 40e6 ? SWAT3_EAX_WAREHOUSE : SWAT3_EAX_AUDITORIUM;
}

static int is_nonblocking_poly(const struct swat3_scn_poly *p)
{
  if (p->alpha < 40u)
    return 1;
  const char *t = p->tex_name;
  return sa_ieq(t, "portal") || sa_ieq(t, "hint") || sa_ieq(t, "skip") ||
         sa_ieq(t, "origin") || sa_ieq(t, "null") || sa_ieq(t, "nodraw") ||
         sa_ieq(t, "default") || sa_icontains(t, "trigger") ||
         sa_icontains(t, "windowbox") || sa_icontains(t, "clip");
}

static float v3_dist(struct swat3_vec3 a, struct swat3_vec3 b)
{
  float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
  return sqrtf(dx * dx + dy * dy + dz * dz);
}

static struct swat3_vec3 v3_dir(struct swat3_vec3 from, struct swat3_vec3 to)
{
  struct swat3_vec3 d = { to.x - from.x, to.y - from.y, to.z - from.z };
  float l = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
  if (l > 1e-5f) {
    d.x /= l; d.y /= l; d.z /= l;
  } else {
    d.x = 1.0f; d.y = 0.0f; d.z = 0.0f;
  }
  return d;
}

static int parse_vec3(const char *s, struct swat3_vec3 *out)
{
  if (!s || !*s)
    return -1;
  float x = 0.f, y = 0.f, z = 0.f;
  if (sscanf(s, "%f %f %f", &x, &y, &z) == 3) {
    out->x = x; out->y = y; out->z = z;
    return 0;
  }
  return -1;
}

static int resolve_sa_cell_slot(const struct swat3_sa_world *sa, uint32_t cell_id);
static void prepare_sight_blocks(struct swat3_sa_world *sa, const struct swat3_scn *scn);
static void build_world_grid(const struct swat3_scn *scn);

void swat3_sa_init(struct swat3_sa_world *sa)
{
  if (!sa)
    return;
  memset(sa, 0, sizeof *sa);
  memset(sa->index_to_slot, 0xff, sizeof sa->index_to_slot);
}

int swat3_sa_add_cell(struct swat3_sa_world *sa, const char *name,
                      struct swat3_vec3 bmin, struct swat3_vec3 bmax,
                      float light_level, float noise_db, float reverb)
{
  if (!sa || sa->ncells < 0 || sa->ncells >= SWAT3_SA_MAX_CELLS)
    return -1;
  int id = sa->ncells;
  int assign_id = (resolve_sa_cell_slot(sa, (uint32_t)id) < 0);
  sa->ncells = id + 1;
  struct swat3_sa_cell *c = &sa->cells[id];
  memset(c, 0, sizeof *c);
  snprintf(c->name, sizeof c->name, "%s", name ? name : "cell");
  if (assign_id) {
    c->cell_index = id;
    if (id < 256)
      sa->index_to_slot[id] = (int16_t)id;
  } else {
    c->cell_index = -1;
  }
  c->bmin = bmin;
  c->bmax = bmax;
  c->center.x = 0.5f * (bmin.x + bmax.x);
  c->center.y = 0.5f * (bmin.y + bmax.y);
  c->center.z = 0.5f * (bmin.z + bmax.z);
  c->light_level = light_level;
  c->noise_db = noise_db;
  c->reverb = reverb;
  c->eax_preset = classify_eax_preset(c);
  return id;
}

static float dist_loss_db(float inches);

static unsigned portal_pair_index(unsigned a, unsigned b)
{
  const unsigned hi = a > b ? a : b;
  const unsigned lo = a > b ? b : a;
  return hi * (hi - 1) / 2 + lo;
}

int swat3_sa_add_portal(struct swat3_sa_world *sa, int cell_a, int cell_b,
                        int door_idx, float open_fraction, struct swat3_vec3 pos)
{
  if (!sa || cell_a < 0 || cell_b < 0 || cell_a == cell_b ||
      cell_a >= sa->ncells || cell_b >= sa->ncells ||
      sa->nportals >= SWAT3_SA_MAX_PORTALS)
    return -1;
  int id = sa->nportals++;
  sa->route_min_loss_valid = 0;
  struct swat3_sa_portal *p = &sa->portals[id];
  p->cell_a = cell_a;
  p->cell_b = cell_b;
  p->door_idx = door_idx;
  p->open_fraction = open_fraction;
  p->pos = pos;
  for (int i = 0; i < id; i++) {
    const struct swat3_sa_portal *other = &sa->portals[i];
    if (other->cell_a == cell_a || other->cell_a == cell_b ||
        other->cell_b == cell_a || other->cell_b == cell_b)
      sa->portal_pair_loss[portal_pair_index(id, i)] = dist_loss_db(v3_dist(other->pos, pos)) * 0.55f;
  }
  const int rooms[] = {cell_a, cell_b};
  for (unsigned side = 0; side < 2; side++) {
    const int room = rooms[side];
    const uint16_t edge = (uint16_t)(2 * id + 1 + side);
    uint16_t tail = sa->last_portal_edge[room];
    if (tail)
      sa->next_portal_edge[tail] = edge;
    else
      sa->first_portal_edge[room] = edge;
    sa->last_portal_edge[room] = edge;
  }
  if (door_idx >= 0 && door_idx < SWAT3_SA_MAX_DOORS) {
    sa->door_tracked[door_idx] = 1;
    sa->door_open[door_idx] = open_fraction;
  }
  return id;
}

void swat3_sa_set_door_open(struct swat3_sa_world *sa, int door_idx,
                            float open_fraction)
{
  if (!sa || door_idx < 0)
    return;
  if (open_fraction < 0.0f) open_fraction = 0.0f;
  if (open_fraction > 1.0f) open_fraction = 1.0f;
  if (door_idx < SWAT3_SA_MAX_DOORS) {
    sa->door_tracked[door_idx] = 1;
    sa->door_open[door_idx] = open_fraction;
  }
  for (int i = 0; i < sa->nportals; i++) {
    if (sa->portals[i].door_idx == door_idx)
      sa->portals[i].open_fraction = open_fraction;
  }
}

int swat3_sa_cell_at(const struct swat3_sa_world *sa, struct swat3_vec3 pos)
{
  if (!sa || sa->ncells <= 0)
    return -1;
  int best = -1;
  float best_vol = 1e30f;
  for (int i = 0; i < sa->ncells; i++) {
    const struct swat3_sa_cell *c = &sa->cells[i];
    if (pos.x >= c->bmin.x && pos.x <= c->bmax.x &&
        pos.y >= c->bmin.y && pos.y <= c->bmax.y &&
        pos.z >= c->bmin.z && pos.z <= c->bmax.z) {
      float vol = (c->bmax.x - c->bmin.x) * (c->bmax.y - c->bmin.y) *
                  (c->bmax.z - c->bmin.z);
      if (vol < best_vol) {
        best_vol = vol;
        best = i;
      }
    }
  }
  if (best >= 0)
    return best;

  float nearest = 1e30f;
  best = 0;
  for (int i = 0; i < sa->ncells; i++) {
    float d = v3_dist(pos, sa->cells[i].center);
    if (d < nearest) {
      nearest = d;
      best = i;
    }
  }
  return best;
}

static int floor_poly_bounds(const struct swat3_scn *scn, const struct swat3_scn_poly *poly,
                              struct swat3_sa_floor_poly *bounds)
{
  float x0 = INFINITY, z0 = INFINITY, x1 = -INFINITY, z1 = -INFINITY;
  float y_min = INFINITY, y_max = -INFINITY;
  for (uint16_t k = 0; k < poly->num_verts; k++) {
    uint32_t vi = scn->indices[poly->first_corner + k];
    if (vi >= scn->nverts)
      return 0;
    const struct swat3_vec3 v = scn->verts[vi];
    if (!isfinite(v.x) || !isfinite(v.z))
      return 0;
    if (v.x < x0) x0 = v.x;
    if (v.x > x1) x1 = v.x;
    if (v.z < z0) z0 = v.z;
    if (v.z > z1) z1 = v.z;
    if (v.y < y_min) y_min = v.y;
    if (v.y > y_max) y_max = v.y;
  }
  bounds->x0 = x0 - 2.f;
  bounds->z0 = z0 - 2.f;
  bounds->x1 = x1 + 2.f;
  bounds->z1 = z1 + 2.f;
  bounds->y_min = y_min - 1.0f;
  bounds->y_max = y_max + 1.0f;
  return 1;
}

static int sa_point_in_floor_poly_xz(const struct swat3_scn *scn,
                                     const struct swat3_scn_poly *poly,
                                     float x, float z)
{
  const float eps = 2.f;

  int inside = 0;
  int on_edge = 0;
  int near_edge = 0;
  struct swat3_vec3 a = scn->verts[scn->indices[poly->first_corner + poly->num_verts - 1u]];
  for (uint16_t k = 0; k < poly->num_verts; k++) {
    const struct swat3_vec3 b = scn->verts[scn->indices[poly->first_corner + k]];
    float ex = b.x - a.x, ez = b.z - a.z;
    float len2 = ex * ex + ez * ez;
    float dx, dz;
    if (len2 > 1e-6f) {
      float t = ((x - a.x) * ex + (z - a.z) * ez) / len2;
      if (t < 0.0f) t = 0.0f;
      else if (t > 1.0f) t = 1.0f;
      dx = x - (a.x + ex * t);
      dz = z - (a.z + ez * t);
    } else {
      dx = x - a.x;
      dz = z - a.z;
    }
    float dist2 = dx * dx + dz * dz;
    if (dist2 <= 1e-4f)
      on_edge = 1;
    if (dist2 <= eps * eps)
      near_edge = 1;
    if ((a.z > z) != (b.z > z)) {
      float x_int = a.x + (z - a.z) * (b.x - a.x) / (b.z - a.z);
      if (x < x_int)
        inside = !inside;
    }
    a = b;
  }
  if (inside || on_edge)
    return 2;
  return near_edge ? 1 : 0;
}

static int resolve_sa_cell_slot(const struct swat3_sa_world *sa, uint32_t cell_id)
{
  if (!sa || cell_id == UINT32_MAX || cell_id == SWAT3_BSP_NO_INDEX)
    return -1;
  if (cell_id < 256u) {
    int cached = sa->index_to_slot[cell_id];
    if (cached >= 0 && cached < sa->ncells &&
        sa->cells[cached].cell_index == (int)cell_id)
      return cached;
    if (sa->slot_lut_valid)
      return -1;
  }
  for (int i = 0; i < sa->ncells; i++) {
    if (sa->cells[i].cell_index >= 0 && (uint32_t)sa->cells[i].cell_index == cell_id)
      return i;
  }
  return -1;
}

static int parse_cell_index(const char *s, int *out)
{
  if (!s || !*s || !out)
    return 0;
  while (*s == ' ' || *s == '\t')
    s++;
  if (*s < '0' || *s > '9')
    return 0;
  errno = 0;
  char *end = NULL;
  unsigned long val = strtoul(s, &end, 10);
  if (errno != 0 || end == s)
    return 0;
  while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')
    end++;
  if (*end != '\0' || val > (unsigned long)INT_MAX ||
      val == (unsigned long)SWAT3_BSP_NO_INDEX)
    return 0;
  *out = (int)val;
  return 1;
}

static int is_walkable_floor_poly(const struct swat3_scn *scn,
                                  const struct swat3_scn_poly *poly)
{
  if (!scn || !poly || poly->num_verts < 3 || poly->plane_idx >= scn->nplanes ||
      (poly->flags & 0x0080u) != 0 ||
      (uint64_t)poly->first_corner + poly->num_verts > scn->ncorners)
    return 0;
  if (!(scn->planes[poly->plane_idx].ny >= 0.65f))
    return 0;
  const char *tn = poly->tex_name;
  if (sa_ieq(tn, "portal") || sa_ieq(tn, "hint") || sa_ieq(tn, "skip") ||
      sa_ieq(tn, "origin") || sa_ieq(tn, "null") || sa_ieq(tn, "nodraw") ||
      sa_ieq(tn, "clip") || sa_icontains(tn, "trigger"))
    return 0;
  return 1;
}

struct sa_floor_best {
  float near_y;
  int near_slot;
  int near_exact;
  float step_y;
  int step_slot;
  int step_exact;
  float deep_y;
  int deep_slot;
  int deep_exact;
  float unmapped_any_y;
  int has_unmapped_any;
  float unmapped_exact_y;
  int has_unmapped_exact;
  float unmapped_step_any_y;
  int has_unmapped_step_any;
  float unmapped_step_exact_y;
  int has_unmapped_step_exact;
};

static void update_floor_best(struct sa_floor_best *b, int slot, int hit,
                              float py, float y_ref)
{
  if (slot < 0) {
    if (py <= y_ref + 2.0f) {
      if (!b->has_unmapped_any || py > b->unmapped_any_y + 1e-3f) {
        b->unmapped_any_y = py;
        b->has_unmapped_any = 1;
      }
      if (hit >= 2 && (!b->has_unmapped_exact || py > b->unmapped_exact_y + 1e-3f)) {
        b->unmapped_exact_y = py;
        b->has_unmapped_exact = 1;
      }
    } else {
      if (!b->has_unmapped_step_any || py < b->unmapped_step_any_y - 1e-3f) {
        b->unmapped_step_any_y = py;
        b->has_unmapped_step_any = 1;
      }
      if (hit >= 2 && (!b->has_unmapped_step_exact || py < b->unmapped_step_exact_y - 1e-3f)) {
        b->unmapped_step_exact_y = py;
        b->has_unmapped_step_exact = 1;
      }
    }
    return;
  }
  if (py <= y_ref + 2.0f && py >= y_ref - 64.0f) {
    if (b->near_slot < 0 || hit > b->near_exact ||
        (hit == b->near_exact && py > b->near_y + 1e-3f)) {
      b->near_y = py;
      b->near_slot = slot;
      b->near_exact = hit;
    }
  } else if (py > y_ref + 2.0f) {
    if (b->step_slot < 0 || hit > b->step_exact ||
        (hit == b->step_exact && py < b->step_y - 1e-3f)) {
      b->step_y = py;
      b->step_slot = slot;
      b->step_exact = hit;
    }
  } else {
    if (b->deep_slot < 0 || hit > b->deep_exact ||
        (hit == b->deep_exact && py > b->deep_y + 1e-3f)) {
      b->deep_y = py;
      b->deep_slot = slot;
      b->deep_exact = hit;
    }
  }
}

static void eval_floor_candidate(const struct swat3_sa_world *sa,
                                 const struct swat3_scn *scn,
                                 const struct swat3_scn_poly *poly,
                                 const struct swat3_sa_floor_poly *bounds,
                                 float x, float y_ref, float z,
                                 struct sa_floor_best *b)
{
  if (x < bounds->x0 || x > bounds->x1 || z < bounds->z0 || z > bounds->z1)
    return;
  const struct swat3_plane *pl = &scn->planes[poly->plane_idx];
  const uint32_t index = scn->indices[poly->first_corner];
  if (index >= scn->nverts)
    return;
  const struct swat3_vec3 anchor = scn->verts[index];
  float py = anchor.y - (pl->nx * (x - anchor.x) + pl->nz * (z - anchor.z)) / pl->ny;
  if (!isfinite(py) || py > y_ref + 16.0f || py < y_ref - 128.0f)
    return;
  int hit = sa_point_in_floor_poly_xz(scn, poly, x, z);
  if (hit <= 0)
    return;
  update_floor_best(b, resolve_sa_cell_slot(sa, poly->cell_id), hit, py, y_ref);
}

static void eval_floor_poly_fast(const struct swat3_sa_world *sa,
                                 const struct swat3_scn *scn,
                                 const struct swat3_sa_floor_poly *fp,
                                 float x, float y_ref, float z, int exact_only,
                                 struct sa_floor_best *b)
{
  if (exact_only && b->near_slot >= 0 && b->near_exact == 2 && fp->y_max <= b->near_y)
    return;
  if (x < fp->x0 || x > fp->x1 || z < fp->z0 || z > fp->z1)
    return;
  float y_lower = y_ref - (exact_only ? 64.0f : 128.0f);
  if (fp->y_min > y_ref + 16.0f || fp->y_max < y_lower)
    return;
  float py = fp->anchor_y - (fp->nx * (x - fp->anchor_x) + fp->nz * (z - fp->anchor_z)) / fp->ny;
  if (!isfinite(py) || py > y_ref + 16.0f || py < y_lower)
    return;
  const struct swat3_scn_poly *poly = &scn->polys[fp->polygon];
  int hit = sa_point_in_floor_poly_xz(scn, poly, x, z);
  if (hit <= 0)
    return;
  int slot = sa->slot_lut_valid ? (int)fp->slot : resolve_sa_cell_slot(sa, poly->cell_id);
  update_floor_best(b, slot, hit, py, y_ref);
}

static int sa_grid_coord(float v, float g0, float inv)
{
  if (!isfinite(v) || !isfinite(g0) || !isfinite(inv) || inv <= 0.0f)
    return -1;
  float t = (v - g0) * inv;
  if (!isfinite(t))
    return -1;
  if (t <= 0.0f)
    return 0;
  if (t >= (float)(SWAT3_SA_FLOOR_GRID_DIM - 1))
    return SWAT3_SA_FLOOR_GRID_DIM - 1;
  return (int)t;
}

static int sa_poly_xz_grid_span(const struct swat3_sa_world *sa,
                                const struct swat3_sa_floor_poly *bounds,
                                int *c0, int *c1, int *r0, int *r1)
{
  *c0 = sa_grid_coord(bounds->x0, sa->floor_gx0, sa->floor_inv_dx);
  *c1 = sa_grid_coord(bounds->x1, sa->floor_gx0, sa->floor_inv_dx);
  *r0 = sa_grid_coord(bounds->z0, sa->floor_gz0, sa->floor_inv_dz);
  *r1 = sa_grid_coord(bounds->z1, sa->floor_gz0, sa->floor_inv_dz);
  return (*c0 >= 0 && *c1 >= *c0 && *r0 >= 0 && *r1 >= *r0);
}

static int mapped_floor_cell_at(const struct swat3_sa_world *sa,
                                const struct swat3_scn *scn,
                                float x, float y_ref, float z, int exact_only)
{
  if (!sa || sa->ncells <= 0 || !isfinite(x) || !isfinite(y_ref) || !isfinite(z))
    return -1;
  if (scn && scn->npolys > 0 && scn->polys && scn->planes && scn->verts && scn->indices) {
    struct sa_floor_best b = {
      .near_y = -1e9f, .near_slot = -1, .near_exact = 0,
      .step_y = 1e9f, .step_slot = -1, .step_exact = 0,
      .deep_y = -1e9f, .deep_slot = -1, .deep_exact = 0,
      .unmapped_any_y = -1e9f, .has_unmapped_any = 0,
      .unmapped_exact_y = -1e9f, .has_unmapped_exact = 0,
      .unmapped_step_any_y = 1e9f, .has_unmapped_step_any = 0,
      .unmapped_step_exact_y = 1e9f, .has_unmapped_step_exact = 0
    };
    if (sa->floor_grid_valid && sa->floor_scn_polys == (const void *)scn->polys &&
        sa->floor_scn_npolys == scn->npolys) {
      if (sa->floor_grid_off[SWAT3_SA_FLOOR_GRID_DIM * SWAT3_SA_FLOOR_GRID_DIM] == 0 ||
          x < sa->floor_gx0 || x > sa->floor_gx1 ||
          z < sa->floor_gz0 || z > sa->floor_gz1)
        return -1;
      int gx = sa_grid_coord(x, sa->floor_gx0, sa->floor_inv_dx);
      int gz = sa_grid_coord(z, sa->floor_gz0, sa->floor_inv_dz);
      if (gx < 0 || gz < 0)
        return -1;
      int cell = gz * SWAT3_SA_FLOOR_GRID_DIM + gx;
      uint32_t start = sa->floor_grid_off[cell];
      uint32_t end = sa->floor_grid_off[cell + 1];
      /* The index contains only validated walkable floor polygons. */
      for (uint32_t r = start; r < end; r++)
        eval_floor_poly_fast(sa, scn, &sa->floor_polys[sa->floor_grid_refs[r]],
                             x, y_ref, z, exact_only, &b);
    } else {
      for (uint32_t p = 0; p < scn->npolys; p++) {
        const struct swat3_scn_poly *poly = &scn->polys[p];
        struct swat3_sa_floor_poly bounds;
        if (is_walkable_floor_poly(scn, poly) && floor_poly_bounds(scn, poly, &bounds))
          eval_floor_candidate(sa, scn, poly, &bounds, x, y_ref, z, &b);
      }
    }
    for (int want_exact = 2; want_exact >= (exact_only ? 2 : 1); want_exact--) {
      int have_unmapped = (want_exact == 2) ? b.has_unmapped_exact : b.has_unmapped_any;
      float unm_y = (want_exact == 2) ? b.unmapped_exact_y : b.unmapped_any_y;
      int have_unmapped_step = (want_exact == 2) ? b.has_unmapped_step_exact : b.has_unmapped_step_any;
      float unm_step_y = (want_exact == 2) ? b.unmapped_step_exact_y : b.unmapped_step_any_y;
      if (b.near_slot >= 0 && b.near_exact == want_exact) {
        if (have_unmapped && unm_y > b.near_y + 2.0f)
          return -1;
        return b.near_slot;
      }
      if (b.step_slot >= 0 && b.step_exact == want_exact) {
        if ((have_unmapped && unm_y >= y_ref - 64.0f) ||
            (have_unmapped_step && unm_step_y < b.step_y - 1e-3f))
          return -1;
        return b.step_slot;
      }
      if (!exact_only && b.deep_slot >= 0 && b.deep_exact == want_exact) {
        if (have_unmapped &&
            (unm_y >= y_ref - 64.0f || unm_y > b.deep_y + 2.0f))
          return -1;
        return b.deep_slot;
      }
    }
  }
  return -1;
}

int swat3_sa_floor_cell_at(const struct swat3_sa_world *sa,
                           const struct swat3_scn *scn,
                           float x, float y_ref, float z)
{
  if (!isfinite(x) || !isfinite(y_ref) || !isfinite(z))
    return -1;
  int slot = mapped_floor_cell_at(sa, scn, x, y_ref, z, 0);
  return slot >= 0 ? slot : swat3_sa_cell_at(sa, (struct swat3_vec3){ x, y_ref, z });
}

static void prepare_door_panel(struct swat3_sa_door_panel *panel,
                                const struct swat3_scn_submodel *model);
static void add_compiled_portals(struct swat3_sa_world *sa, const struct swat3_scn *scn);
static void infer_floor_portals(struct swat3_sa_world *sa, const struct swat3_scn *scn);

static int parse_echo_field(const char *text, int max)
{
  char *end;
  long value = strtol(text, &end, 10);
  return end != text && !*end && value >= 0 && value <= max ? (int)value : -1;
}

void swat3_sa_apply_sound_environments(struct swat3_sa_world *sa,
                                       const struct swat3_dat_table *table)
{
  for (size_t i = 0; i < table->nrows; i++) {
    const struct swat3_dat_row *row = &table->rows[i];
    if (row->ncols != 5 || !sa_ieq(row->block, "SoundEnvironments"))
      continue;
    int count = parse_echo_field(row->cols[1], SWAT3_SA_MAX_ECHOES);
    int amplitude = parse_echo_field(row->cols[2], 4);
    int decay = parse_echo_field(row->cols[3], 4);
    char *end;
    double seconds = strtod(row->cols[4], &end);
    if (count < 0 || amplitude < 0 || decay < 0 || end == row->cols[4] || *end ||
        !isfinite(seconds) || seconds < 0.0 || seconds > 1.0)
      continue;
    long frames = lround(seconds * SWAT3_SA_SAMPLE_RATE);
    if (count && amplitude && frames == 0)
      continue;
    struct swat3_sa_echo echo = {0};
    float mix = 0.0f;
    if (count && amplitude) {
      echo.delay_frames = (uint16_t)frames;
      echo.count = (uint8_t)count;
      echo.decay = (float)decay / 4.0f;
      mix = (float)amplitude * (0.85f / 4.0f);
    }
    for (int k = 0; k < sa->ncells; k++) {
      struct swat3_sa_cell *cell = &sa->cells[k];
      if (sa_ieq(cell->sound_environment, row->cols[0])) {
        cell->reverb = mix;
        cell->has_reverb_preset = 1;
        cell->echo = echo;
      }
    }
  }
}

static void build_route_lower_bounds(struct swat3_sa_world *sa)
{
  for (int room = 0; room < sa->ncells; room++) {
    float *loss = sa->route_min_loss[room];
    uint8_t seen[SWAT3_SA_ROUTE_STATES] = {0};
    uint16_t pending[SWAT3_SA_ROUTE_STATES];
    size_t count = 0;
    for (int edge = 1; edge <= 2 * sa->nportals; edge++)
      loss[edge] = INFINITY;
    for (uint16_t edge = sa->first_portal_edge[room]; edge; edge = sa->next_portal_edge[edge]) {
      const uint16_t incoming = (edge & 1u) ? edge + 1 : edge - 1;
      loss[incoming] = 0.f;
      pending[count++] = incoming;
    }
    while (count) {
      size_t next = 0;
      for (size_t i = 1; i < count; i++) {
        if (loss[pending[i]] < loss[pending[next]])
          next = i;
      }
      const uint16_t arrival = pending[next];
      pending[next] = pending[--count];
      seen[arrival] = 1;
      const int p = (arrival - 1) / 2;
      const struct swat3_sa_portal *portal = &sa->portals[p];
      const int previous_room = (arrival & 1u) ? portal->cell_a : portal->cell_b;
      for (uint16_t edge = sa->first_portal_edge[previous_room]; edge;
           edge = sa->next_portal_edge[edge]) {
        const uint16_t preceding = (edge & 1u) ? edge + 1 : edge - 1;
        const int q = (preceding - 1) / 2;
        if (seen[preceding] || p == q)
          continue;
        const float candidate = loss[arrival] + 2.f + sa->portal_pair_loss[portal_pair_index(p, q)];
        if (candidate < loss[preceding]) {
          if (loss[preceding] == INFINITY)
            pending[count++] = preceding;
          loss[preceding] = candidate;
        }
      }
    }
  }
  sa->route_min_loss_valid = 1;
}

static void link_door_rooms(struct swat3_sa_world *sa, const struct swat3_scn *scn,
                            int door_idx, struct swat3_vec3 mid,
                            struct swat3_vec3 normal, float floor_y)
{
  struct swat3_vec3 pa = {mid.x + normal.x * 42.f, mid.y, mid.z + normal.z * 42.f};
  struct swat3_vec3 pb = {mid.x - normal.x * 42.f, mid.y, mid.z - normal.z * 42.f};
  int ca = swat3_sa_cell_at(sa, pa);
  int cb = swat3_sa_cell_at(sa, pb);
  if (ca == cb) {
    /* Overlapping room bounds require mapped floor surfaces on both sides. */
    ca = mapped_floor_cell_at(sa, scn, pa.x, floor_y, pa.z, 1);
    cb = mapped_floor_cell_at(sa, scn, pb.x, floor_y, pb.z, 1);
    /* The outer samples can overshoot narrow cells next to the doorway. */
    static const float offsets[] = {4.f, 8.f, 16.f, 32.f};
    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0] &&
                       (ca < 0 || cb < 0 || ca == cb); i++) {
      const float dx = normal.x * offsets[i], dz = normal.z * offsets[i];
      ca = mapped_floor_cell_at(sa, scn, mid.x + dx, floor_y, mid.z + dz, 1);
      cb = mapped_floor_cell_at(sa, scn, mid.x - dx, floor_y, mid.z - dz, 1);
    }
  }
  if (ca >= 0 && cb >= 0 && ca != cb)
    swat3_sa_add_portal(sa, ca, cb, door_idx, 0.0f, mid);
}

void swat3_sa_build_from_scn(struct swat3_sa_world *sa, const struct swat3_scn *scn)
{
  if (!sa)
    return;
  swat3_sa_init(sa);
  if (!scn)
    return;
  sa->scene = scn;

  uint8_t missing_ci[SWAT3_SA_MAX_CELLS];
  uint8_t has_origin[SWAT3_SA_MAX_CELLS];
  memset(missing_ci, 0, sizeof missing_ci);
  memset(has_origin, 0, sizeof has_origin);
  for (uint32_t e = 0; e < scn->nentities && sa->ncells < SWAT3_SA_MAX_CELLS; e++) {
    const struct swat3_scn_entity *ent = &scn->entities[e];
    const char *cls = swat3_scn_ent_get(ent, "classname");
    if (!sa_ieq(cls, "cell"))
      continue;
    const char *tname = swat3_scn_ent_get(ent, "targetname");
    struct swat3_vec3 org = { 0.f, 48.f, 0.f };
    int got_org = (parse_vec3(swat3_scn_ent_get(ent, "origin"), &org) == 0);

    float light = 0.72f;
    const char *ll = swat3_scn_ent_get(ent, "LightLevel");
    const char *ufl = swat3_scn_ent_get(ent, "UseFlashlight");
    if (ufl && atoi(ufl) != 0)
      light = 0.18f;
    else if (ll && atoi(ll) == 0 && tname &&
             (strstr(tname, "closet") || strstr(tname, "attic")))
      light = 0.22f;

    float noise = 24.0f;
    const char *nl = swat3_scn_ent_get(ent, "NoiseLevel");
    if (nl)
      noise = 20.0f + (float)atoi(nl) * 5.0f;

    struct swat3_vec3 bmin = { org.x - 140.f, org.y - 64.f, org.z - 140.f };
    struct swat3_vec3 bmax = { org.x + 140.f, org.y + 84.f, org.z + 140.f };
    const char *ci_s = swat3_scn_ent_get(ent, "cell_index");
    int cid = swat3_sa_add_cell(sa, tname ? tname : "room",
                                bmin, bmax, light, noise, 0.35f);
    if (cid >= 0) {
      has_origin[cid] = (uint8_t)got_org;
      sa->cells[cid].sound_environment = swat3_scn_ent_get(ent, "SoundEnvironment");
      sa->cells[cid].skybox_name = swat3_scn_ent_get(ent, "SkyboxName");
      sa->cells[cid].eax_preset = classify_eax_preset(&sa->cells[cid]);
      sa->cells[cid].cell_index = -1;
      const char *ci_trim = ci_s;
      while (ci_trim && (*ci_trim == ' ' || *ci_trim == '\t' ||
                         *ci_trim == '\r' || *ci_trim == '\n'))
        ci_trim++;
      int parsed_ci = -1;
      if (ci_trim && *ci_trim && parse_cell_index(ci_trim, &parsed_ci)) {
        if (resolve_sa_cell_slot(sa, (uint32_t)parsed_ci) < 0)
          sa->cells[cid].cell_index = parsed_ci;
      } else {
        missing_ci[cid] = 1;
      }
      sa->cells[cid].center = org;
    }
  }
  for (int i = 0; i < sa->ncells; i++) {
    if (missing_ci[i] && resolve_sa_cell_slot(sa, (uint32_t)i) < 0)
      sa->cells[i].cell_index = i;
  }
  memset(sa->index_to_slot, 0xff, sizeof sa->index_to_slot);
  for (int i = 0; i < sa->ncells; i++) {
    int ci = sa->cells[i].cell_index;
    if (ci >= 0 && ci < 256)
      sa->index_to_slot[ci] = (int16_t)i;
  }
  sa->slot_lut_valid = 1;

  if (scn->polys && scn->planes && scn->verts && scn->indices &&
      scn->npolys > 0) {
    enum { NCELL = SWAT3_SA_FLOOR_GRID_DIM * SWAT3_SA_FLOOR_GRID_DIM };
    float fx0 = INFINITY, fz0 = INFINITY, fx1 = -INFINITY, fz1 = -INFINITY;
    uint32_t fp_count = 0;
    int bad_floor = 0;
    for (uint32_t p = 0; p < scn->npolys && !bad_floor; p++) {
      const struct swat3_scn_poly *poly = &scn->polys[p];
      if (!is_walkable_floor_poly(scn, poly))
        continue;
      if (fp_count >= SWAT3_SA_FLOOR_POLY_CAP) {
        bad_floor = 1;
        break;
      }
      struct swat3_sa_floor_poly *fp = &sa->floor_polys[fp_count];
      if (!floor_poly_bounds(scn, poly, fp)) {
        bad_floor = 1;
        break;
      }
      const struct swat3_vec3 anchor = scn->verts[scn->indices[poly->first_corner]];
      const struct swat3_plane *pl = &scn->planes[poly->plane_idx];
      fp->polygon = p;
      fp->anchor_x = anchor.x;
      fp->anchor_y = anchor.y;
      fp->anchor_z = anchor.z;
      fp->nx = pl->nx;
      fp->ny = pl->ny;
      fp->nz = pl->nz;
      fp->slot = (int16_t)resolve_sa_cell_slot(sa, poly->cell_id);
      if (fp->x0 < fx0) fx0 = fp->x0;
      if (fp->x1 > fx1) fx1 = fp->x1;
      if (fp->z0 < fz0) fz0 = fp->z0;
      if (fp->z1 > fz1) fz1 = fp->z1;
      fp_count++;
    }
    uint32_t acc = 0;
    if (!bad_floor && fp_count > 0) {
      sa->floor_gx0 = fx0;
      sa->floor_gx1 = fx1;
      sa->floor_gz0 = fz0;
      sa->floor_gz1 = fz1;
      float span_x = sa->floor_gx1 - sa->floor_gx0;
      float span_z = sa->floor_gz1 - sa->floor_gz0;
      if (span_x < 1.0f) span_x = 1.0f;
      if (span_z < 1.0f) span_z = 1.0f;
      sa->floor_inv_dx = (float)SWAT3_SA_FLOOR_GRID_DIM / span_x;
      sa->floor_inv_dz = (float)SWAT3_SA_FLOOR_GRID_DIM / span_z;
      if (!isfinite(sa->floor_gx0) || !isfinite(sa->floor_gx1) ||
          !isfinite(sa->floor_gz0) || !isfinite(sa->floor_gz1) ||
          !isfinite(sa->floor_inv_dx) || !isfinite(sa->floor_inv_dz) ||
          sa->floor_inv_dx <= 0.0f || sa->floor_inv_dz <= 0.0f)
        bad_floor = 1;

      uint32_t counts[NCELL] = {0};
      uint32_t total_refs = 0;
      for (uint32_t fp_idx = 0; fp_idx < fp_count && !bad_floor; fp_idx++) {
        int c0 = 0, c1 = 0, r0 = 0, r1 = 0;
        if (!sa_poly_xz_grid_span(sa, &sa->floor_polys[fp_idx], &c0, &c1, &r0, &r1)) {
          bad_floor = 1;
          break;
        }
        for (int rz = r0; rz <= r1 && !bad_floor; rz++) {
          for (int cx = c0; cx <= c1; cx++) {
            if (total_refs >= SWAT3_SA_FLOOR_GRID_REFS) {
              bad_floor = 1;
              break;
            }
            counts[rz * SWAT3_SA_FLOOR_GRID_DIM + cx]++;
            total_refs++;
          }
        }
      }
      if (!bad_floor) {
        uint32_t cur[NCELL];
        for (int i = 0; i < NCELL; i++) {
          sa->floor_grid_off[i] = acc;
          cur[i] = acc;
          acc += counts[i];
        }
        sa->floor_grid_off[NCELL] = acc;
        for (uint32_t fp_idx = 0; fp_idx < fp_count; fp_idx++) {
          int c0 = 0, c1 = 0, r0 = 0, r1 = 0;
          if (!sa_poly_xz_grid_span(sa, &sa->floor_polys[fp_idx], &c0, &c1, &r0, &r1))
            continue;
          for (int rz = r0; rz <= r1; rz++) {
            for (int cx = c0; cx <= c1; cx++)
              sa->floor_grid_refs[cur[rz * SWAT3_SA_FLOOR_GRID_DIM + cx]++] = (uint16_t)fp_idx;
          }
        }
      }
    }
    if (!bad_floor) {
      sa->floor_scn_polys = scn->polys;
      sa->floor_scn_npolys = scn->npolys;
      sa->floor_grid_valid = 1;
      sa->floor_poly_count = fp_count;
      uint64_t h = UINT64_C(14695981039346656037);
      for (int i = 0; i <= NCELL; i++)
        h = sa_fnv1a_u32(h, sa->floor_grid_off[i]);
      for (uint32_t k = 0; k < acc; k++)
        h = sa_fnv1a_u32(h, sa->floor_grid_refs[k]);
      for (uint32_t k = 0; k < fp_count; k++) {
        const struct swat3_sa_floor_poly *fp = &sa->floor_polys[k];
        h = sa_fnv1a_u32(h, fp->polygon);
        h = sa_fnv1a_f32(h, fp->x0);
        h = sa_fnv1a_f32(h, fp->z0);
        h = sa_fnv1a_f32(h, fp->x1);
        h = sa_fnv1a_f32(h, fp->z1);
      }
      sa->floor_grid_hash = h ? h : UINT64_C(1);
    }
  }

  /* Refine cell bounds from polygons tagged with BSP leaf cell_idx */
  uint8_t has_poly[SWAT3_SA_MAX_CELLS];
  struct swat3_vec3 pmin[SWAT3_SA_MAX_CELLS];
  struct swat3_vec3 pmax[SWAT3_SA_MAX_CELLS];
  memset(has_poly, 0, sizeof has_poly);
  memset(pmin, 0, sizeof pmin);
  memset(pmax, 0, sizeof pmax);
  if (scn->polys && scn->indices && scn->verts && scn->nverts > 0) {
    for (uint32_t p = 0; p < scn->npolys; p++) {
      const struct swat3_scn_poly *poly = &scn->polys[p];
      if (poly->num_verts == 0 ||
          (uint64_t)poly->first_corner + poly->num_verts > scn->ncorners)
        continue;
      int slot = resolve_sa_cell_slot(sa, poly->cell_id);
      if (slot < 0 || slot >= sa->ncells)
        continue;
      for (uint16_t k = 0; k < poly->num_verts; k++) {
        uint32_t vi = scn->indices[poly->first_corner + k];
        if (vi >= scn->nverts)
          continue;
        struct swat3_vec3 v = scn->verts[vi];
        if (!isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z))
          continue;
        if (!has_poly[slot]) {
          pmin[slot] = v;
          pmax[slot] = v;
          has_poly[slot] = 1;
        } else {
          if (v.x < pmin[slot].x) pmin[slot].x = v.x;
          if (v.y < pmin[slot].y) pmin[slot].y = v.y;
          if (v.z < pmin[slot].z) pmin[slot].z = v.z;
          if (v.x > pmax[slot].x) pmax[slot].x = v.x;
          if (v.y > pmax[slot].y) pmax[slot].y = v.y;
          if (v.z > pmax[slot].z) pmax[slot].z = v.z;
        }
      }
    }
  }
  for (int i = 0; i < sa->ncells; i++) {
    if (!has_poly[i])
      continue;
    if (pmax[i].x - pmin[i].x < 64.0f) {
      float mx = 0.5f * (pmin[i].x + pmax[i].x);
      pmin[i].x = mx - 32.0f;
      pmax[i].x = mx + 32.0f;
    }
    if (pmax[i].z - pmin[i].z < 64.0f) {
      float mz = 0.5f * (pmin[i].z + pmax[i].z);
      pmin[i].z = mz - 32.0f;
      pmax[i].z = mz + 32.0f;
    }
    pmin[i].y -= 4.0f;
    if (pmax[i].y < pmin[i].y + 96.0f)
      pmax[i].y = pmin[i].y + 96.0f;
    if (!has_origin[i]) {
      sa->cells[i].center.x = 0.5f * (pmin[i].x + pmax[i].x);
      sa->cells[i].center.y = 0.5f * (pmin[i].y + pmax[i].y);
      sa->cells[i].center.z = 0.5f * (pmin[i].z + pmax[i].z);
      sa->cells[i].bmin = pmin[i];
      sa->cells[i].bmax = pmax[i];
    } else {
      if (pmin[i].x < sa->cells[i].bmin.x) sa->cells[i].bmin.x = pmin[i].x;
      if (pmin[i].y < sa->cells[i].bmin.y) sa->cells[i].bmin.y = pmin[i].y;
      if (pmin[i].z < sa->cells[i].bmin.z) sa->cells[i].bmin.z = pmin[i].z;
      if (pmax[i].x > sa->cells[i].bmax.x) sa->cells[i].bmax.x = pmax[i].x;
      if (pmax[i].y > sa->cells[i].bmax.y) sa->cells[i].bmax.y = pmax[i].y;
      if (pmax[i].z > sa->cells[i].bmax.z) sa->cells[i].bmax.z = pmax[i].z;
    }
    sa->cells[i].eax_preset = classify_eax_preset(&sa->cells[i]);
  }

  /* Link cells connected by Door entities (door_idx aligned with sim->doors) */
  int door_idx = 0;
  for (uint32_t e = 0; e < scn->nentities && door_idx < SWAT3_SA_MAX_DOORS; e++) {
    const struct swat3_scn_entity *ent = &scn->entities[e];
    if (!sa_ieq(swat3_scn_ent_get(ent, "classname"), "Door"))
      continue;
    if (ent->model_idx < 1 || (uint32_t)ent->model_idx > scn->nsubmodels)
      continue;
    sa->door_tracked[door_idx] = 1;
    sa->door_open[door_idx] = 0.0f;
    struct swat3_sa_door_panel *panel = &sa->door_panels[door_idx];
    panel->model = (uint32_t)ent->model_idx - 1;
    if (scn->submodels)
      prepare_door_panel(panel, &scn->submodels[panel->model]);
    struct swat3_vec3 o1 = { 0,0,0 }, o2 = { 0,0,0 };
    const char *s1 = swat3_scn_ent_get(ent, "Origin");
    const char *s2 = swat3_scn_ent_get(ent, "Origin2");
    if (parse_vec3(s1, &o1) == 0) {
      if (parse_vec3(s2, &o2) != 0)
        o2 = o1;
      float floor_y = 0.5f * (o1.y + o2.y);
      struct swat3_vec3 mid = {
        0.5f * (o1.x + o2.x),
        floor_y + 36.0f,
        0.5f * (o1.z + o2.z)
      };
      float dx = o2.x - o1.x, dz = o2.z - o1.z;
      float len = sqrtf(dx * dx + dz * dz);
      struct swat3_vec3 nrm = (len > 1.f)
          ? (struct swat3_vec3){ -dz / len, 0.f, dx / len }
          : (struct swat3_vec3){ 0.f, 0.f, 1.f };
      link_door_rooms(sa, scn, door_idx, mid, nrm, floor_y);
    }
    door_idx++;
  }

  const int first_sliding_door = door_idx;
  for (uint32_t e = 0; e < scn->nentities && door_idx < SWAT3_SA_MAX_DOORS; e++) {
    const struct swat3_scn_entity *ent = &scn->entities[e];
    if (!sa_ieq(swat3_scn_ent_get(ent, "classname"), "SlidingDoor"))
      continue;
    if (ent->model_idx < 1 || (uint32_t)ent->model_idx > scn->nsubmodels)
      continue;
    sa->door_tracked[door_idx] = 1;
    sa->door_open[door_idx] = 0.0f;
    struct swat3_sa_door_panel *panel = &sa->door_panels[door_idx];
    panel->model = (uint32_t)ent->model_idx - 1;
    if (scn->submodels)
      prepare_door_panel(panel, &scn->submodels[panel->model]);
    door_idx++;
  }

  sa->nscene_doors = door_idx;
  prepare_sight_blocks(sa, scn);
#if !defined(_WIN32)
  pthread_mutex_lock(&world_grid_mutex);
#endif
  build_world_grid(scn);
#if !defined(_WIN32)
  pthread_mutex_unlock(&world_grid_mutex);
#endif

  /* Link AssociatedCell pairs (open archways). */
  int has_portal_markers = 0;
  for (uint32_t e = 0; e < scn->nentities; e++) {
    const struct swat3_scn_entity *ent = &scn->entities[e];
    const char *kind = swat3_scn_ent_get(ent, "classname");
    has_portal_markers |= sa_ieq(kind, "func_portal");
    if (!sa_ieq(kind, "cell"))
      continue;
    const char *tn = swat3_scn_ent_get(ent, "targetname");
    const char *asc = swat3_scn_ent_get(ent, "AssociatedCell");
    if (tn && asc) {
      int ca = -1, cb = -1;
      for (int i = 0; i < sa->ncells; i++) {
        if (sa_ieq(sa->cells[i].name, tn)) ca = i;
        if (sa_ieq(sa->cells[i].name, asc)) cb = i;
      }
      if (ca >= 0 && cb >= 0 && ca != cb) {
        struct swat3_vec3 mid = {
          0.5f * (sa->cells[ca].center.x + sa->cells[cb].center.x),
          0.5f * (sa->cells[ca].center.y + sa->cells[cb].center.y),
          0.5f * (sa->cells[ca].center.z + sa->cells[cb].center.z)
        };
        swat3_sa_add_portal(sa, ca, cb, -1, 1.0f, mid);
      }
    }
  }
  if (scn->ncompiled_portals)
    add_compiled_portals(sa, scn);
  if (first_sliding_door < door_idx && scn->submodels) {
    uint8_t linked[SWAT3_SA_MAX_DOORS] = {0};
    for (int i = 0; i < sa->nportals; i++) {
      int idx = sa->portals[i].door_idx;
      if (idx >= first_sliding_door && idx < door_idx)
        linked[idx] = 1;
    }
    for (int i = first_sliding_door; i < door_idx; i++) {
      if (linked[i])
        continue;
      /* Origin2 describes travel. Use the closed panel to find the doorway. */
      const struct swat3_scn_submodel *model = &scn->submodels[sa->door_panels[i].model];
      const struct swat3_vec3 lo = model->bmin, hi = model->bmax;
      const float width = hi.x - lo.x, depth = hi.z - lo.z;
      if (!isfinite(width) || !isfinite(depth) || !isfinite(hi.y - lo.y) ||
          width < 0.f || depth < 0.f || width == depth || hi.y <= lo.y)
        continue;
      const struct swat3_vec3 mid = {lo.x + 0.5f * width, lo.y + 0.5f * (hi.y - lo.y),
                                    lo.z + 0.5f * depth};
      const struct swat3_vec3 normal = width < depth ? (struct swat3_vec3){1, 0, 0}
                                                     : (struct swat3_vec3){0, 0, 1};
      link_door_rooms(sa, scn, i, mid, normal, lo.y);
    }
  }
  if (has_portal_markers && sa->nportals == 0 && sa->ncells > 1 && sa->floor_grid_valid)
    infer_floor_portals(sa, scn);
  build_route_lower_bounds(sa);
}

int swat3_sa_perception_cell_at(const struct swat3_sa_world *sa, struct swat3_vec3 pos)
{
  /* Prefer the mapped floor to overlapping room bounds. */
  if (sa && sa->scene && sa->floor_grid_valid) {
    int slot = mapped_floor_cell_at(sa, sa->scene, pos.x, pos.y, pos.z, 1);
    if (slot >= 0)
      return slot;
  }
  return swat3_sa_cell_at(sa, pos);
}

static float event_base_db(enum swat3_sa_event_kind k)
{
  switch (k) {
  case SWAT3_SA_GUNSHOT_UNSUPPRESSED: return 112.0f;
  case SWAT3_SA_GUNSHOT_SUPPRESSED:   return 74.0f;
  case SWAT3_SA_BREACH_C2:            return 122.0f;
  case SWAT3_SA_FLASHBANG:            return 118.0f;
  case SWAT3_SA_SHOUT:                return 90.0f;
  case SWAT3_SA_DOOR:                 return 68.0f;
  case SWAT3_SA_FOOTSTEP_RUN:         return 64.0f;
  case SWAT3_SA_FOOTSTEP_STEALTH:     return 36.0f;
  case SWAT3_SA_RADIO:                return 46.0f;
  }
  return 60.0f;
}

static float dist_loss_db(float inches)
{
  return 6.0f * log2f(1.0f + inches / 56.0f);
}

void swat3_sa_propagate(const struct swat3_sa_world *sa,
                        enum swat3_sa_event_kind kind,
                        struct swat3_vec3 src_pos,
                        struct swat3_vec3 listener_pos,
                        int same_squad_radio,
                        struct swat3_sa_hearing *out)
{
  swat3_sa_propagate_adjusted(sa, kind, src_pos, listener_pos, same_squad_radio, 0.f, out);
}

void swat3_sa_propagate_adjusted(const struct swat3_sa_world *sa,
                                 enum swat3_sa_event_kind kind,
                                 struct swat3_vec3 src_pos,
                                 struct swat3_vec3 listener_pos,
                                 int same_squad_radio, float source_db_offset,
                                 struct swat3_sa_hearing *out)
{
  if (!out)
    return;
  memset(out, 0, sizeof *out);
  out->arrival_cell = -1;

  int lc = swat3_sa_perception_cell_at(sa, listener_pos);
  if (lc >= 0) out->eax_preset = sa->cells[lc].eax_preset;

  if (kind == SWAT3_SA_RADIO && same_squad_radio) {
    out->heard = 1;
    out->perceived_db = 75.0f;
    out->lowpass_cutoff = 1.0f;
    out->reverb_mix = 0.05f;
    out->hops = 0;
    out->arrival_dir = v3_dir(listener_pos, src_pos);
    out->arrival_pos = src_pos;
    return;
  }

  float base_db = event_base_db(kind) + source_db_offset;
  int sc = swat3_sa_perception_cell_at(sa, src_pos);
  float noise_floor = 24.0f;
  float rev = 0.25f;
  if (lc >= 0) {
    const struct swat3_sa_cell *listener = &sa->cells[lc];
    out->echo = listener->echo;
    rev = listener->reverb;
    noise_floor = (listener->noise_disabled_by & sa->disarmed_devices)
                ? listener->quiet_noise_db : listener->noise_db;
  }

  if (!sa || sc < 0 || lc < 0 || sc == lc) {
    float d = v3_dist(src_pos, listener_pos);
    out->perceived_db = base_db - dist_loss_db(d);
    out->lowpass_cutoff = 1.0f;
    out->reverb_mix = rev;
    out->hops = 0;
    out->arrival_dir = v3_dir(listener_pos, src_pos);
    out->arrival_pos = src_pos;
    out->heard = (out->perceived_db > noise_floor + 3.0f) ? 1 : 0;
    return;
  }

  /* A room can be reached through different openings. Each arrival edge
   * keeps its own position and cost until the route reaches the listener. */
  float path_loss[SWAT3_SA_ROUTE_STATES];
  float rank[SWAT3_SA_ROUTE_STATES];
  const float *bounds = sa->route_min_loss_valid ? sa->route_min_loss[lc] : NULL;
  uint16_t predecessor[SWAT3_SA_ROUTE_STATES];
  uint8_t state[SWAT3_SA_ROUTE_STATES] = {0};
  uint16_t pending[SWAT3_SA_ROUTE_STATES];
  int npending = 1;
  uint16_t listener_edge = 0;
  float listener_loss = INFINITY;
  pending[0] = 0;
  path_loss[0] = 0.f;
  rank[0] = 0.f;

  while (npending) {
    int next = 0;
    uint16_t arrival = pending[0];
    for (int i = 1; i < npending; i++) {
      const uint16_t edge = pending[i];
      if (rank[edge] < rank[arrival] ||
          (rank[edge] == rank[arrival] && edge < arrival)) {
        next = i;
        arrival = edge;
      }
    }
    if (rank[arrival] > listener_loss)
      break;
    pending[next] = pending[--npending];
    state[arrival] = 2;

    const int previous = arrival ? (arrival - 1) / 2 : -1;
    const struct swat3_sa_portal *entry = previous >= 0 ? &sa->portals[previous] : NULL;
    const int room = entry ? ((arrival & 1u) ? entry->cell_b : entry->cell_a) : sc;
    for (uint16_t edge = sa->first_portal_edge[room]; edge; edge = sa->next_portal_edge[edge]) {
      const int p = (edge - 1) / 2;
      if (p == previous || state[edge] == 2 || (bounds && bounds[edge] == INFINITY))
        continue;
      const struct swat3_sa_portal *portal = &sa->portals[p];
      const int destination = portal->cell_a == room ? portal->cell_b : portal->cell_a;
      const float openness = portal->open_fraction;
      const float attenuation = 2.f * openness + 14.5f * (1.f - openness);
      const float travel = entry ? sa->portal_pair_loss[portal_pair_index(previous, p)]
                                 : dist_loss_db(v3_dist(src_pos, portal->pos)) * 0.55f;
      float candidate = path_loss[arrival] + attenuation + travel;
      if (destination == lc) {
        candidate += dist_loss_db(v3_dist(portal->pos, listener_pos)) * 0.55f;
        if (candidate < listener_loss || (candidate == listener_loss && edge < listener_edge)) {
          listener_edge = edge;
          listener_loss = candidate;
          predecessor[edge] = arrival;
        }
        continue;
      }
      const float estimate = candidate + (bounds ? bounds[edge] : 0.f);
      if (estimate > listener_loss || !(candidate < (state[edge] ? path_loss[edge] : INFINITY)))
        continue;
      if (!state[edge]) {
        state[edge] = 1;
        pending[npending++] = edge;
      }
      path_loss[edge] = candidate;
      rank[edge] = estimate;
      predecessor[edge] = arrival;
    }
  }

  if (listener_edge) {
    const struct swat3_sa_portal *last = &sa->portals[(listener_edge - 1) / 2];
    out->perceived_db = base_db - listener_loss;
    out->lowpass_cutoff = 1.f;
    out->reverb_mix = rev;
    int count = 0;
    for (uint16_t edge = listener_edge; edge; edge = predecessor[edge])
      pending[count++] = edge;
    out->hops = count;
    while (count) {
      const int p = (pending[--count] - 1) / 2;
      const float openness = sa->portals[p].open_fraction;
      out->lowpass_cutoff *= 0.94f * openness + 0.28f * (1.f - openness);
    }
    out->arrival_dir = v3_dir(listener_pos, last->pos);
    out->arrival_pos = last->pos;
    out->arrival_cell = sc;
  } else {
    /* Through solid structural walls when no portal chain connects cells */
    float d = v3_dist(src_pos, listener_pos);
    out->perceived_db = base_db - 32.0f - dist_loss_db(d);
    out->lowpass_cutoff = 0.14f;
    out->reverb_mix = rev;
    out->hops = 0;
    out->arrival_dir = v3_dir(listener_pos, src_pos);
    out->arrival_pos = listener_pos;
  }
  out->heard = (out->perceived_db > noise_floor + 3.0f) ? 1 : 0;
}

static const float sight_edge_epsilon = 0.001f;

static int sight_projection_axis(const struct swat3_plane *plane)
{
  const float x = fabsf(plane->nx), y = fabsf(plane->ny), z = fabsf(plane->nz);
  return x >= y && x >= z ? 0 : (y >= z ? 1 : 2);
}

static int point_in_sight_poly(struct swat3_vec3 hit, const struct swat3_plane *plane,
                               const struct swat3_scn_poly *poly,
                               uint32_t nverts, const struct swat3_vec3 *verts,
                               const uint32_t *indices)
{
  /* Drop the dominant normal axis so sloping and vertical faces keep their
   * shape after projection. Count crossings with a half-open vertex rule. */
  const int axis = sight_projection_axis(plane);
  float u = axis == 0 ? hit.y : hit.x;
  float v = axis == 2 ? hit.y : hit.z;
  uint32_t last = indices[poly->first_corner + poly->num_verts - 1u];
  if (last >= nverts)
    return 0;
  float prev_u = axis == 0 ? verts[last].y : verts[last].x;
  float prev_v = axis == 2 ? verts[last].y : verts[last].z;
  int inside = 0, on_edge = 0;
  const float epsilon = sight_edge_epsilon;

  for (uint16_t k = 0; k < poly->num_verts; k++) {
    uint32_t index = indices[poly->first_corner + k];
    if (index >= nverts)
      return 0;
    float next_u = axis == 0 ? verts[index].y : verts[index].x;
    float next_v = axis == 2 ? verts[index].y : verts[index].z;
    float du = next_u - prev_u, dv = next_v - prev_v;
    float cross = du * (v - prev_v) - dv * (u - prev_u);
    if ((prev_v > v) != (next_v > v) && (dv > 0 ? cross > 0 : cross < 0))
      inside = !inside;
    if (fabsf(cross) <= epsilon * (fabsf(du) + fabsf(dv)) &&
        u >= fminf(prev_u, next_u) - epsilon && u <= fmaxf(prev_u, next_u) + epsilon &&
        v >= fminf(prev_v, next_v) - epsilon && v <= fmaxf(prev_v, next_v) + epsilon)
      on_edge = 1;
    prev_u = next_u;
    prev_v = next_v;
  }
  return inside || on_edge;
}

static int segment_hits_bsp_polys(struct swat3_vec3 a, struct swat3_vec3 b,
                                  uint32_t npolys, const struct swat3_scn_poly *polys,
                                  uint32_t nplanes, const struct swat3_plane *planes,
                                  uint32_t nverts, const struct swat3_vec3 *verts,
                                  uint32_t ncorners, const uint32_t *indices,
                                  const float (*bounds)[2], uint32_t *out_hit_poly)
{
  if (out_hit_poly)
    *out_hit_poly = UINT32_MAX;
  if (!polys || !planes || !verts || !indices)
    return 0;
  float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
  for (uint32_t i = 0; i < npolys; i++) {
    const struct swat3_scn_poly *p = &polys[i];
    if (p->num_verts < 3 || p->plane_idx >= nplanes ||
        (uint64_t)p->first_corner + p->num_verts > ncorners || p->alpha < 40u)
      continue;
    const struct swat3_plane *pl = &planes[p->plane_idx];
    /* In authored and retail scenes, the face vertices share coordinates. */
    uint32_t index = indices[p->first_corner];
    if (index >= nverts)
      continue;
    const struct swat3_vec3 v = verts[index];
    float dist = pl->nx * v.x + pl->ny * v.y + pl->nz * v.z;
    float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - dist;
    float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - dist;
    if ((d0 > 0.5f && d1 < -0.5f) || (d0 < -0.5f && d1 > 0.5f)) {
      float t = d0 / (d0 - d1);
      struct swat3_vec3 hit = { a.x + dx * t, a.y + dy * t, a.z + dz * t };
      if (bounds) {
        /* This is the coordinate used by the half-open crossing test.
         * Outside these bounds neither a crossing nor an edge hit is possible. */
        const float v = sight_projection_axis(pl) == 2 ? hit.y : hit.z;
        if (v < bounds[i][0] || v > bounds[i][1])
          continue;
      }
      if (point_in_sight_poly(hit, pl, p, nverts, verts, indices) && !is_nonblocking_poly(p)) {
        if (out_hit_poly)
          *out_hit_poly = i;
        return 1;
      }
    }
  }
  return 0;
}

static int world_poly_blocks_segment(const struct swat3_scn *scn, uint32_t idx,
                                     struct swat3_vec3 a, struct swat3_vec3 b)
{
  if (idx >= scn->npolys || !scn->polys)
    return 0;
  return segment_hits_bsp_polys(a, b, 1, &scn->polys[idx],
                                scn->nplanes, scn->planes, scn->nverts, scn->verts,
                                scn->ncorners, scn->indices, NULL, NULL);
}

enum { SIGHT_ROW_Y, SIGHT_ROW_Z, SIGHT_UNBOUNDED = 4 };

static int bounded_sight_vector(struct swat3_vec3 v)
{
  /* Keep the float plane expressions finite. Unusual input uses the full
   * polygon query. */
  return fabsf(v.x) <= 0x1p35f && fabsf(v.y) <= 0x1p35f && fabsf(v.z) <= 0x1p35f;
}

static void prepare_sight_blocks(struct swat3_sa_world *sa, const struct swat3_scn *scn)
{
  enum { SIGHT_BLOCK_MIN_FACES = 128 };
  if (!sa || !scn || !scn->polys || !scn->planes || !scn->verts || !scn->indices ||
      scn->npolys < SIGHT_BLOCK_MIN_FACES)
    return;

  uint32_t stride = SWAT3_SA_SIGHT_BLOCK_FACES;
  if (scn->npolys > stride * (uint32_t)SWAT3_SA_MAX_SIGHT_BLOCKS)
    stride = (scn->npolys - 1u) / (uint32_t)SWAT3_SA_MAX_SIGHT_BLOCKS + 1u;
  const uint32_t nblocks = (scn->npolys - 1u) / stride + 1u;
  if (nblocks > (uint32_t)SWAT3_SA_MAX_SIGHT_BLOCKS)
    return;
  for (uint32_t g = 0; g < nblocks; g++) {
    struct swat3_sa_sight_block *blk = &sa->sight_blocks[g];
    *blk = (struct swat3_sa_sight_block){
      { FLT_MAX, FLT_MAX, FLT_MAX }, { -FLT_MAX, -FLT_MAX, -FLT_MAX }
    };
    const uint32_t first = g * stride;
    const uint32_t limit = scn->npolys - first < stride
                         ? scn->npolys : first + stride;
    for (uint32_t i = first; i < limit; i++) {
      const struct swat3_scn_poly *p = &scn->polys[i];
      if (p->num_verts < 3 || p->plane_idx >= scn->nplanes)
        continue;
      if ((uint64_t)p->first_corner + p->num_verts > scn->ncorners)
        return;
      const struct swat3_plane *pl = &scn->planes[p->plane_idx];
      if (!bounded_sight_vector((struct swat3_vec3){ pl->nx, pl->ny, pl->nz }))
        return;
      for (uint32_t j = 0; j < p->num_verts; j++) {
        const uint32_t idx = scn->indices[p->first_corner + j];
        if (idx >= scn->nverts)
          return;
        const struct swat3_vec3 v = scn->verts[idx];
        if (!bounded_sight_vector(v))
          return;
        const float xyz[3] = { v.x, v.y, v.z };
        for (int ax = 0; ax < 3; ax++) {
          if (xyz[ax] < blk->lower[ax]) blk->lower[ax] = xyz[ax];
          if (xyz[ax] > blk->upper[ax]) blk->upper[ax] = xyz[ax];
        }
      }
    }
    if (blk->lower[0] <= blk->upper[0]) {
      for (int ax = 0; ax < 3; ax++) {
        blk->lower[ax] -= 0.5f;
        blk->upper[ax] += 0.5f;
      }
    }
  }
  sa->sight_scn_polys = scn->polys;
  sa->sight_scn_npolys = scn->npolys;
  sa->sight_block_faces = stride;
  sa->sight_blocks_valid = 1;
}

/* One process-local cache; scene storage is borrowed and never modified. */
struct sa_grid_poly {
  float lo[3], hi[3], umin, umax, vmin, vmax;
};
_Static_assert(sizeof(struct sa_grid_poly) == 10 * sizeof(float),
               "Sight grid polygon bounds must have no padding");

struct sa_world_grid {
  const struct swat3_scn_poly *polys;
  const struct swat3_vec3 *verts;
  const struct swat3_plane *planes;
  const uint32_t *indices;
  uint32_t npolys, nverts, nplanes, ncorners, stamp;
  uint64_t fingerprint;
  struct sa_grid_poly *bounds;
  uint32_t *offsets, *cell_polys, *visits;
  double x0, z0, sx, sz, max_normal;
  int valid;
};
static struct sa_world_grid world_grid;

enum { SA_GRID_DIM = 128, SA_GRID_CELLS = SA_GRID_DIM * SA_GRID_DIM };

static uint64_t grid_fingerprint(const struct swat3_scn *scn)
{
  uint64_t h = UINT64_C(14695981039346656037);
  h = sa_fnv1a_u32(h, scn->npolys);
  h = sa_fnv1a_u32(h, scn->nverts);
  h = sa_fnv1a_u32(h, scn->nplanes);
  h = sa_fnv1a_u32(h, scn->ncorners);
  for (int i = 0; i < 3; i++) {
    if (scn->npolys) {
      uint32_t n = i == 0 ? 0 : (i == 1 ? scn->npolys / 2 : scn->npolys - 1);
      const struct swat3_scn_poly *p = &scn->polys[n];
      for (size_t j = 0; j < sizeof p->tex_name; j++)
        h = (h ^ (uint8_t)p->tex_name[j]) * UINT64_C(1099511628211);
      h = sa_fnv1a_u32(h, p->alpha);
      h = sa_fnv1a_u32(h, p->num_verts);
      h = sa_fnv1a_u32(h, p->first_corner);
      h = sa_fnv1a_u32(h, p->plane_idx);
    }
    if (scn->nverts) {
      uint32_t n = i == 0 ? 0 : (i == 1 ? scn->nverts / 2 : scn->nverts - 1);
      const struct swat3_vec3 *v = &scn->verts[n];
      h = sa_fnv1a_f32(h, v->x); h = sa_fnv1a_f32(h, v->y); h = sa_fnv1a_f32(h, v->z);
    }
    if (scn->ncorners) {
      uint32_t n = i == 0 ? 0 : (i == 1 ? scn->ncorners / 2 : scn->ncorners - 1);
      h = sa_fnv1a_u32(h, scn->indices[n]);
    }
    if (scn->nplanes) {
      uint32_t n = i == 0 ? 0 : (i == 1 ? scn->nplanes / 2 : scn->nplanes - 1);
      const struct swat3_plane *p = &scn->planes[n];
      h = sa_fnv1a_f32(h, p->nx); h = sa_fnv1a_f32(h, p->ny); h = sa_fnv1a_f32(h, p->nz);
    }
  }
  return h;
}

static int grid_coord(double value, double origin, double scale)
{
  double v = (value - origin) * scale;
  if (!(v > 0.0)) return 0;
  if (v >= SA_GRID_DIM - 1) return SA_GRID_DIM - 1;
  return (int)v;
}

static void build_world_grid(const struct swat3_scn *scn)
{
  struct sa_world_grid *g = &world_grid;
  free(g->bounds); free(g->offsets); free(g->cell_polys); free(g->visits);
  memset(g, 0, sizeof *g);
  if (!scn || !scn->npolys || !scn->polys || !scn->planes || !scn->verts || !scn->indices)
    return;
  g->polys = scn->polys; g->verts = scn->verts; g->planes = scn->planes;
  g->indices = scn->indices; g->npolys = scn->npolys; g->nverts = scn->nverts;
  g->nplanes = scn->nplanes; g->ncorners = scn->ncorners;
  g->fingerprint = grid_fingerprint(scn);
  g->bounds = calloc(g->npolys, sizeof *g->bounds);
  g->visits = calloc(g->npolys, sizeof *g->visits);
  g->offsets = calloc(SA_GRID_CELLS + 1, sizeof *g->offsets);
  if (!g->bounds || !g->visits || !g->offsets) return;
  double xmin = DBL_MAX, xmax = -DBL_MAX, zmin = DBL_MAX, zmax = -DBL_MAX;
  double sx[2048], sz[2048];
  size_t ns = 0;
  uint32_t blocking_count = 0;
  const uint32_t stride = g->npolys > 2048u ? g->npolys / 2048u : 1u;
  for (uint32_t i = 0; i < g->npolys; i++) {
    const struct swat3_scn_poly *p = &g->polys[i];
    struct sa_grid_poly *q = &g->bounds[i];
    /* A valid projected minimum is finite after the vertex bounds check. */
    q->umin = INFINITY;
    if (p->num_verts < 3 || p->plane_idx >= g->nplanes ||
        (uint64_t)p->first_corner + p->num_verts > g->ncorners || is_nonblocking_poly(p))
      continue;
    const struct swat3_plane *pl = &g->planes[p->plane_idx];
    const float normal[3] = { pl->nx, pl->ny, pl->nz };
    if (!isfinite(normal[0]) || !isfinite(normal[1]) || !isfinite(normal[2]))
      return;
    const int axis = sight_projection_axis(pl);
    if (normal[axis] == 0.f)
      continue;
    for (int k = 0; k < 3; k++) { q->lo[k] = FLT_MAX; q->hi[k] = -FLT_MAX; }
    for (uint32_t j = 0; j < p->num_verts; j++) {
      uint32_t idx = g->indices[p->first_corner + j];
      if (idx >= g->nverts) goto invalid_poly;
      const struct swat3_vec3 v = g->verts[idx];
      const float xyz[3] = { v.x, v.y, v.z };
      for (int k = 0; k < 3; k++) {
        if (!isfinite(xyz[k]) || fabsf(xyz[k]) > 0x1p35f) return;
        if (xyz[k] < q->lo[k]) q->lo[k] = xyz[k];
        if (xyz[k] > q->hi[k]) q->hi[k] = xyz[k];
      }
    }
    {
      int u = axis == 0 ? 1 : 0, v = axis == 2 ? 1 : 2;
      q->umin = q->lo[u] - sight_edge_epsilon; q->umax = q->hi[u] + sight_edge_epsilon;
      q->vmin = q->lo[v] - sight_edge_epsilon; q->vmax = q->hi[v] + sight_edge_epsilon;
      /* The old test uses the first vertex to define the plane. Enclose its
       * height over the entire projected rectangle, including roundoff. */
      const struct swat3_vec3 first = g->verts[g->indices[p->first_corner]];
      const double fv[3] = { first.x, first.y, first.z };
      double center = fv[axis], radius = 0.0;
      for (int k = 0; k < 3; k++) if (k != axis) {
        double factor = -(double)normal[k] / normal[axis];
        double l = (double)q->lo[k] - fv[k] - 0.01;
        double h = (double)q->hi[k] - fv[k] + 0.01;
        center += factor * (l + h) * 0.5;
        radius += fabs(factor) * (h - l) * 0.5;
      }
      double pad = 0.01 + 128.0 * FLT_EPSILON *
                   (fabs(center) + radius + fabs(fv[0]) + fabs(fv[1]) + fabs(fv[2]) + 1.0);
      if (!isfinite(center) || !isfinite(radius) || center - radius - pad < -FLT_MAX ||
          center + radius + pad > FLT_MAX) return;
      if (center - radius - pad < q->lo[axis]) q->lo[axis] = (float)(center - radius - pad);
      if (center + radius + pad > q->hi[axis]) q->hi[axis] = (float)(center + radius + pad);
      for (int k = 0; k < 3; k++) {
        q->lo[k] = nextafterf(q->lo[k] - 0.01f, -INFINITY);
        q->hi[k] = nextafterf(q->hi[k] + 0.01f, INFINITY);
      }
    }
    if (fabs(normal[axis]) > g->max_normal)
      g->max_normal = fabs(normal[axis]);
    if (q->lo[0] < xmin) xmin = q->lo[0];
    if (q->hi[0] > xmax) xmax = q->hi[0];
    if (q->lo[2] < zmin) zmin = q->lo[2];
    if (q->hi[2] > zmax) zmax = q->hi[2];
    if (ns < 2048u && blocking_count++ % stride == 0u) {
      sx[ns] = 0.5 * ((double)q->lo[0] + q->hi[0]);
      sz[ns] = 0.5 * ((double)q->lo[2] + q->hi[2]);
      ns++;
    }
invalid_poly:;
  }
  if (xmin > xmax) { g->valid = 1; return; }
  double span_x, span_z;
  swat3_grid_focus_range(sx, ns, xmin, xmax, &g->x0, &span_x);
  swat3_grid_focus_range(sz, ns, zmin, zmax, &g->z0, &span_z);
  g->sx = span_x > 0.0 ? SA_GRID_DIM / span_x : 0.0;
  g->sz = span_z > 0.0 ? SA_GRID_DIM / span_z : 0.0;
  for (int pass = 0; pass < 2; pass++) {
    for (uint32_t i = 0; i < g->npolys; i++) {
      const struct sa_grid_poly *q = &g->bounds[i];
      if (q->umin == INFINITY) continue;
      int x0 = grid_coord(q->lo[0], g->x0, g->sx), x1 = grid_coord(q->hi[0], g->x0, g->sx);
      int z0 = grid_coord(q->lo[2], g->z0, g->sz), z1 = grid_coord(q->hi[2], g->z0, g->sz);
      for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) {
        int cell = z * SA_GRID_DIM + x;
        if (!pass) { if (g->offsets[cell + 1] == UINT32_MAX) return; g->offsets[cell + 1]++; }
        else g->cell_polys[g->offsets[cell]++] = i;
      }
    }
    if (!pass) {
      for (int i = 1; i <= SA_GRID_CELLS; i++) {
        if (UINT32_MAX - g->offsets[i - 1] < g->offsets[i]) return;
        g->offsets[i] += g->offsets[i - 1];
      }
      size_t total_refs = g->offsets[SA_GRID_CELLS];
      if (total_refs > SIZE_MAX / sizeof *g->cell_polys) return;
      g->cell_polys = malloc(total_refs * sizeof *g->cell_polys);
      if (!g->cell_polys && g->offsets[SA_GRID_CELLS]) return;
    }
  }
  for (int i = SA_GRID_CELLS; i > 0; i--) g->offsets[i] = g->offsets[i - 1];
  g->offsets[0] = 0;
  g->valid = 1;
}

static int grid_matches(const struct swat3_scn *scn)
{
  const struct sa_world_grid *g = &world_grid;
  return g->valid && g->polys == scn->polys && g->verts == scn->verts &&
         g->planes == scn->planes && g->indices == scn->indices &&
         g->npolys == scn->npolys && g->nverts == scn->nverts &&
         g->nplanes == scn->nplanes && g->ncorners == scn->ncorners &&
         g->fingerprint == grid_fingerprint(scn);
}

static int grid_segment_hit(struct swat3_vec3 a, struct swat3_vec3 b,
                            uint32_t *out_hit_poly)
{
  if (out_hit_poly)
    *out_hit_poly = UINT32_MAX;
  struct sa_world_grid *g = &world_grid;
  const float av[3] = { a.x, a.y, a.z }, bv[3] = { b.x, b.y, b.z };
  float lo[3], hi[3];
  for (int k = 0; k < 3; k++) {
    float pad = 16.f * FLT_EPSILON * (fabsf(av[k]) + fabsf(bv[k]) + 1.f);
    lo[k] = fminf(av[k], bv[k]) - pad;
    hi[k] = fmaxf(av[k], bv[k]) + pad;
  }
  if (++g->stamp == 0) { memset(g->visits, 0, (size_t)g->npolys * sizeof *g->visits); g->stamp = 1; }
  struct swat3_grid_rect rect = {
    grid_coord(lo[0], g->x0, g->sx), grid_coord(hi[0], g->x0, g->sx),
    grid_coord(lo[2], g->z0, g->sz), grid_coord(hi[2], g->z0, g->sz)
  };
  const int use_ray = (rect.x1 - rect.x0 + 1) * (rect.z1 - rect.z0 + 1) > 9;
  struct swat3_grid_ray ray = {0};
  if (use_ray) {
    const double magnitude = fabs(a.x) + fabs(b.x) + fabs(a.y) + fabs(b.y) +
                             fabs(a.z) + fabs(b.z) + 1.0;
    /* The dropped coordinate also inherits error from the float plane test.
     * If its arithmetic could overflow, cover the whole original box. */
    const double pad = g->max_normal * (magnitude + 0x1.8p36) > FLT_MAX * 0.125
                     ? 2.0 * magnitude : 64.0 * FLT_EPSILON * magnitude;
    ray.x = grid_ray_axis((a.x - g->x0) * g->sx, (b.x - g->x0) * g->sx,
                          pad * g->sx, SA_GRID_DIM, rect.x0, rect.x1);
    ray.z = grid_ray_axis((a.z - g->z0) * g->sz, (b.z - g->z0) * g->sz,
                          pad * g->sz, SA_GRID_DIM, rect.z0, rect.z1);
    rect = grid_ray_first(&ray);
  }
  do {
    for (int z = rect.z0; z <= rect.z1; z++) {
      const uint32_t first = g->offsets[z * SA_GRID_DIM + rect.x0];
      const uint32_t end = g->offsets[z * SA_GRID_DIM + rect.x1 + 1];
      for (uint32_t j = first; j < end; j++) {
        uint32_t i = g->cell_polys[j];
        if (g->visits[i] == g->stamp) continue;
        g->visits[i] = g->stamp;
        const struct sa_grid_poly *q = &g->bounds[i];
        if (hi[0] < q->lo[0] || lo[0] > q->hi[0] || hi[1] < q->lo[1] ||
            lo[1] > q->hi[1] || hi[2] < q->lo[2] || lo[2] > q->hi[2]) continue;
        const struct swat3_scn_poly *p = &g->polys[i];
        const struct swat3_plane *pl = &g->planes[p->plane_idx];
        const struct swat3_vec3 v = g->verts[g->indices[p->first_corner]];
        float dist = pl->nx * v.x + pl->ny * v.y + pl->nz * v.z;
        float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - dist;
        float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - dist;
        if ((d0 > 0.5f && d1 < -0.5f) || (d0 < -0.5f && d1 > 0.5f)) {
          float t = d0 / (d0 - d1);
          struct swat3_vec3 hit = { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t };
          int axis = sight_projection_axis(pl);
          float u = axis == 0 ? hit.y : hit.x, vproj = axis == 2 ? hit.y : hit.z;
          if (u >= q->umin && u <= q->umax && vproj >= q->vmin && vproj <= q->vmax &&
              point_in_sight_poly(hit, pl, p, g->nverts, g->verts, g->indices)) {
            if (out_hit_poly)
              *out_hit_poly = i;
            return 1;
          }
        }
      }
    }
  } while (use_ray && grid_ray_next(&ray, &rect));
  return 0;
}

static int sight_block_reachable(const struct swat3_sa_sight_block *blk,
                                 const double origin[3], const double inverse[3],
                                 const double tolerance[3])
{
  if (blk->lower[0] > blk->upper[0])
    return 0;
  double start = 0.0, end = 1.0;
  for (int ax = 0; ax < 3; ax++) {
    const double low = (double)blk->lower[ax] - origin[ax] - tolerance[ax];
    const double high = (double)blk->upper[ax] - origin[ax] + tolerance[ax];
    const double inv = inverse[ax];
    if (inv == 0.0) {
      if (low > 0.0 || high < 0.0)
        return 0;
      continue;
    }
    const double near_t = (inv > 0.0 ? low : high) * inv;
    const double far_t = (inv > 0.0 ? high : low) * inv;
    if (near_t > start) start = near_t;
    if (far_t < end) end = far_t;
    if (start > end)
      return 0;
  }
  return 1;
}

static int sight_segment_slabs(struct swat3_vec3 a, struct swat3_vec3 b,
                               double origin[3], double inverse[3], double tolerance[3])
{
  const float a_xyz[3] = { a.x, a.y, a.z };
  const float d_xyz[3] = { b.x - a.x, b.y - a.y, b.z - a.z };
  for (int ax = 0; ax < 3; ax++) {
    if (!isfinite(d_xyz[ax]))
      return 0;
    origin[ax] = (double)a_xyz[ax];
    inverse[ax] = d_xyz[ax] != 0.0f ? 1.0 / (double)d_xyz[ax] : 0.0;
    tolerance[ax] = 8.0 * (double)FLT_EPSILON *
                    (fabs(origin[ax]) + fabs((double)d_xyz[ax]) + 1.0);
  }
  return 1;
}

static int segment_hits_world_polys_ex(const struct swat3_sa_world *sa,
                                       const struct swat3_scn *scn,
                                       struct swat3_vec3 a, struct swat3_vec3 b,
                                       uint32_t *out_hit_poly)
{
  if (out_hit_poly)
    *out_hit_poly = UINT32_MAX;
  if (!scn || !scn->polys || !scn->planes || !scn->verts || !scn->indices || !scn->npolys)
    return 0;
#if !defined(_WIN32)
  pthread_mutex_lock(&world_grid_mutex);
#endif
  int use_grid = grid_matches(scn) && bounded_sight_vector(a) && bounded_sight_vector(b);
  int grid_hit = use_grid ? grid_segment_hit(a, b, out_hit_poly) : 0;
#if !defined(_WIN32)
  pthread_mutex_unlock(&world_grid_mutex);
#endif
  if (use_grid)
    return grid_hit;
  if (sa && sa->sight_blocks_valid && sa->scene == scn &&
      sa->sight_scn_polys == (const void *)scn->polys &&
      sa->sight_scn_npolys == scn->npolys &&
      sa->sight_block_faces > 0u &&
      bounded_sight_vector(a) && bounded_sight_vector(b)) {
    double origin[3], inverse[3], tolerance[3];
    if (!sight_segment_slabs(a, b, origin, inverse, tolerance))
      goto fallback;
    const uint32_t count = scn->npolys;
    const uint32_t stride = sa->sight_block_faces;
    for (uint32_t first = 0, blk = 0;
         first < count && blk < (uint32_t)SWAT3_SA_MAX_SIGHT_BLOCKS;
         first += stride, blk++) {
      const uint32_t sub = count - first < stride ? count - first : stride;
      if (!sight_block_reachable(&sa->sight_blocks[blk],
                                 origin, inverse, tolerance))
        continue;
      uint32_t hit_poly;
      if (segment_hits_bsp_polys(a, b, sub, &scn->polys[first],
                                 scn->nplanes, scn->planes, scn->nverts, scn->verts,
                                 scn->ncorners, scn->indices,
                                 NULL, out_hit_poly ? &hit_poly : NULL)) {
        if (out_hit_poly)
          *out_hit_poly = first + hit_poly;
        return 1;
      }
    }
    return 0;
  }
fallback:
  return segment_hits_bsp_polys(a, b, scn->npolys, scn->polys,
                                scn->nplanes, scn->planes, scn->nverts, scn->verts,
                                scn->ncorners, scn->indices, NULL, out_hit_poly);
}

static int segment_hits_world_polys(const struct swat3_sa_world *sa,
                                    const struct swat3_scn *scn,
                                    struct swat3_vec3 a, struct swat3_vec3 b)
{
  return segment_hits_world_polys_ex(sa, scn, a, b, NULL);
}

static void prepare_door_panel(struct swat3_sa_door_panel *panel,
                                const struct swat3_scn_submodel *model)
{
  for (int k = 0; k < 3; k++) {
    panel->bmin[k] = FLT_MAX;
    panel->bmax[k] = -FLT_MAX;
  }
  if (!model->polys || !model->planes || !model->verts || !model->indices)
    return;
  for (int row = 0; row < 2; row++) {
    panel->row_lower[row] = FLT_MAX;
    panel->row_upper[row] = -FLT_MAX;
  }
  for (uint32_t i = 0; i < model->npolys; i++) {
    const struct swat3_scn_poly *p = &model->polys[i];
    if (p->num_verts < 3 || p->plane_idx >= model->nplanes || p->alpha < 40u ||
        (uint64_t)p->first_corner + p->num_verts > model->ncorners)
      continue;
    const struct swat3_plane *plane = &model->planes[p->plane_idx];
    if (!bounded_sight_vector((struct swat3_vec3){plane->nx, plane->ny, plane->nz}))
      goto unbounded;
    const int row = sight_projection_axis(plane) == 2 ? SIGHT_ROW_Y : SIGHT_ROW_Z;
    panel->rows |= 1u << row;
    for (uint32_t j = 0; j < p->num_verts; j++) {
      const uint32_t index = model->indices[p->first_corner + j];
      if (index >= model->nverts)
        goto unbounded;
      const struct swat3_vec3 v = model->verts[index];
      if (!bounded_sight_vector(v))
        goto unbounded;
      const float xyz[3] = { v.x, v.y, v.z };
      for (int k = 0; k < 3; k++) {
        if (xyz[k] < panel->bmin[k]) panel->bmin[k] = xyz[k];
        if (xyz[k] > panel->bmax[k]) panel->bmax[k] = xyz[k];
      }
      const float here = row == SIGHT_ROW_Y ? v.y : v.z;
      if (here < panel->row_lower[row]) panel->row_lower[row] = here;
      if (here > panel->row_upper[row]) panel->row_upper[row] = here;
    }
  }
  for (int row = 0; row < 2; row++) {
    panel->row_lower[row] -= sight_edge_epsilon;
    panel->row_upper[row] += sight_edge_epsilon;
  }
  if (panel->rows != 0 && panel->rows != SIGHT_UNBOUNDED &&
      panel->bmin[0] <= panel->bmax[0]) {
    for (int k = 0; k < 3; k++) {
      panel->bmin[k] -= 1.0f;
      panel->bmax[k] += 1.0f;
    }
  }
  return;

unbounded:
  panel->rows = SIGHT_UNBOUNDED;
}

static int door_panel_hit(const struct swat3_scn_submodel *model,
                          struct swat3_vec3 from, struct swat3_vec3 to)
{
  return segment_hits_bsp_polys(from, to, model->npolys, model->polys,
                                model->nplanes, model->planes, model->nverts,
                                model->verts, model->ncorners, model->indices, NULL, NULL);
}

static int door_panel_closed(const struct swat3_sa_world *sa, int index)
{
  return !sa || !sa->door_tracked[index] || sa->door_open[index] < 0.25f;
}

static int door_rows_overlap(const struct swat3_sa_door_panel *panel,
                              const float lower[2], const float upper[2])
{
  if (panel->rows == SIGHT_UNBOUNDED)
    return 1;
  for (int row = 0; row < 2; row++)
    if ((panel->rows & (1u << row)) &&
        upper[row] >= panel->row_lower[row] && lower[row] <= panel->row_upper[row])
      return 1;
  return 0;
}

static int scene_hits_door_panels(const struct swat3_scn *scn,
                                 const struct swat3_sa_world *sa,
                                 struct swat3_vec3 from, struct swat3_vec3 to)
{
  if (!scn->submodels)
    return 0;
  if (sa && sa->scene == scn) {
    const int use_rows = bounded_sight_vector(from) && bounded_sight_vector(to);
    /* Match the float interpolation endpoints used for polygon hits.
     * Each row is monotone for the intersection fraction in [0, 1]. */
    float rx0, rx1, ry0, ry1, rz0, rz1;
    double origin[3], inverse[3], tolerance[3];
    int slab_ok = 0;
    if (use_rows) {
      const float end_x = from.x + (to.x - from.x);
      const float end_y = from.y + (to.y - from.y);
      const float end_z = from.z + (to.z - from.z);
      rx0 = fminf(from.x, end_x); rx1 = fmaxf(from.x, end_x);
      ry0 = fminf(from.y, end_y); ry1 = fmaxf(from.y, end_y);
      rz0 = fminf(from.z, end_z); rz1 = fmaxf(from.z, end_z);
      slab_ok = sight_segment_slabs(from, to, origin, inverse, tolerance);
    }
    for (int i = 0; i < sa->nscene_doors; i++) {
      if (!door_panel_closed(sa, i))
        continue;
      const struct swat3_sa_door_panel *panel = &sa->door_panels[i];
      if (use_rows && panel->rows != SIGHT_UNBOUNDED) {
        const float lower[2] = { ry0, rz0 }, upper[2] = { ry1, rz1 };
        if (!door_rows_overlap(panel, lower, upper))
          continue;
        if (panel->bmin[0] > panel->bmax[0] ||
            rx1 < panel->bmin[0] || rx0 > panel->bmax[0] ||
            ry1 < panel->bmin[1] || ry0 > panel->bmax[1] ||
            rz1 < panel->bmin[2] || rz0 > panel->bmax[2])
          continue;
        const struct swat3_sa_sight_block block = {
          { panel->bmin[0], panel->bmin[1], panel->bmin[2] },
          { panel->bmax[0], panel->bmax[1], panel->bmax[2] }
        };
        if (slab_ok && !sight_block_reachable(&block, origin, inverse, tolerance))
          continue;
      }
      if (door_panel_hit(&scn->submodels[panel->model], from, to))
        return 1;
    }
    return 0;
  }

  int door_idx = 0;
  for (uint32_t e = 0; e < scn->nentities && door_idx < SWAT3_SA_MAX_DOORS; e++) {
    const struct swat3_scn_entity *ent = &scn->entities[e];
    if (!sa_ieq(swat3_scn_ent_get(ent, "classname"), "Door"))
      continue;
    if (ent->model_idx < 1 || (uint32_t)ent->model_idx > scn->nsubmodels)
      continue;
    if (door_panel_closed(sa, door_idx++) &&
        door_panel_hit(&scn->submodels[ent->model_idx - 1], from, to))
      return 1;
  }
  return 0;
}

static int compiled_portal_door(const struct swat3_sa_world *sa, const struct swat3_scn *scn,
                                struct swat3_vec3 center, struct swat3_vec3 normal)
{
  if (!scn->submodels)
    return -1;
  const struct swat3_vec3 from = {center.x - 8.f * normal.x,
                                  center.y - 8.f * normal.y, center.z - 8.f * normal.z};
  const struct swat3_vec3 to = {center.x + 8.f * normal.x,
                                center.y + 8.f * normal.y, center.z + 8.f * normal.z};
  for (int door = 0; door < sa->nscene_doors; door++) {
    const struct swat3_scn_submodel *sm = &scn->submodels[sa->door_panels[door].model];
    if (center.x >= sm->bmin.x - 1.f && center.x <= sm->bmax.x + 1.f &&
        center.y >= sm->bmin.y - 1.f && center.y <= sm->bmax.y + 1.f &&
        center.z >= sm->bmin.z - 1.f && center.z <= sm->bmax.z + 1.f &&
        door_panel_hit(sm, from, to))
      return door;
  }
  return -1;
}

static int rooms_already_linked(const struct swat3_sa_world *sa, int a, int b)
{
  for (int i = 0; i < sa->nportals; i++) {
    const struct swat3_sa_portal *portal = &sa->portals[i];
    if ((portal->cell_a == a && portal->cell_b == b) ||
        (portal->cell_a == b && portal->cell_b == a))
      return 1;
  }
  return 0;
}

static int compiled_aperture_present(const struct swat3_sa_world *sa, int a, int b,
                                     const struct swat3_scn_portal *compiled, int door)
{
  const float padding = 8.f;
  for (int i = 0; i < sa->nportals; i++) {
    const struct swat3_sa_portal *portal = &sa->portals[i];
    if (!((portal->cell_a == a && portal->cell_b == b) ||
          (portal->cell_a == b && portal->cell_b == a)))
      continue;
    if (door >= 0 && portal->door_idx == door)
      return 1;
    const struct swat3_vec3 p = portal->pos;
    if (p.x >= compiled->bmin.x - padding && p.x <= compiled->bmax.x + padding &&
        p.y >= compiled->bmin.y - padding && p.y <= compiled->bmax.y + padding &&
        p.z >= compiled->bmin.z - padding && p.z <= compiled->bmax.z + padding)
      return 1;
  }
  return 0;
}

static int compiled_aperture_connects(const struct swat3_sa_world *sa, const struct swat3_scn *scn,
                                      int a, int b, struct swat3_vec3 center, struct swat3_vec3 normal)
{
  /* A reciprocal compiler record can cut through another cell or a solid wall.
   * Confirm additional passages with the floors and static faces at the aperture. */
  const int middle = mapped_floor_cell_at(sa, scn, center.x, center.y, center.z, 1);
  if (middle >= 0 && middle != a && middle != b)
    return 0;
  static const float offsets[] = {4.f, 8.f, 16.f, 32.f};
  for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
    const float d = offsets[i];
    const struct swat3_vec3 from = {center.x - d * normal.x,
                                    center.y - d * normal.y, center.z - d * normal.z};
    const struct swat3_vec3 to = {center.x + d * normal.x,
                                  center.y + d * normal.y, center.z + d * normal.z};
    const int ca = mapped_floor_cell_at(sa, scn, from.x, from.y, from.z, 1);
    const int cb = mapped_floor_cell_at(sa, scn, to.x, to.y, to.z, 1);
    if ((ca >= 0 && ca != a && ca != b) || (cb >= 0 && cb != a && cb != b))
      return 0;
    if (((ca == a && cb == b) || (ca == b && cb == a)) &&
        !segment_hits_world_polys(sa, scn, from, to))
      return 1;
  }
  return 0;
}

static void add_compiled_portals(struct swat3_sa_world *sa, const struct swat3_scn *scn)
{
  const int has_authored_links = sa->nportals > 0;
  /* Keep authored passages and import separate openings between the same rooms. */
  for (size_t i = 0; i < scn->ncompiled_portals && sa->nportals < SWAT3_SA_MAX_PORTALS; i++) {
    const struct swat3_scn_portal *p = &scn->compiled_portals[i];
    int a = resolve_sa_cell_slot(sa, p->cell_a);
    int b = resolve_sa_cell_slot(sa, p->cell_b);
    if (a < 0 || b < 0 || a == b)
      continue;
    struct swat3_vec3 center = {0.5f * p->bmin.x + 0.5f * p->bmax.x,
                               0.5f * p->bmin.y + 0.5f * p->bmax.y,
                               0.5f * p->bmin.z + 0.5f * p->bmax.z};
    int door = compiled_portal_door(sa, scn, center, p->normal);
    if (has_authored_links && rooms_already_linked(sa, a, b) &&
        (compiled_aperture_present(sa, a, b, p, door) ||
         !compiled_aperture_connects(sa, scn, a, b, center, p->normal)))
      continue;
    swat3_sa_add_portal(sa, a, b, door, door < 0 ? 1.f : 0.f, center);
  }
}

static void infer_floor_portals(struct swat3_sa_world *sa, const struct swat3_scn *scn)
{
  /* The compiled marker may have no usable brush in the scene. Recover only
   * boundaries with independently identified floors and a clear opening. */
  const float sample_offset = 8.f;
  const float sample_heights[] = {24.f, 56.f};
  for (uint32_t i = 0; i < scn->npolys && sa->nportals < SWAT3_SA_MAX_PORTALS; i++) {
    const struct swat3_scn_poly *poly = &scn->polys[i];
    int room = resolve_sa_cell_slot(sa, poly->cell_id);
    if (room < 0 || !is_walkable_floor_poly(scn, poly))
      continue;
    for (uint16_t j = 0; j < poly->num_verts && sa->nportals < SWAT3_SA_MAX_PORTALS; j++) {
      uint32_t a = scn->indices[poly->first_corner + j];
      uint32_t b = scn->indices[poly->first_corner + (j + 1u) % poly->num_verts];
      if (a >= scn->nverts || b >= scn->nverts)
        continue;
      const struct swat3_vec3 start = scn->verts[a], end = scn->verts[b];
      float dx = end.x - start.x, dz = end.z - start.z;
      float length = hypotf(dx, dz);
      if (!isfinite(length) || length < 2.f)
        continue;
      const struct swat3_vec3 mid = {
        0.5f * (start.x + end.x), 0.5f * (start.y + end.y), 0.5f * (start.z + end.z)
      };
      float ox = -dz / length * sample_offset, oz = dx / length * sample_offset;
      struct swat3_vec3 from = {mid.x + ox, mid.y, mid.z + oz};
      struct swat3_vec3 to = {mid.x - ox, mid.y, mid.z - oz};
      int ca = mapped_floor_cell_at(sa, scn, from.x, mid.y, from.z, 1);
      int cb = mapped_floor_cell_at(sa, scn, to.x, mid.y, to.z, 1);
      if (ca < 0 || cb < 0 || ca == cb || (ca != room && cb != room) ||
          rooms_already_linked(sa, ca, cb))
        continue;

      int blocked = 0;
      for (size_t h = 0; h < sizeof sample_heights / sizeof sample_heights[0]; h++) {
        from.y = to.y = mid.y + sample_heights[h];
        if (segment_hits_world_polys(sa, scn, from, to) ||
            scene_hits_door_panels(scn, sa, from, to)) {
          blocked = 1;
          break;
        }
      }
      if (!blocked) {
        struct swat3_vec3 pos = {mid.x, mid.y + 40.f, mid.z};
        if (swat3_sa_add_portal(sa, ca, cb, -1, 1.0f, pos) >= 0)
          sa->has_inferred_portals = 1;
      }
    }
  }
}

int swat3_sa_segment_clear(const struct swat3_sa_world *sa, const struct swat3_scn *scn,
                            struct swat3_vec3 from, struct swat3_vec3 to)
{
  return swat3_sa_segment_clear_hint(sa, scn, from, to, NULL);
}

int swat3_sa_segment_clear_hint(const struct swat3_sa_world *sa, const struct swat3_scn *scn,
                                 struct swat3_vec3 from, struct swat3_vec3 to,
                                 uint32_t *io_blocker_poly)
{
  if (!scn)
    return 1;
  if (io_blocker_poly && *io_blocker_poly < scn->npolys &&
      world_poly_blocks_segment(scn, *io_blocker_poly, from, to))
    return 0;
  if (segment_hits_world_polys_ex(sa, scn, from, to, io_blocker_poly))
    return 0;
  return !scene_hits_door_panels(scn, sa, from, to);
}

int swat3_sa_can_see(const struct swat3_sa_world *sa,
                     const struct swat3_scn *scn,
                     struct swat3_vec3 viewer_pos, float viewer_yaw_rad,
                     float fov_deg, struct swat3_vec3 target_pos,
                     int target_flashlight_on)
{
  float dx = target_pos.x - viewer_pos.x;
  float dy = target_pos.y - viewer_pos.y;
  float dz = target_pos.z - viewer_pos.z;
  float dist_sq = dx * dx + dy * dy + dz * dz;
  /* Light is squared below and may be negative, unbounded, or NaN. */
  float max_light = 1.0f;
  if (!target_flashlight_on && sa && sa->ncells > 0) {
    for (int k = 0; k < sa->ncells; k++) {
      float light = fabsf(sa->cells[k].light_level);
      if (isnan(light)) { max_light = INFINITY; break; }
      if (light > max_light) max_light = light;
    }
  }
  float max_r = 36.0f + 780.0f * max_light * max_light;
  /* Allow for sqrtf rounding down at the range boundary. */
  double limit = nextafterf(max_r, INFINITY);
  if ((double)dist_sq > limit * limit)
    return 0;
  float dist = sqrtf(dist_sq);
  if (dist < 1.0f)
    return 1;

  float fx = cosf(viewer_yaw_rad), fz = sinf(viewer_yaw_rad);
  float hlen = sqrtf(dx * dx + dz * dz);
  if (hlen > 1e-4f) {
    float c = (dx * fx + dz * fz) / hlen;
    float min_c = cosf(fov_deg * (3.14159265f / 360.0f));
    if (c < min_c)
      return 0;
  }

  float light = 0.8f;
  int vc = -1, tc = -1;
  if (sa && sa->ncells > 0) {
    vc = swat3_sa_perception_cell_at(sa, viewer_pos);
    tc = swat3_sa_perception_cell_at(sa, target_pos);
    if (tc >= 0)
      light = sa->cells[tc].light_level;
  }
  if (target_flashlight_on)
    light = 1.0f;

  float max_range = 36.0f + 780.0f * light * light;
  if (dist > max_range)
    return 0;

  /* Inferred acoustic edges are a partial graph. Use scene geometry for sight. */
  if (sa && (!scn || !sa->has_inferred_portals) && sa->nportals > 0 &&
      vc >= 0 && tc >= 0 && vc != tc) {
    uint8_t vis[SWAT3_SA_MAX_CELLS];
    int q[SWAT3_SA_MAX_CELLS];
    int qh = 0, qt = 0;
    memset(vis, 0, sizeof vis);
    vis[vc] = 1;
    q[qt++] = vc;
    while (qh < qt) {
      int u = q[qh++];
      if (u == tc)
        break;
      for (uint16_t edge = sa->first_portal_edge[u]; edge; edge = sa->next_portal_edge[edge]) {
        const struct swat3_sa_portal *pt = &sa->portals[(edge - 1) / 2];
        if (pt->open_fraction < 0.25f)
          continue;
        int v = pt->cell_a == u ? pt->cell_b : pt->cell_a;
        if (!vis[v]) {
          vis[v] = 1;
          q[qt++] = v;
        }
      }
    }
    if (!vis[tc])
      return 0;
  }

  return swat3_sa_segment_clear(sa, scn, viewer_pos, target_pos);
}

int swat3_sa_trigger_voice(struct swat3_sa_world *sa,
                           const struct swat3_pcm *clip,
                           enum swat3_sa_event_kind kind,
                           struct swat3_vec3 src_pos,
                           struct swat3_vec3 listener_pos,
                           float listener_yaw_rad)
{
  return swat3_sa_trigger_voice_in_world(sa, sa, clip, kind, src_pos, listener_pos,
                                         listener_yaw_rad);
}

int swat3_sa_trigger_voice_in_world(struct swat3_sa_world *sa,
                                    const struct swat3_sa_world *acoustics,
                                    const struct swat3_pcm *clip,
                                    enum swat3_sa_event_kind kind,
                                    struct swat3_vec3 src_pos,
                                    struct swat3_vec3 listener_pos,
                                    float listener_yaw_rad)
{
  if (!sa || !clip || !clip->samples || clip->nsamples == 0)
    return -1;
  struct swat3_sa_hearing h;
  swat3_sa_propagate(acoustics, kind, src_pos, listener_pos,
                     kind == SWAT3_SA_RADIO, &h);
  sa->eax_active_preset = h.eax_preset;
  if (!h.heard)
    return -1;

  int slot = -1;
  for (int i = 0; i < SWAT3_SA_MAX_VOICES; i++) {
    if (!sa->voices[i].active) {
      slot = i;
      break;
    }
  }
  if (slot < 0) {
    size_t min_rem = SIZE_MAX;
    int best_nonloop = -1;
    for (int i = 0; i < SWAT3_SA_MAX_VOICES; i++) {
      if (sa->voices[i].loop)
        continue;
      size_t rem = sa->voices[i].nsamples > sa->voices[i].cursor
                 ? (sa->voices[i].nsamples - sa->voices[i].cursor) : 0u;
      if (best_nonloop < 0 || rem < min_rem) {
        min_rem = rem;
        best_nonloop = i;
      }
    }
    slot = (best_nonloop >= 0) ? best_nonloop : 0;
  }

  float rx = sinf(listener_yaw_rad), rz = -cosf(listener_yaw_rad);
  float pan = h.arrival_dir.x * rx + h.arrival_dir.z * rz;
  if (kind == SWAT3_SA_RADIO) pan = 0.0f;
  if (pan < -1.f) pan = -1.f; else if (pan > 1.f) pan = 1.f;

  float gain = (h.perceived_db - 22.0f) / 78.0f;
  if (gain < 0.05f) gain = 0.05f; else if (gain > 1.0f) gain = 1.0f;

  struct swat3_sa_voice *v = &sa->voices[slot];
  uint64_t generation = v->generation + 1u;
  if (!generation) generation = 1;
  memset(v, 0, sizeof *v);
  v->generation = generation;
  v->active = 1;
  v->pcm = clip->samples;
  v->nsamples = clip->nsamples;
  v->cursor = 0;
  v->gain_l = gain * (0.5f * (1.0f - pan) + 0.25f);
  v->gain_r = gain * (0.5f * (1.0f + pan) + 0.25f);
  v->lowpass_cutoff = h.lowpass_cutoff;
  v->reverb_send = h.reverb_mix * 0.18f;
  v->echo = h.echo;
  return slot;
}

static int16_t soft_limit_s16(float x)
{
  if (x > 26000.0f)
    x = 26000.0f + 6767.0f * tanhf((x - 26000.0f) / 6767.0f);
  else if (x < -26000.0f)
    x = -26000.0f + 6767.0f * tanhf((x + 26000.0f) / 6767.0f);
  int32_t iv = (int32_t)x;
  if (iv > 32767) iv = 32767;
  else if (iv < -32768) iv = -32768;
  return (int16_t)iv;
}

static float reverb_tap(const struct swat3_sa_world *sa, float delay)
{
  unsigned whole = (unsigned)delay;
  float fraction = delay - (float)whole;
  float a = sa->rev_buf[(sa->rev_pos - whole) & 4095u];
  float b = sa->rev_buf[(sa->rev_pos - whole - 1u) & 4095u];
  return a + fraction * (b - a);
}

void swat3_sa_mix_stereo(struct swat3_sa_world *sa, int16_t *out_lr,
                         size_t frames)
{
  if (!sa || !out_lr)
    return;
  /* Delay in samples at the fixed 22050 Hz mixer rate; damping is the
   * low-pass coefficient (smaller values absorb more high frequencies). */
  static const float preset[][5] = {
    {180.f, .48f, .38f, .30f, .65f}, {90.f, .22f, .15f, .22f, .24f},
    {70.f, .32f, .22f, .32f, .40f}, {130.f, .53f, .72f, .48f, .65f},
    {250.f, .48f, .48f, .50f, .55f}, {480.f, .65f, .62f, .40f, .78f},
    {650.f, .64f, .43f, .32f, .85f}
  };
  unsigned preset_id = sa->eax_active_preset;
  if (preset_id >= sizeof preset / sizeof preset[0]) preset_id = 0;
  const float *target = preset[preset_id];
  const size_t rev_mask = (sizeof(sa->rev_buf) / sizeof(sa->rev_buf[0])) - 1u;
  /* Voices can finish during a block, but new voices start between blocks. */
  struct swat3_sa_voice *active_voices[SWAT3_SA_MAX_VOICES];
  size_t active_count = 0;
  for (size_t i = 0; i < SWAT3_SA_MAX_VOICES; i++) {
    if (sa->voices[i].active)
      active_voices[active_count++] = &sa->voices[i];
  }
  for (size_t f = 0; f < frames; f++) {
    sa->eax_pre_delay_samples += .002f * (target[0] - sa->eax_pre_delay_samples);
    sa->eax_feedback += .002f * (target[1] - sa->eax_feedback);
    sa->eax_damp += .002f * (target[2] - sa->eax_damp);
    sa->eax_er_gain += .002f * (target[3] - sa->eax_er_gain);
    sa->eax_tail_gain += .002f * (target[4] - sa->eax_tail_gain);
    float ml = 0.0f, mr = 0.0f, rsend = 0.0f;
    float room_sum = 0.0f, room_weight = 0.0f;
    for (size_t i = 0; i < active_count; i++) {
      struct swat3_sa_voice *v = active_voices[i];
      if (!v->active)
        continue;
      /* Cue setup can set the initial gain before the first frame. Slew
       * later gain and pan changes, including across loop boundaries. */
      if (v->cursor == 0) {
        v->mixed_gain_l = v->gain_l;
        v->mixed_gain_r = v->gain_r;
      }
      if (v->cursor >= v->nsamples) {
        if (v->loop && v->nsamples) v->cursor = 0;
        else { v->active = 0; continue; }
      }
      float s = (float)v->pcm[v->cursor++];
      float a = v->lowpass_cutoff;
      v->mixed_gain_l += 0.0625f * (v->gain_l - v->mixed_gain_l);
      v->mixed_gain_r += 0.0625f * (v->gain_r - v->mixed_gain_r);
      v->lp_state_l += a * (s * v->mixed_gain_l - v->lp_state_l);
      v->lp_state_r += a * (s * v->mixed_gain_r - v->lp_state_r);
      ml += v->lp_state_l;
      mr += v->lp_state_r;
      float weight = fabsf(v->gain_l) + fabsf(v->gain_r);
      float room = v->reverb_send / 0.18f;
      if (!isfinite(weight)) weight = 0.0f;
      if (!isfinite(room) || room < 0.0f) room = 0.0f;
      if (room > 1.0f) room = 1.0f;
      room_sum += room * weight;
      room_weight += weight;
      float send = 0.5f * (v->lp_state_l + v->lp_state_r) * v->reverb_send;
      if (v->echo.count) {
        size_t tap = sa->echo_pos;
        for (unsigned e = 0; e < v->echo.count; e++) {
          tap += v->echo.delay_frames;
          if (tap >= SWAT3_SA_ECHO_BUFFER) tap -= SWAT3_SA_ECHO_BUFFER;
          sa->echo_buf[tap] += send;
          send *= v->echo.decay;
        }
      } else {
        rsend += send;
      }
    }
    if (room_weight > 0.0f && isfinite(room_sum) && isfinite(room_weight))
      sa->rev_wet_mix += 0.001f * (room_sum / room_weight - sa->rev_wet_mix);
    float mix = sa->rev_wet_mix;
    if (!isfinite(mix) || mix < 0.0f) mix = 0.0f;
    if (mix > 1.0f) mix = 1.0f;
    sa->rev_wet_mix = mix;
    float pre = sa->eax_pre_delay_samples;
    float wet_l = 0.5f * (reverb_tap(sa, pre + 613.f) + reverb_tap(sa, pre + 1741.f));
    float wet_r = 0.5f * (reverb_tap(sa, pre + 1087.f) + reverb_tap(sa, pre + 2677.f));
    float damping = sa->eax_damp;
    sa->rev_damp_l += damping * (wet_l - sa->rev_damp_l);
    sa->rev_damp_r += damping * (wet_r - sa->rev_damp_r);
    float early_l = (reverb_tap(sa, pre + 149.f) + .7f * reverb_tap(sa, pre + 337.f) +
                     .5f * reverb_tap(sa, pre + 557.f)) * (1.f / 2.2f);
    float early_r = (reverb_tap(sa, pre + 211.f) + .7f * reverb_tap(sa, pre + 419.f) +
                     .5f * reverb_tap(sa, pre + 653.f)) * (1.f / 2.2f);
    sa->rev_buf[sa->rev_pos] = rsend + sa->eax_feedback *
                              0.5f * (sa->rev_damp_l + sa->rev_damp_r);
    sa->rev_pos = (sa->rev_pos + 1u) & rev_mask;

    /* Two cascaded allpasses per channel, with unequal delays for width. */
    float wet[2] = {sa->rev_damp_l, sa->rev_damp_r};
    for (unsigned ch = 0; ch < 2; ch++) {
      unsigned p1 = sa->rev_ap1_pos, p2 = sa->rev_ap2_pos;
      float delayed = sa->rev_ap1[ch][(p1 + (ch ? 31u : 0u)) & 255u];
      float y = delayed - 0.5f * wet[ch];
      sa->rev_ap1[ch][p1] = wet[ch] + 0.5f * y;
      delayed = sa->rev_ap2[ch][(p2 + (ch ? 23u : 0u)) & 127u];
      wet[ch] = delayed - 0.5f * y;
      sa->rev_ap2[ch][p2] = y + 0.5f * wet[ch];
    }
    sa->rev_ap1_pos = (uint16_t)((sa->rev_ap1_pos + 1u) & 255u);
    sa->rev_ap2_pos = (uint16_t)((sa->rev_ap2_pos + 1u) & 127u);
    float tail = sa->echo_buf[sa->echo_pos];
    sa->echo_buf[sa->echo_pos] = 0.0f;
    if (++sa->echo_pos == SWAT3_SA_ECHO_BUFFER) sa->echo_pos = 0;

    out_lr[f * 2u + 0] = soft_limit_s16(ml + tail + sa->eax_tail_gain * wet[0] + sa->eax_er_gain * early_l);
    out_lr[f * 2u + 1] = soft_limit_s16(mr + tail + sa->eax_tail_gain * wet[1] + sa->eax_er_gain * early_r);
  }
}
