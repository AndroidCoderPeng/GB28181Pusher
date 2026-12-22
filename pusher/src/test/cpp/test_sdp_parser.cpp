//
// SDP 解析与构造测试。
//

#include "test_support.hpp"

#include "src/sip/utils/sdp_parser.hpp"

namespace {

    const char *kPlatformVideoSdp =
            "v=0\r\n"
            "o=11010800001300021220 0 0 IN IP4 111.198.10.15\r\n"
            "s=Play\r\n"
            "c=IN IP4 111.198.10.15\r\n"
            "t=0 0\r\n"
            "m=video 22184 TCP/RTP/AVP 96 97 98 99\r\n"
            "a=recvonly\r\n"
            "a=rtpmap:96 PS/90000\r\n"
            "a=setup:passive\r\n"
            "a=connection:new\r\n"
            "y=0108000269\r\n";

    const char *kPlatformAudioSdp =
            "v=0\r\n"
            "o=11010800002000000002 0 0 IN IP4 111.198.10.15\r\n"
            "s=Play\r\n"
            "c=IN IP4 111.198.10.15\r\n"
            "t=0 0\r\n"
            "m=audio 22195 TCP/RTP/AVP 8\r\n"
            "a=rtpmap:8 PCMA/8000/1\r\n"
            "a=sendonly\r\n"
            "a=setup:passive\r\n"
            "y=0108175570\r\n";

} // namespace

TEST_CASE(sdp_parse_video_offer) {
    const auto sdp = sdp_parser::parse(kPlatformVideoSdp);
    CHECK_EQ_STR(sdp.remote_host, "111.198.10.15");
    CHECK_EQ_INT(sdp.remote_port, 22184);
    CHECK_EQ_STR(sdp.media_type, "video");
    CHECK_EQ_STR(sdp.transport, "tcp");
    CHECK_EQ_STR(sdp.setup, "passive");
    CHECK_EQ_STR(sdp.ssrc, "0108000269");
    CHECK_EQ_INT(sdp.rtp_map.size(), 1);
    // rtp_map 只保存编码名（时钟率/声道数不保留）
    CHECK_EQ_STR(sdp.rtp_map.at(96), "PS");
}

TEST_CASE(sdp_parse_audio_answer) {
    const auto sdp = sdp_parser::parse(kPlatformAudioSdp);
    CHECK_EQ_STR(sdp.remote_host, "111.198.10.15");
    CHECK_EQ_INT(sdp.remote_port, 22195);
    CHECK_EQ_STR(sdp.media_type, "audio");
    CHECK_EQ_INT(sdp.rtp_map.size(), 1);
    // rtp_map 只保存编码名（时钟率/声道数不保留）
    CHECK_EQ_STR(sdp.rtp_map.at(8), "PCMA/8000");
}

TEST_CASE(sdp_parse_udp_transport) {
    const std::string udp_sdp =
            "v=0\r\n"
            "o=1 0 0 IN IP4 10.0.0.1\r\n"
            "s=Play\r\n"
            "c=IN IP4 10.0.0.1\r\n"
            "t=0 0\r\n"
            "m=video 5000 RTP/AVP 96\r\n"
            "a=rtpmap:96 PS/90000\r\n"
            "y=0108000269\r\n";
    const auto sdp = sdp_parser::parse(udp_sdp);
    CHECK_EQ_STR(sdp.transport, "udp");
    CHECK_EQ_INT(sdp.remote_port, 5000);
}

TEST_CASE(sdp_parse_invalid_returns_empty_port) {
    const auto sdp = sdp_parser::parse("v=0\r\ns=Play\r\n");
    CHECK_EQ_INT(sdp.remote_port, 0);
    CHECK(sdp.remote_host.empty());
}

TEST_CASE(sdp_build_upstream_answer) {
    const std::string sdp = sdp_parser::build_upstream_sdp("11010800001300021220", "10.232.20.178",
                                                         "0108000269");
    CHECK(sdp.find("m=video") != std::string::npos);
    CHECK(sdp.find("a=sendonly") != std::string::npos);
    CHECK(sdp.find("a=rtpmap:96 PS/90000") != std::string::npos);
    CHECK(sdp.find("c=IN IP4 10.232.20.178") != std::string::npos);
    CHECK(sdp.find("y=0108000269") != std::string::npos);
}

TEST_CASE(sdp_build_downstream_alaw_offer) {
    const std::string sdp = sdp_parser::build_downstream_sdp("11010800001300021220", "10.232.20.178",
                                                             44249, true);
    CHECK(sdp.find("m=audio 44249") != std::string::npos);
    CHECK(sdp.find("a=rtpmap:8 PCMA/8000") != std::string::npos);
    CHECK(sdp.find("a=setup:active") != std::string::npos);
    CHECK(sdp.find("a=recvonly") != std::string::npos);
}

TEST_CASE(sdp_build_downstream_pcmu_offer) {
    const std::string sdp = sdp_parser::build_downstream_sdp("11010800001300021220", "10.232.20.178",
                                                             44249, false);
    CHECK(sdp.find("m=audio 44249") != std::string::npos);
    CHECK(sdp.find("a=rtpmap:0 PCMU/8000") != std::string::npos);
}

TEST_CASE(sdp_random_ssrc_format) {
    const std::string ssrc = sdp_parser::random_ssrc();
    CHECK_EQ_INT(ssrc.size(), 10);
    for (char c : ssrc) {
        CHECK(c >= '0' && c <= '9');
    }
}
