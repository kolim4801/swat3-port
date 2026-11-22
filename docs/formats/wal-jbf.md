# WAL textures and JBF browser caches

The English GOG GOTY `Swatdata.res` contains 318 WALs and three JBFs.
Both readers take a byte buffer and retain views into it. WAL keeps
metadata by value. JBF owns an entry array, released with
`swat3_fmt_free_jbf`. Keep the input buffer alive for every view.

## WAL

This corpus uses a 100-byte mip-texture header and four 8-bit indexed
mip levels. The header is little-endian. Fixed strings may use all 32
bytes and the reader appends a C terminator to its copy.

| Offset | Field |
|---|---|
| `0x00` | Texture name, 32 bytes |
| `0x20` | Width followed by height, both u32 |
| `0x28` | Four u32 mip offsets relative to file start |
| `0x38` | Next animation texture name, 32 bytes |
| `0x58` | Three u32 words for flags, contents and value |

Mips `0..3` hold `width >> i` by `height >> i` bytes, one palette index per
pixel. Each range must fit the input and follow the previous level without
overlap. The corpus uses contiguous ranges ending at EOF. The palette is
external to this format (`Tools/Worldcraft/WC.PAL`, raw 768-byte RGB table).
Preserve the three trailing header words (`flags`, `contents`, `value`).

### Runtime routing (`PAR-D23`)

- **Mission JPEGs:** `swat3_fmt_load_jpg` (`src/fmt/jpeg.c`, dispatched from
  `swat3_fmt_load_image` on `0xFF 0xD8`) decodes 8-bit Baseline/Extended-Sequential
  JFIF (`SOF0`/`SOF1`) textures, skipping embedded `APPn` thumbnails by segment
  length and clipping partial edge MCUs cleanly (`CivilUnrest` `city_conc02.jpg`
  at `256x256` with Photoshop `APP13`; `MissionK` `door60S.jpg` at `458x200`).
- **`sample_1` WAL + `WC.PAL`:** `swat3_vfs_slurp_world_texture` resolves
  `swatdata/textures/sample_1/<name>.{bmp,tga,jpg,wal}` in `WORLD_SHARED` and
  `WORLD_OVERRIDE`, so all 51 `.wal`-only `sample_1` materials resolve alongside
  the 267 `.bmp`/`.wal` pairs. `swat3_tex_cache` lazily loads `tools/worldcraft/wc.pal`
  into `swat3_fmt_wal_to_image` (with a grayscale/colorkey fallback if absent)
  and records `is_wal` and trailing metadata on `swat3_tex_entry`.

## JBF

The Paint Shop Pro browser cache starts with the 16-byte NUL-terminated
signature `JASC BROWS FILE`. At 16 it has u16 version 1, at 18 a byte 3
and at 19 the u32 entry count. A NUL-terminated directory string begins at
23. The file can contain incidental text and padding in the rest of the
1,024-byte header, after which entries follow consecutively. The directory
is metadata seen in the archive and must never be used as a host path.

Each entry starts with a u32 filename length and that many filename
bytes. They are followed by six u32 fields for source width, height, bit
depth, file size, timestamp word and ordinal. The next 40 bytes are a
BITMAPINFOHEADER for a positive-height, one-plane, 8-bit DIB with
compression word 0. The stream starts immediately after that header and
holds palette indices. The decoded size is the DIB's image size
field, equal to the thumbnail row pitch rounded up to four bytes times
height.

The bytes immediately after that header use packet compression. The
bottom seven bits of a control byte give a nonzero count. With bit 7
clear, copy that many literal bytes. With bit 7 set, repeat the single
following byte count times. An entry ends when its declared decoded size
is reached. Packets must fit the
input and decoded size, and the final entry ends at EOF.
`swat3_fmt_unpack_jbf_thumbnail` emits the bottom-up DIB indices and row
padding into caller storage.

The three cache counts are 5 in Restore, 43 in GlobalDecals and 74 in
GlobalSprites (`122` total thumbnails). Zero shipped runtime assets
(`.scn`, `.sse`, `.con`, `.dat`) read `pspbrwse.jbf`; runtime playback does
not consume JBF files, and any browser/authoring tool support stays under
offline editor scope (`PAR-OWN` / `D-006`).

## Verification

Synthetic tests cover mip bounds and metadata, literal and repeat packets,
DIB row padding, truncation and packet overrun. The owner test reads all
three caches through the VFS and expands all 122 thumbnails. For a complete
WAL sweep, pass the archive's WAL member list to the same test binary.

```sh
export TMPDIR=/srv/storage/tmp
export SWAT3_TEST_GAMEDATA=/path/to/private/install
cmake -S . -B build -DSWAT3_TEST_GAMEDATA="$SWAT3_TEST_GAMEDATA"
cmake --build build --target test_tactical_fmt test_mission_fmt
ctest --test-dir build -R '^(tactical|mission)_fmt' --output-on-failure
unzip -Z1 "$SWAT3_TEST_GAMEDATA/Swatdata.res" |
  rg -i '\.wal$' | build/tests/test_tactical_fmt --wal-list
```
