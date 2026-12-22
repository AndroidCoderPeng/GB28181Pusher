//
// Created by pengx on 2026/8/28.
//

#include "default_handler.hpp"

#include "src/common/logger.hpp"

#define LOG_TAG "JNI-DefaultHandler"

std::vector<int> DefaultHandler::handled_event_types() const {
    return {
            EXOSIP_SUBSCRIPTION_NOANSWER, EXOSIP_SUBSCRIPTION_ANSWERED,
            EXOSIP_SUBSCRIPTION_REDIRECTED, EXOSIP_SUBSCRIPTION_REQUESTFAILURE,
            EXOSIP_SUBSCRIPTION_SERVERFAILURE, EXOSIP_SUBSCRIPTION_GLOBALFAILURE,
            EXOSIP_SUBSCRIPTION_NOTIFY, EXOSIP_IN_SUBSCRIPTION_NEW,
            EXOSIP_NOTIFICATION_NOANSWER, EXOSIP_NOTIFICATION_ANSWERED,
            EXOSIP_NOTIFICATION_REQUESTFAILURE, EXOSIP_NOTIFICATION_SERVERFAILURE,
            EXOSIP_NOTIFICATION_GLOBALFAILURE,
    };
}

void DefaultHandler::handle(eXosip_event_t *event) {
    switch (event->type) {
        case EXOSIP_SUBSCRIPTION_NOANSWER:
        case EXOSIP_SUBSCRIPTION_ANSWERED:
        case EXOSIP_SUBSCRIPTION_REDIRECTED:
        case EXOSIP_SUBSCRIPTION_REQUESTFAILURE:
        case EXOSIP_SUBSCRIPTION_SERVERFAILURE:
        case EXOSIP_SUBSCRIPTION_GLOBALFAILURE:
        case EXOSIP_SUBSCRIPTION_NOTIFY:
            Logger::tag(LOG_TAG).d_fmt("订阅事件 (类型: %d)", event->type);
            break;
        case EXOSIP_IN_SUBSCRIPTION_NEW:
            Logger::tag(LOG_TAG).i("[事件] IN_SUBSCRIPTION_NEW - 收到订阅请求");
            break;
        case EXOSIP_NOTIFICATION_NOANSWER:
        case EXOSIP_NOTIFICATION_ANSWERED:
        case EXOSIP_NOTIFICATION_REQUESTFAILURE:
        case EXOSIP_NOTIFICATION_SERVERFAILURE:
        case EXOSIP_NOTIFICATION_GLOBALFAILURE:
            Logger::tag(LOG_TAG).d_fmt("通知事件 (类型: %d)", event->type);
            break;
        default: {
            const auto response = event->response;
            if (!response) {
                Logger::tag(LOG_TAG).e("响应事件但 response 为空");
                return;
            }
            Logger::tag(LOG_TAG).w_fmt("未知事件类型: %d，响应码: %d", event->type,
                                       response->status_code);
            break;
        }
    }
}
