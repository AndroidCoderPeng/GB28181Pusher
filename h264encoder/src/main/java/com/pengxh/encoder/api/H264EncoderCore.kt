package com.pengxh.encoder.api

import android.Manifest
import android.content.Context
import android.view.Surface
import androidx.annotation.RequiresPermission
import com.pengxh.encoder.internal.Camera2Controller
import com.pengxh.encoder.internal.EncoderEngine
import com.pengxh.encoder.internal.Recorder
import com.pengxh.encoder.util.PermissionHelper
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

/**
 * H264 编码器核心类
 */
class H264EncoderCore private constructor(private val context: Context) {
    private var config: EncoderConfig? = null
    private var callback: H264Callback? = null
    private var cameraCtrl: Camera2Controller? = null
    private var encoderEngine: EncoderEngine? = null
    private var recorder: Recorder? = null
    private var previewSurface: Surface? = null
    private var state = EncoderState.IDLE
    private val lock = ReentrantLock()

    companion object {
        @JvmStatic
        fun create(context: Context) = H264EncoderCore(context.applicationContext)
    }

    fun configure(cfg: EncoderConfig): H264EncoderCore {
        lock.withLock {
            check(state == EncoderState.IDLE) {
                "Cannot configure after start"
            }
            this.config = cfg
        }
        return this
    }

    fun setCallback(callback: H264Callback): H264EncoderCore {
        this.callback = callback
        return this
    }

    /**
     * 设置预览 Surface，必须在 start() 之前调用
     * */
    fun setPreviewSurface(surface: Surface): H264EncoderCore {
        lock.withLock {
            check(state == EncoderState.IDLE) {
                "Cannot set preview surface after start"
            }
            this.previewSurface = surface
        }
        return this
    }

    /**
     * 开始录像（含音频），文件格式必须以 .mp4 结尾
     * */
    @RequiresPermission(Manifest.permission.RECORD_AUDIO)
    fun startRecording(outputPath: String) {
        lock.withLock {
            if (state != EncoderState.RUNNING) {
                callback?.onError(ErrorCode.RECORDER_ERROR, "Encoder not running")
                return
            }
            if (recorder != null) {
                callback?.onError(ErrorCode.RECORDER_ERROR, "Already recording")
                return
            }
            val cfg = config ?: return
            recorder = Recorder(outputPath, cfg.width, cfg.height)
            recorder?.start()
        }
    }

    /**
     * 停止录像
     * */
    fun stopRecording() {
        lock.withLock {
            recorder?.stop()
            recorder = null
        }
    }

    @RequiresPermission(Manifest.permission.CAMERA)
    fun start() {
        val cfg: EncoderConfig
        lock.withLock {
            cfg = config ?: throw IllegalStateException("Not configured")
            if (state != EncoderState.IDLE) {
                return
            }
            state = EncoderState.CONFIGURING
        }

        if (!PermissionHelper.hasCamera(context)) {
            callback?.onError(ErrorCode.NO_CAMERA_PERMISSION, "Camera permission not granted")
            updateState(EncoderState.ERROR)
            return
        }

        encoderEngine = EncoderEngine(cfg, internalCallback)
        try {
            encoderEngine!!.prepare()
        } catch (e: Exception) {
            callback?.onError(ErrorCode.ENCODER_INIT_FAILED, e.message ?: "Encoder init failed")
            updateState(EncoderState.ERROR)
            return
        }

        cameraCtrl = Camera2Controller(
            context, cfg, encoderEngine!!.inputSurface, previewSurface, internalCallback
        )
        try {
            cameraCtrl?.open()
            updateState(EncoderState.RUNNING)
        } catch (e: Exception) {
            encoderEngine?.release()
            callback?.onError(ErrorCode.CAMERA_OPEN_FAILED, e.message ?: "Camera open failed")
            updateState(EncoderState.ERROR)
        }
    }

    fun stop() {
        lock.withLock {
            if (state == EncoderState.IDLE || state == EncoderState.STOPPED) return
            state = EncoderState.STOPPED
        }
        stopRecording()
        cameraCtrl?.close()
        encoderEngine?.release()
        cameraCtrl = null
        encoderEngine = null
    }

    @RequiresPermission(Manifest.permission.CAMERA)
    fun switchCamera() {
        // 先停止，重新配置 cameraFacing 取反，再 start
        val currentFacing = config?.cameraFacing ?: return
        val newFacing = if (currentFacing == CameraFacing.BACK) {
            CameraFacing.FRONT
        } else {
            CameraFacing.BACK
        }
        stop()
        config = config?.copy(cameraFacing = newFacing)
        start()
    }

    fun requestKeyFrame() {
        encoderEngine?.requestKeyFrame()
    }

    fun release() {
        stop()
    }

    // 内部回调，负责将 NALU 分发给外部回调以及录像模块
    private val internalCallback = object : H264Callback {
        override fun onNaluSegmented(h264: ByteArray, ptsUs: Long) {
            // 转发给外部回调
            callback?.onNaluSegmented(h264, ptsUs)
            // 同时写入录像文件
            recorder?.writeVideoSample(h264, ptsUs)
        }

        override fun onSpsPpsExtracted(sps: ByteArray, pps: ByteArray) {
            callback?.onSpsPpsExtracted(sps, pps)
            recorder?.writeSpsPps(sps, pps)
        }

        override fun onError(code: Int, msg: String) {
            callback?.onError(code, msg)
        }

        override fun onStateChanged(state: EncoderState) {
            callback?.onStateChanged(state)
        }
    }

    private fun updateState(newState: EncoderState) {
        synchronized(lock) {
            state = newState
        }
        callback?.onStateChanged(newState)
    }
}