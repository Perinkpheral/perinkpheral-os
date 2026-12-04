# 0012: Shared physical basemap

Date: 2026-12-04

Status: accepted

Every `gfx_draw_map()` call draws the physical basemap, including lakes and rivers.
Installed applications receive the updated geography with the firmware. The ABI
signature, view structure, coordinate projection and scratch budget are unchanged.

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

[Source datasets at the pinned revision](https://github.com/nvkelso/natural-earth-vector/tree/ace5fed0eaf3c6c03c951e75b439ba8fffbc218e/geojson)
