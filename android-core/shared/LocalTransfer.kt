package com.jdjy.litebox

import android.content.Context
import android.net.Uri
import android.os.SystemClock
import java.io.*
import java.net.*
import java.security.MessageDigest
import java.security.SecureRandom
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

internal fun lanIp(): InetAddress = NetworkInterface.getNetworkInterfaces().toList()
    .filter { it.isUp }.sortedBy { !it.name.startsWith("wlan") }
    .flatMap { it.inetAddresses.toList() }
    .firstOrNull { it is Inet4Address && it.isSiteLocalAddress }
    ?: error("请先连接局域网 Wi-Fi")

private fun ByteArray.hex() = joinToString("") { "%02x".format(it) }
internal fun ByteArray.checksum() = MessageDigest.getInstance("SHA-256").digest(this).hex()

internal enum class SendKind(val label: String) {
    APP("发送本应用"), ROM("仅 ROM"), BOTH("ROM 和存档"), SAVES("仅存档"), VIDEO("发送录像")
}

internal data class SendRequest(val kind: SendKind, val file: Cartridge? = null)

internal class LanPayload(
    val scheme: String, val name: String, val size: Long, val checksum: String,
    val saves: ByteArray = byteArrayOf(), val onlySaves: Boolean = false,
    val source: () -> InputStream
)

internal fun gameBase(name: String): String {
    require(name.endsWith(".gba", true))
    val base = name.dropLast(4)
    require(base.isNotBlank() && base != "." && base != ".." &&
        base.none { it == '/' || it == '\\' || it.isISOControl() })
    return base
}


internal suspend fun mediaPayload(ctx: Context, request: SendRequest, nds: Boolean = false): LanPayload {
    val file = request.file
    val resolver = ctx.contentResolver
    val name: String
    val source: () -> InputStream
    if (file == null) {
        require(request.kind == SendKind.APP)
        val info = ctx.applicationInfo
        if (!info.splitSourceDirs.isNullOrEmpty()) throw ReceiveFailure("当前为拆分安装包，请使用完整 APK 分享。")
        name = info.loadLabel(ctx.packageManager).toString() + ".apk"
        source = { FileInputStream(info.sourceDir) }
    } else {
        name = file.name
        source = { requireNotNull(resolver.openInputStream(file.uri)) }
    }
    val sha = MessageDigest.getInstance("SHA-256")
    val buffer = ByteArray(65536)
    var size = 0L
    source().use { input ->
        while (true) {
            currentCoroutineContext().ensureActive()
            val n = input.read(buffer)
            if (n < 0) break
            size += n
            sha.update(buffer, 0, n)
        }
    }
    require(size in 1L..(if (file == null) 1073741824L else MAX_MOVIE))
    return LanPayload(if (file == null) "liteapk" else if (nds) "ndsvid" else "litevideo", name, size, sha.digest().hex(), source = source)
}

// One authenticated request per QR. Closing the dialog or the room also interrupts blocked I/O.
internal class LanSender(private val payload: LanPayload, ip: InetAddress, private val room: Boolean = false) : Closeable {
    private val token = ByteArray(16).also { SecureRandom().nextBytes(it) }.hex()
    private val server = ServerSocket(0, 2, ip)
    @Volatile private var peer: Socket? = null
    private val expires = SystemClock.elapsedRealtime() + 180000L
    val code = buildString {
        append(payload.scheme).append("://").append(ip.hostAddress).append(':').append(server.localPort)
        append('/').append(token).append('/').append(payload.checksum)
        if (payload.saves.isNotEmpty()) {
            append(if (payload.onlySaves) "/saves/" else "/both/").append(payload.saves.checksum())
        }
    }

    override fun close() {
        runCatching { server.close() }
        runCatching { peer?.close() }
    }

