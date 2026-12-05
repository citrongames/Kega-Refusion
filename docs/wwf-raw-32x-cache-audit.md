# WWF Raw / SH-2 cache and performance audit

Date: 2026-12-05. Baseline: `5353f25`. Scope: the shared 32X and CD+32X hardware, not a game-specific patch.

Follow-up: [After Burner carrier-start regression](afterburner-32x-cache-regression.md) found and corrected literal-pool peeks incorrectly marked as code. The original audit did not cover that game.

## Defect and fix

WWF Raw computes palette values in a resident SH-2 cache line backed by **read-only cartridge ROM**. The slave code around `$023E4C14` writes intermediate values at `$023E4C8C`, `$023E4C90` and `$023E4C94`; the palette store around `$023E4CC4` subsequently writes the 32X palette window `$20004200–$200043FF`. Ignoring all ROM writes lost these intermediate cached values, leaving logos, backgrounds, portraits and statistics missing. Making the ROM writable would hide the defect rather than implement the device.

The shared SH-2 implementation now provides:

- A private unified 4 KiB cache per CPU: 64 sets, four 16-byte ways, pseudo-LRU, write-through and no write allocation.
- CCR enable/purge, instruction/data allocation disables and two-way replacement; address/data-array access and associative purge.
- Cache-through writes update resident lines. TAS reads external memory and writes through to a resident line.
- Separate translated-code identities for master/slave cache views, invalidation of modified cached instructions and runtime reads of cached literal pools.
- The substitute bootstrap enables/purges CCR with emulated instructions, as the authentic BIOS does. The cartridge file and ROM backing remain unchanged.

The cache bytes reuse the existing `SH2.data_array`; they are not duplicated in a second 4 KiB buffer. No title, filename, checksum or WWF-specific range is used by this fix.

## Performance work

Native JIT hit paths avoid calling the general bus handler for the most recently used cache way. Line fills copy existing native-word ROM/SDRAM mappings. Cached literal reads preserve live JIT registers. Unchanged instruction lines do not cause unnecessary translation flushes.

Synchronization previously sent every nested peer slice through the interpreter. A nested call can now reuse an already compiled block, but cannot translate or recycle generated code while its caller is suspended. Cold blocks, pending invalidation and very short slices retained the interpreter path in this initial change. The subsequent [MK II audit](mk2-32x-performance-audit.md) removes the short-slice restriction after interpreter/JIT parity and game replay checks. IRQ order, guest budgets and synchronization boundaries are unchanged.

The generated-code arena remains bounded at **4 MiB**. Per-CPU cache tags/LRU and runtime lookup/code metadata total 1856 bytes, in addition to the pre-existing data array. There is no per-frame cache allocation, disk cache or production trace output.

### Paired same-host measurements

Release x86-64 Linux core, MAME YM2612, 44100 Hz PCM, authentic G/M/S BIOS, uncapped headless execution with video and sound enabled. These are emulated frames/second, not the game's internal rendering rate. No competing build was running during measurements.

| Game and measured scene | Actual refresh | Before | Final | Difference |
| --- | ---: | ---: | ---: | ---: |
| Doom (Japan, USA), first-level view, frames 1200–3599 | 59.9227 Hz | 466.79 | 392.40 | −15.9% |
| Darxide (Europe), flight HUD, frames 3000–4199; Start at 2700 | 49.7015 Hz | 122.91 | 134.57 | +9.5% |

Doom values are medians of three alternating paired runs. Darxide is the final paired run; the preceding three paired runs measured 122.59 → 137.43 fps (+12.1%). Final p95 frame processing was 3.365 ms in Doom and 8.713 ms in Darxide, below their 16.69/20.12 ms normal-speed budgets on this host. Final frame hashes and complete PCM hashes matched the baseline in both games.

**The extra accuracy is not free:** Doom's uncapped throughput is about 16% lower than the old core without functional cache semantics. Darxide benefits from eliminating nested interpreter work. This is not a claim that every 32X game becomes faster, or a guarantee for other hardware. Normal-speed pacing was not changed; the measurements concern processing headroom and fast-forward capacity.

## Comparison with other implementations

