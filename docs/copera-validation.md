# Copera integration and Pico FIFO startup — 2026-12-01

## Scope

Copera is a device variant of Pico in the shared Genesis Plus GX core. It does
not add a second CPU/backend, separate controller profile or separate UI.
Book, tablet, accessory input, Lua, video, rewind, recordings and lobby ownership
reuse Pico. YMZ263B PCM/ADPCM/timers and Nuked OPL3 supply the additional hardware.
Hardware identity follows verified cartridge payloads, excluding the 512-byte
header; original headerless and known header-rewritten releases select Copera.
Renaming a file does not select different hardware.

Sources: the user's SegaPicoEmu adapter, pinned BlastEm YMZ263B and Nuked OPL3,
Yamaha documentation and Michael Pavone's hardware notes. The older PicoDrive
fork's fake IRQ-ready implementation was inspected but is not used. Provenance,
licenses and remaining chip-level uncertainties are in
[the adapter README](../src/pico/copera/README.md).

## Finite game coverage

Each row was run for 6000 frames, with page 1 selected at frame 2400 and a pen
contact at frames 3000–3019. Titles are Japanese NTSC, 59.922743 Hz. All passed
non-silent output, safe register inspection, exact state/PCM restoration,
muted/skipped presentation, and a 120-frame recording containing a rewind and
changed page inputs. This is not a full playthrough or an accuracy comparison
against a physical Copera.

| Cartridge tested | Observed screen / result |
| --- | --- |
| Copera no Chikyuu Daisuki | Monkey/dolphin activity; pass |
| Copera no Kono Oto Naani | Kitchen scene with interactive objects; pass |
| Copera no Time Machine | Spacecraft/characters; pass |
| Do Re Mi Fa Densetsu | Character/drawing activity; pass |
| Melody Land (header-fixed copy) | Town scene; pass |
| Mike to Asobou Tobidase Milky Way | Microphone character selection; pass |
| Otto Katachitchi (header-fixed copy) | Title, then drawing canvas with pencil; pass |
| Outa no Canvas | Drawing canvas and toolbar; pass |

The local inventory has 12 Copera files representing these eight payloads.
Alternate header copies are recognized by the same payload identity; they were
not separately played through. The per-ROM run ledger is retained locally in
`build/copera/games.json`, with frame captures and individual logs.

Milky Way initially differed by 32 bytes of VDP presentation object cache when
all comparison frames were skipped. CPU/device state and PCM did not differ.
Comparing at a rendered boundary gives exact complete-state equality; the test
now renders its final frame. No game-specific emulation change was made.

## Original fixtures and session checks

- `CoperaFixture.h`: original generated 68000 cartridge exercises hardware ID,
  both OPL register banks and YMZ timer IRQ2. No game bytes are committed.
- `copera_host_tests`: state/PCM replay, safe inspection and presentation skipping.
- `pico_netplay_tests` with Chikyuu Daisuki: two real processes through a lobby,
  spectator join, pen/page owner transfer, save/load, rewind and resume; pass.
- Ordinary Pico fixture: inputs, IRQ3, HINT routing, accessory states, Lua,
  movie/replay and teardown into Mega Drive; pass.
- Standalone ASan/UBSan chip check: repeated allocation/free, native-audio
  chunk invariance, save/replay and rejected-state atomicity; pass.

Copera state has no serialized pointers. OPL connections use logical indices
and are rebuilt on load. The chip context is 21,480 bytes and exists only while
a Copera cartridge is loaded. The portable chip block is 8192 bytes plus 16 bytes
for output levels and the OPL bus latch. There is no additional host PCM/input
queue or per-frame file I/O. Output feeds the existing resampler and audio thread.

## Hello Kitty: initial empty-FIFO interrupt

ROM: `Unou Kaihatsu Series 3 - Hello Kitty no Machi e Odekake (Japan).md`.
The 68000 debugger traced the telephone scene. At frame 633 the driver writes
`$8000`, then `$4F40` to `$800012`, enabling IRQ3 with an empty ADPCM FIFO.
Previously the core only requested refill after consuming a byte. The game
waited for the first interrupt and never supplied a byte, so telephone/voice
playback could not start.

