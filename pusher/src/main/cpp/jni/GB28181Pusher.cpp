//
// Created by Administrator on 2026/3/23.
//

#include <android/log.h>
#include <chrono>
#include <exception>
#include <jni.h>
#include <memory>
#include <mutex>
#include <string>

#include "src/audio/audio_processor.hpp"
#include "src/common/logger.hpp"
#include "src/muxer/ps_muxer.hpp"
#include "src/sip/sip_manager.hpp"
#include "src/transport/rtp_sender.hpp"
#include "src/video/frame_splitter.hpp"
#include "jni/java_callback.hpp"
#include "jni/parameter_parser.hpp"

#define LOG_TAG "JNI-GB28181Pusher"

namespace {
    // 将微秒时间戳转换为 90kHz 时间戳
    uint64_t us_to_90k(uint64_t pts_us) {
        const auto x = pts_us / 1000 * 90;
        const auto y = pts_us % 1000 * 90 / 1000;
        return x + y;
    }
}

static std::shared_ptr<SipManager> sip_manager_ptr;
static std::mutex sip_manager_mutex;

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_nativeInit(JNIEnv *env, jobject thiz, jobject parameter,
                                               jobject callback) {
    try {
        // 参数解析提前到 SipManager 构造之前，结果以 C++ 值缓存
        SipParameter parsed;
        if (!parameter_parser::parse(env, parameter, parsed)) {
            JavaCallback cb;
            if (cb.initialize(env, callback)) {
                cb.on_sip_event_to_java(3005);
                cb.release(env);
            }
            return;
        }

        std::shared_ptr<SipManager> mgr;
        std::shared_ptr<SipManager> stale;
        {
            std::lock_guard<std::mutex> lock(sip_manager_mutex);
            if (sip_manager_ptr && !sip_manager_ptr->is_initialized()) {
                stale = std::move(sip_manager_ptr);
            }
            mgr = sip_manager_ptr;
        }
        stale.reset(); // 锁外析构旧实例（析构会 shutdown，可能回调/join）

        if (mgr) {
            // 已构造过：刷新回调引用 + 更新缓存的参数
            mgr->set_callback(env, callback);
            mgr->update_parameter(parsed);
            return;
        }

        // 构造会启动 SIP 事件循环，不能持锁
        auto created = std::make_shared<SipManager>(env, parsed, callback);
        {
            std::lock_guard<std::mutex> lock(sip_manager_mutex);
            if (sip_manager_ptr == nullptr) {
                sip_manager_ptr = created;
            } else {
                // 并发 init 时已有实例，多余实例锁外释放
                stale = std::move(created);
            }
            mgr = sip_manager_ptr;
        }
        stale.reset();
    } catch (const std::exception &e) {
        Logger::tag(LOG_TAG).e_fmt("init 异常: %s", e.what());
        return;
    }
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_register(JNIEnv *env, jobject thiz) {
    try {
        std::shared_ptr<SipManager> mgr;
        {
            std::lock_guard<std::mutex> lock(sip_manager_mutex);
            mgr = sip_manager_ptr;
        }

        if (!mgr || !mgr->is_initialized()) {
            Logger::tag(LOG_TAG).w("SipManager 未初始化，请先调用 GB28181Pusher.init()");
            return;
        }

        // 直接使用 init 时已解析并缓存的参数
        mgr->login();
    } catch (const std::exception &e) {
        Logger::tag(LOG_TAG).e_fmt("register 异常: %s", e.what());
        std::shared_ptr<SipManager> failed;
        {
            std::lock_guard<std::mutex> lock(sip_manager_mutex);
            failed = std::move(sip_manager_ptr);
        }
        failed.reset();
    }
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_setNetworkMtu(JNIEnv *env, jobject thiz, jint mtu) {
    RtpSender::get()->set_network_mtu(mtu);
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_unregister(JNIEnv *env, jobject thiz) {
    std::shared_ptr<SipManager> mgr;
    {
        std::lock_guard<std::mutex> lock(sip_manager_mutex);
        mgr = sip_manager_ptr;
    }

    if (!mgr) {
        return;
    }

    try {
        if (mgr->is_registered()) {
            mgr->logout();
        }
    } catch (const std::exception &e) {
        Logger::tag(LOG_TAG).e_fmt("unregister 异常: %s", e.what());
    }
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_setVideoCodec(JNIEnv *env, jobject thiz, jstring codec) {
    if (codec == nullptr) {
        Logger::tag(LOG_TAG).w("codec type is null, keep current codec");
        return;
    }

    const char *chars = env->GetStringUTFChars(codec, nullptr);
    if (chars == nullptr) {
        return;
    }
    std::string codec_str(chars);
    env->ReleaseStringUTFChars(codec, chars);

    PsMuxer::get()->set_video_codec(codec_str);
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_setAudioCodec(JNIEnv *env, jobject thiz, jstring codec) {
    if (codec == nullptr) {
        Logger::tag(LOG_TAG).w("audio codec type is null, keep current codec");
        return;
    }

    const char *chars = env->GetStringUTFChars(codec, nullptr);
    if (chars == nullptr) {
        return;
    }
    std::string codec_str(chars);
    env->ReleaseStringUTFChars(codec, chars);

    PsMuxer::get()->set_audio_codec(codec_str);
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_setVideoParameterSets(JNIEnv *env,
                                                          jobject thiz,
                                                          jbyteArray csd0,
                                                          jbyteArray csd1) {
    // 读取 jbyteArray 到 std::vector<uint8_t>
    const auto read_array = [](JNIEnv *e, jbyteArray arr, std::vector<uint8_t> &out) -> bool {
        if (arr == nullptr) {
            return false;
        }
        const auto len = static_cast<jsize>(e->GetArrayLength(arr));
        if (len <= 0) {
            return false;
        }
        out.resize(static_cast<size_t>(len));
        e->GetByteArrayRegion(arr, 0, len, reinterpret_cast<jbyte *>(out.data()));
        if (e->ExceptionCheck()) {
            e->ExceptionClear();
            return false;
        }
        return true;
    };

    std::vector<uint8_t> csd0_buffer;
    std::vector<uint8_t> csd1_buffer;
    const bool has_csd0 = read_array(env, csd0, csd0_buffer);
    const bool has_csd1 = read_array(env, csd1, csd1_buffer);
    if (!has_csd0 && !has_csd1) {
        Logger::tag(LOG_TAG).w("parameter sets empty, nothing to cache");
        return;
    }

    PsMuxer::get()->cache_parameter_sets(has_csd0 ? csd0_buffer.data() : nullptr,
                                         has_csd0 ? csd0_buffer.size() : 0,
                                         has_csd1 ? csd1_buffer.data() : nullptr,
                                         has_csd1 ? csd1_buffer.size() : 0);
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_pushVideoFrameBytes(JNIEnv *env, jobject thiz, jbyteArray bytes,
                                                        jlong pts_us) {
    if (!bytes) {
        Logger::tag(LOG_TAG).w("frame data is null, frame dropped");
        return;
    }

    auto len = static_cast<jsize>(env->GetArrayLength(bytes));
    if (len <= 0) {
        Logger::tag(LOG_TAG).w("frame data is empty, frame dropped");
        return;
    }

    // 拷贝到本地 vector，避免持有 Java 端数组引用
    std::vector<uint8_t> h264_buffer(len);
    env->GetByteArrayRegion(bytes, 0, len, reinterpret_cast<jbyte *>(h264_buffer.data()));

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        Logger::tag(LOG_TAG).e("Failed to copy H264 data from Java array");
        return;
    }

    uint64_t pts_90kHz = us_to_90k(pts_us);

    auto format = frame_splitter::detect_format(h264_buffer.data(), len);
    if (format == frame_splitter::FrameFormat::AnnexB) {
        PsMuxer::get()->write_video_frame(h264_buffer.data(), len, pts_90kHz);
        return;
    }

    if (format == frame_splitter::FrameFormat::Avcc) {
        std::vector<uint8_t> annexB;
        if (!frame_splitter::avcc_to_annexB(h264_buffer.data(), len, annexB)) {
            Logger::tag(LOG_TAG).w("Failed to convert AVCC to Annex B, frame dropped");
            return;
        }
        PsMuxer::get()->write_video_frame(annexB.data(), annexB.size(), pts_90kHz);
        return;
    }

    Logger::tag(LOG_TAG).w("Unknown frame format, frame dropped");
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_pushVideoFrameBuffer(JNIEnv *env, jobject thiz, jobject buffer,
                                                         jint size, jlong pts_us) {
    if (!buffer) {
        Logger::tag(LOG_TAG).w("frame direct buffer is null, frame dropped");
        return;
    }

    if (size <= 4) {
        Logger::tag(LOG_TAG).w_fmt("Invalid frame size: %d, frame dropped", size);
        return;
    }

    uint64_t pts_90kHz = us_to_90k(pts_us);

    // 拷贝到本地 vector
    auto *src = static_cast<uint8_t *>(env->GetDirectBufferAddress(buffer));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        Logger::tag(LOG_TAG).w("GetDirectBufferAddress failed, frame dropped");
        return;
    }

    const jlong capacity = env->GetDirectBufferCapacity(buffer);
    if (src == nullptr || capacity < static_cast<jlong>(size)) {
        Logger::tag(LOG_TAG).w_fmt(
                "Invalid direct buffer (addr=%p, size=%d, capacity=%lld), frame dropped",
                src,
                size,
                static_cast<long long>(capacity));
        return;
    }

    const auto data_size = static_cast<size_t>(size);
    std::vector<uint8_t> frame_buffer(src, src + data_size);
    const auto length = frame_buffer.size();

    auto format = frame_splitter::detect_format(frame_buffer.data(), length);
    if (format == frame_splitter::FrameFormat::AnnexB) {
        PsMuxer::get()->write_video_frame(frame_buffer.data(), length, pts_90kHz);
        return;
    }

    if (format == frame_splitter::FrameFormat::Avcc) {
        std::vector<uint8_t> annexB;
        if (!frame_splitter::avcc_to_annexB(frame_buffer.data(), length, annexB)) {
            Logger::tag(LOG_TAG).w("Failed to convert AVCC to Annex B, frame dropped");
            return;
        }
        PsMuxer::get()->write_video_frame(annexB.data(), annexB.size(), pts_90kHz);
        return;
    }

    Logger::tag(LOG_TAG).w("Unknown frame format, frame dropped");
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_pushAudioOriginalFrame(JNIEnv *env,
                                                           jobject thiz,
                                                           jshortArray pcm,
                                                           jlong pts_us) {
    if (!pcm) {
        Logger::tag(LOG_TAG).w("pcm buffer is null, frame dropped");
        return;
    }
    auto samples = static_cast<jsize>(env->GetArrayLength(pcm));
    if (samples <= 0) {
        Logger::tag(LOG_TAG).w("pcm buffer is empty, frame dropped");
        return;
    }

    std::vector<int16_t> pcm_buffer(samples);
    env->GetShortArrayRegion(pcm, 0, samples, pcm_buffer.data());

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        Logger::tag(LOG_TAG).e("Failed to copy PCM data from Java array");
        return;
    }

    std::vector<uint8_t> g711_buffer(samples);
    if (PsMuxer::get()->is_audio_alaw()) {
        audio_processor::pcm_to_alaw(pcm_buffer.data(), samples, g711_buffer.data());
    } else {
        audio_processor::pcm_to_ulaw(pcm_buffer.data(), samples, g711_buffer.data());
    }

    uint64_t pts_90kHz = us_to_90k(pts_us);

    // 封装 G.711 帧（A/μ律由 setAudioCodec 决定）
    PsMuxer::get()->write_audio_frame(g711_buffer.data(), g711_buffer.size(), pts_90kHz);
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_pushAudioEncodedFrame(JNIEnv *env,
                                                          jobject thiz,
                                                          jbyteArray audio_data,
                                                          jlong pts_us) {
    if (!audio_data) {
        Logger::tag(LOG_TAG).w("audio data is null, frame dropped");
        return;
    }

    auto length = static_cast<jsize>(env->GetArrayLength(audio_data));
    if (length <= 0) {
        Logger::tag(LOG_TAG).w("audio data is empty, frame dropped");
        return;
    }

    std::vector<uint8_t> audio_buffer(length);
    env->GetByteArrayRegion(audio_data, 0, length, reinterpret_cast<jbyte *>(audio_buffer.data()));

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        Logger::tag(LOG_TAG).e("Failed to copy audio data from Java array");
        return;
    }

    uint64_t pts_90kHz = us_to_90k(pts_us);

    // 数据已是编码后的 G.711 帧，直接封装
    PsMuxer::get()->write_audio_frame(audio_buffer.data(), audio_buffer.size(), pts_90kHz);
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_setAudioOutput(JNIEnv *env, jobject thiz, jboolean need_g711) {
    std::shared_ptr<SipManager> mgr;
    {
        std::lock_guard<std::mutex> lock(sip_manager_mutex);
        mgr = sip_manager_ptr;
    }

    if (!mgr) {
        return;
    }

    try {
        if (mgr->is_registered()) {
            mgr->set_audio_output(need_g711);
        }
    } catch (const std::exception &e) {
        Logger::tag(LOG_TAG).e_fmt("setAudioOutput 异常: %s", e.what());
    }
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_releaseMuxer(JNIEnv *env, jobject thiz) {
    PsMuxer::get()->release();
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_shutdown(JNIEnv *env, jobject thiz) {
    std::shared_ptr<SipManager> mgr;
    {
        std::lock_guard<std::mutex> lock(sip_manager_mutex);
        mgr = std::move(sip_manager_ptr);
    }

    if (!mgr) {
        return;
    }

    try {
        mgr->shutdown();
    } catch (const std::exception &e) {
        Logger::tag(LOG_TAG).e_fmt("shutdown 异常: %s", e.what());
    }
    mgr.reset(); // 锁外析构
}