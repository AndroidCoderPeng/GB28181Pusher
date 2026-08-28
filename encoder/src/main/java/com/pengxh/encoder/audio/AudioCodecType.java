package com.pengxh.encoder.audio;

/**
 * 音频编码格式枚举
 */
public enum AudioCodecType {
    /**
     * G.711 A-law（欧洲/中国标准，优先级高）
     */
    G711A(8000),

    /**
     * G.711 μ-law（北美/日本标准，优先级高）
     */
    G711U(8000),

    /**
     * AAC-LC（优先级最低）
     * AAC 支持 16k/32k/44.1k/48k（以及 22.05k、24k、96k 等）
     */
    AAC(16000, 22050, 24000, 32000, 44100, 48000);

    private final int[] supportedSampleRates;

    AudioCodecType(int... rates) {
        this.supportedSampleRates = rates;
    }

    public boolean supportsSampleRate(int sampleRate) {
        for (int rate : supportedSampleRates) {
            if (rate == sampleRate) {
                return true;
            }
        }
        return false;
    }
}