//
// Created by pengx on 2026/1/28.
//

#include "audio_receiver.hpp"

#include <arpa/inet.h>
#include <array>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <utility>

#include "src/common/global_definition.hpp"
#include "src/common/logger.hpp"

#define LOG_TAG "JNI-AudioReceiver"

AudioReceiver::~AudioReceiver() {
    stop();
}

int AudioReceiver::initialize() {
    const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) {
        Logger::tag(LOG_TAG).e_fmt("创建 TCP socket 失败: %s", strerror(errno));
        return -1;
    }
    _receive_socket_fd = fd;

    // 绑定到指定端口
    struct sockaddr_in local_addr{ };
    local_addr.sin_family = AF_INET;
    local_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    local_addr.sin_port = htons(0);

    if (bind(fd, (struct sockaddr *) &local_addr, sizeof(local_addr)) < 0) {
        Logger::tag(LOG_TAG).e_fmt("绑定 TCP socket 失败: %s", strerror(errno));
        close_socket();
        return -1;
    }

    // 获取系统分配的实际端口号
    int audio_port;
    struct sockaddr_in bound_addr{ };
    socklen_t addr_len = sizeof(bound_addr);
    if (getsockname(fd, (struct sockaddr *) &bound_addr, &addr_len) == 0) {
        audio_port = ntohs(bound_addr.sin_port);
    } else {
        Logger::tag(LOG_TAG).e_fmt("获取 socket 名称失败: %s", strerror(errno));
        close_socket();
        return -1;
    }

    // 设置为非阻塞模式
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1) {
        Logger::tag(LOG_TAG).e_fmt("设置非阻塞模式失败: %s", strerror(errno));
        close_socket();
        return -1;
    }

    // 设置接收缓冲区大小
    int rcv_buf_size = 256 * 1024;  // 256KB
    if (setsockopt(_receive_socket_fd, SOL_SOCKET, SO_RCVBUF, &rcv_buf_size,
                   sizeof(rcv_buf_size)) < 0) {
        // 缓冲区大小仅影响性能，设置失败可以继续
        Logger::tag(LOG_TAG).w_fmt("设置接收缓冲区失败: %s", strerror(errno));
    }

    Logger::tag(LOG_TAG).d_box()
            .add("AudioReceiver socket 初始化成功")
            .add_fmt("端口: %d", audio_port)
            .add_fmt("环形缓冲区: %d KB", RING_BUFFER_SIZE / 1024)
            .print();
    return audio_port;
}

bool AudioReceiver::connect_platform(const std::string &server_ip, uint16_t server_port) {
    const int fd = _receive_socket_fd.load();
    if (fd <= 0) {
        Logger::tag(LOG_TAG).w("socket 未初始化，请先调用 initialize()");
        return false;
    }

    struct sockaddr_in server_addr{ };
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(server_port);
    if (inet_pton(AF_INET, server_ip.c_str(), &server_addr.sin_addr) != 1) {
        Logger::tag(LOG_TAG).w_fmt("无效的服务器地址: %s", server_ip.c_str());
        close_socket();
        return false;
    }

    const int ret = connect(fd, (struct sockaddr *) &server_addr, sizeof(server_addr));
    if (ret < 0 && errno != EINPROGRESS && errno != EINTR) {
        Logger::tag(LOG_TAG).e_fmt("连接平台失败: %s", strerror(errno));
        close_socket();
        return false;
    }

    // 非阻塞 connect 进行中：立即返回，握手等待放到接收线程
    _is_connecting = (ret < 0);
    if (_is_connecting) {
        Logger::tag(LOG_TAG).i("平台音频连接已发起，等待接收线程完成握手");
        return true;
    }

    Logger::tag(LOG_TAG).d_box()
            .add("已连接到平台")
            .add_fmt("IP: %s", server_ip.c_str())
            .add_fmt("端口: %d", server_port)
            .print();
    return true;
}

