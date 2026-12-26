package com.jdjy.rapidgba

import android.content.Context
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.OpenDocument
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import java.io.File
import java.util.UUID
import java.security.DigestInputStream
import java.security.MessageDigest

@Composable
internal fun rememberSavPicker(
    unavailable: () -> Unit,
    receive: (Cartridge, Uri) -> Unit
): (Cartridge) -> Unit {
    var target by rememberSaveable { mutableStateOf<Uri?>(null) }
    var name by rememberSaveable { mutableStateOf("") }
    val picker = rememberLauncherForActivityResult(OpenDocument()) { source ->
        val rom = target
        target = null
        if (rom != null && source != null) receive(Cartridge(rom, name, 0), source)
    }
    return { game ->
        target = game.uri
        name = game.name
        try {
            picker.launch(arrayOf("*/*"))
        } catch (_: android.content.ActivityNotFoundException) {
            target = null
            unavailable()
        }
    }
}

// Copy as an opaque document. Never infer a layout from the source name, size or contents.
// Spool first so the user can also select the current save or one of its backups.
internal fun importLibrarySav(context: Context, game: Cartridge, source: Uri, state: Boolean = false): String {
    val resolver = context.contentResolver
    val base = gameBase(game.name)
    val name = if (state) base + stateSuffix(documentName(context, source)) else "$base.sav"
    val spool = File.createTempFile("sav-", ".tmp", context.cacheDir)
    fun copy(from: Uri, to: Uri) {
        // Verify the transfer, never the game's file format.
        val written = MessageDigest.getInstance("SHA-256")
        DigestInputStream(requireNotNull(resolver.openInputStream(from)), written).use { input ->
            requireNotNull(resolver.openOutputStream(to, "wt")).use { input.copyTo(it) }
        }
        val read = MessageDigest.getInstance("SHA-256")
        DigestInputStream(requireNotNull(resolver.openInputStream(to)), read).use { input ->
            val buffer = ByteArray(65536)
            while (input.read(buffer) >= 0) Unit
        }
        check(read.digest().contentEquals(written.digest()))
    }
    try {
        requireNotNull(resolver.openInputStream(source)).use { input ->
            spool.outputStream().use { input.copyTo(it) }
        }
        val folder = GameFolder(resolver, game.uri, base)
        val previous = folder.find(name)
        val pending = if (state) null else folder.find("$base.pending.sav")
        fun preserve(uri: Uri): Uri {
            val backup = folder.create("application/octet-stream", if (state) "$name.import-${UUID.randomUUID()}.bak" else "$base.import-${UUID.randomUUID()}.sav.bak")
            try { copy(uri, backup) }
            catch (e: Exception) {
                runCatching { folder.remove(backup) }
                throw e
            }
            return backup
        }
        val backup = previous?.let(::preserve)
        if (pending != null) preserve(pending)
        val target = previous ?: folder.create("application/octet-stream", name)
        writeWithRollback({
            check(folder.find(name) == target)
            copy(Uri.fromFile(spool), target)
            if (!state) folder.writeState("$base.sav.imported", byteArrayOf(1))
            if (pending != null) folder.remove(pending)
        }) {
            if (backup == null) folder.remove(target) else copy(backup, target)
        }
        if (state) return "已导入即时存档 · $name"
        return if (backup != null || pending != null) "已导入 SAV 并备份原存档，启动游戏时自动转换"
        else "已导入 SAV，启动游戏时自动转换"
    } finally {
        spool.delete()
    }
}


internal fun documentName(context: Context, source: Uri): String {
    val column = android.provider.OpenableColumns.DISPLAY_NAME
    return runCatching {
        context.contentResolver.query(source, arrayOf(column), null, null, null)?.use {
            if (it.moveToFirst()) it.getString(0) else null
        }
    }.getOrNull() ?: source.lastPathSegment.orEmpty().substringAfterLast('/')
}

private val slotSuffix = Regex("""\.(slot-[1-9]|auto|current)\.state$""", RegexOption.IGNORE_CASE)
private fun stateSuffix(name: String): String =
    slotSuffix.find(name)?.value?.lowercase()?.takeUnless { it == ".current.state" } ?: ".slot-1.state"

internal suspend fun importLibraryFile(context: Context, tree: Uri, source: Uri,
    overwrite: suspend (String) -> Boolean, reset: suspend (String) -> Boolean): String {
    val name = documentName(context, source)
    val extension = name.substringAfterLast('.', "").lowercase()
    return when (extension) {
        "zip" -> importGameZip(context, tree, source, chooseReset = reset)
        "gba" -> {
            val bytes = requireNotNull(context.contentResolver.openInputStream(source)).limited(GBA_ROM_LIMIT)
            saveReceivedRom(context.contentResolver, tree, gameBase(name) + ".gba", bytes,
                MessageDigest.getInstance("SHA-256").digest(bytes), overwrite)
        }
        "sav", "state" -> {
            val base = if (extension == "state" && slotSuffix.containsMatchIn(name))
                name.replace(slotSuffix, "") else name.substringBeforeLast('.')
            importLibrarySav(context, Cartridge(tree, "$base.gba", 0), source, extension == "state")
        }
        else -> throw ReceiveFailure("请选择 GBA、SAV、STATE 或 ZIP 文件")
    }
}

internal fun GameFolder.finishSaveImport(base: String, includesStates: Boolean) {
    find("$base.pending.sav")?.let {
        writeState("$base.import-${UUID.randomUUID()}.sav.bak", read(it))
        remove(it)
    }
    if (includesStates) find("$base.sav.imported")?.let(::remove)
    else writeState("$base.sav.imported", byteArrayOf(1))
}
