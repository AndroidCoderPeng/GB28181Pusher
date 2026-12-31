//
// Created by pengx on 2025/12/9.
//

#include "ps_muxer.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

#include "src/common/global_definition.hpp"
#include "src/common/logger.hpp"
#include "src/muxer/header_builder.hpp"
#include "src/video/frame_splitter.hpp"

#define LOG_TAG "JNI-PsMuxer"

namespace {
    // Annex-B 4 字节起始码，所有 NALU 前统一使用
    constexpr uint8_t kStartCode[4] = {0x00, 0x00, 0x00, 0x01};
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
    _config_cache.clear(); // 视频流类型变化，PSM 随之变化，失效缓存的 System Header + PSM
    _is_waiting_for_idr = true;
    _is_idr_sent = false;
}

void PsMuxer::set_audio_codec(const std::string &codec) {
    const bool is_alaw = !(codec == "G711U" || codec == "PCMU");
    std::lock_guard<std::mutex> lock(_muxer_mutex);
    if (is_alaw == _is_audio_alaw.load(std::memory_order_relaxed)) {
        return; // 值未变化，无需失效 PSM 缓存
    }
    // store 与清缓存放同一把锁内，避免视频线程读到新 _is_audio_alaw 却仍用旧 _config_cache 的窗口
    _is_audio_alaw.store(is_alaw, std::memory_order_relaxed);
    _config_cache.clear(); // 音频流类型变化，PSM 随之变化，失效缓存的 System Header + PSM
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
    const auto codec = _is_hevc
                       ? frame_splitter::VideoCodec::H265
                       : frame_splitter::VideoCodec::H264;
    const size_t nalu_count = frame_splitter::split_frame(annex_b, len, nalu_vector, codec);
    if (nalu_count == 0) {
        Logger::tag(LOG_TAG).w("帧为空，丢弃该帧");
        return;
    }

    std::vector<NALU> other_frames{ };
    std::vector<NALU> idr_frames{ };
    const NALU *vps_ptr = nullptr;
    const NALU *sps_ptr = nullptr;
    const NALU *pps_ptr = nullptr;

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
            Logger::tag(LOG_TAG).i("等待首个 IDR 帧，丢弃当前帧");
            return;
        }
        _is_waiting_for_idr = false;
        Logger::tag(LOG_TAG).i("已收到首个 IDR 帧");
    }

    // 如果是关键帧（包含IDR）
    if (!idr_frames.empty()) {
        if (!other_frames.empty()) {
            Logger::tag(LOG_TAG).w_fmt("关键帧同时携带 %zu 个非 IDR NALU，已丢弃不封装",
                                       other_frames.size());
        }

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
            // 参数集缺失导致 IDR 丢弃时，保持"等待首个 IDR"状态，否则后续 P 帧会被直接封包发送出去，平台永远收不到关键帧
            _is_waiting_for_idr = true;
            Logger::tag(LOG_TAG).w("无可用参数集，丢弃首个 IDR 帧，继续等待下一个关键帧");
            return;
        }

        // H.265：[VPS][SPS][PPS][IDR...]
        // H.264：[SPS][PPS][IDR...]
        // 所有 NALU 仅带 4 字节起始码拼接，一次性写入最终 PS 包缓冲，不落地中间拷贝
        // System Header + PSM 配置块：内容固定，缓存只构建一次；因携带成本几乎为零，
        // 每个关键帧都附上，保证中途加入的接收端能在每个 IDR 前拿到 PSM
        if (_config_cache.empty()) {
            const auto type = _is_hevc ? VIDEO_STREAM_TYPE_H265 : VIDEO_STREAM_TYPE_H264;
            const auto audio_type = _is_audio_alaw.load(std::memory_order_relaxed)
                                    ? AUDIO_STREAM_TYPE_G711A
                                    : AUDIO_STREAM_TYPE_G711U;
            auto config = header_builder::build_system_header(VIDEO_STREAM_ID, AUDIO_STREAM_ID);
            auto psm = header_builder::build_ps_map(type,
                                                    VIDEO_STREAM_ID,
                                                    audio_type,
                                                    AUDIO_STREAM_ID);
            _config_cache.assign(config.begin(), config.end());
            _config_cache.insert(_config_cache.end(), psm.begin(), psm.end());
        }

        size_t pes_payload_size = sps_size + pps_size;
        if (_is_hevc) {
            pes_payload_size += vps_size;
        }
        for (const auto &idr : idr_frames) {
            pes_payload_size += idr.size;
        }
        // 每个 NALU 前都有 4 字节起始码：H.264 = SPS+PPS 共 2 个；H.265 = VPS+SPS+PPS 共 3 个
        pes_payload_size += (_is_hevc ? 12 : 8) + idr_frames.size() * 4;

        const auto ps_header = header_builder::build_ps_pack_header(pts_90k);
        const auto pes_header = header_builder::build_pes_header(VIDEO_STREAM_ID,
                                                                 pes_payload_size,
                                                                 pts_90k);

        std::vector<uint8_t> ps_pkt;
        ps_pkt.reserve(
                ps_header.size() + _config_cache.size() + pes_header.size() + pes_payload_size);

        // PS 头（SCR 随 pts 变化，逐帧构建）
        ps_pkt.insert(ps_pkt.end(), ps_header.begin(), ps_header.end());

        // System Header + PSM：每个关键帧都携带缓存内容
        ps_pkt.insert(ps_pkt.end(), _config_cache.begin(), _config_cache.end());

        // PES 头（长度字段由 build_pes_header 内部按 8+len 计算，超 64KB 置 0）
        ps_pkt.insert(ps_pkt.end(), pes_header.begin(), pes_header.end());

        if (_is_hevc) {
            ps_pkt.insert(ps_pkt.end(), kStartCode, kStartCode + 4);
            ps_pkt.insert(ps_pkt.end(), vps_data, vps_data + vps_size);
        }
        ps_pkt.insert(ps_pkt.end(), kStartCode, kStartCode + 4);
        ps_pkt.insert(ps_pkt.end(), sps_data, sps_data + sps_size);
        ps_pkt.insert(ps_pkt.end(), kStartCode, kStartCode + 4);
        ps_pkt.insert(ps_pkt.end(), pps_data, pps_data + pps_size);
        for (const auto &idr : idr_frames) {
            ps_pkt.insert(ps_pkt.end(), kStartCode, kStartCode + 4);
            ps_pkt.insert(ps_pkt.end(), idr.data, idr.data + idr.size);
        }

        _is_idr_sent = true;
        if (_muxer_callback) {
            _muxer_callback(ps_pkt.data(), ps_pkt.size(), pts_90k);
        }
    } else if (!other_frames.empty()) {
        // 处理非IDR帧（P/B帧），同样一次性写入最终 PS 包缓冲
        size_t pes_payload_size = 0;
        for (const auto &nalu : other_frames) {
            pes_payload_size += nalu.size + 4; // 4 字节起始码 + NALU 净荷
        }

        const auto ps_header = header_builder::build_ps_pack_header(pts_90k);
        const auto pes_header = header_builder::build_pes_header(VIDEO_STREAM_ID,
                                                                 pes_payload_size, pts_90k);

        std::vector<uint8_t> ps_pkt;
        ps_pkt.reserve(ps_header.size() + pes_header.size() + pes_payload_size);
        ps_pkt.insert(ps_pkt.end(), ps_header.begin(), ps_header.end());
        ps_pkt.insert(ps_pkt.end(), pes_header.begin(), pes_header.end());

        for (const auto &nalu : other_frames) {
            ps_pkt.insert(ps_pkt.end(), kStartCode, kStartCode + 4);
            ps_pkt.insert(ps_pkt.end(), nalu.data, nalu.data + nalu.size);
        }

        if (_muxer_callback) {
            _muxer_callback(ps_pkt.data(), ps_pkt.size(), pts_90k);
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
    // 第一个视频 IDR 帧发送前，丢弃所有音频帧（防止先听到声音却看不到画面），静默丢弃
    if (!_is_idr_sent) {
        return;
    }
    if (g711 == nullptr || len == 0) {
        Logger::tag(LOG_TAG).e("音频载荷为空，丢弃当前包");
        return;
    }

    // 一次性写入最终 PS 包缓冲：PS 头 + PES 头 + G.711 数据
    const auto ps_header = header_builder::build_ps_pack_header(pts_90k);
    const auto pes_header = header_builder::build_pes_header(AUDIO_STREAM_ID, len, pts_90k);

    std::vector<uint8_t> ps_pkt;
    ps_pkt.reserve(ps_header.size() + pes_header.size() + len);
    ps_pkt.insert(ps_pkt.end(), ps_header.begin(), ps_header.end());
    ps_pkt.insert(ps_pkt.end(), pes_header.begin(), pes_header.end());
    ps_pkt.insert(ps_pkt.end(), g711, g711 + len);

    if (_muxer_callback) {
        _muxer_callback(ps_pkt.data(), ps_pkt.size(), pts_90k);
    }
}

void PsMuxer::reset_session() {
    std::lock_guard<std::mutex> lock(_muxer_mutex);
    _is_waiting_for_idr = true;
    _is_idr_sent = false;
    // 参数集缓存保留，单实例编码器跨会话常驻，SPS/PPS 不变，首个 IDR 若不带内联参数集可靠缓存补上，清空反而会丢关键帧
    Logger::tag(LOG_TAG).i("会话已重置：等待首个 IDR 帧（参数集缓存保留）");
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
        for (auto &nalu : nalu_vector) {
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
            .add("缓存参数集")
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
    _config_cache.clear();
    _is_waiting_for_idr = true;
    _is_idr_sent = false;
    _muxer_callback = nullptr;

    Logger::tag(LOG_TAG).i("PsMuxer 已释放");
}

std::string PsMuxer::bytes_to_hex(const std::vector<uint8_t> &data, size_t length) { // NOLINT
    if (data.empty() || length == 0) {
        return "";
    }
    std::string str;
    const size_t len = std::min(length, data.size());
    str.reserve(len * 3);
    for (size_t i = 0; i < len; i++) {
        char hex_byte[4];
        snprintf(hex_byte, sizeof(hex_byte), "%02X", data[i]);
        str += hex_byte;
        if (i < len - 1) {
            // 只在中间加空格，末尾不加
            str += ' ';
        }
    }
    return str;
}