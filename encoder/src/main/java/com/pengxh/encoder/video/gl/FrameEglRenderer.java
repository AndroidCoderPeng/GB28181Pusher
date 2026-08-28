package com.pengxh.encoder.video.gl;

import android.graphics.SurfaceTexture;
import android.opengl.EGL14;
import android.opengl.EGLSurface;
import android.opengl.GLES11Ext;
import android.opengl.GLES20;
import android.view.Surface;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;

/**
 * 核心渲染器：负责 OES 纹理采集 → Filter 管线 → 离屏 FBO → 编码/预览双输出。
 * 所有 GL 调用都需在持有 EglCore 上下文的 GL 线程中执行。
 */
public class FrameEglRenderer {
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

    // 离屏锚点 Surface：用于 FBO 渲染阶段的 current 上下文（updateTexImage 也依赖它）
    private EGLSurface mOffscreenSurface = EGL14.EGL_NO_SURFACE;

    // 2D 纹理 → 屏幕 的着色器（把 FBO 结果输出到编码/预览）
    private int mScreenProgram;
    private int mScreenPosLoc;
    private int mScreenTexLoc;
    private FloatBuffer mScreenVertexBuffer;
    private FloatBuffer mScreenTexCoordBuffer;

    private int mWidth;
    private int mHeight;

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
                    "varying vec2 vTexCoord;\n" +
                    "void main() {\n" +
                    "  gl_Position = aPosition;\n" +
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
        // 创建离屏锚点 surface 并 makeCurrent，把 EGL 上下文绑定到当前 GL 线程
        mOffscreenSurface = mEglCore.createOffscreenSurface(1, 1);
        mEglCore.makeCurrent(mOffscreenSurface);

        mFilter = filter != null ? filter : new PassThroughFilter();
        mFilter.init();

        // 创建 OES 纹理 + SurfaceTexture
        mCameraTextureId = createOesTexture();
        mCameraTexture = new SurfaceTexture(mCameraTextureId);
        // 关键：注册新帧回调。SurfaceTexture 在 GL 线程创建，其回调也在 GL 线程的 Looper 上，
        // 因此这里可以直接执行渲染，无需跨线程投递。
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
    public void setFrameSize(int width, int height) {
        mWidth = width;
        mHeight = height;
        mCameraTexture.setDefaultBufferSize(width, height);
    }

    /**
     * 设置编码器输出 Surface（MediaCodec.createInputSurface() 的产物）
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
     * 设置预览输出 Surface（TextureView.getSurfaceTexture() 对应的 Surface）
     */
    public void setPreviewSurface(Surface surface) {
        if (mPreviewEglSurface != EGL14.EGL_NO_SURFACE) {
            mEglCore.releaseSurface(mPreviewEglSurface);
            mPreviewEglSurface = EGL14.EGL_NO_SURFACE;
        }
        if (surface != null) {
            mPreviewEglSurface = mEglCore.createWindowSurface(surface);
        }
    }

    /**
     * 渲染一帧。由 RenderLayer 在 GL 线程调用。
     */
    public void renderFrame() {
        if (mCameraTexture == null) {
            return;
        }

        // 先 current 到离屏锚点，确保 updateTexImage 与 FBO 渲染有有效 EGL 上下文
        mEglCore.makeCurrent(mOffscreenSurface);

        mCameraTexture.updateTexImage();
        mCameraTexture.getTransformMatrix(mTransformMatrix);

        // 1. 滤镜处理（输出到离屏 FBO 的纹理）
        int processedTexture = mFilter.onDraw(mCameraTextureId, mTransformMatrix, mWidth, mHeight, mCameraTexture.getTimestamp());

        // 2. 渲染到编码器
        if (mEncoderSurface != EGL14.EGL_NO_SURFACE) {
            mEglCore.makeCurrent(mEncoderSurface);
            drawTextureToScreen(processedTexture);
            mEglCore.swapBuffers(mEncoderSurface);
        }

        // 3. 渲染到预览
        if (mPreviewEglSurface != EGL14.EGL_NO_SURFACE) {
            mEglCore.makeCurrent(mPreviewEglSurface);
            drawTextureToScreen(processedTexture);
            mEglCore.swapBuffers(mPreviewEglSurface);
        }
    }

    private void drawTextureToScreen(int textureId) {
        GLES20.glViewport(0, 0, mWidth, mHeight);
        GLES20.glUseProgram(mScreenProgram);

        GLES20.glActiveTexture(GLES20.GL_TEXTURE0);
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, textureId);
        GLES20.glUniform1i(GLES20.glGetUniformLocation(mScreenProgram, "sTexture"), 0);

        GLES20.glEnableVertexAttribArray(mScreenPosLoc);
        GLES20.glVertexAttribPointer(mScreenPosLoc, 2, GLES20.GL_FLOAT, false, 0, mScreenVertexBuffer);
        GLES20.glEnableVertexAttribArray(mScreenTexLoc);
        GLES20.glVertexAttribPointer(mScreenTexLoc, 2, GLES20.GL_FLOAT, false, 0, mScreenTexCoordBuffer);

        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);

        GLES20.glDisableVertexAttribArray(mScreenPosLoc);
        GLES20.glDisableVertexAttribArray(mScreenTexLoc);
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
