//
// Created by pengx on 2025/11/19.
//

#ifndef GB28181PUSHER_RTP_SENDER_HPP
#define GB28181PUSHER_RTP_SENDER_HPP

#include <mutex>
#include <netinet/in.h>

#include "src/logger.hpp"
#include "src/sip/sdp_parser.hpp"

class RtpSender {
public:
    explicit RtpSender();

    static RtpSender *get() {
        static RtpSender instance;
        return &instance;
    }

    RtpSender(const RtpSender &) = delete;

    RtpSender &operator=(const RtpSender &) = delete;

    bool initTcpSocket(const SdpStruct &sdp);

    bool initUdpSocket(const SdpStruct &sdp);

    /**
     * 发送 PS 数据包
     *
     * @param pkt 数据包
     * @param pkt_len 数据包长度
     * @param is_end 数据包是否结束
     * @param ts 时间戳
     */
    void sendDataPacket(const uint8_t *pkt, size_t pkt_len, bool is_end, uint32_t ts);

    void stop();

    ~RtpSender();

private:
    static constexpr size_t MAX_RTP_PAYLOAD = 1400;                 // 单个 PS 包的最大尺寸
    static constexpr size_t MAX_RTP_PACKET = 12 + MAX_RTP_PAYLOAD;  // 完整 RTP 包最大长度（1412）

    Logger _logger;

    int _rtp_socket = -1;
    bool _is_tcp = false;

    // udp 目标地址
    sockaddr_in _remote_addr{};

    std::mutex _buffer_mutex{};
    uint8_t _rtp_buffer[MAX_RTP_PACKET]{};
    uint32_t _ssrc = 0x12345678;
    uint16_t _seq = 0;
    uint8_t _payload_type = 96; // PS流的 payload type

    /**
     * 初始化 SSRC 和 Seq
     */
    void init_ssrc_seq(const std::string &ssrc);

    /**
     * 发送 RTP 包
     *
     * @param rtp_packet RTP 包
     * @param rtp_len RTP 包长度
     */
    void send_packet(const uint8_t *rtp_packet, size_t rtp_len);
};


#endif //GB28181PUSHER_RTP_SENDER_HPP
