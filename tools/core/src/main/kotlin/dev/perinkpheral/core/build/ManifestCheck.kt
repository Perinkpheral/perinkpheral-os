// SPDX-License-Identifier: MIT
package dev.perinkpheral.core.build

import dev.perinkpheral.core.BuildError
import dev.perinkpheral.core.Json
import java.io.File

/**
 * The rules of firmware/components/appstore/app_manifest*.c, applied before the device sees
 * the manifest, with the same wording.
 */
class ManifestCheck(private val sdk: Sdk) {
    private val nameMax = sdk.limit("NAME_MAX")
    private val titleMax = sdk.limit("TITLE_MAX")
    private val descriptionMax = sdk.limit("DESCRIPTION_MAX")
    private val settingValueMax = sdk.limit("SETTING_VALUE_MAX")
    private val versionMax = sdk.limit("VERSION_MAX")
    private val pollsMax = sdk.limit("POLLS_MAX")
    private val everyMin = sdk.limit("POLL_EVERY_MIN_S")
    private val everyMax = sdk.limit("POLL_EVERY_MAX_S")
    private val urlMax = sdk.limit("URL_MAX")

    // An hour, as APP_NOTIFICATION_TIMEOUT_MAX_S in the firmware; the shared validation corpus holds both to it.
    private val notificationTimeoutMax = 3600

    private val headersMax = sdk.limit("HEADERS_MAX")
    private val headerNameMax = sdk.limit("HEADER_NAME_MAX")
    private val headerValueMax = sdk.limit("HEADER_VALUE_MAX")
    private val pickPathsMax = sdk.limit("PICK_PATHS_MAX")
    private val pickPathMax = sdk.limit("PICK_PATH_MAX")
    private val pickKeyMax = sdk.contract.number("JSON_PICK_KEY_MAX")
    private val pickDepthMax = sdk.contract.number("JSON_PICK_DEPTH_MAX")
    private val listItemMax = sdk.limit("LIST_ITEM_MAX")
    private val iconCells = sdk.limit("ICON_CELLS")
    private val hostsMax = sdk.limit("HOSTS_MAX")
    private val hostMax = sdk.limit("HOST_MAX")
    private val settingsMax = sdk.limit("SETTINGS_MAX")
    private val settingKeyMax = sdk.limit("SETTING_KEY_MAX")
    private val settingTitleMax = sdk.limit("SETTING_TITLE_MAX")
    private val settingHelpMax = sdk.limit("SETTING_HELP_MAX")
    private val settingOptionsMax = sdk.limit("SETTING_OPTIONS_MAX")
    private val settingOptionMax = sdk.limit("SETTING_OPTION_MAX")
    private val bytesPerCharacter = sdk.limit("TEXT_BYTES_PER_CHARACTER")
    private val certificatesMax = sdk.limit("CERTIFICATES_MAX")
    private val eachPrefixMax = sdk.limit("EACH_PREFIX_MAX")
    private val fileNameMax = sdk.limit("FILE_NAME_MAX")
    private val storeKeyMax = sdk.contract.number("HOST_KV_KEY_MAX")

