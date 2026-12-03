# Whole-codebase audit — 2026-12-03

Baseline: `9c4be7c`. Completed a repository-wide audit pass: 148 frontend/library
translation units (90 under `src/`) and 145 prepared native-core translation
units, including the applied Genesis Plus GX patches. Clang completed all 293
units without analyzer errors. Its 110 warnings include duplicate header
warnings, ownership assumptions and unused values; they are not 110 confirmed bugs.

This is static analysis plus targeted source review and execution, **not** a
claim that every line, game, graphics driver or hardware timing is proven correct.
No Daybreak or external security-analysis service was used.

## Confirmed defects fixed

1. **CHD/FLAC short reads.** `flac_decoder_decode_interleaved` accepted a positive
   short read as a complete block and copied uninitialized sample tails. It now
   requires exactly the requested number of frames. An original 16-frame stereo
   FLAC fixture previously accepted a 17-frame request; it now rejects it. Exact
   16-frame PCM and byte-swapped output remain correct.
2. **Achievement callback lifetime.** rcheevos could reuse a freed load operation
   after failure to retain a session response, or when a late error response
   arrived after an earlier load failure. The callbacks now check abortion before
   reporting an error and do not queue activation after allocation failure.
   All three paths reproduced use-after-free under sanitizers before the fix;
   the same isolated fixtures pass afterward. No real account/server is used.
3. **MegaLD damaged playback state.** An invalid saved playback speed could leave
   the skip divisor zero. The native restore path now validates mode, speed and
   direction **before** changing media or player state. The preceding player
   reproduces division by zero for speed 8; the validator rejects it. All legal
   command combinations are accepted. Snapshot layout and compatibility ID stay
   unchanged; normal snapshots/rewind and disc-side behavior are retained.
4. **Tremor first-order floor.** The paired coefficient fast path accessed
   coefficients 1 and 2 even when a floor had only one coefficient. The odd
   trailing-coefficient path now handles that case without the initial pair.
   The higher-order path is unchanged. The address-sanitized fixture passes for
   orders 1–16; orders 2–16 retain fingerprint `f2b34944` from the preceding code.
5. **MP3 index allocation failure.** minimp3 increased index capacity before a
   successful reallocation. Retrying after failure could index a null or
   undersized buffer. Capacity is committed only after allocation succeeds, with
   growth overflow checked. Fixtures cover failed first allocation and failed
   growth, followed by successful retries, under ASan/UBSan.

The three decoder fixes are maintained as ordered native patches with build
receipts. rcheevos provenance records its local callback fixes. No extra runtime
logging, polling, disk writes, caches or retained frame data were introduced.

## Coverage ledger

| Subsystem | Review and checks | Result / boundary |
| --- | --- | --- |
| Host, loading, session ownership | Clang; load/unload, worker/core ownership and shutdown review; core/session integration | Passed; no new session-lifecycle defect confirmed |
| Saves, rewind, movies, TAS | Two preceding focused audits plus Clang; movie/TAS/session/frame-back/reset/rewind tests; movie tape under ASan/UBSan | Passed; previous bounded snapshot and shared-history fixes retained |
| Audio, MP3, recording | Audio worker shutdown/queues and recorder lifetime review; audio queue/output, video recording, rewind PCM tests; decoder fixtures | Five-path media/error checks above; valid user-disc PCM unchanged |
| Input, topology, Pico windows | Input and controller integration; Pico async generation/cancellation, visible-only page timer and image lifetime reviewed | Passed; no new per-frame scan or hidden-window repaint loop added |
| UI, shaders, localization, OSD | Clang; shader limits/target reuse and native-dialog ownership reviewed; UI/OSD/shader-preset/localization tests | Passed in Linux test environment; no Windows visual automation or GPU-driver certification |
| Debugger, trace, coverage, memory | Ring/queue limits, timer demand and snapshot lifetimes reviewed; trace/coverage/memory/register/exceptions/session tests | Passed; debug-project parser additionally ASan/UBSan checked |
| Lua runtime, panels, storage, examples | Storage lifetime/limits/cancellation and callback ownership reviewed; window/panel tests; real-core runtime plus examples | Passed on MD, SMS, SG-1000, GG, GG Link, 32X, Firecore, CD and CD+32X |
| Network, transfer, rollback | Queue/token cancellation and linked-state rollback reviewed; packet/transport/quality/transfer/rollback tests | Passed; transfer tests additionally ASan/UBSan checked; no WAN/NAT claim |
| Achievements and HTTP | Response/image limits, generation cancellation, cache worker review; client/load/rollback tests and failure injection | Callback lifetime defects fixed; no live account/network calls |
| Updater, archives, paths, packaging | Streaming limits, cancellation/join, atomic install and paths reviewed; archive/installer/patch tests | Passed; Windows Release cross-build and final testbuild deployment |
| 32X SH-2/bus/video/PWM | All compiled native units analyzed; 9 component tests with ASan/UBSan; real-core integration | Passed; sanitizer component build uses interpreter, not DRC-generated machine code |
| MegaLD | Media bounds/ZIP64/cache worker and player reviewed; 9 media tests, player sanitizer test, real MMI host checks | Fixed playback-state validation; Hi-Roller Battle (J) and Pyramid Patrol (U) passed without copying images |
| Pico/Copera/Firecore/special cartridges | Applied native code analyzed; Copera chip sanitizer tests, Firecore/controller integration, extra mapper fixtures | Passed; not a new complete commercial ROM collection audit |
| GPX patch stack and libraries | 145 compiled native units analyzed; 15 additional generated-ROM Python suites | Passed after correcting two stale test ABI expectations; decoder defects fixed |
| Scripts and shipped data | 35 Python files compiled in memory, 5 shell scripts syntax-checked, 462 tracked non-fixture JSON files parsed | Passed; no bytecode/cache files written into source directories |

