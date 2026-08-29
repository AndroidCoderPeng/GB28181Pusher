//
// Created by pengx on 2026/3/6.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_STREAM_MANAGER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_STREAM_MANAGER_HPP_

#include <mutex>

#include "src/audio/audio_receiver.hpp"
#include "src/sip/sip_context.hpp"
#include "java_callback.hpp"

class StreamManager {
public:
    StreamManager(SipContext *context, JavaCallback *callback);

    ~StreamManager() = default;

    // 视频推流相关
    void handle_video_invite(eXosip_event_t *event);

    bool stop_push_stream();

    bool is_pushing() const {
        return _video_call_id > 0;
    };

    // 音频接收相关
    void init_audio_receiver(const std::string &source_id, const std::string &target_id);

    void handle_audio_answer(const eXosip_event_t *event);

    bool stop_receive_audio();

    bool is_receiving() const {
        return _audio_call_id > 0;
    };

    // 会话管理
    void call_closed(int cid);

    // 重置
    void reset();

private:
    SipContext *_sip_context_ptr;
    JavaCallback *_java_callback_ptr;

    std::atomic<int> _video_call_id{-1};
    std::atomic<int> _video_dialog_id{-1};
    std::atomic<int> _audio_call_id{-1};
    std::atomic<int> _audio_dialog_id{-1};

    std::mutex _audio_mutex;
    std::unique_ptr<AudioReceiver> _audio_receiver_ptr;

    // ============================================================
    // 给平台发送消息的相关函数
    // ============================================================
    bool send_sip_call_error_response(int tid, int code, const std::string &reason) const;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_STREAM_MANAGER_HPP_
