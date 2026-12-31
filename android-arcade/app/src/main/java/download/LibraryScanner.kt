package com.jdjy.scan

import com.jdjy.download.storageId
import com.jdjy.arcade.*
import android.os.Build
import android.os.Environment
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

internal suspend fun scanDevice(roots: List<File>, excluded: List<File>,
    accept: (String)->Boolean = ::candidate, progress: (String) -> Unit): ScanResult {
    val found = mutableListOf<ScanFile>()
    val blocked = excluded.map { it.canonicalPath }
    val paths = ArrayDeque<File>()
    val mounts=roots.map { it.canonicalFile }.distinct()
    paths.addAll(mounts.filter { dir -> mounts.none { it!=dir && inside(dir.path,it.path) } })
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
                if (dir.name=="Android" && dir.parentFile in mounts &&
                    (file.name=="data" || file.name=="obb")) continue
                paths.addLast(file)
            } else if (accept(file.name) && file.isFile) {
                found += ScanFile(Uri.fromFile(file), file.name, dir.path, file.length(), file.lastModified())
            }
        }
    }
    return ScanResult(found, skipped)
}

internal suspend fun scanDocuments(context: Context, source: Uri, excluded: List<Uri>,
    accept: (String)->Boolean = ::candidate, progress: (String) -> Unit): ScanResult {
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
            else if (accept(file.name) && seen.add(child)) found += file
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

internal fun Context.libraryTrees(destination: Uri): List<Uri> {
    val configured=platforms.mapNotNull { shelf(it.id).getString("tree",null)?.let(Uri::parse) }
    val defaults=listOf("GBA","NDS").map { Docs.buildTreeDocumentUri(STORAGE,"primary:EGAME/$it") }
    val trees=(clientTrees(destination)+configured+defaults).distinct()
    // The system folder picker exposes managed libraries through a different authority.
    val managed=trees.filter { managed(it) }
    if(managed.isEmpty() || arcadeRoot()==null) return trees
    val mounts=volumes()
    val aliases=managed.mapNotNull { uri ->
        val id=Docs.getTreeDocumentId(uri)
        if(platforms.none { it.id==id }) return@mapNotNull null
        val folder=platformRoot(id)
        val (volume,root)=mounts.firstOrNull { folder.startsWith(it.second) } ?: return@mapNotNull null
        Docs.buildTreeDocumentUri(STORAGE,"$volume:"+folder.relativeTo(root).path)
    }
    return (trees+aliases).distinct()
}

private fun Context.volumes(): List<Pair<String,File>> {
    if(Build.VERSION.SDK_INT>=30) {
        return getSystemService(StorageManager::class.java)!!.storageVolumes.mapNotNull { volume ->
            val root=volume.directory ?: return@mapNotNull null
            (if(volume.isPrimary) "primary" else volume.uuid ?: root.name) to root
        }
    }
    // API 24–29 has no StorageVolume.directory. Resolve each mounted app directory.
    val primary=Environment.getExternalStorageDirectory()
    val others=getExternalFilesDirs(null).mapNotNull { it?.parentFile?.parentFile?.parentFile?.parentFile }
    return (listOf(primary)+others).distinct().map { (if(it==primary) "primary" else it.name) to it }
}

internal fun Context.locations(destination: Uri): Pair<List<File>, List<File>> {
    val volumes=volumes()
    check(volumes.isNotEmpty())
    val excluded=libraryTrees(destination).mapNotNull { tree ->
        when {
            managed(tree) -> {
                val id=Docs.getTreeDocumentId(tree)
                if(arcadeRoot()!=null && platforms.any { it.id==id }) platformRoot(id) else null
            }
            tree.authority==STORAGE -> {
                val doc=tree.storageId()
                val root=volumes.firstOrNull { (id,_) -> id.equals(doc.substringBefore(':'),true) }?.second
                root?.resolve(doc.substringAfter(':'))
            }
            else -> null
        }
    }
    return volumes.map { it.second } to excluded.distinct()
}

internal suspend fun Context.scanStorage(destination: Uri, accept:(String)->Boolean = ::candidate,
    progress: (String) -> Unit): ScanResult {
    val (roots, excluded) = locations(destination)
    return scanDevice(roots, excluded, accept, progress)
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
        if (locations(destination).second.any { inside(path.path, it.canonicalPath) }) return false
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
