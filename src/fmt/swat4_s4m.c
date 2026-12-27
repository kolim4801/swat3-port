/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat4_s4m: clean-room SWAT 4 / Stetchkov .s4m & .usx scene, door & spawner loader. */
#include "fmt/swat4_s4m.h"
#include "core/grid_ray.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <pthread.h>
#include <unistd.h>
#endif

#define SWAT4_PI 3.14159265358979323846f
#define SWAT4_SA_MAX_CELLS 96u
#define SWAT4_SA_MAX_PORTALS 192u
#define SWAT4_SA_MAX_DOORS 160u
#define SWAT4_MAX_WORLD_POLYS 1000000u

static uint16_t rd16(const uint8_t *p)
{
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float rdf32(const uint8_t *p)
{
  float f = 0.0f;
  memcpy(&f, p, sizeof f);
  return f;
}

static char ch_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (ch_lo(*a) != ch_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int icontains(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle)
    return 0;
  size_t nl = strlen(needle);
  for (size_t i = 0; hay[i]; i++) {
    size_t k = 0;
    while (k < nl && hay[i + k] && ch_lo(hay[i + k]) == ch_lo(needle[k]))
      k++;
    if (k == nl)
      return 1;
  }
  return 0;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0)
    return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t n = strlen(src);
  if (n >= cap)
    n = cap - 1u;
  if (n > 0)
    memcpy(dst, src, n);
  dst[n] = '\0';
}

static struct swat3_vec3 ue2_to_s3_pos(float ux, float uy, float uz)
{
  return (struct swat3_vec3){
    ux * SWAT4_UU_TO_INCHES,
    uz * SWAT4_UU_TO_INCHES,
    -uy * SWAT4_UU_TO_INCHES
  };
}

static float rot_yaw_rad(int32_t yaw)
{
  return (float)yaw * (2.0f * SWAT4_PI / 65536.0f);
}

static struct swat3_vec3 apply_ue2_xfm(struct swat3_vec3 p,
                                       const int32_t pyr[3],
                                       float draw_scale,
                                       const float scale3d[3],
                                       const float loc[3])
{
  float lx = p.x * draw_scale * scale3d[0];
  float ly = p.y * draw_scale * scale3d[1];
  float lz = p.z * draw_scale * scale3d[2];

  float pr = rot_yaw_rad(pyr[0]);
  float yr = rot_yaw_rad(pyr[1]);
  float rr = rot_yaw_rad(pyr[2]);
  float cr = cosf(rr), sr = sinf(rr);
  float cp = cosf(pr), sp = sinf(pr);
  float cy = cosf(yr), sy = sinf(yr);

  /* Roll around UE2 X, Pitch around UE2 Y, Yaw around UE2 Z */
  float y1 = ly * cr - lz * sr;
  float z1 = ly * sr + lz * cr;
  float x1 = lx;

  float x2 = x1 * cp - z1 * sp;
  float z2 = x1 * sp + z1 * cp;
  float y2 = y1;

  float x3 = x2 * cy - y2 * sy + loc[0];
  float y3 = x2 * sy + y2 * cy + loc[1];
  float z3 = z2 + loc[2];

  return ue2_to_s3_pos(x3, y3, z3);
}

/* ---- .usx StaticMesh Loader --------------------------------------------- */

struct usx_props {
  char mat_names[32][80];
  size_t n_mats;
};

static int usx_prop_cb(const struct swat4_ue2_pkg *pkg,
                       const struct swat4_ue2_prop *pr, void *ctx)
{
  struct usx_props *up = ctx;
  if (!ieq(pr->name, "Materials") || pr->type != SWAT4_PROP_ARRAY || !pr->data || pr->size == 0)
    return 0;
  size_t q = 0;
  int32_t cnt = 0;
  if (swat4_ue2_read_compact_index(pr->data, pr->size, &q, &cnt) != 0 || cnt <= 0)
    return 0;
  for (int32_t i = 0; i < cnt && q < pr->size; i++) {
    while (q < pr->size) {
      int32_t ni = 0;
      if (swat4_ue2_read_compact_index(pr->data, pr->size, &q, &ni) != 0)
        return 0;
      const char *nm = swat4_ue2_name(pkg, ni);
      if (!nm)
        return 0;
      if (strcmp(nm, "None") == 0)
        break;
      if (q >= pr->size)
        return 0;
      uint8_t info = pr->data[q++];
      uint8_t tp = info & 0x0fu;
      uint8_t sc = (info >> 4) & 0x07u;
      uint8_t ab = (info & 0x80u) != 0;
      if (tp == SWAT4_PROP_STRUCT) {
        int32_t sn = 0;
        if (swat4_ue2_read_compact_index(pr->data, pr->size, &q, &sn) != 0)
          return 0;
      }
      size_t sz = 0;
      switch (sc) {
      case 0: sz = 1u; break;
      case 1: sz = 2u; break;
      case 2: sz = 4u; break;
      case 3: sz = 12u; break;
      case 4: sz = 16u; break;
      case 5: if (q >= pr->size) return 0; sz = pr->data[q++]; break;
      case 6: if (q + 2u > pr->size) return 0; sz = rd16(pr->data + q); q += 2u; break;
      case 7: if (q + 4u > pr->size) return 0; sz = rd32(pr->data + q); q += 4u; break;
      }
      if (tp != SWAT4_PROP_BOOL && ab) {
        if (q >= pr->size) return 0;
        uint8_t a0 = pr->data[q++];
        if ((a0 & 0xc0u) == 0x80u) q += 1u;
        else if ((a0 & 0xc0u) == 0xc0u) q += 3u;
      }
      if (tp == SWAT4_PROP_BOOL) sz = 0;
      if (q > pr->size || sz > pr->size - q) return 0;
      if (ieq(nm, "Material") && tp == SWAT4_PROP_OBJECT && i < 32) {
        size_t x = q;
        int32_t r = 0;
        if (swat4_ue2_read_compact_index(pr->data, q + sz, &x, &r) == 0 && r != 0 &&
            swat4_ue2_resolve_material_name(pkg, r, up->mat_names[i],
                                            sizeof up->mat_names[i]) != 0) {
          const char *mn = swat4_ue2_obj_name(pkg, r);
          if (mn && !ieq(mn, "None"))
            copy_str(up->mat_names[i], sizeof up->mat_names[i], mn);
        }
      }
      q += sz;
    }
    if ((size_t)(i + 1) > up->n_mats && i < 32)
      up->n_mats = (size_t)(i + 1);
  }
  return 0;
}

int swat4_usx_load_mesh(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                        struct swat4_usx_mesh *out)
{
  if (!pkg || !out || exp_idx >= pkg->nexports)
    return -1;
  const char *cn = swat4_ue2_export_class(pkg, exp_idx);
  if (!cn || !ieq(cn, "StaticMesh"))
    return -1;
  memset(out, 0, sizeof *out);

  size_t pos = 0, end = 0;
  if (swat4_ue2_export_body(pkg, exp_idx, &pos, &end) != 0)
    return -1;
  struct usx_props up;
  memset(&up, 0, sizeof up);
  if (swat4_ue2_walk_props(pkg, &pos, end, usx_prop_cb, &up) != 0)
    return -1;

  const uint8_t *b = pkg->buf;
  if (end - pos < 41u + 12u)
    return -1;
  out->bmin = (struct swat3_vec3){ rdf32(b + pos), rdf32(b + pos + 4u), rdf32(b + pos + 8u) };
  out->bmax = (struct swat3_vec3){ rdf32(b + pos + 12u), rdf32(b + pos + 16u), rdf32(b + pos + 20u) };
  pos += 41u; /* UPrimitive FBox(25) + FSphere(16) */
  if (rd32(b + pos) != 3u)
    return -1;
  pos += 12u; /* Vengeance (3, 2, 1) */

  int32_t nsec = 0;
  if (swat4_ue2_read_compact_index(b, end, &pos, &nsec) != 0 ||
      nsec < 0 || nsec > 256 || end - pos < (size_t)nsec * 14u + 25u + 12u)
    return -1;

  if (nsec > 0) {
    out->sections = calloc((size_t)nsec, sizeof *out->sections);
    if (!out->sections)
      return -1;
    out->nsections = (size_t)nsec;
    for (int32_t s = 0; s < nsec; s++) {
      out->sections[s].first_index = rd16(b + pos + 4u);
      out->sections[s].min_vertex = rd16(b + pos + 6u);
      out->sections[s].max_vertex = rd16(b + pos + 8u);
      out->sections[s].num_faces = rd16(b + pos + 12u);
      if ((size_t)s < up.n_mats && up.mat_names[s][0] && !ieq(up.mat_names[s], "None"))
        copy_str(out->sections[s].material_name, sizeof out->sections[s].material_name,
                 up.mat_names[s]);
      else
        out->sections[s].material_name[0] = '\0';
      pos += 14u;
    }
  }

  pos += 25u + 12u; /* internal FBox(25) + VertexStream prefix (3, 0, 1) */
  int32_t nv = 0;
  if (swat4_ue2_read_compact_index(b, end, &pos, &nv) != 0 ||
      nv < 0 || nv > 200000 || end - pos < (size_t)nv * 24u + 4u) {
    swat4_usx_free_mesh(out);
    return -1;
  }

  out->nverts = (size_t)nv;
  if (nv > 0) {
    out->pos = calloc((size_t)nv, sizeof *out->pos);
    out->normal = calloc((size_t)nv, sizeof *out->normal);
    out->uv = calloc((size_t)nv, sizeof *out->uv);
    if (!out->pos || !out->normal || !out->uv) {
      swat4_usx_free_mesh(out);
      return -1;
    }
    for (int32_t i = 0; i < nv; i++) {
      const uint8_t *vp = b + pos + (size_t)i * 24u;
      out->pos[i] = (struct swat3_vec3){ rdf32(vp), rdf32(vp + 4u), rdf32(vp + 8u) };
      out->normal[i] = (struct swat3_vec3){ rdf32(vp + 12u), rdf32(vp + 16u), rdf32(vp + 20u) };
    }
  }
  pos += (size_t)nv * 24u + 4u; /* VertexStream Revision(4) */

  /* TangentStream */
  int32_t ntang = 0;
  if (swat4_ue2_read_compact_index(b, end, &pos, &ntang) != 0 ||
      ntang < 0 || ntang > 200000 || (size_t)ntang * 24u > end - pos) {
    swat4_usx_free_mesh(out);
    return -1;
  }
  pos += (size_t)ntang * 24u;

  /* ColorStream + AlphaStream */
  for (int cs = 0; cs < 2; cs++) {
    int32_t nc = 0;
    if (swat4_ue2_read_compact_index(b, end, &pos, &nc) != 0 ||
        nc < 0 || nc > 200000 || (size_t)nc * 4u + 4u > end - pos) {
      swat4_usx_free_mesh(out);
      return -1;
    }
    pos += (size_t)nc * 4u + 4u;
  }

  /* UVStreams */
  int32_t nsets = 0;
  if (swat4_ue2_read_compact_index(b, end, &pos, &nsets) != 0 || nsets < 0 || nsets > 16) {
    swat4_usx_free_mesh(out);
    return -1;
  }
  for (int32_t s = 0; s < nsets; s++) {
    int32_t nuvs = 0;
    if (swat4_ue2_read_compact_index(b, end, &pos, &nuvs) != 0 ||
        nuvs < 0 || nuvs > 200000 || (size_t)nuvs * 8u + 8u > end - pos) {
      swat4_usx_free_mesh(out);
      return -1;
    }
    if (s == 0 && out->uv && nuvs == nv) {
      for (int32_t i = 0; i < nuvs; i++) {
        out->uv[i].u = rdf32(b + pos + (size_t)i * 8u);
        out->uv[i].v = rdf32(b + pos + (size_t)i * 8u + 4u);
        if (!isfinite(out->uv[i].u)) out->uv[i].u = 0.0f;
        if (!isfinite(out->uv[i].v)) out->uv[i].v = 0.0f;
      }
    }
    pos += (size_t)nuvs * 8u + 8u;
  }

  /* FRawIndexBuffer */
  int32_t nidx = 0;
  if (swat4_ue2_read_compact_index(b, end, &pos, &nidx) != 0 ||
      nidx < 0 || nidx > 600000 || (size_t)nidx * 2u > end - pos) {
    swat4_usx_free_mesh(out);
    return -1;
  }
  out->nindices = (size_t)nidx;
  if (nidx > 0) {
    out->indices = malloc((size_t)nidx * sizeof *out->indices);
    if (!out->indices) {
      swat4_usx_free_mesh(out);
      return -1;
    }
    for (int32_t i = 0; i < nidx; i++)
      out->indices[i] = rd16(b + pos + (size_t)i * 2u);
  }
  return 0;
}

void swat4_usx_free_mesh(struct swat4_usx_mesh *m)
{
  if (!m)
    return;
  free(m->sections);
  free(m->pos);
  free(m->normal);
  free(m->uv);
  free(m->indices);
  memset(m, 0, sizeof *m);
}

/* ---- Growable Geometry + Entity Builders --------------------------------- */

struct geom_builder {
  struct swat3_scn_poly *polys;
  size_t npolys, cap_polys;
  struct swat3_plane *planes;
  size_t nplanes, cap_planes;
  struct swat3_vec3 *verts;
  size_t nverts, cap_verts;
  struct swat3_vec2 *uvs;
  uint32_t *indices;
  uint32_t *crgba;
  uint8_t *has_smi;
  size_t ncorners, cap_corners;
  struct swat3_prop_box *prop_boxes;
  uint32_t nprop_boxes, cap_prop_boxes;
};

static void geom_free(struct geom_builder *g)
{
  free(g->polys);
  free(g->planes);
  free(g->verts);
  free(g->uvs);
  free(g->indices);
  free(g->crgba);
  free(g->has_smi);
  free(g->prop_boxes);
  memset(g, 0, sizeof *g);
}

static int geom_add_vert(struct geom_builder *g, struct swat3_vec3 v, uint32_t *out_idx)
{
  if (g->nverts == g->cap_verts) {
    size_t nc = g->cap_verts ? g->cap_verts * 2u : 1024u;
    struct swat3_vec3 *nv = realloc(g->verts, nc * sizeof *nv);
    if (!nv)
      return -1;
    g->verts = nv;
    g->cap_verts = nc;
  }
  *out_idx = (uint32_t)g->nverts;
  g->verts[g->nverts++] = v;
  return 0;
}

static uint32_t shade_normal_rgba(struct swat3_vec3 n, uint8_t alpha)
{
  float dot = n.x * 0.48f + n.y * 0.75f + n.z * 0.45f;
  float k = 0.42f + 0.42f * (0.5f + 0.5f * dot) + (n.y > 0.0f ? 0.14f * n.y : 0.0f);
  if (k < 0.25f) k = 0.25f;
  if (k > 0.98f) k = 0.98f;
  uint8_t r = (uint8_t)(k * 235.0f);
  uint8_t g = (uint8_t)(k * 232.0f);
  uint8_t b = (uint8_t)(k * 226.0f);
  return ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | (uint32_t)alpha;
}

static int geom_add_poly_vcol(struct geom_builder *g, const struct swat3_vec3 *v,
                              const struct swat3_vec2 *uv, const uint32_t *vcol_rgba,
                              uint16_t nv, const char *tex, uint32_t cell_id,
                              uint8_t alpha, uint16_t flags)
{
  if (nv < 3 || g->npolys >= SWAT4_MAX_WORLD_POLYS)
    return 0;
  for (uint16_t k = 0; k < nv; k++) {
    if (!isfinite(v[k].x) || !isfinite(v[k].y) || !isfinite(v[k].z))
      return 0;
  }
  if (g->npolys == g->cap_polys) {
    size_t nc = g->cap_polys ? g->cap_polys * 2u : 1024u;
    struct swat3_scn_poly *np = realloc(g->polys, nc * sizeof *np);
    if (!np) return -1;
    g->polys = np;
    g->cap_polys = nc;
  }
  if (g->nplanes == g->cap_planes) {
    size_t nc = g->cap_planes ? g->cap_planes * 2u : 1024u;
    struct swat3_plane *npl = realloc(g->planes, nc * sizeof *npl);
    if (!npl) return -1;
    g->planes = npl;
    g->cap_planes = nc;
  }
  if (g->ncorners + nv > g->cap_corners) {
    size_t nc = g->cap_corners ? g->cap_corners * 2u : 4096u;
    while (nc < g->ncorners + nv) nc *= 2u;
    struct swat3_vec2 *nuv = realloc(g->uvs, nc * sizeof *nuv);
    if (!nuv) return -1;
    g->uvs = nuv;
    uint32_t *ni = realloc(g->indices, nc * sizeof *ni);
    if (!ni) return -1;
    g->indices = ni;
    uint32_t *nc_rgba = realloc(g->crgba, nc * sizeof *nc_rgba);
    if (!nc_rgba) return -1;
    g->crgba = nc_rgba;
    uint8_t *nsmi = realloc(g->has_smi, nc * sizeof *nsmi);
    if (!nsmi) return -1;
    g->has_smi = nsmi;
    g->cap_corners = nc;
  }

  struct swat3_vec3 n = { 0.0f, 0.0f, 0.0f };
  for (uint16_t k = 0; k < nv; k++) {
    struct swat3_vec3 a = v[k];
    struct swat3_vec3 b = v[(k + 1u) % nv];
    n.x += (a.y - b.y) * (a.z + b.z);
    n.y += (a.z - b.z) * (a.x + b.x);
    n.z += (a.x - b.x) * (a.y + b.y);
  }
  float len = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
  if (!isfinite(len) || len < 1e-5f)
    return 0;
  n.x /= len; n.y /= len; n.z /= len;

  uint32_t rgba = shade_normal_rgba(n, alpha);
  uint32_t first_c = (uint32_t)g->ncorners;
  uint32_t avg_r = 0, avg_g = 0, avg_b = 0;
  for (uint16_t k = 0; k < nv; k++) {
    uint32_t vi = 0;
    if (geom_add_vert(g, v[k], &vi) != 0)
      return -1;
    uint32_t ck = vcol_rgba ? ((vcol_rgba[k] & 0xffffff00u) | (uint32_t)alpha) : rgba;
    g->indices[g->ncorners] = vi;
    g->uvs[g->ncorners] = uv[k];
    g->crgba[g->ncorners] = ck;
    g->has_smi[g->ncorners] = vcol_rgba ? 1u : 0u;
    g->ncorners++;
    avg_r += (ck >> 24) & 0xffu;
    avg_g += (ck >> 16) & 0xffu;
    avg_b += (ck >> 8)  & 0xffu;
  }

  uint32_t pl_idx = (uint32_t)g->nplanes;
  g->planes[g->nplanes++] = (struct swat3_plane){
    n.x, n.y, n.z, n.x * v[0].x + n.y * v[0].y + n.z * v[0].z
  };

  struct swat3_scn_poly *p = &g->polys[g->npolys++];
  memset(p, 0, sizeof *p);
  copy_str(p->tex_name, sizeof p->tex_name, tex && *tex ? tex : "swat4_wall");
  p->flags = flags;
  p->alpha = alpha;
  p->tex_w = 128u;
  p->tex_h = 128u;
  p->first_corner = first_c;
  p->plane_idx = pl_idx;
  p->num_verts = nv;
  p->cell_id = cell_id;
  p->has_vcolor = 1u;
  p->vcolor_rgba[0] = (uint8_t)(avg_r / nv);
  p->vcolor_rgba[1] = (uint8_t)(avg_g / nv);
  p->vcolor_rgba[2] = (uint8_t)(avg_b / nv);
  p->vcolor_rgba[3] = alpha;
  return 0;
}

static int geom_add_poly(struct geom_builder *g, const struct swat3_vec3 *v,
                         const struct swat3_vec2 *uv, uint16_t nv,
                         const char *tex, uint32_t cell_id, uint8_t alpha)
{
  return geom_add_poly_vcol(g, v, uv, NULL, nv, tex, cell_id, alpha, 0u);
}

struct ent_kv_tmp { char *k; char *v; };
struct ent_tmp { int32_t model_idx; size_t first_kv, nkv; };
struct ent_builder {
  struct ent_tmp *ents;
  size_t nents, cap_ents;
  struct ent_kv_tmp *kvs;
  size_t nkvs, cap_kvs;
};

static void ent_builder_free(struct ent_builder *eb)
{
  for (size_t i = 0; i < eb->nkvs; i++) {
    free(eb->kvs[i].k);
    free(eb->kvs[i].v);
  }
  free(eb->kvs);
  free(eb->ents);
  memset(eb, 0, sizeof *eb);
}

static int ent_begin(struct ent_builder *eb, int32_t model_idx, size_t *out_idx)
{
  if (eb->nents == eb->cap_ents) {
    size_t nc = eb->cap_ents ? eb->cap_ents * 2u : 64u;
    struct ent_tmp *ne = realloc(eb->ents, nc * sizeof *ne);
    if (!ne) return -1;
    eb->ents = ne;
    eb->cap_ents = nc;
  }
  *out_idx = eb->nents++;
  eb->ents[*out_idx] = (struct ent_tmp){ model_idx, eb->nkvs, 0 };
  return 0;
}

static int ent_kv(struct ent_builder *eb, size_t eidx, const char *k, const char *v)
{
  if (eb->nkvs == eb->cap_kvs) {
    size_t nc = eb->cap_kvs ? eb->cap_kvs * 2u : 256u;
    struct ent_kv_tmp *nk = realloc(eb->kvs, nc * sizeof *nk);
    if (!nk) return -1;
    eb->kvs = nk;
    eb->cap_kvs = nc;
  }
  size_t kl = strlen(k), vl = strlen(v);
  char *kd = malloc(kl + 1u);
  char *vd = malloc(vl + 1u);
  if (!kd || !vd) { free(kd); free(vd); return -1; }
  memcpy(kd, k, kl + 1u);
  memcpy(vd, v, vl + 1u);
  eb->kvs[eb->nkvs++] = (struct ent_kv_tmp){ kd, vd };
  eb->ents[eidx].nkv++;
  return 0;
}

static int emit_mp_start(struct ent_builder *eb,
                         const struct swat4_s4m_entrypoint *ep, const char *team)
{
  size_t e;
  char org[64], ang[32];
  snprintf(org, sizeof org, "%.9g %.9g %.9g",
           (double)ep->pos.x, (double)ep->pos.y, (double)ep->pos.z);
  snprintf(ang, sizeof ang, "%.2f", (double)(ep->yaw_rad * (180.0f / SWAT4_PI)));
  if (ent_begin(eb, 0, &e) != 0 ||
      ent_kv(eb, e, "classname", team ? "mp_team_start" : "swt_start") != 0 ||
      ent_kv(eb, e, "origin", org) != 0 ||
      ent_kv(eb, e, "angle", ang) != 0)
    return -1;
  return team ? ent_kv(eb, e, "team", team) : ent_kv(eb, e, "port", "1");
}

static int ent_finalize(const struct ent_builder *eb, struct swat3_scn *scn)
{
  if (eb->nents == 0)
    return 0;
  size_t text_bytes = 0;
  for (size_t i = 0; i < eb->nkvs; i++)
    text_bytes += strlen(eb->kvs[i].k) + 1u + strlen(eb->kvs[i].v) + 1u;
  size_t esize = eb->nents * sizeof *scn->entities;
  size_t psize = eb->nkvs * sizeof *scn->entity_kv;
  scn->entities = malloc(esize);
  if (!scn->entities)
    return -1;
  char *text = NULL;
  if (psize) {
    scn->entity_kv = malloc(psize + text_bytes);
    if (!scn->entity_kv)
      return -1;
    text = (char *)scn->entity_kv + psize;
  }
  size_t tpos = 0;
  for (size_t i = 0; i < eb->nents; i++) {
    scn->entities[i].model_idx = eb->ents[i].model_idx;
    scn->entities[i].nkv = (uint32_t)eb->ents[i].nkv;
    scn->entities[i].kv = eb->ents[i].nkv ? &scn->entity_kv[eb->ents[i].first_kv] : NULL;
    for (size_t k = 0; k < eb->ents[i].nkv; k++) {
      const struct ent_kv_tmp *src = &eb->kvs[eb->ents[i].first_kv + k];
      size_t kl = strlen(src->k), vl = strlen(src->v);
      char *ko = text + tpos;
      memcpy(ko, src->k, kl + 1u);
      tpos += kl + 1u;
      char *vo = text + tpos;
      memcpy(vo, src->v, vl + 1u);
      tpos += vl + 1u;
      scn->entity_kv[eb->ents[i].first_kv + k] = (struct swat3_scn_kv){
        .key = ko, .val = vo,
        .key_len = (uint16_t)kl, .val_len = (uint16_t)vl
      };
    }
  }
  scn->nentities = (uint32_t)eb->nents;
  scn->entity_bytes = esize + psize + text_bytes;
  return 0;
}

/* ---- World Model BSP Parser ---------------------------------------------- */

struct bsp_node_rec {
  uint16_t surf;
  uint32_t vert_pool;
  uint8_t zone0, zone1, num_verts;
  float pnorm[3];
};

struct bsp_surf_rec {
  uint32_t poly_flags;
  uint32_t p_base, v_n, v_u, v_v;
  int32_t mat_ref;
  float inv_u, inv_v;
  char mat_name[80];
};

