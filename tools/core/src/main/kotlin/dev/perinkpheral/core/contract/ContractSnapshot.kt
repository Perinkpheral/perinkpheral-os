// SPDX-License-Identifier: MIT
package dev.perinkpheral.core.contract

import dev.perinkpheral.core.BuildError
import dev.perinkpheral.core.build.Sdk
import java.io.File
import java.nio.file.Files
import java.security.MessageDigest

/** Checks require exact recorded entries. Snapshots permit approved capacity growth,
 * appended icon IDs and response metadata. Unrecorded entries fail checks, since a call could
 * change unnoticed. Until ABI 3 is frozen, `unfrozen` permits rewriting recorded entries. */
object ContractSnapshot {
    /** Input admission and storage reservations may grow. Output bounds, truncation
     * limits, layout dimensions and protocol encodings are deliberately absent.
     * Using a larger capacity requires an explicit manifest firmware minimum;
     * introduction stamps describe new entries, not later capacity increases. */
    internal val growableLimits = setOf(
        "HOST_SESSION_MAX",
        "HOST_KV_KEY_MAX", "HOST_KV_VALUE_MAX", "HOST_KV_TOTAL_MAX",
        "HOST_FILE_NAME_MAX", "HOST_FILES_MAX", "HOST_FILES_WRITER_MAX",
        "HOST_ALARM_COUNT", "HOST_TIMER_COUNT", "HOST_ALARM_REPEATING_MAX",
        "HOST_HTTP_HEADERS_MAX", "HOST_HTTP_BODY_MAX", "HOST_HTTP_PENDING_MAX",
        "HOST_TEXT_ARGUMENTS_MAX", "HOST_CHART_VALUES_MAX",
        "HOST_ANSWER_MAX", "HOST_ANSWER_PIECES_MAX", "HOST_DOCUMENT_MAX",
        "MANIFEST_MODULE_MAX_BYTES", "MANIFEST_POLLS_MAX", "MANIFEST_HOSTS_MAX",
        "MANIFEST_SETTINGS_MAX", "MANIFEST_HEADERS_MAX", "MANIFEST_PICK_PATHS_MAX",
        "MANIFEST_SETTING_OPTIONS_MAX", "MANIFEST_CERTIFICATES_MAX",
        "MANIFEST_POLL_BODY_MAX", "MANIFEST_URL_MAX", "MANIFEST_HOST_MAX",
        "MANIFEST_HEADER_NAME_MAX", "MANIFEST_HEADER_VALUE_MAX",
        "MANIFEST_FILE_NAME_MAX", "MANIFEST_FILES_MAX_BYTES", "MANIFEST_FILES_WRITER_MAX_BYTES",
        "MANIFEST_CERTIFICATE_MAX_BYTES", "MANIFEST_STRINGS_MAX_BYTES",
    )

    private val ignored = setOf("HOST_IMPORT", "HOST_SYSTEM_IMPORT", "HOST_LAYOUT")

    fun run(sdk: Sdk, wasi: File, out: File, check: Boolean, unfrozen: Boolean = false) {
        val current = entries(sdk, wasi)
        val polls = current.getValue("constant MANIFEST_POLLS_MAX").toLong()
        val firstRequest = current.getValue("constant HOST_REQUEST_FIRST").toLong()
        if (polls >
            firstRequest
        ) {
            throw BuildError("MANIFEST_POLLS_MAX must not exceed HOST_REQUEST_FIRST ($firstRequest)")
        }
        // A release-baseline rewrite folds pre-release additions into the floor.
        val recordsReleaseBaseline = !check && unfrozen && sdk.version == sdk.firmwareFirst
        if (!recordsReleaseBaseline) checkIntroductionStamps(sdk, current, out)
        val packages = File(sdk.sdk, "abi/${sdk.hostApiVersion}")
        val fixtures = File(packages, "fixtures.txt")
        val hashes = fixtureEntries(packages, fixtures)
        if (check || !unfrozen) {
            checkRecorded(current, out, check, "Frozen ABI")
            checkRecorded(hashes, fixtures, check, "Frozen fixtures")
        }
        if (!check) {
            write(current, out, "ABI ${sdk.hostApiVersion}")
            write(hashes, fixtures, "ABI ${sdk.hostApiVersion} fixture hashes")
        }
        val action = if (check) "checked" else "recorded"
        println("${current.size} ABI ${sdk.hostApiVersion} entries $action: ${out.path}")
        println("${hashes.size} fixture hashes $action: ${fixtures.path}")
    }

