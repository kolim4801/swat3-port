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
      for (int32_t i = 0; i < nb && q + 57u <= e; i++) {
        int32_t ni = 0;
        if (swat4_ue2_read_compact_index(b, e, &q, &ni) != 0 || q + 56u > e) {
          out->nbones = (size_t)i;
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
    float s = compact_hg ? 0.34f : 0.25f;
    float back_shift = -xmin - 12.0f; /* put breech near x=-12 so z >= 4.0 */
    if (back_shift < 0.0f) back_shift = 0.0f;
    float fwd_add = compact_hg ? 16.0f : 0.0f;
    float up_add  = compact_hg ? 8.5f  : 0.0f;
    float left_add = compact_hg ? -5.0f : 0.0f;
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

  out->gsm.bmin = out->gsm.bmax = out->gsm.pos[0];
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
    rotate_subtree(ukx, wq_pose, wp_pose, b_root >= 0 ? b_root : 0, -1.0f, 0.0f, 0.0f, 1.52f);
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

  if (out_sockets) {
    int hi = (b_head >= 0) ? b_head : 0;
    memcpy(out_sockets->head_wq, wq_pose[hi], sizeof out_sockets->head_wq);
    memcpy(out_sockets->head_wp, wp_pose[hi], sizeof out_sockets->head_wp);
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
    out_sockets->valid = 1;
  }
  return 0;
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
    float v[3] = { gear_ue2->pos[i].x, gear_ue2->pos[i].y, gear_ue2->pos[i].z };
    qrot(sockets->head_wq, v);
    float px = sockets->head_wp[0] + v[0];
    float py = sockets->head_wp[1] + v[1];
    float pz = sockets->head_wp[2] + v[2];
    out_pos[i] = (struct swat3_vec3){ -px * s, pz * s, -py * s };
  }
  *out_gsm = *gear_ue2;
  out_gsm->pos = out_pos;
  out_gsm->bmin = char_posed->bmin;
  out_gsm->bmax = char_posed->bmax;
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
  out_gsm->bmin = char_posed->bmin;
  out_gsm->bmax = char_posed->bmax;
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
