// SPDX-License-Identifier: MIT
package dev.perinkpheral.core.build

import dev.perinkpheral.core.BuildError
import dev.perinkpheral.core.Json
import java.io.File
import java.nio.file.Files

/** A built package: its name, its checked manifest, its folder; `memoryEnd` is where the module's stack and data end in its page. */
class Built(val name: String, val manifest: Map<*, *>, val dir: File, val memoryEnd: Long = 0)

/**
 * Builds an application: C sources to app.wasm and its package, checked by the rules
 * Perinkpheral OS applies and measured against the device's capacity. The compiler is clang of
 * wasi-sdk, with BuildFlags.
 */
class AppBuilder(private val sdk: Sdk, private val wasiSdk: File, private val say: (String) -> Unit) {
    private val check = ManifestCheck(sdk)
    private val moduleMax = sdk.limit("MODULE_MAX_BYTES")
    private val fileNameMax = sdk.limit("FILE_NAME_MAX")
    private val filesMax = sdk.limit("FILES_MAX_BYTES")
    private val writerFilesMax = sdk.limit("FILES_WRITER_MAX_BYTES")
    private val settingValueMax = sdk.limit("SETTING_VALUE_MAX")
    private val fileBlock = sdk.limit("FILE_BLOCK_BYTES")

    internal fun checkManifest(appDir: File): Map<*, *> = check.check(appDir)

    /** The device space a file of so many bytes takes: whole blocks. */
    private fun takenBy(size: Long): Long = (size + fileBlock - 1) / fileBlock * fileBlock

    private fun tool(name: String): File {
        val file = File(File(wasiSdk, "bin"), name)
        if (!file.exists() && !File(file.path + ".exe").exists()) {
            throw BuildError("no $name in ${File(wasiSdk, "bin").path}")
        }
        return if (file.exists()) file else File(file.path + ".exe")
    }

    /**
     * Writes strings.h, strings.c and pictures.h into `into`, for an editor to read the code.
     * They are made of the work in progress (an unused string, a lagging translation), which the
     * build itself refuses. When they cannot be made, `into` is left as it was so the editor
     * keeps its names.
     */
    fun headers(given: File, givenInto: File) {
        val appDir = given.absoluteFile
        val into = givenInto.absoluteFile
        val made = Files.createTempDirectory("perinkpheral-headers").toFile()
        try {
            val pictures = File(appDir, "pictures")
            if (pictures.isDirectory) Pictures.make(pictures, File(made, "pictures.h"))
            Strings(sdk, check).make(appDir, made, isStrict = false)
            into.mkdirs()
            // Unchanged headers must not rebuild other applications after a CMake reconfigure.
            for (name in GENERATED) {
                val generated = File(made, name)
                val destination = File(into, name)
                if (!generated.isFile) {
                    destination.delete()
                } else if (!destination.isFile || !generated.readBytes().contentEquals(destination.readBytes())) {
                    generated.copyTo(destination, overwrite = true)
                }
            }
        } finally {
            made.deleteRecursively()
        }
    }

