# Dialog DAT observations — 2026-11-18

Sources: owner's local GOG GOTY installation, private C11 VFS/SCN probes,
and the shipped Worldcraft FGD's TriggerBase/Trigger definitions. No original
code, dialog text, waveforms or other game assets are reproduced here.

## Tables and sequences

The global table is `SWATDATA/Data/Global/dialog.dat`. Classic missions use
`SWATDATA/Data/Mission/Dialog/<letter>_dialog.dat`; mission archives can instead
supply `data/missiondialog.dat`. Repeated archive paths must be resolved inside
the selected mission, rather than by a global basename search. Audio basenames
also need to exclude other mission archives while retaining loose/core/mod
override precedence.

An unindented header supplies **noun case**. An indented single token supplies
the **verb**. An entry can contain several numbered speaker lines and waveform
lines. The first waveform token has eight characters, a dot, then three
alphanumeric characters; the dot is removed to obtain the PCM basename.
The suffix is not necessarily decimal. Quoted subtitles wrap onto following
lines, including the waveform line. Identifier comparisons are case insensitive.
Bracketed directives are separate script instructions, not subtitle text.
The parser now retains numbered speaker identifiers, delivery markers and
standalone three-argument bracketed requests with their preceding waveform
index. Delivery-marked quoted alternatives remain caption material. These
records now execute bounded follow-on dialog requests. Actor gameplay commands
are not dispatched from the presentation clock.
Digit-leading caption continuations are consumed before speaker detection;
an unindented structural header recovers from a missing closing quote (present
in the shipped global table).

The three request arguments are **noun verb case**, matching the executable's
console-command help string and the FGD property descriptions. Header order is
therefore different from request order.

Independent token scanning and the C parser agree on **2,963 waveform lines**
across the 27 supplied mission tables. MissionW has no mission-specific dialog
table in this installation. `tests/test_audio.c` records exact counts for all
28 catalog entries; these are metadata facts, without original dialog content.

## Scene trigger facts

The FGD describes `Dialog` and `DynamicDialog` as mode-specific noun/verb/case
requests, `TriggerDelay` as delay before triggering, and `ResetDelay=-1` as no
reset. Initial `State` values are 0 ready, 1 delay then trigger, 2 delay then
reset, and 3 disabled. `Info_Trigger` is the point variant of a solid `Trigger`.

Solid trigger touch bits are 1 player, 2 officer, 4 bad guy, 128 civilian,
and 256 hostage. Other documented bits include shot/use/toolkit activation;
those require the gameplay target/activation graph. Private SCN probes confirm
mode-specific requests and delayed startup triggers in several missions.

## Implemented transport and remaining parity

`sa/dialog.c` parses bounded metadata and wrapped captions. `sa/audio.c` selects
mission sequences before global ones, enqueues whole sequences or rejects them
when full, and decodes the next line on the main thread. Radio playback uses
the existing SA mixer and generation handles. The decoded cache can retire
inactive clips beyond 128 distinct names while retaining active, ambient and
current-update references within its existing 16 MiB budget. Captions follow
the active radio voice and are copied to presentation-only UI state.

The presentation scheduler covers archive entry requests, delayed startup,
player/officer/contact touch bounds, mode selection and one-shot reset latches.
Initial state 1 uses TriggerDelay; initial state 2 uses ResetDelay before
becoming ready. Named target chains, flag-checked shot/use/toolkit notifications
and Trigger_Device's toolkit Target2 branch now schedule dialog. Chains use at
most 64 firings per update; excess ready triggers remain pending. A trigger
cannot fire twice in the same update, so cyclic targets cannot spin the tick.
Player and human co-op shot/use observations enter through a one-way scene
sink, excluded from replay hashes and snapshots. The current observation uses
nearest submodel AABB intersection clipped to the gameplay ray's wall/actor
distance. Exact brush-contact/activation priority still needs original probes.
Toolkit notifications are supported at the scheduler API; toolkit equipment,
input and gameplay effects are not thereby implemented.
Unreferenced classic HIGHGROUND/ALL/START_MISSION sequences play on entry;
this fallback timing is an inference from the data and still needs original
behavioral confirmation. Touch currently uses the trigger submodel's bounds
and the existing player-sized hull, not an independently verified original
brush-contact algorithm.