    private fun checkRecorded(current: Map<String, String>, out: File, check: Boolean, label: String) {
        if (out.isFile) {
            val recorded = read(out)
            val broken = recorded.filter { (key, value) ->
                current[key] != value && (
                    check || (
                        !limitIncrease(key, value, current) &&
                            !iconCountAddition(key, value, current, recorded) &&
                            !answerInfoExtension(key, current, recorded)
                        )
                    )
            }
            if (broken.isNotEmpty()) {
                throw BuildError(
                    "$label changed:\n" + broken.entries.joinToString("\n") {
                        "  ${it.key}: recorded ${it.value}; now ${current[it.key] ?: "missing"}"
                    },
                )
            }
            val unrecorded = current.keys - recorded.keys
            if (check && unrecorded.isNotEmpty()) {
                throw BuildError(
                    "$label has unrecorded entries; run " +
                        "tools/perinkpheral contract snapshot:\n" + unrecorded.sorted().joinToString("\n") { "  $it" },
                )
            }
        } else if (check) {
            throw BuildError("Missing $label: ${out.path}")
        }
    }

    private fun checkIntroductionStamps(sdk: Sdk, current: Map<String, String>, out: File) {
        val stamps = sdk.callSince // Also validates every declared introduction version.
        val recorded = if (out.isFile) read(out) else emptyMap()
        val unstamped = (current.keys - recorded.keys).mapNotNull { key ->
            val kind = key.substringBefore(' ')
            val name = key.substringAfter(' ')
            if (kind in setOf("import", "export", "constant") &&
                !name.startsWith("HOST_SINCE_") && name !in stamps
            ) {
                name
            } else {
                null
            }
        }
        if (unstamped.isNotEmpty()) {
            throw BuildError(
                "New ABI entries require HOST_SINCE_<name> introduction stamps:\n" +
                    unstamped.sorted().joinToString("\n") { "  HOST_SINCE_$it" },
            )
        }
    }

    private fun limitIncrease(key: String, value: String, current: Map<String, String>): Boolean {
        if (!key.startsWith("constant ") || key.removePrefix("constant ") !in growableLimits) return false
        val before = value.toLongOrNull() ?: return false
        val after = current[key]?.toLongOrNull() ?: return false
        return before > 0 && after > before
    }

    /* answer_info copies a capacity-bounded prefix; only fields beyond the old
     * extent may be added. Recorded prefix fields and alignment stay fixed. */
    private fun answerInfoExtension(key: String, current: Map<String, String>, recorded: Map<String, String>): Boolean {
        if (key != "struct host_answer_info_t size") return false
        val before = recorded[key]?.toLongOrNull() ?: return false
        val after = current[key]?.toLongOrNull() ?: return false
        if (after <= before ||
            current["struct host_answer_info_t align"] != recorded["struct host_answer_info_t align"]
        ) {
            return false
        }
        val prefix = "field host_answer_info_t."
        if (recorded.filterKeys {
                it.startsWith(prefix)
            }.any { (field, value) -> current[field] != value }
        ) {
            return false
        }
        val additions = current.keys.filter { it.startsWith(prefix) && it !in recorded }
        val fields = additions.map { it.substringBeforeLast(' ') }.toSet()
        if (fields.isEmpty()) return false
        return fields.all { field ->
            val offset = current["$field offset"]?.toLongOrNull() ?: return false
            val size = current["$field size"]?.toLongOrNull() ?: return false
            current["$field type"] != null && offset >= before && size > 0 && offset <= after - size
        }
    }

    /* The count describes the set, so appending icons grows it without changing
     * any existing icon. Only a contiguous set of new ids permits that growth. */
    private fun iconCountAddition(
        key: String,
        value: String,
        current: Map<String, String>,
        recorded: Map<String, String>,
    ): Boolean {
        if (key != "constant HOST_ICON_COUNT") return false
        val before = value.toIntOrNull() ?: return false
        val after = current[key]?.toIntOrNull() ?: return false
        if (after <= before) return false
        val additions = current.filterKeys { it.startsWith("constant HOST_ICON_") && it !in recorded }
            .values.map { it.toIntOrNull() ?: return false }.sorted()
        return additions == (before until after).toList()
    }

    private fun write(entries: Map<String, String>, out: File, label: String) {
        out.parentFile?.mkdirs()
        out.writeText(
            "# SPDX-License-Identifier: MIT\n# $label; generated by tools/perinkpheral contract snapshot.\n" +
                entries.toSortedMap().entries.joinToString("") { "${it.key}\t${it.value}\n" },
        )
    }

    private fun fixtureEntries(packages: File, fixtures: File): Map<String, String> =
        packages.walkTopDown().filter { it.isFile && it.extension != "md" && it != fixtures }.associate { file ->
            val digest = MessageDigest.getInstance("SHA-256").digest(file.readBytes())
            "fixture ${file.relativeTo(packages).invariantSeparatorsPath}" to
                digest.joinToString("") { "%02x".format(it) }
        }

