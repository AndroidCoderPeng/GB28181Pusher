//
// Created by pengx on 2026/8/28.
//

#include "message_handler.hpp"

#include <arpa/inet.h>

#include "src/sip/utils/sdp_parser.hpp"
#include "src/sip/utils/state_code.hpp"
#include "src/sip/utils/xml_builder.hpp"
#include "src/sip/response_sender.hpp"
#include "src/sip/sip_context.hpp"
#include "src/sip/stream_manager.hpp"
#include "src/logger.hpp"

#define LOG_TAG "JNI-MessageHandler"

MessageHandler::MessageHandler(SipContext *sip_context,
                               StreamManager *stream_manager,
                               ErrorCallback error_callback)
        : _sip_context_ptr(sip_context), _stream_manager_ptr(stream_manager),
          _error_callback(std::move(error_callback)) {
    Logger::tag(LOG_TAG).i("MessageHandler created");
}

std::vector<int> MessageHandler::handled_event_types() const {
    return {EXOSIP_MESSAGE_NEW, EXOSIP_MESSAGE_ANSWERED, EXOSIP_MESSAGE_REQUESTFAILURE};
}

void MessageHandler::handle(eXosip_event_t *event) {
    switch (event->type) {
        case EXOSIP_MESSAGE_NEW:
            process_message_event(event);
            break;
        case EXOSIP_MESSAGE_ANSWERED:
            if (!event->response) {
                Logger::tag(LOG_TAG).e_fmt("响应事件但 response 为空，type=%d", event->type);
                return;
            }
            Logger::tag(LOG_TAG).d_fmt("消息已被确认，响应码: %d", event->response->status_code);
            break;
        case EXOSIP_MESSAGE_REQUESTFAILURE:
            if (!event->response) {
                Logger::tag(LOG_TAG).e_fmt("响应事件但 response 为空，type=%d", event->type);
                return;
            }
            if (_error_callback) {
                _error_callback(event->response->status_code,
                                state_code::to_string(event->response->status_code));
            }
            break;
        default:
            Logger::tag(LOG_TAG).w_fmt("MessageHandler 收到非 MESSAGE 事件: %d", event->type);
            break;
    }
}

