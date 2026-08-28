//
// Created by pengx on 2026/3/10.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_SIP_MANAGER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_SIP_MANAGER_HPP_

#include <mutex>
#include <thread>

#include <eXosip2/eX_setup.h>

#include "src/sip/utils/sdp_parser.hpp"
#include "src/sip/event_dispatcher.hpp"
#include "src/sip/heartbeat_manager.hpp"
#include "src/sip/register_manager.hpp"
#include "src/sip/sip_context.hpp"
#include "src/sip/stream_manager.hpp"
#include "src/global_definition.hpp"
#include "java_callback.hpp"

class SipManager : public EventObserver, public MediaObserver, public StreamObserver {
public:
    /**
     * 初始化 eXosip 栈
     */
    SipManager(JNIEnv *env, jobject callback);

    /**
     * 注册：每次调用都会用传入的 parameter 重新应用参数，再发送 REGISTER
     *
     * @param parameter Java 侧 SipParameter 对象（每次注册都可传入最新值）
     */
    void login(JNIEnv *env, jobject parameter);

    void logout() const;

    void shutdown();

    bool is_registered() const;

    ~SipManager() override;

    // ============================================================
    // IEventObserver 接口实现
    // ============================================================
    void on_login_success() override;

    void on_logout_success() override;

    void on_event_error(int code, const std::string &message) override;

    // ============================================================
    // IMediaObserver 接口实现
    // ============================================================
    void on_start_push_stream(eXosip_event_t *event) override;

    void init_audio_receiver(const std::string &source_id, const std::string &target_id) override;

    void on_start_receive_audio(eXosip_event_t *event) override;

    void on_media_closed(int cid) override;

    // ============================================================
    // IStreamObserver 接口实现
    // ============================================================
    void on_pcm_data_received(int16_t *pcm, size_t samples) override;

    void on_g711_data_received(uint8_t *g711, size_t len, int type) override;

    void on_stream_state_changed(int code, const std::string &message) override;

private:
    std::unique_ptr<SipContext> _sip_context_ptr = nullptr;
    std::unique_ptr<RegisterManager> _register_mgr_ptr = nullptr;
    std::unique_ptr<HeartbeatManager> _heartbeat_manager_ptr = nullptr;
    std::unique_ptr<EventDispatcher> _event_dispatcher_ptr = nullptr;
    std::unique_ptr<StreamManager> _stream_manager_ptr = nullptr;
    std::unique_ptr<JavaCallback> _java_callback_ptr = nullptr;

    // sip事件循环
    std::atomic<bool> _is_sip_loop_running{false};
    std::unique_ptr<std::thread> _sip_event_thread_ptr = nullptr;
    std::mutex _event_loop_mutex;

    // 通道编号
    std::atomic<int> _sn_counter{1};

    /**
     * sip事件循环
     * */
    void sip_event_loop();

    /**
     * 停止sip事件循环
     * */
    void stop_sip_event_loop();
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_SIP_MANAGER_HPP_
