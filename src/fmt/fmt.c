/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fmt: clean-room binary and text asset readers per docs/formats/. */
#include "fmt/fmt.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *swat3_fmt_component(void)
{
  return "fmt";
}

static uint16_t rd16(const uint8_t *p)
{
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static int16_t rds16(const uint8_t *p)
{
  return (int16_t)rd16(p);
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

static float rdf32(const uint8_t *p)
{
  uint32_t u = rd32(p);
  float f;
  memcpy(&f, &u, sizeof f);
  return f;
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

static char *dup_slice(const char *s, size_t n)
{
  char *p = malloc(n + 1u);
  if (!p)
    return NULL;
  if (n > 0)
    memcpy(p, s, n);
  p[n] = '\0';
  return p;
}

/* ---- FMT-2: .dat / .sse structured text --------------------------------- */

static int is_ws(char c)
{
  return c == ' ' || c == '\t' || c == '\r';
}

static int push_dat_row(struct swat3_dat_table *t, const char *block,
                        char **toks, int ntoks)
{
  if (t->nrows == t->cap) {
    size_t ncap = t->cap ? t->cap * 2u : 64u;
    struct swat3_dat_row *nr = realloc(t->rows, ncap * sizeof *nr);
    if (!nr)
      return -1;
    t->rows = nr;
    t->cap = ncap;
  }
  struct swat3_dat_row *r = &t->rows[t->nrows++];
  memset(r, 0, sizeof *r);
  snprintf(r->block, sizeof r->block, "%s", block ? block : "");
  r->ncols = ntoks;
  for (int i = 0; i < ntoks; i++)
    r->cols[i] = toks[i];
  return 0;
}

int swat3_fmt_parse_dat(const char *text, size_t len, struct swat3_dat_table *out)
{
  if (!text || !out)
    return -1;
  memset(out, 0, sizeof *out);

  char cur_block[32] = "";
  char pending_block[32] = "";
  int depth = 0;

  size_t pos = 0;
  while (pos < len) {
    size_t eol = pos;
    while (eol < len && text[eol] != '\n')
      eol++;
    /* Strip // comments (outside quotes) */
    size_t line_end = eol;
    int in_q = 0;
    for (size_t i = pos; i < eol; i++) {
      if (text[i] == '"')
        in_q = !in_q;
      else if (!in_q && i + 1 < eol && text[i] == '/' && text[i + 1] == '/') {
        line_end = i;
        break;
      }
    }

    size_t i = pos;
    char *toks[SWAT3_DAT_MAX_COLS];
    int ntoks = 0;
    while (i < line_end) {
      while (i < line_end && is_ws(text[i]))
        i++;
      if (i >= line_end)
        break;
      if (text[i] == '{') {
        if (depth == 0 && pending_block[0])
          snprintf(cur_block, sizeof cur_block, "%s", pending_block);
        depth++;
        i++;
        continue;
      }
      if (text[i] == '}') {
        if (depth > 0)
          depth--;
        if (depth == 0) {
          cur_block[0] = '\0';
          pending_block[0] = '\0';
        }
        i++;
        continue;
      }
      const char *ts = NULL;
      size_t tl = 0;
      if (text[i] == '"') {
        i++;
        ts = text + i;
        while (i < line_end && text[i] != '"')
          i++;
        tl = (size_t)((text + i) - ts);
        if (i < line_end && text[i] == '"')
          i++;
      } else if (text[i] == '(') {
        ts = text + i;
        int pdepth = 0;
        while (i < line_end) {
          if (text[i] == '(')
            pdepth++;
          else if (text[i] == ')') {
            pdepth--;
            if (pdepth <= 0) {
              i++;
              break;
            }
          }
          i++;
        }
        tl = (size_t)((text + i) - ts);
      } else {
        ts = text + i;
        while (i < line_end && !is_ws(text[i]) &&
               text[i] != '{' && text[i] != '}')
          i++;
        tl = (size_t)((text + i) - ts);
      }
      if (depth == 0) {
        size_t cl = tl < sizeof(pending_block) - 1u ? tl : sizeof(pending_block) - 1u;
        memcpy(pending_block, ts, cl);
        pending_block[cl] = '\0';
      } else if (ntoks < SWAT3_DAT_MAX_COLS) {
        char *dup = dup_slice(ts, tl);
        if (!dup) {
          for (int k = 0; k < ntoks; k++)
            free(toks[k]);
          swat3_fmt_free_dat(out);
          return -1;
        }
        toks[ntoks++] = dup;
      }
    }

    if (ntoks > 0) {
      if (push_dat_row(out, cur_block, toks, ntoks) != 0) {
        for (int k = 0; k < ntoks; k++)
          free(toks[k]);
        swat3_fmt_free_dat(out);
        return -1;
      }
    }
    pos = (eol < len) ? eol + 1u : len;
  }
  return 0;
}

void swat3_fmt_free_dat(struct swat3_dat_table *t)
{
  if (!t)
    return;
  for (size_t i = 0; i < t->nrows; i++) {
    for (int c = 0; c < t->rows[i].ncols; c++)
      free(t->rows[i].cols[c]);
  }
  free(t->rows);
  memset(t, 0, sizeof *t);
}

int swat3_fmt_parse_sse(const char *text, size_t len, const char *filename_hint,
                        struct swat3_sse_info *out)
{
  if (!text || !out)
    return -1;
  memset(out, 0, sizeof *out);

  if (filename_hint && *filename_hint) {
    const char *b = filename_hint;
    for (const char *p = filename_hint; *p; p++) {
      if (*p == '/' || *p == '\\')
        b = p + 1;
    }
    size_t bl = strlen(b);
    if (bl > 4 && b[bl - 4] == '.')
      bl -= 4;
    if (bl >= sizeof out->title)
      bl = sizeof(out->title) - 1u;
    memcpy(out->title, b, bl);
    out->title[bl] = '\0';
  }

  int in_desc = 0;
  size_t desc_len = 0;
  size_t pos = 0;
  while (pos < len) {
    size_t eol = pos;
    while (eol < len && text[eol] != '\n')
      eol++;
    size_t s = pos, e = eol;
    while (s < e && is_ws(text[s]))
      s++;
    while (e > s && is_ws(text[e - 1]))
      e--;

    size_t ll = e - s;
    if (ll >= 2 && text[s] == '/' && text[s + 1] == '/') {
      pos = (eol < len) ? eol + 1u : len;
      continue;
    }
    if (ll > 0 && (text[s] == '{' || text[s] == '}')) {
      in_desc = 0;
      pos = (eol < len) ? eol + 1u : len;
      continue;
    }
    if (ll >= 2 && text[s] == '[' && text[e - 1] == ']') {
      in_desc = (ll == 10 &&
                 ch_lo(text[s + 1]) == 'f' && ch_lo(text[s + 2]) == 'u' &&
                 ch_lo(text[s + 5]) == 'd');
      pos = (eol < len) ? eol + 1u : len;
      continue;
    }
    if (in_desc) {
      if (ll > 0 && desc_len + ll + 2u < sizeof out->full_desc) {
        if (desc_len > 0)
          out->full_desc[desc_len++] = '\n';
        memcpy(out->full_desc + desc_len, text + s, ll);
        desc_len += ll;
        out->full_desc[desc_len] = '\0';
      }
    } else if (ll > 7) {
      /* Key value pairs like MapName missiona / ShortName A */
      size_t k = s;
      while (k < e && !is_ws(text[k]))
        k++;
      size_t kl = k - s;
      while (k < e && is_ws(text[k]))
        k++;
      if (k < e && text[k] == '"') {
        k++;
        if (e > k && text[e - 1] == '"')
          e--;
      }
      size_t vl = e - k;
      char key[32];
      if (kl < sizeof key) {
        memcpy(key, text + s, kl);
        key[kl] = '\0';
        if (ascii_ieq(key, "MapName")) {
          size_t cl = vl < sizeof(out->map_name) - 1u ? vl : sizeof(out->map_name) - 1u;
          memcpy(out->map_name, text + k, cl);
          out->map_name[cl] = '\0';
        } else if (ascii_ieq(key, "ShortName")) {
          size_t cl = vl < sizeof(out->short_name) - 1u ? vl : sizeof(out->short_name) - 1u;
          memcpy(out->short_name, text + k, cl);
          out->short_name[cl] = '\0';
        }
      }
    }
    pos = (eol < len) ? eol + 1u : len;
  }
  return 0;
}

/* ---- FMT-3: .bmp / .tga images -> 0xRRGGBBAA ---------------------------- */

static uint32_t apply_colorkey(uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                               int ck_mode)
{
  if (ck_mode != 0) {
    if ((r >= 250 && g <= 5 && b >= 250) || (r <= 5 && g >= 250 && b >= 250))
      a = 0;
    else if (ck_mode == 2 && r <= 8 && g <= 8 && b <= 8)
      a = 0;
  }
  return ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) |
         (uint32_t)a;
}

int swat3_fmt_load_bmp(const uint8_t *buf, size_t len, int colorkey_transparent,
                       struct swat3_image *out)
{
  if (!buf || !out || len < 26 || buf[0] != 0x42 || buf[1] != 0x4d)
    return -1;
  memset(out, 0, sizeof *out);

  uint32_t bf_off = rd32(buf + 10);
  uint32_t dib_sz = rd32(buf + 14);
  int32_t w_s = 0, h_s = 0;
  uint16_t bpp = 0;
  uint32_t comp = 0, clr_used = 0;

  if (dib_sz == 12) {
    w_s = (int32_t)rd16(buf + 18);
    h_s = (int32_t)rd16(buf + 20);
    bpp = rd16(buf + 24);
  } else if (dib_sz >= 40 && len >= 54) {
    w_s = rds32(buf + 18);
    h_s = rds32(buf + 22);
    bpp = rd16(buf + 28);
    comp = rd32(buf + 30);
    clr_used = rd32(buf + 46);
  } else {
    return -1;
  }

  int top_down = 0;
  if (h_s < 0) {
    top_down = 1;
    h_s = -h_s;
  }
  if (w_s <= 0 || h_s <= 0 || w_s > 8192 || h_s > 8192)
    return -1;
  unsigned w = (unsigned)w_s, h = (unsigned)h_s;

  uint8_t pal[256][4];
  memset(pal, 0, sizeof pal);
  if (bpp <= 8) {
    size_t pal_off = 14u + dib_sz;
    uint32_t nclr = clr_used ? clr_used : (1u << bpp);
    if (nclr > 256u)
      nclr = 256u;
    size_t step = (dib_sz == 12) ? 3u : 4u;
    for (uint32_t i = 0; i < nclr && pal_off + step <= len; i++, pal_off += step) {
      pal[i][2] = buf[pal_off + 0];
      pal[i][1] = buf[pal_off + 1];
      pal[i][0] = buf[pal_off + 2];
      pal[i][3] = 255;
    }
  }

  if (bf_off >= len)
    return -1;
  uint32_t *px = calloc((size_t)w * h, sizeof *px);
  if (!px)
    return -1;

  if (bpp == 8 && comp == 1) {
    /* BI_RLE8 */
    size_t p = bf_off;
    unsigned x = 0, y = 0;
    while (p + 2 <= len && y < h) {
      uint8_t c0 = buf[p++], c1 = buf[p++];
      if (c0 > 0) {
        unsigned dy = top_down ? y : (h - 1u - y);
        for (uint8_t k = 0; k < c0 && x < w; k++, x++) {
          px[(size_t)dy * w + x] = apply_colorkey(
              pal[c1][0], pal[c1][1], pal[c1][2], 255, colorkey_transparent);
        }
      } else if (c1 == 0) {
        x = 0;
        y++;
      } else if (c1 == 1) {
        break;
      } else if (c1 == 2) {
        if (p + 2 > len)
          break;
        x += buf[p++];
        y += buf[p++];
      } else {
        unsigned dy = top_down ? y : (h - 1u - y);
        for (uint8_t k = 0; k < c1 && p < len; k++, p++) {
          uint8_t idx = buf[p];
          if (x < w)
            px[(size_t)dy * w + x] = apply_colorkey(
                pal[idx][0], pal[idx][1], pal[idx][2], 255, colorkey_transparent);
          x++;
        }
        if (c1 & 1u)
          p++;
      }
    }
  } else if (comp == 0 || (comp == 3 && (bpp == 16 || bpp == 32))) {
    size_t row_bits = (size_t)w * bpp;
    size_t stride = ((row_bits + 31u) / 32u) * 4u;
    if (bf_off + stride * h > len) {
      free(px);
      return -1;
    }
    uint32_t rmask = 0x7c00u, gmask = 0x03e0u, bmask = 0x001fu;
    if (comp == 3 && bpp == 16 && 14u + dib_sz + 12u <= len) {
      rmask = rd32(buf + 54);
      gmask = rd32(buf + 58);
      bmask = rd32(buf + 62);
    }
    for (unsigned sy = 0; sy < h; sy++) {
      unsigned dy = top_down ? sy : (h - 1u - sy);
      const uint8_t *sr = buf + bf_off + (size_t)sy * stride;
      uint32_t *dr = px + (size_t)dy * w;
      for (unsigned x = 0; x < w; x++) {
        uint8_t r = 0, g = 0, b = 0, a = 255;
        if (bpp == 8) {
          uint8_t idx = sr[x];
          r = pal[idx][0]; g = pal[idx][1]; b = pal[idx][2];
        } else if (bpp == 4) {
          uint8_t idx = (x & 1u) ? (sr[x >> 1] & 0x0fu) : (sr[x >> 1] >> 4);
          r = pal[idx][0]; g = pal[idx][1]; b = pal[idx][2];
        } else if (bpp == 1) {
          uint8_t idx = (sr[x >> 3] >> (7u - (x & 7u))) & 1u;
          r = pal[idx][0]; g = pal[idx][1]; b = pal[idx][2];
        } else if (bpp == 16) {
          uint16_t v = rd16(sr + x * 2u);
          if (gmask == 0x07e0u || rmask == 0xf800u) {
            r = (uint8_t)(((v >> 11) & 0x1fu) * 255u / 31u);
            g = (uint8_t)(((v >> 5) & 0x3fu) * 255u / 63u);
            b = (uint8_t)((v & 0x1fu) * 255u / 31u);
          } else {
            r = (uint8_t)(((v >> 10) & 0x1fu) * 255u / 31u);
            g = (uint8_t)(((v >> 5) & 0x1fu) * 255u / 31u);
            b = (uint8_t)((v & 0x1fu) * 255u / 31u);
          }
          (void)bmask;
        } else if (bpp == 24) {
          b = sr[x * 3u + 0];
          g = sr[x * 3u + 1];
          r = sr[x * 3u + 2];
        } else if (bpp == 32) {
          b = sr[x * 4u + 0];
          g = sr[x * 4u + 1];
          r = sr[x * 4u + 2];
          a = sr[x * 4u + 3] ? sr[x * 4u + 3] : 255;
        } else {
          free(px);
          return -1;
        }
        dr[x] = apply_colorkey(r, g, b, a, colorkey_transparent);
      }
    }
  } else {
    free(px);
    return -1;
  }

  out->w = w;
  out->h = h;
  out->px = px;
  return 0;
}

int swat3_fmt_load_tga(const uint8_t *buf, size_t len, struct swat3_image *out)
{
  if (!buf || !out || len < 18)
    return -1;
  memset(out, 0, sizeof *out);

  uint8_t id_len = buf[0];
  uint8_t cmap_type = buf[1];
  uint8_t img_type = buf[2];
  unsigned w = rd16(buf + 12);
  unsigned h = rd16(buf + 14);
  uint8_t bpp = buf[16];
  uint8_t desc = buf[17];

  if (cmap_type != 0 || (img_type != 2 && img_type != 10) ||
      (bpp != 24 && bpp != 32) || w == 0 || h == 0 || w > 8192 || h > 8192)
    return -1;

  size_t p = 18u + id_len;
  if (p >= len)
    return -1;
  size_t bytes_pp = bpp / 8u;
  int top_down = (desc & 0x20u) != 0;

  uint32_t *px = calloc((size_t)w * h, sizeof *px);
  if (!px)
    return -1;

  size_t total = (size_t)w * h;
  size_t idx = 0;
  if (img_type == 2) {
    if (p + total * bytes_pp > len) {
      free(px);
      return -1;
    }
    for (; idx < total; idx++, p += bytes_pp) {
      unsigned sy = (unsigned)(idx / w), sx = (unsigned)(idx % w);
      unsigned dy = top_down ? sy : (h - 1u - sy);
      uint8_t b = buf[p + 0], g = buf[p + 1], r = buf[p + 2];
      uint8_t a = (bytes_pp == 4) ? buf[p + 3] : 255;
      px[(size_t)dy * w + sx] = ((uint32_t)r << 24) | ((uint32_t)g << 16) |
                                ((uint32_t)b << 8) | (uint32_t)a;
    }
  } else {
    while (idx < total && p < len) {
      uint8_t hdr = buf[p++];
      unsigned cnt = (hdr & 0x7fu) + 1u;
      if (hdr & 0x80u) {
        if (p + bytes_pp > len)
          break;
        uint8_t b = buf[p + 0], g = buf[p + 1], r = buf[p + 2];
        uint8_t a = (bytes_pp == 4) ? buf[p + 3] : 255;
        p += bytes_pp;
        uint32_t col = ((uint32_t)r << 24) | ((uint32_t)g << 16) |
                       ((uint32_t)b << 8) | (uint32_t)a;
        for (unsigned k = 0; k < cnt && idx < total; k++, idx++) {
          unsigned sy = (unsigned)(idx / w), sx = (unsigned)(idx % w);
          unsigned dy = top_down ? sy : (h - 1u - sy);
          px[(size_t)dy * w + sx] = col;
        }
      } else {
        for (unsigned k = 0; k < cnt && idx < total && p + bytes_pp <= len;
             k++, idx++, p += bytes_pp) {
          unsigned sy = (unsigned)(idx / w), sx = (unsigned)(idx % w);
          unsigned dy = top_down ? sy : (h - 1u - sy);
          uint8_t b = buf[p + 0], g = buf[p + 1], r = buf[p + 2];
          uint8_t a = (bytes_pp == 4) ? buf[p + 3] : 255;
          px[(size_t)dy * w + sx] = ((uint32_t)r << 24) | ((uint32_t)g << 16) |
                                    ((uint32_t)b << 8) | (uint32_t)a;
        }
      }
    }
  }

  out->w = w;
  out->h = h;
  out->px = px;
  return 0;
}

int swat3_fmt_load_image(const uint8_t *buf, size_t len, int colorkey_transparent,
                         struct swat3_image *out)
{
  if (!buf || len < 18)
    return -1;
  if (buf[0] == 0x42 && buf[1] == 0x4d)
    return swat3_fmt_load_bmp(buf, len, colorkey_transparent, out);
  return swat3_fmt_load_tga(buf, len, out);
}

void swat3_fmt_free_image(struct swat3_image *img)
{
  if (!img)
    return;
  free(img->px);
  memset(img, 0, sizeof *img);
}

/* ---- FMT-3: WAL indexed mips and JASC JBF thumbnail caches ------------- */

int swat3_fmt_load_wal(const uint8_t *buf, size_t len, struct swat3_wal *out)
{
  if (!out) return -1;
  *out = (struct swat3_wal){0};
  size_t end = 100;
  if (!buf || len < end) return -1;
  struct swat3_wal wal = {0};
  memcpy(wal.name, buf, 32);
  memcpy(wal.next_name, buf + 56, 32);
  wal.flags = rd32(buf + 88);
  wal.contents = rd32(buf + 92);
  wal.value = rd32(buf + 96);
  uint32_t w = rd32(buf + 32), h = rd32(buf + 36);
  for (size_t i = 0; i < SWAT3_WAL_MIP_LEVELS; i++, w >>= 1, h >>= 1) {
    size_t offset = rd32(buf + 40 + 4 * i);
    if (!w || !h || offset < end || offset > len || w > (len - offset) / h)
      return -1;
    wal.mips[i] = (struct swat3_wal_mip){ w, h, buf + offset };
    end = offset + (size_t)w * h;
  }
  *out = wal;
  return 0;
}

/* JBF uses count bytes with the high bit selecting a repeated value. */
static int jbf_packets(const uint8_t *src, size_t len, uint8_t *dst,
                       size_t size, size_t *used)
{
  size_t at = 0, written = 0;
  while (written < size) {
    if (at == len) return -1;
    unsigned control = src[at++];
    size_t count = control & 127u;
    size_t payload = control & 128u ? 1 : count;
    if (!count || count > size - written || payload > len - at) return -1;
    if (dst) {
      if (control & 128u) memset(dst + written, src[at], count);
      else memcpy(dst + written, src + at, count);
    }
    written += count;
    at += payload;
  }
  *used = at;
  return 0;
}

int swat3_fmt_load_jbf(const uint8_t *buf, size_t len, struct swat3_jbf *out)
{
  enum { HEADER = 1024, DIRECTORY = 23, ENTRY_HEADER = 64 };
  if (!out) return -1;
  *out = (struct swat3_jbf){0};
  if (!buf || len < HEADER || memcmp(buf, "JASC BROWS FILE", 16) ||
      rd16(buf + 16) != 1 || buf[18] != 3 ||
      !memchr(buf + DIRECTORY, 0, HEADER - DIRECTORY))
    return -1;
  size_t n = rd32(buf + 19);
  if (n > (len - HEADER) / (4 + ENTRY_HEADER + 1 + 2) ||
      n > SIZE_MAX / sizeof(struct swat3_jbf_entry)) return -1;
  struct swat3_jbf_entry *entries = n ? calloc(n, sizeof *entries) : NULL;
  if (n && !entries) return -1;
  size_t at = HEADER;
  for (size_t i = 0; i < n; i++) {
    if (len - at < 4 + ENTRY_HEADER) goto fail;
    uint32_t name_len = rd32(buf + at);
    at += 4;
    if (!name_len || name_len > len - at - ENTRY_HEADER ||
        memchr(buf + at, 0, name_len)) goto fail;
    const char *name = (const char *)(buf + at);
    const uint8_t *meta = buf + at + name_len;
    const uint8_t *dib = meta + 24;
    uint32_t w = rd32(dib + 4), h = rd32(dib + 8);
    uint32_t size = rd32(dib + 20);
    if (rd32(dib) != 40 || !w || !h || w > INT32_MAX || h > INT32_MAX ||
        rd16(dib + 12) != 1 || rd16(dib + 14) != 8 || rd32(dib + 16) != 0)
      goto fail;
    size_t stride = ((size_t)w + 3u) & ~(size_t)3u;
    if (stride > size / h || stride * h != size) goto fail;
    at += name_len + ENTRY_HEADER;
    size_t packed;
    if (jbf_packets(buf + at, len - at, NULL, size, &packed)) goto fail;
    entries[i] = (struct swat3_jbf_entry){
      .name = name, .name_len = name_len,
      .source_w = rd32(meta), .source_h = rd32(meta + 4),
      .source_bits = rd32(meta + 8), .source_bytes = rd32(meta + 12),
      .timestamp = rd32(meta + 16), .ordinal = rd32(meta + 20),
      .w = w, .h = h, .stride = stride, .image_bytes = size,
      .packed = buf + at, .packed_bytes = packed
    };
    at += packed;
  }
  if (at != len) goto fail;
  *out = (struct swat3_jbf){ (const char *)(buf + DIRECTORY), entries, n };
  return 0;

fail:
  free(entries);
  return -1;
}

void swat3_fmt_free_jbf(struct swat3_jbf *cache)
{
  if (!cache) return;
  free(cache->entries);
  *cache = (struct swat3_jbf){0};
}

int swat3_fmt_unpack_jbf_thumbnail(const struct swat3_jbf_entry *entry,
                                  uint8_t *indices, size_t cap)
{
  size_t used;
  if (!entry || !entry->packed || !indices || !entry->image_bytes ||
      cap < entry->image_bytes ||
      jbf_packets(entry->packed, entry->packed_bytes, indices, entry->image_bytes, &used))
    return -1;
  return used == entry->packed_bytes ? 0 : -1;
}

/* ---- FMT-4: .ccm Cube Cell Map for AI navigation ------------------------ */

enum { CCM_CUBE_BYTES = 72, CCM_TRAILER_BYTES = 4 };

int swat3_fmt_load_ccm(const uint8_t *buf, size_t len, struct swat3_ccm *out)
{
  if (!out)
    return -1;
  *out = (struct swat3_ccm){0};
  if (!buf || len < CCM_TRAILER_BYTES)
    return -1;
  size_t bytes = len - CCM_TRAILER_BYTES;
  if (bytes % CCM_CUBE_BYTES || rd32(buf + bytes) != 0x3925348fu)
    return -1;
  *out = (struct swat3_ccm){ .data = buf, .ncubes = bytes / CCM_CUBE_BYTES };
  return 0;
}

int swat3_ccm_get_cube(const struct swat3_ccm *ccm, size_t index,
                      struct swat3_ccm_cube *out)
{
  if (!ccm || !ccm->data || !out || index >= ccm->ncubes)
    return -1;
  const uint8_t *p = ccm->data + index * CCM_CUBE_BYTES;
  memcpy(out->groups, p, sizeof out->groups);
  memcpy(out->bytes_2d, p + 0x2d, sizeof out->bytes_2d);
  out->cell_idx = rds16(p + 0x34);
  for (size_t i = 0; i < 3; i++) {
    out->words_36[i] = rd16(p + 0x36 + i * 2);
    out->words_3c[i] = rd32(p + 0x3c + i * 4);
  }
  return 0;
}

/* ---- FMT-4: .scn (NCSM v0x10d) 3D mission scenes ------------------------ */

static int decode_bsp_nodes(const uint8_t *data, uint32_t count,
                            uint32_t planes, uint32_t polys,
                            struct swat3_bsp_node *nodes)
{
  for (uint32_t i = 0; i < count; i++, data += 16u) {
    struct swat3_bsp_node *node = &nodes[i];
    node->plane_idx = rd16(data);
    node->word_02 = rd16(data + 2);
    uint16_t first = rd16(data + 4), second = rd16(data + 6);
    node->parent = rd16(data + 8);
    node->cell_idx = rd16(data + 10);
    node->word_0c = rd16(data + 12);
    node->word_0e = rd16(data + 14);
    if (i == 0) {
      if (node->parent != SWAT3_BSP_NO_INDEX)
        return -1;
    } else {
      if (node->parent >= i || node->parent == SWAT3_BSP_NO_INDEX)
        return -1;
      const struct swat3_bsp_node *parent = &nodes[node->parent];
      if (parent->plane_idx == SWAT3_BSP_NO_INDEX ||
          (parent->branch.first_child != i && parent->branch.second_child != i))
        return -1;
    }
    if (node->plane_idx == SWAT3_BSP_NO_INDEX) {
      if (first ? second == SWAT3_BSP_NO_INDEX || (uint32_t)second + first > polys
                : second != SWAT3_BSP_NO_INDEX)
        return -1;
      node->leaf.polygon_count = first;
      node->leaf.first_polygon = second;
    } else {
      if (node->plane_idx >= planes || first <= i || second <= i ||
          first >= count || second >= count || first == second ||
          first == SWAT3_BSP_NO_INDEX || second == SWAT3_BSP_NO_INDEX ||
          rd16(data + (size_t)(first - i) * 16u + 8u) != i ||
          rd16(data + (size_t)(second - i) * 16u + 8u) != i)
        return -1;
      node->branch.first_child = first;
      node->branch.second_child = second;
    }
  }
  return 0;
}

static int parse_bsp_model(const uint8_t *sec, size_t sec_len,
                           uint32_t *out_npolys, uint32_t *out_nplanes,
                           uint32_t *out_nverts, uint32_t *out_ncorners,
                           struct swat3_scn_poly **out_polys,
                           struct swat3_plane **out_planes,
                           struct swat3_vec3 **out_verts,
                           struct swat3_vec2 **out_uvs,
                           uint32_t **out_indices,
                           uint32_t **out_crgba,
                           struct swat3_vec3 *bmin, struct swat3_vec3 *bmax,
                           uint32_t *out_nnodes, struct swat3_bsp_node **out_nodes)
{
  if (sec_len < 40)
    return -1;
  uint32_t nverts   = rd32(sec + 0x04);
  uint32_t nuvs     = rd32(sec + 0x08);
  uint32_t ncorners = rd32(sec + 0x0c);
  uint32_t nplanes  = rd32(sec + 0x10);
  uint32_t nnodes   = rd32(sec + 0x14);
  uint32_t npolys   = rd32(sec + 0x18);

  if (npolys > 200000u || nverts > 500000u || nuvs > 1000000u ||
      ncorners > 1000000u || nplanes > 200000u || nnodes > 500000u ||
      (out_nodes && nnodes > SWAT3_BSP_NO_INDEX))
    return -1;

  struct swat3_scn_poly *polys = npolys ? calloc(npolys, sizeof *polys) : NULL;
  struct swat3_plane *planes   = nplanes ? calloc(nplanes, sizeof *planes) : NULL;
  struct swat3_vec3 *verts     = nverts ? calloc(nverts, sizeof *verts) : NULL;
  struct swat3_vec2 *uvs       = ncorners ? calloc(ncorners, sizeof *uvs) : NULL;
  uint32_t *indices            = ncorners ? calloc(ncorners, sizeof *indices) : NULL;
  uint32_t *crgba              = ncorners ? malloc(ncorners * sizeof *crgba) : NULL;
  struct swat3_bsp_node *nodes = NULL;

  if ((npolys && !polys) || (nplanes && !planes) || (nverts && !verts) ||
      (ncorners && (!uvs || !indices || !crgba)))
    goto fail;
  for (uint32_t i = 0; i < ncorners; i++)
    crgba[i] = 0xffffffffu;

  size_t o = 40u;
  for (uint32_t i = 0; i < npolys; i++) {
    if (o + 72u > sec_len)
      goto fail;
    const uint8_t *p = sec + o;
    struct swat3_scn_poly *dst = &polys[i];
    memcpy(dst->tex_name, p, 31u);
    dst->tex_name[31] = '\0';
    dst->u_off = rdf32(p + 0x20);
    dst->v_off = rdf32(p + 0x24);
    dst->flags = rd16(p + 0x28);
    dst->alpha = rd16(p + 0x2a);
    dst->lmap_w = rd16(p + 0x2c);
    dst->lmap_h = rd16(p + 0x2e);
    dst->tex_w = rd16(p + 0x30);
    dst->tex_h = rd16(p + 0x32);
    dst->first_corner = rd32(p + 0x34);
    dst->plane_idx = rd16(p + 0x38);
    dst->num_verts = rd16(p + 0x3a);
    uint32_t nstyles = rd32(p + 0x3c);
    dst->cell_id = rd32(p + 0x40);
    if (nstyles > 16u || dst->first_corner > ncorners ||
        dst->num_verts > ncorners - dst->first_corner)
      goto fail;
    size_t vc_bytes = (size_t)nstyles * dst->num_verts * 4u;
    if (o + 72u + vc_bytes > sec_len)
      goto fail;
    if (nstyles > 0 && dst->num_verts > 0) {
      const uint8_t *vc = p + 72u;
      uint32_t sr = 0, sg = 0, sb = 0, sa = 0;
      for (uint16_t v = 0; v < dst->num_verts; v++) {
        uint8_t r = vc[v * 4u + 0], g = vc[v * 4u + 1];
        uint8_t b = vc[v * 4u + 2], a = vc[v * 4u + 3];
        crgba[dst->first_corner + v] = ((uint32_t)r << 24) | ((uint32_t)g << 16) |
                                       ((uint32_t)b << 8) | (uint32_t)(a ? a : 255u);
        sr += r; sg += g; sb += b; sa += (a ? a : 255u);
      }
      dst->vcolor_rgba[0] = (uint8_t)(sr / dst->num_verts);
      dst->vcolor_rgba[1] = (uint8_t)(sg / dst->num_verts);
      dst->vcolor_rgba[2] = (uint8_t)(sb / dst->num_verts);
      dst->vcolor_rgba[3] = (uint8_t)(sa / dst->num_verts);
      dst->has_vcolor = 1;
    } else {
      dst->vcolor_rgba[0] = dst->vcolor_rgba[1] = dst->vcolor_rgba[2] = 220;
      dst->vcolor_rgba[3] = 255;
      dst->has_vcolor = 0;
    }
    o += 72u + vc_bytes;
  }

  size_t need_tail = (size_t)nnodes * 16u + (size_t)nplanes * 16u +
                     (size_t)nverts * 12u + (size_t)nuvs * 8u +
                     (size_t)ncorners * 8u;
  if (o + need_tail > sec_len)
    goto fail;

  if (out_nodes && nnodes) {
    nodes = malloc(nnodes * sizeof *nodes);
    if (!nodes || decode_bsp_nodes(sec + o, nnodes, nplanes, npolys, nodes))
      goto fail;
  }
  o += (size_t)nnodes * 16u;
  for (uint32_t i = 0; i < nplanes; i++, o += 16u) {
    planes[i].nx = rdf32(sec + o + 0);
    planes[i].ny = rdf32(sec + o + 4);
    planes[i].nz = rdf32(sec + o + 8);
    planes[i].dist = rdf32(sec + o + 12);
  }

  if (nverts > 0) {
    bmin->x = bmin->y = bmin->z = 1e30f;
    bmax->x = bmax->y = bmax->z = -1e30f;
  } else {
    memset(bmin, 0, sizeof *bmin);
    memset(bmax, 0, sizeof *bmax);
  }
  for (uint32_t i = 0; i < nverts; i++, o += 12u) {
    float x = rdf32(sec + o + 0), y = rdf32(sec + o + 4), z = rdf32(sec + o + 8);
    verts[i].x = x; verts[i].y = y; verts[i].z = z;
    if (x < bmin->x) bmin->x = x;
    if (y < bmin->y) bmin->y = y;
    if (z < bmin->z) bmin->z = z;
    if (x > bmax->x) bmax->x = x;
    if (y > bmax->y) bmax->y = y;
    if (z > bmax->z) bmax->z = z;
  }

  size_t uv_pool_off = o;
  o += (size_t)nuvs * 8u;

  for (uint32_t i = 0; i < ncorners; i++, o += 4u) {
    uint32_t vi = rd32(sec + o);
    if (vi >= nverts && nverts > 0)
      vi = 0;
    indices[i] = vi;
  }
  for (uint32_t i = 0; i < ncorners; i++, o += 4u) {
    uint32_t uvi = rd32(sec + o);
    if (uvi < nuvs) {
      uvs[i].u = rdf32(sec + uv_pool_off + (size_t)uvi * 8u + 0);
      uvs[i].v = rdf32(sec + uv_pool_off + (size_t)uvi * 8u + 4);
    }
  }

  *out_npolys = npolys;
  *out_nplanes = nplanes;
  *out_nverts = nverts;
  *out_ncorners = ncorners;
  *out_polys = polys;
  *out_planes = planes;
  *out_verts = verts;
  *out_uvs = uvs;
  *out_indices = indices;
  *out_crgba = crgba;
  *out_nnodes = nnodes;
  if (out_nodes)
    *out_nodes = nodes;
  return 0;

fail:
  free(polys); free(planes); free(verts); free(uvs); free(indices); free(crgba);
  free(nodes);
  return -1;
}

struct scn_lm_block { size_t offset, bytes; };

static int scn_lightmap_model(const uint8_t *tail, size_t len, size_t *at,
                              struct swat3_scn_poly *polys, uint32_t count,
                              struct scn_lm_block *blocks, uint32_t block_count,
                              uint32_t own_blocks)
{
  if (count > (len - *at) / 28u) return -1;
  const uint8_t *record = tail + *at;
  *at += (size_t)count * 28u;
  for (uint32_t b = 0; b < own_blocks; b++) {
    if (len - *at < 8u) return -1;
    size_t bytes = rd32(tail + *at);
    *at += 8u;
    if (bytes > len - *at) return -1;
    blocks[b] = (struct scn_lm_block){ *at, bytes };
    *at += bytes;
  }
  for (uint32_t p = 0; p < count; p++, record += 28u) {
    size_t off = rd32(record + 4);
    if (!off) continue;
    unsigned b = rd16(record + 8);
    size_t pixels = (size_t)polys[p].lmap_w * polys[p].lmap_h;
    if (b >= block_count || !pixels || off > blocks[b].bytes ||
        pixels > (blocks[b].bytes - off) / 3u ||
        !polys[p].tex_w || !polys[p].tex_h ||
        !isfinite(polys[p].u_off) || !isfinite(polys[p].v_off))
      return -1;
    polys[p].lightmap_rgb = tail + blocks[b].offset + off;
  }
  return 0;
}

static int scn_lightmaps(const uint8_t *buf, size_t len, size_t start,
                         struct swat3_scn *s)
{
  size_t links = rd32(buf + 0x3c);
  size_t bytes = len - start;
  uint32_t world_count = rd32(buf + 0x98u + 0x1c);
  if (bytes > 64u * 1024u * 1024u || links > bytes / 24u || world_count > 4096u)
    return -1;
  s->lightmap_data = malloc(bytes ? bytes : 1u);
  if (!s->lightmap_data) return -1;
  s->lightmap_bytes = bytes;
  memcpy(s->lightmap_data, buf + start, bytes);
  const uint8_t *tail = s->lightmap_data;
  struct scn_lm_block *world = world_count ? malloc(world_count * sizeof *world) : NULL;
  if (world_count && !world) return -1;
  size_t at = links * 24u;
  int rc = scn_lightmap_model(tail, bytes, &at, s->polys, s->npolys,
                              world, world_count, world_count);
  size_t model = rd32(buf + 0x1c);
  for (uint32_t m = 0; rc == 0 && m < s->nsubmodels; m++) {
    uint32_t count = rd32(buf + model + 0x1c);
    if (count > 4096u) {
      rc = -1;
      break;
    }
    /* Brushes without local blocks reference the world table. */
    struct scn_lm_block *blocks = count ? malloc(count * sizeof *blocks) : world;
    if (count && !blocks) {
      rc = -1;
      break;
    }
    rc = scn_lightmap_model(tail, bytes, &at, s->submodels[m].polys,
                           s->submodels[m].npolys, blocks,
                           count ? count : world_count, count);
    if (count) free(blocks);
    model += rd32(buf + model + 0x24);
  }
  free(world);
  return at == bytes ? rc : -1;
}

struct scn_entity_layout {
  size_t used, pairs, text;
};

/* A sizing pass validates the same records before the scene allocates storage. */
static int walk_scn_entities(const uint8_t *buf, size_t len, uint32_t count,
                             struct swat3_scn_entity *entities,
                             struct swat3_scn_kv *pairs, char *text,
                             struct scn_entity_layout *layout)
{
  size_t at = 0, npairs = 0, ntext = 0;
  for (uint32_t i = 0; i < count; i++) {
    if (len - at < 8u)
      return -1;
    uint32_t nkv = rd32(buf + at);
    if (nkv > 256u)
      return -1;
    if (entities) {
      entities[i].model_idx = rds32(buf + at + 4);
      entities[i].nkv = nkv;
      entities[i].kv = nkv ? pairs + npairs : NULL;
    }
    at += 8u;
    for (uint32_t p = 0; p < nkv; p++, npairs++) {
      if (len - at < 4u)
        return -1;
      uint16_t kl = rd16(buf + at), vl = rd16(buf + at + 2);
      at += 4u;
      if ((size_t)kl + vl > len - at)
        return -1;

      const uint8_t *key = buf + at, *val = key + kl;
      size_t kb = kl + (kl && key[kl - 1] != 0);
      size_t vb = vl + (!vl || val[vl - 1] != 0);
      if (kb + vb > SIZE_MAX - ntext)
        return -1;
      if (pairs) {
        char *key_out = text + ntext, *val_out = key_out + kb;
        pairs[npairs] = (struct swat3_scn_kv){
          .key = kl ? key_out : NULL, .val = val_out,
          .key_len = kl, .val_len = vl,
        };
        if (kl) {
          memcpy(key_out, key, kl);
          key_out[kb - 1] = '\0';
        }
        memcpy(val_out, val, vl);
        val_out[vb - 1] = '\0';
      }
      ntext += kb + vb;
      at += (size_t)kl + vl;
    }
  }
  *layout = (struct scn_entity_layout){ at, npairs, ntext };
  return 0;
}

static int load_scn_entities(const uint8_t *buf, size_t len, uint32_t count,
                             struct swat3_scn *scn, size_t *used)
{
  struct scn_entity_layout layout;
  if (walk_scn_entities(buf, len, count, NULL, NULL, NULL, &layout))
    return -1;
  *used = layout.used;
  if (!count)
    return 0;

  size_t esize = count * sizeof *scn->entities;
  size_t psize = layout.pairs * sizeof *scn->entity_kv;
  if (layout.text > SIZE_MAX - esize - psize)
    return -1;
  scn->entities = malloc(esize);
  if (!scn->entities)
    return -1;
  char *text = NULL;
  if (psize) {
    scn->entity_kv = malloc(psize + layout.text);
    if (!scn->entity_kv)
      return -1;
    text = (char *)scn->entity_kv + psize;
  }
  if (walk_scn_entities(buf, len, count, scn->entities, scn->entity_kv, text, &layout))
    return -1;
  scn->nentities = count;
  scn->entity_bytes = esize + psize + layout.text;
  return 0;
}

static int load_scn(const uint8_t *buf, size_t len, struct swat3_scn *out,
                    int decode_nodes)
{
  if (!buf || !out || len < 0xc0u)
    return -1;
  if (memcmp(buf, "NCSM", 4) != 0 || rd32(buf + 4) != 0x10du)
    return -1;
  memset(out, 0, sizeof *out);

  uint32_t geom_off = rd32(buf + 0x14);
  uint32_t geom_len = rd32(buf + 0xbc);
  if (geom_len == 0)
    geom_len = rd32(buf + 0x18);
  size_t lightmap_off = rd32(buf + 0x40);
  if (lightmap_off > len)
    return -1;
  size_t limit = lightmap_off ? lightmap_off : len;
  if (geom_off != 0x98u || geom_off > limit || geom_len > limit - geom_off)
    return -1;
  size_t model_end = (size_t)geom_off + geom_len;
  size_t sub_off = rd32(buf + 0x1c);
  size_t sub_len = rd32(buf + 0x20);
  if (sub_len) {
    if (sub_off < model_end || sub_off > limit || sub_len > limit - sub_off)
      return -1;
    model_end = sub_off + sub_len;
  }
  size_t ent_off = rd32(buf + 0x28);
  uint32_t nent = rd32(buf + 0x0c);
  /* Older synthetic fixtures only populated the primary count; real files
   * with a lightmap directory treat 0x0c as authoritative, so a zero count
   * (a scene without entities is valid) must not fall back to 0x30. */
  if (!nent && !lightmap_off) nent = rd32(buf + 0x30);
  if (!ent_off && !nent) ent_off = model_end;
  if (ent_off < model_end || ent_off > limit || nent > 16384u ||
      nent > (limit - ent_off) / 8u)
    return -1;

  if (parse_bsp_model(buf + geom_off, geom_len,
                      &out->npolys, &out->nplanes, &out->nverts, &out->ncorners,
                      &out->polys, &out->planes, &out->verts, &out->uvs,
                      &out->indices, &out->corner_rgba,
                      &out->bmin, &out->bmax,
                      &out->nnodes, decode_nodes ? &out->nodes : NULL) != 0)
    return -1;

  if (sub_len) {
    uint32_t count = 0;
    for (size_t c = sub_off; c < model_end; count++) {
      if (count == 4096u || model_end - c < 40u)
        goto fail;
      uint32_t ssz = rd32(buf + c + 0x24);
      if (ssz < 40u || ssz > model_end - c)
        goto fail;
      c += ssz;
    }
    out->submodels = calloc(count, sizeof *out->submodels);
    if (!out->submodels)
      goto fail;
    size_t cur = sub_off;
    for (uint32_t s = 0; s < count; s++) {
      uint32_t ssz = rd32(buf + cur + 0x24);
      struct swat3_scn_submodel *sm = &out->submodels[s];
      if (parse_bsp_model(buf + cur, ssz,
                          &sm->npolys, &sm->nplanes, &sm->nverts, &sm->ncorners,
                          &sm->polys, &sm->planes, &sm->verts, &sm->uvs,
                          &sm->indices, &sm->corner_rgba,
                          &sm->bmin, &sm->bmax,
                          &sm->nnodes, decode_nodes ? &sm->nodes : NULL) != 0)
        goto fail;
      cur += ssz;
      out->nsubmodels++;
    }
  }

  size_t entity_used;
  if (load_scn_entities(buf + ent_off, limit - ent_off, nent, out, &entity_used))
    goto fail;

  if (lightmap_off && (entity_used != limit - ent_off ||
                       scn_lightmaps(buf, len, lightmap_off, out) != 0))
    goto fail;
  return 0;
fail:
  swat3_fmt_free_scn(out);
  return -1;
}

int swat3_fmt_load_scn(const uint8_t *buf, size_t len, struct swat3_scn *out)
{
  return load_scn(buf, len, out, 0);
}

int swat3_fmt_load_scn_bsp(const uint8_t *buf, size_t len, struct swat3_scn *out)
{
  return load_scn(buf, len, out, 1);
}

void swat3_fmt_free_scn(struct swat3_scn *scn)
{
  if (!scn)
    return;
  free(scn->nodes);
  free(scn->polys);
  free(scn->planes);
  free(scn->verts);
  free(scn->uvs);
  free(scn->indices);
  free(scn->corner_rgba);
  for (uint32_t i = 0; i < scn->nsubmodels; i++) {
    free(scn->submodels[i].nodes);
    free(scn->submodels[i].polys);
    free(scn->submodels[i].planes);
    free(scn->submodels[i].verts);
    free(scn->submodels[i].uvs);
    free(scn->submodels[i].indices);
    free(scn->submodels[i].corner_rgba);
  }
  free(scn->submodels);
  free(scn->entity_kv);
  free(scn->entities);
  free(scn->lightmap_data);
  memset(scn, 0, sizeof *scn);
}

const char *swat3_scn_ent_get(const struct swat3_scn_entity *e, const char *key)
{
  if (!e || !key)
    return NULL;
  for (uint32_t i = 0; i < e->nkv; i++) {
    if (ascii_ieq(e->kv[i].key, key))
      return e->kv[i].val;
  }
  return NULL;
}

/* ---- FMT-5: .gsm (v0x405) 3D character & weapon meshes ------------------ */

struct mat34 {
  float m[3][4];
};

static void mat34_from_quat_pos(struct mat34 *out, float qx, float qy,
                                float qz, float qw, float px, float py, float pz)
{
  /* GSM stores the left-handed rotation convention. Our column-vector
   * matrix must use the conjugate (see docs/formats/model-gsm-gsa.md). */
  qx = -qx; qy = -qy; qz = -qz;
  float n2 = qx * qx + qy * qy + qz * qz + qw * qw;
  if (n2 > 1e-8f) {
    float inv = 1.0f / sqrtf(n2);
    qx *= inv; qy *= inv; qz *= inv; qw *= inv;
  } else {
    qx = qy = qz = 0.0f; qw = 1.0f;
  }
  float xx = qx * qx, yy = qy * qy, zz = qz * qz;
  float xy = qx * qy, xz = qx * qz, yz = qy * qz;
  float wx = qw * qx, wy = qw * qy, wz = qw * qz;

  out->m[0][0] = 1.0f - 2.0f * (yy + zz);
  out->m[0][1] = 2.0f * (xy - wz);
  out->m[0][2] = 2.0f * (xz + wy);
  out->m[0][3] = px;

  out->m[1][0] = 2.0f * (xy + wz);
  out->m[1][1] = 1.0f - 2.0f * (xx + zz);
  out->m[1][2] = 2.0f * (yz - wx);
  out->m[1][3] = py;

  out->m[2][0] = 2.0f * (xz - wy);
  out->m[2][1] = 2.0f * (yz + wx);
  out->m[2][2] = 1.0f - 2.0f * (xx + yy);
  out->m[2][3] = pz;
}

static void mat34_mul(struct mat34 *out, const struct mat34 *a, const struct mat34 *b)
{
  struct mat34 r;
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 3; j++) {
      r.m[i][j] = a->m[i][0] * b->m[0][j] +
                  a->m[i][1] * b->m[1][j] +
                  a->m[i][2] * b->m[2][j];
    }
    r.m[i][3] = a->m[i][0] * b->m[0][3] +
                a->m[i][1] * b->m[1][3] +
                a->m[i][2] * b->m[2][3] + a->m[i][3];
  }
  *out = r;
}

