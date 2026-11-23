/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat4_s4m: clean-room SWAT 4 / Stetchkov .s4m & .usx scene, door & spawner loader. */
#include "fmt/swat4_s4m.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SWAT4_PI 3.14159265358979323846f
#define SWAT4_SA_MAX_CELLS 96u
#define SWAT4_SA_MAX_PORTALS 192u
#define SWAT4_SA_MAX_DOORS 160u
#define SWAT4_MAX_WORLD_POLYS 65000u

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
        if (swat4_ue2_read_compact_index(pr->data, q + sz, &x, &r) == 0 &&
            swat4_ue2_resolve_material_name(pkg, r, up->mat_names[i],
                                            sizeof up->mat_names[i]) != 0) {
          const char *mn = swat4_ue2_obj_name(pkg, r);
          if (mn)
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
      if ((size_t)s < up.n_mats && up.mat_names[s][0])
        copy_str(out->sections[s].material_name, sizeof out->sections[s].material_name,
                 up.mat_names[s]);
      else
        copy_str(out->sections[s].material_name, sizeof out->sections[s].material_name,
                 "swat4_mesh");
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
  size_t ncorners, cap_corners;
};

static void geom_free(struct geom_builder *g)
{
  free(g->polys);
  free(g->planes);
  free(g->verts);
  free(g->uvs);
  free(g->indices);
  free(g->crgba);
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

static int geom_add_poly(struct geom_builder *g, const struct swat3_vec3 *v,
                         const struct swat3_vec2 *uv, uint16_t nv,
                         const char *tex, uint32_t cell_id, uint8_t alpha)
{
  if (nv < 3 || g->npolys >= SWAT4_MAX_WORLD_POLYS)
    return 0;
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
  if (len < 1e-5f)
    return 0;
  n.x /= len; n.y /= len; n.z /= len;

  uint32_t rgba = shade_normal_rgba(n, alpha);
  uint32_t first_c = (uint32_t)g->ncorners;
  for (uint16_t k = 0; k < nv; k++) {
    uint32_t vi = 0;
    if (geom_add_vert(g, v[k], &vi) != 0)
      return -1;
    g->indices[g->ncorners] = vi;
    g->uvs[g->ncorners] = uv[k];
    g->crgba[g->ncorners] = rgba;
    g->ncorners++;
  }

  uint32_t pl_idx = (uint32_t)g->nplanes;
  g->planes[g->nplanes++] = (struct swat3_plane){
    n.x, n.y, n.z, n.x * v[0].x + n.y * v[0].y + n.z * v[0].z
  };

  struct swat3_scn_poly *p = &g->polys[g->npolys++];
  memset(p, 0, sizeof *p);
  copy_str(p->tex_name, sizeof p->tex_name, tex && *tex ? tex : "swat4_wall");
  p->alpha = alpha;
  p->tex_w = 128u;
  p->tex_h = 128u;
  p->first_corner = first_c;
  p->plane_idx = (uint16_t)(pl_idx & 0xffffu);
  p->num_verts = nv;
  p->cell_id = cell_id;
  p->has_vcolor = 1u;
  p->vcolor_rgba[0] = (uint8_t)(rgba >> 24);
  p->vcolor_rgba[1] = (uint8_t)(rgba >> 16);
  p->vcolor_rgba[2] = (uint8_t)(rgba >> 8);
  p->vcolor_rgba[3] = (uint8_t)rgba;
  return 0;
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
  char mat_name[80];
};

static int load_world_bsp(const struct swat4_ue2_pkg *pkg, size_t model_idx,
                          struct geom_builder *gb,
                          struct swat3_scn_portal **out_portals,
                          size_t *out_nportals,
                          struct swat3_vec3 zone_centers[SWAT4_SA_MAX_CELLS],
                          uint32_t zone_counts[SWAT4_SA_MAX_CELLS],
                          uint32_t *out_ncells)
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
    if (swat4_ue2_resolve_material_name(pkg, mat, surfs[i].mat_name,
                                        sizeof surfs[i].mat_name) != 0) {
      const char *mname = swat4_ue2_obj_name(pkg, mat);
      copy_str(surfs[i].mat_name, sizeof surfs[i].mat_name, mname ? mname : "swat4_wall");
    }
    mp += 20u;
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

  struct swat3_scn_portal *portals = calloc(SWAT4_SA_MAX_PORTALS, sizeof *portals);
  size_t nportals = 0;
  if (!portals) {
    free(vert_pts); free(surfs); free(nodes); free(vecs); free(pts); return -1;
  }

  struct swat3_vec3 poly_v[64];
  struct swat3_vec2 poly_uv[64];
  for (int32_t i = 0; i < nnodes; i++) {
    const struct bsp_node_rec *nd = &nodes[i];
    if (nd->num_verts < 3u || nd->num_verts > 64u ||
        nd->surf >= (uint16_t)nsurfs || nd->vert_pool == UINT32_MAX ||
        nd->vert_pool + nd->num_verts > (uint32_t)nverts)
      continue;
    const struct bsp_surf_rec *sf = &surfs[nd->surf];
    uint8_t zfront = nd->zone1 ? nd->zone1 : nd->zone0;
    int16_t cid = zmap[zfront];
    uint32_t cell_id = (cid >= 0) ? (uint32_t)cid : 0u;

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
      poly_uv[k].u = (dx * vu.x + dy * vu.y + dz * vu.z) * (1.0f / 256.0f);
      poly_uv[k].v = (dx * vv.x + dy * vv.y + dz * vv.z) * (1.0f / 256.0f);
      if (sp.x < pmin.x) pmin.x = sp.x;
      if (sp.y < pmin.y) pmin.y = sp.y;
      if (sp.z < pmin.z) pmin.z = sp.z;
      if (sp.x > pmax.x) pmax.x = sp.x;
      if (sp.y > pmax.y) pmax.y = sp.y;
      if (sp.z > pmax.z) pmax.z = sp.z;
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

    if (sf->poly_flags & 0x00000001u) /* PF_Invisible */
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
  uint8_t is_locked, initially_open, is_exit, b_hidden;
  uint8_t has_light_bright, has_light_rad, has_light_hue, has_light_sat;
  uint8_t has_amb_vec, has_amb_bright, use_flashlight, b_corona;
  uint8_t light_hue, light_sat, amb_bright, amb_hue, amb_sat;
  float loc[3], scale3d[3], draw_scale;
  float hinge_l[3], hinge_r[3], knob_l[3];
  float light_bright, light_rad, amb_vec[3];
  int32_t rot[3];
  int32_t sm_ref;
  char room_name[48], left_room[48], right_room[48], group_name[64], label[48];
};

static int actor_prop_cb(const struct swat4_ue2_pkg *pkg,
                         const struct swat4_ue2_prop *pr, void *ctx)
{
  struct actor_props *ap = ctx;
  if (ieq(pr->name, "Location") && swat4_ue2_prop_vec3(pr, ap->loc) == 0) {
    ap->has_loc = 1u;
  } else if (ieq(pr->name, "Rotation") && swat4_ue2_prop_rotator(pr, ap->rot) == 0) {
    ap->has_rot = 1u;
  } else if (ieq(pr->name, "DrawScale")) {
    (void)swat4_ue2_prop_f32(pr, &ap->draw_scale);
  } else if (ieq(pr->name, "DrawScale3D") && swat4_ue2_prop_vec3(pr, ap->scale3d) == 0) {
    ap->has_scale3d = 1u;
  } else if (ieq(pr->name, "StaticMesh") && pr->type == SWAT4_PROP_OBJECT) {
    (void)swat4_ue2_prop_compact_ref(pr, &ap->sm_ref);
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
  } else if (ieq(pr->name, "bHidden")) {
    ap->b_hidden = pr->bool_val;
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
  }
  return 0;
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

/* ---- Door Submodel Box Builder ------------------------------------------- */

static int build_door_submodel(struct swat3_vec3 hinge, struct swat3_vec3 latch,
                               struct swat3_scn_submodel *out)
{
  memset(out, 0, sizeof *out);
  float dx = latch.x - hinge.x, dz = latch.z - hinge.z;
  float len = hypotf(dx, dz);
  if (len < 4.0f) { dx = 34.0f; dz = 0.0f; len = 34.0f; }
  float nx = (-dz / len) * 1.5f, nz = (dx / len) * 1.5f;
  float y0 = hinge.y, y1 = hinge.y + 72.0f;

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
    p->plane_idx = (uint16_t)f;
    p->num_verts = 4u;
    p->has_vcolor = 1u;
    p->vcolor_rgba[0] = 0xd0u; p->vcolor_rgba[1] = 0xccu;
    p->vcolor_rgba[2] = 0xc2u; p->vcolor_rgba[3] = 0xffu;
  }
  return 0;
}

/* ---- .usx Package & Decoded Mesh Cache ----------------------------------- */

struct pkg_slot { char name[64]; struct swat4_ue2_pkg pkg; int failed; };
struct mesh_slot { char pkg_name[64]; char obj_name[64]; struct swat4_usx_mesh mesh; int failed; };
struct sm_cache {
  const char *root;
  const struct swat4_ue2_pkg *map_pkg;
  struct pkg_slot pkgs[48];
  size_t npkgs;
  struct mesh_slot meshes[256];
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
  if (c->nmeshes >= 256u)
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
    if (!src_pkg && c->npkgs < 48u) {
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
      v = swat4_ini_get(sec, "PrimaryWeapon");
      if (v) parse_paren_field(v, "Weapon", ad->primary_weapon, sizeof ad->primary_weapon);
      v = swat4_ini_get(sec, "BackupWeapon");
      if (v) parse_paren_field(v, "Weapon", ad->backup_weapon, sizeof ad->backup_weapon);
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
  uint8_t is_sun;
};

struct s4_lighting_info {
  struct s4_light lights[SWAT4_MAX_LIGHTS];
  size_t nlights;
  float amb_r, amb_g, amb_b;
  float avg_bright;
  uint8_t use_flashlight;
  char skybox[64];
};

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
    struct actor_props ap;
    memset(&ap, 0, sizeof ap);
    ap.light_bright = 64.0f;
    ap.light_rad = 18.0f;
    ap.light_sat = 255u;
    ap.amb_sat = 255u;
    if (swat4_ue2_walk_props(pkg, &pos, end, actor_prop_cb, &ap) != 0)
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
        float k = ap.has_amb_bright ? ((float)ap.amb_bright / 64.0f) : 0.25f;
        if (ap.has_amb_vec) {
          ar_sum += fmaxf(ap.amb_vec[0], lr * k);
          ag_sum += fmaxf(ap.amb_vec[1], lg * k);
          ab_sum += fmaxf(ap.amb_vec[2], lb * k);
        } else {
          ar_sum += lr * k;
          ag_sum += lg * k;
          ab_sum += lb * k;
        }
        namb++;
      }
    } else if (ap.has_loc && !ap.b_corona && ap.light_bright > 1.0f &&
               li->nlights < SWAT4_MAX_LIGHTS) {
      struct s4_light *l = &li->lights[li->nlights++];
      l->pos = ue2_to_s3_pos(ap.loc[0], ap.loc[1], ap.loc[2]);
      l->is_sun = (uint8_t)ieq(cn, "SunLight");
      float rad = ap.has_light_rad ? ap.light_rad : 22.0f;
      l->radius_in = rad * 26.0f * SWAT4_UU_TO_INCHES;
      if (l->radius_in < 110.0f) l->radius_in = 110.0f;
      if (l->radius_in > 1200.0f) l->radius_in = 1200.0f;
      l->intensity = ap.light_bright / 128.0f;
      if (l->intensity > 1.8f) l->intensity = 1.8f;
      ue2_hsv_to_rgb(ap.light_hue, ap.light_sat, &l->r, &l->g, &l->b);
      if (l->is_sun && ap.has_rot) {
        float pitch = (float)ap.rot[0] * (SWAT4_PI / 32768.0f);
        float yaw = rot_yaw_rad(ap.rot[1]);
        float cp = cosf(pitch);
        l->dir = (struct swat3_vec3){ cosf(yaw) * cp, sinf(pitch), -sinf(yaw) * cp };
      } else {
        l->dir = (struct swat3_vec3){ 0.35f, -0.82f, 0.45f };
      }
    }
  }

  li->avg_bright = nbright ? (br_sum / (float)nbright) : 20.0f;
  if (namb > 0u) {
    li->amb_r = ar_sum / (float)namb;
    li->amb_g = ag_sum / (float)namb;
    li->amb_b = ab_sum / (float)namb;
  } else {
    li->amb_r = 0.28f;
    li->amb_g = 0.30f;
    li->amb_b = 0.34f;
  }
  if (li->amb_r < 0.25f) li->amb_r = 0.25f;
  if (li->amb_g < 0.27f) li->amb_g = 0.27f;
  if (li->amb_b < 0.31f) li->amb_b = 0.31f;

  int is_day = (li->avg_bright >= 28.0f) ||
               (map_name && (icontains(map_name, "Training") ||
                             icontains(map_name, "Hospital") ||
                             icontains(map_name, "Casino")));
  copy_str(li->skybox, sizeof li->skybox,
           is_day ? "Sky.sky_cityblue01" : "Sky.sky_arms_darksky01");
}

