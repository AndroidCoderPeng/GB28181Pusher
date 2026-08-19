//
// Created by pengx on 2026/08/18.
//
// sip_core.hpp
// 自研 SIP 核心栈（门面/载体）。
// 组合 Transport + TransactionManager + EventScheduler + Authenticator，
// 把"接收→解析→事务匹配→鉴权→重发→产出 SipEvent"在内部串起来。
// 对外只暴露高层接口；重连/媒体/Java 回调由上层负责。
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_SIP_CORE_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_SIP_CORE_HPP_

#include <atomic>
#include <functional>
#include <mutex>
#include <string>

#include "src/sip/core/authenticator.hpp"
#include "src/sip/core/event_scheduler.hpp"
#include "src/sip/core/transaction_manager.hpp"
#include "src/sip/core/transport.hpp"
#include "src/global_definition.hpp"

// ============ 内部事件契约 ============
// 纯数据类型，可安全值拷贝/跨线程传递，避免持有 osip_message_t* 导致悬空。
enum class SipEventType {
    REGISTER_RESPONSE,      // 收到 REGISTER 的响应（200/其他）
    REGISTER_REQUEST,       // 入站 REGISTER（极少见，但需正确归类）
    INVITE_REQUEST,         // 入站 INVITE（平台发起点播）
    INVITE_RESPONSE,        // 收到 INVITE 的响应（100/180/200）
    ACK_REQUEST,            // 入站 ACK
    BYE_REQUEST,            // 入站 BYE
    MESSAGE_REQUEST,        // 入站 MESSAGE（平台查询/订阅通知）
    MESSAGE_RESPONSE,       // 收到 MESSAGE 的响应
    SUBSCRIBE_REQUEST,      // 入站 SUBSCRIBE（平台订阅）
    SUBSCRIBE_RESPONSE,     // 收到 SUBSCRIBE 的响应
    NOTIFY_REQUEST,         //
    RESPONSE_CHALLENGE,     // 收到 401/407，需要认证
    TRANSPORT_CONNECTED,    // TCP 连接成功
    TRANSPORT_DISCONNECTED, // TCP 连接断开
    TRANSACTION_TIMEOUT,    // 事务超时（由 EventScheduler 产生，非来自网络）
    UNKNOWN
};

enum class SipEventDirection {
    REQUEST,
    RESPONSE
};

struct SipEvent {
    SipEventType type = SipEventType::UNKNOWN;
    SipEventDirection direction = SipEventDirection::REQUEST;

    // 事务上下文（值拷贝，来源于 TransactionManager::matchIncoming 命中）
    int tid = -1;
    std::string branch;
    std::string call_id;
    int cseq = 0;
    std::string method;

    // 报文摘要
    int status_code = 0;   // 响应用，请求为 0
    std::string raw;       // 原始 SIP 报文（首行/头/body）

    void fill_from_transaction(int tx_tid,
                               const std::string &tx_branch,
                               const std::string &tx_call_id,
                               int tx_cseq) {
        tid = tx_tid;
        branch = tx_branch;
        call_id = tx_call_id;
        cseq = tx_cseq;
    }
};

class SipCore {
public:
    using EventCallback = std::function<void(SipEvent &)>;

    SipCore();
    ~SipCore();

    bool connect(const std::string &server_ip, int server_port);

    void set_credentials(const std::string &username, const std::string &password);

    void set_profile(const std::string &from_uri,
                     const std::string &to_uri,
                     const std::string &proxy_uri,
                     const std::string &local_ip);

    bool register_device();

    bool send_message(const std::string &body, const std::string &content_type);

    bool send_response(int tid,
                       int code,
                       const std::string &reason,
                       const std::string &body = "",
                       const std::string &content_type = "");

    int send_invite(const std::string &to_uri, const std::string &subject, const std::string &sdp);

    std::string get_call_id(int tid);

    bool send_ack(int tid);

    bool send_subscribe(const std::string &to_uri, const std::string &event_type, int expires);

    bool send_bye(const std::string &call_id);

    bool unregister();

    void set_event_callback(EventCallback cb);

    void disconnect();

    bool is_connected() const;

private:
    Transport _transport;
    TransactionManager _tx_mgr{&_transport};
    EventScheduler _scheduler;
    Authenticator _authenticator;

    std::string _from_uri, _to_uri, _proxy_uri, _local_ip;

    EventCallback _event_cb;
    std::mutex _event_mutex;

    static constexpr int REGISTER_TIMEOUT_MS = 5000;

    std::atomic<bool> _connected{false};
    std::atomic<int> _register_tid{-1};

    osip_uri_t *make_uri(const std::string &uri_str);

    char *make_via_str(const std::string &branch,
                       const std::string &host,
                       const std::string &protocol);

    void on_raw_message(const std::string &raw);

    SipEvent build_event(osip_message_t *msg, const std::string &raw);

    bool do_send_register(int expires = REGISTER_EXPIRED_TIME);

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
};

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_SIP_CORE_HPP_
