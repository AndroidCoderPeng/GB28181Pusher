//
// Created by pengx on 2026/8/28.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_SIP_EVENT_HANDLER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_SIP_EVENT_HANDLER_HPP_

#include <functional>
#include <string>

#include <eXosip2/eXosip.h>

// 通用错误上报回调：供 MessageHandler / CallHandler 等事件域上报错误到上层
using ErrorCallback = std::function<void(int code, const std::string &message)>;

class ISipEventHandler {
public:
    virtual ~ISipEventHandler() = default;

    // 本 handler 负责的 eXosip 事件类型集合
    virtual std::vector<int> handled_event_types() const = 0;

    virtual void handle(eXosip_event_t *event) = 0;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_SIP_EVENT_HANDLER_HPP_
