//
// Created by pengx on 2025/11/19.
//

#include "rtp_sender.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <random>
#include <sys/socket.h>
#include <unistd.h>

#include "src/sip/utils/sdp_parser.hpp"
#include "src/common/logger.hpp"
#include "src/muxer/ps_muxer.hpp"

#define LOG_TAG "JNI-RtpSender"

namespace {
    bool is_socket_invalid(const int fd) {
        return fd < 0;
    }
}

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
    remote_addr.sin_port = htons(static_cast<uint16_t>(sdp.remote_port));
    if (inet_pton(AF_INET, sdp.remote_host.c_str(), &remote_addr.sin_addr) != 1) {
        Logger::tag(LOG_TAG).e_fmt("无效的目标主机地址: %s", sdp.remote_host.c_str());
        close_fd();
        return false;
    }

    // 主动连接平台
    int ret = connect(fd, reinterpret_cast<struct sockaddr *>(&remote_addr), sizeof(remote_addr));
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

        // 2秒超时，避免长时间阻塞 SIP 事件线程（Linux select 会修改 timeout，不能 const）
        timeval timeout{ };
        timeout.tv_sec = 2;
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

    // 内核默认发送缓冲偏小，I 帧突发（一个 IDR 切成几十个 RTP 包）瞬间打满 → 背压丢视频包 → 马赛克
    // 设为 512KB，给 I 帧突发留足缓冲空间，减少 EWOULDBLOCK 触发
    // 实际生效值会被 net.core.wmem_max 截断，必须 getsockopt 回读打日志，否则排障时容易误判
    {
        int send_buffer_size = 512 * 1024; // 512KB
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &send_buffer_size, sizeof(send_buffer_size));
        int actual_sndbuf = 0;
        socklen_t actual_len = sizeof(actual_sndbuf);
        if (getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &actual_sndbuf, &actual_len) == 0) {
            Logger::tag(LOG_TAG).d_fmt("TCP SO_SNDBUF 设置 %d，实际生效 %d 字节",
                                       send_buffer_size, actual_sndbuf);
        }
    }

    init_ssrc_seq(sdp.ssrc);

    // 连接成功后，在锁内一次性替换 socket 状态
    {
        std::lock_guard<std::mutex> lock(_buffer_mutex);
        _rtp_socket = fd;
        _is_tcp = true;
        fd = -1;

        // 新会话建立清掉上一轮可能残留的 _link_broken 标志，与 socket 替换同一原子步骤，若放在锁外，新 socket 发布后视频线程立刻发送失败置 true，随后被 store(false) 吞掉
        _link_broken.store(false, std::memory_order_release);

        // 避免上个会话背压状态残留，让新会话第一次背压时被误判为"恢复"
        _backpressure_active = false;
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
    {
        int send_buffer_size = 512 * 1024; // 512KB
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &send_buffer_size, sizeof(send_buffer_size));
        int actual_sndbuf = 0;
        socklen_t actual_len = sizeof(actual_sndbuf);
        if (getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &actual_sndbuf, &actual_len) == 0) {
            Logger::tag(LOG_TAG).d_fmt("UDP SO_SNDBUF 设置 %d，实际生效 %d 字节",
                                       send_buffer_size, actual_sndbuf);
        }
    }

    // 填充远程地址
    sockaddr_in remote_addr{ };
    remote_addr.sin_family = AF_INET;
    remote_addr.sin_port = htons(static_cast<uint16_t>(sdp.remote_port));
    if (inet_pton(AF_INET, sdp.remote_host.c_str(), &remote_addr.sin_addr) != 1) {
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

        // 新会话建立清掉上一轮可能残留的 _link_broken 标志
        _link_broken.store(false, std::memory_order_release);

        // 背压状态也跨会话清零
        _backpressure_active = false;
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
        const auto parsed = std::stoul(ssrc_str, &pos, 10);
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
        Logger::tag(LOG_TAG).w_fmt("数据包非法，丢弃该包: pkt=%p, len=%zu", pkt, pkt_len);
        return;
    }

    const size_t max_payload = std::min(_max_rtp_payload.load(std::memory_order_relaxed),
                                        static_cast<size_t>(MAX_RTP_PAYLOAD));
    if (max_payload == 0) {
        return;
    }

    // 同一帧的所有 RTP 包必须在锁内连续发出，避免与音频包交错
    std::lock_guard<std::mutex> lock(_buffer_mutex);

    // TCP 发送失败时 handle_send_failed 会把 _is_tcp 置 false，循环内 LinkError 分支要区分 TCP/UDP 语义，这里先快照
    const bool is_tcp = _is_tcp;

    size_t offset = 0;
    bool frame_backpressure = false; // 本帧是否发生了背压丢包（TCP Dropped / UDP EAGAIN）
    bool frame_link_error = false;   // 本帧是否发生了真错误（TCP 连接重置 / UDP ENETUNREACH）
    bool frame_drop = false;         // 本帧是否被显式拒绝（rtp_len 越界）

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

        const SendResult result = send_packet(_rtp_buffer, 12 + chunk_len);
        if (result == SendResult::Backpressure) {
            // 背压丢包：发送缓冲满，当前 RTP 包静默丢弃、连接保留，当前 PS 帧已经缺块，再发后续 chunk 没有意义，由出口统一打背压日志。
            frame_backpressure = true;
            break;
        }

        if (result == SendResult::LinkError) {
            // socket 已关时 send_packet 返回 LinkError，直接 break，整帧不再尝试。
            if (is_socket_invalid(_rtp_socket) || is_tcp) {
                // TCP 连接已断或 socket 已关（RFC4571 帧流语义）：必须 break，错误日志已由 send_tcp_all 现场打出，这里不计入背压日志。
                frame_link_error = true;
                break;
            }

            // UDP 每包独立：当前包失败（路由不通等），但 socket 还在、后续 chunk 可以继续尝试。
            // 置 frame_link_error = true（让帧出口走"真错误"分支，不进"恢复"分支误打"已恢复"日志），
            // 但不 break：seq 递增 + offset 推进，continue 发下一 chunk。
            frame_link_error = true;
            _seq.fetch_add(1, std::memory_order_relaxed);
            offset += chunk_len;
            continue;
        }
        if (result == SendResult::Drop) {
            // 既不是背压也不是链路错误，不触发背压日志。
            frame_drop = true;
            break;
        }
        _seq.fetch_add(1, std::memory_order_relaxed);
        offset += chunk_len;
    }

    // 背压日志只打边沿：首次背压打一条，持续期间不刷屏，发送恢复后补一条，状态挂在 _backpressure_active 上
    if (frame_backpressure) {
        if (!_backpressure_active) {
            _backpressure_active = true;
            Logger::tag(LOG_TAG).w("背压丢帧：发送缓冲满，当前 PS 帧截断丢弃");
        }
    } else if (frame_link_error) {
        // 链路已断：背压状态随之结束（真错误日志已在发送现场打出）
        _backpressure_active = false;
    } else if (frame_drop) {
        // 显式拒绝（rtp_len 越界）：e 日志已在 send_tcp_packet 打出，静默结束。
    } else if (_backpressure_active) {
        _backpressure_active = false;
        Logger::tag(LOG_TAG).i("背压已恢复：发送恢复正常");
    }
}

