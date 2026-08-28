//
// Created by pengx on 2026/3/9.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_SIP_CONTEXT_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_SIP_CONTEXT_HPP_

#include <jni.h>

#include <eXosip2/eX_setup.h>

#include "src/global_definition.hpp"

class SipContext {
public:
    SipContext() = default;

    ~SipContext();

    /**
     * 读取 Java 参数并写入 _parameter
     * @return 解析且校验通过返回 true
     */
    bool apply_parameter(JNIEnv *env, jobject obj);

    bool initialize();

    void destroy();

    eXosip_t *get_context_ptr() const { return _ex_context_ptr; }

    bool is_valid() const { return _ex_context_ptr != nullptr; }

    // URI 推导：现算，始终与 _parameter 一致
    std::string get_from_uri() const {
        return "sip:" + _parameter.deviceCode + "@" + _parameter.serverDomain;
    }

    std::string get_to_uri() const {
        return "sip:" + _parameter.serverCode + "@" + _parameter.serverDomain;
    }

    std::string get_proxy_uri() const {
        return "sip:" + _parameter.serverHost + ":" + std::to_string(_parameter.serverPort);
    }

    const SipParameter &get_sip_parameter() const {
        return _parameter;
    }

    // 线程安全锁
    void lock() const;

    void unlock() const;

private:
    SipParameter _parameter;
    eXosip_t *_ex_context_ptr = nullptr;

    // 把 Java 对象解析到 out，不依赖、不修改成员
    bool read_parameter_to(JNIEnv *env, jobject obj, SipParameter &out);
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_SIP_CONTEXT_HPP_
