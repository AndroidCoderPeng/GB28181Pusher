//
// Created by pengx on 2026/08/18.
//
// event_scheduler.hpp
// SIP 事件调度器。替代 eXosip 内部定时器。
// 只跑一个后台线程，统一调度：事务超时(once)、心跳(periodic)、延迟清理(once) 等 SIP 事件。
// 所有"到点执行某段代码"的需求都走这里，避免多处各起线程。
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_EVENT_SCHEDULER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_EVENT_SCHEDULER_HPP_

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

class EventScheduler {
public:
    using Task = std::function<void()>;
    using EventId = uint64_t;   // 被调度事件的标识（取消用）

    EventScheduler();
    ~EventScheduler();

    // 启动后台调度线程（可重复调用，幂等）
    void start();
    // 停止并 join；尚未执行的 pending 事件不再触发
    void stop();

    // 一次性：delay_ms 后执行 task，返回 id 可用于 cancel
    // 用途：事务超时重发、延迟清理等
    EventId schedule_once(int64_t delay_ms, Task task);

    // 周期性：每 interval_ms 执行一次 task，返回 id 可用于 cancel
    // 用途：心跳保活（替代原 HeartbeatManager）
    EventId schedule_periodic(int64_t interval_ms, Task task);

    // 取消指定事件（once 未触发 / periodic 永久停止）
    void cancel(EventId id);

    bool is_running() const;

private:
    struct Entry {
        EventId id;
        std::chrono::steady_clock::time_point expire_at;
        int64_t interval_ms;   // <=0 表示一次性
        Task task;
    };

    void scheduler_loop();
    // 持锁取出当前已到期事件（拷贝出来，避免持锁执行 task）
    void collect_due_events(std::vector<Entry> &due);

    std::atomic<bool> _running{false};
    std::thread _thread;

    std::mutex _mutex;
    std::condition_variable _cv;
    std::multimap<std::chrono::steady_clock::time_point, Entry> _heap;
    std::set<EventId> _cancelled_ids;
    std::atomic<EventId> _id_seed{1};
};

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_EVENT_SCHEDULER_HPP_
