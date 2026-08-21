//
// Created by pengx on 2026/3/6.
//

#include "stream_manager.hpp"

#include "src/sip/utils/state_code.hpp"
#include "src/audio/audio_processor.hpp"
#include "src/stream/rtp_sender.hpp"
#include "src/logger.hpp"
#include "response_sender.hpp"

#define LOG_TAG "JNI-SdpParser"

StreamManager::StreamManager(SipContext *context, StreamObserver *observer)
        : _sip_context_ptr(context), _stream_observer_ptr(observer) {
    Logger::tag(LOG_TAG).i("StreamManager created");
}

StreamManager::~StreamManager() = default;

void StreamManager::handle_video_invite(eXosip_event_t *event) {
    if (!event) {
        Logger::tag(LOG_TAG).e("事件对象为空");
        return;
    }

    if (!event->request) {
        Logger::tag(LOG_TAG).e("INVITE 请求为空");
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
        Logger::tag(LOG_TAG).e("INVITE 消息体为空");
        send_sip_call_error_response(event->tid, 488, "INVITE 消息体为空");
        return;
    }
    std::string sdp_offer(body->body, body->length);
    Logger::tag(LOG_TAG).i("平台 SDP Offer");
    Logger::tag(LOG_TAG).d_box().add_block(sdp_offer).print();

    auto sdp_struct = SdpParser::get()->parse(sdp_offer);
    if (sdp_struct.remote_host.empty() || sdp_struct.remote_port == 0) {
        Logger::tag(LOG_TAG).e_box()
                .add("SDP 解析失败：IP 或端口无效")
                .add_fmt("Remote Host: %s", sdp_struct.remote_host.c_str())
                .add_fmt("Remote Port: %d", sdp_struct.remote_port)
                .print();
        send_sip_call_error_response(event->tid, 488, "SDP 解析失败：IP 或端口无效");
        return;
    }

    Logger::tag(LOG_TAG).i("初始化 RTP 发送器...");
    bool init_socket_success = false;
    if (sdp_struct.transport == "udp") {
        init_socket_success = RtpSender::get()->init_udp_socket(sdp_struct);
    } else {
        init_socket_success = RtpSender::get()->init_tcp_socket(sdp_struct);
    }
    if (!init_socket_success) {
        _stream_observer_ptr->on_stream_state_changed(2109, StateCode::to_string(2109));
        send_sip_call_error_response(event->tid, 500, StateCode::to_string(2109));
        return;
    }

    Logger::tag(LOG_TAG).i("RTP 发送器初始化成功，构建 SDP Answer...");
    const auto parameter = _sip_context_ptr->get_sip_parameter();
    std::string sdp_answer = SdpParser::get()->build_upstream_sdp(parameter.deviceCode,
                                                                  parameter.localHost,
                                                                  sdp_struct.ssrc);
    if (sdp_answer.empty()) {
        _stream_observer_ptr->on_stream_state_changed(2103, StateCode::to_string(2103));
        send_sip_call_error_response(event->tid, 500, StateCode::to_string(2103));
        return;
    }
    _sip_context_ptr->lock();

    // 构建 200 OK 响应
    osip_message_t *answer = nullptr;
    eXosip_call_build_answer(_sip_context_ptr->get_context_ptr(), event->tid, 200, &answer);
    osip_message_set_body(answer, sdp_answer.c_str(), sdp_answer.length());
    osip_message_set_content_type(answer, "application/sdp");
    eXosip_call_send_answer(_sip_context_ptr->get_context_ptr(), event->tid, 200, answer);
    _sip_context_ptr->unlock();

    _video_call_id = event->cid;
    _video_dialog_id = event->did;

    Logger::tag(LOG_TAG).d_box()
            .add("200 OK 已发送")
            .add("开始推送 H.264+G.711μ 流...")
            .add_fmt("目标地址: %s", sdp_struct.remote_host.c_str())
            .add_fmt("目标端口: %d", sdp_struct.remote_port)
            .print();
    _stream_observer_ptr->on_stream_state_changed(2100, StateCode::to_string(2100));
}

bool StreamManager::stop_push_stream() {
    if (_video_call_id <= 0) {
        return false;
    }

    Logger::tag(LOG_TAG).i("停止推流....");

    // 停止 RTP 发送器
    RtpSender::get()->stop();

    // 发送 BYE 请求
    if (_sip_context_ptr->is_valid() && _video_dialog_id > 0) {
        _sip_context_ptr->lock();

        osip_message_t *bye = nullptr;
        eXosip_call_build_request(_sip_context_ptr->get_context_ptr(),
                                  _video_dialog_id,
                                  "BYE",
                                  &bye);
        if (bye) {
            eXosip_call_send_request(_sip_context_ptr->get_context_ptr(), _video_dialog_id, bye);
            Logger::tag(LOG_TAG).i("BYE 请求已发送");
        }

        _sip_context_ptr->unlock();
    }

    // 重置会话信息
    _video_call_id = -1;
    _video_dialog_id = -1;

    Logger::tag(LOG_TAG).i("推流已停止");
    _stream_observer_ptr->on_stream_state_changed(2101, StateCode::to_string(2101));
    return true;
}

void StreamManager::init_audio_receiver(const std::string &source_id,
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
    _audio_call_id = ResponseSender::get()->send_audio_invite(
            _sip_context_ptr, source_id, target_id, local_port,
            [this](const int code, const std::string &message) {
                _stream_observer_ptr->on_stream_state_changed(code, message);
            });
    if (_audio_call_id < 0) {
        Logger::tag(LOG_TAG).e("发送语音广播 INVITE 失败");
        _audio_receiver_ptr->stop();
        _audio_receiver_ptr.reset();
    } else {
        Logger::tag(LOG_TAG).i("语音广播 INVITE 已发送");
    }
}

