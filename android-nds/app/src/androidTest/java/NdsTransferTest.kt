package com.jdjy.litebox

import android.net.Uri
import android.provider.DocumentsContract as Docs
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import java.util.UUID
import kotlinx.coroutines.*
import com.jdjy.scan.*
import org.junit.Test

class NdsTransferTest {
    @Test fun integerZoom() {
        for (mode in 0..3) {
            val auto = DsGeometry(1080f,2340f,mode)
            check(auto.factor == auto.limit && auto.limit >= 2)
            for (i in 1..auto.limit+1) {
                val g = DsGeometry(1080f,2340f,mode,zoom=i)
                check(g.factor == minOf(i,g.limit))
                for (r in listOf(g.top,g.bottom)) {
                    check(r.width % 256 == 0f && kotlin.math.abs(r.height-r.width*.75f)<.01f)
                    check(r.left >= 0 && r.bottom <= g.space)
                }
                check(!g.top.overlaps(g.bottom))
                check(g.bottom.contains(g.bottom.center))
            }
        }
    }

    @Suppress("DEPRECATION")
    @Test fun rawStatesAndScan() = runBlocking {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val id = UUID.randomUUID().toString()
        val root = File(ctx.cacheDir,"test-games/$id").apply { mkdirs() }
        val tree = Docs.buildTreeDocumentUri(ctx.packageName + ".testgames",id)
        val source = File(ctx.cacheDir,id).apply { mkdirs() }
        fun file(name: String, bytes: ByteArray) = Uri.fromFile(File(source, name).apply { writeBytes(bytes) })
        fun shared(intent: android.content.Intent): Uri {
            val send = requireNotNull(intent.getParcelableExtra<android.content.Intent>(android.content.Intent.EXTRA_INTENT))
            return requireNotNull(send.getParcelableExtra(android.content.Intent.EXTRA_STREAM))
        }
        try {
            val raw = byteArrayOf(42, 0)
            ctx.importDsFile(tree, file("A.sav",raw))
            ctx.importDsFile(tree, file("A.state",byteArrayOf(1)))
            check(!root.resolve("A.nds").exists())
            check(root.resolve("A/A.sav").readBytes().contentEquals(raw))
            check(root.resolve("A/A.slot-1.state").readBytes().contentEquals(byteArrayOf(1)))
            ctx.importDsFile(tree, file("A.nds", byteArrayOf(0)))
            val game = ctx.dsGames(tree).single()
            ctx.importDsFile(tree, file("B.bin",byteArrayOf(3)), game, "sav")
            check(root.resolve("A/A.sav").readBytes().contentEquals(byteArrayOf(3)))
            check(root.resolve("A").listFiles()!!.any { ".sav.import-" in it.name && it.readBytes().contentEquals(raw) })
            val sav = shared(ctx.dsShareSave(game,false))
            check(ctx.dsDocumentName(sav) == "A.sav" && ctx.input(sav).use { it.readBytes() }.contentEquals(byteArrayOf(3)))
            for (i in 1..5) ctx.importDsFile(tree, file("B.slot-$i.state",byteArrayOf(i.toByte())), game, "state")
            ctx.importDsFile(tree, file("B.auto.state",raw), game,"state")
            val states = shared(ctx.dsShareSave(game,true))
            ctx.importDsFile(tree, file("C.nds",raw))
            val other = ctx.dsGames(tree).single { it.name == "C.nds" }
            ctx.importDsFile(tree, states, other, "state")
            check(ctx.dsFolder(other).dsSlots("C").size == 6)
            check(!root.resolve("C/C.sav").exists())
            check(root.resolve("C/C.slot-5.state").readBytes().contentEquals(byteArrayOf(5)))
            val archive = shared(ctx.dsZip(game))
            ctx.importDsFile(tree, archive, other, "state")
            check(!root.resolve("C/C.sav").exists() && root.resolve("C.nds").readBytes().contentEquals(raw))
            root.resolve("C/C.slot-9.state").writeBytes(raw)
            check(ctx.dsFolder(other).dsSlots("C").size == 6)
            file("old.zip",raw)
            val list = scanDevice(listOf(source,root), listOf(root)) {}.files
            check(list.map { it.name }.toSet() == setOf("A.nds","C.nds","old.zip"))
            check(ctx.deleteScanned(tree, list.single { it.name=="old.zip" }))
            check(!source.resolve("old.zip").exists() && source.resolve("A.nds").exists())
            val geometry = DsGeometry(1080f, 2340f, 0)
            val rect = geometry.keys.single { it.title == "切换槽位" }.rect
            check(geometry.keys.none { it.title != "切换槽位" && it.rect.overlaps(rect) })
            check(com.jdjy.feedback.nextSlot(5) == 1)
        } finally { root.deleteRecursively(); source.deleteRecursively() }
    }

