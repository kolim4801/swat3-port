# Shared presentation and Spatial Awareness

Develop one C11 and SDL2 game on the existing engine. The Khadas VIM1S is the
acceptance platform. The Mac supports development and repeatable smoke tests.
Use the readability and visual detail of a SWAT 4-era tactical game as a target,
with original missions, art and recordings, and a distinct interface.

## Shared game and mission data

- The shared runtime owns the HUD, rebindable controls, player and squad
  identities, suspect and civilian model libraries, animations, weapon models,
  reusable map props, materials and textures, weapon sounds, and squad speech.
  Resolve these through stable, versioned asset identifiers.
- A mission supplies layout and collision, rooms and portals, doors, light and
  acoustic data, entrypoints, objectives, NPC placements, scripts, and local
  sound cues. Resolve an optional mission sound override first, then the
  corresponding shared cue. Reject missing required geometry, identities, or
  objective references before play.
- Each chapter owns mission order and story progression. Keep a shared squad
  identity, HUD, and controls across the chapter transition. Run briefing,
  roster, and loadout before every mission. Carry Chapter 1's outcome into
  Chapter 2's opening briefing through an explicit saved progression field.

## Spatial Awareness is the first release gate

Every mission in both chapters must pass deterministic checks for room
assignment, including both sides of relevant boundaries, door transitions,
sight versus collision, sound attenuation and direction, AI reactions, and
player audio. Run synthetic fixtures in asset-free CI. Run map-specific probes
for each authored mission with a reproducible seed and record the expected
results. Verify recorded replays on both the host and the physical VIM1S.

The 28-mission GOG compatibility run is a separate check on existing engine
behavior. Its structural test checks that every authored room and valid door
loads, validates the graph references, probes the spawn room and local sound,
and exercises door state and snapshot restore past the former 64-door cap.

Mission V uses 42 reciprocal transitions decoded from its compiled world
cell table. Two passages intersect real door panels and follow the same
open fractions as the simulation doors. BSP references are validated in
all 28 compatibility maps, which contain 1,865 compiled transitions.
The decoder supplies maps whose entity-based graph has no usable links.
Maps with a working door/entity graph still require a transition-by-transition
merge and door audit. Openings inferred from labeled floors remain a fallback
for scenes without a usable compiled table. Original-game response timing still
needs measured reference tests.

## Playable milestone and expansion

Complete one original mission from briefing through roster and loadout, play,
objectives, debrief, and save/reload. Exercise the intended shared HUD, controls,
models, textures, and audio. Verify input, visual rendering, and audio on the
physical VIM1S at the repository's frame time, memory, load time, and Spatial
Awareness budgets. Record audio dropouts during that run. Expand the story only
after this milestone, applying the same checks to every mission in both chapters.
Version mission packs, saves, and deterministic replay rules.

## Verified engine checkpoint

The compatibility career briefing now routes through squad review and loadout
before deployment. Canceling squad review returns to the briefing. Single
Missions still offer direct deployment.


On the VIM1S, all 28 maps ran the native propagation benchmark within 1.5 ms
per tick. The maximum observed mean was 0.925 ms/tick, with one event per tick
and one query per active NPC for 120 ticks on each map. Mission V loaded in
625 ms during that run. The benchmark covers propagation and map
load only. Full rendering, audio, and input acceptance still requires a
playable device run.

Build the reproducible benchmark with the ARM64 toolchain and run
`sa_bench <installed-gamedata-dir>` on the VIM1S. The output includes the
installed map count and the slowest mean. The benchmark returns a nonzero
status when the propagation budget is exceeded.

## First original playable mission

Relay Annex is a two-room prototype authored for this port. It loads from its
own mission archive and uses generated geometry, original synthesized
footsteps and door audio, and original shared character models. Its normal
career route is briefing, squad review, loadout, then deployment. Simulated
player input opens the door, verifies the resulting change in sight and
acoustics, locates the technician, and completes the rescue. An in-memory
snapshot restores the open door after reloading the level.

Generate the pack with `cmake --build <build-dir> --target relay_annex`. The
standalone game data directory is `<build-dir>/relay-annex`. Start the existing
port with `--gamedata <build-dir>/relay-annex`. The pack can be tested without
the commercial game data. Further visual detail, weapon models, and an interactive VIM1S
acceptance run remain open.

