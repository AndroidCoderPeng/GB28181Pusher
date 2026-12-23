//
// Created by pengx on 2026/8/28.
//

#include "call_handler.hpp"

#include "src/common/logger.hpp"
#include "src/sip/media_session_manager.hpp"

#define LOG_TAG "JNI-CallHandler"

CallHandler::CallHandler(MediaSessionManager *media_session_manager, SipEventCallback callback)
        : _media_session_manager_ptr(media_session_manager), _callback(std::move(callback)) {
    Logger::tag(LOG_TAG).i("CallHandler created");
}

std::vector<int> CallHandler::handled_event_types() const {
    return {
            EXOSIP_CALL_INVITE, EXOSIP_CALL_ANSWERED, EXOSIP_CALL_ACK, EXOSIP_CALL_MESSAGE_NEW,
            EXOSIP_CALL_CLOSED, EXOSIP_CALL_RELEASED, EXOSIP_CALL_NOANSWER, EXOSIP_CALL_CANCELLED,
            EXOSIP_CALL_REQUESTFAILURE, EXOSIP_CALL_SERVERFAILURE, EXOSIP_CALL_GLOBALFAILURE,
    };
}

void CallHandler::handle(eXosip_event_t *event) {
    switch (event->type) {
        case EXOSIP_CALL_INVITE:
            handle_call_invite(event);
            break;
        case EXOSIP_CALL_ANSWERED:
            handle_call_answered(event);
            break;
        case EXOSIP_CALL_ACK:
            handle_call_ack(event);
            break;
        case EXOSIP_CALL_MESSAGE_NEW:
            handle_call_message_new(event);
            break;
        case EXOSIP_CALL_CLOSED:
            handle_call_closed(event);
            break;
        case EXOSIP_CALL_RELEASED:
            handle_call_released(event);
            break;
        case EXOSIP_CALL_NOANSWER:
            handle_call_no_answer(event);
            break;
        case EXOSIP_CALL_CANCELLED:
            handle_call_cancelled(event);
            break;
        case EXOSIP_CALL_REQUESTFAILURE:
            handle_call_request_failure(event);
            break;
        case EXOSIP_CALL_SERVERFAILURE:
            handle_call_server_failure(event);
            break;
        case EXOSIP_CALL_GLOBALFAILURE:
            handle_call_global_failure(event);
            break;
        default:
            Logger::tag(LOG_TAG).w_fmt("CallHandler 收到非呼叫事件: %d", event->type);
            break;
    }
}

void CallHandler::handle_call_invite(eXosip_event_t *event) {
    auto box = Logger::tag(LOG_TAG).d_box()
            .add("收到呼叫邀请（平台请求推流）")
            .add_fmt("Call ID: %d", event->cid)
            .add_fmt("Dialog ID: %d", event->did);
    if (event->request) {
        // 打印Subject头域（媒体流信息）
        osip_header_t *subject = nullptr;
        osip_message_get_subject(event->request, 0, &subject);
        if (subject && subject->hvalue) {
            box.add_fmt("Subject: %s", subject->hvalue);
        }
    }
    box.print();
    if (_media_session_manager_ptr) {
        _media_session_manager_ptr->handle_video_invite(event);
    }
}

void CallHandler::handle_call_answered(eXosip_event_t *event) {
    const auto response = event->response;
    if (!response) {
        Logger::tag(LOG_TAG).e("响应事件但 response 为空");
        return;
    }
    Logger::tag(LOG_TAG).d_box()
            .add_fmt("呼叫已接听，响应码: %d", response->status_code)
            .add_fmt("Call ID: %d, Dialog ID: %d", event->cid, event->did)
            .print();
    if (_media_session_manager_ptr) {
        _media_session_manager_ptr->handle_audio_answer(event);
    }
}

