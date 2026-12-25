//
// Created by pengx on 2025/9/26.
//

#include "sdp_parser.hpp"

#include <cctype>
#include <random>
#include <sstream>

#include "src/common/logger.hpp"

#define LOG_TAG "JNI-SdpParser"

namespace {
    std::mt19937 &random_engine() {
        static thread_local std::mt19937 gen{std::random_device{ }()};
        return gen;
    }
} // namespace

namespace sdp_parser {
    std::string random_ssrc() {
        std::uniform_int_distribution<int> dis(100000, 999999);
        return "0108" + std::to_string(dis(random_engine()));
    }

    SdpStruct parse(const std::string &sdp) {
        SdpStruct out;

        // 提取 c= 行的 IP【c=IN IP4 111.198.10.15】
        std::regex c_regex("c=IN IP4 ([\\d\\.]+)");
        std::smatch c_match;
        if (regex_search(sdp, c_match, c_regex) && c_match.size() > 1) {
            out.remote_host = c_match[1].str();
        }

        // 提取 m= 行【m=video 30465 TCP/RTP/AVP 96 97 98】
        std::regex m_line_regex(R"(m=(\w+)\s+(\d+)\s+([\w/]+))");
        std::smatch m_match;
        if (std::regex_search(sdp, m_match, m_line_regex) && m_match.size() > 3) {
            out.media_type = m_match[1].str();
            out.remote_port = std::stoi(m_match[2].str());
            const std::string proto = m_match[3].str();
            out.transport = (proto.find("TCP") != std::string::npos) ? "tcp" : "udp";
        }

        // a=setup:...【a=setup:passive】
        std::regex setup_regex(R"(a=setup:(\w+))");
        std::smatch setup_match;
        if (std::regex_search(sdp, setup_match, setup_regex) && setup_match.size() > 1) {
            out.setup = setup_match[1].str();
        }

        // a=rtpmap:...【a=rtpmap:96 PS/90000】
        std::regex rtp_map_regex(R"(a=rtpmap:(\d+)\s+([\w/]+)/(\d+))");
        auto begin = std::sregex_iterator(sdp.begin(), sdp.end(), rtp_map_regex);
        auto end = std::sregex_iterator();
        for (auto i = begin; i != end; ++i) {
            const std::smatch &match = *i;
            if (match.size() > 3) {
                const int payload_type = std::stoi(match[1].str());
                const std::string encoding = match[2].str();
                out.rtp_map[payload_type] = encoding;
            }
        }

        // y= 字段（GB28181 SSRC）【y=0108000147】
        std::regex y_regex(R"(y=(\S+))");
        std::smatch y_match;
        if (std::regex_search(sdp, y_match, y_regex) && y_match.size() > 1) {
            out.ssrc = y_match[1].str();
        }

        return out;
    }

    /**
     * 上行数据是PS流，内部包含视频和音频，一个m=video行足以描述整个PS流
     * 下行数据是G.711音频，那就还需要一个m=audio行
     *
     * a=sendonly: 只发送媒体流，不接收
     * a=recvonly: 只接收媒体流，不发送
     * a=sendrecv: 既能发送又能接收媒体流（双向通信）
     */
    std::string build_upstream_sdp(const std::string &device_code,
                                   const std::string &local_ip,
                                   const std::string &ssrc) {
        std::ostringstream oss;
        oss << "v=0\r\n"
            << "o=" << device_code << " 0 0 IN IP4 " << local_ip << "\r\n"
            << "s=Play\r\n"
            << "c=IN IP4 " << local_ip << "\r\n"
            << "t=0 0\r\n"
            << "m=video " << LOCAL_PORT << " TCP/RTP/AVP 96\r\n"
            << "a=sendonly\r\n"
            << "a=rtpmap:96 PS/90000\r\n"
            << "a=connection:new\r\n"
            << "y=" << ssrc << "\r\n";

        std::string result = oss.str();
        Logger::tag(LOG_TAG).d_box()
                .add("上行 SDP（设备 -> 平台）")
                .add_block(result)
                .print();
        return result;
    }

    std::string build_downstream_sdp(const std::string &device_code,
                                     const std::string &local_ip,
                                     uint16_t local_port,
                                     bool alaw) {
        std::ostringstream oss;
        std::string ssrc = random_ssrc();
        oss << "v=0\r\n"
            << "o=" << device_code << " 0 0 IN IP4 " << local_ip << "\r\n"
            << "s=Play\r\n"
            << "c=IN IP4 " << local_ip << "\r\n"
            << "t=0 0\r\n";
        if (alaw) {
            oss << "m=audio " << local_port << " TCP/RTP/AVP 8 96\r\n"
                << "a=setup:active\r\n"
                << "a=rtpmap:8 PCMA/8000\r\n";
        } else {
            oss << "m=audio " << local_port << " TCP/RTP/AVP 0 96\r\n"
                << "a=setup:active\r\n"
                << "a=rtpmap:0 PCMU/8000\r\n";
        }
        oss << "a=rtpmap:96 PS/90000\r\n"
            << "a=recvonly\r\n"
            << "f=v/////a/1/8/1\r\n"
            << "y=" << ssrc << "\r\n";

        std::string result = oss.str();
        Logger::tag(LOG_TAG).d_box()
                .add("下行 SDP（平台 -> 设备）")
                .add_block(result)
                .print();
        return result;
    }
} // namespace sdp_parser
