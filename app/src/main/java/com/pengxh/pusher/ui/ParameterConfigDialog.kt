package com.pengxh.pusher.ui

import android.app.Dialog
import android.content.Context
import android.os.Build
import android.os.Bundle
import android.util.Log
import androidx.appcompat.app.AlertDialog
import com.pengxh.kt.lite.extensions.binding
import com.pengxh.kt.lite.extensions.initDialogLayoutParams
import com.pengxh.kt.lite.extensions.show
import com.pengxh.kt.lite.extensions.toJson
import com.pengxh.kt.lite.utils.SaveKeyValues
import com.pengxh.media.utils.SipParameter
import com.pengxh.pusher.R
import com.pengxh.pusher.databinding.DialogGbConfigBinding
import java.security.MessageDigest

/**
 * SIP参数配置对话框，继承 [AlertDialog] 实现，配置完成后通过 [onConfirm] 回调返回配置结果
 *
 * @param context          上下文（Activity）
 * @param currentParameter 当前SIP参数，用于回显；为空表示首次配置
 * @param onConfirm        点击确定后的回调，参数为配置好的 [SipParameter]
 */
class ParameterConfigDialog(
    context: Context,
    private val currentParameter: SipParameter?,
    private val onConfirm: (SipParameter) -> Unit
) : Dialog(context) {

    private val kTag = "ParameterConfigDialog"
    private val binding: DialogGbConfigBinding by binding()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        this.initDialogLayoutParams(0.85f)
        setCancelable(false)

        binding.toolbar.setOnMenuItemClickListener { menuItem ->
            when (menuItem.itemId) {
                R.id.menu_close_dialog -> dismiss()
            }
            true
        }

        currentParameter?.let { parameter ->
            binding.serverIpView.setText(parameter.serverHost)
            binding.serverPortView.setText(parameter.serverPort.toString())
            binding.serverIdView.setText(parameter.serverCode)
            binding.domainIdView.setText(parameter.serverDomain)
            binding.deviceIdView.setText(parameter.deviceCode)
            binding.deviceNameView.setText(parameter.deviceName)
            binding.passwordView.setText(parameter.password)
            binding.longitudeView.setText(parameter.longitude.toString())
            binding.latitudeView.setText(parameter.latitude.toString())
        }

        binding.cancelButton.setOnClickListener {
            dismiss()
        }

        binding.confirmButton.setOnClickListener {
            val serverIp = binding.serverIpView.text.toString()
            val port = binding.serverPortView.text.toString()
            val serverId = binding.serverIdView.text.toString()
            val domainId = binding.domainIdView.text.toString()
            val deviceId = binding.deviceIdView.text.toString()
            val deviceName = binding.deviceNameView.text.toString()
            val password = binding.passwordView.text.toString()
            val longitude = binding.longitudeView.text.toString()
            val latitude = binding.latitudeView.text.toString()

            val parameter = SipParameter(
                "",
                serverIp,
                port.toInt(),
                serverId,
                domainId,
                deviceId,
                generateSerialNumber(),
                deviceName,
                password,
                longitude.toDouble(),
                latitude.toDouble()
            )
            SaveKeyValues.putString("sip_parameter", parameter.toJson())

            dismiss()
            "配置成功".show(context)

            onConfirm(parameter)
        }
    }

    private fun generateSerialNumber(): String {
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
        val serialNumber = hashBytes.joinToString("") { "%02x".format(it) }
        Log.d(kTag, "SerialNumber: $serialNumber")
        return serialNumber
    }
}
