//
// Created by Administrator on 2026/3/6.
//

#include "event_dispatcher.hpp"

#include "src/sip/handlers/call_handler.hpp"
#include "src/sip/handlers/default_handler.hpp"
#include "src/sip/handlers/message_handler.hpp"
#include "src/sip/handlers/registration_handler.hpp"
#include "src/common/logger.hpp"
#include "src/sip/register_manager.hpp"
#include "src/sip/sip_context.hpp"
#include "src/sip/media_session_manager.hpp"

#define LOG_TAG "JNI-EventDispatcher"

EventDispatcher::EventDispatcher(const std::vector<std::shared_ptr<SipEventHandler>> &handlers) {
    // 每个 handler 自述负责的事件类型，据此建立查表映射
    for (const auto &handler: handlers) {
        for (const int type: handler->handled_event_types()) {
            _handlers[type] = handler;
        }
    }
    Logger::tag(LOG_TAG).i("EventDispatcher created");
}

void EventDispatcher::dispatch_event(eXosip_event_t *event) {
    if (!event) {
        Logger::tag(LOG_TAG).w("event is null, dispatch skipped");
        return;
    }

    try {
        const auto it = _handlers.find(event->type);
        if (it != _handlers.end()) {
            it->second->handle(event);
        } else {
            Logger::tag(LOG_TAG).w_fmt("未处理事件类型: %d", event->type);
        }
    } catch (const std::exception &e) {
        Logger::tag(LOG_TAG).e_box()
                .add_fmt("事件处理异常: %s", e.what())
                .add_fmt("事件类型: %d", event->type)
                .print();
    } catch (...) {
        Logger::tag(LOG_TAG).e_fmt("事件处理未知异常，type=%d", event->type);
    }
}