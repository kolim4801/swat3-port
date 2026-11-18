# Fourth-pass fixes and acceptance — 2026-11-18

No Git writes, commit, deployment or Claw launch. D-009, menus-only touch and
mapping-only aim assist are unchanged. Owner-data inspection used local assets
and a private C11 metadata probe; no original code or assets were added.

## Confirmed gate findings

| Finding | Fix | Deterministic regression |
| --- | --- | --- |
| PCM pressure permanently fails radio | Distinguish invalid clips from transient pressure; retain the queue head and retry after 30 sim ticks. Existing inactive-clip eviction remains enabled. | `audio/test_cache_pressure`: three live 100-second effects exhaust the 16 MiB budget; a fourth valid cue waits without failing or per-tick loading, then plays after the effects finish. |
| Effects repeatedly scan missing/corrupt assets | Separate bounded 128-name negative cache, cleared at mission/menu/rewind reset. | `audio/test_negative_effects`: 1,000 updates produce only two actual load attempts for missing/corrupt effects; reset permits another attempt. `test_failed_radio` also checks two different cues sharing one corrupt waveform. Existing failed-cue CHECKs remain. |
| Co-op officer slots use NPC-only trigger audience | Officer slots occupied by local or remote human players use player bit 1; AI officers use bit 2. | `audio/test_coop_touch`: local slot before its first human-flag update, remote human slot, then a real AI officer entering separate audience volumes; replay digests unchanged. |
| Duplicate HUD commands/history beneath captions | One shared command list; choose asset or fallback radio history, ammo, health, mode and reticle. Active captions replace history. Flashlight and flashbang status remain visible. | `characters/test_hud_composition`: framebuffer invariance when hidden radio changes, history returns after caption, and opening commands changes pixels only within one menu rectangle. Both asset and fallback paths are covered. |
| PNG failure destroys existing destination | Encode through an exclusive 0600 sibling temporary file; close successfully before atomic rename; unlink failed encodes. | Linux `png_failure`: injected failures at the path allocation, encoder allocation and all three chunk allocations preserve every byte and the length of an existing capture; a subsequent successful encode replaces it. |

## Audio fixture ownership

Synthetic mission load uses `loaded=2`, with no allocated scene arrays. The
affected tests then allocate their own arrays. Shutdown only frees scene data
for `loaded=1`, and clears the entire sim in either case. Freeing arrays through
the sim *after* shutdown therefore freed NULL. The affected tests now call
`swat3_fmt_free_scn` before shutdown; it frees and clears the fixture scene.
Other loaded=1 fixtures retain sim ownership and are freed by shutdown.

| Fixture | Allocations released before shutdown | Bytes, x86_64 |
| --- | --- | ---: |
| `test_trigger_ready`, four cases | Four entity arrays, four submodel arrays | 15,744 |
| `test_activation_graph` | One array of five entities | 19,240 |
| `test_trigger_work_budget` | One array of 65 entities | 250,120 |
| Total | 10 allocations | 285,104 |

An entity is 3,848 bytes and a submodel 88 bytes on this runner. This accounts
for the supplied leak report exactly. It is an ownership audit, not a successful
LSan exit report.

## Ordered parity blocks

1. **Music streams/loop/crossfade:** investigation progressed; implementation
   remains open. The shipped Worldcraft FGD declares default stealth/dynamic
   music on worldspawn and separate stealth/dynamic music on cells. Global
   SOUNDS.DAT labels loop, fade-in, fade-out and preload columns; the editor
   sample supplies distinct fractional fade durations. Maps.dat's music keys
   specifically describe loading cues. These sources must be handled separately;
   loading cues alone cannot establish in-mission selection or transition timing.
   Bounded streaming decode, loop-state reset, overlapping fades, cell/default
   resolution and original timing still require implementation and acceptance.
2. **Remaining shell/HUD pages:** the duplicate composition bug is fixed.
   Complete shell pages, original command hierarchy, radar/status indicators,
   caption metrics and screenshot parity remain open.
3. **Weapon attachments/animation timing:** unchanged; grip transforms,
   transitions, original timing and animation-linked audio remain open.
4. **Dialog execution/actor routing/original timing:** co-op touch audiences
   corrected. Script execution, actor routing and original timing remain open.

The required full-suite strict-ASan gate cannot be satisfied on this runner;
later blocks have not been promoted past it. VIM1S performance acceptance also
remains outstanding.

## Verification

Release and ASan/UBSan builds complete with the repository warning flags.
Direct strict audio execution with dummy SDL drivers reaches `test_audio OK`
with all CHECKs, including owner-data coverage. At process exit LSan then aborts:
`Could not attach to thread ... (errno 1)` / `Failed suspending threads`.
The standalone PNG regression encounters the same runtime limitation. No
`detect_leaks=0`, suppressions, disabled root scans or weakened CHECKs were used.
Both previously embedded GLES `detect_leaks=0` overrides were removed so the
entire suite inherits the requested strict setting.

A successful zero-leak sanitizer result and full-suite acceptance are **open**.
Loopback networking also remains unavailable in this execution sandbox, as in
the third pass. See the final run results below.

Final Release run: **18/19 pass**, including the five regressions, all audio
CHECKs, character/HUD coverage and all 28 raster missions. Only `gameplay_net`
fails at listen-server creation in the socket-restricted runner. Serial
execution with `LP_NUM_THREADS=2` avoids the host thread pressure encountered
while running two suites concurrently; an earlier pending GLES smoke was
interrupted. Standalone clean-room and whitespace checks pass.

Final strict ASan/UBSan full run: **3/19 pass** (the three script/documentation
checks); executable tests fail at LSan thread attachment, with the additional
network failure above. No ASan memory-access or UBSan runtime diagnostic was
reported. This is explicitly **not** a passing sanitizer gate. Logs are private
under `/srv/storage/tmp/`: `swat3-fourth-release-serial.log`,
`swat3-fourth-strict-final.log` and `swat3-lsan-runner.log`.

Reproduce on a runner permitting LSan's thread attachment and loopback sockets:

```sh
TMPDIR=/srv/storage/tmp cmake --build build-san -j4
cd build-san
TMPDIR=/srv/storage/tmp ASAN_OPTIONS=detect_leaks=1 \
  SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy \
  SWAT3_TEST_GAMEDATA=/root/.local/share/swat3port/gamedata ./tests/test_audio
TMPDIR=/srv/storage/tmp LP_NUM_THREADS=2 ASAN_OPTIONS=detect_leaks=1 \
  ctest --output-on-failure --timeout 180 -j1
```
