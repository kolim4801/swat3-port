/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ue2pkg: clean-room UE2 / Vengeance (v129 / licensee 27) binary package reader. */
#include "fmt/ue2pkg.h"
#include "fmt/swat4_ini.h"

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

static int32_t rds32(const uint8_t *p)
{
  return (int32_t)rd32(p);
}

static char ch_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int ascii_ieq(const char *a, const char *b)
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

int swat4_ue2_read_compact_index(const uint8_t *buf, size_t len,
                                 size_t *pos, int32_t *out)
{
  if (!buf || !pos || !out || *pos >= len)
    return -1;
  uint8_t b0 = buf[(*pos)++];
  int neg = (b0 & 0x80u) != 0;
  uint32_t v = (uint32_t)(b0 & 0x3fu);
  int shift = 6;
  if (b0 & 0x40u) {
    for (int i = 1; i < 5; i++) {
      if (*pos >= len)
        return -1;
      uint8_t bx = buf[(*pos)++];
      if (i == 4 && (bx & 0xe0u))
        return -1; /* Avoid signed 32-bit shift overflow on malformed 5th byte. */
      v |= (uint32_t)(bx & 0x7fu) << (unsigned)shift;
      shift += 7;
      if (!(bx & 0x80u))
        break;
      if (i == 4)
        return -1;
    }
  }
  if (v > (uint32_t)INT32_MAX)
    return -1;
  *out = neg ? -(int32_t)v : (int32_t)v;
  return 0;
}

static int parse_pkg(const uint8_t *buf, size_t len, struct swat4_ue2_pkg *out)
{
  if (!buf || !out || len < 64u)
    return -1;
  if (rd32(buf) != SWAT4_UE2_MAGIC)
    return -1;

  uint16_t ver = rd16(buf + 4u);
  uint16_t lic = rd16(buf + 6u);
  uint32_t flags = rd32(buf + 8u);
  uint32_t ncnt = rd32(buf + 12u);
  uint32_t noff = rd32(buf + 16u);
  uint32_t ecnt = rd32(buf + 20u);
  uint32_t eoff = rd32(buf + 24u);
  uint32_t icnt = rd32(buf + 28u);
  uint32_t ioff = rd32(buf + 32u);

  if (ver < 60u || ver > 200u || ncnt > 500000u || ecnt > 500000u || icnt > 500000u ||
      noff >= len || (ecnt && eoff >= len) || (icnt && ioff >= len))
    return -1;

  out->buf = buf;
  out->len = len;
  out->version = ver;
  out->licensee = lic;
  out->pkg_flags = flags;

  out->names = calloc(ncnt ? ncnt : 1u, sizeof *out->names);
  out->imports = calloc(icnt ? icnt : 1u, sizeof *out->imports);
  out->exports = calloc(ecnt ? ecnt : 1u, sizeof *out->exports);
  if (!out->names || !out->imports || !out->exports)
    return -1;

  size_t p = noff;
  for (uint32_t i = 0; i < ncnt; i++) {
    int32_t sl = 0;
    if (swat4_ue2_read_compact_index(buf, len, &p, &sl) != 0 ||
        sl <= 0 || sl > 4096 || p + (size_t)sl + 4u > len)
      return -1;
    out->names[i] = malloc((size_t)sl + 1u);
    if (!out->names[i])
      return -1;
    memcpy(out->names[i], buf + p, (size_t)sl);
    out->names[i][sl] = '\0';
    p += (size_t)sl + 4u;
    out->nnames++;
  }

  p = ioff;
  for (uint32_t i = 0; i < icnt; i++) {
    struct swat4_ue2_import im;
    if (swat4_ue2_read_compact_index(buf, len, &p, &im.class_pkg) != 0 ||
        swat4_ue2_read_compact_index(buf, len, &p, &im.class_name) != 0 ||
        p + 4u > len)
      return -1;
    im.outer_idx = rds32(buf + p);
    p += 4u;
    if (swat4_ue2_read_compact_index(buf, len, &p, &im.object_name) != 0)
      return -1;
    out->imports[i] = im;
    out->nimports++;
  }

  p = eoff;
  for (uint32_t i = 0; i < ecnt; i++) {
    struct swat4_ue2_export ex;
    memset(&ex, 0, sizeof ex);
    if (swat4_ue2_read_compact_index(buf, len, &p, &ex.class_idx) != 0 ||
        swat4_ue2_read_compact_index(buf, len, &p, &ex.super_idx) != 0 ||
        p + 4u > len)
      return -1;
    ex.outer_idx = rds32(buf + p);
    p += 4u;
    if (swat4_ue2_read_compact_index(buf, len, &p, &ex.object_name) != 0 ||
        p + 4u > len)
      return -1;
    ex.object_flags = rd32(buf + p);
    p += 4u;
    if (swat4_ue2_read_compact_index(buf, len, &p, &ex.serial_size) != 0 || ex.serial_size < 0)
      return -1;
    if (ex.serial_size > 0 &&
        swat4_ue2_read_compact_index(buf, len, &p, &ex.serial_offset) != 0)
      return -1;
    out->exports[i] = ex;
    out->nexports++;
  }
  return 0;
}

int swat4_ue2_open_mem(const uint8_t *buf, size_t len, struct swat4_ue2_pkg *out)
{
  if (!buf || !out)
    return -1;
  memset(out, 0, sizeof *out);
  if (parse_pkg(buf, len, out) != 0) {
    swat4_ue2_close(out);
    return -1;
  }
  return 0;
}

int swat4_ue2_open_file(const char *path, struct swat4_ue2_pkg *out)
{
  if (!path || !out)
    return -1;
  memset(out, 0, sizeof *out);
  FILE *f = fopen(path, "rb");
  if (!f)
    return -1;
  if (fseek(f, 0, SEEK_END) != 0) {
    fclose(f);
    return -1;
  }
  long sz = ftell(f);
  if (sz < 64L || sz > 512L * 1024L * 1024L || fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    return -1;
  }
  size_t len = (size_t)sz;
  uint8_t *buf = malloc(len);
  if (!buf) {
    fclose(f);
    return -1;
  }
  if (fread(buf, 1, len, f) != len) {
    fclose(f);
    free(buf);
    return -1;
  }
  fclose(f);
  out->owned_buf = buf;
  if (parse_pkg(buf, len, out) != 0) {
    swat4_ue2_close(out);
    return -1;
  }
  return 0;
}

static const char *subdir_for_ext(const char *ext)
{
  if (ascii_ieq(ext, ".utx")) return "Textures";
  if (ascii_ieq(ext, ".uax")) return "Sounds";
  if (ascii_ieq(ext, ".s4m")) return "Maps";
  if (ascii_ieq(ext, ".usx")) return "StaticMeshes";
  if (ascii_ieq(ext, ".ukx")) return "Animations";
  if (ascii_ieq(ext, ".u")) return "Classes";
  return NULL;
}

int swat4_ue2_open_named(const char *install_root, const char *pkg_name,
                         const char *ext_hint, struct swat4_ue2_pkg *out)
{
  if (!install_root || !*install_root || !pkg_name || !*pkg_name || !out)
    return -1;

  const char *dot = strrchr(pkg_name, '.');
  const char *exts[5] = { ".utx", ".uax", ".usx", ".ukx", ".s4m" };
  int nexts = 5;
  if (dot) {
    exts[0] = "";
    nexts = 1;
  } else if (ext_hint && *ext_hint) {
    exts[0] = ext_hint;
    nexts = 1;
  }

  for (int i = 0; i < nexts; i++) {
    const char *e = dot ? dot : exts[i];
    const char *sub = subdir_for_ext(e);
    if (!sub)
      continue;
    const char *trees[2] = { "ContentExpansion", "Content" };
    for (int t = 0; t < 2; t++) {
      char rel[256], path[1024];
      size_t tl = strlen(trees[t]), sl = strlen(sub), pl = strlen(pkg_name), el = strlen(exts[i]);
      if (tl + 1u + sl + 1u + pl + el >= sizeof rel)
        continue;
      memcpy(rel, trees[t], tl);
      rel[tl] = '/';
      memcpy(rel + tl + 1u, sub, sl);
      rel[tl + 1u + sl] = '/';
      memcpy(rel + tl + 1u + sl + 1u, pkg_name, pl);
      if (el > 0)
        memcpy(rel + tl + 1u + sl + 1u + pl, exts[i], el);
      rel[tl + 1u + sl + 1u + pl + el] = '\0';
      if (swat4_resolve_path(install_root, rel, path, sizeof path) == 0)
        return swat4_ue2_open_file(path, out);
    }
  }
  return -1;
}

