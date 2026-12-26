/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat4_ukx: clean-room UE2 SkeletalMesh (.ukx) loader and procedural poser. */
#include "fmt/swat4_ukx.h"
#include "fmt/swat4_s4m.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
  float f;
  memcpy(&f, p, 4);
  return f;
}

static int ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
    char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
    if (ca != cb)
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int icontains_str(const char *hay, const char *needle)
{
  if (!hay || !needle || !*needle)
    return 0;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p; p++) {
    size_t k = 0;
    while (k < nl && p[k]) {
      char ca = (p[k] >= 'A' && p[k] <= 'Z') ? (char)(p[k] + 32) : p[k];
      char cb = (needle[k] >= 'A' && needle[k] <= 'Z') ? (char)(needle[k] + 32) : needle[k];
      if (ca != cb)
        break;
      k++;
    }
    if (k == nl)
      return 1;
  }
  return 0;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
  if (!dst || cap == 0)
    return;
  size_t i = 0;
  if (src) {
    while (i + 1 < cap && src[i]) {
      dst[i] = src[i];
      i++;
    }
  }
  dst[i] = '\0';
}

static int validate_4_lazy_arrays(const uint8_t *b, size_t cur, size_t e,
                                  size_t la_pos[4], size_t la_data[4],
                                  int32_t la_cnt[4])
{
  static const size_t stride[4] = { 8u, 10u, 8u, 12u };
  for (int k = 0; k < 4; k++) {
    if (cur + 5u > e)
      return -1;
    uint32_t skip = rd32(b + cur);
    size_t q = cur + 4u;
    int32_t c = 0;
    if (swat4_ue2_read_compact_index(b, e, &q, &c) != 0 || c <= 0 || c > 50000)
      return -1;
    if (skip <= q || skip > e || (size_t)(skip - q) != (size_t)c * stride[k])
      return -1;
    la_pos[k] = cur;
    la_data[k] = q;
    la_cnt[k] = c;
    cur = skip;
  }
  if (la_cnt[2] < 12 || la_cnt[3] < 8)
    return -1;
  /* Cross-check sample indices to reject false positives. */
  const uint8_t *wedg = b + la_data[1];
  for (int32_t i = 0; i < la_cnt[1] && i < 64; i++) {
    if (rd16(wedg + (size_t)i * 10u) >= (uint16_t)la_cnt[3])
      return -1;
  }
  const uint8_t *faces = b + la_data[2];
  for (int32_t i = 0; i < la_cnt[2] && i < 64; i++) {
    const uint8_t *f = faces + (size_t)i * 8u;
    if (rd16(f) >= (uint16_t)la_cnt[1] ||
        rd16(f + 2u) >= (uint16_t)la_cnt[1] ||
        rd16(f + 4u) >= (uint16_t)la_cnt[1])
      return -1;
  }
  return 0;
}

static void parse_ukx_materials(const struct swat4_ue2_pkg *pkg, size_t body_start,
                                size_t end, struct swat4_ukx_mesh *out)
{
  size_t mp = body_start + 41u + 9u;
  int32_t nm = 0;
  out->gsm.ntex = 0;
  if (mp < end && swat4_ue2_read_compact_index(pkg->buf, end, &mp, &nm) == 0 &&
      nm > 0 && nm <= 64) {
    for (int32_t k = 0; k < nm && mp < end; k++) {
      int32_t mr = 0;
      if (swat4_ue2_read_compact_index(pkg->buf, end, &mp, &mr) != 0)
        break;
      char mname[80] = "";
      if (swat4_ue2_resolve_material_name(pkg, mr, mname, sizeof mname) != 0) {
        const char *fb = swat4_ue2_obj_name(pkg, mr);
        copy_str(mname, sizeof mname, fb ? fb : "");
      }
      if (out->gsm.ntex < 64u) {
        size_t ti = out->gsm.ntex++;
        copy_str(out->gsm.tex_names[ti], sizeof out->gsm.tex_names[ti], mname);
        out->gsm.mat_rgba[ti] = 0x262c34ffu;
      }
    }
  }
}

static int find_exact_bone(const struct swat4_ukx_mesh *ukx, const char *name)
{
  if (!ukx || !name || !*name)
    return -1;
  for (size_t i = 0; i < ukx->nbones; i++) {
    if (ieq(ukx->bones[i].name, name))
      return (int)i;
  }
  return -1;
}

static void init_default_ukx_sockets(struct swat4_ukx_mesh *out)
{
  int bg = find_exact_bone(out, "GripRhand");
  if (bg >= 0) {
    /* Authored SwatOfficer GripRhand FCoords (for M4, SMG, UMP, MG, HG, PB, TA). */
    out->sock_grip = (struct swat4_ukx_attach_coord){
      .bone_idx = bg,
      .orig = { -0.019519f, -0.406459f, 0.066412f },
      .x    = {  0.397057f,  0.019048f, 0.917596f },
      .y    = { -0.909071f,  0.145675f, 0.390344f },
      .z    = { -0.126235f, -0.989149f, 0.075157f },
      .valid = 1u
    };
    /* Authored SwatOfficer GripRhandSG FCoords (for all shotguns using *_SG poses). */
    out->sock_grip_sg = (struct swat4_ukx_attach_coord){
      .bone_idx = bg,
      .orig = { -2.593186f, -1.579999f,  0.896263f },
      .x    = {  0.317756f,  0.014916f,  0.948063f },
      .y    = { -0.928457f, -0.198632f,  0.314896f },
      .z    = {  0.193182f, -0.979961f, -0.048842f },
      .valid = 1u
    };
  }
  int bh = find_exact_bone(out, "Bip01_Head");
  if (bh >= 0) {
    out->sock_head = (struct swat4_ukx_attach_coord){
      .bone_idx = bh,
      .orig = { 0.0f, -0.10f, 0.0f },
      .x    = { 1.0f,  0.0f,  0.0f },
      .y    = { 0.0f,  1.0f,  0.0f },
      .z    = { 0.0f,  0.0f,  1.0f },
      .valid = 1u
    };
  }
}

static void parse_ukx_attach_sockets(const struct swat4_ue2_pkg *pkg,
                                     size_t q, size_t e,
                                     struct swat4_ukx_mesh *out)
{
  const uint8_t *b = pkg->buf;
  int32_t def_anim = 0, nwi = 0, nbi_leg = 0;
  if (swat4_ue2_read_compact_index(b, e, &q, &def_anim) != 0 ||
      q > e || e - q < 4u)
    return;
  q += 4u; /* int32 SkeletalDepth */
  if (swat4_ue2_read_compact_index(b, e, &q, &nwi) != 0 || nwi != 0 ||
      swat4_ue2_read_compact_index(b, e, &q, &nbi_leg) != 0 || nbi_leg != 0)
    return;

  int32_t nalias = 0, nbn = 0, ncoords = 0;
  int32_t alias_ni[64], bone_ni[64];
  if (swat4_ue2_read_compact_index(b, e, &q, &nalias) != 0 ||
      nalias <= 0 || nalias > 64)
    return;
  for (int32_t i = 0; i < nalias; i++) {
    if (swat4_ue2_read_compact_index(b, e, &q, &alias_ni[i]) != 0)
      return;
  }
  if (swat4_ue2_read_compact_index(b, e, &q, &nbn) != 0 || nbn != nalias)
    return;
  for (int32_t i = 0; i < nbn; i++) {
    if (swat4_ue2_read_compact_index(b, e, &q, &bone_ni[i]) != 0)
      return;
  }
  if (swat4_ue2_read_compact_index(b, e, &q, &ncoords) != 0 ||
      ncoords != nalias || q > e || (size_t)ncoords > (e - q) / 48u)
    return;

  for (int32_t i = 0; i < ncoords; i++) {
    const char *anm = swat4_ue2_name(pkg, alias_ni[i]);
    const char *bnm = swat4_ue2_name(pkg, bone_ni[i]);
    if (!anm || !bnm)
      continue;
    struct swat4_ukx_attach_coord *dst = NULL;
    if (ieq(anm, "GripRhand"))
      dst = &out->sock_grip;
    else if (ieq(anm, "GripRhandSG"))
      dst = &out->sock_grip_sg;
    else if (ieq(anm, "HeadGear"))
      dst = &out->sock_head;
    if (!dst)
      continue;
    int bi = find_exact_bone(out, bnm);
    if (bi < 0)
      continue;
    const uint8_t *fp = b + q + (size_t)i * 48u;
    float fc[12];
    int ok = 1;
    for (int k = 0; k < 12; k++) {
      fc[k] = rdf32(fp + (size_t)k * 4u);
      if (!isfinite(fc[k]))
        ok = 0;
    }
    float lx = fc[3] * fc[3] + fc[4] * fc[4] + fc[5] * fc[5];
    float ly = fc[6] * fc[6] + fc[7] * fc[7] + fc[8] * fc[8];
    float lz = fc[9] * fc[9] + fc[10] * fc[10] + fc[11] * fc[11];
    if (!ok || lx < 0.25f || ly < 0.25f || lz < 0.25f)
      continue;
    dst->bone_idx = bi;
    dst->orig[0] = fc[0]; dst->orig[1] = fc[1]; dst->orig[2] = fc[2];
    dst->x[0] = fc[3];    dst->x[1] = fc[4];    dst->x[2] = fc[5];
    dst->y[0] = fc[6];    dst->y[1] = fc[7];    dst->y[2] = fc[8];
    dst->z[0] = fc[9];    dst->z[1] = fc[10];   dst->z[2] = fc[11];
    dst->valid = 1u;
  }
}

int swat4_ukx_load_mesh(const char *install_root,
                        const char *pkg_name,
                        const char *mesh_name,
                        int is_viewmodel,
                        struct swat4_ukx_mesh *out)
{
  if (!install_root || !*install_root || !pkg_name || !*pkg_name || !out)
    return -1;
  memset(out, 0, sizeof *out);
  out->is_viewmodel = (uint8_t)(is_viewmodel ? 1 : 0);

  struct swat4_ue2_pkg pkg = {0};
  if (swat4_ue2_open_named(install_root, pkg_name, ".ukx", &pkg) != 0)
    return -1;

  size_t idx = SIZE_MAX;
  if (mesh_name && *mesh_name) {
    if (swat4_ue2_find_export(&pkg, mesh_name, "SkeletalMesh", &idx) != 0)
      idx = SIZE_MAX;
  }
  if (idx == SIZE_MAX) {
    for (size_t i = 0; i < pkg.nexports; i++) {
      const char *cn = swat4_ue2_export_class(&pkg, i);
      if (cn && ieq(cn, "SkeletalMesh") && pkg.exports[i].serial_size > 0) {
        idx = i;
        break;
      }
    }
  }
  if (idx == SIZE_MAX) {
    swat4_ue2_close(&pkg);
    return -1;
  }

  size_t p = 0, e = 0;
  if (swat4_ue2_export_body(&pkg, idx, &p, &e) != 0 ||
      swat4_ue2_walk_props(&pkg, &p, e, NULL, NULL) != 0 ||
      e - p < 64u) {
    swat4_ue2_close(&pkg);
    return -1;
  }

  const uint8_t *b = pkg.buf;
  parse_ukx_materials(&pkg, p, e, out);

  /* RefSkeleton follows Vengeance (3, 2, 4) marker + 1 pad byte. */
  size_t m324 = 0;
  for (size_t o = p + 41u; o + 16u < e; o++) {
    if (rd32(b + o) == 3u && rd32(b + o + 4u) == 2u && rd32(b + o + 8u) == 4u) {
      m324 = o;
      break;
    }
  }
  if (m324) {
    size_t q = m324 + 13u;
    int32_t nb = 0;
    if (swat4_ue2_read_compact_index(b, e, &q, &nb) == 0 && nb > 0 && nb <= 128) {
      out->bones = calloc((size_t)nb, sizeof *out->bones);
      if (!out->bones) goto fail;
      out->nbones = (size_t)nb;
      int full_bones = 1;
      for (int32_t i = 0; i < nb; i++) {
        int32_t ni = 0;
        if (q > e || e - q < 57u ||
            swat4_ue2_read_compact_index(b, e, &q, &ni) != 0 ||
            q > e || e - q < 56u) {
          out->nbones = (size_t)i;
          full_bones = 0;
          break;
        }
        const char *bn = swat4_ue2_name(&pkg, ni);
        copy_str(out->bones[i].name, sizeof out->bones[i].name, bn ? bn : "");
        out->bones[i].quat[0] = rdf32(b + q + 4u);
        out->bones[i].quat[1] = rdf32(b + q + 8u);
        out->bones[i].quat[2] = rdf32(b + q + 12u);
        out->bones[i].quat[3] = rdf32(b + q + 16u);
        out->bones[i].pos[0]  = rdf32(b + q + 20u);
        out->bones[i].pos[1]  = rdf32(b + q + 24u);
        out->bones[i].pos[2]  = rdf32(b + q + 28u);
        int32_t par = (int32_t)rd32(b + q + 52u);
        if (par < 0 || par >= i) par = 0;
        out->bones[i].parent_idx = par;
        q += 56u;
      }
      init_default_ukx_sockets(out);
      if (full_bones)
        parse_ukx_attach_sockets(&pkg, q, e, out);
    }
  }

  /* Locate LOD0 4 consecutive TLazyArrays: Infl(8), Wedges(10), Faces(8), Points(12). */
  size_t la_pos[4] = {0}, la_data[4] = {0};
  int32_t la_cnt[4] = {0};
  int found_la = 0;
  size_t scan_start = m324 ? (m324 + 12u) : (p + 41u);
  for (size_t o = scan_start; o + 40u < e; o++) {
    if (validate_4_lazy_arrays(b, o, e, la_pos, la_data, la_cnt) == 0) {
      found_la = 1;
      break;
    }
  }
  if (!found_la || (size_t)la_cnt[1] > 32768u || (size_t)la_cnt[3] > 32768u)
    goto fail;

  out->ninfls = (size_t)la_cnt[0];
  out->nwedges = (size_t)la_cnt[1];
  out->nfaces = (size_t)la_cnt[2];
  out->npoints = (size_t)la_cnt[3];
  out->infls = calloc(out->ninfls, sizeof *out->infls);
  out->wedges = calloc(out->nwedges, sizeof *out->wedges);
  out->faces = calloc(out->nfaces, sizeof *out->faces);
  out->points = calloc(out->npoints, sizeof *out->points);
  if (!out->infls || !out->wedges || !out->faces || !out->points)
    goto fail;

  const uint8_t *pi = b + la_data[0];
  for (size_t i = 0; i < out->ninfls; i++) {
    out->infls[i].weight = rdf32(pi + i * 8u);
    out->infls[i].pt_idx = rd16(pi + i * 8u + 4u);
    out->infls[i].bone_idx = rd16(pi + i * 8u + 6u);
  }
  const uint8_t *pw = b + la_data[1];
  for (size_t i = 0; i < out->nwedges; i++) {
    uint16_t pidx = rd16(pw + i * 10u);
    out->wedges[i].pt_idx = (pidx < out->npoints) ? pidx : 0u;
    out->wedges[i].u = rdf32(pw + i * 10u + 2u);
    out->wedges[i].v = rdf32(pw + i * 10u + 6u);
  }
  const uint8_t *pf = b + la_data[2];
  for (size_t i = 0; i < out->nfaces; i++) {
    uint16_t w0 = rd16(pf + i * 8u);
    uint16_t w1 = rd16(pf + i * 8u + 2u);
    uint16_t w2 = rd16(pf + i * 8u + 4u);
    uint16_t mi = rd16(pf + i * 8u + 6u);
    out->faces[i].w[0] = (w0 < out->nwedges) ? w0 : 0u;
    out->faces[i].w[1] = (w1 < out->nwedges) ? w1 : 0u;
    out->faces[i].w[2] = (w2 < out->nwedges) ? w2 : 0u;
    out->faces[i].mat_idx = (out->gsm.ntex && mi < out->gsm.ntex) ? mi : 0u;
  }
  const uint8_t *pp = b + la_data[3];
  for (size_t i = 0; i < out->npoints; i++) {
    out->points[i] = (struct swat3_vec3){
      rdf32(pp + i * 12u),
      rdf32(pp + i * 12u + 4u),
      rdf32(pp + i * 12u + 8u)
    };
  }

  /* Build static/bind-pose swat3_gsm geometry. */
  out->gsm.npos = (uint32_t)out->npoints;
  out->gsm.nuvs = (uint32_t)out->nwedges;
  out->gsm.ncorners = (uint32_t)out->nwedges;
  out->gsm.ntris = (uint32_t)out->nfaces;
  out->gsm.pos = calloc(out->npoints, sizeof *out->gsm.pos);
  out->gsm.uvs = calloc(out->nwedges, sizeof *out->gsm.uvs);
  out->gsm.corners = calloc(out->nwedges, sizeof *out->gsm.corners);
  out->gsm.tris = calloc(out->nfaces, sizeof *out->gsm.tris);
  if (!out->gsm.pos || !out->gsm.uvs || !out->gsm.corners || !out->gsm.tris)
    goto fail;

  for (size_t i = 0; i < out->nwedges; i++) {
    out->gsm.uvs[i] = (struct swat3_vec2){ out->wedges[i].u, out->wedges[i].v };
    out->gsm.corners[i] = (struct swat3_gsm_corner){ out->wedges[i].pt_idx, (uint16_t)i };
  }
  for (size_t i = 0; i < out->nfaces; i++) {
    out->gsm.tris[i] = (struct swat3_gsm_tri){
      out->faces[i].mat_idx,
      out->faces[i].w[0],
      out->faces[i].w[1],
      out->faces[i].w[2]
    };
  }

