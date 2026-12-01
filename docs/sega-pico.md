# Sega Pico

Pico uses the existing 68000, VDP, PSG, renderer and audio output, with its own
pen, page sensors, 315-5641 ADPCM FIFO and accessory ports. No second emulator
runs alongside the game. Yamaha Copera cartridges use the same Pico windows and
controls, with their YMZ263B and YMF262 sound devices enabled automatically.

## Opening a game

Open a Pico `.pco`, `.bin` or `.md` cartridge normally, including from an archive.
Pico headers and verified content identities select the hardware; `.pco` explicitly
selects Pico. CD/32X preferences do not attach those units to Pico.

**View → Sega Pico** opens the Book, Tablet and Devices windows. The book and tablet open
with the game. Left mouse button touches the pen; right button holds the red
button. A pointer outside the page is lifted. Middle-button drag pans, and the
wheel zooms. Zones are visual hints; the original game decides what a touch does.
The left/right page buttons stop at the cartridge’s physical page limits and follow
save loading, rewind and synchronized network play.
Closing a device window releases its held controls without unloading the game.

Device controls depend on the identified cartridge. Button-only accessories use
numbered logical inputs where physical labels are not established. Hardware mouse
games reuse the existing game-window capture preference; Esc releases the mouse.
Keyboard games offer on-screen keys and **PC keyboard input**, off by default.
That mode takes input only inside this application; Esc releases it. It does not
install an operating-system keyboard hook. The on-screen Esc key remains available.
The on-screen keyboard follows Keyboard Pico's staggered JIS layout. Keys show
Latin and kana labels together by default; the label selector can show either alone.
This changes the labels only: Kana, Romaji and conversion keys still send the original
key codes to the game.
Voice buttons send explicit activity/recognized-word events. They are **not speech
recognition**, and do not record a real microphone. Motor feedback and sounds made
inside external toys are not reproduced.

## Local pages and zones

Under **Settings → Folders**, configure **Pico pages** and **Pico zones**.
Portable defaults are `data/pico-pages` and `pico-zones` beside the executable.
Pages retain the SPE v2 layout: `<full-ROM-SHA256>/pack.ini` and its images.
Images are optional and are not distributed with Kega Refusion. Without them the
book shows a centered missing-image message and remains a usable pen surface with
page controls and any available zones.
Only the active page image is retained, decoded asynchronously at a bounded size.

Each ROM has **one** editable `<full-ROM-SHA256>.pico-zones.json` file. See [zone format](pico-zones.md).
Each verified ROM revision needs a file named with its own full hash. Renaming a ROM
does not break its pack association. A translation with changed geometry requires its
own verified mapping. Packs never execute scripts or change emulated memory.

## Saves, recordings, network and tools

Pico device state is included in ordinary saves, rewind, input recordings and
rollback. Input recording version 3 carries the extra Pico input; other systems
continue writing version 2. Old versions cannot play Pico recordings.
Book images and zone geometry are not embedded in saves or sent over the network.

In the lobby, **Player 1 owns the pen, pages and accessory inputs**. The host can
transfer that role to another participant; spectators do not control the hardware.
When multiple people deliberately share Player 1, the last participant in stable
peer order owns absolute Pico input. Assign the role to one person for predictable
pen control. Up to five sending peers (including the host) fit the existing bounded GGPO input
budget for Pico; spectators do not consume active-input slots.

68000 debugging, exception stops, memory tools, cheats, VDP inspection, PSG and
ADPCM mute/gain (and OPL3 for Copera), screenshots, shaders and video recording use the normal tools.
The video output remains the TV image, without automatically adding book windows.
RetroAchievements uses the Pico console identifier.

Lua `input.getPico()` reads a snapshot and `input.setPico{...}` overrides canonical
input at an allowed control boundary. See [Lua API](lua-api.md). UI, Lua, recordings
and networking feed the same device input path.

## Copera limits

Copera shares Pico save, rewind, recording and network support. Its microphone
activity button produces a deterministic synthetic input; it does not capture
a real microphone. YM7128B delay/effects are not emulated, so audio is dry. Chip
clock frequencies and analog levels still need comparison with a physical unit.