    private fun read(file: File): Map<String, String> {
        val entries = linkedMapOf<String, String>()
        file.readLines().filter { it.isNotBlank() && !it.startsWith('#') }.forEach { line ->
            val parts = line.split('\t', limit = 2)
            if (parts.size != 2 ||
                entries.put(parts[0], parts[1]) != null
            ) {
                throw BuildError("Invalid snapshot entry: $line")
            }
        }
        if (entries.isEmpty()) throw BuildError("Empty contract snapshot: ${file.path}")
        return entries
    }

    private fun entries(sdk: Sdk, wasi: File): Map<String, String> {
        val contract = sdk.contract
        val entries = linkedMapOf<String, String>()
        contract.calls.forEach {
            val grant = when {
                it.isSystem -> "system"
                it.name == "file_write" -> "writes_files"
                else -> "none"
            }
            entries["import ${it.name}"] = "${it.signature.replace('*', 'i')} grant=$grant"
            sdk.callSince[it.name]?.let { since -> entries["since ${it.name}"] = since }
        }
        contract.exports.forEach { entries["export ${it.name}"] = it.signature.replace('*', 'i') }
        sdk.limits.forEach { (name, value) -> entries["constant MANIFEST_$name"] = value.toString() }
        val text = contract.text
            .replace(Regex("""/\*.*?\*/""", RegexOption.DOT_MATCHES_ALL), " ")
            .replace("\\\n", " ")
        val measures = linkedMapOf<String, String>()
        Regex("""^#define[ \t]+((?:HOST_|BTN_|SYS_)\w+)(\([^\n]*?\))?[ \t]+([^\n]+)""", RegexOption.MULTILINE)
            .findAll(text).forEach {
                val (name, parameters, body) = it.destructured
                if (name in ignored) return@forEach
                if (parameters.isNotEmpty()) {
                    entries["macro $name"] =
                        (parameters + " " + body).trim().replace(Regex("\\s+"), " ")
                } else if (body.trim().startsWith('"')) {
                    entries["constant $name"] = body.trim()
                } else {
                    measures["constant $name"] = "(long long)($name)"
                }
            }
        Regex("""typedef\s+struct(?:\s+\w+)?\s*\{([^{}]*)}\s*(\w+)\s*;""").findAll(text).forEach { record ->
            val (body, type) = record.destructured
            measures["struct $type size"] = "sizeof($type)"
            measures["struct $type align"] = "_Alignof($type)"
            body.split(';').filter { it.isNotBlank() }.forEach { declaration ->
                val members = declaration.trim().split(',')
                val first = Regex("""^(.+?)([A-Za-z_]\w*)(\s*\[[^]]+])?$""").matchEntire(members.first().trim())
                    ?: throw BuildError("Cannot read $type: $declaration")
                val fieldType = first.groupValues[1].trim().replace(Regex("\\s+"), " ")
                members.forEachIndexed { index, member ->
                    val declared = if (index == 0) first.groupValues[2] + first.groupValues[3] else member.trim()
                    val field = declared.substringBefore('[').trim()
                    val array = declared.substringAfter('[', "").removeSuffix("]")
                    entries["field $type.$field type"] = fieldType + if (array.isEmpty()) "" else "[$array]"
                    measures["field $type.$field offset"] = "__builtin_offsetof($type, $field)"
                    measures["field $type.$field size"] = "sizeof((($type *)0)->$field)"
                }
            }
        }
        val scratch = Files.createTempDirectory("perinkpheral-contract-").toFile()
        try {
            val source = File(scratch, "contract.c")
            source.writeText(
                "/* SPDX-License-Identifier: MIT */\n#include \"host_api.h\"\n" +
                    measures.values.mapIndexed { index, expression ->
                        "const long long measure_$index = $expression;\n"
                    }.joinToString(""),
            )
            val output = File(scratch, "contract.ll")
            val process = ProcessBuilder(
                File(wasi, "bin/clang").path, "--target=wasm32", "-std=c11", "-S", "-emit-llvm",
                "-I${sdk.sdk.path}", source.path, "-o", output.path,
            ).redirectErrorStream(true).start()
            val errors = process.inputStream.bufferedReader().readText()
            if (process.waitFor() != 0) throw BuildError("Contract layout compilation failed:\n$errors")
            val values = Regex("""@measure_(\d+) = [^\n]*?constant i64 (-?\d+)""").findAll(output.readText())
                .associate { it.groupValues[1].toInt() to it.groupValues[2] }
            measures.keys.forEachIndexed { index, key ->
                entries[key] =
                    values[index] ?: throw BuildError("Compiler omitted $key")
            }
        } finally {
            scratch.deleteRecursively()
        }
        return entries
    }
}
