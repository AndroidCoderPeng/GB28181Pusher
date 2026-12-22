//
// 帧格式识别与 AVCC 转换测试（含 P3-6 尾部截断必须失败）。
//

#include "test_support.hpp"

#include "src/video/frame_splitter.hpp"

namespace {

    std::vector<uint8_t> annex_b_frame() {
        // SPS(7) + PPS(8) + IDR(5) + P(1)
        return test_support::bytes({0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xE0, 0x0A,
                                    0x00, 0x00, 0x00, 0x01, 0x68, 0xCE, 0x3C, 0x80,
                                    0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x00,
                                    0x00, 0x00, 0x01, 0x41, 0x9A, 0x00});
    }

    std::vector<uint8_t> avcc_frame() {
        // 4 字节大端长度前缀 + NALU
        return test_support::bytes({0x00, 0x00, 0x00, 0x04, 0x65, 0x88, 0x84, 0x00});
    }

} // namespace

TEST_CASE(detect_format_annexb) {
    const auto frame = annex_b_frame();
    CHECK(frame_splitter::detect_format(frame.data(), frame.size()) == frame_splitter::FrameFormat::AnnexB);
}

TEST_CASE(detect_format_three_byte_start_code) {
    const auto frame = test_support::bytes({0x00, 0x00, 0x01, 0x65, 0x88});
    CHECK(frame_splitter::detect_format(frame.data(), frame.size()) == frame_splitter::FrameFormat::AnnexB);
}

TEST_CASE(detect_format_avcc) {
    const auto frame = avcc_frame();
    CHECK(frame_splitter::detect_format(frame.data(), frame.size()) == frame_splitter::FrameFormat::Avcc);
}

TEST_CASE(detect_format_unknown) {
    const auto frame = test_support::bytes({0x12, 0x34, 0x56, 0x78, 0x9A});
    CHECK(frame_splitter::detect_format(frame.data(), frame.size()) == frame_splitter::FrameFormat::Unknown);
}

TEST_CASE(split_frame_nalu_types) {
    const auto frame = annex_b_frame();
    std::vector<NALU> nalus;
    const size_t count = frame_splitter::split_frame(frame.data(), frame.size(), nalus,
                                                    frame_splitter::VideoCodec::H264);
    CHECK_EQ_INT(count, 4);
    CHECK_EQ_INT(nalus[0].type, 7); // SPS
    CHECK_EQ_INT(nalus[1].type, 8); // PPS
    CHECK_EQ_INT(nalus[2].type, 5); // IDR
    CHECK_EQ_INT(nalus[3].type, 1); // P
}

TEST_CASE(split_frame_h265_types) {
    // H.265 NAL 头 2 字节：type = (byte0 >> 1) & 0x3F
    const auto frame = test_support::bytes({0x00, 0x00, 0x00, 0x01, 0x40, 0x01, // VPS(32)
                                            0x00, 0x00, 0x00, 0x01, 0x42, 0x01, // SPS(33)
                                            0x00, 0x00, 0x00, 0x01, 0x44, 0x01, // PPS(34)
                                            0x00, 0x00, 0x00, 0x01, 0x26, 0x01});// IDR(19)
    std::vector<NALU> nalus;
    const size_t count = frame_splitter::split_frame(frame.data(), frame.size(), nalus,
                                                    frame_splitter::VideoCodec::H265);
    CHECK_EQ_INT(count, 4);
    CHECK_EQ_INT(nalus[0].type, 32);
    CHECK_EQ_INT(nalus[1].type, 33);
    CHECK_EQ_INT(nalus[2].type, 34);
    CHECK_EQ_INT(nalus[3].type, 19);
}

TEST_CASE(avcc_to_annexb_success) {
    const auto frame = avcc_frame();
    std::vector<uint8_t> annex_b;
    CHECK(frame_splitter::avcc_to_annexB(frame.data(), frame.size(), annex_b));
    CHECK_EQ_BYTES(annex_b, test_support::bytes({0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x00}));
}

TEST_CASE(avcc_to_annexb_trailing_bytes_rejected) {
    // 尾部不足 4 字节无法构成长度字段，必须判失败（P3-6）
    auto frame = avcc_frame();
    frame.push_back(0x01);
    frame.push_back(0x02);
    std::vector<uint8_t> annex_b;
    CHECK(!frame_splitter::avcc_to_annexB(frame.data(), frame.size(), annex_b));
}

TEST_CASE(avcc_to_annexb_invalid_length_rejected) {
    // 长度字段超出实际数据长度
    const auto frame = test_support::bytes({0x00, 0x00, 0x10, 0x00, 0x65, 0x88});
    std::vector<uint8_t> annex_b;
    CHECK(!frame_splitter::avcc_to_annexB(frame.data(), frame.size(), annex_b));
}