    /** Builds `appDir` into `outDir`: app.wasm, manifest.json, the files and the language
     * tables. Throws BuildError with the reason on failure. */
    fun build(given: File, givenOut: File): Built {
        val appDir = given.canonicalFile
        val outDir = givenOut.canonicalFile
        val manifest = check.check(appDir)
        prepareOutput(appDir, outDir, manifest["name"] as String)
        val wasm = File(outDir, MODULE)
        // A failed build must not leave a package that appears finished, and a file the application no longer has must not stay in the package.
        for (name in packageFiles(outDir)) File(outDir, name).takeIf { it.isFile }?.delete()
        wasm.delete()
        val strings = Strings(sdk, check)
        val memoryEnd = compile(appDir, wasm, strings, manifest)
        try {
            val module = Wasm(wasm)
            val writesFiles = manifest["writes_files"] == true
            checkModule(wasm, module, manifest["system"] == true, writesFiles)
            misspelledHandlers(appDir)
            checkHandlers(wasm, module, manifest)
            val moduleBytes = wasm.length()
            if (moduleBytes > moduleMax) {
                throw BuildError("${wasm.path}: the module is $moduleBytes bytes, at most $moduleMax fit on the device")
            }
            // As written, and the least firmware it runs on: the latest of the calls it makes. A manifest
            // may ask for more (for a behaviour, not a call), never less.
            val calls = module.imports.filter { it.first == HOST_MODULE }.map { it.second }
            val (needed, byCall) = sdk.firmwareFor(calls + module.exports + sdk.manifestFeatures(manifest))
            val declared = manifest["firmware"] as? String
            val firmware = if (declared != null &&
                versionNumber(declared)!! > versionNumber(needed)!!
            ) {
                declared
            } else {
                needed
            }
            val firmwareLine = when {
                declared == firmware -> "  firmware $firmware or later, as the manifest says"
                byCall == "RESPONSE_FORMAT" -> "  firmware $firmware or later, for response format selection"
                byCall == "POLL_MANUAL" -> "  firmware $firmware or later, for manual polls"
                byCall == "POLL_METHOD" -> "  firmware $firmware or later, for a poll's method or body"
                byCall == "SETTINGS_TWELVE" -> "  firmware $firmware or later, for more than eight settings"
                byCall != null -> "  firmware $firmware or later, for $byCall"
                else -> "  firmware $firmware or later"
            }
            val stamped = LinkedHashMap(manifest).apply { put("firmware", firmware) }
            File(outDir, MANIFEST).writeText(Json.pretty(stamped) + "\n")
            var filesBytes = copyDataFiles(appDir, outDir)
            // The authorities it trusts for its own requests: package files, validated as certificates.
            for (file in (manifest["certificates"] as? List<*>).orEmpty()) {
                Certificates.read(File(File(appDir, "files"), file as String), sdk.limit("CERTIFICATE_MAX_BYTES"))
            }
            // The language tables beside English, as package files.
            for ((code, table) in strings.tables) {
                File(outDir, "strings.$code").writeBytes(table)
                filesBytes += takenBy(table.size.toLong())
            }
            for ((code, words) in strings.manifests) {
                File(outDir, "manifest.$code").writeText(words)
                filesBytes += takenBy(words.toByteArray().size.toLong())
            }
            val packaged = packageFiles(outDir)
            if (packaged.size > PACKAGE_FILES_MAX) {
                throw BuildError(
                    "${appDir.path}: a package may contain at most $PACKAGE_FILES_MAX files, including generated tables",
                )
            }
            for (name in listOf(MANIFEST) + strings.manifests.keys.map { "manifest.$it" }) {
                if (File(outDir, name).length() > MANIFEST_MAX_BYTES) {
                    throw BuildError("${appDir.path}: packaged $name exceeds $MANIFEST_MAX_BYTES bytes")
                }
            }
            val filesLimit = if (writesFiles) writerFilesMax else filesMax
            if (filesBytes > filesLimit) {
                throw BuildError(
                    "${appDir.path}: its files take $filesBytes bytes on the device - each a whole " +
                        "number of $fileBlock-byte blocks - and an application " +
                        (
                            if (writesFiles) {
                                "that writes files may have $filesLimit, those it writes included"
                            } else {
                                "may have $filesLimit"
                            }
                            ),
                )
            }
            report(wasm, module, filesBytes, filesLimit, memoryEnd, settingsStoreBytes(manifest), firmwareLine)
        } catch (error: Exception) {
            // A module that fails a check, or a package that could not be written, is removed.
            wasm.delete()
            throw error
        }
        return Built(manifest["name"] as String, manifest, outDir, memoryEnd)
    }

