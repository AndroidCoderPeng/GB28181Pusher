//
// Created by Administrator on 2026/3/9.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_RESPONSE_SENDER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_RESPONSE_SENDER_HPP_

#include <functional>
#include <string>

#include "src/sip/sip_context.hpp"

using AudioInviteCallback = std::function<void(int code, const std::string &message)>;

namespace response_sender {
    /**
     * 主动向平台发送 MESSAGE 请求（事件域数据上报，如 Query/Notify 的应答体）。
     *
     * @param context SIP 上下文
     * @param body MESSAGE 消息体（XML 文本，Content-Type 固定为 Application/MANSCDP+xml）
     * @return true=发送成功, false=失败
     */
    bool send_message(SipContext *context, const std::string &body);

    /**
     * 向平台发送 MESSAGE 事务的错误响应（用于应答平台下发的 MESSAGE 请求）。
     *
     * @param context SIP 上下文
     * @param tid MESSAGE 事务ID
     * @param code SIP 状态码
     * @param reason 原因短语
     */
    void send_message_error_response(SipContext *context,
                                     int tid,
                                     int code,
                                     const std::string &reason);

    /**
     * 向平台发送心跳 MESSAGE 请求（携带设备状态上报）。
     *
     * @param context SIP 上下文
     * @param rid 注册ID（register id，<=0 表示未注册，会跳过发送）
     * @param sn 心跳序列号
     * @return true=发送成功, false=失败
     */
    bool send_heartbeat(SipContext *context, int rid, int sn);

    /**
     * 在音频下行场景中，设备需要主动向平台发送INVITE，请求平台推送音频流
     * - From = 设备自己（发起请求的一方），设备在平台SIP域内的注册地址（与注册时保持一致）
     * - To = 平台（接收请求的一方），平台在其SIP域内的地址
     * */
    int send_audio_invite(SipContext *context,
                          const std::string &sid,
                          const std::string &tid,
                          uint16_t port,
                          const AudioInviteCallback &callback);

    /**
     * 向平台发送呼叫相关的错误响应
     *
     * @param context
     * @param tid 事务ID
     * @param code 状态码
     * @param reason 原因短语
     * @return true=成功, false=失败
     */
    bool send_call_error_response(SipContext *context,
                                  int tid,
                                  int code,
                                  const std::string &reason);

    /**
     * 发送带 SDP 的 200 OK 呼叫应答
     *
     * @param context
     * @param tid 事务ID
     * @param sdp_answer SDP 应答体
     * @return true=成功, false=失败
     */
    bool send_call_ok_with_sdp(SipContext *context, int tid, const std::string &sdp_answer);

    /**
     * 发送 BYE 请求以结束会话（呼叫域，用于视频/音频对话挂断）。
     *
     * @param context SIP 上下文
     * @param dialog_id 对话ID
     * @return true=成功, false=失败
     */
    bool send_bye(SipContext *context, int dialog_id);

    /**
     * 发送 ACK 请求确认应答
     *
     * @param context
     * @param dialog_id 对话ID
     * @return true=成功, false=失败
     */
    bool send_ack(SipContext *context, int dialog_id);
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_RESPONSE_SENDER_HPP_
