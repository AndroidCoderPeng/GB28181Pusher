package com.pengxh.encoder.video;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.hardware.camera2.CameraAccessException;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaFormat;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;
import android.util.Pair;
import android.util.Size;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.TextureView;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import com.pengxh.encoder.video.gl.EglRenderFilter;
import com.pengxh.encoder.video.gl.EglRenderLayer;
import com.pengxh.encoder.video.gl.WatermarkController;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.Collections;
import java.util.Objects;

/**
 * 编码引擎，基于 Camera2 + OpenGL + MediaCodec
 *
 * <p>数据流：Camera2 → SurfaceTexture(OES) → OpenGL(Filter 管线) → MediaCodec 硬编码</p>
 *
 * <p>功能特性：
 * <ul>
 *   <li>硬编码视频</li>
 *   <li>相机帧经 OpenGL 层处理后再编码，便于后续叠加滤镜/水印/旋转</li>
 *   <li>支持动态启动/停止编码</li>
 *   <li>编码参数通过 {@link VideoEncoderConfig} 注入，可灵活配置分辨率、帧率、码率、关键帧间隔</li>
 * </ul>
 *
 * <p>使用限制：
 * <ul>
 *   <li>最低 API 级别: 26 (Android 8.0)</li>
 *   <li>需要 CAMERA 权限</li>
 * </ul>
 */
public class VideoEncoder {
    private static final String TAG = "VideoEncoder";

    private volatile VideoCodecType mCodecType;
    private static final int BITRATE_MODE_CBR = MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR;

    private static final int TIMEOUT_US = 10_000;

    private volatile EncoderState mState = EncoderState.IDLE;

    // ========== Camera2 ==========
    private volatile CameraDevice mCamera;
    private volatile CameraCaptureSession mSession;
    private final EglRenderLayer mGlLayer;
    private Surface mCodecSurface;

    // ========== MediaCodec ==========
    private MediaCodec mCodec;
    private HandlerThread mCodecThread;
    private Handler mCodecHandler;
    private final FrameDataCallback mDataCallback;
    private final VideoEncoderConfig mConfig;

    private final Activity mActivity;
    private volatile boolean mCodecReleased = false;

    /**
     * MediaCodec初始化完成回调
     */
    private interface CodecInitCallback {
        void onDone(boolean success);
    }

    /**
     * CaptureSession onConfigured就绪回调
     */
    private interface SessionReadyCallback {
        void onSessionReady();
    }

    /**
     * @param activity    用于获取 CameraManager 和检查权限
     * @param config      编码参数配置，传 {@code null} 则使用 {@link VideoEncoderConfig#createDefault()}
     * @param textureView 预览用的 TextureView（预览画面由 GL 层渲染输出）
     * @param filter      帧处理滤镜，传 {@code null} 则直通不处理
     * @param codecType   硬编码器类型（H.264 / H.265）
     * @param callback    编码数据回调
     */
    public VideoEncoder(Activity activity, @Nullable VideoEncoderConfig config, @NonNull TextureView textureView, @Nullable EglRenderFilter filter, @NonNull VideoCodecType codecType, @NonNull FrameDataCallback callback) {
        mActivity = activity;
        mConfig = config != null ? config : VideoEncoderConfig.createDefault();
        mCodecType = Objects.requireNonNull(codecType, "VideoCodecType must not be null");
        mGlLayer = new EglRenderLayer(textureView, filter);
        mDataCallback = Objects.requireNonNull(callback, "VideoDataCallback must not be null");
    }

    /**
     * 初始化编码引擎
     */
    public void start() {
        if (mCodecReleased) {
            Log.w(TAG, "Cannot init: engine already released");
            return;
        }

        mCodecThread = new HandlerThread("CodecWorker");
        mCodecThread.start();
        mCodecHandler = new Handler(mCodecThread.getLooper());

        // 启动 GL 层，拿到相机应写入的 Surface
        mGlLayer.start();
        openCamera();
    }