void swat4_ue2_close(struct swat4_ue2_pkg *pkg)
{
  if (!pkg)
    return;
  for (size_t i = 0; i < pkg->nnames; i++)
    free(pkg->names[i]);
  free(pkg->names);
  free(pkg->imports);
  free(pkg->exports);
  free(pkg->owned_buf);
  memset(pkg, 0, sizeof *pkg);
}

const char *swat4_ue2_name(const struct swat4_ue2_pkg *pkg, int32_t idx)
{
  if (!pkg || idx < 0 || (size_t)idx >= pkg->nnames)
    return NULL;
  return pkg->names[idx];
}

const char *swat4_ue2_obj_name(const struct swat4_ue2_pkg *pkg, int32_t obj_ref)
{
  if (!pkg)
    return NULL;
  if (obj_ref == 0)
    return "None";
  if (obj_ref < 0) {
    size_t ii = (size_t)(-obj_ref - 1);
    if (ii >= pkg->nimports)
      return NULL;
    return swat4_ue2_name(pkg, pkg->imports[ii].object_name);
  }
  size_t ei = (size_t)(obj_ref - 1);
  if (ei >= pkg->nexports)
    return NULL;
  return swat4_ue2_name(pkg, pkg->exports[ei].object_name);
}

const char *swat4_ue2_obj_package(const struct swat4_ue2_pkg *pkg, int32_t obj_ref)
{
  if (!pkg || obj_ref == 0)
    return NULL;
  int32_t cur = obj_ref;
  for (int depth = 0; depth < 16 && cur != 0; depth++) {
    int32_t outer = 0;
    if (cur < 0) {
      size_t ii = (size_t)(-cur - 1);
      if (ii >= pkg->nimports)
        return NULL;
      outer = pkg->imports[ii].outer_idx;
      if (outer == 0)
        return swat4_ue2_name(pkg, pkg->imports[ii].object_name);
    } else {
      size_t ei = (size_t)(cur - 1);
      if (ei >= pkg->nexports)
        return NULL;
      outer = pkg->exports[ei].outer_idx;
      if (outer == 0)
        return NULL; /* in-package export without external root import */
    }
    cur = outer;
  }
  return NULL;
}

const char *swat4_ue2_export_class(const struct swat4_ue2_pkg *pkg, size_t exp_idx)
{
  if (!pkg || exp_idx >= pkg->nexports)
    return NULL;
  int32_t cls = pkg->exports[exp_idx].class_idx;
  if (cls == 0)
    return "Class";
  return swat4_ue2_obj_name(pkg, cls);
}

int swat4_ue2_find_export(const struct swat4_ue2_pkg *pkg, const char *obj_name,
                          const char *class_filter, size_t *out_idx)
{
  if (!pkg || !obj_name || !*obj_name || !out_idx)
    return -1;
  const char *dot = strchr(obj_name, '.');
  char outer_part[64] = "";
  const char *leaf = obj_name;
  if (dot) {
    size_t ol = (size_t)(dot - obj_name);
    if (ol >= sizeof outer_part)
      ol = sizeof outer_part - 1u;
    memcpy(outer_part, obj_name, ol);
    outer_part[ol] = '\0';
    leaf = dot + 1;
  }

  for (size_t i = 0; i < pkg->nexports; i++) {
    const char *on = swat4_ue2_name(pkg, pkg->exports[i].object_name);
    if (!on || !ascii_ieq(on, leaf))
      continue;
    if (outer_part[0]) {
      const char *ou = swat4_ue2_obj_name(pkg, pkg->exports[i].outer_idx);
      if (!ou || !ascii_ieq(ou, outer_part))
        continue;
    }
    if (class_filter && *class_filter) {
      const char *cn = swat4_ue2_export_class(pkg, i);
      if (!cn || !ascii_ieq(cn, class_filter))
        continue;
    }
    *out_idx = i;
    return 0;
  }
  return -1;
}

int swat4_ue2_export_body(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                          size_t *out_pos, size_t *out_end)
{
  if (!pkg || exp_idx >= pkg->nexports || !out_pos || !out_end)
    return -1;
  const struct swat4_ue2_export *ex = &pkg->exports[exp_idx];
  if (ex->serial_size <= 0 || ex->serial_offset < 0)
    return -1;
  size_t soff = (size_t)ex->serial_offset;
  size_t ssz = (size_t)ex->serial_size;
  if (soff > pkg->len || ssz > pkg->len - soff)
    return -1;
  size_t end = soff + ssz;
  size_t pos = soff;
  if (pkg->licensee >= 25u && ex->class_idx != 0) {
    if ((ex->object_flags & SWAT4_UE2_RF_HAS_STACK) != 0u) {
      if (end - pos < 58u)
        return -1;
      pos += 48u;
      for (int k = 0; k < 4; k++) {
        int32_t tmp = 0;
        if (swat4_ue2_read_compact_index(pkg->buf, end, &pos, &tmp) != 0)
          return -1;
      }
      if (pos + 5u > end)
        return -1;
      pos += 5u;
      {
        int32_t tmp = 0;
        if (swat4_ue2_read_compact_index(pkg->buf, end, &pos, &tmp) != 0)
          return -1;
      }
      if (pos + 4u > end)
        return -1;
      pos += 4u;
    } else {
      if (end - pos < 12u)
        return -1;
      pos += 12u;
    }
  }
  *out_pos = pos;
  *out_end = end;
  return 0;
}

int swat4_ue2_walk_props(const struct swat4_ue2_pkg *pkg, size_t *pos, size_t end,
                         swat4_ue2_prop_cb cb, void *ctx)
{
  if (!pkg || !pos || *pos > end || end > pkg->len)
    return -1;
  while (*pos < end) {
    int32_t name_idx = 0;
    if (swat4_ue2_read_compact_index(pkg->buf, end, pos, &name_idx) != 0)
      return -1;
    const char *pname = swat4_ue2_name(pkg, name_idx);
    if (!pname)
      return -1;
    if (strcmp(pname, "None") == 0)
      return 0;

    if (*pos >= end)
      return -1;
    uint8_t info = pkg->buf[(*pos)++];
    uint8_t type = info & 0x0fu;
    uint8_t sc = (info >> 4) & 0x07u;
    uint8_t ab = (info & 0x80u) != 0;

    const char *sname = NULL;
    if (type == SWAT4_PROP_STRUCT) {
      int32_t sidx = 0;
      if (swat4_ue2_read_compact_index(pkg->buf, end, pos, &sidx) != 0)
        return -1;
      sname = swat4_ue2_name(pkg, sidx);
      if (!sname)
        return -1;
    }

    size_t sz = 0;
    switch (sc) {
    case 0: sz = 1u; break;
    case 1: sz = 2u; break;
    case 2: sz = 4u; break;
    case 3: sz = 12u; break;
    case 4: sz = 16u; break;
    case 5:
      if (*pos >= end) return -1;
      sz = pkg->buf[(*pos)++];
      break;
    case 6:
      if (*pos + 2u > end) return -1;
      sz = rd16(pkg->buf + *pos);
      *pos += 2u;
      break;
    case 7:
      if (*pos + 4u > end) return -1;
      sz = rd32(pkg->buf + *pos);
      *pos += 4u;
      break;
    }

    int32_t arr_idx = 0;
    if (type != SWAT4_PROP_BOOL && ab) {
      if (*pos >= end)
        return -1;
      uint8_t a0 = pkg->buf[(*pos)++];
      if ((a0 & 0x80u) == 0u) {
        arr_idx = (int32_t)a0;
      } else if ((a0 & 0xc0u) == 0x80u) {
        if (*pos >= end) return -1;
        arr_idx = ((int32_t)(a0 & 0x3fu) << 8) | pkg->buf[(*pos)++];
      } else {
        if (*pos + 3u > end) return -1;
        arr_idx = ((int32_t)(a0 & 0x3fu) << 24) |
                  ((int32_t)pkg->buf[*pos] << 16) |
                  ((int32_t)pkg->buf[*pos + 1u] << 8) |
                  (int32_t)pkg->buf[*pos + 2u];
        *pos += 3u;
      }
    }

    if (type == SWAT4_PROP_BOOL)
      sz = 0;
    if (*pos + sz > end)
      return -1;

    struct swat4_ue2_prop prop = {
      .name = pname,
      .struct_name = sname,
      .type = type,
      .bool_val = (type == SWAT4_PROP_BOOL) ? ab : 0u,
      .array_index = arr_idx,
      .data = pkg->buf + *pos,
      .size = sz
    };
    *pos += sz;
    if (cb && cb(pkg, &prop, ctx) != 0)
      return -1;
  }
  return -1; /* EOF before "None" */
}

