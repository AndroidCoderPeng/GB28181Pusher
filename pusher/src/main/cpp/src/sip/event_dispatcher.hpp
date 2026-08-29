//
// Created by Administrator on 2026/3/6.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_EVENT_DISPATCHER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_EVENT_DISPATCHER_HPP_

#include <memory>
#include <unordered_map>

#include <eXosip2/eXosip.h>

#include "src/sip/handlers/sip_event_handler.hpp"

// 前向声明
class SipContext;

class RegisterManager;

class StreamManager;

/**
 * SIP 事件分发器（命令模式 + 注册表）。
 *
 * 职责单一：仅按事件类型查表分发到对应的 IEventHandler。
 * handler 由外部组装好注入，本类不感知底层依赖（SipContext/StreamManager 等）。
 */
class EventDispatcher {
public:
    /**
    * @param handlers 已组装好的事件处理器列表
    */
    explicit EventDispatcher(const std::vector<std::shared_ptr<ISipEventHandler>> &handlers);

    ~EventDispatcher() = default;

    EventDispatcher(const EventDispatcher &) = delete;

    EventDispatcher &operator=(const EventDispatcher &) = delete;

    /**
     * 分发 SIP 事件
     * @param event eXosip 事件
     */
    void dispatch_event(eXosip_event_t *event);

private:
    // 事件类型 → 处理器（同一 handler 实例可注册到多个事件类型）
    std::unordered_map<int, std::shared_ptr<ISipEventHandler>> _handlers;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_EVENT_DISPATCHER_HPP_
