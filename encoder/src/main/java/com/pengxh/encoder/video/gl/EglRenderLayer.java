package com.pengxh.encoder.video.gl;

import android.graphics.SurfaceTexture;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;
import android.view.Surface;
import android.view.TextureView;

import androidx.annotation.NonNull;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

/**
 * 相机 → 编码器之间的 OpenGL 渲染层门面。
 * 内部维护独立 GL 线程，屏蔽线程与 EGL 细节。
 */
public class EglRenderLayer {
    private static final String TAG = "EglRenderLayer";
    private final TextureView mPreviewTexture;
    private final EglRenderFilter mFilter;
    private WatermarkFilter mWatermarkFilter;
    private WatermarkController mWatermarkController;

    private HandlerThread mEglThread;
    private Handler mEglHandler;
    private FrameEglRenderer mEglRenderer;
    private Surface mCameraSurface;

    public EglRenderLayer(TextureView previewTexture, EglRenderFilter filter) {
        mPreviewTexture = previewTexture;
        mFilter = filter;
        if (filter instanceof WatermarkFilter) {
            mWatermarkFilter = (WatermarkFilter) filter;
        }
    }

    /**
     * 启动 GL 层并等待初始化完成；初始化失败或超时会抛出 IllegalStateException
     */
    public void start() {
        mEglThread = new HandlerThread("RenderThread");
        mEglThread.start();
        mEglHandler = new Handler(mEglThread.getLooper());

        final CountDownLatch latch = new CountDownLatch(1);
        final AtomicReference<Throwable> initError = new AtomicReference<>();
        mEglRenderer = new FrameEglRenderer();
        mEglHandler.post(new Runnable() {
            @Override
            public void run() {
                try {
                    mEglRenderer.init(mFilter);
                    mCameraSurface = mEglRenderer.getCameraInputSurface();
                } catch (Throwable t) {
                    Log.e(TAG, "GL init failed", t);
                    initError.set(t);
                    try {
                        mEglRenderer.release();
                    } catch (Exception ignored) {
                    }
                } finally {
                    latch.countDown();
                }
            }
        });

        boolean finished;
        try {
            finished = latch.await(3, TimeUnit.SECONDS);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            finished = false;
        }

        if (!finished || initError.get() != null) {
            // 初始化失败/超时：退出 GL 线程，向上抛出让调用方走错误回调
            mEglThread.quitSafely();
            mEglThread = null;
            mEglHandler = null;
            Throwable cause = initError.get();
            throw new IllegalStateException(finished ? "GL init failed" : "GL init timeout", cause);
        }

        // 注册预览回调：TextureView 的 SurfaceTexture 就绪后交给 GL 层
        if (mPreviewTexture != null) {
            mPreviewTexture.setSurfaceTextureListener(new TextureView.SurfaceTextureListener() {
                @Override
                public void onSurfaceTextureAvailable(@NonNull SurfaceTexture surface, int width, int height) {
                    setPreviewSurface(new Surface(surface), width, height);
                }

                @Override
                public void onSurfaceTextureSizeChanged(@NonNull SurfaceTexture surface, int width, int height) {
                    mEglHandler.post(new Runnable() {
                        @Override
                        public void run() {
                            mEglRenderer.setPreviewSize(width, height);
                        }
                    });
                }

                @Override
                public boolean onSurfaceTextureDestroyed(@NonNull SurfaceTexture surface) {
                    setPreviewSurface(null, 0, 0);
                    return true;
                }

                @Override
                public void onSurfaceTextureUpdated(@NonNull SurfaceTexture surface) {
                    // 无需处理
                }
            });

            // TextureView 在 start() 前就已就绪时不会回调 onSurfaceTextureAvailable，这里主动补设(防御性编程)
            if (mPreviewTexture.isAvailable() && mPreviewTexture.getSurfaceTexture() != null) {
                setPreviewSurface(new Surface(mPreviewTexture.getSurfaceTexture()), mPreviewTexture.getWidth(), mPreviewTexture.getHeight());
            }
        }
    }

    /**
     * 相机写入的目标 Surface（由内部 SurfaceTexture 提供）
     */
    public Surface getCameraInputSurface() {
        return mCameraSurface;
    }

    public void setFrameSize(int cameraWidth, int cameraHeight, int encodeWidth, int encodeHeight) {
        mEglHandler.post(new Runnable() {
            @Override
            public void run() {
                mEglRenderer.setFrameSize(cameraWidth, cameraHeight, encodeWidth, encodeHeight);
            }
        });
    }

    public WatermarkController getWatermarkController() {
        if (mWatermarkController == null && mWatermarkFilter != null) {
            mWatermarkController = new WatermarkController(mWatermarkFilter, mEglHandler);
        }
        return mWatermarkController;
    }

    public void setEncoderOutputSurface(Surface surface) {
        mEglHandler.post(new Runnable() {
            @Override
            public void run() {
                mEglRenderer.setEncoderOutputSurface(surface);
            }
        });
    }

    private void setPreviewSurface(Surface surface, int width, int height) {
        mEglHandler.post(new Runnable() {
            @Override
            public void run() {
                mEglRenderer.setPreviewSurface(surface, width, height);
            }
        });
    }

    public void release() {
        if (mEglHandler == null) {
            return;
        }
        mEglHandler.post(new Runnable() {
            @Override
            public void run() {
                if (mEglRenderer != null) {
                    mEglRenderer.release();
                }
            }
        });
        mEglThread.quitSafely();
    }
}
