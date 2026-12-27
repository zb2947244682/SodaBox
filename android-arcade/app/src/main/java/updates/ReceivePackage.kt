package com.jdjy.updates

import android.os.SystemClock
import java.io.DataInputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.security.MessageDigest
import java.util.Locale
import kotlinx.coroutines.*

internal fun quantity(bytes: Long) = when {
    bytes >= 1048576 -> String.format(Locale.ROOT, "%.2f MiB", bytes / 1048576.0)
    bytes >= 1024 -> String.format(Locale.ROOT, "%.1f KiB", bytes / 1024.0)
    else -> "$bytes B"
}

internal class TransferMeter(
    private val size: Long, private val phase: String, private val finalPhase: String,
    private val progress: (String) -> Unit
) {
    private var sampled = SystemClock.elapsedRealtime()
    private var previous = 0L

    suspend fun report(done: Long) {
        val now = SystemClock.elapsedRealtime()
        if (done in 1 until size && now - sampled < 200) return
        val speed = (done - previous) * 1000L / (now - sampled).coerceAtLeast(1)
        val label = if (done == size) finalPhase else phase
        val status = "$label  ${done * 100L / size}%\n${quantity(done)} / ${quantity(size)} · ${quantity(speed)}/s"
        withContext(Dispatchers.Main.immediate) { progress(status) }
        sampled = now
        previous = done
    }
}

internal suspend fun receivePackage(ctx: android.content.Context, code: String, progress: (String) -> Unit, failure: (String) -> Exception): Pair<java.io.File, String> {
    val pattern = Regex("""liteapk://(\d{1,3}(?:\.\d{1,3}){3}):(\d{1,5})/([a-f0-9]{32})/([a-f0-9]{64})""")
    val (ip, port, token, checksum) = pattern.matchEntire(code.trim())?.destructured
        ?: throw failure("请扫描电脑或手机的 APK 分享码。")
    val address = InetAddress.getByAddress(ip.split('.').map {
        it.toInt().also { v -> require(v in 0..255) }.toByte()
    }.toByteArray())
    require(address.isSiteLocalAddress && port.toInt() in 1024..65535)
    val folder = java.io.File(ctx.cacheDir, "received-apks")
    check(folder.mkdirs() || folder.isDirectory)
    folder.listFiles()?.filter { System.currentTimeMillis() - it.lastModified() > 86400000L }?.forEach { it.delete() }
    return Socket().use { socket ->
        socket.connect(InetSocketAddress(address, port.toInt()), 10000)
        socket.soTimeout = 15000
        socket.getOutputStream().write(token.toByteArray())
        val input = DataInputStream(socket.getInputStream().buffered())
        val length = input.readInt()
        val size = input.readInt()
        require(length in 1..1024 && size in 192..1073741824)
        if (size > folder.usableSpace) throw failure("可用空间不足，无法接收 APK。")
        val name = ByteArray(length).also { input.readFully(it) }.decodeToString(throwOnInvalidSequence = true)
        require(name.endsWith(".apk", true) && name.none { it.isISOControl() || it in "/\\" || it in '\u202a'..'\u202e' })
        val file = java.io.File.createTempFile("install-", ".apk", folder)
        try {
            val sha = MessageDigest.getInstance("SHA-256")
            val buffer = ByteArray(65536)
            val start = android.os.SystemClock.elapsedRealtime()
            val meter = TransferMeter(size.toLong(), "正在接收 APK", "正在校验 APK", progress)
            meter.report(0)
            file.outputStream().use { output ->
                var left = size
                while (left > 0) {
                    currentCoroutineContext().ensureActive()
                    check(android.os.SystemClock.elapsedRealtime() - start < 600000L)
                    val n = input.read(buffer, 0, minOf(buffer.size, left))
                    check(n > 0)
                    output.write(buffer, 0, n)
                    sha.update(buffer, 0, n)
                    left -= n
                    meter.report((size - left).toLong())
                }
            }
            val receivedAt = SystemClock.elapsedRealtime()
            if (sha.digest().joinToString("") { "%02x".format(it) } != checksum)
                throw failure("APK 校验失败，请重新扫码。")
            @Suppress("DEPRECATION")
            val info = ctx.packageManager.getPackageArchiveInfo(file.path, 0)
                ?: throw failure("无法识别安装包，请选择完整的 APK。")
            socket.getOutputStream().write(1)
            val elapsed = (receivedAt - start).coerceAtLeast(1)
            val summary = "已接收 100% · ${quantity(size.toLong())} · 平均 ${quantity(size * 1000L / elapsed)}/s"
            file to "$name\n${info.packageName} · ${info.versionName.orEmpty()}\n$summary"
        } catch (e: Exception) {
            file.delete()
            throw e
        }
    }
}
