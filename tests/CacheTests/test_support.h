#pragma once

// 测试支持：微型断言/注册框架 + 目录/文件辅助。断言只在主线程调用（并发测试在 join 后断言）。

#ifndef NOMINMAX
#  define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "test_workdir.h"

namespace cachetest {

struct TestCase {
    const char* name = nullptr;
    void (*function)() = nullptr;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

struct TestRegistrar {
    TestRegistrar(const char* name, void (*function)()) { registry().push_back(TestCase{ name, function }); }
};

inline int g_checks = 0;
inline int g_failures = 0;
inline const char* g_currentTest = "";

inline void checkImpl(bool ok, const char* expression, const char* file, int line, const std::string& detail = {}) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::printf("FAIL %s at %s:%d: %s%s%s\n", g_currentTest, file, line, expression,
                detail.empty() ? "" : " -> ", detail.c_str());
}

inline void check(bool condition, const char* expression, const char* file, int line) {
    checkImpl(condition, expression, file, line);
}

template <typename A, typename B>
inline void checkEq(const A& actual, const B& expected, const char* expression, const char* file, int line) {
    if (actual == expected) {
        checkImpl(true, expression, file, line);
        return;
    }
    std::ostringstream detail;
    auto describe = [](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (requires(std::ostringstream& os, const T& item) { os << item; }) {
            std::ostringstream os;
            os << value;
            return os.str();
        } else {
            return std::string("<unprintable>");
        }
    };
    detail << describe(actual) << " != " << describe(expected);
    checkImpl(false, expression, file, line, detail.str());
}

#define CHECK(condition) ::cachetest::check(static_cast<bool>(condition), #condition, __FILE__, __LINE__)
#define CHECK_EQ(actual, expected) ::cachetest::checkEq((actual), (expected), #actual " == " #expected, __FILE__, __LINE__)
#define TEST_CASE(name) \
    static void name(); \
    static const ::cachetest::TestRegistrar name##_registrar(#name, &name); \
    static void name()

inline const std::filesystem::path& runRoot() {
    static const std::filesystem::path root = [] {
        std::filesystem::path value(kCacheTestWorkRoot);
        value /= ("run-" + std::to_string(GetCurrentProcessId()));
        return value;
    }();
    return root;
}

class TempDir {
public:
    explicit TempDir(const std::string& name) {
        static std::atomic<unsigned int> counter{ 0 };
        path_ = runRoot() / (name + "-" + std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

inline std::vector<std::uint8_t> readAll(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const std::streamoff size = in.tellg();
    if (size <= 0) return {};
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    in.seekg(0, std::ios::beg);
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!in) return {};
    return data;
}

inline bool writeAll(const std::filesystem::path& path, const std::vector<std::uint8_t>& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    if (!data.empty()) {
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    out.flush();
    return static_cast<bool>(out);
}

inline std::string narrowAscii(const std::wstring& text) {
    std::string result;
    result.reserve(text.size());
    for (const wchar_t c : text) {
        result.push_back(c <= 0x7f ? static_cast<char>(c) : '?');
    }
    return result;
}

inline std::vector<std::string> fileNames(const std::filesystem::path& directory) {
    std::vector<std::string> names;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fileEc;
        if (!it->is_regular_file(fileEc)) continue;
        names.push_back(narrowAscii(it->path().filename().wstring()));
    }
    return names;
}

inline bool containsName(const std::vector<std::string>& names, std::string_view wanted) {
    for (const std::string& name : names) {
        if (name == wanted) return true;
    }
    return false;
}

inline std::size_t countTempFiles(const std::filesystem::path& directory) {
    std::size_t count = 0;
    for (const std::string& name : fileNames(directory)) {
        // 只统计库自身格式 .tmp-<digits>-<digits>，无关的 .tmp-abc 不计入。
        if (name.rfind(".tmp-", 0) != 0) continue;
        std::size_t i = 5;
        const std::size_t firstStart = i;
        while (i < name.size() && name[i] >= '0' && name[i] <= '9') ++i;
        if (i == firstStart || i >= name.size() || name[i] != '-') continue;
        ++i;
        const std::size_t secondStart = i;
        while (i < name.size() && name[i] >= '0' && name[i] <= '9') ++i;
        if (i > secondStart && i == name.size()) ++count;
    }
    return count;
}

inline std::filesystem::path entryFile(const std::filesystem::path& root, const std::string& key) {
    return root / (key + ".sjthumb");
}

inline bool setWriteAge(const std::filesystem::path& path, std::chrono::seconds age) {
    std::error_code ec;
    const auto when = std::filesystem::file_time_type::clock::now() - age;
    std::filesystem::last_write_time(path, when, ec);
    return !ec;
}

} // namespace cachetest
