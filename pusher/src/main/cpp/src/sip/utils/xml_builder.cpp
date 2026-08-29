//
// Created by pengx on 2025/9/26.
//

#include "xml_builder.hpp"

#include <iomanip>
#include <sstream>

#include "src/logger.hpp"
#include "src/pugixml.hpp"

#define LOG_TAG "JNI-XmlBuilder"

namespace {
    /**
     * 添加通用 XML 声明: <?xml version="1.0" encoding="GB2312"?>
     * @param doc pugi::xml_document
     */
    void add_xml_declaration(pugi::xml_document &doc) {
        pugi::xml_node declaration = doc.prepend_child(pugi::node_declaration);
        declaration.append_attribute("version") = "1.0";
        declaration.append_attribute("encoding") = "GB2312";
    }

    std::string serialize(const pugi::xml_document &xml) {
        std::ostringstream oss;
        xml.save(oss, "  ", pugi::format_default, pugi::encoding_utf8);
        return oss.str();
    }

    std::string get_device_time() {
        std::time_t now = std::time(nullptr);
        std::tm tm_buf{ };
        localtime_r(&now, &tm_buf);
        std::ostringstream oss;
        oss << std::put_time(&tm_buf, "%Y-%m-%dT%H:%M:%S");
        return oss.str();
    }
} // namespace

namespace xml_builder {
    std::string build_device_status(const std::string &sn,
                                    const std::string &device_code,
                                    const std::string &device_name,
                                    const std::string &serial_number) {
        pugi::xml_document xml;
        add_xml_declaration(xml);

        pugi::xml_node root = xml.append_child("Response");
        root.append_child("CmdType").text() = "DeviceStatus";
        root.append_child("SN").text() = sn.c_str();
        root.append_child("DeviceID").text() = device_code.c_str();
        root.append_child("Result").text() = "OK";
        root.append_child("Online").text() = "ONLINE";
        root.append_child("Status").text() = "OK";

        // DeviceTime 格式: YYYY-MM-DDTHH:mm:ss
        root.append_child("DeviceTime").text() = get_device_time().c_str();

        // Info -> AlarmStatus -> Item
        pugi::xml_node info = root.append_child("Info");
        pugi::xml_node alarm_status = info.append_child("AlarmStatus");
        pugi::xml_node item = alarm_status.append_child("Item");
        item.append_child("DeviceID").text() = device_code.c_str();
        item.append_child("DutyStatus").text() = "ON DUTY";

        std::string result = serialize(xml);
        Logger::tag(LOG_TAG).d_box()
                .add("构建 DeviceStatus 响应 XML")
                .add_block(result)
                .print();
        return result;
    }

    std::string build_device_info(const std::string &sn,
                                  const std::string &device_code,
                                  const std::string &device_name,
                                  const std::string &serial_number) {
        pugi::xml_document xml;
        add_xml_declaration(xml);

        pugi::xml_node root = xml.append_child("Response");
        root.append_child("CmdType").text() = "DeviceInfo";
        root.append_child("SN").text() = sn.c_str();
        root.append_child("DeviceID").text() = device_code.c_str();
        root.append_child("DeviceName").text() = device_name.c_str();
        root.append_child("Manufacturer").text() = "CasicGB";
        root.append_child("Model").text() = "AndroidPhone";
        root.append_child("Firmware").text() = "1.0.0";
        root.append_child("SerialNumber").text() = serial_number.c_str();
        root.append_child("Status").text() = "ON";

        std::string result = serialize(xml);
        Logger::tag(LOG_TAG).d_box()
                .add("构建 DeviceInfo 响应 XML")
                .add_block(result)
                .print();
        return result;
    }

    std::string build_catalog(const std::string &sn,
                              const std::string &device_code,
                              const std::string &server_domain,
                              double longitude,
                              double latitude) {
        pugi::xml_document xml;
        add_xml_declaration(xml);

        pugi::xml_node root = xml.append_child("Response");
        root.append_child("CmdType").text() = "Catalog";
        root.append_child("SN").text() = sn.c_str();
        root.append_child("DeviceID").text() = device_code.c_str();
        root.append_child("SumNum").text() = "1";

        pugi::xml_node deviceList = root.append_child("DeviceList");
        deviceList.append_attribute("Num") = "1";

        pugi::xml_node item = deviceList.append_child("Item");
        item.append_child("DeviceID").text() = device_code.c_str();
        item.append_child("Name").text() = "Channel01";
        item.append_child("Manufacturer").text() = "CasicGB";
        item.append_child("Model").text() = "AndroidPhone";
        item.append_child("Owner").text() = "Pengxh";
        item.append_child("CivilCode").text() = server_domain.c_str();
        item.append_child("Address").text() = "";
        item.append_child("ParentID").text() = device_code.c_str();
        item.append_child("Parental").text() = "1";
        item.append_child("SafetyWay").text() = "0";
        item.append_child("RegisterWay").text() = "1";
        item.append_child("Secrecy").text() = "0";
        item.append_child("Status").text() = "ON";

        std::ostringstream lon_stream, lat_stream;
        lon_stream << std::fixed << std::setprecision(6) << longitude;
        lat_stream << std::fixed << std::setprecision(6) << latitude;
        item.append_child("Longitude").text() = lon_stream.str().c_str();
        item.append_child("Latitude").text() = lat_stream.str().c_str();
        item.append_child("Altitude").text() = "0";

        std::string result = serialize(xml);
        Logger::tag(LOG_TAG).d_box()
                .add("构建 Catalog 响应 XML")
                .add_block(result)
                .print();
        return result;
    }

    std::string build_heartbeat(const std::string &sn, const std::string &device_code) {
        pugi::xml_document xml;
        add_xml_declaration(xml);

        pugi::xml_node root = xml.append_child("Notify");
        root.append_child("CmdType").text() = "Keepalive";
        root.append_child("SN").text() = sn.c_str();
        root.append_child("DeviceID").text() = device_code.c_str();
        root.append_child("Status").text() = "OK";

        std::string result = serialize(xml);
        Logger::tag(LOG_TAG).d_box()
                .add("构建心跳 XML")
                .add_block(result)
                .print();
        return result;
    }
} // namespace xml_builder