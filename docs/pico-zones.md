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
