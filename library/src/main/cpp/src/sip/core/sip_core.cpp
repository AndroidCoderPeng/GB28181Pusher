//
// Created by pengx on 2026/08/18.
//

#include "sip_core.hpp"

#include <utility>

#include <osipparser2/osip_parser.h>

#include "src/sip/core/message_wrapper.hpp"
#include "src/logger.hpp"

#define LOG_TAG "JNI-SipCore"

SipCore::SipCore() {
    const int result = osip_init(&_osip_ptr);
    if (result != 0 || !_osip_ptr) {
        Logger::tag(LOG_TAG).e_fmt("osip_init 失败，result=%d", result);
        _osip_ptr = nullptr;
        return;
    }

    Logger::tag(LOG_TAG).i("oSIP 初始化成功");
}

SipCore::~SipCore() {
    disconnect();

    if (_osip_ptr) {
        osip_release(_osip_ptr);
        _osip_ptr = nullptr;
        Logger::tag(LOG_TAG).i("oSIP 已释放");
    }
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

void SipCore::set_event_callback(SipCore::EventCallback cb) {
    std::lock_guard<std::mutex> lock(_event_mutex);
    _event_cb = std::move(cb);
}

bool SipCore::connect(const std::string &server_ip, int server_port) {
    if (!_osip_ptr) {
        Logger::tag(LOG_TAG).e("oSIP 未初始化，无法连接");
        return false;
    }

    _transport.set_recv_callback([this](const std::string &raw) { on_raw_message(raw); });
    _transport.set_disconnect_callback([this]() {
        _connected.store(false);

        _tx_mgr.terminate_all();
        cancel_all_transaction_timeouts();

        dispatch_transport_event(SipEventType::TRANSPORT_DISCONNECTED);
    });

    if (!_transport.connect_to_server(server_ip, server_port)) {
        _transport.set_recv_callback(nullptr);
        _transport.set_disconnect_callback(nullptr);
        Logger::tag(LOG_TAG).e_fmt("连接平台失败 %s:%d", server_ip.c_str(), server_port);
        return false;
    }

    _connected.store(true);
    _scheduler.start();
    _transport.start_recv();
    dispatch_transport_event(SipEventType::TRANSPORT_CONNECTED);
    Logger::tag(LOG_TAG).i("SipCore 已连接平台");
    return true;
}

void SipCore::disconnect() {
    _connected.store(false);

    _transport.set_recv_callback(nullptr);
    _transport.set_disconnect_callback(nullptr);
    _transport.close();

    cancel_all_transaction_timeouts();
    _scheduler.stop();

    _tx_mgr.terminate_all();
    _authenticator.reset();

    _register_tid.store(-1);
    Logger::tag(LOG_TAG).i("SipCore 已断开");
}

bool SipCore::is_connected() {
    return _connected.load() && _transport.is_connected();
}

std::string SipCore::append_tag_if_missing(const std::string &uri, const std::string &tag) {
    if (uri.empty() || tag.empty()) {
        return uri;
    }

    if (uri.find(";tag=") != std::string::npos) {
        return uri;
    }

    return uri + ";tag=" + tag;
}

bool SipCore::is_final_response(int status_code) {
    return status_code >= 200 && status_code <= 699;
}

osip_uri_t *SipCore::make_uri(const std::string &uri) {
    if (uri.empty()) {
        return nullptr;
    }

    osip_uri_t *parsed_uri = nullptr;
    if (osip_uri_init(&parsed_uri) != 0 || !parsed_uri) {
        return nullptr;
    }

    if (osip_uri_parse(parsed_uri, uri.c_str()) != 0) {
        osip_uri_free(parsed_uri);
        return nullptr;
    }

    return parsed_uri;
}

char *SipCore::make_via_str(const std::string &branch,
                            const std::string &host,
                            const std::string &protocol) {
    osip_via_t *via = osip_build_via(branch, host, protocol);
    if (!via) {
        return nullptr;
    }

    char *result = nullptr;
    if (osip_via_to_str(via, &result) != 0) {
        result = nullptr;
    }
    osip_via_free(via);
    return result;
}

void SipCore::dispatch_event(SipEvent &event) {
    EventCallback callback;

    {
        std::lock_guard<std::mutex> lock(_event_mutex);
        callback = _event_cb;
    }

    if (callback) {
        callback(event);
    }
}

void SipCore::dispatch_transport_event(SipEventType type) {
    SipEvent event;
    event.type = type;
    event.direction = type == SipEventType::TRANSPORT_CONNECTED
                      ? SipEventDirection::RESPONSE
                      : SipEventDirection::REQUEST;
    dispatch_event(event);
}

void SipCore::on_raw_message(const std::string &raw) {
    if (raw.empty() || !_connected.load() || !_osip_ptr) {
        return;
    }

    osip_message_t *message = nullptr;
    if (osip_message_init(&message) != 0 || !message) {
        Logger::tag(LOG_TAG).e("osip_message_init 失败");
        return;
    }
    if (osip_message_parse(message, raw.c_str(), raw.size()) != 0) {
        Logger::tag(LOG_TAG).e("SIP 报文解析失败");
        osip_message_free(message);
        return;
    }

    SipEvent event = build_event(message, raw);

    /*
     * 所有 SIP 响应都必须取消对应事务的超时定时器。
     *
     * 原来这里只处理 401/407，导致：
     * REGISTER 收到 200 OK 后，5 秒后仍触发 408；
     * MESSAGE、BYE、SUBSCRIBE 也存在同样问题。
     */
    if (event.direction == SipEventDirection::RESPONSE && event.tid > 0) {
        _tx_mgr.update_from_response(event.tid, message);
        cancel_transaction_timeout(event.tid);
    }

    /*
     * 收到 REGISTER 的 401/407 后，解析 challenge 并自动发送
     * 带 Digest Authorization 的第二个 REGISTER。
     */
    if (event.type == SipEventType::RESPONSE_CHALLENGE && event.method == "REGISTER") {
        if (_authenticator.parse_challenge(message)) {
            Logger::tag(LOG_TAG).i("REGISTER Digest challenge 已解析");
            const bool sent = do_send_register();
            if (!sent) {
                Logger::tag(LOG_TAG).e("REGISTER Digest 请求发送失败");
            }
        } else {
            Logger::tag(LOG_TAG).e("REGISTER Digest challenge 解析失败");
        }
    }

    osip_message_free(message);

    dispatch_event(event);

    // ACK 是一次性请求。
    // 这里只删除 ACK 自身事务，不删除 INVITE 对话事务。
    if (event.type == SipEventType::ACK_REQUEST && event.tid > 0) {
        _tx_mgr.terminate(event.tid);
        cancel_transaction_timeout(event.tid);
    }
}

SipEvent SipCore::build_event(osip_message_t *message, const std::string &raw) {
    SipEvent event;
    event.raw = raw;

    if (!message) {
        return event;
    }

    const int status_code = osip_message_get_status_code(message);
    event.status_code = status_code;
    event.direction = (status_code > 0) ? SipEventDirection::RESPONSE : SipEventDirection::REQUEST;
    event.method = osip_msg_get_cseq_method(message);

    // 事务匹配
    Transaction transaction;
    const bool matched = _tx_mgr.match_incoming(message, transaction);
    if (!matched && event.direction == SipEventDirection::REQUEST) {
        const int incoming_tid = _tx_mgr.create_incoming(message);
        if (incoming_tid > 0) {
            _tx_mgr.find(incoming_tid, transaction);
        }
    }

    if (transaction.tid > 0) {
        event.fill_from_transaction(transaction);
    }

    // 事件类型归类
    if (event.direction == SipEventDirection::RESPONSE) {
        if (status_code == 401 || status_code == 407) {
            event.type = SipEventType::RESPONSE_CHALLENGE;
        } else if (event.method == "REGISTER") {
            event.type = SipEventType::REGISTER_RESPONSE;
        } else if (event.method == "INVITE") {
            event.type = SipEventType::INVITE_RESPONSE;
        } else if (event.method == "MESSAGE") {
            event.type = SipEventType::MESSAGE_RESPONSE;
        } else if (event.method == "SUBSCRIBE") {
            event.type = SipEventType::SUBSCRIBE_RESPONSE;
        } else {
            event.type = SipEventType::UNKNOWN;
        }
        return event;
    }

    if (event.method == "REGISTER") {
        event.type = SipEventType::REGISTER_REQUEST;
    } else if (event.method == "INVITE") {
        event.type = SipEventType::INVITE_REQUEST;
    } else if (event.method == "ACK") {
        event.type = SipEventType::ACK_REQUEST;
    } else if (event.method == "BYE") {
        event.type = SipEventType::BYE_REQUEST;
    } else if (event.method == "MESSAGE") {
        event.type = SipEventType::MESSAGE_REQUEST;
    } else if (event.method == "SUBSCRIBE") {
        event.type = SipEventType::SUBSCRIBE_REQUEST;
    } else if (event.method == "NOTIFY") {
        event.type = SipEventType::NOTIFY_REQUEST;
    } else {
        event.type = SipEventType::UNKNOWN;
    }
    return event;
}

bool SipCore::register_device() {
    return do_send_register();
}

bool SipCore::unregister() {
    return do_send_register(0);
}

bool SipCore::do_send_register(int expires) {
    if (!is_connected()) {
        Logger::tag(LOG_TAG).e("未连接，无法发送 REGISTER");
        return false;
    }

    std::string from_uri;
    std::string to_uri;
    std::string proxy_uri;
    std::string local_ip;

    {
        std::lock_guard<std::mutex> lock(_profile_mutex);
        from_uri = _from_uri;
        to_uri = _to_uri;
        proxy_uri = _proxy_uri;
        local_ip = _local_ip;
    }

    osip_message_t *register_message = nullptr;
    if (osip_message_init(&register_message) != 0 || !register_message) {
        return false;
    }

    osip_message_set_method(register_message, osip_strdup("REGISTER"));

    osip_uri_t *request_uri = make_uri(proxy_uri);
    if (!request_uri) {
        osip_message_free(register_message);
        return false;
    }
    osip_message_set_uri(register_message, request_uri);

    osip_message_set_from(register_message, from_uri.c_str());
    osip_message_set_to(register_message, to_uri.c_str());

    int tid = _tx_mgr.new_outgoing(TxMethod::REGISTER);
    Transaction transaction;
    if (!_tx_mgr.find(tid, transaction)) {
        osip_message_free(register_message);
        _tx_mgr.terminate(tid);
        return false;
    }

    osip_message_set_call_id(register_message, transaction.call_id.c_str());
    osip_message_set_cseq(register_message,
                          (std::to_string(transaction.cseq) + " REGISTER").c_str());

    char *via_string = make_via_str(transaction.branch, local_ip, "TCP");
    if (!via_string) {
        osip_message_free(register_message);
        _tx_mgr.terminate(tid);
        return false;
    }
    osip_message_set_via(register_message, via_string);
    osip_free(via_string)

    std::string contact = "<" + from_uri + ">";
    osip_message_set_contact(register_message, contact.c_str());
    osip_message_set_expires(register_message, std::to_string(expires).c_str());

    // 鉴权头
    if (_authenticator.has_challenge()) {
        std::string authorization = _authenticator.build_authorization("REGISTER", proxy_uri);
        if (!authorization.empty()) {
            osip_message_set_authorization(register_message, authorization.c_str());
        }
    }

    const bool sent = _tx_mgr.send_request(register_message, tid);
    osip_message_free(register_message);
    if (!sent) {
        _tx_mgr.terminate(tid);
        return false;
    }

    _register_tid.store(tid);
    schedule_transaction_timeout(tid, REGISTER_TIMEOUT_MS);
    return sent;
}

bool SipCore::send_message(const std::string &body, const std::string &content_type) {
    if (!is_connected()) {
        return false;
    }

    std::string from_uri;
    std::string to_uri;
    std::string proxy_uri;
    std::string local_ip;

    {
        std::lock_guard<std::mutex> lock(_profile_mutex);
        from_uri = _from_uri;
        to_uri = _to_uri;
        proxy_uri = _proxy_uri;
        local_ip = _local_ip;
    }

    osip_message_t *message = nullptr;
    if (osip_message_init(&message) != 0 || !message) {
        return false;
    }

    osip_message_set_method(message, osip_strdup("MESSAGE"));

    osip_uri_t *request_uri = make_uri(proxy_uri);
    if (!request_uri) {
        osip_message_free(message);
        return false;
    }
    osip_message_set_uri(message, request_uri);

    osip_message_set_from(message, from_uri.c_str());
    osip_message_set_to(message, to_uri.c_str());

    int tid = _tx_mgr.new_outgoing(TxMethod::MESSAGE);
    Transaction transaction;
    if (!_tx_mgr.find(tid, transaction)) {
        osip_message_free(message);
        _tx_mgr.terminate(tid);
        return false;
    }
    osip_message_set_call_id(message, transaction.call_id.c_str());
    osip_message_set_cseq(message, (std::to_string(transaction.cseq) + " MESSAGE").c_str());

    char *via_string = make_via_str(transaction.branch, local_ip, "TCP");
    if (!via_string) {
        osip_message_free(message);
        _tx_mgr.terminate(tid);
        return false;
    }
    osip_message_set_via(message, via_string);
    osip_free(via_string)

    if (!body.empty()) {
        osip_message_set_body(message, body.c_str(), body.size());
        osip_message_set_content_type(message, content_type.c_str());
    }

    const bool sent = _tx_mgr.send_request(message, tid);
    osip_message_free(message);

    if (!sent) {
        _tx_mgr.terminate(tid);
        return false;
    }

    schedule_transaction_timeout(tid, MESSAGE_TIMEOUT_MS);
    return true;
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
    if (!is_connected() || tid <= 0 || code < 100 || code > 699) {
        return false;
    }

    Transaction transaction;
    if (!_tx_mgr.find(tid, transaction)) {
        Logger::tag(LOG_TAG).e_fmt("send_response: 未找到事务 tid=%d", tid);
        return false;
    }

    osip_message_t *response = nullptr;
    if (osip_message_init(&response) != 0 || !response) {
        return false;
    }

    osip_message_set_status_code(response, code);
    osip_message_set_reason_phrase(response, osip_strdup(reason.c_str()));

    const std::string from_uri = transaction.from.empty() ? _from_uri : transaction.from;
    osip_message_set_from(response, from_uri.c_str());

    std::string to_uri = transaction.to.empty() ? _to_uri : transaction.to;
    std::string generated_to_tag;
    if (transaction.method == TxMethod::INVITE && code >= 200 && transaction.to_tag.empty()) {
        generated_to_tag = _tx_mgr.generate_tag();
        _tx_mgr.update_to_tag(tid, generated_to_tag);
        to_uri = append_tag_if_missing(to_uri, generated_to_tag);
    } else if (!transaction.to_tag.empty()) {
        to_uri = append_tag_if_missing(to_uri, transaction.to_tag);
    }
    osip_message_set_to(response, to_uri.c_str());

    osip_message_set_call_id(response, transaction.call_id.c_str());
    osip_message_set_cseq(response, (std::to_string(transaction.cseq) + " "
            + _tx_mgr.tx_method_name(transaction.method)).c_str());

    if (!transaction.via.empty()) {
        osip_message_set_via(response, transaction.via.c_str());
    } else {
        char *via_string = make_via_str(transaction.branch, _local_ip, "TCP");
        if (via_string) {
            osip_message_set_via(response, via_string);
            osip_free(via_string)
        }
    }

    if (!body.empty()) {
        osip_message_set_body(response, body.c_str(), body.size());
        osip_message_set_content_type(response, content_type.c_str());
    }

    const bool sent = _tx_mgr.send_response(response, tid);
    osip_message_free(response);
    if (!sent) {
        return false;
    }

    // INVITE 200 OK 后保留对话事务，
    // 直到 ACK/BYE 或最终断开时再清理。
    if (is_final_response(code) && transaction.method != TxMethod::INVITE) {
        _tx_mgr.terminate(tid);
    }

    return true;
}

int SipCore::send_invite(const std::string &to_uri,
                         const std::string &subject,
                         const std::string &sdp) {
    return do_send_invite(to_uri, subject, sdp);
}

int SipCore::do_send_invite(const std::string &to_uri,
                            const std::string &subject,
                            const std::string &sdp) {
    if (!is_connected() ||
            to_uri.empty()) {
        return -1;
    }

    std::string from_uri;
    std::string local_ip;

    {
        std::lock_guard<std::mutex> lock(_profile_mutex);
        from_uri = _from_uri;
        local_ip = _local_ip;
    }

    osip_message_t *invite = nullptr;
    if (osip_message_init(&invite) != 0 || !invite) {
        return -1;
    }

    osip_message_set_method(invite, osip_strdup("INVITE"));

    osip_uri_t *request_uri = make_uri(to_uri);
    if (!request_uri) {
        osip_message_free(invite);
        return -1;
    }
    osip_message_set_uri(invite, request_uri);

    osip_message_set_from(invite, from_uri.c_str());
    osip_message_set_to(invite, to_uri.c_str());

    int tid = _tx_mgr.new_call();
    Transaction transaction;
    if (!_tx_mgr.find(tid, transaction)) {
        osip_message_free(invite);
        _tx_mgr.terminate(tid);
        return -1;
    }

    osip_message_set_call_id(invite, transaction.call_id.c_str());
    osip_message_set_cseq(invite, (std::to_string(transaction.cseq) + " INVITE").c_str());

    char *via_string = make_via_str(transaction.branch, local_ip, "TCP");
    if (!via_string) {
        osip_message_free(invite);
        _tx_mgr.terminate(tid);
        return -1;
    }
    osip_message_set_via(invite, via_string);
    osip_free(via_string)

    std::string contact = "<" + _from_uri + ">";
    osip_message_set_contact(invite, contact.c_str());

    if (!subject.empty()) {
        osip_message_set_subject(invite, subject.c_str());
    }

    if (!sdp.empty()) {
        osip_message_set_body(invite, sdp.c_str(), sdp.size());
        osip_message_set_content_type(invite, "application/sdp");
    }

    const bool sent = _tx_mgr.send_request(invite, tid);
    osip_message_free(invite);
    if (!sent) {
        _tx_mgr.terminate(tid);
        return -1;
    }

    schedule_transaction_timeout(tid, INVITE_TIMEOUT_MS);
    return tid;
}

bool SipCore::send_ack(int tid) {
    return do_send_ack(tid);
}

bool SipCore::do_send_ack(int tid) {
    if (!is_connected() ||
            tid <= 0) {
        return false;
    }

    Transaction dialog;
    if (!_tx_mgr.find(tid, dialog)) {
        return false;
    }

    if (dialog.method != TxMethod::INVITE) {
        return false;
    }

    std::string from_uri;
    std::string proxy_uri;
    std::string local_ip;

    {
        std::lock_guard<std::mutex> lock(_profile_mutex);
        from_uri = _from_uri;
        proxy_uri = _proxy_uri;
        local_ip = _local_ip;
    }

    const int ack_tid = _tx_mgr.new_outgoing(TxMethod::ACK, dialog.call_id, dialog.cseq);

    Transaction ack_transaction;
    if (!_tx_mgr.find(ack_tid, ack_transaction)) {
        return false;
    }

    osip_message_t *ack = nullptr;
    if (osip_message_init(&ack) != 0 || !ack) {
        _tx_mgr.terminate(ack_tid);
        return false;
    }

    osip_message_set_method(ack, osip_strdup("ACK"));

    osip_uri_t *request_uri = make_uri(dialog.remote_target.empty() ? proxy_uri
                                                                    : dialog.remote_target);
    if (!request_uri) {
        osip_message_free(ack);
        _tx_mgr.terminate(ack_tid);
        return false;
    }
    osip_message_set_uri(ack, request_uri);

    std::string ack_from = dialog.from.empty() ? from_uri : dialog.from;
    std::string ack_to = dialog.to.empty() ? _to_uri : dialog.to;
    if (!dialog.to_tag.empty()) {
        ack_to = append_tag_if_missing(ack_to, dialog.to_tag);
    }
    osip_message_set_from(ack, ack_from.c_str());
    osip_message_set_to(ack, ack_to.c_str());

    osip_message_set_call_id(ack, dialog.call_id.c_str());
    osip_message_set_cseq(ack, (std::to_string(dialog.cseq) + " ACK").c_str());

    char *via_string = make_via_str(ack_transaction.branch, local_ip, "TCP");
    if (!via_string) {
        osip_message_free(ack);
        _tx_mgr.terminate(ack_tid);
        return false;
    }
    osip_message_set_via(ack, via_string);
    osip_free(via_string)

    const bool sent = _tx_mgr.send_request(ack, ack_tid);
    osip_message_free(ack);
    _tx_mgr.terminate(ack_tid);
    return sent;
}

bool SipCore::send_subscribe(const std::string &to_uri,
                             const std::string &event_type,
                             int expires) {
    return do_send_subscribe(to_uri, event_type, expires);
}

bool SipCore::do_send_subscribe(const std::string &to_uri,
                                const std::string &event_type,
                                int expires) {
    if (!is_connected() || to_uri.empty() || event_type.empty() || expires < 0) {
        return false;
    }

    std::string from_uri;
    std::string local_ip;

    {
        std::lock_guard<std::mutex> lock(_profile_mutex);
        from_uri = _from_uri;
        local_ip = _local_ip;
    }

    osip_message_t *subscribe = nullptr;
    if (osip_message_init(&subscribe) != 0 || !subscribe) {
        return false;
    }

    osip_message_set_method(subscribe, osip_strdup("SUBSCRIBE"));

    osip_uri_t *request_uri = make_uri(to_uri);
    if (!request_uri) {
        osip_message_free(subscribe);
        return false;
    }
    osip_message_set_uri(subscribe, request_uri);

    osip_message_set_from(subscribe, from_uri.c_str());
    osip_message_set_to(subscribe, to_uri.c_str());

    int tid = _tx_mgr.new_outgoing(TxMethod::SUBSCRIBE);

    Transaction transaction;
    if (!_tx_mgr.find(tid, transaction)) {
        osip_message_free(subscribe);
        _tx_mgr.terminate(tid);
        return false;
    }

    osip_message_set_call_id(subscribe, transaction.call_id.c_str());
    osip_message_set_cseq(subscribe, (std::to_string(transaction.cseq) + " SUBSCRIBE").c_str());

    char *via_string = make_via_str(transaction.branch, local_ip, "TCP");
    if (!via_string) {
        osip_message_free(subscribe);
        _tx_mgr.terminate(tid);
        return false;
    }
    osip_message_set_via(subscribe, via_string);
    osip_free(via_string)

    osip_message_set_contact(subscribe, ("<" + from_uri + ">").c_str());
    osip_message_set_header(subscribe, "Event", event_type.c_str());
    osip_message_set_expires(subscribe, std::to_string(expires).c_str());

    const bool sent = _tx_mgr.send_request(subscribe, tid);
    osip_message_free(subscribe);
    if (!sent) {
        _tx_mgr.terminate(tid);
    }
    schedule_transaction_timeout(tid, SUBSCRIBE_TIMEOUT_MS);
    return true;
}

bool SipCore::send_bye(const std::string &call_id) {
    return do_send_bye(call_id);
}

bool SipCore::do_send_bye(const std::string &call_id) {
    if (!is_connected() || call_id.empty()) {
        return false;
    }

    Transaction dialog;
    if (_tx_mgr.find_invite_by_call_id(call_id, dialog) <= 0) {
        Logger::tag(LOG_TAG).e_fmt("send_bye: 未找到 Call-ID=%s", call_id.c_str());
        return false;
    }

    std::string from_uri;
    std::string to_uri;
    std::string proxy_uri;
    std::string local_ip;

    {
        std::lock_guard<std::mutex> lock(_profile_mutex);
        from_uri = _from_uri;
        to_uri = _to_uri;
        proxy_uri = _proxy_uri;
        local_ip = _local_ip;
    }

    const int bye_tid = _tx_mgr.new_outgoing(TxMethod::BYE, dialog.call_id, dialog.cseq + 1);

    Transaction bye_transaction;
    if (!_tx_mgr.find(bye_tid, bye_transaction)) {
        return false;
    }

    osip_message_t *bye = nullptr;
    if (osip_message_init(&bye) != 0 || !bye) {
        _tx_mgr.terminate(bye_tid);
        return false;
    }

    osip_message_set_method(bye, osip_strdup("BYE"));

    osip_uri_t *request_uri = make_uri(dialog.remote_target.empty() ? proxy_uri
                                                                    : dialog.remote_target);
    if (!request_uri) {
        osip_message_free(bye);
        _tx_mgr.terminate(bye_tid);
        return false;
    }
    osip_message_set_uri(bye, request_uri);

    std::string bye_from = dialog.from.empty() ? from_uri : dialog.from;

    std::string bye_to = dialog.to.empty() ? to_uri : dialog.to;
    if (!dialog.to_tag.empty()) {
        bye_to = append_tag_if_missing(bye_to, dialog.to_tag);
    }
    osip_message_set_from(bye, bye_from.c_str());
    osip_message_set_to(bye, bye_to.c_str());

    osip_message_set_call_id(bye, bye_transaction.call_id.c_str());
    osip_message_set_cseq(bye, (std::to_string(bye_transaction.cseq) + " BYE").c_str());

    char *via_string = make_via_str(bye_transaction.branch, local_ip, "TCP");
    if (!via_string) {
        osip_message_free(bye);
        _tx_mgr.terminate(bye_tid);
        return false;
    }
    osip_message_set_via(bye, via_string);
    osip_free(via_string)

    const bool sent = _tx_mgr.send_request(bye, bye_tid);
    osip_message_free(bye);
    if (!sent) {
        _tx_mgr.terminate(bye_tid);
    }
    schedule_transaction_timeout(bye_tid, BYE_TIMEOUT_MS);
    return sent;
}

std::string SipCore::get_call_id(int tid) {
    Transaction transaction;
    if (!_tx_mgr.find(tid, transaction)) {
        return { };
    }
    return transaction.call_id;
}

void SipCore::schedule_transaction_timeout(int tid, int timeout_ms) {
    if (tid <= 0 || timeout_ms <= 0) {
        return;
    }

    cancel_transaction_timeout(tid);

    const EventScheduler::EventId event_id = _scheduler.schedule_once(timeout_ms, [this, tid]() {
        Transaction transaction;
        if (!_tx_mgr.find(tid, transaction)) {
            return;
        }

        _tx_mgr.terminate(tid);

        {
            std::lock_guard<std::mutex> lock(_timer_mutex);
            _transaction_timers.erase(tid);
        }

        SipEvent event;
        event.type = SipEventType::TRANSACTION_TIMEOUT;
        event.direction = SipEventDirection::RESPONSE;
        event.tid = transaction.tid;
        event.branch = transaction.branch;
        event.call_id = transaction.call_id;
        event.cseq = transaction.cseq;
        event.method = _tx_mgr.tx_method_name(transaction.method);

        dispatch_event(event);
    });

    if (event_id == 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(_timer_mutex);
    _transaction_timers[tid] = event_id;
}

void SipCore::cancel_transaction_timeout(int tid) {
    EventScheduler::EventId event_id = 0;

    {
        std::lock_guard<std::mutex> lock(_timer_mutex);
        auto iterator = _transaction_timers.find(tid);
        if (iterator == _transaction_timers.end()) {
            return;
        }
        event_id = iterator->second;
        _transaction_timers.erase(iterator);
    }

    _scheduler.cancel(event_id);
}

void SipCore::cancel_all_transaction_timeouts() {
    std::map<int, EventScheduler::EventId> timers;

    {
        std::lock_guard<std::mutex> lock(_timer_mutex);
        timers.swap(_transaction_timers);
    }

    for (const auto &item : timers) {
        _scheduler.cancel(item.second);
    }
}