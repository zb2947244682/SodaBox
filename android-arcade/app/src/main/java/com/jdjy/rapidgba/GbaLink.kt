package com.jdjy.rapidgba

import android.app.*
import android.content.Intent
import android.os.PowerManager
import java.io.*
import java.net.*
import java.nio.ByteBuffer
import java.nio.ByteOrder.LITTLE_ENDIAN
import java.security.MessageDigest
import java.security.SecureRandom

class GbaSoloService : GbaLinkService()

open class GbaLinkService : Service() {
    private val solo get() = this is GbaSoloService
    private var lock: PowerManager.WakeLock? = null
    override fun onBind(intent: Intent?) = null
    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int) = START_NOT_STICKY

    override fun onCreate() {
        super.onCreate()
        val channel = if (solo) "gba_solo" else "gba_cable"
        if (android.os.Build.VERSION.SDK_INT >= 26) getSystemService(NotificationManager::class.java).createNotificationChannel(
            NotificationChannel(channel, if (solo) "GBA 后台运行" else "GBA 联机", NotificationManager.IMPORTANCE_LOW)
        )
        val note = (if (android.os.Build.VERSION.SDK_INT >= 26) Notification.Builder(this, channel) else Notification.Builder(this))
            .setSmallIcon(R.drawable.rapid_notification)
            .setContentTitle(if (solo) "GBA 后台运行已开启" else "GBA 双人联机")
            .setContentText(if (solo) "返回游戏菜单可关闭后台运行。" else "游戏正在同步，返回游戏菜单可断开。")
            .setOngoing(true)
        packageManager.getLaunchIntentForPackage(packageName)?.let {
            note.setContentIntent(PendingIntent.getActivity(this, 0, it.addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT))
        }
        startForeground(if (solo) 48918 else 48917, note.build())
        lock = getSystemService(PowerManager::class.java)
            .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "GBA:Link").apply { acquire() }
    }

    override fun onDestroy() {
        lock?.let { if (it.isHeld) it.release() }
        super.onDestroy()
    }
}

// GBA2 matches win-cpp/src/gba_wire.hpp. Never persist the other player's save.
internal class GbaLink(val host: Boolean, private val address: String, val online: Boolean = false) : Closeable {
    @Volatile var wireless = false
    @Volatile private var closed = false
    @Volatile private var server: ServerSocket? = null
    @Volatile private var socket: Socket? = null
    private lateinit var input: DataInputStream
    private lateinit var output: OutputStream
    private val packet = ByteBuffer.allocate(12).order(LITTLE_ENDIAN)
    private var sequence = 0
    @Volatile var inputDelay = 0
        private set
    private val pastKeys = IntArray(9)
    private val pastChecks = IntArray(9)
    var lobby = defaultLobby
    var password = ""
    var roomTitle = ""
    var shareSaves = false
    var allowWatch = false
    @Volatile var startReplay = false
    var activity = 0
    var handoff: ByteArray? = null
    @Volatile var roomNumber = ""
    private var waiting: java.util.concurrent.FutureTask<Unit>? = null
    private var transition: (() -> Unit)? = null
    private var ranSolo = false
    @Volatile private var feed: LiveFeed? = null
    var roomPayload: LanPayload? = null
    @Volatile var offer = ""
    val members = androidx.compose.runtime.mutableStateOf(Roster())
    val command = java.util.concurrent.atomic.AtomicInteger()
    private var hash = byteArrayOf()
    private var token = byteArrayOf()
    private val control = Socket()
    @Volatile private var source: ReplaySource? = null
    val replay = androidx.compose.runtime.mutableStateOf(false)
    @Synchronized fun shareReplay(enable: Boolean) {
        source?.stop()
        source = if (enable && !closed && feed != null && !members.value.paired)
            ReplaySource().also { it.start(lobby, roomNumber, token) } else null
        replay.value = source != null
    }
    @Synchronized fun broadcast(enable: Boolean) {
        shareReplay(false)
        if (!enable) startReplay = false
        feed?.stop()
        feed = null
        if (enable && !closed && token.size == 16 && roomNumber.isNotEmpty()) {
            feed = LiveFeed(lobby, roomNumber, token).also { it.start() }
        }
    }
    private fun monitor() = kotlin.concurrent.thread(name = "Room members", isDaemon = true) {
        try {
            openRelay(control, lobby).use { peer ->
                val out = java.io.DataOutputStream(peer.getOutputStream())
                val data = DataInputStream(peer.getInputStream())
                out.write(("LBC1" + roomNumber).toByteArray() + token)
                while (!closed) {
                    out.writeInt(command.getAndSet(0))
                    check(data.readUnsignedByte() == 4)
                    members.value = data.roster()
                    if (startReplay && members.value.people.any { it.id == 0 && it.live }) {
                        startReplay = false
                        shareReplay(true)
                    }
                    Thread.sleep(240)
                }
            }
        } catch (_: Exception) {
            if (!closed && host && inputDelay == 0) runCatching { socket?.close() }
        }
    }
    private var digest = 0
    private var replica = 0L
    private var local = 0L

