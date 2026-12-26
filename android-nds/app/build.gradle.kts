import java.time.LocalDate
import java.util.Properties
import java.security.MessageDigest
import java.nio.file.AtomicMoveNotSupportedException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.nio.ByteBuffer
import java.nio.ByteOrder

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}
base { archivesName = "Soda" }
// Keep this release check self-contained so Soda includes all NDS sources.
val versionFile = file("../release.properties")
val release = Properties().apply { versionFile.inputStream().use { load(it) } }
var madeOn = release.getProperty("date") ?: LocalDate.now().toString()
var appCode = release.getProperty("code").toInt()
var appVersion = release.getProperty("version")
val packaging = gradle.startParameter.taskNames.any {
    if (!it.removePrefix(":").startsWith("soda:")) return@any false
    val task = it.substringAfterLast(':').lowercase()
    if ("debug" in task) return@any false
    task == "build" || listOf("assemble", "bundle", "package", "install").any { prefix -> task.startsWith(prefix) }
}
if (packaging) {
    val digest = MessageDigest.getInstance("SHA-256")
    val inputs = rootProject.fileTree(".") {
        include("shared/**", "ui/**", "app/src/main/**", "app/src/release/**", "app/build.gradle.kts", "build.gradle.kts",
            "settings.gradle.kts", "gradle.properties", "gradle/libs.versions.toml", "gradle/wrapper/gradle-wrapper.properties",
            "vendor/zui/**")
    }.files.toMutableSet()
    inputs.addAll(rootProject.fileTree("../android-nds") { include("app/src/main/**", "app/build.gradle.kts", "ndscore/src/main/**","ndscore/build.gradle.kts") }.files)
    inputs.addAll(rootProject.fileTree("../android-gba/app/src/main/java/feedback").files)
    inputs.addAll(rootProject.fileTree("../android-gba/app/src/main/java/controller").files)
    inputs.addAll(rootProject.fileTree("../android-gba/app/src/main/localization").files)
    inputs.add(rootProject.file("../android-gba/app/src/main/cpp/filters.c").canonicalFile)
    inputs.addAll(rootProject.fileTree("../android-gba/app/src/main/java/updates").files)
    inputs.addAll(rootProject.fileTree("../android-gba/app/src/main/receiptAssets").files)
    inputs.addAll(rootProject.fileTree("../android-gba/app/src/main/java/transfer").files)
    inputs.add(rootProject.file("../win-cpp/src/lite.ico").canonicalFile)
    inputs.addAll(rootProject.fileTree("../android-gba/vendor/zui").files.map { it.canonicalFile })
    inputs.addAll(rootProject.fileTree("../android-nds/ndscore") {
        include("src/main/**", "build.gradle.kts")
    }.files)
    inputs.add(rootProject.file("app/src/main/cpp/window_yuv.c"))
    inputs.addAll(rootProject.fileTree("../android-gba/app/src/main/java/download").files)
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

android {
    packaging.jniLibs.useLegacyPackaging = true

    sourceSets.getByName("main").assets.srcDir(rootProject.file("../android-gba/app/src/main/localization"))
    sourceSets.getByName("main").res.srcDir(rootProject.file("app/src/main/res"))
    sourceSets.getByName("main").assets.srcDir(rootProject.file("../android-gba/app/src/main/receiptAssets"))
    sourceSets.getByName("main").kotlin.apply {
        srcDir(rootProject.file("../android-gba/app/src/main/java/download"))
        srcDir(rootProject.file("shared"))
        srcDir(rootProject.file("../android-gba/app/src/main/java/feedback"))
        srcDir(rootProject.file("../android-gba/app/src/main/java/controller"))
        srcDir(rootProject.file("../android-gba/app/src/main/java/updates"))
        srcDir(rootProject.file("../android-gba/app/src/main/java/transfer"))
        srcDir(rootProject.file("ui"))
        srcDir(rootProject.file("app/src/main/java"))

    }
    namespace = "com.jdjy.flashcast"
    compileSdk = 37
    ndkVersion = "28.2.13676358"
    defaultConfig {
        applicationId = "com.jdjy.soda"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        minSdk = 33
        targetSdk = 37
        versionCode = appCode
        versionName = appVersion
        buildConfigField("String", "MADE_ON", "\"$madeOn\"")
        ndk { abiFilters += listOf("arm64-v8a","x86_64") }
    }
    buildTypes { debug { applicationIdSuffix = ".debug" } }
    buildFeatures { compose = true; buildConfig = true }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}
dependencies {
    implementation(project(":ndscore"))
    implementation("androidx.media3:media3-exoplayer:1.8.0")
    implementation("androidx.media3:media3-ui:1.8.0")
    androidTestImplementation("androidx.test:runner:1.7.0")
    androidTestImplementation("androidx.test.ext:junit:1.3.0")
    androidTestImplementation(platform(libs.androidx.compose.bom))
    androidTestImplementation("androidx.compose.ui:ui-test-junit4")
    androidTestImplementation("androidx.test.espresso:espresso-core:3.7.0")
    testImplementation("junit:junit:4.13.2")
    implementation(platform(libs.androidx.compose.bom))
    implementation("com.journeyapps:zxing-android-embedded:4.3.0")
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.lifecycle.runtime.ktx)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.lifecycle.viewmodel.compose)
    implementation(libs.androidx.lifecycle.service)
    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.graphics)
    implementation(libs.androidx.compose.ui.tooling.preview)
    implementation(libs.androidx.compose.foundation)
    implementation(libs.kotlinx.coroutines.android)

    implementation(libs.zui.compose)

    debugImplementation("androidx.concurrent:concurrent-futures:1.2.0")
    debugImplementation(libs.androidx.compose.ui.tooling)
}

// Extract the full rounded tile from the Windows ICO, without redrawing the artwork.
abstract class LiteBoxIcons : DefaultTask() {
    @get:InputFile
    @get:PathSensitive(PathSensitivity.NONE)
    abstract val icon: RegularFileProperty

    @get:OutputDirectory abstract val output: DirectoryProperty

    @TaskAction
    fun generate() {
        val data = ByteBuffer.wrap(icon.get().asFile.readBytes()).order(ByteOrder.LITTLE_ENDIAN)
        val entry = (0 until data.getShort(4).toInt()).map { 6 + it * 16 }.first {
            data.getShort(it).toInt() == 0 && data.getShort(it + 6).toInt() == 32
        }
        val offset = data.getInt(entry + 12)
        val size = data.getInt(entry + 8)
        require(data.getInt(offset) == 0x474e5089)
        val dir = output.get().dir("drawable-nodpi").asFile.apply { mkdirs() }
        dir.resolve("ic_brand.png").writeBytes(data.array().copyOfRange(offset, offset + size))
    }
}

val liteBoxIcons = tasks.register<LiteBoxIcons>("generateLiteBoxIcons") {
    icon.set(layout.projectDirectory.file("../../win-cpp/nds/controller.ico"))
    output.set(layout.buildDirectory.dir("generated/liteboxBrand"))
}

androidComponents.onVariants { variant ->
    variant.sources.res?.addGeneratedSourceDirectory(liteBoxIcons, LiteBoxIcons::output)
}
