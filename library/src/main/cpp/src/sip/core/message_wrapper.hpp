//
// Created by pengx on 2026/08/18.
//
// message_wrapper.hpp
// 对 osip2 / osipparser2 做一层 C++ 安全封装。
// 主要解决：osip 是 C 库，部分查询接口第二参数是 char*（非 const），
//          在 C++11 下 string literal / std::string::c_str() 无法直接传入，会报
//          "ISO C++11 does not allow conversion from string literal to 'char *'"。
// 本文件统一把这些接口包成 const char* / std::string 友好版本，业务代码不再踩坑。
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_MESSAGE_WRAPPER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_MESSAGE_WRAPPER_HPP_

#include <osip2/osip.h>
#include <osipparser2/osip_parser.h>

#include <string>

/**
 * 从 generic parameter 列表中按名称获取参数值。
 */
bool osip_param_get_value(const osip_list_t *param_list, const char *name, std::string &out_value);

/**
 * 获取 Via 的 branch 参数。
 */
bool osip_via_get_branch(const osip_via_t *via, std::string &out_branch);

/**
 * 获取第一条 Via，并序列化为字符串。
 *
 * 返回示例：
 * SIP/2.0/TCP 192.168.1.10:5060;branch=z9hG4bKxxx
 */
std::string osip_msg_get_via(const osip_message_t *msg);

/**
 * 获取 From header 的完整字符串。
 */
std::string osip_msg_get_from(const osip_message_t *msg);

/**
 * 获取 To header 的完整字符串。
 */
std::string osip_msg_get_to(const osip_message_t *msg);

/**
 * 获取 From header 中的 tag 参数。
 */
bool osip_msg_get_from_tag(const osip_message_t *msg, std::string &out_tag);

/**
 * 获取 To header 中的 tag 参数。
 */
bool osip_msg_get_to_tag(const osip_message_t *msg, std::string &out_tag);

/**
 * 获取 Call-ID。
 */
std::string osip_msg_get_call_id(const osip_message_t *msg);

/**
 * 获取 CSeq 方法名。
 */
std::string osip_msg_get_cseq_method(const osip_message_t *msg);

/**
 * 获取 CSeq 序号。
 *
 * 返回 0 表示字段不存在或解析失败。
 */
int osip_msg_get_cseq_number(const osip_message_t *msg);

/**
 * 获取 Subject 的纯值。
 *
 * 返回示例：
 * 34020000001320000001:0,34020000002000000001:0
 */
std::string osip_msg_get_subject(const osip_message_t *msg);

/**
 * 从原始 SIP 报文中获取 Subject 的纯值。
 */
std::string osip_msg_get_subject(const std::string &raw);

/**
 * 获取第一段消息体。
 */
std::string osip_msg_get_body(const osip_message_t *msg);

/**
 * 从原始 SIP 报文中获取消息体。
 */
std::string osip_msg_get_body(const std::string &raw);

/**
 * 构造 Via 对象。
 *
 * 调用方负责通过 osip_via_free() 释放返回对象。
 */
osip_via_t *osip_build_via(const std::string &branch,
                           const std::string &host,
                           const std::string &protocol = "TCP");

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_MESSAGE_WRAPPER_HPP_