## Validation

- Linux Release build succeeded. Final CTest: **72/72 passed** (65.09 seconds).
- Native 32X component ASan/UBSan: **9/9 passed**.
- MegaLD media tests: **9/9 passed**, including random access, concurrent streams
  and bounded malformed-container cases. Player register/seek/step/mix/state
  validation fixture passed with ASan/UBSan.
- Additional generated-ROM checks passed: CD32X RAM cart; GG/MD Link;
  Sega CD IRQ synchronization; 32X HINT; SG state video; SGDK mapper;
  Codemasters; IrataHack; HiCom/Hwasung; Korean aliases; SMS region/status;
  sprite ownership; UMKT tracks. Codemasters/Irata initially failed only stale
  compatibility-string expectations, which now include the existing reset-phase
  suffix; their hardware checks passed before that test-only correction.
- ASan/UBSan passed for movie tape, debug project, network files, ROM patches,
  cheat import, Copera chips, achievement client and its callback failure fixtures.
- Full Lua runtime/examples passed normally with both core modules. A full ASan
  Lua run is **not claimed**: Qt's required `RTLD_DEEPBIND` peer loading is rejected
  by ASan. Production loading/isolation was not weakened to make a test pass.
- `tests/native_media_tests.py --source build/deps/genesis-plus-gx-32x-linux
  --sanitize` passed. Tremor is address-sanitized only: inherited fixed-point
  shifts/overflow trigger UBSan on coefficient fixtures in both old and new code.
  This audit does not claim that all legacy decoder arithmetic is UBSan-clean.
- Windows Release application/updater and both native core DLLs built successfully.
  Windows UI/manual operation remains the user's check; no app was launched there.

## User-disc comparison and resource impact

Same automatic region, BIOS source, 3600 input frames, Start presses and image
checkpoints (300/1800/3600), separate temporary save roots for every run. Games
were read where they already reside. Terminator (Virgin), Sonic CD (Sega) and
Corpse Killer (Digital Pictures) provide different developers and PAL/NTSC plus
CD+32X coverage. These are boot/title/attract sequences, not full playthroughs.
Every run also saved/restored a state and a rewind snapshot.

| Game / medium | Actual refresh | Before | After | Output |
| --- | --- | --- | --- | --- |
| The Terminator (USA), CHD | 59.922743 Hz | 2.885 s | 2.836 s | Identical PCM SHA-256 and 3 images |
| Sonic CD (Europe), CUE/BIN | 49.701459 Hz | 3.507 s | 3.377 s | Identical PCM SHA-256 and 3 images |
| Corpse Killer (USA), Sega CD + 32X | 59.922743 Hz | 9.278 s | 9.413 s | Identical PCM SHA-256 and 3 images |

Times are uncapped full-output batch wall time including startup/media access,
not a statistically isolated microbenchmark or Windows device-latency result.
No material slowdown appeared. PCM hashes and all nine checkpoint images match.
Most fixes run only on load/restore/error paths; the Tremor first-order guard
runs in its existing floor decoder. None adds allocations to steady emulation,
per-frame history, persistent caches or new disk writes.

## Other analyzer dispositions and limits

- Qt parent-owned actions/layouts and queued-call wrappers explain its reported
  UI ownership leaks. MainWindow constructs netplay before normal destruction;
  the analyzer's null-destructor path does not model that constructor invariant.
- Sega CD GFX switch covers all values of its two-bit mask. DRC translation error
  handling leaves through its active longjmp guard. Their warnings were not
  evidence of a reproduced game defect.
- Vendored Dreamcast GDI/Jaguar CD hashing paths are not used by supported systems;
  Sega CD hashing supplies the project's custom reader. The standalone libchdr
  `chd_read_header` API also has analyzer warnings but no callers in this build's
  game-loading path. These were not silently labelled fixed.
- Parser scratch-allocation/counting passes, Lua error unwinding and initialized
  codec invariants account for several remaining warnings. Unused stores and
  pointer-array sizeof diagnostics were not changed solely to silence Clang.
- This pass is not exhaustive malformed-file fuzzing, physical-hardware accuracy
  verification, multi-hour leak testing, Windows UI testing or an audit of every
  optional upstream subsystem. No unsupported-platform emulation was added.

Detailed before/after repro, analyzer, build and test logs are retained under
ignored `build/full-audit/`; one-off sanitizer builds/probe binaries are cleaned
at completion. User ROMs, BIOS files, settings and saves are untouched.

## Deployment

Windows testbuild installed successfully; staged/deployed hashes matched for the
application, updater and both core DLLs. No release/version change was made.

- `KegaRefusion.exe`: `82271e2a67faebf0d607809c67b132d9dcca150afea81e723c7c4cd4965fdb2c`
- `KegaRefusionUpdater.exe`: `5e250fdabac9a824fc9f7b5dffa3bf5fbf43cb8982305e6755dfd3c501a0a6c2`
- `cores/genesis_plus_gx_libretro.dll`: `fae59f0a896e8b1deb7d240b54634f15713d2ad81764de86fe92d501cf15cd1f`
- `cores/genesis_plus_gx_libretro_linkpeer.dll`: `fae59f0a896e8b1deb7d240b54634f15713d2ad81764de86fe92d501cf15cd1f`

Removed 500.3 MiB of one-off sanitizer/probe builds; kept
normal incremental builds, small evidence logs and all user data.