static struct swat3_vec3 mat34_xfm(const struct mat34 *m, struct swat3_vec3 v)
{
  struct swat3_vec3 r;
  r.x = m->m[0][0] * v.x + m->m[0][1] * v.y + m->m[0][2] * v.z + m->m[0][3];
  r.y = m->m[1][0] * v.x + m->m[1][1] * v.y + m->m[1][2] * v.z + m->m[1][3];
  r.z = m->m[2][0] * v.x + m->m[2][1] * v.y + m->m[2][2] * v.z + m->m[2][3];
  return r;
}

/* Sequential, parent-first skeletons used by the published exporter. Reject
 * unsupported IDs/hierarchies instead of silently assigning the wrong bone. */
static int read_bones(const uint8_t *buf, size_t len, size_t *offset,
                       struct swat3_bone *bones, uint32_t count)
{
  size_t o = *offset;
  for (uint32_t i = 0; i < count; i++) {
    if (o > len || len-o < 4 || rd16(buf+o) != i) return -1;
    uint16_t nl = rd16(buf+o+2); o += 4;
    if (len-o < (size_t)nl+30 || nl >= sizeof bones[i].name) return -1;
    memcpy(bones[i].name, buf+o, nl); o += nl;
    bones[i].parent = rds16(buf+o); o += 2;
    if (bones[i].parent < -1 || bones[i].parent >= (int)i) return -1;
    float v[7];
    for (int k=0;k<7;k++,o+=4) {
      v[k]=rdf32(buf+o); if(!isfinite(v[k]))return -1;
    }
    bones[i].pos=(struct swat3_vec3){v[0],v[1],v[2]};
    memcpy(bones[i].quat,v+3,sizeof bones[i].quat);
  }
  *offset=o; return 0;
}

