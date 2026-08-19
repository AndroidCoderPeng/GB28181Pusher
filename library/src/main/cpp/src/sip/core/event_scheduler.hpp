//
// Created by pengx on 2026/08/18.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_EVENT_SCHEDULER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_EVENT_SCHEDULER_HPP_

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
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

    EventScheduler(const EventScheduler &) = delete;
    EventScheduler &operator=(const EventScheduler &) = delete;

    /**
     * 启动调度线程。
     *
     * 可重复调用。
     * 如果旧线程已经退出但仍为 joinable，会先回收旧线程。
     */
    void start();

    /**
     * 停止调度线程并等待退出。
     *
     * 尚未执行的任务不会继续执行。
     */
    void stop();

    /**
     * 延迟执行一次任务。
     *
     * @param delay_ms 延迟毫秒数，不能小于 0
     * @param task     要执行的任务
     * @return 非 0 事件 ID；参数无效时返回 0
     */
    EventId schedule_once(std::int64_t delay_ms, Task task);

    /**
     * 周期执行任务。
     *
     * @param interval_ms 执行间隔，必须大于 0
     * @param task        要执行的任务
     * @return 非 0 事件 ID；参数无效时返回 0
     */
    EventId schedule_periodic(std::int64_t interval_ms, Task task);

    /**
     * 取消任务。
     *
     * 已经开始执行的任务无法中断，
     * 但周期任务执行结束后不会再次入队。
     */
    void cancel(EventId id);

    bool is_running() const;

private:
    struct Entry {
        EventId id;
        std::chrono::steady_clock::time_point expire_at;
        std::int64_t interval_ms = 0;
        Task task;
    };

    std::atomic<bool> _running{false};

    std::thread _thread;

    mutable std::mutex _mutex;
    std::condition_variable _cv;

    // multimap 允许多个任务拥有相同的到期时间。
    std::multimap<std::chrono::steady_clock::time_point, Entry> _heap;

    // 记录已经取消的任务，避免周期任务执行完后重新入队。
    std::set<EventId> _cancelled_ids;

    std::atomic<EventId> _id_seed{1};

    void scheduler_loop();

    void collect_due_events(std::vector<Entry> &due_events);

    bool is_cancelled_locked(EventId id) const;
};

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_EVENT_SCHEDULER_HPP_
