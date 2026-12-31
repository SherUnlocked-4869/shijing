// 拾景 · LibraryStore 实现（纯 C++20 + SQLite，无 WinUI/COM）
#include "LibraryStore.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <sqlite3.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace shijing::storage {
namespace {

constexpr int kBusyTimeoutMs = 2000;
constexpr const char* kNotOpenError = "LibraryStore is not open";

// ------------------------------------------------------------------ 错误与诊断
void clearError(std::string* error) noexcept {
    if (error != nullptr) error->clear();
}

void setErrorText(std::string* error, std::string text) {
    if (error != nullptr) *error = std::move(text);
}

std::string sqliteErrorText(std::string_view context, sqlite3* db, int code, const char* detail) {
    std::string text(context);
    text += ": ";
    const char* message = (detail != nullptr && *detail != '\0') ? detail : (db != nullptr ? sqlite3_errmsg(db) : nullptr);
    text += (message != nullptr) ? message : "unknown SQLite error";
    text += " [sqlite3 code ";
    text += std::to_string(code);
    if (db != nullptr) {
        const char* name = sqlite3_errstr(code);
        if (name != nullptr) {
            text += ", ";
            text += name;
        }
    }
    text += "]";
    return text;
}

void setSqliteError(std::string* error, std::string_view context, sqlite3* db, int code, const char* detail = nullptr) {
    if (error != nullptr) *error = sqliteErrorText(context, db, code, detail);
}

// ------------------------------------------------------------------ UTF-16 <-> UTF-8（Win32）
bool wideToUtf8(std::wstring_view text, std::string& out) {
    out.clear();
    if (text.empty()) return true;
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return false;
    const int length = static_cast<int>(text.size());
    const int needed = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return false;
    std::string buffer(static_cast<std::size_t>(needed), '\0');
    const int written = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, buffer.data(), needed, nullptr, nullptr);
    if (written != needed) return false;
    out = std::move(buffer);
    return true;
}

std::wstring utf8ToWide(std::string_view text) {
    if (text.empty()) return {};
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return {};
    const int length = static_cast<int>(text.size());
    const int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, nullptr, 0);
    if (needed <= 0) return {};
    std::wstring buffer(static_cast<std::size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, buffer.data(), needed);
    if (written != needed) return {};
    return buffer;
}

// ------------------------------------------------------------------ SQLite 小工具
class Stmt {
public:
    Stmt(sqlite3* db, const char* sql) { rc_ = sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr); }
    ~Stmt() {
        if (stmt_ != nullptr) sqlite3_finalize(stmt_);
    }
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;

    [[nodiscard]] bool ok() const { return rc_ == SQLITE_OK && stmt_ != nullptr; }
    [[nodiscard]] int rc() const { return rc_; }
    sqlite3_stmt* get() const { return stmt_; }

    bool bindInt64(int index, std::int64_t value) { return sqlite3_bind_int64(stmt_, index, value) == SQLITE_OK; }
    bool bindDouble(int index, double value) { return sqlite3_bind_double(stmt_, index, value) == SQLITE_OK; }
    bool bindText(int index, std::string_view text) {
        return sqlite3_bind_text(stmt_, index, text.data(), static_cast<int>(text.size()), SQLITE_TRANSIENT) == SQLITE_OK;
    }
    bool bindNull(int index) { return sqlite3_bind_null(stmt_, index) == SQLITE_OK; }

    [[nodiscard]] int step() { return sqlite3_step(stmt_); }
    [[nodiscard]] bool isNull(int column) const { return sqlite3_column_type(stmt_, column) == SQLITE_NULL; }
    [[nodiscard]] std::int64_t int64(int column) const { return sqlite3_column_int64(stmt_, column); }
    [[nodiscard]] double dbl(int column) const { return sqlite3_column_double(stmt_, column); }
    [[nodiscard]] std::string text(int column) const {
        const unsigned char* bytes = sqlite3_column_text(stmt_, column);
        const int count = sqlite3_column_bytes(stmt_, column);
        if (bytes == nullptr || count <= 0) return {};
        return std::string(reinterpret_cast<const char*>(bytes), static_cast<std::size_t>(count));
    }

private:
    sqlite3_stmt* stmt_ = nullptr;
    int rc_ = SQLITE_OK;
};

bool bindTextOrNull(Stmt& stmt, int index, bool hasText, std::string_view text) {
    return hasText ? stmt.bindText(index, text) : stmt.bindNull(index);
}

bool execSimple(sqlite3* db, const char* sql, std::string* error, std::string_view context) {
    char* message = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &message);
    if (rc != SQLITE_OK) {
        setSqliteError(error, context, db, rc, message);
        sqlite3_free(message);
        return false;
    }
    sqlite3_free(message);
    return true;
}

// 写事务：BEGIN IMMEDIATE ... COMMIT；未提交即析构时自动 ROLLBACK。
class ImmediateTxn {
public:
    ImmediateTxn(sqlite3* db, const char* context, std::string* error) : db_(db), context_(context), error_(error) {}
    ImmediateTxn(const ImmediateTxn&) = delete;
    ImmediateTxn& operator=(const ImmediateTxn&) = delete;
    ~ImmediateTxn() { rollback(); }

    bool begin() {
        char* message = nullptr;
        const int rc = sqlite3_exec(db_, "BEGIN IMMEDIATE", nullptr, nullptr, &message);
        if (rc != SQLITE_OK) {
            setSqliteError(error_, context_, db_, rc, message);
            sqlite3_free(message);
            return false;
        }
        sqlite3_free(message);
        active_ = true;
        return true;
    }

    bool commit() {
        if (!active_) return true;
        char* message = nullptr;
        const int rc = sqlite3_exec(db_, "COMMIT", nullptr, nullptr, &message);
        if (rc != SQLITE_OK) {
            setSqliteError(error_, context_, db_, rc, message);
            sqlite3_free(message);
            rollback();
            return false;
        }
        sqlite3_free(message);
        active_ = false;
        return true;
    }

    void rollback() noexcept {
        if (active_) {
            sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
            active_ = false;
        }
    }

private:
    sqlite3* db_;
    const char* context_;
    std::string* error_;
    bool active_ = false;
};

bool readPragmaInt(sqlite3* db, const char* sql, std::int64_t& value, std::string* error, std::string_view context) {
    Stmt stmt(db, sql);
    if (!stmt.ok()) {
        setSqliteError(error, context, db, stmt.rc());
        return false;
    }
    const int rc = stmt.step();
    if (rc != SQLITE_ROW) {
        setSqliteError(error, context, db, rc == SQLITE_DONE ? SQLITE_ERROR : rc);
        return false;
    }
    value = stmt.int64(0);
    return true;
}

bool readPragmaText(sqlite3* db, const char* sql, std::string& value, std::string* error, std::string_view context) {
    Stmt stmt(db, sql);
    if (!stmt.ok()) {
        setSqliteError(error, context, db, stmt.rc());
        return false;
    }
    const int rc = stmt.step();
    if (rc != SQLITE_ROW) {
        setSqliteError(error, context, db, rc == SQLITE_DONE ? SQLITE_ERROR : rc);
        return false;
    }
    value = stmt.text(0);
    return true;
}

// ------------------------------------------------------------------ JSON 值解析/编码（setting.value_json）
std::string trimCopy(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\n' || text[begin] == '\r')) ++begin;
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\n' || text[end - 1] == '\r')) --end;
    return std::string(text.substr(begin, end - begin));
}

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// 解析 JSON 字符串（支持 \" \\ \/ \b \f \n \r \t \uXXXX 与代理对）。
bool parseJsonString(std::string_view raw, std::string& out) {
    const std::string text = trimCopy(raw);
    if (text.size() < 2 || text.front() != '"' || text.back() != '"') return false;
    std::string result;
    result.reserve(text.size());
    std::size_t i = 1;
    const std::size_t end = text.size() - 1;
    while (i < end) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c != '\\') {
            if (c < 0x20) return false;
            result.push_back(static_cast<char>(c));
            ++i;
            continue;
        }
        ++i;
        if (i >= end) return false;
        const char escape = text[i++];
        switch (escape) {
            case '"': result.push_back('"'); break;
            case '\\': result.push_back('\\'); break;
            case '/': result.push_back('/'); break;
            case 'b': result.push_back('\b'); break;
            case 'f': result.push_back('\f'); break;
            case 'n': result.push_back('\n'); break;
            case 'r': result.push_back('\r'); break;
            case 't': result.push_back('\t'); break;
            case 'u': {
                auto read4 = [&](std::uint32_t& value) -> bool {
                    if (i + 4 > end) return false;
                    value = 0;
                    for (int k = 0; k < 4; ++k) {
                        const int digit = hexValue(text[i + k]);
                        if (digit < 0) return false;
                        value = (value << 4) | static_cast<std::uint32_t>(digit);
                    }
                    i += 4;
                    return true;
                };
                std::uint32_t cp = 0;
                if (!read4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    if (i + 2 <= end && text[i] == '\\' && text[i + 1] == 'u') {
                        i += 2;
                        std::uint32_t low = 0;
                        if (!read4(low)) return false;
                        if (low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                        } else {
                            appendUtf8(result, 0xFFFD);
                            cp = (low >= 0xD800 && low <= 0xDFFF) ? 0xFFFD : low;
                        }
                    } else {
                        cp = 0xFFFD;
                    }
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    cp = 0xFFFD;
                }
                appendUtf8(result, cp);
                break;
            }
            default: return false;
        }
    }
    out = std::move(result);
    return true;
}

