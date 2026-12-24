package com.jdjy.flashcast.core

import android.util.Log
import com.jdjy.flashcast.BuildConfig
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.SocketException
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong

/** 端口约定与 PC 版一致：视频 UDP 9335、音频 UDP 9336、发现 UDP 9334 */
object Ports {
    const val VIDEO: Int = 9335
    const val AUDIO: Int = 9336
    const val DISCOVERY: Int = 9334
    /** 发现应答中对外通告的端口（沿用 PC 版的 signaling_port 默认值） */
    const val SIGNALING: Int = 9333
}

private const val TAG = "FlashCast.Transport"

/**
 * UDP 帧发送端：把一帧拆片后逐个发出。
 *
 * 若绑定了 [localAddress]，则强制从指定网卡发出。手机在开启 Wi-Fi 的同时可能
 * 仍有蜂窝数据连接，不绑定的话系统有可能把包路由到蜂窝网络导致对端收不到。
 */
class MediaSender(
    private val host: String,
    private val port: Int,
    private val mtu: Int = Protocol.MTU,
    localAddress: InetAddress? = null,
    private val link: SendLink? = null,
) {
    private val socket: DatagramSocket
    private val frameId = AtomicLong(0)
    private val controlId = AtomicLong(0)
    val bytesSent = AtomicLong(0)
    val framesSent = AtomicLong(0)

    init {
        socket = if (localAddress != null) {
            DatagramSocket(InetSocketAddress(localAddress, 0))
        } else {
            DatagramSocket()
        }
        socket.broadcast = false
        try {
            socket.sendBufferSize = 4 * 1024 * 1024
        } catch (_: SocketException) {
            // 部分设备不支持调整缓冲区，忽略
        }
        socket.soTimeout = 0
        socket.connect(InetSocketAddress(host, port))
    }

    val localPort: Int
        get() = socket.localPort

    /**
     * 发送一帧。返回发出的数据报数量。
     * @param keyframe 仅当 [type] 为 null 时生效，决定标记为关键帧还是普通视频帧
     */
    fun sendFrame(data: ByteArray, keyframe: Boolean, type: Int? = null): Int {
        if (socket.isClosed) return 0
        val kind = type ?: if (keyframe) Protocol.TYPE_KEYFRAME else Protocol.TYPE_VIDEO
        if (link?.permit(kind) == false) return 0
        val sequence = if (kind == Protocol.TYPE_CONTROL) controlId else frameId
        val fid = sequence.incrementAndGet().toInt()
        var sent = 0
        try {
            // 用可复用的缓冲区逐片发送，避免为每片分配新数组
            val buf = ByteArray(mtu + (link?.tag?.size ?: 0))
            val packet = DatagramPacket(buf, buf.size)
            fun sendTagged() {
                link?.tag?.let {
                    it.copyInto(buf, packet.length)
                    packet.length += it.size
                }
                socket.send(packet)
            }
            val capacity = mtu - Protocol.HEADER_SIZE
            if (data.isEmpty()) {
                pack(buf, kind, fid, 0, 1, data, 0, 0)
                packet.length = Protocol.HEADER_SIZE
                sendTagged()
                sent = 1
            } else {
                val count = (data.size + capacity - 1) / capacity
                var offset = 0
                for (i in 0 until count) {
                    val len = minOf(capacity, data.size - offset)
                    pack(buf, kind, fid, i, count, data, offset, len)
                    packet.length = Protocol.HEADER_SIZE + len
                    sendTagged()
                    offset += len
                    sent++
                }
            }
            bytesSent.addAndGet(data.size.toLong())
            if (kind != Protocol.TYPE_CONTROL) framesSent.incrementAndGet()
        } catch (e: Exception) {
            if (LOGGABLE) Log.w(TAG, "send failed: $e")
        }
        return sent
    }

    private fun pack(
        buf: ByteArray, type: Int, fid: Int, index: Int, count: Int,
        data: ByteArray, offset: Int, len: Int,
    ) {
        buf[0] = 'F'.code.toByte(); buf[1] = 'C'.code.toByte()
        buf[2] = 'S'.code.toByte(); buf[3] = '1'.code.toByte()
        buf[4] = type.toByte()
        buf[5] = (fid ushr 24).toByte(); buf[6] = (fid ushr 16).toByte()
        buf[7] = (fid ushr 8).toByte(); buf[8] = fid.toByte()
        buf[9] = (index ushr 8).toByte(); buf[10] = index.toByte()
        buf[11] = (count ushr 8).toByte(); buf[12] = count.toByte()
        if (len > 0) System.arraycopy(data, offset, buf, Protocol.HEADER_SIZE, len)
    }

    fun close() {
        try {
            socket.close()
        } catch (_: Exception) {
        }
    }
}

