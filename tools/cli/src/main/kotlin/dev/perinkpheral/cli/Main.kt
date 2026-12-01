// SPDX-License-Identifier: MIT
package dev.perinkpheral.cli

import dev.perinkpheral.core.BuildError
import dev.perinkpheral.core.Json
import dev.perinkpheral.core.app.Applications
import dev.perinkpheral.core.app.StringsTable
import dev.perinkpheral.core.build.AppBuilder
import dev.perinkpheral.core.build.BuildFlags
import dev.perinkpheral.core.build.ManifestAuthor
import dev.perinkpheral.core.build.Sdk
import dev.perinkpheral.core.catalog.Catalog
import dev.perinkpheral.core.catalog.Preinstalled
import dev.perinkpheral.core.catalog.Publisher
import dev.perinkpheral.core.check.AppCheck
import dev.perinkpheral.core.contract.ContractSnapshot
import dev.perinkpheral.core.device.Bmp
import dev.perinkpheral.core.device.DeviceClient
import dev.perinkpheral.core.device.Endurance
import dev.perinkpheral.core.device.LogFollower
import dev.perinkpheral.core.device.StressRun
import dev.perinkpheral.core.device.UsbConsole
import dev.perinkpheral.core.simulator.SimulatorNetwork
import java.io.File
import java.io.IOException
import kotlin.system.exitProcess

