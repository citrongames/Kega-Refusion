# Library artwork and descriptions

Open **Settings → Folders → Artwork and descriptions** to choose a common media
folder. Its default is `library-media` beside the application (stored as a relative
path); absolute overrides are separate for Windows and Linux. Missing folders are
created when settings are applied. Games and media are read in place.

## Libretro Thumbnails

Put system folders directly in this folder, or in its `thumbnails` subfolder:

```text
library-media/
  thumbnails/
    Sega - Mega Drive - Genesis/
      Named_Boxarts/Game (Europe).png
      Named_Snaps/Game (Europe).png
      Named_Titles/Game (Europe).png
```

Supported system folder names also include `Sega - Master System - Mark III`,
`Sega - Game Gear`, `Sega - 32X`, `Sega - Mega-CD - Sega CD`, `Sega - SG-1000`
and `Sega - PICO`. Pico/32X headers are inspected in the image worker when needed.
The recent shelf prefers covers; the full list prefers screenshots. Missing roles
fall back to the other available images. File names match the ROM's base name
exactly, including region/revision; Libretro's reserved-character replacement is
supported. PNG/JPEG are supported. Images are decoded and downscaled in the
background, with a bounded 24-image cache; navigating does not rescan packs.

Additional pack folders can be connected in **Library → Actions → Artwork and
descriptions**, without moving or copying their contents.

## EmulationStation game lists

Use **Add gamelist.xml** in the same screen and select the ROM root used by that
list. Supported fields: `path`, `name`, `desc`, `image`, `thumbnail`, `releasedate`,
`publisher`, `developer`, `genre`, `region`, `players`. Relative paths are resolved against that selected root; Unicode and
absolute paths are supported. A `gamelist.xml` directly in the common media folder
is also discovered automatically (relative paths then use that folder).

```xml
<gameList>
  <game>
    <path>D:/Games/Game (Europe).md</path>
    <desc>A short description of this game.</desc>
    <image>D:/Artwork/Game screenshot.png</image>
    <thumbnail>D:/Artwork/Game cover.png</thumbnail>
    <releasedate>19930101T000000</releasedate>
    <publisher>Example publisher</publisher>
  </game>
</gameList>
```

Matching uses the explicit ROM path. Conflicting duplicate paths are not guessed.
The XML reader rejects DTDs and limits files, entries and total retained metadata.
Network scraping is not performed by the emulator.

Use **Library → Actions → Game details** to read the full description; Up/Down
scroll the text. Available year, developer, publisher, genre, region and player count
are shown above it. Missing fields are omitted; descriptions retain their source language.

## Manual changes

Select a game, open **Artwork and descriptions**, then choose its cover/screenshot
or edit its title/description. Save applies the changes; Cancel discards them.
Overrides are small JSON files under `data/library.json.media`, one per game, and
have priority over imported metadata. They reference images at their chosen paths.
Disconnecting a pack or game list leaves its source files intact.

## Save previews

New quick slots and named saves receive an optional `.preview.png` sidecar.
The game state and its format are unchanged. Preview generation runs outside the
emulation thread, with a bounded queue. The UI never loads a state into the running
core just to show a picture. Old states without previews and sidecars whose file
size/modification time no longer match show **No save preview**.

## External test packs

Downloaded artwork/descriptions in `testbuild/library-media` are local test data,
not application resources. They are not added to Git, the package manifest or
release archives. See that folder's `SOURCES.txt` for attribution. Release packaging
starts from its own staging directory and does not archive the testbuild directory.

Format references: [Libretro Thumbnails](https://github.com/libretro-thumbnails/libretro-thumbnails)
and [EmulationStation gamelists](https://github.com/Aloshi/EmulationStation/blob/master/GAMELISTS.md).