struct utx_dim_cache {
  const char *root;
  struct {
    char name[64];
    struct swat4_ue2_pkg pkg;
    int failed;
  } pkgs[48];
  size_t npkgs;
  struct {
    char mat[80];
    uint32_t w, h;
  } mats[512];
  size_t nmats;
};

static void utx_dim_cache_free(struct utx_dim_cache *uc)
{
  for (size_t i = 0; i < uc->npkgs; i++)
    if (!uc->pkgs[i].failed) swat4_ue2_close(&uc->pkgs[i].pkg);
  memset(uc, 0, sizeof *uc);
}

static void utx_dim_lookup(struct utx_dim_cache *uc, const struct swat4_ue2_pkg *map_pkg,
                           int32_t mat_ref, const char *mat_name,
                           uint32_t *out_w, uint32_t *out_h)
{
  *out_w = 256u;
  *out_h = 256u;
  if (!uc || !uc->root || !*uc->root || !mat_name || !*mat_name)
    return;
  for (size_t i = 0; i < uc->nmats; i++) {
    if (ieq(uc->mats[i].mat, mat_name)) {
      *out_w = uc->mats[i].w;
      *out_h = uc->mats[i].h;
      return;
    }
  }
  uint32_t w = 256u, h = 256u;
  if (mat_ref > 0 && map_pkg &&
      swat4_ue2_get_material_size(uc->root, map_pkg, mat_ref, &w, &h) == 0) {
    /* Resolved directly from map package */
  } else {
    const char *rp = (mat_ref < 0 && map_pkg) ? swat4_ue2_obj_package(map_pkg, mat_ref) : NULL;
    const char *on = (mat_ref < 0 && map_pkg) ? swat4_ue2_obj_name(map_pkg, mat_ref) : NULL;
    char pkg_buf[64], obj_buf[64];
    if (!rp || !on) {
      const char *dot = strchr(mat_name, '.');
      if (dot && dot > mat_name && dot[1]) {
        size_t pl = (size_t)(dot - mat_name);
        if (pl >= sizeof pkg_buf) pl = sizeof pkg_buf - 1u;
        memcpy(pkg_buf, mat_name, pl);
        pkg_buf[pl] = '\0';
        copy_str(obj_buf, sizeof obj_buf, dot + 1);
        rp = pkg_buf;
        on = obj_buf;
      }
    }
    if (rp && *rp && on && *on) {
      const struct swat4_ue2_pkg *up = NULL;
      for (size_t i = 0; i < uc->npkgs; i++) {
        if (ieq(uc->pkgs[i].name, rp)) {
          up = uc->pkgs[i].failed ? NULL : &uc->pkgs[i].pkg;
          break;
        }
      }
      if (!up && uc->npkgs < 48u) {
        size_t slot = uc->npkgs++;
        copy_str(uc->pkgs[slot].name, sizeof uc->pkgs[slot].name, rp);
        if (swat4_ue2_open_named(uc->root, rp, ".utx", &uc->pkgs[slot].pkg) != 0)
          uc->pkgs[slot].failed = 1;
        else
          up = &uc->pkgs[slot].pkg;
      }
      size_t ei = 0;
      if (up && swat4_ue2_find_export(up, on, NULL, &ei) == 0)
        (void)swat4_ue2_get_material_size(uc->root, up, (int32_t)(ei + 1u), &w, &h);
    }
  }
  if (uc->nmats < 512u) {
    copy_str(uc->mats[uc->nmats].mat, sizeof uc->mats[uc->nmats].mat, mat_name);
    uc->mats[uc->nmats].w = w;
    uc->mats[uc->nmats].h = h;
    uc->nmats++;
  }
  *out_w = w;
  *out_h = h;
}

struct s4_cell_bounds {
  struct swat3_vec3 cell_bmin[SWAT4_SA_MAX_CELLS];
  struct swat3_vec3 cell_bmax[SWAT4_SA_MAX_CELLS];
  uint8_t cell_has_bounds[SWAT4_SA_MAX_CELLS];
};

static void expand_bounds(struct swat3_vec3 *min, struct swat3_vec3 *max,
                          struct swat3_vec3 p)
{
  if (p.x < min->x) min->x = p.x;
  if (p.y < min->y) min->y = p.y;
  if (p.z < min->z) min->z = p.z;
  if (p.x > max->x) max->x = p.x;
  if (p.y > max->y) max->y = p.y;
  if (p.z > max->z) max->z = p.z;
}

static int load_world_bsp(const char *install_root,
                          const struct swat4_ue2_pkg *pkg, size_t model_idx,
                          struct geom_builder *gb,
                          struct swat3_scn_portal **out_portals,
                          size_t *out_nportals,
                          struct swat3_vec3 zone_centers[SWAT4_SA_MAX_CELLS],
                          uint32_t zone_counts[SWAT4_SA_MAX_CELLS],
                          uint32_t *out_ncells, struct s4_cell_bounds *bounds)
{
  size_t mp = 0, me = 0;
  if (swat4_ue2_export_body(pkg, model_idx, &mp, &me) != 0 ||
      swat4_ue2_walk_props(pkg, &mp, me, NULL, NULL) != 0)
    return -1;
  const uint8_t *b = pkg->buf;
  if (me - mp < 41u + 12u)
    return -1;
  mp += 41u + 12u;

  int32_t nvec = 0, npts = 0, nnodes = 0, nsurfs = 0, nverts = 0;
  if (swat4_ue2_read_compact_index(b, me, &mp, &nvec) != 0 ||
      nvec < 0 || nvec > 500000 || (size_t)nvec * 12u > me - mp)
    return -1;
  struct swat3_vec3 *vecs = nvec ? malloc((size_t)nvec * sizeof *vecs) : NULL;
  if (nvec && !vecs) return -1;
  for (int32_t i = 0; i < nvec; i++) {
    const uint8_t *vp = b + mp + (size_t)i * 12u;
    vecs[i] = (struct swat3_vec3){ rdf32(vp), rdf32(vp + 4u), rdf32(vp + 8u) };
  }
  mp += (size_t)nvec * 12u;

  if (swat4_ue2_read_compact_index(b, me, &mp, &npts) != 0 ||
      npts < 0 || npts > 500000 || (size_t)npts * 12u > me - mp) {
    free(vecs); return -1;
  }
  struct swat3_vec3 *pts = npts ? malloc((size_t)npts * sizeof *pts) : NULL;
  if (npts && !pts) { free(vecs); return -1; }
  for (int32_t i = 0; i < npts; i++) {
    const uint8_t *pp = b + mp + (size_t)i * 12u;
    pts[i] = (struct swat3_vec3){ rdf32(pp), rdf32(pp + 4u), rdf32(pp + 8u) };
  }
  mp += (size_t)npts * 12u;

  if (swat4_ue2_read_compact_index(b, me, &mp, &nnodes) != 0 ||
      nnodes < 0 || nnodes > 500000) {
    free(vecs); free(pts); return -1;
  }
  struct bsp_node_rec *nodes = nnodes ? calloc((size_t)nnodes, sizeof *nodes) : NULL;
  if (nnodes && !nodes) { free(vecs); free(pts); return -1; }
  for (int32_t i = 0; i < nnodes; i++) {
    if (me - mp < 37u || rd32(b + mp) != 3u || rd32(b + mp + 4u) != 2u || rd32(b + mp + 8u) != 2u) {
      free(nodes); free(vecs); free(pts); return -1;
    }
    nodes[i].pnorm[0] = rdf32(b + mp + 12u);
    nodes[i].pnorm[1] = rdf32(b + mp + 16u);
    nodes[i].pnorm[2] = rdf32(b + mp + 20u);
    mp += 37u;
    int32_t vp = 0, sf = 0, dummy = 0;
    if (swat4_ue2_read_compact_index(b, me, &mp, &vp) != 0 ||
        swat4_ue2_read_compact_index(b, me, &mp, &sf) != 0) {
      free(nodes); free(vecs); free(pts); return -1;
    }
    for (int k = 0; k < 5; k++) {
      if (swat4_ue2_read_compact_index(b, me, &mp, &dummy) != 0) {
        free(nodes); free(vecs); free(pts); return -1;
      }
    }
    if (me - mp < 56u) {
      free(nodes); free(vecs); free(pts); return -1;
    }
    nodes[i].vert_pool = (vp >= 0) ? (uint32_t)vp : UINT32_MAX;
    nodes[i].surf = (sf >= 0) ? (uint16_t)sf : UINT16_MAX;
    nodes[i].zone0 = b[mp + 32u];
    nodes[i].zone1 = b[mp + 33u];
    nodes[i].num_verts = b[mp + 34u];
    mp += 56u;
  }

  if (swat4_ue2_read_compact_index(b, me, &mp, &nsurfs) != 0 ||
      nsurfs < 0 || nsurfs > 200000) {
    free(nodes); free(vecs); free(pts); return -1;
  }
  struct bsp_surf_rec *surfs = nsurfs ? calloc((size_t)nsurfs, sizeof *surfs) : NULL;
  if (nsurfs && !surfs) { free(nodes); free(vecs); free(pts); return -1; }
  for (int32_t i = 0; i < nsurfs; i++) {
    if (me - mp < 12u || rd32(b + mp) != 3u || rd32(b + mp + 4u) != 1u || rd32(b + mp + 8u) != 1u) {
      free(surfs); free(nodes); free(vecs); free(pts); return -1;
    }
    mp += 12u;
    int32_t mat = 0, pb = 0, vn = 0, vu = 0, vv = 0, ibp = 0, act = 0;
    if (swat4_ue2_read_compact_index(b, me, &mp, &mat) != 0 || me - mp < 4u) {
      free(surfs); free(nodes); free(vecs); free(pts); return -1;
    }
    surfs[i].poly_flags = rd32(b + mp);
    mp += 4u;
    if (swat4_ue2_read_compact_index(b, me, &mp, &pb) != 0 ||
        swat4_ue2_read_compact_index(b, me, &mp, &vn) != 0 ||
        swat4_ue2_read_compact_index(b, me, &mp, &vu) != 0 ||
        swat4_ue2_read_compact_index(b, me, &mp, &vv) != 0 ||
        swat4_ue2_read_compact_index(b, me, &mp, &ibp) != 0 ||
        swat4_ue2_read_compact_index(b, me, &mp, &act) != 0 ||
        me - mp < 20u) {
      free(surfs); free(nodes); free(vecs); free(pts); return -1;
    }
    surfs[i].p_base = (pb >= 0) ? (uint32_t)pb : UINT32_MAX;
    surfs[i].v_n = (vn >= 0) ? (uint32_t)vn : UINT32_MAX;
    surfs[i].v_u = (vu >= 0) ? (uint32_t)vu : UINT32_MAX;
    surfs[i].v_v = (vv >= 0) ? (uint32_t)vv : UINT32_MAX;
    surfs[i].mat_ref = mat;
    surfs[i].inv_u = 1.0f / 256.0f;
    surfs[i].inv_v = 1.0f / 256.0f;
    if (swat4_ue2_resolve_material_name(pkg, mat, surfs[i].mat_name,
                                        sizeof surfs[i].mat_name) != 0) {
      const char *mname = swat4_ue2_obj_name(pkg, mat);
      copy_str(surfs[i].mat_name, sizeof surfs[i].mat_name, mname ? mname : "swat4_wall");
    }
    mp += 20u;
  }

  {
    struct utx_dim_cache *uc = calloc(1, sizeof *uc);
    if (uc) {
      uc->root = install_root;
      for (int32_t i = 0; i < nsurfs; i++) {
        uint32_t mw = 256u, mh = 256u;
        utx_dim_lookup(uc, pkg, surfs[i].mat_ref, surfs[i].mat_name, &mw, &mh);
        surfs[i].inv_u = 1.0f / (float)mw;
        surfs[i].inv_v = 1.0f / (float)mh;
      }
      utx_dim_cache_free(uc);
      free(uc);
    }
  }

  if (swat4_ue2_read_compact_index(b, me, &mp, &nverts) != 0 ||
      nverts < 0 || nverts > 1000000) {
    free(surfs); free(nodes); free(vecs); free(pts); return -1;
  }
  uint32_t *vert_pts = nverts ? malloc((size_t)nverts * sizeof *vert_pts) : NULL;
  if (nverts && !vert_pts) {
    free(surfs); free(nodes); free(vecs); free(pts); return -1;
  }
  for (int32_t i = 0; i < nverts; i++) {
    int32_t pv = 0, isd = 0;
    if (swat4_ue2_read_compact_index(b, me, &mp, &pv) != 0 ||
        swat4_ue2_read_compact_index(b, me, &mp, &isd) != 0) {
      free(vert_pts); free(surfs); free(nodes); free(vecs); free(pts); return -1;
    }
    vert_pts[i] = (pv >= 0 && pv < npts) ? (uint32_t)pv : 0u;
  }

  /* Compact active zones into [0 .. SWAT4_SA_MAX_CELLS-1]. */
  int16_t zmap[256];
  for (int i = 0; i < 256; i++) zmap[i] = -1;
  uint32_t ncells = 0;
  for (int32_t i = 0; i < nnodes; i++) {
    uint8_t z = nodes[i].zone1 ? nodes[i].zone1 : nodes[i].zone0;
    if (zmap[z] < 0 && ncells < SWAT4_SA_MAX_CELLS)
      zmap[z] = (int16_t)ncells++;
  }
  if (ncells == 0) {
    zmap[0] = 0;
    ncells = 1;
  }
  memset(zone_centers, 0, sizeof(struct swat3_vec3) * SWAT4_SA_MAX_CELLS);
  memset(zone_counts, 0, sizeof(uint32_t) * SWAT4_SA_MAX_CELLS);
  memset(bounds->cell_has_bounds, 0, sizeof bounds->cell_has_bounds);

  struct swat3_scn_portal *portals = calloc(SWAT4_SA_MAX_PORTALS, sizeof *portals);
  size_t nportals = 0;
  if (!portals) {
    free(vert_pts); free(surfs); free(nodes); free(vecs); free(pts); return -1;
  }

  struct swat3_vec3 poly_v[64];
  struct swat3_vec2 poly_uv[64];
  for (int32_t i = 0; i < nnodes; i++) {
    const struct bsp_node_rec *nd = &nodes[i];
    if (npts == 0 || nd->num_verts < 3u || nd->num_verts > 64u ||
        nd->surf >= (uint16_t)nsurfs || nd->vert_pool == UINT32_MAX ||
        nd->vert_pool + nd->num_verts > (uint32_t)nverts)
      continue;
    const struct bsp_surf_rec *sf = &surfs[nd->surf];
    uint8_t zfront = nd->zone1 ? nd->zone1 : nd->zone0;
    int16_t cid = zmap[zfront];
    uint32_t cell_id = (cid >= 0) ? (uint32_t)cid : 0u;
    int invisible = (sf->poly_flags & 0x00000001u) != 0u; /* PF_Invisible */

    struct swat3_vec3 base = (sf->p_base < (uint32_t)npts) ? pts[sf->p_base] : (struct swat3_vec3){0,0,0};
    struct swat3_vec3 vu = (sf->v_u < (uint32_t)nvec) ? vecs[sf->v_u] : (struct swat3_vec3){1,0,0};
    struct swat3_vec3 vv = (sf->v_v < (uint32_t)nvec) ? vecs[sf->v_v] : (struct swat3_vec3){0,1,0};

    /* UE2 +Y (Right) maps to SWAT 3 -Z (Right), preserving winding and normals. */
    struct swat3_vec3 pmin = { 1e30f, 1e30f, 1e30f }, pmax = { -1e30f, -1e30f, -1e30f };
    for (uint8_t k = 0; k < nd->num_verts; k++) {
      struct swat3_vec3 up = pts[vert_pts[nd->vert_pool + k]];
      struct swat3_vec3 sp = ue2_to_s3_pos(up.x, up.y, up.z);
      poly_v[k] = sp;
      float dx = up.x - base.x, dy = up.y - base.y, dz = up.z - base.z;
      poly_uv[k].u = (dx * vu.x + dy * vu.y + dz * vu.z) * sf->inv_u;
      poly_uv[k].v = (dx * vv.x + dy * vv.y + dz * vv.z) * sf->inv_v;
      if (!isfinite(poly_uv[k].u)) poly_uv[k].u = 0.0f;
      if (!isfinite(poly_uv[k].v)) poly_uv[k].v = 0.0f;
      expand_bounds(&pmin, &pmax, sp);
      if (!invisible && cid >= 0 && isfinite(sp.x) && isfinite(sp.y) && isfinite(sp.z)) {
        if (!bounds->cell_has_bounds[cell_id]) {
          bounds->cell_bmin[cell_id] = bounds->cell_bmax[cell_id] = sp;
          bounds->cell_has_bounds[cell_id] = 1u;
        } else {
          expand_bounds(&bounds->cell_bmin[cell_id], &bounds->cell_bmax[cell_id], sp);
        }
      }
      zone_centers[cell_id].x += sp.x;
      zone_centers[cell_id].y += sp.y;
      zone_centers[cell_id].z += sp.z;
      zone_counts[cell_id]++;
    }

    int is_portal = (sf->poly_flags & 0x04000000u) != 0u;
    if (is_portal && nd->zone0 != nd->zone1) {
      int16_t z0 = zmap[nd->zone0], z1 = zmap[nd->zone1];
      if (z0 >= 0 && z1 >= 0 && z0 != z1 && nportals < SWAT4_SA_MAX_PORTALS) {
        uint16_t ca = (uint16_t)(z0 < z1 ? z0 : z1);
        uint16_t cb = (uint16_t)(z0 < z1 ? z1 : z0);
        int dup = 0;
        for (size_t pi = 0; pi < nportals; pi++) {
          if (portals[pi].cell_a == ca && portals[pi].cell_b == cb) {
            dup = 1;
            break;
          }
        }
        if (!dup) {
          struct swat3_scn_portal *pr = &portals[nportals++];
          pr->cell_a = ca;
          pr->cell_b = cb;
          struct swat3_vec3 nrm = {
            nd->pnorm[0], nd->pnorm[2], -nd->pnorm[1]
          };
          float nl = sqrtf(nrm.x * nrm.x + nrm.y * nrm.y + nrm.z * nrm.z);
          if (nl > 1e-5f) { nrm.x /= nl; nrm.y /= nl; nrm.z /= nl; }
          else nrm = (struct swat3_vec3){ 0.0f, 0.0f, 1.0f };
          pr->normal = nrm;
          pr->bmin = pmin;
          pr->bmax = pmax;
          if (nd->num_verts == 4u) {
            for (int k = 0; k < 4; k++) pr->aperture[k] = poly_v[k];
            pr->has_aperture = 1u;
          }
        }
      }
      continue;
    }

    if (invisible)
      continue;

    uint8_t alpha = (sf->poly_flags & 0x00000004u) ? 180u : 255u;
    if (geom_add_poly(gb, poly_v, poly_uv, nd->num_verts, sf->mat_name, cell_id, alpha) != 0) {
      free(portals); free(vert_pts); free(surfs); free(nodes); free(vecs); free(pts);
      return -1;
    }
  }

  for (uint32_t c = 0; c < ncells; c++) {
    if (zone_counts[c] > 0) {
      zone_centers[c].x /= (float)zone_counts[c];
      zone_centers[c].y /= (float)zone_counts[c];
      zone_centers[c].z /= (float)zone_counts[c];
    }
  }

  *out_portals = portals;
  *out_nportals = nportals;
  *out_ncells = ncells;
  free(vert_pts); free(surfs); free(nodes); free(vecs); free(pts);
  return 0;
}

/* ---- Actor Property Collectors ------------------------------------------- */

struct actor_props {
  uint8_t has_loc, has_rot, has_scale3d, has_hinge_l, has_hinge_r, has_knob_l;
  uint8_t bad_loc;
  uint8_t is_locked, initially_open, is_exit, b_hidden;
  uint8_t entry_type, cluster_team;
  uint8_t want_tags;
  uint8_t has_tag;
  uint8_t alloc_failed;
  uint8_t has_collide_actors, b_collide_actors, has_block_actors, b_block_actors;
  uint8_t has_light_bright, has_light_rad, has_light_hue, has_light_sat;
  uint8_t has_light_cone, light_cone, light_type, light_effect;
  uint8_t has_amb_vec, has_amb_bright, use_flashlight, b_corona;
  uint8_t light_hue, light_sat, amb_bright, amb_hue, amb_sat;
  float loc[3], scale3d[3], draw_scale;
  float hinge_l[3], hinge_r[3], knob_l[3];
  float light_bright, light_rad, amb_vec[3];
  float expl_damage, expl_radius;
  uint8_t has_expl_damage, has_expl_radius;
  int32_t rot[3];
  int32_t sm_ref;
  int32_t smi_ref;
  int32_t single_leaf_ref;
  char room_name[48], left_room[48], right_room[48], group_name[64], label[48];
  const char *tag;
  const char *event_name;
  char *owned_tag;
  char *owned_event;
  char skins[8][80];
  size_t nskins;
};

static void actor_props_free(struct actor_props *ap)
{
  free(ap->owned_tag);
  free(ap->owned_event);
}

static char *ue2_utf16le_to_utf8(const uint8_t *data, size_t count,
                                uint8_t *alloc_failed, uint8_t *out_valid)
{
  if (count == 1u) {
    *out_valid = 1u;
    return NULL;
  }
  if (count > SIZE_MAX / 3u) {
    *alloc_failed = 1u;
    return NULL;
  }
  char *str = malloc(count * 3u);
  if (!str) {
    *alloc_failed = 1u;
    return NULL;
  }
  unsigned char *out = (unsigned char *)str;
  for (size_t i = 0; i < count - 1u; i++) {
    uint32_t cp = rd16(data + i * 2u);
    if (cp >= 0xd800u && cp <= 0xdbffu) {
      uint32_t low = rd16(data + ++i * 2u);
      if (low < 0xdc00u || low > 0xdfffu)
        goto invalid;
      cp = 0x10000u + ((cp - 0xd800u) << 10) + (low - 0xdc00u);
    } else if (cp == 0u || (cp >= 0xdc00u && cp <= 0xdfffu)) {
      goto invalid;
    }

    if (cp < 0x80u) {
      *out++ = (unsigned char)cp;
    } else if (cp < 0x800u) {
      *out++ = (unsigned char)(0xc0u | (cp >> 6));
      *out++ = (unsigned char)(0x80u | (cp & 0x3fu));
    } else if (cp < 0x10000u) {
      *out++ = (unsigned char)(0xe0u | (cp >> 12));
      *out++ = (unsigned char)(0x80u | ((cp >> 6) & 0x3fu));
      *out++ = (unsigned char)(0x80u | (cp & 0x3fu));
    } else {
      *out++ = (unsigned char)(0xf0u | (cp >> 18));
      *out++ = (unsigned char)(0x80u | ((cp >> 12) & 0x3fu));
      *out++ = (unsigned char)(0x80u | ((cp >> 6) & 0x3fu));
      *out++ = (unsigned char)(0x80u | (cp & 0x3fu));
    }
  }
  *out = 0;
  *out_valid = 1u;
  if (!ieq(str, "None"))
    return str;

invalid:
  free(str);
  return NULL;
}

static const char *ue2_prop_name_or_str(const struct swat4_ue2_pkg *pkg,
                                       const struct swat4_ue2_prop *pr,
                                       char **owned, uint8_t *alloc_failed,
                                       uint8_t *out_valid)
{
  free(*owned);
  *owned = NULL;
  *out_valid = 0u;
  const char *name = NULL;
  if (pr->type == SWAT4_PROP_NAME) {
    size_t p = 0;
    int32_t r = 0;
    if (pr->data && pr->size > 0 &&
        swat4_ue2_read_compact_index(pr->data, pr->size, &p, &r) == 0 &&
        p == pr->size)
      name = swat4_ue2_name(pkg, r);
  } else if (pr->type == SWAT4_PROP_STR && pr->data && pr->size > 0) {
    size_t p = 0;
    int32_t sl = 0;
    if (swat4_ue2_read_compact_index(pr->data, pr->size, &p, &sl) != 0)
      return NULL;
    if (sl == 0 && p == pr->size) {
      name = "";
    } else if (sl > 0 && (size_t)sl == pr->size - p &&
        pr->data[p + (size_t)sl - 1u] == '\0') {
      if (memchr(pr->data + p, '\0', (size_t)sl - 1u) != NULL)
        return NULL;
      name = (const char *)(pr->data + p);
    } else if (sl < 0) {
      int64_t count = -(int64_t)sl;
      if ((uint64_t)count * 2u == pr->size - p &&
          rd16(pr->data + p + ((size_t)count - 1u) * 2u) == 0u) {
        for (size_t i = 0; i < (size_t)count - 1u; i++) {
          if (rd16(pr->data + p + i * 2u) == 0u)
            return NULL;
        }
        *owned = ue2_utf16le_to_utf8(pr->data + p, (size_t)count, alloc_failed,
                                    out_valid);
        return *owned;
      }
    }
  }
  if (!name)
    return NULL;
  *out_valid = 1u;
  if (!*name || ieq(name, "None"))
    return NULL;

  const unsigned char *bytes = (const unsigned char *)name;
  size_t len = 0;
  size_t high = 0;
  for (; bytes[len]; len++) {
    if (bytes[len] >= 0x80u)
      high++;
  }
  if (!high)
    return name;

  static const uint16_t cp1252[32] = {
    0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
    0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
    0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
    0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178
  };
  if (len > (SIZE_MAX - 1u) / 3u || !(*owned = malloc(3u * len + 1u))) {
    *alloc_failed = 1u;
    return NULL;
  }
  unsigned char *out = (unsigned char *)*owned;
  for (size_t i = 0; i < len; i++) {
    unsigned int cp = bytes[i];
    if (cp >= 0x80u && cp <= 0x9fu)
      cp = cp1252[cp - 0x80u];
    if (cp < 0x80u) {
      *out++ = (unsigned char)cp;
    } else if (cp < 0x800u) {
      *out++ = (unsigned char)(0xc0u | (cp >> 6));
      *out++ = (unsigned char)(0x80u | (cp & 0x3fu));
    } else {
      *out++ = (unsigned char)(0xe0u | (cp >> 12));
      *out++ = (unsigned char)(0x80u | ((cp >> 6) & 0x3fu));
      *out++ = (unsigned char)(0x80u | (cp & 0x3fu));
    }
  }
  *out = 0;
  return *owned;
}

