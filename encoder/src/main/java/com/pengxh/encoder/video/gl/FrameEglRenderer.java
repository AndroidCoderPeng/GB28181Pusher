package com.pengxh.encoder.video.gl;

import android.graphics.SurfaceTexture;
import android.opengl.EGL14;
import android.opengl.EGLSurface;
import android.opengl.GLES11Ext;
import android.opengl.GLES20;
import android.opengl.Matrix;
import android.view.Surface;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;

/**
 * 核心渲染器：负责 OES 纹理采集 → Filter 管线 → 离屏 FBO → 编码/预览双输出。
 * 所有 GL 调用都需在持有 EglCore 上下文的 GL 线程中执行。
 */
public class FrameEglRenderer {
    private static final String TAG = "FrameEglRenderer";
    private final EglCore mEglCore;
    private EglRenderFilter mFilter;

    // 相机输入
    private SurfaceTexture mCameraTexture;
    private Surface mCameraSurface;
    private final float[] mTransformMatrix = new float[16];

    // 相机 OES 纹理
    private int mCameraTextureId = -1;

    // 输出目标
    private EGLSurface mEncoderSurface = EGL14.EGL_NO_SURFACE;
    private EGLSurface mPreviewEglSurface = EGL14.EGL_NO_SURFACE;
    private EGLSurface mOffscreenSurface = EGL14.EGL_NO_SURFACE;

    // 2D 纹理 → 屏幕 的着色器（把 FBO 结果输出到编码/预览）
    private int mScreenProgram;
    private int mScreenPosLoc;
    private int mScreenTexLoc;
    private FloatBuffer mScreenVertexBuffer;
    private FloatBuffer mScreenTexCoordBuffer;
    private int mScreenMvpLoc;
    private final float[] mScreenMvp = new float[16];

    // 预览 surface 的真实尺寸
    private int mPreviewWidth;
    private int mPreviewHeight;
    private int mEncodeWidth;
    private int mEncodeHeight;

    private static final float[] VERTEX = {
            -1f, -1f,
            1f, -1f,
            -1f, 1f,
            1f, 1f,
    };
    private static final float[] TEX_COORD = {
            0f, 1f,
            1f, 1f,
            0f, 0f,
            1f, 0f,
    };

    private static final String SCREEN_VERTEX_SHADER =
            "attribute vec4 aPosition;\n" +
                    "attribute vec2 aTexCoord;\n" +
                    "uniform mat4 uMvp;\n" +
                    "varying vec2 vTexCoord;\n" +
                    "void main() {\n" +
                    "  gl_Position = uMvp * aPosition;\n" +
                    "  vTexCoord = aTexCoord;\n" +
                    "}\n";

    private static final String SCREEN_FRAGMENT_SHADER =
            "precision mediump float;\n" +
                    "varying vec2 vTexCoord;\n" +
                    "uniform sampler2D sTexture;\n" +
                    "void main() {\n" +
                    "  gl_FragColor = texture2D(sTexture, vTexCoord);\n" +
                    "}\n";

    public FrameEglRenderer() {
        mEglCore = new EglCore();
    }

    /**
     * 初始化 GL 资源，需在 GL 线程调用
     */
    public void init(EglRenderFilter filter) {
        mOffscreenSurface = mEglCore.createOffscreenSurface(1, 1);
        mEglCore.makeCurrent(mOffscreenSurface);

        mFilter = filter != null ? filter : new PassThroughFilter();
        mFilter.init();

        mCameraTextureId = createOesTexture();
        mCameraTexture = new SurfaceTexture(mCameraTextureId);
        mCameraTexture.setOnFrameAvailableListener(new SurfaceTexture.OnFrameAvailableListener() {
            @Override
            public void onFrameAvailable(SurfaceTexture surfaceTexture) {
                renderFrame();
            }
        });
        mCameraSurface = new Surface(mCameraTexture);

        // 初始化 2D 屏幕着色器
        initScreenProgram();
    }

