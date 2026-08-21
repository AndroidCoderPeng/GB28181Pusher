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

    bool read_sip_parameter(JNIEnv *env, jobject obj);

    bool initialize();

    void destroy();

    eXosip_t *get_context_ptr() const { return _ex_context_ptr; }

    bool is_valid() const { return _ex_context_ptr != nullptr; }

    // URI 获取
    const std::string &get_from_uri() const { return _from_uri; }

    const std::string &get_to_uri() const { return _to_uri; }

    const std::string &get_proxy_uri() const { return _proxy_uri; }

    const SipParameter &get_sip_parameter() const { return _parameter; }

    // 线程安全锁
    void lock() const;

    void unlock() const;

private:
    SipParameter _parameter;
    eXosip_t *_ex_context_ptr = nullptr;

    std::string _from_uri;
    std::string _to_uri;
    std::string _proxy_uri;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_SIP_CONTEXT_HPP_
