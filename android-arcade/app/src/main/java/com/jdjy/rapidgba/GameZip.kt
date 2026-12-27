package com.jdjy.rapidgba

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract as Docs
import java.io.File
import java.util.UUID
import java.util.zip.CRC32
import java.util.zip.ZipEntry
import java.util.zip.ZipFile
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.coroutines.ensureActive

private class ZipReplacement(
    val name: String, val parent: Uri, val old: Uri?, var uri: Uri, val backupName: String,
    var backup: Uri? = null, val keepBackup: Boolean = false,
)

internal fun packageFile(base: String, name: String): Boolean =
    !name.endsWith(".zip", true) && !name.endsWith(".part", true) &&
        !name.equals("$base.pending.sav", true) && !name.equals("$base.sav.imported", true)

internal suspend fun <T> withLibraryZip(context: Context, source: Uri,
    read: suspend (ZipFile) -> T,
): T = withContext(Dispatchers.IO) {
    val resolver = context.contentResolver
    // A SAF grant permits reading the stream, not reopening its path via /proc/self/fd.
    val cache = File.createTempFile("import-", ".zip", context.cacheDir)
    try {
        requireNotNull(resolver.openInputStream(source)).use { input ->
            cache.outputStream().use { output ->
                val buffer = ByteArray(65536)
                var size = 0L
                while (true) {
                    kotlinx.coroutines.currentCoroutineContext().ensureActive()
                    val n = input.read(buffer)
                    if (n < 0) break
                    size += n
                    require(size <= 4L shl 30)
                    output.write(buffer, 0, n)
                }
            }
        }
        ZipFile(cache).use { zip ->
            require(zip.size() in 1..8192)
            read(zip)
        }
    } finally {
        cache.delete()
    }
}

internal suspend fun importGameZip(context: Context, tree: Uri, source: Uri,
    chooseReset: suspend (String) -> Boolean = { false },
): String = withLibraryZip(context, source) { zip ->
    val files = zip.entries().asSequence().toList()
    val rom = files.single { '/' !in it.name && it.name.endsWith(".gba", true) }
    val base = gameBase(rom.name)
    val prefix = "$base/"
    require(fitsRomStorage(rom.size))
    val entries = linkedMapOf<String, ZipEntry>()
    val seen = sortedSetOf(String.CASE_INSENSITIVE_ORDER)
    var remaining = 4L shl 30
    for (entry in files) {
        require(seen.add(entry.name))
        if (entry === rom || entry.name == prefix) continue
        require(entry.name.startsWith(prefix))
        val name = entry.name.removePrefix(prefix)
        require(name.isNotBlank() && name.last() !in ". " &&
            name.none { it in "/\\:" || it.isISOControl() } && packageFile(base, name))
        require(entry.size in 0..remaining)
        remaining -= entry.size
        entries[name] = entry
    }
    installPackage(context, tree, zip, base, entries, rom, chooseReset(rom.name))
    rom.name
}

