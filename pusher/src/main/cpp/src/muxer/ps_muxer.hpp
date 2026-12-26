//
// Created by pengx on 2025/12/9.
//

#ifndef GB28181PUSHER_SRC_MUXER_PS_MUXER_HPP
#define GB28181PUSHER_SRC_MUXER_PS_MUXER_HPP

#include <functional>
#include <mutex>
#include <vector>

#include "src/common/global_definition.hpp"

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
     * @brief 设置网络 MTU，单位字节，走 VPN/私网 时，必须设置，否则 RTP/PS 分片按公网默认值硬编码分片导致花屏/卡顿/对讲断续
     * @param mtu 网络 MTU，单位字节
     * */
    void set_network_mtu(int mtu);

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
    bool is_audio_alaw() const {
        return _is_audio_alaw.load(std::memory_order_relaxed);
    }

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

    /**
     * @brief 每次新的点播会话（收到 INVITE）开始时调用。
     * */
    void reset_session();

    /**
     * @brief 显式缓存视频参数集（H.264: SPS/PPS；H.265: VPS/SPS/PPS）。
     * @param csd0 H.264: [SPS][PPS]；H.265: [VPS][SPS]
     * @param csd1 H.265: [PPS]，可为空
     * */
    void cache_parameter_sets(const uint8_t *csd0,
                              size_t csd0_len,
                              const uint8_t *csd1,
                              size_t csd1_len);

    void release();

private:
    std::atomic<size_t> _max_pes_payload{MAX_PES_PAYLOAD_PER_PACKET};
    std::atomic<bool> _is_audio_alaw{true}; // 音频编码是否为 G.711A（PCMA）
    bool _is_hevc = false; // 是否为 HEVC 编码
    std::vector<uint8_t> _vps_cache{ };
    std::vector<uint8_t> _sps_cache{ };
    std::vector<uint8_t> _pps_cache{ };
    bool _is_waiting_for_idr = true; // 等待接收IDR帧
    bool _is_idr_sent = false;
    std::mutex _muxer_mutex{ };
    PsMuxerCallback _muxer_callback;

    /**
     * 封装 PES 包，其实就是把 整帧的 NALU 或者 G.711μ 数据转为 PES 包，通俗来说就是将音视频同一化，方便后续封装为PS流
     *
     * PES包 = [起始码] + [PES Header] + [负载数据]
     *
     * @param stream_id 流ID
     * @param payload 负载数据（没有起始码）
     * @param len 负载大小
     * @param pts_90k 时间戳（90kHz）
     * @param is_key_frame 是否为关键帧
     * @param callback 输出回调
     * */
    void build_pes_packet(uint8_t stream_id,
                          const uint8_t *payload,
                          size_t len,
                          uint64_t pts_90k,
                          bool is_key_frame);

    /**
     * 封装 PS 包（PS Header + System Header/PSM + 单个 PES 分片）
     *
     * @param payload PES 包数据
     * @param len PES 包大小
     * @param pts_90k 时间戳（90kHz）
     * @param is_key_frame 是否关键帧首片（决定是否携带 System Header / PSM）
     * @param is_last 是否本帧最后一个 PES 分片（决定 RTP marker 位）
     */
    void build_ps_packet(const uint8_t *payload,
                         size_t len,
                         uint64_t pts_90k,
                         bool is_key_frame,
                         bool is_last);

    std::string bytes_to_hex(const std::vector<uint8_t> &data, size_t length);
};

#endif // GB28181PUSHER_SRC_MUXER_PS_MUXER_HPP
