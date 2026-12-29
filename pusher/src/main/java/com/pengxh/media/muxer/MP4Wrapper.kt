package com.pengxh.media.muxer

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.media.MediaMuxer
import android.util.Log
import java.io.File
import java.nio.ByteBuffer

/**
 * 视频 H.264/H.265 + 音频 AAC 封装为 MP4
 */
class MP4Wrapper private constructor(private val outputPath: String) {
    private val kTag = "MP4Wrapper"

    companion object {
        private const val MIMETYPE_VIDEO_H264 = MediaFormat.MIMETYPE_VIDEO_AVC
        private const val MIMETYPE_VIDEO_H265 = MediaFormat.MIMETYPE_VIDEO_HEVC
        private const val MIMETYPE_AUDIO_AAC = MediaFormat.MIMETYPE_AUDIO_AAC

        /**
         * 输出缓冲区大小：覆盖常见 1080p I 帧 + 余量
         * */
        private const val MAX_SAMPLE_SIZE = 2 * 1024 * 1024

        /**
         * 构建 AAC 音频轨道格式
         *
         * @param csd0 AAC AudioSpecificConfig（通常由编码器输出的 csd-0）
         * @param sampleRate 采样率
         * @param channelCount 声道数
         */
        fun buildAacFormat(csd0: ByteArray, sampleRate: Int, channelCount: Int): MediaFormat {
            val format = MediaFormat.createAudioFormat(MIMETYPE_AUDIO_AAC, sampleRate, channelCount)
            format.setInteger(
                MediaFormat.KEY_AAC_PROFILE,
                MediaCodecInfo.CodecProfileLevel.AACObjectLC
            )
            format.setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 65536)
            format.setByteBuffer("csd-0", ByteBuffer.wrap(csd0))
            return format
        }

