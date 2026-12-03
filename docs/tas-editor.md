# TAS input editor

Open a game, then choose **File → Input → TAS Input Editor**.
The editor uses the loaded game and the existing input recording format.
It is unavailable in netplay, Hardcore, and during video capture/export.

## Start and edit

Use **Project → New** to start at power-on with a short blank timeline, or
**Import KRM** to edit an existing input recording. Import does not modify its file.
Hardware, region, refresh rate and initial battery memory follow the recording.

A row numbered N contains the input for advancing from boundary N to N+1.
The highlighted arrow shows the current boundary: row N has not run yet.
Double-click the frame number, use **Go**, or choose a marker to seek.
Seeking is silent and cancellable; continuing playback produces normal audio.
The usual forward/backward frame hotkeys and their held repeats also work.

- Click a button cell to toggle it; drag vertically to paint a hold. One drag is
  one Undo operation. Numeric coordinates/deltas use double-click editing.
- Use the player menu above the table to independently show or hide groups,
  including multitaps and supported peripherals. Record over affects the checked
  players only.
- The context menu provides copy/paste, frame insertion/deletion, repeat and
  button shifting. Copy/paste and frame insertion operate on complete rows.
  Shifting changes only selected button columns and preserves other input.
- **Select range** accepts frame bounds beyond the visible portion. Ctrl+A selects
  the complete timeline. Ctrl+Z/Ctrl+Y undo/redo; Ctrl+C/Ctrl+V copy/paste.
- Future input remains after edits. Use **Delete all after frame** to truncate it
  explicitly. A changed input can naturally produce a different later game outcome.

For bounded memory on all supported Qt versions, the table displays an 8,192-row
window. Previous section / Next section browse adjacent windows; Go reaches any frame.
This does not limit project length. Only a small visible range is sent to the GUI.

Pressed buttons are green labelled cells; released buttons are blank. The turquoise
outline marks the current frame even inside a selection. Selection uses the system
highlight color. Amber rows have not yet been calculated for the current input;
edits invalidate the affected suffix. Seeking backwards or evicting cached states
does not invalidate already calculated input. A reopened project starts without
calculated results and rebuilds them during replay.

## Record over an existing section

Seek to the starting boundary, select the players, then choose
**Record over**. Live input replaces those players only; the remaining players
and later input stay intact. Recording extends the timeline if it reaches its end.
Pause keeps recording armed; resume with Play. Stop recording, seek or edit to
leave this mode. Recorded segments are grouped for Undo. The bold mode label above
the table explicitly shows when recording is armed but paused.

Relative mouse/Sports Pad values are per-frame deltas; gun, pen and paddle values
are absolute coordinates. Pico page 255 means no page change. Reset, Pico page,
keyboard and voice events are edited as individual events, not painted holds.
Disc/side changes and mid-recording hardware changes are not editable events.

## Projects, markers and branches

A `.krtas` project stores input, the initial machine state, configuration, markers
and up to 32 named branches. Branches share unchanged input blocks. Switching a
branch restores its input, marker set and cursor; the switch can be undone.
Markers move with inserted/deleted frames and are included in Undo/Redo.

The right panel lists markers and branches. Select an entry and choose **Go** or
**Apply**, or double-click it. **Markers and branches** hides the panel to leave
more space for player columns; dragging the divider changes its width.

**Save project** saves the complete project. **Export KRM** exports the current
branch as an ordinary input recording. Ctrl+S/Ctrl+O open the project save/open
dialogs. Both file formats use background I/O and atomic replacement. Explicit
saves do not create backup files.

Changed projects autosave at most once every two minutes. A named project uses
`name.autosave.krtas` beside the project; an unnamed project uses the movie folder
and game filename. One `.bak` preserves the previous autosave. Reopen an autosave
with Open project. Autosaving does not stop recording and does not write every frame.

## Memory and other tools

Input/Undo/branches have a bounded 96 MiB retained budget (up to 256 Undo groups);
active input is capped at 64 MiB. The reconstructible state cache has a separate
64 MiB limit, the clipboard 8 MiB, and the initial state at most 32 MiB. Work buffers
and the core itself are additional. Exceeding an input budget reports an error;
saved branches are never silently discarded. No per-frame screenshots are stored.

The editor runs on the existing emulation worker. Ordinary battery saves are
protected during replay. Achievements, video capture and normal rewind history
are not recorded during editor seeking. Normal play with the editor closed does
not collect editor input or state history.

Lua viewing/drawing and inspectors may observe the selected frame; scripts cannot
change input, memory or transport in this mode. Internal replay does not execute
Lua frame callbacks or repeat script file writes. Declared Lua timeline data is
restored when an exact retained editor checkpoint has it; otherwise the existing
missing-data contract restores declaration defaults. Load-state callbacks can
rebuild a view from current memory. The project file does not store Lua caches.

A core version mismatch remains advisory. Identical replay still depends on
compatible core state decoding, the correct game, and the recorded configuration.
