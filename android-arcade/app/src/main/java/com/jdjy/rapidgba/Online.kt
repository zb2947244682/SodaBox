package com.jdjy.rapidgba

import java.net.InetSocketAddress
import java.net.Socket
import java.security.KeyStore
import java.security.MessageDigest
import java.security.cert.CertificateFactory
import java.security.cert.X509Certificate
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLSocket
import javax.net.ssl.TrustManagerFactory

internal const val onlineScheme = "litegba-online://"
internal val onlineNumber = Regex("[1-9][0-9]{8}")
internal const val defaultLobby = "tls://8.141.5.105:24443"
private const val publicKeyHash = "127468280f51e2290945d82ce1519c32063e7829dc10e2eb8211488523cb36d4"

// The only trust anchor is the bundled relay certificate. Never use an unverified fallback.
private val relayContext by lazy {
    val certificate = CertificateFactory.getInstance("X.509")
        .generateCertificate(requireNotNull(GbaLink::class.java.getResourceAsStream("/litebox-relay.crt")).use { it.readBytes() }.inputStream())
    val trust = KeyStore.getInstance(KeyStore.getDefaultType()).apply {
        load(null)
        setCertificateEntry("relay", certificate)
    }
    val manager = TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm())
    manager.init(trust)
    SSLContext.getInstance("TLS").apply { init(null, manager.trustManagers, null) }
}

internal fun lobbyUrl(ctx: android.content.Context) =
    ctx.getSharedPreferences("library", 0).getString("lobby", defaultLobby) ?: defaultLobby

internal fun parseLobby(url: String): java.net.URI {
    val u = java.net.URI(url)
    require(u.scheme == "tls" && u.host != null && u.port in 1..65535 && u.userInfo == null &&
        u.query == null && u.path.isEmpty() && (u.fragment == null || Regex("[0-9a-f]{64}").matches(u.fragment)))
    return u
}

private fun checkPin(cert: X509Certificate, pin: String) {
    cert.checkValidity()
    val hash = MessageDigest.getInstance("SHA-256").digest(cert.publicKey.encoded)
    if (hash.joinToString("") { "%02x".format(it) } != pin)
        throw java.security.cert.CertificateException("在线服务器身份验证失败")
}

internal fun openRelay(raw: Socket, url: String = defaultLobby): SSLSocket {
    val u = parseLobby(url)
    val endpoint = u.host
    val pin = u.fragment ?: publicKeyHash
    val context = if (pin == publicKeyHash) relayContext else SSLContext.getInstance("TLS").apply {
        init(null, arrayOf(object : javax.net.ssl.X509TrustManager {
            override fun getAcceptedIssuers() = emptyArray<X509Certificate>()
            override fun checkClientTrusted(chain: Array<X509Certificate>, type: String) {
                throw java.security.cert.CertificateException()
            }
            override fun checkServerTrusted(chain: Array<X509Certificate>, type: String) {
                checkPin(chain.first(), pin)
            }
        }), null)
    }
    raw.tcpNoDelay = true
    raw.connect(InetSocketAddress(endpoint, u.port), 8000)
    raw.soTimeout = 10000
    val socket = context.socketFactory.createSocket(raw, endpoint, u.port, true) as SSLSocket
    socket.enabledProtocols = socket.supportedProtocols.filter { it == "TLSv1.3" || it == "TLSv1.2" }.toTypedArray()
    socket.startHandshake()
    val cert = socket.session.peerCertificates.first() as X509Certificate
    checkPin(cert, pin)
    return socket
}

internal data class LobbyRoom(val id: String, val size: Int, val hash: String, val saves: String,
    val flags: Int, val name: String, val title: String) {
    val solo get() = flags and 16 != 0
    val waitingGame get() = flags and 32 != 0
    var liveCount = 0
    val live get() = liveCount > 0
    val playing get() = flags and 8 != 0
    val locked get() = flags and 1 != 0
    val mode get() = if (flags and 2 != 0) "无线 RFU" else "通信电缆"
    val hasSaves get() = saves.any { it != '0' }
    val invite get() = RoomInvite(id, "", size.toLong(), hash)
}
private fun java.io.DataInputStream.takeExact(n: Int) = ByteArray(n).also { readFully(it) }
internal fun java.io.DataInputStream.roomInfo(id: String): LobbyRoom {
    fun digest() = takeExact(32).joinToString("") { "%02x".format(it) }
    fun text() = takeExact(readUnsignedByte()).decodeToString(throwOnInvalidSequence = true)
    val r = LobbyRoom(id, readInt(), digest(), digest(), readUnsignedByte(), text(), text())
    require(onlineNumber.matches(id) && r.size in 192..33554432 && r.title.toByteArray().size <= 96)
    gameBase(r.name)
    return r
}
internal fun roomPassword(pass: String) = pass.ifEmpty { "----" }.also { require(it.length == 4) }
internal fun lobbyRooms(url: String, id: String = "", pass: String = ""): List<LobbyRoom> =
    Socket().use { raw -> openRelay(raw, url).use { peer ->
        val list = id.isEmpty()
        val request = if (list) "LBL3000000000" else "LBI1$id" + roomPassword(pass)
        peer.getOutputStream().write(request.toByteArray())
        val input = java.io.DataInputStream(peer.getInputStream().buffered())
        val count = input.readUnsignedByte()
        if (!list && count != 1) throw ReceiveFailure("房间已满、忙碌、过期或密码错误。")
        require(count <= 64)
        List(count) { input.roomInfo(if (list) input.takeExact(9).decodeToString() else id).also { if (list) it.liveCount = input.readUnsignedByte() } }
    } }

