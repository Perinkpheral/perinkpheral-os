// SPDX-License-Identifier: MIT
package dev.perinkpheral.cli

import dev.perinkpheral.core.BuildError
import dev.perinkpheral.core.contract.Contract
import java.io.File
import java.nio.file.Files
import java.util.regex.Matcher
import java.util.regex.Pattern

/**
 * Printed documents: the application guide and the user manual, with translations beside each
 * English source. Both use the same translation units, contents and PDF printing.
 *
 * A translation is made of pieces: a paragraph, a list item, a heading, a caption, a table cell
 * or a comment in a code block. <document>.<language>.txt holds pairs: a piece as `units list`
 * prints it, its translation on the next line, an empty line. A piece that is absent stays
 * as it is (a name, a number, code); a translation of "=" says so on purpose.
 */
class Guide(root: File, private val document: String = "guide") {
    private val pdfName = if (document == "guide") "perinkpheral-app-guide" else "perinkpheral-manual"
    private val footer = if (document == "guide") "application guide" else "user manual"
    private val folder = File(root, "docs/$document")

    /** The English source, translation pairs and pictures live beside each other. */
    private val sources = File(folder, "source")
    private val templates = File(root, "docs/guide/source")
    private val rootUrl = "file://" + root.absoluteFile.normalize().path

    // ---- the pieces ----

    private val piece = Pattern.compile(
        "(<p(?: [^>]*)?>)(.*?)(</p>)|(<li>)(.*?)(</li>)|(<h[123][^>]*>)(.*?)(</h[123]>)" +
            "|(<figcaption>)(.*?)(</figcaption>)" +
            "|(<t[dh][^>]*>)(.*?)(</t[dh]>)|(<div class=\"rule\"><b>)(.*?)(</b>)|((?<=</b>) )(.*?)(</div>)" +
            "|(<div class=\"facts\">)(.*?)(</div>)|(<title>)(.*?)(</title>)",
        Pattern.DOTALL,
    )
    private val comment = Pattern.compile(
        "(/\\* )(.*?)( \\*/)|(# )([^\\n<]*)()|(  [a-z.-]+/?  +)((?:optional|identity|source)[^\\n]*?)(  +\\(section|\\n|(?=</pre>))",
    )

    private data class Piece(val start: Int, val end: Int, val text: String)

    private fun firstGroup(matcher: Matcher, groups: IntProgression): Int = groups.first { matcher.group(it) != null }

    /** Every piece a reader reads, in file order. */
    private fun pieces(source: String): List<Piece> {
        val found = ArrayList<Piece>()
        val bodyFrom = source.indexOf("<body>")
        val pre = Regex("<pre>.*?</pre>", RegexOption.DOT_MATCHES_ALL).findAll(source).map {
            it.range.first to
                it.range.last + 1
        }.toList()
        fun inPre(at: Int) = pre.any { (a, b) -> at in a until b }
        Regex("<title>(.*?)</title>", RegexOption.DOT_MATCHES_ALL).findAll(source.substring(0, bodyFrom)).forEach {
            val group = it.groups[1]!!
            found += Piece(group.range.first, group.range.last + 1, group.value)
        }
        val pieces = piece.matcher(source)
        var from = bodyFrom
        while (from <= source.length && pieces.find(from)) {
            from = if (pieces.end() > pieces.start()) pieces.end() else pieces.end() + 1
            if (inPre(pieces.start())) continue
            val group = firstGroup(pieces, 2..29 step 3)
            found += Piece(pieces.start(group), pieces.end(group), pieces.group(group))
        }
        for ((a, b) in pre) {
            val comments = comment.matcher(source).region(a, b)
            while (comments.find()) {
                val group = firstGroup(comments, 2..8 step 3)
                if (comments.group(group).isNotBlank()) {
                    found +=
                        Piece(comments.start(group), comments.end(group), comments.group(group))
                }
            }
        }
        return found.sortedWith(compareBy({ it.start }, { it.end }, { it.text }))
    }

    private val space = Pattern.compile("\\s+", Pattern.UNICODE_CHARACTER_CLASS)
    private fun flat(text: String) = space.matcher(text).replaceAll(" ").trim()

    private fun translations(language: String): Map<String, String> {
        val pairs = HashMap<String, String>()
        val lines = File(sources, "$document.$language.txt").readLines()
        var at = 0
        while (at < lines.size) {
            if (lines[at].isBlank()) {
                at++
                continue
            }
            if (at + 1 >= lines.size || lines[at + 1].isBlank()) {
                throw BuildError("$document.$language.txt, line ${at + 1}: a piece without a translation")
            }
            pairs[flat(lines[at])] = lines[at + 1]
            at += 2
        }
        return pairs
    }

