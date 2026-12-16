# 0018. Drawing by bytes, a shorter fit, no census for a value that does not grow; the map's cost

- Date: 2026-12-16
- Status: accepted

## Context

A review of the firmware for work that costs more than its result found four places:

- `gfx_fill` set each pixel through `gfx_pixel`, which locates, clips and shades it
  again. Every rectangle, frame, picture, QR code, map lake and text glyph is drawn
  through it; text drew every dot of a glyph as its own fill.
- `gfx_fit_text` measured the whole text with the dots at every cut, from the longest
  down: quadratic in the length of the text. Lists fit each row on every draw.
- `kv_set` counted what the application keeps before every write (`stored_bytes`). The
  census walks `nvs_entry_find` over the `appkv` partition: ESP-IDF v5.5.5
  (`Storage::nextEntry`, `Page::findItem` without a key) reads every entry of every page
  from flash, about 1,700 entries in 56 KiB.
- `gfx_draw_bitmap()` and `gfx_draw_bitmap_file()` set each pixel through `gfx_pixel`.
  Donut and Life hand over a whole screen this way on every draw.
- A kit cell's picture scaled down to its row was drawn a pixel at a time.
- Finding the values of removed applications called `stat()` on the application's folder
  once for every value in the partition, not once for every namespace.
- The map service was not measured beyond the coastal pass of `bench_map`.

## Decision

1. `gfx_fill` writes a row a byte at a time; the edge bytes keep the bits outside the
   rectangle. The shade's pattern is one byte per row. Each pixel gets what
   `gfx_pixel` would give it.
2. A glyph is drawn as one rectangle per run of dots in a row, as pictures and icons
   already are.
3. `gfx_fit_text` finds its cut by binary search. A cut is between characters, so the
   characters before it are read the same with the dots after them, and a longer cut
   is never narrower: the search finds the cut that trying every cut found. The space
   rule is applied to the longest fitting cut.
4. The dither pattern moves to `gfx_shade_inks()` in `gfx.h`, one definition for `gfx`
   and the map.
5. A value no larger than the one it replaces under the same key is written without the
   census. Every value passed the limit when written, and the limits only grow, so the
   total stays within the limit. A new value, or one that grows, is counted as before.
6. The map writes and reads its pixels in the surface's bytes, not through
   `gfx_pixel` and `gfx_get`.
7. Bitmaps of applications, from memory or a file, and a kit cell's scaled picture are
   drawn as one rectangle per run of inked pixels in a row.
8. The search for values of removed applications asks about a namespace once while its
   values follow one another, and not at all for a name already listed.
9. Line breaking in the kit measures a line once per word, not twice.
10. A refresh finds the changed part of the frame once, not twice. It runs after the
    processor has returned to its idle speed.

ESP-IDF already skips the flash write of a value equal to the stored one
(`Storage::writeItem`, `cmpMultiPageBlob`, `cmpItem`). No change is needed for that.

## Evidence

All pictures are the same bytes as before:

- `test_gfx`: 20,000 random fills against `gfx_pixel` on viewports and the whole buffer,
  every shade; 20,000 random texts against the fit by every cut (Latin, Cyrillic, the
  degree sign, a currency, spelled and missing signs, broken UTF-8).
- A differential run against the previous `gfx.c`: 20,000 random drawings (fills,
  frames, text in both families and every size, viewports, shades) and 200,000 fits,
  hashed: equal. A changed dither comparison or space rule changes the hash.
- `bench_map` pictures of its six views: equal.
- A kit cell's scaled picture drawn by runs against the previous loop: 50,000 random
  pictures, sizes and shades, equal.
- Simulator: firmware 47 pictures, examples 2, perinkpheral-apps 947: 0 failed.
  `app-check` of perinkpheral-apps: 300 checks, 0 failed.

Host timings, Apple silicon, `-O2`, the mean of 2,000 runs (gfx) or 30 runs (map):

| Work | Before | After |
| --- | --- | --- |
| Clear a 400 x 280 viewport | 238 us | 2.4 us |
| Shaded fill 390 x 100 | 80 us | 0.9 us |
| `12:34` at 110 px | 13.4 us | 1.7 us |
| A 22 px text line | 2.4 us | 2.2 us |
| `gfx_fit_text`, a 57-byte line into 120 px | 18.2 us | 2.4 us |

The ESP32-C6 is not measured. At 160 MHz the host's work takes roughly 30 to 60 times
as long: a viewport clear about 10 ms before, well under 1 ms after.

The map, host, 400 x 260, land shade 4, the same views as `bench_map`; the parts are the
differences of runs with the layers added one at a time:

