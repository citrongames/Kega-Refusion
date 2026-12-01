# Sega Pico devices

Accessory, mouse and voice port models are adapted from SegaPicoEmu, revision
58b0075. They contain hardware protocols, not game code or ROM images.
Keyboard protocol and ADPCM step tables are adapted from PicoDrive revision
26ecb2b6358fefba24e3d68b9eb2efba7f10d5ee, copyright notaz (2008),
irixxxx (2024) and contributors. Their original MAME license is retained in
COPYING.picodrive. ADPCM derives from the MAME uPD7759 decoder.
The GPX bus/scheduler integration and canonical input are Kega Refusion code.
No PicoDrive CPU, video renderer or frontend is included here.

Pico HINT routing follows PicoDrive commit ba2b97dc24bf1ea054da06d2e7f4fe699e6ce189
(level 5 instead of MD level 4). Register research also consulted notaz's
[2008 Pico notes](https://notaz.gp2x.de/docs/picodoc.txt) and
[MAME segapico.cpp](https://github.com/mamedev/mame/blob/master/src/mame/sega/segapico.cpp).
These software references do not constitute a complete hardware accuracy audit.