bool parseJsonIntRaw(std::string_view raw, std::int64_t& out) {
    std::string text = trimCopy(raw);
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
        std::string decoded;
        if (!parseJsonString(text, decoded)) return false;
        text = std::move(decoded);
    }
    if (text.empty()) return false;
    std::int64_t value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc() || result.ptr != text.data() + text.size()) return false;
    out = value;
    return true;
}

bool parseJsonBool(std::string_view raw, bool& out) {
    std::string text = trimCopy(raw);
    std::string lower = text;
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (lower == "true") {
        out = true;
        return true;
    }
    if (lower == "false") {
        out = false;
        return true;
    }
    std::int64_t number = 0;
    if (parseJsonIntRaw(text, number)) {
        out = number != 0;
        return true;
    }
    return false;
}

bool parseJsonDouble(std::string_view raw, double& out) {
    std::string text = trimCopy(raw);
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
        std::string decoded;
        if (!parseJsonString(text, decoded)) return false;
        text = std::move(decoded);
    }
    if (text.empty()) return false;
    double value = 0.0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc() || result.ptr != text.data() + text.size() || !std::isfinite(value)) return false;
    out = value;
    return true;
}

std::string encodeJsonString(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char raw : text) {
        const unsigned char c = static_cast<unsigned char>(raw);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(c));
                    out += buffer;
                } else {
                    out.push_back(raw);
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

bool formatJsonDouble(double value, std::string& out) {
    if (!std::isfinite(value)) return false;
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (result.ec != std::errc()) return false;
    out.assign(buffer, result.ptr);
    return true;
}

bool isAllowedTheme(std::string_view theme) {
    return theme == kThemeSystem || theme == kThemeLight || theme == kThemeDark;
}

bool isAllowedBackground(std::string_view background) {
    return background == kBackgroundCheckerboard || background == kBackgroundWhite || background == kBackgroundBlack;
}

// ------------------------------------------------------------------ 迁移 001（交接书 9.1，表/索引逐字保留）
constexpr char kSchema001Sql[] = R"SQL(CREATE TABLE folder (
    id                INTEGER PRIMARY KEY,
    path_key          TEXT NOT NULL UNIQUE,
    display_path      TEXT NOT NULL,
    volume_file_key   TEXT,
    last_visit_ms     INTEGER,
    last_known_count  INTEGER CHECK(last_known_count >= 0)
);
CREATE INDEX folder_recent ON folder(last_visit_ms DESC);
CREATE UNIQUE INDEX folder_identity ON folder(volume_file_key)
    WHERE volume_file_key IS NOT NULL;

CREATE TABLE favorite (
    folder_id         INTEGER PRIMARY KEY REFERENCES folder(id) ON DELETE CASCADE,
    alias             TEXT,
    pinned            INTEGER NOT NULL DEFAULT 0 CHECK(pinned IN (0, 1)),
    sort_rank         INTEGER NOT NULL DEFAULT 0,
    added_ms          INTEGER NOT NULL
);
CREATE INDEX favorite_order ON favorite(pinned DESC, sort_rank, folder_id);

CREATE TABLE browse_state (
    folder_id         INTEGER PRIMARY KEY REFERENCES folder(id) ON DELETE CASCADE,
    mode              TEXT NOT NULL CHECK(mode IN ('single', 'grid')),
    sort_by           TEXT NOT NULL CHECK(sort_by IN ('name', 'modified', 'size')),
    descending        INTEGER NOT NULL DEFAULT 0 CHECK(descending IN (0, 1)),
    current_file_key  TEXT,
    current_rel       TEXT,
    last_index        INTEGER CHECK(last_index >= 0),
    grid_anchor_rel   TEXT,
    grid_offset_dip   REAL NOT NULL DEFAULT 0,
    changed_ms        INTEGER NOT NULL
);

CREATE TABLE setting (
    key               TEXT PRIMARY KEY NOT NULL,
    value_json        TEXT NOT NULL
);
)SQL";

