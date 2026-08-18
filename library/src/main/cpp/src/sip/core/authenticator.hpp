//
// Created by pengx on 2026/08/18.
//
// authenticator.hpp
// SIP 摘要认证（Digest Authentication）。
// 替代 eXosip_add_authentication / eXosip 内部挑战处理。
// 负责：解析 401/407 的 WWW-Authenticate 挑战 + 计算 Authorization 头。
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_AUTHENTICATOR_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_AUTHENTICATOR_HPP_

#include <mutex>
#include <string>

#include <osipparser2/osip_parser.h>

class Authenticator {
public:
    Authenticator() = default;

    // 配置本地凭证（设备国标 ID 作为 username，password 为平台密码）
    void set_credentials(const std::string &username, const std::string &password);

    // 从 401/407 响应解析 WWW-Authenticate / Proxy-Authenticate 挑战。
    // 成功返回 true，并缓存 realm/nonce/qop/algorithm 供后续 build_authorization 使用。
    bool parse_challenge(const osip_message_t *response);

    // 是否已拿到有效的挑战（即收到过 401/407）
    bool has_challenge();

    // 计算 Authorization 头字符串（不含 "Authorization: " 前缀，仅 Digest 之后的内容）。
    // method: 如 "REGISTER"；uri: 如 "sip:192.168.1.10:5060"
    // 若尚未解析到挑战，返回空串。
    std::string build_authorization(const std::string &method, const std::string &uri);

    // 清空挑战状态（注销/重连时调用）
    void reset();

private:
    std::mutex _mutex;
    std::string _username;
    std::string _password;

    // 解析出的挑战参数
    std::string _realm;
    std::string _nonce;
    std::string _algorithm;   // 默认 "MD5"
    std::string _qop;         // 空表示无 qop
    bool _has_challenge = false;
    uint32_t _nc = 0;   // 当前 nonce 对应的计数，输出时格式化为 8 位十六进制；parse_challenge 拿到新 nonce 时归零

    std::string md5(const std::string &input);
    std::string gen_cnonce();   // 生成客户端 nonce（qop=auth 用）
};

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_AUTHENTICATOR_HPP_
