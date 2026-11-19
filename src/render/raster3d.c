/* SPDX-License-Identifier: GPL-3.0-or-later */
/* render/raster3d: perspective-correct Z-buffered 3D software rasterizer,
 * VFS texture cache, 2D Shell/HUD blitter + 8x8 ASCII font, and PNG writer. */
#define _POSIX_C_SOURCE 200809L
#include "render/raster3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
  memset(c, 0, sizeof *c);
  c->fb = calloc((size_t)w * h, sizeof *c->fb);
  c->zb = calloc((size_t)w * h, sizeof *c->zb);
  if (!c->fb || !c->zb) {
    swat3_canvas_free(c);
    return -1;
  }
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
  memset(c, 0, sizeof *c);
}

void swat3_canvas_clear(struct swat3_canvas *c, uint32_t rgba)
{
  if (!c || !c->fb || !c->zb)
    return;
  size_t n = (size_t)c->w * c->h;
  for (size_t i = 0; i < n; i++) {
    c->fb[i] = rgba;
    c->zb[i] = 0.0f;
  }
}

/* ---- Texture cache ------------------------------------------------------ */

void swat3_tex_cache_init(struct swat3_tex_cache *tc, struct swat3_vfs *vfs)
{
  if (!tc)
    return;
  memset(tc, 0, sizeof *tc);
  tc->vfs = vfs;
}

