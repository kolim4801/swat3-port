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

## Current verification limit

The resumed agent session cannot open SSH sockets (`socket: operation not
permitted`). It has not interrupted, replaced or restarted the owner's game.
New screenshots in `/srv/storage/tmp/swat3-verify/hud-{soft,gles2}-800x600.png`
are host captures. Device redeploy, audio listening and CPU measurement remain
pending in a session with device access.
