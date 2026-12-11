# Pico / Copera accuracy audit — 2026-12-01

All four requested investigations were performed. This does **not** mean all
four hardware gaps have been implemented. Changes require evidence; unresolved
board wiring and analog behavior remain explicit limits, not invented defaults.
Baseline: `200f301`, saved core `build/pico-accuracy/before.so`.

## 1. Copera YM7128B effects

Yamaha's [YM7128B datasheet](https://www.dtech.lv/files_ym/ym7128.pdf), page 3,
defines serial address/data transfers and the A0 latch edges. The chip receives
analog audio and produces two delayed outputs. This is not a digital OPL bus.
[Pavone's Copera investigation](https://gendev.spritesmind.net/forum/viewtopic.php?t=3375)
identifies two groups at `$BFF840`: bits 0/1/2 and 4/5/6 are SCI/DIN/A0.
It explicitly leaves the chips' positions in the audio path unresolved.
His [board photographs](https://bsky.app/profile/retrodev.com/post/3lifbi2a3vc2p)
confirm the devices, but do not establish the entire analog routing or readable
clock values. Do not treat unseen PCB connections as known.

[YM7128B_emu](https://github.com/TexZK/YM7128B_emu) is a possible BSD-licensed
building block once routing is known. Its author explicitly describes numerical
and reconstruction assumptions; adding it would not by itself establish Copera
accuracy. The fetched BlastEm `genesis.c` still logs `$BFF840` without effects.

All eight observed games write this port (table below). Therefore dry output
is a real remaining limitation, not evidence that games never use the chips.
**No guessed reverb, extra buffers or unused chip implementation was added.**
To proceed: establish both AIN sources, output mixing, board clock/dividers and
external filtering, or obtain isolated hardware captures/test vectors.

## 2. Copera synthesis, clocks, levels and ADPCM

Reviewed Yamaha's [YMZ263B datasheet](https://www.quarter-dev.info/archives/yamaha/YMZ263B.pdf)
(pages 6–11), the original
[AdLib Gold Developer Toolkit v1.01](https://raw.githubusercontent.com/slartibardfast/adlib_gold/master/doc/sdk.txt)
(sections 7-41–7-47), the local YMZ implementation and Nuked OPL3 adapter.
The Toolkit documents the YMZ chip on another board; it is not a Copera schematic.

Confirmed digital behavior: two 128-byte FIFOs; PCM 44.1/22.05/11.025/7.35 kHz
and ADPCM 22.05/11.025/7.35/5.5125 kHz at the documented nominal crystal;
high-nibble-first ADPCM; both 12-bit PCM packing formats use two bytes;
independent channels and routing controls. Focused tests cover these rates and
PCM formats. Existing predictor arithmetic retains the YMZ280B-derived model;
no claim of independently verified YMZ263B silicon rounding is made.

**Fixed:** channel reset previously cleared FIFO/predictor/FIFO status only when
ADPRST was released. A CPU could still read pre-reset bytes while reset was
asserted. Reset now clears the addressed channel when ADPRST is written set,
as specified by the reset operation (Toolkit 7-42); the other channel survives.
This is a chip-register correction, not a cartridge exception. The synthetic
68000 fixture reproduces the stale byte on the preceding core and reads zero
on the corrected core. It does not claim cycle-level measurements of reset pins.

Unchanged uncertainties: actual Copera oscillators (current nominal YMZ
16.9344 MHz / OPL 14.31818 MHz), attenuation curve between volume endpoints,
analog gains/filters, OPL four-bus-to-stereo routing, ADC/ADPCM exact rounding.
The photographs and software do not resolve these. No arbitrary equalizer,
frequency change, or gain adjustment was made to resemble another emulator.

## 3. Copera interrupts and DMA

YMZ status/IRQ masks, timer widths and Timer2 read latch were checked against
Yamaha and the Toolkit. Mask bits suppress IRQ, not status flags. Tests verify
masked timer/FIFO events, unmasking a pending event, status acknowledgement,
Timer2 low-byte latch, and the real core's 68000 IRQ2 handler.

The existence of YMZ DRQ/DACK pins is not evidence of a DMA controller in Copera.
A debugger watchpoint audit covered **6,000 frames per unique game**, with page 1
at frame 2,400 and a pen press at frames 3,000–3,019, using the existing debugger.
No capture files or register tracing are enabled in the shipped core.

| Game (Japan) | CPU FIFO writes, ch1 / ch2 | DMA enable writes | YM7128 port writes |
| --- | ---: | ---: | ---: |
| Copera no Chikyuu Daisuki | 0 / 30473 | 0 | 14560 |
| Copera no Kono Oto Naani | 0 / 0 | 0 | 11200 |
| Copera no Time Machine | 10307 / 0 | 0 | 4480 |
| Do Re Mi Fa Densetsu | 55159 / 0 | 0 | 10080 |
| Melody Land (fix dump) | 39216 / 0 | 0 | 7840 |
| Mike to Asobou Tobidase Milky Way | 80893 / 0 | 0 | 4480 |
| Otto Katachitchi (fix dump) | 0 / 25013 | 0 | 16800 |
| Outa no Canvas | 0 / 1344 | 0 | 10080 |

Observed FIFO control values: `06`, `0C`, `14`, `16`; DMA enable bit 0 is clear.
This confirms CPU transfers **in those scenes**, not absence of DMA everywhere
in every game. Full playthroughs and live microphone recording were not tested.
No external DMA controller or unproven OPL-to-68000 interrupt wire was invented.
The already working YMZ IRQ2 path remains; unknown DMA wiring is a research limit.

## 4. Ordinary Pico decoder and filters

Compared the current decoder with PicoDrive `pico/pico/xpcm.c`, BlastEm
`pico_pcm.c`, MAME `upd7759.cpp` / `315-5641.cpp`, and Pavone's analysis of Sega's
driver. The current effective 320 kHz nibble clock follows PicoDrive's
1.28 MHz / 4 model. Block headers, nibble order, odd-block byte alignment and
state-step table were checked; the existing FIFO startup IRQ correction is kept.
These comparisons are not a silicon oracle: the implementations disagree on
repeat commands, silence timing, saturation and volume behavior.

The Q24 Butterworth coefficients calculate to **3 / 4.5 / 7.5 kHz at -3 dB**,
with DC gain within 0.004% of unity. They match PicoDrive's deliberate half-rate
cutoffs, not a coefficient-generation accident. Pavone reports Sega-driver labels
6 / 12 / 16 kHz; without the driver's original context or measured response it is
not justified to double/change cutoffs and call that accurate. Existing filter
response is retained and now labeled as an approximation in the source.

Still needed for hardware-accuracy claims: direct filter sweeps, gain steps,
saturation/terminator/repeat vectors and exact oscillator/silence timing.
No game-specific audio patches were added.

## State, memory and validation

Reset changes deterministic Copera execution, so its recording/network identifier
is deliberately `pico-copera-v2`. The portable state layout is unchanged; old
state readers remain available and a movie core-version mismatch is advisory.
Ordinary Pico's `pico-devices-v2` identifier is unchanged.

The reset helper runs only on a guest control write. It adds no sample-loop work,
allocation, background task, PCM queue or disk write. Chip context and serialized
state sizes are unchanged. Extra tracing exists only in the audit executable.

Validation completed:

- `copera_chip_tests`: AddressSanitizer + UndefinedBehaviorSanitizer pass. The
  preceding source fails the immediate-reset assertion; the corrected source
  passes both channel isolation and documented format/rate/IRQ checks.
- `copera_host_tests`: original 68000 reset ROM fails on the preceding core and
  passes on the new core; FIFO read after assertion is zero while the other
  channel retains `AB`. Normal fixture covers OPL/FM, IRQ2 and state replay.
- Actual Chikyuu Daisuki and Do Re Mi Fa Densetsu: 6,000 frames per version,
  page/pen input, 40-frame exact state/PCM replay, mute/skipped presentation,
  input recording with page edit and rewind. Captured final 120-frame PCM hashes
  match before/after. This is finite scene coverage, not complete playthroughs.
- `pico_host_tests`: existing ordinary Pico fixture passes (input, IRQ3/IRQ5,
  state, movie/rewind, Lua and canonical network encoding).
- `pico_audio_switch_tests`, MAME: MD → Copera and MD → ordinary Pico retain
  all 600 frames of audio identical to a fresh launch; stale FM does not return.
- `pico_netplay_tests`, Qt offscreen, actual Chikyuu Daisuki: two lobby processes,
  spectator/owner transfer, state load, rewind and resume pass.
- Linux app/core and Windows app/core build. Windows testbuild packaged and
  stripped source/destination executable and both core hashes verified. No Windows UI automation.

### Throughput and resources

Two paired runs in opposite order, same benchmark executable for both cores,
180 warm-up + 3,600 measured frames. Normal mode renders every frame and
produces audio; fast mode renders 1/32 frames and advances chips without audio
delivery. These are uncapped headless core throughput numbers, not on-screen FPS
or audio-device latency. No parallel compilation during measurement.

| Game / developer / region | Hz | Normal before → after | Fast before → after |
| --- | ---: | ---: | ---: |
| Sonic the Hedgehog / Sonic Team / NTSC | 59.922743 | 1912.5 → 1922.7 | 2869.4 → 2899.4 |
| Rocket Knight Adventures / Konami / Europe PAL | 49.701459 | 1808.6 → 1825.3 | 2530.3 → 2583.9 |
| Tails and the Music Maker / Novotrade / USA NTSC | 59.922743 | 3042.4 → 2986.5 | 5762.5 → 5766.6 |
| Do Re Mi Fa Densetsu / Japan NTSC Copera | 59.922743 | 1332.3 → 1349.8 | 1632.8 → 1623.6 |

Image, PCM and serialized-core hashes match before/after in each tested mode.
Differences in throughput are approximately -1.8% to +2.1%, not evidence of a
material performance change. Peak process RSS stays roughly 36.6–37.7 MiB;
Copera context/state sizes did not change. No recurring I/O or growing history
was introduced. Benchmark and audit logs are retained under ignored
`build/pico-accuracy/`; ROMs/scans and generated PCM are not committed.

The first benchmark helper was from before Copera integration and refused that
platform. Those four failed attempts are recorded in the raw log and excluded;
Copera numbers above use the helper relinked against the current host, identically
for both compared cores. No game/core result was inferred from the refused run.

### Audited Copera dump identities

| File | SHA-256 |
| --- | --- |
| Copera no Chikyuu Daisuki (Japan) (Copera).md | `4cca7cc24a79e985c081cbf5a7a939aab2c6cec6efe114a3e51f12af764ea4c7` |
| Copera no Kono Oto Naani (Japan) (Copera).md | `739e7395cf3e51a274ac05e0dec20c26b90b2d4f4e01b20f90368ef5a0c338a6` |
| Copera no Time Machine (Japan) (Copera).md | `3e44fb91768d1eb659f997d516aa0bb105b4693e0bdf563c673c90677fbb332f` |
| Do Re Mi Fa Densetsu (Japan) (Copera).md | `8b1c821b248092c0c9cd7851c4ba5a26689d00d7803fbdd17b1a37d88f085f9d` |
| Melody Land (Japan) (Copera) fix.md | `67f0b4def7046930e3fe40c38bbe08e356a4879f8a3a2b6fe5ef3e50f8bc54da` |
| Mike to Asobou Tobidase Milky Way (Japan) (Copera).md | `f92168acb5dc60d8fd00f9a7e17ad8e14246462b8c8d7be3312f9a7fc9a31863` |
| Otto Katachitchi (Japan) (Copera) fix.md | `67814840c739dda274794c4c04755306a06ed8bba80ecc6cbd56e747789c6f2f` |
| Outa no Canvas (Japan) (Copera).md | `7adaa8985207b3de745745c5644c240ee6c576ea99c2779d31a4ef8a813add3a` |

## Interrupted ordinary Pico speech — 2026-12-11

Baseline: `f5519f1`, original core retained in ignored
`build/pico-anpanman-audio/before.so`. Report: Anpanman Pico — Waku Waku Pan
Koujou (Japan, Rev 1), ROM SHA-256
`a3a0b12b97515af7e9b0162320d1d79914c19e52196001f5ccac214df0049e7a`.
The supplied input recording contains 6,490 frames at 59.922743 Hz.

**Fixed:** the ordinary Pico parser could restart from newly queued bytes while
`$800012` RESET (`$8000`) remained asserted. The game writes residual compressed
payload after stopping a voice; interpreting those bytes as fresh block headers
produced noise and large predictor excursions. The decoder now waits for reset
release. FIFO writes/prefill and the existing FIFO/BUSY readback remain available.
No title, ROM address or hash exception is used. Copera uses a separate chip path.

The first audible change is at 72.16 seconds of the supplied recording; earlier
PCM is byte identical. Before: 212 sampled frames had a nonzero predictor while
RESET was held; 59 frames exceeded magnitude 512, range -161..1445. After: zero
such reset frames, zero large excursions, range -161..183. These are per-frame
predictor observations, not a count of clipped host samples. The complete movie
also passes rewind at frame 4325 and exact remaining PCM/native-state replay.

At frames 4323 and 4388, recorded accessory-button presses coincide with the
CPU's reset writes. Those interruptions are explicitly requested by the game;
the correction removes erroneous playback after them, not the game's ability
to interrupt speech. This does not prove that every possible speech interruption
in the game is intentional.

### Quiet voices

The game selects `$6040`: volume bits 0..2 are zero (maximum modeled gain),
filter 1. Its introductory voice stream was extracted through existing debugger
write watchpoints and passed unchanged to PicoDrive's `xpcm.c` decoder. Both
use gain 32. With PSG muted, the active voice plus short margins measures RMS
788 / peak 3353 here versus RMS 866 / peak 3582 in that decoder (about -0.82 dB).
The implementations differ in filtering/resampling; this is a software comparison,
not a calibrated hardware recording. Our default PSG maximum is 4200 per channel
versus PicoDrive's 4608, so the digital mix does not indicate a disproportionately
loud PSG here. No arbitrary voice boost or filter change was introduced.
Actual analog balance still needs a hardware reference.

### Validation and cost

- Original generated 68000 ROM prefills 34 bytes under RESET, waits for input,
  then releases it. The preceding core fails FIFO preservation; the corrected
  core stays silent, reports the queued FIFO as busy, plays it on release, and
  reproduces PCM/state exactly after save/load while reset is held.
- `pico_host_tests`: input, peripheral protocols, interrupts, save/load, muted
  frames, input recording, rewind, Lua and canonical network input pass.
- Actual Tails and the Music Maker (USA) and Hello Kitty no Machi e Odekake
  (Japan): 6,000 frames each, page/pen input, 30-frame exact state/PCM replay.
- Linux and Windows app/core builds pass. Packaged Windows `pico_host_tests`
  passes against the installed core; stripped EXE and both core DLL hashes
  match their build outputs. User files in testbuild are retained.
- `copera_host_tests` passes. MD-to-Pico and MD-to-Copera switching passes for
  both MAME and Nuked; all 600 captured frames match a fresh launch.
- Normal/accelerated throughput compared with the same host and core settings,
  180 warm-up frames, opposite before/after order. Sonic, Rocket Knight and
  Copera: two pairs of 3,600 frames. Tails: three pairs of 12,000 frames after a
  noisy short run. Final image, PCM and serialized-core hashes match per mode.

| Game / developer / region | Hz | Normal before → after | Fast before → after |
| --- | ---: | ---: | ---: |
| Sonic / Sonic Team / NTSC | 59.922743 | 1919.8 → 1906.3 | 2792.7 → 2785.8 |
| Rocket Knight / Konami / Europe PAL | 49.701459 | 1835.3 → 1835.9 | 2555.9 → 2582.7 |
| Tails and the Music Maker / Novotrade / USA NTSC | 59.922743 | 2960.8 → 2970.6 | 5555.7 → 5532.9 |
| Do Re Mi Fa Densetsu / Japan NTSC Copera | 59.922743 | 1394.9 → 1409.6 | 1680.9 → 1678.6 |

These are uncapped headless throughput figures, not screen FPS. The paired means
vary by -0.7%..+1.1%; no material slowdown was established. The fix adds one reset
condition in the ordinary Pico decoder, no buffers, allocation, history or I/O.
State size/layout is unchanged. Ordinary Pico's deterministic compatibility ID
gets `-pcm-reset-v1`; other platforms retain their IDs. Older recordings remain
readable with the existing advisory version warning.

Logs, temporary harnesses and extracted PCM stay under ignored
`build/pico-anpanman-audio/`. No ROM, user recording or extracted game audio is
included in the repository or release package.

## Remaining Anpanman speech: nested refill — 2026-12-11

**Status: diagnosed in emulated execution, no hardware-correct general fix
established.** The user declined a per-ROM BPS workaround; do not silently add
one or change interrupt priority to accommodate this game. The earlier held
RESET correction remains in place. This investigation changes no runtime code.

Baseline: `525b9f3`. The second supplied recording,
`Anpanman Pico - Waku Waku Pan Koujou (Japan) (Rev 1)_2026-12-11_15-55-39-708.krm`,
contains 66,056 frames at 59.922743 Hz (18m22s). Reported positions are **7:51 and
11:00 minutes**, not seconds. Its SHA-256 is `f83602e12e0def8e263533a1e6dd2241b3b723ef9d90df6c2b21ab729522cd6a`.
The ROM identity is the same as the previous section.

### 7:51: compressed data is duplicated before decoding

The existing debugger's CPU write watchpoints show a refill interrupt at the
end of frame 28161. IRQ3 calls the routine at `$026C36`; its copy loop is
`$026C8A`, and the saved source pointer/remaining length are only committed
at `$026C90` / `$026C96`. VBlank IRQ6 interrupts this loop. The VBlank path
calls a RAM-resident DMA helper copied from `$027D4A`, which calls `$026C36`
again. This second invocation reads the old source pointer from `$FFC340`
and sends already-sent bytes to `$800010`. The original invocation resumes
and overwrites the inner call's pointer update. This is a guest driver
reentrancy collision under the currently modeled interrupt timing, not
lost samples in the host audio thread or an ADPCM arithmetic discrepancy.

| Voice start frame | ROM source | Expected bytes | Actual writes | First difference |
| ---: | --- | ---: | ---: | ---: |
| 28140 | `$059E34` | 4782 | 4798 | offset 1142, extra 16 bytes |
| 28359 | `$05C3CC` | 5356 | 5430 | offset 1142, further duplicated runs |

The first inserted run equals source bytes 1110..1125. Its insertion shifts
compressed block boundaries, causing sample payload to become headers and
producing invalid-looking predictor excursions/noise. The source stream itself
has consistent block framing.

A diagnostic-only in-memory IRQ3 wrapper raised its interrupt mask to 7 before
calling the original refill, then restored the interrupted SR via RTE. From the
same frame-28140 checkpoint, both streams become byte-identical to their ROM
sources (4782 and 5356 bytes). No ROM on disk was modified, no BPS was created,
and no wrapper is included in the emulator. This demonstrates the collision's
causal role; it does not establish that hardware has the same collision or that
blocking VBlank is an acceptable emulation change.

The entire original movie yields 197 completed stream submissions, four with
bytes differing from the corresponding ROM source. A cold diagnostic-wrapper
run completes all 66,056 frames and yields 177 completed submissions, none
corrupted. These full runs diverge in gameplay once speech completion timing
changes; they are not an exact scene-for-scene A/B comparison after that point.
The controlled checkpoint comparison above is the direct evidence.

### 11:00: explicit stop, followed by an intact voice

At frame 39533 the game selects voice 49 (`$04E062`, 2822 bytes). Its block data
represents approximately 1.0431 seconds at the currently modeled 320 kHz chip
clock, including trailing silence. At frame 39563, about half a second later,
the CPU calls the sound routine with D0=0 and writes RESET `$8000` to `$800012`.
This coincides with the recorded accessory button press. Further explicit stop
calls occur at 39571 and 39581. This is a real premature end of that voice in
our run, not merely a short sample in the ROM. The stop is issued by game code;
this alone does not establish that all game-state timing matches hardware.

At 39582 the game selects voice 68 (`$05C3CC`). All 5356 bytes reach the FIFO
in source order, with no reset during that submission; the final interrupt
refill disables IRQ at 39688. Its encoded duration is approximately 1.812125
seconds. The earlier 7:51 instance of this same sample was corrupted; this
11-minute instance is not. Do not conflate the interrupted reaction, PSG hit
sound and subsequent voice into a single decoder failure.

### Core checks and reference limits

- Scheduling CPU execution up to predicted ADPCM refill deadlines instead of
  just scanline boundaries did **not** prevent the reentrant call. It moved the
  first insertion and produced 4846 bytes for the first 4782-byte voice. This
  experimental scheduler patch was archived under ignored build output and
  removed from the runtime source and dependency checkout.
- Clearing a pending ADPCM IRQ when writes refill the FIFO above the current
  16-byte threshold did **not** affect either observed corrupted stream.
  This diagnostic change was also reverted; it is not a verified fix.
- The PicoDrive-based neighboring emulator was run from a separate scratch
  harness using the recording's canonical Pico inputs. The first target voice
  starts at 28140 and submits exactly 4782 source bytes, finishing refill at
  28234. Its PCM refill scheduling is batched every eight scanlines; the absence
  of this collision is not proof of hardware behavior. Later scenes diverge,
  so its 11-minute position is not claimed as a matching comparison.
- Source review finds different FIFO interrupt models in PicoDrive, BlastEm
  and MAME. Their implementations are comparison material, not hardware
  ground truth. The published documentation does not resolve the FIFO IRQ
  threshold/control-bit semantics needed to decide the correct collision timing.
  In particular, do not invent a meaning for control bit 13 (`$6040` here).
- A recorded hardware playthrough of this exact scene was not located. That
  is not proof none exists. A useful next hardware experiment would measure
  FIFO/IRQ behavior for `$6040`, including thresholds and simultaneous VBlank,
  rather than relying solely on listening to an unrelated Pico game.

Sources: [notaz's Pico documentation](https://notaz.gp2x.de/docs/picodoc.txt),
[Pavone's preliminary Pico/Copera research](https://gendev.spritesmind.net/forum/viewtopic.php?p=38147),
[MAME FIFO implementation](https://github.com/mamedev/mame/blob/master/src/devices/sound/315-5641.cpp),
[PicoDrive decoder](https://github.com/notaz/picodrive/blob/master/pico/pico/xpcm.c).

Useful scratch evidence is retained in ignored `build/pico-anpanman-audio/`:
`second-ports.csv`, `focused-ports.csv`, `refill-trace.csv`, `defeatports.csv`,
`defeatcalls.csv`, `spe-ports.csv`, `guardports.csv`, `guardfull.csv`,
`level-irq.csv` and the scheduling experiment diff. Harnesses use the existing
host/movie/debugger APIs. ROMs, user movies, extracted game audio and traces
are excluded from the repository and release artifacts.

After reverting experiments, the rebuilt Linux core is byte-identical to the
baseline: SHA-256 `fd6426d5dc7445a611162b6369af930ef87a669472e70f9ffd9fdc2669da9c90`.
The Windows testbuild was not replaced. There is no new runtime allocation,
I/O, performance cost, state-layout change or compatibility-ID change.
