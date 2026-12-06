# Mega Wipe 32X launch audit

Date: 2026-12-06. Investigation only; no runtime/core change or Windows build.

## Files and launch contract

The supplied Recalbox package contains a 4 MiB cartridge, a valid single-track
MODE1/2048 CUE and a 32 KiB ISO. The ISO has a SEGADISCSYSTEM header, but all bytes
from 0x200 onward and its boot-program descriptor fields are zero. It cannot boot
the game on its own. Opening the CUE in the current frontend starts disc boot,
without loading the sibling cartridge, and reproduces the BIOS music player.

The local LISEZMOI.txt describes cartridge execution with Mega-CD assisting engine
and weapon audio, mini-map, sprites and city lights. Its fallback cartridge mode
omits those graphics and moves sound mixing to 32X. The empty ISO is an attachment/
launch aid in this package, not game storage. PicoDrive documents selecting a CUE
with a same-stem cartridge for Mode 1: https://github.com/notaz/picodrive#using-msu-md32x-and-mode-1-on-segamega-cd
This cartridge boot mode is distinct from the CUE sector type MODE1/2048.

## Independent header problem

The package cartridge contains bytes 53 56 A6 38 at 0x1C8. Our existing MD cartridge
initializer interprets SV as SVP hardware and calls svp_init(). This allocates its
state inside cart.rom + 0x200000 and remaps RAM, corrupting this game's cartridge
layout. The package README explicitly says SVP is not used in this edition.

The separately supplied `Mega Wipe 32X alone.32x` has spaces in this header area,
but it is not merely the same file with four corrected bytes: 2,827,512 byte
positions differ, although both files are 4,194,304 bytes. User confirms that
standalone build works; no claim of an independently completed playthrough.

## Verification

Current Linux real-core probe, isolated data/BIOS imports, original files read-only:

- CUE, 400 frames: BIOS music player reproduced.
- Package cartridge, Auto, 1200 frames: broken purple skyline.
- Package cartridge, forced CD, 2400 frames with Start pulses at 120/240/480:
  the same broken skyline.
- Diagnostic copy, only 0x1C8..0x1CB replaced with spaces, forced CD, identical
  2400-frame input: complete title screen, including PRESS START.
- Diagnostic copy, forced CD, Start at frame 1800, 2400 frames: NEOPOLIS / 3 LAPS
  race-opening scene. This is launch evidence, not full audio/gameplay validation.

Probe gained `--cd-connected`, using the existing host setting, so attachment can
be tested without enabling an unrelated RAM cartridge. No shipping runtime code
was changed. Outputs are ignored under build/verification/megawipe32. The
modified diagnostic ROM was removed after testing; no ROM/patch is committed.

SHA-256:

- Package cartridge: 7377c83248b3bd9b34abf70cecb703fca802a7aa95d1f1fde9e12a95bf1ecd46
- Standalone cartridge: dbbf9f0449a561852d54f9554edd530ff16e45b68bf7b10efe36a10f54b584e7
- ISO: 582a976f30e8af2aec2d3532b2bcf03c6aee1610e85107f44e689486d1386566

## Follow-up

A complete solution needs both safe cartridge-plus-disc launch routing and
resolution of the contradictory SVP header. Prefer an author-corrected ROM;
any general core detection change must preserve legitimate SVP software and be
validated separately. Do not silently interpret every adjacent cartridge as a
replacement for an otherwise valid bootable disc. No compatibility patch or
automatic launch behavior has been installed by this investigation.
