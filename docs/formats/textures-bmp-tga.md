# Format Specification — `.bmp` and `.tga` Images (FMT-3)

## Overview
World textures (`SWATDATA/Textures/**/*.bmp`, `mission/textures/*.bmp`), shell screens (`SWATDATA/Shellart/**/*.bmp`), HUD reticles (`SWATDATA/UI/*.bmp`), and character/item skins (`SWATDATA/Characters/**/*.bmp`, `SWATDATA/Items/**/*.bmp`) use Windows DIB `.bmp` (8-bit indexed and 24-bit BGR) plus Truevision `.tga` (24/32-bit uncompressed type 2 and RLE type 10).

## Layout & Transparency Rules
- **BMP (`"BM"`, 14-byte file header + 40-byte `BITMAPINFOHEADER`):**
  - Little-endian width (`+18`, `i32`), height (`+22`, `i32`, positive = bottom-up rows, negative = top-down), bit count (`+28`, `u16`: 8, 16, 24, or 32), compression (`+30`, `u32`: 0 = `BI_RGB`, 1 = `BI_RLE8`).
  - 8-bit indexed BMPs store up to 256 `BGRA` palette entries immediately after the DIB header; rows are padded to 4-byte multiples.
  - UI/sprite transparency key: palette index 0 or pure magenta `(R=255, G=0, B=255)` / pure cyan `(R=0, G=255, B=255)` on HUD/reticle overlays when colorkeyed.
- **TGA (18-byte header):**
  - `id_len` (`+0`, `u8`), `img_type` (`+2`, `u8`: 2 = uncompressed truecolor, 10 = RLE truecolor), `width` (`+12`, `u16`), `height` (`+14`, `u16`), `bpp` (`+16`, `u8`: 24 or 32), `desc` (`+17`, `u8`: bit 5 = top-origin).

## HUD and shell strips (owner-data probes, 2026-11-17)

`ui_Hel_11pt_blue.bmp` is 1675x19. Its first row contains 223
RGB(55,55,0) boundaries, including a leading sentinel and the space slot.
Glyphs follow byte order; the marker row is excluded from the drawn region.
ASCII alignment was verified using the runtime weapon label and radio text.
`ui_EKG_100.BMP` is 84x45, containing two 42x45 animation frames. Main-menu
button strips have three horizontal states. The main background is 800x600;
the matching hit rectangles use the Main_Main offsets in MENU.DAT.
These original assets are loaded only from the owner's VFS at runtime.
