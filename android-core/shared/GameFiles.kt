package com.jdjy.litebox

import android.content.ContentResolver
import android.net.Uri
import android.provider.DocumentsContract as Docs
import android.provider.DocumentsContract.Document
import java.io.*
import android.content.ClipData
import android.content.Intent
import android.graphics.Bitmap

internal fun children(resolver: ContentResolver, tree: Uri, parent: String): List<Pair<Cartridge, Boolean>> {
    val uri = Docs.buildChildDocumentsUriUsingTree(tree, parent)
    return requireNotNull(resolver.query(uri, romColumns, null, null, null)).use { cursor ->
        buildList {
            while (cursor.moveToNext()) {
                val id = cursor.getString(0) ?: continue
                val name = cursor.getString(1) ?: continue
                add(Cartridge(Docs.buildDocumentUriUsingTree(tree, id), name, cursor.getLong(3)) to
                    (cursor.getString(2) == Document.MIME_TYPE_DIR))
            }
        }
    }
}

internal fun dataDirectory(resolver: ContentResolver, rom: Uri, base: String, create: Boolean): Uri? {
    val root = romParent(rom)
    val matches = children(resolver, rom, root).filter { it.first.name.equals(base, true) }
    if (matches.isNotEmpty()) {
        val (entry, directory) = matches.single()
        check(directory && entry.name == base)
        return entry.uri
    }
    if (!create) return null
    val parent = Docs.buildDocumentUriUsingTree(rom, root)
    val uri = requireNotNull(Docs.createDocument(resolver, parent, Document.MIME_TYPE_DIR, base))
    check(dataDirectory(resolver, rom, base, false) == uri)
    return uri
}

internal class GameFolder(private val resolver: ContentResolver, private val rom: Uri, private val base: String, private val nds: Boolean = false) {
    val parent = requireNotNull(dataDirectory(resolver, rom, base, true))
    private val parentId = Docs.getDocumentId(parent)
    private val columns = arrayOf(Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME)

    fun create(type: String, name: String): Uri =
        requireNotNull(Docs.createDocument(resolver, parent, type, name))

    fun find(name: String): Uri? = findAll(setOf(name))[name]

    fun findAll(names: Set<String>): Map<String, Uri> {
        val children = Docs.buildChildDocumentsUriUsingTree(rom, parentId)
        val matches = mutableMapOf<String, Uri>()
        requireNotNull(resolver.query(children, columns, null, null, null)).use { rows ->
            while (rows.moveToNext()) {
                val display = rows.getString(1) ?: continue
                val name = names.firstOrNull { it.equals(display, ignoreCase = true) } ?: continue
                if (display == name || name !in matches)
                    matches[name] = Docs.buildDocumentUriUsingTree(rom, rows.getString(0))
            }
        }
        return matches
    }

    // Only recordings named by this app for the exact ROM stem are eligible.
    fun movies(base: String): List<Cartridge> = children(resolver, rom, parentId)
        .filter { (file, directory) -> !directory && moviePattern.matchEntire(file.name)?.groupValues?.get(1) == base }
        .map { it.first }.sortedByDescending { it.name.removePrefix("$base-").removePrefix("联机-") }

    fun latestVideo(base: String): Pair<String, Uri>? {
        val children = Docs.buildChildDocumentsUriUsingTree(rom, parentId)
        val pattern = Regex(Regex.escape(base) + "-[0-9]{8}-[0-9]{6}-[0-9]{3}[.]mp4")
        var latest: Pair<String, Uri>? = null
        requireNotNull(resolver.query(children, columns, null, null, null)).use { rows ->
            while (rows.moveToNext()) {
                val name = rows.getString(1) ?: continue
                if (name.matches(pattern) && name > latest?.first.orEmpty())
                    latest = name to Docs.buildDocumentUriUsingTree(rom, rows.getString(0))
            }
        }
        return latest
    }

