package com.pengxh.encoder.utils;

/**
 * 编码器状态枚举
 */
public enum EncoderState {
    IDLE,        // 空闲，未启动编码
    STARTING,    // 正在启动编码器
    ENCODING,    // 正在编码
    STOPPING     // 正在停止编码器
}