int swat3_fmt_load_gsm(const uint8_t *buf, size_t len, struct swat3_gsm *out)
{
  static const uint8_t gsm_guid[16] = {
    0x72,0xf6,0x63,0x1e,0x5e,0x47,0xd2,0x11,
    0x87,0x99,0x00,0x20,0xaf,0xe6,0x36,0xee
  };
  if (!buf || !out || len < 32)
    return -1;
  if (memcmp(buf, gsm_guid, 16) != 0 || rd16(buf + 16) != 0x0405u)
    return -1;
  memset(out, 0, sizeof *out);

  size_t o = 22u;
  if (o + 2u > len)
    return -1;
  uint16_t rlen = rd16(buf + o);
  o += 2u;
  if (o + rlen + 4u > len)
    return -1;
  size_t cr = rlen < sizeof(out->root_name) - 1u ? rlen : sizeof(out->root_name) - 1u;
  memcpy(out->root_name, buf + o, cr);
  out->root_name[cr] = '\0';
  o += rlen;

  uint32_t nbones = rd16(buf + o);
  o += 2u;
  if (nbones == 0 || nbones > 256u)
    return -1;
  out->nbones = nbones;

  struct mat34 *bworld = calloc(nbones, sizeof *bworld);
  out->bones = calloc(nbones, sizeof *out->bones);
  if (!bworld || !out->bones) {
    free(bworld); swat3_fmt_free_gsm(out);
    return -1;
  }
  if (rd16(buf+18)!=1 || read_bones(buf,len,&o,out->bones,nbones)) {
    free(bworld); swat3_fmt_free_gsm(out); return -1;
  }
  for (uint32_t i = 0; i < nbones; i++) {
    const struct swat3_bone *b=&out->bones[i];
    int16_t par=b->parent;
    struct mat34 loc;
    mat34_from_quat_pos(&loc,b->quat[0],b->quat[1],b->quat[2],b->quat[3],
                         b->pos.x,b->pos.y,b->pos.z);
    if (par >= 0 && (uint32_t)par < i)
      mat34_mul(&bworld[i], &bworld[par], &loc);
    else
      bworld[i] = loc;
  }

  /* Rigid bone vertex range table */
  uint16_t *vbone = NULL;
  uint32_t vbone_cap = 0;
  uint32_t sum_v = 0;
  if(o+2>len)goto gsm_fail;
  o+=2; /* advertised assignment count; blended meshes can end early */
  while (o + 8u <= len) {
    uint16_t bid = rd16(buf + o);
    uint16_t vst = rd16(buf + o + 2);
    uint32_t vcnt = rd32(buf + o + 4);
    if (bid == 0xeeeeu) {
      o += 8u;
      break;
    }
    if (bid >= nbones || vst != sum_v || vcnt > 65535u)
      break;
    if (sum_v + vcnt > vbone_cap) {
      uint32_t ncap = (sum_v + vcnt) + 256u;
      uint16_t *nb = realloc(vbone, ncap * sizeof *nb);
      if (!nb) {
        free(vbone);
        free(bworld);
        swat3_fmt_free_gsm(out);
        return -1;
      }
      vbone = nb;
      vbone_cap = ncap;
    }
    for (uint32_t k = 0; k < vcnt; k++)
      vbone[sum_v + k] = bid;
    sum_v += vcnt;
    o += 8u;
  }

  if (o + 2u > len)
    goto gsm_fail;
  uint16_t nr = rd16(buf + o);
  o += 2u;
  if (o + (size_t)nr * 12u + 6u > len)
    goto gsm_fail;

  size_t rigid_off = o;
  o += (size_t)nr * 12u;
  uint16_t nblend = rd16(buf + o);
  uint32_t bsz = rd32(buf + o + 2);
  o += 6u;
  if (o + bsz > len)
    goto gsm_fail;
  size_t blend_off = o;
  o += bsz;

  uint32_t total_pos = (uint32_t)nr + (uint32_t)nblend;
  if (total_pos == 0 || total_pos > 65535u)
    goto gsm_fail;
  out->npos = total_pos;
  out->nrigid = nr;
  out->local_pos = calloc(nr,sizeof *out->local_pos);
  out->vertex_bone = calloc(nr,sizeof *out->vertex_bone);
  out->blend_stream = malloc(bsz ? bsz : 1);
  out->blend_size = bsz;
  out->pos = calloc(total_pos, sizeof *out->pos);
  if (!out->pos || !out->local_pos || !out->vertex_bone || !out->blend_stream || sum_v!=nr)
    goto gsm_fail;
  memcpy(out->blend_stream,buf+blend_off,bsz);

  for (uint16_t i = 0; i < nr; i++) {
    struct swat3_vec3 lp = {
      rdf32(buf + rigid_off + (size_t)i * 12u + 0),
      rdf32(buf + rigid_off + (size_t)i * 12u + 4),
      rdf32(buf + rigid_off + (size_t)i * 12u + 8)
    };
    uint16_t bid = (i < sum_v && vbone) ? vbone[i] : 0;
    if(!isfinite(lp.x)||!isfinite(lp.y)||!isfinite(lp.z))goto gsm_fail;
    out->local_pos[i]=lp; out->vertex_bone[i]=bid;
    out->pos[i] = mat34_xfm(&bworld[bid], lp);
  }

  size_t bp = blend_off;
  for (uint16_t i = 0; i < nblend; i++) {
    if (bp + 2u > blend_off + bsz)
      goto gsm_fail;
    uint16_t nw = rd16(buf + bp);
    bp += 2u;
    if (bp + (size_t)nw * 6u > blend_off + bsz)
      goto gsm_fail;
    struct swat3_vec3 acc = { 0.0f, 0.0f, 0.0f };
    for (uint16_t w = 0; w < nw; w++, bp += 6u) {
      uint16_t ridx = rd16(buf + bp);
      float wt = rdf32(buf + bp + 2u);
      if(ridx>=nr||!isfinite(wt)||wt<0||wt>1)goto gsm_fail;
      if (ridx < nr) {
        acc.x += out->pos[ridx].x * wt;
        acc.y += out->pos[ridx].y * wt;
        acc.z += out->pos[ridx].z * wt;
      }
    }
    out->pos[nr + i] = acc;
  }

  out->bmin.x = out->bmin.y = out->bmin.z = 1e30f;
  out->bmax.x = out->bmax.y = out->bmax.z = -1e30f;
  for (uint32_t i = 0; i < total_pos; i++) {
    if (out->pos[i].x < out->bmin.x) out->bmin.x = out->pos[i].x;
    if (out->pos[i].y < out->bmin.y) out->bmin.y = out->pos[i].y;
    if (out->pos[i].z < out->bmin.z) out->bmin.z = out->pos[i].z;
    if (out->pos[i].x > out->bmax.x) out->bmax.x = out->pos[i].x;
    if (out->pos[i].y > out->bmax.y) out->bmax.y = out->pos[i].y;
    if (out->pos[i].z > out->bmax.z) out->bmax.z = out->pos[i].z;
  }

  if (o + 2u > len)
    goto gsm_fail;
  uint16_t nuvs = rd16(buf + o);
  o += 2u;
  if (o + (size_t)nuvs * 8u + 2u > len)
    goto gsm_fail;
  out->nuvs = nuvs;
  out->uvs = nuvs ? calloc(nuvs, sizeof *out->uvs) : NULL;
  if (nuvs && !out->uvs)
    goto gsm_fail;
  for (uint16_t i = 0; i < nuvs; i++, o += 8u) {
    out->uvs[i].u = rdf32(buf + o + 0);
    out->uvs[i].v = rdf32(buf + o + 4);
  }

  uint16_t ncor = rd16(buf + o);
  o += 2u;
  if (o + (size_t)ncor * 8u + 2u > len)
    goto gsm_fail;
  out->ncorners = ncor;
  out->corners = ncor ? calloc(ncor, sizeof *out->corners) : NULL;
  if (ncor && !out->corners)
    goto gsm_fail;
  for (uint16_t i = 0; i < ncor; i++, o += 8u) {
    uint16_t uvi = rd16(buf + o + 0);
    uint16_t posi = rd16(buf + o + 2);
    out->corners[i].uv_idx = (uvi < nuvs) ? uvi : 0;
    out->corners[i].pos_idx = (posi < total_pos) ? posi : 0;
  }

  uint16_t ntri = rd16(buf + o);
  o += 2u;
  if (o + (size_t)ntri * 8u + 2u > len)
    goto gsm_fail;
  out->ntris = ntri;
  out->tris = ntri ? calloc(ntri, sizeof *out->tris) : NULL;
  if (ntri && !out->tris)
    goto gsm_fail;
  for (uint16_t i = 0; i < ntri; i++, o += 8u) {
    uint16_t c0 = rd16(buf + o + 0);
    uint16_t c1 = rd16(buf + o + 2);
    uint16_t c2 = rd16(buf + o + 4);
    out->tris[i].c0 = (c0 < ncor) ? c0 : 0;
    out->tris[i].c1 = (c1 < ncor) ? c1 : 0;
    out->tris[i].c2 = (c2 < ncor) ? c2 : 0;
    out->tris[i].mat_id = 0;
  }

  /* Material triangle groups */
  uint16_t ng = rd16(buf + o);
  o += 2u;
  if (o + (size_t)ng * 8u <= len) {
    for (uint16_t g = 0; g < ng; g++, o += 8u) {
      uint16_t mid = rd16(buf + o + 0);
      uint16_t st = rd16(buf + o + 2);
      uint32_t cnt = rd32(buf + o + 4);
      for (uint32_t t = 0; t < cnt && (uint32_t)st + t < ntri; t++)
        out->tris[st + t].mat_id = (mid < 64u) ? mid : 0;
    }
    /* Skip adjacency (u32 total_adj_u16s, u16 nlists, nlists * [deg, deg*u16]) */
    if (o + 6u <= len) {
      uint16_t nlists = rd16(buf + o + 4u);
      o += 6u;
      for (uint16_t l = 0; l < nlists && o + 2u <= len; l++) {
        uint16_t deg = rd16(buf + o);
        o += 2u + (size_t)deg * 2u;
      }
      if (o + 2u <= len) {
        uint16_t ntextures = rd16(buf + o);
        o += 2u;
        char textures[64][64] = {{0}};
        if (ntextures > 64) goto gsm_fail;
        for (uint16_t m = 0; m < ntextures; m++) {
            if (o + 2u > len)
              goto gsm_fail;
            uint16_t slen = rd16(buf + o);
            o += 2u;
            if (o + slen + 2u > len)
              goto gsm_fail;
            if (slen > 0) {
              const uint8_t *sp = buf + o;
              size_t bs = 0;
              for (size_t k = 0; k < slen; k++) {
                if (sp[k] == '/' || sp[k] == '\\')
                  bs = k + 1u;
              }
              size_t bl = slen - bs;
              while (bl > 0 && sp[bs + bl - 1u] == '\0')
                bl--;
              if (bl >= sizeof textures[m]) bl = sizeof textures[m] - 1u;
              memcpy(textures[m], sp + bs, bl);
              textures[m][bl] = '\0';
            }
            /* The two terminators are outside the advertised path length. */
            o += slen + 2u;
        }
        if (o + 2u > len) goto gsm_fail;
        uint16_t nmats = rd16(buf + o); o += 2u;
        if (nmats > 64) goto gsm_fail;
        out->ntex = nmats;
        for (uint16_t m = 0; m < nmats; m++) {
          if (o + 4u > len) goto gsm_fail;
          uint16_t id = rd16(buf + o), nl = rd16(buf + o + 2u); o += 4u;
          if (id >= 64 || o + nl + 2u > len) goto gsm_fail;
          o += nl;
          uint16_t maps = rd16(buf + o); o += 2u;
          if (o + (size_t)maps * 4u + 59u > len) goto gsm_fail;
          for (uint16_t k = 0; k < maps; k++, o += 4u) {
            uint16_t type = rd16(buf + o), tid = rd16(buf + o + 2u);
            if (type == 1 && tid < ntextures)
              memcpy(out->tex_names[id], textures[tid], sizeof textures[tid]);
          }
          /* map type, diffuse/ambient/specular RGB, falloff/transparency,
           * two-sided byte, self illumination/shininess/strength. */
          o += 59u;
        }
      }
    }
  }

  /* Two trailing tables: item grips, then character grippers. Older minimal
   * meshes may end at the material table. See model-gsm-gsa.md. */
  if (o < len) {
    for (unsigned table = 0; table < 2; table++) {
      if (len - o < 2) goto gsm_fail;
      uint16_t count = rd16(buf + o); o += 2;
      if (count > 64) goto gsm_fail;
      struct swat3_gsm_grip **entries = table ? &out->grippers : &out->grips;
      if (table) out->ngrippers = count; else out->ngrips = count;
      *entries = count ? calloc(count, sizeof **entries) : NULL;
      if (count && !*entries) goto gsm_fail;
      for (uint16_t i = 0; i < count; i++) {
        if (len - o < 2) goto gsm_fail;
        uint16_t n = rd16(buf + o); o += 2;
        struct swat3_gsm_grip *g = &(*entries)[i];
        if (!n || n >= sizeof g->name || len - o < (size_t)n + 50) goto gsm_fail;
        memcpy(g->name, buf + o, n); o += n;
        if (memchr(g->name, 0, n)) goto gsm_fail;
        for (unsigned k = 0; k < 12; k++, o += 4) {
          g->axes[k] = rdf32(buf + o);
          if (!isfinite(g->axes[k])) goto gsm_fail;
        }
        g->bone = rd16(buf + o); o += 2;
        if (g->bone >= out->nbones) goto gsm_fail;
      }
    }
    if (o != len) goto gsm_fail;
  }
  free(vbone);
  free(bworld);
  return 0;

gsm_fail:
  free(vbone);
  free(bworld);
  swat3_fmt_free_gsm(out);
  return -1;
}

