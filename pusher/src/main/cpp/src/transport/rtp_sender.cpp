//
// Created by pengx on 2025/11/19.
//

#include "rtp_sender.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <netinet/in.h>
#include <poll.h>
#include <random>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

#include "src/sip/utils/sdp_parser.hpp"
#include "src/common/logger.hpp"
#include "src/muxer/ps_muxer.hpp"

#define LOG_TAG "JNI-RtpSender"

bool RtpSender::init_tcp_socket(const SdpStruct &sdp) {
    // 关闭旧 socket（加锁，避免与其他线程竞态）
    {
        std::lock_guard<std::mutex> lock(_buffer_mutex);
        close_socket_locked();
    }

    // 创建 TCP socket
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        Logger::tag(LOG_TAG).e("创建 TCP socket 失败");
        return false;
    }

    const auto close_fd = [&fd]() {
        if (fd >= 0) {
            close(fd);
            fd = -1;
        }
    };

    // 设置为非阻塞
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) {
        Logger::tag(LOG_TAG).e("设置 socket 为非阻塞模式失败");
        close_fd();
        return false;
    }

    // 填充远程地址（平台 IP + TCP 端口）
    sockaddr_in remote_addr{ };
    remote_addr.sin_family = AF_INET;
    remote_addr.sin_port = htons(sdp.remote_port);
    if (inet_pton(AF_INET, sdp.remote_host.c_str(), &remote_addr.sin_addr) <= 0) {
        Logger::tag(LOG_TAG).e_fmt("无效的目标主机地址: %s", sdp.remote_host.c_str());
        close_fd();
        return false;
    }

    // 主动连接平台
    int ret = connect(fd, (struct sockaddr *) &remote_addr, sizeof(remote_addr));
    if (ret < 0) {
        if (errno != EINPROGRESS) {
            Logger::tag(LOG_TAG).e_box()
                    .add_fmt("连接到 %s:%d 失败", sdp.remote_host.c_str(), sdp.remote_port)
                    .add_fmt("错误代码: %d", errno)
                    .print();
            close_fd();
            return false;
        }

        // 非阻塞连接需要等待完成
        fd_set write_fds;
        FD_ZERO(&write_fds);
        FD_SET(fd, &write_fds);

        timeval timeout{ };
        timeout.tv_sec = 2;  // 2秒超时，避免长时间阻塞 SIP 事件线程
        timeout.tv_usec = 0;

        ret = select(fd + 1, nullptr, &write_fds, nullptr, &timeout);
        if (ret <= 0) {
            Logger::tag(LOG_TAG).e_fmt("连接到 %s:%d 超时",
                                       sdp.remote_host.c_str(),
                                       sdp.remote_port);
            close_fd();
            return false;
        }

        // 检查socket错误状态
        int error = 0;
        socklen_t len = sizeof(error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) < 0 || error != 0) {
            Logger::tag(LOG_TAG).e_fmt("连接失败: %d", error);
            close_fd();
            return false;
        }
    }

    init_ssrc_seq(sdp.ssrc);

    // 连接成功后，在锁内一次性替换 socket 状态
    {
        std::lock_guard<std::mutex> lock(_buffer_mutex);
        _rtp_socket = fd;
        _is_tcp = true;
        fd = -1;
    }

    Logger::tag(LOG_TAG).d_box()
            .add("成功连接到平台")
            .add("传输协议: TCP")
            .add_fmt("目标地址: %s:%d", sdp.remote_host.c_str(), sdp.remote_port)
            .print();

    const auto callback = [this](const uint8_t *ps, size_t length, uint64_t pts_90k) {
        send_data_packet(ps, length, static_cast<uint32_t>(pts_90k));
    };
    PsMuxer::get()->set_ps_muxer_callback(callback);
    return true;
}

void RtpSender::set_network_mtu(int mtu) {
    // IP(20)+TCP(20)+RFC4571(4)+RTP(12)+余量(12)
    constexpr int kRtpProtocolOverhead = 68;
    constexpr int kMinRtpPayload = 200; // 低于此值按无效 MTU 处理

    if (mtu <= 0) {
        _max_rtp_payload = MAX_RTP_PAYLOAD;
        Logger::tag(LOG_TAG).d_fmt("network mtu=%d, 使用默认 max_rtp_payload=%zu",
                                   mtu, _max_rtp_payload.load());
        return;
    }

    // 钳到 1500：既不触发 IP 分片，也不超过 _rtp_buffer(1412) 上限
    const int effective_mtu = std::min(mtu, 1500);
    const int available = effective_mtu - kRtpProtocolOverhead;
    if (available < kMinRtpPayload) {
        Logger::tag(LOG_TAG).w_fmt("network mtu=%d 过小，回退默认 max_rtp_payload=%d",
                                   mtu, MAX_RTP_PAYLOAD);
        _max_rtp_payload = MAX_RTP_PAYLOAD;
        return;
    }

    _max_rtp_payload = std::min(static_cast<size_t>(available),
                                static_cast<size_t>(MAX_RTP_PAYLOAD));
    Logger::tag(LOG_TAG).d_fmt("network mtu=%d, effective=%d, max_rtp_payload=%zu",
                               mtu, effective_mtu, _max_rtp_payload.load());
}

