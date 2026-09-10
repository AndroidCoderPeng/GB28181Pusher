package com.pengxh.encoder.audio;

import androidx.annotation.NonNull;

/**
 * 音频编码器接口
 */
public interface AudioEncoder {
    /**
     * 初始化编码器资源（幂等：重复调用直接返回当前编码器实例）
     */
    void start(@NonNull AudioEncoderConfig config);

    /**
     * 编码一帧 PCM 数据
     * @param pcm PCM 样本（16bit）
     * @param pts 音频数据时间戳（微秒）
     */
    void encode(@NonNull short[] pcm, long pts);

    /**
     * 释放编码资源（幂等）
     */
    void stop();
}