internal fun hostLobby(peer: Socket, payload: LanPayload, title: String, pass: String, wireless: Boolean, activity: Int) {
    val out = java.io.DataOutputStream(peer.getOutputStream().buffered())
    out.writeBytes("LBR3000000000")
    out.writeInt(payload.size.toInt())
    out.write(payload.checksum.chunked(2).map { it.toInt(16).toByte() }.toByteArray())
    out.write(if (payload.saves.isEmpty()) ByteArray(32) else MessageDigest.getInstance("SHA-256").digest(payload.saves))
    out.writeByte((if (pass.isEmpty()) 0 else 1) + (if (wireless) 2 else 0) + activity)
    fun text(value: String, max: Int) {
        val bytes = value.toByteArray()
        require(bytes.size <= max)
        out.writeByte(bytes.size)
        out.write(bytes)
    }
    text(payload.name, 255)
    text(title, 96)
    out.writeBytes(roomPassword(pass))
    out.flush()
}

// A separate TLS channel carries only the host framebuffer. No game-thread network writes.
internal class LiveFeed(private val url: String, private val id: String, private val key: ByteArray) {
    private val raw = Socket()
    @Volatile private var wanted = false
    @Volatile private var pixels: IntArray? = null
    fun update(frame: IntArray) {
        if (wanted) { pixels = frame.copyOf(); wanted = false }
    }
    fun stop() { runCatching { raw.close() } }
    fun start() = kotlin.concurrent.thread(name = "GBA live", isDaemon = true) {
        try {
            openRelay(raw, url).use { peer ->
                val out = java.io.DataOutputStream(peer.getOutputStream())
                val input = java.io.DataInputStream(peer.getInputStream())
                out.writeBytes("LBP2$id")
                out.write(key)
                check(input.readUnsignedByte() == 1)
                val bitmap = android.graphics.Bitmap.createBitmap(240, 160, android.graphics.Bitmap.Config.ARGB_8888)
                val buffer = java.io.ByteArrayOutputStream()
                while (!raw.isClosed) {
                    if (input.readUnsignedByte() == 0) continue
                    wanted = true
                    repeat(25) { if (wanted) Thread.sleep(2) }
                    val frame = pixels
                    buffer.reset()
                    if (frame != null) {
                        bitmap.setPixels(frame, 0, 240, 0, 0, 240, 160)
                        bitmap.compress(android.graphics.Bitmap.CompressFormat.JPEG, 76, buffer)
                    }
                    out.writeInt(buffer.size())
                    buffer.writeTo(out)
                }
            }
        } catch (_: Exception) {
            // Spectator failure must not end the game.
        } finally { stop() }
    }
}

internal fun watchGame(raw: Socket, url: String, id: String, pass: String, target: Int = 0, show: (android.graphics.Bitmap) -> Unit) {
    openRelay(raw, url).use { peer ->
        val out = peer.getOutputStream()
        out.write(("LBW2$id" + roomPassword(pass)).toByteArray() + java.nio.ByteBuffer.allocate(4).putInt(target).array())
        val input = java.io.DataInputStream(peer.getInputStream().buffered())
        check(input.readUnsignedByte() == 1)
        while (!raw.isClosed) {
            val count = input.readInt()
            require(count in 1..65536)
            val bytes = input.takeExact(count)
            val opts = android.graphics.BitmapFactory.Options().apply { inJustDecodeBounds = true }
            android.graphics.BitmapFactory.decodeByteArray(bytes, 0, count, opts)
            require(opts.outWidth == 240 && opts.outHeight == 160)
            show(requireNotNull(android.graphics.BitmapFactory.decodeByteArray(bytes, 0, count)))
            out.write(1)
        }
    }
}

internal data class RoomPerson(val id: Int, val state: Int, val ticket: Int) {
    val live get() = state and 128 != 0
    val name get() = if (id == 0) "房主" else "玩家 $id"
    val status get() = listOf("等待", "自己玩", "联机中", "观看中", "在房间")[state and 127] +
        (if (live) " · 直播中" else "") + (if (ticket != 0) " · 邀请中" else "")
}
internal data class Roster(val me: Int = 0, val people: List<RoomPerson> = emptyList()) {
    val paired get() = people.firstOrNull()?.state?.and(127) == 2
    val invited get() = people.any { it.id == me && it.ticket != 0 }
}
internal fun java.io.DataInputStream.roster(): Roster {
    val count = readUnsignedByte()
    require(count in 1..25)
    return Roster(readInt(), List(count) {
        RoomPerson(readInt(), readUnsignedByte().also { require((it and 127) <= 4) }, readInt())
    })
}
internal fun inspectRoom(raw: Socket, url: String, id: String, pass: String, display: (Roster) -> Unit) {
    openRelay(raw, url).use { peer ->
        val out = peer.getOutputStream()
        out.write(("LBT1$id" + roomPassword(pass)).toByteArray())
        val input = java.io.DataInputStream(peer.getInputStream())
        while (!raw.isClosed) {
            check(input.readUnsignedByte() == 4)
            display(input.roster())
            out.write(1)
        }
    }
}
