//
// Created by Administrator on 2026/3/9.
//

#include "src/sip/utils/response_sender.hpp"
#include "src/sip/utils/sdp_parser.hpp"
#include "src/sip/utils/xml_builder.hpp"
#include "src/logger.hpp"

#define LOG_TAG "JNI-ResponseSender"

namespace response_sender {
    bool send_message(SipContext *context, const std::string &body) {
        if (body.empty()) {
            Logger::tag(LOG_TAG).w("消息体为空，MESSAGE 未发送");
            return false;
        }

        if (!context->is_valid()) {
            Logger::tag(LOG_TAG).e("eXosip 上下文为空");
            return false;
        }

        context->lock();

        osip_message_t *msg = nullptr;
        const int build_result = eXosip_message_build_request(context->get_context_ptr(),
                                                              &msg,
                                                              "MESSAGE",
                                                              context->get_to_uri().c_str(),
                                                              context->get_from_uri().c_str(),
                                                              context->get_proxy_uri().c_str());
        if (build_result != OSIP_SUCCESS || !msg) {
            context->unlock();
            Logger::tag(LOG_TAG).e_fmt("构建 MESSAGE 请求失败: %d", build_result);
            return false;
        }

        /**
         * GB28181 规定：
         * Content-Type 必须为 "Application/MANSCDP+xml"
         * 注意大小写：Application (首字母大写)
         */
        osip_message_set_content_type(msg, "Application/MANSCDP+xml");
        osip_message_set_body(msg, body.c_str(), body.length());
        const int result = eXosip_message_send_request(context->get_context_ptr(), msg);
        context->unlock();

        if (result != OSIP_SUCCESS) {
            Logger::tag(LOG_TAG).e_fmt("MESSAGE 发送失败: %d", result);
            return false;
        }

        Logger::tag(LOG_TAG).i("MESSAGE 已发送");
        return true;
    }

    void send_message_error_response(SipContext *context,
                                     const int tid,
                                     const int code,
                                     const std::string &reason) {
        if (!context->is_valid()) {
            Logger::tag(LOG_TAG).e("eXosip 上下文为空");
            return;
        }

        if (tid <= 0) {
            Logger::tag(LOG_TAG).w_fmt("无效的事务ID: %d", tid);
            return;
        }

        Logger::tag(LOG_TAG).d_fmt("发送事件错误响应: %d %s", code, reason.c_str());

        context->lock();

        // 构建错误响应
        osip_message_t *answer_response = nullptr;
        const int build_result = eXosip_message_build_answer(context->get_context_ptr(),
                                                             tid,
                                                             code,
                                                             &answer_response);
        if (build_result != OSIP_SUCCESS || !answer_response) {
            context->unlock();
            Logger::tag(LOG_TAG).e_fmt("构建事件错误响应失败: %d", build_result);
            return;
        }

        if (!reason.empty()) {
            if (answer_response->reason_phrase) {
                osip_free(answer_response->reason_phrase);
            }
            answer_response->reason_phrase = osip_strdup(reason.c_str());
        }

        // 发送响应
        eXosip_message_send_answer(context->get_context_ptr(), tid, code, answer_response);
        context->unlock();
        Logger::tag(LOG_TAG).d_fmt("事件错误响应已发送: %d %s", code, reason.c_str());
    }

    bool send_heartbeat(SipContext *context, const int rid, const int sn) {
        if (!context->is_valid()) {
            Logger::tag(LOG_TAG).e("eXosip 上下文为空，无法发送心跳");
            return false;
        }

        if (rid <= 0) {
            Logger::tag(LOG_TAG).w_fmt("未注册 (reg_id=%d)，跳过本次心跳", rid);
            return false;
        }

        context->lock();

        osip_message_t *msg = nullptr;
        const int build_result = eXosip_message_build_request(context->get_context_ptr(),
                                                              &msg,
                                                              "MESSAGE",
                                                              context->get_to_uri().c_str(),
                                                              context->get_from_uri().c_str(),
                                                              context->get_proxy_uri().c_str());
        if (build_result != OSIP_SUCCESS || !msg) {
            context->unlock();
            Logger::tag(LOG_TAG).e_fmt("构建心跳 MESSAGE 请求失败: %d", build_result);
            return false;
        }

        osip_message_set_content_type(msg, "Application/MANSCDP+xml");

        const std::string heartbeat_xml = xml_builder::build_heartbeat(std::to_string(sn),
                                                                       context->get_sip_parameter().deviceCode);
        osip_message_set_body(msg, heartbeat_xml.c_str(), heartbeat_xml.length());

        // 发送心跳
        const int result = eXosip_message_send_request(context->get_context_ptr(), msg);
        context->unlock();

        if (result != OSIP_SUCCESS) {
            Logger::tag(LOG_TAG).e_fmt("心跳发送失败: %d (register id: %d, sn: %d)",
                                       result,
                                       rid,
                                       sn);
            return false;
        }

        Logger::tag(LOG_TAG).d_box()
                .add("心跳已发送")
                .add_fmt("register id: %d", rid)
                .add_fmt("From: %s", context->get_from_uri().c_str())
                .add_fmt("To: %s", context->get_to_uri().c_str())
                .print();
        return true;
    }

