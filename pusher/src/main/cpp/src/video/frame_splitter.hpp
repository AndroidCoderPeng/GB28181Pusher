//
// Created by pengx on 2026/2/11.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_VIDEO_FRAME_SPLITTER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_VIDEO_FRAME_SPLITTER_HPP_

#include <cstdint>
#include <vector>

#include "src/common/global_definition.hpp"

namespace frame_splitter {
    enum class VideoCodec {
        H264, H265
    };

    enum class FrameFormat {
        Unknown,
        AnnexB, //00 00 00 01 或 00 00 01 起始码
        Avcc,   // 4 字节大端 NALU 长度前缀
    };

    /**
     * @brief 分割帧为多个 NALU
     * @param frame 帧数据指针
     * @param frame_size 帧数据大小
     * @param nalu_vector 输出参数，存储分割后的 NALU 列表
     * @param codec 编码格式
     * @return 分割出的 NALU 数量
     */
    size_t split_frame(const uint8_t *frame,
                       size_t frame_size,
                       std::vector<NALU> &nalu_vector,
                       VideoCodec codec);

    /**
     * @brief 检测帧格式
     * @param frame 帧数据指针
     * @param frame_size 帧数据大小
     * @return 帧格式
     */
    FrameFormat detect_format(const uint8_t *frame, size_t frame_size);

    /**
     * @brief 将 AVCC 格式（4 字节大端长度前缀）转换为 Annex B 格式（带起始码）
     * @param avcc       AVCC 数据指针
     * @param avcc_size  AVCC 数据长度
     * @param annexB    输出参数，存储转换后的 AnnexB 数据
     * @return 转换是否成功
     */
    bool avcc_to_annexB(const uint8_t *avcc, size_t avcc_size, std::vector<uint8_t> &annexB);
}

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_VIDEO_FRAME_SPLITTER_HPP_