void swat3_fmt_free_gsm(struct swat3_gsm *m)
{
  if (!m)
    return;
  free(m->pos);
  free(m->uvs);
  free(m->corners);
  free(m->tris);
  free(m->bones);
  free(m->local_pos);
  free(m->vertex_bone);
  free(m->blend_stream);
  free(m->grips);
  free(m->grippers);
  memset(m, 0, sizeof *m);
}

void swat3_gsm_bind_pose(const struct swat3_gsm *m, struct swat3_bone_pose *pose)
{
  if(!m||!m->bones||!pose)return;
  for(uint32_t i=0;i<m->nbones;i++) {
    pose[i].pos=m->bones[i].pos;
    memcpy(pose[i].quat,m->bones[i].quat,sizeof pose[i].quat);
  }
}

int swat3_gsm_skin(const struct swat3_gsm *m, const struct swat3_bone_pose *pose,
                    struct swat3_vec3 *positions, size_t capacity)
{
  if(!m||!pose||!positions||capacity<m->npos||!m->bones||
     !m->local_pos||!m->vertex_bone||!m->nbones||
     m->nbones>SWAT3_MAX_BONES||m->nrigid>m->npos)return -1;
  /* Public callers need the same bounds checks as the file loader. Validate
   * everything before touching output, including parent-before-child order. */
  for(uint32_t i=0;i<m->nbones;i++)
    if(m->bones[i].parent < -1 || m->bones[i].parent >= (int)i)return -1;
  for(uint32_t i=0;i<m->nrigid;i++)
    if(m->vertex_bone[i]>=m->nbones)return -1;
  size_t checked=0;
  for(uint32_t i=m->nrigid;i<m->npos;i++) {
    if(!m->blend_stream||checked>m->blend_size||m->blend_size-checked<2)return -1;
    uint16_t count=rd16(m->blend_stream+checked);checked+=2;
    if((m->blend_size-checked)/6<count)return -1;
    for(uint16_t k=0;k<count;k++,checked+=6) {
      uint16_t idx=rd16(m->blend_stream+checked);
      float w=rdf32(m->blend_stream+checked+2);
      if(idx>=m->nrigid||!isfinite(w)||w<0||w>1)return -1;
    }
  }
  struct mat34 world[SWAT3_MAX_BONES];
  for(uint32_t i=0;i<m->nbones;i++) {
    struct mat34 local;
    const struct swat3_bone_pose *b=&pose[i];
    mat34_from_quat_pos(&local,b->quat[0],b->quat[1],b->quat[2],b->quat[3],
                        b->pos.x,b->pos.y,b->pos.z);
    int p=m->bones[i].parent;
    if(p>=0)mat34_mul(&world[i],&world[p],&local);else world[i]=local;
  }
  for(uint32_t i=0;i<m->nrigid;i++)
    positions[i]=mat34_xfm(&world[m->vertex_bone[i]],m->local_pos[i]);
  size_t at=0;
  for(uint32_t i=m->nrigid;i<m->npos;i++) {
    uint16_t count=rd16(m->blend_stream+at);at+=2;
    struct swat3_vec3 v={0};
    for(uint16_t k=0;k<count;k++,at+=6) {
      uint16_t idx=rd16(m->blend_stream+at);float w=rdf32(m->blend_stream+at+2);
      v.x+=positions[idx].x*w;v.y+=positions[idx].y*w;v.z+=positions[idx].z*w;
    }
    positions[i]=v;
  }
  return 0;
}