int swat4_ue2_prop_compact_ref(const struct swat4_ue2_prop *prop, int32_t *out)
{
  if (!prop || !out || !prop->data || prop->size == 0)
    return -1;
  size_t p = 0;
  return swat4_ue2_read_compact_index(prop->data, prop->size, &p, out);
}

int swat4_ue2_prop_i32(const struct swat4_ue2_prop *prop, int32_t *out)
{
  if (!prop || !out || !prop->data || prop->size != 4u)
    return -1;
  *out = rds32(prop->data);
  return 0;
}

int swat4_ue2_prop_u8(const struct swat4_ue2_prop *prop, uint8_t *out)
{
  if (!prop || !out || !prop->data || prop->size != 1u)
    return -1;
  *out = prop->data[0];
  return 0;
}

int swat4_ue2_prop_f32(const struct swat4_ue2_prop *prop, float *out)
{
  if (!prop || !out || !prop->data || prop->size != 4u)
    return -1;
  memcpy(out, prop->data, 4u);
  return 0;
}

int swat4_ue2_prop_vec3(const struct swat4_ue2_prop *prop, float out[3])
{
  if (!prop || !out || !prop->data || prop->size != 12u)
    return -1;
  memcpy(out, prop->data, 12u);
  return 0;
}

int swat4_ue2_prop_rotator(const struct swat4_ue2_prop *prop, int32_t out_pyr[3])
{
  if (!prop || !out_pyr || !prop->data || prop->size != 12u)
    return -1;
  out_pyr[0] = rds32(prop->data + 0u);
  out_pyr[1] = rds32(prop->data + 4u);
  out_pyr[2] = rds32(prop->data + 8u);
  return 0;
}

int swat4_ue2_prop_str(const struct swat4_ue2_prop *prop, char *out, size_t cap)
{
  if (!out || cap == 0)
    return -1;
  out[0] = '\0';
  if (!prop || !prop->data || prop->size == 0)
    return -1;
  size_t p = 0;
  int32_t sl = 0;
  if (swat4_ue2_read_compact_index(prop->data, prop->size, &p, &sl) != 0)
    return -1;
  if (sl == 0)
    return 0;
  if (sl < 0 || p + (size_t)sl > prop->size)
    return -1;
  size_t n = (size_t)sl;
  while (n > 0 && prop->data[p + n - 1u] == '\0')
    n--;
  if (n >= cap)
    n = cap - 1u;
  if (n > 0)
    memcpy(out, prop->data + p, n);
  out[n] = '\0';
  return 0;
}

int swat4_ue2_load_sound(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                         struct swat3_pcm *out)
{
  if (!pkg || !out || exp_idx >= pkg->nexports)
    return -1;
  const char *cname = swat4_ue2_export_class(pkg, exp_idx);
  if (!cname || !ascii_ieq(cname, "Sound"))
    return -1;

  size_t pos = 0, end = 0;
  if (swat4_ue2_export_body(pkg, exp_idx, &pos, &end) != 0)
    return -1;
  if (swat4_ue2_walk_props(pkg, &pos, end, NULL, NULL) != 0)
    return -1;

  int32_t ftype_idx = 0, wav_bytes = 0;
  if (swat4_ue2_read_compact_index(pkg->buf, end, &pos, &ftype_idx) != 0 ||
      pos + 4u > end)
    return -1;
  pos += 4u; /* end_offset */
  if (swat4_ue2_read_compact_index(pkg->buf, end, &pos, &wav_bytes) != 0 ||
      wav_bytes <= 0 || pos + (size_t)wav_bytes > end)
    return -1;

  return swat3_fmt_load_wav(pkg->buf + pos, (size_t)wav_bytes, out);
}

static uint32_t pack_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
  return ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | (uint32_t)a;
}

struct tex_props {
  uint8_t format;
  uint8_t has_format;
  uint8_t masked;
  uint8_t has_const_col;
  uint8_t output_blending;
  uint8_t has_output_blending;
  uint8_t alpha_tex;
  uint8_t alpha_blend;
  uint8_t fb_blending;
  uint8_t has_fb_blending;
  uint32_t const_col_rgba;
  int32_t usize;
  int32_t vsize;
  int32_t palette_ref;
  int32_t diffuse_ref;
  int32_t self_illum_ref;
  int32_t self_illum_mask_ref;
  int32_t opacity_ref;
  int32_t material_ref;
  int32_t faces_ref;
  int32_t fallback_ref;
};

static int tex_seq_item_cb(const struct swat4_ue2_pkg *pkg,
                           const struct swat4_ue2_prop *p, void *ctx)
{
  (void)pkg;
  int32_t *out_ref = ctx;
  if (!*out_ref && ascii_ieq(p->name, "Material") && p->type == SWAT4_PROP_OBJECT)
    (void)swat4_ue2_prop_compact_ref(p, out_ref);
  return 0;
}