Career mode uses the catalog order. Finishing a mission records the next
assignment and cumulative score. Failing or leaving an unfinished assignment
returns to its briefing. At the end of the catalog, the career shows its
results. A restarted game resumes from the saved assignment. The default save
is under `$XDG_DATA_HOME/swat3port` or `$HOME/.local/share/swat3port`. Use
`--career-save <path>` for a separate playthrough. Adding missions to the end
of the catalog leaves existing progress usable.

The prototype completed under keyboard input in the Linux window, reaching
the debrief with the technician rescued. Its playthrough test also passed
natively on the VIM1S and Mac. The live VIM1S compositor
also displayed Relay Annex via GLES2 with ALSA playback running. The offline
mixer verified audible sample output from the generated sound files. F is the
default interact key. L toggles the flashlight.

### Shared character assets

The game loads the role set once when it finds
`shared/presentation/v1/actors.ready` in the game data. The lead and squad use
the officer model. Civilians and hostages use the civilian model, and suspects
use the suspect model. The shared files live outside `Missions/` and load by
exact versioned path. The complete set includes 24 materials and two authored
idle and walk cycles for the shared 11-joint rig. Incomplete sets fail
initialization.

Relay Annex asserts that the role set survives a mission reload, that all three
models draw visibly with their own materials, and that each mesh changes pose
over the walk cycle. The test also checks sight and acoustics when the portal
opens, exercises snapshot restore, and completes the rescue.

The native VIM1S benchmark for Relay Annex measured 0.009 ms per tick for
five propagation queries per tick. The live Wayland/GLES2 run drew the new
civilian model at 800×450 with ALSA open. Peak sampled RSS was 92 MiB
including the screenshot. The model and scene checks also passed on the Mac.

### Shared effects and speech

Resolve an asset in the current mission's sound directory first, then the
versioned shared audio directory, and then the compatibility catalog. Select
a complete dialogue sequence from the first applicable mission, shared, or
compatibility table. The first authored set covers squad acknowledgements,
player speech, and training effects. Relay Annex has its own entry cue.
Verify decoded output, captions, source precedence, and the impact of a
portal on listening with the shared assets loaded.

Relay Annex ships one entry line, 13 shared spoken cues and 12 synthesized
effects in the versioned data. Regenerate the voice assets with FFmpeg and
Flite or the macOS voice synthesizer on the build host. The Linux authoring
path applies a speech-band filter and peak limiter.

The VIM1S native tests exercised the mission WAV override, a damaged local
file falling back to the shared effect, and shared speech in a second map
fixture. From the dispatch room toward the relay room, the mixed footstep
was silent with the door closed and audible with it open. The board's
live ALSA playback ran while the complete startup caption appeared at
800×450.

### Shared map materials and fixtures

Give every authored face a short, versioned texture path that fits an SCN
material field. Generate those textures outside the mission archives. Verify
the required assets before replacing the running mission. Use reusable
fixture geometry with the same polygons for rendering and collision. In Relay
Annex, check that the equipment cabinet blocks sight within the relay room
and that the straight path through the door remains clear when open.

Relay Annex now uses eight original materials from the shared directory.
The cabinet obstructs visibility and movement in the relay room. The nearby
aisle and open portal remain passable. A missing door texture prevented the
deployment in a test. The VIM1S loaded the map in 6 ms in the Spatial Awareness
benchmark, again averaging 0.009 ms per tick over five propagation queries.
A 90-tick replay matched the Linux host on the physical board.

### Shared equipment models

Build five original stylized meshes for the available training equipment.
Reuse each mesh in the loadout, the first-person view, and the squad's
animated hand attachment. Load each versioned asset once. Preserve the
existing equipment catalog and simulation. Test loadout switches and model
attachment on the VIM1S alongside the Spatial Awareness playthrough.

The v1 data loads five meshes once and shares their materials with the squad.
The loadout previews and first-person view use the same mesh pointers. The
squad uses the authored hand attachment with the current pose. The VIM1S ran
the five-mesh, armory-selection, and Relay Annex playthrough tests and captured
both views at 800×450. All armory buttons fit that resolution. Spatial
Awareness averaged 0.008 ms per tick over five queries, and the 90-tick
replay matched the Linux host.

## Two-chapter campaign preview

The prototype data now includes Relay Recovery and Service Corridor in
`shared/campaign/v1/order.txt`. The order file declares each chapter and
the map IDs beneath it. Only declared assignments count toward the career.
Additional mounted maps remain accessible in Single Mission. Moving a
completed assignment invalidates its saved prefix. Appending new assignments
keeps the existing progress.

