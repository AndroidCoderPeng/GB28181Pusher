//
// Created by pengx on 2026/08/18.
//

#include "sip_core.hpp"

#include <osipparser2/osip_parser.h>

#include "src/sip/core/message_wrapper.hpp"
#include "src/logger.hpp"

#define LOG_TAG "JNI-SipCore"

// ===================== 工具 =====================

SipCore::SipCore() = default;

SipCore::~SipCore() {
    disconnect();
}

bool SipCore::connect(const std::string &server_ip, int server_port) {
    _transport.set_recv_callback([this](const std::string &raw) { on_raw_message(raw); });
    _transport.set_disconnect_callback([this]() {
        _connected.store(false);

        SipEvent event;
        event.type = SipEventType::TRANSPORT_DISCONNECTED;
        event.direction = SipEventDirection::RESPONSE;

        EventCallback callback;
        {
            std::lock_guard<std::mutex> lock(_event_mutex);
            callback = _event_cb;
        }
        if (callback) {
            callback(event);
        }
    });

    if (!_transport.connect_to_server(server_ip, server_port)) {
        _transport.set_recv_callback(nullptr);
        _transport.set_disconnect_callback(nullptr);
        Logger::tag(LOG_TAG).e_fmt("连接平台失败 %s:%d", server_ip.c_str(), server_port);
        return false;
    }
    _scheduler.start();
    _transport.start_recv();
    _connected.store(true);
    Logger::tag(LOG_TAG).i("SipCore 已连接平台");
    return true;
}

void SipCore::set_credentials(const std::string &username, const std::string &password) {
    _authenticator.set_credentials(username, password);
}

void SipCore::set_profile(const std::string &from_uri,
                          const std::string &to_uri,
                          const std::string &proxy_uri,
                          const std::string &local_ip) {
    _from_uri = from_uri;
    _to_uri = to_uri;
    _proxy_uri = proxy_uri;
    _local_ip = local_ip;
}

void SipCore::disconnect() {
    _connected.store(false);

    _transport.set_recv_callback(nullptr);
    _transport.set_disconnect_callback(nullptr);
    _transport.close();

    _scheduler.stop();

    _tx_mgr.terminateAll();
    _authenticator.reset();

    _register_tid.store(-1);
    Logger::tag(LOG_TAG).i("SipCore 已断开");
}

bool SipCore::is_connected() {
    return _connected.load() && _transport.is_connected();
}

bool SipCore::unregister() {
    return do_send_register(0);
}

void SipCore::set_event_callback(SipCore::EventCallback cb) {
    std::lock_guard<std::mutex> lock(_event_mutex);
    _event_cb = std::move(cb);
}

osip_uri_t *SipCore::make_uri(const std::string &uri_str) {
    osip_uri_t *uri = nullptr;
    if (osip_uri_init(&uri) != 0 || !uri) {
        return nullptr;
    }
    if (osip_uri_parse(uri, uri_str.c_str()) != 0) {
        osip_uri_free(uri);
        return nullptr;
    }
    return uri; // 调用方不要再 free，osip_message 接管
}

char *SipCore::make_via_str(const std::string &branch,
                            const std::string &host,
                            const std::string &protocol) {
    osip_via_t *via = osip_build_via(branch, host, protocol);
    if (!via) {
        return nullptr;
    }
    char *via_str = nullptr;
    osip_via_to_str(via, &via_str);
    osip_via_free(via);
    return via_str; // 调用方负责 osip_free(via_str)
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

    if (ev.type == SipEventType::RESPONSE_CHALLENGE && ev.method == "REGISTER") {
        if (_authenticator.parse_challenge(msg)) {
            Logger::tag(LOG_TAG).i("已解析，自动重发带鉴权的 REGISTER");
            do_send_register();
        }
    }

    osip_message_free(msg);

    EventCallback callback;
    {
        std::lock_guard<std::mutex> lock(_event_mutex);
        callback = _event_cb;
    }
    if (callback) {
        callback(ev);
    }

    // ACK 是一次性请求，ACK 事务处理完后可以删除。
    if (ev.type == SipEventType::ACK_REQUEST && ev.tid > 0) {
        _tx_mgr.terminate(ev.tid);
    }
}

