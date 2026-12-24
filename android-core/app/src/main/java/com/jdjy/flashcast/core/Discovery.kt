package com.jdjy.flashcast.core

import android.content.Context
import android.net.wifi.WifiManager
import android.util.Log
import com.jdjy.flashcast.BuildConfig
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.SocketTimeoutException
import java.util.ArrayList
import java.util.LinkedHashMap
import java.util.LinkedHashSet
import java.util.concurrent.atomic.AtomicBoolean

/** 发现到的一台接收端 */
data class DiscoveredDevice(
    val address: String,
    val port: Int,
    val name: String,
    val online: Boolean = true,
    val favorite: Boolean = false,
    val alias: String = "",
)

/**
 * 局域网自动发现：UDP 广播应答。协议与 PC 版 core/discovery.py 逐字节兼容。
 *
 * 请求: 明文 "JDJYCAST-DISCOVER-V1"
 * 应答: JSON {"magic":"JDJYCAST-DISCOVER-V1","port":9333,"name":"<设备名>"}
 */
object Discovery {
    const val MAGIC: String = "JDJYCAST-DISCOVER-V1"
    const val PORT: Int = Ports.DISCOVERY

    fun buildReply(port: Int, name: String): ByteArray =
        JSONObject()
            .put("magic", MAGIC)
            .put("port", port)
            .put("name", name.ifEmpty { "投屏器" })
            .toString()
            .toByteArray(Charsets.UTF_8)

    fun parseReply(raw: ByteArray, remoteIp: String): DiscoveredDevice? {
        return try {
            val data = JSONObject(String(raw, Charsets.UTF_8))
            if (data.optString("magic") != MAGIC) return null
            val port = data.optInt("port", -1)
            if (port <= 0) return null
            DiscoveredDevice(
                address = remoteIp,
                port = port,
                name = data.optString("name").ifEmpty { remoteIp },
            )
        } catch (_: Exception) {
            null
        }
    }

    /**
     * 应答端：侦听发现请求并回复本机信息。
     *
     * 一个通配 socket 接收单播及广播，避免按网卡串行等待超时。
     * 回复使用接收视频的网卡，防止多网络下返回不可投屏的地址。
     *
     * 此外持有 [WifiManager.MulticastLock]：Wi-Fi 芯片省电模式下会直接
     * 过滤掉广播帧，不持锁时请求包可能根本到不了应用层。
     */
    class Responder(context: Context, private val name: String) {
        private val wifi = context.applicationContext.getSystemService(WifiManager::class.java)
        private var wildcard: DatagramSocket? = null
        private var multicastLock: WifiManager.MulticastLock? = null
        private var thread: Thread? = null
        private val running = AtomicBoolean(false)

        /** 至少成功绑定一个地址时返回 true */
        fun start(addresses: List<LocalAddress>): Boolean {
            stop()
            // Wi-Fi 省电会过滤广播帧；发现期间必须持有 MulticastLock，
            // CHANGE_WIFI_MULTICAST_STATE 权限已在 Manifest 声明
            runCatching {
                if (wifi != null) {
                    multicastLock = wifi.createMulticastLock("flashcast-discovery").apply {
                        setReferenceCounted(false)
                        acquire()
                    }
                }
            }

            val listener = try {
                DatagramSocket(null).apply {
                    reuseAddress = true
                    broadcast = true
                    bind(InetSocketAddress(PORT))
                }
            } catch (e: Exception) {
                Log.w(TAG, "discovery bind failed", e)
                stop()
                return false
            }
            wildcard = listener
            val local = addresses.firstOrNull()
            val reply = buildReply(Ports.SIGNALING, name)
            val request = MAGIC.toByteArray(Charsets.UTF_8)
            running.set(true)
            thread = Thread({
                val buf = ByteArray(2048)
                val packet = DatagramPacket(buf, buf.size)
                // 用同一个监听端口回复，便于防火墙识别广播请求的应答。
                if (local != null) runCatching { local.network?.bindSocket(listener) }
                while (running.get()) {
                    try {
                        packet.length = buf.size
                        listener.receive(packet)
                        if (packet.length != request.size || !buf.copyOf(packet.length).contentEquals(request)) continue
                        listener.send(DatagramPacket(reply, reply.size, packet.socketAddress))
                    } catch (e: Exception) {
                        if (listener.isClosed) break
                        if (BuildConfig.DEBUG) Log.w(TAG, "discovery failed", e)
                    }
                }
            }, "discovery-responder").apply {
                isDaemon = true
                start()
            }
            return true
        }

