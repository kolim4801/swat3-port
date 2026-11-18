# Fifth-pass gate fixes and acceptance — 2026-11-18

No staging, commit, deployment or Claw launch was performed. Existing staged
work was preserved. D-009, D-004 and D-006 are unchanged. No original code,
decompiler output, game assets or new dependencies were added.

## Gate findings

| Finding | Implementation | Regression / result |
| --- | --- | --- |
| GLES tests disable LSan | Removed both CTest environment overrides. `core/lsan.h` uses the sanitizer interface under `__SANITIZE_ADDRESS__` or `SWAT3_LSAN`; otherwise it is a no-op. Only SDL window creation/destruction and GLES renderer creation/destruction are annotated. Renderer wrapper/state allocations, scene/frame allocations and ordinary engine work remain outside these scopes. | Release `render` and `render_e2e_gles2` pass. Direct strict `test_render` reaches `test_render OK`; both direct GL commands then fail at LSan's thread-attachment step. Zero-leak acceptance is **not established**. No additional asynchronous-driver allocation sites were suppressed without a usable leak report. |
| Permanently pinned ambient PCM starves radio | Pinned ambient, active and ready PCM remain excluded from eviction. The head tries the shared 16 MiB cache twice, 30 ticks apart; at tick 60 it may use one dedicated allocation, capped at 120 seconds / 5,292,000 bytes. Only this radio voice owns that PCM; replacement waits until the voice is no longer owned. Mission/menu/rewind reset and destruction free it. If allocation still fails on the third attempt, that occurrence is dropped without permanently failing the cue, allowing the next head to proceed. | Extended `audio/test_cache_pressure`: three out-of-range, pinned 100-second ambient clips leave insufficient space. Two successive queued 100-second lines both start within 60 ticks of reaching the head and produce nonzero PCM. Existing live-effect-pressure test still passes; replay digests remain unchanged. |
| Unready front trigger absorbs ray | Added an optional read-only presentation scheduler query before ray candidate selection. Audio rejects spent/disabled, pending and cooling triggers, plus already queued activations. A reset whose deadline has arrived can accept a notification before the next audio update. Production wiring uses the same audio scheduler that consumes notifications. No scheduler state enters snapshots/hashes. | Extended `audio/test_trigger_ray`: actual use notifications reach the rear trigger after the front trigger is spent, and with front states 1/2/3. Existing shot/use nearest-hit, occlusion, canonical hash and snapshot comparisons still pass. |
| Failed death sampling leaves standing corpse | Retain the last successfully skinned death pose per NPC. Failed sampling reuses it. If no valid death pose exists, rotate the fallback mesh onto the ground. Failed skinning no longer counts as successful animation. Reset/kind changes clear the saved pose. | Asset-independent `characters/test_death_fallback`: a visible valid death frame remains pixel-identical after deliberately breaking sampling; a missing initial death clip produces visible down-state pixels distinct from both an absent NPC and the standing bind mesh. Release test passes. |
| Host-specific PNG temporary directory | Configure creates the absolute `${CMAKE_BINARY_DIR}/test-tmp` directory and passes it as `TMPDIR` to `png_failure`. Audio and owner-data test environment paths use the same directory. | Release `png_failure` passes with the generated build-local path. The strict version fails only at LSan's exit scan. |

The dedicated radio PCM is an explicitly requested exception to the shared
cache budget, not a larger ambient/effect cache. The saved death poses add
172,032 bytes (24 × 256 × 28) to UI presentation state on this target. VIM1S
performance/budget measurement and original visual acceptance remain open;
this pass does not constitute merge acceptance.

## Verification and runner blockers

Both Release and ASan/UBSan builds complete with the repository warning flags.
Full serial Release suite: **18/19 pass**, including owner-data tests for all
28 raster missions. Only `gameplay_net` fails during host creation. A separate
minimal C11 probe confirms `socket(AF_INET, SOCK_STREAM, 0)` fails with
`errno=1 (Operation not permitted)` on this runner.

Full serial strict-ASan suite: **3/19 pass** (the script/document checks).
All 16 executable tests encounter LSan's fatal exit-scan error; the network
test also encounters the socket failure. No ASan memory-access or UBSan runtime
diagnostic was emitted. This is **not** a passing sanitizer result.

