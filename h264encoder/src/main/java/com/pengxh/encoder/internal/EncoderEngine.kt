package com.pengxh.encoder.internal

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.view.Surface
import com.pengxh.encoder.api.EncoderConfig
import com.pengxh.encoder.api.ErrorCode
import com.pengxh.encoder.api.H264Callback

/**
 * 编码器引擎
 */
class EncoderEngine(private val cfg: EncoderConfig, private val callback: H264Callback?) {
    private var codec: MediaCodec? = null
    lateinit var inputSurface: Surface
        private set
    private val annexB = AnnexBConverter()
    private var sps: ByteArray? = null
    private var pps: ByteArray? = null
    private var handlerThread: HandlerThread? = null

    fun prepare() {
        val format = createMediaFormat()
        val codecName = selectHardwareEncoder() ?: "OMX.google.h264.encoder"
        codec = MediaCodec.createByCodecName(codecName)
        codec!!.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
        inputSurface = codec!!.createInputSurface()
        handlerThread = HandlerThread("enc-cb").apply {
            start()
        }
        codec!!.setCallback(encoderCallback, Handler(handlerThread!!.looper))
        codec!!.start()
    }

    private fun createMediaFormat(): MediaFormat {
        return MediaFormat.createVideoFormat(
            MediaFormat.MIMETYPE_VIDEO_AVC, cfg.width, cfg.height
        ).apply {
            setInteger(
                MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface
            )
            setInteger(MediaFormat.KEY_BIT_RATE, cfg.bitrate)
            setInteger(MediaFormat.KEY_FRAME_RATE, cfg.frameRate)
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, cfg.iFrameInterval)
            setInteger(MediaFormat.KEY_BITRATE_MODE, cfg.bitrateMode)
            // 尝试设置 profile/level（部分设备不支持会忽略）
            try {
                setString(MediaFormat.KEY_PROFILE, cfg.profile)
                setString(MediaFormat.KEY_LEVEL, cfg.level)
            } catch (_: Exception) {
            }
        }
    }

    private fun selectHardwareEncoder(): String? {
        val mime = MediaFormat.MIMETYPE_VIDEO_AVC
        val codecList = MediaCodecList(MediaCodecList.REGULAR_CODECS)
        for (info in codecList.codecInfos) {
            if (!info.isEncoder) {
                continue
            }
            for (type in info.supportedTypes) {
                if (type.equals(mime, ignoreCase = true) && !info.name.startsWith("OMX.google.")) {
                    return info.name
                }
            }
        }
        return null
    }

    private val encoderCallback = object : MediaCodec.Callback() {
        override fun onInputBufferAvailable(codec: MediaCodec, index: Int) {

        }

        override fun onOutputBufferAvailable(
            codec: MediaCodec,
            index: Int,
            info: MediaCodec.BufferInfo
        ) {
            val buf = codec.getOutputBuffer(index) ?: return
            val data = ByteArray(info.size)
            buf.position(info.offset)
            buf.get(data, 0, info.size)
            codec.releaseOutputBuffer(index, false)

            // 转换为 Annex B 并回调
            val nalus = annexB.toAnnexB(data, info)
            for (nalu in nalus) {
                // 如果是关键帧，先补 SPS/PPS
                if (nalu.type == 5 && sps != null && pps != null) {
                    callback?.onNaluSegmented(sps!!, info.presentationTimeUs)
                    callback?.onNaluSegmented(pps!!, info.presentationTimeUs)
                }
                callback?.onNaluSegmented(nalu.bytes, info.presentationTimeUs)
            }
        }

        override fun onError(codec: MediaCodec, e: MediaCodec.CodecException) {
            val errMsg = e.diagnosticInfo.takeIf {
                it.isNotEmpty()
            } ?: e.message ?: "Codec error"
            callback?.onError(ErrorCode.CODEC_ERROR, errMsg)
        }

        override fun onOutputFormatChanged(codec: MediaCodec, format: MediaFormat) {
            val csd0 = format.getByteBuffer("csd-0")
            val csd1 = format.getByteBuffer("csd-1")
            if (csd0 != null && csd1 != null) {
                sps = ByteArray(csd0.remaining()).also {
                    csd0.get(it)
                }
                pps = ByteArray(csd1.remaining()).also {
                    csd1.get(it)
                }
                callback?.onSpsPpsExtracted(sps!!, pps!!)
            }
        }
    }

    fun requestKeyFrame() {
        val bundle = Bundle().apply {
            putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0)
        }
        codec?.setParameters(bundle)
    }

    fun release() {
        try {
            codec?.stop()
        } catch (_: Exception) {
        }
        try {
            codec?.release()
        } catch (_: Exception) {
        }
        handlerThread?.quitSafely()
    }
}