package com.pengxh.encoder.internal

import android.Manifest
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.media.MediaMuxer
import android.media.MediaRecorder
import androidx.annotation.RequiresPermission
import java.io.IOException
import java.nio.ByteBuffer
import java.util.concurrent.atomic.AtomicBoolean

class Recorder(private val outputPath: String, private val width: Int, private val height: Int) {
    private var muxer: MediaMuxer? = null
    private var videoTrackIndex = -1
    private var audioTrackIndex = -1
    private var started = false
    private var sps: ByteArray? = null
    private var pps: ByteArray? = null
    private var firstVideoFrameWritten = false

    // 音频相关
    private var audioEncoder: MediaCodec? = null
    private var audioRecord: AudioRecord? = null
    private var audioThread: Thread? = null
    private var isRecording = AtomicBoolean(false)
    private var audioTrackAdded = false

    // 音频参数
    private val sampleRate = 44100
    private val channelConfig = AudioFormat.CHANNEL_IN_MONO
    private val audioFormat = AudioFormat.ENCODING_PCM_16BIT

    @RequiresPermission(Manifest.permission.RECORD_AUDIO)
    fun start() {
        try {
            muxer = MediaMuxer(outputPath, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
        } catch (e: IOException) {
            throw RuntimeException("Failed to create MediaMuxer", e)
        }
        startAudioCapture()
    }

    @RequiresPermission(Manifest.permission.RECORD_AUDIO)
    private fun startAudioCapture() {
        val bufferSize = AudioRecord.getMinBufferSize(sampleRate, channelConfig, audioFormat)
        audioRecord = AudioRecord(
            MediaRecorder.AudioSource.MIC,
            sampleRate,
            channelConfig,
            audioFormat,
            bufferSize
        )
        if (audioRecord?.state != AudioRecord.STATE_INITIALIZED) {
            // 麦克风不可用，静默降级（不录音）
            audioRecord = null
            return
        }

        // 准备 AAC 编码器
        val format = MediaFormat.createAudioFormat(
            MediaFormat.MIMETYPE_AUDIO_AAC, sampleRate, 1
        ).apply {
            setInteger(MediaFormat.KEY_BIT_RATE, 64000)
            setInteger(
                MediaFormat.KEY_AAC_PROFILE, MediaCodecInfo.CodecProfileLevel.AACObjectLC
            )
            setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, bufferSize)
        }
        audioEncoder = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_AUDIO_AAC)
        audioEncoder!!.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
        audioEncoder!!.start()

        isRecording.set(true)
        audioRecord!!.startRecording()
        audioThread = Thread({
            audioLoop()
        }, "audio-record-thread").apply {
            start()
        }
    }

    private fun audioLoop() {
        val buffer = ByteBuffer.allocateDirect(4096)
        val bufferInfo = MediaCodec.BufferInfo()
        var presentationTimeUs = 0L

        while (isRecording.get()) {
            val readSize = audioRecord?.read(buffer, buffer.capacity()) ?: -1
            if (readSize <= 0) {
                continue
            }

            // 将 PCM 数据送入编码器
            val inputIndex = audioEncoder?.dequeueInputBuffer(-1) ?: continue
            if (inputIndex >= 0) {
                val inputBuffer = audioEncoder?.getInputBuffer(inputIndex) ?: continue
                inputBuffer.clear()
                inputBuffer.put(buffer)
                inputBuffer.flip()
                audioEncoder?.queueInputBuffer(inputIndex, 0, readSize, presentationTimeUs, 0)
                presentationTimeUs += (readSize.toLong() * 1_000_000) / (sampleRate * 2) // 16位单声道
            }

            // 获取编码输出
            var outputIndex = audioEncoder?.dequeueOutputBuffer(bufferInfo, 0) ?: -1
            while (outputIndex >= 0) {
                val outputBuffer = audioEncoder?.getOutputBuffer(outputIndex) ?: break
                outputBuffer.position(bufferInfo.offset)
                outputBuffer.limit(bufferInfo.offset + bufferInfo.size)

                // 等待视频轨道添加后再添加音频轨道
                if (!audioTrackAdded && firstVideoFrameWritten) {
                    val audioFormat = audioEncoder?.outputFormat ?: break
                    audioTrackIndex = muxer!!.addTrack(audioFormat)
                    audioTrackAdded = true
                }

                if (audioTrackAdded && started) {
                    muxer?.writeSampleData(audioTrackIndex, outputBuffer, bufferInfo)
                }
                audioEncoder?.releaseOutputBuffer(outputIndex, false)
                outputIndex = audioEncoder?.dequeueOutputBuffer(bufferInfo, 0) ?: -1
            }
        }
    }

    fun writeSpsPps(sps: ByteArray, pps: ByteArray) {
        this.sps = sps
        this.pps = pps
    }

    @Synchronized
    fun writeVideoSample(nalu: ByteArray, ptsUs: Long) {
        if (muxer == null) return

        if (!firstVideoFrameWritten) {
            if (sps == null || pps == null) return
            val csd0 = ByteBuffer.wrap(sps!!)
            val csd1 = ByteBuffer.wrap(pps!!)
            val format = MediaFormat.createVideoFormat(
                MediaFormat.MIMETYPE_VIDEO_AVC, width, height
            ).apply {
                setByteBuffer("csd-0", csd0)
                setByteBuffer("csd-1", csd1)
            }
            videoTrackIndex = muxer!!.addTrack(format)
            muxer!!.start()
            started = true
            firstVideoFrameWritten = true
        }

        if (!started) return

        val buffer = ByteBuffer.wrap(nalu)
        val info = MediaCodec.BufferInfo().apply {
            size = nalu.size
            offset = 0
            presentationTimeUs = ptsUs
            flags = if (nalu[4].toInt() and 0x1F == 5) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0
        }
        muxer!!.writeSampleData(videoTrackIndex, buffer, info)
    }

    @Synchronized
    fun stop() {
        isRecording.set(false)
        audioThread?.join(1000)
        try {
            audioRecord?.stop()
            audioRecord?.release()
        } catch (_: Exception) {
        }
        try {
            audioEncoder?.stop()
            audioEncoder?.release()
        } catch (_: Exception) {
        }
        audioRecord = null
        audioEncoder = null

        try {
            if (started) {
                muxer?.stop()
            }
            muxer?.release()
        } catch (_: Exception) {
        }
        muxer = null
        started = false
        firstVideoFrameWritten = false
        audioTrackAdded = false
    }
}