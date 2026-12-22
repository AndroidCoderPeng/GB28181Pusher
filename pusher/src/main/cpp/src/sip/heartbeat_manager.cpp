//
// Created by pengx on 2026/3/6.
//

#include "heartbeat_manager.hpp"

#include <chrono>
#include <thread>

#include "src/common/logger.hpp"

#define LOG_TAG "JNI-HeartbeatManager"

HeartbeatManager::HeartbeatManager(const int interval) : _interval_seconds(interval) {
    Logger::tag(LOG_TAG).i("HeartbeatManager created");
}

void HeartbeatManager::set_callback(HeartbeatSendCallback callback) {
    std::lock_guard<std::mutex> lock(_callback_mutex);
    _callback = std::move(callback);
}

void HeartbeatManager::run_loop() {
    int heartbeat_count = 0;
    while (keep_running()) {
        // ============ 分段睡眠，便于快速响应停止信号 ============
        for (int i = 0; i < _interval_seconds * 10 && keep_running(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        // ============ 睡眠结束后再次检查停止标志 ============
        if (!keep_running()) {
            Logger::tag(LOG_TAG).i("检测到停止信号，退出心跳循环");
            break;
        }

        // ============ 发送心跳 ============
        heartbeat_count++;
        Logger::tag(LOG_TAG).d_fmt("发送第 %d 次心跳", heartbeat_count);

        // 加锁拷贝回调快照，避免与 set_callback 并发读写 std::function 产生竞态
        HeartbeatSendCallback callback;
        {
            std::lock_guard<std::mutex> lock(_callback_mutex);
            callback = _callback;
        }
        if (callback) {
            callback();
        }
    }
    Logger::tag(LOG_TAG).d_box()
            .add("心跳线程正常退出")
            .add_fmt("共发送心跳: %d 次", heartbeat_count)
            .print();
}