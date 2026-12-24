# Offline library artwork and descriptions

In the gamepad interface, open **Settings → Packs → Artwork and descriptions → Browse for folder…**.
Choose the extracted folder containing images, Metadata.xml or DAT files.
Use **Add local pack…** for more folders. Open a folder to toggle all its sources
or individual packs. **Check** rescans connected folders. The same menu lets you
select Pico pages and touch zones. On Android, use the [system folder picker](android.md#optional-packs).

On desktop, choose **Settings → Folders → Artwork and descriptions**. The default is the
portable `library-media` folder beside the application; absolute overrides are
stored separately for Windows and Linux. Additional folders can be connected in
**Library → Actions → Artwork and descriptions → Add local pack…**.

In desktop mode, **Settings → Packs** lists connected sources, supported systems,
record/image counts and unavailable folders or metadata errors. Select an entry
to see its path or open its folder. **Check** rescans local files in the background;
opening the page reuses the library's loaded catalog. **Add local pack…** connects
an extracted folder; **Disable / Enable** switches any listed pack, including packs inside the main
folder, without deleting files or removing the entry. A folder row switches all
currently listed packs in that folder; newly discovered packs are enabled by
default. Choices persist across restarts. Paths inside the main folder are
stored relatively to preserve portability; external paths are separate per OS.
Pico pages and touch zones can also be switched independently and reload in
open Pico panels.
These actions take effect immediately, independently of the settings dialog's
OK/Cancel buttons. In desktop mode the main media folder and Pico folders remain configured in
**Settings → Folders**. Pico counts refer to description files, not a validation
of every page image or touch zone.


The emulator does not contact a scraper or download images. Download and unpack
an existing public pack once, then use it offline. ROMs do not need to be renamed,
moved, or copied into the pack.

## Included identification databases

The Windows, Linux and Android packages include seven enabled DAT files.
Identification and region flags work offline with no media folder configured.
Covers, screenshots and game descriptions remain optional downloads.
Use **Settings → Packs → Bundled DAT databases** to toggle a single database
or the entire group. Moving the artwork folder does not move these databases.

Windows and Linux store the files in `docs/signatures/` beside the executable.
Android reads the same files directly from `assets/docs/signatures/` in the APK.
See [sources and credits](signatures/README.txt) and [CC BY-SA 4.0](signatures/CC-BY-SA-4.0.txt).

## Recommended ready-made packs

[MiSTer Artwork Pack](https://github.com/chipster6502/MiSTer_artwork_pack)
publishes Sega artwork with a built-in CRC32 + size index, descriptions and game
information. These are ordinary files, not a MiSTer-specific executable.

- [Sega 2D covers ZIP](https://github.com/chipster6502/artworkdb-sega/archive/refs/heads/media-box2d.zip)
- [Sega gameplay screenshots ZIP](https://github.com/chipster6502/artworkdb-sega/archive/refs/heads/media-snap.zip)
- Optional [3D covers ZIP](https://github.com/chipster6502/artworkdb-sega/archive/refs/heads/media-box3d.zip)
  replaces the 2D covers; install one cover style.
- [Pico artwork ZIP](https://github.com/libretro-thumbnails/Sega_-_PICO/archive/refs/heads/master.zip)
  supplements Pico/Copera, which the MiSTer pack does not include.

Unpack into the common media folder. The extra directory created by GitHub's ZIP
is supported: there is no need to rename individual images. You can also merge
the two MiSTer `docs` directories:

```text
library-media/
  docs/
    Genesis/Artwork/               # JPG + index.tsv + gameinfo.tsv + synopsis_*.tsv
    Genesis/Screenshots/           # PNG + the same indexes
    SMS/...
    GameGear/...
    SG-1000/...
    S32X/...
    MegaCD/...
  Sega - PICO/
    Named_Boxarts/...
    Named_Snaps/...
  signatures/                     # optional standard DAT files, see below
  Metadata.xml                    # optional LaunchBox database
```

The extracted `docs` directory, a system directory, and the common root are all
accepted. Artwork and screenshots are resolved independently. The selected
language is preferred for descriptions, then English, then another available
language. Missing fields are omitted. A non-empty LaunchBox description takes
priority over pack descriptions; the pack text is the fallback. LaunchBox also
fills missing fields such as publisher. Manual edits take priority over both.

### Coverage checked on 2026-12-10

| System | MiSTer covers | MiSTer screenshots | Notes |
|---|---:|---:|---|
| Mega Drive | 1,012 | 1,005 | Multiple dumps can share an image |
| Master System | 343 | 342 | Includes regional releases through the index |
| Game Gear | 382 | 382 | Includes known sample/beta hashes through the index |
| SG-1000 | 73 | 73 | Same offline index format |
| 32X | 40 | 40 | Both supplied Chaotix regional hashes resolve |
| Sega CD | 246 | 211 | Uses the included data-track DAT |
| Pico / Copera | — | — | Separate Libretro pack with the included Pico DAT |
| MegaLD / Firecore | — | — | No suitable public complete pack found; do not substitute unrelated games |

These are image counts in the downloaded packs, not claims that every ROM or every
regional box is covered. For example, the pack deliberately maps both regional
Chaotix dumps to one US box. Some betas share the released game's screenshot.

LaunchBox community packs often have higher-resolution scans and region-specific
boxes. They are also supported when extracted in their normal system/role layout:
`Images/Sega 32X/Box - Front/`, `Images/Sega Genesis/Screenshot - Gameplay/`, etc.
`Named_Boxarts`, `Named_Snaps` and `Named_Titles` are also understood. Matching uses
the identified catalog title, not the user's ROM filename. Exact release names
are preferred over generic titles; beta/prototype images are not selected as a
fallback for a retail release. Regional subfolders are supported. Downloads on
[LaunchBox's forums](https://forums.launchbox-app.com/files/category/14-game-media/)
and [EmuMovies](https://emumovies.com/) may require an account.

## Stronger identification and CD images

MiSTer cartridge indexes already contain CRC32 and size. The included DATs
support SHA-1 matching. For newer or custom entries, place your own DATs in
`library-media/signatures/` or connect an additional folder. Enabled user DATs
take priority for matching hashes. Other games keep using the included data.
The following upstream files are optional updates:

- [Mega Drive](https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/no-intro/Sega%20-%20Mega%20Drive%20-%20Genesis.dat)
- [Master System](https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/no-intro/Sega%20-%20Master%20System%20-%20Mark%20III.dat)
- [Game Gear](https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/no-intro/Sega%20-%20Game%20Gear.dat)
- [SG-1000](https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/no-intro/Sega%20-%20SG-1000.dat)
- [32X](https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/no-intro/Sega%20-%2032X.dat)
- [Pico](https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/no-intro/Sega%20-%20PICO.dat)
- [Sega CD](https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/redump/Sega%20-%20Mega-CD%20-%20Sega%20CD.dat)

These are small **catalog files, not games**. The supported format is the standard
clrmamepro text DAT used by these links. Hash identification finds the catalogued
release first; the pack index or its catalogued title then selects the media.
Unknown hacks are not guessed from a similar filename.

Cartridge identity uses ROM bytes, with SMD interleaving and SMS/GG copier headers
removed. A ZIP/7z with exactly one ROM is identified from that ROM's content.
Archives containing several ROMs have no single library identity and are not
silently treated as their first member.

For CUE/BIN the first Mode 1 data track is hashed, including its raw sectors when
present. The CUE text and audio filenames are not hashed. A renamed CUE and renamed
referenced track still identify the same game. M3U playlists use their first disc.
The MiSTer pack's own CD CRC refers to the CUE text, so **it is intentionally not
used for identifying discs**.

Automatic CD matching currently requires the data bytes to match a DAT entry:
standard Redump split BIN tracks work; an ISO conversion with different sector
layout may not. CHD logical hashes are stable for manual overrides, but are not
Redump per-track hashes and do not provide automatic catalog matching. MegaLD MMI
has no implemented catalog hash resolver. These gaps are shown as missing media,
not filled using the user's path or a guessed title.

Hashes are calculated in cancellable background work when media is requested,
then cached with file size/change timestamps in `data/library.json.hashes`.
Opening menus does not repeatedly read an entire ROM. The hash cache is limited
to 50,000 entries / 16 MiB. Pack images are decoded and scaled in workers; the
24-image display cache is bounded. None of this runs in the emulation/audio loop.

## Release regions

The library shows a flag when an enabled DAT identifies the release by hash
and provides a region. Two regions appear side by side. A globe indicates
World or more than two regions. Game details show the full region field.
An unknown or conflicting release has no flag. The library never guesses
from the filename, language or selected console region.

Previously identified games reuse the fingerprint cache. A new game gets its
flag when the library first identifies it for a preview or cover. Scrolling
does not start an extra scan to fill missing flags.

## Optional local LaunchBox metadata

Download [LaunchBox Metadata.zip](https://gamesdb.launchbox-app.com/Metadata.zip)
and extract `Metadata.xml` into the media folder. This archive contains metadata,
**not the image files**. Only supported Sega/LaserActive platform records are
retained. A compact parsed cache avoids reading the large XML on each start.
Changing the XML invalidates that cache. Initial import is asynchronous and can
take several seconds; games and controls remain available.

The database does not supply ROM hashes itself. Combine it with a MiSTer index or
the DATs above. Alternate catalog titles are supported; ambiguous mappings are
left unresolved rather than choosing an unrelated game.

## Manual changes

EmulationStation `gamelist.xml` imports are not supported. Local hash-based packs
and the LaunchBox database provide automatic metadata. Existing bare Libretro
installations without hash catalogs retain their old exact-name lookup.

Use **Artwork and descriptions** for the selected game to choose a cover/screenshot
or edit its title/description. Save writes a small JSON override under
`data/library.json.media`. New overrides for supported cartridge/disc identities
are keyed by content hash and survive moving or renaming the game. Existing
path-based overrides remain readable. Unsupported identities such as MMI retain
path-based manual overrides. Images remain at the location explicitly selected.

Disconnecting a pack leaves its source files intact. After replacing a pack's
indexes, reopen the emulator to import the updated files.

## Save previews and distribution

Quick slots and named saves have an optional `.preview.png` sidecar. Generating
previews does not alter state format; stale previews are rejected using state
size and modification time. The UI never loads a state just to obtain a picture.

Only the identification DATs and their notices are bundled. MiSTer artwork,
Libretro thumbnails and LaunchBox Metadata.xml are separate downloads.
Artwork remains its owners' property.
