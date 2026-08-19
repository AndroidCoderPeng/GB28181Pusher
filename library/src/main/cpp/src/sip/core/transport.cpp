//
// Created by pengx on 2026/08/18.
//

#include "transport.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "src/logger.hpp"

#define LOG_TAG "JNI-Transport"

// 解析 SIP 头段里的 Content-Length 值，返回 body 字节数；无此头则返回 0
static long parse_content_length(const std::string &header_block) {
    size_t p = header_block.find("Content-Length:");
    if (p == std::string::npos) {
        p = header_block.find("Content-length:");
    }
    if (p == std::string::npos) {
        return 0;
    }

    size_t s = header_block.find(':', p) + 1;
    size_t e = header_block.find("\r\n", s);
    if (e == std::string::npos) {
        return 0;
    }

    std::string v = header_block.substr(s, e - s);
    v.erase(0, v.find_first_not_of(" \t\r\n"));
    v.erase(v.find_last_not_of(" \t\r\n") + 1);
    if (v.empty()) {
        return 0;
    }
    try {
        return std::stol(v);
    } catch (...) {
        return -1;
    }
}

Transport::~Transport() {
    close();
}

bool Transport::connect_to_server(const std::string &serverIp, int serverPort) {
    if (_connected.load()) {
        Logger::tag(LOG_TAG).w("已经处于连接状态，先 close 再重连");
        return true;
    }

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

    _connected = true;
    Logger::tag(LOG_TAG).d_fmt("已连接到平台 %s:%d (fd=%d)", serverIp.c_str(), serverPort, _fd);
    return true;
}

void Transport::set_recv_callback(Transport::RecvCallback cb) {
    std::lock_guard<std::mutex> lock(_callback_mutex);
    _recv_cb = std::move(cb);
}

Transport::RecvCallback Transport::get_recv_callback() const {
    std::lock_guard<std::mutex> lock(_callback_mutex);
    return _recv_cb;
}

bool Transport::is_connected() const {
    std::lock_guard<std::mutex> lock(_state_mutex);
    return _connected.load() && _fd >= 0;
}

void Transport::set_disconnect_callback(std::function<void()> cb) {
    std::lock_guard<std::mutex> lock(_callback_mutex);
    _disconnect_cb = std::move(cb);
}

std::function<void()> Transport::get_disconnect_callback() const {
    std::lock_guard<std::mutex> lock(_callback_mutex);
    return _disconnect_cb;
}

void Transport::close() {
    _running = false;   // 先让 recv_loop 退出

    {
        std::lock_guard<std::mutex> lock(_send_mutex);
        if (_fd >= 0) {
            ::shutdown(_fd, SHUT_RDWR);
        }
    }

    if (_recv_thread.joinable()) {
        if (std::this_thread::get_id() == _recv_thread.get_id()) {
            Logger::tag(LOG_TAG).e("禁止在 recv 线程内部销毁 Transport");
            return;
        }

        _recv_thread.join();
    }

    {
        std::lock_guard<std::mutex> lock(_state_mutex);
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

    {
        std::lock_guard<std::mutex> lock(_state_mutex);
        if (_fd < 0 || !_connected.load()) {
            Logger::tag(LOG_TAG).e("未打开任何 socket，无法启动 recv");
            return;
        }
    }

    _running = true;
    _recv_thread = std::thread(&Transport::recv_loop, this);
    Logger::tag(LOG_TAG).i("recv 线程已启动");
}

bool Transport::send(const std::string &data) {
    bool failed = false;

    {
        std::lock_guard<std::mutex> lock(_send_mutex);
        failed = !do_send_locked(data);
    }

    if (failed) {
        notify_disconnect();
        return false;
    }

    return true;
}

bool Transport::do_send_locked(const std::string &data) {
    if (_fd < 0 || !_connected.load()) {
        Logger::tag(LOG_TAG).w("socket 未就绪，丢弃发送");
        return false;
    }

    size_t total = 0;
    while (total < data.size()) {
        ssize_t n = ::send(_fd, data.data() + total, data.size() - total, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                // 被信号中断，重试
                continue;
            }
            Logger::tag(LOG_TAG).e_fmt("send 失败: %s", strerror(errno));
            _connected.store(false);
            return false;
        }

        if (n == 0) {
            _connected.store(false);
            return false;
        }

        total += static_cast<size_t>(n);
    }
    return true;
}

void Transport::recv_loop() {
    Logger::tag(LOG_TAG).i("recv_loop 进入");
    char buf[4096];

    while (_running.load()) {
        int fd;
        {
            std::lock_guard<std::mutex> lock(_state_mutex);
            fd = _fd;
        }

        if (fd < 0) {
            break;
        }

        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n > 0) {
            _recv_buffer.append(buf, static_cast<size_t>(n));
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

        if (n < 0 && errno == EINTR) {
            // 被信号打断，重试
            continue;
        }

        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        }

        if (n == 0) {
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
    size_t pos;
    // 反复查找 "\r\n\r\n" —— 这是 SIP header 与 body 的分界
    while ((pos = _recv_buffer.find("\r\n\r\n")) != std::string::npos) {
        std::string header_block = _recv_buffer.substr(0, pos);
        long body_len = parse_content_length(header_block);

        if (body_len < 0) {
            Logger::tag(LOG_TAG).e("Content-Length 格式错误");
            _recv_buffer.clear();
            return;
        }

        if (body_len == 0) {
            _recv_buffer.erase(0, pos + 4);

            RecvCallback callback = get_recv_callback();
            if (callback) {
                callback(header_block + "\r\n\r\n");
            }
            continue;
        }

        // 有 body：还需确认缓冲里 body 是否收齐
        if (_recv_buffer.size() < pos + 4 + static_cast<size_t>(body_len)) {
            // body 未收全，等下次 recv 再切
            break;
        }

        // 收齐：拼出完整 SIP 消息（header 段 + 空行 + body）
        std::string full_sip_msg = header_block + "\r\n\r\n"
                + _recv_buffer.substr(pos + 4, static_cast<size_t>(body_len));
        _recv_buffer.erase(0, pos + 4 + static_cast<size_t>(body_len));

        RecvCallback callback = get_recv_callback();
        if (callback) {
            callback(full_sip_msg);
        }
    }
}

void Transport::notify_disconnect() {
    std::function<void()> callback;

    {
        std::lock_guard<std::mutex> lock(_callback_mutex);
        callback = _disconnect_cb;
        _disconnect_cb = nullptr;
    }

    if (callback) {
        callback();
    }
}