    /** Whether a person reads it: letters remain once code and markup are removed. */
    private fun isText(piece: String) =
        Regex("[A-Za-z]{2}").containsMatchIn(Regex("<code>.*?</code>|<[^>]+>|&[a-z]+;").replace(piece, ""))

    /** Both documents are built from the guide's print stylesheet and cover. */
    private fun source(): String {
        val style = File(templates, "print.css").readText().replace("{{FOOTER}}", "perINKpheral / $footer")
        val cover = File(templates, "cover.html").readText()
        val source = File(sources, "$document.html").readText().replace("<!--PRINT_STYLE-->", "<style>\n$style</style>")
        return Regex("<template id=\"cover\">(.*?)</template>", RegexOption.DOT_MATCHES_ALL).replace(source) {
            cover.replace("{{COVER_BODY}}", it.groupValues[1].trim())
        }
    }

    /** The pieces of guide.html, one per line. */
    fun list(): List<String> = pieces(source()).map { flat(it.text) }

    /** The pieces guide.<language>.txt has no translation for. */
    fun missing(language: String): List<String> {
        val pairs = translations(language)
        val seen = LinkedHashSet<String>()
        for (piece in pieces(source())) {
            val text = flat(piece.text)
            if (isText(piece.text) && text !in pairs) seen += text
        }
        return seen.toList()
    }

    /** guide.<language>.html from guide.html and guide.<language>.txt. */
    fun apply(language: String): String {
        val source = source()
        val found = pieces(source)
        val pairs = translations(language)
        val out = StringBuilder()
        var at = 0
        var done = 0
        for (piece in found) {
            val new = pairs[flat(piece.text)]
            out.append(source, at, piece.start)
            if (new == null || new == "=") {
                out.append(source, piece.start, piece.end)
            } else {
                out.append(new)
                done++
            }
            at = piece.end
        }
        out.append(source, at, source.length)
        var result = out.toString().replace("<html lang=\"en\">", "<html lang=\"$language\">")
        // A reference to a section at the end of a line of code is outside the comment before it.
        pairs["(section"]?.let { word ->
            result =
                Regex("\\(section (\\d+)\\)").replace(result) { "$word ${it.groupValues[1]})" }
        }
        // The running foot is in the style sheet, not in the text.
        val foot = "perINKpheral / $footer"
        pairs[foot]?.let { result = result.replace("content: \"$foot\"", "content: \"$it\"") }
        File(sources, "$document.$language.html").writeText(result)
        return "$document.$language.html: $done pieces translated of ${found.size}"
    }

    // ---- the PDF ----

    private data class Heading(val level: Int, val id: String, val title: String)

    /** The h1 and h2 of the guide, in order. */
    private fun headings(text: String): List<Heading> =
        Regex("<h([12])([^>]*)>(.*?)</h\\1>", RegexOption.DOT_MATCHES_ALL).findAll(text).mapNotNull { match ->
            val (level, attributes, title) = match.destructured
            val id = Regex("id=\"([^\"]+)\"").find(attributes)?.groupValues?.get(1)
            if (id == null || "notoc" in attributes) {
                null
            } else {
                Heading(level.toInt(), id, Regex("<[^>]+>").replace(title, "").trim())
            }
        }.toList()

    private fun escape(text: String) = text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
        .replace("\"", "&quot;").replace("'", "&#x27;")

    private fun contents(found: List<Heading>, pages: Map<String, Int>) =
        found.joinToString("\n") { (level, id, title) ->
            "<a class=\"toc toc$level\" href=\"#$id\"><span>${escape(title)}</span><i></i><b>${pages[id] ?: ""}</b></a>"
        }

    private fun browser(): String {
        val candidates =
            listOfNotNull(System.getenv("CHROME")) + listOf(
                "google-chrome",
                "chromium",
                "chromium-browser",
                "chrome",
                "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
                "/Applications/Chromium.app/Contents/MacOS/Chromium",
            )
        for (candidate in candidates) {
            if (File(candidate).canExecute()) return candidate
            System.getenv("PATH").orEmpty().split(File.pathSeparator).map {
                File(it, candidate)
            }.firstOrNull { it.canExecute() }?.let { return it.path }
        }
        throw BuildError("no Chromium browser found: set CHROME to one")
    }

