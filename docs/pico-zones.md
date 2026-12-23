# Pico zone files, version 1

One UTF-8 `<full-ROM-SHA256>.pico-zones.json` per ROM, in the configured Pico zones
folder. Use all 64 lowercase hexadecimal characters. The loader opens that exact
file; its name is the SHA-256 of the full ROM after applying patches. It does not
scan other maps or build an index. The human-readable name stays in `title`.
Rename older descriptive filenames to this format, without changing their contents.
For another verified ROM revision, place its map under that revision's full hash.
The hash is not duplicated inside the JSON. Example map contents:

```json
{
  "version": 1,
  "title": "My Storyware",
  "coordinate_space": "raw-pen-10bit",
  "coverage": "partial",
  "source": "Manual verification",
  "book": {"bounds": [60, 760, 413, 1011], "last_page": 5},
  "pages": [{"page": 1, "hardware_page": 1,
             "rectangles": [{"id": 1, "bounds": [100, 800, 140, 840]}]}]
}
```

`bounds` means `[x0,y0,x1,y1]`, with exclusive upper edges. Finite fractional
coordinates are supported: lower bounds are 0–1023; exclusive upper bounds may be 1024. Preserve rectangle order and repeated
IDs. Page numbers are physical 0–6 (0 is the cover); `hardware_page` can be 0–7.
Hardware value 7 selects the special sensor pattern 0x2a, not an ordinary seventh page.
A page may override `bounds`; an omitted page has the book bounds and its own index
as hardware page. `last_page` is 0–6. Coverage is `unknown`, `partial`, `complete` or
`no-fixed-zones`; it describes evidence, not emulator compatibility.

Limits: 2 MiB per file, 16384 rectangles in one active map. Invalid geometry is not used. Other filenames are ignored.
Image pack metadata has priority for bounds. Explicit zone-map page wiring and
last-page values have priority over image metadata. Zones also work without images.

`tools/convert-pico-zones.py SOURCE DESTINATION` converts existing SPE v2 zone packs
without modifying them. Images and ROMs are neither read nor copied by that tool.

## Creating a map manually

1. Calculate the full ROM hash using the [page-pack instructions](sega-pico.md#creating-a-page-pack-manually).
   Create `<hash>.pico-zones.json` in the folder selected under **Settings → Packs → Pico zones** in the gamepad interface (including Android) or **Settings → Folders → Pico zones** on desktop. Start from
   the JSON example above; do not make a separate file for each page.
2. Set `title`, the calibrated book bounds and the verified `last_page`. Add one
   `pages` entry per page you have actually mapped. Use `rectangles: []` for an
   explicitly listed page with no rectangles. Keep `coverage` as `partial` until
   the intended coverage has been verified; an empty list alone does not prove
   that a game has no fixed zones.
3. Determine each interactive area's bounds from observed game behavior or verified
   cartridge data. A drawing on the paper is not necessarily the game's exact
   hit area. Zones only display hints: their IDs and rectangles do not create an
   action, change collision detection or patch the game.
4. Enter raw pen coordinates, **not image pixels**. If the full image is W×H pixels
   and its calibrated bounds are `[x0,y0,x1,y1]`, an image edge `(u,v)` maps to:

   ```text
   raw_x = x0 + u / W * (x1 - x0)
   raw_y = y0 + v / H * (y1 - y0)
   ```

   For example, on a 706×502 image with default `[60,760,413,1011]` bounds, the
   pixel rectangle `[80,80,160,160]` maps to `[100,800,140,840]`. Use these values
   in `rectangles[].bounds`. Fractional boundaries are accepted. With an image
   pack loaded, use its effective page bounds, including any page override.
5. Assign non-negative integer IDs (for a new manual map, 1, 2, 3… is sufficient).
   When importing known data, keep its IDs and rectangle order; repeated IDs are
   allowed. Do not invent `hardware_page` remapping without evidence.
6. Reload the game and enable zone display in the Book window. Verify each outline
   against both the scan and the game's response at its edges and center. Lua's
   `input.getPico()` exposes current raw `x`/`y` if you need to inspect actual pen
   input. Save files as UTF-8 and check JSON syntax (no comments or trailing commas).

A different ROM hash needs its own file. Reuse an existing map only after verifying
that the other revision/translation has the same page wiring and geometry.
Image scans are optional; zones can be created and checked without them.
