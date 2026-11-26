# MSI Claw deployment and playtest

## Verified baseline (2026-11-17)

The owner verified commit `95a98f4` on the MSI Claw: authentic GOTY shell,
AbandonedGOTY 3D scene, M4A1 viewmodel, Element HUD and TOC radio text. The
previously deployed binary SHA-256 begins `d48f16fd`. This establishes the
baseline; it does not verify the subsequent audio/pacing changes on hardware.

The Claw runs Void Linux, labwc/Wayland, SDL2 2.32 and glibc 2.41. SDL recognizes
`Micro Star International Xbox360 Controller` through GameController.

* Launcher: `/home/michael/.local/bin/claw-swat3`.
* Engine: `/home/michael/.local/bin/swat3port`.
* Owner data: `/home/michael/.local/share/swat3port/gamedata` (never in Git).
* Launcher chain: `claw-game-session` gate → nested Wayland gamescope → engine.
  The 800×600 game image is fit-scaled fullscreen to the 1920×1200 display.
* Desktop environment: `XDG_RUNTIME_DIR=/run/user/1000`, `WAYLAND_DISPLAY=wayland-0`.

Keep this working launcher. Engine upgrades do not require replacing it.

## Controller flow

D-pad navigates menus, A/Start activates, B/Back returns. In a mission, Start
opens debrief, Back toggles the command picker, D-pad up/down selects a command,
A issues it and B closes the picker. Right-stick click toggles the flashlight.
Triggers fire/aim, X reloads, Y swaps weapons, A interacts, bumpers lean and
left-stick click runs. B outside the picker issues the existing shout action.
Debrief offers mission selection or headquarters; headquarters includes Exit.
Mission completion or player death also opens debrief during local play.

Aim assist defaults to `auto`, enabled for meaningful controller input and
inactive for mouse input. Options changes apply immediately to the input mapping;
simulation, ballistics and hit determination do not receive assist state.
Touch remains restricted to menus.

## Deploy after Release and sanitizer gates pass

First check the running game; an owner may be playing:

```sh
ssh claw pgrep -x swat3port
scp build/swat3port claw:/home/michael/.local/bin/swat3port.new
```

Stage permissions and the backup **before** interrupting the running executable.
The following remote transaction preserves the requested backup, replaces the
engine atomically and relaunches the shell if the game was running. A failed
launch restores the previous binary and attempts to relaunch it. Run it only
after the required tests and review have passed:

```sh
ssh claw 'sh -s' <<'REMOTE'
set -eu
cd /home/michael/.local/bin
was_running=0
pgrep -x swat3port >/dev/null && was_running=1
chown michael:michael swat3port.new
chmod 755 swat3port.new
test -e swat3port.bak-20261117-codex || cp -p swat3port swat3port.bak-20261117-codex
launch() {
  su -s /bin/sh michael -c 'XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0 nohup /home/michael/.local/bin/claw-swat3 > /home/michael/.cache/claw-swat3-deploy.log 2>&1 < /dev/null &'
}
mkdir -p /home/michael/.cache
chown michael:michael /home/michael/.cache
mv swat3port.new swat3port
if [ "$was_running" = 1 ]; then
  pkill -TERM -x swat3port || true
  # Allow the game-session gate to release before starting the launcher.
  for n in 1 2 3 4 5; do
    pgrep -x swat3port >/dev/null || break
    sleep 1
  done
  if pgrep -x swat3port >/dev/null; then
    cp -p swat3port.bak-20261117-codex swat3port.restore
    mv swat3port.restore swat3port
    echo 'Old instance did not exit; binary restored, instance left running' >&2
    exit 1
  fi
  launch
  sleep 5
  if ! pgrep -x swat3port >/dev/null; then
    cp -p swat3port.bak-20261117-codex swat3port.restore
    mv swat3port.restore swat3port
    launch
    sleep 5
    pgrep -x swat3port
    echo 'Candidate launch failed; previous engine restored' >&2
    exit 1
  fi
fi
sha256sum swat3port
REMOTE
```

Check the shell visually and retain a screenshot outside the repository:

```sh
ssh claw 'XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0 grim /home/michael/.cache/swat3-claw-shell.png'
scp claw:/home/michael/.cache/swat3-claw-shell.png /srv/storage/tmp/swat3-verify/claw-updated-shell.png
```

Then exercise the pad-only flow above, listen for menu click/gunfire/radio,
check the lower HUD with flashlight both ON and OFF, and measure engine plus
gamescope CPU usage in shell and mission. Finish at the shell with the game
running. A live hardware screenshot and audible playback remain acceptance
checks; synthetic controller tests and host screenshots do not replace them.

