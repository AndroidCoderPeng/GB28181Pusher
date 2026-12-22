//
// PES/PTS 打包测试：覆盖 P1-1 修复后的 5 字节 PTS 编码。
//

#include "test_support.hpp"

#include "src/muxer/header_builder.hpp"

namespace {

    // 按 MPEG-2 PES 规范解析 5 字节 PTS，用于验证编码可逆
    uint64_t decode_pts(const std::vector<uint8_t> &pes) {
        const uint8_t b0 = pes[9];
        const uint8_t b1 = pes[10];
        const uint8_t b2 = pes[11];
        const uint8_t b3 = pes[12];
        const uint8_t b4 = pes[13];
        return ((uint64_t) ((b0 >> 1) & 0x07) << 30) | ((uint64_t) b1 << 22) |
               ((uint64_t) ((b2 >> 1) & 0x7F) << 15) | ((uint64_t) b3 << 7) | (uint64_t) (b4 >> 1);
    }

    std::vector<uint8_t> pes_pts_bytes(uint64_t pts_90k) {
        return header_builder::build_pes_header(0xE0, 100, pts_90k);
    }

} // namespace

TEST_CASE(pes_header_pts_zero) {
    // pts=0 的标准编码：21 00 01 00 01
    const auto pes = pes_pts_bytes(0);
    CHECK_EQ_BYTES(std::vector<uint8_t>(pes.begin() + 9, pes.end()),
                   test_support::bytes({0x21, 0x00, 0x01, 0x00, 0x01}));
}

TEST_CASE(pes_header_pts_known_vectors) {
    // 关键向量：包含低字节、最高位、跨越 bit14/bit29 边界
    const auto pts_one = pes_pts_bytes(1);
    CHECK_EQ_BYTES(std::vector<uint8_t>(pts_one.begin() + 9, pts_one.end()),
                   test_support::bytes({0x21, 0x00, 0x01, 0x00, 0x03}));

    const auto pts_one_second = pes_pts_bytes(90000);
    CHECK_EQ_BYTES(std::vector<uint8_t>(pts_one_second.begin() + 9, pts_one_second.end()),
                   test_support::bytes({0x21, 0x00, 0x05, 0xBF, 0x21}));

    const auto pts_max = pes_pts_bytes(0x1FFFFFFFFULL);
    CHECK_EQ_BYTES(std::vector<uint8_t>(pts_max.begin() + 9, pts_max.end()),
                   test_support::bytes({0x2F, 0xFF, 0xFF, 0xFF, 0xFF}));
}

TEST_CASE(pes_header_pts_round_trip) {
    const uint64_t values[] = {0, 1, 2, 127, 128, 255, 256, 16383, 16384, 32767, 32768,
                                90000, 123456789, 0x1FFFFFFFFULL};
    for (uint64_t value : values) {
        const auto pes = pes_pts_bytes(value);
        CHECK_EQ_INT(decode_pts(pes), value);
    }
}

TEST_CASE(pes_header_pts_marker_bits) {
    // 三个 marker 位分别在 byte0/bit0、byte2/bit0、byte4/bit0；byte1、byte3 不含 marker
    const auto pes = pes_pts_bytes(0);
    CHECK_EQ_INT(pes[9] & 0x01, 1);
    CHECK_EQ_INT(pes[11] & 0x01, 1);
    CHECK_EQ_INT(pes[13] & 0x01, 1);
    // 前缀固定为 0010
    CHECK_EQ_INT(pes[9] >> 4, 0x02);
}

TEST_CASE(pes_header_structure) {
    const size_t payload_len = 300;
    const auto pes = header_builder::build_pes_header(0xE0, payload_len, 90000);
    CHECK_EQ_INT(pes.size(), 14);
    CHECK_EQ_INT(pes[0], 0x00);
    CHECK_EQ_INT(pes[1], 0x00);
    CHECK_EQ_INT(pes[2], 0x01);
    CHECK_EQ_INT(pes[3], 0xE0);
    // PES 长度 = 头固定部分(14-6) + 负载长度
    CHECK_EQ_INT((pes[4] << 8) | pes[5], 8 + payload_len);
    CHECK_EQ_INT(pes[6], 0x87);
    CHECK_EQ_INT(pes[7], 0x80);
    // PTS 字段长度固定为 5
    CHECK_EQ_INT(pes[8], 0x05);
}

TEST_CASE(ps_pack_header_structure) {
    const auto pack = header_builder::build_ps_pack_header(90000);
    CHECK(pack.size() >= 14);
    // pack_start_code = 0x000001BA
    CHECK_EQ_INT(pack[0], 0x00);
    CHECK_EQ_INT(pack[1], 0x00);
    CHECK_EQ_INT(pack[2], 0x01);
    CHECK_EQ_INT(pack[3], 0xBA);
    // pack_studio_length 固定 0
    CHECK_EQ_INT(pack[13], 0x00);
}

TEST_CASE(ps_system_header_and_map_structure) {
    const auto system_header = header_builder::build_system_header(0xE0, 0xBD);
    // system_header_start_code = 0x000001BB
    CHECK_EQ_INT(system_header[0], 0x00);
    CHECK_EQ_INT(system_header[1], 0x00);
    CHECK_EQ_INT(system_header[2], 0x01);
    CHECK_EQ_INT(system_header[3], 0xBB);
    // 后续长度字段固定 0x0010
    CHECK_EQ_INT((system_header[4] << 8) | system_header[5], 0x0010);

    const auto psm = header_builder::build_ps_map(0x1B, 0xE0, 0x91, 0xBD);
    CHECK(psm.size() > 4);
    // program_stream_map_start_code = 0x000001BC
    CHECK_EQ_INT(psm[0], 0x00);
    CHECK_EQ_INT(psm[1], 0x00);
    CHECK_EQ_INT(psm[2], 0x01);
    CHECK_EQ_INT(psm[3], 0xBC);
}
