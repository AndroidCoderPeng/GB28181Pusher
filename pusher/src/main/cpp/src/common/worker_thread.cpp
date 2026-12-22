//
// Created by Administrator on 2026/8/29.
//

#include "worker_thread.hpp"

#include "src/common/logger.hpp"

#define LOG_TAG "JNI-WorkerThread"

bool WorkerThread::start() {
    std::lock_guard<std::mutex> lock(_mutex);

    if (_is_running.load()) {
        return false;
    }
    if (_thread_ptr && _thread_ptr->joinable()) {
        return false;
    }

    _is_running = true;
    try {
        _thread_ptr = std::make_unique<std::thread>(&WorkerThread::run_loop, this);
    } catch (const std::exception &) {
        _is_running = false;
        return false;
    }
    Logger::tag(LOG_TAG).i("WorkerThread started");
    return true;
}

void WorkerThread::stop() {
    std::unique_ptr<std::thread> thread_to_join;

    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (!_is_running.load()) {
            return;
        }
        _is_running = false;
        // 取走线程对象，稍后在锁外 join，避免与工作线程竞争 _mutex 导致死锁
        thread_to_join = std::move(_thread_ptr);
    }

    if (thread_to_join && thread_to_join->joinable()) {
        if (thread_to_join->get_id() == std::this_thread::get_id()) {
            // 工作线程内部调用 stop：不能自 join，detach 后继续退出
            Logger::tag(LOG_TAG).w("WorkerThread::stop() 在当前工作线程内调用，跳过 join");
            thread_to_join->detach();
        } else {
            thread_to_join->join();
        }
    }
    Logger::tag(LOG_TAG).i("WorkerThread stopped");
}

bool WorkerThread::is_running() const {
    return _is_running.load();
}

bool WorkerThread::keep_running() const {
    return is_running();
}