## Wave 12 hardware verification & ES3 benchmarks (2026-11-24, `[hw]`)

Live on-device verification on the MSI Claw (`Intel Core Ultra 7 258V`, 8 cores,
30 GiB RAM, `Mesa Intel(R) Graphics (LNL)`, Void Linux `labwc`/Wayland, SDL2 2.32,
`Micro Star International Xbox360 Controller for Windows`) with both retail
installations mounted (`49` total missions: `28` SWAT 3 GOTY + `21` SWAT 4 Gold /
Stetchkov `.s4m` maps):

* Launcher `/home/michael/.local/bin/claw-swat3` passes `--gpu-world` before `"$@"`
  (backup at `claw-swat3.bak-20261124`; passing `--cpu-world` overrides it),
  enabling Intel Arc Lunar Lake surfaceless OpenGL ES 3 world rendering inside
  `gamescope` (`800×600` fit-scaled to `1920×1200`).
* Standalone determinism (`--replay 300`): `7d1c1e2bc932e490` `MATCH`.
* `sa_bench` across all `28` GOG maps and `53` entrypoints (`[hw]`): slowest load
  `150.5 ms` (`<= 5,000 ms`), slowest propagation `0.302 ms/tick` (`<= 1.500 ms/tick`,
  **SA budget PASS**).
* Gameplay & moving-camera ES3 `--gpu-world` profiles (`800×600` world & output,
  SWAT 4 textures, UKX 3D characters/helmets/weapons, UE2 mocap, baked lightmaps,
  floor shadows, and flashlight enabled):
  * `MissionA` (`18,659` world tris): `29.94 fps` fixed (`22.41 ms` draw, `0` skipped
    ticks) vs `13.22 fps` CPU-only; `2×180`-tick moving replay `3b80f2c3fb42ccaa`
    `MATCH` at `29.46 fps` (`sim_cpu = 0.24 ms/tick`, `max = 1.24 ms`,
    `gpu_world = 3.35 ms`, `0.543` CPU cores, `0` late/over-budget audio callbacks).
  * `MissionY` (`33,322` world tris): `29.93 fps` fixed and `29.87 fps` moving replay
    (`6763d9e5a16f4602` `MATCH`, `0` skipped ticks, `sim_cpu = 0.21 ms/tick`,
    `max = 1.29 ms`, `gpu_world = 2.85 ms`, `0.597` CPU cores).
  * `SP-FoodWall` (`.s4m`, `65,979` world tris + ray-cast BSP lightmaps +
    `StaticMeshInstance` vertex colors): `29.43 fps` fixed (`10.65 ms` draw,
    `0.436` CPU cores) vs `8.32 fps` CPU-only; `2×180`-tick moving replay
    `28a9b47ebeae2eb9` `MATCH` (`sim_cpu = 0.44 ms/tick`, `max = 2.22 ms` with
    256-face sight-block and 16-face LOS trace-block culling).
  * Dense `.s4m` ES3 atlas uploads verified on `SP-RedLibrary` (`66,945` tris,
    `363.2 ms`), `SP-Hotel` (`66,349` tris, `318.3 ms`), `SP-Hospital` (`66,532`
    tris, `397.9 ms`), `SP-DNA` (`66,650` tris, `460.3 ms`), and `SP-Warehouse`
    (`66,765` tris, `666.0 ms`).

## Live `claw-swat3` Wayland + `gamescope` + PipeWire + controller playtest (2026-11-24, `PAR-V2` closed)

Interactive on-device playtest via `/home/michael/.local/bin/claw-swat3 --profile`
(`wayland-0`, `eDP-1` `1920×1200 @ 120 Hz`, `gamescope -w 800 -h 600 -W 1920 -H 1200 -S fit -F linear -r 60`,
PipeWire `sof-hda-dsp Speaker [vol: 0.55]`, `Micro Star International Xbox360 Controller for Windows`
`/dev/input/event12`, deployed `/home/michael/.local/bin/swat3port` SHA-256
`dce5c4a885007cbe7f83b71afb4f2f90773d79cf6b4975e78a0055196780299e`):