    /** Checks `<app>/manifest.json`; returns it parsed. */
    fun check(appDir: File): Map<*, *> {
        val file = File(appDir, "manifest.json")
        val path = file.path
        val text = try {
            file.readText()
        } catch (error: Exception) {
            fail("$path: ${error.message}")
        }
        val manifest = try {
            Json.parseManifest(text)
        } catch (error: Json.Error) {
            fail("$path: ${error.message}")
        } as? Map<*, *> ?: fail("$path: not an object")
        if ("\\u0000" in text) fail("$path: a string must not contain \\u0000")
        rejectNulls(
            path,
            manifest,
            listOf(
                "version", "companion", "fullscreen", "system", "writes_files",
                "certificates", "icon", "settings", "hosts", "intents", "polls", "firmware", "notification_timeout",
            ),
        )
        val name = manifest["name"]
        if (name !is String || !Regex("[a-z0-9_-]{1,$nameMax}").matches(name)) {
            fail("$path: \"name\" must be 1-$nameMax of a-z, 0-9, - and _")
        }
        if (name != appDir.absoluteFile.normalize().name) {
            fail("$path: \"name\" must be the name of the application's folder")
        }
        if (!isWords(manifest["title"], 1, titleMax)) fail("$path: \"title\" must be 1-$titleMax characters")
        if ("description" in manifest && !isWords(manifest["description"], 1, descriptionMax)) {
            fail("$path: \"description\" must be 1-$descriptionMax characters")
        }
        ManifestAuthor(sdk).check(manifest["author"], required = "author" in manifest)
        val version = manifest["version"] ?: ""
        if (version !is String || version.toByteArray().size > versionMax) {
            fail("$path: \"version\" must be a string of at most $versionMax bytes")
        }
        val companion = manifest["companion"]
        if (companion != null && !(
                companion is String && companion.length <= urlMax &&
                    isCompanionUrl(companion)
                )
        ) {
            fail("$path: \"companion\" must be an https address of at most $urlMax bytes")
        }
        if ((manifest["fullscreen"] ?: false) !is Boolean) fail("$path: \"fullscreen\" must be true or false")
        if ((manifest["system"] ?: false) !is Boolean) fail("$path: \"system\" must be true or false")
        if ((manifest["writes_files"] ?: false) !is Boolean) fail("$path: \"writes_files\" must be true or false")
        manifest["notification_timeout"]?.let { timeout ->
            val seconds = (timeout as? Number)?.toDouble()
            if (seconds == null || seconds != Math.floor(seconds) || seconds < 1 || seconds > notificationTimeoutMax) {
                fail("$path: \"notification_timeout\" must be a whole number of seconds, 1-$notificationTimeoutMax")
            }
        }
        val certificates = manifest["certificates"] ?: emptyList<Any>()
        val fileName = Regex("[a-z0-9_-][a-z0-9._-]{0,${fileNameMax - 1}}")
        if (certificates !is List<*> || certificates.size > certificatesMax || certificates.any { file ->
                file !is String || !fileName.matches(file) || file == "app.wasm" || file == "manifest.json"
            }
        ) {
            fail(
                "$path: \"certificates\" must be a list of at most $certificatesMax files of the application's " +
                    "\"files\" folder, by names of 1-$fileNameMax of a-z, 0-9, '.', '-' and '_'",
            )
        }
        val icon = manifest["icon"]
        if (icon != null && (
                icon !is List<*> || icon.size.toLong() != iconCells ||
                    icon.any { it !is String || !Regex("[#.]{$iconCells}").matches(it) }
                )
        ) {
            fail("$path: \"icon\" must be $iconCells rows of $iconCells characters, '#' for ink and '.' for paper")
        }
        // Settings first: a host and a poll may name the server one of them holds.
        val settings = manifest["settings"] ?: emptyList<Any>()
        checkSettings(path, settings)
        settings as List<*>
        val servers = settings.map {
            it as Map<*, *>
        }.filter { it["type"] in setOf("url", "link") }.map { it["key"] as String }
        val links = settings.map { it as Map<*, *> }.filter { it["type"] == "link" }.map { it["key"] as String }
        val hosts = manifest["hosts"] ?: emptyList<Any>()
        if (hosts !is List<*> || hosts.size > hostsMax || hosts.any { host ->
                host !is String || host.toByteArray().size !in 1..hostMax ||
                    (host.startsWith("{{") && referencesServer(host, servers) != "")
            }
        ) {
            fail(
                "$path: \"hosts\" must be a list of at most $hostsMax host names of 1-$hostMax bytes, " +
                    "or {{key}} of a setting of the \"url\" or \"link\" type",
            )
        }
        val intents = manifest["intents"] ?: emptyList<Any>()
        if (intents !is List<*> || intents.any { it !in INTENTS }) {
            fail("$path: \"intents\" must be a list of ${INTENTS.joinToString(", ")}")
        }
        val formats = setOf("json", "xml", "raw")
        if (manifest.containsKey("format") &&
            manifest["format"] !in formats
        ) {
            fail("$path: format must be json, xml or raw")
        }
        val polls = manifest["polls"] ?: emptyList<Any>()
        if (polls !is List<*> || polls.size > pollsMax) fail("$path: \"polls\" must be a list of at most $pollsMax")
        polls.forEachIndexed { number, poll ->
            checkPoll(path, number, poll, servers, settings)
            if (poll is Map<*, *>) {
                if (poll.containsKey("format") &&
                    poll["format"] !in formats
                ) {
                    fail("$path: poll $number: format must be json, xml or raw")
                }
                if ((poll["format"] ?: manifest["format"]) in setOf("xml", "raw") &&
                    (poll["pick"] as? List<*>).orEmpty().isNotEmpty()
                ) {
                    fail("$path: poll $number: pick requires JSON")
                }
            }
            // A link is the whole address: nothing stands after it.
            if (poll is Map<*, *> && referencesServer(poll["url"] as? String ?: "", links) !in setOf(null, "")) {
                fail("$path: poll $number: a setting of the \"link\" type is the whole \"url\"")
            }
        }
        val abi = manifest["abi"]
        if (abi !is Long || abi != sdk.hostApiVersion) {
            fail("$path: \"abi\" must be ${sdk.hostApiVersion}, the version of sdk/host_api.h")
        }
        // The least firmware it runs on: the build writes the latest of its calls; a hand-written
        // value may ask for more, for a behaviour, never past this SDK's VERSION.
        val firmware = manifest["firmware"]
        if (firmware != null) {
            val number = (firmware as? String)?.let { versionNumber(it) }
                ?: fail("$path: \"firmware\" must be a version such as 0.1.8")
            if (number > versionNumber(sdk.version)!!) {
                fail("$path: \"firmware\" $firmware is newer than this SDK, ${sdk.version}")
            }
        }
        return manifest
    }