    fun serve(onStart: () -> Unit = {}) {
        while (true) {
            val time = expires - SystemClock.elapsedRealtime()
            if (time <= 0) throw SocketTimeoutException()
            server.soTimeout = time.toInt()
            server.accept().use { socket ->
                peer = socket
                if (server.isClosed) return
                if (!socket.inetAddress.isSiteLocalAddress) return@use
                socket.soTimeout = 3500
                val input = DataInputStream(socket.getInputStream())
                val skip = try {
                    val request = ByteArray(32)
                    input.readFully(request)
                    if (!MessageDigest.isEqual(request, token.toByteArray())) return@use
                    if (room) when (input.read()) {
                        0 -> false
                        1 -> if (payload.saves.isEmpty()) return@use else true
                        else -> return@use
                    } else payload.onlySaves
                } catch (_: IOException) { return@use }
                server.close()
                onStart()
                val output = DataOutputStream(socket.getOutputStream().buffered(65536))
                val name = payload.name.toByteArray()
                output.writeInt(name.size)
                if (payload.scheme in listOf("litevideo","ndsvid")) output.writeLong(payload.size)
                else output.writeInt(if (skip) 0 else payload.size.toInt())
                output.write(name)
                if (!skip) payload.source().use { check(it.copyTo(output, 65536) == payload.size) }
                if (payload.saves.isNotEmpty()) {
                    output.writeInt(payload.saves.size)
                    output.write(payload.saves)
                }
                output.flush()
                socket.soTimeout = 120000
                check(input.read() == 1)
                return
            }
        }
    }
}

private const val MAX_MOVIE = 8L * 1024 * 1024 * 1024

internal suspend fun receiveMovie(ctx: Context, tree: Uri, code: String, nds: Boolean = false, progress: (String) -> Unit = {}): String {
    val (ip, port, token, checksum) = Regex("""litevideo://(\d{1,3}(?:\.\d{1,3}){3}):(\d{1,5})/([a-f0-9]{32})/([a-f0-9]{64})""")
        .matchEntire(code)?.destructured ?: throw ReceiveFailure("录像码无效。")
    val address = InetAddress.getByAddress(ip.split('.').map { it.toInt().also { v -> require(v in 0..255) }.toByte() }.toByteArray())
    require(address.isSiteLocalAddress && port.toInt() in 1024..65535)
    return Socket().use { socket ->
        socket.connect(InetSocketAddress(address, port.toInt()), 10000)
        socket.soTimeout = 30000
        socket.getOutputStream().write(token.toByteArray())
        val input = DataInputStream(socket.getInputStream().buffered())
        val length = input.readInt()
        val size = input.readLong()
        require(length in 1..255 && size in 12L..MAX_MOVIE)
        val name = ByteArray(length).also { input.readFully(it) }.decodeToString(throwOnInvalidSequence = true)
        val base = gameBase(requireNotNull(moviePattern.matchEntire(name)).groupValues[1] + ".gba")
        require(':' !in base)
        if (size > ctx.cacheDir.usableSpace) throw ReceiveFailure("缓存空间不足，无法接收录像。")
        val temp = File.createTempFile("received-", ".mp4", ctx.cacheDir)
        try {
            val sha = MessageDigest.getInstance("SHA-256")
            val buffer = ByteArray(65536)
            val start = SystemClock.elapsedRealtime()
            val meter = com.jdjy.updates.TransferMeter(size, "正在接收", "正在校验", progress)
            meter.report(0)
            temp.outputStream().use { output ->
                var left = size
                while (left > 0) {
                    currentCoroutineContext().ensureActive()
                    check(SystemClock.elapsedRealtime() - start < 3600000L)
                    val n = input.read(buffer, 0, minOf(left, buffer.size.toLong()).toInt())
                    check(n > 0)
                    output.write(buffer, 0, n)
                    sha.update(buffer, 0, n)
                    left -= n
                    meter.report(size - left)
                }
            }
            if (sha.digest().hex() != checksum) throw ReceiveFailure("录像校验失败。")
            RandomAccessFile(temp, "r").use { it.seek(4); require(it.readInt() == 0x66747970) }
            val folder = GameFolder(ctx.contentResolver, tree, base, nds)
            val stem = name.removeSuffix(".mp4").replace(Regex(""" \(\d+\)$"""), "")
            var target = name
            var index = 1
            while (folder.find(target) != null) target = "$stem (" + index++ + ").mp4"
            folder.exportMovie(ctx, temp, target)
            runCatching { socket.getOutputStream().write(1) }
            target
        } finally { temp.delete() }
    }
}

// Only a scan initiated from the APK action can reach this receiver.
