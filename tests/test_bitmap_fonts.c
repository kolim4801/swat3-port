/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_bitmap_fonts: Shellart (220-227 markers) & 5 MP chat font glyph metrics (PAR-D16a). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fmt/shell.h"
#include "vfs/vfs.h"

#define CHECK(c) do { \
  if (!(c)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
    return 1; \
  } \
} while (0)

static void put_u16(uint8_t *p, uint16_t v)
{
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
  p[2] = (uint8_t)((v >> 16) & 0xffu);
  p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static int build_synthetic_font_bmp(size_t nmarks, size_t zero_a0, unsigned sp_w,
                                    unsigned trailing_pad, uint8_t **out_buf, size_t *out_len)
{
  unsigned width = 4u + (unsigned)nmarks * 10u + trailing_pad;
  unsigned height = 6u;
  unsigned stride = (width * 3u + 3u) & ~3u;
  size_t total = 54u + (size_t)stride * height;
  uint8_t *bmp = calloc(1, total);
  if (!bmp) return -1;
  bmp[0] = 'B'; bmp[1] = 'M';
  put_u32(bmp + 2, (uint32_t)total);
  put_u32(bmp + 10, 54u);
  put_u32(bmp + 14, 40u);
  put_u32(bmp + 18, width);
  put_u32(bmp + 22, height);
  put_u16(bmp + 26, 1u);
  put_u16(bmp + 28, 24u);

  /* Fill entire bitmap magenta (255, 0, 255) */
  for (unsigned y = 0; y < height; y++) {
    uint8_t *row = bmp + 54u + (size_t)y * stride;
    for (unsigned x = 0; x < width; x++) {
      row[x * 3u + 0] = 255u;
      row[x * 3u + 1] = 0u;
      row[x * 3u + 2] = 255u;
    }
  }

  /* Row 0 in bottom-up BMP is top row (y = height - 1 in file) */
  uint8_t *top = bmp + 54u + (size_t)(height - 1u) * stride;
  uint8_t *ink_row = bmp + 54u + (size_t)(height - 3u) * stride;
  unsigned cur_x = 2u;
  for (size_t k = 0; k < nmarks; k++) {
    top[cur_x * 3u + 0] = 0u;
    top[cur_x * 3u + 1] = 255u;
    top[cur_x * 3u + 2] = 255u;

    unsigned cw = (k == 0u) ? sp_w : (k == 33u ? 10u : (k == 41u ? 3u : 7u));
    /* Leave cell 0 and zero_a0 un-inked (and baseline ticks >= 224 on 227) */
    if (k > 0u && k != zero_a0 && !(nmarks == 227u && k >= 224u)) {
      ink_row[cur_x * 3u + 0] = 240u;
      ink_row[cur_x * 3u + 1] = 240u;
      ink_row[cur_x * 3u + 2] = 240u;
      if (k == nmarks - 1u) {
        ink_row[(cur_x + 5u) * 3u + 0] = 240u;
        ink_row[(cur_x + 5u) * 3u + 1] = 240u;
        ink_row[(cur_x + 5u) * 3u + 2] = 240u;
      }
    }
    cur_x += cw;
  }
  *out_buf = bmp;
  *out_len = total;
  return 0;
}

static int cell_has_ink(const struct swat3_bitmap_font *f, const struct swat3_glyph_metric *m)
{
  for (unsigned y = 1; y < f->image.h; y++) {
    const uint32_t *row = f->image.px + (size_t)y * f->image.w;
    for (unsigned x = m->x; x < m->x + m->w && x < f->image.w; x++) {
      if (row[x] & 0xffu)
        return 1;
    }
  }
  return 0;
}

static int test_synthetic_variants(void)
{
  static const struct { size_t nm, a0; unsigned sp, pad; } cases[4] = {
    { 220u, 127u, 2u, 400u },
    { 223u, 128u, 8u, 40u },
    { 224u, 131u, 2u, 40u },
    { 227u, 127u, 2u, 40u }
  };
  unsigned adv_A[4] = {0}, adv_I[4] = {0}, adv_uml[4] = {0};

  for (int i = 0; i < 4; i++) {
    uint8_t *buf = NULL;
    size_t len = 0;
    CHECK(build_synthetic_font_bmp(cases[i].nm, cases[i].a0, cases[i].sp,
                                   cases[i].pad, &buf, &len) == 0);
    struct swat3_bitmap_font f;
    CHECK(swat3_fmt_load_bitmap_font(buf, len, &f) == 0);
    free(buf);
    CHECK(f.nmarks == cases[i].nm);

    struct swat3_glyph_metric sp, bang, gA, gI, tilde, copy_g, uml_g;
    CHECK(swat3_bitmap_font_glyph(&f, ' ', &sp) == 0 && sp.valid && sp.w == 0u);
    CHECK(sp.advance == (cases[i].sp < 4u ? 5u : 8u));

    CHECK(swat3_bitmap_font_glyph(&f, '!', &bang) == 0 && bang.valid && bang.w == 7u);
    CHECK(swat3_bitmap_font_glyph(&f, 'A', &gA) == 0 && gA.valid && gA.w == 10u);
    CHECK(swat3_bitmap_font_glyph(&f, 'I', &gI) == 0 && gI.valid && gI.w == 3u);
    CHECK(swat3_bitmap_font_glyph(&f, '~', &tilde) == 0 && tilde.valid && tilde.w == 7u);
    CHECK(swat3_bitmap_font_glyph(&f, (uint8_t)0xA9u, &copy_g) == 0 && copy_g.valid);
    CHECK(swat3_bitmap_font_glyph(&f, (uint8_t)0xFCu, &uml_g) == 0 && uml_g.valid);

    CHECK(cell_has_ink(&f, &gA));
    CHECK(cell_has_ink(&f, &tilde));
    CHECK(cell_has_ink(&f, &copy_g));
    CHECK(cell_has_ink(&f, &uml_g));
    if (cases[i].nm == 220u)
      CHECK(uml_g.w == 7u); /* Trimmed max_ink_x(+5) + 2, ignoring 400px pad! */

    adv_A[i] = gA.advance;
    adv_I[i] = gI.advance;
    adv_uml[i] = uml_g.advance;

    unsigned meas = swat3_bitmap_font_measure(&f, "AI");
    CHECK(meas == gA.advance + gI.advance);
    swat3_fmt_free_bitmap_font(&f);
  }
  CHECK(adv_A[0] == adv_A[1] && adv_A[0] == adv_A[2] && adv_A[0] == adv_A[3]);
  CHECK(adv_I[0] == adv_I[1] && adv_I[0] == adv_I[2] && adv_I[0] == adv_I[3]);
  CHECK(adv_uml[1] == adv_uml[2] && adv_uml[2] == adv_uml[3]);
  return 0;
}

static int compare_pair_metrics(struct swat3_vfs *vfs, const char *p1, const char *p2)
{
  uint8_t *b1 = NULL, *b2 = NULL;
  size_t n1 = 0, n2 = 0;
  CHECK(swat3_vfs_slurp(vfs, p1, &b1, &n1) == 0);
  CHECK(swat3_vfs_slurp(vfs, p2, &b2, &n2) == 0);
  struct swat3_bitmap_font f1, f2;
  CHECK(swat3_fmt_load_bitmap_font(b1, n1, &f1) == 0);
  CHECK(swat3_fmt_load_bitmap_font(b2, n2, &f2) == 0);
  free(b1); free(b2);

  static const uint8_t sample[] = {
    ' ', '!', '0', '9', '?', '@', 'A', 'I', 'W', 'Z', '[', ']', 'a', 'z', '~',
    0xA9u, 0xC4u, 0xDFu, 0xE9u, 0xFCu
  };
  for (size_t i = 0; i < sizeof sample; i++) {
    struct swat3_glyph_metric m1, m2;
    CHECK(swat3_bitmap_font_glyph(&f1, sample[i], &m1) == 0 && m1.valid);
    CHECK(swat3_bitmap_font_glyph(&f2, sample[i], &m2) == 0 && m2.valid);
    CHECK(m1.w == m2.w && m1.advance == m2.advance);
  }
  CHECK(swat3_bitmap_font_measure(&f1, "SWAT 3 GOTY! [10-David]") ==
        swat3_bitmap_font_measure(&f2, "SWAT 3 GOTY! [10-David]"));
  swat3_fmt_free_bitmap_font(&f1);
  swat3_fmt_free_bitmap_font(&f2);
  return 0;
}

static int run_owner(void)
{
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  if (!root || !*root) {
    printf("SKIP bitmap_fonts_owner: SWAT3_TEST_GAMEDATA not set\n");
    return 77;
  }
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && swat3_vfs_mount_gamedata(vfs, root) == 0);

  static const char *const k_all_fonts[56] = {
    "SWATDATA/Shellart/Fonts/Arial_15pt_BLUE_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_COPPER_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_GRAY_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_GREEN_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_LtBLUE_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_LtGRAY_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_LtRED_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_ORANGE_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_Pink_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_PstlGREEN_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_PURPLE_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_RED_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_WHITE_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Arial_15pt_YELLOW_Vest.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_BEIGE_#field.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_BEIGE_PIS.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_Dk_BLUE_LButtons.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_Dk_GREY_LButtons.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_GOLD_LButtons.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_GOLD_PIS.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_grey.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_Lt_BLUE_LButtons.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_Lt_BLUE_PIS.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_Lt_BLUE_Prompt.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_red.bmp",
    "SWATDATA/Shellart/Fonts/Baz_15pt_white.bmp",
    "SWATDATA/Shellart/Fonts/Baz_20pt_Lt_BLUE_Estab.bmp",
    "SWATDATA/Shellart/Fonts/default_font.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_blue.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_blue_debrief.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Blue_GearSlot.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Blue_general_text.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_gold.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Gold_Debrief.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Gold_GearSlot.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Gold_general_text.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_gray.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Gray_general_text.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_GREEN_Briefing.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_GREEN_Briefing_bad.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Green_general_text.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_purple.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_red.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Red_Briefing.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Red_Briefing_bad.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Red_general_text.bmp",
    "SWATDATA/Shellart/Fonts/Hel_11pt_Tan_inventory#.bmp",
    "SWATDATA/Shellart/Fonts/Hel_12pt_BLUE-Element.bmp",
    "SWATDATA/Shellart/Fonts/Hel_12pt_blue.bmp",
    "SWATDATA/Shellart/Fonts/Hel_12pt_GOLD-Slides.bmp",
    "SWATDATA/Shellart/Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_copper.bmp",
    "SWATDATA/Shellart/Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_ltBlue.bmp",
    "SWATDATA/Shellart/Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_ltGray.bmp",
    "SWATDATA/Shellart/Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_ltRed.bmp",
    "SWATDATA/Shellart/Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_PstlGreen.bmp",
    "SWATDATA/UI/ui_Hel_11pt_blue.bmp"
  };
  static const uint8_t glyphs[] = {
    '!', '?', '@', 'A', 'I', 'W', 'a', 'z', '0', '9', '[', ']', '~',
    0xA9u, 0xC4u, 0xDFu, 0xE9u, 0xFCu
  };

  for (size_t f = 0; f < 56u; f++) {
    uint8_t *buf = NULL;
    size_t len = 0;
    CHECK(swat3_vfs_slurp(vfs, k_all_fonts[f], &buf, &len) == 0);
    struct swat3_bitmap_font font;
    CHECK(swat3_fmt_load_bitmap_font(buf, len, &font) == 0);
    free(buf);
    CHECK(font.nmarks >= 220u && font.nmarks <= 227u);

    struct swat3_glyph_metric sp;
    CHECK(swat3_bitmap_font_glyph(&font, ' ', &sp) == 0 && sp.valid && sp.w == 0u && sp.advance >= 4u);
    for (size_t g = 0; g < sizeof glyphs; g++) {
      struct swat3_glyph_metric m;
      CHECK(swat3_bitmap_font_glyph(&font, glyphs[g], &m) == 0 && m.valid && m.w > 0u);
      CHECK(m.x + m.w <= font.image.w);
      CHECK(cell_has_ink(&font, &m));
    }
    swat3_fmt_free_bitmap_font(&font);
  }

  /* Cross-variant color equality across differing mark counts */
  CHECK(compare_pair_metrics(vfs, "SWATDATA/Shellart/Fonts/Baz_15pt_grey.bmp",
                                  "SWATDATA/Shellart/Fonts/Baz_15pt_Lt_BLUE_Prompt.bmp") == 0);
  CHECK(compare_pair_metrics(vfs, "SWATDATA/Shellart/Fonts/Baz_20pt_Lt_BLUE_Estab.bmp",
                                  "SWATDATA/Shellart/Fonts/default_font.bmp") == 0);
  CHECK(compare_pair_metrics(vfs, "SWATDATA/Shellart/Fonts/Hel_11pt_gray.bmp",
                                  "SWATDATA/Shellart/Fonts/Hel_11pt_blue.bmp") == 0);
  CHECK(compare_pair_metrics(vfs, "SWATDATA/Shellart/Fonts/Hel_11pt_blue.bmp",
                                  "SWATDATA/Shellart/Fonts/Hel_11pt_gold.bmp") == 0);
  CHECK(compare_pair_metrics(vfs, "SWATDATA/Shellart/Fonts/Hel_11pt_gray.bmp",
                                  "SWATDATA/Shellart/Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_copper.bmp") == 0);
  CHECK(compare_pair_metrics(vfs, "SWATDATA/Shellart/Fonts/Hel_12pt_GOLD-Slides.bmp",
                                  "SWATDATA/Shellart/Fonts/Hel_12pt_BLUE-Element.bmp") == 0);
  CHECK(compare_pair_metrics(vfs, "SWATDATA/Shellart/Fonts/Hel_11pt_Blue_general_text.bmp",
                                  "SWATDATA/Shellart/Fonts/Hel_11pt_Gold_general_text.bmp") == 0);

  swat3_vfs_destroy(vfs);
  printf("bitmap_fonts_owner: 56 atlases (220-227 marks), ASCII/Latin-1/space & cross-variant parity OK\n");
  return 0;
}

int main(int argc, char **argv)
{
  if (argc > 1 && !strcmp(argv[1], "--owner"))
    return run_owner();
  CHECK(!test_synthetic_variants());
  return 0;
}
