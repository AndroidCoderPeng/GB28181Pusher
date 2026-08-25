//
// Created by pengx on 2026/2/4.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_AUDIO_AUDIO_PROCESSOR_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_AUDIO_AUDIO_PROCESSOR_HPP_

#include <cstdint>

namespace audio_processor {
    /**
     * @brief 将 PCM 数据编码为 μ-law。16-bit PCM (-32768 ~ 32767) → μ-law 编码 → 8-bit (0 ~ 255)
     * @param input 输入 PCM 数据
     * @param output 输出 μ-law 数据
     * @param samples 输入 PCM 数据的采样点数
     */
     void pcm_to_ulaw(const int16_t *input, uint8_t *output, size_t samples);

    /**
     * @brief 将 μ-law 数据解码为 PCM
     * @param input 输入 μ-law 数据
     * @param output 输出 PCM 数据
     * @param samples 输入 μ-law 数据的采样点数
     */
     void ulaw_to_pcm(const uint8_t *input, int16_t *output, size_t samples);

    /**
     * @brief 将 PCM 数据编码为 A-law
     * @param input 输入 PCM 数据
     * @param output 输出 A-law 数据
     * @param samples 输入 PCM 数据的采样点数
     */
     void pcm_to_alaw(const int16_t *input, uint8_t *output, size_t samples);

    /**
     * @brief 将 A-law 数据解码为 PCM
     * @param input 输入 A-law 数据
     * @param output 输出 PCM 数据
     * @param samples 输入 A-law 数据的采样点数
     */
     void alaw_to_pcm(const uint8_t *input, int16_t *output, size_t samples);
}

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_AUDIO_AUDIO_PROCESSOR_HPP_
