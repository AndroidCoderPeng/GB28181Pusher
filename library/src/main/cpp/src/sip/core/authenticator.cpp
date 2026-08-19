//
// Created by pengx on 2026/08/18.
//

#include "authenticator.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <random>

#include <osipparser2/osip_md5.h>

#include "src/logger.hpp"

#define LOG_TAG "JNI-Authenticator"

std::string trim_copy(const std::string &value) {
    const std::size_t begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return { };
    }
    const std::size_t end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

std::string lowercase_copy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

bool is_token_boundary(const std::string &value, std::size_t position, std::size_t length) {
    const bool left_boundary = position == 0
            || value[position - 1] == ','
            || std::isspace(static_cast<unsigned char>(value[position - 1])) != 0;

    const std::size_t end = position + length;
    const bool right_boundary = end >= value.size()
            || value[end] == ','
            || std::isspace(static_cast<unsigned char>(value[end])) != 0;

    return left_boundary && right_boundary;
}

void Authenticator::set_credentials(const std::string &username, const std::string &password) {
    std::lock_guard<std::mutex> lock(_mutex);
    _username = username;
    _password = password;
}

void Authenticator::reset() {
    std::lock_guard<std::mutex> lock(_mutex);

    _realm.clear();
    _nonce.clear();
    _algorithm.clear();
    _qop.clear();

    _header_type = HeaderType::GB_AUTHORIZATION;

    _nonce_count = 0;
    _has_challenge = false;
}

bool Authenticator::parse_challenge(const osip_message_t *response) {
    if (!response) {
        return false;
    }

    osip_header_t *challenge_header = nullptr;
    const char *header_name = nullptr;
    const int status_code = osip_message_get_status_code(const_cast<osip_message_t *>(response));
    if (status_code == 407) {
        header_name = "Proxy-Authenticate";
        _header_type = HeaderType::GB_PROXY_AUTHORIZATION;
    } else {
        header_name = "WWW-Authenticate";
        _header_type = HeaderType::GB_AUTHORIZATION;
    }
    osip_message_header_get_byname(const_cast<osip_message_t *>(response),
                                   const_cast<char *>(header_name),
                                   0,
                                   &challenge_header);

    // 某些平台状态码不规范，保留备用查找。
    if ((!challenge_header || !challenge_header->hvalue) && status_code != 407) {
        osip_message_header_get_byname(
                const_cast<osip_message_t *>(response),
                const_cast<char *>("Proxy-Authenticate"),
                0,
                &challenge_header);
        if (challenge_header && challenge_header->hvalue) {
            _header_type = HeaderType::GB_PROXY_AUTHORIZATION;
        }
    }

    if (!challenge_header || !challenge_header->hvalue) {
        Logger::tag(LOG_TAG).w("响应中没有 Digest challenge");
        return false;
    }

    const std::string challenge = trim_copy(challenge_header->hvalue);
    if (!is_digest_challenge(challenge)) {
        Logger::tag(LOG_TAG).w("响应中的认证方案不是 Digest");
        return false;
    }

    std::string realm;
    std::string nonce;
    std::string algorithm;
    std::string qop;
    if (!extract_parameter(challenge, "realm", realm)
            || !extract_parameter(challenge, "nonce", nonce)) {
        Logger::tag(LOG_TAG).e("Digest challenge 缺少 realm 或 nonce");
        return false;
    }
    extract_parameter(challenge, "algorithm", algorithm);
    extract_parameter(challenge, "qop", qop);

    if (algorithm.empty()) {
        algorithm = "MD5";
    }
    algorithm = lowercase_copy(trim_copy(algorithm));

    // 当前实现只支持 MD5。
    // MD5-sess 的 HA1 计算方式不同，不能按普通 MD5 使用。
    if (algorithm != "md5") {
        Logger::tag(LOG_TAG).e_fmt("暂不支持 Digest algorithm=%s", algorithm.c_str());
        return false;
    }

    qop = select_qop(qop);

    {
        std::lock_guard<std::mutex> lock(_mutex);
        _realm = realm;
        _nonce = nonce;
        _algorithm = "MD5";
        _qop = qop;
        _nonce_count = 0;
        _has_challenge = true;
    }

    Logger::tag(LOG_TAG).d_fmt(
            "Digest challenge 解析成功 realm=%s qop=%s type=%s",
            realm.c_str(),
            qop.c_str(),
            _header_type == HeaderType::GB_AUTHORIZATION ? "Authorization" : "Proxy-Authorization");
    return true;
}

bool Authenticator::has_challenge() {
    std::lock_guard<std::mutex> lock(_mutex);
    return _has_challenge;
}

Authenticator::HeaderType Authenticator::header_type() {
    std::lock_guard<std::mutex> lock(_mutex);
    return _header_type;
}

std::string Authenticator::header_name() {
    std::lock_guard<std::mutex> lock(_mutex);
    return _header_type == HeaderType::GB_AUTHORIZATION ? "Authorization" : "Proxy-Authorization";
}

