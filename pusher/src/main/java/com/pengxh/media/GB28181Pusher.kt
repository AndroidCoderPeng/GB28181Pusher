package com.pengxh.media

import java.nio.ByteBuffer

object GB28181Pusher {
    init {
        // 按依赖顺序，不能乱序，否则会报错
        System.loadLibrary("osipparser2") // 最底层的解析器
        System.loadLibrary("osip2") // 依赖osipparser2
        System.loadLibrary("eXosip2") // 依赖osip2

        // 最终的媒体工具库（依赖以上所有库）
        System.loadLibrary("GB28181Pusher")
    }

    external fun register(parameter: SipParameter, callback: SipEventCallback)

    /**
     * 注销
     */
    external fun unregister()

    external fun setVideoCodec(codecType: String = "H264")

    /**
     * @param bytes 编码后的数据，AVCC / AnnexB 均可
     * @param ptsUs 显示时间戳（微秒）
     */
    @Deprecated("ByteArray 需经 JNI 整体拷贝，比直缓存 ByteBuffer 多一次数据复制，性能较差，请改用 pushVideoFrameBuffer")
    external fun pushVideoFrameBytes(bytes: ByteArray, ptsUs: Long)

    /**
     * @param buffer 编码后的数据，AVCC / AnnexB 均可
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

    /**
     * 设置音频输出格式
     *
     * @param needG711 是否需要G711输出（下行音频数据，无法直接播放，需要解码为PCM）
     */
    external fun setAudioOutput(needG711: Boolean)

    external fun releaseMuxer()

    /**
     * 停止销毁并回收所有资源，在APP销毁的时候调用
     */
    external fun shutdown()
}