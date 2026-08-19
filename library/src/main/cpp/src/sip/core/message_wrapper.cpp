//
// Created by pengx on 2026/08/18.
//

#include "message_wrapper.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>

// ---------- 通用 param 取值 ----------
bool osip_param_get_value(const osip_list_t *param_list, const char *name, std::string &out_value) {
    if (!param_list || !name) {
        return false;
    }
    osip_generic_param_t *dest = nullptr;
    char name_buf[64];
    snprintf(name_buf, sizeof(name_buf), "%s", name);  // 承接字面量，避免 char* 报错
    int ret = osip_generic_param_get_byname(const_cast<osip_list_t *>(param_list), name_buf, &dest);
    if (ret != 0 || !dest || !dest->gvalue) {
        return false;
    }
    out_value.assign(dest->gvalue);
    return true;
}

bool osip_via_get_branch(const osip_via_t *via, std::string &out_branch) {
    if (!via) {
        return false;
    }
    return osip_param_get_value(&via->via_params, "branch", out_branch);
}

// ---------- 常用 header 取值 ----------
std::string osip_msg_get_via(const osip_message_t *msg) {
    if (!msg) {
        return { };
    }

    osip_via_t *via = nullptr;
    if (osip_message_get_via(const_cast<osip_message_t *>(msg), 0, &via) != 0 || !via) {
        return { };
    }

    char *buffer = nullptr;
    if (osip_via_to_str(via, &buffer) != 0 || !buffer) {
        return { };
    }

    std::string result(buffer);
    osip_free(buffer)
    return result;
}

std::string osip_msg_get_from(const osip_message_t *msg) {
    if (!msg || !msg->from) {
        return { };
    }
    char *buf = nullptr;
    if (osip_from_to_str(msg->from, &buf) != 0 || !buf) {
        return { };
    }
    std::string s{buf};
    osip_free(buf)
    return s;
}

std::string osip_msg_get_to(const osip_message_t *msg) {
    if (!msg || !msg->to) {
        return { };
    }
    char *buf = nullptr;
    if (osip_to_to_str(msg->to, &buf) != 0 || !buf) {
        return { };
    }
    std::string s{buf};
    osip_free(buf)
    return s;
}

bool osip_msg_get_to_tag(const osip_message_t *msg, std::string &out_tag) {
    if (!msg || !msg->to) {
        return false;
    }

    return osip_param_get_value(&msg->to->gen_params, "tag", out_tag);
}

std::string osip_msg_get_call_id(const osip_message_t *msg) {
    if (!msg || !msg->call_id || !msg->call_id->number) {
        return { };
    }
    return {msg->call_id->number};
}

std::string osip_msg_get_cseq_method(const osip_message_t *msg) {
    if (!msg || !msg->cseq || !msg->cseq->method) {
        return { };
    }
    return {msg->cseq->method};
}

int osip_msg_get_cseq_number(const osip_message_t *msg) {
    if (!msg || !msg->cseq || !msg->cseq->number) {
        return 0;
    }
    const char *n = msg->cseq->number;
    char *end = nullptr;
    errno = 0;
    long val = std::strtol(n, &end, 10);
    // 失败条件:完全没转换 / 溢出 / 后面还有非空白剩余字符
    if (end == n || errno == ERANGE || *end != '\0') {
        return 0;
    }
    // CSeq 不会超 int 范围,且为正;再做一次窄化保护
    if (val < 0 || val > INT_MAX) {
        return 0;
    }
    return static_cast<int>(val);
}

bool osip_msg_get_from_tag(const osip_message_t *msg, std::string &out_tag) {
    if (!msg || !msg->from) {
        return false;
    }
    return osip_param_get_value(&msg->from->gen_params, "tag", out_tag);
}

// ---------- 构建标准 Via ----------
osip_via_t *osip_build_via(const std::string &branch,
                           const std::string &host,
                           const std::string &protocol) {
    osip_via_t *via = nullptr;
    if (osip_via_init(&via) != 0 || !via) {
        return nullptr;
    }
    osip_via_set_version(via, const_cast<char *>("SIP/2.0"));
    osip_via_set_protocol(via, const_cast<char *>(protocol.c_str()));
    osip_via_set_host(via, const_cast<char *>(host.c_str()));
    osip_via_set_branch(via, const_cast<char *>(branch.c_str()));  // 宏内部会复制，传 const_cast 安全
    return via;
}

std::string osip_msg_get_subject(const osip_message_t *msg) {
    if (!msg) {
        return { };
    }
    osip_header_t *subject_header = nullptr;
    int ret = osip_message_get_subject(const_cast<osip_message_t *>(msg), 0, &subject_header);
    if (ret != 0 || !subject_header) {
        return { };
    }

    char *buf = nullptr;
    if (osip_header_to_str(subject_header, &buf) != 0 || !buf) {
        return { };
    }
    std::string s{buf};
    osip_free(buf)
    return s;
}

std::string osip_msg_get_subject(const std::string &raw) {
    if (raw.empty()) {
        return { };
    }
    osip_message_t *msg = nullptr;
    if (osip_message_init(&msg) != 0 || !msg) {
        return { };
    }
    if (osip_message_parse(msg, raw.c_str(), raw.size()) != 0) {
        osip_message_free(msg);
        return { };
    }
    std::string subject = osip_msg_get_subject(msg);
    osip_message_free(msg);
    return subject;
}

std::string osip_msg_get_body(const osip_message_t *msg) {
    if (!msg) {
        return { };
    }
    osip_body_t *subject_body = nullptr;
    int ret = osip_message_get_body(const_cast<osip_message_t *>(msg), 0, &subject_body);
    if (ret != 0 || !subject_body || !subject_body->body) {
        return { };
    }
    return std::string{subject_body->body, subject_body->length};
}

std::string osip_msg_get_body(const std::string &raw) {
    if (raw.empty()) {
        return { };
    }
    osip_message_t *msg = nullptr;
    if (osip_message_init(&msg) != 0 || !msg) {
        return { };
    }
    if (osip_message_parse(msg, raw.c_str(), raw.size()) != 0) {
        osip_message_free(msg);
        return { };
    }
    std::string body = osip_msg_get_body(msg);
    osip_message_free(msg);
    return body;
}