package com.jdjy.rapidgba

import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract as Docs
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import java.util.UUID
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream
import kotlinx.coroutines.runBlocking
import org.junit.Test

class StateShareTest {
    @Suppress("DEPRECATION")
    private fun payload(chooser: Intent): Uri {
        val send = requireNotNull(chooser.getParcelableExtra<Intent>(Intent.EXTRA_INTENT))
        check(send.action == Intent.ACTION_SEND)
        check(send.flags and Intent.FLAG_GRANT_READ_URI_PERMISSION != 0)
        return requireNotNull(send.getParcelableExtra(Intent.EXTRA_STREAM))
    }

    @Test fun exportsCopyExistingFilesOnly() = runBlocking {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val resolver = ctx.contentResolver
        val tree = Docs.buildTreeDocumentUri(ctx.packageName + ".tv", "games")
        val base = "Raw-" + UUID.randomUUID()
        val folder = GameFolder(resolver, tree, base)
        val root = Docs.buildDocumentUriUsingTree(tree, "games")
        val rom = requireNotNull(Docs.createDocument(resolver, root, "application/octet-stream", "$base.GBA"))
        val game = Cartridge(rom, "$base.GBA", 1)
        val target = File.createTempFile("out-", ".sav", ctx.cacheDir)
        val sav = byteArrayOf(9, 7, 0)
        val stamp = "-20261224-210000-128"
        fun read(uri: Uri) = resolver.openInputStream(uri)!!.use { it.readBytes() }
        fun zipFiles(uri: Uri) = ZipInputStream(resolver.openInputStream(uri)!!).use { zip ->
            buildMap {
                while (true) {
                    val entry = zip.nextEntry ?: break
                    if (!entry.isDirectory) put(entry.name, zip.readBytes())
                }
            }
        }
        try {
            folder.write(rom, byteArrayOf(3))
            folder.writeState("Other.SAV", sav)
            folder.writeState("Other.slot-3.STATE", byteArrayOf())
            folder.writeState("Other.auto.state", byteArrayOf(6))
            folder.writeState("Other$stamp.png", byteArrayOf(7))
            folder.writeState("Other$stamp.mp4", byteArrayOf(8))
            folder.writeState("$base.pending.sav", byteArrayOf(99))
            val expected = mapOf("$base.gba" to byteArrayOf(3), "$base/$base.sav" to sav,
                "$base/$base.slot-3.state" to byteArrayOf(), "$base/$base.auto.state" to byteArrayOf(6),
                "$base/$base$stamp.png" to byteArrayOf(7), "$base/$base$stamp.mp4" to byteArrayOf(8))
            val files = zipFiles(payload(buildGameShare(ctx, folder, game.name, rom)))
            check(files.keys == expected.keys)
            expected.forEach { (name, bytes) -> check(files.getValue(name).contentEquals(bytes)) }
            val states = zipFiles(payload(shareLibrarySave(ctx, game, true)))
            check(states.keys == expected.keys.filter { it.endsWith(".state") }.toSet())
            val shared = payload(shareLibrarySave(ctx, game, false))
            check(documentName(ctx, shared) == "$base.sav" && read(shared).contentEquals(sav))
            exportBatteryFile(ctx, folder, Uri.fromFile(target))
            check(target.readBytes().contentEquals(sav))
            check(read(folder.find("Other.SAV")!!).contentEquals(sav))
            check(folder.find("$base.sav") == null && folder.find("$base.current.state") == null)
            check(read(folder.find("$base.pending.sav")!!).contentEquals(byteArrayOf(99)))
            val wire = outgoing(ctx, SendRequest(SendKind.BOTH, game))
            check(wire.name == "$base.gba" && wire.size == 1L)
            folder.writeState("$base.sav", byteArrayOf())
            exportBatteryFile(ctx, folder, Uri.fromFile(target))
            check(target.length() == 0L && folder.find("Other.SAV") != null)
        } finally {
            target.delete()
            children(resolver, tree, Docs.getDocumentId(folder.parent)).forEach { folder.remove(it.first.uri) }
            folder.remove(folder.parent)
            folder.remove(rom)
        }
    }