void CallHandler::handle_call_ack(const eXosip_event_t *event) {
    Logger::tag(LOG_TAG).d_box()
            .add("收到ACK确认")
            .add_fmt("Call ID: %d, Dialog ID: %d", event->cid, event->did)
            .add("媒体会话已建立，可以开始传输流")
            .print();
}

void CallHandler::handle_call_message_new(const eXosip_event_t *event) {
    const char *method = "unknown";
    if (event->request) {
        // osip_message_t 的请求方法名
        if (event->request->sip_method) {
            method = event->request->sip_method;
        } else if (event->request->cseq && event->request->cseq->method) {
            method = event->request->cseq->method;
        }
    }
    Logger::tag(LOG_TAG).d_box()
            .add("收到呼叫内新请求")
            .add_fmt("Method: %s", method)
            .add_fmt("Call ID: %d, Dialog ID: %d", event->cid, event->did)
            .print();
}

void CallHandler::handle_call_closed(const eXosip_event_t *event) {
    Logger::tag(LOG_TAG).d_box()
            .add("呼叫已结束（收到BYE）")
            .add_fmt("Call ID: %d, Dialog ID: %d", event->cid, event->did)
            .print();
    if (_media_session_manager_ptr) {
        _media_session_manager_ptr->call_closed(event->cid);
    }
}

void CallHandler::handle_call_released(const eXosip_event_t *event) {
    Logger::tag(LOG_TAG).d_box()
            .add("呼叫资源已释放")
            .add_fmt("Call ID: %d", event->cid)
            .print();
}

void CallHandler::handle_call_no_answer(const eXosip_event_t *event) {
    Logger::tag(LOG_TAG).w_box()
            .add("呼叫超时无应答")
            .add_fmt("Call ID: %d", event->cid)
            .print();
    if (_media_session_manager_ptr) {
        _media_session_manager_ptr->call_closed(event->cid);
    }
    if (_callback) {
        _callback(1012);
    }
}

void CallHandler::handle_call_cancelled(const eXosip_event_t *event) {
    Logger::tag(LOG_TAG).w_box()
            .add("呼叫被取消")
            .add_fmt("Call ID: %d", event->cid)
            .print();
    if (_media_session_manager_ptr) {
        _media_session_manager_ptr->call_closed(event->cid);
    }
    if (_callback) {
        _callback(1021);
    }
}

void CallHandler::handle_call_request_failure(const eXosip_event_t *event) {
    if (_media_session_manager_ptr) {
        _media_session_manager_ptr->call_closed(event->cid);
    }
    if (!event->response) {
        Logger::tag(LOG_TAG).e("响应事件但 response 为空");
        return;
    }
    const auto status_code = event->response->status_code;
    if (_callback) {
        _callback(status_code);
    }
    Logger::tag(LOG_TAG).w_box()
            .add_fmt("呼叫请求失败，响应码: %d", status_code)
            .add_fmt("Call ID: %d", event->cid)
            .print();
}

void CallHandler::handle_call_server_failure(const eXosip_event_t *event) {
    if (_media_session_manager_ptr) {
        _media_session_manager_ptr->call_closed(event->cid);
    }
    if (!event->response) {
        Logger::tag(LOG_TAG).e("响应事件但 response 为空");
        return;
    }
    Logger::tag(LOG_TAG).e_box()
            .add_fmt("服务器错误，响应码: %d", event->response->status_code)
            .add_fmt("Call ID: %d", event->cid)
            .print();
}

void CallHandler::handle_call_global_failure(const eXosip_event_t *event) {
    if (_media_session_manager_ptr) {
        _media_session_manager_ptr->call_closed(event->cid);
    }
    if (!event->response) {
        Logger::tag(LOG_TAG).e("响应事件但 response 为空");
        return;
    }
    Logger::tag(LOG_TAG).e_box()
            .add_fmt("全局失败，响应码: %d", event->response->status_code)
            .add_fmt("Call ID: %d", event->cid)
            .print();
}