static int grip_world(const struct swat3_gsm *m,
                        const struct swat3_bone_pose *pose,
                        const struct swat3_gsm_grip *g, struct mat34 *out)
{
  if (!m->bones || !m->nbones || m->nbones > SWAT3_MAX_BONES ||
      g->bone >= m->nbones) return -1;
  struct mat34 world[SWAT3_MAX_BONES], local;
  for (unsigned i = 0; i <= g->bone; i++) {
    const struct swat3_bone *b = &m->bones[i];
    const float *q = pose ? pose[i].quat : b->quat;
    struct swat3_vec3 p = pose ? pose[i].pos : b->pos;
    if (b->parent < -1 || b->parent >= (int)i ||
        !isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z)) return -1;
    for (unsigned k = 0; k < 4; k++) if (!isfinite(q[k])) return -1;
    mat34_from_quat_pos(&local,q[0],q[1],q[2],q[3],p.x,p.y,p.z);
    if (b->parent >= 0) mat34_mul(&world[i], &world[b->parent], &local);
    else world[i] = local;
  }
  for (unsigned k = 0; k < 12; k++) if (!isfinite(g->axes[k])) return -1;
  for (unsigned i = 0; i < 3; i++) {
    for (unsigned j = 0; j < 3; j++) local.m[i][j] = g->axes[j * 3 + i];
    local.m[i][3] = g->axes[9 + i];
  }
  mat34_mul(out, &world[g->bone], &local);
  return 0;
}

