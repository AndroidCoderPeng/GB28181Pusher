//
// Created by pengx on 2026/3/9.
//

#include "register_manager.hpp"

#include <eXosip2/eX_register.h>

#include "src/common/global_definition.hpp"
#include "src/common/logger.hpp"

#define LOG_TAG "JNI-RegisterManager"

namespace {
    bool set_register_request_uri(osip_message_t *request, const std::string &uri_text) {
        osip_uri_t *uri = nullptr;
        if (osip_uri_init(&uri) != OSIP_SUCCESS || !uri) {
            return false;
        }

        if (osip_uri_parse(uri, uri_text.c_str()) != OSIP_SUCCESS) {
            osip_uri_free(uri);
            return false;
        }

        osip_uri_free(request->req_uri);
        osip_message_set_uri(request, uri);
        return true;
    }

    bool set_register_route(osip_message_t *request, const std::string &proxy_uri) {
        // eXosip 5.3.0 以带 lr 的 Route 或 Request-URI 的 host/port 决定实际发送目标。
        // GB28181 的 Request-URI 是 sip:平台编码@域，无法解析为真实服务器地址，
        // 因此用 Route 指向 serverHost:serverPort；eXosip 默认会剥离初始请求的 Route。
        const std::string route = "<" + proxy_uri + ";lr>";
        return osip_message_set_route(request, route.c_str()) == OSIP_SUCCESS;
    }

    bool set_register_call_id_host(osip_message_t *request, const std::string &local_host) {
        if (!request->call_id || local_host.empty()) {
            return false;
        }
        osip_call_id_set_host(request->call_id, osip_strdup(local_host.c_str()));
        return true;
    }

    bool set_register_via(osip_message_t *request, const std::string &local_host) {
        if (local_host.empty()) {
            return false;
        }

        osip_via_t *via = nullptr;
        if (osip_message_get_via(request, 0, &via) != OSIP_SUCCESS || !via) {
            return false;
        }

        osip_via_set_host(via, osip_strdup(local_host.c_str()));
        osip_via_set_port(via, osip_strdup(std::to_string(LOCAL_PORT).c_str()));
        return true;
    }
}

RegisterManager::RegisterManager(SipContext *context) : _sip_context_ptr(context) {
    Logger::tag(LOG_TAG).i("RegisterManager created");
}

void RegisterManager::set_success_callback(SuccessCallback callback) {
    _success_callback = std::move(callback);
}

void RegisterManager::set_logout_callback(LogoutCallback callback) {
    _logout_callback = std::move(callback);
}

void RegisterManager::set_error_callback(SipEventCallback callback) {
    _error_callback = std::move(callback);
}

void RegisterManager::start_registration() {
    // 只有 SENT_INITIAL / SENT_AUTH 才算真正"进行中"
    const auto state = _state.load();
    if (state == RegisterState::SENT_INITIAL || state == RegisterState::SENT_AUTH) {
        Logger::tag(LOG_TAG).w("注册正在进行中");
        return;
    }

    bool expected = false;
    if (!_is_registering.compare_exchange_strong(expected, true)) {
        Logger::tag(LOG_TAG).w("注册正在进行中");
        return;
    }

    send_register_request(REGISTER_EXPIRED_TIME);
}

void RegisterManager::stop_registration() {
    if (_register_id <= 0) {
        Logger::tag(LOG_TAG).w("未注册，无需注销");
        return;
    }

    _is_registering = false;

    send_register_request(0);
}

