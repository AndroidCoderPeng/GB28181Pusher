package com.pengxh.encoder.video.gl;

import android.opengl.GLES11Ext;
import android.opengl.GLES20;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;

/**
 * 直通滤镜：将 OES 纹理原样输出，保证画面不变。
 */
public class PassThroughFilter implements EglRenderFilter {
    private int mProgram;
    private int mFrameBuffer;
    private int mOutputTexture;
    private int mWidth;
    private int mHeight;

    // 顶点坐标（左下角原点）
    private static final float[] VERTEX = {
            -1f, -1f,
            1f, -1f,
            -1f, 1f,
            1f, 1f,
    };
    // 纹理坐标（vec4 分量，配合 uTransformMatrix 变换）
    private static final float[] TEX_COORD_VEC4 = {
            0f, 1f, 0f, 1f,
            1f, 1f, 0f, 1f,
            0f, 0f, 0f, 1f,
            1f, 0f, 0f, 1f,
    };

    private FloatBuffer mVertexBuffer;
    private FloatBuffer mTexCoordBuffer;
    private int mTransformMatrixLoc;

    private static final String VERTEX_SHADER =
            "attribute vec4 aPosition;\n" +
                    "attribute vec4 aTexCoord;\n" +
                    "uniform mat4 uTransformMatrix;\n" +
                    "varying vec2 vTexCoord;\n" +
                    "void main() {\n" +
                    "  gl_Position = aPosition;\n" +
                    "  vTexCoord = (uTransformMatrix * aTexCoord).xy;\n" +
                    "}\n";

    private static final String FRAGMENT_SHADER_OES =
            "#extension GL_OES_EGL_image_external : require\n" +
                    "precision mediump float;\n" +
                    "varying vec2 vTexCoord;\n" +
                    "uniform samplerExternalOES sTexture;\n" +
                    "void main() {\n" +
                    "  gl_FragColor = texture2D(sTexture, vTexCoord);\n" +
                    "}\n";

    @Override
    public void init() {
        mProgram = ShaderProgram.buildProgram(VERTEX_SHADER, FRAGMENT_SHADER_OES);
        mVertexBuffer = toFloatBuffer(VERTEX);
        mTexCoordBuffer = toFloatBuffer(TEX_COORD_VEC4);
        mTransformMatrixLoc = GLES20.glGetUniformLocation(mProgram, "uTransformMatrix");
    }

    @Override
    public int onDraw(int inputTexture, float[] transformMatrix, int width, int height, long ptsUs) {
        if (mWidth != width || mHeight != height) {
            mWidth = width;
            mHeight = height;
            recreateFramebuffer();
        }

        // 渲染到离屏 FBO
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, mFrameBuffer);
        GLES20.glViewport(0, 0, width, height);

        GLES20.glUseProgram(mProgram);
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0);
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, inputTexture);
        GLES20.glUniform1i(GLES20.glGetUniformLocation(mProgram, "sTexture"), 0);
        GLES20.glUniformMatrix4fv(mTransformMatrixLoc, 1, false, transformMatrix, 0);

        int posLoc = GLES20.glGetAttribLocation(mProgram, "aPosition");
        int texLoc = GLES20.glGetAttribLocation(mProgram, "aTexCoord");
        GLES20.glEnableVertexAttribArray(posLoc);
        GLES20.glVertexAttribPointer(posLoc, 2, GLES20.GL_FLOAT, false, 0, mVertexBuffer);
        GLES20.glEnableVertexAttribArray(texLoc);
        GLES20.glVertexAttribPointer(texLoc, 4, GLES20.GL_FLOAT, false, 0, mTexCoordBuffer);

        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);

        GLES20.glDisableVertexAttribArray(posLoc);
        GLES20.glDisableVertexAttribArray(texLoc);
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, 0);

        return mOutputTexture;
    }

    private void recreateFramebuffer() {
        if (mFrameBuffer != 0) {
            GLES20.glDeleteFramebuffers(1, new int[]{mFrameBuffer}, 0);
        }
        if (mOutputTexture != 0) {
            GLES20.glDeleteTextures(1, new int[]{mOutputTexture}, 0);
        }

        int[] fb = new int[1];
        GLES20.glGenFramebuffers(1, fb, 0);
        mFrameBuffer = fb[0];

        int[] tex = new int[1];
        GLES20.glGenTextures(1, tex, 0);
        mOutputTexture = tex[0];

        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, mOutputTexture);
        GLES20.glTexImage2D(GLES20.GL_TEXTURE_2D, 0, GLES20.GL_RGBA, mWidth, mHeight, 0, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, null);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE);

        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, mFrameBuffer);
        GLES20.glFramebufferTexture2D(GLES20.GL_FRAMEBUFFER, GLES20.GL_COLOR_ATTACHMENT0, GLES20.GL_TEXTURE_2D, mOutputTexture, 0);
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, 0);
    }

    @Override
    public void release() {
        if (mProgram != 0) {
            GLES20.glDeleteProgram(mProgram);
            mProgram = 0;
        }
        if (mFrameBuffer != 0) {
            GLES20.glDeleteFramebuffers(1, new int[]{mFrameBuffer}, 0);
            mFrameBuffer = 0;
        }
        if (mOutputTexture != 0) {
            GLES20.glDeleteTextures(1, new int[]{mOutputTexture}, 0);
            mOutputTexture = 0;
        }
    }

    private static FloatBuffer toFloatBuffer(float[] data) {
        FloatBuffer buffer = ByteBuffer.allocateDirect(data.length * 4)
                .order(ByteOrder.nativeOrder())
                .asFloatBuffer();
        buffer.put(data).position(0);
        return buffer;
    }
}
