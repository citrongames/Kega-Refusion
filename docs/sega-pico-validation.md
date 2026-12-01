# Sega Pico integration — verification

Date: 2026-12-01. Baseline: core built before the Pico implementation, preserved
from the working tree at `f7851ea`. This is representative integration coverage,
not a claim that the entire 452-ROM collection was played through.

## Architecture and deterministic state

The existing 68000, VDP, PSG, libretro session and audio output remain shared.
Pico adds its own devices only when loaded. There is no second PicoDrive core.
Its explicit little-endian device state is 2048 bytes; no pointers, images or zone
maps enter the state. The original software fixtures check:

- Raw pen/page/button registers, ADPCM FIFO IRQ3, Pico horizontal IRQ5 (not MD IRQ4).
- Safe debugger reads leave state unchanged; Pico exposes only its actual 68000 CPU.
- Save/load and replay have identical native state and PCM; skipping video/audio
  delivery does not change device execution.
- Real MovieSession recording, rewind to frame 20, replacement of the remaining
  input and replay reproduce the same state and audio.
- All 12 accessory transports, the keyboard, two mouse protocols and voice queues
  preserve handshake state and audio across restore (16 fixture configurations).
- Switching back to an ordinary MD cartridge clears Pico identity and restores
  the normal CPU/channel list, without residual Pico state affecting execution.
- Lua canonical input and one-shot page/voice/relative input semantics.

`pico_netplay_tests` uses two independent emulator processes and the real lobby,
not just serialization helpers. Client joins as spectator, becomes Player 1,
controls pen/page, then continues after save/load and rewind. The ordinary MD
lobby regression test also passes. Pico uses 39 bytes per active GGPO participant
and retains the existing 224-byte aggregate input bound. Five sending participants
including the host fit; additional people can spectate. Ordinary input stays 7 bytes.

## Actual cartridges observed

All selected cartridges ran NTSC at 59.922743 Hz. These are the observed scenes,
not assertions of complete-game compatibility:

| Game | Observed scene / check |
| --- | --- |
| Tails and the Music Maker (USA) | Walking among trees; 900 frames, exact state/PCM restore. |
| Sonic The Hedgehog’s Gameworld (Japan) | Mini-game selection; 900 frames, exact restore. |
| Keyboard Pico — Kantan Waku Waku Keyboard (Japan) | Page 1 typing exercise; keyboard profile, exact restore. |
| Pet to Issho ni Tanoshiku Asobo — Pasokon Pico (Japan) | Room and pointer scene; mouse/keyboard profile, exact restore. |
| Yukai na Mori no Packet (Japan) | Word prompt with boy/animals; voice profile, exact restore. |
| Cooking Pico — Minna to Issho ni Hajimete Cooking! (Japan) | Kitchen activity; accessory profile, exact restore. |
| Anpanman no Hajimete Mouse Pico (Japan) | Long startup proceeds to mouse/double-click tutorial by 7200 frames. Mouse input advances to drawing; 60-frame input replay after restore matches native state, video and PCM. |

These runs found and fixed the general Pico port mapping order after cartridge
reset and the Pico-specific horizontal interrupt routing. The Anpanman startup
was simply longer than the initial 20-second observation; no game-specific fix
was introduced for it.

## UI, packs and resources

Linux offscreen UI checks cover separate image/zone manifests, asynchronous load,
keyboard release on close, repeated game changes and teardown. Windows and Linux
applications compile; Windows desktop interaction is left to the user's check.

424 zone files contain exactly the donor's 46,982 rectangles in the same order,
including repeated IDs and fractional coordinates. Exclusive upper bounds of 1024
are supported. Coverage: 402 complete, 21 no-fixed-zones, one partial (Oz), and
28 cartridges without a zone directory. Images: 206 manifests, 189 with PNGs,
17 metadata-only, 822 referenced page images. These counts describe the packs,
not gameplay coverage. No ROM or page image is committed.

Only the active page is retained. Image decode and map discovery run outside the
emulation thread, with one job of each type, coalesced requests, a 32-megapixel
source limit and a 2048-pixel decoded edge limit. The largest supplied PNG is
2952×1480, within the limit. Finished futures release their results; unloading
clears image/zone storage. Closed books stop their page-refresh timer. No per-frame
file reads, parsing or disk writes were added. Hardware FIFOs/queues are bounded.

## Ordinary-system regression and speed

Sonic the Hedgehog (Sega, USA/Europe, actual NTSC) and Rocket Knight Adventures
(Konami, Europe, actual PAL), first-level gameplay, same inputs, 180 warm-up frames
and 9600 measured frames. `normal` renders and delivers audio every frame; `fast`
renders every 32nd frame and suppresses audio delivery. MAME YM2612, same machine.
The numbers are unthrottled core frames per second, not displayed gameplay FPS.

