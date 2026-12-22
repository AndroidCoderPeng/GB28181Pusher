//
// Created by pengx on 2026/3/2.
//

#include "java_callback.hpp"

#include <climits>

#include "src/sip/utils/state_code.hpp"
#include "src/common/logger.hpp"

#define LOG_TAG "JNI-JavaCallback"

namespace {
    struct ThreadJniEnv {
        JavaVM *vm = nullptr;
        JNIEnv *env = nullptr;
        bool attached = false;

        ~ThreadJniEnv() {
            if (attached && vm != nullptr) {
                vm->DetachCurrentThread();
            }
        }
    };

    /**
     * 获取当前线程 JNIEnv；原生线程首次调用时 Attach，线程退出时由 thread_local 析构 Detach
     */
    JNIEnv *get_thread_env(JavaVM *vm, int &status) {
        thread_local ThreadJniEnv cached;
        if (cached.env != nullptr && cached.vm == vm) {
            status = JNI_OK;
            return cached.env;
        }

        JNIEnv *env = nullptr;
        status = vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
        if (status == JNI_OK) {
            cached.vm = vm;
            cached.env = env;
            cached.attached = false;
            return env;
        }

        if (status == JNI_EDETACHED) {
            status = vm->AttachCurrentThread(&env, nullptr);
            if (status == JNI_OK) {
                cached.vm = vm;
                cached.env = env;
                cached.attached = true;
                return env;
            }
        }
        return nullptr;
    }
}

JavaCallback::~JavaCallback() {
    // 应该在 JNIEnv 可用的上下文中显式调用
    Logger::tag(LOG_TAG).i("JNI 回调已析构");
}

bool JavaCallback::initialize(JNIEnv *env, jobject callback_obj) {
    std::lock_guard<std::mutex> lock(_callback_mutex);

    if (!env || !callback_obj) {
        Logger::tag(LOG_TAG).w("无效的 JNI 参数（env 或 callback 为空）");
        return false;
    }

    clear_locked(env);

    // 获取 JavaVM
    if (env->GetJavaVM(&_jvm_ptr) != JNI_OK) {
        Logger::tag(LOG_TAG).e("获取 JavaVM 失败");
        _jvm_ptr = nullptr;
        return false;
    }

    // 创建全局引用
    _callback_obj = env->NewGlobalRef(callback_obj);
    if (!_callback_obj) {
        Logger::tag(LOG_TAG).e("创建全局引用失败");
        _jvm_ptr = nullptr;
        return false;
    }

    // 获取类和方法ID
    jclass cls = env->GetObjectClass(_callback_obj);
    if (!cls) {
        Logger::tag(LOG_TAG).e("获取回调类失败");
        env->ExceptionClear();
        clear_locked(env);
        return false;
    }

    _method_event = env->GetMethodID(cls, "onEventReceived", "(ILjava/lang/String;)V");
    _method_pcm = env->GetMethodID(cls, "onAudioReceived", "([S)V");
    _method_g711 = env->GetMethodID(cls, "onRawAudioReceived", "([BI)V");

    env->DeleteLocalRef(cls);

    // GetMethodID 失败会抛出 NoSuchMethodError，必须清除
    if (env->ExceptionCheck()) {
        Logger::tag(LOG_TAG).e("获取回调方法ID时 JNI 抛出异常");
        env->ExceptionDescribe();
        env->ExceptionClear();
    }

    if (!_method_event || !_method_pcm || !_method_g711) {
        Logger::tag(LOG_TAG).e("获取回调方法ID失败");
        clear_locked(env);
        return false;
    }

    Logger::tag(LOG_TAG).i("JNI 回调初始化成功");
    return true;
}

void JavaCallback::release(JNIEnv *env) {
    std::lock_guard<std::mutex> lock(_callback_mutex);

    if (!_callback_obj) {
        _jvm_ptr = nullptr;
        _method_event = nullptr;
        _method_pcm = nullptr;
        _method_g711 = nullptr;
        return;
    }

    if (env) {
        env->DeleteGlobalRef(_callback_obj);
        _callback_obj = nullptr;
    } else if (_jvm_ptr) {
        // 当前线程未附加到 JVM 时，临时附加后删除，避免全局引用泄漏
        JNIEnv *attached_env = nullptr;
        int status = _jvm_ptr->GetEnv((void **) &attached_env, JNI_VERSION_1_6);
        bool need_detach = false;
        if (status == JNI_EDETACHED) {
            status = _jvm_ptr->AttachCurrentThread(&attached_env, nullptr);
            need_detach = (status == JNI_OK);
        }
        if (status == JNI_OK && attached_env) {
            attached_env->DeleteGlobalRef(_callback_obj);
        } else {
            Logger::tag(LOG_TAG).e_fmt("获取 JNIEnv 失败，全局引用未删除，status=%d", status);
        }
        if (need_detach) {
            _jvm_ptr->DetachCurrentThread();
        }
        _callback_obj = nullptr;
    } else {
        // 无 JVM 指针，无法删除（正常流程不会走到这里）
        _callback_obj = nullptr;
    }

    _jvm_ptr = nullptr;
    _method_event = nullptr;
    _method_pcm = nullptr;
    _method_g711 = nullptr;
}

void JavaCallback::clear_locked(JNIEnv *env) {
    if (_callback_obj && env) {
        env->DeleteGlobalRef(_callback_obj);
    }
    _callback_obj = nullptr;
    _jvm_ptr = nullptr;
    _method_event = nullptr;
    _method_pcm = nullptr;
    _method_g711 = nullptr;
}

JavaVM *JavaCallback::get_jvm() const {
    return _jvm_ptr;
}

