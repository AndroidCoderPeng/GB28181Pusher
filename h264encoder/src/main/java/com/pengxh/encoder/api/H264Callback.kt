package com.pengxh.encoder.api

/**
 * H264 编码器回调
 */
interface H264Callback {
    /**
     * 标准 Annex B 格式的 NALU 回调，ptsUs 为微秒级时间戳
     * */
    fun onNaluSegmented(h264: ByteArray, ptsUs: Long)

    /**
     * SPS/PPS 这类关键参数集，会在 IDR 前回调一次
     * */
    fun onSpsPpsExtracted(sps: ByteArray, pps: ByteArray)

    fun onError(code: Int, msg: String)

    fun onStateChanged(state: EncoderState)
}