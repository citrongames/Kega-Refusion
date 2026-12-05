# Space Ace Demo and Surgical Strike CD+32X — 2026-12-05

Baseline: `3ab679c`. Images read in place under `G:/SEGACD`; isolated test saves.
No user image, BIOS, setting or battery file was modified.

## Space Ace (USA) (Demo): black screen after Start

Reproduced with Start held for four frames at frame 1800, during the introduction.
Without that press, the intro animation plays. After it, the picture goes black.

Compared independent implementations with the same image and input:

- Kega Refusion: 18,000 frames at 59.922743 Hz; black after Start.
- PicoDrive libretro `1890c2932234c9d30f4cd3851d02228baae8f09e`: 18,000 frames;
  black after Start, too.
- ares 148-android, MicroNut99 fork `30bb7007660d86b42e0f2122ca487a6c3363ec21`:
  9,000 frames in NTSC-U CD mode; black after Start, too. This is the existing
  independent ares harness, not a separately tested stock desktop release.

Read-only debugger snapshots explain the transition. Before Start, the sub-CPU
streams the intro from LBA 91. After Start, its scene-selection path at `$825A`
calls `$83FE`, which starts reading a scene header at LBA `$0F9E` (3998).
The first two sectors of that requested scene (3998 and 3999) contain entirely
zero user data. The ISO directory's `STREAM.DAT` starts at LBA 91 and contains
6,293,504 bytes (3073 sectors), ending before LBA 3164. The whole image has only
4298 sectors. This is a transition to missing scene content in the demo.

The main 68000 waits for the sub-CPU handshake around `$FF20E8`; the sub-CPU
remains in its stream-fill/read wait around `$9384..$93A8`. Snapshots at frames
2400 and 3600 retain the same requested LBA; the screen remains black through
frame 18000. Emulator execution itself continues.

No core workaround is appropriate for this image. Allow the demonstration to
play without skipping it with Start. No claim is made that this demo includes
a playable full-game path or that its broken transition was intentional.

Evidence: `build/space-surgical/space-auto.*`, `space-start1800.*`, `space-dump.*`,
`pico-space.*`, `pico-start1800.*`, `ares-space.*`. Diagnostic memory dumps and
screenshots are ignored build artifacts, not repository assets.

## Surgical Strike (Brazil) (Sega CD 32X): auto-detection

The image declares `SEGA GENESIS`, so the standard 32X header check misses it.
It uses The Code Monkeys' loader, not the Digital Pictures loader already
recognized for Slam City. Forcing 32X connects correctly and plays the intro.

A loose MARS check would be wrong: ordinary Europe, USA and USA Alt CD editions
also query `$A130EC` and compare against `MARS` in their initial program.
Their common engine can offer an optional 32X prompt. Therefore neither the
presence of that query nor a `32X` string establishes a hardware requirement.

The shared detector now follows a validated Sub Program load/decode sequence:

1. Read the one header-declared Sub Program sector.
2. Recognize the bounded loader and its byte-XOR/rotate/add decoder, obtaining
   the payload LBA and key from its instructions.
3. Read/decode only the first nine payload sectors (18 KiB).
4. Recognize the mandatory missing-32X modal: check the hardware result `3332`
   at `$FF801A`, skip the error when present, otherwise set a stack flag that
   prevents Start from dismissing the modal. In this disc that code is at
   sub-CPU `$9E3E`; its Start loop is `$9EAE..$9EC2`.

The ordinary CD editions take a different, dismissible path and stay CD.
The recognizer uses no game/image filename, title, product code or hash, and
never rewrites guest code. It recognizes this validated loader layout; it is
not a general proof for every future executable or altered engine layout.

The frontend and native core share the detector. Reads are bounded to 20 KiB
only for this recognized loader (2 KiB for other nonstandard candidates).
The payload buffer is fixed, local to inspection; native detection is cached
until unmount. There is no per-frame work, file output, unbounded allocation,
whole-image scan or change to emulation timing/state formats.

### Verification

All five Surgical Strike editions ran for 6000 frames each:

| Image | Auto hardware | Actual refresh |
| --- | --- | --- |
| Brazil CD+32X | CD+32X; intro plays | 59.922743 Hz |
| Europe | CD, no 32X | 49.701459 Hz |
| Japan | CD, no 32X | 59.922743 Hz |
| USA | CD, no 32X | 59.922743 Hz |
| USA Alt | CD, no 32X | 59.922743 Hz |

Brazil's entire PCM stream and final frame are byte-identical to the preceding
core's forced-32X run. This checks startup/intro, not a complete playthrough.

All eight restored Slam City discs were rechecked at 2400 frames: four CD+32X
and four ordinary CD editions select the expected hardware, with complete PCM
and final-frame hashes matching the preceding detector. Evidence: `slam-recheck.json`.

Generated original ISO/CUE fixtures cover both loader families, relocation,
changed key/LBA/addresses, optional and dismissible paths, wrong keys, truncated
payloads, incorrect targets and repeated positive/negative mounts. A short-read
case caught the native CD reader's byte-count contract; the boot callback now
rejects incomplete reads explicitly. All fixtures and existing CD BIOS,
transport, state and BRAM tests pass.

Evidence: `build/space-surgical/generated-tests.log`, `real-discs.json`,
`surgical-*.json/.png`, and Linux/Windows build logs. CHD uses the existing
native decoded-sector path; these real-disc runs use CUE/BIN, not CHD.
