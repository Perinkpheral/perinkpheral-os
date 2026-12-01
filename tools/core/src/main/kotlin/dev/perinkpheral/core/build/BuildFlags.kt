// SPDX-License-Identifier: MIT
package dev.perinkpheral.core.build

/**
 * How an application is compiled and linked, defined once. The build uses them, the SDK's
 * CMake module asks for them (`tools/perinkpheral flags`), and the CLion plugin writes them
 * into its toolchain file, so an IDE compiles what the device gets.
 */
object BuildFlags {
    /** The largest memory a module may declare: one standard wasm page. A module is linked
     *  with its stack and data only (one-byte pages, `--page-size=1`); the rest of the
     *  application area belongs to the interpreter. */
    const val WASM_PAGE = 65536

    /** The ABI 3 application-area floor, not a guarantee that every module fits:
     *  the module's memory and the interpreter's together (M3_AREA_BYTES of firmware/components/wasm3/m3_area.h). */
    const val APP_AREA = 112 * 1024

    /** The stack at the bottom of the memory. */
    const val APP_STACK = 8192

    const val TARGET = "--target=wasm32"

    /** No C library, built for size, every warning an error. */
    val compile = listOf("-nostdlib", "-ffreestanding", "-fno-builtin", "-Oz", "-flto", "-Wall", "-Wextra", "-Werror")

    /** Linker flags: no entry, unreferenced code dropped, memory sized to the stack and data,
     *  not growable. */
    val linker = listOf(
        "-Wl,--no-entry",
        "-Wl,--strip-all",
        "-Wl,--gc-sections",
        "-Wl,--page-size=1", // one-byte pages: the memory is what is needed, to the byte
        "-Wl,--no-growable-memory",
        "-Wl,-z,stack-size=$APP_STACK",
        "-Wl,--stack-first",
    ) // the stack below the data: an overflow leaves the memory and traps

    /** The link step alone, as a build system runs it: the driver needs -nostdlib and -flto again,
     * since there is no C library and the code is link-time optimized. */
    val link = listOf("-nostdlib", "-flto") + linker

    /** A list as CMake reads it. */
    fun cmake(flags: List<String>): String = flags.joinToString(";")
}
