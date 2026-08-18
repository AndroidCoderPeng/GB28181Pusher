//
// Created by Administrator on 2026/8/16.
//

#ifndef GB28181PUSHER_EVENT_OBSERVER_HPP
#define GB28181PUSHER_EVENT_OBSERVER_HPP

#include <string>

class EventObserver {
public:
    virtual ~EventObserver() = default;

    virtual void on_login_success() = 0;

    virtual void on_logout_success() = 0;

    virtual void on_event_error(int code, const std::string &message) = 0;
};


#endif //GB28181PUSHER_EVENT_OBSERVER_HPP
