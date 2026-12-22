package com.pengxh.media.sip

interface SipEventCallback {
    fun onEventReceived(code: Int, content: String?)

    /**
     * 接收到下行音频数据
     * @param pcm 音频经过 PCMA 或者 PCMU 解码之后的数据
     *
     * 可直接用 [android.media.AudioTrack] 播放
     */
    fun onAudioReceived(pcm: ShortArray)

    /**
     * 接收到下行音频数据
     * @param g711 音频原始裸流数据，需自行解码，无法直接播放
     * @param type 音频类型，
     *  - 0: PCMU (G.711 μ-law)
     *  - 8: PCMA (G.711 A-law)
     */
    fun onRawAudioReceived(g711: ByteArray, type: Int)
}
