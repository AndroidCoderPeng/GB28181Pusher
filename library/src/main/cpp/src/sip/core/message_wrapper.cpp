//
// Created by pengx on 2026/08/18.
//

#include "message_wrapper.hpp"

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static std::string trim_copy(const std::string &value) {
    const std::size_t begin = value.find_first_not_of(" \t\r\n");

    if (begin == std::string::npos) {
        return { };
    }

    const std::size_t end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

static std::string parse_message_body(const std::string &raw) {
    if (raw.empty()) {
        return { };
    }

    osip_message_t *message = nullptr;
    if (osip_message_init(&message) != 0 || !message) {
        return { };
    }

    if (osip_message_parse(message, raw.c_str(), raw.size()) != 0) {
        osip_message_free(message);
        return { };
    }

    const std::string body = osip_msg_get_body(message);
    osip_message_free(message);
    return body;
}

bool osip_param_get_value(const osip_list_t *param_list, const char *name, std::string &out_value) {
    out_value.clear();

    if (!param_list || !name || *name == '\0') {
        return false;
    }

    osip_generic_param_t *parameter = nullptr;
    char name_buffer[128] = { };
    std::snprintf(name_buffer, sizeof(name_buffer), "%s", name);
    const int result = osip_generic_param_get_byname(const_cast<osip_list_t *>(param_list),
                                                     name_buffer,
                                                     &parameter);
    if (result != 0 || !parameter || !parameter->gvalue) {
        return false;
    }

    out_value = parameter->gvalue;
    return true;
}

bool osip_via_get_branch(const osip_via_t *via, std::string &out_branch) {
    out_branch.clear();

    if (!via) {
        return false;
    }

    return osip_param_get_value(&via->via_params, "branch", out_branch);
}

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
    const std::string result(buffer);
    osip_free(buffer)
    return result;
}

std::string osip_msg_get_from(const osip_message_t *msg) {
    if (!msg || !msg->from) {
        return { };
    }

    char *buffer = nullptr;
    if (osip_from_to_str(msg->from, &buffer) != 0 || !buffer) {
        return { };
    }
    const std::string result(buffer);
    osip_free(buffer)
    return result;
}

std::string osip_msg_get_to(const osip_message_t *msg) {
    if (!msg || !msg->to) {
        return { };
    }

    char *buffer = nullptr;
    if (osip_to_to_str(msg->to, &buffer) != 0 || !buffer) {
        return { };
    }
    const std::string result(buffer);
    osip_free(buffer)
    return result;
}

bool osip_msg_get_from_tag(const osip_message_t *msg, std::string &out_tag) {
    out_tag.clear();

    if (!msg || !msg->from) {
        return false;
    }

    return osip_param_get_value(&msg->from->gen_params, "tag", out_tag);
}

bool osip_msg_get_to_tag(const osip_message_t *msg, std::string &out_tag) {
    out_tag.clear();

    if (!msg || !msg->to) {
        return false;
    }

    return osip_param_get_value(&msg->to->gen_params, "tag", out_tag);
}

std::string osip_msg_get_call_id(const osip_message_t *msg) {
    if (!msg || !msg->call_id || !msg->call_id->number) {
        return { };
    }

    return msg->call_id->number;
}

std::string osip_msg_get_cseq_method(const osip_message_t *msg) {
    if (!msg || !msg->cseq || !msg->cseq->method) {
        return { };
    }

    return msg->cseq->method;
}

int osip_msg_get_cseq_number(const osip_message_t *msg) {
    if (!msg || !msg->cseq || !msg->cseq->number) {
        return 0;
    }

    const char *number = msg->cseq->number;
    char *end = nullptr;
    errno = 0;
    const long value = std::strtol(number, &end, 10);

    if (end == number || errno == ERANGE || value <= 0 || value > INT_MAX) {
        return 0;
    }

    while (*end != '\0') {
        if (*end != ' ' && *end != '\t' && *end != '\r' & *end != '\n') {
            return 0;
        }
        ++end;
    }

    return static_cast<int>(value);
}

osip_via_t *osip_build_via(const std::string &branch,
                           const std::string &host,
                           const std::string &protocol) {
    if (branch.empty() || host.empty() || protocol.empty()) {
        return nullptr;
    }

    osip_via_t *via = nullptr;
    if (osip_via_init(&via) != 0 || !via) {
        return nullptr;
    }

    osip_via_set_version(via, osip_strdup("2.0"));
    osip_via_set_protocol(via, osip_strdup(protocol.c_str()));
    osip_via_set_host(via, osip_strdup(host.c_str()));
    osip_via_param_add(via, osip_strdup("rport"), nullptr);
    if (osip_via_set_branch(via, osip_strdup(branch.c_str())) != 0) {
        osip_via_free(via);
        return nullptr;
    }
    return via;
}

std::string osip_msg_get_subject(const osip_message_t *msg) {
    if (!msg) {
        return { };
    }

    osip_header_t *subject = nullptr;
    int ret = osip_message_get_subject(const_cast<osip_message_t *>(msg), 0, &subject);
    if (ret != 0 || !subject || !subject->hvalue) {
        return { };
    }

    return trim_copy(subject->hvalue);
}

std::string osip_msg_get_subject(const std::string &raw) {
    if (raw.empty()) {
        return { };
    }

    osip_message_t *message = nullptr;
    if (osip_message_init(&message) != 0 || !message) {
        return { };
    }

    if (osip_message_parse(message, raw.c_str(), raw.size()) != 0) {
        osip_message_free(message);
        return { };
    }

    const std::string subject = osip_msg_get_subject(message);
    osip_message_free(message);
    return subject;
}

std::string osip_msg_get_body(const osip_message_t *msg) {
    if (!msg) {
        return { };
    }

    osip_body_t *body = nullptr;
    int ret = osip_message_get_body(const_cast<osip_message_t *>(msg), 0, &body);
    if (ret != 0 || !body || !body->body || body->length <= 0) {
        return { };
    }

    return {body->body, body->length};
}

std::string osip_msg_get_body(const std::string &raw) {
    return parse_message_body(raw);
}