private const val USAGE = """perinkpheral - build, check and run perINKpheral applications

    perinkpheral build <app> --out <dir>      build and check an application: app.wasm and its package
    perinkpheral headers <app> <dir>          strings.h, strings.c and pictures.h, for an editor
    perinkpheral flags compile|link           the compiler's flags of the build, as a CMake list
    perinkpheral new <dir> --author NAME [--title T]        an application to start from: the SDK's sample
    perinkpheral pictures <file or folder>... the drawings as the build reads them
    perinkpheral catalog <folder>... --out <dir>
                                              build a folder of applications into a catalog
    perinkpheral publish <folder>... --repo owner/repository
                                              publish catalog/ to your public GitHub repository (gh auth login)
    perinkpheral strings export <language> <out.csv> <folder>...
    perinkpheral strings import <language> <in.csv>
                                              the translations as one table, and back
    perinkpheral sim <app> [--port 8401] [--language en] [--font departure|jersey]
                     [--glyphs <dir>] [--mocks <file>] [--clock] [--at <unix>] [--state <dir>] [--binary <file>]
                                              run the application in the simulator; Ctrl-C stops it
    perinkpheral preview [dir] [--font jersey] Perinkpheral OS's screens as PNGs, rendered on this computer
    perinkpheral sim-test <dir> [--update] [--jobs N]
                                              applications in the simulator, their screens against kept pictures;
                                              N scenarios at a time (one a processor unless said), 1 for one by one
    perinkpheral app-check <folder> [--only <capability>] [--app <name>]
                                              applications against the contract on this computer, with the
                                              sanitizers: sessions, store, timers, network, drawing, notices, clock,
                                              and each application's own tests (logic), from its test folder

  What the project makes of its sources:
    perinkpheral check-generated [--source <geojson>]
                                              committed fonts, icons, marks, spelling, map land and guide screens
    perinkpheral check-api                    OpenAPI paths and methods against the firmware routes
    perinkpheral check-pdf <kept> <made>       compare guide text, ignoring PDF metadata and pagination
    perinkpheral contract snapshot|check      record or check the frozen ABI (wasi-sdk required)
    perinkpheral check-wasm <file>            check import/export wasm types against the contract
    perinkpheral imports <dir>                Perinkpheral OS's table of imports from sdk/host_api.h
    perinkpheral every-call <dir>             an application that imports every call, for the tests
    perinkpheral check-limits <guide.html>    the guide's table of limits against the headers
    perinkpheral guide [--language ru] [--out <pdf>]
                                              the application guide into a PDF (Chromium, poppler)
    perinkpheral manual [--language ru] [--out <pdf>]
                                              the user manual into a PDF (Chromium, poppler)
    perinkpheral manual-units list|missing <language>|apply <language>
    perinkpheral guide-units list|missing <language>|apply <language>
                                              the guide's pieces: what a translation is made of
    perinkpheral icons                        Perinkpheral OS's icons into gfx_icon_art.c
    perinkpheral map [--source <geojson>]     the map service's land into firmware/components/map,
                                              from Natural Earth at a pinned commit (downloaded once)
    perinkpheral video <video> --out frames.bin [--width 200] [--height 150] [--fps 1.5] [--threshold 128]
                                              a video into a 1-bit stream an application plays
    perinkpheral spelling --out <header>      how letters with no glyph are spelled in ASCII
    perinkpheral glyph-packs --out <dir> [--sheet <dir>]
                                              the glyph packs of letters beyond ASCII
    perinkpheral font <font> --px <size> --name <C name> --out <header> [--chars C] [--only C]
                                              a font into a header of one bit a pixel
    perinkpheral cities [--check]             Settings' cities.h made of cities.json
    perinkpheral check-layers [firmware dir]  the firmware's layers, by its includes and calls
    perinkpheral check-languages              OS languages match SDK translation metadata
    perinkpheral page <web dir> <out> <out.gz> the device's page, made of its parts
    perinkpheral flash-manifest <build> <out> <version> [--prefix debug-]
                                              the files of a first flash and their manifest
    perinkpheral preinstalled build <list> --out <dir> --firmware <version> [--cache <dir>] [--catalog <checkout>]
                                              the applications of a first flash, as the list's catalog commit has them;
                                              a checkout of the catalog repository (or PERINKPHERAL_APPS) for no network
    perinkpheral preinstalled pin <list>      its repository and commit, as lines for GITHUB_OUTPUT
    perinkpheral preinstalled bump <list> [--to <commit>] [--catalog <checkout>]
                                              the pin moved to the catalog's main (or the commit), and what that changes
    perinkpheral mark [<pixels> <file>]...    the mark into assets/mark, and on paper at other sizes

  On a device, named by --host <address> or PERINKPHERAL_HOST (the simulator: 127.0.0.1:8401):
    perinkpheral status                       what the device is and how it is doing
    perinkpheral soak --out <dir> --image <id> [--hours 72]
                                              observe a release image; logs, status and gaps, no device changes
    perinkpheral stress-run --out <dir> [--host <device>] [--bench <LAN address>]
                     [--axes a,b,c,d,e,f,g] [--serial <port>] [--quick] [--allow-remembered-change]
                                              manual stress ramps A-G; C-F require development tools
    perinkpheral log [--follow] [--app]       its log; --app: only the lines of applications
    perinkpheral shot [out.png]               the frame its panel shows
    perinkpheral press 3 3 2L [--shot f.png]  buttons: 1-4 a short press, 1L-4L a long one
    perinkpheral open <name> [--shot f.png]   put an installed application on the screen
    perinkpheral run <app> [--shot f.png]     build, upload, restart the device and open it
    perinkpheral set <name> <key> <value>     a value into an application's store, as a setting
    perinkpheral flash [image.bin] [--apps]   a firmware image; --apps: sdk/apps anew too
    perinkpheral serve [app] [--port 8400]    a page with the live screen, the buttons, the log
  Over USB, for a device with no network:
    perinkpheral usb <port> [--keys 3,2] [--out shot.png] [--wait 2.5]
    perinkpheral console <port> [--seconds 30] what the console says, through a reset too

  The checkout is found by the launcher (tools/perinkpheral) or PERINKPHERAL; wasi-sdk by
  WASI_SDK_PATH."""

