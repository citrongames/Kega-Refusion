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

## Gamepad interface

In gamepad mode, Pico opens a live workspace inside the main window: the game
on the left, **Book / Tablet / Devices** on the right. The single **Console → Sega Pico** switch
opens or hides the workspace and retains its current tab. The back arrow hides
the panels; the width slider
reserves more or less room while keeping the game's aspect ratio. The width is
shared by Book, Tablet and Devices; switching tabs or accessories does not reset it. The width is saved on exit
and restored on the next launch.

Use the existing menu bindings to select controls. Left/right stays within a row;
Up/down moves to the adjacent visible row, choosing the closest horizontal position.
This also applies to the keyboard and telephone; there are no separate navigation groups. Previous/next
section switches tabs. Back returns to the current tab, then hides the panels.
**Zoom** and **Panel width** have separate, labelled sliders.

Select **Control pen** to move freely over the book or tablet using the assigned
menu directions or the right stick. Zone outlines are optional visual hints;
there is no snapping or cycling between zones. Movement uses Pico sensitivity
and the stick deadzone. Menu **Confirm** presses the pen; **Back** returns to the
panel (normally A/B on an Xbox controller). The existing **Pen contact** binding
also works unless it conflicts with a menu action, which takes priority here.
Esc, the assigned menu button and the on-screen **Return to panel** remain available.
Mouse hover/click can take over from keyboard or gamepad selection at any time.
Clicking the page does not change its zoom or viewport size.

Devices show only the identified cartridge's accessories. Keyboard and telephone
buttons support holding and release on a panel switch, loss of focus or closing.
For mouse accessories, **Control mouse** uses the same menu directions or right stick for relative movement;
Confirm (or a nonconflicting pen-contact binding) becomes the left mouse button.
Back exits mouse control; it takes priority over overlapping game bindings. There are also on-screen left/right/middle mouse buttons.
Physical mouse capture still uses the game's existing capture setting and Esc.

The game runs while these controller panels are used. The ordinary menu retains
its existing pause policy. Panels use the same input stream as desktop controls:
page turns, contact, keyboard and accessory events are included in input movies,
TAS and netplay. They are not added to native-resolution game screenshots or video.

## Local pages and zones

