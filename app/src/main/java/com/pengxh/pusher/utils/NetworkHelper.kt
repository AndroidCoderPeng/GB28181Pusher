package com.pengxh.pusher.utils

import java.net.Inet4Address
import java.net.NetworkInterface

object NetworkHelper {
    fun findLocalHost(): String? {
        try {
            val en = NetworkInterface.getNetworkInterfaces()
            while (en.hasMoreElements()) {
                val net = en.nextElement()
                val enumIpAddr = net.inetAddresses
                while (enumIpAddr.hasMoreElements()) {
                    val inetAddress = enumIpAddr.nextElement()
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