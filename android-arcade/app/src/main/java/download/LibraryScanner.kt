package com.jdjy.scan

import com.jdjy.download.storageId
import android.provider.DocumentsContract.Document

import android.content.Context
import android.net.Uri
import android.os.storage.StorageManager
import android.provider.DocumentsContract as Docs
import com.jdjy.download.STORAGE
import java.io.File
import java.security.MessageDigest
import kotlinx.coroutines.*

internal data class ScanFile(val uri: Uri, val name: String, val location: String, val size: Long, val modified: Long)
internal data class ScanResult(val files: List<ScanFile>, val skipped: Int)

private fun candidate(name: String) = name.endsWith(".$scanPlatform", true) || name.endsWith(".zip", true)

private fun inside(path: String, base: String) =
    path.equals(base, true) || path.startsWith(base.trimEnd('/') + "/", true)

internal suspend fun scanDevice(roots: List<File>, excluded: List<File>, progress: (String) -> Unit): ScanResult {
    val found = mutableListOf<ScanFile>()
    val blocked = excluded.map { it.canonicalPath }
    val paths = ArrayDeque<File>()
    paths.addAll(roots.map { it.canonicalFile }.distinct())
    var skipped = 0
    var visited = 0
    while (paths.isNotEmpty()) {
        currentCoroutineContext().ensureActive()
        val dir = paths.removeLast()
        if (blocked.any { inside(dir.path, it) }) continue
        if (visited++ % 32 == 0) progress(dir.path)
        val files = dir.listFiles()
        if (files == null) { skipped++; continue }
        for (file in files) {
            currentCoroutineContext().ensureActive()
            val mode = try { android.system.Os.lstat(file.path).st_mode }
                catch (_: android.system.ErrnoException) { skipped++; continue }
            if (android.system.OsConstants.S_ISLNK(mode)) continue
            if (file.isDirectory) {
                if (file.name == "Android" && dir in roots) {
                    file.resolve("media").takeIf { it.isDirectory }?.let(paths::addLast)
                } else paths.addLast(file)
            } else if (candidate(file.name) && file.isFile) {
                found += ScanFile(Uri.fromFile(file), file.name, dir.path, file.length(), file.lastModified())
            }
        }
    }
    return ScanResult(found, skipped)
}

internal suspend fun scanDocuments(context: Context, source: Uri, excluded: List<Uri>,
    progress: (String) -> Unit): ScanResult {
    val blocked = excluded.filter { it.authority == source.authority }.map { it.storageId() }
    val paths = ArrayDeque<String>()
    val seen = hashSetOf<String>()
    val found = mutableListOf<ScanFile>()
    paths.add(Docs.getTreeDocumentId(source))
    var skipped = 0
    while (paths.isNotEmpty()) {
        currentCoroutineContext().ensureActive()
        val id = paths.removeLast()
        if (!seen.add(id) || blocked.any { inside(id, it) }) continue
        if (seen.size % 16 == 1) progress(id)
        val entries = try { context.scanChildren(source, id) }
        catch (e: CancellationException) { throw e }
        catch (_: Exception) { skipped++; continue }
        for ((file, directory) in entries) {
            val child = Docs.getDocumentId(file.uri)
            if (directory) paths.addLast(child)
            else if (candidate(file.name) && seen.add(child)) found += file
        }
    }
    return ScanResult(found, skipped)
}

private val columns = arrayOf(Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME,
    Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE, Document.COLUMN_LAST_MODIFIED)

private fun Context.scanChildren(tree: Uri, parent: String): List<Pair<ScanFile, Boolean>> {
    val uri = Docs.buildChildDocumentsUriUsingTree(tree, parent)
    return requireNotNull(contentResolver.query(uri, columns, null, null, null)).use { rows ->
        buildList {
            while (rows.moveToNext()) {
                val id = rows.getString(0) ?: continue
                val name = rows.getString(1) ?: continue
                add(ScanFile(Docs.buildDocumentUriUsingTree(tree, id), name, parent,
                    rows.getLong(3), rows.getLong(4)) to (rows.getString(2) == Document.MIME_TYPE_DIR))
            }
        }
    }
}

