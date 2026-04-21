package com.pengxh.pusher.utils

import android.util.Log
import java.net.Inet4Address
import java.net.NetworkInterface

object NetworkHelper {
    private const val kTag = "NetworkHelper"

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
            Log.e(kTag, "initEvent: ", e)
            return null
        }
        return null
    }
}