bool RtpSender::init_udp_socket(const SdpStruct &sdp) {
    // 关闭旧 socket（加锁）
    {
        std::lock_guard<std::mutex> lock(_buffer_mutex);
        close_socket_locked();
    }

    // 创建 UDP socket
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        Logger::tag(LOG_TAG).e("创建 UDP socket 失败");
        return false;
    }

    const auto close_fd = [&fd]() {
        if (fd >= 0) {
            close(fd);
            fd = -1;
        }
    };

    // 设置为非阻塞
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) {
        Logger::tag(LOG_TAG).e("设置 socket 为非阻塞模式失败");
        close_fd();
        return false;
    }

    // 设置发送缓冲区大小
    int send_buffer_size = 512 * 1024; // 512KB
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &send_buffer_size, sizeof(send_buffer_size));

    // 填充远程地址
    sockaddr_in remote_addr{ };
    remote_addr.sin_family = AF_INET;
    remote_addr.sin_port = htons(sdp.remote_port);
    if (inet_pton(AF_INET, sdp.remote_host.c_str(), &remote_addr.sin_addr) <= 0) {
        Logger::tag(LOG_TAG).e_fmt("无效的目标地址: %s", sdp.remote_host.c_str());
        close_fd();
        return false;
    }

    init_ssrc_seq(sdp.ssrc);

    // 初始化完成后，在锁内一次性替换 socket 状态与目标地址
    {
        std::lock_guard<std::mutex> lock(_buffer_mutex);
        _rtp_socket = fd;
        _is_tcp = false;
        _remote_addr = remote_addr;
        fd = -1;
    }

    Logger::tag(LOG_TAG).i("UDP socket 初始化成功");

    const auto callback = [this](const uint8_t *ps, size_t length, uint64_t pts_90k) {
        send_data_packet(ps, length, static_cast<uint32_t>(pts_90k));
    };
    PsMuxer::get()->set_ps_muxer_callback(callback);
    return true;
}

void RtpSender::init_ssrc_seq(const std::string &ssrc) {
    std::string ssrc_str;
    if (!ssrc.empty()) {
        ssrc_str = ssrc;
    } else {
        ssrc_str = sdp_parser::random_ssrc();
    }

    // 在 GB28181 里通常是十进制 32 位 SSRC，所以应按十进制解析
    uint32_t ssrc_val = 0;
    try {
        size_t pos = 0;
        unsigned long parsed = std::stoul(ssrc_str, &pos, 10);
        if (pos != ssrc_str.length()) {
            Logger::tag(LOG_TAG).w_fmt("SSRC 格式无效: %s，改用随机值", ssrc_str.c_str());
            ssrc_val = static_cast<uint32_t>(std::stoul(sdp_parser::random_ssrc(), nullptr, 10));
        } else {
            ssrc_val = static_cast<uint32_t>(parsed);
        }
    } catch (const std::exception &e) {
        Logger::tag(LOG_TAG).w_fmt("SSRC 解析失败: %s，改用随机值", e.what());
        ssrc_val = static_cast<uint32_t>(std::stoul(sdp_parser::random_ssrc(), nullptr, 10));
    }

    // 原子级写入
    _ssrc.store(ssrc_val, std::memory_order_relaxed);

    // 初始化 seq 为随机值
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<uint16_t> dis16(0, 0xFFFF);
    _seq.store(dis16(gen), std::memory_order_relaxed);

    Logger::tag(LOG_TAG).d_box()
            .add_fmt("str: %s", ssrc_str.c_str())
            .add_fmt("ssrc: 0x%08X", ssrc_val)
            .add_fmt("seq: %u", _seq.load(std::memory_order_relaxed))
            .print();
}

RtpSender::~RtpSender() {
    std::lock_guard<std::mutex> lock(_buffer_mutex);
    close_socket_locked();
}

