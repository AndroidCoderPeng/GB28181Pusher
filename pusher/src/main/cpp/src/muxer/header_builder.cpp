//
// Created by Administrator on 2025/12/18.
//

#include "header_builder.hpp"

namespace header_builder {
    uint32_t calculate_crc32(const uint8_t *data, size_t length) {
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = 0; i < length; ++i) {
            crc ^= static_cast<uint32_t>(data[i]) << 24;
            for (int j = 0; j < 8; ++j) {
                if (crc & 0x80000000u) {
                    crc = (crc << 1) ^ 0x04C11DB7u;
                } else {
                    crc <<= 1;
                }
            }
        }
        return crc;
    }

    std::vector<uint8_t> build_pes_header(uint8_t stream_id, size_t len, uint64_t pts_90k) {
        // 前 6 字节（起始码 + stream_id + length）总是存在
        std::vector<uint8_t> pes_header(14); // 一般14字节即可满足需求，如果有私有字段，这个长度也需要变

        // PES start code【3字节】
        pes_header[0] = 0x00;
        pes_header[1] = 0x00;
        pes_header[2] = 0x01;

        // 流ID【1字节】
        pes_header[3] = stream_id;

        // PES 长度【2字节】，PES头之后的数据长度（即负载长度 + 可选头长度）视频帧超过 65535 字节时按 MPEG-2 规范填 0 表示不定长
        const size_t total_pes_len = pes_header.size() - 6 + len;
        const uint16_t pes_len = (total_pes_len > 0xFFFF) ? 0
                                                          : static_cast<uint16_t>(total_pes_len);
        pes_header[4] = (pes_len >> 8) & 0xFF;
        pes_header[5] = pes_len & 0xFF;

        // ================================ 下面的全是可选字段 ================================//
        /**
         * PES 包第一标志【1字节】，需要按二进制位拆解各位的含义
         *
         * 假设第7字节是 0x84（十六进制），转为二进制是：1000 0100
         * - 位7~6: 10 → 符合 MPEG-2 PES（固定值，用于标识这是一个 MPEG-2 PES 包）
         * - 位5~4: 00 → 未加扰（加密不等于加扰，但可以理解为简单加密，举个例子来说就是就是表示是否收费与免费的区别）
         * - 位3: 0 → 普通优先级（虽不是固定值，但常为0）
         * - 位2: 0 → 无数据对齐（关键帧需要对齐，简单来说关键帧位2=1，其他帧位2=0）
         * - 位1: 1 → 有版权（0或者1随意，自行决定）
         * - 位0: 0 → 是拷贝（首次封装，源头生成位0=1，否则位0=0）
         * */
        // 1000 0111 -> 0x87: MPEG-2 + 未加扰 + 数据对齐 + 有版权 + 原始流
        pes_header[6] = 0x87;

        /**
         * PES 包第二标志【1字节】，需要按二进制位拆解各位的含义
         *
         * 假设第7字节是 0x80（十六进制），转为二进制是：1000 0000
         * - 位7~6: 10 → 只包含 PTS（绝大多数手机摄像头、实时采集场景都禁用 B 帧，只需 PTS，另外音频永远只需 PTS）
         * - 位5: 0 → 无 ESCR（已经基本废弃不用）
         * - 位4: 0 → 无 ES_rate（已经基本废弃不用）
         * - 位3: 0 → 无 trick mode（已经基本废弃不用）
         * - 位2: 0 → 无 additional copy info（已经基本废弃不用）
         * - 位1: 0 → 有 PES_CRC（基本不用）
         * - 位0: 0 → 扩展字段（私有扩展，基本不用）
         * */
        // 1000 0000 -> 0x80
        pes_header[7] = 0x80;

        // PES头的附加信息，从第10个字节开始（不包括前9个字节和自己），往后数多少个字节
        pes_header[8] = 0x05;

        // PTS【5字节】，所以附加信息长度就是5。MPEG-2 PTS 只有 33 位，必须 mask 掉高位，避免溢出
        /**
         * 标准在 ISO/IEC 13818-1 / GB28181 PS 封装里，对应 ISO 原文的语法是
         * '0010'  PTS[32..30]  marker_bit  PTS[29..15]  marker_bit  PTS[14..0]  marker_bit
         *
         * 所以字节布局是：
         * [9 ]  0 0 1 0 | PTS[32] PTS[31] PTS[30] | 1
         * [10]  PTS[29] PTS[28] ... PTS[22]
         * [11]  PTS[21] PTS[20] ... PTS[15] | 1
         * [12]  PTS[14] PTS[13] ... PTS[7]
         * [13]  PTS[6]  PTS[5]  ... PTS[0]  | 1
         */
        const auto pts = pts_90k & 0x1FFFFFFFFULL;// 33 位
        pes_header[9] = 0x20 | ((pts >> 29) & 0x0E) | 0x01; // 0010 + PTS[32..30] + 1
        pes_header[10] = (pts >> 22) & 0xFF;                 // PTS[29..22]
        pes_header[11] = ((pts >> 14) & 0xFE) | 0x01;        // PTS[21..15] + 1
        pes_header[12] = (pts >> 7) & 0xFF;                  // PTS[14..7]
        pes_header[13] = ((pts << 1) & 0xFE) | 0x01;         // PTS[6..0] + 1
        return pes_header;
    }

    std::vector<uint8_t> build_system_header(const uint8_t video_stream_id,
                                             const uint8_t audio_stream_id) {
        // 标准 System Header 总长 18 字节：
        // 4 字节起始码 + 2 字节长度(0x000C) + 12 字节内容
        const std::vector<uint8_t> system_header = {
                0x00, 0x00, 0x01,       // 起始码
                0xBB,                   // system_header_start_code
                0x00, 0x0C,             // header_length = 12
                0x80, 0x1E, 0xFF,       // marker + rate_bound(0x0F7F) + marker
                0xFE,                   // audio_bound=0x3F, fixed_flag=1, CSPS_flag=0
                0xE1,                   // audio_lock=1, video_lock=1, marker=1, video_bound=1
                0x7F,                   // packet_rate_restriction=0, reserved=1111111
                video_stream_id, 0xE0, 0xD8, // 视频流：marker=11, scale=1, bound=0x0D8
                audio_stream_id, 0xC0, 0x20  // 音频流：marker=11, scale=0, bound=0x020
        };
        return system_header;
    }

    std::vector<uint8_t> build_ps_map(const uint8_t video_stream_type,
                                      const uint8_t video_stream_id,
                                      const uint8_t audio_stream_type,
                                      const uint8_t audio_stream_id) {
        std::vector<uint8_t> psm;

        // 起始码和 PS Map ID
        psm.push_back(0x00);
        psm.push_back(0x00);
        psm.push_back(0x01);
        psm.push_back(0xBC);

        // PSM 长度占位符 (稍后填充)
        size_t length_pos = psm.size();
        psm.push_back(0x00);
        psm.push_back(0x00);

        // 当前有效标志、版本号、保留位
        psm.push_back(0xE1);  // 当前有效(1) + 版本1(00001) + 保留(11)
        psm.push_back(0xFF);  // 保留(1111111) + 标记位(1)

        // Program Stream Info Length
        psm.push_back(0x00);
        psm.push_back(0x00);

        // 记录 ES Map 长度字段位置
        size_t es_map_length_pos = psm.size();
        psm.push_back(0x00);
        psm.push_back(0x00);

        // 记录 ES Map 起始位置（用于计算实际长度）
        size_t es_map_start = psm.size();

        // 视频流信息
        psm.push_back(video_stream_type);
        psm.push_back(video_stream_id);
        psm.push_back(0x00);  // ES Info Length (高字节)
        psm.push_back(0x00);  // ES Info Length (低字节)

        // 音频流信息
        psm.push_back(audio_stream_type);
        psm.push_back(audio_stream_id);
        psm.push_back(0x00);  // ES Info Length (高字节)
        psm.push_back(0x00);  // ES Info Length (低字节)

        // 回填 Elementary Stream Map Length
        uint16_t es_map_length = psm.size() - es_map_start;
        psm[es_map_length_pos] = (es_map_length >> 8) & 0xFF;
        psm[es_map_length_pos + 1] = es_map_length & 0xFF;

        // CRC32 占位符
        size_t crc_pos = psm.size();
        psm.push_back(0x00);
        psm.push_back(0x00);
        psm.push_back(0x00);
        psm.push_back(0x00);

        // 计算并填充 PSM 长度 (从长度字段之后到PSM结束的字节数)
        uint16_t psm_length = psm.size() - length_pos - 2;
        psm[length_pos] = (psm_length >> 8) & 0xFF;
        psm[length_pos + 1] = psm_length & 0xFF;

        // CRC32 覆盖 program_stream_map_version 到 ES map 结束（psm[6 .. crc_pos-1]），不包含 psm_length 字段 psm[4..5]
        uint32_t crc = calculate_crc32(psm.data() + 6, crc_pos - 6);
        psm[crc_pos] = (crc >> 24) & 0xFF;
        psm[crc_pos + 1] = (crc >> 16) & 0xFF;
        psm[crc_pos + 2] = (crc >> 8) & 0xFF;
        psm[crc_pos + 3] = crc & 0xFF;

        return psm;
    }

    std::vector<uint8_t> build_ps_pack_header(uint64_t pts_90k) {
        std::vector<uint8_t> ps_header(14);

        // 起始码【4字节】
        ps_header[0] = 0x00;
        ps_header[1] = 0x00;
        ps_header[2] = 0x01;
        ps_header[3] = 0xBA;

        // SCR【6字节 = 48位】——33位数据，其他位是标志位，90kHz时钟
        auto scr = pts_90k & 0x1FFFFFFFFULL; // 强制保留低 33 位
        auto scr_ext = 0; // SCR extension，通常为 0
        // byte[4]:  '0100' + scr[32:30] + '1' + scr[29:28]
        ps_header[4] = 0x40                    // '0100 0000' 起始标记
                       | ((scr >> 27) & 0x38)    // scr[32:30] 移到 bit[5: 3]
                       | 0x04                     // marker_bit = 1 在 bit[2]
                       | ((scr >> 28) & 0x03);   // scr[29:28] 移到 bit[1:0]

        // byte[5]: scr[27:20]
        ps_header[5] = (scr >> 20) & 0xFF;

        // byte[6]: scr[19:15] + '1' + scr[14:13]
        ps_header[6] = ((scr >> 12) & 0xF8)   // scr[19:15] 移到 bit[7:3]
                       | 0x04                    // marker_bit = 1 在 bit[2]
                       | ((scr >> 13) & 0x03);   // scr[14:13] 移到 bit[1:0]

        // byte[7]:  scr[12:5]
        ps_header[7] = (scr >> 5) & 0xFF;

        // byte[8]: scr[4:0] + '1' + scr_ext[8:7]
        ps_header[8] = ((scr << 3) & 0xF8)    // scr[4:0] 移到 bit[7:3]
                       | 0x04                    // marker_bit = 1 在 bit[2]
                       | ((scr_ext >> 7) & 0x03); // scr_ext[8:7] 移到 bit[1:0]

        // byte[9]: scr_ext[6:0] + '1'
        ps_header[9] = ((scr_ext << 1) & 0xFE) // scr_ext[6:0] 移到 bit[7:1]
                       | 0x01;                    // marker_bit = 1 在 bit[0]

        // 码流率(22位) + marker(2位) + reserved(5位全1) + pack_stuffing_length(3位)
        constexpr uint32_t kProgramMuxRate = 0x6270;
        ps_header[10] = static_cast<uint8_t>((kProgramMuxRate >> 14) & 0xFF);
        ps_header[11] = static_cast<uint8_t>((kProgramMuxRate >> 6) & 0xFF);
        ps_header[12] = static_cast<uint8_t>(((kProgramMuxRate << 2) & 0xFC) | 0x03);
        ps_header[13] = 0xF8; // 保留位 11111 + stuffing_length 000
        return ps_header;
    }
}