/* SPDX-License-Identifier: GPL-3.0-or-later */
/* vfs: clean-room PKZIP (.res/.zip) + loose directory VFS with built-in
 * RFC 1951 raw Deflate (zero external deps for VIM1S musl/SDL2 builds). */
#define _POSIX_C_SOURCE 200809L
#include "vfs/vfs.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "core/log.h"

const char *swat3_vfs_component(void)
{
  return "vfs";
}

static uint16_t rd16(const uint8_t *p)
{
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static char lo(char c)
{
  return (c >= 65 && c <= 90) ? (char)(c + 32) : c;
}

static void norm_path(char *dst, size_t cap, const char *src, size_t slen)
{
  size_t j = 0;
  size_t i = 0;
  while (i < slen && (src[i] == 47 || src[i] == 92))
    i++;
  for (; i < slen && j + 1 < cap; i++) {
    char c = src[i];
    if (c == 92)
      c = 47;
    if (c == 47 && j > 0 && dst[j - 1] == 47)
      continue;
    dst[j++] = lo(c);
  }
  while (j > 0 && dst[j - 1] == 47)
    j--;
  dst[j] = 0;
}

static const char *base_part(const char *norm)
{
  const char *s = strrchr(norm, 47);
  return s ? s + 1 : norm;
}

/* ---- Pure C11 RFC 1951 Inflate (stored + fixed + dynamic Huffman) ------- */

struct bitbuf {
  const uint8_t *src;
  size_t len, pos;
  uint32_t bits;
  int nbits;
};

static int bb_fill(struct bitbuf *b, int need)
{
  while (b->nbits < need) {
    if (b->pos >= b->len)
      return -1;
    b->bits |= (uint32_t)b->src[b->pos++] << b->nbits;
    b->nbits += 8;
  }
  return 0;
}

static int bb_read(struct bitbuf *b, int n, uint32_t *out)
{
  if (n == 0) {
    *out = 0;
    return 0;
  }
  if (bb_fill(b, n) != 0)
    return -1;
  *out = b->bits & ((1u << n) - 1u);
  b->bits >>= n;
  b->nbits -= n;
  return 0;
}

enum { HUFF_PREFIX_BITS = 9, HUFF_PREFIX_SIZE = 1 << HUFF_PREFIX_BITS };

struct huff {
  uint16_t counts[16];
  uint16_t symbols[288];
  uint16_t prefix[HUFF_PREFIX_SIZE]; /* Symbol above four low bits of length. */
};

static int huff_build(struct huff *h, const uint8_t *lens, int nsym)
{
  uint16_t offs[16];
  memset(h->counts, 0, sizeof h->counts);
  memset(h->prefix, 0, sizeof h->prefix);
  for (int i = 0; i < nsym; i++) {
    if (lens[i] > 15)
      return -1;
    h->counts[lens[i]]++;
  }
  if (h->counts[0] == (uint16_t)nsym) {
    memset(h->symbols, 0, sizeof h->symbols);
    return 0;
  }
  int left = 1;
  for (int l = 1; l <= 15; l++) {
    left <<= 1;
    left -= h->counts[l];
    if (left < 0)
      return -1;
  }
  offs[1] = 0;
  for (int l = 1; l < 15; l++)
    offs[l + 1] = (uint16_t)(offs[l] + h->counts[l]);
  for (int i = 0; i < nsym; i++) {
    if (lens[i] != 0)
      h->symbols[offs[lens[i]]++] = (uint16_t)i;
  }

  /* DEFLATE assigns canonical codes most significant bit first. The
   * bit buffer puts the first input bit at the low end of the prefix. */
  unsigned first = 0, symbol = 0;
  for (unsigned length = 1; length <= HUFF_PREFIX_BITS; length++) {
    const unsigned count = h->counts[length];
    for (unsigned index = 0; index < count; index++) {
      unsigned code = first + index, reversed = 0;
      for (unsigned bit = 0; bit < length; bit++) {
        reversed = (reversed << 1) | (code & 1u);
        code >>= 1;
      }
      const uint16_t entry = (uint16_t)((h->symbols[symbol + index] << 4) | length);
      const unsigned stride = 1u << length;
      for (unsigned prefix = reversed; prefix < HUFF_PREFIX_SIZE; prefix += stride)
        h->prefix[prefix] = entry;
    }
    symbol += count;
    first = (first + count) << 1;
  }
  return 0;
}

static int huff_decode_bits(struct bitbuf *b, const struct huff *h)
{
  int code = 0, first = 0, index = 0;
  for (int l = 1; l <= 15; l++) {
    uint32_t bit;
    if (bb_read(b, 1, &bit) != 0)
      return -1;
    code |= (int)bit;
    int count = h->counts[l];
    if (code - count < first)
      return h->symbols[index + (code - first)];
    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }
  return -1;
}

static int huff_decode(struct bitbuf *b, const struct huff *h)
{
  /* At end of input a short code may still fit in the buffered bits. */
  (void)bb_fill(b, HUFF_PREFIX_BITS);
  const uint16_t entry = h->prefix[b->bits & (HUFF_PREFIX_SIZE - 1u)];
  const int length = entry & 15u;
  if (length && length <= b->nbits) {
    b->bits >>= length;
    b->nbits -= length;
    return entry >> 4;
  }
  return huff_decode_bits(b, h);
}

int swat3_vfs_inflate(const uint8_t *src, size_t src_len,
                      uint8_t *dst, size_t dst_cap, size_t *out_len)
{
  static const uint16_t lbase[29] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
    35,43,51,59,67,83,99,115,131,163,195,227,258
  };
  static const uint8_t lextra[29] = {
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
    3,3,3,3,4,4,4,4,5,5,5,5,0
  };
  static const uint16_t dbase[30] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
    257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
  };
  static const uint8_t dextra[30] = {
    0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
    7,7,8,8,9,9,10,10,11,11,12,12,13,13
  };
  static const uint8_t clorder[19] = {
    16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
  };

  struct bitbuf b = { src, src_len, 0, 0, 0 };
  size_t dp = 0;
  uint32_t bfinal = 0;

  do {
    uint32_t btype;
    if (bb_read(&b, 1, &bfinal) != 0 || bb_read(&b, 2, &btype) != 0)
      return -1;
    if (btype == 0) {
      /* Drop the partial byte and put back whole prefetched bytes. */
      b.pos -= (unsigned)b.nbits / 8u;
      b.bits = 0;
      b.nbits = 0;
      if (b.pos + 4 > b.len)
        return -1;
      uint16_t len = rd16(b.src + b.pos);
      uint16_t nlen = rd16(b.src + b.pos + 2);
      b.pos += 4;
      if (((uint32_t)len + (uint32_t)nlen != 0xffffu) || b.pos + len > b.len || dp + len > dst_cap)
        return -1;
      memcpy(dst + dp, b.src + b.pos, len);
      b.pos += len;
      dp += len;
    } else if (btype == 1 || btype == 2) {
      struct huff hl, hd;
      uint8_t lengths[320];
      if (btype == 1) {
        for (int i = 0; i < 144; i++) lengths[i] = 8;
        for (int i = 144; i < 256; i++) lengths[i] = 9;
        for (int i = 256; i < 280; i++) lengths[i] = 7;
        for (int i = 280; i < 288; i++) lengths[i] = 8;
        if (huff_build(&hl, lengths, 288) != 0)
          return -1;
        for (int i = 0; i < 30; i++) lengths[i] = 5;
        if (huff_build(&hd, lengths, 30) != 0)
          return -1;
      } else {
        uint32_t hlit, hdist, hclen;
        if (bb_read(&b, 5, &hlit) != 0 || bb_read(&b, 5, &hdist) != 0 ||
            bb_read(&b, 4, &hclen) != 0)
          return -1;
        hlit += 257;
        hdist += 1;
        hclen += 4;
        if (hlit > 286 || hdist > 30)
          return -1;
        uint8_t clens[19];
        memset(clens, 0, sizeof clens);
        for (uint32_t i = 0; i < hclen; i++) {
          uint32_t v;
          if (bb_read(&b, 3, &v) != 0)
            return -1;
          clens[clorder[i]] = (uint8_t)v;
        }
        struct huff hc;
        if (huff_build(&hc, clens, 19) != 0)
          return -1;
        uint32_t total = hlit + hdist, idx = 0;
        while (idx < total) {
          int sym = huff_decode(&b, &hc);
          if (sym < 0)
            return -1;
          if (sym < 16) {
            lengths[idx++] = (uint8_t)sym;
          } else {
            uint32_t rep = 0;
            uint8_t val = 0;
            if (sym == 16) {
              if (idx == 0 || bb_read(&b, 2, &rep) != 0)
                return -1;
              rep += 3;
              val = lengths[idx - 1];
            } else if (sym == 17) {
              if (bb_read(&b, 3, &rep) != 0)
                return -1;
              rep += 3;
            } else {
              if (bb_read(&b, 7, &rep) != 0)
                return -1;
              rep += 11;
            }
            if (idx + rep > total)
              return -1;
            while (rep--)
              lengths[idx++] = val;
          }
        }
        if (huff_build(&hl, lengths, (int)hlit) != 0 ||
            huff_build(&hd, lengths + hlit, (int)hdist) != 0)
          return -1;
      }
      for (;;) {
        int sym = huff_decode(&b, &hl);
        if (sym < 0)
          return -1;
        if (sym < 256) {
          if (dp >= dst_cap)
            return -1;
          dst[dp++] = (uint8_t)sym;
        } else if (sym == 256) {
          break;
        } else {
          sym -= 257;
          if (sym >= 29)
            return -1;
          uint32_t eb;
          if (bb_read(&b, lextra[sym], &eb) != 0)
            return -1;
          size_t mlen = (size_t)lbase[sym] + eb;
          int dsym = huff_decode(&b, &hd);
          if (dsym < 0 || dsym >= 30 || bb_read(&b, dextra[dsym], &eb) != 0)
            return -1;
          size_t dist = (size_t)dbase[dsym] + eb;
          if (dist > dp || dp + mlen > dst_cap)
            return -1;
          for (size_t k = 0; k < mlen; k++) {
            dst[dp] = dst[dp - dist];
            dp++;
          }
        }
      }
    } else {
      return -1;
    }
  } while (!bfinal);

  *out_len = dp;
  return 0;
}

