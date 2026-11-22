# Shellart bitmap fonts

The owner archive has 50 BMPs under `SWATDATA/Shellart/Fonts/` and five
additional multiplayer chat-font BMPs below `SWATDATA/Shellart/Multiplayer/`.
They are uncompressed bottom-up 24-bit Windows BMPs with aligned rows.
Use Windows BMP decoding to obtain top-down pixels.

The top image row stores ordered metric columns. Non-magenta pixels mark
positions, with four black pixels past the metrics in the 20-point
Establishment atlas. Marker colors vary between faces and sometimes
within one atlas. Adjacent markers and different marker counts are
present in retail data. Some Helvetica faces use near-magenta
backgrounds, covered by the existing BMP color key.

`swat3_fmt_load_bitmap_font` returns the decoded atlas and metric x
positions in ascending order. It makes the metric row transparent while
retaining atlas coordinates. The layout consumer needs the original
byte-to-glyph mapping and spacing rules, especially for the variable
marker counts and trailing blank columns.

This inventory supplements the [PAR-R4 indexes](../plan/MASTER-PLAN.md#14-feature-inventory-parity-source-of-truth).
Paths are relative to `SWATDATA/Shellart/`. The owner test compares dimensions,
metric count and first and last marker columns for each member.

| Path | Width | Height | Marks | First x | Last x |
|---|---:|---:|---:|---:|---:|
| `Fonts/Arial_15pt_BLUE_Vest.bmp` | 1356 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_COPPER_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_GRAY_Vest.bmp` | 1381 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_GREEN_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_LtBLUE_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_LtGRAY_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_LtRED_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_ORANGE_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_Pink_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_PstlGREEN_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_PURPLE_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_RED_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_WHITE_Vest.bmp` | 1381 | 19 | 224 | 3 | 1304 |
| `Fonts/Arial_15pt_YELLOW_Vest.bmp` | 1368 | 19 | 224 | 3 | 1304 |
| `Fonts/Baz_15pt_BEIGE_#field.bmp` | 1729 | 24 | 220 | 2 | 1700 |
| `Fonts/Baz_15pt_BEIGE_PIS.bmp` | 1733 | 24 | 224 | 2 | 1708 |
| `Fonts/Baz_15pt_Dk_BLUE_LButtons.bmp` | 1729 | 24 | 224 | 2 | 1708 |
| `Fonts/Baz_15pt_Dk_GREY_LButtons.bmp` | 1729 | 24 | 224 | 2 | 1708 |
| `Fonts/Baz_15pt_GOLD_LButtons.bmp` | 1717 | 24 | 224 | 2 | 1708 |
| `Fonts/Baz_15pt_GOLD_PIS.bmp` | 1729 | 24 | 224 | 2 | 1708 |
| `Fonts/Baz_15pt_grey.bmp` | 1737 | 24 | 220 | 2 | 1700 |
| `Fonts/Baz_15pt_Lt_BLUE_LButtons.bmp` | 1721 | 24 | 224 | 2 | 1708 |
| `Fonts/Baz_15pt_Lt_BLUE_PIS.bmp` | 1741 | 24 | 224 | 2 | 1708 |
| `Fonts/Baz_15pt_Lt_BLUE_Prompt.bmp` | 1737 | 24 | 224 | 2 | 1708 |
| `Fonts/Baz_15pt_red.bmp` | 1737 | 24 | 220 | 2 | 1700 |
| `Fonts/Baz_15pt_white.bmp` | 1737 | 24 | 220 | 2 | 1700 |
| `Fonts/Baz_20pt_Lt_BLUE_Estab.bmp` | 2339 | 26 | 224 | 2 | 2301 |
| `Fonts/default_font.bmp` | 4000 | 26 | 220 | 2 | 2293 |
| `Fonts/Hel_11pt_blue.bmp` | 2187 | 19 | 224 | 2 | 1664 |
| `Fonts/Hel_11pt_blue_debrief.bmp` | 2187 | 19 | 224 | 2 | 1669 |
| `Fonts/Hel_11pt_Blue_GearSlot.bmp` | 2187 | 15 | 224 | 2 | 1456 |
| `Fonts/Hel_11pt_Blue_general_text.bmp` | 1449 | 16 | 227 | 2 | 1444 |
| `Fonts/Hel_11pt_gold.bmp` | 2187 | 19 | 225 | 2 | 1666 |
| `Fonts/Hel_11pt_Gold_Debrief.bmp` | 2187 | 15 | 224 | 2 | 1456 |
| `Fonts/Hel_11pt_Gold_GearSlot.bmp` | 2187 | 15 | 224 | 2 | 1456 |
| `Fonts/Hel_11pt_Gold_general_text.bmp` | 1449 | 16 | 227 | 2 | 1444 |
| `Fonts/Hel_11pt_gray.bmp` | 2187 | 19 | 223 | 2 | 1662 |
| `Fonts/Hel_11pt_Gray_general_text.bmp` | 1449 | 16 | 227 | 2 | 1444 |
| `Fonts/Hel_11pt_GREEN_Briefing.bmp` | 2187 | 15 | 224 | 2 | 1456 |
| `Fonts/Hel_11pt_GREEN_Briefing_bad.bmp` | 2187 | 15 | 224 | 2 | 1456 |
| `Fonts/Hel_11pt_Green_general_text.bmp` | 1449 | 16 | 227 | 2 | 1444 |
| `Fonts/Hel_11pt_purple.bmp` | 2187 | 19 | 223 | 2 | 1662 |
| `Fonts/Hel_11pt_red.bmp` | 2187 | 19 | 223 | 2 | 1662 |
| `Fonts/Hel_11pt_Red_Briefing.bmp` | 2187 | 15 | 224 | 2 | 1456 |
| `Fonts/Hel_11pt_Red_Briefing_bad.bmp` | 2187 | 15 | 224 | 2 | 1456 |
| `Fonts/Hel_11pt_Red_general_text.bmp` | 1449 | 16 | 227 | 2 | 1444 |
| `Fonts/Hel_11pt_Tan_inventory#.bmp` | 2187 | 15 | 224 | 2 | 1456 |
| `Fonts/Hel_12pt_BLUE-Element.bmp` | 2173 | 16 | 226 | 2 | 1406 |
| `Fonts/Hel_12pt_blue.bmp` | 2173 | 16 | 227 | 2 | 1443 |
| `Fonts/Hel_12pt_GOLD-Slides.bmp` | 2173 | 16 | 224 | 2 | 1404 |
| `Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_copper.bmp` | 1675 | 19 | 223 | 2 | 1662 |
| `Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_ltBlue.bmp` | 1675 | 19 | 223 | 2 | 1662 |
| `Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_ltGray.bmp` | 1675 | 19 | 223 | 2 | 1662 |
| `Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_ltRed.bmp` | 1675 | 19 | 223 | 2 | 1662 |
| `Multiplayer/SWAT3_MPV2.0_SHELLUI/Fonts/chat fonts/ui_Hel_11pt_PstlGreen.bmp` | 1675 | 19 | 223 | 2 | 1662 |

## Glyph cell geometry and character mapping (`PAR-D16a`)

- **Start-edge cells `[marks[k], marks[k + 1])`:** Each row-0 non-magenta
  marker `marks[k]` is the first column of glyph cell `k` (column range
  `[0 .. marks[0] - 1]` contains a single baseline registration dot). For the
  final marker `k = nmarks - 1`, `swat3_fmt_load_bitmap_font` scans rows
  `1 .. h - 1` up to `max_ink_x` and sets `last_cell_w = max_ink_x + 2 -
  marks[k]` so trailing blank buffer padding (e.g. `default_font.bmp` `w =
  4000` past `x = 2305`) is excluded.
- **ASCII `0x20..0x7E`:** Across all 55 Shellart/chat atlases (`220..227`
  markers), cell `0` is `' '` (`0x20`, zero ink) and cells `1..94` are `'!'`
  (`0x21`) through `'~'` (`0x7E`). Narrow-separator faces (`marks[1] -
  marks[0] < 4`, such as `Baz_15pt_*`, `Arial_15pt_*_Vest`, `Hel_11pt_*_GearSlot`,
  `Hel_12pt_*`, and `default_font`) derive space advance as `(marks[34] -
  marks[33] + 1) / 2` (half `'A'` width).
- **Variant alignment (`220..227` marks):** Between `0x7F` and `0xA0`, font
  variants omit different undefined CP1252 slots (`127..131`), and `227`-mark
  `general_text` / `Hel_12pt_blue` atlases append 1-row baseline registration
  ticks (`224..226`) after `'ÿ'` (`223`). `swat3_bitmap_font_glyph` locates the
  `0xA0` NBSP anchor (`128` for `nmarks == 227`, otherwise first empty cell in
  `126..131` with `nmarks - 94` fallback) so `0x20..0x7E` and `0xA0..0xFF`
  align cleanly across every color variant and the 5 MP chat fonts.