    /** A text a person reads: a character count, and no more bytes than two-byte letters would
     * take (the device's rule, manifest_text.c). */
    fun isWords(text: Any?, least: Long, most: Long): Boolean =
        text is String && text.codePointCount(0, text.length) in least..most &&
            text.toByteArray().size <= most * bytesPerCharacter

    private fun rejectNulls(where: String, fields: Map<*, *>, typed: List<String>) {
        for (key in typed) if (fields.containsKey(key) && fields[key] == null) fail("$where: \"$key\" must not be null")
    }

    private fun referencesServer(text: String, servers: List<String>): String? {
        for (key in servers) {
            if (text.startsWith("{{$key}}")) return text.substring(key.length + 4)
        }
        return null
    }

    private fun isNumber(value: Any?): Boolean = value is Long || value is Double

    private fun checkPoll(path: String, number: Int, poll: Any?, servers: List<String>, settings: List<*>) {
        val where = "$path: poll $number"
        if (poll !is Map<*, *>) fail("$where must be an object")
        rejectNulls(where, poll, listOf("headers", "pick", "each", "prefix"))
        val url = poll["url"]
        if (!poll.containsKey("url")) {
            // A refresh poll: the application makes its own requests when it is due.
            val described = listOf("method", "body", "headers", "pick", "each", "prefix", "format")
                .filter { poll.containsKey(it) }
            if (described.isNotEmpty()) {
                fail("$where: a poll without \"url\" is a refresh poll and takes no \"${described.first()}\"")
            }
        } else if (url is String) {
            checkTemplate("$where: url", url)
        }
        if (poll.containsKey("url") &&
            (
                url !is String || url.toByteArray().size > urlMax ||
                    !(
                        url.startsWith("http://") || url.startsWith("https://") ||
                            referencesServer(url, servers) != null
                        )
                )
        ) {
            fail(
                "$where: \"url\" must be an http(s) URL of at most $urlMax bytes, or begin with " +
                    "{{key}} of a setting of the \"url\" or \"link\" type",
            )
        }
        val method = if (poll.containsKey("method")) poll["method"] else "GET"
        if (method !is String ||
            method !in setOf("GET", "POST", "PUT", "DELETE", "PATCH", "HEAD", "PROPFIND", "REPORT")
        ) {
            fail("$where: invalid request method")
        }
        if (poll.containsKey("body")) {
            val body = poll["body"]
            val bodyMax = sdk.limit("POLL_BODY_MAX")
            if (body !is String || body.toByteArray().size > bodyMax || method in setOf("GET", "HEAD")) {
                fail("$where: body must be text of at most $bodyMax bytes, with a method other than GET or HEAD")
            }
            checkTemplate("$where: body", body)
        }
        if (poll.containsKey("manual") && poll["manual"] !is Boolean) fail("$where: \"manual\" must be a boolean")
        val every = poll["every"]
        if (!poll.containsKey("every") && poll["manual"] == true) {
            // Manual polls have no ordinary deadline.
        } else if (every is String) {
            // "{{key}}": the pace is the user's choice in that setting.
            val named = settings.map { it as Map<*, *> }.firstOrNull { every == "{{${it["key"]}}}" }
                ?: fail("$where: \"every\" as text must be {{key}} of a setting")
            val paces = ((named["options"] as? List<*>) ?: emptyList<Any>()) + listOf(named["default"] ?: "1 min")
            for (value in paces) {
                if (paceSeconds(value) !in everyMin..everyMax) {
                    fail(
                        "$where: \"$value\" of the setting \"${named["key"]}\" is not a pace of $everyMin " +
                            "seconds to a day: write \"15 min\", \"1 h\", \"30 s\"",
                    )
                }
            }
        } else if (every !is Long || every !in everyMin..everyMax) {
            // An integer: the device's JSON has only integers, so 1e2 is not a pace.
            fail("$where: \"every\" must be $everyMin to $everyMax seconds, or {{key}} of a setting")
        }
        val headers = poll["headers"] ?: emptyMap<String, Any>()
        if (headers !is Map<*, *> || headers.size > headersMax) {
            fail("$where: \"headers\" must be an object of at most $headersMax")
        }
        for ((name, value) in headers) {
            name as String
            if (name.isEmpty() || name.toByteArray().size > headerNameMax || value !is String ||
                value.toByteArray().size > headerValueMax
            ) {
                fail(
                    "$where: header \"$name\" has a name over $headerNameMax bytes or a value that is not a " +
                        "string of at most $headerValueMax",
                )
            }
            checkTemplate("$where: header \"$name\"", value)
        }
        val pick = poll["pick"] ?: emptyList<Any>()
        if (pick !is List<*> || pick.size > pickPathsMax) {
            fail("$where: \"pick\" must be a list of at most $pickPathsMax paths")
        }
        for (picked in pick) {
            if (picked !is String || picked.toByteArray().size !in 1..pickPathMax ||
                !isPickPath(picked)
            ) {
                fail(
                    "$where: a path in \"pick\" must be a string of 1 to $pickPathMax bytes with \"[*]\" " +
                        "once at most, keys of at most $pickKeyMax ASCII bytes and at most $pickDepthMax " +
                        "property or index levels: $picked",
                )
            }
        }
        val each = poll["each"]
        val lists = settings.map { it as Map<*, *> }.filter { it["type"] == "list" }.map { it["key"] }
        if (each != null && each !in lists) {
            fail("$where: \"each\" must be the key of a setting of the \"list\" type")
        }
        val prefix = poll["prefix"]
        if (prefix != null && (
                each == null || prefix !is String || prefix.isEmpty() ||
                    prefix.length > eachPrefixMax || prefix.any { it <= ' ' || it > '~' }
                )
        ) {
            fail(
                "$where: \"prefix\" is of a poll with \"each\": 1-$eachPrefixMax printable characters " +
                    "without spaces, which the items it takes begin with",
            )
        }
    }

