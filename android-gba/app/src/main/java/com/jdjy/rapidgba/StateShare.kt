package com.jdjy.rapidgba

import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.core.content.FileProvider
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

internal suspend fun shareLibrarySave(ctx: Context, game: Cartridge, states: Boolean): Intent {
    val resolver = ctx.contentResolver
    val base = gameBase(game.name)
    val folder = GameFolder(resolver, game.uri, base)
    if (!states) {
        val sav = folder.exportSav()
        val uri = if (documentName(ctx, sav.uri) == sav.name) sav.uri else {
            // Give a differently named document the canonical display name without renaming the source.
            val copy = File.createTempFile("save-", ".sav", sharedGameCache(ctx))
            try {
                requireNotNull(resolver.openInputStream(sav.uri)).use { input ->
                    copy.outputStream().use { input.copyTo(it) }
                }
                FileProvider.getUriForFile(ctx, ctx.packageName + ".share", copy, sav.name)
            } catch (e: Throwable) {
                copy.delete()
                throw e
            }
        }
        return shareFile(uri, sav.name, "application/octet-stream", "分享 SAV")
    }
    val files = folder.exportFiles().filter { it.name.endsWith(".state", true) }
        .map { it to folder.modified(it.uri) }.sortedBy { it.second }
    if (files.isEmpty()) throw ReceiveFailure("还没有可分享的即时存档")
    val cache = sharedGameCache(ctx)
    val archive = File.createTempFile("states-", ".zip", cache)
    try {
        val worker = currentCoroutineContext()
        ZipOutputStream(archive.outputStream().buffered()).use { zip ->
            val buffer = ByteArray(65536)
            for ((file, modified) in files) {
                require(file.name.none { it == '/' || it == '\\' || it.isISOControl() })
                zip.putNextEntry(ZipEntry("$base/${file.name}").apply { if (modified > 0) time = modified })
                requireNotNull(resolver.openInputStream(file.uri)).use { input ->
                    while (true) {
                        worker.ensureActive()
                        val n = input.read(buffer)
                        if (n < 0) break
                        zip.write(buffer, 0, n)
                    }
                }
                zip.closeEntry()
            }
        }
        val name = "$base.states.zip"
        val uri = FileProvider.getUriForFile(ctx, ctx.packageName + ".share", archive, name)
        return shareFile(uri, name, "application/zip", "分享即时存档")
    } catch (e: Throwable) {
        archive.delete()
        throw e
    }
}

internal val stateEnding = Regex(
    """(?:-\d{8}-\d{6}-\d{3}\.(?:start|current)|\.(?:slot-[1-9]|auto|current))\.state$""",
    RegexOption.IGNORE_CASE
)

// Accept a flat list or one game folder (including a full game ZIP). Never
// use paths from the archive as destinations or load a ROM to inspect a state.
internal suspend fun importLibraryStates(ctx: Context, game: Cartridge, source: Uri): String {
    val name = documentName(ctx, source)
    if (!name.endsWith(".zip", true) && ctx.contentResolver.getType(source) !in
        setOf("application/zip", "application/x-zip-compressed")) {
        if (!name.endsWith(".state", true))
            throw ReceiveFailure("导入失败，请选择单个 STATE 或含即时档的 ZIP")
        return importLibrarySav(ctx, game, source, state = true)
    }
    val base = gameBase(game.name)
    return withLibraryZip(ctx, source) { zip ->
        val entries = linkedMapOf<String, ZipEntry>()
        var directory: String? = null
        var remaining = 4L shl 30
        for (entry in zip.entries().asSequence()) {
            val parts = entry.name.removeSuffix("/").split('/')
            require(parts.none { part -> part.isBlank() || part == "." || part == ".." ||
                part.any { it == '\\' || it == ':' || it.isISOControl() } })
            if (entry.isDirectory || !entry.name.endsWith(".state", true)) continue
            val parent = entry.name.substringBeforeLast('/', "")
            require(parts.size <= 2 && (directory == null || directory == parent))
            directory = parent
            val suffix = stateEnding.find(parts.last())?.value?.lowercase() ?: ".slot-1.state"
            if (entries.put(base + suffix, entry) != null)
                throw ReceiveFailure("ZIP 中有重复的即时存档槽位，未导入")
            require(entry.size in 0..remaining)
            remaining -= entry.size
        }
        if (entries.isEmpty()) throw ReceiveFailure("ZIP 中没有即时存档文件")
        installPackage(ctx, game.uri, zip, base, entries)
        "已导入 ${entries.size} 个即时存档"
    }
}
