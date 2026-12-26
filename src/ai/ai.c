/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
/* ai: 4-officer LAPD SWAT Element command AI & suspect/hostage morale FSM. */
#include "ai/ai.h"
#include "core/grid_ray.h"
#include "ai/tactical_graph.h"
#include "sim/ballistics.h"
#include "sim/items.h"
#include "sim/mp.h"

#include <SDL2/SDL_timer.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Thread_local const struct swat3_sim *g_step_sim;
static _Thread_local int g_step_sig_valid;
static _Thread_local int g_step_door_sig_valid;
static _Thread_local uint64_t g_step_door_sig;
static _Thread_local int g_step_blocked_door_sig_valid;
static _Thread_local uint64_t g_step_blocked_door_sig;
static _Thread_local struct {
  const struct swat3_sim *sim;
  uint64_t scene_generation, tick, sig;
} g_items_doors_sig;
static uint64_t ai_current_door_sig(const struct swat3_sim *sim);
static uint64_t ai_portal_walk_door_sig(const struct swat3_sim *sim,
                                       uintptr_t cell_off, uintptr_t cell2_off);

static void ai_clear_step_signatures(void)
{
  g_step_sig_valid = 0;
  g_step_door_sig_valid = 0;
  g_step_blocked_door_sig_valid = 0;
  g_items_doors_sig.sim = NULL;
}

struct ai_npc_wp_cache {
  uint64_t scene_gen;
  const void *polys;
  uint64_t door_sig;
  uint32_t tick;
  struct swat3_vec3 goal, wp;
  float stop_r;
  int wg_ok;
  uint8_t valid;
  struct swat3_vec3 from_pos;
  uint8_t was_unreachable;
};
static struct ai_npc_wp_cache npc_wp_cache[SWAT3_MAX_NPCS];
static struct ai_npc_wp_cache officer_wp_cache[SWAT3_MAX_NPCS];
static _Thread_local const struct swat3_sim *wp_cache_sim;

/* Round the angle once at float precision. The ARM64 libm builds round
 * atan2f differently by one bit for some headings in the lockstep state. */
static float direction_angle(float y, float x)
{
  return (float)atan2((double)y, (double)x);
}

static float ai_yaw_diff(float target_yaw, float yaw)
{
  const float two_pi = 6.28318530718f;
  const float pi = 3.14159265359f;
  float diff = fmodf(target_yaw - yaw, two_pi);
  if (diff > pi) diff -= two_pi;
  else if (diff < -pi) diff += two_pi;
  return diff;
}

static void ai_turn_toward_yaw(struct swat3_npc *n, float target_yaw, float max_step_rad)
{
  float diff = ai_yaw_diff(target_yaw, n->yaw_rad);
  if (fabsf(diff) <= max_step_rad) {
    n->yaw_rad = target_yaw;
  } else {
    const float two_pi = 6.28318530718f;
    const float pi = 3.14159265359f;
    float next = n->yaw_rad + (diff >= 0.0f ? max_step_rad : -max_step_rad);
    if (next > pi) next -= two_pi;
    else if (next < -pi) next += two_pi;
    n->yaw_rad = next;
  }
}

static int ai_walk_steered(const struct swat3_sim *sim, struct swat3_vec3 *pos,
                           float ux, float uz, float spd, float max_down)
{
  static const float k_ang[11] = {
    0.0f, 0.383972f, -0.383972f, 0.785398f, -0.785398f,
    1.25664f, -1.25664f, 1.74533f, -1.74533f, 2.35619f, -2.35619f
  };
  for (int k = 0; k < 11; k++) {
    float c = cosf(k_ang[k]), s = sinf(k_ang[k]);
    float rx = (ux * c - uz * s) * spd;
    float rz = (ux * s + uz * c) * spd;
    if (swat3_sim_walk_ai(sim, pos, rx, rz, max_down))
      return 1;
  }
  if (ux != 0.0f && uz != 0.0f) {
    if (swat3_sim_walk_ai(sim, pos, ux * spd, 0.0f, max_down)) return 1;
    if (swat3_sim_walk_ai(sim, pos, 0.0f, uz * spd, max_down)) return 1;
  }
  return 0;
}

static int ai_walk_steered_officer(const struct swat3_sim *sim, size_t self_idx,
                                   int officer_slot, struct swat3_vec3 *pos,
                                   float ux, float uz, float spd,
                                   int lock_floor, float goal_y)
{
  float side = (officer_slot & 1) ? 1.0f : -1.0f;
  const float angles[9] = {
    0.0f, 0.383972f * side, -0.383972f * side,
    0.785398f * side, -0.785398f * side,
    1.25664f * side, -1.25664f * side,
    1.570796f * side, -1.570796f * side
  };
  int ncand = (ux != 0.0f && uz != 0.0f) ? 11 : 9;
  for (int j = 0; j < ncand; j++) {
    float rx, rz;
    if (j < 9) {
      float c = cosf(angles[j]), s = sinf(angles[j]);
      rx = (ux * c - uz * s) * spd;
      rz = (ux * s + uz * c) * spd;
    } else {
      rx = (j == 9) ? ux * spd : 0.0f;
      rz = (j == 10) ? uz * spd : 0.0f;
    }
    struct swat3_vec3 cand = *pos;
    if (!swat3_sim_walk_ai(sim, &cand, rx, rz, 18.0f) ||
        fabsf(cand.y - pos->y) > 18.0f)
      continue;
    if (lock_floor && fabsf(cand.y - goal_y) > 18.0f &&
        fabsf(cand.y - goal_y) > fabsf(pos->y - goal_y) + 0.5f)
      continue;
    int moves_closer = 0;
    for (size_t k = 0; k < sim->nnpcs; k++) {
      if (k == self_idx)
        continue;
      const struct swat3_npc *o = &sim->npcs[k];
      if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
          o->state == SWAT3_NPC_INCAPACITATED || fabsf(o->pos.y - pos->y) > 36.0f)
        continue;
      float cur_d = hypotf(pos->x - o->pos.x, pos->z - o->pos.z);
      float new_d = hypotf(cand.x - o->pos.x, cand.z - o->pos.z);
      if (new_d < 14.0f && new_d < cur_d - 1e-3f) {
        moves_closer = 1;
        break;
      }
    }
    if (moves_closer)
      continue;
    *pos = cand;
    return 1;
  }
  return 0;
}

const char *swat3_ai_component(void)
{
  return "ai";
}

static float dist_xz(struct swat3_vec3 a, struct swat3_vec3 b)
{
  float dx = a.x - b.x, dz = a.z - b.z;
  return sqrtf(dx * dx + dz * dz);
}

static int ai_seg_hits_cylinder(struct swat3_vec3 eye, struct swat3_vec3 tgt,
                                struct swat3_vec3 pos)
{
  float dx = tgt.x - eye.x, dz = tgt.z - eye.z;
  float d2 = dx * dx + dz * dz;
  if (d2 < 1e-4f)
    return 0;
  float ox = pos.x - eye.x, oz = pos.z - eye.z;
  float t = (ox * dx + oz * dz) / d2;
  if (t <= 0.0f || t >= 1.0f)
    return 0;
  float px = eye.x + dx * t;
  float py = eye.y + (tgt.y - eye.y) * t;
  float pz = eye.z + dz * t;
  float rx = px - pos.x, rz = pz - pos.z;
  return (rx * rx + rz * rz <= 21.0f * 21.0f) &&
         py >= pos.y - 6.0f && py <= pos.y + 72.0f;
}

static int ai_line_of_fire_blocked(const struct swat3_sim *sim, int shooter_idx,
                                   int target_idx, struct swat3_vec3 eye,
                                   struct swat3_vec3 tgt)
{
  if (sim->player.health > 0 && ai_seg_hits_cylinder(eye, tgt, sim->player.pos))
    return 1;
  for (size_t m = 0; m < sim->nnpcs; m++) {
    if ((int)m == shooter_idx || (int)m == target_idx)
      continue;
    const struct swat3_npc *n = &sim->npcs[m];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (n->role == SWAT3_ROLE_OFFICER || swat3_role_is_noncombatant(n->role) ||
        n->friendly || n->state == SWAT3_NPC_SURRENDERING ||
        n->state == SWAT3_NPC_CUFFED) {
      if (ai_seg_hits_cylinder(eye, tgt, n->pos))
        return 1;
    }
  }
  return 0;
}

static char ai_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int ai_ieq(const char *a, const char *b)
{
  if (!a || !b) return 0;
  while (*a && *b) {
    if (ai_lo(*a) != ai_lo(*b)) return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int ai_icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle) return 0;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p; p++) {
    size_t i = 0;
    while (i < nl && p[i] && ai_lo(p[i]) == ai_lo(needle[i])) i++;
    if (i == nl) return 1;
  }
  return 0;
}

static int ai_nonblocking_poly(const struct swat3_scn_poly *p)
{
  if (!p) return 1;
  if ((p->flags & 0x0080u) != 0) return 1;
  const char *t = p->tex_name;
  return ai_ieq(t, "portal") || ai_ieq(t, "hint") || ai_ieq(t, "skip") ||
         ai_ieq(t, "origin") || ai_ieq(t, "null") || ai_ieq(t, "nodraw") ||
         ai_ieq(t, "clip") || ai_icontains(t, "trigger");
}

static int ai_point_in_poly(struct swat3_vec3 hp, const struct swat3_plane *pl,
                            const struct swat3_scn_poly *p,
                            const struct swat3_vec3 *verts, uint32_t nverts,
                            const uint32_t *indices, uint32_t ncorners)
{
  if ((uint64_t)p->first_corner + p->num_verts > ncorners)
    return 0;
  float x0 = 1e30f, y0 = 1e30f, z0 = 1e30f;
  float x1 = -1e30f, y1 = -1e30f, z1 = -1e30f;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    uint32_t vi = indices[p->first_corner + k];
    if (vi >= nverts) return 0;
    struct swat3_vec3 v = verts[vi];
    if (v.x < x0) x0 = v.x;
    if (v.x > x1) x1 = v.x;
    if (v.y < y0) y0 = v.y;
    if (v.y > y1) y1 = v.y;
    if (v.z < z0) z0 = v.z;
    if (v.z > z1) z1 = v.z;
  }
  if (hp.x < x0 - 0.25f || hp.x > x1 + 0.25f ||
      hp.y < y0 - 0.25f || hp.y > y1 + 0.25f ||
      hp.z < z0 - 0.25f || hp.z > z1 + 0.25f)
    return 0;
  float nl = sqrtf(pl->nx * pl->nx + pl->ny * pl->ny + pl->nz * pl->nz);
  if (nl < 1e-4f) return 1;
  struct swat3_vec3 n = { pl->nx / nl, pl->ny / nl, pl->nz / nl };
  int pos_out = 0, neg_out = 0;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    struct swat3_vec3 a = verts[indices[p->first_corner + k]];
    struct swat3_vec3 b = verts[indices[p->first_corner + ((k + 1) % p->num_verts)]];
    struct swat3_vec3 e = { b.x - a.x, b.y - a.y, b.z - a.z };
    float el = sqrtf(e.x * e.x + e.y * e.y + e.z * e.z);
    if (el < 1e-4f) continue;
    struct swat3_vec3 w = { hp.x - a.x, hp.y - a.y, hp.z - a.z };
    struct swat3_vec3 c = {
      e.y * w.z - e.z * w.y,
      e.z * w.x - e.x * w.z,
      e.x * w.y - e.y * w.x
    };
    float sd = (c.x * n.x + c.y * n.y + c.z * n.z) / el;
    if (sd > 0.25f) pos_out = 1;
    if (sd < -0.25f) neg_out = 1;
    if (pos_out && neg_out) return 0;
  }
  return 1;
}

static int ai_door_panel_hit(struct swat3_vec3 a, struct swat3_vec3 b,
                             struct swat3_vec3 hinge, float vx, float vz,
                             float u_min, float u_max)
{
  float sx = b.x - a.x, sz = b.z - a.z;
  float det = vx * sz - vz * sx;
  if (fabsf(det) <= 1e-5f)
    return 0;
  float dx = hinge.x - a.x, dz = hinge.z - a.z;
  float u = (vx * dz - vz * dx) / det;
  float w = (sx * dz - sz * dx) / det;
  if (u >= u_min && u <= u_max && w >= -0.02f && w <= 1.02f) {
    float hy = a.y + (b.y - a.y) * u;
    return hy >= hinge.y - 4.0f && hy <= hinge.y + 88.0f;
  }
  return 0;
}

static void ai_door_panel_vector(const struct swat3_door *d, float *vx, float *vz)
{
  float rad = d->open_deg * (3.14159265f / 180.0f);
  float c = cosf(rad), s = sinf(rad);
  float lx = d->latch.x - d->hinge.x, lz = d->latch.z - d->hinge.z;
  *vx = lx * c - lz * s;
  *vz = lx * s + lz * c;
}

static int ai_crosses_locked_door(const struct swat3_sim *sim,
                                  struct swat3_vec3 a, struct swat3_vec3 b)
{
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d) ||
        !(d->locked || (d->door_flags & SWAT3_DOOR_WEDGED)))
      continue;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      struct swat3_vec3 mid_a = { a.x, a.y + 38.0f, a.z };
      struct swat3_vec3 mid_b = { b.x, b.y + 38.0f, b.z };
      if (swat3_door_sliding_segment_hit(sim, d, mid_a, mid_b, NULL, NULL))
        return 1;
      continue;
    }
    float vx, vz;
    ai_door_panel_vector(d, &vx, &vz);
    if (ai_door_panel_hit(a, b, d->hinge, vx, vz, 1e-4f, 1.0001f))
      return 1;
  }
  return 0;
}

/* Scene geometry is immutable for a scene generation.  Invalid or non-finite
 * geometry uses the original traversal, including its block culling. */
struct ai_los_grid {
  const struct swat3_scn_poly *polys;
  const struct swat3_vec3 *verts;
  const uint32_t *indices;
  const struct swat3_plane *planes;
  uint32_t npolys, nverts, ncorners, nplanes;
  uint64_t generation;
  uint32_t *cell_offsets, *cell_refs, *visit, stamp;
  double min_x, min_z, scale_x, scale_z;
  int failed;
};

enum { AI_LOS_GRID_DIM = 128, AI_LOS_GRID_CELLS = AI_LOS_GRID_DIM * AI_LOS_GRID_DIM };

static int ai_los_cell(double value, double origin, double scale)
{
  double v = (value - origin) * scale;
  if (v <= 0.0) return 0;
  if (v >= AI_LOS_GRID_DIM - 1) return AI_LOS_GRID_DIM - 1;
  return (int)v;
}

static int ai_los_poly_bounds(const struct swat3_sim *sim, uint32_t i,
                              double *x0, double *x1, double *z0, double *z1)
{
  const struct swat3_scn_poly *p = &sim->scn.polys[i];
  if (p->num_verts < 3 || p->plane_idx >= sim->scn.nplanes ||
      ai_nonblocking_poly(p)) return 0;
  if ((uint64_t)p->first_corner + p->num_verts > sim->scn.ncorners) return 0;
  *x0 = *z0 = 1e30f; *x1 = *z1 = -1e30f;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    uint32_t vi = sim->scn.indices[p->first_corner + k];
    if (vi >= sim->scn.nverts) return 0;
    struct swat3_vec3 v = sim->scn.verts[vi];
    if (!isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z) ||
        fabsf(v.x) > 1e6f || fabsf(v.z) > 1e6f) return -1;
    if (v.x < *x0) *x0 = v.x;
    if (v.x > *x1) *x1 = v.x;
    if (v.z < *z0) *z0 = v.z;
    if (v.z > *z1) *z1 = v.z;
  }
  /* Match the float rounding of ai_point_in_poly's expanded bounds. */
  *x0 = (float)*x0 - 0.25f; *x1 = (float)*x1 + 0.25f;
  *z0 = (float)*z0 - 0.25f; *z1 = (float)*z1 + 0.25f;
  return 1;
}

static struct ai_los_grid *ai_los_grid_get(const struct swat3_sim *sim)
{
  static struct ai_los_grid g;
  if (g.polys == sim->scn.polys && g.npolys == sim->scn.npolys &&
      g.verts == sim->scn.verts && g.nverts == sim->scn.nverts &&
      g.indices == sim->scn.indices && g.ncorners == sim->scn.ncorners &&
      g.planes == sim->scn.planes && g.nplanes == sim->scn.nplanes &&
      g.generation == sim->scene_generation)
    return &g;
  free(g.cell_offsets); free(g.cell_refs); free(g.visit);
  memset(&g, 0, sizeof g);
  g.polys = sim->scn.polys; g.npolys = sim->scn.npolys;
  g.verts = sim->scn.verts; g.nverts = sim->scn.nverts;
  g.indices = sim->scn.indices; g.ncorners = sim->scn.ncorners;
  g.planes = sim->scn.planes; g.nplanes = sim->scn.nplanes;
  g.generation = sim->scene_generation;
  g.failed = 1;
  for (uint32_t i = 0; i < g.nplanes; i++) {
    const struct swat3_plane *p = &sim->scn.planes[i];
    if (!(fabsf(p->nx) <= 1e20f && fabsf(p->ny) <= 1e20f &&
          fabsf(p->nz) <= 1e20f && fabsf(p->dist) <= 1e30f)) return &g;
  }
  double x0, x1, z0, z1, max_x = -INFINITY, max_z = -INFINITY;
  double raw_min_x = INFINITY, raw_min_z = INFINITY;
  double sx[2048], sz[2048];
  size_t ns = 0;
  uint32_t valid_count = 0;
  const uint32_t stride = g.npolys > 2048u ? g.npolys / 2048u : 1u;
  for (uint32_t i = 0; i < g.npolys; i++) {
    int valid = ai_los_poly_bounds(sim, i, &x0, &x1, &z0, &z1);
    if (valid < 0) return &g;
    if (!valid) continue;
    if (x0 < raw_min_x) raw_min_x = x0;
    if (x1 > max_x) max_x = x1;
    if (z0 < raw_min_z) raw_min_z = z0;
    if (z1 > max_z) max_z = z1;
    if (ns < 2048u && valid_count++ % stride == 0u) {
      sx[ns] = 0.5 * (x0 + x1);
      sz[ns] = 0.5 * (z0 + z1);
      ns++;
    }
  }
  if (!isfinite(raw_min_x)) { raw_min_x = raw_min_z = max_x = max_z = 0; }
  double span_x, span_z;
  swat3_grid_focus_range(sx, ns, raw_min_x, max_x, &g.min_x, &span_x);
  swat3_grid_focus_range(sz, ns, raw_min_z, max_z, &g.min_z, &span_z);
  g.scale_x = span_x > 0.0 ? (double)AI_LOS_GRID_DIM / span_x : 0.0;
  g.scale_z = span_z > 0.0 ? (double)AI_LOS_GRID_DIM / span_z : 0.0;
  g.cell_offsets = calloc(AI_LOS_GRID_CELLS + 1, sizeof *g.cell_offsets);
  g.visit = calloc(g.npolys, sizeof *g.visit);
  if (!g.cell_offsets || !g.visit) return &g;
  for (uint32_t i = 0; i < g.npolys; i++) {
    if (ai_los_poly_bounds(sim, i, &x0, &x1, &z0, &z1) != 1) continue;
    int xa = ai_los_cell(x0, g.min_x, g.scale_x), xb = ai_los_cell(x1, g.min_x, g.scale_x);
    int za = ai_los_cell(z0, g.min_z, g.scale_z), zb = ai_los_cell(z1, g.min_z, g.scale_z);
    for (int z = za; z <= zb; z++) for (int x = xa; x <= xb; x++) {
      uint32_t *n = &g.cell_offsets[z * AI_LOS_GRID_DIM + x + 1];
      if (*n == UINT32_MAX) return &g;
      ++*n;
    }
  }
  for (int c = 1; c <= AI_LOS_GRID_CELLS; c++) {
    if (UINT32_MAX - g.cell_offsets[c - 1] < g.cell_offsets[c]) return &g;
    g.cell_offsets[c] += g.cell_offsets[c - 1];
  }
  size_t refs = g.cell_offsets[AI_LOS_GRID_CELLS];
  if (refs > SIZE_MAX / sizeof *g.cell_refs) return &g;
  g.cell_refs = malloc((refs ? refs : 1) * sizeof *g.cell_refs);
  if (!g.cell_refs) return &g;
  for (uint32_t i = 0; i < g.npolys; i++) {
    if (ai_los_poly_bounds(sim, i, &x0, &x1, &z0, &z1) != 1) continue;
    int xa = ai_los_cell(x0, g.min_x, g.scale_x), xb = ai_los_cell(x1, g.min_x, g.scale_x);
    int za = ai_los_cell(z0, g.min_z, g.scale_z), zb = ai_los_cell(z1, g.min_z, g.scale_z);
    for (int z = za; z <= zb; z++) for (int x = xa; x <= xb; x++)
      g.cell_refs[g.cell_offsets[z * AI_LOS_GRID_DIM + x]++] = i;
  }
  for (int c = AI_LOS_GRID_CELLS; c > 0; c--)
    g.cell_offsets[c] = g.cell_offsets[c - 1];
  g.cell_offsets[0] = 0;
  g.failed = 0;
  return &g;
}


static struct {
  int active;
  unsigned ticks, los_calls, path_calls;
  uint64_t total, los, path, officers, suspects, see, patrol, alert, threat, portal, walk;
} ai_profile;

static int ai_door_los_impl(const struct swat3_sim *sim, struct swat3_vec3 a,
                       struct swat3_vec3 b, int ignore_door)
{
  if (sim->loaded == 1 && sim->scn.polys && sim->scn.npolys > 0 &&
      sim->scn.planes && sim->scn.verts && sim->scn.indices) {
    struct swat3_trace_query q;
    const struct swat3_vec3 delta = { b.x - a.x, b.y - a.y, b.z - a.z };
    swat3_ballistics_query_ray(sim, a, delta, 1.0f, &q);
    struct ai_los_grid *grid = ai_los_grid_get(sim);
    if (!grid->failed && isfinite(a.x) && isfinite(a.y) && isfinite(a.z) &&
        isfinite(b.x) && isfinite(b.y) && isfinite(b.z) &&
        isfinite(delta.x) && isfinite(delta.y) && isfinite(delta.z) &&
        fabsf(a.x) <= 1e6f && fabsf(a.y) <= 1e6f && fabsf(a.z) <= 1e6f &&
        fabsf(b.x) <= 1e6f && fabsf(b.y) <= 1e6f && fabsf(b.z) <= 1e6f) {
      if (++grid->stamp == 0) {
        memset(grid->visit, 0, (size_t)grid->npolys * sizeof *grid->visit);
        grid->stamp = 1;
      }
      /* Expand both bounds: this also covers float interpolation rounding. */
      double x0 = (double)fminf(a.x, b.x) - 0.25;
      double x1 = (double)fmaxf(a.x, b.x) + 0.25;
      double z0 = (double)fminf(a.z, b.z) - 0.25;
      double z1 = (double)fmaxf(a.z, b.z) + 0.25;
      int xa = ai_los_cell(x0, grid->min_x, grid->scale_x);
      int xb = ai_los_cell(x1, grid->min_x, grid->scale_x);
      int za = ai_los_cell(z0, grid->min_z, grid->scale_z);
      int zb = ai_los_cell(z1, grid->min_z, grid->scale_z);
      const int use_ray = (xb - xa + 1) * (zb - za + 1) > 9;
      struct swat3_grid_rect rect = {xa, xb, za, zb};
      struct swat3_grid_ray ray = {0};
      if (use_ray) {
        const double xp = 4.0 * FLT_EPSILON * (fabs(a.x) + fabs(b.x)) + 0.25;
        const double zp = 4.0 * FLT_EPSILON * (fabs(a.z) + fabs(b.z)) + 0.25;
        ray.x = grid_ray_axis(((double)a.x - grid->min_x) * grid->scale_x,
                              ((double)b.x - grid->min_x) * grid->scale_x,
                              xp * grid->scale_x, AI_LOS_GRID_DIM, xa, xb);
        ray.z = grid_ray_axis(((double)a.z - grid->min_z) * grid->scale_z,
                              ((double)b.z - grid->min_z) * grid->scale_z,
                              zp * grid->scale_z, AI_LOS_GRID_DIM, za, zb);
        rect = grid_ray_first(&ray);
      }
      do {
      for (int z = rect.z0; z <= rect.z1; z++) for (int x = rect.x0; x <= rect.x1; x++) {
        int cell = z * AI_LOS_GRID_DIM + x;
        for (uint32_t r = grid->cell_offsets[cell]; r < grid->cell_offsets[cell + 1]; r++) {
          uint32_t i = grid->cell_refs[r];
          if (grid->visit[i] == grid->stamp) continue;
          grid->visit[i] = grid->stamp;
          if (q.active && !swat3_ballistics_block_hit(sim, i / SWAT3_TRACE_BLOCK_FACES,
                                                       &q, 0.0, 1.0, 0.25f)) continue;
          const struct swat3_scn_poly *p = &sim->scn.polys[i];
          if (p->num_verts < 3 || p->plane_idx >= sim->scn.nplanes)
            continue;
          const struct swat3_plane *pl = &sim->scn.planes[p->plane_idx];
          float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist;
          float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist;
          if ((d0 >= 0.0f && d1 <= 0.0f && (d0 > 0.0f || d1 < 0.0f)) ||
              (d0 <= 0.0f && d1 >= 0.0f && (d0 < 0.0f || d1 > 0.0f))) {
            float denom = d0 - d1;
            float t = (fabsf(denom) > 1e-6f) ? (d0 / denom) : 0.0f;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
            struct swat3_vec3 hp = {
              a.x + (b.x - a.x) * t,
              a.y + (b.y - a.y) * t,
              a.z + (b.z - a.z) * t
            };
            if (ai_point_in_poly(hp, pl, p, sim->scn.verts, sim->scn.nverts,
                                 sim->scn.indices, sim->scn.ncorners))
              return 0;
          }
        }
      }
      } while (use_ray && grid_ray_next(&ray, &rect));
    } else {
      const uint32_t count = sim->scn.npolys;
      for (uint32_t i = 0; i < count;) {
        uint32_t end = count;
        if (q.active) {
          if (count - i > SWAT3_TRACE_BLOCK_FACES)
            end = i + SWAT3_TRACE_BLOCK_FACES;
          if (!swat3_ballistics_block_hit(sim, i / SWAT3_TRACE_BLOCK_FACES, &q, 0.0, 1.0, 0.25f)) {
            i = end;
            continue;
          }
        }
        for (; i < end; i++) {
          const struct swat3_scn_poly *p = &sim->scn.polys[i];
          if (p->num_verts < 3 || p->plane_idx >= sim->scn.nplanes)
            continue;
          const struct swat3_plane *pl = &sim->scn.planes[p->plane_idx];
          float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist;
          float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist;
          if ((d0 >= 0.0f && d1 <= 0.0f && (d0 > 0.0f || d1 < 0.0f)) ||
              (d0 <= 0.0f && d1 >= 0.0f && (d0 < 0.0f || d1 > 0.0f))) {
            float denom = d0 - d1;
            float t = (fabsf(denom) > 1e-6f) ? (d0 / denom) : 0.0f;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
            struct swat3_vec3 hp = {
              a.x + (b.x - a.x) * t,
              a.y + (b.y - a.y) * t,
              a.z + (b.z - a.z) * t
            };
            if (ai_point_in_poly(hp, pl, p, sim->scn.verts, sim->scn.nverts,
                                 sim->scn.indices, sim->scn.ncorners) &&
                !ai_nonblocking_poly(p))
              return 0;
          }
        }
      }
    }
  }
  const float rx0 = fminf(a.x, b.x), rx1 = fmaxf(a.x, b.x);
  const float ry0 = fminf(a.y, b.y), ry1 = fmaxf(a.y, b.y);
  const float rz0 = fminf(a.z, b.z), rz1 = fmaxf(a.z, b.z);
  for (size_t di = 0; di < sim->ndoors; di++) {
    if ((int)di == ignore_door)
      continue;
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d))
      continue;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      if (swat3_door_sliding_segment_hit(sim, d, a, b, NULL, NULL))
        return 0;
      continue;
    }
    if (d->breached && fabsf(d->target_deg) > 25.f)
      continue;
    if (ry1 < d->hinge.y - 8.0f || ry0 > d->hinge.y + 96.0f)
      continue;
    float vx, vz;
    ai_door_panel_vector(d, &vx, &vz);
    /* The panel test accepts w in [-0.02, 1.02]. */
    const float px = d->hinge.x + vx, pz = d->hinge.z + vz;
    const float pad_x = 2.0f + 0.02f * fabsf(vx);
    const float pad_z = 2.0f + 0.02f * fabsf(vz);
    if (rx1 < fminf(d->hinge.x, px) - pad_x || rx0 > fmaxf(d->hinge.x, px) + pad_x ||
        rz1 < fminf(d->hinge.z, pz) - pad_z || rz0 > fmaxf(d->hinge.z, pz) + pad_z)
      continue;
    if (ai_door_panel_hit(a, b, d->hinge, vx, vz, 0.005f, 0.995f))
      return 0;
  }
  return 1;
}

static int ai_door_los(const struct swat3_sim *sim, struct swat3_vec3 a,
                       struct swat3_vec3 b, int ignore_door)
{
  if (!ai_profile.active) return ai_door_los_impl(sim, a, b, ignore_door);
  uint64_t start = SDL_GetPerformanceCounter();
  int result = ai_door_los_impl(sim, a, b, ignore_door);
  ai_profile.los += SDL_GetPerformanceCounter() - start;
  ai_profile.los_calls++;
  return result;
}

static uint32_t ai_hash_u32(uint32_t a, uint32_t b, uint32_t c)
{
  uint32_t h = a * 2654435761u ^ b * 2246822519u ^ c * 3266489917u;
  h ^= h >> 16;
  h *= 2246822519u;
  h ^= h >> 13;
  h *= 3266489917u;
  return h ^ (h >> 16);
}

static float ai_signed_unit(uint32_t seed)
{
  /* Deterministic symmetric sample in [-1.0f, 1.0f] without stdlib rand(). */
  return ((float)(seed & 0xffffu) * (1.0f / 32767.5f)) - 1.0f;
}

static int ai_weapon_is_auto(const struct swat3_weapon *w)
{
  if (!w)
    return 0;
  if (w->fire_delay > 0.01f && w->fire_delay <= 0.16f)
    return 1;
  static const char *const k_auto[] = {
    "mp5", "m4", "ak", "g36", "uzi", "tec9", "ump", "p90", "saw", "hk53",
    "aug", "ar15"
  };
  for (size_t i = 0; i < sizeof k_auto / sizeof k_auto[0]; i++) {
    if (ai_icontains(w->key, k_auto[i]))
      return 1;
  }
  return 0;
}

static void consume_npc_ammo(struct swat3_sim *sim, size_t idx, struct swat3_npc *n,
                             swat3_weapon_id fired, const struct swat3_weapon *sgun)
{
  if (n->primary_wpn == SWAT3_NO_WEAPON && n->secondary_wpn == SWAT3_NO_WEAPON) {
    const struct swat3_weapon *w = swat3_weapon_get(&sim->weapons, sim->weapons.suspect);
    if (!n->armed || !w) {
      n->armed = 0;
      return;
    }
    uint32_t total = (uint32_t)w->ammo[0].capacity + (uint32_t)w->ammo[0].reserve;
    if (total == 0u) total = 30u;
    if (total > UINT16_MAX) total = UINT16_MAX;
    n->primary_wpn = sim->weapons.suspect;
    n->primary_ammo = (uint16_t)total;
    fired = n->primary_wpn;
    sgun = w;
  }
  if (fired == n->primary_wpn && n->primary_ammo > 0u)
    n->primary_ammo--;
  else if (fired == n->secondary_wpn && n->secondary_ammo > 0u)
    n->secondary_ammo--;

  if (idx < SWAT3_MAX_NPCS) {
    if (fired == n->primary_wpn && n->primary_ammo == 0u &&
        n->secondary_wpn != SWAT3_NO_WEAPON && n->secondary_ammo > 0u) {
      sim->npc_reload_ticks[idx] = 18u;
      sim->npc_shots_in_mag[idx] = 0u;
      sim->npc_burst_left[idx] = 0u;
      swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, n->pos, n->secondary_wpn, "reload");
    } else if (n->primary_ammo > 0u || n->secondary_ammo > 0u) {
      sim->npc_shots_in_mag[idx]++;
      uint32_t mag_cap = (sgun && sgun->ammo[0].capacity > 0u) ? sgun->ammo[0].capacity : 15u;
      if (mag_cap < 6u) mag_cap = 6u;
      else if (mag_cap > 60u) mag_cap = 60u;
      if (sim->npc_shots_in_mag[idx] >= (uint8_t)mag_cap) {
        sim->npc_shots_in_mag[idx] = 0u;
        sim->npc_burst_left[idx] = 0u;
        sim->npc_reload_ticks[idx] = 48u;
        swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, n->pos, fired, "reload");
      }
    }
  }
  if (n->primary_ammo == 0u && n->secondary_ammo == 0u) {
    n->armed = 0;
    if (n->morale < 0.50f && !n->friendly) {
      n->state = SWAT3_NPC_SURRENDERING;
      n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
      n->ai_target_p1 = 0u;
      swat3_sim_drop_npc_weapons(sim, n);
    }
  }
}

static float ai_surrender_threshold(const struct swat3_sim *sim, int from_los)
{
  if (!swat3_sim_difficulty_active(sim))
    return from_los ? 0.32f : 0.35f;
  int diff = swat3_sim_get_difficulty(sim);
  float base = (diff == 0) ? 0.45f : (diff == 1) ? 0.35f : (diff == 2) ? 0.25f : 0.20f;
  return from_los ? (base - 0.03f) : base;
}

static uint8_t ms_to_deci_clamped(float ms, float scale, uint8_t lo, uint8_t hi, uint8_t fb)
{
  if (!isfinite(ms) || ms <= 0.f)
    return fb;
  long v = lroundf((ms * 0.01f) * scale);
  if (v < (long)lo) return lo;
  if (v > (long)hi) return hi;
  return (uint8_t)v;
}

static void ai_enter_surrender(struct swat3_sim *sim, struct swat3_npc *n,
                               int allow_fake, const struct swat3_char_def *cd)
{
  const int diff_on = swat3_sim_difficulty_active(sim);
  const int diff = swat3_sim_get_difficulty(sim);
  const int swat4_active = (sim->swat4.flags & SWAT4_SIM_ACTIVE) != 0u;
  const enum swat3_npc_state prev_st = n->state;
  n->ai_target_p1 = 0u;
  n->ai_timer = 0u;
  n->crouched = 0u;

  int can_fake = allow_fake && !swat3_role_is_noncombatant(n->role) &&
                 !n->friendly && n->armed && n->stun_sec <= 0.0f &&
                 n->inj.gas_ticks == 0 && !(n->ai_flags & SWAT3_AI_FLAG_FAKE_USED) &&
                 n->morale >= 0.04f &&
                 ((diff_on && (diff >= 2 || (cd && cd->aggression >= 7) ||
                   (n->secondary_wpn != SWAT3_NO_WEAPON && n->secondary_ammo > 0u))) ||
                  (swat4_active && n->role == SWAT3_ROLE_SUSPECT &&
                   (n->morale <= 0.35f ||
                    (n->secondary_wpn != SWAT3_NO_WEAPON && n->secondary_ammo > 0u))));
  if (can_fake) {
    if (n->secondary_wpn != SWAT3_NO_WEAPON && n->secondary_ammo > 0u) {
      if (n->primary_wpn != SWAT3_NO_WEAPON) {
        swat3_weapon_id sw = n->secondary_wpn;
        uint16_t sa = n->secondary_ammo;
        n->secondary_wpn = SWAT3_NO_WEAPON;
        n->secondary_ammo = 0u;
        swat3_sim_drop_npc_weapons(sim, n);
        n->secondary_wpn = sw;
        n->secondary_ammo = sa;
      }
      n->armed = 0;
    } else {
      swat3_sim_drop_npc_weapons(sim, n);
    }
    n->state = SWAT3_NPC_SURRENDERING;
    n->ai_mode = (uint8_t)SWAT3_AI_MODE_FAKE_SURRENDER;
    n->ai_flags |= SWAT3_AI_FLAG_FAKE_USED;
    float dscale = (diff == 0) ? 1.3f : (diff == 1) ? 1.0f : (diff == 2) ? 0.7f : 0.5f;
    n->ai_timer = ms_to_deci_clamped(sim->ballistics.cfg.restraint_wait_ms, dscale, 20u, 250u, 100u);
  } else {
    n->state = SWAT3_NPC_SURRENDERING;
    n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
    swat3_sim_drop_npc_weapons(sim, n);
  }
  if (prev_st != SWAT3_NPC_SURRENDERING)
    swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_SURRENDER);
}

static float ai_door_open_req(const struct swat3_door *d)
{
  float m = fabsf(d->max_deg);
  if (d->door_flags & SWAT3_DOOR_SLIDING)
    return (m >= 10.0f) ? (0.9f * m) : 36.0f;
  return (m >= 10.0f) ? fminf(36.0f, 0.9f * m) : 36.0f;
}

static int ai_door_is_blocked(const struct swat3_door *d)
{
  if (!d || swat3_door_is_deleted(d))
    return 0;
  float req = ai_door_open_req(d);
  int is_open = fabsf(d->open_deg) >= req && fabsf(d->target_deg) >= req;
  int unopenable = swat3_door_is_trigger_only(d) || fabsf(d->max_deg) < 10.0f;
  return !is_open && (d->locked || (d->door_flags & SWAT3_DOOR_WEDGED) || unopenable);
}

static void ai_set_door_open_target(struct swat3_door *d)
{
  const int was_blocked = ai_door_is_blocked(d);
  if (d->target_deg != d->max_deg)
    g_items_doors_sig.sim = NULL;
  d->target_deg = d->max_deg;
  if (was_blocked != ai_door_is_blocked(d)) {
    g_step_door_sig_valid = 0;
    g_step_blocked_door_sig_valid = 0;
  }
}

static int ai_crosses_blocked_door(const struct swat3_sim *sim,
                                   struct swat3_vec3 a, struct swat3_vec3 b)
{
  if (!sim || sim->ndoors == 0)
    return 0;
  struct swat3_vec3 mid_a = { a.x, a.y + 38.0f, a.z };
  struct swat3_vec3 mid_b = { b.x, b.y + 38.0f, b.z };
  float sx = mid_b.x - mid_a.x, sz = mid_b.z - mid_a.z;
  for (size_t di = 0; di < sim->ndoors && di < SWAT3_MAX_DOORS; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (!ai_door_is_blocked(d))
      continue;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      if (swat3_door_sliding_segment_hit(sim, d, mid_a, mid_b, NULL, NULL))
        return 1;
      continue;
    }
    if (fmaxf(mid_a.y, mid_b.y) < d->hinge.y - 4.0f ||
        fminf(mid_a.y, mid_b.y) > d->hinge.y + 88.0f)
      continue;
    float lx = d->latch.x - d->hinge.x, lz = d->latch.z - d->hinge.z;
    float r = 1.03f * (fabsf(lx) + fabsf(lz)) + 2.0f;
    if (fmaxf(mid_a.x, mid_b.x) < d->hinge.x - r ||
        fminf(mid_a.x, mid_b.x) > d->hinge.x + r ||
        fmaxf(mid_a.z, mid_b.z) < d->hinge.z - r ||
        fminf(mid_a.z, mid_b.z) > d->hinge.z + r)
      continue;
    float vx, vz;
    ai_door_panel_vector(d, &vx, &vz);
    float det = vx * sz - vz * sx;
    float dx = d->hinge.x - mid_a.x, dz = d->hinge.z - mid_a.z;
    if (fabsf(det) > 1e-5f) {
      float u = (vx * dz - vz * dx) / det;
      float w = (sx * dz - sz * dx) / det;
      if (u >= -1e-4f && u <= 1.0001f && w >= -0.02f && w <= 1.02f) {
        float uc = (u < 0.0f) ? 0.0f : (u > 1.0f ? 1.0f : u);
        float hy = mid_a.y + (mid_b.y - mid_a.y) * uc;
        if (hy >= d->hinge.y - 4.0f && hy <= d->hinge.y + 88.0f)
          return 1;
      }
    } else {
      float l2 = vx * vx + vz * vz;
      if (l2 > 1e-4f && fabsf(vx * dz - vz * dx) / sqrtf(l2) <= 1.0f) {
        float t0 = (-dx * vx - dz * vz) / l2;
        float t1 = ((mid_b.x - d->hinge.x) * vx + (mid_b.z - d->hinge.z) * vz) / l2;
        if (fmaxf(t0, t1) >= -0.02f && fminf(t0, t1) <= 1.02f &&
            fmaxf(mid_a.y, mid_b.y) >= d->hinge.y - 4.0f &&
            fminf(mid_a.y, mid_b.y) <= d->hinge.y + 88.0f)
          return 1;
      }
    }
  }
  return 0;
}

static int ai_open_doors_ahead(struct swat3_sim *sim, struct swat3_vec3 pos,
                              float yaw_rad, float radius)
{
  float fx = cosf(yaw_rad);
  float fz = sinf(yaw_rad);
  int busy = 0;
  for (size_t di = 0; di < sim->ndoors; di++) {
    struct swat3_door *ud = &sim->doors[di];
    const float req = ai_door_open_req(ud);
    const int swinging = fabsf(ud->target_deg) >= req &&
                         fabsf(ud->open_deg) < req;
    if (swat3_door_is_deleted(ud) || swat3_door_is_trigger_only(ud) ||
        ud->locked || (ud->door_flags & SWAT3_DOOR_WEDGED) ||
        fabsf(ud->max_deg) < 10.f || (fabsf(ud->target_deg) >= req && !swinging))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, ud);
    if (fabsf(dmid.y - pos.y) > 72.f)
      continue;
    struct swat3_vec3 door_pt = dmid;
    float sx = ud->latch.x - ud->hinge.x;
    float sz = ud->latch.z - ud->hinge.z;
    float seg_len = sqrtf(sx * sx + sz * sz);
    int hit = 0;
    if (seg_len > 1.0f) {
      float x0 = (ud->hinge.x - pos.x) * fx + (ud->hinge.z - pos.z) * fz;
      float y0 = (ud->hinge.x - pos.x) * (-fz) + (ud->hinge.z - pos.z) * fx;
      float x1 = (ud->latch.x - pos.x) * fx + (ud->latch.z - pos.z) * fz;
      float y1 = (ud->latch.x - pos.x) * (-fz) + (ud->latch.z - pos.z) * fx;
      float dx = x1 - x0;
      float dy = y1 - y0;
      float u_lo = 0.0f;
      float u_hi = 1.0f;
      const float p[4] = { -dx, dx, -dy, dy };
      const float q[4] = { x0 + 0.25f, radius - x0, y0 + 18.0f, 18.0f - y0 };
      int ok = 1;
      for (int k = 0; k < 4; k++) {
        if (fabsf(p[k]) <= 1e-6f) {
          if (q[k] < 0.0f) {
            ok = 0;
            break;
          }
        } else {
          float r = q[k] / p[k];
          if (p[k] < 0.0f) {
            if (r > u_lo)
              u_lo = r;
          } else {
            if (r < u_hi)
              u_hi = r;
          }
        }
      }
      if (ok && u_lo <= u_hi) {
        float x_max = fmaxf(x0 + u_lo * dx, x0 + u_hi * dx);
        hit = (x_max > 1.0f || (x_max >= -0.25f && fabsf(dx) < 0.7f * seg_len));
      }
      if (hit) {
        float uc = 0.5f * (u_lo + u_hi);
        door_pt = (struct swat3_vec3){
          ud->hinge.x + uc * sx, dmid.y, ud->hinge.z + uc * sz
        };
      }
    } else {
      float dx = dmid.x - pos.x;
      float dz = dmid.z - pos.z;
      float d_pos = hypotf(dx, dz);
      hit = (d_pos <= radius && (d_pos <= 1e-3f || (dx * fx + dz * fz) > 0.7f * d_pos));
    }
    if (hit) {
      struct swat3_vec3 pos_eye = { pos.x, pos.y + 44.0f, pos.z };
      struct swat3_vec3 door_eye = { door_pt.x, door_pt.y + 44.0f, door_pt.z };
      if (!swat3_sim_segment_blocked_by_wall(sim, pos, door_pt) &&
          ai_door_los(sim, pos_eye, door_eye, (int)di)) {
        if (fabsf(ud->target_deg) < req)
          ai_set_door_open_target(ud);
        busy = 1;
      }
    }
  }
  return busy;
}

static int ai_nearest_doorway_pos(const struct swat3_sim *sim, struct swat3_vec3 pos,
                                  float max_dist, struct swat3_vec3 *out_mid)
{
  float best_d = max_dist;
  int found = 0;
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, d);
    if (fabsf(dmid.y - pos.y) > 72.f)
      continue;
    float dm = dist_xz(pos, dmid);
    if (dm > 12.0f && dm < best_d) {
      best_d = dm;
      if (out_mid)
        *out_mid = dmid;
      found = 1;
    }
  }
  return found;
}

static int ai_count_covering_swat(const struct swat3_sim *sim, struct swat3_vec3 pos,
                                  float max_dist)
{
  int covering = 0;
  struct swat3_vec3 n_eye = { pos.x, pos.y + 52.0f, pos.z };
  if (sim->player.health > 0 && fabsf(sim->player.pos.y - pos.y) <= 72.0f &&
      dist_xz(sim->player.pos, pos) <= max_dist) {
    struct swat3_vec3 p_eye = {
      sim->player.pos.x,
      sim->player.pos.y + (sim->player.crouched ? 38.0f : 58.0f),
      sim->player.pos.z
    };
    if (ai_door_los(sim, p_eye, n_eye, -1))
      covering++;
  }
  for (size_t k = 0; k < sim->nnpcs && covering < 5; k++) {
    const struct swat3_npc *o = &sim->npcs[k];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED || o->health <= 0 ||
        fabsf(o->pos.y - pos.y) > 72.0f || dist_xz(o->pos, pos) > max_dist)
      continue;
    if (ai_door_los(sim, swat3_sim_officer_eye(o), n_eye, -1))
      covering++;
  }
  return covering;
}

static uint8_t ai_portal_alert_kind(const struct swat3_sa_hearing *h)
{
  if (!h || h->hops <= 0)
    return 0u;
  if (h->arrival_cell >= 0 && h->arrival_cell < SWAT3_SA_MAX_CELLS)
    return (uint8_t)(3u + h->arrival_cell);
  return 1u;
}

static int ai_alert_target_cell(uint8_t kind)
{
  if (kind < 3u)
    return -1;
  unsigned off = (unsigned)(kind - 3u);
  if (off < SWAT3_SA_MAX_CELLS)
    return (int)off;
  if (off < 2u * SWAT3_SA_MAX_CELLS)
    return (int)(off - SWAT3_SA_MAX_CELLS);
  return -1;
}

static int ai_alert_is_rerouted(uint8_t kind)
{
  return kind >= (uint8_t)(3u + SWAT3_SA_MAX_CELLS) &&
         kind < (uint8_t)(3u + 2u * SWAT3_SA_MAX_CELLS);
}

static int ai_set_sound_alert(struct swat3_sim *sim, size_t npc_idx,
                              struct swat3_vec3 npc_pos, struct swat3_vec3 alert_pos,
                              uint8_t new_kind);

static void notify_event(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                         struct swat3_vec3 pos, swat3_weapon_id weapon,
                         const char *cue, float db_offset, int source_flashlight_on)
{
  if (!sim)
    return;
  swat3_sim_emit_sound(sim, kind, pos, weapon, cue);
  const int diff_on = swat3_sim_difficulty_active(sim);
  const int diff = swat3_sim_get_difficulty(sim);
  const float warn_scale = (diff_on && sim->ballistics.cfg.warning_strength > 0.f)
                         ? (sim->ballistics.cfg.warning_strength / 10.0f) : 1.0f;
  const float diff_drop_mul = !diff_on ? 1.0f
                            : (diff == 0) ? 1.45f : (diff == 1) ? 1.0f : (diff == 2) ? 0.72f : 0.58f;
  const float thresh = ai_surrender_threshold(sim, 0);
  const int swat4_active = (sim->swat4.flags & SWAT4_SIM_ACTIVE) != 0u;

  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER ||
        n->state == SWAT3_NPC_CUFFED || n->state == SWAT3_NPC_INCAPACITATED)
      continue;
    const int swat4_suspect = swat4_active && n->role == SWAT3_ROLE_SUSPECT && !n->friendly;
    const float surrender_thresh = thresh;

    struct swat3_sa_hearing h;
    swat3_sa_propagate_adjusted(&sim->sa, kind, pos, n->pos, 0, db_offset, &h);
    if (!h.heard)
      continue;

    int preserved_route = 0;
    if (n->role == SWAT3_ROLE_SUSPECT && !n->friendly && i < SWAT3_MAX_NPCS &&
        kind != SWAT3_SA_FOOTSTEP_STEALTH && kind != SWAT3_SA_RADIO &&
        n->state != SWAT3_NPC_ENGAGING && !(n->ai_flags & SWAT3_AI_FLAG_HAD_LOS) &&
        (h.hops > 0 || h.lowpass_cutoff > 0.2f)) {
      int updated = ai_set_sound_alert(sim, i, n->pos, h.arrival_pos, ai_portal_alert_kind(&h));
      preserved_route = !updated;
    }
    /* SA-P07: h.arrival_dir points from listener toward portal/source */
    if (!preserved_route && !(n->ai_flags & SWAT3_AI_FLAG_HAD_LOS) &&
        fabsf(h.arrival_dir.x) + fabsf(h.arrival_dir.z) > 0.01f)
      n->yaw_rad = direction_angle(h.arrival_dir.z, h.arrival_dir.x);

    if (kind == SWAT3_SA_FLASHBANG || kind == SWAT3_SA_BREACH_C2) {
      /* Acoustic concussive report alerts contacts; actual flash stun/surrender
       * requires 3D range & LOS in swat3_items_detonate_flashbang / detonate_c2. */
      if (n->state == SWAT3_NPC_IDLE || n->state == SWAT3_NPC_PATROL)
        n->state = SWAT3_NPC_ALERTED;
      if (diff_on && swat3_role_is_noncombatant(n->role) && n->state != SWAT3_NPC_SURRENDERING) {
        n->ai_mode = (n->spawn_flags & 32u) ? (uint8_t)SWAT3_AI_MODE_HIDING : (uint8_t)SWAT3_AI_MODE_FLEEING;
        if (n->ai_mode == SWAT3_AI_MODE_HIDING) n->crouched = 1u;
        swat3_sim_emit_npc_voice(sim, n,
                                 (n->ai_mode == SWAT3_AI_MODE_HIDING) ? SWAT3_VO_HIDE : SWAT3_VO_FLEE);
      }
      continue;
    } else if (kind == SWAT3_SA_SHOUT) {
      if (n->ai_mode == SWAT3_AI_MODE_HIDING && dist_xz(pos, n->pos) <= 260.0f) {
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        n->crouched = 0u;
      }
      if (swat3_role_is_noncombatant(n->role) || n->friendly) {
        if (diff_on && diff >= 2 && swat3_role_is_noncombatant(n->role) &&
            n->stun_sec <= 0.0f && n->morale > 0.20f) {
          n->morale -= 0.25f;
          if (n->morale < 0.0f) n->morale = 0.0f;
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
          n->crouched = 0u;
          if (n->morale > 0.05f) {
            swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_NON_COMPLIANT);
            continue;
          }
        }
        n->morale = 0.0f;
        ai_enter_surrender(sim, n, 0, NULL);
        continue;
      }
      int ci = n->char_id[0] ? swat3_roster_find_char(&sim->roster, n->char_id) : -1;
      const struct swat3_char_def *cd = (ci >= 0) ? &sim->roster.chars[ci] : NULL;
      float drop = 0.32f;
      int covering = ai_count_covering_swat(sim, n->pos, 300.0f);
      int close_warn = (dist_xz(pos, n->pos) < 180.0f);
      if (covering >= 2) {
        int extra = covering - 1;
        if (extra > 3) extra = 3;
        drop += (close_warn ? 0.02f : 0.08f) * (float)extra;
      }
      if ((i < SWAT3_MAX_NPCS && sim->npc_reload_ticks[i] > 0u) || n->health < 65)
        drop += 0.10f;
      if (n->stun_sec > 0.0f)
        drop += 0.35f;
      if (close_warn)
        drop += 0.20f;
      if (source_flashlight_on)
        drop += 0.10f;
      drop *= warn_scale * diff_drop_mul;
      if (n->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER)
        drop *= 0.65f;
      if (diff_on && cd) {
        int agg_mod = (diff == 0) ? sim->ballistics.cfg.easy_suspect_agg_mod
                    : (diff >= 2) ? sim->ballistics.cfg.hard_suspect_agg_mod : 0;
        int ag_i = (int)cd->aggression + agg_mod;
        if (ag_i < 0) ag_i = 0; else if (ag_i > 10) ag_i = 10;
        float trait_mul = 1.15f - 0.035f * (float)ag_i;
        drop *= trait_mul;
      }
      n->morale -= drop;
      if (n->morale < 0.0f)
        n->morale = 0.0f;
      if (n->morale <= surrender_thresh && n->state != SWAT3_NPC_SURRENDERING) {
        ai_enter_surrender(sim, n, 1, cd);
        swat3_sim_push_radio(sim, "Element: Suspect dropping weapon - hands up!");
      } else {
        if (n->state == SWAT3_NPC_IDLE || n->state == SWAT3_NPC_PATROL)
          n->state = SWAT3_NPC_ALERTED;
        swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_NON_COMPLIANT);
      }
      continue;
    } else if (kind == SWAT3_SA_GUNSHOT_UNSUPPRESSED ||
               kind == SWAT3_SA_GUNSHOT_SUPPRESSED ||
               kind == SWAT3_SA_FOOTSTEP_RUN ||
               (kind == SWAT3_SA_FOOTSTEP_STEALTH && dist_xz(pos, n->pos) <= 170.0f) ||
               kind == SWAT3_SA_DOOR) {
      if (n->state == SWAT3_NPC_IDLE || n->state == SWAT3_NPC_PATROL)
        n->state = SWAT3_NPC_ALERTED;
      if (diff_on && kind == SWAT3_SA_GUNSHOT_UNSUPPRESSED &&
          swat3_role_is_noncombatant(n->role) && n->ai_mode == SWAT3_AI_MODE_NORMAL &&
          n->state != SWAT3_NPC_SURRENDERING && dist_xz(pos, n->pos) <= 360.0f) {
        n->ai_mode = (n->spawn_flags & 32u) ? (uint8_t)SWAT3_AI_MODE_HIDING : (uint8_t)SWAT3_AI_MODE_FLEEING;
        if (n->ai_mode == SWAT3_AI_MODE_HIDING) n->crouched = 1u;
        swat3_sim_emit_npc_voice(sim, n,
                                 (n->ai_mode == SWAT3_AI_MODE_HIDING) ? SWAT3_VO_HIDE : SWAT3_VO_FLEE);
      }
    }

    if (n->morale < 0.0f)
      n->morale = 0.0f;
    if (n->morale <= surrender_thresh && n->state != SWAT3_NPC_SURRENDERING) {
      ai_enter_surrender(sim, n, swat4_suspect, NULL);
      swat3_sim_push_radio(sim, "Element: Suspect dropping weapon - hands up!");
    }
  }
}

void swat3_ai_notify_event(struct swat3_sim *sim, enum swat3_sa_event_kind kind,
                           struct swat3_vec3 pos)
{
  if (kind == SWAT3_SA_DOOR || kind == SWAT3_SA_BREACH_C2)
    g_items_doors_sig.sim = NULL;
  if (sim)
    notify_event(sim, kind, pos, sim->player.kit.active_wpn, NULL, 0.f, sim->player.flashlight_on);
}

static int officer_light_is_on(const struct swat3_sim *sim, const struct swat3_npc *officer)
{
  if (!officer->flashlight_on)
    return 0;
  const struct swat3_weapon *weapon = swat3_weapon_get(&sim->weapons, officer->kit.active_wpn);
  return weapon && weapon->flashlight;
}

void swat3_ai_notify_officer_shout(struct swat3_sim *sim, const struct swat3_npc *officer)
{
  int slot = -1;
  if (sim && officer && officer >= sim->npcs && officer < sim->npcs + sim->nnpcs)
    slot = swat3_sim_officer_slot_of_npc(sim, (size_t)(officer - sim->npcs));
  char cue[24] = "";
  if (slot >= 1 && slot <= 4)
    snprintf(cue, sizeof cue, "@SHOUT:%d", slot);
  notify_event(sim, SWAT3_SA_SHOUT, officer->pos, officer->kit.active_wpn,
               cue[0] ? cue : NULL, 0.f, officer_light_is_on(sim, officer));
}

void swat3_ai_notify_gunshot(struct swat3_sim *sim, const struct swat3_kit *kit,
                             struct swat3_vec3 pos)
{
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, kit->active_wpn);
  if (gun && gun->sound_mul > 0.f) {
    enum swat3_sa_event_kind kind = gun->suppressed ? SWAT3_SA_GUNSHOT_SUPPRESSED
                                                  : SWAT3_SA_GUNSHOT_UNSUPPRESSED;
    notify_event(sim, kind, pos, kit->active_wpn, gun->shot[kit->ammo_slot],
                 20.f * log10f(gun->sound_mul), 0);
  }
}

static void emit_ai_gunshot(struct swat3_sim *sim, swat3_weapon_id weapon, struct swat3_vec3 pos)
{
  const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, weapon);
  if (gun && gun->sound_mul > 0.f)
    swat3_sim_emit_sound(sim, gun->suppressed ? SWAT3_SA_GUNSHOT_SUPPRESSED :
                         SWAT3_SA_GUNSHOT_UNSUPPRESSED, pos, weapon, gun->shot[0]);
}

/* A waypoint can be joined directly from the same deck or a nearby stair tread. */
static float route_approach(const struct swat3_sim *sim, struct swat3_vec3 from,
                            struct swat3_vec3 to)
{
  const float dy = to.y - from.y;
  if (fabsf(dy) > 40.f)
    return INFINITY;
  const struct swat3_vec3 seg_a = from, seg_b = to;
  const float horizontal = dist_xz(from, to);
  if (fabsf(dy) <= 12.f) {
    struct swat3_vec3 hip_a = { from.x, from.y + 24.f, from.z };
    struct swat3_vec3 hip_b = { to.x, to.y + 24.f, to.z };
    if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, hip_a, hip_b))
      return INFINITY;
  }
  from.y += 34.f;
  to.y += 34.f;
  if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, from, to))
    return INFINITY;
  if (swat3_sim_segment_blocked_by_wall(sim, seg_a, seg_b))
    return INFINITY;
  if (horizontal > .01f) {
    /* Narrow body whisker near doors/portals so officers glide through jambs cleanly. */
    float whisker = 13.f;
    for (int pi = 0; pi < sim->sa.nportals; pi++) {
      if (dist_xz(from, sim->sa.portals[pi].pos) <= 52.f ||
          dist_xz(to, sim->sa.portals[pi].pos) <= 52.f) {
        whisker = 8.f;
        break;
      }
    }
    const float side_x = whisker * (from.z - to.z) / horizontal;
    const float side_z = whisker * (to.x - from.x) / horizontal;
    for (int side = -1; side <= 1; side += 2) {
      const struct swat3_vec3 a = {from.x + side * side_x, from.y, from.z + side * side_z};
      const struct swat3_vec3 b = {to.x + side * side_x, to.y, to.z + side * side_z};
      if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, a, b))
        return INFINITY;
    }
  }
  return hypotf(horizontal, dy);
}

static struct swat3_vec3 sa_portal_floor_pos(const struct swat3_sim *sim,
                                             const struct swat3_sa_portal *p,
                                             float ref_y)
{
  if (p->door_idx >= 0 && (size_t)p->door_idx < sim->ndoors)
    return swat3_door_midpoint(sim, &sim->doors[p->door_idx]);
  float fy = p->pos.y;
  int has_floor = 0;
  if (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys)) {
    static _Thread_local struct {
      uint64_t generation;
      const void *polys, *portals;
      int nportals, valid;
      struct { uint8_t probed, has_floor; float fy; } entries[SWAT3_SA_MAX_PORTALS];
    } cache;
    uintptr_t addr = (uintptr_t)(const void *)p;
    uintptr_t base = (uintptr_t)(const void *)sim->sa.portals;
    if (sim->sa.nportals >= 0 && sim->sa.nportals <= SWAT3_SA_MAX_PORTALS &&
        addr >= base && addr - base < (size_t)sim->sa.nportals * sizeof *p &&
        (addr - base) % sizeof *p == 0) {
      if (!cache.valid || cache.generation != sim->scene_generation ||
          cache.polys != sim->scn.polys || cache.portals != sim->sa.portals ||
          cache.nportals != sim->sa.nportals) {
        memset(&cache, 0, sizeof cache);
        cache.generation = sim->scene_generation;
        cache.polys = sim->scn.polys;
        cache.portals = sim->sa.portals;
        cache.nportals = sim->sa.nportals;
        cache.valid = 1;
      }
      size_t pi = (addr - base) / sizeof *p;
      if (!cache.entries[pi].probed) {
        cache.entries[pi].fy = fy;
        cache.entries[pi].has_floor = !!swat3_sim_find_floor_y(
            sim, p->pos.x, p->pos.y + 16.f, p->pos.z, &cache.entries[pi].fy);
        cache.entries[pi].probed = 1;
      }
      has_floor = cache.entries[pi].has_floor;
      fy = cache.entries[pi].fy;
    } else {
      has_floor = swat3_sim_find_floor_y(sim, p->pos.x, p->pos.y + 16.f, p->pos.z, &fy);
    }
  }
  if (has_floor && fabsf(fy - p->pos.y) <= 72.f)
    return (struct swat3_vec3){ p->pos.x, fy, p->pos.z };
  if (fabsf(p->pos.y - ref_y) <= 72.f)
    return (struct swat3_vec3){ p->pos.x, ref_y, p->pos.z };
  return p->pos;
}

static int ai_pos_in_cell_box(const struct swat3_sa_cell *c, struct swat3_vec3 pos)
{
  if (!c)
    return 0;
  if (c->bmax.x < c->bmin.x)
    return 1;
  return pos.x >= c->bmin.x && pos.x <= c->bmax.x &&
         pos.z >= c->bmin.z && pos.z <= c->bmax.z &&
         (pos.y + 38.0f) >= c->bmin.y && (pos.y + 38.0f) <= c->bmax.y;
}

static int ai_perception_cell_qc(const struct swat3_sim *sim,
                                 struct swat3_vec3 q, int *qc_cache)
{
  if (qc_cache && *qc_cache != -2)
    return *qc_cache;
  int qc = swat3_sa_perception_cell_at(&sim->sa,
    (struct swat3_vec3){ q.x, q.y + 38.0f, q.z });
  if (qc_cache)
    *qc_cache = qc;
  return qc;
}

static int ai_point_in_allowed_cell_qc(const struct swat3_sim *sim,
                                      struct swat3_vec3 q,
                                      const struct swat3_sa_cell *c,
                                      const struct swat3_sa_cell *other,
                                      float xz_margin, int stair_bridge,
                                      int *qc_cache)
{
  if (!c)
    return 0;
  if (c->bmax.x >= c->bmin.x) {
    float y_lo = c->bmin.y, y_hi = c->bmax.y;
    if (stair_bridge && other && other != c && other->bmax.x >= other->bmin.x) {
      y_lo = fminf(c->bmin.y, other->bmin.y);
      y_hi = fmaxf(c->bmax.y, other->bmax.y);
    }
    float qy = q.y + 38.0f;
    if (q.x < c->bmin.x - xz_margin || q.x > c->bmax.x + xz_margin ||
        q.z < c->bmin.z - xz_margin || q.z > c->bmax.z + xz_margin ||
        qy < y_lo || qy > y_hi)
      return 0;
  }
  if (sim && sim->sa.ncells > 1 &&
      c >= sim->sa.cells && c < sim->sa.cells + sim->sa.ncells) {
    int c_idx = (int)(c - sim->sa.cells);
    int other_idx = (other && other >= sim->sa.cells && other < sim->sa.cells + sim->sa.ncells)
                  ? (int)(other - sim->sa.cells) : -1;
    int qc = ai_perception_cell_qc(sim, q, qc_cache);
    if (qc >= 0 && qc < sim->sa.ncells && qc != c_idx) {
      if (xz_margin == 0.0f) {
        if (!stair_bridge || qc != other_idx)
          return 0;
        if ((sim->sa.scene && sim->sa.floor_grid_valid) ||
            ai_pos_in_cell_box(other, q) ||
            (q.y + 38.0f >= c->bmin.y && q.y + 38.0f <= c->bmax.y))
          return 0;
      } else if (!ai_pos_in_cell_box(c, q) &&
                 ai_pos_in_cell_box(&sim->sa.cells[qc], q)) {
        return 0;
      }
    }
  }
  return 1;
}

static int ai_point_in_allowed_cell(const struct swat3_sim *sim,
                                    struct swat3_vec3 q,
                                    const struct swat3_sa_cell *c,
                                    const struct swat3_sa_cell *other,
                                    float xz_margin, int stair_bridge)
{
  int qc = -2;
  return ai_point_in_allowed_cell_qc(sim, q, c, other, xz_margin, stair_bridge, &qc);
}

static float ai_xz_dist_to_cell(const struct swat3_sa_cell *c, struct swat3_vec3 q)
{
  if (!c)
    return INFINITY;
  if (c->bmax.x < c->bmin.x)
    return 0.0f;
  float dx = 0.0f, dz = 0.0f;
  if (q.x < c->bmin.x) dx = c->bmin.x - q.x;
  else if (q.x > c->bmax.x) dx = q.x - c->bmax.x;
  if (q.z < c->bmin.z) dz = c->bmin.z - q.z;
  else if (q.z > c->bmax.z) dz = q.z - c->bmax.z;
  return hypotf(dx, dz);
}

static float ai_xz_dist_to_cells(struct swat3_vec3 q,
                                 const struct swat3_sa_cell *c1,
                                 const struct swat3_sa_cell *c2)
{
  float d = ai_xz_dist_to_cell(c1, q);
  if (c2) {
    float d2 = ai_xz_dist_to_cell(c2, q);
    if (d2 < d)
      d = d2;
  }
  return d;
}

static int ai_point_in_forbidden_cell_qc(const struct swat3_sim *sim,
                                        struct swat3_vec3 q,
                                        const struct swat3_sa_cell *cell,
                                        const struct swat3_sa_cell *cell2,
                                        int *qc_cache)
{
  if (!sim || sim->sa.ncells <= 1)
    return 0;
  int c1 = (cell && cell >= sim->sa.cells && cell < sim->sa.cells + sim->sa.ncells)
         ? (int)(cell - sim->sa.cells) : -1;
  int c2 = (cell2 && cell2 >= sim->sa.cells && cell2 < sim->sa.cells + sim->sa.ncells)
         ? (int)(cell2 - sim->sa.cells) : -1;
  if (sim->sa.scene && sim->sa.floor_grid_valid) {
    int qc = ai_perception_cell_qc(sim, q, qc_cache);
    if (qc >= 0 && qc < sim->sa.ncells && qc != c1 && qc != c2)
      return 1;
  }
  int in_allowed_box = (cell && ai_pos_in_cell_box(cell, q)) ||
                       (cell2 && ai_pos_in_cell_box(cell2, q));
  if (in_allowed_box)
    return 0;
  for (int o = 0; o < sim->sa.ncells; o++) {
    if (o == c1 || o == c2)
      continue;
    const struct swat3_sa_cell *oc = &sim->sa.cells[o];
    if (oc->bmax.x < oc->bmin.x)
      continue;
    if (ai_pos_in_cell_box(oc, q))
      return 1;
  }
  return 0;
}

static inline int ai_point_in_forbidden_cell(const struct swat3_sim *sim,
                                             struct swat3_vec3 q,
                                             const struct swat3_sa_cell *cell,
                                             const struct swat3_sa_cell *cell2)
{
  int qc = -2;
  return ai_point_in_forbidden_cell_qc(sim, q, cell, cell2, &qc);
}

static int ai_portal_adj_cell_at(const struct swat3_sim *sim, struct swat3_vec3 q, int c1)
{
  if (!sim || c1 < 0 || c1 >= sim->sa.ncells)
    return -1;
  int qc = swat3_sa_perception_cell_at(&sim->sa,
    (struct swat3_vec3){ q.x, q.y + 38.0f, q.z });
  if (qc < 0 || qc >= sim->sa.ncells || qc == c1)
    return -1;
  for (int pi = 0; pi < sim->sa.nportals; pi++) {
    const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
    if (!((pr->cell_a == c1 && pr->cell_b == qc) ||
          (pr->cell_b == c1 && pr->cell_a == qc)))
      continue;
    if (dist_xz(q, pr->pos) <= 1.5f && fabsf(q.y - pr->pos.y) <= 168.0f)
      return qc;
  }
  return -1;
}

static int ai_seg_in_cells(const struct swat3_sim *sim,
                           struct swat3_vec3 a, struct swat3_vec3 b,
                           const struct swat3_sa_cell *cell,
                           const struct swat3_sa_cell *cell2)
{
  if (!cell && !cell2)
    return 1;
  float dist = dist_xz(a, b);
  if (!isfinite(dist) || dist > 8192.0f)
    return 0;
  float da = ai_xz_dist_to_cells(a, cell, cell2);
  float db = ai_xz_dist_to_cells(b, cell, cell2);
  if (da > 72.0f || db > 72.0f)
    return 0;
  int steps = (dist > 16.0f) ? (int)ceilf(dist / 16.0f) : 2;
  const int check_geom = (sim && sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys));
  float cur_y = a.y;
  if (check_geom) {
    float fy = a.y;
    if (swat3_sim_find_floor_y(sim, a.x, a.y, a.z, &fy) && fabsf(fy - a.y) <= 15.0f)
      cur_y = fy;
  }
  int can_stair_bridge = 0;
  if (cell && cell2 && cell != cell2 &&
      cell->bmax.x >= cell->bmin.x && cell2->bmax.x >= cell2->bmin.x) {
    float ay38 = cur_y + 38.0f;
    float by38 = b.y + 38.0f;
    int a_in_1 = (ay38 >= cell->bmin.y && ay38 <= cell->bmax.y);
    int a_in_2 = (ay38 >= cell2->bmin.y && ay38 <= cell2->bmax.y);
    int b_in_1 = (by38 >= cell->bmin.y && by38 <= cell->bmax.y);
    int b_in_2 = (by38 >= cell2->bmin.y && by38 <= cell2->bmax.y);
    if ((a_in_1 && b_in_2 && !b_in_1) || (a_in_2 && b_in_1 && !b_in_2))
      can_stair_bridge = 1;
  }
  float min_y = fminf(fminf(a.y, b.y), cur_y);
  float max_y = fmaxf(fmaxf(a.y, b.y), cur_y);
  struct swat3_vec3 prev_q = { a.x, cur_y, a.z };
  int prev_qc = -2;
  int state = 0;
  int prev_in_mask = 0;
  int exited_mask = 0;
  int saw_inside = 0;
  float prev_prefix_d = da;
  int c1_idx = (sim && cell && cell >= sim->sa.cells && cell < sim->sa.cells + sim->sa.ncells)
             ? (int)(cell - sim->sa.cells) : -1;
  int b_portal_adj_c = (!cell2 && c1_idx >= 0) ? ai_portal_adj_cell_at(sim, b, c1_idx) : -1;
  const struct swat3_sa_cell *b_portal_cell =
    (b_portal_adj_c >= 0) ? &sim->sa.cells[b_portal_adj_c] : NULL;
  int cand_cells[SWAT3_SA_MAX_CELLS];
  int ncand = 0;
  if (sim && sim->sa.ncells > 1) {
    /* Floor following can move vertically on every step, not just once. */
    float y_margin = 40.0f * (float)steps;
    float x_margin = 1e-5f * (fabsf(a.x) + fabsf(b.x) + 1.0f);
    float z_margin = 1e-5f * (fabsf(a.z) + fabsf(b.z) + 1.0f);
    float full_x0 = fminf(a.x, b.x) - x_margin;
    float full_x1 = fmaxf(a.x, b.x) + x_margin;
    float full_z0 = fminf(a.z, b.z) - z_margin;
    float full_z1 = fmaxf(a.z, b.z) + z_margin;
    float full_y0 = min_y - y_margin + 38.0f;
    float full_y1 = max_y + y_margin + 38.0f;
    for (int o = 0; o < sim->sa.ncells; o++) {
      const struct swat3_sa_cell *oc = &sim->sa.cells[o];
      if (oc == cell || oc == cell2 || oc->bmax.x < oc->bmin.x ||
          full_x1 < oc->bmin.x || full_x0 > oc->bmax.x ||
          full_y1 < oc->bmin.y || full_y0 > oc->bmax.y ||
          full_z1 < oc->bmin.z || full_z0 > oc->bmax.z)
        continue;
      cand_cells[ncand++] = o;
    }
  }
  for (int k = 0; k <= steps; k++) {
    float t = (float)k / (float)steps;
    float qx = a.x + (b.x - a.x) * t;
    float qz = a.z + (b.z - a.z) * t;
    float qy = cur_y;
    if (k > 0) {
      qy = a.y + (b.y - a.y) * t;
      if (check_geom) {
        float fy = cur_y;
        if (swat3_sim_find_floor_y(sim, qx, cur_y, qz, &fy) &&
            (cur_y - fy) <= 36.0f && (fy - cur_y) <= 15.0f)
          qy = fy;
      }
      cur_y = qy;
      if (qy < min_y)
        min_y = qy;
      if (qy > max_y)
        max_y = qy;
    }
    struct swat3_vec3 q = { qx, qy, qz };
    int qc = -2;
    int sb = (can_stair_bridge && k > 0 && k < steps) ? 1 : 0;
    int in1 = ai_point_in_allowed_cell_qc(sim, q, cell, cell2, 0.0f, sb, &qc);
    int in2 = (cell2 && cell2 != cell)
            ? ai_point_in_allowed_cell_qc(sim, q, cell2, cell, 0.0f, sb, &qc) : 0;
    int in_mask = (in1 ? 1 : 0) | (in2 ? 2 : 0);
    if (in_mask != 0) {
      if (state == 2 || (in_mask & ~exited_mask) == 0)
        return 0;
      exited_mask |= (prev_in_mask & ~in_mask);
      prev_in_mask = in_mask;
      state = 1;
      saw_inside = 1;
    } else {
      const struct swat3_sa_cell *chk_c2 = (k == steps && b_portal_cell) ? b_portal_cell : cell2;
      if (ai_point_in_forbidden_cell_qc(sim, q, cell, chk_c2, &qc))
        return 0;
      float d_cur = ai_xz_dist_to_cells(q, cell, cell2);
      if (state == 0) {
        if (d_cur > prev_prefix_d + 0.5f || d_cur > fmaxf(4.0f, da) + 0.5f)
          return 0;
        prev_prefix_d = d_cur;
      } else {
        exited_mask |= prev_in_mask;
        prev_in_mask = 0;
        int in_bridge = (state != 2) && cell2 && cell2 != cell && exited_mask != 3 &&
                        d_cur <= 4.5f &&
                        ai_xz_dist_to_cell(cell, q) <= 8.5f &&
                        ai_xz_dist_to_cell(cell2, q) <= 8.5f;
        if (in_bridge) {
          state = 3;
        } else {
          state = 2;
          if (d_cur > fmaxf(4.0f, db) + 0.5f)
            return 0;
        }
      }
    }
    if (k > 0 && sim && sim->sa.ncells > 1) {
      float dx = q.x - prev_q.x, dy = q.y - prev_q.y, dz = q.z - prev_q.z;
      float seg_x0 = fminf(prev_q.x, q.x), seg_x1 = fmaxf(prev_q.x, q.x);
      float seg_y0 = fminf(prev_q.y, q.y) + 38.0f, seg_y1 = fmaxf(prev_q.y, q.y) + 38.0f;
      float seg_z0 = fminf(prev_q.z, q.z), seg_z1 = fmaxf(prev_q.z, q.z);
      for (int ci = 0; ci < ncand; ci++) {
        const struct swat3_sa_cell *oc = &sim->sa.cells[cand_cells[ci]];
        if (seg_x1 < oc->bmin.x || seg_x0 > oc->bmax.x ||
            seg_y1 < oc->bmin.y || seg_y0 > oc->bmax.y ||
            seg_z1 < oc->bmin.z || seg_z0 > oc->bmax.z)
          continue;
        float t_lo = 0.0f, t_hi = 1.0f;
        const float mins[3] = { oc->bmin.x, oc->bmin.y, oc->bmin.z };
        const float maxs[3] = { oc->bmax.x, oc->bmax.y, oc->bmax.z };
        const float org[3] = { prev_q.x, prev_q.y + 38.0f, prev_q.z };
        const float dir[3] = { dx, dy, dz };
        int hit = 1;
        for (int axis = 0; axis < 3; axis++) {
          if (fabsf(dir[axis]) <= 1e-6f) {
            if (org[axis] < mins[axis] || org[axis] > maxs[axis]) {
              hit = 0;
              break;
            }
          } else {
            float inv = 1.0f / dir[axis];
            float t0 = (mins[axis] - org[axis]) * inv;
            float t1 = (maxs[axis] - org[axis]) * inv;
            if (t0 > t1) {
              float tmp = t0;
              t0 = t1;
              t1 = tmp;
            }
            if (t0 > t_lo)
              t_lo = t0;
            if (t1 < t_hi)
              t_hi = t1;
            if (t_lo > t_hi) {
              hit = 0;
              break;
            }
          }
        }
        if (!hit)
          continue;
        const float ts[3] = { t_lo, 0.5f * (t_lo + t_hi), t_hi };
        for (int s = 0; s < 3; s++) {
          if (s > 0 && ts[s] == ts[s - 1])
            continue;
          struct swat3_vec3 qs = {
            prev_q.x + dx * ts[s],
            prev_q.y + dy * ts[s],
            prev_q.z + dz * ts[s]
          };
          const struct swat3_sa_cell *sweep_c2 = (k == steps && b_portal_cell && oc == b_portal_cell) ? b_portal_cell : cell2;
          int qsc = (ts[s] == 0.0f) ? prev_qc : ((ts[s] == 1.0f) ? qc : -2);
          int in_strict = ai_point_in_allowed_cell_qc(sim, qs, cell, sweep_c2, 0.0f, can_stair_bridge, &qsc) ||
                          (cell2 && ai_point_in_allowed_cell_qc(sim, qs, cell2, cell, 0.0f, can_stair_bridge, &qsc));
          if (ai_point_in_forbidden_cell_qc(sim, qs, cell, sweep_c2, &qsc) ||
              (!in_strict &&
               ai_xz_dist_to_cells(qs, cell, cell2) > fmaxf(4.0f, fmaxf(da, db)) + 0.5f))
            return 0;
        }
      }
    }
    prev_q = q;
    prev_qc = qc;
  }
  if (!saw_inside) {
    if (da > 4.0f || db > 4.0f)
      return 0;
    struct swat3_vec3 mid = {
      0.5f * (a.x + b.x), 0.5f * (min_y + max_y), 0.5f * (a.z + b.z)
    };
    if (check_geom) {
      float mfy = mid.y;
      if (swat3_sim_find_floor_y(sim, mid.x, max_y + 15.0f, mid.z, &mfy) &&
          mfy >= min_y - 36.0f && mfy <= max_y + 15.0f)
        mid.y = mfy;
    }
    int aqc = -2, mqc = -2, bqc = -2;
    if ((!ai_point_in_allowed_cell_qc(sim, a, cell, cell2, 4.0f, 0, &aqc) &&
         !(cell2 && ai_point_in_allowed_cell_qc(sim, a, cell2, cell, 4.0f, 0, &aqc))) ||
        (!ai_point_in_allowed_cell_qc(sim, mid, cell, cell2, 4.0f, can_stair_bridge, &mqc) &&
         !(cell2 && ai_point_in_allowed_cell_qc(sim, mid, cell2, cell, 4.0f, can_stair_bridge, &mqc))) ||
        (!ai_point_in_allowed_cell_qc(sim, b, cell, cell2, 4.0f, 0, &bqc) &&
         !(cell2 && ai_point_in_allowed_cell_qc(sim, b, cell2, cell, 4.0f, 0, &bqc)) &&
         !(b_portal_cell && ai_point_in_allowed_cell_qc(sim, b, b_portal_cell, cell, 4.0f, 0, &bqc))))
      return 0;
  }
  return 1;
}

static int ai_seg_walkable_step(const struct swat3_sim *sim,
                                struct swat3_vec3 a, struct swat3_vec3 b,
                                const struct swat3_sa_cell *cell,
                                const struct swat3_sa_cell *cell2,
                                float *out_dist)
{
  if (fabsf(b.y - a.y) > 168.0f)
    return 0;
  if (ai_crosses_blocked_door(sim, a, b))
    return 0;
  float d_xz = dist_xz(a, b);
  if (cell || cell2) {
    if (!isfinite(d_xz) || d_xz > 8192.0f ||
        ai_xz_dist_to_cells(a, cell, cell2) > 72.0f ||
        ai_xz_dist_to_cells(b, cell, cell2) > 72.0f)
      return 0;
  }
  float d = hypotf(d_xz, b.y - a.y);
  if (!(sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys))) {
    if (!ai_seg_in_cells(sim, a, b, cell, cell2))
      return 0;
    if (out_dist)
      *out_dist = d;
    return 1;
  }
  if (!swat3_sim_segment_blocked_by_wall(sim, a, b) &&
      swat3_sim_segment_has_floor(sim, a, b, 36.0f) &&
      ai_seg_in_cells(sim, a, b, cell, cell2)) {
    if (out_dist)
      *out_dist = d;
    return 1;
  }
  return 0;
}

static int ai_cell_detour_waypoint_bounded(const struct swat3_sim *sim,
                                           struct swat3_vec3 from, struct swat3_vec3 to,
                                           const struct swat3_sa_cell *cell,
                                           const struct swat3_sa_cell *cell2,
                                           struct swat3_vec3 *out_wp, float *out_dist,
                                           float max_d)
{
  const int check_geom = (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys));
  float gdx = to.x - from.x, gdz = to.z - from.z;
  float gd = hypotf(gdx, gdz);
  struct swat3_vec3 cands[10];
  int ncands = 0;
  float ref_y = fmaxf(from.y, to.y);
  if (cell)
    cands[ncands++] = (struct swat3_vec3){ cell->center.x, ref_y, cell->center.z };
  if (cell2 && cell2 != cell)
    cands[ncands++] = (struct swat3_vec3){ cell2->center.x, ref_y, cell2->center.z };
  if (gd > 24.0f) {
    float ux = gdx / gd, uz = gdz / gd;
    float px = -uz, pz = ux;
    float mid_x = 0.5f * (from.x + to.x), mid_z = 0.5f * (from.z + to.z);
    cands[ncands++] = (struct swat3_vec3){ mid_x + px * 48.f, ref_y, mid_z + pz * 48.f };
    cands[ncands++] = (struct swat3_vec3){ mid_x - px * 48.f, ref_y, mid_z - pz * 48.f };
    cands[ncands++] = (struct swat3_vec3){ mid_x + px * 96.f, ref_y, mid_z + pz * 96.f };
    cands[ncands++] = (struct swat3_vec3){ mid_x - px * 96.f, ref_y, mid_z - pz * 96.f };
    cands[ncands++] = (struct swat3_vec3){ mid_x + px * 148.f, ref_y, mid_z + pz * 148.f };
    cands[ncands++] = (struct swat3_vec3){ mid_x - px * 148.f, ref_y, mid_z - pz * 148.f };
    cands[ncands++] = (struct swat3_vec3){ from.x, ref_y, to.z };
    cands[ncands++] = (struct swat3_vec3){ to.x, ref_y, from.z };
  }

  float best_d = max_d;
  int found = 0;
  struct swat3_vec3 best_wp = to;
  for (int k = 0; k < ncands; k++) {
    struct swat3_vec3 p = cands[k];
    float dx1 = dist_xz(from, p), dx2 = dist_xz(p, to);
    if (dx1 <= 1.0f || dx2 <= 1.0f || dx1 + dx2 >= best_d)
      continue;
    if (check_geom) {
      float fy = p.y;
      if (!swat3_sim_find_floor_y(sim, p.x, ref_y + 16.f, p.z, &fy))
        continue;
      p.y = fy;
    } else {
      p.y = 0.5f * (from.y + to.y);
    }
    float d1_lb = hypotf(dx1, p.y - from.y);
    float d2_lb = hypotf(dx2, to.y - p.y);
    if (d1_lb + d2_lb >= best_d)
      continue;
    if ((cell || cell2) &&
        !ai_point_in_allowed_cell(sim, p, cell, cell2, 0.0f, 0) &&
        !(cell2 && ai_point_in_allowed_cell(sim, p, cell2, cell, 0.0f, 0)))
      continue;
    float d1 = 0.0f, d2 = 0.0f;
    if (!ai_seg_walkable_step(sim, from, p, cell, cell2, &d1))
      continue;
    if (d1 + d2_lb >= best_d)
      continue;
    if (ai_seg_walkable_step(sim, p, to, cell, cell2, &d2) &&
        d1 + d2 < best_d) {
      best_d = d1 + d2;
      best_wp = p;
      found = 1;
    }
  }
  if (found) {
    if (out_wp)
      *out_wp = best_wp;
    if (out_dist)
      *out_dist = best_d;
  }
  return found;
}

static int ai_cell_detour_waypoint(const struct swat3_sim *sim,
                                   struct swat3_vec3 from, struct swat3_vec3 to,
                                   const struct swat3_sa_cell *cell,
                                   const struct swat3_sa_cell *cell2,
                                   struct swat3_vec3 *out_wp, float *out_dist)
{
  return ai_cell_detour_waypoint_bounded(sim, from, to, cell, cell2, out_wp, out_dist, INFINITY);
}

static int ai_portal_cells_walkable(const struct swat3_sim *sim,
                                    struct swat3_vec3 a, struct swat3_vec3 b,
                                    const struct swat3_sa_cell *cell,
                                    const struct swat3_sa_cell *cell2,
                                    struct swat3_vec3 *out_wp,
                                    float *out_dist)
{
  struct portal_key {
    uint64_t generation, polys, npolys, door_sig;
    uint32_t coords[6];
    uintptr_t cell_idx, cell2_idx;
  } key = {0};
  struct portal_entry {
    struct portal_key key;
    int valid, result;
    struct swat3_vec3 wp;
    float dist;
  };
  static struct portal_entry cache[4096];
  key.generation = sim->scene_generation;
  key.polys = (uint64_t)(uintptr_t)sim->scn.polys;
  key.npolys = (uint64_t)sim->scn.npolys;
  memcpy(&key.coords[0], &a.x, sizeof(uint32_t));
  memcpy(&key.coords[1], &a.y, sizeof(uint32_t));
  memcpy(&key.coords[2], &a.z, sizeof(uint32_t));
  memcpy(&key.coords[3], &b.x, sizeof(uint32_t));
  memcpy(&key.coords[4], &b.y, sizeof(uint32_t));
  memcpy(&key.coords[5], &b.z, sizeof(uint32_t));
  key.cell_idx = cell ? (uintptr_t)cell - (uintptr_t)sim->sa.cells : UINTPTR_MAX;
  key.cell2_idx = cell2 ? (uintptr_t)cell2 - (uintptr_t)sim->sa.cells : UINTPTR_MAX;
  key.door_sig = ai_portal_walk_door_sig(sim, key.cell_idx, key.cell2_idx);
  uint64_t hash = UINT64_C(14695981039346656037);
  const unsigned char *bytes = (const unsigned char *)&key;
  for (size_t i = 0; i < sizeof(key); i++)
    hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
  struct portal_entry *entry = &cache[hash & 4095u];
  if (!entry->valid || memcmp(&entry->key, &key, sizeof(key)) != 0) {
    struct swat3_vec3 wp = b;
    float dist = 0.0f;
    int result = ai_seg_walkable_step(sim, a, b, cell, cell2, &dist);
    if (!result)
      result = ai_cell_detour_waypoint(sim, a, b, cell, cell2, &wp, &dist);
    entry->key = key;
    entry->result = result;
    entry->wp = wp;
    entry->dist = dist;
    entry->valid = 1;
  }
  if (out_wp) *out_wp = entry->wp;
  if (out_dist) *out_dist = entry->dist;
  return entry->result;
}

static int ai_portal_cell_walkable(const struct swat3_sim *sim,
                                   struct swat3_vec3 a, struct swat3_vec3 b,
                                   const struct swat3_sa_cell *cell,
                                   float *out_dist)
{
  return ai_portal_cells_walkable(sim, a, b, cell, NULL, NULL, out_dist);
}

static struct swat3_vec3 squad_move_goal_uncached(const struct swat3_sim *sim,
                                          struct swat3_vec3 from, struct swat3_vec3 goal,
                                          float *stop_radius)
{
  if (isfinite(route_approach(sim, from, goal)))
    return goal;

  const size_t count = sim->squad_waypoint_count;
  if (count >= 2) {
    const struct swat3_squad_waypoint *points = sim->squad_waypoints;
    struct goal_cache_entry {
      const struct swat3_sim *sim;
      const void *polys;
      uint64_t generation, door_sig;
      size_t count;
      struct swat3_vec3 goal, positions[SWAT3_MAX_SQUAD_WAYPOINTS];
      float costs[SWAT3_MAX_SQUAD_WAYPOINTS];
      int valid;
    };
    static struct goal_cache_entry cache[16];
    static _Thread_local unsigned next_cache;
    const uint64_t door_sig = ai_current_door_sig(sim);
    struct goal_cache_entry *cached = NULL;
    for (size_t k = 0; k < 16; k++) {
      struct goal_cache_entry *e = &cache[k];
      if (!e->valid || e->sim != sim || e->polys != sim->scn.polys ||
          e->generation != sim->scene_generation || e->door_sig != door_sig ||
          e->count != count || memcmp(&e->goal, &goal, sizeof goal) != 0)
        continue;
      size_t i = 0;
      for (; i < count; i++)
        if (memcmp(&e->positions[i], &points[i].pos, sizeof points[i].pos) != 0)
          break;
      if (i == count) { cached = e; break; }
    }
    if (!cached) {
      cached = &cache[next_cache++ & 15u];
      cached->sim = sim; cached->polys = sim->scn.polys;
      cached->generation = sim->scene_generation; cached->door_sig = door_sig;
      cached->count = count; cached->goal = goal;
      for (size_t i = 0; i < count; i++) {
        cached->positions[i] = points[i].pos;
        cached->costs[i] = route_approach(sim, goal, points[i].pos);
      }
      cached->valid = 1;
    }
    const float *goal_cost = cached->costs;

    size_t entry = 0, exit = 0;
    float best = INFINITY, approach = INFINITY;
    for (size_t i = 0; i < count; i++) {
      const float min_from_d = dist_xz(from, points[i].pos);
      if (min_from_d >= best)
        continue;
      const float cost = route_approach(sim, from, points[i].pos);
      if (!isfinite(cost))
        continue;
      for (size_t j = 0; j < count; j++) {
        const float total = cost + fabsf(points[i].distance - points[j].distance) + goal_cost[j];
        if (total < best) {
          best = total;
          approach = cost;
          entry = i;
          exit = j;
        }
      }
    }
    if (isfinite(best)) {
      if (approach < 6.f && entry != exit)
        entry = entry < exit ? entry + 1 : entry - 1;
      *stop_radius = .25f;
      return points[entry].pos;
    }
  }

  /* Route through Spatial Awareness cell/portal graph on real SWAT 3 & SWAT 4 maps. */
  if (sim->sa.ncells > 1 && sim->sa.nportals > 0) {
    int c_from = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){ from.x, from.y + 38.f, from.z });
    int c_goal = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){ goal.x, goal.y + 38.f, goal.z });
    int nc = sim->sa.ncells;
    if (nc > SWAT3_SA_MAX_CELLS) nc = SWAT3_SA_MAX_CELLS;
    if (c_from >= 0 && c_from < nc && c_goal >= 0 && c_goal < nc && c_from != c_goal) {
      static _Thread_local struct {
        uint64_t generation;
        const void *portals;
        int nportals, ncells, valid;
        int head[SWAT3_SA_MAX_CELLS];
        int next[2 * SWAT3_SA_MAX_PORTALS];
      } adj;
      const int use_adj = sim->sa.nportals <= SWAT3_SA_MAX_PORTALS;
      if (use_adj && (!adj.valid || adj.generation != sim->scene_generation ||
          adj.portals != sim->sa.portals || adj.nportals != sim->sa.nportals ||
          adj.ncells != sim->sa.ncells)) {
        for (int c = 0; c < SWAT3_SA_MAX_CELLS; c++) adj.head[c] = -1;
        for (int pi = sim->sa.nportals - 1; pi >= 0; pi--) {
          const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
          if (pr->cell_a >= 0 && pr->cell_a < nc) {
            adj.next[2 * pi] = adj.head[pr->cell_a];
            adj.head[pr->cell_a] = 2 * pi;
          }
          if (pr->cell_b >= 0 && pr->cell_b < nc && pr->cell_b != pr->cell_a) {
            adj.next[2 * pi + 1] = adj.head[pr->cell_b];
            adj.head[pr->cell_b] = 2 * pi + 1;
          }
        }
        adj.generation = sim->scene_generation;
        adj.portals = sim->sa.portals;
        adj.nportals = sim->sa.nportals;
        adj.ncells = sim->sa.ncells;
        adj.valid = 1;
      }
      float gdist[SWAT3_SA_MAX_CELLS];
      int prev_c[SWAT3_SA_MAX_CELLS];
      int prev_p[SWAT3_SA_MAX_CELLS];
      uint8_t used[SWAT3_SA_MAX_CELLS] = { 0 };
      for (int c = 0; c < nc; c++) {
        gdist[c] = INFINITY;
        prev_c[c] = -1;
        prev_p[c] = -1;
      }
      gdist[c_from] = 0.f;
      for (int step = 0; step < nc; step++) {
        int u = -1;
        float best_u = INFINITY;
        for (int c = 0; c < nc; c++) {
          if (!used[c] && gdist[c] < best_u) {
            best_u = gdist[c];
            u = c;
          }
        }
        if (u < 0 || u == c_goal)
          break;
        used[u] = 1u;
        struct swat3_vec3 u_ref = (u == c_from) ? from : sim->sa.cells[u].center;
        for (int edge = use_adj ? adj.head[u] : 0;
             use_adj ? edge >= 0 : edge < sim->sa.nportals;
             edge = use_adj ? adj.next[edge] : edge + 1) {
          int pi = use_adj ? edge / 2 : edge;
          const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
          int v = (pr->cell_a == u) ? pr->cell_b : (pr->cell_b == u ? pr->cell_a : -1);
          if (v < 0 || v >= nc || used[v])
            continue;
          struct swat3_vec3 ppos = sa_portal_floor_pos(sim, pr, u_ref.y);
          if (fabsf(ppos.y - u_ref.y) > 168.f)
            continue;
          float w = dist_xz(u_ref, ppos) +
                    dist_xz(ppos, v == c_goal ? goal : sim->sa.cells[v].center);
          if (pr->door_idx >= 0 && (size_t)pr->door_idx < sim->ndoors) {
            const struct swat3_door *dd = &sim->doors[pr->door_idx];
            if (dd->locked || (dd->door_flags & SWAT3_DOOR_WEDGED))
              w += 5000.f;
          }
          if (gdist[u] + w < gdist[v]) {
            gdist[v] = gdist[u] + w;
            prev_c[v] = u;
            prev_p[v] = pi;
          }
        }
      }
      if (isfinite(gdist[c_goal]) && prev_p[c_goal] >= 0) {
        int cur = c_goal, p0 = prev_p[c_goal], p1 = -1, c_next = c_goal;
        while (prev_c[cur] >= 0 && prev_c[cur] != c_from) {
          p1 = p0;
          cur = prev_c[cur];
          c_next = cur;
          p0 = prev_p[cur];
        }
        struct swat3_vec3 p0_pos = sa_portal_floor_pos(sim, &sim->sa.portals[p0], from.y);
        struct swat3_vec3 next_pos = (p1 >= 0)
            ? sa_portal_floor_pos(sim, &sim->sa.portals[p1], from.y)
            : (c_next == c_goal ? goal
                                : (struct swat3_vec3){ sim->sa.cells[c_next].center.x, from.y,
                                                       sim->sa.cells[c_next].center.z });
        float pdx = next_pos.x - p0_pos.x, pdz = next_pos.z - p0_pos.z;
        float passed = (from.x - p0_pos.x) * pdx + (from.z - p0_pos.z) * pdz;
        int next_reachable = isfinite(route_approach(sim, from, next_pos));
        int in_c_from = (c_from >= 0 && c_from < nc &&
                         sim->sa.cells[c_from].bmax.x >= sim->sa.cells[c_from].bmin.x)
                      ? ai_pos_in_cell_box(&sim->sa.cells[c_from], from)
                      : (passed < 0.f);
        if (dist_xz(from, p0_pos) > 16.f && in_c_from &&
            (passed < 0.f || !next_reachable)) {
          *stop_radius = 6.f;
          return p0_pos;
        }
        if (c_next == c_goal && isfinite(route_approach(sim, from, goal)))
          return goal;
        if (next_reachable) {
          *stop_radius = 6.f;
          return next_pos;
        }
      }
    }
  }

  /* Same-room corner / obstacle flank probe (pillars, cars, porch railings, display cases). */
  float gdx = goal.x - from.x, gdz = goal.z - from.z;
  float gd = hypotf(gdx, gdz);
  if (gd > 24.f) {
    float ux = gdx / gd, uz = gdz / gd;
    float px = -uz, pz = ux;
    float mid_x = 0.5f * (from.x + goal.x), mid_z = 0.5f * (from.z + goal.z);
    struct swat3_vec3 cands[8] = {
      { mid_x + px * 48.f, from.y, mid_z + pz * 48.f },
      { mid_x - px * 48.f, from.y, mid_z - pz * 48.f },
      { mid_x + px * 96.f, from.y, mid_z + pz * 96.f },
      { mid_x - px * 96.f, from.y, mid_z - pz * 96.f },
      { mid_x + px * 148.f, from.y, mid_z + pz * 148.f },
      { mid_x - px * 148.f, from.y, mid_z - pz * 148.f },
      { from.x, from.y, goal.z },
      { goal.x, from.y, from.z }
    };
    float best_detour = INFINITY;
    struct swat3_vec3 best_piv = goal;
    for (int k = 0; k < 8; k++) {
      if (dist_xz(from, cands[k]) < 12.f)
        continue;
      float c1 = route_approach(sim, from, cands[k]);
      if (!isfinite(c1))
        continue;
      float c2 = route_approach(sim, cands[k], goal);
      if (isfinite(c2) && c1 + c2 < best_detour) {
        best_detour = c1 + c2;
        best_piv = cands[k];
      }
    }
    if (isfinite(best_detour)) {
      *stop_radius = 6.f;
      return best_piv;
    }
  }

  const struct swat3_sa_cell *from_cell = NULL;
  const struct swat3_sa_cell *goal_cell = NULL;
  if (sim->sa.ncells > 0) {
    int fc = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){ from.x, from.y + 38.f, from.z });
    if (fc >= 0 && fc < sim->sa.ncells)
      from_cell = &sim->sa.cells[fc];
    int gc = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){ goal.x, goal.y + 38.f, goal.z });
    if (gc >= 0 && gc < sim->sa.ncells && gc != fc)
      goal_cell = &sim->sa.cells[gc];
  }
  struct swat3_vec3 cell_piv = goal;
  if (ai_cell_detour_waypoint(sim, from, goal, from_cell, goal_cell, &cell_piv, NULL)) {
    *stop_radius = 6.f;
    return cell_piv;
  }

  /* Open/unlocked doorway fallback if portal graph missed a door link. */
  float best_door = INFINITY;
  struct swat3_vec3 door_wp = goal;
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *dd = &sim->doors[di];
    if (swat3_door_is_deleted(dd) || swat3_door_is_trigger_only(dd) ||
        dd->locked || (dd->door_flags & SWAT3_DOOR_WEDGED))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, dd);
    if (fabsf(dmid.y - from.y) > 72.f || dist_xz(from, dmid) > 700.f)
      continue;
    float vx = dd->latch.x - dd->hinge.x, vz = dd->latch.z - dd->hinge.z;
    float vl = hypotf(vx, vz);
    if (vl < 8.f)
      continue;
    float nx = -vz / vl, nz = vx / vl;
    float side = (from.x - dmid.x) * nx + (from.z - dmid.z) * nz;
    float sgn = (side >= 0.f) ? 1.f : -1.f;
    struct swat3_vec3 near_pt = { dmid.x + nx * sgn * 24.f, dmid.y, dmid.z + nz * sgn * 24.f };
    struct swat3_vec3 far_pt  = { dmid.x - nx * sgn * 24.f, dmid.y, dmid.z - nz * sgn * 24.f };
    float c1 = route_approach(sim, from, near_pt);
    float c2 = isfinite(c1) ? route_approach(sim, far_pt, goal) : INFINITY;
    if (isfinite(c1) && isfinite(c2) && c1 + c2 < best_door) {
      best_door = c1 + c2;
      door_wp = (dist_xz(from, near_pt) > 14.f) ? near_pt : dmid;
    }
  }
  if (isfinite(best_door)) {
    *stop_radius = 6.f;
    return door_wp;
  }

  return goal;
}

static struct swat3_vec3 squad_move_goal_impl(const struct swat3_sim *sim,
                                        struct swat3_vec3 from, struct swat3_vec3 goal,
                                        float *stop_radius)
{
  struct move_key {
    uint64_t generation, door_sig;
    uintptr_t polys, waypoints;
    uint32_t coords[6];
  } key = {0};
  struct move_entry {
    struct move_key key;
    struct swat3_vec3 result;
    float stop_r;
    int valid, modified_stop_r;
  };
  static _Thread_local struct move_entry cache[256];
  key.generation = sim->scene_generation;
  key.door_sig = ai_current_door_sig(sim);
  key.polys = (uintptr_t)sim->scn.polys;
  key.waypoints = (uintptr_t)sim->squad_waypoints;
  memcpy(&key.coords[0], &from.x, sizeof(uint32_t));
  memcpy(&key.coords[1], &from.y, sizeof(uint32_t));
  memcpy(&key.coords[2], &from.z, sizeof(uint32_t));
  memcpy(&key.coords[3], &goal.x, sizeof(uint32_t));
  memcpy(&key.coords[4], &goal.y, sizeof(uint32_t));
  memcpy(&key.coords[5], &goal.z, sizeof(uint32_t));
  uint64_t hash = UINT64_C(14695981039346656037);
  const unsigned char *bytes = (const unsigned char *)&key;
  for (size_t i = 0; i < sizeof key; i++)
    hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
  struct move_entry *entry = &cache[hash & 255u];
  if (!entry->valid || memcmp(&entry->key, &key, sizeof key) != 0) {
    float stop_r = NAN;
    entry->result = squad_move_goal_uncached(sim, from, goal, &stop_r);
    entry->modified_stop_r = !isnan(stop_r);
    entry->stop_r = stop_r;
    entry->key = key;
    entry->valid = 1;
  }
  if (entry->modified_stop_r)
    *stop_radius = entry->stop_r;
  return entry->result;
}

static struct swat3_vec3 squad_move_goal(const struct swat3_sim *sim,
                                        struct swat3_vec3 from, struct swat3_vec3 goal,
                                        float *stop_radius)
{
  if (!ai_profile.active) return squad_move_goal_impl(sim, from, goal, stop_radius);
  uint64_t start = SDL_GetPerformanceCounter();
  struct swat3_vec3 result = squad_move_goal_impl(sim, from, goal, stop_radius);
  ai_profile.path += SDL_GetPerformanceCounter() - start;
  ai_profile.path_calls++;
  return result;
}

static int sees_human(const struct swat3_sim *sim, const struct swat3_npc *observer,
                      struct swat3_vec3 eye, struct swat3_vec3 target,
                      struct swat3_vec3 target_eye, int flashlight, float extended_range)
{
  if (swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                       eye, observer->yaw_rad, 130.f, target_eye, flashlight) &&
      ai_door_los(sim, eye, target_eye, -1))
    return 1;
  if (extended_range <= 0.f)
    return 0;

  const float dx = target.x - observer->pos.x, dz = target.z - observer->pos.z;
  const float distance = sqrtf(dx * dx + dz * dz);
  if (distance <= 1.f || distance > extended_range ||
      fabsf(target.y - observer->pos.y) > 480.f)
    return 0;
  const float fx = cosf(observer->yaw_rad), fz = sinf(observer->yaw_rad);
  const float facing = (dx * fx + dz * fz) / distance;
  return facing >= 0.42f && ai_door_los(sim, eye, target_eye, -1);
}

static int suspect_sees_officer_impl(const struct swat3_sim *sim, const struct swat3_npc *observer,
                                struct swat3_vec3 eye, struct swat3_vec3 target,
                                struct swat3_vec3 target_eye, int flashlight, float extended_range)
{
  if (sees_human(sim, observer, eye, target, target_eye, flashlight, extended_range))
    return 1;
  const float dx = target.x - observer->pos.x, dz = target.z - observer->pos.z;
  const float distance = sqrtf(dx * dx + dz * dz);
  if (distance <= 1.f || fabsf(target.y - observer->pos.y) > 120.f)
    return 0;
  /* Wide frontal/peripheral awareness (+-105 deg, <= 260") in lit spaces or
   * under a flashlight beam, while preserving behind-the-back stealth on
   * unalerted contacts. Already-alerted/engaging suspects gain 360-deg CQB
   * room awareness within 140" so flanking them inside an active room triggers
   * an immediate SWAT 3 style turn-and-engage response. */
  if (distance <= 260.f) {
    const float fx = cosf(observer->yaw_rad), fz = sinf(observer->yaw_rad);
    const int cqb_alerted = observer->role == SWAT3_ROLE_SUSPECT &&
                            !observer->friendly &&
                            observer->ai_mode != SWAT3_AI_MODE_HIDING &&
                            (observer->state == SWAT3_NPC_ALERTED ||
                             observer->state == SWAT3_NPC_ENGAGING ||
                             (observer->ai_flags & SWAT3_AI_FLAG_HAD_LOS));
    const int in_arc = ((dx * fx + dz * fz) / distance >= -0.26f) ||
                       (cqb_alerted && distance <= 140.f &&
                        fabsf(target.y - observer->pos.y) <= 96.f);
    if (in_arc) {
      float cell_light = 0.72f;
      int tc = swat3_sa_perception_cell_at(&sim->sa, target_eye);
      if (tc >= 0 && tc < sim->sa.ncells)
        cell_light = sim->sa.cells[tc].light_level;
      if (cell_light >= 0.25f || flashlight)
        return ai_door_los(sim, eye, target_eye, -1);
    }
  }
  return 0;
}

static int suspect_sees_officer(const struct swat3_sim *sim, const struct swat3_npc *observer,
                                struct swat3_vec3 eye, struct swat3_vec3 target,
                                struct swat3_vec3 target_eye, int flashlight, float extended_range)
{
  if (!ai_profile.active)
    return suspect_sees_officer_impl(sim, observer, eye, target, target_eye, flashlight, extended_range);
  uint64_t start = SDL_GetPerformanceCounter();
  int result = suspect_sees_officer_impl(sim, observer, eye, target, target_eye, flashlight, extended_range);
  ai_profile.see += SDL_GetPerformanceCounter() - start;
  return result;
}

static enum swat3_tac_order map_legacy_cmd_to_order(enum swat3_elem_cmd cmd)
{
  switch (cmd) {
  case SWAT3_CMD_FALL_IN:         return SWAT3_ORDER_FALL_IN;
  case SWAT3_CMD_MOVE_CLEAR:      return SWAT3_ORDER_MOVE_CLEAR;
  case SWAT3_CMD_OPEN_CLEAR:      return SWAT3_ORDER_OPEN_CLEAR;
  case SWAT3_CMD_BANG_CLEAR:      return SWAT3_ORDER_BANG_CLEAR;
  case SWAT3_CMD_COVER_HOLD:      return SWAT3_ORDER_COVER_HOLD;
  case SWAT3_CMD_RESTRAIN_SECURE: return SWAT3_ORDER_RESTRAIN_SECURE;
  default:                        return SWAT3_ORDER_FALL_IN;
  }
}

static enum swat3_tac_order officer_effective_order(const struct swat3_sim *sim,
                                                  int officer_slot,
                                                  int *out_team_idx,
                                                  struct swat3_vec3 *out_target,
                                                  int *out_door_idx)
{
  int team_idx = ((officer_slot == 3 || officer_slot == 4) ||
                  (officer_slot > 4 && ((officer_slot - 1) & 2))) ? 1 : 0;
  *out_team_idx = team_idx;
  *out_target = sim->cmd_target;
  *out_door_idx = sim->cmd_state.team_door_idx[team_idx];

  if ((sim->swat4.flags & SWAT4_SIM_ACTIVE) &&
      (sim->swat4.hold_cmd[0] != 0u || sim->swat4.hold_cmd[1 + team_idx] != 0u))
    return SWAT3_ORDER_COVER_HOLD;

  if (sim->cmd_state.team_order[team_idx] > SWAT3_ORDER_NONE &&
      sim->cmd_state.team_order[team_idx] < SWAT3_ORDER_COUNT) {
    out_target->x = (float)sim->cmd_state.team_target_xz[team_idx][0];
    out_target->y = sim->player.pos.y;
    out_target->z = (float)sim->cmd_state.team_target_xz[team_idx][1];
    return (enum swat3_tac_order)sim->cmd_state.team_order[team_idx];
  }

  uint8_t tc = sim->swat4.team_cmd[team_idx];
  if (tc >= 1u && tc <= (uint8_t)SWAT3_CMD_COUNT) {
    out_target->x = (float)sim->swat4.team_target_xz[team_idx][0];
    out_target->y = sim->player.pos.y;
    out_target->z = (float)sim->swat4.team_target_xz[team_idx][1];
    return map_legacy_cmd_to_order((enum swat3_elem_cmd)(tc - 1u));
  }

  if (sim->cmd_state.elem_order > SWAT3_ORDER_NONE &&
      sim->cmd_state.elem_order < SWAT3_ORDER_COUNT) {
    *out_door_idx = sim->cmd_state.team_door_idx[0];
    return (enum swat3_tac_order)sim->cmd_state.elem_order;
  }
  return map_legacy_cmd_to_order(sim->active_cmd);
}

static int ai_valid_door_idx(const struct swat3_sim *sim, int idx)
{
  if (!sim || idx < 0 || (size_t)idx >= sim->ndoors)
    return 0;
  const struct swat3_door *d = &sim->doors[idx];
  return !swat3_door_is_deleted(d) && !swat3_door_is_trigger_only(d);
}

static int ai_resolve_order_door(const struct swat3_sim *sim,
                                 struct swat3_vec3 cmd_tgt,
                                 int hint_door)
{
  if (ai_valid_door_idx(sim, hint_door))
    return hint_door;
  struct swat3_vec3 p_eye_d = {
    sim->player.pos.x, sim->player.pos.y + 58.f, sim->player.pos.z
  };
  float best_d2 = 165.f * 165.f;
  int found = -1;
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *cand_d = &sim->doors[di];
    if (swat3_door_is_deleted(cand_d) || swat3_door_is_trigger_only(cand_d) ||
        fabsf(cand_d->hinge.y - sim->player.pos.y) > 72.f)
      continue;
    struct swat3_vec3 cmid = swat3_door_midpoint(sim, cand_d);
    float ddx = cmid.x - cmd_tgt.x, ddz = cmid.z - cmd_tgt.z;
    float d2 = ddx * ddx + ddz * ddz;
    if (d2 < best_d2 &&
        ai_door_los(sim, p_eye_d,
                    (struct swat3_vec3){ cmid.x, cmid.y + 40.f, cmid.z },
                    (int)di)) {
      best_d2 = d2;
      found = (int)di;
    }
  }
  return found;
}

static int ai_team_follows_elem(const struct swat3_sim *sim, int team_idx)
{
  return sim->cmd_state.team_order[team_idx] == SWAT3_ORDER_NONE &&
         sim->swat4.team_cmd[team_idx] == 0u &&
         !((sim->swat4.flags & SWAT4_SIM_ACTIVE) &&
           sim->swat4.hold_cmd[1 + team_idx] != 0u);
}

static void ai_door_axes(const struct swat3_sim *sim,
                         const struct swat3_door *dd,
                         struct swat3_vec3 *out_dmid,
                         float *out_tx, float *out_tz,
                         float *out_nx, float *out_nz)
{
  *out_dmid = swat3_door_midpoint(sim, dd);
  float tx = dd->latch.x - dd->hinge.x, tz = dd->latch.z - dd->hinge.z;
  float tlen = hypotf(tx, tz);
  if (tlen > 1.f) { tx /= tlen; tz /= tlen; }
  else { tx = 1.f; tz = 0.f; }
  *out_tx = tx;
  *out_tz = tz;
  *out_nx = -tz;
  *out_nz = tx;
}

static float ai_door_approach_sgn(const struct swat3_sim *sim,
                                  const struct swat3_door *dd,
                                  int team_idx,
                                  struct swat3_vec3 fallback_pos,
                                  float nx, float nz,
                                  struct swat3_vec3 dmid)
{
  if (team_idx >= 0 && team_idx <= 1 &&
      (sim->cmd_state.team_flags[team_idx] & 4u) != 0u) {
    return (sim->cmd_state.team_flags[team_idx] & 8u) ? -1.f : 1.f;
  }
  (void)dd;
  float p_dot = (sim->player.pos.x - dmid.x) * nx + (sim->player.pos.z - dmid.z) * nz;
  if (fabsf(p_dot) < 1.f)
    p_dot = (fallback_pos.x - dmid.x) * nx + (fallback_pos.z - dmid.z) * nz;
  return (p_dot >= 0.f) ? 1.f : -1.f;
}

static uint64_t ai_fnv1a_u32(uint64_t hash, uint32_t value);
static uint64_t ai_fnv1a_f32(uint64_t hash, float value);
static uint64_t ai_fnv1a_vec3(uint64_t hash, struct swat3_vec3 value);

static uint64_t ai_items_doors_sig(const struct swat3_sim *sim)
{
  uint64_t sig = UINT64_C(14695981039346656037);
  if (sim->ndoors == 0) {
    g_items_doors_sig.sim = NULL;
    return sig;
  }
  if (g_items_doors_sig.sim == sim &&
      g_items_doors_sig.scene_generation == sim->scene_generation &&
      g_items_doors_sig.tick == sim->tick)
    return g_items_doors_sig.sig;

  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d))
      continue;
    sig = ai_fnv1a_u32(sig, (uint32_t)di);
    sig = ai_fnv1a_u32(sig, (uint32_t)d->door_flags);
    sig = ai_fnv1a_u32(sig, (uint32_t)d->breached);
    sig = ai_fnv1a_f32(sig, d->target_deg);
    sig = ai_fnv1a_f32(sig, d->open_deg);
    sig = ai_fnv1a_vec3(sig, d->hinge);
    sig = ai_fnv1a_vec3(sig, d->latch);
    sig = ai_fnv1a_u32(sig, (uint32_t)d->submodel_idx);
    if (d->door_flags & SWAT3_DOOR_SLIDING)
      sig = ai_fnv1a_f32(sig, d->max_deg); /* Used by swat3_door_offset(). */
  }
  g_items_doors_sig.sim = sim;
  g_items_doors_sig.scene_generation = sim->scene_generation;
  g_items_doors_sig.tick = sim->tick;
  g_items_doors_sig.sig = sig;
  return sig;
}

static struct swat3_vec3 ai_door_entry_goal(const struct swat3_sim *sim,
                                            const struct swat3_door *dd,
                                            int team_idx,
                                            struct swat3_vec3 fallback_pos,
                                            int officer_slot,
                                            float *out_nx, float *out_nz,
                                            float *out_sgn)
{
  struct swat3_vec3 dmid;
  float tx = 1.f, tz = 0.f, nx = 0.f, nz = 1.f;
  ai_door_axes(sim, dd, &dmid, &tx, &tz, &nx, &nz);
  float sgn = ai_door_approach_sgn(sim, dd, team_idx, fallback_pos, nx, nz, dmid);
  if (out_nx) *out_nx = nx;
  if (out_nz) *out_nz = nz;
  if (out_sgn) *out_sgn = sgn;

  struct door_entry_key {
    uint64_t scene_generation, door_sig;
    uintptr_t polys;
    uint32_t npolys, door_idx, positive_sgn;
    int officer_slot, loaded;
    struct swat3_vec3 dmid;
    float tx, tz, nx, nz;
  } key = {0};
  struct door_entry {
    struct door_entry_key key;
    struct swat3_vec3 goal;
    int valid;
  };
  static _Thread_local struct door_entry cache[32];
  struct door_entry *entry = NULL;
  uintptr_t door_off = (uintptr_t)dd - (uintptr_t)sim->doors;
  if (door_off < sim->ndoors * sizeof *dd && door_off % sizeof *dd == 0) {
    key.scene_generation = sim->scene_generation;
    key.door_sig = ai_items_doors_sig(sim);
    key.polys = (uintptr_t)sim->scn.polys;
    key.npolys = sim->scn.npolys;
    key.door_idx = (uint32_t)(door_off / sizeof *dd);
    key.positive_sgn = sgn > 0.f ? 1u : 0u;
    key.officer_slot = officer_slot;
    key.loaded = sim->loaded;
    key.dmid = dmid;
    key.tx = tx;
    key.tz = tz;
    key.nx = nx;
    key.nz = nz;
    uint64_t hash = UINT64_C(14695981039346656037);
    const unsigned char *bytes = (const unsigned char *)&key;
    for (size_t i = 0; i < sizeof key; i++)
      hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    entry = &cache[hash & 31u];
    if (entry->valid && memcmp(&entry->key, &key, sizeof key) == 0)
      return entry->goal;
  }

  float s = (officer_slot & 1) ? 1.f : -1.f;
  const float lat[4] = { s * 26.f, s * 10.f, -s * 20.f, 0.f };
  float depth = 68.f + (officer_slot >= 2 ? 26.f : 0.f);
  struct swat3_vec3 dmid_eye = { dmid.x, dmid.y + 44.f, dmid.z };
  struct swat3_vec3 goal = dmid;
  for (int j = 0; j < 4; j++) {
    struct swat3_vec3 cand = {
      dmid.x - nx * (sgn * depth) + tx * lat[j],
      dmid.y + 38.f,
      dmid.z - nz * (sgn * depth) + tz * lat[j]
    };
    float fy;
    if (sim->loaded == 1 &&
        (!swat3_sim_find_floor_y(sim, cand.x, dmid.y + 24.f, cand.z, &fy) ||
         fabsf(fy - dmid.y) > 10.f))
      continue;
    struct swat3_vec3 clamped = swat3_items_clamp_los(sim, dmid_eye, cand);
    if (sim->loaded == 1 &&
        (!swat3_sim_find_floor_y(sim, clamped.x, dmid.y + 24.f, clamped.z, &fy) ||
         fabsf(fy - dmid.y) > 10.f))
      continue;
    float mx = 0.5f * (dmid.x + clamped.x);
    float mz = 0.5f * (dmid.z + clamped.z);
    float mfy;
    if (sim->loaded == 1 &&
        (!swat3_sim_find_floor_y(sim, mx, dmid.y + 24.f, mz, &mfy) ||
         fabsf(mfy - dmid.y) > 10.f))
      continue;
    goal = (struct swat3_vec3){ clamped.x, dmid.y, clamped.z };
    break;
  }
  if (entry) {
    memcpy(&entry->key, &key, sizeof key);
    entry->goal = goal;
    entry->valid = 1;
  }
  return goal;
}

static int ai_officer_room_hot(const struct swat3_sim *sim,
                               const struct swat3_npc *off)
{
  struct swat3_vec3 o_eye = { off->pos.x, off->pos.y + 56.f, off->pos.z };
  for (size_t k = 0; k < sim->nnpcs; k++) {
    const struct swat3_npc *th = &sim->npcs[k];
    if (!th->active || th->role != SWAT3_ROLE_SUSPECT || th->friendly || !th->armed ||
        th->state == SWAT3_NPC_SURRENDERING || th->state == SWAT3_NPC_CUFFED ||
        th->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (fabsf(th->pos.y - off->pos.y) <= 72.f && dist_xz(off->pos, th->pos) <= 300.f &&
        ai_door_los(sim, o_eye,
                    (struct swat3_vec3){ th->pos.x, th->pos.y + 52.f, th->pos.z }, -1))
      return 1;
  }
  return 0;
}

static int ai_find_nearest_door(const struct swat3_sim *sim, struct swat3_vec3 ref,
                                float max_dist, int closed_only)
{
  int best = -1;
  float best_d2 = max_dist * max_dist;
  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *d = &sim->doors[i];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d))
      continue;
    if (fabsf(d->hinge.y - ref.y) > 96.0f)
      continue;
    if (closed_only && fabsf(d->target_deg) >= 10.0f)
      continue;
    struct swat3_vec3 mid = swat3_door_midpoint(sim, d);
    float dx = mid.x - ref.x, dz = mid.z - ref.z;
    float d2 = dx * dx + dz * dz;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = (int)i;
    }
  }
  return best;
}

static int ai_parse_objective_origin(const struct swat3_scn_entity *ent,
                                     struct swat3_vec3 *pos)
{
  const char *text = swat3_scn_ent_get(ent, "origin");
  if (!text)
    text = swat3_scn_ent_get(ent, "Origin");
  if (!text)
    return 0;
  float *const axes[] = { &pos->x, &pos->y, &pos->z };
  for (size_t j = 0; j < sizeof axes / sizeof axes[0]; j++) {
    char *end;
    *axes[j] = strtof(text, &end);
    if (end == text || !isfinite(*axes[j]))
      return 0;
    if (j < 2u && !isspace((unsigned char)*end))
      return 0;
    text = end;
  }
  while (isspace((unsigned char)*text))
    text++;
  return *text == '\0';
}

static int ai_objective_reachable_hint(const struct swat3_sim *sim,
                                       struct swat3_vec3 from,
                                       struct swat3_vec3 to)
{
  const struct swat3_vec3 from_eye = {from.x, from.y + 44.0f, from.z};
  const struct swat3_vec3 to_eye = {to.x, to.y + 44.0f, to.z};
  return fabsf(to.y - from.y) <= 48.0f &&
         !swat3_sim_segment_blocked_by_wall(sim, from, to) &&
         (sim->loaded == 1 || swat3_sa_segment_clear(&sim->sa, &sim->scn, from_eye, to_eye));
}

static int ai_find_active_objective_pos(const struct swat3_sim *sim, struct swat3_vec3 from,
                                        float max_dist,
                                        struct swat3_vec3 *out_pos)
{
  float best = max_dist;
  int found = 0;
  if (sim->device_objective_required > 0u &&
      swat3_objectives_device_progress(sim) < sim->device_objective_required) {
    uint32_t devs[64];
    const unsigned ndev = swat3_items_list_toolkit_devices(&sim->scn, devs, 64u);
    for (unsigned ord = 0; ord < ndev; ord++) {
      const uint64_t bit = UINT64_C(1) << ord;
      if ((sim->disarmed_devices & bit) ||
          (sim->device_objective_mask && !(sim->device_objective_mask & bit)))
        continue;
      struct swat3_vec3 pos;
      if (!ai_parse_objective_origin(&sim->scn.entities[devs[ord]], &pos))
        continue;
      const float d = dist_xz(from, pos);
      if ((d < best || (!found && d == best)) &&
          ai_objective_reachable_hint(sim, from, pos)) {
        best = d;
        found = 1;
        *out_pos = pos;
      }
    }
    if (found)
      return 1;
  }

  if (sim->evidence_required && sim->score.evidence_secured < sim->score.evidence_total) {
    for (size_t j = 0; j < sim->ndrops; j++) {
      const struct swat3_dropped_evidence *drop = &sim->drops[j];
      const struct swat3_vec3 pos = drop->pos;
      if (!drop->active || drop->secured)
        continue;
      const float d = dist_xz(from, pos);
      if ((d < best || (!found && d == best)) &&
          ai_objective_reachable_hint(sim, from, pos)) {
        best = d;
        found = 1;
        *out_pos = pos;
      }
    }
  }
  return found;
}

static int ai_hold_objective_watch(struct swat3_sim *sim, struct swat3_npc *n, size_t i)
{
  struct swat3_vec3 aim_pos;
  n->crouched = 1u;
  if (sim->npc_has_alert[i] &&
      dist_xz(n->pos, sim->npc_alert_pos[i]) <= 640.0f &&
      ai_objective_reachable_hint(sim, n->pos, sim->npc_alert_pos[i])) {
    aim_pos = sim->npc_alert_pos[i];
  } else if (!ai_nearest_doorway_pos(sim, n->pos, INFINITY, &aim_pos)) {
    return 1;
  }
  ai_turn_toward_yaw(n, direction_angle(aim_pos.z - n->pos.z, aim_pos.x - n->pos.x), 0.16f);
  return 1;
}

static int ai_guard_objective(struct swat3_sim *sim, struct swat3_npc *n, size_t i,
                              const struct swat3_vec3 *known_obj)
{
  struct swat3_tactical_graph *tg = sim->tac_graph;
  if (!tg || i >= SWAT3_TAC_MAX_NPCS || n->role != SWAT3_ROLE_SUSPECT || n->friendly)
    return 0;
  if (tg->npc[i].archetype != SWAT4_ARCH_OBJECTIVE_GUARD ||
      (n->ai_flags & SWAT3_AI_FLAG_HAD_LOS))
    return 0;
  struct swat3_vec3 obj_pos = {0};
  if (known_obj)
    obj_pos = *known_obj;
  else if (!ai_find_active_objective_pos(sim, n->pos, 640.0f, &obj_pos))
    return 0;

  /* Resume normal pursuit on nearby same-floor wall-clear alerts (<=260u). */
  if (sim->npc_has_alert[i] &&
      dist_xz(n->pos, sim->npc_alert_pos[i]) <= 260.0f &&
      ai_objective_reachable_hint(sim, n->pos, sim->npc_alert_pos[i])) {
    if (n->state == SWAT3_NPC_IDLE)
      n->state = SWAT3_NPC_ALERTED;
    return 0;
  }

  const float d = dist_xz(n->pos, obj_pos);
  if (d > 84.0f) {
    float spd = 2.6f;
    if (n->inj.leg_injury > 0)
      spd *= 1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f);
    const float step = fminf(spd, d);
    const float ux = (obj_pos.x - n->pos.x) / d;
    const float uz = (obj_pos.z - n->pos.z) / d;
    const float yaw = direction_angle(uz, ux);
    struct swat3_vec3 next_pos = n->pos;
    if (swat3_sim_walk_ai(sim, &next_pos, ux * step, uz * step, 36.0f) &&
        (n->role != SWAT3_ROLE_SUSPECT || swat3_sim_wall_clearance_ok(sim, n->pos, next_pos, 16.0f))) {
      n->pos = next_pos;
      n->crouched = 0u;
      ai_turn_toward_yaw(n, yaw, 0.45f);
      return 1;
    }
    if (ai_open_doors_ahead(sim, n->pos, yaw, 52.0f))
      return 1;
    return 0;
  }
  return ai_hold_objective_watch(sim, n, i);
}

static void ai_clear_alt_route(struct swat3_sim *sim, size_t idx)
{
  if (!sim->tac_graph || idx >= SWAT3_TAC_MAX_NPCS)
    return;
  struct swat3_npc_tac_state *ts = &sim->tac_graph->npc[idx];
  ts->alt_route = 0u;
  ts->alt_route_ticks = 0u;
  ts->alt_door_idx = -1;
  ts->alt_goal = (struct swat3_vec3){0};
}

static int ai_follow_alt_portal(struct swat3_sim *sim, struct swat3_npc *n, size_t i)
{
  struct swat3_tactical_graph *tg = sim->tac_graph;
  if (!tg || i >= SWAT3_TAC_MAX_NPCS || n->role != SWAT3_ROLE_SUSPECT || n->friendly)
    return 0;
  struct swat3_npc_tac_state *ts = &tg->npc[i];
  if (!sim->npc_has_alert[i]) {
    if (ts->alt_route != 0u)
      ai_clear_alt_route(sim, i);
    else if (ts->alt_route_ticks > 0u)
      ts->alt_route_ticks--;
    return 0;
  }
  if (fabsf(sim->npc_alert_pos[i].y - n->pos.y) > 48.0f) {
    if (ts->alt_route != 0u)
      ai_clear_alt_route(sim, i);
    return 0;
  }
  if (n->ai_flags & SWAT3_AI_FLAG_HAD_LOS) {
    if (ts->alt_route != 0u)
      ai_clear_alt_route(sim, i);
    return 0;
  }

  if (!ts->alt_route) {
    if (ts->alt_route_ticks > 0u) {
      ts->alt_route_ticks--;
      return 0;
    }
    int tried_peer = 0;
    for (size_t p = 0; p < sim->nnpcs; p++) {
      const struct swat3_npc *peer = &sim->npcs[p];
      if (p == i || !peer->active || peer->role != SWAT3_ROLE_SUSPECT ||
          peer->friendly || peer->state != SWAT3_NPC_ENGAGING ||
          !(swat3_tactical_graph_same_group(tg, i, p) || ts->archetype == SWAT4_ARCH_FLANKER))
        continue;
      struct swat3_vec3 alt_goal;
      int alt_door;
      tried_peer = 1;
      if (swat3_tactical_graph_select_alt_portal(tg, sim, i, p, sim->npc_alert_pos[i],
                                                &alt_goal, &alt_door))
        break;
    }
    if (!ts->alt_route) {
      ts->alt_door_idx = -1;
      ts->alt_goal = (struct swat3_vec3){0};
      ts->alt_route_ticks = tried_peer ? 30u : 15u;
    }
  }
  if (!ts->alt_route)
    return 0;
  if (fabsf(sim->npc_alert_pos[i].y - ts->alt_goal.y) > 48.0f ||
      dist_xz(sim->npc_alert_pos[i], ts->alt_goal) > 480.0f) {
    ai_clear_alt_route(sim, i);
    return 0;
  }

  if (ts->alt_door_idx == -1 ||
      (ts->alt_door_idx >= 0 &&
      ((size_t)ts->alt_door_idx >= sim->ndoors ||
       (sim->doors[ts->alt_door_idx].door_flags & SWAT3_DOOR_DELETED) ||
       (fabsf(sim->doors[ts->alt_door_idx].open_deg) < 10.0f &&
        (sim->doors[ts->alt_door_idx].locked ||
         (sim->doors[ts->alt_door_idx].door_flags & SWAT3_DOOR_WEDGED) ||
         swat3_door_is_trigger_only(&sim->doors[ts->alt_door_idx])) &&
        (ts->alt_route == 1u ||
         !ai_door_los(sim,
                      (struct swat3_vec3){n->pos.x, n->pos.y + 44.0f, n->pos.z},
                      (struct swat3_vec3){ts->alt_goal.x, ts->alt_goal.y + 44.0f,
                                          ts->alt_goal.z}, -1)))))) {
    ai_clear_alt_route(sim, i);
    ts->alt_route_ticks = 180u;
    return 0;
  } else if (ts->alt_door_idx <= -2) {
    const int pidx = -(int)ts->alt_door_idx - 2;
    const int npc_cell = sim->sa.ncells > 0 ? swat3_sa_cell_at(&sim->sa, n->pos) : -1;
    const int goal_cell = sim->sa.ncells > 0 ? swat3_sa_cell_at(&sim->sa, ts->alt_goal) : -1;
    if (pidx < 0 || pidx >= sim->sa.nportals || sim->sa.portals[pidx].door_idx >= 0 ||
        (sim->sa.portals[pidx].open_fraction <= 0.0f &&
         (ts->alt_route == 1u ||
          (ts->alt_route == 2u && !(npc_cell >= 0 && goal_cell >= 0 && npc_cell == goal_cell))))) {
      ai_clear_alt_route(sim, i);
      ts->alt_route_ticks = 180u;
      return 0;
    }
  }

  if (ts->alt_route_ticks > 0u) {
    ts->alt_route_ticks--;
    const int approach = ts->alt_route == 1u;
    struct swat3_vec3 goal = ts->alt_goal;
    if (approach && ts->alt_door_idx >= 0) {
      const struct swat3_vec3 hinge = sim->doors[ts->alt_door_idx].hinge;
      const struct swat3_vec3 latch = sim->doors[ts->alt_door_idx].latch;
      goal = (struct swat3_vec3){
        0.5f * (hinge.x + latch.x),
        0.5f * (hinge.y + latch.y),
        0.5f * (hinge.z + latch.z),
      };
    } else if (approach && ts->alt_door_idx <= -2) {
      const int pidx = -(int)ts->alt_door_idx - 2;
      goal = sim->sa.portals[pidx].pos;
      goal.y = ts->alt_goal.y;
    }

    if (!(fabsf(n->pos.y - goal.y) <= 48.0f)) {
      ai_clear_alt_route(sim, i);
      return 0;
    }
    /* Stage-2 alt_goal is placed ~42u past the portal plane by tactical_graph.c,
     * so an 8u completion radius ensures full crossing onto the exit side. */
    const float arrive_r = approach ? 6.0f : 8.0f;
    const float d = dist_xz(n->pos, goal);
    const int start_goal_blocked = swat3_sim_segment_blocked_by_wall(sim, n->pos, goal) ||
        !ai_door_los(sim, (struct swat3_vec3){ n->pos.x, n->pos.y + 44.0f, n->pos.z },
                    (struct swat3_vec3){ goal.x, goal.y + 44.0f, goal.z }, -1);
    int door_busy = 0;
    int stepped = 0;
    const struct swat3_door *door =
        ts->alt_door_idx >= 0 ? &sim->doors[ts->alt_door_idx] : NULL;
    if (d > arrive_r || (start_goal_blocked && d > 1e-4f)) {
      const float spd = 3.0f * (1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f));
      const float dx = goal.x - n->pos.x;
      const float dz = goal.z - n->pos.z;
      const float yaw = direction_angle(dz, dx);
      struct swat3_vec3 next_pos = n->pos;
      const int moved = ai_walk_steered(sim, &next_pos, dx / d, dz / d, fminf(spd, d), 36.0f);
      if (start_goal_blocked || !moved)
        door_busy = ai_open_doors_ahead(sim, n->pos, yaw, 60.0f);
      if (moved) {
        const float step_yaw = direction_angle(next_pos.z - n->pos.z, next_pos.x - n->pos.x);
        n->pos = next_pos;
        stepped = 1;
        n->crouched = 0u;
        ai_turn_toward_yaw(n, step_yaw, 0.45f);
      } else {
        if (!door_busy && !(door && fabsf(door->target_deg) > fabsf(door->open_deg))) {
          ai_clear_alt_route(sim, i);
          ts->alt_route_ticks = 180u;
          return 0;
        }
      }
    } else if (start_goal_blocked) {
      door_busy = ai_open_doors_ahead(sim, n->pos,
          d > 1e-3f ? direction_angle(goal.z - n->pos.z, goal.x - n->pos.x) : n->yaw_rad,
          60.0f);
    }
    const float remaining = dist_xz(n->pos, goal);
    const int post_goal_blocked = swat3_sim_segment_blocked_by_wall(sim, n->pos, goal) ||
        !ai_door_los(sim, (struct swat3_vec3){ n->pos.x, n->pos.y + 44.0f, n->pos.z },
                    (struct swat3_vec3){ goal.x, goal.y + 44.0f, goal.z }, -1);
    int door_opening = door_busy ||
        (door && fabsf(door->target_deg) > fabsf(door->open_deg));
    if (post_goal_blocked && remaining <= 1.0f && !door_opening) {
      door_busy = ai_open_doors_ahead(sim, n->pos,
          remaining > 1e-3f ? direction_angle(goal.z - n->pos.z, goal.x - n->pos.x) : n->yaw_rad,
          60.0f);
      door_opening = door_busy || (door && fabsf(door->target_deg) > fabsf(door->open_deg));
    }
    if (post_goal_blocked && remaining <= 1.0f && !door_opening) {
      ai_clear_alt_route(sim, i);
      ts->alt_route_ticks = 180u;
      return stepped;
    }
    if (approach && remaining <= arrive_r && !post_goal_blocked) {
      ts->alt_route = 2u;
      if (ts->alt_route_ticks < 30u) ts->alt_route_ticks = 30u;
    } else if (!approach && remaining <= arrive_r && !post_goal_blocked) {
      ts->alt_route = 0u;
      ts->alt_route_ticks = 90u;
      ts->alt_door_idx = -1;
      ts->alt_goal = (struct swat3_vec3){0};
    }
  }
  if (ts->alt_route_ticks == 0u) {
    ai_clear_alt_route(sim, i);
    ts->alt_route_ticks = 180u;
  }
  return 1;
}

static int ai_find_nearest_device(const struct swat3_sim *sim, struct swat3_vec3 ref,
                                  float max_dist, struct swat3_vec3 *out_pos,
                                  unsigned *out_ord)
{
  if (!sim || sim->loaded != 1 || sim->scn.nentities == 0)
    return 0;
  uint32_t devs[64];
  unsigned ndev = swat3_items_list_toolkit_devices(&sim->scn, devs, 64u);
  int found = 0;
  float best_d2 = max_dist * max_dist;
  for (unsigned k = 0; k < ndev; k++) {
    if ((sim->disarmed_devices & (1ULL << k)) != 0ULL)
      continue;
    const char *orig = swat3_scn_ent_get(&sim->scn.entities[devs[k]], "Origin");
    float ox = 0.0f, oy = 0.0f, oz = 0.0f;
    if (!orig || sscanf(orig, "%f %f %f", &ox, &oy, &oz) != 3)
      continue;
    if (fabsf(oy - ref.y) > 96.0f)
      continue;
    float dx = ox - ref.x, dz = oz - ref.z;
    float d2 = dx * dx + dz * dz;
    if (d2 < best_d2) {
      best_d2 = d2;
      found = 1;
      if (out_pos) *out_pos = (struct swat3_vec3){ ox, oy, oz };
      if (out_ord) *out_ord = k;
    }
  }
  return found;
}

static void step_ai_element_lead(struct swat3_sim *sim)
{
  if (!sim->cmd_state.player_subordinate)
    return;
  const int is_dyn = (sim->roe_mode == SWAT3_ROE_DYNAMIC);
  enum swat3_tac_order prev = (enum swat3_tac_order)sim->cmd_state.ai_lead_order;
  enum swat3_tac_order next = prev ? prev : SWAT3_ORDER_FALL_IN;
  int door_idx = sim->cmd_state.ai_lead_door_idx;
  if (!ai_valid_door_idx(sim, door_idx))
    door_idx = ai_find_nearest_door(sim, sim->player.pos, 260.0f, 1);

  int announce = 0;
  if (sim->cmd_state.sub_response != SWAT3_SUB_RESP_NONE) {
    const int locked = (ai_valid_door_idx(sim, door_idx) && sim->doors[door_idx].locked);
    switch ((enum swat3_sub_response)sim->cmd_state.sub_response) {
    case SWAT3_SUB_RESP_IN_POSITION:
      next = locked ? (is_dyn ? SWAT3_ORDER_BREACH_BANG : SWAT3_ORDER_PICK_LOCK)
                    : (is_dyn ? SWAT3_ORDER_BANG_CLEAR : SWAT3_ORDER_OPEN_CLEAR);
      break;
    case SWAT3_SUB_RESP_DOOR_LOCKED:
      next = is_dyn ? SWAT3_ORDER_BREACH_BANG : SWAT3_ORDER_PICK_LOCK;
      break;
    case SWAT3_SUB_RESP_DOOR_OPEN:
      next = SWAT3_ORDER_OPEN_CLEAR;
      break;
    case SWAT3_SUB_RESP_ENTER_YES:
      next = is_dyn ? SWAT3_ORDER_BANG_CLEAR : SWAT3_ORDER_OPEN_CLEAR;
      break;
    case SWAT3_SUB_RESP_ENTER_NO:
    case SWAT3_SUB_RESP_ABORT:
      next = SWAT3_ORDER_COVER_HOLD;
      break;
    case SWAT3_SUB_RESP_COMPLETE:
      if (prev == SWAT3_ORDER_PICK_LOCK || prev == SWAT3_ORDER_TRY_DOOR ||
          prev == SWAT3_ORDER_MIRROR)
        next = is_dyn ? SWAT3_ORDER_BANG_CLEAR : SWAT3_ORDER_OPEN_CLEAR;
      else
        next = SWAT3_ORDER_FALL_IN;
      break;
    default:
      break;
    }
    sim->cmd_state.sub_response = (uint8_t)SWAT3_SUB_RESP_NONE;
    sim->cmd_state.ai_lead_timer = 45u;
    announce = 1;
  } else if (sim->cmd_state.ai_lead_timer > 1u) {
    sim->cmd_state.ai_lead_timer--;
    return;
  } else {
    sim->cmd_state.ai_lead_timer = 45u;
    int need_restrain = 0;
    struct swat3_vec3 rpos = sim->player.pos;
    for (size_t k = 0; k < sim->nnpcs; k++) {
      const struct swat3_npc *cn = &sim->npcs[k];
      if (!cn->active) continue;
      if ((cn->role != SWAT3_ROLE_OFFICER && cn->state == SWAT3_NPC_SURRENDERING) ||
          (cn->role == SWAT3_ROLE_OFFICER && cn->state == SWAT3_NPC_INCAPACITATED &&
           !cn->reported_toc)) {
        if (dist_xz(sim->player.pos, cn->pos) <= 280.0f) {
          need_restrain = 1;
          rpos = cn->pos;
          break;
        }
      }
    }
    struct swat3_vec3 dpos = sim->player.pos;
    if (need_restrain) {
      next = SWAT3_ORDER_RESTRAIN_SECURE;
      sim->cmd_target = rpos;
    } else if (ai_find_nearest_device(sim, sim->player.pos, 240.0f, &dpos, NULL)) {
      next = SWAT3_ORDER_DISABLE;
      sim->cmd_target = dpos;
    } else if (door_idx >= 0 && fabsf(sim->doors[door_idx].open_deg) < 10.0f) {
      if (sim->doors[door_idx].locked)
        next = is_dyn ? SWAT3_ORDER_BREACH_BANG : SWAT3_ORDER_PICK_LOCK;
      else
        next = is_dyn ? SWAT3_ORDER_BANG_CLEAR : SWAT3_ORDER_STACK;
      sim->cmd_target = swat3_door_midpoint(sim, &sim->doors[door_idx]);
    } else if (sim->squad_waypoint_count > 0u) {
      next = SWAT3_ORDER_MOVE_CLEAR;
      sim->cmd_target = sim->squad_waypoints[sim->squad_waypoint_count - 1u].pos;
    } else {
      next = SWAT3_ORDER_FALL_IN;
    }
    if (next != prev)
      announce = 1;
  }

  sim->cmd_state.ai_lead_order = (uint8_t)next;
  sim->cmd_state.ai_lead_door_idx = (int16_t)door_idx;
  sim->cmd_state.elem_order = (uint8_t)next;
  sim->cmd_state.team_order[0] = 0u;
  sim->cmd_state.team_order[1] = 0u;
  sim->cmd_state.team_door_idx[0] = (int16_t)door_idx;
  sim->cmd_state.team_door_idx[1] = (int16_t)door_idx;
  if (next != prev) {
    for (int t = 0; t < 2; t++) {
      if (ai_team_follows_elem(sim, t))
        sim->cmd_state.team_flags[t] = 0u;
    }
  }
  if (next == SWAT3_ORDER_BANG_CLEAR || next == SWAT3_ORDER_BREACH_BANG)
    sim->active_cmd = SWAT3_CMD_BANG_CLEAR;
  else if (next == SWAT3_ORDER_COVER_HOLD)
    sim->active_cmd = SWAT3_CMD_COVER_HOLD;
  else if (next == SWAT3_ORDER_RESTRAIN_SECURE || next == SWAT3_ORDER_DISABLE)
    sim->active_cmd = SWAT3_CMD_RESTRAIN_SECURE;
  else if (next == SWAT3_ORDER_MOVE_CLEAR)
    sim->active_cmd = SWAT3_CMD_MOVE_CLEAR;
  else if (next == SWAT3_ORDER_FALL_IN)
    sim->active_cmd = SWAT3_CMD_FALL_IN;
  else
    sim->active_cmd = SWAT3_CMD_OPEN_CLEAR;

  if (announce) {
    char msg[96];
    snprintf(msg, sizeof msg, "10-David (AI Lead): Element, %s!",
             swat3_tac_order_name(next));
    swat3_sim_push_radio(sim, msg);
  }
}

static int order_is_door_tactic(enum swat3_tac_order ocmd)
{
  return ocmd == SWAT3_ORDER_STACK || ocmd == SWAT3_ORDER_TRY_DOOR ||
         ocmd == SWAT3_ORDER_PICK_LOCK || ocmd == SWAT3_ORDER_MIRROR ||
         ocmd == SWAT3_ORDER_OPEN_CLEAR || ocmd == SWAT3_ORDER_BANG_CLEAR ||
         ocmd == SWAT3_ORDER_GAS_CLEAR || ocmd == SWAT3_ORDER_BREACH_CLEAR ||
         ocmd == SWAT3_ORDER_BREACH_BANG || ocmd == SWAT3_ORDER_BREACH_GAS ||
         ocmd == SWAT3_ORDER_DEPLOY_C2 || ocmd == SWAT3_ORDER_DEPLOY_SLUG;
}

static int order_is_active_clear(enum swat3_tac_order ocmd)
{
  return ocmd == SWAT3_ORDER_MOVE_CLEAR || ocmd == SWAT3_ORDER_OPEN_CLEAR ||
         ocmd == SWAT3_ORDER_BANG_CLEAR || ocmd == SWAT3_ORDER_GAS_CLEAR ||
         ocmd == SWAT3_ORDER_BREACH_CLEAR || ocmd == SWAT3_ORDER_BREACH_BANG ||
         ocmd == SWAT3_ORDER_BREACH_GAS;
}

static int ai_officer_clear_can_restrain(const struct swat3_sim *sim,
                                         const struct swat3_npc *off,
                                         int team_idx,
                                         int officer_slot,
                                         enum swat3_tac_order ocmd,
                                         struct swat3_vec3 cmd_tgt,
                                         int hint_door,
                                         struct swat3_vec3 cn_pos)
{
  if (!order_is_active_clear(ocmd) || ai_officer_room_hot(sim, off))
    return 0;
  if (order_is_door_tactic(ocmd)) {
    int eff_door = ai_resolve_order_door(sim, cmd_tgt, hint_door);
    if (ai_valid_door_idx(sim, eff_door)) {
      const struct swat3_door *dd = &sim->doors[eff_door];
      if (dd->locked || (dd->door_flags & SWAT3_DOOR_WEDGED) ||
          fabsf(dd->open_deg) < 35.f || dd->bang_pending != 0u)
        return 0;
      float nx = 0.f, nz = 0.f, sgn = 1.f;
      (void)ai_door_entry_goal(sim, dd, team_idx, off->pos, officer_slot,
                               &nx, &nz, &sgn);
      struct swat3_vec3 dmid = swat3_door_midpoint(sim, dd);
      float off_side = ((off->pos.x - dmid.x) * nx + (off->pos.z - dmid.z) * nz) * sgn;
      float cn_side = ((cn_pos.x - dmid.x) * nx + (cn_pos.z - dmid.z) * nz) * sgn;
      if (off_side > -8.0f || cn_side > -4.0f)
        return 0;
    }
  }
  return 1;
}

static void ai_breach_door_open(struct swat3_sim *sim, struct swat3_door *d_door,
                                struct swat3_vec3 dmid, int is_explosive)
{
  d_door->locked = 0u;
  d_door->breached = 1;
  d_door->target_deg = d_door->max_deg;
  d_door->open_deg = d_door->max_deg;
  ai_clear_step_signatures();
  if (is_explosive) {
    swat3_ai_notify_event(sim, SWAT3_SA_BREACH_C2, dmid);
    swat3_sim_push_radio(sim, "Element: Breach charge detonate! Moving in!");
  } else {
    swat3_ai_notify_event(sim, SWAT3_SA_DOOR, dmid);
    swat3_sim_push_radio(sim, "Element: Shotgun lock breach! Entry team moving!");
  }
}

static void ai_throw_door_grenade(struct swat3_sim *sim, struct swat3_npc *off,
                                  const struct swat3_door *d_door, int door_idx,
                                  struct swat3_vec3 dmid, int is_gas)
{
  float dirx = dmid.x - off->pos.x, dirz = dmid.z - off->pos.z;
  float dl = sqrtf(dirx * dirx + dirz * dirz);
  struct swat3_vec3 d_tgt = { dmid.x, dmid.y + 40.f, dmid.z };
  struct swat3_vec3 bpos = d_door->hinge;
  if (dl > 1.f) {
    bpos = (struct swat3_vec3){
      dmid.x + (dirx / dl) * 28.f, dmid.y, dmid.z + (dirz / dl) * 28.f
    };
    if (!ai_door_los(sim, d_tgt,
                     (struct swat3_vec3){ bpos.x, bpos.y + 16.f, bpos.z },
                     door_idx)) {
      bpos = (struct swat3_vec3){
        dmid.x + (dirx / dl) * 8.f, dmid.y, dmid.z + (dirz / dl) * 8.f
      };
    }
  }
  if (is_gas) {
    swat3_items_spawn_gas(sim, bpos);
    swat3_sim_push_radio(sim, "Element: Deploying CS gas - mask up!");
  } else {
    swat3_items_detonate_flashbang(sim, bpos);
    swat3_sim_push_radio(sim, "Red Team: Flashbang out! Entry team moving!");
  }
}

static void ai_officer_door_action(struct swat3_sim *sim, struct swat3_npc *off,
                                   int tidx, enum swat3_tac_order ocmd, int hint_door)
{
  struct swat3_vec3 o_eye_d = { off->pos.x, off->pos.y + 58.f, off->pos.z };
  const size_t di_lo = ai_valid_door_idx(sim, hint_door) ? (size_t)hint_door : 0u;
  const size_t di_hi = ai_valid_door_idx(sim, hint_door) ? (size_t)(hint_door + 1) : sim->ndoors;

  for (size_t di = di_lo; di < di_hi; di++) {
    struct swat3_door *d_door = &sim->doors[di];
    if (swat3_door_is_deleted(d_door) || swat3_door_is_trigger_only(d_door))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, d_door);
    struct swat3_vec3 d_tgt = { dmid.x, dmid.y + 40.f, dmid.z };
    if (fabsf(off->pos.y - d_door->hinge.y) > 72.0f ||
        (dist_xz(off->pos, d_door->hinge) >= 96.0f &&
         dist_xz(off->pos, dmid) >= 96.0f) ||
        !ai_door_los(sim, o_eye_d, d_tgt, (int)di))
      continue;

    if (ocmd == SWAT3_ORDER_STACK) {
      if (!(sim->cmd_state.team_flags[tidx] & 1u)) {
        sim->cmd_state.team_flags[tidx] |= 1u;
        swat3_sim_push_radio(sim, tidx ? "Blue Team: Stacked on door." : "Red Team: Stacked on door.");
      }
      return;
    }
    if (ocmd == SWAT3_ORDER_TRY_DOOR) {
      if (!(sim->cmd_state.team_flags[tidx] & 1u)) {
        sim->cmd_state.team_flags[tidx] |= 1u;
        swat3_sim_push_radio(sim, d_door->locked ? "Element: Door is locked."
                                                 : "Element: Door is unlocked.");
      }
      return;
    }
    if (ocmd == SWAT3_ORDER_PICK_LOCK) {
      if (d_door->locked && !(d_door->door_flags & SWAT3_DOOR_WEDGED) &&
          off->kit.util_counts[SWAT3_UTIL_TOOLKIT] > 0u) {
        d_door->locked = 0u;
        ai_clear_step_signatures();
        sim->cmd_state.team_flags[tidx] |= 1u;
        swat3_sim_push_radio(sim, "Element: Lock picked - door unlocked.");
      }
      return;
    }
    if (ocmd == SWAT3_ORDER_MIRROR) {
      if (!(sim->cmd_state.team_flags[tidx] & 8u) &&
          off->kit.util_counts[SWAT3_UTIL_OPTIWAND] > 0u) {
        float tx, tz, nx, nz;
        ai_door_axes(sim, d_door, &dmid, &tx, &tz, &nx, &nz);
        if ((off->pos.x - dmid.x) * nx + (off->pos.z - dmid.z) * nz > 0.f) {
          nx = -nx;
          nz = -nz;
        }
        /* Put the lens just beyond the threshold, clear of the mirrored panel. */
        const struct swat3_vec3 lens = {
          dmid.x + nx * 2.f, dmid.y + 10.f, dmid.z + nz * 2.f
        };
        int armed_s = 0, unarmed_c = 0;
        for (size_t k = 0; k < sim->nnpcs; k++) {
          const struct swat3_npc *cn = &sim->npcs[k];
          if (!cn->active || cn->role == SWAT3_ROLE_OFFICER ||
              cn->state == SWAT3_NPC_INCAPACITATED || cn->state == SWAT3_NPC_CUFFED)
            continue;
          const float dx = cn->pos.x - dmid.x;
          const float dy = cn->pos.y - dmid.y;
          const float dz = cn->pos.z - dmid.z;
          if (dx * nx + dz * nz <= 0.f ||
              dx * dx + dy * dy + dz * dz > 320.f * 320.f ||
              !ai_door_los(sim, lens, (struct swat3_vec3){
                cn->pos.x, cn->pos.y + 44.f, cn->pos.z
              }, -1))
            continue;
          if (cn->role == SWAT3_ROLE_SUSPECT && !cn->friendly) armed_s++;
          else unarmed_c++;
        }
        sim->cmd_state.team_flags[tidx] |= 8u;
        char mbuf[96];
        snprintf(mbuf, sizeof mbuf, "Element: Mirroring - %d suspect(s), %d civilian(s).",
                 armed_s, unarmed_c);
        swat3_sim_push_radio(sim, mbuf);
      }
      return;
    }
    if (ocmd == SWAT3_ORDER_DEPLOY_C2) {
      if (!(sim->cmd_state.team_flags[tidx] & 4u) &&
          off->kit.util_counts[SWAT3_UTIL_SEMTEX] > 0u) {
        off->kit.util_counts[SWAT3_UTIL_SEMTEX]--;
        sim->cmd_state.team_flags[tidx] |= 4u;
        ai_breach_door_open(sim, d_door, dmid, 1);
      }
      return;
    }
    if (ocmd == SWAT3_ORDER_DEPLOY_SLUG) {
      if (!(sim->cmd_state.team_flags[tidx] & 4u)) {
        const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, off->kit.active_wpn);
        if (gun && gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS) {
          off->kit.muzzle_flash_ticks = gun->flash_mul > 0.f ? 1 : 0;
          emit_ai_gunshot(sim, off->kit.active_wpn, off->pos);
          sim->cmd_state.team_flags[tidx] |= 4u;
          ai_breach_door_open(sim, d_door, dmid, 0);
        }
      }
      return;
    }

    const int is_breach = (ocmd == SWAT3_ORDER_BREACH_CLEAR ||
                           ocmd == SWAT3_ORDER_BREACH_BANG ||
                           ocmd == SWAT3_ORDER_BREACH_GAS);
    if (is_breach && (d_door->locked || fabsf(d_door->target_deg) < 10.0f)) {
      const struct swat3_weapon *gun = swat3_weapon_get(&sim->weapons, off->kit.active_wpn);
      if (off->kit.util_counts[SWAT3_UTIL_SEMTEX] > 0u) {
        off->kit.util_counts[SWAT3_UTIL_SEMTEX]--;
        ai_breach_door_open(sim, d_door, dmid, 1);
        if (ocmd == SWAT3_ORDER_BREACH_BANG && off->kit.flashbangs > 0) {
          off->kit.flashbangs--;
          off->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)off->kit.flashbangs;
          ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 0);
        } else if (ocmd == SWAT3_ORDER_BREACH_GAS &&
                   off->kit.util_counts[SWAT3_UTIL_CSGAS] > 0u) {
          off->kit.util_counts[SWAT3_UTIL_CSGAS]--;
          ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 1);
        }
        return;
      } else if (gun && gun->gun_class == SWAT3_GUN_LOOSE_ROUNDS) {
        off->kit.muzzle_flash_ticks = gun->flash_mul > 0.f ? 1 : 0;
        emit_ai_gunshot(sim, off->kit.active_wpn, off->pos);
        ai_breach_door_open(sim, d_door, dmid, 0);
        if (ocmd == SWAT3_ORDER_BREACH_BANG && off->kit.flashbangs > 0) {
          off->kit.flashbangs--;
          off->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)off->kit.flashbangs;
          ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 0);
        } else if (ocmd == SWAT3_ORDER_BREACH_GAS &&
                   off->kit.util_counts[SWAT3_UTIL_CSGAS] > 0u) {
          off->kit.util_counts[SWAT3_UTIL_CSGAS]--;
          ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 1);
        }
        return;
      }
    }

    if (d_door->locked || (d_door->door_flags & SWAT3_DOOR_WEDGED)) {
      d_door->bang_pending = 0;
      if (!(sim->cmd_state.team_flags[tidx] & 2u)) {
        sim->cmd_state.team_flags[tidx] |= 2u;
        swat3_sim_push_radio(sim, (d_door->door_flags & SWAT3_DOOR_WEDGED)
                                  ? "Element: Door is wedged shut."
                                  : "Element: Door is locked.");
      }
      continue;
    }
    const int use_bang = (ocmd == SWAT3_ORDER_BANG_CLEAR || ocmd == SWAT3_ORDER_BREACH_BANG);
    const int use_gas = (ocmd == SWAT3_ORDER_GAS_CLEAR || ocmd == SWAT3_ORDER_BREACH_GAS);
    if (fabsf(d_door->max_deg) >= 10.0f && fabsf(d_door->target_deg) < 10.0f) {
      ai_set_door_open_target(d_door);
      if (order_is_active_clear(ocmd))
        sim->cmd_state.team_flags[tidx] &= (uint8_t)~2u;
      if (use_bang || use_gas)
        d_door->bang_pending = (uint8_t)(use_gas ? 2u : 1u);
    }
    float req_deg = fminf(60.0f, fabsf(d_door->max_deg) * 0.8f);
    if ((use_bang || use_gas) && d_door->bang_pending &&
        fabsf(d_door->open_deg) >= req_deg) {
      uint8_t ptype = d_door->bang_pending;
      d_door->bang_pending = 0u;
      if (ptype == 2u && off->kit.util_counts[SWAT3_UTIL_CSGAS] > 0u) {
        off->kit.util_counts[SWAT3_UTIL_CSGAS]--;
        ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 1);
      } else if (ptype == 1u && off->kit.flashbangs > 0) {
        off->kit.flashbangs--;
        off->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)off->kit.flashbangs;
        ai_throw_door_grenade(sim, off, d_door, (int)di, dmid, 0);
      }
    }
  }
}

static int ai_drop_visible(const struct swat3_sim *sim, struct swat3_vec3 pos,
                           struct swat3_vec3 drop)
{
  pos.y += 44.0f;
  drop.y += 12.0f;
  return ai_door_los(sim, pos, drop, -1);
}

static int ai_find_unsecured_drop(const struct swat3_sim *sim, struct swat3_vec3 pos,
                                  float max_dist)
{
  int best = -1;
  float best_d2 = max_dist * max_dist;
  for (size_t i = 0; i < sim->ndrops; i++) {
    const struct swat3_dropped_evidence *dr = &sim->drops[i];
    if (!dr->active || dr->secured ||
        !swat3_weapon_get(&sim->weapons, (swat3_weapon_id)dr->wpn) ||
        fabsf(dr->pos.y - pos.y) > 64.0f)
      continue;
    float dx = dr->pos.x - pos.x, dz = dr->pos.z - pos.z;
    float d2 = dx * dx + dz * dz;
    if (d2 < best_d2 && ai_drop_visible(sim, pos, dr->pos)) {
      best_d2 = d2;
      best = (int)i;
    }
  }
  return best;
}

static int ai_is_held_hostage(const struct swat3_sim *sim, size_t contact_idx)
{
  for (size_t k = 0; k < sim->nnpcs; k++) {
    if (k == contact_idx)
      continue;
    const struct swat3_npc *s = &sim->npcs[k];
    if (!s->active || s->role != SWAT3_ROLE_SUSPECT || s->friendly ||
        !s->armed || s->stun_sec > 0.0f || s->inj.gas_ticks > 0 ||
        s->state == SWAT3_NPC_CUFFED || s->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (s->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER &&
        s->ai_target_p1 == (uint8_t)(contact_idx + 1u))
      return 1;
  }
  return 0;
}

static int ai_find_grab_hostage(const struct swat3_sim *sim, size_t shooter_idx,
                                struct swat3_vec3 pos)
{
  int best = -1;
  float best_d2 = 140.0f * 140.0f;
  struct swat3_vec3 s_eye = { pos.x, pos.y + 52.0f, pos.z };
  for (size_t k = 0; k < sim->nnpcs; k++) {
    if (k == shooter_idx)
      continue;
    const struct swat3_npc *h = &sim->npcs[k];
    if (!h->active || !swat3_role_is_noncombatant(h->role) ||
        h->state == SWAT3_NPC_CUFFED || h->state == SWAT3_NPC_INCAPACITATED ||
        h->ai_mode == SWAT3_AI_MODE_HIDING || ai_is_held_hostage(sim, k))
      continue;
    if (fabsf(h->pos.y - pos.y) > 64.0f)
      continue;
    float dx = h->pos.x - pos.x, dz = h->pos.z - pos.z;
    float d2 = dx * dx + dz * dz;
    if (d2 < best_d2 &&
        ai_door_los(sim, s_eye, (struct swat3_vec3){ h->pos.x, h->pos.y + 44.0f, h->pos.z }, -1)) {
      best_d2 = d2;
      best = (int)k;
    }
  }
  return best;
}

static int ai_nearest_swat_pos(const struct swat3_sim *sim, struct swat3_vec3 ref,
                               struct swat3_vec3 *out_pos, float *out_dist)
{
  int found = 0;
  float best_d = 1e9f;
  struct swat3_vec3 best_pos = ref;
  const int tdm = sim->mp.active_slots > 0u &&
                  sim->mp.gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH;
  if (sim->player.health > 0 && (!tdm || sim->mp.slots[0].team == 0u)) {
    float d = dist_xz(ref, sim->player.pos);
    best_d = d;
    best_pos = sim->player.pos;
    found = 1;
  }
  for (size_t k = 0; k < sim->nnpcs; k++) {
    const struct swat3_npc *o = &sim->npcs[k];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED || o->health <= 0 ||
        (tdm && !o->friendly))
      continue;
    float d = dist_xz(ref, o->pos);
    if (d < best_d) {
      best_d = d;
      best_pos = o->pos;
      found = 1;
    }
  }
  if (out_pos) *out_pos = best_pos;
  if (out_dist) *out_dist = best_d;
  return found;
}

static int ai_watched_by_swat(const struct swat3_sim *sim, const struct swat3_npc *n)
{
  struct swat3_vec3 n_eye = { n->pos.x, n->pos.y + 44.0f, n->pos.z };
  if (sim->player.health > 0 && fabsf(sim->player.pos.y - n->pos.y) <= 72.0f) {
    float dx = n->pos.x - sim->player.pos.x, dz = n->pos.z - sim->player.pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    if (d <= 180.0f) {
      float fx = cosf(sim->player.yaw_rad), fz = sinf(sim->player.yaw_rad);
      float dot = (d > 1.0f) ? (dx * fx + dz * fz) / d : 1.0f;
      struct swat3_vec3 p_eye = {
        sim->player.pos.x,
        sim->player.pos.y + (sim->player.crouched ? 38.0f : 58.0f),
        sim->player.pos.z
      };
      if (dot >= 0.45f && ai_door_los(sim, p_eye, n_eye, -1))
        return 1;
    }
  }
  for (size_t k = 0; k < sim->nnpcs; k++) {
    const struct swat3_npc *o = &sim->npcs[k];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED || o->health <= 0 ||
        fabsf(o->pos.y - n->pos.y) > 72.0f)
      continue;
    float dx = n->pos.x - o->pos.x, dz = n->pos.z - o->pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    if (d <= 180.0f) {
      float fx = cosf(o->yaw_rad), fz = sinf(o->yaw_rad);
      float dot = (d > 1.0f) ? (dx * fx + dz * fz) / d : 1.0f;
      if (dot >= 0.45f && ai_door_los(sim, swat3_sim_officer_eye(o), n_eye, -1))
        return 1;
    }
  }
  return 0;
}

static void ai_clear_reroute(struct swat3_sim *sim, size_t npc_idx)
{
  if (npc_idx < SWAT3_MAX_NPCS) {
    sim->npc_reroute_mask[npc_idx] = 0u;
    sim->npc_reroute_cell[npc_idx] = 0u;
  }
}

static int ai_walk_away(struct swat3_sim *sim, struct swat3_npc *n,
                        struct swat3_vec3 threat_pos, float speed)
{
  if (n->inj.leg_injury > 0)
    speed *= 1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f);
  float cur_threat_d = dist_xz(n->pos, threat_pos);
  float dx = n->pos.x - threat_pos.x;
  float dz = n->pos.z - threat_pos.z;
  float len = sqrtf(dx * dx + dz * dz);
  float ux = (len > 1.0f) ? (dx / len) : cosf(n->yaw_rad);
  float uz = (len > 1.0f) ? (dz / len) : sinf(n->yaw_rad);
  float best_door_score = 1e9f;
  float best_dx = 0.0f, best_dz = 0.0f;
  int have_door = 0;
  for (size_t di = 0; di < sim->ndoors; di++) {
    struct swat3_door *ud = &sim->doors[di];
    if (swat3_door_is_deleted(ud) || swat3_door_is_trigger_only(ud) ||
        ud->locked || (ud->door_flags & SWAT3_DOOR_WEDGED))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, ud);
    if (fabsf(dmid.y - n->pos.y) > 72.f)
      continue;
    float d_me = dist_xz(n->pos, dmid);
    if (d_me <= 64.f && fabsf(ud->max_deg) >= 10.f && fabsf(ud->target_deg) < 10.f)
      ai_set_door_open_target(ud);
    if (d_me > 24.0f && d_me <= 260.0f &&
        dist_xz(dmid, threat_pos) > cur_threat_d + 16.0f &&
        d_me < best_door_score) {
      best_door_score = d_me;
      best_dx = (dmid.x - n->pos.x) / d_me;
      best_dz = (dmid.z - n->pos.z) / d_me;
      have_door = 1;
    }
  }
  if (have_door) {
    float bx = ux * 0.45f + best_dx * 0.55f;
    float bz = uz * 0.45f + best_dz * 0.55f;
    float bl = sqrtf(bx * bx + bz * bz);
    if (bl > 1e-4f) {
      ux = bx / bl;
      uz = bz / bl;
    }
  }
  static const float k_esc[11] = {
    0.0f, 0.383972f, -0.383972f, 0.785398f, -0.785398f,
    1.25664f, -1.25664f, 1.74533f, -1.74533f, 2.35619f, -2.35619f
  };
  const float max_down = (n->role == SWAT3_ROLE_OFFICER) ? 18.0f : 36.0f;
  for (int t = 0; t < 11; t++) {
    float c = cosf(k_esc[t]), s = sinf(k_esc[t]);
    float rx = ux * c - uz * s;
    float rz = ux * s + uz * c;
    struct swat3_vec3 next_pos = n->pos;
    if (swat3_sim_walk_ai(sim, &next_pos, rx * speed, rz * speed, max_down) &&
        (n->role != SWAT3_ROLE_SUSPECT || swat3_sim_wall_clearance_ok(sim, n->pos, next_pos, 16.0f))) {
      n->pos = next_pos;
      ai_turn_toward_yaw(n, direction_angle(rz, rx), 0.72f);
      if (n->role == SWAT3_ROLE_SUSPECT && !n->friendly) {
        for (size_t k = 0; k < sim->nnpcs; k++) {
          struct swat3_npc *ally = &sim->npcs[k];
          if (ally == n || !ally->active || ally->role != SWAT3_ROLE_SUSPECT ||
              ally->friendly || ally->state >= SWAT3_NPC_SURRENDERING || !ally->armed)
            continue;
          if (fabsf(ally->pos.y - n->pos.y) <= 72.f &&
              dist_xz(n->pos, ally->pos) <= 180.0f) {
            if (ally->state < SWAT3_NPC_ALERTED)
              ally->state = SWAT3_NPC_ALERTED;
            sim->npc_alert_pos[k] = threat_pos;
            sim->npc_has_alert[k] = 1u;
            sim->npc_alert_kind[k] = 0u;
            ai_clear_reroute(sim, k);
          }
        }
      }
      return 1;
    }
  }
  return 0;
}

static float ai_suspect_shot_spread(const struct swat3_sim *sim, const struct swat3_npc *n,
                                    const struct swat3_weapon *sgun, uint8_t burst_idx)
{
  if (sgun && (sgun->zoom >= 2.0f || ai_icontains(sgun->key, "win70")))
    return 0.002f;
  const int diff_on = swat3_sim_difficulty_active(sim);
  const int diff = swat3_sim_get_difficulty(sim);
  float diff_mul = !diff_on ? 1.0f
                 : (diff == 0) ? 1.45f : (diff == 1) ? 1.0f : (diff == 2) ? 0.72f : 0.55f;
  int marks = 5;
  if (n->char_id[0]) {
    int ci = swat3_roster_find_char(&sim->roster, n->char_id);
    if (ci >= 0) {
      int mmod = !diff_on ? 0
               : (diff == 0) ? sim->ballistics.cfg.easy_suspect_mark_mod
               : (diff >= 2) ? sim->ballistics.cfg.hard_suspect_mark_mod : 0;
      marks = (int)sim->roster.chars[ci].marksmanship + mmod;
      if (marks < 0) marks = 0;
      else if (marks > 10) marks = 10;
    }
  }
  float base = 0.048f - 0.0032f * (float)marks;
  float spread = base * diff_mul * (n->crouched ? 0.75f : 1.0f) *
                 (1.0f + 0.006f * (float)n->inj.arm_injury);
  if (burst_idx > 0u)
    spread += 0.006f * (float)burst_idx;
  return spread;
}

static int ai_friendly_suspect_blocking(const struct swat3_sim *sim, size_t self_idx,
                                        struct swat3_vec3 n_eye, struct swat3_vec3 tgt_eye)
{
  const int tdm_sus = sim->mp.active_slots > 0u &&
                      sim->mp.gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH;
  for (size_t m = 0; m < sim->nnpcs; m++) {
    if (m == self_idx)
      continue;
    const struct swat3_npc *ally = &sim->npcs[m];
    const int same_side_ally = (ally->role == SWAT3_ROLE_SUSPECT && !ally->friendly) ||
                              (tdm_sus && ally->role == SWAT3_ROLE_OFFICER && !ally->friendly);
    if (!ally->active || ally->state == SWAT3_NPC_INCAPACITATED ||
        (!swat3_role_is_noncombatant(ally->role) && !same_side_ally))
      continue;
    if (ai_seg_hits_cylinder(n_eye, tgt_eye, ally->pos))
      return 1;
  }
  return 0;
}

static int ai_seek_lateral_cover(struct swat3_sim *sim, struct swat3_npc *n,
                                 size_t idx, struct swat3_vec3 target,
                                 struct swat3_vec3 tgt_eye, float step_spd)
{
  static const float k_probe[4] = {16.0f, 28.0f, 56.0f, 88.0f};
  float dx = target.x - n->pos.x;
  float dz = target.z - n->pos.z;
  float d = hypotf(dx, dz);
  if (d <= 0.01f)
    return 0;
  float ux = dx / d;
  float uz = dz / d;

  const int first_s = (idx & 1u) ? 1 : -1;
  int blocked[2] = {0, 0};
  for (size_t k = 0; k < sizeof k_probe / sizeof k_probe[0]; k++) {
    for (int pass = 0; pass < 2; pass++) {
      if (blocked[pass])
        continue;
      const int dir_s = (pass == 0) ? first_s : -first_s;
      float lx = -uz * (float)dir_s;
      float lz = ux * (float)dir_s;
      struct swat3_vec3 probe = n->pos;
      if (!swat3_sim_walk_ai(sim, &probe, lx * k_probe[k], lz * k_probe[k], 36.0f))
        continue;
      struct swat3_vec3 probe_eye = probe;
      probe_eye.y += n->crouched ? 36.0f : 60.0f;
      if (!ai_door_los(sim, probe_eye, tgt_eye, -1)) {
        struct swat3_vec3 next_pos = n->pos;
        if (swat3_sim_walk_ai(sim, &next_pos, lx * step_spd, lz * step_spd, 36.0f) &&
            swat3_sim_wall_clearance_ok(sim, n->pos, next_pos, 18.0f)) {
          n->pos = next_pos;
          return 1;
        }
        blocked[pass] = 1;
      }
    }
  }
  /* swat3_tactical_graph_find_cover already verifies same-floor elevation,
     static occlusion at crouch height, and a wall/floor-clear direct corridor
     (patrol_step_clear), matching the single-step contract of k_probe above. */
  struct swat3_vec3 cpos;
  if (sim->tac_graph && sim->tac_graph->nnodes > 0 &&
      swat3_tactical_graph_find_cover(sim->tac_graph, sim, n->pos, tgt_eye, 240.0f, &cpos)) {
    const float cd = dist_xz(n->pos, cpos);
    const float step = fminf(step_spd, cd);
    if (cd > 1e-4f) {
      struct swat3_vec3 next_pos = n->pos;
      if (swat3_sim_walk_ai(sim, &next_pos, ((cpos.x - n->pos.x) / cd) * step,
                            ((cpos.z - n->pos.z) / cd) * step, 36.0f) &&
          swat3_sim_wall_clearance_ok(sim, n->pos, next_pos, 18.0f)) {
        n->pos = next_pos;
        if (!n->crouched) {
          const struct swat3_vec3 stand_eye = {n->pos.x, n->pos.y + 60.0f, n->pos.z};
          const struct swat3_vec3 crouch_eye = {n->pos.x, n->pos.y + 36.0f, n->pos.z};
          if (swat3_sa_segment_clear(&sim->sa, &sim->scn, stand_eye, tgt_eye) &&
              !swat3_sa_segment_clear(&sim->sa, &sim->scn, crouch_eye, tgt_eye))
            n->crouched = 1u;
        }
        return 1;
      }
    }
  }
  return 0;
}

static float ai_suspect_pick_patrol_yaw(const struct swat3_sim *sim, const struct swat3_npc *n,
                                        size_t idx, float speed)
{
  static const float k_turn[8] = {
    0.785398f, -0.785398f, 1.570796f, -1.570796f,
    2.356194f, -2.356194f, 3.141593f, 0.0f
  };
  float coord_sum = n->pos.x + n->pos.z;
  uint32_t coord_hash = 0u;
  if (isfinite(coord_sum)) {
    float f = floorf(coord_sum);
    if (f < -2147483520.0f) f = -2147483520.0f;
    else if (f > 2147483520.0f) f = 2147483520.0f;
    coord_hash = (uint32_t)(int32_t)f;
  }
  uint32_t h = ai_hash_u32((uint32_t)sim->tick, (uint32_t)idx, coord_hash);
  int flip = (h & 1u) ? -1 : 1;
  float best_yaw = n->yaw_rad + 1.570796f * (float)flip;
  float best_score = -1e9f;
  struct swat3_vec3 dm = n->pos;
  int have_door = ai_nearest_doorway_pos(sim, n->pos, 260.0f, &dm);
  float door_ux = 0.0f, door_uz = 0.0f;
  if (have_door) {
    float dl = dist_xz(n->pos, dm);
    if (dl > 1.0f) {
      door_ux = (dm.x - n->pos.x) / dl;
      door_uz = (dm.z - n->pos.z) / dl;
    } else {
      have_door = 0;
    }
  }
  for (int t = 0; t < 8; t++) {
    float cand = n->yaw_rad + k_turn[t] * (float)flip;
    float ux = cosf(cand), uz = sinf(cand);
    struct swat3_vec3 probe = n->pos;
    if (!swat3_sim_walk_ai(sim, &probe, ux * (speed * 8.0f), uz * (speed * 8.0f), 36.0f))
      continue;
    float sc = (t == 7) ? -0.35f : 1.0f;
    if (have_door)
      sc += 0.65f * (ux * door_ux + uz * door_uz);
    if (sc > best_score) {
      best_score = sc;
      best_yaw = cand;
    }
  }
  return direction_angle(sinf(best_yaw), cosf(best_yaw));
}

static int ai_suspect_react_ticks(const struct swat3_sim *sim, const struct swat3_npc *n,
                                  float dist, int just_unhid)
{
  int diff = swat3_sim_get_difficulty(sim);
  float sec = sim->ballistics.cfg.suspect_fire_delay[diff <= 2 ? diff : 2];
  if (sec <= 0.05f)
    sec = (diff == 0) ? 2.5f : (diff == 1) ? 1.0f : 0.5f;
  if (diff >= 3)
    sec *= 0.70f;
  float r_short = sim->ballistics.cfg.suspect_react_range_short;
  float r_med = sim->ballistics.cfg.suspect_react_range_med;
  if (r_short <= 10.f) r_short = 250.f;
  if (r_med <= r_short) r_med = 750.f;
  if (dist > r_med)
    sec *= 1.50f;
  else if (dist > r_short)
    sec *= 1.25f;
  if (n->ai_mode == SWAT3_AI_MODE_BARRICADED)
    sec *= 0.65f;
  if (just_unhid)
    sec += 0.35f;
  long ticks = lroundf(sec * 30.0f);
  if (ticks < 6) ticks = 6;
  else if (ticks > 150) ticks = 150;
  return (int)ticks;
}

static int ai_suspect_fire_cooldown(const struct swat3_sim *sim, const struct swat3_npc *n,
                                    const struct swat3_weapon *sgun)
{
  if (!swat3_sim_difficulty_active(sim))
    return 35 + (35 * (int)n->inj.arm_injury * 60) / 10000;
  int diff = swat3_sim_get_difficulty(sim);
  float mult = sim->ballistics.cfg.fire_delay_mult[diff <= 2 ? diff : 2];
  if (mult <= 0.1f)
    mult = (diff == 0) ? 5.0f : (diff == 1) ? 2.0f : 1.0f;
  if (diff >= 3)
    mult *= 0.85f;
  float fd = (sgun && sgun->fire_delay > 0.05f) ? sgun->fire_delay : 0.40f;
  if (fd < 0.15f) fd = 0.15f;
  else if (fd > 1.50f) fd = 1.50f;
  int marks = 5;
  if (n->char_id[0]) {
    int ci = swat3_roster_find_char(&sim->roster, n->char_id);
    if (ci >= 0) {
      int mmod = (diff == 0) ? sim->ballistics.cfg.easy_suspect_mark_mod
               : (diff >= 2) ? sim->ballistics.cfg.hard_suspect_mark_mod : 0;
      marks = (int)sim->roster.chars[ci].marksmanship + mmod;
      if (marks < 0) marks = 0; else if (marks > 10) marks = 10;
    }
  }
  float mscale = 1.25f - 0.04f * (float)marks;
  long base_cd = lroundf(fd * mult * mscale * 30.0f);
  if (base_cd < 12) base_cd = 12;
  else if (base_cd > 180) base_cd = 180;
  return (int)(base_cd + (base_cd * (long)n->inj.arm_injury * 60L) / 10000L);
}

static const char *officer_callsign(int eff_slot)
{
  static const char *const k_names[5] = {
    "Element", "Red 1", "Red 2", "Blue 1", "Blue 2"
  };
  return (eff_slot >= 1 && eff_slot <= 4) ? k_names[eff_slot] : "Element";
}

static int officer_overlaps_peer(const struct swat3_sim *sim, size_t self_idx,
                                 struct swat3_vec3 pos, float min_dist)
{
  const float min_d2 = min_dist * min_dist;
  for (size_t k = 0; k < sim->nnpcs; k++) {
    if (k == self_idx)
      continue;
    const struct swat3_npc *o = &sim->npcs[k];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED || fabsf(o->pos.y - pos.y) > 36.0f)
      continue;
    float dx = pos.x - o->pos.x, dz = pos.z - o->pos.z;
    if (dx * dx + dz * dz < min_d2)
      return 1;
  }
  return 0;
}

static void ai_apply_officer_separation(struct swat3_sim *sim, size_t self_idx,
                                        struct swat3_npc *off, int officer_slot)
{
  float rx = 0.0f, rz = 0.0f;
  for (size_t k = 0; k < sim->nnpcs; k++) {
    if (k == self_idx)
      continue;
    const struct swat3_npc *o = &sim->npcs[k];
    if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
        o->state == SWAT3_NPC_INCAPACITATED || fabsf(o->pos.y - off->pos.y) > 36.0f)
      continue;
    float dx = off->pos.x - o->pos.x, dz = off->pos.z - o->pos.z;
    float d = hypotf(dx, dz);
    if (d >= 27.0f)
      continue;
    if (d < 1.0f) {
      float a = (float)(officer_slot + 1) * 1.5707963f + 0.35f;
      rx += cosf(a) * 1.2f;
      rz += sinf(a) * 1.2f;
    } else {
      float push = (27.0f - d) * 0.08f;
      if (push > 1.2f) push = 1.2f;
      rx += (dx / d) * push;
      rz += (dz / d) * push;
    }
  }
  float rl = hypotf(rx, rz);
  if (rl > 0.14f) {
    if (rl > 1.2f) { rx = (rx / rl) * 1.2f; rz = (rz / rl) * 1.2f; }
    struct swat3_vec3 cand = off->pos;
    if (swat3_sim_walk_ai(sim, &cand, rx, rz, 18.0f) &&
        fabsf(cand.y - off->pos.y) <= 18.0f)
      off->pos = cand;
  }
}

static int ai_sa_sound_bearing(const struct swat3_sim *sim, struct swat3_vec3 listener,
                               float *out_yaw)
{
  float best_db = -1e9f;
  struct swat3_vec3 best_dir = {0};
  int found = 0;

  for (size_t k = 0; k < sim->nnpcs; k++) {
    const struct swat3_npc *c = &sim->npcs[k];
    if (!c->active || c->role == SWAT3_ROLE_OFFICER ||
        c->state == SWAT3_NPC_CUFFED || c->state == SWAT3_NPC_INCAPACITATED ||
        c->state == SWAT3_NPC_SURRENDERING)
      continue;
    enum swat3_sa_event_kind ek;
    if (c->state == SWAT3_NPC_ENGAGING && c->fire_cooldown > 0)
      ek = SWAT3_SA_GUNSHOT_UNSUPPRESSED;
    else if (c->ai_mode == SWAT3_AI_MODE_FLEEING || c->ai_mode == SWAT3_AI_MODE_REARMING)
      ek = SWAT3_SA_FOOTSTEP_RUN;
    else if (c->state == SWAT3_NPC_PATROL ||
             (c->state == SWAT3_NPC_ALERTED &&
              (c->starting_mode == 2u || c->starting_mode == 3u)))
      ek = SWAT3_SA_FOOTSTEP_STEALTH;
    else
      continue;
    struct swat3_sa_hearing h;
    swat3_sa_propagate(&sim->sa, ek, c->pos, listener, 0, &h);
    if (h.heard && h.perceived_db > best_db &&
        fabsf(h.arrival_dir.x) + fabsf(h.arrival_dir.z) > 0.01f) {
      best_db = h.perceived_db;
      best_dir = h.arrival_dir;
      found = 1;
    }
  }

  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d))
      continue;
    if (fabsf(d->open_deg - d->target_deg) <= 1.5f)
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, d);
    struct swat3_sa_hearing h;
    swat3_sa_propagate(&sim->sa, SWAT3_SA_DOOR, dmid, listener, 0, &h);
    if (h.heard && h.perceived_db > best_db &&
        fabsf(h.arrival_dir.x) + fabsf(h.arrival_dir.z) > 0.01f) {
      best_db = h.perceived_db;
      best_dir = h.arrival_dir;
      found = 1;
    }
  }

  if (found && out_yaw)
    *out_yaw = direction_angle(best_dir.z, best_dir.x);
  return found;
}

static void ai_orient_officer_sector(const struct swat3_sim *sim, struct swat3_npc *off,
                                     int officer_slot, enum swat3_tac_order ocmd,
                                     int hint_door)
{
  if (ocmd == SWAT3_ORDER_COVER_HOLD)
    return;

  float snd_yaw = 0.0f;
  if (ai_sa_sound_bearing(sim, off->pos, &snd_yaw)) {
    ai_turn_toward_yaw(off, snd_yaw, 0.75f);
    off->pitch_rad = 0.0f;
    return;
  }

  struct swat3_vec3 o_eye = { off->pos.x, off->pos.y + 56.0f, off->pos.z };
  if (order_is_door_tactic(ocmd) && ai_valid_door_idx(sim, hint_door)) {
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, &sim->doors[hint_door]);
    if (officer_slot == 3) {
      /* Blue 2 covers rear security opposite the threshold when stacked */
      if (dist_xz(off->pos, dmid) > 2.0f)
        ai_turn_toward_yaw(off, direction_angle(off->pos.z - dmid.z, off->pos.x - dmid.x), 0.24f);
    } else if (dist_xz(off->pos, dmid) > 2.0f) {
      ai_turn_toward_yaw(off, direction_angle(dmid.z - off->pos.z, dmid.x - off->pos.x), 0.24f);
    }
    return;
  }

  /* Blue 2 (slot 3) watches rear security ("our six") along the squad trail */
  if (officer_slot == 3) {
    float rx = off->pos.x - sim->player.pos.x;
    float rz = off->pos.z - sim->player.pos.z;
    if (hypotf(rx, rz) > 6.0f)
      ai_turn_toward_yaw(off, direction_angle(rz, rx), 0.24f);
    else
      ai_turn_toward_yaw(off, sim->player.yaw_rad + 3.14159265f, 0.24f);
    return;
  }

  /* Red 1, Red 2, Blue 1 cover nearby doorways/portals in LOS via sim->sa / doors */
  int best_rank = (officer_slot == 1) ? 1 : 0;
  float d0 = 260.0f, d1 = 260.0f;
  struct swat3_vec3 p0 = {0}, p1 = {0};
  int nfound = 0;
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (swat3_door_is_deleted(d) || swat3_door_is_trigger_only(d) ||
        fabsf(d->hinge.y - off->pos.y) > 72.0f)
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, d);
    float dd = dist_xz(off->pos, dmid);
    if (dd < 14.0f || dd > 240.0f)
      continue;
    if (!ai_door_los(sim, o_eye, (struct swat3_vec3){ dmid.x, dmid.y + 44.0f, dmid.z }, (int)di))
      continue;
    if (dd < d0) {
      d1 = d0; p1 = p0;
      d0 = dd; p0 = dmid;
      nfound++;
    } else if (dd < d1) {
      d1 = dd; p1 = dmid;
      nfound++;
    }
  }
  if (nfound > 0) {
    struct swat3_vec3 pick = (best_rank == 1 && nfound >= 2) ? p1 : p0;
    ai_turn_toward_yaw(off, direction_angle(pick.z - off->pos.z, pick.x - off->pos.x), 0.24f);
  } else {
    ai_turn_toward_yaw(off, sim->player.yaw_rad, 0.24f);
  }
}

static int ai_seg_walkable_clear(const struct swat3_sim *sim,
                                  struct swat3_vec3 a, struct swat3_vec3 b,
                                  int ignore_door)
{
  float dx = b.x - a.x, dz = b.z - a.z, dist = hypotf(dx, dz);
  if (!isfinite(a.x) || !isfinite(a.y) || !isfinite(a.z) ||
      !isfinite(b.x) || !isfinite(b.y) || !isfinite(b.z) ||
      !isfinite(dx) || !isfinite(dz) || !isfinite(dist) ||
      dist > 4096.0f || fabsf(b.y - a.y) > 96.0f ||
      !swat3_sim_segment_has_floor(sim, a, b, 36.0f))
    return 0;
  int steps = dist > 1.0f ? (int)ceilf(dist / 16.0f) : 1;
  if (steps < 1) steps = 1;
  struct swat3_vec3 cur = a;
  for (int s = 1; s <= steps; s++) {
    float t = (float)s / (float)steps;
    float nx = a.x + dx * t, nz = a.z + dz * t;
    struct swat3_vec3 prev = cur;
    if (!swat3_sim_walk_ai(sim, &cur, nx - cur.x, nz - cur.z, 36.0f) ||
        ai_crosses_locked_door(sim, prev, cur) ||
        swat3_sim_segment_blocked_by_wall(sim, prev, cur))
      return 0;
    float sdx = cur.x - prev.x, sdy = cur.y - prev.y, sdz = cur.z - prev.z;
    struct swat3_vec3 d0 = {
        s > 1 ? prev.x - sdx * 0.05f : prev.x,
        (s > 1 ? prev.y - sdy * 0.05f : prev.y) + 52.f,
        s > 1 ? prev.z - sdz * 0.05f : prev.z,
    };
    struct swat3_vec3 d1 = {
        s < steps ? cur.x + sdx * 0.05f : cur.x,
        (s < steps ? cur.y + sdy * 0.05f : cur.y) + 52.f,
        s < steps ? cur.z + sdz * 0.05f : cur.z,
    };
    if (!ai_door_los(sim, d0, d1, ignore_door))
      return 0;
  }
  return fabsf(b.y - cur.y) <= 15.0f;
}

static int ai_door_open_for_route(const struct swat3_door *dd)
{
  return !swat3_door_is_deleted(dd) && !swat3_door_is_trigger_only(dd) &&
         !dd->locked && !(dd->door_flags & SWAT3_DOOR_WEDGED) &&
         (fabsf(dd->max_deg) < 10.f ||
          fabsf(dd->open_deg) >= fminf(25.f, 0.5f * fabsf(dd->max_deg)));
}

struct ai_route_cache {
  struct swat3_vec3 from;
  uint8_t has_from;
  uint8_t csr_ready;
  uint8_t dead_cell[SWAT3_SA_MAX_CELLS];
  uint16_t cell_head[SWAT3_SA_MAX_CELLS + 1];
  uint16_t adj_portal[2 * SWAT3_SA_MAX_PORTALS];
  uint8_t adj_dir[2 * SWAT3_SA_MAX_PORTALS];
};

static void ai_route_csr_build(const struct swat3_sim *sim,
                               uint16_t cell_head[SWAT3_SA_MAX_CELLS + 1],
                               uint16_t adj_portal[2 * SWAT3_SA_MAX_PORTALS],
                               uint8_t adj_dir[2 * SWAT3_SA_MAX_PORTALS])
{
  const int nc = sim->sa.ncells;
  for (int c = 0; c <= nc; c++)
    cell_head[c] = 0u;
  for (int pi = 0; pi < sim->sa.nportals; pi++) {
    const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
    if (pr->cell_a >= 0 && pr->cell_a < nc)
      cell_head[pr->cell_a + 1]++;
    if (pr->cell_b >= 0 && pr->cell_b < nc)
      cell_head[pr->cell_b + 1]++;
  }
  for (int c = 1; c <= nc; c++)
    cell_head[c] = (uint16_t)(cell_head[c] + cell_head[c - 1]);
  uint16_t fill[SWAT3_SA_MAX_CELLS];
  for (int c = 0; c < nc; c++)
    fill[c] = cell_head[c];
  for (int pi = 0; pi < sim->sa.nportals; pi++) {
    const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
    if (pr->cell_a >= 0 && pr->cell_a < nc) {
      uint16_t idx = fill[pr->cell_a]++;
      adj_portal[idx] = (uint16_t)pi;
      adj_dir[idx] = 0u;
    }
    if (pr->cell_b >= 0 && pr->cell_b < nc) {
      uint16_t idx = fill[pr->cell_b]++;
      adj_portal[idx] = (uint16_t)pi;
      adj_dir[idx] = 1u;
    }
  }
}

static int ai_has_walkable_route_cached(const struct swat3_sim *sim,
                                        struct swat3_vec3 from, struct swat3_vec3 to,
                                        struct ai_route_cache *cache)
{
  if (ai_seg_walkable_clear(sim, from, to, -1))
    return 1;
  struct swat3_vec3 pivots[8] = {
    {from.x, from.y, to.z}, {to.x, from.y, from.z}
  };
  int npivots = 2;
  const float distance = dist_xz(from, to);
  if (distance > 24.f) {
    const float px = -(to.z - from.z) / distance;
    const float pz = (to.x - from.x) / distance;
    const float offsets[3] = {48.f, 96.f, 148.f};
    for (int k = 0; k < 3; k++) {
      for (int side = -1; side <= 1; side += 2) {
        pivots[npivots++] = (struct swat3_vec3){
          (from.x + to.x) * .5f + side * px * offsets[k], from.y,
          (from.z + to.z) * .5f + side * pz * offsets[k]};
      }
    }
  }
  for (int k = 0; k < npivots; k++) {
    struct swat3_vec3 piv = pivots[k];
    if (swat3_sim_walk_ai(sim, &piv, 0.f, 0.f, 36.f) &&
        ai_seg_walkable_clear(sim, from, piv, -1) &&
        ai_seg_walkable_clear(sim, piv, to, -1))
      return 1;
  }
  for (size_t di = 0; di < sim->ndoors; di++) {
    const struct swat3_door *dd = &sim->doors[di];
    if (!ai_door_open_for_route(dd))
      continue;
    struct swat3_vec3 dmid = swat3_door_midpoint(sim, dd);
    if (fabsf(dmid.y - from.y) > 72.f || dist_xz(from, dmid) > 700.f)
      continue;
    float vx = dd->latch.x - dd->hinge.x, vz = dd->latch.z - dd->hinge.z;
    float vl = hypotf(vx, vz);
    if (vl < 8.f)
      continue;
    float nx = -vz / vl, nz = vx / vl;
    float side = (from.x - dmid.x) * nx + (from.z - dmid.z) * nz;
    float sgn = side >= 0.f ? 1.f : -1.f;
    const float nears[2] = {24.f, vl + 24.f};
    for (int ni = 0; ni < 2; ni++) {
      struct swat3_vec3 near_pt = {dmid.x + nx * sgn * nears[ni], dmid.y, dmid.z + nz * sgn * nears[ni]};
      struct swat3_vec3 far_pt = {dmid.x - nx * sgn * 24.f, dmid.y, dmid.z - nz * sgn * 24.f};
      if (swat3_sim_walk_ai(sim, &near_pt, 0.f, 0.f, 36.f) &&
          swat3_sim_walk_ai(sim, &far_pt, 0.f, 0.f, 36.f) &&
          ai_seg_walkable_clear(sim, from, near_pt, -1) &&
          ai_seg_walkable_clear(sim, near_pt, far_pt, -1) &&
          ai_seg_walkable_clear(sim, far_pt, to, -1))
        return 1;
    }
  }
  if (sim->sa.ncells > 1 && sim->sa.ncells <= SWAT3_SA_MAX_CELLS &&
      sim->sa.nportals > 0 && sim->sa.nportals <= SWAT3_SA_MAX_PORTALS) {
    const int nc = sim->sa.ncells;
    int c_from = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){from.x, from.y + 38.f, from.z});
    int c_to = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){to.x, to.y + 38.f, to.z});
    if (c_from >= 0 && c_from < nc && c_to >= 0 && c_to < nc &&
        !(cache && cache->has_from &&
          cache->from.x == from.x && cache->from.y == from.y && cache->from.z == from.z &&
          cache->dead_cell[c_to])) {
      uint16_t local_head[SWAT3_SA_MAX_CELLS + 1];
      uint16_t local_portal[2 * SWAT3_SA_MAX_PORTALS];
      uint8_t local_dir[2 * SWAT3_SA_MAX_PORTALS];
      const uint16_t *cell_head;
      const uint16_t *adj_portal;
      const uint8_t *adj_dir;
      if (cache) {
        if (!cache->csr_ready) {
          ai_route_csr_build(sim, cache->cell_head, cache->adj_portal, cache->adj_dir);
          cache->csr_ready = 1u;
        }
        cell_head = cache->cell_head;
        adj_portal = cache->adj_portal;
        adj_dir = cache->adj_dir;
      } else {
        ai_route_csr_build(sim, local_head, local_portal, local_dir);
        cell_head = local_head;
        adj_portal = local_portal;
        adj_dir = local_dir;
      }
      struct { int cell; struct swat3_vec3 ref; } queue[SWAT3_SA_ROUTE_STATES] = {
        {c_from, from}
      };
      uint8_t seen_dir[2 * SWAT3_SA_MAX_PORTALS] = {0};
      uint8_t cell_reached[SWAT3_SA_MAX_CELLS] = {0};
      cell_reached[c_from] = 1u;
      int queue_overflow = 0;
      int head = 0, tail = 1;
      while (head < tail) {
        int u = queue[head].cell;
        struct swat3_vec3 u_ref = queue[head++].ref;
        for (uint16_t ei = cell_head[u]; ei < cell_head[u + 1]; ei++) {
          int pi = (int)adj_portal[ei];
          int dir = (int)adj_dir[ei];
          if (seen_dir[pi * 2 + dir] == 3u)
            continue;
          const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
          int v = dir == 0 ? pr->cell_b : pr->cell_a;
          if (v < 0 || v >= nc)
            continue;
          struct swat3_vec3 ppos = sa_portal_floor_pos(sim, pr, u_ref.y);
          if (fabsf(ppos.y - u_ref.y) > 96.f)
            continue;
          uint8_t mask = 3u;
          struct swat3_vec3 next_ref;
          const struct swat3_door *dd =
              (pr->door_idx >= 0 && (size_t)pr->door_idx < sim->ndoors)
                  ? &sim->doors[pr->door_idx] : NULL;
          if (dd && !swat3_door_is_deleted(dd) && !swat3_door_is_trigger_only(dd)) {
            if (!ai_door_open_for_route(dd))
              continue;
            float vx = dd->latch.x - dd->hinge.x, vz = dd->latch.z - dd->hinge.z;
            float vl = hypotf(vx, vz);
            if (vl < 8.f)
              continue;
            struct swat3_vec3 dmid = swat3_door_midpoint(sim, dd);
            float nx = -vz / vl, nz = vx / vl;
            float sgn = ((u_ref.x - dmid.x) * nx + (u_ref.z - dmid.z) * nz) >= 0.f
                        ? 1.f : -1.f;
            mask = (sgn > 0.f) ? 1u : 2u;
            if (seen_dir[pi * 2 + dir] & mask)
              continue;
            struct swat3_vec3 far_pt = {
              dmid.x - nx * sgn * 24.f, dmid.y, dmid.z - nz * sgn * 24.f};
            const float nears[2] = {24.f, vl + 24.f};
            int door_ok = 0;
            for (int ni = 0; ni < 2 && !door_ok; ni++) {
              struct swat3_vec3 near_pt = {
                dmid.x + nx * sgn * nears[ni], dmid.y, dmid.z + nz * sgn * nears[ni]};
              struct swat3_vec3 fp = far_pt;
              if (swat3_sim_walk_ai(sim, &near_pt, 0.f, 0.f, 36.f) &&
                  swat3_sim_walk_ai(sim, &fp, 0.f, 0.f, 36.f) &&
                  ai_seg_walkable_clear(sim, u_ref, near_pt, -1) &&
                  ai_seg_walkable_clear(sim, near_pt, fp, -1)) {
                far_pt = fp;
                door_ok = 1;
              }
            }
            if (!door_ok)
              continue;
            next_ref = far_pt;
          } else {
            if (!swat3_sim_walk_ai(sim, &ppos, 0.f, 0.f, 36.f) ||
                !ai_seg_walkable_clear(sim, u_ref, ppos, -1))
              continue;
            next_ref = ppos;
          }
          seen_dir[pi * 2 + dir] |= mask;
          cell_reached[v] = 1u;
          if (v == c_to && ai_seg_walkable_clear(sim, next_ref, to, -1))
            return 1;
          if (tail < SWAT3_SA_ROUTE_STATES) {
            queue[tail].cell = v;
            queue[tail++].ref = next_ref;
          } else {
            queue_overflow = 1;
          }
        }
      }
      if (cache && !queue_overflow) {
        cache->from = from;
        cache->has_from = 1u;
        for (int c = 0; c < nc; c++)
          cache->dead_cell[c] = !cell_reached[c];
      }
    }
  }
  const size_t count = sim->squad_waypoint_count;
  const struct swat3_squad_waypoint *points = sim->squad_waypoints;
  if (count >= 2) {
    int can_reach = 0;
    for (size_t k = 0; k < count; k++) {
      if (k > 0 && can_reach &&
          (!isfinite(route_approach(sim, points[k - 1].pos, points[k].pos)) ||
           !ai_seg_walkable_clear(sim, points[k - 1].pos, points[k].pos, -1)))
        can_reach = 0;
      if (!can_reach &&
          isfinite(route_approach(sim, from, points[k].pos)) &&
          ai_seg_walkable_clear(sim, from, points[k].pos, -1))
        can_reach = 1;
      if (can_reach &&
          isfinite(route_approach(sim, points[k].pos, to)) &&
          ai_seg_walkable_clear(sim, points[k].pos, to, -1))
        return 1;
    }
    can_reach = 0;
    for (size_t k = count; k-- > 0; ) {
      if (k + 1u < count && can_reach &&
          (!isfinite(route_approach(sim, points[k + 1].pos, points[k].pos)) ||
           !ai_seg_walkable_clear(sim, points[k + 1].pos, points[k].pos, -1)))
        can_reach = 0;
      if (!can_reach &&
          isfinite(route_approach(sim, from, points[k].pos)) &&
          ai_seg_walkable_clear(sim, from, points[k].pos, -1))
        can_reach = 1;
      if (can_reach &&
          isfinite(route_approach(sim, points[k].pos, to)) &&
          ai_seg_walkable_clear(sim, points[k].pos, to, -1))
        return 1;
    }
  }
  return 0;
}

static int ai_npc_in_pos_cell(const struct swat3_sim *sim, const struct swat3_npc *n,
                              struct swat3_vec3 target_pos)
{
  if (!sim || !n || sim->sa.ncells <= 0)
    return 1;
  int dest_c = swat3_sa_perception_cell_at(&sim->sa,
    (struct swat3_vec3){ target_pos.x, target_pos.y + 38.0f, target_pos.z });
  if (dest_c < 0 || dest_c >= sim->sa.ncells)
    return 1;
  int npc_c = swat3_sa_perception_cell_at(&sim->sa,
    (struct swat3_vec3){ n->pos.x, n->pos.y + 38.0f, n->pos.z });
  if (npc_c != dest_c)
    return 0;
  return !ai_pos_in_cell_box(&sim->sa.cells[dest_c], target_pos) ||
         ai_pos_in_cell_box(&sim->sa.cells[dest_c], n->pos);
}

static int ai_portal_door_blocked(const struct swat3_sim *sim, int door_idx, int *out_locked)
{
  if (out_locked)
    *out_locked = 0;
  if (!sim || door_idx < 0 || (size_t)door_idx >= sim->ndoors)
    return 0;
  if (out_locked)
    *out_locked = ai_door_is_blocked(&sim->doors[door_idx]);
  return 0;
}

_Static_assert(SWAT3_SA_MAX_PORTALS <= 192, "ok_mask covers portals");
_Static_assert(SWAT3_SA_MAX_PORTALS <= 255, "cell_portals fits in uint8_t");
#define AI_PORTAL_PAIR_POOL_CAP 32768
#define AI_PORTAL_ROUTE_CACHE_SLOTS 96
#define AI_ENTRY_CAND_MAX 16

static uint64_t ai_fnv1a_u32(uint64_t hash, uint32_t value)
{
  for (int i = 0; i < 4; i++) {
    hash = (hash ^ (value & UINT32_C(0xff))) * UINT64_C(1099511628211);
    value >>= 8;
  }
  return hash;
}

static uint64_t ai_fnv1a_u64(uint64_t hash, uint64_t value)
{
  hash = ai_fnv1a_u32(hash, (uint32_t)value);
  return ai_fnv1a_u32(hash, (uint32_t)(value >> 32));
}

static uint64_t ai_fnv1a_f32(uint64_t hash, float value)
{
  uint32_t bits = 0u;
  if (value != 0.0f)
    memcpy(&bits, &value, sizeof bits);
  return ai_fnv1a_u32(hash, bits);
}

static uint64_t ai_fnv1a_vec3(uint64_t hash, struct swat3_vec3 value)
{
  hash = ai_fnv1a_f32(hash, value.x);
  hash = ai_fnv1a_f32(hash, value.y);
  return ai_fnv1a_f32(hash, value.z);
}

static uint64_t ai_mix_u32(uint64_t hash, uint32_t value)
{
  return (hash ^ (uint64_t)value) * UINT64_C(1099511628211);
}

static uint64_t ai_mix_f32(uint64_t hash, float value)
{
  uint32_t bits = 0u;
  if (value != 0.0f)
    memcpy(&bits, &value, sizeof bits);
  return ai_mix_u32(hash, bits);
}

static uint64_t ai_hash_scn_contents(uint64_t hash, const struct swat3_scn *scn)
{
  if (!scn)
    return hash;
  if (scn->planes && scn->nplanes > 0u) {
    for (uint32_t k = 0; k < scn->nplanes; k++) {
      const struct swat3_plane *plane = &scn->planes[k];
      hash = ai_mix_f32(hash, plane->nx);
      hash = ai_mix_f32(hash, plane->ny);
      hash = ai_mix_f32(hash, plane->nz);
      hash = ai_mix_f32(hash, plane->dist);
    }
  }
  if (scn->verts && scn->nverts > 0u) {
    for (uint32_t k = 0; k < scn->nverts; k++) {
      const struct swat3_vec3 *v = &scn->verts[k];
      hash = ai_mix_f32(hash, v->x);
      hash = ai_mix_f32(hash, v->y);
      hash = ai_mix_f32(hash, v->z);
    }
  }
  if (scn->polys && scn->npolys > 0u) {
    for (uint32_t k = 0; k < scn->npolys; k++) {
      const struct swat3_scn_poly *poly = &scn->polys[k];
      hash = ai_mix_u32(hash, poly->flags);
      hash = ai_mix_u32(hash, poly->num_verts);
      hash = ai_mix_u32(hash, poly->first_corner);
      hash = ai_mix_u32(hash, poly->plane_idx);
      hash = ai_mix_u32(hash, poly->cell_id);
      hash = ai_mix_u32(hash, poly->alpha);
    }
  }
  if (scn->indices && scn->ncorners > 0u) {
    for (uint32_t k = 0; k < scn->ncorners; k++)
      hash = ai_mix_u32(hash, scn->indices[k]);
  }
  return hash;
}

static uint64_t ai_portal_static_sig(const struct swat3_sim *sim, int nc, int np_max)
{
  uint64_t hash = UINT64_C(14695981039346656037);
  hash = ai_fnv1a_u32(hash, (uint32_t)sim->loaded);
  hash = ai_fnv1a_u64(hash, sim->scene_generation);
  for (size_t i = 0; i < sizeof sim->loaded_map && sim->loaded_map[i]; i++)
    hash = (hash ^ (unsigned char)sim->loaded_map[i]) * UINT64_C(1099511628211);
  hash = ai_fnv1a_u32(hash, sim->scn.npolys);
  hash = ai_fnv1a_u32(hash, sim->scn.nplanes);
  hash = ai_fnv1a_u32(hash, sim->scn.nverts);
  hash = ai_fnv1a_u32(hash, sim->scn.ncorners);
  hash = ai_fnv1a_vec3(hash, sim->scn.bmin);
  hash = ai_fnv1a_vec3(hash, sim->scn.bmax);
  hash = ai_fnv1a_u32(hash, sim->nfloor_surfaces);
  hash = ai_fnv1a_u32(hash, sim->nwall_surfaces);
  hash = ai_fnv1a_u32(hash, sim->nceil_surfaces);
  hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sim->floor_surfaces);
  hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sim->wall_surfaces);
  hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sim->scn.polys);
  hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sim->scn.planes);
  hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sim->scn.verts);
  hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sim->scn.indices);
  hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sim->floor_grid);
  hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sim->wall_grid);
  if (sim->scene_geom_hash != 0u && sim->floor_surfaces &&
      sim->scn.polys == sim->scene_geom_polys &&
      sim->scn.planes == sim->scene_geom_planes &&
      sim->scn.verts == sim->scene_geom_verts &&
      sim->scn.indices == sim->scene_geom_indices &&
      sim->scn.npolys == sim->scene_geom_npolys &&
      sim->scn.nplanes == sim->scene_geom_nplanes &&
      sim->scn.nverts == sim->scene_geom_nverts &&
      sim->scn.ncorners == sim->scene_geom_ncorners) {
    /* Loaded scene geometry is immutable per scene_generation; floor/wall
     * surfaces and scene_geom_hash are baked once in cache_movement_surfaces(). */
    hash = ai_fnv1a_u64(hash, sim->scene_geom_hash);
  } else {
    hash = ai_hash_scn_contents(hash, &sim->scn);
  }
  hash = ai_fnv1a_u32(hash, sim->sa.floor_grid_valid);
  hash = ai_fnv1a_u32(hash, sim->sa.slot_lut_valid);
  hash = ai_fnv1a_u32(hash, sim->sa.has_inferred_portals);
  hash = ai_fnv1a_u32(hash, (uint32_t)sim->sa.nscene_doors);
  hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sim->sa.scene);
  hash = ai_fnv1a_u32(hash, sim->sa.floor_scn_npolys);
  hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sim->sa.floor_scn_polys);
  hash = ai_fnv1a_f32(hash, sim->sa.floor_gx0);
  hash = ai_fnv1a_f32(hash, sim->sa.floor_gz0);
  hash = ai_fnv1a_f32(hash, sim->sa.floor_gx1);
  hash = ai_fnv1a_f32(hash, sim->sa.floor_gz1);
  hash = ai_fnv1a_f32(hash, sim->sa.floor_inv_dx);
  hash = ai_fnv1a_f32(hash, sim->sa.floor_inv_dz);
  if (sim->sa.slot_lut_valid) {
    for (int k = 0; k < 256; k++)
      hash = ai_fnv1a_u32(hash, (uint32_t)sim->sa.index_to_slot[k]);
  }
  if (sim->sa.scene && sim->sa.scene != &sim->scn) {
    const struct swat3_scn *sa_scn = sim->sa.scene;
    hash = ai_fnv1a_u32(hash, sa_scn->npolys);
    hash = ai_fnv1a_u32(hash, sa_scn->nplanes);
    hash = ai_fnv1a_u32(hash, sa_scn->nverts);
    hash = ai_fnv1a_u32(hash, sa_scn->ncorners);
    hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sa_scn->polys);
    hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sa_scn->planes);
    hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sa_scn->verts);
    hash = ai_fnv1a_u64(hash, (uint64_t)(uintptr_t)sa_scn->indices);
    hash = ai_hash_scn_contents(hash, sa_scn);
  }
  if (sim->sa.floor_grid_valid) {
    if (sim->sa.floor_grid_hash != 0u) {
      hash = ai_fnv1a_u64(hash, sim->sa.floor_grid_hash);
    } else {
      const size_t ncells_grid =
        (size_t)SWAT3_SA_FLOOR_GRID_DIM * (size_t)SWAT3_SA_FLOOR_GRID_DIM;
      for (size_t k = 0; k <= ncells_grid; k++)
        hash = ai_fnv1a_u32(hash, sim->sa.floor_grid_off[k]);
      uint32_t nrefs = sim->sa.floor_grid_off[ncells_grid];
      if (nrefs > SWAT3_SA_FLOOR_GRID_REFS)
        nrefs = SWAT3_SA_FLOOR_GRID_REFS;
      for (uint32_t k = 0; k < nrefs; k++)
        hash = ai_fnv1a_u32(hash, sim->sa.floor_grid_refs[k]);
      uint32_t nfloor = sim->sa.floor_poly_count;
      if (nfloor > SWAT3_SA_FLOOR_POLY_CAP)
        nfloor = SWAT3_SA_FLOOR_POLY_CAP;
      for (uint32_t k = 0; k < nfloor; k++) {
        const struct swat3_sa_floor_poly *fp = &sim->sa.floor_polys[k];
        hash = ai_fnv1a_u32(hash, fp->polygon);
        hash = ai_fnv1a_f32(hash, fp->x0);
        hash = ai_fnv1a_f32(hash, fp->z0);
        hash = ai_fnv1a_f32(hash, fp->x1);
        hash = ai_fnv1a_f32(hash, fp->z1);
      }
    }
  }
  hash = ai_fnv1a_u32(hash, (uint32_t)nc);
  hash = ai_fnv1a_u32(hash, (uint32_t)np_max);
  for (int ci = 0; ci < nc; ci++) {
    hash = ai_fnv1a_u32(hash, (uint32_t)sim->sa.cells[ci].cell_index);
    hash = ai_fnv1a_vec3(hash, sim->sa.cells[ci].center);
    hash = ai_fnv1a_vec3(hash, sim->sa.cells[ci].bmin);
    hash = ai_fnv1a_vec3(hash, sim->sa.cells[ci].bmax);
  }
  for (int pi = 0; pi < np_max; pi++) {
    const struct swat3_sa_portal *portal = &sim->sa.portals[pi];
    hash = ai_fnv1a_vec3(hash, portal->pos);
    hash = ai_fnv1a_u32(hash, (uint32_t)portal->cell_a);
    hash = ai_fnv1a_u32(hash, (uint32_t)portal->cell_b);
    hash = ai_fnv1a_u32(hash, (uint32_t)portal->door_idx);
  }
  return hash;
}

static uint64_t ai_portal_doors_sig(uint64_t hash, const struct swat3_sim *sim)
{
  uint32_t nblocked_doors = 0u;
  for (size_t di = 0; di < sim->ndoors && di < SWAT3_MAX_DOORS; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (!ai_door_is_blocked(d))
      continue;
    nblocked_doors++;
    hash = ai_fnv1a_u32(hash, (uint32_t)di);
    hash = ai_fnv1a_u32(hash, (uint32_t)(d->door_flags & SWAT3_DOOR_SLIDING));
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      hash = ai_fnv1a_u32(hash, (uint32_t)d->submodel_idx);
      hash = ai_fnv1a_vec3(hash, swat3_door_offset(d));
    } else {
      hash = ai_fnv1a_vec3(hash, d->hinge);
      hash = ai_fnv1a_vec3(hash, d->latch);
      hash = ai_fnv1a_f32(hash, d->open_deg);
    }
  }
  hash = ai_fnv1a_u32(hash, nblocked_doors);
  return hash;
}

static struct ai_portal_geom_cache {
  int valid;
  uint64_t sig;
  uint64_t static_sig, doors_sig;
  uint64_t cell_door_sig[SWAT3_SA_MAX_CELLS];
  uint64_t entry_door_sig[2 * SWAT3_SA_MAX_PORTALS];
  int nc, np;
  uint8_t p_floor_ok[SWAT3_SA_MAX_PORTALS];
  struct swat3_vec3 p_floor[SWAT3_SA_MAX_PORTALS];
  float p_entry_dist[2 * SWAT3_SA_MAX_PORTALS];
  struct swat3_vec3 p_entry_pt[2 * SWAT3_SA_MAX_PORTALS];
  int8_t p_entry_count[2 * SWAT3_SA_MAX_PORTALS];
  struct swat3_vec3 p_entry_candidates[2 * SWAT3_SA_MAX_PORTALS][AI_ENTRY_CAND_MAX];
  float p_entry_candidate_dists[2 * SWAT3_SA_MAX_PORTALS][AI_ENTRY_CAND_MAX];
  int cell_off[SWAT3_SA_MAX_CELLS + 1];
  uint8_t cell_portals[2 * SWAT3_SA_MAX_PORTALS];
  int cell_pair_off[SWAT3_SA_MAX_CELLS];
  int pair_used;
  float pair_pool[AI_PORTAL_PAIR_POOL_CAP];
} g_portal_geom;

static struct ai_portal_route_cache {
  int valid;
  uint64_t geom_sig;
  int target_c;
  uint64_t ok_mask[6];
  float pdist[2 * SWAT3_SA_MAX_PORTALS];
  int16_t next_p[2 * SWAT3_SA_MAX_PORTALS];
} g_portal_routes[AI_PORTAL_ROUTE_CACHE_SLOTS];
static _Thread_local int g_portal_route_next;
static _Thread_local uint64_t g_step_sig;
static _Thread_local int g_step_nc, g_step_np;

static uint64_t ai_portal_blocked_door_sig(const struct swat3_sim *sim)
{
  if (g_step_sig_valid && g_step_sim == sim && g_step_blocked_door_sig_valid)
    return g_step_blocked_door_sig;
  uint64_t sig = ai_portal_doors_sig(UINT64_C(14695981039346656037), sim);
  if (g_step_sig_valid && g_step_sim == sim) {
    g_step_blocked_door_sig = sig;
    g_step_blocked_door_sig_valid = 1;
  }
  return sig;
}

static uint64_t ai_portal_walk_door_sig(const struct swat3_sim *sim,
                                       uintptr_t cell_off, uintptr_t cell2_off)
{
  uint64_t sig = ai_portal_blocked_door_sig(sim);
  if (!g_portal_geom.valid || g_portal_geom.doors_sig != sig ||
      g_portal_geom.nc != sim->sa.ncells ||
      g_step_sim != sim || !g_step_sig_valid ||
      g_step_nc != g_portal_geom.nc || g_step_np != g_portal_geom.np ||
      g_portal_geom.static_sig != g_step_sig)
    return sig;

  const size_t cell_size = sizeof sim->sa.cells[0];
  const size_t cell_bytes = (size_t)g_portal_geom.nc * cell_size;
  if (cell_off >= cell_bytes || cell_off % cell_size != 0 ||
      (cell2_off != UINTPTR_MAX &&
       (cell2_off >= cell_bytes || cell2_off % cell_size != 0)))
    return sig;

  uint64_t sig1 = g_portal_geom.cell_door_sig[cell_off / cell_size];
  uint64_t sig2 = cell2_off == UINTPTR_MAX ? 0
    : g_portal_geom.cell_door_sig[cell2_off / cell_size];
  return ai_fnv1a_u64(sig1, sig2);
}

static uint64_t ai_hash_cell_doors(const struct swat3_sim *sim, int ci)
{
  uint64_t hash = UINT64_C(14695981039346656037);
  uint32_t count = 0;
  const struct swat3_sa_cell *cell = &sim->sa.cells[ci];
  for (size_t di = 0; di < sim->ndoors && di < SWAT3_MAX_DOORS; di++) {
    const struct swat3_door *d = &sim->doors[di];
    if (!ai_door_is_blocked(d)) continue;
    float xmin, xmax, ymin = fminf(d->hinge.y, d->latch.y),
          ymax = fmaxf(d->hinge.y, d->latch.y), zmin, zmax;
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      struct swat3_vec3 off = swat3_door_offset(d);
      xmin = fminf(fminf(d->hinge.x, d->latch.x), fminf(d->hinge.x + off.x, d->latch.x + off.x));
      xmax = fmaxf(fmaxf(d->hinge.x, d->latch.x), fmaxf(d->hinge.x + off.x, d->latch.x + off.x));
      ymin = fminf(ymin, ymin + off.y); ymax = fmaxf(ymax, fmaxf(d->hinge.y + off.y, d->latch.y + off.y));
      zmin = fminf(fminf(d->hinge.z, d->latch.z), fminf(d->hinge.z + off.z, d->latch.z + off.z));
      zmax = fmaxf(fmaxf(d->hinge.z, d->latch.z), fmaxf(d->hinge.z + off.z, d->latch.z + off.z));
    } else {
      float len = hypotf(d->latch.x - d->hinge.x, d->latch.z - d->hinge.z);
      xmin = d->hinge.x - len; xmax = d->hinge.x + len;
      zmin = d->hinge.z - len; zmax = d->hinge.z + len;
    }
    int overlap = xmax + 76.0f >= cell->bmin.x && xmin - 76.0f <= cell->bmax.x &&
                  ymax + 48.0f >= cell->bmin.y && ymin - 48.0f <= cell->bmax.y &&
                  zmax + 76.0f >= cell->bmin.z && zmin - 76.0f <= cell->bmax.z;
    for (int i = g_portal_geom.cell_off[ci]; !overlap && i < g_portal_geom.cell_off[ci + 1]; i++)
      overlap = sim->sa.portals[g_portal_geom.cell_portals[i]].door_idx == (int)di;
    if (!overlap) continue;
    count++;
    hash = ai_fnv1a_u32(hash, (uint32_t)di);
    hash = ai_fnv1a_u32(hash, (uint32_t)(d->door_flags & SWAT3_DOOR_SLIDING));
    if (d->door_flags & SWAT3_DOOR_SLIDING) {
      hash = ai_fnv1a_u32(hash, (uint32_t)d->submodel_idx);
      hash = ai_fnv1a_vec3(hash, swat3_door_offset(d));
    } else {
      hash = ai_fnv1a_vec3(hash, d->hinge);
      hash = ai_fnv1a_vec3(hash, d->latch);
      hash = ai_fnv1a_f32(hash, d->open_deg);
    }
  }
  return ai_fnv1a_u32(hash, count);
}

static uint64_t ai_entry_door_sig(const struct swat3_sim *sim, int pi, int dir, int nc)
{
  const struct swat3_sa_portal *p = &sim->sa.portals[pi];
  int enter = dir == 0 ? p->cell_a : p->cell_b;
  int from = dir == 0 ? p->cell_b : p->cell_a;
  if (enter < 0 || enter >= nc || from < 0 || from >= nc) return 0;
  return ai_fnv1a_u64(g_portal_geom.cell_door_sig[enter], g_portal_geom.cell_door_sig[from]);
}

static uint64_t ai_current_door_sig(const struct swat3_sim *sim)
{
  if (g_step_sig_valid && g_step_sim == sim && g_step_door_sig_valid)
    return g_step_door_sig;
  uint64_t sig = ai_portal_doors_sig(UINT64_C(14695981039346656037), sim);
  sig = ai_fnv1a_u64(sig, (uint64_t)sim->ndoors);
  sig = ai_fnv1a_u64(sig, (uint64_t)sim->squad_waypoint_count);
  sig = ai_fnv1a_u64(sig, (uint64_t)(uintptr_t)sim->squad_waypoints);
  for (size_t i = 0; i < sim->ndoors; i++) {
    const struct swat3_door *d = &sim->doors[i];
    uint32_t state = (uint32_t)(d->locked ? 1u : 0u) |
                     ((d->door_flags & SWAT3_DOOR_WEDGED) ? 2u : 0u) |
                     (swat3_door_is_deleted(d) ? 4u : 0u) |
                     (fabsf(d->open_deg) > 35.0f ? 8u : 0u) |
                     (fabsf(d->open_deg) > 10.0f ? 16u : 0u);
    sig = ai_fnv1a_u32(sig, state);
  }
  for (size_t i = 0; i < sim->squad_waypoint_count; i++) {
    sig = ai_fnv1a_vec3(sig, sim->squad_waypoints[i].pos);
    sig = ai_fnv1a_f32(sig, sim->squad_waypoints[i].distance);
  }
  if (g_step_sig_valid && g_step_sim == sim) {
    g_step_door_sig = sig;
    g_step_door_sig_valid = 1;
  }
  return sig;
}

static uint64_t ai_portal_step_sig(const struct swat3_sim *sim, int nc, int np_max)
{
  uint64_t sig;
  if (g_step_sim == sim && g_step_sig_valid &&
      g_step_nc == nc && g_step_np == np_max) {
    sig = g_step_sig;
  } else {
    sig = ai_portal_static_sig(sim, nc, np_max);
    if (g_step_sim == sim) {
      if (!g_step_sig_valid)
        g_step_door_sig_valid = 0;
      g_step_sig = sig;
      g_step_nc = nc;
      g_step_np = np_max;
      g_step_sig_valid = 1;
    }
  }
  return ai_portal_doors_sig(sig, sim);
}

static void ai_portal_geom_ensure(const struct swat3_sim *sim, int nc, int np_max,
                                  uint64_t sig)
{
  uint64_t static_sig = (g_step_sim == sim && g_step_sig_valid && g_step_nc == nc && g_step_np == np_max)
    ? g_step_sig : ai_portal_static_sig(sim, nc, np_max);
  uint64_t doors_sig = ai_portal_blocked_door_sig(sim);
  if (g_portal_geom.valid && g_portal_geom.static_sig == static_sig &&
      g_portal_geom.nc == nc && g_portal_geom.np == np_max) {
    if (g_portal_geom.doors_sig == doors_sig && g_portal_geom.sig == sig) return;
    for (int ci = 0; ci < nc; ci++) {
      uint64_t new_sig = ai_hash_cell_doors(sim, ci);
      if (new_sig != g_portal_geom.cell_door_sig[ci]) {
        g_portal_geom.cell_door_sig[ci] = new_sig;
        int off = g_portal_geom.cell_pair_off[ci];
        int deg = g_portal_geom.cell_off[ci + 1] - g_portal_geom.cell_off[ci];
        if (off >= 0) for (int i = 0; i < deg * deg; i++) g_portal_geom.pair_pool[off + i] = -1.0f;
      }
    }
    for (int s = 0; s < 2 * np_max; s++) {
      uint64_t esig = ai_entry_door_sig(sim, s / 2, s % 2, nc);
      if (esig != g_portal_geom.entry_door_sig[s]) {
        g_portal_geom.p_entry_dist[s] = -1.0f;
        g_portal_geom.p_entry_count[s] = -1;
        g_portal_geom.entry_door_sig[s] = esig;
        /* Pair distances use the entry candidates from this portal direction. */
        int pi = s / 2;
        const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
        int ci = (s % 2 == 0) ? pr->cell_a : pr->cell_b;
        if (g_portal_geom.p_floor_ok[pi] && g_portal_geom.cell_pair_off[ci] >= 0) {
          int start = g_portal_geom.cell_off[ci];
          int end = g_portal_geom.cell_off[ci + 1];
          int deg = end - start;
          for (int i = start; i < end; i++) {
            if (g_portal_geom.cell_portals[i] == pi) {
              int row = g_portal_geom.cell_pair_off[ci] + (i - start) * deg;
              for (int j = 0; j < deg; j++)
                g_portal_geom.pair_pool[row + j] = -1.0f;
              break;
            }
          }
        }
      }
    }
    g_portal_geom.sig = sig;
    g_portal_geom.doors_sig = doors_sig;
    for (int i = 0; i < AI_PORTAL_ROUTE_CACHE_SLOTS; i++) g_portal_routes[i].valid = 0;
    g_portal_route_next = 0;
    return;
  }

  int cell_cursor[SWAT3_SA_MAX_CELLS] = {0};
  const int check_geom = (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys));
  for (int pi = 0; pi < np_max; pi++) {
    const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
    g_portal_geom.p_floor_ok[pi] = 0u;
    g_portal_geom.p_floor[pi] = pr->pos;
    g_portal_geom.p_entry_dist[2 * pi + 0] = -1.0f;
    g_portal_geom.p_entry_dist[2 * pi + 1] = -1.0f;
    g_portal_geom.p_entry_count[2 * pi + 0] = -1;
    g_portal_geom.p_entry_count[2 * pi + 1] = -1;
    if (pr->cell_a < 0 || pr->cell_a >= nc || pr->cell_b < 0 || pr->cell_b >= nc)
      continue;
    if (check_geom) {
      const struct swat3_sa_cell *ca = &sim->sa.cells[pr->cell_a];
      const struct swat3_sa_cell *cb = &sim->sa.cells[pr->cell_b];
      float fy = pr->pos.y;
      if (!swat3_sim_find_floor_y(sim, pr->pos.x, pr->pos.y + 16.0f, pr->pos.z, &fy))
        continue;
      int in_cell_y = (fy >= ca->bmin.y - 8.0f && fy <= ca->bmax.y - 16.0f) ||
                      (fy >= cb->bmin.y - 8.0f && fy <= cb->bmax.y - 16.0f);
      if (fabsf(fy - pr->pos.y) > (in_cell_y ? 168.0f : 72.0f))
        continue;
      g_portal_geom.p_floor[pi].y = fy;
    } else if (fabsf(sim->sa.cells[pr->cell_a].center.y - sim->sa.cells[pr->cell_b].center.y) > 168.0f) {
      continue;
    }
    g_portal_geom.p_floor_ok[pi] = 1u;
    cell_cursor[pr->cell_a]++;
    if (pr->cell_b != pr->cell_a)
      cell_cursor[pr->cell_b]++;
  }

  g_portal_geom.cell_off[0] = 0;
  for (int ci = 0; ci < nc; ci++) {
    g_portal_geom.cell_off[ci + 1] = g_portal_geom.cell_off[ci] + cell_cursor[ci];
    cell_cursor[ci] = g_portal_geom.cell_off[ci];
    g_portal_geom.cell_pair_off[ci] = -1;
  }
  for (int pi = 0; pi < np_max; pi++) {
    if (!g_portal_geom.p_floor_ok[pi])
      continue;
    const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
    g_portal_geom.cell_portals[cell_cursor[pr->cell_a]++] = (uint8_t)pi;
    if (pr->cell_b != pr->cell_a)
      g_portal_geom.cell_portals[cell_cursor[pr->cell_b]++] = (uint8_t)pi;
  }

  g_portal_geom.pair_used = 0;
  for (int ci = 0; ci < nc; ci++) g_portal_geom.cell_door_sig[ci] = ai_hash_cell_doors(sim, ci);
  for (int s = 0; s < 2 * np_max; s++) g_portal_geom.entry_door_sig[s] = ai_entry_door_sig(sim, s / 2, s % 2, nc);
  g_portal_geom.static_sig = static_sig;
  g_portal_geom.doors_sig = doors_sig;
  g_portal_geom.sig = sig;
  g_portal_geom.nc = nc;
  g_portal_geom.np = np_max;
  g_portal_geom.valid = 1;
  for (int i = 0; i < AI_PORTAL_ROUTE_CACHE_SLOTS; i++)
    g_portal_routes[i].valid = 0;
  g_portal_route_next = 0;
}

void swat3_ai_prewarm(const struct swat3_sim *sim)
{
  if (!sim || sim->loaded != 1) return;
  swat3_tactical_graph_prewarm(sim->tac_graph, sim);
  (void)ai_los_grid_get(sim);
  int nc = sim->sa.ncells, np = sim->sa.nportals;
  if (nc <= 0 || np <= 0) return;
  if (nc > SWAT3_SA_MAX_CELLS) nc = SWAT3_SA_MAX_CELLS;
  if (np > SWAT3_SA_MAX_PORTALS) np = SWAT3_SA_MAX_PORTALS;
  uint64_t sig = ai_portal_doors_sig(ai_portal_static_sig(sim, nc, np), sim);
  ai_portal_geom_ensure(sim, nc, np, sig);
}

static float ai_portal_entry_dist(const struct swat3_sim *sim, int pi, int dir);
static int ai_collect_valid_entries(const struct swat3_sim *sim, int pi, int dir,
                                    struct swat3_vec3 out_pts[AI_ENTRY_CAND_MAX],
                                    float out_dists[AI_ENTRY_CAND_MAX]);
static float ai_portal_pair_dist(const struct swat3_sim *sim, int cell_idx,
                                 int iv, int iu, int pv, int pu)
{
  int deg = g_portal_geom.cell_off[cell_idx + 1] - g_portal_geom.cell_off[cell_idx];
  if (deg <= 0)
    return INFINITY;

  int off = g_portal_geom.cell_pair_off[cell_idx];
  if (off == -1) {
    int count = deg * deg;
    if (g_portal_geom.pair_used + count <= AI_PORTAL_PAIR_POOL_CAP) {
      off = g_portal_geom.pair_used;
      g_portal_geom.pair_used += count;
      for (int i = off; i < off + count; i++)
        g_portal_geom.pair_pool[i] = -1.0f;
    } else {
      off = -2;
    }
    g_portal_geom.cell_pair_off[cell_idx] = off;
  }

  int pair_idx = off + iv * deg + iu;
  if (off >= 0) {
    float cached = g_portal_geom.pair_pool[pair_idx];
    if (!(cached < 0.0f))
      return cached;
  }
  int dv = (sim->sa.portals[pv].cell_a == cell_idx) ? 0 : 1;
  float entry_d = ai_portal_entry_dist(sim, pv, dv);
  float seg_d = INFINITY;
  if (isfinite(entry_d)) {
    struct swat3_vec3 e_pts[AI_ENTRY_CAND_MAX];
    float e_dists[AI_ENTRY_CAND_MAX];
    int ne = ai_collect_valid_entries(sim, pv, dv, e_pts, e_dists);
    float lb[AI_ENTRY_CAND_MAX];
    uint8_t direct_ok[AI_ENTRY_CAND_MAX] = {0};
    struct swat3_vec3 dst = g_portal_geom.p_floor[pu];
    for (int k = 0; k < ne; k++) {
      lb[k] = hypotf(dist_xz(e_pts[k], dst), dst.y - e_pts[k].y);
      if (e_dists[k] + lb[k] >= seg_d + 1e-3f) {
        direct_ok[k] = 1;
        continue;
      }
      float cross_d = 0.0f;
      if (ai_seg_walkable_step(sim, e_pts[k], dst, &sim->sa.cells[cell_idx], NULL, &cross_d)) {
        direct_ok[k] = 1;
        if (e_dists[k] + cross_d < seg_d)
          seg_d = e_dists[k] + cross_d;
      }
    }
    for (int k = 0; k < ne; k++) {
      if (direct_ok[k] || e_dists[k] + lb[k] >= seg_d + 1e-3f)
        continue;
      float cap = isfinite(seg_d) ? (seg_d - e_dists[k] + 1e-3f) : INFINITY;
      float cross_d = 0.0f;
      if (ai_cell_detour_waypoint_bounded(sim, e_pts[k], dst, &sim->sa.cells[cell_idx],
                                         NULL, NULL, &cross_d, cap) &&
          e_dists[k] + cross_d < seg_d)
        seg_d = e_dists[k] + cross_d;
    }
  }
  if (off >= 0)
    g_portal_geom.pair_pool[pair_idx] = seg_d;
  return seg_d;
}

static int ai_collect_entry_candidates(const struct swat3_sa_cell *dest,
                                       struct swat3_vec3 pt_pos,
                                       struct swat3_vec3 *out_cands, int max_cands)
{
  int n = 0;
  if (!dest || !out_cands || max_cands <= 0)
    return 0;
  float cx = dest->center.x - pt_pos.x;
  float cz = dest->center.z - pt_pos.z;
  float c_mid_d = hypotf(cx, cz);
  if (c_mid_d > 20.0f && n < max_cands) {
    float push = fminf(72.0f, c_mid_d);
    out_cands[n++] = (struct swat3_vec3){
      pt_pos.x + (cx / c_mid_d) * push, 0.0f,
      pt_pos.z + (cz / c_mid_d) * push
    };
  }
  if (n < max_cands)
    out_cands[n++] = dest->center;
  if (c_mid_d > 1.0f) {
    float ux = cx / c_mid_d, uz = cz / c_mid_d;
    float px = -uz, pz = ux;
    struct swat3_vec3 flanks[4] = {
      { pt_pos.x + ux * 28.0f + px * 48.0f, 0.0f, pt_pos.z + uz * 28.0f + pz * 48.0f },
      { pt_pos.x + ux * 28.0f - px * 48.0f, 0.0f, pt_pos.z + uz * 28.0f - pz * 48.0f },
      { pt_pos.x + px * 48.0f, 0.0f, pt_pos.z + pz * 48.0f },
      { pt_pos.x - px * 48.0f, 0.0f, pt_pos.z - pz * 48.0f }
    };
    for (int k = 0; k < 4 && n < max_cands; k++)
      out_cands[n++] = flanks[k];
  }
  struct swat3_vec3 card[4] = {
    { pt_pos.x + 36.0f, 0.0f, pt_pos.z },
    { pt_pos.x - 36.0f, 0.0f, pt_pos.z },
    { pt_pos.x, 0.0f, pt_pos.z + 36.0f },
    { pt_pos.x, 0.0f, pt_pos.z - 36.0f }
  };
  for (int k = 0; k < 4 && n < max_cands; k++)
    out_cands[n++] = card[k];
  if (dest->bmax.x > dest->bmin.x + 32.0f && dest->bmax.z > dest->bmin.z + 32.0f &&
      n < max_cands) {
    float ix = fminf(dest->bmax.x - 16.0f,
                     fmaxf(dest->bmin.x + 16.0f, pt_pos.x + (cx >= 0.0f ? 24.0f : -24.0f)));
    float iz = fminf(dest->bmax.z - 16.0f,
                     fmaxf(dest->bmin.z + 16.0f, pt_pos.z + (cz >= 0.0f ? 24.0f : -24.0f)));
    out_cands[n++] = (struct swat3_vec3){ ix, 0.0f, iz };
  }
  if (dest->bmax.x >= dest->bmin.x && dest->bmax.z >= dest->bmin.z) {
    float wx = dest->bmax.x - dest->bmin.x;
    float wz = dest->bmax.z - dest->bmin.z;
    float mx = fminf(4.0f, 0.1f * wx);
    float mz = fminf(4.0f, 0.1f * wz);
    float px = fminf(dest->bmax.x, fmaxf(dest->bmin.x, pt_pos.x));
    float pz = fminf(dest->bmax.z, fmaxf(dest->bmin.z, pt_pos.z));
    float step_x = fmaxf(2.0f, fminf(24.0f, 0.35f * wx));
    float step_z = fmaxf(2.0f, fminf(24.0f, 0.35f * wz));
    float x_hi = fminf(dest->bmax.x - mx, px + step_x);
    float x_lo = fmaxf(dest->bmin.x + mx, px - step_x);
    float z_hi = fminf(dest->bmax.z - mz, pz + step_z);
    float z_lo = fmaxf(dest->bmin.z + mz, pz - step_z);
    struct swat3_vec3 boxed[4] = {
      { x_hi, 0.0f, pz },
      { x_lo, 0.0f, pz },
      { px, 0.0f, z_hi },
      { px, 0.0f, z_lo }
    };
    for (int k = 0; k < 4 && n < max_cands; k++)
      out_cands[n++] = boxed[k];
  }
  return n;
}

static int ai_collect_valid_entries(const struct swat3_sim *sim, int pi, int dir,
                                    struct swat3_vec3 out_pts[AI_ENTRY_CAND_MAX],
                                    float out_dists[AI_ENTRY_CAND_MAX])
{
  const int state = 2 * pi + dir;
  int cached_count = g_portal_geom.p_entry_count[state];
  if (cached_count >= 0) {
    memcpy(out_pts, g_portal_geom.p_entry_candidates[state],
           (size_t)cached_count * sizeof(*out_pts));
    memcpy(out_dists, g_portal_geom.p_entry_candidate_dists[state],
           (size_t)cached_count * sizeof(*out_dists));
    return cached_count;
  }
  const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
  int enter_c = (dir == 0) ? pr->cell_a : pr->cell_b;
  if (enter_c < 0 || enter_c >= g_portal_geom.nc)
    return 0;

  const struct swat3_sa_cell *dest = &sim->sa.cells[enter_c];
  int from_c = (dir == 0) ? pr->cell_b : pr->cell_a;
  const struct swat3_sa_cell *src_cell =
    (from_c >= 0 && from_c < g_portal_geom.nc) ? &sim->sa.cells[from_c] : NULL;
  struct swat3_vec3 pt_f = g_portal_geom.p_floor[pi];
  const int check_geom = (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys));
  struct swat3_vec3 candidates[AI_ENTRY_CAND_MAX];
  int ncandidates = ai_collect_entry_candidates(dest, pr->pos, candidates, AI_ENTRY_CAND_MAX);

  int nvalid = 0;
  for (int ci = 0; ci < ncandidates; ci++) {
    float tx = candidates[ci].x;
    float tz = candidates[ci].z;
    float fy;
    if (check_geom) {
      float y_hi = dest->bmax.y - 24.0f;
      if (y_hi < dest->bmin.y + 8.0f)
        y_hi = dest->bmin.y + 8.0f;
      float y_ref1 = (pt_f.y >= dest->bmin.y - 8.0f && pt_f.y <= y_hi)
                   ? pt_f.y + 16.0f : fminf(dest->bmin.y + 32.0f, y_hi);
      int ok = swat3_sim_find_floor_y(sim, tx, y_ref1, tz, &fy) &&
               fy >= dest->bmin.y - 8.0f && fy <= dest->bmax.y - 16.0f;
      if (!ok) {
        float y_ref2 = fmaxf(dest->bmin.y + 8.0f, fminf(dest->center.y, y_hi));
        ok = swat3_sim_find_floor_y(sim, tx, y_ref2, tz, &fy) &&
             fy >= dest->bmin.y - 8.0f && fy <= dest->bmax.y - 16.0f;
      }
      if (!ok)
        continue;
    } else {
      fy = (pt_f.y >= dest->bmin.y - 8.0f && pt_f.y <= dest->bmax.y - 16.0f)
         ? pt_f.y : dest->bmin.y + 4.0f;
    }

    struct swat3_vec3 cand = { tx, fy, tz };
    if (!(fabsf(cand.y - pt_f.y) <= 168.0f) ||
        (dist_xz(pr->pos, cand) <= 1.0f && fabsf(cand.y - pr->pos.y) <= 24.0f) ||
        swat3_sa_perception_cell_at(&sim->sa,
          (struct swat3_vec3){ cand.x, cand.y + 38.0f, cand.z }) != enter_c ||
        !ai_pos_in_cell_box(dest, cand))
      continue;

    float d = 0.0f;
    if (ai_seg_walkable_step(sim, pt_f, cand, dest, src_cell, &d)) {
      out_pts[nvalid] = cand;
      out_dists[nvalid] = d;
      nvalid++;
    }
  }
  memcpy(g_portal_geom.p_entry_candidates[state], out_pts,
         (size_t)nvalid * sizeof(*out_pts));
  memcpy(g_portal_geom.p_entry_candidate_dists[state], out_dists,
         (size_t)nvalid * sizeof(*out_dists));
  g_portal_geom.p_entry_count[state] = (int8_t)nvalid;
  return nvalid;
}

static float ai_portal_entry_dist(const struct swat3_sim *sim, int pi, int dir)
{
  const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
  int enter_c = (dir == 0) ? pr->cell_a : pr->cell_b;
  if (enter_c < 0 || enter_c >= g_portal_geom.nc)
    return INFINITY;

  float cached = g_portal_geom.p_entry_dist[2 * pi + dir];
  if (!(cached < 0.0f))
    return cached;

  struct swat3_vec3 e_pts[AI_ENTRY_CAND_MAX];
  float e_dists[AI_ENTRY_CAND_MAX];
  int ne = ai_collect_valid_entries(sim, pi, dir, e_pts, e_dists);
  float best_d = INFINITY;
  struct swat3_vec3 best_pt = g_portal_geom.p_floor[pi];
  for (int k = 0; k < ne; k++) {
    if (e_dists[k] < best_d) {
      best_d = e_dists[k];
      best_pt = e_pts[k];
    }
  }

  g_portal_geom.p_entry_dist[2 * pi + dir] = best_d;
  g_portal_geom.p_entry_pt[2 * pi + dir] = best_pt;
  return best_d;
}

static void ai_ban_portal_exit(const struct swat3_sa_portal *pr, int pi, int from_c,
                               uint8_t state_ok[2 * SWAT3_SA_MAX_PORTALS],
                               uint64_t ok_mask[6])
{
  for (int dir = 0; dir < 2; dir++) {
    int src = (dir == 0) ? pr->cell_b : pr->cell_a;
    if (from_c < 0 || src == from_c) {
      int s = 2 * pi + dir;
      state_ok[s] = 0u;
      ok_mask[s / 64] &= ~(UINT64_C(1) << (s % 64));
    }
  }
}

static int ai_heap_less(const float *dist, int a, int b)
{
  return dist[a] < dist[b] || (dist[a] == dist[b] && a < b);
}

static void ai_heap_up(uint16_t *heap, int16_t *pos, const float *dist, int i)
{
  while (i > 0) {
    int parent = (i - 1) / 2;
    if (!ai_heap_less(dist, heap[i], heap[parent])) break;
    uint16_t a = heap[i], b = heap[parent];
    heap[i] = b; heap[parent] = a; pos[a] = (int16_t)parent; pos[b] = (int16_t)i;
    i = parent;
  }
}

static const struct ai_portal_route_cache *ai_portal_route_get(
    const struct swat3_sim *sim, uint64_t sig, int target_c, int np_max,
    const uint8_t state_ok[2 * SWAT3_SA_MAX_PORTALS], const uint64_t ok_mask[6])
{
  struct ai_portal_route_cache *route = NULL;
  for (int i = 0; i < AI_PORTAL_ROUTE_CACHE_SLOTS; i++) {
    struct ai_portal_route_cache *slot = &g_portal_routes[i];
    if (slot->valid && slot->geom_sig == sig && slot->target_c == target_c &&
        memcmp(slot->ok_mask, ok_mask, sizeof slot->ok_mask) == 0) {
      route = slot;
      break;
    }
  }

  if (!route) {
    route = &g_portal_routes[g_portal_route_next];
    g_portal_route_next = (g_portal_route_next + 1) % AI_PORTAL_ROUTE_CACHE_SLOTS;
    route->valid = 1;
    route->geom_sig = sig;
    route->target_c = target_c;
    memcpy(route->ok_mask, ok_mask, sizeof route->ok_mask);

    const int nstates = 2 * np_max;
    uint8_t used[2 * SWAT3_SA_MAX_PORTALS];
    uint16_t heap[2 * SWAT3_SA_MAX_PORTALS];
    int16_t heap_pos[2 * SWAT3_SA_MAX_PORTALS];
    int heap_len = 0;
    for (int s = 0; s < nstates; s++) {
      route->pdist[s] = INFINITY;
      route->next_p[s] = -1;
      used[s] = 0u;
      heap_pos[s] = -1;
    }
    for (int pi = 0; pi < np_max; pi++) {
      const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
      for (int dir = 0; dir < 2; dir++) {
        if (!state_ok[2 * pi + dir])
          continue;
        int enter_c = (dir == 0) ? pr->cell_a : pr->cell_b;
        if (enter_c == target_c) {
          float ed = ai_portal_entry_dist(sim, pi, dir);
          if (isfinite(ed)) {
            route->pdist[2 * pi + dir] = 10.0f + ed;
            int s = 2 * pi + dir;
            if (isfinite(route->pdist[s])) {
              heap[heap_len] = (uint16_t)s;
              heap_pos[s] = (int16_t)heap_len++;
              ai_heap_up(heap, heap_pos, route->pdist, heap_pos[s]);
            }
          }
        }
      }
    }

    while (heap_len > 0) {
      int u = heap[0];
      heap_pos[u] = -1;
      --heap_len;
      if (heap_len > 0) {
        heap[0] = heap[heap_len];
        heap_pos[heap[0]] = 0;
        int i = 0;
        for (;;) {
          int child = 2 * i + 1;
          if (child >= heap_len) break;
          if (child + 1 < heap_len && ai_heap_less(route->pdist, heap[child + 1], heap[child])) child++;
          if (!ai_heap_less(route->pdist, heap[child], heap[i])) break;
          uint16_t a = heap[i], b = heap[child];
          heap[i] = b; heap[child] = a; heap_pos[a] = (int16_t)child; heap_pos[b] = (int16_t)i;
          i = child;
        }
      }
      used[u] = 1u;
      int pu = u >> 1;
      int du = u & 1;
      const struct swat3_sa_portal *up = &sim->sa.portals[pu];
      int u_from = (du == 0) ? up->cell_b : up->cell_a;
      int c_start = g_portal_geom.cell_off[u_from];
      int c_end = g_portal_geom.cell_off[u_from + 1];
      int iu = -1;
      for (int i = c_start; i < c_end; i++) {
        if ((int)g_portal_geom.cell_portals[i] == pu) {
          iu = i - c_start;
          break;
        }
      }
      if (iu < 0)
        continue;

      for (int i = c_start; i < c_end; i++) {
        int pv = g_portal_geom.cell_portals[i];
        if (pv == pu)
          continue;
        const struct swat3_sa_portal *vp = &sim->sa.portals[pv];
        int dv = (vp->cell_a == u_from) ? 0 : 1;
        int v = 2 * pv + dv;
        if (!state_ok[v] || used[v])
          continue;
        float ed = ai_portal_entry_dist(sim, pv, dv);
        if (!isfinite(ed))
          continue;
        float direct_lb = hypotf(dist_xz(g_portal_geom.p_floor[pv], g_portal_geom.p_floor[pu]),
                                 g_portal_geom.p_floor[pu].y - g_portal_geom.p_floor[pv].y);
        float pair_lb = (ed > direct_lb) ? ed : direct_lb;
        if (route->pdist[u] + 10.0f + pair_lb >= route->pdist[v] + 1e-3f)
          continue;
        float seg_d = ai_portal_pair_dist(sim, u_from, i - c_start, iu, pv, pu);
        if (!isfinite(seg_d))
          continue;
        float w = 10.0f + seg_d;
        if (route->pdist[u] + w < route->pdist[v]) {
          route->pdist[v] = route->pdist[u] + w;
          route->next_p[v] = (int16_t)pu;
          if (heap_pos[v] < 0) {
            heap[heap_len] = (uint16_t)v;
            heap_pos[v] = (int16_t)heap_len++;
          }
          ai_heap_up(heap, heap_pos, route->pdist, heap_pos[v]);
        }
      }
    }
  }
  return route;
}

static int ai_portal_next_hop(const struct swat3_sim *sim, struct swat3_vec3 ap,
                              struct swat3_vec3 npc_pos, int target_c,
                              int exclude_ap, int exclude_pi, uint8_t ban_mask, int ban_cell,
                              int overflow_rerouted, int *out_excl_slot,
                              int *out_alt_slot,
                              int *out_enter_cell, int *out_from_cell,
                              int *out_cur_pi,
                              int *out_next_pi,
                              int *out_mask_cleared,
                              struct swat3_vec3 *out_pt_pos,
                              struct swat3_vec3 *out_next_portal)
{
  if (out_from_cell)
    *out_from_cell = -1;
  if (out_cur_pi) *out_cur_pi = -1;
  if (out_next_pi) *out_next_pi = -1;
  if (out_mask_cleared) *out_mask_cleared = 0;
  if (out_excl_slot) *out_excl_slot = -1;
  if (out_alt_slot) *out_alt_slot = -1;
  if (!sim || !out_enter_cell || !out_pt_pos || !out_next_portal ||
      sim->sa.ncells <= 0 || sim->sa.nportals <= 0)
    return 0;

  int nc = sim->sa.ncells;
  if (nc > SWAT3_SA_MAX_CELLS)
    nc = SWAT3_SA_MAX_CELLS;
  if (target_c < 0 || target_c >= nc)
    return 0;

  int npc_c = swat3_sa_perception_cell_at(&sim->sa,
    (struct swat3_vec3){ npc_pos.x, npc_pos.y + 38.0f, npc_pos.z });
  int npc_strict_c = (npc_c >= 0 && npc_c < nc &&
                      ai_pos_in_cell_box(&sim->sa.cells[npc_c], npc_pos)) ? npc_c : -1;
  int np_max = sim->sa.nportals;
  if (np_max > SWAT3_SA_MAX_PORTALS)
    np_max = SWAT3_SA_MAX_PORTALS;

  uint64_t sig = ai_portal_step_sig(sim, nc, np_max);
  ai_portal_geom_ensure(sim, nc, np_max, sig);
  const struct swat3_vec3 *p_floor = g_portal_geom.p_floor;
  uint8_t p_ok_base[SWAT3_SA_MAX_PORTALS];
  for (int pi = 0; pi < np_max; pi++) {
    const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
    p_ok_base[pi] = 0u;
    if (!g_portal_geom.p_floor_ok[pi])
      continue;
    int is_locked = 0;
    if (ai_portal_door_blocked(sim, pr->door_idx, &is_locked) || is_locked)
      continue;
    p_ok_base[pi] = 1u;
  }
  uint8_t state_ok[2 * SWAT3_SA_MAX_PORTALS];
  uint64_t ok_mask[6] = {0};
  int src_c = (npc_strict_c >= 0) ? npc_strict_c : npc_c;
  int stale_cell_ap = 0;
  if (src_c >= 0 && src_c < nc) {
    int ap_is_portal = 0, ap_inc_src = 0;
    for (int pi = 0; pi < np_max; pi++) {
      const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
      if (!(dist_xz(ap, pr->pos) <= 1.0f && fabsf(ap.y - pr->pos.y) <= 1.0f))
        continue;
      ap_is_portal = 1;
      if (pr->cell_a == src_c || pr->cell_b == src_c)
        ap_inc_src = 1;
    }
    if (ap_is_portal && !ap_inc_src) {
      stale_cell_ap = 1;
    } else if (!ap_is_portal) {
      int ap_c = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){ ap.x, ap.y + 38.0f, ap.z });
      if (ap_c >= 0 && ap_c != src_c)
        stale_cell_ap = 1;
    }
  }
  if ((ban_mask != 0u || overflow_rerouted) &&
      (src_c < 0 || src_c >= nc || ban_cell != src_c)) {
    ban_mask = 0u;
    overflow_rerouted = 0;
    if (out_mask_cleared) *out_mask_cleared = 1;
  }
  uint8_t p_banned[SWAT3_SA_MAX_PORTALS] = {0};
  if (src_c >= 0 && src_c < nc) {
    int c_start = g_portal_geom.cell_off[src_c];
    int c_end = g_portal_geom.cell_off[src_c + 1];
    for (int i = c_start; i < c_end; i++) {
      int pi = g_portal_geom.cell_portals[i];
      int slot = i - c_start;
      if (slot < 8 && (ban_mask & (uint8_t)(1u << slot)) != 0)
        p_banned[pi] = 1u;
    }
  }
  int excl_pi = -1;
  if (exclude_pi >= 0 && exclude_pi < np_max) {
    excl_pi = exclude_pi;
  } else if (exclude_ap) {
    int best_inc = 0, best_unbanned = 0, best_open = 0;
    float best_ex_d2 = INFINITY;
    for (int pi = 0; pi < np_max; pi++) {
      if (!g_portal_geom.p_floor_ok[pi])
        continue;
      const struct swat3_sa_portal *pr = &sim->sa.portals[pi];
      float pd = dist_xz(ap, pr->pos);
      float dy = fabsf(ap.y - pr->pos.y);
      if (!(pd <= 1.0f && dy <= 1.0f))
        continue;
      int inc = (src_c >= 0 && (pr->cell_a == src_c || pr->cell_b == src_c)) ? 1 : 0;
      int unbanned = !p_banned[pi] ? 1 : 0;
      int open_ok = p_ok_base[pi] ? 1 : 0;
      float d2 = pd * pd + dy * dy;
      if (excl_pi < 0 || inc > best_inc ||
          (inc == best_inc &&
           (unbanned > best_unbanned ||
            (unbanned == best_unbanned &&
             (open_ok > best_open || (open_ok == best_open && d2 < best_ex_d2)))))) {
        excl_pi = pi;
        best_inc = inc;
        best_unbanned = unbanned;
        best_open = open_ok;
        best_ex_d2 = d2;
      }
    }
  }
  int excl_slot = -1;
  if (src_c >= 0 && src_c < nc) {
    int c_start = g_portal_geom.cell_off[src_c];
    int c_end = g_portal_geom.cell_off[src_c + 1];
    for (int i = c_start; i < c_end; i++) {
      int pi = g_portal_geom.cell_portals[i];
      if (pi == excl_pi)
        excl_slot = i - c_start;
    }
    if (out_excl_slot) *out_excl_slot = excl_slot;
  }
  for (int pi = 0; pi < np_max; pi++) {
    state_ok[2 * pi + 0] = p_ok_base[pi];
    state_ok[2 * pi + 1] = p_ok_base[pi];
    if (!p_ok_base[pi])
      continue;
    ok_mask[(2 * pi + 0) / 64] |= UINT64_C(1) << ((2 * pi + 0) % 64);
    ok_mask[(2 * pi + 1) / 64] |= UINT64_C(1) << ((2 * pi + 1) % 64);
  }
  for (int pi = 0; pi < np_max; pi++) {
    if (p_banned[pi])
      ai_ban_portal_exit(&sim->sa.portals[pi], pi, src_c, state_ok, ok_mask);
  }
  if (excl_pi >= 0 && excl_pi < np_max)
    ai_ban_portal_exit(&sim->sa.portals[excl_pi], excl_pi, src_c, state_ok, ok_mask);

  const struct ai_portal_route_cache *route =
    ai_portal_route_get(sim, sig, target_c, np_max, state_ok, ok_mask);
  const float *pdist = route->pdist;
  const int16_t *next_p = route->next_p;

  int cur_pi = -1;
  int cur_dir = 0;
  int fb_pi = -1, fb_dir = 0;
  float best_fb_d2 = INFINITY;
  int already_crossed_ap = 0;
  int crossed_pi = -1;
  int crossed_dir = 0;
  float best_cr_d2 = INFINITY;
  float best_d2 = INFINITY;
  for (int pi = 0; !exclude_ap && pi < np_max; pi++) {
    if (p_banned[pi] || (!state_ok[2 * pi + 0] && !state_ok[2 * pi + 1]))
      continue;
    const struct swat3_sa_portal *portal = &sim->sa.portals[pi];
    float pd = dist_xz(ap, portal->pos);
    float dy = fabsf(ap.y - portal->pos.y);
    if (!(pd <= 1.0f && dy <= 1.0f))
      continue;
    int ca = portal->cell_a, cb = portal->cell_b;
    if (npc_c >= 0 && ca != npc_c && cb != npc_c)
      continue;

    float d0 = pdist[2 * pi + 0];
    float d1 = pdist[2 * pi + 1];
    if (!isfinite(d0) && !isfinite(d1))
      continue;

    float d2 = pd * pd + dy * dy;
    int dir = -1;
    if (npc_strict_c >= 0) {
      if (npc_strict_c == target_c) {
        dir = (ca == target_c) ? 0 : ((cb == target_c) ? 1 : -1);
      } else if (cb == npc_strict_c) {
        if (isfinite(d0) && (ca == target_c || d0 < d1))
          dir = 0;
        else {
          if (isfinite(d1)) {
            already_crossed_ap = 1;
            if (crossed_pi < 0 || d2 < best_cr_d2 - 1e-4f ||
                (fabsf(d2 - best_cr_d2) <= 1e-4f && d1 < pdist[2 * crossed_pi + crossed_dir])) {
              crossed_pi = pi;
              crossed_dir = 1;
              best_cr_d2 = d2;
            }
          }
          if (isfinite(d0) && (fb_pi < 0 || d2 < best_fb_d2)) {
            fb_pi = pi;
            fb_dir = 0;
            best_fb_d2 = d2;
          }
        }
      } else if (ca == npc_strict_c) {
        if (isfinite(d1) && (cb == target_c || d1 < d0))
          dir = 1;
        else {
          if (isfinite(d0)) {
            already_crossed_ap = 1;
            if (crossed_pi < 0 || d2 < best_cr_d2 - 1e-4f ||
                (fabsf(d2 - best_cr_d2) <= 1e-4f && d0 < pdist[2 * crossed_pi + crossed_dir])) {
              crossed_pi = pi;
              crossed_dir = 0;
              best_cr_d2 = d2;
            }
          }
          if (isfinite(d1) && (fb_pi < 0 || d2 < best_fb_d2)) {
            fb_pi = pi;
            fb_dir = 1;
            best_fb_d2 = d2;
          }
        }
      }
    } else {
      if (target_c == ca && isfinite(d0))
        dir = 0;
      else if (target_c == cb && isfinite(d1))
        dir = 1;
      else if (d1 < d0)
        dir = 1;
      else if (d0 < d1)
        dir = 0;
      else if (npc_c == cb && isfinite(d0))
        dir = 0;
      else if (npc_c == ca && isfinite(d1))
        dir = 1;
      else if (isfinite(d0))
        dir = 0;
      else if (isfinite(d1))
        dir = 1;
    }
    if (dir < 0 || !state_ok[2 * pi + dir] || !isfinite(pdist[2 * pi + dir]))
      continue;

    float cur_pd = (cur_pi >= 0) ? pdist[2 * cur_pi + cur_dir] : INFINITY;
    if (cur_pi < 0 || d2 < best_d2 - 1e-4f ||
        (fabsf(d2 - best_d2) <= 1e-4f && pdist[2 * pi + dir] < cur_pd)) {
      cur_pi = pi;
      cur_dir = dir;
      best_d2 = d2;
    }
  }

  if (cur_pi < 0 && src_c >= 0 && src_c < nc && src_c != target_c) {
    int reroute_pi = -1;
    int reroute_slot = -1;
    float best_rd = INFINITY;
    int tier1_pi = -1, t1_slot = -1;
    float best_t1 = INFINITY;
    int tier2_pi = -1, t2_slot = -1;
    int c_start = g_portal_geom.cell_off[src_c];
    int c_end = g_portal_geom.cell_off[src_c + 1];
    for (int i = c_start; i < c_end; i++) {
      int pi = g_portal_geom.cell_portals[i];
      if (p_banned[pi] || pi == excl_pi || pi == crossed_pi || pi == fb_pi)
        continue;
      const struct swat3_sa_portal *rp = &sim->sa.portals[pi];
      int dir = (rp->cell_b == src_c) ? 0 : 1;
      if (!state_ok[2 * pi + dir])
        continue;
      float d = pdist[2 * pi + dir];
      if (!isfinite(d))
        continue;
      float walk_d = 0.0f;
      if (!ai_portal_cell_walkable(sim, npc_pos, p_floor[pi], &sim->sa.cells[src_c], &walk_d))
        continue;
      float total = walk_d + d;
      int slot = i - c_start;
      if (exclude_ap) {
        if (slot < 8) {
          if (total < best_t1) {
            best_t1 = total;
            tier1_pi = pi;
            t1_slot = slot;
          }
        } else {
          if (overflow_rerouted && excl_slot >= 8 && slot <= excl_slot)
            continue;
          if (tier2_pi < 0) {
            tier2_pi = pi;
            t2_slot = slot;
          }
        }
      } else if (total < best_rd) {
        best_rd = total;
        reroute_pi = pi;
        reroute_slot = slot;
      }
    }
    if (exclude_ap) {
      if (tier1_pi >= 0) {
        reroute_pi = tier1_pi;
        reroute_slot = t1_slot;
        best_rd = best_t1;
      } else {
        reroute_pi = tier2_pi;
        reroute_slot = t2_slot;
        best_rd = INFINITY;
      }
    }
    if (reroute_pi >= 0) {
      float fb_walk_d = INFINITY;
      int fb_cheaper = fb_pi >= 0 &&
        ai_portal_cell_walkable(sim, npc_pos, p_floor[fb_pi], &sim->sa.cells[src_c], &fb_walk_d) &&
        fb_walk_d + pdist[2 * fb_pi + fb_dir] < best_rd;
      if (!fb_cheaper) {
        *out_enter_cell = src_c;
        if (out_from_cell)
          *out_from_cell = -1;
        *out_pt_pos = ap;
        *out_next_portal = sim->sa.portals[reroute_pi].pos;
        if (out_cur_pi) *out_cur_pi = reroute_pi;
        if (out_alt_slot) *out_alt_slot = reroute_slot;
        return (already_crossed_ap || stale_cell_ap) ? 3 : 4;
      }
    }
  }

  if (cur_pi < 0 && !exclude_ap && crossed_pi >= 0) {
    cur_pi = crossed_pi;
    cur_dir = crossed_dir;
  }
  if (cur_pi < 0 && fb_pi >= 0) {
    cur_pi = fb_pi;
    cur_dir = fb_dir;
  }
  if (cur_pi < 0)
    return 0;

  const struct swat3_sa_portal *cur_p = &sim->sa.portals[cur_pi];
  int enter_c = (cur_dir == 0) ? cur_p->cell_a : cur_p->cell_b;
  int from_c  = (cur_dir == 0) ? cur_p->cell_b : cur_p->cell_a;
  *out_enter_cell = enter_c;
  if (out_from_cell)
    *out_from_cell = from_c;
  *out_pt_pos = cur_p->pos;
  if (enter_c == target_c) {
    if (out_cur_pi) *out_cur_pi = cur_pi;
    return 1;
  }

  int next_pi = next_p[2 * cur_pi + cur_dir];
  if (next_pi < 0 || next_pi == cur_pi || next_pi >= np_max)
    return 0;

  *out_next_portal = sim->sa.portals[next_pi].pos;
  if (out_cur_pi) *out_cur_pi = cur_pi;
  if (out_next_pi) *out_next_pi = next_pi;
  return 2;
}

static int ai_find_alt_exit_from_cell(
    const struct swat3_sim *sim,
    int enter_c, int from_c, int target_c,
    int cur_pi, int failed_next_pi,
    struct swat3_vec3 npc_pos, int passed_portal, uint8_t ban_mask, int overflow_rerouted,
    int *out_alt_pi, int *out_cur_slot, int *out_fail_slot, int *out_alt_slot, uint8_t *out_eff_mask,
    int *out_ban_fail, struct swat3_vec3 *out_walk_goal, struct swat3_vec3 *out_commit_entry,
    int *out_has_commit_entry, int *out_direct_advance)
{
  if (out_alt_pi) *out_alt_pi = -1;
  if (out_cur_slot) *out_cur_slot = -1;
  if (out_fail_slot) *out_fail_slot = -1;
  if (out_alt_slot) *out_alt_slot = -1;
  if (out_eff_mask) *out_eff_mask = 0u;
  if (out_ban_fail) *out_ban_fail = 1;
  if (out_has_commit_entry) *out_has_commit_entry = 0;
  if (out_direct_advance) *out_direct_advance = 0;
  if (out_walk_goal) *out_walk_goal = npc_pos;
  if (out_commit_entry) *out_commit_entry = npc_pos;
  if (!sim || !out_walk_goal || !out_commit_entry ||
      sim->sa.ncells <= 0 || sim->sa.nportals <= 0)
    return 0;
  int nc = sim->sa.ncells;
  if (nc > SWAT3_SA_MAX_CELLS) nc = SWAT3_SA_MAX_CELLS;
  int np_max = sim->sa.nportals;
  if (np_max > SWAT3_SA_MAX_PORTALS) np_max = SWAT3_SA_MAX_PORTALS;
  if (enter_c < 0 || enter_c >= nc || target_c < 0 || target_c >= nc || enter_c == target_c)
    return 0;

  uint64_t sig = ai_portal_step_sig(sim, nc, np_max);
  ai_portal_geom_ensure(sim, nc, np_max, sig);
  int c_start = g_portal_geom.cell_off[enter_c];
  int c_end = g_portal_geom.cell_off[enter_c + 1];
  uint8_t p_banned[SWAT3_SA_MAX_PORTALS] = {0};
  for (int i = c_start; i < c_end; i++) {
    int slot = i - c_start;
    if (slot < 8 && (ban_mask & (uint8_t)(1u << slot)) != 0)
      p_banned[g_portal_geom.cell_portals[i]] = 1u;
  }

  uint8_t state_ok[2 * SWAT3_SA_MAX_PORTALS];
  uint64_t ok_mask[6] = {0};
  for (int pi = 0; pi < np_max; pi++) {
    state_ok[2 * pi + 0] = 0u;
    state_ok[2 * pi + 1] = 0u;
    if (!g_portal_geom.p_floor_ok[pi])
      continue;
    int is_locked = 0;
    if (ai_portal_door_blocked(sim, sim->sa.portals[pi].door_idx, &is_locked) || is_locked)
      continue;
    state_ok[2 * pi + 0] = 1u;
    state_ok[2 * pi + 1] = 1u;
    ok_mask[(2 * pi + 0) / 64] |= UINT64_C(1) << ((2 * pi + 0) % 64);
    ok_mask[(2 * pi + 1) / 64] |= UINT64_C(1) << ((2 * pi + 1) % 64);
  }
  for (int pi = 0; pi < np_max; pi++) {
    if (p_banned[pi])
      ai_ban_portal_exit(&sim->sa.portals[pi], pi, enter_c, state_ok, ok_mask);
  }
  if (cur_pi >= 0 && cur_pi < np_max)
    ai_ban_portal_exit(&sim->sa.portals[cur_pi], cur_pi, enter_c, state_ok, ok_mask);
  if (failed_next_pi >= 0 && failed_next_pi < np_max)
    ai_ban_portal_exit(&sim->sa.portals[failed_next_pi], failed_next_pi, enter_c, state_ok, ok_mask);
  int fail_slot = -1;
  for (int i = c_start; i < c_end; i++) {
    int pi = g_portal_geom.cell_portals[i];
    if (pi == cur_pi && out_cur_slot) *out_cur_slot = i - c_start;
    if (pi == failed_next_pi) fail_slot = i - c_start;
  }
  if (out_fail_slot) *out_fail_slot = fail_slot;

  struct swat3_vec3 e_pts[AI_ENTRY_CAND_MAX];
  float e_dists[AI_ENTRY_CAND_MAX];
  int ne = 0;
  if (cur_pi >= 0 && cur_pi < np_max && g_portal_geom.p_floor_ok[cur_pi]) {
    int cur_dir = (sim->sa.portals[cur_pi].cell_a == enter_c) ? 0 : 1;
    if (isfinite(ai_portal_entry_dist(sim, cur_pi, cur_dir)))
      ne = ai_collect_valid_entries(sim, cur_pi, cur_dir, e_pts, e_dists);
  }

  const struct swat3_sa_cell *dest = &sim->sa.cells[enter_c];
  const struct swat3_sa_cell *from_cell =
    (from_c >= 0 && from_c < nc) ? &sim->sa.cells[from_c] : NULL;
  int fail_usable = 0;
  if (failed_next_pi >= 0 && failed_next_pi < np_max && failed_next_pi != cur_pi &&
      !p_banned[failed_next_pi] && g_portal_geom.p_floor_ok[failed_next_pi]) {
    int fail_locked = 0;
    if (!ai_portal_door_blocked(sim, sim->sa.portals[failed_next_pi].door_idx, &fail_locked) &&
        !fail_locked)
      fail_usable = 1;
  }
  for (int pass = 0; pass < (fail_usable ? 2 : 1); pass++) {
    if (pass == 1) {
      state_ok[2 * failed_next_pi + 0] = 1u;
      state_ok[2 * failed_next_pi + 1] = 1u;
      ok_mask[(2 * failed_next_pi + 0) / 64] |= UINT64_C(1) << ((2 * failed_next_pi + 0) % 64);
      ok_mask[(2 * failed_next_pi + 1) / 64] |= UINT64_C(1) << ((2 * failed_next_pi + 1) % 64);
    }
    const struct ai_portal_route_cache *route =
      ai_portal_route_get(sim, sig, target_c, np_max, state_ok, ok_mask);

    float t1_cost = INFINITY;
    int t1_alt_pi = -1, t1_slot = -1, t1_direct = 0, t1_has_commit = 0;
    int t2_alt_pi = -1, t2_slot = -1, t2_direct = 0, t2_has_commit = 0;
    struct swat3_vec3 t1_goal = npc_pos, t1_commit = npc_pos;
    struct swat3_vec3 t2_goal = npc_pos, t2_commit = npc_pos;
    int has_pt_conn = 0;

    for (int i = c_start; i < c_end; i++) {
      int alt_pi = g_portal_geom.cell_portals[i];
      if (p_banned[alt_pi] || alt_pi == cur_pi || alt_pi == failed_next_pi)
        continue;
      const struct swat3_sa_portal *alt_pr = &sim->sa.portals[alt_pi];
      int out_dir = (alt_pr->cell_b == enter_c) ? 0 : 1;
      if (!state_ok[2 * alt_pi + out_dir])
        continue;
      int alt_dest = (out_dir == 0) ? alt_pr->cell_a : alt_pr->cell_b;
      if (alt_dest == enter_c)
        continue;
      float rem_d = route->pdist[2 * alt_pi + out_dir];
      if (!isfinite(rem_d))
        continue;
      struct swat3_vec3 alt_f = g_portal_geom.p_floor[alt_pi];
      int slot = i - c_start;

      float pi_cost = INFINITY;
      int pi_direct = 0, pi_has_commit = 0;
      struct swat3_vec3 pi_goal = npc_pos, pi_commit = npc_pos;
      float wd = 0.0f;
      if (passed_portal && ai_portal_cell_walkable(sim, npc_pos, alt_f, dest, &wd) &&
          wd + rem_d < pi_cost) {
        pi_cost = wd + rem_d;
        pi_direct = 1;
        pi_has_commit = 0;
      }

      for (int k = 0; k < ne; k++) {
        float cross_d = 0.0f;
        if (!ai_portal_cell_walkable(sim, e_pts[k], alt_f, dest, &cross_d))
          continue;
        has_pt_conn = 1;
        if (!(dist_xz(npc_pos, e_pts[k]) > 1.0f))
          continue;
        struct swat3_vec3 goal_k = e_pts[k];
        if (!ai_seg_walkable_step(sim, npc_pos, e_pts[k], dest, from_cell, &wd)) {
          struct swat3_vec3 step_wp = e_pts[k];
          if (!ai_portal_cells_walkable(sim, npc_pos, e_pts[k], dest, from_cell, &step_wp, &wd) ||
              swat3_sa_perception_cell_at(&sim->sa,
                (struct swat3_vec3){ step_wp.x, step_wp.y + 38.0f, step_wp.z }) != enter_c ||
              !ai_pos_in_cell_box(dest, step_wp))
            continue;
          goal_k = step_wp;
        }
        if (wd + cross_d + rem_d < pi_cost) {
          pi_cost = wd + cross_d + rem_d;
          pi_direct = 0;
          pi_goal = goal_k;
          pi_commit = e_pts[k];
          pi_has_commit = 1;
        }
      }

      if (dist_xz(npc_pos, alt_f) > 1.0f) {
        struct swat3_vec3 step_wp = alt_f;
        if (ai_portal_cells_walkable(sim, npc_pos, alt_f, dest, from_cell, &step_wp, &wd)) {
          int wp_in_dest =
            (swat3_sa_perception_cell_at(&sim->sa,
               (struct swat3_vec3){ step_wp.x, step_wp.y + 38.0f, step_wp.z }) == enter_c &&
             ai_pos_in_cell_box(dest, step_wp));
          int direct_to_alt =
            (dist_xz(step_wp, alt_f) <= 0.5f && ai_pos_in_cell_box(dest, alt_f));
          if ((wp_in_dest || direct_to_alt) && wd + rem_d < pi_cost) {
            pi_cost = wd + rem_d;
            pi_direct = 0;
            pi_goal = step_wp;
            pi_commit = (dist_xz(step_wp, alt_f) <= 1.0f) ? alt_pr->pos : step_wp;
            pi_has_commit = 1;
          }
        }
      }

      if (!has_pt_conn && cur_pi >= 0 && cur_pi < np_max && g_portal_geom.p_floor_ok[cur_pi] &&
          ai_portal_cells_walkable(sim, g_portal_geom.p_floor[cur_pi], alt_f, dest, from_cell, NULL, NULL))
        has_pt_conn = 1;

      if (!isfinite(pi_cost))
        continue;
      if (slot < 8) {
        if (pi_cost < t1_cost) {
          t1_cost = pi_cost;
          t1_alt_pi = alt_pi;
          t1_slot = slot;
          t1_direct = pi_direct;
          t1_has_commit = pi_has_commit;
          t1_goal = pi_goal;
          t1_commit = pi_commit;
        }
      } else {
        if (overflow_rerouted && fail_slot >= 8 && slot <= fail_slot)
          continue;
        if (t2_alt_pi < 0) {
          t2_alt_pi = alt_pi;
          t2_slot = slot;
          t2_direct = pi_direct;
          t2_has_commit = pi_has_commit;
          t2_goal = pi_goal;
          t2_commit = pi_commit;
        }
      }
    }

    int use_t1 = t1_alt_pi >= 0;
    int best_alt_pi = use_t1 ? t1_alt_pi : t2_alt_pi;
    if (best_alt_pi >= 0) {
      if (out_eff_mask) *out_eff_mask = ban_mask;
      if (out_alt_pi) *out_alt_pi = best_alt_pi;
      if (out_alt_slot) *out_alt_slot = use_t1 ? t1_slot : t2_slot;
      *out_walk_goal = use_t1 ? t1_goal : t2_goal;
      *out_commit_entry = use_t1 ? t1_commit : t2_commit;
      if (out_has_commit_entry) *out_has_commit_entry = use_t1 ? t1_has_commit : t2_has_commit;
      if (out_direct_advance) *out_direct_advance = use_t1 ? t1_direct : t2_direct;
      if (out_ban_fail) *out_ban_fail = (pass == 0) ? 1 : 0;
      return 1;
    }
    if (has_pt_conn && cur_pi >= 0 && cur_pi < np_max && g_portal_geom.p_floor_ok[cur_pi]) {
      struct swat3_vec3 pt_f = g_portal_geom.p_floor[cur_pi];
      if (dist_xz(npc_pos, pt_f) > 0.5f &&
          ai_seg_walkable_step(sim, npc_pos, pt_f, from_cell, dest, NULL)) {
        *out_walk_goal = pt_f;
        if (out_has_commit_entry) *out_has_commit_entry = 0;
        if (out_direct_advance) *out_direct_advance = 0;
        if (out_ban_fail) *out_ban_fail = (pass == 0) ? 1 : 0;
        return 1;
      }
    }
  }
  return 0;
}

static void ai_commit_reroute_alert(struct swat3_sim *sim, size_t npc_idx,
                                    struct swat3_vec3 alt_next, int goal_c,
                                    int alt_slot, int excl_slot, int reset_mask, int src_c)
{
  sim->npc_alert_pos[npc_idx] = alt_next;
  sim->npc_has_alert[npc_idx] = 1u;
  if (reset_mask)
    ai_clear_reroute(sim, npc_idx);
  if (src_c >= 0 && src_c < SWAT3_SA_MAX_CELLS) {
    if (excl_slot >= 0 && excl_slot < 8)
      sim->npc_reroute_mask[npc_idx] |= (uint8_t)(1u << excl_slot);
    sim->npc_reroute_cell[npc_idx] =
      (sim->npc_reroute_mask[npc_idx] != 0u || alt_slot >= 8) ? (uint8_t)(src_c + 1) : 0u;
    sim->npc_alert_kind[npc_idx] =
      (uint8_t)(((alt_slot >= 8) ? (3u + SWAT3_SA_MAX_CELLS) : 3u) + (unsigned)goal_c);
  } else {
    ai_clear_reroute(sim, npc_idx);
    sim->npc_alert_kind[npc_idx] = (uint8_t)(3u + (unsigned)goal_c);
  }
}

static int ai_try_reroute_alert(struct swat3_sim *sim, size_t npc_idx,
                                struct swat3_vec3 ap, struct swat3_vec3 npc_pos,
                                int target_c, int rerouted, int exclude_pi)
{
  if (!sim || npc_idx >= sim->nnpcs || npc_idx >= SWAT3_MAX_NPCS ||
      (sim->npcs[npc_idx].ai_flags & SWAT3_AI_FLAG_HAD_LOS))
    return 0;
  int goal_c = target_c;
  if (goal_c < 0 && sim->sa.ncells > 0) {
    int c = swat3_sa_perception_cell_at(&sim->sa,
      (struct swat3_vec3){ ap.x, ap.y + 38.0f, ap.z });
    int npc_c = swat3_sa_perception_cell_at(&sim->sa,
      (struct swat3_vec3){ npc_pos.x, npc_pos.y + 38.0f, npc_pos.z });
    if (c >= 0 && c < sim->sa.ncells && c < SWAT3_SA_MAX_CELLS && c != npc_c)
      goal_c = c;
  }
  if (goal_c < 0 || goal_c >= SWAT3_SA_MAX_CELLS)
    return 0;
  const uint8_t ban_mask = sim->npc_reroute_mask[npc_idx];
  const int ban_cell = (int)sim->npc_reroute_cell[npc_idx] - 1;
  const int has_excl = (exclude_pi >= 0 && exclude_pi < sim->sa.nportals);
  int alt_enter, alt_from;
  int alt_pi = -1, alt_slot = -1;
  struct swat3_vec3 alt_pt, alt_next;
  int excl_slot = -1;
  if (has_excl) {
    int mask_cleared = 0;
    alt_pi = -1;
    alt_slot = -1;
    int nh_excl = ai_portal_next_hop(sim, ap, npc_pos, goal_c, 1, exclude_pi, ban_mask, ban_cell, rerouted, &excl_slot,
                                     &alt_slot, &alt_enter, &alt_from, &alt_pi, NULL, &mask_cleared, &alt_pt, &alt_next);
    if ((nh_excl == 3 || nh_excl == 4) && alt_pi >= 0 && alt_pi != exclude_pi) {
      ai_commit_reroute_alert(sim, npc_idx, alt_next, goal_c, alt_slot, excl_slot, mask_cleared || nh_excl == 3, alt_enter);
      return 1;
    }
    return 0;
  }
  alt_pi = -1;
  alt_slot = -1;
  int hop0_cleared = 0;
  int hop0 = ai_portal_next_hop(sim, ap, npc_pos, goal_c, 0, -1, ban_mask, ban_cell, rerouted, NULL,
                                &alt_slot, &alt_enter, &alt_from, &alt_pi, NULL, &hop0_cleared, &alt_pt, &alt_next);
  if ((hop0 == 3 || ((!rerouted || hop0_cleared) && hop0 == 4)) && alt_pi >= 0) {
    sim->npc_alert_pos[npc_idx] = alt_next;
    sim->npc_has_alert[npc_idx] = 1u;
    if (hop0 == 3 || hop0_cleared)
      ai_clear_reroute(sim, npc_idx);
    int hop0_over = (alt_slot >= 8 && alt_enter >= 0 && alt_enter < SWAT3_SA_MAX_CELLS);
    if (hop0_over)
      sim->npc_reroute_cell[npc_idx] = (uint8_t)(alt_enter + 1);
    sim->npc_alert_kind[npc_idx] =
      (uint8_t)((hop0_over ? (3u + SWAT3_SA_MAX_CELLS) : 3u) + (unsigned)goal_c);
    return 1;
  }
  alt_pi = -1;
  alt_slot = -1;
  int hop1_cleared = 0;
  int hop1 = ai_portal_next_hop(sim, ap, npc_pos, goal_c, 1, -1, ban_mask, ban_cell, rerouted, &excl_slot,
                                &alt_slot, &alt_enter, &alt_from, &alt_pi, NULL, &hop1_cleared, &alt_pt, &alt_next);
  if ((hop1 == 3 || hop1 == 4) && alt_pi >= 0 &&
      (excl_slot >= 0 || dist_xz(ap, alt_next) > 1.0f || fabsf(ap.y - alt_next.y) > 1.0f)) {
    ai_commit_reroute_alert(sim, npc_idx, alt_next, goal_c, alt_slot, excl_slot, hop1_cleared || hop1 == 3, alt_enter);
    return 1;
  }
  return 0;
}

static int ai_match_ap_portal(const struct swat3_sim *sim, struct swat3_vec3 ap,
                              int npc_cell_i, int *out_open, int *out_door, int *out_same_pi,
                              int *out_chosen_pi)
{
  int matched = 0, has_inc = 0;
  int best_inc_open_pi = -1, best_any_open_pi = -1;
  float best_inc_d2 = INFINITY, best_any_d2 = INFINITY;
  *out_open = 0;
  *out_door = -1;
  *out_same_pi = -1;
  if (out_chosen_pi) *out_chosen_pi = -1;
  for (int pi = 0; pi < sim->sa.nportals; pi++) {
    const struct swat3_sa_portal *portal = &sim->sa.portals[pi];
    float pd = dist_xz(ap, portal->pos);
    float dy = fabsf(ap.y - portal->pos.y);
    if (!(pd <= 1.0f && dy <= 1.0f))
      continue;
    matched = 1;
    int inc = (npc_cell_i >= 0 &&
               (portal->cell_a == npc_cell_i || portal->cell_b == npc_cell_i));
    if (inc)
      has_inc = 1;
    int is_locked = 0;
    if (ai_portal_door_blocked(sim, portal->door_idx, &is_locked) || is_locked)
      continue;
    float d2 = pd * pd + dy * dy;
    if (inc) {
      if (best_inc_open_pi < 0 || d2 < best_inc_d2) {
        best_inc_open_pi = pi;
        best_inc_d2 = d2;
      }
    } else if (best_any_open_pi < 0 || d2 < best_any_d2) {
      best_any_open_pi = pi;
      best_any_d2 = d2;
    }
  }
  int chosen_pi = has_inc ? best_inc_open_pi : best_any_open_pi;
  if (chosen_pi >= 0) {
    if (out_chosen_pi) *out_chosen_pi = chosen_pi;
    const struct swat3_sa_portal *cp = &sim->sa.portals[chosen_pi];
    *out_open = 1;
    if (cp->door_idx >= 0 && (size_t)cp->door_idx < sim->ndoors)
      *out_door = cp->door_idx;
    if (has_inc)
      *out_same_pi = chosen_pi;
  }
  return matched;
}

static int ai_pos_matches_other_portal(const struct swat3_sim *sim, struct swat3_vec3 pos,
                                       struct swat3_vec3 allowed_pt)
{
  if (dist_xz(pos, allowed_pt) <= 1.0f && fabsf(pos.y - allowed_pt.y) <= 1.0f)
    return 0;
  for (int pi = 0; pi < sim->sa.nportals; pi++) {
    struct swat3_vec3 pt = sim->sa.portals[pi].pos;
    if (dist_xz(pos, pt) <= 1.0f && fabsf(pos.y - pt.y) <= 1.0f)
      return 1;
  }
  return 0;
}

static const struct swat3_sa_cell *ai_find_near_other_cell(const struct swat3_sim *sim,
                                                          struct swat3_vec3 pos, int skip_c)
{
  const struct swat3_sa_cell *best_cell = NULL;
  float best_cd = 4.0f;
  for (int c = 0; c < sim->sa.ncells; c++) {
    if (c == skip_c)
      continue;
    const struct swat3_sa_cell *cc = &sim->sa.cells[c];
    if (cc->bmax.x < cc->bmin.x || pos.y < cc->bmin.y - 8.0f || pos.y > cc->bmax.y + 8.0f)
      continue;
    float cd = ai_xz_dist_to_cell(cc, pos);
    if (cd <= best_cd) {
      best_cd = cd;
      best_cell = cc;
    }
  }
  return best_cell;
}

static int ai_set_sound_alert(struct swat3_sim *sim, size_t npc_idx,
                              struct swat3_vec3 npc_pos, struct swat3_vec3 alert_pos,
                              uint8_t new_kind)
{
  const int had_alt = sim->tac_graph && npc_idx < SWAT3_TAC_MAX_NPCS &&
                      sim->tac_graph->npc[npc_idx].alt_route != 0u;
  const int kind_changed = new_kind != sim->npc_alert_kind[npc_idx];
  const int new_target = !sim->npc_has_alert[npc_idx] ||
                         fabsf(sim->npc_alert_pos[npc_idx].y - alert_pos.y) > 48.0f ||
                         dist_xz(sim->npc_alert_pos[npc_idx], alert_pos) > 256.0f ||
                         (sim->sa.ncells > 0 &&
                          swat3_sa_cell_at(&sim->sa, sim->npc_alert_pos[npc_idx]) !=
                          swat3_sa_cell_at(&sim->sa, alert_pos));

  int new_tc = ai_alert_target_cell(new_kind);
  int npc_c = -1, mask_for_npc_c = 0;
  if (sim->npc_has_alert[npc_idx] && new_tc >= 0) {
    uint8_t cur_kind = sim->npc_alert_kind[npc_idx];
    int cur_tc = ai_alert_target_cell(cur_kind);
    int cur_rerouted = ai_alert_is_rerouted(cur_kind);
    struct swat3_vec3 cur_ap = sim->npc_alert_pos[npc_idx];
    npc_c = (sim->sa.ncells > 0) ? swat3_sa_perception_cell_at(&sim->sa,
      (struct swat3_vec3){ npc_pos.x, npc_pos.y + 38.0f, npc_pos.z }) : -1;
    mask_for_npc_c = (npc_c >= 0 && npc_c < SWAT3_SA_MAX_CELLS &&
                      sim->npc_reroute_cell[npc_idx] == (uint8_t)(npc_c + 1));
    int cur_valid_in_cell = 0, cur_is_interior = 0, cur_same_pi = -1;
    int cur_chosen_pi = -1;
    if (cur_tc == new_tc) {
      int cur_open = 0, cur_door = -1;
      int cur_matched = ai_match_ap_portal(sim, cur_ap, npc_c, &cur_open, &cur_door,
                                           &cur_same_pi, &cur_chosen_pi);
      if (cur_matched) {
        if (cur_open && cur_same_pi >= 0 && npc_c >= 0 && npc_c < sim->sa.ncells) {
          const int geom = (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys));
          struct swat3_vec3 cur_f = cur_ap;
          int cur_ok = !geom ||
            (swat3_sim_find_floor_y(sim, cur_ap.x, cur_ap.y + 16.0f, cur_ap.z, &cur_f.y) &&
             fabsf(cur_f.y - cur_ap.y) <= 168.0f);
          if (cur_ok && ai_portal_cell_walkable(sim, npc_pos, cur_f, &sim->sa.cells[npc_c], NULL))
            cur_valid_in_cell = 1;
        } else if (cur_open && npc_c < 0 && cur_chosen_pi >= 0 && cur_chosen_pi < sim->sa.nportals) {
          const struct swat3_sa_portal *cp = &sim->sa.portals[cur_chosen_pi];
          const struct swat3_sa_cell *ca_c =
            (cp->cell_a >= 0 && cp->cell_a < sim->sa.ncells) ? &sim->sa.cells[cp->cell_a] : NULL;
          const struct swat3_sa_cell *cb_c =
            (cp->cell_b >= 0 && cp->cell_b < sim->sa.ncells && cp->cell_b != cp->cell_a)
              ? &sim->sa.cells[cp->cell_b] : NULL;
          const int geom = (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys));
          struct swat3_vec3 cur_f = cur_ap;
          int cur_ok = !geom ||
            (swat3_sim_find_floor_y(sim, cur_ap.x, cur_ap.y + 16.0f, cur_ap.z, &cur_f.y) &&
             fabsf(cur_f.y - cur_ap.y) <= 168.0f);
          if (cur_ok && (ca_c || cb_c) &&
              ai_portal_cells_walkable(sim, npc_pos, cur_f,
                                       ca_c ? ca_c : cb_c, ca_c ? cb_c : NULL, NULL, NULL))
            cur_valid_in_cell = 1;
        }
      } else if (sim->sa.ncells > 0) {
        int ap_c = swat3_sa_perception_cell_at(&sim->sa,
          (struct swat3_vec3){ cur_ap.x, cur_ap.y + 38.0f, cur_ap.z });
        if (ap_c >= 0 && ap_c < sim->sa.ncells && (ap_c == npc_c || npc_c < 0)) {
          const struct swat3_sa_cell *d_cell = &sim->sa.cells[ap_c];
          const struct swat3_sa_cell *n_cell =
            (npc_c >= 0 && npc_c < sim->sa.ncells)
              ? ((npc_c != ap_c) ? &sim->sa.cells[npc_c] : NULL)
              : ai_find_near_other_cell(sim, npc_pos, ap_c);
          if (ai_portal_cells_walkable(sim, npc_pos, cur_ap, d_cell, n_cell, NULL, NULL)) {
            cur_valid_in_cell = 1;
            cur_is_interior = 1;
          }
        }
      }
    } else if (cur_kind == 2u && sim->sa.ncells > 0) {
      int cur_dc = swat3_sa_perception_cell_at(&sim->sa,
        (struct swat3_vec3){ cur_ap.x, cur_ap.y + 38.0f, cur_ap.z });
      if (cur_dc == new_tc && cur_dc >= 0 && cur_dc < sim->sa.ncells) {
        int link_ok = (npc_c == cur_dc || npc_c < 0);
        for (int pi = 0; !link_ok && pi < sim->sa.nportals; pi++) {
          const struct swat3_sa_portal *portal = &sim->sa.portals[pi];
          if ((portal->cell_a == npc_c && portal->cell_b == cur_dc) ||
              (portal->cell_b == npc_c && portal->cell_a == cur_dc)) {
            int is_locked = 0;
            if (!ai_portal_door_blocked(sim, portal->door_idx, &is_locked) && !is_locked)
              link_ok = 1;
          }
        }
        if (link_ok) {
          const struct swat3_sa_cell *d_cell = &sim->sa.cells[cur_dc];
          const struct swat3_sa_cell *n_cell =
            (npc_c >= 0 && npc_c < sim->sa.ncells && npc_c != cur_dc)
              ? &sim->sa.cells[npc_c]
              : ((npc_c < 0) ? ai_find_near_other_cell(sim, npc_pos, cur_dc) : NULL);
          if (ai_portal_cells_walkable(sim, npc_pos, cur_ap, d_cell, n_cell, NULL, NULL)) {
            cur_valid_in_cell = 1;
            cur_is_interior = 1;
          }
        }
      }
    }
    if (cur_valid_in_cell) {
      if (cur_is_interior)
        return 0;
      if (dist_xz(cur_ap, alert_pos) <= 1.0f && fabsf(cur_ap.y - alert_pos.y) <= 1.0f)
        return 0;
      int new_open = 0, new_door = -1, new_same_pi = -1;
      int new_matched = ai_match_ap_portal(sim, alert_pos, npc_c, &new_open, &new_door, &new_same_pi, NULL);
      if (new_matched && !new_open)
        return 0;
      if (new_matched && npc_c >= 0 && new_same_pi < 0)
        return 0;
      if (cur_rerouted && npc_c < 0)
        return 0;
      if (new_same_pi >= 0 && npc_c >= 0 && npc_c < sim->sa.ncells) {
        int nc = sim->sa.ncells;
        if (nc > SWAT3_SA_MAX_CELLS)
          nc = SWAT3_SA_MAX_CELLS;
        int np_max = sim->sa.nportals;
        if (np_max > SWAT3_SA_MAX_PORTALS)
          np_max = SWAT3_SA_MAX_PORTALS;

        uint64_t sig = ai_portal_step_sig(sim, nc, np_max);
        ai_portal_geom_ensure(sim, nc, np_max, sig);
        if (new_same_pi >= np_max || !g_portal_geom.p_floor_ok[new_same_pi] ||
            !ai_portal_cell_walkable(sim, npc_pos, g_portal_geom.p_floor[new_same_pi],
                                     &sim->sa.cells[npc_c], NULL))
          return 0;
        int new_slot = -1;
        if (npc_c < g_portal_geom.nc) {
          int c_start = g_portal_geom.cell_off[npc_c];
          int c_end = g_portal_geom.cell_off[npc_c + 1];
          for (int i = c_start; i < c_end; i++) {
            if (g_portal_geom.cell_portals[i] == new_same_pi) {
              new_slot = i - c_start;
              break;
            }
          }
        }
        if (new_slot < 0 || (mask_for_npc_c &&
            ((new_slot < 8 && (sim->npc_reroute_mask[npc_idx] & (uint8_t)(1u << new_slot)) != 0) ||
             (cur_rerouted && new_slot >= 8))))
          return 0;
      }
    } else {
      ai_clear_reroute(sim, npc_idx);
    }
  } else {
    ai_clear_reroute(sim, npc_idx);
  }
  if (npc_c >= 0 && !mask_for_npc_c)
    ai_clear_reroute(sim, npc_idx);
  if (new_target ||
      (had_alt &&
       (kind_changed ||
        fabsf(sim->tac_graph->npc[npc_idx].alt_goal.y - alert_pos.y) > 48.0f ||
        dist_xz(sim->tac_graph->npc[npc_idx].alt_goal, alert_pos) > 480.0f)))
    ai_clear_alt_route(sim, npc_idx);
  sim->npc_alert_pos[npc_idx] = alert_pos;
  sim->npc_has_alert[npc_idx] = 1u;
  sim->npc_alert_kind[npc_idx] = new_kind;
  return 1;
}

static void swat3_ai_step_impl(struct swat3_sim *sim)
{
  if (!sim)
    return;
  if (sim->tick == 0 || wp_cache_sim != sim) {
    memset(npc_wp_cache, 0, sizeof npc_wp_cache);
    memset(officer_wp_cache, 0, sizeof officer_wp_cache);
    wp_cache_sim = sim;
  }
  g_step_sim = sim;
  ai_clear_step_signatures();
  const float dt = 1.0f / 30.0f;

  step_ai_element_lead(sim);

  /* Record 10-David breadcrumb ring (32" spacing) so
   * separated officers on FALL_IN trace back through doorways and corners. */
  if (sim->player.health > 0) {
    if (sim->player_trail_count == 0u) {
      sim->player_trail[0] = sim->player.pos;
      sim->player_trail_head = 0u;
      sim->player_trail_count = 1u;
    } else {
      struct swat3_vec3 last_bc =
          sim->player_trail[sim->player_trail_head % SWAT3_PLAYER_TRAIL_MAX];
      if (dist_xz(sim->player.pos, last_bc) >= 32.0f ||
          fabsf(sim->player.pos.y - last_bc.y) >= 14.0f) {
        sim->player_trail_head =
            (uint8_t)((sim->player_trail_head + 1u) % SWAT3_PLAYER_TRAIL_MAX);
        sim->player_trail[sim->player_trail_head] = sim->player.pos;
        if (sim->player_trail_count < SWAT3_PLAYER_TRAIL_MAX)
          sim->player_trail_count++;
      }
    }
  }

  /* Latch the approach side of door-clearing orders on their initial tick so
   * if 10-David later follows the element through the doorway, entry goals,
   * post-entry restraint, and room-clear completion never flip sides. */
  for (int t = 0; t < 2; t++) {
    int lt_idx = 0, lt_door = -1;
    struct swat3_vec3 lt_tgt = sim->cmd_target;
    enum swat3_tac_order lt_cmd = officer_effective_order(
        sim, t == 0 ? 1 : 3, &lt_idx, &lt_tgt, &lt_door);
    if (order_is_active_clear(lt_cmd) && order_is_door_tactic(lt_cmd) &&
        !(sim->cmd_state.team_flags[t] & 4u)) {
      int eff_d = ai_resolve_order_door(sim, lt_tgt, lt_door);
      if (ai_valid_door_idx(sim, eff_d)) {
        struct swat3_vec3 dmid, fb = sim->player.pos;
        int m_ord = 0;
        for (size_t m = 0; m < sim->nnpcs; m++) {
          const struct swat3_npc *po = &sim->npcs[m];
          if (!po->active || po->role != SWAT3_ROLE_OFFICER ||
              po->state == SWAT3_NPC_INCAPACITATED || po->human_controlled)
            continue;
          m_ord++;
          int ps = swat3_sim_officer_slot_of_npc(sim, m);
          if (ps < 1) ps = m_ord;
          int pt = ((ps == 3 || ps == 4) || (ps > 4 && ((ps - 1) & 2))) ? 1 : 0;
          if (pt == t) { fb = po->pos; break; }
        }
        float tx = 1.f, tz = 0.f, nx = 0.f, nz = 1.f;
        ai_door_axes(sim, &sim->doors[eff_d], &dmid, &tx, &tz, &nx, &nz);
        float sgn = ai_door_approach_sgn(sim, &sim->doors[eff_d], -1, fb, nx, nz, dmid);
        sim->cmd_state.team_flags[t] = (uint8_t)(
            (sim->cmd_state.team_flags[t] & ~8u) | 4u | (sgn < 0.f ? 8u : 0u));
      }
    }
  }

  int any_bang = (sim->active_cmd == SWAT3_CMD_BANG_CLEAR) ||
                 (sim->cmd_state.elem_order == SWAT3_ORDER_BANG_CLEAR ||
                  sim->cmd_state.elem_order == SWAT3_ORDER_BREACH_BANG ||
                  sim->cmd_state.elem_order == SWAT3_ORDER_GAS_CLEAR ||
                  sim->cmd_state.elem_order == SWAT3_ORDER_BREACH_GAS) ||
                 (sim->cmd_state.team_order[0] == SWAT3_ORDER_BANG_CLEAR ||
                  sim->cmd_state.team_order[0] == SWAT3_ORDER_BREACH_BANG ||
                  sim->cmd_state.team_order[0] == SWAT3_ORDER_GAS_CLEAR ||
                  sim->cmd_state.team_order[0] == SWAT3_ORDER_BREACH_GAS ||
                  sim->cmd_state.team_order[1] == SWAT3_ORDER_BANG_CLEAR ||
                  sim->cmd_state.team_order[1] == SWAT3_ORDER_BREACH_BANG ||
                  sim->cmd_state.team_order[1] == SWAT3_ORDER_GAS_CLEAR ||
                  sim->cmd_state.team_order[1] == SWAT3_ORDER_BREACH_GAS) ||
                 ((sim->swat4.flags & SWAT4_SIM_ACTIVE) &&
                  (sim->swat4.team_cmd[0] == (uint8_t)(SWAT3_CMD_BANG_CLEAR + 1) ||
                   sim->swat4.team_cmd[1] == (uint8_t)(SWAT3_CMD_BANG_CLEAR + 1)));
  if (!any_bang) {
    for (size_t di = 0; di < sim->ndoors; di++)
      sim->doors[di].bang_pending = 0;
  }

  struct {
    const struct swat3_npc *officer;
    struct swat3_vec3 eye;
  } swat_officers[SWAT3_MAX_NPCS];
  size_t swat_officer_count = 0;
  int has_human_peer = 0;

  /* 1. Step squad officers (human & AI) so suspects see and react to all officers. */
  int officer_slot = 0;
  uint64_t loop_start = ai_profile.active ? SDL_GetPerformanceCounter() : 0;
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS; i++) {
    struct swat3_npc *off = &sim->npcs[i];
    if (!off->active || off->role != SWAT3_ROLE_OFFICER ||
        off->state == SWAT3_NPC_INCAPACITATED)
      continue;
    if (off->stun_sec > 0.0f) {
      off->stun_sec -= dt;
      if (off->stun_sec < 0.0f)
        off->stun_sec = 0.0f;
    }
    if (off->health > 0) {
      swat_officers[swat_officer_count].officer = off;
      swat_officers[swat_officer_count].eye = swat3_sim_officer_eye(off);
      swat_officer_count++;
      if (off->human_controlled)
        has_human_peer = 1;
    }
    if (off->human_controlled)
      continue;
    if (off->kit.muzzle_flash_ticks > 0)
      off->kit.muzzle_flash_ticks--;
    if (off->fire_cooldown > 0)
      off->fire_cooldown--;
    if (off->stun_sec > 0.0f || off->inj.gas_ticks > 0) {
      officer_slot++;
      continue;
    }

    int eff_slot = swat3_sim_officer_slot_of_npc(sim, i);
    if (eff_slot < 1)
      eff_slot = officer_slot + 1;
    int tidx = 0;
    int hint_door = -1;
    struct swat3_vec3 cmd_tgt = sim->cmd_target;
    enum swat3_tac_order ocmd = officer_effective_order(sim, eff_slot, &tidx, &cmd_tgt, &hint_door);
    struct swat3_vec3 goal = off->pos;
    int restrain_idx = -1;
    unsigned disable_ord = 0u;
    int has_disable_tgt = 0;
    struct swat3_vec3 disable_pos = off->pos;

    if (ocmd == SWAT3_ORDER_RESTRAIN_SECURE) {
      float best_d = 1e9f;
      int evac_idx = -1;
      float best_evac_d = 1e9f;
      for (size_t k = 0; k < sim->nnpcs; k++) {
        const struct swat3_npc *cn = &sim->npcs[k];
        if (!cn->active)
          continue;
        float d = dist_xz(off->pos, cn->pos);
        if (cn->role != SWAT3_ROLE_OFFICER && cn->state == SWAT3_NPC_SURRENDERING) {
          if (d < best_d) {
            best_d = d;
            restrain_idx = (int)k;
          }
        } else if (cn->role == SWAT3_ROLE_OFFICER &&
                   cn->state == SWAT3_NPC_INCAPACITATED && !cn->reported_toc) {
          if (d < best_evac_d) {
            best_evac_d = d;
            evac_idx = (int)k;
          }
        }
      }
      if (restrain_idx < 0 && evac_idx >= 0)
        restrain_idx = evac_idx;
      if (restrain_idx >= 0)
        goal = sim->npcs[restrain_idx].pos;
    } else if (ocmd == SWAT3_ORDER_DISABLE) {
      has_disable_tgt = ai_find_nearest_device(sim, off->pos, 640.0f, &disable_pos, &disable_ord);
      if (has_disable_tgt)
        goal = disable_pos;
    } else if (sim->loaded != 0 && order_is_active_clear(ocmd)) {
      /* Smart post-entry room security: once the officer has entered past any
       * target doorway and no armed hostile threat is in LOS, assign ONLY the
       * single nearest eligible AI officer within the 320" room-clear radius
       * to cuff an interior surrendering contact while peers hold overwatch. */
      struct swat3_vec3 o_eye_r = { off->pos.x, off->pos.y + 56.f, off->pos.z };
      if (!ai_officer_room_hot(sim, off)) {
        float best_sd = 320.0f;
        for (size_t k = 0; k < sim->nnpcs; k++) {
          const struct swat3_npc *cn = &sim->npcs[k];
          if (!cn->active || cn->role == SWAT3_ROLE_OFFICER ||
              cn->state != SWAT3_NPC_SURRENDERING || cn->stun_sec > 0.0f ||
              fabsf(cn->pos.y - off->pos.y) > 48.f)
            continue;
          if (!ai_officer_clear_can_restrain(sim, off, tidx, officer_slot, ocmd,
                                             cmd_tgt, hint_door, cn->pos))
            continue;
          float cd = dist_xz(off->pos, cn->pos);
          struct swat3_vec3 cn_eye = { cn->pos.x, cn->pos.y + 44.f, cn->pos.z };
          if (cd >= best_sd || !ai_door_los(sim, o_eye_r, cn_eye, -1))
            continue;
          size_t nearest = SIZE_MAX;
          float nd = 320.0f;
          int peer_ord = 0;
          for (size_t m = 0; m < sim->nnpcs; m++) {
            const struct swat3_npc *peer = &sim->npcs[m];
            if (!peer->active || peer->role != SWAT3_ROLE_OFFICER ||
                peer->state == SWAT3_NPC_INCAPACITATED || peer->human_controlled)
              continue;
            int cur_p_slot = peer_ord++;
            if (peer->stun_sec > 0.0f || peer->inj.gas_ticks > 0 ||
                fabsf(peer->pos.y - cn->pos.y) > 48.f)
              continue;
            float pd = dist_xz(peer->pos, cn->pos);
            if (pd >= 320.0f)
              continue;
            int p_slot = swat3_sim_officer_slot_of_npc(sim, m);
            if (p_slot < 1) p_slot = cur_p_slot + 1;
            int p_tidx = 0, p_door = -1;
            struct swat3_vec3 p_tgt = sim->cmd_target;
            enum swat3_tac_order p_cmd = officer_effective_order(sim, p_slot, &p_tidx, &p_tgt, &p_door);
            if (!ai_officer_clear_can_restrain(sim, peer, p_tidx, cur_p_slot, p_cmd,
                                               p_tgt, p_door, cn->pos))
              continue;
            struct swat3_vec3 peer_eye = { peer->pos.x, peer->pos.y + 56.f, peer->pos.z };
            if (!ai_door_los(sim, peer_eye, cn_eye, -1))
              continue;
            if (pd < nd || (pd == nd && m < nearest)) {
              nearest = m;
              nd = pd;
            }
          }
          if (nearest == i) {
            best_sd = cd;
            restrain_idx = (int)k;
          }
        }
        if (restrain_idx >= 0)
          goal = sim->npcs[restrain_idx].pos;
      }
    }

    if (restrain_idx < 0 && !has_disable_tgt) {
      if (ocmd == SWAT3_ORDER_FALL_IN) {
        /* Staggered 2x2 SWAT 3 escort formation behind 10-David:
         * - Holds current position when already in [32", 104"] with LOS and no
         *   inter-officer overlap so turning 180 deg in place never orbits.
         * - Yields aside immediately if 10-David steps within < 32" (doorways/halls).
         * - Places Red 1/2 at 46" +- 20" and Blue 1/2 at 74" +- 24" along the trail. */
        float pdx = off->pos.x - sim->player.pos.x;
        float pdz = off->pos.z - sim->player.pos.z;
        float pdist = hypotf(pdx, pdz);
        struct swat3_vec3 p_eye = { sim->player.pos.x, sim->player.pos.y + 52.0f, sim->player.pos.z };
        struct swat3_vec3 o_eye_cur = { off->pos.x, off->pos.y + 52.0f, off->pos.z };
        int same_deck = (fabsf(off->pos.y - sim->player.pos.y) <= 36.0f);
        int los = same_deck && ai_door_los(sim, p_eye, o_eye_cur, -1);
        int crowded = officer_overlaps_peer(sim, i, off->pos, 24.0f);
        int same_room = 1;
        if (sim->sa.ncells > 1 && pdist > 64.0f) {
          int pc = swat3_sa_perception_cell_at(&sim->sa, p_eye);
          int oc = swat3_sa_perception_cell_at(&sim->sa, o_eye_cur);
          if (pc >= 0 && oc >= 0 && pc != oc)
            same_room = 0;
        }
        if (los && same_room && !crowded && pdist >= 32.0f && pdist <= 104.0f) {
          goal = off->pos;
        } else if (!los) {
          goal = sim->player.pos;
          if (!isfinite(route_approach(sim, off->pos, sim->player.pos)) &&
              sim->player_trail_count > 0u) {
            uint8_t cnt = sim->player_trail_count;
            if (cnt > SWAT3_PLAYER_TRAIL_MAX) cnt = SWAT3_PLAYER_TRAIL_MAX;
            for (uint8_t t = 0u; t < cnt; t++) {
              uint8_t ti = (uint8_t)((sim->player_trail_head + SWAT3_PLAYER_TRAIL_MAX - t) %
                                     SWAT3_PLAYER_TRAIL_MAX);
              struct swat3_vec3 bc = sim->player_trail[ti];
              if (dist_xz(off->pos, bc) > 16.0f &&
                  isfinite(route_approach(sim, off->pos, bc))) {
                goal = bc;
                break;
              }
            }
          }
        } else {
          static const float slot_lat[4]  = { -20.0f, 20.0f, -24.0f, 24.0f };
          static const float slot_dist[4] = {  46.0f, 46.0f,  74.0f, 74.0f };
          const unsigned si = (unsigned)officer_slot & 3u;
          float lat = slot_lat[si];
          float ux = 0.0f, uz = 0.0f;
          if (pdist > 1.0f) {
            ux = pdx / pdist;
            uz = pdz / pdist;
          } else {
            ux = -cosf(sim->player.yaw_rad);
            uz = -sinf(sim->player.yaw_rad);
          }
          float px = -uz, pz = ux;
          float want_r = (pdist < 34.0f) ? 46.0f : slot_dist[si];
          struct swat3_vec3 cand_a = {
            sim->player.pos.x + ux * want_r + px * lat,
            sim->player.pos.y,
            sim->player.pos.z + uz * want_r + pz * lat
          };
          struct swat3_vec3 cand_b = {
            sim->player.pos.x + ux * want_r - px * lat,
            sim->player.pos.y,
            sim->player.pos.z + uz * want_r - pz * lat
          };
          struct swat3_vec3 eye_a = { cand_a.x, cand_a.y + 52.0f, cand_a.z };
          struct swat3_vec3 eye_b = { cand_b.x, cand_b.y + 52.0f, cand_b.z };
          if (swat3_sa_segment_clear(&sim->sa, &sim->scn, p_eye, eye_a) &&
              !officer_overlaps_peer(sim, i, cand_a, 24.0f)) {
            goal = cand_a;
          } else if (pdist < 34.0f &&
                     swat3_sa_segment_clear(&sim->sa, &sim->scn, p_eye, eye_b) &&
                     !officer_overlaps_peer(sim, i, cand_b, 24.0f)) {
            goal = cand_b;
          } else {
            struct swat3_vec3 center = {
              sim->player.pos.x + ux * want_r,
              sim->player.pos.y,
              sim->player.pos.z + uz * want_r
            };
            struct swat3_vec3 center_eye = { center.x, center.y + 52.0f, center.z };
            goal = swat3_sa_segment_clear(&sim->sa, &sim->scn, p_eye, center_eye)
                 ? center : sim->player.pos;
          }
        }
      } else if (order_is_door_tactic(ocmd)) {
        hint_door = ai_resolve_order_door(sim, cmd_tgt, hint_door);
        if (ai_valid_door_idx(sim, hint_door)) {
          const struct swat3_door *dd = &sim->doors[hint_door];
          struct swat3_vec3 dmid;
          float tx = 1.f, tz = 0.f, nx = 0.f, nz = 1.f;
          ai_door_axes(sim, dd, &dmid, &tx, &tz, &nx, &nz);
          float sgn = ai_door_approach_sgn(
              sim, dd, order_is_active_clear(ocmd) ? tidx : -1,
              off->pos, nx, nz, dmid);
          int hold_outside = (ocmd == SWAT3_ORDER_STACK ||
                              ocmd == SWAT3_ORDER_TRY_DOOR ||
                              ocmd == SWAT3_ORDER_PICK_LOCK ||
                              ocmd == SWAT3_ORDER_MIRROR ||
                              ocmd == SWAT3_ORDER_DEPLOY_C2 ||
                              ocmd == SWAT3_ORDER_DEPLOY_SLUG ||
                              dd->locked ||
                              (dd->door_flags & SWAT3_DOOR_WEDGED) ||
                              fabsf(dd->open_deg) < 35.f ||
                              dd->bang_pending != 0u);
          struct swat3_vec3 dmid_eye = { dmid.x, dmid.y + 44.f, dmid.z };
          if (hold_outside) {
            const float lat[3] = {
              (officer_slot & 1) ? 18.f : -18.f,
              (officer_slot & 1) ? 9.f : -9.f, 0.f
            };
            float back = 28.f + (officer_slot >= 2 ? 16.f : 0.f);
            goal = (struct swat3_vec3){
              dmid.x + nx * (sgn * 22.f), dmid.y, dmid.z + nz * (sgn * 22.f)
            };
            for (int j = 0; j < 3; j++) {
              struct swat3_vec3 cand = {
                dmid.x + nx * (sgn * back) + tx * lat[j],
                dmid.y,
                dmid.z + nz * (sgn * back) + tz * lat[j]
              };
              float fy;
              if (ai_door_los(sim, (struct swat3_vec3){ cand.x, cand.y + 44.f, cand.z },
                              dmid_eye, hint_door) &&
                  (sim->loaded != 1 ||
                   (swat3_sim_find_floor_y(sim, cand.x, dmid.y + 24.f, cand.z, &fy) &&
                    fabsf(fy - dmid.y) <= 22.f))) {
                goal = cand;
                break;
              }
            }
          } else {
            /* Buttonhook / cross dynamic room entry once doorway is open & clear of bang */
            goal = ai_door_entry_goal(sim, dd, tidx, off->pos, officer_slot, NULL, NULL, NULL);
          }
        } else {
          float side = ((float)officer_slot - 1.5f) * 22.0f;
          goal = cmd_tgt;
          goal.x += side;
        }
      } else if (ocmd != SWAT3_ORDER_COVER_HOLD &&
                 ocmd != SWAT3_ORDER_RESTRAIN_SECURE &&
                 ocmd != SWAT3_ORDER_DISABLE) {
        float side = ((float)officer_slot - 1.5f) * 22.0f;
        goal = cmd_tgt;
        goal.x += side;
      }
    }

    struct swat3_vec3 final_goal = goal;
    float stop_radius = (ocmd == SWAT3_ORDER_DISABLE) ? 42.f : 18.f;
    if (ocmd != SWAT3_ORDER_COVER_HOLD &&
        !(ocmd == SWAT3_ORDER_FALL_IN &&
          goal.x == off->pos.x && goal.y == off->pos.y && goal.z == off->pos.z)) {
      struct ai_npc_wp_cache *entry = &officer_wp_cache[i];
      uint64_t door_sig = ai_current_door_sig(sim);
      if (entry->valid && entry->scene_gen == sim->scene_generation &&
          entry->polys == sim->scn.polys && entry->door_sig == door_sig &&
          sim->tick >= entry->tick && sim->tick - entry->tick < 4u &&
          dist_xz(entry->goal, goal) < 1.0f && fabsf(entry->goal.y - goal.y) < 1.0f &&
          dist_xz(off->pos, entry->wp) > 12.0f) {
        goal = entry->wp;
        stop_radius = entry->stop_r;
      } else {
        struct swat3_vec3 target = goal;
        goal = squad_move_goal(sim, off->pos, goal, &stop_radius);
        *entry = (struct ai_npc_wp_cache){sim->scene_generation, sim->scn.polys,
          door_sig, sim->tick, target, goal, stop_radius, 0, 1, {0, 0, 0}, 0};
      }
    } else {
      officer_wp_cache[i].valid = 0;
    }
    float dx = goal.x - off->pos.x;
    float dz = goal.z - off->pos.z;
    float d = sqrtf(dx * dx + dz * dz);
    if (ocmd != SWAT3_ORDER_FALL_IN && ocmd != SWAT3_ORDER_COVER_HOLD &&
        d < 36.0f && officer_overlaps_peer(sim, i, goal, 24.0f) &&
        !officer_overlaps_peer(sim, i, off->pos, 24.0f))
      d = 0.0f;
    int moved_this_tick = 0;
    float step_len = 0.0f;
    if (d > stop_radius && ocmd != SWAT3_ORDER_COVER_HOLD) {
      float spd = (sim->roe_mode == SWAT3_ROE_DYNAMIC) ? 5.2f : 3.8f;
      if (ocmd == SWAT3_ORDER_FALL_IN) {
        float pdist_cur = dist_xz(off->pos, sim->player.pos);
        if (pdist_cur > 160.0f)
          spd = 6.2f;
        else if (pdist_cur > 105.0f)
          spd = (sim->roe_mode == SWAT3_ROE_DYNAMIC) ? 5.6f : 4.5f;
        else
          spd = (sim->roe_mode == SWAT3_ROE_DYNAMIC) ? 5.0f : 3.6f;
      }
      if (off->inj.leg_injury > 0)
        spd *= 1.0f - 0.5f * ((float)off->inj.leg_injury * 0.01f);
      if (spd > d)
        spd = d;
      /* Auto-open any unlocked closed door within 56" along our movement vector
       * during FALL_IN / RESTRAIN_SECURE so officers rejoin smoothly while closed
       * rooms under MOVE_CLEAR still wait for an explicit breach/open command. */
      if (ocmd == SWAT3_ORDER_FALL_IN ||
          ocmd == SWAT3_ORDER_RESTRAIN_SECURE) {
        float ux = dx / d, uz = dz / d;
        for (size_t di = 0; di < sim->ndoors; di++) {
          struct swat3_door *ud = &sim->doors[di];
          if (swat3_door_is_deleted(ud) || swat3_door_is_trigger_only(ud) ||
              ud->locked || (ud->door_flags & SWAT3_DOOR_WEDGED) ||
              fabsf(ud->max_deg) < 10.f || fabsf(ud->target_deg) >= 10.f)
            continue;
          struct swat3_vec3 ud_mid = swat3_door_midpoint(sim, ud);
          if (fabsf(ud_mid.y - off->pos.y) > 72.f)
            continue;
          float ddx = ud_mid.x - off->pos.x, ddz = ud_mid.z - off->pos.z;
          float ddist = hypotf(ddx, ddz);
          if (ddist <= 56.f && (ddist < 22.f || (ddx * ux + ddz * uz) > ddist * 0.25f))
            ai_set_door_open_target(ud);
        }
      }
      struct swat3_vec3 pre_pos = off->pos;
      int stepped = ai_walk_steered_officer(sim, i, officer_slot, &off->pos, dx / d, dz / d, spd,
                                  (fabsf(final_goal.y - off->pos.y) <= 24.0f &&
                                   fabsf(goal.y - off->pos.y) <= 24.0f), goal.y);
      if (!stepped) officer_wp_cache[i].valid = 0;
      float step_dx = off->pos.x - pre_pos.x;
      float step_dz = off->pos.z - pre_pos.z;
      step_len = hypotf(step_dx, step_dz);
      moved_this_tick = step_len > 0.05f;
      /* Keep weapon pointed downrange when side-stepping / back-stepping < 38" to yield space */
      if (moved_this_tick && !(ocmd == SWAT3_ORDER_FALL_IN && d < 38.0f &&
                              dist_xz(off->pos, sim->player.pos) < 58.0f)) {
        if (step_len > 0.65f || d > 24.0f) {
          float move_yaw = (step_len > 0.65f) ? direction_angle(step_dz, step_dx)
                                              : direction_angle(dz, dx);
          ai_turn_toward_yaw(off, move_yaw, 0.18f);
        } else {
          ai_orient_officer_sector(sim, off, officer_slot, ocmd, hint_door);
        }
      } else if (moved_this_tick) {
        ai_orient_officer_sector(sim, off, officer_slot, ocmd, hint_door);
      }
      off->pitch_rad = 0.0f;
    }

    if (ocmd == SWAT3_ORDER_FALL_IN && d > stop_radius &&
        dist_xz(off->pos, sim->player.pos) > 120.0f && step_len < 0.6f) {
      if (sim->officer_stuck_ticks[i] < 250u)
        sim->officer_stuck_ticks[i]++;
      if (sim->officer_stuck_ticks[i] >= 90u) {
        struct swat3_vec3 reloc = off->pos;
        int found_reloc = 0;
        const float off_pd = dist_xz(off->pos, sim->player.pos);
        float best_step_pd = off_pd - 24.0f;
        struct swat3_vec3 step_reloc = off->pos;
        struct swat3_vec3 trail_reloc = off->pos;
        int found_step = 0, found_trail = 0;
        if (sim->player_trail_count > 0u) {
          uint8_t cnt = sim->player_trail_count;
          if (cnt > SWAT3_PLAYER_TRAIL_MAX) cnt = SWAT3_PLAYER_TRAIL_MAX;
          struct swat3_vec3 bc_pos[SWAT3_PLAYER_TRAIL_MAX];
          struct swat3_vec3 bc_cand[SWAT3_PLAYER_TRAIL_MAX];
          float bc_pd[SWAT3_PLAYER_TRAIL_MAX];
          uint8_t bc_gok[SWAT3_PLAYER_TRAIL_MAX] = {0};
          uint8_t bc_elig[SWAT3_PLAYER_TRAIL_MAX] = {0};
          uint8_t bc_reach[SWAT3_PLAYER_TRAIL_MAX] = {0};
          uint8_t ucnt = 0;
          for (int k = 0; k < cnt; k++) {
            int t = cnt - 1 - k;
            size_t ti = (sim->player_trail_head + SWAT3_PLAYER_TRAIL_MAX - t) %
                        SWAT3_PLAYER_TRAIL_MAX;
            struct swat3_vec3 p = sim->player_trail[ti];
            struct swat3_vec3 cand = p;
            uint8_t gok = swat3_sim_walk_ai(sim, &cand, 0.f, 0.f, 36.f) ? 1u : 0u;
            struct swat3_vec3 gp = gok ? cand : p;
            if (ucnt > 0 && dist_xz(gp, bc_pos[ucnt - 1]) < 4.0f &&
                fabsf(gp.y - bc_pos[ucnt - 1].y) < 4.0f)
              continue;
            bc_pos[ucnt] = gp;
            bc_gok[ucnt] = gok;
            float pd = dist_xz(gp, sim->player.pos);
            bc_pd[ucnt] = pd;
            if (gok && pd >= 40.0f && fabsf(cand.y - off->pos.y) <= 96.0f &&
                !officer_overlaps_peer(sim, i, cand, 24.0f)) {
              bc_cand[ucnt] = cand;
              bc_elig[ucnt] = 1u;
            }
            ucnt++;
          }
          const float forward_x = cosf(sim->player.yaw_rad);
          const float forward_z = sinf(sim->player.yaw_rad);
          struct ai_route_cache rcache = {0};
          int found_outside_reloc = 0;
          for (int pass = 0; pass < 2 && !found_outside_reloc; pass++) {
            for (int step = 0; step < (int)ucnt; step++) {
              int k = (pass == 0) ? ((int)ucnt - 1 - step) : step;
              if (pass == 0) {
                if (!bc_elig[k] || !ai_has_walkable_route_cached(sim, off->pos, bc_cand[k], &rcache))
                  continue;
                bc_reach[k] = 1u;
              } else {
                if (!bc_reach[k]) {
                  if (k == 0 && !bc_elig[0] && bc_gok[0] &&
                      fabsf(bc_pos[0].y - off->pos.y) <= 96.0f &&
                      ai_has_walkable_route_cached(sim, off->pos, bc_pos[0], &rcache))
                    bc_reach[0] = 1u;
                  else if (k > 0 && bc_reach[k - 1] && bc_gok[k] &&
                           fabsf(bc_pos[k].y - bc_pos[k - 1].y) <= 96.0f &&
                           ai_has_walkable_route_cached(sim, bc_pos[k - 1], bc_pos[k], &rcache))
                    bc_reach[k] = 1u;
                }
                if (!bc_reach[k] || !bc_elig[k])
                  continue;
              }
              struct swat3_vec3 cand = bc_cand[k];
              float pd = bc_pd[k];
              if (!found_trail && pd < off_pd && dist_xz(cand, off->pos) >= 24.0f) {
                trail_reloc = cand;
                found_trail = 1;
              }
              if (pd < best_step_pd) {
                best_step_pd = pd;
                step_reloc = cand;
                found_step = 1;
              }
              if (pd > 180.0f || pd >= off_pd ||
                  (dist_xz(cand, off->pos) < 24.0f && fabsf(cand.y - off->pos.y) < 18.0f) ||
                  !ai_seg_walkable_clear(sim, cand, sim->player.pos, -1))
                continue;
              const float facing = ((cand.x - sim->player.pos.x) * forward_x +
                                    (cand.z - sim->player.pos.z) * forward_z) / pd;
              const int outside_view = facing <= 0.35f;
              if (found_reloc && !outside_view)
                continue;
              reloc = cand;
              found_reloc = 1;
              if (outside_view) {
                found_outside_reloc = 1;
                break;
              }
            }
          }
        }
        if (found_reloc || found_step || found_trail)
          off->pos = found_reloc ? reloc : (found_step ? step_reloc : trail_reloc);
        sim->officer_stuck_ticks[i] = 0u;
      }
    } else if (step_len >= 0.6f || ocmd != SWAT3_ORDER_FALL_IN ||
               dist_xz(off->pos, sim->player.pos) <= 120.0f) {
      sim->officer_stuck_ticks[i] = 0u;
    }

    if (ocmd != SWAT3_ORDER_COVER_HOLD)
      ai_apply_officer_separation(sim, i, off, officer_slot);

    if (ocmd == SWAT3_ORDER_FALL_IN) {
      off->crouched = (uint8_t)(!moved_this_tick && sim->player.crouched &&
                                dist_xz(off->pos, sim->player.pos) <= 120.0f);
    } else if (ocmd != SWAT3_ORDER_COVER_HOLD) {
      off->crouched = 0u;
    }

    if (order_is_door_tactic(ocmd))
      ai_officer_door_action(sim, off, tidx, ocmd, hint_door);

    if (ocmd == SWAT3_ORDER_DISABLE && has_disable_tgt &&
        off->kit.util_counts[SWAT3_UTIL_TOOLKIT] > 0u &&
        dist_xz(off->pos, disable_pos) <= 72.0f &&
        fabsf(off->pos.y - disable_pos.y) <= 72.0f) {
      sim->disarmed_devices |= (1ULL << disable_ord);
      sim->sa.disarmed_devices = sim->disarmed_devices;
      swat3_sim_compute_score(sim);
      swat3_sim_push_radio(sim, "Element: Device disarmed and rendered safe.");
    }

    if ((ocmd == SWAT3_ORDER_DEPLOY_BANG || ocmd == SWAT3_ORDER_DEPLOY_GAS ||
         ocmd == SWAT3_ORDER_DEPLOY_CHEM) &&
        !(sim->cmd_state.team_flags[tidx] & 4u)) {
      struct swat3_vec3 tpos = cmd_tgt;
      tpos = swat3_items_clamp_los(sim, (struct swat3_vec3){ off->pos.x, off->pos.y + 24.0f, off->pos.z }, tpos);
      if (ocmd == SWAT3_ORDER_DEPLOY_BANG && off->kit.flashbangs > 0) {
        off->kit.flashbangs--;
        off->kit.util_counts[SWAT3_UTIL_FLASHBANG] = (uint8_t)off->kit.flashbangs;
        sim->cmd_state.team_flags[tidx] |= 4u;
        swat3_items_detonate_flashbang(sim, tpos);
        swat3_sim_push_radio(sim, "Element: Deploying flashbang!");
      } else if (ocmd == SWAT3_ORDER_DEPLOY_GAS &&
                 off->kit.util_counts[SWAT3_UTIL_CSGAS] > 0u) {
        off->kit.util_counts[SWAT3_UTIL_CSGAS]--;
        sim->cmd_state.team_flags[tidx] |= 4u;
        swat3_items_spawn_gas(sim, tpos);
        swat3_sim_push_radio(sim, "Element: Deploying CS gas!");
      } else if (ocmd == SWAT3_ORDER_DEPLOY_CHEM &&
                 off->kit.util_counts[SWAT3_UTIL_CHEMLITE] > 0u &&
                 sim->nchemlites < SWAT3_MAX_CHEMLITES) {
        off->kit.util_counts[SWAT3_UTIL_CHEMLITE]--;
        sim->cmd_state.team_flags[tidx] |= 4u;
        sim->chemlites[sim->nchemlites++] = (struct swat3_chemlite){
          .active = 1u,
          .pos = off->pos
        };
        swat3_sim_push_radio(sim, "Element: Chemlite dropped.");
      }
    }

    /* Cuff ordered or nearby surrendering contact / evacuate downed officer & report to TOC */
    if (restrain_idx >= 0) {
      struct swat3_npc *t = &sim->npcs[restrain_idx];
      if (t->role == SWAT3_ROLE_OFFICER && t->state == SWAT3_NPC_INCAPACITATED &&
          !t->reported_toc && swat3_sim_can_reach(sim, off->pos, t->pos, 48.f)) {
        (void)swat3_sim_evacuate_downed_officer(sim,
            swat3_sim_officer_slot_of_npc(sim, i), t, &off->report);
      } else if (t->role != SWAT3_ROLE_OFFICER &&
                 swat3_sim_can_reach(sim, off->pos, t->pos, 42.f)) {
        swat3_sim_restrain_contact(sim, t, &off->report);
        if (t->role == SWAT3_ROLE_SUSPECT && !t->friendly)
          swat3_sim_push_radio(sim, "10-David to TOC: Suspect restrained, ready for evac.");
        else
          swat3_sim_push_radio(sim, "10-David to TOC: Civilian safe and secured.");
      }
    }

    /* Secure nearby dropped weapons */
    for (size_t dr = 0; dr < sim->ndrops; dr++) {
      if (sim->drops[dr].active && !sim->drops[dr].secured &&
          swat3_sim_can_reach(sim, off->pos, sim->drops[dr].pos, 48.f)) {
        swat3_sim_secure_drop(sim, &sim->drops[dr], &off->report);
      }
    }

    /* LAPD RoE: return fire ONLY on actively engaging hostile armed suspects in LOS */
    int engaged_hostile = 0;
    for (size_t k = 0; k < sim->nnpcs; k++) {
      struct swat3_npc *s = &sim->npcs[k];
      if (!s->active || s->role != SWAT3_ROLE_SUSPECT || s->friendly ||
          s->state != SWAT3_NPC_ENGAGING || !s->armed)
        continue;
      struct swat3_vec3 o_eye = { off->pos.x, off->pos.y + 58.f, off->pos.z };
      struct swat3_vec3 s_eye = { s->pos.x, s->pos.y + 54.f, s->pos.z };
      if (!ai_line_of_fire_blocked(sim, (int)i, (int)k, o_eye, s_eye) &&
          swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                           o_eye, off->yaw_rad, 120.0f, s_eye, 1)) {
        engaged_hostile = 1;
        float eng_yaw = direction_angle(s->pos.z - off->pos.z, s->pos.x - off->pos.x);
        ai_turn_toward_yaw(off, eng_yaw, 0.72f);
        float aim_d = dist_xz(off->pos, s->pos);
        float aim_pitch = (aim_d > 1.0f) ? direction_angle((s->pos.y + 44.0f) - o_eye.y, aim_d) : 0.0f;
        off->pitch_rad = aim_pitch;
        float ydiff = fmodf(eng_yaw - off->yaw_rad, 6.28318530718f);
        if (ydiff > 3.14159265359f) ydiff -= 6.28318530718f;
        else if (ydiff < -3.14159265359f) ydiff += 6.28318530718f;
        if (off->fire_cooldown == 0 && off->stun_sec <= 0.0f && fabsf(ydiff) <= 0.35f) {
          off->yaw_rad = eng_yaw;
          int marks = (sim->roster.officers && off->officer_id >= 1 &&
                       off->officer_id < SWAT3_ROSTER_COUNT)
                      ? (int)sim->roster.officers[off->officer_id].marksmanship : 10;
          if (swat3_sim_difficulty_active(sim)) {
            int o_diff = swat3_sim_get_difficulty(sim);
            marks += (o_diff == 0) ? sim->ballistics.cfg.easy_officer_mark_mod
                   : (o_diff >= 2) ? sim->ballistics.cfg.hard_officer_mark_mod : 0;
          }
          if (marks < 0) marks = 0; else if (marks > 10) marks = 10;
          int base_cd = 75 - (57 * marks) / 10;
          off->fire_cooldown = base_cd + (base_cd * (int)off->inj.arm_injury * 60) / 10000;
          const struct swat3_weapon *og = swat3_weapon_get(&sim->weapons, off->kit.active_wpn);
          off->kit.muzzle_flash_ticks = (og && og->flash_mul > 0.f) ? 1 : 0;
          emit_ai_gunshot(sim, off->kit.active_wpn, off->pos);
          enum swat3_npc_state prev_st = s->state;
          swat3_ballistics_fire(sim, (int)i, o_eye, eng_yaw, aim_pitch, og,
                                off->kit.ammo_slot, NULL);
          if (s->state == SWAT3_NPC_INCAPACITATED && prev_st != SWAT3_NPC_INCAPACITATED)
            swat3_sim_push_radio(sim, "Element: Suspect down! Need EMT at our pos.");
          break;
        }
      }
    }

    /* SWAT 3 Spatial Awareness Contact Spotting, Callouts, Compliance & Sector Coverage:
     * 1. Spot un-restrained contacts in LOS across all orders, orient aim onto them,
     *    call out suspects/civilians on radio, and issue compliance challenges.
     * 2. Otherwise when stationary, orient toward audible sim->sa sound arrival_dir
     *    or cover nearby doorways/portals and rear security ("six"). */
    const int is_active_clear =
        (ocmd == SWAT3_ORDER_MOVE_CLEAR ||
         ocmd == SWAT3_ORDER_OPEN_CLEAR || ocmd == SWAT3_ORDER_BANG_CLEAR ||
         ocmd == SWAT3_ORDER_GAS_CLEAR || ocmd == SWAT3_ORDER_BREACH_CLEAR ||
         ocmd == SWAT3_ORDER_BREACH_BANG || ocmd == SWAT3_ORDER_BREACH_GAS);
    int spotted_contact = 0;
    if (!engaged_hostile && ocmd != SWAT3_ORDER_COVER_HOLD && sim->tick > 0u) {
      struct swat3_vec3 o_eye = { off->pos.x, off->pos.y + 58.f, off->pos.z };
      float best_cd = 340.0f;
      size_t best_ck = SIZE_MAX;
      for (size_t k = 0; k < sim->nnpcs; k++) {
        const struct swat3_npc *cn = &sim->npcs[k];
        if (!cn->active || cn->role == SWAT3_ROLE_OFFICER || cn->friendly ||
            cn->state == SWAT3_NPC_SURRENDERING || cn->state == SWAT3_NPC_CUFFED ||
            cn->state == SWAT3_NPC_INCAPACITATED)
          continue;
        float cd = dist_xz(off->pos, cn->pos);
        if (fabsf(cn->pos.y - off->pos.y) > 84.f || cd > best_cd)
          continue;
        struct swat3_vec3 c_eye = { cn->pos.x, cn->pos.y + 52.f, cn->pos.z };
        float fov = (cd < 110.0f) ? 200.0f : 150.0f;
        if (swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                             o_eye, off->yaw_rad, fov, c_eye, 1)) {
          best_cd = cd;
          best_ck = k;
        }
      }
      if (best_ck != SIZE_MAX) {
        const struct swat3_npc *cn = &sim->npcs[best_ck];
        spotted_contact = 1;
        if (!moved_this_tick) {
          ai_turn_toward_yaw(off, direction_angle(cn->pos.z - off->pos.z, cn->pos.x - off->pos.x), 0.72f);
          off->pitch_rad = (best_cd > 1.0f)
                         ? direction_angle((cn->pos.y + 44.0f) - o_eye.y, best_cd) : 0.0f;
        }
        if (ocmd != SWAT3_ORDER_COVER_HOLD &&
            ((sim->tick + (uint64_t)officer_slot * 11u) % 45u) == 0u) {
          if (best_cd <= 175.0f &&
              (is_active_clear || sim->roe_mode == SWAT3_ROE_DYNAMIC ||
               cn->state == SWAT3_NPC_ALERTED || swat3_role_is_noncombatant(cn->role))) {
            swat3_ai_notify_officer_shout(sim, off);
            char rmsg[96];
            snprintf(rmsg, sizeof rmsg,
                     "%s: LAPD SWAT! %s - hands in the air!",
                     officer_callsign(eff_slot),
                     (cn->role == SWAT3_ROLE_SUSPECT && cn->armed)
                         ? "Armed suspect" : "Contact");
            swat3_sim_push_radio(sim, rmsg);
          } else if (((sim->tick + (uint64_t)officer_slot * 11u) % 90u) == 0u) {
            char rmsg[96];
            snprintf(rmsg, sizeof rmsg, "%s: %s in sight!",
                     officer_callsign(eff_slot),
                     (cn->role == SWAT3_ROLE_SUSPECT && cn->armed)
                         ? "Armed suspect"
                         : (swat3_role_is_noncombatant(cn->role) ? "Civilian" : "Suspect"));
            swat3_sim_push_radio(sim, rmsg);
          }
        }
      }
    }
    if (!engaged_hostile && !spotted_contact && !moved_this_tick) {
      ai_orient_officer_sector(sim, off, officer_slot, ocmd, hint_door);
      if (is_active_clear && restrain_idx < 0 &&
          d <= stop_radius + 4.0f &&
          dist_xz(off->pos, final_goal) <= 32.0f &&
          fabsf(off->pos.y - final_goal.y) <= 48.0f &&
          !(sim->cmd_state.team_flags[tidx] & 2u)) {
        const int both_elem = ai_team_follows_elem(sim, 0) &&
                              ai_team_follows_elem(sim, 1);
        int door_ok = 1;
        if (order_is_door_tactic(ocmd) && ai_valid_door_idx(sim, hint_door)) {
          const struct swat3_door *dc = &sim->doors[hint_door];
          door_ok = (!dc->locked && !(dc->door_flags & SWAT3_DOOR_WEDGED) &&
                     fabsf(dc->open_deg) >= 35.f && dc->bang_pending == 0u);
        }
        int team_settled = door_ok;
        int p_off_slot = 0;
        for (size_t m = 0; team_settled && m < sim->nnpcs; m++) {
          const struct swat3_npc *peer = &sim->npcs[m];
          if (!peer->active || peer->role != SWAT3_ROLE_OFFICER ||
              peer->state == SWAT3_NPC_INCAPACITATED || peer->human_controlled)
            continue;
          int cur_p_slot = p_off_slot++;
          int p_eff_slot = swat3_sim_officer_slot_of_npc(sim, m);
          if (p_eff_slot < 1)
            p_eff_slot = cur_p_slot + 1;
          int p_tidx = 0, p_door = -1;
          struct swat3_vec3 p_tgt = sim->cmd_target;
          enum swat3_tac_order p_cmd = officer_effective_order(sim, p_eff_slot, &p_tidx, &p_tgt, &p_door);
          int in_group = both_elem ? (p_cmd == ocmd)
                                   : (p_tidx == tidx && order_is_active_clear(p_cmd));
          if (!in_group)
            continue;
          if (peer->stun_sec > 0.0f || peer->inj.gas_ticks > 0 ||
              ai_officer_room_hot(sim, peer)) {
            team_settled = 0;
            break;
          }
          int has_p_door = 0;
          float p_nx = 0.f, p_nz = 0.f, p_sgn = 1.f;
          struct swat3_vec3 p_dmid = {0};
          if (order_is_door_tactic(p_cmd)) {
            int eff_p_door = ai_resolve_order_door(sim, p_tgt, p_door);
            if (ai_valid_door_idx(sim, eff_p_door)) {
              const struct swat3_door *pdc = &sim->doors[eff_p_door];
              if (pdc->locked || (pdc->door_flags & SWAT3_DOOR_WEDGED) ||
                  fabsf(pdc->open_deg) < 35.f || pdc->bang_pending != 0u) {
                team_settled = 0;
                break;
              }
              has_p_door = 1;
              struct swat3_vec3 p_goal = ai_door_entry_goal(
                  sim, pdc, p_tidx, peer->pos, cur_p_slot, &p_nx, &p_nz, &p_sgn);
              p_dmid = swat3_door_midpoint(sim, pdc);
              float p_side = ((peer->pos.x - p_dmid.x) * p_nx +
                              (peer->pos.z - p_dmid.z) * p_nz) * p_sgn;
              float g_side = ((p_goal.x - p_dmid.x) * p_nx +
                              (p_goal.z - p_dmid.z) * p_nz) * p_sgn;
              float need_side = fminf(-8.0f, 0.45f * g_side);
              if (p_side > need_side ||
                  fabsf(peer->pos.y - p_goal.y) > 48.f ||
                  dist_xz(peer->pos, p_goal) > 36.f) {
                team_settled = 0;
                break;
              }
            } else {
              struct swat3_vec3 p_goal = p_tgt;
              p_goal.x += ((float)cur_p_slot - 1.5f) * 22.0f;
              if (fabsf(peer->pos.y - p_goal.y) > 48.f ||
                  dist_xz(peer->pos, p_goal) > 36.f) {
                team_settled = 0;
                break;
              }
            }
          } else {
            struct swat3_vec3 p_goal = p_tgt;
            p_goal.x += ((float)cur_p_slot - 1.5f) * 22.0f;
            if (fabsf(peer->pos.y - p_goal.y) > 48.f ||
                dist_xz(peer->pos, p_goal) > 36.f) {
              team_settled = 0;
              break;
            }
          }
          struct swat3_vec3 peer_eye = { peer->pos.x, peer->pos.y + 58.f, peer->pos.z };
          struct swat3_vec3 peer_eye_r = { peer->pos.x, peer->pos.y + 56.f, peer->pos.z };
          for (size_t k = 0; team_settled && k < sim->nnpcs; k++) {
            const struct swat3_npc *cn = &sim->npcs[k];
            if (!cn->active || cn->role == SWAT3_ROLE_OFFICER ||
                cn->state == SWAT3_NPC_CUFFED || cn->state == SWAT3_NPC_INCAPACITATED)
              continue;
            float cd_p = dist_xz(peer->pos, cn->pos);
            if (cd_p >= 320.0f)
              continue;
            if (has_p_door) {
              float cn_side = ((cn->pos.x - p_dmid.x) * p_nx +
                               (cn->pos.z - p_dmid.z) * p_nz) * p_sgn;
              if (cn_side > -4.0f)
                continue;
            }
            if (cn->state == SWAT3_NPC_SURRENDERING) {
              if (fabsf(cn->pos.y - peer->pos.y) <= 48.f &&
                  ai_door_los(sim, peer_eye_r,
                              (struct swat3_vec3){ cn->pos.x, cn->pos.y + 44.f, cn->pos.z },
                              -1))
                team_settled = 0;
              continue;
            }
            if (cn->friendly || fabsf(cn->pos.y - peer->pos.y) > 84.f)
              continue;
            struct swat3_vec3 c_eye = { cn->pos.x, cn->pos.y + 52.f, cn->pos.z };
            if (swat3_sa_can_see(&sim->sa, sim->loaded == 1 ? &sim->scn : NULL,
                                 peer_eye, peer->yaw_rad, 190.0f, c_eye, 1))
              team_settled = 0;
          }
        }
        if (team_settled) {
          if (both_elem) {
            sim->cmd_state.team_flags[0] |= 2u;
            sim->cmd_state.team_flags[1] |= 2u;
            swat3_sim_push_radio(sim, "Element: Room clear, standing by.");
          } else {
            sim->cmd_state.team_flags[tidx] |= 2u;
            swat3_sim_push_radio(sim, tidx ? "Blue Team: Room clear, standing by."
                                           : "Red Team: Room clear, standing by.");
          }
        }
      }
    }

    /* PAR-G2 AI Auto-Secure Initiative: during Move & Clear / Search,
     * subordinate AI-lead operations, or explicit tactical team orders once
     * threats are clear and contact stun has settled. */
    const int allow_auto_secure =
        (ocmd == SWAT3_ORDER_MOVE_CLEAR) ||
        (sim->cmd_state.player_subordinate != 0u &&
         ocmd != SWAT3_ORDER_FALL_IN && ocmd != SWAT3_ORDER_COVER_HOLD) ||
        ((sim->cmd_state.elem_order != 0u || sim->cmd_state.team_order[tidx] != 0u) &&
         ocmd != SWAT3_ORDER_FALL_IN && ocmd != SWAT3_ORDER_COVER_HOLD);
    if (allow_auto_secure && !engaged_hostile && restrain_idx < 0) {
      for (size_t k = 0; k < sim->nnpcs; k++) {
        struct swat3_npc *cn = &sim->npcs[k];
        if (!cn->active || cn->role == SWAT3_ROLE_OFFICER ||
            cn->state != SWAT3_NPC_SURRENDERING || cn->stun_sec > 0.0f)
          continue;
        if (swat3_sim_can_reach(sim, off->pos, cn->pos, 42.f)) {
          swat3_sim_restrain_contact(sim, cn, &off->report);
          if (cn->role == SWAT3_ROLE_SUSPECT && !cn->friendly)
            swat3_sim_push_radio(sim, "10-David to TOC: Suspect restrained, ready for evac.");
          else
            swat3_sim_push_radio(sim, "10-David to TOC: Civilian safe and secured.");
          break;
        }
      }
    }

    officer_slot++;
  }

  if (ai_profile.active)
    ai_profile.officers += SDL_GetPerformanceCounter() - loop_start;
  /* 2. Step Suspects & Hostages */
  if (sim->player.health <= 0 && !has_human_peer) {
    g_step_sim = NULL;
    ai_clear_step_signatures();
    return;
  }

  for (size_t k = 0; k < swat_officer_count; k++)
    swat_officers[k].eye = swat3_sim_officer_eye(swat_officers[k].officer);

  const int decitick = ((sim->tick % 3u) == 0u);
  const int swat4_active = (sim->swat4.flags & SWAT4_SIM_ACTIVE) != 0u;
  const int swat4_resistant_civilians = swat4_active && swat3_sim_get_difficulty(sim) >= 2;
  const float los_thresh = ai_surrender_threshold(sim, 1);

  struct swat3_vec3 p_eye = {
    sim->player.pos.x, sim->player.pos.y + 58.0f, sim->player.pos.z
  };
  loop_start = ai_profile.active ? SDL_GetPerformanceCounter() : 0;
  for (size_t i = 0; i < sim->nnpcs && i < SWAT3_MAX_NPCS;
       i++) {
    struct swat3_npc *n = &sim->npcs[i];
    if (!n->active || n->role == SWAT3_ROLE_OFFICER)
      continue;
    if (n->stun_sec > 0.0f) {
      n->stun_sec -= dt;
      if (n->stun_sec < 0.0f)
        n->stun_sec = 0.0f;
    }
    if (!n->human_controlled && n->kit.muzzle_flash_ticks > 0)
      n->kit.muzzle_flash_ticks--;
    if (n->fire_cooldown > 0)
      n->fire_cooldown--;
    if (i < SWAT3_MAX_NPCS && sim->npc_reload_ticks[i] > 0u)
      sim->npc_reload_ticks[i]--;

    if (n->state == SWAT3_NPC_CUFFED ||
        n->state == SWAT3_NPC_INCAPACITATED ||
        n->stun_sec > 0.0f ||
        n->inj.gas_ticks > 0)
      continue;

    if (n->state == SWAT3_NPC_SURRENDERING) {
      if (n->ai_mode == SWAT3_AI_MODE_FAKE_SURRENDER &&
          n->role == SWAT3_ROLE_SUSPECT && !n->friendly) {
        const int watched = ai_watched_by_swat(sim, n);
        if ((swat4_active || !watched) && decitick && n->ai_timer > 0u)
          n->ai_timer--;
        if (!watched) {
          if (n->ai_timer == 0u) {
            if (n->secondary_wpn != SWAT3_NO_WEAPON && n->secondary_ammo > 0u) {
              n->armed = 1;
              n->state = SWAT3_NPC_ENGAGING;
              n->morale = fmaxf(n->morale, 0.60f);
              n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
              n->fire_cooldown = 12;
              swat3_sim_push_radio(sim, "Element: Suspect drawing a concealed weapon!");
            } else {
              int drop_idx = ai_find_unsecured_drop(sim, n->pos, 180.0f);
              if (drop_idx >= 0) {
                n->ai_mode = (uint8_t)SWAT3_AI_MODE_REARMING;
                n->ai_target_p1 = (uint8_t)(drop_idx + 1);
                n->state = SWAT3_NPC_ALERTED;
                n->morale = fmaxf(n->morale, 0.55f);
                swat3_sim_push_radio(sim, "Element: Suspect reaching for a dropped weapon!");
              } else {
                n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
              }
            }
          }
        }
      }
      continue;
    }

    struct swat3_vec3 n_eye = { n->pos.x, n->pos.y + (n->crouched ? 40.0f : 56.0f), n->pos.z };
    if (swat3_role_is_noncombatant(n->role)) {
      if (ai_is_held_hostage(sim, i)) {
        n->state = SWAT3_NPC_ALERTED;
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        continue;
      }
      struct swat3_vec3 swat_pos = n->pos;
      float swat_d = 1e9f;
      (void)ai_nearest_swat_pos(sim, n->pos, &swat_pos, &swat_d);
      if (n->ai_mode == SWAT3_AI_MODE_HIDING) {
        n->crouched = 1u;
        int unhide = (swat_d <= 110.0f &&
                      ai_door_los(sim, n_eye,
                                  (struct swat3_vec3){ swat_pos.x, swat_pos.y + 56.f, swat_pos.z }, -1));
        if (!unhide)
          continue;
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        n->crouched = 0u;
        n->state = SWAT3_NPC_SURRENDERING;
        swat3_sim_emit_sound(sim, SWAT3_SA_FOOTSTEP_STEALTH, n->pos, -1, "Closetexit");
        swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_SURRENDER);
        continue;
      }
      if (n->ai_mode == SWAT3_AI_MODE_FLEEING) {
        if (swat_d <= 140.0f &&
            ai_door_los(sim, n_eye,
                        (struct swat3_vec3){ swat_pos.x, swat_pos.y + 56.f, swat_pos.z }, -1)) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
          n->ai_timer = 0u;
          n->state = SWAT3_NPC_SURRENDERING;
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_SURRENDER);
          continue;
        }
        if (ai_walk_away(sim, n, swat_pos, 3.6f)) {
          n->ai_timer = 0u;
          if (swat_d > 520.0f) {
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
            n->crouched = 1u;
            swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_HIDE);
          }
        } else {
          if (decitick && n->ai_timer < 250u) n->ai_timer++;
          if (n->ai_timer >= 10u) {
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
            n->crouched = 1u;
            n->ai_timer = 0u;
            swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_HIDE);
          }
        }
        continue;
      }
      /* Preserve the resistance used by the compliance shout at close range. */
      if (swat4_resistant_civilians && n->morale > 0.20f)
        continue;
      int near_swat = (sim->player.health > 0 && dist_xz(n->pos, sim->player.pos) < 160.0f &&
                       ai_door_los(sim, n_eye, p_eye, -1));
      for (size_t k = 0; !near_swat && k < sim->nnpcs; k++) {
        const struct swat3_npc *o = &sim->npcs[k];
        if (!o->active || o->role != SWAT3_ROLE_OFFICER ||
            o->state == SWAT3_NPC_INCAPACITATED)
          continue;
        if (dist_xz(n->pos, o->pos) < 160.0f) {
          const struct swat3_vec3 o_eye = swat3_sim_officer_eye(o);
          near_swat = ai_door_los(sim, n_eye, o_eye, -1);
        }
      }
      if (near_swat && n->state != SWAT3_NPC_SURRENDERING) {
        n->state = SWAT3_NPC_SURRENDERING;
        swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_SURRENDER);
      }
      continue;
    }

    if (n->friendly) {
      /* Friendly armed security (e.g. MissionN/L/Y/P/X): never engage SWAT;
       * engage hostile non-surrendering suspects in clear LOS instead. */
      int best_h = -1;
      float best_d = 1100.0f;
      for (size_t k = 0; k < sim->nnpcs; k++) {
        const struct swat3_npc *h = &sim->npcs[k];
        if (!h->active || h->role != SWAT3_ROLE_SUSPECT || h->friendly ||
            h->state == SWAT3_NPC_SURRENDERING ||
            h->state == SWAT3_NPC_CUFFED ||
            h->state == SWAT3_NPC_INCAPACITATED)
          continue;
        float d = dist_xz(n->pos, h->pos);
        if (d > best_d || fabsf(h->pos.y - n->pos.y) > 160.0f)
          continue;
        struct swat3_vec3 h_eye = { h->pos.x, h->pos.y + 52.0f, h->pos.z };
        if (ai_door_los(sim, n_eye, h_eye, -1) &&
            !ai_line_of_fire_blocked(sim, (int)i, (int)k, n_eye, h_eye)) {
          best_d = d;
          best_h = (int)k;
        }
      }
      if (best_h >= 0) {
        const struct swat3_npc *h = &sim->npcs[best_h];
        const float desired_yaw = direction_angle(h->pos.z - n->pos.z, h->pos.x - n->pos.x);
        ai_turn_toward_yaw(n, desired_yaw, 0.72f);
        const float ydiff = ai_yaw_diff(desired_yaw, n->yaw_rad);
        n->state = SWAT3_NPC_ENGAGING;
        if (n->fire_cooldown == 0 && (i >= SWAT3_MAX_NPCS || sim->npc_reload_ticks[i] == 0u) &&
            n->armed && fabsf(ydiff) <= 0.65f) {
          swat3_weapon_id wid = swat3_npc_active_weapon(sim, n);
          const struct swat3_weapon *fgun = swat3_weapon_get(&sim->weapons, wid);
          if (!fgun) {
            wid = sim->weapons.suspect;
            fgun = swat3_weapon_get(&sim->weapons, wid);
          }
          n->fire_cooldown = 35 + (35 * (int)n->inj.arm_injury * 60) / 10000;
          n->kit.muzzle_flash_ticks = (fgun && fgun->flash_mul > 0.f) ? 1 : 0;
          emit_ai_gunshot(sim, wid, n->pos);
          float aim_pitch = (best_d > 1.0f)
                          ? direction_angle((h->pos.y + 44.0f) - n_eye.y, best_d) : 0.0f;
          n->pitch_rad = aim_pitch;
          swat3_ballistics_fire(sim, (int)i, n_eye, n->yaw_rad, aim_pitch,
                                fgun, 0, NULL);
          consume_npc_ammo(sim, i, n, wid, fgun);
        }
      } else if (n->state == SWAT3_NPC_ENGAGING) {
        n->state = SWAT3_NPC_ALERTED;
      }
      continue;
    }
    if (n->ai_mode == SWAT3_AI_MODE_REARMING) {
      int di = (int)n->ai_target_p1 - 1;
      if (di < 0 || (size_t)di >= sim->ndrops ||
          !sim->drops[di].active || sim->drops[di].secured ||
          !swat3_weapon_get(&sim->weapons, (swat3_weapon_id)sim->drops[di].wpn)) {
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
        n->ai_target_p1 = 0u;
        continue;
      }
      struct swat3_dropped_evidence *dr = &sim->drops[di];
      float dx = dr->pos.x - n->pos.x, dz = dr->pos.z - n->pos.z;
      float dd = sqrtf(dx * dx + dz * dz);
      ai_turn_toward_yaw(n, direction_angle(dz, dx), 0.72f);
      if (dd <= 34.0f && fabsf(n->pos.y - dr->pos.y) <= 64.0f) {
        /* A door may have closed since the suspect chose this weapon. */
        if (!ai_drop_visible(sim, n->pos, dr->pos)) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
          n->ai_target_p1 = 0u;
          continue;
        }
        swat3_weapon_id pw = (swat3_weapon_id)dr->wpn;
        const struct swat3_weapon *wg = swat3_weapon_get(&sim->weapons, pw);
        n->primary_wpn = pw;
        n->primary_ammo = (wg && wg->ammo[0].capacity > 0u) ? wg->ammo[0].capacity : 15u;
        n->armed = 1;
        dr->active = 0u;
        if (sim->score.evidence_total > 0)
          sim->score.evidence_total--;
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        n->ai_target_p1 = 0u;
        n->state = SWAT3_NPC_ENGAGING;
        n->fire_cooldown = 10;
        swat3_sim_push_radio(sim, "Element: Suspect re-armed with dropped weapon!");
      } else {
        float spd = fminf(4.0f, dd);
        if (n->inj.leg_injury > 0)
          spd *= 1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f);
        if (dd > 1e-3f && !swat3_sim_walk(sim, &n->pos, (dx / dd) * spd, (dz / dd) * spd)) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
          n->ai_target_p1 = 0u;
        }
      }
      continue;
    }

    const int tdm_sus = sim->mp.active_slots > 0u &&
                        sim->mp.gamemode == SWAT3_SIM_MP_TEAM_DEATHMATCH;
    const int player_targetable = sim->player.health > 0 &&
                                  (!tdm_sus || sim->mp.slots[0].team == 0u);
    if (n->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER) {
      int hi = (int)n->ai_target_p1 - 1;
      struct swat3_npc *ht = (hi >= 0 && (size_t)hi < sim->nnpcs) ? &sim->npcs[hi] : NULL;
      if (!ht || !ht->active || !swat3_role_is_noncombatant(ht->role) ||
          ht->state == SWAT3_NPC_CUFFED || ht->state == SWAT3_NPC_INCAPACITATED ||
          !n->armed) {
        n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
        n->ai_target_p1 = 0u;
        n->ai_timer = 0u;
      } else {
        struct swat3_vec3 swat_pos = n->pos;
        float swat_d = INFINITY;
        if (player_targetable) {
          float d = dist_xz(n->pos, sim->player.pos);
          if (d <= 600.0f && ai_door_los(sim, n_eye, p_eye, -1)) {
            swat_pos = sim->player.pos;
            swat_d = d;
          }
        }
        for (size_t k = 0; k < swat_officer_count; k++) {
          const struct swat3_npc *off = swat_officers[k].officer;
          if (tdm_sus && !off->friendly)
            continue;
          float d = dist_xz(n->pos, off->pos);
          if (d <= 600.0f && d < swat_d &&
              ai_door_los(sim, n_eye, swat_officers[k].eye, -1)) {
            swat_pos = off->pos;
            swat_d = d;
          }
        }
        if (swat_d <= 600.0f) {
          if (swat_d > 1.0f)
            ai_turn_toward_yaw(n, direction_angle(swat_pos.z - n->pos.z, swat_pos.x - n->pos.x), 0.72f);
        } else {
          struct swat3_vec3 aim_pt = n->pos;
          if (i < SWAT3_MAX_NPCS && sim->npc_has_alert[i])
            aim_pt = sim->npc_alert_pos[i];
          else
            (void)ai_nearest_doorway_pos(sim, n->pos, 320.0f, &aim_pt);
          if (dist_xz(n->pos, aim_pt) > 1.0f)
            ai_turn_toward_yaw(n, direction_angle(aim_pt.z - n->pos.z, aim_pt.x - n->pos.x), 0.35f);
        }
        float fx = cosf(n->yaw_rad), fz = sinf(n->yaw_rad);
        struct swat3_vec3 shield_pos = { n->pos.x + fx * 22.0f, n->pos.y, n->pos.z + fz * 22.0f };
        float hdx = shield_pos.x - ht->pos.x, hdz = shield_pos.z - ht->pos.z;
        float hd = sqrtf(hdx * hdx + hdz * hdz);
        if (hd > 4.0f) {
          float step = fminf(3.0f, hd);
          (void)swat3_sim_walk(sim, &ht->pos, (hdx / hd) * step, (hdz / hd) * step);
        }
        ht->yaw_rad = n->yaw_rad;
        ht->state = SWAT3_NPC_ALERTED;
        n->state = SWAT3_NPC_ALERTED;
        if (swat_d <= 600.0f) {
          if ((swat_d < 120.0f || decitick) && n->ai_timer > 0u)
            n->ai_timer--;
          if (n->ai_timer == 0u) {
            swat3_weapon_id hwid = swat3_npc_active_weapon(sim, n);
            const struct swat3_weapon *hgun = swat3_weapon_get(&sim->weapons, hwid);
            int ammo_idx = (hgun && hgun->ammo[0].type[0])
                         ? swat3_ballistics_find_ammo(&sim->ballistics, hgun->ammo[0].type) : 0;
            if (ammo_idx < 0) ammo_idx = 0;
            n->kit.muzzle_flash_ticks = (hgun && hgun->flash_mul > 0.f) ? 1 : 0;
            emit_ai_gunshot(sim, hwid, n->pos);
            swat3_ballistics_apply_hit(sim, (int)i, hi, ammo_idx, SWAT3_ZONE_CHEST,
                                       24.0f, 1.0f,
                                       (struct swat3_vec3){ ht->pos.x, ht->pos.y + 44.f, ht->pos.z },
                                       (struct swat3_vec3){ -fx, 0.0f, -fz });
            consume_npc_ammo(sim, i, n, hwid, hgun);
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
            n->ai_target_p1 = 0u;
            n->state = SWAT3_NPC_ENGAGING;
            n->fire_cooldown = 20;
            swat3_sim_push_radio(sim, "TOC: Suspect fired on hostage!");
          }
        }
        continue;
      }
    }
    swat3_weapon_id wid = swat3_npc_active_weapon(sim, n);
    const struct swat3_weapon *sgun = swat3_weapon_get(&sim->weapons, wid);
    float sniper_range = (sgun && (sgun->zoom >= 2.0f || ai_icontains(sgun->key, "win70")))
                       ? 3000.0f : 0.0f;
    const int sees_player = player_targetable &&
                            suspect_sees_officer(sim, n, n_eye, sim->player.pos,
                                                 p_eye, sim->player.flashlight_on, sniper_range);

    const struct swat3_npc *visible_officer = NULL;
    const float player_dx = sim->player.pos.x - n->pos.x;
    const float player_dz = sim->player.pos.z - n->pos.z;
    float nearest = sees_player ? (player_dx * player_dx + player_dz * player_dz) : INFINITY;
    for (size_t k = 0; k < swat_officer_count; k++) {
      const struct swat3_npc *off = swat_officers[k].officer;
      if (tdm_sus && !off->friendly)
        continue;
      const float dx = off->pos.x - n->pos.x, dz = off->pos.z - n->pos.z;
      const float distance2 = dx * dx + dz * dz;
      if (distance2 >= nearest)
        continue;
      if (suspect_sees_officer(sim, n, n_eye, off->pos, swat_officers[k].eye,
                               officer_light_is_on(sim, off), sniper_range)) {
        nearest = distance2;
        visible_officer = off;
      }
    }

    const int swat4_suspect = swat4_active && n->role == SWAT3_ROLE_SUSPECT && !n->friendly;
    int just_unhid = 0;
    const int is_boss = (swat4_suspect && sim->tac_graph && i < SWAT3_TAC_MAX_NPCS && sim->tac_graph->npc[i].is_boss);
    if (n->ai_mode == SWAT3_AI_MODE_HIDING) {
      struct swat3_vec3 swat_pos = n->pos;
      float swat_d = 1e9f;
      (void)ai_nearest_swat_pos(sim, n->pos, &swat_pos, &swat_d);
      int close_swat = (swat_d <= 110.0f &&
                        ai_door_los(sim, n_eye,
                                    (struct swat3_vec3){ swat_pos.x, swat_pos.y + 56.f, swat_pos.z }, -1));
      int spotted = (sees_player || visible_officer) &&
                    dist_xz(n->pos, visible_officer ? visible_officer->pos : sim->player.pos) <= 160.0f;
      if (!close_swat && !spotted) {
        n->crouched = 1u;
        continue;
      }
      n->ai_mode = (uint8_t)SWAT3_AI_MODE_NORMAL;
      n->crouched = 0u;
      just_unhid = 1;
    }
    if (n->ai_mode == SWAT3_AI_MODE_FLEEING) {
      if (sim->tac_graph && i < SWAT3_TAC_MAX_NPCS && sim->tac_graph->npc[i].alt_route != 0u)
        ai_clear_alt_route(sim, i);
      if (!n->armed && n->morale > los_thresh) {
        int di = ai_find_unsecured_drop(sim, n->pos, 160.0f);
        if (di >= 0) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_REARMING;
          n->ai_target_p1 = (uint8_t)(di + 1);
          continue;
        }
      }
      struct swat3_vec3 threat_pos;
      if (sees_player || visible_officer) {
        threat_pos = visible_officer ? visible_officer->pos : sim->player.pos;
        if (i < SWAT3_MAX_NPCS) {
          sim->npc_alert_pos[i] = threat_pos;
          sim->npc_has_alert[i] = 1u;
          sim->npc_alert_kind[i] = 0u;
          ai_clear_reroute(sim, i);
        }
      } else if (i < SWAT3_MAX_NPCS && sim->npc_has_alert[i]) {
        threat_pos = sim->npc_alert_pos[i];
      } else {
        n->ai_timer = 0u;
        if (n->armed) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_BARRICADED;
          n->state = SWAT3_NPC_ALERTED;
        } else {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
          n->crouched = 1u;
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_HIDE);
        }
        continue;
      }
      float swat_d = dist_xz(n->pos, threat_pos);
      /* Guide fleeing suspects along EscapeNode/EscapePoint waypoints further from threat_pos (find_escape enforces same-floor, away-dot > 0.25, and wall/floor-clear patrol_step_clear); once near a waypoint it intentionally chains to the next farther escape node or hands off to ai_walk_away so the suspect keeps retreating. */
      int moved = 0;
      struct swat3_vec3 esc_pos;
      if ((swat_d <= 520.0f || sees_player || visible_officer) &&
          sim->tac_graph &&
          swat3_tactical_graph_find_escape(sim->tac_graph, sim, n->pos, threat_pos,
                                          480.0f, &esc_pos)) {
        const float d = dist_xz(n->pos, esc_pos);
        if (d > 1e-4f) {
          float esc_spd = 4.2f;
          if (n->inj.leg_injury > 0)
            esc_spd *= 1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f);
          const float step = fminf(esc_spd, d);
          const float ux = (esc_pos.x - n->pos.x) / d;
          const float uz = (esc_pos.z - n->pos.z) / d;
          if (swat3_sim_walk_ai(sim, &n->pos, ux * step, uz * step, 36.0f)) {
            ai_turn_toward_yaw(n, direction_angle(uz, ux), 0.45f);
            moved = 1;
          }
        }
      }
      if (moved || ai_walk_away(sim, n, threat_pos, 4.2f)) {
        n->ai_timer = 0u;
        if (swat_d > 520.0f && !sees_player && !visible_officer) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_BARRICADED;
          n->state = SWAT3_NPC_ALERTED;
        }
      } else {
        if (decitick && n->ai_timer < 250u) n->ai_timer++;
        if (n->ai_timer >= 10u) {
          n->ai_timer = 0u;
          if (n->armed) {
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_BARRICADED;
            n->state = SWAT3_NPC_ALERTED;
          } else {
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_HIDING;
            n->crouched = 1u;
            swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_HIDE);
          }
        }
      }
      continue;
    }

    if (sees_player || visible_officer) {
      const struct swat3_vec3 target = visible_officer ? visible_officer->pos : sim->player.pos;
      if (i < SWAT3_MAX_NPCS) {
        sim->npc_alert_pos[i] = target;
        sim->npc_has_alert[i] = 1u;
        sim->npc_alert_kind[i] = 0u;
        ai_clear_reroute(sim, i);
      }
      float target_d = dist_xz(n->pos, target);
      float tgt_yaw = direction_angle(target.z - n->pos.z, target.x - n->pos.x);
      ai_turn_toward_yaw(n, tgt_yaw, 0.72f);
      if (n->morale <= los_thresh) {
        ai_enter_surrender(sim, n, swat4_suspect, NULL);
      } else if (swat3_sim_difficulty_active(sim) && !n->armed) {
        int di = ai_find_unsecured_drop(sim, n->pos, 160.0f);
        if (di >= 0) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_REARMING;
          n->ai_target_p1 = (uint8_t)(di + 1);
        } else if (!(n->spawn_flags & 32u)) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_FLEE);
        } else {
          ai_enter_surrender(sim, n, 0, NULL);
        }
      } else if (!just_unhid && n->armed && !(n->ai_flags & SWAT3_AI_FLAG_WARNED) &&
                 target_d <= 480.0f &&
                 n->state != SWAT3_NPC_ENGAGING &&
                 n->morale >= 0.45f && n->morale <= 0.85f &&
                 (swat4_suspect ||
                  (swat3_sim_difficulty_active(sim) && n->starting_mode == 0u))) {
        int hi = ai_find_grab_hostage(sim, i, n->pos);
        if (hi >= 0) {
          n->ai_mode = (uint8_t)SWAT3_AI_MODE_HOSTAGE_TAKER;
          n->ai_target_p1 = (uint8_t)(hi + 1);
          n->ai_timer = 40u;
          n->ai_flags |= SWAT3_AI_FLAG_WARNED;
          n->state = SWAT3_NPC_ALERTED;
          swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_HOSTAGE);
          swat3_sim_emit_npc_voice(sim, &sim->npcs[hi], SWAT3_VO_SCREAM);
          swat3_sim_push_radio(sim, "Suspect: Stay back or the hostage gets it!");
          continue;
        }
      }
      if (n->state == SWAT3_NPC_SURRENDERING || n->ai_mode == SWAT3_AI_MODE_REARMING ||
          n->ai_mode == SWAT3_AI_MODE_FLEEING || n->ai_mode == SWAT3_AI_MODE_HOSTAGE_TAKER)
        continue;

      /* Alert nearby armed accomplices on first contact so rooms respond coherently. */
      if (!(n->ai_flags & SWAT3_AI_FLAG_HAD_LOS)) {
        swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_SPOTTED_SWAT);
        for (size_t k = 0; k < sim->nnpcs; k++) {
          if (k == i) continue;
          struct swat3_npc *ally = &sim->npcs[k];
          if (!ally->active || ally->role != SWAT3_ROLE_SUSPECT || ally->friendly ||
              ally->state >= SWAT3_NPC_SURRENDERING || !ally->armed)
            continue;
          if (fabsf(ally->pos.y - n->pos.y) > 120.0f) continue;
          const struct swat3_vec3 ally_eye = {
            ally->pos.x, ally->pos.y + (ally->crouched ? 36.0f : 52.0f), ally->pos.z
          };
          int direct = dist_xz(n->pos, ally->pos) <= 420.0f &&
                       ai_door_los(sim, n_eye, ally_eye, -1) &&
                       !swat3_sim_segment_blocked_by_wall(sim, n->pos, ally->pos);
          struct swat3_sa_hearing ah = {0};
          if (!direct) {
            /* SWAT 3 info_commandgroup squadmates hear shouts +8 dB across rooms. */
            const int same_grp = sim->tac_graph &&
                                 swat3_tactical_graph_same_group(sim->tac_graph, i, k);
            swat3_sa_propagate_adjusted(&sim->sa, SWAT3_SA_SHOUT, n->pos, ally->pos,
                                       0, same_grp ? 8.0f : 0.0f, &ah);
            if (!ah.heard)
              continue;
          }
          struct swat3_vec3 ally_alert = direct ? target : ah.arrival_pos;
          if (ally->state < SWAT3_NPC_ALERTED)
            ally->state = SWAT3_NPC_ALERTED;
          if (k >= SWAT3_MAX_NPCS || (ally->ai_flags & SWAT3_AI_FLAG_HAD_LOS) ||
              ally->state == SWAT3_NPC_ENGAGING)
            continue;
          int has_alert_pos = dist_xz(ally->pos, ally_alert) > 4.0f;
          int updated_alert = 1;
          if ((direct || ah.hops > 0 || ah.lowpass_cutoff > 0.2f) && has_alert_pos)
            updated_alert = ai_set_sound_alert(sim, k, ally->pos, ally_alert, direct ? 0u : ai_portal_alert_kind(&ah));
          if (updated_alert && !ally->crouched && ally->ai_mode == SWAT3_AI_MODE_NORMAL &&
              ally->state == SWAT3_NPC_ALERTED) {
            if (has_alert_pos)
              ai_turn_toward_yaw(ally, direction_angle(ally_alert.z - ally->pos.z,
                                                       ally_alert.x - ally->pos.x), 0.45f);
            else if (!direct && (ah.arrival_dir.x != 0.0f || ah.arrival_dir.z != 0.0f))
              ai_turn_toward_yaw(ally, direction_angle(ah.arrival_dir.z, ah.arrival_dir.x), 0.45f);
          }
        }
      }

      if (swat3_sim_difficulty_active(sim) &&
          !(n->ai_flags & SWAT3_AI_FLAG_HAD_LOS) &&
          n->state != SWAT3_NPC_ENGAGING) {
        int react_cd = ai_suspect_react_ticks(sim, n, target_d, just_unhid);
        if (n->fire_cooldown < react_cd)
          n->fire_cooldown = react_cd;
      } else if (just_unhid && n->fire_cooldown < 10) {
        n->fire_cooldown = 10;
      }
      n->ai_flags |= SWAT3_AI_FLAG_HAD_LOS;
      if (sim->tac_graph && i < SWAT3_TAC_MAX_NPCS && sim->tac_graph->npc[i].alt_route != 0u)
        ai_clear_alt_route(sim, i);
      n->ai_timer = 0u;
      n->state = SWAT3_NPC_ENGAGING;

      const int tgt_crouched = visible_officer ? visible_officer->crouched : sim->player.crouched;
      const struct swat3_vec3 tgt_eye = {
        target.x, target.y + (tgt_crouched ? 38.0f : 56.0f), target.z
      };
      if (i < SWAT3_MAX_NPCS && sim->npc_reload_ticks[i] > 0u) {
        n->crouched = 1u;
        if (n->inj.leg_injury <= 60 && !(n->spawn_flags & 32u) &&
            !ai_seek_lateral_cover(sim, n, i, target, tgt_eye, 2.2f) &&
            target_d < 220.0f)
          (void)ai_walk_away(sim, n, target, 2.2f);
        continue;
      }

      if (!just_unhid && n->armed && target_d > 1.0f) {
        float ux = (target.x - n->pos.x) / target_d;
        float uz = (target.z - n->pos.z) / target_d;
        float leg_sc = (n->inj.leg_injury > 0)
                     ? (1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f)) : 1.0f;
        int covering = ai_count_covering_swat(sim, n->pos, 320.0f);
        if (n->health < 65 || covering >= 2) {
          if (is_boss
              ? (n->morale < 0.65f && target_d > 100.0f)
              : (n->morale < 0.45f && !(n->spawn_flags & 32u) &&
                 target_d > 140.0f && !n->crouched)) {
            n->ai_mode = (uint8_t)SWAT3_AI_MODE_FLEEING;
            swat3_sim_emit_npc_voice(sim, n, SWAT3_VO_FLEE);
            continue;
          }
          int took_cover = ai_seek_lateral_cover(sim, n, i, target, tgt_eye, 2.2f * leg_sc);
          if (!took_cover && n->ai_mode != SWAT3_AI_MODE_BARRICADED && target_d >= 110.0f)
            n->crouched = 1u;
        } else if (target_d < 92.0f && !n->crouched) {
          (void)ai_walk_steered(sim, &n->pos, -ux, -uz, 2.6f * leg_sc, 36.0f);
        } else if (n->ai_mode == SWAT3_AI_MODE_BARRICADED || target_d > 340.0f) {
          n->crouched = 1u;
        } else if (n->ai_mode == SWAT3_AI_MODE_NORMAL && n->inj.leg_injury <= 30 &&
                   n->fire_cooldown > 12 && ((sim->tick / 20u + i) % 5u) == 0u) {
          float sgn = (((sim->tick / 40u) + i) & 1u) ? 1.0f : -1.0f;
          (void)swat3_sim_walk_ai(sim, &n->pos, -uz * sgn * (1.4f * leg_sc),
                                  ux * sgn * (1.4f * leg_sc), 36.0f);
        }
      }

      if (n->fire_cooldown == 0 && (i >= SWAT3_MAX_NPCS || sim->npc_reload_ticks[i] == 0u) &&
          n->armed && (visible_officer ? visible_officer->health > 0 : sim->player.health > 0)) {
        n_eye = (struct swat3_vec3){ n->pos.x, n->pos.y + (n->crouched ? 36.0f : 52.0f), n->pos.z };
        target_d = dist_xz(n->pos, target);
        tgt_yaw = direction_angle(target.z - n->pos.z, target.x - n->pos.x);
        const float ydiff = ai_yaw_diff(tgt_yaw, n->yaw_rad);
        const int tgt_fl = visible_officer ? visible_officer->flashlight_on
                                           : sim->player.flashlight_on;
        if (fabsf(ydiff) <= 0.65f &&
            ai_door_los(sim, n_eye, tgt_eye, -1) &&
            suspect_sees_officer(sim, n, n_eye, target, tgt_eye, tgt_fl, sniper_range)) {
          if (ai_friendly_suspect_blocking(sim, i, n_eye, tgt_eye)) {
            if (target_d > 1.0f) {
              float ux = (target.x - n->pos.x) / target_d;
              float uz = (target.z - n->pos.z) / target_d;
              if (!swat3_sim_walk_ai(sim, &n->pos, -uz * 2.0f, ux * 2.0f, 36.0f))
                (void)swat3_sim_walk_ai(sim, &n->pos, uz * 2.0f, -ux * 2.0f, 36.0f);
            }
            n->fire_cooldown = 8;
            continue;
          }
          if (!sgun) {
            wid = sim->weapons.suspect;
            sgun = swat3_weapon_get(&sim->weapons, wid);
          }
          uint8_t burst_idx = (i < SWAT3_MAX_NPCS) ? sim->npc_burst_left[i] : 0u;
          if (i < SWAT3_MAX_NPCS) {
            if (sim->npc_burst_left[i] > 0u)
              sim->npc_burst_left[i]--;
            else if ((swat3_sim_difficulty_active(sim) || swat4_suspect) &&
                     n->inj.arm_injury <= 30 && ai_weapon_is_auto(sgun) &&
                     target_d <= 480.0f && n->primary_ammo > 1u &&
                     swat3_sim_get_difficulty(sim) >= 1)
              sim->npc_burst_left[i] = (uint8_t)(1u + (ai_hash_u32((uint32_t)sim->tick,
                                                                   (uint32_t)i, n->primary_ammo) & 1u));
          }
          n->fire_cooldown = (i < SWAT3_MAX_NPCS && sim->npc_burst_left[i] > 0u)
                           ? 5 : ai_suspect_fire_cooldown(sim, n, sgun);
          n->kit.muzzle_flash_ticks = (sgun && sgun->flash_mul > 0.f) ? 1 : 0;
          emit_ai_gunshot(sim, wid, n->pos);
          float target_y = target.y + (tgt_crouched ? 28.0f : 44.0f);
          float aim_pitch = (target_d > 1.0f) ? direction_angle(target_y - n_eye.y, target_d) : 0.0f;
          n->pitch_rad = aim_pitch;
          float spread = ai_suspect_shot_spread(sim, n, sgun, burst_idx);
          uint32_t h1 = ai_hash_u32((uint32_t)sim->tick, (uint32_t)i, 0x9e3779b9u);
          uint32_t h2 = ai_hash_u32((uint32_t)sim->tick, (uint32_t)i, 0x85ebca6bu);
          float yaw_fire = n->yaw_rad + ai_signed_unit(h1) * spread;
          float pitch_fire = aim_pitch + ai_signed_unit(h2) * (spread * 0.70f);
          swat3_ballistics_fire(sim, (int)i, n_eye, yaw_fire, pitch_fire, sgun, 0, NULL);
          consume_npc_ammo(sim, i, n, wid, sgun);
        }
      }
    } else {
      if (n->ai_flags & SWAT3_AI_FLAG_HAD_LOS) {
        if (decitick && n->ai_timer < 250u) n->ai_timer++;
        uint8_t not_seen_limit = ms_to_deci_clamped(sim->ballistics.cfg.not_seen_delay_ms,
                                                    1.0f, 10u, 250u, 50u);
        if (n->ai_timer >= not_seen_limit) {
          n->ai_flags &= (uint8_t)~SWAT3_AI_FLAG_HAD_LOS;
          n->ai_timer = 0u;
          if (n->state == SWAT3_NPC_ENGAGING)
            n->state = SWAT3_NPC_ALERTED;
        }
      }
      if (n->state == SWAT3_NPC_IDLE && n->ai_mode == SWAT3_AI_MODE_NORMAL &&
          sim->tac_graph && i < SWAT3_TAC_MAX_NPCS) {
        struct swat3_vec3 pat_init;
        /* Spread initial patrol-node searches over three ticks. */
        if (sim->tac_graph->npc[i].archetype == SWAT4_ARCH_PATROLLER &&
            sim->tac_graph->npc[i].patrol_pause_ticks == 0u &&
            sim->tick % 3u == i % 3u &&
            swat3_tactical_graph_next_patrol(sim->tac_graph, sim, i, n->pos, &pat_init)) {
          n->state = SWAT3_NPC_PATROL;
          n->ai_timer = 0u;
        } else if (sim->tac_graph->npc[i].archetype == SWAT4_ARCH_OBJECTIVE_GUARD &&
                   ai_guard_objective(sim, n, i, NULL)) {
          continue;
        }
      }
      if (n->state == SWAT3_NPC_PATROL && n->ai_mode == SWAT3_AI_MODE_NORMAL) {
        uint64_t state_start = ai_profile.active ? SDL_GetPerformanceCounter() : 0;
        if (i < SWAT3_MAX_NPCS && sim->npc_patrol_pause[i] > 0u) {
          sim->npc_patrol_pause[i]--;
          uint32_t sh = ai_hash_u32((uint32_t)(sim->tick / 16u), (uint32_t)i, 5u);
          float scan = ((sh & 1u) ? 0.025f : -0.025f);
          ai_turn_toward_yaw(n, n->yaw_rad + scan, 0.035f);
        } else {
          float leg_sc = (n->inj.leg_injury > 0)
                       ? (1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f)) : 1.0f;
          float step = 1.6f * leg_sc;
          struct swat3_vec3 pat_pos;
          /* Graph-patrol retry backoff: intentionally fall through to free-patrol steering while cooling down from a dead-end or blocked waypoint. */
          if (sim->tac_graph && i < SWAT3_TAC_MAX_NPCS &&
              sim->tac_graph->npc[i].patrol_pause_ticks > 0u) {
            sim->tac_graph->npc[i].patrol_pause_ticks--;
          } else if (sim->tac_graph && i < SWAT3_TAC_MAX_NPCS && sim->tac_graph->nnodes > 0 &&
              /* next_patrol and advance_patrol in tactical_graph.c enforce same-floor elevation, wall/floor-clear legs (patrol_leg_clear), and strictly disjoint arrival radii (distance > r_cur + r_next) so consecutive patrol nodes never overlap. */
              swat3_tactical_graph_next_patrol(sim->tac_graph, sim, i, n->pos, &pat_pos)) {
            const int cur = sim->tac_graph->npc[i].patrol_node;
            if (cur >= 0 && (size_t)cur < sim->tac_graph->nnodes) {
              const struct swat3_tac_node *node = &sim->tac_graph->nodes[cur];
              const int stop_node = (node->flags & SWAT3_TAC_NODE_STOP) != 0;
              const float arrive_r = (stop_node && node->stop_radius > 0.0f)
                                   ? fminf(128.0f, fmaxf(16.0f, node->stop_radius)) : 16.0f;
              const float d = dist_xz(n->pos, pat_pos);
              int moved = 0;
              if (d > arrive_r || (d > 1e-4f && fabsf(n->pos.y - pat_pos.y) > 48.0f)) {
                const float ux = (pat_pos.x - n->pos.x) / d;
                const float uz = (pat_pos.z - n->pos.z) / d;
                const float yaw = direction_angle(uz, ux);
                const float move_step = fminf(step, d);
                moved = swat3_sim_walk_ai(sim, &n->pos, ux * move_step, uz * move_step, 36.0f);
                if (moved) {
                  ai_turn_toward_yaw(n, yaw, 0.45f);
                } else {
                  (void)ai_open_doors_ahead(sim, n->pos, yaw, 52.0f);
                }
              }
              const float post_d = dist_xz(n->pos, pat_pos);
              const int arrived = post_d <= arrive_r && fabsf(n->pos.y - pat_pos.y) <= 48.0f;
              if (arrived) {
                n->ai_timer = 0u;
                struct swat3_vec3 next_pos;
                const int advanced = swat3_tactical_graph_advance_patrol(
                    sim->tac_graph, sim, i, n->pos, &next_pos);
                if (!advanced) {
                  sim->tac_graph->npc[i].patrol_node = -1;
                  sim->tac_graph->npc[i].patrol_pause_ticks = 60u;
                }
                if (i < SWAT3_MAX_NPCS)
                  sim->npc_patrol_pause[i] = stop_node ? 24u : (advanced ? 12u : 0u);
                if (ai_profile.active) ai_profile.patrol += SDL_GetPerformanceCounter() - state_start;
                continue;
              }
              if (moved && post_d < d - fminf(0.1f, step * 0.25f)) {
                n->ai_timer = 0u;
                if (ai_profile.active) ai_profile.patrol += SDL_GetPerformanceCounter() - state_start;
                continue;
              }
              if (n->ai_timer < 30u) {
                n->ai_timer++;
                if (ai_profile.active) ai_profile.patrol += SDL_GetPerformanceCounter() - state_start;
                continue;
              }
              n->ai_timer = 0u;
              struct swat3_vec3 skip_pos;
              if (swat3_tactical_graph_advance_patrol(
                      sim->tac_graph, sim, i, n->pos, &skip_pos)) {
                if (i < SWAT3_MAX_NPCS)
                  sim->npc_patrol_pause[i] = 10u;
                if (ai_profile.active) ai_profile.patrol += SDL_GetPerformanceCounter() - state_start;
                continue;
              }
              sim->tac_graph->npc[i].patrol_node = -1;
              sim->tac_graph->npc[i].patrol_pause_ticks = 60u;
              n->yaw_rad = ai_suspect_pick_patrol_yaw(sim, n, i, step);
            }
          }
          int door_busy = ai_open_doors_ahead(sim, n->pos, n->yaw_rad, 52.0f);
          int moved = ai_walk_steered(sim, &n->pos, cosf(n->yaw_rad), sinf(n->yaw_rad), step, 36.0f);
          if (!door_busy && (!moved || ((sim->tick + i * 19u) % 95u) == 0u)) {
            if (i < SWAT3_MAX_NPCS) {
              sim->npc_patrol_pause[i] = (uint8_t)(25u +
                  (ai_hash_u32((uint32_t)sim->tick, (uint32_t)i, 3u) % 21u));
            }
            n->yaw_rad = ai_suspect_pick_patrol_yaw(sim, n, i, step);
          }
        }
        if (ai_profile.active) ai_profile.patrol += SDL_GetPerformanceCounter() - state_start;
      } else if (n->state == SWAT3_NPC_ALERTED) {
        uint64_t state_start = ai_profile.active ? SDL_GetPerformanceCounter() : 0;
        const int is_obj_guard = n->role == SWAT3_ROLE_SUSPECT && !n->friendly &&
                                 sim->tac_graph && i < SWAT3_TAC_MAX_NPCS &&
                                 sim->tac_graph->npc[i].archetype == SWAT4_ARCH_OBJECTIVE_GUARD;
        struct swat3_vec3 active_obj_pos;
        const int has_active_obj = is_obj_guard && n->ai_mode == SWAT3_AI_MODE_NORMAL &&
                                   ai_find_active_objective_pos(sim, n->pos, 640.0f, &active_obj_pos);
        if (has_active_obj && ai_guard_objective(sim, n, i, &active_obj_pos)) {
          if (sim->tac_graph->npc[i].alt_route != 0u) ai_clear_alt_route(sim, i);
          if (ai_profile.active) ai_profile.alert += SDL_GetPerformanceCounter() - state_start;
          continue;
        }
        const int obj_pursuit = has_active_obj &&
                               ((n->ai_flags & SWAT3_AI_FLAG_HAD_LOS) ||
                                (i < SWAT3_MAX_NPCS && sim->npc_has_alert[i] &&
                                 dist_xz(n->pos, sim->npc_alert_pos[i]) <= 260.0f &&
                                 ai_objective_reachable_hint(sim, n->pos, sim->npc_alert_pos[i])));
        if (n->ai_mode == SWAT3_AI_MODE_BARRICADED || (n->starting_mode == 1u && !obj_pursuit)) {
          uint64_t threat_start = ai_profile.active ? SDL_GetPerformanceCounter() : 0;
          struct swat3_vec3 tpos;
          if (n->ai_mode != SWAT3_AI_MODE_BARRICADED && sim->tac_graph &&
              !has_active_obj &&
              /* Barricade-on-alert suspects (starting_mode == 1) move to the
               * nearest authored threatnode (find_threat_post already checks
               * same-floor elevation and wall/floor-clear patrol_step_clear). */
              swat3_tactical_graph_find_threat_post(sim->tac_graph, sim, n->pos, 220.0f, &tpos)) {
            const float d = dist_xz(n->pos, tpos);
            if (d > 16.0f) {
              float spd = 2.2f;
              if (n->inj.leg_injury > 0)
                spd *= 1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f);
              const float step = fminf(spd, d);
              const float ux = (tpos.x - n->pos.x) / d;
              const float uz = (tpos.z - n->pos.z) / d;
              (void)swat3_sim_walk_ai(sim, &n->pos, ux * step, uz * step, 36.0f);
            }
          }
          n->crouched = 1u;
          struct swat3_vec3 aim_pt = n->pos;
          if (i < SWAT3_MAX_NPCS && sim->npc_has_alert[i])
            aim_pt = sim->npc_alert_pos[i];
          else
            (void)ai_nearest_doorway_pos(sim, n->pos, 320.0f, &aim_pt);
          if (dist_xz(n->pos, aim_pt) > 4.0f)
            ai_turn_toward_yaw(n, direction_angle(aim_pt.z - n->pos.z, aim_pt.x - n->pos.x), 0.16f);
          if (ai_profile.active) ai_profile.threat += SDL_GetPerformanceCounter() - threat_start;
        } else if ((n->ai_flags & SWAT3_AI_FLAG_HAD_LOS) &&
                   n->ai_mode == SWAT3_AI_MODE_NORMAL &&
                   n->starting_mode == 0u && n->armed &&
                   (i >= SWAT3_MAX_NPCS || !sim->npc_has_alert[i] || sim->npc_alert_kind[i] == 0u)) {
          /* Stationary guards (starting_mode 0) hold their doorway/last-seen angle
           * until not_seen_delay clears HAD_LOS; patrolling suspects (2/3) and
           * routed sound/portal alerts (kind != 0) fall through to move normally. */
          struct swat3_vec3 aim_pt = n->pos;
          if (i < SWAT3_MAX_NPCS && sim->npc_has_alert[i])
            aim_pt = sim->npc_alert_pos[i];
          else
            (void)ai_nearest_doorway_pos(sim, n->pos, 320.0f, &aim_pt);
          if (dist_xz(n->pos, aim_pt) > 1.0f) {
            uint32_t sh = ai_hash_u32((uint32_t)(sim->tick / 16u), (uint32_t)i, 5u);
            float yaw = direction_angle(aim_pt.z - n->pos.z, aim_pt.x - n->pos.x);
            ai_turn_toward_yaw(n, yaw + ai_signed_unit(sh) * 0.22f, 0.18f);
          }
          if (n->health < 75)
            n->crouched = 1u;
        } else if (!has_active_obj && ai_follow_alt_portal(sim, n, i)) {
          if (ai_profile.active) ai_profile.alert += SDL_GetPerformanceCounter() - state_start;
          continue;
        } else if (i < SWAT3_MAX_NPCS && sim->npc_has_alert[i]) {
          struct swat3_vec3 ap = sim->npc_alert_pos[i];
          struct swat3_vec3 walk_goal = ap;
          const uint8_t kind = sim->npc_alert_kind[i];
          const int target_c = ai_alert_target_cell(kind);
          int rerouted = ai_alert_is_rerouted(kind);
          float ad = dist_xz(n->pos, ap);
          struct swat3_vec3 ap_eye = { ap.x, ap.y + 44.0f, ap.z };
          int walk = 1;
          int force_walk = 0;
          int direct_walk = 0;
          int step_excl_pi = -1;
          if (target_c >= 0 && !(n->ai_flags & SWAT3_AI_FLAG_HAD_LOS)) {
            uint64_t portal_start = ai_profile.active ? SDL_GetPerformanceCounter() : 0;
            int npc_cell_i = (sim->sa.ncells > 0) ? swat3_sa_perception_cell_at(&sim->sa,
              (struct swat3_vec3){ n->pos.x, n->pos.y + 38.0f, n->pos.z }) : -1;
            int ap_open = 0, ap_door = -1, ap_pi_same = -1;
            int ap_matched = ai_match_ap_portal(sim, ap, npc_cell_i, &ap_open, &ap_door, &ap_pi_same, NULL);
            if (ap_matched && !ap_open) {
              if (!ai_try_reroute_alert(sim, i, ap, n->pos, target_c, rerouted, -1)) {
                walk = 0;
                sim->npc_has_alert[i] = 0u;
                sim->npc_alert_kind[i] = 0u;
                ai_clear_reroute(sim, i);
              } else {
                ap = sim->npc_alert_pos[i];
                walk_goal = ap;
                ad = dist_xz(n->pos, ap);
                ap_eye = (struct swat3_vec3){ ap.x, ap.y + 44.0f, ap.z };
                rerouted = ai_alert_is_rerouted(sim->npc_alert_kind[i]);
                ap_matched = ai_match_ap_portal(sim, ap, npc_cell_i, &ap_open, &ap_door, &ap_pi_same, NULL);
              }
            }
            if (walk == 1 && !ap_matched) {
              int advanced = 0;
              if (fabsf(ap.y - n->pos.y) <= 72.0f && ad <= 8.0f) {
                int enter_c = -1, from_c = -1, cur_pi = -1;
                int hop_alt_slot = -1;
                struct swat3_vec3 pt_pos = ap, next_pt = ap;
                int hop = ai_portal_next_hop(sim, ap, n->pos, target_c, 0, -1,
                                             sim->npc_reroute_mask[i], (int)sim->npc_reroute_cell[i] - 1,
                                             rerouted, NULL, &hop_alt_slot,
                                             &enter_c, &from_c, &cur_pi, NULL, NULL, &pt_pos, &next_pt);
                if (hop == 3 || hop == 4) {
                  walk = 0;
                  sim->npc_alert_pos[i] = next_pt;
                  sim->npc_has_alert[i] = 1u;
                  ai_clear_reroute(sim, i);
                  int hop_over = (hop_alt_slot >= 8 && enter_c >= 0 && enter_c < SWAT3_SA_MAX_CELLS);
                  if (hop_over)
                    sim->npc_reroute_cell[i] = (uint8_t)(enter_c + 1);
                  sim->npc_alert_kind[i] =
                    (uint8_t)((hop_over ? (3u + SWAT3_SA_MAX_CELLS) : 3u) + (unsigned)target_c);
                  advanced = 1;
                }
              }
              if (!advanced) {
                int dc = swat3_sa_perception_cell_at(&sim->sa,
                  (struct swat3_vec3){ ap.x, ap.y + 38.0f, ap.z });
                const struct swat3_sa_cell *d_cell =
                  (dc >= 0 && dc < sim->sa.ncells) ? &sim->sa.cells[dc] : NULL;
                const struct swat3_sa_cell *n_cell =
                  (npc_cell_i >= 0 && npc_cell_i < sim->sa.ncells)
                    ? ((npc_cell_i != dc) ? &sim->sa.cells[npc_cell_i] : NULL)
                    : ai_find_near_other_cell(sim, n->pos, dc);
                struct swat3_vec3 step_wp = ap;
                if (ad > 1.5f && d_cell &&
                    ai_portal_cells_walkable(sim, n->pos, ap, d_cell, n_cell, &step_wp, NULL)) {
                  walk_goal = step_wp;
                  direct_walk = 1;
                  force_walk = 1;
                } else {
                  walk = 0;
                  if (!ai_try_reroute_alert(sim, i, ap, n->pos, target_c, rerouted, -1)) {
                    sim->npc_has_alert[i] = 0u;
                    sim->npc_alert_kind[i] = 0u;
                    ai_clear_reroute(sim, i);
                  }
                }
              }
            } else if (walk == 1 && ap_open) {
              int ap_y_ok = (fabsf(ap.y - n->pos.y) <= 72.0f);
              if (!ap_y_ok && fabsf(ap.y - n->pos.y) <= 168.0f) {
                float ap_fy = ap.y;
                int have_floor = !(sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys)) ||
                                 (swat3_sim_find_floor_y(sim, ap.x, ap.y + 16.0f, ap.z, &ap_fy) &&
                                  fabsf(ap_fy - ap.y) <= 168.0f);
                if (have_floor) {
                  struct swat3_vec3 ap_f = { ap.x, ap_fy, ap.z };
                  ap_y_ok = swat3_sim_segment_has_floor(sim, n->pos, ap_f, 36.0f);
                }
              }
              if (ap_y_ok && ad <= 40.0f &&
                  !swat3_sim_segment_blocked_by_wall(sim, n->pos, ap) &&
                  (ad <= 24.0f || ai_door_los(sim, n_eye, ap_eye,
                    (ad > 24.0f && ad <= 40.0f && ap_y_ok) ? ap_door : -1))) {
                int enter_c = -1, from_c = -1;
                int cur_pi = -1;
                int next_pi = -1;
                int hop_mask_cleared = 0;
                int hop_alt_slot = -1;
                struct swat3_vec3 pt_pos = ap, next_pt = ap;
                int hop = ai_portal_next_hop(sim, ap, n->pos, target_c, 0, -1,
                                             sim->npc_reroute_mask[i], (int)sim->npc_reroute_cell[i] - 1,
                                             rerouted, NULL, &hop_alt_slot,
                                             &enter_c, &from_c, &cur_pi, &next_pi, &hop_mask_cleared,
                                             &pt_pos, &next_pt);
                if (hop == 3) {
                  walk = 0;
                  sim->npc_alert_pos[i] = next_pt;
                  sim->npc_has_alert[i] = 1u;
                  ai_clear_reroute(sim, i);
                  int hop_over = (hop_alt_slot >= 8 && enter_c >= 0 && enter_c < SWAT3_SA_MAX_CELLS);
                  if (hop_over)
                    sim->npc_reroute_cell[i] = (uint8_t)(enter_c + 1);
                  sim->npc_alert_kind[i] =
                    (uint8_t)((hop_over ? (3u + SWAT3_SA_MAX_CELLS) : 3u) + (unsigned)target_c);
                } else if (hop == 4) {
                  walk = 0;
                  if (rerouted && !hop_mask_cleared) {
                    if (!ai_try_reroute_alert(sim, i, ap, n->pos, target_c, rerouted, -1)) {
                      sim->npc_has_alert[i] = 0u;
                      sim->npc_alert_kind[i] = 0u;
                      ai_clear_reroute(sim, i);
                    }
                  } else {
                    if (cur_pi >= 0 || dist_xz(ap, next_pt) > 1.0f || fabsf(ap.y - next_pt.y) > 1.0f) {
                      sim->npc_alert_pos[i] = next_pt;
                      sim->npc_has_alert[i] = 1u;
                      if (hop_mask_cleared)
                        ai_clear_reroute(sim, i);
                      int hop_over = (hop_alt_slot >= 8 && enter_c >= 0 && enter_c < SWAT3_SA_MAX_CELLS);
                      if (hop_over)
                        sim->npc_reroute_cell[i] = (uint8_t)(enter_c + 1);
                      sim->npc_alert_kind[i] =
                        (uint8_t)((hop_over ? (3u + SWAT3_SA_MAX_CELLS) : 3u) + (unsigned)target_c);
                    } else {
                      sim->npc_has_alert[i] = 0u;
                      sim->npc_alert_kind[i] = 0u;
                      ai_clear_reroute(sim, i);
                    }
                  }
                } else if (hop == 2) {
                  int npc_c = swat3_sa_perception_cell_at(&sim->sa,
                    (struct swat3_vec3){ n->pos.x, n->pos.y + 38.0f, n->pos.z });
                  const struct swat3_sa_cell *dest = (enter_c >= 0 && enter_c < sim->sa.ncells)
                                                     ? &sim->sa.cells[enter_c] : NULL;
                  const struct swat3_sa_cell *from_cell =
                    (from_c >= 0 && from_c < sim->sa.ncells) ? &sim->sa.cells[from_c] : NULL;
                  int in_enter_cell = dest != NULL && npc_c == enter_c && ai_pos_in_cell_box(dest, n->pos);
                  int in_from_cell = from_c >= 0 && from_c < sim->sa.ncells &&
                                     ai_pos_in_cell_box(&sim->sa.cells[from_c], n->pos);
                  float cx = dest ? dest->center.x - pt_pos.x : 0.0f;
                  float cz = dest ? dest->center.z - pt_pos.z : 0.0f;
                  float passed = (n->pos.x - pt_pos.x) * cx + (n->pos.z - pt_pos.z) * cz;
                  const int geom = (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys));
                  struct swat3_vec3 next_f = next_pt;
                  int next_ok = !geom || swat3_sim_find_floor_y(sim, next_f.x,
                      next_f.y + 16.0f, next_f.z, &next_f.y);
                  int passed_portal = in_enter_cell || (!in_from_cell && passed > 0.0f && ad >= 16.0f);
                  int can_advance_next = passed_portal &&
                    (!dest || (next_ok && ai_portal_cell_walkable(sim, n->pos, next_f, dest, NULL)));
                  if (can_advance_next) {
                    walk = 0;
                    sim->npc_alert_pos[i] = next_pt;
                    sim->npc_has_alert[i] = 1u;
                    sim->npc_alert_kind[i] = (uint8_t)(3u + (unsigned)target_c);
                    ai_clear_reroute(sim, i);
                  } else if (!passed_portal && ad > 12.0f && (passed < 0.0f || in_from_cell)) {
                    walk_goal = pt_pos;
                    step_excl_pi = cur_pi;
                  } else if (dest) {
                    struct swat3_vec3 commit_entry = n->pos;
                    int has_commit_entry = 0;
                    struct swat3_vec3 allow_commit_pt = next_pt;
                    uint8_t commit_mask = 0u;
                    int commit_overflow = 0;
                    float c_mid_d = hypotf(cx, cz);
                    int picked = 0;
                    if (!picked && cur_pi >= 0 && cur_pi < SWAT3_SA_MAX_PORTALS) {
                      int cur_dir = (sim->sa.portals[cur_pi].cell_a == enter_c) ? 0 : 1;
                      if (isfinite(ai_portal_entry_dist(sim, cur_pi, cur_dir))) {
                        struct swat3_vec3 e_pts[AI_ENTRY_CAND_MAX];
                        float e_dists[AI_ENTRY_CAND_MAX];
                        int ne = ai_collect_valid_entries(sim, cur_pi, cur_dir, e_pts, e_dists);
                        int has_conn_entry = 0;
                        int found_entry = 0;
                        float best_d = INFINITY;
                        struct swat3_vec3 best_goal = n->pos;
                        struct swat3_vec3 best_entry = n->pos;
                        for (int k = 0; k < ne; k++) {
                          if (!next_ok || !ai_portal_cell_walkable(sim, e_pts[k], next_f, dest, NULL))
                            continue;
                          has_conn_entry = 1;
                          if (!(dist_xz(n->pos, e_pts[k]) > 1.0f))
                            continue;
                          struct swat3_vec3 goal_k = e_pts[k];
                          if (!ai_seg_walkable_step(sim, n->pos, e_pts[k], dest, from_cell, NULL)) {
                            struct swat3_vec3 step_wp = e_pts[k];
                            if (!ai_portal_cells_walkable(sim, n->pos, e_pts[k], dest, from_cell, &step_wp, NULL) ||
                                swat3_sa_perception_cell_at(&sim->sa,
                                  (struct swat3_vec3){ step_wp.x, step_wp.y + 38.0f, step_wp.z }) != enter_c ||
                                !ai_pos_in_cell_box(dest, step_wp))
                              continue;
                            goal_k = step_wp;
                          }
                          if (e_dists[k] < best_d) {
                            best_goal = goal_k;
                            best_entry = e_pts[k];
                            best_d = e_dists[k];
                            found_entry = 1;
                          }
                        }
                        if (found_entry) {
                          walk_goal = best_goal;
                          commit_entry = best_entry;
                          has_commit_entry = 1;
                          direct_walk = 1;
                          force_walk = 1;
                          picked = 1;
                        } else if (has_conn_entry) {
                          struct swat3_vec3 pt_f = g_portal_geom.p_floor[cur_pi];
                          if (dist_xz(n->pos, pt_f) > 0.5f &&
                              ai_seg_walkable_step(sim, n->pos, pt_f, from_cell, dest, NULL)) {
                            walk_goal = pt_f;
                            direct_walk = 1;
                            force_walk = 1;
                            picked = 1;
                          }
                        }
                      }
                    }
                    if (!picked && c_mid_d > 0.0f) {
                      struct swat3_vec3 push_pt = {
                        pt_pos.x + (cx / c_mid_d) * 36.0f, n->pos.y,
                        pt_pos.z + (cz / c_mid_d) * 36.0f
                      };
                      int push_ok = !geom || swat3_sim_find_floor_y(sim, push_pt.x,
                          fmaxf(n->pos.y, pt_pos.y) + 16.0f, push_pt.z, &push_pt.y);
                      struct swat3_vec3 step_wp = push_pt;
                      if (push_ok &&
                          swat3_sa_perception_cell_at(&sim->sa,
                            (struct swat3_vec3){ push_pt.x, push_pt.y + 38.0f, push_pt.z }) == enter_c &&
                          ai_pos_in_cell_box(dest, push_pt) &&
                          !swat3_sim_segment_blocked_by_wall(sim, pt_pos, push_pt) &&
                          !ai_crosses_blocked_door(sim, pt_pos, push_pt) &&
                          ai_portal_cells_walkable(sim, n->pos, push_pt, dest, from_cell, &step_wp, NULL) &&
                          dist_xz(n->pos, push_pt) > 6.0f &&
                          swat3_sa_perception_cell_at(&sim->sa,
                            (struct swat3_vec3){ step_wp.x, step_wp.y + 38.0f, step_wp.z }) == enter_c &&
                          ai_pos_in_cell_box(dest, step_wp) &&
                          next_ok && ai_portal_cell_walkable(sim, push_pt, next_f, dest, NULL)) {
                        walk_goal = step_wp;
                        direct_walk = 1;
                        if (dist_xz(step_wp, push_pt) > 1.0f) force_walk = 1;
                        commit_entry = push_pt;
                        has_commit_entry = 1;
                        picked = 1;
                      }
                    }
                    if (!picked) {
                      struct swat3_vec3 center_pt = { dest->center.x, n->pos.y, dest->center.z };
                      int cen_ok = 1;
                      if (geom) {
                        float y_hi = dest->bmax.y - 24.0f;
                        if (y_hi < dest->bmin.y + 8.0f)
                          y_hi = dest->bmin.y + 8.0f;
                        float y_ref1 = (n->pos.y >= dest->bmin.y - 8.0f && n->pos.y <= y_hi)
                                     ? n->pos.y + 16.0f : fminf(dest->bmin.y + 32.0f, y_hi);
                        cen_ok = swat3_sim_find_floor_y(sim, center_pt.x, y_ref1, center_pt.z, &center_pt.y) &&
                                 center_pt.y >= dest->bmin.y - 8.0f && center_pt.y <= dest->bmax.y - 16.0f;
                        if (!cen_ok) {
                          float y_ref2 = fmaxf(dest->bmin.y + 8.0f, fminf(dest->center.y, y_hi));
                          cen_ok = swat3_sim_find_floor_y(sim, center_pt.x, y_ref2, center_pt.z, &center_pt.y) &&
                                   center_pt.y >= dest->bmin.y - 8.0f && center_pt.y <= dest->bmax.y - 16.0f;
                        }
                      } else {
                        center_pt.y = (n->pos.y >= dest->bmin.y - 8.0f && n->pos.y <= dest->bmax.y - 16.0f)
                                    ? n->pos.y : dest->bmin.y + 4.0f;
                      }
                      struct swat3_vec3 step_wp = center_pt;
                      if (cen_ok && dist_xz(n->pos, center_pt) > 6.0f &&
                          swat3_sa_perception_cell_at(&sim->sa,
                            (struct swat3_vec3){ center_pt.x, center_pt.y + 38.0f, center_pt.z }) == enter_c &&
                          ai_pos_in_cell_box(dest, center_pt) &&
                          ai_portal_cells_walkable(sim, n->pos, center_pt, dest, from_cell, &step_wp, NULL) &&
                          swat3_sa_perception_cell_at(&sim->sa,
                            (struct swat3_vec3){ step_wp.x, step_wp.y + 38.0f, step_wp.z }) == enter_c &&
                          ai_pos_in_cell_box(dest, step_wp) &&
                          next_ok && ai_portal_cell_walkable(sim, center_pt, next_f, dest, NULL)) {
                        walk_goal = step_wp;
                        direct_walk = 1;
                        if (dist_xz(step_wp, center_pt) > 1.0f) force_walk = 1;
                        commit_entry = center_pt;
                        has_commit_entry = 1;
                        picked = 1;
                      }
                    }
                    if (!picked) {
                      struct swat3_vec3 step_wp = next_f;
                      int use_step_wp = 0;
                      if (next_ok && dist_xz(n->pos, next_f) > 1.0f &&
                          ai_portal_cells_walkable(sim, n->pos, next_f, dest, from_cell, &step_wp, NULL)) {
                        int wp_in_dest =
                          (swat3_sa_perception_cell_at(&sim->sa,
                             (struct swat3_vec3){ step_wp.x, step_wp.y + 38.0f, step_wp.z }) == enter_c &&
                           ai_pos_in_cell_box(dest, step_wp));
                        int direct_to_next =
                          (dist_xz(step_wp, next_f) <= 0.5f && ai_pos_in_cell_box(dest, next_f));
                        use_step_wp = wp_in_dest || direct_to_next;
                      }
                      if (use_step_wp) {
                        walk_goal = step_wp;
                        commit_entry = (dist_xz(step_wp, next_f) <= 1.0f) ? next_pt : step_wp;
                        has_commit_entry = 1;
                        force_walk = 1;
                        direct_walk = 1;
                      } else {
                        struct swat3_vec3 pt_f = pt_pos;
                        int pt_ok = !geom || swat3_sim_find_floor_y(sim, pt_f.x,
                            pt_f.y + 16.0f, pt_f.z, &pt_f.y);
                        if (pt_ok && dist_xz(n->pos, pt_f) > 0.5f &&
                            ai_seg_walkable_step(sim, n->pos, pt_f, from_cell, dest, NULL) &&
                            next_ok && ai_portal_cells_walkable(sim, pt_f, next_f, dest, from_cell, NULL, NULL)) {
                          walk_goal = pt_f;
                          force_walk = 1;
                          direct_walk = 1;
                        } else {
                          int alt_pi = -1, cur_slot = -1, fail_slot = -1, alt_slot = -1;
                          struct swat3_vec3 alt_goal = n->pos, alt_commit = n->pos;
                          int alt_has_commit = 0, alt_direct = 0;
                          int enter_has_ban = (enter_c >= 0 && enter_c < SWAT3_SA_MAX_CELLS &&
                                               sim->npc_reroute_cell[i] == (uint8_t)(enter_c + 1));
                          uint8_t enter_ban_mask = enter_has_ban ? sim->npc_reroute_mask[i] : 0u;
                          int enter_overflow = enter_has_ban ? rerouted : 0;
                          uint8_t alt_base_mask = 0u;
                          int alt_ban_fail = 1;
                          if (ai_find_alt_exit_from_cell(sim, enter_c, from_c, target_c, cur_pi, next_pi,
                                                         n->pos, passed_portal, enter_ban_mask, enter_overflow,
                                                         &alt_pi, &cur_slot, &fail_slot, &alt_slot, &alt_base_mask,
                                                         &alt_ban_fail, &alt_goal, &alt_commit, &alt_has_commit, &alt_direct)) {
                            uint8_t alt_mask = alt_base_mask;
                            if (cur_slot >= 0 && cur_slot < 8)
                              alt_mask |= (uint8_t)(1u << cur_slot);
                            if (alt_ban_fail && fail_slot >= 0 && fail_slot < 8)
                              alt_mask |= (uint8_t)(1u << fail_slot);
                            if (alt_direct && alt_pi >= 0) {
                              walk = 0;
                              sim->npc_alert_pos[i] = sim->sa.portals[alt_pi].pos;
                              sim->npc_has_alert[i] = 1u;
                              if (enter_c >= 0 && enter_c < SWAT3_SA_MAX_CELLS) {
                                sim->npc_reroute_mask[i] = alt_mask;
                                sim->npc_reroute_cell[i] =
                                  (alt_mask != 0u || alt_slot >= 8) ? (uint8_t)(enter_c + 1) : 0u;
                                sim->npc_alert_kind[i] =
                                  (uint8_t)(((alt_slot >= 8) ? (3u + SWAT3_SA_MAX_CELLS) : 3u) + (unsigned)target_c);
                              } else {
                                ai_clear_reroute(sim, i);
                                sim->npc_alert_kind[i] = (uint8_t)(3u + (unsigned)target_c);
                              }
                            } else {
                              walk_goal = alt_goal;
                              commit_entry = alt_commit;
                              has_commit_entry = alt_has_commit;
                              force_walk = 1;
                              direct_walk = 1;
                              if (alt_pi >= 0) {
                                allow_commit_pt = sim->sa.portals[alt_pi].pos;
                                commit_mask = alt_mask;
                                commit_overflow = (alt_slot >= 8 &&
                                                   dist_xz(commit_entry, allow_commit_pt) <= 1.0f &&
                                                   fabsf(commit_entry.y - allow_commit_pt.y) <= 1.0f) ? 1 : 0;
                              }
                            }
                          } else {
                            walk = 0;
                            if (!ai_try_reroute_alert(sim, i, ap, n->pos, target_c, rerouted, cur_pi)) {
                              sim->npc_has_alert[i] = 0u;
                              sim->npc_alert_kind[i] = 0u;
                              ai_clear_reroute(sim, i);
                            }
                          }
                        }
                      }
                    }
                    if (walk == 1) {
                      int has_door = (cur_pi >= 0 && cur_pi < sim->sa.nportals &&
                                      sim->sa.portals[cur_pi].door_idx >= 0);
                      if (has_commit_entry &&
                          (passed_portal || (!has_door && fabsf(commit_entry.y - n->pos.y) > 72.0f)) &&
                          !ai_pos_matches_other_portal(sim, commit_entry, allow_commit_pt)) {
                        sim->npc_alert_pos[i] = commit_entry;
                        sim->npc_has_alert[i] = 1u;
                        if (enter_c >= 0 && enter_c < SWAT3_SA_MAX_CELLS) {
                          sim->npc_reroute_mask[i] = commit_mask;
                          sim->npc_reroute_cell[i] =
                            (commit_mask != 0u || commit_overflow) ? (uint8_t)(enter_c + 1) : 0u;
                          sim->npc_alert_kind[i] =
                            (uint8_t)((commit_overflow ? (3u + SWAT3_SA_MAX_CELLS) : 3u) + (unsigned)target_c);
                        } else {
                          ai_clear_reroute(sim, i);
                          sim->npc_alert_kind[i] = (uint8_t)(3u + (unsigned)target_c);
                        }
                      } else {
                        step_excl_pi = cur_pi;
                      }
                    }
                  }
                } else {
                  walk = 0;
                  int found_cand = 0;
                  int in_enter_cell = 0;
                  if (hop == 1 && enter_c >= 0 && enter_c < sim->sa.ncells) {
                    const struct swat3_sa_cell *dest = &sim->sa.cells[enter_c];
                    const struct swat3_sa_cell *from_cell =
                      (from_c >= 0 && from_c < sim->sa.ncells) ? &sim->sa.cells[from_c] : NULL;
                    int npc_c = swat3_sa_perception_cell_at(&sim->sa,
                      (struct swat3_vec3){ n->pos.x, n->pos.y + 38.0f, n->pos.z });
                    in_enter_cell = (npc_c == enter_c && ai_pos_in_cell_box(dest, n->pos));
                    int in_from_cell = (from_cell != NULL && ai_pos_in_cell_box(from_cell, n->pos));
                    float cx = dest->center.x - pt_pos.x, cz = dest->center.z - pt_pos.z;
                    float passed = (n->pos.x - pt_pos.x) * cx + (n->pos.z - pt_pos.z) * cz;
                    int passed_portal = in_enter_cell || (!in_from_cell && passed > 0.0f && ad >= 16.0f);
                    int has_door = (cur_pi >= 0 && cur_pi < sim->sa.nportals &&
                                    sim->sa.portals[cur_pi].door_idx >= 0);
                    if (in_enter_cell && ad >= 16.0f) {
                      sim->npc_has_alert[i] = 0u;
                      sim->npc_alert_kind[i] = 0u;
                      ai_clear_reroute(sim, i);
                      found_cand = 1;
                    } else if (!passed_portal && ad > 12.0f && (passed < 0.0f || in_from_cell)) {
                      walk = 1;
                      walk_goal = pt_pos;
                      step_excl_pi = cur_pi;
                      found_cand = 1;
                    } else {
                      struct swat3_vec3 candidates[AI_ENTRY_CAND_MAX];
                      int ncandidates = ai_collect_entry_candidates(dest, pt_pos, candidates, AI_ENTRY_CAND_MAX);

                      for (int ci = 0; ci < ncandidates; ci++) {
                        float tx = candidates[ci].x;
                        float tz = candidates[ci].z;
                        float fy;
                        if (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys)) {
                          float y_hi = dest->bmax.y - 24.0f;
                          if (y_hi < dest->bmin.y + 8.0f)
                            y_hi = dest->bmin.y + 8.0f;
                          float y_ref1 = (n->pos.y >= dest->bmin.y - 8.0f && n->pos.y <= y_hi)
                                       ? n->pos.y + 16.0f : fminf(dest->bmin.y + 32.0f, y_hi);
                          int ok = swat3_sim_find_floor_y(sim, tx, y_ref1, tz, &fy) &&
                                   fy >= dest->bmin.y - 8.0f && fy <= dest->bmax.y - 16.0f;
                          if (!ok) {
                            float y_ref2 = fmaxf(dest->bmin.y + 8.0f, fminf(dest->center.y, y_hi));
                            ok = swat3_sim_find_floor_y(sim, tx, y_ref2, tz, &fy) &&
                                 fy >= dest->bmin.y - 8.0f && fy <= dest->bmax.y - 16.0f;
                          }
                          if (!ok)
                            continue;
                        } else {
                          fy = (n->pos.y >= dest->bmin.y - 8.0f && n->pos.y <= dest->bmax.y - 16.0f)
                             ? n->pos.y : dest->bmin.y + 4.0f;
                        }

                        struct swat3_vec3 cand = { tx, fy, tz };
                        float dy = fabsf(cand.y - n->pos.y);
                        if (dy > 168.0f ||
                            (dist_xz(pt_pos, cand) <= 1.0f && fabsf(cand.y - pt_pos.y) <= 24.0f) ||
                            swat3_sa_perception_cell_at(&sim->sa,
                              (struct swat3_vec3){ cand.x, cand.y + 38.0f, cand.z }) != enter_c)
                          continue;
                        int direct_ok = ai_seg_walkable_step(sim, n->pos, cand, dest, from_cell, NULL);
                        if (direct_ok) {
                          found_cand = 1;
                          walk = 1;
                          walk_goal = cand;
                          direct_walk = 1;
                          force_walk = 1;
                          if (passed_portal || (!has_door && dy > 72.0f)) {
                            sim->npc_alert_pos[i] = cand;
                            sim->npc_has_alert[i] = 1u;
                            sim->npc_alert_kind[i] = 2u;
                            ai_clear_reroute(sim, i);
                          } else {
                            step_excl_pi = cur_pi;
                          }
                          break;
                        }

                        float pfy = pt_pos.y;
                        if (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys) &&
                            !swat3_sim_find_floor_y(sim, pt_pos.x, pt_pos.y + 16.0f, pt_pos.z, &pfy))
                          continue;
                        struct swat3_vec3 pt_f = { pt_pos.x, pfy, pt_pos.z };
                        int via_ok = ai_seg_walkable_step(sim, n->pos, pt_f, dest, from_cell, NULL) && ai_seg_walkable_step(sim, pt_f, cand, dest, from_cell, NULL);
                        if (!via_ok)
                          continue;

                        found_cand = 1;
                        if (dist_xz(n->pos, pt_f) <= 0.5f && fabsf(n->pos.y - pt_f.y) <= 72.0f) {
                          walk = 1;
                          walk_goal = cand;
                          force_walk = 1;
                          direct_walk = 1;
                          if (passed_portal || (!has_door && dy > 72.0f)) {
                            sim->npc_alert_pos[i] = cand;
                            sim->npc_has_alert[i] = 1u;
                            sim->npc_alert_kind[i] = 2u;
                            ai_clear_reroute(sim, i);
                          } else {
                            step_excl_pi = cur_pi;
                          }
                        } else {
                          walk = 1;
                          walk_goal = pt_f;
                          force_walk = 1;
                          direct_walk = 1;
                          step_excl_pi = cur_pi;
                        }
                        break;
                      }
                    }
                  }
                  if (!found_cand) {
                    if (in_enter_cell ||
                        !ai_try_reroute_alert(sim, i, ap, n->pos, target_c, rerouted, cur_pi)) {
                      sim->npc_has_alert[i] = 0u;
                      sim->npc_alert_kind[i] = 0u;
                      ai_clear_reroute(sim, i);
                    }
                  }
                }
              } else if (ap_pi_same >= 0 && npc_cell_i >= 0 && npc_cell_i < sim->sa.ncells) {
                step_excl_pi = ap_pi_same;
                struct swat3_vec3 p_f = ap;
                int p_ok = !(sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys)) ||
                  swat3_sim_find_floor_y(sim, ap.x, fmaxf(n->pos.y, ap.y) + 16.0f, ap.z, &p_f.y);
                struct swat3_vec3 step_wp = p_f;
                if (p_ok &&
                    ai_portal_cells_walkable(sim, n->pos, p_f, &sim->sa.cells[npc_cell_i],
                                             NULL, &step_wp, NULL) &&
                    (dist_xz(step_wp, p_f) > 1.0f || fabsf(p_f.y - n->pos.y) > 40.0f)) {
                  walk_goal = step_wp;
                  direct_walk = 1;
                  force_walk = 1;
                }
              }
            }
            if (ai_profile.active) ai_profile.portal += SDL_GetPerformanceCounter() - portal_start;
          } else if (kind == 1u) {
            if (fabsf(ap.y - n->pos.y) <= 72.0f && ad <= 16.0f &&
                !swat3_sim_segment_blocked_by_wall(sim, n->pos, ap) &&
                ai_door_los(sim, n_eye, ap_eye, -1)) {
              walk = 0;
              sim->npc_has_alert[i] = 0u;
              sim->npc_alert_kind[i] = 0u;
              ai_clear_reroute(sim, i);
            }
          } else if (kind == 2u) {
            if (fabsf(ap.y - n->pos.y) <= 72.0f && ad <= 32.0f &&
                ai_npc_in_pos_cell(sim, n, ap) &&
                !swat3_sim_segment_blocked_by_wall(sim, n->pos, ap) &&
                ai_door_los(sim, n_eye, ap_eye, -1)) {
              walk = 0;
              sim->npc_has_alert[i] = 0u;
              sim->npc_alert_kind[i] = 0u;
              ai_clear_reroute(sim, i);
            }
            if (walk && sim->sa.ncells > 0) {
              int dc = swat3_sa_perception_cell_at(&sim->sa,
                         (struct swat3_vec3){ ap.x, ap.y + 38.0f, ap.z });
              int nc = swat3_sa_perception_cell_at(&sim->sa,
                         (struct swat3_vec3){ n->pos.x, n->pos.y + 38.0f, n->pos.z });
              const struct swat3_sa_cell *d_cell =
                (dc >= 0 && dc < sim->sa.ncells) ? &sim->sa.cells[dc] : NULL;
              const struct swat3_sa_cell *n_cell =
                (nc >= 0 && nc < sim->sa.ncells && nc != dc) ? &sim->sa.cells[nc] : NULL;
              if (!n_cell && d_cell && nc < 0)
                n_cell = ai_find_near_other_cell(sim, n->pos, dc);
              struct swat3_vec3 step_wp = ap;
              if (d_cell && ai_portal_cells_walkable(sim, n->pos, ap, d_cell, n_cell, &step_wp, NULL)) {
                walk_goal = step_wp;
                direct_walk = 1;
                if (dist_xz(step_wp, ap) > 1.0f)
                  force_walk = 1;
              } else {
                walk = 0;
                if (!ai_try_reroute_alert(sim, i, ap, n->pos, target_c, rerouted, -1)) {
                  sim->npc_has_alert[i] = 0u;
                  sim->npc_alert_kind[i] = 0u;
                  ai_clear_reroute(sim, i);
                }
              }
            }
          } else if (fabsf(ap.y - n->pos.y) <= 72.0f && ad <= 110.0f &&
                     !swat3_sim_segment_blocked_by_wall(sim, n->pos, ap) &&
                     ai_door_los(sim, n_eye, ap_eye, -1)) {
            walk = 0;
            sim->npc_has_alert[i] = 0u;
            sim->npc_alert_kind[i] = 0u;
            ai_clear_reroute(sim, i);
          }
          uint64_t walk_start = ai_profile.active ? SDL_GetPerformanceCounter() : 0;
          if (walk) {
            float leg_sc = (n->inj.leg_injury > 0)
                         ? (1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f)) : 1.0f;
            float stop_r = 36.0f;
            struct ai_npc_wp_cache *wp_entry = &npc_wp_cache[i];
            uint64_t door_sig = direct_walk ? 0 : ai_current_door_sig(sim);
            int reuse_wp = !direct_walk && sim->tick != 0 && wp_entry->valid &&
              wp_entry->scene_gen == sim->scene_generation && wp_entry->polys == sim->scn.polys &&
              wp_entry->door_sig == door_sig && sim->tick >= wp_entry->tick &&
              dist_xz(wp_entry->goal, walk_goal) < 1.0f &&
              fabsf(wp_entry->goal.y - walk_goal.y) < 1.0f &&
              ((!wp_entry->was_unreachable && sim->tick - wp_entry->tick < 6u &&
                dist_xz(n->pos, wp_entry->wp) > 12.0f) ||
               (wp_entry->was_unreachable && sim->tick - wp_entry->tick < 15u &&
                dist_xz(n->pos, wp_entry->from_pos) < 4.0f));
            int cached_wg_ok = 0;
            struct swat3_vec3 wp;
            if (direct_walk) {
              wp_entry->valid = 0;
              wp = walk_goal;
            } else if (reuse_wp) {
              wp = wp_entry->was_unreachable ? n->pos : wp_entry->wp;
              stop_r = wp_entry->stop_r;
            } else {
              wp = squad_move_goal(sim, n->pos, walk_goal, &stop_r);
            }
            float wdx = wp.x - n->pos.x, wdz = wp.z - n->pos.z;
            float wd = sqrtf(wdx * wdx + wdz * wdz);
            int arrived_dest = (kind != 2u) || ai_npc_in_pos_cell(sim, n, ap);
            float goal_min = (kind == 2u && !arrived_dest) ? 0.5f : 4.0f;
            if (!direct_walk && !reuse_wp && wd <= 1.0f && dist_xz(n->pos, walk_goal) > goal_min) {
              struct wg_key {
                uint64_t generation, door_sig;
                uintptr_t polys;
                uint32_t coords[6];
              } key = {0};
              struct wg_entry { struct wg_key key; int valid, wg_ok; };
              static _Thread_local struct wg_entry cache[128];
              key.generation = sim->scene_generation;
              key.door_sig = ai_current_door_sig(sim);
              key.polys = (uintptr_t)sim->scn.polys;
              memcpy(&key.coords[0], &n->pos.x, sizeof(uint32_t));
              memcpy(&key.coords[1], &n->pos.y, sizeof(uint32_t));
              memcpy(&key.coords[2], &n->pos.z, sizeof(uint32_t));
              memcpy(&key.coords[3], &walk_goal.x, sizeof(uint32_t));
              memcpy(&key.coords[4], &walk_goal.y, sizeof(uint32_t));
              memcpy(&key.coords[5], &walk_goal.z, sizeof(uint32_t));
              uint64_t hash = UINT64_C(14695981039346656037);
              const unsigned char *bytes = (const unsigned char *)&key;
              for (size_t k = 0; k < sizeof key; k++)
                hash = (hash ^ bytes[k]) * UINT64_C(1099511628211);
              struct wg_entry *entry = &cache[hash & 127u];
              int wg_ok;
              if (entry->valid && memcmp(&entry->key, &key, sizeof key) == 0) {
                wg_ok = entry->wg_ok;
              } else {
              const int geom = (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys));
              wg_ok = !geom ||
                          (!ai_crosses_blocked_door(sim, n->pos, walk_goal) &&
                           !swat3_sim_segment_blocked_by_wall(sim, n->pos, walk_goal) &&
                           swat3_sim_segment_has_floor(sim, n->pos, walk_goal, 36.0f));
              if (wg_ok) {
                struct swat3_vec3 chest_a = { n->pos.x, n->pos.y + 34.0f, n->pos.z };
                struct swat3_vec3 chest_b = { walk_goal.x, walk_goal.y + 34.0f, walk_goal.z };
                if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, chest_a, chest_b))
                  wg_ok = 0;
                if (wg_ok && fabsf(walk_goal.y - n->pos.y) <= 12.0f) {
                  struct swat3_vec3 hip_a = { n->pos.x, n->pos.y + 24.0f, n->pos.z };
                  struct swat3_vec3 hip_b = { walk_goal.x, walk_goal.y + 24.0f, walk_goal.z };
                  if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, hip_a, hip_b))
                    wg_ok = 0;
                }
              }
              if (wg_ok && sim->sa.ncells > 1) {
                int nc_cur = swat3_sa_perception_cell_at(&sim->sa,
                  (struct swat3_vec3){ n->pos.x, n->pos.y + 38.0f, n->pos.z });
                int wg_c = swat3_sa_perception_cell_at(&sim->sa,
                  (struct swat3_vec3){ walk_goal.x, walk_goal.y + 38.0f, walk_goal.z });
                const struct swat3_sa_cell *c1 =
                  (nc_cur >= 0 && nc_cur < sim->sa.ncells) ? &sim->sa.cells[nc_cur] : NULL;
                const struct swat3_sa_cell *c2 =
                  (wg_c >= 0 && wg_c < sim->sa.ncells && wg_c != nc_cur) ? &sim->sa.cells[wg_c] : NULL;
                if ((c1 || c2) && !ai_seg_in_cells(sim, n->pos, walk_goal, c1, c2))
                  wg_ok = 0;
              }
              entry->key = key;
              entry->wg_ok = wg_ok;
              entry->valid = 1;
              }
              if (wg_ok) {
                wp = walk_goal;
                wdx = wp.x - n->pos.x;
                wdz = wp.z - n->pos.z;
                wd = sqrtf(wdx * wdx + wdz * wdz);
              }
              cached_wg_ok = wg_ok;
            }
            if (!direct_walk && !reuse_wp)
              *wp_entry = (struct ai_npc_wp_cache){sim->scene_generation, sim->scn.polys,
                door_sig, sim->tick, walk_goal, wp, stop_r, cached_wg_ok, 1,
                n->pos, (uint8_t)(dist_xz(n->pos, wp) <= 1.0f && !cached_wg_ok)};
            if (wd > 4.0f || ((force_walk || dist_xz(wp, walk_goal) > 4.0f || (kind == 2u && !arrived_dest)) && wd > 0.5f)) {
              float move_yaw = direction_angle(wdz, wdx);
              ai_turn_toward_yaw(n, move_yaw, 0.28f);
              int door_busy = ai_open_doors_ahead(sim, n->pos, move_yaw, 54.0f);
              float step_d = fminf(wd, 2.0f * leg_sc);
              int stepped = (direct_walk
                    ? swat3_sim_walk_ai(sim, &n->pos, (wdx / wd) * step_d, (wdz / wd) * step_d, 36.0f)
                    : ai_walk_steered(sim, &n->pos, wdx / wd, wdz / wd, step_d, 36.0f));
              if (!stepped) wp_entry->valid = 0;
              if (!stepped && !door_busy) {
                if (!ai_try_reroute_alert(sim, i, ap, n->pos, target_c, rerouted, step_excl_pi)) {
                  sim->npc_has_alert[i] = 0u;
                  sim->npc_alert_kind[i] = 0u;
                  ai_clear_reroute(sim, i);
                }
              }
            } else {
              int wp_same_floor = fabsf(wp.y - n->pos.y) <= 72.0f &&
                                  fabsf(walk_goal.y - n->pos.y) <= 72.0f &&
                                  fabsf(ap.y - n->pos.y) <= 72.0f;
              int nudged_in = 0;
              if (kind == 2u && !arrived_dest && wp_same_floor && sim->sa.ncells > 0) {
                int dest_c = swat3_sa_perception_cell_at(&sim->sa,
                  (struct swat3_vec3){ ap.x, ap.y + 38.0f, ap.z });
                if (dest_c >= 0 && dest_c < sim->sa.ncells) {
                  const struct swat3_sa_cell *dest = &sim->sa.cells[dest_c];
                  float cdx = dest->center.x - n->pos.x;
                  float cdz = dest->center.z - n->pos.z;
                  float cd = hypotf(cdx, cdz);
                  if (cd > 0.5f) {
                    float step_yaw = direction_angle(cdz, cdx);
                    ai_turn_toward_yaw(n, step_yaw, 0.28f);
                    int door_busy = ai_open_doors_ahead(sim, n->pos, step_yaw, 54.0f);
                    float nudge_d = fminf(cd, 2.0f * leg_sc);
                    int stepped = swat3_sim_walk_ai(sim, &n->pos, (cdx / cd) * nudge_d,
                                                   (cdz / cd) * nudge_d, 36.0f);
                    float post_cd = dist_xz(n->pos, dest->center);
                    if (door_busy || ai_npc_in_pos_cell(sim, n, ap) ||
                        (stepped && post_cd < cd - 0.25f))
                      nudged_in = 1;
                  }
                }
              }
              if (!nudged_in) {
                int need_reroute = !wp_same_floor || !arrived_dest || target_c >= 0 ||
                                   kind == 1u || swat3_sim_segment_blocked_by_wall(sim, n->pos, ap) ||
                                   dist_xz(wp, walk_goal) > 4.0f;
                if (!need_reroute || !ai_try_reroute_alert(sim, i, ap, n->pos, target_c, rerouted, step_excl_pi)) {
                  sim->npc_has_alert[i] = 0u;
                  sim->npc_alert_kind[i] = 0u;
                  ai_clear_reroute(sim, i);
                }
              }
            }
          }
          if (ai_profile.active) ai_profile.walk += SDL_GetPerformanceCounter() - walk_start;
        } else if ((n->starting_mode == 2u || n->starting_mode == 3u) &&
                   n->ai_mode == SWAT3_AI_MODE_NORMAL) {
          float step = 2.0f * ((n->inj.leg_injury > 0)
                               ? (1.0f - 0.5f * ((float)n->inj.leg_injury * 0.01f)) : 1.0f);
          (void)ai_open_doors_ahead(sim, n->pos, n->yaw_rad, 52.0f);
          (void)ai_walk_steered(sim, &n->pos, cosf(n->yaw_rad), sinf(n->yaw_rad), step, 36.0f);
        }
        if (ai_profile.active) ai_profile.alert += SDL_GetPerformanceCounter() - state_start;
      } else if (n->state == SWAT3_NPC_IDLE && n->ai_mode == SWAT3_AI_MODE_NORMAL &&
                 ((sim->tick + i * 7u) % 45u) == 0u) {
        struct swat3_vec3 dm = n->pos;
        if (ai_nearest_doorway_pos(sim, n->pos, 260.0f, &dm)) {
          float dyaw = direction_angle(dm.z - n->pos.z, dm.x - n->pos.x);
          uint32_t sh = ai_hash_u32((uint32_t)(sim->tick / 45u), (uint32_t)i, 1u);
          ai_turn_toward_yaw(n, dyaw + ai_signed_unit(sh) * 0.25f, 0.35f);
        }
      }
      /* Check hostile suspects returning fire against active friendly security guards */
      int best_f = -1;
      float best_fd = 900.0f;
      for (size_t k = 0; k < sim->nnpcs; k++) {
        const struct swat3_npc *f = &sim->npcs[k];
        if (!f->active || f->role != SWAT3_ROLE_SUSPECT || !f->friendly ||
            f->state == SWAT3_NPC_SURRENDERING || f->state == SWAT3_NPC_CUFFED ||
            f->state == SWAT3_NPC_INCAPACITATED)
          continue;
        float d = dist_xz(n->pos, f->pos);
        if (d > best_fd || fabsf(f->pos.y - n->pos.y) > 160.0f)
          continue;
        struct swat3_vec3 f_eye = { f->pos.x, f->pos.y + 52.0f, f->pos.z };
        if (ai_door_los(sim, n_eye, f_eye, -1) &&
            !ai_line_of_fire_blocked(sim, (int)i, (int)k, n_eye, f_eye)) {
          best_fd = d;
          best_f = (int)k;
        }
      }
      if (best_f >= 0) {
        const struct swat3_npc *f = &sim->npcs[best_f];
        const float desired_yaw = direction_angle(f->pos.z - n->pos.z, f->pos.x - n->pos.x);
        ai_turn_toward_yaw(n, desired_yaw, 0.72f);
        const float ydiff = ai_yaw_diff(desired_yaw, n->yaw_rad);
        n->state = SWAT3_NPC_ENGAGING;
        if (n->fire_cooldown == 0 && (i >= SWAT3_MAX_NPCS || sim->npc_reload_ticks[i] == 0u) &&
            n->armed && fabsf(ydiff) <= 0.65f) {
          if (!sgun) {
            wid = sim->weapons.suspect;
            sgun = swat3_weapon_get(&sim->weapons, wid);
          }
          n->fire_cooldown = ai_suspect_fire_cooldown(sim, n, sgun);
          n->kit.muzzle_flash_ticks = (sgun && sgun->flash_mul > 0.f) ? 1 : 0;
          emit_ai_gunshot(sim, wid, n->pos);
          float aim_pitch = (best_fd > 1.0f)
                          ? direction_angle((f->pos.y + 44.0f) - n_eye.y, best_fd) : 0.0f;
          n->pitch_rad = aim_pitch;
          swat3_ballistics_fire(sim, (int)i, n_eye, n->yaw_rad, aim_pitch, sgun, 0, NULL);
          consume_npc_ammo(sim, i, n, wid, sgun);
        }
      }
    }
  }
  if (ai_profile.active)
    ai_profile.suspects += SDL_GetPerformanceCounter() - loop_start;
  g_step_sim = NULL;
  ai_clear_step_signatures();
}

void swat3_ai_step(struct swat3_sim *sim)
{
  static int enabled = -1;
  if (enabled < 0) enabled = getenv("SWAT3_DYN_PROFILE") != NULL;
  if (!enabled || !sim) { swat3_ai_step_impl(sim); return; }
  ai_profile.active = 1;
  uint64_t start = SDL_GetPerformanceCounter();
  swat3_ai_step_impl(sim);
  ai_profile.total += SDL_GetPerformanceCounter() - start;
  ai_profile.active = 0;
  if (++ai_profile.ticks == 30) {
    double ms = 1000.0 / (double)SDL_GetPerformanceFrequency() / 30.0;
    fprintf(stderr, "SWAT3_AI_PROFILE ticks=30 total_ms=%.3f officers_ms=%.3f suspects_ms=%.3f see_ms=%.3f patrol_ms=%.3f alert_ms=%.3f threat_ms=%.3f portal_ms=%.3f walk_ms=%.3f los_calls=%u los_ms=%.3f path_calls=%u path_ms=%.3f\n",
            ai_profile.total * ms, ai_profile.officers * ms, ai_profile.suspects * ms,
            ai_profile.see * ms, ai_profile.patrol * ms, ai_profile.alert * ms,
            ai_profile.threat * ms, ai_profile.portal * ms, ai_profile.walk * ms,
            ai_profile.los_calls, ai_profile.los * ms,
            ai_profile.path_calls, ai_profile.path * ms);
    memset(&ai_profile, 0, sizeof ai_profile);
  }
}