/** Arguments: positional words, and --name value or --flag. */
internal class Arguments(
    raw: Array<String>,
    private val flags: Set<String> = setOf(
        "follow", "app", "apps", "clock", "update", "check", "unfrozen", "quick", "allow-remembered-change",
    ),
) {
    val words = ArrayList<String>()
    val options = HashMap<String, String>()

    init {
        var at = 0
        while (at < raw.size) {
            val word = raw[at++]
            when {
                word.startsWith("--") && word.substring(2) in flags -> options[word.substring(2)] = "true"

                word.startsWith("--") -> {
                    if (at >= raw.size) fail("$word needs a value")
                    options[word.substring(2)] = raw[at++]
                }

                else -> words += word
            }
        }
    }

    fun word(index: Int, what: String): String = words.getOrNull(index) ?: fail("$what is missing\n\n$USAGE")
    fun option(name: String): String? = options[name]
    fun has(name: String): Boolean = options[name] == "true"
}

private fun fail(message: String): Nothing = throw BuildError(message)

private fun root(): File {
    val given = System.getProperty("perinkpheral.root") ?: System.getenv("PERINKPHERAL")
        ?: fail("which checkout? run tools/perinkpheral of it, or set PERINKPHERAL")
    return File(given).absoluteFile
}

private fun builder(say: (String) -> Unit = { println(it) }): AppBuilder {
    val wasi = System.getenv("WASI_SDK_PATH") ?: fail("WASI_SDK_PATH is not set: point it at an unpacked wasi-sdk")
    return AppBuilder(Sdk(root()), File(wasi), say)
}

private fun device(arguments: Arguments): DeviceClient = DeviceClient(
    arguments.option("host") ?: System.getenv("PERINKPHERAL_HOST")
        ?: fail("which device? give --host <address> or set PERINKPHERAL_HOST"),
)

private fun shot(rows: List<BooleanArray>, path: String) {
    val file = File(path).absoluteFile
    Bmp.writePng(file, rows)
    println(file.path)
}

/** The CMakeLists.txt of an application made from the command line: the current checkout,
 * or PERINKPHERAL. */
internal fun cmakeLists(name: String): String = """
    |# SPDX-License-Identifier: MIT
    |cmake_minimum_required(VERSION 3.20)
    |
    |if(NOT DEFINED PERINKPHERAL)
    |    if(DEFINED ENV{PERINKPHERAL})
    |        set(PERINKPHERAL "${'$'}ENV{PERINKPHERAL}")
    |    else()
    |        set(PERINKPHERAL "${'$'}{CMAKE_CURRENT_SOURCE_DIR}/../perinkpheral-os")
    |    endif()
    |endif()
    |if(NOT EXISTS "${'$'}{PERINKPHERAL}/sdk/cmake/perinkpheral.cmake")
    |    message(FATAL_ERROR "Set -DPERINKPHERAL=<perinkpheral-os checkout> or the PERINKPHERAL environment variable.")
    |endif()
    |include("${'$'}{PERINKPHERAL}/sdk/cmake/perinkpheral.cmake")
    |
    |project($name C)
    |perinkpheral_app(.)
    |
""".trimMargin()

private fun simulator(arguments: Arguments): Int {
    val appDir = File(arguments.word(1, "the application's folder"))
    val name = Applications.nameOf(appDir)
    val state =
        File(
            arguments.option(
                "state",
            ) ?: File(File(System.getProperty("user.home"), ".perinkpheral/simulator"), name).path,
        )
    Applications.toSimulator(builder(), appDir, state)
    val binary = arguments.option("binary") ?: run {
        // Built here from the firmware's sources.
        val folder = File(root(), "tools/simulator")
        if (ProcessBuilder("make", "-s", "-C", folder.path).inheritIO().start().waitFor() != 0) {
            fail("the simulator could not be built: it needs a C compiler")
        }
        File(folder, "build/perinkpheral-sim").path
    }
    val command = mutableListOf(
        binary, "--apps", File(state, "apps").path, "--app", name, "--state", state.path,
        "--port", arguments.option("port") ?: "8401", "--language", arguments.option("language") ?: "en",
        "--font", arguments.option("font") ?: "departure", "--fetcher-port", SimulatorNetwork.port().toString(),
    )
    arguments.option("glyphs")?.let { command += listOf("--glyphs", it) }
    arguments.option("mocks")?.let { command += listOf("--mocks", it) }
    if (arguments.has("clock")) command += "--clock"
    arguments.option("at")?.let { command += listOf("--at", it) }
    val process = ProcessBuilder(command).inheritIO().start()
    // Ctrl-C stops it as a restart stops a device: app_on_terminate() is called.
    Runtime.getRuntime().addShutdownHook(
        Thread {
            process.destroy()
            process.waitFor()
        },
    )
    return process.waitFor()
}