int swat3_gsm_attach(const struct swat3_gsm *character,
                      const struct swat3_bone_pose *pose,
                      const struct swat3_gsm *item, const char *grip,
                      struct swat3_vec3 *positions, size_t capacity)
{
  if (!character || !pose || !item || !grip || !positions || !item->pos ||
      capacity < item->npos || !character->grippers || !item->grips ||
      character->ngrippers > 64 || item->ngrips > 64) return -1;
  const struct swat3_gsm_grip *to = NULL, *from = NULL;
  for (unsigned i = 0; i < character->ngrippers; i++)
    if (!strncmp(character->grippers[i].name,grip,64)) to = &character->grippers[i];
  for (unsigned i = 0; i < item->ngrips; i++)
    if (!strncmp(item->grips[i].name,grip,64)) from = &item->grips[i];
  if (!to || !from) return -1;
  struct mat34 target, source, inverse, transform;
  if (grip_world(character,pose,to,&target) || grip_world(item,NULL,from,&source)) return -1;
  /* Invert the complete affine basis, including exporter scale/shear. */
  float (*a)[4] = source.m;
  float det = a[0][0]*(a[1][1]*a[2][2]-a[1][2]*a[2][1]) -
              a[0][1]*(a[1][0]*a[2][2]-a[1][2]*a[2][0]) +
              a[0][2]*(a[1][0]*a[2][1]-a[1][1]*a[2][0]);
  if (!isfinite(det) || fabsf(det) < 1e-6f) return -1;
  for (unsigned i = 0; i < 3; i++) for (unsigned j = 0; j < 3; j++) {
    unsigned r = (j+1)%3, s = (j+2)%3, u = (i+1)%3, v = (i+2)%3;
    inverse.m[i][j] = (a[r][u]*a[s][v]-a[r][v]*a[s][u])/det;
  }
  for (unsigned i = 0; i < 3; i++)
    inverse.m[i][3] = -(inverse.m[i][0]*a[0][3]+inverse.m[i][1]*a[1][3]+inverse.m[i][2]*a[2][3]);
  mat34_mul(&transform,&target,&inverse);
  for (unsigned i = 0; i < item->npos; i++) {
    const struct swat3_vec3 p = item->pos[i];
    if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z)) return -1;
  }
  for (unsigned i = 0; i < item->npos; i++) positions[i] = mat34_xfm(&transform,item->pos[i]);
  return 0;
}