/**
 * UDP 帧接收端：收包、重组，整帧交给回调（回调运行在接收线程，重活应另行转发）。
 *
 * 安卓内核没有 Windows 的 SO_EXCLUSIVEADDRUSE。为保证"本机只允许一个接收实例"，
 * 这里绑定到具体地址（而非 0.0.0.0）并关闭 SO_REUSEADDR：同一地址+端口上的第二个
 * socket 绑定会失败，效果等价于 PC 版的独占绑定。
 */
class MediaReceiver(
    val port: Int,
    private val bindAddress: InetAddress,
    private val link: ReceiveLink? = null,
    private val onFrame: (Protocol.Frame, InetAddress) -> Unit,
) {
    @Volatile
    private var socket: DatagramSocket? = null
    private var thread: Thread? = null
    private val running = AtomicBoolean(false)
    private val reassembler = FrameReassembler()

    val bytesReceived = AtomicLong(0)
    val framesReceived = AtomicLong(0)

    /** 是否成功启动并开始侦听 */
    val isRunning: Boolean
        get() = running.get()

    /**
     * 启动接收。端口被占用等情况下返回 false。
     * 调用方需保证传入的 [bindAddress] 是本机的有效单播地址。
     */
    fun start(): Boolean {
        stop()
        val targetPort = port
        val targetAddress = bindAddress
        val sock = try {
            // 注意：在 DatagramSocket 的 apply 作用域内，裸写的 port 会解析为
            // socket 自身的 port 属性（未绑定时为 -1），因此这里必须用外部变量。
            val local = InetSocketAddress(targetAddress, targetPort)
            DatagramSocket(null).apply {
                reuseAddress = false
                broadcast = false
                receiveBufferSize = 8 * 1024 * 1024
                bind(local)
            }
        } catch (e: SocketException) {
            if (LOGGABLE) Log.w(TAG, "bind failed on $targetAddress:$targetPort -> $e")
            return false
        }
        sock.soTimeout = 300
        socket = sock
        running.set(true)
        bytesReceived.set(0)
        framesReceived.set(0)

        thread = Thread({
            val buf = ByteArray(65535)
            val packet = DatagramPacket(buf, buf.size)
            while (running.get()) {
                try {
                    packet.length = buf.size
                    sock.receive(packet)
                } catch (_: java.net.SocketTimeoutException) {
                    continue
                } catch (e: Exception) {
                    if (running.get()) {
                        // 未连接 socket 的 ICMP 端口不可达可能抛出 PortUnreachableException，不致命
                        if (LOGGABLE) Log.d(TAG, "receive interrupted: $e")
                    }
                    continue
                }
                if (link?.accept(packet.address, buf, packet.length) == false) continue
                val len = packet.length - if (link == null) 0 else 32
                if (len < Protocol.HEADER_SIZE) continue
                val header = Protocol.parseHeader(buf) ?: continue
                if (targetPort == Ports.AUDIO && header.type != Protocol.TYPE_PCM) continue
                if (targetPort == Ports.VIDEO && header.type != Protocol.TYPE_CONTROL &&
                    header.type != Protocol.TYPE_VIDEO && header.type != Protocol.TYPE_KEYFRAME) continue
                val payload = buf.copyOfRange(Protocol.HEADER_SIZE, len)
                val frame = reassembler.feed(header, payload) ?: continue
                if (frame.type != Protocol.TYPE_CONTROL) {
                    bytesReceived.addAndGet(frame.data.size.toLong())
                    framesReceived.incrementAndGet()
                }
                try {
                    onFrame(frame, packet.address)
                } catch (e: Exception) {
                    if (LOGGABLE) Log.e(TAG, "onFrame failed", e)
                }
            }
        }, "media-receiver-$port").apply {
            isDaemon = true
            priority = Thread.MAX_PRIORITY - 1
            start()
        }
        return true
    }

    /** 新会话到来时重置重组器，避免旧会话的 frame_id 拦截新流 */
    fun resetReassembler() {
        reassembler.reset()
    }

    fun stop() {
        running.set(false)
        socket?.close()
        socket = null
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

/** 仅 debug 包输出详细日志，release 包避免刷屏与性能损耗 */
private val LOGGABLE = BuildConfig.DEBUG
