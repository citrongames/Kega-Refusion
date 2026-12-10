# OutRunners USA: periodic 68000 bus delay

The repeating dots and short lines are corruption of tile zero, not a shader or palette problem. The supplied USA dump (CRC32 `EDE636B9`) reproduces it; the Japan dump (`E164A09F`) does not. No ROM bytes, names or hashes are used by the fix.

## Cause and scope

[jgenesis issue 118](https://github.com/jsgroth/jgenesis/issues/118) identifies the race: USA code near `$8712` must not run ahead of that frame's vertical interrupt. Its eventual data-port write can otherwise overwrite VRAM word zero. Our trace confirms the first bad write at frame 874, instruction `$73E6` (PC after the instruction `$73EC`), changing `$0000` to `$0016`.

Our DMA rates already use 204/166 bytes per line. Adding another DMA slot did not resolve our failure reliably. The independent defect was the main 68000 refresh-delay deadline: `current_cycles + 896` restarted it at each late instruction boundary, stretching every period. [Kabuto's hardware measurements](https://www.plutiedev.com/mirror/kabuto-hardware-notes#the-bus-system) describe a fixed 128-CPU-cycle period with a two-cycle bus delay. The corrected deadline advances from its previous phase, not from the instruction that notices it.

Both main-68000 execution loops use the correction, including cooperative 32X execution. The ordinary path only advances the deadline; a division is needed only after skipping whole periods, such as DMA/STOP. Missed periods do not accumulate extra stalls. The existing instruction-level placement of the delay remains an approximation; this change does not claim complete bus-cycle accuracy. The Sega CD sub-CPU, Z80 and SH-2 interpreters are unchanged.

VDP/DMA source and rates are unchanged. This also preserves the preceding 32X framebuffer-DMA fix. There are no new buffers, allocations, per-frame file writes or state fields. Refresh phase was already serialized. Recording compatibility IDs change for affected 68000 platforms because execution timing changes; old readers and advisory mismatch behavior remain available. SMS/GG IDs are unchanged.

## Verification

Baseline: `415b54a`. Evidence is in ignored `build/outrunners/`; user games and BIOS files were read in place.

- `tests/m68k_refresh_phase_tests.py` generates an original ROM and inspects actual core instruction traces. It checks fixed refresh periods, two frame boundaries, NTSC/PAL and state replay. Baseline fails; corrected core passes (66,534 / 81,953 instructions).
- OutRunners USA: 10,800 frames including car selection and racing; Japan: 7,200 frames. The repeating corruption is absent. State restore reproduces future video/audio and rewind round trips succeed.
- Representative state/replay checks also passed on Sonic (USA/Europe), Doom, Darxide (Europe), WWF Raw, Starfrag, After Burner, Mortal Kombat II and Night Trap CD+32X. These are bounded startup/gameplay samples, not complete playthroughs.
- Nemesis FIFO automatic suite: 122/122 in both NTSC and PAL before and after.
- DMA speed test still has small transfer-boundary discrepancies. The refresh correction moves some results a few bytes in either direction; it does not make all results exact. In NTSC the largest observed discrepancy stays 18 bytes; in PAL it changes from 20 to 22 bytes. Do not mask this with per-test rates or claim a completely cycle-exact VDP.

Additional final-core checks:

- FIFO manual-page sequence: corrected core 122/122 in NTSC/PAL (the baseline NTSC sequence has one failure; baseline PAL passes).
- Overdrive 2 PAL: exact image hashes match the baseline at frames 4500, 10142, 12447, 14756, 15662, 16936 and 18000. M68k opcode sizes (900) and MD Soft Checker (190/300) also match.
- Direct Color DMA still renders the spacecraft in NTSC/PAL, without the former stripe failure. Its startup-dependent horizontal alignment differs from the baseline; this is not a pixel-identical comparison or a new hardware validation of that alignment.
- The original 32X framebuffer-DMA fixture passes all 36 bank/alias cases across NTSC/PAL with 32X connected/disconnected, including state replay.
- Sonic SMS (Europe) and Sonic GG (Japan v1.1), 1,800 frames each: video and PCM hashes are identical before/after; state/replay/rewind checks pass. Ashita no Nadja (Pico) and Match Eleven (Firecore), 1,800 frames each: state/replay/rewind checks pass.
- Final Windows DLL: OutRunners USA, 10,800 frames, clean car selection/race, matching Linux PCM and final image hashes; restore and rewind checks pass. Native state size is unchanged.
- The optimized refresh calculation was compared with the first corrected implementation: USA/Japan outputs match, and Doom outputs match when using the same BIOS selection. Runs with real versus built-in 32X loaders must not be used as bit-identical audio comparisons.

## Throughput

Median of three interleaved before/after runs, no competing build/test jobs. Warm-up: 1,200 frames. Timed span: next 3,600 frames for Sonic, Mega Bomberman and Doom; next 1,200 for Darxide. Full mode renders every frame; skip-32 presents one frame in 32 while continuing CPU and audio emulation. These are uncapped headless core frames/second, not the game's internal animation rate or a GUI benchmark. Both sides use identical input/settings; 32X benchmarks use built-in loaders.

| Game / region | Output | Before | After | Change |
| --- | --- | ---: | ---: | ---: |
| Sonic, NTSC-U (59.923 Hz) | full | 1981.9 | 1980.3 | -0.08% |
| Sonic, NTSC-U (59.923 Hz) | skip32 | 2689.2 | 2706.4 | +0.64% |
| Mega Bomberman, PAL (49.701 Hz) | full | 2123.6 | 2092.4 | -1.47% |
| Mega Bomberman, PAL (49.701 Hz) | skip32 | 2758.1 | 2746.9 | -0.41% |
| Doom 32X, NTSC-U (59.923 Hz) | full | 390.1 | 397.0 | +1.78% |
| Doom 32X, NTSC-U (59.923 Hz) | skip32 | 447.6 | 454.8 | +1.61% |
| Darxide 32X, PAL (49.701 Hz) | full | 135.7 | 139.0 | +2.45% |
| Darxide 32X, PAL (49.701 Hz) | skip32 | 140.7 | 144.1 | +2.43% |

The common refresh path avoids division. Observed differences are small (about -1.5% to +2.5%); these measurements do not establish a general speed-up. No per-cycle memory callback or new tracing is enabled in normal execution.

Reproduce the original-fixture checks after building the Linux core:

```sh
python3 tests/m68k_refresh_phase_tests.py --core build/linux/core/genesis_plus_gx_libretro.so
python3 tests/sega32x_vdp_framebuffer_dma_tests.py --core build/linux/core/genesis_plus_gx_libretro.so
```
