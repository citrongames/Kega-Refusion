# Code audit — 2026-12-03

Focused review of the recent TAS editor and resource-sensitive frontend paths.
This is not a claim that every subsystem or game has been exhaustively audited.

## Confirmed defects and fixes

### Successful no-op TAS edits marked the project dirty

`TasController::command` treated a successful editor operation as an actual
change. Clearing neutral frames, removing a nonexistent marker, pasting an empty
clipboard or setting already-selected input could mark a saved project dirty,
schedule unnecessary seeking and later cause an unnecessary autosave.

The controller now checks the input revision before scheduling replay or marking
the project dirty. Real changes, undo/redo and branch switching retain their
existing behavior. No core timing or ordinary frame processing was changed.

A generated-ROM session regression reproduced the failure before the fix. It
checks neutral clear/button/shift operations, missing-marker removal and empty
paste after saving, then continues with real edits and project reload.

### Finished TAS saves kept stale memory-budget reservations

Frozen exports were tracked by weak references to input snapshots. Those snapshots
could remain alive in undo history long after a save finished. Repeated saves
accumulated duplicate references; memory-pressure accounting incorrectly treated
old undo entries as still reserved by background saves and could reject new edits.

Reservations now follow the lifetime of the frozen save itself. Active saves still
protect all referenced input and branches; completed saves no longer prevent
pruning undo history. This does not add disk writes or per-frame work.

A bounded-memory differential regression compares the same edits with and without
intervening completed saves. The old implementation rejected edits only in the
saved case. Existing in-flight-save budget tests cover the opposite requirement:
a genuinely running save must remain included in the memory limit.

## Additional source review

- TAS input blocks, project loading, seeking/checkpoint invalidation, asynchronous
  save completion and visible-row updates.
- Battery-save write coalescing and backup replacement; ROM archive read limits.
- Audio-output ownership, bounded PCM ingress and shutdown; asynchronous video
  recorder completion and bounded frame queue.
- Update archive path validation, editable-file preservation and rollback.
- Pico page/image worker ownership, stale-result checks and hidden-window timers.
- Lua storage request lifetimes, bounded queues and cancellation.

No additional defect was confirmed in these inspected paths. Inspection does not
replace hardware/backend-specific testing. Windows interaction is left to the
user; the Windows application was not launched or controlled during this audit.

## Test-build defect

The GGPO packet regression still multiplied the per-participant maximum by the
maximum participant count. Pico introduced larger individual inputs while keeping
a separate, bounded aggregate packet capacity. Production code already checks
`GAMEINPUT_MAX_TOTAL_BYTES`; the old test no longer compiled and its test payload
would have exceeded that capacity. The assertions and maximum-size fixture now
use the aggregate limit, retaining the packet-splitting and malformed-index checks.

The broader run also exposed six outdated test expectations, without requiring
runtime changes: four tests opened/re-read a recording before the asynchronous
save completed (the input-display fixture additionally counted preview frames as
recorded frames); the port-change test expected rewind to run while paused; the
OSD test compared both phases of the intentionally blinking recording dot as if
they were identical. These tests now wait for the public file-operation completion
flag, count actual movie frames, respect pause priority, and compare the persistent
OSD outside the blinking dot. Their functional assertions remain in place.

## Validation

- Linux Release full target build: passed after correcting the GGPO regression.
- Windows Release application build: passed.
- CTest: 65/71 passed in the initial run; all six remaining tests passed after
  correcting the obsolete test assumptions described above. All 71 registered
  tests are accounted for; successful tests were not needlessly rerun.
- Real-core coverage includes the generated-ROM TAS session, movie integration
  (NTSC/PAL and interlace), rewind, input display, controller ports, debugger and
  inspection, rollback, Firecore and SMS/controller-device fixtures.
- Frontend/library coverage includes audio queues/output, video recording, OSD,
  updater installation/rollback, archive/patch loading, battery policy, Lua panels,
  achievements and network packet/file handling.
- TAS memory regressions include an active frozen save and repeated completed
  saves under an 80 KiB test budget. The randomized editor/model comparison and
  grouped undo/redo tests also passed.
- Existing editor benchmark: a billion-frame held-input edit/undo/export retained
  23,024 bytes (about 0.006 ms); 200 local edits in a 200,000-run tape took about
  12.8 ms in the observed run. These are current-build measurements, not a claim
  of an emulator-wide speedup.
- No new periodic disk activity, background polling, or ordinary-game per-frame
  work was introduced. Core sources and native state formats are unchanged.
- Windows testbuild is deployed at the usual location; no release was published.