Relay Annex opens the story. Its rescued technician identifies two missing
colleagues at Switchyard Service. The second briefing shows the previous
assignment's rating from the save. Version 2 career saves retain the last
rating and cumulative score. Version 1 saves still resume with their original
completed assignment. Their final rating can be reconstructed when they only
contain one assignment.

The Switchyard rescue crosses two separate doors and three acoustic cells.
The playthrough uses the ordinary roster and loadout screens for each chapter.
It checks that the service worker responds to the arrival direction once both
portals are open, that player audio is audible on the open route, and that
rescuing both civilians completes the chapter. It then reloads the completed
career from disk.

Both assignments were completed through keyboard input in the Linux game
window. Restarting between them restored the second briefing and the first
assignment's 83-point rating. The VIM1S passed the complete automated
walkthrough. Switchyard's six-query propagation benchmark averaged 0.011 ms
per tick. Both 90-tick replay hashes matched on the Linux host and the board.

### Cooling Exchange and mission maps

The second chapter now has a second assignment. Cooling Exchange reuses the
shared characters, effects and materials, with four rooms and a separate
door on each connection. From the inspection wing, an open loop can carry
footsteps into monitoring while the direct door still blocks sight. Opening
the direct door switches the perceived direction to the shorter route.

The briefing artwork is generated from each mission's geometry. It shows
room footprints, fixtures, amber doors and the green entry marker. The
third mission appends to the existing order, so a save from the two-mission
preview advances to Cooling Exchange.

The campaign walkthrough rescues the shift supervisor after opening the
three doors on the detour. It checks the simulated arrival direction and
mixed audio, then opens the direct route and verifies audibility and line
of sight. The two-mission save from the previous preview resumed at the
Cooling Exchange briefing in the Linux window. The VIM1S completed all
three walkthroughs and matched the Linux host's 90-tick replays.

Room music uses the same floor-based cell lookup as sight and hearing. The
audio regression test keeps the lead and the co-op listener in different
rooms with overlapping bounds and compares the resulting mix to the
expected fade into the silent room.

All three campaign maps include a check that a scripted sound turns a
civilian toward its audible arrival. Relay Annex and Cooling Exchange use
the same footstep source before and after opening the route. Switchyard
Service uses the door sound through its two linked portals.

### Telemetry House

Dispatch the squad to a second-floor technician after Cooling Exchange. Use
an original two-deck layout with a lower equipment room, switchback service
stairs and an upper instrument room. Both deck doors connect through the
stairs. Draw the two decks separately in the briefing. Append the assignment
to Service Corridor so previous saves retain their place and score.

Start with an automated career deployment. Probe floor identity at matching
horizontal coordinates and verify that the slab blocks a direct sight ray
after both doors open. Open both doors using player movement and interaction,
then verify that footsteps arrive via the stair door and the technician
responds in that direction. Complete the rescue, reload the career and run
the four-map replay and performance checks on the VIM1S.

The walkthrough passed on Linux, macOS and the physical VIM1S. At the same
horizontal coordinates, the lower and upper samples resolve to different
rooms. The mixed footstep is silent with both doors shut and audible from
the stairs once both open. The upper technician turns toward the door,
and the slab still blocks the direct sight ray. The playthrough ascends
both flights, rescues the technician and reloads the completed career.

Telemetry House loaded in 7 ms in the native Spatial Awareness benchmark.
Five queries per tick averaged 0.011 ms. All four 90-tick replays matched
between the Linux host and the physical board. The packaged engine ran
Telemetry House on the VIM1S compositor at 800×450 with ALSA open.

### Freight Records

The next assignment follows the shipment lead from Telemetry House. A
three-room freight archive uses offset doorways, one armed suspect, and
one hostage. Verify that the closed intake door blocks the sight ray and
footstep mix. Opening it exposes the sorting room and changes the suspect's
facing in response to the audible footsteps.

The mission's worldspawn requires a weapon to be secured before debriefing.
The briefing and HUD show this requirement. The campaign test arrests the
suspect, rescues the hostage, and verifies that completion waits for the
evidence. It secures the dropped weapon and reloads the completed career.

Player, co-op, and squad interactions share the same reach check. It uses
height difference and the scene's walls and door panels. The Telemetry
House test checks that a surrendering contact and a dropped item above
the player cannot be reached from below. It also checks evidence on the
far side of a closed door, then opens the door and collects the item.

The exported Freight Records package passed the complete five-assignment run
on the VIM1S. The new scene loaded in 7 ms in the native Spatial Awareness
benchmark, with six queries per tick averaging 0.011 ms. All five 90-tick
replays matched the Linux host. The physical board rendered the Freight
Records evidence HUD at 800×450 with ALSA playback open.

