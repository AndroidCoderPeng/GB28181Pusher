//
// 极简测试框架：不引入 gtest 等外部依赖，保证在 NDK/host 上都能直接编译运行。
//

#ifndef GB28181PUSHER_LIBRARY_SRC_TEST_CPP_TEST_SUPPORT_HPP_
#define GB28181PUSHER_LIBRARY_SRC_TEST_CPP_TEST_SUPPORT_HPP_

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace test_support {

    struct TestCase {
        std::string name;
        std::function<void()> fn;
    };

    inline std::vector<TestCase> &registry() {
        static std::vector<TestCase> cases;
        return cases;
    }

    struct Registrar {
        Registrar(const char *name, std::function<void()> fn) {
            registry().push_back(TestCase{name, std::move(fn)});
        }
    };

    struct AssertionFailure {
        std::string message;
    };

    inline void fail(const char *file, int line, const char *expr, const std::string &detail) {
        throw AssertionFailure{std::string(file) + ":" + std::to_string(line) + " CHECK(" + expr +
                               ") 失败 " + detail};
    }

    inline std::string to_hex(const std::vector<uint8_t> &data, size_t from, size_t len) {
        static const char *digits = "0123456789ABCDEF";
        std::string out;
        for (size_t i = from; i < from + len && i < data.size(); i++) {
            if (!out.empty()) {
                out += ' ';
            }
            out += digits[(data[i] >> 4) & 0x0F];
            out += digits[data[i] & 0x0F];
        }
        return out;
    }

    inline std::string to_hex(const std::vector<uint8_t> &data) {
        return to_hex(data, 0, data.size());
    }

    inline std::vector<uint8_t> bytes(std::initializer_list<uint8_t> values) {
        return std::vector<uint8_t>(values);
    }

} // namespace test_support

#define TEST_CASE(name)                                                                        \
    static void name();                                                                       \
    static ::test_support::Registrar registrar_##name(#name, name);                            \
    static void name()

#define CHECK(expr)                                                                           \
    do {                                                                                      \
        if (!(expr)) {                                                                        \
            ::test_support::fail(__FILE__, __LINE__, #expr, "");                              \
        }                                                                                     \
    } while (false)

#define CHECK_EQ_INT(actual, expected)                                                        \
    do {                                                                                      \
        const long long actual_value = static_cast<long long>(actual);                        \
        const long long expected_value = static_cast<long long>(expected);                    \
        if (actual_value != expected_value) {                                                 \
            ::test_support::fail(__FILE__, __LINE__, #actual " == " #expected,                \
                                 "实际=" + std::to_string(actual_value) +                     \
                                 " 期望=" + std::to_string(expected_value));                   \
        }                                                                                     \
    } while (false)

#define CHECK_EQ_STR(actual, expected)                                                        \
    do {                                                                                      \
        const std::string actual_value = (actual);                                            \
        const std::string expected_value = (expected);                                        \
        if (actual_value != expected_value) {                                                  \
            ::test_support::fail(__FILE__, __LINE__, #actual " == " #expected,                \
                                 "实际=[" + actual_value + "] 期望=[" + expected_value + "]"); \
        }                                                                                     \
    } while (false)

#define CHECK_EQ_BYTES(actual, expected)                                                      \
    do {                                                                                      \
        const std::vector<uint8_t> actual_value = (actual);                                   \
        const std::vector<uint8_t> expected_value = (expected);                               \
        if (actual_value != expected_value) {                                                  \
            ::test_support::fail(__FILE__, __LINE__, #actual " == " #expected,                \
                                 "实际=[" + ::test_support::to_hex(actual_value) +             \
                                 "] 期望=[" + ::test_support::to_hex(expected_value) + "]");  \
        }                                                                                     \
    } while (false)

#endif // GB28181PUSHER_LIBRARY_SRC_TEST_CPP_TEST_SUPPORT_HPP_
