package com.jdjy.download

import android.content.ContentResolver
import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract as D
import kotlinx.coroutines.*
import java.security.MessageDigest
import java.util.UUID

internal const val GAME_ROOT = "EGAME"
internal const val GBA_PATH = "$GAME_ROOT/GBA"
internal const val STORAGE = "com.android.externalstorage.documents"
internal fun gameStart(path: String) = D.buildDocumentUri(STORAGE, "primary:$path")
internal fun Uri.storageId(): String =
    if (pathSegments.size >= 4) D.getDocumentId(this) else D.getTreeDocumentId(this)
internal fun Uri.storageLabel() = storageId().replace("primary:", "内部存储 / ")

internal data class Item(val uri: Uri, val dir: Boolean)
private data class Copy(val old: Uri, val new: Uri, val hash: ByteArray)

internal fun ContentResolver.list(parent: Uri): Map<String, Item> {
    val id = parent.storageId()
    val uri = D.buildChildDocumentsUriUsingTree(parent, id)
    val result = mutableMapOf<String, Item>()
    val cols = arrayOf(D.Document.COLUMN_DOCUMENT_ID, D.Document.COLUMN_DISPLAY_NAME, D.Document.COLUMN_MIME_TYPE)
    checkNotNull(query(uri, cols, null, null, null)) { "无法打开目录，请重新授权" }.use { cursor ->
        while (cursor.moveToNext()) {
            val child = cursor.getString(0)
            val name = cursor.getString(1)
            check(name !in listOf("", ".", "..") && '/' !in name && '\\' !in name && child == "$id/$name") {
                "无法安全迁移 $name"
            }
            val item = Item(D.buildDocumentUriUsingTree(parent, child), cursor.getString(2) == D.Document.MIME_TYPE_DIR)
            check(result.put(name, item) == null) { "目录内存在重名文件 $name" }
        }
        check(!cursor.extras.getBoolean(D.EXTRA_LOADING)) { "目录正在加载，请稍后重试" }
    }
    return result
}

private suspend fun ContentResolver.digest(uri: Uri, out: java.io.OutputStream? = null): ByteArray {
    val hash = MessageDigest.getInstance("SHA-256")
    val buf = ByteArray(128 * 1024)
    checkNotNull(openInputStream(uri)).use { input ->
        while (true) {
            currentCoroutineContext().ensureActive()
            val n = input.read(buf)
            if (n < 0) break
            hash.update(buf, 0, n)
            out?.write(buf, 0, n)
        }
    }
    return hash.digest()
}

// Only delete verified source files, never recursively delete a source directory.
internal suspend fun Context.moveLibrary(
    sources: Map<String, Uri>, destination: Uri, report: (String) -> Unit,
    activate: (Uri) -> Unit
): String = withContext(Dispatchers.IO) {
    val cr = contentResolver
    val copies = mutableListOf<Copy>()
    val created = mutableListOf<Uri>()
    val target = D.buildDocumentUriUsingTree(destination, D.getTreeDocumentId(destination))
    fun checkLocal(uri: Uri) {
        require(uri.authority == STORAGE && uri.storageId().substringAfter(':', "").isNotBlank()) {
            "请选择本地存储中的游戏文件夹"
        }
    }
    checkLocal(target)
    fun folder(parent: Uri, name: String, existing: Item?): Uri {
        if (existing != null) {
            check(existing.dir) { "同名文件阻止创建 $name" }
            return existing.uri
        }
        return checkNotNull(D.createDocument(cr, parent, D.Document.MIME_TYPE_DIR, name)).also {
            check(it.storageId() == parent.storageId() + "/" + name) { "目录重名 $name" }
        }
    }
    suspend fun visit(source: Uri, dest: Uri, depth: Int) {
        check(depth < 64) { "目录层级过深" }
        val existing = cr.list(dest)
        for ((name, item) in cr.list(source)) {
            currentCoroutineContext().ensureActive()
            val other = existing[name]
            if (item.dir) {
                visit(item.uri, folder(dest, name, other), depth + 1)
                continue
            }
            report("正在校验第 " + (copies.size + 1) + " 个文件 · " + name)
            check(other?.dir != true) { "目标存在同名目录 $name" }
            val hash: ByteArray
            val result: Uri
            if (other != null) {
                hash = cr.digest(item.uri)
                result = other.uri
            } else {
                val tmp = checkNotNull(D.createDocument(cr, dest, "application/octet-stream", UUID.randomUUID().toString()))
                try {
                    hash = checkNotNull(cr.openOutputStream(tmp, "w")).use { cr.digest(item.uri, it) }
                    result = checkNotNull(D.renameDocument(cr, tmp, name))
                    created.add(result)
                    check(result.storageId() == dest.storageId() + "/" + name) { "目标已存在 $name" }
                } catch (e: Exception) {
                    runCatching { D.deleteDocument(cr, tmp) }
                    throw e
                }
            }
            check(hash.contentEquals(cr.digest(result))) { "文件内容冲突或校验失败：$name。请先处理重名文件。" }
            copies.add(Copy(item.uri, result, hash))
        }
    }
    val roots = mutableMapOf<Uri, Uri>()
    try {
        for ((sub, source) in sources) {
            checkLocal(source)
            val a = source.storageId().lowercase()
            val b = (target.storageId() + if (sub.isEmpty()) "" else "/$sub").lowercase()
            if (a == b) continue
            require(!a.startsWith("$b/") && !b.startsWith("$a/")) { "新旧目录不能互相包含" }
            val dest = if (sub.isEmpty()) target else folder(target, sub, cr.list(target)[sub])
            roots[source] = if (sub.isEmpty()) destination else dest
            visit(source, dest, 0)
        }
        currentCoroutineContext().ensureActive()
    } catch (e: Exception) {
        // A second application may have changed a completed copy while we were working.
        val verified = copies.associateBy { it.new }
        withContext(NonCancellable) {
            created.forEach { uri ->
                runCatching {
                    val copy = verified[uri]
                    if (copy == null || (copy.hash.contentEquals(cr.digest(uri)) &&
                            copy.hash.contentEquals(cr.digest(copy.old)))) D.deleteDocument(cr, uri)
                }
            }
        }
        throw e
    }
    withContext(NonCancellable) {
        val prefs = gameSources()
        val editor = prefs.edit()
        for ((key, value) in prefs.all) if (value is String) {
            val old = key.substringAfter('|').substringBefore('|')
            for ((src, dest) in roots) {
                val oldUri = Uri.parse(old)
                if (oldUri.authority != STORAGE || !D.isTreeUri(oldUri)) continue
                val id = oldUri.storageId()
                if (id != src.storageId() && !id.startsWith(src.storageId() + "/")) continue
                val next = if (id == src.storageId()) dest else
                    D.buildDocumentUriUsingTree(dest, dest.storageId() + id.removePrefix(src.storageId()))
                editor.putString(key.replace("|$old|", "|$next|"), value)
            }
        }
        check(editor.commit())
        activate(destination)
        var kept = 0
        for ((i, file) in copies.withIndex()) {
            report("正在核对并清理原文件 " + (i + 1) + "/" + copies.size)
            if (!runCatching {
                file.hash.contentEquals(cr.digest(file.new)) && file.hash.contentEquals(cr.digest(file.old)) &&
                    D.deleteDocument(cr, file.old)
            }.getOrDefault(false)) kept++
        }
        "已切换至 " + destination.storageLabel() + "，已核对 " + copies.size + " 个文件" +
            if (kept > 0) "。有 $kept 个原文件发生变化或无法删除，已保留。" else "。"
    }
}

