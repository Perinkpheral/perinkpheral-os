// SPDX-License-Identifier: MIT
// The tools' core library: the contract, application formats, build and checks, catalog,
// device client and simulator network. Used by the CLion plugin and by tools/cli. Depends
// on the JDK and Kotlin only.
plugins {
    id("org.jetbrains.kotlin.jvm")
}

group = "dev.perinkpheral"
version = "0.1.0"

kotlin {
    jvmToolchain(21)
    // Reuses the CLI contract generators in native-test tool wrappers.
    sourceSets.test {
        kotlin.srcDir("../cli/src/main/kotlin")
        kotlin.include("dev/perinkpheral/core/**", "dev/perinkpheral/cli/ContractTools.kt")
    }
}

// Uses only JDK/Kotlin, including a local HTTP server for transport failure cases.
val firmwareUpdateTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.device.FirmwareUpdateTest")
}
tasks.check { dependsOn(firmwareUpdateTest) }
val enduranceTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.device.EnduranceTest")
}
tasks.check { dependsOn(enduranceTest) }
val builderSafetyTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.BuilderSafetyTest")
}
tasks.check { dependsOn(builderSafetyTest) }
// The tests above have a main entry point, not JUnit annotations.
tasks.test { failOnNoDiscoveredTests.set(false) }

val publisherTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.catalog.PublisherTest")
}
tasks.check { dependsOn(publisherTest) }

val manifestAuthorTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.ManifestAuthorTest")
}
tasks.check { dependsOn(manifestAuthorTest) }

val simulatorHeadersTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.simulator.SimulatorHeadersTest")
}
tasks.check { dependsOn(simulatorHeadersTest) }

val deviceTimeZonesTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.DeviceTimeZonesTest")
}
tasks.check { dependsOn(deviceTimeZonesTest) }

val simulatorPortTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.simulator.SimulatorPortTest")
}
tasks.check { dependsOn(simulatorPortTest) }

val simulatorMocksTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.simulator.SimulatorMocksTest")
}
tasks.check { dependsOn(simulatorMocksTest) }

val inOrderTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.simulator.InOrderTest")
}
tasks.check { dependsOn(inOrderTest) }

val preinstalledTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.catalog.PreinstalledTest")
}
tasks.check { dependsOn(preinstalledTest) }

// Compiles C for this computer and builds a module: reports itself skipped and passes when
// there is no C compiler or no wasi-sdk (WASI_SDK_PATH).
val appCheckTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.check.AppCheckTest")
}
tasks.check { dependsOn(appCheckTest) }

val pollManifestTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.PollManifestTest")
}
tasks.check { dependsOn(pollManifestTest) }

val settingsManifestTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.SettingsManifestTest")
}
tasks.check { dependsOn(settingsManifestTest) }

// Targeted native regressions; the full host suite runs separately in CI.
val appsysTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.AppsysTest")
}
tasks.check { dependsOn(appsysTest) }

val networkRecoveryTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.NetworkRecoveryTest")
}
tasks.check { dependsOn(networkRecoveryTest) }

val documentationTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.DocumentationTest")
}
tasks.check { dependsOn(documentationTest) }

val responseMutationsTest by tasks.registering(JavaExec::class) {
    maxHeapSize = "256m" // Wide JSON regression must stay bounded before a subprocess starts.
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.check.ResponseMutationsTest")
}
tasks.check { dependsOn(responseMutationsTest) }

val contractSnapshotTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.ContractSnapshotTest")
}
tasks.check { dependsOn(contractSnapshotTest) }

val stressServerTest = tasks.register<JavaExec>("stressServerTest") {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.device.StressServerTest")
}
val stressRunTest = tasks.register<JavaExec>("stressRunTest") {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.device.StressRunTest")
}
tasks.check { dependsOn(stressServerTest, stressRunTest) }

val graphicsContractTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.GraphicsContractTest")
}
tasks.check { dependsOn(graphicsContractTest) }

val sdkDevexTest by tasks.registering(JavaExec::class) {
    dependsOn(tasks.testClasses)
    classpath = sourceSets.test.get().runtimeClasspath
    mainClass.set("dev.perinkpheral.core.SdkDevexTest")
}
tasks.check { dependsOn(sdkDevexTest) }
