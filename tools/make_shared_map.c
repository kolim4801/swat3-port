/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Original tiled materials for utility buildings and equipment. */
#include "asset_writer.h"

enum { SIDE = 128 };
enum surface { FLOOR, CEILING, PANEL, CONCRETE, DOOR, STEEL, RACK, CONSOLE };
struct palette {
  const char *name;
  uint32_t base, edge, accent;
};

static const struct palette materials[] = {
  [FLOOR] = {"floor", 0x777e78, 0x363d39, 0x8b9186},
  [CEILING] = {"ceiling", 0x888c8b, 0x454c4e, 0xd6d9ca},
  [PANEL] = {"panel", 0x666e6b, 0x313b3e, 0x94a4a1},
  [CONCRETE] = {"concrete", 0x868985, 0x535956, 0xabb5ac},
  [DOOR] = {"door", 0x5f6762, 0x303633, 0xbf8c43},
  [STEEL] = {"steel", 0x434d4a, 0x26302f, 0x87918d},
  [RACK] = {"rack", 0x414947, 0x202927, 0x6fb8a5},
  [CONSOLE] = {"console", 0x566364, 0x283333, 0x749da4},
};

static int between(int x, int lo, int hi)
{
  return x >= lo && x < hi;
}

static uint32_t color_at(enum surface surface, int x, int y)
{
  const struct palette *p = &materials[surface];
  switch (surface) {
  case FLOOR:
    if (x % 64 < 2 || y % 64 < 2) return p->edge;
    if (x % 64 < 4 || y % 64 < 4) return p->accent;
    break;
  case CEILING:
    if (x < 2 || y < 2 || x > 125 || y > 125) return p->edge;
    if (between(x, 9, 112) && between(y, 53, 63)) return p->accent;
    if (between(x, 6, 116) && between(y, 49, 67)) return p->edge;
    if (y % 3 == 0) return p->base - 0x030303;
    break;
  case PANEL:
    if (x < 3 || x > 124 || y > 118) return p->edge;
    if (x < 7 || x > 121 || y == 112 || y == 8) return p->accent;
    if (y > 100) return p->edge + 0x111111;
    break;
  case CONCRETE:
    if (y < 3 || y > 119) return p->edge;
    if (y == 7 || y == 106) return p->accent;
    if (y > 94) return p->edge + 0x080a0c;
    if (y % 29 == 4) return p->edge + 0x191919;
    break;
  case DOOR:
    if (x < 6 || x > 121 || y < 5 || y > 122) return p->edge;
    if (between(y, 100, 112)) return ((x + y) / 7) % 2 ? p->accent : p->edge;
    if (between(x, 28, 99) && between(y, 20, 33)) return p->accent;
    if (between(x, 13, 27) && between(y, 55, 72)) return p->edge;
    if (between(x, 18, 39) && between(y, 61, 65)) return 0xb8baaa;
    if (x == 49 || x == 78 || y == 88) return p->edge;
    break;
  case STEEL:
    if (x < 3 || x > 124 || y < 4 || y > 123) return p->edge;
    if (y == 7 || y == 120) return p->accent;
    break;
  case RACK:
    if (x < 7 || x > 120 || y < 5 || y > 122) return p->edge;
    if (between(x, 17, 109) && between(y, 10, 113)) {
      if (between(x, 94, 103) && y % 16 == 5) return p->accent;
      if (between(x, 26, 80) && y % 16 < 3) return 0x687775;
      if (y % 16 < 6 || x % 5 == 0) return p->edge;
    }
    break;
  case CONSOLE:
    if (between(x, 26, 105) && between(y, 24, 75)) {
      int trace = 48 + ((x / 8) % 3 - 1) * 6;
      return y == trace ? p->accent : 0x213737;
    }
    if (between(x, 28, 103) && between(y, 83, 100) && x % 13 < 8) return 0xb1996e;
    if (x < 4 || x > 123 || y < 11 || y > 115) return p->edge;
    break;
  }
  return p->base;
}

static void write_material(struct writer *w, enum surface surface)
{
  bytes(w, "BM", 2);
  u32(w, 54 + SIDE * SIDE * 3);
  u32(w, 0);
  u32(w, 54);
  u32(w, 40);
  u32(w, SIDE);
  u32(w, SIDE);
  u16(w, 1);
  u16(w, 24);
  zeroes(w, 24);
  uint32_t noise = (uint32_t)surface * 8191 + 9;
  for (int y = SIDE - 1; y >= 0; y--) {
    for (int x = 0; x < SIDE; x++) {
      noise = noise * 1664525u + 1013904223u;
      int grain = (int)((noise >> 24) % 17) - 8;
      int coarse = ((x / 7 + y / 5) % 3 - 1) * 2;
      uint32_t rgb = color_at(surface, x, y);
      uint8_t pixel[3];
      for (int i = 0; i < 3; i++)
        pixel[i] = (uint8_t)((int)((rgb >> (8 * i)) & 255u) + grain + coarse);
      bytes(w, pixel, sizeof pixel);
    }
  }
}

int main(int argc, char **argv)
{
  if (argc != 2) {
    fprintf(stderr, "Usage: %s map-material-directory\n", argv[0]);
    return 2;
  }
  for (unsigned i = 0; i < sizeof materials / sizeof materials[0]; i++) {
    struct writer bmp = {0};
    write_material(&bmp, (enum surface)i);
    char path[1024];
    int n = snprintf(path, sizeof path, "%s/%s.bmp", argv[1], materials[i].name);
    if (n < 0 || (size_t)n >= sizeof path || write_file(path, &bmp))
      return 1;
  }
  return 0;
}
