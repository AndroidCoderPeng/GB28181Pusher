//
// Created by pengx on 2026/8/28.
//

#include "message_handler.hpp"

#include <arpa/inet.h>

#include "src/sip/utils/response_sender.hpp"
#include "src/sip/utils/sdp_parser.hpp"
#include "src/sip/utils/xml_builder.hpp"
#include "src/common/logger.hpp"
#include "src/sip/sip_context.hpp"
#include "src/sip/media_session_manager.hpp"

#define LOG_TAG "JNI-MessageHandler"

MessageHandler::MessageHandler(SipContext *sip_context,
                               MediaSessionManager *media_session_manager,
                               SipEventCallback callback)
        : _sip_context_ptr(sip_context),
          _media_session_manager_ptr(media_session_manager),
          _callback(std::move(callback)) {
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
            if (_callback) {
                _callback(event->response->status_code);
            }
            break;
        default:
            Logger::tag(LOG_TAG).w_fmt("MessageHandler 收到非 MESSAGE 事件: %d", event->type);
            break;
    }
}

void MessageHandler::process_message_event(const eXosip_event_t *event) {
    if (!event->request) {
        Logger::tag(LOG_TAG).w("请求消息为空，事件已忽略");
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
        Logger::tag(LOG_TAG).w("请求方法为空，事件已忽略");
        return;
    }

    if (strcmp(method, "MESSAGE") != 0) {
        Logger::tag(LOG_TAG).w_fmt(
                "非 MESSAGE 请求，跳过处理 (方法: %s)，此类请求应由其他事件类型处理", method);
        return;
    }

    /**
     * GB28181 规定：
     * Content-Type 必须为 "Application/MANSCDP+xml"
     */
    const auto content_type = osip_message_get_content_type(event->request);
    if (!content_type) {
        response_sender::send_message_error_response(_sip_context_ptr,
                                                     event->tid,
                                                     415,
                                                     "Unsupported Media Type");
        return;
    }

    const auto ret = osip_strcasecmp(content_type->type, "Application");
    const auto sub_ret = osip_strcasecmp(content_type->subtype, "MANSCDP+xml");
    if (ret != 0 || sub_ret != 0) {
        response_sender::send_message_error_response(_sip_context_ptr,
                                                     event->tid,
                                                     415,
                                                     "Unsupported Media Type");
        return;
    }

    // 获取消息体
    const osip_body_t *body = nullptr;
    if (osip_list_size(&event->request->bodies) > 0) {
        body = static_cast<osip_body_t *>(osip_list_get(&event->request->bodies, 0));
    }

    if (!body || !body->body || body->length == 0) {
        response_sender::send_message_error_response(_sip_context_ptr,
                                                     event->tid,
                                                     400,
                                                     "Empty Body");
        return;
    }

    const std::string body_content(body->body, body->length);
    Logger::tag(LOG_TAG).d_box().add("MESSAGE Body").add_block(body_content).print();

    // 解析XML
    pugi::xml_document xml;
    const pugi::xml_parse_result parse_result = xml.load_buffer(body->body,
                                                                body->length,
                                                                pugi::parse_default,
                                                                pugi::encoding_auto);
    if (!parse_result) {
        response_sender::send_message_error_response(_sip_context_ptr,
                                                     event->tid,
                                                     400,
                                                     "Invalid XML");
        return;
    }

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
    _sip_context_ptr->lock();
    const int build_result = eXosip_message_build_answer(_sip_context_ptr->get_context_ptr(),
                                                         event->tid,
                                                         200,
                                                         &ack);
    if (build_result != OSIP_SUCCESS || !ack) {
        _sip_context_ptr->unlock();
        Logger::tag(LOG_TAG).e_fmt("构建 200 OK 响应失败: %d", build_result);
        return;
    }

    const int send_result = eXosip_message_send_answer(_sip_context_ptr->get_context_ptr(),
                                                       event->tid,
                                                       200,
                                                       ack);
    _sip_context_ptr->unlock();
    if (send_result != OSIP_SUCCESS) {
        Logger::tag(LOG_TAG).w_fmt("发送 200 OK 响应失败: %d", send_result);
    }

    // 处理消息内容
    const pugi::xml_node root = xml.first_child();
    if (!root) {
        Logger::tag(LOG_TAG).w("XML 根节点不存在，消息已忽略");
        return;
    }

    const std::string root_name = root.name();
    if (root_name == "Query") {
        process_query_message(xml);
    } else if (root_name == "Notify") {
        process_notify_message(xml);
    } else if (root_name == "Control") {
        process_control_message(xml);
    } else {
        Logger::tag(LOG_TAG).w_fmt("未知的消息类型: %s", root_name.c_str());
    }
}

