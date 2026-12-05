# Slam City CD+32X auto-detection audit — 2026-12-05

## Cause

All four USA CD+32X discs declare `SEGA GENESIS` at user-data offset `$100`,
not `SEGA 32X`. The frontend `DiscMedia::headerNeeds32x()` and native
`kegarefusion_load_32x()` recognize the latter header. Consequently Auto leaves
32X disconnected. This is not a failure of 32X execution or the preceding CD
soft-reset fix.

## Per-disc verification

Current core: commit `a70d589`. Each image was read in place with isolated saves,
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

A follow-up fix can recognize this validated CD+32X loader in addition to the
standard console header. Keep the read bounded to the boot area, support raw
and cooked sectors and the core's decoded CHD path, and retain an ordinary-CD
negative fixture. Do not scan entire discs for loose `MARS` strings or infer
hardware from user filenames. The matched loader is a known format signature,
not a universal proof that every arbitrary CD referencing MARS requires 32X.

No emulator code or image was modified for this investigation. For the current
build, choose **32X: Connected**, then reopen the image or power-reset it.
Local evidence: ignored `build/slam-city-detection/` (header inventory, all eight
run reports and screenshots). The temporary probe only exposes the existing
host expansion setting; no game patches or RAM cartridges were used.
