//
// Created by pengx on 2026/3/9.
//

#include "sip_context.hpp"

#include <netinet/in.h>
#include "src/logger.hpp"

#define LOG_TAG "JNI-SipContext"

SipContext::SipContext() = default;

SipContext::~SipContext() {
    destroy();
}

bool SipContext::read_sip_parameter(JNIEnv *env, jobject obj) {
    if (!obj) {
        Logger::tag(LOG_TAG).e("SipParameter is null");
        return false;
    }

    jclass cls = env->GetObjectClass(obj);
    if (!cls) {
        Logger::tag(LOG_TAG).e("Failed to get object class");
        return false;
    }

    // 字段信息：名称、签名、是否必填
    struct FieldInfo {
        const char *name;
        const char *sig;
        bool required;
    };

    // 获取所有字段 ID
    FieldInfo fieldInfos[] = {
            {"localHost", "Ljava/lang/String;", true},
            {"serverHost", "Ljava/lang/String;", true},
            {"serverPort", "I", true},
            {"serverCode", "Ljava/lang/String;", true},
            {"serverDomain", "Ljava/lang/String;", true},
            {"deviceCode", "Ljava/lang/String;", true},
            {"serialNumber", "Ljava/lang/String;", true},
            {"deviceName", "Ljava/lang/String;", true},
            {"password", "Ljava/lang/String;", true},
            {"longitude", "D", true},
            {"latitude", "D", true}
    };

    const int fieldCount = 11;
    jfieldID fieldIds[fieldCount];

    // 获取所有字段 ID
    for (int i = 0; i < fieldCount; i++) {
        fieldIds[i] = env->GetFieldID(cls, fieldInfos[i].name, fieldInfos[i].sig);
        if (!fieldIds[i]) {
            Logger::tag(LOG_TAG).e_fmt("Field ID not found: %s (sig=%s)",
                                       fieldInfos[i].name,
                                       fieldInfos[i].sig);
            return false;
        }
    }

    Logger::tag(LOG_TAG).i("开始解析 SipParameter 参数");
    auto box = Logger::tag(LOG_TAG).d_box();

    // 读取字符串字段的 Lambda
    auto read_string = [&](int index, std::string &dest) -> bool {
        auto jstr = (jstring) env->GetObjectField(obj, fieldIds[index]);
        if (!jstr) {
            Logger::tag(LOG_TAG).e_fmt("String field is null: %s", fieldInfos[index].name);
            return false;
        }
        const char *cstr = env->GetStringUTFChars(jstr, nullptr);
        if (!cstr) {
            Logger::tag(LOG_TAG).e_fmt("GetStringUTFChars failed: %s", fieldInfos[index].name);
            return false;
        }
        dest = cstr;
        env->ReleaseStringUTFChars(jstr, cstr);
        box.add_fmt("%s = %s", fieldInfos[index].name, dest.c_str());
        return true;
    };

    // 读取所有字符串字段
    if (!read_string(0, _parameter.localHost))
        return false;
    if (!read_string(1, _parameter.serverHost))
        return false;
    if (!read_string(3, _parameter.serverCode))
        return false;
    if (!read_string(4, _parameter.serverDomain))
        return false;
    if (!read_string(5, _parameter.deviceCode))
        return false;
    if (!read_string(6, _parameter.serialNumber))
        return false;
    if (!read_string(7, _parameter.deviceName))
        return false;
    if (!read_string(8, _parameter.password))
        return false;

    // 读取数值字段
    _parameter.serverPort = env->GetIntField(obj, fieldIds[2]);
    box.add_fmt("serverPort = %d", _parameter.serverPort);

    _parameter.longitude = env->GetDoubleField(obj, fieldIds[9]);
    box.add_fmt("longitude = %f", _parameter.longitude);

    _parameter.latitude = env->GetDoubleField(obj, fieldIds[10]);
    box.add_fmt("latitude = %f", _parameter.latitude);
    box.print();

    // 验证数值字段范围
    if (_parameter.serverPort <= 0 || _parameter.serverPort > 65535) {
        Logger::tag(LOG_TAG).e_fmt("Invalid serverPort: %d (must be 1-65535)",
                                   _parameter.serverPort);
        return false;
    }

    if (_parameter.longitude < -180.0 || _parameter.longitude > 180.0) {
        Logger::tag(LOG_TAG).e_fmt("Invalid longitude: %f (must be -180~180)",
                                   _parameter.longitude);
        return false;
    }

    if (_parameter.latitude < -90.0 || _parameter.latitude > 90.0) {
        Logger::tag(LOG_TAG).e_fmt("Invalid latitude: %f (must be -90~90)", _parameter.latitude);
        return false;
    }

    // 验证字符串非空
    if (_parameter.localHost.empty()) {
        Logger::tag(LOG_TAG).e("localHost is empty string");
        return false;
    }
    if (_parameter.serverHost.empty()) {
        Logger::tag(LOG_TAG).e("serverHost is empty string");
        return false;
    }
    if (_parameter.serverCode.empty()) {
        Logger::tag(LOG_TAG).e("serverCode is empty string");
        return false;
    }
    if (_parameter.serverDomain.empty()) {
        Logger::tag(LOG_TAG).e("serverDomain is empty string");
        return false;
    }
    if (_parameter.deviceCode.empty()) {
        Logger::tag(LOG_TAG).e("deviceCode is empty string");
        return false;
    }
    if (_parameter.serialNumber.empty()) {
        Logger::tag(LOG_TAG).e("serialNumber is empty string");
        return false;
    }
    if (_parameter.deviceName.empty()) {
        Logger::tag(LOG_TAG).e("deviceName is empty string");
        return false;
    }
    if (_parameter.password.empty()) {
        Logger::tag(LOG_TAG).e("password is empty string");
        return false;
    }

    Logger::tag(LOG_TAG).i("SipParameter read successfully");
    return true;
}

