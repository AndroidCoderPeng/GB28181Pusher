//
// Created by pengx on 2026/3/2.
//

#include "java_callback.hpp"

#include "src/logger.hpp"

#define TAG "JNI-JavaCallback"

JavaCallback::JavaCallback() = default;

JavaCallback::~JavaCallback() {
    // 注意：release 应该在 JNIEnv 可用的上下文中显式调用
    Logger::tag(TAG).i("JNI 回调释放");
}

bool JavaCallback::initialize(JNIEnv *env, jobject callback_obj) {
    std::lock_guard<std::mutex> lock(_callback_mutex);

    if (!env || !callback_obj) {
        Logger::tag(TAG).e("无效的 JNI 参数");
        return false;
    }

    // 获取 JavaVM
    if (env->GetJavaVM(&_jvm_ptr) != JNI_OK) {
        Logger::tag(TAG).e("获取 JavaVM 失败");
        return false;
    }

    // 创建全局引用
    _callback_obj = env->NewGlobalRef(callback_obj);
    if (!_callback_obj) {
        Logger::tag(TAG).e("创建全局引用失败");
        _jvm_ptr = nullptr;
        return false;
    }

    // 获取类和方法ID
    jclass cls = env->GetObjectClass(_callback_obj);
    if (!cls) {
        Logger::tag(TAG).e("获取回调类失败");
        env->DeleteGlobalRef(_callback_obj);
        _callback_obj = nullptr;
        _jvm_ptr = nullptr;
        return false;
    }

    _method_event = env->GetMethodID(cls, "onEventReceived", "(ILjava/lang/String;)V");
    _method_pcm = env->GetMethodID(cls, "onAudioReceived", "([S)V");
    _method_g711 = env->GetMethodID(cls, "onRawAudioReceived", "([BI)V");

    env->DeleteLocalRef(cls);

    if (!_method_event || !_method_pcm || !_method_g711) {
        Logger::tag(TAG).e("获取回调方法ID失败");
        env->DeleteGlobalRef(_callback_obj);
        _callback_obj = nullptr;
        _jvm_ptr = nullptr;
        return false;
    }

    Logger::tag(TAG).i("JNI 回调初始化成功");
    return true;
}

void JavaCallback::release(JNIEnv *env) {
    std::lock_guard<std::mutex> lock(_callback_mutex);

    if (_callback_obj) {
        if (env) {
            env->DeleteGlobalRef(_callback_obj);
        } else if (_jvm_ptr) {
            JNIEnv *attached_env = nullptr;
            int status = _jvm_ptr->GetEnv((void **) &attached_env, JNI_VERSION_1_6);
            if (status == JNI_OK && attached_env) {
                attached_env->DeleteGlobalRef(_callback_obj);
            }
        }
        _callback_obj = nullptr;
    }

    _jvm_ptr = nullptr;
    _method_event = nullptr;
    _method_pcm = nullptr;
    _method_g711 = nullptr;
}

JavaVM *JavaCallback::get_jvm() const {
    return _jvm_ptr;
}