    fun modified(uri: Uri): Long = runCatching {
        resolver.query(uri, arrayOf(Document.COLUMN_LAST_MODIFIED), null, null, null)?.use {
            if (it.moveToFirst()) it.getLong(0) else 0L
        } ?: 0L
    }.getOrDefault(0L)

    fun writeState(name: String, bytes: ByteArray) {
        val existing = find(name)
        val previous = existing?.let { read(it, if (nds) 32 * 1024 * 1024 else 4194304) }
        val target = existing ?: create("application/octet-stream", name)
        try {
            write(target, bytes)
        } catch (failure: Exception) {
            runCatching {
                if (previous == null) Docs.deleteDocument(resolver, target)
                else write(target, previous)
            }
            throw failure
        }
    }

    fun remove(uri: Uri) { check(Docs.deleteDocument(resolver, uri)) }

    fun read(uri: Uri, limit: Int = 131088) = requireNotNull(resolver.openInputStream(uri)).limited(limit)

    fun write(uri: Uri, bytes: ByteArray) {
        requireNotNull(resolver.openOutputStream(uri, "wt")).use { it.write(bytes) }
        check(read(uri, bytes.size).contentEquals(bytes))
    }

    fun saveRecordingStart(base: String, data: ByteArray): RecordingStart {
        val formatter = java.text.SimpleDateFormat("yyyyMMdd-HHmmss-SSS", java.util.Locale.US)
        var time = System.currentTimeMillis()
        while (true) {
            val stem = "$base-${formatter.format(java.util.Date(time++))}"
            val name = "$stem.start.state"
            val movie = "$stem.mp4"
            if (findAll(setOf(name, movie)).isNotEmpty()) continue
            val uri = create("application/octet-stream", name)
            val start = RecordingStart(movie, uri)
            try {
                write(uri, data)
                return start
            } catch (e: Exception) {
                discardStart(start)
                throw e
            }
        }
    }

    fun discardStart(start: RecordingStart) {
        runCatching { Docs.deleteDocument(resolver, start.uri) }
    }

    private fun removeRecording(movie: Cartridge) {
        remove(movie.uri)
        find(movie.name.removeSuffix(".mp4") + ".start.state")?.let { remove(it) }
    }

    fun deleteRecording(movie: Cartridge) {
        check(movie in movies(base))
        removeRecording(movie)
    }

    fun exportMovie(ctx: android.content.Context, video: File, name: String): Uri {
        require(video.length() > 0)
        val previous = if (ctx.getSharedPreferences(if (nds) "nds" else "library", 0).getBoolean("oneVideo", true))
            movies(base) else emptyList()
        val saved = export(video, name, "video/mp4")
        // Only prune files seen before the write. A cleanup failure must not discard the new recording.
        for (old in previous) {
            if (old.uri == saved || old.name == name) continue
            runCatching { removeRecording(old) }.onFailure { android.util.Log.w("GameFolder", "无法清理旧录像", it) }
        }
        return saved
    }

    fun export(video: File, name: String, mime: String): Uri {
        val target = create(mime, name)
        try {
            requireNotNull(resolver.openOutputStream(target, "wt")).use { output ->
                video.inputStream().use { check(it.copyTo(output) == video.length()) }
            }
            return target
        } catch (e: Exception) {
            runCatching { Docs.deleteDocument(resolver, target) }
            throw e
        }
    }
}

internal data class RecordingStart(val movie: String, val uri: Uri)

internal val moviePattern = Regex("""(.+?)(?:-联机)?-\d{8}-\d{6}-\d{3}(?: \(\d+\))?\.mp4""")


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
    android.view.PixelCopy.request(window, bitmap, { result.complete(it) },
        android.os.Handler(android.os.Looper.getMainLooper()))
    check(kotlinx.coroutines.withTimeoutOrNull(3000) { result.await() } == android.view.PixelCopy.SUCCESS)
    return bitmap
}