void MessageHandler::process_message_event(const eXosip_event_t *event) {
    if (!event->request) {
        Logger::tag(LOG_TAG).e("请求消息为空");
        return;
    }

    auto box = Logger::tag(LOG_TAG).d_box().add("收到平台消息");
    if (event->request->sip_method) {
        box.add_fmt("方法: %s", event->request->sip_method);
    }

    // 打印From头域（谁发送的）
    if (event->request->from && event->request->from->url) {
        char *from_str = nullptr;
        osip_from_to_str(event->request->from, &from_str);
        if (from_str) {
            box.add_fmt("来源: %s", from_str);
            osip_free(from_str)
        }
    }
    box.print();

    const char *method = event->request->sip_method;
    if (!method) {
        Logger::tag(LOG_TAG).e("请求方法为空");
        return;
    }

    if (strcmp(method, "MESSAGE") != 0) {
        Logger::tag(LOG_TAG).w_fmt(
                "非 MESSAGE 请求，跳过处理 (方法: %s)，此类请求应由其他事件类型处理",
                method);
        return;
    }

    /**
     * GB28181 规定：
     * Content-Type 必须为 "Application/MANSCDP+xml"
     */
    const auto content_type = osip_message_get_content_type(event->request);
    if (!content_type) {
        Logger::tag(LOG_TAG).w("Content-Type缺失");
        send_event_error_response(event->tid, 415, "Unsupported Media Type");
        return;
    }

    if (osip_strcasecmp(content_type->type, "Application") != 0 ||
            osip_strcasecmp(content_type->subtype, "MANSCDP+xml") != 0) {
        Logger::tag(LOG_TAG).w_fmt("不支持的 Content-Type: %s/%s",
                                   content_type->type ? content_type->type : "null",
                                   content_type->subtype ? content_type->subtype : "null");
        send_event_error_response(event->tid, 415, "Unsupported Media Type");
        return;
    }

    // 获取消息体
    const osip_body_t *body = nullptr;
    if (osip_list_size(&event->request->bodies) > 0) {
        body = static_cast<osip_body_t *>(osip_list_get(&event->request->bodies, 0));
    }

    if (!body || !body->body || body->length == 0) {
        Logger::tag(LOG_TAG).w("消息体为空");
        send_event_error_response(event->tid, 400, "Empty Body");
        return;
    }

    const std::string body_content(body->body, body->length);
    Logger::tag(LOG_TAG).i("MESSAGE Body");
    Logger::tag(LOG_TAG).d_box().add_block(body_content).print();

    // 解析XML
    pugi::xml_document xml;
    const pugi::xml_parse_result parse_result = xml.load_buffer(body->body,
                                                                body->length,
                                                                pugi::parse_default,
                                                                pugi::encoding_auto);
    if (!parse_result) {
        Logger::tag(LOG_TAG).e_fmt("XML 解析失败: %s (offset: %td)", parse_result.description(),
                                   parse_result.offset);
        send_event_error_response(event->tid, 400, "Invalid XML");
        return;
    }
    Logger::tag(LOG_TAG).i("XML 解析成功");

    /**
     * 重要：必须先回复 200 OK，告诉平台消息已收到
     * 然后再处理业务逻辑
     *
     * 原因：
     * 1. 避免平台重发（平台可能有超时重传机制）
     * 2. 业务处理可能耗时较长
     * 3. 符合 SIP 协议规范
     */
    osip_message_t *ack = nullptr;
    eXosip_message_build_answer(_sip_context_ptr->get_context_ptr(), event->tid, 200, &ack);
    if (ack) {
        eXosip_message_send_answer(_sip_context_ptr->get_context_ptr(), event->tid, 200, ack);
    }

    // 处理消息内容
    const pugi::xml_node root = xml.first_child();
    if (!root) {
        Logger::tag(LOG_TAG).e("XML 根节点不存在");
        return;
    }

    const std::string root_name = root.name();
    if (root_name == "Query") {
        Logger::tag(LOG_TAG).i("处理查询类消息");
        process_query_message(xml);
    } else if (root_name == "Notify") {
        Logger::tag(LOG_TAG).i("处理通知类消息");
        process_notify_message(xml);
    } else {
        Logger::tag(LOG_TAG).w_fmt("未知的消息类型: %s", root_name.c_str());
    }
    Logger::tag(LOG_TAG).i("平台消息处理完成");
}

void MessageHandler::process_query_message(const pugi::xml_document &xml) {
    pugi::xml_node query_node = xml.child("Query");
    if (!query_node) {
        Logger::tag(LOG_TAG).e("XML 中未找到 Query 节点");
        return;
    }

    pugi::xml_node cmd_type_node = query_node.child("CmdType");
    pugi::xml_node sn_node = query_node.child("SN");
    pugi::xml_node device_id_node = query_node.child("DeviceID");
    if (!cmd_type_node || !sn_node) {
        Logger::tag(LOG_TAG).e("缺少必要字段 (CmdType 或 SN)");
        return;
    }

    std::string cmd_type = cmd_type_node.text().as_string();
    std::string sn = sn_node.text().as_string();
    std::string device_id = device_id_node ? device_id_node.text().as_string() : "";
    if (cmd_type.empty() || sn.empty()) {
        Logger::tag(LOG_TAG).e("CmdType 或 SN 为空");
        return;
    }

    auto box = Logger::tag(LOG_TAG).d_box()
            .add("收到查询请求")
            .add_fmt("CmdType: %s", cmd_type.c_str())
            .add_fmt("SN: %s", sn.c_str());
    if (!device_id.empty()) {
        box.add_fmt("DeviceID: %s", device_id.c_str());
    }
    box.print();

    if (!_sip_context_ptr) {
        Logger::tag(LOG_TAG).e("SIP 上下文为空");
        return;
    }
    std::string response_xml;
    const auto parameter = _sip_context_ptr->get_sip_parameter();
    if (cmd_type == "Catalog") {
        response_xml = xml_builder::build_catalog(sn, parameter.deviceCode,
                                                  parameter.serverDomain,
                                                  parameter.longitude,
                                                  parameter.latitude);
        if (response_xml.empty()) {
            Logger::tag(LOG_TAG).e("构建 Catalog 响应失败");
            return;
        }
    } else if (cmd_type == "DeviceInfo") {
        response_xml = xml_builder::build_device_info(sn, parameter.deviceCode,
                                                      parameter.deviceName,
                                                      parameter.serialNumber);
        if (response_xml.empty()) {
            Logger::tag(LOG_TAG).e("构建 DeviceInfo 响应失败");
            return;
        }
    } else if (cmd_type == "ConfigDownload") {
        Logger::tag(LOG_TAG).i("ConfigDownload");
        return;
    } else if (cmd_type == "DeviceStatus") {
        Logger::tag(LOG_TAG).i("DeviceStatus");
        return;
    } else if (cmd_type == "DeviceControl") {
        Logger::tag(LOG_TAG).i("DeviceControl");
        return;
    } else {
        Logger::tag(LOG_TAG).w_fmt("不支持的查询类型: %s", cmd_type.c_str());
        return;
    }

    if (!response_xml.empty()) {
        if (ResponseSender::get()->send_event_response(_sip_context_ptr, response_xml)) {
            Logger::tag(LOG_TAG).d_box()
                    .add("查询响应已发送")
                    .add_fmt("CmdType: %s", cmd_type.c_str())
                    .add_fmt("SN: %s", sn.c_str())
                    .add_fmt("响应 XML 长度: %zu 字节", response_xml.length())
                    .print();
        } else {
            Logger::tag(LOG_TAG).e_fmt("发送查询响应失败 (CmdType=%s, SN=%s)",
                                       cmd_type.c_str(),
                                       sn.c_str());
        }
    }
}

