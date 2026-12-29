package com.pengxh.pusher

import android.Manifest
import android.content.res.ColorStateList
import android.graphics.Color
import android.hardware.camera2.CameraCharacteristics
import android.media.MediaFormat
import android.net.ConnectivityManager
import android.net.LinkProperties
import android.net.Network
import android.net.NetworkCapabilities
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.View
import androidx.core.graphics.toColorInt
import androidx.lifecycle.lifecycleScope
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import com.google.gson.Gson
import com.google.gson.reflect.TypeToken
import com.pengxh.encoder.audio.AudioCodecType
import com.pengxh.encoder.audio.AudioEncoderConfig
import com.pengxh.encoder.audio.AudioPipeline
import com.pengxh.encoder.audio.EncodedAudioCallback
import com.pengxh.encoder.video.FrameDataCallback
import com.pengxh.encoder.video.VideoCodecType
import com.pengxh.encoder.video.VideoEncoder
import com.pengxh.encoder.video.VideoEncoderConfig
import com.pengxh.encoder.video.gl.WatermarkController
import com.pengxh.encoder.video.gl.WatermarkFilter
import com.pengxh.kt.lite.base.KotlinBaseActivity
import com.pengxh.kt.lite.extensions.show
import com.pengxh.kt.lite.extensions.toJson
import com.pengxh.kt.lite.utils.SaveKeyValues
import com.pengxh.media.GB28181Pusher
import com.pengxh.media.audio.IntercomPlayer
import com.pengxh.media.muxer.MP4Wrapper
import com.pengxh.media.session.SessionCoordinator
import com.pengxh.media.session.SessionEffect
import com.pengxh.media.sip.SipEventCallback
import com.pengxh.media.sip.SipParameter
import com.pengxh.pusher.databinding.ActivityMainBinding
import com.pengxh.pusher.databinding.DialogGbConfigBinding
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import pub.devrel.easypermissions.EasyPermissions
import java.io.File
import java.nio.ByteBuffer
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