    @Test fun shareAndRename() = runBlocking {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val resolver = ctx.contentResolver
        val tree = Docs.buildTreeDocumentUri(ctx.packageName + ".tv", "games")
        val a = "A-" + UUID.randomUUID()
        val b = "B-" + UUID.randomUUID()
        val src = GameFolder(resolver, tree, b)
        val dst = GameFolder(resolver, tree, a)
        val source = Cartridge(tree, "$b.gba", 0)
        val target = Cartridge(tree, "$a.gba", 0)
        val raw = byteArrayOf(42, 0, 63)
        val previous = byteArrayOf(7)
        val suffixes = (1..5).map { ".slot-$it.state" } + listOf(".auto.state", ".current.state",
            "-20261224-120000-333.start.state", "-20261224-120001-777.current.state")
        val states = suffixes.mapIndexed { i, suffix -> suffix to byteArrayOf(i.toByte(), 0) }.toMap()
        val tmp = File.createTempFile("mixed-", ".zip", ctx.cacheDir)
        suspend fun load(vararg paths: String) {
            ZipOutputStream(tmp.outputStream()).use { zip ->
                for (path in paths) {
                    zip.putNextEntry(ZipEntry(path))
                    zip.write(raw)
                    zip.closeEntry()
                }
            }
            importLibraryStates(ctx, target, Uri.fromFile(tmp))
        }
        fun stored(name: String) = dst.read(requireNotNull(dst.find(name)))
        try {
            for (statesOnly in listOf(true, false)) check(runCatching {
                shareLibrarySave(ctx, source, statesOnly)
            }.exceptionOrNull() is ReceiveFailure)
            src.writeState("$b.sav", raw)
            src.writeState("$b.slot-2.state.bak", previous)
            src.writeState("$b.png", previous)
            val sav = payload(shareLibrarySave(ctx, source, false))
            check(sav == src.find("$b.sav") && src.read(sav).contentEquals(raw))
            for ((suffix, bytes) in states) src.writeState(b + suffix, bytes)
            dst.writeState("$a.sav", previous)
            dst.writeState("$a.slot-2.state", previous)
            check(runCatching { importLibraryStates(ctx, target, sav) }.isFailure)
            check(dst.find("$a.slot-1.state") == null)
            importLibraryStates(ctx, target, requireNotNull(src.find("$b.slot-4.state")))
            check(stored("$a.slot-4.state").contentEquals(states.getValue(".slot-4.state")))
            val shared = payload(shareLibrarySave(ctx, source, true))
            check(documentName(ctx, shared) == "$b.states.zip")
            val paths = mutableSetOf<String>()
            ZipInputStream(resolver.openInputStream(shared)!!).use { zip ->
                while (true) {
                    val entry = zip.nextEntry ?: break
                    check(paths.add(entry.name))
                    check(zip.readBytes().contentEquals(states.getValue(entry.name.removePrefix("$b/$b"))))
                }
            }
            check(paths == states.keys.map { "$b/$b$it" }.toSet())
            importLibraryStates(ctx, target, shared)
            for ((suffix, data) in states) check(stored(a + suffix).contentEquals(data))
            check(children(resolver, tree, Docs.getDocumentId(dst.parent)).any {
                it.first.name.startsWith("$a.slot-2.state.import-") && dst.read(it.first.uri).contentEquals(previous)
            })
            load("B.gba", "B/B.sav", "B/B.png", "B/B.slot-3.STATE", "B/B.slot-6.state.bak")
            check(stored("$a.slot-3.state").contentEquals(raw))
            check(stored("$a.sav").contentEquals(previous))
            check(dst.find("$a.png") == null && dst.find("B.sav") == null)
            check(children(resolver, tree, "games").none { it.first.name == "$a.gba" })
            for (bad in listOf(arrayOf("B.sav"), arrayOf("B.slot-2.state", "C.slot-2.state"),
                arrayOf("B/B.slot-2.state", "C/C.slot-1.state"), arrayOf("B/../B.slot-2.state"))) {
                check(runCatching { load(*bad) }.isFailure)
                check(stored("$a.slot-2.state").contentEquals(states.getValue(".slot-2.state")))
            }
            load("B.state")
            check(stored("$a.slot-1.state").contentEquals(raw))
        } finally {
            tmp.delete()
            for (folder in listOf(src, dst)) {
                children(resolver, tree, Docs.getDocumentId(folder.parent)).forEach { folder.remove(it.first.uri) }
                folder.remove(folder.parent)
            }
        }
    }
}
