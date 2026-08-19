//
// Created by pengx on 2026/08/18.
//

#include "authenticator.hpp"

#include <cstdio>
#include <random>

#include <osipparser2/osip_md5.h>

#include "src/sip/core/message_wrapper.hpp"
#include "src/logger.hpp"

#define LOG_TAG "JNI-Authenticator"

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
    _nc = 0;
    _has_challenge = false;
}

bool Authenticator::has_challenge() {
    std::lock_guard<std::mutex> lock(_mutex);
    return _has_challenge;
}

bool Authenticator::parse_challenge(const osip_message_t *response) {
    if (!response) {
        return false;
    }

    // 优先取 WWW-Authenticate；没有再取 Proxy-Authenticate
    osip_header_t *auth_hdr = nullptr;
    osip_message_header_get_byname(const_cast<osip_message_t *>(response),
                                   "WWW-Authenticate",
                                   0,
                                   &auth_hdr);
    if (!auth_hdr || !auth_hdr->hvalue) {
        osip_message_header_get_byname(const_cast<osip_message_t *>(response),
                                       "Proxy-Authenticate",
                                       0,
                                       &auth_hdr);
    }
    if (!auth_hdr || !auth_hdr->hvalue) {
        Logger::tag(LOG_TAG).w("响应中无 WWW/Proxy-Authenticate 头");
        return false;
    }

    // hvalue 形如: Digest realm="...",nonce="...",algorithm=MD5,qop="auth"
    // 它本质上是一串 generic_param，但 osip 没有把 Digest 头拆成 param list，
    // 这里用简单字符串扫描解析（比强依赖 osip param 更稳）。
    std::lock_guard<std::mutex> lock(_mutex);
    std::string hv(auth_hdr->hvalue);
    _realm.clear();
    _nonce.clear();
    _algorithm.clear();
    _qop.clear();
    _nc = 0;
    _has_challenge = false;

    auto extract = [&](const char *key, std::string &out) {
        std::string k = key;
        auto pos = hv.find(k + "=");
        if (pos == std::string::npos) {
            return;
        }
        pos += k.size() + 1;
        if (pos < hv.size() && hv[pos] == '"') {       // 带引号
            auto end = hv.find('"', pos + 1);
            if (end != std::string::npos) {
                // 不带引号
                out = hv.substr(pos + 1, end - pos - 1);
            }
        } else {
            auto end = hv.find(',', pos);
            out = hv.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        }
    };

    extract("realm", _realm);
    extract("nonce", _nonce);
    extract("algorithm", _algorithm);
    extract("qop", _qop);
    if (_algorithm.empty()) {
        _algorithm = "MD5";
    }

    if (_qop.find("auth") != std::string::npos) {
        _qop = "auth";
    } else {
        _qop.clear();
    }

    if (_realm.empty() || _nonce.empty()) {
        Logger::tag(LOG_TAG).e("挑战解析失败：缺少 realm 或 nonce");
        return false;
    }

    _has_challenge = true;
    Logger::tag(LOG_TAG).d_fmt("解析挑战成功 realm=%s qop=%s", _realm.c_str(), _qop.c_str());
    return true;
}

std::string Authenticator::build_authorization(const std::string &method, const std::string &uri) {
    std::lock_guard<std::mutex> lock(_mutex);
    if (!_has_challenge || _username.empty() || _password.empty()) {
        return { };
    }

    // HA1 = MD5(username:realm:password)
    std::string ha1 = md5(_username + ":" + _realm + ":" + _password);
    // HA2 = MD5(method:uri)
    std::string ha2 = md5(method + ":" + uri);

    std::string response;
    std::string cnonce;
    std::string nc;
    if (!_qop.empty()) {
        // qop=auth: response = MD5(HA1:nonce:nc:cnonce:qop:HA2)
        cnonce = gen_cnonce();
        _nc += 1;   // 每用一次该 nonce 发认证请求，计数 +1
        char nc_buf[9];
        snprintf(nc_buf, sizeof(nc_buf), "%08x", _nc);   // 8 位十六进制，补零
        nc = nc_buf;
        response = md5(ha1 + ":" + _nonce + ":" + nc + ":" + cnonce + ":" + _qop + ":" + ha2);
    } else {
        // 无 qop: response = MD5(HA1:nonce:HA2)
        response = md5(ha1 + ":" + _nonce + ":" + ha2);
    }

    // 拼 Authorization 头（仅 Digest 之后的内容，业务层再 set 到报文）
    std::string out;
    out.reserve(256);
    out.append("Digest username=\"").append(_username).append("\",");
    out.append("realm=\"").append(_realm).append("\",");
    out.append("nonce=\"").append(_nonce).append("\",");
    out.append("uri=\"").append(uri).append("\",");
    out.append("response=\"").append(response).append("\"");
    out.append(",algorithm=").append(_algorithm);
    if (!_qop.empty()) {
        out.append(",qop=").append(_qop);
        out.append(",nc=").append(nc);
        out.append(",cnonce=\"").append(cnonce).append("\"");
    }
    return out;
}

std::string Authenticator::md5(const std::string &input) {
    osip_MD5_CTX ctx;
    osip_MD5Init(&ctx);
    osip_MD5Update(&ctx,
                   reinterpret_cast<unsigned char *>(const_cast<char *>(input.data())),
                   static_cast<unsigned int>(input.size()));
    unsigned char digest[16];
    osip_MD5Final(digest, &ctx);

    static const char *hex = "0123456789abcdef";
    std::string out;
    out.resize(32);
    for (int i = 0; i < 16; ++i) {
        out[i * 2] = hex[(digest[i] >> 4) & 0xF];
        out[i * 2 + 1] = hex[digest[i] & 0xF];
    }
    return out;
}

std::string Authenticator::gen_cnonce() {
    static std::mt19937_64 rng(std::random_device{ }());
    std::uniform_int_distribution<uint64_t> dist(0, UINT64_MAX);
    char buf[16];
    snprintf(buf, sizeof(buf), "%08llx", static_cast<unsigned long long>(dist(rng)));
    return buf;
}