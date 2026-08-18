//
// Created by pengx on 2026/08/18.
//
// event_loop.hpp
// 模块3：自研 SIP 事件循环。替代 SipManager::sip_event_loop() + eXosip_event_wait。
// 数据来源是 Transport 的接收回调（已切分好的完整 SIP 报文）。
// 本类只负责"解析 + 事务匹配 + 分派"，业务处理委托给 EventDispatcher。
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_EVENT_LOOP_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_EVENT_LOOP_HPP_

#include <atomic>
#include <functional>
#include <mutex>
#include <string>

#include "src/sip/core/transaction_manager.hpp"
#include "src/sip/event_dispatcher.hpp"
#include "transport.hpp"

// 解析后的报文分派方向
enum class SipDirection {
    REQUEST,     // 入站请求（INVITE/MESSAGE/BYE/ACK 等）
    RESPONSE,    // 入站响应（REGISTER/INVITE 的回复）
    PARSE_ERROR  // 解析失败
};

class EventLoop {
public:
    // dispatcher 负责具体业务处理；transport 用于绑定接收回调；
    // tx_mgr 用于事务匹配。三者都由 SipManager 创建并传入，EventLoop 不拥有它们。
    EventLoop(Transport *transport, TransactionManager *tx_mgr, EventDispatcher *dispatcher);

    // 启动：把 recv 回调绑到 Transport，并标记 running
    void start();

    // 停止：解绑回调 + 标记停止（Transport 自身 close 由上层负责）
    void stop();

    bool is_running() const;

    // 入站报文处理（Transport 回调里调用）。也可被单测直接调用。
    // 返回解析/分派结果，便于日志与单测断言。
    SipDirection on_raw_message(const std::string &raw);

private:
    // 解析 + 匹配 + 分派 的核心实现
    SipDirection dispatch_parsed(osip_message_t *msg, const std::string &raw);

    Transport *_transport_ptr = nullptr;
    TransactionManager *_tx_mgr_ptr = nullptr;
    EventDispatcher *_dispatcher_ptr = nullptr;

    std::atomic<bool> _running{false};

    // 保护 EventDispatcher 的调用（业务处理函数内部可能多线程触发推流等）
    std::mutex _dispatch_mutex;
};

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_EVENT_LOOP_HPP_