static int tex_prop_cb(const struct swat4_ue2_pkg *pkg,
                       const struct swat4_ue2_prop *p, void *ctx)
{
  struct tex_props *tp = ctx;
  if (ascii_ieq(p->name, "Format")) {
    if (swat4_ue2_prop_u8(p, &tp->format) == 0)
      tp->has_format = 1;
  } else if (ascii_ieq(p->name, "USize")) {
    swat4_ue2_prop_i32(p, &tp->usize);
  } else if (ascii_ieq(p->name, "VSize")) {
    swat4_ue2_prop_i32(p, &tp->vsize);
  } else if (ascii_ieq(p->name, "Palette")) {
    swat4_ue2_prop_compact_ref(p, &tp->palette_ref);
  } else if (ascii_ieq(p->name, "bMasked")) {
    tp->masked = p->bool_val;
  } else if (ascii_ieq(p->name, "bAlphaTexture")) {
    tp->alpha_tex = p->bool_val;
  } else if (ascii_ieq(p->name, "AlphaBlend")) {
    tp->alpha_blend = p->bool_val;
  } else if (ascii_ieq(p->name, "OutputBlending")) {
    if (swat4_ue2_prop_u8(p, &tp->output_blending) == 0)
      tp->has_output_blending = 1;
  } else if (ascii_ieq(p->name, "FrameBufferBlending")) {
    if (swat4_ue2_prop_u8(p, &tp->fb_blending) == 0)
      tp->has_fb_blending = 1;
  } else if (ascii_ieq(p->name, "Color") && p->type == SWAT4_PROP_STRUCT && p->size == 4u) {
    tp->has_const_col = 1u;
    tp->const_col_rgba = pack_rgba(p->data[2], p->data[1], p->data[0], p->data[3]);
  } else if (ascii_ieq(p->name, "Diffuse") && !tp->diffuse_ref) {
    swat4_ue2_prop_compact_ref(p, &tp->diffuse_ref);
  } else if (ascii_ieq(p->name, "SelfIllumination") && !tp->self_illum_ref) {
    swat4_ue2_prop_compact_ref(p, &tp->self_illum_ref);
  } else if (ascii_ieq(p->name, "SelfIlluminationMask") && !tp->self_illum_mask_ref) {
    swat4_ue2_prop_compact_ref(p, &tp->self_illum_mask_ref);
  } else if (ascii_ieq(p->name, "Opacity") && !tp->opacity_ref) {
    swat4_ue2_prop_compact_ref(p, &tp->opacity_ref);
  } else if ((ascii_ieq(p->name, "Material") ||
              ascii_ieq(p->name, "Material1") ||
              ascii_ieq(p->name, "Material2") ||
              ascii_ieq(p->name, "BaseMaterial")) && !tp->material_ref) {
    swat4_ue2_prop_compact_ref(p, &tp->material_ref);
  } else if (ascii_ieq(p->name, "Faces") && p->type == SWAT4_PROP_OBJECT && !tp->faces_ref) {
    swat4_ue2_prop_compact_ref(p, &tp->faces_ref);
  } else if (ascii_ieq(p->name, "SequenceItems") && p->type == SWAT4_PROP_ARRAY &&
             p->data && p->size > 1u && !tp->material_ref) {
    size_t sp = 0;
    int32_t cnt = 0;
    if (swat4_ue2_read_compact_index(p->data, p->size, &sp, &cnt) == 0 && cnt > 0) {
      struct swat4_ue2_pkg tmp = *pkg;
      tmp.buf = p->data;
      tmp.len = p->size;
      (void)swat4_ue2_walk_props(&tmp, &sp, p->size, tex_seq_item_cb, &tp->material_ref);
    }
  } else if (ascii_ieq(p->name, "FallbackMaterial") && !tp->fallback_ref) {
    swat4_ue2_prop_compact_ref(p, &tp->fallback_ref);
  }
  return 0;
}

static int32_t tex_props_next_ref(const struct tex_props *tp)
{
  if (tp->diffuse_ref) return tp->diffuse_ref;
  if (tp->self_illum_ref) return tp->self_illum_ref;
  if (tp->opacity_ref) return tp->opacity_ref;
  if (tp->material_ref) return tp->material_ref;
  if (tp->faces_ref) return tp->faces_ref;
  return tp->fallback_ref;
}

static void rgb565_to_rgb8(uint16_t c, uint8_t *r, uint8_t *g, uint8_t *b)
{
  uint8_t r5 = (uint8_t)((c >> 11) & 0x1fu);
  uint8_t g6 = (uint8_t)((c >> 5) & 0x3fu);
  uint8_t b5 = (uint8_t)(c & 0x1fu);
  *r = (uint8_t)((r5 << 3) | (r5 >> 2));
  *g = (uint8_t)((g6 << 2) | (g6 >> 4));
  *b = (uint8_t)((b5 << 3) | (b5 >> 2));
}

static void dxt_color_block(const uint8_t *blk, int allow_3color,
                            uint8_t rgb[4][3], uint8_t alpha[4])
{
  uint16_t c0 = rd16(blk), c1 = rd16(blk + 2u);
  rgb565_to_rgb8(c0, &rgb[0][0], &rgb[0][1], &rgb[0][2]);
  rgb565_to_rgb8(c1, &rgb[1][0], &rgb[1][1], &rgb[1][2]);
  alpha[0] = alpha[1] = alpha[2] = alpha[3] = 255u;
  if (!allow_3color || c0 > c1) {
    for (int ch = 0; ch < 3; ch++) {
      rgb[2][ch] = (uint8_t)((2u * rgb[0][ch] + rgb[1][ch] + 1u) / 3u);
      rgb[3][ch] = (uint8_t)((rgb[0][ch] + 2u * rgb[1][ch] + 1u) / 3u);
    }
  } else {
    for (int ch = 0; ch < 3; ch++) {
      rgb[2][ch] = (uint8_t)((rgb[0][ch] + rgb[1][ch]) / 2u);
      rgb[3][ch] = 0u;
    }
    alpha[3] = 0u;
  }
}

static void dxt5_interp_channel(const uint8_t *blk, uint8_t out16[16])
{
  uint8_t a0 = blk[0], a1 = blk[1];
  uint8_t lut[8];
  lut[0] = a0;
  lut[1] = a1;
  if (a0 > a1) {
    for (int i = 1; i <= 6; i++)
      lut[i + 1] = (uint8_t)(((7 - i) * a0 + i * a1 + 3) / 7);
  } else {
    for (int i = 1; i <= 4; i++)
      lut[i + 1] = (uint8_t)(((5 - i) * a0 + i * a1 + 2) / 5);
    lut[6] = 0u;
    lut[7] = 255u;
  }
  uint64_t bits = 0;
  for (int k = 0; k < 6; k++)
    bits |= ((uint64_t)blk[2 + k] << (8 * k));
  for (int i = 0; i < 16; i++)
    out16[i] = lut[(bits >> (3u * (unsigned)i)) & 7u];
}

static int load_palette(const struct swat4_ue2_pkg *pkg, int32_t pal_ref,
                        uint32_t pal[256], int masked)
{
  if (pal_ref <= 0 || (size_t)(pal_ref - 1) >= pkg->nexports)
    return -1;
  size_t pe = (size_t)(pal_ref - 1);
  const char *cn = swat4_ue2_export_class(pkg, pe);
  if (!cn || !ascii_ieq(cn, "Palette"))
    return -1;

  size_t pos = 0, end = 0;
  if (swat4_ue2_export_body(pkg, pe, &pos, &end) != 0 ||
      swat4_ue2_walk_props(pkg, &pos, end, NULL, NULL) != 0)
    return -1;
  int32_t cnt = 0;
  if (swat4_ue2_read_compact_index(pkg->buf, end, &pos, &cnt) != 0 ||
      cnt <= 0 || cnt > 256 || pos + (size_t)cnt * 4u > end)
    return -1;
  for (int i = 0; i < 256; i++)
    pal[i] = pack_rgba(0, 0, 0, 255);
  for (int32_t i = 0; i < cnt; i++) {
    const uint8_t *c = pkg->buf + pos + (size_t)i * 4u;
    uint8_t a = (masked && i == 0) ? 0u : c[3];
    pal[i] = pack_rgba(c[0], c[1], c[2], a);
  }
  return 0;
}

