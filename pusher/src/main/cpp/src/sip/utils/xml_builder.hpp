//
// Created by pengx on 2025/9/26.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_XML_BUILDER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_XML_BUILDER_HPP_

#include <string>

/**
 * GB28181 XML 构造工具，namespace 静态函数，无状态。
 */
namespace xml_builder {
    std::string build_device_status(const std::string &sn,
                                    const std::string &device_code,
                                    const std::string &device_name,
                                    const std::string &serial_number);

    std::string build_device_info(const std::string &sn,
                                  const std::string &device_code,
                                  const std::string &device_name,
                                  const std::string &serial_number);

    std::string build_catalog(const std::string &sn,
                              const std::string &device_code,
                              const std::string &server_domain,
                              double longitude,
                              double latitude);

    std::string build_heartbeat(const std::string &sn, const std::string &device_code);
} // namespace xml_builder

#endif // GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_UTILS_XML_BUILDER_HPP_
