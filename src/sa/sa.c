/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sa: Spatial Awareness — cell-and-portal sound propagation, dynamic door
 * occlusion, light/sound AI perception, squad radio, and 16-voice mixer. */
#include "sa/sa.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *swat3_sa_component(void)
{
  return "sa";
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

void swat3_sa_init(struct swat3_sa_world *sa)
{
  if (!sa)
    return;
  memset(sa, 0, sizeof *sa);
}

int swat3_sa_add_cell(struct swat3_sa_world *sa, const char *name,
                      struct swat3_vec3 bmin, struct swat3_vec3 bmax,
                      float light_level, float noise_db, float reverb)
{
  if (!sa || sa->ncells >= SWAT3_SA_MAX_CELLS)
    return -1;
  int id = sa->ncells++;
  struct swat3_sa_cell *c = &sa->cells[id];
  memset(c, 0, sizeof *c);
  snprintf(c->name, sizeof c->name, "%s", name ? name : "cell");
  c->bmin = bmin;
  c->bmax = bmax;
  c->center.x = 0.5f * (bmin.x + bmax.x);
  c->center.y = 0.5f * (bmin.y + bmax.y);
  c->center.z = 0.5f * (bmin.z + bmax.z);
  c->light_level = light_level;
  c->noise_db = noise_db;
  c->reverb = reverb;
  return id;
}

int swat3_sa_add_portal(struct swat3_sa_world *sa, int cell_a, int cell_b,
                        int door_idx, float open_fraction, struct swat3_vec3 pos)
{
  if (!sa || cell_a < 0 || cell_b < 0 || cell_a == cell_b ||
      cell_a >= sa->ncells || cell_b >= sa->ncells ||
      sa->nportals >= SWAT3_SA_MAX_PORTALS)
    return -1;
  int id = sa->nportals++;
  struct swat3_sa_portal *p = &sa->portals[id];
  p->cell_a = cell_a;
  p->cell_b = cell_b;
  p->door_idx = door_idx;
  p->open_fraction = open_fraction;
  p->pos = pos;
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

void swat3_sa_build_from_scn(struct swat3_sa_world *sa, const struct swat3_scn *scn)
{
  if (!sa)
    return;
  swat3_sa_init(sa);
  if (!scn)
    return;

  for (uint32_t e = 0; e < scn->nentities && sa->ncells < SWAT3_SA_MAX_CELLS; e++) {
    const struct swat3_scn_entity *ent = &scn->entities[e];
    const char *cls = swat3_scn_ent_get(ent, "classname");
    if (!sa_ieq(cls, "cell"))
      continue;
    const char *tname = swat3_scn_ent_get(ent, "targetname");
    struct swat3_vec3 org = { 0.f, 48.f, 0.f };
    parse_vec3(swat3_scn_ent_get(ent, "origin"), &org);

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
    int cid = swat3_sa_add_cell(sa, tname ? tname : "room",
                                bmin, bmax, light, noise, 0.35f);
    if (cid >= 0)
      sa->cells[cid].center = org;
  }

  /* Refine cell bounds from polygons tagged with cell_id */
  for (uint32_t p = 0; p < scn->npolys; p++) {
    uint32_t cid = scn->polys[p].cell_id;
    if ((int)cid >= 0 && (int)cid < sa->ncells) {
      struct swat3_sa_cell *c = &sa->cells[cid];
      for (uint16_t k = 0; k < scn->polys[p].num_verts; k++) {
        uint32_t vi = scn->indices[scn->polys[p].first_corner + k];
        if (vi < scn->nverts) {
          struct swat3_vec3 v = scn->verts[vi];
          if (v.x < c->bmin.x) c->bmin.x = v.x;
          if (v.y < c->bmin.y) c->bmin.y = v.y;
          if (v.z < c->bmin.z) c->bmin.z = v.z;
          if (v.x > c->bmax.x) c->bmax.x = v.x;
          if (v.y > c->bmax.y) c->bmax.y = v.y;
          if (v.z > c->bmax.z) c->bmax.z = v.z;
        }
      }
    }
  }

  /* Link cells connected by Door entities (door_idx aligned with sim->doors) */
  int door_idx = 0;
  for (uint32_t e = 0; e < scn->nentities && door_idx < SWAT3_SA_MAX_DOORS; e++) {
    const struct swat3_scn_entity *ent = &scn->entities[e];
    if (!sa_ieq(swat3_scn_ent_get(ent, "classname"), "Door"))
      continue;
    if (ent->model_idx < 1 || (uint32_t)ent->model_idx > scn->nsubmodels ||
        ent->model_idx > 256)
      continue;
    sa->door_tracked[door_idx] = 1;
    sa->door_open[door_idx] = 0.0f;
    struct swat3_vec3 o1 = { 0,0,0 }, o2 = { 0,0,0 };
    const char *s1 = swat3_scn_ent_get(ent, "Origin");
    const char *s2 = swat3_scn_ent_get(ent, "Origin2");
    if (parse_vec3(s1, &o1) == 0) {
      if (parse_vec3(s2, &o2) != 0)
        o2 = o1;
      struct swat3_vec3 mid = {
        0.5f * (o1.x + o2.x),
        0.5f * (o1.y + o2.y) + 36.0f,
        0.5f * (o1.z + o2.z)
      };
      float dx = o2.x - o1.x, dz = o2.z - o1.z;
      float len = sqrtf(dx * dx + dz * dz);
      struct swat3_vec3 nrm = (len > 1.f)
          ? (struct swat3_vec3){ -dz / len, 0.f, dx / len }
          : (struct swat3_vec3){ 0.f, 0.f, 1.f };
      struct swat3_vec3 pa = { mid.x + nrm.x * 42.f, mid.y, mid.z + nrm.z * 42.f };
      struct swat3_vec3 pb = { mid.x - nrm.x * 42.f, mid.y, mid.z - nrm.z * 42.f };
      int ca = swat3_sa_cell_at(sa, pa);
      int cb = swat3_sa_cell_at(sa, pb);
      if (ca >= 0 && cb >= 0 && ca != cb)
        swat3_sa_add_portal(sa, ca, cb, door_idx, 0.0f, mid);
    }
    door_idx++;
  }

  /* Link AssociatedCell pairs and adjacent overlapping cells (open archways) */
  for (uint32_t e = 0; e < scn->nentities; e++) {
    const struct swat3_scn_entity *ent = &scn->entities[e];
    if (!sa_ieq(swat3_scn_ent_get(ent, "classname"), "cell"))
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

  if (kind == SWAT3_SA_RADIO && same_squad_radio) {
    out->heard = 1;
    out->perceived_db = 75.0f;
    out->lowpass_cutoff = 1.0f;
    out->reverb_mix = 0.05f;
    out->hops = 0;
    out->arrival_dir = v3_dir(listener_pos, src_pos);
    return;
  }

  float base_db = event_base_db(kind) + source_db_offset;
  int sc = swat3_sa_cell_at(sa, src_pos);
  int lc = swat3_sa_cell_at(sa, listener_pos);
  float noise_floor = (sa && lc >= 0) ? sa->cells[lc].noise_db : 24.0f;
  float rev = (sa && lc >= 0) ? sa->cells[lc].reverb : 0.25f;

  if (!sa || sc < 0 || lc < 0 || sc == lc) {
    float d = v3_dist(src_pos, listener_pos);
    out->perceived_db = base_db - dist_loss_db(d);
    out->lowpass_cutoff = 1.0f;
    out->reverb_mix = rev;
    out->hops = 0;
    out->arrival_dir = v3_dir(listener_pos, src_pos);
    out->heard = (out->perceived_db > noise_floor + 3.0f) ? 1 : 0;
    return;
  }

  /* Dijkstra over cells minimizing acoustic loss (portal loss + path length) */
  float best_loss[SWAT3_SA_MAX_CELLS];
  float best_cut[SWAT3_SA_MAX_CELLS];
  int prev_portal[SWAT3_SA_MAX_CELLS];
  int hops[SWAT3_SA_MAX_CELLS];
  int vis[SWAT3_SA_MAX_CELLS];

  for (int i = 0; i < sa->ncells; i++) {
    best_loss[i] = 1e9f;
    best_cut[i] = 1.0f;
    prev_portal[i] = -1;
    hops[i] = 0;
    vis[i] = 0;
  }
  best_loss[sc] = 0.0f;

  for (int iter = 0; iter < sa->ncells; iter++) {
    int u = -1;
    float best = 1e8f;
    for (int i = 0; i < sa->ncells; i++) {
      if (!vis[i] && best_loss[i] < best) {
        best = best_loss[i];
        u = i;
      }
    }
    if (u < 0 || u == lc)
      break;
    vis[u] = 1;

    struct swat3_vec3 u_anchor = (u == sc) ? src_pos
                                           : sa->portals[prev_portal[u]].pos;

    for (int p = 0; p < sa->nportals; p++) {
      const struct swat3_sa_portal *pt = &sa->portals[p];
      int v = -1;
      if (pt->cell_a == u) v = pt->cell_b;
      else if (pt->cell_b == u) v = pt->cell_a;
      if (v < 0 || vis[v])
        continue;

      float of = pt->open_fraction;
      float p_loss = 2.0f * of + 14.5f * (1.0f - of);
      float seg_d = v3_dist(u_anchor, pt->pos);
      float cand_loss = best_loss[u] + p_loss + dist_loss_db(seg_d) * 0.55f;
      if (cand_loss < best_loss[v]) {
        best_loss[v] = cand_loss;
        float p_cut = 0.94f * of + 0.28f * (1.0f - of);
        best_cut[v] = best_cut[u] * p_cut;
        prev_portal[v] = p;
        hops[v] = hops[u] + 1;
      }
    }
  }

  if (prev_portal[lc] >= 0) {
    const struct swat3_sa_portal *last_p = &sa->portals[prev_portal[lc]];
    float tail_d = v3_dist(last_p->pos, listener_pos);
    float total_loss = best_loss[lc] + dist_loss_db(tail_d) * 0.55f;
    out->perceived_db = base_db - total_loss;
    out->lowpass_cutoff = best_cut[lc];
    out->reverb_mix = rev;
    out->hops = hops[lc];
    out->arrival_dir = v3_dir(listener_pos, last_p->pos);
  } else {
    /* Through solid structural walls when no portal chain connects cells */
    float d = v3_dist(src_pos, listener_pos);
    out->perceived_db = base_db - 32.0f - dist_loss_db(d);
    out->lowpass_cutoff = 0.14f;
    out->reverb_mix = rev;
    out->hops = 0;
    out->arrival_dir = v3_dir(listener_pos, src_pos);
  }
  out->heard = (out->perceived_db > noise_floor + 3.0f) ? 1 : 0;
}

static int segment_hits_bsp_polys(struct swat3_vec3 a, struct swat3_vec3 b,
                                  uint32_t npolys, const struct swat3_scn_poly *polys,
                                  uint32_t nplanes, const struct swat3_plane *planes,
                                  uint32_t nverts, const struct swat3_vec3 *verts,
                                  const uint32_t *indices)
{
  float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
  for (uint32_t i = 0; i < npolys; i++) {
    const struct swat3_scn_poly *p = &polys[i];
    if (p->num_verts < 3 || p->plane_idx >= nplanes || is_nonblocking_poly(p))
      continue;
    const struct swat3_plane *pl = &planes[p->plane_idx];
    float d0 = pl->nx * a.x + pl->ny * a.y + pl->nz * a.z - pl->dist;
    float d1 = pl->nx * b.x + pl->ny * b.y + pl->nz * b.z - pl->dist;
    if ((d0 > 0.5f && d1 < -0.5f) || (d0 < -0.5f && d1 > 0.5f)) {
      float t = d0 / (d0 - d1);
      struct swat3_vec3 hit = { a.x + dx * t, a.y + dy * t, a.z + dz * t };
      float x0 = 1e30f, y0 = 1e30f, z0 = 1e30f;
      float x1 = -1e30f, y1 = -1e30f, z1 = -1e30f;
      for (uint16_t k = 0; k < p->num_verts; k++) {
        uint32_t vi = indices[p->first_corner + k];
        if (vi >= nverts)
          continue;
        struct swat3_vec3 v = verts[vi];
        if (v.x < x0) x0 = v.x;
        if (v.x > x1) x1 = v.x;
        if (v.y < y0) y0 = v.y;
        if (v.y > y1) y1 = v.y;
        if (v.z < z0) z0 = v.z;
        if (v.z > z1) z1 = v.z;
      }
      if (hit.x >= x0 - 2.f && hit.x <= x1 + 2.f &&
          hit.y >= y0 - 2.f && hit.y <= y1 + 2.f &&
          hit.z >= z0 - 2.f && hit.z <= z1 + 2.f)
        return 1;
    }
  }
  return 0;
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
  float dist = sqrtf(dx * dx + dy * dy + dz * dz);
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
    vc = swat3_sa_cell_at(sa, viewer_pos);
    tc = swat3_sa_cell_at(sa, target_pos);
    if (tc >= 0)
      light = sa->cells[tc].light_level;
  }
  if (target_flashlight_on)
    light = 1.0f;

  float max_range = 36.0f + 780.0f * light * light;
  if (dist > max_range)
    return 0;

  /* Closed door portals block sight between cells */
  if (sa && sa->ncells > 0 && sa->nportals > 0 && vc >= 0 && tc >= 0 && vc != tc) {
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
      for (int p = 0; p < sa->nportals; p++) {
        const struct swat3_sa_portal *pt = &sa->portals[p];
        if (pt->open_fraction < 0.25f)
          continue;
        int v = (pt->cell_a == u) ? pt->cell_b
              : ((pt->cell_b == u) ? pt->cell_a : -1);
        if (v >= 0 && v < sa->ncells && !vis[v]) {
          vis[v] = 1;
          q[qt++] = v;
        }
      }
    }
    if (!vis[tc])
      return 0;
  }

  if (scn) {
    if (segment_hits_bsp_polys(viewer_pos, target_pos,
                               scn->npolys, scn->polys,
                               scn->nplanes, scn->planes,
                               scn->nverts, scn->verts, scn->indices))
      return 0;

    /* Check closed Door submodels (including exterior porch doors) */
    int door_idx = 0;
    for (uint32_t e = 0; e < scn->nentities && door_idx < SWAT3_SA_MAX_DOORS; e++) {
      const struct swat3_scn_entity *ent = &scn->entities[e];
      if (!sa_ieq(swat3_scn_ent_get(ent, "classname"), "Door"))
        continue;
      if (ent->model_idx < 1 || (uint32_t)ent->model_idx > scn->nsubmodels ||
          ent->model_idx > 256)
        continue;
      int is_closed = (!sa || !sa->door_tracked[door_idx] ||
                       sa->door_open[door_idx] < 0.25f);
      if (is_closed) {
        const struct swat3_scn_submodel *sm = &scn->submodels[ent->model_idx - 1];
        if (segment_hits_bsp_polys(viewer_pos, target_pos,
                                   sm->npolys, sm->polys,
                                   sm->nplanes, sm->planes,
                                   sm->nverts, sm->verts, sm->indices))
          return 0;
      }
      door_idx++;
    }
  }
  return 1;
}

int swat3_sa_trigger_voice(struct swat3_sa_world *sa,
                           const struct swat3_pcm *clip,
                           enum swat3_sa_event_kind kind,
                           struct swat3_vec3 src_pos,
                           struct swat3_vec3 listener_pos,
                           float listener_yaw_rad)
{
  if (!sa || !clip || !clip->samples || clip->nsamples == 0)
    return -1;
  struct swat3_sa_hearing h;
  swat3_sa_propagate(sa, kind, src_pos, listener_pos,
                     kind == SWAT3_SA_RADIO, &h);
  if (!h.heard)
    return -1;

  int slot = -1;
  for (int i = 0; i < SWAT3_SA_MAX_VOICES; i++) {
    if (!sa->voices[i].active) {
      slot = i;
      break;
    }
  }
  if (slot < 0)
    slot = 0;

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
  v->reverb_send = h.reverb_mix * 0.35f;
  return slot;
}

void swat3_sa_mix_stereo(struct swat3_sa_world *sa, int16_t *out_lr,
                         size_t frames)
{
  if (!sa || !out_lr)
    return;
  const size_t rev_len = sizeof(sa->rev_buf) / sizeof(sa->rev_buf[0]);
  for (size_t f = 0; f < frames; f++) {
    float ml = 0.0f, mr = 0.0f, rsend = 0.0f;
    for (int i = 0; i < SWAT3_SA_MAX_VOICES; i++) {
      struct swat3_sa_voice *v = &sa->voices[i];
      if (!v->active)
        continue;
      if (v->cursor >= v->nsamples) {
        if (v->loop && v->nsamples) v->cursor = 0;
        else { v->active = 0; continue; }
      }
      float s = (float)v->pcm[v->cursor++];
      float a = v->lowpass_cutoff;
      v->lp_state_l += a * (s * v->gain_l - v->lp_state_l);
      v->lp_state_r += a * (s * v->gain_r - v->lp_state_r);
      ml += v->lp_state_l;
      mr += v->lp_state_r;
      rsend += 0.5f * (v->lp_state_l + v->lp_state_r) * v->reverb_send;
    }
    float tail = sa->rev_buf[sa->rev_pos];
    sa->rev_buf[sa->rev_pos] = rsend + tail * 0.42f;
    sa->rev_pos = (sa->rev_pos + 1u) % rev_len;

    int32_t il = (int32_t)(ml + tail);
    int32_t ir = (int32_t)(mr + tail);
    if (il > 32767) il = 32767; else if (il < -32768) il = -32768;
    if (ir > 32767) ir = 32767; else if (ir < -32768) ir = -32768;
    out_lr[f * 2u + 0] = (int16_t)il;
    out_lr[f * 2u + 1] = (int16_t)ir;
  }
}
