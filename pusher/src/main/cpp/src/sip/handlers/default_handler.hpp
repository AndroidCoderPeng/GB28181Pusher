//
// Created by pengx on 2026/8/28.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_DEFAULT_HANDLER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_DEFAULT_HANDLER_HPP_

#include "src/sip/handlers/sip_event_handler.hpp"

// 兜底事件域：订阅/通知/未知事件，当前仅记录日志。
class DefaultHandler : public ISipEventHandler {
public:
    DefaultHandler() = default;

    std::vector<int> handled_event_types() const override;

    void handle(eXosip_event_t *event) override;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_DEFAULT_HANDLER_HPP_
