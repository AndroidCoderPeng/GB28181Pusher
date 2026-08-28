package com.pengxh.encoder.video.gl;

import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.opengl.GLES20;
import android.opengl.GLUtils;
import android.opengl.Matrix;

import java.nio.FloatBuffer;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * 文字水印滤镜：在画面左上角叠加"公司 / 位置 / 时间"。
 * 先委托 {@link PassThroughFilter} 完成 OES→FBO 的旋转与直通，再叠加水印。
 */
public class WatermarkFilter implements EglRenderFilter {
    private final PassThroughFilter mBaseFilter = new PassThroughFilter();
    private final SimpleDateFormat sdf = new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.getDefault());

    // 水印内容（可由外部设置）
    private volatile String mCompany = "";
    private volatile String mLocation = "";
    private volatile boolean mShowTime = true;
    private volatile boolean mEnabled = true;

    // 叠加用着色器
    private int mOverlayProgram;
    private int mOverlayPosLoc;
    private int mOverlayTexLoc;
    private int mOverlayMvpLoc;
    private FloatBuffer mOverlayVertexBuffer;
    private FloatBuffer mOverlayTexCoordBuffer;

    // 水印纹理
    private int mWatermarkTexture = -1;
    private int mWatermarkWidth;
    private int mWatermarkHeight;

    // 当前帧宽高（用于定位水印）
    private int mFrameWidth;
    private int mFrameHeight;

    private final float[] mOverlayMvp = new float[16];
    private String mLastText;

    private static final float[] VERTEX = {
            -1f, -1f,
            1f, -1f,
            -1f, 1f,
            1f, 1f,
    };
    private static final float[] TEX_COORD = {
            0f, 0f,   // 左下
            1f, 0f,   // 右下
            0f, 1f,   // 左上
            1f, 1f,   // 右上
    };

    private static final String OVERLAY_VERTEX =
            "attribute vec4 aPosition;\n" +
                    "attribute vec2 aTexCoord;\n" +
                    "uniform mat4 uMvp;\n" +
                    "varying vec2 vTexCoord;\n" +
                    "void main() {\n" +
                    "  gl_Position = uMvp * aPosition;\n" +
                    "  vTexCoord = aTexCoord;\n" +
                    "}\n";

    private static final String OVERLAY_FRAGMENT =
            "precision mediump float;\n" +
                    "varying vec2 vTexCoord;\n" +
                    "uniform sampler2D sTexture;\n" +
                    "void main() {\n" +
                    "  gl_FragColor = texture2D(sTexture, vTexCoord);\n" +
                    "}\n";

    @Override
    public void init() {
        mBaseFilter.init();

        mOverlayProgram = ShaderProgram.buildProgram(OVERLAY_VERTEX, OVERLAY_FRAGMENT);
        mOverlayPosLoc = GLES20.glGetAttribLocation(mOverlayProgram, "aPosition");
        mOverlayTexLoc = GLES20.glGetAttribLocation(mOverlayProgram, "aTexCoord");
        mOverlayMvpLoc = GLES20.glGetUniformLocation(mOverlayProgram, "uMvp");
        mOverlayVertexBuffer = FloatArray.toFloatBuffer(VERTEX);
        mOverlayTexCoordBuffer = FloatArray.toFloatBuffer(TEX_COORD);
    }

    @Override
    public int onDraw(int inputTexture, float[] transformMatrix, int width, int height, long ptsUs) {
        mFrameWidth = width;
        mFrameHeight = height;

        // 先走直通（旋转 + 输出到 FBO 纹理）
        int baseTexture = mBaseFilter.onDraw(inputTexture, transformMatrix, width, height, ptsUs);

        // 水印关闭时直接返回主画面
        if (!mEnabled) {
            return baseTexture;
        }

        // 更新水印内容（含时间戳，时间每秒变化才重绘）
        String text = buildWatermarkText();
        updateWatermarkTexture(text);

        // 叠加水印到主画面（渲染到同一个 FBO 上）
        drawOverlay();

        return baseTexture; // 叠加后仍在 baseTexture 对应的 FBO 上
    }

    /**
     * 构造水印文本：公司 / 位置 / 时间
     */
    private String buildWatermarkText() {
        StringBuilder builder = new StringBuilder();
        if (mCompany != null && !mCompany.isEmpty()) {
            builder.append(mCompany);
        }
        if (mLocation != null && !mLocation.isEmpty()) {
            if (builder.length() > 0) {
                builder.append("\n");
            }
            builder.append(mLocation);
        }
        if (mShowTime) {
            String time = sdf.format(new Date());
            if (builder.length() > 0) {
                builder.append("\n");
            }
            builder.append(time);
        }
        return builder.toString();
    }

    /**
     * 将文字绘制成 Bitmap 并上传为 GL 纹理（内容变化时才重绘）
     */
    private void updateWatermarkTexture(String text) {
        if (text == null || text.isEmpty()) {
            return;
        }
        // 缓存上次内容，避免每帧重绘
        if (text.equals(mLastText) && mWatermarkTexture != -1) {
            return;
        }
        mLastText = text;

        Bitmap bitmap = createWatermarkBitmap(text);
        mWatermarkWidth = bitmap.getWidth();
        mWatermarkHeight = bitmap.getHeight();

        if (mWatermarkTexture == -1) {
            int[] tex = new int[1];
            GLES20.glGenTextures(1, tex, 0);
            mWatermarkTexture = tex[0];
        }

        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, mWatermarkTexture);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE);
        GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE);
        GLUtils.texImage2D(GLES20.GL_TEXTURE_2D, 0, bitmap, 0);
        bitmap.recycle();
    }

    /**
     * 用 Canvas 绘制水印文字图片（带半透明黑底，白字）
     */
    private Bitmap createWatermarkBitmap(String text) {
        // 获取屏幕密度，用于提高 Bitmap 分辨率
        float density = Resources.getSystem().getDisplayMetrics().density;

        Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        textPaint.setColor(Color.WHITE);
        textPaint.setTextSize(16f * density);
        textPaint.setTypeface(Typeface.DEFAULT);

        Paint bgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        bgPaint.setColor(Color.argb(120, 0, 0, 0));

        // 按行拆分
        String[] lines = text.split("\n");

        // 计算最大行宽
        float maxLineWidth = 0f;
        for (String line : lines) {
            float w = textPaint.measureText(line);
            if (w > maxLineWidth) {
                maxLineWidth = w;
            }
        }

        Paint.FontMetrics fm = textPaint.getFontMetrics();
        float lineHeight = fm.descent - fm.ascent;
        int lineCount = lines.length;

        int padding = 16;
        int width = (int) (maxLineWidth + padding * 2);
        int height = (int) (lineHeight * lineCount + padding * 2);

        Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(bitmap);

        // 绘制半透明黑底
        canvas.drawRoundRect(0f, 0f, width, height, height / 10f, height / 10f, bgPaint);

        // 逐行绘制，垂直居中
        float top = padding - fm.ascent;
        for (String line : lines) {
            canvas.drawText(line, padding, top, textPaint);
            top += lineHeight;
        }

        return bitmap;
    }

    /**
     * 把水印纹理叠加到主画面 FBO 上（混合，开启透明度）
     */
    private void drawOverlay() {
        if (mWatermarkTexture == -1 || mFrameWidth <= 0 || mFrameHeight <= 0) {
            return;
        }

        // 重新绑定主画面 FBO，继续在其上叠加水印
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, mBaseFilter.getFrameBuffer());
        GLES20.glViewport(0, 0, mFrameWidth, mFrameHeight);

        GLES20.glUseProgram(mOverlayProgram);
        GLES20.glEnable(GLES20.GL_BLEND);
        GLES20.glBlendFunc(GLES20.GL_ONE, GLES20.GL_ONE_MINUS_SRC_ALPHA);

        // 计算水印在画面底部的位置和大小（按帧宽等比缩放）
        buildOverlayMvp();

        GLES20.glActiveTexture(GLES20.GL_TEXTURE0);
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, mWatermarkTexture);
        GLES20.glUniform1i(GLES20.glGetUniformLocation(mOverlayProgram, "sTexture"), 0);
        GLES20.glUniformMatrix4fv(mOverlayMvpLoc, 1, false, mOverlayMvp, 0);

        GLES20.glEnableVertexAttribArray(mOverlayPosLoc);
        GLES20.glVertexAttribPointer(mOverlayPosLoc, 2, GLES20.GL_FLOAT, false, 0, mOverlayVertexBuffer);
        GLES20.glEnableVertexAttribArray(mOverlayTexLoc);
        GLES20.glVertexAttribPointer(mOverlayTexLoc, 2, GLES20.GL_FLOAT, false, 0, mOverlayTexCoordBuffer);

        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);

        GLES20.glDisableVertexAttribArray(mOverlayPosLoc);
        GLES20.glDisableVertexAttribArray(mOverlayTexLoc);
        GLES20.glDisable(GLES20.GL_BLEND);
        GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, 0);
    }

    /**
     * 计算水印在画面底部居中、宽约占画面 80% 的 MVP 矩阵
     */
    private void buildOverlayMvp() {
        Matrix.setIdentityM(mOverlayMvp, 0);

        // 水印总高度占帧高约 12%（三行文字需要更大空间）
        float targetH = mFrameHeight * 0.08f;
        float scale = targetH / mWatermarkHeight;
        float targetW = mWatermarkWidth * scale;

        // 归一化到 NDC 半宽/半高
        float halfW = targetW / mFrameWidth;
        float halfH = targetH / mFrameHeight;

        // 左上角（注意：画面经 uTransformMatrix 旋转后 Y 轴反向）
        // 顶部对应 NDC 的负 Y，左侧对应负 X
        float centerX = -1.0f + halfW + 0.03f;   // 距左边 3%
        float centerY = -1.0f + halfH + 0.03f;   // 距顶部 3%（Y 反向，顶部是 -1）

        // 先缩放，再平移（平移量直接是 NDC 中心坐标，不要再除以 halfW/halfH）
        Matrix.translateM(mOverlayMvp, 0, centerX, centerY, 0f);
        Matrix.scaleM(mOverlayMvp, 0, halfW, halfH, 1.0f);
    }

    /**
     * 设置公司名称
     */
    public void setCompany(String company) {
        this.mCompany = company;
        this.mLastText = null;
    }

    /**
     * 设置位置
     */
    public void setLocation(String location) {
        this.mLocation = location;
        this.mLastText = null;
    }

    /**
     * 是否显示时间
     */
    public void setShowTime(boolean show) {
        this.mShowTime = show;
        this.mLastText = null;
    }

    /**
     * 水印总开关
     */
    public void setEnabled(boolean enabled) {
        this.mEnabled = enabled;
    }

    public boolean isEnabled() {
        return mEnabled;
    }

    @Override
    public void release() {
        mBaseFilter.release();
        if (mWatermarkTexture != -1) {
            GLES20.glDeleteTextures(1, new int[]{mWatermarkTexture}, 0);
            mWatermarkTexture = -1;
        }
        if (mOverlayProgram != 0) {
            GLES20.glDeleteProgram(mOverlayProgram);
            mOverlayProgram = 0;
        }
    }
}
