//
// Created by Administrator on 2026/8/29.
//

#include "parameter_parser.hpp"

#include "src/common/logger.hpp"

#define LOG_TAG "JNI-ParameterParser"

namespace {
    struct LocalRefGuard {
        JNIEnv *env;
        jobject ref;

        LocalRefGuard(JNIEnv *e, jobject r) : env(e), ref(r) { }

        ~LocalRefGuard() {
            if (env != nullptr && ref != nullptr) {
                env->DeleteLocalRef(ref);
            }
        }
    };
}

namespace parameter_parser {
    bool parse(JNIEnv *env, jobject obj, SipParameter &out) {
        if (!obj) {
            Logger::tag(LOG_TAG).w("SipParameter is null");
            return false;
        }

        jclass cls = env->GetObjectClass(obj);
        if (!cls) {
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            Logger::tag(LOG_TAG).e("Failed to get object class");
            return false;
        }
        LocalRefGuard cls_guard(env, cls);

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

        for (int i = 0; i < fieldCount; i++) {
            fieldIds[i] = env->GetFieldID(cls, fieldInfos[i].name, fieldInfos[i].sig);
            if (!fieldIds[i]) {
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
                Logger::tag(LOG_TAG).e_fmt("Field ID not found: %s (sig=%s)",
                                           fieldInfos[i].name,
                                           fieldInfos[i].sig);
                return false;
            }
        }

        Logger::tag(LOG_TAG).i("开始解析 SipParameter 参数");
        auto box = Logger::tag(LOG_TAG).d_box().add("SipParameter 解析结果");

        auto read_string = [&](int index, std::string &dest) -> bool {
            auto jstr = (jstring) env->GetObjectField(obj, fieldIds[index]);
            if (!jstr) {
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
                Logger::tag(LOG_TAG).w_fmt("String field is null: %s", fieldInfos[index].name);
                return false;
            }
            const char *cstr = env->GetStringUTFChars(jstr, nullptr);
            if (!cstr) {
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                }
                env->DeleteLocalRef(jstr);
                Logger::tag(LOG_TAG).e_fmt("GetStringUTFChars failed: %s", fieldInfos[index].name);
                return false;
            }
            dest = cstr;
            env->ReleaseStringUTFChars(jstr, cstr);
            env->DeleteLocalRef(jstr);
            box.add_fmt("%s = %s", fieldInfos[index].name, dest.c_str());
            return true;
        };

        // 读取所有字符串字段
        if (!read_string(0, out.localHost)) {
            return false;
        }
        if (!read_string(1, out.serverHost)) {
            return false;
        }
        if (!read_string(3, out.serverCode)) {
            return false;
        }
        if (!read_string(4, out.serverDomain)) {
            return false;
        }
        if (!read_string(5, out.deviceCode)) {
            return false;
        }
        if (!read_string(6, out.serialNumber)) {
            return false;
        }
        if (!read_string(7, out.deviceName)) {
            return false;
        }
        if (!read_string(8, out.password)) {
            return false;
        }

        // 读取数值字段
        out.serverPort = env->GetIntField(obj, fieldIds[2]);
        box.add_fmt("serverPort = %d", out.serverPort);

        out.longitude = env->GetDoubleField(obj, fieldIds[9]);
        box.add_fmt("longitude = %f", out.longitude);

        out.latitude = env->GetDoubleField(obj, fieldIds[10]);
        box.add_fmt("latitude = %f", out.latitude);
        box.print();

        // 验证数值字段范围
        // 以下均为调用方传入的参数不合法，直接拒绝注册，不需要上报为模块错误
        if (out.serverPort <= 0 || out.serverPort > 65535) {
            Logger::tag(LOG_TAG).w_fmt("Invalid serverPort: %d (must be 1-65535)", out.serverPort);
            return false;
        }

        if (out.longitude < -180.0 || out.longitude > 180.0) {
            Logger::tag(LOG_TAG).w_fmt("Invalid longitude: %f (must be -180~180)", out.longitude);
            return false;
        }

        if (out.latitude < -90.0 || out.latitude > 90.0) {
            Logger::tag(LOG_TAG).w_fmt("Invalid latitude: %f (must be -90~90)", out.latitude);
            return false;
        }

        // 验证字符串非空
        if (out.localHost.empty()) {
            Logger::tag(LOG_TAG).w("localHost is empty string");
            return false;
        }
        if (out.serverHost.empty()) {
            Logger::tag(LOG_TAG).w("serverHost is empty string");
            return false;
        }
        if (out.serverCode.empty()) {
            Logger::tag(LOG_TAG).w("serverCode is empty string");
            return false;
        }
        if (out.serverDomain.empty()) {
            Logger::tag(LOG_TAG).w("serverDomain is empty string");
            return false;
        }
        if (out.deviceCode.empty()) {
            Logger::tag(LOG_TAG).w("deviceCode is empty string");
            return false;
        }
        if (out.serialNumber.empty()) {
            Logger::tag(LOG_TAG).w("serialNumber is empty string");
            return false;
        }
        if (out.deviceName.empty()) {
            Logger::tag(LOG_TAG).w("deviceName is empty string");
            return false;
        }
        if (out.password.empty()) {
            Logger::tag(LOG_TAG).w("password is empty string");
            return false;
        }

        Logger::tag(LOG_TAG).i("SipParameter read successfully");
        return true;
    }
}