void JavaCallback::on_sip_event_to_java(int code) {
    JNIEnv *env = nullptr;
    jobject callback = nullptr;
    jmethodID method = nullptr;

    {
        std::lock_guard<std::mutex> lock(_callback_mutex);
        if (!_callback_obj || !_jvm_ptr || !_method_event) {
            Logger::tag(LOG_TAG).w_fmt("Java 回调未初始化，事件已丢弃，code=%d", code);
            return;
        }

        int status = JNI_OK;
        env = get_thread_env(_jvm_ptr, status);
        if (!env) {
            Logger::tag(LOG_TAG).e_fmt("获取 JNIEnv 失败，status=%d code=%d", status, code);
            return;
        }

        method = _method_event;
        callback = env->NewLocalRef(_callback_obj);
        if (!callback) {
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            Logger::tag(LOG_TAG).e_fmt("创建回调局部引用失败，code=%d", code);
            return;
        }
    }

    const auto msg = state_code::to_string(code);
    jstring j_msg = env->NewStringUTF(msg.c_str());
    if (!j_msg) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        Logger::tag(LOG_TAG).e_fmt("NewStringUTF 失败，code=%d", code);
        env->DeleteLocalRef(callback);
        return;
    }

    Logger::tag(LOG_TAG).i("调用 Java onEventReceived");
    env->CallVoidMethod(callback, method, code, j_msg);

    if (env->ExceptionCheck()) {
        Logger::tag(LOG_TAG).w_fmt("Java onEventReceived 抛出异常，code=%d", code);
        env->ExceptionDescribe();
        env->ExceptionClear();
    }

    env->DeleteLocalRef(j_msg);
    env->DeleteLocalRef(callback);
}

void JavaCallback::on_pcm_data_to_java(int16_t *pcm, size_t samples) {
    if (!pcm || samples == 0) {
        Logger::tag(LOG_TAG).w("PCM 回调未初始化或参数无效，数据已丢弃");
        return;
    }
    if (samples > static_cast<size_t>(INT_MAX)) {
        Logger::tag(LOG_TAG).w_fmt("PCM 采样数溢出: %zu", samples);
        return;
    }

    JNIEnv *env = nullptr;
    jobject callback = nullptr;
    jmethodID method = nullptr;

    {
        std::lock_guard<std::mutex> lock(_callback_mutex);
        if (!_callback_obj || !_jvm_ptr || !_method_pcm) {
            Logger::tag(LOG_TAG).w("PCM 回调未初始化或参数无效，数据已丢弃");
            return;
        }

        int status = JNI_OK;
        env = get_thread_env(_jvm_ptr, status);
        if (!env) {
            Logger::tag(LOG_TAG).e_fmt("获取 JNIEnv 失败，status=%d", status);
            return;
        }

        method = _method_pcm;
        callback = env->NewLocalRef(_callback_obj);
        if (!callback) {
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            Logger::tag(LOG_TAG).e("创建回调局部引用失败");
            return;
        }
    }

    auto length = static_cast<jsize>(samples);
    jshortArray j_audio_buffer = env->NewShortArray(length);
    if (!j_audio_buffer) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        Logger::tag(LOG_TAG).e("NewShortArray 失败");
        env->DeleteLocalRef(callback);
        return;
    }

    env->SetShortArrayRegion(j_audio_buffer,
                             0,
                             length,
                             reinterpret_cast<const jshort *>(pcm));
    env->CallVoidMethod(callback, method, j_audio_buffer);

    if (env->ExceptionCheck()) {
        Logger::tag(LOG_TAG).w("Java onAudioReceived 抛出异常");
        env->ExceptionDescribe();
        env->ExceptionClear();
    }

    env->DeleteLocalRef(j_audio_buffer);
    env->DeleteLocalRef(callback);
}

void JavaCallback::on_g711_data_to_java(uint8_t *g711, size_t len, int type) {
    if (!g711 || len == 0) {
        Logger::tag(LOG_TAG).w("G711 回调未初始化或参数无效，数据已丢弃");
        return;
    }
    if (len > static_cast<size_t>(INT_MAX)) {
        Logger::tag(LOG_TAG).w_fmt("G711 数据长度溢出: %zu", len);
        return;
    }

    JNIEnv *env = nullptr;
    jobject callback = nullptr;
    jmethodID method = nullptr;

    {
        std::lock_guard<std::mutex> lock(_callback_mutex);
        if (!_callback_obj || !_jvm_ptr || !_method_g711) {
            Logger::tag(LOG_TAG).w("G711 回调未初始化或参数无效，数据已丢弃");
            return;
        }
        int status = JNI_OK;
        env = get_thread_env(_jvm_ptr, status);
        if (!env) {
            Logger::tag(LOG_TAG).e_fmt("获取 JNIEnv 失败，status=%d", status);
            return;
        }
        method = _method_g711;
        callback = env->NewLocalRef(_callback_obj);
        if (!callback) {
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            Logger::tag(LOG_TAG).e("创建回调局部引用失败");
            return;
        }
    }

    auto length = static_cast<jsize>(len);
    jbyteArray j_g711_buffer = env->NewByteArray(length);
    if (!j_g711_buffer) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        Logger::tag(LOG_TAG).e("NewByteArray 失败");
        env->DeleteLocalRef(callback);
        return;
    }

    env->SetByteArrayRegion(j_g711_buffer,
                            0,
                            length,
                            reinterpret_cast<const jbyte *>(g711));
    env->CallVoidMethod(callback, method, j_g711_buffer, type);

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    env->DeleteLocalRef(j_g711_buffer);
    env->DeleteLocalRef(callback);
}
