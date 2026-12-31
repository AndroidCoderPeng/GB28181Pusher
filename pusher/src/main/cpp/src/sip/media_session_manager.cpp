//
// Created by pengx on 2026/3/6.
//

#include "media_session_manager.hpp"

#include "src/sip/utils/response_sender.hpp"
#include "src/sip/utils/state_code.hpp"
#include "src/audio/audio_processor.hpp"
#include "src/common/logger.hpp"
#include "src/muxer/ps_muxer.hpp"
#include "src/transport/rtp_sender.hpp"

#define LOG_TAG "JNI-MediaSessionManager"

MediaSessionManager::MediaSessionManager(SipContext *context) : _sip_context_ptr(context) {
    Logger::tag(LOG_TAG).i("MediaSessionManager created");
}

void MediaSessionManager::handle_video_invite(eXosip_event_t *event) {
    if (!event) {
        Logger::tag(LOG_TAG).w("事件对象为空");
        return;
    }

    if (!event->request) {
        Logger::tag(LOG_TAG).w("INVITE 请求为空");
        return;
    }

    auto box = Logger::tag(LOG_TAG).d_box().add("收到 INVITE 请求（点播推流）");
    osip_header_t *subject = nullptr;
    osip_message_get_subject(event->request, 0, &subject);
    if (subject && subject->hvalue) {
        box.add_fmt("Subject: %s", subject->hvalue);
    }
    box.add_fmt("Call ID: %d", event->cid)
            .add_fmt("Dialog ID: %d", event->did)
            .add_fmt("Transaction ID: %d", event->tid)
            .print();

    osip_body_t *body = nullptr;
    if (osip_list_size(&event->request->bodies) > 0) {
        body = static_cast<osip_body_t *>(osip_list_get(&event->request->bodies, 0));
    }
    if (!body || !body->body || body->length == 0) {
        Logger::tag(LOG_TAG).w("INVITE 消息体为空，已回复 488");
        response_sender::send_call_error_response(_sip_context_ptr, event->tid, 488,
                                                  "INVITE 消息体为空");
        return;
    }
    const std::string sdp_offer(body->body, body->length);
    Logger::tag(LOG_TAG).d_box()
            .add("平台 SDP Offer")
            .add_block(sdp_offer)
            .print();

    auto sdp_struct = sdp_parser::parse(sdp_offer);
    if (sdp_struct.remote_host.empty() || sdp_struct.remote_port == 0) {
        Logger::tag(LOG_TAG).w_box()
                .add("SDP 解析失败：IP 或端口无效，已回复 488")
                .add_fmt("Remote Host: %s", sdp_struct.remote_host.c_str())
                .add_fmt("Remote Port: %d", sdp_struct.remote_port)
                .print();
        response_sender::send_call_error_response(_sip_context_ptr, event->tid, 488,
                                                  "SDP 解析失败：IP 或端口无效");
        return;
    }

    // 已有推流会话：先清理旧会话（不补发 BYE）
    if (_video_call_id.load() > 0) {
        Logger::tag(LOG_TAG).w_fmt("已有推流会话 (Call ID: %d)，先清理旧会话",
                                   _video_call_id.load());
        release_video_stream();
        _video_call_id = -1;
        _video_dialog_id = -1;
    }

    Logger::tag(LOG_TAG).i("初始化 RTP 发送器...");
    bool init_socket_success = false;
    if (sdp_struct.transport == "udp") {
        init_socket_success = RtpSender::get()->init_udp_socket(sdp_struct);
    } else {
        init_socket_success = RtpSender::get()->init_tcp_socket(sdp_struct);
    }
    if (!init_socket_success) {
        if (_event_callback) {
            _event_callback(2109);
        }
        response_sender::send_call_error_response(_sip_context_ptr, event->tid, 500,
                                                  state_code::to_string(2109));
        return;
    }

    // 新点播会话开始：强制从 IDR 起流（参数集缓存保留，Java 侧 2100 时会刷新）
    PsMuxer::get()->reset_session();
    Logger::tag(LOG_TAG).i("RTP 发送器初始化成功，构建 SDP Answer...");
    const auto parameter = _sip_context_ptr->get_sip_parameter();
    std::string sdp_answer = sdp_parser::build_upstream_sdp(parameter.deviceCode,
                                                            parameter.localHost,
                                                            sdp_struct.ssrc);
    if (sdp_answer.empty()) {
        release_video_stream();
        if (_event_callback) {
            _event_callback(2103);
        }
        response_sender::send_call_error_response(_sip_context_ptr, event->tid, 500,
                                                  state_code::to_string(2103));
        return;
    }

    // 构建并发送 200 OK 响应（带 SDP）
    if (!response_sender::send_call_ok_with_sdp(_sip_context_ptr, event->tid, sdp_answer)) {
        release_video_stream();
        if (_event_callback) {
            _event_callback(2103);
        }
        return;
    }

    _video_call_id = event->cid;
    _video_dialog_id = event->did;

    Logger::tag(LOG_TAG).d_box()
            .add("开始推送视频流...")
            .add_fmt("目标地址: %s", sdp_struct.remote_host.c_str())
            .add_fmt("目标端口: %d", sdp_struct.remote_port)
            .add_fmt("SSRC: %s", sdp_struct.ssrc.c_str())
            .print();
    if (_event_callback) {
        _event_callback(2100);
    }
}