    private fun run(vararg command: String): String {
        val process = ProcessBuilder(*command).redirectErrorStream(true).start()
        val output = process.inputStream.readBytes().toString(Charsets.UTF_8)
        if (process.waitFor() !=
            0
        ) {
            throw BuildError("${command[0].substringAfterLast('/')} failed: ${output.takeLast(400)}")
        }
        return output
    }

    private fun printPdf(page: File, out: File) {
        run(
            browser(),
            "--headless=new",
            "--disable-gpu",
            "--no-pdf-header-footer",
            "--print-to-pdf=${out.path}",
            "file://${page.path}",
        )
        if (!out.isFile) throw BuildError("the browser did not print")
    }

    /** The page each heading stands on: its marker is printed inside it, invisibly small. */
    private fun pagesOf(pdf: File): Map<String, Int> {
        val text = run("pdftotext", "-layout", pdf.path, "-")
        val pages = HashMap<String, Int>()
        text.split("\u000c").forEachIndexed { index, page ->
            Regex("\\[\\[([a-z0-9-]+)]]").findAll(page).forEach { pages.putIfAbsent(it.groupValues[1], index + 1) }
        }
        return pages
    }

    /**
     * The guide as a PDF: a table of contents made from its headings, printed with a Chromium
     * browser twice (the first print reports the page of every heading), the cover as a page of
     * its own name printed to its edges, so that links to the sections stay. A number in the
     * guide's table of limits that differs from the headers stops it.
     */
    fun pdf(contract: Contract, language: String, outFile: File?): String {
        if (document == "guide") ContractTools.checkLimits(contract, File(sources, "$document.html"))
        val suffix = if (language == "en") "" else ".$language"
        val out = outFile ?: File(folder, "$pdfName$suffix.pdf")
        // A translation is rebuilt from guide.html and guide.<language>.txt each time; it is never edited.
        if (suffix.isNotEmpty()) apply(language)
        var source = if (suffix.isEmpty()) source() else File(sources, "$document$suffix.html").readText()
        val found = headings(source)
        // The fonts, the mark and the screens are located here: the page is printed from a scratch folder.
        source = source.replace("{{ROOT}}", rootUrl)
        if (document == "manual") {
            val pictures = Regex("<img[^>]+src=\"([^\"]+)\"").findAll(source)
                .map { it.groupValues[1] }.filter { it.startsWith("file://") }
            val missingPictures = pictures.filter { !File(it.removePrefix("file://")).isFile }.toList()
            if (missingPictures.isNotEmpty()) {
                throw BuildError(
                    "manual pictures missing: ${missingPictures.joinToString(", ")}; run docs/manual/pictures.sh",
                )
            }
        }
        // A table's first row is its head, repeated on every page the table spans.
        source =
            Regex("<table>\\s*(<tr><th.*?</tr>)", RegexOption.DOT_MATCHES_ALL).replace(source) {
                "<table><thead>${it.groupValues[1]}</thead>"
            }
        // A section's number on a plate of its own: "4. A first application".
        source =
            Regex("(<h1 id=\"[^\"]+\">)(\\d+)\\. ").replace(source) {
                "${it.groupValues[1]}<span class=\"plate\">${it.groupValues[2]}</span>"
            }
        // The cover is printed to its edges without the pages' footer: a page of its own name in
        // one print, since a print joined from two would lose the links to the sections.
        source =
            source.replace(
                "</head>",
                "<style>@page cover { margin: 0; @bottom-left { content: none; border: 0; } " +
                    "@bottom-right { content: none; border: 0; } } .cover { page: cover; }</style>\n</head>",
            )
        val scratch = Files.createTempDirectory("perinkpheral-$document").toFile()
        try {
            val page = File(scratch, "$document.html")
            val first = File(scratch, "first.pdf")
            // A marker inside every heading, for the first print to search for.
            val marked = Regex("(<h[12][^>]*id=\"([^\"]+)\"[^>]*>)").replace(source) {
                "${it.groupValues[1]}<span class=\"mark\">[[${it.groupValues[2]}]]</span>"
            }
            page.writeText(marked.replace("<!--CONTENTS-->", contents(found, emptyMap())))
            printPdf(page, first)
            val pages = pagesOf(first)
            page.writeText(source.replace("<!--CONTENTS-->", contents(found, pages)))
            printPdf(page, out.absoluteFile)
            val missing = found.map { it.id }.filter { it !in pages }
            return (if (missing.isNotEmpty()) "no page found for: ${missing.joinToString(", ")}\n" else "") +
                "${out.path}: ${found.size} headings"
        } finally {
            scratch.deleteRecursively()
        }
    }
}
