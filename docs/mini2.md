# Mega Drive Mini 2 cartridge profiles

Open a supported linear dump directly. The file extension does not select a
profile. The eight images below use ordinary Mega Drive hardware after the
loader restores the standalone instruction words in its private ROM buffer.
There is no M2 host runtime, per-instruction interception or new mapper.
The two Space Harrier games with the PROTO MEGA header require additional
video hardware and are outside this set.

| Cartridge | Dump CRC32 | Standalone CRC32 |
|---|---|---|
| Sanrin San-chan / Spatter | 3D73DA79 | 84081204 |
| Fantasy Zone | 85DFA054 | DA31F3AC |
| Futari de Puyo Puyo Sun (Japan) | E44B0B4B | DFECFDAC |
| Super Locomotive | C3744EB6 | C2840B00 |
| VS Puyo Puyo Sun (USA, Europe) | 2404CABC | 8E0AFEEC |
| Devi & Pii | 2CE03C76 | 86DD914C |
| Star Mobile (Japan) | E471925E | E4D0D259 |
| Star Mobile (USA, Europe) | 39E7255E | 39466559 |

These CRCs refer to linear images with their original header checksum.
The loader checks size, source words and full CRC before changing any byte.
If the frontend repaired the source checksum, the loader validates against
the original header and updates the repaired sum for the restored words.
Other user modifications to the dump prevent a match. Standalone editions
already contain the restored words and bypass this step. The frontend keeps
the original content identity for saves, recordings and netplay. Use the same
source revision on both peers.

## Provenance and checks

Word locations and values were compared between local dumps and standalone
images using [the community Mini 2 differences](https://github.com/mjBrickman/MD_Mini_2_Exclusive_Games_Patch_Files).
The standalone Fantasy Zone matched a second local copy byte for byte.
Seven standalone images match the [No-Intro Mega Drive DAT](https://github.com/libretro/libretro-database/blob/master/metadat/no-intro/Sega%20-%20Mega%20Drive%20-%20Genesis.dat)
dated 2026-11-14 by SHA-1. The tested Devi & Pii revision differs from the
catalogued ED17976C. Its equivalence to that edition is unverified.
No ROM or external patch file is needed in the installation besides the
user's game.

Run the mini2_tests CTest target for synthetic checks of revision matching,
bounds, all-or-nothing restoration, repeat application and header repair.
For real-cartridge validation compare each dump on the new core with its
standalone image on the preceding core, replaying the same input. The first
6,000 NTSC frames matched in per-frame video and audio checksums for all
eight pairs. An additional two-controller run reached a match in both Puyo
Puyo Sun editions. Loading a state and replaying 120 frames reproduced both
outputs. These checks cover the sampled scenes, not full playthroughs.
