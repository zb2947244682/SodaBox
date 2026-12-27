package com.jdjy.litebox

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract as Docs
import android.provider.OpenableColumns
import java.io.*
import java.security.MessageDigest
import java.util.UUID
import java.util.zip.*
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

internal val Cartridge.stem get() = name.dropLast(4)
internal val Context.dsPrefs get() = getSharedPreferences("nds", 0)
internal fun Context.displayName(uri: Uri): String =
    contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
        if (it.moveToFirst()) it.getString(0) else null
    } ?: error("无法访问文件")

internal fun dsStamp() = java.time.LocalDateTime.now().format(
    java.time.format.DateTimeFormatter.ofPattern("yyyyMMdd-HHmmss-SSS", java.util.Locale.ROOT))

internal fun validTitle(name: String) = name.endsWith(".nds", true) &&
    name.dropLast(4).let { it.isNotBlank() && it != "." && it != ".." && it.last() !in ". " } &&
    name.none { it.isISOControl() || it in "/\\:*?\"<>|" }

internal fun Context.dsGames(tree: Uri) =
    children(contentResolver, tree, directoryId(tree))
        .filter { !it.second && validTitle(it.first.name) }.map { it.first }.sortedBy { it.name.lowercase() }

internal fun Context.dsFolder(game: Cartridge): GameFolder {
    require(validTitle(game.name))
    return GameFolder(contentResolver, game.uri, game.stem, nds = true)
}

internal fun Context.input(uri: Uri) = requireNotNull(contentResolver.openInputStream(uri))
internal fun Context.digest(uri: Uri): ByteArray = input(uri).use { stream ->
    val hash = MessageDigest.getInstance("SHA-256")
    val buffer = ByteArray(131072)
    while (true) {
        val n = stream.read(buffer)
        if (n < 0) break
        hash.update(buffer, 0, n)
    }
    hash.digest()
}

internal fun dsState(data: ByteArray, id: ByteArray): ByteArray {
    val output = ByteArrayOutputStream()
    output.write(id)
    output.write(MessageDigest.getInstance("SHA-256").digest(data))
    val deflater = Deflater(Deflater.BEST_SPEED)
    try { DeflaterOutputStream(output, deflater).use { it.write(data) } }
    finally { deflater.end() }
    return output.toByteArray()
}

internal fun unpackState(bytes: ByteArray, id: ByteArray): ByteArray {
    require(bytes.size > 64 && id.contentEquals(bytes.copyOfRange(0, 32))) { "存档与当前游戏或第二卡槽不匹配" }
    val data = InflaterInputStream(ByteArrayInputStream(bytes, 64, bytes.size - 64)).limited(32 shl 20)
    require(MessageDigest.getInstance("SHA-256").digest(data).contentEquals(bytes.copyOfRange(32, 64)))
    return data
}

internal fun GameFolder.dsSlots(base: String) =
    findAll((1..com.jdjy.feedback.SLOT_COUNT).map { "$base.slot-$it.state" }.toSet()+"$base.auto.state").entries
        .sortedWith(compareByDescending<Map.Entry<String, Uri>> { modified(it.value) }.thenBy { it.key })

internal enum class DsDelete(val label: String, val bulk: String) {
    SAVE("清除存档", "清空全部存档"), MOVIE("清除录像", "清空全部录像"),
    SHOT("清除截图", "清空全部截图"),
    ROM("只删除 ROM", "清空全部 ROM"), ALL("全部删除", "");

    fun accepts(base: String, name: String): Boolean {
        if (!name.startsWith(base)) return false
        val suffix = name.removePrefix(base)
        val save = suffix == ".sav.imported" || suffix.matches(Regex("""\.(?:sav|slot-[1-9]\.state|auto\.state|current\.state)\.import-[0-9a-f-]{36}\.bak""")) || suffix == ".current.state" || suffix == ".auto.state" || suffix == ".sav" || suffix.matches(Regex("""\.slot-[1-9]\.state"""))
        val movie = moviePattern.matchEntire(name)?.groupValues?.get(1) == base
        return when (this) {
            SAVE -> save
            SHOT -> suffix.matches(Regex("""-\d{8}-\d{6}-\d{3}(?: \(\d+\))?\.png"""))
            MOVIE -> movie
            ROM -> false
            ALL -> save || movie || suffix.matches(Regex("""-\d{8}-\d{6}-\d{3}\.(png|zip)"""))
        }
    }
}