// A state-only package has no ROM and never replaces the destination directory.
internal suspend fun installPackage(context: Context, tree: Uri, zip: ZipFile, base: String,
    entries: Map<String, ZipEntry>, rom: ZipEntry? = null, reset: Boolean = false,
) {
    require(!reset || rom != null)
    val resolver = context.contentResolver
    val root = Docs.getTreeDocumentId(tree)
    val parent = Docs.buildDocumentUriUsingTree(tree, root)
    val previous = if (reset) {
        val matches = children(resolver, tree, root).filter { it.first.name.equals(base, true) }
        if (matches.isEmpty()) null else matches.single().let { (item, dir) ->
            require(dir && item.name == base)
            item.uri
        }
    } else null
    // Stage a clean directory alongside the old one. Commit it last, after the ROM.
    val folder = GameFolder(resolver, parent, if (reset) UUID.randomUUID().toString() else base)
    val directory = folder.parent
    val swap = if (reset) ZipReplacement(base, parent, previous, directory, "${UUID.randomUUID()}.bak") else null
    val names = entries.keys.sortedBy { entries.getValue(it).time } + listOfNotNull(rom?.name)
    val pending = mutableListOf<ZipReplacement>()
    val slotNames = (1..com.jdjy.feedback.SLOT_COUNT).map { "$base.slot-$it.state" } + "$base.auto.state"
    val slots = names.filter { it in slotNames }
    var lastSlotTime = 0L
    try {
        // Write and verify every file before moving any existing document.
        for ((index, name) in names.withIndex()) {
            val isRom = rom != null && index == names.lastIndex
            val target = if (isRom) parent else directory
            val matches = children(resolver, tree, Docs.getDocumentId(target))
                .filter { it.first.name.equals(name, true) }
            val old = if (matches.isEmpty()) null else matches.single().let { (file, folder) ->
                require(!folder && file.name == name)
                file.uri
            }
            val id = UUID.randomUUID().toString()
            val temp = requireNotNull(Docs.createDocument(resolver, target, "application/octet-stream", "$id.part"))
            // A successful merge must still leave the previous save recoverable.
            val backupName = when {
                name == "$base.sav" -> "$base.import-$id.sav.bak"
                name.endsWith(".state", true) -> "$name.import-$id.bak"
                else -> "$id.bak"
            }
            pending.add(ZipReplacement(name, target, old, temp, backupName,
                keepBackup = old != null && (name.endsWith(".state", true) || name == "$base.sav")))
            val entry = if (isRom) requireNotNull(rom) else entries.getValue(name)
            val worker = kotlinx.coroutines.currentCoroutineContext()
            fun transfer(input: java.io.InputStream, output: java.io.OutputStream? = null) {
                val crc = CRC32()
                val buffer = ByteArray(65536)
                var length = 0L
                input.use {
                    while (true) {
                        worker.ensureActive()
                        val n = input.read(buffer)
                        if (n < 0) break
                        length += n
                        check(length <= entry.size)
                        crc.update(buffer, 0, n)
                        output?.write(buffer, 0, n)
                    }
                }
                check(length == entry.size && crc.value == entry.crc)
            }
            fun stage() = requireNotNull(resolver.openOutputStream(temp, "wt")).use {
                transfer(zip.getInputStream(entry), it)
            }
            stage()
            if (name in slots || name == "$base.sav") {
                val modified = folder.modified(temp)
                if (name == slots.lastOrNull() && modified > 0L && modified <= lastSlotTime) {
                    kotlinx.coroutines.delay(1100)
                    stage()
                }
                lastSlotTime = modified
            }
            transfer(requireNotNull(resolver.openInputStream(temp)))
        }
        kotlinx.coroutines.currentCoroutineContext().ensureActive()
        if (swap != null) pending.add(swap)
        for (file in pending) {
            file.old?.let { file.backup = requireNotNull(Docs.renameDocument(resolver, it, file.backupName)) }
            file.uri = requireNotNull(Docs.renameDocument(resolver, file.uri, file.name))
            check(children(resolver, tree, Docs.getDocumentId(file.parent)).any {
                it.first.name == file.name && it.first.uri == file.uri
            })
        }
        if (!reset && "$base.sav" in entries) folder.finishSaveImport(base, slots.isNotEmpty())
    } catch (failure: Throwable) {
        if (swap != null && swap !in pending) pending.add(swap)
        var restored = true
        for (file in pending.asReversed()) {
            runCatching { Docs.deleteDocument(resolver, file.uri) }
            file.backup?.let {
                if (runCatching { Docs.renameDocument(resolver, it, file.name) }.getOrNull() == null)
                    restored = false
            }
        }
        if (!restored) throw ReceiveFailure("无法恢复全部原文件，请保留目录中的 .bak 备份。")
        throw failure
    }
    var cleaned = true
    for (file in pending.filterNot { it.keepBackup }) file.backup?.let {
        if (!runCatching { Docs.deleteDocument(resolver, it) }.getOrDefault(false)) cleaned = false
    }
    if (!cleaned) throw ReceiveFailure("已导入，但旧文件未完全删除，请检查目录中的 .bak 备份。")
}
