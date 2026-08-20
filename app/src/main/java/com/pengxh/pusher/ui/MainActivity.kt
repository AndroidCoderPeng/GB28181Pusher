package com.pengxh.pusher.ui

import android.Manifest
import android.content.pm.PackageManager
import android.graphics.PixelFormat
import android.hardware.Camera
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.util.Log
import android.view.SurfaceHolder
import android.view.View
import android.widget.Button
import androidx.appcompat.app.AlertDialog
import androidx.core.app.ActivityCompat
import androidx.lifecycle.lifecycleScope
import com.google.android.material.appbar.MaterialToolbar
import com.google.gson.Gson
import com.google.gson.reflect.TypeToken
import com.pengxh.kt.lite.base.KotlinBaseActivity
import com.pengxh.kt.lite.extensions.show
import com.pengxh.kt.lite.extensions.timestampToCompleteDate
import com.pengxh.kt.lite.extensions.toJson
import com.pengxh.kt.lite.utils.SaveKeyValues
import com.pengxh.kt.lite.widget.DeleteEditText
import com.pengxh.media.GB28181Pusher
import com.pengxh.media.utils.SipEventCallback
import com.pengxh.media.utils.SipParameter
import com.pengxh.media.utils.WatermarkOverlay
import com.pengxh.media.utils.YuvEncoder
import com.pengxh.pusher.R
import com.pengxh.pusher.databinding.ActivityMainBinding
import com.pengxh.pusher.extensions.chooseOptimalSize
import com.pengxh.pusher.extensions.clear
import com.pengxh.pusher.utils.NetworkHelper
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.security.MessageDigest
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.experimental.and