/* GSA 4.1/4.2 facts verified with private C probes; see model-gsm-gsa.md.
 * Bound allocations to 32 MiB of quaternion data and reject partial streams. */
int swat3_fmt_load_gsa(const uint8_t *buf, size_t len, struct swat3_gsa *out)
{
  static const uint8_t magic[16]={0xcf,0xd0,0x09,0xa8,0x2a,0x1f,0xd2,0x11,
                                 0x87,0x49,0,0x20,0xaf,0xe6,0x36,0xee};
  if(!out)return -1;
  memset(out,0,sizeof *out);
  if(!buf||len<32||memcmp(buf,magic,16)||
     (rd16(buf+16)!=0x401&&rd16(buf+16)!=0x402)||rd16(buf+24)!=1)return -1;
  out->fps=rd16(buf+20);
  if(!out->fps||out->fps>240)return -1;
  size_t o=30u+rd16(buf+28);
  if(o>len||len-o<2)return -1;
  out->nbones=rd16(buf+o);o+=2;
  if(!out->nbones||out->nbones>SWAT3_MAX_BONES)return -1;
  out->bones=calloc(out->nbones,sizeof *out->bones);
  if(!out->bones||read_bones(buf,len,&o,out->bones,out->nbones))goto fail;
  if(len-o<4||rd16(buf+o)!=0xffff)goto fail;
  out->ntracks=rd16(buf+o+2);o+=4;
  if(out->ntracks>out->nbones||len-o<(size_t)out->ntracks*2+2)goto fail;
  uint16_t stored=out->ntracks;
  if(!out->ntracks)out->ntracks=out->nbones;
  out->tracks=calloc(out->ntracks,sizeof *out->tracks);
  if(!out->tracks)goto fail;
  uint8_t seen[SWAT3_MAX_BONES]={0};
  for(uint16_t i=0;i<out->ntracks;i++) {
    unsigned id=stored?rd16(buf+o):i;if(stored)o+=2;
    if(id>=out->nbones||seen[id])goto fail;
    seen[id]=1;out->tracks[i]=(uint16_t)id;
  }
  out->nframes=rd16(buf+o);o+=2;
  size_t nrot=(size_t)out->nframes*out->ntracks*4;
  if(!out->nframes||nrot>8u*1024u*1024u||
     (len-o)/((size_t)out->ntracks*16+40)<out->nframes)goto fail;
  out->frames=calloc(out->nframes,sizeof *out->frames);
  out->rotations=calloc(nrot,sizeof *out->rotations);
  if(!out->frames||!out->rotations)goto fail;
  for(uint16_t f=0;f<out->nframes;f++) {
    size_t bytes=40u+(size_t)out->ntracks*16u;
    if(len-o<bytes)goto fail;
    float header[10];
    for(int k=0;k<10;k++,o+=4){header[k]=rdf32(buf+o);if(!isfinite(header[k]))goto fail;}
    out->frames[f].position=(struct swat3_vec3){header[0],header[1],header[2]};
    memcpy(out->frames[f].orientation,header+3,4*sizeof(float));
    out->frames[f].root_position=(struct swat3_vec3){header[7],header[8],header[9]};
    for(size_t k=0;k<(size_t)out->ntracks*4;k++,o+=4) {
      float v=rdf32(buf+o);if(!isfinite(v))goto fail;
      out->rotations[(size_t)f*out->ntracks*4+k]=v;
    }
    if(rd16(buf+16)==0x402) {
      if(len-o<2)goto fail;
      uint16_t events=rd16(buf+o);o+=2;
      for(uint16_t k=0;k<events;k++) {
        if(len-o<2)goto fail;
        uint16_t n=rd16(buf+o);o+=2;
        if(len-o<n)goto fail;
        o+=n;
      }
    }
  }
  if(o!=len)goto fail;
  return 0;
fail:
  swat3_fmt_free_gsa(out);return -1;
}