RtpSender::SendResult RtpSender::send_packet(const uint8_t *rtp_packet, size_t rtp_len) {
    if (is_socket_invalid(_rtp_socket)) {
        // socket 已关：不是背压，不是错误，直接 LinkError
        return SendResult::LinkError;
    }
    return _is_tcp ? send_tcp_packet(rtp_packet, rtp_len) : send_udp_packet(rtp_packet, rtp_len);
}

RtpSender::SendResult RtpSender::send_tcp_packet(const uint8_t *rtp_packet, size_t rtp_len) {
    // RFC4571 帧 = 4 字节头($ + channel + len) + RTP 包，必须合并成一块连续发送，绝不能分两次写：
    // 否则头写出去、负载背压丢弃 -> 流里只剩半个帧，接收端按 len 等满，把后续 RTP 包头当负载吞掉 -> 从此所有包错位、花屏卡顿。
    // 合并后，背压发生时（缓冲区满，0 字节写出）整包从干净状态丢弃，流不被污染。
    if (rtp_len > MAX_RTP_PACKET) {
        // 防御性校验，调用链理论上不会超过 12 + MAX_RTP_PAYLOAD，但栈帧大小是按 MAX_RTP_PACKET 分配的，一旦未来调用链变更出现越界，这里直接拒绝而不是栈溢出。
        Logger::tag(LOG_TAG).e_fmt("rtp_len 越界，拒绝发送: %zu > %d", rtp_len, MAX_RTP_PACKET);
        return SendResult::Drop;
    }

    uint8_t frame[4 + MAX_RTP_PACKET];
    frame[0] = 0x24; // '$'
    frame[1] = 0x00; // channel 0 for RTP
    frame[2] = static_cast<uint8_t>((rtp_len >> 8) & 0xFF);
    frame[3] = static_cast<uint8_t>(rtp_len & 0xFF);
    memcpy(frame + 4, rtp_packet, rtp_len);
    const size_t frame_len = 4 + rtp_len;

    const TcpSendResult result = send_tcp_all(frame, frame_len);
    if (result == TcpSendResult::Ok) {
        return SendResult::Ok;
    }
    if (result == TcpSendResult::Dropped) {
        // 背压丢帧：RFC4571 合并块 0 字节写出，本 RTP 包整体丢弃、连接保留。
        // 如果失败发生在当前 PS 帧的后续 chunk 上，当前 PS 帧实际被截断（marker 永远不会发出），依赖 marker 组帧的接收端会把这半帧与下一帧粘在一起，需要靠 PS 起始码重同步恢复。
        // 背压日志由 send_data_packet 统一打（首次背压/恢复各一条），这里直接返回 Backpressure 即可。
        return SendResult::Backpressure;
    }

    handle_send_failed("TCP 帧发送失败");
    return SendResult::LinkError;
}

