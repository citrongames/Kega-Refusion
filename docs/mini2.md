# Mega Drive Mini 2 cartridge profiles

Open a supported linear dump directly. The file extension does not select a
profile. The eight images below use ordinary Mega Drive hardware after the
loader restores the standalone instruction words in its private ROM buffer.
There is no M2 host runtime, per-instruction interception or new mapper.
The two Space Harrier games use the separate MDP hardware extension
described below.

| Cartridge | Dump CRC32 | Standalone CRC32 |
|---|---|---|
| Sanrin San-chan / Spatter | 3D73DA79 | 84081204 |
| Fantasy Zone | 85DFA054 | DA31F3AC |
| Futari de Puyo Puyo Sun (Japan) | E44B0B4B | DFECFDAC |
| Super Locomotive | C3744EB6 | C2840B00 |
| VS Puyo Puyo Sun (USA, Europe) | 2404CABC | 8E0AFEEC |
| Devi & Pii | 2CE03C76 | 86DD914C |
| Star Mobile (Japan) | E471925E | E4D0D259 |
| Star Mobile (USA, Europe) | 39E7255E | 39466559 |

These CRCs refer to linear images with their original header checksum.
The loader checks size, source words and full CRC before changing any byte.
If the frontend repaired the source checksum, the loader validates against
the original header and updates the repaired sum for the restored words.
Other user modifications to the dump prevent a match. Standalone editions
already contain the restored words and bypass this step. The frontend keeps
the original content identity for saves, recordings and netplay. Use the same
source revision on both peers.

## Standard Mega Drive profiles and checks