    private void openCamera() {
        if (mActivity.checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            throw new SecurityException("Missing CAMERA permission");
        }

        CameraManager cameraManager = mActivity.getSystemService(CameraManager.class);
        try {
            String cameraId = null;
            for (String id : cameraManager.getCameraIdList()) {
                CameraCharacteristics characteristics = cameraManager.getCameraCharacteristics(id);
                Integer facing = characteristics.get(CameraCharacteristics.LENS_FACING);
                Log.d(TAG, "camera id=" + id + ", camera facing=" + facing);
                if (facing != null && facing == mConfig.getCameraFacing()) {
                    cameraId = id;
                }
            }
            if (cameraId == null) {
                throw new RuntimeException("No back camera found");
            }

            cameraManager.openCamera(cameraId, new CameraDevice.StateCallback() {
                @Override
                public void onOpened(@NonNull CameraDevice camera) {
                    mCamera = camera;
                    Log.d(TAG, "Camera opened: " + camera.getId());
                    try {
                        configureCamera(cameraManager);
                    } catch (CameraAccessException e) {
                        throw new RuntimeException(e);
                    }
                    buildSession(false, null);
                }

                @Override
                public void onDisconnected(@NonNull CameraDevice camera) {
                    Log.w(TAG, "Camera disconnected");
                    release();
                }

                @Override
                public void onError(@NonNull CameraDevice camera, int error) {
                    Log.e(TAG, "Camera error: " + error);
                    release();
                }
            }, null);
        } catch (CameraAccessException e) {
            notifyError(e);
        }
    }

    private void configureCamera(CameraManager cameraManager) throws CameraAccessException {
        CameraCharacteristics characteristics = cameraManager.getCameraCharacteristics(mCamera.getId());
        // 选择预览尺寸
        StreamConfigurationMap map = characteristics.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
        if (map == null) {
            Log.w(TAG, "No stream configuration map");
            return;
        }

        // 选择预览尺寸
        Size[] sizes = map.getOutputSizes(SurfaceHolder.class);
        Pair<Size, Boolean> result = SizeSelector.choosePreviewSize(sizes, mConfig.getWidth(), mConfig.getHeight());

        // 相机原始输出尺寸，可能是横屏 1280x720
        Size cameraSize = result.first;
        int cameraBufferWidth = cameraSize.getWidth();
        int cameraBufferHeight = cameraSize.getHeight();
        int width, height;
        if (result.second) {
            width = cameraSize.getHeight();
            height = cameraSize.getWidth();
        } else {
            width = cameraSize.getWidth();
            height = cameraSize.getHeight();
        }
        mGlLayer.setFrameSize(cameraBufferWidth, cameraBufferHeight, width, height);
    }

    /**
     * 构建 CaptureSession
     *
     * @param withEncodeSurface true=预览+编码；false=仅预览
     * @param readyCallback     会话 onConfigured 就绪回调；传 null 不回调
     */
    private void buildSession(boolean withEncodeSurface, SessionReadyCallback readyCallback) {
        if (mCamera == null) {
            Log.w(TAG, "Cannot build session: camera device is null");
            return;
        }

        closeCameraSession();

        try {
            // 相机只输出到 GL 层的输入 Surface（由内部 SurfaceTexture 提供）
            mCamera.createCaptureSession(Collections.singletonList(mGlLayer.getCameraInputSurface()), new CameraCaptureSession.StateCallback() {
                @Override
                public void onConfigured(@NonNull CameraCaptureSession session) {
                    mSession = session;
                    submitPreviewRequest();
                    Log.d(TAG, "buildSession ok, withEncode:" + withEncodeSurface);

                    if (readyCallback != null) {
                        readyCallback.onSessionReady();
                    }
                }

                @Override
                public void onConfigureFailed(@NonNull CameraCaptureSession session) {
                    notifyError(new Exception("Camera session configure failed"));
                }
            }, mCodecHandler);
        } catch (CameraAccessException e) {
            notifyError(e);
        }
    }