    @Test fun roundTrip() = runBlocking {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val id = UUID.randomUUID().toString()
        val root = File(ctx.cacheDir,"test-games/$id").apply { mkdirs() }
        val tree = Docs.buildTreeDocumentUri(ctx.packageName + ".testgames",id)
        try {
            val rom = File(root,"测试.nds").apply { writeBytes(ByteArray(65536) { it.toByte() }) }
            val title = ctx.dsGames(tree).single()
            val folder = ctx.dsFolder(title)
            val data = ByteArray(262144) { it.toByte() }
            val identity = ctx.digest(title.uri)
            folder.writeState("测试.sav", data)
            folder.writeState("测试.slot-2.state",dsState(data,identity))
            val video = File(root,"测试/测试-20261222-123456-000.mp4").apply { writeText("skip") }
            val zip = File(root,"fixture.zip")
            ctx.buildDsArchive(title,zip,SendKind.BOTH,true)
            check(video.delete())
            val battery = File(root,"测试/测试.sav")
            check(battery.delete())
            val state = File(root,"测试/测试.slot-2.state")
            check(state.delete())
            ctx.dsImport(tree,Uri.fromFile(zip),true,title)
            check(video.readText() == "skip" && battery.readBytes().contentEquals(data))
            check(unpackState(state.readBytes(),identity).contentEquals(data))
            val original = rom.readBytes()
            rom.writeBytes(original.reversedArray())
            ctx.dsImport(tree,Uri.fromFile(zip),true,title)
            check(rom.readBytes().contentEquals(original))
            val keep = File(root,"测试/other.sav").apply { writeText("personal") }
            val plan = ctx.dsPlan(tree, null, DsDelete.SAVE)
            check(plan.any { ".sav.import-" in it.name })
            check(plan.none { it.name == keep.name || it.name == video.name })
            val block = File(root.parentFile,"测试.sav.reject").apply { createNewFile() }
            val before = data.reversedArray()
            battery.writeBytes(before)
            check(runCatching { ctx.dsImport(tree,Uri.fromFile(zip),true) }.isFailure)
            check(battery.readBytes().contentEquals(before) && rom.readBytes().contentEquals(original))
            check(block.delete())
            if (InstrumentationRegistry.getArguments().getString("nearby") == "true") {
                for (kind in listOf(SendKind.ROM, SendKind.SAVES, SendKind.BOTH)) {
                    val payload = ctx.dsOffer(SendRequest(kind,title),zip)
                    if (kind != SendKind.ROM) check(battery.delete())
                    withContext(Dispatchers.IO) {
                        LanSender(payload, lanIp()).use { server ->
                            val sent = async { server.serve() }
                            check(ctx.dsReceive(tree,server.code) == title.name)
                            sent.await()
                        }
                    }
                    check(battery.readBytes().contentEquals(before))
                    check(rom.readBytes().contentEquals(original))
                }
            }
            check(keep.readText() == "personal")
        } finally { File(root.parentFile,"测试.sav.reject").delete(); root.deleteRecursively() }
    }
}