- [SH7604 hardware manual](https://antime.kapsi.fi/sega/files/sh7604.pdf), section 8, is the behavioral reference. In particular, 8.4.3 covers cache-through writes and 8.4.4 covers TAS. Two-way mode restricts replacement; software is responsible for invalidating the other ways.
- [BlastEm 1.0 changelog](https://www.retrodev.com/blastem/changes.html) confirms 32X support. The official source snapshot `2b2a182f4522` was inspected and built headlessly. Its SH-2 execution uses generated C opcode handlers/interpreter dispatch, four-way cache lookup and explicit prefetch/pipeline/bus timing. Its source also documents timing estimates. It is not a cache-less reference or a guarantee of exact hardware timing.
- [ares SH-2 source](https://github.com/ares-emulator/ares/tree/master/ares/component/processor/sh2) implements unified cache behavior and additional cache/pipeline timing. Its recompiler integrates instruction-cache reads with compilation. Our runtime cache accesses and existing JIT have different costs and timing limits.
- The locally available ares executable is the 148-based `MicroNut99/ares_android` fork at `30bb700`, **not current upstream ares**. It was used for visual comparison and a limited headless timing comparison.
- PicoDrive's explicit WWF writable-ROM quirk was inspected but **not imported**.

A preliminary Doom first-level headless comparison gave approximately 376 fps for an intermediate Kega cache build, 275 fps for BlastEm 1.0 and 89 fps for the local ares fork. Rendering, instrumentation and startup differ, so these numbers are only an indication of whole-emulator throughput, not a controlled SH-2 speed ranking. Darxide reference runs reached different scenes and were excluded from that comparison.

**Remaining accuracy boundary:** this change implements functional cache contents, replacement and CPU-private views. It retains our existing bus-cycle model; complete cache-miss, bus-arbitration and instruction-prefetch timing is not claimed. JIT instruction-line tracking is not a cycle-by-cycle SH7604 pipeline. Overall superiority to ares or BlastEm cannot be concluded from this audit.

## Validation ledger

| Content / check | Coverage and result |
| --- | --- |
| WWF Raw (World), NTSC 59.9227 Hz | 12,000 frames with authentic G/M/S BIOS and separately with substitute loader. Logos/menu, portraits/stats and wrestling checked; compared with ares. Save/rewind future video and PCM match uninterrupted execution. |
| Doom (Japan, USA), NTSC 59.9227 Hz | First-level rendering, paired performance, save/rewind future video/PCM. Baseline frame and complete PCM hashes unchanged. |
| Darxide (Europe), PAL 49.7015 Hz | Intro and flight, paired performance, save/rewind future video/PCM. Baseline frame and complete PCM hashes unchanged. |
| Corpse Killer (USA) CD+32X, NTSC 59.9227 Hz | Intro/title/menu, 3600-frame rewind run and 6000-frame baseline comparison. Final frame and PCM hashes unchanged; restored future video/PCM match. This does not claim a complete playthrough. |
| Night Trap (USA) Disc 1, CD+32X RE-1, NTSC 59.9227 Hz | Opening video, 3600-frame rewind run, future video/PCM after restore. |
| Sonic the Hedgehog (USA, Europe), NTSC 59.9227 Hz | 1200-frame ordinary-MD control; final frame and complete PCM hashes unchanged. |
| Native Windows | All 10 standalone 32X component tests passed. WWF 6000-frame boot/menu run and restored wrestling scene passed state checks. H32/H40, priority/mode/shift timing fixture passed. |
| Frontend integration | Movie integration, netplay rewind, core integration and SMS rewind tests passed. These generated-fixture checks supplement, rather than replace, the listed real-game runs. |

WWF rewind reached its configured 128 MiB capacity without exceeding it (134169693 / 134178139 bytes in the two runs). Retention is bounded; this is not an unlimited recording buffer.

### Original generated fixtures

`tests/sega32x_cache_tests.py` creates its own ROM and synthetic bootstrap in a temporary directory. It verifies resident ROM writes, original ROM through the uncached alias, CE off/on behavior, exact native-state replay and an unchanged ROM file. No commercial data is included.

The game probe also compares both state-load and rewind continuations directly against uninterrupted video/PCM, rather than only comparing two restores.

The standalone SH-2 tests cover interpreter/JIT parity, cache replacement, allocation disables, TAS, cache-through aliases, separate master/slave cached code, self-modifying cached instructions and cold/hot nested execution. The existing bounded-cache pressure, IRQ, delay-slot, memory and peripheral tests remain enabled.

```sh
cmake -S src/core32x -B build/cache-tests -DCMAKE_BUILD_TYPE=Release \
  -DKEGA32X_ENABLE_DRC=ON -DBUILD_TESTING=ON
cmake --build build/cache-tests -j4
ctest --test-dir build/cache-tests --output-on-failure
python3 tests/sega32x_cache_tests.py build/linux/core/genesis_plus_gx_libretro.so
```

Local uncommitted comparison logs, fixture outputs and benchmark JSON are under `build/wwf-raw/`; Windows outputs are under `G:/Codex/wwf-native-windows*`. ROMs, BIOS dumps, game screenshots and native game saves are not repository assets.

## Save and recording compatibility

The 32X wire format advances to v3 and appends exactly **2176 bytes** for both CPUs' cache tags/LRU. Existing cached bytes were already serialized. Runtime JIT/MRU metadata is rebuilt, not saved.

Legacy v1/v2 states remain readable and begin with invalid cache tags, since those states never recorded them. A raw state from the preceding core was loaded and replayed; a CD+32X legacy state with a 4 MiB RAM cartridge also passed. Invalid metadata is rejected before changing the machine. Old recordings may differ because emulation behavior has changed; the `-sh2-cache-v1` identity makes this visible through the existing advisory mismatch warning, without a version-only playback block.

Windows core/application release builds completed and were installed in `testbuild`; every packaged file was verified against `kega-package.json`. Existing user data was retained. No GitHub release or version bump is part of this batch.
