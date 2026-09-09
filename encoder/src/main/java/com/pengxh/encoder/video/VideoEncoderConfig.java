package com.pengxh.encoder.video;

import android.hardware.camera2.CameraCharacteristics;
import android.util.Log;

import androidx.annotation.IntRange;
import androidx.annotation.NonNull;

/**
 * 编码参数配置类（不可变 + Builder 模式）
 *
 * <p>提供 {@link #createDefault()} 返回与旧版本完全一致的默认参数
 * （1280x720@30fps, 2Mbps, 1s 关键帧, CBR）。</p>
 *
 * <p>示例：
 * <pre>{@code
 * VideoEncoderConfig config = new VideoEncoderConfig.Builder()
 *         .setCameraFacing(CameraCharacteristics.LENS_FACING_BACK)
 *         .setWidth(720)
 *         .setHeight(1280)
 *         .setFrameRate(25)
 *         .setBitrate(2_000_000)
 *         .setIFrameInterval(1)
 *         .build();
 *
 * VideoEncoder engine = new VideoEncoder(activity, config, previewTarget, callback);
 * }</pre>
 * </p>
 */
public class VideoEncoderConfig {
    private static final String TAG = "VideoEncoderConfig";
    private final int cameraFacing;
    private int width;
    private int height;
    private final int frameRate;
    private final int bitrate;
    private final int iFrameInterval;

    private VideoEncoderConfig(Builder b) {
        this.cameraFacing = b.cameraFacing;
        this.width = b.width;
        this.height = b.height;
        this.frameRate = b.frameRate;
        this.bitrate = b.bitrate;
        this.iFrameInterval = b.iFrameInterval;
    }

    public static VideoEncoderConfig createDefault() {
        return new Builder().build();
    }

    public int getCameraFacing() {
        return cameraFacing;
    }

    public void updateSize(int width, int height) {
        this.width = width;
        this.height = height;
        Log.d(TAG, "updateSize: " + width + "x" + height);
    }

    public int getWidth() {
        return width;
    }

    public int getHeight() {
        return height;
    }

    public int getFrameRate() {
        return frameRate;
    }

    public int getBitrate() {
        return bitrate;
    }

    public int getIFrameInterval() {
        return iFrameInterval;
    }

    @NonNull
    @Override
    public String toString() {
        return "EncoderConfig{"
                + "facing=" + cameraFacing + ", "
                + width + "x" + height
                + "@" + frameRate + "fps,"
                + (bitrate / 1000) + "kbps,"
                + "i=" + iFrameInterval + "s"
                + '}';
    }

    public static final class Builder {
        private int cameraFacing = CameraCharacteristics.LENS_FACING_BACK;
        private int width = 720;
        private int height = 1280;
        private int frameRate = 30;
        private int bitrate = 2_000_000;
        private int iFrameInterval = 1;

        /**
         * 设置摄像头朝向，默认为后置
         */
        public Builder setCameraFacing(int cameraFacing) {
            checkArgument(cameraFacing == CameraCharacteristics.LENS_FACING_FRONT || cameraFacing == CameraCharacteristics.LENS_FACING_BACK, "cameraFacing must be LENS_FACING_FRONT or LENS_FACING_BACK");
            this.cameraFacing = cameraFacing;
            return this;
        }

        /**
         * 设置视频宽度，必须为正偶数（编码器硬性要求）
         */
        public Builder setWidth(@IntRange(from = 2) int width) {
            checkArgument(width > 0 && width % 2 == 0, "width must be a positive even number");
            this.width = width;
            return this;
        }

        /**
         * 设置视频高度，必须为正偶数
         */
        public Builder setHeight(@IntRange(from = 2) int height) {
            checkArgument(height > 0 && height % 2 == 0, "height must be a positive even number");
            this.height = height;
            return this;
        }

        /**
         * 设置帧率，必须 > 0
         */
        public Builder setFrameRate(@IntRange(from = 1) int frameRate) {
            checkArgument(frameRate > 0, "frameRate must be > 0");
            this.frameRate = frameRate;
            return this;
        }

        /**
         * 设置平均码率，bit/s，必须 > 0
         * <li>
         * 视频比特率 480P: 1-2 Mbps, 720P: 2-3 Mbps, 1080P: 3-6 Mbps
         * </li>
         */
        public Builder setBitrate(@IntRange(from = 1) int bitrate) {
            checkArgument(bitrate > 0, "bitrate must be > 0");
            this.bitrate = bitrate;
            return this;
        }

        /**
         * 设置关键帧间隔，单位秒；-1 表示仅首帧
         */
        public Builder setIFrameInterval(int iFrameInterval) {
            checkArgument(iFrameInterval >= -1, "iFrameInterval must be >= -1");
            this.iFrameInterval = iFrameInterval;
            return this;
        }

        public VideoEncoderConfig build() {
            return new VideoEncoderConfig(this);
        }

        private static void checkArgument(boolean ok, @NonNull String msg) {
            if (!ok) {
                throw new IllegalArgumentException(msg);
            }
        }
    }
}
