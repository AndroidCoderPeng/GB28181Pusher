//
// Created by Administrator on 2026/3/23.
//

#include <android/bitmap.h>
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
#include "h264_splitter.hpp"
#include "libyuv.h"

#define TAG "JNI-GB28181Pusher"

// 预分配旋转缓冲区（线程局部存储，最大支持 2K 分辨率）
static constexpr int MAX_WIDTH = 2560;
static constexpr int MAX_HEIGHT = 1440;
static constexpr int MAX_YUV_SIZE = MAX_WIDTH * MAX_HEIGHT * 3 / 2;

// 线程局部存储，每个线程有自己的缓冲区，避免竞争
thread_local static std::vector<uint8_t> i420_src;
thread_local static std::vector<uint8_t> i420_dst;
thread_local static bool buffers_initialized = false;

static void ensure_buffers_initialized() {
    if (!buffers_initialized) {
        i420_src.resize(MAX_YUV_SIZE);
        i420_dst.resize(MAX_YUV_SIZE);
        buffers_initialized = true;
    }
}

static std::unique_ptr<SipManager> sip_manager_ptr;
static std::mutex sip_manager_mutex;

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_register(JNIEnv *env, jobject thiz, jobject parameter,
                                             jobject callback) {
    std::lock_guard<std::mutex> lock(sip_manager_mutex);
    if (sip_manager_ptr == nullptr) {
        sip_manager_ptr = std::make_unique<SipManager>(env, callback, parameter);
    } else if (sip_manager_ptr->is_registered()) {
        sip_manager_ptr->logout();
    }
    sip_manager_ptr->login();
}

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_unregister(JNIEnv *env, jobject thiz) {
    std::lock_guard<std::mutex> lock(sip_manager_mutex);
    if (sip_manager_ptr && sip_manager_ptr->is_registered()) {
        sip_manager_ptr->logout();
    }
}

///////////////////////////////////////////////////////////////////////////////////////

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_rotateYuv(JNIEnv *env, jobject thiz, jobject input,
                                              jint width, jint height, jint rotate,
                                              jobject output) {
    // 记录开始时间
    auto start_time = std::chrono::high_resolution_clock::now();

    if (!input || !output || width <= 0 || height <= 0) {
        Logger::tag(TAG).e("Invalid input parameters");
        return;
    }

    // 获取 Direct Buffer 地址（无拷贝）
    auto *input_ptr = static_cast<uint8_t *>(env->GetDirectBufferAddress(input));
    auto *output_ptr = static_cast<uint8_t *>(env->GetDirectBufferAddress(output));

    if (!input_ptr || !output_ptr) {
        Logger::tag(TAG).e("Failed to get direct buffer address");
        return;
    }

    // 验证旋转角度
    if (rotate != 0 && rotate != 90 && rotate != 180 && rotate != 270) {
        Logger::tag(TAG).e_fmt("Invalid rotation angle: %d, only 0/90/180/270 supported", rotate);
        return;
    }

    // 计算旋转后的宽高
    int dst_width = (rotate == 90 || rotate == 270) ? height : width;
    int dst_height = (rotate == 90 || rotate == 270) ? width : height;

    // 0度旋转：直接复制，避免格式转换
    if (rotate == 0) {
        int y_size = width * height;
        int uv_size = y_size / 2;
        memcpy(output_ptr, input_ptr, y_size + uv_size);
        return;
    }

    // 确保缓冲区已初始化（只执行一次）
    ensure_buffers_initialized();

    int y_size = width * height;
    int uv_size = y_size / 4;

    // 使用预分配的缓冲区（无需重新分配内存）
    uint8_t *src_y = i420_src.data();
    uint8_t *src_u = src_y + y_size;
    uint8_t *src_v = src_u + uv_size;

    uint8_t *dst_y = i420_dst.data();
    uint8_t *dst_u = dst_y + dst_width * dst_height;
    uint8_t *dst_v = dst_u + dst_width * dst_height / 4;

    // 1. NV21 -> I420
    int ret = libyuv::NV21ToI420(input_ptr, width,
                                 input_ptr + y_size, width,
                                 src_y, width,
                                 src_u, width / 2,
                                 src_v, width / 2,
                                 width, height);
    if (ret != 0) {
        Logger::tag(TAG).e("NV21ToI420 failed");
        return;
    }

    // 2. 旋转 I420
    ret = libyuv::I420Rotate(src_y, width,
                             src_u, width / 2,
                             src_v, width / 2,
                             dst_y, dst_width,
                             dst_u, dst_width / 2,
                             dst_v, dst_width / 2,
                             width, height, static_cast<libyuv::RotationMode>(rotate));
    if (ret != 0) {
        Logger::tag(TAG).e("I420Rotate failed");
        return;
    }

    // 3. I420 -> NV21
    ret = libyuv::I420ToNV21(dst_y, dst_width,
                             dst_u, dst_width / 2,
                             dst_v, dst_width / 2,
                             output_ptr, dst_width,
                             output_ptr + dst_width * dst_height, dst_width,
                             dst_width, dst_height);
    if (ret != 0) {
        Logger::tag(TAG).e("I420ToNV21 failed");
    }
}

///////////////////////////////////////////////////////////////////////////////////////

extern "C"
JNIEXPORT void JNICALL
Java_com_pengxh_media_GB28181Pusher_addOverlay(JNIEnv *env, jobject thiz, jbyteArray input,
                                               jint width, jint height, jobject overlay,
                                               jint x, jint y, jbyteArray output) {
    // 锁定 Bitmap 获取像素
    AndroidBitmapInfo info;
    void *pixels = nullptr;

    AndroidBitmap_getInfo(env, overlay, &info);
    AndroidBitmap_lockPixels(env, overlay, &pixels);

    // 获取 NV21 数据
    jbyte *input_ptr = env->GetByteArrayElements(input, nullptr);
    jbyte *output_ptr = env->GetByteArrayElements(output, nullptr);

    // 拷贝原始帧
    memcpy(output_ptr, input_ptr, width * height * 3 / 2);

    // 叠加 Bitmap 到 Y 平面
    auto *yPlane = (uint8_t *) output_ptr;
    auto *bitmapPixels = (uint32_t *) pixels;

    for (int row = 0; row < info.height && (y + row) < height; row++) {
        for (int col = 0; col < info.width && (x + col) < width; col++) {
            uint32_t pixel = bitmapPixels[row * info.width + col];
            uint8_t alpha = (pixel >> 24) & 0xFF;

            if (alpha > 128) {  // 半透明阈值
                // 提取灰度值（用于Y平面）
                uint8_t r = (pixel >> 16) & 0xFF;
                uint8_t g = (pixel >> 8) & 0xFF;
                uint8_t b = pixel & 0xFF;
                auto gray = (uint8_t) (0.299 * r + 0.587 * g + 0.114 * b);

                // 叠加到 Y 平面
                int dstY = y + row;
                int dstX = x + col;
                if (dstY < height && dstX < width) {
                    yPlane[dstY * width + dstX] = gray;
                }
            }
        }
    }

    // 清理
    AndroidBitmap_unlockPixels(env, overlay);
    env->ReleaseByteArrayElements(input, input_ptr, JNI_ABORT);
    env->ReleaseByteArrayElements(output, output_ptr, 0);
}
////////////////////////////////////////////////////////////////////////////////////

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