  if (out->is_viewmodel) {
    float xmin = 1e9f, xmax = -1e9f;
    for (size_t i = 0; i < out->npoints; i++) {
      if (out->points[i].x < xmin) xmin = out->points[i].x;
      if (out->points[i].x > xmax) xmax = out->points[i].x;
    }
    const int compact_hg = (xmax - xmin) < 28.0f;
    float s = compact_hg ? 0.36f : 0.25f;
    float back_shift = -xmin - 12.0f; /* put breech near x=-12 so z >= 4.0 */
    if (back_shift < 0.0f) back_shift = 0.0f;
    float fwd_add = compact_hg ? 5.5f : 0.0f;
    float up_add  = compact_hg ? 1.8f : 0.0f;
    float left_add = compact_hg ? -2.2f : 0.0f;
    for (size_t i = 0; i < out->npoints; i++) {
      struct swat3_vec3 pt = out->points[i];
      out->gsm.pos[i] = (struct swat3_vec3){
        (pt.y + left_add) * s,
        -(pt.x + back_shift * 0.5f + fwd_add) * s,
        (pt.z + up_add) * s
      };
    }
  } else {
    float s = SWAT4_UU_TO_INCHES;
    for (size_t i = 0; i < out->npoints; i++) {
      struct swat3_vec3 pt = out->points[i];
      out->gsm.pos[i] = (struct swat3_vec3){ -pt.x * s, pt.z * s, -pt.y * s };
    }
  }

  if (out->gsm.npos > 0)
    out->gsm.bmin = out->gsm.bmax = out->gsm.pos[0];
  else
    out->gsm.bmin = out->gsm.bmax = (struct swat3_vec3){0};
  for (uint32_t i = 1; i < out->gsm.npos; i++) {
    struct swat3_vec3 v = out->gsm.pos[i];
    if (v.x < out->gsm.bmin.x) out->gsm.bmin.x = v.x;
    if (v.y < out->gsm.bmin.y) out->gsm.bmin.y = v.y;
    if (v.z < out->gsm.bmin.z) out->gsm.bmin.z = v.z;
    if (v.x > out->gsm.bmax.x) out->gsm.bmax.x = v.x;
    if (v.y > out->gsm.bmax.y) out->gsm.bmax.y = v.y;
    if (v.z > out->gsm.bmax.z) out->gsm.bmax.z = v.z;
  }

  swat4_ue2_close(&pkg);
  return 0;

fail:
  swat4_ue2_close(&pkg);
  swat4_ukx_free_mesh(out);
  return -1;
}

void swat4_ukx_free_mesh(struct swat4_ukx_mesh *m)
{
  if (!m)
    return;
  free(m->bones);
  free(m->infls);
  free(m->wedges);
  free(m->faces);
  free(m->points);
  swat3_fmt_free_gsm(&m->gsm);
  memset(m, 0, sizeof *m);
}

/* ---- Procedural Bip01 Skeleton Posing ------------------------------------ */