internal fun Context.libraryTrees(destination: Uri): List<Uri> =
    (clientTrees(destination) + listOf("GBA", "NDS").map {
        Docs.buildTreeDocumentUri(STORAGE, "primary:EGAME/$it")
    }).distinct()

@androidx.annotation.RequiresApi(30)
private fun Context.locations(destination: Uri): Pair<List<File>, List<File>> {
    val volumes = getSystemService(StorageManager::class.java)!!.storageVolumes.mapNotNull { volume ->
        val id = if (volume.isPrimary) "primary" else volume.uuid ?: return@mapNotNull null
        volume.directory?.let { id to it }
    }
    val excluded = libraryTrees(destination).filter { it.authority == STORAGE }.mapNotNull {
        val doc = it.storageId()
        val root = volumes.firstOrNull { (id, _) -> id.equals(doc.substringBefore(':'), true) }?.second
        root?.resolve(doc.substringAfter(':'))
    }
    check(volumes.isNotEmpty())
    return volumes.map { it.second } to excluded
}

@androidx.annotation.RequiresApi(30)
internal suspend fun Context.scanStorage(destination: Uri, progress: (String) -> Unit): ScanResult {
    val (roots, excluded) = locations(destination)
    return scanDevice(roots, excluded, progress)
}

private suspend fun Context.fingerprint(source: Uri): ByteArray {
    val hash = MessageDigest.getInstance("SHA-256")
    requireNotNull(contentResolver.openInputStream(source)).use { input ->
        val buf = ByteArray(65536)
        while (true) {
            currentCoroutineContext().ensureActive()
            val n = input.read(buf)
            if (n < 0) break
            hash.update(buf, 0, n)
        }
    }
    return hash.digest()
}

// Recheck the selected path, metadata and library exclusions before deletion.
internal fun Context.deleteScanned(destination: Uri, file: ScanFile): Boolean {
    if (!candidate(file.name)) return false
    if (file.uri.scheme == "file") {
        val path = File(requireNotNull(file.uri.path))
        if (path.name != file.name || path.parent != file.location || path.canonicalFile != path ||
            !path.isFile || path.length() != file.size || path.lastModified() != file.modified) return false
        if (android.os.Build.VERSION.SDK_INT >= 30 &&
            locations(destination).second.any { inside(path.path, it.canonicalPath) }) return false
        return path.delete()
    }
    if (file.uri.scheme != "content" || !Docs.isTreeUri(file.uri)) return false
    val id = Docs.getDocumentId(file.uri)
    if (libraryTrees(destination).any { it.authority == file.uri.authority && inside(id, it.storageId()) }) return false
    val same = contentResolver.query(file.uri, columns, null, null, null)?.use { rows ->
        rows.moveToFirst() && rows.getString(0) == id && rows.getString(1) == file.name &&
            rows.getString(2) != Document.MIME_TYPE_DIR && rows.getLong(3) == file.size &&
            rows.getLong(4) == file.modified
    }
    return same == true && Docs.deleteDocument(contentResolver, file.uri)
}

internal suspend fun Context.importScanned(destination: Uri, file: ScanFile, remove: Boolean,
    confirm: suspend (String) -> Boolean): Boolean {
    if (file.uri.scheme == "content") {
        val doc = Docs.getDocumentId(file.uri)
        require(libraryTrees(destination).none {
            it.authority == file.uri.authority && inside(doc, it.storageId())
        })
    }
    val original = if (remove) fingerprint(file.uri) else null
    installScanned(destination, file.uri, confirm)
    if (original == null) return false
    return try {
        if (!original.contentEquals(fingerprint(file.uri))) return false
        currentCoroutineContext().ensureActive()
        deleteScanned(destination, file)
    } catch (e: CancellationException) { throw e }
    catch (_: Exception) { false }
}