void RegisterManager::send_register_request(uint16_t expires) {
    if (!_sip_context_ptr->is_valid()) {
        Logger::tag(LOG_TAG).e("SIP 上下文无效");
        if (expires != 0) {
            reset_registering();
            exchange_state(RegisterState::FAILED);
            report_error(2000);
        }
        return;
    }

    std::lock_guard<std::mutex> lock(_mutex);

    const bool is_register = (expires != 0);
    Logger::tag(LOG_TAG).d_fmt("%s中...", is_register ? "注册" : "注销");

    _sip_context_ptr->lock();

    osip_message_t *reg_request = nullptr;
    if (is_register) {
        const std::string contact = _sip_context_ptr->get_contact_uri();
        const int rid = eXosip_register_build_initial_register(_sip_context_ptr->get_context_ptr(),
                                                               _sip_context_ptr->get_from_uri().c_str(),
                                                               _sip_context_ptr->get_proxy_uri().c_str(),
                                                               contact.c_str(),
                                                               expires,
                                                               &reg_request);
        if (rid < 0 || !reg_request) {
            if (reg_request) {
                osip_message_free(reg_request);
            }

            _sip_context_ptr->unlock();
            Logger::tag(LOG_TAG).e_fmt("构建初始注册请求失败: %d", rid);
            _register_id = -1;
            reset_registering();
            exchange_state(RegisterState::FAILED);
            report_error(2000);
            return;
        }

        if (!set_register_request_uri(reg_request, _sip_context_ptr->get_to_uri())) {
            osip_message_free(reg_request);
            eXosip_register_remove(_sip_context_ptr->get_context_ptr(), rid);

            _sip_context_ptr->unlock();
            Logger::tag(LOG_TAG).e("设置 REGISTER Request-URI 失败");
            _register_id = -1;
            reset_registering();
            exchange_state(RegisterState::FAILED);
            report_error(2000);
            return;
        }

        const auto &local_host = _sip_context_ptr->get_sip_parameter().localHost;
        if (!set_register_route(reg_request, _sip_context_ptr->get_proxy_uri())
            || !set_register_call_id_host(reg_request, local_host)
            || !set_register_via(reg_request, local_host)) {
            Logger::tag(LOG_TAG).e_fmt("设置 Via 失败，localHost=%s", local_host.c_str());
            osip_message_free(reg_request);
            eXosip_register_remove(_sip_context_ptr->get_context_ptr(), rid);
            _sip_context_ptr->unlock();
            _register_id = -1;
            reset_registering();
            exchange_state(RegisterState::FAILED);
            report_error(2000);
            return;
        }

        _register_id = rid;

        char *buf = nullptr;
        size_t buf_len = 0;
        if (osip_message_to_str(reg_request, &buf, &buf_len) == 0 && buf) {
            Logger::tag(LOG_TAG).d_box().add_block(buf).print();
            osip_free(buf)
        } else {
            Logger::tag(LOG_TAG).e("序列化 REGISTER 失败");
        }
    } else {
        Logger::tag(LOG_TAG).d_fmt("执行注销，当前 register id: %d", _register_id.load());
    }

    /**
     * 发送注册或者注销消息
     *
     * 当 reg_request 为 nullptr 时，eXosip2 会自动使用默认的 REGISTER 请求
     * 当 reg 不为 nullptr 时：使用你手动构建的请求
     * */
    const int result = eXosip_register_send_register(_sip_context_ptr->get_context_ptr(),
                                                     _register_id.load(),
                                                     reg_request);
    _sip_context_ptr->unlock();

    if (result != OSIP_SUCCESS) {
        Logger::tag(LOG_TAG).e_fmt("发送%s消息失败: %d", is_register ? "注册" : "注销", result);
        if (is_register) {
            _register_id = -1;
            _is_registering = false;
            exchange_state(RegisterState::FAILED);
            report_error(2001);
        }
        // 失败就不要再打"已发送"日志
        return;
    } else if (is_register) {
        // 初始注册请求发送成功，设置状态为 SENT_INITIAL
        exchange_state(RegisterState::SENT_INITIAL);
    }
    Logger::tag(LOG_TAG).d_fmt("%s请求已发送，等待服务器响应...", is_register ? "注册" : "注销");
}