// ------------------------------------------------------------------ 设置读写（调用方持有锁/事务）
bool readRawSetting(sqlite3* db, std::string_view key, std::optional<std::string>& out, std::string* error) {
    out.reset();
    Stmt stmt(db, "SELECT value_json FROM setting WHERE key = ?1");
    if (!stmt.ok()) {
        setSqliteError(error, "read setting", db, stmt.rc());
        return false;
    }
    if (!stmt.bindText(1, key)) {
        setSqliteError(error, "read setting: bind", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = stmt.step();
    if (rc == SQLITE_ROW) {
        out = stmt.text(0);
        return true;
    }
    if (rc == SQLITE_DONE) return true;
    setSqliteError(error, "read setting", db, rc);
    return false;
}

bool writeRawSetting(sqlite3* db, std::string_view key, std::string_view valueJson, std::string* error) {
    Stmt stmt(db, "INSERT INTO setting (key, value_json) VALUES (?1, ?2) "
                  "ON CONFLICT(key) DO UPDATE SET value_json = excluded.value_json");
    if (!stmt.ok()) {
        setSqliteError(error, "write setting", db, stmt.rc());
        return false;
    }
    if (!stmt.bindText(1, key) || !stmt.bindText(2, valueJson)) {
        setSqliteError(error, "write setting: bind", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = stmt.step();
    if (rc != SQLITE_DONE) {
        setSqliteError(error, "write setting", db, rc);
        return false;
    }
    return true;
}

bool readBoolSetting(sqlite3* db, std::string_view key, bool fallback, bool& out, std::string* error) {
    out = fallback;
    std::optional<std::string> raw;
    if (!readRawSetting(db, key, raw, error)) return false;
    if (raw) {
        bool parsed = false;
        if (parseJsonBool(*raw, parsed)) out = parsed;
    }
    return true;
}

bool readIntSetting(sqlite3* db, std::string_view key, std::int64_t fallback, std::int64_t& out, std::string* error) {
    out = fallback;
    std::optional<std::string> raw;
    if (!readRawSetting(db, key, raw, error)) return false;
    if (raw) {
        std::int64_t parsed = 0;
        if (parseJsonIntRaw(*raw, parsed)) out = parsed;
    }
    return true;
}

// ------------------------------------------------------------------ folder 查询辅助
constexpr const char* kSelectFolderBase = R"SQL(SELECT f.id, f.display_path, f.path_key, f.volume_file_key, f.last_visit_ms, f.last_known_count,
       (fav.folder_id IS NOT NULL), COALESCE(fav.alias, ''), COALESCE(fav.pinned, 0), COALESCE(fav.sort_rank, 0), COALESCE(fav.added_ms, 0)
  FROM folder f LEFT JOIN favorite fav ON fav.folder_id = f.id)SQL";

FolderRecord readFolderRow(const Stmt& stmt) {
    FolderRecord record;
    record.id = stmt.int64(0);
    record.path = utf8ToWide(stmt.text(1));
    record.pathKey = utf8ToWide(stmt.text(2));
    if (!stmt.isNull(3)) record.volumeFileKey = utf8ToWide(stmt.text(3));
    if (!stmt.isNull(4)) {
        record.hasLastVisit = true;
        record.lastVisitMs = stmt.int64(4);
    }
    if (!stmt.isNull(5)) {
        record.hasLastKnownCount = true;
        record.lastKnownCount = stmt.int64(5);
    }
    record.favorite = stmt.int64(6) != 0;
    if (!stmt.isNull(7)) record.alias = utf8ToWide(stmt.text(7));
    record.pinned = stmt.int64(8) != 0;
    record.sortRank = stmt.int64(9);
    record.addedMs = stmt.int64(10);
    return record;
}

template <typename BindFn>
std::optional<FolderRecord> selectOneFolder(sqlite3* db, const char* sql, BindFn&& bind, std::string* error) {
    Stmt stmt(db, sql);
    if (!stmt.ok()) {
        setSqliteError(error, "query folder", db, stmt.rc());
        return std::nullopt;
    }
    if (!bind(stmt)) {
        setSqliteError(error, "query folder: bind", db, sqlite3_errcode(db));
        return std::nullopt;
    }
    const int rc = stmt.step();
    if (rc == SQLITE_ROW) return readFolderRow(stmt);
    if (rc == SQLITE_DONE) return std::nullopt;
    setSqliteError(error, "query folder", db, rc);
    return std::nullopt;
}

std::optional<FolderRecord> selectFolderById(sqlite3* db, std::int64_t id, std::string* error) {
    static const std::string sql = std::string(kSelectFolderBase) + " WHERE f.id = ?1";
    return selectOneFolder(db, sql.c_str(), [id](Stmt& stmt) { return stmt.bindInt64(1, id); }, error);
}

std::optional<FolderRecord> selectFolderByPathKey(sqlite3* db, std::string_view pathKeyUtf8, std::string* error) {
    static const std::string sql = std::string(kSelectFolderBase) + " WHERE f.path_key = ?1";
    return selectOneFolder(db, sql.c_str(), [pathKeyUtf8](Stmt& stmt) { return stmt.bindText(1, pathKeyUtf8); }, error);
}

std::optional<FolderRecord> selectFolderByVolumeKey(sqlite3* db, std::string_view volumeKeyUtf8, std::string* error) {
    static const std::string sql = std::string(kSelectFolderBase) + " WHERE f.volume_file_key = ?1";
    return selectOneFolder(db, sql.c_str(), [volumeKeyUtf8](Stmt& stmt) { return stmt.bindText(1, volumeKeyUtf8); }, error);
}

bool folderExists(sqlite3* db, std::int64_t id, bool& exists, std::string* error) {
    exists = false;
    Stmt stmt(db, "SELECT 1 FROM folder WHERE id = ?1");
    if (!stmt.ok()) {
        setSqliteError(error, "lookup folder", db, stmt.rc());
        return false;
    }
    if (!stmt.bindInt64(1, id)) {
        setSqliteError(error, "lookup folder: bind", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = stmt.step();
    if (rc == SQLITE_ROW) {
        exists = true;
        return true;
    }
    if (rc == SQLITE_DONE) return true;
    setSqliteError(error, "lookup folder", db, rc);
    return false;
}

bool favoriteExists(sqlite3* db, std::int64_t folderId, bool& exists, std::string* error) {
    exists = false;
    Stmt stmt(db, "SELECT 1 FROM favorite WHERE folder_id = ?1");
    if (!stmt.ok()) {
        setSqliteError(error, "lookup favorite", db, stmt.rc());
        return false;
    }
    if (!stmt.bindInt64(1, folderId)) {
        setSqliteError(error, "lookup favorite: bind", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = stmt.step();
    if (rc == SQLITE_ROW) {
        exists = true;
        return true;
    }
    if (rc == SQLITE_DONE) return true;
    setSqliteError(error, "lookup favorite", db, rc);
    return false;
}

bool findIdByPathKey(sqlite3* db, std::string_view pathKeyUtf8, std::int64_t& id, bool& found, std::string* error) {
    found = false;
    Stmt stmt(db, "SELECT id FROM folder WHERE path_key = ?1");
    if (!stmt.ok()) {
        setSqliteError(error, "touchFolder: lookup path_key", db, stmt.rc());
        return false;
    }
    if (!stmt.bindText(1, pathKeyUtf8)) {
        setSqliteError(error, "touchFolder: lookup path_key", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = stmt.step();
    if (rc == SQLITE_ROW) {
        id = stmt.int64(0);
        found = true;
        return true;
    }
    if (rc == SQLITE_DONE) return true;
    setSqliteError(error, "touchFolder: lookup path_key", db, rc);
    return false;
}

bool findIdByVolumeKey(sqlite3* db, std::string_view volumeKeyUtf8, std::int64_t& id, bool& found, std::string* error) {
    found = false;
    Stmt stmt(db, "SELECT id FROM folder WHERE volume_file_key = ?1");
    if (!stmt.ok()) {
        setSqliteError(error, "touchFolder: lookup volume_file_key", db, stmt.rc());
        return false;
    }
    if (!stmt.bindText(1, volumeKeyUtf8)) {
        setSqliteError(error, "touchFolder: lookup volume_file_key", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = stmt.step();
    if (rc == SQLITE_ROW) {
        id = stmt.int64(0);
        found = true;
        return true;
    }
    if (rc == SQLITE_DONE) return true;
    setSqliteError(error, "touchFolder: lookup volume_file_key", db, rc);
    return false;
}

// ------------------------------------------------------------------ touchFolder
std::optional<FolderRecord> touchFolderImpl(sqlite3* db, const std::wstring& path, const std::wstring& identityKey,
                                            std::int64_t nowMs, bool gated, std::int64_t operationHistoryEpoch,
                                            bool callerHistoryEnabled, bool* recordedOut, std::string* error) {
    if (recordedOut != nullptr) *recordedOut = false;

    if (path.empty()) {
        setErrorText(error, "touchFolder: path is empty");
        return std::nullopt;
    }
    const std::wstring keyWide = LibraryStore::normalizePathKey(path);
    if (keyWide.empty()) {
        setErrorText(error, "touchFolder: path normalizes to an empty key");
        return std::nullopt;
    }
    std::string keyUtf8;
    std::string displayUtf8;
    std::string volumeUtf8;
    if (!wideToUtf8(keyWide, keyUtf8) || !wideToUtf8(path, displayUtf8) || !wideToUtf8(identityKey, volumeUtf8)) {
        setErrorText(error, "touchFolder: path or identity is not valid Unicode");
        return std::nullopt;
    }
    const bool hasVolume = !volumeUtf8.empty();

    ImmediateTxn txn(db, "touchFolder: begin", error);
    if (!txn.begin()) return std::nullopt;

    bool recordVisit = true;
    if (gated) {
        bool dbEnabled = true;
        std::int64_t dbEpoch = 0;
        if (!readBoolSetting(db, kSettingHistoryEnabled, true, dbEnabled, error)) return std::nullopt;
        if (!readIntSetting(db, kSettingHistoryEpoch, 0, dbEpoch, error)) return std::nullopt;
        recordVisit = callerHistoryEnabled && dbEnabled && operationHistoryEpoch == dbEpoch;
    }

    std::int64_t pathId = 0;
    std::int64_t volumeId = 0;
    bool pathFound = false;
    bool volumeFound = false;
    if (!findIdByPathKey(db, keyUtf8, pathId, pathFound, error)) return std::nullopt;
    if (hasVolume && !findIdByVolumeKey(db, volumeUtf8, volumeId, volumeFound, error)) return std::nullopt;

    if (pathFound && volumeFound && pathId != volumeId) {
        setErrorText(error, "touchFolder: conflict: path_key belongs to folder " + std::to_string(pathId) +
                                " while volume_file_key belongs to folder " + std::to_string(volumeId) +
                                "; refusing to merge (use relinkFolder or resolve explicitly)");
        return std::nullopt;
    }

    const bool exists = pathFound || volumeFound;
    std::int64_t targetId = 0;
    if (exists) {
        targetId = volumeFound ? volumeId : pathId;
        // identityKey 为空（本次未取得卷身份）时保留已有卷键：COALESCE(NULL, 原值) = 原值。
        // 显式清除卷键使用 relinkFolder(folderId, path, L"")。
        const char* const updateSql =
            recordVisit
                ? "UPDATE folder SET path_key = ?1, display_path = ?2, volume_file_key = COALESCE(?3, volume_file_key), last_visit_ms = ?4 WHERE id = ?5"
                : "UPDATE folder SET path_key = ?1, display_path = ?2, volume_file_key = COALESCE(?3, volume_file_key) WHERE id = ?4";
        Stmt stmt(db, updateSql);
        if (!stmt.ok()) {
            setSqliteError(error, "touchFolder: update", db, stmt.rc());
            return std::nullopt;
        }
        bool bound = stmt.bindText(1, keyUtf8) && stmt.bindText(2, displayUtf8) &&
                     bindTextOrNull(stmt, 3, hasVolume, volumeUtf8);
        if (recordVisit) bound = bound && stmt.bindInt64(4, nowMs) && stmt.bindInt64(5, targetId);
        else bound = bound && stmt.bindInt64(4, targetId);
        if (!bound) {
            setSqliteError(error, "touchFolder: bind update", db, sqlite3_errcode(db));
            return std::nullopt;
        }
        const int rc = stmt.step();
        if (rc != SQLITE_DONE) {
            setSqliteError(error, "touchFolder: update", db, rc);
            return std::nullopt;
        }
    } else {
        if (!recordVisit) {
            // 历史门控未通过：不创建新的历史目录记录（正常跳过，error 保持为空）。
            if (!txn.commit()) return std::nullopt;
            return std::nullopt;
        }
        Stmt stmt(db, "INSERT INTO folder (path_key, display_path, volume_file_key, last_visit_ms) VALUES (?1, ?2, ?3, ?4)");
        if (!stmt.ok()) {
            setSqliteError(error, "touchFolder: insert", db, stmt.rc());
            return std::nullopt;
        }
        if (!stmt.bindText(1, keyUtf8) || !stmt.bindText(2, displayUtf8) ||
            !bindTextOrNull(stmt, 3, hasVolume, volumeUtf8) || !stmt.bindInt64(4, nowMs)) {
            setSqliteError(error, "touchFolder: bind insert", db, sqlite3_errcode(db));
            return std::nullopt;
        }
        const int rc = stmt.step();
        if (rc != SQLITE_DONE) {
            setSqliteError(error, "touchFolder: insert", db, rc);
            return std::nullopt;
        }
        targetId = sqlite3_last_insert_rowid(db);
    }

    std::optional<FolderRecord> record = selectFolderById(db, targetId, error);
    if (!record) {
        if (error == nullptr || error->empty()) setErrorText(error, "touchFolder: folder row could not be read back");
        return std::nullopt;
    }
    if (!txn.commit()) return std::nullopt;
    if (recordedOut != nullptr) *recordedOut = recordVisit;
    return record;
}

std::vector<FolderRecord> listFavoritesImpl(sqlite3* db, std::string* error) {
    std::vector<FolderRecord> records;
    static const std::string sql = std::string(kSelectFolderBase) +
                                   " WHERE fav.folder_id IS NOT NULL ORDER BY fav.pinned DESC, fav.sort_rank ASC, fav.folder_id ASC";
    Stmt stmt(db, sql.c_str());
    if (!stmt.ok()) {
        setSqliteError(error, "list favorites", db, stmt.rc());
        return records;
    }
    for (;;) {
        const int rc = stmt.step();
        if (rc == SQLITE_ROW) {
            records.push_back(readFolderRow(stmt));
            continue;
        }
        if (rc == SQLITE_DONE) break;
        setSqliteError(error, "list favorites", db, rc);
        records.clear();
        break;
    }
    return records;
}

std::vector<FolderRecord> listRecentImpl(sqlite3* db, int limit, std::string* error) {
    std::vector<FolderRecord> records;
    if (limit <= 0) return records;
    static const std::string sql = std::string(kSelectFolderBase) +
                                   " WHERE f.last_visit_ms IS NOT NULL AND fav.folder_id IS NULL"
                                   " ORDER BY f.last_visit_ms DESC, f.id DESC LIMIT ?1";
    Stmt stmt(db, sql.c_str());
    if (!stmt.ok()) {
        setSqliteError(error, "list recent", db, stmt.rc());
        return records;
    }
    if (!stmt.bindInt64(1, limit)) {
        setSqliteError(error, "list recent: bind", db, sqlite3_errcode(db));
        return records;
    }
    for (;;) {
        const int rc = stmt.step();
        if (rc == SQLITE_ROW) {
            records.push_back(readFolderRow(stmt));
            continue;
        }
        if (rc == SQLITE_DONE) break;
        setSqliteError(error, "list recent", db, rc);
        records.clear();
        break;
    }
    return records;
}

// ------------------------------------------------------------------ favorite
bool addFavoriteImpl(sqlite3* db, std::int64_t folderId, std::int64_t nowMs, std::string* error) {
    ImmediateTxn txn(db, "addFavorite: begin", error);
    if (!txn.begin()) return false;
    bool folderFound = false;
    if (!folderExists(db, folderId, folderFound, error)) return false;
    if (!folderFound) {
        setErrorText(error, "addFavorite: folder " + std::to_string(folderId) + " does not exist");
        return false;
    }
    bool already = false;
    if (!favoriteExists(db, folderId, already, error)) return false;
    if (already) return txn.commit();  // 幂等：不改动别名/置顶/排序/added_ms

    Stmt ins(db, "INSERT INTO favorite (folder_id, alias, pinned, sort_rank, added_ms) "
                 "VALUES (?1, NULL, 0, COALESCE((SELECT MAX(sort_rank) + 1 FROM favorite), 0), ?2)");
    if (!ins.ok()) {
        setSqliteError(error, "addFavorite: insert", db, ins.rc());
        return false;
    }
    if (!ins.bindInt64(1, folderId) || !ins.bindInt64(2, nowMs)) {
        setSqliteError(error, "addFavorite: bind insert", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = ins.step();
    if (rc != SQLITE_DONE) {
        setSqliteError(error, "addFavorite: insert", db, rc);
        return false;
    }
    return txn.commit();
}

bool removeFavoriteImpl(sqlite3* db, std::int64_t folderId, std::string* error) {
    Stmt del(db, "DELETE FROM favorite WHERE folder_id = ?1");
    if (!del.ok()) {
        setSqliteError(error, "removeFavorite: delete", db, del.rc());
        return false;
    }
    if (!del.bindInt64(1, folderId)) {
        setSqliteError(error, "removeFavorite: bind", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = del.step();
    if (rc != SQLITE_DONE) {
        setSqliteError(error, "removeFavorite: delete", db, rc);
        return false;
    }
    return true;
}

bool setFavoriteAliasImpl(sqlite3* db, std::int64_t folderId, const std::wstring& alias, std::string* error) {
    std::string aliasUtf8;
    if (!wideToUtf8(alias, aliasUtf8)) {
        setErrorText(error, "setFavoriteAlias: alias is not valid Unicode");
        return false;
    }
    ImmediateTxn txn(db, "setFavoriteAlias: begin", error);
    if (!txn.begin()) return false;
    bool exists = false;
    if (!favoriteExists(db, folderId, exists, error)) return false;
    if (!exists) {
        setErrorText(error, "setFavoriteAlias: folder " + std::to_string(folderId) + " is not a favorite");
        return false;
    }
    Stmt upd(db, "UPDATE favorite SET alias = ?1 WHERE folder_id = ?2");
    if (!upd.ok()) {
        setSqliteError(error, "setFavoriteAlias: update", db, upd.rc());
        return false;
    }
    if (!bindTextOrNull(upd, 1, !aliasUtf8.empty(), aliasUtf8) || !upd.bindInt64(2, folderId)) {
        setSqliteError(error, "setFavoriteAlias: bind", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = upd.step();
    if (rc != SQLITE_DONE) {
        setSqliteError(error, "setFavoriteAlias: update", db, rc);
        return false;
    }
    return txn.commit();
}

bool setFavoritePinnedImpl(sqlite3* db, std::int64_t folderId, bool pinned, std::string* error) {
    ImmediateTxn txn(db, "setFavoritePinned: begin", error);
    if (!txn.begin()) return false;
    bool exists = false;
    if (!favoriteExists(db, folderId, exists, error)) return false;
    if (!exists) {
        setErrorText(error, "setFavoritePinned: folder " + std::to_string(folderId) + " is not a favorite");
        return false;
    }
    Stmt upd(db, "UPDATE favorite SET pinned = ?1 WHERE folder_id = ?2");
    if (!upd.ok()) {
        setSqliteError(error, "setFavoritePinned: update", db, upd.rc());
        return false;
    }
    if (!upd.bindInt64(1, pinned ? 1 : 0) || !upd.bindInt64(2, folderId)) {
        setSqliteError(error, "setFavoritePinned: bind", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = upd.step();
    if (rc != SQLITE_DONE) {
        setSqliteError(error, "setFavoritePinned: update", db, rc);
        return false;
    }
    return txn.commit();
}

bool reorderFavoritesImpl(sqlite3* db, const std::vector<std::int64_t>& folderIdsInOrder, std::string* error) {
    if (folderIdsInOrder.empty()) return true;
    ImmediateTxn txn(db, "reorderFavorites: begin", error);
    if (!txn.begin()) return false;

    std::vector<std::int64_t> currentOrder;
    {
        Stmt stmt(db, "SELECT folder_id FROM favorite ORDER BY sort_rank ASC, folder_id ASC");
        if (!stmt.ok()) {
            setSqliteError(error, "reorderFavorites: read favorites", db, stmt.rc());
            return false;
        }
        for (;;) {
            const int rc = stmt.step();
            if (rc == SQLITE_ROW) {
                currentOrder.push_back(stmt.int64(0));
                continue;
            }
            if (rc == SQLITE_DONE) break;
            setSqliteError(error, "reorderFavorites: read favorites", db, rc);
            return false;
        }
    }
    const std::unordered_set<std::int64_t> currentSet(currentOrder.begin(), currentOrder.end());

    std::vector<std::int64_t> newOrder;
    newOrder.reserve(currentOrder.size());
    std::unordered_set<std::int64_t> listed;
    listed.reserve(folderIdsInOrder.size());
    for (const std::int64_t id : folderIdsInOrder) {
        if (currentSet.find(id) == currentSet.end()) {
            setErrorText(error, "reorderFavorites: folder " + std::to_string(id) + " is not a favorite");
            return false;
        }
        if (!listed.insert(id).second) {
            setErrorText(error, "reorderFavorites: duplicate folder id " + std::to_string(id));
            return false;
        }
        newOrder.push_back(id);
    }
    for (const std::int64_t id : currentOrder) {
        if (listed.find(id) == listed.end()) newOrder.push_back(id);
    }

    {
        Stmt upd(db, "UPDATE favorite SET sort_rank = ?1 WHERE folder_id = ?2");
        if (!upd.ok()) {
            setSqliteError(error, "reorderFavorites: update", db, upd.rc());
            return false;
        }
        for (std::size_t i = 0; i < newOrder.size(); ++i) {
            if (!upd.bindInt64(1, static_cast<std::int64_t>(i)) || !upd.bindInt64(2, newOrder[i])) {
                setSqliteError(error, "reorderFavorites: bind", db, sqlite3_errcode(db));
                return false;
            }
            const int rc = upd.step();
            if (rc != SQLITE_DONE) {
                setSqliteError(error, "reorderFavorites: update", db, rc);
                return false;
            }
            sqlite3_reset(upd.get());
            sqlite3_clear_bindings(upd.get());
        }
    }
    return txn.commit();
}

bool setFolderCountImpl(sqlite3* db, std::int64_t folderId, std::int64_t count, std::string* error) {
    if (count < 0) {
        setErrorText(error, "setFolderCount: count must be >= 0");
        return false;
    }
    ImmediateTxn txn(db, "setFolderCount: begin", error);
    if (!txn.begin()) return false;
    bool exists = false;
    if (!folderExists(db, folderId, exists, error)) return false;
    if (!exists) {
        setErrorText(error, "setFolderCount: folder " + std::to_string(folderId) + " does not exist");
        return false;
    }
    Stmt upd(db, "UPDATE folder SET last_known_count = ?1 WHERE id = ?2");
    if (!upd.ok()) {
        setSqliteError(error, "setFolderCount: update", db, upd.rc());
        return false;
    }
    if (!upd.bindInt64(1, count) || !upd.bindInt64(2, folderId)) {
        setSqliteError(error, "setFolderCount: bind", db, sqlite3_errcode(db));
        return false;
    }
    const int rc = upd.step();
    if (rc != SQLITE_DONE) {
        setSqliteError(error, "setFolderCount: update", db, rc);
        return false;
    }
    return txn.commit();
}

// ------------------------------------------------------------------ browse_state
std::optional<BrowseStateRecord> getBrowseStateImpl(sqlite3* db, std::int64_t folderId, std::string* error) {
    Stmt stmt(db, "SELECT mode, sort_by, descending, current_file_key, current_rel, last_index, grid_anchor_rel, "
                  "grid_offset_dip, changed_ms FROM browse_state WHERE folder_id = ?1");
    if (!stmt.ok()) {
        setSqliteError(error, "getBrowseState: query", db, stmt.rc());
        return std::nullopt;
    }
    if (!stmt.bindInt64(1, folderId)) {
        setSqliteError(error, "getBrowseState: bind", db, sqlite3_errcode(db));
        return std::nullopt;
    }
    const int rc = stmt.step();
    if (rc == SQLITE_DONE) return std::nullopt;
    if (rc != SQLITE_ROW) {
        setSqliteError(error, "getBrowseState: query", db, rc);
        return std::nullopt;
    }
    BrowseStateRecord state;
    state.mode = utf8ToWide(stmt.text(0));
    state.sortBy = utf8ToWide(stmt.text(1));
    state.descending = stmt.int64(2) != 0;
    if (!stmt.isNull(3)) state.currentFileKey = utf8ToWide(stmt.text(3));
    if (!stmt.isNull(4)) state.currentRel = utf8ToWide(stmt.text(4));
    if (!stmt.isNull(5)) {
        state.hasLastIndex = true;
        state.lastIndex = stmt.int64(5);
    }
    if (!stmt.isNull(6)) state.gridAnchorRel = utf8ToWide(stmt.text(6));
    state.gridOffsetDip = stmt.dbl(7);
    state.changedMs = stmt.int64(8);
    return state;
}

bool putBrowseStateImpl(sqlite3* db, std::int64_t folderId, const BrowseStateRecord& state, bool* writtenOut, std::string* error) {
    if (writtenOut != nullptr) *writtenOut = false;

    if (state.mode != L"single" && state.mode != L"grid") {
        setErrorText(error, "putBrowseState: mode must be 'single' or 'grid'");
        return false;
    }
    if (state.sortBy != L"name" && state.sortBy != L"modified" && state.sortBy != L"size") {
        setErrorText(error, "putBrowseState: sort_by must be 'name', 'modified' or 'size'");
        return false;
    }
    if (state.hasLastIndex && state.lastIndex < 0) {
        setErrorText(error, "putBrowseState: last_index must be >= 0 when present");
        return false;
    }
    if (!std::isfinite(state.gridOffsetDip)) {
        setErrorText(error, "putBrowseState: grid_offset_dip must be finite");
        return false;
    }
    std::string modeUtf8;
    std::string sortUtf8;
    std::string fileKeyUtf8;
    std::string relUtf8;
    std::string anchorUtf8;
    if (!wideToUtf8(state.mode, modeUtf8) || !wideToUtf8(state.sortBy, sortUtf8) ||
        !wideToUtf8(state.currentFileKey, fileKeyUtf8) || !wideToUtf8(state.currentRel, relUtf8) ||
        !wideToUtf8(state.gridAnchorRel, anchorUtf8)) {
        setErrorText(error, "putBrowseState: a text field is not valid Unicode");
        return false;
    }

    ImmediateTxn txn(db, "putBrowseState: begin", error);
    if (!txn.begin()) return false;
    bool exists = false;
    if (!folderExists(db, folderId, exists, error)) return false;
    if (!exists) {
        setErrorText(error, "putBrowseState: folder " + std::to_string(folderId) + " does not exist");
        return false;
    }

    bool written = false;
    {
        // 与交接书 9.2 一致：相同毫秒允许覆盖（>=），严格更旧的时间戳被忽略。
        Stmt stmt(db, R"SQL(INSERT INTO browse_state (
    folder_id, mode, sort_by, descending, current_file_key, current_rel,
    last_index, grid_anchor_rel, grid_offset_dip, changed_ms
) VALUES (
    ?1, ?2, ?3, ?4, ?5, ?6,
    ?7, ?8, ?9, ?10
)
ON CONFLICT(folder_id) DO UPDATE SET
    mode = excluded.mode,
    sort_by = excluded.sort_by,
    descending = excluded.descending,
    current_file_key = excluded.current_file_key,
    current_rel = excluded.current_rel,
    last_index = excluded.last_index,
    grid_anchor_rel = excluded.grid_anchor_rel,
    grid_offset_dip = excluded.grid_offset_dip,
    changed_ms = excluded.changed_ms
WHERE excluded.changed_ms >= browse_state.changed_ms)SQL");
        if (!stmt.ok()) {
            setSqliteError(error, "putBrowseState: prepare upsert", db, stmt.rc());
            return false;
        }
        const bool bound =
            stmt.bindInt64(1, folderId) && stmt.bindText(2, modeUtf8) && stmt.bindText(3, sortUtf8) &&
            stmt.bindInt64(4, state.descending ? 1 : 0) &&
            bindTextOrNull(stmt, 5, !fileKeyUtf8.empty(), fileKeyUtf8) &&
            bindTextOrNull(stmt, 6, !relUtf8.empty(), relUtf8) &&
            (state.hasLastIndex ? stmt.bindInt64(7, state.lastIndex) : stmt.bindNull(7)) &&
            bindTextOrNull(stmt, 8, !anchorUtf8.empty(), anchorUtf8) &&
            stmt.bindDouble(9, state.gridOffsetDip) && stmt.bindInt64(10, state.changedMs);
        if (!bound) {
            setSqliteError(error, "putBrowseState: bind upsert", db, sqlite3_errcode(db));
            return false;
        }
        const int rc = stmt.step();
        if (rc != SQLITE_DONE) {
            setSqliteError(error, "putBrowseState: upsert", db, rc);
            return false;
        }
        written = sqlite3_changes(db) > 0;
    }
    if (!txn.commit()) return false;
    if (writtenOut != nullptr) *writtenOut = written;
    return true;
}

// ------------------------------------------------------------------ 设置
SettingsSnapshot loadSettingsImpl(sqlite3* db, std::string* error) {
    SettingsSnapshot snapshot;
    std::map<std::string, std::string> raw;
    {
        Stmt stmt(db, "SELECT key, value_json FROM setting");
        if (!stmt.ok()) {
            setSqliteError(error, "loadSettings: read settings", db, stmt.rc());
            return snapshot;
        }
        for (;;) {
            const int rc = stmt.step();
            if (rc == SQLITE_ROW) {
                raw[stmt.text(0)] = stmt.text(1);
                continue;
            }
            if (rc == SQLITE_DONE) break;
            setSqliteError(error, "loadSettings: read settings", db, rc);
            return snapshot;
        }
    }
    const auto find = [&raw](std::string_view key) -> const std::string* {
        const auto it = raw.find(std::string(key));
        return it == raw.end() ? nullptr : &it->second;
    };
    if (const std::string* value = find(kSettingTheme)) {
        std::string parsed;
        if (parseJsonString(*value, parsed) && isAllowedTheme(parsed)) snapshot.theme = parsed;
    }
    if (const std::string* value = find(kSettingHistoryEnabled)) {
        bool parsed = false;
        if (parseJsonBool(*value, parsed)) snapshot.historyEnabled = parsed;
    }
    if (const std::string* value = find(kSettingHistoryEpoch)) {
        std::int64_t parsed = 0;
        if (parseJsonIntRaw(*value, parsed)) snapshot.historyEpoch = parsed;
    }
    if (const std::string* value = find(kSettingLastBrowserFolderId)) {
        std::int64_t parsed = 0;
        if (parseJsonIntRaw(*value, parsed)) snapshot.lastBrowserFolderId = parsed;
    }
    if (const std::string* value = find(kSettingSidebarWidthDip)) {
        double parsed = 0.0;
        if (parseJsonDouble(*value, parsed) && parsed >= 0.0) snapshot.sidebarWidthDip = parsed;
    }
    if (const std::string* value = find(kSettingBackground)) {
        std::string parsed;
        if (parseJsonString(*value, parsed) && isAllowedBackground(parsed)) snapshot.background = parsed;
    }
    if (const std::string* value = find(kSettingLockViewport)) {
        bool parsed = false;
        if (parseJsonBool(*value, parsed)) snapshot.lockViewport = parsed;
    }
    if (const std::string* value = find(kSettingDiskCacheEnabled)) {
        bool parsed = false;
        if (parseJsonBool(*value, parsed)) snapshot.diskCacheEnabled = parsed;
    }
    return snapshot;
}

// ------------------------------------------------------------------ 历史
// 必须在调用方的写事务内执行：纪元 +1、清空所有 last_visit_ms、删除全部未收藏目录、清除启动指针。
bool clearHistoryBody(sqlite3* db, std::int64_t* newEpoch, std::string* error) {
    std::optional<std::string> raw;
    if (!readRawSetting(db, kSettingHistoryEpoch, raw, error)) return false;
    std::int64_t epoch = 0;
    if (raw) {
        std::int64_t parsed = 0;
        if (parseJsonIntRaw(*raw, parsed)) epoch = parsed;
    }
    if (epoch == std::numeric_limits<std::int64_t>::max()) epoch = 0;  // 溢出保护：回绕为 1
    const std::int64_t next = epoch + 1;
    if (!writeRawSetting(db, kSettingHistoryEpoch, std::to_string(next), error)) return false;
    if (!execSimple(db, "UPDATE folder SET last_visit_ms = NULL", error, "clearHistory: clear last_visit_ms")) return false;
    if (!execSimple(db, "DELETE FROM folder WHERE id NOT IN (SELECT folder_id FROM favorite)", error,
                    "clearHistory: delete non-favorite folders")) {
        return false;
    }
    if (!execSimple(db, "DELETE FROM setting WHERE key = 'lastBrowserFolderId'", error,
                    "clearHistory: delete launch pointer")) {
        return false;
    }
    if (newEpoch != nullptr) *newEpoch = next;
    return true;
}

// 按 maxRecent（缺省 20）清理未收藏历史目录；keepFolderId（0 = 无）永不删除。
// 删除后若 lastBrowserFolderId 变成悬空指针则清除它。必须在写事务内调用。
bool pruneHistoryImpl(sqlite3* db, std::int64_t keepFolderId, std::string* error) {
    std::int64_t limit = kDefaultMaxRecent;
    if (!readIntSetting(db, kSettingMaxRecent, kDefaultMaxRecent, limit, error)) return false;
    if (limit < 0) limit = 0;
    if (limit > std::numeric_limits<int>::max()) limit = std::numeric_limits<int>::max();

    {
        Stmt del(db, R"SQL(DELETE FROM folder
 WHERE id NOT IN (SELECT folder_id FROM favorite)
   AND (?1 = 0 OR id <> ?1)
   AND id NOT IN (
        SELECT id FROM folder
         WHERE id NOT IN (SELECT folder_id FROM favorite)
         ORDER BY (last_visit_ms IS NULL) ASC, last_visit_ms DESC, id DESC
         LIMIT ?2))SQL");
        if (!del.ok()) {
            setSqliteError(error, "pruneHistory: prepare delete", db, del.rc());
            return false;
        }
        if (!del.bindInt64(1, keepFolderId) || !del.bindInt64(2, limit)) {
            setSqliteError(error, "pruneHistory: bind", db, sqlite3_errcode(db));
            return false;
        }
        const int rc = del.step();
        if (rc != SQLITE_DONE) {
            setSqliteError(error, "pruneHistory: delete", db, rc);
            return false;
        }
    }

    std::optional<std::string> raw;
    if (!readRawSetting(db, kSettingLastBrowserFolderId, raw, error)) return false;
    if (raw) {
        std::int64_t pointer = 0;
        bool dangling = false;
        if (!parseJsonIntRaw(*raw, pointer)) {
            dangling = true;  // 指针值本身无法解析，直接清掉
        } else {
            bool exists = false;
            if (!folderExists(db, pointer, exists, error)) return false;
            dangling = !exists;
        }
        if (dangling && !execSimple(db, "DELETE FROM setting WHERE key = 'lastBrowserFolderId'", error,
                                    "pruneHistory: delete launch pointer")) {
            return false;
        }
    }
    return true;
}

bool setHistoryEnabledImpl(sqlite3* db, bool enabled, std::string* error) {
    ImmediateTxn txn(db, "setHistoryEnabled: begin", error);
    if (!txn.begin()) return false;
    if (!writeRawSetting(db, kSettingHistoryEnabled, enabled ? "true" : "false", error)) return false;
    if (!enabled) {
        std::int64_t epoch = 0;
        if (!clearHistoryBody(db, &epoch, error)) return false;
    }
    return txn.commit();
}

bool setLastBrowserFolderImpl(sqlite3* db, std::optional<std::int64_t> folderId, std::string* error) {
    ImmediateTxn txn(db, "setLastBrowserFolder: begin", error);
    if (!txn.begin()) return false;
    if (!folderId.has_value()) {
        if (!execSimple(db, "DELETE FROM setting WHERE key = 'lastBrowserFolderId'", error,
                        "setLastBrowserFolder: delete pointer")) {
            return false;
        }
    } else {
        bool exists = false;
        if (!folderExists(db, *folderId, exists, error)) return false;
        if (!exists) {
            setErrorText(error, "setLastBrowserFolder: folder " + std::to_string(*folderId) + " does not exist");
            return false;
        }
        if (!writeRawSetting(db, kSettingLastBrowserFolderId, std::to_string(*folderId), error)) return false;
    }
    return txn.commit();
}

bool markVisitImpl(sqlite3* db, std::int64_t folderId, std::int64_t nowMs, std::int64_t operationHistoryEpoch,
                   std::int64_t currentHistoryEpoch, bool historyEnabled, bool* recordedOut, std::string* error) {
    if (recordedOut != nullptr) *recordedOut = false;
    ImmediateTxn txn(db, "markVisit: begin", error);
    if (!txn.begin()) return false;

    bool dbEnabled = true;
    std::int64_t dbEpoch = 0;
    if (!readBoolSetting(db, kSettingHistoryEnabled, true, dbEnabled, error)) return false;
    if (!readIntSetting(db, kSettingHistoryEpoch, 0, dbEpoch, error)) return false;

    // 调用方快照与库内当前状态都必须满足，且在同一个写事务内核对（防旧任务复活历史）。
    const bool allowed = historyEnabled && dbEnabled && operationHistoryEpoch == currentHistoryEpoch &&
                         operationHistoryEpoch == dbEpoch;
    if (!allowed) return txn.commit();

    bool exists = false;
    if (!folderExists(db, folderId, exists, error)) return false;
    if (!exists) return txn.commit();  // 目录已被清历史删除：正常跳过

    {
        Stmt upd(db, "UPDATE folder SET last_visit_ms = ?1 WHERE id = ?2");
        if (!upd.ok()) {
            setSqliteError(error, "markVisit: update", db, upd.rc());
            return false;
        }
        if (!upd.bindInt64(1, nowMs) || !upd.bindInt64(2, folderId)) {
            setSqliteError(error, "markVisit: bind", db, sqlite3_errcode(db));
            return false;
        }
        const int rc = upd.step();
        if (rc != SQLITE_DONE) {
            setSqliteError(error, "markVisit: update", db, rc);
            return false;
        }
    }
    if (!pruneHistoryImpl(db, folderId, error)) return false;
    if (!txn.commit()) return false;
    if (recordedOut != nullptr) *recordedOut = true;
    return true;
}

bool setMaxRecentImpl(sqlite3* db, int limit, std::string* error) {
    if (limit < 0) {
        setErrorText(error, "setMaxRecent: limit must be >= 0");
        return false;
    }
    ImmediateTxn txn(db, "setMaxRecent: begin", error);
    if (!txn.begin()) return false;
    if (!writeRawSetting(db, kSettingMaxRecent, std::to_string(limit), error)) return false;
    if (!pruneHistoryImpl(db, 0, error)) return false;
    return txn.commit();
}

bool clearHistoryImpl(sqlite3* db, std::int64_t* newEpoch, std::string* error) {
    ImmediateTxn txn(db, "clearHistory: begin", error);
    if (!txn.begin()) return false;
    std::int64_t epoch = 0;
    if (!clearHistoryBody(db, &epoch, error)) return false;
    if (!txn.commit()) return false;
    if (newEpoch != nullptr) *newEpoch = epoch;
    return true;
}

// ------------------------------------------------------------------ 重新关联
bool relinkFolderImpl(sqlite3* db, std::int64_t folderId, const std::wstring& newPath,
                      const std::wstring& newIdentityKey, std::string* error) {
    if (newPath.empty()) {
        setErrorText(error, "relinkFolder: new path is empty");
        return false;
    }
    const std::wstring keyWide = LibraryStore::normalizePathKey(newPath);
    if (keyWide.empty()) {
        setErrorText(error, "relinkFolder: new path normalizes to an empty key");
        return false;
    }
    std::string keyUtf8;
    std::string displayUtf8;
    std::string volumeUtf8;
    if (!wideToUtf8(keyWide, keyUtf8) || !wideToUtf8(newPath, displayUtf8) || !wideToUtf8(newIdentityKey, volumeUtf8)) {
        setErrorText(error, "relinkFolder: path or identity is not valid Unicode");
        return false;
    }
    const bool hasVolume = !volumeUtf8.empty();

    ImmediateTxn txn(db, "relinkFolder: begin", error);
    if (!txn.begin()) return false;

    bool exists = false;
    if (!folderExists(db, folderId, exists, error)) return false;
    if (!exists) {
        setErrorText(error, "relinkFolder: folder " + std::to_string(folderId) + " does not exist");
        return false;
    }

    // 冲突检查：新 path_key / volume_file_key 不能属于其它目录。冲突时不合并、不改动。
    {
        Stmt stmt(db, "SELECT id FROM folder WHERE path_key = ?1 AND id <> ?2");
        if (!stmt.ok()) {
            setSqliteError(error, "relinkFolder: check path_key", db, stmt.rc());
            return false;
        }
        if (!stmt.bindText(1, keyUtf8) || !stmt.bindInt64(2, folderId)) {
            setSqliteError(error, "relinkFolder: bind path_key check", db, sqlite3_errcode(db));
            return false;
        }
        const int rc = stmt.step();
        if (rc == SQLITE_ROW) {
            setErrorText(error, "relinkFolder: conflict: the target path is already used by folder " +
                                    std::to_string(stmt.int64(0)) + "; nothing changed");
            return false;
        }
        if (rc != SQLITE_DONE) {
            setSqliteError(error, "relinkFolder: check path_key", db, rc);
            return false;
        }
    }
    if (hasVolume) {
        Stmt stmt(db, "SELECT id FROM folder WHERE volume_file_key = ?1 AND id <> ?2");
        if (!stmt.ok()) {
            setSqliteError(error, "relinkFolder: check volume_file_key", db, stmt.rc());
            return false;
        }
        if (!stmt.bindText(1, volumeUtf8) || !stmt.bindInt64(2, folderId)) {
            setSqliteError(error, "relinkFolder: bind volume_key check", db, sqlite3_errcode(db));
            return false;
        }
        const int rc = stmt.step();
        if (rc == SQLITE_ROW) {
            setErrorText(error, "relinkFolder: conflict: the new volume_file_key is already used by folder " +
                                    std::to_string(stmt.int64(0)) + "; nothing changed");
            return false;
        }
        if (rc != SQLITE_DONE) {
            setSqliteError(error, "relinkFolder: check volume_file_key", db, rc);
            return false;
        }
    }

    {
        Stmt upd(db, "UPDATE folder SET path_key = ?1, display_path = ?2, volume_file_key = ?3 WHERE id = ?4");
        if (!upd.ok()) {
            setSqliteError(error, "relinkFolder: update", db, upd.rc());
            return false;
        }
        if (!upd.bindText(1, keyUtf8) || !upd.bindText(2, displayUtf8) ||
            !bindTextOrNull(upd, 3, hasVolume, volumeUtf8) || !upd.bindInt64(4, folderId)) {
            setSqliteError(error, "relinkFolder: bind update", db, sqlite3_errcode(db));
            return false;
        }
        const int rc = upd.step();
        if (rc != SQLITE_DONE) {
            setSqliteError(error, "relinkFolder: update", db, rc);
            return false;
        }
    }
    return txn.commit();
}


}  // namespace

struct LibraryStore::Impl {
    sqlite3* db = nullptr;
    int schemaVersion = -1;
    mutable std::mutex mutex;

    bool openLocked(const std::wstring& dbPath, std::string* error);
    void closeLocked() noexcept;
};

// ------------------------------------------------------------------ 连接 / 迁移（Impl）
bool LibraryStore::Impl::openLocked(const std::wstring& dbPath, std::string* error) {
    closeLocked();

    if (dbPath.empty()) {
        setErrorText(error, "open: database path is empty");
        return false;
    }
    std::string pathUtf8;
    if (!wideToUtf8(dbPath, pathUtf8)) {
        setErrorText(error, "open: database path is not valid Unicode");
        return false;
    }

    const std::filesystem::path fsPath(dbPath);
    const std::filesystem::path parent = fsPath.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        ec.clear();
        if (!std::filesystem::is_directory(parent, ec)) {
            std::string parentUtf8;
            if (!wideToUtf8(parent.wstring(), parentUtf8)) parentUtf8 = "<unprintable path>";
            setErrorText(error, "open: cannot create database directory '" + parentUtf8 + "'");
            return false;
        }
    }

    sqlite3* handle = nullptr;
    const int openRc = sqlite3_open_v2(pathUtf8.c_str(), &handle,
                                       SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
    if (openRc != SQLITE_OK) {
        setErrorText(error, sqliteErrorText("open: cannot open database", handle, openRc, nullptr));
        if (handle != nullptr) sqlite3_close_v2(handle);
        return false;
    }

    // 任何失败路径都关闭连接；成功时把所有权交给 this。
    struct HandleGuard {
        sqlite3* handle = nullptr;
        ~HandleGuard() {
            if (handle != nullptr) sqlite3_close_v2(handle);
        }
    } guard{handle};
    const auto fail = [error](std::string text) {
        setErrorText(error, std::move(text));
        return false;
    };

    sqlite3_extended_result_codes(handle, 1);

    // 1) busy_timeout = 2000 并验证
    if (sqlite3_busy_timeout(handle, kBusyTimeoutMs) != SQLITE_OK) {
        return fail("open: cannot set busy_timeout: " + std::string(sqlite3_errmsg(handle)));
    }
    {
        std::int64_t busy = 0;
        if (!readPragmaInt(handle, "PRAGMA busy_timeout", busy, error, "open: verify busy_timeout")) return false;
        if (busy != kBusyTimeoutMs) {
            return fail("open: busy_timeout verification failed: expected " + std::to_string(kBusyTimeoutMs) +
                        ", got " + std::to_string(busy));
        }
    }

    // 2) 每个连接都启用并验证 foreign_keys（不依赖建库时永久生效）
    if (!execSimple(handle, "PRAGMA foreign_keys = ON", error, "open: enable foreign_keys")) return false;
    {
        std::int64_t foreignKeys = 0;
        if (!readPragmaInt(handle, "PRAGMA foreign_keys", foreignKeys, error, "open: verify foreign_keys")) return false;
        if (foreignKeys != 1) return fail("open: foreign_keys verification failed: PRAGMA foreign_keys is not 1");
    }

    // 3) 读取 user_version。高于当前版本：拒绝打开/降级，且在此前不做任何写库操作（连 journal_mode 都不切）。
    std::int64_t version = 0;
    if (!readPragmaInt(handle, "PRAGMA user_version", version, error, "open: read user_version")) return false;
    if (version > kCurrentSchemaVersion) {
        return fail("open: database schema version " + std::to_string(version) + " is newer than supported version " +
                    std::to_string(kCurrentSchemaVersion) + "; refusing to open or downgrade");
    }

    // 4) journal_mode = WAL，并验证返回值确实是 wal
    {
        std::string mode;
        if (!readPragmaText(handle, "PRAGMA journal_mode = WAL", mode, error, "open: set journal_mode=WAL")) return false;
        std::string lower = mode;
        for (char& c : lower) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        if (lower != "wal") {
            return fail("open: journal_mode verification failed: expected 'wal', got '" + mode + "'");
        }
    }

    // 5) synchronous = NORMAL（WAL 下的常规选择；连接级设置，不持久化在库中）
    if (!execSimple(handle, "PRAGMA synchronous = NORMAL", error, "open: set synchronous=NORMAL")) return false;
    {
        std::int64_t synchronous = 0;
        if (!readPragmaInt(handle, "PRAGMA synchronous", synchronous, error, "open: verify synchronous")) return false;
        if (synchronous != 1) {
            return fail("open: synchronous verification failed: expected NORMAL (1), got " + std::to_string(synchronous));
        }
    }

    // 6) 新库：在 BEGIN IMMEDIATE 内重新核对 user_version 后执行迁移 001（整体回滚或整体提交）
    if (version == 0) {
        ImmediateTxn txn(handle, "open: begin migration 001", error);
        if (!txn.begin()) return false;
        std::int64_t current = 0;
        if (!readPragmaInt(handle, "PRAGMA user_version", current, error, "open: re-read user_version")) return false;
        if (current > kCurrentSchemaVersion) {
            txn.rollback();
            return fail("open: database schema version " + std::to_string(current) + " is newer than supported version " +
                        std::to_string(kCurrentSchemaVersion) + "; refusing to downgrade");
        }
        if (current == 0) {
            if (!execSimple(handle, kSchema001Sql, error, "open: apply migration 001")) return false;  // 析构自动 ROLLBACK
            if (!execSimple(handle, "PRAGMA user_version = 1", error, "open: set user_version=1")) return false;
        }
        if (!txn.commit()) return false;
        if (!readPragmaInt(handle, "PRAGMA user_version", current, error, "open: verify user_version")) return false;
        version = current;
    }

    if (version != kCurrentSchemaVersion) {
        return fail("open: unsupported schema version " + std::to_string(version) + " (expected " +
                    std::to_string(kCurrentSchemaVersion) + ")");
    }

    db = guard.handle;
    guard.handle = nullptr;
    schemaVersion = static_cast<int>(version);
    return true;
}

void LibraryStore::Impl::closeLocked() noexcept {
    if (db != nullptr) {
        sqlite3_close_v2(db);
        db = nullptr;
    }
    schemaVersion = -1;
}

// ------------------------------------------------------------------ 路径键规范化
std::wstring LibraryStore::normalizePathKey(std::wstring_view path) {
    if (path.empty()) return {};

    std::wstring s;
    s.reserve(path.size());
    for (wchar_t c : path) {
        if (c == L'/') c = L'\\';
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
        s.push_back(c);
    }

    std::wstring prefix;
    std::size_t i = 0;
    const std::size_t n = s.size();
    bool rooted = false;
    bool driveRelative = false;

    if (n >= 2 && s[0] == L'\\' && s[1] == L'\\') {
        // UNC：\\server\share 为根
        i = 2;
        while (i < n && s[i] == L'\\') ++i;
        std::wstring root = L"\\\\";
        int taken = 0;
        while (taken < 2 && i < n) {
            const std::size_t start = i;
            while (i < n && s[i] != L'\\') ++i;
            if (taken == 0) {
                root.append(s, start, i - start);
            } else {
                root.push_back(L'\\');
                root.append(s, start, i - start);
            }
            ++taken;
            while (i < n && s[i] == L'\\') ++i;
        }
        if (taken == 0) return L"\\";
        prefix = std::move(root);
        rooted = true;
    } else if (n >= 2 && s[1] == L':') {
        // 盘符：X:\ 为根；仅 "X:" 是驱动器相对路径，不补分隔符
        prefix.push_back(s[0]);
        prefix.push_back(L':');
        i = 2;
        if (i < n && s[i] == L'\\') {
            prefix.push_back(L'\\');
            rooted = true;
            while (i < n && s[i] == L'\\') ++i;
        } else {
            driveRelative = true;
        }
    } else if (s[0] == L'\\') {
        prefix.push_back(L'\\');
        rooted = true;
        i = 1;
        while (i < n && s[i] == L'\\') ++i;
    }

    std::vector<std::wstring_view> segments;
    while (i < n) {
        while (i < n && s[i] == L'\\') ++i;
        if (i >= n) break;
        const std::size_t start = i;
        while (i < n && s[i] != L'\\') ++i;
        const std::wstring_view segment(s.data() + start, i - start);
        if (segment == L".") continue;
        if (segment == L"..") {
            if (!segments.empty() && segments.back() != L"..") {
                segments.pop_back();
            } else if (!rooted) {
                segments.push_back(segment);
            }
            continue;
        }
        segments.push_back(segment);
    }

    std::wstring out = prefix;
    for (std::size_t k = 0; k < segments.size(); ++k) {
        if (!(k == 0 && driveRelative) && !out.empty() && out.back() != L'\\') out.push_back(L'\\');
        out.append(segments[k]);
    }
    return out;
}

// ------------------------------------------------------------------ 公共接口
LibraryStore::LibraryStore() noexcept : impl_(std::make_unique<Impl>()) {}

LibraryStore::~LibraryStore() {
    if (impl_) {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->closeLocked();
    }
}

bool LibraryStore::open(const std::wstring& dbPath, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    return impl_->openLocked(dbPath, error);
}

void LibraryStore::close() noexcept {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->closeLocked();
}

bool LibraryStore::isOpen() const noexcept {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->db != nullptr;
}

int LibraryStore::schemaVersion() const noexcept {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->db != nullptr ? impl_->schemaVersion : -1;
}

std::optional<FolderRecord> LibraryStore::touchFolder(const std::wstring& path, const std::wstring& identityKey,
                                                      std::int64_t nowMs, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return std::nullopt;
    }
    return touchFolderImpl(db, path, identityKey, nowMs, false, 0, true, nullptr, error);
}

std::optional<FolderRecord> LibraryStore::touchFolderForVisit(const std::wstring& path, const std::wstring& identityKey,
                                                              std::int64_t nowMs, std::int64_t operationHistoryEpoch,
                                                              bool historyEnabled, bool* recorded, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    if (recorded != nullptr) *recorded = false;
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return std::nullopt;
    }
    return touchFolderImpl(db, path, identityKey, nowMs, true, operationHistoryEpoch, historyEnabled, recorded, error);
}

std::optional<FolderRecord> LibraryStore::findFolderById(std::int64_t id, std::string* error) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return std::nullopt;
    }
    return selectFolderById(db, id, error);
}

std::optional<FolderRecord> LibraryStore::findFolderByPath(const std::wstring& path, std::string* error) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return std::nullopt;
    }
    const std::wstring key = normalizePathKey(path);
    if (key.empty()) return std::nullopt;
    std::string keyUtf8;
    if (!wideToUtf8(key, keyUtf8)) {
        setErrorText(error, "findFolderByPath: path is not valid Unicode");
        return std::nullopt;
    }
    return selectFolderByPathKey(db, keyUtf8, error);
}

std::optional<FolderRecord> LibraryStore::findFolderByVolumeKey(const std::wstring& identityKey, std::string* error) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return std::nullopt;
    }
    if (identityKey.empty()) return std::nullopt;
    std::string keyUtf8;
    if (!wideToUtf8(identityKey, keyUtf8)) {
        setErrorText(error, "findFolderByVolumeKey: identity is not valid Unicode");
        return std::nullopt;
    }
    return selectFolderByVolumeKey(db, keyUtf8, error);
}

std::vector<FolderRecord> LibraryStore::listFavorites(std::string* error) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return {};
    }
    return listFavoritesImpl(db, error);
}

std::vector<FolderRecord> LibraryStore::listRecent(int limit, std::string* error) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return {};
    }
    return listRecentImpl(db, limit, error);
}

bool LibraryStore::addFavorite(std::int64_t folderId, std::int64_t nowMs, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return addFavoriteImpl(db, folderId, nowMs, error);
}

bool LibraryStore::removeFavorite(std::int64_t folderId, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return removeFavoriteImpl(db, folderId, error);
}

bool LibraryStore::setFavoriteAlias(std::int64_t folderId, const std::wstring& alias, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return setFavoriteAliasImpl(db, folderId, alias, error);
}

bool LibraryStore::setFavoritePinned(std::int64_t folderId, bool pinned, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return setFavoritePinnedImpl(db, folderId, pinned, error);
}

bool LibraryStore::reorderFavorites(const std::vector<std::int64_t>& folderIdsInOrder, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return reorderFavoritesImpl(db, folderIdsInOrder, error);
}

bool LibraryStore::setFolderCount(std::int64_t folderId, std::int64_t count, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return setFolderCountImpl(db, folderId, count, error);
}

std::optional<BrowseStateRecord> LibraryStore::getBrowseState(std::int64_t folderId, std::string* error) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return std::nullopt;
    }
    return getBrowseStateImpl(db, folderId, error);
}

bool LibraryStore::putBrowseState(std::int64_t folderId, const BrowseStateRecord& state, bool* written, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    if (written != nullptr) *written = false;
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return putBrowseStateImpl(db, folderId, state, written, error);
}

std::optional<std::string> LibraryStore::getSetting(const std::string& key, std::string* error) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return std::nullopt;
    }
    if (key.empty()) return std::nullopt;
    std::optional<std::string> value;
    if (!readRawSetting(db, key, value, error)) return std::nullopt;
    return value;
}

bool LibraryStore::setSetting(const std::string& key, const std::string& valueJson, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    if (key.empty()) {
        setErrorText(error, "setSetting: key must not be empty");
        return false;
    }
    if (valueJson.empty()) {
        setErrorText(error, "setSetting: value_json must not be empty");
        return false;
    }
    return writeRawSetting(db, key, valueJson, error);
}

SettingsSnapshot LibraryStore::loadSettings(std::string* error) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return SettingsSnapshot{};
    }
    return loadSettingsImpl(db, error);
}

