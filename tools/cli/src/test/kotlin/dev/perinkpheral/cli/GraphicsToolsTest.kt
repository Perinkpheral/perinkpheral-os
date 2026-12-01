// SPDX-License-Identifier: MIT
package dev.perinkpheral.cli

import dev.perinkpheral.core.CurrencyGlyphs
import dev.perinkpheral.core.Json
import dev.perinkpheral.core.build.Sdk
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.file.Files
import java.util.Base64

object GraphicsToolsTest {
    private fun currency(scratch: File) {
        val root = generateSequence(File(".").absoluteFile) { it.parentFile }
            .first { File(it, "sdk/languages.json").isFile }
        val faces = listOf(
            "DepartureMono-Regular.otf" to 11.0,
            "Jersey10-Regular.ttf" to 18.6667,
            "Jersey15-Regular.ttf" to 27.0,
            "Jersey20-Regular.ttf" to 34.0,
            "Jersey25-Regular.ttf" to 41.0,
        )
        for ((name, px) in faces) {
            val font = File(root, "assets/fonts/$name")
            val face = FontFace(font, px)
            val header = File(scratch, "currency.h")
            Fonts.header(font, name, px, "currency", header, extra = Fonts.CURRENCY)
            val text = header.readText()
            val bits = Regex("0x([0-9A-F]{2})(?=,)").findAll(text.substringBefore("};"))
                .map { it.groupValues[1].toInt(16).toByte() }.toList().toByteArray()
            val entries = Regex("\\{ 0x([0-9A-F]+), ([0-9, -]+) }").findAll(text).associate { entry ->
                entry.groupValues[1].toInt(16) to entry.groupValues[2].split(", ").map { it.toInt() }
            }
            check(entries.keys == ((0x20 until 0x7f).toSet() + Fonts.currencyCodePoints).toSortedSet())
            check(entries.keys.toList() == entries.keys.sorted())
            for (cp in entries.keys) {
                val native = face.glyph(cp) ?: continue
                val (width, height, left, top, advance, offset) = entries.getValue(cp)
                check(
                    listOf(width, height, left, top, advance) ==
                        listOf(native.width, native.height, native.left, native.top, native.advance),
                )
                val expected = Fonts.packRows(native.rows, native.width)
                check(bits.copyOfRange(offset, offset + expected.size).contentEquals(expected))
            }
        }
        val packs = File(scratch, "glyphs")
        GlyphPacks.make(root, packs, null)
        val ranges = (Json.parse(File(root, "sdk/languages.json").readText()) as Map<*, *>)["packs"] as Map<*, *>
        for (pack in packs.listFiles()!!) {
            val data = ByteBuffer.wrap(pack.readBytes()).order(ByteOrder.LITTLE_ENDIAN)
            val facesCount = data.get(6).toInt()
            data.position(24)
            repeat(facesCount) {
                val faceId = data.get().toInt()
                data.get()
                val (name, px) = faces[faceId]
                val face = FontFace(File(root, "assets/fonts/$name"), px)
                val count = data.short.toInt() and 0xffff
                val bytes = data.int
                val bitsStart = data.position() + count * 12
                val points = mutableSetOf<Int>()
                repeat(count) {
                    val cp = data.short.toInt() and 0xffff
                    check(cp !in Fonts.currencyCodePoints)
                    points += cp
                    val width = data.get().toInt() and 0xff
                    val height = data.get().toInt() and 0xff
                    val left = data.get().toInt()
                    val top = data.get().toInt()
                    val advance = data.get().toInt() and 0xff
                    data.get()
                    val offset = data.int
                    face.glyph(cp)?.let { native ->
                        check(
                            listOf(width, height, left, top, advance) ==
                                listOf(native.width, native.height, native.left, native.top, native.advance),
                        )
                        val expected = Fonts.packRows(native.rows, native.width)
                        val start = bitsStart + offset
                        check(data.array().copyOfRange(start, start + expected.size).contentEquals(expected))
                    }
                }
                val nativePoints = (ranges[pack.nameWithoutExtension] as List<*>).flatMap { span ->
                    span as List<*>
                    ((span[0] as Long).toInt()..(span[1] as Long).toInt()).toList()
                }.filter { it != 0xb0 && it !in Fonts.currencyCodePoints && face.hasGlyph(it) }
                check(points.containsAll(nativePoints))
                data.position(data.position() + bytes)
            }
            check(data.position() == data.limit())
        }
        check((0..0xffff).filter { CurrencyGlyphs.isCurrency(it) }.all { Spelling.spelling(it) == null })
        check(Sdk(root).languages.values.all { it.containsAll(Fonts.currencyCodePoints) })
        println("currency: five complete sorted base fonts, native glyphs unchanged, no pack or spelling duplicates")
    }

    @JvmStatic fun main(args: Array<String>) {
        val scratch = Files.createTempDirectory("perinkpheral-pictures-command").toFile()
        try {
            currency(scratch)
            // Two opaque dark samples, with only the first matching the PNG transparency key.
            val fixtures = mapOf(
                "grey" to
                    "iVBORw0KGgoAAAANSUhEUgAAAAIAAAABCAAAAADRSSBWAAAAAnRSTlMAIE397fAAAAALSURBVHicY1BgAAAAQwAhdpTEFgAAAABJRU5ErkJggg==",
                "rgb" to
                    "iVBORw0KGgoAAAANSUhEUgAAAAIAAAABCAIAAAB7QOjdAAAABnRSTlMAAQACAAPJS6v1AAAAD0lEQVR4nGNgZGJmZGIBAAAuAA7vvRSkAAAAAElFTkSuQmCC",
            )
            for ((name, encoded) in fixtures) {
                File(scratch, "$name.png").writeBytes(Base64.getDecoder().decode(encoded))
            }
            val java = File(System.getProperty("java.home"), "bin/java").path
            val process = ProcessBuilder(
                java,
                "-cp",
                System.getProperty("java.class.path"),
                "dev.perinkpheral.cli.MainKt",
                "pictures",
                scratch.path,
            ).redirectErrorStream(true).start()
            val output = process.inputStream.bufferedReader().readText()
            check(process.waitFor() == 0) { output }
            check(output == "grey:\n.#\n\nrgb:\n.#\n\n") { output }
        } finally {
            scratch.deleteRecursively()
        }
        println("pictures command: grey and RGB PNG transparency keys become paper")
    }
}

private operator fun List<Int>.component6() = this[5]
