//
// Created by pengx on 2026/2/11.
//

#include "frame_splitter.hpp"

#include <string>

#include "src/common/logger.hpp"

#define LOG_TAG "JNI-H264Splitter"

namespace frame_splitter {
    size_t split_frame(const uint8_t *frame,
                       size_t frame_size,
                       std::vector<NALU> &nalu_vector,
                       VideoCodec codec) {
        if (frame == nullptr || frame_size == 0) {
            return 0;
        }

        nalu_vector.clear();
        size_t i = 0;

        // 查找所有起始码位置
        std::vector<size_t> start_positions;
        std::vector<size_t> start_code_lengths;

        while (i < frame_size) {
            // 检查 4 字节起始码
            if (i + 3 < frame_size &&
                    frame[i] == 0x00 &&
                    frame[i + 1] == 0x00 &&
                    frame[i + 2] == 0x00 &&
                    frame[i + 3] == 0x01) {
                start_positions.push_back(i);
                start_code_lengths.push_back(4);
                i += 4;
                continue;
            }
            // 检查 3 字节起始码
            if (i + 2 < frame_size &&
                    frame[i] == 0x00 &&
                    frame[i + 1] == 0x00 &&
                    frame[i + 2] == 0x01) {
                start_positions.push_back(i);
                start_code_lengths.push_back(3);
                i += 3;
                continue;
            }
            i++;
        }

        // 如果没找到起始码
        if (start_positions.empty()) {
            Logger::tag(LOG_TAG).w("未找到任何起始码");
            return 0;
        }

        // 根据起始码位置提取 NALU
        for (size_t idx = 0; idx < start_positions.size(); idx++) {
            size_t nalu_start = start_positions[idx] + start_code_lengths[idx];
            size_t nalu_end;

            if (idx + 1 < start_positions.size()) {
                nalu_end = start_positions[idx + 1];
            } else {
                nalu_end = frame_size;
            }

            size_t nalu_size = nalu_end - nalu_start;

            if (nalu_size > 0 && nalu_start < frame_size) {
                NALU nalu{ };
                nalu.data = const_cast<uint8_t *>(frame + nalu_start);
                nalu.size = nalu_size;
                if (codec == VideoCodec::H264) {
                    nalu.type = nalu.data[0] & 0x1F;
                } else {
                    nalu.type = (nalu.data[0] >> 1) & 0x3F; // H.265: 2字节NAL头，6bit类型
                }

                nalu_vector.push_back(nalu);
            }
        }
        return nalu_vector.size();
    }

    /**
     * 检测 H264 帧格式
     * <p>
     * Annex B：以 0x00000001 或 0x000001 起始码开头
     * <p>
     * AVCC  ：以 4 字节大端 NALU 长度开头
     *
     * @param frame
     * @param frame_size
     * @return
     */
    FrameFormat detect_format(const uint8_t *frame, size_t frame_size) {
        if (frame == nullptr || frame_size < 4) {
            return FrameFormat::Unknown;
        }

        // Annex B 起始码：3 字节 00 00 01 或 4 字节 00 00 00 01
        if (frame[0] == 0x00 && frame[1] == 0x00 && (frame[2] == 0x01
                || (frame[2] == 0x00 && frame[3] == 0x01))) {
            return FrameFormat::AnnexB;
        }

        uint32_t nalu_len = (static_cast<uint32_t>(frame[0]) << 24) |
                (static_cast<uint32_t>(frame[1]) << 16) |
                (static_cast<uint32_t>(frame[2]) << 8) |
                static_cast<uint32_t>(frame[3]);

        if (nalu_len > 0 && static_cast<size_t>(nalu_len) + 4 <= frame_size) {
            return FrameFormat::Avcc;
        }

        return FrameFormat::Unknown;
    }

    bool avcc_to_annexB(const uint8_t *avcc, size_t avcc_size, std::vector<uint8_t> &annexB) {
        if (avcc == nullptr || avcc_size == 0) {
            return false;
        }

        // 4 字节起始码
        static const uint8_t START_CODE[4] = {0x00, 0x00, 0x00, 0x01};

        annexB.clear();
        annexB.reserve(avcc_size + 64); // 预留若干起始码空间

        size_t offset = 0;
        while (offset + 4 <= avcc_size) {
            // 读取 4 字节大端长度
            uint32_t nalu_len = (static_cast<uint32_t>(avcc[offset]) << 24) |
                    (static_cast<uint32_t>(avcc[offset + 1]) << 16) |
                    (static_cast<uint32_t>(avcc[offset + 2]) << 8) |
                    static_cast<uint32_t>(avcc[offset + 3]);
            offset += 4;

            // 长度合理性校验：避免解析错误导致后续帧全部错位
            if (nalu_len == 0 || offset + nalu_len > avcc_size) {
                Logger::tag(LOG_TAG).w_fmt(
                        "Invalid AVCC NALU length=%u at offset=%zu (remaining=%zu)",
                        nalu_len,
                        offset - 4,
                        avcc_size - (offset - 4));
                return false;
            }

            // 写入起始码
            annexB.insert(annexB.end(), START_CODE, START_CODE + 4);
            // 写入 NALU 数据
            annexB.insert(annexB.end(), avcc + offset, avcc + offset + nalu_len);
            offset += nalu_len;
        }

        // 尾部不足 4 字节无法构成一个长度字段，判定为截断帧
        if (offset != avcc_size) {
            Logger::tag(LOG_TAG).w_fmt("AVCC trailing truncated bytes=%zu at offset=%zu",
                                       avcc_size - offset,
                                       offset);
            return false;
        }

        return !annexB.empty();
    }
}