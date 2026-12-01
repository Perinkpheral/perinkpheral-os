# Wasm3 v0.9.0 (https://github.com/wasm3/wasm3, MIT), the interpreter core
# only: no WASI, no libc bindings. The sources in wasm3/ carry two local
# changes, described in README.md; everything else the device needs is set
# from here.
set(wasm3_dir "wasm3")
set(wasm3_sources
    "m3_bind.c" "m3_code.c" "m3_core.c" "m3_env.c" "m3_exec.c"
    "m3_function.c" "m3_info.c" "m3_module.c" "m3_parse.c" "m3_validate.c")
list(TRANSFORM wasm3_sources PREPEND "${wasm3_dir}/")

idf_component_register(SRCS ${wasm3_sources} "m3_budget_compile.c" "m3_area.c"
                       INCLUDE_DIRS "${wasm3_dir}" "."
                       PRIV_REQUIRES heap)

target_compile_definitions(${COMPONENT_LIB} PUBLIC
    # All of the interpreter's memory comes from the application area
    # (m3_area.c), not from the host's heap.
    d_m3ApplicationArea=1
    # The platform: wasm3's small-device code paths.
    ESP32
    # Keeps wasm3 from pinning every operation into RAM: on the C6 code
    # runs from flash and RAM is what applications are short of.
    M3_IN_IRAM)

# The limits, shared with the simulator and the host tests (m3_limits.h):
# included first in wasm3 and in every component that includes its headers.
target_compile_options(${COMPONENT_LIB} PUBLIC
    "SHELL:-include ${CMAKE_CURRENT_LIST_DIR}/m3_limits.h")

# Built for size like the rest of the firmware. Measured on the device with
# a loop of arithmetic, memory and calls: -O2 was 7 % faster (359 ms
# against 385 ms) and 12.7 KB larger, and flash is what runs out first.
# The warnings are upstream's.
target_compile_options(${COMPONENT_LIB} PRIVATE -Os -w)