    private void submitPreviewRequest() {
        if (mSession == null) {
            Log.w(TAG, "Cannot submit preview request: session is null");
            return;
        }

        try {
            CaptureRequest.Builder builder = mCamera.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
            // 相机只输出到 GL 层输入 Surface
            builder.addTarget(mGlLayer.getCameraInputSurface());
            mSession.setRepeatingRequest(builder.build(), null, null);
        } catch (CameraAccessException e) {
            notifyError(e);
        }
    }

    /**
     * 设置编码状态
     *
     * @param enable true=启动编码，false=停止编码
     */
    public void setEncodingEnable(boolean enable) {
        if (enable) {
            startEncode();
        } else {
            stopEncode();
        }
    }

    private void startEncode() {
        mCodecHandler.post(new Runnable() {
            @Override
            public void run() {
                if (mCodecReleased) {
                    Log.w(TAG, "Cannot start encoding: engine released");
                    return;
                }

                synchronized (this) {
                    if (mState == EncoderState.ENCODING) {
                        Log.d(TAG, "Already encoding, skip");
                        return;
                    }
                    updateState(EncoderState.STARTING);
                }

                if (mCodec == null || mCodecSurface == null) {
                    initCodecAsync(new CodecInitCallback() {
                        @Override
                        public void onDone(boolean success) {
                            if (!success) {
                                // 失败原因已由 initCodecAsync 清理并通知上层
                                return;
                            }

                            if (mCodec == null || mCodecSurface == null) {
                                updateState(EncoderState.IDLE);
                                notifyError(new IllegalStateException("Codec init failed"));
                                return;
                            }
                            // codec 初始化完成，构建双输出 session
                            buildSession(true, new SessionReadyCallback() {
                                @Override
                                public void onSessionReady() {
                                    onSessionReadyStartCodecWork();
                                }
                            });
                        }
                    });
                } else {
                    // codec已经存在，直接重建双输出session
                    buildSession(true, new SessionReadyCallback() {
                        @Override
                        public void onSessionReady() {
                            onSessionReadyStartCodecWork();
                        }
                    });
                }
            }
        });
    }

    /**
     * 异步初始化 MediaCodec
     */
    private void initCodecAsync(CodecInitCallback callback) {
        mCodecHandler.post(new Runnable() {
            @Override
            public void run() {
                if (mCodecReleased) {
                    callback.onDone(false);
                    return;
                }

                MediaCodec codec = null;
                Surface surface = null;
                try {
                    MediaFormat format = createVideoFormat();
                    codec = MediaCodec.createEncoderByType(mCodecType.getMimeType());
                    codec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
                    surface = codec.createInputSurface();

                    mCodec = codec;
                    mCodecSurface = surface;

                    // 编码器输入 Surface 交给 GL 层作为渲染目标
                    mGlLayer.setEncoderOutputSurface(surface);

                    Log.d(TAG, "MediaCodec initialized successfully");
                    callback.onDone(true);
                } catch (Exception e) {
                    // 机型不支持编码器、参数不被接受等都会走到这里
                    if (codec != null) {
                        try {
                            codec.release();
                        } catch (Exception ignored) {
                        }
                    }

                    if (surface != null) {
                        try {
                            surface.release();
                        } catch (Exception ignored) {
                        }
                    }

                    mCodec = null;
                    mCodecSurface = null;
                    mGlLayer.setEncoderOutputSurface(null);

                    String errorMsg = "Codec initialization failed: " + e.getMessage();
                    Log.e(TAG, errorMsg, e);
                    updateState(EncoderState.IDLE);
                    notifyError(new IllegalStateException(errorMsg, e));
                    callback.onDone(false);
                }
            }
        });
    }

