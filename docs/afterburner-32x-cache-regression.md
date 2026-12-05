# After Burner 32X: carrier-start performance regression

Date: 2026-12-05. Regression baseline: `0967ed8` (SH-2 cache integration).

## Reproduction and cause

`After Burner Complete ~ After Burner (Japan, USA).32x`, NTSC 59.9227 Hz: select Start and measure the first level's aircraft-carrier approach/zoom. Menu-only benchmarks do not expose the problem.

The JIT uses its fetch/peek callback to examine both instructions and literal pools, including literals read to calculate a block CRC. The new SH-2 cache bridge marked **every cached peek as executable code**. Stores to ordinary data such as `$06003AD8` then looked like self-modifying instructions and repeatedly flushed all translated code. This was an emulator regression, not a game or Nuked defect.

Compilation peeks are now read-only again. The compiler explicitly marks only the decoded instruction range. Cached instruction lines that will execute later in the block are still marked, so a genuine modification before reaching that line invalidates the translation correctly. Runtime instruction-fetch tracking remains enabled.

This fix has no game-name/hash/address exception, new device setting, changed cache capacity, audio change or native-state-format change. It operates only in the SH-2 JIT used by 32X/CD+32X.

## Measurements

Linux release core, same isolated host/probe and authentic G/M/S BIOS, full video and 44100 Hz sound, frames 2500–3599; Start at 2500, A/B/C at 2600. Uncapped emulated frames/second, not internal game FPS. No parallel compilation during timing.

| Configuration | Regressed core | Fixed core |
| --- | ---: | ---: |
| MAME YM2612 | 46.14 fps | 186.91 fps |
| Nuked YM2612 + rewind history | 41.84 fps | 139.90 fps |
| MAME p95 frame processing | 39.81 ms | 6.27 ms |
| Nuked p95 frame processing | 41.31 ms | 7.21 ms |
| Translation lookup misses, complete 3600-frame run | 734231 | 671 |

Wall-clock throughput includes enabled rewind capture; individual frame processing percentiles measure `runFrame` itself. The final core frame maximum in the Nuked run was 10.02 ms. These are host-specific measurements, not a minimum-speed guarantee on every computer.

All 18 checkpoint images matched the regressed core, as did the complete PCM stream, separately for MAME and Nuked. State and rewind continuations match uninterrupted video/PCM. The old pre-cache core (`5353f25`) was also checked for diagnosis: around 220 fps in this scene, showing that the large drop came from the cache integration rather than existing game complexity.

Native Windows, Nuked + rewind, the same authentic-BIOS carrier scene: **45.24 → 130.28 fps**; p95 frame processing **37.25 → 7.97 ms**, maximum **52.14 → 11.14 ms**. Complete PCM and final image hashes match the preceding Windows DLL and the Linux runs. The substitute-loader Windows run also reaches first-level gameplay and passes state/rewind future checks.

## Regression coverage

- New original `cached_literal_write_loop` fixture: repeatedly update a cached ROM-backed literal, compare interpreter/JIT registers, cycles and memory, verify backing ROM is unchanged and that unrelated translations are not continually rebuilt.
- New original `cached_future_instruction_write` fixture: modify a resident cached instruction in a later line of the currently compiled block; both backends must execute the new opcode. This guards against fixing performance by simply disabling instruction invalidation.
- The new literal-write regression test fails against an isolated build of `0967ed8` at its excessive-translation assertion, and passes with this fix.
- All ten standalone 32X component tests pass on Linux and natively on Windows.
- Existing same-line self-modifying code, private master/slave caches, replacement, TAS, IRQ, state and nested-execution fixtures remain enabled.
- `tests/sega32x_cache_tests.py` verifies original generated ROM execution, CE switching and exact state replay.
- Doom (Japan, USA), 59.9227 Hz, first-level scene; Darxide (Europe), 49.7015 Hz, flight HUD: baseline/fixed final video and full PCM hashes match. Save/rewind future checks pass. Doom measured 382.68 → 388.51 fps; alternating Darxide pairs measured 135.90 → 130.66 and 132.64 → 135.21 fps, showing run-to-run variation rather than a repeatable slowdown.

- WWF Raw wrestling continuations with authentic BIOS and substitute loader: pre/post image and PCM hashes match; state/rewind continuation checks pass. The original missing-graphics fix remains in place.
- Night Trap CD+32X state/rewind checks pass, including the legacy state with a 4 MiB RAM cartridge.

Local uncommitted outputs and frame-time CSVs are in `build/afterburner-cache/`. No commercial ROMs, BIOS files or game states are repository assets.

Windows release binaries were installed in `testbuild` and all 525 package manifest entries verified. Existing user settings and saves were retained. No release/version bump was requested.