    private fun prepareOutput(appDir: File, outDir: File, name: String) {
        if (appDir.toPath().startsWith(outDir.toPath())) {
            throw BuildError("${outDir.path}: output must not be the source folder or contain it")
        }
        val entries = outDir.listFiles().orEmpty()
        val marker = File(outDir, OUTPUT_MARK)
        if (entries.isNotEmpty() && !marker.isFile) {
            // Older packages predate the ownership mark. Source trees and unrelated directories must
            // never be adopted as disposable build output.
            val oldManifest = runCatching { Json.parse(File(outDir, MANIFEST).readText()) as? Map<*, *> }.getOrNull()
            val module = File(outDir, MODULE)
            val wasmMagic = module.isFile && module.inputStream().use {
                it.readNBytes(4).contentEquals(byteArrayOf(0, 97, 115, 109))
            }
            val hasSources = entries.any {
                it.isDirectory || it.extension in setOf("c", "h", "cpp", "hpp") ||
                    it.name == "CMakeLists.txt"
            }
            if (oldManifest?.get("name") != name || !wasmMagic || hasSources) {
                throw BuildError(
                    "${outDir.path}: non-empty output is not a built application package; use an empty folder",
                )
            }
        }
        if (!outDir.isDirectory && !outDir.mkdirs()) throw BuildError("cannot create output ${outDir.path}")
        marker.writeText("perinkpheral application package\n")
    }

    /** The application's own C files, in the order they are compiled. */
    private fun sources(appDir: File): List<File> =
        appDir.listFiles().orEmpty().filter { it.isFile && it.name.endsWith(".c") }.sortedBy { it.path }

    /** Compiles; returns where the module's data ends in its memory. */
    private fun compile(appDir: File, wasm: File, strings: Strings, manifest: Map<*, *>): Long {
        val sources = sources(appDir)
        if (sources.isEmpty()) throw BuildError("no .c files in ${appDir.path}")
        val library = sdk.library.listFiles().orEmpty().filter {
            it.isFile && it.name.endsWith(".c")
        }.sortedBy { it.path }
        val command = mutableListOf(tool("clang").path, BuildFlags.TARGET)
        command += BuildFlags.compile
        command += listOf("-I" + sdk.sdk.path, "-I" + sdk.library.path)
        command += BuildFlags.linker
        command += listOf("-o", wasm.path)
        command += (sources + library).map { it.path }
        // The linker map gives where the module's data ends in memory: the binary does not say,
        // since zero-initialised data is not written out.
        val scratch = Files.createTempDirectory("perinkpheral-build").toFile()
        try {
            val pictures = File(appDir, "pictures")
            if (pictures.isDirectory) {
                val constants = Pictures.make(pictures, File(scratch, "pictures.h"))
                Unused.check(appDir, constants, "pictures")
                command += "-I" + scratch.path
            }
            val stringsSource = strings.make(appDir, scratch, isStrict = true, manifest = manifest)
            if (stringsSource != null) command += listOf(stringsSource.path, "-I" + scratch.path)
            val map = File(scratch, "app.map")
            command += "-Wl,-Map=" + map.path
            if (run(command, appDir) != 0) throw BuildError("${appDir.path} did not compile")
            val placed = Regex("""^\s*([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+\.\w+\s*$""", RegexOption.MULTILINE)
                .findAll(map.readText())
            return placed.maxOfOrNull { it.groupValues[1].toLong(16) + it.groupValues[2].toLong(16) } ?: 0
        } finally {
            scratch.deleteRecursively()
        }
    }

    /** Runs a command, passing its output on line by line; returns its exit code. */
    private fun run(command: List<String>, directory: File): Int {
        val process = ProcessBuilder(command).directory(directory).redirectErrorStream(true).start()
        process.inputStream.bufferedReader().forEachLine { say(it) }
        return process.waitFor()
    }

    private fun checkModule(wasm: File, module: Wasm, asksForSystem: Boolean, writesFiles: Boolean) {
        module.checkTypes(sdk.contract)
        val floats = floatOperations(wasm)
        if (floats.isNotEmpty()) {
            throw BuildError(
                "${wasm.path} uses floating point (${floats.take(4).joinToString(", ")}). The device's " +
                    "interpreter has none, and the application would stop there: keep numbers as integers - tenths, " +
                    "hundredths - the way sdk/lib/app_values.h reads them",
            )
        }
        val offered = sdk.imports()
        val system = sdk.imports("HOST_SYSTEM_IMPORT")
        for ((moduleName, name) in module.imports) {
            if (moduleName == HOST_MODULE && name in system && !asksForSystem) {
                throw BuildError(
                    "the module imports $name, which is the system API: an application that wants it " +
                        "says \"system\": true in its manifest",
                )
            }
            if (moduleName == HOST_MODULE && name == FILE_WRITE && !writesFiles) {
                throw BuildError(
                    "the module imports $name: an application that writes files says " +
                        "\"writes_files\": true in its manifest, and the device keeps ${writerFilesMax / 1024} KB free for it",
                )
            }
            if (moduleName != HOST_MODULE || name !in offered + system) {
                throw BuildError("the module imports $moduleName.$name, which Perinkpheral OS does not offer")
            }
        }
        val memoryBytes = module.memoryBytes ?: throw BuildError("the module has no memory")
        if (memoryBytes > BuildFlags.WASM_PAGE || module.memory?.second != module.memory?.first) {
            throw BuildError(
                "the module's memory is $memoryBytes bytes: it must not grow and must be " +
                    "at most ${BuildFlags.WASM_PAGE}",
            )
        }
    }

