package com.jdjy.rapidgba

import android.net.Uri
import android.provider.DocumentsContract as Docs
import androidx.test.platform.app.InstrumentationRegistry
import java.util.UUID
import org.junit.Test

class LibrarySavTest {
    @Test fun partialWriteRollsBack() {
        val old = ByteArray(32768) { 22 }
        var file = old.copyOf()
        val failure = runCatching {
            writeWithRollback({
                file = ByteArray(51)
                throw java.io.IOException("short provider write")
            }) { file = old.clone() }
        }.exceptionOrNull()
        check(failure is java.io.IOException && old.contentEquals(file))
    }

    @Test fun importThenStart() {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val resolver = ctx.contentResolver
        val tree = Docs.buildTreeDocumentUri(ctx.packageName + ".tv", "games")
        val root = Docs.buildDocumentUriUsingTree(tree, "games")
        val base = "Import-" + UUID.randomUUID()
        val name = "$base.gba"
        val rom = ctx.cacheDir.resolve("game.gba").readBytes()
        val uri = requireNotNull(Docs.createDocument(resolver, root, "application/octet-stream", name))
        val game = Cartridge(uri, name, rom.size.toLong())
        try {
            resolver.openOutputStream(uri)!!.use { it.write(rom) }
            val folder = GameFolder(resolver, uri, base)
            val storage = BatterySave(folder, "$base.sav", rom)
            val original = ctx.cacheDir.resolve("good").readBytes()
            folder.writeState("$base.sav", original)
            folder.writeState("$base.auto.state", byteArrayOf(1))
            val source = ctx.cacheDir.resolve("名字不匹配.dat")
            val bytes = ByteArray(210000) { it.toByte() }
            source.writeBytes(bytes)
            importLibrarySav(ctx, game, Uri.fromFile(source))
            val target = requireNotNull(folder.find("$base.sav"))
            check(folder.read(target, bytes.size).contentEquals(bytes))
            check(runCatching { storage.load() }.isFailure)
            check(InstantSlots(folder, base).recent(true, storage.importedAt()).none())
            check(folder.find("$base.auto.state") != null)
            check(children(resolver, tree, Docs.getDocumentId(folder.parent)).any {
                it.first.name.endsWith(".sav.bak") && folder.read(it.first.uri).contentEquals(original)
            })
            val old = ctx.cacheDir.resolve("333")
            importLibrarySav(ctx, game, Uri.fromFile(old))
            val raw = storage.load()
            check(raw.size == 32768 && old.readBytes().contentEquals(raw))
            val upgraded = MineralDiary.prepare(rom, raw)
            CartridgeSaves(rom).verify(upgraded)
            storage.save(upgraded)
            check(storage.load().contentEquals(upgraded))
            check(children(resolver, tree, Docs.getDocumentId(folder.parent)).any {
                it.first.name.startsWith("$base.sram-") && folder.read(it.first.uri).contentEquals(raw)
            })
            check(runCatching { storage.save(ctx.cacheDir.resolve("bad").readBytes()) }.isFailure)
            check(folder.read(target).contentEquals(upgraded))
            importLibrarySav(ctx, game, Uri.fromFile(old))
            check(runCatching { storage.save(upgraded) }.isFailure)
            check(folder.read(target).contentEquals(raw))
            repeat(2) {
                importLibrarySav(ctx, game, Uri.fromFile(old))
                val sourceData = storage.load()
                check(sourceData.contentEquals(raw))
                storage.save(storage.profile.prepare(sourceData))
                check(storage.load().contentEquals(upgraded))
            }
            source.delete()
        } finally {
            for ((entry, dir) in children(resolver, tree, "games").filter { it.first.name in setOf(base, name) }) {
                if (dir) children(resolver, tree, Docs.getDocumentId(entry.uri)).forEach {
                    Docs.deleteDocument(resolver, it.first.uri)
                }
                Docs.deleteDocument(resolver, entry.uri)
            }
        }
    }
}