On desktop, under **Settings → Folders**, configure **Pico pages** and **Pico zones**.
In the gamepad interface, open **Settings → Packs → Pico pages** or **Pico zones**
and choose **Browse for folder…**. On Android you can leave the extracted pack in
a subfolder of Downloads. See [Android pack setup](android.md#optional-packs).

Desktop defaults are `data/pico-pages` and `pico-zones` beside the executable.
Pages retain the SPE v2 layout: `<full-ROM-SHA256>/pack.ini` and its images.
Images are optional. The emulator archives do not include them; a separate page pack is available below. Without them the
book shows a centered missing-image message and remains a usable pen surface with
page controls and any available zones.
Only the active page image is retained, decoded asynchronously at a bounded size.

Each ROM has **one** editable `<full-ROM-SHA256>.pico-zones.json` file. See [zone format](pico-zones.md).
Each verified ROM revision needs a file named with its own full hash. Renaming a ROM
does not break its pack association. A translation with changed geometry requires its
own verified mapping. Packs never execute scripts or change emulated memory.

## Downloading page images

[Download the optional Pico page pack for 0.50.0](https://github.com/citrongames/Kega-Refusion/releases/download/v0.50.0/KegaRefusion-0.50.0-pico-pages.zip).
The same archive works on Windows, Linux and Android. It contains 822 JPEG images for 189 ROM
identities, plus 17 metadata-only packs (206 packs total). These are ROM revisions,
not necessarily 189 different games; not every page of every game is available.
Images use JPEG quality 85 at their original dimensions, with full chroma resolution
to keep colored text legible. The original source PNG files are unchanged.
No ROMs or BIOS files are included. Images are a separate release attachment, not
files in the Git repository or an automatic-updater payload.

For Android, follow [Optional packs](android.md#optional-packs). For desktop installations use the following steps.

1. Close the game. Extract the archive **beside the executable**, keeping its
   directories. The result must be `data/pico-pages/<hash>/pack.ini`, not an extra
   enclosing archive-name directory. Use the system ZIP extractor or 7-Zip.
2. If **Pico pages** points to a custom folder, extract elsewhere and move the
   **contents of `data/pico-pages`** into that folder instead. Keep personal packs
   or edits when the extractor asks about existing files.
3. Open the game again. Zones are already bundled with the emulator in
   `pico-zones`; they do not depend on downloading images.

On Linux, from the emulator directory:

```sh
unzip /path/to/KegaRefusion-0.50.0-pico-pages.zip
```

## Creating a page pack manually

1. Use the complete, uncompressed ROM bytes to calculate SHA-256. For a patched
   game use the final patched bytes; the original unpatched hash will not match.
   These commands assume auto-patching is disabled or the file already contains
   the final bytes:

   PowerShell:
   ```powershell
   (Get-FileHash -LiteralPath 'C:\Games\My Game.pco' -Algorithm SHA256).Hash.ToLowerInvariant()
   ```

   Linux:
   ```sh
   sha256sum -- 'My Game.pco'
   ```

2. Create `<Pico pages folder>/<64-lowercase-hex-hash>/`. Put page images and a
   UTF-8 `pack.ini` in it. Use PNG for lossless scans or JPEG for smaller files; do not include the tablet or
   TV screen in a book image. A physical spread is one image. Crop away unrelated
   margins and keep the original proportions. Page 0 is the cover; pages 1–6 are
   the subsequent physical pages, not individual left/right halves.
3. Start with this manifest. Replace `FULL_ROM_SHA256` with the same hash as the
   directory name and set the verified last physical page. This example has a
   cover and two pages; add further `[page.N]` sections only as needed:

```ini
[pack]
version=2
kind=images
title=My Storyware
rom_sha256=FULL_ROM_SHA256
coordinate_space=raw-pen-10bit

[book]
raw_x_min=60
raw_x_max=413
raw_y_min=760
raw_y_max=1011
last_page=2

[page.0]
image=cover.png

[page.1]
image=page-1.png

[page.2]
image=page-2.png
```

Image paths are relative to that game's directory and must stay inside it.
`pack.ini` must be smaller than 64 KiB. Both PNG and JPEG are supported; use the actual filename extension in `image=`.
Images above 32 million pixels are rejected. The viewer decodes only the current page and scales large images down to fit
2048×2048 for display; source files are not changed.

The four `raw_*` values describe the pen-coordinate rectangle covered by the whole
image. Defaults are X 60…413, Y 760…1011. For a cropped cover or another calibrated
page, put **all four** values in its `[page.N]` section. Do not copy a partial cover's
bounds onto a full spread. Confirm calibration by touching several recognizable
areas near the corners and center and observing the game's response.

Normally physical page N also sends hardware page N. Set `hardware_page` only
when verified cartridge behavior requires a different sensor code (0–7; code 7
means the special 0x2a sensor pattern). Missing images do not remove physical pages.
Explicit `last_page` and `hardware_page` in a zone file override image metadata;
image metadata supplies the displayed coordinate bounds.

Reload the game after editing: packs are read on game load, not watched or scanned
continuously. If a pack does not appear, check the exact ROM hash, configured
folder, `pack/version`, `pack/rom_sha256` and relative image filenames.
For another ROM revision, create its own hash directory and update `rom_sha256`;
reuse images only after checking that its book and controls really match.
Create touch hints independently using the [zone authoring instructions](pico-zones.md).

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

Desktop windows and gamepad panels are separate presentations. Changing modes
keeps desktop window geometry, appearance, zoom and visibility intact.
**View → Sega Pico → Book / Tablet / Devices** toggles the corresponding
desktop window. Both presentations share the current page and device input.
