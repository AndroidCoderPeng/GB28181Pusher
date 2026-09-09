//
// Created by pengx on 2025/12/9.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_MUXER_PS_MUXER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_MUXER_PS_MUXER_HPP_

#include <functional>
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

    void set_video_codec(const std::string &codec);

    /**
     * @brief 输出回调：每封装好一个完整的 PS 包（不含 RTP 头）触发一次。
     * @param ps                PS 包数据
     * @param length            PS 包长度
     * @param pts_90k           时间戳（90kHz 时钟）
     * @param is_key_frame      是否为关键帧（决定是否携带 System Header / PSM）
     * */
    using PsMuxerCallback = std::function<void(const uint8_t *ps,
                                               size_t length,
                                               uint64_t pts_90k,
                                               bool is_key_frame,
                                               bool is_last)>;

    /**
     * @brief 设置 PS 包输出回调。
     * @details 不设置时，默认通过 RtpSender 发送；设置后可用于单测或替换发送通道。
     * */
    void set_ps_muxer_callback(PsMuxerCallback callback) {
        std::lock_guard<std::mutex> lock(_muxer_mutex);
        _muxer_callback = std::move(callback);
    }

    void write_video_frame(const uint8_t *annex_b, size_t len, uint64_t pts_90k);

    void write_audio_frame(const uint8_t *g711, size_t len, uint64_t pts_90k);

    void release();

private:
    bool _is_hevc = false; // 是否为 HEVC 编码
    std::vector<uint8_t> _vps_cache{ };
    std::vector<uint8_t> _sps_cache{ };
    std::vector<uint8_t> _pps_cache{ };
    bool _is_waiting_for_idr = true; // 等待接收IDR帧
    bool _is_idr_sent = false;
    std::mutex _muxer_mutex{ };
    PsMuxerCallback _muxer_callback;

    std::string bytes_to_hex(const std::vector<uint8_t> &data, size_t length);
};

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_MUXER_PS_MUXER_HPP_
