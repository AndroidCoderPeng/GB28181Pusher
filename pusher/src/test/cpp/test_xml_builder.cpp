//
// XML 构造测试（含 P2-13 编码声明与输出一致的校验）。
//

#include "test_support.hpp"

#include "src/sip/utils/xml_builder.hpp"

TEST_CASE(xml_device_status_response) {
    const std::string xml = xml_builder::build_device_status("465796", "11010800001300021220");
    CHECK(xml.find("<?xml version=\"1.0\" encoding=\"UTF-8\"?>") != std::string::npos);
    CHECK(xml.find("<CmdType>DeviceStatus</CmdType>") != std::string::npos);
    CHECK(xml.find("<SN>465796</SN>") != std::string::npos);
    CHECK(xml.find("<DeviceID>11010800001300021220</DeviceID>") != std::string::npos);
    CHECK(xml.find("<Result>OK</Result>") != std::string::npos);
    CHECK(xml.find("<Online>ONLINE</Online>") != std::string::npos);
    CHECK(xml.find("<DeviceTime>") != std::string::npos);
}

TEST_CASE(xml_device_info_response) {
    const std::string xml = xml_builder::build_device_info("1",
                                                           "11010800001300021220",
                                                           "M1300021220");
    CHECK(xml.find("<CmdType>DeviceInfo</CmdType>") != std::string::npos);
    CHECK(xml.find("<DeviceName>M1300021220</DeviceName>") != std::string::npos);
}

TEST_CASE(xml_catalog_response) {
    const std::string xml = xml_builder::build_catalog("465796",
                                                       "11010800001300021220",
                                                       "1101080000",
                                                       116.265794,
                                                       39.914264);
    CHECK(xml.find("<CmdType>Catalog</CmdType>") != std::string::npos);
    CHECK(xml.find("<SumNum>1</SumNum>") != std::string::npos);
    CHECK(xml.find("<DeviceList Num=\"1\">") != std::string::npos);
    CHECK(xml.find("<CivilCode>1101080000</CivilCode>") != std::string::npos);
    CHECK(xml.find("<Longitude>116.265794</Longitude>") != std::string::npos);
    CHECK(xml.find("<Latitude>39.914264</Latitude>") != std::string::npos);
}

TEST_CASE(xml_heartbeat_notify) {
    const std::string xml = xml_builder::build_heartbeat("1", "11010800001300021220");
    CHECK(xml.find("<Notify>") != std::string::npos);
    CHECK(xml.find("<CmdType>Keepalive</CmdType>") != std::string::npos);
    CHECK(xml.find("<Status>OK</Status>") != std::string::npos);
}
