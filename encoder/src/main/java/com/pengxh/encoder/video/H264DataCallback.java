package com.pengxh.encoder.video;

import androidx.annotation.NonNull;

import java.nio.ByteBuffer;

/**
 * H.264 裸流数据回调接口（零拷贝），与原 MediaCodec 输出缓冲区共享内存，
 * <p>
 * 注意：必在回调返回前完成数据处理，否则后续帧可能覆盖数据。
 * </p>
 */
public interface H264DataCallback {
    /**
     * @param buffer     包含 H.264 NAL 单元的 ByteBuffer，一般是 AnnexB 格式，极少可能是 AVCC 格式
     * @param size       数据大小
     * @param ptsUs      时间戳（微秒）
     * @param isKeyFrame 是否为关键帧（IDR帧）
     */
    void onFrameEncoded(@NonNull ByteBuffer buffer, int size, long ptsUs, boolean isKeyFrame);

    /**
     * 编码器异常回调
     *
     * @param e 异常
     */
    void onEncoderError(@NonNull Exception e);
}
