/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_ASSET_WRITER_H
#define SWAT3_ASSET_WRITER_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Keep authored assets bounded even when a geometry table grows. */
struct writer { uint8_t data[65536]; size_t end; int failed; };

static void bytes(struct writer *w, const void *src, size_t len)
{
  if (len > sizeof w->data - w->end) {
    w->failed = 1;
    return;
  }
  memcpy(w->data + w->end, src, len);
  w->end += len;
}

static inline void zeroes(struct writer *w, size_t len)
{
  static const uint8_t zero[192] = {0};
  while (len > 0 && !w->failed) {
    size_t chunk = len < sizeof zero ? len : sizeof zero;
    bytes(w, zero, chunk);
    len -= chunk;
  }
}

static void u16(struct writer *w, uint16_t v)
{
  uint8_t raw[] = {(uint8_t)v, (uint8_t)(v >> 8)};
  bytes(w, raw, sizeof raw);
}

static void u32(struct writer *w, uint32_t v)
{
  u16(w, (uint16_t)v);
  u16(w, (uint16_t)(v >> 16));
}

static inline void f32(struct writer *w, float f)
{
  uint32_t bits;
  memcpy(&bits, &f, sizeof bits);
  u32(w, bits);
}

static int write_file(const char *path, const struct writer *w)
{
  if (w->failed)
    return 1;
  FILE *f = fopen(path, "wb");
  if (!f) {
    perror(path);
    return 1;
  }
  int wrote = fwrite(w->data, 1, w->end, f) == w->end;
  int closed = fclose(f) == 0;
  return wrote && closed ? 0 : 1;
}
#endif