/* ---- VFS mounts (ZIP file / ZIP mem / loose directory) ------------------ */

struct zip_entry {
  char path[160];
  uint16_t method;
  uint32_t comp_sz, uncomp_sz, lhdr_off;
};

struct zip_lookup {
  uint32_t hash, entry;
};

enum mount_kind { MOUNT_DIR = 0, MOUNT_ZIP_FILE = 1, MOUNT_ZIP_MEM = 2 };

struct vfs_mount {
  enum mount_kind kind;
  char root[512];
  char mission_archive[160];
  int mod_override;
  FILE *fp;
  size_t file_sz;
  uint8_t *mem;
  size_t mem_sz;
  size_t nentries;
  struct zip_entry *entries;
  struct zip_lookup *lookup;
};

struct swat3_vfs {
  size_t nmounts, capacity;
  struct vfs_mount *mounts;
};

struct swat3_vfs *swat3_vfs_create(void)
{
  return calloc(1, sizeof(struct swat3_vfs));
}

void swat3_vfs_destroy(struct swat3_vfs *v)
{
  if (!v)
    return;
  for (size_t i = 0; i < v->nmounts; i++) {
    if (v->mounts[i].fp)
      fclose(v->mounts[i].fp);
    free(v->mounts[i].mem);
    free(v->mounts[i].lookup);
    free(v->mounts[i].entries);
  }
  free(v->mounts);
  free(v);
}

static void *grow_array(void *items, size_t *capacity, size_t item_size)
{
  if (*capacity > SIZE_MAX / item_size / 2)
    return NULL;
  size_t next = *capacity ? *capacity * 2 : 16;
  void *grown = realloc(items, next * item_size);
  if (grown)
    *capacity = next;
  return grown;
}

static struct vfs_mount *next_mount(struct swat3_vfs *v)
{
  if (v->nmounts == v->capacity) {
    void *grown = grow_array(v->mounts, &v->capacity, sizeof *v->mounts);
    if (!grown)
      return NULL;
    v->mounts = grown;
  }
  struct vfs_mount *m = &v->mounts[v->nmounts];
  memset(m, 0, sizeof *m);
  return m;
}

