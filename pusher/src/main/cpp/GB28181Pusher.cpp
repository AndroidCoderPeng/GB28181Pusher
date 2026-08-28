//
// Created by Administrator on 2026/3/23.
//

#include <android/log.h>
#include <chrono>
#include <jni.h>
#include <memory>
#include <mutex>
#include <string>

#include "src/audio/audio_processor.hpp"
#include "src/sip/sip_manager.hpp"
#include "src/stream/ps_muxer.hpp"
#include "src/logger.hpp"
#include "src/video/h264_splitter.hpp"

#define TAG "JNI-GB28181Pusher"

static std::unique_ptr<SipManager> sip_manager_ptr;
static std::mutex sip_manager_mutex;

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_register(JNIEnv *env, jobject thiz, jobject parameter,
                                             jobject callback) {
    std::lock_guard<std::mutex> lock(sip_manager_mutex);
    if (sip_manager_ptr == nullptr) {
        sip_manager_ptr = std::make_unique<SipManager>(env, callback);
    } else if (sip_manager_ptr->is_registered()) {
        sip_manager_ptr->logout();
    }
    sip_manager_ptr->login(env, parameter);
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_unregister(JNIEnv *env, jobject thiz) {
    std::lock_guard<std::mutex> lock(sip_manager_mutex);
    if (sip_manager_ptr && sip_manager_ptr->is_registered()) {
        sip_manager_ptr->logout();
    }
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_pushVideoFrameBytes(JNIEnv *env, jobject thiz, jbyteArray bytes,
                                                        jlong pts_us) {
    if (!bytes) {
        Logger::tag(TAG).e("H.264 data is null");
        return;
    }

    auto len = static_cast<jsize>(env->GetArrayLength(bytes));
    if (len <= 0) {
        Logger::tag(TAG).e("H.264 data is empty");
        return;
    }

    // 拷贝到本地 vector，避免持有 Java 端数组引用
    std::vector<uint8_t> h264_buffer(len);
    env->GetByteArrayRegion(bytes, 0, len, reinterpret_cast<jbyte *>(h264_buffer.data()));

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        Logger::tag(TAG).e("Failed to copy H264 data from Java array");
        return;
    }

    // 90kHz = 90/1000 μs，先除法避免溢出
    uint64_t pts_90kHz = static_cast<uint64_t>(pts_us / 1000) * 90;

    auto format = h264_splitter::detect_format(h264_buffer.data(), len);
    if (format == h264_splitter::H264Format::AnnexB) {
        PsMuxer::get()->write_video_frame(h264_buffer.data(), len, pts_90kHz);
        return;
    }

    if (format == h264_splitter::H264Format::Avcc) {
        std::vector<uint8_t> annex_b;
        if (!h264_splitter::avcc_to_annex_b(h264_buffer.data(), len, annex_b)) {
            Logger::tag(TAG).e("Failed to convert AVCC to Annex B");
            return;
        }
        PsMuxer::get()->write_video_frame(annex_b.data(), annex_b.size(), pts_90kHz);
        return;
    }

    Logger::tag(TAG).e("Unknown H.264 format");
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_pushVideoFrameBuffer(JNIEnv *env, jobject thiz, jobject buffer,
                                                         jint size, jlong pts_us) {
    if (!buffer) {
        Logger::tag(TAG).e("H.264 data is null");
        return;
    }

    // 90kHz = 90/1000 μs，先除法避免溢出
    uint64_t pts_90kHz = static_cast<uint64_t>(pts_us / 1000) * 90;

    // 拷贝到本地 vector
    auto *src = static_cast<uint8_t *>(env->GetDirectBufferAddress(buffer));
    const auto data_size = static_cast<size_t>(size);
    if (src == nullptr || data_size <= 4) {
        Logger::tag(TAG).e_fmt("Invalid direct buffer (addr=%p, size=%zu)", src, data_size);
        return;
    }

    std::vector<uint8_t> h264_buffer(src, src + data_size);
    const auto length = h264_buffer.size();

    auto format = h264_splitter::detect_format(h264_buffer.data(), length);
    if (format == h264_splitter::H264Format::AnnexB) {
        PsMuxer::get()->write_video_frame(h264_buffer.data(), length, pts_90kHz);
        return;
    }

    if (format == h264_splitter::H264Format::Avcc) {
        std::vector<uint8_t> annex_b;
        if (!h264_splitter::avcc_to_annex_b(h264_buffer.data(), length, annex_b)) {
            Logger::tag(TAG).e("Failed to convert AVCC to Annex B");
            return;
        }
        PsMuxer::get()->write_video_frame(annex_b.data(), annex_b.size(), pts_90kHz);
        return;
    }

    Logger::tag(TAG).e("Unknown H.264 format");
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_pushAudioOriginalFrame(JNIEnv *env,
                                                           jobject thiz,
                                                           jshortArray pcm,
                                                           jlong pts_us) {
    if (!pcm) {
        Logger::tag(TAG).e("pcm buffer is null");
        return;
    }
    auto samples = static_cast<jsize>(env->GetArrayLength(pcm));
    if (samples <= 0) {
        Logger::tag(TAG).e("pcm buffer is empty");
        return;
    }

    std::vector<int16_t> pcm_buffer(samples);
    env->GetShortArrayRegion(pcm, 0, samples, pcm_buffer.data());

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        Logger::tag(TAG).e("Failed to copy H264 data from Java array");
        return;
    }

    std::vector<uint8_t> g711_buffer(samples);
    audio_processor::pcm_to_ulaw(pcm_buffer.data(), g711_buffer.data(), samples);
    //    audio_processor::pcm_to_alaw(pcm_buffer.data(), g711_buffer.data(), samples);

    // 90kHz = 90/1000 μs，先除法避免溢出
    uint64_t pts_90kHz = static_cast<uint64_t>(pts_us / 1000) * 90;

    // 封装 G.711μ 帧
    PsMuxer::get()->write_audio_frame(g711_buffer.data(), g711_buffer.size(), pts_90kHz);
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_pushAudioEncodedFrame(JNIEnv *env,
                                                          jobject thiz,
                                                          jbyteArray audio_data,
                                                          jlong pts_us) {
    if (!audio_data) {
        Logger::tag(TAG).e("audio data is null");
        return;
    }

    auto length = static_cast<jsize>(env->GetArrayLength(audio_data));
    if (length <= 0) {
        Logger::tag(TAG).e("audio data is empty");
        return;
    }

    std::vector<uint8_t> audio_buffer(length);
    env->GetByteArrayRegion(audio_data, 0, length, reinterpret_cast<jbyte *>(audio_buffer.data()));

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        Logger::tag(TAG).e("Failed to copy audio data from Java array");
        return;
    }

    // 90kHz = 90/1000 μs，先除法避免溢出
    uint64_t pts_90kHz = static_cast<uint64_t>(pts_us / 1000) * 90;

    // 数据已是编码后的 G.711 帧，直接封装
    PsMuxer::get()->write_audio_frame(audio_buffer.data(), audio_buffer.size(), pts_90kHz);
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_releaseMuxer(JNIEnv *env, jobject thiz) {
    PsMuxer::get()->release();
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_shutdown(JNIEnv *env, jobject thiz) {
    std::lock_guard<std::mutex> lock(sip_manager_mutex);
    if (sip_manager_ptr) {
        sip_manager_ptr->shutdown();
        sip_manager_ptr.reset();  // 释放 unique_ptr
    }
}