//
// Created by pengx on 2025/12/9.
//

#include "ps_muxer.hpp"

#include <algorithm>
#include <cstring>
#include <string>

#include "src/muxer/header_builder.hpp"
#include "src/video/h264_splitter.hpp"
#include "src/logger.hpp"
#include "src/rtp_sender.hpp"

#define LOG_TAG "JNI-PsMuxer"

namespace {
    /**
     * 封装 PS 包，其实就是把 PES 包转为 PS 包，通俗来说就是将音视频同一化，方便后续封装为PS流
     *
     * PS 包 = [起始码] + [PS Header] + [System Header(仅IDR帧)] + [PSM(仅IDR帧)] + [PES 包]
     *
     * @param payload PES 包数据
     * @param len PES 包大小
     * @param pts_90k 时间戳（90kHz）
     * @param is_key_frame 是否为关键帧（决定是否携带 System Header / PSM，分片时贯穿每一片）
     * @param is_last 是否为最后一包（决定 RTP marker 位）
     * @param callback 输出回调
     * */
    void build_ps_packet(const uint8_t *payload,
                         size_t len,
                         uint64_t pts_90k,
                         bool is_key_frame,
                         bool is_last,
                         const PsMuxer::PsMuxerCallback &callback) {
        // 添加PS头
        auto ps_header = header_builder::build_ps_pack_header(pts_90k);

        // 添加系统头和PSM
        std::vector<uint8_t> config{ };
        if (is_key_frame) {
            config = header_builder::build_system_header(VIDEO_STREAM_ID, AUDIO_STREAM_ID);
            auto psm = header_builder::build_ps_map(VIDEO_STREAM_TYPE,
                                                    VIDEO_STREAM_ID,
                                                    AUDIO_STREAM_TYPE,
                                                    AUDIO_STREAM_ID);
            config.insert(config.end(), psm.begin(), psm.end());
        }

        // 封装 PS 包
        size_t total_size = ps_header.size() + config.size() + len;
        std::vector<uint8_t> ps_pkt(total_size);

        size_t offset = 0;
        memcpy(ps_pkt.data() + offset, ps_header.data(), ps_header.size());
        offset += ps_header.size();

        // 添加 System Header 和 PSM（如果存在）
        if (!config.empty()) {
            memcpy(ps_pkt.data() + offset, config.data(), config.size());
            offset += config.size();
        }

        // 添加 PES 载荷数据
        memcpy(ps_pkt.data() + offset, payload, len);

        if (callback) {
            callback(ps_pkt.data(), ps_pkt.size(), is_key_frame, pts_90k, is_last);
        } else {
            // 未设置输出回调时包被丢弃，通常是还没建立会话就推流
            Logger::tag(LOG_TAG).w("callback is null, ps packet dropped");
        }
    }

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
                          const size_t len,
                          uint64_t pts_90k,
                          bool is_key_frame,
                          const PsMuxer::PsMuxerCallback &callback) {
        // 如果负载小于阈值，直接封装成一个 PS 包
        if (len <= MAX_PES_PAYLOAD_PER_PACKET) {
            auto pes_header = header_builder::build_pes_header(stream_id, len, pts_90k);

            // 不必管是SPS/PPS/G.711μ/IDR/P，这些都是PES的载荷，载荷位置 = 动态的，由第9字节决定。
            std::vector<uint8_t> pes_pkt(pes_header.size() + len); // pes_header + 负载数据

            // 添加 PES header
            std::copy(pes_header.begin(), pes_header.end(), pes_pkt.begin());

            // 添加载荷数据
            std::memcpy(pes_pkt.data() + pes_header.size(), payload, len);

            // 封装PS包（单包即最后一包）
            build_ps_packet(pes_pkt.data(), pes_pkt.size(), pts_90k, is_key_frame, true, callback);
        } else {
            size_t remaining = len;
            size_t offset = 0;

            while (remaining > 0) {
                size_t chunk_size = std::min(remaining,
                                             static_cast<size_t>(MAX_PES_PAYLOAD_PER_PACKET));

                // 为每个分片构建PES包
                std::vector<uint8_t> pes_header = header_builder::build_pes_header(stream_id,
                                                                                   chunk_size,
                                                                                   pts_90k);
                std::vector<uint8_t> pes_pkt(pes_header.size() + chunk_size);

                std::copy(pes_header.begin(), pes_header.end(), pes_pkt.begin());
                std::memcpy(pes_pkt.data() + pes_header.size(), payload + offset, chunk_size);

                // 是否最后一包：只有最后一包设置 RTP marker 位（帧结束）
                bool is_last = (remaining <= MAX_PES_PAYLOAD_PER_PACKET);

                // is_key_frame 贯穿每一片（保持 System Header / PSM）
                build_ps_packet(pes_pkt.data(),
                                pes_pkt.size(),
                                pts_90k,
                                is_key_frame,
                                is_last,
                                callback);

                offset += chunk_size;
                remaining -= chunk_size;
            }
        }
    }
}

