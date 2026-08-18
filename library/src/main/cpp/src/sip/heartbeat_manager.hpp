//
// Created by pengx on 2026/3/6.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HEARTBEAT_MANAGER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HEARTBEAT_MANAGER_HPP_

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

class HeartbeatManager {
public:
    /**
     * @param logger 日志记录器
     * @param interval 心跳间隔（秒）
     */
    explicit HeartbeatManager(int interval = 60);

    ~HeartbeatManager();

    /**
     * 心跳发送回调函数类型
     * @return true=发送成功, false=发送失败
     */
    using HeartbeatSendCallback = std::function<void()>;

    /**
     * 设置心跳发送回调
     * 必须在 start() 之前调用
     */
    void set_callback(HeartbeatSendCallback callback);

    /**
     * 启动心跳线程
     * @return true=启动成功, false=启动失败（可能已运行）
     */
    bool start();

    /**
     * 停止心跳线程
     * 会等待线程完全退出
     */
    void stop();

    /**
     * 检查心跳线程是否正在运行
     */
    bool is_running() const;

private:
    const int _interval_seconds;

    // 线程控制
    std::atomic<bool> _is_running{false};
    std::unique_ptr<std::thread> _thread_ptr;
    std::mutex _mutex;

    // 心跳发送回调
    HeartbeatSendCallback _callback;

    /**
     * 心跳线程主函数
     */
    void heartbeat_loop();
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HEARTBEAT_MANAGER_HPP_