    int send_audio_invite(SipContext *context,
                          const std::string &sid,
                          const std::string &tid,
                          const uint16_t port,
                          const SipEventCallback &callback) {
        if (!context->is_valid()) {
            Logger::tag(LOG_TAG).e("eXosip 上下文为空");
            return -1;
        }

        Logger::tag(LOG_TAG).d_box()
                .add("发送音频 INVITE")
                .add_fmt("From (设备): %s", tid.c_str())
                .add_fmt("To (平台):   %s", sid.c_str())
                .print();

        if (sid.empty() || tid.empty()) {
            Logger::tag(LOG_TAG).w("SourceID 或 TargetID 为空");
            return -1;
        }
        const std::string audio_sdp = sdp_parser::build_downstream_sdp(tid,
                                                                       context->get_sip_parameter().localHost,
                                                                       port,
                                                                       false);
        if (audio_sdp.empty()) {
            Logger::tag(LOG_TAG).e("构建音频 SDP 失败");
            return -1;
        }

        context->lock();

        // 构建INVITE请求
        osip_message_t *invite = nullptr;
        const int ret = eXosip_call_build_initial_invite(context->get_context_ptr(),
                                                         &invite,
                                                         context->get_to_uri().c_str(),
                                                         context->get_from_uri().c_str(),
                                                         context->get_proxy_uri().c_str(),
                                                         nullptr);
        if (ret < 0 || !invite) {
            Logger::tag(LOG_TAG).e_fmt("构建音频 INVITE 失败: %d", ret);
            context->unlock();
            return -1;
        }

        /**
         * Subject 格式：SourceID:发送方序列号,TargetID:接收方序列号
         *
         * 示例：34020000002000000001:1,34020000001320000001:1
         * - 34020000002000000001: 平台（音频发送方）
         * - 1: 发送方媒体流序列号
         * - 34020000001320000001: 设备（音频接收方）
         * - 1: 接收方媒体流序列号
         */
        const std::string subject = sid + ":1," + tid + ":1";
        osip_message_set_subject(invite, subject.c_str());
        osip_message_set_body(invite, audio_sdp.c_str(), audio_sdp.length());
        osip_message_set_content_type(invite, "application/sdp");

        // 发送INVITE
        const int call_id = eXosip_call_send_initial_invite(context->get_context_ptr(), invite);
        context->unlock();
        if (call_id < 0) {
            Logger::tag(LOG_TAG).e_fmt("发送音频 INVITE 失败: %d", call_id);
            if (callback) {
                callback(2202);
            }
            return -1;
        }

        Logger::tag(LOG_TAG).d_box()
                .add("音频 INVITE 已发送")
                .add_fmt("Call ID: %d", call_id)
                .add("等待平台 200 OK 响应...")
                .print();
        return call_id;
    }

