//
// Created by pengx on 2026/3/9.
//

#ifndef GB28181PUSHER_SRC_SIP_SIP_CONTEXT_HPP
#define GB28181PUSHER_SRC_SIP_SIP_CONTEXT_HPP

#include <sstream>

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

    /**
     * 获取 eXosip2 上下文指针
     */
    [[nodiscard]] eXosip_t *get_context_ptr() const {
        return _ex_context_ptr;
    }

    /**
     * 判断 eXosip2 上下文是否有效
     */
    [[nodiscard]] bool is_valid() const {
        return _ex_context_ptr != nullptr;
    }

    /**
     * 获取 SIP To URI
     */
    [[nodiscard]] std::string get_from_uri() const {
        return "sip:" + _parameter.deviceCode + "@" + _parameter.serverDomain;
    }

    /**
     * 获取 SIP To URI
     */
    [[nodiscard]] std::string get_to_uri() const {
        return "sip:" + _parameter.serverCode + "@" + _parameter.serverDomain;
    }

    /**
     * 获取 SIP Proxy URI
     */
    [[nodiscard]] std::string get_proxy_uri() const {
        return "sip:" + _parameter.serverHost + ":" + std::to_string(_parameter.serverPort);
    }

    /**
     * 获取 SIP Contact URI
     * 固定为 TCP 传输方式，端口为 25060
     */
    [[nodiscard]] std::string get_contact_uri() const {
        std::ostringstream oss;
        oss << "<"
            << "sip:" << _parameter.deviceCode
            << "@" << _parameter.localHost
            << ":" << LOCAL_PORT
            << ";transport=TCP"
            << ">";
        return oss.str();
    }

    /**
     * 获取 SIP 参数
     */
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
