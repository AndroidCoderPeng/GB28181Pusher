//
// Created by pengx on 2026/8/28.
//

#ifndef GB28181PUSHER_SRC_SIP_HANDLERS_CALL_HANDLER_HPP
#define GB28181PUSHER_SRC_SIP_HANDLERS_CALL_HANDLER_HPP

#include "src/sip/handlers/sip_event_handler.hpp"
#include "src/common/global_definition.hpp"

class MediaSessionManager;

// 呼叫事件域：处理平台的 INVITE（推流/语音广播）及呼叫生命周期事件。
class CallHandler : public SipEventHandler {
public:
    CallHandler(MediaSessionManager *media_session_manager, SipEventCallback callback);

    [[nodiscard]] std::vector<int> handled_event_types() const override;

    void handle(eXosip_event_t *event) override;

private:
    MediaSessionManager *_media_session_manager_ptr;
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

#endif // GB28181PUSHER_SRC_SIP_HANDLERS_CALL_HANDLER_HPP
