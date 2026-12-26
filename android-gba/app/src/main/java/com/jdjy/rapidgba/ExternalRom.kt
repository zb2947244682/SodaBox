package com.jdjy.rapidgba

import android.content.ContentResolver
import android.net.Uri
import android.provider.DocumentsContract as Docs
import android.provider.OpenableColumns

private const val STORAGE = "com.android.externalstorage.documents"

// Use filesystem paths only as identifiers. All reads/writes go through SAF.
private fun localId(uri: Uri): String? {
    if (uri.authority == STORAGE) return runCatching { Docs.getDocumentId(uri) }.getOrNull()
    if (uri.scheme != "file") return null
    val path = uri.path ?: return null
    for (root in listOf("/storage/emulated/0/", "/sdcard/"))
        if (path.startsWith(root)) return "primary:" + path.removePrefix(root)
    return null
}

internal fun externalParent(uri: Uri): Uri? {
    val id = localId(uri) ?: return null
    if ('/' !in id) return null
    return Docs.buildDocumentUri(STORAGE, id.substringBeforeLast('/'))
}

internal fun resolveExternal(
    resolver: ContentResolver, source: Uri, games: List<Cartridge>
): Pair<Uri?, String> {
    val id = localId(source)
    val name = id?.substringAfterLast('/')?.substringAfter(':') ?: runCatching {
        if (source.scheme != "content") null else resolver.query(
            source, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null
        )?.use { if (it.moveToFirst()) it.getString(0) else null }
    }.getOrNull() ?: source.lastPathSegment?.substringAfterLast('/')
    if (name == null || !name.endsWith(".gba", true))
        return null to "无法识别 .gba 文件，请从游戏库选择游戏。"
    val candidates = games.filter { it.name.equals(name, true) }
    val match = candidates.firstOrNull {
        it.uri == source || (id != null && id == localId(it.uri))
    }
    if (match != null) return match.uri to ""
    // Other providers may use opaque IDs. Never open a different ROM by name alone.
    if (id == null && candidates.isNotEmpty() && source.scheme == "content") {
        val found = runCatching {
            val bytes = requireNotNull(resolver.openInputStream(source)).limited(GBA_ROM_LIMIT)
            candidates.firstOrNull {
                resolver.openInputStream(it.uri)?.limited(GBA_ROM_LIMIT)?.contentEquals(bytes) == true
            }
        }.getOrNull()
        if (found != null) return found.uri to ""
    }
    return null to "请授权「${name.take(100)}」所在的文件夹，授权后自动打开，存档会保存在游戏同名文件夹内。"
}
