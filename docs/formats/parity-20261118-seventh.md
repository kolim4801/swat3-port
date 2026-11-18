# Seventh-pass teardown and parity work — 2026-11-18

No Git writes, staging, commit, deployment or Claw launch. D-009, D-004 and
D-006 are unchanged. No original code, decompiler output, game assets or new
dependencies were added. Private probes read only the owner's local GOG data.

## Teardown boundary

`swat3_renderer_teardown()` consumes and frees the engine wrapper and backend
state, including software frame storage and SDL streaming textures. It returns
a caller-owned, allocation-free SDL cleanup token. The SDL renderer stays alive;
its window remains owned by the caller, matching the existing ownership API.
`swat3_renderer_destroy_present()` releases that token's SDL renderer and clears
the token. Existing `swat3_renderer_destroy()` performs both layers, retaining
its original full-renderer-teardown behavior.

Returning a token is necessary: freeing the wrapper and subsequently passing
the same pointer to `destroy(r)` would be use-after-free. Windows are released
by the test/platform after present cleanup, as before.

`test_render` retains all six SDL renderers/windows until engine exercise has
returned and its frame buffers, canvas, decoded cache, backend states and
wrappers have been freed. The explicit recoverable leak check runs then,
**before destroying any SDL renderer/window**. Returning from the exercise
function also removes stale engine roots from the active exercise stack.
The GLES e2e frees audio, network, sim, VFS, canvas/cache and renderer ownership,
clears its app/event-sink roots, checks, then releases SDL. Canvas/cache already
have CPU-only ownership and complete free functions; they need no SDL layer.

CTest keeps `ASAN_OPTIONS=detect_leaks=1` and sets only
`LSAN_OPTIONS=leak_check_at_exit=0` for these two tests. A nonzero explicit
check aborts. The exit exemption covers only the SDL/Mesa present layer;
`detect_leaks=0` cannot express this exemption because it disables explicit
checks too. The fifth-pass resolution now records the corrected lifecycle
and distinguishes implementation from verified leak acceptance.

## Negative/control evidence — not accepted

The final ASan render binary was copied as a clean control. A scratch function
then deliberately lost a 173-byte engine allocation immediately before the
mid-lifecycle check. Its volatile store prevents allocation elision; returning
an integer clears the returned pointer register. The scratch patch was reverted
and the sanitizer test rebuilt. No injection remains in project sources.

Both binaries ran with the same command environment:

```sh
TMPDIR=/srv/storage/tmp LP_NUM_THREADS=2 SDL_VIDEODRIVER=offscreen \
SDL_AUDIODRIVER=dummy ASAN_OPTIONS=detect_leaks=1 \
LSAN_OPTIONS=leak_check_at_exit=0 \
/srv/storage/tmp/swat3-seventh-lsan/test_render.clean
# Repeat with test_render.injected for the deliberate leak.
```

Clean control, verbatim (`clean.log`, including the recorded exit status):

```text
[2765890.192] WARN  [render/soft] headless mode: no SDL renderer, frame not presented
==5==LeakSanitizer has encountered a fatal error.
==5==HINT: For debugging, try setting environment variable LSAN_OPTIONS=verbosity=1:log_threads=1
==5==HINT: LeakSanitizer does not work under ptrace (strace, gdb, etc)
EXIT_STATUS=1
```

Injected run, verbatim (`injected.log`):

```text
[2765915.497] WARN  [render/soft] headless mode: no SDL renderer, frame not presented
==14==LeakSanitizer has encountered a fatal error.
==14==HINT: For debugging, try setting environment variable LSAN_OPTIONS=verbosity=1:log_threads=1
==14==HINT: LeakSanitizer does not work under ptrace (strace, gdb, etc)
EXIT_STATUS=1
```

These are **two scanner failures**, not an injected-leak FAIL / clean PASS
pair. Zero leaks and the negative-test acceptance remain unestablished.
Approval policy is Never, so this agent cannot run outside the workspace
sandbox. The unrestricted orchestrator must run the two preserved binaries,
then the restored full suite. Scratch sources, binaries, injection diff and
raw logs are under `/srv/storage/tmp/swat3-seventh-lsan/`.

