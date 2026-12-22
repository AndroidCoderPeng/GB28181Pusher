//
// Created by pengx on 2026/8/28.
//

#include "registration_handler.hpp"

#include "src/common/logger.hpp"
#include "src/sip/register_manager.hpp"

#define LOG_TAG "JNI-RegistrationHandler"

RegistrationHandler::RegistrationHandler(RegisterManager *register_mgr)
        : _register_mgr_ptr(register_mgr) {
    Logger::tag(LOG_TAG).i("RegistrationHandler created");
}

std::vector<int> RegistrationHandler::handled_event_types() const {
    return {EXOSIP_REGISTRATION_SUCCESS, EXOSIP_REGISTRATION_FAILURE};
}

void RegistrationHandler::handle(eXosip_event_t *event) {
    if (_register_mgr_ptr) {
        _register_mgr_ptr->on_registration_response(event);
    }
}
