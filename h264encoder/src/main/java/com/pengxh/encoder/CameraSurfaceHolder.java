package com.pengxh.encoder;

import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;

import androidx.annotation.NonNull;

/**
 * 预览Surface包装类，管理Surface生命周期
 */
public class CameraSurfaceHolder {
    private final SurfaceHolder surfaceHolder;
    private Surface surface;

    public CameraSurfaceHolder(SurfaceView surfaceView) {
        this.surfaceHolder = surfaceView.getHolder();
    }

    public Surface getSurface() {
        return surface;
    }

    public void setSurfaceCreatedCallback(Runnable onSurfaceReady) {
        surfaceHolder.addCallback(new SurfaceHolder.Callback() {
            @Override
            public void surfaceCreated(@NonNull SurfaceHolder holder) {
                surface = holder.getSurface();
                onSurfaceReady.run();
            }

            @Override
            public void surfaceChanged(@NonNull SurfaceHolder holder, int format, int width, int height) {
                surface = holder.getSurface();
            }

            @Override
            public void surfaceDestroyed(@NonNull SurfaceHolder holder) {
                surface = null;
            }
        });
    }

    public void release() {
        if (surfaceHolder != null) {
            surfaceHolder.removeCallback(null);
        }
        surface = null;
    }
}
