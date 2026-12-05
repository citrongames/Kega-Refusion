# Sega CD soft reset — 2026-12-05

## Confirmed defect and fix

`Sing!! Sega Game Music Presented by B. B. Queens (Japan)` crashed after an
in-game soft reset. This reproduced in the Linux core independently of the Qt
window or audio output, after 3,600 frames and Start pulses reaching the included
platform game. Reset during early BIOS startup did not reproduce it.

The Sub CPU was idle on a communication-register poll when BIOS asserted
RESET/BUSREQ to reload its program. A later mailbox write cleared **all** of
`s68k.stopped`, including the hardware HALT bit. The Sub CPU then executed memory
while BIOS was replacing its program. Its interrupt routine changed under it;
an RTS consumed an exception stack as a return address (`$20140000`). Eventually
it called `$FF035A`, where direct instruction fetch had no memory backing, causing
the native crash. Keeping HALT asserted fixes the original cause, rather than
adding a game-specific exception or hiding the invalid fetch.

The common fix clears only polling-idle bits, preserving the low STOP/HALT/DTACK
bits. It covers both mailbox directions and the equivalent CDC DMA and graphics
completion wakeups. Both Sega CD and CD+32X use these paths. There is no new
per-frame work, allocation, buffer, disk I/O or native-state field.

CD execution IDs gain `-scd-idle-v1` for recordings and netplay. The native state
layout is unchanged; old state readers and advisory recording-version handling
are retained. Other systems' execution IDs are unchanged.

## Regression fixture

Extended `tests/scd_irq_sync_tests.py`, reusing its original generated Mode 1
cartridge and Sub CPU program. No commercial BIOS or ROM is included.

- Enter real mailbox polling, assert RESET or BUSREQ, and perform byte/word writes.
  Neither the ordinary CD runner nor the CD+32X runner may advance the held CPU.
- CDC/GFX completion and reverse mailbox writes preserve STOP, HALT and DTACK
  while still waking an ordinary polling idle.
- Previous IRQ synchronization, RTE boundary and external SR tests still pass.
- Previous core: **3/20** new polling-stop cases pass; fixed core: **20/20** pass.

```sh
python3 tests/scd_irq_sync_tests.py \
  --core build/linux/core/genesis_plus_gx_libretro.so
```

## Visible reset transition

Inspected pre-reset and post-reset frames in Sing, Sonic CD (Europe), The
Terminator (USA), Shining Force CD (Japan), and Night Trap (USA, CD+32X).
The first reset frame can still contain the top of the previous picture;
Sonic CD PAL retains its old scene for more than 60 frames. The unmodified
Genesis Plus GX implementation shows the same Sonic behavior. PicoDrive instead
resets the VDP in `PicoReset()` and therefore blanks the picture earlier.

This visual transition is separate from the Sing crash. The Sega
[Genesis Software Manual](https://nemesis.hacking-cult.org/MegaDrive/Documentation/GenesisSoftwareManual.pdf#page=180)
explicitly states that Reset resets the CPU but not the VDP. The existing soft
reset behavior is retained: BIOS/game software controls display clearing. No
forced video reset, artificial black overlay or emulated-time skipping was added.

Measured reset calls were microseconds, not a blocking wait. These measurements
are from the core/host probe, not Windows GUI latency measurements.

## Real discs and speed

Final-core reset/replay checks passed on Sing (Japan), Sonic CD (Europe),
The Terminator (USA), Shining Force CD (Japan), and Night Trap (USA, CD+32X).
Each run warms up for 3,600 frames, resets, runs 600 frames, restores the pre-reset
state, and repeats that reset once. Video/PCM/final-state sequences match within
each game. The temporary probe retained an obsolete `repeats: 4` label from its
source utility; these targeted runs actually used **one replay**.

Paired headless performance runs: 9,000 frames per run, three pairs, alternating
before/after order. No build or other emulator workload ran during measurement.
Numbers are median emulated frames/second without a speed limiter, including
video/audio generation and probe hashing, not Windows presentation FPS.

| Game / exercised sequence | Actual rate | Before | After |
| --- | ---: | ---: | ---: |
| Sonic CD Europe — boot/title and gameplay demo | 49.701459 Hz | 1136.0 | 1156.7 |
| The Terminator USA — boot/intro/title | 59.922743 Hz | 1440.4 | 1464.5 |
| Night Trap USA CD+32X — boot/intro FMV | 59.922743 Hz | 327.0 | 327.2 |

No measured throughput regression; small positive differences are not claimed
as an optimization. All six runs per game produced identical complete PCM hashes
and identical final frame hashes. Separate ordinary-cartridge checks on Sonic
MD NTSC (59.922743 Hz) and Aladdin SMS PAL (49.701459 Hz), 2,400 frames each,
also matched the previous core's PCM and final frame.

## Evidence and scope

Local evidence is under ignored `build/cd-soft-reset/`: crash stacks, short
instruction diagnostics, before/after fixture JSON, reset images, replay hashes
and paired benchmark results. Diagnostic core instrumentation was removed before
building the final core. User disc images were read in place and all verification
used temporary save directories.

Windows GUI testing is left to the user; no running Windows emulator is closed
or launched by the verification. This is representative CD testing, not a claim
that every disc or BIOS revision was tested.

Windows core and link-peer DLLs were rebuilt and installed in testbuild with the
standard packager; both installed hashes match the package manifest and stage.