static int actor_prop_cb(const struct swat4_ue2_pkg *pkg,
                         const struct swat4_ue2_prop *pr, void *ctx)
{
  struct actor_props *ap = ctx;
  if (ieq(pr->name, "Location")) {
    if (swat4_ue2_prop_vec3(pr, ap->loc) == 0) {
      ap->has_loc = 1u;
      ap->bad_loc = 0u;
    } else {
      ap->bad_loc = 1u;
    }
  } else if (ieq(pr->name, "Rotation") && swat4_ue2_prop_rotator(pr, ap->rot) == 0) {
    ap->has_rot = 1u;
  } else if (ieq(pr->name, "EntryType")) {
    (void)swat4_ue2_prop_u8(pr, &ap->entry_type);
  } else if (ieq(pr->name, "ClusterTeam") && pr->type == SWAT4_PROP_BYTE) {
    (void)swat4_ue2_prop_u8(pr, &ap->cluster_team);
  } else if (ieq(pr->name, "DrawScale")) {
    (void)swat4_ue2_prop_f32(pr, &ap->draw_scale);
  } else if (ieq(pr->name, "DrawScale3D") && swat4_ue2_prop_vec3(pr, ap->scale3d) == 0) {
    ap->has_scale3d = 1u;
  } else if (ieq(pr->name, "StaticMesh") && pr->type == SWAT4_PROP_OBJECT) {
    (void)swat4_ue2_prop_compact_ref(pr, &ap->sm_ref);
  } else if (ieq(pr->name, "OneOfDoubleDoorsSM") && pr->type == SWAT4_PROP_OBJECT) {
    (void)swat4_ue2_prop_compact_ref(pr, &ap->single_leaf_ref);
  } else if (ieq(pr->name, "StaticMeshInstance") && pr->type == SWAT4_PROP_OBJECT) {
    (void)swat4_ue2_prop_compact_ref(pr, &ap->smi_ref);
  } else if (ieq(pr->name, "ExplosionDamage") ||
             (ap->has_expl_damage < 2u && ieq(pr->name, "Damage"))) {
    int32_t value;
    float v;
    const uint8_t priority = ieq(pr->name, "ExplosionDamage") ? 2u : 1u;
    if (swat4_ue2_prop_f32(pr, &v) != 0) {
      v = swat4_ue2_prop_i32(pr, &value) == 0 ? (float)value : -1.0f;
    }
    if (isfinite(v) && v >= 0.0f) {
      ap->expl_damage = v;
      ap->has_expl_damage = priority;
    }
  } else if (ieq(pr->name, "ExplosionRadius") ||
             (ap->has_expl_radius < 2u && ieq(pr->name, "DamageRadius"))) {
    int32_t value;
    float v;
    const uint8_t priority = ieq(pr->name, "ExplosionRadius") ? 2u : 1u;
    if (swat4_ue2_prop_f32(pr, &v) != 0) {
      v = swat4_ue2_prop_i32(pr, &value) == 0 ? (float)value : -1.0f;
    }
    if (isfinite(v) && v >= 0.0f) {
      ap->expl_radius = v;
      ap->has_expl_radius = priority;
    }
  } else if (ieq(pr->name, "LightBrightness")) {
    if (swat4_ue2_prop_f32(pr, &ap->light_bright) == 0) {
      ap->has_light_bright = 1u;
    } else {
      uint8_t b = 0;
      if (swat4_ue2_prop_u8(pr, &b) == 0) {
        ap->light_bright = (float)b;
        ap->has_light_bright = 1u;
      }
    }
  } else if (ieq(pr->name, "LightRadius")) {
    if (swat4_ue2_prop_f32(pr, &ap->light_rad) == 0) {
      ap->has_light_rad = 1u;
    } else {
      uint8_t b = 0;
      if (swat4_ue2_prop_u8(pr, &b) == 0) {
        ap->light_rad = (float)b;
        ap->has_light_rad = 1u;
      }
    }
  } else if (ieq(pr->name, "LightHue")) {
    if (swat4_ue2_prop_u8(pr, &ap->light_hue) == 0)
      ap->has_light_hue = 1u;
  } else if (ieq(pr->name, "LightSaturation")) {
    if (swat4_ue2_prop_u8(pr, &ap->light_sat) == 0)
      ap->has_light_sat = 1u;
  } else if (ieq(pr->name, "LightCone")) {
    if (swat4_ue2_prop_u8(pr, &ap->light_cone) == 0)
      ap->has_light_cone = 1u;
  } else if (ieq(pr->name, "LightType")) {
    uint8_t b = 1u;
    int32_t r = 0;
    if (swat4_ue2_prop_u8(pr, &b) == 0) {
      ap->light_type = b;
    } else if (swat4_ue2_prop_compact_ref(pr, &r) == 0) {
      const char *nm = swat4_ue2_name(pkg, r);
      if (nm && ieq(nm, "LT_None"))
        ap->light_type = 0u;
    }
  } else if (ieq(pr->name, "LightEffect")) {
    uint8_t b = 0u;
    int32_t r = 0;
    if (swat4_ue2_prop_u8(pr, &b) == 0) {
      ap->light_effect = b;
    } else if (swat4_ue2_prop_compact_ref(pr, &r) == 0) {
      const char *nm = swat4_ue2_name(pkg, r);
      if (nm && icontains(nm, "Spot"))
        ap->light_effect = 12u;
    }
  } else if (ieq(pr->name, "bCorona")) {
    ap->b_corona = pr->bool_val;
  } else if (ieq(pr->name, "AmbientVector") && swat4_ue2_prop_vec3(pr, ap->amb_vec) == 0) {
    ap->has_amb_vec = 1u;
  } else if (ieq(pr->name, "AmbientBrightness")) {
    if (swat4_ue2_prop_u8(pr, &ap->amb_bright) == 0)
      ap->has_amb_bright = 1u;
  } else if (ieq(pr->name, "AmbientHue")) {
    (void)swat4_ue2_prop_u8(pr, &ap->amb_hue);
  } else if (ieq(pr->name, "AmbientSaturation")) {
    (void)swat4_ue2_prop_u8(pr, &ap->amb_sat);
  } else if (ieq(pr->name, "bUseFlashlight")) {
    ap->use_flashlight = pr->bool_val;
  } else if (ieq(pr->name, "LeftSideHingeBreachPoint") &&
             swat4_ue2_prop_vec3(pr, ap->hinge_l) == 0) {
    ap->has_hinge_l = 1u;
  } else if (ieq(pr->name, "RightSideHingeBreachPoint") &&
             swat4_ue2_prop_vec3(pr, ap->hinge_r) == 0) {
    ap->has_hinge_r = 1u;
  } else if (ieq(pr->name, "LeftSideKnobBreachPoint") &&
             swat4_ue2_prop_vec3(pr, ap->knob_l) == 0) {
    ap->has_knob_l = 1u;
  } else if (ieq(pr->name, "bIsLocked")) {
    ap->is_locked = pr->bool_val;
  } else if (ieq(pr->name, "bInitiallyOpen")) {
    ap->initially_open = pr->bool_val;
  } else if (ieq(pr->name, "bIsMissionExit")) {
    ap->is_exit = pr->bool_val;
  } else if (ieq(pr->name, "bHidden") && pr->type == SWAT4_PROP_BOOL) {
    ap->b_hidden = pr->bool_val;
  } else if (ieq(pr->name, "bCollideActors") && pr->type == SWAT4_PROP_BOOL) {
    ap->has_collide_actors = 1u;
    ap->b_collide_actors = pr->bool_val;
  } else if (ieq(pr->name, "bBlockActors")) {
    ap->has_block_actors = 1u;
    ap->b_block_actors = pr->bool_val;
  } else if (ap->want_tags && ieq(pr->name, "Tag")) {
    uint8_t valid;
    char *owned = NULL;
    const char *tag = ue2_prop_name_or_str(pkg, pr, &owned, &ap->alloc_failed, &valid);
    if (valid != 0u) {
      free(ap->owned_tag);
      ap->owned_tag = owned;
      ap->tag = tag;
      ap->has_tag = 1u;
    }
  } else if (ap->want_tags && ieq(pr->name, "Event")) {
    char *new_owned = NULL;
    uint8_t valid = 0;
    const char *event = ue2_prop_name_or_str(pkg, pr, &new_owned, &ap->alloc_failed,
                                            &valid);
    if (valid != 0u) {
      free(ap->owned_event);
      ap->event_name = event;
      ap->owned_event = new_owned;
    } else {
      free(new_owned);
    }
  } else if (ieq(pr->name, "SpawnerGroup")) {
    if (pr->type == SWAT4_PROP_NAME) {
      int32_t r = 0;
      if (swat4_ue2_prop_compact_ref(pr, &r) == 0)
        copy_str(ap->group_name, sizeof ap->group_name, swat4_ue2_name(pkg, r));
    } else if (pr->type == SWAT4_PROP_STR) {
      (void)swat4_ue2_prop_str(pr, ap->group_name, sizeof ap->group_name);
    }
  } else if (ieq(pr->name, "InternalRoomName") || ieq(pr->name, "RoomName")) {
    if (pr->type == SWAT4_PROP_NAME) {
      int32_t r = 0;
      if (swat4_ue2_prop_compact_ref(pr, &r) == 0 && !ap->room_name[0])
        copy_str(ap->room_name, sizeof ap->room_name, swat4_ue2_name(pkg, r));
    } else if (pr->type == SWAT4_PROP_STR && !ap->room_name[0]) {
      (void)swat4_ue2_prop_str(pr, ap->room_name, sizeof ap->room_name);
    }
  } else if (ieq(pr->name, "LeftInternalRoomName")) {
    int32_t r = 0;
    if (swat4_ue2_prop_compact_ref(pr, &r) == 0)
      copy_str(ap->left_room, sizeof ap->left_room, swat4_ue2_name(pkg, r));
  } else if (ieq(pr->name, "RightInternalRoomName")) {
    int32_t r = 0;
    if (swat4_ue2_prop_compact_ref(pr, &r) == 0)
      copy_str(ap->right_room, sizeof ap->right_room, swat4_ue2_name(pkg, r));
  } else if (ieq(pr->name, "Label") && pr->type == SWAT4_PROP_NAME) {
    int32_t r = 0;
    if (swat4_ue2_prop_compact_ref(pr, &r) == 0)
      copy_str(ap->label, sizeof ap->label, swat4_ue2_name(pkg, r));
  } else if (ieq(pr->name, "Skins") && pr->type == SWAT4_PROP_ARRAY && pr->data && pr->size > 0) {
    size_t q = 0;
    int32_t cnt = 0;
    if (swat4_ue2_read_compact_index(pr->data, pr->size, &q, &cnt) == 0 && cnt > 0) {
      for (int32_t i = 0; i < cnt && q < pr->size; i++) {
        int32_t r = 0;
        if (swat4_ue2_read_compact_index(pr->data, pr->size, &q, &r) != 0)
          break;
        if (i < 8) {
          if (r != 0 &&
              swat4_ue2_resolve_material_name(pkg, r, ap->skins[i], sizeof ap->skins[i]) != 0) {
            const char *mn = swat4_ue2_obj_name(pkg, r);
            if (mn && !ieq(mn, "None"))
              copy_str(ap->skins[i], sizeof ap->skins[i], mn);
          }
          if ((size_t)(i + 1) > ap->nskins)
            ap->nskins = (size_t)(i + 1);
        }
      }
    }
  }
  return ap->alloc_failed ? -1 : 0;
}

static int roster_prop_cb(const struct swat4_ue2_pkg *pkg,
                          const struct swat4_ue2_prop *pr, void *ctx)
{
  struct swat4_roster_group *rg = ctx;
  if (ieq(pr->name, "SpawnerGroup") && pr->type == SWAT4_PROP_NAME) {
    int32_t r = 0;
    if (swat4_ue2_prop_compact_ref(pr, &r) == 0)
      copy_str(rg->group_name, sizeof rg->group_name, swat4_ue2_name(pkg, r));
  } else if (ieq(pr->name, "Count") && pr->type == SWAT4_PROP_STRUCT && pr->data && pr->size) {
    size_t q = 0;
    while (q < pr->size) {
      int32_t ni = 0;
      if (swat4_ue2_read_compact_index(pr->data, pr->size, &q, &ni) != 0) break;
      const char *nm = swat4_ue2_name(pkg, ni);
      if (!nm || strcmp(nm, "None") == 0) break;
      if (q >= pr->size) break;
      uint8_t info = pr->data[q++];
      uint8_t tp = info & 0x0fu, sc = (info >> 4) & 0x07u;
      size_t sz = (sc == 2u) ? 4u : (sc == 0u ? 1u : (sc == 1u ? 2u : 0u));
      if (q + sz > pr->size) break;
      if (tp == SWAT4_PROP_INT && sz == 4u) {
        int32_t val = (int32_t)rd32(pr->data + q);
        if (ieq(nm, "Min")) rg->count_min = val;
        else if (ieq(nm, "Max")) rg->count_max = val;
      }
      q += sz;
    }
  } else if (ieq(pr->name, "Archetypes") && pr->type == SWAT4_PROP_ARRAY && pr->data && pr->size) {
    size_t q = 0;
    int32_t cnt = 0;
    if (swat4_ue2_read_compact_index(pr->data, pr->size, &q, &cnt) != 0 || cnt <= 0)
      return 0;
    for (int32_t a = 0; a < cnt && q < pr->size; a++) {
      struct swat4_roster_entry re;
      memset(&re, 0, sizeof re);
      while (q < pr->size) {
        int32_t ni = 0;
        if (swat4_ue2_read_compact_index(pr->data, pr->size, &q, &ni) != 0) break;
        const char *nm = swat4_ue2_name(pkg, ni);
        if (!nm || strcmp(nm, "None") == 0) break;
        if (q >= pr->size) break;
        uint8_t info = pr->data[q++];
        uint8_t tp = info & 0x0fu, sc = (info >> 4) & 0x07u;
        size_t sz = 0;
        switch (sc) {
        case 0: sz = 1u; break;
        case 1: sz = 2u; break;
        case 2: sz = 4u; break;
        case 5: if (q < pr->size) sz = pr->data[q++]; break;
        default: break;
        }
        if (q + sz > pr->size) break;
        if (ieq(nm, "Chance") && tp == SWAT4_PROP_INT && sz == 4u)
          re.chance = (int32_t)rd32(pr->data + q);
        else if (ieq(nm, "Archetype") && tp == SWAT4_PROP_NAME) {
          size_t x = q;
          int32_t ar = 0;
          if (swat4_ue2_read_compact_index(pr->data, q + sz, &x, &ar) == 0)
            copy_str(re.archetype, sizeof re.archetype, swat4_ue2_name(pkg, ar));
        }
        q += sz;
      }
      if (re.archetype[0] && rg->nentries < 12u)
        rg->entries[rg->nentries++] = re;
    }
  }
  return 0;
}

/* ---- Door Class Defaults & 3D StaticMesh Door Submodel Builder ----------- */

enum { S4_DOOR_CLASS_MAX = 192 };

struct s4_door_class_def {
  char cls[64];
  char sm_pkg[64];
  char sm_obj[64];
  char leaf_pkg[64];
  char leaf_obj[64];
  char broken_pkg[64];
  char broken_obj[64];
  uint8_t is_double;
};

struct s4_door_build_info {
  char pkg[64];
  char obj[64];
  int32_t rot[3];
  float loc[3];
  float draw_scale;
  float scale3d[3];
  uint8_t is_double;
  uint8_t dup_leaf;
};

static int s4_door_ucls_cb(const struct swat4_ue2_pkg *pkg,
                           const struct swat4_ue2_prop *pr, void *ctx)
{
  struct s4_door_class_def *dc = ctx;
  int32_t ref = 0;
  if (pr->type != SWAT4_PROP_OBJECT ||
      swat4_ue2_prop_compact_ref(pr, &ref) != 0 || ref == 0)
    return 0;
  const char *rp = swat4_ue2_obj_package(pkg, ref);
  const char *rn = swat4_ue2_obj_name(pkg, ref);
  if (!rn || !*rn)
    return 0;
  if (ieq(pr->name, "StaticMesh")) {
    copy_str(dc->sm_pkg, sizeof dc->sm_pkg, rp ? rp : "");
    copy_str(dc->sm_obj, sizeof dc->sm_obj, rn);
  } else if (ieq(pr->name, "OneOfDoubleDoorsSM")) {
    copy_str(dc->leaf_pkg, sizeof dc->leaf_pkg, rp ? rp : "");
    copy_str(dc->leaf_obj, sizeof dc->leaf_obj, rn);
  } else if (ieq(pr->name, "BrokenStaticMesh")) {
    copy_str(dc->broken_pkg, sizeof dc->broken_pkg, rp ? rp : "");
    copy_str(dc->broken_obj, sizeof dc->broken_obj, rn);
  }
  return 0;
}

static void strip_damaged_suffix(const char *src, char *dst, size_t cap)
{
  copy_str(dst, cap, src);
  static const char *const k_suf[] = {
    "_damaged", "Damaged", "_damage", "Damage", "_blown", "_dest"
  };
  size_t dl = strlen(dst);
  for (size_t i = 0; i < sizeof k_suf / sizeof k_suf[0]; i++) {
    size_t sl = strlen(k_suf[i]);
    if (dl > sl && ieq(dst + dl - sl, k_suf[i])) {
      dst[dl - sl] = '\0';
      return;
    }
  }
}

static void scan_door_uclasses_pkg(const char *root, const char *pkg_name,
                                   struct s4_door_class_def *defs,
                                   size_t *ndefs, size_t cap)
{
  struct swat4_ue2_pkg upkg = {0};
  if (swat4_ue2_open_named(root, pkg_name, ".u", &upkg) != 0)
    return;
  int32_t ni_sm = -1, ni_one = -1, ni_bsm = -1;
  for (size_t i = 0; i < upkg.nnames; i++) {
    const char *nm = swat4_ue2_name(&upkg, (int32_t)i);
    if (!nm) continue;
    if (ieq(nm, "StaticMesh")) ni_sm = (int32_t)i;
    else if (ieq(nm, "OneOfDoubleDoorsSM")) ni_one = (int32_t)i;
    else if (ieq(nm, "BrokenStaticMesh")) ni_bsm = (int32_t)i;
  }
  for (size_t i = 0; i < upkg.nexports && *ndefs < cap; i++) {
    const char *cn = swat4_ue2_export_class(&upkg, i);
    const char *on = swat4_ue2_obj_name(&upkg, (int32_t)i + 1);
    if (!on || (cn && !ieq(cn, "Class")) || !icontains(on, "Door") ||
        icontains(on, "DoorBuffer") || icontains(on, "DoorwayWithoutDoor") ||
        icontains(on, "DoorBar"))
      continue;
    size_t pos = 0, end = 0;
    if (swat4_ue2_export_body(&upkg, i, &pos, &end) != 0)
      continue;
    for (size_t off = pos; off + 2u < end; off++) {
      size_t p = off;
      int32_t ni = 0;
      if (swat4_ue2_read_compact_index(upkg.buf, end, &p, &ni) != 0)
        continue;
      if (ni != ni_sm && ni != ni_one && ni != ni_bsm)
        continue;
      size_t tp = off;
      struct s4_door_class_def dc;
      memset(&dc, 0, sizeof dc);
      copy_str(dc.cls, sizeof dc.cls, on);
      dc.is_double = (uint8_t)icontains(on, "Double");
      if (swat4_ue2_walk_props(&upkg, &tp, end, s4_door_ucls_cb, &dc) == 0 &&
          tp == end && (dc.sm_obj[0] || dc.leaf_obj[0] || dc.broken_obj[0])) {
        int replaced = 0;
        for (size_t k = 0; k < *ndefs; k++) {
          if (ieq(defs[k].cls, dc.cls)) {
            defs[k] = dc;
            replaced = 1;
            break;
          }
        }
        if (!replaced)
          defs[(*ndefs)++] = dc;
        break;
      }
    }
  }
  swat4_ue2_close(&upkg);
}

static const struct s4_door_class_def *find_door_uclass(const struct s4_door_class_def *defs,
                                                        size_t ndefs, const char *cls)
{
  if (!cls || !*cls) return NULL;
  for (size_t i = 0; i < ndefs; i++) {
    if (ieq(defs[i].cls, cls))
      return &defs[i];
  }
  return NULL;
}

static enum swat4_door_mat classify_door_mat(const char *cls, const char *sm_obj)
{
  const char *a = cls ? cls : "", *b = sm_obj ? sm_obj : "";
  if (icontains(a, "Glass") || icontains(a, "Fridge") ||
      icontains(b, "glass") || icontains(b, "fridge"))
    return SWAT4_DMAT_GLASS;
  if (icontains(b, "safe") || icontains(a, "Safe"))
    return SWAT4_DMAT_STEEL;
  if (icontains(a, "Metal") || icontains(a, "Vault") || icontains(a, "Jail") ||
      icontains(a, "Cell") || icontains(b, "metal") || icontains(b, "firedoor") ||
      icontains(b, "silmetal"))
    return SWAT4_DMAT_METAL;
  return SWAT4_DMAT_WOOD;
}

static int build_door_submodel_fallback(struct swat3_vec3 hinge, struct swat3_vec3 latch,
                                        struct swat3_scn_submodel *out)
{
  memset(out, 0, sizeof *out);
  float dx = latch.x - hinge.x, dz = latch.z - hinge.z;
  float len = hypotf(dx, dz);
  if (len < 4.0f) { dx = 42.65f; dz = 0.0f; len = 42.65f; }
  float nx = (-dz / len) * 1.5f, nz = (dx / len) * 1.5f;
  float y0 = hinge.y, y1 = hinge.y + 159.0f * SWAT4_UU_TO_INCHES;

  out->verts = calloc(8, sizeof *out->verts);
  out->uvs = calloc(24, sizeof *out->uvs);
  out->indices = calloc(24, sizeof *out->indices);
  out->corner_rgba = calloc(24, sizeof *out->corner_rgba);
  out->planes = calloc(6, sizeof *out->planes);
  out->polys = calloc(6, sizeof *out->polys);
  if (!out->verts || !out->uvs || !out->indices || !out->corner_rgba ||
      !out->planes || !out->polys)
    return -1;

  out->nverts = 8u;
  out->ncorners = 24u;
  out->nplanes = 6u;
  out->npolys = 6u;

  out->verts[0] = (struct swat3_vec3){ hinge.x - nx, y0, hinge.z - nz };
  out->verts[1] = (struct swat3_vec3){ latch.x - nx, y0, latch.z - nz };
  out->verts[2] = (struct swat3_vec3){ latch.x - nx, y1, latch.z - nz };
  out->verts[3] = (struct swat3_vec3){ hinge.x - nx, y1, hinge.z - nz };
  out->verts[4] = (struct swat3_vec3){ hinge.x + nx, y0, hinge.z + nz };
  out->verts[5] = (struct swat3_vec3){ latch.x + nx, y0, latch.z + nz };
  out->verts[6] = (struct swat3_vec3){ latch.x + nx, y1, latch.z + nz };
  out->verts[7] = (struct swat3_vec3){ hinge.x + nx, y1, hinge.z + nz };

  out->bmin = out->bmax = out->verts[0];
  for (uint32_t i = 1; i < 8u; i++) {
    if (out->verts[i].x < out->bmin.x) out->bmin.x = out->verts[i].x;
    if (out->verts[i].y < out->bmin.y) out->bmin.y = out->verts[i].y;
    if (out->verts[i].z < out->bmin.z) out->bmin.z = out->verts[i].z;
    if (out->verts[i].x > out->bmax.x) out->bmax.x = out->verts[i].x;
    if (out->verts[i].y > out->bmax.y) out->bmax.y = out->verts[i].y;
    if (out->verts[i].z > out->bmax.z) out->bmax.z = out->verts[i].z;
  }

