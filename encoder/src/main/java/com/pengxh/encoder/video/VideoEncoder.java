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

import java.nio.ByteBuffer;
import java.util.Collections;
import java.util.Objects;
import java.util.concurrent.atomic.AtomicInteger;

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
    private volatile MediaCodec mCodec;
    private HandlerThread mCodecThread;
    private Handler mCodecHandler;
    private final FrameDataCallback mDataCallback;
    private final VideoEncoderConfig mConfig;

    private final Activity mActivity;
    private volatile boolean mCodecReleased = false;
    private boolean mStarted = false;
    private final AtomicInteger mSessionGeneration = new AtomicInteger(0);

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
    public synchronized void start() {
        if (mCodecReleased) {
            Log.w(TAG, "Cannot init: engine already released");
            return;
        }
        if (mStarted) {
            Log.w(TAG, "start: already started");
            return;
        }
        mStarted = true;

        mCodecThread = new HandlerThread("CodecWorker");
        mCodecThread.start();
        mCodecHandler = new Handler(mCodecThread.getLooper());

        try {
            // 启动 GL 层，拿到相机应写入的 Surface
            mGlLayer.start();
        } catch (RuntimeException e) {
            Log.e(TAG, "GL layer start failed", e);
            notifyError(e);
            release();
            return;
        }

        if (mGlLayer.getCameraInputSurface() == null) {
            notifyError(new IllegalStateException("GL camera input surface is null"));
            release();
            return;
        }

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
                notifyError(new IllegalStateException("No matching camera found, facing=" + mConfig.getCameraFacing()));
                return;
            }

            cameraManager.openCamera(cameraId, new CameraDevice.StateCallback() {
                @Override
                public void onOpened(@NonNull CameraDevice camera) {
                    mCamera = camera;
                    Log.d(TAG, "Camera opened: " + camera.getId());
                    try {
                        configureCamera(cameraManager);
                        buildSession(null);
                    } catch (CameraAccessException | RuntimeException e) {
                        Log.e(TAG, "Camera configure failed", e);
                        notifyError(e);
                        release();
                    }
                }

                @Override
                public void onDisconnected(@NonNull CameraDevice camera) {
                    Log.w(TAG, "Camera disconnected");
                    notifyError(new IllegalStateException("Camera disconnected"));
                    release();
                }

                @Override
                public void onError(@NonNull CameraDevice camera, int error) {
                    Log.e(TAG, "Camera error: " + error);
                    notifyError(new IllegalStateException("Camera error: " + error));
                    release();
                }
            }, mCodecHandler);
        } catch (CameraAccessException | RuntimeException e) {
            notifyError(e);
        }
    }

    private void configureCamera(CameraManager cameraManager) throws CameraAccessException {
        CameraCharacteristics characteristics = cameraManager.getCameraCharacteristics(mCamera.getId());
        // 选择预览尺寸
        StreamConfigurationMap map = characteristics.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
        if (map == null) {
            throw new IllegalStateException("No stream configuration map");
        }

        // 选择预览尺寸
        Size[] sizes = map.getOutputSizes(SurfaceHolder.class);
        if (sizes == null || sizes.length == 0) {
            throw new IllegalStateException("No preview output sizes");
        }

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
     * @param readyCallback 会话 onConfigured 就绪回调；传 null 不回调
     */
    private void buildSession(SessionReadyCallback readyCallback) {
        if (mCamera == null) {
            Log.w(TAG, "Cannot build session: camera device is null");
            return;
        }

        closeCameraSession();
        final int generation = mSessionGeneration.incrementAndGet();

        try {
            // 相机只输出到 GL 层的输入 Surface（由内部 SurfaceTexture 提供）
            mCamera.createCaptureSession(Collections.singletonList(mGlLayer.getCameraInputSurface()), new CameraCaptureSession.StateCallback() {
                @Override
                public void onConfigured(@NonNull CameraCaptureSession session) {
                    if (mCodecReleased || generation != mSessionGeneration.get()) {
                        try {
                            // stop/release/新会话已使本次回调过期
                            session.close();
                        } catch (Exception ignored) {
                        }
                        return;
                    }

                    mSession = session;
                    submitPreviewRequest();
                    Log.d(TAG, "buildSession ok");

                    if (readyCallback != null) {
                        readyCallback.onSessionReady();
                    }
                }

                @Override
                public void onConfigureFailed(@NonNull CameraCaptureSession session) {
                    if (generation != mSessionGeneration.get()) {
                        return;
                    }
                    try {
                        session.close();
                    } catch (Exception ignored) {
                    }
                    // 编码启动阶段配置 session 失败：释放已创建的 codec，状态回 IDLE
                    if (mState == EncoderState.STARTING) {
                        safeReleaseCodec();
                        updateState(EncoderState.IDLE);
                    }
                    notifyError(new Exception("Camera session configure failed"));
                }
            }, mCodecHandler);
        } catch (CameraAccessException | IllegalStateException e) {
            if (mSessionGeneration.get() == generation) {
                if (mState == EncoderState.STARTING) {
                    safeReleaseCodec();
                }
                updateState(EncoderState.IDLE);
                notifyError(e);
            }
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
        } catch (CameraAccessException | IllegalStateException e) {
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

    /**
     * 请求编码器立即输出一个 IDR 帧。
     * 2100 恢复推流但编码器已在编码时，setEncodingEnable(true) 不会重启 codec，
     * 需要主动请求关键帧，避免平台从 P 帧开始解不出来。
     */
    public void requestKeyFrame() {
        mCodecHandler.post(new Runnable() {
            @Override
            public void run() {
                MediaCodec codec = mCodec;
                if (mCodecReleased || mState != EncoderState.ENCODING || codec == null) {
                    return;
                }
                Bundle bundle = new Bundle();
                bundle.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0);
                codec.setParameters(bundle);
            }
        });
    }

    private void startEncode() {
        mCodecHandler.post(new Runnable() {
            @Override
            public void run() {
                if (mCodecReleased || mState != EncoderState.IDLE) {
                    Log.d(TAG, "startEncode ignored, state=" + mState);
                    return;
                }

                updateState(EncoderState.STARTING);

                if (mCodec == null || mCodecSurface == null) {
                    if (!initCodec()) {
                        return; // initCodec 内部已清理资源、状态回 IDLE 并通知错误
                    }
                }

                buildSession(new SessionReadyCallback() {
                    @Override
                    public void onSessionReady() {
                        onSessionReadyStartCodecWork();
                    }
                });
            }
        });
    }

    private boolean initCodec() {
        MediaCodec codec = null;
        Surface surface = null;
        try {
            MediaFormat format = createVideoFormat();
            codec = MediaCodec.createEncoderByType(mCodecType.getMimeType());
            codec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
            surface = codec.createInputSurface();

            mCodec = codec;
            mCodecSurface = surface;
            mGlLayer.setEncoderOutputSurface(surface);

            Log.d(TAG, "MediaCodec initialized successfully");
            return true;
        } catch (Exception e) {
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
            return false;
        }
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
        final MediaCodec codec = mCodec;
        if (mCodecReleased || mState != EncoderState.STARTING || codec == null) {
            Log.d(TAG, "ignore stale session ready, state=" + mState);
            return;
        }

        try {
            codec.start();
            Log.d(TAG, "mCodec.start() ok");
            updateState(EncoderState.ENCODING);

            Bundle syncBundle = new Bundle();
            syncBundle.putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0);
            codec.setParameters(syncBundle);
            Log.d(TAG, "Requested sync frame");

            startDrainOutput(codec);
        } catch (Exception e) {
            safeReleaseCodec();
            updateState(EncoderState.IDLE);
            notifyError(e);
        }
    }

    private void startDrainOutput(final MediaCodec codec) {
        new Thread(new Runnable() {
            @Override
            public void run() {
                MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
                while (!mCodecReleased && mState == EncoderState.ENCODING && mCodec == codec) {
                    try {
                        int outBufferIndex = codec.dequeueOutputBuffer(info, TIMEOUT_US);
                        if (outBufferIndex >= 0) {
                            ByteBuffer buf = codec.getOutputBuffer(outBufferIndex);
                            if (buf != null && (info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) {
                                // CODEC_CONFIG 是 SPS/PPS 参数集，不是 IDR 帧；
                                // 参数集已通过 onVideoOutputFormatChanged 的 csd-0/csd-1 上报
                                codec.releaseOutputBuffer(outBufferIndex, false);
                                continue;
                            }
                            if (buf != null && info.size > 0) {
                                buf.position(0);
                                boolean key = (info.flags & MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0;
                                if (mDataCallback != null) {
                                    mDataCallback.onFrameEncoded(buf, info.size, info.presentationTimeUs, key);
                                }
                            }
                            codec.releaseOutputBuffer(outBufferIndex, false);
                        } else if (outBufferIndex == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                            Log.d(TAG, "drainOutput: output format changed: " + codec.getOutputFormat());
                            if (mDataCallback != null) {
                                mDataCallback.onVideoOutputFormatChanged(codec.getOutputFormat());
                            }
                        }
                    } catch (IllegalStateException ise) {
                        if (mCodec != codec || mState == EncoderState.STOPPING || mCodecReleased) {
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

                mSessionGeneration.incrementAndGet();
                updateState(EncoderState.STOPPING);
                safeReleaseCodec();
                updateState(EncoderState.IDLE);
                buildSession(null);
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
        mSessionGeneration.incrementAndGet();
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

        // 清掉还没执行的 startEncode/stopEncode 任务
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
