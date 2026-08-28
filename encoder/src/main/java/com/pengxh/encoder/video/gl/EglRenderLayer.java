package com.pengxh.encoder.video.gl;

import android.graphics.SurfaceTexture;
import android.os.Handler;
import android.os.HandlerThread;
import android.view.Surface;
import android.view.TextureView;

import androidx.annotation.NonNull;

import java.util.concurrent.CountDownLatch;

/**
 * 相机 → 编码器之间的 OpenGL 渲染层门面。
 * 内部维护独立 GL 线程，屏蔽线程与 EGL 细节。
 */
public class EglRenderLayer {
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
     * 启动 GL 层，返回相机应写入的 Surface
     */
    public void start() {
        mEglThread = new HandlerThread("RenderThread");
        mEglThread.start();
        mEglHandler = new Handler(mEglThread.getLooper());

        final CountDownLatch latch = new CountDownLatch(1);
        mEglRenderer = new FrameEglRenderer();
        mEglHandler.post(new Runnable() {
            @Override
            public void run() {
                try {
                    mEglRenderer.init(mFilter);
                    mCameraSurface = mEglRenderer.getCameraInputSurface();
                } finally {
                    latch.countDown();
                }
            }
        });

        try {
            latch.await(); // 等待 GL 初始化完成，确保 Surface 就绪
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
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
