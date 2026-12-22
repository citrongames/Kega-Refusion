# HeartBeat Catalyst

Open the Catalyst cartridge as a normal Mega Drive game. The trainer connects to
port 1 automatically for recognized cartridges. To try an unrecognized ROM,
choose **HeartBeat Catalyst** as the Mega Drive player 1 device. Return that
setting to **Gamepad** when finished. Automatic detection leaves the saved
controller choice intact.

## Playing

Use the D-pad, A, B and Start for menus and gameplay. The emulator simulates
the exercise sensors. No fitness hardware is required.

| Reading | Decrease | Increase | Initial value |
|---|---|---|---|
| Heart rate | X | Y | 60 BPM |
| Cadence | C | Z | 0 RPM |

These are Mega Drive button names. Hold a button to adjust the reading as
the game polls the trainer. Release it to keep that value. Both readings
range from 0 to 255. Enable the input display to see the heart rate above the
cadence. The CPU debugger also shows both readings. Scripts can read them
with `input.get(1).bpm` and `input.get(1).rpm`.

The trainer uses port A serial data and level 2 interrupts. Link Cable and
multitaps are unavailable while the trainer owns the port. Recognized games
save 32 pages of 16 bytes and five clock bytes through the usual per-game
battery save. Manually attaching the trainer to other cartridges leaves their
own battery saves intact and keeps the trainer profile in session memory.
The clock advances with emulated time, including during fast-forward. It
stops when emulation stops. States include the in-flight transfer, sensor
readings, clock phase and profile.

## Verification

Detection checks the cartridge header and the trainer identification string.
The two sports conversions advertise a standard joypad. A serial marker
alone would miss both games and match unrelated cartridges.

| Catalyst cartridge | CRC32 for test identification only | Scene reached |
|---|---|---|
| Outback Joey | `10ABD93F` | Platform stage |
| Outworld 2375 A.D. | `69412AE8` | Race |
| [NHLPA Hockey](https://hiddenpalace.org/NHLPA_Hockey_%28Catalyst_prototype%29) | `C845860D` | Match and first goal |
| [PGA Tour Golf II](https://hiddenpalace.org/PGA_Tour_Golf_II_%28Catalyst_prototype%29) | `3EFF8B37` | Course |

The `md_controller_ports` test generates a small 68000 cartridge that queries
the trainer over the serial port. For a local game, run
`core_integration_tests CORE --heartbeat ROM` to check boot, sensor changes,
rewind, movie and network snapshots and detaching the trainer.

Regression checks compared 3,000 frames per cartridge from power-on through
the opening sequences with identical input. Video and audio matched the
previous core for OutRunners (Japan, NTSC), Comix Zone (USA, NTSC), Mega
Bomberman (Europe, PAL), NHLPA Hockey 93 and PGA Tour Golf II (standard USA /
Europe cartridges, NTSC). Physical trainer timing has not been measured.
