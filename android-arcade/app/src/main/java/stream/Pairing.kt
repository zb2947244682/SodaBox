package com.jdjy.stream

import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import com.jdjy.rapidgba.lanIp
import java.io.*
import java.net.*
import java.security.*
import java.security.cert.CertificateException
import java.security.cert.X509Certificate
import javax.net.ssl.*

private const val ALIAS = "soda-local-display-v2"
private const val PREFIX = "soda-play:1:"
private const val MAGIC = 0x53445031
private fun token(bytes:ByteArray) = Base64.encodeToString(bytes, Base64.URL_SAFE or Base64.NO_WRAP or Base64.NO_PADDING)
private fun fingerprint(cert:X509Certificate) = token(MessageDigest.getInstance("SHA-256").digest(cert.encoded))

internal class Offer: Closeable {
    private val secret = token(ByteArray(24).also { SecureRandom().nextBytes(it) })
    private val server: SSLServerSocket
    val code: String
    @Volatile private var pending: Socket? = null

    init {
        val ip = lanIp()
        val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        if (!store.containsAlias(ALIAS)) {
            KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC,"AndroidKeyStore").apply {
                initialize(KeyGenParameterSpec.Builder(ALIAS,KeyProperties.PURPOSE_SIGN or KeyProperties.PURPOSE_VERIFY)
                    // Android 7 Conscrypt supplies the TLS transcript digest to the EC key.
                    .setDigests(KeyProperties.DIGEST_NONE, KeyProperties.DIGEST_SHA256, KeyProperties.DIGEST_SHA384, KeyProperties.DIGEST_SHA512).build())
            }.generateKeyPair()
        }
        val cert = store.getCertificate(ALIAS) as X509Certificate
        val key = store.getKey(ALIAS,null) as PrivateKey
        val manager = object : X509ExtendedKeyManager() {
            override fun chooseServerAlias(type:String, issuers:Array<out Principal>?, socket:Socket?) =
                if (type.startsWith("EC")) ALIAS else null
            override fun getServerAliases(type:String, issuers:Array<out Principal>?) = arrayOf(ALIAS)
            override fun getCertificateChain(alias:String) = arrayOf(cert)
            override fun getPrivateKey(alias:String) = key
            override fun getClientAliases(type:String, issuers:Array<out Principal>?):Array<String>? = null
            override fun chooseClientAlias(types:Array<out String>?, issuers:Array<out Principal>?, socket:Socket?):String? = null
        }
        val tls = SSLContext.getInstance("TLS").apply { init(arrayOf(manager), null, null) }
        server = tls.serverSocketFactory.createServerSocket(0,2,ip) as SSLServerSocket
        server.enabledProtocols = arrayOf("TLSv1.2")
        code = PREFIX + listOf(ip.hostAddress,server.localPort, fingerprint(cert),secret).joinToString(":")
    }

    fun accept():Pair<SSLSocket,String> {
        val deadline = android.os.SystemClock.elapsedRealtime() + 120000
        while (!server.isClosed) {
            val remaining = deadline - android.os.SystemClock.elapsedRealtime()
            if (remaining <= 0) break
            server.soTimeout = remaining.toInt()
            val peer = server.accept() as SSLSocket
            pending = peer
            try {
                check(!server.isClosed)
                peer.soTimeout = 5000
                peer.tcpNoDelay = true
                peer.startHandshake()
                val input = DataInputStream(peer.inputStream)
                check(input.readInt()==MAGIC && MessageDigest.isEqual(input.readUTF().toByteArray(),secret.toByteArray()))
                val system = input.readUTF()
                check(system in listOf("gba","nds","psp","ps2","ps3","nes","sfc","psx"))
                check(android.os.SystemClock.elapsedRealtime() < deadline)
                DataOutputStream(peer.outputStream).apply { writeInt(MAGIC); flush() }
                pending = null
                return peer to system
            } catch (_:Exception) { runCatching { peer.close() } }
        }
        throw SocketTimeoutException()
    }

    override fun close() {
        runCatching { server.close() }
        runCatching { pending?.close() }
    }
}

internal data class DisplayOffer(val ip: Inet4Address, val port: Int, val fingerprint: String, val secret: String)

internal fun parseDisplayOffer(code:String): DisplayOffer {
    require(code.startsWith(PREFIX) && code.length < 200)
    val parts = code.removePrefix(PREFIX).split(':')
    require(parts.size == 4 && parts[0].matches(Regex("""[0-9]{1,3}(\.[0-9]{1,3}){3}""")))
    val ip = InetAddress.getByName(parts[0])
    require(ip is Inet4Address && ip.isSiteLocalAddress && ip.hostAddress==parts[0])
    val port = parts[1].toInt()
    require(port in 1024..65535 && parts[2].length==43 && parts[3].length==32)
    require(parts.drop(2).all { it.matches(Regex("[A-Za-z0-9_-]+")) })
    return DisplayOffer(ip, port, parts[2], parts[3])
}

internal fun connectDisplay(code:String, system:String): SSLSocket {
    val (ip, port, expected, secret) = parseDisplayOffer(code)
    // Only this connection trusts the specific certificate scanned on the receiving device.
    val pin = object:X509TrustManager {
        override fun getAcceptedIssuers() = emptyArray<X509Certificate>()
        override fun checkClientTrusted(chain:Array<out X509Certificate>, auth:String) { throw CertificateException() }
        override fun checkServerTrusted(chain:Array<out X509Certificate>, auth:String) {
            if (chain.isEmpty() || fingerprint(chain.first()) != expected) throw CertificateException()
        }
    }
    val tls = SSLContext.getInstance("TLS").apply { init(null,arrayOf(pin),null) }
    val peer = tls.socketFactory.createSocket() as SSLSocket
    try {
        peer.enabledProtocols = arrayOf("TLSv1.2")
        peer.soTimeout = 5000
        peer.tcpNoDelay = true
        peer.connect(InetSocketAddress(ip,port),4500)
        peer.startHandshake()
        DataOutputStream(peer.outputStream).apply {
            writeInt(MAGIC); writeUTF(secret); writeUTF(system); flush()
        }
        check(DataInputStream(peer.inputStream).readInt() == MAGIC)
        return peer
    } catch (e:Exception) { runCatching { peer.close() }; throw e }
}
