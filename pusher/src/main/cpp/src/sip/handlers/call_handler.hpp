//
// Created by pengx on 2026/8/28.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_CALL_HANDLER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_CALL_HANDLER_HPP_

#include "src/sip/handlers/sip_event_handler.hpp"
#include "src/common/global_definition.hpp"

class StreamManager;

// 呼叫事件域：处理平台的 INVITE（推流/语音广播）及呼叫生命周期事件。
class CallHandler : public SipEventHandler {
public:
    CallHandler(StreamManager *stream_manager, SipEventCallback callback);

    std::vector<int> handled_event_types() const override;

    void handle(eXosip_event_t *event) override;

private:
    StreamManager *_stream_manager_ptr;
    SipEventCallback _callback;

    void handle_call_invite(eXosip_event_t *event);

    void handle_call_answered(eXosip_event_t *event);

    void handle_call_ack(const eXosip_event_t *event);

    void handle_call_message_new(const eXosip_event_t *event);

    void handle_call_closed(const eXosip_event_t *event);

    void handle_call_released(const eXosip_event_t *event);

    void handle_call_no_answer(const eXosip_event_t *event);

    void handle_call_cancelled(const eXosip_event_t *event);

    void handle_call_request_failure(const eXosip_event_t *event);

    void handle_call_server_failure(const eXosip_event_t *event);

    void handle_call_global_failure(const eXosip_event_t *event);
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_CALL_HANDLER_HPP_
