package com.pengxh.media.utils

import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetSocketAddress
import java.net.NetworkInterface

internal object NetworkHelper {
    /**
     * 获取本地设备的 IPv4 地址
     * @param serverHost SIP 服务器地址
     * @param serverPort SIP 服务器端口
     * @return 本地设备的 IPv4 地址，如果无法获取则返回 null
     */
    fun tryGetLocalHost(serverHost: String? = null, serverPort: Int? = null): String? {
        return findRouteLocalHost(serverHost, serverPort) ?: findFirstIpv4()
    }

    /**
     * 通过 UDP connect 获取到 SIP 服务器的实际出站源地址（UDP connect 不发包，只完成路由选择）
     */
    private fun findRouteLocalHost(serverHost: String?, serverPort: Int?): String? {
        if (serverHost.isNullOrBlank() || serverPort == null || serverPort !in 1..65535) {
            return null
        }
        return try {
            DatagramSocket().use { socket ->
                socket.connect(InetSocketAddress(serverHost, serverPort))
                (socket.localAddress as? Inet4Address)?.hostAddress
            }
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    private fun findFirstIpv4(): String? {
        try {
            val en = NetworkInterface.getNetworkInterfaces()
            while (en.hasMoreElements()) {
                val net = en.nextElement()
                val address = net.inetAddresses
                while (address.hasMoreElements()) {
                    val inetAddress = address.nextElement()
                    if (!inetAddress.isLoopbackAddress && inetAddress is Inet4Address) {
                        return inetAddress.hostAddress
                    }
                }
            }
        } catch (e: Exception) {
            e.printStackTrace()
            return null
        }
        return null
    }
}