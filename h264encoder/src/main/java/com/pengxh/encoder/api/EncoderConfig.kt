package com.pengxh.encoder.api

import android.media.MediaCodecInfo

/**
 * 编码器配置
 */
data class EncoderConfig(
    val width: Int = 1280,
    val height: Int = 720,
    val frameRate: Int = 30,
    val bitrate: Int = 2_000_000,        // CBR 码率 bps
    val idrInterval: Int = 1,            // 秒，1表示每1秒至少1个关键帧
    val profile: String = "baseline",    // baseline / main / high
    val level: String = "3.1",           // 3.1 / 4.0 / 4.2
    val cameraFacing: CameraFacing = CameraFacing.BACK,
    val rotation: Int = 0,               // 0/90/180/270
    val bitrateMode: Int = MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR,
) {
    init {
        require(width in 176..3840) { "width out of range" }
        require(height in 144..2160) { "height out of range" }
        require(frameRate in 1..60) { "frameRate must be 1-60" }
        require(bitrate in 50000..50_000_000) { "bitrate too low/high" }
        require(idrInterval >= 0) { "idrInterval cannot be negative" }
        require(rotation % 90 == 0) { "rotation must be multiple of 90" }
    }
}