internal fun Context.dsPlan(tree: Uri, game: Cartridge?, target: DsDelete): Set<Cartridge> {
    val files = linkedSetOf<Cartridge>()
    val root = children(contentResolver, tree, directoryId(tree))
    for ((item, dir) in root) {
        if (!dir && (game == null || game.uri == item.uri) && validTitle(item.name) &&
            (target == DsDelete.ROM || target == DsDelete.ALL)) files.add(item)
        if (dir && (game == null || item.name == game.stem) && target != DsDelete.ROM) {
            for ((file, nested) in children(contentResolver, tree, Docs.getDocumentId(item.uri)))
                if (!nested && target.accepts(item.name, file.name)) files.add(file)
        }
    }
    return files
}

internal suspend fun Context.dsZip(game: Cartridge): Intent {
    val tmp = File.createTempFile("nds", ".zip", cacheDir)
    try {
        buildDsArchive(game, tmp, SendKind.BOTH, true)
        val name = game.stem + "-" + dsStamp() + ".zip"
        return shareFile(dsFolder(game).export(tmp, name, "application/zip"), name, "application/zip", "分享游戏与存档")
    } finally { tmp.delete() }
}

private val stateSuffix = Regex(
    """(?:-\d{8}-\d{6}-\d{3}\.(?:start|current)|\.(?:slot-[1-9]|auto|current))\.state$""",
    RegexOption.IGNORE_CASE)
private val mediaSuffix = Regex("""-\d{8}-\d{6}-\d{3}(?: \(\d+\))?\.(?:png|mp4)$""", RegexOption.IGNORE_CASE)

private fun stateName(base: String, name: String, loose: Boolean = false): String {
    val suffix = stateSuffix.find(name)?.value?.lowercase()
    return base + (suffix?.takeUnless { loose && it == ".current.state" } ?: ".slot-1.state")
}

private fun Context.exportFiles(game: Cartridge, folder: GameFolder): List<Cartridge> {
    val base = game.stem
    val files = children(contentResolver, game.uri, Docs.getDocumentId(folder.parent))
        .filter { (file, dir) -> !dir && !file.name.endsWith(".zip", true) &&
            !file.name.endsWith(".part", true) && !file.name.endsWith(".sav.imported", true) &&
            !file.name.endsWith(".pending.sav", true) }.map { it.first }
    val savs = files.filter { it.name.endsWith(".sav", true) }
    val sav = savs.firstOrNull { it.name.equals("$base.sav", true) } ?: savs.singleOrNull()
    val names = files.mapTo(sortedSetOf(String.CASE_INSENSITIVE_ORDER)) { it.name }
    return files.map { file ->
        val name = when {
            file == sav -> "$base.sav"
            file.name.endsWith(".state", true) -> stateName(base, file.name)
            else -> mediaSuffix.find(file.name)?.let { base + it.value } ?: file.name
        }
        if (file.name.equals(name, true) || names.add(name)) file.copy(name = name) else file
    }
}

internal fun Context.exportDsSav(game: Cartridge, destination: Uri) {
    val sav = exportFiles(game, dsFolder(game)).firstOrNull { it.name == "${game.stem}.sav" }
        ?: throw ReceiveFailure("还没有可分享的 SAV 存档")
    if (sav.uri == destination) return
    val temp = File.createTempFile("nds-", ".sav", cacheDir)
    try {
        input(sav.uri).use { src -> temp.outputStream().use { src.copyTo(it) } }
        temp.inputStream().use { src ->
            requireNotNull(contentResolver.openOutputStream(destination, "wt")).use { src.copyTo(it) }
        }
    } finally { temp.delete() }
}