/**
 * H.264 帧封装
 *
 * @brief 结构如下
 * @brief [00 00 00 01 SPS][00 00 00 01 PPS][00 00 00 01 IDR][00 00 01 P][00 00 01 P]
 *
 * @param h264 H.264 帧数据
 * @param len H.264 帧大小
 * @param pts_90k 时间戳（90kHz）
 * */
void PsMuxer::write_video_frame(const uint8_t *h264, size_t len, uint64_t pts_90k) {
    std::lock_guard<std::mutex> lock(_muxer_mutex);

    std::vector<NALU> nalu_vector{ };
    const size_t nalu_count = h264_splitter::split_frame(h264, len, nalu_vector);
    if (nalu_count == 0) {
        Logger::tag(LOG_TAG).w("H.264 frame is empty, frame dropped");
        return;
    }

    std::vector<NALU> other_frames{ };
    std::vector<NALU> idr_frames{ };
    NALU *sps_ptr = nullptr;
    NALU *pps_ptr = nullptr;

    // 解析NALUs并识别SPS/PPS/IDR
    for (auto &nalu : nalu_vector) {
        if (!nalu.data)
            continue;
        switch (nalu.type) {
            case 1: // 非IDR帧（P帧）
                other_frames.push_back(nalu);
                break;
            case 5: // IDR帧
                idr_frames.push_back(nalu);
                break;
            case 6: // SEI
                break;
            case 7: // SPS
                sps_ptr = &nalu;
                _sps_cache.assign(nalu.data, nalu.data + nalu.size);
                Logger::tag(LOG_TAG).d_box()
                        .add_fmt("保存SPS，大小=%zu", _sps_cache.size())
                        .add_fmt("所有字节: %s",
                                 bytes_to_hex(_sps_cache, _sps_cache.size()).c_str())
                        .print();
                break;
            case 8: // PPS
                pps_ptr = &nalu;
                _pps_cache.assign(nalu.data, nalu.data + nalu.size);
                Logger::tag(LOG_TAG).d_box()
                        .add_fmt("保存PPS，大小=%zu", _pps_cache.size())
                        .add_fmt("所有字节: %s",
                                 bytes_to_hex(_pps_cache, _pps_cache.size()).c_str())
                        .print();
                break;
            default:
                break;
        }
    }

    // 等待接收到第一个IDR帧才开始处理
    if (_is_waiting_for_idr) {
        if (idr_frames.empty()) {
            Logger::tag(LOG_TAG).i("Waiting for first IDR frame, dropping current frame");
            return;
        }
        _is_waiting_for_idr = false;
        Logger::tag(LOG_TAG).i("First IDR frame received, starting stream");
    }

    // 如果是关键帧（包含IDR）
    if (!idr_frames.empty()) {
        std::vector<uint8_t> pes_payload;

        // 优先使用当前帧的SPS/PPS，否则使用缓存
        const uint8_t *sps_data = nullptr;
        size_t sps_size = 0;
        const uint8_t *pps_data = nullptr;
        size_t pps_size = 0;

        if (sps_ptr) {
            sps_data = sps_ptr->data;
            sps_size = sps_ptr->size;
        } else if (!_sps_cache.empty()) {
            sps_data = _sps_cache.data();
            sps_size = _sps_cache.size();
        }

        if (pps_ptr) {
            pps_data = pps_ptr->data;
            pps_size = pps_ptr->size;
        } else if (!_pps_cache.empty()) {
            pps_data = _pps_cache.data();
            pps_size = _pps_cache.size();
        }

        if (!sps_data || !pps_data) {
            Logger::tag(LOG_TAG).w("No SPS/PPS available, dropping IDR frame");
            return;
        }

        // 添加 SPS（带起始码）
        pes_payload.insert(pes_payload.end(), {0x00, 0x00, 0x00, 0x01});
        pes_payload.insert(pes_payload.end(), sps_data, sps_data + sps_size);

        // 添加 PPS（带起始码）
        pes_payload.insert(pes_payload.end(), {0x00, 0x00, 0x00, 0x01});
        pes_payload.insert(pes_payload.end(), pps_data, pps_data + pps_size);

        // 添加所有IDR帧（带起始码）
        for (const auto &idr : idr_frames) {
            pes_payload.insert(pes_payload.end(), {0x00, 0x00, 0x00, 0x01});
            pes_payload.insert(pes_payload.end(), idr.data, idr.data + idr.size);
        }

        // 封装IDR帧为PES包（标记为关键帧）
        build_pes_packet(VIDEO_STREAM_ID,
                         pes_payload.data(),
                         pes_payload.size(),
                         pts_90k,
                         true,
                         _px_muxer_callback);
        _is_idr_sent = true;
    } else if (!other_frames.empty()) {
        // 处理非IDR帧（P/B帧）
        std::vector<uint8_t> pes_payload;

        for (const auto &nalu : other_frames) {
            // 添加起始码 + NALU payload
            pes_payload.insert(pes_payload.end(), {0x00, 0x00, 0x00, 0x01});
            pes_payload.insert(pes_payload.end(), nalu.data, nalu.data + nalu.size);
        }

        if (!pes_payload.empty()) {
            // 封装非关键帧为PES包
            build_pes_packet(VIDEO_STREAM_ID,
                             pes_payload.data(),
                             pes_payload.size(),
                             pts_90k,
                             false,
                             _px_muxer_callback);
        }
    } else {
        Logger::tag(LOG_TAG).w("没有IDR帧也没有P帧");
    }
}