Radio loading is deferred until its owned voice has finished. A missing/corrupt
cue is retired from the queue and marked failed until mission change, rewind or
play/menu reset. A separate 128-name negative cache also covers effects, menu
sounds and different cue records sharing a failed waveform; entries retire in
bounded FIFO order when full. Transient decoded-cache pressure or resample-buffer
allocation failure keeps a radio request queued, with a 30-tick retry interval,
without marking its cue failed. One actual load can look for CMP and then WAV
fallback. Loading remains synchronous on the first required attempt; these
bounds are not a VIM1S cold-load latency measurement.

Trigger touch audiences treat human-controlled officer slots as players. The
local co-op slot is also a player before its first sim step sets the human flag;
other AI officer slots retain officer-only eligibility. Regressions cover both
local and remote human slots entering player-only and officer-only volumes.

Seventh-pass continuation entries retain their source table/index and request
depth. After the preceding waveform finishes, bracketed requests are expanded
ahead of the source sequence's next line, in source order. Whole-sequence queue
admission still applies; eight nested requests bound cyclic chains across ticks.
Missing audio still reaches its continuation. Mission/menu/rewind transitions
clear pending continuations before their tables are released. The mixer callback
does no script execution. Completion-based scheduling is an implementation
inference, not a verified original timing rule.

Non-radio speaker identifiers matching an exact active NPC name now route through
the existing spatial-awareness shout propagation at that actor's position; the
R delivery marker retains squad radio delivery. Unmatched identities retain the
existing radio fallback. Synthetic PCM regressions cover left/right pan, source
order, waiting for completion, missing cues, bounded cycles, rewind and unchanged
canonical state. HUD captions now measure the actual font-atlas advances when
wrapping, including explicit newlines and long unbroken words.

**Eighth-pass radio & speaker parity updates (`PAR-H5`):** `@DLG:` radio and
shouting cues now cover RoE switches (`@DLG:PLAYER:DYNAMIC:ALL` / `STEALTH`),
dryfire empty-reserve alerts (`@DLG:ELEMENT:NO_AMMO:*`), weapon/door/breach/utility
state cues, and suspect/hostage class prefixes (`@DLG:SS1:SURRENDER:*`, `HIDE`,
`HOSTAGE` mapped from character skin IDs without falling back to `ELEMENT`).
Radio event queues deduplicate redundant routine `(noun, verb)` entries, rotate
`RANDOM_1..3` variants across star cues, and allow priority-2 casualty/bomb
reports (`OFFICER_DOWN`, `SUSPECT_DOWN`, `BOMB_DETONATED`, `OFFICER_INJURED`,
`HOSTAGE_DOWN`) to preempt queued routine priority-0 chatter. Live non-radio
actor lines track moving NPC speakers each frame via updated spatial hearing
(`gain_l`/`gain_r`, low-pass cutoff, reverb send, and echo). Direct
`swat3_audio_dialog()` calls retain FIFO whole-sequence behavior.

**Open items:** actor gameplay directives outside dialog tables, exact original
radio timing/mix curves, and VIM1S cold-load performance measurements remain open.

Synthetic tests cover sequence order/text, delayed and mode-dependent triggers,
one-shot latching, whole-sequence queue rejection, archive isolation, rewind
reset, cache eviction with a live independent voice, and unchanged sim hashes.
Third-pass regressions cover state-1/state-2 deadlines with both delay orderings,
numeric caption continuations on both sides of a waveform, missing-quote recovery,
speaker/script metadata retention, 1,000 busy-radio updates without loading the
queued corrupt cue, repeated failed requests without additional load attempts,
target cycles, the toolkit alternate target, and shot/use occlusion. Observed
shot/use callbacks leave full simulation snapshots identical to a control run.
No scheduling/cache/caption state enters sim snapshots or replay hashing.
VIM1S performance acceptance remains required; host tests do not establish it.