std::string Authenticator::build_authorization(const std::string &method, const std::string &uri) {
    if (method.empty() || uri.empty()) {
        return { };
    }

    std::lock_guard<std::mutex> lock(_mutex);
    if (!_has_challenge || _username.empty() || _password.empty() || _realm.empty()
            || _nonce.empty()) {
        return { };
    }

    // HA1 = MD5(username:realm:password)
    std::string ha1 = md5(_username + ":" + _realm + ":" + _password);
    // HA2 = MD5(method:uri)
    std::string ha2 = md5(method + ":" + uri);

    std::string response;
    std::string cnonce;
    std::string nonce_count;
    if (_qop == "auth") {
        cnonce = generate_cnonce();
        ++_nonce_count;

        char nonce_count_buffer[9] = { };
        std::snprintf(nonce_count_buffer, sizeof(nonce_count_buffer), "%08x", _nonce_count);
        nonce_count = nonce_count_buffer;

        response = md5(
                ha1 + ":" + _nonce + ":" + nonce_count + ":" + cnonce + ":" + _qop + ":" + ha2
        );
    } else {
        response = md5(ha1 + ":" + _nonce + ":" + ha2);
    }

    // 拼 Authorization 头（仅 Digest 之后的内容，业务层再 set 到报文）
    std::string authorization;
    authorization.reserve(320);

    authorization.append("Digest username=\"");
    authorization.append(_username);
    authorization.append("\", ");

    authorization.append("realm=\"");
    authorization.append(_realm);
    authorization.append("\", ");

    authorization.append("nonce=\"");
    authorization.append(_nonce);
    authorization.append("\", ");

    authorization.append("uri=\"");
    authorization.append(uri);
    authorization.append("\", ");

    authorization.append("response=\"");
    authorization.append(response);
    authorization.append("\", ");

    authorization.append("algorithm=");
    authorization.append(_algorithm);

    if (_qop == "auth") {
        authorization.append(", qop=");
        authorization.append(_qop);

        authorization.append(", nc=");
        authorization.append(nonce_count);

        authorization.append(", cnonce=\"");
        authorization.append(cnonce);
        authorization.append("\"");
    }
    return authorization;
}

bool Authenticator::extract_parameter(const std::string &challenge,
                                      const std::string &parameter_name,
                                      std::string &out_value) {
    out_value.clear();

    const std::string lower_challenge = lowercase_copy(challenge);
    const std::string lower_name = lowercase_copy(parameter_name);
    std::size_t search_position = 0;
    while (search_position < challenge.size()) {
        const std::size_t position = lower_challenge.find(lower_name, search_position);
        if (position == std::string::npos) {
            return false;
        }

        if (!is_token_boundary(lower_challenge, position, lower_name.size())) {
            search_position = position + lower_name.size();
            continue;
        }

        std::size_t cursor = position + lower_name.size();
        while (cursor < challenge.size() &&
                std::isspace(static_cast<unsigned char>(challenge[cursor])) != 0) {
            ++cursor;
        }

        if (cursor >= challenge.size() || challenge[cursor] != '=') {
            search_position = cursor;
            continue;
        }

        ++cursor;

        while (cursor < challenge.size() &&
                std::isspace(static_cast<unsigned char>(challenge[cursor])) != 0) {
            ++cursor;
        }

        if (cursor >= challenge.size()) {
            return false;
        }

        if (challenge[cursor] == '"') {
            ++cursor;

            const std::size_t value_begin = cursor;
            bool escaped = false;
            while (cursor < challenge.size()) {
                const char character = challenge[cursor];

                if (escaped) {
                    escaped = false;
                    ++cursor;
                    continue;
                }

                if (character == '\\') {
                    escaped = true;
                    ++cursor;
                    continue;
                }

                if (character == '"') {
                    out_value = challenge.substr(value_begin, cursor - value_begin);
                    return true;
                }

                ++cursor;
            }

            return false;
        }

        const std::size_t value_begin = cursor;

        while (cursor < challenge.size() && challenge[cursor] != ',') {
            ++cursor;
        }

        out_value = trim_copy(challenge.substr(value_begin, cursor - value_begin));
        return !out_value.empty();
    }
    return false;
}

std::string Authenticator::select_qop(const std::string &qop_value) {
    const std::string qop = lowercase_copy(trim_copy(qop_value));
    if (qop.empty()) {
        return { };
    }

    std::size_t begin = 0;
    while (begin < qop.size()) {
        const std::size_t end = qop.find(',', begin);
        const std::string token = trim_copy(qop.substr(begin,
                                                       end == std::string::npos ? std::string::npos
                                                                                : end - begin));
        if (token == "auth") {
            return "auth";
        }
        if (end == std::string::npos) {
            break;
        }

        begin = end + 1;
    }
    // auth-int 需要对 body 计算摘要。
    // 当前 Core 没有把 body 传入认证器，因此不选择它。
    return { };
}

bool Authenticator::is_digest_challenge(const std::string &challenge) {
    const std::size_t scheme_end = challenge.find_first_of(" \t,");
    const std::string scheme = lowercase_copy(challenge.substr(0,
                                                               scheme_end == std::string::npos
                                                               ? challenge.size() : scheme_end));
    return scheme == "digest";
}

std::string Authenticator::md5(const std::string &input) {
    osip_MD5_CTX context;
    osip_MD5Init(&context);
    osip_MD5Update(&context,
                   reinterpret_cast<unsigned char *>(const_cast<char *>(input.data())),
                   static_cast<unsigned int>(input.size()));
    unsigned char digest[16];
    osip_MD5Final(digest, &context);

    static const char *hex = "0123456789abcdef";
    std::string result(32, '0');
    for (int i = 0; i < 16; ++i) {
        result[i * 2] = hex[(digest[i] >> 4) & 0xF];
        result[i * 2 + 1] = hex[digest[i] & 0xF];
    }
    return result;
}

std::string Authenticator::generate_cnonce() {
    static std::mt19937_64 random_engine(std::random_device{ }());
    std::uniform_int_distribution<std::uint64_t> distribution(0, UINT64_MAX);
    char buffer[32] = { };
    snprintf(buffer,
             sizeof(buffer),
             "%016llx",
             static_cast<unsigned long long>(distribution(random_engine)));
    return buffer;
}