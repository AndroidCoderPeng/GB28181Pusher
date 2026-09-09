//
// Created by pengx on 2026/2/11.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_VIDEO_FRAME_SPLITTER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_VIDEO_FRAME_SPLITTER_HPP_

#include <cstdint>
#include <vector>

#include "src/global_definition.hpp"

namespace frame_splitter {
    enum class H264Format {
        Unknown,
        AnnexB, //00 00 00 01 或 00 00 01 起始码
        Avcc,   // 4 字节大端 NALU 长度前缀
    };

    /**
     * @brief 分割 H.264 帧为多个 NALU
     * @param frame H.264 帧数据指针
     * @param frame_size 帧数据大小
     * @param nalu_vector 输出参数，存储分割后的 NALU 列表
     * @return 分割出的 NALU 数量
     */
    size_t split_frame(const uint8_t *frame, size_t frame_size, std::vector<NALU> &nalu_vector);

    /**
     * @brief 检测 H.264 帧格式
     * @param frame H.264 帧数据指针
     * @param frame_size 帧数据大小
     * @return H.264 帧格式
     */
    H264Format detect_format(const uint8_t *frame, size_t frame_size);

    /**
     * @brief 将 AVCC 格式（4 字节大端长度前缀）转换为 Annex B 格式（带起始码）
     * @param avcc       AVCC 数据指针
     * @param avcc_size  AVCC 数据长度
     * @param annex_b    输出参数，存储转换后的 Annex B 数据
     * @return 转换是否成功
     */
    bool avcc_to_annex_b(const uint8_t *avcc, size_t avcc_size, std::vector<uint8_t> &annex_b);
}

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_VIDEO_FRAME_SPLITTER_HPP_
