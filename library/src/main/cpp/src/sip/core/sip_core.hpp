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

// ============ 内部事件契约（替代 eXosip_event_t）============
// 纯数据类型，可安全值拷贝/跨线程传递，避免持有 osip_message_t* 导致悬空。
enum class SipEventType {
    REGISTER_RESPONSE,   // 收到 REGISTER 的响应（200/其他）
    INVITE_REQUEST,      // 入站 INVITE（平台发起点播）
    INVITE_RESPONSE,     // 收到 INVITE 的响应（100/180/200）
    ACK_REQUEST,         // 入站 ACK
    BYE_REQUEST,         // 入站 BYE
    MESSAGE_REQUEST,     // 入站 MESSAGE（平台查询/订阅通知）
    MESSAGE_RESPONSE,    // 收到 MESSAGE 的响应
    RESPONSE_CHALLENGE,  // 收到 401/407，需要认证
    TRANSACTION_TIMEOUT, // 事务超时（由 EventScheduler 产生，非来自网络）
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
    using EventCallback = std::function<void(const SipEvent &)>;

    SipCore();
    ~SipCore();

    // 连接平台：打开 Transport 长连接，启动 EventScheduler，绑定接收回调。
    bool connect(const std::string &server_ip, int server_port);

    // 配置本地凭证（设备国标 ID 作为 username，password 为平台密码）
    void set_credentials(const std::string &username, const std::string &password);

    // 发起注册：内部 newOutgoing(REGISTER) + 构造报文 + sendRequest；
    // 收到 401 时自动 parse_challenge + build_authorization 重发。
    bool register_device();

    // 发送 MESSAGE（平台查询/订阅通知的应答等）
    bool send_message(const std::string &body, const std::string &content_type);

    // 上层订阅事件回调（注册成功/失败、点播请求、心跳响应等）
    void set_event_callback(EventCallback cb);

    // 断开：Transport close + EventScheduler stop（重连由上层重新 connect）
    void disconnect();

    bool is_connected() const;

private:
    // Transport 接收回调：解析 → 匹配事务 → 构造 SipEvent → 交给上层
    void on_raw_message(const std::string &raw);

    // 从 osip_message_t 构造并判定 SipEvent（含事务匹配、type 归类）
    SipEvent build_event(osip_message_t *msg, const std::string &raw);

    // 构造并发送一条 REGISTER（是否带 Authorization 由 Authenticator 状态决定）
    bool do_send_register();

    Transport _transport;
    TransactionManager _tx_mgr{&_transport};
    EventScheduler _scheduler;
    Authenticator _authenticator;

    EventCallback _event_cb;
    std::mutex _event_mutex;   // 保护 _event_cb 调用

    int REGISTER_TIMEOUT_MS = 5000;

    std::atomic<bool> _connected{false};
    std::atomic<int> _register_tid{-1};
};

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_SIP_CORE_HPP_
