package com.pengxh.media.sip

import androidx.annotation.Keep

/**
 * SIP注册参数对象
 * @param localHost         本地IP，注册时自动解析，无需填写
 * @param serverHost        SIP服务器IP
 * @param serverPort        SIP服务器端口
 * @param serverCode        SIP服务器账号
 * @param serverDomain      SIP服务器域
 * @param deviceCode        设备账号
 * @param serialNumber      设备序列号，注册时自动解析，无需填写
 * @param deviceName        设备名称
 * @param password          密码
 * @param longitude         经度
 * @param latitude          纬度
 */
@Keep
data class SipParameter(
    var localHost: String,
    var serverHost: String,
    var serverPort: Int,
    var serverCode: String,
    var serverDomain: String,
    var deviceCode: String,
    var serialNumber: String,
    var deviceName: String,
    var password: String,
    var longitude: Double,
    var latitude: Double
)