  static const uint32_t quads[6][4] = {
    { 0, 1, 2, 3 },
    { 5, 4, 7, 6 },
    { 4, 0, 3, 7 },
    { 1, 5, 6, 2 },
    { 3, 2, 6, 7 },
    { 4, 5, 1, 0 }
  };
  static const struct swat3_vec2 q_uv[4] = { {0,0}, {1,0}, {1,1}, {0,1} };
  for (int f = 0; f < 6; f++) {
    struct swat3_vec3 a = out->verts[quads[f][0]];
    struct swat3_vec3 b = out->verts[quads[f][1]];
    struct swat3_vec3 c = out->verts[quads[f][2]];
    struct swat3_vec3 e1 = { b.x - a.x, b.y - a.y, b.z - a.z };
    struct swat3_vec3 e2 = { c.x - a.x, c.y - a.y, c.z - a.z };
    struct swat3_vec3 n = {
      e1.y * e2.z - e1.z * e2.y,
      e1.z * e2.x - e1.x * e2.z,
      e1.x * e2.y - e1.y * e2.x
    };
    float l = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
    if (l > 1e-5f) { n.x /= l; n.y /= l; n.z /= l; }
    out->planes[f] = (struct swat3_plane){
      n.x, n.y, n.z, n.x * a.x + n.y * a.y + n.z * a.z
    };
    uint32_t rgba = 0xd0ccc2ffu;
    for (int k = 0; k < 4; k++) {
      uint32_t ci = (uint32_t)(f * 4 + k);
      out->indices[ci] = quads[f][k];
      out->uvs[ci] = q_uv[k];
      out->corner_rgba[ci] = rgba;
    }
    struct swat3_scn_poly *p = &out->polys[f];
    copy_str(p->tex_name, sizeof p->tex_name, "Doors_Tex.door_door01");
    p->alpha = 255u;
    p->tex_w = 64u;
    p->tex_h = 64u;
    p->first_corner = (uint32_t)(f * 4);
    p->plane_idx = (uint32_t)f;
    p->num_verts = 4u;
    p->has_vcolor = 1u;
    p->vcolor_rgba[0] = 0xd0u; p->vcolor_rgba[1] = 0xccu;
    p->vcolor_rgba[2] = 0xc2u; p->vcolor_rgba[3] = 0xffu;
  }
  return 0;
}

static int build_door_submodel_from_usx(const struct swat4_usx_mesh *sm,
                                        const struct s4_door_build_info *bi,
                                        struct swat3_scn_submodel *out)
{
  if (!sm || !bi || sm->nverts == 0 || sm->nindices < 3u)
    return -1;
  const int leaves = bi->dup_leaf ? 2 : 1;
  const size_t total_tris_max = (sm->nindices / 3u) * (size_t)leaves;
  if (total_tris_max == 0u || total_tris_max > 6000u)
    return -1;

  memset(out, 0, sizeof *out);
  const size_t total_verts = sm->nverts * (size_t)leaves;
  const size_t total_corners = total_tris_max * 3u;
  out->verts = calloc(total_verts, sizeof *out->verts);
  out->uvs = calloc(total_corners, sizeof *out->uvs);
  out->indices = calloc(total_corners, sizeof *out->indices);
  out->corner_rgba = calloc(total_corners, sizeof *out->corner_rgba);
  out->planes = calloc(total_tris_max, sizeof *out->planes);
  out->polys = calloc(total_tris_max, sizeof *out->polys);
  if (!out->verts || !out->uvs || !out->indices || !out->corner_rgba ||
      !out->planes || !out->polys) {
    free(out->verts); free(out->uvs); free(out->indices);
    free(out->corner_rgba); free(out->planes); free(out->polys);
    memset(out, 0, sizeof *out);
    return -1;
  }

  const float sx = sm->bmax.x - sm->bmin.x;
  const float mid_x = 0.5f * (sm->bmin.x + sm->bmax.x);
  const float half_w = 0.5f * sx;
  const float det = bi->draw_scale * bi->scale3d[0] * bi->scale3d[1] * bi->scale3d[2];

  for (int lf = 0; lf < leaves; lf++) {
    for (size_t vi = 0; vi < sm->nverts; vi++) {
      struct swat3_vec3 lp = sm->pos[vi];
      if (bi->dup_leaf) {
        float cx = lp.x - mid_x;
        lp.x = (lf == 0) ? (cx - half_w) : (-cx + half_w);
      }
      out->verts[(size_t)lf * sm->nverts + vi] =
          apply_ue2_xfm(lp, bi->rot, bi->draw_scale, bi->scale3d, bi->loc);
    }
  }
  out->nverts = (uint32_t)total_verts;
  out->bmin = out->bmax = out->verts[0];
  for (size_t i = 1; i < total_verts; i++) {
    struct swat3_vec3 v = out->verts[i];
    if (v.x < out->bmin.x) out->bmin.x = v.x;
    if (v.y < out->bmin.y) out->bmin.y = v.y;
    if (v.z < out->bmin.z) out->bmin.z = v.z;
    if (v.x > out->bmax.x) out->bmax.x = v.x;
    if (v.y > out->bmax.y) out->bmax.y = v.y;
    if (v.z > out->bmax.z) out->bmax.z = v.z;
  }

  size_t tri_w = 0;
  size_t corn_w = 0;
  const size_t nsec = sm->nsections ? sm->nsections : 1u;
  for (int lf = 0; lf < leaves; lf++) {
    const uint32_t vbase = (uint32_t)((size_t)lf * sm->nverts);
    const int flip_wind = (det < 0.0f) ^ (bi->dup_leaf && lf == 1);
    for (size_t si = 0; si < nsec; si++) {
      uint16_t first = sm->nsections ? sm->sections[si].first_index : 0u;
      uint16_t faces = sm->nsections ? sm->sections[si].num_faces
                                     : (uint16_t)(sm->nindices / 3u);
      const char *mtex = (sm->nsections && sm->sections[si].material_name[0])
                       ? sm->sections[si].material_name : NULL;
      if (!mtex) {
        for (size_t sj = 0; sj < sm->nsections; sj++) {
          if (sm->sections[sj].material_name[0]) {
            mtex = sm->sections[sj].material_name;
            break;
          }
        }
      }
      if (!mtex)
        mtex = "Doors_Tex.door_door01";
      uint8_t alpha = (icontains(mtex, "glass") || icontains(mtex, "window")) ? 180u : 255u;
      for (uint16_t f = 0; f < faces && tri_w < total_tris_max; f++) {
        size_t idx_base = (size_t)first + (size_t)f * 3u;
        if (idx_base + 2u >= sm->nindices) break;
        uint16_t i0 = sm->indices[idx_base];
        uint16_t i1 = sm->indices[idx_base + 1u];
        uint16_t i2 = sm->indices[idx_base + 2u];
        if (i0 >= sm->nverts || i1 >= sm->nverts || i2 >= sm->nverts) continue;
        uint16_t ord[3];
        if (flip_wind) { ord[0] = i0; ord[1] = i1; ord[2] = i2; }
        else { ord[0] = i2; ord[1] = i1; ord[2] = i0; }
        struct swat3_vec3 a = out->verts[vbase + ord[0]];
        struct swat3_vec3 b = out->verts[vbase + ord[1]];
        struct swat3_vec3 c = out->verts[vbase + ord[2]];
        struct swat3_vec3 e1 = { b.x - a.x, b.y - a.y, b.z - a.z };
        struct swat3_vec3 e2 = { c.x - a.x, c.y - a.y, c.z - a.z };
        struct swat3_vec3 n = {
          e1.y * e2.z - e1.z * e2.y,
          e1.z * e2.x - e1.x * e2.z,
          e1.x * e2.y - e1.y * e2.x
        };
        float l = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
        if (l < 1e-5f)
          continue;
        n.x /= l; n.y /= l; n.z /= l;
        out->planes[tri_w] = (struct swat3_plane){
          n.x, n.y, n.z, n.x * a.x + n.y * a.y + n.z * a.z
        };
        uint32_t rgba = shade_normal_rgba(n, alpha);
        for (int k = 0; k < 3; k++) {
          out->indices[corn_w + (size_t)k] = vbase + ord[k];
          out->uvs[corn_w + (size_t)k] = sm->uv[ord[k]];
          out->corner_rgba[corn_w + (size_t)k] = rgba;
        }
        struct swat3_scn_poly *p = &out->polys[tri_w];
        copy_str(p->tex_name, sizeof p->tex_name, mtex);
        p->alpha = alpha;
        p->tex_w = 128u;
        p->tex_h = 128u;
        p->first_corner = (uint32_t)corn_w;
        p->plane_idx = (uint32_t)tri_w;
        p->num_verts = 3u;
        p->has_vcolor = 1u;
        p->vcolor_rgba[0] = (uint8_t)((rgba >> 24) & 0xffu);
        p->vcolor_rgba[1] = (uint8_t)((rgba >> 16) & 0xffu);
        p->vcolor_rgba[2] = (uint8_t)((rgba >> 8) & 0xffu);
        p->vcolor_rgba[3] = alpha;
        tri_w++;
        corn_w += 3u;
      }
    }
  }
  if (tri_w == 0u) {
    free(out->verts); free(out->uvs); free(out->indices);
    free(out->corner_rgba); free(out->planes); free(out->polys);
    memset(out, 0, sizeof *out);
    return -1;
  }
  out->npolys = (uint32_t)tri_w;
  out->nplanes = (uint32_t)tri_w;
  out->ncorners = (uint32_t)corn_w;
  return 0;
}

/* ---- .usx Package & Decoded Mesh Cache ----------------------------------- */

struct pkg_slot { char name[64]; struct swat4_ue2_pkg pkg; int failed; };
struct mesh_slot { char pkg_name[64]; char obj_name[64]; struct swat4_usx_mesh mesh; int failed; };
struct sm_cache {
  const char *root;
  const struct swat4_ue2_pkg *map_pkg;
  struct pkg_slot pkgs[128];
  size_t npkgs;
  struct mesh_slot meshes[1024];
  size_t nmeshes;
};

static const struct swat4_usx_mesh *cache_get_mesh(struct sm_cache *c,
                                                   const char *pkg_name,
                                                   const char *obj_name)
{
  const char *pn = (pkg_name && *pkg_name) ? pkg_name : "";
  for (size_t i = 0; i < c->nmeshes; i++) {
    if (ieq(c->meshes[i].pkg_name, pn) && ieq(c->meshes[i].obj_name, obj_name))
      return c->meshes[i].failed ? NULL : &c->meshes[i].mesh;
  }
  if (c->nmeshes >= 1024u)
    return NULL;

  const struct swat4_ue2_pkg *src_pkg = NULL;
  if (!pn[0]) {
    src_pkg = c->map_pkg;
  } else {
    for (size_t i = 0; i < c->npkgs; i++) {
      if (ieq(c->pkgs[i].name, pn)) {
        src_pkg = c->pkgs[i].failed ? NULL : &c->pkgs[i].pkg;
        break;
      }
    }
    if (!src_pkg && c->npkgs < 128u) {
      struct pkg_slot *ps = &c->pkgs[c->npkgs++];
      memset(ps, 0, sizeof *ps);
      copy_str(ps->name, sizeof ps->name, pn);
      if (swat4_ue2_open_named(c->root, pn, ".usx", &ps->pkg) != 0)
        ps->failed = 1;
      else
        src_pkg = &ps->pkg;
    }
  }

  struct mesh_slot *ms = &c->meshes[c->nmeshes++];
  memset(ms, 0, sizeof *ms);
  copy_str(ms->pkg_name, sizeof ms->pkg_name, pn);
  copy_str(ms->obj_name, sizeof ms->obj_name, obj_name);
  size_t exp_idx = 0;
  if (!src_pkg || swat4_ue2_find_export(src_pkg, obj_name, "StaticMesh", &exp_idx) != 0 ||
      swat4_usx_load_mesh(src_pkg, exp_idx, &ms->mesh) != 0) {
    ms->failed = 1;
    return NULL;
  }
  return &ms->mesh;
}

static void cache_free(struct sm_cache *c)
{
  for (size_t i = 0; i < c->nmeshes; i++)
    swat4_usx_free_mesh(&c->meshes[i].mesh);
  for (size_t i = 0; i < c->npkgs; i++)
    swat4_ue2_close(&c->pkgs[i].pkg);
}

/* ---- Archetype INI Resolution -------------------------------------------- */

static void parse_paren_field(const char *val, const char *key, char *out, size_t cap)
{
  out[0] = '\0';
  if (!val || !key) return;
  const char *p = val;
  size_t kl = strlen(key);
  while (*p) {
    size_t k = 0;
    while (k < kl && p[k] && ch_lo(p[k]) == ch_lo(key[k])) k++;
    if (k == kl && p[k] == '=') {
      const char *s = p + k + 1u;
      if (*s == '"') {
        s++;
        const char *e = strchr(s, '"');
        size_t n = e ? (size_t)(e - s) : strlen(s);
        if (n >= cap) n = cap - 1u;
        memcpy(out, s, n);
        out[n] = '\0';
        return;
      }
      const char *e = s;
      while (*e && *e != ',' && *e != ')') e++;
      size_t n = (size_t)(e - s);
      if (n >= cap) n = cap - 1u;
      memcpy(out, s, n);
      out[n] = '\0';
      return;
    }
    p++;
  }
}

static void populate_archetypes(const char *root, struct swat4_s4m_mission *out)
{
  const char *files[4] = {
    "Content/System/EnemyArchetypes.ini",
    "Content/System/HostageArchetypes.ini",
    "ContentExpansion/System/EnemyArchetypes.ini",
    "ContentExpansion/System/HostageArchetypes.ini"
  };
  struct swat4_ini inis[4] = {{0}};
  int have[4] = {0};
  for (int i = 0; i < 4; i++) {
    char path[1024];
    if (swat4_resolve_path(root, files[i], path, sizeof path) == 0 &&
        swat4_ini_load_file(path, &inis[i]) == 0)
      have[i] = 1;
  }

  size_t cap = 0;
  for (size_t r = 0; r < out->nrosters; r++) {
    for (size_t e = 0; e < out->rosters[r].nentries; e++) {
      const char *aname = out->rosters[r].entries[e].archetype;
      int seen = 0;
      for (size_t a = 0; a < out->narchetypes; a++) {
        if (ieq(out->archetypes[a].name, aname)) { seen = 1; break; }
      }
      if (seen) continue;
      const struct swat4_ini_section *sec = NULL;
      for (int i = 3; i >= 0; i--) {
        if (have[i]) {
          sec = swat4_ini_find_section(&inis[i], aname);
          if (sec) break;
        }
      }
      if (!sec) continue;
      if (out->narchetypes == cap) {
        size_t nc = cap ? cap * 2u : 16u;
        struct swat4_archetype_def *na = realloc(out->archetypes, nc * sizeof *na);
        if (!na) break;
        out->archetypes = na;
        cap = nc;
      }
      struct swat4_archetype_def *ad = &out->archetypes[out->narchetypes++];
      memset(ad, 0, sizeof *ad);
      copy_str(ad->name, sizeof ad->name, aname);
      const char *v = swat4_ini_get(sec, "Mesh");
      if (v) swat4_parse_objref(v, NULL, 0, NULL, 0, ad->mesh, sizeof ad->mesh);
      v = swat4_ini_get(sec, "Morale");
      if (v) {
        char buf[32];
        parse_paren_field(v, "Min", buf, sizeof buf);
        if (buf[0]) ad->morale_min = (float)atof(buf);
        parse_paren_field(v, "Max", buf, sizeof buf);
        if (buf[0]) ad->morale_max = (float)atof(buf);
      }
      v = swat4_ini_get(sec, "AggressiveChance");
      if (v) ad->aggressive_chance = (float)atof(v);
      const char *wpn_vals[16];
      size_t nwpn = swat4_ini_get_all(sec, "PrimaryWeapon", wpn_vals, 16);
      for (size_t wi = 0; wi < nwpn && !ad->primary_weapon[0]; wi++) {
        char wbuf[sizeof ad->primary_weapon];
        parse_paren_field(wpn_vals[wi], "Weapon", wbuf, sizeof wbuf);
        if (wbuf[0])
          copy_str(ad->primary_weapon, sizeof ad->primary_weapon, wbuf);
      }
      nwpn = swat4_ini_get_all(sec, "BackupWeapon", wpn_vals, 16);
      for (size_t wi = 0; wi < nwpn && !ad->backup_weapon[0]; wi++) {
        char wbuf[sizeof ad->backup_weapon];
        parse_paren_field(wpn_vals[wi], "Weapon", wbuf, sizeof wbuf);
        if (wbuf[0])
          copy_str(ad->backup_weapon, sizeof ad->backup_weapon, wbuf);
      }
      v = swat4_ini_get(sec, "VoiceTypeOverride");
      if (v) copy_str(ad->voice_type, sizeof ad->voice_type, v);
      const char *ct = swat4_ini_get(sec, "CharacterType");
      if ((ct && (icontains(ct, "Female") || icontains(ct, "Woman") || icontains(ct, "Girl"))) ||
          icontains(aname, "Female") || icontains(aname, "Woman") || icontains(aname, "Girl") ||
          icontains(aname, "Nurse") || icontains(aname, "Waitress") || icontains(aname, "Mom") ||
          icontains(ad->mesh, "Female") || icontains(ad->voice_type, "Gladys") ||
          icontains(ad->voice_type, "Alice") || icontains(ad->voice_type, "Melinda")) {
        ad->is_female = 1u;
      }
    }
  }
  for (int i = 0; i < 4; i++) {
    if (have[i]) swat4_ini_free(&inis[i]);
  }
}

/* ---- UE2 Static Lighting Baker & Skybox Selector ------------------------- */

enum { SWAT4_MAX_LIGHTS = 512 };

struct s4_light {
  struct swat3_vec3 pos;
  struct swat3_vec3 dir;
  float radius_in;
  float intensity;
  float r, g, b;
  float cos_outer, cos_inner;
  uint8_t is_sun, is_spot;
};

struct s4_lighting_info {
  struct s4_light lights[SWAT4_MAX_LIGHTS];
  size_t nlights;
  float amb_r, amb_g, amb_b;
  float avg_bright;
  uint8_t use_flashlight;
  char skybox[64];
};

static void compute_cell_light_props(const struct s4_lighting_info *li,
                                     struct swat3_vec3 pt,
                                     const char **out_light_level,
                                     const char **out_use_fl)
{
  if (!li) {
    *out_light_level = "1";
    *out_use_fl = "0";
    return;
  }
  float lum = 0.0f;
  float sample_y = pt.y + 44.0f;
  for (size_t i = 0; i < li->nlights; i++) {
    const struct s4_light *l = &li->lights[i];
    if (l->is_sun) {
      lum += l->intensity * 0.45f;
      continue;
    }
    float dx = l->pos.x - pt.x;
    float dy = l->pos.y - sample_y;
    float dz = l->pos.z - pt.z;
    float d2 = dx * dx + dy * dy + dz * dz;
    float eff_r = fmaxf(l->radius_in * 1.35f, 340.0f);
    if (d2 >= eff_r * eff_r)
      continue;
    float d = sqrtf(d2);
    float att = 1.0f - d / eff_r;
    lum += l->intensity * att;
  }
  float amb_lum = (li->amb_r + li->amb_g + li->amb_b) * 0.333f;
  if (lum >= 0.08f || amb_lum >= 0.16f || li->avg_bright >= 14.0f) {
    *out_light_level = "1";
    *out_use_fl = "0";
  } else {
    *out_light_level = "0";
    *out_use_fl = "1";
  }
}

static uint8_t s4_smi_channel_shade(uint8_t c)
{
  /* UE2 Vengeance StaticMeshInstance ColorStream uses MODULATE2X (~128 = 1.0x).
   * Pre-divide by ~1.28 to match raster3d/gpu_world's corner_rgba * 1.25 * dir_shade. */
  float lin = (float)c * (1.0f / 112.0f);
  float v = powf(lin > 0.0f ? lin : 0.0f, 0.78f) * 198.0f;
  if (v < 18.0f) v = 18.0f;
  else if (v > 255.0f) v = 255.0f;
  return (uint8_t)(v + 0.5f);
}

static uint32_t *decode_smi_colors(const struct swat4_ue2_pkg *pkg,
                                   int32_t smi_ref, size_t nverts)
{
  if (!pkg || smi_ref <= 0 || (size_t)smi_ref > pkg->nexports ||
      nverts == 0u || nverts > 200000u)
    return NULL;
  size_t ip = 0, ie = 0;
  if (swat4_ue2_export_body(pkg, (size_t)(smi_ref - 1), &ip, &ie) != 0 ||
      swat4_ue2_walk_props(pkg, &ip, ie, NULL, NULL) != 0)
    return NULL;
  if (ie < ip || ie - ip < 12u || rd32(pkg->buf + ip) != 3u)
    return NULL;
  ip += 12u; /* Vengeance StaticMeshInstance (3, 2, 5) header */
  int32_t nc = 0;
  if (swat4_ue2_read_compact_index(pkg->buf, ie, &ip, &nc) != 0 ||
      nc <= 0 || (size_t)nc != nverts || (size_t)nc > (ie - ip) / 4u)
    return NULL;
  uint32_t *out = malloc(nverts * sizeof *out);
  if (!out)
    return NULL;
  for (size_t k = 0; k < nverts; k++) {
    const uint8_t *fc = pkg->buf + ip + k * 4u; /* UE2 FColor: B, G, R, A */
    uint8_t r = s4_smi_channel_shade(fc[2]);
    uint8_t g = s4_smi_channel_shade(fc[1]);
    uint8_t b = s4_smi_channel_shade(fc[0]);
    out[k] = ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | 0xffu;
  }
  return out;
}

static void ue2_hsv_to_rgb(uint8_t hue, uint8_t sat_inv, float *r, float *g, float *b)
{
  /* In UE2 LightSaturation 0 = pure color, 255 = pure white. */
  float s = 1.0f - (float)sat_inv / 255.0f;
  if (s < 0.0f) s = 0.0f;
  if (s > 1.0f) s = 1.0f;
  float h = ((float)hue / 256.0f) * 6.0f;
  int sec = (int)h % 6;
  float f = h - (float)((int)h);
  float p = 1.0f - s;
  float q = 1.0f - s * f;
  float t = 1.0f - s * (1.0f - f);
  switch (sec) {
  case 0: *r = 1.0f; *g = t;    *b = p;    break;
  case 1: *r = q;    *g = 1.0f; *b = p;    break;
  case 2: *r = p;    *g = 1.0f; *b = t;    break;
  case 3: *r = p;    *g = q;    *b = 1.0f; break;
  case 4: *r = t;    *g = p;    *b = 1.0f; break;
  default:*r = 1.0f; *g = p;    *b = q;    break;
  }
}

static void collect_lights_and_zones(const struct swat4_ue2_pkg *pkg,
                                     const char *map_name,
                                     struct s4_lighting_info *li)
{
  memset(li, 0, sizeof *li);
  float ar_sum = 0.0f, ag_sum = 0.0f, ab_sum = 0.0f, br_sum = 0.0f;
  unsigned namb = 0u, nbright = 0u;

