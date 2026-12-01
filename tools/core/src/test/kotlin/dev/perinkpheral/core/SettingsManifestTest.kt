// SPDX-License-Identifier: MIT
package dev.perinkpheral.core

import dev.perinkpheral.core.build.ManifestCheck
import dev.perinkpheral.core.build.Sdk
import java.io.File
import java.nio.file.Files

/** More than eight settings raise a package's minimum to HOST_SINCE_SETTINGS_TWELVE: older
 * firmware refuses such a manifest, so its catalog must not offer the package. */
object SettingsManifestTest {
    @JvmStatic fun main(args: Array<String>) {
        val root = generateSequence(File(System.getProperty("user.dir")).canonicalFile) { it.parentFile }
            .first { File(it, "sdk/host_api.h").isFile }
        val sdk = Sdk(root)
        val introduced = sdk.callSince["SETTINGS_TWELVE"] ?: error("HOST_SINCE_SETTINGS_TWELVE is missing")
        check(introduced != sdk.firmwareFirst)
        val scratch = Files.createTempDirectory("perinkpheral-settings").toFile()
        try {
            val app = File(scratch, "apps/probe").apply { mkdirs() }
            fun manifest(count: Int): Map<String, Any?> {
                val manifest = linkedMapOf<String, Any?>(
                    "name" to "probe",
                    "title" to "Probe",
                    "author" to "Perinkpheral",
                    "version" to "0.1.0",
                    "abi" to 3L,
                    "settings" to (1..count).map { mapOf("key" to "k$it", "type" to "text", "title" to "T$it") },
                )
                File(app, "manifest.json").writeText(Json.pretty(manifest))
                return manifest
            }
            fun minimum(count: Int) = sdk.firmwareFor(sdk.manifestFeatures(manifest(count)))

            check(minimum(0) == sdk.firmwareFirst to null)
            check(minimum(8) == sdk.firmwareFirst to null)
            check(minimum(9) == introduced to "SETTINGS_TWELVE")
            check(minimum(12) == introduced to "SETTINGS_TWELVE")

            manifest(12)
            ManifestCheck(sdk).check(app)
            manifest(13)
            try {
                ManifestCheck(sdk).check(app)
                error("thirteen settings accepted")
            } catch (refused: BuildError) {
                check("at most 12" in refused.message.orEmpty()) { refused.message.orEmpty() }
            }
            println("settings minimum: 8 at ${sdk.firmwareFirst}, 9..12 at $introduced, 13 refused")
        } finally {
            scratch.deleteRecursively()
        }
    }
}