void MediaSessionManager::init_audio_receiver(const std::string &source_id,
                                              const std::string &target_id) {
    std::lock_guard<std::mutex> lock(_audio_mutex);

    if (_audio_receiver_ptr) {
        Logger::tag(LOG_TAG).i("停止旧的音频接收器");
        _audio_receiver_ptr->stop();
        _audio_receiver_ptr.reset();
    }

    _audio_receiver_ptr = std::make_unique<AudioReceiver>();
    if (!_audio_receiver_ptr) {
        Logger::tag(LOG_TAG).e("创建音频接收器失败");
        return;
    }

    const auto local_port = _audio_receiver_ptr->initialize();
    if (local_port < 0) {
        Logger::tag(LOG_TAG).e("初始化音频接收器失败");
        _audio_receiver_ptr.reset();
        return;
    }

    // 发送 INVITE
    _audio_call_id = response_sender::send_audio_invite(
            _sip_context_ptr, source_id, target_id, local_port, [this](const int code) {
                if (_event_callback) {
                    _event_callback(code);
                }
            });
    if (_audio_call_id < 0) {
        Logger::tag(LOG_TAG).e("发送语音广播 INVITE 失败");
        _audio_receiver_ptr->stop();
        _audio_receiver_ptr.reset();
    } else {
        Logger::tag(LOG_TAG).i("语音广播 INVITE 已发送");
    }
}