static int mread(struct vfs_mount *m, size_t off, uint8_t *dst, size_t n)
{
  if (m->kind == MOUNT_ZIP_MEM) {
    if (off > m->mem_sz || n > m->mem_sz - off)
      return -1;
    memcpy(dst, m->mem + off, n);
    return 0;
  }
  if (off > m->file_sz || n > m->file_sz - off)
    return -1;
  if (fseek(m->fp, (long)off, SEEK_SET) != 0)
    return -1;
  return fread(dst, 1, n, m->fp) == n ? 0 : -1;
}

static uint32_t zip_name_hash(const char *name)
{
  uint32_t hash = UINT32_C(2166136261);
  while (*name)
    hash = (hash ^ (unsigned char)*name++) * UINT32_C(16777619);
  return hash;
}

static int compare_zip_lookup(const void *left, const void *right)
{
  const struct zip_lookup *a = left, *b = right;
  if (a->hash != b->hash)
    return a->hash < b->hash ? -1 : 1;
  /* Retain the old reverse central-directory search for duplicate names. */
  return (a->entry < b->entry) - (a->entry > b->entry);
}

static const struct zip_entry *find_zip_entry(const struct vfs_mount *m, const char *name,
                                              uint32_t hash, int by_basename)
{
  if (m->lookup) {
    const struct zip_lookup *index = m->lookup + (by_basename ? m->nentries : 0);
    size_t first = 0, last = m->nentries;
    while (first < last) {
      const size_t middle = first + (last - first) / 2;
      if (index[middle].hash < hash)
        first = middle + 1;
      else
        last = middle;
    }
    for (size_t i = first; i < m->nentries && index[i].hash == hash; i++) {
      const struct zip_entry *entry = &m->entries[index[i].entry];
      if (strcmp(by_basename ? base_part(entry->path) : entry->path, name) == 0)
        return entry;
    }
  } else {
    for (size_t i = m->nentries; i > 0; i--) {
      const struct zip_entry *entry = &m->entries[i - 1];
      if (strcmp(by_basename ? base_part(entry->path) : entry->path, name) == 0)
        return entry;
    }
  }
  return NULL;
}

static int parse_zip_cd(struct vfs_mount *m, size_t total_sz)
{
  if (total_sz < 22)
    return -1;
  size_t tail = total_sz < 65557 ? total_sz : 65557;
  uint8_t *buf = malloc(tail);
  if (!buf)
    return -1;
  if (mread(m, total_sz - tail, buf, tail) != 0) {
    free(buf);
    return -1;
  }
  ssize_t eocd = -1;
  for (ssize_t i = (ssize_t)tail - 22; i >= 0; i--) {
    if (rd32(buf + i) == 0x06054b50u) {
      eocd = i;
      break;
    }
  }
  if (eocd < 0) {
    free(buf);
    return -1;
  }
  uint16_t nent = rd16(buf + eocd + 10);
  uint32_t cd_sz = rd32(buf + eocd + 12);
  uint32_t cd_off = rd32(buf + eocd + 16);
  free(buf);

  if ((size_t)cd_off > total_sz || (size_t)cd_sz > total_sz - cd_off)
    return -1;
  uint8_t *cd = malloc(cd_sz ? cd_sz : 1);
  if (!cd)
    return -1;
  if (cd_sz && mread(m, cd_off, cd, cd_sz) != 0) {
    free(cd);
    return -1;
  }
  struct zip_entry *ents = calloc(nent ? nent : 1, sizeof *ents);
  if (!ents) {
    free(cd);
    return -1;
  }
  size_t pos = 0, out_n = 0;
  for (uint16_t i = 0; i < nent && pos + 46 <= cd_sz; i++) {
    if (rd32(cd + pos) != 0x02014b50u)
      break;
    uint16_t method = rd16(cd + pos + 10);
    uint32_t csz = rd32(cd + pos + 20);
    uint32_t usz = rd32(cd + pos + 24);
    uint16_t nlen = rd16(cd + pos + 28);
    uint16_t elen = rd16(cd + pos + 30);
    uint16_t clen = rd16(cd + pos + 32);
    uint32_t lhoff = rd32(cd + pos + 42);
    if (pos + 46 + (size_t)nlen + elen + clen > cd_sz)
      break;
    const char *nm = (const char *)(cd + pos + 46);
    if (nlen > 0 && nm[nlen - 1] != 47 && nm[nlen - 1] != 92) {
      norm_path(ents[out_n].path, sizeof ents[out_n].path, nm, nlen);
      ents[out_n].method = method;
      ents[out_n].comp_sz = csz;
      ents[out_n].uncomp_sz = usz;
      ents[out_n].lhdr_off = lhoff;
      out_n++;
    }
    pos += 46 + (size_t)nlen + elen + clen;
  }
  free(cd);
  m->entries = ents;
  m->nentries = out_n;
  if (out_n) {
    m->lookup = malloc(2 * out_n * sizeof *m->lookup);
    if (m->lookup) {
      for (size_t i = 0; i < out_n; i++) {
        const char *path = ents[i].path;
        m->lookup[i] = (struct zip_lookup){zip_name_hash(path), (uint32_t)i};
        m->lookup[out_n + i] = (struct zip_lookup){zip_name_hash(base_part(path)), (uint32_t)i};
      }
      qsort(m->lookup, out_n, sizeof *m->lookup, compare_zip_lookup);
      qsort(m->lookup + out_n, out_n, sizeof *m->lookup, compare_zip_lookup);
    }
  }
  return 0;
}

static void identify_mission(struct vfs_mount *m, const char *label, int discovered)
{
  char path[sizeof m->root];
  norm_path(path, sizeof path, label, strlen(label));
  if (!discovered && !strstr(path, "/missions/") && strncmp(path, "missions/", 9))
    return;
  const char *name = base_part(path);
  const size_t n = strlen(name);
  if (n > 4 && n < sizeof m->mission_archive && !strcmp(name + n - 4, ".zip"))
    memcpy(m->mission_archive, name, n + 1);
}

