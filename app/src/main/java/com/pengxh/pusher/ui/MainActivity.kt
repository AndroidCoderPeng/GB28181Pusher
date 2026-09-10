package com.pengxh.pusher.ui

import android.graphics.Color
import android.hardware.camera2.CameraCharacteristics
import android.media.MediaFormat
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.util.Log
import android.view.View
import androidx.lifecycle.lifecycleScope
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
import com.pengxh.kt.lite.utils.SaveKeyValues
import com.pengxh.media.GB28181Pusher
import com.pengxh.media.IntercomPlayer
import com.pengxh.media.SipEventCallback
import com.pengxh.media.SipParameter
import com.pengxh.pusher.R
import com.pengxh.pusher.databinding.ActivityMainBinding
import com.pengxh.pusher.extensions.clear
import com.pengxh.pusher.utils.NetworkHelper
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

class MainActivity : KotlinBaseActivity<ActivityMainBinding>() {

    private val kTag = "MainActivity"
    private val context by lazy { this@MainActivity }
    private val gson by lazy { Gson() }

    private var sipParameter: SipParameter? = null

    // 标记配置完成后是否自动注册（由点击注册按钮触发配置时置为 true）
    private var pendingRegister = false

    // SIP 注册、注销
    @Volatile
    private var isRegistered = false

    // 相机 + 编码器
    private var selectedCodec = VideoCodecType.H264
    private var videoEncoder: VideoEncoder? = null
    private var watermarkController: WatermarkController? = null

    // 上行音频
    private var audioPipeline: AudioPipeline? = null

    // 音频对讲播放
    private var intercomPlayer: IntercomPlayer? = null

    // 保存下行音频为文件
    private var receivedRawSaveJob: Job? = null
    private var rawAudioFile: File? = null
    private val receivedRawChannel = Channel<ByteArray>(50)
    private var saveRawAudioEnabled = false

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
        // 初始化SIP参数：本地已有保存参数则可直接注册，否则为空需要先进行参数配置
        val json = SaveKeyValues.getString("sip_parameter", "")
        if (json.isNotBlank()) {
            sipParameter = runCatching {
                gson.fromJson<SipParameter>(json, object : TypeToken<SipParameter>() {}.rawType)
            }.getOrNull()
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
            GB28181Pusher.pushVideoFrameBuffer(buffer, size, ptsUs)
        }

        override fun onVideoOutputFormatChanged(format: MediaFormat) {

        }