| View | Coastline | + Relief | + Rivers, lakes | Total before | Total after |
| --- | --- | --- | --- | --- | --- |
| World | 4.1 ms | - | - | 4.4 ms | 4.1 ms |
| Tokyo, 2,000 km | 5.4 ms | 1.2 ms | 2.6 ms | 10.0 ms | 9.2 ms |
| Istanbul, 300 km | 3.3 ms | 2.0 ms | 0.1 ms | 6.0 ms | 5.4 ms |
| Moscow, 1,000 km | 4.9 ms | 2.3 ms | 3.3 ms | 10.5 ms | 10.5 ms |
| Limassol, 150 km | 2.7 ms | 0.6 ms | 0.0 ms | 3.5 ms | 3.3 ms |
| 85 N, 25 km a pixel | 19.0 ms | 2.2 ms | 2.7 ms | 24.5 ms | 23.8 ms |

- The pixel writes were a small part: the map is 0 to 10 % faster.
- A profile of the Moscow view: land decoding (`map_land_next`) about a quarter,
  rivers and lakes about a quarter (`map_project_place` with two 24-step CORDICs for
  every point of every path in view), the land cell of a pixel (`cell_position`), the
  relief shade and the search in a land row (`map_land_at`) most of the rest.
- `bench_map`'s C6 estimate leaves out rivers, lakes and relief. Scaled from its
  coastal estimate, they add about 100 ms to the Moscow view: a detailed map is in the
  order of 300 ms of the processor at 160 MHz.
- Land blocks are decoded from their first row in every band of 32 screen rows that
  needs them: a block crossed by several bands is decoded several times. Rows decoded
  against rows needed, coastline only:

  | View | Blocks started | Rows decoded | Rows needed | Ratio |
  | --- | --- | --- | --- | --- |
  | World | 172 | 7,444 | 7,407 | 1.0 |
  | Tokyo, 2,000 km | 93 | 5,765 | 2,748 | 2.1 |
  | Istanbul, 300 km | 15 | 711 | 381 | 1.9 |
  | Moscow, 1,000 km | 52 | 3,100 | 1,402 | 2.2 |
  | Limassol, 150 km | 12 | 481 | 212 | 2.3 |
  | 85 N, 25 km a pixel | 310 | 19,565 | 3,377 | 5.8 |

- The renderer's scratch uses 8,106 of its 8,128 bytes (`MAP_SCRATCH_BYTES`). Bands of
  64 rows would need about 9,900 bytes and of 128 rows about 13,600, taken from the
  application's area; decoding each block once for all bands would need the cursors of
  every band at once.

Not adopted for the map, as each changes pixels or needs memory: cheaper projection of
water points, a decoder state kept across bands, an incremental land cell along a
cursor.

## Consequences

- Drawing costs what its bytes cost; the processor's time of a frame no longer grows
  with the area of the rectangles drawn.
- A same-size `kv_set`, the usual state save, reads one entry instead of the whole
  partition. A storage that cannot be enumerated no longer refuses such a write; NVS
  reports its own errors.
- Host tests: `test_gfx`, `test_app_kv`.

## Update 2026-12-16: the map's time on the device

A frame of the ISS application with its map took 724-730 ms of `app_on_draw()` on the
device, all at `-Os`; with `gfx` and `map` built with `-O2`, 606-622 ms
([0020](0020-speed-built-drawing-and-interpreter.md)). Neither the decoding nor the water's
projection was measured apart.

Most of that was division. On the world map `cell_position` asked `map_pixel_cell` for
every pixel it answered, and `map_pixel_cell` divides 64-bit numbers there; the C6 has no
64-bit division and calls `__divdi3`. The drawing now takes the same quotient in 32 bits,
`(2 px + 1) * whole + (2 px + 1) * part / w`, with `whole` and `part` the quotient and
remainder of `CELLS_ACROSS / 2` by the width (the rows likewise, by the height), worked
out once a map. It equals the 64-bit quotient for every size from 1 to 4096 and every
pixel from `-size` to `2 * size`: 25,171,968 values compared. `test_map` checks the world at
seven sizes against `map_pixel_cell` pixel for pixel; `bench_map`'s six views are the same
bytes.

The same frame took 354-370 ms of `app_on_draw()` on the device, `gfx`, `map` and `wasm3`
at `-O2`, over seven frames with the map in two runs. A run timed with the cycle counter
(`esp_cpu_get_cycle_count`, not kept) split the world map into:

| Part | Time |
| --- | --- |
| The bands | 303-306 ms |
| of which the land decoded (`map_land_next`) | 117-118 ms |
| of which the columns started | 3.9 ms |
| Shades and the coastline (`finish`) | 45-51 ms |
| Rivers and lakes | none on this map |

The rest of the bands, about 180 ms, answers pixels one at a time: the cell, a binary
search in the land row, the bit. The azimuthal maps of Earthquakes and AirTraffic were not
drawn in the timed runs; their 64-bit divisions in `map_project_place` (four a point of
water), `map_row_cosine` and `prepare_grid` remain.

## Reopen when

- The map's time is measured on the device: decide then whether its decoding or the
  water's projection is worth memory or a change of pixels. The world map's parts were
  measured on 2026-12-16 (above); the azimuthal maps' are not.
- A limit of the contract is lowered, or a value is written into an application's
  namespace without the check: then a value that does not grow may exceed it.
