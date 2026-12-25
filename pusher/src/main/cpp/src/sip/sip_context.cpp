//
// Created by pengx on 2026/3/9.
//

#include "sip_context.hpp"

#include <netinet/in.h>

#include "src/common/logger.hpp"

#define LOG_TAG "JNI-SipContext"

SipContext::~SipContext() {
    destroy();
}

void SipContext::apply_parameter(const SipParameter &parameter) {
    _parameter = parameter;
    Logger::tag(LOG_TAG).i("SipParameter applied successfully");
}

bool SipContext::initialize() {
    _ex_context_ptr = eXosip_malloc();
    if (!_ex_context_ptr) {
        Logger::tag(LOG_TAG).e("eXosip_malloc 失败");
        return false;
    }

    int ret = eXosip_init(_ex_context_ptr);
    if (ret != OSIP_SUCCESS) {
        Logger::tag(LOG_TAG).e_fmt("eXosip_init 失败: %d", ret);
        osip_free(_ex_context_ptr)
        _ex_context_ptr = nullptr;
        return false;
    }

    /**
     * 监听本地端口，用于接收Sip信令，与流传输方式并无关联
     * */
    ret = eXosip_listen_addr(_ex_context_ptr,
                             IPPROTO_TCP,
                             _parameter.localHost.c_str(),
                             LOCAL_PORT,
                             AF_INET,
                             0);
    if (ret != OSIP_SUCCESS) {
        Logger::tag(LOG_TAG).e_fmt("eXosip_listen_addr 失败: %d (端口可能被占用)", ret);
        eXosip_quit(_ex_context_ptr);
        osip_free(_ex_context_ptr)
        _ex_context_ptr = nullptr;
        return false;
    }

    // 发送初始外请求时剥离 Route 头
    int remove_preroute_set = 1;
    ret = eXosip_set_option(_ex_context_ptr, EXOSIP_OPT_REMOVE_PREROUTESET, &remove_preroute_set);
    if (ret != OSIP_SUCCESS) {
        Logger::tag(LOG_TAG).w_fmt("设置 EXOSIP_OPT_REMOVE_PREROUTESET 失败: %d", ret);
    }

    Logger::tag(LOG_TAG).i("SipContext 初始化成功");
    return true;
}

void SipContext::destroy() {
    if (_ex_context_ptr) {
        eXosip_quit(_ex_context_ptr);
        osip_free(_ex_context_ptr)
        _ex_context_ptr = nullptr;
        Logger::tag(LOG_TAG).i("SipContext 已销毁");
    }
}

void SipContext::lock() const {
    if (_ex_context_ptr) {
        eXosip_lock(_ex_context_ptr);
    }
}

void SipContext::unlock() const {
    if (_ex_context_ptr) {
        eXosip_unlock(_ex_context_ptr);
    }
}