  for (size_t i = 0; i < pkg->nexports; i++) {
    const char *cn = swat4_ue2_export_class(pkg, i);
    if (!cn || pkg->exports[i].serial_size <= 0)
      continue;
    int is_light = ieq(cn, "Light") || ieq(cn, "SunLight") ||
                   ieq(cn, "SpotLight") || ieq(cn, "TriggerLight");
    int is_zone = ieq(cn, "ZoneInfo") || ieq(cn, "LevelInfo");
    if (!is_light && !is_zone)
      continue;
    size_t pos = 0, end = 0;
    if (swat4_ue2_export_body(pkg, i, &pos, &end) != 0)
      continue;
    struct actor_props ap = {0};
    ap.light_bright = 64.0f;
    ap.light_rad = 64.0f; /* UE2 Actor default LightRadius=64 */
    ap.light_sat = 255u;
    ap.light_type = 1u;   /* LT_Steady default */
    ap.light_cone = 128u;
    ap.amb_sat = 255u;
    int props_result = swat4_ue2_walk_props(pkg, &pos, end, actor_prop_cb, &ap);
    actor_props_free(&ap);
    if (props_result != 0)
      continue;

    if (is_zone) {
      if (ap.use_flashlight)
        li->use_flashlight = 1u;
      if (ap.has_amb_bright) {
        br_sum += (float)ap.amb_bright;
        nbright++;
      }
      if (ap.has_amb_vec || ap.has_amb_bright) {
        float lr = 1.0f, lg = 1.0f, lb = 1.0f;
        ue2_hsv_to_rgb(ap.amb_hue, ap.amb_sat, &lr, &lg, &lb);
        float k = ap.has_amb_bright ? ((float)ap.amb_bright / 255.0f) : 0.08f;
        if (ap.has_amb_vec) {
          ar_sum += fmaxf(ap.amb_vec[0] * 0.45f, lr * k);
          ag_sum += fmaxf(ap.amb_vec[1] * 0.45f, lg * k);
          ab_sum += fmaxf(ap.amb_vec[2] * 0.45f, lb * k);
        } else {
          ar_sum += lr * k;
          ag_sum += lg * k;
          ab_sum += lb * k;
        }
        namb++;
      }
    } else if (ap.light_type != 0u && ap.light_bright > 0.5f &&
               li->nlights < SWAT4_MAX_LIGHTS) {
      struct s4_light *l = &li->lights[li->nlights++];
      l->pos = ue2_to_s3_pos(ap.loc[0], ap.loc[1], ap.loc[2]);
      l->is_sun = (uint8_t)(ieq(cn, "SunLight") || ap.light_effect == 20u);
      l->is_spot = (uint8_t)(!l->is_sun &&
                             (ieq(cn, "SpotLight") || ap.light_effect == 12u));
      float rad = ap.has_light_rad ? ap.light_rad : 64.0f;
      l->radius_in = 25.0f * (rad + 1.0f) * SWAT4_UU_TO_INCHES;
      if (l->radius_in < 96.0f) l->radius_in = 96.0f;
      if (l->radius_in > 1350.0f) l->radius_in = 1350.0f;
      l->intensity = (ap.light_bright / 82.0f);
      if (l->intensity > 2.2f) l->intensity = 2.2f;
      ue2_hsv_to_rgb(ap.light_hue, ap.light_sat, &l->r, &l->g, &l->b);
      if (l->is_sun || l->is_spot) {
        /* UE2 omits default Rotation=(0,0,0), which aims along UE2 +X. */
        float pitch = rot_yaw_rad(ap.rot[0]);
        float yaw = rot_yaw_rad(ap.rot[1]);
        float cp = cosf(pitch);
        struct swat3_vec3 d = { cosf(yaw) * cp, sinf(pitch), -sinf(yaw) * cp };
        float dl = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
        l->dir = (dl > 1e-4f) ? (struct swat3_vec3){ d.x / dl, d.y / dl, d.z / dl }
                              : (struct swat3_vec3){ 1.0f, 0.0f, 0.0f };
      } else {
        l->dir = (struct swat3_vec3){ 0.0f, -1.0f, 0.0f };
      }
      if (l->is_spot) {
        float cone_frac = (float)(ap.has_light_cone ? ap.light_cone : 128u) / 256.0f;
        if (cone_frac < 0.12f) cone_frac = 0.12f;
        if (cone_frac > 0.92f) cone_frac = 0.92f;
        float half_ang = cone_frac * (SWAT4_PI * 0.5f);
        l->cos_outer = cosf(half_ang);
        l->cos_inner = cosf(half_ang * 0.62f);
      }
    }
  }

  li->avg_bright = nbright ? (br_sum / (float)nbright) : 16.0f;
  if (namb > 0u) {
    li->amb_r = 0.075f + 0.65f * (ar_sum / (float)namb);
    li->amb_g = 0.082f + 0.65f * (ag_sum / (float)namb);
    li->amb_b = 0.098f + 0.65f * (ab_sum / (float)namb);
  } else if (li->nlights == 0u) {
    /* Synthetic maps with zero lights keep a readable ambient baseline. */
    li->amb_r = 0.24f;
    li->amb_g = 0.26f;
    li->amb_b = 0.30f;
  } else {
    li->amb_r = 0.10f;
    li->amb_g = 0.11f;
    li->amb_b = 0.14f;
  }
  if (li->amb_r > 0.32f) li->amb_r = 0.32f;
  if (li->amb_g > 0.34f) li->amb_g = 0.34f;
  if (li->amb_b > 0.38f) li->amb_b = 0.38f;

  int is_day = (li->avg_bright >= 28.0f) ||
               (map_name && (icontains(map_name, "Training") ||
                             icontains(map_name, "Hospital") ||
                             icontains(map_name, "Casino")));
  copy_str(li->skybox, sizeof li->skybox,
           is_day ? "Sky.sky_cityblue01" : "Sky.sky_arms_darksky01");
}

/* ---- Fast 64x64 XZ Spatial Occluder Grid & Shadowed Lightmap Baker ------- */

enum { S4_OCC_GRID_N = 64, S4_OCC_CELLS = S4_OCC_GRID_N * S4_OCC_GRID_N };

struct s4_occ_tri {
  struct swat3_vec3 a, e1, e2;
  float ymin, ymax;
  float cx, cy, cz;
  uint32_t src_poly;
  union {
    uint32_t fan_corner;
    struct {
      uint8_t gx0, gx1, gz0, gz1;
    };
  };
  uint8_t is_prop;
};

static int s4_grid_idx(float coord, float min_c, float inv_step)
{
  float f = floorf((coord - min_c) * inv_step);
  if (!isfinite(f) || f <= 0.0f)
    return 0;
  if (f >= (float)(S4_OCC_GRID_N - 1))
    return S4_OCC_GRID_N - 1;
  return (int)f;
}

struct s4_occ_grid {
  struct s4_occ_tri *tris;
  size_t ntris;
  uint32_t *cell_tris;
  uint32_t cell_head[S4_OCC_CELLS];
  uint32_t cell_count[S4_OCC_CELLS];
  float min_x, min_z, inv_cw, inv_cd, scene_diag;
};

static void s4_occ_grid_free(struct s4_occ_grid *og)
{
  if (!og) return;
  free(og->tris);
  free(og->cell_tris);
  memset(og, 0, sizeof *og);
}

static int s4_occ_grid_build(const struct geom_builder *gb, size_t nbsp_polys,
                             struct s4_occ_grid *og)
{
  memset(og, 0, sizeof *og);
  if (!gb || gb->npolys == 0u || gb->nverts == 0u)
    return 0;

  float min_x = gb->verts[0].x, max_x = min_x;
  float min_y = gb->verts[0].y, max_y = min_y;
  float min_z = gb->verts[0].z, max_z = min_z;
  for (size_t i = 1; i < gb->nverts; i++) {
    if (gb->verts[i].x < min_x) min_x = gb->verts[i].x;
    if (gb->verts[i].x > max_x) max_x = gb->verts[i].x;
    if (gb->verts[i].y < min_y) min_y = gb->verts[i].y;
    if (gb->verts[i].y > max_y) max_y = gb->verts[i].y;
    if (gb->verts[i].z < min_z) min_z = gb->verts[i].z;
    if (gb->verts[i].z > max_z) max_z = gb->verts[i].z;
  }
  const float raw_span_x = fmaxf(64.0f, (max_x - min_x) + 4.0f);
  const float raw_span_y = fmaxf(64.0f, (max_y - min_y) + 4.0f);
  const float raw_span_z = fmaxf(64.0f, (max_z - min_z) + 4.0f);
  og->scene_diag = sqrtf(raw_span_x * raw_span_x + raw_span_y * raw_span_y +
                         raw_span_z * raw_span_z) + 128.0f;

  size_t max_tris = 0;
  for (size_t pi = 0; pi < gb->npolys; pi++) {
    const struct swat3_scn_poly *p = &gb->polys[pi];
    if (p->num_verts < 3u || p->alpha < 240u || icontains(p->tex_name, "sky") ||
        icontains(p->tex_name, "glass") || icontains(p->tex_name, "window"))
      continue;
    max_tris += (size_t)(p->num_verts - 2u);
  }
  if (!max_tris)
    return 0;

  og->tris = malloc(max_tris * sizeof *og->tris);
  if (!og->tris)
    return -1;

  for (size_t pi = 0; pi < gb->npolys; pi++) {
    const struct swat3_scn_poly *p = &gb->polys[pi];
    if (p->num_verts < 3u || p->alpha < 240u || icontains(p->tex_name, "sky") ||
        icontains(p->tex_name, "glass") || icontains(p->tex_name, "window"))
      continue;
    uint32_t c0 = p->first_corner;
    if (c0 >= gb->ncorners || p->num_verts > gb->ncorners - c0)
      continue;
    struct swat3_vec3 v0 = gb->verts[gb->indices[c0]];
    for (uint16_t k = 1u; k + 1u < p->num_verts; k++) {
      struct swat3_vec3 v1 = gb->verts[gb->indices[c0 + k]];
      struct swat3_vec3 v2 = gb->verts[gb->indices[c0 + k + 1u]];
      struct swat3_vec3 e1 = { v1.x - v0.x, v1.y - v0.y, v1.z - v0.z };
      struct swat3_vec3 e2 = { v2.x - v0.x, v2.y - v0.y, v2.z - v0.z };
      if (pi >= nbsp_polys) {
        /* Skip tiny prop detail triangles (< ~7"x7") so lamp bulbs aren't choked */
        struct swat3_vec3 cr = {
          e1.y * e2.z - e1.z * e2.y,
          e1.z * e2.x - e1.x * e2.z,
          e1.x * e2.y - e1.y * e2.x
        };
        float area2 = cr.x * cr.x + cr.y * cr.y + cr.z * cr.z;
        if (area2 < 24.0f * 24.0f)
          continue;
      }
      struct s4_occ_tri *ot = &og->tris[og->ntris++];
      ot->a = v0;
      ot->e1 = e1;
      ot->e2 = e2;
      ot->ymin = fminf(v0.y, fminf(v1.y, v2.y));
      ot->ymax = fmaxf(v0.y, fmaxf(v1.y, v2.y));
      ot->cx = (v0.x + v1.x + v2.x) * (1.0f / 3.0f);
      ot->cy = (v0.y + v1.y + v2.y) * (1.0f / 3.0f);
      ot->cz = (v0.z + v1.z + v2.z) * (1.0f / 3.0f);
      ot->src_poly = (uint32_t)pi;
      ot->is_prop = (uint8_t)(pi >= nbsp_polys);
      ot->fan_corner = c0 + k;
    }
  }

  double sx[2048], sz[2048];
  size_t ns = 0;
  const size_t stride = og->ntris > 2048u ? og->ntris / 2048u : 1u;
  for (size_t ti = 0; ti < og->ntris && ns < 2048u; ti += stride) {
    sx[ns] = og->tris[ti].cx;
    sz[ns] = og->tris[ti].cz;
    ns++;
  }
  double ox, oz, span_x, span_z;
  swat3_grid_focus_range(sx, ns, min_x, max_x, &ox, &span_x);
  swat3_grid_focus_range(sz, ns, min_z, max_z, &oz, &span_z);
  og->min_x = (float)ox;
  og->min_z = (float)oz;
  og->inv_cw = (float)S4_OCC_GRID_N / fmaxf(64.0f, (float)span_x);
  og->inv_cd = (float)S4_OCC_GRID_N / fmaxf(64.0f, (float)span_z);

  for (size_t ti = 0; ti < og->ntris; ti++) {
    struct s4_occ_tri *ot = &og->tris[ti];
    /* Use the original vertices to keep the triangle bounds exact. */
    const struct swat3_vec3 v1 = gb->verts[gb->indices[ot->fan_corner]];
    const struct swat3_vec3 v2 = gb->verts[gb->indices[ot->fan_corner + 1u]];
    float tx0 = fminf(ot->a.x, fminf(v1.x, v2.x));
    float tx1 = fmaxf(ot->a.x, fmaxf(v1.x, v2.x));
    float tz0 = fminf(ot->a.z, fminf(v1.z, v2.z));
    float tz1 = fmaxf(ot->a.z, fmaxf(v1.z, v2.z));
    int gx0 = s4_grid_idx(tx0, og->min_x, og->inv_cw);
    int gx1 = s4_grid_idx(tx1, og->min_x, og->inv_cw);
    int gz0 = s4_grid_idx(tz0, og->min_z, og->inv_cd);
    int gz1 = s4_grid_idx(tz1, og->min_z, og->inv_cd);
    ot->gx0 = (uint8_t)gx0;
    ot->gx1 = (uint8_t)gx1;
    ot->gz0 = (uint8_t)gz0;
    ot->gz1 = (uint8_t)gz1;
    for (int gz = gz0; gz <= gz1; gz++)
      for (int gx = gx0; gx <= gx1; gx++)
        og->cell_count[gz * S4_OCC_GRID_N + gx]++;
  }

  uint32_t total_refs = 0;
  for (int c = 0; c < S4_OCC_CELLS; c++) {
    if (og->cell_count[c] > UINT32_MAX - total_refs) {
      s4_occ_grid_free(og);
      return -1;
    }
    og->cell_head[c] = total_refs;
    total_refs += og->cell_count[c];
    og->cell_count[c] = 0;
  }
  if (!total_refs)
    return 0;

  og->cell_tris = malloc((size_t)total_refs * sizeof *og->cell_tris);
  if (!og->cell_tris) {
    s4_occ_grid_free(og);
    return -1;
  }

  for (size_t ti = 0; ti < og->ntris; ti++) {
    const struct s4_occ_tri *ot = &og->tris[ti];
    for (int gz = (int)ot->gz0; gz <= (int)ot->gz1; gz++) {
      for (int gx = (int)ot->gx0; gx <= (int)ot->gx1; gx++) {
        int c = gz * S4_OCC_GRID_N + gx;
        og->cell_tris[og->cell_head[c] + og->cell_count[c]++] = (uint32_t)ti;
      }
    }
  }
  return 0;
}

static int s4_segment_occluded(const struct s4_occ_grid *og, struct swat3_vec3 p0,
                               struct swat3_vec3 p1, uint32_t ignore_poly,
                               int is_point_light, uint32_t *stamp, uint32_t *cur_ray)
{
  if (!og || !og->ntris || !og->cell_tris || !stamp || !cur_ray)
    return 0;
  struct swat3_vec3 d = { p1.x - p0.x, p1.y - p0.y, p1.z - p0.z };
  float ray_len2 = d.x * d.x + d.y * d.y + d.z * d.z;
  if (!isfinite(ray_len2) || ray_len2 <= 9.0f)
    return 0;
  float ray_len = sqrtf(ray_len2);
  float inv_ray_len = 1.0f / ray_len;
  float t_min = 1.0f * inv_ray_len;

  ++*cur_ray;
  if (*cur_ray == 0u) {
    memset(stamp, 0, og->ntris * sizeof *stamp);
    *cur_ray = 1u;
  }
  uint32_t tag = *cur_ray;
  float seg_ymin = fminf(p0.y, p1.y) - 0.5f;
  float seg_ymax = fmaxf(p0.y, p1.y) + 0.5f;
  float len_xz = hypotf(d.x, d.z);
  float cw = 1.0f / og->inv_cw, cd = 1.0f / og->inv_cd;
  /* Exact 2D support half-width of a cw x cd cell projected normal to (d.x, d.z) */
  float band = 0.5f * (cw * fabsf(d.z) + cd * fabsf(d.x)) + 1.0f;

  int gx0 = s4_grid_idx(fminf(p0.x, p1.x), og->min_x, og->inv_cw);
  int gx1 = s4_grid_idx(fmaxf(p0.x, p1.x), og->min_x, og->inv_cw);
  int gz0 = s4_grid_idx(fminf(p0.z, p1.z), og->min_z, og->inv_cd);
  int gz1 = s4_grid_idx(fmaxf(p0.z, p1.z), og->min_z, og->inv_cd);

  for (int gz = gz0; gz <= gz1; gz++) {
    float cell_cz = og->min_z + ((float)gz + 0.5f) * cd - p0.z;
    for (int gx = gx0; gx <= gx1; gx++) {
      /* Clamped triangles can extend beyond the nominal border cell box. */
      if (len_xz > 1.0f && gx > 0 && gx < S4_OCC_GRID_N - 1 &&
          gz > 0 && gz < S4_OCC_GRID_N - 1) {
        float cell_cx = og->min_x + ((float)gx + 0.5f) * cw - p0.x;
        if (fabsf(cell_cx * d.z - cell_cz * d.x) > band)
          continue;
      }
      int c = gz * S4_OCC_GRID_N + gx;
      uint32_t head = og->cell_head[c], cnt = og->cell_count[c];
      for (uint32_t k = 0; k < cnt; k++) {
        uint32_t ti = og->cell_tris[head + k];
        if (stamp[ti] == tag)
          continue;
        stamp[ti] = tag;
        const struct s4_occ_tri *ot = &og->tris[ti];
        if (ot->src_poly == ignore_poly || ot->ymax < seg_ymin || ot->ymin > seg_ymax)
          continue;
        /* Only skip static-mesh lamp fixture geometry immediately surrounding a bulb */
        if (is_point_light && ot->is_prop) {
          float ldx = ot->cx - p1.x, ldy = ot->cy - p1.y, ldz = ot->cz - p1.z;
          if (ldx * ldx + ldy * ldy + ldz * ldz < 14.0f * 14.0f)
            continue;
        }
        float end_pad = (is_point_light && ot->is_prop) ? 10.0f
                      : (is_point_light ? 1.5f : 0.5f);
        float t_max = 1.0f - end_pad * inv_ray_len;
        if (t_max <= t_min)
          continue;

        struct swat3_vec3 h = {
          d.y * ot->e2.z - d.z * ot->e2.y,
          d.z * ot->e2.x - d.x * ot->e2.z,
          d.x * ot->e2.y - d.y * ot->e2.x
        };
        float det = ot->e1.x * h.x + ot->e1.y * h.y + ot->e1.z * h.z;
        if (det > -1e-4f && det < 1e-4f)
          continue;
        float inv_det = 1.0f / det;
        struct swat3_vec3 s = { p0.x - ot->a.x, p0.y - ot->a.y, p0.z - ot->a.z };
        float u = (s.x * h.x + s.y * h.y + s.z * h.z) * inv_det;
        if (u < 0.0f || u > 1.0f)
          continue;
        struct swat3_vec3 q = {
          s.y * ot->e1.z - s.z * ot->e1.y,
          s.z * ot->e1.x - s.x * ot->e1.z,
          s.x * ot->e1.y - s.y * ot->e1.x
        };
        float v = (d.x * q.x + d.y * q.y + d.z * q.z) * inv_det;
        if (v < 0.0f || u + v > 1.0f)
          continue;
        float t = (ot->e2.x * q.x + ot->e2.y * q.y + ot->e2.z * q.z) * inv_det;
        if (t > t_min && t < t_max)
          return 1;
      }
    }
  }
  return 0;
}

static void eval_s4_surface_light(const struct s4_lighting_info *li,
                                  const struct s4_occ_grid *og,
                                  struct swat3_vec3 v, struct swat3_vec3 n,
                                  uint32_t ignore_poly, uint32_t *stamp, uint32_t *cur_ray,
                                  uint8_t *out_r, uint8_t *out_g, uint8_t *out_b)
{
  float hemi = 0.76f + 0.24f * (0.5f + 0.5f * (n.x * 0.30f + n.y * 0.84f + n.z * 0.38f));
  float lr = li->amb_r * hemi * 0.72f;
  float lg = li->amb_g * hemi * 0.72f;
  float lb = li->amb_b * hemi * 0.72f;
  struct swat3_vec3 orig = { v.x + n.x * 1.8f, v.y + n.y * 1.8f, v.z + n.z * 1.8f };

  for (size_t li_idx = 0; li_idx < li->nlights; li_idx++) {
    const struct s4_light *l = &li->lights[li_idx];
    if (l->is_sun) {
      float nd = -(n.x * l->dir.x + n.y * l->dir.y + n.z * l->dir.z);
      if (nd <= 0.02f)
        continue;
      float sun_reach = (og && isfinite(og->scene_diag) && og->scene_diag > 1024.0f)
                      ? og->scene_diag : 16384.0f;
      struct swat3_vec3 sun_pt = {
        orig.x - l->dir.x * sun_reach,
        orig.y - l->dir.y * sun_reach,
        orig.z - l->dir.z * sun_reach
      };
      if (s4_segment_occluded(og, orig, sun_pt, ignore_poly, 0, stamp, cur_ray))
        continue;
      float c = l->intensity * nd * 0.65f;
      lr += c * l->r;
      lg += c * l->g;
      lb += c * l->b;
      continue;
    }
    float dx = l->pos.x - v.x;
    if (fabsf(dx) >= l->radius_in) continue;
    float dy = l->pos.y - v.y;
    if (fabsf(dy) >= l->radius_in) continue;
    float dz = l->pos.z - v.z;
    if (fabsf(dz) >= l->radius_in) continue;
    float d2 = dx * dx + dy * dy + dz * dz;
    float r2 = l->radius_in * l->radius_in;
    if (d2 >= r2)
      continue;
    float dist = sqrtf(d2);
    float nd = (dist > 1.0f) ? ((n.x * dx + n.y * dy + n.z * dz) / dist) : 1.0f;
    if (nd <= 0.02f)
      continue;
    float spot = 1.0f;
    if (l->is_spot && dist > 1.0f) {
      float cos_ang = -(dx * l->dir.x + dy * l->dir.y + dz * l->dir.z) / dist;
      if (cos_ang <= l->cos_outer)
        continue;
      if (cos_ang < l->cos_inner && l->cos_inner > l->cos_outer + 1e-4f)
        spot = (cos_ang - l->cos_outer) / (l->cos_inner - l->cos_outer);
    }
    float lin_att = 1.0f - dist / l->radius_in;
    float att = lin_att * lin_att;
    /* Prevent wall-mounted sconces 4-10" off a wall from blowing out hot patches */
    float near_damp = dist < 36.0f ? (0.45f + 0.55f * (dist / 36.0f)) : 1.0f;
    float c = l->intensity * att * nd * spot * near_damp * 1.18f;
    if (c <= 0.012f)
      continue;
    if (s4_segment_occluded(og, orig, l->pos, ignore_poly, 1, stamp, cur_ray))
      continue;
    lr += c * l->r;
    lg += c * l->g;
    lb += c * l->b;
  }

  /* Smooth filmic shoulder preserving dark SWAT 4 shadow contrast and bright pools */
  lr = (lr * 1.15f) / (1.0f + 0.30f * lr);
  lg = (lg * 1.15f) / (1.0f + 0.30f * lg);
  lb = (lb * 1.15f) / (1.0f + 0.30f * lb);
  int ir = (int)(lr * 255.0f + 0.5f);
  int ig = (int)(lg * 255.0f + 0.5f);
  int ib = (int)(lb * 255.0f + 0.5f);
  if (ir < 10) ir = 10; else if (ir > 255) ir = 255;
  if (ig < 10) ig = 10; else if (ig > 255) ig = 255;
  if (ib < 14) ib = 14; else if (ib > 255) ib = 255;
  *out_r = (uint8_t)ir;
  *out_g = (uint8_t)ig;
  *out_b = (uint8_t)ib;
}

static struct swat3_vec3 closest_pt_on_tri(struct swat3_vec3 p,
                                           struct swat3_vec3 a,
                                           struct swat3_vec3 b,
                                           struct swat3_vec3 c)
{
  struct swat3_vec3 ab = { b.x - a.x, b.y - a.y, b.z - a.z };
  struct swat3_vec3 ac = { c.x - a.x, c.y - a.y, c.z - a.z };
  struct swat3_vec3 ap = { p.x - a.x, p.y - a.y, p.z - a.z };
  float d1 = ab.x * ap.x + ab.y * ap.y + ab.z * ap.z;
  float d2 = ac.x * ap.x + ac.y * ap.y + ac.z * ap.z;
  if (d1 <= 0.0f && d2 <= 0.0f)
    return a;

  struct swat3_vec3 bp = { p.x - b.x, p.y - b.y, p.z - b.z };
  float d3 = ab.x * bp.x + ab.y * bp.y + ab.z * bp.z;
  float d4 = ac.x * bp.x + ac.y * bp.y + ac.z * bp.z;
  if (d3 >= 0.0f && d4 <= d3)
    return b;

  float vc = d1 * d4 - d3 * d2;
  if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
    float v = (d1 - d3 > 1e-6f) ? (d1 / (d1 - d3)) : 0.0f;
    return (struct swat3_vec3){ a.x + v * ab.x, a.y + v * ab.y, a.z + v * ab.z };
  }

  struct swat3_vec3 cp = { p.x - c.x, p.y - c.y, p.z - c.z };
  float d5 = ab.x * cp.x + ab.y * cp.y + ab.z * cp.z;
  float d6 = ac.x * cp.x + ac.y * cp.y + ac.z * cp.z;
  if (d6 >= 0.0f && d5 <= d6)
    return c;

  float vb = d5 * d2 - d1 * d6;
  if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
    float w = (d2 - d6 > 1e-6f) ? (d2 / (d2 - d6)) : 0.0f;
    return (struct swat3_vec3){ a.x + w * ac.x, a.y + w * ac.y, a.z + w * ac.z };
  }

  float va = d3 * d6 - d5 * d4;
  if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
    float denom = (d4 - d3) + (d5 - d6);
    float w = (denom > 1e-6f) ? ((d4 - d3) / denom) : 0.0f;
    return (struct swat3_vec3){
      b.x + w * (c.x - b.x), b.y + w * (c.y - b.y), b.z + w * (c.z - b.z)
    };
  }

  float denom = va + vb + vc;
  if (denom <= 1e-6f)
    return a;
  float inv = 1.0f / denom;
  float v = vb * inv, w = vc * inv;
  return (struct swat3_vec3){
    a.x + ab.x * v + ac.x * w,
    a.y + ab.y * v + ac.y * w,
    a.z + ab.z * v + ac.z * w
  };
}

