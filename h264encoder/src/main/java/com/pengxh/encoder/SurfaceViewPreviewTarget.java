package com.pengxh.encoder;

import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;

import androidx.annotation.NonNull;

public class SurfaceViewPreviewTarget implements IPreviewTarget {
    private final SurfaceHolder mHolder;
    private Surface mSurface;

    public SurfaceViewPreviewTarget(SurfaceView surfaceView) {
        mHolder = surfaceView.getHolder();
    }

    @Override
    public Surface getSurface() {
        return mSurface;
    }

    @Override
    public void setFixedSize(int width, int height) {
        mHolder.setFixedSize(width, height);
    }

    @Override
    public void setSurfaceReadyCallback(Runnable onReady) {
        mHolder.addCallback(new SurfaceHolder.Callback() {
            @Override
            public void surfaceCreated(@NonNull SurfaceHolder holder) {
                mSurface = holder.getSurface();
                if (onReady != null) {
                    onReady.run();
                }
            }

            @Override
            public void surfaceChanged(@NonNull SurfaceHolder holder, int format, int width, int height) {
                mSurface = holder.getSurface();
            }

            @Override
            public void surfaceDestroyed(@NonNull SurfaceHolder holder) {
                mSurface = null;
            }
        });
    }

    @Override
    public void release() {
        mHolder.removeCallback(null);
        mSurface = null;
    }
}
