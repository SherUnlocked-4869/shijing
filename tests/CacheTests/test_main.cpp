#include "test_support.h"

#include <exception>

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("Shijing cache tests: %zu case(s)\n", cachetest::registry().size());
    int passed = 0;
    for (const cachetest::TestCase& test : cachetest::registry()) {
        cachetest::g_currentTest = test.name;
        const int before = cachetest::g_failures;
        try {
            test.function();
        } catch (const std::exception& error) {
            ++cachetest::g_failures;
            std::printf("FAIL %s: uncaught std::exception: %s\n", test.name, error.what());
        } catch (...) {
            ++cachetest::g_failures;
            std::printf("FAIL %s: uncaught unknown exception\n", test.name);
        }
        if (cachetest::g_failures == before) {
            ++passed;
            std::printf("[PASS] %s\n", test.name);
        } else {
            std::printf("[FAIL] %s\n", test.name);
        }
    }
    std::error_code ec;
    std::filesystem::remove_all(cachetest::runRoot(), ec);
    std::printf("SUMMARY: %zu tests, %d checks, %d failures (%d passed)\n",
                cachetest::registry().size(), cachetest::g_checks, cachetest::g_failures, passed);
    return cachetest::g_failures == 0 ? 0 : 1;
}
