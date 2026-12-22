package com.pengxh.media.utils

import android.os.Build
import java.security.MessageDigest

internal object DeviceId {
    fun serialNumber(): String {
        val hardwareInfo = StringBuilder()

        // 添加基础硬件信息
        hardwareInfo.append(Build.BOARD)
        hardwareInfo.append(Build.BRAND)
        hardwareInfo.append(Build.DEVICE)
        hardwareInfo.append(Build.MODEL)
        hardwareInfo.append(Build.PRODUCT)

        // 添加系统属性
        hardwareInfo.append(Build.FINGERPRINT)
        hardwareInfo.append(Build.HARDWARE)

        // 生成MD5哈希作为设备序列号
        val md5 = MessageDigest.getInstance("MD5")
        val hashBytes = md5.digest(hardwareInfo.toString().toByteArray())
        return hashBytes.joinToString("") { "%02x".format(it) }
    }
}