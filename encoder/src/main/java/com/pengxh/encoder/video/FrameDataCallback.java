package com.pengxh.encoder.video;

import android.media.MediaFormat;

import androidx.annotation.NonNull;

import java.nio.ByteBuffer;

public interface FrameDataCallback {
    /**
     * @param buffer     包含 NAL 单元的 ByteBuffer，一般是 AnnexB 格式，极少可能是 AVCC 格式
     * @param size       数据大小
     * @param ptsUs      时间戳（微秒）
     * @param isKeyFrame 是否为关键帧（IDR帧）
     */
    void onFrameEncoded(@NonNull ByteBuffer buffer, int size, long ptsUs, boolean isKeyFrame);

    /**
     * 编码器输出格式变化回调（携带 csd-0/csd-1），在首帧输出前必然回调一次。
     * 直接把该 format 交给 MediaMuxer#addTrack 即可。
     *
     * @param format 编码器实际输出格式
     */
    void onVideoOutputFormatChanged(@NonNull MediaFormat format);

    /**
     * 编码器异常回调
     *
     * @param e 异常
     */
    void onEncoderError(@NonNull Exception e);
}
