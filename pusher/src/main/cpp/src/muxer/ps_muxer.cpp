//
// Created by pengx on 2025/12/9.
//

#include "ps_muxer.hpp"

#include <algorithm>
#include <cstring>
#include <string>

#include "src/muxer/header_builder.hpp"
#include "src/video/frame_splitter.hpp"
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
                         bool is_hevc,
                         const PsMuxer::PsMuxerCallback &callback) {
        // 添加PS头
        auto ps_header = header_builder::build_ps_pack_header(pts_90k);

        // 添加系统头和PSM
        std::vector<uint8_t> config{ };
        if (is_key_frame) {
            config = header_builder::build_system_header(VIDEO_STREAM_ID, AUDIO_STREAM_ID);
            const auto type = is_hevc ? VIDEO_STREAM_TYPE_H265 : VIDEO_STREAM_TYPE_H264;
            auto psm = header_builder::build_ps_map(type,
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
                          bool is_hevc,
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
            build_ps_packet(pes_pkt.data(),
                            pes_pkt.size(),
                            pts_90k,
                            is_key_frame,
                            true,
                            is_hevc,
                            callback);
        } else {
            size_t remaining = len;
            size_t offset = 0;

            while (remaining > 0) {
                size_t chunk_size =
                        std::min(remaining, static_cast<size_t>(MAX_PES_PAYLOAD_PER_PACKET));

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
                                is_hevc,
                                callback);

                offset += chunk_size;
                remaining -= chunk_size;
            }
        }
    }
}

void PsMuxer::set_video_codec(const std::string &codec) {
    std::lock_guard<std::mutex> lock(_muxer_mutex);
    _is_hevc = (codec == "H.265" || codec == "H265");
}

/**
 * 帧封装
 *
 * @brief 结构如下
 * @brief [00 00 00 01 SPS][00 00 00 01 PPS][00 00 00 01 IDR][00 00 01 P][00 00 01 P]
 *
 * @param annex_b 帧数据
 * @param len 帧大小
 * @param pts_90k 时间戳（90kHz）
 * */
void PsMuxer::write_video_frame(const uint8_t *annex_b, size_t len, uint64_t pts_90k) {
    std::lock_guard<std::mutex> lock(_muxer_mutex);

    std::vector<NALU> nalu_vector{ };
    const auto codec = _is_hevc ? frame_splitter::VideoCodec::H265
                                : frame_splitter::VideoCodec::H264;
    const size_t nalu_count = frame_splitter::split_frame(annex_b, len, nalu_vector, codec);
    if (nalu_count == 0) {
        Logger::tag(LOG_TAG).w("frame is empty, frame dropped");
        return;
    }

    std::vector<NALU> other_frames{ };
    std::vector<NALU> idr_frames{ };
    NALU *vps_ptr = nullptr;
    NALU *sps_ptr = nullptr;
    NALU *pps_ptr = nullptr;

    // 解析NALUs并识别SPS/PPS/IDR
    for (auto &nalu : nalu_vector) {
        if (!nalu.data) {
            continue;
        }
        if (_is_hevc) {
            // H.265：NAL头2字节，类型由splitter按6bit提取
            switch (nalu.type) {
                case 0:  // TRAIL_N
                case 1:  // TRAIL_R（P/B帧）
                    other_frames.push_back(nalu);
                    break;
                case 19: // IDR_W_RADL
                case 20: // IDR_N_LP
                    idr_frames.push_back(nalu);
                    break;
                case 32: // VPS
                    vps_ptr = &nalu;
                    _vps_cache.assign(nalu.data, nalu.data + nalu.size);
                    break;
                case 33: // SPS
                    sps_ptr = &nalu;
                    _sps_cache.assign(nalu.data, nalu.data + nalu.size);
                    break;
                case 34: // PPS
                    pps_ptr = &nalu;
                    _pps_cache.assign(nalu.data, nalu.data + nalu.size);
                    break;
                case 39: // SEI
                case 40:
                    break;
                default:
                    break;
            }
        } else {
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
                    break;
                case 8: // PPS
                    pps_ptr = &nalu;
                    _pps_cache.assign(nalu.data, nalu.data + nalu.size);
                    break;
                default:
                    break;
            }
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

        // 优先使用当前帧的参数集，否则使用缓存
        const uint8_t *vps_data = nullptr;
        size_t vps_size = 0;
        const uint8_t *sps_data = nullptr;
        size_t sps_size = 0;
        const uint8_t *pps_data = nullptr;
        size_t pps_size = 0;

        if (vps_ptr) {
            vps_data = vps_ptr->data;
            vps_size = vps_ptr->size;
        } else if (!_vps_cache.empty()) {
            vps_data = _vps_cache.data();
            vps_size = _vps_cache.size();
        }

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

        if (!sps_data || !pps_data || (_is_hevc && !vps_data)) {
            Logger::tag(LOG_TAG).w("No parameter sets available, dropping IDR frame");
            return;
        }

        // H.265：[VPS][SPS][PPS][IDR...]；H.264：[SPS][PPS][IDR...]
        if (_is_hevc) {
            pes_payload.insert(pes_payload.end(), {0x00, 0x00, 0x00, 0x01});
            pes_payload.insert(pes_payload.end(), vps_data, vps_data + vps_size);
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
                         _is_hevc,
                         _muxer_callback);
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
                             _is_hevc,
                             _muxer_callback);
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
    build_pes_packet(AUDIO_STREAM_ID, g711, len, pts_90k, false, _is_hevc, _muxer_callback);
}

void PsMuxer::release() {
    std::lock_guard<std::mutex> lock(_muxer_mutex);

    _vps_cache.clear();
    _sps_cache.clear();
    _pps_cache.clear();
    _is_waiting_for_idr = true;
    _is_idr_sent = false;
    _muxer_callback = nullptr;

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