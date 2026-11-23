# Format Specification — `.cmp` (`DNSE`) and `.wav` Audio (FMT-6)

## Overview
All 3,877 voice, radio, footstep, gunshot, and music cues in `Sound.res` use the `DNSE` (`0x45534e44`, version `0x00000100`) variable-bit DPCM `.cmp` format; fallback samples in `SWATDATA/Defaults/*.wav` use standard 16-bit PCM RIFF `WAVE`.

## Playback table observations (2026-11-17)

SCN `soundent.SoundName` is a table key, not necessarily a PCM basename.
`Sounds` rows supply key, filename, volume percent, minimum/maximum range and
loop flag. Classic maps use letter-prefixed mission sound DATs; GOTY archives
reuse `data/missionsounds.dat`, requiring lookup scoped to the current archive.
`spawnflags & 1` identifies startup-enabled sound objects in the tested maps.
Zero maximum range is treated as non-positional; finite ranges control
attenuation. Loader/runtime tests and limitations are in
[the parity investigation](parity-20261117.md). MissionA and AbandonedGOTY
produce ambient PCM through this path with the replay digest unchanged.

Second finishing pass: checked integer parsing now clamps numeric overflow and
uses safe defaults on garbage flags/loop fields. Dialog tables, multi-line
sequences, startup/touch scheduling and captions are implemented in presentation
state, with exact mission cue-count and replay-isolation tests. Cache eviction
retains active/ambient/ready PCM while allowing more than 128 distinct cues.
See [dialog DAT observations](dialog-dat.md) for facts and remaining script gaps.

The present DNSE decoder was not independently verified against original PCM
in this follow-up. Nonzero playback does not establish audio fidelity. Complete
missiondialog script parity, music/animation cues and device underrun behavior
remain open.

Fifth pass: permanent cache pressure no longer holds the radio queue forever.
Pinned ambient/active/ready clips remain ineligible for eviction. After two
30-tick cache backoffs, one queue head may own up to 120 seconds of dedicated
PCM outside the shared 16 MiB cache. If that allocation fails too, the occurrence
is dropped; its cue is not permanently marked invalid. This bounds head wait
to 60 advancing sim ticks, excluding time spent playing its preceding line.
The dedicated PCM is released at reset/shutdown and replaced only after its
voice finishes. Synthetic tests cover two successive long radio lines while
three out-of-range ambient clips permanently pin most of the shared cache.
See [fifth-pass acceptance](parity-20261118-fifth.md) for sanitizer limitations
and outstanding VIM1S measurement.

## Music routing evidence (fourth pass, 2026-11-18)

The shipped Worldcraft FGD declares default stealth/dynamic music properties
on worldspawn and separate music properties on cells. A private C11 metadata
probe across all 28 installed maps counts 28 worldspawn entities (two with
nonempty music defaults) and 880 cells, of which 873 have nonempty music names
other than `0`/`None`. These are routing inputs, not a measurement of the
original runtime's selection/fallback rules.

Global SOUNDS.DAT labels columns after the six existing sound fields as
fade-in, fade-out and preload. The shipped editor sample supplies fractional,
distinct fade durations on its looping music rows. Of 1,469 mission `Sounds`
rows examined across the catalog, 523 include both fade columns; this count
includes sound effects and repeated per-map table use, not 523 unique tracks.
Maps.dat independently documents its two music fields as loading cues.

Sixth pass implements bounded decoded-PCM streaming for CMP/WAV, predictor and
resampling-phase rewind, two overlapping fade envelopes and scene routing.
Each stream owns at most 8 MiB of encoded data and an 8,192-frame mono PCM
ring (16 KiB). VFS checks both compressed scratch and encoded sizes before
allocating. The largest of the owner's 3,877 Sound.res entries is 2,547,168
bytes, below that encoded limit. Encoded data is retained in memory; this is
incremental PCM decoding, not incremental archive inflation or disk I/O.
The main thread loads and pumps; the callback consumes PCM and advances gains,
without file access, allocation or decoding. Release/acquire ring indices keep
the producer from overwriting samples that the callback has not consumed.

Only referenced music rows are retained, so long effect tables cannot consume
the music-route capacity. Mission sound tables override global rows. Cell keys
are selected using the local listener and mode, with worldspawn defaults for
missing cell keys. Treating `None`/`0` as silence, retaining the current track
on an invalid replacement, and deferring a third selection until one outgoing
fade finishes are **implementation inferences needing original probes**.
An unchanged route does not restart a completed one-shot. Menu, mission and
rewind transitions clear streams. Music does not occupy SA effect/radio slots.

