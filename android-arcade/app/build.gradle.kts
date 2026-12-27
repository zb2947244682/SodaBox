import java.time.LocalDate
import java.util.Properties
import java.security.MessageDigest
import java.nio.file.AtomicMoveNotSupportedException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}
base { archivesName = "RapidGBA" }
// Keep this release check self-contained so RapidGBA also builds outside LiteBox.
val versionFile = rootProject.file("release.properties")
val release = Properties().apply { versionFile.inputStream().use { load(it) } }
var madeOn = release.getProperty("date") ?: LocalDate.now().toString()
var appCode = release.getProperty("code").toInt()
var appVersion = release.getProperty("version")
val packaging = gradle.startParameter.taskNames.any {
    if (it.removePrefix(":").startsWith("plugins:")) return@any false
    val task = it.substringAfterLast(':').lowercase()
    task == "build" || listOf("assemble", "bundle", "package", "install").any { prefix -> task.startsWith(prefix) }
}
val runtimeSupport = rootProject.fileTree("../android-core") {
    include("shared/*.kt", "ui/Palette.kt", "ui/Storage.kt")
}
val prepareNdsRuntime = tasks.register<Sync>("prepareNdsRuntime") {
    from(runtimeSupport)
    exclude("shared/LocalSendDialog.kt")
    into(layout.buildDirectory.dir("generated/arcade/nds"))
}
val builtInAssets = listOf("ps2","nes","psx","sfc","psp")
val prepareBuiltinCores = tasks.register<Sync>("prepareBuiltinCores") {
    for (id in builtInAssets) {
        from(rootProject.file("plugins/src/$id/assets")) {
            eachFile { if (path.startsWith("licenses/")) path = "licenses/$id/" + path.removePrefix("licenses/") }
        }
    }
    into(layout.buildDirectory.dir("generated/arcade/builtin"))
}
if (packaging) {
    val digest = MessageDigest.getInstance("SHA-256")
    val inputs = rootProject.fileTree(".") {
        include("app/libs/*.aar","app/src/main/**", "app/src/release/**", "app/build.gradle.kts", "build.gradle.kts",
            "settings.gradle.kts", "gradle.properties", "gradle/libs.versions.toml", "gradle/wrapper/gradle-wrapper.properties",
            "vendor/zui/**")
    }.files.toMutableSet()

    inputs.addAll(rootProject.fileTree("ndscore") { include("src/**","build.gradle.kts") }.files)
    for (id in builtInAssets) inputs.addAll(rootProject.fileTree("plugins/src/$id/assets").files)
    inputs.addAll(runtimeSupport.files)
    inputs.addAll(rootProject.fileTree("../android-core/app/src/main/cpp") { include("filters.c","window_yuv.c") }.files)
    val root = rootProject.projectDir
    for (input in inputs.sortedBy { it.relativeTo(root).invariantSeparatorsPath }) {
        val path = input.relativeTo(root).invariantSeparatorsPath
        digest.update(path.toByteArray())
        digest.update(0.toByte())
        val normalized = if (input.extension in setOf("kt","kts","java","c","h","cpp","xml","txt","toml","properties"))
            input.readText().replace("\r\n","\n").toByteArray() else input.readBytes()
        digest.update(MessageDigest.getInstance("SHA-256").digest(normalized))
    }
    val fingerprint = digest.digest().joinToString("") { "%02x".format(it) }
    if (fingerprint != release.getProperty("source")) {
        madeOn = LocalDate.now().toString()
        appCode++
        appVersion = appVersion.substringBeforeLast('.') + "." + (appVersion.substringAfterLast('.').toInt()+1)
        val temp = File.createTempFile("soda-release-", ".tmp", System.getenv("TEMP")?.let { File(it) })
        try {
            temp.writeText("version=$appVersion\ncode=$appCode\nsource=$fingerprint\ndate=$madeOn\n")
            // Windows TEMP and the checkout may be on different volumes.
            try {
                Files.move(temp.toPath(), versionFile.toPath(), StandardCopyOption.ATOMIC_MOVE)
            } catch (_: AtomicMoveNotSupportedException) {
                Files.move(temp.toPath(), versionFile.toPath(), StandardCopyOption.REPLACE_EXISTING)
            }
        } finally { temp.delete() }
    }
}

tasks.named("preBuild") { dependsOn(prepareNdsRuntime,prepareBuiltinCores) }
android {
    sourceSets.getByName("main").kotlin.srcDir(layout.buildDirectory.dir("generated/arcade/nds").get().asFile)
    sourceSets.getByName("main").assets.srcDir("src/main/localization")
    sourceSets.getByName("main").assets.srcDir("src/main/receiptAssets")
    sourceSets.getByName("main").assets.srcDir(layout.buildDirectory.dir("generated/arcade/builtin").get().asFile)
    namespace = "com.jdjy.rapidgba"
    compileSdk = 37
    ndkVersion = "28.2.13676358"
    defaultConfig {
        applicationId = "com.jdjy.rapidgba"
        minSdk = 24
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        targetSdk = 37
        versionCode = appCode
        versionName = appVersion
        buildConfigField("String", "MADE_ON", "\"$madeOn\"")
        ndk { abiFilters += listOf("arm64-v8a","armeabi-v7a","x86_64") }
    }
    buildTypes { debug { applicationIdSuffix = ".debug" } }
    externalNativeBuild { cmake { path = file("src/main/cpp/CMakeLists.txt"); version = "3.22.1" } }
    buildFeatures { compose = true; buildConfig = true }
    compileOptions {
        isCoreLibraryDesugaringEnabled = true
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}
dependencies {
    coreLibraryDesugaring("com.android.tools:desugar_jdk_libs_nio:2.1.5")
    implementation(project(":ndscore"))
    implementation(files("libs/libretrodroid-0.13.2.aar"))
    implementation(libs.androidx.lifecycle.viewmodel.compose)
    implementation(libs.androidx.lifecycle.service)
    androidTestImplementation("androidx.test:runner:1.7.0")
    androidTestImplementation("androidx.test.ext:junit:1.3.0")
    implementation("androidx.media3:media3-exoplayer:1.8.0")
    implementation("androidx.media3:media3-ui:1.8.0")
    implementation("com.journeyapps:zxing-android-embedded:4.3.0")
    implementation(platform(libs.androidx.compose.bom))
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.lifecycle.runtime.ktx)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.graphics)
    implementation(libs.androidx.compose.ui.tooling.preview)
    implementation(libs.androidx.compose.foundation)
    implementation(libs.kotlinx.coroutines.android)

    implementation(libs.zui.compose)

    debugImplementation("androidx.concurrent:concurrent-futures:1.2.0")
    debugImplementation(libs.androidx.compose.ui.tooling)
}