void StreamManager::handle_audio_answer(const eXosip_event_t *event) {
    if (!event) {
        Logger::tag(LOG_TAG).e("事件对象为空");
        return;
    }

    if (!event->response) {
        Logger::tag(LOG_TAG).e("音频 INVITE 响应为空");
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
        Logger::tag(LOG_TAG).e_box()
                .add("Call ID 不匹配:")
                .add_fmt("期望: %d", _audio_call_id.load())
                .add_fmt("实际: %d", event->cid)
                .print();
        return;
    }
    _audio_dialog_id = event->did;

    // 解析平台返回的SDP，确认使用的编码
    const osip_body_t *body = nullptr;
    if (osip_list_size(&event->response->bodies) > 0) {
        body = static_cast<osip_body_t *>(osip_list_get(&event->response->bodies, 0));
    }
    if (!body || !body->body || body->length == 0) {
        Logger::tag(LOG_TAG).e("音频响应消息体为空");
        return;
    }

    // 转换为字符串
    const std::string sdp_answer(body->body, body->length);
    Logger::tag(LOG_TAG).i("平台 SDP Answer");
    Logger::tag(LOG_TAG).d_box().add_block(sdp_answer).print();

    const auto audio_sdp_struct = SdpParser::get()->parse(sdp_answer);
    if (!_audio_receiver_ptr->connect_platform(audio_sdp_struct.remote_host,
                                               audio_sdp_struct.remote_port)) {
        _stream_observer_ptr->on_stream_state_changed(2203, StateCode::to_string(2203));
        return;
    }
    _stream_observer_ptr->on_stream_state_changed(2200, StateCode::to_string(2200));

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
    _sip_context_ptr->lock();

    osip_message_t *ack = nullptr;
    eXosip_call_build_ack(_sip_context_ptr->get_context_ptr(), event->did, &ack);
    if (ack) {
        eXosip_call_send_ack(_sip_context_ptr->get_context_ptr(), event->did, ack);
        Logger::tag(LOG_TAG).i("ACK 已发送");
    }
    _sip_context_ptr->unlock();

    Logger::tag(LOG_TAG).i("等待平台发送音频流...");
    thread_local std::vector<int16_t> pcm_buffer;
    _audio_receiver_ptr->start([this, decode_type](uint8_t *buffer, size_t len) -> void {
        _stream_observer_ptr->on_g711_data_received(buffer, len, decode_type);
        /**
         * len 就是 recv() 返回的接收字节数。
         *
         * G.711A 是8位采样，每个采样占1字节，所以采样数 = 字节数
         *
         * PCM 是16位采样，每个采样点 2 字节，乘以 sizeof(uint16_t) 才能得到字节数
         * */
        pcm_buffer.resize(len); // 分配PCM缓冲区（需要len个int16_t空间）
        if (decode_type == 8) {
            AudioProcessor::alaw_to_pcm(buffer, pcm_buffer.data(), len);
        } else {
            AudioProcessor::ulaw_to_pcm(buffer, pcm_buffer.data(), len);
        }
        _stream_observer_ptr->on_pcm_data_received(pcm_buffer.data(), len);
    });
}

bool StreamManager::stop_receive_audio() {
    Logger::tag(LOG_TAG).i("停止音频接收....");

    std::lock_guard<std::mutex> lock(_audio_mutex);

    // 停止音频接收器
    if (_audio_receiver_ptr) {
        _audio_receiver_ptr->stop();
        _audio_receiver_ptr.reset();
        Logger::tag(LOG_TAG).i("音频接收器已停止");
    } else {
        return false;
    }

    // 发送 BYE 请求
    if (_sip_context_ptr->is_valid() && _audio_dialog_id.load() > 0) {
        Logger::tag(LOG_TAG).i("发送 BYE 请求...");

        _sip_context_ptr->lock();

        osip_message_t *bye = nullptr;
        eXosip_call_build_request(_sip_context_ptr->get_context_ptr(),
                                  _audio_dialog_id.load(),
                                  "BYE",
                                  &bye);
        if (bye) {
            const int ret = eXosip_call_send_request(_sip_context_ptr->get_context_ptr(),
                                                     _audio_dialog_id.load(),
                                                     bye);
            if (ret == OSIP_SUCCESS) {
                Logger::tag(LOG_TAG).i("BYE 请求已发送");
            } else {
                Logger::tag(LOG_TAG).e_fmt("发送 BYE 失败: %d", ret);
            }
        }
        _sip_context_ptr->unlock();
    }

    // 重置会话信息
    _audio_call_id = -1;
    _audio_dialog_id = -1;

    Logger::tag(LOG_TAG).i("音频接收已停止");
    _stream_observer_ptr->on_stream_state_changed(2201, StateCode::to_string(2201));
    return true;
}

void StreamManager::call_closed(int cid) {
    if (cid == _audio_call_id.load()) {
        Logger::tag(LOG_TAG).i("音频对讲结束");
        stop_receive_audio();
    } else if (cid == _video_call_id.load()) {
        Logger::tag(LOG_TAG).i("视频推流结束");
        stop_push_stream();
    }
}

void StreamManager::reset() {
    _video_call_id = -1;
    _video_dialog_id = -1;
    _audio_call_id = -1;
    _audio_dialog_id = -1;
}

// ============================================================
// 给平台发送消息的相关函数具体实现
// ============================================================
bool StreamManager::send_sip_call_error_response(const int tid, const int code,
                                                 const std::string &reason) const {
    return ResponseSender::get()->send_call_error_response(_sip_context_ptr, tid, code, reason);
}