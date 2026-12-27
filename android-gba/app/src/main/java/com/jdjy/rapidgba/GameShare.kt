package com.jdjy.rapidgba

import android.content.ClipData
import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.net.Uri
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

internal fun sharedGameCache(context: Context): File {
    val cache = File(context.cacheDir, "shared-games").apply { mkdirs() }
    val cutoff = System.currentTimeMillis() - 24 * 60 * 60 * 1000L
    cache.listFiles()?.filter { it.isFile && it.lastModified() < cutoff }?.forEach { it.delete() }
    return cache
}

internal suspend fun exportLibraryZip(context: Context, game: Cartridge): Intent {
    val base = gameBase(game.name)
    val resolver = context.contentResolver
    return buildGameShare(context, GameFolder(resolver, game.uri, base), game.name, game.uri)
}

internal suspend fun buildGameShare(
    context: Context, folder: GameFolder, name: String, rom: Uri,
): Intent {
    val base = gameBase(name)
    val resolver = context.contentResolver
    val cache = sharedGameCache(context)
    val archive = File.createTempFile("game-", ".zip", cache)
    val worker = currentCoroutineContext()
    try {
        val stamp = java.time.LocalDateTime.now().format(
            java.time.format.DateTimeFormatter.ofPattern("yyyyMMdd-HHmmss-SSS", java.util.Locale.ROOT)
        )
        val files = folder.exportFiles().map { it to folder.modified(it.uri) }.sortedBy { it.second }
        ZipOutputStream(archive.outputStream().buffered()).use { zip ->
            zip.setLevel(1)
            val buffer = ByteArray(65536)
            fun copy(path: String, uri: Uri, modified: Long = 0) {
                zip.putNextEntry(ZipEntry(path).apply { if (modified > 0) time = modified })
                requireNotNull(resolver.openInputStream(uri)).use { input ->
                    while (true) {
                        worker.ensureActive()
                        val count = input.read(buffer)
                        if (count < 0) break
                        zip.write(buffer, 0, count)
                    }
                }
                zip.closeEntry()
            }
            copy("$base.gba", rom)
            zip.putNextEntry(ZipEntry("$base/"))
            zip.closeEntry()
            for ((file, time) in files) copy("$base/${file.name}", file.uri, time)
        }
        val label = "$base-$stamp.zip"
        val uri = folder.export(archive, label, "application/zip")
        archive.delete()
        return shareFile(uri, label, "application/zip", "分享游戏与存档")
    } catch (failure: Throwable) {
        archive.delete()
        throw failure
    }
}

internal fun shareFile(uri: Uri, label: String, mime: String, title: String): Intent {
    val send = Intent(Intent.ACTION_SEND).apply {
        type = mime
        putExtra(Intent.EXTRA_STREAM, uri)
        putExtra(Intent.EXTRA_TITLE, label)
        clipData = ClipData(label, arrayOf(mime), ClipData.Item(uri))
        addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
    }
    return Intent.createChooser(send, title)
}

internal suspend fun captureShell(window: android.view.Window): Bitmap {
    // Let the game redraw without menus and with the shell visible.
    repeat(2) { androidx.compose.runtime.withFrameNanos { } }
    val view = window.decorView
    val bitmap = Bitmap.createBitmap(view.width, view.height, Bitmap.Config.ARGB_8888)
    val result = kotlinx.coroutines.CompletableDeferred<Int>()
    if (android.os.Build.VERSION.SDK_INT < 26) {
        view.draw(android.graphics.Canvas(bitmap))
        return bitmap
    }
    android.view.PixelCopy.request(window, bitmap, { result.complete(it) },
        android.os.Handler(android.os.Looper.getMainLooper()))
    check(kotlinx.coroutines.withTimeoutOrNull(3000) { result.await() } == android.view.PixelCopy.SUCCESS)
    return bitmap
}

internal fun screenshotShare(
    context: Context, rom: Uri, base: String, frame: Bitmap, shell: Boolean = false, smooth: Boolean = false,
): Intent {
    val image = if (shell) frame else Bitmap.createScaledBitmap(frame, 960, 640, smooth)
    val png = File.createTempFile("gba-", ".png", context.cacheDir)
    try {
        png.outputStream().buffered().use { check(image.compress(Bitmap.CompressFormat.PNG, 100, it)) }
        val stamp = java.time.LocalDateTime.now().format(
            java.time.format.DateTimeFormatter.ofPattern("yyyyMMdd-HHmmss-SSS", java.util.Locale.ROOT)
        )
        val label = "$base-$stamp.png"
        val folder = GameFolder(context.contentResolver, rom, base)
        val uri = folder.export(png, label, "image/png")
        return shareFile(uri, label, "image/png", "截屏分享")
    } finally {
        png.delete()
    }
}
