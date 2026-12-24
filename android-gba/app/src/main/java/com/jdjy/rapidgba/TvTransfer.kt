package com.jdjy.rapidgba

import java.io.Closeable
import java.net.*
import java.util.UUID
import android.os.SystemClock

// The QR grants one invitation. The TV only connects back to the inviting socket's peer.
internal class TvReceiver(ip: InetAddress) : Closeable {
    private val listener = ServerSocket(0, 2, ip)
    private val token = UUID.randomUUID().toString()
    val code = "rapid-tv://${ip.hostAddress}:${listener.localPort}/$token"

    fun awaitOffer(): String {
        val end = SystemClock.elapsedRealtime() + 180000
        while (true) {
            val left = end - SystemClock.elapsedRealtime()
            if (left <= 0) throw SocketTimeoutException()
            listener.soTimeout = left.toInt()
            listener.accept().use { peer ->
                if (!peer.inetAddress.isSiteLocalAddress) return@use
                peer.soTimeout = 3000
                val request = try { peer.getInputStream().limited(512).decodeToString() }
                    catch (_: Exception) { return@use }
                if (!request.startsWith("$token/")) return@use
                val offer = request.substringAfter('/')
                if (listOf("litegba", "liteapk").any { offer.startsWith("$it://${peer.inetAddress.hostAddress}:") })
                    return offer
            }
        }
    }
    override fun close() = listener.close()
}

private fun tvEndpoint(code: String): Pair<InetSocketAddress, String> {
    val (host, port, token) = Regex("""rapid-tv://([0-9.]+):([0-9]{1,5})/([a-f0-9-]{36})""")
        .matchEntire(code)?.destructured ?: throw ReceiveFailure("电视接收码无效")
    val address = InetAddress.getByAddress(host.split('.').map {
        it.toInt().also { v -> require(v in 0..255) }.toByte()
    }.toByteArray())
    require(address.isSiteLocalAddress && port.toInt() in 1024..65535)
    return InetSocketAddress(address, port.toInt()) to token
}

// Select the interface that reaches this TV, even when both Ethernet and Wi-Fi are active.
internal fun tvSenderAddress(code: String): InetAddress = DatagramSocket().use {
    it.connect(tvEndpoint(code).first)
    it.localAddress
}

internal fun inviteTv(code: String, offer: String) {
    val (endpoint, token) = tvEndpoint(code)
    Socket().use {
        it.connect(endpoint, 5000)
        it.getOutputStream().write("$token/$offer".toByteArray())
        it.shutdownOutput()
    }
}
