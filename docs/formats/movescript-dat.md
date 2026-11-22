# `movescript.dat` Reader and Runner (`PAR-D15`)

## Corpus Audit (English GOG GOTY)
Across `Swatdata.res`, all 28 `Missions/*.zip` archives, and all 4 `Mods/*.zip`
archives, `SWATDATA/Data/Global/movescript.dat` is the single `movescript.dat`
file in the retail corpus. Zero `.scn`, `.sse`, `.con`, `MENU.DAT`, or mod
files invoke `movescript.dat` automatically at runtime; it is a developer test
and choreography script using the standard entity/AI command vocabulary:

- `Script { ... }` block with `26` directives (`21` `Cmd`, `4` `Sleep 0.5`, `1` `Stop`).
- Named targets referenced by the global script: test actor `test2`, waypoints
  `p1`, `p1a`, `p2`..`p12`, and doors `door1`..`door3`.
- Actions: `setitem(none)`, `transitem(semtex)`, `MoveTo(<node>)`,
  `useitem(<slot>, <door>)` (stage 1 charge plant, stage 2 breach),
  `usegeneric(<door>)`, and bare door verbs such as `close`.

## Implementation & Probe
- **`src/sim/movescript.{h,c}`**: reuses `swat3_fmt_parse_mission_text(..., SWAT3_MOVE_SCRIPT, ...)`
  for syntax/comment/CRLF validation and resolves VFS overrides in order:
  mission-local `data/movescript.dat` -> `SWATDATA/Data/Global/movescript.dat` ->
  `movescript.dat` basename.
- **Deterministic Runner**: `swat3_movescript_start` + `swat3_movescript_tick`
  executes `Cmd` steps via `swat3_sim_exec_movescript_step`, walks actors toward
  named waypoints (`swat3_sim_walk` up to `wait` seconds or `<= 12` inches),
  honors `Sleep` tick intervals, cleanly counts unresolved developer targets
  without failing live missions, and halts deterministically on `Stop`.
- **Verification**: synthetic scene probe + GOTY `movescript.dat` `--owner`
  parse and execution probe in `tests/test_spawning_special.c`.