/**
 * G.711 帧封装
 * */
void PsMuxer::write_audio_frame(const uint8_t *g711, size_t len, uint64_t pts_90k) {
    std::lock_guard<std::mutex> lock(_muxer_mutex);
    // 第一个视频 IDR 帧发送前，丢弃所有音频帧（防止先听到声音却看不到画面）
    if (!_is_idr_sent) {
        return;
    }
    // 封装 PES 包
    build_pes_packet(AUDIO_STREAM_ID, g711, len, pts_90k, false, _px_muxer_callback);
}

void PsMuxer::release() {
    std::lock_guard<std::mutex> lock(_muxer_mutex);

    _sps_cache.clear();
    _pps_cache.clear();
    _is_waiting_for_idr = true;
    _is_idr_sent = false;
    _px_muxer_callback = nullptr;

    Logger::tag(LOG_TAG).i("PsMuxer released");
}

std::string PsMuxer::bytes_to_hex(const std::vector<uint8_t> &data, size_t length) {
    if (data.empty() || length == 0) {
        return "";
    }
    std::string str;
    size_t len = std::min(length, data.size());
    str.reserve(len * 3);
    for (size_t i = 0; i < len; i++) {
        char hex_byte[4];
        snprintf(hex_byte, sizeof(hex_byte), "%02X", data[i]);
        str += hex_byte;
        if (i < len - 1)
            str += " ";  // 只在中间加空格，末尾不加
    }
    return str;
}