internal suspend fun Context.dsShareSave(game: Cartridge, states: Boolean): Intent {
    val base = game.stem
    val name = if (states) "$base.states.zip" else "$base.sav"
    val cache = File(cacheDir, "shared-games").apply { mkdirs() }
    val cutoff = System.currentTimeMillis() - 86400000L
    cache.listFiles()?.filter { it.isFile && it.lastModified() < cutoff }?.forEach { it.delete() }
    val file = File.createTempFile("nds-", if (states) ".zip" else ".sav", cache)
    try {
        if (states) buildDsArchive(game, file, SendKind.SAVES, false, statesOnly = true)
        else {
            val sav = exportFiles(game, dsFolder(game)).firstOrNull { it.name == name }
                ?: throw ReceiveFailure("还没有可分享的 SAV 存档")
            input(sav.uri).use { src -> file.outputStream().use { src.copyTo(it) } }
        }
        val uri = androidx.core.content.FileProvider.getUriForFile(this, "$packageName.share", file, name)
        return shareFile(uri, name, if (states) "application/zip" else "application/octet-stream",
            if (states) "分享即时存档" else "分享 SAV")
    } catch (e: Throwable) { file.delete(); throw e }
}

internal suspend fun Context.buildDsArchive(game: Cartridge, tmp: File, kind: SendKind,
    withVideo: Boolean, statesOnly: Boolean = false) {
    val folder = dsFolder(game)
    val base = game.stem
    val job = currentCoroutineContext()
    val buffer = ByteArray(131072)
    ZipOutputStream(tmp.outputStream().buffered()).use { zip ->
        zip.setLevel(1)
        fun entry(name: String, uri: Uri, time: Long = System.currentTimeMillis()) {
            zip.putNextEntry(ZipEntry(name).apply { if (time > 0) this.time = time })
            input(uri).use {
                while (true) {
                    job.ensureActive()
                    val n = it.read(buffer)
                    if (n < 0) break
                    zip.write(buffer, 0, n)
                }
            }
            zip.closeEntry()
        }
        if (kind != SendKind.SAVES) entry("$base.nds", game.uri)
        zip.putNextEntry(ZipEntry("$base/"))
        zip.closeEntry()
        if (kind == SendKind.ROM) return@use
        val files = exportFiles(game, folder).filter {
            it.name.endsWith(".state", true) || !statesOnly && (it.name == "$base.sav" || withVideo)
        }.map { it to folder.modified(it.uri) }.sortedBy { it.second }
        if (kind == SendKind.SAVES && files.isEmpty())
            throw ReceiveFailure(if (statesOnly) "还没有可分享的即时存档" else "还没有可发送的存档。")
        for ((file, modified) in files) entry("$base/${file.name}", file.uri, modified)
    }
}

internal fun Context.dsDocumentName(uri: Uri) =
    if (uri.scheme == "file") requireNotNull(uri.lastPathSegment) else displayName(uri)

internal suspend fun Context.importDsFile(tree: Uri, source: Uri, target: Cartridge? = null,
    mode: String = "", confirm: suspend (String) -> Boolean = { true }): String {
    val name = if (mode == "sav" && target != null) target.name else dsDocumentName(source)
    val extension = name.substringAfterLast('.', "").lowercase()
    val type = when (mode) {
        "sav" -> "sav"
        "state" -> if (extension == "zip" || contentResolver.getType(source) == "application/zip") "states" else "state"
        "zip" -> "zip"
        else -> extension
    }
    require(type in setOf("sav", "state", "states", "nds", "zip"))
    if (type == "state") require(extension == "state")
    return dsImport(tree, source, type == "zip" || type == "states", target, type, confirm)
}

private data class DsWrite(val name: String, val old: Uri?, var temp: Uri, var backup: Uri? = null) {
    val isSave get() = name.endsWith(".sav", true) || name.endsWith(".state", true)
}

