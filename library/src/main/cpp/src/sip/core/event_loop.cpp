//
// Created by pengx on 2026/08/18.
//

#include "event_loop.hpp"

#include <osipparser2/osip_parser.h>

#include "src/logger.hpp"
#include "src/sip/core/message_wrapper.hpp"

#define LOG_TAG "JNI-EventLoop"

EventLoop::EventLoop(Transport *transport, TransactionManager *tx_mgr, EventDispatcher *dispatcher)
        : _transport_ptr(transport), _tx_mgr_ptr(tx_mgr), _dispatcher_ptr(dispatcher) {
    Logger::tag(LOG_TAG).i("EventLoop created");
}

void EventLoop::start() {
    if (!_transport_ptr) {
        Logger::tag(LOG_TAG).e("start: transport 为空");
        return;
    }
    _running.store(true);
    // 把接收回调接到本 EventLoop；Transport 收到完整报文就会回调 on_raw_message
    _transport_ptr->set_recv_callback([this](const std::string &raw) {
        if (_running.load()) {
            on_raw_message(raw);
        }
    });
    Logger::tag(LOG_TAG).i("EventLoop started");
}

void EventLoop::stop() {
    _running.store(false);
    if (_transport_ptr) {
        _transport_ptr->set_recv_callback(nullptr);  // 解绑，避免残留引用
    }
    Logger::tag(LOG_TAG).i("EventLoop stopped");
}

bool EventLoop::is_running() const {
    return _running.load();
}

SipDirection EventLoop::on_raw_message(const std::string &raw) {
    if (raw.empty()) {
        return SipDirection::PARSE_ERROR;
    }

    // 1) 用 osip 解析原始报文（必须先 init）
    osip_message_t *msg = nullptr;
    if (osip_message_init(&msg) != 0 || !msg) {
        Logger::tag(LOG_TAG).e("osip_message_init 失败");
        return SipDirection::PARSE_ERROR;
    }
    int ret = osip_message_parse(msg, raw.c_str(), raw.size());
    if (ret != 0) {
        Logger::tag(LOG_TAG).e_fmt("SIP 报文解析失败 ret=%d", ret);
        osip_message_free(msg);
        return SipDirection::PARSE_ERROR;
    }

    // 2) 事务匹配（模块2）：响应按 branch，请求按 Call-ID
    Transaction *tx = _tx_mgr_ptr ? _tx_mgr_ptr->matchIncoming(msg) : nullptr;
    (void) tx;

    // 3) 分派
    SipDirection dir = dispatch_parsed(msg, raw);

    osip_message_free(msg);
    return dir;
}

SipDirection EventLoop::dispatch_parsed(osip_message_t *msg, const std::string &raw) {
    int status = osip_message_get_status_code(msg);

    std::lock_guard<std::mutex> lock(_dispatch_mutex);

    if (status > 0) {
        if (_dispatcher_ptr) {
            _dispatcher_ptr->on_response(msg, raw);
        }
        return SipDirection::RESPONSE;
    }

    // ===== 请求 =====
    std::string method = osip_msg_get_cseq_method(msg);
    if (_dispatcher_ptr) {
        _dispatcher_ptr->on_request(msg, raw);
    }
    return SipDirection::REQUEST;
}