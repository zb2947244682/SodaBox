package com.jdjy.flashcast.core

import android.os.Build
import android.os.SystemClock.elapsedRealtime
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.util.UUID
import kotlin.concurrent.thread

private val label get() = "Android · " + Build.MODEL

// FC2 adds a per-session tag to FCS1. LAN transport is still unencrypted.
class SendLink {
    val tag = UUID.randomUUID().toString().replace("-", "").toByteArray()
    @Volatile var paused = false
    @Volatile var weak = false
    @Volatile var status = "正在连接"
    @Volatile private var enabled = false
    @Volatile private var needsKey = true
    fun permit(kind: Int): Boolean {
        if (!enabled || paused) return false
        if (kind == Protocol.TYPE_KEYFRAME) needsKey = false
        return !needsKey
    }

    fun run(host: String, active: () -> Boolean, changed: (Boolean) -> Unit,
            resume: () -> Unit, failed: (String) -> Unit) = thread(name = "fc-control") {
        try {
            DatagramSocket().use { sock ->
                sock.connect(InetAddress.getByName(host), Ports.SIGNALING)
                sock.soTimeout = 280
                var seq = 0L
                var last = elapsedRealtime()
                var ready = last
                var good = 0
                val id = String(tag)
                val packet = DatagramPacket(ByteArray(512), 512)
                fun send(text: String) {
                    val bytes = text.toByteArray()
                    runCatching { sock.send(DatagramPacket(bytes, bytes.size)) }
                }
                try {
                    while (active()) {
                        val start = elapsedRealtime()
                        seq++
                        val prefix = "FC2 $id $seq "
                        send(prefix + (if (paused) "PAUSE " else "PLAY ") + label)
                        val reply = runCatching {
                            packet.length = 512
                            sock.receive(packet)
                            String(packet.data, 0, packet.length)
                        }.getOrNull()?.takeIf { it.startsWith(prefix) }?.removePrefix(prefix)
                        val now = elapsedRealtime()
                        val delay = now - start
                        if (reply != null) {
                            last = now
                            val state = reply.substringBefore(' ')
                            val text = when (state) {
                                "DENY" -> error("电脑拒绝或断开投屏，请检查接收端是否开启了「仅限加密连接」")
                                "BUSY" -> error("接收端正在使用中")
                                "ASK" -> "等待对方同意"
                                "PAUSED" -> "已暂停"
                                "READY" -> "已连接 · 等待首帧"
                                "LIVE" -> "投屏中"
                                "WEAK" -> "网络较弱"
                                else -> error("接收端协议异常")
                            }
                            if (state != "READY") ready = now
                            if (now - ready > 12000) error("接收端未能解码画面")
                            val before = enabled
                            if (!before) needsKey = true
                            enabled = state == "LIVE" || state == "READY" || state == "WEAK"
                            if (enabled && !before || state == "WEAK") resume()
                            if (state == "WEAK" || delay > 160) {
                                weak = true
                                good = 0
                            } else if (++good >= 12) weak = false
                            status = (if (weak && state == "LIVE") "网络较弱" else text) +
                                " · " + reply.substringAfter(' ') + " · $delay ms"
                            changed(state == "LIVE" || state == "PAUSED" || state == "WEAK")
                        } else {
                            good = 0
                            if (now - last > 800) {
                                weak = true
                                status = "网络较弱"
                            }
                            if (now - last >= 2000) {
                                enabled = false
                                ready = now
                                status = "正在重连 · 请检查接收端版本及网络"
                                changed(false)
                            }
                            if (now - last >= 30000) error("连接超时，请检查网络和接收端版本")
                        }
                        Thread.sleep((400L - delay).coerceAtLeast(0))
                    }
                } finally {
                    enabled = false
                    repeat(3) { send("FC2 $id ${seq + 1} BYE -") }
                }
            }
        } catch (e: Exception) {
            if (active()) failed(e.message ?: "连接失败")
        }
    }
}

class ReceiveLink {
    private var socket: DatagramSocket? = null
    private var address: InetAddress? = null
    private var tag: ByteArray? = null
    private var denied: String? = null
    private var seq = 0L
    private var seen = 0L
    @Volatile var unattended = false
    @Volatile var lastFrame = 0L
    @Volatile var title = ""
    @Volatile var approved = false
    @Volatile var paused = false
    @Volatile var live = false
    @Volatile var reset = false

    @Synchronized fun decide(yes: Boolean) {
        if (yes) {
            approved = tag != null
        } else {
            denied = tag?.let { String(it) }
            tag = null
            seq = 0
            reset = reset || approved
            approved = false
            live = false
            lastFrame = 0L
            paused = false
            title = ""
        }
    }

    @Synchronized fun accept(ip: InetAddress, buf: ByteArray, n: Int): Boolean {
        val key = tag ?: return false
        return approved && !paused && ip == address && n >= key.size &&
            key.indices.all { key[it] == buf[n - key.size + it] }
    }

    @Synchronized internal fun handle(ip: InetAddress, msg: String, now: Long): String? {
        val fields = msg.split(' ', limit = 5)
        if (fields.size != 5 || fields[0] != "FC2") return null
        val id = fields[1]
        val number = fields[2].toLongOrNull() ?: return null
        val cmd = fields[3]
        if (!id.matches(Regex("[a-fA-F0-9]{32}")) || cmd !in listOf("PLAY","PAUSE","BYE")) return null
        val state = when {
            denied == id -> "DENY"
            tag != null && (ip != address || !id.toByteArray().contentEquals(tag)) -> "BUSY"
            reset || number <= seq -> return null
            cmd == "BYE" -> {
                if (tag != null) decide(false)
                return null
            }
            else -> {
                if (tag == null) {
                    approved = unattended
                    address = ip
                    tag = id.toByteArray()
                    title = fields[4].filterNot { it.isISOControl() }.take(40) + " · " + ip.hostAddress
                }
                seq = number
                seen = now
                paused = cmd == "PAUSE"
                when {
                    !approved -> "ASK"
                    paused -> "PAUSED"
                    live && lastFrame > 0 && now - lastFrame >= 3000 -> "WEAK"
                    live -> "LIVE"
                    else -> "READY"
                }
            }
        }
        return "FC2 $id $number $state $label"
    }

    fun start(): Boolean {
        val sock = runCatching { DatagramSocket(Ports.SIGNALING) }.getOrNull() ?: return false
        socket = sock
        thread(name = "fc-consent") {
            if (runCatching { sock.soTimeout = 300 }.isFailure) return@thread
            val packet = DatagramPacket(ByteArray(512), 512)
            while (!sock.isClosed) {
                runCatching {
                    packet.length = 512
                    sock.receive(packet)
                    val reply = handle(packet.address, String(packet.data, 0, packet.length), elapsedRealtime())
                    if (reply != null) {
                        val data = reply.toByteArray()
                        sock.send(DatagramPacket(data, data.size, packet.socketAddress))
                    }
                }
                synchronized(this) {
                    if (tag != null && elapsedRealtime() - seen >= 10000) {
                        decide(false)
                        denied = null
                    }
                }
            }
        }
        return true
    }

    fun close() = socket?.close()
}
