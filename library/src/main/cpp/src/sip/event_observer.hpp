//
// Created by Administrator on 2026/8/16.
//

#ifndef GB28181PUSHER_EVENT_OBSERVER_HPP
#define GB28181PUSHER_EVENT_OBSERVER_HPP

#include <string>

class EventObserver {
public:
    virtual ~EventObserver() = default;

    virtual void onLoginSuccess() = 0;

    virtual void onLogoutSuccess() = 0;

    virtual void onEventError(int code, const std::string &message) = 0;
};


#endif //GB28181PUSHER_EVENT_OBSERVER_HPP