    private void initScreenProgram() {
        mScreenProgram = ShaderProgram.buildProgram(SCREEN_VERTEX_SHADER, SCREEN_FRAGMENT_SHADER);
        mScreenPosLoc = GLES20.glGetAttribLocation(mScreenProgram, "aPosition");
        mScreenTexLoc = GLES20.glGetAttribLocation(mScreenProgram, "aTexCoord");
        mScreenMvpLoc = GLES20.glGetUniformLocation(mScreenProgram, "uMvp");
        Matrix.setIdentityM(mScreenMvp, 0);
        mScreenVertexBuffer = toFloatBuffer(VERTEX);
        mScreenTexCoordBuffer = toFloatBuffer(TEX_COORD);
    }

    /**
     * 相机写入的目标 Surface
     */
    public Surface getCameraInputSurface() {
        return mCameraSurface;
    }

    /**
     * 设置相机帧尺寸（由 EncoderEngine 在选好预览尺寸后回调）
     */
    public void setFrameSize(int cameraWidth, int cameraHeight, int encodeWidth, int encodeHeight) {
        mEncodeWidth = encodeWidth;
        mEncodeHeight = encodeHeight;
        mCameraTexture.setDefaultBufferSize(cameraWidth, cameraHeight);
    }

    /**
     * 设置编码器输出 Surface
     */
    public void setEncoderOutputSurface(Surface surface) {
        // 释放旧的
        if (mEncoderSurface != EGL14.EGL_NO_SURFACE) {
            mEglCore.releaseSurface(mEncoderSurface);
            mEncoderSurface = EGL14.EGL_NO_SURFACE;
        }
        // null 表示移除编码输出
        if (surface != null) {
            mEncoderSurface = mEglCore.createWindowSurface(surface);
        }
    }

    /**
     * 设置预览输出 Surface
     */
    public void setPreviewSurface(Surface surface, int width, int height) {
        mPreviewWidth = width;
        mPreviewHeight = height;
        if (mPreviewEglSurface != EGL14.EGL_NO_SURFACE) {
            mEglCore.releaseSurface(mPreviewEglSurface);
            mPreviewEglSurface = EGL14.EGL_NO_SURFACE;
        }
        if (surface != null) {
            mPreviewEglSurface = mEglCore.createWindowSurface(surface);
        }
    }

    /**
     * 预览 surface 尺寸变化时更新（用于重新计算适配矩阵）
     */
    public void setPreviewSize(int width, int height) {
        mPreviewWidth = width;
        mPreviewHeight = height;
    }

    /**
     * 渲染一帧。由 RenderLayer 在 GL 线程调用。
     */
    public void renderFrame() {
        if (mCameraTexture == null) {
            return;
        }

        mEglCore.makeCurrent(mOffscreenSurface);

        mCameraTexture.updateTexImage();
        mCameraTexture.getTransformMatrix(mTransformMatrix);

        // 滤镜处理（输出到离屏 FBO 的纹理）
        int processedTexture = mFilter.onDraw(mCameraTextureId, mTransformMatrix, mEncodeWidth, mEncodeHeight, mCameraTexture.getTimestamp());

        // 渲染到编码器：严格 720x1280，viewport = 帧尺寸，不做缩放
        if (mEncoderSurface != EGL14.EGL_NO_SURFACE) {
            mEglCore.makeCurrent(mEncoderSurface);
            drawTextureToScreen(processedTexture, mEncodeWidth, mEncodeHeight, null);
            mEglCore.swapBuffers(mEncoderSurface);
        }

        // 渲染到预览：铺满真实 surface，等比缩放居中
        if (mPreviewEglSurface != EGL14.EGL_NO_SURFACE) {
            mEglCore.makeCurrent(mPreviewEglSurface);
            buildFitMatrix(mScreenMvp, mEncodeWidth, mEncodeHeight, mPreviewWidth, mPreviewHeight);
            drawTextureToScreen(processedTexture, mPreviewWidth, mPreviewHeight, mScreenMvp);
            mEglCore.swapBuffers(mPreviewEglSurface);
        }
    }