    /** The floating point operations in the module's code, as the disassembler names them. */
    private fun floatOperations(wasm: File): List<String> {
        val process = ProcessBuilder(tool("llvm-objdump").path, "-d", wasm.path).redirectErrorStream(true).start()
        val listing = process.inputStream.bufferedReader().readText()
        if (process.waitFor() != 0) throw BuildError("llvm-objdump: ${listing.trim().take(400)}")
        // The disassembler prints the plain "select" as "f32.select"; it is not a float operation.
        return Regex("""\b(?:f(?:32|64)\.(?!select\b)\w+|[\w.]+_f(?:32|64)\w*)""").findAll(listing)
            .map { it.value }.toSortedSet().toList()
    }

    /** A function named like a handler that is none: the build would drop it silently. */
    private fun misspelledHandlers(appDir: File) {
        val known = sdk.knownHandlers
        for (file in sources(appDir)) {
            for (match in Regex("""\b(app_on_\w+)\s*\([^;{}()]*\)\s*\{""").findAll(file.readText())) {
                val name = match.groupValues[1]
                if (name !in known) {
                    throw BuildError(
                        "${file.path}: $name() is not a handler Perinkpheral OS calls. Its handlers: " +
                            known.sorted().joinToString(", "),
                    )
                }
            }
        }
    }