SipEvent SipCore::build_event(osip_message_t *msg, const std::string &raw) {
    SipEvent ev;
    ev.raw = raw;

    int status = osip_message_get_status_code(msg);
    ev.direction = (status > 0) ? SipEventDirection::RESPONSE : SipEventDirection::REQUEST;
    ev.status_code = status;
    ev.method = osip_msg_get_cseq_method(msg);

    // 事务匹配
    Transaction tx;
    const bool matched = _tx_mgr.matchIncoming(msg, tx);
    if (!matched && ev.direction == SipEventDirection::REQUEST) {
        const int incoming_tid = _tx_mgr.createIncoming(msg);
        if (incoming_tid > 0) {
            _tx_mgr.find(incoming_tid, tx);
        }
    }

    if (tx.tid > 0) {
        ev.fill_from_transaction(tx.tid, tx.branch, tx.call_id, tx.cseq);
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
        } else if (ev.method == "SUBSCRIBE")
            ev.type = SipEventType::SUBSCRIBE_RESPONSE;
        else {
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
            ev.type = SipEventType::REGISTER_REQUEST;
        } else if (ev.method == "SUBSCRIBE")
            ev.type = SipEventType::SUBSCRIBE_REQUEST;
        else if (ev.method == "NOTIFY")
            ev.type = SipEventType::NOTIFY_REQUEST;
        else {
            ev.type = SipEventType::UNKNOWN;
        }
    }
    return ev;
}

// ===================== 注册 / 发送 =====================

bool SipCore::register_device() {
    return do_send_register();
}

bool SipCore::do_send_register(int expires) {
    if (!is_connected()) {
        Logger::tag(LOG_TAG).e("未连接，无法发送 REGISTER");
        return false;
    }
    osip_message_t *reg = nullptr;
    if (osip_message_init(&reg) != 0 || !reg) {
        return false;
    }

    osip_message_set_method(reg, const_cast<char *>("REGISTER"));
    osip_uri_t *uri = make_uri(_proxy_uri);
    if (!uri) {
        osip_message_free(reg);
        return false;
    }
    osip_message_set_uri(reg, uri);
    osip_message_set_from(reg, _from_uri.c_str());
    osip_message_set_to(reg, _to_uri.c_str());

    int tid = _tx_mgr.newOutgoing(TxMethod::REGISTER);
    Transaction tx;
    if (!_tx_mgr.find(tid, tx)) {
        return false;
    }
    osip_message_set_call_id(reg, tx.call_id.c_str());
    osip_message_set_cseq(reg, (std::to_string(tx.cseq) + " REGISTER").c_str());

    char *via_str = make_via_str(tx.branch, _local_ip, "TCP");
    if (via_str) {
        osip_message_set_via(reg, via_str);
        osip_free(via_str)
    }

    std::string contact = "<" + _from_uri + ">";
    osip_message_set_contact(reg, contact.c_str());
    osip_message_set_expires(reg, std::to_string(expires).c_str());

    // 鉴权头
    if (_authenticator.has_challenge()) {
        std::string auth = _authenticator.build_authorization("REGISTER", _proxy_uri);
        if (!auth.empty()) {
            osip_message_set_authorization(reg, auth.c_str());
        }
    }

    bool ok = _tx_mgr.sendRequest(reg, tid);
    osip_message_free(reg);
    if (ok && expires != 0) {
        _register_tid.store(tid);
        _scheduler.schedule_once(REGISTER_TIMEOUT_MS, [this, tid]() {
            SipEvent to;
            to.type = SipEventType::TRANSACTION_TIMEOUT;
            to.tid = tid;

            EventCallback callback;
            {
                std::lock_guard<std::mutex> lock(_event_mutex);
                callback = _event_cb;
            }
            if (callback) {
                callback(to);
            }
        });
    }
    return ok;
}

