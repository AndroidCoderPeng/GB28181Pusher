//
// Created by Administrator on 2025/12/18.
//

#ifndef GB28181PUSHER_UTILS_HPP
#define GB28181PUSHER_UTILS_HPP

#include <cstdint>
#include <jni.h>
#include <random>
#include <string>
#include <vector>

#include "src/global_definition.hpp"

class Utils {
public:
    explicit Utils();

    static Utils *get() {
        static Utils instance;
        return &instance;
    }

    Utils(const Utils &) = delete;

    Utils &operator=(const Utils &) = delete;

    uint32_t calculate_crc32(const std::vector<uint8_t> &data, size_t start, size_t length);

    std::string random_ssrc();

    bool read_sip_parameter(JNIEnv *env, jobject obj, SipParameter &out);

    std::string bytes_to_hex(const std::vector<uint8_t> &data, size_t length);

private:
    std::random_device _rd;
    std::mt19937 _gen{_rd()};
    std::uniform_int_distribution<int> _dis{100000, 999999};
};


#endif //GB28181PUSHER_UTILS_HPP
