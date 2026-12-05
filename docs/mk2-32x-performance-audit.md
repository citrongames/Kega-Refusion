# Mortal Kombat II 32X: short SH-2 slices

Date: 2026-12-05. Baseline: `cd90175`, including the After Burner cache fix.

## Cause and scope

Mortal Kombat II (Japan, USA), NTSC 59.922743 Hz, spends substantial host CPU time synchronizing the two SH-2 processors through shared-register access. A 2D presentation does not imply a cheap CPU workload. This is different from the excessive translation invalidation found in After Burner.

In the measured 2400-frame fight continuation, the master SH-2 fell back to the interpreter 46,016,621 times because nested slices shorter than eight cycles were categorically excluded from the JIT. Sampling the longer fight run attributed about 8.2% to the interpreter, 7.2% to the execution dispatcher, 5.2% to machine reads and 5.1% to instruction fetching; generated SH-2 code accounted for another 16%. Individual rendering routines were much smaller contributors. These are sampling estimates, not an exhaustive accounting.

The existing hot-block path now handles short nested slices too. A nested call still cannot compile or recycle code beneath its suspended caller. Cold blocks, pending invalidation, unsupported/delay states and translation failures retain their existing safe fallback. The fix neither skips polling nor changes synchronization boundaries, interrupt timing, guest cycle budgets, cache capacity or audio synthesis. It adds no game-specific detection, allocations, buffers or per-frame disk writes. Only the SH-2 JIT used by 32X and CD+32X is affected; other platforms are unchanged.

The master nested-interpreter count falls to 1,228 in the same continuation. Requested-cycle totals and budget histograms are unchanged for both processors. Frequent CPU handoffs remain an important cost; this is a measured incremental improvement, not Mega Drive-like fast-forward throughput.

## Before/after measurements

Release cores, authentic G/M/S BIOS, full video and 44.1 kHz sound, uncapped core execution. Same probe, input and scene per pair; no parallel compilation. Values are emulated frames/second, not internal game FPS or a guarantee on other PCs.

| Scene/configuration | Before | After |
| --- | ---: | ---: |
| Linux, Liu Kang vs Scorpion continuation, MAME | 145.99 | 162.78 |
| Windows, same continuation, Nuked + rewind | 115.02 | 121.67 |
| Windows, Reptile vs Cage attract fight, Nuked + rewind | 119.81 | 129.77 |
| Linux, Doom first level, MAME | 377.10 | 394.09 |
| Linux, Darxide flight HUD, MAME | 134.98 | 138.90 |
| Linux, After Burner carrier approach, MAME | 193.09 | 190.06 |

Fight continuation: cold boot with Start at frame 1800 and A/B/C at 1900, save the ladder at frame 3600, run 2400 further frames with A/B/C at continuation frame 300, measure frames 300–2399. The Windows starting state was created with Nuked enabled; the Linux state used MAME. Windows fight p95 processing improves from 8.97 to 8.53 ms; Linux from 7.54 to 6.79 ms. Rewind capture is included in Windows wall-clock throughput. Attract measurement uses cold boot, A/B/C at 2500 and frames 3300–5099.

After Burner showed a small throughput decrease in these runs: the reversed-order repeat was 193.37 before and 191.57 after (about 0.9%). The gain is workload-dependent; this does not establish a speedup for every game. Its earlier large carrier-start regression remains fixed.

## Correctness checks

- All ten standalone 32X component tests pass on Linux and natively on Windows. The hot nested-peer fixture now compares interpreter/JIT registers, cycles and memory over budgets 1–32, including branch-delay boundaries, and requires the warmed peer to use JIT for all 64 calls.
- Generated original real-core cache fixture passes, including exact state replay and unchanged backing ROM.
- MK II: final video and complete PCM match before/after, separately for MAME and Nuked. All twelve Windows checkpoint images match (four fight, eight attract). Save and rewind futures match uninterrupted execution; malformed state rejection leaves the session unchanged.
- Doom (id Software, NTSC 59.922743 Hz), Darxide (Frontier, PAL 49.701459 Hz), and After Burner (Sega, NTSC): before/after final video and complete PCM match; save/rewind future checks pass.
- WWF Raw: 120-frame wrestling continuations with authentic BIOS and substitute loader match before/after, including state/rewind futures.
- Night Trap CD+32X: the legacy state with a 4 MiB RAM cartridge loads, before/after video/PCM match and state/rewind futures pass. This is a focused continuation check, not a complete playthrough.

Local evidence: `build/mk2-performance/`; native Windows evidence: `G:/Codex/mk2-performance/`. ROMs, BIOS files and commercial game states are not repository assets. No state format, input-recording compatibility ID or release version change is needed.

Windows release binaries were installed in `testbuild`; all 525 package-manifest hashes were verified. Existing user settings and saves were retained.
