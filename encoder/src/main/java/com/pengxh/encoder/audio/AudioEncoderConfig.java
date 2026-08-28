package com.pengxh.encoder.audio;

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
    private final int frameSamples;
    private final AudioCodecType codecType;

    private AudioEncoderConfig(Builder b) {
        this.sampleRate = b.sampleRate;
        this.channelConfig = b.channelConfig;
        this.audioFormat = b.audioFormat;
        this.frameSamples = b.frameSamples;
        this.codecType = b.codecType;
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

    public int getFrameSamples() {
        return frameSamples;
    }

    public AudioCodecType getCodecType() {
        return codecType;
    }

    /**
     * 每帧时长（微秒）
     */
    public long getFrameDurationUs() {
        return frameSamples * 1_000_000L / sampleRate;
    }

    @NonNull
    @Override
    public String toString() {
        return "AudioEncoderConfig{"
                + sampleRate + "Hz, "
                + (channelConfig == android.media.AudioFormat.CHANNEL_IN_MONO ? "mono" : "stereo") + ", "
                + "16bit, "
                + frameSamples + "samples/frame, "
                + codecType
                + '}';
    }

    public static final class Builder {
        private int sampleRate = 8000;
        private int channelConfig = android.media.AudioFormat.CHANNEL_IN_MONO;
        private int audioFormat = android.media.AudioFormat.ENCODING_PCM_16BIT;
        private int frameSamples = 160; // 20ms @ 8kHz
        private AudioCodecType codecType = AudioCodecType.G711A;

        public Builder setSampleRate(@IntRange(from = 1) int sampleRate) {
            checkArgument(sampleRate > 0, "sampleRate must be > 0");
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

        public Builder setFrameSamples(@IntRange(from = 1) int frameSamples) {
            checkArgument(frameSamples > 0, "frameSamples must be > 0");
            this.frameSamples = frameSamples;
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
