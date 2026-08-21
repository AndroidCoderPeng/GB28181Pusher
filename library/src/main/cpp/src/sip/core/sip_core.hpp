//
// Created by pengx on 2026/08/18.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_SIP_CORE_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_SIP_CORE_HPP_

#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>

#include <osip2/osip.h>

#include "src/sip/core/authenticator.hpp"
#include "src/sip/core/event_scheduler.hpp"
#include "src/sip/core/transaction_manager.hpp"
#include "src/sip/core/transport.hpp"
#include "src/global_definition.hpp"

enum class SipEventType {
    REGISTER_RESPONSE,
    REGISTER_REQUEST,

    INVITE_REQUEST,
    INVITE_RESPONSE,

    ACK_REQUEST,
    BYE_REQUEST,

    MESSAGE_REQUEST,
    MESSAGE_RESPONSE,

    SUBSCRIBE_REQUEST,
    SUBSCRIBE_RESPONSE,
    NOTIFY_REQUEST,

    RESPONSE_CHALLENGE,

    TRANSPORT_CONNECTED,
    TRANSPORT_DISCONNECTED,

    TRANSACTION_TIMEOUT,

    UNKNOWN
};

enum class SipEventDirection {
    REQUEST,
    RESPONSE
};

struct SipEvent {
    SipEventType type = SipEventType::UNKNOWN;
    SipEventDirection direction = SipEventDirection::REQUEST;

    int tid = -1;
    int did = -1;

    std::string branch;
    std::string call_id;

    int cseq = 0;
    std::string method;

    int status_code = 0;
    std::string raw;

    void fill_from_transaction(const Transaction &transaction) {
        tid = transaction.tid;
        did = transaction.did;
        branch = transaction.branch;
        call_id = transaction.call_id;
        cseq = transaction.cseq;
    }
};

class SipCore {
public:
    using EventCallback = std::function<void(SipEvent &)>;

    SipCore();
    ~SipCore();

    SipCore(const SipCore &) = delete;
    SipCore &operator=(const SipCore &) = delete;

    /**
     * 设置账号密码。
     */
    void set_credentials(const std::string &username, const std::string &password);

    /**
     * 设置 SIP profile。
     */
    void set_profile(const std::string &from_uri,
                     const std::string &to_uri,
                     const std::string &proxy_uri,
                     const std::string &local_ip);

    /**
     * 设置事件回调。
     */
    void set_event_callback(EventCallback callback);

    /**
     * 连接平台并启动接收线程。
     */
    bool connect(const std::string &server_ip, int server_port);

    /**
     * 主动关闭连接并清理事务、定时器和认证状态。
     */
    void disconnect();

    bool is_connected();

    /**
     * 发送 REGISTER。
     *
     * @return 成功时返回 REGISTER 事务 tid，失败返回 -1。
     */
    int register_device();

    /**
     * 发送注销 REGISTER。
     *
     * @return 成功时返回 REGISTER 事务 tid，失败返回 -1。
     */
    int unregister();

    /**
     * 发送 MESSAGE。
     */
    bool send_message(const std::string &body, const std::string &content_type);

    /**
     * 回复入站请求。
     */
    bool send_response(int tid,
                       int code,
                       const std::string &reason,
                       const std::string &body = "",
                       const std::string &content_type = "");

    /**
     * 发送出向 INVITE。
     *
     * @return 成功时返回 INVITE tid，失败返回 -1。
     */
    int send_invite(const std::string &to_uri, const std::string &subject, const std::string &sdp);

    /**
     * 发送 ACK。
     */
    bool send_ack(int tid);

    /**
     * 发送 SUBSCRIBE。
     */
    bool send_subscribe(const std::string &to_uri, const std::string &event_type, int expires);

    /**
     * 按 Call-ID 发送 BYE。
     */
    bool send_bye(const std::string &call_id);

    /**
     * 获取事务的 Call-ID。
     */
    std::string get_call_id(int tid);

private:
    static constexpr int REGISTER_TIMEOUT_MS = 5000;
    static constexpr int MESSAGE_TIMEOUT_MS = 5000;
    static constexpr int INVITE_TIMEOUT_MS = 32000;
    static constexpr int BYE_TIMEOUT_MS = 5000;
    static constexpr int SUBSCRIBE_TIMEOUT_MS = 5000;

    osip_t *_osip_ptr = nullptr;

    Transport _transport;
    TransactionManager _tx_mgr{&_transport};
    EventScheduler _scheduler;
    Authenticator _authenticator;

    std::string _from_uri;
    std::string _to_uri;
    std::string _proxy_uri;
    std::string _local_ip;

    mutable std::mutex _profile_mutex;
    mutable std::mutex _event_mutex;
    mutable std::mutex _timer_mutex;

    EventCallback _event_cb;

    std::atomic<bool> _connected{false};
    std::atomic<int> _register_tid{-1};

    std::map<int, EventScheduler::EventId> _transaction_timers;

    std::string append_tag_if_missing(const std::string &uri, const std::string &tag);

    bool is_final_response(int status_code);

    osip_uri_t *make_uri(const std::string &uri);

    char *make_via_str(const std::string &branch,
                       const std::string &host,
                       const std::string &protocol);

    void on_raw_message(const std::string &raw);

    SipEvent build_event(osip_message_t *msg, const std::string &raw);

    void dispatch_event(SipEvent &event);

    void dispatch_transport_event(SipEventType type);

    int do_send_register(int expires = REGISTER_EXPIRED_TIME);

    bool do_send_response(int tid,
                          int code,
                          const std::string &reason,
                          const std::string &body,
                          const std::string &content_type);

    int do_send_invite(const std::string &to_uri,
                       const std::string &subject,
                       const std::string &sdp);

    bool do_send_ack(int tid);

    bool do_send_subscribe(const std::string &to_uri,
                           const std::string &event_type,
                           int expires);

    bool do_send_bye(const std::string &call_id);

    void schedule_transaction_timeout(int tid, int timeout_ms);

    void cancel_transaction_timeout(int tid);

    void cancel_all_transaction_timeouts();
};

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_SIP_CORE_HPP_
