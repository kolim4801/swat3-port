# Retail Video Container & Codec Architecture (`AVI` / Indeo 5)

Clean-room documentation of SWAT 3: Tactical Game of the Year Edition `.avi` movie files and how `swat3port` decodes and presents them natively without redistribution or build-time FFmpeg linkage.

## 1. Retail Corpus Inventory (24 `.avi` Files)

All 24 `.avi` assets shipped with GOG SWAT 3 TGOTY (`v2.0.0.32`) reside as loose files in the installation directory (`Movies/` / gamedata search paths), resolved case-insensitively by basename via [`swat3_vfs_resolve_loose_basename`](../../src/vfs/vfs.h):

| Category | Basenames | Count |
|---|---|---:|
| Boot / Front-End | `sierra.avi`, `swat_intro.avi` | 2 |
| Career Outcomes | `career_won.avi`, `career_lost.avi` | 2 |
| Career Commendation Medals | `medal1_crop_final.avi`, `medal2_crop_final.avi`, `medal3_crop_final.avi`, `medal4_crop_final.avi` | 4 |
| Tactical Education Modules | `Educ_Movie_Ammo.avi`, `Educ_Movie_DeadlyForce.avi`, `Educ_Movie_Dynamic.avi`, `Educ_Movie_Evac.avi`, `Educ_Movie_Flashlight.avi`, `Educ_Movie_Force.avi`, `Educ_Movie_Lean.avi`, `Educ_Movie_Pie.avi`, `Educ_Movie_Speedload.avi`, `Educ_Movie_Stealth.avi`, `Educ_Movie_StealthHall.avi`, `Educ_Movie_TactLoad.avi` | 12 |
| Briefing / Mission Cutscenes | `PreMovie.avi`, `Plane.avi`, `explosion.avi`, `default.avi` | 4 |
| **Total** | | **24** |

## 2. Container & Stream Formats

Probing all 24 files reveals uniform encoding parameters:

- **Container:** RIFF `AVI ` (`"avi"` demuxer).
- **Video Codec:** Intel Indeo Video 5 (`indeo5` / FourCC `IV50`), pixel format `yuv410p` (9-bpp planar YUV with `4x4` chroma subsampling), `10 fps` or `15 fps` (`r_frame_rate`), dimensions up to `640x480` (capped at `1280x1280` in `src/core/movie.c`).
- **Audio Codec:** Either no audio stream, uncompressed signed 16-bit PCM (`pcm_s16le`, `22050 Hz`, mono `s16`), or Microsoft/IMA ADPCM (`adpcm_ima_wav`, `22050 Hz`, stereo `s16p`).

## 3. Runtime `dlopen` Decoder & Static Fallback (`src/core/movie.c`)

To avoid static or link-time FFmpeg dependencies on minimal targets (such as static ARM64 Khadas VIM1S images) while decoding full Indeo 5 video and audio wherever shared FFmpeg runtime libraries exist:

1. **CMake Header Probe (`CMakeLists.txt`):** When not cross-compiling and `SWAT3_WITH_LIBAV=ON`, CMake checks for `dlfcn.h`, `libavformat/avformat.h`, `libavcodec/avcodec.h`, and `libavutil/avutil.h`, defining `SWAT3_HAVE_LIBAV_HEADERS=1` on `swat3_core`. Only `${CMAKE_DL_LIBS}` is linked.
2. **Runtime Dynamic Loading (`libav_load`):** `swat3_movie_open()` opens the exact major ABI SONAMEs matching the build headers (`libsw` is unnecessary — colorspace conversion is built in):
   - `libavutil.so.<LIBAVUTIL_VERSION_MAJOR>`
   - `libavcodec.so.<LIBAVCODEC_VERSION_MAJOR>`
   - `libavformat.so.<LIBAVFORMAT_VERSION_MAJOR>`
   It verifies matching major runtime versions and confirms both the `"avi"` input demuxer and `"indeo5"` decoder exist, restricting `avformat_open_input` to `"protocol_whitelist=file"`.
3. **Pixel & Sample Conversion:**
   - Video frames in `yuv410p`, `yuv420p`, `rgb24`, `bgr24`, `rgba`, and `bgra` are converted top-down to packed `0xRRGGBBAA` into `swat3_movie.rgba` using `ptrdiff_t` row strides.
   - Audio frames (`u8`, `u8p`, `s16`, `s16p`, `flt`, `fltp`, `1–2` channels) are normalized to interleaved signed 16-bit PCM and passed via `swat3_movie_audio_fn` to `swat3_audio_movie_push()`.
4. **Clean Teardown & Non-Libav Fallback:**
   - The three `libav*` DSO handles are loaded once per process via `dlopen` (avoiding repeated shared-library constructor overhead), while `swat3_movie_close()` frees `AVPacket`, `AVFrame`, `AVCodecContext`, `AVFormatContext`, and per-movie pixel/audio staging buffers cleanly.
   - When `SWAT3_HAVE_LIBAV_HEADERS` is absent (e.g. static ARM64 cross-builds) or shared `libav*` libraries are missing at runtime, `swat3_movie_available()` returns `0` and UI flows cleanly route to `SWAT3_UI_MOVIE_UNAVAILABLE` (`"CONTINUE"`) without stalling or failing.

## 4. Audio Ring Buffer & UI Integration (`src/sa/audio.c`, `src/ui/ui.c`, `src/main.c`)

- **Audio Ring (`movie_ring`):** Lazily allocated `32768`-frame stereo ring buffer inside `struct swat3_audio`. `swat3_audio_movie_push()` resamples input PCM (`22050 Hz` -> mixer `SWAT3_AUDIO_RATE`) under the audio lock, and `swat3_audio_mix()` adds scaled movie audio (`sfx_gain`) into main stereo output with clamping.
- **UI & CLI Wiring:**
  - `SWAT3_UI_MOVIE_PLAYING` displays scaled aspect-preserving frames with `ESC`/`Enter`/`Space`/pointer-tap skip.
  - Boot sequence queues `sierra.avi` -> `swat_intro.avi` -> `SWAT3_UI_MAIN_MENU` when present in VFS (`--movie <basename.avi>` plays an arbitrary loose `.avi` cleanly).
  - Education modules (`SWAT3_UI_EDUCATION`) trigger the 12 `Educ_Movie_*.avi` videos; Career Debrief (`SWAT3_UI_DEBRIEF`, `[M]`) triggers newly earned `medal1..4_crop_final.avi` or `career_won.avi` / `career_lost.avi` videos.