int swat3_vfs_mount_dir(struct swat3_vfs *v, const char *dir_path)
{
  if (!v || !dir_path)
    return -1;
  struct stat st;
  if (stat(dir_path, &st) != 0 || !S_ISDIR(st.st_mode))
    return -1;
  struct vfs_mount *m = next_mount(v);
  if (!m)
    return -1;
  m->kind = MOUNT_DIR;
  snprintf(m->root, sizeof m->root, "%s", dir_path);
  v->nmounts++;
  return 0;
}

int swat3_vfs_mount_zip(struct swat3_vfs *v, const char *zip_path)
{
  if (!v || !zip_path)
    return -1;
  FILE *fp = fopen(zip_path, "rb");
  if (!fp)
    return -1;
  if (fseek(fp, 0, SEEK_END) != 0) {
    fclose(fp);
    return -1;
  }
  long sz = ftell(fp);
  if (sz < 22) {
    fclose(fp);
    return -1;
  }
  struct vfs_mount *m = next_mount(v);
  if (!m) {
    fclose(fp);
    return -1;
  }
  m->kind = MOUNT_ZIP_FILE;
  snprintf(m->root, sizeof m->root, "%s", zip_path);
  m->fp = fp;
  m->file_sz = (size_t)sz;
  identify_mission(m, zip_path, 0);
  if (parse_zip_cd(m, (size_t)sz) != 0) {
    fclose(fp);
    memset(m, 0, sizeof *m);
    return -1;
  }
  v->nmounts++;
  return 0;
}

int swat3_vfs_mount_mod_zip(struct swat3_vfs *v, const char *zip_path)
{
  if (swat3_vfs_mount_zip(v, zip_path) != 0)
    return -1;
  v->mounts[v->nmounts - 1].mod_override = 1;
  return 0;
}

int swat3_vfs_mount_zip_mem(struct swat3_vfs *v, const uint8_t *buf, size_t len,
                            const char *label)
{
  if (!v || !buf || len < 22)
    return -1;
  struct vfs_mount *m = next_mount(v);
  if (!m)
    return -1;
  uint8_t *copy = malloc(len);
  if (!copy)
    return -1;
  memcpy(copy, buf, len);
  m->kind = MOUNT_ZIP_MEM;
  snprintf(m->root, sizeof m->root, "%s", label ? label : "mem.zip");
  m->mem = copy;
  m->mem_sz = len;
  identify_mission(m, m->root, 0);
  if (parse_zip_cd(m, len) != 0) {
    free(copy);
    memset(m, 0, sizeof *m);
    return -1;
  }
  v->nmounts++;
  return 0;
}

/* Names passed to this helper are already normalized. */
static int loose_child(const char *dir, const char *want, char *path, size_t cap)
{
  DIR *d = opendir(dir);
  if (!d)
    return -1;
  struct dirent *de;
  int rc = -1;
  while ((de = readdir(d)) != NULL) {
    char name[160];
    size_t len = strlen(de->d_name);
    if (len >= sizeof name || strchr(de->d_name, '\\'))
      continue;
    norm_path(name, sizeof name, de->d_name, len);
    if (strcmp(name, want) == 0) {
      int n = snprintf(path, cap, "%s/%s", dir, de->d_name);
      rc = n >= 0 && (size_t)n < cap ? 0 : -1;
      break;
    }
  }
  closedir(d);
  return rc;
}

void swat3_vfs_free_listing(struct swat3_vfs_listing *listing)
{
  for (size_t i = 0; i < listing->count; i++)
    free(listing->paths[i]);
  free(listing->paths);
  *listing = (struct swat3_vfs_listing){0};
}

static int append_path(struct swat3_vfs_listing *out, size_t *capacity, const char *path)
{
  if (out->count == *capacity) {
    void *grown = grow_array(out->paths, capacity, sizeof *out->paths);
    if (!grown)
      return -1;
    out->paths = grown;
  }
  char *copy = strdup(path);
  if (!copy)
    return -1;
  out->paths[out->count++] = copy;
  return 0;
}

static int matches_suffix(const char *name, const char *suffix)
{
  size_t n = strlen(name), s = strlen(suffix);
  return n > s && strcmp(name + n - s, suffix) == 0;
}

static int list_loose(const char *root, const char *dir, const char *suffix,
                      struct swat3_vfs_listing *out, size_t *capacity)
{
  char folder[768];
  if (loose_child(root, dir, folder, sizeof folder) != 0)
    return 0;
  DIR *d = opendir(folder);
  if (!d)
    return 0;
  struct dirent *de;
  int rc = 0;
  while ((de = readdir(d)) != NULL) {
    char path[160], name[160];
    size_t len = strlen(de->d_name);
    if (len >= sizeof name || strchr(de->d_name, '\\'))
      continue;
    norm_path(name, sizeof name, de->d_name, len);
    if (!matches_suffix(name, suffix))
      continue;
    int n = snprintf(path, sizeof path, "%s/%s", dir, name);
    if (n < 0 || (size_t)n >= sizeof path)
      continue;
    char full[1024];
    n = snprintf(full, sizeof full, "%s/%s", folder, de->d_name);
    struct stat st;
    if (n < 0 || (size_t)n >= sizeof full || stat(full, &st) != 0 || !S_ISREG(st.st_mode))
      continue;
    if (append_path(out, capacity, path) != 0) {
      rc = -1;
      break;
    }
  }
  closedir(d);
  return rc;
}

static int compare_paths(const void *a, const void *b)
{
  return strcmp(*(char *const *)a, *(char *const *)b);
}

