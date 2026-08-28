//
// Created by Administrator on 2026/3/6.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_EVENT_DISPATCHER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_EVENT_DISPATCHER_HPP_

#include <eXosip2/eXosip.h>

#include "src/sip/observer/event_observer.hpp"
#include "src/pugixml.hpp"

// 前向声明
class SipContext;

class RegisterManager;

class StreamManager;

class EventDispatcher {
public:
    /**
     * 构造函数
     * @param sip_context
     * @param register_mgr 注册状态机，REGISTER 响应直接转发给它处理
     * @param event_observer 通用错误上报回调（呼叫/消息流程）
     * @param stream_manager 媒体流处理（推流/接收），事件直接分发，不再绕道门面
     */
    explicit EventDispatcher(SipContext *sip_context, RegisterManager *register_mgr,
                             EventObserver *event_observer, StreamManager *stream_manager);

    /**
     * 分发SIP事件
     * @param event eXosip事件
     */
    void dispatch_event(eXosip_event_t *event);

private:
    SipContext *_sip_context_ptr;
    RegisterManager *_register_mgr_ptr;
    EventObserver *_event_observer_ptr;
    StreamManager *_stream_manager_ptr;

    // ============================================================
    // 事件处理方法
    // ============================================================
    void handle_registration_success(const eXosip_event_t *event);

    void handle_registration_failure(const eXosip_event_t *event);

    void handle_message_new(eXosip_event_t *event);

    void handle_message_answered(const eXosip_event_t *event);

    void handle_message_request_failure(const eXosip_event_t *event);

    void handle_call_invite(eXosip_event_t *event);

    void handle_call_answered(eXosip_event_t *event);

    void handle_call_ack(const eXosip_event_t *event);

    void handle_call_closed(const eXosip_event_t *event);

    void handle_call_released(const eXosip_event_t *event);

    void handle_call_no_answer(const eXosip_event_t *event);

    void handle_call_cancelled(const eXosip_event_t *event);

    void handle_call_request_failure(const eXosip_event_t *event);

    void handle_call_server_failure(const eXosip_event_t *event);

    void handle_call_global_failure(const eXosip_event_t *event);

    void handle_subscription_events(const eXosip_event_t *event);

    void handle_in_subscription_new() const;

    void handle_notification_events(const eXosip_event_t *event);

    void handle_unknown_event(const eXosip_event_t *event);

    // ============================================================
    // 消息处理相关
    // ============================================================
    void process_message_event(const eXosip_event_t *event);

    void process_query_message(const pugi::xml_document &xml);

    void process_notify_message(const pugi::xml_document &xml);

    // ============================================================
    // 给平台发送消息的相关函数
    // ============================================================
    void send_event_error_response(int tid, int code, const std::string &reason) const;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_EVENT_DISPATCHER_HPP_