    private void drawTextureToScreen(int textureId, int viewportW, int viewportH, float[] mvp) {
        GLES20.glViewport(0, 0, viewportW, viewportH);
        GLES20.glUseProgram(mScreenProgram);

        GLES20.glActiveTexture(GLES20.GL_TEXTURE0);
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, textureId);
        GLES20.glUniform1i(GLES20.glGetUniformLocation(mScreenProgram, "sTexture"), 0);

        if (mvp != null) {
            GLES20.glUniformMatrix4fv(mScreenMvpLoc, 1, false, mvp, 0);
        } else {
            Matrix.setIdentityM(mScreenMvp, 0);
            GLES20.glUniformMatrix4fv(mScreenMvpLoc, 1, false, mScreenMvp, 0);
        }

        GLES20.glEnableVertexAttribArray(mScreenPosLoc);
        GLES20.glVertexAttribPointer(mScreenPosLoc, 2, GLES20.GL_FLOAT, false, 0, mScreenVertexBuffer);
        GLES20.glEnableVertexAttribArray(mScreenTexLoc);
        GLES20.glVertexAttribPointer(mScreenTexLoc, 2, GLES20.GL_FLOAT, false, 0, mScreenTexCoordBuffer);

        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);

        GLES20.glDisableVertexAttribArray(mScreenPosLoc);
        GLES20.glDisableVertexAttribArray(mScreenTexLoc);
    }

    /**
     * 计算把 (srcW,srcH) 等比适配到 (dstW,dstH) 的 MVP 矩阵。
     * 默认 CENTER_INSIDE（完整显示、留黑边），不改变比例。
     */
    private void buildFitMatrix(float[] mvp, int srcW, int srcH, int dstW, int dstH) {
        Matrix.setIdentityM(mvp, 0);
        if (srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0) {
            return;
        }

        float srcRatio = (float) srcW / srcH;   // 内容比例
        float dstRatio = (float) dstW / dstH;   // 屏幕比例

        float scaleX = 1.0f;
        float scaleY = 1.0f;

        if (srcRatio > dstRatio) {
            // 内容更宽：宽度铺满，高度按比例缩小（上下留黑边）
            scaleY = dstRatio / srcRatio;
        } else {
            // 内容更高：高度铺满，宽度按比例缩小（左右留黑边）
            scaleX = srcRatio / dstRatio;
        }

        Matrix.scaleM(mvp, 0, scaleX, scaleY, 1.0f);
    }

    public void release() {
        if (mFilter != null) {
            mFilter.release();
            mFilter = null;
        }
        if (mScreenProgram != 0) {
            GLES20.glDeleteProgram(mScreenProgram);
            mScreenProgram = 0;
        }
        if (mCameraTexture != null) {
            mCameraTexture.release();
            mCameraTexture = null;
        }
        if (mCameraSurface != null) {
            mCameraSurface.release();
            mCameraSurface = null;
        }
        mEglCore.releaseSurface(mEncoderSurface);
        mEglCore.releaseSurface(mPreviewEglSurface);
        mEglCore.releaseSurface(mOffscreenSurface);
        mEglCore.release();
    }

    private static int createOesTexture() {
        int[] tex = new int[1];
        GLES20.glGenTextures(1, tex, 0);
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, tex[0]);
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE);
        GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE);
        return tex[0];
    }

    private static FloatBuffer toFloatBuffer(float[] data) {
        FloatBuffer buffer = ByteBuffer.allocateDirect(data.length * 4).order(ByteOrder.nativeOrder()).asFloatBuffer();
        buffer.put(data).position(0);
        return buffer;
    }
}
