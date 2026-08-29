//
// Created on 2026/8/29.
//
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_WORKER_THREAD_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_WORKER_THREAD_HPP_

#include <atomic>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>

class WorkerThread {
public:
    WorkerThread() = default;

    WorkerThread(const WorkerThread &) = delete;

    WorkerThread &operator=(const WorkerThread &) = delete;

    virtual ~WorkerThread() {
        stop();
    }

    /**
     * 启动工作线程。
     * @return true=启动成功, false=已运行或线程创建失败
     */
    bool start();

    /**
     * 停止工作线程并等待其退出。
     */
    void stop();

    bool is_running() const;

protected:
    bool keep_running() const;

    /**
     * 派生类实现的线程主循环体。
     */
    virtual void run_loop() = 0;

private:
    std::atomic<bool> _is_running{false};
    std::unique_ptr<std::thread> _thread_ptr;
    std::mutex _mutex;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_WORKER_THREAD_HPP_