    /**
     * 创建视频编码格式配置
     */
    private MediaFormat createVideoFormat() {
        MediaFormat format = MediaFormat.createVideoFormat(mCodecType.getMimeType(), mConfig.getWidth(), mConfig.getHeight());

        format.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface);
        format.setInteger(MediaFormat.KEY_BIT_RATE, mConfig.getBitrate());
        format.setInteger(MediaFormat.KEY_FRAME_RATE, mConfig.getFrameRate());
        format.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, mConfig.getIFrameInterval());
        format.setInteger(MediaFormat.KEY_BITRATE_MODE, BITRATE_MODE_CBR);
        format.setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT709);
        format.setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO);
        format.setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_LIMITED);
        // 应用高级颜色设置（API 29+）
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            format.setInteger(MediaFormat.KEY_MAX_B_FRAMES, 0);
        }
        return format;
    }

    /**
     * Session 就绪后启动 MediaCodec 工作
     */
    private void onSessionReadyStartCodecWork() {
        try {
            mCodec.start();
            Log.d(TAG, "mCodec.start() ok");
            updateState(EncoderState.ENCODING);

            // start之后请求关键帧
            Bundle syncBundle = new Bundle();
            syncBundle.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0);
            mCodec.setParameters(syncBundle);
            Log.d(TAG, "Requested sync frame");

            startDrainOutput();
        } catch (Exception e) {
            updateState(EncoderState.IDLE);
            notifyError(e);
        }
    }

    private void startDrainOutput() {
        new Thread(new Runnable() {
            @Override
            public void run() {
                MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
                while (!mCodecReleased && mState == EncoderState.ENCODING) {
                    // 多线程竞态保护：循环体内判空，防止mCodec已经被release
                    final MediaCodec localCodec = mCodec;
                    if (localCodec == null) {
                        break;
                    }

                    try {
                        int outBufferIndex = localCodec.dequeueOutputBuffer(info, TIMEOUT_US);
                        if (outBufferIndex >= 0) {
                            ByteBuffer buf = localCodec.getOutputBuffer(outBufferIndex);
                            if (buf != null && (info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) {
                                buf.position(0);
                                if (mDataCallback != null) {
                                    mDataCallback.onFrameEncoded(buf, info.size, info.presentationTimeUs, true);
                                }
                                localCodec.releaseOutputBuffer(outBufferIndex, false);
                                continue;
                            }
                            if (buf != null && info.size > 0) {
                                buf.position(0);
                                boolean key = (info.flags & MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0;
                                if (mDataCallback != null) {
                                    mDataCallback.onFrameEncoded(buf, info.size, info.presentationTimeUs, key);
                                }
                            }
                            localCodec.releaseOutputBuffer(outBufferIndex, false);
                        } else if (outBufferIndex == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                            Log.d(TAG, "drainOutput: output format changed: " + localCodec.getOutputFormat());
                            if (mDataCallback != null) {
                                mDataCallback.onVideoOutputFormatChanged(localCodec.getOutputFormat());
                            }
                        }
                    } catch (IllegalStateException ise) {
                        // STOPPING状态下抛出此异常属于正常停止流程，不打印error堆栈
                        if (mState == EncoderState.STOPPING || mCodecReleased) {
                            Log.d(TAG, "drainOutput: normal stop, ignore MediaCodec closed");
                        } else {
                            Log.e(TAG, "drainOutput unexpected IllegalStateException", ise);
                            notifyError(ise);
                        }
                        break;
                    } catch (Exception e) {
                        notifyError(e);
                        break;
                    }
                }
                Log.d(TAG, "drainOutput thread exit");
            }
        }, "CodecDrainThread").start();
    }

    private void stopEncode() {
        mCodecHandler.post(new Runnable() {
            @Override
            public void run() {
                if (mCodecReleased || mState == EncoderState.IDLE) {
                    return;
                }
                updateState(EncoderState.STOPPING);
                releaseCodec();
            }
        });
    }

    /**
     * 获取当前编码状态
     */
    public EncoderState getEncoderState() {
        return mState;
    }

    /**
     * 获取水印控制器
     */
    public WatermarkController getWatermarkController() {
        return mGlLayer.getWatermarkController();
    }

    /**
     * 更新硬编码器类型（仅在未编码状态下可调用）
     */
    public void setCodecType(@NonNull VideoCodecType codecType) {
        Objects.requireNonNull(codecType, "VideoCodecType must not be null");
        if (mState == EncoderState.STARTING || mState == EncoderState.ENCODING || mState == EncoderState.STOPPING) {
            throw new IllegalStateException("Cannot switch codec while encoding, state=" + mState);
        }
        Log.d(TAG, "setCodecType: " + mCodecType + " -> " + codecType);
        mCodecType = codecType;
    }

    private void closeCameraSession() {
        CameraCaptureSession session = mSession;
        mSession = null;
        if (session != null) {
            try {
                session.stopRepeating();
            } catch (IllegalStateException e) {
                Log.i(TAG, "Session already closed by system", e);
            } catch (CameraAccessException e) {
                Log.w(TAG, "Failed to close camera session", e);
            }

            try {
                session.abortCaptures();
            } catch (IllegalStateException e) {
                Log.i(TAG, "Session already closed by system (abort)", e);
            } catch (CameraAccessException e) {
                Log.w(TAG, "Failed to abortCaptures", e);
            }

            try {
                session.close();
            } catch (Exception e) {
                Log.w(TAG, "Failed to close session", e);
            }
        }
    }

    /**
     * 更新编码状态
     */
    private void updateState(EncoderState newState) {
        EncoderState oldState = mState;
        mState = newState;
        Log.d(TAG, "State transition: " + oldState + " -> " + newState);
    }

    private void notifyError(Exception e) {
        Log.e(TAG, "Encoder error", e);
        if (mDataCallback != null) {
            mDataCallback.onEncoderError(e);
        }
    }

    /**
     * 释放所有资源
     */
    public void release() {
        if (mCodecReleased) {
            return; // 幂等保护
        }

        mCodecReleased = true;
        updateState(EncoderState.IDLE);

        closeCameraSession();
        if (mCamera != null) {
            try {
                mCamera.close();
            } catch (Exception e) {
                Log.w(TAG, "Failed to close camera", e);
            }
            mCamera = null;
        }

        // 同步释放 MediaCodec 和输入 Surface
        if (mCodec != null || mCodecSurface != null) {
            safeReleaseCodec();
        }

        // 清掉还没执行的 startEncode/stopEncode/releaseCodec 任务
        if (mCodecHandler != null) {
            mCodecHandler.removeCallbacksAndMessages(null);
        }

        if (mCodecThread != null) {
            mCodecThread.quitSafely();
            mCodecThread = null;
            mCodecHandler = null;
        }

        // 释放 GL 层
        mGlLayer.release();
    }

    /**
     * 释放 MediaCodec 相关资源
     */
    private void releaseCodec() {
        mCodecHandler.post(new Runnable() {
            @Override
            public void run() {
                safeReleaseCodec();
                updateState(EncoderState.IDLE);

                // 切回纯预览会话
                buildSession(false, null);
            }
        });
    }

    /**
     * 安全释放 MediaCodec 和 Surface
     */
    private void safeReleaseCodec() {
        // 先通知 GL 层移除编码输出目标
        mGlLayer.setEncoderOutputSurface(null);

        if (mCodec != null) {
            try {
                mCodec.stop();
            } catch (IllegalStateException e) {
                Log.w(TAG, "Codec already stopped", e);
            }
            try {
                mCodec.release();
            } catch (Exception e) {
                Log.e(TAG, "Failed to release codec", e);
            }
            mCodec = null;
        }

        if (mCodecSurface != null) {
            mCodecSurface.release();
            mCodecSurface = null;
        }

        Log.d(TAG, "Codec released");
    }
}
