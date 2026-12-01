// SPDX-License-Identifier: MIT
package dev.perinkpheral.core.device

import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit

/**
 * A device driven through its development console over USB, for one with no network. Keys are
 * typed one by one (1-4 a short press, q/w/e/r a long press of 1-4), then 'p' returns the
 * panel frame. Needs firmware built with APP_DEV_CONSOLE. The port is configured with stty and
 * read as a file: macOS and Linux.
 */
class UsbConsole(private val port: String) : AutoCloseable {
    private val lines = LinkedBlockingQueue<String>()
    private val input: FileInputStream
    private val output: FileOutputStream

    init {
        // USB Serial/JTAG accepts any speed; raw mode so nothing is translated.
        val flag = if (System.getProperty("os.name").lowercase().contains("mac")) "-f" else "-F"
        val stty = ProcessBuilder("stty", flag, port, "115200", "raw", "-echo").redirectErrorStream(true).start()
        val said = stty.inputStream.bufferedReader().readText()
        if (stty.waitFor() != 0) throw IOException("stty $port: ${said.trim()}")
        input = FileInputStream(File(port))
        output = FileOutputStream(File(port))
        val reader = Thread({
            try {
                input.bufferedReader(Charsets.US_ASCII).forEachLine { lines.put(it) }
            } catch (error: IOException) {
                // the port was closed
            }
        }, "perINKpheral USB console")
        reader.isDaemon = true
        reader.start()
    }

    fun type(key: Char) {
        output.write(key.code)
        output.flush()
    }

    /** The panel frame as rows (true: ink). */
    fun frame(): List<BooleanArray> {
        lines.clear()
        type(DUMP_FRAME_KEY)
        val deadline = System.currentTimeMillis() + FRAME_TIMEOUT_MS
        var width = -1
        var height = -1
        val rows = ArrayList<BooleanArray>()
        while (System.currentTimeMillis() < deadline) {
            val line = lines.poll(deadline - System.currentTimeMillis(), TimeUnit.MILLISECONDS)?.trim() ?: break
            when {
                line.startsWith("FRAME BEGIN") -> {
                    val parts = line.split(Regex("\\s+"))
                    width = parts[2].toInt()
                    height = parts[3].toInt()
                    rows.clear()
                }

                line == "FRAME END" -> {
                    if (width < 0 ||
                        rows.size != height
                    ) {
                        throw IOException("the frame came through incomplete: ${rows.size} rows")
                    }
                    return rows
                }

                width > 0 && line.length == width / 8 * 2 -> {
                    val bytes = ByteArray(line.length / 2) { line.substring(it * 2, it * 2 + 2).toInt(16).toByte() }
                    // A set bit is white in the frame.
                    rows += BooleanArray(width) { x -> (bytes[x shr 3].toInt() shr (7 - (x and 7))) and 1 == 0 }
                }
            }
        }
        throw IOException("no frame from the device: is the firmware built with APP_DEV_CONSOLE?")
    }

    override fun close() {
        input.close()
        output.close()
    }

    companion object {
        private const val DUMP_FRAME_KEY = 'p'
        private const val FRAME_TIMEOUT_MS = 10_000L
        private const val REOPEN_PAUSE_MS = 300L
        private const val IDLE_PAUSE_MS = 50L

        /**
         * Hands on what the console prints for `seconds`. Opening the port does not reset the board,
         * so a running device is watched as it runs; a flash resets it, the port disappears briefly
         * and is reopened.
         */
        fun follow(port: String, seconds: Double, said: (String) -> Unit) {
            val end = System.currentTimeMillis() + (seconds * 1000).toLong()
            val buffer = ByteArray(4096)
            val flag = if (System.getProperty("os.name").lowercase().contains("mac")) "-f" else "-F"
            while (System.currentTimeMillis() < end) {
                try {
                    val stty = ProcessBuilder(
                        "stty",
                        flag,
                        port,
                        "115200",
                        "raw",
                        "-echo",
                    ).redirectErrorStream(true).start()
                    stty.inputStream.readBytes()
                    if (stty.waitFor() != 0) throw IOException("$port is not there")
                    FileInputStream(File(port)).use { input ->
                        while (System.currentTimeMillis() < end) {
                            if (input.available() == 0) {
                                Thread.sleep(IDLE_PAUSE_MS)
                                continue
                            }
                            val count = input.read(buffer)
                            if (count < 0) break
                            said(String(buffer, 0, count, Charsets.UTF_8))
                        }
                    }
                } catch (error: IOException) {
                    Thread.sleep(REOPEN_PAUSE_MS)
                }
            }
        }
    }
}
