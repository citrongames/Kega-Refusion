# Paprium cartridge HLE provenance

## Source and license

The Paprium cartridge implementation is adapted from
[pav1388/Genesis-Plus-GX-PUNCHiUM](https://github.com/pav1388/Genesis-Plus-GX-PUNCHiUM)
at commit `3849f3d3432df1d6320574e73695dd379ecef2b3` (2025-08-29).
The principal source is `core/cart_hw/punchium.h`. The donor's
`core/cart_hw/md_cart.c`, `core/system.c`, and `core/vdp_ctrl.c`
show the cartridge, audio, and DMA integration points.

The donor source header identifies "Project Little Man" and says "edit by
pav13". Preserve that attribution in adapted source. The donor's
`LICENSE.txt` is copied without changes to [LICENSE](LICENSE). It says
that Genesis Plus GX code, unless explicitly stated otherwise, has
non-commercial redistribution terms, a complete-source requirement for
modified binary distributions, and notice requirements. The Paprium
source header does not state a separate license. This provenance record
does not grant any additional rights.

The core uses the WavPack decoder described in THIRD_PARTY.md to load
the sample bank from the user's ROM. No cartridge data is distributed.

## Behavioral references

These sources were consulted to compare cartridge behavior; their code
is not incorporated by this provenance record:

- [TheHpman MAME Paprium pull request #13939](https://github.com/mamedev/mame/pull/13939),
  head `6b8fd9a` (2025-09-02): independently modeled mailbox commands,
  decompression, save transfer, sprite handling, and memory windows.
  The submitted implementation describes itself as incomplete.
- [thekoalakoa/paprium-pocket](https://github.com/thekoalakoa/paprium-pocket),
  commit `f12f62a225307734d8eb1cda92c5a1d73105d080` (2026-10-27):
  hardware-tested observations about cartridge RAM byte writes,
  sprite-table termination, cache behavior, and music cues. That FPGA
  project is GPL-3.0-or-later; its HDL and firmware are not part of this
  software integration.
- [paprium-pocket v0.3.0](https://github.com/thekoalakoa/paprium-pocket/tree/v0.3.0/firmware)
  and [paprium-pc](https://github.com/thekoalakoa/paprium-pc) were used as
  references for port semantics, timing, instrument levels, memory windows
  and the WMMM tracker format. The queue, cache and mixer here are local
  implementations for the GPX scheduler and the existing Mega Drive chips.

## Scope

This is experimental high-level emulation of the Paprium cartridge's
observable behavior. The cartridge MCU firmware is unavailable, so
boot-time patches, graphics operations, DMA timing, and audio behavior
remain approximations. This is not a cycle-accurate model of the
DATENMEISTER hardware.

The cartridge reads WMMM patterns, instrument programs and PCM samples
from the ROM. It sends FM and PSG commands to the game's Z80 driver,
updates the Boom Box meters, and mixes 48 kHz music samples with a 24 kHz
effects bus. The in-game DAC setting selects either cartridge stereo or
mono sample packets for the Z80 and YM2612. No external soundtrack is
needed. The [SFX measurements](https://github.com/thekoalakoa/paprium-pocket/blob/v0.3.0/docs/SFX_BANK_MEASURED.md)
and [song driver notes](https://github.com/thekoalakoa/paprium-pocket/blob/v0.3.0/firmware/core/song/README.md)
informed the timing and decoding model. Packet scheduling and analogue
levels and filtering are estimates.

The v3 audio state reuses the space reserved for effects and echo in
older snapshots. It includes the current mix block, pending commands,
voice cursors, filters and stereo delay lines. The decoded bank belongs
to the loaded ROM and is excluded from snapshots. Loading a v2 snapshot
keeps the song position but clears effects and echo history. Older v1
snapshots lack a tracker cursor and cannot resume the exact position
of the old external soundtrack.

CPU MATE uses GPX's existing Mega CD Mode 1 hardware when a regional user
BIOS is present. The ROM uploads its own sub-68000 program and tables into
emulated CD RAM; no replacement AI or firmware is bundled. The existing
scheduler and shared communication registers execute that program. Without
a BIOS the standalone cartridge path is retained. Combined CD/cartridge
states reserve space for the cartridge HLE in addition to GPX's CD state;
ordinary games retain their existing state size and identity.

Paprium's HLE reset explicitly resets PSG/FM and clears audio resamplers,
preventing a minigame PSG tone from surviving into the main game.

## DATENMEISTER timing and graphics

Both ports use the same cartridge command queue. The 24-bit timer, boot
polls, decoder deadlines and watchdog use emulated Mega Drive clocks.
The CPU unpack cost is estimated from the [timing census](https://github.com/thekoalakoa/paprium-pocket/blob/v0.3.0/firmware/docs/CENSUS.md).
A hardware unpack can acknowledge immediately. A song load uses the
unpacked module length. These are command-level estimates. The PAL boot
window has not been measured independently on a physical cartridge.

The [sprite engine notes](https://github.com/thekoalakoa/paprium-pocket/blob/v0.3.0/firmware/core/sprite/README.md)
and [scaler notes](https://github.com/thekoalakoa/paprium-pocket/blob/v0.3.0/firmware/core/zoom/README.md)
informed the tile replacement order, animation holds, sprite links and
packed zoom samples. The Mega Drive VDP still consumes the DMA descriptors.
Snapshot v4 uses the cartridge's existing reservation for timer state,
slot eligibility, queued work and drawing flags. The core converts v3
scaler data on load. A v3 snapshot cannot recover elapsed timer phase
that the previous core never recorded.

Run `python3 -B tests/paprium_tests.py build/linux/core/genesis_plus_gx_libretro.so`
to exercise both command ports with an original 68000 fixture. It checks
time measurements, busy and reset transitions, save and restore, cache
pressure, sprite overflow and packed zoom without a commercial ROM.

### Local checks against the preceding core

With a local copy of Paprium, a 10,500-frame input run and a 180-frame
save replay covered the minigame, reset and first fights. Separate scene
tests selected stages in work RAM and adjusted health in the test
process. They covered Aquaworld through completion, The Vault including
the rooftop fight from a v3 core snapshot, Sanophix Labs and The Solarium.
In The Solarium the game submitted 81 sprites. Restoring a snapshot from
20 frames before that event reproduced 200 frames of video and audio.
This was a focused check of the cartridge paths, not a full playthrough.
No stage or health changes are part of the emulator.

Video and audio matched the preceding core (54aa25f) for 1,500 frames
per game in OutRunners (Japan, 59.92 Hz, car select), Sonic the Hedgehog
(USA/Europe, 59.92 Hz, Green Hill) and Mega Bomberman (Europe, 49.70 Hz,
title screen).

## Cartridge saves and audio scheduling (v5)

The core exposes an 8 KiB EEPROM through the normal battery interface,
including in Mode 1. The ROM supplies the slot directory. Reads select the
highest valid sequence and return zeroes for a known slot with no valid
copy. Writes prefer the oldest valid record, or the first available record
when all are invalid. The two copies inside EEPROM are independent of
the frontend's previous-file backup.

The frontend recognizes the earlier 64 KiB Kega Refusion .srm layout.
Only the payload of each of the four RAM windows is imported. A native
8 KiB file never goes through the importer. The first regular battery
flush writes the converted image and retains the old file as .bak.
Playback and read-only netplay sessions do not force a migration write.
Keep a separate copy before reverting to a build that expects plain SRAM.
Quick states and input recordings are separate from the .srm format.

The [EEPROM behavior](https://github.com/thekoalakoa/paprium-pocket/blob/v0.3.0/firmware/interim/s1/bodies_s1.c#L588-L788)
and [equivalence cases](https://github.com/thekoalakoa/paprium-pocket/blob/v0.3.0/firmware/tests/equiv/eeplock.py)
were used as references. The device models the commands, not physical I2C
transactions, write wear or electrical failures.

Command 84 suspends and resumes the pending job. DB06 clears the decoder
ready flag. For an accepted 8C request the previous sequencer stops at
submission and the new song starts at job completion. A null track leaves
playback alone. A frame request before engine initialization flushes the
packet without advancing the sequencer. See the [dispatcher](https://github.com/thekoalakoa/paprium-pocket/blob/v0.3.0/firmware/core/dispatch/disp.c)
and [song commands](https://github.com/thekoalakoa/paprium-pocket/blob/v0.3.0/firmware/core/song/song_posts.c).
Synchronous tick execution does not model an MCU overrun. No guessed
overrun threshold or analogue gain adjustment was introduced.

The v5 regression run against fe7a4ec repeated the three 1,500-frame
Mega Drive comparisons above with matching video and audio. The local
legacy saves and their converted counterparts also matched through 6,200
frames per distinct save. Linux and the packaged Windows DLL produced
identical video and audio hashes for the 10,500-frame standalone run,
the 180-frame replay and the 6,200-frame loaded game.
