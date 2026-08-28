package com.pengxh.encoder.video.gl;

import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.view.Surface;

/**
 * EGL 环境封装：负责创建 EGLDisplay / EGLContext / 离屏与窗口 EGLSurface。
 * 必须在持有该 EGL 上下文的 GL 线程中调用。
 */
public class EglCore {
    private EGLDisplay mDisplay;
    private EGLContext mContext;
    private final EGLConfig mConfig;

    public EglCore() {
        mDisplay = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
        if (mDisplay == EGL14.EGL_NO_DISPLAY) {
            throw new RuntimeException("eglGetDisplay failed");
        }
        int[] version = new int[2];
        if (!EGL14.eglInitialize(mDisplay, version, 0, version, 1)) {
            throw new RuntimeException("eglInitialize failed");
        }

        int[] attribList = {
                EGL14.EGL_RED_SIZE, 8,
                EGL14.EGL_GREEN_SIZE, 8,
                EGL14.EGL_BLUE_SIZE, 8,
                EGL14.EGL_ALPHA_SIZE, 8,
                EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                EGL14.EGL_SURFACE_TYPE, EGL14.EGL_WINDOW_BIT,
                EGL14.EGL_NONE
        };
        EGLConfig[] configs = new EGLConfig[1];
        int[] numConfigs = new int[1];
        if (!EGL14.eglChooseConfig(mDisplay, attribList, 0, configs, 0, configs.length, numConfigs, 0)) {
            throw new RuntimeException("eglChooseConfig failed");
        }
        mConfig = configs[0];

        int[] ctxAttributes = {EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE};
        mContext = EGL14.eglCreateContext(mDisplay, mConfig, EGL14.EGL_NO_CONTEXT, ctxAttributes, 0);
        if (mContext == EGL14.EGL_NO_CONTEXT) {
            throw new RuntimeException("eglCreateContext failed");
        }
    }

    /**
     * 创建离屏 Surface（用于 FBO 渲染到编码器的中间目标）
     */
    public EGLSurface createOffscreenSurface(int width, int height) {
        int[] attribList = {
                EGL14.EGL_WIDTH, width,
                EGL14.EGL_HEIGHT, height,
                EGL14.EGL_NONE
        };
        return EGL14.eglCreatePbufferSurface(mDisplay, mConfig, attribList, 0);
    }

    /**
     * 基于外部 Surface（如 MediaCodec 输入 Surface / TextureView 的 Surface）创建窗口 Surface
     */
    public EGLSurface createWindowSurface(Surface surface) {
        int[] attribList = {EGL14.EGL_NONE};
        EGLSurface eglSurface = EGL14.eglCreateWindowSurface(mDisplay, mConfig, surface, attribList, 0);
        if (eglSurface == EGL14.EGL_NO_SURFACE) {
            throw new RuntimeException("eglCreateWindowSurface failed");
        }
        return eglSurface;
    }

    public void makeCurrent(EGLSurface draw, EGLSurface read) {
        if (!EGL14.eglMakeCurrent(mDisplay, draw, read, mContext)) {
            throw new RuntimeException("eglMakeCurrent failed");
        }
    }

    public void makeCurrent(EGLSurface draw) {
        makeCurrent(draw, draw);
    }

    public void makeNothingCurrent() {
        EGL14.eglMakeCurrent(mDisplay, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
    }

    public boolean swapBuffers(EGLSurface surface) {
        return EGL14.eglSwapBuffers(mDisplay, surface);
    }

    public void releaseSurface(EGLSurface surface) {
        if (surface != null && surface != EGL14.EGL_NO_SURFACE) {
            EGL14.eglDestroySurface(mDisplay, surface);
        }
    }

    public void release() {
        makeNothingCurrent();
        if (mContext != EGL14.EGL_NO_CONTEXT) {
            EGL14.eglDestroyContext(mDisplay, mContext);
            mContext = EGL14.EGL_NO_CONTEXT;
        }
        if (mDisplay != EGL14.EGL_NO_DISPLAY) {
            EGL14.eglTerminate(mDisplay);
            mDisplay = EGL14.EGL_NO_DISPLAY;
        }
    }
}