void MediaSessionManager::handle_audio_answer(const eXosip_event_t *event) {
    if (!event) {
        Logger::tag(LOG_TAG).w("事件对象为空");
        return;
    }

    if (!event->response) {
        Logger::tag(LOG_TAG).w("音频 INVITE 响应为空");
        return;
    }

    Logger::tag(LOG_TAG).d_box()
            .add("音频呼叫已应答")
            .add_fmt("Call ID: %d", event->cid)
            .add_fmt("Dialog ID: %d", event->did)
            .add_fmt("Status Code: %d", event->response->status_code)
            .print();

    /**
     * 检查响应是否对应我们发送的音频 INVITE
     */
    if (event->cid != _audio_call_id.load()) {
        // 可能是上一条已结束会话的迟到响应，忽略即可
        Logger::tag(LOG_TAG).w_box()
                .add("Call ID 不匹配，音频响应已忽略:")
                .add_fmt("期望: %d", _audio_call_id.load())
                .add_fmt("实际: %d", event->cid)
                .print();
        return;
    }

    if (!_audio_receiver_ptr) {
        Logger::tag(LOG_TAG).w("音频接收器为空，忽略音频应答");
        if (_event_callback) {
            _event_callback(2203);
        }
        return;
    }

    _audio_dialog_id = event->did;

    // 解析平台返回的SDP，确认使用的编码
    const osip_body_t *body = nullptr;
    if (osip_list_size(&event->response->bodies) > 0) {
        body = static_cast<osip_body_t *>(osip_list_get(&event->response->bodies, 0));
    }
    if (!body || !body->body || body->length == 0) {
        Logger::tag(LOG_TAG).w("音频响应消息体为空");
        return;
    }

    // 转换为字符串
    const std::string sdp_answer(body->body, body->length);
    Logger::tag(LOG_TAG).d_box()
            .add("平台 SDP Answer")
            .add_block(sdp_answer)
            .print();

    const auto audio_sdp_struct = sdp_parser::parse(sdp_answer);
    if (!_audio_receiver_ptr->connect_platform(audio_sdp_struct.remote_host,
                                               audio_sdp_struct.remote_port)) {
        release_audio_receiver();
        _audio_call_id = -1;
        _audio_dialog_id = -1;
        if (_event_callback) {
            _event_callback(2203);
        }
        return;
    }

    /**
     * GB28181 常用音频编码：
     * - Payload 8: PCMA (G.711 A-law)
     * - Payload 0: PCMU (G.711 μ-law)
     */
    int decode_type = -1;
    std::string audio_codec = "Unknown";
    if (audio_sdp_struct.rtp_map.find(8) != audio_sdp_struct.rtp_map.end()) {
        decode_type = 8;
        audio_codec = "PCMA (G.711 A-law)";
    } else if (audio_sdp_struct.rtp_map.find(0) != audio_sdp_struct.rtp_map.end()) {
        decode_type = 0;
        audio_codec = "PCMU (G.711 μ-law)";
    } else {
        Logger::tag(LOG_TAG).w("未识别的音频编码");
        if (!audio_sdp_struct.rtp_map.empty()) {
            decode_type = audio_sdp_struct.rtp_map.begin()->first;
            audio_codec = audio_sdp_struct.rtp_map.begin()->second;
        }
    }

    Logger::tag(LOG_TAG).d_box()
            .add("音频会话信息：")
            .add_fmt("平台 IP: %s", audio_sdp_struct.remote_host.c_str())
            .add_fmt("平台端口: %d", audio_sdp_struct.remote_port)
            .add_fmt("解码类型: %d", decode_type)
            .add_fmt("音频编码: %s", audio_codec.c_str())
            .print();

    if (!_sip_context_ptr->is_valid()) {
        Logger::tag(LOG_TAG).e("eXosip 上下文为空");
        return;
    }
    response_sender::send_ack(_sip_context_ptr, event->did);

    Logger::tag(LOG_TAG).i("等待平台发送音频流...");
    thread_local std::vector<int16_t> pcm_buffer;
    const auto on_connected = [this]() {
        if (_event_callback) {
            _event_callback(2200);
        }
    };
    const auto on_data_callback = [this, decode_type](uint8_t *buffer, size_t length) {
        if (_need_g711.load(std::memory_order_relaxed) && _g711_callback) {
            _g711_callback(buffer, length, decode_type);
        }

        // PCM 必须回传到上层，底层只负责解码不负责播放
        pcm_buffer.resize(length); // 分配PCM缓冲区（需要len个int16_t空间）
        if (decode_type == 8) {
            audio_processor::alaw_to_pcm(buffer, length, pcm_buffer.data());
        } else {
            audio_processor::ulaw_to_pcm(buffer, length, pcm_buffer.data());
        }
        if (_pcm_callback) {
            _pcm_callback(pcm_buffer.data(), length);
        }
    };
    const auto on_connect_error = [this]() {
        Logger::tag(LOG_TAG).w("音频下行 TCP 连接失败，复位音频会话");
        _audio_call_id = -1;
        _audio_dialog_id = -1;
        if (_event_callback) {
            _event_callback(2203);
        }
    };
    _audio_receiver_ptr->start(on_connected, on_data_callback, on_connect_error);
}