    override fun close() {
        closed = true
        runCatching { control.close() }
        broadcast(false)
        runCatching { server?.close() }
        runCatching { socket?.close() }
    }

    // Only call on the emulation thread.
    fun release() {
        close()
        Engine.close(local)
        Engine.close(replica)
        local = 0
        replica = 0
    }

    private fun send(bytes: ByteArray) = output.write(bytes)
    private fun receive(size: Int) = ByteArray(size).also { input.readFully(it) }
    private fun sendInt(value: Int) = send(ByteBuffer.allocate(4).order(LITTLE_ENDIAN).putInt(value).array())
    private fun readInt() = Integer.reverseBytes(input.readInt())

    private fun connect(status: (String) -> Unit) {
        val pin: Int
        val peer: Socket
        if (online) {
            require(host || onlineNumber.matches(address)) { "请输入 9 位在线房间号" }
            val raw = Socket()
            socket = raw
            check(!closed)
            peer = openRelay(raw, lobby)
            socket = peer
            check(!closed)
            val stream = DataInputStream(peer.getInputStream())
            val code = if (host) "000000000" else address
            val files = roomPayload
            val out = java.io.DataOutputStream(peer.getOutputStream())
            val room = if (host) {
                hostLobby(peer, requireNotNull(files), roomTitle, password, wireless, activity)
                val digits = ByteArray(9).also { stream.readFully(it) }.decodeToString()
                check(onlineNumber.matches(digits))
                peer.soTimeout = 28805000
                if (activity == 0) status("在线房间 · 在成员列表接受邀请\n$digits")
                digits
            } else {
                out.write(("LBM1" + code + roomPassword(password)).toByteArray() + hash)
                check(stream.readUnsignedByte() == 7) { "房间密码错误、已满或 ROM 不一致" }
                code
            }
            token = ByteArray(16).also { stream.readFully(it) }
            roomNumber = room
            if (host) monitor()
            if (allowWatch && activity != 0) broadcast(true)
            while (true) {
                if (!host) out.writeInt(command.getAndSet(0))
                val op = stream.readUnsignedByte()
                if (op == 1) break
                if (!host && op == 4) {
                    members.value = stream.roster()
                    Thread.sleep(240)
                    continue
                }
                check(activity != 16 && host && files != null && (op == 2 || op == 3 && files.saves.isNotEmpty())) { "房间不存在、密码错误或已满" }
                files.source().use { it.copyTo(out, 32768) }
                if (op == 3) {
                    out.writeInt(files.saves.size)
                    out.write(files.saves)
                }
                out.flush()
            }
            roomPayload = null
            pin = room.toInt()
        } else if (host) {
            val ip = lanIp()
            pin = 100000 + SecureRandom().nextInt(900000)
            val listener = ServerSocket()
            server = listener
            check(!closed)
            listener.bind(InetSocketAddress(ip, 0), 1)
            listener.soTimeout = 180000
            val payload = roomPayload
            roomPayload = null
            val sender = payload?.let { LanSender(it, ip, room = true) }
            try {
                if (sender != null) {
                    offer = "?size=${payload.size}&offer=${sender.code}"
                    kotlin.concurrent.thread(isDaemon = true, name = "GBA room transfer") {
                        sender.use { runCatching { it.serve() } }
                    }
                }
                status("等待加入 · 3 分钟内有效\n${ip.hostAddress}:${listener.localPort}:$pin")
                peer = listener.use { it.accept() }
            } finally {
                sender?.close()
                offer = ""
            }
            socket = peer
            check(peer.inetAddress.isSiteLocalAddress) { "仅支持局域网" }
        } else {
            val fields = address.split(':')
            require(fields.size == 3 && fields[0].split('.').size == 4 &&
                fields[0].split('.').all { it.toIntOrNull() in 0..255 }) { "请输入完整房间地址" }
            val ip = InetAddress.getByAddress(fields[0].split('.').map { it.toInt().toByte() }.toByteArray())
            val port = fields[1].toIntOrNull() ?: 0
            pin = fields[2].toIntOrNull() ?: 0
            require(ip.isSiteLocalAddress && port in 1..65535 && pin in 100000..999999) { "局域网地址或房间码有误" }
            peer = Socket()
            socket = peer
            check(!closed)
            peer.connect(InetSocketAddress(ip, port), 8000)
        }
        check(!closed)
        peer.tcpNoDelay = true
        peer.soTimeout = 8000
        input = DataInputStream(peer.getInputStream())
        output = peer.getOutputStream()
        val hello = ByteBuffer.allocate(8).order(LITTLE_ENDIAN).putInt(0x32414247).putInt(pin).array()
        if (!host) send(hello)
        val response = receive(8)
        val radio = ByteBuffer.allocate(8).order(LITTLE_ENDIAN).putInt(0x32554652).putInt(pin).array()
        if (!host) wireless = response.contentEquals(radio)
        check((!host && wireless) || response.contentEquals(hello)) { "房间码或协议不匹配" }
        if (host) send(if (wireless) radio else hello)
    }

    var snapshots: () -> Sequence<Pair<Int, ByteArray>> = { emptySequence() }
    var resumedSlot = 0
        private set