    private fun checkTemplate(where: String, text: String) {
        var at = 0
        while (true) {
            val opening = text.indexOf("{{", at)
            if (opening < 0) return
            val keyStart = opening + 2
            val closing = text.indexOf("}}", keyStart)
            val key = if (closing < 0) "" else text.substring(keyStart, closing)
            if (key.length !in 1..storeKeyMax || key.any { it < '!' || it > '~' }) {
                fail(
                    "$where: {{ must open a store key of 1-$storeKeyMax characters from '!' to '~'; " +
                        "a literal \"{{\" cannot be sent",
                )
            }
            at = closing + 2
        }
    }

    private fun isPickPath(path: String): Boolean {
        val part = Regex("""([^.\[\]]+)|\[(\*|0|[1-9][0-9]*)\]""")
        var at = 0
        var depth = 0
        var wildcards = 0
        while (at < path.length) {
            val found = part.find(path, at) ?: return false
            if (found.range.first != at || ++depth > pickDepthMax) return false
            val key = found.groupValues[1]
            val index = found.groupValues[2]
            if (key.isNotEmpty()) {
                if (key.length > pickKeyMax || key.any { it < ' ' || it > '~' }) return false
            } else if (index == "*") {
                if (++wildcards > 1) return false
            } else if (index.toIntOrNull() == null) {
                return false
            }
            at = found.range.last + 1
            if (at < path.length && path[at] == '.') {
                at++
                if (at == path.length || path[at] == '[') return false
            } else if (at < path.length && path[at] != '[') {
                return false
            }
        }
        return depth > 0
    }

