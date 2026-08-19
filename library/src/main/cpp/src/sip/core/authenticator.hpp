//
// Created by pengx on 2026/08/18.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_AUTHENTICATOR_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_AUTHENTICATOR_HPP_

#include <cstdint>
#include <mutex>
#include <string>

#include <osipparser2/osip_parser.h>

class Authenticator {
public:
    enum class HeaderType {
        GB_AUTHORIZATION,
        GB_PROXY_AUTHORIZATION
    };

    Authenticator() = default;

    Authenticator(const Authenticator &) = delete;
    Authenticator &operator=(const Authenticator &) = delete;

    /**
     * 设置 Digest 用户名和密码。
     */
    void set_credentials(const std::string &username, const std::string &password);

    /**
     * 解析 401/407 响应中的 Digest challenge。
     *
     * 401:
     *   WWW-Authenticate
     *
     * 407:
     *   Proxy-Authenticate
     */
    bool parse_challenge(const osip_message_t *response);

    /**
     * 当前是否存在可用 challenge。
     */
    bool has_challenge();

    /**
     * 当前 challenge 应该使用哪个认证头。
     */
    HeaderType header_type();

    /**
     * 返回认证头名称。
     *
     * 401 -> Authorization
     * 407 -> Proxy-Authorization
     */
    std::string header_name();

    /**
     * 构造 Digest 认证头的完整值。
     *
     * 返回示例：
     *
     * Digest username="user",
     * realm="example.com",
     * nonce="xxx",
     * uri="sip:example.com",
     * response="xxx",
     * algorithm=MD5,
     * qop=auth,
     * nc=00000001,
     * cnonce="xxx"
     */
    std::string build_authorization(const std::string &method, const std::string &uri);

    /**
     * 清除当前 challenge、nonce 和计数器。
     *
     * 用户名和密码保留，便于重连后继续使用同一凭证。
     */
    void reset();

private:
    std::mutex _mutex;

    std::string _username;
    std::string _password;

    std::string _realm;
    std::string _nonce;
    std::string _algorithm;
    std::string _qop;

    HeaderType _header_type = HeaderType::GB_AUTHORIZATION;

    bool _has_challenge = false;

    // RFC 7616 qop=auth 的 nonce-count。
    std::uint32_t _nonce_count = 0;

    /**
     * 从认证头中解析指定参数。
     *
     * 支持：
     *
     * realm="example"
     * realm = "example"
     * algorithm=MD5
     */
    bool extract_parameter(const std::string &challenge,
                           const std::string &parameter_name,
                           std::string &out_value);

    /**
     * 判断 challenge 是否使用 Digest 认证方案。
     */
    bool is_digest_challenge(const std::string &challenge);

    /**
     * 选择 qop。
     *
     * 当前只支持 auth。
     * auth-int 需要对消息体计算摘要，暂不选择。
     */
    std::string select_qop(const std::string &qop_value);

    /**
     * 计算 MD5 十六进制字符串。
     */
    std::string md5(const std::string &input);

    /**
     * 生成 cnonce。
     */
    std::string generate_cnonce();
};

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_AUTHENTICATOR_HPP_
