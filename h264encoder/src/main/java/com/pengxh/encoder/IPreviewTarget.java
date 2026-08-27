package com.pengxh.encoder;

import android.view.Surface;

public interface IPreviewTarget {
    /**
     * 获取可用Surface给Camera2会话
     */
    Surface getSurface();

    void setFixedSize(int width, int height);

    /**
     * Surface就绪回调，SurfaceView:surfaceCreated / TextureView:surfaceTextureAvailable
     */
    void setSurfaceReadyCallback(Runnable onReady);

    /**
     * 释放资源
     */
    void release();
}