        fun stop() {
            running.set(false)
            wildcard?.let { runCatching { it.close() } }
            wildcard = null
            multicastLock?.let { lock ->
                runCatching { if (lock.isHeld) lock.release() }
            }
            multicastLock = null
            thread?.let {
                try {
                    it.join(500)
                } catch (_: InterruptedException) {
                    Thread.currentThread().interrupt()
                }
            }
            thread = null
        }
    }

    /**
     * 扫描局域网内的接收端。广播到 255.255.255.255、各网段广播地址，
     * 在 [timeoutMs] 内收集应答。
     */
    suspend fun scan(
        localAddresses: List<LocalAddress>,
        timeoutMs: Long = 1800,
    ): List<DiscoveredDevice> = withContext(Dispatchers.IO) {
        val found = LinkedHashMap<String, DiscoveredDevice>()
        val lock = Any()
        val request = MAGIC.toByteArray(Charsets.UTF_8)

        val sockets = ArrayList<DatagramSocket>()
        try {
            // 为每张网卡各开一个 socket 发送，保证广播从正确的网卡出去
            for (local in localAddresses) {
                try {
                    val sock = DatagramSocket(null).apply {
                        broadcast = true
                        bind(InetSocketAddress(local.inetAddress, 0))
                        runCatching { local.network?.bindSocket(this@apply) }
                    }
                    sock.soTimeout = 200
                    sockets.add(sock)
                } catch (e: Exception) {
                    if (BuildConfig.DEBUG) Log.d(TAG, "scan socket failed on ${local.address}: $e")
                }
            }
            if (sockets.isEmpty()) {
                val sock = DatagramSocket().apply {
                    broadcast = true
                    soTimeout = 200
                }
                sockets.add(sock)
            }

            // 收集线程：每个 socket 独立收包
            val deadline = System.currentTimeMillis() + timeoutMs
            val collectors = sockets.map { sock ->
                Thread {
                    val buf = ByteArray(2048)
                    val packet = DatagramPacket(buf, buf.size)
                    while (System.currentTimeMillis() < deadline && !sock.isClosed) {
                        try {
                            packet.length = buf.size
                            sock.receive(packet)
                        } catch (_: SocketTimeoutException) {
                            continue
                        } catch (_: Exception) {
                            break
                        }
                        val remoteIp = packet.address?.hostAddress ?: continue
                        val dev = parseReply(buf.copyOf(packet.length), remoteIp) ?: continue
                        synchronized(lock) { found.putIfAbsent("${dev.address}:${dev.port}", dev) }
                    }
                }.apply {
                    isDaemon = true
                    start()
                }
            }

            // 发送目标：受限广播 + 各网段定向广播
            val targets = LinkedHashSet<String>()
            targets.add("255.255.255.255")
            for (local in localAddresses) {
                targets.add(local.broadcastAddress)
            }
            for (target in targets) {
                for (sock in sockets) {
                    try {
                        sock.send(DatagramPacket(request, request.size, InetAddress.getByName(target), PORT))
                    } catch (_: Exception) {
                    }
                }
            }

            withContext(Dispatchers.IO) {
                // 等待应答，中途再补发一轮请求，提高在无线丢包环境下的发现率
                val mid = System.currentTimeMillis() + timeoutMs / 3
                delay((mid - System.currentTimeMillis()).coerceAtLeast(0))
                for (target in targets) {
                    for (sock in sockets) {
                        try {
                            sock.send(DatagramPacket(request, request.size, InetAddress.getByName(target), PORT))
                        } catch (_: Exception) {
                        }
                    }
                }
                val remain = deadline - System.currentTimeMillis()
                if (remain > 0) delay(remain)
            }
            collectors.forEach { runCatching { it.join(300) } }
        } catch (e: Exception) {
            if (BuildConfig.DEBUG) Log.w(TAG, "scan failed: $e")
        } finally {
            sockets.forEach { runCatching { it.close() } }
        }

        // 只列出真正应答的远端设备，本机切换到发送页后已停止接收。
        val own = localAddresses.map { it.address }.toSet()
        synchronized(lock) {
            found.values.filterNot { it.address in own || it.address.startsWith("127.") }
        }
    }

    private const val TAG = "FlashCast.Discovery"
}
