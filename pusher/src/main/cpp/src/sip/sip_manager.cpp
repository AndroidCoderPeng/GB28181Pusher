//
// Created by pengx on 2026/3/10.
//

#include "sip_manager.hpp"

#include <arpa/inet.h>
#include <chrono>
#include <thread>

#include "src/sip/handlers/call_handler.hpp"
#include "src/sip/handlers/default_handler.hpp"
#include "src/sip/handlers/message_handler.hpp"
#include "src/sip/handlers/registration_handler.hpp"
#include "src/sip/utils/response_sender.hpp"
#include "src/sip/utils/state_code.hpp"
#include "src/common/logger.hpp"

#define LOG_TAG "JNI-SipManager"

using namespace std::chrono;

SipManager::SipManager(JNIEnv *env, const SipParameter &parameter, jobject callback) {
    // 先初始化 JNI 回调，后续初始化失败时才能向 Java 上报错误码
    _java_callback_ptr = std::make_unique<JavaCallback>();
    if (!_java_callback_ptr->initialize(env, callback)) {
        Logger::tag(LOG_TAG).e("JNI 回调初始化失败");
        _init_error_code = 3000;
        return;
    }

    // 初始化 eXosip 上下文（参数先写入，SipContext::initialize 需要 localHost）
    _sip_context_ptr = std::make_unique<SipContext>();
    _sip_context_ptr->apply_parameter(parameter);
    if (!_sip_context_ptr->initialize()) {
        Logger::tag(LOG_TAG).e("eXosip 上下文初始化失败，SipManager 终止构建");
        _init_error_code = 3001;
        return;
    }

    // 初始化注册管理器
    _register_mgr_ptr = std::make_unique<RegisterManager>(_sip_context_ptr.get());
    _register_mgr_ptr->set_success_callback([this]() {
        on_login_success();
    });
    _register_mgr_ptr->set_logout_callback([this]() {
        on_logout_success();
    });
    _register_mgr_ptr->set_error_callback([this](const int code) {
        _java_callback_ptr->on_sip_event_to_java(code);
    });

    // 初始化流管理器
    _media_session_manager_ptr = std::make_unique<MediaSessionManager>(_sip_context_ptr.get());
    _media_session_manager_ptr->set_event_callback([this](const int code) {
        _java_callback_ptr->on_sip_event_to_java(code);
    });
    _media_session_manager_ptr->set_pcm_callback([this](int16_t *pcm, size_t samples) {
        _java_callback_ptr->on_pcm_data_to_java(pcm, samples);
    });
    _media_session_manager_ptr->set_g711_callback([this](uint8_t *g711, size_t len, int type) {
        _java_callback_ptr->on_g711_data_to_java(g711, len, type);
    });

    // 初始化心跳管理器（提前创建，回调在此一次性绑定）
    _heartbeat_manager_ptr = std::make_unique<HeartbeatManager>(HEARTBEAT_INTERVAL);
    _heartbeat_manager_ptr->set_callback([this]() -> void {
        const auto rid = _register_mgr_ptr->get_register_id();
        const auto sn = _sn_counter.fetch_add(1);
        response_sender::send_heartbeat(_sip_context_ptr.get(), rid, sn);
    });

    // 初始化事件分发器
    std::vector<std::shared_ptr<SipEventHandler>> handlers;
    auto error_callback = [this](const int code) {
        _java_callback_ptr->on_sip_event_to_java(code);
    };
    handlers.emplace_back(std::make_shared<RegistrationHandler>(_register_mgr_ptr.get()));
    handlers.emplace_back(std::make_shared<MessageHandler>(_sip_context_ptr.get(),
                                                           _media_session_manager_ptr.get(),
                                                           error_callback));
    handlers.emplace_back(std::make_shared<CallHandler>(_media_session_manager_ptr.get(),
                                                        error_callback));
    handlers.emplace_back(std::make_shared<DefaultHandler>());
    _event_dispatcher_ptr = std::make_unique<EventDispatcher>(std::move(handlers));

    // 初始化SIP事件循环
    if (!start()) {
        Logger::tag(LOG_TAG).e("SIP 事件循环线程创建失败");
        _init_error_code = 3003;
        _sip_context_ptr->destroy();
        return;
    }
    _initialized = true;
    Logger::tag(LOG_TAG).i("SipManager initialized successfully");
}

SipManager::~SipManager() {
    Logger::tag(LOG_TAG).i("SipManager 正在析构中...");
    shutdown();
    Logger::tag(LOG_TAG).i("SipManager 已析构完成");
}