bool LibraryStore::setTheme(const std::string& theme, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    if (!isAllowedTheme(theme)) {
        setErrorText(error, "setTheme: unsupported theme '" + theme + "' (expected system, light or dark)");
        return false;
    }
    return writeRawSetting(db, kSettingTheme, encodeJsonString(theme), error);
}

bool LibraryStore::setHistoryEnabled(bool enabled, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return setHistoryEnabledImpl(db, enabled, error);
}

bool LibraryStore::setLastBrowserFolder(std::optional<std::int64_t> folderId, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return setLastBrowserFolderImpl(db, folderId, error);
}

bool LibraryStore::setSidebarWidth(double dips, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    std::string number;
    if (!std::isfinite(dips) || dips < 0.0 || !formatJsonDouble(dips, number)) {
        setErrorText(error, "setSidebarWidth: width must be a finite non-negative number");
        return false;
    }
    return writeRawSetting(db, kSettingSidebarWidthDip, number, error);
}

bool LibraryStore::setBackground(const std::string& background, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    if (!isAllowedBackground(background)) {
        setErrorText(error, "setBackground: unsupported background '" + background +
                                "' (expected checkerboard, white or black)");
        return false;
    }
    return writeRawSetting(db, kSettingBackground, encodeJsonString(background), error);
}