    private fun checkSettings(path: String, settings: Any?) {
        if (settings !is List<*> || settings.size > settingsMax) {
            fail("$path: \"settings\" must be a list of at most $settingsMax")
        }
        val keys = HashSet<String>()
        settings.forEachIndexed { number, setting ->
            val where = "$path: setting $number"
            if (setting !is Map<*, *>) fail("$where must be an object")
            rejectNulls(where, setting, listOf("hidden", "help", "options"))
            val key = setting["key"]
            if (key !is String || key.codePointCount(0, key.length) !in 1..settingKeyMax ||
                key.any { it < '!' || it > '~' }
            ) {
                fail("$where: \"key\" must be 1-$settingKeyMax characters from '!' to '~'")
            }
            if (!keys.add(key)) fail("$where: the key \"$key\" is used twice")
            if (!isWords(setting["title"], 1, settingTitleMax)) {
                fail("$where: \"title\" must be 1-$settingTitleMax characters")
            }
            val kind = setting["type"]
            if (kind !in SETTING_TYPES) fail("$where: \"type\" must be one of ${SETTING_TYPES.joinToString(", ")}")
            // Set by something else (an integration, a companion page) and left off the device's form.
            if (setting["hidden"] != null &&
                setting["hidden"] !is Boolean
            ) {
                fail("$where: \"hidden\" must be true or false")
            }
            // The user's to give: Perinkpheral OS shows "Not set up" while it has no value.
            if (setting.containsKey("required") && setting["required"] !is Boolean) {
                fail("$where: \"required\" must be true or false")
            }
            if (setting.containsKey("required") && setting.containsKey("default")) {
                fail("$where: a setting with \"required\" has no \"default\"")
            }
            if (!isWords(setting["help"] ?: "", 0, settingHelpMax)) {
                fail("$where: \"help\" must be a string of at most $settingHelpMax characters")
            }
            val options = setting["options"]
            if (kind != "choice") {
                if (options != null) fail("$where: only a choice has \"options\"")
            } else if (options !is List<*> || options.size !in 1..settingOptionsMax ||
                options.any { it !is String || it.length !in 1..settingOptionMax || it.any { c -> c !in ' '..'~' } }
            ) {
                fail(
                    "$where: \"options\" must be 1-$settingOptionsMax strings of 1-$settingOptionMax printable ASCII characters",
                )
            }
        }
        settings.forEachIndexed { number, setting ->
            setting as Map<*, *>
            if (!setting.containsKey("default")) return@forEachIndexed
            val default = setting["default"]
            val kind = setting["type"]
            if (kind == "list") {
                if (default !is List<*> || default.isEmpty() || default.any { item ->
                        item !is String || item.length.toLong() !in 1..listItemMax || item.any { it < ' ' || it > '~' }
                    }
                ) {
                    fail(
                        "$path: setting $number: the \"default\" of a list is a list of items of " +
                            "1-$listItemMax printable ASCII characters",
                    )
                }
                // Stored as one value, items separated by newlines: at most as long as any value.
                if (default.joinToString("\n").length > settingValueMax) {
                    fail(
                        "$path: setting $number: the \"default\" of a list is $settingValueMax bytes at most, " +
                            "its items a line apart",
                    )
                }
                return@forEachIndexed
            }
            // The device's rules for a default (app_manifest_settings.c, has_valid_default): a default
            // the device would refuse to load is refused here.
            val fits = default is String && default.isNotEmpty() && kind !in setOf("secret", "place") &&
                default.toByteArray().size <= settingValueMax && default.all { it in ' '..'~' } &&
                (kind != "toggle" || default in setOf("0", "1")) &&
                (kind != "choice" || default in (setting["options"] as List<*>)) &&
                (kind != "number" || Regex("""-?(\d+\.?\d*|\.\d+)""").matches(default)) &&
                (kind != "url" || isAddressDefault(default, serverOnly = true)) &&
                (kind != "link" || isAddressDefault(default, serverOnly = false))
            if (!fits) fail("$path: setting $number: \"default\" must be a value the setting takes")
        }
        val numbers = settings.map { it as Map<*, *> }.filter { it["type"] == "number" }.map { it["key"] }.toSet()
        settings.forEachIndexed { number, setting ->
            setting as Map<*, *>
            if (setting["type"] != "place") return@forEachIndexed
            val latitude = setting["latitude"]
            val longitude = setting["longitude"]
            if (latitude == longitude || latitude !in numbers || longitude !in numbers) {
                fail("$path: setting $number: a place names two number settings as its \"latitude\" and \"longitude\"")
            }
        }
    }

