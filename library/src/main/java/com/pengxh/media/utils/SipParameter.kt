package com.pengxh.media.utils

/**
 * SIP注册参数对象
 * @param localHost         本地IP
 * @param serverHost        SIP服务器IP
 * @param serverPort        SIP服务器端口
 * @param serverCode        SIP服务器账号
 * @param serverDomain      SIP服务器域
 * @param deviceCode        设备账号
 * @param serialNumber      设备序列号
 * @param deviceName        设备名称
 * @param password          密码
 * @param longitude         经度
 * @param latitude          纬度
 */
data class SipParameter(
    val localHost: String,
    val serverHost: String,
    val serverPort: Int,
    val serverCode: String,
    val serverDomain: String,
    val deviceCode: String,
    val serialNumber: String,
    val deviceName: String,
    val password: String,
    val longitude: Double,
    val latitude: Double
)
