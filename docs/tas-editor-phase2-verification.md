# TAS editor: seeking and checkpoints

2026-12-03. Phase 2 is the worker-side scheduler, not yet a menu/window.
`TasPlayback` drives the existing `MovieSession` with `TasInputEditor` as its
input source. The same configuration, battery guard, reset/input application and
clock are used by ordinary movie playback. No second core/player thread is added.

## Boundaries and cache

Position N is the state after N input frames, before input row N. Seeks replay
from the nearest valid checkpoint; changes discard only states after the changed
input boundary. Missing multiple revision notifications invalidates all derived
checkpoints conservatively. Request/revision IDs distinguish superseded results.
Cancel retains a completed visible/core boundary, including immediate cancellation
after a checkpoint restore. Replacing the document origin requires reopening.

Default cache: 64 MiB retained storage, at most 4,096 entries, checkpoints every
60 frames with geometrically sparser anchors away from the destination. Entries
include byte-array capacities and a conservative map-node allowance. Input and
initial state belong to the editing document; transient capture/decompression
buffers are bounded by the existing 32 MiB recording-state limit. Cache eviction
never deletes user input; an empty/disabled cache replays from the initial state.

`StatePatch` is the existing rewind codec extracted unchanged for reuse. Random
access checkpoints use its independent compressed mode; ordinary rewind continues
to use sparse reverse deltas. There are no per-frame images or disk writes.
An initial-anchor seek repeats normal movie startup preparation, because native
states omit startup raster geometry (observed at frame 1 in Sonic and Sega CD).

The caller services short advance slices between command polls. Chunk size adapts
to measured frame cost, up to 8 frames; default slice time budget is 8 ms. A frame
or snapshot operation is indivisible, so this is not a hard real-time deadline.
Weave may require 2–3 frames to avoid publishing a lone field after a slice.
Final fields are rendered through the existing rewind-preview scope, suppressing
core notifications, tracing/coverage/access callbacks and intermediate PCM copies.
Audio devices continue to be emulated. The UI/session integration must keep normal
rewind disabled and not feed these replay slices to Lua, achievements or video.

## Checks

- Existing rewind and TAS input tests passed after extracting the common codec.
- Real-core movie integration passed in NTSC, PAL and a generated interlace ROM
  with double-field output. Independent linear reference compares machine/battery
  state and pictures after varied forward/backward seeks; subsequent PCM/state
  matches after resuming. Includes soft resets, cancellation, replacement requests,
  edited input, Undo, revision gaps, zero cache and release on close.
- Real-game probe passed 11 forward/backward destinations and following-frame PCM
  checks over 1,200-frame sequences: Sonic (MD NTSC), Aladdin (SMS PAL), Doom
  (32X NTSC), Darxide (32X PAL), The Terminator (Sega CD NTSC), Night Trap disc 1
  (CD+32X NTSC). These are startup sequences with recorded Start/Right input,
  not complete playthroughs or an exhaustive device/transport audit.
- The first real-game pass exposed incorrect first-frame images in Sonic and
  The Terminator; both passed after restoring startup preparation. Interlace
  initially failed on the final lone-field slice; paired slice boundaries fixed it.
- Probe data/save folders are temporary; BIOS/game images are read in place.
  The probe does not invoke declared Lua save/load callbacks during seeks.

Windows packaging and application-level integration are deferred until the end of
the requested editor batch. Phase 3 adds the UI and queue ownership; Phase 5 covers
the remaining integration constraints. No inactive-editor per-frame work is added.
