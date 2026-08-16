//
// Created by pengx on 2026/3/9.
//

#ifndef GB28181PUSHER_REGISTER_MANAGER_HPP
#define GB28181PUSHER_REGISTER_MANAGER_HPP

#include <functional>
#include <mutex>

#include "src/logger.hpp"
#include "sip_context.hpp"
#include "src/global_definition.hpp"

#define REGISTER_EXPIRED_TIME 7200 // 注册有效期

class RegisterManager {
public:
    using StateCallback = std::function<void(int error_code)>;

    explicit RegisterManager(SipContext *context);

    void setStateCallback(StateCallback callback);

    // 注册
    void startRegistration();

    // 处理401/407认证
    void handleAuthentication();

    // 注销（expires=0）
    void stopRegistration();

    bool isRegistered() const {
        return _state == RegisterState::SUCCESS;
    }

    void setState(RegisterState new_state);

    RegisterState getState() const { return _state; }

    std::string toStateString(RegisterState state);

    int getRegisterId() const { return _register_id; }

private:
    Logger _logger;
    SipContext *_sip_context_ptr;

    std::atomic<int> _register_id{-1};
    std::atomic<RegisterState> _state{RegisterState::IDLE};
    std::atomic<bool> _is_registering{false};
    std::mutex _mutex;

    StateCallback _state_callback;

    void send_register_request(uint16_t expires);

    void exchange_state(RegisterState new_state, const int error_code = 0);
};


#endif //GB28181PUSHER_REGISTER_MANAGER_HPP