/** The applications of a first flash: firmware/preinstalled.properties and what is built from it. */
private fun preinstalled(arguments: Arguments) {
    val action = arguments.word(1, "build, pin or bump")
    val list = File(arguments.word(2, "the list"))
    val pin = Preinstalled.Pin.read(list)
    val checkout = (
        arguments.option("catalog") ?: System.getenv("PERINKPHERAL_APPS")?.takeIf {
            it.isNotEmpty()
        }
        )?.let { File(it) }
    val tool = Preinstalled(Preinstalled.Limits.of(root())) { println(it) }
    fun source(commit: String): Preinstalled.Source =
        checkout?.let { Preinstalled.checkout(it, commit) } ?: Preinstalled.remote(pin.copy(commit = commit))
    when (action) {
        "build" -> {
            val out = File(arguments.option("out") ?: fail("--out is required"))
            val cache = File(arguments.option("cache") ?: File(out.absoluteFile.parentFile, "preinstalled-cache").path)
            tool.build(
                pin,
                { source(pin.commit) },
                cache,
                out,
                arguments.option("firmware") ?: fail("--firmware is required"),
            )
        }

        "pin" -> println("repository=${pin.repository}\ncommit=${pin.commit}")

        "bump" -> {
            val commit = arguments.option("to") ?: run {
                val result = Publisher.CommandRunner.SYSTEM.run(
                    listOf(
                        "git",
                        "ls-remote",
                        "https://github.com/${pin.repository}.git",
                        "refs/heads/main",
                    ),
                    root(),
                )
                result.output.lineSequence().firstOrNull { it.endsWith("\trefs/heads/main") }?.substringBefore('\t')
                    ?.takeIf { result.exitCode == 0 }
                    ?: fail("the main of ${pin.repository} cannot be read: ${result.output.trim()}")
            }
            if (!Regex("[0-9a-f]{40}").matches(commit)) fail("--to is a full commit id, 40 hex digits")
            if (commit == pin.commit) {
                println("${list.path}: already at $commit")
                return
            }
            val firmware = File(root(), "VERSION").readText().trim()
            tool.changes(
                pin.apps,
                source(pin.commit).read(Preinstalled.INDEX_PATH),
                source(commit).read(Preinstalled.INDEX_PATH),
                firmware,
            ).forEach { println(it) }
            val text = list.readText()
            val line = Regex("""(?m)^commit[ \t]*[=:].*$""")
            if (line.findAll(text).count() != 1) fail("${list.path}: no single commit line to change")
            list.writeText(text.replace(line, "commit = $commit"))
            println(
                "${list.path}: ${pin.commit} -> $commit; review it with git diff, and build the firmware to check the packages",
            )
        }

        else -> fail("preinstalled build|pin|bump <list>")
    }
}

