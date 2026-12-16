idf_component_register(SRCS "gfx.c" "gfx_icons.c" "gfx_icon_art.c" "font_square.c"
                       INCLUDE_DIRS "include" "fonts")

# Built for speed, unlike most of the firmware: every frame is drawn here and by the map.
# With the map at -O2 too, a frame of the ISS map took 606-622 ms instead of 724-730 ms on
# the device, for 3.1 KB of the main image and 0.6 KB of recovery
# (docs/decisions/0020-speed-built-drawing-and-interpreter.md).
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
