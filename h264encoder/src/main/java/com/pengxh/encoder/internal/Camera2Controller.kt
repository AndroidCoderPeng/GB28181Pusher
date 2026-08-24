package com.pengxh.encoder.internal

import android.Manifest
import android.content.Context
import android.hardware.camera2.CameraAccessException
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.hardware.camera2.params.OutputConfiguration
import android.hardware.camera2.params.SessionConfiguration
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.util.Range
import android.view.Surface
import androidx.annotation.RequiresPermission
import com.pengxh.encoder.api.CameraFacing
import com.pengxh.encoder.api.EncoderConfig
import com.pengxh.encoder.api.ErrorCode
import com.pengxh.encoder.api.H264Callback
import java.util.concurrent.Executor

/**
 * Camera2 控制器
 */
class Camera2Controller(
    private val context: Context,
    private val cfg: EncoderConfig,
    private val encoderSurface: Surface,
    private val previewSurface: Surface?,
    private val callback: H264Callback?
) {
    private var cameraDevice: CameraDevice? = null
    private var captureSession: CameraCaptureSession? = null
    private var retryCount = 0
    private val maxRetries = 3
    private val mainHandler = Handler(Looper.getMainLooper())
    private val bgThread = HandlerThread("camera-bg").apply {
        start()
    }
    private val bgHandler = Handler(bgThread.looper)

    @RequiresPermission(Manifest.permission.CAMERA)
    fun open() {
        val manager = context.getSystemService(CameraManager::class.java)
        val cameraId = selectCameraId(manager) ?: run {
            callback?.onError(ErrorCode.CAMERA_NOT_FOUND, "No suitable camera")
            return
        }

        try {
            manager.openCamera(cameraId, object : CameraDevice.StateCallback() {
                override fun onOpened(device: CameraDevice) {
                    retryCount = 0
                    cameraDevice = device
                    createCaptureSession(device)
                }

                override fun onDisconnected(device: CameraDevice) {
                    device.close()
                    callback?.onError(ErrorCode.CAMERA_DISCONNECTED, "Camera disconnected")
                }

                @RequiresPermission(Manifest.permission.CAMERA)
                override fun onError(device: CameraDevice, error: Int) {
                    device.close()
                    if (retryCount < maxRetries) {
                        retryCount++
                        mainHandler.postDelayed({
                            open()
                        }, 300L * retryCount)
                    } else {
                        callback?.onError(ErrorCode.CAMERA_ERROR, "Camera error $error")
                    }
                }
            }, mainHandler)
        } catch (e: CameraAccessException) {
            callback?.onError(ErrorCode.CAMERA_ACCESS_DENIED, e.message ?: "Camera access denied")
        } catch (_: SecurityException) {
            callback?.onError(ErrorCode.NO_CAMERA_PERMISSION, "Security exception")
        }
    }

    private fun createCaptureSession(device: CameraDevice) {
        val targets = mutableListOf(encoderSurface)
        previewSurface?.let {
            targets.add(it)
        }

        val sessionCallback = object : CameraCaptureSession.StateCallback() {
            override fun onConfigured(session: CameraCaptureSession) {
                captureSession = session
                val request = device.createCaptureRequest(CameraDevice.TEMPLATE_RECORD).apply {
                    addTarget(encoderSurface)
                    previewSurface?.let { addTarget(it) }
                    set(CaptureRequest.CONTROL_MODE, CaptureRequest.CONTROL_MODE_AUTO)
                    set(
                        CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE,
                        Range(cfg.frameRate, cfg.frameRate)
                    )
                    if (cfg.rotation != 0) {
                        set(CaptureRequest.JPEG_ORIENTATION, cfg.rotation)
                    }
                }
                session.setRepeatingRequest(request.build(), null, bgHandler)
            }

            override fun onConfigureFailed(session: CameraCaptureSession) {
                callback?.onError(ErrorCode.CAPTURE_SESSION_FAILED, "Session configure failed")
            }
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            val outputConfigs = targets.map {
                OutputConfiguration(it)
            }
            val executor = Executor { command -> bgHandler.post(command) }
            val config = SessionConfiguration(
                SessionConfiguration.SESSION_REGULAR,
                outputConfigs,
                executor,
                sessionCallback
            )
            device.createCaptureSession(config)
        } else {
            @Suppress("DEPRECATION")
            device.createCaptureSession(targets, sessionCallback, bgHandler)
        }
    }

    private fun selectCameraId(manager: CameraManager): String? {
        val facing = if (cfg.cameraFacing == CameraFacing.BACK) {
            CameraCharacteristics.LENS_FACING_BACK
        } else {
            CameraCharacteristics.LENS_FACING_FRONT
        }
        for (id in manager.cameraIdList) {
            val chars = manager.getCameraCharacteristics(id)
            if (chars.get(CameraCharacteristics.LENS_FACING) == facing) {
                return id
            }
        }
        return null
    }

    fun close() {
        captureSession?.close()
        cameraDevice?.close()
        bgHandler.looper.quitSafely()
    }
}