    /** Every handler the module asks for must have a trigger. */
    private fun checkHandlers(wasm: File, module: Wasm, manifest: Map<*, *>) {
        val exports = module.exports.toSet()
        val known = sdk.knownHandlers
        for (name in exports.sorted()) {
            if (name.startsWith("app_") && name !in known && name != "app_strings_buffer") {
                throw BuildError(
                    "${wasm.path} exports $name(), which Perinkpheral OS never calls: its handlers are " +
                        known.sorted().joinToString(", "),
                )
            }
        }
        val called = module.imports.filter { it.first == HOST_MODULE }.map { it.second }.toSet()
        for ((call, handler) in ANSWERED_BY.toSortedMap()) {
            if (call in called && handler !in exports &&
                !(call == "http_send" && manifest["format"] in setOf("xml", "json") && "app_on_document" in exports)
            ) {
                throw BuildError("${wasm.path} calls $call() and has no $handler() for what comes of it")
            }
        }
        ((manifest["polls"] as? List<*>) ?: emptyList<Any>()).forEachIndexed { number, poll ->
            val picks = (poll as Map<*, *>)["pick"].let { it is List<*> && it.isNotEmpty() }
            val handler = if (picks) "app_on_picked" else "app_on_data"
            if (handler !in exports &&
                !(
                    handler == "app_on_data" && (poll["format"] ?: manifest["format"]) in setOf("json", "xml") &&
                        "app_on_document" in exports
                    )
            ) {
                throw BuildError(
                    "${wasm.path}: poll $number of the manifest ${if (picks) "has \"pick\"" else "has no \"pick\""}, " +
                        "and the module has no $handler()",
                )
            }
        }
        if ("app_on_data" in exports && "app_data_buffer" !in exports) {
            throw BuildError(
                "${wasm.path} has app_on_data() and no app_data_buffer(): link sdk/lib/app_data.c or " +
                    "export a buffer of HOST_DATA_CHUNK_MAX bytes",
            )
        }
        if ((manifest["intents"] as? List<*>)?.isNotEmpty() == true && "app_on_intent" !in exports) {
            throw BuildError("${wasm.path}: the manifest asks for intents and the module has no app_on_intent()")
        }
        val graphics = called.filter { it.startsWith("gfx_") || it.startsWith("ui_") }
        check(graphics.all { it in DRAWING_CALLS || it in MEASURING_CALLS || it == "gfx_draw_qr" }) {
            "classify every graphics import as drawing, measuring or QR's combined operation"
        }
        // A QR import may only measure (cell 0); its runtime argument decides whether it draws.
        if (graphics.any { it in DRAWING_CALLS } &&
            "app_on_draw" !in exports
        ) {
            throw BuildError("${wasm.path} draws and has no app_on_draw(): drawing calls work only there")
        }
    }

    /** The application's `files` folder goes onto the device beside the module. */
    private fun copyDataFiles(appDir: File, outDir: File): Long {
        val folder = File(appDir, "files")
        if (!folder.isDirectory) return 0
        var total = 0L
        for (file in folder.listFiles().orEmpty().sortedBy { it.name }) {
            // File-manager leftovers and folders are not the application's files.
            if (file.name.startsWith(".") || !file.isFile) continue
            if (file.name == MODULE ||
                file.name == MANIFEST
            ) {
                throw BuildError("${file.path}: this name is the application's own")
            }
            if (file.name.endsWith(".new") ||
                !Regex("[a-z0-9_-][a-z0-9._-]{0,${fileNameMax - 1}}").matches(file.name)
            ) {
                throw BuildError(
                    "${file.path}: a file's name is 1-$fileNameMax of a-z, 0-9, '.', '-' and '_', " +
                        "not starting with a dot",
                )
            }
            val size = file.length()
            if (size == 0L) throw BuildError("${file.path}: data files must not be empty")
            total += takenBy(size)
            file.copyTo(File(outDir, file.name), overwrite = true)
        }
        return total
    }

    /** The store bytes the settings take at their longest, counted as Perinkpheral OS counts a
     * value: two entries of 32 bytes and the value in whole entries. */
    private fun settingsStoreBytes(manifest: Map<*, *>): Long {
        fun taken(length: Long) = (2 + (length + 31) / 32) * 32
        return ((manifest["settings"] as? List<*>).orEmpty()).sumOf { setting ->
            setting as Map<*, *>
            when (setting["type"]) {
                "toggle" -> taken(1)

                "number" -> taken(NUMBER_TEXT_COUNTED)

                "choice" -> taken(
                    (setting["options"] as? List<*>).orEmpty()
                        .maxOfOrNull { it.toString().toByteArray().size.toLong() } ?: 0,
                )

                else -> taken(settingValueMax)
            }
        }
    }

    /** What the build came to, against what the device has for it. */
    private fun report(
        wasm: File,
        module: Wasm,
        filesBytes: Long,
        filesLimit: Long,
        memoryEnd: Long,
        settingsBytes: Long,
        firmwareLine: String,
    ) {
        // Half to even, of the exact value.
        fun kb(count: Long) = java.math.BigDecimal(count / 1024.0).setScale(1, java.math.RoundingMode.HALF_EVEN)
            .toPlainString() + " KB"
        val moduleBytes = wasm.length()
        val code = module.codeBytes
        // gfx_draw_map() takes its working memory from the same area while it draws.
        val drawsMaps = module.imports.any { it.second == "gfx_draw_map" }
        val running =
            INTERPRETER_BASE_BYTES + INTERPRETER_BYTES_PER_CODE_BYTE * code + if (drawsMaps) MAP_WORKING_BYTES else 0
        say("${wasm.path}: $moduleBytes bytes, ${module.imports.size} Perinkpheral OS calls")
        say("  module  ${kb(moduleBytes)} of ${kb(moduleMax)}")
        val memory = module.memoryBytes ?: 0L
        say(
            "  code    ${kb(code)}; running it takes about ${kb(running)}" +
                if (drawsMaps) ", ${kb(MAP_WORKING_BYTES)} of it while gfx_draw_map() draws" else "",
        )
        if (memoryEnd > 0) {
            say(
                "  memory  ${kb(memory)} of at most ${kb(BuildFlags.WASM_PAGE.toLong())}: " +
                    "${kb(BuildFlags.APP_STACK.toLong())} of stack, ${kb(memory - BuildFlags.APP_STACK)} of data",
            )
        }
        say(
            "  area    about ${kb(
                memory + running,
            )} of ${kb(BuildFlags.APP_AREA.toLong())}: the memory and the running code together",
        )
        if (filesBytes > 0 || filesLimit == writerFilesMax) say("  files   ${kb(filesBytes)} of ${kb(filesLimit)}")
        if (settingsBytes > 0) {
            say("  store   its settings at their longest take ${kb(settingsBytes)} of ${kb(sdk.storeMax)}")
            if (settingsBytes > sdk.storeMax) say("  warning: settings this long would not all fit the store")
        }
        say(firmwareLine)
        if (memory + running >
            BuildFlags.APP_AREA
        ) {
            say("  warning: this much memory and code may not fit when all of the code runs")
        }
    }

    companion object {
        internal val MEASURING_CALLS = setOf(
            "gfx_width", "gfx_height", "gfx_text_width", "gfx_text_ink", "gfx_fit_text",
            "gfx_font_height", "gfx_font_ascent", "gfx_font_cap_height", "gfx_icon_ink", "gfx_map_point",
            "ui_list_visible", "ui_list_first", "ui_text_width", "ui_text_height", "ui_value_width", "ui_cell_fit",
        )
        internal val DRAWING_CALLS = setOf(
            "gfx_set_color", "gfx_draw_text", "gfx_draw_rect", "gfx_draw_line", "gfx_draw_bitmap",
            "gfx_draw_bitmap_file", "gfx_draw_icon", "gfx_draw_picture", "gfx_draw_map", "gfx_draw_map_radius",
            "ui_draw_list_row", "ui_draw_notice", "ui_draw_text", "ui_draw_text_lines", "ui_draw_title",
            "ui_draw_icon", "ui_draw_button", "ui_draw_actions", "ui_draw_bar", "ui_draw_value", "ui_draw_reason",
            "ui_draw_frame", "ui_draw_cell", "ui_draw_chart", "ui_draw_picker", "ui_draw_date",
        )

        // Installer bounds in catalog.h and web_apps.c include generated files.
        private const val PACKAGE_FILES_MAX = 8
        private const val MANIFEST_MAX_BYTES = 8192

        /** What `headers` makes; nothing else in its folder is touched. */
        private val GENERATED = listOf("strings.h", "strings.c", "pictures.h")
        internal const val OUTPUT_MARK = ".perinkpheral-output"

        /** A package's files in the order a device takes them: the module first, the manifest last.
         * Until the manifest is present the device does not list the application, and by then
         * everything it needs is. */
        fun packageFiles(dir: File): List<String> {
            val data = dir.listFiles().orEmpty().filter { it.isFile && !it.name.startsWith(".") }
                .map { it.name }.filter { it != MODULE && it != MANIFEST }.sorted()
            return listOf(MODULE) + data + listOf(MANIFEST)
        }

        const val MODULE = "app.wasm"
        const val MANIFEST = "manifest.json"
        private const val HOST_MODULE = "host"
        private const val FILE_WRITE = "file_write"

        // A number setting is counted as a sign, 64-bit digits and a point (21), not the 255 bytes
        // Perinkpheral OS counts for any text.
        private const val NUMBER_TEXT_COUNTED = 21L

        // Measured interpreter cost of a running application: this base for any application plus
        // about four bytes per byte of the code section.
        private const val INTERPRETER_BASE_BYTES = 11L * 1024
        private const val INTERPRETER_BYTES_PER_CODE_BYTE = 4L

        /** MAP_SCRATCH_BYTES of firmware/components/map/include/map.h. */
        const val MAP_WORKING_BYTES = 8128L

        /** A call that requests something to arrive later, and the handler it arrives at. */
        private val ANSWERED_BY = mapOf(
            "timer_set" to "app_on_timer",
            "alarm_set" to "app_on_alarm",
            "alarm_set_at" to "app_on_alarm",
            "alarm_set_every" to "app_on_alarm",
            "http_send" to "app_on_data",
            "raw_tcp_send" to "app_on_data",
        )
    }
}
