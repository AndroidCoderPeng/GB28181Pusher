//
// Created by Administrator on 2026/3/9.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_RESPONSE_SENDER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_RESPONSE_SENDER_HPP_

#include <functional>
#include <string>

#include "src/sip/sip_context.hpp"

class ResponseSender {
public:
    ResponseSender() = default;

    static ResponseSender *get() {
        static ResponseSender instance;
        return &instance;
    }

    ResponseSender(const ResponseSender &) = delete;

    ResponseSender &operator=(const ResponseSender &) = delete;

    using AudioInviteCallback = std::function<void(int code, const std::string &message)>;

    bool send_event_response(SipContext *context, const std::string &response) const;

    void send_event_error_response(SipContext *context,
                                   int tid,
                                   int code,
                                   const std::string &reason);

    bool send_heartbeat_response(SipContext *context, int rid, int sn);

    /**
     * 在音频下行场景中，设备需要主动向平台发送INVITE，请求平台推送音频流
     * - From = 设备自己（发起请求的一方），设备在平台SIP域内的注册地址（与注册时保持一致）
     * - To = 平台（接收请求的一方），平台在其SIP域内的地址
     * */
    int send_audio_invite(SipContext *context, const std::string &sid, const std::string &tid,
                          uint16_t port, const AudioInviteCallback &callback);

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
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_RESPONSE_SENDER_HPP_
