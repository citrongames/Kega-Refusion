# Copera audio chips

Yamaha Copera is an internal variant of Pico in Kega Refusion. The 68000, VDP,
PSG, input, renderer, audio delivery and frontend are shared. This directory adds
YMZ263B and YMF262 devices, not another emulator backend.

The chip adapter and modified YMZ implementation come from SegaPicoEmu's
`core/adapters/copera`, under GPL-3.0-or-later (`COPYING`). Nuked OPL3 retains its
LGPL-2.1-or-later notice (`vendor/LICENSE`). The source manifests pin upstream
revisions and hashes. These terms do not relicense other core components.

## Kega Refusion integration

- Advance digital chips in console master ticks before register accesses and at
  scheduler boundaries. Muting or skipping video never suspends the chips.
- YMZ263B latched events feed IRQ2; reading status acknowledges them. OPL timers
  have working status flags; their console IRQ wiring is not established.
- `$BFF801/3/5/7` are YMZ ports; `$BFF824/34` select OPL address banks and `$BFF828`
  carries data. Unmapped accesses return FF. Debugger peeks never acknowledge IRQ.
- Output uses a direct callback into the existing stereo blip resampler. There is
  no second audio thread, host PCM queue, file I/O or allocation in the sample loop.
- One context is allocated for an active Copera cartridge and freed on unload or
  switching hardware. Ordinary Pico/MD sessions never advance these chips.
- `state.inc` stores scalar fields explicitly in little endian, plus logical OPL
  connection indices. Callbacks/pointers are rebuilt locally. Invalid states are
  checked before modifying the live context. State size is fixed at 8192 bytes,
  plus 16 bytes for the bus latch and last resampler levels in the Pico wrapper.
- The common Pico microphone-activity button supplies deterministic synthetic
  noise to the ADC. No operating-system microphone or MIDI device is opened.

The donor's host audio/input/MIDI queues and PicoDrive presentation resampling
are deliberately not part of this adapter. The internal YMZ MIDI FIFOs remain
emulated. Two YM7128B delay/effect chips are not modeled: output is dry audio.

## Sources, explicit changes and limits

- YMZ263B is derived from
  [libretro/blastem 2230addc4dd74dd094fd264987fd808abba32d0e](https://github.com/libretro/blastem/tree/2230addc4dd74dd094fd264987fd808abba32d0e).
 `vendor/ymz-source-manifest.json` preserves their SHA-256 hashes and
  the reference-document hashes/URLs.
- Nuked OPL3 is unmodified at
  [765ec962e473aeb767e4cba74ffdc8f588ffbfe8](https://github.com/nukeykt/Nuked-OPL3/tree/765ec962e473aeb767e4cba74ffdc8f588ffbfe8).
  `vendor/nuked-source-manifest.json` records exact hashes; `vendor/LICENSE`
  preserves LGPL-2.1-or-later. The pinned BlastEm YMF262 was a silence-producing
  skeleton with TODO timers/reset and an incorrect bank selector, so it is not
  used for synthesis.
- Yamaha's [YMZ263B datasheet](https://www.quarter-dev.info/archives/yamaha/YMZ263B.pdf)
  and the original AdLib Gold Developer Toolkit v1.01 hardware manual
  ([OCR mirror](https://raw.githubusercontent.com/slartibardfast/adlib_gold/master/doc/sdk.txt))
  establish the register map, sampling rates, timer divisors, two-byte 12-bit
  formats, volume endpoints, FIFO sizes, MIDI flags and IRQ masks.

Explicit changes to the derived YMZ source:

- Base-counter STBC reload updates timer3, preserving timer0.
- Both channel resets act on an asserted ADPRST bit, clearing that channel's
  FIFO, predictor and FIFO status immediately (Toolkit 7-42). Releasing reset
  no longer performs a delayed clear. Channels remain independent.
- Timer1 wraps at its documented four-bit width; Timer2 has live latched reads.
- Nibble-counted FIFO capacity distinguishes full/empty and safely preserves
  partial ADPCM bytes; guest register and empty MIDI FIFO reads are bounded.
- Both 12-bit PCM formats consume two bytes. Format1 is little-endian with a
  sign-extended high nibble; format2 puts its unused nibble between low4/high8.
  Format3 is reserved in PCM and is ignored for ADPCM as documented.
- SELT selects signed/offset PCM, volume endpoints are honored, and the ADPCM
  step multiplier is shifted by eight before clamping (missing upstream).
- Recording uses supplied samples (or explicit noise), not upstream zero TODO.
  ADPCM encoding selects the nearest output from the corresponding decoder.
- MIDI reset/RX/FIFO reads and overrun sources are implemented; IRQ masking
  uses the actual MIDI control register instead of an out-of-bounds base index.
- Host rendering and inaccurate next-interrupt prediction dependencies are
  removed. Native event stepping is bounded and uses 64-bit rational phases.

Initial chip oscillators are **provisional typical values**, YMZ263B 16934400 Hz
and YMF262 14318180 Hz, configurable through `set_clocks`. No measured Copera
board frequencies are claimed. BlastEm's console-master/3 choice is explicitly
a guess in its `genesis.c` lines3468-3474 and notes a separate crystal. YMZ's
32-clock timer tick and 384-clock base PCM sample cadence follow the documented
16934400 Hz / 44100 Hz relationship. UART timing retains upstream's nominal
170 timer-tick byte period.

Exact YMZ263B ADPCM predictor/ADC rounding is inferred from the related compatible
YMZ280B algorithm, not proven against silicon. Volume uses a provisional linear
interpolation between the documented 00/FF endpoints; the attenuation curve,
analog gain/filters and board stereo DAC-bus routing are not measured. Native
audio uses deterministic sample-and-hold conversion to 44100 Hz before the shared
GPX blip resampler. DMA handshakes,
channel interleave DMA and analog oversampling/filter circuitry are not modeled.
These limitations do not suspend timers, CPU FIFO transfers, ADC capture or IRQs.

## Verification

`tests/CoperaFixture.h` generates an original test cartridge. The
`copera_host_tests` target checks IRQ2, FM output, non-destructive inspection,
portable state/audio replay and skipped presentation. Real-ROM mode also checks
page/input recording and rewind. `pico_netplay_tests` accepts
`KEGA_PICO_TEST_ROM` for the two-process lobby check. No commercial ROM is stored
in this repository. See `docs/copera-validation.md` for the finite game coverage,
performance measurements and remaining hardware uncertainties.

The December 2026 four-part accuracy audit, source limitations, CPU-visible
reset regression test and observed CPU-vs-DMA transfers are recorded in
[the accuracy report](../../../docs/pico-copera-accuracy.md).