| Game | Mode | Actual Hz | Before | After | Change |
| --- | --- | ---: | ---: | ---: | ---: |
| sonic | normal | 59.922743 | 1798.5 | 1829.9 | +1.74% |
| sonic | fast | 59.922743 | 2822.4 | 2790.0 | -1.15% |
| rocket | normal | 49.701459 | 1639.6 | 1709.1 | +4.24% |
| rocket | fast | 49.701459 | 2352.7 | 2439.1 | +3.67% |

Native state, video and PCM hashes agree before/after in each mode. Earlier runs
varied by roughly −4% to +4%; there is no consistent slowdown demonstrated by
these measurements, and no claim that the small positive deltas are an improvement.
Peak RSS stays approximately 37–39 MiB and differs by less than 1 MiB per comparison.

Doom (Japan, USA), 32X, and Night Trap (USA disc 1 RE-1), CD+32X, were compared
for 1200 frames with real BIOS files. Full video/PCM hashes and SH-2 execution
statistics match the preceding core. Their save/restore future video and PCM
also match. This catches accidental changes to the alternative 32X scheduler.
Existing Lua real-core regression fixtures passed MD, SMS, SG-1000, GG, GG link,
32X, Firecore, Sega CD and CD+32X.

## Remaining limits

- No full collection walkthrough or comparison with captured real Pico audio.
  The ADPCM analog filtering is a deterministic approximation, not a hardware
  fidelity certification.
- Voice provides explicit activity/word events, not speech recognition or a live
  microphone. External toy motor feedback and internal toy sounds are not emulated.
- At this original Pico milestone Copera was excluded. It is now integrated; see [Copera validation](copera-validation.md). Missing scans/maps do not disable the pen.
- Accessory labels without verified physical meaning remain numbered; their
  protocol replay checks do not prove every activity in every accessory game.
- Page and hardware mappings for modified ROMs require verified identities;
  arbitrary translations are not guessed by filename.

## Delivered build

Windows executable, updater, both core DLLs, translations, 424 zone JSONs and
RU/EN user documentation were deployed to the existing `testbuild` and compared
with the staged package by SHA-256. Original saves/settings/ROMs were retained.
The donor page tree was copied separately into `data/pico-pages`: 1047 files,
2,267,384,112 bytes, with matching paths and sizes. These local scans are excluded
from the package manifest and Git.

A native Book loader check against the installed files finds Sonic Gameworld's
five page images; that ROM has no zone map in the donor collection. Tails USA and Anpanman Mouse have zones but no
image manifest in the source collection; they correctly use a blank pen surface.
The source scans were not substituted across games or ROM revisions.

## Header and UI revision, 2026-12-01

The initial detector incorrectly limited Pico branding to SEGA PICO and IMA.
Ashita no Nadja uses SEGATOYS PICO; the collection also contains SEGA TOYS PICO
and SAMSUNG PICO. Host and core now share one bounded 16-byte console-field
parser: PICO as a complete word, or either verified IMA identifier. Titles and
filenames are not searched; existing exact payload identities still handle
mislabelled releases and distinguish Copera from ordinary Pico. Copera now enables its internal device variant; see [the later validation](copera-validation.md).

Read-only detection inventory of 452 local files: 440 Pico, 12 Copera, zero
unidentified. This is classification, not a new whole-collection gameplay audit.
Original header fixtures verify all six manufacturer/publisher forms and reject
ordinary MD headers and partial words. Ashita no Nadja ran 7200 frames to its
animated title screen; native state and PCM replay exactly after save/load.
Sonic NTSC and Rocket Knight Adventures PAL still produce identical state,
video and PCM with the preceding core, in normal and fast-output modes.

Book and tablet now open together. Page selection uses previous/next buttons,
with disabled boundary arrows, and retains hardware_page mapping. The complete
donor pack union contains 452 identities and 450 explicit last_page limits;
the two unspecified limits keep the donor default of six. All converted zone
limits match, and all 101 hardware-page overrides remain in the zone/image data.
UI fixtures check automatic windows and both page boundaries. The supplied
stylized art has a matching blue-surface pen rectangle; the bezel is inactive.
The tablet raster is released on Pico unload. The OSD remains native vector
art with the existing controller colors and pressed-state palette.

### Pico window polish (2026-12-01)

- Book touch zones use a bright cyan 2 px outline over a dark 4 px outline and a translucent fill; cosmetic widths remain stable when zooming. Geometry and pen input mapping are unchanged.
- Book tablet/device buttons now toggle the corresponding window. Closing uses the existing release path, including physical-keyboard capture.
- Settings pen selection follows the illustrated barrel and red tip rather than an offset straight capsule.
- Focused offscreen UI fixture checks automatic opening, both toggle directions, keyboard release, page boundaries and unload. Selected-pen and light/dark zone captures inspected. No core, frame loop, disk writes or retained image caches added.