private fun run(raw: Array<String>): Int {
    val arguments = Arguments(raw)
    when (arguments.words.firstOrNull()) {
        "build" -> {
            builder().build(
                File(arguments.word(1, "the application's folder")),
                File(arguments.option("out") ?: fail("--out is required")),
            )
        }

        // Made from the application's files alone: no compiler.
        "headers" -> AppBuilder(Sdk(root()), File(System.getenv("WASI_SDK_PATH").orEmpty())) {
        }.headers(File(arguments.word(1, "the application's folder")), File(arguments.word(2, "the folder")))

        "flags" -> println(
            BuildFlags.cmake(
                when (arguments.word(1, "compile or link")) {
                    "compile" -> listOf(BuildFlags.TARGET) + BuildFlags.compile
                    "link" -> listOf(BuildFlags.TARGET) + BuildFlags.link
                    else -> fail(USAGE)
                },
            ),
        )

        "preview" -> {
            val out =
                File(
                    arguments.words.getOrNull(
                        1,
                    ) ?: File(System.getProperty("java.io.tmpdir"), "perinkpheral-preview").path,
                )
            Preview.render(root(), out, arguments.option("font")).forEach { println(it.path) }
        }

        "check-generated" -> Generated.check(
            root(),
            Sdk(root()).contract,
            arguments.option("source")?.let {
                File(it)
            },
        ).forEach(::println)

        "check-api" -> println(Generated.checkApi(root()))

        "check-pdf" -> Generated.checkPdf(
            File(arguments.word(1, "the committed PDF")),
            File(arguments.word(2, "the rebuilt PDF")),
        )

        "contract" -> {
            val sdk = Sdk(root())
            val action = arguments.word(1, "snapshot or check")
            if (action !in setOf("snapshot", "check")) fail("contract snapshot|check [--out file] [--unfrozen]")
            ContractSnapshot.run(
                sdk,
                File(System.getenv("WASI_SDK_PATH") ?: fail("WASI_SDK_PATH is not set")),
                File(arguments.option("out") ?: File(sdk.sdk, "abi/${sdk.hostApiVersion}.txt").path),
                action == "check",
                arguments.has("unfrozen"),
            )
        }

        "check-wasm" -> {
            dev.perinkpheral.core.build.Wasm(File(arguments.word(1, "the module"))).checkTypes(Sdk(root()).contract)
        }

        "imports" ->
            ContractTools.imports(Sdk(root()).contract, File(arguments.word(1, "the folder")))

        "every-call" -> ContractTools.everyCall(Sdk(root()).contract, File(arguments.word(1, "the folder")))

        "check-limits" -> println(
            "${ContractTools.checkLimits(
                Sdk(root()).contract,
                File(arguments.word(1, "the guide")),
            )} limits of the guide agree with the headers",
        )

        "page" -> FirmwareTools.page(
            File(arguments.word(1, "the folder of the page")),
            File(arguments.word(2, "the page")),
            File(arguments.word(3, "the packed page")),
        )

        "flash-manifest" -> FirmwareTools.flashManifest(
            File(arguments.word(1, "the build")),
            File(arguments.word(2, "the folder")),
            arguments.word(3, "the version"),
            arguments.option("prefix").orEmpty(),
        )

        "preinstalled" -> preinstalled(arguments)

        "cities" -> {
            val folder = File(root(), "firmware/system/settings")
            FirmwareTools.cities(File(folder, "cities.json"), File(folder, "cities.h"), arguments.has("check"))
        }

        "check-layers" -> {
            val (broken, checks) = Layers(File(arguments.words.getOrNull(1) ?: File(root(), "firmware").path)).check()
            broken.forEach { println("layers: $it") }
            println("$checks checks, ${broken.size} failed")
            if (broken.isNotEmpty()) return 1
        }

        "check-languages" -> println("${checkLanguages(root())} checks, 0 failed")

        "font" -> {
            val font = File(arguments.word(1, "the font"))
            println(
                Fonts.header(
                    font,
                    runCatching {
                        font.absoluteFile.relativeTo(root().absoluteFile).path
                    }.getOrNull()?.takeUnless { it.startsWith("..") }
                        ?: font.path,
                    (arguments.option("px") ?: fail("--px is required")).toDouble(),
                    arguments.option("name") ?: fail("--name is required"),
                    File(arguments.option("out") ?: fail("--out is required")),
                    arguments.option("chars").orEmpty(),
                    arguments.option("only"),
                ),
            )
        }

        "glyph-packs" -> GlyphPacks.make(
            root(),
            File(arguments.option("out") ?: fail("--out is required")),
            arguments.option("sheet")?.let {
                File(it)
            },
        ).forEach { println(it) }

        "spelling" -> println(Spelling.make(File(arguments.option("out") ?: fail("--out is required"))))

        "video" -> println(
            Video.make(
                File(arguments.word(1, "the video")),
                File(arguments.option("out") ?: fail("--out is required")),
                (arguments.option("width") ?: "200").toInt(),
                (arguments.option("height") ?: "150").toInt(),
                (arguments.option("fps") ?: "1.5").toDouble(),
                (arguments.option("threshold") ?: "128").toInt(),
            ),
        )

        "guide", "manual" -> println(
            Guide(root(), arguments.word(0, "the document")).pdf(
                Sdk(root()).contract,
                arguments.option("language") ?: "en",
                arguments.option("out")?.let { File(it) },
            ),
        )

        "guide-units", "manual-units" -> when (arguments.word(1, "list, missing or apply")) {
            "list" -> Guide(root(), arguments.word(0, "the document").removeSuffix("-units")).list().forEach {
                println(it)
            }

            "missing" -> Guide(
                root(),
                arguments.word(0, "the document").removeSuffix("-units"),
            ).missing(arguments.word(2, "the language")).forEach {
                println(it)
            }

            "apply" -> println(
                Guide(
                    root(),
                    arguments.word(0, "the document").removeSuffix("-units"),
                ).apply(arguments.word(2, "the language")),
            )

            else -> fail(USAGE)
        }

        "sim-test" -> {
            val jobs =
                arguments.option("jobs")?.let {
                    it.toIntOrNull()?.takeIf { jobs -> jobs >= 1 }
                        ?: fail("--jobs is a number, 1 or more")
                }
                    ?: SimTest.defaultWorkers()
            val failed = SimTest(root()) {
                builder {}
            }.run(File(arguments.word(1, "the folder of tests")), arguments.has("update"), jobs)
            failed.forEach { println("  $it") }
            if (failed.isNotEmpty()) return 1
        }

        "app-check" -> {
            val wasi =
                System.getenv("WASI_SDK_PATH") ?: fail("WASI_SDK_PATH is not set: point it at an unpacked wasi-sdk")
            // --app names an application here; for `log` it is a flag, so the words are read again.
            val own = Arguments(raw, emptySet())
            val report = AppCheck(Sdk(root()), File(wasi)) { println(it) }
                .run(File(own.word(1, "the folder of applications")), own.option("only"), own.option("app"))
            println("${report.applications} applications, ${report.checked} checks, ${report.failed.size} failed")
            if (report.failed.isNotEmpty()) return 1
        }

        "map" -> println(
            MapData.make(
                MapData.source(
                    arguments.option("source")?.let {
                        File(it)
                    },
                ),
                File(root(), "firmware/components/map"),
            ),
        )

        "icons" -> println(
            "firmware/components/gfx/gfx_icon_art.c: ${Icons.make(root(), Sdk(root()).contract)} bytes of drawings",
        )

        "mark" -> {
            val extra = arguments.words.drop(1).chunked(2).map { (pixels, file) -> pixels.toInt() to File(file) }
            val rects = Icons.mark(root(), extra)
            println("cells: " + rects.joinToString(", ") { "[${it.joinToString(", ")}]" })
            println("path: " + rects.joinToString("") { (x, y, w, h) -> "M$x ${y}h${w}v${h}H${x}z" })
        }

        "new" -> {
            val folder = File(arguments.word(1, "the folder"))
            Applications.create(
                root(),
                folder,
                arguments.option("title").orEmpty(),
                arguments.option("author") ?: fail("--author is required for a new application"),
                ::cmakeLists,
            )
            println("${folder.absolutePath}: build it and put it on the device with `perinkpheral run ${folder.path}`")
        }

        "pictures" -> print(dev.perinkpheral.core.build.Pictures.show(arguments.words.drop(1).map { File(it) }))

        "catalog" -> {
            val out = File(arguments.option("out") ?: fail("--out is required"))
            val count = Catalog.make(builder(), arguments.words.drop(1).map { File(it) }, out)
            println("${File(out, Catalog.INDEX_NAME).path}: $count applications")
        }

        "publish" -> {
            val repository = arguments.option("repo") ?: fail("--repo owner/repository is required")
            val publisher =
                Publisher({ folders, out -> Catalog.make(builder(), folders, out) }, ManifestAuthor(Sdk(root())))
            val result = publisher.publish(arguments.words.drop(1).map { File(it) }, repository)
            println(
                if (result.changed) {
                    "Published ${result.applications} applications."
                } else {
                    "Catalog is already up to date."
                },
            )
            println("Add this source on the device page: ${result.repositoryUrl}")
        }

        "strings" -> when (arguments.word(1, "export or import")) {
            "export" -> StringsTable.export(
                arguments.word(2, "the language"),
                File(arguments.word(3, "the table")),
                arguments.words.drop(4).map { File(it) },
            )

            "import" -> StringsTable.import(arguments.word(2, "the language"), File(arguments.word(3, "the table")))
                .forEach { println(it) }

            else -> fail(USAGE)
        }

        "sim" -> return simulator(arguments)

        "status" -> {
            val status = Json.parse(device(arguments).status()) as Map<*, *>
            status.forEach { (key, value) -> println("%-18s %s".format(key, value)) }
        }

        "soak" -> Endurance(
            device(arguments),
            File(arguments.option("out") ?: fail("--out is required")),
            arguments.option("image") ?: fail("--image is required"),
        ).run((arguments.option("hours") ?: "72").toDouble())

        "stress-run" -> {
            val client = device(arguments)
            val output = File(arguments.option("out") ?: fail("--out is required")).absoluteFile
            val axes = (arguments.option("axes") ?: "a,b,c,d,e,f,g").lowercase().split(',').map {
                if (it.length != 1 || it[0] !in 'a'..'g') fail("--axes requires letters a,b,c,d,e,f,g")
                it[0]
            }
            return StressRun(
                client,
                output,
                StressRun.Options(
                    arguments.option("bench"),
                    axes,
                    arguments.option("serial"),
                    arguments.has("quick"),
                    arguments.has("allow-remembered-change"),
                ),
                build = {
                        kind,
                        out,
                    ->
                    builder().build(File(root(), "tools/stress/apps/$kind"), out)
                },
                glyphs = {
                    val scratch = java.nio.file.Files.createTempDirectory("stress-glyphs").toFile()
                    try {
                        GlyphPacks.make(root(), scratch, null)
                        File(scratch, "latin.glyphs").readBytes()
                    } finally {
                        scratch.deleteRecursively()
                    }
                },
            ).run()
        }

        "log" -> {
            val log = LogFollower(device(arguments))
            val isFollowing = arguments.has("follow")
            var isAway = false
            do {
                val part = try {
                    log.next()
                } catch (error: IOException) {
                    // A restarting device is away for a while: when following, it is waited for.
                    if (!isFollowing) throw error
                    if (!isAway) System.err.println("${error.message}; waiting")
                    isAway = true
                    Thread.sleep(1_000)
                    continue
                }
                isAway = false
                if (part.restarted) println("--- restart ---")
                part.text.lineSequence().filter { it.isNotEmpty() && (!arguments.has("app") || " app: " in it) }
                    .forEach { println(it) }
                if (isFollowing) Thread.sleep(1_000)
            } while (isFollowing)
        }

        "shot" -> {
            val screen = device(arguments).screen()
            if (screen.isPending) {
                System.err.println(
                    "a newer frame is waiting for the panel; this is the one it shows now",
                )
            }
            shot(screen.rows, arguments.words.getOrNull(1) ?: "shot.png")
        }

        "press" -> {
            val client = device(arguments)
            var rows: List<BooleanArray>? = null
            for (key in arguments.words.drop(1)) {
                if (!Regex("[1-4][Ll]?").matches(key)) fail("a key is 1-4, or 1L-4L for a long press: $key")
                val seen = client.screen().number
                client.press(dev.perinkpheral.core.device.DeviceButton.entries[key[0] - '1'], key.length == 2)
                rows = client.settledScreen(seen).rows
            }
            arguments.option("shot")?.let { path -> rows?.let { shot(it, path) } }
        }

        "open" -> {
            val client = device(arguments)
            val seen = client.screen().number
            client.open(arguments.word(1, "the application's name"))
            arguments.option("shot")?.let { shot(client.settledScreen(seen).rows, it) }
        }

        "run" -> {
            val client = device(arguments)
            Applications.toDevice(builder(), client, File(arguments.word(1, "the application's folder")), {
                println(it)
            })
            arguments.option("shot")?.let { shot(client.settledScreen(client.screen().number).rows, it) }
        }

        "set" -> device(arguments).set(
            arguments.word(1, "the application's name"),
            arguments.word(2, "the key"),
            arguments.word(3, "the value"),
        )

        "flash" -> {
            val client = device(arguments)
            val image = File(arguments.words.getOrNull(1) ?: File(root(), "firmware/build/perinkpheral.bin").path)
            println(Applications.flash(client, image, { println(it) }))
            if (arguments.has("apps")) {
                // A firmware upload replaces only the firmware: applications built for the old host API are
                // refused by the new one, so they follow the firmware.
                for (appDir in File(root(), "sdk/apps").listFiles().orEmpty().filter {
                    it.isDirectory
                }.sortedBy { it.name }) {
                    Applications.toDevice(builder(), client, appDir, { println(it) })
                }
            }
        }

        "serve" -> {
            val client = device(arguments)
            val appDir = arguments.words.getOrNull(1)?.let { File(it).absoluteFile }
            PageServer(client, appDir) { folder, out ->
                try {
                    Applications.toDevice(builder { out.println(it) }, client, folder, { out.println(it) })
                    true
                } catch (error: BuildError) {
                    out.println(error.message)
                    false
                }
            }.serve(arguments.option("port")?.toInt() ?: 8400)
            Thread.currentThread().join()
        }

        "console" -> UsbConsole.follow(
            arguments.word(1, "the port"),
            (arguments.option("seconds") ?: "30").toDouble(),
        ) {
            print(it)
            System.out.flush()
        }

        "usb" -> UsbConsole(arguments.word(1, "the port")).use { console ->
            val wait = ((arguments.option("wait") ?: "2.5").toDouble() * 1000).toLong()
            for (key in arguments.option("keys").orEmpty().split(',').filter { it.isNotEmpty() }) {
                key.forEach { console.type(it) }
                Thread.sleep(wait)
            }
            shot(console.frame(), arguments.option("out") ?: "shot.png")
        }

        else -> {
            println(USAGE)
            return if (arguments.words.isEmpty()) 0 else 2
        }
    }
    return 0
}

fun main(raw: Array<String>) {
    val code = try {
        run(raw)
    } catch (error: BuildError) {
        System.err.println(error.message)
        1
    } catch (error: Exception) {
        // One line: a stack trace does not help the user of a command.
        System.err.println(
            when (error) {
                is IOException, is Json.Error -> error.message ?: error.javaClass.simpleName
                is NumberFormatException -> "not a number: ${error.message?.substringAfter("For input string: ")}"
                else -> "${error.javaClass.simpleName}: ${error.message}"
            },
        )
        1
    }
    exitProcess(code)
}
