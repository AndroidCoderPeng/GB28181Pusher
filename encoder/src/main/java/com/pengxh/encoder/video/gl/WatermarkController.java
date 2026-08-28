package com.pengxh.encoder.video.gl;

import android.os.Handler;

/**
 * 水印控制器：提供显示/隐藏开关与内容更新，线程安全。
 */
public class WatermarkController {
    private final WatermarkFilter mFilter;
    private final Handler mGlHandler; // GL 线程 Handler

    private volatile boolean mEnabled;

    public WatermarkController(WatermarkFilter filter, Handler glHandler) {
        mFilter = filter;
        mGlHandler = glHandler;
    }

    /**
     * 显示/隐藏水印（可在任意线程调用）
     */
    public void setEnabled(final boolean enabled) {
        mEnabled = enabled;
        mGlHandler.post(new Runnable() {
            @Override
            public void run() {
                mFilter.setEnabled(enabled);
            }
        });
    }

    public boolean isEnabled() {
        return mEnabled;
    }

    /**
     * 设置公司名称
     */
    public void setCompany(final String company) {
        mGlHandler.post(new Runnable() {
            @Override
            public void run() {
                mFilter.setCompany(company);
            }
        });
    }

    /**
     * 设置位置
     */
    public void setLocation(final String location) {
        mGlHandler.post(new Runnable() {
            @Override
            public void run() {
                mFilter.setLocation(location);
            }
        });
    }

    /**
     * 是否显示时间
     */
    public void setShowTime(final boolean show) {
        mGlHandler.post(new Runnable() {
            @Override
            public void run() {
                mFilter.setShowTime(show);
            }
        });
    }
}