static int list_from(const struct swat3_vfs *v, size_t first, const char *dir,
                      const char *suffix, struct swat3_vfs_listing *out)
{
  if (!out)
    return -1;
  *out = (struct swat3_vfs_listing){0};
  char folder[160], ext[160];
  if (!v || !dir || !suffix || strlen(dir) >= sizeof folder || strlen(suffix) >= sizeof ext)
    return -1;
  norm_path(folder, sizeof folder, dir, strlen(dir));
  norm_path(ext, sizeof ext, suffix, strlen(suffix));
  if (!folder[0] || !strcmp(folder, ".") || !strcmp(folder, "..") || strchr(folder, '/') ||
      ext[0] != '.' || strchr(ext, '/'))
    return -1;
  size_t prefix = strlen(folder), capacity = 0;
  for (size_t mi = first; mi < v->nmounts; mi++) {
    const struct vfs_mount *m = &v->mounts[mi];
    if (m->kind == MOUNT_DIR) {
      if (list_loose(m->root, folder, ext, out, &capacity) != 0)
        goto fail;
    } else {
      for (size_t ei = 0; ei < m->nentries; ei++) {
        const char *path = m->entries[ei].path;
        if (strncmp(path, folder, prefix) || path[prefix] != '/')
          continue;
        const char *name = path + prefix + 1;
        if (!strchr(name, '/') && matches_suffix(name, ext) && append_path(out, &capacity, path) != 0)
          goto fail;
      }
    }
  }
  if (out->count > 1) {
    qsort(out->paths, out->count, sizeof *out->paths, compare_paths);
    size_t unique = 1;
    for (size_t i = 1; i < out->count; i++) {
      if (strcmp(out->paths[unique - 1], out->paths[i]) == 0)
        free(out->paths[i]);
      else
        out->paths[unique++] = out->paths[i];
    }
    out->count = unique;
  }
  return 0;

fail:
  swat3_vfs_free_listing(out);
  return -1;
}

int swat3_vfs_list(const struct swat3_vfs *v, const char *dir, const char *suffix,
                   struct swat3_vfs_listing *out)
{
  return list_from(v, 0, dir, suffix, out);
}

int swat3_vfs_mount_mod_archive(struct swat3_vfs *v, const char *root, const char *entry)
{
  if (!v || !root || !entry || strncmp(entry, "mods/", 5) ||
      strpbrk(entry + 5, "/\\\r\n") || !matches_suffix(entry + 5, ".zip"))
    return -1;

  char folder[768], file[1024];
  if (loose_child(root, "mods", folder, sizeof folder) == 0 &&
      loose_child(folder, entry + 5, file, sizeof file) == 0) {
    struct stat st;
    return stat(file, &st) == 0 && S_ISREG(st.st_mode) ? swat3_vfs_mount_mod_zip(v, file) : -1;
  }

  uint8_t *bytes;
  size_t len;
  if (swat3_vfs_slurp(v, entry, &bytes, &len) != 0)
    return -1;
  int rc = swat3_vfs_mount_zip_mem(v, bytes, len, entry);
  if (!rc)
    v->mounts[v->nmounts - 1].mod_override = 1;
  free(bytes);
  return rc;
}

static int mount_gamedata(struct swat3_vfs *v, const char *gamedata_dir, int pack)
{
  if (!v || !gamedata_dir)
    return -1;
  size_t first = v->nmounts;
  static const char *const core[] = { "sound.res", "swatdata.res", "scenes.res" };
  char file[1024];
  for (size_t i = 0; i < sizeof core / sizeof core[0]; i++) {
    if (loose_child(gamedata_dir, core[i], file, sizeof file) == 0)
      swat3_vfs_mount_zip(v, file);
  }
  size_t loose = v->nmounts;
  int has_loose = swat3_vfs_mount_dir(v, gamedata_dir) == 0;
  struct swat3_vfs_listing missions;
  if (list_from(v, pack ? first : 0, "missions", ".zip", &missions) != 0) {
    while (v->nmounts > first) {
      struct vfs_mount *m = &v->mounts[--v->nmounts];
      if (m->fp)
        fclose(m->fp);
      free(m->lookup);
      free(m->entries);
    }
    return -1;
  }
  char mdir[768];
  int has_mdir = loose_child(gamedata_dir, "missions", mdir, sizeof mdir) == 0;
  for (size_t i = 0; i < missions.count; i++) {
    const char *path = missions.paths[i];
    const size_t before = v->nmounts;
    if (has_mdir && loose_child(mdir, base_part(path), file, sizeof file) == 0) {
      swat3_vfs_mount_zip(v, file);
    } else {
      uint8_t *data;
      size_t len;
      if (swat3_vfs_slurp(v, path, &data, &len) == 0) {
        swat3_vfs_mount_zip_mem(v, data, len, path);
        free(data);
      }
    }
    if (v->nmounts > before)
      identify_mission(&v->mounts[before], path, 1);
  }
  swat3_vfs_free_listing(&missions);
  if (has_loose && loose + 1 < v->nmounts) {
    /* Keep loose overrides above mission archives in the final VFS. */
    struct vfs_mount root = v->mounts[loose];
    memmove(&v->mounts[loose], &v->mounts[loose + 1],
            (v->nmounts - loose - 1) * sizeof root);
    v->mounts[v->nmounts - 1] = root;
  }
  return v->nmounts > first ? 0 : -1;
}

int swat3_vfs_mount_gamedata(struct swat3_vfs *v, const char *gamedata_dir)
{
  return mount_gamedata(v, gamedata_dir, 0);
}

int swat3_vfs_mount_mission_pack(struct swat3_vfs *v, const char *pack_dir)
{
  return mount_gamedata(v, pack_dir, 1);
}

