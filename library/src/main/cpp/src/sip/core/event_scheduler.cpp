//
// Created by pengx on 2026/08/18.
//

#include "event_scheduler.hpp"

#include "src/logger.hpp"

#define LOG_TAG "JNI-EventScheduler"

EventScheduler::EventScheduler() = default;

EventScheduler::~EventScheduler() {
    stop();
}

void EventScheduler::start() {
    std::lock_guard<std::mutex> lock(_mutex);

    if (_running.load()) {
        return;
    }

    if (_thread.joinable()) {
        if (std::this_thread::get_id() == _thread.get_id()) {
            Logger::tag(LOG_TAG).e("不能从调度线程自身重新启动");
            return;
        }
        _thread.join();
    }

    _running = true;
    _thread = std::thread(&EventScheduler::scheduler_loop, this);
    Logger::tag(LOG_TAG).i("EventScheduler started");
}

void EventScheduler::stop() {
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _running.store(false);
        _cv.notify_all();
    }

    if (_thread.joinable() && std::this_thread::get_id() != _thread.get_id()) {
        _thread.join();
    }

    Logger::tag(LOG_TAG).i("EventScheduler stopped");
}

EventScheduler::EventId EventScheduler::schedule_once(int64_t delay_ms, EventScheduler::Task task) {
    if (delay_ms < 0 || !task) {
        return 0;
    }
    EventId id = _id_seed.fetch_add(1);
    auto expire = std::chrono::steady_clock::now() + std::chrono::milliseconds(delay_ms);
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _heap.emplace(expire, Entry{id, expire, 0, std::move(task)});
    }
    _cv.notify_one();   // 可能成为最近到期项，唤醒重算等待
    return id;
}

EventScheduler::EventId EventScheduler::schedule_periodic(int64_t interval_ms,
                                                          EventScheduler::Task task) {
    if (interval_ms <= 0 || !task) {
        return 0;
    }
    EventId id = _id_seed.fetch_add(1);
    auto expire = std::chrono::steady_clock::now() + std::chrono::milliseconds(interval_ms);
    {
        std::lock_guard<std::mutex> lock(_mutex);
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
        for (auto it = _heap.begin(); it != _heap.end();) {
            if (it->second.id == id) {
                it = _heap.erase(it);
            } else {
                ++it;
            }
        }
    }

    _cv.notify_one();
}

bool EventScheduler::is_running() const {
    return _running.load();
}

void EventScheduler::collect_due_events(std::vector<Entry> &due) {
    auto now = std::chrono::steady_clock::now();
    for (auto it = _heap.begin(); it != _heap.end() && it->first <= now;) {
        Entry e = it->second;
        it = _heap.erase(it);
        due.push_back(std::move(e));
    }
}

void EventScheduler::scheduler_loop() {
    while (_running.load()) {
        std::vector<Entry> due;
        std::chrono::steady_clock::time_point wait_until;

        {
            std::unique_lock<std::mutex> lock(_mutex);
            if (_heap.empty()) {
                // 无任务：等到被 notify（新事件或 stop）
                _cv.wait(lock, [this]() {
                    return !_running.load() || !_heap.empty();
                });
                if (!_running.load()) {
                    break;
                }
                continue;   // 重新进入循环取任务
            }

            wait_until = _heap.begin()->first;
            _cv.wait_until(lock, wait_until);
            if (!_running.load()) {
                break;
            }
            collect_due_events(due);
        }

        // 持锁外执行任务，避免死锁/长任务阻塞调度器
        for (auto &e : due) {
            if (e.task) {
                try {
                    e.task();
                } catch (const std::exception &exception) {
                    Logger::tag(LOG_TAG).e_fmt("调度任务异常: %s", exception.what());
                } catch (...) {
                    Logger::tag(LOG_TAG).e("调度任务抛出未知异常");
                }
            }

            // 周期事件：重新入堆
            if (e.interval_ms > 0 && _running.load()) {
                auto next = std::chrono::steady_clock::now()
                        + std::chrono::milliseconds(e.interval_ms);
                std::lock_guard<std::mutex> lock(_mutex);
                if (_cancelled_ids.find(e.id) == _cancelled_ids.end()) {
                    _heap.emplace(next, Entry{e.id, next, e.interval_ms, std::move(e.task)});
                }
            }
        }
    }
}