package com.jdjy.flashcast.core

import android.content.Context
import android.net.ConnectivityManager
import android.net.LinkProperties
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.net.wifi.WifiManager
import android.os.Build
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.util.ArrayList
import java.util.HashSet

/** 一张可用的网卡及其 IPv4 地址 */
data class LocalAddress(
    val address: String,
    val network: Network?,
    val isWifi: Boolean,
    val prefixLength: Int = 24,
) {
    val broadcastAddress: String
        get() {
            if (prefixLength !in 1..30) return "255.255.255.255"
            val bytes = inetAddress.address
            for (bit in prefixLength until 32) {
                val i = bit / 8
                bytes[i] = (bytes[i].toInt() or (128 ushr (bit % 8))).toByte()
            }
            return InetAddress.getByAddress(bytes).hostAddress ?: "255.255.255.255"
        }

    val inetAddress: InetAddress
        get() = InetAddress.getByName(address)
}

/**
 * 本机网卡枚举与 IP 工具，对应 PC 版 core/network.py。
 *
 * 只对外暴露"可用于投屏"的 Wi-Fi / 以太网地址，过滤蜂窝、VPN、热点等，
 * 并记住每张网卡对应的 [Network]，供收发 socket 绑定，避免数据走到错误网络。
 */
class NetworkInfo(context: Context) {
    private val appContext = context.applicationContext
    private val connectivity =
        appContext.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager

    private val _addresses = MutableStateFlow<List<LocalAddress>>(emptyList())
    val addresses: StateFlow<List<LocalAddress>> = _addresses

    /** 首选的本机地址（Wi-Fi 优先），无网络时为 null */
    val primary: LocalAddress?
        get() = _addresses.value.firstOrNull()

    private var callback: ConnectivityManager.NetworkCallback? = null

    init {
        refresh()
    }

    fun start() {
        if (callback != null) return
        val cb = object : ConnectivityManager.NetworkCallback() {
            override fun onAvailable(network: Network) = refresh()
            override fun onLost(network: Network) = refresh()
            override fun onLinkPropertiesChanged(network: Network, linkProperties: LinkProperties) = refresh()
        }
        callback = cb
        try {
            connectivity.registerNetworkCallback(
                NetworkRequest.Builder()
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                    .build(),
                cb,
            )
        } catch (_: Exception) {
            // 缺少权限等情况下降级为启动时刷新一次
        }
    }

    fun stop() {
        callback?.let {
            try {
                connectivity.unregisterNetworkCallback(it)
            } catch (_: Exception) {
            }
        }
        callback = null
    }

    fun refresh() {
        _addresses.value = scan()
    }

    /**
     * 设备名称：用于发现应答，让对端显示可读的名字。
     * Android 12+ 的 DEVICE_NAME 需要 READ_DEVICE_NAME 权限（仅系统应用可获得），
     * 普通应用读取会抛出 SecurityException，因此这里直接使用型号名，无需任何权限。
     */
    val deviceName: String by lazy {
        (Build.MODEL ?: "Android").takeIf { it.isNotBlank() } ?: "Android"
    }

    private fun scan(): List<LocalAddress> {
        val result = ArrayList<LocalAddress>()
        val seen = HashSet<String>()

        // 1) 通过 ConnectivityManager 识别每张活跃网络（可同时拿到 Network 句柄用于绑定）
        val active = connectivity.allNetworks
        for (network in active) {
            val caps = connectivity.getNetworkCapabilities(network) ?: continue
            val isWifi = caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)
            val isEthernet = caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
            if (!isWifi && !isEthernet) continue
            if (caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) continue
            val props = connectivity.getLinkProperties(network) ?: continue
            for (addr in props.linkAddresses) {
                val ip = addr.address as? Inet4Address ?: continue
                if (ip.isLoopbackAddress || ip.isLinkLocalAddress) continue
                if (seen.add(ip.hostAddress!!)) {
                    result.add(LocalAddress(ip.hostAddress!!, network, isWifi, addr.prefixLength))
                }
            }
        }

        // 2) 兜底：遍历网卡（部分 ROM 不把 Wi-Fi 报告为带 INTERNET 能力）
        if (result.isEmpty()) {
            try {
                val ifaces = NetworkInterface.getNetworkInterfaces() ?: return emptyList()
                for (iface in ifaces) {
                    try {
                        if (!iface.isUp || iface.isLoopback) continue
                        val name = iface.name.lowercase()
                        if (name.startsWith("rmnet") || name.startsWith("ccmni") ||
                            name.startsWith("tun") || name.startsWith("ppp") ||
                            name.startsWith("dummy") || name.startsWith("vgate")
                        ) {
                            continue
                        }
                        val isWifi = name.startsWith("wlan")
                        for (addr in iface.interfaceAddresses) {
                            val ip = addr.address as? Inet4Address ?: continue
                            if (ip.isLoopbackAddress || ip.isLinkLocalAddress) continue
                            if (seen.add(ip.hostAddress!!)) {
                                result.add(LocalAddress(ip.hostAddress!!, null, isWifi, addr.networkPrefixLength.toInt()))
                            }
                        }
                    } catch (_: Exception) {
                    }
                }
            } catch (_: Exception) {
            }
        }

        // Wi-Fi 优先
        result.sortWith(compareByDescending<LocalAddress> { it.isWifi }.thenBy { it.address })
        return result
    }

    /** 当前 Wi-Fi 是否开着（未连接时投屏必然失败，用于给出明确提示） */
    val isWifiEnabled: Boolean
        get() = try {
            (appContext.getSystemService(Context.WIFI_SERVICE) as WifiManager).isWifiEnabled
        } catch (_: Exception) {
            true
        }

    companion object {
        private const val IPV4_REGEX = """^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$"""

        /** 取地址的前三段，如 192.168.1.20 -> "192.168.1." */
        fun prefixOf(address: String?): String {
            val parts = (address ?: "").split(".")
            return if (parts.size == 4) parts.take(3).joinToString(".") + "." else ""
        }

        /**
         * 把末位数字补全为本机网段 IP；完整 IP 原样返回。与 PC 版 expand_host 一致。
         * 输入非法（如超界 IP）时返回 null。
         */
        fun expandHost(text: String?, localPrefix: String): String? {
            val value = (text ?: "").trim()
            if (value.isEmpty()) return null
            if (Regex("""^\d{1,3}$""").matches(value)) {
                val last = value.toInt()
                if (last > 255) return null
                return if (localPrefix.isNotEmpty()) "$localPrefix$last" else value
            }
            val m = Regex(IPV4_REGEX).find(value) ?: return value
            for (i in 1..4) {
                if ((m.groupValues[i]).toInt() > 255) return null
            }
            return value
        }

        /** 该网段的广播地址，如 192.168.1.255 */
        fun broadcastOf(address: String): String {
            val parts = address.split(".")
            return if (parts.size == 4) "${parts[0]}.${parts[1]}.${parts[2]}.255" else "255.255.255.255"
        }

        fun isSameSubnet(a: String, b: String): Boolean = prefixOf(a) == prefixOf(b)

        /**
         * 判断目标是否是"本机可达的地址"：要么与本机某地址同网段，要么就是本机地址。
         * 用于在用户输入了明显跨网段的 IP 时给出提醒（仅提醒，不阻止）。
         */
        fun looksReachable(target: String, local: List<LocalAddress>): Boolean =
            local.any { it.address == target || isSameSubnet(it.address, target) }

        fun toInetSocketAddress(host: String, port: Int) = InetSocketAddress(InetAddress.getByName(host), port)
    }
}