static int extract_zip_entry_limit(struct vfs_mount *m, const struct zip_entry *e,
                             uint8_t **out_buf, size_t *out_len, size_t limit)
{
  if (e->uncomp_sz > limit || e->comp_sz > limit)
    return -1;
  uint8_t lhdr[30];
  if (mread(m, e->lhdr_off, lhdr, 30) != 0 || rd32(lhdr) != 0x04034b50u)
    return -1;
  uint16_t lnlen = rd16(lhdr + 26), lelen = rd16(lhdr + 28);
  size_t data_off = (size_t)e->lhdr_off + sizeof lhdr;
  if ((size_t)lnlen + lelen > SIZE_MAX - data_off)
    return -1;
  data_off += (size_t)lnlen + lelen;
  uint8_t *dst = malloc((size_t)e->uncomp_sz + 1u);
  if (!dst)
    return -1;
  if (e->method == 0) {
    if (e->comp_sz != e->uncomp_sz ||
        mread(m, data_off, dst, e->uncomp_sz) != 0) {
      free(dst);
      return -1;
    }
  } else if (e->method == 8) {
    const uint8_t *comp;
    uint8_t *owned_comp = NULL;
    if (m->kind == MOUNT_ZIP_MEM) {
      if (data_off > m->mem_sz || e->comp_sz > m->mem_sz - data_off) {
        free(dst);
        return -1;
      }
      comp = m->mem + data_off;
    } else {
      owned_comp = malloc(e->comp_sz ? e->comp_sz : 1u);
      if (!owned_comp || (e->comp_sz && mread(m, data_off, owned_comp, e->comp_sz) != 0)) {
        free(owned_comp);
        free(dst);
        return -1;
      }
      comp = owned_comp;
    }
    size_t got = 0;
    int rc = swat3_vfs_inflate(comp, e->comp_sz, dst, e->uncomp_sz, &got);
    if (owned_comp)
      free(owned_comp);
    if (rc != 0 || got != e->uncomp_sz) {
      free(dst);
      return -1;
    }
  } else {
    free(dst);
    return -1;
  }
  dst[e->uncomp_sz] = 0;
  *out_buf = dst;
  *out_len = e->uncomp_sz;
  return 0;
}

static int extract_zip_entry(struct vfs_mount *m, const struct zip_entry *e,
                             uint8_t **out_buf, size_t *out_len)
{
  return extract_zip_entry_limit(m,e,out_buf,out_len,128u*1024u*1024u);
}

/* Case-insensitive recursive step over a loose directory for a normalized vpath. */
static int slurp_loose_ci_limit(const char *cur_dir, const char *rem,
                          uint8_t **out_buf, size_t *out_len, size_t limit)
{
  const char *slash = strchr(rem, 47);
  size_t seg_len = slash ? (size_t)(slash - rem) : strlen(rem);
  DIR *d = opendir(cur_dir);
  if (!d)
    return -1;
  struct dirent *de;
  int rc = -1;
  while ((de = readdir(d)) != NULL) {
    if (strlen(de->d_name) != seg_len)
      continue;
    int match = 1;
    for (size_t i = 0; i < seg_len; i++) {
      if (lo(de->d_name[i]) != rem[i]) {
        match = 0;
        break;
      }
    }
    if (!match)
      continue;
    char next[1024];
    snprintf(next, sizeof next, "%s/%s", cur_dir, de->d_name);
    if (slash) {
      rc = slurp_loose_ci_limit(next, slash + 1, out_buf, out_len,limit);
    } else if (!out_buf) {
      struct stat st;
      if (stat(next, &st) == 0 && S_ISREG(st.st_mode))
        rc = 0;
    } else {
      FILE *f = fopen(next, "rb");
      if (f) {
        if (fseek(f, 0, SEEK_END) == 0) {
          long sz = ftell(f);
          if (sz >= 0 && (unsigned long)sz <= limit &&
              fseek(f, 0, SEEK_SET) == 0) {
            uint8_t *buf = malloc((size_t)sz + 1u);
            if (buf && (sz == 0 || fread(buf, 1, (size_t)sz, f) == (size_t)sz)) {
              buf[sz] = 0;
              *out_buf = buf;
              *out_len = (size_t)sz;
              rc = 0;
            } else {
              free(buf);
            }
          }
        }
        fclose(f);
      }
    }
    if (rc == 0)
      break;
  }
  closedir(d);
  return rc;
}

static int slurp_loose_ci(const char *cur_dir, const char *rem,
                          uint8_t **out_buf, size_t *out_len)
{
  return slurp_loose_ci_limit(cur_dir,rem,out_buf,out_len,128u*1024u*1024u);
}

int swat3_vfs_slurp(struct swat3_vfs *v, const char *vpath,
                    uint8_t **out_buf, size_t *out_len)
{
  if (!v || !vpath || !out_buf || !out_len)
    return -1;
  char want[160];
  norm_path(want, sizeof want, vpath, strlen(vpath));
  if (!want[0])
    return -1;
  const uint32_t hash = zip_name_hash(want);
  for (size_t mi = v->nmounts; mi > 0; mi--) {
    struct vfs_mount *m = &v->mounts[mi - 1];
    if (m->kind == MOUNT_DIR) {
      if (slurp_loose_ci(m->root, want, out_buf, out_len) == 0)
        return 0;
    } else {
      const struct zip_entry *entry = find_zip_entry(m, want, hash, 0);
      if (entry)
        return extract_zip_entry(m, entry, out_buf, out_len);
    }
  }
  return -1;
}

int swat3_vfs_slurp_mission(struct swat3_vfs *v, const char *map,
                            const char *vpath, uint8_t **out_buf, size_t *out_len)
{
  if (!v || !map || !vpath || !out_buf || !out_len) return -1;
  char archive[160], want[160], root[1024], name[160];
  snprintf(name, sizeof name, "%s.zip", map);
  norm_path(archive, sizeof archive, name, strlen(name));
  norm_path(want, sizeof want, vpath, strlen(vpath));
  const uint32_t hash = zip_name_hash(want);
  for (size_t mi = v->nmounts; mi > 0; mi--) {
    struct vfs_mount *m = &v->mounts[mi - 1];
    if (m->kind == MOUNT_DIR) continue;
    norm_path(root, sizeof root, m->root, strlen(m->root));
    if (strcmp(base_part(root), archive)) continue;
    const struct zip_entry *entry = find_zip_entry(m, want, hash, 0);
    if (entry)
      return extract_zip_entry(m, entry, out_buf, out_len);
  }
  return -1;
}

int swat3_vfs_slurp_legacy_mission_sounds(struct swat3_vfs *v, const char *map,
                                   uint8_t **out_buf, size_t *out_len)
{
  if (!map) return -1;
  if (strlen(map) != 8) return -1;
  char name[9];
  norm_path(name, sizeof name, map, strlen(map));
  if (strncmp(name, "mission", 7) != 0 || !name[7]) return -1;
  char path[64];
  snprintf(path, sizeof path, "SWATDATA/Data/Mission/Sound/%c_Sounds.dat", name[7]);
  return swat3_vfs_slurp(v, path, out_buf, out_len);
}