void MessageHandler::process_notify_message(const pugi::xml_document &xml) {
    const pugi::xml_node notify_node = xml.child("Notify");
    if (!notify_node) {
        Logger::tag(LOG_TAG).e("XML 中未找到 Notify 节点");
        return;
    }

    const pugi::xml_node cmd_type_node = notify_node.child("CmdType");
    const pugi::xml_node sn_node = notify_node.child("SN");
    if (!cmd_type_node || !sn_node) {
        Logger::tag(LOG_TAG).e("缺少必要字段 (CmdType 或 SN)");
        return;
    }

    const std::string cmd_type = cmd_type_node.text().as_string();
    const std::string sn = sn_node.text().as_string();
    if (cmd_type.empty() || sn.empty()) {
        Logger::tag(LOG_TAG).e("CmdType 或 SN 为空");
        return;
    }

    Logger::tag(LOG_TAG).d_box()
            .add("收到通知消息")
            .add_fmt("CmdType: %s", cmd_type.c_str())
            .add_fmt("SN: %s", sn.c_str())
            .print();

    if (cmd_type == "Broadcast") {
        /**
         * 平台请求向设备推送语音流
         *
         * 流程：
         * 1. 平台发送 Broadcast 通知
         * 2. 设备向平台发送 INVITE（请求平台推流）
         * 3. 平台回复 200 OK（包含 SDP）
         * 4. 设备接收平台推送的音频流
         * 5. 设备播放音频
         */
        Logger::tag(LOG_TAG).i("处理语音广播通知");

        const pugi::xml_node source_id_node = notify_node.child("SourceID");
        const pugi::xml_node target_id_node = notify_node.child("TargetID");
        if (!source_id_node || !target_id_node) {
            Logger::tag(LOG_TAG).e("缺少 SourceID 或 TargetID");
            return;
        }

        const std::string source_id = source_id_node.text().as_string();
        const std::string target_id = target_id_node.text().as_string();
        if (source_id.empty() || target_id.empty()) {
            Logger::tag(LOG_TAG).e("SourceID 或 TargetID 为空");
            return;
        }

        Logger::tag(LOG_TAG).i("初始化音频接收器...");
        if (_stream_manager_ptr) {
            _stream_manager_ptr->init_audio_receiver(source_id, target_id);
        }
    } else {
        Logger::tag(LOG_TAG).w_fmt("不支持的通知类型: %s", cmd_type.c_str());
    }
}

void MessageHandler::send_event_error_response(const int tid, const int code,
                                               const std::string &reason) const {
    ResponseSender::get()->send_event_error_response(_sip_context_ptr, tid, code, reason);
}
