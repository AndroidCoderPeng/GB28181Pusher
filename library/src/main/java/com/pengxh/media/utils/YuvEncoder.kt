package com.pengxh.media.utils

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.os.Build
import android.os.Bundle
import android.util.Log
import com.pengxh.media.extensions.toNV12

/**
 * 硬编码器
 * - 不要用lazy委托此类，因为会导致 isInitialized() 时序问题，就会导致初始化状态一直不对
 *
 * 支持以下格式：
 * - GB/T 28181 要求的 Annex B + PS
 * */
class YuvEncoder() {
    private val kTag = "YuvEncoder"
    private val mimeType = MediaFormat.MIMETYPE_VIDEO_AVC
    private var width = 720
    private var height = 1280
    private var callback: H264DataCallback? = null
    private var mediaCodec: MediaCodec? = null
    private var startTimeNs = 0L
    private lateinit var nv12Bytes: ByteArray
    private val encodeLock = Any()

    @Volatile
    private var isPrepared = false

    fun isInitialized(): Boolean = isPrepared

    fun prepare(width: Int, height: Int, ts: Long, fps: Int, callback: H264DataCallback): Boolean {
        Log.d(kTag, "prepare: 初始化编码器, 宽高: $width x $height")
        this.width = width
        this.height = height
        this.callback = callback
        this.startTimeNs = ts

        // 创建 NV12 缓存
        val frameSize = width * height
        nv12Bytes = ByteArray(frameSize * 3 / 2)

        try {
            mediaCodec = MediaCodec.createEncoderByType(mimeType)
            val format = MediaFormat.createVideoFormat(mimeType, width, height).apply {
                setInteger(MediaFormat.KEY_BIT_RATE, getBitrate(width, height))
                setInteger(MediaFormat.KEY_FRAME_RATE, fps)
                setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1)
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    //禁用B帧可以降低延迟
                    setInteger(MediaFormat.KEY_MAX_B_FRAMES, 0)

                    //设置色彩标准
                    setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT709)
                    setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO)
                    setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_LIMITED)
                }
                setInteger(
                    MediaFormat.KEY_COLOR_FORMAT,
                    MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420SemiPlanar
                )
                // GB28181 必须使用 CBR
                setInteger(
                    MediaFormat.KEY_BITRATE_MODE,
                    MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR
                )
                // 使用 Baseline 兼容性最好
                setInteger(
                    MediaFormat.KEY_PROFILE,
                    MediaCodecInfo.CodecProfileLevel.AVCProfileBaseline
                )
                setInteger(MediaFormat.KEY_LEVEL, getProfileLevel(width, height, fps))
            }
            mediaCodec?.let {
                it.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
                it.start()
                Log.d(kTag, "编码器初始化成功")
                try {
                    val params = Bundle()
                    params.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0)
                    it.setParameters(params)
                    Log.d(kTag, "requested initial key frame")
                } catch (e: Exception) {
                    Log.w(kTag, "request sync frame failed: ${e.message}")
                }
            }
            isPrepared = true
            return true
        } catch (e: Exception) {
            Log.w(kTag, "编码器初始化失败: ${e.message}", e)
            return false
        }
    }

    fun encodeFrame(input: ByteArray) {
        synchronized(encodeLock) {
            if (!isPrepared) return

            if (mediaCodec == null) return

            // encodeFrame size: 3110400
            val expected = width * height * 3 / 2
            if (input.size < expected) {
                Log.w(kTag, "encodeFrame: input size ${input.size} < expected $expected, ignore")
                return
            }

            val it = mediaCodec!!
            try {
                input.toNV12(width, height, nv12Bytes)

                val inputBufferIndex = it.dequeueInputBuffer(1000)
                if (inputBufferIndex >= 0) {
                    val inputBuffer = it.getInputBuffer(inputBufferIndex)
                    if (inputBuffer != null) {
                        inputBuffer.clear()
                        inputBuffer.put(nv12Bytes)
                        it.queueInputBuffer(
                            inputBufferIndex,
                            0,
                            inputBuffer.limit(),
                            (System.nanoTime() - startTimeNs) / 1000L,
                            0
                        )
                    }
                }

                val bufferInfo = MediaCodec.BufferInfo()
                var outputBufferIndex = it.dequeueOutputBuffer(bufferInfo, 1000)
                while (outputBufferIndex >= 0) {
                    val outputBuffer = it.getOutputBuffer(outputBufferIndex)
                    if (outputBuffer != null && bufferInfo.size > 0) {
                        outputBuffer.position(bufferInfo.offset)
                        outputBuffer.limit(bufferInfo.offset + bufferInfo.size)

                        val h264Data = ByteArray(bufferInfo.size)
                        outputBuffer.get(h264Data)

                        // 回调硬编码结果
                        callback?.onYuvEncoded(h264Data, bufferInfo.presentationTimeUs)
                    }
                    it.releaseOutputBuffer(outputBufferIndex, false)
                    outputBufferIndex = it.dequeueOutputBuffer(bufferInfo, 0)
                }
            } catch (e: Exception) {
                Log.w(kTag, "编码过程中发生异常", e)
            }
        }
    }

    fun release() {
        try {
            mediaCodec?.let {
                try {
                    it.stop()
                } catch (e: Exception) {
                    Log.w(kTag, "MediaCodec stop failed", e)
                }
                try {
                    it.release()
                } catch (e: Exception) {
                    Log.w(kTag, "MediaCodec release failed", e)
                }
            }
        } finally {
            mediaCodec = null
            callback = null
            isPrepared = false
        }
        Log.d(kTag, "编码器已释放");
    }

    private fun getBitrate(width: Int, height: Int): Int {
        return when {
            width * height >= 1080 * 1920 -> 2000000  // 1080P: 2 Mbps
            width * height >= 720 * 1280 -> 1200000   // 720P: 1.2 Mbps
            else -> 800000                             // 更低分辨率: 800 Kbps
        }
    }

    /**
     * 获取编码等级
     */
    private fun getProfileLevel(width: Int, height: Int, fps: Int): Int {
        val mbWidth = (width + 15) / 16
        val mbHeight = (height + 15) / 16
        val mbPerFrame = mbWidth * mbHeight
        val mbPerSec = mbPerFrame * fps
        return when {
            mbPerFrame <= 3600 && mbPerSec <= 108000 -> MediaCodecInfo.CodecProfileLevel.AVCLevel3
            mbPerFrame <= 5120 && mbPerSec <= 192000 -> MediaCodecInfo.CodecProfileLevel.AVCLevel31
            mbPerFrame <= 8192 && mbPerSec <= 336000 -> MediaCodecInfo.CodecProfileLevel.AVCLevel4
            else -> MediaCodecInfo.CodecProfileLevel.AVCLevel41
        }
    }

    interface H264DataCallback {
        /**
         * @param bytes 编码后的 H.264 数据，是标准 AVCC 格式
         * @param ptsUs 显示时间戳（微秒）
         */
        fun onYuvEncoded(bytes: ByteArray, ptsUs: Long)
    }
}
