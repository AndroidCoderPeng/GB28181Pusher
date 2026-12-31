//
// Created by pengx on 2025/12/9.
//

#ifndef GB28181PUSHER_SRC_MUXER_PS_MUXER_HPP
#define GB28181PUSHER_SRC_MUXER_PS_MUXER_HPP

#include <atomic>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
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

    /**
     * @brief 设置视频编码类型（H.264/H.265）。
     * @param codec 视频编码类型，支持 "h264" 或 "h265"
     * */
    void set_video_codec(const std::string &codec);

    /**
     * @brief 设置上行音频编码类型（G.711A/G.711U），决定 PSM 中的音频 Stream Type。
     * @param codec 音频编码类型，支持 "G711A"/"PCMA" 或 "G711U"/"PCMU"
     * */
    void set_audio_codec(const std::string &codec);

    /**
     * @brief 当前音频编码是否为 G.711A（PCMA）。
     * */
    [[nodiscard]] bool is_audio_alaw() const {
        return _is_audio_alaw.load(std::memory_order_relaxed);
    }

    /**
     * @brief 每封装好一帧完整的 PS 包（不含 RTP 头）触发一次输出回调。
     * @param ps                PS 包数据
     * @param length            PS 包长度
     * @param pts_90k           时间戳（90kHz 时钟）
     * */
    using PsMuxerCallback = std::function<void(const uint8_t *ps, size_t length, uint64_t pts_90k)>;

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

    /**
     * @brief 每次新的点播会话（收到 INVITE）开始时调用。
     * */
    void reset_session();

    /**
     * @brief 显式缓存视频参数集（H.264: SPS/PPS；H.265: VPS/SPS/PPS）。
     * @param csd0 H.264: [SPS][PPS]；H.265: [VPS][SPS]
     * @param csd0_len csd0 长度
     * @param csd1 H.265: [PPS]，可为空
     * @param csd1_len csd1 长度
     * */
    void cache_parameter_sets(const uint8_t *csd0,
                              size_t csd0_len,
                              const uint8_t *csd1,
                              size_t csd1_len);

    void release();

private:
    std::atomic<bool> _is_audio_alaw{true}; // 音频编码是否为 G.711A（PCMA）
    bool _is_hevc = false; // 是否为 HEVC 编码
    std::vector<uint8_t> _vps_cache{ };
    std::vector<uint8_t> _sps_cache{ };
    std::vector<uint8_t> _pps_cache{ };
    bool _is_waiting_for_idr = true; // 等待接收IDR帧
    bool _is_idr_sent = false;
    std::vector<uint8_t> _config_cache{ }; // System Header + PSM 拼接后的缓存，仅随编码参数变化
    std::mutex _muxer_mutex{ };
    PsMuxerCallback _muxer_callback;

    static std::string bytes_to_hex(const std::vector<uint8_t> &data, size_t length);
};

#endif // GB28181PUSHER_SRC_MUXER_PS_MUXER_HPP