bool LibraryStore::setLockViewport(bool locked, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return writeRawSetting(db, kSettingLockViewport, locked ? "true" : "false", error);
}

bool LibraryStore::setDiskCacheEnabled(bool enabled, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return writeRawSetting(db, kSettingDiskCacheEnabled, enabled ? "true" : "false", error);
}

bool LibraryStore::markVisit(std::int64_t folderId, std::int64_t nowMs, std::int64_t operationHistoryEpoch,
                             std::int64_t currentHistoryEpoch, bool historyEnabled, bool* recorded, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    if (recorded != nullptr) *recorded = false;
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return markVisitImpl(db, folderId, nowMs, operationHistoryEpoch, currentHistoryEpoch, historyEnabled, recorded, error);
}

bool LibraryStore::setMaxRecent(int limit, std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return setMaxRecentImpl(db, limit, error);
}

bool LibraryStore::clearHistory(std::int64_t nowMs, std::int64_t* newEpoch, std::string* error) {
    (void)nowMs;  // 接口保留参数：清历史只依赖纪元与库内数据，不需要时间戳
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    if (newEpoch != nullptr) *newEpoch = 0;
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return clearHistoryImpl(db, newEpoch, error);
}

bool LibraryStore::relinkFolder(std::int64_t folderId, const std::wstring& newPath, const std::wstring& newIdentityKey,
                                std::string* error) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    clearError(error);
    sqlite3* const db = impl_->db;
    if (db == nullptr) {
        setErrorText(error, kNotOpenError);
        return false;
    }
    return relinkFolderImpl(db, folderId, newPath, newIdentityKey, error);
}

}  // namespace shijing::storage