### Squad movement between rooms and decks

Use the same walk collision and floor height for the lead, co-op soldiers,
and AI squad. The squad can slide along a wall when a diagonal step hits it.
Noncombatants check sight before responding to an officer nearby.

Telemetry House and Freight Records place ordered squad waypoints along
the stairs and through the offset doorways. In SCN data, list
`squad_waypoint` entities in travel order with the `origin` at foot
height. The AI can join a visible portion of the route in either direction.
It checks body clearance at the doorway before making a shortcut. Maps
without waypoints use direct movement with the same collision checks.

The automated test takes all four officers to Telemetry's upper deck and
back down, waits at a closed door in Relay Annex and moves through when it
opens, and follows through both offset doors in Freight Records. It also
checks that a civilian won't surrender merely because an officer is
on the floor below.

All movement and civilian perception assertions passed on the physical
VIM1S against the exported mission archives. The complete test took
7.47 seconds without video output. The five 90-tick replay hashes also
matched the Linux host. Mean propagation remained at or below 0.011 ms
per tick in the five-map benchmark.

### Shared character detail

The officer, civilian, and suspect models now use 64×64 original materials.
The head UVs map the eyes, nose, mouth, and hairline to their own regions.
The officer uses a layered helmet and visor, with a separate textured
armor carrier. All three roles have a collar and a softer body outline.
The role models continue using the common skeleton and walk cycle.

The campaign test decodes the new maps and checks that facial triangles use
the head UVs. It draws all three models through the game's textured renderer,
animates them and checks the shared equipment attachment. The officer remains
below 1,000 triangles and all role meshes fit the 1,024-vertex budget.

The exported character pack passed the five-mission campaign on the
physical VIM1S and the targeted tests on macOS. The VIM1S Wayland launcher
rendered the new suspect model in Freight Records at 800×450 with ALSA
open. The five simulation replay hashes still match the previous pack's
hashes on the Linux host.

### Signal Vault

The sixth assignment starts from either Loading Annex on the west side
or Service Bypass on the east. Both start the whole squad on the side
selected in the briefing. The artwork shows both entry arrows pointing
into the building. Inside, the unlit vault connects through two doors
that can be opened independently.

The playthrough selects and deploys both entrances using the briefing,
squad and armory controls. From each side it verifies a silent footstep
mix behind the closed door, the direction of the audible route after
opening it, and the operator's corresponding reaction. With the door open,
the sight probe still distinguishes the dark cell from an illuminated
target. The playthrough toggles the flashlight with the normal action and
measures the resulting brightness in the rendered view. It rescues the
operator from both entrances and verifies career completion after reload.

The exported package passed on the VIM1S. Seven 90-tick replay cases
matched Linux, counting both entries at Signal Vault. The board rendered
both starts at 800×450 with ALSA playback open. The six-map propagation
benchmark averaged 0.009 ms per tick on Signal Vault and no more than
0.011 ms per tick across the current campaign.

### Generator Hall

The seventh assignment follows Signal Vault in the same career. Players
rescue the mechanic and shut down the generator using the Toolkit. The
briefing map shows the intake and the hall.

A mission can give a Toolkit device a required objective and link its
state to the noise floor of a named cell. The same state stops the
generator's loop. Restoring a simulation snapshot restores the noise
floor, the loop, and the objective. Both objectives must be complete
for career progress.

The campaign test opens the intake door, verifies that running footsteps
still fail to alert the mechanic, and operates the cutoff using the
normal controls. It then checks the footstep mix, the direction of
arrival, and the mechanic's reaction. It also verifies that rescuing
the mechanic with the generator running leaves the assignment open.

The native VIM1S playthrough took 8.22 seconds for all seven missions and
both Signal Vault entries. All eight short replay cases matched the host.
Generator Hall's five-query propagation benchmark averaged 0.008 ms per
tick. The Wayland/ALSA test ran at 29.5 presented frames per second with
no late audio starts or over-budget audio callbacks in 180 ticks.

### Validate acoustic objectives at deployment

The loader builds the acoustic world before committing the mission.
`RequiredForMission` accepts 0 or 1 on a usable Toolkit device.
`NoiseCell` names a unique room and `QuietNoiseLevel` assigns a lower
masking level in that room. A `soundent` with `SilencedWithCell`
references a room with a configured cutoff. A rejected map leaves the
current scene and equipment in place and the armory displays the error.

