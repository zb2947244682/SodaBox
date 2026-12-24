package com.jdjy.litebox

import java.io.*
import java.net.*
import java.security.SecureRandom
import javax.crypto.Cipher
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec
import kotlinx.coroutines.*

internal class FileTicket(code: String) {
    private val fields = code.split('|')
    private fun decode(value: String): ByteArray {
        require(value.length % 2 == 0 && value.matches(Regex("[0-9a-f]+")))
        return value.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
    }
    val address: InetAddress
    val port: Int
    val download: Boolean
    val name: String
    private val key: SecretKeySpec
    init {
        require(code.length <= 360 && fields.size in 5..6 && fields[0] == "SFILE1")
        val parts = fields[1].split('.')
        require(parts.size == 4 && parts.all { it.matches(Regex("[0-9]{1,3}")) && it.toInt() <= 255 })
        address = InetAddress.getByAddress(parts.map { it.toInt().toByte() }.toByteArray())
        require(address.isSiteLocalAddress)
        port = fields[2].toInt()
        require(port in 1024..65535 && fields[3] in listOf("D","U") && fields[4].length == 64)
        download = fields[3] == "D"
        key = SecretKeySpec(decode(fields[4]),"AES")
        name = fields.getOrNull(5)?.let { decode(it).decodeToString() }
            ?.takeIf { it.length in 1..120 && !it.startsWith('.') && it.none { c -> c in "/\\:" || c.isISOControl() } }
            ?: "汽水接收.bin"
    }

    suspend fun exchange(socket: Socket, source: InputStream?, target: OutputStream?,
                         progress: (Long) -> Unit) = withContext(Dispatchers.IO) {
        require(if (download) target != null && source == null else source != null && target == null)
        socket.soTimeout = 15000
        socket.connect(InetSocketAddress(address,port),8000)
        val input = DataInputStream(BufferedInputStream(socket.getInputStream()))
        val output = DataOutputStream(BufferedOutputStream(socket.getOutputStream()))
        val nonce = ByteArray(12).also { SecureRandom().nextBytes(it) }
        output.write(nonce,0,8)
        var counter = 0
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        fun packet(data: ByteArray? = null): ByteArray {
            ensureActive()
            val send = data != null
            require(counter < Int.MAX_VALUE)
            java.nio.ByteBuffer.wrap(nonce).putInt(8, counter++ or if (send) 0 else Int.MIN_VALUE)
            cipher.init(if(send) Cipher.ENCRYPT_MODE else Cipher.DECRYPT_MODE, key, GCMParameterSpec(128,nonce))
            if (data != null) {
                output.writeInt(data.size)
                output.write(cipher.doFinal(data))
                output.flush()
                return data
            }
            val n = input.readInt()
            require(n in 1..65537)
            return cipher.doFinal(ByteArray(n + 16).also { input.readFully(it) })
        }
        packet(fields[3].toByteArray())
        check(packet().contentEquals(byteArrayOf(89)))
        var total = 0L
        fun count(n: Int) {
            total += n
            require(total <= (16L shl 30)) { "单个文件不能超过 16 GiB" }
            progress(total)
        }
        if (download) {
            while (true) {
                val part = packet()
                if (part.contentEquals(byteArrayOf(0))) break
                require(part.size > 1 && part[0] == 1.toByte())
                count(part.size - 1)
                target!!.write(part,1,part.size-1)
            }
            target!!.flush()
            packet(byteArrayOf(75))
        } else {
            val buf = ByteArray(65537)
            buf[0] = 1
            while (true) {
                val n = source!!.read(buf,1,65536)
                if (n < 0) break
                if (n == 0) continue
                count(n)
                packet(buf.copyOf(n+1))
            }
            packet(byteArrayOf(0))
            check(packet().contentEquals(byteArrayOf(75)))
        }
        total
    }
}