        fun create(outputPath: String): MP4Wrapper {
            return MP4Wrapper(outputPath)
        }
    }

    private var mediaMuxer: MediaMuxer? = null
    private var videoTrackIndex = -1
    private var audioTrackIndex = -1

    /**
     * 是否等待音频轨道（两轨齐了才 start）
     * */
    private var expectAudioTrack = true

    /**
     * 是否等首个视频关键帧才 start（避免未起流就取消时留下空 MP4）
     * */
    private var startOnKeyFrame = false
    private var videoKeyFrameSeen = false

    // 每轨道上一个已写入的 pts，MediaMuxer 要求单调递增
    private var lastVideoPtsUs = -1L
    private var lastAudioPtsUs = -1L

    private val sampleBuffer: ByteBuffer = ByteBuffer.allocateDirect(MAX_SAMPLE_SIZE)
    private val bufferInfo = MediaCodec.BufferInfo()

    private var started = false
    private var released = false
    private val lock = Any()

    /**
     * 设置是否等待音频轨道，默认 true（视频+音频双轨）。
     * 若录制纯视频，设为 false 后首个视频格式设置即开始封装。
     */
    fun setExpectAudioTrack(expect: Boolean): MP4Wrapper {
        synchronized(lock) {
            expectAudioTrack = expect
        }
        return this
    }

    /**
     * 设置是否等首个视频关键帧到达才启动封装，须在 setVideoFormat 前调用。
     * 开启后从建会话到首个 IDR 之间不写任何样本，取消录制时可直接删除 0 字节残留文件。
     */
    fun setStartOnKeyFrame(enabled: Boolean): MP4Wrapper {
        synchronized(lock) {
            startOnKeyFrame = enabled
        }
        return this
    }

    /**
     * 设置视频轨道格式（H.264/H.265，必须含 csd-0/csd-1）
     *
     * 通常用 [MediaCodec.getOutputFormat] 获取
     */
    fun setVideoFormat(format: MediaFormat) {
        synchronized(lock) {
            if (released) {
                return
            }
            if (videoTrackIndex >= 0) {
                Log.w(kTag, "setVideoFormat: already added")
                return
            }
            val mime = format.getString(MediaFormat.KEY_MIME)
            if (mime != MIMETYPE_VIDEO_H264 && mime != MIMETYPE_VIDEO_H265) {
                throw IllegalArgumentException("unexpected video mime: $mime")
            }
            ensureMuxer()
            videoTrackIndex = mediaMuxer!!.addTrack(format)
            Log.i(kTag, "setVideoFormat: $mime, track=$videoTrackIndex")
            maybeStart()
        }
    }

    /**
     * 设置音频轨道格式（audio/mp4a-latm，必须含 csd-0）
     *
     * 通常用 [buildAacFormat] 由 csd-0 构建
     */
    fun setAudioFormat(format: MediaFormat) {
        synchronized(lock) {
            if (released) {
                return
            }
            if (audioTrackIndex >= 0) {
                Log.w(kTag, "setAudioFormat: already added")
                return
            }
            val mime = format.getString(MediaFormat.KEY_MIME)
            if (mime != MIMETYPE_AUDIO_AAC) {
                throw IllegalArgumentException("unexpected audio mime: $mime")
            }
            ensureMuxer()
            audioTrackIndex = mediaMuxer!!.addTrack(format)
            Log.i(kTag, "setAudioFormat: $mime, track=$audioTrackIndex")
            maybeStart()
        }
    }

    private fun ensureMuxer() {
        if (mediaMuxer == null) {
            val file = File(outputPath)
            file.parentFile?.let { if (!it.exists()) it.mkdirs() }
            mediaMuxer = MediaMuxer(outputPath, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
        }
    }

    private fun maybeStart() {
        if (started || mediaMuxer == null || (startOnKeyFrame && !videoKeyFrameSeen)) {
            return
        }
        val videoReady = videoTrackIndex >= 0
        // 需要音频时，两轨齐了才 start；不需要则视频轨道就绪即可
        val audioReady = audioTrackIndex >= 0 || !expectAudioTrack
        if (videoReady && audioReady) {
            mediaMuxer!!.start()
            started = true
            Log.i(kTag, "muxer start: video=$videoTrackIndex, audio=$audioTrackIndex")
        }
    }

    /**
     * 写入一帧视频数据（H.264/H.265 AnnexB 格式，不含 csd）
     *
     * @param data 裸帧数据
     * @param ptsUs 时间戳，单位 us
     * @param isKeyFrame 是否为关键帧（IDR）
     */
    fun writeVideoFrame(data: ByteArray, ptsUs: Long, isKeyFrame: Boolean) {
        synchronized(lock) {
            if (isKeyFrame && !videoKeyFrameSeen) {
                videoKeyFrameSeen = true
                maybeStart()
            }
        }
        writeSample(videoTrackIndex, data, ptsUs, isKeyFrame, ::checkVideoPts)
    }

    /**
     * 写入一帧 AAC 数据（裸帧，不含 ADTS 头、不含 csd）
     *
     * @param data AAC 裸帧
     * @param ptsUs 时间戳，单位 us
     */
    fun writeAudioFrame(data: ByteArray, ptsUs: Long) {
        writeSample(audioTrackIndex, data, ptsUs, false, ::checkAudioPts)
    }

    private fun checkVideoPts(ptsUs: Long): Boolean {
        val ok = ptsUs > lastVideoPtsUs
        if (ok) lastVideoPtsUs = ptsUs
        return ok
    }

    private fun checkAudioPts(ptsUs: Long): Boolean {
        val ok = ptsUs > lastAudioPtsUs
        if (ok) {
            lastAudioPtsUs = ptsUs
        }
        return ok
    }

    private fun writeSample(
        trackIndex: Int,
        data: ByteArray,
        ptsUs: Long,
        isKeyFrame: Boolean,
        ptsChecker: (Long) -> Boolean
    ) {
        synchronized(lock) {
            if (released || !started) {
                Log.w(kTag, "writeSample: muxer not ready (started=$started), track=$trackIndex")
                return
            }
            if (trackIndex < 0) {
                Log.w(kTag, "writeSample: track not added, track=$trackIndex")
                return
            }
            if (data.isEmpty()) {
                return
            }
            if (!ptsChecker(ptsUs)) {
                Log.w(kTag, "writeSample: drop non-monotonic frame, track=$trackIndex, pts=$ptsUs")
                return
            }
            if (data.size > MAX_SAMPLE_SIZE) {
                Log.w(kTag, "writeSample: frame too large ${data.size}, drop")
                return
            }

            try {
                sampleBuffer.clear()
                sampleBuffer.put(data)
                bufferInfo.apply {
                    offset = 0
                    size = data.size
                    presentationTimeUs = ptsUs
                    flags = if (isKeyFrame) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0
                }
                sampleBuffer.position(0)
                sampleBuffer.limit(data.size)
                mediaMuxer!!.writeSampleData(trackIndex, sampleBuffer, bufferInfo)
            } catch (e: Exception) {
                Log.e(kTag, "writeSample failed, track=$trackIndex", e)
            }
        }
    }

    /**
     * 停止封装并释放资源（幂等）。
     *
     * 必须调用此方法 MP4 的 moov box 才会写入，文件才可正常播放。
     * 若未写入任何有效数据，会删除输出文件避免残留空文件。
     */
    fun stopAndRelease() {
        synchronized(lock) {
            if (released) {
                return
            }
            released = true
            val hadData = started
            try {
                if (started) {
                    mediaMuxer?.stop()
                }
            } catch (e: Exception) {
                Log.e(kTag, "stop failed", e)
            } finally {
                try {
                    mediaMuxer?.release()
                } catch (e: Exception) {
                    Log.w(kTag, "release failed", e)
                }
                mediaMuxer = null
                started = false
                videoKeyFrameSeen = false
            }
            // 未成功 start（无有效数据）则清理残留文件
            val file = File(outputPath)
            if (!hadData && file.exists() && file.length() == 0L) {
                file.delete()
                Log.i(kTag, "empty file removed: $outputPath")
            }
            Log.i(kTag, "stopAndRelease: $outputPath")
        }
    }
}