void MessageHandler::process_query_message(const pugi::xml_document &xml) {
    pugi::xml_node query_node = xml.child("Query");
    if (!query_node) {
        Logger::tag(LOG_TAG).w("XML 中未找到 Query 节点");
        return;
    }

    pugi::xml_node cmd_type_node = query_node.child("CmdType");
    pugi::xml_node sn_node = query_node.child("SN");
    pugi::xml_node device_id_node = query_node.child("DeviceID");
    if (!cmd_type_node || !sn_node) {
        Logger::tag(LOG_TAG).w("缺少必要字段 (CmdType 或 SN)");
        return;
    }

    std::string cmd_type = cmd_type_node.text().as_string();
    std::string sn = sn_node.text().as_string();
    std::string device_id = device_id_node ? device_id_node.text().as_string() : "";
    if (cmd_type.empty() || sn.empty()) {
        Logger::tag(LOG_TAG).w("CmdType 或 SN 为空");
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
                                                      parameter.deviceName);
        if (response_xml.empty()) {
            Logger::tag(LOG_TAG).e("构建 DeviceInfo 响应失败");
            return;
        }
    } else if (cmd_type == "DeviceStatus") {
        response_xml = xml_builder::build_device_status(sn, parameter.deviceCode);
        if (response_xml.empty()) {
            Logger::tag(LOG_TAG).e("构建 DeviceStatus 响应失败");
            return;
        }
    } else {
        // ConfigDownload / PresetQuery 等暂未实现的查询，统一走不支持分支
        Logger::tag(LOG_TAG).w_fmt("暂不支持的查询类型: %s (SN=%s)", cmd_type.c_str(), sn.c_str());
        return;
    }

    if (!response_xml.empty()) {
        if (response_sender::send_message(_sip_context_ptr, response_xml)) {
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
        Logger::tag(LOG_TAG).w("XML 中未找到 Notify 节点");
        return;
    }

    const pugi::xml_node cmd_type_node = notify_node.child("CmdType");
    const pugi::xml_node sn_node = notify_node.child("SN");
    if (!cmd_type_node || !sn_node) {
        Logger::tag(LOG_TAG).w("缺少必要字段 (CmdType 或 SN)");
        return;
    }

    const std::string cmd_type = cmd_type_node.text().as_string();
    const std::string sn = sn_node.text().as_string();
    if (cmd_type.empty() || sn.empty()) {
        Logger::tag(LOG_TAG).w("CmdType 或 SN 为空");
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
            Logger::tag(LOG_TAG).w("缺少 SourceID 或 TargetID");
            return;
        }

        const std::string source_id = source_id_node.text().as_string();
        const std::string target_id = target_id_node.text().as_string();
        if (source_id.empty() || target_id.empty()) {
            Logger::tag(LOG_TAG).w("SourceID 或 TargetID 为空");
            return;
        }

        Logger::tag(LOG_TAG).i("初始化音频接收器...");
        if (_media_session_manager_ptr) {
            _media_session_manager_ptr->init_audio_receiver(source_id, target_id);
        }
    } else {
        Logger::tag(LOG_TAG).w_fmt("不支持的通知类型: %s", cmd_type.c_str());
    }
}

void MessageHandler::process_control_message(const pugi::xml_document &xml) {
    const pugi::xml_node control_node = xml.child("Control");
    if (!control_node) {
        Logger::tag(LOG_TAG).w("XML 中未找到 Control 节点");
        return;
    }

    const pugi::xml_node cmd_type_node = control_node.child("CmdType");
    const pugi::xml_node sn_node = control_node.child("SN");
    if (!cmd_type_node || !sn_node) {
        Logger::tag(LOG_TAG).w("缺少必要字段 (CmdType 或 SN)");
        return;
    }

    const std::string cmd_type = cmd_type_node.text().as_string();
    const std::string sn = sn_node.text().as_string();
    if (cmd_type.empty() || sn.empty()) {
        Logger::tag(LOG_TAG).w("CmdType 或 SN 为空");
        return;
    }

    Logger::tag(LOG_TAG).d_box()
            .add("收到控制信令")
            .add_fmt("CmdType: %s", cmd_type.c_str())
            .add_fmt("SN: %s", sn.c_str())
            .print();

    if (cmd_type == "DeviceControl") {
        Logger::tag(LOG_TAG).i("处理设备控制信令");
    } else {
        Logger::tag(LOG_TAG).w_fmt("不支持的控制信令类型: %s", cmd_type.c_str());
    }
}
