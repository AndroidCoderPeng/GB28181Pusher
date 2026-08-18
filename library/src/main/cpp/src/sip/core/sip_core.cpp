//
// Created by pengx on 2026/08/18.
//

#include "sip_core.hpp"

#include <osipparser2/osip_parser.h>

#include "src/logger.hpp"
#include "src/sip/core/message_wrapper.hpp"

#define LOG_TAG "JNI-SipCore"

SipCore::SipCore() = default;

SipCore::~SipCore() {
    disconnect();
}

bool SipCore::connect(const std::string &server_ip, int server_port) {
    if (!_transport.connect_to_server(server_ip, server_port)) {
        Logger::tag(LOG_TAG).e_fmt("连接平台失败 %s:%d", server_ip.c_str(), server_port);
        return false;
    }
    _scheduler.start();
    _transport.set_recv_callback([this](const std::string &raw) {
        on_raw_message(raw);
    });
    _transport.start_recv();
    _connected.store(true);
    Logger::tag(LOG_TAG).i("SipCore 已连接平台");
    return true;
}

void SipCore::set_credentials(const std::string &username, const std::string &password) {
    _authenticator.set_credentials(username, password);
}

void SipCore::disconnect() {
    _connected.store(false);
    _transport.set_recv_callback(nullptr);
    _transport.close();
    _scheduler.stop();
    _register_tid.store(-1);
    Logger::tag(LOG_TAG).i("SipCore 已断开");
}

bool SipCore::is_connected() const {
    return _connected.load() && _transport.is_connected();
}

void SipCore::set_event_callback(SipCore::EventCallback cb) {
    std::lock_guard<std::mutex> lock(_event_mutex);
    _event_cb = std::move(cb);
}

// ===================== 接收处理 =====================

void SipCore::on_raw_message(const std::string &raw) {
    if (raw.empty()) {
        return;
    }
    osip_message_t *msg = nullptr;
    if (osip_message_init(&msg) != 0 || !msg) {
        Logger::tag(LOG_TAG).e("osip_message_init 失败");
        return;
    }
    if (osip_message_parse(msg, raw.c_str(), raw.size()) != 0) {
        Logger::tag(LOG_TAG).e("SIP 报文解析失败");
        osip_message_free(msg);
        return;
    }

    SipEvent ev = build_event(msg, raw);

    if (ev.type == SipEventType::RESPONSE_CHALLENGE) {
        if (_authenticator.parse_challenge(msg)) {
            Logger::tag(LOG_TAG).i("已解析，自动重发带鉴权的 REGISTER");
            do_send_register();
        }
    }

    osip_message_free(msg);   // SipEvent 已拷贝所需字段

    {
        std::lock_guard<std::mutex> lock(_event_mutex);
        if (_event_cb) {
            _event_cb(ev);
        }
    }
}

SipEvent SipCore::build_event(osip_message_t *msg, const std::string &raw) {
    SipEvent ev;
    ev.raw = raw;

    int status = osip_message_get_status_code(msg);
    ev.direction = (status > 0) ? SipEventDirection::RESPONSE : SipEventDirection::REQUEST;
    ev.status_code = status;
    ev.method = osip_msg_get_cseq_method(msg);

    // 事务匹配（值拷贝，避免悬空指针）
    Transaction *tx = _tx_mgr.matchIncoming(msg);
    if (tx) {
        ev.fill_from_transaction(tx->tid, tx->branch, tx->call_id, tx->cseq);
    }

    // 事件类型归类
    if (ev.direction == SipEventDirection::RESPONSE) {
        if (ev.status_code == 401 || ev.status_code == 407) {
            ev.type = SipEventType::RESPONSE_CHALLENGE;
        } else if (ev.method == "REGISTER") {
            ev.type = SipEventType::REGISTER_RESPONSE;
        } else if (ev.method == "INVITE") {
            ev.type = SipEventType::INVITE_RESPONSE;
        } else if (ev.method == "MESSAGE") {
            ev.type = SipEventType::MESSAGE_RESPONSE;
        } else {
            ev.type = SipEventType::UNKNOWN;
        }
    } else {
        if (ev.method == "INVITE") {
            ev.type = SipEventType::INVITE_REQUEST;
        } else if (ev.method == "ACK") {
            ev.type = SipEventType::ACK_REQUEST;
        } else if (ev.method == "BYE") {
            ev.type = SipEventType::BYE_REQUEST;
        } else if (ev.method == "MESSAGE") {
            ev.type = SipEventType::MESSAGE_REQUEST;
        } else if (ev.method == "REGISTER") {
            ev.type = SipEventType::REGISTER_RESPONSE;
        } else {
            ev.type = SipEventType::UNKNOWN;
        }
    }
    return ev;
}

// ===================== 注册 / 发送 =====================

bool SipCore::register_device() {
    return do_send_register();
}

bool SipCore::do_send_register() {
// 【占位】REGISTER 报文构建依赖 SipContext（from/to/proxy URI）、
    // osip 构建 + message_wrapper 协助 + osip_build_via。
    // 这部分需基于现有 register_manager 的 eXosip 构建逻辑重写为 osip 原生构建。
    // 此处聚焦核心流转：构建 → 附加 Authorization → 建事务 → 发送 → 挂超时。
    osip_message_t *reg = nullptr;
    osip_message_init(&reg);
    // TODO: 填充 From/To/Contact/Via/Call-ID/CSeq/Expires（来自 SipContext）

    if (_authenticator.has_challenge()) {
        // TODO: uri 应从 SipContext 的 proxy_uri 取，例如 "sip:host:port"
        std::string uri = "sip:placeholder";   // 待接 SipContext
        std::string auth = _authenticator.build_authorization("REGISTER", uri);
        if (!auth.empty()) {
            osip_message_set_authorization(reg, auth.c_str());
        }
    }

    int tid = _tx_mgr.newOutgoing(TxMethod::REGISTER);
    bool ok = _tx_mgr.sendRequest(reg, tid);
    osip_message_free(reg);
    if (ok) {
        _register_tid.store(tid);
        // 注册超时
        _scheduler.schedule_once(REGISTER_TIMEOUT_MS, [this, tid]() {
            SipEvent to;
            to.type = SipEventType::TRANSACTION_TIMEOUT;
            to.tid = tid;
            std::lock_guard<std::mutex> lock(_event_mutex);
            if (_event_cb) {
                _event_cb(to);
            }
        });
    }
    return ok;
}

bool SipCore::send_message(const std::string &body, const std::string &content_type) {
    osip_message_t *msg = nullptr;
    osip_message_init(&msg);
    // TODO: 构建 MESSAGE + body + Content-Type（来自 SipContext）
    int tid = _tx_mgr.newOutgoing(TxMethod::MESSAGE);
    bool ok = _tx_mgr.sendRequest(msg, tid);
    osip_message_free(msg);
    return ok;
}