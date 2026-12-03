# TAS editor: UI, projects and integration verification

2026-12-03. Phases 3–5 extend the Phase 2 worker-side editor. The window is at
**File → Input → TAS Input Editor**. User guides are shipped as `tas-editor.md`
and `tas-editor.ru.md` in the package's `docs` folder.

## Implementation

- One `TasController` owns the document and existing `TasPlayback`/`MovieSession`
  on the emulation thread. The GUI sends bounded commands and receives at most
  512 visible input rows. One coalesced pending snapshot replaces stale status;
  unchanged paused editors do not publish on a timer. No extra emulation core.
- The table uses an 8,192-row view window so older Qt headers cannot allocate an
  entry per frame in a billion-frame recording. Go, markers and explicit selection
  ranges work outside that window. Player groups can be hidden independently;
  record-over changes the selected subset and preserves others and future input.
- Button painting groups Undo by gesture. Whole-row insertion/deletion, clipboard,
  repeat, button-column shift, explicit truncation, numeric analog/device editing,
  marker Undo, and up to 32 shared-block branches are implemented. Reset/Pico
  events are not automatically painted as held inputs.
- Playback and live recording use the normal frame/audio pipeline. Seeks replay
  silently in bounded slices. Seeking to frame zero publishes the new picture
  immediately even when no advance slice is required. Recording extends beyond
  the old end; pausing keeps it armed and separates Undo segments.
- `.krtas` stores shared input blocks, origin/configuration, branches, markers and
  cursor. It streams through a SHA-256 integrity check and validates size/count
  bounds before allocation. No intermediate states/screenshots or Undo stack are
  written. KRM export uses the current branch and allows explicit replacement.
- File jobs own immutable document snapshots and use one lazy worker. Manual
  save/export uses atomic replacement without `.bak`; changed-only autosaves at
  most every 120 seconds retain one previous backup. Saving does not pause live
  recording. Frozen roots are counted when applying document memory limits.
- Input/Undo/branches: 96 MiB retained, active input 64 MiB, 256 Undo groups.
  Cache: 64 MiB, 4,096 entries; clipboard: 8 MiB; origin: 32 MiB. Temporary codec,
  import/export and core buffers are additional and bounded separately. Ordinary
  rewind does not run alongside the editor, and closing releases its history.
- Existing battery-memory guards and version-warning policy are reused. Netplay,
  Hardcore and video capture/export are excluded. Internal replay suppresses
  tracing/coverage/access hooks, achievements and Lua per-frame callbacks.
- Lua can inspect/draw but cannot mutate memory/input/transport. Declared data
  restores at exact retained checkpoints containing it; otherwise declaration
  defaults apply. Load-state callbacks can rebuild from current memory. Lua cache
  is not serialized into the project. CPU inspectors remain read-only; instruction
  stepping/continuing is synchronized with TAS transport. Merely fetching table
  rows does not resume a suspended instruction.

## Checks and fixes

All core fixtures are generated original ROMs. Game images and BIOS files are
read in place, with temporary data folders; none are added to the repository.

- Document tests: 600 random differential edits, 200 grouped edits/one Undo,
  splice/marker/branch Undo, project round-trip, immutable export after closing,
  overwritten KRM, rejected corrupt hash without damaging the live document,
  rejected wrong-game import releasing the inactive document,
  low-memory rejection with frozen roots, and one billion compressed frames.
- Real-core integration: NTSC/PAL and generated interlace replay, state/pixel/next
  PCM comparisons, cache invalidation/cancellation, Undo replay, two-player
  recording with the unselected player's future preserved, extension past the
  previous end, pause/resume, autosaving during recording and its previous backup.
- Pico fixture: pages, pen coordinates, mouse deltas/buttons, keyboard/voice and
  accessory fields; invalid ranges rejected; seek matches linear machine state.
  UI tests verify canonical button mappings for MD3/MD6, SMS/SG/GG, three gun
  kinds, mouse, paddle and Sports Pad, plus independent multitap player groups.
  This is not a new commercial-game playthrough for every peripheral.
- Real `EmulationSession` thread/queue: New → seek → marker/branch → background
  save → edit → branch restore → close/reopen → play → backward/forward hotkeys.
  Read-only Lua policy, no Lua frame callbacks during seek, exact checkpoint data
  restore, immediate frame-zero display and no unchanged/inactive publications.
- Debugger integration: instruction step from paused TAS, table refresh while
  suspended, read-only memory view, Continue and detach. Existing debugger session
  test also passes on baseline and current code. Its old stop-recording assertion
  was updated to wait for the already-existing asynchronous save and distinguish
  the committed frame from the overlay-removal redraw; native execution was not
  changed to satisfy that assertion.
