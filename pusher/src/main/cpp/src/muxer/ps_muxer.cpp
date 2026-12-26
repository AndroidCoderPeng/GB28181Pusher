//
// Created by pengx on 2025/12/9.
//

#include "ps_muxer.hpp"

#include <algorithm>
#include <cstring>
#include <string>

#include "src/common/logger.hpp"
#include "src/muxer/header_builder.hpp"
#include "src/transport/rtp_sender.hpp"
#include "src/video/frame_splitter.hpp"

#define LOG_TAG "JNI-PsMuxer"

void PsMuxer::set_network_mtu(int mtu) {
    // IP(20)+UDP(8)+RTP(12)+PS(14)+SysHdr(20)+PSM(24)+PES(14)
    constexpr int kMaxProtocolOverhead = 112;
    constexpr int kMinPesPayload = 100;       // 低于此值没有分片意义，按无效 MTU 处理

    if (mtu <= 0) {
        _max_pes_payload = MAX_PES_PAYLOAD_PER_PACKET;
        Logger::tag(LOG_TAG).d_fmt("network mtu=%d, 使用默认 max_pes_payload=%zu",
                                   mtu, _max_pes_payload.load());
        return;
    }

    // 钳到 1500：既避免超过 _rtp_buffer(1412)，也保证不超过原宏上限
    const int effective_mtu = std::min(mtu, 1500);
    const int available = effective_mtu - kMaxProtocolOverhead;
    if (available < kMinPesPayload) {
        // 极小 MTU 无法容纳最小 PS/PES 分片：回退默认值，避免 chunk_size=0 死循环
        Logger::tag(LOG_TAG).w_fmt("network mtu=%d 过小，回退默认 max_pes_payload=%d",
                                   mtu, MAX_PES_PAYLOAD_PER_PACKET);
        _max_pes_payload = MAX_PES_PAYLOAD_PER_PACKET;
        return;
    }

    _max_pes_payload = std::min(static_cast<size_t>(available),
                                static_cast<size_t>(MAX_PES_PAYLOAD_PER_PACKET));
    Logger::tag(LOG_TAG).d_fmt("network mtu=%d, effective=%d, max_pes_payload=%zu",
                               mtu, effective_mtu, _max_pes_payload.load());
}

void PsMuxer::set_video_codec(const std::string &codec) {
    std::lock_guard<std::mutex> lock(_muxer_mutex);
    const bool is_hevc = (codec == "H.265" || codec == "H265");
    if (is_hevc == _is_hevc) {
        return;
    }
    _is_hevc = is_hevc;
    _vps_cache.clear();
    _sps_cache.clear();
    _pps_cache.clear();
    _is_waiting_for_idr = true;
    _is_idr_sent = false;
}

