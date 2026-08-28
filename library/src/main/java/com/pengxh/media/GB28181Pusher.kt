package com.pengxh.media

import android.graphics.Bitmap
import com.pengxh.media.utils.SipEventCallback
import com.pengxh.media.utils.SipParameter
import java.nio.ByteBuffer

object GB28181Pusher {
    init {
        // 按依赖顺序，不能乱序，否则会报错
        System.loadLibrary("osipparser2") // 最底层的解析器
        System.loadLibrary("osip2") // 依赖osipparser2
        System.loadLibrary("eXosip2") // 依赖osip2

        System.loadLibrary("yuv")

        // 最终的媒体工具库（依赖以上所有库）
        System.loadLibrary("GB28181Pusher")
    }

    external fun register(parameter: SipParameter, callback: SipEventCallback)

    /**
     * 注销
     */
    external fun unregister()

    /**
     * 旋转摄像头数据
     *
     * @param input     NV21数据
     * @param width     宽
     * @param height    高
     * @param rotation  旋转角度
     * @param output    旋转后的数据
     */
    @Deprecated("在 CPU 上逐帧旋转 YUV 数据，性能开销大，建议改用 GPU / 硬件加速处理")
    external fun rotateYuv(
        input: ByteBuffer,
        width: Int,
        height: Int,
        rotation: Int,
        output: ByteBuffer
    )

    /**
     * 添加水印
     *
     * @param input     NV21数据
     * @param width     宽
     * @param height    高
     * @param overlay   水印图片或者画好的文字Bitmap
     * @param x         水印图片的X坐标
     * @param y         水印图片的Y坐标
     * @param output    添加水印后的数据
     */
    @Deprecated("在 CPU 上逐帧添加水印，性能开销大，建议改用 GPU / 硬件加速处理")      // addOverlay
    external fun addOverlay(
        input: ByteArray,
        width: Int,
        height: Int,
        overlay: Bitmap,
        x: Int,
        y: Int,
        output: ByteArray
    )

    /**
     * @param bytes 编码后的 H.264 数据，AVCC / AnnexB 均可
     * @param ptsUs 显示时间戳（微秒）
     */
    @Deprecated("ByteArray 需经 JNI 整体拷贝，比直缓存 ByteBuffer 多一次数据复制，性能较差，请改用 pushVideoFrameBuffer")
    external fun pushVideoFrameBytes(bytes: ByteArray, ptsUs: Long)

    /**
     * @param buffer 编码后的 H.264 数据，AVCC / AnnexB 均可
     * @param size 数据大小
     * @param ptsUs 显示时间戳（微秒）
     */
    external fun pushVideoFrameBuffer(buffer: ByteBuffer, size: Int, ptsUs: Long)

    /**
     * 音频帧（原始 PCM）
     *
     * @param pcm      音频数据
     * @param ptsUs     时间戳
     */
    external fun pushAudioOriginalFrame(pcm: ShortArray, ptsUs: Long)

    /**
     * 音频帧（编码后）
     *
     * @param data      音频数据
     * @param ptsUs     时间戳
     */
    external fun pushAudioEncodedFrame(data: ByteArray, ptsUs: Long)

    external fun releaseMuxer()

    /**
     * 停止销毁并回收所有资源，在APP销毁的时候调用
     */
    external fun shutdown()
}