/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Private owner-data inventory. Output is facts; do not commit extracted data.
 * gcc -std=c11 -O2 -Wall -Wextra -Isrc tools/parity_probe.c \
 *     build/libswat3_fmt.a -lm -o "$TMPDIR/swat3-parity-probe" */
#include "fmt/fmt.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned u16(const uint8_t *p)
{
  return p[0] | (unsigned)p[1] << 8;
}

static uint32_t u32(const uint8_t *p)
{
  return u16(p) | (uint32_t)u16(p + 2) << 16;
}

enum avi_list { AVI_ROOT, AVI_HEADERS, AVI_STREAM };
enum avi_stream { STREAM_NONE, STREAM_VIDEO, STREAM_AUDIO, STREAM_OTHER };

/* File-controlled identifiers must never reach the terminal raw: replace
 * non-printable bytes so crafted inputs cannot forge inventory lines or
 * emit terminal control sequences. */
static void print_id(const uint8_t *p, size_t n)
{
  for (size_t i = 0; i < n; i++)
    putchar(p[i] >= 0x20u && p[i] < 0x7fu ? p[i] : '.');
}

/* Returns the number of completely declared streams (strh followed by strf),
 * or -1 on a structural violation. An AVI without one full stream is not a
 * playable inventory item and fails the probe. */
static int riff(const uint8_t *b, size_t n, enum avi_list list)
{
  enum avi_stream stream = STREAM_NONE;
  int have_header = 0, have_format = 0, streams = 0;
  for (size_t at = 0; at < n;) {
    if (n - at < 8) return -1;
    const uint8_t *tag = b + at;
    const uint8_t *data = tag + 8;
    size_t bytes = u32(tag + 4);
    at += 8;
    if (bytes > n - at || (bytes == n - at && (bytes & 1u))) return -1;
    if (!memcmp(tag, "LIST", 4)) {
      if (bytes < 4) return -1;
      if (list == AVI_ROOT && !memcmp(data, "hdrl", 4)) {
        int got = riff(data + 4, bytes - 4, AVI_HEADERS);
        if (got < 0) return -1;
        streams += got;
      } else if (list == AVI_HEADERS && !memcmp(data, "strl", 4)) {
        int got = riff(data + 4, bytes - 4, AVI_STREAM);
        if (got < 0) return -1;
        streams += got;
      }
    } else if (list == AVI_STREAM && !memcmp(tag, "strh", 4)) {
      if (bytes < 56u || have_header) return -1;
      if (!memcmp(data, "vids", 4))
        stream = STREAM_VIDEO;
      else if (!memcmp(data, "auds", 4))
        stream = STREAM_AUDIO;
      else
        stream = STREAM_OTHER;
      fputs("STREAM type=", stdout);
      print_id(data, 4);
      fputs(" handler=", stdout);
      print_id(data + 4, 4);
      putchar('\n');
      have_header = 1;
    } else if (list == AVI_STREAM && !memcmp(tag, "strf", 4)) {
      switch (stream) {
      case STREAM_VIDEO:
        if (bytes < 40 || u32(data) < 40 || u32(data) > bytes) return -1;
        printf("VIDEO width=%" PRId32 " height=%" PRId32 " codec=",
               (int32_t)u32(data + 4), (int32_t)u32(data + 8));
        print_id(data + 16, 4);
        putchar('\n');
        break;
      case STREAM_AUDIO:
        if (bytes < 16) return -1;
        printf("AUDIO tag=%u channels=%u rate=%" PRIu32 " bits=%u\n",
               u16(data), u16(data + 2), u32(data + 4), u16(data + 14));
        break;
      case STREAM_OTHER:
        break;
      case STREAM_NONE:
        return -1;
      }
      have_format = 1;
    }
    at += bytes + (bytes & 1u);
  }
  if (list == AVI_STREAM)
    return have_header && have_format ? 1 : -1;
  return streams;
}

struct scene_counts {
  size_t faces, mapped, tail_bytes;
};

/* Walk raw model headers and the on-disk directory without using SCN loader
 * results. Block lengths suffice to independently enumerate mapped faces. */
