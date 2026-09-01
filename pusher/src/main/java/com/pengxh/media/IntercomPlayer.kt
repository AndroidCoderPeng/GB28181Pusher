package com.pengxh.media

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * 音频对讲播放器
 *
 * - 接收下行音频数据（PCM格式）
 * - 解码后播放
 *
 * @property scope 协程作用域
 */
class IntercomPlayer(private val scope: CoroutineScope) {

    private val kTag = "IntercomPlayer"

    companion object {
        private const val SAMPLE_RATE = 8000
        private const val FRAME_SAMPLES = 160
        private const val FRAME_DURATION_MS = 20L
        private const val PRE_ROLL_FRAMES = 10
        private const val MAX_BUFFER_FRAMES = 50
    }

    private val buffer = ArrayDeque<ShortArray>(MAX_BUFFER_FRAMES)
    private val lock = Object()

    @Volatile
    private var running = false
    private var playJob: Job? = null
    private var audioTrack: AudioTrack? = null

    fun onPcmReceived(pcm: ShortArray) {
        val copy = pcm.copyOf()
        synchronized(lock) {
            if (buffer.size >= MAX_BUFFER_FRAMES) {
                buffer.removeFirst() // 丢最旧，保实时
            }
            buffer.addLast(copy)
        }
    }

    fun start() {
        if (running) {
            return
        }
        running = true
        playJob = scope.launch(Dispatchers.IO) {
            runPlayback()
        }
    }

    fun stop() {
        running = false
        playJob?.cancel()
        playJob = null
        synchronized(lock) { buffer.clear() }
        releaseAudioTrack()
    }

    private suspend fun runPlayback() {
        val track = ensureAudioTrack()
        try {
            while (currentCoroutineContext().isActive && running && bufferedFrames() < PRE_ROLL_FRAMES) {
                delay(FRAME_DURATION_MS / 2)
            }
            track.play()

            while (currentCoroutineContext().isActive && running) {
                val frame = dequeueOrNull()
                if (frame == null) {
                    track.write(ByteArray(FRAME_SAMPLES * 2), 0, FRAME_SAMPLES * 2)
                    delay(FRAME_DURATION_MS)
                    continue
                }
                track.write(frame, 0, frame.size)
                delay(FRAME_DURATION_MS)
            }
        } catch (e: Exception) {
            Log.w(kTag, "播放协程异常: ${e.message}")
        } finally {
            releaseAudioTrack()
        }
    }

    private fun ensureAudioTrack(): AudioTrack {
        audioTrack?.let { return it }
        val minBuf = AudioTrack.getMinBufferSize(
            SAMPLE_RATE, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT
        )
        val attrs = AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_MEDIA)
            .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
            .build()
        val format = AudioFormat.Builder()
            .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
            .setSampleRate(SAMPLE_RATE)
            .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
            .build()
        return AudioTrack.Builder()
            .setAudioAttributes(attrs)
            .setAudioFormat(format)
            .setBufferSizeInBytes(4 * minBuf)
            .setTransferMode(AudioTrack.MODE_STREAM)
            .build().also {
                audioTrack = it
            }
    }

    private fun bufferedFrames(): Int = synchronized(lock) {
        buffer.size
    }

    private fun dequeueOrNull(): ShortArray? = synchronized(lock) {
        if (buffer.isEmpty()) {
            null
        } else {
            buffer.removeFirst()
        }
    }

    private fun releaseAudioTrack() {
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