    /** app_manifest_hosts.c: host_in_url, host_in_tcp_address, manifest_is_server_value and
     * manifest_is_link_value. Authority and port parsing must stay identical; no separate DNS validator.
     * A server may be a TCP address, "tcp://host:port": its port is always written. */
    private fun isAddressDefault(value: String, serverOnly: Boolean): Boolean {
        val isTcp = serverOnly && value.startsWith("tcp://")
        val address = when {
            isTcp -> value.removePrefix("tcp://")
            value.startsWith("https://") -> value.removePrefix("https://")
            value.startsWith("http://") -> value.removePrefix("http://")
            else -> return false
        }
        val authority = address.takeWhile { it !in "/?#" }
        if (authority.isEmpty() || '@' in authority) return false
        if (serverOnly && authority.length != address.length) return false
        if ((isTcp || !serverOnly) && value.any { it !in '!'..'~' }) return false
        val colon = authority.indexOf(':')
        if (colon < 0) return !isTcp
        val port = authority.substring(colon + 1)
        if (colon == 0 || port.isEmpty() || port.any { it !in '0'..'9' }) return false
        // Leading zeroes are permitted by the firmware, regardless of digit count.
        val number = port.trimStart('0').toIntOrNull() ?: return false
        return number in 1..65535
    }

    companion object {
        val INTENTS = listOf("time_changed", "network_up", "started")
        val SETTING_TYPES = listOf("text", "secret", "number", "choice", "toggle", "place", "url", "link", "list")

        /** A pace in seconds as a person writes it; 0 when the text is not one. */
        fun paceSeconds(text: Any?): Long {
            if (text !is String) return 0
            val found =
                Regex(
                    """([0-9]{1,6}) *(s|sec|second|seconds|m|min|minute|minutes|h|hour|hours|d|day|days)?""",
                ).matchEntire(text)
                    ?: return 0
            val unit = when (found.groupValues[2].take(1)) {
                "", "s" -> 1L
                "m" -> 60L
                "h" -> 3600L
                else -> 86400L
            }
            return (found.groupValues[1].toLong() * unit).takeIf { it <= 86400 } ?: 0
        }

        fun isCompanionUrl(url: String): Boolean {
            if (!url.startsWith("https://") || url.any { it !in '!'..'~' || it in "\"<>\\" }) return false
            val authority = url.removePrefix("https://").takeWhile { it !in "/?#" }
            val host = authority.substringBefore(':')
            val labels = host.split('.')
            if (host.length > 253 || host.isEmpty() || labels.any { label ->
                    label.length !in 1..63 || label.first() == '-' || label.last() == '-' ||
                        label.any { it !in 'a'..'z' && it !in 'A'..'Z' && it !in '0'..'9' && it != '-' }
                }
            ) {
                return false
            }
            if ((labels.last().all { it in '0'..'9' } || Regex("0[xX][0-9a-fA-F]+").matches(labels.last())) &&
                (
                    labels.size != 4 || labels.any {
                        it.any { c -> c !in '0'..'9' } || (it.length > 1 && it[0] == '0') || it.toIntOrNull() !in 0..255
                    }
                    )
            ) {
                return false
            }
            if (':' in authority) {
                val port = authority.substringAfter(':')
                if (port.isEmpty() || port.any { it !in '0'..'9' } || port.toIntOrNull() !in 1..65535) return false
            }
            return true
        }

        fun fail(message: String): Nothing = throw BuildError(message)
    }
}