The playthrough loads variants with a missing room, an ineffective
quiet level, a disabled device, and a broken ambient link. It checks
that deployment fails before replacing the running scene, then checks
the load failure through the armory controls and the rendered message.

The campaign replay checks compare the packaged dynamic ARM64 engine
against the Linux host. The squad's headings now use a double-precision
angle rounded once to float. The previous ARM64 libraries could differ
by one bit in `atan2f`, which changed the replay digest even with the
same inputs. All eight campaign replay cases matched using the amended
heading calculation, including both Signal Vault entrances.

The command target now rounds the heading vector once at simulation
precision. macOS keeps multiply and add operations separately rounded.
All nine current campaign entry replays matched on macOS and Linux,
including the Cooling Annex command sequence.

### Generator Hall with a controller

Back opens the commands menu. Right cycles the active utility and puts
the cursor on its use action. A uses that item and closes the menu.
These controls use the same simulation actions as keyboard tool
selection and use.

The playthrough deploys from the controller menus, orders the squad to
hold, opens the door, and walks to the panel using controller input.
It tests both keyboard and controller cutoff paths and uses the controller
to rescue the mechanic, complete the mission, and reload career progress.

The VIM1S compositor and ALSA run reached the debrief with the mechanic
rescued and the generator disabled using scripted SDL controller events.
The physical 30-minute rendering and audio test is recorded in
[the VIM1S measurements](../VIM1S.md#generator-hall-on-the-physical-board).

### Room acoustics

Each room in the seven-mission campaign now references a named
`SoundEnvironment`. The loader reads the compatibility sound table
first, then `shared/maps/v1/acoustics.dat` and the mission sound table.
The campaign uses four shared presets and two Generator Hall presets.
A dry room suppresses reflections. A reflective room schedules up to
three repeats at the preset interval. Amplitude and decay control the
echo volume. These cues use the listening room while doorway geometry
still determines how the direct sound arrives.

The playthrough plays an impulse in every campaign room and checks
the spacing, decay, and stereo samples. The synthetic test verifies
the maximum three-second tail across buffer wrap, rejects invalid
presets, and checks a dry override.

The owner-data audit loaded all 28 compatibility missions. Of 292 named
room references, 290 resolve to reverberation presets and two resolve
to ambient cues. The room-bound cues HotelLobby and SubwayCar play
when the listener occupies the corresponding cell. Leaving stops the
loop, including when the doorway remains open. The selected co-op
officer is the listener in a co-op session.

The same sound table order applies to reverb, ambient sources, and music.
A local mission archive overrides matching definitions from the legacy
table and retains fallback definitions for other names. Asset-free tests
cover both paths, and the private GOG test verifies entry, exit, and
re-entry for Civil Unrest and Mission J against their compiled geometry.

### East Gate Terminal

The eighth assignment follows Generator Hall. A blue square on the
briefing map marks the Exit Platform. The player secures the controller
in Dispatch and takes the service door to the platform. The worldspawn
property `MissionExitCell` names the required exit. The loader validates
that name against the acoustic rooms before committing the mission.

The terminal turns ninety degrees between the two doors. The playthrough
checks that footsteps are masked at the dispatch desk by the closed
entry door, prompt the civilian to turn when the door opens, and arrive
at the platform from the service door even without a direct line of
sight. It verifies that either requirement on its own leaves the
mission open, restores a snapshot taken before extraction, and checks
that the completed career reloads with its cumulative score.

### Campaign mission packs

`cmake --build <build-dir> --target field_packs` generates the Relay
Recovery base and the Service Corridor expansion under `field-packs`.
The base contains the common presentation and maps used by both packs.

```sh
swat3port --gamedata /path/to/RelayRecovery --mission-pack /path/to/ServiceCorridor
```

The base career starts with `shared/campaign/v1/order.txt`. Each
`shared/campaign/v1/append.txt` begins with the same version header and
declares complete chapters in mount order. Repeat `--mission-pack` to
mount additional directories before mod archives. Keep mission archive
names unique and leave the completed mission sequence intact to resume
an existing save. A fragment requires a base order. Unknown missions,
duplicate assignments and empty chapters fail during startup.

Field playthroughs cover both the single-directory edition and separate
packs, including a native save earned with only Relay Recovery installed
and resumed at the first Service Corridor briefing.

### Career loadout across restarts

Completing an assignment records the deployment loadout with the career
progress. The new save format carries the squad, the five officer slots,
the camouflage, the primary weapon and sidearm, and the starting rules
of engagement selected in the armory. Tactical changes to stance during
a mission do not replace that starting choice. Restarting the game
restores the choice before the next briefing, including when the new
assignment comes from an appended mission pack.

The same progress file still accepts versions one and two. Weapon and
camouflage identifiers are resolved against the installed catalog on
resume. If a saved item is missing, the menu uses the current defaults
and retains the completed assignments and rating.

### Display and controls preferences

Open Tactical & Input Options from the main menu. Left and right change the
selected value. Selecting an option with the pointer advances to its next
value. Apply and return updates fullscreen, controller aim assist, horizontal
and vertical sensitivity, and both stick deadzones. Discard changes or Escape
returns to the main menu with the last applied settings. A failed save keeps the
editor open for a retry.

Interactive launches read the base INI and then load the player preferences from
`$XDG_CONFIG_HOME/swat3port/preferences.ini` or
`$HOME/.config/swat3port/preferences.ini`. Apply writes the player file by atomic
replacement. Packaged defaults and files supplied with `--settings` can stay
read-only. `--replay` and `--ticks` use the base settings for repeatable test runs.

### Keyboard assignments

Open Keyboard bindings from Display and Controls and select an action. Press
its new key, use Backspace to clear it, or use Escape to cancel capture.
Left and right change pages. An assignment already in use is identified so
it can be cleared or moved first. Restore keyboard defaults resets the draft.
Return to Options and select Apply and return to make the changes live and
save them. Discard keeps the previously applied keyboard layout.

The player preferences store physical SDL scancodes in the `[keys]` section.
A value of `0` uses the shipped default and `-1` clears the keyboard binding.
Escape remains available to exit menus. Mouse button mappings are fixed.

### Controller assignments

Open Controller bindings in Options and select a gameplay action. Press its new
button. If that button is already assigned, the two actions swap assignments.
Use Y to clear the highlighted assignment, Start to cancel capture, and the
left or right D-pad to change pages. Restore controller defaults resets the
draft. Use Apply and return in Options to save it.

Start still pauses, and menu navigation, sticks, and triggers keep their fixed
assignments. The `[controller]` section stores SDL button numbers plus one.
A value of `0` uses the shipped default and `-1` clears the assignment.

### In-mission menu

Escape or controller Start opens the mission menu. Resume, Escape, or Start
continues the current game. Options returns to this menu after applying or
discarding changes. In a local mission the simulation and audio stay paused
through both menus. Choose End Mission to see the debrief.

Restart Mission asks for confirmation, then begins the same map or scenario
at the same entry point with the same spawn variant and starting loadout.
A failed career assignment offers Retry Same Setup in the debrief. The
standalone debrief restart advances the spawn variant. Canceling a restart
returns to the paused mission with the current attempt intact.

In co-op the game continues and the menu sends neutral local input.
Leave Session returns a client to the lobby. End Session closes the host
session and returns the host to the lobby.

### Independent gameplay inputs

Zoom, primary ammo, and secondary ammo use the low action bits reserved for
keyboard and controller input. Equipment controls and simulation commands keep
their existing values. Bindings and saved preferences use the same key names.

Co-op uses the revised input layout after both peers identify their protocol
version. The first client exchange carries neutral input. Use the same build
on all peers when joining a self-hosted session.

### Local multiplayer sessions

Open Multiplayer to find actively hosted co-op sessions on the local network.
The list shows the map, endpoint, and player count for up to eight hosts.
Select an available session with the keyboard, controller, mouse, or touch.
Both players need the same build and mission data.

A host sends an announcement about once a second on UDP port 27963.
A row expires after four seconds without an announcement. Direct Join
accepts an IPv4 address and an optional port. After a disconnect, the lobby
highlights Direct Join and prefills the last address when opened. A new
connection receives the current mission and entry from the host.

Joined officers emit footsteps from their own positions when they move.
Walking and running use different sounds. The listener's room and open
portals determine what each player hears, and AI can react to audible steps.
Each player controls their own flashlight. The HUD shows the active beam,
and the AI sight query uses that officer's light and the room geometry.
The co-op debrief shows the squad result and each officer's custody, evidence,
and device totals. A reconnect receives the report for the current mission.

## Installed mods

With a game-data directory that contains a Mods folder, open Options → Mods
to enable ZIP archives. Left and right move an enabled archive earlier or
later in the load order. Enabling an archive places it last. Higher order
numbers have priority for files that replace the same virtual path. Save and
restart to apply the selected order. Mod order is stored separately from
controls and campaign progress in the swat3port configuration folder.

Repeat the engine's --mod option for an explicit order on a single launch.
Use --no-saved-mods to start without the saved selection. Scripted --ticks
and --replay launches require explicit --mod flags to exercise mods. Co-op
players need the same mods and load order.

ModSounds.dat is merged in archive load order. Later definitions override
earlier IDs. Mission sound tables still control their own music, ambience
and room presets. Weapon audio can resolve mod sound IDs to clip names and
volume, including numbered variants selected by a trailing asterisk. The
mix continues through the Spatial Awareness path. Effects and entity
template tables still need separate compatibility checks.

## Dense-map rendering

The CPU brush pass resolves face visibility flags and texture references once
per scene revision. It resolves materials in file order and shares the normal
texture budget. Camera and door transforms still determine visibility each
frame. A new scene revision rebuilds the material list.

In an instrumented 240-tick VIM1S replay, the steady brush stage took 4.84 ms
on MissionW and 0.48 ms on MissionY, versus 5.16 ms and 0.88 ms with the prior
renderer. Overall frame rate remained about 28.6 and 29.2 FPS. Static GPU
rendering and readback still took about 14–16 ms on those maps. The 30 FPS
target remains open. On the GPU path, `--profile` reports average submission time,
color readback including the wait for GPU completion, and the separate depth
readback. It measures completed GPU renders and excludes cached composites.
The same profile reports mean CPU use in cores across consecutive gameplay
frames and peak resident memory for the process. The CPU figure includes
audio and renderer threads and excludes intervals across mission reloads.

A fresh GPU world render overlaps the CPU brush pass at handheld resolutions
and at larger resolutions in scenes with up to eight brush submodels. The
composite uses inverse depth, with the static world keeping priority at equal
depth. Cached views supply opaque depth for brush occlusion.

In paired VIM1S replays at 800×450 internal resolution, Eastgate went from
11.99 to 12.98 FPS, Relay Annex from 11.92 to 13.17 FPS, and Cooling Exchange
from 13.06 to 13.46 FPS. Across the eight authored missions, all 96 sampled
color and depth frames matched the previous renderer.

On OpenGL ES 3.1, larger views that already overlap CPU brush drawing can
queue a compute shader to pack the color and inverse-depth attachments
before the CPU pass. The normal direct reads remain available on ES 3.0
and when packed readback fails. When packing is active, `--profile` reports
its frame count and average wait after CPU brush drawing, including mapping
and copying the results. The direct color and depth timings average frames
that used the two direct reads.

In paired 800×450 VIM1S replays, the packed path improved all eight authored
missions. Eastgate went from 13.17 to 14.45 FPS and Telemetry House from
14.65 to 16.09 FPS. The 96 authored frames sampled for parity each used
packed readback and matched the direct path in color and depth.

## Impact decals

Impact marks resolve sprite dimensions, opacity and textures from the
mounted presentation data. Global tables load first, followed by mod
definitions in their saved load order and the active mission's tables.
A DecalEffect can reference a named sprite. Mission textures resolve only
within the active mission archive. Decals respect scene depth, support
alpha and additive blending, and leave the depth buffer and simulation
state intact. Missing definitions or art use the existing procedural marks.
This path uses the first frame of an animated sprite. Particle emission,
shell casings and entity-template dispatch remain separate work.

## Scene sprites

Scene sprite placements draw facing, upright and fixed-angle quads in the
main view and the OptiWand view. The renderer also accepts volume_c2 and
volume_c3. It interprets those types as two crossed quads at 90 degrees or
three quads spaced 60 degrees apart, sharing the placement's origin and
orientation. The original engine's plane angles still need verification.
All planes use the same animation frame, respect scene depth, and leave the
depth buffer intact. Sprite tables load in global, mod, classic-mission,
and current-archive order. Numbered frames advance with simulation ticks.
Non-repeating sequences hold their last frame. The renderer indexes
placements once per scene and skips sprites outside the view before
looking up their textures.

The installed-data audit found 1,777 placements across 26 maps. It
rendered all 54 volume placements across four maps in isolation, including
all 66 frame instances. Five maps target named sprites
through 49 references. The presentation scheduler accepts show, hide and
grouped setsprite commands. Switch triggers alternate between their two
outputs according to the initial Switch value. A replacement restarts its
animation and keeps the sprite's current visibility. Both cameras read the
same state. Bare sprite targets toggle visibility, an interpretation still
to be checked against the original. Mission restart resets the sprite state.
The co-op welcome snapshot restores sprite visibility, replacement frame
timing, switch position and trigger timers at the host's current tick.
It checks the compiled scene's entity data and brush bounds before binding
replacement text to the joining client's local scene. A playthrough's past
audio queues stay local. After sending a checkpoint, the host allows up to
four seconds for the first input from the joining client and signals that
wait to established peers. Regular lockstep uses the usual shorter
deadline. All players need a build using co-op protocol v3.

## Texture lifetime through the campaign

The renderer retires decoded textures and cached material pointers on a
change of map. Pausing and replaying the current map keep its textures.
This prevents earlier missions from exhausting the texture slots for later
assignments. The combined-career check renders the first frame of all 36
assignments in order using one render cache and compares the results with
a fresh-cache reference for each map. Decoded texture bytes are counted
separately from total process memory.

## World texture lookup

Static geometry and moving brushes use the same world texture lookup on
the CPU and GPU. Enabled mods and loose overrides take priority. The
current mission archive comes next, with its material path preferred
over a basename match. Classic per-map textures and shared resources
fill remaining references. Other mission archives are checked last for
legacy maps that borrow an otherwise missing material.
The installed-data audit matched all 2,299 material references that
have an exact texture in their own mission archive. It also checked that
previously resolved drawable materials remain available.

## Flowing world materials

The scene loader reads the worldspawn flowrate and tags faces whose material
basename contains flowing, ignoring case. The renderer interprets the rate
as repeats per second along the diffuse texture's U axis. Signed rates
reverse direction. Missing or invalid rates leave the material still.
The original engine's exact rate units remain unverified. The naming and
direction conventions are described in [MarkD's Worldcraft authoring notes](https://www.moddb.com/games/swat-3/tutorials/worldcraft-tutorials-by-markd).

Static world surfaces and moving brushes use the same phase in the main
view and OptiWand. Baked lightmaps continue to sample the authored
coordinates. The GPU reuses a stationary view when the last depth-tested
frame contained no visible opaque flowing surface. Scenes with animated
cutouts still refresh as phase changes because moving holes can reveal
new pixels. The profile reports completed GPU world renders separately
from presented frames.

The installed-data audit loaded 456 tagged world faces across ten maps.
The software and OpenGL ES renderers were checked at a stationary camera
against installed materials. An original texture fixture covered reverse
flow, wrapping, stationary lightmaps, and the CPU brush pass.

## Mission skyboxes

Each camera uses the skybox assigned to its Spatial Awareness cell.
When a cell has no complete sky, the renderer checks the worldspawn sky
and then the first named cell sky. A scene without a complete set keeps
the gradient. The cube follows camera rotation and field of view. Its
pixels stay at infinite distance in the depth buffer, behind world and
actor geometry.

In maps with different named skies, each exposed sightline starts in the
camera's compiled room and follows visible portal outlines in distance
order. The last room with a named sky supplies the backdrop for that
sightline. Rooms without an assignment pass the previous sky through.
Missing textures or an unknown camera room preserve the camera fallback.
Both views use the same path. Walls, closed doors and other depth-writing
geometry keep their pixels.

The six faces resolve through the active map's scoped texture lookup.
The background cache retains up to four recently used cubes separately
from ordinary material slots and releases them on a map change. The face
orientation uses the convention that reduced seam error in sampled
installed sets. The cell authoring conventions are described in
[MarkD's Worldcraft skybox tutorial](https://www.moddb.com/games/swat-3/tutorials/worldcraft-tutorials-by-markd).

## Translucent scene materials

Compiled face opacity and decoded texture alpha multiply for ordinary
world and brush faces. Face values zero and one are hidden. The existing
cutout threshold for texture samples is 16. Fully opaque texels continue
to write depth in both the software and GLES world passes. The translucent
texels blend over the sky and opaque geometry without writing depth.
Flowing materials keep their animated diffuse coordinates and fixed
lightmap coordinates. Stationary cameras can reuse their blended frame
when the opaque colors, depth, brush transforms and visible flow phase
match. Reuse preserves the same blend values.

The live view and OptiWand draw the sorted blend pass after depth-writing
scene objects and before sprite effects. Layers use their transformed face
centers for back-to-front order. Intersecting translucent faces and shared
ordering with translucent scene sprites remain open. Reflective faces
keep their opaque material fallback until reflections are rendered.

The 28-map installed-data audit found raw opacity on dirty glass and
curtains, and partial texture alpha on windows, railings, targets and flowing
materials. The fixture verifies solid, cutout and blended texels, two
overlapping panes, movable brush geometry, sky tint and object occlusion.
A GLES fixture checks that the opaque depth buffer remains available to the
blended pass.
