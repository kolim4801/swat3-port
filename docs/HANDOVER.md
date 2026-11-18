# Handover — completeness audit and lightmaps, 2026-11-18

**Not complete; not ready for parity sign-off or performance acceptance.**
The orchestrator owns staging, review hook and commits. This run made no Git
metadata writes, commits, deployment or MSI Claw launch. No new dependencies,
original code, disassembly or assets were added to the repository.

## Completed work in this run

- [Consolidated audit](formats/parity-20261118.md) supersedes the 20261117 status.
  It inventories both private installs, every loose/archive extension, all 28
  scene entity classes, original commands/options/media and all nine requested
  domains. Each missing feature has an implementation plan, risk and data need.
  Status: **17 MISSING / 47 PARTIAL / 4 DONE** domain rows. Entity table adds
  **11 MISSING / 10 PARTIAL** dispatch details overlapping those domain rows.
  No feature was reclassified as owner-blocked to empty the list.
- Corrected SCN entity count: header 0x0c is the total; 0x3c counts light/surface
  links. MissionA now exposes all 304 records instead of 265. The corpus has
  49,690 records. This fixes omission, but scenario/profile selection remains
  incomplete: sim.c still instantiates generic char_start actors up to its cap.
- Real baked RGB lightmaps load for **379,756 / 401,243** world/brush surfaces.
  All 28 scenes load. Moving brushes borrow the world cell blocks. One owned
  tail allocation per scene; largest 8,466,453 bytes, input cap 64 MiB.
  Atlas/local UV equations match every mapped polygon in the corpus.
- Raster3d bilinearly samples the lightmap, modulates diffuse texels and adds
  flashlight illumination. Mapped surfaces bypass the old artificial darkness
  floor. The SDL GLES2 backend uploads that same CPU frame: no separate shader
  path or dependency was introduced. Tests compare both display backends.
- Own C RIFF probe confirms all 24 AVIs use Indeo 5 (IV50). The port now shows
  an explicit unavailable-movie screen on normal interactive intro startup,
  with keyboard, controller and menu-touch continuation. The reusable route is
  tested with intro/career/training filenames and return destinations. Actual
  career/training entry flows and decoding remain missing; this is not playback.
  Command-line mission/replay/tick harnesses continue directly as before.
- Reproducible asset-free probe source: `tools/parity_probe.c`. It reads private
  SCN entities/lightmap counts and AVI RIFF stream metadata. Compile command is
  in its header. Raw extraction/probe output remains outside the repository.

## Validation

Both Release and optimized ASan/UBSan builds succeed. Synthetic tests cover
owned lightmap lifetime, truncation, bad block references, rectangle overflow,
independent entity/link counts, black shadows, bilinear interpolation, colored
texture modulation, flashlight composition, repeated frames, and identical
software/GLES2 readbacks at 640x480 and 800x600. All 28 mission tests require
nonzero decoded maps and preserve canonical simulation digests over 48 seeded
frames each. Movie fallback tests exercise keyboard/escape/controller/touch
without advancing simulation state.

Full lightmap block Release: **18/19**, 78.06 seconds. Full movie block Release:
**18/19**, 72.28 seconds. The sole failure is gameplay_net. A fresh independent
C11 probe returns `socket(AF_INET, SOCK_STREAM): EPERM` (errno 1). Strict
sanitizer suites encounter LeakSanitizer's fatal thread-attachment scan error;
this is not a passing leak result. No leak-disable flag, suppression, root-scan
relaxation or network skip was added.

Final post-optimization Release: **18/19**, 71.12 seconds. Final strict
ASan/UBSan: **3/19**, 176.42 seconds; all 16 executable tests fail at LSan's
attachment scan, with the additional network host assertion in gameplay_net.
All 28 sanitizer mission cases reach seeded frame 47. No ASan access violation
or UBSan runtime diagnostic appears. The strict run is still a failed gate,
not proof of zero leaks. Source whitespace and clean-room checks pass.

ARM64 static swat3port and test_vfs_fmt cross-build with the existing toolchain;
QEMU format tests exit successfully. Static SDL/glibc emits its pre-existing
optional-dlopen linker warning. This is portability evidence, not a VIM1S
performance result. The required cgroup scope attempt fails with system-bus
`Operation not permitted`. An unrestricted runner must measure the ARM64 proxy,
then confirm the real VIM1S budgets before merge. No board was launched here.

A host GLES2 MissionA PNG was captured and inspected: baked wall/door/porch
lighting is visible. It is private evidence, not original screenshot parity.
Exact filter/gamma, light switching/dynamic shadows and original timing still
need acceptance. Corrected entity enumeration changes mission contents; use
matching builds for peers and do not compare old scene replay baselines blindly.

Private evidence directory: `/srv/storage/tmp/swat3-audit-20261118/`.

- `corpus.txt`, `entities-corrected.txt`, `archive-files.tsv`, `loose-types.txt`:
  corpus inventory; `uvcheck.log`: complete atlas-transform checks.
- `avi-riff.txt`, `avi.log`: own RIFF facts and independent ffprobe comparison.
- `release.log`, `san.log`: initial lightmap block gates.
- `final-release.log`, `final-san.log`: movie block gates before sampler tuning.
- `gate-release.log`, `gate-san.log`, `gate-build*.log`: final source gates.
- `socket.log`, `cgroup.log`: current sandbox restrictions.
- `lightmapped-missiona.png`, `capture.log`: inspected host capture.
- Original binary analysis stays private and must never be staged.