static int scene_lightmaps(const uint8_t *b, size_t n, struct scene_counts *counts)
{
  if (n < 0xc0u) return -1;
  size_t tail = u32(b + 0x40), sub = u32(b + 0x1c), sub_bytes = u32(b + 0x20);
  size_t links = tail ? u32(b + 0x3c) : 0;
  if (tail > n || (sub_bytes && (sub > n || sub_bytes > n - sub)) ||
      links > (n - tail) / 24u)
    return -1;

  counts->tail_bytes = tail ? n - tail : 0;
  size_t at = tail + links * 24u;
  uint32_t world_sizes[4096], local_sizes[4096];
  uint32_t world_blocks = u32(b + 0xb4);
  size_t model = 0x98u;
  int is_world = 1;
  for (;;) {
    size_t faces = u32(b + model + 0x18);
    counts->faces += faces;
    if (tail) {
      uint32_t blocks = u32(b + model + 0x1c);
      uint32_t *sizes = is_world ? world_sizes : local_sizes;
      if (faces > (n - at) / 28u || blocks > 4096u) return -1;
      const uint8_t *record = b + at;
      at += faces * 28u;
      for (uint32_t i = 0; i < blocks; i++) {
        if (n - at < 8u) return -1;
        sizes[i] = u32(b + at);
        at += 8u;
        if (sizes[i] > n - at) return -1;
        at += sizes[i];
      }
      if (!blocks) {
        blocks = world_blocks;
        sizes = world_sizes;
      }
      for (size_t i = 0; i < faces; i++, record += 28u) {
        uint32_t offset = u32(record + 4);
        if (offset) {
          unsigned index = u16(record + 8);
          if (index >= blocks || offset >= sizes[index]) return -1;
          counts->mapped++;
        }
      }
    }
    if (!sub_bytes) break;
    if (sub_bytes < 40u) return -1;
    model = sub;
    size_t span = u32(b + model + 0x24);
    if (span < 40u || span > sub_bytes) return -1;
    sub += span;
    sub_bytes -= span;
    is_world = 0;
  }
  return !tail || at == n ? 0 : -1;
}