static int decode_tex_export(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                             struct swat3_image *out, uint8_t *out_uses_alpha)
{
  if (out_uses_alpha)
    *out_uses_alpha = 0u;
  size_t pos = 0, end = 0;
  if (swat4_ue2_export_body(pkg, exp_idx, &pos, &end) != 0)
    return -1;

  struct tex_props tp;
  memset(&tp, 0, sizeof tp);
  if (swat4_ue2_walk_props(pkg, &pos, end, tex_prop_cb, &tp) != 0)
    return -1;
  if (out_uses_alpha)
    *out_uses_alpha = (uint8_t)(tp.masked || tp.alpha_tex);

  int32_t mip_count = 0;
  if (swat4_ue2_read_compact_index(pkg->buf, end, &pos, &mip_count) != 0 || mip_count <= 0)
    return -1;

  if (pkg->licensee >= 25u) {
    if (pos + 17u > end)
      return -1;
    pos += 12u; /* mip 12-byte Vengeance prefix */
    uint32_t lazy_hdr_off = rd32(pkg->buf + pos);
    pos += 5u; /* lazy_hdr_off + pad byte */
    if (lazy_hdr_off >= pos && lazy_hdr_off < end)
      pos = lazy_hdr_off;
  }

  if (pos + 4u > end)
    return -1;
  uint32_t mip_end_off = rd32(pkg->buf + pos);
  pos += 4u;
  int32_t mip_bytes = 0;
  if (swat4_ue2_read_compact_index(pkg->buf, end, &pos, &mip_bytes) != 0 ||
      mip_bytes <= 0 || pos + (size_t)mip_bytes > end)
    return -1;

  const uint8_t *data = pkg->buf + pos;
  size_t tail = pos + (size_t)mip_bytes;
  if (mip_end_off >= tail && mip_end_off + 8u <= end)
    tail = mip_end_off;

  uint32_t w = (tp.usize > 0) ? (uint32_t)tp.usize : 0u;
  uint32_t h = (tp.vsize > 0) ? (uint32_t)tp.vsize : 0u;
  if (tail + 8u <= end) {
    uint32_t mw = rd32(pkg->buf + tail);
    uint32_t mh = rd32(pkg->buf + tail + 4u);
    if (mw > 0u && mh > 0u) {
      w = mw;
      h = mh;
    }
  }
  if (w == 0u || h == 0u || w > 8192u || h > 8192u)
    return -1;

  uint32_t *px = calloc((size_t)w * h, sizeof *px);
  if (!px)
    return -1;

  uint8_t fmt = tp.has_format ? tp.format : (uint8_t)SWAT4_TEXF_P8;
  size_t msz = (size_t)mip_bytes;
  int rc = 0;

  if (fmt == SWAT4_TEXF_P8) {
    uint32_t pal[256];
    if (msz < (size_t)w * h || load_palette(pkg, tp.palette_ref, pal, tp.masked) != 0)
      rc = -1;
    else {
      for (size_t i = 0; i < (size_t)w * h; i++)
        px[i] = pal[data[i]];
    }
  } else if (fmt == SWAT4_TEXF_L8) {
    if (msz < (size_t)w * h)
      rc = -1;
    else {
      for (size_t i = 0; i < (size_t)w * h; i++)
        px[i] = pack_rgba(data[i], data[i], data[i], 255u);
    }
  } else if (fmt == SWAT4_TEXF_RGB8) {
    if (msz < (size_t)w * h * 3u)
      rc = -1;
    else {
      for (size_t i = 0; i < (size_t)w * h; i++)
        px[i] = pack_rgba(data[i * 3u + 2u], data[i * 3u + 1u], data[i * 3u], 255u);
    }
  } else if (fmt == SWAT4_TEXF_RGBA8) {
    if (msz < (size_t)w * h * 4u)
      rc = -1;
    else {
      for (size_t i = 0; i < (size_t)w * h; i++)
        px[i] = pack_rgba(data[i * 4u + 2u], data[i * 4u + 1u],
                          data[i * 4u], data[i * 4u + 3u]);
    }
  } else if (fmt == SWAT4_TEXF_V8U8) {
    if (msz < (size_t)w * h * 2u)
      rc = -1;
    else {
      for (size_t i = 0; i < (size_t)w * h; i++) {
        uint8_t u = (uint8_t)((int)128 + (int8_t)data[i * 2u]);
        uint8_t v = (uint8_t)((int)128 + (int8_t)data[i * 2u + 1u]);
        px[i] = pack_rgba(u, v, 255u, 255u);
      }
    }
  } else if (fmt == SWAT4_TEXF_DXT1 || fmt == SWAT4_TEXF_DXT3 ||
             fmt == SWAT4_TEXF_DXT5 || fmt == SWAT4_TEXF_BC5) {
    uint32_t bx_cnt = (w + 3u) / 4u, by_cnt = (h + 3u) / 4u;
    size_t bbytes = (fmt == SWAT4_TEXF_DXT1) ? 8u : 16u;
    if (msz < (size_t)bx_cnt * by_cnt * bbytes) {
      rc = -1;
    } else {
      for (uint32_t by = 0; by < by_cnt; by++) {
        for (uint32_t bx = 0; bx < bx_cnt; bx++) {
          const uint8_t *blk = data + ((size_t)by * bx_cnt + bx) * bbytes;
          uint8_t rgb[4][3], calpha[4], a16[16], y16[16];
          uint32_t lut = 0;
          if (fmt == SWAT4_TEXF_BC5) {
            dxt5_interp_channel(blk, a16);
            dxt5_interp_channel(blk + 8u, y16);
          } else {
            const uint8_t *cblk = (fmt == SWAT4_TEXF_DXT1) ? blk : (blk + 8u);
            dxt_color_block(cblk, fmt == SWAT4_TEXF_DXT1, rgb, calpha);
            lut = rd32(cblk + 4u);
            if (fmt == SWAT4_TEXF_DXT5)
              dxt5_interp_channel(blk, a16);
          }
          for (uint32_t py = 0; py < 4u; py++) {
            uint32_t oy = by * 4u + py;
            if (oy >= h)
              continue;
            uint16_t arow3 = (fmt == SWAT4_TEXF_DXT3) ? rd16(blk + py * 2u) : 0u;
            for (uint32_t px_i = 0; px_i < 4u; px_i++) {
              uint32_t ox = bx * 4u + px_i;
              if (ox >= w)
                continue;
              unsigned pi = (unsigned)(py * 4u + px_i);
              if (fmt == SWAT4_TEXF_BC5) {
                double nx = ((double)a16[pi] / 127.5) - 1.0;
                double ny = ((double)y16[pi] / 127.5) - 1.0;
                double nz2 = 1.0 - nx * nx - ny * ny;
                double nz = (nz2 > 0.0) ? sqrt(nz2) : 0.0;
                uint8_t z = (uint8_t)(128.0 + nz * 127.0 + 0.5);
                px[(size_t)oy * w + ox] = pack_rgba(a16[pi], y16[pi], z, 255u);
              } else {
                uint32_t ci = (lut >> (2u * pi)) & 3u;
                uint8_t a = calpha[ci];
                if (fmt == SWAT4_TEXF_DXT3)
                  a = (uint8_t)(((arow3 >> (4u * px_i)) & 0x0fu) * 17u);
                else if (fmt == SWAT4_TEXF_DXT5)
                  a = a16[pi];
                px[(size_t)oy * w + ox] = pack_rgba(rgb[ci][0], rgb[ci][1], rgb[ci][2], a);
              }
            }
          }
        }
      }
    }
  } else {
    rc = -1;
  }

  if (rc != 0) {
    free(px);
    return -1;
  }
  out->w = w;
  out->h = h;
  out->px = px;
  return 0;
}

