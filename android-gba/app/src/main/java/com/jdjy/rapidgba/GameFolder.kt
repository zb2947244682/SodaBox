package com.jdjy.rapidgba

import com.jdjy.feedback.AUTO_SLOT
import android.content.ContentResolver
import android.net.Uri
import android.provider.DocumentsContract as Docs
import android.provider.DocumentsContract.Document
import java.io.File

internal fun gameBase(name: String): String {
    require(name.endsWith(".gba", true))
    val base = name.dropLast(4)
    require(base.isNotBlank() && base != "." && base != ".." &&
        base.none { it == '/' || it == '\\' || it.isISOControl() })
    return base
}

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

private fun dataDirectory(resolver: ContentResolver, rom: Uri, base: String, create: Boolean): Uri? {
    val root = Docs.getTreeDocumentId(rom)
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

internal enum class DeleteTarget(val title: String, val detail: String) {
    SAVES("清除存档", "将清除游戏内存档、全部即时存档及存档备份。保留 ROM、录像、截图和 ZIP。"),
    SHOTS("清除截图", "只删除本游戏带时间戳的截图，保留封面、存档、录像和 ZIP。"),
    MOVIES("清除录像", "将清除本游戏的全部 MP4 录像和录制起点文件。保留 ROM、游戏存档、截图和 ZIP。"),
    ROM("只删除 ROM", "保留存档和录像，重新放回同名游戏后可继续使用。"),
    ALL("全部删除", "将删除 ROM、存档、录像、截图和 ZIP。");

    val removesRom get() = this == ROM || this == ALL
}

private val saves = Regex("""\.(?:sav(?:\.before-pc)?|sav\.imported|import-[0-9a-f-]{36}\.sav\.bak|(?:sram|flash)-[0-9a-f]{16}\.sav\.bak|(?:slot-[1-9]|auto|current)\.state\.import-[0-9a-f-]{36}\.bak|slot-(?:-1|[1-9])-[0-9a-f]{16}\.state\.bak|pending\.sav|before-import\.sav|before-link\.sav|slot-[1-9]\.state(?:\.before-pc)?|current\.state|auto\.state)""")
private val extras = Regex("""(?:\.png|-\d{8}-\d{6}-\d{3}(?: \(\d+\))?\.(?:png|zip))""")

private fun DeleteTarget.matchesData(base: String, name: String): Boolean {
    if (!name.startsWith(base)) return false
    val suffix = name.removePrefix(base)
    val movie = if (suffix.endsWith(".start.state"))
        name.removeSuffix(".start.state") + ".mp4" else name
    val recording = moviePattern.matchEntire(movie)?.groupValues?.get(1) == base
    return when (this) {
        DeleteTarget.SAVES -> saves.matches(suffix)
        DeleteTarget.SHOTS -> suffix.startsWith("-") && suffix.endsWith(".png") && extras.matches(suffix)
        DeleteTarget.MOVIES -> recording
        DeleteTarget.ALL -> saves.matches(suffix) || recording || extras.matches(suffix)
        DeleteTarget.ROM -> false
    }
}

internal data class LibraryCleanup(val target: DeleteTarget, val files: Set<Cartridge>)

internal fun planCleanup(resolver: ContentResolver, tree: Uri, target: DeleteTarget): LibraryCleanup {
    require(target != DeleteTarget.ALL)
    val files = mutableSetOf<Cartridge>()
    for ((item, directory) in children(resolver, tree, Docs.getTreeDocumentId(tree))) {
        if (target == DeleteTarget.ROM) {
            if (!directory && item.name.endsWith(".gba", true)) files.add(item)
        } else if (directory && item.name.isNotBlank()) {
            // Data may remain after deleting only the ROM. Never recurse into subfolders.
            for ((file, nested) in children(resolver, tree, Docs.getDocumentId(item.uri))) {
                if (!nested && target.matchesData(item.name, file.name)) files.add(file)
            }
        }
    }
    return LibraryCleanup(target, files)
}

internal fun applyCleanup(resolver: ContentResolver, tree: Uri, plan: LibraryCleanup) {
    if (plan != planCleanup(resolver, tree, plan.target))
        throw ReceiveFailure("游戏目录已变化，请重新确认清除范围。")
    for (file in plan.files) check(Docs.deleteDocument(resolver, file.uri))
}

internal fun deleteCartridge(resolver: ContentResolver, game: Cartridge, target: DeleteTarget): Int {
    val root = Docs.getTreeDocumentId(game.uri)
    val siblings = children(resolver, game.uri, root)
    check(siblings.any { !it.second && it.first.uri == game.uri && it.first.name == game.name })
    var removed = 0
    if (target != DeleteTarget.ROM) {
        val base = gameBase(game.name)
        check(siblings.count { !it.second && it.first.name.equals(game.name, true) } == 1)
        val folder = dataDirectory(resolver, game.uri, base, false)
        if (folder != null) {
            val id = Docs.getDocumentId(folder)
            for ((item, directory) in children(resolver, game.uri, id)) {
                if (!directory && target.matchesData(base, item.name)) {
                    check(Docs.deleteDocument(resolver, item.uri))
                    removed++
                }
            }
            if (target == DeleteTarget.ALL && children(resolver, game.uri, id).isEmpty())
                check(Docs.deleteDocument(resolver, folder))
        }
    }
    if (target.removesRom) check(Docs.deleteDocument(resolver, game.uri))
    return removed
}

internal fun batteryType(bytes: Long, tags: () -> Int): String = when (bytes) {
    512L -> "EEPROM · 512 B"
    8192L -> "EEPROM · 8 KiB"
    32768L -> "SRAM · 32 KiB"
    65536L -> when (tags()) {
        2 -> "Flash · 64 KiB"
        4 -> "SRAM · 64 KiB"
        else -> "SRAM / Flash · 64 KiB"
    }
    524288L -> "512 KiB"
    131072L -> "Flash · 128 KiB"
    131088L -> "Flash · 128 KiB + RTC"
    else -> "类型未确定"
}

// Read metadata only. Opening the dialog must never create a folder or recover a pending write.
internal fun currentBatteryType(resolver: ContentResolver, game: Cartridge): String {
    val base = gameBase(game.name)
    val dir = dataDirectory(resolver, game.uri, base, false) ?: return "暂无游戏内存档"
    val files = children(resolver, game.uri, Docs.getDocumentId(dir))
    val save = files.firstOrNull { !it.second && it.first.name == "$base.sav" }
        ?: files.firstOrNull { !it.second && it.first.name.equals("$base.sav", true) }
        ?: return "暂无游戏内存档"
    return batteryType(save.first.bytes) {
        runCatching { Engine.mediaTags(requireNotNull(resolver.openInputStream(game.uri)).limited(GBA_ROM_LIMIT)) }
            .getOrDefault(0)
    }
}

internal class GameFolder(private val resolver: ContentResolver, private val rom: Uri, private val base: String) {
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

    fun exportFiles(): List<Cartridge> = exportNames(base, children(resolver, rom, parentId)
        .filter { (file, dir) -> !dir && packageFile(base, file.name) }.map { it.first })

    fun exportSav(): Cartridge = exportFiles().firstOrNull { it.name == "$base.sav" }
        ?: throw ReceiveFailure("还没有可分享的 SAV 存档")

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
        val previous = existing?.let { read(it, MAX_STATE_BYTES) }
        val target = existing ?: create("application/octet-stream", name)
        writeWithRollback({ write(target, bytes) }) {
            if (previous == null) remove(target) else write(target, previous)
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
        val previous = if (ctx.getSharedPreferences("library", 0).getBoolean("oneVideo", true))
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

internal class BatterySave(private val folder: GameFolder, private val name: String, rom: ByteArray) {
    val profile = CartridgeSaves(rom)
    private var backedUp = false
    private val pendingName = name.removeSuffix(".sav") + ".pending.sav"

    private val expandedFlash = rom.size == GBA_ROM_LIMIT && Engine.mediaTags(rom) == 1
    private var padded = false
    private var loaded: ByteArray? = null

    private fun readDisk(uri: Uri): ByteArray {
        val bytes=folder.read(uri, if(expandedFlash) 524288 else 131088)
        if(bytes.size!=524288) return bytes
        require(expandedFlash && (131072 until bytes.size).all { bytes[it]==(-1).toByte() }) {
            "存档包含无法识别的扩展数据，未改写存档"
        }
        padded=true
        return bytes.copyOf(131072)
    }

    private fun onDisk(bytes:ByteArray):ByteArray {
        if(!padded) return bytes
        require(bytes.size==131072 || bytes.size==131088)
        return ByteArray(524288){ -1 }.also { bytes.copyInto(it,endIndex=131072) }
    }

    fun load(): ByteArray = readBattery().also { loaded = it }

    // A raw library import must be offered to the cartridge before resuming any older state.
    fun importedAt(): Long? = folder.find("$name.imported")?.let(folder::modified)

    private fun readBattery(): ByteArray {
        val pending = folder.find(pendingName)
        val target = folder.find(name)
        val current = target?.let { readDisk(it) }
        if (pending != null) {
            val recovery = readDisk(pending)
            if (current == null || current.size !in saveSizes) {
                require(recovery.size in saveSizes)
                profile.prepare(recovery)
                if (current != null && profile.protectedLayout)
                    SaveBackup.backup(folder, name.removeSuffix(".sav"), current)
                folder.writeState(name, onDisk(recovery))
                folder.remove(pending)
                return recovery
            }
            profile.prepare(current)
            if (profile.protectedLayout && !current.contentEquals(recovery))
                SaveBackup.backup(folder, name.removeSuffix(".sav"), recovery)
            folder.remove(pending)
        }
        if (current == null) return byteArrayOf()
        require(current.size in saveSizes) { "不支持的游戏内存档大小" }
        return current
    }

    fun save(data: ByteArray) {
        require(data.size in saveSizes)
        if (profile.protectedLayout || padded) {
            if (!profile.complete(data)) throw SaveFailure()
            // A receiver or a second session may have replaced the save since this core opened.
            val previous = loaded ?: throw SaveFailure()
            val current = folder.find(name)?.let { readDisk(it) }
            if (current == null && previous.isNotEmpty() ||
                current != null && !current.contentEquals(previous)) throw SaveFailure()
            if (!backedUp && previous.isNotEmpty()) {
                SaveBackup.backup(folder, name.removeSuffix(".sav"), onDisk(previous))
                backedUp = true
            }
        }
        val disk=onDisk(data)
        folder.writeState(pendingName, disk)
        folder.writeState(name, disk)
        loaded = if(padded) data.copyOf(131072) else data
        folder.find(pendingName)?.let { folder.remove(it) }
    }
}

internal val saveSizes = setOf(512, 8192, 32768, 65536, 131072, 131088)

private const val MAX_STATE_BYTES = 4194304

internal class InstantSlots(private val folder: GameFolder, base: String) {
    private val names = mapOf(AUTO_SLOT to "$base.auto.state") + (1..com.jdjy.feedback.SLOT_COUNT).associateWith { "$base.slot-$it.state" }

    fun scan(): Set<Int> {
        val existing = folder.findAll(names.values.toSet())
        return names.filterValues { it in existing }.keys
    }

    fun recent(): Sequence<Pair<Int, ByteArray>> = recent(includeAuto = false)

    fun recent(includeAuto: Boolean, after: Long? = null): Sequence<Pair<Int, ByteArray>> {
        val candidates = if (includeAuto) names else names - AUTO_SLOT
        val files = folder.findAll(candidates.values.toSet())
        val order = candidates.mapNotNull { (number, name) ->
            files[name]?.let { Triple(number, it, folder.modified(it)) }
        }.filter { after == null || it.third > after }.sortedByDescending { it.third }
        return order.asSequence().mapNotNull { (number, uri) ->
            runCatching { number to folder.read(uri, MAX_STATE_BYTES) }.getOrNull()
        }
    }

    fun save(number: Int, data: ByteArray) = folder.writeState(names.getValue(number), data)

    fun read(number: Int): ByteArray? =
        folder.find(names.getValue(number))?.let { folder.read(it, MAX_STATE_BYTES) }
}

// The caller owns the returned core. A failed native restore may partially mutate it.
internal data class GameStart(val handle: Long, val slot: Int = 0, val snapshot: ByteArray? = null)

internal fun openGame(rom: ByteArray, battery: ByteArray, candidates: Sequence<Pair<Int, ByteArray>>): GameStart {
    fun fresh() = Engine.open(rom, battery).also { check(it != 0L) { "无法载入本机游戏" } }
    var handle = fresh()
    try {
        var expected = 0
        for ((number, data) in candidates) {
            if (expected == 0) expected = requireNotNull(Engine.dump(handle, true)).size
            if (data.size != expected) continue
            if (Engine.restore(handle, data)) return GameStart(handle, number, data)
            val replacement = fresh()
            Engine.close(handle)
            handle = replacement
        }
        return GameStart(handle)
    } catch (failure: Throwable) {
        Engine.close(handle)
        throw failure
    }
}
