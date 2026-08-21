//
// Created by pengx on 2025/12/9.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_STREAM_PS_MUXER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_STREAM_PS_MUXER_HPP_

#include <mutex>
#include <vector>

/**
 * PS 的基本单位包括：
 *  - Pack Header（包头）：表明数据块的起始点，包含时间基准（SCR）和多路复用速率。
 *  - System Header（系统头）：描述流的同步要求，如缓冲区大小、多流特性（可选部分）。
 *  - PES（Packetized Elementary Stream）：最小的视频或音频负载单位。
 * */
class PsMuxer {
public:
    PsMuxer() = default;

    static PsMuxer *get() {
        static PsMuxer instance;
        return &instance;
    }

    PsMuxer(const PsMuxer &) = delete;

    PsMuxer &operator=(const PsMuxer &) = delete;

    void write_video_frame(const uint8_t *h264, size_t len, uint64_t pts_90k);

    void write_audio_frame(const uint8_t *mulaw, size_t len, uint64_t pts_90k);

    void release();

private:
    std::vector<uint8_t> _sps_cache{ };
    std::vector<uint8_t> _pps_cache{ };
    bool _is_waiting_for_idr = true; // 等待接收IDR帧
    bool _is_idr_sent = false;
    std::mutex _muxer_mutex{ };

    std::string bytes_to_hex(const std::vector<uint8_t> &data, size_t length);
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_STREAM_PS_MUXER_HPP_