void swat3_tex_cache_free(struct swat3_tex_cache *tc)
{
  if (!tc)
    return;
  for (size_t i = 0; i < tc->count; i++) {
    if (tc->entries[i].loaded)
      swat3_fmt_free_image(&tc->entries[i].img);
  }
  memset(tc, 0, sizeof *tc);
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

const struct swat3_image *swat3_tex_cache_get(struct swat3_tex_cache *tc,
                                              const char *name,
                                              int colorkey_mode)
{
  if (!tc || !name || !*name)
    return NULL;
  if (strlen(name) >= sizeof tc->entries[0].name)
    return NULL;
  for (size_t i = 0; i < tc->count; i++) {
    if (r_ieq(tc->entries[i].name, name) && tc->entries[i].colorkey_mode == colorkey_mode)
      return tc->entries[i].loaded ? &tc->entries[i].img : NULL;
  }
  if (tc->count >= SWAT3_TEX_CACHE_MAX)
    return NULL;

  struct swat3_tex_entry *e = &tc->entries[tc->count++];
  snprintf(e->name, sizeof e->name, "%s", name);
  e->loaded = 0;
  e->colorkey_mode = colorkey_mode;

  if (tc->vfs) {
    uint8_t *buf = NULL;
    size_t len = 0;
    int ok = -1;
    if (strchr(name, '/') || strchr(name, '\\'))
      ok = swat3_vfs_slurp(tc->vfs, name, &buf, &len);
    if (ok != 0)
      ok = swat3_vfs_slurp_basename(tc->vfs, name, &buf, &len);
    if (ok == 0 && buf) {
      if (swat3_fmt_load_image(buf, len, colorkey_mode, &e->img) == 0)
        e->loaded = 1;
      free(buf);
    }
  }
  if (!e->loaded && !strchr(name, '/') && !strchr(name, '\\')) {
    make_fallback_tex(name, &e->img);
    if (e->img.px)
      e->loaded = 1;
  }
  return e->loaded ? &e->img : NULL;
}

/* ---- 3D Camera & Perspective-Correct Span Rasterizer -------------------- */

struct cam_basis {
  struct swat3_vec3 pos;
  struct swat3_vec3 right, up, fwd;
  float focal_x, focal_y;
  float half_w, half_h;
  int flashlight_on;
};

static void build_cam_basis(const struct swat3_canvas *c,
                            const struct swat3_camera *cam,
                            struct cam_basis *b)
{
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
  b->focal_y = b->half_h / tan_half;
  b->focal_x = b->focal_y;
  b->flashlight_on = cam->flashlight_on;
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

static void sample_lightmap(const struct swat3_scn_poly *p, float u, float v,
                            float *r, float *g, float *b)
{
  float x = (u * p->tex_w - p->u_off) * (1.f / 16.f) - 0.5f;
  float y = (v * p->tex_h - p->v_off) * (1.f / 16.f) - 0.5f;
  /* Clamp before integer conversion, including overflow from hostile UVs. */
  float xmax = (float)p->lmap_w - 1, ymax = (float)p->lmap_h - 1;
  if (!(x > 0)) x = 0; else if (x > xmax) x = xmax;
  if (!(y > 0)) y = 0; else if (y > ymax) y = ymax;
  unsigned ix = (unsigned)x, iy = (unsigned)y;
  unsigned jx = ix + 1 < p->lmap_w ? ix + 1 : ix;
  unsigned jy = iy + 1 < p->lmap_h ? iy + 1 : iy;
  float fx = x - ix, fy = y - iy, rgb[3];
  const uint8_t *a = p->lightmap_rgb + ((size_t)iy * p->lmap_w + ix) * 3;
  const uint8_t *c = p->lightmap_rgb + ((size_t)jy * p->lmap_w + ix) * 3;
  const uint8_t *d = p->lightmap_rgb + ((size_t)iy * p->lmap_w + jx) * 3;
  const uint8_t *e = p->lightmap_rgb + ((size_t)jy * p->lmap_w + jx) * 3;
  for (unsigned k = 0; k < 3; k++) {
    float top = a[k] + (d[k] - a[k]) * fx;
    float bottom = c[k] + (e[k] - c[k]) * fx;
    rgb[k] = top + (bottom - top) * fy;
  }
  *r = rgb[0]; *g = rgb[1]; *b = rgb[2];
}

static void raster_tri_projected(struct swat3_canvas *c,
                                 const struct cam_basis *cb,
                                 const struct pvtx *v0,
                                 const struct pvtx *v1,
                                 const struct pvtx *v2,
                                 const struct swat3_image *tex,
                                 const struct swat3_scn_poly *lightmap)
{
  /* Sort vertices by sy ascending: a.sy <= b.sy <= d.sy */
  const struct pvtx *a = v0, *b = v1, *d = v2, *tmp;
  if (a->sy > b->sy) { tmp = a; a = b; b = tmp; }
  if (b->sy > d->sy) { tmp = b; b = d; d = tmp; }
  if (a->sy > b->sy) { tmp = a; a = b; b = tmp; }

  float total_h = d->sy - a->sy;
  if (total_h < 0.001f)
    return;

  int y_start = (int)ceilf(a->sy - 0.5f);
  int y_end   = (int)ceilf(d->sy - 0.5f) - 1;
  if (y_start < 0) y_start = 0;
  if (y_end >= (int)c->h) y_end = (int)c->h - 1;
  if (y_start > y_end)
    return;

  float fl_rad2 = (cb->half_h * 0.44f) * (cb->half_h * 0.44f);
  int tw = tex ? (int)tex->w : 0;
  int th = tex ? (int)tex->h : 0;
  const uint32_t *tpx = tex ? tex->px : NULL;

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

    int x_start = (int)ceilf(el.sx - 0.5f);
    int x_end   = (int)ceilf(er.sx - 0.5f) - 1;
    if (x_start < 0) x_start = 0;
    if (x_end >= (int)c->w) x_end = (int)c->w - 1;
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
    float dy_c = py - cb->half_h;
    float dy2 = dy_c * dy_c;

    /* Counted spans: progress never depends on the inner pixel loop. */
    for (int base = x_start; base <= x_end; base += 16) {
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

      float u = u0, v = v0_c, r = r0, g = g0, b_col = b0;
      for (int k = 0; k < chunk; k++) {
        int x = base + k;
        if (cur_iz > zb_row[x]) {
          uint32_t tr = 255u, tg = 255u, tb_c = 255u, ta_c = 255u;
          if (tpx && tw > 0 && th > 0) {
            if (!isfinite(u) || !isfinite(v))
              goto skip_px;
            /* Reduce before conversion: very large UVs must not overflow int. */
            float wu = u - floorf(u), wv = v - floorf(v);
            int tx = (int)(wu * (float)tw);
            int ty = (int)(wv * (float)th);
            if (tx >= tw) tx = 0;
            if (ty >= th) ty = 0;
            if (tx < 0) tx += tw;
            if (ty < 0) ty += th;
            uint32_t texel = tpx[ty * tw + tx];
            ta_c = texel & 0xffu;
            if (ta_c < 16u)
              goto skip_px;
            tr = (texel >> 24) & 0xffu;
            tg = (texel >> 16) & 0xffu;
            tb_c = (texel >> 8) & 0xffu;
          }
          zb_row[x] = cur_iz;

          float lr = r, lg = g, lb = b_col;
          if (lightmap)
            sample_lightmap(lightmap, u, v, &lr, &lg, &lb);
          if (cb->flashlight_on) {
            float dx_c = ((float)x + 0.5f) - cb->half_w;
            float r2 = dx_c * dx_c + dy2;
            if (r2 < fl_rad2) {
              float dist = 1.0f / cur_iz;
              if (dist < 650.0f) {
                float spot = (1.0f - r2 / fl_rad2) * (1.0f - dist / 650.0f);
                lr += 190.0f * spot;
                lg += 182.0f * spot;
                lb += 155.0f * spot;
              }
            }
          }

          float cr = (float)tr * lr * (1.0f / 255.0f);
          float cg = (float)tg * lg * (1.0f / 255.0f);
          float cb_c = (float)tb_c * lb * (1.0f / 255.0f);
          int fr = cr > 0.f ? (cr < 255.f ? (int)cr : 255) : 0;
          int fg = cg > 0.f ? (cg < 255.f ? (int)cg : 255) : 0;
          int fb = cb_c > 0.f ? (cb_c < 255.f ? (int)cb_c : 255) : 0;
          if (fr < 0) fr = 0; else if (fr > 255) fr = 255;
          if (fg < 0) fg = 0; else if (fg > 255) fg = 255;
          if (fb < 0) fb = 0; else if (fb > 255) fb = 255;
          fb_row[x] = ((uint32_t)fr << 24) | ((uint32_t)fg << 16) |
                      ((uint32_t)fb << 8) | 0xffu;
        }
      skip_px:
        cur_iz += d_invz;
        cur_uz += d_uz; cur_vz += d_vz;
        cur_rz += d_rz; cur_gz += d_gz; cur_bz += d_bz;
        u += su; v += sv;
        r += sr; g += sg; b_col += sb;
      }
    }
  }
}

static void draw_cam_poly(struct swat3_canvas *c, const struct cam_basis *cb,
                          const struct cvtx *in_v, int nv,
                          const struct swat3_image *tex,
                          const struct swat3_scn_poly *lightmap)
{
  if (nv < 3 || nv > 28)
    return;
  /* Clip in camera space, including the four viewport planes. Clamping each
   * projected vertex separately distorts geometry and texture interpolation.
   * Reject non-finite input before any float-to-int conversion in scan setup. */
  struct cvtx work[2][40];
  for (int i = 0; i < nv; i++) {
    const struct cvtx *v = &in_v[i];
    if (!isfinite(v->cx) || !isfinite(v->cy) || !isfinite(v->cz) ||
        !isfinite(v->u) || !isfinite(v->v) || !isfinite(v->r) ||
        !isfinite(v->g) || !isfinite(v->b))
      return;
    work[0][i] = *v;
  }
  const double planes[5][4] = {
    {0, 0, 1, -2.5},
    {cb->focal_x, 0, cb->half_w, 0},
    {-cb->focal_x, 0, cb->half_w, 0},
    {0, cb->focal_y, cb->half_h, 0},
    {0, -cb->focal_y, cb->half_h, 0}
  };
  int nc = nv, src = 0;
  for (int p = 0; p < 5; p++, src ^= 1) {
    int count = 0;
    for (int i = 0; i < nc; i++) {
      const struct cvtx *a = &work[src][i], *b = &work[src][(i + 1) % nc];
      double da = planes[p][0]*a->cx + planes[p][1]*a->cy + planes[p][2]*a->cz + planes[p][3];
      double db = planes[p][0]*b->cx + planes[p][1]*b->cy + planes[p][2]*b->cz + planes[p][3];
      if (da >= 0) {
        if (count == 40) return;
        work[src ^ 1][count++] = *a;
      }
      if ((da >= 0) != (db >= 0)) {
        if (count == 40) return;
        double t = da / (da - db);
        struct cvtx *m = &work[src ^ 1][count++];
#define INTERP(field) m->field = (float)((1.0 - t)*a->field + t*b->field)
        INTERP(cx); INTERP(cy); INTERP(cz); INTERP(u); INTERP(v);
        INTERP(r); INTERP(g); INTERP(b);
#undef INTERP
      }
    }
    nc = count;
    if (nc < 3) return;
  }
  const struct cvtx *clp = work[src];
  struct pvtx pv[40];
  for (int i = 0; i < nc; i++) {
    float iz = 1.0f / clp[i].cz;
    pv[i].inv_z = iz;
    pv[i].sx = cb->half_w + clp[i].cx * cb->focal_x * iz;
    pv[i].sy = cb->half_h - clp[i].cy * cb->focal_y * iz;
    if (!isfinite(pv[i].sx) || !isfinite(pv[i].sy)) return;
    /* Only roundoff remains after clipping; constrain before integer setup. */
    pv[i].sx = fminf((float)c->w, fmaxf(0.f, pv[i].sx));
    pv[i].sy = fminf((float)c->h, fmaxf(0.f, pv[i].sy));
    pv[i].uz = clp[i].u * iz;
    pv[i].vz = clp[i].v * iz;
    pv[i].rz = clp[i].r * iz;
    pv[i].gz = clp[i].g * iz;
    pv[i].bz = clp[i].b * iz;
  }
  for (int i = 1; i + 1 < nc; i++)
    raster_tri_projected(c, cb, &pv[0], &pv[i], &pv[i + 1], tex, lightmap);
}

void swat3_canvas_draw_poly3d(struct swat3_canvas *c,
                              const struct swat3_camera *cam,
                              const struct swat3_vtx3d *verts, int nverts,
                              const struct swat3_image *tex, int double_sided)
{
  (void)double_sided;
  if (!c || !cam || !verts || nverts < 3 || nverts > 24)
    return;
  struct cam_basis cb;
  build_cam_basis(c, cam, &cb);

  struct cvtx cv[24];
  for (int i = 0; i < nverts; i++) {
    float dx = verts[i].pos.x - cb.pos.x;
    float dy = verts[i].pos.y - cb.pos.y;
    float dz = verts[i].pos.z - cb.pos.z;
    cv[i].cx = dx * cb.right.x + dy * cb.right.y + dz * cb.right.z;
    cv[i].cy = dx * cb.up.x    + dy * cb.up.y    + dz * cb.up.z;
    cv[i].cz = dx * cb.fwd.x   + dy * cb.fwd.y   + dz * cb.fwd.z;
    cv[i].u = verts[i].u;
    cv[i].v = verts[i].v;
    cv[i].r = (float)((verts[i].rgba >> 24) & 0xffu);
    cv[i].g = (float)((verts[i].rgba >> 16) & 0xffu);
    cv[i].b = (float)((verts[i].rgba >> 8)  & 0xffu);
  }
  draw_cam_poly(c, &cb, cv, nverts, tex, NULL);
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

static void draw_bsp_polys(struct swat3_canvas *c, const struct cam_basis *cb,
                           uint32_t npolys, const struct swat3_scn_poly *polys,
                           uint32_t nplanes, const struct swat3_plane *planes,
                           uint32_t nverts, const struct swat3_vec3 *verts,
                           const struct swat3_vec2 *uvs,
                           const uint32_t *indices,
                           const uint32_t *crgba,
                           const struct swat3_submodel_xfm *xfm,
                           struct swat3_tex_cache *tc)
{
  float cyaw = 1.0f, syaw = 0.0f;
  int has_rot = 0;
  if (xfm && fabsf(xfm->yaw_deg) > 0.05f) {
    float rad = xfm->yaw_deg * (3.14159265f / 180.0f);
    cyaw = cosf(rad);
    syaw = sinf(rad);
    has_rot = 1;
  }

  for (uint32_t i = 0; i < npolys; i++) {
    const struct swat3_scn_poly *p = &polys[i];
    if (p->num_verts < 3 || p->num_verts > 24 || is_tool_tex(p->tex_name))
      continue;
    if (p->alpha < 40u || r_icontains(p->tex_name, "sky"))
      continue;

    /* Directional shading boost + baked per-corner lightmap color */
    float dir_shade = 1.05f;
    if (p->plane_idx < nplanes) {
      const struct swat3_plane *pl = &planes[p->plane_idx];
      dir_shade = 0.82f + 0.25f * fabsf(pl->ny) + 0.12f * fabsf(pl->nx);
    }

    const struct swat3_image *tex = tc ? swat3_tex_cache_get(tc, p->tex_name, 1) : NULL;
    struct cvtx cv[24];
    int any_front = 0;

    for (uint16_t k = 0; k < p->num_verts; k++) {
      uint32_t ci = p->first_corner + k;
      uint32_t vi = indices[ci];
      if (vi >= nverts)
        vi = 0;
      struct swat3_vec3 wp = verts[vi];
      if (has_rot) {
        float rx = wp.x - xfm->hinge.x;
        float rz = wp.z - xfm->hinge.z;
        wp.x = xfm->hinge.x + rx * cyaw - rz * syaw;
        wp.z = xfm->hinge.z + rx * syaw + rz * cyaw;
      }
      float dx = wp.x - cb->pos.x;
      float dy = wp.y - cb->pos.y;
      float dz = wp.z - cb->pos.z;
      cv[k].cx = dx * cb->right.x + dy * cb->right.y + dz * cb->right.z;
      cv[k].cy = dx * cb->up.x    + dy * cb->up.y    + dz * cb->up.z;
      cv[k].cz = dx * cb->fwd.x   + dy * cb->fwd.y   + dz * cb->fwd.z;
      if (cv[k].cz >= 2.5f)
        any_front = 1;
      cv[k].u = uvs[ci].u;
      cv[k].v = uvs[ci].v;

      uint32_t lc = crgba ? crgba[ci] : 0xdcdcdcffu;
      float r = (float)((lc >> 24) & 0xffu) * dir_shade * 1.25f;
      float g = (float)((lc >> 16) & 0xffu) * dir_shade * 1.25f;
      float b = (float)((lc >> 8)  & 0xffu) * dir_shade * 1.25f;
      if (r < 42.f) r = 42.f; else if (r > 255.f) r = 255.f;
      if (g < 42.f) g = 42.f; else if (g > 255.f) g = 255.f;
      if (b < 42.f) b = 42.f; else if (b > 255.f) b = 255.f;
      cv[k].r = r; cv[k].g = g; cv[k].b = b;
    }
    if (any_front)
      draw_cam_poly(c, cb, cv, p->num_verts, tex,
                    p->lightmap_rgb && p->lmap_w && p->lmap_h ? p : NULL);
  }
}

void swat3_canvas_draw_scn(struct swat3_canvas *c,
                           const struct swat3_camera *cam,
                           const struct swat3_scn *scn,
                           const struct swat3_submodel_xfm *sub_xfms,
                           struct swat3_tex_cache *tc)
{
  if (!c || !cam || !scn)
    return;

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

  struct cam_basis cb;
  build_cam_basis(c, cam, &cb);

  draw_bsp_polys(c, &cb, scn->npolys, scn->polys, scn->nplanes, scn->planes,
                 scn->nverts, scn->verts, scn->uvs, scn->indices,
                 scn->corner_rgba, NULL, tc);

  for (uint32_t s = 0; s < scn->nsubmodels; s++) {
    const struct swat3_scn_submodel *sm = &scn->submodels[s];
    const struct swat3_submodel_xfm *xf = sub_xfms ? &sub_xfms[s] : NULL;
    draw_bsp_polys(c, &cb, sm->npolys, sm->polys, sm->nplanes, sm->planes,
                   sm->nverts, sm->verts, sm->uvs, sm->indices,
                   sm->corner_rgba, xf, tc);
  }

  if (cam->flash_blind > 0.02f) {
    float fb_a = cam->flash_blind > 0.92f ? 0.92f : cam->flash_blind;
    swat3_canvas_fill_rect(c, 0, 0, (int)c->w, (int)c->h,
                           0xfff8e800u | (uint32_t)(fb_a * 255.0f));
  }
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
  if (!c || !cam || !gsm || !gsm->pos || !gsm->tris)
    return;
  struct cam_basis cb;
  build_cam_basis(c, cam, &cb);

  float fx = cosf(yaw_rad), fz = sinf(yaw_rad);
  float rx = fz, rz = -fx;
  float tr = (float)((tint_rgba >> 24) & 0xffu) / 255.0f;
  float tg = (float)((tint_rgba >> 16) & 0xffu) / 255.0f;
  float tb = (float)((tint_rgba >> 8)  & 0xffu) / 255.0f;

  float cx_m = 0.5f * (gsm->bmin.x + gsm->bmax.x);
  float cz_m = 0.5f * (gsm->bmin.z + gsm->bmax.z);
  uint8_t mat_ready[64] = { 0 };
  const struct swat3_image *mat_tex[64] = { 0 };

  for (uint32_t t = 0; t < gsm->ntris; t++) {
    const struct swat3_gsm_tri *tri = &gsm->tris[t];
    uint16_t cs[3] = { tri->c0, tri->c1, tri->c2 };
    struct cvtx cv[3];
    int front = 0;
    for (int k = 0; k < 3; k++) {
      const struct swat3_gsm_corner *cor = &gsm->corners[cs[k]];
      struct swat3_vec3 gp = gsm->pos[cor->pos_idx];
      float lat = gp.x - cx_m;
      float fwd = -(gp.z - cz_m);
      float up  = (gp.y - gsm->bmin.y) * scale_y;
      struct swat3_vec3 wp = {
        foot_pos.x + lat * rx + fwd * fx,
        foot_pos.y + up,
        foot_pos.z + lat * rz + fwd * fz
      };
      float dx = wp.x - cb.pos.x;
      float dy = wp.y - cb.pos.y;
      float dz = wp.z - cb.pos.z;
      cv[k].cx = dx * cb.right.x + dy * cb.right.y + dz * cb.right.z;
      cv[k].cy = dx * cb.up.x    + dy * cb.up.y    + dz * cb.up.z;
      cv[k].cz = dx * cb.fwd.x   + dy * cb.fwd.y   + dz * cb.fwd.z;
      if (cv[k].cz >= 2.5f)
        front = 1;
      if (gsm->uvs && cor->uv_idx < gsm->nuvs) {
        cv[k].u = gsm->uvs[cor->uv_idx].u;
        cv[k].v = gsm->uvs[cor->uv_idx].v;
      } else {
        cv[k].u = cv[k].v = 0.0f;
      }
      float shade = 185.0f + 55.0f * (up / 72.0f);
      cv[k].r = shade * tr;
      cv[k].g = shade * tg;
      cv[k].b = shade * tb;
    }
    if (!front)
      continue;

    const struct swat3_image *tex = NULL;
    uint32_t mid = (uint32_t)tri->mat_id;
    if (tc && mid < 64u && mid < gsm->ntex && gsm->tex_names[mid][0]) {
      if (!mat_ready[mid]) {
        const char *tname = gsm->tex_names[mid];
        char resolved_buf[128];
        if (resolve_tex) {
          const char *r = resolve_tex(tname, resolved_buf, sizeof resolved_buf, resolve_user);
          if (r && *r)
            tname = r;
        }
        mat_tex[mid] = swat3_tex_cache_get(tc, tname, 0);
        mat_ready[mid] = 1;
      }
      tex = mat_tex[mid];
    }
    draw_cam_poly(c, &cb, cv, 3, tex, NULL);
  }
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

void swat3_canvas_draw_gsm_viewmodel(struct swat3_canvas *c,
                                     const struct swat3_gsm *gsm,
                                     float bob_x, float bob_y,
                                     float recoil, float length, struct swat3_vec3 render_offset,
                                     float muzzle_flash,
                                     struct swat3_tex_cache *tc)
{
  if (!c || !gsm || !gsm->pos || !gsm->tris)
    return;
  /* Clear depth buffer ONLY for viewmodel pass so weapon never clips walls */
  size_t np = (size_t)c->w * c->h;
  for (size_t i = 0; i < np; i++)
    c->zb[i] = 0.0f;

  struct swat3_camera vcam;
  memset(&vcam, 0, sizeof vcam);
  vcam.yaw_rad = 1.5707963f; /* +Z forward */
  vcam.fov_y_deg = 60.0f;
  struct cam_basis cb;
  build_cam_basis(c, &vcam, &cb);

  for (uint32_t t = 0; t < gsm->ntris; t++) {
    const struct swat3_gsm_tri *tri = &gsm->tris[t];
    const struct swat3_image *tex = NULL;
    if (tc && tri->mat_id < gsm->ntex && gsm->tex_names[tri->mat_id][0])
      tex = swat3_tex_cache_get(tc, gsm->tex_names[tri->mat_id], 0);

    uint16_t cs[3] = { tri->c0, tri->c1, tri->c2 };
    struct cvtx cv[3];
    for (int k = 0; k < 3; k++) {
      const struct swat3_gsm_corner *cor = &gsm->corners[cs[k]];
      struct swat3_vec3 gp = gsm->pos[cor->pos_idx];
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
      float sh = 195.f + gp.z * 5.f + 60.f * muzzle_flash;
      if (sh < 110.f) sh = 110.f; else if (sh > 255.f) sh = 255.f;
      cv[k].r = sh; cv[k].g = sh; cv[k].b = sh * 1.02f > 255.f ? 255.f : sh * 1.02f;
    }
    draw_cam_poly(c, &cb, cv, 3, tex, NULL);
  }

  if (muzzle_flash > 0.f) {
    float barrel = fmaxf(-gsm->bmin.y, length - render_offset.z);
    float x = 5.4f + bob_x - barrel * 0.14f + render_offset.x;
    float y = -5.6f + bob_y + recoil * 1.4f + barrel * 0.06f + render_offset.y;
    float z = fmaxf(3.f, 8.f + barrel * 0.82f - recoil * 2.5f);
    int mx = (int)(cb.half_w + x * cb.focal_x / z);
    int my = (int)(cb.half_h - y * cb.focal_y / z);
    int r = (int)fmaxf(1.f, c->h * 0.055f * fminf(muzzle_flash, 2.f));
    swat3_canvas_fill_rect(c, mx - r * 2, my - r / 3, r * 4, (r * 2) / 3, 0xffd860c0u);
    swat3_canvas_fill_rect(c, mx - r / 3, my - r * 2, (r * 2) / 3, r * 4, 0xfff090c0u);
    swat3_canvas_fill_rect(c, mx - r, my - r, r * 2, r * 2, 0xffffe0d8u);
  }
}

/* ---- 2D UI & HUD primitives + 8x8 ASCII bitmap font --------------------- */

static uint32_t blend_px(uint32_t dst, uint32_t src)
{
  uint32_t a = src & 0xffu;
  if (a == 255u)
    return src;
  if (a == 0u)
    return dst;
  uint32_t ia = 255u - a;
  uint32_t r = (((src >> 24) & 0xffu) * a + ((dst >> 24) & 0xffu) * ia) / 255u;
  uint32_t g = (((src >> 16) & 0xffu) * a + ((dst >> 16) & 0xffu) * ia) / 255u;
  uint32_t b = (((src >> 8)  & 0xffu) * a + ((dst >> 8)  & 0xffu) * ia) / 255u;
  return (r << 24) | (g << 16) | (b << 8) | 0xffu;
}

void swat3_canvas_fill_rect(struct swat3_canvas *c, int x, int y, int w, int h,
                            uint32_t rgba)
{
  if (!c || !c->fb || w <= 0 || h <= 0)
    return;
  int x0 = x < 0 ? 0 : x;
  int y0 = y < 0 ? 0 : y;
  int x1 = x + w > (int)c->w ? (int)c->w : x + w;
  int y1 = y + h > (int)c->h ? (int)c->h : y + h;
  for (int py = y0; py < y1; py++) {
    uint32_t *row = c->fb + (size_t)py * c->w;
    for (int px = x0; px < x1; px++)
      row[px] = blend_px(row[px], rgba);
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
  for (int py = y0; py < y1; py++) {
    unsigned iy = sy + (unsigned)(((int64_t)py - dy) * sh / dh);
    const uint32_t *srow = img->px + (size_t)iy * img->w;
    uint32_t *drow = c->fb + (size_t)py * c->w;
    for (int px = x0; px < x1; px++) {
      unsigned ix = sx + (unsigned)(((int64_t)px - dx) * sw / dw);
      uint32_t sp = srow[ix];
      drow[px] = alpha_blend ? blend_px(drow[px], sp) : (sp | 0xffu);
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
  unsigned char uc = (unsigned char)ch;
  if (uc < 32u || uc == 127u)
    return;
  uint8_t scratch[8];
  const uint8_t *rows = resolve_glyph_rows(uc, scratch);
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
