//
// Created by pengx on 2026/3/6.
//

#ifndef GB28181PUSHER_SRC_SIP_MEDIA_SESSION_MANAGER_HPP
#define GB28181PUSHER_SRC_SIP_MEDIA_SESSION_MANAGER_HPP

#include <mutex>

#include "src/audio/audio_receiver.hpp"
#include "src/sip/sip_context.hpp"

class MediaSessionManager {
public:
    using PcmCallback = std::function<void(int16_t *pcm, size_t samples)>;
    using G711Callback = std::function<void(uint8_t *g711, size_t len, int type)>;

    explicit MediaSessionManager(SipContext *context);

    ~MediaSessionManager() = default;

    void set_audio_output(bool need_g711) {
        _need_g711.store(need_g711, std::memory_order_relaxed);
    }

    void set_event_callback(SipEventCallback callback) {
        _event_callback = std::move(callback);
    }

    void set_pcm_callback(PcmCallback callback) {
        _pcm_callback = std::move(callback);
    }

    void set_g711_callback(G711Callback callback) {
        _g711_callback = std::move(callback);
    }

    // 视频推流相关
    void handle_video_invite(eXosip_event_t *event);

    // 音频接收相关
    void init_audio_receiver(const std::string &source_id, const std::string &target_id);

    void handle_audio_answer(const eXosip_event_t *event);

    // 会话管理
    void call_closed(int cid);

    bool stop_receive_audio(bool from_peer);

    bool stop_push_stream(bool from_peer);

    /**
     * 由 SIP 事件线程每 100ms 调用一次，轮询 RTP 链路失效标志。
     * - 若发现 RtpSender 已置位 _link_broken（TCP/UDP 真错误关 socket），立即在 SIP 线程内走 stop_push_stream(false)：发 BYE + 复位会话 + 回调 2101。
     */
    void poll_link_broken();

    // 重置，唯一完整的清理入口（静默释放所有媒体资源并复位会话状态）
    void reset();

private:
    SipContext *_sip_context_ptr;

    SipEventCallback _event_callback;
    PcmCallback _pcm_callback;
    G711Callback _g711_callback;

    std::atomic<int> _video_call_id{-1};
    std::atomic<int> _video_dialog_id{-1};
    std::atomic<int> _audio_call_id{-1};
    std::atomic<int> _audio_dialog_id{-1};

    std::mutex _audio_mutex;
    std::unique_ptr<AudioReceiver> _audio_receiver_ptr;

    std::atomic<bool> _need_g711{false};

    // 只释放音频接收器
    void release_audio_receiver();

    // 只释放视频推流
    void release_video_stream();

    // 纯资源释放：停止 RTP + 释放 AudioReceiver，不发 BYE、不回调 Java
    void release_media_resources();
};

#endif // GB28181PUSHER_SRC_SIP_MEDIA_SESSION_MANAGER_HPP