static struct swat3_vec3 clamp_pt_to_convex_poly(struct swat3_vec3 wp,
                                                 const struct geom_builder *gb,
                                                 const struct swat3_scn_poly *p,
                                                 struct swat3_vec3 n)
{
  (void)n;
  uint32_t c0 = p->first_corner;
  if (p->num_verts < 3u || c0 >= gb->ncorners || p->num_verts > gb->ncorners - c0)
    return wp;
  struct swat3_vec3 a = gb->verts[gb->indices[c0]];
  struct swat3_vec3 best = wp;
  float best_d2 = 1e30f;
  for (uint16_t k = 1u; k + 1u < p->num_verts; k++) {
    struct swat3_vec3 b = gb->verts[gb->indices[c0 + k]];
    struct swat3_vec3 c = gb->verts[gb->indices[c0 + k + 1u]];
    struct swat3_vec3 cp = closest_pt_on_tri(wp, a, b, c);
    float dx = wp.x - cp.x, dy = wp.y - cp.y, dz = wp.z - cp.z;
    float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 < best_d2) {
      best_d2 = d2;
      /* Pull sample slightly inside the winning triangle away from shared wall seams */
      struct swat3_vec3 ctr = {
        (a.x + b.x + c.x) * (1.0f / 3.0f),
        (a.y + b.y + c.y) * (1.0f / 3.0f),
        (a.z + b.z + c.z) * (1.0f / 3.0f)
      };
      float cdx = ctr.x - cp.x, cdy = ctr.y - cp.y, cdz = ctr.z - cp.z;
      float cd_len = sqrtf(cdx * cdx + cdy * cdy + cdz * cdz);
      float pull = (cd_len > 1e-3f) ? fminf(0.12f, 1.25f / cd_len) : 0.0f;
      best = (struct swat3_vec3){
        cp.x + cdx * pull, cp.y + cdy * pull, cp.z + cdz * pull
      };
    }
  }
  return best;
}

static void filter_lightmap_3x3(uint8_t *rgb, int w, int h)
{
  enum { MAX_LM_DIM = 64 };
  if (w < 2 || h < 2 || w > MAX_LM_DIM || h > MAX_LM_DIM)
    return;
  uint8_t tmp[MAX_LM_DIM * MAX_LM_DIM * 3];
  memcpy(tmp, rgb, (size_t)(w * h * 3));
  static const int kw[3][3] = { { 1, 2, 1 }, { 2, 4, 2 }, { 1, 2, 1 } };
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      int sr = 0, sg = 0, sb = 0;
      for (int dy = -1; dy <= 1; dy++) {
        int yy = y + dy;
        if (yy < 0) yy = 0; else if (yy >= h) yy = h - 1;
        for (int dx = -1; dx <= 1; dx++) {
          int xx = x + dx;
          if (xx < 0) xx = 0; else if (xx >= w) xx = w - 1;
          int wt = kw[dy + 1][dx + 1];
          const uint8_t *p = tmp + (yy * w + xx) * 3;
          sr += (int)p[0] * wt;
          sg += (int)p[1] * wt;
          sb += (int)p[2] * wt;
        }
      }
      uint8_t *dst = rgb + (y * w + x) * 3;
      dst[0] = (uint8_t)((sr + 8) >> 4);
      dst[1] = (uint8_t)((sg + 8) >> 4);
      dst[2] = (uint8_t)((sb + 8) >> 4);
    }
  }
}

static void bake_s4_poly(struct geom_builder *gb, size_t nbsp_polys,
                         const struct s4_lighting_info *li, const struct s4_occ_grid *og,
                         const size_t *lm_off, uint8_t *lm_buf, size_t pi,
                         uint32_t *stamp, uint32_t *cur_ray)
{
  struct swat3_scn_poly *p = &gb->polys[pi];
  struct swat3_vec3 n = (p->plane_idx < gb->nplanes)
      ? (struct swat3_vec3){ gb->planes[p->plane_idx].nx,
                             gb->planes[p->plane_idx].ny,
                             gb->planes[p->plane_idx].nz }
      : (struct swat3_vec3){ 0.0f, 1.0f, 0.0f };

  if (lm_buf && lm_off && pi < nbsp_polys && p->lmap_w >= 2u && p->lmap_h >= 2u) {
    uint32_t c0 = p->first_corner;
    struct swat3_vec3 p0 = gb->verts[gb->indices[c0]];
    float su0 = gb->uvs[c0].u * (float)p->tex_w, sv0 = gb->uvs[c0].v * (float)p->tex_h;
    float best_det = 0.0f;
    uint16_t bk = 1u;
    for (uint16_t k = 1u; k + 1u < p->num_verts; k++) {
      float dsu1 = gb->uvs[c0 + k].u * (float)p->tex_w - su0;
      float dsv1 = gb->uvs[c0 + k].v * (float)p->tex_h - sv0;
      float dsu2 = gb->uvs[c0 + k + 1u].u * (float)p->tex_w - su0;
      float dsv2 = gb->uvs[c0 + k + 1u].v * (float)p->tex_h - sv0;
      float det = dsu1 * dsv2 - dsu2 * dsv1;
      if (fabsf(det) > fabsf(best_det)) {
        best_det = det;
        bk = k;
      }
    }
    struct swat3_vec3 p1 = gb->verts[gb->indices[c0 + bk]];
    struct swat3_vec3 p2 = gb->verts[gb->indices[c0 + bk + 1u]];
    float dsu1 = gb->uvs[c0 + bk].u * (float)p->tex_w - su0;
    float dsv1 = gb->uvs[c0 + bk].v * (float)p->tex_h - sv0;
    float dsu2 = gb->uvs[c0 + bk + 1u].u * (float)p->tex_w - su0;
    float dsv2 = gb->uvs[c0 + bk + 1u].v * (float)p->tex_h - sv0;
    float inv_det = 1.0f / best_det;
    struct swat3_vec3 dp_u = {
      ((p1.x - p0.x) * dsv2 - (p2.x - p0.x) * dsv1) * inv_det,
      ((p1.y - p0.y) * dsv2 - (p2.y - p0.y) * dsv1) * inv_det,
      ((p1.z - p0.z) * dsv2 - (p2.z - p0.z) * dsv1) * inv_det
    };
    struct swat3_vec3 dp_v = {
      ((p2.x - p0.x) * dsu1 - (p1.x - p0.x) * dsu2) * inv_det,
      ((p2.y - p0.y) * dsu1 - (p1.y - p0.y) * dsu2) * inv_det,
      ((p2.z - p0.z) * dsu1 - (p1.z - p0.z) * dsu2) * inv_det
    };

    uint8_t *patch = lm_buf + lm_off[pi];
    int lw = (int)p->lmap_w, lh = (int)p->lmap_h;
    for (int iy = 0; iy < lh; iy++) {
      float sv = p->v_off + ((float)iy + 0.5f) * 16.0f - sv0;
      for (int ix = 0; ix < lw; ix++) {
        float su = p->u_off + ((float)ix + 0.5f) * 16.0f - su0;
        struct swat3_vec3 wp = {
          p0.x + dp_u.x * su + dp_v.x * sv,
          p0.y + dp_u.y * su + dp_v.y * sv,
          p0.z + dp_u.z * su + dp_v.z * sv
        };
        wp = clamp_pt_to_convex_poly(wp, gb, p, n);
        uint8_t *tx = patch + (iy * lw + ix) * 3;
        eval_s4_surface_light(li, og, wp, n, (uint32_t)pi, stamp, cur_ray, &tx[0], &tx[1], &tx[2]);
      }
    }
    filter_lightmap_3x3(patch, lw, lh);
    p->lightmap_rgb = patch;
  } else {
    p->lmap_w = p->lmap_h = 0u;
    p->lightmap_rgb = NULL;
  }

  uint32_t avg_r = 0, avg_g = 0, avg_b = 0;
  for (uint16_t k = 0; k < p->num_verts; k++) {
    uint32_t ci = p->first_corner + (uint32_t)k;
    if (ci >= gb->ncorners)
      break;
    if (gb->has_smi && gb->has_smi[ci]) {
      uint32_t ck = gb->crgba[ci];
      avg_r += (ck >> 24) & 0xffu;
      avg_g += (ck >> 16) & 0xffu;
      avg_b += (ck >> 8)  & 0xffu;
      continue;
    }
    uint32_t vi = gb->indices[ci];
    if (vi >= gb->nverts)
      continue;
    uint8_t ir = 48u, ig = 48u, ib = 52u;
    eval_s4_surface_light(li, og, gb->verts[vi], n, (uint32_t)pi, stamp, cur_ray, &ir, &ig, &ib);
    /* Scale down slightly for corner_rgba's 1.25x shader boost */
    ir = (uint8_t)((unsigned)ir * 204u / 255u);
    ig = (uint8_t)((unsigned)ig * 204u / 255u);
    ib = (uint8_t)((unsigned)ib * 204u / 255u);
    gb->crgba[ci] = ((uint32_t)ir << 24) | ((uint32_t)ig << 16) |
                    ((uint32_t)ib << 8) | (uint32_t)p->alpha;
    avg_r += ir;
    avg_g += ig;
    avg_b += ib;
  }
  if (p->num_verts > 0) {
    p->vcolor_rgba[0] = (uint8_t)(avg_r / p->num_verts);
    p->vcolor_rgba[1] = (uint8_t)(avg_g / p->num_verts);
    p->vcolor_rgba[2] = (uint8_t)(avg_b / p->num_verts);
    p->vcolor_rgba[3] = p->alpha;
  }
}

#if !defined(_WIN32)
struct s4_bake_queue {
  struct geom_builder *gb;
  size_t nbsp_polys;
  const struct s4_lighting_info *li;
  const struct s4_occ_grid *og;
  const size_t *lm_off;
  uint8_t *lm_buf;
  pthread_mutex_t mutex;
  size_t next_pi;
};

struct s4_bake_worker {
  struct s4_bake_queue *queue;
  uint32_t *stamp;
  uint32_t cur_ray;
};

static void *bake_s4_worker(void *arg)
{
  struct s4_bake_worker *worker = arg;
  struct s4_bake_queue *queue = worker->queue;
  size_t npolys = queue->gb->npolys;
  for (;;) {
    pthread_mutex_lock(&queue->mutex);
    size_t start = queue->next_pi;
    queue->next_pi += 64u;
    pthread_mutex_unlock(&queue->mutex);
    if (start >= npolys)
      break;
    size_t end = start + 64u;
    if (end > npolys)
      end = npolys;
    for (size_t pi = start; pi < end; pi++) {
      bake_s4_poly(queue->gb, queue->nbsp_polys, queue->li, queue->og,
                   queue->lm_off, queue->lm_buf, pi, worker->stamp, &worker->cur_ray);
    }
  }
  return NULL;
}
#endif

static void bake_s4_lighting(struct geom_builder *gb, size_t nbsp_polys,
                             struct swat3_scn_submodel *doors, uint32_t ndoors,
                             const struct s4_lighting_info *li,
                             uint8_t **out_lm_data)
{
  if (!gb || !li || gb->npolys == 0u || gb->ncorners == 0u)
    return;

  for (size_t ci = 0; ci < gb->ncorners; ci++) {
    if (!isfinite(gb->uvs[ci].u)) gb->uvs[ci].u = 0.0f;
    if (!isfinite(gb->uvs[ci].v)) gb->uvs[ci].v = 0.0f;
  }
  for (size_t pi = 0; pi < gb->npolys; pi++) {
    if (!isfinite(gb->polys[pi].u_off)) gb->polys[pi].u_off = 0.0f;
    if (!isfinite(gb->polys[pi].v_off)) gb->polys[pi].v_off = 0.0f;
  }

  struct s4_occ_grid og;
  if (s4_occ_grid_build(gb, nbsp_polys, &og) != 0)
    memset(&og, 0, sizeof og);

  enum { MAX_BAKE_THREADS = 4 };
  uint32_t *stamps[MAX_BAKE_THREADS] = { NULL };
  uint32_t cur_ray = 0u;
  if (og.ntris) {
    stamps[0] = calloc(og.ntris, sizeof *stamps[0]);
    if (!stamps[0])
      s4_occ_grid_free(&og);
  }

  /* 1) Size and allocate 2D lightmaps for BSP world surfaces (0 .. nbsp_polys-1). */
  size_t *lm_off = nbsp_polys ? calloc(nbsp_polys, sizeof *lm_off) : NULL;
  size_t total_lm_bytes = 0;
  if (lm_off) {
    for (size_t pi = 0; pi < nbsp_polys && pi < gb->npolys; pi++) {
      struct swat3_scn_poly *p = &gb->polys[pi];
      if (p->num_verts < 3u || p->alpha < 180u || icontains(p->tex_name, "sky") ||
          p->first_corner > gb->ncorners || p->num_verts > gb->ncorners - p->first_corner)
        continue;
      float umin = 1e30f, umax = -1e30f, vmin = 1e30f, vmax = -1e30f;
      struct swat3_vec3 pmin = { 1e30f, 1e30f, 1e30f }, pmax = { -1e30f, -1e30f, -1e30f };
      for (uint16_t k = 0; k < p->num_verts; k++) {
        uint32_t ci = p->first_corner + k;
        struct swat3_vec2 uv = gb->uvs[ci];
        struct swat3_vec3 vp = gb->verts[gb->indices[ci]];
        if (uv.u < umin) umin = uv.u;
        if (uv.u > umax) umax = uv.u;
        if (uv.v < vmin) vmin = uv.v;
        if (uv.v > vmax) vmax = uv.v;
        if (vp.x < pmin.x) pmin.x = vp.x;
        if (vp.y < pmin.y) pmin.y = vp.y;
        if (vp.z < pmin.z) pmin.z = vp.z;
        if (vp.x > pmax.x) pmax.x = vp.x;
        if (vp.y > pmax.y) pmax.y = vp.y;
        if (vp.z > pmax.z) pmax.z = vp.z;
      }
      float span_u = umax - umin, span_v = vmax - vmin;
      if (!isfinite(span_u) || !isfinite(span_v) || span_u < 1e-4f || span_v < 1e-4f)
        continue;
      float world_diag = sqrtf((pmax.x - pmin.x) * (pmax.x - pmin.x) +
                               (pmax.y - pmin.y) * (pmax.y - pmin.y) +
                               (pmax.z - pmin.z) * (pmax.z - pmin.z));
      if (!isfinite(world_diag) || world_diag < 1.0f)
        continue;
      /* Aim for ~10" per lightmap texel while guaranteeing full UV span <= 64x64 */
      float target_texels = fminf(56.0f, fmaxf(4.0f, world_diag * (1.0f / 10.0f)));
      float tw_raw = floorf(target_texels * 16.0f / span_u);
      float th_raw = floorf(target_texels * 16.0f / span_v);
      float tw_f = isfinite(tw_raw) ? fminf(1024.0f, fmaxf(1.0f, tw_raw)) : 128.0f;
      float th_f = isfinite(th_raw) ? fminf(1024.0f, fmaxf(1.0f, th_raw)) : 128.0f;
      p->tex_w = (uint16_t)tw_f;
      p->tex_h = (uint16_t)th_f;
      float u_off = 0.0f, v_off = 0.0f, lw_f = 0.0f, lh_f = 0.0f;
      while (p->tex_w >= 1u) {
        float su_min = umin * (float)p->tex_w, su_max = umax * (float)p->tex_w;
        if (!isfinite(su_min) || !isfinite(su_max))
          break;
        u_off = floorf(su_min * (1.0f / 16.0f)) * 16.0f;
        lw_f = ceilf((su_max - u_off) * (1.0f / 16.0f)) + 1.0f;
        if (!isfinite(u_off) || !isfinite(lw_f) || lw_f <= 64.0f || p->tex_w == 1u)
          break;
        p->tex_w = (uint16_t)((p->tex_w > 2u) ? (p->tex_w / 2u) : 1u);
      }
      while (p->tex_h >= 1u) {
        float sv_min = vmin * (float)p->tex_h, sv_max = vmax * (float)p->tex_h;
        if (!isfinite(sv_min) || !isfinite(sv_max))
          break;
        v_off = floorf(sv_min * (1.0f / 16.0f)) * 16.0f;
        lh_f = ceilf((sv_max - v_off) * (1.0f / 16.0f)) + 1.0f;
        if (!isfinite(v_off) || !isfinite(lh_f) || lh_f <= 64.0f || p->tex_h == 1u)
          break;
        p->tex_h = (uint16_t)((p->tex_h > 2u) ? (p->tex_h / 2u) : 1u);
      }
      if (!isfinite(u_off) || !isfinite(v_off) || !isfinite(lw_f) || !isfinite(lh_f) ||
          lw_f < 1.0f || lh_f < 1.0f || lw_f > 64.0f || lh_f > 64.0f)
        continue;
      if (lw_f < 2.0f) lw_f = 2.0f;
      if (lh_f < 2.0f) lh_f = 2.0f;
      int lw = (int)lw_f;
      int lh = (int)lh_f;

      /* Verify invertible UV->world Jacobian before reserving lightmap storage */
      uint32_t c0 = p->first_corner;
      float su0 = gb->uvs[c0].u * (float)p->tex_w, sv0 = gb->uvs[c0].v * (float)p->tex_h;
      float best_det = 0.0f;
      for (uint16_t k = 1u; k + 1u < p->num_verts; k++) {
        float dsu1 = gb->uvs[c0 + k].u * (float)p->tex_w - su0;
        float dsv1 = gb->uvs[c0 + k].v * (float)p->tex_h - sv0;
        float dsu2 = gb->uvs[c0 + k + 1u].u * (float)p->tex_w - su0;
        float dsv2 = gb->uvs[c0 + k + 1u].v * (float)p->tex_h - sv0;
        float det = dsu1 * dsv2 - dsu2 * dsv1;
        if (fabsf(det) > fabsf(best_det))
          best_det = det;
      }
      if (fabsf(best_det) < 1e-2f)
        continue;

      size_t patch_bytes = (size_t)lw * (size_t)lh * 3u;
      if (total_lm_bytes > SIZE_MAX - patch_bytes)
        continue;
      p->u_off = u_off;
      p->v_off = v_off;
      p->lmap_w = (uint16_t)lw;
      p->lmap_h = (uint16_t)lh;
      lm_off[pi] = total_lm_bytes;
      total_lm_bytes += patch_bytes;
    }
  }

  uint8_t *lm_buf = (total_lm_bytes > 0u && out_lm_data) ? malloc(total_lm_bytes) : NULL;
  if (out_lm_data)
    *out_lm_data = lm_buf;

  /* 2) Bake 2D ray-shadowed lightmaps + fallback corner colors across world & meshes. */
  size_t next_pi = 0u;
#if !defined(_WIN32)
  long ncpu = gb->npolys >= 2048u ? sysconf(_SC_NPROCESSORS_ONLN) : 1;
  if (ncpu > 1) {
    size_t nthreads = ncpu < MAX_BAKE_THREADS ? (size_t)ncpu : MAX_BAKE_THREADS;
    size_t i = 1u;
    for (; i < nthreads && og.ntris; i++) {
      stamps[i] = calloc(og.ntris, sizeof *stamps[i]);
      if (!stamps[i])
        break;
    }

    struct s4_bake_queue queue = {
      .gb = gb, .nbsp_polys = nbsp_polys, .li = li, .og = &og,
      .lm_off = lm_off, .lm_buf = lm_buf
    };
    if ((!og.ntris || i == nthreads) && pthread_mutex_init(&queue.mutex, NULL) == 0) {
      pthread_t threads[MAX_BAKE_THREADS - 1];
      struct s4_bake_worker workers[MAX_BAKE_THREADS] = { 0 };
      size_t started = 0u;
      for (i = 1u; i < nthreads; i++) {
        workers[i] = (struct s4_bake_worker){ .queue = &queue, .stamp = stamps[i] };
        if (pthread_create(&threads[started], NULL, bake_s4_worker, &workers[i]) != 0)
          break;
        started++;
      }
      workers[0] = (struct s4_bake_worker){ .queue = &queue, .stamp = stamps[0] };
      bake_s4_worker(&workers[0]);
      cur_ray = workers[0].cur_ray;
      for (i = 0u; i < started; i++)
        pthread_join(threads[i], NULL);
      pthread_mutex_destroy(&queue.mutex);
      next_pi = gb->npolys;
    } else {
      for (i = 1u; i < nthreads; i++) {
        free(stamps[i]);
        stamps[i] = NULL;
      }
    }
  }
#endif
  for (size_t pi = next_pi; pi < gb->npolys; pi++)
    bake_s4_poly(gb, nbsp_polys, li, &og, lm_off, lm_buf, pi, stamps[0], &cur_ray);

  /* 3) Shade interactive door submodels so doors sit naturally in doorway light. */
  for (uint32_t d = 0; d < ndoors && doors; d++) {
    struct swat3_scn_submodel *sm = &doors[d];
    for (uint32_t f = 0; f < sm->npolys; f++) {
      struct swat3_scn_poly *dp = &sm->polys[f];
      struct swat3_vec3 dn = (dp->plane_idx < sm->nplanes)
          ? (struct swat3_vec3){ sm->planes[dp->plane_idx].nx,
                                 sm->planes[dp->plane_idx].ny,
                                 sm->planes[dp->plane_idx].nz }
          : (struct swat3_vec3){ 0.0f, 1.0f, 0.0f };
      uint32_t ar = 0, ag = 0, ab = 0;
      for (uint16_t k = 0; k < dp->num_verts; k++) {
        uint32_t ci = dp->first_corner + k;
        if (ci >= sm->ncorners || sm->indices[ci] >= sm->nverts)
          continue;
        uint8_t ir = 64u, ig = 64u, ib = 68u;
        eval_s4_surface_light(li, &og, sm->verts[sm->indices[ci]], dn, UINT32_MAX,
                              stamps[0], &cur_ray, &ir, &ig, &ib);
        ir = (uint8_t)((unsigned)ir * 204u / 255u);
        ig = (uint8_t)((unsigned)ig * 204u / 255u);
        ib = (uint8_t)((unsigned)ib * 204u / 255u);
        sm->corner_rgba[ci] = ((uint32_t)ir << 24) | ((uint32_t)ig << 16) |
                              ((uint32_t)ib << 8) | 0xffu;
        ar += ir; ag += ig; ab += ib;
      }
      if (dp->num_verts > 0) {
        dp->vcolor_rgba[0] = (uint8_t)(ar / dp->num_verts);
        dp->vcolor_rgba[1] = (uint8_t)(ag / dp->num_verts);
        dp->vcolor_rgba[2] = (uint8_t)(ab / dp->num_verts);
      }
    }
  }

  for (size_t i = 0u; i < MAX_BAKE_THREADS; i++)
    free(stamps[i]);
  free(lm_off);
  s4_occ_grid_free(&og);
}

/* ---- Main .s4m Mission Loader -------------------------------------------- */

static int add_spawner(struct swat4_s4m_mission *out, size_t *cap,
                       struct swat4_spawner_point sp)
{
  if (out->nspawners == *cap) {
    size_t nc = *cap ? *cap * 2u : 32u;
    struct swat4_spawner_point *ns = realloc(out->spawners, nc * sizeof *ns);
    if (!ns) return -1;
    out->spawners = ns;
    *cap = nc;
  }
  out->spawners[out->nspawners++] = sp;
  return 0;
}

static int add_roster(struct swat4_s4m_mission *out, size_t *cap,
                      const struct swat4_roster_group *rg)
{
  if (out->nrosters == *cap) {
    size_t nc = *cap ? *cap * 2u : 16u;
    struct swat4_roster_group *nr = realloc(out->rosters, nc * sizeof *nr);
    if (!nr) return -1;
    out->rosters = nr;
    *cap = nc;
  }
  out->rosters[out->nrosters++] = *rg;
  return 0;
}

static const char *const k_s4_arch_kw[] = {
  "stair", "step", "ramp", "catwalk", "bridge", "platform", "porch",
  "balcony", "sidewalk", "curb", "walkway", "floor", "ground",
  "terrain", "landing", "deck", "roof", "road", "street",
  "firescape", "fireescape", "elevator", "scaffold", "terrace",
  "mezzanine", "staircase", "stairway", "overpass", "gangway",
  "veranda", "pavement", "plank", "grate", "ledge",
  "patio", "dock", "corridor", "hall", "entry", "lobby", "garage",
  "tunnel", "subway", "archway", "swatvan", "trailer", "cave", "stoop"
};

static const char *const k_s4_frame_kw[] = { "doorframe", "jamb" };

static const char *const k_s4_noclip_kw[] = {
  "frame", "trim", "molding", "chair", "stool",
  "broom", "mop", "bottle", "cup", "plate",
  "fryingpan", "saucepan", "flowerpot", "teapot",
  "bowl", "cloth", "towel", "curtain", "blind", "plant", "bush",
  "shrub", "sign", "poster", "picture", "paint", "clock", "light",
  "lamp", "sconce", "bulb", "fluor", "switch", "outlet", "phone",
  "wire", "cord", "cable", "pipe", "duct", "vent", "debris", "paper",
  "book", "carton", "bag", "hose", "cone"
};

static int s4_matches_any_kw(const char *s, const char *const *kws, size_t nkw)
{
  if (!s || !*s)
    return 0;
  for (size_t k = 0; k < nkw; k++) {
    if (icontains(s, kws[k]))
      return 1;
  }
  return 0;
}