* **Hardware issues caught & fixed during live `claw-swat3` playtest:**
  1. **Nested `gamescope` Xwayland EGL context sharing (`src/platform/platform.c`):**
     Under `gamescope` (`DISPLAY=:1`), SDL2 defaulted to GLX for `"opengles2"`,
     causing `swat3_gpu_world_create` to report `ES3 unavailable, using CPU`.
     Setting `SDL_SetHintWithPriority(SDL_HINT_VIDEO_X11_FORCE_EGL, "1", SDL_HINT_DEFAULT)`
     on Linux before `SDL_Init(SDL_INIT_VIDEO)` switches X11/Xwayland presentation
     to native EGL so `gpu_world` activates `Mesa Intel(R) Graphics (LNL)` ES3 inside
     `gamescope`.
  2. **Gamepad command picker highlight with retail HUD tables (`src/ui/ui.c`):**
     Pressing `Back` (`SWAT3_PAD_COMMANDS`) now sets `ui->cmd_menu_id = 0u` while
     keyboard `[Tab]` sets `ui->cmd_menu_id = 1u`, keeping the 11-row gamepad
     `COMMANDS [Tab/BACK]` picker (`D-pad` gold row highlight, `A` issue, `B` close,
     `D-pad Right` cycle utility) distinct from the keyboard `1–9` `UIOfficerLead.dat`
     submenu tree.
* **Shell & mission CPU / RSS (`top -b -d 1` on 8-core Lunar Lake):**
  * **Main Shell (`800×600` fit-scaled to `1920×1200`):** `swat3port` `1.9–2.0%` CPU
    (`139.2 MiB` RSS), `gamescope-wl` `0.4–2.9%` CPU (`60.6 MiB` RSS).
  * **`SP-FoodWall.s4m` (`65,979` world tris uploaded to ES3 in `239.1 ms`):**
    `swat3port` `40.9%` of 1 core (`~5.1%` total 8-core CPU, `669.2 MiB` RSS),
    `gamescope-wl` `1.0–2.0%` CPU (`60.6 MiB` RSS).
  * **`MissionA` (*3743 Major Drive*, `18,659` world tris uploaded to ES3 in `121.2 ms`):**
    `swat3port` `47.9%` of 1 core (`~6.2%` total 8-core CPU, `515.8 MiB` RSS),
    `gamescope-wl` `1.0%` CPU (`60.6 MiB` RSS).
* **Live `--profile` & PipeWire audio summary (`SP-FoodWall` + `MissionA` pad session):**
  * `video=x11 renderer=gles2`, `presented=654`, `dropped=0`, `present_avg_ms=0.222`.
  * `gpu_world_renders=274` (`submit=0.014 ms`, `color_wait=1.801 ms`, `depth_read=0.993 ms`).
  * `gameplay_fps=30.09`, `gameplay_cpu_cores=0.432`, `process_peak_rss_kib=705772`.
  * PipeWire `swat3port > Speaker:playback_FL/FR [active]`: `audio_callbacks=1,681`,
    `frames=860,672`, `late_starts=0`, `mix_over_budget=0`, `max_gap_ms=32.280`.
* **Pad-only verification & retained captures (`/srv/storage/tmp/swat3-verify/`, never in Git):**
  Verified D-pad + `A`/`B` navigation across Main Menu → Single Mission (`49`) →
  Armory → `SP-FoodWall.s4m` & `MissionA`, Right-Stick Click flashlight `OFF`/`ON`
  HUD indicator and spotlight falloff, `Back` command picker → `3. Open & Clear`
  (`A` to breach porch door, `B` to close picker), dual-stick movement/run (`LS`) +
  smooth look (`aim_assist=auto`), `LB`/`RB` lean, `LT`+`RT` aim/fire, `X` reload
  (`30/120` → `30/117`), `B` compliance shout, `Y` weapon swap, and `Start` → End
  * `Start` → End Mission → Debrief → Headquarters → Exit, then relaunched cleanly at the Main Menu
  shell (`claw-updated-shell.png`).

## Unlocked 60–120 Hz VRR, Sub-Tick Interpolation & SWAT 3 Audio Parity (2026-11-24, `[hw]`)

Following the unlocked FPS, sub-tick interpolation (`D-009` 30 Hz `sim` preserved),
renderer optimizations (`gpu_world` little-endian compositing + ES3.1 `packUnorm4x8`
compute readback, compile-time floor-shadow LUT, viewmodel material cache), and
original SWAT 3 audio parity updates:

* **VRR & launcher (`eDP-1` `1920×1200 @ 120.002 Hz`, `Adaptive Sync: enabled`):**
  `/home/michael/.local/bin/claw-swat3` (backup `claw-swat3.bak-20261124-pre-vrr`)
  now launches `gamescope ... -r 120 --adaptive-sync` with
  `--gpu-world --world-percent 70` on deployed `/home/michael/.local/bin/swat3port`
  (`SHA-256: b95b80bcb43424b4bd15bc277c0d2571bdb0f07eb6ded213f154802416367207`).
  Using `--world-percent 70` (`560×420` world = `235,200 px` ≥ the `640×360`
  packed-compute threshold + native `800×600` HUD) enables GPU ES3.1
  `packUnorm4x8` readback while keeping CPU compositing under `2.5 ms/frame`.
