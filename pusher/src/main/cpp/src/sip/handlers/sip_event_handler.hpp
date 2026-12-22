//
// Created by pengx on 2026/8/28.
//

#ifndef GB28181PUSHER_SRC_SIP_HANDLERS_SIP_EVENT_HANDLER_HPP
#define GB28181PUSHER_SRC_SIP_HANDLERS_SIP_EVENT_HANDLER_HPP

#include <functional>
#include <string>

#include <eXosip2/eXosip.h>

class SipEventHandler {
public:
    virtual ~SipEventHandler() = default;

    // 本 handler 负责的 eXosip 事件类型集合
    [[nodiscard]] virtual std::vector<int> handled_event_types() const = 0;

    virtual void handle(eXosip_event_t *event) = 0;
};

#endif // GB28181PUSHER_SRC_SIP_HANDLERS_SIP_EVENT_HANDLER_HPP
