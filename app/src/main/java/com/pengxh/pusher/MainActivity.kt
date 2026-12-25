package com.pengxh.pusher

import android.Manifest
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
    private var reRegistering = false
    private var lastLinkSignature: String? = null
    private var lastCapabilitiesSignature: String? = null

    private var sipParameter: SipParameter? = null
    private var pendingRegister = false
    private var mainContentInitialized = false

    // 相机 + 编码器
    private var selectedCodec = VideoCodecType.H264
    private var videoEncoder: VideoEncoder? = null
    private var watermarkController: WatermarkController? = null

    // 上行音频
    private var audioPipeline: AudioPipeline? = null

    // 音频对讲播放
    private var intercomPlayer: IntercomPlayer? = null

    // MP4 录制会话
    private var mp4Wrapper: MP4Wrapper? = null
    private var cachedVideoFormat: MediaFormat? = null
    private var cachedAacCsd0: ByteArray? = null
    private var recordStartPtsUs = -1L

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

        // 初始化SIP参数：本地已有保存参数则可直接注册，否则为空需要先进行参数配置
        val json = SaveKeyValues.getString("sip_parameter", "")
        if (json.isNotBlank()) {
            sipParameter = runCatching {
                gson.fromJson<SipParameter>(json, object : TypeToken<SipParameter>() {}.rawType)
            }.getOrNull()
        }

        // 提前解析参数并初始化 SIP 栈
        sipParameter?.let {
            GB28181Pusher.init(it, sipEventCallback)
        }

        // 默认选择H264编码
        binding.radioGroup.check(R.id.h264RadioButton)
        GB28181Pusher.setVideoCodec(selectedCodec.name)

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

    private fun scheduleRegister() {
        mainHandler.removeCallbacks(registerRunnable)
        mainHandler.postDelayed(registerRunnable, NETWORK_CHANGE_DEBOUNCE_MS)
    }

    private fun registerOnNetworkChange() {
        // 未注册状态下网络变化不触发注册，重复回调也不重复发起
        if (reRegistering || !sessionCoordinator.currentState.isRegistered) {
            return
        }
        val parameter = sipParameter ?: return

        Log.d(kTag, "网络变化，重新注册")
        reRegistering = true
        binding.registerButton.isEnabled = false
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
                if (recordStartPtsUs < 0) {
                    if (!isKeyFrame) {
                        return
                    }
                    recordStartPtsUs = ptsUs
                }
                val copy = ByteArray(size)
                val dup = buffer.duplicate()
                dup.position(0)
                dup.get(copy, 0, size)
                mp4.writeVideoFrame(copy, ptsUs, isKeyFrame)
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
                "请先停止录制并注销当前推流再切换编码".show(context)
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

        binding.registerButton.setOnClickListener {
            if (sipParameter == null) {
                // 未配置参数，先进行参数配置，配置完成后自动注册
                pendingRegister = true
                showConfigDialog()
                return@setOnClickListener
            }
            registerToServer()
        }

        binding.configButton.setOnClickListener {
            if (!sessionCoordinator.currentState.canModifyConfig) {
                "请先注销当前推流再修改配置".show(context)
                return@setOnClickListener
            }
            // 手动配置不触发自动注册
            pendingRegister = false
            showConfigDialog()
        }
    }

    /**
     * 弹出SIP参数配置对话框，配置完成后写入 sipParameter
     */
    private fun showConfigDialog() {
        val content = layoutInflater.inflate(R.layout.dialog_gb_config, null, false)
        val configBinding = DialogGbConfigBinding.bind(content)
        val dialog = MaterialAlertDialogBuilder(this)
            .setView(content)
            .setCancelable(false)
            .create()

//        sipParameter?.let { parameter ->
//            configBinding.serverIpView.setText(parameter.serverHost)
//            configBinding.serverPortView.setText(parameter.serverPort.toString())
//            configBinding.serverIdView.setText(parameter.serverCode)
//            configBinding.domainIdView.setText(parameter.serverDomain)
//            configBinding.deviceIdView.setText(parameter.deviceCode)
//            configBinding.deviceNameView.setText(parameter.deviceName)
//            configBinding.passwordView.setText(parameter.password)
//            configBinding.longitudeView.setText(parameter.longitude.toString())
//            configBinding.latitudeView.setText(parameter.latitude.toString())
//        }

        configBinding.cancelButton.setOnClickListener {
            dialog.dismiss()
        }

        configBinding.confirmButton.setOnClickListener {
            val parameter = SipParameter(
                "",
                configBinding.serverIpView.text.toString(),
                configBinding.serverPortView.text.toString().toInt(),
                configBinding.serverIdView.text.toString(),
                configBinding.domainIdView.text.toString(),
                configBinding.deviceIdView.text.toString(),
                configBinding.deviceNameView.text.toString(),
                configBinding.passwordView.text.toString(),
                configBinding.longitudeView.text.toString().toDouble(),
                configBinding.latitudeView.text.toString().toDouble()
            )
            SaveKeyValues.putString("sip_parameter", parameter.toJson())
            sipParameter = parameter

            // 参数变更：重新解析并更新 native 缓存
            GB28181Pusher.init(parameter, sipEventCallback)

            dialog.dismiss()
            "配置成功".show(context)

            // 由注册流程触发的配置，配置完成后自动注册
            if (pendingRegister) {
                pendingRegister = false
                registerToServer()
            }
        }

        dialog.show()
    }

    /**
     * sipParameter 有值时直接注册；已注册则注销
     */
    private fun registerToServer() {
        // 防止快速重复点击
        binding.registerButton.isEnabled = false

        val isRegistered = sessionCoordinator.currentState.isRegistered
        lifecycleScope.launch(Dispatchers.IO) {
            if (!isRegistered) {
                syncNetworkMtu()
                GB28181Pusher.register()
            } else {
                GB28181Pusher.unregister()
            }
        }
    }

    private val sipEventCallback = object : SipEventCallback {
        override fun onEventReceived(code: Int, content: String?) {
            Log.d(kTag, "收到 SIP 回调 code=$code content=$content")

            lifecycleScope.launch(Dispatchers.Main) {
                "响应码：$code，$content".show(context)

                val effects = sessionCoordinator.onSipEvent(code)
                when (code) {
                    1000 -> {
                        reRegistering = false
                        binding.registerButton.isEnabled = true
                        binding.registerButton.text = "注销流媒体"
                    }

                    201, 408, 0, 2001, 2003, 2007, 3005 -> {
                        reRegistering = false
                        binding.registerButton.isEnabled = true
                        binding.registerButton.text = "流媒体注册"
                    }

                    2100, 2101, 2200, 2201 -> Unit

                    else -> binding.registerButton.isEnabled = true
                }
                effects.forEach(::executeEffect)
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
        val needPipeline = sessionCoordinator.currentState.needPipeline
        if (needPipeline) {
            startAudioPipeline()
        } else {
            audioPipeline?.stop()
            audioPipeline = null
        }
        videoEncoder?.setEncodingEnable(needPipeline)
    }

    private fun startAudioPipeline() {
        if (audioPipeline != null) {
            Log.w(kTag, "startAudioPipeline: 已在运行")
            return
        }

        val config = AudioEncoderConfig.Builder().setCodecType(AudioCodecType.G711U).build()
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
                mp4Wrapper?.setAudioFormat(
                    MP4Wrapper.Companion.buildAacFormat(
                        csd0,
                        AAC_SAMPLE_RATE,
                        1
                    )
                )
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
        val wrapper = MP4Wrapper.Companion.create(file.absolutePath)

        cachedVideoFormat?.let {
            wrapper.setVideoFormat(it)
        }
        cachedAacCsd0?.let {
            val aacFormat = MP4Wrapper.Companion.buildAacFormat(it, AAC_SAMPLE_RATE, 1)
            wrapper.setAudioFormat(aacFormat)
        }
        mp4Wrapper = wrapper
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
        "本地录像已关闭".show(this)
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