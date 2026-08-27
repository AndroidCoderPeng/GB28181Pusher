package com.pengxh.encoder;

import android.graphics.SurfaceTexture;
import android.view.Surface;
import android.view.TextureView;

import androidx.annotation.NonNull;

public class TextureViewPreviewTarget implements IPreviewTarget {
    private final TextureView mTextureView;
    private Surface mSurface;
    private SurfaceTexture mSurfaceTexture;

    public TextureViewPreviewTarget(TextureView textureView) {
        mTextureView = textureView;
    }

    @Override
    public Surface getSurface() {
        return mSurface;
    }

    @Override
    public void setFixedSize(int width, int height) {
        if (mSurfaceTexture != null) {
            mSurfaceTexture.setDefaultBufferSize(width, height);
        }
    }

    @Override
    public void setSurfaceReadyCallback(Runnable onReady) {
        mTextureView.setSurfaceTextureListener(new TextureView.SurfaceTextureListener() {
            @Override
            public void onSurfaceTextureAvailable(@NonNull SurfaceTexture surfaceTexture, int width, int height) {
                mSurfaceTexture = surfaceTexture;
                mSurface = new Surface(surfaceTexture);
                if (onReady != null) {
                    onReady.run();
                }
            }

            @Override
            public void onSurfaceTextureSizeChanged(@NonNull SurfaceTexture surface, int width, int height) {
            }

            @Override
            public boolean onSurfaceTextureDestroyed(@NonNull SurfaceTexture surface) {
                // 不要在这里置空 mSurfaceTexture，destroyed 后 setDefaultBufferSize 由 available 重建
                mSurface = null;
                return true;
            }

            @Override
            public void onSurfaceTextureUpdated(@NonNull SurfaceTexture surface) {
            }
        });
    }

    @Override
    public void release() {
        if (mSurface != null) {
            mSurface.release();
            mSurface = null;
        }
        mSurfaceTexture = null;
        mTextureView.setSurfaceTextureListener(null);
    }
}
