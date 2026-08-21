//
// Created by pengx on 2025/9/26.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_SDP_PARSER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_SDP_PARSER_HPP_

#include <cstdint>
#include <map>
#include <random>
#include <regex>
#include <string>
#include <vector>

#include "src/global_definition.hpp"

class SdpParser {
public:
    SdpParser() = default;

    static SdpParser *get() {
        static SdpParser instance;
        return &instance;
    }

    SdpParser(const SdpParser &) = delete;

    SdpParser &operator=(const SdpParser &) = delete;

    std::string random_ssrc();

    SdpStruct parse(const std::string &sdp);

    /**
     * 构建上行推流 SDP Answer
     * @param device_code 设备编码
     * @param ssrc 流标识
     */
    std::string build_upstream_sdp(const std::string &device_code,
                                   const std::string &local_ip,
                                   const std::string &ssrc);

    /**
     * 构建下行音频 SDP Answer
     * @param device_code 设备编码
     */
    std::string build_downstream_sdp(const std::string &device_code,
                                     const std::string &local_ip,
                                     uint16_t local_port,
                                     bool alaw);

private:
    std::random_device _rd;
    std::mt19937 _gen{_rd()};
    std::uniform_int_distribution<int> _dis{100000, 999999};

    SdpStruct _sdp_struct{ };
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_SDP_PARSER_HPP_
