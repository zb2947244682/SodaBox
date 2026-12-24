package com.jdjy.rapidgba

import android.net.Uri
import android.provider.DocumentsContract as Docs
import androidx.test.platform.app.InstrumentationRegistry
import java.util.UUID
import kotlinx.coroutines.*
import org.junit.Test

class TvTransferTest {
    @Test fun tvCatalog() {
        val tv = Uri.parse("content://test/tv")
        val local = Uri.parse("content://test/local")
        val a = Cartridge(Uri.withAppendedPath(tv, "demo.gba"), "demo.gba", 512)
        val b = a.copy(uri = Uri.withAppendedPath(local, "demo.gba"))
        val empty = tvGames(tv, null) { emptyList() }
        check(empty.count == 0 && !empty.receiveError && !empty.localError)
        val linked = tvGames(tv, local) { if (it == tv) emptyList() else listOf(b) }
        check(linked.count == 1 && linked.local.single() == b)
        val both = tvGames(tv, local) { if (it == tv) listOf(a) else listOf(a, b) }
        check(both.count == 2 && both.local.single() == b && both.received.single() == a)
        val revoked = tvGames(tv, local) { if (it == tv) listOf(a) else throw SecurityException() }
        check(revoked.localError && revoked.received.single() == a)
        val unavailable = tvGames(tv, local) { if (it == tv) error("unavailable") else listOf(b) }
        check(unavailable.receiveError && unavailable.local.single() == b)
    }

    @Test fun apkRoundTrip() = runBlocking {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val ip = lanIp()
        val source = java.io.File(ctx.applicationInfo.sourceDir)
        for (file in listOf(null, Cartridge(Uri.fromFile(source), "sample.apk", source.length()))) {
            val payload = outgoing(ctx, SendRequest(SendKind.APP, file))
            TvReceiver(ip).use { tv ->
                LanSender(payload, tvSenderAddress(tv.code)).use { sender ->
                    inviteTv(tv.code, sender.code)
                    val offer = tv.awaitOffer()
                    val job = async(Dispatchers.IO) { sender.serve() }
                    val (copy, info) = receiveApk(ctx, offer)
                    try {
                        check(ctx.packageName in info && copy.length() == source.length())
                        job.await()
                    } finally { copy.delete() }
                }
            }
        }
    }

    @Test fun roundTrip() = runBlocking {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val resolver = ctx.contentResolver
        val tree = Docs.buildTreeDocumentUri(ctx.packageName + ".tv", "games")
        val base = "TV-" + UUID.randomUUID()
        val name = "$base.gba"
        val rom = ByteArray(524288)
        byteArrayOf(46,0,0,-22).copyInto(rom)
        rom[178] = 0x96.toByte()
        byteArrayOf(-2,-1,-1,-22).copyInto(rom,192)
        val battery = ByteArray(32768) { 42 }
        val core = Engine.open(rom, battery)
        check(core != 0L)
        val state = try { Engine.dump(core, true)!! } finally { Engine.close(core) }
        val ip = lanIp()
        suspend fun transfer(payload: LanPayload, confirm: suspend (String) -> Boolean = { false }) {
            TvReceiver(ip).use { tv ->
                LanSender(payload, ip).use { sender ->
                    inviteTv(tv.code, sender.code)
                    val code = tv.awaitOffer()
                    check(code == sender.code)
                    val job = async(Dispatchers.IO) { sender.serve() }
                    check(receiveRom(resolver, tree, code, confirmSaves = confirm).startsWith(name))
                    job.await()
                }
            }
        }
        try {
            val bytes = java.io.ByteArrayOutputStream()
            java.io.DataOutputStream(bytes).use { out ->
                for ((slot, data) in listOf(0 to battery, 3 to state)) {
                    out.writeByte(slot)
                    out.writeInt(data.size)
                    out.write(data)
                }
            }
            val hash = java.security.MessageDigest.getInstance("SHA-256").digest(rom).joinToString("") { "%02x".format(it) }
            transfer(LanPayload("litegba", name, rom.size.toLong(), hash, bytes.toByteArray()) { rom.inputStream() })
            val game = tvGames(tree, null) { scanFolder(resolver, it) }.received.single { it.name == name }
            val folder = GameFolder(resolver, game.uri, base)
            check(BatterySave(folder, "$base.sav", rom).load().contentEquals(battery))
            check(InstantSlots(folder, base).read(3)!!.contentEquals(state))
            val saves = outgoing(ctx, SendRequest(SendKind.SAVES, game))
            BatterySave(folder, "$base.sav", rom).save(ByteArray(32768) { 17 })
            var asked = false
            // A rejected import must leave the local battery untouched.
            TvReceiver(ip).use { tv ->
                LanSender(saves, ip).use { sender ->
                    inviteTv(tv.code, sender.code)
                    val job = async(Dispatchers.IO) { runCatching { sender.serve() } }
                    val result = runCatching { receiveRom(resolver, tree, tv.awaitOffer(), confirmSaves = { false }) }
                    check(result.exceptionOrNull() is ReceiveFailure)
                    check(job.await().isFailure)
                    check(BatterySave(folder, "$base.sav", rom).load().all { it == 17.toByte() })
                }
            }
            check(Docs.deleteDocument(resolver, game.uri))
            transfer(saves) { asked = true; true }
            check(children(resolver, tree, "games").none { it.first.name == name })
            check(asked && BatterySave(folder, "$base.sav", rom).load().contentEquals(battery))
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
