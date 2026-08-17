//
// Created by pengx on 2025/12/9.
//

#include "ps_muxer.hpp"

#include <cstring>
#include <string>

#include "src/video/h264_splitter.hpp"
#include "header_builder.hpp"
#include "rtp_sender.hpp"
#include "src/logger.hpp"

#define LOG_TAG "JNI-PsMuxer"

#define VIDEO_STREAM_TYPE 0x1B // 视频Stream Type
#define AUDIO_STREAM_TYPE 0x91 // 音频Stream Type（PCMU）

#define VIDEO_STREAM_ID 0xE0 // 视频Stream ID
#define AUDIO_STREAM_ID 0xBD // 音频Stream ID（私有流，常用于非 MPEG 音频，如 AC-3、DTS、G.711）

// GB28181 标准：每个 PS 包的最大大小（考虑 MTU 1500，减去 IP/UDP/RTP 头部）
// PS包 = PS Header(14) + System Header(~18) + PSM(~24) + PES Header(~19) + Payload
// 为了确保不超过 MTU，PES 负载应控制在 1300 字节以内
static constexpr size_t MAX_PES_PAYLOAD_PER_PACKET = 1300;

/**
 * 封装 PS 包，其实就是把 PES 包转为 PS 包，通俗来说就是将音视频同一化，方便后续封装为PS流
 *
 * PS 包 = [起始码] + [PS Header] + [System Header(仅IDR帧)] + [PSM(仅IDR帧)] + [PES 包]
 *
 * @param payload PES 包数据
 * @param len PES 包大小
 * @param pts_90k 时间戳（90kHz）
 * @param is_key_frame 是否为关键帧
 * */
static void build_ps_packet(const uint8_t *payload, size_t len, uint64_t pts_90k,
                            bool is_key_frame) {
    // ================================ 添加PS头 ================================//
    auto ps_header = HeaderBuilder::build_ps_pack_header(pts_90k);

    // ================================ 添加系统头和PSM ================================//
    std::vector<uint8_t> config{ };
    if (is_key_frame) {
        config = HeaderBuilder::build_system_header(VIDEO_STREAM_ID, AUDIO_STREAM_ID);
        auto psm = HeaderBuilder::build_ps_map(VIDEO_STREAM_TYPE,
                                               VIDEO_STREAM_ID,
                                               AUDIO_STREAM_TYPE,
                                               AUDIO_STREAM_ID);
        config.insert(config.end(), psm.begin(), psm.end());
    }

    // ================================ 封装 PS 包 ================================//
    // 计算总大小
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

    RtpSender::get()->send_data_packet(ps_pkt.data(), ps_pkt.size(), is_key_frame, pts_90k);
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
 * */
static void build_pes_packet(uint8_t stream_id, const uint8_t *payload, const size_t len,
                             uint64_t pts_90k, bool is_key_frame) {
    // 如果负载小于阈值，直接封装成一个 PS 包
    if (len <= MAX_PES_PAYLOAD_PER_PACKET) {
        std::vector<uint8_t> pes_header = HeaderBuilder::build_pes_header(stream_id, len, pts_90k);

        // 不必管是SPS/PPS/G.711μ/IDR/P，这些都是PES的载荷，载荷位置 = 动态的，由第9字节决定。
        std::vector<uint8_t> pes_pkt(pes_header.size() + len); // pes_header + 负载数据

        // 添加 PES header
        std::copy(pes_header.begin(), pes_header.end(), pes_pkt.begin());

        // 添加载荷数据
        std::memcpy(pes_pkt.data() + pes_header.size(), payload, len);

        // 封装PS包
        build_ps_packet(pes_pkt.data(), pes_pkt.size(), pts_90k, is_key_frame);
    } else {
        size_t remaining = len;
        size_t offset = 0;
        int packet_index = 0;

        while (remaining > 0) {
            size_t chunk_size = (remaining > MAX_PES_PAYLOAD_PER_PACKET)
                                ? MAX_PES_PAYLOAD_PER_PACKET
                                : remaining;

            // 为每个分片构建PES包
            std::vector<uint8_t> pes_header = HeaderBuilder::build_pes_header(stream_id, chunk_size,
                                                                              pts_90k);
            std::vector<uint8_t> pes_pkt(pes_header.size() + chunk_size);

            std::copy(pes_header.begin(), pes_header.end(), pes_pkt.begin());
            std::memcpy(pes_pkt.data() + pes_header.size(), payload + offset, chunk_size);

            // 只有最后一个包标记 marker bit（关键帧标记）
            bool mark_as_key = is_key_frame && (remaining <= MAX_PES_PAYLOAD_PER_PACKET);

            build_ps_packet(pes_pkt.data(), pes_pkt.size(), pts_90k, mark_as_key);

            offset += chunk_size;
            remaining -= chunk_size;
            packet_index++;
        }
    }
}

PsMuxer::PsMuxer() = default;

/**
 * 视频帧：H.264
 * */
void PsMuxer::write_video_frame(const uint8_t *h264, size_t len, uint64_t pts_90k) {
    std::lock_guard<std::mutex> lock(_muxer_mutex);

    std::vector<NALU> nalu_vector{ };
    const size_t nalu_count = H264Splitter::get()->split_h264_frame(h264, len, nalu_vector);
    if (nalu_count == 0) {
        Logger::tag(LOG_TAG).e("H.264 frame is empty");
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
        auto box = Logger::tag(LOG_TAG).d_box();
        box.add_fmt("处理IDR帧，共 %zu 个", idr_frames.size());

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
            Logger::tag(LOG_TAG).e("No SPS/PPS available, dropping IDR frame");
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

        // 打印最终的PES payload前64字节
        size_t print_len = pes_payload.size() < 64 ? pes_payload.size() : 64;
        box.add_fmt("最终 PES 载荷前%zu字节: ", print_len)
                .add(bytes_to_hex(pes_payload, print_len))
                .print();

        // 封装IDR帧为PES包（标记为关键帧）
        build_pes_packet(VIDEO_STREAM_ID, pes_payload.data(), pes_payload.size(), pts_90k, true);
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
            build_pes_packet(VIDEO_STREAM_ID, pes_payload.data(), pes_payload.size(), pts_90k,
                             false);
        }
    } else {
        Logger::tag(LOG_TAG).w("没有IDR帧也没有P帧");
    }
}

/**
 * 音频帧：G.711μ
 * */
void PsMuxer::write_audio_frame(const uint8_t *mulaw, size_t len, uint64_t pts_90k) {
    if (!_is_idr_sent) {
        return;
    }
    std::lock_guard<std::mutex> lock(_muxer_mutex);
    // 封装 PES 包
    build_pes_packet(AUDIO_STREAM_ID, mulaw, len, pts_90k, false);
}

void PsMuxer::release() {
    std::lock_guard<std::mutex> lock(_muxer_mutex);

    _sps_cache.clear();
    _pps_cache.clear();
    _is_waiting_for_idr = true;
    _is_idr_sent = false;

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
        if (i < len - 1)
            str += " ";  // 只在中间加空格，末尾不加
    }
    return str;
}