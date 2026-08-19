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
    _recv_cb = std::move(cb);
}

bool Transport::is_connected() const {
    return _connected.load() && _fd >= 0;
}

void Transport::set_disconnect_callback(std::function<void()> cb) {
    _disconnect_cb = std::move(cb);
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
            _recv_thread.detach();
        } else {
            _recv_thread.join();
        }
    }

    {
        std::lock_guard<std::mutex> lock(_send_mutex);
        if (_fd >= 0) {
            ::close(_fd);
            _fd = -1;
        }
    }

    _connected.store(false);
    _recv_buffer.clear();
    Logger::tag(LOG_TAG).i("Transport 已关闭");
}

void Transport::start_recv() {
    if (_running.load()) {
        Logger::tag(LOG_TAG).w("recv 线程已在运行");
        return;
    }
    if (_fd < 0) {
        Logger::tag(LOG_TAG).e("未打开任何 socket，无法启动 recv");
        return;
    }
    _running = true;
    _recv_thread = std::thread(&Transport::recv_loop, this);
    Logger::tag(LOG_TAG).i("recv 线程已启动");
}

bool Transport::send(const std::string &data) {
    std::lock_guard<std::mutex> lock(_send_mutex);
    return do_send_locked(data);
}

bool Transport::do_send_locked(const std::string &data) {
    if (_fd < 0 || !_connected.load()) {
        Logger::tag(LOG_TAG).w("socket 未就绪，丢弃发送");
        return false;
    }
    size_t total = 0;
    while (total < data.size()) {
        // MSG_NOSIGNAL：避免对方关闭连接时本进程收到 SIGPIPE 崩溃
        ssize_t n = ::send(_fd, data.data() + total, data.size() - total, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                // 被信号中断，重试
                continue;
            }
            Logger::tag(LOG_TAG).e_fmt("send 失败: %s", strerror(errno));
            _connected = false;
            if (_disconnect_cb) {
                _disconnect_cb();
            }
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
        int fd = _fd;
        if (fd < 0) {
            Logger::tag(LOG_TAG).w("无可用 fd，recv_loop 退出");
            break;
        }

        ssize_t n = ::recv(fd, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            _recv_buffer.append(buf, static_cast<size_t>(n));
            // 循环切分出所有完整消息，直到缓冲里不再有完整的一条
            split_and_dispatch();
        } else if (n == 0) {
            // 对端正常关闭
            Logger::tag(LOG_TAG).w("对端关闭连接 (recv=0)");
            _connected = false;
            if (_disconnect_cb) {
                auto callback = _disconnect_cb;
                _disconnect_cb = nullptr;
                callback();
            }
            break;
        } else {
            if (errno == EINTR) {
                // 被信号打断，重试
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // 非阻塞才会到这；当前阻塞模式一般不会，保险处理
                continue;
            }
            Logger::tag(LOG_TAG).e_fmt("recv 错误: %s", strerror(errno));
            _connected = false;
            if (_disconnect_cb) {
                auto callback = _disconnect_cb;
                _disconnect_cb = nullptr;
                callback();
            }
            break;
        }
    }
    Logger::tag(LOG_TAG).i("recv_loop 退出");
}

void Transport::split_and_dispatch() {
    size_t pos;
    // 反复查找 "\r\n\r\n" —— 这是 SIP header 与 body 的分界
    while ((pos = _recv_buffer.find("\r\n\r\n")) != std::string::npos) {
        std::string header_block = _recv_buffer.substr(0, pos);
        long body_len = parse_content_length(header_block);

        if (body_len <= 0) {
            // 无 body：整条消息 = header 段 + 空行
            _recv_buffer.erase(0, pos + 4);
            if (_recv_cb) {
                _recv_cb(header_block + "\r\n\r\n");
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

        if (_recv_cb) {
            _recv_cb(full_sip_msg);
        }
    }
}