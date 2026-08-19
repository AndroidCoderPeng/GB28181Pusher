//
// Created by pengx on 2026/08/18.
//
// transport.hpp
// 自研 SIP 传输层（仅 TCP，设备主动连接平台模式）。
// 替代 eXosip_listen_addr + eXosip 内部网络线程。
// 设计目标：所有 socket 收发都运行在自己可 join 的线程里，断网时 recv/send 失败即安全退出，绝不越界访问已释放资源。
// 本类不负责重连，重连由上层 SipManager 驱动。
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSPORT_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSPORT_HPP_

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

class Transport {
public:
    // 收到完整 SIP 报文（以空行 \r\n\r\n 为界切分）时回调给上层 EventLoop
    using RecvCallback = std::function<void(const std::string &raw)>;

    Transport() = default;
    ~Transport();

    /**
     * 以"设备主动连接平台"模式打开传输（唯一模式，移动端 NAT 推荐）。
     * @param serverIp   平台 SIP 服务器 IP（来自 SipParameter.serverHost）
     * @param serverPort 平台 SIP 端口（来自 SipParameter.serverPort）
     * @return true=连接成功
     * 说明：所有 SIP 信令（注册/MESSAGE/INVITE/响应）都走这一条长连接。连接目标仅用入参，本类不缓存，重连由上层重新传入。
     */
    bool connect_to_server(const std::string &serverIp, int serverPort);

    /**
     * 发送原始 SIP 报文（已序列化好的字符串）。
     * @return true=已提交发送；socket 未就绪或发送失败返回 false 并标记 disconnected。
     */
    bool send(const std::string &data);

    /**
     * 设置接收回调。必须在 start_recv() 之前设置。
     */
    void set_recv_callback(RecvCallback cb);

    /**
     * 启动接收线程（内部循环 recv）。
     */
    void start_recv();

    /**
     * 优雅关闭：停止线程 -> join -> close socket -> 标记 disconnected。可重复调用，幂等。
     */
    void close();

    /**
     * 当前是否处于已连接且收发线程运行中。
     */
    bool is_connected() const;

    /**
     * 注册断连通知回调（供上层触发重连/注销逻辑）。
     */
    void set_disconnect_callback(std::function<void()> cb);

private:
    static constexpr size_t MAX_SIP_MESSAGE_SIZE = 1024 * 1024;

    std::atomic<bool> _running{false};
    std::atomic<bool> _connected{false};

    int _fd = -1; // 到服务器的 TCP 连接 fd（唯一）

    std::thread _recv_thread;
    mutable std::mutex _send_mutex; // 保护 _fd 的发送临界区
    mutable std::mutex _state_mutex;
    mutable std::mutex _callback_mutex;

    RecvCallback _recv_cb;
    std::function<void()> _disconnect_cb;

    // 接收缓冲：SIP 用 \r\n\r\n 切分消息，需累积缓冲再切分
    std::string _recv_buffer;

    bool do_send_locked(const std::string &data);

    void recv_loop();

    void split_and_dispatch();

    void notify_disconnect();

    RecvCallback get_recv_callback() const;

    std::function<void()> get_disconnect_callback() const;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSPORT_HPP_
