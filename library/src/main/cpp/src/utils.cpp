//
// Created by Administrator on 2025/12/18.
//

#include "utils.hpp"

#include "logger.hpp"

#define LOG_TAG "JNI-Utils"

Utils::Utils() = default;

uint32_t Utils::calculate_crc32(const std::vector<uint8_t> &data, size_t start, // NOLINT
                               size_t length) {
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = start; i < start + length; ++i) {
        crc ^= data[i];
        for (int j = 0; j < 8; ++j) {
            if (crc & 1) {
                crc = (crc >> 1) ^ 0xEDB88320;
            } else {
                crc >>= 1;
            }
        }
    }
    return crc ^ 0xFFFFFFFF;
}

/**
 * SSRC = 设备类型代码(2位) + 厂商代码(2位) + 设备序列号(6位)
 * */
std::string Utils::random_ssrc() {
    return "0108" + std::to_string(_dis(_gen));
}

bool Utils::read_sip_parameter(JNIEnv *env, jobject obj, SipParameter &out) {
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
    if (!read_string(0, out.localHost))
        return false;
    if (!read_string(1, out.serverHost))
        return false;
    if (!read_string(3, out.serverCode))
        return false;
    if (!read_string(4, out.serverDomain))
        return false;
    if (!read_string(5, out.deviceCode))
        return false;
    if (!read_string(6, out.serialNumber))
        return false;
    if (!read_string(7, out.deviceName))
        return false;
    if (!read_string(8, out.password))
        return false;

    // 读取数值字段
    out.serverPort = env->GetIntField(obj, fieldIds[2]);
    box.add_fmt("serverPort = %d", out.serverPort);

    out.longitude = env->GetDoubleField(obj, fieldIds[9]);
    box.add_fmt("longitude = %f", out.longitude);

    out.latitude = env->GetDoubleField(obj, fieldIds[10]);
    box.add_fmt("latitude = %f", out.latitude);
    box.print();

    // 验证数值字段范围
    if (out.serverPort <= 0 || out.serverPort > 65535) {
        Logger::tag(LOG_TAG).e_fmt("Invalid serverPort: %d (must be 1-65535)", out.serverPort);
        return false;
    }

    if (out.longitude < -180.0 || out.longitude > 180.0) {
        Logger::tag(LOG_TAG).e_fmt("Invalid longitude: %f (must be -180~180)", out.longitude);
        return false;
    }

    if (out.latitude < -90.0 || out.latitude > 90.0) {
        Logger::tag(LOG_TAG).e_fmt("Invalid latitude: %f (must be -90~90)", out.latitude);
        return false;
    }

    // 验证字符串非空
    if (out.localHost.empty()) {
        Logger::tag(LOG_TAG).e("localHost is empty string");
        return false;
    }
    if (out.serverHost.empty()) {
        Logger::tag(LOG_TAG).e("serverHost is empty string");
        return false;
    }
    if (out.serverCode.empty()) {
        Logger::tag(LOG_TAG).e("serverCode is empty string");
        return false;
    }
    if (out.serverDomain.empty()) {
        Logger::tag(LOG_TAG).e("serverDomain is empty string");
        return false;
    }
    if (out.deviceCode.empty()) {
        Logger::tag(LOG_TAG).e("deviceCode is empty string");
        return false;
    }
    if (out.serialNumber.empty()) {
        Logger::tag(LOG_TAG).e("serialNumber is empty string");
        return false;
    }
    if (out.deviceName.empty()) {
        Logger::tag(LOG_TAG).e("deviceName is empty string");
        return false;
    }
    if (out.password.empty()) {
        Logger::tag(LOG_TAG).e("password is empty string");
        return false;
    }

    Logger::tag(LOG_TAG).i("SipParameter read successfully");
    return true;
}

std::string Utils::bytes_to_hex(const std::vector<uint8_t> &data, size_t length) { // NOLINT
    if (data.empty() || length == 0) {
        return "";
    }
    std::string str;
    size_t len = std::min(length, data.size());
    str.reserve(len * 3);
    for (size_t i = 0; i < len; i++) {
        char hex_byte[4];
        snprintf(hex_byte, sizeof(hex_byte), "%02X", data[i]);
        str += hex_byte;
        if (i < len - 1)
            str += " ";  // 只在中间加空格，末尾不加
    }
    return str;
}