static int downsample_box_2x(struct swat3_image *img)
{
  if (!img || !img->px || (img->w <= 1u && img->h <= 1u))
    return -1;
  unsigned nw = (img->w > 1u) ? (img->w / 2u) : 1u;
  unsigned nh = (img->h > 1u) ? (img->h / 2u) : 1u;
  uint32_t *np = malloc((size_t)nw * nh * sizeof *np);
  if (!np)
    return -1;
  for (unsigned y = 0; y < nh; y++) {
    unsigned sy0 = (img->h > 1u) ? (y * 2u) : 0u;
    unsigned sy1 = (sy0 + 1u < img->h) ? (sy0 + 1u) : sy0;
    const uint32_t *row0 = img->px + (size_t)sy0 * img->w;
    const uint32_t *row1 = img->px + (size_t)sy1 * img->w;
    for (unsigned x = 0; x < nw; x++) {
      unsigned sx0 = (img->w > 1u) ? (x * 2u) : 0u;
      unsigned sx1 = (sx0 + 1u < img->w) ? (sx0 + 1u) : sx0;
      uint32_t c0 = row0[sx0], c1 = row0[sx1], c2 = row1[sx0], c3 = row1[sx1];
      uint32_t r = (((c0 >> 24) & 0xffu) + ((c1 >> 24) & 0xffu) +
                    ((c2 >> 24) & 0xffu) + ((c3 >> 24) & 0xffu) + 2u) >> 2;
      uint32_t g = (((c0 >> 16) & 0xffu) + ((c1 >> 16) & 0xffu) +
                    ((c2 >> 16) & 0xffu) + ((c3 >> 16) & 0xffu) + 2u) >> 2;
      uint32_t b = (((c0 >> 8)  & 0xffu) + ((c1 >> 8)  & 0xffu) +
                    ((c2 >> 8)  & 0xffu) + ((c3 >> 8)  & 0xffu) + 2u) >> 2;
      uint32_t a = ((c0 & 0xffu) + (c1 & 0xffu) + (c2 & 0xffu) + (c3 & 0xffu) + 2u) >> 2;
      np[(size_t)y * nw + x] = (r << 24) | (g << 16) | (b << 8) | a;
    }
  }
  free(img->px);
  img->px = np;
  img->w = nw;
  img->h = nh;
  return 0;
}

#define UE2_MAT_MAX_DEPTH 64u
#define UE2_MAT_MAX_VISITS 1024u

struct ue2_mat_visit {
  const uint8_t *root_buf;
  char pkg_name[64];
  size_t exp_idx;
};

struct ue2_mat_stack {
  struct ue2_mat_visit entries[UE2_MAT_MAX_DEPTH];
  size_t count;
  size_t visits;
};

static int ue2_mat_stack_push(struct ue2_mat_stack *stack,
                              const uint8_t *root_buf,
                              const char *pkg_name,
                              size_t exp_idx)
{
  if (!stack || stack->count >= UE2_MAT_MAX_DEPTH ||
      stack->visits >= UE2_MAT_MAX_VISITS)
    return -1;
  for (size_t i = 0; i < stack->count; i++) {
    const struct ue2_mat_visit *e = &stack->entries[i];
    if (e->exp_idx != exp_idx)
      continue;
    if ((pkg_name && *pkg_name && e->pkg_name[0])
            ? ascii_ieq(pkg_name, e->pkg_name)
            : (e->root_buf == root_buf))
      return -1;
  }
  struct ue2_mat_visit *dst = &stack->entries[stack->count++];
  dst->root_buf = root_buf;
  snprintf(dst->pkg_name, sizeof dst->pkg_name, "%s", pkg_name ? pkg_name : "");
  dst->exp_idx = exp_idx;
  stack->visits++;
  return 0;
}

int swat4_ue2_resolve_material_name(const struct swat4_ue2_pkg *pkg,
                                    int32_t obj_ref,
                                    char *out, size_t out_sz)
{
  if (!pkg || !out || out_sz == 0 || obj_ref == 0)
    return -1;
  out[0] = '\0';

  int32_t cur = obj_ref;
  struct ue2_mat_stack visited = {0};
  for (size_t hop = 0; hop < UE2_MAT_MAX_DEPTH; hop++) {
    if (cur < 0) {
      const char *rp = swat4_ue2_obj_package(pkg, cur);
      const char *on = swat4_ue2_obj_name(pkg, cur);
      if (!on || !*on)
        return -1;
      if (rp && *rp)
        snprintf(out, out_sz, "%s.%s", rp, on);
      else
        snprintf(out, out_sz, "%s", on);
      return 0;
    }
    size_t ei = (size_t)(cur - 1);
    if (ei >= pkg->nexports)
      return -1;
    if (ue2_mat_stack_push(&visited, pkg->buf, "", ei) != 0)
      break;
    const char *cname = swat4_ue2_export_class(pkg, ei);
    const char *oname = swat4_ue2_obj_name(pkg, cur);
    if (cname && ascii_ieq(cname, "Texture")) {
      if (!oname || !*oname)
        return -1;
      snprintf(out, out_sz, "%s", oname);
      return 0;
    }
    size_t pos = 0, end = 0;
    struct tex_props tp;
    memset(&tp, 0, sizeof tp);
    if (swat4_ue2_export_body(pkg, ei, &pos, &end) != 0 ||
        swat4_ue2_walk_props(pkg, &pos, end, tex_prop_cb, &tp) != 0)
      break;
    int32_t next = tex_props_next_ref(&tp);
    if (!next)
      break;
    cur = next;
  }
  const char *fb = swat4_ue2_obj_name(pkg, obj_ref);
  if (fb && *fb && strcmp(fb, "None") != 0) {
    snprintf(out, out_sz, "%s", fb);
    return 0;
  }
  return -1;
}

static int load_texture_resolved_dfs(const char *s4_root,
                                     const struct swat4_ue2_pkg *pkg,
                                     size_t exp_idx,
                                     struct swat3_image *out,
                                     unsigned max_dim,
                                     int world_mode,
                                     const char *pkg_name,
                                     struct ue2_mat_stack *visited);

static int resolve_and_load_ref_dfs(const char *s4_root,
                                    const struct swat4_ue2_pkg *pkg,
                                    const char *pkg_name,
                                    int32_t obj_ref,
                                    struct swat3_image *out,
                                    unsigned max_dim,
                                    int world_mode,
                                    struct ue2_mat_stack *visited)
{
  if (!pkg || !out || obj_ref == 0 || !visited)
    return -1;
  if (obj_ref > 0 && (size_t)(obj_ref - 1) < pkg->nexports)
    return load_texture_resolved_dfs(s4_root, pkg, (size_t)(obj_ref - 1),
                                     out, max_dim, world_mode, pkg_name, visited);
  if (obj_ref < 0 && s4_root && *s4_root) {
    const char *rp = swat4_ue2_obj_package(pkg, obj_ref);
    const char *on = swat4_ue2_obj_name(pkg, obj_ref);
    if (!rp || !*rp || !on || !*on)
      return -1;
    struct swat4_ue2_pkg np = {0};
    if (swat4_ue2_open_named(s4_root, rp, ".utx", &np) != 0)
      return -1;
    size_t ei = 0;
    int rc = (swat4_ue2_find_export(&np, on, NULL, &ei) == 0)
           ? load_texture_resolved_dfs(s4_root, &np, ei, out, max_dim, world_mode, rp, visited)
           : -1;
    swat4_ue2_close(&np);
    return rc;
  }
  return -1;
}

static void apply_opacity_mask(struct swat3_image *dst, const struct swat3_image *op)
{
  if (!dst || !dst->px || !op || !op->px || !dst->w || !dst->h || !op->w || !op->h)
    return;
  int has_alpha_var = 0;
  size_t on = (size_t)op->w * op->h;
  for (size_t i = 0; i < on; i++) {
    if ((op->px[i] & 0xffu) < 250u) { has_alpha_var = 1; break; }
  }
  for (unsigned y = 0; y < dst->h; y++) {
    unsigned oy = (y * op->h) / dst->h;
    for (unsigned x = 0; x < dst->w; x++) {
      unsigned ox = (x * op->w) / dst->w;
      uint32_t opx = op->px[(size_t)oy * op->w + ox];
      uint32_t a = has_alpha_var
                 ? (opx & 0xffu)
                 : ((((opx >> 24) & 0xffu) + ((opx >> 16) & 0xffu) + ((opx >> 8) & 0xffu)) / 3u);
      uint32_t *dp = &dst->px[(size_t)y * dst->w + x];
      *dp = (*dp & 0xffffff00u) | (a & 0xffu);
    }
  }
}

static size_t image_pixel_count(const struct swat3_image *img)
{
  if (!img || !img->px || !img->h || img->w > SIZE_MAX / sizeof *img->px / img->h)
    return 0;
  return (size_t)img->w * img->h;
}