void RtpSender::send_data_packet(const uint8_t *pkt, size_t pkt_len, uint32_t ts) {
    if (pkt == nullptr || pkt_len == 0) {
        Logger::tag(LOG_TAG).w_fmt("Invalid packet data, packet dropped: pkt=%p, len=%zu",
                                   pkt, pkt_len);
        return;
    }

    const size_t max_payload = std::min(_max_rtp_payload.load(std::memory_order_relaxed),
                                        static_cast<size_t>(MAX_RTP_PAYLOAD));
    if (max_payload == 0) {
        return;
    }

    // 同一帧的所有 RTP 包必须在锁内连续发出，避免与音频包交错
    std::lock_guard<std::mutex> lock(_buffer_mutex);

    size_t offset = 0;
    while (offset < pkt_len) {
        const size_t chunk_len = std::min(pkt_len - offset, max_payload);
        const bool is_end = (offset + chunk_len >= pkt_len);

        // 读取当前 seq 与 ssrc（原子，无需锁）
        const uint16_t seq = _seq.load(std::memory_order_relaxed);
        const uint32_t ssrc = _ssrc.load(std::memory_order_relaxed);

        // 填充 RTP 头 (12 bytes)，同一帧最后一个包才置 marker 位
        _rtp_buffer[0] = 0x80;
        _rtp_buffer[1] = (is_end ? 0x80 : 0x00) | (_payload_type & 0x7F);
        _rtp_buffer[2] = (seq >> 8) & 0xFF;
        _rtp_buffer[3] = seq & 0xFF;
        _rtp_buffer[4] = (ts >> 24) & 0xFF;
        _rtp_buffer[5] = (ts >> 16) & 0xFF;
        _rtp_buffer[6] = (ts >> 8) & 0xFF;
        _rtp_buffer[7] = ts & 0xFF;
        _rtp_buffer[8] = (ssrc >> 24) & 0xFF;
        _rtp_buffer[9] = (ssrc >> 16) & 0xFF;
        _rtp_buffer[10] = (ssrc >> 8) & 0xFF;
        _rtp_buffer[11] = ssrc & 0xFF;

        // 填充负载
        memcpy(_rtp_buffer + 12, pkt + offset, chunk_len);

        if (!send_packet(_rtp_buffer, 12 + chunk_len)) {
            break;
        }
        _seq.fetch_add(1, std::memory_order_relaxed);
        offset += chunk_len;
    }
}

bool RtpSender::send_packet(const uint8_t *rtp_packet, size_t rtp_len) {
    if (_rtp_socket < 0) {
        return false;
    }
    return _is_tcp ? send_tcp_packet(rtp_packet, rtp_len) : send_udp_packet(rtp_packet, rtp_len);
}

bool RtpSender::send_tcp_packet(const uint8_t *rtp_packet, size_t rtp_len) {
    uint8_t header[4] = {
            0x24, // '$'
            0x00, // channel 0 for RTP
            static_cast<uint8_t>((rtp_len >> 8) & 0xFF),
            static_cast<uint8_t>(rtp_len & 0xFF)
    };

    if (!send_tcp_all(header, sizeof(header))) {
        Logger::tag(LOG_TAG).e_fmt("TCP 发送 RTP 头部失败: %d (%s)", errno, strerror(errno));
        handle_send_failed("TCP 头部发送失败");
        return false;
    }

    if (!send_tcp_all(rtp_packet, rtp_len)) {
        Logger::tag(LOG_TAG).e_fmt("TCP 发送 RTP 数据失败: %d (%s)", errno, strerror(errno));
        handle_send_failed("TCP 数据发送失败");
        return false;
    }
    return true;
}

bool RtpSender::send_udp_packet(const uint8_t *rtp_packet, size_t rtp_len) {
    const ssize_t sent = sendto(_rtp_socket,
                                rtp_packet,
                                rtp_len,
                                MSG_NOSIGNAL,
                                reinterpret_cast<struct sockaddr *>(&_remote_addr),
                                sizeof(_remote_addr));
    if (sent < 0) {
        Logger::tag(LOG_TAG).e_fmt("UDP 发送 RTP 数据失败: %d (%s)", errno, strerror(errno));
        return false;
    }
    if (static_cast<size_t>(sent) != rtp_len) {
        Logger::tag(LOG_TAG).e_fmt("UDP 发送字节数不匹配，期望 %zu，实际 %zd", rtp_len, sent);
        return false;
    }
    return true;
}

bool RtpSender::send_tcp_all(const uint8_t *data, size_t length) const {
    size_t total_sent = 0;
    while (total_sent < length) {
        ssize_t sent = send(_rtp_socket, data + total_sent, length - total_sent, MSG_NOSIGNAL);
        if (sent > 0) {
            total_sent += static_cast<size_t>(sent);
            continue;
        }
        if (sent == 0) {
            errno = ECONNRESET;
            return false;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            pollfd poll_fd{ };
            poll_fd.fd = _rtp_socket;
            poll_fd.events = POLLOUT;

            const int poll_result = poll(&poll_fd, 1, TCP_POLL_TIMEOUT_MS);
            if (poll_result > 0
                && (poll_fd.revents & POLLOUT)
                && !(poll_fd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
                continue;
            }
            errno = (poll_result == 0) ? ETIMEDOUT : EPIPE;
            return false;
        }
        return false;
    }
    return true;
}

void RtpSender::handle_send_failed(const char *reason) {
    Logger::tag(LOG_TAG).w_fmt("发送链路失效，关闭 socket: %s", reason);
    close_socket_locked();
}

void RtpSender::close_socket_locked() {
    // 调用方必须已持有 _buffer_mutex
    int fd = _rtp_socket;
    _rtp_socket = -1;
    if (fd >= 0) {
        // 先置 -1 再 close，保证并发调用时 fd 只被 close 一次
        close(fd);
    }
    _is_tcp = false;
}

void RtpSender::stop() {
    std::lock_guard<std::mutex> lock(_buffer_mutex);
    close_socket_locked();
}