Word locations and values were compared between local dumps and standalone
images using [the community Mini 2 differences](https://github.com/mjBrickman/MD_Mini_2_Exclusive_Games_Patch_Files).
The standalone Fantasy Zone matched a second local copy byte for byte.
Seven standalone images match the [No-Intro Mega Drive DAT](https://github.com/libretro/libretro-database/blob/master/metadat/no-intro/Sega%20-%20Mega%20Drive%20-%20Genesis.dat)
dated 2026-11-14 by SHA-1. The tested Devi & Pii revision differs from the
catalogued ED17976C. Its equivalence to that edition is unverified.
No ROM or external patch file is needed in the installation besides the
user's game.

Run the mini2_tests CTest target for synthetic checks of revision matching,
bounds, all-or-nothing restoration, repeat application and header repair.
For real-cartridge validation compare each dump on the new core with its
standalone image on the preceding core, replaying the same input. The first
6,000 NTSC frames matched in per-frame video and audio checksums for all
eight pairs. An additional two-controller run reached a match in both Puyo
Puyo Sun editions. Loading a state and replaying 120 frames reproduced both
outputs. These checks cover the sampled scenes, not full playthroughs.

## Space Harrier and Space Harrier II (MDP)

Open the original Japanese Mini 2 cartridge directly, including from ZIP
or 7z. Both appear under Mega Drive in the library. The extension `.smp`
means linear cartridge data. Do not interleave it like an SMD copier image.
The two revisions below use `SEGA PROTO MEGA ` in the header.

| Title | Original dump CRC32 | Bytes |
|---|---|---|
| Space Harrier | 9ECA7980 | 0x3E0000 |
| Space Harrier II | 4A700660 | 0x380000 |

M2's Naoki Horii [discussed the extended VDP design and prototype](https://www.4gamer.net/games/635/G063531/20220812124/).
These releases need more than the standard Mega Drive VDP. Only the matching
revisions activate the additional banks and ports. No TMSS BIOS, 32X or
Sega CD is needed. The core retains the existing CPU, sound, frame scheduler,
ordinary plane fetchers, tile cache, output filters and state machinery.

- 128 KiB work RAM and 128 KiB VRAM reuse their existing 64 KiB banks.
  The extension adds direct register windows, 128 palette entries, M2
  transfer rules, affine backgrounds and scaled sprites.
- Each cartridge profile restores 119 guest instruction sites using
  the [Mark V opcode research](https://github.com/Zorglub51/space-harrier-mdp-libretro/tree/main/markv-native)
  and [SH2 audit](https://github.com/Zorglub51/space-harrier-mdp-libretro/blob/main/docs/MDP_HOOK_AUDIT.md).
  The core uses the normal instruction fetch path. Mapped data reads on
  affected ROM pages return the original instruction words.
- The empty-object average is a **compatibility workaround**. Before the
  signed division, the private instruction view tests the signed count
  and branches to the existing restore sequence when it is zero.
  This affects only the two verified call sites ($17264A and $13D35C).
  The CPU's divide-by-zero exception remains intact. M2's exact behavior
  here is [unconfirmed](https://github.com/Zorglub51/space-harrier-mdp-libretro/blob/main/docs/SH2_NATIVE_REFERENCE.md).
  The separate empty-list paths at $17271E and $13D424 were not reached in
  the input and attract runs, and are unchanged.
- The published [M2 bus](https://github.com/Zorglub51/space-harrier-mdp-libretro/blob/main/docs/MDP_BUS.md),
  [transfer](https://github.com/Zorglub51/space-harrier-mdp-libretro/blob/main/docs/MDP_TRANSFERS.md)
  and [sprite measurements](https://github.com/Zorglub51/space-harrier-mdp-libretro/blob/main/docs/MDP_SPRITE_LIST.md)
  document behavior extracted from the original ARM code. The sprite
  renderer matched the output bytes in all 76 published sprite-list cases,
  including the final object's residual column budget and tile attribute
  carries. The measurements were used as external test data only.

For a local check, run `core_integration_tests CORE --mdp ROM` once for
each original cartridge. It opens a generated standard MD ROM before and
after MDP and checks video and audio replay for rewind, movie and network
snapshots. The optional test uses a temporary data directory.

In the initial comparison, both games reached stage 1. On 44 frozen video
states per game, the two renderers produced identical palette indices at
320×224 with sprite limits enabled. Independent interactive runs diverge
in timing and object positions. This does not establish exact scheduling,
audio parity with M2 or full-game compatibility. The Windows and Linux
builds of Kega Refusion matched each other for 4,400 frames per cartridge.

### MDP bus timing

The MDP model lets the Z80 read the cartridge through its bank window
without stalling the 68000. It retains the Z80 wait, DMA interlock and
ordinary arbitration for writes and other mappings. This is a timing
inference from playback, not a measurement of M2's internal bus.

In the [Mini 2 recording of Space Harrier II](https://www.youtube.com/watch?v=_6R4IQnH7dQ&t=104s),
the stage 1 hangar opens from 16 to 320 pixels in 38 frame intervals.
Charging the standard MD handoff on roughly 1,030 ROM reads per frame
pushed the end of a 560-word CPU upload into the next frame. The opening
then took 55 intervals. The optional original-cartridge test above checks
all 20 positions at two-frame spacing. No VDP transfer rate was changed.

The MDP recording compatibility suffix changed from `mdp-v1` to `mdp-v2`.
Old MDP input recordings can diverge. The state layout is unchanged.

### Late stages and bosses

Both Japanese MDP dumps reached their endings and credits with sprite
limits enabled. An external test driver steered and fired, replenishing
reserve lives in RAM to keep the run going. It did not skip levels or
change either cartridge. The Windows and Linux cores produced identical
RGB images at 609 shared checkpoints in Space Harrier and 665 in Space
Harrier II, including the final battles.

The reference runs below were recorded on a Japanese Mega Drive Mini 2.
Counts use the 60 fps videos and individual emulated frames. Each event
was aligned independently because the inputs, hits and camera motion differ.

| Event | Mini 2 recording | Kega Refusion |
|---|---:|---:|
| [Space Harrier, Haya-Oh name visible](https://www.youtube.com/watch?v=58osmgbMysE&t=1161s) | 211 frames | 212 frames |
| [Victory message after Haya-Oh](https://www.youtube.com/watch?v=58osmgbMysE&t=1220s) | 164 frames | 164 frames |
| [Space Harrier II, three close passes by Dark Harrier](https://www.youtube.com/watch?v=_6R4IQnH7dQ&t=1606s), relative to his name appearing | +96, +192, +288 | +94, +190, +286 |
| [Victory sky change to hangar](https://www.youtube.com/watch?v=_6R4IQnH7dQ&t=1631s) | 509 frames | 509 frames |

The close passes use the first matching large pose on alternate sides
of the screen. The spacing stayed at 96 frames. The small offset from the
name alone does not establish a timing fault.

The [stage 16 ship](https://www.youtube.com/watch?v=58osmgbMysE&t=1011s)
has intermittent horizontal gaps in its wings in both runs. Parts of the
[stage 7 masks](https://www.youtube.com/watch?v=_6R4IQnH7dQ&t=805s) in
Space Harrier II also alternate every two frames in both runs. Check these
effects in motion. A single screenshot can show incomplete sprites.