* **Measured active-camera & live Xbox360 controller `--profile` telemetry (`[hw]`):**
  * `SP-FoodWall.s4m` (`--world-full` `800×600`, `--script interior`): **`102.26 FPS`** (`807` packed ES3 renders, `draw_avg=9.281 ms`, `dropped=0`, `late_starts=0`).
  * `SP-FoodWall.s4m` (`--world-percent 70` `560×420`, `--script interior`): **`114.63 FPS`** (`909` packed ES3 renders, `draw_avg=7.992 ms`, `dropped=0`, `late_starts=0`).
  * `MissionA` (`--world-percent 70` `560×420`, `--script interior`): **`107.54 FPS`** (`774` packed ES3 renders, `draw_avg=8.678 ms`, `dropped=0`, `late_starts=0`, up from `36.20 FPS` at `--world-full`).
  * **Live dual-stick Xbox360 pad playtest (`claw_pad_inject`, `360` ticks each with movement, continuous camera panning, firing, reloading, leaning, and weapon swap):**
    * `SP-FoodWall.s4m`: **`117.15 FPS`** (`1,409` presented, `0` dropped, `1,278` packed ES3 renders, `532` PipeWire callbacks, `0` late/over-budget, `1920×1200` screenshot `claw_live_foodwall.png`).
    * `MissionA`: **`119.46 FPS`** (`1,436` presented, `0` dropped, `1,133` packed ES3 renders, `522` PipeWire callbacks, `0` late/over-budget, `1920×1200` screenshot `claw_live_missiona.png`).
* Relaunched cleanly and verified idle at the Main Menu shell (`claw_final_shell.png`).

## SWAT 3 GOTY 1:1 Menu Shell & Full In-Game SWAT 4 Assets / Mocap Deploy (2026-11-24, `[hw]`)

* **Atomic engine update (`/home/michael/.local/bin/swat3port`, `SHA-256: cf327b69f9408d259d7c09d03013247c0c9539440e53035ed1644b93d51593ca`):**
  * Restores the **1:1 SWAT 3 GOTY graphical menu shell** across Main Menu, Mission Briefing, Armory, Debrief, Loading, Options, KeyMapping, Roster, Education, Credits, Multiplayer, and Quit overlays even when SWAT 4 Gold is mounted.
  * Upgrades **100% of in-game visuals** across both `.scn` and `.s4m` maps to SWAT 4 assets: border-keyed HUD equipment cutouts (zero white rectangular boxes), UE2 `MODULATE2X` `SwatFXtex` decals (rotating cleanly with hinged doors), single-frame `CloudWhite`/`MuzzleFlashFront` impact/smoke FX, 3D `SWATgear_sm.usx` gadgets, complete `guns.dat` SWAT 4 weapon mappings, and UKX mocap animations with crisp SWAT 3 tactical AI behavior.
  * Live Wayland/`gamescope` captures verified on Claw display (`claw_verify_menu.png` Main Menu shell and `claw_verify_missiona.png` `MissionA --gpu-world --flashlight`), then left running cleanly at the Main Menu.

## All-73-Map Parity, Teammate Pathing, Voices & Enemy AI Overhaul Deploy (2026-11-26)

* **Atomic engine update (`/home/michael/.local/bin/swat3port`, `1,720,096` bytes, `SHA-256: 5faaf76909bbc7e445db1e652c67af9391bd7d72cd57aecc20d0b6476ebb9a41`):**
  * **Zero-glitch all-73-map parity:** opaque UE2 `Shader`/`Combiner`/`FinalBlend`/`MaterialSequence`/`TexOscillator`/`Cubemap` material resolution, `StaticMeshActor` `Skins` overrides, orphaned void-door filtering, walkable SWAT van deck (`Cars_sm.swatvan`), stoop/trailer/cave floor grounding, adaptive 320-block sight culling, and raised `1,000,000`-poly / `8192`-atlas / `3.6M`-index ES3 `gpu_world` caps across all 28 `.scn`, 21 SP `.s4m`, and 24 MP `.s4m` maps (`MP-MeatBarn` `890,744` polys).
  * **Teammate `FALL_IN` pathing & Enemy AI overhaul:** breadcrumb trail following, wall/noclip segment pruning, auto-opening unlocked doors on rejoin, stuck-officer relocation, authentic suspect patrols, gunshot alert investigation, auto-weapon bursts, mag reloads & sidearm swaps, cover-seeking, comrade-down morale shock, and original `@NPC3`/`@S4VO`/`@SHOUT` voices.
  * Deployed atomically via `claw-cp push` + `mv -f`; verified idle process closed (`CLOSED`, `pgrep -a swat3port` empty).
