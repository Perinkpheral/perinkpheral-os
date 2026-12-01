// SPDX-License-Identifier: MIT
package dev.perinkpheral.core.simulator

import java.io.File

/**
 * The port a simulator answers on when no one knows it beforehand: started with `--port 0` it
 * binds a system-chosen port and writes the number to `--port-file`. Choosing a port first and
 * binding later can lose it to another process in between.
 */
object SimulatorPort {
    /** The `--port` value for a system-chosen port. */
    const val ANY = 0

    /** The port in the file, or null while the simulator has not written it. The simulator
     * renames the file into place whole; anything else found there is not a port yet. */
    fun read(file: File): Int? {
        val text = try {
            file.readText()
        } catch (error: java.io.IOException) {
            return null
        }
        // The line end is written with the number: without it the file is incomplete.
        if (!text.endsWith("\n")) return null
        return text.trim().toIntOrNull()?.takeIf { it in 1..65535 }
    }
}
