# Sixth-pass fixes and music streaming — 2026-11-18

No Git writes, staging, commit, deployment or original-game launch. No original
code, decompiler output, assets or new dependencies were added to the repo.

## Round 7 findings

| Finding | Change | Regression |
| --- | --- | --- |
| Process-wide GL leak detection disabled | Both GL tests keep leak detection enabled, exempt only the exit scan, and call `swat3_lsan_engine_check` after engine teardown and before SDL_Quit. The helper aborts if the recoverable check reports leaks. The e2e uses `--lsan-check`; its window is closed before checking. | Release GL tests pass. A scratch sanitized render test leaks 173 bytes immediately before checking; a separately compiled clean control removes that injection. Both reach the strict check but fail in LSan's thread-attachment operation on this sandbox. This is **not** a verified injected FAIL / clean PASS pair. Sources and logs are under `/srv/storage/tmp/swat3-sixth-lsan/` for the unrestricted runner. |
| Characters temp path depends on owner data | CTest always supplies configure-created `test-tmp` as TMPDIR. Direct synthetic capture also falls back to the working directory, without requiring `/srv/storage/tmp`. | Release PNG and characters pass. With both TMPDIR and SWAT3_TEST_GAMEDATA unset, characters runs synthetic tests and reaches the expected asset skip (77). |
| Co-op HUD shows lead status | Resolve the local officer's health and independent kit for asset/fallback HUD and viewmodel selection. Co-op kits initialize on mission load, retain ammo/reload/swap state, consume only the acting officer's ammo and survive snapshots. | Two officers have different health, weapon and ammo. Asset health/reticle pixels select each slot; changing lead ammo leaves officer ammo pixels unchanged. Fallback status pixels match the same values rendered through the lead path. Snapshot round trip and independent firing consumption pass. |
| Readiness scans every entity's trigger table | Query readiness only after class, flags, model, distance, slab intersection and nearest-candidate filters pass. Gameplay wall/actor clipping remains in place. | 2,048 scene entities with one use-ray candidate cause exactly one readiness call / 1,024 modeled table comparisons; a backwards ray causes zero. Existing spent-front/pending/cooling trigger, nearest shot/use and actor-occlusion cases pass. |
| Failed audio open stalls captions | A failed open enables a silent per-tick voice clock in audio_update. Cursor/loop advancement is arithmetic and bounded by voice count. Never-opened offline mixers still advance explicitly through mix calls. Successful open clears the fallback. | An unavailable audio driver causes open failure; two queued captioned lines start on successive advancing ticks and then clear, without any mixer callback. A repeated same-tick update does not shorten a caption; simulation digests stay unchanged. |

The expanded NPC snapshot is 8,864 bytes on this x86_64 build, below the
16,384-byte network snapshot cap. The new kit is canonical state, unlike HUD
and audio presentation state. This is a snapshot size change; peers must use
the same build. Replay hashes now include officer kit/health state, so inventory
divergence is visible; old replay digest constants are not compatible.

## Ordered parity work

The first block advanced: incremental CMP/WAV PCM decoding, resampling, loop
rewind, two-stream crossfades and scene music routing are implemented and
covered by synthetic tests in the existing audio test. The callback performs
no allocation, decoding or file I/O. Encoded input is bounded to 8 MiB per
stream and decoded rings to 32 KiB total; archive inflation scratch is bounded
before allocation. See [audio behavior and limits](audio-cmp.md).

This does **not** finish music parity: loading/shell music, original route
fallback/silence semantics, rapid transition arbitration and original timing
still require original behavioral evidence. VIM1S performance/memory acceptance
is unmeasured. The remaining shell/HUD pages, weapon attachments/animation
transition timing and dialog script/actor/original-timing blocks remain open,
in the requested order. No later block is represented as complete.

## Validation

Both Release and ASan/UBSan builds complete without compiler warnings.
Full serial Release: **18/19**; only gameplay_net fails. A standalone C11 probe
again returns `socket(AF_INET,SOCK_STREAM,0): errno=1 (Operation not permitted)`.
All 28 owner-data raster missions pass.

Full serial strict ASan/UBSan: **3/19**. All 16 executable tests encounter LSan's
fatal thread-attachment scan error, including the explicit pre-SDL GL checks.
The network test additionally has the socket failure. No ASan access violation
or UBSan runtime diagnostic appears. This is not a passing sanitizer result or
a zero-leak claim. An unrestricted execution request was rejected because this
session's tool approval policy is Never; it cannot leave the sandbox.

Logs: `/srv/storage/tmp/swat3-sixth-release.log`,
`/srv/storage/tmp/swat3-sixth-strict.log`; build logs use the same prefix.
The orchestrator still needs to establish injected-leak FAIL / clean PASS and
Release **19/19** / strict ASan **19/19** with the new explicit GL checks.
No global leak disable, root-scan relaxation or network-test skip was added.
