//
// Created by pengx on 2026/3/9.
//

#ifndef GB28181PUSHER_SRC_SIP_REGISTER_MANAGER_HPP
#define GB28181PUSHER_SRC_SIP_REGISTER_MANAGER_HPP

#include <functional>
#include <mutex>

#include "src/sip/sip_context.hpp"
#include "src/common/global_definition.hpp"

class RegisterManager {
public:
    // 结果回调：登录成功 / 注销成功 / 失败(code, message)
    using SuccessCallback = std::function<void()>;
    using LogoutCallback = std::function<void()>;

    explicit RegisterManager(SipContext *context);

    void set_success_callback(SuccessCallback callback);

    void set_logout_callback(LogoutCallback callback);

    void set_error_callback(SipEventCallback callback);

    // 注册
    void start_registration();

    // 处理401/407认证
    void handle_authentication();

    // 注销（expires=0）
    void stop_registration();

    // 处理 REGISTER 响应
    void on_registration_response(const eXosip_event_t *event);

    bool is_registered() const {
        return _register_id.load() > 0 && _state.load() == RegisterState::SUCCESS;
    }

    void reset_registering() {
        _is_registering = false;
    }

    RegisterState get_state() const {
        return _state.load();
    }

    std::string to_state_string(RegisterState state);

    int get_register_id() const {
        return _register_id.load();
    }

    /**
     * 重新注册前清理旧注册上下文并复位状态（不发送注销请求）。
     */
    void prepare_re_register();

    /**
     * 清理 eXosip 内部的注册事务（注销成功后调用）。
     * 由 RegisterManager 自持 eXosip 注册记录的清理职责。
     */
    void clear_registration();

private:
    SipContext *_sip_context_ptr;

    std::atomic<int> _register_id{-1};
    std::atomic<RegisterState> _state{RegisterState::IDLE};
    std::atomic<bool> _is_registering{false};
    std::mutex _mutex;

    SuccessCallback _success_callback;
    LogoutCallback _logout_callback;
    SipEventCallback _error_callback;

    void send_register_request(uint16_t expires);

    void exchange_state(RegisterState new_state);

    void report_error(int error_code);
};

#endif // GB28181PUSHER_SRC_SIP_REGISTER_MANAGER_HPP
