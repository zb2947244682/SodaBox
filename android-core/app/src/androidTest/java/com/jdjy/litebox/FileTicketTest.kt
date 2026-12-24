package com.jdjy.litebox

import androidx.test.platform.app.InstrumentationRegistry
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.net.Socket
import kotlinx.coroutines.runBlocking
import org.junit.Test
import org.junit.Assume.assumeTrue

class FileTicketTest {
    @Test fun remoteQr() {
        val key = "0123456789abcdef".repeat(2)
        val code = "soda-remote://v1/$key"
        check(remoteTicket(code) == key)
        check(remoteTicket("soda-remote://v1p/$key$key") == key + key)
        check(remoteTicket("soda-remote://v1p/$key") == null)
        for (bad in listOf(key, code.dropLast(1), code + "?server=other", code + "/",
            "soda-remote://v2/$key", "liteapk://v1/$key", "sodagame://v1/$key", code.replace('f','z')))
            check(remoteTicket(bad) == null)
    }
    @Test fun passwordStorage() {
        val ctx = InstrumentationRegistry.getInstrumentation().targetContext
        val vault = RemotePasswords(ctx)
        val id = java.util.UUID.randomUUID().toString().replace("-", "")
        try {
            check(vault.save(id, "Soda测试12345"))
            check(RemotePasswords(ctx).read(id) == "Soda测试12345")
            check(vault.read(id + "other") == null)
            check(vault.save(id, "another pass"))
            check(vault.read(id) == "another pass")
        } finally { vault.forget(id) }
        check(vault.read(id) == null)
    }

    @Test fun localScreen() {
        val ticket = InstrumentationRegistry.getArguments().getString("testScreen")
        assumeTrue(ticket != null)
        val inst = InstrumentationRegistry.getInstrumentation()
        val ctx = inst.targetContext
        val result = java.util.concurrent.CompletableFuture<String>()
        val revoked = java.util.concurrent.CompletableFuture<Boolean>()
        var granted = false
        lateinit var peer: MeetingPeer
        val pairing = pairingId(requireNotNull(remoteTicket(ticket!!)), "Soda测试12345")
        inst.runOnMainSync {
            peer = MeetingPeer(ctx, org.webrtc.SurfaceViewRenderer(ctx), {}, {
                if (" FPS" in it) result.complete(it)
            }, { enabled ->
                if (enabled) {
                    granted = true
                    peer.point(1, 320f, 180f, 640, 360)
                    peer.point(2, 320f, 180f, 640, 360)
                    peer.gesture(8, 97)
                } else if (granted) {
                    peer.gesture(8, 98)
                    revoked.complete(true)
                }
            }, { result.complete("disconnected") })
            peer.start("ws://10.0.2.2:18017/meet", pairing, false)
        }
        try {
            val stats = result.get(30, java.util.concurrent.TimeUnit.SECONDS)
            check(" FPS" in stats && "p" in stats) { stats }
            check(revoked.get(12, java.util.concurrent.TimeUnit.SECONDS))
        } finally { inst.runOnMainSync { peer.close() } }
    }

    @Test fun restrictedAddresses() {
        val key = "00".repeat(32)
        for (host in listOf("127.0.0.1","8.8.8.8","10.0.0.999","localhost","169.254.169.254"))
            check(runCatching { FileTicket("SFILE1|$host|1234|D|$key") }.isFailure)
        check(FileTicket("SFILE1|192.168.1.2|1234|D|$key|2e2e2f78").name == "汽水接收.bin")
    }

    @Test fun windowsPeer() {
        val args = InstrumentationRegistry.getArguments()
        val code = args.getString("ticket")
        assumeTrue(code != null)
        val ticket = FileTicket(requireNotNull(code).replace('~','|'))
        val payload = ByteArray(args.getString("size")!!.toInt()) { (it % 251).toByte() }
        val output = ByteArrayOutputStream()
        val upload = if (args.getString("interrupt") == "yes") object : ByteArrayInputStream(payload) {
            override fun read(b: ByteArray, off: Int, len: Int): Int {
                if (pos > 0) throw java.io.IOException("Test interruption")
                return super.read(b, off, len)
            }
        } else ByteArrayInputStream(payload)
        val result = runCatching {
            Socket().use { socket ->
                runBlocking {
                    ticket.exchange(socket, if(ticket.download) null else upload,
                        if(ticket.download) output else null) {}
                }
            }
        }
        if (args.getString("reject") == "yes") {
            check(result.isFailure && output.size()==0)
        } else {
            check(result.getOrThrow() == payload.size.toLong())
            if (ticket.download) check(output.toByteArray().contentEquals(payload))
        }
    }
}
