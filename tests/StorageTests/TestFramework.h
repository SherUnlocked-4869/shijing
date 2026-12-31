// 拾景 · 自写测试框架（不使用 assert；Release 也检查）。CHECK 失败后继续，REQUIRE 失败后返回当前用例。
#pragma once

#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace shijing::test {

struct TestCase {
    std::string group;
    std::string name;
    void (*fn)();
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> cases;
    return cases;
}

struct Registrar {
    Registrar(const char* group, const char* name, void (*fn)()) {
        registry().push_back(TestCase{group, name, fn});
    }
};

inline int g_checks = 0;
inline int g_failures = 0;
inline std::vector<std::string> g_failureMessages;

void recordFailure(const char* file, int line, std::string message);

inline bool check(bool condition, const char* file, int line, std::string expression) {
    ++g_checks;
    if (!condition) {
        recordFailure(file, line, std::move(expression));
        return false;
    }
    return true;
}

// ---- describe：仅用于失败信息 ----
inline std::string escapeWide(std::wstring_view text) {
    std::string out = "L\"";
    for (const wchar_t ch : text) {
        const unsigned int c = static_cast<unsigned int>(ch);
        if (c == '\\') {
            out += "\\\\";
        } else if (c == '"') {
            out += "\\\"";
        } else if (c >= 0x20 && c < 0x7F) {
            out.push_back(static_cast<char>(c));
        } else {
            char buffer[16];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", c);
            out += buffer;
        }
    }
    out += "\"";
    return out;
}

inline std::string escapeNarrow(std::string_view text) {
    std::string out = "\"";
    for (const char raw : text) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c >= 0x20 && c < 0x7F) out.push_back(raw);
        else {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\x%02x", static_cast<unsigned int>(c));
            out += buffer;
        }
    }
    out += "\"";
    return out;
}

inline std::string describe(const std::string& value) { return escapeNarrow(value); }
inline std::string describe(std::string_view value) { return escapeNarrow(value); }
inline std::string describe(const char* value) { return value != nullptr ? escapeNarrow(value) : "(null)"; }
inline std::string describe(const std::wstring& value) { return escapeWide(value); }
inline std::string describe(std::wstring_view value) { return escapeWide(value); }
inline std::string describe(bool value) { return value ? "true" : "false"; }

template <typename T>
std::string describe(const std::optional<T>& value) {
    if (!value.has_value()) return "nullopt";
    return "optional(" + describe(*value) + ")";
}

template <typename T>
    requires std::is_integral_v<T>
std::string describe(T value) {
    if constexpr (std::is_signed_v<T>) return std::to_string(static_cast<long long>(value));
    else return std::to_string(static_cast<unsigned long long>(value));
}

template <typename T>
    requires std::is_floating_point_v<T>
std::string describe(T value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", static_cast<double>(value));
    return buffer;
}

template <typename T>
std::string describe(const std::vector<T>& values) {
    std::string out = "[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i != 0) out += ", ";
        out += describe(values[i]);
    }
    out += "]";
    return out;
}

template <typename A, typename B>
bool checkEqual(const A& expected, const B& actual, const char* expectedExpr, const char* actualExpr, const char* file, int line) {
    ++g_checks;
    if (expected == actual) return true;
    recordFailure(file, line, std::string("CHECK_EQ(") + expectedExpr + ", " + actualExpr + "): expected " + describe(expected) +
                                    ", actual " + describe(actual));
    return false;
}

}  // namespace shijing::test

#define TEST_CASE(group, name)                                                                      \
    static void shijing_test_##group##_##name();                                                    \
    static const ::shijing::test::Registrar shijing_registrar_##group##_##name(#group, #name,      \
                                                                               &shijing_test_##group##_##name); \
    static void shijing_test_##group##_##name()

#define CHECK(condition) ::shijing::test::check((condition), __FILE__, __LINE__, "CHECK(" #condition ")")
#define CHECK_FALSE(condition) ::shijing::test::check(!(condition), __FILE__, __LINE__, "CHECK_FALSE(" #condition ")")
#define REQUIRE(condition)                                 \
    do {                                                   \
        if (!CHECK(condition)) return;                     \
    } while (false)
#define CHECK_MSG(condition, message) \
    ::shijing::test::check((condition), __FILE__, __LINE__, std::string("CHECK(" #condition "): ") + (message))
#define REQUIRE_MSG(condition, message)                        \
    do {                                                       \
        if (!CHECK_MSG(condition, message)) return;            \
    } while (false)
#define CHECK_EQ(expected, actual) \
    ::shijing::test::checkEqual((expected), (actual), #expected, #actual, __FILE__, __LINE__)
#define REQUIRE_EQ(expected, actual)                                 \
    do {                                                             \
        if (!CHECK_EQ((expected), (actual))) return;                 \
    } while (false)