- EN/RU offscreen UI: bounded table at one billion frames, device column mapping,
  100 status updates without request flooding, close-only auxiliary window flags,
  and reviewed screenshots. User-visible TAS strings exist in both catalogs.
- Existing movie and rewind tests cover ordinary recording/playback, slots,
  temporary saves, battery guards and multitap input alongside the new path.

Phase 2's six-game seek checks also passed: Sonic (MD NTSC), Aladdin (SMS PAL),
Doom (32X NTSC), Darxide (32X PAL), The Terminator (CD NTSC), Night Trap disc 1
(CD+32X NTSC). These are 1,200-frame startup sequences, not full playthroughs.
See the [Phase 2 report](tas-editor-phase2-verification.md).

## Performance

Same Linux core and machine, preceding `EmulationSession` at `33a5d0d` versus
current implementation with the editor closed. Two 3-second samples per mode,
reversed AB/BA order; rates use paired frame-counter/steady-clock timestamps,
not GUI notification latency. Rewind was disabled. Startup scenes, no input.
Numbers are emulated frames/second, not percentages or GPU refresh rates.

| Game / mode | Before | After |
| --- | ---: | ---: |
| Sonic NTSC / normal | 59.912 | 59.921 |
| Sonic NTSC / 32× | 1911.433 | 1910.762 |
| Sonic NTSC / unlimited | 3011.670 | 2988.667 |
| Aladdin PAL / normal | 49.697 | 49.700 |
| Aladdin PAL / 32× | 1589.403 | 1588.332 |
| Aladdin PAL / unlimited | 5135.115 | 5112.742 |
| Doom 32X NTSC / normal | 59.932 | 59.922 |
| Doom 32X NTSC / 32× | 618.457 | 618.928 |
| Doom 32X NTSC / unlimited | 618.965 | 617.762 |

Normal pacing remained stable; accelerated differences are under 1% in these
samples. This is a bounded smoke comparison, not a claim of literally zero cost.
Inactive TAS has no state capture, history growth, file writes or GUI polling.

Document check: 200 edits in a 200,000-run input took approximately 8 ms; retained
input/history rose from 17.8 to 29.9 MB. A billion identical frames occupied about
23 KB. Offscreen UI batches of 100 status/device updates took about 0.4 seconds.

With active seeking, Sonic's 1,200-frame linear reference took 694 ms and an empty-
cache seek took 478 ms; Darxide took 8.72/8.50 seconds. Peak compressed caches in
these short sequences were about 526/478 KiB. Worst observed worker slices were
10.8/57.8 ms respectively: native frames/snapshot compression are indivisible,
so the 8 ms slice target is not a hard deadline. The GUI remains on its own thread.

## Build and scope

Linux Release and targeted automated tests passed. Windows Release was packaged
into `testbuild`; deployed executable/core/translations/guides match staging by
SHA-256. Both Linux runtime core copies were refreshed from the verified native
build. Native Windows UI interaction remains for the user to check, without
automated desktop control. No GitHub release requested.

Disc/side changes and mid-recording hardware changes remain unsupported events.
No collaborative TAS editing or compatibility with foreign TAS project formats
is claimed. Cache eviction may make distant seeks slower; it never deletes input.


## UI refinement after FCEUX / TAStudio comparison (2026-12-03)

- Piano-roll button cells keep the existing check-state input contract, but render
  blank when released and labelled green when pressed. Header player/button labels
  use two lines; numeric coordinates remain editable. A mouse drag still emits a
  single grouped operation over the painted range.
- Current-frame turquoise borders remain visible inside system-colored selections.
  Amber marks input not executed for the current revision. One 64-bit high-water
  boundary in the existing TAS scheduler tracks this, independently of cache
  eviction. Edits invalidate the suffix; backwards seeks retain the prefix. No
  per-frame flags, screenshots, additional disk I/O, or normal-play tracking.
- A persistent label distinguishes playback, pause, calculation, recording, and
  recording while paused. The collapsible/resizable right panel lists markers and
  branches. Lists rebuild only when their displayed contents change, preserving
  selection and scroll; ordinary frame updates and input edits do not rebuild them.
- Offscreen UI checks passed in Russian, English, and a dark Fusion palette:
  virtual billion-frame document, device columns, independent player selection,
  paused recording label, marker/branch selection, panel hide/show, drag grouping,
  and no row-request flood across 100 updates. Screenshots visually reviewed.
- Generated-ROM movie integration passed in NTSC, PAL and interlaced NTSC: exact
  state/image/continuation checks; calculated prefix advances, invalidates at the
  first changed input, survives backward seeking and cache eviction, and resets
  conservatively after skipped revisions. Emulation-session/Lua/debugger integration
  also passed, including absence of idle publications. Core emulation is unchanged.
- Linux Release and Windows Release builds; Windows UI is checked by the user.