/* Callers validate image dimensions before sampling. */
static uint32_t sample_material_pixel(const struct swat3_image *img,
                                      unsigned x, unsigned y,
                                      unsigned dst_w, unsigned dst_h)
{
  size_t sx = (size_t)((uint64_t)x * img->w / dst_w);
  size_t sy = (size_t)((uint64_t)y * img->h / dst_h);
  return img->px[sy * img->w + sx];
}

static int layer_mask_has_alpha(const struct swat3_image *mask)
{
  size_t n = image_pixel_count(mask);
  for (size_t i = 0; i < n; i++)
    if ((mask->px[i] & 0xffu) < 255u)
      return 1;
  return 0;
}

static uint32_t sample_mask_weight(const struct swat3_image *mask,
                                   unsigned x, unsigned y,
                                   unsigned dst_w, unsigned dst_h,
                                   int has_alpha_var)
{
  uint32_t px = sample_material_pixel(mask, x, y, dst_w, dst_h);
  if (has_alpha_var)
    return px & 0xffu;
  return ((px >> 24) + ((px >> 16) & 0xffu) + ((px >> 8) & 0xffu)) / 3u;
}

static void apply_self_illumination(struct swat3_image *dst,
                                    const struct swat3_image *illum,
                                    const struct swat3_image *illum_mask)
{
  if (!image_pixel_count(dst) || !image_pixel_count(illum))
    return;
  int have_illum_mask = image_pixel_count(illum_mask) != 0;
  int illum_alpha = have_illum_mask && layer_mask_has_alpha(illum_mask);
  for (unsigned y = 0; y < dst->h; y++) {
    for (unsigned x = 0; x < dst->w; x++) {
      uint32_t ipx = sample_material_pixel(illum, x, y, dst->w, dst->h);
      uint32_t iw = have_illum_mask
                  ? sample_mask_weight(illum_mask, x, y, dst->w, dst->h, illum_alpha) : 255u;
      uint32_t *dp = &dst->px[(size_t)y * dst->w + x];
      uint32_t px = *dp, layered = px & 0xffu;
      for (unsigned shift = 8u; shift < 32u; shift += 8u) {
        uint32_t c = (px >> shift) & 0xffu;
        uint32_t ic = (ipx >> shift) & 0xffu;
        c = (c * (255u - iw) + ic * iw + 127u) / 255u;
        layered |= c << shift;
      }
      *dp = layered;
    }
  }
}

static void apply_color_tint(struct swat3_image *dst, uint32_t tint_rgba,
                             int alpha_blend)
{
  const uint32_t tr = (tint_rgba >> 24) & 0xffu;
  const uint32_t tg = (tint_rgba >> 16) & 0xffu;
  const uint32_t tb = (tint_rgba >> 8) & 0xffu;
  const uint32_t ta = tint_rgba & 0xffu;
  size_t count = image_pixel_count(dst);
  for (size_t i = 0; i < count; i++) {
    uint32_t px = dst->px[i];
    uint32_t r = (((px >> 24) & 0xffu) * tr + 127u) / 255u;
    uint32_t g = (((px >> 16) & 0xffu) * tg + 127u) / 255u;
    uint32_t b = (((px >> 8) & 0xffu) * tb + 127u) / 255u;
    uint32_t a = px & 0xffu;
    if (alpha_blend)
      a = (a * ta + 127u) / 255u;
    dst->px[i] = (r << 24) | (g << 16) | (b << 8) | a;
  }
}

static int load_texture_resolved_dfs(const char *s4_root,
                                     const struct swat4_ue2_pkg *pkg,
                                     size_t exp_idx,
                                     struct swat3_image *out,
                                     unsigned max_dim,
                                     int world_mode,
                                     const char *pkg_name,
                                     struct ue2_mat_stack *visited)
{
  if (!pkg || !out || exp_idx >= pkg->nexports || !visited)
    return -1;
  memset(out, 0, sizeof *out);

  const size_t saved_count = visited->count;
  const struct swat4_ue2_pkg *cur_pkg = pkg;
  struct swat4_ue2_pkg owned_pkg = {0};
  int owns_pkg = 0;
  size_t cur = exp_idx;
  char cur_pkg_name[64];
  snprintf(cur_pkg_name, sizeof cur_pkg_name, "%s", pkg_name ? pkg_name : "");
  int rc = -1;
  int force_opaque = 0;
  int force_masked = 0;
  int has_opacity = 0;
  uint8_t tex_uses_alpha = 0u;

