package com.jdjy.rapidgba

import android.graphics.Bitmap
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.net.Socket
import java.nio.ByteBuffer

private fun replayHash(pixels: IntArray): Int {
    var hash = 1
    for (pixel in pixels) hash = hash * 31 + (pixel and 0xffffff)
    return hash
}

private fun DataOutputStream.pack(raw: ByteArray) {
    var i = 0
    while (i < raw.size) {
        var n = 1
        while (n < 255 && i + n < raw.size && raw[i + n] == raw[i]) n++
        if (n >= 4 || raw[i].toInt() == -1) {
            writeByte(255)
            writeByte(n)
            writeByte(raw[i].toInt())
        } else write(raw, i, n)
        i += n
    }
}

private data class Checkpoint(val seq: Int, val save: ByteArray, val state: ByteArray)

internal class ReplaySource {
    private val raw = Socket()
    private val pending = ByteArrayOutputStream()
    private val keys = DataOutputStream(pending)
    private var seq = 0
    private var enabled = false
    private var requested = false
    private var snapshot: Checkpoint? = null

    @Synchronized fun frame(local: Long, mask: Int, pixels: IntArray) {
        if (!enabled || raw.isClosed) return
        if (pending.size() >= 3600) { stop(); return }
        keys.writeShort(mask and 1023)
        keys.writeInt(replayHash(pixels))
        seq++
        if (requested) {
            val state = Engine.dump(local, true) ?: run { stop(); return }
            snapshot = Checkpoint(seq, Engine.dump(local, false) ?: byteArrayOf(), state)
            requested = false
        }
    }

    private fun packet(cmd: Int): ByteArray {
        synchronized(this) {
            enabled = cmd != 0
            if (cmd == 0) pending.reset()
            if (cmd == 2) requested = true
            else {
                if (pending.size() == 0) return byteArrayOf()
                val bytes = ByteArrayOutputStream()
                DataOutputStream(bytes).apply {
                    writeByte(1)
                    writeInt(seq - pending.size() / 6 + 1)
                    pending.writeTo(this)
                }
                pending.reset()
                return bytes.toByteArray()
            }
        }
        for (i in 0 until 1000) {
            val point = synchronized(this) { snapshot.also { snapshot = null } }
            if (point != null) {
                val bytes = ByteArrayOutputStream()
                DataOutputStream(bytes).apply {
                    writeByte(2)
                    writeInt(point.seq)
                    writeInt(point.save.size)
                    writeInt(point.state.size)
                    pack(point.save)
                    pack(point.state)
                }
                return bytes.toByteArray()
            }
            check(!raw.isClosed)
            Thread.sleep(2)
        }
        error("快照超时")
    }

    fun stop() { runCatching { raw.close() } }

    fun start(url: String, id: String, key: ByteArray) = kotlin.concurrent.thread(name = "GBA replay", isDaemon = true) {
        try {
            openRelay(raw, url).use { peer ->
                val out = DataOutputStream(peer.getOutputStream())
                val input = DataInputStream(peer.getInputStream())
                out.writeBytes("LBU1$id")
                out.write(key)
                check(input.readUnsignedByte() == 1)
                while (!raw.isClosed) {
                    val cmd = input.readUnsignedByte()
                    require(cmd in 0..2)
                    val data = packet(cmd)
                    if (cmd == 0) continue
                    require(data.size <= 1500000)
                    out.writeInt(data.size)
                    out.write(data)
                }
            }
        } catch (_: Exception) {
            // The separate JPEG publisher remains available.
        } finally { stop() }
    }
}

private fun DataInputStream.checkpoint(): Checkpoint {
    val length = readInt()
    require(length in 14..1500000 && readUnsignedByte() == 2)
    val seq = readInt()
    val s = readInt()
    val t = readInt()
    require(seq >= 0 && s in 0..262144 && t in 1..1048576)
    val packed = ByteBuffer.wrap(ByteArray(length - 13).also { readFully(it) })
    val bytes = ByteArray(s + t)
    var at = 0
    while (packed.hasRemaining()) {
        val b = packed.get()
        if (b.toInt() != -1) bytes[at++] = b
        else {
            val n = packed.get().toInt() and 255
            require(n > 0 && at + n <= bytes.size)
            bytes.fill(packed.get(), at, at + n)
            at += n
        }
    }
    require(at == bytes.size)
    return Checkpoint(seq, bytes.copyOf(s), bytes.copyOfRange(s, at))
}

internal class ReplayFailure(val reason: String, val retry: Boolean = false) : Exception(reason)

internal fun watchReplay(raw: Socket, url: String, room: LobbyRoom, pass: String, target: Int,
                         rom: ByteArray, show: (Bitmap) -> Unit) {
    require(java.security.MessageDigest.getInstance("SHA-256").digest(rom)
        .joinToString("") { "%02x".format(it) } == room.hash)
    openRelay(raw, url).use { peer ->
        val out = DataOutputStream(peer.getOutputStream())
        out.writeBytes("LBV1" + room.id + roomPassword(pass))
        out.writeInt(target)
        val input = DataInputStream(peer.getInputStream())
        if (input.readUnsignedByte() != 1) throw ReplayFailure("主播重放通道未开放或已满", true)
        val point = input.checkpoint()
        val core = Engine.open(rom, point.save)
        if (core == 0L) throw ReplayFailure("游戏加载失败")
        try {
            if (!Engine.restore(core, point.state)) throw ReplayFailure("即时存档不兼容")
            var seq = point.seq
            val pixels = IntArray(240 * 160)
            val pcm = ShortArray(4096)
            var next = System.nanoTime()
            while (!raw.isClosed) {
                val n = input.readInt()
                require(n in 11..3605 && (n - 5) % 6 == 0 && input.readUnsignedByte() == 1)
                var first = input.readInt()
                val batch = ByteBuffer.wrap(ByteArray(n - 5).also { input.readFully(it) })
                while (batch.hasRemaining() && !raw.isClosed) {
                    val keys = batch.short.toInt()
                    val hash = batch.int
                    val number = first++
                    if (number <= seq) continue
                    require(number == seq + 1 && keys in 0..1023)
                    seq = number
                    if (Engine.frame(core, keys, 1, pixels, pcm) < 0) throw ReplayFailure("模拟器运行失败")
                    if (replayHash(pixels) != hash) throw ReplayFailure("第 ${number} 帧画面失步", true)
                    val now = System.nanoTime()
                    if (now > next + 150000000L) next = now
                    if (batch.remaining() >= 72) continue
                    if (next > now) java.util.concurrent.locks.LockSupport.parkNanos(next - now)
                    show(Bitmap.createBitmap(pixels, 240, 160, Bitmap.Config.ARGB_8888))
                    next += 16743000L
                }
            }
        } finally { Engine.close(core) }
    }
}