static unsigned fold_ascii(unsigned c)
{
  return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int raw_key_equal(const uint8_t *a, unsigned al,
                         const uint8_t *b, unsigned bl)
{
  for (unsigned i = 0;; i++) {
    unsigned ac = i < al ? fold_ascii(a[i]) : 0;
    unsigned bc = i < bl ? fold_ascii(b[i]) : 0;
    if (ac != bc) return 0;
    if (!ac) return 1;
  }
}

/* Compare the loaded sequence and first-match lookup against the wire records. */
static int scene_entities(const uint8_t *b, size_t n, const struct swat3_scn *s)
{
  size_t at = u32(b + 0x28), end = u32(b + 0x40);
  uint32_t count = u32(b + 0x0c);
  if (!count && !end) count = u32(b + 0x30);
  if (count != s->nentities) return -1;
  if (!end) end = n;
  if (end > n || at > end) return -1;
  size_t total = 0, duplicates = 0, empty = 0, long_values = 0;
  unsigned longest = 0;
  char query[UINT16_MAX + 1u];

  for (uint32_t i = 0; i < count; i++) {
    if (end - at < 8) return -1;
    const struct swat3_scn_entity *entity = &s->entities[i];
    uint32_t pairs = u32(b + at);
    size_t offsets[256];
    if (pairs > sizeof offsets / sizeof offsets[0] ||
        pairs != entity->nkv || u32(b + at + 4) != (uint32_t)entity->model_idx)
      return -1;
    at += 8;

    for (uint32_t k = 0; k < pairs; k++) {
      if (end - at < 4) return -1;
      offsets[k] = at;
      unsigned kl = u16(b + at), vl = u16(b + at + 2);
      at += 4;
      if ((size_t)kl + vl > end - at) return -1;
      const uint8_t *key = b + at, *val = key + kl;
      const struct swat3_scn_kv *kv = &entity->kv[k];
      if (kv->key_len != kl || kv->val_len != vl ||
          (kl ? !kv->key || memcmp(kv->key, key, kl) : kv->key != NULL) ||
          !kv->val || memcmp(kv->val, val, vl))
        return -1;

      if (kl) {
        uint32_t first = 0;
        for (; first < k; first++) {
          const uint8_t *prior = b + offsets[first];
          unsigned pl = u16(prior);
          if (pl && raw_key_equal(prior + 4, pl, key, kl))
            break;
        }
        duplicates += first != k;
        memcpy(query, key, kl);
        query[kl] = 0;
        if (swat3_scn_ent_get(entity, query) != entity->kv[first].val)
          return -1;
      }

      const uint8_t *nul = memchr(val, 0, vl);
      unsigned value_len = nul ? (unsigned)(nul - val) : vl;
      empty += value_len == 0;
      long_values += value_len > 127;
      if (value_len > longest) longest = value_len;
      at += (size_t)kl + vl;
    }
    total += pairs;
    const char *cls = swat3_scn_ent_get(entity, "classname");
    fputs("ENTITY ", stdout);
    if (cls && *cls)
      print_id((const uint8_t *)cls, strlen(cls));
    else
      fputs(cls ? "<empty>" : "<absent>", stdout);
    printf(" pairs=%" PRIu32 "\n", pairs);
  }
  if (u32(b + 0x40) && at != end) return -1;
  const size_t legacy_entity_bytes = 2u * sizeof(uint32_t) + 24u * (32u + 128u);
  printf("ENTITY_STORAGE pairs=%zu duplicate_keys=%zu empty_values=%zu long_values=%zu "
         "max_value=%u bytes=%zu legacy_bytes=%zu\n",
         total, duplicates, empty, long_values, longest, s->entity_bytes,
         count * legacy_entity_bytes);
  return 0;
}

static int scene(const uint8_t *b, size_t n)
{
  struct scene_counts raw = {0};
  if (scene_lightmaps(b, n, &raw)) return -1;
  struct swat3_scn s;
  if (swat3_fmt_load_scn_bsp(b, n, &s)) {
    fputs("SCN loader rejected the scene\n", stderr);
    return -1;
  }
  struct scene_counts loaded = { .tail_bytes = s.lightmap_bytes };
  size_t nodes = s.nnodes;
  for (uint32_t m = 0; m <= s.nsubmodels; m++) {
    const struct swat3_scn_poly *polys = m ? s.submodels[m - 1].polys : s.polys;
    uint32_t count = m ? s.submodels[m - 1].npolys : s.npolys;
    loaded.faces += count;
    if (m) nodes += s.submodels[m - 1].nnodes;
    for (uint32_t i = 0; i < count; i++)
      loaded.mapped += polys[i].lightmap_rgb != NULL;
  }
  int rc = -1;
  if (raw.faces != loaded.faces || raw.mapped != loaded.mapped ||
      raw.tail_bytes != loaded.tail_bytes) {
    fprintf(stderr, "SCN lightmap mismatch (directory / loader): "
            "polygons %zu/%zu, mapped %zu/%zu, tail bytes %zu/%zu\n",
            raw.faces, loaded.faces, raw.mapped, loaded.mapped,
            raw.tail_bytes, loaded.tail_bytes);
    goto done;
  }
  printf("SCENE entities=%" PRIu32 " polygons=%zu lightmapped=%zu tail_bytes=%zu\n",
         s.nentities, raw.faces, raw.mapped, raw.tail_bytes);
  printf("BSP nodes=%zu\n", nodes);
  rc = scene_entities(b, n, &s);
  if (rc)
    fputs("SCN entity mismatch (raw records / loader)\n", stderr);
done:
  swat3_fmt_free_scn(&s);
  return rc;
}

static int cube_cell_map(const uint8_t *b, size_t n)
{
  struct swat3_ccm ccm;
  if (swat3_fmt_load_ccm(b, n, &ccm))
    return -1;
  size_t assigned = 0;
  for (size_t i = 0; i < ccm.ncubes; i++) {
    struct swat3_ccm_cube cube;
    if (swat3_ccm_get_cube(&ccm, i, &cube))
      return -1;
    assigned += cube.cell_idx != -1;
  }
  printf("CCM cubes=%zu assigned=%zu\n", ccm.ncubes, assigned);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc != 2) return 2;
  FILE *f = fopen(argv[1], "rb");
  if (!f) return 2;
  if (fseek(f, 0, SEEK_END)) {
    fclose(f);
    return 2;
  }
  long end = ftell(f);
  if (end < 4 || end > 256L * 1024 * 1024) {
    fclose(f);
    return 2;
  }
  rewind(f);
  size_t n = (size_t)end;
  uint8_t *b = malloc(n);
  if (!b) {
    fclose(f);
    return 2;
  }
  size_t got = fread(b, 1, n, f);
  fclose(f);
  int rc = -1;
  if (got == n) {
    if (!memcmp(b, "NCSM", 4))
      rc = scene(b, n);
    else if (n >= 12 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "AVI ", 4) &&
             u32(b + 4) >= 4 && u32(b + 4) <= n - 8) {
      int streams = riff(b + 12, u32(b + 4) - 4, AVI_ROOT);
      rc = streams >= 1 ? 0 : 1;
    } else
      rc = cube_cell_map(b, n);
  }
  free(b);
  return rc ? 1 : 0;
}
