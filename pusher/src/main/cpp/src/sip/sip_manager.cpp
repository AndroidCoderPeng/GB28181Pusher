//
// Created by pengx on 2026/3/10.
//

#include "sip_manager.hpp"

#include <arpa/inet.h>

#include <eXosip2/eX_register.h>

#include "src/sip/handlers/call_handler.hpp"
#include "src/sip/handlers/default_handler.hpp"
#include "src/sip/handlers/message_handler.hpp"
#include "src/sip/handlers/registration_handler.hpp"
#include "src/sip/utils/state_code.hpp"
#include "src/sip/response_sender.hpp"
#include "src/logger.hpp"

#define LOG_TAG "JNI-SipManager"

using namespace std::chrono;

SipManager::SipManager(JNIEnv *env, jobject callback) {
    _sip_context_ptr = std::make_unique<SipContext>();
    if (!_sip_context_ptr->initialize()) {
        return;
    }

    _java_callback_ptr = std::make_unique<JavaCallback>();
    if (!_java_callback_ptr->initialize(env, callback)) {
        Logger::tag(LOG_TAG).e("JNI 回调初始化失败");
        _java_callback_ptr->on_sip_event_to_java(3000, "JNI 回调初始化失败");
        return;
    }

    _register_mgr_ptr = std::make_unique<RegisterManager>(_sip_context_ptr.get());
    _register_mgr_ptr->set_success_callback([this]() {
        on_login_success();
    });
    _register_mgr_ptr->set_logout_callback([this]() {
        on_logout_success();
    });
    _register_mgr_ptr->set_error_callback([this](const int code, const std::string &message) {
        _java_callback_ptr->on_sip_event_to_java(code, message);
    });

    _stream_manager_ptr = std::make_unique<StreamManager>(_sip_context_ptr.get(), this);

    // 初始化事件分发器
    std::vector<std::shared_ptr<ISipEventHandler>> handlers;
    auto error_callback = [this](const int code, const std::string &message) {
        _java_callback_ptr->on_sip_event_to_java(code, message);
    };
    handlers.emplace_back(std::make_shared<RegistrationHandler>(_register_mgr_ptr.get()));
    handlers.emplace_back(std::make_shared<MessageHandler>(_sip_context_ptr.get(),
                                                           _stream_manager_ptr.get(),
                                                           error_callback));
    handlers.emplace_back(std::make_shared<CallHandler>(_stream_manager_ptr.get(),
                                                        error_callback));
    handlers.emplace_back(std::make_shared<DefaultHandler>());
    _event_dispatcher_ptr = std::make_unique<EventDispatcher>(std::move(handlers));

    // sip事件循环
    try {
        _is_sip_loop_running = true;
        _sip_event_thread_ptr = std::make_unique<std::thread>(&SipManager::sip_event_loop, this);
    } catch (const std::exception &e) {
        _java_callback_ptr->on_sip_event_to_java(3003, state_code::to_string(3003));
        _is_sip_loop_running = false;
        _sip_context_ptr->destroy();
        throw;
    }
    Logger::tag(LOG_TAG).i("SipManager initialized successfully");
}

/**
 * login - 注册到GB平台
 *
 * 功能：
 * 1. 保存JNI回调引用
 * 2. 如果已注册，先注销再重新注册
 * 3. 发送REGISTER请求（首次无认证，收到401后再带认证重试）
 * 4. 注册成功后自动启动心跳线程
 *
 * 注意：
 * - eXosip上下文和事件循环在构造时已初始化，此处不需要重复初始化
 * - 符合GB28181标准注册流程
 */
void SipManager::login(JNIEnv *env, jobject parameter) {
    // 每次注册前重新应用参数，确保 serverHost / serverPort 等变更生效
    if (!_sip_context_ptr->apply_parameter(env, parameter)) {
        _java_callback_ptr->on_sip_event_to_java(3005, state_code::to_string(3005));
        return;
    }

    // User-Agent 依赖 deviceName，参数应用后再设置
    const std::string
            user_agent = "GB28181-Device/1.0 " + _sip_context_ptr->get_sip_parameter().deviceName;
    eXosip_set_user_agent(_sip_context_ptr->get_context_ptr(), user_agent.c_str());

    _register_mgr_ptr->start_registration();
}