        override fun onEncoderError(e: Exception) {
            e.printStackTrace()
        }
    }

    override fun initEvent() {
        binding.saveRawAudioCheckBox.setOnCheckedChangeListener { buttonView, isChecked ->
            saveRawAudioEnabled = isChecked
            // 同步 native 层开关，中途切换立即生效
            GB28181Pusher.setAudioOutput(isChecked)
            if (!isChecked) {
                // 停掉落盘协程并清空残留数据
                flushRawAudioFile()
                receivedRawChannel.clear()
            }
        }

        binding.recordCheckBox.setOnCheckedChangeListener { buttonView, isChecked ->
            if (isChecked) {
                // TODO 开始录制音频
            } else {
                // TODO 停止录制音频
            }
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

            // 已注册状态下禁止切换，回滚UI选中项
            if (isRegistered) {
                "请先注销当前推流再切换编码".show(context)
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
        ParameterConfigDialog(this, sipParameter) { newParameter ->
            sipParameter = newParameter
            // 由注册流程触发的配置，配置完成后自动注册
            if (pendingRegister) {
                pendingRegister = false
                registerToServer()
            }
        }.show()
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
                    }

                    201 -> { // 注销成功
                        binding.registerButton.isEnabled = true
                        binding.registerButton.text = "流媒体注册"
                        isRegistered = false

                        // 停止推流相关资源
                        videoEncoder?.setEncodingEnable(false)
                        stopAudioRecording()
                        stopIntercomAudio()
                        flushRawAudioFile()
                        receivedRawChannel.clear()
                        GB28181Pusher.releaseMuxer()
                    }

                    2100 -> { // 开始推流
                        videoEncoder?.setEncodingEnable(true)
                        startRecording()
                    }

                    2101 -> { // 停止推流
                        videoEncoder?.setEncodingEnable(false)
                        stopAudioRecording()
                        stopIntercomAudio()
                        flushRawAudioFile()
                        receivedRawChannel.clear()
                    }

                    2200 -> { // 开始播放对讲语音
                        stopIntercomAudio()               // 先停旧的
                        intercomPlayer = IntercomPlayer(lifecycleScope).apply {
                            start()
                        }
                        saveRawAudioFile()                // G.711 落盘独立进行
                    }

                    2201 -> { // 停止播放对讲语音
                        stopIntercomAudio()
                        flushRawAudioFile()
                        receivedRawChannel.clear()
                    }

                    408, 0, 2001, 2003, 2007 -> {
                        // 注册超时/发送失败/认证失败
                        binding.registerButton.isEnabled = true
                        isRegistered = false
                        binding.registerButton.text = "流媒体注册"

                        // 注册失败时如果之前在推流，一并收尾
                        videoEncoder?.setEncodingEnable(false)
                        stopAudioRecording()
                        stopIntercomAudio()
                        flushRawAudioFile()
                        receivedRawChannel.clear()
                        GB28181Pusher.releaseMuxer()
                    }

                    else -> binding.registerButton.isEnabled = true
                }
            }
        }

        override fun onAudioReceived(pcm: ShortArray) {
            intercomPlayer?.onPcmReceived(pcm)
        }

        override fun onRawAudioReceived(g711: ByteArray, type: Int) {
            val copy = g711.copyOf() // 创建副本避免数据覆盖
            if (receivedRawChannel.trySend(copy).isFailure) {
                Log.w(kTag, "raw channel full, dropping frame")
            }
        }
    }

    private fun startRecording() {
        if (audioPipeline != null) {
            Log.w(kTag, "startRecording: 已在录音中")
            return
        }

        GB28181Pusher.setAudioOutput(saveRawAudioEnabled)
        val config = AudioEncoderConfig.Builder().setCodecType(AudioCodecType.G711U).build()
        val pipeline = AudioPipeline(this, config)
        pipeline.setG711Callback(object : EncodedAudioCallback {
            override fun onFormatDefined(csd0: ByteArray) {
                // G.711 不会触发
            }

            override fun onEncodedFrame(data: ByteArray, ptsUs: Long) {
                GB28181Pusher.pushAudioEncodedFrame(data, ptsUs)
            }

            override fun onError(e: Exception) {
                e.printStackTrace()
            }
        })

        pipeline.setAacCallback(object : EncodedAudioCallback {
            override fun onFormatDefined(csd0: ByteArray) {
                // TODO: MP4 muxer 落地时，用 csd-0 初始化 AAC 音轨（stsd/esds）
                Log.d(kTag, "aac csd-0: ${csd0.size} bytes")
            }

            override fun onEncodedFrame(data: ByteArray, ptsUs: Long) {
                // TODO: 送入 MP4 muxer
            }

            override fun onError(e: Exception) {
                e.printStackTrace()
            }
        })
        audioPipeline = pipeline
        pipeline.start()
    }

    private fun stopAudioRecording() {
        audioPipeline?.stop()
        audioPipeline = null
    }

    private fun stopIntercomAudio() {
        intercomPlayer?.stop()
        intercomPlayer = null
        flushRawAudioFile()          // cancel 落盘协程
        receivedRawChannel.clear()   // 清空残留
    }

    /**
     * 保存 G.711 音频数据到文件
     */
    private fun saveRawAudioFile() {
        if (!saveRawAudioEnabled) {
            return
        }
        if (receivedRawSaveJob?.isActive == true) {
            Log.w(kTag, "saveRawAudioFile: 落盘协程已在运行，跳过")
            return
        }
        receivedRawSaveJob = lifecycleScope.launch(Dispatchers.IO) {
            var bos: BufferedOutputStream? = null
            try {
                while (isActive) {
                    val rawData = receivedRawChannel.receive()  // 阻塞式，有数据才写
                    // 首帧数据到达时才创建文件并打开流，避免产生空文件
                    if (bos == null) {
                        val file = rawAudioFile ?: createAudioFile().also {
                            rawAudioFile = it
                        }
                        bos = BufferedOutputStream(FileOutputStream(file, true))
                    }
                    bos.write(rawData)
                }
            } finally {
                bos?.use { it.flush() }   // 协程被 cancel 也能保证已写入数据落盘
            }
        }
    }

    private fun createAudioFile(): File {
        val audioDir = getExternalFilesDir(Environment.DIRECTORY_MUSIC) ?: filesDir
        val timeStamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.CHINA).format(Date())
        val file = File(audioDir, "AUD_${timeStamp}.raw")
        try {
            if (!file.exists()) {
                file.createNewFile()
            }
        } catch (e: IOException) {
            Log.e(kTag, "创建音频文件失败: ${file.name}", e)
        }
        return file
    }

    private fun flushRawAudioFile() {
        receivedRawSaveJob?.cancel()
        receivedRawSaveJob = null
    }

    override fun onDestroy() {
        super.onDestroy()
        GB28181Pusher.shutdown()

        videoEncoder?.release()
        stopAudioRecording()
        stopIntercomAudio()
        flushRawAudioFile()

        receivedRawChannel.close()
    }
}