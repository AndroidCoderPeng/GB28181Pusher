//
// Created by pengx on 2026/3/2.
//

#ifndef GB28181PUSHER_JNI_CALLBACK_HPP
#define GB28181PUSHER_JNI_CALLBACK_HPP

#include <jni.h>
#include <mutex>
#include <string>

#include "src/logger.hpp"

class JniCallback {
public:
    JniCallback();

    ~JniCallback();

    bool initialize(JNIEnv *env, jobject callback_obj);

    void release(JNIEnv *env);

    JavaVM *getJvm() const { return _jvm_ptr; }

    // 各种回调方法
    void onSipEventToJava(int code, const std::string &msg);

    void onPcmDataToJava(int16_t *pcm, size_t samples);

    void onG711DataToJava(uint8_t *g711, size_t len, int type);

private:
    Logger _logger;
    JavaVM *_jvm_ptr = nullptr;
    jobject _callback_obj = nullptr;
    jmethodID _method_event = nullptr;
    jmethodID _method_pcm = nullptr;
    jmethodID _method_g711 = nullptr;
    std::mutex _callback_mutex;
};


#endif //GB28181PUSHER_JNI_CALLBACK_HPP
