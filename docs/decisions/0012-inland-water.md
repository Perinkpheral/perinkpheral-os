# 0012: Shared physical basemap

Date: 2026-12-04

Status: accepted

Applications select coastline, relief, rivers and lakes independently using the existing
`host_map_t.flags` field. Its zero value draws land and sea. The signature, 44-byte
view structure, projection and 8,128-byte scratch budget all retain their ABI 3 layout.
The new flags require firmware 0.3.0 in the application manifest.

The physical map uses the [existing coastal raster](0004-map-land-data.md)
and worldwide public-domain Natural Earth 1:50m lakes and rivers. The generator
pins both files to the land revision and verifies their SHA-256. It keeps the
source lake rings and omits river segments classified as lake centerlines.
A path index stores bounds, feature kind and scale rank. Coordinates use signed
deltas at one hundredth of a degree. The 1,141 paths occupy 18,256 bytes of
index and 85,450 bytes of coordinates in the main firmware image.

The renderer filters paths by the viewport and river rank. Lakes cover river
lines and island rings restore land. The same 8,128-byte scratch allocation
serves the coastal and inland-water passes. No application file or network
request is required for geography.

The [Natural Earth 1:50m shaded relief raster](https://www.naturalearthdata.com/downloads/50m-raster-data/50m-shaded-relief/)
is pinned by archive SHA-256. The generator averages four-by-four source pixels and
quantizes the result to four tones. The 2,700 by 1,350 cells have an eight-arc-minute
spacing. Flat 32-by-32 tiles share one entry. Other tiles store only nonzero four-pixel packets. The renderer interpolates between sample
centres and applies the display's dithering setting. The relief pass reuses the projection
grid and runs only when requested.

[Source datasets at the pinned revision](https://github.com/nvkelso/natural-earth-vector/tree/ace5fed0eaf3c6c03c951e75b439ba8fffbc218e/geojson)