    bool send_call_error_response(SipContext *context,
                                  const int tid,
                                  const int code,
                                  const std::string &reason) {
        if (!context->is_valid()) {
            Logger::tag(LOG_TAG).e("eXosip 上下文为空");
            return false;
        }

        if (tid <= 0) {
            Logger::tag(LOG_TAG).w_fmt("无效的事务ID: %d", tid);
            return false;
        }

        Logger::tag(LOG_TAG).w_fmt("发送呼叫错误响应: %d %s", code, reason.c_str());

        context->lock();

        // 构建响应
        osip_message_t *answer_response = nullptr;
        const int build_result = eXosip_call_build_answer(context->get_context_ptr(),
                                                          tid,
                                                          code,
                                                          &answer_response);
        if (build_result != OSIP_SUCCESS || !answer_response) {
            context->unlock();
            Logger::tag(LOG_TAG).e_fmt("构建呼叫错误响应失败: %d", build_result);
            return false;
        }

        // 设置自定义的原因短语
        if (!reason.empty()) {
            if (answer_response->reason_phrase) {
                osip_free(answer_response->reason_phrase)
            }
            answer_response->reason_phrase = osip_strdup(reason.c_str());
        }

        // 发送响应
        const int result = eXosip_call_send_answer(context->get_context_ptr(),
                                                   tid,
                                                   code,
                                                   answer_response);
        context->unlock();

        if (result != OSIP_SUCCESS) {
            Logger::tag(LOG_TAG).e_fmt("发送呼叫错误响应失败: %d", result);
            return false;
        }

        Logger::tag(LOG_TAG).d_fmt("呼叫错误响应已发送: %d %s", code, reason.c_str());
        return true;
    }

    bool send_call_ok_with_sdp(SipContext *context, const int tid, const std::string &sdp_answer) {
        if (!context->is_valid()) {
            Logger::tag(LOG_TAG).e("eXosip 上下文为空");
            return false;
        }

        if (tid <= 0) {
            Logger::tag(LOG_TAG).w_fmt("无效的事务ID: %d", tid);
            return false;
        }

        if (sdp_answer.empty()) {
            Logger::tag(LOG_TAG).w("SDP 应答体为空");
            return false;
        }

        context->lock();

        // 构建 200 OK 响应
        osip_message_t *answer = nullptr;
        eXosip_call_build_answer(context->get_context_ptr(), tid, 200, &answer);
        if (!answer) {
            Logger::tag(LOG_TAG).e("构建 200 OK 响应失败");
            context->unlock();
            return false;
        }
        osip_message_set_body(answer, sdp_answer.c_str(), sdp_answer.length());
        osip_message_set_content_type(answer, "application/sdp");

        const int ret = eXosip_call_send_answer(context->get_context_ptr(), tid, 200, answer);
        context->unlock();

        if (ret != OSIP_SUCCESS) {
            Logger::tag(LOG_TAG).e_fmt("发送 200 OK 失败: %d", ret);
            return false;
        }

        Logger::tag(LOG_TAG).i("200 OK 已发送");
        return true;
    }

    bool send_bye(SipContext *context, const int dialog_id) {
        if (!context->is_valid()) {
            Logger::tag(LOG_TAG).e("eXosip 上下文为空");
            return false;
        }

        if (dialog_id <= 0) {
            Logger::tag(LOG_TAG).w_fmt("无效的对话ID: %d", dialog_id);
            return false;
        }

        context->lock();

        osip_message_t *bye = nullptr;
        eXosip_call_build_request(context->get_context_ptr(), dialog_id, "BYE", &bye);
        if (!bye) {
            context->unlock();
            Logger::tag(LOG_TAG).e("构建 BYE 请求失败");
            return false;
        }

        const int ret = eXosip_call_send_request(context->get_context_ptr(), dialog_id, bye);
        context->unlock();

        if (ret != OSIP_SUCCESS) {
            Logger::tag(LOG_TAG).e_fmt("发送 BYE 失败: %d", ret);
            return false;
        }

        Logger::tag(LOG_TAG).i("BYE 请求已发送");
        return true;
    }

    bool send_ack(SipContext *context, const int dialog_id) {
        if (!context->is_valid()) {
            Logger::tag(LOG_TAG).e("eXosip 上下文为空");
            return false;
        }

        if (dialog_id <= 0) {
            Logger::tag(LOG_TAG).w_fmt("无效的对话ID: %d", dialog_id);
            return false;
        }

        context->lock();

        osip_message_t *ack = nullptr;
        eXosip_call_build_ack(context->get_context_ptr(), dialog_id, &ack);
        if (!ack) {
            Logger::tag(LOG_TAG).e("构建 ACK 请求失败");
            context->unlock();
            return false;
        }

        const int ret = eXosip_call_send_ack(context->get_context_ptr(), dialog_id, ack);
        context->unlock();

        if (ret != OSIP_SUCCESS) {
            Logger::tag(LOG_TAG).e_fmt("发送 ACK 失败: %d", ret);
            return false;
        }

        Logger::tag(LOG_TAG).i("ACK 已发送");
        return true;
    }
}