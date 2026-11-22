/* SPDX-License-Identifier: GPL-3.0-or-later */
/* jpeg: clean-room 8-bit Baseline/Extended-Sequential JFIF JPEG decoder -> 0xRRGGBBFF. */
#include "fmt/fmt.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define JPEG_PI 3.14159265358979323846

struct jpeg_huff {
  int valid;
  int nsym;
  int32_t mincode[17];
  int32_t maxcode[17];
  int valptr[17];
  uint8_t vals[256];
};

struct jpeg_comp {
  uint8_t id;
  uint8_t h;
  uint8_t v;
  uint8_t tq;
  uint8_t td;
  uint8_t ta;
};

struct jpeg_bits {
  const uint8_t *src;
  size_t len;
  size_t pos;
  uint32_t bitbuf;
  int bitcnt;
};

static uint16_t jbe16(const uint8_t *p)
{
  return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static int bs_next_byte(struct jpeg_bits *bs)
{
  if (bs->pos >= bs->len)
    return -1;
  uint8_t b = bs->src[bs->pos++];
  if (b == 0xffu) {
    while (bs->pos < bs->len && bs->src[bs->pos] == 0xffu)
      bs->pos++;
    if (bs->pos >= bs->len)
      return -1;
    uint8_t next = bs->src[bs->pos++];
    if (next != 0x00u)
      return -1;
  }
  return (int)b;
}

static int bs_get_bit(struct jpeg_bits *bs)
{
  if (bs->bitcnt == 0) {
    int nb = bs_next_byte(bs);
    if (nb < 0)
      return -1;
    bs->bitbuf = (uint32_t)nb;
    bs->bitcnt = 8;
  }
  bs->bitcnt--;
  return (int)((bs->bitbuf >> bs->bitcnt) & 1u);
}

static int bs_get_bits(struct jpeg_bits *bs, int nbits)
{
  int32_t acc = 0;
  for (int i = 0; i < nbits; i++) {
    int b = bs_get_bit(bs);
    if (b < 0)
      return -1;
    acc = (acc << 1) | b;
  }
  return (int)acc;
}

static int bs_consume_rst(struct jpeg_bits *bs, uint8_t expected_rst)
{
  bs->bitbuf = 0;
  bs->bitcnt = 0;
  if (bs->pos >= bs->len || bs->src[bs->pos] != 0xffu)
    return -1;
  while (bs->pos < bs->len && bs->src[bs->pos] == 0xffu)
    bs->pos++;
  if (bs->pos >= bs->len)
    return -1;
  uint8_t m = bs->src[bs->pos++];
  if (m != expected_rst)
    return -1;
  return 0;
}

static int huff_decode(struct jpeg_bits *bs, const struct jpeg_huff *h)
{
  int32_t code = bs_get_bit(bs);
  if (code < 0)
    return -1;
  int len_b = 1;
  while (len_b <= 16 && (h->maxcode[len_b] < 0 || code > h->maxcode[len_b])) {
    if (len_b == 16)
      return -1;
    int b = bs_get_bit(bs);
    if (b < 0)
      return -1;
    code = (code << 1) | b;
    len_b++;
  }
  int idx = h->valptr[len_b] + (int)(code - h->mincode[len_b]);
  if (idx < 0 || idx >= h->nsym)
    return -1;
  return (int)h->vals[idx];
}

static int receive_extend(struct jpeg_bits *bs, int nbits, int32_t *out)
{
  if (nbits == 0) {
    *out = 0;
    return 0;
  }
  int bits = bs_get_bits(bs, nbits);
  if (bits < 0)
    return -1;
  int32_t half = (int32_t)(1u << (unsigned)(nbits - 1));
  if (bits < half)
    *out = (int32_t)bits - (int32_t)(1u << (unsigned)nbits) + 1;
  else
    *out = (int32_t)bits;
  return 0;
}

static uint8_t clamp_u8_f(double v)
{
  if (v <= 0.0)
    return 0;
  if (v >= 255.0)
    return 255;
  return (uint8_t)(v + 0.5);
}

struct jpeg_basis {
  double m[8][8];
};

static void idct_8x8(const int32_t coef[64], const struct jpeg_basis *basis,
                     uint8_t *dst, int stride)
{
  double tmp[64];
  for (int y = 0; y < 8; y++) {
    for (int x = 0; x < 8; x++) {
      double sum = 0.0;
      for (int u = 0; u < 8; u++) {
        int32_t c = coef[y * 8 + u];
        if (c)
          sum += (double)c * basis->m[x][u];
      }
      tmp[y * 8 + x] = sum;
    }
  }
  for (int y = 0; y < 8; y++) {
    for (int x = 0; x < 8; x++) {
      double sum = 128.0;
      for (int v = 0; v < 8; v++)
        sum += tmp[v * 8 + x] * basis->m[y][v];
      dst[y * stride + x] = clamp_u8_f(sum);
    }
  }
}

static int parse_dqt(const uint8_t *seg, size_t seg_end, uint16_t qt[4][64], int qt_valid[4])
{
  size_t p = 0;
  while (p < seg_end) {
    uint8_t info = seg[p++];
    uint8_t pq = info >> 4;
    uint8_t tq = info & 0x0fu;
    if (tq > 3u || (pq != 0u && pq != 1u))
      return -1;
    size_t need = (pq == 0u) ? 64u : 128u;
    if (p + need > seg_end)
      return -1;
    if (pq == 0u) {
      for (int k = 0; k < 64; k++)
        qt[tq][k] = seg[p + (size_t)k];
    } else {
      for (int k = 0; k < 64; k++)
        qt[tq][k] = jbe16(seg + p + (size_t)k * 2u);
    }
    qt_valid[tq] = 1;
    p += need;
  }
  return 0;
}

static int parse_dht(const uint8_t *seg, size_t seg_end, struct jpeg_huff huff[2][4])
{
  size_t p = 0;
  while (p < seg_end) {
    if (p + 17u > seg_end)
      return -1;
    uint8_t info = seg[p++];
    uint8_t tc = info >> 4;
    uint8_t th = info & 0x0fu;
    if (tc > 1u || th > 3u)
      return -1;
    const uint8_t *counts = seg + p;
    p += 16u;
    int total = 0;
    for (int i = 0; i < 16; i++)
      total += (int)counts[i];
    if (total > 256 || p + (size_t)total > seg_end)
      return -1;

    struct jpeg_huff *h = &huff[tc][th];
    memset(h, 0, sizeof *h);
    h->nsym = total;
    if (total > 0)
      memcpy(h->vals, seg + p, (size_t)total);
    p += (size_t)total;

    int32_t code = 0;
    int si = 0;
    for (int len_b = 1; len_b <= 16; len_b++) {
      h->mincode[len_b] = code;
      h->valptr[len_b] = si;
      int cnt = (int)counts[len_b - 1];
      if (cnt > 0) {
        h->maxcode[len_b] = code + cnt - 1;
        si += cnt;
        code += cnt;
      } else {
        h->maxcode[len_b] = -1;
      }
      code <<= 1;
    }
    h->valid = 1;
  }
  return 0;
}

int swat3_fmt_load_jpg(const uint8_t *buf, size_t len, struct swat3_image *out)
{
  static const uint8_t zigzag[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
  };
  if (!buf || !out || len < 4u || buf[0] != 0xffu || buf[1] != 0xd8u)
    return -1;
  memset(out, 0, sizeof *out);

  uint16_t qt[4][64] = {0};
  int qt_valid[4] = {0};
  struct jpeg_huff huff[2][4] = {0};
  struct jpeg_comp comp[3] = {0};
  int scan_order[3] = {0, 1, 2};
  unsigned w = 0, h = 0, max_h = 1, max_v = 1;
  int ncomp = 0, sof_seen = 0, sos_seen = 0;
  uint16_t restart_interval = 0;

  size_t pos = 2u;
  size_t scan_pos = 0;
  while (pos < len) {
    if (buf[pos] != 0xffu)
      return -1;
    while (pos < len && buf[pos] == 0xffu)
      pos++;
    if (pos >= len)
      return -1;
    uint8_t marker = buf[pos++];
    if (marker == 0xd9u) /* EOI */
      break;
    if (marker == 0x00u || marker == 0xd8u || marker == 0x01u ||
        (marker >= 0xd0u && marker <= 0xd7u))
      continue;

    if (pos + 2u > len)
      return -1;
    uint16_t seg_len = jbe16(buf + pos);
    if (seg_len < 2u || pos + seg_len > len)
      return -1;
    const uint8_t *seg = buf + pos + 2u;
    size_t seg_body = (size_t)seg_len - 2u;
    pos += seg_len;

    if (marker == 0xdbu) {
      if (parse_dqt(seg, seg_body, qt, qt_valid) != 0)
        return -1;
    } else if (marker == 0xc4u) {
      if (parse_dht(seg, seg_body, huff) != 0)
        return -1;
    } else if (marker == 0xddu) {
      if (seg_body != 2u)
        return -1;
      restart_interval = jbe16(seg);
    } else if (marker == 0xc0u || marker == 0xc1u) {
      if (sof_seen || seg_body < 6u)
        return -1;
      uint8_t prec = seg[0];
      h = jbe16(seg + 1u);
      w = jbe16(seg + 3u);
      ncomp = (int)seg[5];
      if (prec != 8u || w == 0u || h == 0u || w > 4096u || h > 4096u ||
          (ncomp != 1 && ncomp != 3) || seg_body != 6u + (size_t)ncomp * 3u)
        return -1;
      unsigned blocks_per_mcu = 0;
      max_h = 1u;
      max_v = 1u;
      for (int i = 0; i < ncomp; i++) {
        const uint8_t *c = seg + 6u + (size_t)i * 3u;
        comp[i].id = c[0];
        comp[i].h = c[1] >> 4;
        comp[i].v = c[1] & 0x0fu;
        comp[i].tq = c[2];
        if (comp[i].h < 1u || comp[i].h > 2u || comp[i].v < 1u || comp[i].v > 2u ||
            comp[i].tq > 3u)
          return -1;
        for (int j = 0; j < i; j++) {
          if (comp[j].id == comp[i].id)
            return -1;
        }
        if (comp[i].h > max_h) max_h = comp[i].h;
        if (comp[i].v > max_v) max_v = comp[i].v;
        blocks_per_mcu += (unsigned)comp[i].h * (unsigned)comp[i].v;
      }
      if (blocks_per_mcu > 10u)
        return -1;
      sof_seen = 1;
    } else if ((marker >= 0xc2u && marker <= 0xcfu && marker != 0xc4u && marker != 0xc8u && marker != 0xccu)) {
      return -1; /* Progressive / lossless / arithmetic SOF not supported. */
    } else if (marker == 0xdau) {
      if (!sof_seen || seg_body < 1u)
        return -1;
      int ns = (int)seg[0];
      if (ns != ncomp || seg_body != 1u + (size_t)ns * 2u + 3u)
        return -1;
      uint8_t seen_mask = 0;
      for (int k = 0; k < ns; k++) {
        uint8_t cid = seg[1u + (size_t)k * 2u];
        uint8_t tbl = seg[1u + (size_t)k * 2u + 1u];
        uint8_t td = tbl >> 4;
        uint8_t ta = tbl & 0x0fu;
        int match = -1;
        for (int ci = 0; ci < ncomp; ci++) {
          if (comp[ci].id == cid) {
            match = ci;
            break;
          }
        }
        if (match < 0 || (seen_mask & (1u << match)) ||
            !qt_valid[comp[match].tq] || td > 3u || ta > 3u ||
            !huff[0][td].valid || !huff[1][ta].valid)
          return -1;
        seen_mask |= (uint8_t)(1u << match);
        scan_order[k] = match;
        comp[match].td = td;
        comp[match].ta = ta;
      }
      const uint8_t *sp = seg + 1u + (size_t)ns * 2u;
      if (sp[0] != 0u || sp[1] != 63u || sp[2] != 0u)
        return -1;
      sos_seen = 1;
      scan_pos = pos;
      break;
    }
    /* Skip APP0..APP15, COM, DNL, etc. by exact segment length. */
  }

  if (!sof_seen || !sos_seen || scan_pos >= len)
    return -1;

  struct jpeg_basis basis;
  for (int x = 0; x < 8; x++) {
    for (int u = 0; u < 8; u++) {
      double alpha = (u == 0) ? sqrt(0.125) : 0.5;
      basis.m[x][u] = alpha * cos(((2.0 * x + 1.0) * (double)u * JPEG_PI) / 16.0);
    }
  }

  uint32_t *px = calloc((size_t)w * h, sizeof *px);
  if (!px)
    return -1;

  struct jpeg_bits bs = { buf, len, scan_pos, 0u, 0 };
  unsigned mcu_w = max_h * 8u;
  unsigned mcu_h = max_v * 8u;
  unsigned mcu_cols = (w + mcu_w - 1u) / mcu_w;
  unsigned mcu_rows = (h + mcu_h - 1u) / mcu_h;
  size_t mcu_idx = 0;
  uint8_t rst_seq = 0;
  int32_t dc_pred[3] = {0};

  for (unsigned my = 0; my < mcu_rows; my++) {
    for (unsigned mx = 0; mx < mcu_cols; mx++) {
      if (restart_interval > 0u && mcu_idx > 0u && (mcu_idx % restart_interval) == 0u) {
        if (bs_consume_rst(&bs, (uint8_t)(0xd0u | (rst_seq & 7u))) != 0) {
          free(px);
          return -1;
        }
        rst_seq++;
        dc_pred[0] = 0;
        dc_pred[1] = 0;
        dc_pred[2] = 0;
      }

      uint8_t cbuf[3][16 * 16];
      for (int sk = 0; sk < ncomp; sk++) {
        int ci = scan_order[sk];
        if (ci < 0 || ci >= ncomp) {
          free(px);
          return -1;
        }
        int cstride = (int)comp[ci].h * 8;
        const uint16_t *q = qt[comp[ci].tq];
        const struct jpeg_huff *hdc = &huff[0][comp[ci].td];
        const struct jpeg_huff *hac = &huff[1][comp[ci].ta];
        for (unsigned bv = 0; bv < comp[ci].v; bv++) {
          for (unsigned bh = 0; bh < comp[ci].h; bh++) {
            int32_t block[64] = {0};
            int dc_cat = huff_decode(&bs, hdc);
            if (dc_cat < 0 || dc_cat > 11) {
              free(px);
              return -1;
            }
            int32_t dc_diff = 0;
            if (receive_extend(&bs, dc_cat, &dc_diff) != 0) {
              free(px);
              return -1;
            }
            dc_pred[ci] += dc_diff;
            block[0] = dc_pred[ci] * (int32_t)q[0];

            for (int k = 1; k < 64; ) {
              int rs = huff_decode(&bs, hac);
              if (rs < 0) {
                free(px);
                return -1;
              }
              int r = rs >> 4;
              int s = rs & 0x0f;
              if (s == 0) {
                if (r == 15) {
                  k += 16;
                  if (k > 64) {
                    free(px);
                    return -1;
                  }
                  continue;
                }
                break;
              }
              k += r;
              if (k >= 64 || s > 11) {
                free(px);
                return -1;
              }
              int32_t ac = 0;
              if (receive_extend(&bs, s, &ac) != 0) {
                free(px);
                return -1;
              }
              block[zigzag[k]] = ac * (int32_t)q[k];
              k++;
            }

            idct_8x8(block, &basis, &cbuf[ci][(size_t)bv * 8u * (size_t)cstride + (size_t)bh * 8u], cstride);
          }
        }
      }

      unsigned base_x = mx * mcu_w;
      unsigned base_y = my * mcu_h;
      for (unsigned ly = 0; ly < mcu_h && base_y + ly < h; ly++) {
        uint32_t *row = px + (size_t)(base_y + ly) * w + base_x;
        for (unsigned lx = 0; lx < mcu_w && base_x + lx < w; lx++) {
          unsigned sx0 = (lx * comp[0].h) / max_h;
          unsigned sy0 = (ly * comp[0].v) / max_v;
          double yv = (double)cbuf[0][sy0 * (comp[0].h * 8u) + sx0];
          uint8_t r, g, b;
          if (ncomp == 1) {
            r = g = b = (uint8_t)cbuf[0][sy0 * (comp[0].h * 8u) + sx0];
          } else {
            unsigned sx1 = (lx * comp[1].h) / max_h;
            unsigned sy1 = (ly * comp[1].v) / max_v;
            unsigned sx2 = (lx * comp[2].h) / max_h;
            unsigned sy2 = (ly * comp[2].v) / max_v;
            double cb = (double)cbuf[1][sy1 * (comp[1].h * 8u) + sx1] - 128.0;
            double cr = (double)cbuf[2][sy2 * (comp[2].h * 8u) + sx2] - 128.0;
            r = clamp_u8_f(yv + 1.402 * cr);
            g = clamp_u8_f(yv - 0.344136 * cb - 0.714136 * cr);
            b = clamp_u8_f(yv + 1.772 * cb);
          }
          row[lx] = ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | 0xffu;
        }
      }
      mcu_idx++;
    }
  }

  out->w = w;
  out->h = h;
  out->px = px;
  return 0;
}
