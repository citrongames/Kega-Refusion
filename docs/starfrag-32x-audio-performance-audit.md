# Starfrag 32X: issue #6 audio and performance audit

Date: 2026-12-10. Investigated at `810e886f2e665e6cbf367cdaade46bd80c9ba663`.
The initial investigation below was followed by the authorized implementation and
validation recorded at the end. The ROM was not modified.

## Scope and conclusion

[Issue #6](https://github.com/citrongames/Kega-Refusion/issues/6) reports crackling on
Outpost, 55–58 FPS in 0.51.1 versus 60 FPS in 0.51.0, and missing sound below 100% speed.
The supplied `starfrag.v1.0.0.32x` is 2,097,152 bytes, SHA-256
`b680b0880072d7de98f7feef155213396fb09819d2e082b38b5dfbf0e6496419`.
Version 1.0.1 and the reporter's CachyOS audio device were not tested.

Two distinct problems are supported by the evidence:

1. SH-2 cache-control writes cause excessive global JIT invalidation. The released
   0.51.1 core is about 2.64 times as expensive as 0.51.0 in the measured gameplay.
   Both releases generate byte-identical PCM over the tested 2,400 frames.
   Sustained emulation below the nominal 59.922743 Hz underproduces audio; a larger
   output buffer or a separate audio thread cannot compensate indefinitely.
2. The frontend's slow-speed audio scheduler can discard all pending PCM when a
   frame misses its deadline. This reproduces the reported silence below 100%.

The first result strongly explains the reported crackle without an audio-chip
regression. It is not a capture of the reporter's physical audio output.

## Released-core comparison

Host: AMD Ryzen 7 4800H, WSL Ubuntu, x86-64. Sequential uncapped headless runs,
video rendering and PCM production enabled, MAME FM, 44,100 Hz, NTSC-U, authentic
68000/master/slave 32X BIOS files. No rewind, shader, live audio device or Qt window.
Start pulses: frames 120–123 and 240–243. Outpost gameplay was visually checked.
Timing window: frames 600–2399; startup/loading excluded. These are emulated console
frames per wall-clock second, not the game's internal rendering rate.

| Core | Throughput | p95 frame time |
| --- | ---: | ---: |
| Released 0.51.0 | 196.53 FPS | 6.26 ms |
| Released 0.51.1 | 74.55 FPS | 14.86 ms |
| Current local core | 76.46 FPS | 14.38 ms |

All three generated 1,766,274 stereo frames over 2,400 console frames:

- PCM16 SHA-256: `02b9bc184afa68627c1d32262c6a7c6076706a7ee547cc813a3560aadcf6fa45`.
- Final RGBA SHA-256: `4a2494d846ae4d90dae5fe92dbbb14f354cf3c5f376a1e19d01e5be3d2b05931`.

The same final image is not a claim that every intermediate frame or every arena
is identical. The PCM hash covers the complete captured interval.

## Concrete SH-2 cause

The [game source](https://github.com/haroldo-ok/star-frag-3d-32x), inspected at
`bdfc7c4bf82d376b62bc6d3bbb20d5ea9e9314b9`, calls `CacheControl(0)` then
`CacheControl(0x11)` before the slave renders each new game frame (`src/hw.c`).
The assembly helper writes CCR at `$FFFFFE92`. The slave needs to see newly
published master state. This is a legitimate cache-control sequence, not a reason
to patch or identify this particular game in the emulator.

Our `src/core32x/sh2/sh2_interpreter.c::kega_sh2_cache_control` requests a global
DRC flush whenever CE changes. `src/core32x/sh2/drc_backend.c` defers a flush safely
until translated execution unwinds, then `sh2_drc_flush_all` clears all three code
arenas, including unrelated translations belonging to the other SH-2.

A GDB counter run on the supplied binary, first 600 console frames, confirmed:

- CCR writes: 356 with `$00`, 360 with `$11`, 3 with `$10`.
- 720 actual `sh2_drc_flush_all` calls.
- Flush requests: 716 from SH-2 peripheral `write_byte`, 2 from SH-2 reset, 1
  from a 68000 write path. Requests and actual flush counts need not be equal
  because pending requests may coalesce and internal initialization can flush.

The regular 2,400-frame run had 1,227,632 translation-dispatch misses (this counter
is **not** an architectural SH-2 cache-miss count). A separate SIGPROF run collected
7,539 samples: 12.8% directly in `sh2_translate_impl`, plus register allocation,
register cleaning and emitter helpers, roughly 35% collectively. Execution inside
already generated code was 12.2%. Profiled/GDB runs were not used for throughput.

The regression is connected to the hardware-cache implementation introduced in
`0967ed8`, with subsequent literal/short-slice optimizations retained. Rolling back
that implementation would reintroduce real cache-dependent compatibility failures
such as WWF Raw; it is not the recommended solution.

## Actual session slow-speed reproduction

A scratch executable links the real `EmulationSession`, loads released 0.51.1,
disables achievements/rewind, and counts `audioSamples` emissions. Its video callback
can enforce a minimum 18.2 ms interval, emulating a CPU unable to sustain 60 Hz.
This does not change CPU timing within the emulated machine. It uses the built-in
32X loader in isolated temporary data. Measurements cover 300 gameplay frames.

| Speed | Enforced minimum frame interval | Actual console FPS | Wall time | PCM duration emitted |
| --- | ---: | ---: | ---: | ---: |
| 100% | none | 59.91 | 5.007 s | 5.006 s |
| 95% | none | 56.93 | 5.269 s | 5.182 s |
| 100% | 18.2 ms | 54.51 | 5.504 s | 5.006 s |
| 95% | 18.2 ms | 54.51 | 5.503 s | **0 s** |
| 50% | 18.2 ms | 29.96 | 10.013 s | 10.013 s |

At 100% under load, about half a second of audio is missing relative to wall time
in only 5.5 seconds. At 95%, the session emits **zero audio chunks** under the same
load, before any QAudioSink/backend is involved.

Cause: `src/core/EmulationSession.cpp` prepares `slowAudio`, but the next-loop
scheduler emits chunks only while `now < slowDeadlineNs`. When late, it clears the
deadline without draining the remaining bytes; the following frame overwrites the
buffer. The unthrottled 95% run also shows some missing duration, so testing a fix
must include partial tails, not only total silence. Emission windows include a
frame-boundary uncertainty; that cannot explain the zero-output result.

## Other emulators

All three reached Outpost gameplay. Numbers below describe these particular
headless harnesses and settings, **not an apples-to-apples accuracy/speed ranking**.
The Kega release-to-release comparison above is the controlled regression test.

| Emulator/build | Observed throughput | Coverage/limits |
| --- | ---: | --- |
| PicoDrive `1890c2932234c9d30f4cd3851d02228baae8f09e` | 1,836 FPS | Libretro, JIT, accurate renderer, no frameskip, 44.1 kHz PCM captured, 60 Hz nominal; same 2,400-frame inputs |
| ares 148-based MicroNut99/ares_android `30bb7007660d86b42e0f2122ca487a6c3363ec21` | 64.52 FPS | Local reference fork, not latest upstream; same inputs/window, 48 kHz WAV captured |
| BlastEm official snapshot `2b2a182f4522` | 291.13 FPS | Headless `NOGL=1`, framebuffer checked; required an additional Start at frame 600; measured 900–2699; no final mixed audio/device capture |

BlastEm's initial two-pulse run remained in match setup and is excluded from this
table. The extra pulse successfully entered gameplay. Its `-b` path skips normal
renderer/audio-device initialization, so its number must not be presented as a
full live-audio comparison. The ares output has a wide internal sampling raster;
preview screenshots were rescaled for inspection, not used as pixel-equivalence
proof. Different filters, nominal timing and mixers make cross-core PCM hashes
unsuitable as an accuracy verdict. There was no physical 32X reference capture.

The [online emulator](https://joeheyming.github.io/emulator/sega32x/) uses
EmulatorJS/PicoDrive. Its much larger performance reserve is consistent with the
report that playback there is fine, but its cache/timing choices are not a reason
to discard our cache accuracy.

## Recommended work

1. Preserve architectural cache behavior and reduce the scope of JIT invalidation
   on CE changes. Separate affected CPU/source views and safely reuse unchanged
   translations instead of throwing away both CPUs' work. Cached instruction bytes,
   uncached memory, self-modifying code, direct block links and the currently
   executing block must remain consistent. Simply deleting the flush is unsafe.
   Measure Starfrag again and retain the SH-2 cache fixtures plus WWF Raw, Doom,
   Darxide and CD+32X regression comparisons.
2. Fix overdue slow-audio delivery: emit the prepared remaining tail once, then
   reset/rebase pacing without retaining an ever-growing queue. Verify 100/95/50%,
   sustained overload and recovery. No change to chip synthesis is required.
3. Recheck real audio-output underruns after performance work. Increasing latency
   alone only postpones sustained starvation. Do not promise that 196 FPS can be
   fully recovered until an accurate implementation has been measured.

## Local evidence and reproducibility

Ignored artifacts are in `build/starfrag-audit/`: released core copies,
`probe.cpp`/`build-probe.py`, `outpost-{0510,0511,current}.json`, per-frame CSVs,
PCM and screenshots, `profile-summary.txt`, `count-reasons.gdb`/`.log`,
`session_probe.cpp`, `session-*.json`, `pico_probe.py`, and reference logs/captures.
The earlier `current.*` run accidentally paused at frame 480 and is not evidence
for the gameplay throughput comparison; use only the `outpost-*` runs.

The core probe uses `KR_FROM=600` and arguments:
`CORE BIOS_DIRECTORY ROM 2400 OUTPUT.png --no-input --start-at=120 --buttons=240:4:8 --checkpoint=600`.
`KR_PCM` streams PCM to a scratch file; `KR_PROFILE` enables sampling only in the
scratch probe. Diagnostics are not present in the shipped application. No ROM,
BIOS, audio capture, reference binary or user save is committed.


## Implemented follow-up (2026-12-10)

The fix retains the existing shared bounded JIT arena and cache hardware model;
no second compiler/cache architecture was introduced. On CE disable, resident
translated instruction words are compared with the uncached backing view. On
CE enable without purge, every valid resident word is conservatively checked,
since uncached translations could exist for it. Purges retain their existing
changed-instruction checks. If instruction contents differ or the backing page
cannot safely be inspected, the existing deferred global invalidation remains.
Unchanged views keep their translations, including the other CPU's code.

Cacheable PC-relative literal loads now always read the live cache/bus rather
than becoming constants when first compiled with CE off. Generated instruction
allocation guards already execute at non-delay instruction entries; clearing
MRU metadata on CCR writes makes them observe the new mode. No cache size,
architectural state layout, cycle budget, scheduler boundary, audio-chip
implementation or recording compatibility ID is changed.

The slow-speed session scheduler drains the remaining prepared PCM once when
its deadline has expired, before replacing the one pending buffer. Existing
pacing catch-up, cancellation on pause/speed changes and bounded output queues
remain in use. No accumulating audio queue, background logging, additional
per-frame allocation facility or persistent diagnostic mode was added.

### Regression fixtures

- SH-2 interpreter/JIT comparison now covers CE disable revealing different
  memory instructions, CE enable revealing different cached instructions,
  enable-with-purge, repeated unchanged off/on-with-purge, and a literal-load
  block compiled with CE off and reused after enable. The unchanged loops must
  reuse translations rather than growing the miss count each iteration.
- All ten standalone 32X component tests and the generated real-core cache ROM
  pass, including native-state replay and backing-ROM preservation.
- The real-session game-speed test covers normal 5/75/100/200% operation,
  deliberate worker overload at 95%, complete PCM delivery and recovery.
- Movie integration, netplay rewind, general core integration, SMS rewind and
  the bounded audio queue tests pass against the fixed Linux core.

### Paired game runs

Same machine/settings as the initial audit. Sequential before/after runs use the
immediately preceding local core. Each pair has identical complete PCM, final
RGBA and all periodic screenshots. All eight state checks match uninterrupted
future video/audio after both save restoration and rewind restoration. The 32X
checks also reject a corrupted extension without changing the current state.

| Game / scene | Region / Hz | Before FPS | After FPS |
| --- | --- | ---: | ---: |
| Starfrag Outpost, frames 600–2399 | NTSC / 59.922743 | 76.70 | 170.31 |
| Doom first level, frames 2400–3599 | NTSC / 59.922743 | 379.22 | 389.47 |
| Darxide flight, frames 3000–4199 | PAL / 49.701459 | 138.90 | 139.13 |
| After Burner carrier approach, frames 2400–3599 | NTSC / 59.922743 | 181.18 | 185.47 |
| MK II saved ladder/fight continuation, frames 300–2399 | NTSC / 59.922743 | 161.67 | 166.04 |
| WWF Raw saved wrestling continuation, frames 300–1199 | NTSC / 59.922743 | 406.07 | 398.26 |
| Night Trap CD+32X legacy 4 MiB RAM-cart state continuation, frames 120–599 | NTSC / 59.922743 | 874.98 | 860.54 |
| Sonic the Hedgehog ordinary-MD control, frames 600–1799 | NTSC / 59.922743 | 1679.49 | 1717.76 |

These are uncapped throughput measurements, not guaranteed game FPS. Small
variations in the short runs are not evidence of a universal speedup. Starfrag's
translation-dispatch misses fall from 1,227,632 to 3,147 over the 2,400-frame run.
The fixed Outpost PCM and final-image hashes remain the same as 0.51.0/0.51.1.

In the separate actual-session Starfrag overload test, 95% now emits the complete
5.269932 seconds of PCM over 300 frames, both with and without the artificial
18.2 ms minimum frame interval; previously the loaded run emitted zero. The 50%
loaded run emits 10.012880 seconds. Sustained hardware overload can still starve
a real-time output device; the change prevents extra scheduler-induced loss,
it does not manufacture missing emulation time.


The repeated 600-frame counter run records **4** global flushes instead of 720;
CCR write counts are unchanged (356 `$00`, 360 `$11`, 3 `$10`). The peripheral
CCR writes no longer request global invalidation in this fixture/game sequence.

Native Windows validation: the real-session speed/overload/recovery test passes.
The 2,400-frame Starfrag run including startup improves from 86.30 to 168.79 FPS;
complete PCM and final RGBA match both Windows builds and the Linux hashes.
Save/rewind future checks also pass on Windows. This timing window includes
startup and differs from the Linux gameplay-only window in the table.

A longer reversed-order wwf repeat (3600 frames) gives 407.49 before and 412.72 after, with identical video/PCM.

A longer reversed-order night repeat (2400 frames) gives 444.67 before and 439.62 after, with identical video/PCM.

Windows release binaries were installed in `testbuild`; all 526 package-manifest hashes were verified. User data was retained. No release/version bump is part of this fix.

## Android follow-up on Redmi Note 7

The baseline was `ecfd2f1` with the AArch64 SH-2 recompiler active. During
Starfrag 1.0.0 split-screen play on Outpost Alpha, the emulation thread used
a full CPU core. Frequent short SH-2 runs while polling the framebuffer and
communication registers made dispatch and peripheral checks expensive.
Recording rewind history also serialized and compressed a 1,574,263-byte
checkpoint on that thread every frame.

- Index the recompiler dispatch cache by instruction, keep cache-through
  MMIO reads on the host bus, and reuse peripheral deadlines while waiting
  for PWM DMA. A shared FIFO still requires polling because its contents
  can change independently. No CPU synchronization intervals were relaxed.
- Decode packed pixel pairs together, specialize the 320-pixel mix and
  encode stopped 32X RAM directly into the existing wire format.
- Skip unchanged spans in rewind deltas in bulk. Local 32X on Android
  compresses at most one completed checkpoint on a worker. Reading,
  branching or resetting the history fences the worker. Core execution,
  input, scripts and state capture stay on the emulation thread.

For the controlled ARM64 run, load the same frame-600 state, warm up for
90 frames and measure the next 300 on one performance core. Hash every
video row and PCM buffer and serialize at the end. Throughput rose from
56.7 to 64.3 frames/s. The video, PCM (220,785 stereo frames) and final
state checksums matched. In a separate 200-frame serial benchmark the mean
capture cost fell from 1.155 to 0.929 ms and delta encoding from 2.474 to
1.741 ms, before overlapping compression with emulation.

SurfaceFlinger presentation timestamps on the 60 Hz device with touch
controls and rewind enabled gave the following live samples. CPU opponents
and match timing varied between runs. These are short observations, not a
guarantee of sustained full speed.

| APK | Seconds | Presented frames/s | Intervals over 25 ms |
| --- | ---: | ---: | ---: |
| Baseline | 9.02 | 40.80 | 102 / 368 |
| Updated, first sample | 8.45 | 57.50 | 21 / 486 |
| Updated, second sample | 8.55 | 55.54 | 38 / 475 |

Linux core comparisons through frame 1079 matched video and PCM checksums
on Starfrag, Darxide (PAL), Doom, After Burner Complete, WWF Raw and
Mortal Kombat II. The phone measurement covers Starfrag only.

## Desktop rewind and x86-64 SH-2 follow-up

Baseline e7262f7, Ryzen 7 4800H, Windows x64 and Linux x86-64 under WSL.
The desktop session now sends completed replay checkpoints to the same
single-slot compressor as Android 32X. The first picture stays synchronous.
Network history submits confirmed frames only. Access to the chain joins
the pending job. There is no queue of raw frames and no disk spool.

A local host probe pressed Start on frames 120–123 and 240–243, restored
the frame-600 checkpoint and ran 60 warm-up frames before each sample.
Times below use the mean of two runs per mode. Windows measured 260 frames,
Linux measured 315 for fast-forward. Normal work includes video, audio,
capture, compression and draining the last job. Fast-forward skips history
and frontend presentation, isolating the core changes. FPS measures
uncapped throughput, independent of display refresh.

| Game and scene | Hz | Windows ms/frame with rewind | Windows fast FPS | Linux fast FPS |
| --- | ---: | ---: | ---: | ---: |
| Starfrag 1.0.0, split-screen play | 59.923 | 5.94 → 4.81 | 220 → 248 | 216 → 247 |
| Darxide Europe, language selection | 49.701 | 6.66 → 5.65 | 184 → 202 | 175 → 203 |
| Doom Japan/USA, start menu | 59.923 | 3.09 → 2.57 | 551 → 587 | 533 → 576 |
| Mortal Kombat II Japan/USA, opening logos | 59.923 | 5.44 → 4.57 | 235 → 262 | 244 → 265 |
| After Burner Complete Japan/USA, controls | 59.923 | 5.43 → 4.47 | 244 → 278 | 240 → 260 |

The recompiler reuses checked entry targets, moves cache misses out of the
hot instruction path, emits shorter immediates and calls the same write
handlers directly. The 32X host objects also use link-time optimization.
IRQ checks, cache tags, executed word masks, bus waits and invalidation
stay in place. The interpreter comparison includes mixed byte, word and
long stores across 96 different execution slices.

On Linux, driving light systems as fast as possible with capture enabled
sometimes made Game Gear and SC-3000 slower due to synchronization.
At 16.688 ms intervals the emulation thread had less work on all eight
non-32X fixtures. Two 90-frame samples per mode gave the following
mean active times, excluding sleep. The worker runs during the remaining
frame budget. These numbers measure main-thread latency, not total CPU use.

| System | Game | Synchronous ms | Worker ms |
| --- | --- | ---: | ---: |
| Mega Drive | Sonic the Hedgehog | 1.484 | 1.309 |
| Master System | Alex Kidd in Miracle World | 0.835 | 0.637 |
| Game Gear | Sonic Drift | 0.756 | 0.656 |
| SG-1000 | The Castle | 0.934 | 0.859 |
| SC-3000 | Battle Zone | 0.791 | 0.673 |
| Pico | Donald no TV Show | 1.130 | 0.942 |
| Firecore | Wall Breaking | 1.687 | 1.571 |
| Sega CD | Sonic CD Japan | 1.762 | 1.605 |

Separate verification runs compared video and PCM throughout, final native
state and 20 restored checkpoints. All matched within each OS on the five
32X games above. Linux also matched on the eight other fixtures and the
CD + 32X startup sequence of Corpse Killer (USA).

Further Linux runs used four-frame Start pulses every 120 frames from
frame 120 through 840, with B on frames 30–33 of every 60. The 240-frame
window starting at frame 1360 included a playable Doom level (3.11 → 2.60
ms with history, 464 → 532 fast FPS). Darxide had advanced to its space
sequence. Mortal Kombat II was at fighter selection and After Burner was
paused. One extra Start pulse at frame 960 advanced both to gameplay.
All frame, audio, state and rewind checks matched again.

| Linux gameplay, 59.923 Hz | First timed frame | ms/frame with rewind | Fast FPS |
| --- | ---: | ---: | ---: |
| Mortal Kombat II, Liu Kang vs Baraka | 2310 | 6.54 → 5.22 | 197 → 229 |
| After Burner Complete, flight over the sea | 1460 | 6.70 → 5.53 | 198 → 219 |

The first After Burner fast run was essentially flat (196.5 → 196.0 FPS)
while other checks were running. The table uses four separate fast runs
per build without concurrent tests, based on the mean frame time.
