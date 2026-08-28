//
// Created by pengx on 2026/3/9.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_REGISTER_MANAGER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_REGISTER_MANAGER_HPP_

#include <functional>
#include <mutex>

#include "src/sip/sip_context.hpp"
#include "src/global_definition.hpp"

class RegisterManager {
public:
    using StateCallback = std::function<void(int error_code)>;

    explicit RegisterManager(SipContext *context);

    void set_state_callback(StateCallback callback);

    // 注册
    void start_registration();

    // 处理401/407认证
    void handle_authentication();

    // 注销（expires=0）
    void stop_registration();

    bool is_registered() const {
        return _state == RegisterState::SUCCESS;
    }

    void reset_registering() {
        _is_registering = false;
    }

    void set_state(RegisterState new_state);

    RegisterState get_state() const { return _state; }

    std::string to_state_string(RegisterState state);

    int get_register_id() const { return _register_id; }

private:
    SipContext *_sip_context_ptr;

    std::atomic<int> _register_id{-1};
    std::atomic<RegisterState> _state{RegisterState::IDLE};
    std::atomic<bool> _is_registering{false};
    std::mutex _mutex;

    StateCallback _state_callback;

    void send_register_request(uint16_t expires);

    void exchange_state(RegisterState new_state, int error_code = 0);
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_REGISTER_MANAGER_HPP_
