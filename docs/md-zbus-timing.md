# Mega Drive cartridge registers and Z80 bus timing

[Genesis Plus GX issue 700](https://github.com/ekeeke/Genesis-Plus-GX/issues/700) describes two independent failures in Pokémon Stadium (Unl).

The existing cartridge database entry for checksums `0000/843C` only enabled banking. It now also decodes the mirrored register ports of the same shift/bank hardware. The game writes 2 and 0 at `$640001` and `$640003` and expects 4 at `$640005` after DOGAS. The old core read 6 there and returned to the title. The original ROM now continues into the WINDY fight.

The graphics issue occurs earlier, before any of these register accesses. On the old core, the command at `$2968` selected VRAM `$6000` just before VINT. The interrupt handler changed the VDP address, and the resumed transfer wrapped through tile zero. Replaying from frame 7700 with the corrected bus timing moves the interrupt before the command. No VDP state is saved on IRQ, and the timing code has no game checks.

## Timing model

[Hardware notes](https://www.plutiedev.com/mirror/kabuto-hardware-notes#the-bus-system) describe variable bus arbitration delays. [jgenesis](https://github.com/jsgroth/jgenesis/blob/master/backend/genesis-core/src/timing.rs) reports just under 9.7 68000 clocks per Z80 bus request. We approximate that with ten clocks instead of eight. A stopped CPU or a request already waiting on a 68000-bus DMA gets no additional instruction delay. This is an average, not cycle-exact arbitration. No new state fields are required. The recording and network compatibility identifiers change for machines using this bus.

## Verification

Run `python3 tests/md_cart_bus_tests.py --core build/linux/core/genesis_plus_gx_libretro.so` after building the Linux core. The generated cartridges exercise the mirror addresses, all four register operations, bank switching, and state replay. Paired Z80 loops measured 7.991 and 10.002 lost 68000 clocks per banked read before and after the change.

Compared with the preceding core on the same ROMs with no input, from power-on through the intro and attract sequences.

| Game | Hz | Frames | Result |
| --- | ---: | ---: | --- |
| Gunstar Heroes (Japan) | 59.923 | 3,600 | All frame hashes matched |
| Mega Bomberman (Europe) | 49.701 | 4,200 | All frame hashes matched |
| Streets of Rage 2 (USA) | 59.923 | 4,800 | All frame hashes matched |
| Sonic the Hedgehog (USA, Europe) | 59.923 | 3,600 | Each old frame matched within two frames, including Green Hill |
| Overdrive 2 | 49.701 | 18,100 | 15,799 matching frame hashes. Differences in animated effects, no new corruption seen in sampled frames |
| Direct Color DMA | 59.923 | 420 | All frame hashes matched |

Both OutRunners regions kept tile zero clear through frame 10,800. Nemesis FIFO passed 122/122 in both regions. Three 75,000-frame Pokémon Stadium runs with different input cadences kept tile zero intact at four-frame checks. One run reached the third opponent. These are bounded checks, not a guarantee against every possible interrupt race.