static int s4_sm_is_arch(const struct actor_props *ap, const char *mname,
                         const struct swat4_usx_mesh *sm)
{
  const size_t nkw = sizeof(k_s4_arch_kw) / sizeof(k_s4_arch_kw[0]);
  if (s4_matches_any_kw(mname, k_s4_arch_kw, nkw))
    return 1;
  for (size_t si = 0; si < ap->nskins; si++) {
    if (s4_matches_any_kw(ap->skins[si], k_s4_arch_kw, nkw))
      return 1;
  }
  if (sm) {
    for (size_t si = 0; si < sm->nsections; si++) {
      if (s4_matches_any_kw(sm->sections[si].material_name, k_s4_arch_kw, nkw))
        return 1;
    }
  }
  return 0;
}

static void emit_s4_static_mesh_actor(const struct swat4_ue2_pkg *pkg,
                                      const struct actor_props *ap,
                                      const struct swat4_usx_mesh *sm,
                                      const char *mname,
                                      struct geom_builder *gb,
                                      const struct s4_cell_bounds *bounds,
                                      uint32_t ncells)
{
  if (!sm || sm->nverts == 0 || sm->nindices < 3u || sm->nindices / 3u > 25000u ||
      gb->npolys + sm->nindices / 3u > SWAT4_MAX_WORLD_POLYS)
    return;

  uint32_t sm_cell = UINT32_MAX;
  struct swat3_vec3 *world_pos = malloc(sm->nverts * sizeof *world_pos);
  if (world_pos) {
    struct swat3_vec3 sm_min = { INFINITY, INFINITY, INFINITY };
    struct swat3_vec3 sm_max = { -INFINITY, -INFINITY, -INFINITY };
    int finite_bounds = 1;
    for (size_t i = 0; i < sm->nverts; i++) {
      struct swat3_vec3 p =
          apply_ue2_xfm(sm->pos[i], ap->rot, ap->draw_scale, ap->scale3d, ap->loc);
      world_pos[i] = p;
      if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z))
        finite_bounds = 0;
      expand_bounds(&sm_min, &sm_max, p);
    }

    double best_volume = INFINITY;
    for (uint32_t c = 0; finite_bounds && c < ncells; c++) {
      if (!bounds->cell_has_bounds[c])
        continue;
      struct swat3_vec3 min = bounds->cell_bmin[c], max = bounds->cell_bmax[c];
      if (sm_min.x >= min.x - 12.0f && sm_max.x <= max.x + 12.0f &&
          sm_min.y >= min.y - 12.0f && sm_max.y <= max.y + 12.0f &&
          sm_min.z >= min.z - 12.0f && sm_max.z <= max.z + 12.0f) {
        double volume = ((double)max.x - min.x) * ((double)max.y - min.y) *
                        ((double)max.z - min.z);
        if (volume < best_volume) {
          best_volume = volume;
          sm_cell = c;
        }
      }
    }
  }

  const size_t n_akw = sizeof(k_s4_arch_kw) / sizeof(k_s4_arch_kw[0]);
  const size_t n_nkw = sizeof(k_s4_noclip_kw) / sizeof(k_s4_noclip_kw[0]);
  const size_t n_fkw = sizeof(k_s4_frame_kw) / sizeof(k_s4_frame_kw[0]);
  uint32_t *smi_cols = decode_smi_colors(pkg, ap->smi_ref, sm->nverts);
  int is_arch_mesh = s4_matches_any_kw(mname, k_s4_arch_kw, n_akw);
  int actor_noclip =
      (ap->has_collide_actors && !ap->b_collide_actors) ||
      (ap->has_block_actors && !ap->b_block_actors);
  int actor_blocks = !actor_noclip && ap->has_block_actors && ap->b_block_actors;
  int kw_noclip_mesh = s4_matches_any_kw(mname, k_s4_frame_kw, n_fkw) ||
                       (!actor_blocks && s4_matches_any_kw(mname, k_s4_noclip_kw, n_nkw));
  size_t nsec = sm->nsections ? sm->nsections : 1u;
  float bx0 = 1e30f, by0 = 1e30f, bz0 = 1e30f, bx1 = -1e30f, by1 = -1e30f, bz1 = -1e30f; int has_solid_prop = 0;
  for (size_t si = 0; si < nsec; si++) {
    uint16_t first = sm->nsections ? sm->sections[si].first_index : 0u;
    uint16_t faces = sm->nsections ? sm->sections[si].num_faces
                                   : (uint16_t)(sm->nindices / 3u);
    const char *mtex = (si < ap->nskins && ap->skins[si][0])
                     ? ap->skins[si]
                     : (sm->nsections ? sm->sections[si].material_name : "");
    if (!mtex || !*mtex || ieq(mtex, "None")) {
      const char *sib = NULL;
      for (size_t sj = 0; sj < ap->nskins && !sib; sj++) {
        if (ap->skins[sj][0] && !ieq(ap->skins[sj], "None"))
          sib = ap->skins[sj];
      }
      for (size_t sj = 0; sj < sm->nsections && !sib; sj++) {
        if (sm->sections[sj].material_name[0] &&
            !ieq(sm->sections[sj].material_name, "None"))
          sib = sm->sections[sj].material_name;
      }
      if (sib) {
        mtex = sib;
      } else if (icontains(mname, "collision") || icontains(mname, "block") ||
                 icontains(mname, "clip") || icontains(mname, "trigger") ||
                 icontains(mname, "nodraw") || icontains(mname, "portal")) {
        continue;
      } else {
        mtex = "MetalShaders.ms_ultra_dull_shader";
      }
    }
    int sec_arch = is_arch_mesh || s4_matches_any_kw(mtex, k_s4_arch_kw, n_akw);
    int sec_noclip = kw_noclip_mesh ||
                     (!actor_blocks && s4_matches_any_kw(mtex, k_s4_frame_kw, n_fkw)) ||
                     (!actor_blocks && !is_arch_mesh && s4_matches_any_kw(mtex, k_s4_noclip_kw, n_nkw)) ||
                     (!sec_arch && actor_noclip);
    uint16_t sm_flags = 0u;
    if (!sec_arch) sm_flags |= SWAT3_SCN_SURFACE_PROP;
    if (sec_noclip) sm_flags |= SWAT3_SCN_SURFACE_NOCLIP;
    uint8_t sm_alpha =
        (mtex && icontains(mtex, "glass") &&
         !icontains(mtex, "frame") && !icontains(mtex, "trim") &&
         !icontains(mtex, "car_"))
            ? 180u
            : 255u;
    for (uint16_t f = 0; f < faces; f++) {
      size_t bi = (size_t)first + (size_t)f * 3u;
      if (bi + 2u >= sm->nindices) break;
      uint16_t i0 = sm->indices[bi], i1 = sm->indices[bi + 1u], i2 = sm->indices[bi + 2u];
      if (i0 >= sm->nverts || i1 >= sm->nverts || i2 >= sm->nverts) continue;
      float det = ap->draw_scale * ap->scale3d[0] * ap->scale3d[1] * ap->scale3d[2];
      uint16_t ord[3];
      if (det < 0.0f) { ord[0] = i0; ord[1] = i1; ord[2] = i2; }
      else { ord[0] = i2; ord[1] = i1; ord[2] = i0; }
      struct swat3_vec3 tv[3];
      struct swat3_vec2 tuv[3];
      uint32_t tcol[3];
      for (int k = 0; k < 3; k++) {
        tv[k] = world_pos ? world_pos[ord[k]]
                          : apply_ue2_xfm(sm->pos[ord[k]], ap->rot, ap->draw_scale, ap->scale3d, ap->loc);
        tuv[k] = sm->uv[ord[k]];
        if (smi_cols) tcol[k] = smi_cols[ord[k]];
        if ((sm_flags & SWAT3_SCN_SURFACE_PROP) && !(sm_flags & SWAT3_SCN_SURFACE_NOCLIP)) {
          if (tv[k].x < bx0) bx0 = tv[k].x;
          if (tv[k].y < by0) by0 = tv[k].y;
          if (tv[k].z < bz0) bz0 = tv[k].z;
          if (tv[k].x > bx1) bx1 = tv[k].x;
          if (tv[k].y > by1) by1 = tv[k].y;
          if (tv[k].z > bz1) bz1 = tv[k].z;
          has_solid_prop = 1;
        }
      }
      (void)geom_add_poly_vcol(gb, tv, tuv, smi_cols ? tcol : NULL,
                               3u, mtex, sm_cell, sm_alpha, sm_flags);
    }
  }
  if (has_solid_prop) {
    float dx = bx1 - bx0, dy = by1 - by0, dz = bz1 - bz0;
    if (dx >= 8.0f && dx <= 150.0f && dz >= 8.0f && dz <= 150.0f &&
        dy >= 12.0f && dy <= 115.0f) {
      if (gb->nprop_boxes == gb->cap_prop_boxes) {
        uint32_t nc = gb->cap_prop_boxes ? gb->cap_prop_boxes * 2u : 64u;
        struct swat3_prop_box *nb = realloc(gb->prop_boxes, (size_t)nc * sizeof *nb);
        if (nb) { gb->prop_boxes = nb; gb->cap_prop_boxes = nc; }
      }
      if (gb->nprop_boxes < gb->cap_prop_boxes)
        gb->prop_boxes[gb->nprop_boxes++] = (struct swat3_prop_box){bx0, bx1, by0, by1, bz0, bz1};
    }
  }
  free(smi_cols);
  free(world_pos);
}

int swat4_s4m_load_mission(const char *install_root,
                           const struct swat4_mission_info *info,
                           int include_static_meshes,
                           struct swat4_s4m_mission *out)
{
  if (!install_root || !*install_root || !info || !info->map_path[0] || !out)
    return -1;
  memset(out, 0, sizeof *out);
  copy_str(out->map_name, sizeof out->map_name, info->map_name);
  copy_str(out->title, sizeof out->title,
           info->friendly_name[0] ? info->friendly_name : info->map_name);
  out->nobjectives = info->nobjectives;
  if (info->nobjectives > 0)
    memcpy(out->objectives, info->objectives,
           info->nobjectives * sizeof out->objectives[0]);

  struct swat4_ue2_pkg pkg = {0};
  if (swat4_ue2_open_file(info->map_path, &pkg) != 0)
    return -1;

  size_t best_m = SIZE_MAX, best_sz = 0;
  for (size_t i = 0; i < pkg.nexports; i++) {
    const char *cn = swat4_ue2_export_class(&pkg, i);
    if (cn && ieq(cn, "Model") && pkg.exports[i].serial_size > 0 &&
        (size_t)pkg.exports[i].serial_size > best_sz) {
      best_sz = (size_t)pkg.exports[i].serial_size;
      best_m = i;
    }
  }
  if (best_m == SIZE_MAX) {
    swat4_ue2_close(&pkg);
    return -1;
  }

  struct geom_builder gb = {0};
  struct ent_builder eb = {0};
  struct swat3_scn_portal *portals = NULL;
  size_t nportals = 0;
  struct swat3_vec3 zone_centers[SWAT4_SA_MAX_CELLS];
  uint32_t zone_counts[SWAT4_SA_MAX_CELLS];
  struct s4_cell_bounds bounds;
  uint32_t ncells = 0;

  if (load_world_bsp(install_root, &pkg, best_m, &gb, &portals, &nportals,
                     zone_centers, zone_counts, &ncells, &bounds) != 0) {
    geom_free(&gb);
    swat4_ue2_close(&pkg);
    return -1;
  }
  const size_t nbsp_polys = gb.npolys;

  /* Extract actors & rosters. */
  static const struct {
    const char *roster_class, *spawn_class;
  } mp_kinds[] = {
    {"BombRoster", "mp_bomb_spawn"},
    {"VIPGoalRoster", "mp_vip_goal"},
    {"SmashAndGrabCaseRoster", "mp_case_spawn"},
    {"SmashAndGrabGoalRoster", "mp_case_goal"}
  };
  struct {
    char (*names)[64];
    size_t count, cap;
  } mp_groups[sizeof mp_kinds / sizeof mp_kinds[0]] = {0};
  struct {
    char group[64];
    struct swat3_vec3 pos;
  } *mp_spawners = NULL;
  size_t nmp_spawners = 0, mp_spawners_cap = 0;
  struct swat4_s4m_entrypoint mp_start = {0};
  int mp_start_team = -1;
  struct sm_cache *smc = calloc(1, sizeof *smc);
  size_t sp_cap = 0, rg_cap = 0;
  size_t first_secondary_start = SIZE_MAX;
  struct s4_lighting_info *lighting = calloc(1, sizeof *lighting);
  struct s4_door_class_def *door_defs = calloc(S4_DOOR_CLASS_MAX, sizeof *door_defs);
  struct s4_door_build_info *door_builds = calloc(SWAT4_SA_MAX_DOORS, sizeof *door_builds);
  size_t *deferred_sm = pkg.nexports ? calloc(pkg.nexports, sizeof *deferred_sm) : NULL;
  size_t ndef_sm = 0u;
  size_t ndoor_defs = 0;
  if (!smc || !lighting || !door_defs || !door_builds || (pkg.nexports && !deferred_sm))
    goto fail_alloc;
  smc->root = install_root;
  smc->map_pkg = &pkg;
  collect_lights_and_zones(&pkg, out->map_name, lighting);
  scan_door_uclasses_pkg(install_root, "SwatDesignerClasses", door_defs, &ndoor_defs, S4_DOOR_CLASS_MAX);
  scan_door_uclasses_pkg(install_root, "SwatDesignerClasses2", door_defs, &ndoor_defs, S4_DOOR_CLASS_MAX);

  /* 1) worldspawn entity first */
  size_t ws_e = 0;
  if (ent_begin(&eb, 0, &ws_e) != 0 ||
      ent_kv(&eb, ws_e, "classname", "worldspawn") != 0 ||
      ent_kv(&eb, ws_e, "message", out->title) != 0 ||
      ent_kv(&eb, ws_e, "sky", lighting->skybox) != 0)
    goto fail_alloc;

  /* 2) cell entities for SA zone IDs (per-cell light evaluation!) */
  for (uint32_t c = 0; c < ncells; c++) {
    size_t ce = 0;
    char cname[32], cidx[16], corg[64];
    const char *cell_ll = "1", *cell_fl = "0";
    compute_cell_light_props(lighting, zone_centers[c], &cell_ll, &cell_fl);
    snprintf(cname, sizeof cname, "zone_%u", c);
    snprintf(cidx, sizeof cidx, "%u", c);
    snprintf(corg, sizeof corg, "%.2f %.2f %.2f",
             (double)zone_centers[c].x, (double)zone_centers[c].y, (double)zone_centers[c].z);
    if (ent_begin(&eb, 0, &ce) != 0 ||
        ent_kv(&eb, ce, "classname", "cell") != 0 ||
        ent_kv(&eb, ce, "targetname", cname) != 0 ||
        ent_kv(&eb, ce, "cell_index", cidx) != 0 ||
        ent_kv(&eb, ce, "origin", corg) != 0 ||
        ent_kv(&eb, ce, "LightLevel", cell_ll) != 0 ||
        ent_kv(&eb, ce, "UseFlashlight", cell_fl) != 0 ||
        ent_kv(&eb, ce, "SkyboxName", lighting->skybox) != 0 ||
        ent_kv(&eb, ce, "NoiseLevel", "1") != 0)
      goto fail_alloc;
  }

  struct swat3_vec3 bsp_min = { 1e9f, 1e9f, 1e9f };
  struct swat3_vec3 bsp_max = { -1e9f, -1e9f, -1e9f };
  const int has_bsp_bounds = (gb.nverts > 0u);
  if (has_bsp_bounds) {
    for (size_t vi = 0; vi < gb.nverts; vi++) {
      struct swat3_vec3 v = gb.verts[vi];
      if (v.x < bsp_min.x) bsp_min.x = v.x;
      if (v.x > bsp_max.x) bsp_max.x = v.x;
      if (v.y < bsp_min.y) bsp_min.y = v.y;
      if (v.y > bsp_max.y) bsp_max.y = v.y;
      if (v.z < bsp_min.z) bsp_min.z = v.z;
      if (v.z > bsp_max.z) bsp_max.z = v.z;
    }
  }