  for (;;) {
    if (ue2_mat_stack_push(visited, cur_pkg->buf, cur_pkg_name, cur) != 0)
      break;
    const char *cname = swat4_ue2_export_class(cur_pkg, cur);
    if (!cname)
      break;
    if (ascii_ieq(cname, "Texture")) {
      rc = decode_tex_export(cur_pkg, cur, out, &tex_uses_alpha);
      break;
    }
    size_t pos = 0, end = 0;
    if (swat4_ue2_export_body(cur_pkg, cur, &pos, &end) != 0)
      break;
    struct tex_props tp;
    memset(&tp, 0, sizeof tp);
    if (swat4_ue2_walk_props(cur_pkg, &pos, end, tex_prop_cb, &tp) != 0)
      break;
    if (ascii_ieq(cname, "ConstantColor")) {
      uint32_t col = tp.has_const_col ? tp.const_col_rgba : 0xffffffffu;
      if (force_opaque || (world_mode && !has_opacity && !force_masked)) col |= 0xffu;
      uint32_t *px = malloc(16u * sizeof *px);
      if (px) {
        for (int k = 0; k < 16; k++) px[k] = col;
        out->w = 4u; out->h = 4u; out->px = px;
        rc = 0;
      }
      break;
    }
    if (ascii_ieq(cname, "Shader")) {
      if (tp.output_blending == 1u) {
        force_masked = 1;
        force_opaque = 0;
      } else if (tp.has_output_blending && tp.output_blending > 1u) {
        has_opacity = 1;
        force_opaque = 0;
      } else if (tp.opacity_ref != 0) {
        has_opacity = 1;
        force_opaque = 0;
      } else if (tp.opacity_ref == 0 && tp.output_blending == 0u) {
        if (!force_masked && !has_opacity)
          force_opaque = 1;
      }
      int separate_opacity = tp.opacity_ref != 0 && tp.opacity_ref != tp.diffuse_ref;
      if (tp.diffuse_ref != 0 && (separate_opacity || tp.self_illum_ref)) {
        struct swat3_image diff = {0};
        if (resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.diffuse_ref,
                                     &diff, max_dim, 0, visited) == 0) {
          struct swat3_image op = {0}, illum = {0}, illum_mask = {0};
          if (separate_opacity &&
              resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.opacity_ref,
                                       &op, max_dim, 0, visited) == 0)
            apply_opacity_mask(&diff, &op);
          free(op.px);
          if (tp.self_illum_ref &&
              resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.self_illum_ref,
                                       &illum, max_dim, 0, visited) == 0 &&
              tp.self_illum_mask_ref)
            (void)resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name,
                                           tp.self_illum_mask_ref, &illum_mask, max_dim, 0, visited);
          if (tp.self_illum_mask_ref != 0 && !image_pixel_count(&illum_mask)) {
            free(illum.px);
            illum = (struct swat3_image){0};
          }
          apply_self_illumination(&diff, &illum, &illum_mask);
          free(illum.px);
          free(illum_mask.px);
          *out = diff;
          rc = 0;
          /* Post-loop applies force_opaque/force_masked and max_dim downsampling. */
          break;
        }
        free(diff.px);
        if (tex_props_next_ref(&tp) == tp.diffuse_ref)
          break;
      }
      if (tex_props_next_ref(&tp) == 0) {
        uint32_t *px = malloc(256u * sizeof *px);
        if (px) {
          for (int k = 0; k < 256; k++) px[k] = 0x6c6c6cffu;
          out->w = 16u; out->h = 16u; out->px = px;
          rc = 0;
        }
        break;
      }
    } else if (ascii_ieq(cname, "ColorModifier")) {
      int32_t child_ref = tex_props_next_ref(&tp);
      if ((tp.has_const_col || tp.alpha_blend) && child_ref != 0) {
        struct swat3_image child = {0};
        /* AlphaBlend, has_opacity, or force_masked disables world-mode opacity to preserve child alpha. */
        if (resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name,
                                     child_ref, &child, max_dim, (tp.alpha_blend || has_opacity || force_masked) ? 0 : world_mode, visited) == 0) {
          /* Child already finalized its own world_mode/FinalBlend/bMasked alpha. */
          if (tp.has_const_col) apply_color_tint(&child, tp.const_col_rgba, !force_opaque && tp.alpha_blend);
          has_opacity = 1;
          *out = child;
          rc = 0;
          break;
        }
        free(child.px);
        break;
      }
    } else if (ascii_ieq(cname, "FinalBlend")) {
      if (!tp.has_fb_blending || tp.fb_blending == 0u) {
        if (!force_masked && !has_opacity)
          force_opaque = 1;
      } else {
        has_opacity = 1;
        force_opaque = 0;
      }
    } else if (ascii_ieq(cname, "TexEnvMap") || ascii_ieq(cname, "Cubemap")) {
      if (!force_masked && !has_opacity)
        force_opaque = 1;
    }
    int32_t next = tex_props_next_ref(&tp);
    if (next > 0 && (size_t)(next - 1) < cur_pkg->nexports) {
      cur = (size_t)(next - 1);
      continue;
    }
    if (next < 0 && s4_root && *s4_root) {
      const char *rp = swat4_ue2_obj_package(cur_pkg, next);
      const char *on = swat4_ue2_obj_name(cur_pkg, next);
      if (!rp || !*rp || !on || !*on)
        break;
      char pkg_copy[64], obj_copy[64];
      snprintf(pkg_copy, sizeof pkg_copy, "%s", rp);
      snprintf(obj_copy, sizeof obj_copy, "%s", on);
      struct swat4_ue2_pkg next_pkg = {0};
      if (swat4_ue2_open_named(s4_root, pkg_copy, ".utx", &next_pkg) != 0)
        break;
      if (owns_pkg)
        swat4_ue2_close(&owned_pkg);
      snprintf(cur_pkg_name, sizeof cur_pkg_name, "%s", pkg_copy);
      owned_pkg = next_pkg;
      owns_pkg = 1;
      cur_pkg = &owned_pkg;
      if (swat4_ue2_find_export(cur_pkg, obj_copy, NULL, &cur) != 0)
        break;
      continue;
    }
    break;
  }

  if (owns_pkg)
    swat4_ue2_close(&owned_pkg);

  if (world_mode && !tex_uses_alpha && !force_masked && !has_opacity)
    force_opaque = 1;

  if (rc == 0 && out->px && out->w && out->h) {
    const size_t n = (size_t)out->w * out->h;
    if (force_opaque && !tex_uses_alpha) {
      for (size_t i = 0; i < n; i++)
        out->px[i] |= 0xffu;
    } else if (force_masked) {
      for (size_t i = 0; i < n; i++) {
        uint32_t a = ((out->px[i] & 0xffu) >= 128u) ? 255u : 0u;
        out->px[i] = (out->px[i] & 0xffffff00u) | a;
      }
    }
  }

  if (rc == 0 && max_dim > 0u) {
    while ((out->w > max_dim || out->h > max_dim) &&
           downsample_box_2x(out) == 0)
      ;
  }
  visited->count = saved_count;
  return rc;
}

int swat4_ue2_load_texture_resolved(const char *s4_root,
                                    const struct swat4_ue2_pkg *pkg,
                                    size_t exp_idx,
                                    struct swat3_image *out,
                                    unsigned max_dim)
{
  struct ue2_mat_stack visited = {0};
  return load_texture_resolved_dfs(s4_root, pkg, exp_idx, out, max_dim, 0, "", &visited);
}

int swat4_ue2_load_texture_world(const char *s4_root,
                                 const struct swat4_ue2_pkg *pkg,
                                 size_t exp_idx,
                                 struct swat3_image *out,
                                 unsigned max_dim)
{
  struct ue2_mat_stack visited = {0};
  return load_texture_resolved_dfs(s4_root, pkg, exp_idx, out, max_dim, 1, "", &visited);
}

int swat4_ue2_get_material_size(const char *s4_root,
                                const struct swat4_ue2_pkg *pkg,
                                int32_t obj_ref,
                                uint32_t *out_w, uint32_t *out_h)
{
  if (!pkg || obj_ref == 0 || !out_w || !out_h)
    return -1;
  const struct swat4_ue2_pkg *cur_pkg = pkg;
  struct swat4_ue2_pkg owned_pkg = {0};
  int owns_pkg = 0;
  size_t cur = 0;
  int rc = -1;

  int32_t cur_ref = obj_ref;
  struct ue2_mat_stack visited = {0};
  char cur_pkg_name[64] = {0};
  for (size_t hop = 0; hop < UE2_MAT_MAX_DEPTH; hop++) {
    if (cur_ref < 0) {
      if (!s4_root || !*s4_root)
        break;
      const char *rp = swat4_ue2_obj_package(cur_pkg, cur_ref);
      const char *on = swat4_ue2_obj_name(cur_pkg, cur_ref);
      if (!rp || !*rp || !on || !*on)
        break;
      char pkg_copy[64], obj_copy[64];
      snprintf(pkg_copy, sizeof pkg_copy, "%s", rp);
      snprintf(obj_copy, sizeof obj_copy, "%s", on);
      struct swat4_ue2_pkg next_pkg = {0};
      if (swat4_ue2_open_named(s4_root, pkg_copy, ".utx", &next_pkg) != 0)
        break;
      if (owns_pkg)
        swat4_ue2_close(&owned_pkg);
      snprintf(cur_pkg_name, sizeof cur_pkg_name, "%s", pkg_copy);
      owned_pkg = next_pkg;
      owns_pkg = 1;
      cur_pkg = &owned_pkg;
      if (swat4_ue2_find_export(cur_pkg, obj_copy, NULL, &cur) != 0)
        break;
    } else if ((size_t)(cur_ref - 1) < cur_pkg->nexports) {
      cur = (size_t)(cur_ref - 1);
    } else {
      break;
    }

    if (ue2_mat_stack_push(&visited, cur_pkg->buf, cur_pkg_name, cur) != 0)
      break;
    const char *cname = swat4_ue2_export_class(cur_pkg, cur);
    if (!cname)
      break;
    size_t pos = 0, end = 0;
    struct tex_props tp;
    memset(&tp, 0, sizeof tp);
    if (swat4_ue2_export_body(cur_pkg, cur, &pos, &end) != 0 ||
        swat4_ue2_walk_props(cur_pkg, &pos, end, tex_prop_cb, &tp) != 0)
      break;
    if (ascii_ieq(cname, "Texture")) {
      if (tp.usize >= 16 && tp.usize <= 4096 && tp.vsize >= 16 && tp.vsize <= 4096) {
        *out_w = (uint32_t)tp.usize;
        *out_h = (uint32_t)tp.vsize;
        rc = 0;
      }
      break;
    }
    if (ascii_ieq(cname, "ConstantColor")) {
      *out_w = 256u;
      *out_h = 256u;
      rc = 0;
      break;
    }
    cur_ref = tex_props_next_ref(&tp);
    if (cur_ref == 0)
      break;
  }

  if (owns_pkg)
    swat4_ue2_close(&owned_pkg);
  return rc;
}

int swat4_ue2_load_texture(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                           struct swat3_image *out)
{
  return swat4_ue2_load_texture_resolved(NULL, pkg, exp_idx, out, 0u);
}
