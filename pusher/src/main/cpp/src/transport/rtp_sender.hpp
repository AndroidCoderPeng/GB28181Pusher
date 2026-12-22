//
// Created by pengx on 2025/11/19.
//

#ifndef GB28181PUSHER_SRC_TRANSPORT_RTP_SENDER_HPP
#define GB28181PUSHER_SRC_TRANSPORT_RTP_SENDER_HPP

#include <atomic>
#include <mutex>
#include <netinet/in.h>

#include "src/sip/utils/sdp_parser.hpp"

class RtpSender {
public:
    RtpSender() = default;

    static RtpSender *get() {
        static RtpSender instance;
        return &instance;
    }

    RtpSender(const RtpSender &) = delete;

    RtpSender &operator=(const RtpSender &) = delete;

    bool init_tcp_socket(const SdpStruct &sdp);

    bool init_udp_socket(const SdpStruct &sdp);

    void stop();

    ~RtpSender();

private:
    int _rtp_socket = -1;
    bool _is_tcp = false;

    // udp 目标地址
    sockaddr_in _remote_addr{ };

    std::mutex _buffer_mutex{ };
    uint8_t _rtp_buffer[MAX_RTP_PACKET]{ };
    std::atomic<uint32_t> _ssrc{0x12345678};
    std::atomic<uint16_t> _seq{0};
    uint8_t _payload_type = 96; // PS流的 payload type

    /**
     * 初始化 SSRC 和 Seq
     */
    void init_ssrc_seq(const std::string &ssrc);

    /**
     * 发送 PS 数据包
     *
     * @param pkt 数据包
     * @param pkt_len 数据包长度
     * @param is_end 数据包是否结束
     * @param ts 时间戳
     */
    void send_data_packet(const uint8_t *pkt, size_t pkt_len, bool is_end, uint32_t ts);

    /**
     * 发送 RTP 包
     *
     * @param rtp_packet RTP 包
     * @param rtp_len RTP 包长度
     */
    bool send_packet(const uint8_t *rtp_packet, size_t rtp_len);

    /**
     * TCP 发送：RFC4571 帧头 + 全量发送
     */
    bool send_tcp_packet(const uint8_t *rtp_packet, size_t rtp_len);

    /**
     * UDP 发送
     */
    bool send_udp_packet(const uint8_t *rtp_packet, size_t rtp_len);

    /**
     * TCP 循环发送，把 length 个字节全部写出（处理 EINTR / EAGAIN）
     */
    bool send_tcp_all(const uint8_t *data, size_t length) const;

    /**
     * 发送失败统一清理（调用方必须已持有 _buffer_mutex）
     */
    void handle_send_failed(const char *reason);

    /**
     * @brief 关闭 socket（调用方必须已持有 _buffer_mutex）。
     *        在锁内先取出 fd 并置 -1，再 close，保证 fd 只被 close 一次，
     *        避免 double-close / fd-reuse 竞态。
     */
    void close_socket_locked();
};

#endif // GB28181PUSHER_SRC_TRANSPORT_RTP_SENDER_HPP
