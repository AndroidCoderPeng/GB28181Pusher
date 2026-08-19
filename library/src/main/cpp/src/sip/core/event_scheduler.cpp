//
// Created by pengx on 2026/08/18.
//

#include "event_scheduler.hpp"

#include <exception>
#include <utility>

#include "src/logger.hpp"

#define LOG_TAG "JNI-EventScheduler"

EventScheduler::EventScheduler() = default;

EventScheduler::~EventScheduler() {
    stop();
}

void EventScheduler::start() {
    std::thread old_thread;

    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_running.load()) {
            return;
        }

        // 旧线程可能已经退出，但 std::thread 仍然是 joinable。
        // 必须在释放 mutex 后 join，避免和旧线程形成锁等待。
        if (_thread.joinable()) {
            if (std::this_thread::get_id() == _thread.get_id()) {
                Logger::tag(LOG_TAG).e("不能从调度线程自身重新启动");
                return;
            }
            old_thread = std::move(_thread);
        }
        _cancelled_ids.clear();
        _running.store(true);
    }

    if (old_thread.joinable()) {
        old_thread.join();
    }

    {
        std::lock_guard<std::mutex> lock(_mutex);

        // stop() 可能在 join 期间被其他线程调用。
        if (!_running.load()) {
            return;
        }
        _thread = std::thread(&EventScheduler::scheduler_loop, this);
    }
    Logger::tag(LOG_TAG).i("EventScheduler started");
}

void EventScheduler::stop() {
    std::thread thread_to_join;

    {
        std::lock_guard<std::mutex> lock(_mutex);

        _running.store(false);
        // 停止时清除所有尚未执行的任务。
        _heap.clear();
        _cancelled_ids.clear();
        _cv.notify_all();

        if (_thread.joinable()) {
            if (std::this_thread::get_id() == _thread.get_id()) {
                Logger::tag(LOG_TAG).e("不能从调度线程自身 join");
                return;
            }

            thread_to_join = std::move(_thread);
        }
    }

    if (thread_to_join.joinable()) {
        thread_to_join.join();
    }

    Logger::tag(LOG_TAG).i("EventScheduler stopped");
}

EventScheduler::EventId EventScheduler::schedule_once(int64_t delay_ms, Task task) {
    if (delay_ms < 0 || !task) {
        return 0;
    }

    EventId id = _id_seed.fetch_add(1);
    auto expire = std::chrono::steady_clock::now() + std::chrono::milliseconds(delay_ms);

    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (!_running.load()) {
            return 0;
        }
        _heap.emplace(expire, Entry{id, expire, 0, std::move(task)});
    }

    _cv.notify_one();   // 可能成为最近到期项，唤醒重算等待
    return id;
}

EventScheduler::EventId EventScheduler::schedule_periodic(int64_t interval_ms, Task task) {
    if (interval_ms <= 0 || !task) {
        return 0;
    }
    EventId id = _id_seed.fetch_add(1);
    auto expire = std::chrono::steady_clock::now() + std::chrono::milliseconds(interval_ms);

    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (!_running.load()) {
            return 0;
        }
        _heap.emplace(expire, Entry{id, expire, interval_ms, std::move(task)});
    }

    _cv.notify_one();
    return id;
}

void EventScheduler::cancel(EventScheduler::EventId id) {
    if (id == 0) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(_mutex);
        _cancelled_ids.insert(id);
        for (auto iterator = _heap.begin(); iterator != _heap.end();) {
            if (iterator->second.id == id) {
                iterator = _heap.erase(iterator);
            } else {
                ++iterator;
            }
        }
    }

    _cv.notify_one();
}

bool EventScheduler::is_running() const {
    return _running.load();
}

bool EventScheduler::is_cancelled_locked(EventScheduler::EventId id) const {
    return _cancelled_ids.find(id) != _cancelled_ids.end();
}

void EventScheduler::collect_due_events(std::vector<Entry> &due_events) {
    auto now = std::chrono::steady_clock::now();
    for (auto iterator = _heap.begin();
         iterator != _heap.end() && iterator->first <= now;) {
        due_events.emplace_back(std::move(iterator->second));
        iterator = _heap.erase(iterator);
    }
}

void EventScheduler::scheduler_loop() {
    while (true) {
        std::vector<Entry> due_events;

        {
            std::unique_lock<std::mutex> lock(_mutex);
            if (!_running.load()) {
                break;
            }
            if (_heap.empty()) {
                _cv.wait(lock, [this]() {
                    return !_running.load() || !_heap.empty();
                });
                continue;   // 重新进入循环取任务
            }

            const auto next_expire = _heap.begin()->first;
            _cv.wait_until(lock, next_expire);
            if (!_running.load()) {
                break;
            }

            collect_due_events(due_events);
        }

        // 持锁外执行任务，避免死锁/长任务阻塞调度器
        for (auto &entry : due_events) {
            if (entry.task) {
                try {
                    entry.task();
                } catch (const std::exception &exception) {
                    Logger::tag(LOG_TAG).e_fmt("调度任务异常: %s", exception.what());
                } catch (...) {
                    Logger::tag(LOG_TAG).e("调度任务抛出未知异常");
                }
            }

            if (entry.interval_ms <= 0 || !_running.load()) {
                continue;
            }

            const auto next_expire = std::chrono::steady_clock::now()
                    + std::chrono::milliseconds(entry.interval_ms);

            {
                std::lock_guard<std::mutex> lock(_mutex);
                if (!_running.load() || is_cancelled_locked(entry.id)) {
                    continue;
                }
                _heap.emplace(next_expire,
                              Entry{entry.id, next_expire, entry.interval_ms,
                                    std::move(entry.task)});
            }

            _cv.notify_one();
        }
    }
    Logger::tag(LOG_TAG).i("EventScheduler 线程退出");
}