RtpSender::SendResult RtpSender::send_udp_packet(const uint8_t *rtp_packet, size_t rtp_len) {
    ssize_t sent = -1;
    int err = 0;
    // EINTR 重试一次：sendto 被信号中断是临时状况，UDP 数据报幂等，重试无副作用
    for (int attempt = 0; attempt < 2; ++attempt) {
        sent = sendto(_rtp_socket,
                      rtp_packet,
                      rtp_len,
                      MSG_NOSIGNAL,
                      reinterpret_cast<struct sockaddr *>(&_remote_addr),
                      sizeof(_remote_addr));
        err = errno;
        if (sent >= 0 || err != EINTR) {
            break;
        }
    }
    if (sent < 0) {
        // 非阻塞 UDP 缓冲满属于正常背压
        if (err == EAGAIN || err == EWOULDBLOCK) {
            return SendResult::Backpressure;
        }

        // 真错误
        Logger::tag(LOG_TAG).e_fmt("UDP 发送 RTP 数据失败: %d (%s)", err, strerror(err));
        return SendResult::LinkError;
    }
    if (static_cast<size_t>(sent) != rtp_len) {
        Logger::tag(LOG_TAG).e_fmt("UDP 发送字节数不匹配，期望 %zu，实际 %zd", rtp_len, sent);
        return SendResult::LinkError;
    }
    return SendResult::Ok;
}

