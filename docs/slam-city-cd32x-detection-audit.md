# Slam City CD+32X auto-detection audit — 2026-12-05

## Cause

All four USA CD+32X discs declare `SEGA GENESIS` at user-data offset `$100`,
not `SEGA 32X`. The frontend `DiscMedia::headerNeeds32x()` and native
`kegarefusion_load_32x()` recognize the latter header. Consequently Auto leaves
32X disconnected. This is not a failure of 32X execution or the preceding CD
soft-reset fix.

## Original investigation: per-disc verification

Baseline core: commit `a70d589`. Each image was read in place with isolated saves,
at 59.922743 Hz, using the same Start input and 2,400-frame run.

| Disc | Auto | 32X Connected |
| --- | --- | --- |
| 1 — Fingers | Requests a 32X | Fingers title/menu |
| 2 — Juice | Requests a 32X | Juice title/menu |
| 3 — Mad Dog | Requests a 32X | Mad Dog title/menu |
| 4 — Smash | Requests a 32X | Smash title/menu |

These are startup checks, not complete gameplay runs.

## Distinguishing the two editions

The four 32X discs share product code `GM T-16204F-00`. Their boot region contains
`MARSCODE.BIN` at logical offset `$11B5` and `SUBTL32X.BIN` at `$11C2`.
Their `$1000..$17FF` loader bytes are identical across all four discs.

Also inspected the headers and first 64 KiB of the ordinary CD editions:
USA/Brazil RE-1 discs 1–3 and USA/Brazil disc 4. All declare `SEGA GENESIS`,
but use product code `GM T-162035-00` and lack both loader names in that region.
This is a header/content comparison only, not a runtime test of those editions.

## Implemented fix and verification

A shared detector now recognizes the executable Digital Pictures CD+32X loader
in both frontend inspection and the native core, in addition to the standard
`SEGA 32X` header. It follows the header-declared Sub Program offset and checks
two PC-relative file lookups, their referenced `MARSCODE.BIN` / `SUBTL32X.BIN`
names, matching lookup/read routines and load destinations `$0C0000` / `$0C0800`.
Disc filenames, game titles, product codes and content hashes are not detection
inputs. This recognizes this loader family, not arbitrary future CD+32X code.

Reads are bounded to one additional 2 KiB boot sector per inspection/mount,
with file/track bounds checks. Native results are cached until unmount; no work
is added to the per-frame path. The native decoded-sector reader covers CUE,
ISO and CHD; real CHD content was not exercised in this check. Existing CPU,
video, audio, timing and state formats are unchanged.

All eight real images were read in place, with isolated saves, in **Auto** at
59.922743 Hz for 2,400 frames each:

| Disc | CD+32X edition | Ordinary CD edition |
| --- | --- | --- |
| 1 — Fingers | 32X active; title/menu | 32X inactive |
| 2 — Juice | 32X active; title/menu | 32X inactive |
| 3 — Mad Dog | 32X active; title/menu | 32X inactive |
| 4 — Smash | 32X active; title/menu | 32X inactive |

For every CD+32X disc, the entire run's PCM hash and final frame hash exactly
match the pre-fix **Connected** baseline. These are startup/menu checks, not
complete gameplay or disc-swap playthroughs.

Generated original fixtures in `cd_tests` cover cooked ISO and raw CUE,
relocated code/references and Sub Program offsets, bare strings without code,
wrong destinations/call targets, truncated data, out-of-bounds references and
repeated positive/negative mounts to catch stale detection. All passed, as did
the existing Sega CD BIOS, transport, state and BRAM integration tests.

Local evidence: ignored `build/slam-city-detection/` contains the baseline;
`fix/` contains generated-test/build logs, eight run reports/screenshots and
`real-discs.json`. No user images were copied or modified, and no commercial
ROM/loader bytes are included in the repository. Windows Release binaries were
built for the final testbuild deployment.

Follow-up: [The Code Monkeys loader and Space Ace demo audit](space-ace-demo-surgical-strike-audit.md) extends detection without changing the eight Slam City results.