void swat3_fmt_free_gsa(struct swat3_gsa *a)
{
  if(!a)return;
  free(a->bones);free(a->tracks);free(a->frames);free(a->rotations);
  memset(a,0,sizeof *a);
}

static void quat_lerp(float *out,const float *a,const float *b,float t)
{
  float dot=0,n=0;for(int k=0;k<4;k++)dot+=a[k]*b[k];
  for(int k=0;k<4;k++){out[k]=a[k]*(1-t)+b[k]*(dot<0?-t:t);n+=out[k]*out[k];}
  if(n>1e-12f){float r=1/sqrtf(n);for(int k=0;k<4;k++)out[k]*=r;}
  else {out[0]=out[1]=out[2]=0;out[3]=1;}
}

static void quat_mul(float *out,const float *a,const float *b)
{
  float q[4]={a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
              a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
              a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
              a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};
  memcpy(out,q,sizeof q);
}

int swat3_gsa_sample(const struct swat3_gsa *a,const struct swat3_gsm *m,
                      double seconds,int loop,struct swat3_bone_pose *pose)
{
  if(!a||!m||!pose||!a->nframes||!a->fps||!a->frames||!a->rotations||!m->bones||
     !a->bones||!a->tracks||!a->ntracks||a->ntracks>a->nbones||
     a->nbones>SWAT3_MAX_BONES||!isfinite(seconds)||seconds<0||a->nbones!=m->nbones)return -1;
  uint32_t ids[SWAT3_MAX_BONES];
  for(uint16_t k=0;k<a->ntracks;k++) {
    if(a->tracks[k]>=a->nbones)return -1;
    const struct swat3_bone *bone=&a->bones[a->tracks[k]];
    uint32_t id=0;
    while(id<m->nbones&&strncmp(m->bones[id].name,bone->name,sizeof bone->name))id++;
    if(id==m->nbones)return -1;
    ids[k]=id;
  }
  double frame=seconds*a->fps;
  if(!isfinite(frame))return -1;
  if(loop)frame=fmod(frame,a->nframes);
  else if(frame>a->nframes-1)frame=a->nframes-1;
  size_t first=(size_t)frame,next=first+1;
  if(next>=a->nframes)next=loop?0:first;
  float t=(float)(frame-first);
  for(uint16_t k=0;k<a->ntracks;k++) {
    uint32_t id=ids[k];
    quat_lerp(pose[id].quat,a->rotations+(first*a->ntracks+k)*4,
                              a->rotations+(next*a->ntracks+k)*4,t);
    if(m->bones[id].parent<0) {
      struct swat3_vec3 p=a->frames[first].root_position,q=a->frames[next].root_position;
      /* Frame translation is locomotion owned by the sim. Root-local bob
       * remains visual, anchored to the initial horizontal root position. */
      pose[id].pos=(struct swat3_vec3){m->bones[id].pos.x+p.x*(1-t)+q.x*t-a->frames[0].root_position.x,
                         p.y*(1-t)+q.y*t,
                         m->bones[id].pos.z+p.z*(1-t)+q.z*t-a->frames[0].root_position.z};
      float orientation[4];
      quat_lerp(orientation,a->frames[first].orientation,a->frames[next].orientation,t);
      /* Conjugated column-vector convention reverses quaternion products. */
      quat_mul(pose[id].quat,pose[id].quat,orientation);
    }
  }
  return 0;
}

/* ---- FMT-6: .cmp (DNSE) & .wav 16-bit mono PCM audio -------------------- */

struct cmp_bits {
  const uint8_t *src;
  size_t len, pos;
  uint32_t bits;
  int nbits;
};

static uint32_t cmp_get_bits(struct cmp_bits *b, int n)
{
  if (n <= 0)
    return 0;
  while (b->nbits < n) {
    uint8_t byte = (b->pos < b->len) ? b->src[b->pos++] : 0;
    b->bits |= (uint32_t)byte << b->nbits;
    b->nbits += 8;
  }
  uint32_t v = b->bits & ((1u << n) - 1u);
  b->bits >>= n;
  b->nbits -= n;
  return v;
}

int swat3_fmt_load_cmp(const uint8_t *buf, size_t len, struct swat3_pcm *out)
{
  if (!buf || !out || len < 32)
    return -1;
  if (memcmp(buf, "DNSE", 4) != 0 || rd32(buf + 4) != 0x100u)
    return -1;
  memset(out, 0, sizeof *out);

  uint32_t comp_bytes = rd32(buf + 8);
  uint32_t pcm_bytes  = rd32(buf + 12);
  uint32_t srate      = rd32(buf + 16);
  uint32_t bits       = rd32(buf + 20);
  if (bits != 16 || srate == 0 || pcm_bytes > 64u * 1024u * 1024u)
    return -1;
  if (32u + (size_t)comp_bytes > len)
    comp_bytes = (uint32_t)(len - 32u);

  size_t nsamples = pcm_bytes / 2u;
  int16_t *samples = calloc(nsamples ? nsamples : 1u, sizeof *samples);
  if (!samples)
    return -1;

  static int32_t step_tbl[4096];
  static int tbl_ready = 0;
  if (!tbl_ready) {
    step_tbl[0] = -65535;
    step_tbl[4095] = 65535;
    step_tbl[2047] = 0;
    for (int k = 1; k <= 2047; k++) {
      int32_t v = (int32_t)(65535.0 * (double)k / 2047.0);
      step_tbl[2047 + k] = v;
      step_tbl[2047 - k] = -v;
    }
    tbl_ready = 1;
  }

  struct cmp_bits cb = { buf + 32u, comp_bytes, 0, 0, 0 };
  int w = 0;
  int step_idx = 2047;
  int32_t acc = 0;

  for (size_t i = 0; i < nsamples; i++) {
    uint32_t s = cmp_get_bits(&cb, 1);
    uint32_t m = cmp_get_bits(&cb, w);
    if (s == 1u && m == 0u) {
      w = (int)cmp_get_bits(&cb, 4);
      s = cmp_get_bits(&cb, 1);
      m = cmp_get_bits(&cb, w);
    }
    int delta = s ? -(int)m : (int)m;
    step_idx += delta;
    if (step_idx < 0)
      step_idx = 0;
    else if (step_idx > 4095)
      step_idx = 4095;
    acc += step_tbl[step_idx];
    if (acc > 32767)
      acc = 32767;
    else if (acc < -32768)
      acc = -32768;
    samples[i] = (int16_t)acc;
  }

  out->sample_rate = srate;
  out->nsamples = nsamples;
  out->samples = samples;
  return 0;
}

int swat3_fmt_load_wav(const uint8_t *buf, size_t len, struct swat3_pcm *out)
{
  if (!buf || !out || len < 44)
    return -1;
  if (memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0)
    return -1;
  memset(out, 0, sizeof *out);

  uint16_t fmt_tag = 0, ch = 0, bits = 0;
  uint32_t srate = 0;
  const uint8_t *data_ptr = NULL;
  uint32_t data_sz = 0;

  size_t o = 12u;
  while (o + 8u <= len) {
    uint32_t csz = rd32(buf + o + 4);
    if (o + 8u + csz > len)
      csz = (uint32_t)(len - (o + 8u));
    if (memcmp(buf + o, "fmt ", 4) == 0 && csz >= 16u) {
      fmt_tag = rd16(buf + o + 8);
      ch = rd16(buf + o + 10);
      srate = rd32(buf + o + 12);
      bits = rd16(buf + o + 22);
    } else if (memcmp(buf + o, "data", 4) == 0) {
      data_ptr = buf + o + 8u;
      data_sz = csz;
    }
    o += 8u + csz + (csz & 1u);
  }

  if (fmt_tag != 1 || (ch != 1 && ch != 2) || (bits != 8 && bits != 16) ||
      srate == 0 || !data_ptr)
    return -1;

  size_t frame_bytes = (size_t)ch * (bits / 8u);
  size_t nframes = data_sz / frame_bytes;
  int16_t *samples = calloc(nframes ? nframes : 1u, sizeof *samples);
  if (!samples)
    return -1;

  for (size_t i = 0; i < nframes; i++) {
    const uint8_t *fp = data_ptr + i * frame_bytes;
    if (bits == 16) {
      int32_t s0 = rds16(fp);
      int32_t s1 = (ch == 2) ? rds16(fp + 2) : s0;
      samples[i] = (int16_t)((s0 + s1) / 2);
    } else {
      int32_t s0 = ((int32_t)fp[0] - 128) * 256;
      int32_t s1 = (ch == 2) ? (((int32_t)fp[1] - 128) * 256) : s0;
      samples[i] = (int16_t)((s0 + s1) / 2);
    }
  }

  out->sample_rate = srate;
  out->nsamples = nframes;
  out->samples = samples;
  return 0;
}

void swat3_fmt_free_pcm(struct swat3_pcm *p)
{
  if (!p)
    return;
  free(p->samples);
  memset(p, 0, sizeof *p);
}
