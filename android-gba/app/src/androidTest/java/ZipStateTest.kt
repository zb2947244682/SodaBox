package com.jdjy.rapidgba

import android.net.Uri
import android.provider.DocumentsContract as Docs
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import java.util.UUID
import java.util.zip.*
import kotlinx.coroutines.runBlocking
import org.junit.Test

class ZipStateTest {
    @Test fun rawFilesAndArchive() = runBlocking {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val resolver = ctx.contentResolver
        val tree = Docs.buildTreeDocumentUri(ctx.packageName + ".tv", "games")
        val base = "A.${UUID.randomUUID()}"
        val root = File(ctx.cacheDir, base).apply { mkdir() }
        fun source(name: String, data: ByteArray) = Uri.fromFile(File(root, name).apply { writeBytes(data) })
        suspend fun receive(name: String, data: ByteArray) =
            importLibraryFile(ctx, tree, source(name, data), { true }, { false })
        val folder = GameFolder(resolver, tree, base)
        fun read(name: String) = folder.read(requireNotNull(folder.find(name)), 6 shl 20)
        fun files() = children(resolver, tree, Docs.getDocumentId(folder.parent)).map { it.first }
        val rom = ByteArray(1024) { 9 }
        val old = ByteArray(32768) { 4 }
        val raw = byteArrayOf(0, 3, 1)
        try {
            receive("$base.sav", old)
            receive("$base.state", raw)
            check(children(resolver, tree, "games").none { it.first.name == "$base.gba" })
            check(read("$base.slot-1.state").contentEquals(raw))
            check(read("$base.sav").contentEquals(old))
            receive("$base.gba", rom)
            val game = children(resolver, tree, "games").single { it.first.name == "$base.gba" }.first
            check(read("$base.sav").contentEquals(old))
            importLibrarySav(ctx, game, source("B.sav", raw))
            importLibrarySav(ctx, game, source("B.slot-5.state", old), state = true)
            check(read("$base.sav").contentEquals(raw))
            check(read("$base.slot-5.state").contentEquals(old))
            check(files().none { it.name.startsWith("B.") })
            check(read(files().single { it.name.endsWith(".sav.bak") }.name).contentEquals(old))
            folder.writeState("$base.auto.state", raw)
            folder.writeState("$base-shot.png", raw)
            folder.writeState("$base-1.mp4", ByteArray(5 shl 20) { it.toByte() })
            folder.writeState("$base-2.mp4", raw)
            folder.writeState("notes.txt", raw)
            val expected = files().filterNot { it.name.endsWith(".imported") }
                .associate { "$base/${it.name}" to read(it.name) } + ("$base.gba" to rom)
            exportLibraryZip(ctx, game)
            val archive = files().single { it.name.endsWith(".zip") }
            val copy = read(archive.name)
            val seen = mutableSetOf<String>()
            ZipInputStream(copy.inputStream()).use { zip ->
                while (true) {
                    val entry = zip.nextEntry ?: break
                    if (entry.name == "$base/") continue
                    check(seen.add(entry.name) && expected.getValue(entry.name).contentEquals(zip.readBytes()))
                }
            }
            check(seen == expected.keys)
            files().forEach { folder.remove(it.uri) }
            receive("any.zip", copy)
            folder.writeState("$base.sav", byteArrayOf(99))
            receive("any.zip", copy)
            check(files().any { it.name.endsWith(".sav.bak") && read(it.name).contentEquals(byteArrayOf(99)) })
            for ((path, data) in expected) if ('/' in path)
                check(read(path.substringAfter('/')).contentEquals(data))
            val bad = File(root, "bad.zip")
            ZipOutputStream(bad.outputStream()).use {
                it.putNextEntry(ZipEntry("$base.gba"))
                it.write(raw)
                it.putNextEntry(ZipEntry("$base/../outside"))
            }
            check(runCatching { importGameZip(ctx, tree, Uri.fromFile(bad)) }.isFailure)
            check(resolver.openInputStream(game.uri)!!.use { it.readBytes() }.contentEquals(rom))
        } finally {
            files().forEach { folder.remove(it.uri) }
            children(resolver, tree, "games").filter { it.first.name in setOf(base, "$base.gba") }
                .forEach { Docs.deleteDocument(resolver, it.first.uri) }
            root.deleteRecursively()
        }
    }
}