Synthetic tests compare incremental CMP output with the full decoder, check
WAV interpolation, loop rewind, irregular callback chunks, exact fade durations,
one-shot completion, bounded rings, table precedence, local co-op routing,
mode/silence changes and reset cleanup. No simulation state is changed.
Loading-screen lifetime, shell music, original selection/transition timing,
underrun behavior on target hardware and VIM1S budget measurements remain open.
See [sixth-pass acceptance](parity-20261118-sixth.md).

## `.cmp` (`DNSE`) Layout
- **32-Byte Header (little-endian):**
  - `0x00`: Magic `"DNSE"` (`0x45534e44`)
  - `0x04`: Version (`0x00000100`)
  - `0x08`: `u32 comp_bytes` (bitstream byte length starting at `0x20`)
  - `0x0C`: `u32 pcm_bytes` (uncompressed 16-bit PCM byte length; sample count = `pcm_bytes / 2`)
  - `0x10`: `u32 sample_rate` (typically `22050` Hz)
  - `0x14`: `u32 bits_per_sample` (`16`)
  - `0x18..0x1F`: reserved (`0`)
- **2nd-Order Differential PCM Integrator & 32-Bit Word Bitstream (`0x20 .. 0x20 + comp_bytes`):**
  - Verified against real SWAT 3 `.cmp` assets (`Click.cmp`, `BriefingDay.cmp`, `Gunshot_AR15.cmp`, `Movement_HardwoodFloor_1.cmp`, `MedalMusic.cmp`; format behavior documented in `induktio/swat3-tools`):
  - Bits are unpacked from consecutive 32-bit little-endian words starting at `0x20`. When an `n`-bit read crosses a 32-bit word boundary (`(bit_pos & 31) + n > 32`), the high `n1 = 32 - (bit_pos & 31)` bits come from the current word and the low `n2 = n - n1` bits come from the next word (`(hi << n2) | lo`).
  - Current magnitude width `w` starts at `0`; `d2` (first difference) starts at `0`; `smp` starts at `0`.
  - Per output sample: read 1 sign bit `s` and `w` magnitude bits `m`. If `s == 1 && m == 0` (escape), read a new 4-bit width `w = bits(4)` and repeat; otherwise `d1 = s ? -(int)m : (int)m`, `d2 += d1`, `smp += d2`, `sample = clamp16(smp * 32)`.

### Deployment loading cues

Menu deployment shows a loading screen before opening the mission. The
selected standard entry and starting mode supply the loading cue from
the mission catalog. The engine resolves that key through the selected
mission's sound tables, including the flat legacy tables. If the key has
no table row, it can name the audio file directly. Missing or explicitly silent cues leave loading silent.

A producer fills the existing bounded PCM ring while the main thread loads
and renders the scene. The cue stops when the first gameplay frame is
presented, or when deployment fails. The mission's cell and worldspawn
music rules then apply, with `maps.dat` entrypoint music (`entrypoints[0].stealth_music` /
`dynamic_music`) filling missing `worldspawn` defaults across classic maps and flat
legacy rows resolved alongside `[Sounds]` blocks. Gunfire, C2 charges, and
flashbangs hold a 15-second dynamic combat music escalation hysteresis while
playing. Outside gameplay/loading (`SWAT3_UI_DEBRIEF`, `SWAT3_UI_MAIN_MENU`,
briefing screens), `swat3_audio_shell_music` streams menu/debrief music
(`MedalMusic` on mission complete, `BriefingNight` on failed debrief, and
`BriefingDay` in the shell) through `SOUNDS.DAT` global rows or raw clip fallback.

### Data-Driven Effect, Footstep, Weapon, and Door Resolution

Gameplay audio events retain the active mission's layered sound tables
(`global -> shared -> mission -> legacy -> mods`) plus `Global/SOUNDS.DAT`
for exact and wildcard prefix matching (`DropPistol*`, `DropRifle*`, `Bodyfall_*`,
`bullet_glass*`, `bullet_metal*`, `ric*`, `Picklock`, `PickLockDone`,
`disarmed`, `cuff`, `Closetexit`, `fb_throw`, `csg_explode`). Weapons resolve
`guns.dat` `Sound` / `DrySound` and reload `MagOut_*`, `MagIn_*`, `Load_1187`,
`Magin_Benelli`, `Rack_*` keys. Doors query nearest door `SoundType` (`_startopening`,
`_startclosing`, `_cantopen`) with `Structural_FrontDoorOpen_1` fallback, and
footsteps classify standing floor polygons (`carpet`, `water`, `mud`, `gravel`,
`creaky wood`, `brick`, `metal grate`, `metal`, `hardwood`/`rug`) via
`swat3_sim_floor_material`.
