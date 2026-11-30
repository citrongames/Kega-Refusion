# 68000 exception breaks — verification

2026-11-30; baseline: `c94d229`. This changes debugger observation, not CPU
exception behavior, cycle counts or native save-state/recording layouts.

## Focused checks

- `debug_exception_tests`: generated original 128 KiB MD ROM, no game ROMs.
  Native address-error (3), illegal-instruction (4), and F-line (11) stops all
  passed. Each stops with the CPU at the handler before its first instruction.
- The F-line fixture executes `JSR $331E.W` at `$13EBA`, fetches `$FD84` at
  `$331E`, and selects handler `$4572`. The frozen ring contains exactly 128
  commands after wrapping, including the call and highlighted fault address.
- VBlank and ordinary `TRAP #0` execute without debugger stops. Off by default:
  no instruction rows or exception stops.
- Continuing after all three fault types yields byte-identical serialized state,
  framebuffer and audio to execution without exception observation. Disabling,
  resuming and unloading retain the frozen trace. A power cycle with observation
  armed reattaches history to the reloaded core.
- The EmulationSession check verifies the actual pause/mailbox path: the trace
  notification arrives unsolicited on a fault, without polling Refresh, and
  remains available after disabling the option and resuming.
- `debug_trace_host_tests`: existing capture, disassembly, reset/state/power,
  retained trace after unload and selected Game Gear link-peer tracing passed.
- `trace_view_tests` (Qt offscreen): default-off checkbox, acknowledged toggle,
  vector/addresses, highlighted fault row, unchanged-snapshot model reuse passed.
- Linux application and Windows Release application/core compile successfully.
  The stripped EXE and both matching core DLLs were installed in Windows
  `testbuild` and verified by SHA-256, together with the English translation.
  No Windows UI control or module injection was used. The user's Windows visual
  check is separate from these automated checks.

Run the focused tests with:

```sh
cmake --build build/linux --target debug_exception_tests debug_trace_host_tests trace_view_tests -j2
build/linux/bin/debug_exception_tests build/linux/core/genesis_plus_gx_libretro.so
build/linux/bin/debug_trace_host_tests build/linux/core/genesis_plus_gx_libretro.so
QT_QPA_PLATFORM=offscreen build/linux/bin/trace_view_tests
```

## Throughput

WSL/Linux Release, MAME YM2612; one fixed host CPU, 180 warmup frames followed by
3600 scripted frames per run. The same host executable loads the preceding and
new native cores. `normal` renders and captures audio every frame; `fast`
renders once per 32 frames and omits host audio capture. These are **unpaced
throughput**, not the game's displayed frame rate, and exclude the GUI/audio
device. Scenes cover the scripted boot/title/start and right/action gameplay
sequence in Sonic 2 and Mega Bomberman (different developers and regions).

Baseline/off columns are medians of five alternating runs; armed is the midpoint
of two runs. Extra off samples resolve occasional host scheduling outliers.
State, picture and audio hashes and actual refresh rates match across every
baseline/off/armed run for each game/mode.

| Game | Mode | Previous FPS | New, off | Off change | Armed FPS | Armed vs off |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Sonic 2 (NTSC, 59.923 Hz) | normal | 1912.2 | 1890.0 | -1.16% | 1384.7 | -26.73% |
| Sonic 2 (NTSC, 59.923 Hz) | fast | 2940.1 | 2945.6 | +0.18% | 1942.1 | -34.07% |
| Mega Bomberman (PAL, 49.701 Hz) | normal | 2024.2 | 2005.5 | -0.92% | 1462.2 | -27.09% |
| Mega Bomberman (PAL, 49.701 Hz) | fast | 2935.5 | 2923.2 | -0.42% | 1868.6 | -36.08% |

Disabled results are within about 1.2% of the baseline, with no measurable
systematic slowdown outside run variation. Armed history is not free: it lowers
the unpaced ceiling by about 27% with rendering and 34–36% in fast mode, while
remaining well above native 50/60 Hz on this host. The initial callback-based
implementation lost 44–57%; direct bounded storage removes the unnecessary host
callback and record copy per instruction.

## Boundaries

The storage uses the existing trace format and captures actual fetched opcodes
plus bounded, side-effect-free mapped tail bytes. Decoding happens only for
display, cached for a frozen incident. Preview frames are detached from history;
reset/state changes clear the recent ring. The ring does not grow or write to disk.

This fixture exercises the main 68000; sub-68000 uses the same exception hook
and independent ring, but this task does not claim a separate commercial Sega CD
fault reproduction. Ordinary instruction/event trace APIs remain available;
the optional direct recent-history entry point is capability-checked. Old cores
without it leave exception breaks unavailable. SH-2/Z80 exceptions, ordinary
interrupt breaks and trace-file export of frozen incidents are outside this
first version.
