package com.pengxh.media.session

data class SessionState(
    val isRegistered: Boolean = false,
    val isPushing: Boolean = false,
    val isRecording: Boolean = false,
    val isIntercomActive: Boolean = false
) {
    val needPipeline: Boolean get() = isPushing || isRecording

    // 已注册或录制中禁止切换
    val canSwitchCodec: Boolean get() = !isRegistered && !isRecording

    // 已注册时禁止修改配置
    val canModifyConfig: Boolean get() = !isRegistered
}
