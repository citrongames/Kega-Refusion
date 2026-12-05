# Silpheed Japanese demo: original and fixed image — 2026-12-05

## Conclusion

The original preserves a known **disc-mastering defect**, not an emulator
regression. Use the existing Fixed Dump. No core workaround or image modification
was made. Startup was verified; this is not a full playthrough audit.

## Image comparison

Both CUE/BIN sets were read in place. No disc images were copied or modified.
Both have a 369,174,624-byte MODE1/2352 data track and a 1,058,400-byte audio
track. CUE layouts are identical except for filenames.

| Image | Track 1 CRC32 | Track 2 CRC32 |
|---|---|---|
| Silpheed (Japan) (Demo) | 70ab8271 | b22e5a2a |
| Silpheed (Japan) (Demo) (Fixed Dump) | 6b59f551 | 648c227c |

These match the corresponding entries in MAME's software list. The local binary
comparison first diverges at zero-based LBA 88706, byte 1104 of that raw sector.
68,256 data-track sectors differ through the end of the track. The original
loses sector sync headers after the partially damaged boundary sector; the fixed
image has Mode 1 headers throughout. Audio tracks differ only in their first
four sectors, within INDEX 00 pregap; playable audio from INDEX 01 is identical.

[Redump's original-disc entry](https://redump.info/disc/39378/) explains the
mastering defect: 7,508 zero bytes were inserted into the stream, shifting the
remaining data and pushing its tail into the audio track. The following 68,255
sectors were retained scrambled to preserve the anomaly. It identifies the
physical disc as incorrectly mastered and links a later corrected pressing.
The original matches this catalogued bad master, not a damaged download.

[MAME's megacd.xml](https://github.com/mamedev/mame/blob/master/hash/megacd.xml)
describes silpheedjdemo as non-booting due to improper mastering and
silpheedjdemof as a manually fixed image. Its support flags do not establish
full compatibility in our core.

## Runtime evidence

- Kega Refusion 28374d9, current Linux integrated core: both images ran 3,600
  frames, NTSC-J, actual 59.922743 Hz, using identical Start presses. Original
  stays at the SEGA licensing screen; Fixed Dump advances into the rendered
  opening sequence with sound.
- Independent PicoDrive 1890c2932234c9d30f4cd3851d02228baae8f09e: same CUEs,
  accurate renderer and automatic region, 6,000 frames. Original stays at the
  licensing screen; Fixed Dump advances through the animated intro.
  Start input matches the host probe: frames 240–245, 900–905, then six frames
  every 300 from 1800. An initial one-press-only PicoDrive run stayed in the
  BIOS player for both images and is not evidence of game behavior.
- Host checks used temporary BIOS/save directories. PicoDrive used the existing
  Japanese BIOS and a separate scratch save directory. User saves were untouched.

Local evidence: ignored build/silpheed-demo/ contains full hashes, sector
comparison, logs and checkpoint PNGs. No ROM, BIOS or screenshot is committed.
No emulator code change or new Windows build was necessary.