// Stage and verify every replacement before committing. Only importer-created documents are removed on failure.
internal suspend fun Context.dsImport(tree: Uri, source: Uri, zip: Boolean, selected: Cartridge? = null,
    mode: String = if (zip) "zip" else "nds", confirm: suspend (String) -> Boolean = { true }): String {
    val resolver = contentResolver
    val root = Docs.buildDocumentUriUsingTree(tree, directoryId(tree))
    val tmp = File.createTempFile("nds", ".part", cacheDir)
    val pending = mutableListOf<DsWrite>()
    val job = currentCoroutineContext()
    try {
        fun stage(parent: Uri, name: String, stream: InputStream, limit: Long, entry: ZipEntry? = null): ByteArray {
            stream.use { input ->
                val matches = children(resolver, tree, Docs.getDocumentId(parent)).filter { it.first.name.equals(name, true) }
                val old = if (matches.isEmpty()) null else matches.single().let {
                    require(!it.second && it.first.name == name)
                    it.first.uri
                }
                val doc = requireNotNull(Docs.createDocument(resolver, parent, "application/octet-stream", UUID.randomUUID().toString() + ".part"))
                pending += DsWrite(name, old, doc)
                val hash = MessageDigest.getInstance("SHA-256")
                val crc = CRC32()
                var size = 0L
                requireNotNull(resolver.openOutputStream(doc, "wt")).use { out ->
                    val buffer = ByteArray(131072)
                    while (true) {
                        job.ensureActive()
                        val n = input.read(buffer)
                        if (n < 0) break
                        size += n
                        require(size <= limit)
                        hash.update(buffer, 0, n)
                        crc.update(buffer, 0, n)
                        out.write(buffer, 0, n)
                    }
                }
                require(entry == null || (entry.size == size && entry.crc == crc.value))
                val expected = hash.digest()
                check(expected.contentEquals(digest(doc)))
                return expected
            }
        }
        suspend fun folderFor(base: String, checkConflict: Boolean): GameFolder {
            require(validTitle("$base.nds"))
            if (checkConflict && children(resolver, tree, directoryId(tree)).any {
                it.first.name.equals("$base.nds", true) || it.first.name.equals(base, true)
            } && !confirm("$base.nds")) throw ReceiveFailure("已跳过")
            // The tree grant may be EGAME while the destination is its NDS child.
            val rom = Docs.buildDocumentUriUsingTree(tree, directoryId(tree) + "/$base.nds")
            return GameFolder(resolver, rom, base, true)
        }
        fun marker(folder: GameFolder, base: String) =
            stage(folder.parent, "$base.sav.imported", byteArrayOf(1).inputStream(), 1)
        val title = if (!zip) {
            val name = if (mode == "sav" && selected != null) selected.name else dsDocumentName(source)
            val base = selected?.stem ?: when (mode) {
                "state" -> stateSuffix.find(name)?.let { name.take(it.range.first) } ?: name.substringBeforeLast('.')
                else -> name.substringBeforeLast('.')
            }
            val folder = folderFor(base, mode == "nds")
            when (mode) {
                "sav" -> {
                    stage(folder.parent, "$base.sav", input(source), Long.MAX_VALUE)
                    marker(folder, base)
                }
                "state" -> stage(folder.parent, stateName(base, name, loose = true), input(source), Long.MAX_VALUE)
                else -> {
                    require(validTitle(name))
                    stage(root, "$base.nds", input(source), 512L shl 20)
                }
            }
            "$base.nds"
        } else {
            input(source).use { from ->
                tmp.outputStream().use { to ->
                    val buffer = ByteArray(131072)
                    var size = 0L
                    while (true) {
                        job.ensureActive()
                        val n = from.read(buffer)
                        if (n < 0) break
                        size += n
                        require(size <= (4L shl 30))
                        to.write(buffer, 0, n)
                    }
                }
            }
            ZipFile(tmp).use { archive ->
                require(archive.size() in 1..8192)
                val all = archive.entries().asSequence().toList()
                val seen = sortedSetOf(String.CASE_INSENSITIVE_ORDER)
                for (entry in all) {
                    require(seen.add(entry.name))
                    require(entry.name.removeSuffix("/").split('/').none { part ->
                        part.isBlank() || part == "." || part == ".." || part.any { it == '\\' || it == ':' || it.isISOControl() }
                    })
                }
                val files = all.filterNot { it.isDirectory }
                val statesOnly = mode == "states"
                val roms = files.filter { validTitle(it.name) }
                require(statesOnly || roms.size <= 1)
                val rom = if (statesOnly) null else roms.singleOrNull()
                val data = if (statesOnly) files.filter { it.name.endsWith(".state", true) }
                    else files.filter { it !== rom && it.name != "soda-platform.txt" }
                if (statesOnly && data.isEmpty()) throw ReceiveFailure("ZIP 中没有即时存档文件")
                val parent = data.map { it.name.substringBeforeLast('/', "") }.distinct()
                require(parent.size <= 1 && parent.none { '/' in it })
                val base = if (statesOnly) requireNotNull(selected).stem
                    else rom?.name?.dropLast(4) ?: parent.single().also { require(it.isNotEmpty()) }
                if (!statesOnly && data.isNotEmpty()) require(parent.single() == base)
                val entries = linkedMapOf<String, ZipEntry>()
                val targets = sortedSetOf(String.CASE_INSENSITIVE_ORDER)
                var remaining = 4L shl 30
                for (entry in data.sortedBy { it.time }) {
                    val leaf = entry.name.substringAfterLast('/')
                    val file = when {
                        statesOnly -> stateName(base, leaf)
                        leaf == "portable.srm" && archive.getEntry("soda-platform.txt") != null -> "$base.sav"
                        else -> leaf
                    }
                    require(!file.endsWith(".part", true) && !file.endsWith(".sav.imported", true))
                    if (rom == null && !statesOnly) require(file == "$base.sav" || file.endsWith(".state", true))
                    if (!targets.add(file)) throw ReceiveFailure("ZIP 中有重复的即时存档槽位，未导入")
                    require(entry.size in 0..remaining)
                    remaining -= entry.size
                    entries[file] = entry
                }
                val folder = folderFor(base, !statesOnly)
                if (rom != null) stage(root, "$base.nds", archive.getInputStream(rom), 512L shl 20, rom)
                val newest = entries.keys.lastOrNull { it.endsWith(".state", true) }
                var stamp = 0L
                for ((file, entry) in entries) {
                    val expected = stage(folder.parent, file, archive.getInputStream(entry), entry.size, entry)
                    if (file.endsWith(".state", true)) {
                        val doc = pending.last().temp
                        val modified = folder.modified(doc)
                        if (file == newest && modified <= stamp && stamp > 0) {
                            kotlinx.coroutines.delay(1100)
                            archive.getInputStream(entry).use { src ->
                                requireNotNull(resolver.openOutputStream(doc, "wt")).use { src.copyTo(it) }
                            }
                            check(digest(doc).contentEquals(expected))
                        }
                        stamp = modified
                    }
                }
                if ("$base.sav" in entries && newest == null) marker(folder, base)
                "$base.nds"
            }
        }
        job.ensureActive()
        for (item in pending) {
            item.old?.let {
                val backup = if (item.isSave) "${item.name}.import-${UUID.randomUUID()}.bak" else "${UUID.randomUUID()}.bak"
                item.backup = requireNotNull(Docs.renameDocument(resolver, it, backup))
            }
            item.temp = requireNotNull(Docs.renameDocument(resolver, item.temp, item.name))
            check(displayName(item.temp) == item.name)
        }
        pending.filterNot { it.isSave }.forEach { it.backup?.let { backup -> runCatching { Docs.deleteDocument(resolver, backup) } } }
        return title
    } catch (e: Throwable) {
        var restored = true
        for (item in pending.asReversed()) {
            runCatching { Docs.deleteDocument(resolver, item.temp) }
            item.backup?.let {
                if (runCatching { Docs.renameDocument(resolver, it, item.name) }.getOrNull() == null) restored = false
            }
        }
        if (!restored) throw ReceiveFailure("无法恢复全部原文件，请保留目录中的 .bak 备份。")
        throw e
    } finally { tmp.delete() }
}