  for (size_t i = 0; i < pkg.nexports; i++) {
    const char *cn = swat4_ue2_export_class(&pkg, i);
    const char *on = swat4_ue2_obj_name(&pkg, (int32_t)i + 1);
    if (!cn || !on || pkg.exports[i].serial_size <= 0)
      continue;

    if (ieq(cn, "EnemyRoster") || ieq(cn, "HostageRoster") || ieq(cn, "InanimateRoster")) {
      size_t pos = 0, end = 0;
      if (swat4_ue2_export_body(&pkg, i, &pos, &end) == 0) {
        struct swat4_roster_group rg;
        memset(&rg, 0, sizeof rg);
        rg.kind = ieq(cn, "EnemyRoster") ? SWAT4_SPAWN_ENEMY
                : ieq(cn, "HostageRoster") ? SWAT4_SPAWN_HOSTAGE : SWAT4_SPAWN_INANIMATE;
        rg.count_min = rg.count_max = 1;
        if (swat4_ue2_walk_props(&pkg, &pos, end, roster_prop_cb, &rg) == 0 && rg.group_name[0])
          (void)add_roster(out, &rg_cap, &rg);
      }
      continue;
    }

    size_t mp_kind = 0;
    for (; mp_kind < sizeof mp_kinds / sizeof mp_kinds[0]; mp_kind++)
      if (ieq(cn, mp_kinds[mp_kind].roster_class))
        break;
    int is_mp_roster = mp_kind < sizeof mp_kinds / sizeof mp_kinds[0];
    int is_mp_spawner = ieq(cn, "MPSpawner");
    int is_mp_start = ieq(cn, "SwatMPStartCluster");
    int is_ps = ieq(cn, "SwatPlayerStart");
    int is_os = ieq(cn, "SwatOfficerStart");
    int is_sp = ieq(cn, "EnemySpawner") || ieq(cn, "HostageSpawner") || ieq(cn, "InanimateSpawner");
    int is_door = (icontains(cn, "Door") && !icontains(cn, "DoorBuffer") &&
                   !icontains(cn, "DoorwayWithoutDoor") && !icontains(cn, "DoorBar") &&
                   !icontains(cn, "Frame"));
    int is_sm = ieq(cn, "StaticMeshActor");
    int is_patrol = ieq(cn, "PatrolPoint");
    int is_cover = ieq(cn, "CoverNode") || ieq(cn, "CoverPoint") ||
                   ieq(cn, "AwarenessPoint");
    int is_flee = ieq(cn, "FleePoint") || ieq(cn, "EscapePoint");
    int is_cam = ieq(cn, "SecurityCam") || ieq(cn, "WallCam");
    int is_expl = ieq(cn, "Tenement_PipeBomb") || ieq(cn, "SwatBomb") ||
                  ieq(cn, "BombBase");
    int is_karma_glass = icontains(cn, "BeerBottle") || icontains(cn, "Liquor") ||
                         icontains(cn, "Champagne");
    int is_karma_elec = icontains(cn, "ComputerMonitor") || icontains(cn, "ComputerCase");
    int is_karma_box = icontains(cn, "repo_box") || icontains(cn, "CardboardBox");
    int is_karma = (is_karma_glass || is_karma_elec || is_karma_box) && !is_sm && !is_door && !is_expl;
    if (!is_ps && !is_os && !is_sp && !is_door && !is_sm &&
        !is_mp_roster && !is_mp_spawner && !is_mp_start &&
        !(is_patrol || is_cover || is_flee || is_cam || is_expl || is_karma))
      continue;

    size_t pos = 0, end = 0;
    if (swat4_ue2_export_body(&pkg, i, &pos, &end) != 0)
      continue;
    struct actor_props ap = {0};
    ap.draw_scale = 1.0f;
    ap.scale3d[0] = ap.scale3d[1] = ap.scale3d[2] = 1.0f;
    ap.want_tags = (uint8_t)(is_cam || is_expl);
    int props_result = swat4_ue2_walk_props(&pkg, &pos, end, actor_prop_cb, &ap);
    if (ap.alloc_failed) {
      actor_props_free(&ap);
      goto fail_alloc;
    }
    if (props_result != 0)
      goto actor_done;
    if (is_mp_roster) {
      size_t g = mp_groups[mp_kind].count;
      if (ap.group_name[0]) {
        if (g == mp_groups[mp_kind].cap) {
          if (mp_groups[mp_kind].cap > SIZE_MAX / 2 / sizeof *mp_groups[mp_kind].names)
            goto actor_fail_alloc;
          size_t cap = mp_groups[mp_kind].cap ? mp_groups[mp_kind].cap * 2 : 32;
          void *grown = realloc(mp_groups[mp_kind].names, cap * sizeof *mp_groups[mp_kind].names);
          if (!grown)
            goto actor_fail_alloc;
          mp_groups[mp_kind].names = grown;
          mp_groups[mp_kind].cap = cap;
        }
        copy_str(mp_groups[mp_kind].names[g], sizeof mp_groups[mp_kind].names[g], ap.group_name);
        mp_groups[mp_kind].count++;
      }
      goto actor_done;
    }
    /* UE2 omits default (0,0,0) Location; reject undecodable Location. */
    if ((is_cam || is_expl || is_mp_spawner || is_mp_start) ? ap.bad_loc : !ap.has_loc)
      goto actor_done;

    if (is_mp_spawner || is_mp_start) {
      struct swat3_vec3 world_pos = ue2_to_s3_pos(ap.loc[0], ap.loc[1], ap.loc[2]);
      if (!isfinite(world_pos.x) || !isfinite(world_pos.y) || !isfinite(world_pos.z))
        goto actor_done;
      if (is_mp_spawner) {
        if (ap.group_name[0]) {
          if (nmp_spawners == mp_spawners_cap) {
            if (mp_spawners_cap > SIZE_MAX / 2 / sizeof *mp_spawners)
              goto actor_fail_alloc;
            size_t cap = mp_spawners_cap ? mp_spawners_cap * 2 : 64;
            void *grown = realloc(mp_spawners, cap * sizeof *mp_spawners);
            if (!grown)
              goto actor_fail_alloc;
            mp_spawners = grown;
            mp_spawners_cap = cap;
          }
          copy_str(mp_spawners[nmp_spawners].group, sizeof mp_spawners[0].group, ap.group_name);
          mp_spawners[nmp_spawners++].pos = world_pos;
        }
      } else {
        struct swat4_s4m_entrypoint ep = {
          .pos = world_pos,
          .yaw_rad = -rot_yaw_rad(ap.rot[1])
        };
        int team = ap.cluster_team == 1u;
        if (emit_mp_start(&eb, &ep, team ? "1" : "0") != 0)
          goto actor_fail_alloc;
        if (mp_start_team < 0 || (mp_start_team == 1 && team == 0)) {
          copy_str(ep.label, sizeof ep.label, on);
          mp_start = ep;
          mp_start_team = team;
        }
      }
    } else if (is_ps || is_os) {
      if (out->nentrypoints < 16u) {
        size_t slot = out->nentrypoints++;
        /* EntryType defaults to primary (0). Keep player starts in menu order. */
        if (is_ps && ap.entry_type == 0u && first_secondary_start != SIZE_MAX) {
          slot = first_secondary_start++;
          memmove(&out->entrypoints[slot + 1], &out->entrypoints[slot],
                  (out->nentrypoints - slot - 1) * sizeof out->entrypoints[0]);
        } else if (is_ps && ap.entry_type == 1u && first_secondary_start == SIZE_MAX) {
          first_secondary_start = slot;
        }
        struct swat4_s4m_entrypoint *ep = &out->entrypoints[slot];
        memset(ep, 0, sizeof *ep);
        ep->is_officer = (uint8_t)is_os;
        copy_str(ep->label, sizeof ep->label, ap.label[0] ? ap.label : on);
        copy_str(ep->room_name, sizeof ep->room_name, ap.room_name);
        ep->pos = ue2_to_s3_pos(ap.loc[0], ap.loc[1], ap.loc[2] - 64.0f);
        ep->yaw_rad = -rot_yaw_rad(ap.rot[1]);
        if (is_ps) {
          size_t ee = 0;
          char org[64], ang[32];
          snprintf(org, sizeof org, "%.2f %.2f %.2f",
                   (double)ep->pos.x, (double)ep->pos.y, (double)ep->pos.z);
          snprintf(ang, sizeof ang, "%.2f", (double)(ep->yaw_rad * (180.0f / SWAT4_PI)));
          (void)ent_begin(&eb, 0, &ee);
          (void)ent_kv(&eb, ee, "classname", "swt_start");
          (void)ent_kv(&eb, ee, "origin", org);
          (void)ent_kv(&eb, ee, "angle", ang);
          (void)ent_kv(&eb, ee, "port", "1");
        }
      }
    } else if (is_sp) {
      struct swat4_spawner_point sp;
      memset(&sp, 0, sizeof sp);
      sp.kind = ieq(cn, "EnemySpawner") ? SWAT4_SPAWN_ENEMY
              : ieq(cn, "HostageSpawner") ? SWAT4_SPAWN_HOSTAGE : SWAT4_SPAWN_INANIMATE;
      float dz = (sp.kind == SWAT4_SPAWN_INANIMATE) ? 0.0f : 64.0f;
      sp.pos = ue2_to_s3_pos(ap.loc[0], ap.loc[1], ap.loc[2] - dz);
      sp.yaw_rad = -rot_yaw_rad(ap.rot[1]);
      copy_str(sp.group_name, sizeof sp.group_name, ap.group_name[0] ? ap.group_name : on);
      if (add_spawner(out, &sp_cap, sp) == 0 && sp.kind != SWAT4_SPAWN_INANIMATE) {
        size_t se = 0;
        char org[64], ang[32];
        snprintf(org, sizeof org, "%.2f %.2f %.2f",
                 (double)sp.pos.x, (double)sp.pos.y, (double)sp.pos.z);
        snprintf(ang, sizeof ang, "%.2f", (double)(sp.yaw_rad * (180.0f / SWAT4_PI)));
        (void)ent_begin(&eb, 0, &se);
        (void)ent_kv(&eb, se, "classname", "char_start");
        (void)ent_kv(&eb, se, "origin", org);
        (void)ent_kv(&eb, se, "angle", ang);
        (void)ent_kv(&eb, se, "Role", sp.kind == SWAT4_SPAWN_ENEMY ? "Suspect" : "Hostage");
        (void)ent_kv(&eb, se, "targetname", sp.group_name);
      }
    } else if (is_door && !ap.b_hidden && out->ndoors < SWAT4_SA_MAX_DOORS) {
      struct swat3_vec3 dpos = ue2_to_s3_pos(ap.loc[0], ap.loc[1], ap.loc[2]);
      if (has_bsp_bounds &&
          (dpos.x < bsp_min.x - 256.0f || dpos.x > bsp_max.x + 256.0f ||
           dpos.y < bsp_min.y - 256.0f || dpos.y > bsp_max.y + 256.0f ||
           dpos.z < bsp_min.z - 256.0f || dpos.z > bsp_max.z + 256.0f))
        goto actor_done;
      size_t didx = out->ndoors++;
      struct swat4_s4m_door *d = &out->doors[didx];
      struct s4_door_build_info *bi = &door_builds[didx];
      memset(d, 0, sizeof *d);
      memset(bi, 0, sizeof *bi);
      copy_str(d->name, sizeof d->name, on);
      copy_str(d->left_room, sizeof d->left_room, ap.left_room);
      copy_str(d->right_room, sizeof d->right_room, ap.right_room);
      d->is_locked = ap.is_locked;
      d->initially_open = ap.initially_open;
      d->is_mission_exit = (uint8_t)(ap.is_exit || icontains(cn, "MissionExit"));
      d->is_double = (uint8_t)icontains(cn, "Double");

      bi->rot[0] = ap.rot[0]; bi->rot[1] = ap.rot[1]; bi->rot[2] = ap.rot[2];
      memcpy(bi->loc, ap.loc, sizeof bi->loc);
      bi->draw_scale = ap.draw_scale;
      memcpy(bi->scale3d, ap.scale3d, sizeof bi->scale3d);
      bi->is_double = d->is_double;

      if (ap.sm_ref != 0) {
        const char *mpkg = swat4_ue2_obj_package(&pkg, ap.sm_ref);
        const char *mobj = swat4_ue2_obj_name(&pkg, ap.sm_ref);
        copy_str(bi->pkg, sizeof bi->pkg, mpkg ? mpkg : "");
        copy_str(bi->obj, sizeof bi->obj, mobj ? mobj : "");
      } else if (ap.single_leaf_ref != 0) {
        const char *mpkg = swat4_ue2_obj_package(&pkg, ap.single_leaf_ref);
        const char *mobj = swat4_ue2_obj_name(&pkg, ap.single_leaf_ref);
        copy_str(bi->pkg, sizeof bi->pkg, mpkg ? mpkg : "");
        copy_str(bi->obj, sizeof bi->obj, mobj ? mobj : "");
        bi->dup_leaf = d->is_double;
      } else {
        const struct s4_door_class_def *dc = find_door_uclass(door_defs, ndoor_defs, cn);
        if (dc && dc->sm_obj[0]) {
          copy_str(bi->pkg, sizeof bi->pkg, dc->sm_pkg);
          copy_str(bi->obj, sizeof bi->obj, dc->sm_obj);
        } else if (dc && dc->leaf_obj[0]) {
          copy_str(bi->pkg, sizeof bi->pkg, dc->leaf_pkg);
          copy_str(bi->obj, sizeof bi->obj, dc->leaf_obj);
          bi->dup_leaf = 1u;
        } else if (dc && dc->broken_obj[0]) {
          copy_str(bi->pkg, sizeof bi->pkg, dc->broken_pkg);
          strip_damaged_suffix(dc->broken_obj, bi->obj, sizeof bi->obj);
          bi->dup_leaf = dc->is_double;
        }
      }
      if (!bi->obj[0]) {
        copy_str(bi->pkg, sizeof bi->pkg, "Doors_sm");
        copy_str(bi->obj, sizeof bi->obj, d->is_double ? "FusedDoubleDoor" : "door_door01");
      }
      if (!bi->pkg[0])
        copy_str(bi->pkg, sizeof bi->pkg, "Doors_sm");

      const struct swat4_usx_mesh *dsm = cache_get_mesh(smc, bi->pkg, bi->obj);
      struct swat3_vec3 h_loc, l_loc;
      if (dsm && dsm->nverts > 0 && dsm->nindices >= 3u) {
        float sx = dsm->bmax.x - dsm->bmin.x;
        float sy = dsm->bmax.y - dsm->bmin.y;
        float my = 0.5f * (dsm->bmin.y + dsm->bmax.y);
        if (d->is_double && sx > sy && sx < 96.0f)
          bi->dup_leaf = 1u;
        if (bi->dup_leaf) {
          h_loc = (struct swat3_vec3){ -sx, my, dsm->bmin.z };
          l_loc = (struct swat3_vec3){  sx, my, dsm->bmin.z };
        } else if (sy > sx + 8.0f) {
          float mx = 0.5f * (dsm->bmin.x + dsm->bmax.x);
          int h_at_min = fabsf(dsm->bmin.y) <= fabsf(dsm->bmax.y);
          h_loc = (struct swat3_vec3){ mx, h_at_min ? dsm->bmin.y : dsm->bmax.y, dsm->bmin.z };
          l_loc = (struct swat3_vec3){ mx, h_at_min ? dsm->bmax.y : dsm->bmin.y, dsm->bmin.z };
        } else {
          int h_at_max = (fabsf(dsm->bmax.x) < 1.0f && fabsf(dsm->bmin.x) > 10.0f);
          h_loc = (struct swat3_vec3){ h_at_max ? dsm->bmax.x : dsm->bmin.x, my, dsm->bmin.z };
          l_loc = (struct swat3_vec3){ h_at_max ? dsm->bmin.x : dsm->bmax.x, my, dsm->bmin.z };
        }
      } else {
        float hw = d->is_double ? 78.0f : 39.0f;
        h_loc = (struct swat3_vec3){ -hw, 0.0f, -79.5f };
        l_loc = (struct swat3_vec3){  hw, 0.0f, -79.5f };
      }
      d->hinge = apply_ue2_xfm(h_loc, bi->rot, bi->draw_scale, bi->scale3d, bi->loc);
      d->latch = apply_ue2_xfm(l_loc, bi->rot, bi->draw_scale, bi->scale3d, bi->loc);
      d->material = (uint8_t)classify_door_mat(cn, bi->obj);
    } else if (is_sm && include_static_meshes && !ap.b_hidden && ap.sm_ref != 0) {
      const char *mname = swat4_ue2_obj_name(&pkg, ap.sm_ref);
      const char *mpkg = swat4_ue2_obj_package(&pkg, ap.sm_ref);
      const struct swat4_usx_mesh *sm = mname ? cache_get_mesh(smc, mpkg, mname) : NULL;
      if (sm && sm->nverts > 0 && sm->nindices >= 3u && sm->nindices / 3u <= 25000u) {
        if (s4_sm_is_arch(&ap, mname, sm)) {
          emit_s4_static_mesh_actor(&pkg, &ap, sm, mname, &gb, &bounds, ncells);
        } else if (deferred_sm && ndef_sm < pkg.nexports) {
          deferred_sm[ndef_sm++] = i;
        }
      }
    } else if ((is_patrol || is_cover || is_flee) && !is_ps && !is_os && !is_sp && !is_door && !is_sm) {
      /* Approximate UE2 NavigationPoint floor offset; swat3_tactical_graph snaps nodes onto walkable floor geometry. */
      struct swat3_vec3 npos = ue2_to_s3_pos(ap.loc[0], ap.loc[1], ap.loc[2] - 48.0f);
      if (!isfinite(npos.x) || !isfinite(npos.y) || !isfinite(npos.z)) goto actor_done;
      if (has_bsp_bounds &&
          (npos.x < bsp_min.x - 256.0f || npos.x > bsp_max.x + 256.0f ||
           npos.y < bsp_min.y - 256.0f || npos.y > bsp_max.y + 256.0f ||
           npos.z < bsp_min.z - 256.0f || npos.z > bsp_max.z + 256.0f))
        goto actor_done;
      size_t ne = 0;
      char org[64];
      int org_len = snprintf(org, sizeof org, "%.2f %.2f %.2f",
                             (double)npos.x, (double)npos.y, (double)npos.z);
      if (org_len <= 0 || (size_t)org_len >= sizeof org) goto actor_done;
      if (ent_begin(&eb, 0, &ne) != 0 ||
          ent_kv(&eb, ne, "classname",
                 is_patrol ? "PatrolPoint" : is_cover ? "CoverNode" : "EscapeNode") != 0 ||
          ent_kv(&eb, ne, "origin", org) != 0)
        goto actor_fail_alloc;
    } else if (is_cam || is_expl) {
      struct swat3_vec3 world_pos = ue2_to_s3_pos(ap.loc[0], ap.loc[1], ap.loc[2]);
      if (!isfinite(world_pos.x) || !isfinite(world_pos.y) || !isfinite(world_pos.z))
        goto actor_done;
      if (has_bsp_bounds &&
          (world_pos.x < bsp_min.x - 256.0f || world_pos.x > bsp_max.x + 256.0f ||
           world_pos.y < bsp_min.y - 256.0f || world_pos.y > bsp_max.y + 256.0f ||
           world_pos.z < bsp_min.z - 256.0f || world_pos.z > bsp_max.z + 256.0f))
        goto actor_done;

      size_t entity = 0;
      char org[64];
      int org_len = snprintf(org, sizeof org, "%.2f %.2f %.2f",
                             (double)world_pos.x, (double)world_pos.y, (double)world_pos.z);
      if (org_len <= 0 || (size_t)org_len >= sizeof org)
        goto actor_done;
      const char *tname = ap.has_tag ? ap.tag : cn;

      if (is_cam) {
        char ang[32];
        snprintf(ang, sizeof ang, "%.2f %.2f %.2f",
                 (double)((float)((int16_t)(ap.rot[0] & 0xffff)) * (360.0f / 65536.0f)),
                 (double)(-rot_yaw_rad(ap.rot[1]) * (180.0f / SWAT4_PI)),
                 (double)((float)((int16_t)(ap.rot[2] & 0xffff)) * (360.0f / 65536.0f)));
        if (ent_begin(&eb, 0, &entity) != 0 ||
            ent_kv(&eb, entity, "classname", "SecurityCam") != 0 ||
            ent_kv(&eb, entity, "origin", org) != 0 ||
            ent_kv(&eb, entity, "angles", ang) != 0 ||
            (tname && *tname && ent_kv(&eb, entity, "TargetName", tname) != 0) ||
            (ap.event_name && ent_kv(&eb, entity, "Target", ap.event_name) != 0) ||
            ent_kv(&eb, entity, "YawRange", "70") != 0 ||
            ent_kv(&eb, entity, "YawSpeed", "35") != 0 ||
            ent_kv(&eb, entity, "LightCone", "55") != 0)
          goto actor_fail_alloc;
      } else if (is_expl) {
        char damage[48], radius[48];
        snprintf(damage, sizeof(damage), "%.9g",
                 ap.has_expl_damage && isfinite(ap.expl_damage) && ap.expl_damage >= 0.0f
                     ? ap.expl_damage : 95.0f);
        snprintf(radius, sizeof(radius), "%.9g",
                 ap.has_expl_radius && isfinite(ap.expl_radius) && ap.expl_radius >= 0.0f
                     ? ap.expl_radius : 144.0f);
        if (ent_begin(&eb, 0, &entity) != 0 ||
            ent_kv(&eb, entity, "classname", "Info_Explosion") != 0 ||
            ent_kv(&eb, entity, "origin", org) != 0 ||
            (tname && *tname && ent_kv(&eb, entity, "TargetName", tname) != 0) ||
            (ap.event_name && *ap.event_name &&
             ent_kv(&eb, entity, "Target", ap.event_name) != 0) ||
            ent_kv(&eb, entity, "Damage", damage) != 0 ||
            ent_kv(&eb, entity, "Radius", radius) != 0 ||
            ent_kv(&eb, entity, "spawnflags",
                   (ap.has_collide_actors && !ap.b_collide_actors) ? "0" : "4") != 0)
          goto actor_fail_alloc;
      }
    } else if (is_karma && !ap.b_hidden) {
      struct swat3_vec3 world_pos = ue2_to_s3_pos(ap.loc[0], ap.loc[1], ap.loc[2]);
      if (!isfinite(world_pos.x) || !isfinite(world_pos.y) || !isfinite(world_pos.z))
        goto actor_done;
      if (has_bsp_bounds &&
          (world_pos.x < bsp_min.x - 256.0f || world_pos.x > bsp_max.x + 256.0f ||
           world_pos.y < bsp_min.y - 256.0f || world_pos.y > bsp_max.y + 256.0f ||
           world_pos.z < bsp_min.z - 256.0f || world_pos.z > bsp_max.z + 256.0f))
        goto actor_done;

      char org[64], ang[32];
      int org_len = snprintf(org, sizeof org, "%.2f %.2f %.2f",
                             (double)world_pos.x, (double)world_pos.y, (double)world_pos.z);
      if (org_len <= 0 || (size_t)org_len >= sizeof org)
        goto actor_done;
      const float zero_loc[3] = { 0.0f, 0.0f, 0.0f };
      const float unit_scl[3] = { 1.0f, 1.0f, 1.0f };
      struct swat3_vec3 rx = apply_ue2_xfm((struct swat3_vec3){ 1.0f, 0.0f, 0.0f }, ap.rot, 1.0f, unit_scl, zero_loc);
      struct swat3_vec3 ry = apply_ue2_xfm((struct swat3_vec3){ 0.0f, 0.0f, 1.0f }, ap.rot, 1.0f, unit_scl, zero_loc);
      struct swat3_vec3 rz = apply_ue2_xfm((struct swat3_vec3){ 0.0f, -1.0f, 0.0f }, ap.rot, 1.0f, unit_scl, zero_loc);
      float inv_s = 1.0f / SWAT4_UU_TO_INCHES;
      rx.x *= inv_s; rx.y *= inv_s; rx.z *= inv_s;
      ry.x *= inv_s; ry.y *= inv_s; ry.z *= inv_s;
      rz.x *= inv_s; rz.y *= inv_s; rz.z *= inv_s;
      float s3_pitch = asinf(fmaxf(-1.0f, fminf(1.0f, -rz.y)));
      float s3_yaw = 0.0f, s3_roll = 0.0f;
      if (fabsf(cosf(s3_pitch)) > 1e-4f) {
        s3_yaw = atan2f(rz.x, rz.z);
        s3_roll = atan2f(rx.y, ry.y);
      } else {
        s3_yaw = atan2f(-rx.z, rx.x);
        s3_roll = 0.0f;
      }
      snprintf(ang, sizeof ang, "%.2f %.2f %.2f",
               (double)(s3_pitch * (180.0f / SWAT4_PI)),
               (double)(s3_yaw * (180.0f / SWAT4_PI)),
               (double)(s3_roll * (180.0f / SWAT4_PI)));
      float sx = fabsf(ap.draw_scale * ap.scale3d[0]);
      float sy = fabsf(ap.draw_scale * ap.scale3d[2]);
      float sz = fabsf(ap.draw_scale * ap.scale3d[1]);
      if (!isfinite(sx) || sx <= 1e-4f) sx = 1.0f;
      if (!isfinite(sy) || sy <= 1e-4f) sy = 1.0f;
      if (!isfinite(sz) || sz <= 1e-4f) sz = 1.0f;
      sx = fmaxf(0.25f, fminf(4.0f, sx));
      sy = fmaxf(0.25f, fminf(4.0f, sy));
      sz = fmaxf(0.25f, fminf(4.0f, sz));
      char scl[144];
      snprintf(scl, sizeof scl, "%.4f %.4f %.4f", (double)sx, (double)sy, (double)sz);
      const char *kind = is_karma_glass ? "glass" : is_karma_elec ? "electronics" : "box";
      size_t entity = 0;
      if (ent_begin(&eb, 0, &entity) != 0 ||
          ent_kv(&eb, entity, "classname", "karma_prop") != 0 ||
          ent_kv(&eb, entity, "origin", org) != 0 ||
          ent_kv(&eb, entity, "angles", ang) != 0 ||
          ent_kv(&eb, entity, "scale", scl) != 0 ||
          ent_kv(&eb, entity, "kind", kind) != 0)
        goto actor_fail_alloc;
    }
actor_done:
    actor_props_free(&ap);
    continue;

actor_fail_alloc:
    actor_props_free(&ap);
    goto fail_alloc;
  }

  if (out->nentrypoints == 0 && mp_start_team >= 0) {
    out->entrypoints[out->nentrypoints++] = mp_start;
    if (emit_mp_start(&eb, &mp_start, NULL) != 0)
      goto fail_alloc;
  }
  for (size_t s = 0; s < nmp_spawners; s++) {
    struct swat3_vec3 p = mp_spawners[s].pos;
    char org[64];
    snprintf(org, sizeof org, "%.9g %.9g %.9g", (double)p.x, (double)p.y, (double)p.z);
    for (size_t k = 0; k < sizeof mp_kinds / sizeof mp_kinds[0]; k++) {
      for (size_t g = 0; g < mp_groups[k].count; g++) {
        if (!ieq(mp_spawners[s].group, mp_groups[k].names[g]))
          continue;
        size_t e;
        if (ent_begin(&eb, 0, &e) != 0 ||
            ent_kv(&eb, e, "classname", mp_kinds[k].spawn_class) != 0 ||
            ent_kv(&eb, e, "origin", org) != 0 ||
            ent_kv(&eb, e, "TargetName", mp_spawners[s].group) != 0)
          goto fail_alloc;
        break;
      }
    }
  }
  for (size_t k = 0; k < sizeof mp_kinds / sizeof mp_kinds[0]; k++) {
    free(mp_groups[k].names);
    mp_groups[k].names = NULL;
  }
  free(mp_spawners);
  mp_spawners = NULL;

  for (size_t di = 0; di < ndef_sm && gb.npolys < SWAT4_MAX_WORLD_POLYS - 12u; di++) {
    size_t exp_i = deferred_sm[di];
    size_t pos = 0, end = 0;
    if (swat4_ue2_export_body(&pkg, exp_i, &pos, &end) != 0)
      continue;
    struct actor_props ap = {0};
    ap.draw_scale = 1.0f;
    ap.scale3d[0] = ap.scale3d[1] = ap.scale3d[2] = 1.0f;
    int props_result = swat4_ue2_walk_props(&pkg, &pos, end, actor_prop_cb, &ap);
    if (ap.alloc_failed) {
      actor_props_free(&ap);
      goto fail_alloc;
    }
    actor_props_free(&ap);
    if (props_result != 0 || ap.b_hidden || ap.sm_ref == 0)
      continue;
    const char *mname = swat4_ue2_obj_name(&pkg, ap.sm_ref);
    const char *mpkg = swat4_ue2_obj_package(&pkg, ap.sm_ref);
    const struct swat4_usx_mesh *sm = mname ? cache_get_mesh(smc, mpkg, mname) : NULL;
    if (sm)
      emit_s4_static_mesh_actor(&pkg, &ap, sm, mname, &gb, &bounds, ncells);
  }
  free(deferred_sm);
  deferred_sm = NULL;

  /* 3) Build authentic USX door submodels & "Door" entities aligned 1:1 with out->doors. */
  if (out->ndoors > 0) {
    out->scn.submodels = calloc(out->ndoors, sizeof *out->scn.submodels);
    if (!out->scn.submodels)
      goto fail_alloc;
    out->scn.nsubmodels = (uint32_t)out->ndoors;
    for (size_t d = 0; d < out->ndoors; d++) {
      const struct swat4_usx_mesh *dsm = cache_get_mesh(smc, door_builds[d].pkg, door_builds[d].obj);
      if (build_door_submodel_from_usx(dsm, &door_builds[d], &out->scn.submodels[d]) != 0 &&
          build_door_submodel_fallback(out->doors[d].hinge, out->doors[d].latch,
                                       &out->scn.submodels[d]) != 0)
        goto fail_alloc;
      size_t de = 0;
      char s1[64], s2[64], sfl[16];
      uint32_t sf = (out->doors[d].initially_open ? 1u : 0u) |
                    (out->doors[d].is_locked ? 2u : 0u);
      snprintf(s1, sizeof s1, "%.2f %.2f %.2f",
               (double)out->doors[d].hinge.x, (double)out->doors[d].hinge.y,
               (double)out->doors[d].hinge.z);
      snprintf(s2, sizeof s2, "%.2f %.2f %.2f",
               (double)out->doors[d].latch.x, (double)out->doors[d].latch.y,
               (double)out->doors[d].latch.z);
      snprintf(sfl, sizeof sfl, "%u", sf);
      if (ent_begin(&eb, (int32_t)(d + 1u), &de) != 0 ||
          ent_kv(&eb, de, "classname", "Door") != 0 ||
          ent_kv(&eb, de, "Origin", s1) != 0 ||
          ent_kv(&eb, de, "Origin2", s2) != 0 ||
          ent_kv(&eb, de, "spawnflags", sfl) != 0)
        goto fail_alloc;
    }
  }
  free(door_defs);
  door_defs = NULL;
  free(door_builds);
  door_builds = NULL;

  bake_s4_lighting(&gb, nbsp_polys, out->scn.submodels, out->scn.nsubmodels,
                   lighting, &out->scn.lightmap_data);
  free(gb.has_smi);
  gb.has_smi = NULL;
  free(lighting);
  lighting = NULL;

  if (ent_finalize(&eb, &out->scn) != 0)
    goto fail;
  ent_builder_free(&eb);
  out->scn.skybox_name = swat3_scn_ent_get(&out->scn.entities[0], "sky");
  out->scn.default_skybox_name = out->scn.skybox_name;

  out->scn.npolys = (uint32_t)gb.npolys;
  out->scn.nplanes = (uint32_t)gb.nplanes;
  out->scn.nverts = (uint32_t)gb.nverts;
  out->scn.ncorners = (uint32_t)gb.ncorners;
  out->scn.polys = gb.polys;
  out->scn.planes = gb.planes;
  out->scn.verts = gb.verts;
  out->scn.uvs = gb.uvs;
  out->scn.indices = gb.indices;
  out->scn.corner_rgba = gb.crgba;
   out->scn.prop_boxes = gb.prop_boxes;
   out->scn.nprop_boxes = gb.nprop_boxes;
   gb.prop_boxes = NULL;
   gb.nprop_boxes = 0;
  out->scn.ncompiled_cells = ncells;
  out->scn.compiled_portals = nportals ? portals : NULL;
  out->scn.ncompiled_portals = nportals;
  if (!nportals) free(portals);

  if (gb.nverts > 0) {
    out->scn.bmin = out->scn.bmax = gb.verts[0];
    for (size_t i = 1; i < gb.nverts; i++) {
      struct swat3_vec3 v = gb.verts[i];
      if (v.x < out->scn.bmin.x) out->scn.bmin.x = v.x;
      if (v.y < out->scn.bmin.y) out->scn.bmin.y = v.y;
      if (v.z < out->scn.bmin.z) out->scn.bmin.z = v.z;
      if (v.x > out->scn.bmax.x) out->scn.bmax.x = v.x;
      if (v.y > out->scn.bmax.y) out->scn.bmax.y = v.y;
      if (v.z > out->scn.bmax.z) out->scn.bmax.z = v.z;
    }
  }

  populate_archetypes(install_root, out);
  cache_free(smc);
  free(smc);
  free(deferred_sm);
  swat4_ue2_close(&pkg);
  return 0;

fail_alloc:
  free(door_defs);
  free(door_builds);
fail:
  for (size_t k = 0; k < sizeof mp_kinds / sizeof mp_kinds[0]; k++) {
    free(mp_groups[k].names);
    mp_groups[k].names = NULL;
  }
  free(mp_spawners);
  free(lighting);
  free(deferred_sm);
  if (smc) {
    cache_free(smc);
    free(smc);
  }
  free(portals);
  ent_builder_free(&eb);
  geom_free(&gb);
  swat4_ue2_close(&pkg);
  swat4_s4m_free_mission(out);
  return -1;
}

void swat4_s4m_free_mission(struct swat4_s4m_mission *m)
{
  if (!m)
    return;
  swat3_fmt_free_scn(&m->scn);
  free(m->spawners);
  free(m->rosters);
  free(m->archetypes);
  memset(m, 0, sizeof *m);
}
