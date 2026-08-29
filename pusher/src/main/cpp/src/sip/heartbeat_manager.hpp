//
// Created by pengx on 2026/3/6.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HEARTBEAT_MANAGER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HEARTBEAT_MANAGER_HPP_

#include <functional>
#include <mutex>

#include "src/sip/utils/worker_thread.hpp"

class HeartbeatManager : public WorkerThread {
public:
    explicit HeartbeatManager(int interval = 60);

    ~HeartbeatManager() override = default;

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

protected:
    /**
     * 心跳线程主循环体（由 WorkerThread 调用）
     */
    void run_loop() override;

private:
    const int _interval_seconds;

    // 心跳发送回调
    HeartbeatSendCallback _callback;
    std::mutex _callback_mutex;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HEARTBEAT_MANAGER_HPP_