void SipManager::set_callback(JNIEnv *env, jobject callback) {
    if (_java_callback_ptr) {
        _java_callback_ptr->initialize(env, callback); // 内部先释放旧全局引用
    }
}

void SipManager::update_parameter(const SipParameter &parameter) {
    if (_sip_context_ptr) {
        _sip_context_ptr->apply_parameter(parameter);
    }
}

void SipManager::login() {
    if (!_initialized.load()) {
        Logger::tag(LOG_TAG).e_fmt("SipManager 未初始化，注册中止，错误码: %d", _init_error_code);
        if (_java_callback_ptr) {
            _java_callback_ptr->on_sip_event_to_java(_init_error_code);
        }
        return;
    }

    // 使用 init 时已解析并缓存的参数，login 路径零 JNI 解析
    const auto &parameter = _sip_context_ptr->get_sip_parameter();

    // 已注册状态下重新注册：清理旧注册上下文
    if (_register_mgr_ptr->is_registered()) {
        _register_mgr_ptr->prepare_re_register();
    }

    // User-Agent 依赖 deviceName
    const std::string user_agent = std::string("GB28181-Device/1.0 ") + parameter.deviceName;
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
    if (_register_mgr_ptr) {
        _register_mgr_ptr->stop_registration();
    }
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
    if (_shutdown.exchange(true, std::memory_order_acq_rel)) {
        return;
    }

    _initialized = false;

    // 先注销
    logout();

    // 停止心跳线程（必须先于上下文销毁，避免回调引用已析构对象）
    if (_heartbeat_manager_ptr) {
        _heartbeat_manager_ptr->stop();
    }

    // 停止事件循环
    stop();

    // 先停掉音频接收/推流线程，再清回调，避免清空后仍被调用
    if (_media_session_manager_ptr) {
        _media_session_manager_ptr->reset();
        _media_session_manager_ptr->set_event_callback({ });
        _media_session_manager_ptr->set_pcm_callback({ });
        _media_session_manager_ptr->set_g711_callback({ });
    }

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

void SipManager::set_audio_output(bool need_g711) {
    if (_media_session_manager_ptr) {
        _media_session_manager_ptr->set_audio_output(need_g711);
    }
}

bool SipManager::is_registered() const {
    return _register_mgr_ptr && _register_mgr_ptr->is_registered();
}

bool SipManager::is_initialized() const {
    return _initialized.load();
}

void SipManager::on_login_success() {
    // 启动心跳线程
    _heartbeat_manager_ptr->start();
    _java_callback_ptr->on_sip_event_to_java(1000);
}

void SipManager::on_logout_success() {
    _heartbeat_manager_ptr->stop();

    // 唯一清理入口：停止推流 + 停止音频 + 复位会话状态
    _media_session_manager_ptr->reset();

    // 清理eXosip内部的注册事务
    _register_mgr_ptr->clear_registration();

    _java_callback_ptr->on_sip_event_to_java(201);
    Logger::tag(LOG_TAG).i_box().add("注销成功，保留 eXosip 资源，可再次注册").print();
}

// ----------------------------- 事件循环主循环体 ----------------------------- //
void SipManager::run_loop() {
    Logger::tag(LOG_TAG).d_box()
            .add("SIP 事件循环线程已启动")
            .add_fmt("线程ID: %zu", std::hash<std::thread::id>{ }(std::this_thread::get_id()))
            .print();

    // 用于统计空闲循环次数
    int idle_cycle_count = 0;
    // 记录上次打印日志的时间点
    auto last_heartbeat_log_time = steady_clock::now();

    // 主循环：持续运行直到收到停止信号
    while (keep_running()) {
        if (!_sip_context_ptr->is_valid()) {
            _java_callback_ptr->on_sip_event_to_java(1107);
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

            // 在 SIP 线程轮询 RTP 链路失效标志
            if (_media_session_manager_ptr) {
                _media_session_manager_ptr->poll_link_broken();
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

        // 每轮循环末尾统一轮询 RTP 链路失效标志：
        // 之前只在 event==nullptr 的空闲分支调用，事件密集/重传风暴时会推迟挂断。
        // 现在无论本轮有没有 SIP 事件都调一次，最多延迟一个事件处理周期（远小于 100ms）。
        if (_media_session_manager_ptr) {
            _media_session_manager_ptr->poll_link_broken();
        }
    }
    Logger::tag(LOG_TAG).d_box()
            .add("SIP 事件循环线程正常退出")
            .add_fmt("总空闲循环次数: %d", idle_cycle_count)
            .print();
}