static void bake_s4_lighting(struct geom_builder *gb, const struct s4_lighting_info *li)
{
  if (!gb || !li || gb->npolys == 0u || gb->ncorners == 0u)
    return;
  for (size_t pi = 0; pi < gb->npolys; pi++) {
    struct swat3_scn_poly *p = &gb->polys[pi];
    struct swat3_vec3 n = (p->plane_idx < gb->nplanes)
        ? (struct swat3_vec3){ gb->planes[p->plane_idx].nx,
                               gb->planes[p->plane_idx].ny,
                               gb->planes[p->plane_idx].nz }
        : (struct swat3_vec3){ 0.0f, 1.0f, 0.0f };
    float hemi = 0.80f + 0.20f * (0.5f + 0.5f * (n.x * 0.35f + n.y * 0.78f + n.z * 0.42f));
    float base_r = li->amb_r * hemi;
    float base_g = li->amb_g * hemi;
    float base_b = li->amb_b * hemi;

    uint32_t avg_r = 0, avg_g = 0, avg_b = 0;
    for (uint16_t k = 0; k < p->num_verts; k++) {
      uint32_t ci = p->first_corner + (uint32_t)k;
      if (ci >= gb->ncorners)
        break;
      uint32_t vi = gb->indices[ci];
      if (vi >= gb->nverts)
        continue;
      struct swat3_vec3 v = gb->verts[vi];
      float lr = base_r, lg = base_g, lb = base_b;

      for (size_t li_idx = 0; li_idx < li->nlights; li_idx++) {
        const struct s4_light *l = &li->lights[li_idx];
        if (l->is_sun) {
          float nd = -(n.x * l->dir.x + n.y * l->dir.y + n.z * l->dir.z);
          if (nd < 0.15f) nd = 0.15f;
          float c = l->intensity * nd * 0.55f;
          lr += c * l->r;
          lg += c * l->g;
          lb += c * l->b;
          continue;
        }
        float dx = l->pos.x - v.x;
        if (fabsf(dx) > l->radius_in) continue;
        float dy = l->pos.y - v.y;
        if (fabsf(dy) > l->radius_in) continue;
        float dz = l->pos.z - v.z;
        if (fabsf(dz) > l->radius_in) continue;
        float d2 = dx * dx + dy * dy + dz * dz;
        float r2 = l->radius_in * l->radius_in;
        if (d2 >= r2)
          continue;
        float dist = sqrtf(d2);
        float att = 1.0f - dist / l->radius_in;
        att *= att;
        float nd = (dist > 1.0f) ? ((n.x * dx + n.y * dy + n.z * dz) / dist) : 1.0f;
        if (nd < 0.35f) nd = 0.35f;
        float c = l->intensity * att * nd;
        lr += c * l->r;
        lg += c * l->g;
        lb += c * l->b;
      }

      lr = lr / (1.0f + 0.25f * lr);
      lg = lg / (1.0f + 0.25f * lg);
      lb = lb / (1.0f + 0.25f * lb);
      int ir = (int)(lr * 255.0f + 0.5f);
      int ig = (int)(lg * 255.0f + 0.5f);
      int ib = (int)(lb * 255.0f + 0.5f);
      if (ir < 22) ir = 22; else if (ir > 255) ir = 255;
      if (ig < 22) ig = 22; else if (ig > 255) ig = 255;
      if (ib < 24) ib = 24; else if (ib > 255) ib = 255;
      gb->crgba[ci] = ((uint32_t)ir << 24) | ((uint32_t)ig << 16) |
                      ((uint32_t)ib << 8) | (uint32_t)p->alpha;
      avg_r += (uint32_t)ir;
      avg_g += (uint32_t)ig;
      avg_b += (uint32_t)ib;
    }
    if (p->num_verts > 0) {
      p->vcolor_rgba[0] = (uint8_t)(avg_r / p->num_verts);
      p->vcolor_rgba[1] = (uint8_t)(avg_g / p->num_verts);
      p->vcolor_rgba[2] = (uint8_t)(avg_b / p->num_verts);
      p->vcolor_rgba[3] = p->alpha;
    }
  }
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
  uint32_t ncells = 0;

  if (load_world_bsp(&pkg, best_m, &gb, &portals, &nportals,
                     zone_centers, zone_counts, &ncells) != 0) {
    geom_free(&gb);
    swat4_ue2_close(&pkg);
    return -1;
  }

  /* Extract actors & rosters. */
  struct sm_cache smc = { .root = install_root, .map_pkg = &pkg };
  size_t sp_cap = 0, rg_cap = 0;
  struct s4_lighting_info *lighting = calloc(1, sizeof *lighting);
  if (!lighting)
    goto fail;
  collect_lights_and_zones(&pkg, out->map_name, lighting);
  const char *light_level = (lighting->avg_bright < 20.0f) ? "0" : "1";
  const char *use_fl = (lighting->use_flashlight || lighting->avg_bright < 20.0f) ? "1" : "0";

  /* 1) worldspawn entity first */
  size_t ws_e = 0;
  if (ent_begin(&eb, 0, &ws_e) != 0 ||
      ent_kv(&eb, ws_e, "classname", "worldspawn") != 0 ||
      ent_kv(&eb, ws_e, "message", out->title) != 0 ||
      ent_kv(&eb, ws_e, "sky", lighting->skybox) != 0)
    goto fail;

  /* 2) cell entities for SA zone IDs */
  for (uint32_t c = 0; c < ncells; c++) {
    size_t ce = 0;
    char cname[32], cidx[16], corg[64];
    snprintf(cname, sizeof cname, "zone_%u", c);
    snprintf(cidx, sizeof cidx, "%u", c);
    snprintf(corg, sizeof corg, "%.2f %.2f %.2f",
             (double)zone_centers[c].x, (double)zone_centers[c].y, (double)zone_centers[c].z);
    if (ent_begin(&eb, 0, &ce) != 0 ||
        ent_kv(&eb, ce, "classname", "cell") != 0 ||
        ent_kv(&eb, ce, "targetname", cname) != 0 ||
        ent_kv(&eb, ce, "cell_index", cidx) != 0 ||
        ent_kv(&eb, ce, "origin", corg) != 0 ||
        ent_kv(&eb, ce, "LightLevel", light_level) != 0 ||
        ent_kv(&eb, ce, "UseFlashlight", use_fl) != 0 ||
        ent_kv(&eb, ce, "SkyboxName", lighting->skybox) != 0 ||
        ent_kv(&eb, ce, "NoiseLevel", "1") != 0)
      goto fail;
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

    int is_ps = ieq(cn, "SwatPlayerStart");
    int is_os = ieq(cn, "SwatOfficerStart");
    int is_sp = ieq(cn, "EnemySpawner") || ieq(cn, "HostageSpawner") || ieq(cn, "InanimateSpawner");
    int is_door = (icontains(cn, "Door") && !icontains(cn, "DoorBuffer") &&
                   !icontains(cn, "DoorwayWithoutDoor") && !icontains(cn, "DoorBar") &&
                   !icontains(cn, "Frame"));
    int is_sm = ieq(cn, "StaticMeshActor");
    if (!is_ps && !is_os && !is_sp && !is_door && !is_sm)
      continue;

    size_t pos = 0, end = 0;
    if (swat4_ue2_export_body(&pkg, i, &pos, &end) != 0)
      continue;
    struct actor_props ap;
    memset(&ap, 0, sizeof ap);
    ap.draw_scale = 1.0f;
    ap.scale3d[0] = ap.scale3d[1] = ap.scale3d[2] = 1.0f;
    if (swat4_ue2_walk_props(&pkg, &pos, end, actor_prop_cb, &ap) != 0 || !ap.has_loc)
      continue;

    if (is_ps || is_os) {
      if (out->nentrypoints < 16u) {
        struct swat4_s4m_entrypoint *ep = &out->entrypoints[out->nentrypoints++];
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
    } else if (is_door && out->ndoors < SWAT4_SA_MAX_DOORS) {
      float hx = 0.0f, hy = 0.0f, hz = 0.0f, lx = 0.0f, ly = 0.0f, lz = 0.0f;
      if (ap.has_hinge_l && ap.has_hinge_r) {
        hx = 0.5f * (ap.hinge_l[0] + ap.hinge_r[0]);
        hy = 0.5f * (ap.hinge_l[1] + ap.hinge_r[1]);
        hz = ap.loc[2] - 64.0f;
        lx = 2.0f * ap.loc[0] - hx;
        ly = 2.0f * ap.loc[1] - hy;
        lz = hz;
      } else {
        float yrad = rot_yaw_rad(ap.rot[1]);
        float cx = cosf(yrad) * 28.0f, cy = sinf(yrad) * 28.0f;
        hx = ap.loc[0] - cx; hy = ap.loc[1] - cy; hz = ap.loc[2] - 64.0f;
        lx = ap.loc[0] + cx; ly = ap.loc[1] + cy; lz = hz;
      }
      struct swat4_s4m_door *d = &out->doors[out->ndoors++];
      memset(d, 0, sizeof *d);
      copy_str(d->name, sizeof d->name, on);
      copy_str(d->left_room, sizeof d->left_room, ap.left_room);
      copy_str(d->right_room, sizeof d->right_room, ap.right_room);
      d->hinge = ue2_to_s3_pos(hx, hy, hz);
      d->latch = ue2_to_s3_pos(lx, ly, lz);
      d->is_locked = ap.is_locked;
      d->initially_open = ap.initially_open;
      d->is_mission_exit = (uint8_t)(ap.is_exit || icontains(cn, "MissionExit"));
      d->is_double = (uint8_t)icontains(cn, "Double");
    } else if (is_sm && include_static_meshes && !ap.b_hidden && ap.sm_ref != 0 &&
               gb.npolys < SWAT4_MAX_WORLD_POLYS - 12u) {
      const char *mname = swat4_ue2_obj_name(&pkg, ap.sm_ref);
      const char *mpkg = swat4_ue2_obj_package(&pkg, ap.sm_ref);
      const struct swat4_usx_mesh *sm = mname ? cache_get_mesh(&smc, mpkg, mname) : NULL;
      if (sm && sm->nverts > 0 && sm->nindices >= 3u && sm->nindices / 3u <= 2500u &&
          gb.npolys + sm->nindices / 3u <= SWAT4_MAX_WORLD_POLYS) {
        size_t nsec = sm->nsections ? sm->nsections : 1u;
        for (size_t si = 0; si < nsec; si++) {
          uint16_t first = sm->nsections ? sm->sections[si].first_index : 0u;
          uint16_t faces = sm->nsections ? sm->sections[si].num_faces : (uint16_t)(sm->nindices / 3u);
          const char *mtex = sm->nsections ? sm->sections[si].material_name : mname;
          for (uint16_t f = 0; f < faces; f++) {
            size_t bi = (size_t)first + (size_t)f * 3u;
            if (bi + 2u >= sm->nindices) break;
            uint16_t i0 = sm->indices[bi], i1 = sm->indices[bi + 1u], i2 = sm->indices[bi + 2u];
            if (i0 >= sm->nverts || i1 >= sm->nverts || i2 >= sm->nverts) continue;
            float det = ap.draw_scale * ap.scale3d[0] * ap.scale3d[1] * ap.scale3d[2];
            uint16_t ord[3];
            if (det < 0.0f) { ord[0] = i0; ord[1] = i1; ord[2] = i2; }
            else { ord[0] = i2; ord[1] = i1; ord[2] = i0; }
            struct swat3_vec3 tv[3];
            struct swat3_vec2 tuv[3];
            for (int k = 0; k < 3; k++) {
              tv[k] = apply_ue2_xfm(sm->pos[ord[k]], ap.rot, ap.draw_scale, ap.scale3d, ap.loc);
              tuv[k] = sm->uv[ord[k]];
            }
            (void)geom_add_poly(&gb, tv, tuv, 3u, mtex, UINT32_MAX, 255u);
          }
        }
      }
    }
  }

  /* 3) Build door submodels & "Door" entities aligned 1:1 with out->doors. */
  if (out->ndoors > 0) {
    out->scn.submodels = calloc(out->ndoors, sizeof *out->scn.submodels);
    if (!out->scn.submodels)
      goto fail;
    out->scn.nsubmodels = (uint32_t)out->ndoors;
    for (size_t d = 0; d < out->ndoors; d++) {
      if (build_door_submodel(out->doors[d].hinge, out->doors[d].latch,
                              &out->scn.submodels[d]) != 0)
        goto fail;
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
        goto fail;
    }
  }

  bake_s4_lighting(&gb, lighting);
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
  cache_free(&smc);
  swat4_ue2_close(&pkg);
  return 0;

fail:
  free(lighting);
  cache_free(&smc);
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
