//
// Created by pengx on 2026/2/11.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_VIDEO_H264_SPLITTER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_VIDEO_H264_SPLITTER_HPP_

#include <cstdint>
#include <vector>

#include "src/global_definition.hpp"

namespace h264_splitter {
    /**
     * @brief 分割 H.264 帧为多个 NALU
     * @param frame H.264 帧数据指针
     * @param frame_size 帧数据大小
     * @param nalu_vector 输出参数，存储分割后的 NALU 列表
     * @return 分割出的 NALU 数量
     */
    size_t split_frame(const uint8_t *frame, size_t frame_size, std::vector<NALU> &nalu_vector);
}

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_VIDEO_H264_SPLITTER_HPP_
