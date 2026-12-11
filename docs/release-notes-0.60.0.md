Added

- New gamepad-friendly interface alongside the desktop interface.
- Recent-games shelf and searchable library with favorites and system filters.
- In-game menus with a blurred gameplay background, animated transitions and light/dark themes.
- Remappable gamepad and keyboard controls for menu navigation.
- Controller-friendly file browser and on-screen keyboard.
- Game settings and save-state previews in the gamepad interface.
- Achievements and cheat management in the gamepad interface.
- Input and video recording controls in the gamepad interface.
- Full netplay lobby controls in the gamepad interface.
- Integrated Pico book, tablet and accessory panels in the gamepad interface.
- Lua script management and script controls in the gamepad interface.
- Offline artwork and descriptions from local media packs and LaunchBox metadata, matched by ROM content.

Improved

- Reduced unnecessary SH-2 code recompilation in 32X games.

Fixed

- Graphics corruption in OutRunners USA.
- Missing graphics when the Mega Drive VDP reads the 32X framebuffer through DMA.
- Audio timing in Starfrag.
- Pico ADPCM decoding while the sound chip is held in reset.
- Fullscreen mode is now restored on startup.
- Temporary games received through netplay no longer appear in recent games.

Optional packs

- [Pico page images](https://github.com/citrongames/Kega-Refusion/releases/download/v0.50.0/KegaRefusion-0.50.0-pico-pages.zip): extract beside the executable. Touch-zone files are already included in both emulator packages.
- Library artwork: download the MiSTer Sega [cover pack](https://github.com/chipster6502/artworkdb-sega/archive/refs/heads/media-box2d.zip) and [screenshot pack](https://github.com/chipster6502/artworkdb-sega/archive/refs/heads/media-snap.zip). [Pico artwork](https://github.com/libretro-thumbnails/Sega_-_PICO/archive/refs/heads/master.zip) is available separately.
- Game descriptions: optionally add the local [LaunchBox Metadata.xml database](https://gamesdb.launchbox-app.com/Metadata.zip).
- See the [media setup guide](https://github.com/citrongames/Kega-Refusion/blob/master/docs/game-library-media.md) for installation and ROM identification, and the [Pico page guide](https://github.com/citrongames/Kega-Refusion/blob/master/docs/sega-pico.md) for pages. Media packs are optional and are not bundled with the emulator.
