//
// Created by pengx on 2025/11/19.
//

#ifndef GB28181PUSHER_SRC_TRANSPORT_RTP_SENDER_HPP
#define GB28181PUSHER_SRC_TRANSPORT_RTP_SENDER_HPP

#include <atomic>
#include <cstddef>
#include <mutex>
#include <netinet/in.h>
#include <string>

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

    /**
     * 设置网络 MTU，单位字节，走 VPN/私网 时必须设置，决定 RTP 层切片时单个 RTP 包负载的最大长度，避免 IP 分片导致花屏/卡顿
     * @param mtu 网络 MTU，单位字节
     * */
    void set_network_mtu(int mtu);

    /**
     * 查询并清除"RTP 链路失效"标志。
     * - 由 SIP 事件线程（MediaSessionManager::poll_link_broken）每轮事件循环调用一次，无论本轮是否有 SIP 事件，都会调用，最坏延迟一个事件处理周期。
     * - 这种设计的目的是把链路失效事件的处理回到 SIP 线程，避免 detach 线程，直接读写 MediaSessionManager 的非原子成员，也避免 detach 线程捕获 this 导致的悬垂指针风险。
     * @return true 表示链路已断，调用方应主动走 stop_push_stream(false) 流程
     */
    bool consume_link_broken();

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
    std::atomic<size_t> _max_rtp_payload{MAX_RTP_PAYLOAD};
    uint8_t _payload_type = 96; // PS流的 payload type

    // 背压状态：只用于日志打边沿（首次背压打一条、恢复补一条），不做节流
    bool _backpressure_active = false;

    // RTP 链路失效标志
    std::atomic<bool> _link_broken{false};

    /**
     * 初始化 SSRC 和 Seq
     */
    void init_ssrc_seq(const std::string &ssrc);

    /**
     * 发送一帧 PS 数据包（可能包含多个 PES/PS 结构的大帧会按 MTU 切成多个 RTP 包）
     * <p>
     * 同一帧的所有 RTP 包共用同一个时间戳，只有最后一个 RTP 包置 marker 位
     *
     * @param pkt 完整 PS 包数据
     * @param pkt_len 完整 PS 包长度
     * @param ts 时间戳（90kHz）
     */
    void send_data_packet(const uint8_t *pkt, size_t pkt_len, uint32_t ts);

    /**
     * 单次 RTP 包发送结果。
     *  - Ok：成功发出
     *  - Backpressure：发送缓冲满，当前包静默丢弃、连接保留
     *  - LinkError：真错误
     *  - Drop：显式拒绝发送，既不是背压也不是链路错误，调用方 break 且不打背压日志
     */
    enum class SendResult {
        Ok,
        Backpressure,
        LinkError,
        Drop
    };

    /**
     * 发送 RTP 包
     *
     * @param rtp_packet RTP 包
     * @param rtp_len RTP 包长度
     */
    SendResult send_packet(const uint8_t *rtp_packet, size_t rtp_len);

    /**
     * TCP 发送：RFC4571 帧头 + 全量发送
     */
    SendResult send_tcp_packet(const uint8_t *rtp_packet, size_t rtp_len);

    /**
     * UDP 发送
     */
    SendResult send_udp_packet(const uint8_t *rtp_packet, size_t rtp_len);

    /**
     * TCP 循环发送，把 length 个字节全部写出（处理 EINTR / EAGAIN）。
     * - Ok：全部写出
     * - Dropped：背压丢帧
     * - Error：真错误（连接重置等），需关闭连接
     */
    enum class TcpSendResult {
        Ok,
        Dropped,
        Error
    };

    TcpSendResult send_tcp_all(const uint8_t *data, size_t length) const;

    /**
     * 发送失败统一清理（调用方必须已持有 _buffer_mutex）
     */
    void handle_send_failed(const char *reason);

    /**
     * 关闭 socket（调用方必须已持有 _buffer_mutex）。
     */
    void close_socket_locked();
};

#endif // GB28181PUSHER_SRC_TRANSPORT_RTP_SENDER_HPP