void AudioReceiver::start(AudioStateCallback connected_callback,
                          AudioDataCallback callback,
                          AudioStateCallback error_callback) {
    if (_receive_socket_fd.load() <= 0) {
        Logger::tag(LOG_TAG).w("socket 未初始化，请先调用 initialize()");
        return;
    }

    if (_is_thread_running.load()) {
        stop();  // 先停止之前的接收
    }

    _audio_callback = std::move(callback);
    _connected_callback = std::move(connected_callback);
    _error_callback = std::move(error_callback);
    _is_thread_running = true;

    try {
        _receive_thread_ptr =
                std::make_unique<std::thread>(&AudioReceiver::data_receive_loop, this);
    } catch (const std::exception &e) {
        // 线程创建失败：回滚状态并关闭已连接的 socket，避免异常跨 SIP 线程传播 terminate
        _is_thread_running = false;
        close_socket();
        Logger::tag(LOG_TAG).e_fmt("创建接收线程失败: %s", e.what());
        if (_error_callback) {
            _error_callback();
        }
        _connected_callback = { };
        _error_callback = { };
        return;
    }
    Logger::tag(LOG_TAG).i("接收线程已启动");
}

void AudioReceiver::data_receive_loop() {
    Logger::tag(LOG_TAG).i("接收循环开始");

    if (_is_connecting.exchange(false)) {
        const int fd = _receive_socket_fd.load();
        if (fd <= 0) {
            // stop() 在连接等待期间关闭了 socket
            Logger::tag(LOG_TAG).i("连接尚未完成 socket 已关闭，退出接收循环");
            return;
        }

        fd_set write_fds;
        FD_ZERO(&write_fds);
        FD_SET(fd, &write_fds);

        timeval timeout{ };
        timeout.tv_sec = 5; // 在接收线程等待，不阻塞 SIP 事件线程
        timeout.tv_usec = 0;

        const int select_ret = select(fd + 1, nullptr, &write_fds, nullptr, &timeout);
        if (select_ret <= 0) {
            if (_is_thread_running.load()) {
                Logger::tag(LOG_TAG).e_fmt("等待平台音频连接失败: %s",
                                           select_ret == 0 ? "连接超时" : strerror(errno));
                close_socket();
                if (_error_callback) {
                    _error_callback();
                }
            } else {
                Logger::tag(LOG_TAG).i("等待连接期间已请求停止，退出接收循环");
            }
            return;
        }

        int error = 0;
        socklen_t len = sizeof(error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) < 0 || error != 0) {
            if (_is_thread_running.load()) {
                Logger::tag(LOG_TAG).e_fmt("平台音频连接失败: %s",
                                           strerror(error != 0 ? error : errno));
                close_socket();
                if (_error_callback) {
                    _error_callback();
                }
            }
            return;
        }

        Logger::tag(LOG_TAG).i("平台音频连接已建立");
        if (_is_thread_running.load() && _connected_callback) {
            _connected_callback();
        }
    } else if (_is_thread_running.load() && _connected_callback) {
        // connect() 立即成功的情况：仍由接收线程在 ACK 发出后通知 2200
        _connected_callback();
    }

    // 临时接收缓冲区（8KB，避免频繁系统调用）
    std::vector<uint8_t> temp_buffer(8192);

    while (_is_thread_running.load()) {
        const int fd = _receive_socket_fd.load();
        if (fd <= 0) {
            // stop() 会主动关闭 socket 触发此处退出，属于正常停止路径
            Logger::tag(LOG_TAG).i("socket 已关闭，退出接收循环");
            break;
        }

        // 直接读取到环形缓冲区
        size_t writable = _ring_buffer.writable_size();
        if (writable < 2048) {
            Logger::tag(LOG_TAG).w_fmt("环形缓冲区使用率过高(%zu%%)，丢弃旧数据",
                                       100 - (writable * 100 / RING_BUFFER_SIZE));

            // 丢弃约 25%，向下对齐到 160 字节 G.711 帧边界，避免从帧中间截断导致后续错位/杂音
            constexpr size_t kDiscardTarget = RING_BUFFER_SIZE / 4;
            constexpr size_t
                    kFrameAlignedDiscard = (kDiscardTarget / G711_FRAME_SIZE) * G711_FRAME_SIZE;
            _ring_buffer.discard(kFrameAlignedDiscard);
            writable = _ring_buffer.writable_size();
        }

        // 读取数据到临时缓冲区，然后写入环形缓冲
        const size_t to_read = std::min(temp_buffer.size(), writable);
        const ssize_t received = recv(fd, temp_buffer.data(), to_read, MSG_DONTWAIT);

        if (received > 0) {
            // 写入环形缓冲区
            const auto written = _ring_buffer.write(temp_buffer.data(), received);
            if (written != static_cast<size_t>(received)) {
                Logger::tag(LOG_TAG).w_fmt("环形缓冲区写入不完整: %zu/%zd", written, received);
            }
            // 处理积累的音频帧
            handle_audio_frames();
        } else if (received == 0) {
            Logger::tag(LOG_TAG).w("连接被平台关闭，退出接收循环");
            break;
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // 非阻塞正常情况，稍微休眠避免 CPU 占用过高
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            if (_is_thread_running.load()) {
                Logger::tag(LOG_TAG).w_fmt("接收错误: %s (fd=%d)", strerror(errno), fd);
            }

            // 如果是致命错误，退出循环
            if (errno == EBADF || errno == EINVAL || errno == ENOTSOCK) {
                Logger::tag(LOG_TAG).w("socket 已关闭或无效，退出接收循环");
                break;
            }

            // 连接相关错误：立即退出
            if (errno == ECONNRESET || errno == ENOTCONN || errno == EPIPE) {
                Logger::tag(LOG_TAG).w("连接已断开，退出接收循环");
                break;
            }

            // 其他临时错误：休眠后重试，避免忙等待
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
    }
    Logger::tag(LOG_TAG).d_fmt("接收循环结束，总计处理 %d 帧", _frame_count.load());
}