int swat3_vfs_slurp_mission_loose(struct swat3_vfs *v, const char *map,
                                  const char *vpath, uint8_t **out_buf,
                                  size_t *out_len)
{
  if (!v || !map || !*map || !vpath || !out_buf || !out_len)
    return -1;
  if (swat3_vfs_slurp_mission(v, map, vpath, out_buf, out_len) == 0)
    return 0;
  char archive[160], want[160], root[1024], name[160];
  snprintf(name, sizeof name, "%s.zip", map);
  norm_path(archive, sizeof archive, name, strlen(name));
  norm_path(want, sizeof want, vpath, strlen(vpath));
  if (!want[0])
    return -1;
  const uint32_t hash = zip_name_hash(want);
  for (size_t mi = v->nmounts; mi > 0; mi--) {
    struct vfs_mount *m = &v->mounts[mi - 1];
    if (m->kind == MOUNT_DIR) {
      if (slurp_loose_ci(m->root, want, out_buf, out_len) == 0)
        return 0;
    } else {
      norm_path(root, sizeof root, m->root, strlen(m->root));
      const char *bp = base_part(root);
      size_t bl = strlen(bp);
      int is_zip = (bl >= 4 && strcmp(bp + bl - 4, ".zip") == 0);
      if (is_zip && strcmp(bp, archive) != 0)
        continue;
      const struct zip_entry *entry = find_zip_entry(m, want, hash, 0);
      if (entry)
        return extract_zip_entry(m, entry, out_buf, out_len);
    }
  }
  return -1;
}

static int try_basename_once(struct swat3_vfs *v, const char *wbase,
                             uint8_t **out_buf, size_t *out_len)
{
  const uint32_t hash = zip_name_hash(wbase);
  for (size_t mi = v->nmounts; mi > 0; mi--) {
    struct vfs_mount *m = &v->mounts[mi - 1];
    if (m->kind == MOUNT_DIR) {
      if (slurp_loose_ci(m->root, wbase, out_buf, out_len) == 0)
        return 0;
    } else {
      const struct zip_entry *entry = find_zip_entry(m, wbase, hash, 1);
      if (entry)
        return out_buf ? extract_zip_entry(m, entry, out_buf, out_len) : 0;
    }
  }
  return -1;
}

int swat3_vfs_has_basename(struct swat3_vfs *v, const char *basename)
{
  char norm[128];
  if (!v || !basename || !*basename || strlen(basename) >= sizeof norm)
    return 0;
  norm_path(norm, sizeof norm, basename, strlen(basename));
  return norm[0] && try_basename_once(v, base_part(norm), NULL, NULL) == 0;
}

int swat3_vfs_resolve_loose_basename(const struct swat3_vfs *v, const char *basename,
                                     char *out_path, size_t out_cap)
{
  char norm[128];
  if (!v || !basename || !*basename || !out_path || out_cap == 0 ||
      strlen(basename) >= sizeof norm)
    return -1;
  norm_path(norm, sizeof norm, basename, strlen(basename));
  const char *base = base_part(norm);
  if (!*base)
    return -1;
  for (size_t mi = v->nmounts; mi > 0; mi--) {
    const struct vfs_mount *m = &v->mounts[mi - 1];
    if (m->kind == MOUNT_DIR && loose_child(m->root, base, out_path, out_cap) == 0)
      return 0;
  }
  return -1;
}

static int visit_files(struct swat3_vfs *v, const char *path, int by_basename,
                        int (*visit)(const char *, size_t, void *), void *ctx)
{
  char norm[128];
  if (!v || !path || !visit || strlen(path) >= sizeof norm)
    return -1;
  norm_path(norm, sizeof norm, path, strlen(path));
  const char *name = by_basename ? base_part(norm) : norm;
  const uint32_t hash = zip_name_hash(name);
  for (size_t i = 0; i < v->nmounts; i++) {
    struct vfs_mount *m = &v->mounts[i];
    uint8_t *data = NULL;
    size_t len = 0;
    if (m->kind == MOUNT_DIR) {
      static const char *const dirs[] = {"", "moddata/", "swatdata/data/global/"};
      size_t count = by_basename ? sizeof dirs / sizeof dirs[0] : 1;
      for (size_t d = 0; d < count; d++) {
        char file[160];
        snprintf(file, sizeof file, "%s%s", dirs[d], name);
        if (slurp_loose_ci(m->root, file, NULL, NULL) != 0)
          continue;
        if (slurp_loose_ci_limit(m->root, file, &data, &len, 4u * 1024u * 1024u))
          return -1;
        break;
      }
    } else {
      const struct zip_entry *entry = find_zip_entry(m, name, hash, by_basename);
      if (entry && extract_zip_entry_limit(m, entry, &data, &len, 4u * 1024u * 1024u))
        return -1;
    }
    if (data) {
      int rc = visit((const char *)data, len, ctx);
      free(data);
      if (rc)
        return rc;
    }
  }
  return 0;
}

int swat3_vfs_visit_basename(struct swat3_vfs *v, const char *basename,
                             int (*visit)(const char *, size_t, void *), void *ctx)
{
  return visit_files(v, basename, 1, visit, ctx);
}

int swat3_vfs_visit_path(struct swat3_vfs *v, const char *path,
                         int (*visit)(const char *, size_t, void *), void *ctx)
{
  return visit_files(v, path, 0, visit, ctx);
}

int swat3_vfs_slurp_audio(struct swat3_vfs *v,const char *map,const char *basename,
                           uint8_t **out_buf,size_t *out_len)
{
  return swat3_vfs_slurp_audio_limit(v,map,basename,128u*1024u*1024u,out_buf,out_len);
}

