package com.pengxh.pusher.ui

import android.Manifest
import android.content.pm.PackageManager
import android.graphics.Color
import android.hardware.camera2.CameraCharacteristics
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.util.Log
import android.view.View
import androidx.core.app.ActivityCompat
import androidx.lifecycle.lifecycleScope
import com.google.gson.Gson
import com.google.gson.reflect.TypeToken
import com.pengxh.encoder.video.EncoderConfig
import com.pengxh.encoder.video.EncoderEngine
import com.pengxh.encoder.video.H264DataCallback
import com.pengxh.encoder.video.gl.WatermarkController
import com.pengxh.encoder.video.gl.WatermarkFilter
import com.pengxh.kt.lite.base.KotlinBaseActivity
import com.pengxh.kt.lite.extensions.show
import com.pengxh.kt.lite.utils.SaveKeyValues
import com.pengxh.media.GB28181Pusher
import com.pengxh.media.utils.SipEventCallback
import com.pengxh.media.utils.SipParameter
import com.pengxh.pusher.databinding.ActivityMainBinding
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
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.experimental.and

class MainActivity : KotlinBaseActivity<ActivityMainBinding>() {

    private val kTag = "MainActivity"
    private val context by lazy { this@MainActivity }

    private var sipParameter: SipParameter? = null

    // 标记配置完成后是否自动注册（由点击注册按钮触发配置时置为 true）
    private var pendingRegister = false

    // SIP 注册、注销
    @Volatile
    private var isRegistered = false

    // 相机 + 编码器
    private var encoderEngine: EncoderEngine? = null
    private var watermarkController: WatermarkController? = null

    // 上行音频
    private var audioRecord: AudioRecord? = null
    private var ptsUs = 0L
    private val pcmDataChannel = Channel<Pair<ShortArray, Long>>(50)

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
                Gson().fromJson<SipParameter>(
                    json, object : TypeToken<SipParameter>() {}.rawType
                )
            }.getOrNull()
        }

        val config = EncoderConfig.Builder()
            .setCameraFacing(CameraCharacteristics.LENS_FACING_BACK)
            .setWidth(720)
            .setHeight(1280)
            .setFrameRate(25)
            .setBitrate(2_000_000)
            .setIFrameInterval(1)
            .build()
        val watermarkFilter = WatermarkFilter().apply {
            setCompany("北京无线电计量测试研究所")
            setLocation("北京市海淀区永定路52号")
            setShowTime(true)
        }
        encoderEngine = EncoderEngine(
            this,
            config,
            binding.textureView,
            watermarkFilter,
            object : H264DataCallback {
                override fun onFrameEncoded(
                    buffer: ByteBuffer?,
                    size: Int,
                    ptsUs: Long,
                    isKeyFrame: Boolean
                ) {
                    buffer?.let {
                        GB28181Pusher.pushVideoFrameBuffer(it, size, ptsUs)
                    }
                }

                override fun onEncoderError(e: Exception) {
                    e.printStackTrace()
                    e.message?.show(context)
                }
            }).apply {
            start()
        }
        watermarkController = encoderEngine?.watermarkController
    }

    override fun initEvent() {
        binding.watermarkCheckBox.setOnCheckedChangeListener { _, isChecked ->
            watermarkController?.setEnabled(isChecked)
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
                        initAudioFile()
                    }

                    201 -> { // 注销成功
                        binding.registerButton.isEnabled = true
                        binding.registerButton.text = "流媒体注册"
                        isRegistered = false

                        // 停止推流相关资源
                        encoderEngine?.setEncodingEnable(false)
                        stopAudioRecording()
                        stopIntercomAudio()
                        receivedPcmChannel.clear()
                        flushRawAudioFile()
                        receivedRawChannel.clear()
                        GB28181Pusher.releaseMuxer()
                    }

                    2100 -> { // 开始推流
                        encoderEngine?.setEncodingEnable(true)
                        startRecording()
                    }

                    2101 -> { // 停止推流
                        encoderEngine?.setEncodingEnable(false)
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

                    else -> binding.registerButton.isEnabled = true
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

    private fun initAudioFile() {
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
                            while (isActive) {
                                val readSize = it.read(pcmBuffer, 0, pcmBuffer.size)
                                if (readSize > 0) {
                                    val ptsUs = (System.nanoTime() - ptsUs) / 1000L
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
            val audioAttributes = AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                .build()
            val audioFormat = AudioFormat.Builder()
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setSampleRate(sampleRate)
                .setChannelMask(channelConfig)
                .build()
            audioTrack = AudioTrack.Builder()
                .setAudioAttributes(audioAttributes)
                .setAudioFormat(audioFormat)
                .setBufferSizeInBytes(4 * minBufferSize)
                .setTransferMode(AudioTrack.MODE_STREAM)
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

    override fun onDestroy() {
        super.onDestroy()
        GB28181Pusher.shutdown()

        encoderEngine?.release()
        stopAudioRecording()
        stopIntercomAudio()
        flushRawAudioFile()

        // 关闭所有 channel
        pcmDataChannel.close()
        receivedPcmChannel.close()
        receivedRawChannel.close()
    }
}