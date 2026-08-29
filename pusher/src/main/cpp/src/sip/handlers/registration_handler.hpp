//
// Created by pengx on 2026/8/28.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_REGISTRATION_HANDLER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_REGISTRATION_HANDLER_HPP_

#include "src/sip/handlers/sip_event_handler.hpp"

class RegisterManager;

// 注册事件域：将 REGISTER 的响应转发给 RegisterManager，
// 注册状态机与结果回调已内聚在 RegisterManager 内部。
class RegistrationHandler : public ISipEventHandler {
public:
    explicit RegistrationHandler(RegisterManager *register_mgr);

    std::vector<int> handled_event_types() const override;

    void handle(eXosip_event_t *event) override;

private:
    RegisterManager *_register_mgr_ptr;
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_HANDLERS_REGISTRATION_HANDLER_HPP_