/**
 * 平台音频结构：[03 2c][RTP头(12字节)][音频数据(多个160字节帧)]...
 * */
void AudioReceiver::handle_audio_frames() {
    if (!_audio_callback) {
        return;
    }

    // 固定 160 字节栈缓冲，避免成员变量的间接寻址和 resize 开销
    std::array<uint8_t, G711_FRAME_SIZE> frame_buffer{ };

    while (true) {
        // 搜索 RTP 头标记 0x80 0x88
        size_t offset = 0;
        bool found = false;

        while (offset + 14 <= _ring_buffer.readable_size()) {
            uint8_t header[14];
            if (_ring_buffer.peek(header, 14, offset) != 14)
                break;

            // 查找 03 2c 80 88 模式
            if (header[0] == 0x03 && header[1] == 0x2c && header[2] == 0x80 && header[3] == 0x88) {
                found = true;
                break;
            }
            offset++;
        }

        if (!found) {
            size_t readable = _ring_buffer.readable_size();
            if (readable > 2048) {
                Logger::tag(LOG_TAG).w_fmt("未找到RTP头，缓冲区堆积%zu字节，丢弃前1024字节",
                                           readable);
                _ring_buffer.discard(1024);
            }
            break;
        }

        if (offset > 0) {
            if (offset % G711_FRAME_SIZE == 0) {
                // offset 是上一个 RTP 包剩余的完整音频帧
                while (offset >= G711_FRAME_SIZE) {
                    _ring_buffer.read(frame_buffer.data(), G711_FRAME_SIZE);
                    _audio_callback(frame_buffer.data(), G711_FRAME_SIZE);

                    offset -= G711_FRAME_SIZE;
                    _frame_count.fetch_add(1, std::memory_order_relaxed);
                }
            } else {
                // 非 160 整数倍：丢包/重连/错位/误匹配产生的垃圾，直接丢弃
                Logger::tag(LOG_TAG).w_fmt("丢弃错位音频数据: %zu 字节", offset);
                _ring_buffer.discard(offset);
            }
        }

        // 跳过 03 2c（2字节）+ RTP头（12字节）
        if (_ring_buffer.readable_size() < 14) {
            break;
        }
        _ring_buffer.discard(14);

        // 读取160字节音频
        if (_ring_buffer.readable_size() < G711_FRAME_SIZE) {
            break;
        }

        size_t read_bytes = _ring_buffer.read(frame_buffer.data(), G711_FRAME_SIZE);

        if (read_bytes == G711_FRAME_SIZE) {
            _audio_callback(frame_buffer.data(), G711_FRAME_SIZE);

            // 处理完一个音频帧，更新计数器
            _frame_count.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

void AudioReceiver::close_socket() {
    const int fd = _receive_socket_fd.exchange(-1);
    if (fd >= 0) {
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }
}

void AudioReceiver::stop() {
    const bool had_thread = _is_thread_running.exchange(false);

    // 先关闭 socket 唤醒阻塞的 recv；线程未启动时也要释放已创建的 fd
    close_socket();

    if (had_thread && _receive_thread_ptr) {
        if (_receive_thread_ptr->joinable()) {
            _receive_thread_ptr->join();
        }
        _receive_thread_ptr.reset();
    }

    _is_connecting = false;
    _connected_callback = { };
    _error_callback = { };
    _ring_buffer.clear();
    _frame_count = 0;

    if (had_thread) {
        Logger::tag(LOG_TAG).i("接收线程已停止");
    }
}