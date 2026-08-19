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

#include <cstdio>
#include <string>

// 从任意 osip_generic_param 列表按名取值（解决 char* name 的 C++11 报错）
bool osip_param_get_value(const osip_list_t *param_list, const char *name, std::string &out_value);

// Via branch 取值
bool osip_via_get_branch(const osip_via_t *via, std::string &out_branch);

// 常用 header 取值（返回 std::string，空串表示无）
std::string osip_msg_get_via(const osip_message_t *msg);
std::string osip_msg_get_from(const osip_message_t *msg);
std::string osip_msg_get_to(const osip_message_t *msg);
bool osip_msg_get_to_tag(const osip_message_t *msg, std::string &out_tag);
std::string osip_msg_get_call_id(const osip_message_t *msg);
std::string osip_msg_get_cseq_method(const osip_message_t *msg);
int osip_msg_get_cseq_number(const osip_message_t *msg);
bool osip_msg_get_from_tag(const osip_message_t *msg, std::string &out_tag);

// 构建一条标准 Via（返回已设置的 osip_via_t*，调用方负责 osip_via_free）
// branch/protocol/host 由参数指定
osip_via_t *osip_build_via(const std::string &branch,
                           const std::string &host,
                           const std::string &protocol = "TCP");

// Subject header 取值（返回 std::string，空串表示无）
std::string osip_msg_get_subject(const osip_message_t *msg);
std::string osip_msg_get_subject(const std::string &raw);

// 消息体取值（返回 body 字符串，空串表示无）
std::string osip_msg_get_body(const osip_message_t *msg);
std::string osip_msg_get_body(const std::string &raw);

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_MESSAGE_WRAPPER_HPP_