@Suppress("DEPRECATION")
class MainActivity : KotlinBaseActivity<ActivityMainBinding>(), SurfaceHolder.Callback,
    Camera.PreviewCallback, YuvEncoder.H264DataCallback {

    private val kTag = "MainActivity"
    private val context by lazy { this@MainActivity }

    private var sipParameter: SipParameter? = null

    // 标记配置完成后是否自动注册（由点击注册按钮触发配置时置为 true）
    private var pendingRegister = false

    // SIP 注册、注销
    @Volatile
    private var isRegistered = false

    // 相机
    private var camera: Camera? = null
    private lateinit var optimalSize: Camera.Size
    private val rotation = 90

    // YUV 数据
    private lateinit var inputBuffer: ByteBuffer // 使用 Direct ByteBuffer 避免 JNI 拷贝
    private lateinit var outputBuffer: ByteBuffer

    @Volatile
    private lateinit var rotatedYuv: ByteArray
    private val yuvDataChannel = Channel<ByteArray>(25) // 25帧缓冲（1s数据）

    // 水印
    private lateinit var watermarkOverlay: WatermarkOverlay
    private lateinit var watermarkedBuffer: ByteArray

    // 上行音频
    private var audioRecord: AudioRecord? = null
    private var startTimeNs = 0L
    private val pcmDataChannel = Channel<Pair<ShortArray, Long>>(50)
    private var encodeJob: Job? = null

    // 硬编码
    private val yuvEncoder = YuvEncoder()

    // 媒体推送
    @Volatile
    private var isPushing = false

    // 音频对讲播放
    @Volatile
    private var isIntercomAudio = false
    private var audioTrack: AudioTrack? = null
    private var receivedPcmPlayJob: Job? = null
    private lateinit var pcmAudioFile: File
    private val receivedPcmChannel = Channel<ShortArray>(50) // 50帧缓冲（1s数据），音频帧率 = 采样率 / 每帧样本数

    // 保存下行音频为文件
    private var receivedRawSaveJob: Job? = null
    private lateinit var rawAudioFile: File
    private val receivedRawChannel = Channel<ByteArray>(50)
//    private val connectivityManager by lazy { getSystemService(ConnectivityManager::class.java) }
//
//    @Volatile
//    private var autoReconnectEnabled = false
//
//    @Volatile
//    private var reconnectPending = false

    override fun setupTopBarLayout() {

    }

    override fun initViewBinding(): ActivityMainBinding {
        return ActivityMainBinding.inflate(layoutInflater)
    }

    override fun observeRequestState() {

    }

    override fun initOnCreate(savedInstanceState: Bundle?) {
        // 初始化SIP参数：本地已有保存参数则可直接注册，否则为空需要先进行参数配置
        val json = SaveKeyValues.getValue("sip_parameter", "") as String
        if (json.isNotBlank()) {
            sipParameter = runCatching {
                Gson().fromJson<SipParameter>(
                    json, object : TypeToken<SipParameter>() {}.rawType
                )
            }.getOrNull()
        }

//        connectivityManager.registerNetworkCallback(
//            NetworkRequest.Builder().build(), networkCallback
//        )

        binding.surfaceView.holder.addCallback(this)
    }

//    private val networkCallback = object : ConnectivityManager.NetworkCallback() {
//        override fun onAvailable(network: Network) {
//            Log.d(kTag, "onAvailable: 网络恢复")
//            if (autoReconnectEnabled && reconnectPending) {
//                reconnectPending = false
//                binding.registerButton.isEnabled = false
//                Log.i(kTag, "网络恢复，延迟1s后自动重新注册")
//
//                lifecycleScope.launch(Dispatchers.Main) {
//                    delay(1000L)
//
//                    val activeNetwork = connectivityManager.activeNetwork
//                    if (activeNetwork == null) {
//                        Log.w(kTag, "网络在延迟期间又断开，取消自动重连")
//                        reconnectPending = true
//                        return@launch
//                    }
//
//                    val localHost = NetworkHelper.findLocalHost()
//                    if (localHost.isNullOrBlank()) {
//                        "无法获取设备IP，重连失败".show(context)
//                        reconnectPending = true                  // 恢复标记，等待下次重试
//                        binding.registerButton.isEnabled = true  // 恢复按钮
//                        return@launch
//                    }
//
//                    sipParameter.localHost = localHost
//                    Log.i(kTag, "重新注册到 ${sipParameter.serverHost}:${sipParameter.serverPort}")
//
//                    withContext(Dispatchers.IO) {
//                        GB28181Pusher.register(sipParameter, sipEventCallback)
//                    }
//                }
//            }
//        }
//
//        override fun onLost(network: Network) {
//            Log.w(kTag, "onLost: 网络断开")
//            // 确认是否还有可用网络
//            if (connectivityManager.activeNetwork != null) {
//                Log.d(kTag, "其他网络仍可用，忽略")
//                return
//            }
//
//            if (isRegistered) {
//                reconnectPending = true
//                isRegistered = false
//                binding.registerButton.text = "流媒体注册"
//
//                // 停止推流
//                if (isPushing) {
//                    isPushing = false
//                    yuvDataChannel.clear()
//                    yuvEncoder.release()
//                    stopAudioRecording()
//                    stopIntercomAudio()
//                    receivedPcmChannel.clear()
//                    flushRawAudioFile()
//                    receivedRawChannel.clear()
//                }
//
//                GB28181Pusher.releaseMuxer()
//            }
//        }
//    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        openCamera(holder)
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        camera?.let {
            it.stopPreview()
            try {
                it.setPreviewDisplay(holder)
                it.startPreview()
            } catch (e: Exception) {
                Log.w(kTag, "Error starting camera preview: ${e.message}")
            }
        }
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        closeCamera()
    }

    @Deprecated("Deprecated in Java")
    override fun onPreviewFrame(data: ByteArray?, camera: Camera?) {
        if (data != null && isPushing) {
            // 复制数据到 Direct Buffer
            inputBuffer.clear()
            inputBuffer.put(data)
            inputBuffer.flip()

            // 调用 Native 旋转，直接操作 Direct Buffer
            GB28181Pusher.rotateYuv(
                inputBuffer, optimalSize.width, optimalSize.height, rotation, outputBuffer
            )

            // 从 outputBuffer 读取到 byte[] 给编码器
            outputBuffer.clear()
            outputBuffer.get(rotatedYuv)
            if (yuvDataChannel.trySend(rotatedYuv).isFailure) {
                Log.w(kTag, "yuv channel full, dropping frame")
            }
        }
        camera?.addCallbackBuffer(data)
    }

    /**
     * - h264，即载荷（payload）
     * */
    override fun onYuvEncoded(h264: ByteArray, ptsUs: Long) {
        if (isPushing) {
            GB28181Pusher.pushVideoFrame(h264, ptsUs)
        }
    }

    private fun openCamera(holder: SurfaceHolder) {
        try {
            val result = ActivityCompat.checkSelfPermission(this, Manifest.permission.CAMERA)
            if (result != PackageManager.PERMISSION_GRANTED) {
                Log.w(kTag, "openCamera: 缺少相机权限")
                return
            }
            // 获取后置摄像头实例
            val cameraCount = Camera.getNumberOfCameras()
            var backCameraId = -1

            for (i in 0 until cameraCount) {
                val cameraInfo = Camera.CameraInfo()
                Camera.getCameraInfo(i, cameraInfo)
                if (cameraInfo.facing == Camera.CameraInfo.CAMERA_FACING_BACK) {
                    backCameraId = i
                    break
                }
            }

            if (backCameraId == -1) {
                Log.w(kTag, "No back camera found")
                return
            }

            camera = Camera.open(backCameraId)
            camera?.let {
                val parameters = it.parameters
                val supportedPreviewSizes = parameters.supportedPreviewSizes

                // 选择合适的预览尺寸
                optimalSize = supportedPreviewSizes.chooseOptimalSize(720, 1280).apply {
                    parameters.setPreviewSize(width, height)
                    /**
                     * 分配预览缓冲区
                     *
                     * 这是YUV420格式的存储特点：
                     * 每个像素都需要存储亮度(Y)信息 - 1个字节
                     * 每4个像素共享一组色度(U、V)信息 - 各0.5个字节
                     * 所以平均每个像素需要1.5个字节(即3/2)
                     * */
                    val bufferSize = width * height * 3 / 2

                    // 使用 Direct ByteBuffer 替代 byte[]
                    inputBuffer = ByteBuffer.allocateDirect(bufferSize)
                    outputBuffer = ByteBuffer.allocateDirect(bufferSize)

                    // 旋转后的YUV420数据
                    rotatedYuv = ByteArray(bufferSize)

                    // 添加缓冲区
                    val cameraBuffer = ByteArray(bufferSize)
                    it.addCallbackBuffer(cameraBuffer)
                }
                // 设置预览格式为NV21
                parameters.previewFormat = PixelFormat.YCbCr_420_SP

                // 启用硬件视频防抖（如果设备支持）
                if (parameters.isVideoStabilizationSupported) {
                    parameters.videoStabilization = true
                    Log.d(kTag, "openCamera: 硬件视频防抖已启用")
                }

                // 添加自动对焦设置
                if (parameters.supportedFocusModes.contains(Camera.Parameters.FOCUS_MODE_CONTINUOUS_VIDEO)) {
                    parameters.focusMode = Camera.Parameters.FOCUS_MODE_CONTINUOUS_VIDEO
                } else if (parameters.supportedFocusModes.contains(Camera.Parameters.FOCUS_MODE_AUTO)) {
                    parameters.focusMode = Camera.Parameters.FOCUS_MODE_AUTO
                }

                // 降低曝光时间，减少运动模糊
                if (parameters.isAutoExposureLockSupported) {
                    parameters.autoExposureLock = false
                }

                it.parameters = parameters

                // 设置预览显示（竖屏预览）
                it.setDisplayOrientation(rotation)
                it.setPreviewDisplay(holder)
                it.setPreviewCallbackWithBuffer(this@MainActivity)

                // 开始预览
                it.startPreview()
            }
        } catch (e: RuntimeException) {
            Log.e(kTag, "openCamera failed: ${e.message}", e)
            camera?.release()
            camera = null
        }
    }

    private fun closeCamera() {
        if (yuvEncoder.isInitialized()) {
            yuvEncoder.release()
        }

        try {
            camera?.let {
                it.stopPreview()
                it.setPreviewCallback(null)
                it.release()
            }
            camera = null
        } catch (e: Exception) {
            Log.w(kTag, "Error closing camera: ${e.message}")
        }
        stopAudioRecording()
    }

    override fun initEvent() {
        binding.watermarkCheckBox.setOnCheckedChangeListener { _, isChecked ->
            if (isChecked) {
                binding.watermarkView.visibility = View.VISIBLE
            } else {
                binding.watermarkView.visibility = View.GONE
            }
        }

        binding.configButton.setOnClickListener {
            if (isRegistered) {
                "请先注销当前推流再修改配置".show(context)
                return@setOnClickListener
            }
            // 手动配置不触发自动注册
            pendingRegister = false
            showConfigDialog()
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
    }

    /**
     * 弹出SIP参数配置对话框，配置完成后写入 sipParameter
     */
    private fun showConfigDialog() {
        val dialog = AlertDialog.Builder(this).create()
        val rootView = layoutInflater.inflate(R.layout.dialog_gb_config, null)
        dialog.setView(rootView)
        rootView.findViewById<MaterialToolbar>(R.id.toolbar)
            .setOnMenuItemClickListener { menuItem ->
                when (menuItem.itemId) {
                    R.id.menu_close_dialog -> dialog.dismiss()
                }
                true
            }

        val serverIpView = rootView.findViewById<DeleteEditText>(R.id.serverIpView)
        val serverPortView = rootView.findViewById<DeleteEditText>(R.id.serverPortView)
        val serverIdView = rootView.findViewById<DeleteEditText>(R.id.serverIdView)
        val domainIdView = rootView.findViewById<DeleteEditText>(R.id.domainIdView)
        val deviceIdView = rootView.findViewById<DeleteEditText>(R.id.deviceIdView)
        val deviceNameView = rootView.findViewById<DeleteEditText>(R.id.deviceNameView)
        val passwordView = rootView.findViewById<DeleteEditText>(R.id.passwordView)
        val longitudeView = rootView.findViewById<DeleteEditText>(R.id.longitudeView)
        val latitudeView = rootView.findViewById<DeleteEditText>(R.id.latitudeView)
        sipParameter?.let { parameter ->
            serverIpView.setText(parameter.serverHost)
            serverPortView.setText(parameter.serverPort.toString())
            serverIdView.setText(parameter.serverCode)
            domainIdView.setText(parameter.serverDomain)
            deviceIdView.setText(parameter.deviceCode)
            deviceNameView.setText(parameter.deviceName)
            passwordView.setText(parameter.password)
            longitudeView.setText(parameter.longitude.toString())
            latitudeView.setText(parameter.latitude.toString())
        }

        rootView.findViewById<Button>(R.id.cancelButton).setOnClickListener {
            dialog.dismiss()
        }

        rootView.findViewById<Button>(R.id.confirmButton).setOnClickListener {
            val serverIp = serverIpView.text.toString()
            val port = serverPortView.text.toString()
            val serverId = serverIdView.text.toString()
            val domainId = domainIdView.text.toString()
            val deviceId = deviceIdView.text.toString()
            val deviceName = deviceNameView.text.toString()
            val password = passwordView.text.toString()
            val longitude = longitudeView.text.toString()
            val latitude = latitudeView.text.toString()

            sipParameter = SipParameter(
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
            SaveKeyValues.putValue("sip_parameter", sipParameter?.toJson())

            dialog.dismiss()
            "配置成功".show(context)

            // 由注册流程触发的配置，配置完成后自动注册
            if (pendingRegister) {
                pendingRegister = false
                registerToServer()
            }
        }

        dialog.setCancelable(false)
        dialog.show()
    }

    /**
     * sipParameter 有值时直接注册；已注册则注销
     */
    private fun registerToServer() {
        val parameter = sipParameter ?: return

        // 防止快速重复点击
        binding.registerButton.isEnabled = false

        val localHost = NetworkHelper.findLocalHost()
        if (localHost.isNullOrBlank()) {
            "无法获取设备IP，注册失败".show(context)
            binding.registerButton.isEnabled = true
            return
        }

        parameter.localHost = localHost
        lifecycleScope.launch(Dispatchers.IO) {
            if (!isRegistered) {
                GB28181Pusher.register(parameter, sipEventCallback)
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

                when (code) {
                    1000 -> { // 注册成功
                        binding.registerButton.isEnabled = true
                        isRegistered = true
                        binding.registerButton.text = "注销流媒体"
//                        autoReconnectEnabled = true
//                        reconnectPending = false
                        initYuvEncoder()
                    }

                    201 -> { // 注销成功
                        binding.registerButton.isEnabled = true
                        binding.registerButton.text = "流媒体注册"
                        isRegistered = false
//                        autoReconnectEnabled = false   // 用户主动注销，关闭自动重连
//                        reconnectPending = false       // 清除重连标记

                        // 停止推流相关资源
                        if (isPushing) {
                            isPushing = false
                            yuvDataChannel.clear()
                            yuvEncoder.release()
                            stopAudioRecording()
                            stopIntercomAudio()
                            receivedPcmChannel.clear()
                            flushRawAudioFile()
                            receivedRawChannel.clear()
                        }
                        GB28181Pusher.releaseMuxer()
                    }

                    2100 -> { // 开始推流
                        isPushing = true
                        startEncodeFrame()
                        startRecording()
                    }

                    2101 -> { // 停止推流
                        isPushing = false
                        yuvDataChannel.clear()
                        stopAudioRecording()
                        stopIntercomAudio()
                        receivedPcmChannel.clear()
                        flushRawAudioFile()
                        receivedRawChannel.clear()
                    }

                    2200 -> { // 开始播放对讲语音
                        // 先停止之前的播放，避免多个协程同时使用 audioTrack
                        if (isIntercomAudio) {
                            stopIntercomAudio()
                            receivedPcmChannel.clear()
                        }

                        initAudioTrack()
                        playIntercomAudio()
                        saveRawAudioFile()
                    }

                    2201 -> { // 停止播放对讲语音
                        stopIntercomAudio()
                        receivedPcmChannel.clear()
                        flushRawAudioFile()
                        receivedRawChannel.clear()
                    }

                    else -> {
                        binding.registerButton.isEnabled = true
//                        if (autoReconnectEnabled && !isRegistered) {
//                            reconnectPending = true  // 自动重连失败，标记等待下次重试
//                        }
//                        Log.w(kTag, "未处理的响应码: $code, $content")
                    }
                }
            }
        }

        override fun onAudioReceived(pcm: ShortArray) {
            val copy = pcm.copyOf() // 创建副本避免数据覆盖
            if (receivedPcmChannel.trySend(copy).isFailure) {
                Log.w(kTag, "pcm channel full, dropping frame")
            }
        }

        override fun onRawAudioReceived(g711: ByteArray, type: Int) {
            val copy = g711.copyOf() // 创建副本避免数据覆盖
            if (receivedRawChannel.trySend(copy).isFailure) {
                Log.w(kTag, "raw channel full, dropping frame")
            }
        }
    }

    private fun initYuvEncoder() {
        // 先释放旧的，避免反复注册导致泄漏
        if (::watermarkOverlay.isInitialized) {
            watermarkOverlay.release()
        }

        startTimeNs = System.nanoTime()
        val (rotatedWidth, rotatedHeight) = if (rotation == 90 || rotation == 270) {
            Pair(optimalSize.height, optimalSize.width)
        } else {
            Pair(optimalSize.width, optimalSize.height)
        }
        if (!yuvEncoder.prepare(rotatedWidth, rotatedHeight, startTimeNs, 25, this)) {
            GB28181Pusher.releaseMuxer()
        }
        watermarkOverlay = WatermarkOverlay(rotatedWidth, rotatedHeight)
        watermarkedBuffer = ByteArray(rotatedWidth * rotatedHeight * 3 / 2)

        // 保存对讲文件
        val audioDir = File(this.getExternalFilesDir(Environment.DIRECTORY_MUSIC), "")
        val timeStamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.CHINA).format(Date())
        pcmAudioFile = File(audioDir.toString() + File.separator + "AUD_" + timeStamp + ".pcm")
        if (!pcmAudioFile.exists()) {
            try {
                pcmAudioFile.createNewFile()
            } catch (e: IOException) {
                e.printStackTrace()
            }
        }

        rawAudioFile = File(audioDir.toString() + File.separator + "AUD_" + timeStamp + ".raw")
        if (!rawAudioFile.exists()) {
            try {
                rawAudioFile.createNewFile()
            } catch (e: IOException) {
                e.printStackTrace()
            }
        }
    }

    private fun startEncodeFrame() {
        if (encodeJob?.isActive == true) {
            Log.w(kTag, "startEncodeFrame: 已在编码中")
            return
        }

        val company = "Casic"
        val location = "北京市海淀区永定路52号"
        encodeJob = lifecycleScope.launch(Dispatchers.IO) {
            var time = ""
            var lastTimeUpdate = 0L
            while (isActive && isPushing) {
                val frame = withTimeoutOrNull(100) {
                    yuvDataChannel.receive()
                } ?: continue  // 超时后继续循环

                try {
                    if (binding.watermarkCheckBox.isChecked) {
                        val now = System.currentTimeMillis()
                        if (now - lastTimeUpdate >= 200) {
                            time = now.timestampToCompleteDate()
                            lastTimeUpdate = now
                            withContext(Dispatchers.Main) {
                                binding.watermarkView.text = "$company\n$time\n$location"
                            }
                        }

                        // 画面帧添加水印
                        watermarkOverlay.addWatermark(
                            frame, company, time, location, watermarkedBuffer
                        )

                        // 编码带水印的帧
                        yuvEncoder.encodeFrame(watermarkedBuffer)
                    } else {
                        // 编码原始帧
                        yuvEncoder.encodeFrame(frame)
                    }
                } catch (e: Exception) {
                    Log.w(kTag, "编码协程异常", e)
                }
            }
        }
    }

    private fun startRecording() {
        if (audioRecord != null) {
            Log.w(kTag, "startRecording: 已在录音中")
            return
        }

        val recordPermission = ActivityCompat.checkSelfPermission(
            this, Manifest.permission.RECORD_AUDIO
        )
        if (recordPermission != PackageManager.PERMISSION_GRANTED) {
            Log.d(kTag, "startRecording: 缺少录音权限")
            return
        }

        Log.d(kTag, "startRecording: 打开麦克风开始采集语音")
        val sampleRate = 8000 // G.711标准采样率
        val channelConfig = AudioFormat.CHANNEL_IN_MONO // 单声道
        val minBufferSize = AudioRecord.getMinBufferSize(
            sampleRate, channelConfig, AudioFormat.ENCODING_PCM_16BIT
        )
        audioRecord = AudioRecord(
            MediaRecorder.AudioSource.MIC,
            sampleRate,
            channelConfig,
            AudioFormat.ENCODING_PCM_16BIT,
            2 * minBufferSize
        )

        if (audioRecord?.state != AudioRecord.STATE_INITIALIZED) {
            Log.e(kTag, "AudioRecord initialization failed")
            audioRecord?.release()
            audioRecord = null
            return
        }

        lifecycleScope.launch(Dispatchers.IO) {
            audioRecord?.let {
                try {
                    it.startRecording()
                    val pcmBuffer = ShortArray(160) // 每帧 160 样本

                    // 生产者-子协程1
                    launch {
                        try {
                            while (isPushing && isActive) {
                                val readSize = it.read(pcmBuffer, 0, pcmBuffer.size)
                                if (readSize > 0) {
                                    val ptsUs = (System.nanoTime() - startTimeNs) / 1000L
                                    val pcm = pcmBuffer.copyOf(readSize)
                                    val packet = Pair(pcm, ptsUs)
                                    if (pcmDataChannel.trySend(packet).isFailure) {
                                        Log.w(kTag, "pcm channel full, dropping frame")
                                    }
                                }
                            }
                        } finally {
                            if (it.state == AudioRecord.RECORDSTATE_RECORDING) {
                                it.stop()
                                it.release()
                            }
                        }
                    }

                    // 消费者-子协程2
                    launch {
                        for (packet in pcmDataChannel) {
                            if (!isPushing) break
                            val (pcm, ptsUs) = packet
                            GB28181Pusher.pushAudioFrame(pcm, ptsUs)
                        }
                    }
                } catch (e: Exception) {
                    Log.w(kTag, "音频录制异常: ${e.message}")
                }
            }
        }
    }

    private fun stopAudioRecording() {
        audioRecord?.let {
            it.stop()
            it.release()
        }
        audioRecord = null
        pcmDataChannel.clear()
    }

    private fun initAudioTrack() {
        if (audioTrack == null) {
            val sampleRate = 8000 // G.711标准采样率
            val channelConfig = AudioFormat.CHANNEL_OUT_MONO // 单声道
            val minBufferSize = AudioTrack.getMinBufferSize(
                sampleRate, channelConfig, AudioFormat.ENCODING_PCM_16BIT
            )
            val audioAttributes = AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
            val audioFormat = AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setSampleRate(sampleRate).setChannelMask(channelConfig).build()
            audioTrack =
                AudioTrack.Builder().setAudioAttributes(audioAttributes).setAudioFormat(audioFormat)
                    .setBufferSizeInBytes(4 * minBufferSize).setTransferMode(AudioTrack.MODE_STREAM)
                    .build()
        }
        Log.d(kTag, "initAudioTrack: 对讲音频初始化成功")
    }

    private fun playIntercomAudio() {
        // 防止重复启动
        if (receivedPcmPlayJob?.isActive == true) {
            Log.w(kTag, "playIntercomAudio: 协程已在运行中，跳过")
            return
        }

        isIntercomAudio = true
        Log.d(kTag, "playIntercomAudio: 对讲音频解码协程启动...")
        receivedPcmPlayJob = lifecycleScope.launch(Dispatchers.IO) {
            audioTrack?.play()
            try {
                while (isActive && isIntercomAudio) {
                    val pcm = withTimeoutOrNull(100) {
                        receivedPcmChannel.receive()
                    } ?: continue  // 超时后继续循环

                    val track = audioTrack
                    if (track != null && track.playState == AudioTrack.PLAYSTATE_PLAYING) {
                        try {
                            val written = track.write(pcm, 0, pcm.size)
                            if (written < 0) {
                                Log.w(kTag, "AudioTrack write 返回负数: $written")
                            }
                        } catch (e: IllegalStateException) {
                            Log.e(kTag, "AudioTrack 状态异常: ${e.message}")
                            // 尝试重新初始化
                            withContext(Dispatchers.Main) {
                                initAudioTrack()
                            }
                        }
                    }

                    // 保存为文件
                    val byteArray = ByteArray(pcm.size * 2) // 每个 Short 占 2 字节
                    for (i in pcm.indices) {
                        val sVal = pcm[i]
                        byteArray[i * 2] = (sVal and 0xFF).toByte()
                        byteArray[i * 2 + 1] = ((sVal.toInt() shr 8) and 0xFF).toByte()
                    }
                    val fos = FileOutputStream(pcmAudioFile, true)
                    BufferedOutputStream(fos).use { bos ->
                        bos.write(byteArray)
                    }
                }
            } catch (e: Exception) {
                Log.w(kTag, "音频播放协程异常: ${e.message}")
            } finally {
                audioTrack?.let {
                    try {
                        it.stop()
                        it.release()
                    } catch (e: Exception) {
                        Log.w(kTag, "释放 AudioTrack 异常: ${e.message}")
                    }
                }
                audioTrack = null
            }
        }
    }

    private fun stopIntercomAudio() {
        isIntercomAudio = false
        receivedPcmPlayJob?.cancel()
        receivedPcmPlayJob = null
        Log.d(
            kTag,
            "stopIntercomAudio: 停止语音对讲，不在此处释放 audioTrack，由 playIntercomAudio 的 finally 负责"
        )
    }

    private fun saveRawAudioFile() {
        Log.d(kTag, "saveRawAudioFile(): 音频原始裸流保存协程启动...")
        receivedRawSaveJob = lifecycleScope.launch(Dispatchers.IO) {
            while (isActive && isIntercomAudio) {
                try {
                    val rawData = withTimeoutOrNull(100) {
                        receivedRawChannel.receive()
                    } ?: continue  // 超时后继续循环
                    val fos = FileOutputStream(rawAudioFile, true)
                    BufferedOutputStream(fos).use { bos ->
                        bos.write(rawData)
                    }
                } catch (e: InterruptedException) {
                    e.printStackTrace()
                    break
                } catch (e: Exception) {
                    Log.e(kTag, "raw audio save error", e)
                }
            }
        }
    }

    private fun flushRawAudioFile() {
        receivedRawSaveJob?.cancel()
        receivedRawSaveJob = null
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

    override fun onDestroy() {
        super.onDestroy()
//        connectivityManager.unregisterNetworkCallback(networkCallback)
        closeCamera()

        if (::watermarkOverlay.isInitialized) {
            watermarkOverlay.release()
        }

        stopAudioRecording()
        stopIntercomAudio()
        flushRawAudioFile()

        // 关闭所有 channel
        yuvDataChannel.close()
        pcmDataChannel.close()
        receivedPcmChannel.close()
        receivedRawChannel.close()

        GB28181Pusher.shutdown()
    }
}