static void qmul(const float a[4], const float b[4], float out[4])
{
  out[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
  out[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
  out[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
  out[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}

static void qrot(const float q[4], float v[3])
{
  float x = q[0], y = q[1], z = q[2], w = q[3];
  float tx = 2.0f * (y * v[2] - z * v[1]);
  float ty = 2.0f * (z * v[0] - x * v[2]);
  float tz = 2.0f * (x * v[1] - y * v[0]);
  float r0 = v[0] + w * tx + (y * tz - z * ty);
  float r1 = v[1] + w * ty + (z * tx - x * tz);
  float r2 = v[2] + w * tz + (x * ty - y * tx);
  v[0] = r0;
  v[1] = r1;
  v[2] = r2;
}

static void qaxis(float ax, float ay, float az, float rad, float out[4])
{
  float half = 0.5f * rad;
  float s = sinf(half);
  out[0] = ax * s;
  out[1] = ay * s;
  out[2] = az * s;
  out[3] = cosf(half);
}

static int find_bone(const struct swat4_ukx_mesh *ukx, const char *sub)
{
  for (size_t i = 0; i < ukx->nbones; i++) {
    if (ieq(ukx->bones[i].name, sub))
      return (int)i;
  }
  for (size_t i = 0; i < ukx->nbones; i++) {
    if (icontains_str(ukx->bones[i].name, sub))
      return (int)i;
  }
  return -1;
}

static int bone_in_subtree(const struct swat4_ukx_bone *bones, int idx, int root)
{
  if (root < 0)
    return 0;
  int cur = idx;
  for (int hop = 0; hop < 32; hop++) {
    if (cur == root)
      return 1;
    if (cur <= 0)
      return 0;
    cur = bones[cur].parent_idx;
  }
  return 0;
}

static void rotate_subtree(const struct swat4_ukx_mesh *ukx,
                           float wq[][4], float wp[][3],
                           int root, float ax, float ay, float az, float ang)
{
  if (root < 0 || (size_t)root >= ukx->nbones || fabsf(ang) < 1e-4f)
    return;
  float dq[4];
  qaxis(ax, ay, az, ang, dq);
  float piv[3] = { wp[root][0], wp[root][1], wp[root][2] };
  for (size_t k = (size_t)root; k < ukx->nbones; k++) {
    if (!bone_in_subtree(ukx->bones, (int)k, root))
      continue;
    float d[3] = { wp[k][0] - piv[0], wp[k][1] - piv[1], wp[k][2] - piv[2] };
    qrot(dq, d);
    wp[k][0] = piv[0] + d[0];
    wp[k][1] = piv[1] + d[1];
    wp[k][2] = piv[2] + d[2];
    float nq[4];
    qmul(dq, wq[k], nq);
    memcpy(wq[k], nq, sizeof nq);
  }
}

int swat4_ukx_pose_gsm_ex(const struct swat4_ukx_mesh *ukx,
                          enum swat4_ukx_pose_kind pose,
                          float walk_phase,
                          float aim_pitch_rad,
                          struct swat3_vec3 *out_pos,
                          size_t max_pos,
                          struct swat3_gsm *out_gsm,
                          struct swat4_ukx_sockets *out_sockets)
{
  if (out_sockets)
    memset(out_sockets, 0, sizeof *out_sockets);
  if (!ukx || !out_pos || !out_gsm || ukx->npoints == 0 ||
      ukx->npoints > max_pos || ukx->nbones == 0 || ukx->nbones > 128)
    return -1;

  float wq_bind[128][4], wp_bind[128][3];
  float wq_pose[128][4], wp_pose[128][3];

  for (size_t i = 0; i < ukx->nbones; i++) {
    const struct swat4_ukx_bone *b = &ukx->bones[i];
    float s = (i == 0) ? 1.0f : -1.0f;
    float cq[4] = { b->quat[0] * s, b->quat[1] * s, b->quat[2] * s, b->quat[3] };
    if (i == 0) {
      memcpy(wq_bind[0], cq, sizeof cq);
      memcpy(wp_bind[0], b->pos, sizeof b->pos);
    } else {
      int par = b->parent_idx;
      qmul(wq_bind[par], cq, wq_bind[i]);
      float rp[3] = { b->pos[0], b->pos[1], b->pos[2] };
      qrot(wq_bind[par], rp);
      wp_bind[i][0] = wp_bind[par][0] + rp[0];
      wp_bind[i][1] = wp_bind[par][1] + rp[1];
      wp_bind[i][2] = wp_bind[par][2] + rp[2];
    }
  }
  memcpy(wq_pose, wq_bind, ukx->nbones * sizeof wq_pose[0]);
  memcpy(wp_pose, wp_bind, ukx->nbones * sizeof wp_pose[0]);

  int b_root  = find_bone(ukx, "bip01");
  int b_pelv  = find_bone(ukx, "Bip01_Pelvis");
  int b_sp1   = find_bone(ukx, "Bip01_Spine1");
  int b_head  = find_bone(ukx, "Bip01_Head");
  int b_l_ua  = find_bone(ukx, "Bip01_L_UpperArm");
  int b_l_fa  = find_bone(ukx, "Bip01_L_Forearm");
  int b_r_ua  = find_bone(ukx, "Bip01_R_UpperArm");
  int b_r_fa  = find_bone(ukx, "Bip01_R_Forearm");
  int b_r_hd  = find_bone(ukx, "Bip01_R_Hand");
  int b_grip  = find_bone(ukx, "GripRhand");
  int b_l_th  = find_bone(ukx, "Bip01_L_Thigh");
  int b_l_ca  = find_bone(ukx, "Bip01_L_Calf");
  int b_r_th  = find_bone(ukx, "Bip01_R_Thigh");
  int b_r_ca  = find_bone(ukx, "Bip01_R_Calf");

  if (pose == SWAT4_UKX_POSE_PRONE) {
    if (b_pelv >= 0) {
      for (size_t k = 0; k < ukx->nbones; k++)
        wp_pose[k][2] -= 30.0f;
    }
    rotate_subtree(ukx, wq_pose, wp_pose, b_root >= 0 ? b_root : 0, -1.0f, 0.0f, 0.0f, 1.52f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_ua, 0.0f, 1.0f, 0.0f, 1.05f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_ua, 0.0f, -1.0f, 0.0f, 1.05f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_fa, 0.0f, 0.0f, 1.0f, 0.55f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_fa, 0.0f, 0.0f, -1.0f, 0.55f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_th, 1.0f, 0.0f, 0.0f, 0.18f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_ca, 1.0f, 0.0f, 0.0f, -0.35f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_th, 1.0f, 0.0f, 0.0f, -0.10f);
  } else if (pose == SWAT4_UKX_POSE_SURRENDER) {
    /* Hands raised overhead */
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_ua, 0.0f, -1.0f, 0.0f, 0.65f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_ua, 0.0f,  1.0f, 0.0f, 0.65f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_fa, 0.0f, -1.0f, 0.0f, 0.55f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_fa, 0.0f,  1.0f, 0.0f, 0.55f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_ua, 0.0f,  0.0f, 1.0f, 0.45f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_ua, 0.0f,  0.0f, -1.0f, 0.45f);
  } else if (pose == SWAT4_UKX_POSE_CUFFED) {
    /* Kneeling with arms lowered behind back */
    if (b_pelv >= 0) {
      for (size_t k = 0; k < ukx->nbones; k++) wp_pose[k][2] -= 26.0f;
    }
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_ua, 0.0f,  1.0f, 0.0f, 1.15f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_ua, 0.0f, -1.0f, 0.0f, 1.15f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_ua, 0.0f,  0.0f, -1.0f, 0.45f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_ua, 0.0f,  0.0f,  1.0f, 0.45f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_th, 1.0f,  0.0f, 0.0f, 1.25f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_th, 1.0f,  0.0f, 0.0f, 1.25f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_ca, 1.0f,  0.0f, 0.0f, -1.75f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_ca, 1.0f,  0.0f, 0.0f, -1.75f);
  } else {
    /* Two-handed shoulder-mounted rifle/SMG ready stance:
     * Right elbow tucks down under right shoulder with forearm raised to chest;
     * Left arm lowers and swings across chest so left hand cradles the forend. */
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_ua, 0.0f,  1.0f,  0.0f, 1.05f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_ua, 1.0f,  0.0f,  0.0f, 0.55f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_ua, 0.0f,  0.0f,  1.0f, 0.78f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_fa, 1.0f,  0.0f,  0.0f, 0.85f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_l_fa, 0.0f,  0.0f,  1.0f, 1.08f);

    rotate_subtree(ukx, wq_pose, wp_pose, b_r_ua, 0.0f, -1.0f,  0.0f, 1.28f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_ua, 1.0f,  0.0f,  0.0f, 0.35f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_fa, 1.0f,  0.0f,  0.0f, 1.12f);
    rotate_subtree(ukx, wq_pose, wp_pose, b_r_fa, 0.0f,  0.0f, -1.0f, 0.48f);

    float pitch_clamped = fmaxf(-0.45f, fminf(0.45f, aim_pitch_rad));
    float stealth_lean = (pose == SWAT4_UKX_POSE_STEALTH ||
                          pose == SWAT4_UKX_POSE_STEALTH_WALK) ? -0.11f : 0.0f;
    rotate_subtree(ukx, wq_pose, wp_pose, b_sp1, 1.0f, 0.0f, 0.0f,
                   pitch_clamped * 0.45f + stealth_lean);

    if (pose == SWAT4_UKX_POSE_CROUCH) {
      for (size_t k = 0; k < ukx->nbones; k++) wp_pose[k][2] -= 22.0f;
      rotate_subtree(ukx, wq_pose, wp_pose, b_l_th, 1.0f, 0.0f, 0.0f,  1.05f);
      rotate_subtree(ukx, wq_pose, wp_pose, b_l_ca, 1.0f, 0.0f, 0.0f, -1.45f);
      rotate_subtree(ukx, wq_pose, wp_pose, b_r_th, 1.0f, 0.0f, 0.0f,  0.90f);
      rotate_subtree(ukx, wq_pose, wp_pose, b_r_ca, 1.0f, 0.0f, 0.0f, -1.35f);
    } else if (pose == SWAT4_UKX_POSE_STEALTH || pose == SWAT4_UKX_POSE_STEALTH_WALK) {
      /* Original SWAT 3 tactical knees-bent Stealth ready crouch */
      for (size_t k = 0; k < ukx->nbones; k++) wp_pose[k][2] -= 7.5f;
      float sw = (pose == SWAT4_UKX_POSE_STEALTH_WALK) ? (sinf(walk_phase) * 0.36f) : 0.0f;
      rotate_subtree(ukx, wq_pose, wp_pose, b_l_th, 1.0f, 0.0f, 0.0f,  0.38f + sw);
      rotate_subtree(ukx, wq_pose, wp_pose, b_l_ca, 1.0f, 0.0f, 0.0f, -0.64f - fabsf(sw) * 0.55f);
      rotate_subtree(ukx, wq_pose, wp_pose, b_r_th, 1.0f, 0.0f, 0.0f,  0.34f - sw);
      rotate_subtree(ukx, wq_pose, wp_pose, b_r_ca, 1.0f, 0.0f, 0.0f, -0.58f - fabsf(sw) * 0.55f);
    } else if (pose == SWAT4_UKX_POSE_WALK) {
      float sw = sinf(walk_phase) * 0.45f;
      rotate_subtree(ukx, wq_pose, wp_pose, b_l_th, 1.0f, 0.0f, 0.0f,  sw);
      rotate_subtree(ukx, wq_pose, wp_pose, b_r_th, 1.0f, 0.0f, 0.0f, -sw);
      rotate_subtree(ukx, wq_pose, wp_pose, b_l_ca, 1.0f, 0.0f, 0.0f, -fabsf(sw) * 0.8f);
      rotate_subtree(ukx, wq_pose, wp_pose, b_r_ca, 1.0f, 0.0f, 0.0f, -fabsf(sw) * 0.8f);
    }
  }

  float dq[128][4];
  for (size_t b = 0; b < ukx->nbones; b++) {
    float inv[4] = { -wq_bind[b][0], -wq_bind[b][1], -wq_bind[b][2], wq_bind[b][3] };
    qmul(wq_pose[b], inv, dq[b]);
  }

  /* Accumulate linear-blend skinning per vertex in UE2 space. */
  enum { SWAT4_UKX_MAX_POSE = 8192 };
  float wsum[SWAT4_UKX_MAX_POSE];
  struct swat3_vec3 accum[SWAT4_UKX_MAX_POSE];
  if (ukx->npoints > SWAT4_UKX_MAX_POSE)
    return -1;
  memset(wsum, 0, ukx->npoints * sizeof wsum[0]);
  memset(accum, 0, ukx->npoints * sizeof accum[0]);

  for (size_t k = 0; k < ukx->ninfls; k++) {
    const struct swat4_ukx_infl *inf = &ukx->infls[k];
    if (inf->pt_idx >= ukx->npoints || inf->bone_idx >= ukx->nbones || inf->weight <= 0.0f)
      continue;
    uint16_t pi = inf->pt_idx, bi = inf->bone_idx;
    float d[3] = {
      ukx->points[pi].x - wp_bind[bi][0],
      ukx->points[pi].y - wp_bind[bi][1],
      ukx->points[pi].z - wp_bind[bi][2]
    };
    qrot(dq[bi], d);
    float w = inf->weight;
    accum[pi].x += (wp_pose[bi][0] + d[0]) * w;
    accum[pi].y += (wp_pose[bi][1] + d[1]) * w;
    accum[pi].z += (wp_pose[bi][2] + d[2]) * w;
    wsum[pi] += w;
  }

  float s = SWAT4_UU_TO_INCHES;
  for (size_t i = 0; i < ukx->npoints; i++) {
    struct swat3_vec3 pt = ukx->points[i];
    if (wsum[i] > 1e-4f) {
      pt.x = accum[i].x / wsum[i];
      pt.y = accum[i].y / wsum[i];
      pt.z = accum[i].z / wsum[i];
    }
    out_pos[i] = (struct swat3_vec3){ -pt.x * s, pt.z * s, -pt.y * s };
  }

  *out_gsm = ukx->gsm;
  out_gsm->pos = out_pos;
  out_gsm->bmin = out_gsm->bmax = out_pos[0];
  for (size_t i = 1; i < ukx->npoints; i++) {
    struct swat3_vec3 v = out_pos[i];
    if (v.x < out_gsm->bmin.x) out_gsm->bmin.x = v.x;
    if (v.y < out_gsm->bmin.y) out_gsm->bmin.y = v.y;
    if (v.z < out_gsm->bmin.z) out_gsm->bmin.z = v.z;
    if (v.x > out_gsm->bmax.x) out_gsm->bmax.x = v.x;
    if (v.y > out_gsm->bmax.y) out_gsm->bmax.y = v.y;
    if (v.z > out_gsm->bmax.z) out_gsm->bmax.z = v.z;
  }
  if (out_gsm->bmin.y < -1.5f) {
    float lift = -1.5f - out_gsm->bmin.y;
    float lift_uu = lift / s;
    for (size_t i = 0; i < ukx->npoints; i++)
      out_pos[i].y += lift;
    out_gsm->bmin.y += lift;
    out_gsm->bmax.y += lift;
    for (size_t k = 0; k < ukx->nbones; k++)
      wp_pose[k][2] += lift_uu;
  }

  if (out_sockets) {
    int hi = (b_head >= 0) ? b_head : 0;
    memcpy(out_sockets->head_wq, wq_pose[hi], sizeof out_sockets->head_wq);
    memcpy(out_sockets->head_wp, wp_pose[hi], sizeof out_sockets->head_wp);
    if (ukx->sock_head.valid && ukx->sock_head.bone_idx >= 0 &&
        (size_t)ukx->sock_head.bone_idx < ukx->nbones) {
      int sb = ukx->sock_head.bone_idx;
      float o[3] = { ukx->sock_head.orig[0], ukx->sock_head.orig[1], ukx->sock_head.orig[2] };
      memcpy(out_sockets->head_x, ukx->sock_head.x, 12u);
      memcpy(out_sockets->head_y, ukx->sock_head.y, 12u);
      memcpy(out_sockets->head_z, ukx->sock_head.z, 12u);
      qrot(wq_pose[sb], o);
      qrot(wq_pose[sb], out_sockets->head_x);
      qrot(wq_pose[sb], out_sockets->head_y);
      qrot(wq_pose[sb], out_sockets->head_z);
      out_sockets->head_orig[0] = wp_pose[sb][0] + o[0];
      out_sockets->head_orig[1] = wp_pose[sb][1] + o[1];
      out_sockets->head_orig[2] = wp_pose[sb][2] + o[2];
      out_sockets->has_head_coords = 1;
    }
    out_sockets->has_grip_q = 0;
    out_sockets->has_wpn_coords = 0;
    float hx = -9.5f, hy = 18.0f, hz = 86.0f;
    if (b_grip >= 0 && b_r_hd >= 0) {
      hx = 0.5f * (wp_pose[b_grip][0] + wp_pose[b_r_hd][0]);
      hy = 0.5f * (wp_pose[b_grip][1] + wp_pose[b_r_hd][1]);
      hz = 0.5f * (wp_pose[b_grip][2] + wp_pose[b_r_hd][2]);
    } else if (b_r_hd >= 0) {
      hx = wp_pose[b_r_hd][0];
      hy = wp_pose[b_r_hd][1];
      hz = wp_pose[b_r_hd][2];
    }
    out_sockets->r_hand_gsm = (struct swat3_vec3){
      -hx * s, hz * s, -hy * s
    };
    int b_l_hd = find_bone(ukx, "Bip01_L_Hand");
    if (b_l_hd >= 0 && (size_t)b_l_hd < ukx->nbones) {
      out_sockets->l_hand_gsm = (struct swat3_vec3){
        -wp_pose[b_l_hd][0] * s, wp_pose[b_l_hd][2] * s, -wp_pose[b_l_hd][1] * s
      };
    }
    out_sockets->valid = 1;
  }
  return 0;
}

/* ---- UE2 MeshAnimation Motion-Capture Loader & Layered Sampler ----------- */

struct swat4_ukx_track_ref {
  uint32_t q_ofs;
  uint32_t p_ofs;
  uint32_t t_ofs;
  uint16_t nq;
  uint16_t np;
  uint16_t nt;
};

struct swat4_ukx_anim_bone_table {
  char names[128][40];
  uint8_t nbones;
};

struct swat4_ukx_anim_seq {
  char name[40];
  uint16_t nframes;
  float rate;
  float track_time;
  uint8_t table_idx;
  struct swat4_ukx_track_ref tracks[64];
};

static int istarts_str(const char *s, const char *prefix)
{
  if (!s || !prefix)
    return 0;
  while (*prefix) {
    char ca = (*s >= 'A' && *s <= 'Z') ? (char)(*s + 32) : *s;
    char cb = (*prefix >= 'A' && *prefix <= 'Z') ? (char)(*prefix + 32) : *prefix;
    if (!ca || ca != cb)
      return 0;
    s++;
    prefix++;
  }
  return 1;
}

static int want_s4_anim_seq(const char *nm)
{
  static const char *const k_pfx[] = {
    "sDie", "cDie", "complyDie", "Incapacitated", "OnFloor",
    "sDropWeapon", "cDropWeapon",
    "sHit", "cHit", "complyHit", "cuffedHit",
    "sFlinch", "cFlinch", "complyFlinch", "cuffedFlinch",
    "sFire", "cFire", "reload",
    "sWalk", "cWalk", "sRun", "cRun", "sGangRun", "sHostage", "cHostage",
    "AimCenter", "cAimCenter", "LowReady", "cLowReady", "sStackUp", "cStackUp",
    "sStand", "cStand", "sCrouch",
    "cFidget", "sFidget", "sEnemyFidget", "cEnemyFidget", "sCivilianFidget",
    "comply", "sComply", "cComply", "cuffs", "sCuff", "sGetCuffed",
    "sReaction", "cReaction", "sLoop", "cLoop", "sTaser", "cTaser",
    "sFlashbang", "sGas", "sStunned", "cArmsUp", "sArmsUp"
  };
  if (!nm || !*nm)
    return 0;
  for (size_t i = 0; i < sizeof k_pfx / sizeof k_pfx[0]; i++) {
    if (istarts_str(nm, k_pfx[i]))
      return 1;
  }
  return 0;
}

static int skip_s4_analog_track(const uint8_t *b, size_t e, size_t *q,
                                int32_t *out_nq, int32_t *out_np, int32_t *out_nt,
                                size_t *out_pq, size_t *out_pp, size_t *out_pt)
{
  if (*q > e || e - *q < 4u)
    return -1;
  *q += 4u;
  int32_t nq = 0, np = 0, nt = 0;
  if (swat4_ue2_read_compact_index(b, e, q, &nq) != 0 || nq < 0 ||
      *q > e || (size_t)nq > (e - *q) / 16u)
    return -1;
  if (out_pq) *out_pq = *q;
  *q += (size_t)nq * 16u;
  if (swat4_ue2_read_compact_index(b, e, q, &np) != 0 || np < 0 ||
      *q > e || (size_t)np > (e - *q) / 12u)
    return -1;
  if (out_pp) *out_pp = *q;
  *q += (size_t)np * 12u;
  if (swat4_ue2_read_compact_index(b, e, q, &nt) != 0 || nt < 0 ||
      *q > e || (size_t)nt > (e - *q) / 4u)
    return -1;
  if (out_pt) *out_pt = *q;
  *q += (size_t)nt * 4u;
  if (out_nq) *out_nq = nq;
  if (out_np) *out_np = np;
  if (out_nt) *out_nt = nt;
  return 0;
}

static int scan_s4_mesh_anim_export(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                                    size_t table_idx, int keep_all,
                                    struct swat4_ukx_anim_set *out,
                                    size_t *io_seq_idx, size_t *io_blob_ofs,
                                    int store_pass)
{
  size_t p = 0, e = 0;
  if (swat4_ue2_export_body(pkg, exp_idx, &p, &e) != 0)
    return -1;
  const uint8_t *b = pkg->buf;
  size_t q = p;
  if (swat4_ue2_walk_props(pkg, &q, e, NULL, NULL) != 0 || q > e || e - q < 8u)
    return -1;
  uint32_t ver = rd32(b + q);
  q += 4u;
  int32_t nbones = 0;
  if (swat4_ue2_read_compact_index(b, e, &q, &nbones) != 0 || nbones <= 0 || nbones > 128)
    return -1;
  for (int32_t i = 0; i < nbones; i++) {
    int32_t ni = 0;
    if (swat4_ue2_read_compact_index(b, e, &q, &ni) != 0 || q > e || e - q < 8u)
      return -1;
    if (store_pass && out && out->bone_tables && table_idx < out->nbones_tables && i < 128) {
      copy_str(out->bone_tables[table_idx].names[i], 40u, swat4_ue2_name(pkg, ni));
      out->bone_tables[table_idx].nbones = (uint8_t)(i + 1);
    }
    q += 8u;
  }
  int32_t nmoves = 0;
  if (swat4_ue2_read_compact_index(b, e, &q, &nmoves) != 0 || nmoves <= 0 || nmoves > 2048)
    return -1;
  size_t *move_ofs = calloc((size_t)nmoves, sizeof *move_ofs);
  if (!move_ofs)
    return -1;
  for (int32_t m = 0; m < nmoves; m++) {
    move_ofs[m] = q;
    if (q > e || e - q < 24u) { free(move_ofs); return -1; }
    q += 24u;
    int32_t nbi = 0, ntr = 0;
    if (swat4_ue2_read_compact_index(b, e, &q, &nbi) != 0 || nbi < 0 || nbi > 128 ||
        q > e || (size_t)nbi > (e - q) / 4u) { free(move_ofs); return -1; }
    q += (size_t)nbi * 4u;
    if (swat4_ue2_read_compact_index(b, e, &q, &ntr) != 0 || ntr < 0 || ntr > 128) {
      free(move_ofs);
      return -1;
    }
    for (int32_t t = 0; t < ntr; t++) {
      if (skip_s4_analog_track(b, e, &q, NULL, NULL, NULL, NULL, NULL, NULL) != 0) {
        free(move_ofs);
        return -1;
      }
    }
    if (skip_s4_analog_track(b, e, &q, NULL, NULL, NULL, NULL, NULL, NULL) != 0) {
      free(move_ofs);
      return -1;
    }
    if (ver >= 6u) {
      if (q >= e) { free(move_ofs); return -1; }
      q += 1u;
    }
  }
  int32_t nseqs = 0;
  if (swat4_ue2_read_compact_index(b, e, &q, &nseqs) != 0 || nseqs != nmoves) {
    free(move_ofs);
    return -1;
  }
  for (int32_t s = 0; s < nseqs; s++) {
    if (q > e || e - q < 4u) break;
    q += 4u;
    int32_t sname = 0, ngrp = 0, nnot = 0;
    if (swat4_ue2_read_compact_index(b, e, &q, &sname) != 0 ||
        swat4_ue2_read_compact_index(b, e, &q, &ngrp) != 0 || ngrp < 0 || ngrp > 16)
      break;
    int ok_g = 1;
    for (int32_t g = 0; g < ngrp; g++) {
      int32_t gi = 0;
      if (swat4_ue2_read_compact_index(b, e, &q, &gi) != 0) { ok_g = 0; break; }
    }
    if (!ok_g || q > e || e - q < 8u) break;
    int32_t nf = (int32_t)rd32(b + q + 4u);
    q += 8u;
    if (swat4_ue2_read_compact_index(b, e, &q, &nnot) != 0 || nnot < 0 || nnot > 64)
      break;
    int ok_n = 1;
    for (int32_t n = 0; n < nnot; n++) {
      if (q > e || e - q < 4u) { ok_n = 0; break; }
      q += 4u;
      int32_t fn = 0, ob = 0;
      if (swat4_ue2_read_compact_index(b, e, &q, &fn) != 0) { ok_n = 0; break; }
      if (ver >= 2u && swat4_ue2_read_compact_index(b, e, &q, &ob) != 0) { ok_n = 0; break; }
    }
    if (!ok_n || q > e || e - q < 4u) break;
    float rate = rdf32(b + q);
    q += 4u;
    const char *nm = swat4_ue2_name(pkg, sname);
    if ((!keep_all && !want_s4_anim_seq(nm)) || nf <= 0 || nf > 1024)
      continue;

    float track_time = rdf32(b + move_ofs[s] + 12u);
    if (!(track_time > 0.0f))
      track_time = (float)nf;
    size_t mq = move_ofs[s] + 24u;
    int32_t nbi = 0, ntr = 0;
    if (swat4_ue2_read_compact_index(b, e, &mq, &nbi) != 0 || nbi < 0 || nbi > 128 ||
        mq > e || (size_t)nbi > (e - mq) / 4u)
      continue;
    const uint8_t *pbi = b + mq;
    mq += (size_t)nbi * 4u;
    if (swat4_ue2_read_compact_index(b, e, &mq, &ntr) != 0 || ntr < 0 || ntr > 128)
      continue;

    struct swat4_ukx_anim_seq *dst = store_pass ? &out->seqs[*io_seq_idx] : NULL;
    if (dst) {
      memset(dst, 0, sizeof *dst);
      copy_str(dst->name, sizeof dst->name, nm);
      dst->nframes = (uint16_t)nf;
      dst->rate = (rate > 1.0f) ? rate : 30.0f;
      dst->track_time = track_time;
      dst->table_idx = (uint8_t)(table_idx < 255u ? table_idx : 255u);
    }
    for (int32_t t = 0; t < ntr; t++) {
      uint32_t raw_bi = (t < nbi) ? rd32(pbi + (size_t)t * 4u) : (uint32_t)t;
      int32_t nq_t = 0, np_t = 0, nt_t = 0;
      size_t pq = 0, pp = 0, pt = 0;
      if (skip_s4_analog_track(b, e, &mq, &nq_t, &np_t, &nt_t, &pq, &pp, &pt) != 0)
        break;
      if (raw_bi >= 64u || nq_t > 2048 || np_t > 2048 || nt_t > 2048)
        continue;
      size_t bidx = (size_t)raw_bi;
      size_t qbytes = (size_t)nq_t * 16u;
      size_t pbytes = (size_t)np_t * 12u;
      size_t tbytes = (size_t)nt_t * 4u;
      size_t add = qbytes + pbytes + tbytes;
      if (SIZE_MAX - *io_blob_ofs < add) {
        free(move_ofs);
        return -1;
      }
      if (dst) {
        if (add > out->blob_len - *io_blob_ofs) {
          free(move_ofs);
          return -1;
        }
        dst->tracks[bidx].nq = (uint16_t)nq_t;
        dst->tracks[bidx].np = (uint16_t)np_t;
        dst->tracks[bidx].nt = (uint16_t)nt_t;
        dst->tracks[bidx].q_ofs = (uint32_t)(*io_blob_ofs);
        if (qbytes > 0)
          memcpy(out->blob + *io_blob_ofs, b + pq, qbytes);
        *io_blob_ofs += qbytes;
        dst->tracks[bidx].p_ofs = (uint32_t)(*io_blob_ofs);
        if (pbytes > 0)
          memcpy(out->blob + *io_blob_ofs, b + pp, pbytes);
        *io_blob_ofs += pbytes;
        dst->tracks[bidx].t_ofs = (uint32_t)(*io_blob_ofs);
        if (tbytes > 0)
          memcpy(out->blob + *io_blob_ofs, b + pt, tbytes);
        *io_blob_ofs += tbytes;
      } else {
        *io_blob_ofs += add;
      }
    }
    if (*io_seq_idx == SIZE_MAX) {
      free(move_ofs);
      return -1;
    }
    (*io_seq_idx)++;
  }
  free(move_ofs);
  return 0;
}

static int load_s4_anim_set_ex(const char *install_root,
                               const char *pkg_name,
                               int keep_all,
                               struct swat4_ukx_anim_set *out)
{
  if (!install_root || !*install_root || !pkg_name || !*pkg_name || !out)
    return -1;
  memset(out, 0, sizeof *out);
  struct swat4_ue2_pkg pkg = {0};
  if (swat4_ue2_open_named(install_root, pkg_name, ".ukx", &pkg) != 0)
    return -1;

  size_t nseqs = 0, blob_sz = 0, ntables = 0;
  for (size_t i = 0; i < pkg.nexports; i++) {
    const char *cn = swat4_ue2_export_class(&pkg, i);
    if (cn && ieq(cn, "MeshAnimation") && pkg.exports[i].serial_size > 0) {
      if (scan_s4_mesh_anim_export(&pkg, i, ntables, keep_all, NULL, &nseqs, &blob_sz, 0) != 0) {
        swat4_ue2_close(&pkg);
        return -1;
      }
      ntables++;
    }
  }
  if (nseqs == 0 || blob_sz == 0 || blob_sz > (size_t)UINT32_MAX ||
      nseqs > SIZE_MAX / sizeof *out->seqs || ntables == 0) {
    swat4_ue2_close(&pkg);
    return -1;
  }
  out->seqs = calloc(nseqs, sizeof *out->seqs);
  out->bone_tables = calloc(ntables, sizeof *out->bone_tables);
  out->nbones_tables = ntables;
  out->blob = malloc(blob_sz);
  if (!out->seqs || !out->bone_tables || !out->blob) {
    swat4_ue2_close(&pkg);
    swat4_ukx_free_anim_set(out);
    return -1;
  }
  out->blob_len = blob_sz;
  size_t wseq = 0, wofs = 0, wtable = 0;
  for (size_t i = 0; i < pkg.nexports; i++) {
    const char *cn = swat4_ue2_export_class(&pkg, i);
    if (cn && ieq(cn, "MeshAnimation") && pkg.exports[i].serial_size > 0) {
      if (scan_s4_mesh_anim_export(&pkg, i, wtable, keep_all, out, &wseq, &wofs, 1) != 0) {
        swat4_ue2_close(&pkg);
        swat4_ukx_free_anim_set(out);
        return -1;
      }
      wtable++;
    }
  }
  out->nseqs = wseq;
  out->blob_len = wofs;
  swat4_ue2_close(&pkg);
  return wseq > 0 ? 0 : -1;
}

int swat4_ukx_load_anim_set(const char *install_root,
                            const char *pkg_name,
                            struct swat4_ukx_anim_set *out)
{
  return load_s4_anim_set_ex(install_root, pkg_name, 0, out);
}

int swat4_ukx_load_fp_anim_set(const char *install_root,
                               const char *pkg_name,
                               struct swat4_ukx_anim_set *out)
{
  return load_s4_anim_set_ex(install_root, pkg_name, 1, out);
}

void swat4_ukx_free_anim_set(struct swat4_ukx_anim_set *set)
{
  if (!set)
    return;
  free(set->seqs);
  free(set->bone_tables);
  free(set->blob);
  memset(set, 0, sizeof *set);
}

static const struct swat4_ukx_anim_seq *find_s4_seq(const struct swat4_ukx_anim_set *set,
                                                    const char *name)
{
  if (!set || !name || !*name)
    return NULL;
  for (size_t i = 0; i < set->nseqs; i++) {
    if (ieq(set->seqs[i].name, name))
      return &set->seqs[i];
  }
  return NULL;
}

static const struct swat4_ukx_anim_seq *find_s4_seq4(const struct swat4_ukx_anim_set *set,
                                                     const char *a, const char *b,
                                                     const char *c, const char *d)
{
  const struct swat4_ukx_anim_seq *r = NULL;
  if (a && (r = find_s4_seq(set, a)) != NULL) return r;
  if (b && (r = find_s4_seq(set, b)) != NULL) return r;
  if (c && (r = find_s4_seq(set, c)) != NULL) return r;
  if (d && (r = find_s4_seq(set, d)) != NULL) return r;
  return NULL;
}

static void build_s4_bone_map(const struct swat4_ukx_mesh *ukx,
                              const struct swat4_ukx_anim_set *set,
                              const struct swat4_ukx_anim_seq *seq,
                              int8_t map[128])
{
  for (size_t i = 0; i < 128u; i++)
    map[i] = -1;
  if (!ukx || !set || !seq)
    return;
  if (seq->table_idx < set->nbones_tables && set->bone_tables) {
    const struct swat4_ukx_anim_bone_table *tbl = &set->bone_tables[seq->table_idx];
    for (size_t i = 0; i < ukx->nbones && i < 128u; i++) {
      const char *mname = ukx->bones[i].name;
      if (i < tbl->nbones && ieq(tbl->names[i], mname)) {
        map[i] = (i < 64u) ? (int8_t)i : -1;
        continue;
      }
      for (uint8_t bi = 0; bi < tbl->nbones && bi < 64u; bi++) {
        if (ieq(tbl->names[bi], mname)) {
          map[i] = (int8_t)bi;
          break;
        }
      }
    }
  } else {
    for (size_t i = 0; i < ukx->nbones && i < 64u; i++)
      map[i] = (int8_t)i;
  }
}

static void qnlerp(const float a[4], const float b[4], float t, float out[4])
{
  float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
  float s = (dot < 0.0f) ? -1.0f : 1.0f;
  float x = a[0] + (b[0] * s - a[0]) * t;
  float y = a[1] + (b[1] * s - a[1]) * t;
  float z = a[2] + (b[2] * s - a[2]) * t;
  float w = a[3] + (b[3] * s - a[3]) * t;
  float inv = 1.0f / sqrtf(fmaxf(1e-12f, x * x + y * y + z * z + w * w));
  out[0] = x * inv;
  out[1] = y * inv;
  out[2] = z * inv;
  out[3] = w * inv;
}

static void eval_s4_track_span(const struct swat4_ukx_anim_set *set,
                               const struct swat4_ukx_anim_seq *seq,
                               const struct swat4_ukx_track_ref *tr,
                               uint16_t nkeys, float frame_f, int loop,
                               int *out_i0, int *out_i1, float *out_alpha)
{
  if (nkeys <= 1u) {
    *out_i0 = 0;
    *out_i1 = 0;
    *out_alpha = 0.0f;
    return;
  }
  const float seq_frames = (seq->nframes > 0u) ? (float)seq->nframes : 1.0f;
  const float tt = (seq->track_time > 0.0f) ? seq->track_time : seq_frames;
  float phase = frame_f / seq_frames;
  if (loop) {
    phase = fmodf(phase, 1.0f);
    if (phase < 0.0f) phase += 1.0f;
  } else {
    phase = fmaxf(0.0f, fminf(phase, 1.0f));
  }
  const float t = phase * tt;

  if (tr->nt == nkeys && tr->t_ofs <= set->blob_len &&
      (size_t)tr->nt <= (set->blob_len - tr->t_ofs) / 4u) {
    const uint8_t *pt = set->blob + tr->t_ofs;
    float t_first = rdf32(pt);
    float t_last = rdf32(pt + (size_t)(nkeys - 1u) * 4u);
    if (t <= t_first) {
      *out_i0 = 0;
      *out_i1 = 0;
      *out_alpha = 0.0f;
      return;
    }
    if (t >= t_last) {
      if (loop && tt > t_last + 1e-5f) {
        *out_i0 = (int)nkeys - 1;
        *out_i1 = 0;
        *out_alpha = (t - t_last) / (tt - t_last);
      } else {
        *out_i0 = (int)nkeys - 1;
        *out_i1 = (int)nkeys - 1;
        *out_alpha = 0.0f;
      }
      return;
    }
    int lo = 0, hi = (int)nkeys - 1;
    while (lo + 1 < hi) {
      int mid = (lo + hi) / 2;
      if (rdf32(pt + (size_t)mid * 4u) <= t)
        lo = mid;
      else
        hi = mid;
    }
    float t0 = rdf32(pt + (size_t)lo * 4u);
    float t1 = rdf32(pt + (size_t)hi * 4u);
    *out_i0 = lo;
    *out_i1 = hi;
    *out_alpha = (t1 > t0 + 1e-6f) ? ((t - t0) / (t1 - t0)) : 0.0f;
    return;
  }

  /* Uniform fallback scaled across the full sequence duration [0, 1]. */
  float u = phase * (float)(loop ? nkeys : (nkeys - 1u));
  int i0 = (int)floorf(u);
  if (i0 < 0) i0 = 0;
  if (i0 >= (int)nkeys) i0 = (int)nkeys - 1;
  int i1 = loop ? ((i0 + 1) % (int)nkeys) : (i0 + 1 < (int)nkeys ? i0 + 1 : i0);
  *out_i0 = i0;
  *out_i1 = i1;
  *out_alpha = fmaxf(0.0f, fminf(1.0f, u - (float)i0));
}

static void sample_s4_track_bone_ex(const struct swat4_ukx_anim_set *set,
                                    const struct swat4_ukx_anim_seq *seq,
                                    const struct swat4_ukx_bone *ref_bone,
                                    size_t mesh_bi, int anim_bi, float frame_f, int loop,
                                    int keep_root_xy,
                                    float out_q[4], float out_p[3])
{
  memcpy(out_q, ref_bone->quat, 16u);
  memcpy(out_p, ref_bone->pos, 12u);
  if (mesh_bi == 0u && !keep_root_xy) {
    out_p[0] = 0.0f;
    out_p[1] = 0.0f;
  }
  if (!set || !seq || anim_bi < 0 || anim_bi >= 64)
    return;
  const struct swat4_ukx_track_ref *tr = &seq->tracks[anim_bi];
  if (tr->nq > 0 && tr->q_ofs <= set->blob_len &&
      (size_t)tr->nq <= (set->blob_len - tr->q_ofs) / 16u) {
    const uint8_t *pq = set->blob + tr->q_ofs;
    if (tr->nq == 1u) {
      out_q[0] = rdf32(pq); out_q[1] = rdf32(pq + 4u);
      out_q[2] = rdf32(pq + 8u); out_q[3] = rdf32(pq + 12u);
    } else {
      int i0 = 0, i1 = 0;
      float t = 0.0f;
      eval_s4_track_span(set, seq, tr, tr->nq, frame_f, loop, &i0, &i1, &t);
      const uint8_t *p0 = pq + (size_t)i0 * 16u;
      const uint8_t *p1 = pq + (size_t)i1 * 16u;
      float q0[4] = { rdf32(p0), rdf32(p0 + 4u), rdf32(p0 + 8u), rdf32(p0 + 12u) };
      float q1[4] = { rdf32(p1), rdf32(p1 + 4u), rdf32(p1 + 8u), rdf32(p1 + 12u) };
      qnlerp(q0, q1, t, out_q);
    }
  }
  if (tr->np > 0 && tr->p_ofs <= set->blob_len &&
      (size_t)tr->np <= (set->blob_len - tr->p_ofs) / 12u) {
    const uint8_t *pp = set->blob + tr->p_ofs;
    if (tr->np == 1u) {
      out_p[0] = rdf32(pp); out_p[1] = rdf32(pp + 4u); out_p[2] = rdf32(pp + 8u);
    } else {
      int i0 = 0, i1 = 0;
      float t = 0.0f;
      eval_s4_track_span(set, seq, tr, tr->np, frame_f, loop, &i0, &i1, &t);
      const uint8_t *p0 = pp + (size_t)i0 * 12u;
      const uint8_t *p1 = pp + (size_t)i1 * 12u;
      out_p[0] = rdf32(p0) + (rdf32(p1) - rdf32(p0)) * t;
      out_p[1] = rdf32(p0 + 4u) + (rdf32(p1 + 4u) - rdf32(p0 + 4u)) * t;
      out_p[2] = rdf32(p0 + 8u) + (rdf32(p1 + 8u) - rdf32(p0 + 8u)) * t;
    }
    if (mesh_bi == 0u && !keep_root_xy) {
      out_p[0] = 0.0f;
      out_p[1] = 0.0f;
    }
  }
}

static void sample_s4_track_bone(const struct swat4_ukx_anim_set *set,
                                 const struct swat4_ukx_anim_seq *seq,
                                 const struct swat4_ukx_bone *ref_bone,
                                 size_t mesh_bi, int anim_bi, float frame_f, int loop,
                                 float out_q[4], float out_p[3])
{
  sample_s4_track_bone_ex(set, seq, ref_bone, mesh_bi, anim_bi, frame_f, loop, 0, out_q, out_p);
}

static const char *classify_s4_aim_suffix(const char *wkey)
{
  if (!wkey || !*wkey)
    return "SMG";
  if (icontains_str(wkey, "1911") || icontains_str(wkey, "glock") ||
      (icontains_str(wkey, "colt") && !icontains_str(wkey, "m4") && !icontains_str(wkey, "accur")))
    return "HG";
  if (icontains_str(wkey, "beretta") || icontains_str(wkey, "usp") ||
      icontains_str(wkey, "python") || icontains_str(wkey, "revolver") ||
      icontains_str(wkey, "desert") || icontains_str(wkey, "scorpion") ||
      icontains_str(wkey, "ingram") || icontains_str(wkey, "tec9") ||
      icontains_str(wkey, "hg"))
    return "HG";
  if (icontains_str(wkey, "taser") || icontains_str(wkey, "stingray"))
    return "TA";
  if (icontains_str(wkey, "paint") || icontains_str(wkey, "csball"))
    return "PB";
  if (icontains_str(wkey, "super90") || icontains_str(wkey, "benelli") ||
      icontains_str(wkey, "nova") || icontains_str(wkey, "pump") ||
      icontains_str(wkey, "1187") || icontains_str(wkey, "lesslethal") ||
      icontains_str(wkey, "breachingsg") || icontains_str(wkey, "sawedoff") ||
      icontains_str(wkey, "sg"))
    return "SG";
  if (icontains_str(wkey, "ump"))
    return "UMP";
  if (icontains_str(wkey, "mp5") || icontains_str(wkey, "smg") ||
      icontains_str(wkey, "uzi") || icontains_str(wkey, "p90") ||
      icontains_str(wkey, "hk53"))
    return "SMG";
  if (icontains_str(wkey, "ak47") || icontains_str(wkey, "ak74") ||
      icontains_str(wkey, "saw"))
    return "MG";
  return "M4";
}

struct s4_mocap_desc {
  const struct swat4_ukx_anim_seq *lo_seq;
  const struct swat4_ukx_anim_seq *up_seq;
  const struct swat4_ukx_anim_seq *corpse_seq;
  float lo_frame, up_frame;
  float lo_fps, up_fps;
  float corpse_w;
  float pitch_rad;
  int lo_loop, up_loop;
  int is_aim, low_ready;
  int use_prone_fallback;
  uint32_t sig;
  char lo_name[40];
  char up_name[40];
};

static uint32_t s4_fnv1a_str(uint32_t h, const char *s)
{
  if (!s) s = "";
  for (; *s; s++) {
    uint8_t ch = (uint8_t)((*s >= 'A' && *s <= 'Z') ? (*s + 32) : *s);
    h ^= ch;
    h *= 16777619u;
  }
  h ^= 0xffu;
  h *= 16777619u;
  return h;
}

static uint32_t s4_fnv1a_u32(uint32_t h, uint32_t v)
{
  h ^= v;
  return h * 16777619u;
}

static void select_s4_mocap_desc(const struct swat4_ukx_anim_set *anims,
                                 const struct swat4_ukx_mocap_params *mp,
                                 struct s4_mocap_desc *out)
{
  memset(out, 0, sizeof *out);
  const char *sfx = classify_s4_aim_suffix(mp->weapon_key);
  out->pitch_rad = mp->aim_pitch_rad;
  out->low_ready = mp->low_ready ? 1 : 0;

  if (mp->state == 6 /* SWAT3_NPC_INCAPACITATED */) {
    const int hd = mp->hit_dir & 3;
    const uint32_t seed = mp->variant_seed;
    const struct swat4_ukx_anim_seq *die_seq = NULL;
    if (mp->was_complying) {
      die_seq = (hd == 2) ? find_s4_seq4(anims, "complyDieBack", "complyDieFront", "cComplyIncapacitated", "sDieFront")
              : (hd == 1) ? find_s4_seq4(anims, "complyDieRight", "complyDieFront", "cComplyIncapacitated", "sDieFront")
              : (hd == 3) ? find_s4_seq4(anims, "complyDieLeft", "complyDieFront", "cComplyIncapacitated", "sDieFront")
                          : find_s4_seq4(anims, "complyDieFront", "cComplyIncapacitated", "sDieFront", NULL);
    } else if (mp->was_crouched) {
      die_seq = (hd == 1) ? find_s4_seq4(anims, "cDieRight", "cDieFront", "cDropWeaponIncapacitated", "sDieRight")
              : (hd == 2) ? find_s4_seq4(anims, "cDieBack", "sDieBack1", "cDieFront", "sDieFront")
              : (hd == 3) ? find_s4_seq4(anims, "cDieLeft", "sDieLeft1", "cDieFront", "sDieFront")
                          : find_s4_seq4(anims, "cDieFront", "cDropWeaponIncapacitated", "sDieFront", NULL);
    } else {
      if (hd == 0)
        die_seq = (seed & 1u) ? find_s4_seq4(anims, "sDieFront1", "sDieFront", "sDropWeaponIncapacitated", NULL)
                              : find_s4_seq4(anims, "sDieFront", "sDieFront1", "sDropWeaponIncapacitated", NULL);
      else if (hd == 1)
        die_seq = (seed & 1u) ? find_s4_seq4(anims, "sDieRight1", "sDieRight", "sDieFront", NULL)
                              : find_s4_seq4(anims, "sDieRight", "sDieRight1", "sDieFront", NULL);
      else if (hd == 2)
        die_seq = find_s4_seq4(anims, "sDieBack1", "sDieBack", "sDieFront", NULL);
      else
        die_seq = find_s4_seq4(anims, "sDieLeft1", "sDieLeft", "sDieFront", NULL);
    }

    const struct swat4_ukx_anim_seq *corpse_seq = NULL;
    if (hd == 0)
      corpse_seq = (seed & 1u) ? find_s4_seq4(anims, "Incapacitated02", "Incapacitated01", "OnFloor", NULL)
                               : find_s4_seq4(anims, "Incapacitated01", "Incapacitated02", "OnFloor", NULL);
    else if (hd == 1)
      corpse_seq = (seed & 1u) ? find_s4_seq4(anims, "Incapacitated05", "Incapacitated03", "Incapacitated01", "OnFloor")
                               : find_s4_seq4(anims, "Incapacitated03", "Incapacitated05", "Incapacitated01", "OnFloor");
    else if (hd == 2)
      corpse_seq = find_s4_seq4(anims, "Incapacitated08", "Incapacitated04", "Incapacitated01", "OnFloor");
    else
      corpse_seq = (seed & 1u) ? find_s4_seq4(anims, "Incapacitated09", "Incapacitated06", "Incapacitated01", "OnFloor")
                               : find_s4_seq4(anims, "Incapacitated06", "Incapacitated09", "Incapacitated01", "OnFloor");

    if (!die_seq && !corpse_seq) {
      out->use_prone_fallback = 1;
      out->sig = 0xdead0001u;
      return;
    }
    if (!die_seq) {
      die_seq = corpse_seq;
      corpse_seq = NULL;
    }
    out->lo_seq = die_seq;
    out->corpse_seq = corpse_seq;
    out->lo_loop = 0;
    out->lo_fps = (die_seq->rate > 1.0f) ? die_seq->rate : 30.0f;
    float st_s = fmaxf(0.0f, mp->state_sec);
    out->lo_frame = fminf(st_s * out->lo_fps, (float)die_seq->nframes);
    if (corpse_seq) {
      float die_dur = (float)die_seq->nframes / out->lo_fps;
      if (die_dur > 1.45f) {
        out->lo_fps *= (die_dur / 1.45f);
        out->lo_frame = fminf(st_s * out->lo_fps, (float)die_seq->nframes);
        die_dur = 1.45f;
      }
      float die_frac = st_s / fmaxf(0.45f, die_dur);
      float w_raw = (die_frac - 0.48f) / 0.56f;
      if (w_raw < 0.0f) w_raw = 0.0f;
      else if (w_raw > 1.0f) w_raw = 1.0f;
      out->corpse_w = w_raw * w_raw * (3.0f - 2.0f * w_raw);
    }
    copy_str(out->lo_name, sizeof out->lo_name, die_seq->name);
    uint32_t h = 2166136261u;
    h = s4_fnv1a_u32(h, 6u);
    h = s4_fnv1a_str(h, die_seq->name);
    h = s4_fnv1a_str(h, corpse_seq ? corpse_seq->name : "");
    out->sig = h;
    return;
  }

  out->lo_loop = 1;
  out->up_loop = 1;
  out->lo_fps = 24.0f;
  out->up_fps = 24.0f;

  if (mp->state == 5 /* SWAT3_NPC_CUFFED */) {
    if (mp->state_sec < 1.15f) {
      out->lo_seq = find_s4_seq4(anims, "ComplyCuffed", "cuffsFidget", "sGetCuffedMP", "cComply");
      out->lo_loop = 0;
      out->lo_fps = out->lo_seq && out->lo_seq->rate > 1.0f ? out->lo_seq->rate : 30.0f;
      out->lo_frame = mp->state_sec * out->lo_fps;
    } else {
      out->lo_seq = (mp->role == 1 && (mp->variant_seed & 1u))
                  ? find_s4_seq4(anims, "cuffsFidgetAggressive1", "cuffsFidget", "ComplyCuffed", "sGetCuffedMP")
                  : find_s4_seq4(anims, "cuffsFidget", "cuffsFidgetAggressive2", "ComplyCuffed", "sGetCuffedMP");
      out->lo_loop = 1;
      out->lo_fps = 20.0f;
      out->lo_frame = mp->idle_sec * 20.0f;
    }
  } else if (mp->state == 4 /* SWAT3_NPC_SURRENDERING */) {
    if (mp->state_sec < 1.35f) {
      out->lo_seq = find_s4_seq4(anims, "sComply", "cComply", "complyFidgetHostage", "ComplyFidget");
      out->lo_loop = 0;
      out->lo_fps = out->lo_seq && out->lo_seq->rate > 1.0f ? out->lo_seq->rate : 30.0f;
      out->lo_frame = mp->state_sec * out->lo_fps;
    } else {
      out->lo_seq = (mp->role >= 2)
                  ? find_s4_seq4(anims, "complyFidgetHostage", "ComplyFidget", "complyFidgetScared1", "cComply")
                  : find_s4_seq4(anims, "ComplyFidget", "complyFidgetScared1", "cComply", NULL);
      out->lo_loop = 1;
      out->lo_fps = 20.0f;
      out->lo_frame = mp->idle_sec * 20.0f;
    }
  } else if (mp->cuffing) {
    out->lo_seq = find_s4_seq4(anims, "sCuffSP", "sCuffMP", "sCuffEndSP", "sStand1");
    out->lo_loop = 0;
    out->lo_fps = 30.0f;
    out->lo_frame = mp->state_sec * 30.0f;
  } else {
    const int has_wpn = (mp->role == 0 || (mp->weapon_key && mp->weapon_key[0]));
    if (mp->moving) {
      const int bwd = (mp->move_dir == SWAT4_UKX_DIR_BWD);
      const int lft = (mp->move_dir == SWAT4_UKX_DIR_LEFT);
      const int rgt = (mp->move_dir == SWAT4_UKX_DIR_RIGHT);
      const char *cand = NULL;
      if (mp->tased) {
        out->lo_seq = find_s4_seq4(anims, "sStunnedWalkFWD1", "sFlashbangWalkFWD1", "sLoopStunned", NULL);
      } else if (mp->stunned) {
        cand = "sFlashbangWalkFWD1";
      } else if (mp->gassed) {
        cand = "sGasWalkFWD1";
      } else if (mp->limping) {
        cand = mp->crouched ? (bwd ? "cWalkBWDlimp" : "cWalkFWDlimp")
                            : (bwd ? "sWalkBWDlimp" : "sWalkFWDlimp");
      } else if (mp->crouched) {
        cand = bwd ? "cWalkBWD_stealth" : lft ? "cWalkLEFT_stealth"
             : rgt ? "cWalkRIGHT_stealth" : "cWalkFWD_stealth";
      } else if (mp->role == 0) {
        if (mp->roe_dynamic || mp->running) {
          cand = bwd ? "sWalkBWD_dynamic" : lft ? "sWalkLEFT_dynamic"
               : rgt ? "sWalkRIGHT_dynamic" : "sWalkFWD_dynamic";
        } else {
          cand = bwd ? "sWalkBWD_stealth" : lft ? "sWalkLEFT_stealth"
               : rgt ? "sWalkRIGHT_stealth" : "sWalkFWD_stealth";
        }
      } else if (mp->running) {
        cand = (mp->role == 1 && ieq(sfx, "SMG")) ? "sGangRunFWDsmg"
             : (mp->role == 1 && ieq(sfx, "SG"))  ? "sGangRunFWDsg"
             : (mp->role == 1 && ieq(sfx, "HG"))  ? "sGangRunFWDhg"
             : (mp->role == 1)                    ? "sGangRunFWD"
                                                  : "sRunFWD_normal1";
      } else {
        cand = bwd ? "sWalkBWD_normal" : "sWalkFWD_normal1";
      }
      if (!out->lo_seq && cand)
        out->lo_seq = find_s4_seq(anims, cand);
      if (out->lo_seq) {
        out->lo_fps = (out->lo_seq->rate > 1.0f) ? out->lo_seq->rate : 30.0f;
        out->lo_frame = mp->stride_cycles * (float)out->lo_seq->nframes;
      }
    } else {
      /* Stationary idle */
      if (mp->tased) {
        if (mp->state_sec < 0.85f) {
          out->lo_seq = find_s4_seq4(anims, mp->crouched ? "cTaserReaction" : "sTaserReaction",
                                     "sTaserLoop", "cTaserReaction", "sLoopStunned");
          out->lo_loop = 0;
          out->lo_fps = 30.0f;
          out->lo_frame = mp->state_sec * 30.0f;
        } else {
          out->lo_seq = find_s4_seq4(anims, mp->crouched ? "cTaserLoop" : "sTaserLoop",
                                     "sTaserReaction", "sLoopStunned", NULL);
          out->lo_loop = 1;
          out->lo_fps = 24.0f;
          out->lo_frame = mp->idle_sec * 24.0f;
        }
      } else if (mp->gassed) {
        if (mp->state_sec < 0.85f) {
          out->lo_seq = find_s4_seq4(anims, mp->crouched ? "cReactionGas"
                                     : (has_wpn ? "sReactionGas" : "sReactionGasNoWeapon"),
                                     "sReactionGas", "sLoopGas1", NULL);
          out->lo_loop = 0;
          out->lo_fps = 30.0f;
          out->lo_frame = mp->state_sec * 30.0f;
        } else {
          out->lo_seq = find_s4_seq4(anims, mp->crouched ? "cLoopGas1"
                                     : (has_wpn ? "sLoopGas1" : "sLoopGas1NoWeapon"),
                                     "sLoopGas1", "sGasWalkFWD1", NULL);
          out->lo_loop = 1;
          out->lo_fps = 20.0f;
          out->lo_frame = mp->idle_sec * 20.0f;
        }
      } else if (mp->stunned) {
        if (mp->state_sec < 0.85f) {
          out->lo_seq = find_s4_seq4(anims, mp->crouched ? "cReactionFB"
                                     : (has_wpn ? "sReactionFB" : "sReactionFBnoWeapon"),
                                     "sReactionFB", "sLoopStunned", NULL);
          out->lo_loop = 0;
          out->lo_fps = 30.0f;
          out->lo_frame = mp->state_sec * 30.0f;
        } else {
          out->lo_seq = find_s4_seq4(anims, mp->crouched ? "cLoopStunned" : "sLoopStunned",
                                     mp->crouched ? "cLoopFB1NoWeapon" : "sLoopFB1noWeapon",
                                     "sLoopGas1", "sStunnedWalkFWD1");
          out->lo_loop = 1;
          out->lo_fps = 20.0f;
          out->lo_frame = mp->idle_sec * 20.0f;
        }
      } else if (mp->crouched) {
        out->lo_seq = has_wpn
                    ? find_s4_seq4(anims, "cFidgetLOWER", "cFidgetMG", "sCrouch", NULL)
                    : find_s4_seq4(anims, mp->role == 1 ? "cEnemyFidgetNoGun" : "cHostageFidget1",
                                   "cFidgetLOWER", "sCrouch", NULL);
        out->lo_fps = 14.0f;
        out->lo_frame = mp->idle_sec * 14.0f;
      } else if (mp->role == 0) {
        const char *sname = ieq(sfx, "M4")  ? "sStackUpLowReadyM4A1"
                          : ieq(sfx, "SG")  ? "sStackUpLowReadySG"
                          : ieq(sfx, "HG")  ? "sStackUpLowReadyHG"
                          : ieq(sfx, "UMP") ? "sStackUpLowReadyUMP"
                                            : "sStackUpLowReadySMG";
        out->lo_seq = find_s4_seq(anims, sname);
        out->lo_fps = 22.0f;
        out->lo_frame = mp->idle_sec * 22.0f;
      } else if (has_wpn) {
        out->lo_seq = find_s4_seq4(anims, "sStand1", "sStand2", NULL, NULL);
        out->lo_fps = 18.0f;
        out->lo_frame = mp->idle_sec * 18.0f;
      } else {
        out->lo_seq = (mp->role == 1)
                    ? find_s4_seq4(anims, "sEnemyFidgetNoGun", "sStand2", "sStand1", NULL)
                    : (mp->role == 2)
                    ? find_s4_seq4(anims, "sHostageCowerFidget1", "sCivilianFidget", "sStand1", NULL)
                    : find_s4_seq4(anims, "sCivilianFidget", "sStand1", NULL, NULL);
        out->lo_fps = 16.0f;
        out->lo_frame = mp->idle_sec * 16.0f;
      }
    }

    if (!mp->stunned && !mp->gassed && !mp->tased) {
      if (mp->hit_flinch && mp->hit_flinch_sec < 0.55f) {
        const int hd = mp->hit_dir & 3;
        if (mp->crouched) {
          out->up_seq = (hd == 1) ? find_s4_seq4(anims, "cHitChestRight", "cHitChestFront", "sHitChestRightQuick", "cFlinch")
                      : (hd == 2) ? find_s4_seq4(anims, "cHitChestBack", "cHitChestFront", "sHitChestBackQuick", "cFlinch")
                      : (hd == 3) ? find_s4_seq4(anims, "cHitChestLeft", "cHitChestFront", "sHitChestLeftQuick", "cFlinch")
                                  : find_s4_seq4(anims, "cHitChestFront", "sHitChestFrontQuick", "cFlinch", NULL);
        } else {
          out->up_seq = (hd == 1) ? find_s4_seq4(anims, "sHitChestRightQuick", "sHitChestRight", "sHitChestFrontQuick", "sFlinch")
                      : (hd == 2) ? find_s4_seq4(anims, "sHitChestBackQuick", "sHitChestBack", "sHitChestFrontQuick", "sFlinch")
                      : (hd == 3) ? find_s4_seq4(anims, "sHitChestLeftQuick", "sHitChestLeft", "sHitChestFrontQuick", "sFlinch")
                                  : find_s4_seq4(anims, "sHitChestFrontQuick", "sHitChestFront", "sFlinch", NULL);
        }
        out->up_loop = 0;
        out->up_fps = 30.0f;
        out->up_frame = mp->hit_flinch_sec * 30.0f;
        out->is_aim = 0;
      } else if (mp->reloading && has_wpn) {
        out->up_seq = ieq(sfx, "HG") ? find_s4_seq4(anims, "reloadHG", "reloadHGempty", "reloadSMG", NULL)
                    : ieq(sfx, "SG") ? find_s4_seq4(anims, "reloadSG", "reloadSGloop", "reloadM4A1full", NULL)
                    : ieq(sfx, "MG") ? find_s4_seq4(anims, "reloadMG", "reloadM4A1full", "reloadSMG", NULL)
                    : ieq(sfx, "TA") ? find_s4_seq4(anims, "reloadTaser", "reloadHG", NULL, NULL)
                    : ieq(sfx, "M4") ? find_s4_seq4(anims, "reloadM4A1full", "reloadM4A1empty", "reloadSMG", NULL)
                                     : find_s4_seq4(anims, "reloadSMG", "reloadSMGempty", "reloadM4A1full", NULL);
        out->up_loop = 0;
        out->up_fps = 30.0f;
        out->up_frame = mp->reload_sec * 30.0f;
        out->is_aim = 0;
      } else if (has_wpn && mp->firing && mp->fire_sec < 0.25f) {
        out->up_seq = ieq(sfx, "M4") ? find_s4_seq4(anims, "sFire_M4A1", "sFire_SMG", "AimCenter_M4", NULL)
                    : ieq(sfx, "SG") ? find_s4_seq4(anims, "sFireSGnova", "sFire_M4A1", "AimCenter_SG", NULL)
                    : ieq(sfx, "HG") ? find_s4_seq4(anims, "sFire_PythonHG", "sFire_SMG", "AimCenter_HG", NULL)
                    : ieq(sfx, "MG") ? find_s4_seq4(anims, "sFire_AK47auto", "sFire_M4A1auto", "AimCenter_MG", NULL)
                                     : find_s4_seq4(anims, "sFire_SMG", "sFire_M4A1", "AimCenter_SMG", NULL);
        out->up_loop = 0;
        out->up_fps = 30.0f;
        out->up_frame = mp->fire_sec * 30.0f;
        out->is_aim = 1;
      } else if (has_wpn) {
        char up_buf[40], fb_buf[40];
        snprintf(up_buf, sizeof up_buf, "%s%s_%s",
                 mp->crouched ? "c" : "",
                 mp->low_ready ? "LowReady" : "AimCenter", sfx);
        snprintf(fb_buf, sizeof fb_buf, "%sAimCenter_%s", mp->crouched ? "c" : "", sfx);
        out->up_seq = find_s4_seq4(anims, up_buf, fb_buf,
                                   mp->crouched ? "cAimCenter_M4" : "AimCenter_M4", NULL);
        out->up_loop = 1;
        out->up_fps = 24.0f;
        out->up_frame = 0.0f;
        out->is_aim = 1;
      }
    }
  }

  if (!out->lo_seq)
    out->lo_seq = find_s4_seq(anims, "sStand1");
  copy_str(out->lo_name, sizeof out->lo_name, out->lo_seq ? out->lo_seq->name : "");
  copy_str(out->up_name, sizeof out->up_name, out->up_seq ? out->up_seq->name : "");

  uint32_t h = 2166136261u;
  h = s4_fnv1a_u32(h, (uint32_t)mp->state);
  h = s4_fnv1a_str(h, out->lo_name);
  h = s4_fnv1a_str(h, out->up_name);
  h = s4_fnv1a_u32(h, (uint32_t)((out->is_aim & 1) | ((out->low_ready & 1) << 1)));
  out->sig = h;
}

static void sample_s4_seq_local_array(const struct swat4_ukx_mesh *ukx,
                                      const struct swat4_ukx_anim_set *anims,
                                      const struct swat4_ukx_anim_seq *seq,
                                      float frame, int loop,
                                      float out_lq[][4], float out_lp[][3])
{
  int8_t bmap[128];
  build_s4_bone_map(ukx, anims, seq, bmap);
  for (size_t i = 0; i < ukx->nbones; i++) {
    float aq[4], ap[3];
    sample_s4_track_bone(anims, seq, &ukx->bones[i], i, bmap[i], frame, loop, aq, ap);
    float s = (i == 0u) ? 1.0f : -1.0f;
    out_lq[i][0] = aq[0] * s;
    out_lq[i][1] = aq[1] * s;
    out_lq[i][2] = aq[2] * s;
    out_lq[i][3] = aq[3];
    memcpy(out_lp[i], ap, 12u);
  }
}

static int eval_s4_pose_local(const struct swat4_ukx_mesh *ukx,
                               const struct swat4_ukx_anim_set *anims,
                               const struct s4_mocap_desc *desc,
                               float out_lq[][4], float out_lp[][3])
{
  if (ukx->nbones > 128u || !desc->lo_seq)
    return 0;

  if (desc->corpse_seq && desc->corpse_w > 0.001f) {
    if (desc->corpse_w >= 0.999f) {
      sample_s4_seq_local_array(ukx, anims, desc->corpse_seq, 0.0f, 0, out_lq, out_lp);
      return 1;
    }
    float lq_corpse[128][4], lp_corpse[128][3];
    sample_s4_seq_local_array(ukx, anims, desc->lo_seq, desc->lo_frame, desc->lo_loop, out_lq, out_lp);
    sample_s4_seq_local_array(ukx, anims, desc->corpse_seq, 0.0f, 0, lq_corpse, lp_corpse);
    const float w = desc->corpse_w;
    for (size_t i = 0; i < ukx->nbones; i++) {
      qnlerp(out_lq[i], lq_corpse[i], w, out_lq[i]);
      for (size_t j = 0; j < 3u; j++)
        out_lp[i][j] += (lp_corpse[i][j] - out_lp[i][j]) * w;
    }
    return 1;
  }

  sample_s4_seq_local_array(ukx, anims, desc->lo_seq, desc->lo_frame, desc->lo_loop, out_lq, out_lp);
  if (!desc->up_seq)
    return 1;

  int b_spine = find_exact_bone(ukx, "Bip01_Spine");
  if (b_spine <= 0)
    return 1;

  float lq_up[128][4], lp_up[128][3];
  sample_s4_seq_local_array(ukx, anims, desc->up_seq, desc->up_frame, desc->up_loop, lq_up, lp_up);

  /* The splice needs world rotations only along the spine's ancestor chain. */
  uint8_t ancestors[128];
  size_t depth = 0;
  for (int i = ukx->bones[b_spine].parent_idx; i > 0; i = ukx->bones[i].parent_idx)
    ancestors[depth++] = (uint8_t)i;

  float wq_up[4], wq_lo[4];
  memcpy(wq_up, lq_up[0], sizeof wq_up);
  memcpy(wq_lo, out_lq[0], sizeof wq_lo);
  while (depth > 0) {
    size_t i = ancestors[--depth];
    float next_up[4], next_lo[4];
    qmul(wq_up, lq_up[i], next_up);
    qmul(wq_lo, out_lq[i], next_lo);
    memcpy(wq_up, next_up, sizeof wq_up);
    memcpy(wq_lo, next_lo, sizeof wq_lo);
  }

  float q_spine_corr[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
  if (desc->is_aim && !desc->low_ready) {
    float pitch_clamped = fmaxf(-0.50f, fminf(0.50f, desc->pitch_rad));
    qaxis(1.0f, 0.0f, 0.0f, pitch_clamped, q_spine_corr);
  }

  for (size_t i = 0; i < ukx->nbones; i++) {
    if (!bone_in_subtree(ukx->bones, (int)i, b_spine))
      continue;
    if ((int)i == b_spine) {
      float wq_spine[4], wq_target[4];
      qmul(wq_up, lq_up[i], wq_spine);
      qmul(q_spine_corr, wq_spine, wq_target);
      float inv_par[4] = { -wq_lo[0], -wq_lo[1], -wq_lo[2], wq_lo[3] };
      qmul(inv_par, wq_target, out_lq[i]);
    } else {
      memcpy(out_lq[i], lq_up[i], 16u);
    }
    memcpy(out_lp[i], lp_up[i], 12u);
  }
  return 1;
}

static int skin_s4_pose_local(const struct swat4_ukx_mesh *ukx,
                              const char *sfx,
                              float lq_pose[][4],
                              float lp_pose[][3],
                              struct swat3_vec3 *out_pos,
                              size_t max_pos,
                              struct swat3_gsm *out_gsm,
                              struct swat4_ukx_sockets *out_sockets)
{
  enum { SWAT4_UKX_MAX_POSE = 8192 };
  if (!ukx || !out_pos || !out_gsm || ukx->npoints == 0 ||
      ukx->npoints > max_pos || ukx->npoints > SWAT4_UKX_MAX_POSE ||
      ukx->nbones == 0 || ukx->nbones > 128u)
    return -1;

  float wq_bind[128][4], wp_bind[128][3];
  float wq_pose[128][4], wp_pose[128][3];
  for (size_t i = 0; i < ukx->nbones; i++) {
    const struct swat4_ukx_bone *b = &ukx->bones[i];
    float s = (i == 0u) ? 1.0f : -1.0f;
    float cq[4] = { b->quat[0] * s, b->quat[1] * s, b->quat[2] * s, b->quat[3] };
    if (i == 0u) {
      memcpy(wq_bind[0], cq, 16u);
      memcpy(wp_bind[0], b->pos, 12u);
      memcpy(wq_pose[0], lq_pose[0], 16u);
      memcpy(wp_pose[0], lp_pose[0], 12u);
    } else {
      int par = b->parent_idx;
      qmul(wq_bind[par], cq, wq_bind[i]);
      float rp_b[3] = { b->pos[0], b->pos[1], b->pos[2] };
      qrot(wq_bind[par], rp_b);
      wp_bind[i][0] = wp_bind[par][0] + rp_b[0];
      wp_bind[i][1] = wp_bind[par][1] + rp_b[1];
      wp_bind[i][2] = wp_bind[par][2] + rp_b[2];

      qmul(wq_pose[par], lq_pose[i], wq_pose[i]);
      float rp_p[3] = { lp_pose[i][0], lp_pose[i][1], lp_pose[i][2] };
      qrot(wq_pose[par], rp_p);
      wp_pose[i][0] = wp_pose[par][0] + rp_p[0];
      wp_pose[i][1] = wp_pose[par][1] + rp_p[1];
      wp_pose[i][2] = wp_pose[par][2] + rp_p[2];
    }
  }

  float dq[128][4];
  float bm[128][12];
  for (size_t b = 0; b < ukx->nbones; b++) {
    float inv[4] = { -wq_bind[b][0], -wq_bind[b][1], -wq_bind[b][2], wq_bind[b][3] };
    qmul(wq_pose[b], inv, dq[b]);
    float e0[3] = {1.f, 0.f, 0.f}, e1[3] = {0.f, 1.f, 0.f}, e2[3] = {0.f, 0.f, 1.f};
    float bp[3] = { wp_bind[b][0], wp_bind[b][1], wp_bind[b][2] };
    qrot(dq[b], e0);
    qrot(dq[b], e1);
    qrot(dq[b], e2);
    qrot(dq[b], bp);
    bm[b][0] = e0[0]; bm[b][1] = e1[0]; bm[b][2]  = e2[0]; bm[b][3]  = wp_pose[b][0] - bp[0];
    bm[b][4] = e0[1]; bm[b][5] = e1[1]; bm[b][6]  = e2[1]; bm[b][7]  = wp_pose[b][1] - bp[1];
    bm[b][8] = e0[2]; bm[b][9] = e1[2]; bm[b][10] = e2[2]; bm[b][11] = wp_pose[b][2] - bp[2];
  }

  float wsum[SWAT4_UKX_MAX_POSE];
  struct swat3_vec3 accum[SWAT4_UKX_MAX_POSE];
  memset(wsum, 0, ukx->npoints * sizeof wsum[0]);
  memset(accum, 0, ukx->npoints * sizeof accum[0]);

  for (size_t k = 0; k < ukx->ninfls; k++) {
    const struct swat4_ukx_infl *inf = &ukx->infls[k];
    if (inf->pt_idx >= ukx->npoints || inf->bone_idx >= ukx->nbones || inf->weight <= 0.0f)
      continue;
    uint16_t pi = inf->pt_idx, bi = inf->bone_idx;
    const float *m = bm[bi];
    const float px = ukx->points[pi].x, py = ukx->points[pi].y, pz = ukx->points[pi].z;
    const float w = inf->weight;
    accum[pi].x += (m[0] * px + m[1] * py + m[2] * pz + m[3]) * w;
    accum[pi].y += (m[4] * px + m[5] * py + m[6] * pz + m[7]) * w;
    accum[pi].z += (m[8] * px + m[9] * py + m[10] * pz + m[11]) * w;
    wsum[pi] += w;
  }

  float sc = SWAT4_UU_TO_INCHES;
  for (size_t i = 0; i < ukx->npoints; i++) {
    struct swat3_vec3 pt = ukx->points[i];
    if (wsum[i] > 1e-4f) {
      pt.x = accum[i].x / wsum[i];
      pt.y = accum[i].y / wsum[i];
      pt.z = accum[i].z / wsum[i];
    }
    out_pos[i] = (struct swat3_vec3){ -pt.x * sc, pt.z * sc, -pt.y * sc };
  }

  *out_gsm = ukx->gsm;
  out_gsm->pos = out_pos;
  out_gsm->bmin = out_gsm->bmax = out_pos[0];
  for (size_t i = 1; i < ukx->npoints; i++) {
    struct swat3_vec3 v = out_pos[i];
    if (v.x < out_gsm->bmin.x) out_gsm->bmin.x = v.x;
    if (v.y < out_gsm->bmin.y) out_gsm->bmin.y = v.y;
    if (v.z < out_gsm->bmin.z) out_gsm->bmin.z = v.z;
    if (v.x > out_gsm->bmax.x) out_gsm->bmax.x = v.x;
    if (v.y > out_gsm->bmax.y) out_gsm->bmax.y = v.y;
    if (v.z > out_gsm->bmax.z) out_gsm->bmax.z = v.z;
  }
  if (out_gsm->bmin.y < -1.5f) {
    float lift = -1.5f - out_gsm->bmin.y;
    float lift_uu = lift / sc;
    for (size_t i = 0; i < ukx->npoints; i++)
      out_pos[i].y += lift;
    out_gsm->bmin.y += lift;
    out_gsm->bmax.y += lift;
    for (size_t k = 0; k < ukx->nbones; k++)
      wp_pose[k][2] += lift_uu;
  }

  if (out_sockets) {
    memset(out_sockets, 0, sizeof *out_sockets);
    int b_head = find_bone(ukx, "Bip01_Head");
    int b_r_hd = find_bone(ukx, "Bip01_R_Hand");
    int b_l_hd = find_bone(ukx, "Bip01_L_Hand");
    int b_grip = find_bone(ukx, "GripRhand");
    int hi = (b_head >= 0) ? b_head : 0;
    memcpy(out_sockets->head_wq, wq_pose[hi], 16u);
    memcpy(out_sockets->head_wp, wp_pose[hi], 12u);
    if (ukx->sock_head.valid && ukx->sock_head.bone_idx >= 0 &&
        (size_t)ukx->sock_head.bone_idx < ukx->nbones) {
      int sb = ukx->sock_head.bone_idx;
      float o[3] = { ukx->sock_head.orig[0], ukx->sock_head.orig[1], ukx->sock_head.orig[2] };
      memcpy(out_sockets->head_x, ukx->sock_head.x, 12u);
      memcpy(out_sockets->head_y, ukx->sock_head.y, 12u);
      memcpy(out_sockets->head_z, ukx->sock_head.z, 12u);
      qrot(wq_pose[sb], o);
      qrot(wq_pose[sb], out_sockets->head_x);
      qrot(wq_pose[sb], out_sockets->head_y);
      qrot(wq_pose[sb], out_sockets->head_z);
      out_sockets->head_orig[0] = wp_pose[sb][0] + o[0];
      out_sockets->head_orig[1] = wp_pose[sb][1] + o[1];
      out_sockets->head_orig[2] = wp_pose[sb][2] + o[2];
      out_sockets->has_head_coords = 1;
    }

    const struct swat4_ukx_attach_coord *wsc =
        (sfx && ieq(sfx, "SG") && ukx->sock_grip_sg.valid) ? &ukx->sock_grip_sg : &ukx->sock_grip;
    if (wsc->valid && wsc->bone_idx >= 0 && (size_t)wsc->bone_idx < ukx->nbones) {
      int wb = wsc->bone_idx;
      float o[3] = { wsc->orig[0], wsc->orig[1], wsc->orig[2] };
      memcpy(out_sockets->wpn_x, wsc->x, 12u);
      memcpy(out_sockets->wpn_y, wsc->y, 12u);
      memcpy(out_sockets->wpn_z, wsc->z, 12u);
      qrot(wq_pose[wb], o);
      qrot(wq_pose[wb], out_sockets->wpn_x);
      qrot(wq_pose[wb], out_sockets->wpn_y);
      qrot(wq_pose[wb], out_sockets->wpn_z);
      out_sockets->wpn_orig[0] = wp_pose[wb][0] + o[0];
      out_sockets->wpn_orig[1] = wp_pose[wb][1] + o[1];
      out_sockets->wpn_orig[2] = wp_pose[wb][2] + o[2];
      out_sockets->has_wpn_coords = 1;
    }
    if (b_grip >= 0 && (size_t)b_grip < ukx->nbones) {
      memcpy(out_sockets->grip_wq, wq_pose[b_grip], 16u);
      memcpy(out_sockets->grip_wp, wp_pose[b_grip], 12u);
      out_sockets->has_grip_q = 1;
      out_sockets->r_hand_gsm = (struct swat3_vec3){
        -wp_pose[b_grip][0] * sc, wp_pose[b_grip][2] * sc, -wp_pose[b_grip][1] * sc
      };
    } else if (b_r_hd >= 0 && (size_t)b_r_hd < ukx->nbones) {
      out_sockets->r_hand_gsm = (struct swat3_vec3){
        -wp_pose[b_r_hd][0] * sc, wp_pose[b_r_hd][2] * sc, -wp_pose[b_r_hd][1] * sc
      };
    }
    if (b_l_hd >= 0 && (size_t)b_l_hd < ukx->nbones) {
      out_sockets->l_hand_gsm = (struct swat3_vec3){
        -wp_pose[b_l_hd][0] * sc, wp_pose[b_l_hd][2] * sc, -wp_pose[b_l_hd][1] * sc
      };
    }
    out_sockets->valid = 1;
  }
  return 0;
}

static int eval_s4_blend_pose(const struct swat4_ukx_mesh *ukx,
                              const struct swat4_ukx_anim_set *anims,
                              const struct swat4_ukx_pose_blend *blend, int current,
                              float lq[128][4], float lp[128][3])
{
  const int state = current ? blend->cur_state : blend->prev_state;
  struct s4_mocap_desc desc = {0};
  if (state == 6 /* SWAT3_NPC_INCAPACITATED */) {
    const struct swat4_ukx_mocap_params mp = {
      .state = state,
      .state_sec = current ? blend->cur_state_sec : blend->prev_state_sec,
      .was_crouched = current ? blend->cur_was_crouched : blend->prev_was_crouched,
      .was_complying = current ? blend->cur_was_complying : blend->prev_was_complying,
      .hit_dir = current ? blend->cur_hit_dir : blend->prev_hit_dir,
      .variant_seed = current ? blend->cur_variant_seed : blend->prev_variant_seed
    };
    select_s4_mocap_desc(anims, &mp, &desc);
    return eval_s4_pose_local(ukx, anims, &desc, lq, lp);
  }

  desc.lo_seq = find_s4_seq(anims, current ? blend->cur_lo : blend->prev_lo);
  if (!desc.lo_seq)
    return 0;
  const char *up = current ? blend->cur_up : blend->prev_up;
  desc.up_seq = up[0] ? find_s4_seq(anims, up) : NULL;
  desc.lo_frame = current ? blend->cur_lo_frame : blend->prev_lo_frame;
  desc.up_frame = current ? blend->cur_up_frame : blend->prev_up_frame;
  desc.lo_loop = current ? blend->cur_lo_loop : blend->prev_lo_loop;
  desc.up_loop = current ? blend->cur_up_loop : blend->prev_up_loop;
  desc.is_aim = current ? blend->cur_is_aim : blend->prev_is_aim;
  desc.low_ready = current ? blend->cur_low_ready : blend->prev_low_ready;
  desc.pitch_rad = current ? blend->cur_pitch : blend->prev_pitch;
  return eval_s4_pose_local(ukx, anims, &desc, lq, lp);
}

/* Output may alias either input pose, including the saved transition source. */
static void blend_s4_local_poses(size_t nbones,
                                 float src_lq[128][4], float src_lp[128][3],
                                 float cur_lq[128][4], float cur_lp[128][3],
                                 float w, float out_lq[128][4], float out_lp[128][3])
{
  for (size_t i = 0; i < nbones; i++) {
    float q[4];
    qnlerp(src_lq[i], cur_lq[i], w, q);
    memcpy(out_lq[i], q, sizeof q);
    for (size_t j = 0; j < 3u; j++)
      out_lp[i][j] = src_lp[i][j] + (cur_lp[i][j] - src_lp[i][j]) * w;
  }
}

static void s4_blend_current_to_previous(struct swat4_ukx_pose_blend *blend)
{
  copy_str(blend->prev_lo, sizeof blend->prev_lo, blend->cur_lo);
  copy_str(blend->prev_up, sizeof blend->prev_up, blend->cur_up);
  blend->prev_state = blend->cur_state;
  blend->prev_lo_frame = blend->cur_lo_frame;
  blend->prev_up_frame = blend->cur_up_frame;
  blend->prev_lo_fps = blend->cur_lo_fps;
  blend->prev_up_fps = blend->cur_up_fps;
  blend->prev_lo_loop = blend->cur_lo_loop;
  blend->prev_up_loop = blend->cur_up_loop;
  blend->prev_is_aim = blend->cur_is_aim;
  blend->prev_low_ready = blend->cur_low_ready;
  blend->prev_pitch = blend->cur_pitch;
  blend->prev_state_sec = blend->cur_state_sec;
  blend->prev_was_crouched = blend->cur_was_crouched;
  blend->prev_was_complying = blend->cur_was_complying;
  blend->prev_hit_dir = blend->cur_hit_dir;
  blend->prev_variant_seed = blend->cur_variant_seed;
}

int swat4_ukx_pose_mocap_gsm_blended(const struct swat4_ukx_mesh *ukx,
                                     const struct swat4_ukx_anim_set *anims,
                                     const struct swat4_ukx_mocap_params *mp,
                                     double time_sec,
                                     struct swat4_ukx_pose_blend *blend,
                                     struct swat3_vec3 *out_pos,
                                     size_t max_pos,
                                     struct swat3_gsm *out_gsm,
                                     struct swat4_ukx_sockets *out_sockets)
{
  if (!ukx || !anims || !mp || ukx->nbones < 48u || ukx->nbones > 128u)
    return -1;

  struct s4_mocap_desc desc;
  select_s4_mocap_desc(anims, mp, &desc);
  if (desc.use_prone_fallback || !desc.lo_seq) {
    if (blend)
      blend->valid = 0u;
    return swat4_ukx_pose_gsm_ex(ukx, SWAT4_UKX_POSE_PRONE, 0.0f, 0.0f,
                                 out_pos, max_pos, out_gsm, out_sockets);
  }

  float lq_cur[128][4], lp_cur[128][3];
  if (!eval_s4_pose_local(ukx, anims, &desc, lq_cur, lp_cur))
    return -1;

  if (blend) {
    if (!blend->valid) {
      memset(blend, 0, sizeof *blend);
      blend->valid = 1u;
      blend->active_sig = desc.sig;
      blend->cur_state = (uint8_t)mp->state;
      blend->prev_state = (uint8_t)mp->state;
      copy_str(blend->cur_lo, sizeof blend->cur_lo, desc.lo_name);
      copy_str(blend->cur_up, sizeof blend->cur_up, desc.up_name);
      blend->cur_lo_frame = desc.lo_frame;
      blend->cur_up_frame = desc.up_frame;
      blend->cur_lo_fps = desc.lo_fps;
      blend->cur_up_fps = desc.up_fps;
      blend->cur_lo_loop = (uint8_t)desc.lo_loop;
      blend->cur_up_loop = (uint8_t)desc.up_loop;
      blend->cur_is_aim = (uint8_t)desc.is_aim;
      blend->cur_low_ready = (uint8_t)desc.low_ready;
      blend->cur_pitch = desc.pitch_rad;
      blend->cur_state_sec = mp->state_sec;
      blend->cur_was_crouched = (uint8_t)(mp->was_crouched ? 1u : 0u);
      blend->cur_was_complying = (uint8_t)(mp->was_complying ? 1u : 0u);
      blend->cur_hit_dir = (uint8_t)(mp->hit_dir & 3);
      blend->cur_variant_seed = mp->variant_seed;
      blend->blend_t = 1.0f;
      blend->blend_dur = 0.20f;
      blend->last_time_sec = time_sec;
    } else {
      double raw_dt = time_sec - blend->last_time_sec;
      float dt_s = (raw_dt > 0.0) ? (raw_dt > 0.25 ? 0.25f : (float)raw_dt) : 0.0f;
      blend->last_time_sec = time_sec;
      /* Another hit can restart the same one-shot before it finishes. */
      const int flinch_restart = raw_dt >= 0.0 && mp->hit_flinch &&
                                 mp->hit_flinch_sec < 0.55f && desc.up_seq &&
                                 desc.up_frame < blend->cur_up_frame;
      const int transitioned = (desc.sig != blend->active_sig) || flinch_restart;
      if (blend->blend_t < 1.0f) {
        if (!blend->use_snap) {
          blend->prev_lo_frame += dt_s * blend->prev_lo_fps;
          blend->prev_up_frame += dt_s * blend->prev_up_fps;
          blend->prev_state_sec += dt_s;
        }
        float inc = (blend->blend_dur > 1e-4f) ? (dt_s / blend->blend_dur) : 1.0f;
        blend->blend_t = fminf(1.0f, blend->blend_t + inc);
      }
      if (transitioned) {
        blend->cur_lo_frame += dt_s * blend->cur_lo_fps;
        blend->cur_up_frame += dt_s * blend->cur_up_fps;
        blend->cur_state_sec += dt_s;
        blend->use_snap = blend->use_snap && blend->snap_nbones == ukx->nbones;
        if (blend->blend_t < 0.999f) {
          float lq_old[128][4], lp_old[128][3];
          if (eval_s4_blend_pose(ukx, anims, blend, 1, lq_old, lp_old)) {
            if (blend->use_snap ||
                eval_s4_blend_pose(ukx, anims, blend, 0, blend->snap_lq, blend->snap_lp)) {
              float w_cur = blend->blend_t * blend->blend_t * (3.0f - 2.0f * blend->blend_t);
              blend_s4_local_poses(ukx->nbones, blend->snap_lq, blend->snap_lp, lq_old, lp_old,
                                    w_cur, blend->snap_lq, blend->snap_lp);
            } else {
              memcpy(blend->snap_lq, lq_old, ukx->nbones * sizeof lq_old[0]);
              memcpy(blend->snap_lp, lp_old, ukx->nbones * sizeof lp_old[0]);
            }
            blend->snap_nbones = (uint16_t)ukx->nbones;
            blend->use_snap = 1u;
          } else {
            s4_blend_current_to_previous(blend);
            blend->use_snap = 0u;
          }
        } else {
          blend->use_snap = 0u;
          s4_blend_current_to_previous(blend);
        }
        blend->active_sig = desc.sig;
        blend->blend_t = 0.0f;
        blend->blend_dur = (mp->state == 6) ? 0.14f
                         : (mp->hit_flinch) ? 0.08f
                                            : 0.20f;
      }

      if (blend->blend_t >= 1.0f) {
        blend->blend_t = 1.0f;
        blend->use_snap = 0u;
      }

      copy_str(blend->cur_lo, sizeof blend->cur_lo, desc.lo_name);
      copy_str(blend->cur_up, sizeof blend->cur_up, desc.up_name);
      blend->cur_state = (uint8_t)mp->state;
      blend->cur_lo_frame = desc.lo_frame;
      blend->cur_up_frame = desc.up_frame;
      blend->cur_lo_fps = desc.lo_fps;
      blend->cur_up_fps = desc.up_fps;
      blend->cur_lo_loop = (uint8_t)desc.lo_loop;
      blend->cur_up_loop = (uint8_t)desc.up_loop;
      blend->cur_is_aim = (uint8_t)desc.is_aim;
      blend->cur_low_ready = (uint8_t)desc.low_ready;
      blend->cur_pitch = desc.pitch_rad;
      blend->cur_state_sec = mp->state_sec;
      blend->cur_was_crouched = (uint8_t)(mp->was_crouched ? 1u : 0u);
      blend->cur_was_complying = (uint8_t)(mp->was_complying ? 1u : 0u);
      blend->cur_hit_dir = (uint8_t)(mp->hit_dir & 3);
      blend->cur_variant_seed = mp->variant_seed;

      if (blend->blend_t < 0.999f) {
        float w = blend->blend_t * blend->blend_t * (3.0f - 2.0f * blend->blend_t);
        if (blend->use_snap && blend->snap_nbones == ukx->nbones) {
          blend_s4_local_poses(ukx->nbones, blend->snap_lq, blend->snap_lp,
                                lq_cur, lp_cur, w, lq_cur, lp_cur);
        } else if (blend->prev_lo[0]) {
          float lq_prev[128][4], lp_prev[128][3];
          if (eval_s4_blend_pose(ukx, anims, blend, 0, lq_prev, lp_prev))
            blend_s4_local_poses(ukx->nbones, lq_prev, lp_prev,
                                  lq_cur, lp_cur, w, lq_cur, lp_cur);
        }
      }
    }
  }

  return skin_s4_pose_local(ukx, classify_s4_aim_suffix(mp->weapon_key),
                            lq_cur, lp_cur, out_pos, max_pos, out_gsm, out_sockets);
}

int swat4_ukx_pose_mocap_gsm(const struct swat4_ukx_mesh *ukx,
                             const struct swat4_ukx_anim_set *anims,
                             const struct swat4_ukx_mocap_params *mp,
                             struct swat3_vec3 *out_pos,
                             size_t max_pos,
                             struct swat3_gsm *out_gsm,
                             struct swat4_ukx_sockets *out_sockets)
{
  return swat4_ukx_pose_mocap_gsm_blended(ukx, anims, mp, 0.0, NULL,
                                          out_pos, max_pos, out_gsm, out_sockets);
}

int swat4_ukx_pose_gsm(const struct swat4_ukx_mesh *ukx,
                       enum swat4_ukx_pose_kind pose,
                       float walk_phase,
                       float aim_pitch_rad,
                       struct swat3_vec3 *out_pos,
                       size_t max_pos,
                       struct swat3_gsm *out_gsm)
{
  return swat4_ukx_pose_gsm_ex(ukx, pose, walk_phase, aim_pitch_rad,
                               out_pos, max_pos, out_gsm, NULL);
}

/* swat3_canvas_draw_gsm_world_skinned anchors world placement at
 * (0.5*(bmin.x+bmax.x), bmin.y, 0.5*(bmin.z+bmax.z)) = character foot_pos.
 * Expand half-extents symmetrically around the character anchor so bmin..bmax
 * conservatively encloses every transformed attachment vertex without shifting
 * the attachment relative to the character skeleton. */
static void bound_attached_gear_gsm(const struct swat3_gsm *char_posed,
                                    struct swat3_vec3 *out_pos,
                                    uint32_t npos,
                                    struct swat3_gsm *out_gsm)
{
  const float cx = 0.5f * (char_posed->bmin.x + char_posed->bmax.x);
  const float cz = 0.5f * (char_posed->bmin.z + char_posed->bmax.z);
  const float base_y = char_posed->bmin.y;
  float hx = 0.5f * (char_posed->bmax.x - char_posed->bmin.x);
  float hz = 0.5f * (char_posed->bmax.z - char_posed->bmin.z);
  float max_y = char_posed->bmax.y;
  for (uint32_t i = 0; i < npos; i++) {
    if (out_pos[i].y < base_y)
      out_pos[i].y = base_y;
    float dx = fabsf(out_pos[i].x - cx);
    float dz = fabsf(out_pos[i].z - cz);
    if (dx > hx) hx = dx;
    if (dz > hz) hz = dz;
    if (out_pos[i].y > max_y) max_y = out_pos[i].y;
  }
  out_gsm->bmin = (struct swat3_vec3){ cx - hx, base_y, cz - hz };
  out_gsm->bmax = (struct swat3_vec3){ cx + hx, max_y,  cz + hz };
}

int swat4_ukx_transform_head_gear(const struct swat3_gsm *gear_ue2,
                                  const struct swat4_ukx_sockets *sockets,
                                  const struct swat3_gsm *char_posed,
                                  struct swat3_vec3 *out_pos,
                                  size_t max_pos,
                                  struct swat3_gsm *out_gsm)
{
  if (!gear_ue2 || !sockets || !sockets->valid || !char_posed ||
      !out_pos || !out_gsm || gear_ue2->npos == 0 || gear_ue2->npos > max_pos)
    return -1;
  const float s = SWAT4_UU_TO_INCHES;
  for (uint32_t i = 0; i < gear_ue2->npos; i++) {
    struct swat3_vec3 pt = gear_ue2->pos[i];
    float px, py, pz;
    if (sockets->has_head_coords) {
      px = sockets->head_orig[0] + pt.x * sockets->head_x[0] +
           pt.y * sockets->head_y[0] + pt.z * sockets->head_z[0];
      py = sockets->head_orig[1] + pt.x * sockets->head_x[1] +
           pt.y * sockets->head_y[1] + pt.z * sockets->head_z[1];
      pz = sockets->head_orig[2] + pt.x * sockets->head_x[2] +
           pt.y * sockets->head_y[2] + pt.z * sockets->head_z[2];
    } else {
      float v[3] = { pt.x, pt.y, pt.z };
      qrot(sockets->head_wq, v);
      px = sockets->head_wp[0] + v[0];
      py = sockets->head_wp[1] + v[1];
      pz = sockets->head_wp[2] + v[2];
    }
    out_pos[i] = (struct swat3_vec3){ -px * s, pz * s, -py * s };
  }
  *out_gsm = *gear_ue2;
  out_gsm->pos = out_pos;
  bound_attached_gear_gsm(char_posed, out_pos, gear_ue2->npos, out_gsm);
  return 0;
}

int swat4_ukx_transform_hand_weapon(const struct swat3_gsm *wpn_ue2,
                                    const struct swat4_ukx_sockets *sockets,
                                    float aim_pitch_rad,
                                    const struct swat3_gsm *char_posed,
                                    struct swat3_vec3 *out_pos,
                                    size_t max_pos,
                                    struct swat3_gsm *out_gsm)
{
  if (!wpn_ue2 || !sockets || !sockets->valid || !char_posed ||
      !out_pos || !out_gsm || wpn_ue2->npos == 0 || wpn_ue2->npos > max_pos)
    return -1;
  if (sockets->has_wpn_coords) {
    const float sc = SWAT4_UU_TO_INCHES;
    for (uint32_t i = 0; i < wpn_ue2->npos; i++) {
      struct swat3_vec3 pt = wpn_ue2->pos[i];
      float px = sockets->wpn_orig[0] + pt.x * sockets->wpn_x[0] +
                 pt.y * sockets->wpn_y[0] + pt.z * sockets->wpn_z[0];
      float py = sockets->wpn_orig[1] + pt.x * sockets->wpn_x[1] +
                 pt.y * sockets->wpn_y[1] + pt.z * sockets->wpn_z[1];
      float pz = sockets->wpn_orig[2] + pt.x * sockets->wpn_x[2] +
                 pt.y * sockets->wpn_y[2] + pt.z * sockets->wpn_z[2];
      out_pos[i] = (struct swat3_vec3){ -px * sc, pz * sc, -py * sc };
    }
    *out_gsm = *wpn_ue2;
    out_gsm->pos = out_pos;
    bound_attached_gear_gsm(char_posed, out_pos, wpn_ue2->npos, out_gsm);
    return 0;
  }
  if (sockets->has_grip_q) {
    const float sc = SWAT4_UU_TO_INCHES;
    for (uint32_t i = 0; i < wpn_ue2->npos; i++) {
      struct swat3_vec3 pt = wpn_ue2->pos[i];
      /* Fallback UE2 GripRhand FCoords when mesh AttachCoords were absent. */
      float v[3] = {
        -0.02f + 0.397f * pt.x - 0.909f * pt.y - 0.126f * pt.z,
        -0.41f + 0.019f * pt.x + 0.146f * pt.y - 0.989f * pt.z,
         0.07f + 0.918f * pt.x + 0.390f * pt.y + 0.075f * pt.z
      };
      qrot(sockets->grip_wq, v);
      float px = sockets->grip_wp[0] + v[0];
      float py = sockets->grip_wp[1] + v[1];
      float pz = sockets->grip_wp[2] + v[2];
      out_pos[i] = (struct swat3_vec3){ -px * sc, pz * sc, -py * sc };
    }
    *out_gsm = *wpn_ue2;
    out_gsm->pos = out_pos;
    bound_attached_gear_gsm(char_posed, out_pos, wpn_ue2->npos, out_gsm);
    return 0;
  }
  const float s = SWAT4_UU_TO_INCHES * 1.05f;
  const float p = fmaxf(-0.55f, fminf(0.55f, aim_pitch_rad));
  const float cp = cosf(p), sp = sinf(p);
  const struct swat3_vec3 grip = {
    sockets->r_hand_gsm.x - 1.2f,
    sockets->r_hand_gsm.y - 0.5f,
    sockets->r_hand_gsm.z - 1.0f
  };
  for (uint32_t i = 0; i < wpn_ue2->npos; i++) {
    struct swat3_vec3 pt = wpn_ue2->pos[i];
    out_pos[i] = (struct swat3_vec3){
      grip.x + pt.x * s,
      grip.y + (pt.z * cp - pt.y * sp) * s,
      grip.z + (pt.y * cp + pt.z * sp) * s
    };
  }
  *out_gsm = *wpn_ue2;
  out_gsm->pos = out_pos;
  bound_attached_gear_gsm(char_posed, out_pos, wpn_ue2->npos, out_gsm);
  return 0;
}

static void select_fp_hand_seqs(const struct swat4_ukx_anim_set *anims,
                                  const char *weapon_key,
                                  const struct swat4_ukx_anim_seq **out_idle,
                                  const struct swat4_ukx_anim_seq **out_fire)
{
  const char *idle_name = "M4A1idle", *fire_name = "M4A1fire";
  if (weapon_key && *weapon_key) {
    if (icontains_str(weapon_key, "revolver") || icontains_str(weapon_key, "python")) {
      idle_name = "RevolverIdle"; fire_name = "RevolverFire";
    } else if (icontains_str(weapon_key, "1911") || icontains_str(weapon_key, "glock") ||
               icontains_str(weapon_key, "beretta") || icontains_str(weapon_key, "usp") ||
               icontains_str(weapon_key, "desert") || icontains_str(weapon_key, "scorpion") ||
               icontains_str(weapon_key, "cz75") || icontains_str(weapon_key, "makarov") ||
               icontains_str(weapon_key, "mk23") || icontains_str(weapon_key, "taser") ||
               icontains_str(weapon_key, "stingray") ||
               (icontains_str(weapon_key, "colt") && !icontains_str(weapon_key, "m4") &&
                !icontains_str(weapon_key, "accur"))) {
      idle_name = "1911idle"; fire_name = "1911fire";
    } else if (icontains_str(weapon_key, "breaching")) {
      idle_name = "BreachingSGIdle"; fire_name = "BreachingSGfire";
    } else if (icontains_str(weapon_key, "novapump") || icontains_str(weapon_key, "pump") ||
               icontains_str(weapon_key, "lesslethal") || icontains_str(weapon_key, "1187") ||
               ieq(weapon_key, "benellim4")) {
      idle_name = "NovaPumpIdle"; fire_name = "NovaPumpFire";
    } else if (icontains_str(weapon_key, "super90") || ieq(weapon_key, "benelli")) {
      idle_name = "m4super90idle_a"; fire_name = "M4super90fire";
    } else if (icontains_str(weapon_key, "paintball") || icontains_str(weapon_key, "csball")) {
      idle_name = "PaintballIdle"; fire_name = "PaintballFire";
    } else if (icontains_str(weapon_key, "uzi") || icontains_str(weapon_key, "ingram") ||
               icontains_str(weapon_key, "tec9")) {
      idle_name = "uziIdle"; fire_name = "uziFire";
    } else if (icontains_str(weapon_key, "ump")) {
      idle_name = "UMPidle"; fire_name = "UMPfire";
    } else if (icontains_str(weapon_key, "mp5") || icontains_str(weapon_key, "hk53") ||
               icontains_str(weapon_key, "p90")) {
      idle_name = "MP5idle"; fire_name = "MP5fire";
    } else if (icontains_str(weapon_key, "g36") || icontains_str(weapon_key, "aug")) {
      idle_name = "G36Kidle"; fire_name = "G36Kfire";
    } else if (icontains_str(weapon_key, "ak47") || icontains_str(weapon_key, "ak74")) {
      idle_name = "AK47idle"; fire_name = "AK47fire";
    }
  }
  const struct swat4_ukx_anim_seq *idle = find_s4_seq4(anims, idle_name, "M4A1idle", "1911idle", NULL);
  if (!idle && anims->nseqs > 0u)
    idle = &anims->seqs[0];
  const struct swat4_ukx_anim_seq *fire = find_s4_seq4(anims, fire_name, "M4A1fire", NULL, NULL);
  *out_idle = idle;
  *out_fire = fire ? fire : idle;
}

int swat4_ukx_pose_fp_viewmodel(const struct swat4_ukx_mesh *hand_ukx,
                                const struct swat4_ukx_anim_set *hand_anims,
                                const struct swat4_ukx_mesh *wpn_ukx,
                                const char *weapon_key,
                                float time_sec, float bob_x, float bob_y,
                                float recoil_deg, int reload_active, int firing,
                                struct swat3_vec3 *out_hand_pos, size_t max_hand_pos,
                                struct swat3_gsm *out_hand_gsm,
                                struct swat3_vec3 *out_wpn_pos, size_t max_wpn_pos,
                                struct swat3_gsm *out_wpn_gsm,
                                struct swat3_vec3 *out_muzzle_cam)
{
  enum { SWAT4_UKX_MAX_POSE = 8192 };
  if (!hand_ukx || !hand_anims || !wpn_ukx ||
      !out_hand_pos || !out_hand_gsm || !out_wpn_pos || !out_wpn_gsm ||
      hand_ukx->npoints == 0u || hand_ukx->npoints > max_hand_pos ||
      hand_ukx->npoints > SWAT4_UKX_MAX_POSE || hand_ukx->nbones == 0u || hand_ukx->nbones > 128u ||
      wpn_ukx->npoints == 0u || wpn_ukx->npoints > max_wpn_pos || wpn_ukx->nbones == 0u)
    return -1;

  const struct swat4_ukx_anim_seq *seq_idle = NULL, *seq_fire = NULL;
  select_fp_hand_seqs(hand_anims, weapon_key, &seq_idle, &seq_fire);
  const struct swat4_ukx_anim_seq *seq = (firing && seq_fire) ? seq_fire : seq_idle;
  if (!seq)
    return -1;

  float fps = (seq->rate > 1.0f) ? seq->rate : 30.0f;
  float frame = fmodf(fmaxf(0.0f, time_sec) * fps,
                      seq->nframes > 0u ? (float)seq->nframes : 1.0f);
  int loop = (seq == seq_idle);
  if (!loop && seq->nframes > 1u)
    frame = fminf((float)(seq->nframes - 1u), 0.12f * fps);

  int8_t bmap[128];
  build_s4_bone_map(hand_ukx, hand_anims, seq, bmap);

  float wq_bind[128][4], wp_bind[128][3];
  float wq_pose[128][4], wp_pose[128][3];
  for (size_t i = 0; i < hand_ukx->nbones; i++) {
    const struct swat4_ukx_bone *b = &hand_ukx->bones[i];
    float sb = (i == 0u) ? 1.0f : -1.0f;
    float cq_b[4] = { b->quat[0] * sb, b->quat[1] * sb, b->quat[2] * sb, b->quat[3] };
    float aq[4], ap[3];
    sample_s4_track_bone_ex(hand_anims, seq, b, i, bmap[i], frame, loop, 1, aq, ap);
    float cq_p[4] = { aq[0] * sb, aq[1] * sb, aq[2] * sb, aq[3] };
    if (i == 0u) {
      memcpy(wq_bind[0], cq_b, 16u);
      memcpy(wp_bind[0], b->pos, 12u);
      memcpy(wq_pose[0], cq_p, 16u);
      memcpy(wp_pose[0], ap, 12u);
    } else {
      int par = b->parent_idx;
      qmul(wq_bind[par], cq_b, wq_bind[i]);
      float rp_b[3] = { b->pos[0], b->pos[1], b->pos[2] };
      qrot(wq_bind[par], rp_b);
      wp_bind[i][0] = wp_bind[par][0] + rp_b[0];
      wp_bind[i][1] = wp_bind[par][1] + rp_b[1];
      wp_bind[i][2] = wp_bind[par][2] + rp_b[2];

      qmul(wq_pose[par], cq_p, wq_pose[i]);
      float rp_p[3] = { ap[0], ap[1], ap[2] };
      qrot(wq_pose[par], rp_p);
      wp_pose[i][0] = wp_pose[par][0] + rp_p[0];
      wp_pose[i][1] = wp_pose[par][1] + rp_p[1];
      wp_pose[i][2] = wp_pose[par][2] + rp_p[2];
    }
  }

  float dq[128][4];
  for (size_t b = 0; b < hand_ukx->nbones; b++) {
    float inv[4] = { -wq_bind[b][0], -wq_bind[b][1], -wq_bind[b][2], wq_bind[b][3] };
    qmul(wq_pose[b], inv, dq[b]);
  }

  float wsum[SWAT4_UKX_MAX_POSE];
  struct swat3_vec3 accum[SWAT4_UKX_MAX_POSE];
  memset(wsum, 0, hand_ukx->npoints * sizeof wsum[0]);
  memset(accum, 0, hand_ukx->npoints * sizeof accum[0]);
  for (size_t k = 0; k < hand_ukx->ninfls; k++) {
    const struct swat4_ukx_infl *inf = &hand_ukx->infls[k];
    if (inf->pt_idx >= hand_ukx->npoints || inf->bone_idx >= hand_ukx->nbones || inf->weight <= 0.0f)
      continue;
    uint16_t pi = inf->pt_idx, bi = inf->bone_idx;
    float d[3] = {
      hand_ukx->points[pi].x - wp_bind[bi][0],
      hand_ukx->points[pi].y - wp_bind[bi][1],
      hand_ukx->points[pi].z - wp_bind[bi][2]
    };
    qrot(dq[bi], d);
    float w = inf->weight;
    accum[pi].x += (wp_pose[bi][0] + d[0]) * w;
    accum[pi].y += (wp_pose[bi][1] + d[1]) * w;
    accum[pi].z += (wp_pose[bi][2] + d[2]) * w;
    wsum[pi] += w;
  }

  /* Apply Engine.Hands PlayerViewOffset in UE2 space before converting to inches. */
  const float sc = SWAT4_UU_TO_INCHES;
  const float pvo_s = 90.0f / 85.0f;
  const float pvo_x = -22.0f * pvo_s;
  const float pvo_y =   7.0f * pvo_s;
  const float pvo_z = -12.0f * pvo_s;
  const float kick = recoil_deg * 0.35f;
  const float dip_y = reload_active ? -2.2f : 0.0f;

  for (size_t i = 0; i < hand_ukx->npoints; i++) {
    struct swat3_vec3 pt = hand_ukx->points[i];
    if (wsum[i] > 1e-4f) {
      pt.x = accum[i].x / wsum[i];
      pt.y = accum[i].y / wsum[i];
      pt.z = accum[i].z / wsum[i];
    }
    /* UE2 (+X fwd, +Y right, +Z up) -> camera space (+X right, +Y up, +Z fwd). */
    float cx = (pt.y + pvo_y) * sc + bob_x * 0.45f;
    float cy = (pt.z + pvo_z) * sc + bob_y * 0.45f + kick * 0.40f + dip_y;
    float cz = (pt.x + pvo_x) * sc - kick * 1.15f;
    out_hand_pos[i] = (struct swat3_vec3){ cx, cy, cz };
  }

  *out_hand_gsm = hand_ukx->gsm;
  out_hand_gsm->pos = out_hand_pos;
  out_hand_gsm->bmin = out_hand_gsm->bmax = out_hand_pos[0];
  for (size_t i = 1; i < hand_ukx->npoints; i++) {
    struct swat3_vec3 v = out_hand_pos[i];
    if (v.x < out_hand_gsm->bmin.x) out_hand_gsm->bmin.x = v.x;
    if (v.y < out_hand_gsm->bmin.y) out_hand_gsm->bmin.y = v.y;
    if (v.z < out_hand_gsm->bmin.z) out_hand_gsm->bmin.z = v.z;
    if (v.x > out_hand_gsm->bmax.x) out_hand_gsm->bmax.x = v.x;
    if (v.y > out_hand_gsm->bmax.y) out_hand_gsm->bmax.y = v.y;
    if (v.z > out_hand_gsm->bmax.z) out_hand_gsm->bmax.z = v.z;
  }

  int h_rgrip = find_exact_bone(hand_ukx, "R_Grip");
  if (h_rgrip < 0)
    return -1;
  float wq_w0[4] = {
    wpn_ukx->bones[0].quat[0], wpn_ukx->bones[0].quat[1],
    wpn_ukx->bones[0].quat[2], wpn_ukx->bones[0].quat[3]
  };
  float inv_w0[4] = { -wq_w0[0], -wq_w0[1], -wq_w0[2], wq_w0[3] };
  float q_rel[4];
  qmul(wq_pose[h_rgrip], inv_w0, q_rel);

  struct swat3_vec3 muzzle_best = {0};
  float max_z_muzzle = -1e9f;
  for (size_t i = 0; i < wpn_ukx->npoints; i++) {
    float d[3] = {
      wpn_ukx->points[i].x - wpn_ukx->bones[0].pos[0],
      wpn_ukx->points[i].y - wpn_ukx->bones[0].pos[1],
      wpn_ukx->points[i].z - wpn_ukx->bones[0].pos[2]
    };
    qrot(q_rel, d);
    float px = wp_pose[h_rgrip][0] + d[0];
    float py = wp_pose[h_rgrip][1] + d[1];
    float pz = wp_pose[h_rgrip][2] + d[2];
    float cx = (py + pvo_y) * sc + bob_x * 0.45f;
    float cy = (pz + pvo_z) * sc + bob_y * 0.45f + kick * 0.40f + dip_y;
    float cz = (px + pvo_x) * sc - kick * 1.15f;
    out_wpn_pos[i] = (struct swat3_vec3){ cx, cy, cz };
    if (cz > max_z_muzzle) {
      max_z_muzzle = cz;
      muzzle_best = out_wpn_pos[i];
    }
  }

  *out_wpn_gsm = wpn_ukx->gsm;
  out_wpn_gsm->pos = out_wpn_pos;
  out_wpn_gsm->bmin = out_wpn_gsm->bmax = out_wpn_pos[0];
  for (size_t i = 1; i < wpn_ukx->npoints; i++) {
    struct swat3_vec3 v = out_wpn_pos[i];
    if (v.x < out_wpn_gsm->bmin.x) out_wpn_gsm->bmin.x = v.x;
    if (v.y < out_wpn_gsm->bmin.y) out_wpn_gsm->bmin.y = v.y;
    if (v.z < out_wpn_gsm->bmin.z) out_wpn_gsm->bmin.z = v.z;
    if (v.x > out_wpn_gsm->bmax.x) out_wpn_gsm->bmax.x = v.x;
    if (v.y > out_wpn_gsm->bmax.y) out_wpn_gsm->bmax.y = v.y;
    if (v.z > out_wpn_gsm->bmax.z) out_wpn_gsm->bmax.z = v.z;
  }
  if (out_muzzle_cam) {
    *out_muzzle_cam = muzzle_best;
    int w_flash = find_exact_bone(wpn_ukx, "Flash");
    if (w_flash < 0)
      w_flash = find_exact_bone(wpn_ukx, "Muzzle");
    if (w_flash < 0)
      w_flash = find_exact_bone(wpn_ukx, "muzzle");
    if (w_flash >= 0 && (size_t)w_flash < wpn_ukx->nbones && wpn_ukx->nbones <= 128u) {
      float wq[128][4], wp[128][3];
      for (int bi = 0; bi <= w_flash; bi++) {
        const struct swat4_ukx_bone *b = &wpn_ukx->bones[bi];
        float sb = (bi == 0) ? 1.0f : -1.0f;
        float cq[4] = { b->quat[0] * sb, b->quat[1] * sb, b->quat[2] * sb, b->quat[3] };
        if (bi == 0) {
          memcpy(wq[bi], cq, sizeof cq);
          memcpy(wp[bi], b->pos, sizeof wp[bi]);
        } else {
          int par = b->parent_idx;
          float rp[3] = { b->pos[0], b->pos[1], b->pos[2] };
          qmul(wq[par], cq, wq[bi]);
          qrot(wq[par], rp);
          wp[bi][0] = wp[par][0] + rp[0];
          wp[bi][1] = wp[par][1] + rp[1];
          wp[bi][2] = wp[par][2] + rp[2];
        }
      }
      float d[3] = {
        wp[w_flash][0] - wpn_ukx->bones[0].pos[0],
        wp[w_flash][1] - wpn_ukx->bones[0].pos[1],
        wp[w_flash][2] - wpn_ukx->bones[0].pos[2]
      };
      qrot(q_rel, d);
      float px = wp_pose[h_rgrip][0] + d[0] + pvo_x;
      float py = wp_pose[h_rgrip][1] + d[1] + pvo_y;
      float pz = wp_pose[h_rgrip][2] + d[2] + pvo_z;
      *out_muzzle_cam = (struct swat3_vec3){
        py * sc + bob_x * 0.45f,
        pz * sc + bob_y * 0.45f + kick * 0.40f + dip_y,
        px * sc - kick * 1.15f
      };
    }
  }
  return 0;
}

int swat4_ukx_transform_floor_drop(const struct swat3_gsm *wpn_ue2,
                                   struct swat3_vec3 *out_pos,
                                   size_t max_pos,
                                   struct swat3_gsm *out_gsm)
{
  if (!wpn_ue2 || !out_pos || !out_gsm || wpn_ue2->npos == 0 || wpn_ue2->npos > max_pos)
    return -1;
  const float s = SWAT4_UU_TO_INCHES;
  for (uint32_t i = 0; i < wpn_ue2->npos; i++) {
    struct swat3_vec3 pt = wpn_ue2->pos[i];
    out_pos[i] = (struct swat3_vec3){ pt.z * s, pt.x * s, pt.y * s };
  }
  *out_gsm = *wpn_ue2;
  out_gsm->pos = out_pos;
  out_gsm->bmin = out_gsm->bmax = out_pos[0];
  for (uint32_t i = 1; i < wpn_ue2->npos; i++) {
    struct swat3_vec3 v = out_pos[i];
    if (v.x < out_gsm->bmin.x) out_gsm->bmin.x = v.x;
    if (v.y < out_gsm->bmin.y) out_gsm->bmin.y = v.y;
    if (v.z < out_gsm->bmin.z) out_gsm->bmin.z = v.z;
    if (v.x > out_gsm->bmax.x) out_gsm->bmax.x = v.x;
    if (v.y > out_gsm->bmax.y) out_gsm->bmax.y = v.y;
    if (v.z > out_gsm->bmax.z) out_gsm->bmax.z = v.z;
  }
  return 0;
}
