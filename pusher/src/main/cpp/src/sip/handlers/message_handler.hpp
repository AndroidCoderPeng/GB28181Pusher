//
// Created by pengx on 2026/8/28.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_MESSAGE_HANDLER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_MESSAGE_HANDLER_HPP_

#include <string>

#include "src/sip/handlers/sip_event_handler.hpp"
#include "src/pugixml.hpp"

class SipContext;

class StreamManager;

// MESSAGE 事件域：处理平台下发的 MESSAGE 消息（Query/Notify），
// 以及 MESSAGE 的应答与失败上报。
class MessageHandler : public ISipEventHandler {
public:
    MessageHandler(SipContext *sip_context, StreamManager *stream_manager,
                   ErrorCallback error_callback);

    std::vector<int> handled_event_types() const override;

    void handle(eXosip_event_t *event) override;

private:
    SipContext *_sip_context_ptr;
    StreamManager *_stream_manager_ptr;
    ErrorCallback _error_callback;

    // 消息处理
    void process_message_event(const eXosip_event_t *event);

    void process_query_message(const pugi::xml_document &xml);

    void process_notify_message(const pugi::xml_document &xml);

    // 发送错误响应
    void send_event_error_response(int tid, int code, const std::string &reason) const;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_MESSAGE_HANDLER_HPP_