bool SipCore::send_message(const std::string &body, const std::string &content_type) {
    if (!is_connected()) {
        return false;
    }
    osip_message_t *msg = nullptr;
    if (osip_message_init(&msg) != 0 || !msg) {
        return false;
    }

    osip_message_set_method(msg, const_cast<char *>("MESSAGE"));
    osip_uri_t *uri = make_uri(_proxy_uri);
    if (!uri) {
        osip_message_free(msg);
        return false;
    }
    osip_message_set_uri(msg, uri);
    osip_message_set_from(msg, _from_uri.c_str());
    osip_message_set_to(msg, _to_uri.c_str());

    int tid = _tx_mgr.newOutgoing(TxMethod::MESSAGE);
    Transaction tx;
    if (!_tx_mgr.find(tid, tx)) {
        return false;
    }
    osip_message_set_call_id(msg, tx.call_id.c_str());
    osip_message_set_cseq(msg, (std::to_string(tx.cseq) + " MESSAGE").c_str());

    char *via_str = make_via_str(tx.branch, _local_ip, "TCP");
    if (via_str) {
        osip_message_set_via(msg, via_str);
        osip_free(via_str)
    }

    if (!body.empty()) {
        osip_message_set_body(msg, body.c_str(), body.size());
        osip_message_set_content_type(msg, content_type.c_str());
    }

    bool ok = _tx_mgr.sendRequest(msg, tid);
    osip_message_free(msg);
    return ok;
}

bool SipCore::send_response(int tid,
                            int code,
                            const std::string &reason,
                            const std::string &body,
                            const std::string &content_type) {
    return do_send_response(tid, code, reason, body, content_type);
}

bool SipCore::do_send_response(int tid,
                               int code,
                               const std::string &reason,
                               const std::string &body,
                               const std::string &content_type) {
    if (!is_connected()) {
        return false;
    }
    Transaction tx;
    if (!_tx_mgr.find(tid, tx)) {
        Logger::tag(LOG_TAG).e_fmt("send_response: 未找到事务 tid=%d", tid);
        return false;
    }
    osip_message_t *resp = nullptr;
    if (osip_message_init(&resp) != 0 || !resp) {
        return false;
    }

    osip_message_set_status_code(resp, code);
    osip_message_set_reason_phrase(resp, const_cast<char *>(reason.c_str()));
    if (!tx.from.empty()) {
        osip_message_set_from(resp, tx.from.c_str());
    } else {
        osip_message_set_from(resp, _from_uri.c_str());
    }
    if (!tx.to.empty()) {
        osip_message_set_to(resp, tx.to.c_str());
    } else {
        osip_message_set_to(resp, _to_uri.c_str());
    }
    osip_message_set_call_id(resp, tx.call_id.c_str());
    // CSeq 方法回填原请求的 method
    osip_message_set_cseq(resp,
                          (std::to_string(tx.cseq) + " "
                                  + _tx_mgr.tx_method_name(tx.method)).c_str());

    if (!tx.via.empty()) {
        osip_message_set_via(resp, tx.via.c_str());
    } else {
        char *via_str = make_via_str(tx.branch, _local_ip, "TCP");
        if (via_str) {
            osip_message_set_via(resp, via_str);
            osip_free(via_str)
        }
    }

    if (!body.empty()) {
        osip_message_set_body(resp, body.c_str(), body.size());
        osip_message_set_content_type(resp, content_type.c_str());
    }

    bool ok = _tx_mgr.sendResponse(resp, tid);
    osip_message_free(resp);
    if (ok && code >= 200 && tx.method != TxMethod::INVITE) {
        _tx_mgr.terminate(tid);
    }
    return ok;
}

