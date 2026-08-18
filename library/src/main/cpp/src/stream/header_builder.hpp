//
// Created by Administrator on 2025/12/18.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_STREAM_HEADER_BUILDER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_STREAM_HEADER_BUILDER_HPP_

#include <cstdint>
#include <vector>

class HeaderBuilder {
public:
    static std::vector<uint8_t> build_pes_header(uint8_t stream_id, size_t len, uint64_t pts_90k);

    /**
     * 只要不加路数、不特殊缓冲策略，系统头就是固定值
     * */
    static std::vector<uint8_t> build_system_header(uint8_t video_stream_id,
                                                    uint8_t audio_stream_id);

    /**
     * PSM除了CRC-32之外的其他各个字节在内容（流类型、ID、长度、头部）确定的情况下，都是固定不变的
     */
    static std::vector<uint8_t> build_ps_map(uint8_t video_stream_type, uint8_t video_stream_id,
                                             uint8_t audio_stream_type, uint8_t audio_stream_id);

    static std::vector<uint8_t> build_ps_pack_header(uint64_t pts_90k);

private:
    static uint32_t calculate_crc32(const std::vector<uint8_t> &data, size_t length);
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_STREAM_HEADER_BUILDER_HPP_
