# TAS input editor: Phase 1 verification

Date: 2026-12-03. Phase 1 implements the editable input document only. Seeking,
state caching, the table window, projects and branches remain on the roadmap.

## Editing and resource limits

`TasInputEditor` reuses `MovieInput` and KRM metadata/initial states. Compressed
128-run blocks are shared by undo snapshots; edits preserve the untouched future.
Implemented splice, copy/paste, button painting, shifting selected button columns,
Undo/Redo and KRM export. Export creates a new recording identity and discards a
stale resume anchor. Revision/change boundaries are available for later cache
invalidation. Painting preserves analog input, reset flags and Pico events.

Default retained input/history budget is 96 MiB and 256 undo operations. Active
input also obeys MovieTape's 64 MiB limit. Initial state and metadata retain their
existing separate format limits. Old undo entries are evicted; an edit that cannot
retain its own undo is rejected atomically. Temporary edit/export buffers are
bounded by the input limits, but are not part of the retained-history counter.
There is no document instance, polling, file I/O or per-frame editor work in normal
playback. No per-frame images are stored.

`tas_input_tests` passes 600 deterministic randomized edits against an independent
flat input vector, including complete undo/redo, overlap, range/overflow rejection,
clipboard operations, no-ops, empty documents and memory-budget rejection.
A billion-frame constant run takes roughly 0.003–0.013 ms for the tested operation
sequence and retains 22,976 bytes. 200 edits in 200,000 distinct runs take about
22–26 ms total; retained memory grows from 17,754,912 to 29,886,112 bytes.
These are local measurements, not guaranteed timings on other machines.

`movie_tape_tests` passes. The real-core `movie_integration_tests` passes in NTSC
and PAL: a generated original 68000 ROM records 120 frames with a reset at frame
80, edits buttons, inserts seven frames, exports/reopens KRM, and compares each
frame's picture, audio and RAM with independently assembled reference input.
Undo restores original playback. Existing slot, rewind, resume, fork, battery
isolation and multiplayer-input checks also pass. No commercial ROM is included.

## Soft-reset reproducibility fix

The new PAL integration check originally diverged at frame 87 (reset at 80 plus
seven inserted frames). `gen_reset(0)` used process-global libc `rand()` to choose
CPU phase within the video frame; its state was not saved. Restoring the same
snapshot and replaying the same reset could therefore produce a different result.

Upstream [Genesis Plus GX](https://github.com/ekeeke/Genesis-Plus-GX/blob/master/core/genesis.c)
and [PicoDrive](https://github.com/notaz/picodrive/blob/master/pico/pico.c) intentionally
vary reset phase. GPX mentions Bonkers, Eternal Champions and X-Men 2. This change
preserves variation instead of forcing all resets to the same phase. A private,
integer 24-bit generator is reset on power-on and serialized in reserved bytes
69–71 of the existing KRINP001 trailer. Existing device offsets, checksum coverage
and state sizes remain unchanged. Old states with zero-filled reserved bytes get
a defined seed. The generator runs only on reset, with no added frame/audio work
or disk writes. Hardware phase distribution was not measured on a real console.

Recording and network compatibility IDs gain `reset-phase-v1` because execution
across resets changes. Existing movie version mismatch remains advisory; old
recordings that relied on the unsaved libc sequence cannot be guaranteed to
replay identically. Ordinary native states remain readable.

`reset_replay_probe CORE BIOS_DIRECTORY ROM [PREVIOUS_CORE]` uses temporary save
storage. After 180 frames it captures a state, performs three resets during a
60-frame sequence, and repeats four times after restoration while perturbing
external libc random calls. It compares all frame images, PCM and final state.
All repetitions matched for:

| Game | System | Actual rate |
| --- | --- | --- |
| Sonic the Hedgehog (USA, Europe) | Mega Drive | 59.922743 Hz |
| Aladdin (Europe) | Master System | 49.701459 Hz |
| Doom (Japan, USA) | 32X | 59.922743 Hz |
| Darxide (Europe) | 32X | 49.701459 Hz |
| The Terminator (USA) | Sega CD | 59.922743 Hz |
| Night Trap (USA), Disc 1, RE-1 | CD+32X | 59.922743 Hz |

Sonic and Aladdin also load snapshots from the preceding core before the repeat
check. `controller_devices_tests` passes native restore and Sports Pad, J-Cart,
mouse, paddle and disconnected-slot routing. These checks do not claim exhaustive
coverage of all platforms, games or network transports.

## Performance and build

Before/after core probes run the same 3,600-frame startup/play sequences twice:
Sonic NTSC and Aladdin SMS PAL. Final image and full PCM hashes are identical
between builds. Sonic elapsed times were 2,396/1,918 ms before and 2,063/1,993 ms
after; Aladdin 985/1,011 ms before and 999/1,042 ms after. Build activity overlapped
part of this run, so these measurements cannot establish a small speed change;
the code change adds no work to ordinary frame execution. No speedup is claimed.

Linux core/integration tests and Windows Release cross-build succeeded. Windows
interactive verification is left to the user. Local detailed logs and hashes are
under ignored `build/tas-reset/`; user ROMs, BIOS files and saves are not committed.