int SipCore::send_invite(const std::string &to_uri,
                         const std::string &subject,
                         const std::string &sdp) {
    return do_send_invite(to_uri, subject, sdp);
}

std::string SipCore::get_call_id(int tid) {
    Transaction tx;
    if (!_tx_mgr.find(tid, tx)) {
        return { };
    }
    return tx.call_id;
}

int SipCore::do_send_invite(const std::string &to_uri,
                            const std::string &subject,
                            const std::string &sdp) {
    if (!is_connected()) {
        return -1;
    }
    osip_message_t *inv = nullptr;
    if (osip_message_init(&inv) != 0 || !inv) {
        return -1;
    }

    osip_message_set_method(inv, const_cast<char *>("INVITE"));
    osip_uri_t *uri = make_uri(to_uri);
    if (!uri) {
        osip_message_free(inv);
        return -1;
    }
    osip_message_set_uri(inv, uri);
    osip_message_set_from(inv, _from_uri.c_str());
    osip_message_set_to(inv, to_uri.c_str());

    int tid = _tx_mgr.newCall(); // 分配 did + call_id
    Transaction tx;
    if (!_tx_mgr.find(tid, tx)) {
        osip_message_free(inv);
        return -1;
    }
    osip_message_set_call_id(inv, tx.call_id.c_str());
    osip_message_set_cseq(inv, (std::to_string(tx.cseq) + " INVITE").c_str());

    char *via_str = make_via_str(tx.branch, _local_ip, "TCP");
    if (via_str) {
        osip_message_set_via(inv, via_str);
        osip_free(via_str)
    }

    std::string contact = "<" + _from_uri + ">";
    osip_message_set_contact(inv, contact.c_str());

    if (!subject.empty()) {
        osip_message_set_subject(inv, subject.c_str());
    }
    if (!sdp.empty()) {
        osip_message_set_body(inv, sdp.c_str(), sdp.size());
        osip_message_set_content_type(inv, "application/sdp");
    }

    bool ok = _tx_mgr.sendRequest(inv, tid);
    osip_message_free(inv);
    return ok ? tid : -1;
}

bool SipCore::send_ack(int tid) {
    return do_send_ack(tid);
}

bool SipCore::send_subscribe(const std::string &to_uri,
                             const std::string &event_type,
                             int expires) {
    return do_send_subscribe(to_uri, event_type, expires);
}

bool SipCore::do_send_ack(int tid) {
    if (!is_connected()) {
        return false;
    }
    Transaction tx;
    if (!_tx_mgr.find(tid, tx)) {
        return false;
    }
    osip_message_t *ack = nullptr;
    if (osip_message_init(&ack) != 0 || !ack) {
        return false;
    }

    osip_message_set_method(ack, const_cast<char *>("ACK"));
    osip_uri_t *uri = make_uri(_proxy_uri);
    if (!uri) {
        osip_message_free(ack);
        return false;
    }
    osip_message_set_uri(ack, uri);
    osip_message_set_from(ack, _from_uri.c_str());
    osip_message_set_to(ack, _to_uri.c_str());
    osip_message_set_call_id(ack, tx.call_id.c_str());
    osip_message_set_cseq(ack, (std::to_string(tx.cseq) + " ACK").c_str());

    char *via_str = make_via_str(tx.branch, _local_ip, "TCP");
    if (via_str) {
        osip_message_set_via(ack, via_str);
        osip_free(via_str)
    }

    bool ok = _tx_mgr.sendRequest(ack, tid);
    osip_message_free(ack);
    return ok;
}