bool SipContext::initialize() {
    _from_uri = "sip:" + _parameter.deviceCode + "@" + _parameter.serverDomain;
    _to_uri = "sip:" + _parameter.serverCode + "@" + _parameter.serverDomain;
    _proxy_uri = "sip:" + _parameter.serverHost + ":" + std::to_string(_parameter.serverPort);

    Logger::tag(LOG_TAG).d_box()
            .add("SipContext created")
            .add_fmt("From: %s", _from_uri.c_str())
            .add_fmt("To: %s", _to_uri.c_str())
            .add_fmt("Proxy: %s", _proxy_uri.c_str())
            .print();

    _ex_context_ptr = eXosip_malloc();
    if (!_ex_context_ptr) {
        Logger::tag(LOG_TAG).e("eXosip_malloc 失败");
        return false;
    }

    int ret = eXosip_init(_ex_context_ptr);
    if (ret != OSIP_SUCCESS) {
        Logger::tag(LOG_TAG).e("eXosip_init 失败");
        osip_free(_ex_context_ptr)
        _ex_context_ptr = nullptr;
        return false;
    }

    /**
     * 监听本地端口，用于接收Sip信令，与流传输方式并无关联
     * */
    ret = eXosip_listen_addr(_ex_context_ptr,
                             IPPROTO_TCP,
                             nullptr,
                             5060,
                             AF_INET,
                             0);
    if (ret != OSIP_SUCCESS) {
        eXosip_quit(_ex_context_ptr);
        osip_free(_ex_context_ptr)
        _ex_context_ptr = nullptr;
        return false;
    }

    // 设置用户代理。User-Agent 用于标识 SIP 客户端的身份信息，类似于 HTTP 协议中的 User-Agent。
    const std::string user_agent = "GB28181-Device/1.0 " + _parameter.deviceName;
    eXosip_set_user_agent(_ex_context_ptr, user_agent.c_str());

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