//
// Created by pengx on 2026/8/28.
//

#ifndef GB28181PUSHER_SRC_SIP_HANDLERS_MESSAGE_HANDLER_HPP
#define GB28181PUSHER_SRC_SIP_HANDLERS_MESSAGE_HANDLER_HPP

#include <string>

#include "src/sip/handlers/sip_event_handler.hpp"
#include "src/common/global_definition.hpp"
#include "third_party/pugixml/pugixml.hpp"

class SipContext;

class MediaSessionManager;

// MESSAGE 事件域：处理平台下发的 MESSAGE 消息（Query/Notify/Control），
// 以及 MESSAGE 的应答与失败上报。
class MessageHandler : public SipEventHandler {
public:
    MessageHandler(SipContext *sip_context, MediaSessionManager *media_session_manager,
                   SipEventCallback callback);

    [[nodiscard]] std::vector<int> handled_event_types() const override;

    void handle(eXosip_event_t *event) override;

private:
    SipContext *_sip_context_ptr;
    MediaSessionManager *_media_session_manager_ptr;
    SipEventCallback _callback;

    // 消息处理
    void process_message_event(const eXosip_event_t *event);

    void process_query_message(const pugi::xml_document &xml);

    void process_notify_message(const pugi::xml_document &xml);

    void process_control_message(const pugi::xml_document &xml);
};

#endif // GB28181PUSHER_SRC_SIP_HANDLERS_MESSAGE_HANDLER_HPP
