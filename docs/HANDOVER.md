# Handover — swat3-port

2026-11-18 follow-up to the parity candidate, based on `14df24b`. **Uncommitted; not ready for
parity sign-off or deployment.** The owner requires the Claw game to remain
closed. Only the orchestrator handles final device deployment.

## Current changes

Second finishing pass (2026-11-18): all five reported gate findings have fixes
and deterministic regressions. Skinning checks blend lengths, bone/weight
indices and hierarchy before writing; animation sampling validates every track
before modifying a pose. Cuff playback finishes once per officer/order and
returns to stance, including when restraint completes between renders. Audio
flags/loop integers use checked clamped conversion. PNG captures use exclusive
unique files, encode through the original descriptor, and cannot follow a
preexisting capture-name symlink.

Task 2 dialog transport is implemented but **full dialog parity remains open**.
New `src/sa/dialog.{c,h}` parses sequences and captions; startup/touch scheduling,
mode variants and radio FIFO playback are presentation-only. Tests assert exact
cue counts for all 28 mission catalog entries (2,963 cues, 27 tables), trigger
latches, rewind isolation, sequence order and bounded-cache eviction with live
PCM retained. See [dialog facts and remaining work](formats/dialog-dat.md).
Music, remaining shell/HUD parity and attachments/timing have not been started
in this finishing pass; keep the requested block order.

- Raster: bounded span progression, finite-value guards and proper viewport
  clipping; adversarial polygons and streamed-frame GLES2/software equivalence.
- Integration: all 28 missions × 48 seeded 800x600 frames, five-second per-frame
  watchdog and D-009 hash checks. Owner data auto-detected locally; configurable
  with `SWAT3_TEST_GAMEDATA`.
- Characters: correct left-handed quaternion convention, Y-up world placement,
  complete texture table and material diffuse references. MissionA image test
  verifies visible pixels for all four officers, suspects and civilians. GSA
  4.1/4.2 decoding, retained skeleton/skin weights, interpolated poses and
  presentation playback now cover walk/aim/cuff and available compliance/death
  clips. Tests cover pose/image changes, track layering and real UI selection.
- Audio: startup soundent volume/range/loop through the SA playback mixer,
  mission-scoped archive lookup, dynamic occlusion/pan, bounded PCM cache and
  transition cleanup. Voice slots now increment a generation on every trigger;
  ambient/radio owners validate it before updating/stopping/waiting. Regressions
  cover identical-clip slot reuse, loop completion, stealing and radio reuse.
- UI: original HUD font, reticles, health/mode sprites and original main shell
  art/button placement. Menus-only touch and mapping-layer aim assist retained.

Findings and limitations: [formats/parity-20261117.md](formats/parity-20261117.md),
[formats/model-gsm-gsa.md](formats/model-gsm-gsa.md).

## Validation and environmental blockers

Git metadata was not written in this follow-up; staging, commits and the normal
review hook belong to the orchestrator. The five new Task 1 fixes touch fmt,
UI, audio, the PNG stream writer and character/audio tests. Task 2 additionally
adds dialog sources, VFS audio scoping, caption plumbing and CMake entries.
New files must be included when staging; all finishing-pass edits are unstaged.
The identical-clip regression in the previous pass was observed failing before
its fix.
The pre-commit gate still needs rerunning; this is not a gate verdict.

Second-pass full Release: **17/18**, 64.42 seconds, sequential. Full optimized
ASan/UBSan: **17/18**, 123.88 seconds, `ASAN_OPTIONS=detect_leaks=0`. Both ran all 1344
mission raster frames, characters and replay gates. The sole remaining failure
is `gameplay_net`: a fresh C probe confirms `socket(AF_INET, SOCK_STREAM)` fails
with `EPERM`. No test was skipped or weakened to conceal that failure. An
earlier parallel Release installer check failed; its isolated retry and final
sequential full-suite run both passed. Clean-room checks passed in both suites.

Focused second-pass `audio` and `characters` passed in both builds, including
synthetic cuff tests without owner data and private mission-table coverage.
Owner-data `vfs_fmt` also passed in both full suites. Synthetic tests check interpolation,
weighted skinning, root orientation, truncated streams and same-tick rendering;
pose evaluation/rendering preserve canonical sim digests. Leak checking and
VIM1S performance acceptance remain outstanding.

Private corpus probes under ASan/UBSan decoded all **855 GSA files / 14,123
frames**. Of 455 GSM files, 453 load; the same two low-detail meshes fail in the
pre-follow-up staged reader, so those are inherited format gaps. Probes/sources
are private; no owner data was added to the repository.

Second-pass logs: `/srv/storage/tmp/swat3-second-pass-release-serial.P5BVxZ`
and `/srv/storage/tmp/swat3-second-pass-asan.57AAO1`. New private captures are
`/srv/storage/tmp/swat3-character-XXXXXX`, with unique suffixes and paths printed
by the test. Previous-pass animation PNGs were inspected as host evidence;
captures are never assets for committing or device acceptance.

Real-data ambient probes produced nonzero PCM in both MissionA and
AbandonedGOTY without any effect/radio events, and preserved the sim digest.
Evidence: `/srv/storage/tmp/swat3-ambient-real.log`. The original main-menu
capture, `/srv/storage/tmp/swat3-shell-assets.png`, was also visually inspected.

## Required next work

1. Orchestrator: stage the fixes and rerun the normal pre-commit hook. Obtain
   complete green Release/sanitizer suites on a socket/LSan-capable runner.
   Never bypass the hook or mark denied network checks skipped.
2. Finish dialog scripts: bracketed actor/follow-on directives, target graph,
   shot/use/toolkit triggers, original radio timing/mix and measured caption
   layout. Startup/touch transport and table coverage do not close this block.
3. Implement music streams/transitions after verifying original loading/shell/
   debrief behavior. Then close the remaining shell/HUD deltas and comparisons.
4. Finish character parity: weapon attachments, original action/transition
   selection and timing, per-NPC skins and remaining format variants. Core
   GSA decoding, rigid/blended skinning and walk/aim/cuff playback are implemented;
   this is still not full animation parity sign-off.
   Animation-linked cues and triggered sound objects remain open too.
   Transparency, lighting/dithering and exact texture projection still need RE.
5. Re-run VIM1S performance acceptance. Host hang tests are not board budgets.

## Commands

```sh
export TMPDIR=/srv/storage/tmp
export SWAT3_TEST_GAMEDATA=/root/.local/share/swat3port/gamedata
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake -S . -B build-san -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSWAT3_SANITIZE=ON
cmake --build build-san
ctest --test-dir build-san --output-on-failure
```

Use leak detection normally on the unrestricted runner. The sandbox-only
`detect_leaks=0` workaround must be stated in any validation report.