void MediaSessionManager::call_closed(const int cid) {
    if (cid == _audio_call_id.load()) {
        Logger::tag(LOG_TAG).i("音频对讲结束");
        stop_receive_audio(true);   // true = 对端先挂
    } else if (cid == _video_call_id.load()) {
        Logger::tag(LOG_TAG).i("视频推流结束");
        stop_push_stream(true);     // true = 对端先挂
    }
}

bool MediaSessionManager::stop_receive_audio(bool from_peer) {
    Logger::tag(LOG_TAG).i("停止音频接收....");

    // 只有确实存在音频接收器时，才走完整停止流程
    {
        std::lock_guard<std::mutex> lock(_audio_mutex);
        if (!_audio_receiver_ptr) {
            return false;
        }
    }

    // 本地主动挂断时才发 BYE；对端挂断时 eXosip 已自动应答
    if (!from_peer && _sip_context_ptr->is_valid() && _audio_dialog_id.load() > 0) {
        Logger::tag(LOG_TAG).i("发送 BYE 请求...");
        response_sender::send_bye(_sip_context_ptr, _audio_dialog_id.load());
    }

    // 释放资源
    release_audio_receiver();

    // 重置会话信息
    _audio_call_id = -1;
    _audio_dialog_id = -1;

    Logger::tag(LOG_TAG).i("音频接收已停止");
    if (_event_callback) {
        _event_callback(2201);
    }
    return true;
}

bool MediaSessionManager::stop_push_stream(bool from_peer) {
    if (_video_call_id <= 0) {
        return false;
    }

    Logger::tag(LOG_TAG).i(from_peer ? "停止推流（对端挂断）...." : "停止推流....");

    // 本地主动挂断时才发 BYE；对端挂断时 eXosip 已自动应答，无需发信令
    if (!from_peer && _sip_context_ptr->is_valid() && _video_dialog_id > 0) {
        response_sender::send_bye(_sip_context_ptr, _video_dialog_id);
    }

    // 只释放视频，不动音频接收
    release_video_stream();

    // 重置会话信息
    _video_call_id = -1;
    _video_dialog_id = -1;

    Logger::tag(LOG_TAG).i("推流已停止");
    if (_event_callback) {
        _event_callback(2101);
    }
    return true;
}

void MediaSessionManager::reset() {
    // 静默释放所有媒体资源（不发 BYE、不回调 Java）
    release_media_resources();

    _video_call_id = -1;
    _video_dialog_id = -1;
    _audio_call_id = -1;
    _audio_dialog_id = -1;
}

void MediaSessionManager::poll_link_broken() {
    // 仅在 SIP 事件线程调用。RtpSender 内部用原子标志跨线程通知，这里拉走并处理。
    if (!RtpSender::get()->consume_link_broken()) {
        return;
    }
    Logger::tag(LOG_TAG).w("检测到 RTP 链路失效（socket 已关），主动挂断视频推流");
    stop_push_stream(false);
}

void MediaSessionManager::release_audio_receiver() {
    std::lock_guard<std::mutex> lock(_audio_mutex);
    if (_audio_receiver_ptr) {
        _audio_receiver_ptr->stop();
        _audio_receiver_ptr.reset();
        Logger::tag(LOG_TAG).i("音频接收器已停止");
    }
}

void MediaSessionManager::release_video_stream() { // NOLINT
    RtpSender::get()->stop();
    PsMuxer::get()->set_ps_muxer_callback({ });
    PsMuxer::get()->reset_session();
    Logger::tag(LOG_TAG).i("视频推流已停止");
}

void MediaSessionManager::release_media_resources() {
    release_video_stream();
    release_audio_receiver();
}