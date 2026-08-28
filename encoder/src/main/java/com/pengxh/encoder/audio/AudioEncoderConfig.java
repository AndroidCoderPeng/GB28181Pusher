package com.pengxh.encoder.audio;

import android.media.AudioFormat;

import androidx.annotation.IntRange;
import androidx.annotation.NonNull;

/**
 * 音频编码参数配置类（不可变 + Builder 模式）
 *
 * <p>采集 + G.711 编码参数，默认 8kHz / 单声道 / 16bit / 20ms 一帧（160 样本），
 * 与 native 侧 {@code G711_FRAME_SIZE=160} 对齐。</p>
 *
 * <p>示例：
 * <pre>{@code
 * AudioEncoderConfig config = new AudioEncoderConfig.Builder()
 *         .setSampleRate(8000)
 *         .setChannelConfig(AudioFormat.CHANNEL_IN_MONO)
 *         .setAudioFormat(AudioFormat.ENCODING_PCM_16BIT)
 *         .setCodecType(AudioCodecType.G711A)
 *         .build();
 *
 * AudioEncoder engine = new AudioEncoder(config, callback);
 * engine.start();
 * }</pre>
 */
public class AudioEncoderConfig {
    private final int sampleRate;
    private final int channelConfig;
    private final int audioFormat;
    private final AudioCodecType codecType;
    private final int frameSamples;

    private AudioEncoderConfig(Builder b) {
        this.sampleRate = b.sampleRate;
        this.channelConfig = b.channelConfig;
        this.audioFormat = b.audioFormat;
        this.codecType = b.codecType;
        this.frameSamples = deriveFrameSamples(b.codecType, b.sampleRate);
    }

    public static AudioEncoderConfig createDefault() {
        return new Builder().build();
    }

    public int getSampleRate() {
        return sampleRate;
    }

    public int getChannelConfig() {
        return channelConfig;
    }

    public int getAudioFormat() {
        return audioFormat;
    }

    public AudioCodecType getCodecType() {
        return codecType;
    }

    public int getFrameSamples() {
        return frameSamples;
    }

    /**
     * 每帧时长（微秒）
     */
    public long getFrameDurationUs() {
        return frameSamples * 1_000_000L / sampleRate;
    }

    private static int deriveFrameSamples(AudioCodecType codecType, int sampleRate) {
        switch (codecType) {
            case G711A:
            case G711U:
                // 固定 20ms 一帧
                return sampleRate * 20 / 1000;
            case AAC:
                // AAC-LC 标准帧长，固定 1024
                return 1024;
            default:
                throw new IllegalStateException("unknown codec");
        }
    }

    @NonNull
    @Override
    public String toString() {
        return "AudioEncoderConfig{"
                + sampleRate + "Hz, "
                + (channelConfig == AudioFormat.CHANNEL_IN_MONO ? "mono" : "stereo") + ", "
                + "16bit, "
                + frameSamples + "samples/frame, "
                + codecType
                + '}';
    }

    public static final class Builder {
        private int sampleRate = 8000;
        private int channelConfig = AudioFormat.CHANNEL_IN_MONO;
        private int audioFormat = AudioFormat.ENCODING_PCM_16BIT;
        private AudioCodecType codecType = AudioCodecType.G711A;

        /**
         * 设置采样率。
         * 注意：必须与 codecType 匹配（G711 仅支持 8000，AAC 支持 16000~48000），
         * 不匹配会在 build() 抛 IllegalArgumentException。
         */
        public Builder setSampleRate(@IntRange(from = 1) int sampleRate) {
            // 交叉校验：采样率必须被编码格式支持
            if (!codecType.supportsSampleRate(sampleRate)) {
                throw new IllegalArgumentException("sampleRate " + sampleRate + " is not supported by codec " + codecType);
            }
            this.sampleRate = sampleRate;
            return this;
        }

        public Builder setChannelConfig(int channelConfig) {
            this.channelConfig = channelConfig;
            return this;
        }

        public Builder setAudioFormat(int audioFormat) {
            this.audioFormat = audioFormat;
            return this;
        }

        public Builder setCodecType(AudioCodecType codecType) {
            checkArgument(codecType != null, "codecType must not be null");
            this.codecType = codecType;
            return this;
        }

        public AudioEncoderConfig build() {
            return new AudioEncoderConfig(this);
        }

        private static void checkArgument(boolean ok, @NonNull String msg) {
            if (!ok) {
                throw new IllegalArgumentException(msg);
            }
        }
    }
}
