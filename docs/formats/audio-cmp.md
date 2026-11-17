# Format Specification — `.cmp` (`DNSE`) and `.wav` Audio (FMT-6)

## Overview
All 3,877 voice, radio, footstep, gunshot, and music cues in `Sound.res` use the `DNSE` (`0x45534e44`, version `0x00000100`) variable-bit DPCM `.cmp` format; fallback samples in `SWATDATA/Defaults/*.wav` use standard 16-bit PCM RIFF `WAVE`.

## `.cmp` (`DNSE`) Layout
- **32-Byte Header (little-endian):**
  - `0x00`: Magic `"DNSE"` (`0x45534e44`)
  - `0x04`: Version (`0x00000100`)
  - `0x08`: `u32 comp_bytes` (bitstream byte length starting at `0x20`)
  - `0x0C`: `u32 pcm_bytes` (uncompressed 16-bit PCM byte length; sample count = `pcm_bytes / 2`)
  - `0x10`: `u32 sample_rate` (typically `22050` Hz)
  - `0x14`: `u32 bits_per_sample` (`16`)
  - `0x18..0x1F`: reserved (`0`)
- **Quantizer Step Table (`4096` entries, midpoint `2047`):**
  - Linear symmetric step table parameterized by `(max_delta = 65535, steps = 4095, half = 2047)`:
    `table[2047 + k] = trunc(65535.0 * k / 2047.0)` and `table[2047 - k] = -table[2047 + k]`, with `table[0] = -65535` and `table[4095] = +65535`.
- **LSB-First Bitstream (`0x20 .. 0x20 + comp_bytes`):**
  - Bits are consumed LSB-first from 32-bit little-endian words.
  - Current magnitude width `w` starts at `0`; `step_idx` starts at `2047`; `acc` starts at `0`.
  - Per output sample: read 1 sign bit `s` and `w` magnitude bits `m`. If `s == 1 && m == 0` (redundant negative zero escape), read a new 4-bit width `w = bits(4)` and then read `s = bits(1)` and `m = bits(w)`.
  - `delta_idx = s ? -(int)m : (int)m`; `step_idx = clamp(step_idx + delta_idx, 0, 4095)`; `acc = clamp16(acc + table[step_idx])`.
