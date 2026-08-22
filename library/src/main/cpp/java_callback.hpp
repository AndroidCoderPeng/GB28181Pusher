//
// Created by pengx on 2026/3/2.
//

#ifndef GB28181PUSHER_JNI_CALLBACK_HPP
#define GB28181PUSHER_JNI_CALLBACK_HPP

#include <cstddef>
#include <cstdint>
#include <jni.h>
#include <mutex>
#include <string>

class JavaCallback {
public:
    JavaCallback() = default;

    ~JavaCallback();

    bool initialize(JNIEnv *env, jobject callback_obj);

    void release(JNIEnv *env);

    JavaVM *get_jvm() const;

    // 各种回调方法
    void on_sip_event_to_java(int code, const std::string &msg);

    void on_pcm_data_to_java(int16_t *pcm, size_t samples);

    void on_g711_data_to_java(uint8_t *g711, size_t len, int type);

private:
    JavaVM *_jvm_ptr = nullptr;
    jobject _callback_obj = nullptr;
    jmethodID _method_event = nullptr;
    jmethodID _method_pcm = nullptr;
    jmethodID _method_g711 = nullptr;
    std::mutex _callback_mutex;

    // 清理 JNI 引用与状态（调用前必须已持有 _callback_mutex；env 必须有效）
    void clear_locked(JNIEnv *env);
};

#endif //GB28181PUSHER_JNI_CALLBACK_HPP
