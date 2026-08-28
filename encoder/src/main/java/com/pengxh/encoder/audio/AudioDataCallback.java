package com.pengxh.encoder.audio;

import androidx.annotation.NonNull;

public interface AudioDataCallback {
    /**
     * @param g711  编码后的音频帧数据（G.711A/U 为 8bit 样本；每帧 frameSamples 字节）
     * @param ptsUs 时间戳（微秒），严格单调递增
     */
    void onFrameEncoded(@NonNull byte[] g711, long ptsUs);

    /**
     * 编码或采集过程出错
     */
    void onError(@NonNull Exception e);
}
