package com.jdjy.rapidgba

import java.security.MessageDigest

internal open class SaveFailure(message: String = "存档与当前游戏不兼容，未改写存档") : IllegalArgumentException(message)

internal enum class SaveHardware { AUTO, SRAM, FLASH_1M }

// The core handles normal cartridge media. An adapter may interpret a known game's
// file layout, but it never chooses paths, replaces documents, or mutates a state.
internal interface SaveAdapter {
    fun matches(rom: ByteArray): Boolean
    fun hardware(rom: ByteArray): SaveHardware
    fun protectsWrites(rom: ByteArray): Boolean
    fun prepare(rom: ByteArray, data: ByteArray): ByteArray
    fun validateMigration(source: ByteArray, target: ByteArray)
    fun complete(rom: ByteArray, data: ByteArray): Boolean
    fun emptyChip(rom: ByteArray, data: ByteArray): Boolean
    fun recoverState(handle: Long, state: ByteArray): ByteArray? = null
}

private val adapters = listOf<SaveAdapter>(MineralDiary)

// One binding per loaded ROM, never cached by file name, game code or previous save size.
internal class CartridgeSaves(private val rom: ByteArray) {
    private val adapter = adapters.firstOrNull { it.matches(rom) }
    val hardware = adapter?.hardware(rom) ?: SaveHardware.AUTO
    val protectedLayout = adapter?.protectsWrites(rom) == true

    fun prepare(source: ByteArray): ByteArray {
        val format = adapter ?: return source
        val result = format.prepare(rom, source)
        if (result !== source) {
            format.validateMigration(source, result)
            if (!complete(result)) throw SaveFailure()
        }
        return result
    }

    fun complete(data: ByteArray) = !protectedLayout || adapter!!.complete(rom, data)
    fun empty(data: ByteArray) = protectedLayout && adapter!!.emptyChip(rom, data)
    fun recoverState(handle: Long, state: ByteArray) =
        if (protectedLayout) adapter!!.recoverState(handle, state) else null

    fun verify(image: ByteArray) {
        val probe = Engine.open(rom, image)
        if (probe == 0L) throw SaveFailure()
        try {
            if (!image.contentEquals(Engine.dump(probe, false))) throw SaveFailure()
        } finally { Engine.close(probe) }
    }
}

// SAF has no common atomic replace operation. A verified pending image survives a process
// interruption. For a reported failure restore the old document and propagate both errors.
internal inline fun writeWithRollback(write: () -> Unit, rollback: () -> Unit) {
    try {
        write()
    } catch (failure: Exception) {
        try { rollback() } catch (restore: Exception) { failure.addSuppressed(restore) }
        throw failure
    }
}

internal object SaveBackup {
    fun backup(folder: GameFolder, base: String, original: ByteArray) =
        backup(base, original, { name -> folder.find(name)?.let { folder.read(it, original.size) } }) { name, bytes ->
            val target = folder.create("application/octet-stream", name)
            try {
                folder.write(target, bytes)
            } catch (failure: Exception) {
                runCatching { folder.remove(target) }
                throw failure
            }
        }

    internal fun backup(base: String, original: ByteArray, read: (String) -> ByteArray?,
                        write: (String, ByteArray) -> Unit) {
        val id = MessageDigest.getInstance("SHA-256").digest(original).take(8).joinToString("") { "%02x".format(it) }
        val name = when {
            original.size == 524288 -> "$base.padded-$id.sav.bak"
            original.size > 131088 -> "$base-$id.state.bak"
            original.size == 131072 -> "$base.flash-$id.sav.bak"
            else -> "$base.sram-$id.sav.bak"
        }
        if (read(name) == null) write(name, original)
        check(original.contentEquals(read(name)))
    }
}
