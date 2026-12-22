//
// native 单测入口：逐个执行注册的用例，输出结果并返回退出码。
//

#include "test_support.hpp"

#include <cstdio>

int main() {
    auto &cases = test_support::registry();
    int passed = 0;
    int failed = 0;

    std::printf("pusher native tests: %zu cases\n", cases.size());
    for (const auto &test_case : cases) {
        try {
            test_case.fn();
            passed++;
            std::printf("[PASS] %s\n", test_case.name.c_str());
        } catch (const test_support::AssertionFailure &failure) {
            failed++;
            std::printf("[FAIL] %s -> %s\n", test_case.name.c_str(), failure.message.c_str());
        } catch (const std::exception &exception) {
            failed++;
            std::printf("[FAIL] %s -> 未捕获异常: %s\n", test_case.name.c_str(), exception.what());
        }
    }

    std::printf("result: %d passed, %d failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}
