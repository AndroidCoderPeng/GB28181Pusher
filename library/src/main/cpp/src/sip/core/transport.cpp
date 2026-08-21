//
// Created by pengx on 2026/08/18.
//

#include "transport.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "src/logger.hpp"

#define LOG_TAG "JNI-Transport"

static long parse_content_length(const std::string &header_block) {
    std::size_t line_begin = 0;

    while (line_begin < header_block.size()) {
        const std::size_t line_end = header_block.find("\r\n", line_begin);

        const std::size_t actual_end = line_end == std::string::npos
                                       ? header_block.size() : line_end;
        const std::string line = header_block.substr(line_begin, actual_end - line_begin);
        const std::size_t colon = line.find(':');

        if (colon != std::string::npos) {
            std::string name = line.substr(0, colon);
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char character) {
                return static_cast<char>(std::tolower(character));
            });

            if (name == "content-length" || name == "l") {
                std::string value = line.substr(colon + 1);
                const std::size_t first = value.find_first_not_of(" \t");

                if (first == std::string::npos) {
                    return -1;
                }

                const std::size_t last = value.find_last_not_of(" \t");
                value = value.substr(first, last - first + 1);
                if (value.empty()) {
                    return -1;
                }

                try {
                    std::size_t parsed_size = 0;
                    const long result = std::stol(value, &parsed_size, 10);
                    if (parsed_size != value.size() || result < 0) {
                        return -1;
                    }
                    return result;
                } catch (...) {
                    return -1;
                }
            }
        }

        if (line_end == std::string::npos) {
            break;
        }

        line_begin = line_end + 2;
    }
    return 0;
}

Transport::~Transport() {
    close();
}

bool Transport::connect_to_server(const std::string &serverIp, int serverPort) {
    if (serverIp.empty() || serverPort <= 0 || serverPort > 65535) {
        return false;
    }

    close();

    std::lock_guard<std::mutex> lock(_socket_mutex);

    _fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (_fd < 0) {
        Logger::tag(LOG_TAG).e_fmt("创建 socket 失败: %s", strerror(errno));
        return false;
    }

    // 设置 SO_KEEPALIVE，辅助检测半开连接（NAT 失效）
    int keepalive = 1;
    ::setsockopt(_fd, SOL_SOCKET, SO_KEEPALIVE, &keepalive, sizeof(keepalive));

    sockaddr_in addr{ };
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(serverPort));
    if (::inet_pton(AF_INET, serverIp.c_str(), &addr.sin_addr) != 1) {
        Logger::tag(LOG_TAG).e_fmt("无效的服务器 IP: %s", serverIp.c_str());
        ::close(_fd);
        _fd = -1;
        return false;
    }

    if (::connect(_fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        Logger::tag(LOG_TAG).e_fmt("连接平台失败 %s:%d -> %s",
                                   serverIp.c_str(),
                                   serverPort,
                                   strerror(errno));
        ::close(_fd);
        _fd = -1;
        return false;
    }

    _connected.store(true);
    Logger::tag(LOG_TAG).d_fmt("已连接到平台 %s:%d (fd=%d)", serverIp.c_str(), serverPort, _fd);
    return true;
}

void Transport::set_recv_callback(Transport::RecvCallback cb) {
    std::lock_guard<std::mutex> lock(_callback_mutex);
    _recv_cb = std::move(cb);
}

Transport::RecvCallback Transport::get_recv_callback() {
    std::lock_guard<std::mutex> lock(_callback_mutex);
    return _recv_cb;
}

bool Transport::is_connected() {
    std::lock_guard<std::mutex> lock(_socket_mutex);
    return _connected.load() && _fd >= 0;
}

void Transport::set_disconnect_callback(DisconnectCallback cb) {
    std::lock_guard<std::mutex> lock(_callback_mutex);
    _disconnect_cb = std::move(cb);
}

Transport::DisconnectCallback Transport::get_disconnect_callback() {
    std::lock_guard<std::mutex> lock(_callback_mutex);
    return _disconnect_cb;
}

void Transport::close() {
    _running.store(false);

    int fd;
    {
        std::lock_guard<std::mutex> lock(_socket_mutex);
        fd = _fd;
    }
    if (fd >= 0) {
        // 不能持有 _socket_mutex 调用 shutdown，
        // 否则 recv_loop 可能无法完成当前 recv。
        ::shutdown(fd, SHUT_RDWR);
    }

    if (_recv_thread.joinable()) {
        if (std::this_thread::get_id() == _recv_thread.get_id()) {
            // 不能在线程自身执行 join。
            // recv_loop 会在当前 recv 返回后自行退出。
            Logger::tag(LOG_TAG).w("close 从 recv 线程调用，跳过 join");
            return;
        }
        _recv_thread.join();
    }

    {
        std::lock_guard<std::mutex> lock(_socket_mutex);
        if (_fd >= 0) {
            ::close(_fd);
            _fd = -1;
        }
        _connected.store(false);
    }

    _recv_buffer.clear();
    Logger::tag(LOG_TAG).i("Transport 已关闭");
}

