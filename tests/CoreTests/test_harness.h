#pragma once

// 极简自写测试框架：不依赖 assert，Debug/Release 都会执行并记录检查结果。

#include <cmath>
#include <cstdio>

namespace testing {

struct Context {
    int checks = 0;
    int failures = 0;
};

inline void fail(Context& ctx, const char* file, int line, const char* expression) {
    ++ctx.failures;
    std::printf("  [FAIL] %s:%d: %s\n", file, line, expression);
}

inline void check(Context& ctx, bool ok, const char* file, int line, const char* expression) {
    ++ctx.checks;
    if (!ok) {
        fail(ctx, file, line, expression);
    }
}

inline void checkNear(Context& ctx, double actual, double expected, double eps, const char* file, int line,
                      const char* expression) {
    ++ctx.checks;
    if (!(std::abs(actual - expected) <= eps)) {
        ++ctx.failures;
        std::printf("  [FAIL] %s:%d: %s (actual=%.17g, expected=%.17g, eps=%.3g)\n", file, line, expression, actual,
                    expected, eps);
    }
}

} // namespace testing

#define CHECK(ctx, expression) ::testing::check((ctx), static_cast<bool>(expression), __FILE__, __LINE__, #expression)
#define CHECK_NEAR(ctx, actual, expected, eps) \
    ::testing::checkNear((ctx), static_cast<double>(actual), static_cast<double>(expected), static_cast<double>(eps), \
                         __FILE__, __LINE__, #actual " ~= " #expected)
