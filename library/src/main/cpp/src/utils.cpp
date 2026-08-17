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