int swat3_vfs_slurp_audio_limit(struct swat3_vfs *v,const char *map,const char *basename,
                           size_t limit,uint8_t **out_buf,size_t *out_len)
{
  if(!v||!map||!basename||!out_buf||!out_len)return -1;
  char archive[160],name[160],want[128];
  snprintf(name,sizeof name,"%s.zip",map);
  norm_path(archive,sizeof archive,name,strlen(name));
  norm_path(want,sizeof want,basename,strlen(basename));
  const uint32_t hash = zip_name_hash(want);
  for(size_t mi=v->nmounts;mi>0;mi--) {
    struct vfs_mount *m=&v->mounts[mi-1];
    if(m->kind==MOUNT_DIR) {
      if(!slurp_loose_ci_limit(m->root,want,out_buf,out_len,limit))return 0;
    } else {
      char root[1024];norm_path(root,sizeof root,m->root,strlen(m->root));
      int mission=strstr(root,"/missions/")!=NULL||!strncmp(root,"missions/",9);
      if(mission&&strcmp(base_part(root),archive))continue;
      const struct zip_entry *entry = find_zip_entry(m, want, hash, 1);
      if (entry)
        return extract_zip_entry_limit(m, entry, out_buf, out_len, limit);
    }
  }
  return -1;
}

int swat3_vfs_slurp_basename(struct swat3_vfs *v, const char *basename,
                             uint8_t **out_buf, size_t *out_len)
{
  if (!v || !basename || !out_buf || !out_len)
    return -1;
  char wbase[128];
  norm_path(wbase, sizeof wbase, basename, strlen(basename));
  const char *bp = base_part(wbase);
  if (!bp[0])
    return -1;
  if (strchr(bp, 46))
    return try_basename_once(v, bp, out_buf, out_len);

  const char *exts[5] = { ".bmp", ".tga", ".jpg", ".wal", ".cmp" };
  for (int i = 0; i < 5; i++) {
    char cand[140];
    snprintf(cand, sizeof cand, "%s%s", bp, exts[i]);
    if (try_basename_once(v, cand, out_buf, out_len) == 0)
      return 0;
  }
  return -1;
}

struct world_texture_path {
  char name[160];
  uint32_t hash;
};

struct world_texture_names {
  struct world_texture_path basename, exact, classic, sample;
};

enum world_texture_layer {
  WORLD_OVERRIDE, WORLD_MISSION, WORLD_CLASSIC, WORLD_SHARED, WORLD_BORROWED
};

static int read_world_texture(struct vfs_mount *mount, const struct world_texture_path *key,
                               int basename, uint8_t **data, size_t *len)
{
  if (!key->name[0])
    return -1;
  if (mount->kind == MOUNT_DIR)
    return slurp_loose_ci(mount->root, key->name, data, len);
  const struct zip_entry *entry = find_zip_entry(mount, key->name, key->hash, basename);
  return entry ? extract_zip_entry(mount, entry, data, len) : -1;
}

int swat3_vfs_slurp_world_texture(struct swat3_vfs *v, const char *map, const char *name,
                                  uint8_t **out_buf, size_t *out_len)
{
  char path[128], scene[128], archive[160];
  if (!v || !map || !*map || strlen(map) >= sizeof scene || !name || strlen(name) >= sizeof path ||
      !out_buf || !out_len)
    return -1;
  norm_path(path, sizeof path, name, strlen(name));
  norm_path(scene, sizeof scene, map, strlen(map));
  const char *base = base_part(path);
  if (!*base)
    return -1;
  snprintf(archive, sizeof archive, "%s.zip", scene);

  const int qualified = base != path, has_extension = strchr(base, '.') != NULL;
  const char *const extensions[] = {has_extension ? "" : ".bmp", ".tga", ".jpg", ".wal"};
  const int variants = has_extension ? 1 : 4;
  struct world_texture_names names[4] = {0};
  for (int i = 0; i < variants; i++) {
    struct world_texture_names *set = &names[i];
    snprintf(set->basename.name, sizeof set->basename.name, "%s%s", base, extensions[i]);
    set->basename.hash = zip_name_hash(set->basename.name);
    const int exact = snprintf(set->exact.name, sizeof set->exact.name, "%s%s%s",
                               qualified ? "" : "mission/textures/", path, extensions[i]);
    if (exact < 0 || (size_t)exact >= sizeof set->exact.name)
      set->exact.name[0] = '\0';
    set->exact.hash = zip_name_hash(set->exact.name);
    if (!qualified) {
      const int classic = snprintf(set->classic.name, sizeof set->classic.name, "swatdata/textures/%s/%s%s",
                                   scene, base, extensions[i]);
      if (classic < 0 || (size_t)classic >= sizeof set->classic.name)
        set->classic.name[0] = '\0';
      set->classic.hash = zip_name_hash(set->classic.name);
      const int sample = snprintf(set->sample.name, sizeof set->sample.name, "swatdata/textures/sample_1/%s%s",
                                  base, extensions[i]);
      if (sample < 0 || (size_t)sample >= sizeof set->sample.name)
        set->sample.name[0] = '\0';
      set->sample.hash = zip_name_hash(set->sample.name);
    }
  }

  for (int layer = WORLD_OVERRIDE; layer <= WORLD_BORROWED; layer++) {
    for (size_t i = v->nmounts; i > 0; i--) {
      struct vfs_mount *mount = &v->mounts[i - 1];
      const int override = mount->mod_override || mount->kind == MOUNT_DIR;
      if (layer == WORLD_OVERRIDE ? !override :
          layer == WORLD_MISSION ? override || strcmp(mount->mission_archive, archive) :
          layer == WORLD_BORROWED ? override || !mount->mission_archive[0] || !strcmp(mount->mission_archive, archive) :
          override || mount->mission_archive[0])
        continue;
      if (layer == WORLD_CLASSIC || layer == WORLD_OVERRIDE) {
        for (int variant = 0; variant < variants; variant++)
          if (read_world_texture(mount, &names[variant].classic, 0, out_buf, out_len) == 0)
            return 0;
      }
      if (layer == WORLD_CLASSIC)
        continue;
      /* Prefer the requested directory over a same-named sprite or decal. */
      for (int variant = 0; variant < variants; variant++)
        if (read_world_texture(mount, &names[variant].exact, 0, out_buf, out_len) == 0)
          return 0;
      if (layer == WORLD_SHARED || layer == WORLD_OVERRIDE) {
        for (int variant = 0; variant < variants; variant++)
          if (read_world_texture(mount, &names[variant].sample, 0, out_buf, out_len) == 0)
            return 0;
      }
      for (int variant = 0; variant < variants; variant++)
        if (read_world_texture(mount, &names[variant].basename, 1, out_buf, out_len) == 0)
          return 0;
    }
  }
  return -1;
}
