package com.pengxh.encoder.audio;

import androidx.annotation.NonNull;

/**
 * 编码输出回调（每个编码器一路独立回调实例，互不干扰）
 */
public interface EncodedAudioCallback {
    /**
     * 编码器输出格式定义（仅 AAC 会触发，G.711 永不触发）
     *
     * <p>AAC 携带 csd-0（AudioSpecificConfig），MP4 muxer 写音轨 stsd/esds 必需，
     * 必须在写入任何 {@link #onEncodedFrame} 数据之前收到。</p>
     *
     * @param csd0 AudioSpecificConfig 二进制内容
     */
    void onFormatDefined(@NonNull byte[] csd0);

    /**
     * 一帧编码后音频数据
     *
     * @param data  编码帧（G.711 为 160 字节/帧；AAC 为可变长，一帧约 2~400 字节）
     * @param ptsUs 时间戳（微秒）
     */
    void onEncodedFrame(@NonNull byte[] data, long ptsUs);

    /**
     * 编码过程出错
     */
    void onError(@NonNull Exception e);
}