RtpSender::TcpSendResult RtpSender::send_tcp_all(const uint8_t *data, size_t length) const {
    size_t total_sent = 0;
    while (total_sent < length) {
        ssize_t sent = send(_rtp_socket, data + total_sent, length - total_sent, MSG_NOSIGNAL);
        if (sent > 0) {
            total_sent += static_cast<size_t>(sent);
            continue;
        }
        if (sent == 0) {
            Logger::tag(LOG_TAG).e_fmt("TCP send 返回 0，len=%zu, sent=%zu", length, total_sent);
            errno = ECONNRESET;
            return TcpSendResult::Error;
        }
        const int err = errno; // 立即保存，避免后续 poll 覆盖
        if (err == EINTR) {
            continue;
        }
        if (err == EAGAIN || err == EWOULDBLOCK) {
            pollfd poll_fd{ };
            poll_fd.fd = _rtp_socket;
            poll_fd.events = POLLOUT;

            const int poll_result = poll(&poll_fd, 1, 50); // 50ms 追赶窗口
            if (poll_result > 0 && (poll_fd.revents & POLLOUT)
                && !(poll_fd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
                continue;
            }
            if (total_sent == 0 && poll_result == 0) {
                return TcpSendResult::Dropped;
            }

            if (poll_result > 0) {
                int socket_err = 0;
                socklen_t socket_err_len = sizeof(socket_err);
                const bool so_err_ok = getsockopt(_rtp_socket, SOL_SOCKET, SO_ERROR,
                                                  &socket_err, &socket_err_len) >= 0;
                if (so_err_ok && socket_err != 0) {
                    Logger::tag(LOG_TAG).e_fmt("TCP poll 报告连接错误 revents=0x%x SO_ERROR=%d (%s)",
                                               poll_fd.revents, socket_err, strerror(socket_err));
                } else {
                    const int fallback_err = so_err_ok ? 0 : errno;
                    Logger::tag(LOG_TAG).e_fmt("TCP poll 报告连接异常 revents=0x%x SO_ERROR=%d%s",
                                               poll_fd.revents, socket_err,
                                               so_err_ok ? "（对端已关闭连接）" : strerror(fallback_err));
                }
            } else if (poll_result == 0) {
                Logger::tag(LOG_TAG).e_fmt("TCP 部分写出后 50ms 内仍不可写，流已污染需关连接: total_sent=%zu/%zu",
                                           total_sent, length);
            } else {
                Logger::tag(LOG_TAG).e_fmt("TCP poll 失败: %d (%s)", errno, strerror(errno));
            }
            return TcpSendResult::Error;
        }
        Logger::tag(LOG_TAG).e_fmt("TCP send 失败: %d (%s)", err, strerror(err));
        return TcpSendResult::Error;
    }
    return TcpSendResult::Ok;
}

void RtpSender::handle_send_failed(const char *reason) {
    Logger::tag(LOG_TAG).e_box()
            .add("推流链路失效，RTP socket 已关闭")
            .add_fmt("原因: %s", reason)
            .add("提示: 置位 _link_broken 标志，由 SIP 事件线程轮询后主动挂断")
            .print();
    close_socket_locked();

    // 不直接 detach 线程回调 MediaSessionManager：
    //   1. MediaSessionManager 的非原子成员，原本只在 SIP 事件线程访问，detach 线程读写会数据竞争
    //   2. 回调按值捕获 this，若应用退出销毁 MediaSessionManager 时 detach 线程未跑完，是悬垂指针
    // 改为只 set 原子标志，由 SIP 线程通过 consume_link_broken() 拉走并处理，所有状态访问回到 SIP 线程。
    _link_broken.store(true, std::memory_order_release);
}

bool RtpSender::consume_link_broken() {
    return _link_broken.exchange(false, std::memory_order_acquire);
}

void RtpSender::close_socket_locked() {
    // 调用方必须已持有 _buffer_mutex
    const int fd = _rtp_socket;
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
    // 主动 stop 时清掉链路失效标志：避免旧会话残留标志被下一次 poll 误触发
    _link_broken.store(false, std::memory_order_release);

    // 背压状态也清零
    _backpressure_active = false;
}
