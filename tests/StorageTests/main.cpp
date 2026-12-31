// 拾景 · StorageTests 入口：按组过滤运行；返回非零表示失败。不使用 assert。
#include "TestFramework.h"

#include <cstdio>
#include <exception>
#include <string>

namespace shijing::test {

void recordFailure(const char* file, int line, std::string message) {
    ++g_failures;
    std::string text = std::string(file) + ":" + std::to_string(line) + ": " + message;
    g_failureMessages.push_back(text);
    std::printf("    FAIL %s\n", text.c_str());
}

}  // namespace shijing::test

int main(int argc, char** argv) {
    const std::string filter = (argc > 1 && std::string(argv[1]) != "all") ? std::string(argv[1]) : std::string();
    int run = 0;
    int failed = 0;
    for (const auto& testCase : shijing::test::registry()) {
        if (!filter.empty() && testCase.group != filter) continue;
        std::printf("[ RUN      ] %s.%s\n", testCase.group.c_str(), testCase.name.c_str());
        std::fflush(stdout);
        const int checksBefore = shijing::test::g_checks;
        const int failuresBefore = shijing::test::g_failures;
        try {
            testCase.fn();
        } catch (const std::exception& exception) {
            ++shijing::test::g_checks;
            shijing::test::recordFailure(__FILE__, __LINE__, std::string("unhandled std::exception: ") + exception.what());
        } catch (...) {
            ++shijing::test::g_checks;
            shijing::test::recordFailure(__FILE__, __LINE__, "unhandled non-std exception");
        }
        ++run;
        const bool ok = shijing::test::g_failures == failuresBefore;
        if (!ok) ++failed;
        std::printf("[ %s ] %s.%s (%d checks)\n", ok ? "      OK" : "  FAILED", testCase.group.c_str(), testCase.name.c_str(),
                    shijing::test::g_checks - checksBefore);
        std::fflush(stdout);
    }
    std::printf("\nstorage tests: %d run, %d passed, %d failed, %d checks\n", run, run - failed, failed, shijing::test::g_checks);
    if (run == 0) {
        std::printf("no test matched filter '%s'\n", filter.c_str());
        return 2;
    }
    return failed == 0 ? 0 : 1;
}