void JavaCallback::on_sip_event_to_java(int code, const std::string &msg) {
    std::lock_guard<std::mutex> lock(_callback_mutex);

    if (!_callback_obj || !_jvm_ptr || !_method_event) {
        Logger::tag(TAG).e_fmt("Java 回调未初始化，code=%d", code);
        return;
    }

    JNIEnv *env = nullptr;
    bool need_detach = false;

    int status = _jvm_ptr->GetEnv((void **) &env, JNI_VERSION_1_6);
    if (status == JNI_EDETACHED) {
        status = _jvm_ptr->AttachCurrentThread(&env, nullptr);
        if (status != JNI_OK) {
            Logger::tag(TAG).e_fmt("AttachCurrentThread 失败，status=%d code=%d", status, code);
            return;
        }
        need_detach = true;
    } else if (status != JNI_OK) {
        Logger::tag(TAG).e_fmt("Failed to get JNI env: %d", status);
        return;
    }

    jstring j_msg = env->NewStringUTF(msg.c_str());
    if (!j_msg) {
        Logger::tag(TAG).e_fmt("NewStringUTF 失败，code=%d", code);
        if (need_detach) {
            _jvm_ptr->DetachCurrentThread();
        }
        return;
    }

    Logger::tag(TAG).d_fmt("调用 Java onEventReceived，code=%d message=%s", code, msg.c_str());
    env->CallVoidMethod(_callback_obj, _method_event, code, j_msg);
    env->DeleteLocalRef(j_msg);

    if (env->ExceptionCheck()) {
        Logger::tag(TAG).e_fmt("Java onEventReceived 抛出异常，code=%d", code);
        env->ExceptionDescribe();
        env->ExceptionClear();
    } else {
        Logger::tag(TAG).d_fmt("Java onEventReceived 执行完成，code=%d", code);
    }

    if (need_detach) {
        _jvm_ptr->DetachCurrentThread();
    }
}

void JavaCallback::on_pcm_data_to_java(int16_t *pcm, size_t samples) {
    std::lock_guard<std::mutex> lock(_callback_mutex);

    if (!_callback_obj || !_jvm_ptr || !_method_pcm || !pcm || samples == 0) {
        Logger::tag(TAG).e("Callback not initialized");
        return;
    }

    JNIEnv *env = nullptr;
    bool need_detach = false;

    int status = _jvm_ptr->GetEnv((void **) &env, JNI_VERSION_1_6);
    if (status == JNI_EDETACHED) {
        status = _jvm_ptr->AttachCurrentThread(&env, nullptr);
        if (status != JNI_OK) {
            Logger::tag(TAG).e_fmt("Failed to attach thread: %d", status);
            return;
        }
        need_detach = true;
    } else if (status != JNI_OK) {
        Logger::tag(TAG).e_fmt("Failed to get JNI env: %d", status);
        return;
    }

    auto length = static_cast<jsize>(samples);
    jshortArray j_audio_buffer = env->NewShortArray(length);
    if (j_audio_buffer) {
        env->SetShortArrayRegion(j_audio_buffer,
                                 0,
                                 length,
                                 reinterpret_cast<const jshort *>(pcm));
        env->CallVoidMethod(_callback_obj, _method_pcm, j_audio_buffer);
        env->DeleteLocalRef(j_audio_buffer);
    }

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    if (need_detach) {
        _jvm_ptr->DetachCurrentThread();
    }
}

void JavaCallback::on_g711_data_to_java(uint8_t *g711, size_t len, int type) {
    std::lock_guard<std::mutex> lock(_callback_mutex);

    if (!_callback_obj || !_jvm_ptr || !_method_g711 || !g711 || len == 0) {
        Logger::tag(TAG).e("Callback not initialized");
        return;
    }

    JNIEnv *env = nullptr;
    bool need_detach = false;

    int status = _jvm_ptr->GetEnv((void **) &env, JNI_VERSION_1_6);
    if (status == JNI_EDETACHED) {
        status = _jvm_ptr->AttachCurrentThread(&env, nullptr);
        if (status != JNI_OK) {
            Logger::tag(TAG).e_fmt("Failed to attach thread: %d", status);
            return;
        }
        need_detach = true;
    } else if (status != JNI_OK) {
        Logger::tag(TAG).e_fmt("Failed to get JNI env: %d", status);
        return;
    }

    long length = static_cast<long>(len);
    jbyteArray j_g711_buffer = env->NewByteArray(length);
    if (j_g711_buffer) {
        env->SetByteArrayRegion(j_g711_buffer,
                                0,
                                length,
                                reinterpret_cast<const jbyte *>(g711));
        env->CallVoidMethod(_callback_obj, _method_g711, j_g711_buffer, type);
        env->DeleteLocalRef(j_g711_buffer);
    }

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    if (need_detach) {
        _jvm_ptr->DetachCurrentThread();
    }
}
