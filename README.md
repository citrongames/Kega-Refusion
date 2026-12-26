<img src="assets/app.png" width="88" alt="Kega Refusion icon" align="right">

# Kega Refusion

A Sega emulator for **Windows, Linux and Android**, built with C++17 and Qt 6. Inspired by Kega Fusion, with a compact interface, modern input support, rewind, direct netplay and video recording.

Emulation is based on a modified **Genesis Plus GX** core, with integrated 32X support. This is an independent project, not an official Kega Fusion update.

[Build from source](docs/building.md) · [Documentation](docs/README.md) · [Translations](languages/README.md) · [Third-party credits](THIRD_PARTY.md)

| The Lion King · first level, Dither blending enabled | Controls · Mega Drive six-button pad |
|:---:|:---:|
| [![Simba in The Pridelands with the built-in dither filter](https://raw.githubusercontent.com/citrongames/Kega-Refusion/master/docs/images/lion-king.png)](https://github.com/citrongames/Kega-Refusion/blob/master/docs/images/lion-king.png) | [![English controller settings with the illustrated six-button pad and its bindings](https://raw.githubusercontent.com/citrongames/Kega-Refusion/master/docs/images/controller-settings.png)](https://github.com/citrongames/Kega-Refusion/blob/master/docs/images/controller-settings.png) |

| Recent games | Library and game descriptions |
|:---:|:---:|
| [![Recent games with cover artwork from multiple Sega systems](https://raw.githubusercontent.com/citrongames/Kega-Refusion/master/docs/images/gamepad-recents.png)](https://github.com/citrongames/Kega-Refusion/blob/master/docs/images/gamepad-recents.png) | [![Game library with a gameplay preview and description](https://raw.githubusercontent.com/citrongames/Kega-Refusion/master/docs/images/gamepad-library.png)](https://github.com/citrongames/Kega-Refusion/blob/master/docs/images/gamepad-library.png) |
| **In-game menu** | |
| [![In-game pause menu over The Lion King with a blurred gameplay background](https://raw.githubusercontent.com/citrongames/Kega-Refusion/master/docs/images/gamepad-menu.png)](https://github.com/citrongames/Kega-Refusion/blob/master/docs/images/gamepad-menu.png) | |

## Supported systems

| System | Support |
|---|---|
| Mega Drive / Genesis | Cartridge games, with support for unlicensed mappers, J-Cart and [Mini 2 titles such as Space Harrier I & II (.smp)](docs/mini2.md) |
| AtGames Firecore | Open recognized Firecore BINs directly, or use `.atf` to select the hardware explicitly. [Standalone games](docs/firecore-singles.md) · [RedKid multicarts](docs/firecore-plan.md) |
| Sega Pico / Yamaha Copera | Shared-core hardware, desktop book/tablet windows, live gamepad panels and cartridge-specific peripherals. [Pages, zones and controls](docs/sega-pico.md) |
| Master System, Game Gear, SG-1000 | Cartridge games; automatic and manual region selection |
| Sega CD / Mega-CD | CUE/BIN, ISO, CHD, M3U playlists and supported MP3 audio tracks |
| 32X and Sega CD + 32X | Integrated, experimental support; compatibility is still being improved |
| Paprium | Experimental DATENMEISTER emulation with music from the cartridge ROM and CPU MATE support. No MP3 files required. |
| MegaLD / LaserActive Sega PAC | Experimental MMI support; tested in Hi-Roller Battle (Japan/USA), Road Prosecutor and J.B. Harold: Blue Chicago Blues |

For an optional Mega Drive startup screen, use **Emulator settings → BIOS → Mega Drive / Genesis** to import your Genesis OS (TMSS) dump from a folder. The emulator recognizes the 2 KiB ROM and the zero-padded 16 KiB image by content. The TMSS selector defaults to **Automatic**. Choose **None** to skip the license screen or select a detected file. The choice takes effect on the next game load or power cycle. Standalone Mega Drive games boot directly if the selected BIOS is unavailable.

Supply your own games and Sega CD BIOS files. **Emulator settings → BIOS** lists recognized Sega CD revisions for each region, with an Automatic choice. Selection takes effect on the next game load or Power cycle. The 32X uses each recognized original G/M/S BIOS when available and a built-in fallback for each missing piece. CD32X still requires the Sega CD BIOS for the selected region. An optional [4/8/16 MiB CD32X program RAM cartridge](docs/cd32x-ram-cartridge.md) supports loaders such as Road Rash Rapido; it is disabled by default.

## Features

- **Play comfortably:** keyboard and gamepads together, illustrated bindings, 3/6-button pads, multitaps, light guns, Mega Drive Mouse, Master System Paddle and the [HeartBeat Catalyst fitness controller](docs/heartbeat.md).
- **Browse from the couch:** gamepad-friendly menus, a recent-game shelf and an offline library with [public artwork packs and hash-based identification](docs/game-library-media.md).
- **Stay in control:** pause, single-frame steps in both directions, adjustable fast-forward, memory-limited rewind, ten quick-save slots and save/load to a chosen file. Battery saves and quick-save slots keep one backup.
- **Tune the picture and sound:** console or square-pixel aspect, integer scaling, Blargg filters, built-in dither blending, MMPX Advanced 2x pixel-art scaling, RetroArch GLSL presets with LUTs, multipass and temporal effects, output-device selection and live audio latency profiles. Normal latency is the default.
- **Play together:** invitation-based direct netplay using GGPO rollback, Windows/Linux interoperability, spectators, shared controller roles and optional game-file transfer. Link Cable supports compatible Mega Drive cartridges and Game Gear games with Gear-to-Gear multiplayer. Each player sees their own console’s screen.
- **Record and export:** a game time display in the upper-right corner showing elapsed time or frames since reset, replayable input recordings, screenshots, live video capture and input-recording export. Video uses native-resolution lossless PNG frames with AAC audio in MOV, without OSD.
- **Explore games:** Game Genie / Action Replay, CHT import/export, manual cheat search, CPU breakpoints and stepping, editable registers and memory, instruction/event tracing, physical code/data coverage, named memory watches, saved debug projects, and graphics/audio-channel inspectors.
- **Script tools:** embedded Lua 5.5 with an editor, memory/register editing, selected CPU access callbacks, debugger labels and watches, frame-aligned HUDs, controller automation, temporary saves, asynchronous script files and native input-recording control. [API and examples in English](docs/lua-api.md), [по-русски](docs/lua-api.ru.md).
- **Achievements:** RetroAchievements integration, a sortable achievement list and optional notifications. Sign-in is required to fetch achievement sets; netplay supports Softcore.
- **Save your progress:** desktop builds keep settings and saves in a portable data folder. Android uses private app storage. English and Russian are included, with external JSON translations and English fallback.

## Getting started

On Android, use the [ARM64 APK and Android guide](docs/android.md). Open games with the system file picker. Play with a gamepad or the on-screen controls. Tap the pause button in the upper-left corner to open the menu.

All three platforms include seven offline DAT databases for game identification and region flags. In the gamepad interface, use **Settings → Packs** to connect [offline artwork, descriptions and ID databases](docs/game-library-media.md) and [Pico pages](docs/android.md#optional-packs). Select extracted folders. You can turn packs on or off without moving their files.

On desktop, extract the entire package into a writable folder. On Windows, run `KegaRefusion.exe`; on Linux, run `./run.sh` from the extracted folder. Keep the bundled libraries, `cores` and `plugins` alongside the executable.

On desktop, open a game with **Ctrl+O**, drag it onto the window, or click the central **+** area. ZIP/7z cartridge archives can be opened directly. Configure BIOS files, controllers, audio and other preferences in **Settings → Emulator settings**.

Optional [IPS/BPS auto-patching](docs/rom-patches.md) loads matching patches beside cartridge ROMs or from your configured Patches folder. Numbered IPS/BPS chains are supported; original ROMs stay unchanged.

For experimental MegaLD support, import your Sega LaserActive BIOS in **Emulator settings → BIOS → MegaLD**: PAC-S1 Japan v1.02 (`bios_LD_J.bin`) or PAC-S10 USA v1.04 (`bios_LD_U.bin`), matching the image's Japan/USA region. Kega Refusion supports the Sega PAC. NEC PAC (LD-ROM²) discs are outside the scope of the emulator. Open the original `.mmi` file directly with **Ctrl+O**, drag and drop, or its full command-line filepath; the image is streamed from that location. MMI loading from ZIP/7z, game-file transfer and achievements are unavailable. In *Hi-Roller Battle*, press **C** on the PAC’s **Play** button. In Mission 1, rotate the view right from **Command** to **Heliport** and press **C** to take off. Aim with the D-pad, fire the gun with **A** and missiles with **B**.

Pico packages include per-game touch zones in `pico-zones/`. [Optional page images](https://github.com/citrongames/Kega-Refusion/releases/download/v0.50.0/KegaRefusion-0.50.0-pico-pages.zip) are available as a separate archive. See the [Pico guide](docs/sega-pico.md#downloading-page-images) for installation and manual page-pack creation, and the [zone guide](docs/pico-zones.md) for touch hints. Images are not included in the emulator archives or Git; ROMs are not distributed.

For a two-sided MMI such as *J.B. Harold — Blue Chicago Blues*, choose **File → MegaLD → Disc sides → Side 1** or **Side 2**. Switching sides keeps the running session and original image path. Loading a save state restores its saved side; a power restart retains the selected side.

For Kaiser Wave cartridges such as *Death & Lead* and *The Secret of the Four Winds*, keep the numbered MP3 files (`01.mp3`, `02.mp3`, …) beside the ROM or its archive. Four Winds offers **Enhanced Music** and **FM Music** after language selection. Keep the complete soundtrack for both options. Netplay includes those tracks when transferring the cartridge.

On Windows and Linux, settings and saves live in `data/`. Keep this folder when updating; use `--data /path/to/folder` to choose another location. Save names follow the game filename, so identically named games share their save location.

In **Emulator settings → Controls**, double-click a keyboard or gamepad cell to add a binding. Each cell keeps the two most recent distinct bindings. Middle-click to clear both. **Assign all** replaces both bindings with one for each action you assign. Skipping an action keeps its bindings. A conflicting input moves to the new action. Keyboard commands accept modifier combinations, and menus show the first shortcut.

| Default shortcut | Action |
|---|---|
| Arrow keys · Z/X/C · A/S/D · Enter | Player 1 directions · A/B/C · X/Y/Z · Start |
| P | Pause / resume |
| Ctrl+R · Ctrl+Shift+R | Reset · power restart |
| `,` · `.` | Previous frame · next frame while paused (hold to repeat) |
| [ · ] | Decrease / increase game speed by 5 percentage points |
| Tab · R | Hold fast-forward · hold rewind (doubles every 2 seconds up to 16× by default) |
| 0–9 · F5/F8 | Select save slot · save/load slot |
| Shift+F5 · Shift+F8 | Save to file · load from file |
| Alt+Enter · Esc | Fullscreen · show/hide fullscreen menu or release captured mouse |
| + / − or Num + / Num − · F12 | Master volume · screenshot |

Bindings can be changed in **Controls**. Keyboard input follows physical keys, including with a Russian layout.

## Netplay

In the gamepad interface, open **Actions → Online**. Invitations can be typed with the screen or physical keyboard, or pasted; invitation keys and passwords stay masked.

Create a session, copy its invitation and send it to another player. New participants join as spectators; the host assigns roles in the lobby. Use the **LAN invitation** for computers on the same local network.

The default port is **33445 TCP and UDP**. Internet play requires a reachable host; there is no relay or matchmaking service. Use the same emulator build on all participants. See the [netplay guide](docs/netplay.md) for connection, role and disconnect behavior.

## Requirements and building

- **Windows:** x86-64, Windows 10 1809+ or Windows 11 for the current Qt 6.10 package.
- **Linux:** x86-64, X11 or Wayland. The portable release requires glibc 2.36 or later (Debian 12 baseline) and includes Qt.
- **Android:** ARM64, Android 9 or later, OpenGL ES 3.0.
- **Graphics:** desktop OpenGL 2.1 with a working driver. Emulation runs on the CPU; external shader requirements can vary.

Linux builds from source with Qt 6.4 or later. Windows is cross-compiled with MinGW-w64 and Qt 6.10.2. Both packages use a minimal FFmpeg for PNG/AAC recording in MOV.

See [Building and packaging](docs/building.md) for dependencies, commands, incremental builds and focused checks. Build outputs and downloaded dependencies stay under the ignored `build/` directory.

## Project notes

32X, CD32X and Paprium remain experimental. Input-recording version mismatches produce a warning rather than blocking playback, but identical replay across every future core change cannot be guaranteed. Kega Fusion save states are not imported. RetroAchievements Hardcore availability depends on service approval; the client does not impersonate another emulator.

[Technical notes and compatibility reports](docs/README.md) document implementation details and the scope of completed checks. Some older reports are in Russian.

Created by **vova791 — Vladimir Salata**, with **Codex ChatGPT**.

Original project code is **GPL-3.0-or-later with a core linking exception**. See [Licensing](LICENSING.md), the [GPL text](LICENSE), and the [exception](LICENSE-EXCEPTION). Third-party code keeps its own terms, including the integrated core’s non-commercial restrictions; [THIRD_PARTY.md](THIRD_PARTY.md) lists upstream authors and licenses.