    fun start(rom: ByteArray, save: ByteArray, status: (String) -> Unit) {
        if (online) hash = MessageDigest.getInstance("SHA-256").digest(rom)
        if (online && host) {
            val id = MessageDigest.getInstance("SHA-256").digest(rom).joinToString("") { "%02x".format(it) }
            offer = "?size=${rom.size}&hash=$id"
        }
        val start = openGame(rom, save, handoff?.let { sequenceOf(0 to it) } ?: snapshots())
        handoff = null
        local = start.handle
        resumedSlot = start.slot
        val state = start.snapshot ?: byteArrayOf()
        val stateSize = start.snapshot?.size ?: requireNotNull(Engine.dump(local, true)).size
        if (online && (activity != 0 || !host)) {
            transition = {
                val latest = requireNotNull(Engine.dump(local, true))
                synchronizeGame(rom, Engine.dump(local, false) ?: save, latest, stateSize, status)
                status("队友已加入 · 从当前进度继续")
            }
            val task = java.util.concurrent.FutureTask<Unit> { connect(status) }
            waiting = task
            kotlin.concurrent.thread(name = "GBA lobby", isDaemon = true) { task.run() }
            return
        }
        connect(status)
        synchronizeGame(rom, save, state, stateSize, status)
    }

    private fun synchronizeGame(rom: ByteArray, save: ByteArray, state: ByteArray, stateSize: Int, status: (String) -> Unit) {
        status("正在核对游戏并同步存档…")
        val hash = MessageDigest.getInstance("SHA-256").digest(rom)
        send(hash)
        check(receive(32).contentEquals(hash)) { "双方 ROM 不一致，请使用完全相同的文件" }
        val epoch = if (host) {
            val now = System.currentTimeMillis()
            send(ByteBuffer.allocate(8).order(LITTLE_ENDIAN).putLong(now).array())
            now
        } else java.lang.Long.reverseBytes(input.readLong())
        check(epoch in 0L until 4102444800000L) { "房主时间无效" }
        fun sendSave() {
            sendInt(save.size)
            send(save)
        }
        if (host) sendSave()
        val size = readInt()
        check(size == 0 || size in saveSizes) { "对方存档大小无效" }
        val remote = receive(size)
        if (!host) sendSave()
        fun sendState() {
            sendInt(state.size)
            if (state.isNotEmpty()) send(state)
        }
        if (host) sendState()
        val length = readInt()
        check(length == 0 || length == stateSize) { "即时存档格式不兼容，请双方升级模拟器" }
        val peerState = receive(length)
        if (!host) sendState()
        if (online) {
            status("正在测量网络延迟…")
            val samples = LongArray(7) { i ->
                val start = System.nanoTime()
                output.write(i)
                check(input.readUnsignedByte() == i)
                (System.nanoTime() - start) / 1000
            }.sorted()
            val frames = ((samples[5] + 19599) / 16600).toInt().coerceIn(1, 8)
            output.write(frames)
            val other = input.readUnsignedByte()
            check(other in 1..8)
            inputDelay = maxOf(frames, other)
        }
        replica = Engine.open(rom, remote)
        check(replica != 0L && (length == 0 || Engine.restore(replica, peerState))) {
            "对方即时存档与游戏不兼容"
        }
        if (online && !host && !closed) monitor()
        if (online && host && allowWatch && activity == 0) broadcast(true)
        check(Engine.connect(local, replica, host, epoch, wireless)) {
            "联机核心启动失败"
        }
    }

    fun rumble() = local != 0L && Engine.rumble(local)

    fun save() = if ((ranSolo || sequence > 0) && local != 0L) Engine.dump(local, false) else null

    fun frame(keys: Int, pixels: IntArray, pcm: ShortArray): Int {
        waiting?.let { job ->
            if (!job.isDone) {
                if (!host && members.value.people.isEmpty()) return 0
                val n = Engine.frame(local, keys, 1, pixels, pcm)
                check(n >= 0)
                ranSolo = true
                feed?.update(pixels)
                source?.frame(local, keys, pixels)
                return n
            }
            shareReplay(false)
            job.get()
            waiting = null
            transition?.invoke()
            transition = null
        }
        packet.rewind()
        packet.putInt(sequence).putInt(keys).putInt(digest)
        send(packet.array())
        pastKeys[sequence % 9] = keys
        pastChecks[sequence % 9] = digest
        val target = sequence - inputDelay
        var applied = 0
        if (target >= 0) {
            input.readFully(packet.array())
            packet.rewind()
            val number = packet.int
            val other = packet.int
            check(number == target && other in 0..1023 && packet.int == pastChecks[target % 9]) {
                "联机状态不同步，请确认模拟器版本后重新连接"
            }
            applied = pastKeys[target % 9] or (other shl 10)
        }
        val n = Engine.frame(local, applied, 1, pixels, pcm)
        check(n >= 0) { "联机模拟失败" }
        feed?.update(pixels)
        digest = Engine.checksum(local, sequence % 30 == 0)
        sequence++
        return n
    }
}
