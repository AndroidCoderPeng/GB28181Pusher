package com.pengxh.media

import android.util.Log
import com.pengxh.media.sip.SipEventCallback
import com.pengxh.media.sip.SipParameter
import com.pengxh.media.utils.NetworkHelper
import java.nio.ByteBuffer

object GB28181Pusher {
    private val kTag = "GB28181Pusher"

    init {
        // 按依赖顺序，不能乱序，否则会报错
        System.loadLibrary("osipparser2") // 最底层的解析器
        System.loadLibrary("osip2") // 依赖osipparser2
        System.loadLibrary("eXosip2") // 依赖osip2

        // 最终的媒体工具库（依赖以上所有库）
        System.loadLibrary("GB28181Pusher")
    }

    /**
     * 提前解析参数并初始化 SIP 栈；首次、配置变更或网络变更后调用
     * */
    fun init(parameter: SipParameter, callback: SipEventCallback) {
        NetworkHelper.tryGetLocalHost(parameter.serverHost, parameter.serverPort)?.let {
            parameter.localHost = it
        }
        Log.d(kTag, "init: localHost=${parameter.localHost}")
        nativeInit(parameter, callback)
    }

    private external fun nativeInit(parameter: SipParameter, callback: SipEventCallback)

    /**
     * 注册/重新注册，直接用 init 已解析并缓存的参数
     * */
    external fun register()

    /**
     * 设置网络 MTU，单位字节，走 VPN/私网 时，必须设置，否则 RTP/PS 分片按公网默认值硬编码分片导致花屏/卡顿/对讲断续
     *
     * @param mtu 网络 MTU，单位字节
     */
    external fun setNetworkMtu(mtu: Int)

    /**
     * 注销
     */
    external fun unregister()

    /**
     * 设置上行视频编码类型（H264 / H265）
     *
     * 默认 H264，PSM 中视频 Stream Type 为 0x90，国标平台兼容性最好；
     * H265 对应 0x91，仅部分平台支持
     *
     * @param codecType "H264" 或 "H265"
     */
    external fun setVideoCodec(codecType: String = "H264")

    /**
     * 设置上行音频编码类型（PCMA / PCMU）
     *
     * 默认 PCMA（G.711A），PSM 中音频 Stream Type 为 0x90，国标平台兼容性最好；
     * PCMU（G.711U）对应 0x91，仅部分平台支持
     *
     * @param codecType "G711A"（PCMA）或 "G711U"（PCMU）
     */
    external fun setAudioCodec(codecType: String = "G711A")

    /**
     * 预注入视频参数集（SPS/PPS，H.265 时为 VPS/SPS/PPS）
     *
     * 场景：编码器先于推流启动（如先勾选本地录像）时，首个内嵌参数集的输出帧
     * 不会推给 native，且部分设备的编码器不在每个 IDR 帧内嵌参数集，
     * PsMuxer 会因参数集缓存为空永久丢弃 IDR。推流开始（2100）时调用本方法，
     * 把 MediaFormat 的 csd-0/csd-1 显式写入 PsMuxer 缓存。
     *
     * @param csd0 H.264: SPS PPS；H.265: VPS SPS
     * @param csd1 H.265: PPS，H.264 一般为 null
     */
    external fun setVideoParameterSets(csd0: ByteArray?, csd1: ByteArray?)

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