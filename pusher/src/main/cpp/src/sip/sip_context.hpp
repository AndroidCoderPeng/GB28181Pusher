//
// Created by pengx on 2026/3/9.
//

#ifndef GB28181PUSHER_SRC_SIP_SIP_CONTEXT_HPP
#define GB28181PUSHER_SRC_SIP_SIP_CONTEXT_HPP

#include <eXosip2/eX_setup.h>

#include "src/common/global_definition.hpp"

class SipContext {
public:
    SipContext() = default;

    ~SipContext();

    /**
     * 写入参数（纯 C++ 参数入口，不感知 JNI）。
     */
    void apply_parameter(const SipParameter &parameter);

    bool initialize();

    void destroy();

    [[nodiscard]] eXosip_t *get_context_ptr() const { return _ex_context_ptr; }

    [[nodiscard]] bool is_valid() const { return _ex_context_ptr != nullptr; }

    // URI 推导：现算，始终与 _parameter 一致
    [[nodiscard]] std::string get_from_uri() const {
        return "sip:" + _parameter.deviceCode + "@" + _parameter.serverDomain;
    }

    [[nodiscard]] std::string get_to_uri() const {
        return "sip:" + _parameter.serverCode + "@" + _parameter.serverDomain;
    }

    [[nodiscard]] std::string get_proxy_uri() const {
        return "sip:" + _parameter.serverHost + ":" + std::to_string(_parameter.serverPort);
    }

    [[nodiscard]] const SipParameter &get_sip_parameter() const {
        return _parameter;
    }

    // 线程安全锁
    void lock() const;

    void unlock() const;

private:
    SipParameter _parameter;
    eXosip_t *_ex_context_ptr = nullptr;
};

#endif // GB28181PUSHER_SRC_SIP_SIP_CONTEXT_HPP