void PsMuxer::set_audio_codec(const std::string &codec) {
    const bool is_alaw = !(codec == "G711U" || codec == "PCMU");
    _is_audio_alaw.store(is_alaw, std::memory_order_relaxed);
    Logger::tag(LOG_TAG).d_fmt("audio codec=%s, stream_type=0x%02X",
                               codec.c_str(),
                               is_alaw ? AUDIO_STREAM_TYPE_G711A : AUDIO_STREAM_TYPE_G711U);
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
    for (auto &nalu: nalu_vector) {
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
                default:
                    // SEI(39/40)及其他未知类型直接丢弃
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

        // H.265：[VPS][SPS][PPS][IDR...]
        // H.264：[SPS][PPS][IDR...]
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
        for (const auto &idr: idr_frames) {
            pes_payload.insert(pes_payload.end(), {0x00, 0x00, 0x00, 0x01});
            pes_payload.insert(pes_payload.end(), idr.data, idr.data + idr.size);
        }

        // 封装IDR帧为PES包（标记为关键帧）
        build_pes_packet(VIDEO_STREAM_ID,
                         pes_payload.data(),
                         pes_payload.size(),
                         pts_90k,
                         true);
        _is_idr_sent = true;
    } else if (!other_frames.empty()) {
        // 处理非IDR帧（P/B帧）
        std::vector<uint8_t> pes_payload;

        for (const auto &nalu: other_frames) {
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
                             false);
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
    build_pes_packet(AUDIO_STREAM_ID, g711, len, pts_90k, false);
}

void PsMuxer::build_pes_packet(uint8_t stream_id,
                               const uint8_t *payload,
                               size_t len,
                               uint64_t pts_90k,
                               bool is_key_frame) {
    const auto max_pes_payload = _max_pes_payload.load();
    if (payload == nullptr || len == 0 || max_pes_payload == 0) {
        Logger::tag(LOG_TAG).e("PES 分片上限为 0 或数据为空，丢弃当前包");
        return;
    }

    // 如果负载小于阈值，直接封装成一个 PS 包
    if (len <= max_pes_payload) {
        auto pes_header = header_builder::build_pes_header(stream_id, len, pts_90k);

        // 不必管是SPS/PPS/G.711μ/IDR/P，这些都是PES的载荷，载荷位置 = 动态的，由第9字节决定。
        std::vector<uint8_t> pes_pkt(pes_header.size() + len); // pes_header + 负载数据

        // 添加 PES header
        std::copy(pes_header.begin(), pes_header.end(), pes_pkt.begin());

        // 添加载荷数据
        std::memcpy(pes_pkt.data() + pes_header.size(), payload, len);

        // 封装PS包（单包即最后一包）
        build_ps_packet(pes_pkt.data(), pes_pkt.size(), pts_90k, is_key_frame, true);
    } else {
        size_t remaining = len;
        size_t offset = 0;

        while (remaining > 0) {
            size_t chunk_size = std::min(remaining, max_pes_payload);

            // 为每个分片构建PES包
            std::vector<uint8_t> pes_header = header_builder::build_pes_header(stream_id,
                                                                               chunk_size,
                                                                               pts_90k);
            std::vector<uint8_t> pes_pkt(pes_header.size() + chunk_size);

            std::copy(pes_header.begin(), pes_header.end(), pes_pkt.begin());
            std::memcpy(pes_pkt.data() + pes_header.size(), payload + offset, chunk_size);

            // 是否最后一包：只有最后一包设置 RTP marker 位（帧结束）
            bool is_last = (remaining <= max_pes_payload);

            // is_key_frame 贯穿每一片（保持 System Header / PSM）
            build_ps_packet(pes_pkt.data(), pes_pkt.size(), pts_90k, is_key_frame, is_last);

            offset += chunk_size;
            remaining -= chunk_size;
        }
    }
}

void PsMuxer::build_ps_packet(const uint8_t *payload,
                              size_t len,
                              uint64_t pts_90k,
                              bool is_key_frame,
                              bool is_last) {
    // 添加PS头
    auto ps_header = header_builder::build_ps_pack_header(pts_90k);

    // 添加系统头和PSM
    std::vector<uint8_t> config{ };
    if (is_key_frame) {
        config = header_builder::build_system_header(VIDEO_STREAM_ID, AUDIO_STREAM_ID);
        const auto type = _is_hevc ? VIDEO_STREAM_TYPE_H265 : VIDEO_STREAM_TYPE_H264;
        const auto audio_type = _is_audio_alaw.load(std::memory_order_relaxed)
                                ? AUDIO_STREAM_TYPE_G711A
                                : AUDIO_STREAM_TYPE_G711U;
        auto psm = header_builder::build_ps_map(type,
                                                VIDEO_STREAM_ID,
                                                audio_type,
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

    if (_muxer_callback) {
        // 参数顺序：ps, length, pts_90k, is_key_frame, is_last
        _muxer_callback(ps_pkt.data(), ps_pkt.size(), pts_90k, is_key_frame, is_last);
    }
}

void PsMuxer::reset_session() {
    std::lock_guard<std::mutex> lock(_muxer_mutex);
    _is_waiting_for_idr = true;
    _is_idr_sent = false;
    Logger::tag(LOG_TAG).i("session reset: waiting for first IDR frame");
}

void PsMuxer::cache_parameter_sets(const uint8_t *csd0,
                                   size_t csd0_len,
                                   const uint8_t *csd1,
                                   size_t csd1_len) {
    std::lock_guard<std::mutex> lock(_muxer_mutex);
    const auto codec = _is_hevc
                       ? frame_splitter::VideoCodec::H265
                       : frame_splitter::VideoCodec::H264;

    const uint8_t *buffers[2] = {csd0, csd1};
    const size_t lengths[2] = {csd0_len, csd1_len};

    for (int i = 0; i < 2; i++) {
        if (buffers[i] == nullptr || lengths[i] == 0) {
            continue;
        }
        std::vector<NALU> nalu_vector;
        frame_splitter::split_frame(buffers[i], lengths[i], nalu_vector, codec);
        for (auto &nalu: nalu_vector) {
            if (!nalu.data) {
                continue;
            }
            if (_is_hevc) {
                if (nalu.type == 32) { // VPS
                    _vps_cache.assign(nalu.data, nalu.data + nalu.size);
                } else if (nalu.type == 33) { // SPS
                    _sps_cache.assign(nalu.data, nalu.data + nalu.size);
                } else if (nalu.type == 34) { // PPS
                    _pps_cache.assign(nalu.data, nalu.data + nalu.size);
                }
            } else {
                if (nalu.type == 7) { // SPS
                    _sps_cache.assign(nalu.data, nalu.data + nalu.size);
                } else if (nalu.type == 8) { // PPS
                    _pps_cache.assign(nalu.data, nalu.data + nalu.size);
                }
            }
        }
    }
    Logger::tag(LOG_TAG).d_box()
            .add("cache parameter sets")
            .add_fmt("vps: %s", bytes_to_hex(_vps_cache, _vps_cache.size()).c_str())
            .add_fmt("sps: %s", bytes_to_hex(_sps_cache, _sps_cache.size()).c_str())
            .add_fmt("pps: %s", bytes_to_hex(_pps_cache, _pps_cache.size()).c_str())
            .print();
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

std::string PsMuxer::bytes_to_hex(const std::vector<uint8_t> &data, size_t length) { // NOLINT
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
        if (i < len - 1) {
            // 只在中间加空格，末尾不加
            str += " ";
        }
    }
    return str;
}