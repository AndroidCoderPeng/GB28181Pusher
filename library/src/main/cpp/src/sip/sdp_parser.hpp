//
// Created by pengx on 2025/9/26.
//

#ifndef GB28181PUSHER_SDP_PARSER_HPP
#define GB28181PUSHER_SDP_PARSER_HPP

#include <map>
#include <regex>
#include <string>

#include "src/logger.hpp"
#include "src/global_definition.hpp"

class SdpParser {
public:
    explicit SdpParser();

    static SdpParser *get() {
        static SdpParser instance;
        return &instance;
    }

    SdpParser(const SdpParser &) = delete;

    SdpParser &operator=(const SdpParser &) = delete;

    SdpStruct parse(const std::string &sdp);

    /**
     * 构建上行推流 SDP Answer
     * @param device_code 设备编码
     * @param ssrc 流标识
     */
    std::string buildUpstreamSdp(const std::string &device_code,
                                 const std::string &local_ip,
                                 const std::string &ssrc);

    /**
     * 构建下行音频 SDP Answer
     * @param device_code 设备编码
     */
    std::string buildDownstreamSdp(const std::string &device_code,
                                   const std::string &local_ip,
                                   uint16_t local_port,
                                   bool alaw);

private:
    Logger _logger;
    SdpStruct _sdp_struct{};
};


#endif //GB28181PUSHER_SDP_PARSER_HPP