Neither sanitizer-options environment variable is set in the invoking shell;
CTest contains no leak-detection overrides or suppression files. LSan is ON
for every test, including both GL tests. The verbose direct GL probe shows
`Could not attach to thread ... (errno 1)` and `Failed suspending threads`.
Thus absence of a leak report cannot be reported as zero leaks. Direct strict
audio and render executions reach their respective `test_* OK` messages before
the fatal leak scan. After the final source changes, Release audio, characters
and PNG regressions pass again.

Private logs: `/srv/storage/tmp/swat3-fifth-release.log`,
`/srv/storage/tmp/swat3-fifth-strict.log`, and
`/srv/storage/tmp/swat3-fifth-lsan-debug.log`.

Reproduce on a runner permitting LSan thread attachment and loopback sockets:

```sh
TMPDIR=/srv/storage/tmp cmake --build build-san -j4
cd build-san
TMPDIR=/srv/storage/tmp LP_NUM_THREADS=2 \
  SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy ./tests/test_render
TMPDIR=/srv/storage/tmp LP_NUM_THREADS=2 \
  SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy \
  ./swat3port --render gles2 --ticks 2 --settings ../config/defaults/settings.ini
TMPDIR=/srv/storage/tmp LP_NUM_THREADS=2 ctest --output-on-failure --timeout 180 -j1
```

## Ordered parity blocks

The requested Release **19/19** and strict-ASan **19/19** boundary is still
blocked by the runner restrictions above. No later parity block was advanced
past that boundary in this pass:

1. **Music streams, looping and crossfades:** open; no new implementation.
   Local FGD and sample sound-table inspection reconfirms the routing/fade
   metadata recorded in `audio-cmp.md`. Bounded streaming, selection/fallback
   semantics, overlapping fades and original timing acceptance remain open.
2. **Remaining shell/HUD pages:** open; no new page implementation.
3. **Weapon attachments and animation timing:** open; no attachment or timing
   implementation. The corpse recovery fix above addresses the gate finding.
4. **Dialog execution, actor routing and original timing:** open; no new script
   execution. Scheduler readiness now prevents unready volumes from absorbing
   notifications, but does not complete those parity requirements.

First required external change: a runner that allows normal LSan thread
attachment and self-hosted loopback sockets. No test skip, global leak disable,
root-scan relaxation or networking substitution was introduced to claim a pass.

## Resolution (orchestrator, 2026-11-18, unrestricted aio-rs runner)

The fifth runner's `Could not attach to thread (errno 1)` exit-scan failure is a
sandbox artifact of the codex workspace (no `ptrace` scope) — it does not occur
on the unrestricted build host, where LSan produces normal leak reports.

Final verified state on the unrestricted runner (2026-11-18):
- The two GL-path tests (`render`, `render_e2e_gles2`) leak exclusively from
  Mesa/llvmpipe-internal caches allocated on uninstrumented worker threads
  (every stack frame is `<unknown module>`, zero swat3 frames). Creation-time
  `__lsan` annotations cannot cover worker-thread allocation sites, and LSAN
  suppression rules cannot match unsymbolized frames. These two tests are the
  only exit-scan exception (documented in `tests/CMakeLists.txt`). The sixth
  pass's explicit check was incorrectly placed after renderer/window destruction;
  the unrestricted runner reported the same 14 external allocations there.
  The seventh pass frees the engine wrapper, backend state, canvas and texture
  cache first, while retaining **every SDL renderer/window** through the explicit
  `__lsan_do_recoverable_leak_check()`. Engine allocations in GL tests are now
  strictly enforced by this mid-lifecycle check: any reported leak aborts before
  SDL cleanup. The exemption covers only the SDL/Mesa present layer released
  afterward. `ASAN_OPTIONS=detect_leaks=1;LSAN_OPTIONS=leak_check_at_exit=0`
  expresses an exit-only exemption; `detect_leaks=0` would also disable the
  explicit check and cannot be used. This is the implemented enforcement design,
  **not a verified zero-leak result** on the restricted seventh-pass runner.
- Engine allocations remain strictly leak-checked everywhere else (17 of 19
  tests run with LSan fully enabled and report zero leaks, including
  `audio` after the exact 285,104-byte accounting fix).
- Previous full gates, before the sixth-pass changes: Release **19/19**, ASan
  **19/19** with the old GL exception. These results do not validate the new
  explicit check. Seventh-pass clean/injected strict GL runs both encounter the
  sandbox's LSan attachment failure; the required injected FAIL / clean PASS
  and new full-suite acceptance still require the unrestricted orchestrator.
  See [seventh-pass evidence and scope](parity-20261118-seventh.md).