/**
 * logout - 从GB平台注销（软注销）
 *
 * 功能：
 * 1. 停止心跳线程
 * 2. 停止所有媒体推流/接收
 * 3. 发送注销请求（expires=0）
 * 5. 收到200 OK后回调UI
 *
 * 注意：
 * - 不停止SIP事件循环（保留用于后续注册）
 * - 不销毁eXosip上下文（保留用于后续注册）
 * - 不释放JNI回调（保留用于后续注册）
 * - 用户可能后续再次调用login，所以保留基础设施
 */
void SipManager::logout() const {
    _register_mgr_ptr->stop_registration();
}

/**
 * shutdown - 完全销毁，释放所有资源
 *
 * 功能：
 * 1. 如果已注册，执行注销（发送注销请求但不等待响应）
 * 2. 停止心跳线程
 * 3. 停止所有媒体推流/接收
 * 4. 停止SIP事件循环
 * 5. 销毁eXosip上下文
 * 6. 释放JNI回调引用
 *
 * 注意：
 * - 此函数在APP退出时调用，会完全清理所有资源
 * - 注销请求发送后不等待响应，给100ms发送时间
 * - 不回调UI（APP正在退出，UI可能已销毁）
 */
void SipManager::shutdown() {
    // 先注销
    logout();

    // 停止事件循环
    stop_sip_event_loop();

    // 销毁 eXosip 上下文
    if (_sip_context_ptr) {
        _sip_context_ptr->destroy();
    }

    // 清理 JNI 引用
    if (_java_callback_ptr) {
        JNIEnv *env = nullptr;
        JavaVM *vm = _java_callback_ptr->get_jvm();
        if (vm) {
            vm->GetEnv((void **) &env, JNI_VERSION_1_6);
        }
        _java_callback_ptr->release(env);
    }
}

bool SipManager::is_registered() const {
    return _register_mgr_ptr->is_registered();
}

SipManager::~SipManager() {
    Logger::tag(LOG_TAG).i("SipManager 正在析构中...");
    shutdown();
    Logger::tag(LOG_TAG).i("SipManager 已析构完成");
}

void SipManager::on_login_success() {
    // 启动心跳线程
    if (_heartbeat_manager_ptr && _heartbeat_manager_ptr->is_running()) {
        Logger::tag(LOG_TAG).i("停止旧的心跳线程");
        _heartbeat_manager_ptr->stop();
    }

    if (!_heartbeat_manager_ptr) {
        _heartbeat_manager_ptr = std::make_unique<HeartbeatManager>(HEARTBEAT_INTERVAL);
        _heartbeat_manager_ptr->set_callback([this]() -> void {
            const auto rid = _register_mgr_ptr->get_register_id();
            const auto sn = _sn_counter.fetch_add(1);
            ResponseSender::get()->send_heartbeat_response(_sip_context_ptr.get(), rid, sn);
        });
    }
    _heartbeat_manager_ptr->start();

    _java_callback_ptr->on_sip_event_to_java(1000, state_code::to_string(1000));
}

void SipManager::on_logout_success() {
    if (_heartbeat_manager_ptr) {
        _heartbeat_manager_ptr->stop();
    }

    _stream_manager_ptr->stop_push_stream();
    _stream_manager_ptr->stop_receive_audio();

    _stream_manager_ptr->reset();

    // 清理eXosip内部的注册事务
    if (_sip_context_ptr->is_valid() && _register_mgr_ptr->get_register_id() > 0) {
        _sip_context_ptr->lock();
        eXosip_register_remove(_sip_context_ptr->get_context_ptr(),
                               _register_mgr_ptr->get_register_id());
        _sip_context_ptr->unlock();
        Logger::tag(LOG_TAG).i("已移除eXosip注册记录");
    }

    _java_callback_ptr->on_sip_event_to_java(201, state_code::to_string(201));
    Logger::tag(LOG_TAG).i_box().add("注销成功").add("保留eXosip资源，可再次注册").print();
}

