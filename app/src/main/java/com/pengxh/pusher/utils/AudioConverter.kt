package com.pengxh.pusher.utils

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.util.Log
import com.pengxh.pusher.utils.G711Decoder.ALAW
import com.pengxh.pusher.utils.G711Decoder.ULAW
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs

/**
 * G.711 → PCM → 重采样 → AAC 转换器
 */
class AudioConverter private constructor(
    private val config: Config,
    private val callback: Callback
) {
    private val kTag = "AudioConverter"

    companion object {
        /**
         * AAC 每帧每声道固定 1024 个采样点
         * */
        private const val AAC_SAMPLES_PER_FRAME = 1024

        /**
         * pts 重同步阈值（us）
         * */
        private const val PTS_RESYNC_THRESHOLD_US = 100_000L

        private const val DEQUEUE_TIMEOUT_US = 10_000L
    }

    interface Callback {
        /**
         * AAC 编码器配置信息（csd-0，AudioSpecificConfig），MP4 封装时需要写入轨道格式
         */
        fun onAacConfigInfo(csd0: ByteArray)

        /**
         * 一帧 AAC 数据（裸帧，不含 ADTS 头）
         *
         * @param data AAC 数据
         * @param ptsUs 时间戳，单位 us（基于输出采样率推算）
         */
        fun onAacFrame(data: ByteArray, ptsUs: Long)

        fun onError(e: Exception)
    }

    data class Config(
        val srcSampleRate: Int,
        val dstSampleRate: Int,
        val channelCount: Int,
        val bitRate: Int,
        val g711Type: Int
    )

    private var ptsBaseUs = -1L          // 首个输入帧的 pts 基准
    private var nextExpectedPtsUs = -1L  // 按采样数推算的下一帧 pts

    private val resampleRatio = config.srcSampleRate.toDouble() / config.dstSampleRate
    private var srcPos = 0.0             // 源采样位置（小数部分为插值权重）
    private var lastSrcSample: Short = 0 // 上一块最后一个源采样点（用于跨块插值）

    private val pcmBuffer = ShortArray(AAC_SAMPLES_PER_FRAME * config.channelCount)
    private var pcmBufferedSamples = 0   // 每声道已累积样本数

    private var mediaCodec: MediaCodec? = null
    private var bufferInfo = MediaCodec.BufferInfo()
    private var configSent = false
    private var outputSampleCount = 0L   // 已输出的输出端采样数（用于 pts 推算）
    private var released = false

    init {
        require(config.channelCount == 1) { "当前仅支持单声道" }
        require(config.dstSampleRate >= config.srcSampleRate) { "仅支持上采样" }
        initCodec()
    }

    private fun initCodec() {
        val format = MediaFormat.createAudioFormat(
            MediaFormat.MIMETYPE_AUDIO_AAC, config.dstSampleRate, config.channelCount
        ).apply {
            setInteger(MediaFormat.KEY_AAC_PROFILE, MediaCodecInfo.CodecProfileLevel.AACObjectLC)
            setInteger(MediaFormat.KEY_BIT_RATE, config.bitRate)
            setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 65536)
        }
        try {
            val codec = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_AUDIO_AAC)
            codec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            codec.start()
            mediaCodec = codec
        } catch (e: Exception) {
            callback.onError(e)
        }
        Log.d(kTag, "${config.srcSampleRate}Hz -> ${config.dstSampleRate}Hz")
    }

    /**
     * 喂入一帧 G.711 数据
     *
     * @param data G.711 编码数据（每字节一个采样点）
     * @param ptsUs 该帧首个采样点的源时间戳，单位 us
     */
    fun feed(data: ByteArray, ptsUs: Long) {
        if (released || data.isEmpty()) {
            return
        }
        if (ptsBaseUs < 0) {
            ptsBaseUs = ptsUs
            nextExpectedPtsUs = ptsUs
        } else if (abs(ptsUs - nextExpectedPtsUs) > PTS_RESYNC_THRESHOLD_US) {
            // pts 跳变，重同步基准
            Log.w(kTag, "pts resync: expected=$nextExpectedPtsUs actual=$ptsUs")
            val drift = ptsUs - nextExpectedPtsUs
            ptsBaseUs += drift
            nextExpectedPtsUs = ptsUs
        }

        // G.711 → PCM
        val pcmBytes = G711Decoder.decode(data, config.g711Type)
        val pcmShorts = ShortArray(data.size)
        ByteBuffer.wrap(pcmBytes).order(ByteOrder.LITTLE_ENDIAN).asShortBuffer().get(pcmShorts)

        // 重采样 → 累积 → 编码
        val resampled = resample(pcmShorts)
        for (i in resampled.indices step config.channelCount) {
            for (ch in 0 until config.channelCount) {
                pcmBuffer[pcmBufferedSamples * config.channelCount + ch] = resampled[i + ch]
            }
            pcmBufferedSamples++
            if (pcmBufferedSamples >= AAC_SAMPLES_PER_FRAME) {
                encodePcmFrame(pcmBuffer)
                pcmBufferedSamples = 0
            }
        }

        // 推进预期 pts
        nextExpectedPtsUs += data.size * 1_000_000L / config.srcSampleRate
    }

    /**
     * 线性插值重采样（支持跨块：保留上一块最后一个采样点做衔接）
     */
    private fun resample(input: ShortArray): ShortArray {
        if (config.dstSampleRate == config.srcSampleRate) {
            return input
        }
        // 拼接历史样本，保证块边界处的插值连续
        val src = ShortArray(input.size + 1)
        src[0] = lastSrcSample
        System.arraycopy(input, 0, src, 1, input.size)
        lastSrcSample = input[input.size - 1]
        // 源采样位置（含历史样本偏移量 1）
        var pos = srcPos + 1.0

        val outCount = estimateOutCount(input.size)
        val output = ShortArray(outCount)
        var produced = 0
        while (produced < outCount) {
            val idx = pos.toInt()
            if (idx + 1 >= src.size) {
                break
            }
            val frac = (pos - idx).toFloat()
            val s0 = src[idx]
            val s1 = src[idx + 1]
            output[produced++] = (s0 + (s1 - s0) * frac).toInt().toShort()
            pos += resampleRatio
        }
        // 保存未消费的源位置（扣除历史样本偏移量 1）
        srcPos = (pos - 1.0).coerceAtLeast(0.0)
        return output.copyOf(produced)
    }

    private fun estimateOutCount(srcSamples: Int): Int {
        val total = srcPos + srcSamples
        val count = (total / resampleRatio).toInt()
        return count.coerceAtLeast(0)
    }

    /**
     * 编码一帧满缓冲 PCM
     */
    private fun encodePcmFrame(pcm: ShortArray) {
        val codec = mediaCodec ?: return

        // pts：源基准 + 已输出采样数对应的时间
        val ptsUs = ptsBaseUs + outputSampleCount * 1_000_000L / config.dstSampleRate
        outputSampleCount += AAC_SAMPLES_PER_FRAME

        val inputSize = AAC_SAMPLES_PER_FRAME * config.channelCount * 2
        val inputBuf = ByteArray(inputSize)
        for (i in 0 until AAC_SAMPLES_PER_FRAME * config.channelCount) {
            val s = pcm[i]
            inputBuf[i * 2] = (s.toInt() and 0xFF).toByte()
            inputBuf[i * 2 + 1] = (s.toInt() shr 8 and 0xFF).toByte()
        }

        try {
            var inputIndex = codec.dequeueInputBuffer(DEQUEUE_TIMEOUT_US)
            var retry = 0
            while (inputIndex < 0 && retry < 50 && !released) {
                inputIndex = codec.dequeueInputBuffer(DEQUEUE_TIMEOUT_US)
                retry++
            }
            if (inputIndex < 0) {
                Log.w(kTag, "encoder input buffer not available, dropping frame")
                return
            }
            val inBuffer = codec.getInputBuffer(inputIndex) ?: return
            inBuffer.clear()
            inBuffer.put(inputBuf)
            codec.queueInputBuffer(inputIndex, 0, inputSize, ptsUs, 0)
            drainOutput(codec, false)
        } catch (e: Exception) {
            callback.onError(e)
        }
    }

    private fun drainOutput(codec: MediaCodec, endOfStream: Boolean) {
        while (true) {
            val ts = if (endOfStream) DEQUEUE_TIMEOUT_US else 0
            val outIndex = codec.dequeueOutputBuffer(bufferInfo, ts)
            when {
                outIndex == MediaCodec.INFO_TRY_AGAIN_LATER -> {
                    if (!endOfStream) {
                        return
                    }
                }

                outIndex == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                    val outFormat = codec.outputFormat
                    val csd = outFormat.getByteBuffer("csd-0")
                    if (csd != null) {
                        val csdBytes = ByteArray(csd.remaining())
                        csd.get(csdBytes)
                        callback.onAacConfigInfo(csdBytes)
                        configSent = true
                    }
                }

                outIndex >= 0 -> {
                    val outBuffer = codec.getOutputBuffer(outIndex)
                    if (outBuffer != null && bufferInfo.size > 0) {
                        // 跳过 codec config 标记的数据（csd 会通过 INFO_OUTPUT_FORMAT_CHANGED 下发）
                        if (bufferInfo.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG == 0) {
                            val data = ByteArray(bufferInfo.size)
                            outBuffer.position(bufferInfo.offset)
                            outBuffer.limit(bufferInfo.offset + bufferInfo.size)
                            outBuffer.get(data)
                            callback.onAacFrame(data, bufferInfo.presentationTimeUs)
                        }
                    }
                    codec.releaseOutputBuffer(outIndex, false)
                    if (bufferInfo.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0) {
                        return
                    }
                }
            }
        }
    }

    /**
     * 刷出剩余不足一帧的 PCM（尾部补零凑满一帧编码），并送 EOS 排空编码器
     */
    fun flush() {
        if (released) {
            return
        }
        val codec = mediaCodec ?: return
        try {
            if (pcmBufferedSamples > 0) {
                // 尾部补零
                for (i in pcmBufferedSamples * config.channelCount until pcmBuffer.size) {
                    pcmBuffer[i] = 0
                }
                encodePcmFrame(pcmBuffer)
                pcmBufferedSamples = 0
            }
            // 发送 EOS 并排空
            var inputIndex = codec.dequeueInputBuffer(DEQUEUE_TIMEOUT_US)
            var retry = 0
            while (inputIndex < 0 && retry < 50) {
                inputIndex = codec.dequeueInputBuffer(DEQUEUE_TIMEOUT_US)
                retry++
            }
            if (inputIndex >= 0) {
                codec.queueInputBuffer(
                    inputIndex, 0, 0,
                    ptsBaseUs + outputSampleCount * 1_000_000L / config.dstSampleRate,
                    MediaCodec.BUFFER_FLAG_END_OF_STREAM
                )
                drainOutput(codec, true)
            }
        } catch (e: Exception) {
            callback.onError(e)
        }
    }

    /**
     * 释放编码器（幂等）。释放后不可再使用。
     */
    fun release() {
        if (released) {
            return
        }
        released = true
        try {
            mediaCodec?.stop()
        } catch (e: Exception) {
            Log.w(kTag, "release: stop failed", e)
        }
        try {
            mediaCodec?.release()
        } catch (e: Exception) {
            Log.w(kTag, "release: release failed", e)
        }
        mediaCodec = null
        Log.i(kTag, "release: done")
    }

    class Builder {
        private var srcSampleRate = 8000
        private var dstSampleRate = 44100
        private var channelCount = 1
        private var bitRate = 64000
        private var g711Type = ULAW

        /**
         * 源采样率，G.711 标准固定 8000
         * */
        fun setSrcSampleRate(rate: Int): Builder {
            require(rate > 0) { "srcSampleRate must be > 0" }
            srcSampleRate = rate
            return this
        }

        /**
         * 目标采样率（AAC），默认 44100
         * */
        fun setDstSampleRate(rate: Int): Builder {
            require(rate > 0) { "dstSampleRate must be > 0" }
            dstSampleRate = rate
            return this
        }

        /**
         * 声道数，默认单声道
         * */
        fun setChannelCount(count: Int): Builder {
            require(count > 0) { "channelCount must be > 0" }
            channelCount = count
            return this
        }

        /**
         * AAC 码率 bps，默认 64000
         * */
        fun setBitRate(rate: Int): Builder {
            require(rate > 0) { "bitRate must be > 0" }
            bitRate = rate
            return this
        }

        /**
         * G.711 类型：[ALAW] 或 [ULAW]，默认 [ULAW]
         * */
        fun setG711Type(type: Int): Builder {
            require(type == ALAW || type == ULAW) { "g711Type must be ALAW or ULAW" }
            g711Type = type
            return this
        }

        fun build(callback: Callback): AudioConverter {
            return AudioConverter(
                Config(srcSampleRate, dstSampleRate, channelCount, bitRate, g711Type), callback
            )
        }
    }
}
