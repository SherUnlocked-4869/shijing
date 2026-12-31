// 拾景 · 存储测试支撑：独立临时目录、原始 sqlite3 句柄（用于夹具与结构核对）。
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <sqlite3.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "LibraryStore.h"
#include "TestFramework.h"

namespace shijing::test {

inline std::string pathToUtf8(const std::filesystem::path& path) {
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

// 每个用例独立的临时目录；析构时删除。目录名与仓库、用户无关。
class TempDir {
public:
    explicit TempDir(const char* label) {
        static std::atomic<unsigned> counter{0};
        const unsigned index = counter.fetch_add(1);
        label_ = label;
        std::wstring name = L"shijing_storage_tests_";
        name += std::to_wstring(static_cast<unsigned long>(GetCurrentProcessId()));
        name += L"_";
        name += std::to_wstring(index);
        name += L"_";
        for (const char* p = label; p != nullptr && *p != '\0'; ++p) name.push_back(static_cast<wchar_t>(*p));
        path_ = std::filesystem::temp_directory_path() / name;
        std::error_code ec;
        std::filesystem::create_directories(path_, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const { return path_; }
    std::wstring dbPath(const std::wstring& relative = L"library.db") const {
        return (path_ / relative).wstring();
    }
    std::filesystem::path file(const std::wstring& relative) const { return path_ / relative; }

private:
    std::filesystem::path path_;
    std::string label_;
};

// 原始 SQLite 连接：测试夹具与结构核对专用（不经 LibraryStore）。
class RawDb {
public:
    explicit RawDb(const std::filesystem::path& path, bool create = false) {
        const std::string utf8 = pathToUtf8(path);
        int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX;
        if (create) flags |= SQLITE_OPEN_CREATE;
        const int rc = sqlite3_open_v2(utf8.c_str(), &db_, flags, nullptr);
        if (rc != SQLITE_OK) {
            message_ = db_ != nullptr ? sqlite3_errmsg(db_) : "open failed";
            if (db_ != nullptr) {
                sqlite3_close_v2(db_);
                db_ = nullptr;
            }
        }
    }
    ~RawDb() { close(); }
    RawDb(const RawDb&) = delete;
    RawDb& operator=(const RawDb&) = delete;

    void close() {
        if (db_ != nullptr) {
            sqlite3_close_v2(db_);
            db_ = nullptr;
        }
    }
    bool ok() const { return db_ != nullptr; }
    sqlite3* get() const { return db_; }

    // 执行任意 SQL（测试夹具使用；返回 SQLite 结果码）。
    int execRc(const std::string& sql) {
        char* message = nullptr;
        const int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &message);
        lastRc_ = rc;
        message_ = message != nullptr ? message : (db_ != nullptr ? sqlite3_errmsg(db_) : "no database");
        sqlite3_free(message);
        return rc;
    }
    bool exec(const std::string& sql) { return execRc(sql) == SQLITE_OK; }
    int lastRc() const { return lastRc_; }
    const std::string& lastError() const { return message_; }

    std::optional<std::int64_t> queryInt(const std::string& sql) const {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
        std::optional<std::int64_t> result;
        if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_type(stmt, 0) != SQLITE_NULL) {
            result = sqlite3_column_int64(stmt, 0);
        }
        sqlite3_finalize(stmt);
        return result;
    }
    std::optional<double> queryDouble(const std::string& sql) const {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
        std::optional<double> result;
        if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_type(stmt, 0) != SQLITE_NULL) {
            result = sqlite3_column_double(stmt, 0);
        }
        sqlite3_finalize(stmt);
        return result;
    }
    std::optional<std::string> queryText(const std::string& sql) const {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
        std::optional<std::string> result;
        if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_type(stmt, 0) != SQLITE_NULL) {
            const unsigned char* text = sqlite3_column_text(stmt, 0);
            const int count = sqlite3_column_bytes(stmt, 0);
            result = std::string(reinterpret_cast<const char*>(text), static_cast<std::size_t>(count));
        }
        sqlite3_finalize(stmt);
        return result;
    }
    std::int64_t countRows(const std::string& table) const {
        return queryInt("SELECT COUNT(*) FROM " + table).value_or(-1);
    }
    bool tableExists(const std::string& name) const {
        return queryInt("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = '" + name + "'").value_or(0) > 0;
    }
    std::optional<std::string> schemaSql(const std::string& type, const std::string& name) const {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT sql FROM sqlite_master WHERE type = ?1 AND name = ?2", -1, &stmt, nullptr) != SQLITE_OK) {
            return std::nullopt;
        }
        sqlite3_bind_text(stmt, 1, type.c_str(), static_cast<int>(type.size()), SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, name.c_str(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
        std::optional<std::string> result;
        if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_type(stmt, 0) != SQLITE_NULL) {
            const unsigned char* text = sqlite3_column_text(stmt, 0);
            const int count = sqlite3_column_bytes(stmt, 0);
            result = std::string(reinterpret_cast<const char*>(text), static_cast<std::size_t>(count));
        }
        sqlite3_finalize(stmt);
        return result;
    }

private:
    sqlite3* db_ = nullptr;
    int lastRc_ = SQLITE_OK;
    std::string message_;
};

inline bool setReadOnlyAttribute(const std::filesystem::path& path, bool readOnly) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return false;
    DWORD updated = attributes;
    if (readOnly) {
        updated |= FILE_ATTRIBUTE_READONLY;
    } else {
        updated &= ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY);
    }
    return SetFileAttributesW(path.c_str(), updated) != 0;
}

inline std::int64_t touchFolderOrFail(shijing::storage::LibraryStore& store, const std::wstring& path, const std::wstring& identity,
                                      std::int64_t nowMs, const char* file, int line) {
    std::string error;
    const auto record = store.touchFolder(path, identity, nowMs, &error);
    if (!record.has_value()) {
        recordFailure(file, line, "touchFolder failed: " + error);
        return 0;
    }
    if (!error.empty()) {
        recordFailure(file, line, "touchFolder set error on success: " + error);
    }
    return record->id;
}

#define TOUCH(store, path, identity, nowMs) \
    ::shijing::test::touchFolderOrFail((store), (path), (identity), (nowMs), __FILE__, __LINE__)

inline bool sameBrowseState(const shijing::storage::BrowseStateRecord& a,
                              const shijing::storage::BrowseStateRecord& b) {
    return a.mode == b.mode && a.sortBy == b.sortBy && a.descending == b.descending &&
           a.currentFileKey == b.currentFileKey && a.currentRel == b.currentRel &&
           a.hasLastIndex == b.hasLastIndex && (!a.hasLastIndex || a.lastIndex == b.lastIndex) &&
           a.gridAnchorRel == b.gridAnchorRel && a.gridOffsetDip == b.gridOffsetDip && a.changedMs == b.changedMs;
}

inline std::vector<std::int64_t> favoriteIds(const shijing::storage::LibraryStore& store, std::string* error = nullptr) {
    std::vector<std::int64_t> ids;
    for (const auto& record : store.listFavorites(error)) ids.push_back(record.id);
    return ids;
}

inline std::vector<std::int64_t> recentIds(const shijing::storage::LibraryStore& store, int limit = 20, std::string* error = nullptr) {
    std::vector<std::int64_t> ids;
    for (const auto& record : store.listRecent(limit, error)) ids.push_back(record.id);
    return ids;
}

}  // namespace shijing::test