bool SipCore::do_send_subscribe(const std::string &to_uri,
                                const std::string &event_type,
                                int expires) {
    if (!is_connected() || to_uri.empty() || event_type.empty()) {
        return false;
    }

    osip_message_t *subscribe = nullptr;

    if (osip_message_init(&subscribe) != 0 || !subscribe) {
        return false;
    }

    osip_message_set_method(subscribe, const_cast<char *>("SUBSCRIBE"));
    osip_uri_t *uri = make_uri(to_uri);
    if (!uri) {
        osip_message_free(subscribe);
        return false;
    }
    osip_message_set_uri(subscribe, uri);
    osip_message_set_from(subscribe, _from_uri.c_str());
    osip_message_set_to(subscribe, to_uri.c_str());

    int tid = _tx_mgr.newOutgoing(TxMethod::SUBSCRIBE);

    Transaction tx;
    if (!_tx_mgr.find(tid, tx)) {
        osip_message_free(subscribe);
        _tx_mgr.terminate(tid);
        return false;
    }

    osip_message_set_call_id(subscribe, tx.call_id.c_str());
    osip_message_set_cseq(subscribe, (std::to_string(tx.cseq) + " SUBSCRIBE").c_str());
    char *via_str = make_via_str(tx.branch, _local_ip, "TCP");
    if (!via_str) {
        osip_message_free(subscribe);
        _tx_mgr.terminate(tid);
        return false;
    }

    osip_message_set_via(subscribe, via_str);
    osip_free(via_str)

    osip_message_set_contact(subscribe, ("<" + _from_uri + ">").c_str());
    osip_message_set_header(subscribe, "Event", event_type.c_str());
    osip_message_set_expires(subscribe, std::to_string(expires).c_str());

    const bool result = _tx_mgr.sendRequest(subscribe, tid);

    osip_message_free(subscribe);

    if (!result) {
        _tx_mgr.terminate(tid);
    }

    return result;
}

bool SipCore::send_bye(const std::string &call_id) {
    return do_send_bye(call_id);
}

bool SipCore::do_send_bye(const std::string &call_id) {
    if (!is_connected() || call_id.empty()) {
        return false;
    }

    // 先读取现有 INVITE 对话，用它取得 Call-ID 和下一个 CSeq
    Transaction dialog_tx;
    if (!_tx_mgr.findByCallId(call_id, dialog_tx)) {
        Logger::tag(LOG_TAG).e_fmt("send_bye: 未找到 Call-ID=%s", call_id.c_str());
        return false;
    }

    // 创建 BYE 事务，生成新的 branch 和 tid
    const int bye_tid = _tx_mgr.newOutgoing(TxMethod::BYE, dialog_tx.call_id, dialog_tx.cseq + 1);
    Transaction bye_tx;
    if (!_tx_mgr.find(bye_tid, bye_tx)) {
        return false;
    }

    osip_message_t *bye = nullptr;
    if (osip_message_init(&bye) != 0 || !bye) {
        _tx_mgr.terminate(bye_tid);
        return false;
    }

    osip_message_set_method(bye, const_cast<char *>("BYE"));
    osip_uri_t *uri = make_uri(_proxy_uri);
    if (!uri) {
        osip_message_free(bye);
        _tx_mgr.terminate(bye_tid);
        return false;
    }
    osip_message_set_uri(bye, uri);
    osip_message_set_from(bye, _from_uri.c_str());
    osip_message_set_to(bye, _to_uri.c_str());
    osip_message_set_call_id(bye, bye_tx.call_id.c_str());
    osip_message_set_cseq(bye, (std::to_string(bye_tx.cseq) + " BYE").c_str());

    char *via_str = make_via_str(bye_tx.branch, _local_ip, "TCP");
    if (!via_str) {
        osip_message_free(bye);
        _tx_mgr.terminate(bye_tid);
        return false;
    }

    osip_message_set_via(bye, via_str);
    osip_free(via_str)

    const bool ok = _tx_mgr.sendRequest(bye, bye_tid);
    osip_message_free(bye);
    if (!ok) {
        _tx_mgr.terminate(bye_tid);
    }
    return ok;
}