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

static size_t put_utf8(char *dst, size_t n, uint32_t c)
{
  if (c < 0x80u) {
    dst[n++] = (char)c;
  } else if (c < 0x800u) {
    dst[n++] = (char)(0xc0u | (c >> 6));
    dst[n++] = (char)(0x80u | (c & 0x3fu));
  } else if (c < 0x10000u) {
    dst[n++] = (char)(0xe0u | (c >> 12));
    dst[n++] = (char)(0x80u | ((c >> 6) & 0x3fu));
    dst[n++] = (char)(0x80u | (c & 0x3fu));
  } else {
    dst[n++] = (char)(0xf0u | (c >> 18));
    dst[n++] = (char)(0x80u | ((c >> 12) & 0x3fu));
    dst[n++] = (char)(0x80u | ((c >> 6) & 0x3fu));
    dst[n++] = (char)(0x80u | (c & 0x3fu));
  }
  return n;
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

struct swat4_ue2_export_key {
  uint32_t hash;
  uint32_t index;
};

static uint32_t export_name_hash(const char *name)
{
  uint32_t hash = 2166136261u;
  for (; *name; name++)
    hash = (hash ^ (unsigned char)ch_lo(*name)) * 16777619u;
  return hash;
}

static int compare_export_keys(const void *left, const void *right)
{
  const struct swat4_ue2_export_key *a = left, *b = right;
  if (a->hash != b->hash)
    return a->hash < b->hash ? -1 : 1;
  return (a->index > b->index) - (a->index < b->index);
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
  static const uint16_t cp1252[32] = {
    0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
    0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
    0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
    0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178
  };
  for (uint32_t i = 0; i < ncnt; i++) {
    int32_t sl = 0;
    if (swat4_ue2_read_compact_index(buf, len, &p, &sl) != 0 ||
        sl == 0 || sl > 4096 || sl < -4096)
      return -1;
    size_t units = (size_t)(sl > 0 ? sl : -sl);
    size_t bytes = units * (sl > 0 ? 1u : 2u);
    if (p > len || len - p < bytes + 4u)
      return -1;
    if (sl > 0) {
      /* UE2 FString length includes the trailing NUL terminator; reject missing or embedded NULs. */
      if (buf[p + (size_t)sl - 1u] != '\0' || memchr(buf + p, '\0', (size_t)sl - 1u) != NULL) return -1;
    }
    char *dst = malloc(units * 3u + 1u);
    if (!dst)
      return -1;
    size_t n = 0;
    int saw_nul = 0;
    for (size_t j = 0; j < units; j++) {
      uint32_t c = sl > 0 ? buf[p + j] : rd16(buf + p + j * 2u);
      if (c == 0) {
        if (sl < 0 && j + 1u != units) {
          free(dst);
          return -1;
        }
        saw_nul = 1;
        break;
      }
      if (sl > 0 && c >= 0x80u && c <= 0x9fu)
        c = cp1252[c - 0x80u];
      if (sl < 0 && c >= 0xd800u && c <= 0xdbffu) {
        if (j + 1u == units) {
          free(dst);
          return -1;
        }
        uint32_t low = rd16(buf + p + (j + 1u) * 2u);
        if (low < 0xdc00u || low > 0xdfffu) {
          free(dst);
          return -1;
        }
        c = 0x10000u + ((c - 0xd800u) << 10) + (low - 0xdc00u);
        j++;
      } else if (sl < 0 && c >= 0xdc00u && c <= 0xdfffu) {
        free(dst);
        return -1;
      }
      n = put_utf8(dst, n, c);
    }
    if (sl < 0 && !saw_nul) {
      free(dst);
      return -1;
    }
    dst[n] = '\0';
    out->names[i] = dst;
    p += bytes + 4u;
    out->nnames++;
  }

  p = ioff;
  for (uint32_t i = 0; i < icnt; i++) {
    struct swat4_ue2_import im;
    if (swat4_ue2_read_compact_index(buf, len, &p, &im.class_pkg) != 0 ||
        swat4_ue2_read_compact_index(buf, len, &p, &im.class_name) != 0 ||
        p > len || len - p < 4u)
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
  if (ecnt > 1u)
    out->export_index = malloc(ecnt * sizeof *out->export_index);
  if (out->export_index) {
    for (uint32_t i = 0; i < ecnt; i++) {
      const char *name = swat4_ue2_name(out, out->exports[i].object_name);
      out->export_index[i] = (struct swat4_ue2_export_key){
        name ? export_name_hash(name) : 0u, i
      };
    }
    qsort(out->export_index, ecnt, sizeof *out->export_index, compare_export_keys);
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
  free(pkg->export_index);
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
      if (cur == INT32_MIN)
        return NULL;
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

  const struct swat4_ue2_export_key *index = pkg->export_index;
  size_t first = 0;
  uint32_t hash = 0;
  if (index) {
    hash = export_name_hash(leaf);
    size_t end = pkg->nexports;
    while (first < end) {
      size_t mid = first + (end - first) / 2u;
      if (index[mid].hash < hash)
        first = mid + 1u;
      else
        end = mid;
    }
  }

  /* Entries with the same hash stay in export order. Verify each name. */
  for (size_t pos = first; pos < pkg->nexports; pos++) {
    if (index && index[pos].hash != hash)
      break;
    size_t i = index ? index[pos].index : pos;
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
  uint8_t combine_op;
  uint8_t alpha_op;
  uint8_t invert_mask;
  uint8_t modulate_2x;
  uint8_t modulate_4x;
  uint32_t const_col_rgba;
  int32_t usize;
  int32_t vsize;
  int32_t palette_ref;
  int32_t diffuse_ref;
  int32_t self_illum_ref;
  int32_t self_illum_mask_ref;
  int32_t opacity_ref;
  int32_t material_ref;
  int32_t material1_ref;
  int32_t material2_ref;
  int32_t mask_ref;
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

static void tex_prop_operation(const struct swat4_ue2_pkg *pkg,
                               const struct swat4_ue2_prop *p, uint8_t *op,
                               const char *const *names, size_t count)
{
  if (p->type == SWAT4_PROP_BYTE) {
    uint8_t val;
    if (swat4_ue2_prop_u8(p, &val) == 0 && val < count)
      *op = val;
    return;
  }
  if (p->type != SWAT4_PROP_NAME)
    return;
  int32_t ref;
  if (swat4_ue2_prop_compact_ref(p, &ref) != 0)
    return;
  const char *name = swat4_ue2_name(pkg, ref);
  if (!name)
    return;
  for (size_t i = 0; i < count; i++) {
    if (ascii_ieq(name, names[i])) {
      *op = (uint8_t)i;
      return;
    }
  }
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
  } else if (ascii_ieq(p->name, "CombineOperation")) {
    static const char *const names[] = {
      "CO_Use_Color_From_Material1", "CO_Use_Color_From_Material2",
      "CO_Multiply", "CO_Add", "CO_Subtract", "CO_AlphaBlend_With_Mask",
      "CO_Add_With_Mask_Modulation", "CO_Use_Color_From_Mask"
    };
    tex_prop_operation(pkg, p, &tp->combine_op, names, sizeof names / sizeof names[0]);
  } else if (ascii_ieq(p->name, "AlphaOperation")) {
    static const char *const names[] = {
      "AO_Use_Mask", "AO_Multiply", "AO_Add",
      "AO_Use_Alpha_From_Material1", "AO_Use_Alpha_From_Material2"
    };
    tex_prop_operation(pkg, p, &tp->alpha_op, names, sizeof names / sizeof names[0]);
  } else if (ascii_ieq(p->name, "InvertMask") && p->type == SWAT4_PROP_BOOL) {
    tp->invert_mask = p->bool_val;
  } else if (ascii_ieq(p->name, "Modulate2X") && p->type == SWAT4_PROP_BOOL) {
    tp->modulate_2x = p->bool_val;
  } else if (ascii_ieq(p->name, "Modulate4X") && p->type == SWAT4_PROP_BOOL) {
    tp->modulate_4x = p->bool_val;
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
  } else if (ascii_ieq(p->name, "Material1") && p->type == SWAT4_PROP_OBJECT) {
    if (!tp->material1_ref)
      swat4_ue2_prop_compact_ref(p, &tp->material1_ref);
    if (!tp->material_ref)
      swat4_ue2_prop_compact_ref(p, &tp->material_ref);
  } else if (ascii_ieq(p->name, "Material2") && p->type == SWAT4_PROP_OBJECT) {
    if (!tp->material2_ref)
      swat4_ue2_prop_compact_ref(p, &tp->material2_ref);
    if (!tp->material_ref)
      swat4_ue2_prop_compact_ref(p, &tp->material_ref);
  } else if (ascii_ieq(p->name, "Mask") && p->type == SWAT4_PROP_OBJECT && !tp->mask_ref) {
    swat4_ue2_prop_compact_ref(p, &tp->mask_ref);
  } else if ((ascii_ieq(p->name, "Material") ||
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
  if (tp->material1_ref) return tp->material1_ref;
  if (tp->material2_ref) return tp->material2_ref;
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

enum tex_alpha_mode {
  TEX_ALPHA_KEEP,
  TEX_ALPHA_OPAQUE,
  TEX_ALPHA_MASKED
};

struct tex_output {
  uint32_t dw, dh;
  unsigned sx, sy;
  uint32_t *px, *sums32;
  uint64_t *sums64;
};

static int tex_output_prepare(struct tex_output *dst, uint32_t w, uint32_t h,
                              unsigned max_dim, size_t max_pixels,
                              size_t *out_peak_pixels, int *out_budget_hit)
{
  uint32_t dw = w, dh = h;
  unsigned sx = 0u, sy = 0u;
  uint32_t *px = NULL;
  uint32_t *sums32 = NULL;
  uint64_t *sums64 = NULL;
  size_t peak_pixels = (size_t)w * h;
  if (max_dim > 0u) {
    while (dw > max_dim || dh > max_dim) {
      if (dw > 1u) {
        dw /= 2u;
        sx++;
      }
      if (dh > 1u) {
        dh /= 2u;
        sy++;
      }
    }
  }
  if (sx || sy) {
    const size_t dst_pixels = (size_t)dw * dh;
    const size_t pixels_per_sum = sx + sy <= 24u ? 4u : 8u;
    if (dst_pixels > max_pixels / pixels_per_sum) {
      if (out_budget_hit)
        *out_budget_hit = 1;
      return -1;
    }
    if (pixels_per_sum == 4u)
      sums32 = calloc(dst_pixels * 4u, sizeof *sums32);
    else
      sums64 = calloc(dst_pixels * 4u, sizeof *sums64);
    if (!sums32 && !sums64)
      return -1;
    peak_pixels = dst_pixels * pixels_per_sum;
  } else {
    if (peak_pixels > max_pixels) {
      if (out_budget_hit)
        *out_budget_hit = 1;
      return -1;
    }
    px = calloc(peak_pixels, sizeof *px);
    if (!px)
      return -1;
  }
  if (out_peak_pixels)
    *out_peak_pixels = peak_pixels;
  *dst = (struct tex_output){dw, dh, sx, sy, px, sums32, sums64};
  return 0;
}

static int tex_output_finish(const struct tex_output *dst, struct swat3_image *out)
{
  const uint32_t dw = dst->dw, dh = dst->dh;
  const size_t dst_pixels = (size_t)dw * dh;
  const uint32_t area = 1u << (dst->sx + dst->sy), half = area / 2u;
  uint32_t *px = dst->px, *sums32 = dst->sums32;
  uint64_t *sums64 = dst->sums64;
  void *sums = NULL;
  if (sums32) {
    for (size_t i = 0; i < dst_pixels; i++) {
      const uint32_t *ch = sums32 + i * 4u;
      sums32[i] = pack_rgba((ch[0] + half) / area, (ch[1] + half) / area,
                           (ch[2] + half) / area, (ch[3] + half) / area);
    }
    sums = sums32;
  } else if (sums64) {
    for (size_t i = 0; i < dst_pixels; i++) {
      const uint64_t *channels = sums64 + i * 4u;
      const uint32_t rgba = pack_rgba((channels[0] + half) / area,
                                      (channels[1] + half) / area,
                                      (channels[2] + half) / area,
                                      (channels[3] + half) / area);
      /* Compact the buffer without aliasing the remaining uint64_t sums. */
      memcpy((unsigned char *)sums64 + i * sizeof rgba, &rgba, sizeof rgba);
    }
    sums = sums64;
  }
  if (sums) {
    px = realloc(sums, dst_pixels * sizeof *px);
    if (!px) {
      free(sums);
      return -1;
    }
  }
  out->w = dw;
  out->h = dh;
  out->px = px;
  return 0;
}

static inline void tex_emit_pixel(const struct tex_output *dst, uint32_t w,
                                  uint32_t ox, uint32_t oy, uint32_t rgba,
                                  enum tex_alpha_mode alpha_mode)
{
  if (alpha_mode == TEX_ALPHA_OPAQUE)
    rgba |= 0xffu;
  else if (alpha_mode == TEX_ALPHA_MASKED)
    rgba = (rgba & 0xffffff00u) | ((rgba & 0xffu) >= 128u ? 255u : 0u);

  const uint32_t dw = dst->dw, dh = dst->dh;
  const unsigned sx = dst->sx, sy = dst->sy;
  if (dst->px) {
    dst->px[(size_t)oy * w + ox] = rgba;
  } else if (ox < (dw << sx) && oy < (dh << sy)) {
    const size_t base = ((size_t)(oy >> sy) * dw + (ox >> sx)) * 4u;
    for (unsigned c = 0; c < 4u; c++) {
      const uint32_t channel = (rgba >> (24u - 8u * c)) & 0xffu;
      if (dst->sums32)
        dst->sums32[base + c] += channel;
      else
        dst->sums64[base + c] += channel;
    }
  }
}

static int decode_tex_export(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                             struct swat3_image *out, int force_opaque, int force_masked,
                             int world_mode, int has_opacity,
                             unsigned max_dim, size_t max_pixels,
                             size_t *out_peak_pixels, int *out_budget_hit)
{
  if (out_peak_pixels)
    *out_peak_pixels = 0;
  if (out_budget_hit)
    *out_budget_hit = 0;
  size_t pos = 0, end = 0;
  if (swat4_ue2_export_body(pkg, exp_idx, &pos, &end) != 0)
    return -1;

  struct tex_props tp;
  memset(&tp, 0, sizeof tp);
  if (swat4_ue2_walk_props(pkg, &pos, end, tex_prop_cb, &tp) != 0)
    return -1;
  const int uses_alpha = tp.masked || tp.alpha_tex;
  const int opaque = !uses_alpha && (force_opaque || (world_mode && !force_masked && !has_opacity));
  const int masked = force_masked || (tp.masked && !tp.alpha_tex && !has_opacity);
  /* Resolve wrapper alpha per source pixel before either downsampling path. */
  const enum tex_alpha_mode alpha_mode = opaque ? TEX_ALPHA_OPAQUE :
                                         masked ? TEX_ALPHA_MASKED : TEX_ALPHA_KEEP;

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

  struct tex_output dst;
  if (tex_output_prepare(&dst, w, h, max_dim, max_pixels,
                         out_peak_pixels, out_budget_hit) != 0)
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
        tex_emit_pixel(&dst, w, (uint32_t)(i % w), (uint32_t)(i / w),
                       pal[data[i]], alpha_mode);
    }
  } else if (fmt == SWAT4_TEXF_L8) {
    if (msz < (size_t)w * h)
      rc = -1;
    else {
      for (size_t i = 0; i < (size_t)w * h; i++)
        tex_emit_pixel(&dst, w, (uint32_t)(i % w), (uint32_t)(i / w),
                       pack_rgba(data[i], data[i], data[i], 255u), alpha_mode);
    }
  } else if (fmt == SWAT4_TEXF_RGB8) {
    if (msz < (size_t)w * h * 3u)
      rc = -1;
    else {
      for (size_t i = 0; i < (size_t)w * h; i++)
        tex_emit_pixel(&dst, w, (uint32_t)(i % w), (uint32_t)(i / w),
                       pack_rgba(data[i * 3u + 2u], data[i * 3u + 1u], data[i * 3u], 255u), alpha_mode);
    }
  } else if (fmt == SWAT4_TEXF_RGBA8) {
    if (msz < (size_t)w * h * 4u)
      rc = -1;
    else {
      for (size_t i = 0; i < (size_t)w * h; i++)
        tex_emit_pixel(&dst, w, (uint32_t)(i % w), (uint32_t)(i / w),
                       pack_rgba(data[i * 4u + 2u], data[i * 4u + 1u],
                                 data[i * 4u], data[i * 4u + 3u]), alpha_mode);
    }
  } else if (fmt == SWAT4_TEXF_V8U8) {
    if (msz < (size_t)w * h * 2u)
      rc = -1;
    else {
      for (size_t i = 0; i < (size_t)w * h; i++) {
        uint8_t u = (uint8_t)((int)128 + (int8_t)data[i * 2u]);
        uint8_t v = (uint8_t)((int)128 + (int8_t)data[i * 2u + 1u]);
        tex_emit_pixel(&dst, w, (uint32_t)(i % w), (uint32_t)(i / w),
                       pack_rgba(u, v, 255u, 255u), alpha_mode);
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
                tex_emit_pixel(&dst, w, ox, oy,
                               pack_rgba(a16[pi], y16[pi], z, 255u), alpha_mode);
              } else {
                uint32_t ci = (lut >> (2u * pi)) & 3u;
                uint8_t a = calpha[ci];
                if (fmt == SWAT4_TEXF_DXT3)
                  a = (uint8_t)(((arow3 >> (4u * px_i)) & 0x0fu) * 17u);
                else if (fmt == SWAT4_TEXF_DXT5)
                  a = a16[pi];
                tex_emit_pixel(&dst, w, ox, oy,
                               pack_rgba(rgb[ci][0], rgb[ci][1], rgb[ci][2], a), alpha_mode);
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
    free(dst.px);
    free(dst.sums32);
    free(dst.sums64);
    return -1;
  }
  int finish_rc = tex_output_finish(&dst, out);
  if (finish_rc == 0 && alpha_mode == TEX_ALPHA_MASKED && (dst.sx || dst.sy) && out->px) {
    const size_t n = (size_t)out->w * out->h;
    for (size_t i = 0; i < n; i++)
      out->px[i] = (out->px[i] & 0xffffff00u) | (((out->px[i] & 0xffu) >= 128u) ? 255u : 0u);
  }
  return finish_rc;
}

static int downsample_box_2x(struct swat3_image *img)
{
  if (!img || !img->px || (img->w <= 1u && img->h <= 1u))
    return -1;
  unsigned nw = (img->w > 1u) ? (img->w / 2u) : 1u;
  unsigned nh = (img->h > 1u) ? (img->h / 2u) : 1u;
  /* Each output index is at or before the first source index it reads. */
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
      img->px[(size_t)y * nw + x] = (r << 24) | (g << 16) | (b << 8) | a;
    }
  }
  uint32_t *shrunk = realloc(img->px, (size_t)nw * nh * sizeof *shrunk);
  if (!shrunk)
    return -1;
  img->px = shrunk;
  img->w = nw;
  img->h = nh;
  return 0;
}

#define UE2_MAT_MAX_DEPTH 64u
#define UE2_MAT_MAX_VISITS 1024u
#define UE2_MAT_MEMO_MAX 64u
#define UE2_MAT_MEMO_PIXEL_CAP (16u * 1024u * 1024u)
#define UE2_MAT_LIVE_PIXEL_CAP (64u * 1024u * 1024u)

struct ue2_mat_visit {
  const uint8_t *root_buf;
  char pkg_name[64];
  size_t exp_idx;
};

struct ue2_mat_memo_entry {
  struct ue2_mat_visit key;
  unsigned max_dim;
  int world_mode;
  int rc;
  uint8_t subdepth;
  size_t fresh_visits;
  size_t peak_pixels;
  struct swat3_image img;
};

struct ue2_mat_memo_table {
  struct ue2_mat_memo_entry entries[UE2_MAT_MEMO_MAX];
  size_t count;
  size_t total_pixels;
};

struct ue2_mat_stack {
  struct ue2_mat_visit entries[UE2_MAT_MAX_DEPTH];
  size_t count;
  size_t visits;
  size_t cutoffs;
  size_t live_pixels;
  size_t peak_live_pixels;
  size_t max_depth;
  struct ue2_mat_memo_table *memo;
};

static void ue2_mat_note_peak(struct ue2_mat_stack *stack, size_t extra_px)
{
  const size_t peak = stack->live_pixels + extra_px;
  if (peak > stack->peak_live_pixels)
    stack->peak_live_pixels = peak;
}

static int ue2_mat_budget_reserve(struct ue2_mat_stack *stack, size_t pixels)
{
  if (!stack || pixels > UE2_MAT_LIVE_PIXEL_CAP - stack->live_pixels) {
    if (stack)
      stack->cutoffs++;
    return -1;
  }
  stack->live_pixels += pixels;
  ue2_mat_note_peak(stack, 0);
  return 0;
}

static void ue2_mat_budget_release(struct ue2_mat_stack *stack, size_t pixels)
{
  stack->live_pixels -= pixels <= stack->live_pixels ? pixels : stack->live_pixels;
}

static int ue2_mat_visit_eq(const struct ue2_mat_visit *e,
                            const uint8_t *root_buf, const char *pkg_name,
                            size_t exp_idx)
{
  return e->exp_idx == exp_idx &&
         ((pkg_name && *pkg_name) ? (e->pkg_name[0] && ascii_ieq(pkg_name, e->pkg_name))
                                  : (!e->pkg_name[0] && e->root_buf == root_buf));
}

static int ue2_mat_stack_contains(const struct ue2_mat_stack *stack,
                                  const uint8_t *root_buf, const char *pkg_name,
                                  size_t exp_idx)
{
  for (size_t i = 0; i < stack->count; i++) {
    if (ue2_mat_visit_eq(&stack->entries[i], root_buf, pkg_name, exp_idx))
      return 1;
  }
  return 0;
}

static int ue2_mat_stack_push(struct ue2_mat_stack *stack,
                              const uint8_t *root_buf,
                              const char *pkg_name,
                              size_t exp_idx)
{
  if (!stack || stack->count >= UE2_MAT_MAX_DEPTH ||
      stack->visits >= UE2_MAT_MAX_VISITS)
    return -1;
  if (ue2_mat_stack_contains(stack, root_buf, pkg_name, exp_idx))
    return -1;
  struct ue2_mat_visit *dst = &stack->entries[stack->count++];
  if (stack->count > stack->max_depth)
    stack->max_depth = stack->count;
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

static int clone_swat3_image(const struct swat3_image *src, struct swat3_image *dst)
{
  const size_t pixels = image_pixel_count(src);
  if (!pixels)
    return -1;
  uint32_t *px = malloc(pixels * sizeof *px);
  if (!px)
    return -1;
  memcpy(px, src->px, pixels * sizeof *px);
  *dst = *src;
  dst->px = px;
  return 0;
}

static const struct ue2_mat_memo_entry *ue2_mat_memo_find(
    const struct ue2_mat_memo_table *memo, const uint8_t *root_buf,
    const char *pkg_name, size_t exp_idx, unsigned max_dim, int world_mode)
{
  for (size_t i = 0; i < memo->count; i++) {
    const struct ue2_mat_memo_entry *entry = &memo->entries[i];
    if (entry->max_dim == max_dim && entry->world_mode == world_mode &&
        ue2_mat_visit_eq(&entry->key, root_buf, pkg_name, exp_idx))
      return entry;
  }
  return NULL;
}

static void ue2_mat_memo_store(struct ue2_mat_memo_table *memo,
                               const uint8_t *root_buf, const char *pkg_name,
                               size_t exp_idx, unsigned max_dim, int world_mode,
                               uint8_t subdepth, size_t fresh_visits, size_t peak_pixels,
                               int rc, const struct swat3_image *img)
{
  if (memo->count >= UE2_MAT_MEMO_MAX)
    return;
  struct ue2_mat_memo_entry *entry = &memo->entries[memo->count];
  if (rc == 0) {
    const size_t pixels = image_pixel_count(img);
    if (pixels > UE2_MAT_MEMO_PIXEL_CAP - memo->total_pixels ||
        clone_swat3_image(img, &entry->img) != 0)
      return;
    memo->total_pixels += pixels;
  }
  entry->key.root_buf = root_buf;
  snprintf(entry->key.pkg_name, sizeof entry->key.pkg_name, "%s", pkg_name ? pkg_name : "");
  entry->key.exp_idx = exp_idx;
  entry->max_dim = max_dim;
  entry->world_mode = world_mode;
  entry->subdepth = subdepth;
  entry->fresh_visits = fresh_visits;
  entry->peak_pixels = peak_pixels;
  entry->rc = rc;
  memo->count++;
}

static void ue2_mat_memo_free(struct ue2_mat_memo_table *memo)
{
  if (memo) {
    for (size_t i = 0; i < memo->count; i++)
      free(memo->entries[i].img.px);
  }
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

static void combiner_needs(const struct tex_props *tp,
                           int *need_m1, int *need_m2, int *need_mask)
{
  int want_mask = (tp->combine_op == 5u || tp->combine_op == 6u ||
                   tp->combine_op == 7u || tp->alpha_op == 0u);
  int want_m1 = (tp->combine_op == 0u || tp->combine_op == 2u ||
                 tp->combine_op == 3u || tp->combine_op == 4u ||
                 tp->combine_op == 5u || tp->combine_op == 6u ||
                 (tp->combine_op == 1u && tp->material2_ref == 0) ||
                 (tp->combine_op == 7u && tp->mask_ref == 0) ||
                 tp->alpha_op == 1u || tp->alpha_op == 2u || tp->alpha_op == 3u ||
                 (tp->alpha_op == 4u && tp->material2_ref == 0) ||
                 (want_mask && tp->mask_ref == 0));
  int want_m2 = (tp->combine_op == 1u || tp->combine_op == 2u ||
                 tp->combine_op == 3u || tp->combine_op == 4u ||
                 tp->combine_op == 5u || tp->combine_op == 6u ||
                 tp->alpha_op == 1u || tp->alpha_op == 2u || tp->alpha_op == 4u ||
                 (want_m1 && tp->material1_ref == 0));
  *need_m1 = want_m1;
  *need_m2 = want_m2;
  *need_mask = want_mask;
}

static int apply_combiner(const struct tex_props *tp,
                          const struct swat3_image *m1,
                          const struct swat3_image *m2,
                          const struct swat3_image *mask,
                          struct swat3_image *out, size_t max_out_pixels,
                          unsigned max_dim, enum tex_alpha_mode alpha_mode,
                          size_t *out_peak_pixels, int *out_budget_hit)
{
  if (out_budget_hit)
    *out_budget_hit = 0;
  const int have_m1 = image_pixel_count(m1) != 0;
  const int have_m2 = image_pixel_count(m2) != 0;
  const int have_mask = image_pixel_count(mask) != 0;
  if (tp->combine_op > 7u || tp->alpha_op > 4u)
    return -1;
  if (!(have_m1 || have_m2 || have_mask))
    return -1;

  unsigned out_w = have_m1 ? m1->w : 0u;
  unsigned out_h = have_m1 ? m1->h : 0u;
  if (have_m2) {
    if (m2->w > out_w) out_w = m2->w;
    if (m2->h > out_h) out_h = m2->h;
  }
  if (have_mask) {
    if (mask->w > out_w) out_w = mask->w;
    if (mask->h > out_h) out_h = mask->h;
  }
  if (out_w == 0u || out_h == 0u || out_w > 8192u || out_h > 8192u ||
      out_w > SIZE_MAX / sizeof(uint32_t) / out_h)
    return -1;
  struct tex_output dst;
  if (tex_output_prepare(&dst, out_w, out_h, max_dim, max_out_pixels,
                         out_peak_pixels, out_budget_hit) != 0)
    return -1;

  const int mask_alpha = have_mask && layer_mask_has_alpha(mask);
  const uint32_t scale = tp->modulate_4x ? 4u : (tp->modulate_2x ? 2u : 1u);
  for (unsigned y = 0; y < out_h; y++) {
    for (unsigned x = 0; x < out_w; x++) {
      uint32_t px1 = have_m1 ? sample_material_pixel(m1, x, y, out_w, out_h) : 0u;
      uint32_t px2 = have_m2 ? sample_material_pixel(m2, x, y, out_w, out_h) : 0u;
      uint32_t pm = have_mask ? sample_material_pixel(mask, x, y, out_w, out_h) : 0xffffffffu;
      uint32_t mw = have_mask
                  ? sample_mask_weight(mask, x, y, out_w, out_h, mask_alpha)
                  : (have_m1 ? (px1 & 0xffu) : (have_m2 ? (px2 & 0xffu) : 255u));
      if (tp->invert_mask)
        mw = 255u - mw;

      uint32_t rgb = 0;
      for (unsigned shift = 8u; shift < 32u; shift += 8u) {
        uint32_t c1 = (px1 >> shift) & 0xffu;
        uint32_t c2 = (px2 >> shift) & 0xffu;
        uint32_t cm = (pm >> shift) & 0xffu;
        uint32_t c;
        switch (tp->combine_op) {
        case 1: /* CO_Use_Color_From_Material2 */
          c = have_m2 ? c2 : c1;
          break;
        case 2: /* CO_Multiply */
          c = have_m1 && have_m2 ? (c1 * c2 * scale + 127u) / 255u
                                : (have_m1 ? c1 : c2) * scale;
          break;
        case 3: /* CO_Add */
          c = c1 + c2;
          break;
        case 4: /* CO_Subtract */
          c = c1 > c2 ? c1 - c2 : 0u;
          break;
        case 5: /* CO_AlphaBlend_With_Mask */
          c = (c1 * (255u - mw) + c2 * mw + 127u) / 255u;
          break;
        case 6: /* CO_Add_With_Mask_Modulation */
          c = c1 + (c2 * mw + 127u) / 255u;
          break;
        case 7: /* CO_Use_Color_From_Mask */
          c = have_mask ? cm : (have_m1 ? c1 : c2);
          break;
        case 0: /* CO_Use_Color_From_Material1 */
        default:
          c = have_m1 ? c1 : c2;
          break;
        }
        rgb |= (c > 255u ? 255u : c) << shift;
      }

      uint32_t a1 = px1 & 0xffu, a2 = px2 & 0xffu;
      uint32_t a;
      switch (tp->alpha_op) {
      case 1: /* AO_Multiply */
        a = ((have_m1 ? a1 : 255u) * (have_m2 ? a2 : 255u) + 127u) / 255u;
        break;
      case 2: /* AO_Add */
        a = a1 + a2;
        if (a > 255u) a = 255u;
        break;
      case 3: /* AO_Use_Alpha_From_Material1 */
        a = have_m1 ? a1 : a2;
        break;
      case 4: /* AO_Use_Alpha_From_Material2 */
        a = have_m2 ? a2 : a1;
        break;
      case 0: /* AO_Use_Mask */
      default:
        a = mw;
        break;
      }
      tex_emit_pixel(&dst, out_w, x, y, rgb | a, alpha_mode);
    }
  }
  return tex_output_finish(&dst, out);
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

  if (visited->count >= UE2_MAT_MAX_DEPTH || visited->visits >= UE2_MAT_MAX_VISITS ||
      ue2_mat_stack_contains(visited, pkg->buf, pkg_name, exp_idx)) {
    visited->cutoffs++;
    return -1;
  }
  if (visited->memo) {
    const struct ue2_mat_memo_entry *entry =
        ue2_mat_memo_find(visited->memo, pkg->buf, pkg_name, exp_idx, max_dim, world_mode);
    if (entry) {
      const size_t depth = visited->count + entry->subdepth;
      const size_t img_px = image_pixel_count(&entry->img);
      const size_t need_peak = entry->rc == 0 && img_px > entry->peak_pixels
                               ? img_px : entry->peak_pixels;
      if (depth <= UE2_MAT_MAX_DEPTH &&
          entry->fresh_visits <= UE2_MAT_MAX_VISITS - visited->visits &&
          need_peak <= UE2_MAT_LIVE_PIXEL_CAP - visited->live_pixels) {
        visited->visits++;
        if (depth > visited->max_depth)
          visited->max_depth = depth;
        ue2_mat_note_peak(visited, need_peak);
        return entry->rc == 0 ? clone_swat3_image(&entry->img, out) : -1;
      }
    }
  }

  const size_t saved_count = visited->count;
  const size_t saved_cutoffs = visited->cutoffs;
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
  int alpha_applied = 0;

  const size_t saved_max_depth = visited->max_depth;
  const size_t saved_visits = visited->visits;
  const size_t saved_peak_live = visited->peak_live_pixels;
  visited->max_depth = visited->count;
  visited->peak_live_pixels = visited->live_pixels;
  for (;;) {
    if (ue2_mat_stack_push(visited, cur_pkg->buf, cur_pkg_name, cur) != 0) {
      visited->cutoffs++;
      break;
    }
    const char *cname = swat4_ue2_export_class(cur_pkg, cur);
    if (!cname)
      break;
    if (ascii_ieq(cname, "Texture")) {
      if (visited->live_pixels >= UE2_MAT_LIVE_PIXEL_CAP) {
        visited->cutoffs++;
        break;
      }
      int budget_hit = 0;
      size_t peak_px = 0;
      rc = decode_tex_export(cur_pkg, cur, out, force_opaque, force_masked,
                             world_mode, has_opacity, max_dim,
                             UE2_MAT_LIVE_PIXEL_CAP - visited->live_pixels,
                             &peak_px, &budget_hit);
      alpha_applied = rc == 0;
      ue2_mat_note_peak(visited, peak_px);
      if (budget_hit)
        visited->cutoffs++;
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
      if (16u > UE2_MAT_LIVE_PIXEL_CAP - visited->live_pixels) {
        visited->cutoffs++;
        break;
      }
      uint32_t col = tp.has_const_col ? tp.const_col_rgba : 0xffffffffu;
      if (force_opaque || (world_mode && !has_opacity && !force_masked)) col |= 0xffu;
      uint32_t *px = malloc(16u * sizeof *px);
      if (px) {
        ue2_mat_note_peak(visited, 16u);
        for (int k = 0; k < 16; k++) px[k] = col;
        out->w = 4u; out->h = 4u; out->px = px;
        rc = 0;
      }
      break;
    }
    int32_t next = tex_props_next_ref(&tp);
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
          const size_t diff_px = image_pixel_count(&diff);
          if (ue2_mat_budget_reserve(visited, diff_px) != 0) {
            free(diff.px);
            break;
          }
          struct swat3_image op = {0}, illum = {0}, illum_mask = {0};
          size_t illum_px = 0;
          if (separate_opacity &&
              resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.opacity_ref,
                                       &op, max_dim, 0, visited) == 0)
            apply_opacity_mask(&diff, &op);
          free(op.px);
          if (tp.self_illum_ref &&
              resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.self_illum_ref,
                                       &illum, max_dim, 0, visited) == 0 &&
              tp.self_illum_mask_ref) {
            illum_px = image_pixel_count(&illum);
            if (ue2_mat_budget_reserve(visited, illum_px) != 0) {
              free(illum.px);
              free(diff.px);
              ue2_mat_budget_release(visited, diff_px);
              break;
            }
            (void)resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name,
                                           tp.self_illum_mask_ref, &illum_mask, max_dim, 0, visited);
          }
          if (!tp.self_illum_mask_ref || image_pixel_count(&illum_mask))
            apply_self_illumination(&diff, &illum, &illum_mask);
          free(illum.px);
          free(illum_mask.px);
          ue2_mat_budget_release(visited, illum_px);
          *out = diff;
          ue2_mat_budget_release(visited, diff_px);
          rc = 0;
          /* Post-loop applies force_opaque/force_masked and max_dim downsampling. */
          break;
        }
        free(diff.px);
        if (tex_props_next_ref(&tp) == tp.diffuse_ref)
          break;
      }
      if (tex_props_next_ref(&tp) == 0) {
        if (256u > UE2_MAT_LIVE_PIXEL_CAP - visited->live_pixels) {
          visited->cutoffs++;
          break;
        }
        uint32_t *px = malloc(256u * sizeof *px);
        if (px) {
          ue2_mat_note_peak(visited, 256u);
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
    } else if (ascii_ieq(cname, "Combiner")) {
      struct swat3_image m1 = {0}, m2 = {0}, mask_img = {0};
      const struct swat3_image *m2_ptr = &m2, *mask_ptr = NULL;
      size_t m1_px = 0, m2_px = 0, mask_px = 0;
      int child_fail = 0;
      int m1_ok = 0, m2_ok = 0;
      int need_m1, need_m2, need_mask;
      combiner_needs(&tp, &need_m1, &need_m2, &need_mask);
      if (need_m1 && tp.material1_ref) {
        if (resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.material1_ref,
                                     &m1, 0u, 0, visited) == 0) {
          m1_px = image_pixel_count(&m1);
          m1_ok = m1_px != 0 && ue2_mat_budget_reserve(visited, m1_px) == 0;
          if (!m1_ok) {
            free(m1.px);
            m1.px = NULL;
            m1_px = 0;
          }
        }
        child_fail = !m1_ok;
      }
      if (need_m2 && tp.material2_ref) {
        if (tp.material2_ref == tp.material1_ref && m1_ok) {
          m2_ptr = &m1;
          m2_ok = 1;
        } else if (resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.material2_ref,
                                            &m2, 0u, 0, visited) == 0) {
          m2_px = image_pixel_count(&m2);
          m2_ok = m2_px != 0 && ue2_mat_budget_reserve(visited, m2_px) == 0;
          if (!m2_ok) {
            free(m2.px);
            m2.px = NULL;
            m2_px = 0;
          }
        }
        child_fail |= !m2_ok;
      }
      if (!child_fail && need_mask && tp.mask_ref) {
        if (tp.mask_ref == tp.material1_ref && image_pixel_count(&m1)) {
          mask_ptr = &m1;
        } else if (tp.mask_ref == tp.material2_ref && image_pixel_count(m2_ptr)) {
          mask_ptr = m2_ptr;
        } else {
          child_fail = 1;
          if (resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.mask_ref,
                                       &mask_img, 0u, 0, visited) == 0) {
            mask_px = image_pixel_count(&mask_img);
            if (mask_px != 0 && ue2_mat_budget_reserve(visited, mask_px) == 0) {
              mask_ptr = &mask_img;
              child_fail = 0;
            } else {
              free(mask_img.px);
              mask_img.px = NULL;
              mask_px = 0;
            }
          }
        }
      }
      int budget_hit = 0;
      size_t combine_peak = 0;
      const enum tex_alpha_mode comb_alpha_mode = force_opaque ? TEX_ALPHA_OPAQUE :
          force_masked ? TEX_ALPHA_MASKED : TEX_ALPHA_KEEP;
      const int combined = child_fail ? -1 :
          apply_combiner(&tp, &m1, m2_ptr, mask_ptr, out,
                         UE2_MAT_LIVE_PIXEL_CAP - visited->live_pixels,
                         max_dim, comb_alpha_mode, &combine_peak, &budget_hit);
      if (budget_hit)
        visited->cutoffs++;
      if (child_fail || combined != 0) {
        const int fb_world = (force_opaque || world_mode) && !force_masked && !has_opacity;
        const int m1_failed = need_m1 && tp.material1_ref && !m1_ok;
        const int m2_failed = need_m2 && tp.material2_ref && !m2_ok;
        free(mask_img.px);
        mask_img.px = NULL;
        ue2_mat_budget_release(visited, mask_px);
        mask_px = 0;
        if (tp.fallback_ref || fb_world || max_dim != 0u ||
            (tp.material1_ref && !need_m1 && m2_ok)) {
          free(m1.px);
          m1.px = NULL;
          free(m2.px);
          m2.px = NULL;
          ue2_mat_budget_release(visited, m1_px + m2_px);
          m1_px = m2_px = 0;
          m1_ok = m2_ok = 0;
        }
        rc = -1;
        if (tp.fallback_ref &&
            resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.fallback_ref,
                                     out, max_dim, fb_world, visited) == 0) {
          rc = 0;
          force_opaque = 0;
          has_opacity = 1;
        } else if (m1_ok && image_pixel_count(&m1)) {
          *out = m1;
          m1.px = NULL;
          rc = 0;
        } else if (tp.material1_ref && !m1_failed &&
                   resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.material1_ref,
                                            out, max_dim, fb_world, visited) == 0) {
          rc = 0;
          force_opaque = 0;
          has_opacity = 1;
        } else if (m2_ok && image_pixel_count(&m2)) {
          *out = m2;
          m2.px = NULL;
          rc = 0;
        } else if (tp.material2_ref && !m2_failed &&
                   resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.material2_ref,
                                            out, max_dim, fb_world, visited) == 0) {
          rc = 0;
          force_opaque = 0;
          has_opacity = 1;
        } else if (tp.material_ref && tp.material_ref != tp.fallback_ref &&
                   tp.material_ref != tp.material1_ref && tp.material_ref != tp.material2_ref &&
                   resolve_and_load_ref_dfs(s4_root, cur_pkg, cur_pkg_name, tp.material_ref,
                                            out, max_dim, fb_world, visited) == 0) {
          rc = 0;
          force_opaque = 0;
          has_opacity = 1;
        }
      } else {
        ue2_mat_note_peak(visited, combine_peak);
        if (!force_opaque && !force_masked && layer_mask_has_alpha(out))
          has_opacity = 1;
        force_opaque = 0;
        force_masked = 0;
        alpha_applied = 1;
        rc = 0;
      }
      free(m1.px);
      free(m2.px);
      free(mask_img.px);
      ue2_mat_budget_release(visited, m1_px + m2_px + mask_px);
      break;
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

  if (world_mode && !force_masked && !has_opacity)
    force_opaque = 1;

  if (rc == 0 && max_dim > 0u) {
    while (out->w > max_dim || out->h > max_dim) {
      if (downsample_box_2x(out) != 0) {
        free(out->px);
        memset(out, 0, sizeof *out);
        rc = -1;
        break;
      }
    }
  }
  if (rc == 0 && out->px && out->w && out->h) {
    const size_t n = (size_t)out->w * out->h;
    if (!alpha_applied && force_opaque) {
      for (size_t i = 0; i < n; i++)
        out->px[i] |= 0xffu;
    } else if (force_masked) {
      /* Re-binarize even if alpha_applied, because downsample_box_2x averages alpha. */
      for (size_t i = 0; i < n; i++) {
        uint32_t a = ((out->px[i] & 0xffu) >= 128u) ? 255u : 0u;
        out->px[i] = (out->px[i] & 0xffffff00u) | a;
      }
    }
  }
  visited->count = saved_count;
  const size_t subdepth = visited->max_depth > saved_count ? visited->max_depth - saved_count : 1u;
  if (saved_max_depth > visited->max_depth)
    visited->max_depth = saved_max_depth;
  const size_t fresh_visits = visited->visits > saved_visits ? visited->visits - saved_visits : 1u;
  const size_t subpeak = visited->peak_live_pixels > visited->live_pixels
                         ? visited->peak_live_pixels - visited->live_pixels : 0u;
  if (saved_peak_live > visited->peak_live_pixels)
    visited->peak_live_pixels = saved_peak_live;
  /* Memoize finalized child images only. The caller takes the root image and frees the memo. */
  if (saved_count != 0 && visited->memo && visited->cutoffs == saved_cutoffs)
    ue2_mat_memo_store(visited->memo, pkg->buf, pkg_name, exp_idx, max_dim, world_mode,
                       (uint8_t)(subdepth > UINT8_MAX ? UINT8_MAX : subdepth),
                       fresh_visits, subpeak, rc, out);
  return rc;
}

int swat4_ue2_load_texture_resolved(const char *s4_root,
                                    const struct swat4_ue2_pkg *pkg,
                                    size_t exp_idx,
                                    struct swat3_image *out,
                                    unsigned max_dim)
{
  struct ue2_mat_memo_table *memo = calloc(1, sizeof *memo);
  struct ue2_mat_stack visited = {.memo = memo};
  const int rc = load_texture_resolved_dfs(s4_root, pkg, exp_idx, out, max_dim, 0, "", &visited);
  ue2_mat_memo_free(memo);
  free(memo);
  return rc;
}

int swat4_ue2_load_texture_world(const char *s4_root,
                                 const struct swat4_ue2_pkg *pkg,
                                 size_t exp_idx,
                                 struct swat3_image *out,
                                 unsigned max_dim)
{
  struct ue2_mat_memo_table *memo = calloc(1, sizeof *memo);
  struct ue2_mat_stack visited = {.memo = memo};
  const int rc = load_texture_resolved_dfs(s4_root, pkg, exp_idx, out, max_dim, 1, "", &visited);
  ue2_mat_memo_free(memo);
  free(memo);
  return rc;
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