void Transport::start_recv() {
    if (_running.load()) {
        Logger::tag(LOG_TAG).w("recv 线程已在运行");
        return;
    }

    if (_recv_thread.joinable()) {
        if (std::this_thread::get_id() == _recv_thread.get_id()) {
            Logger::tag(LOG_TAG).e("不能从接收线程自身重启");
            return;
        }
        _recv_thread.join();
    }

    {
        std::lock_guard<std::mutex> lock(_socket_mutex);
        if (_fd < 0 || !_connected.load()) {
            Logger::tag(LOG_TAG).e("socket 未连接");
            return;
        }
        _running.store(true);
    }

    _recv_thread = std::thread(&Transport::recv_loop, this);
    Logger::tag(LOG_TAG).i("recv 线程已启动");
}

bool Transport::send(const std::string &data) {
    if (data.empty()) {
        return false;
    }

    bool result = false;

    {
        std::lock_guard<std::mutex> lock(_socket_mutex);
        result = send_locked(data);
    }

    if (!result) {
        notify_disconnect();
    }

    return result;
}

void Transport::recv_loop() {
    Logger::tag(LOG_TAG).i("recv_loop 进入");
    char buf[4096];

    while (_running.load()) {
        int fd;
        {
            std::lock_guard<std::mutex> lock(_socket_mutex);
            fd = _fd;
        }

        if (fd < 0) {
            break;
        }

        ssize_t received = ::recv(fd, buf, sizeof(buf), 0);
        if (received > 0) {
            _recv_buffer.append(buf, static_cast<size_t>(received));
            if (_recv_buffer.size() > MAX_SIP_MESSAGE_SIZE) {
                Logger::tag(LOG_TAG).e("SIP 报文超过最大允许长度");
                _running.store(false);
                _connected.store(false);
                notify_disconnect();
                break;
            }
            // 循环切分出所有完整消息，直到缓冲里不再有完整的一条
            split_and_dispatch();
            continue;
        }

        if (received < 0 && errno == EINTR) {
            // 被信号打断，重试
            continue;
        }

        if (received < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        }

        if (received == 0) {
            Logger::tag(LOG_TAG).w("对端关闭连接");
        } else {
            Logger::tag(LOG_TAG).e_fmt("recv 错误: %s", strerror(errno));
        }

        _connected.store(false);
        _running.store(false);
        notify_disconnect();
        break;
    }

    _running.store(false);
    _connected.store(false);
    Logger::tag(LOG_TAG).i("recv_loop 退出");
}

void Transport::split_and_dispatch() {
    // 反复查找 "\r\n\r\n" —— 这是 SIP header 与 body 的分界
    while (true) {
        const std::size_t separator = _recv_buffer.find("\r\n\r\n");
        if (separator == std::string::npos) {
            return;
        }

        const std::string header_block = _recv_buffer.substr(0, separator);
        const long body_length = parse_content_length(header_block);
        if (body_length < 0) {
            Logger::tag(LOG_TAG).e("Content-Length 格式错误");
            _recv_buffer.clear();
            notify_disconnect();
            return;
        }

        const std::size_t header_size = separator + 4;
        if (static_cast<std::size_t>(body_length) > MAX_SIP_MESSAGE_SIZE
                || header_size > MAX_SIP_MESSAGE_SIZE - static_cast<std::size_t>(body_length)) {
            Logger::tag(LOG_TAG).e("SIP 报文长度超过限制");

            _recv_buffer.clear();
            _running.store(false);
            _connected.store(false);
            notify_disconnect();
            return;
        }

        const std::size_t message_size = header_size + static_cast<std::size_t>(body_length);
        if (_recv_buffer.size() < message_size) {
            return;
        }

        const std::string message = _recv_buffer.substr(0, message_size);
        _recv_buffer.erase(0, message_size);

        Logger::tag(LOG_TAG).i("收到完整 SIP 报文");
        Logger::tag(LOG_TAG).d_box().add_block(message).print();

        RecvCallback callback = get_recv_callback();
        if (callback) {
            callback(message);
        }
    }
}

void Transport::notify_disconnect() {
    DisconnectCallback callback = get_disconnect_callback();
    if (callback) {
        callback();
    }
}

bool Transport::send_locked(const std::string &data) {
    if (_fd < 0 || !_connected.load()) {
        Logger::tag(LOG_TAG).w("socket 未就绪，丢弃发送");
        return false;
    }

    std::size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t written = ::send(_fd,
                                       data.data() + offset,
                                       data.size() - offset,
                                       MSG_NOSIGNAL);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }

            Logger::tag(LOG_TAG).e_fmt("send 失败: %s", strerror(errno));
            _connected.store(false);
            return false;
        }

        if (written == 0) {
            _connected.store(false);
            return false;
        }

        offset += static_cast<std::size_t>(written);
    }
    return true;
}