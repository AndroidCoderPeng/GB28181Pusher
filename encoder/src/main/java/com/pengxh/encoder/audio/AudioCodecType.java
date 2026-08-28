package com.pengxh.encoder.audio;

/**
 * 音频编码格式枚举
 */
public enum AudioCodecType {
    /**
     * G.711 A-law（欧洲/中国标准，优先级高）
     */
    G711A,

    /**
     * G.711 μ-law（北美/日本标准，优先级高）
     */
    G711U,

    /**
     * AAC-LC（优先级最低，暂未实现，预留扩展）
     */
    AAC
}