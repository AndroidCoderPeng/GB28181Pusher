//
// Created by pengx on 2026/08/18.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSPORT_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSPORT_HPP_

#include <atomic>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

class Transport {
public:
    using RecvCallback = std::function<void(const std::string &raw)>;
    using DisconnectCallback = std::function<void()>;

    Transport() = default;
    ~Transport();

    /**
     * 设备主动连接 SIP 平台。
     *
     * 当前仅支持 IPv4 TCP。
     *
     * @param serverIp   平台 IP 地址
     * @param serverPort 平台 TCP 端口
     * @return true 连接成功，false 连接失败
     */
    bool connect_to_server(const std::string &serverIp, int serverPort);

    /**
     * 发送完整 SIP 报文。
     *
     * 函数内部保证同一时刻只有一个线程发送，
     * 并处理 TCP partial write。
     */
    bool send(const std::string &data);

    /**
     * 设置接收回调。
     *
     * 回调接收完整 SIP 报文，不接收半包。
     */
    void set_recv_callback(RecvCallback cb);

    /**
     * 启动接收线程。
     *
     * 如果之前的接收线程已经退出但 thread 对象仍为 joinable，
     * 会先回收旧线程，再创建新线程。
     */
    void start_recv();

    /**
     * 停止接收线程并关闭 socket。
     *
     * 可以重复调用。
     */
    void close();

    /**
     * 返回当前 socket 是否已经连接。
     */
    bool is_connected();

    /**
     * 设置断连回调。
     *
     * 断连回调最多触发一次，下一次连接成功后重新设置。
     */
    void set_disconnect_callback(DisconnectCallback cb);

private:
    static constexpr size_t MAX_SIP_MESSAGE_SIZE = 1024 * 1024U;

    std::atomic<bool> _running{false};
    std::atomic<bool> _connected{false};

    // 只能通过 _socket_mutex 访问
    int _fd = -1;

    std::thread _recv_thread;

    // 统一保护 socket fd 的创建、发送、shutdown、close 和读取
    std::mutex _socket_mutex;

    // 保护两个回调对象
    std::mutex _callback_mutex;

    RecvCallback _recv_cb;
    DisconnectCallback _disconnect_cb;

    // 只由 recv_loop 所在线程访问。close() 会在 join 完成后清空。
    std::string _recv_buffer;

    void recv_loop();

    void split_and_dispatch();

    void notify_disconnect();

    bool send_locked(const std::string &data);

    RecvCallback get_recv_callback();

    DisconnectCallback get_disconnect_callback();
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSPORT_HPP_