void SipManager::on_g711_data_received(uint8_t *g711, const size_t len, int type) {
    _java_callback_ptr->on_g711_data_to_java(g711, len, type);
}

void SipManager::on_pcm_data_received(int16_t *pcm, const size_t samples) {
    _java_callback_ptr->on_pcm_data_to_java(pcm, samples);
}

void SipManager::on_stream_state_changed(const int code, const std::string &message) {
    _java_callback_ptr->on_sip_event_to_java(code, message);
}

// ----------------------------- 私有函数 ----------------------------- //
void SipManager::sip_event_loop() {
    Logger::tag(LOG_TAG).d_box()
            .add("SIP 事件循环线程已启动")
            .add_fmt("线程ID: %zu", std::hash<std::thread::id>{ }(std::this_thread::get_id()))
            .print();

    // 用于统计空闲循环次数
    int idle_cycle_count = 0;
    // 记录上次打印日志的时间点
    auto last_heartbeat_log_time = steady_clock::now();

    // 主循环：持续运行直到收到停止信号
    while (_is_sip_loop_running.load()) {
        if (!_sip_context_ptr->is_valid()) {
            _java_callback_ptr->on_sip_event_to_java(1107, state_code::to_string(1107));
            break;
        }

        // 等待Sip事件（阻塞100毫秒）
        eXosip_event_t *event = eXosip_event_wait(_sip_context_ptr->get_context_ptr(), 100, 0);
        if (event == nullptr) {
            if (_sip_context_ptr) {
                // 执行 eXosip 内部定时任务——处理重传、超时等内部维护工作
                eXosip_execute(_sip_context_ptr->get_context_ptr());
            }
            idle_cycle_count++;

            auto now = steady_clock::now();
            auto elapsed = duration_cast<seconds>(now - last_heartbeat_log_time);

            if (elapsed.count() >= 30) {
                const auto state = _register_mgr_ptr->get_state();
                Logger::tag(LOG_TAG).d_box()
                        .add("SIP 事件循环心跳")
                        .add_fmt("空闲循环次数: %d (过去30秒)", idle_cycle_count)
                        .add_fmt("当前注册状态: %s",
                                 _register_mgr_ptr->to_state_string(state).c_str())
                        .print();
                last_heartbeat_log_time = now;
            }
            continue;
        }

        // ============ 收到事件，重置空闲计数并获取响应消息 ============
        idle_cycle_count = 0;
        if (_event_dispatcher_ptr) {
            _event_dispatcher_ptr->dispatch_event(event);
        }

        /**
         * 重要：必须释放事件，否则会内存泄漏
         * eXosip_event_free 会释放：
         * - event 结构体本身
         * - event->request
         * - event->response
         * - 其他关联资源
         */
        eXosip_event_free(event);
    }
    Logger::tag(LOG_TAG).d_box()
            .add("SIP 事件循环线程正常退出")
            .add_fmt("总空闲循环次数: %d", idle_cycle_count)
            .print();
}

void SipManager::stop_sip_event_loop() {
    std::lock_guard<std::mutex> lock(_event_loop_mutex);

    if (!_is_sip_loop_running.load()) {
        return;
    }

    Logger::tag(LOG_TAG).i("正在停止 SIP 事件循环...");

    _is_sip_loop_running = false;

    if (_sip_event_thread_ptr && _sip_event_thread_ptr->joinable()) {
        _sip_event_thread_ptr->join();
    }
    _sip_event_thread_ptr.reset();

    Logger::tag(LOG_TAG).i("SIP 事件循环已停止");
}