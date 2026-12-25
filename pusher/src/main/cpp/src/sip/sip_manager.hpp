//
// Created by pengx on 2026/3/10.
//

#ifndef GB28181PUSHER_SRC_SIP_SIP_MANAGER_HPP
#define GB28181PUSHER_SRC_SIP_SIP_MANAGER_HPP

#include <atomic>

#include <eXosip2/eX_setup.h>

#include "src/sip/utils/sdp_parser.hpp"
#include "src/common/global_definition.hpp"
#include "src/common/worker_thread.hpp"
#include "src/sip/event_dispatcher.hpp"
#include "src/sip/heartbeat_manager.hpp"
#include "src/sip/register_manager.hpp"
#include "src/sip/sip_context.hpp"
#include "src/sip/media_session_manager.hpp"
#include "jni/java_callback.hpp"

class SipManager : public WorkerThread {
public:
    /**
     * 初始化 eXosip 栈；parameter 已在 JNI 层解析完成
     */
    SipManager(JNIEnv *env, const SipParameter &parameter, jobject callback);

    ~SipManager() override;

    /**
     * 刷新 Java 回调引用（Activity 重建时由 nativeInit 调用）
     */
    void set_callback(JNIEnv *env, jobject callback);

    /**
     * 更新已解析的参数（配置/网络变更后由 nativeInit 调用）
     */
    void update_parameter(const SipParameter &parameter);

    void login();

    void logout() const;

    void shutdown();

    void set_audio_output(bool need_g711);

    bool is_registered() const;

    /**
     * 构造是否完整成功；eXosip/回调/事件循环任一初始化失败时为 false
     */
    bool is_initialized() const;

private:
    // 子模块：资源统一由 shutdown() 清理，这里仅负责释放对象
    std::unique_ptr<JavaCallback> _java_callback_ptr = nullptr;
    std::unique_ptr<SipContext> _sip_context_ptr = nullptr;
    std::unique_ptr<RegisterManager> _register_mgr_ptr = nullptr;
    std::unique_ptr<MediaSessionManager> _media_session_manager_ptr = nullptr;
    std::unique_ptr<HeartbeatManager> _heartbeat_manager_ptr = nullptr;
    std::unique_ptr<EventDispatcher> _event_dispatcher_ptr = nullptr;

    // 初始化结果：构造中途失败保持 false，login() 据此拒绝
    std::atomic<bool> _initialized{false};
    int _init_error_code = 0;

    // 通道编号
    std::atomic<int> _sn_counter{1};

    // JNI 显式 shutdown() 与析构中的 shutdown() 只清理一次
    std::atomic<bool> _shutdown{false};

    /**
     * 登录成功的逻辑（启动心跳、回调 Java）
     * */
    void on_login_success();

    /**
     * 注销成功的逻辑（停流、复位状态、清理注册事务、回调 Java），
     * */
    void on_logout_success();

protected:
    /**
     * sip事件循环主循环体（由 WorkerThread 调用）
     * */
    void run_loop() override;
};

#endif // GB28181PUSHER_SRC_SIP_SIP_MANAGER_HPP
