//
// Created by pengx on 2025/9/26.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_SDP_PARSER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_SDP_PARSER_HPP_

#include <cstdint>
#include <map>
#include <regex>
#include <string>
#include <vector>

#include "src/common/global_definition.hpp"

namespace sdp_parser {
    /**
     * SSRC = 设备类型代码(2位) + 厂商代码(2位) + 设备序列号(6位)
     */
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
} // namespace sdp_parser

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_SDP_PARSER_HPP_