Enabling the interrupt now requests refill when the FIFO is already below its
threshold. Existing consumption-driven refill and interrupt masking remain.
After the fix the driver's handler at `$003900` writes the ADPCM stream to
`$800010` immediately; 3000 sound-port writes are observed by frame 770 instead
of zero FIFO writes in 7200 frames. No ROM-name/hash/address exception is used.
The new original empty-FIFO fixture fails on the previous core and passes on
the fixed core, including reset, masked IRQ and audible output without a storm.
The real game ran 7200 frames through the telephone scene and passed exact
state/PCM restoration. Pico recording/network compatibility becomes
`pico-devices-v2`; state layout is unchanged. Version mismatches remain advisory
for recording playback, as before.

## Performance and delivery

The same 3600-frame inputs after 180 warm-up frames were compared before/after.
Normal mode renders all frames; accelerated mode renders 1 in 32 and discards
host audio delivery while still advancing the sound hardware. The numbers are
uncapped headless throughput on the development WSL host, not a GPU benchmark.

| Scene | Region / refresh | Normal frames/s before → after | Accelerated before → after |
| --- | --- | ---: | ---: |
| Sonic the Hedgehog | NTSC / 59.922743 | 1781 → 1746 | 2755 → 2780 |
| Rocket Knight Adventures | PAL / 49.701459 | 1669 → 1779 | 2497 → 2515 |
| Tails and the Music Maker (USA), median of 3 paired runs | NTSC / 59.922743 | 2951 → 2923 | 5423 → 5677 |

For both Mega Drive scenes, image/audio/state hashes match the preceding core
within each presentation mode. No material slowdown was identified in these
measurements. The ordinary Pico Tails USA comparison and its final paired timing
samples are in `build/copera/tails-paired.json`; image/audio/state hashes match.
Peak RSS in the three original comparisons is about 37–38 MiB, with under
0.5 MiB variation. Copera's 6000-frame runs took roughly 5.5–7.8 seconds before
final validation, depending on game and machine load.

Windows and Linux Release builds compile. The Windows test package contains
both core DLLs, the new notices and current Pico documentation. Windows UI
interaction is left to the user's manual check, without desktop input takeover.

## Remaining limits

- YM7128B delay/effects are not emulated: audio is dry.
- Chip crystal frequencies, analog gain/filtering, ADPCM predictor details and
  OPL IRQ board wiring still need a physical-hardware reference.
- Microphone activity is deterministic synthetic input; no live capture or host
  MIDI connection is provided.
- This check does not establish every page, microphone task or peripheral in
  every game as fully verified. Existing book artwork stays outside Git.

## Follow-up: switching from Mega Drive to Pico/Copera

Reproduced with `corrupted-0.3.0-alpha.md` followed by
`Do Re Mi Fa Densetsu (Japan) (Copera).md`, with both MAME and Nuked YM2612.
The Pico path installed a non-null dummy YM update callback. It wrote no samples,
but the common sound mixer treated it as an enabled FM source and repeatedly
mixed old YM2612 samples left in the buffer by the preceding Mega Drive game.
This affected ordinary Pico as well as Copera; there is no ROM-specific cause.

For Pico, both initialization and function-pointer refresh now leave the YM
update callback null. The absent FM source is neither advanced nor mixed. PSG,
Pico ADPCM and Copera chips keep their normal paths. No extra buffer clearing,
per-frame copying, allocations or game exceptions were added.

`pico_audio_switch_tests` covers an original MD tone fixture → Pico/Copera and
accepts the user's actual two files. After 1320 source-game frames, all 600
captured destination frames are byte-identical to a direct cold launch, with
both YM2612 backends. The old core fails the same regression. Pico and Copera
state/audio replay tests also pass. The original FM test ROM is now shared with
`debug_fm_tests` in `MdFmFixture.h`, not duplicated. Copera fixture comparisons use
a power cycle; a soft reset intentionally has a variable 68000 start phase.

A 3600-frame comparison against the preceding core keeps image/audio/state hashes
identical for Sonic USA/Europe (NTSC 59.922743 Hz) and Rocket Knight Europe
(PAL 49.701459 Hz), in normal and 1-in-32 presentation modes. Throughput changes
are within roughly 3% in this run (Sonic normal 1865→1814, fast 2791→2805;
Rocket normal 1805→1783, fast 2579→2539 frames/s). Logs remain under ignored
`build/pico-audio-switch`. Windows testbuild EXE/core files were verified against
the staged package. No Windows UI input was synthesized.

The View menu's Pico entry is visible only with Pico/Copera loaded. It follows
Game time, with separators above/below, and disappears on closing or changing game.
