package com.pengxh.encoder;

import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.TextureView;

import androidx.annotation.NonNull;

/**
 * SurfaceView 预览目标
 * <p>
 * {@link TextureView} 需要自行实现 {@link IPreviewTarget} 接口
 */
public class SurfaceViewPreviewTarget implements IPreviewTarget {
    private final SurfaceView mSurfaceView;
    private final SurfaceHolder mHolder;
    private Surface mSurface;
    private volatile int mFixedWidth;
    private volatile int mFixedHeight;
    private boolean mApplied = false;

    public SurfaceViewPreviewTarget(SurfaceView surfaceView) {
        mSurfaceView = surfaceView;
        mHolder = surfaceView.getHolder();
    }

    @Override
    public Surface getSurface() {
        return mSurface;
    }

    @Override
    public void setFixedSize(int width, int height) {
        mFixedWidth = width;
        mFixedHeight = height;
        mHolder.setFixedSize(width, height);
    }

    @Override
    public void setSurfaceReadyCallback(Runnable onReady) {
        mHolder.addCallback(new SurfaceHolder.Callback() {
            @Override
            public void surfaceCreated(@NonNull SurfaceHolder holder) {
                mSurface = holder.getSurface();
                applyFitTransform();
                if (onReady != null) {
                    onReady.run();
                }
            }

            @Override
            public void surfaceChanged(@NonNull SurfaceHolder holder, int format, int width, int height) {
                mSurface = holder.getSurface();
                applyFitTransform();
            }

            @Override
            public void surfaceDestroyed(@NonNull SurfaceHolder holder) {
                mSurface = null;
            }
        });
    }

    private void applyFitTransform() {
        if (mFixedWidth <= 0 || mFixedHeight <= 0) {
            return;
        }

        int viewWidth = mSurfaceView.getWidth();
        int viewHeight = mSurfaceView.getHeight();
        if (viewWidth <= 0 || viewHeight <= 0) {
            return;
        }

        float surfaceRatio = (float) mFixedWidth / (float) mFixedHeight;
        float viewRatio = (float) viewWidth / (float) viewHeight;

        float scaleX, scaleY;
        if (surfaceRatio > viewRatio) {
            // 画面更宽：宽度铺满，高度留黑边，垂直居中
            scaleX = 1.0f;
            scaleY = (viewWidth / surfaceRatio) / viewHeight;
        } else {
            // 画面更高：高度铺满，宽度留黑边，水平居中
            scaleY = 1.0f;
            scaleX = (viewHeight * surfaceRatio) / viewWidth;
        }

        // 应用缩放（SurfaceView 以 View 中心为缩放轴心）
        mSurfaceView.setScaleX(scaleX);
        mSurfaceView.setScaleY(scaleY);
        mApplied = true;
    }

    @Override
    public void release() {
        mHolder.removeCallback(null);
        if (mApplied) {
            // 复位缩放，避免下次复用 SurfaceView 时残留
            mSurfaceView.setScaleX(1.0f);
            mSurfaceView.setScaleY(1.0f);
            mApplied = false;
        }
        mSurface = null;
    }
}