class MainActivity : KotlinBaseActivity<ActivityMainBinding>(),
    EasyPermissions.PermissionCallbacks {

    private companion object {
        const val REQUEST_PERMISSION_CODE = 1001

        // 48kHz
        const val AAC_SAMPLE_RATE = 48000

        // 网络变化去抖时间
        const val NETWORK_CHANGE_DEBOUNCE_MS = 1000L

        // 本地/远程 GB 服务模式与参数存储 Key
        const val SERVICE_MODE_LOCAL = "local"
        const val SERVICE_MODE_REMOTE = "remote"
        const val KEY_SERVICE_MODE = "service_mode"
        const val KEY_SIP_PARAMETER_LOCAL = "sip_parameter_local"
        const val KEY_SIP_PARAMETER_REMOTE = "sip_parameter"

        // 本地/远程 GB 服务默认地址
        const val LOCAL_SERVER_HOST = "192.168.3.131"
        const val LOCAL_SERVER_PORT = 5060
        const val REMOTE_SERVER_HOST = "111.198.10.15"
        const val REMOTE_SERVER_PORT = 22175
    }

    private val kTag = "MainActivity"
    private val context by lazy { this@MainActivity }
    private val gson by lazy { Gson() }
    private val sessionCoordinator = SessionCoordinator()
    private val basePermissions = arrayOf(
        Manifest.permission.CAMERA,
        Manifest.permission.RECORD_AUDIO
    )

    private val mainHandler = Handler(Looper.getMainLooper())
    private val connectivityManager by lazy { getSystemService(ConnectivityManager::class.java) }
    private var registering = false
    private var unregistering = false
    private var lastLinkSignature: String? = null
    private var lastCapabilitiesSignature: String? = null

    private var serviceMode = SERVICE_MODE_LOCAL
    private var sipParameter: SipParameter? = null
    private var pendingRegister = false
    private var mainContentInitialized = false

    // 相机 + 编码器
    private var selectedCodec = VideoCodecType.H264
    private var videoEncoder: VideoEncoder? = null
    private var watermarkController: WatermarkController? = null

    // 上行音频
    private var selectedAudioCodec = AudioCodecType.G711A
    private var audioPipeline: AudioPipeline? = null

    // 音频对讲播放
    private var intercomPlayer: IntercomPlayer? = null

    // MP4 录制会话
    private var mp4Wrapper: MP4Wrapper? = null
    private var cachedVideoFormat: MediaFormat? = null
    private var cachedAacCsd0: ByteArray? = null
    private var recordStartPtsUs = -1L
    private var recordSeconds = 0

    @Suppress("DEPRECATION")
    override fun setupTopBarLayout() {
        window.statusBarColor = Color.TRANSPARENT
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            window.setDecorFitsSystemWindows(false)
            window.insetsController?.setSystemBarsAppearance(0, 0)
        } else {
            window.decorView.systemUiVisibility = (View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    or View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN)
        }
    }

    override fun initViewBinding(): ActivityMainBinding {
        return ActivityMainBinding.inflate(layoutInflater)
    }

    override fun observeRequestState() {

    }

    override fun initOnCreate(savedInstanceState: Bundle?) {
        val permissions = basePermissions.toMutableList()
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            permissions.add(Manifest.permission.WRITE_EXTERNAL_STORAGE)
        }
        val requiredPermissions = permissions.toTypedArray()

        if (EasyPermissions.hasPermissions(this, *requiredPermissions)) {
            initializeMainContent()
        } else {
            EasyPermissions.requestPermissions(
                this,
                "请允许应用获取相关权限",
                REQUEST_PERMISSION_CODE,
                *requiredPermissions
            )
        }

        connectivityManager.registerDefaultNetworkCallback(networkCallback)
    }

    private fun initializeMainContent() {
        if (mainContentInitialized) {
            return
        }
        mainContentInitialized = true

        // 初始化服务模式：未保存过模式时，若存在旧版远程参数则默认远程，否则默认本地
        val savedMode = SaveKeyValues.getString(KEY_SERVICE_MODE, "")
        serviceMode = when {
            savedMode == SERVICE_MODE_LOCAL || savedMode == SERVICE_MODE_REMOTE -> savedMode
            SaveKeyValues.getString(KEY_SIP_PARAMETER_REMOTE, "")
                .isNotBlank() -> SERVICE_MODE_REMOTE

            else -> SERVICE_MODE_LOCAL
        }

        // 按当前模式加载参数：本地与远程参数独立保存
        sipParameter = loadSipParameter(serviceMode)

        // 提前解析参数并初始化 SIP 栈
        sipParameter?.let {
            GB28181Pusher.init(it, sipEventCallback)
        }

        // 默认选择H264编码
        binding.radioGroup.check(R.id.h264RadioButton)
        GB28181Pusher.setVideoCodec(selectedCodec.name)

        // 默认选择PCMA（G.711A）音频编码，国标平台兼容性最好
        binding.audioRadioGroup.check(R.id.pcmaRadioButton)
        GB28181Pusher.setAudioCodec(selectedAudioCodec.name)

        val config = VideoEncoderConfig.Builder()
            .setCameraFacing(CameraCharacteristics.LENS_FACING_BACK)
            .setWidth(720)
            .setHeight(1280)
            .setFrameRate(25)
            .setBitrate(2_500_000)
            .setIFrameInterval(1)
            .build()
        val watermarkFilter = WatermarkFilter().apply {
            setCompany("中国航天科工第二研究院北京无线电计量测试研究所")
            setLocation("北京市海淀区永定路52号")
            setShowTime(true)
        }
        videoEncoder = VideoEncoder(
            this,
            config,
            binding.textureView,
            watermarkFilter,
            selectedCodec,
            frameDataCallback
        ).apply {
            start()
        }
        watermarkController = videoEncoder?.watermarkController

        updateServiceUi()
    }

    private val networkCallback = object : ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: Network) {
            Log.d(kTag, "网络可用: $network")
            syncNetworkMtu()
            scheduleRegister()
        }

        override fun onLost(network: Network) {
            // VPN 断开、默认网络被移除时触发；与 onAvailable 由 scheduleRegister 去抖合并
            Log.d(kTag, "网络丢失: $network")
            scheduleRegister()
        }

        override fun onLinkPropertiesChanged(network: Network, prop: LinkProperties) {
            // VPN 重连/接口地址、DNS、MTU 变化，但默认 Network 对象可能不变，必须靠 LinkProperties 捕获才能重新取址、重注册
            val signature = linkSignature(prop)
            if (signature == lastLinkSignature) {
                return
            }
            lastLinkSignature = signature
            Log.d(kTag, "LinkProperties 变化: iface=${prop.interfaceName}, mtu=${mtu(prop)}")
            GB28181Pusher.setNetworkMtu(mtu(prop))
            scheduleRegister()
        }

        override fun onCapabilitiesChanged(network: Network, capabilities: NetworkCapabilities) {
            // VPN 连接/断开时 TRANSPORT_VPN、VALIDATED 等能力会变化；用签名去重，避免联网能力抖动导致重复重注册
            val signature = capabilitiesSignature(capabilities)
            if (signature == lastCapabilitiesSignature) {
                return
            }
            lastCapabilitiesSignature = signature
            Log.d(kTag, "NetworkCapabilities 变化: $signature")
            scheduleRegister()
        }
    }

    private fun mtu(linkProperties: LinkProperties): Int {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            linkProperties.mtu
        } else {
            -1
        }
    }

    private fun syncNetworkMtu() {
        val prop = connectivityManager.activeNetwork?.let {
            connectivityManager.getLinkProperties(it)
        }

        val mtu = if (prop != null) {
            mtu(prop)
        } else {
            -1
        }

        GB28181Pusher.setNetworkMtu(mtu)
        Log.d(kTag, "同步网络 MTU: $mtu")
    }

    private fun linkSignature(linkProperties: LinkProperties): String {
        return buildString {
            append(linkProperties.interfaceName ?: "")
            append('|').append(mtu(linkProperties))
            append('|').append(linkProperties.linkAddresses.joinToString {
                it.address.hostAddress ?: ""
            })
            append('|').append(linkProperties.dnsServers.joinToString { it.hostAddress ?: "" })
        }
    }

    private fun capabilitiesSignature(capabilities: NetworkCapabilities): String {
        return buildString {
            append(capabilities.hasTransport(NetworkCapabilities.TRANSPORT_VPN))
            append('|').append(capabilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET))
            append('|').append(capabilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED))
        }
    }

    private val registerRunnable = Runnable { registerOnNetworkChange() }

    private val recordTimerRunnable = object : Runnable {
        override fun run() {
            recordSeconds++
            binding.recordTimeView.text = formatRecordTime(recordSeconds)
            mainHandler.postDelayed(this, 1000)
        }
    }

    private fun scheduleRegister() {
        mainHandler.removeCallbacks(registerRunnable)
        mainHandler.postDelayed(registerRunnable, NETWORK_CHANGE_DEBOUNCE_MS)
    }

    private fun registerOnNetworkChange() {
        // 未注册状态下网络变化不触发注册，重复回调也不重复发起
        if (registering || unregistering || !sessionCoordinator.currentState.isRegistered) {
            return
        }
        val parameter = sipParameter ?: return

        Log.d(kTag, "网络变化，重新注册")
        registering = true
        updateConnectionUi()
        lifecycleScope.launch(Dispatchers.IO) {
            syncNetworkMtu()
            // 网络变化后出口 IP 可能变化，重新解析 localHost 并更新 native 缓存参数
            GB28181Pusher.init(parameter, sipEventCallback)
            GB28181Pusher.register()
        }
    }

    override fun onRequestPermissionsResult(
        requestCode: Int, permissions: Array<out String?>, grantResults: IntArray
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        EasyPermissions.onRequestPermissionsResult(requestCode, permissions, grantResults, this)
    }

    override fun onPermissionsGranted(requestCode: Int, perms: List<String?>) {
        val permissions = basePermissions.toMutableList()
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            permissions.add(Manifest.permission.WRITE_EXTERNAL_STORAGE)
        }
        if (EasyPermissions.hasPermissions(this, *permissions.toTypedArray())) {
            initializeMainContent()
        }
    }

    override fun onPermissionsDenied(requestCode: Int, perms: List<String?>) {
        for (permission in perms) {
            Log.d(kTag, "onPermissionsDenied: $permission")
        }
    }

    /**
     * 视频编码回调
     */
    private val frameDataCallback = object : FrameDataCallback {
        override fun onFrameEncoded(
            buffer: ByteBuffer,
            size: Int,
            ptsUs: Long,
            isKeyFrame: Boolean
        ) {
            val state = sessionCoordinator.currentState
            if (state.isPushing) {
                GB28181Pusher.pushVideoFrameBuffer(buffer, size, ptsUs)
            }

            if (state.isRecording) {
                val mp4 = mp4Wrapper ?: return
                if (recordStartPtsUs < 0 && !isKeyFrame) {
                    return
                }
                val copy = ByteArray(size)
                val dup = buffer.duplicate()
                dup.position(0)
                dup.get(copy, 0, size)
                mp4.writeVideoFrame(copy, ptsUs, isKeyFrame)
                // 首个关键帧写入并启动 mux 后才对齐录制起点，避免音频回调抢在 mux 启动前通过门限
                if (recordStartPtsUs < 0) {
                    recordStartPtsUs = ptsUs
                }
            }
        }

        override fun onVideoOutputFormatChanged(format: MediaFormat) {
            cachedVideoFormat = format
            mp4Wrapper?.setVideoFormat(format)
            if (sessionCoordinator.currentState.isPushing) {
                injectFrameConfig()
            }
        }

        override fun onEncoderError(e: Exception) {
            e.printStackTrace()
        }
    }

    override fun initEvent() {
        binding.recordCheckBox.setOnCheckedChangeListener { _, isChecked ->
            sessionCoordinator.setRecording(isChecked).forEach(::executeEffect)
        }

        binding.watermarkCheckBox.setOnCheckedChangeListener { _, isChecked ->
            watermarkController?.setEnabled(isChecked)
        }

        binding.radioGroup.setOnCheckedChangeListener { group, checkedId ->
            val newCodec = when (checkedId) {
                R.id.h264RadioButton -> VideoCodecType.H264
                R.id.h265RadioButton -> VideoCodecType.H265
                else -> return@setOnCheckedChangeListener
            }
            if (newCodec == selectedCodec) {
                return@setOnCheckedChangeListener
            }

            // 已注册或录制中禁止切换，回滚UI选中项
            if (!sessionCoordinator.currentState.canSwitchCodec) {
                "请先停止录制并注销当前推流再切换编码".show(this)
                val id = if (selectedCodec == VideoCodecType.H264) {
                    R.id.h264RadioButton
                } else {
                    R.id.h265RadioButton
                }
                group.check(id)
                return@setOnCheckedChangeListener
            }

            selectedCodec = newCodec
            // 通知native层切换封装类型
            GB28181Pusher.setVideoCodec(selectedCodec.name)
            // 更新编码器类型，下次开始推流（2100）时懒加载生效，预览不中断
            videoEncoder?.setCodecType(newCodec)
        }

        binding.audioRadioGroup.setOnCheckedChangeListener { group, checkedId ->
            val newCodec = when (checkedId) {
                R.id.pcmaRadioButton -> AudioCodecType.G711A
                R.id.pcmuRadioButton -> AudioCodecType.G711U
                else -> return@setOnCheckedChangeListener
            }
            if (newCodec == selectedAudioCodec) {
                return@setOnCheckedChangeListener
            }

            // 已注册或录制中禁止切换，回滚UI选中项
            if (!sessionCoordinator.currentState.canSwitchCodec) {
                "请先停止录制并注销当前推流再切换音频编码".show(this)
                val id = if (selectedAudioCodec == AudioCodecType.G711A) {
                    R.id.pcmaRadioButton
                } else {
                    R.id.pcmuRadioButton
                }
                group.check(id)
                return@setOnCheckedChangeListener
            }

            selectedAudioCodec = newCodec
            // 通知native层切换音频编码（同步更新PSM中音频Stream Type）
            GB28181Pusher.setAudioCodec(selectedAudioCodec.name)
        }

        // 本地/远程 GB 服务模式切换
        binding.localModeLayout.setOnClickListener {
            switchServiceMode(SERVICE_MODE_LOCAL)
        }

        binding.remoteModeLayout.setOnClickListener {
            switchServiceMode(SERVICE_MODE_REMOTE)
        }

        binding.registerButton.setOnClickListener {
            if (registering || unregistering) {
                return@setOnClickListener
            }
            if (sessionCoordinator.currentState.isRegistered) {
                unregisterFromServer()
                return@setOnClickListener
            }
            if (sipParameter == null) {
                // 未配置参数，先进行参数配置，配置完成后自动注册
                pendingRegister = true
                showConfigDialog()
                return@setOnClickListener
            }
            registerToServer()
        }

        binding.configButton.setOnClickListener {
            if (registering || unregistering || !sessionCoordinator.currentState.canModifyConfig) {
                "请先注销当前推流再修改配置".show(this)
                return@setOnClickListener
            }
            // 手动配置不触发自动注册
            pendingRegister = false
            showConfigDialog()
        }
    }

    private fun parameterKey(mode: String): String {
        return if (mode == SERVICE_MODE_LOCAL) KEY_SIP_PARAMETER_LOCAL else KEY_SIP_PARAMETER_REMOTE
    }

    private fun loadSipParameter(mode: String): SipParameter? {
        val json = SaveKeyValues.getString(parameterKey(mode), "")
        if (json.isBlank()) {
            return null
        }
        return runCatching {
            gson.fromJson<SipParameter>(json, object : TypeToken<SipParameter>() {}.rawType)
        }.getOrNull()
    }

    private fun defaultParameter(mode: String): SipParameter {
        val isLocal = mode == SERVICE_MODE_LOCAL
        return SipParameter(
            "",
            if (isLocal) LOCAL_SERVER_HOST else REMOTE_SERVER_HOST,
            if (isLocal) LOCAL_SERVER_PORT else REMOTE_SERVER_PORT,
            "11010800002000000001",
            "1101080000",
            "11010800001300021220",
            "M1300021220",
            "1234qwer",
            116.265794,
            39.914264
        )
    }

    /**
     * 切换本地/远程 GB 服务模式；已注册或注册流程中禁止切换
     */
    private fun switchServiceMode(mode: String) {
        if (mode == serviceMode) {
            return
        }
        if (registering || unregistering || !sessionCoordinator.currentState.canModifyConfig) {
            "请先注销当前推流再切换服务模式".show(this)
            return
        }
        serviceMode = mode
        SaveKeyValues.putString(KEY_SERVICE_MODE, serviceMode)
        sipParameter = loadSipParameter(serviceMode)
        sipParameter?.let {
            GB28181Pusher.init(it, sipEventCallback)
        }
        updateServiceUi()
        val modeName = if (mode == SERVICE_MODE_LOCAL) "本地 GB 服务" else "远程 GB 服务"
        "已切换至$modeName".show(this)
    }

    /**
     * 刷新服务模式卡片、配置状态摘要、连接状态胶囊与注册按钮
     */
    private fun updateServiceUi() {
        updateModeUi()
        updateServiceConfigUi()
        updateConnectionUi()
    }

    private fun updateModeUi() {
        val localSelected = serviceMode == SERVICE_MODE_LOCAL

        binding.localModeLayout.setBackgroundResource(
            if (localSelected) R.drawable.background_mode_option_selected else R.drawable.background_mode_option
        )
        binding.localModeIconView.setBackgroundResource(
            if (localSelected) R.drawable.background_mode_icon_selected else R.drawable.background_mode_icon
        )
        binding.localModeIconView.imageTintList = ColorStateList.valueOf(
            (if (localSelected) "#EADDFF" else "#D9FFFFFF").toColorInt()
        )
        binding.localModeCheckView.visibility = if (localSelected) View.VISIBLE else View.INVISIBLE

        val remoteSelected = !localSelected

        binding.remoteModeLayout.setBackgroundResource(
            if (remoteSelected) R.drawable.background_mode_option_selected else R.drawable.background_mode_option
        )
        binding.remoteModeIconView.setBackgroundResource(
            if (remoteSelected) R.drawable.background_mode_icon_selected else R.drawable.background_mode_icon
        )
        binding.remoteModeIconView.imageTintList = ColorStateList.valueOf(
            (if (remoteSelected) "#EADDFF" else "#D9FFFFFF").toColorInt()
        )
        binding.remoteModeCheckView.visibility =
            if (remoteSelected) View.VISIBLE else View.INVISIBLE
    }

    private fun updateServiceConfigUi() {
        val parameter = sipParameter
        if (parameter == null) {
            binding.serviceConfigStateView.text = "未配置"
            binding.serviceConfigStateView.setBackgroundResource(R.drawable.background_config_state)
            binding.serviceConfigStateView.setTextColor("#FCD34D".toColorInt())
            binding.serviceTargetView.text = "未配置服务参数"
            binding.serviceTargetView.setTextColor("#FCD34D".toColorInt())
        } else {
            binding.serviceConfigStateView.text = "已配置"
            binding.serviceConfigStateView.setBackgroundResource(R.drawable.background_config_state_configured)
            binding.serviceConfigStateView.setTextColor("#86EFAC".toColorInt())
            binding.serviceTargetView.text = "${parameter.serverHost}:${parameter.serverPort}"
            binding.serviceTargetView.setTextColor("#D1FFFFFF".toColorInt())
        }
    }

    private fun updateConnectionUi() {
        val state = sessionCoordinator.currentState
        val modeName = if (serviceMode == SERVICE_MODE_LOCAL) "本地服务" else "远程服务"

        when {
            registering -> {
                binding.connectionStateLayout.setBackgroundResource(R.drawable.background_connection_pill)
                binding.connectionStateDotView.setTextColor("#FBBF24".toColorInt())
                binding.connectionStateView.setTextColor("#DBFFFFFF".toColorInt())
                binding.connectionStateView.text = "注册中… · $modeName"
            }

            state.isRegistered -> {
                binding.connectionStateLayout.setBackgroundResource(R.drawable.background_connection_pill_registered)
                binding.connectionStateDotView.setTextColor("#4ADE80".toColorInt())
                binding.connectionStateView.setTextColor("#D8FBE5".toColorInt())
                val pushingText = if (state.isPushing) "推流中 · " else ""
                binding.connectionStateView.text = "已注册 · $pushingText$modeName"
            }

            else -> {
                binding.connectionStateLayout.setBackgroundResource(R.drawable.background_connection_pill)
                binding.connectionStateDotView.setTextColor("#9CA3AF".toColorInt())
                binding.connectionStateView.setTextColor("#DBFFFFFF".toColorInt())
                binding.connectionStateView.text = "未注册 · $modeName"
            }
        }

        val button = binding.registerButton
        when {
            registering -> {
                button.isEnabled = false
                button.text = "注册中…"
                updateRegisterButtonStyle(false)
            }

            unregistering -> {
                button.isEnabled = false
                button.text = "注销中…"
                updateRegisterButtonStyle(true)
            }

            state.isRegistered -> {
                button.isEnabled = true
                button.text = "注销流媒体"
                updateRegisterButtonStyle(true)
            }

            else -> {
                button.isEnabled = true
                button.text = "国标注册"
                updateRegisterButtonStyle(false)
            }
        }
    }

    private fun updateRegisterButtonStyle(registered: Boolean) {
        val button = binding.registerButton
        if (registered) {
            button.backgroundTintList = ColorStateList.valueOf("#FFDAD6".toColorInt())
            button.setTextColor("#601410".toColorInt())
        } else {
            button.backgroundTintList = ColorStateList.valueOf("#6750A4".toColorInt())
            button.setTextColor(Color.WHITE)
        }
    }

    /**
     * 弹出SIP参数配置对话框，配置完成后写入当前服务模式的参数
     */
    private fun showConfigDialog() {
        val content = layoutInflater.inflate(R.layout.dialog_gb_config, null, false)
        val configBinding = DialogGbConfigBinding.bind(content)
        val isLocal = serviceMode == SERVICE_MODE_LOCAL

        configBinding.serviceModeChipView.text = if (isLocal) "本地服务" else "远程服务"
        configBinding.serverIpLabelView.text = if (isLocal) "本地服务地址" else "流媒体地址"
        configBinding.serverPortLabelView.text = if (isLocal) "本地服务端口" else "流媒体端口"
        configBinding.dialogHintView.text = if (isLocal) {
            "本地 GB 服务与设备处于同一局域网，SIP 固定使用 TCP 5060 端口注册，无需公网。本地与远程的配置参数独立保存。"
        } else {
            "远程 GB 平台需公网可达，SIP 固定使用 TCP 5060 端口注册，Contact 与 SDP 自动使用本机网络地址。本地与远程的配置参数独立保存。"
        }
        configBinding.scanServerButton.visibility = if (isLocal) View.VISIBLE else View.GONE
        configBinding.dialogPendingView.visibility =
            if (pendingRegister) View.VISIBLE else View.GONE

        // 已有参数回显；未配置时填充当前模式的默认参数
        val parameter = sipParameter ?: defaultParameter(serviceMode)
        configBinding.serverIpView.setText(parameter.serverHost)
        configBinding.serverPortView.setText(parameter.serverPort.toString())
        configBinding.serverIdView.setText(parameter.serverCode)
        configBinding.domainIdView.setText(parameter.serverDomain)
        configBinding.deviceIdView.setText(parameter.deviceCode)
        configBinding.deviceNameView.setText(parameter.deviceName)
        configBinding.passwordView.setText(parameter.password)
        configBinding.longitudeView.setText(parameter.longitude.toString())
        configBinding.latitudeView.setText(parameter.latitude.toString())

        val dialog = MaterialAlertDialogBuilder(this)
            .setView(content)
            .setCancelable(false)
            .create()

        configBinding.scanServerButton.setOnClickListener {
            configBinding.serverIpView.setText(LOCAL_SERVER_HOST)
            configBinding.serverPortView.setText(LOCAL_SERVER_PORT.toString())
            "发现本地 GB 服务 $LOCAL_SERVER_HOST:$LOCAL_SERVER_PORT".show(this)
        }

        configBinding.cancelButton.setOnClickListener {
            pendingRegister = false
            dialog.dismiss()
        }

        configBinding.confirmButton.setOnClickListener {
            val serverHost = configBinding.serverIpView.text.toString().trim()
            val serverPort = configBinding.serverPortView.text.toString().trim().toIntOrNull()
            val serverCode = configBinding.serverIdView.text.toString().trim()
            val serverDomain = configBinding.domainIdView.text.toString().trim()
            val deviceCode = configBinding.deviceIdView.text.toString().trim()
            val deviceName = configBinding.deviceNameView.text.toString()
            val password = configBinding.passwordView.text.toString()
            val longitude = configBinding.longitudeView.text.toString().trim().toDoubleOrNull()
            val latitude = configBinding.latitudeView.text.toString().trim().toDoubleOrNull()

            if (serverHost.isBlank()) {
                "请填写服务地址".show(this)
                return@setOnClickListener
            }
            if (serverPort == null || serverPort !in 1..65535) {
                "服务端口必须为 1 ~ 65535 的数字".show(this)
                return@setOnClickListener
            }
            if (deviceCode.isBlank()) {
                "请填写国标设备ID".show(this)
                return@setOnClickListener
            }
            if (longitude == null || latitude == null) {
                "设备经纬度格式错误".show(this)
                return@setOnClickListener
            }

            val newParameter = SipParameter(
                "",
                serverHost,
                serverPort,
                serverCode,
                serverDomain,
                deviceCode,
                deviceName,
                password,
                longitude,
                latitude
            )
            SaveKeyValues.putString(parameterKey(serviceMode), newParameter.toJson())
            sipParameter = newParameter

            // 参数变更：重新解析并更新 native 缓存
            GB28181Pusher.init(newParameter, sipEventCallback)

            val autoRegister = pendingRegister
            pendingRegister = false

            dialog.dismiss()
            "配置成功".show(this)
            updateServiceConfigUi()
            updateConnectionUi()

            // 由注册流程触发的配置，配置完成后自动注册
            if (autoRegister) {
                registerToServer()
            }
        }

        dialog.show()
    }

    /**
     * sipParameter 有值时直接注册
     */
    private fun registerToServer() {
        if (registering || unregistering) {
            return
        }
        registering = true
        updateConnectionUi()
        lifecycleScope.launch(Dispatchers.IO) {
            syncNetworkMtu()
            GB28181Pusher.register()
        }
    }

    /**
     * 已注册时注销
     */
    private fun unregisterFromServer() {
        if (registering || unregistering) {
            return
        }
        unregistering = true
        updateConnectionUi()
        lifecycleScope.launch(Dispatchers.IO) {
            GB28181Pusher.unregister()
        }
    }

    private val sipEventCallback = object : SipEventCallback {
        override fun onEventReceived(code: Int, content: String?) {
            Log.d(kTag, "收到 SIP 回调 code=$code content=$content")

            lifecycleScope.launch(Dispatchers.Main) {
                "响应码：$code，$content".show(context)

                val effects = sessionCoordinator.onSipEvent(code)
                when (code) {
                    1000, 201, 408, 0, 2001, 2003, 2007, 3005 -> {
                        registering = false
                        unregistering = false
                    }

                    2100, 2101, 2200, 2201 -> Unit

                    else -> {
                        // 媒体/对讲/消息类事件不结束注册流程；其余错误码结束注册并恢复按钮
                        if (code !in 2100..2499) {
                            registering = false
                            unregistering = false
                        }
                    }
                }
                updateConnectionUi()
                effects.forEach(::executeEffect)
                // 恢复推流时编码器可能已在录制中持续编码，主动请求一个 IDR
                if (code == 2100) {
                    videoEncoder?.requestKeyFrame()
                }
            }
        }

        override fun onAudioReceived(pcm: ShortArray) {
            intercomPlayer?.onPcmReceived(pcm)
        }

        override fun onRawAudioReceived(g711: ByteArray, type: Int) {

        }
    }

    private fun executeEffect(effect: SessionEffect) {
        when (effect) {
            SessionEffect.SyncMediaPipeline -> syncMediaPipeline()
            SessionEffect.InjectVideoParameterSets -> injectFrameConfig()
            SessionEffect.StartRecording -> startLocalRecord()
            SessionEffect.StopRecording -> stopLocalRecord()
            SessionEffect.StartIntercom -> startIntercomAudio()
            SessionEffect.StopIntercom -> stopIntercomAudio()
            SessionEffect.ReleaseMuxer -> GB28181Pusher.releaseMuxer()
        }
    }

    /**
     * 把视频编码器的 csd-0（SPS/PPS，H.265 时再补 csd-1）预注入 native。
     *
     * 场景：编码器先于推流启动（先勾选录制），首个内嵌参数集的输出帧不会推给 native，
     * 而编码器后续的 IDR 帧可能不带参数集 → PsMuxer 因参数集缓存为空永久丢 IDR。
     * PsMuxer 在 NALU 解析阶段就会缓存 SPS/PPS（早于 IDR 等待判断），
     * 因此推一帧纯参数集数据即可预热缓存，后续 IDR 正常组包。
     */
    private fun injectFrameConfig() {
        val format = cachedVideoFormat ?: run {
            Log.w(kTag, "injectFrameConfig: videoFormat not ready")
            return
        }

        val csd0 = format.csdBytes("csd-0")
        val csd1 = format.csdBytes("csd-1")
        if (csd0 == null && csd1 == null) {
            Log.w(kTag, "injectFrameConfig: no csd in format")
            return
        }

        GB28181Pusher.setVideoParameterSets(csd0, csd1)
    }

    private fun MediaFormat.csdBytes(key: String): ByteArray? {
        val csd = getByteBuffer(key) ?: return null
        val dup = csd.duplicate()
        return ByteArray(dup.remaining()).also { dup.get(it) }
    }

    private fun syncMediaPipeline() {
        val state = sessionCoordinator.currentState
        val needPipeline = state.needPipeline
        if (needPipeline) {
            startAudioPipeline(state.isPushing, state.isRecording)
        } else {
            audioPipeline?.stop()
            audioPipeline = null
        }
        videoEncoder?.setEncodingEnable(needPipeline)
    }

    private fun startAudioPipeline(needG711: Boolean, needAac: Boolean) {
        val running = audioPipeline
        if (running != null) {
            running.applyBranches(needG711, needAac)
            return
        }

        val config = AudioEncoderConfig.Builder().setCodecType(selectedAudioCodec).build()
        val pipeline = AudioPipeline(this, config)
        pipeline.setG711Callback(object : EncodedAudioCallback {
            override fun onFormatDefined(csd0: ByteArray) {
                // G.711 不会触发
            }

            override fun onEncodedFrame(data: ByteArray, ptsUs: Long) {
                if (sessionCoordinator.currentState.isPushing) {
                    GB28181Pusher.pushAudioEncodedFrame(data, ptsUs)
                }
            }

            override fun onError(e: Exception) {
                e.printStackTrace()
            }
        })

        pipeline.setAacCallback(object : EncodedAudioCallback {
            override fun onFormatDefined(csd0: ByteArray) {
                cachedAacCsd0 = csd0
                val aacFormat = MP4Wrapper.buildAacFormat(csd0, AAC_SAMPLE_RATE, 1)
                mp4Wrapper?.setAudioFormat(aacFormat)
            }

            override fun onEncodedFrame(data: ByteArray, ptsUs: Long) {
                val mp4 = mp4Wrapper ?: return
                if (recordStartPtsUs !in 0..ptsUs) {
                    return
                }
                mp4.writeAudioFrame(data, ptsUs)
            }

            override fun onError(e: Exception) {
                e.printStackTrace()
            }
        })
        try {
            if (!pipeline.start()) {
                Log.w(kTag, "startAudioPipeline: 启动失败")
                return
            }
        } catch (e: RuntimeException) {
            Log.e(kTag, "startAudioPipeline: 启动异常", e)
            return
        }
        pipeline.applyBranches(needG711, needAac)
        audioPipeline = pipeline
    }

    private fun startLocalRecord() {
        if (mp4Wrapper != null) {
            Log.w(kTag, "startLocalRecord: 会话已存在")
            return
        }
        recordStartPtsUs = -1L

        val videoDir = getExternalFilesDir(Environment.DIRECTORY_MOVIES) ?: filesDir
        val timeStamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.CHINA).format(Date())
        val file = File(videoDir, "VID_$timeStamp.mp4")
        val wrapper = MP4Wrapper.create(file.absolutePath).setStartOnKeyFrame(true)

        cachedVideoFormat?.let {
            wrapper.setVideoFormat(it)
        }
        cachedAacCsd0?.let {
            val aacFormat = MP4Wrapper.buildAacFormat(it, AAC_SAMPLE_RATE, 1)
            wrapper.setAudioFormat(aacFormat)
        }
        mp4Wrapper = wrapper

        // 录制角标与计时
        recordSeconds = 0
        binding.recordTimeView.text = formatRecordTime(0)
        binding.recordBadgeLayout.visibility = View.VISIBLE
        mainHandler.removeCallbacks(recordTimerRunnable)
        mainHandler.postDelayed(recordTimerRunnable, 1000)

        "本地录像已开启".show(this)
    }

    /**
     * 封口 MP4（幂等）。独立线程执行（文档细节 4），
     * 保证 onDestroy 时 moov 一定写入。AacEncoder 为共享常驻编码器，不发 EOS 不排空，
     * 尾部不足一帧（约 21ms）直接不写入，无感知
     */
    private fun stopLocalRecord() {
        val wrapper = mp4Wrapper ?: return
        mp4Wrapper = null
        recordStartPtsUs = -1L
        Thread {
            wrapper.stopAndRelease()
        }.start()

        mainHandler.removeCallbacks(recordTimerRunnable)
        binding.recordBadgeLayout.visibility = View.GONE
        binding.recordTimeView.text = formatRecordTime(0)

        "本地录像已关闭".show(this)
    }

    private fun formatRecordTime(seconds: Int): String {
        return String.format(Locale.CHINA, "%02d:%02d", seconds / 60, seconds % 60)
    }

    private fun startIntercomAudio() {
        intercomPlayer = IntercomPlayer(lifecycleScope).apply {
            start()
        }
    }

    private fun stopIntercomAudio() {
        intercomPlayer?.stop()
        intercomPlayer = null
    }

    override fun onDestroy() {
        super.onDestroy()

        mainHandler.removeCallbacks(registerRunnable)
        mainHandler.removeCallbacks(recordTimerRunnable)
        connectivityManager.unregisterNetworkCallback(networkCallback)

        GB28181Pusher.shutdown()

        sessionCoordinator.reset()
        syncMediaPipeline()   // 先停编码/录音
        stopLocalRecord()     // 封口 MP4
        GB28181Pusher.releaseMuxer()

        videoEncoder?.release()
        stopIntercomAudio()
    }
}