## Next work

1. Orchestrator: run unrestricted full Release/sanitizer/network/LSan gates,
   including the earlier clean-control/injected-leak check described in
   [seventh-pass notes](formats/parity-20261118-seventh.md). Measure the new
   rendering/data memory cost under the prescribed ARM64 cgroup and VIM1S gates.
   Review/stage new files as well as modifications through the normal hook.
2. Close AVI entry-point handling as career/training screens are implemented;
   build a native decoder separately if retaining SDL2-only dependencies.
   Graceful skip is explicitly allowed by this run's mandate, not a movie waiver.
3. Implement actual career persistence/restoration, settings writeback and
   pause/resume. Current New Career resets counters; Escape enters debrief.
4. Implement original scenario/profile/objective execution and the contextual
   command hierarchy. Remove invented fallback contacts as authored mission
   selection replaces the generic spawn loop; retain deterministic RNG/state.
5. Finish entity dispatch, skins/animation events, audio routing, shell pages,
   adversarial/coop lobby/rules and platform acceptance from the consolidated
   table. Keep D-009/D-004/D-006/D-005; do not silently drop PARTIAL gaps.

```sh
export TMPDIR=/srv/storage/tmp
cmake --build build -j4
cmake --build build-san -j4
LP_NUM_THREADS=2 ctest --test-dir build --output-on-failure --timeout 180 -j1
LP_NUM_THREADS=2 ctest --test-dir build-san --output-on-failure --timeout 180 -j1
```

## Orchestrator handover to AGY (2026-11-18, session stop)

- HEAD `cf7eb09` (all gates green 19/19+19/19 at commit time, pre-commit gate PASS).
- **Uncommitted in tree** (astra r1+r2, gates verified 19/19+19/19 before gate review): real SCN lightmaps in soft+GLES2, entity enumeration hardening, intro-movie skip, `docs/formats/parity-20261118.md` audit (17 MISSING / 47 PARTIAL / 4 DONE), partial r2 work (persistence/pause/objectives — check `git status` and `docs/formats/parity-20261118*.md`).
- **Open gate findings (round 10)** on the lightmap batch: fmt.c:867 silent empty-load on impossible entity counts; fmt.c:751 lightmap offset needs structural region validation; fmt.c:772 per-submodel lightmap blocks must not reject scene; parity_probe.c:25 stream-type heuristic; parity_probe.c:34 probe must decode lightmap dir independently. Full briefs: `/srv/storage/tmp/astra-audit-r2.md`, `/srv/storage/tmp/astra-completeness-brief.md`.
- Claw: game CLOSED (owner request), launcher `/home/michael/.local/bin/claw-swat3` works, binary sha dbc58323 predates lightmap batch — redeploy after next commit. VIM1S: board-verified candidate in `/root/swat3port-candidate` (also pre-lightmap).
- Rules that held all session: one worker per repo, ctest Release+ASan green before commit, pre-commit gate (no bypasses), Claw never launched by agents.

## PAR-S landing (2026-11-18, orchestrator)

- **Docs committed** (this commit): `docs/plan/PARITY-GAPS-AGY-20261118.md` taken over
  from the AGY audit and cross-checked against the Astra loop (§8 table: what is
  closed/advanced with commit + test, incl. "commit pending" markers for the staged
  batch). ROADMAP/README re-graded to **vertical slice, parity open** (PAR-S1);
  MASTER-PLAN §8 → L0..**L6 Parity completion** (gate = zero open PAR items) and §9.1
  OPEN-001..012 resolution table (PAR-S5; OPEN-002/010 stay open via PAR-R1);
  SA-PROBES.md marked **self-consistent, unmeasured** (PAR-S2).
- **Code batch intentionally NOT committed**: the staged Astra r1+r2 work (lightmaps,
  entity enumeration, movie fallback, `tools/parity_probe.c`) has open round-10 gate
  findings — fmt.c:867, fmt.c:751, fmt.c:772, parity_probe.c:25, parity_probe.c:34.
  It stays in the working tree/index for the dedicated **PAR-GATE10** checklist slice:
  fix findings → full Release + strict ASan + `gameplay_net` on this unrestricted
  runner (19/19 expected here — prior 18/19 was sandbox socket EPERM) → commit via
  gate → update the "commit pending" references in PARITY-GAPS-AGY §8 → Claw/VIM1S
  candidate redeploy (binaries predate the batch).
- Follow-up queue lives in the organizer checklist (PAR-R1 … PAR-OWN); PAR-OWN
  (D-006 Tactics.exe/ScenarioEd scope) is the only owner-blocked row.

## PAR-R4 data inventory (2026-11-18)

[MASTER-PLAN §1.4](plan/MASTER-PLAN.md#14-feature-inventory-parity-source-of-truth)
and its indexed appendices cover the SHA-256-verified GOG GOTY corpus.
MENU.DAT has 3,123 block occurrences, including 714 screen/variant declarations.
The CON inventory includes archive-root `lmsdebrief.con`. The five tactical
UI DATs contain 625 contextual command rows and supply the source for PAR-G1.
PAR-R1c owns the visual walk, reachability and the remaining AVI route checks.
The checklist contains the newly identified runtime and reader acceptance slices.