void RegisterManager::handle_authentication() {
    Logger::tag(LOG_TAG).i("开始注册认证流程");

    if (_register_id <= 0) {
        Logger::tag(LOG_TAG).w_fmt("无效的注册ID: %d，认证中止", _register_id.load());
        reset_registering();
        exchange_state(RegisterState::FAILED);
        report_error(2007);
        return;
    }

    _sip_context_ptr->lock();

    // 添加认证信息（如果已存在也没关系，会更新）
    const auto parameter = _sip_context_ptr->get_sip_parameter();
    eXosip_add_authentication_info(_sip_context_ptr->get_context_ptr(),
                                   parameter.deviceName.c_str(),
                                   parameter.deviceCode.c_str(),
                                   parameter.password.c_str(),
                                   "MD5",
                                   nullptr);
    Logger::tag(LOG_TAG).i("认证信息已添加");

    // 构建认证请求
    osip_message_t *auth_reg = nullptr;
    eXosip_register_build_register(_sip_context_ptr->get_context_ptr(),
                                   _register_id.load(),
                                   REGISTER_EXPIRED_TIME,
                                   &auth_reg);
    Logger::tag(LOG_TAG).i("认证注册消息已构建");

    const auto &local_host = _sip_context_ptr->get_sip_parameter().localHost;
    if (!auth_reg || !set_register_via(auth_reg, local_host)) {
        Logger::tag(LOG_TAG).e("设置认证 REGISTER Via 失败");
        if (auth_reg) {
            osip_message_free(auth_reg);
        }
        _sip_context_ptr->unlock();
        reset_registering();
        exchange_state(RegisterState::FAILED);
        report_error(2003);
        return;
    }

    const int result = eXosip_register_send_register(_sip_context_ptr->get_context_ptr(),
                                                     _register_id.load(),
                                                     auth_reg);
    _sip_context_ptr->unlock();

    if (result != OSIP_SUCCESS) {
        Logger::tag(LOG_TAG).e_fmt("发送认证注册消息失败: %d", result);
        reset_registering();
        exchange_state(RegisterState::FAILED);
        report_error(2003);
        return;
    }
    exchange_state(RegisterState::SENT_AUTH);
    Logger::tag(LOG_TAG).i("注册认证请求已发送");
}

std::string RegisterManager::to_state_string(RegisterState state) { // NOLINT
    switch (state) {
        case RegisterState::IDLE:
            return "idle";
        case RegisterState::SENT_INITIAL:
            return "sent_initial";
        case RegisterState::SENT_AUTH:
            return "sent_auth";
        case RegisterState::SUCCESS:
            return "success";
        case RegisterState::FAILED:
            return "failed";
        default:
            return "unknown";
    }
}

void RegisterManager::prepare_re_register() {
    clear_registration();
    reset_registering();
    exchange_state(RegisterState::IDLE);
}

void RegisterManager::clear_registration() {
    if (!_sip_context_ptr->is_valid() || _register_id.load() <= 0) {
        return;
    }

    _sip_context_ptr->lock();
    eXosip_register_remove(_sip_context_ptr->get_context_ptr(), _register_id.load());
    _sip_context_ptr->unlock();
    _register_id = -1;
    Logger::tag(LOG_TAG).i("已移除 eXosip 注册记录");
}

void RegisterManager::exchange_state(RegisterState new_state) {
    const RegisterState old_state = _state.exchange(new_state);
    if (old_state == new_state) {
        return;
    }
    Logger::tag(LOG_TAG).d_fmt("注册状态变更: %s -> %s",
                               to_state_string(old_state).c_str(),
                               to_state_string(new_state).c_str());
}

void RegisterManager::report_error(const int error_code) {
    if (_error_callback) {
        _error_callback(error_code);
    }
}

void RegisterManager::on_registration_response(const eXosip_event_t *event) {
    const auto response = event->response;
    const int status = response ? response->status_code : 0;
    const auto state = _state.load();

    // 成功：2xx
    if (status >= 200 && status < 300) {
        if (state == RegisterState::SENT_AUTH) {
            Logger::tag(LOG_TAG).d_fmt("注册成功，响应码: %d", status);
            exchange_state(RegisterState::SUCCESS);
            reset_registering();
            if (_success_callback) {
                _success_callback();
            }
        } else {
            Logger::tag(LOG_TAG).d_fmt("注销成功，响应码: %d", status);
            exchange_state(RegisterState::IDLE);
            if (_logout_callback) {
                _logout_callback();
            }
        }
        return;
    }

    if ((status == 401 || status == 407) && state == RegisterState::SENT_INITIAL) {
        // 401/407 属于注册流程中的正常鉴权请求，不是失败
        Logger::tag(LOG_TAG).d_fmt("收到鉴权请求，响应码: %d", status);
        handle_authentication();
    } else {
        Logger::tag(LOG_TAG).w_fmt("注册失败，响应码: %d", status);
        // 认证失败 / 超时 / 服务器拒绝，统一复位注册状态，否则下次无法再次注册
        reset_registering();
        exchange_state(RegisterState::FAILED);
        if (_error_callback) {
            // status 为 0 表示超时无响应，映射成 408 更直观
            _error_callback((status != 0) ? status : 408);
        }
    }
}