package com.pengxh.encoder.audio;

import android.media.AudioFormat;

import androidx.annotation.IntRange;
import androidx.annotation.NonNull;

/**
 * 音频管线配置（不可变 + Builder 模式）
 *
 * <p>采集：默认 48000Hz / 单声道 / 16bit / 20ms 一帧（960 样本）。
 * 选 48k 的原因：多数设备麦克风原生率即 48k（免设备侧二次重采样），
 * 且 48000 → 8000 为 6:1 整数比，G.711 分支的重采样可走简单可靠的整数抽取。</p>
 *
 * <p>G.711 分支：48k → 8k 重采样后编码，输出固定 160 字节/20ms，
 * 与 native 侧 {@code G711_FRAME_SIZE=160} 对齐。</p>
 *
 * <p>AAC 分支：AAC-LC，默认 48000Hz / 单声道 / 96kbps，与常见 MP4 文件参数一致。</p>
 */
public class AudioEncoderConfig {
    // G.711 固定输出采样率
    public static final int G711_SAMPLE_RATE = 8000;

    private final int sampleRate;
    private final int channelConfig;
    private final int audioFormat;
    private final AudioCodecType codecType;
    private final int frameSamples;
    private final int aacSampleRate;
    private final int aacBitRate;
    private final boolean g711Enabled;
    private final boolean aacEnabled;

    private AudioEncoderConfig(Builder b) {
        this.sampleRate = b.sampleRate;
        this.channelConfig = b.channelConfig;
        this.audioFormat = b.audioFormat;
        this.codecType = b.codecType;
        this.aacSampleRate = b.aacSampleRate;
        this.aacBitRate = b.aacBitRate;
        this.g711Enabled = b.g711Enabled;
        this.aacEnabled = b.aacEnabled;
        this.frameSamples = deriveFrameSamples(b.sampleRate);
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

    public int getAacSampleRate() {
        return aacSampleRate;
    }

    public int getAacBitRate() {
        return aacBitRate;
    }

    public boolean isG711Enabled() {
        return g711Enabled;
    }

    public boolean isAacEnabled() {
        return aacEnabled;
    }

    public int getFrameSamples() {
        return frameSamples;
    }

    /**
     * 每秒帧数（20ms 一帧）
     */
    public int getFrameRate() {
        return sampleRate / frameSamples;
    }

    public int getChannelCount() {
        return channelConfig == AudioFormat.CHANNEL_IN_MONO ? 1 : 2;
    }

    /**
     * 帧样本数派生：固定 20ms 一帧
     */
    private static int deriveFrameSamples(int sampleRate) {
        return sampleRate * 20 / 1000;
    }

    @NonNull
    @Override
    public String toString() {
        return "AudioEncoderConfig{"
                + sampleRate + "Hz, "
                + (channelConfig == AudioFormat.CHANNEL_IN_MONO ? "mono" : "stereo") + ", "
                + "16bit, "
                + frameSamples + "samples/frame, "
                + "g711=" + (g711Enabled ? codecType : "off") + ", "
                + "aac=" + (aacEnabled ? aacSampleRate + "Hz/" + aacBitRate + "bps" : "off")
                + '}';
    }

    public static final class Builder {
        private int sampleRate = 48000;
        private int channelConfig = AudioFormat.CHANNEL_IN_MONO;
        private int audioFormat = AudioFormat.ENCODING_PCM_16BIT;
        private AudioCodecType codecType = AudioCodecType.G711U;
        private int aacSampleRate = 48000;
        private int aacBitRate = 96000;
        private boolean g711Enabled = true;
        private boolean aacEnabled = true;

        /**
         * 设置采集采样率。建议 48000（设备原生率，且与 G.711 的 8kHz 成 6:1 整数比）；
         * 若必须用其他采样率，需保证其能被 {@link #G711_SAMPLE_RATE} 整除
         */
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

        /**
         * G.711 A 律 / μ 律选择（仅影响 G.711 分支）
         */
        public Builder setCodecType(@NonNull AudioCodecType codecType) {
            this.codecType = codecType;
            return this;
        }

        /**
         * AAC 采样率（仅影响 AAC 分支），默认 48000
         */
        public Builder setAacSampleRate(@IntRange(from = 1) int aacSampleRate) {
            checkArgument(aacSampleRate > 0, "aacSampleRate must be > 0");
            this.aacSampleRate = aacSampleRate;
            return this;
        }

        /**
         * AAC 码率（仅影响 AAC 分支），默认 96000（单声道语音的常用值）
         */
        public Builder setAacBitRate(@IntRange(from = 1) int aacBitRate) {
            checkArgument(aacBitRate > 0, "aacBitRate must be > 0");
            this.aacBitRate = aacBitRate;
            return this;
        }

        /**
         * 是否启用 G.711 分支（默认启用）
         */
        public Builder setG711Enabled(boolean enabled) {
            this.g711Enabled = enabled;
            return this;
        }

        /**
         * 是否启用 AAC 分支（默认启用）
         */
        public Builder setAacEnabled(boolean enabled) {
            this.aacEnabled = enabled;
            return this;
        }


        public AudioEncoderConfig build() {
            checkArgument(channelConfig == AudioFormat.CHANNEL_IN_MONO, "only mono (CHANNEL_IN_MONO) is supported, got channelConfig=" + channelConfig);
            checkArgument(audioFormat == AudioFormat.ENCODING_PCM_16BIT, "only ENCODING_PCM_16BIT is supported, got audioFormat=" + audioFormat);
            checkArgument(g711Enabled || aacEnabled, "at least one of g711Enabled/aacEnabled must be true");
            if (g711Enabled) {
                checkArgument(sampleRate % G711_SAMPLE_RATE == 0, "sampleRate must be a multiple of " + G711_SAMPLE_RATE + " when G.711 is enabled, got " + sampleRate);
            }
            if (aacEnabled) {
                checkArgument(aacSampleRate == sampleRate, "aacSampleRate must equal sampleRate (AAC has no resampler): " + aacSampleRate + " != " + sampleRate);
            }
            return new AudioEncoderConfig(this);
        }

        private static void checkArgument(boolean ok, @NonNull String msg) {
            if (!ok) {
                throw new IllegalArgumentException(msg);
            }
        }
    }
}