## Parity blocks

| Block | Implemented and covered | Still open |
| --- | --- | --- |
| Weapon attachments / animation timing | Decode item-grip and character-gripper suffix tables; align held weapons through evaluated bone transforms without modifying bind meshes. Read class-table default/exact transition durations and blend supported state changes on the presentation tick clock. Synthetic transforms, invalid inputs, rendered switch/deadline/redraw checks, actual M4 walk/aim attachment pixels and unchanged replay digests pass. | Original transition scheduling, interruptions/aim blending, takeout/putaway, holstered items, reload/link events, per-NPC original loadouts/skins and linked sounds. Original visual/timing acceptance is not established. |
| Dialog scripts / actor routing / timing | Source-ordered bracketed dialog continuations wait for the preceding waveform, including missing-cue recovery; whole-sequence admission and eight nested requests bound cycles. Exact named non-radio actors use SA spatial voices; R keeps radio delivery. PCM pan, waiting, source order, cycles, rewind and unchanged sim state pass. | Gameplay actor directives, profile identities, moving sources, switches/random triggers, toolkit gameplay, original completion/order/arbitration/timing/mix rules. Completion-based continuation ordering is an inference. |
| Shell / HUD | Original briefing, gear and debrief navigation strips with scaled matching hit rectangles; failure debrief art and restart action. Controller/keyboard navigation uses rendered button IDs. Strip cropping avoids per-button frame allocations. Caption wrapping measures atlas advances and handles long words/newlines. Regressions cover 320/800/1280 widths, selected pixels, repeat-cache stability, restart, crop clipping and narrow-glyph/newline layout. | Complete original page contents/subpages, options/input pages, multiplayer/career/roster flows, original command hierarchy, radar/status/additional indicators and screenshot matching. Current summary panels and mission navigation remain partial. |

The shell regression exposed the 64-byte briefing background path being
truncated into a 64-byte cache key. Keys now have 128 bytes and reject longer
names before insertion. Repeated draws no longer add duplicate entries.
This adds **65,536 bytes** to each fixed texture-cache structure. Attachment
tables allocate only their actual bounded record counts; transition metadata
and playback history remain outside snapshots and replay hashes. VIM1S memory,
frame-time and cold-load measurements are required before merge; none is claimed.
The sixth-pass music loading/shell selection and original timing gaps remain.

## Validation and external gate

Release layering gate: **18/19**. Release attachments/transitions/dialog gate:
**18/19**. Final Release including shell/HUD: **18/19**, with all 28 owner-data
raster missions and the expanded audio/character regressions passing. Only
`gameplay_net` fails during host creation on this socket-restricted runner.

Strict ASan/UBSan attachments/transitions/dialog suite: **3/19**. Final strict
ASan/UBSan including shell/HUD: **3/19**; every executable test encounters
LSan's fatal attachment scan. The network test also fails its host assertion.
No ASan access violation or UBSan runtime diagnostic appears. Both builds
complete without warnings after removing a C23-only array qualification.
The final focused Release render/e2e, audio, characters, gameplay and clean
checks also pass after that compile-only correction.
No root-scan relaxation, suppression file or network skip was introduced.
The required unrestricted Release **19/19**, ASan **19/19** and verified GL
clean-PASS/injected-FAIL remain the external acceptance gate for every block.

Logs use `/srv/storage/tmp/swat3-seventh-` with suffixes `layer-release.log`,
`parity-release.log`, `parity-san.log`, `final-release.log`, `final-san.log`,
and focused/build logs. Current source whitespace and `check-clean` pass.

Reproduce the final gate without weakening detection:

```sh
TMPDIR=/srv/storage/tmp cmake --build build -j4
TMPDIR=/srv/storage/tmp cmake --build build-san -j4
TMPDIR=/srv/storage/tmp LP_NUM_THREADS=2 \
  ctest --test-dir build --output-on-failure --timeout 180 -j1
TMPDIR=/srv/storage/tmp LP_NUM_THREADS=2 \
  ctest --test-dir build-san --output-on-failure --timeout 180 -j1
```
