// 拾景 · StorageTests：schema / 迁移 / 约束 / 连接配置 / 故障降级。
#include "TestSupport.h"

#include <chrono>
#include <fstream>
#include <string>
#include <vector>

using namespace shijing::storage;
using namespace shijing::test;

namespace {

// 交接书 9.1 的 DDL 原文（逐字比对 sqlite_master.sql 用）。
constexpr const char* kExpectedFolderSql = R"SQL(CREATE TABLE folder (
    id                INTEGER PRIMARY KEY,
    path_key          TEXT NOT NULL UNIQUE,
    display_path      TEXT NOT NULL,
    volume_file_key   TEXT,
    last_visit_ms     INTEGER,
    last_known_count  INTEGER CHECK(last_known_count >= 0)
))SQL";

constexpr const char* kExpectedFavoriteSql = R"SQL(CREATE TABLE favorite (
    folder_id         INTEGER PRIMARY KEY REFERENCES folder(id) ON DELETE CASCADE,
    alias             TEXT,
    pinned            INTEGER NOT NULL DEFAULT 0 CHECK(pinned IN (0, 1)),
    sort_rank         INTEGER NOT NULL DEFAULT 0,
    added_ms          INTEGER NOT NULL
))SQL";

constexpr const char* kExpectedBrowseStateSql = R"SQL(CREATE TABLE browse_state (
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
))SQL";

constexpr const char* kExpectedSettingSql = R"SQL(CREATE TABLE setting (
    key               TEXT PRIMARY KEY NOT NULL,
    value_json        TEXT NOT NULL
))SQL";

constexpr const char* kExpectedFolderRecentSql = "CREATE INDEX folder_recent ON folder(last_visit_ms DESC)";
constexpr const char* kExpectedFolderIdentitySql =
    "CREATE UNIQUE INDEX folder_identity ON folder(volume_file_key)\n    WHERE volume_file_key IS NOT NULL";
constexpr const char* kExpectedFavoriteOrderSql = "CREATE INDEX favorite_order ON favorite(pinned DESC, sort_rank, folder_id)";

}  // namespace

TEST_CASE(schema, new_database_creates_exact_schema) {
    TempDir dir("schema");
    const std::wstring dbPath = dir.dbPath(L"nested\\deeper\\library.db");  // 父目录不存在：open 负责创建

    LibraryStore store;
    std::string error = "sentinel";
    REQUIRE(store.open(dbPath, &error));
    CHECK_EQ(error, std::string());
    CHECK(store.isOpen());
    CHECK_EQ(store.schemaVersion(), 1);
    CHECK(std::filesystem::is_directory(dir.file(L"nested\\deeper")));

    // 链接的 SQLite 版本即 third_party/sqlite/README.md 记录的原版 amalgamation
    CHECK_EQ(std::string(sqlite3_libversion()), std::string("3.55.0"));

    const RawDb raw(dir.file(L"nested\\deeper\\library.db"));
    REQUIRE(raw.ok());
    CHECK_EQ(raw.queryInt("PRAGMA user_version"), std::optional<std::int64_t>(1));
    CHECK_EQ(raw.queryText("PRAGMA journal_mode"), std::optional<std::string>("wal"));

    // 表与索引逐字等于交接书 9.1（sqlite_master 保存的 SQL 原文）
    CHECK_EQ(raw.schemaSql("table", "folder"), std::optional<std::string>(std::string(kExpectedFolderSql)));
    CHECK_EQ(raw.schemaSql("table", "favorite"), std::optional<std::string>(std::string(kExpectedFavoriteSql)));
    CHECK_EQ(raw.schemaSql("table", "browse_state"), std::optional<std::string>(std::string(kExpectedBrowseStateSql)));
    CHECK_EQ(raw.schemaSql("table", "setting"), std::optional<std::string>(std::string(kExpectedSettingSql)));
    CHECK_EQ(raw.schemaSql("index", "folder_recent"), std::optional<std::string>(std::string(kExpectedFolderRecentSql)));
    CHECK_EQ(raw.schemaSql("index", "folder_identity"), std::optional<std::string>(std::string(kExpectedFolderIdentitySql)));
    CHECK_EQ(raw.schemaSql("index", "favorite_order"), std::optional<std::string>(std::string(kExpectedFavoriteOrderSql)));

    // 只有这四张表（没有多余表）
    CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%'"),
             std::optional<std::int64_t>(4));

    // 外键与级联
    CHECK_EQ(raw.queryText("SELECT \"table\" FROM pragma_foreign_key_list('favorite') WHERE \"from\" = 'folder_id'"),
             std::optional<std::string>("folder"));
    CHECK_EQ(raw.queryText("SELECT on_delete FROM pragma_foreign_key_list('favorite') WHERE \"from\" = 'folder_id'"),
             std::optional<std::string>("CASCADE"));
    CHECK_EQ(raw.queryText("SELECT \"table\" FROM pragma_foreign_key_list('browse_state') WHERE \"from\" = 'folder_id'"),
             std::optional<std::string>("folder"));
    CHECK_EQ(raw.queryText("SELECT on_delete FROM pragma_foreign_key_list('browse_state') WHERE \"from\" = 'folder_id'"),
             std::optional<std::string>("CASCADE"));

    // flavor: folder 默认值/可空性
    CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM pragma_table_info('folder') WHERE name = 'volume_file_key' AND \"notnull\" = 0"),
             std::optional<std::int64_t>(1));
    CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM pragma_table_info('browse_state') WHERE name = 'grid_offset_dip' AND dflt_value = '0'"),
             std::optional<std::int64_t>(1));
}

TEST_CASE(schema, newer_database_version_is_rejected_without_changes) {
    TempDir dir("higher");
    const auto dbFile = dir.file(L"future.db");
    RawDb raw(dbFile, true);
    REQUIRE(raw.ok());
    REQUIRE(raw.exec("CREATE TABLE future_marker (x TEXT); INSERT INTO future_marker VALUES ('keep-me'); PRAGMA user_version = 7;"));
    raw.close();

    LibraryStore store;
    std::string error = "sentinel";
    CHECK_FALSE(store.open(dbFile.wstring(), &error));
    CHECK(!error.empty());
    CHECK(error.find("newer") != std::string::npos || error.find("7") != std::string::npos);
    CHECK_FALSE(store.isOpen());
    CHECK_EQ(store.schemaVersion(), -1);

    RawDb check(dbFile);
    REQUIRE(check.ok());
    CHECK_EQ(check.queryInt("PRAGMA user_version"), std::optional<std::int64_t>(7));  // 没有被降级改写
    CHECK_EQ(check.queryText("SELECT x FROM future_marker"), std::optional<std::string>("keep-me"));
    CHECK_FALSE(check.tableExists("folder"));  // 没有偷偷建表
    CHECK_FALSE(check.tableExists("setting"));
    CHECK_EQ(check.queryText("PRAGMA journal_mode"), std::optional<std::string>("delete"));  // 连接配置之前就拒绝，连 journal_mode 都没改
}

TEST_CASE(schema, failed_migration_rolls_back_and_preserves_old_database) {
    TempDir dir("rollback");
    const auto dbFile = dir.file(L"legacy.db");
    RawDb raw(dbFile, true);
    REQUIRE(raw.ok());
    // 伪造“旧库”：user_version=0 但已有一个同名 folder 表（冲突使迁移中途失败）
    REQUIRE(raw.exec("CREATE TABLE folder (id INTEGER, legacy TEXT); INSERT INTO folder VALUES (1, 'old'); PRAGMA user_version = 0;"));

    LibraryStore store;
    std::string error = "sentinel";
    CHECK_FALSE(store.open(dbFile.wstring(), &error));
    CHECK(!error.empty());
    CHECK_FALSE(store.isOpen());
    CHECK_EQ(store.schemaVersion(), -1);

    // 迁移整体回滚：旧表、旧数据、user_version 原样保留；没有半成品表/索引
    CHECK_EQ(raw.queryInt("PRAGMA user_version"), std::optional<std::int64_t>(0));
    CHECK_EQ(raw.queryText("SELECT legacy FROM folder WHERE id = 1"), std::optional<std::string>("old"));
    CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM pragma_table_info('folder')"), std::optional<std::int64_t>(2));
    CHECK_FALSE(raw.tableExists("favorite"));
    CHECK_FALSE(raw.tableExists("browse_state"));
    CHECK_FALSE(raw.tableExists("setting"));
    CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM sqlite_master WHERE type = 'index' AND name IN ('folder_recent', 'folder_identity', 'favorite_order')"),
             std::optional<std::int64_t>(0));

    // 解决冲突后重试：迁移完整执行
    REQUIRE(raw.exec("DROP TABLE folder;"));
    raw.close();
    error = "sentinel";
    REQUIRE(store.open(dbFile.wstring(), &error));
    CHECK_EQ(error, std::string());
    CHECK_EQ(store.schemaVersion(), 1);
    CHECK_EQ(store.listFavorites(&error).size(), static_cast<std::size_t>(0));
    CHECK(error.empty());

    RawDb finalCheck(dbFile);
    REQUIRE(finalCheck.ok());
    CHECK_EQ(finalCheck.queryInt("PRAGMA user_version"), std::optional<std::int64_t>(1));
    CHECK(finalCheck.tableExists("folder"));
    CHECK(finalCheck.tableExists("favorite"));
    CHECK(finalCheck.tableExists("browse_state"));
    CHECK(finalCheck.tableExists("setting"));
}

TEST_CASE(schema, constraints_and_foreign_keys_are_enforced) {
    TempDir dir("constraints");
    const auto dbFile = dir.file(L"library.db");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dbFile.wstring(), &error));

    RawDb raw(dbFile);
    REQUIRE(raw.ok());
    // 新连接默认不启用外键：本层每连接自行 PRAGMA 并验证（不依赖建库时永久生效）。
    CHECK_EQ(raw.queryInt("PRAGMA foreign_keys"), std::optional<std::int64_t>(0));
    REQUIRE(raw.exec("PRAGMA foreign_keys = ON"));

    // ---- folder ----
    REQUIRE(raw.exec("INSERT INTO folder (path_key, display_path, volume_file_key) VALUES ('c:\\a', 'C:\\A', NULL)"));
    const std::int64_t idA = raw.queryInt("SELECT id FROM folder WHERE path_key = 'c:\\a'").value_or(0);
    const std::string idAText = std::to_string(idA);
    REQUIRE(idA > 0);
    REQUIRE(raw.exec("INSERT INTO folder (path_key, display_path, volume_file_key) VALUES ('c:\\b', 'C:\\B', NULL)"));
    const std::int64_t idB = raw.queryInt("SELECT id FROM folder WHERE path_key = 'c:\\b'").value_or(0);
    const std::string idBText = std::to_string(idB);
    REQUIRE(idB > 0);
    REQUIRE(raw.exec("INSERT INTO folder (path_key, display_path, volume_file_key) VALUES ('c:\\c', 'C:\\C', 'vol:1')"));
    CHECK(raw.exec("INSERT INTO folder (path_key, display_path, volume_file_key) VALUES ('c:\\d', 'C:\\D', NULL)"));  // 多个 NULL volume key 允许
    CHECK(raw.execRc("INSERT INTO folder (path_key, display_path) VALUES ('c:\\a', 'dup')") != SQLITE_OK);  // path_key UNIQUE
    CHECK(raw.execRc("INSERT INTO folder (path_key, display_path, volume_file_key) VALUES ('c:\\e', 'C:\\E', 'vol:1')") != SQLITE_OK);  // 部分唯一索引
    CHECK(raw.execRc("INSERT INTO folder (path_key, display_path, last_known_count) VALUES ('c:\\f', 'C:\\F', -1)") != SQLITE_OK);
    CHECK(raw.execRc("INSERT INTO folder (path_key) VALUES ('c:\\g')") != SQLITE_OK);  // display_path NOT NULL

    // ---- favorite ----
    CHECK(raw.execRc("INSERT INTO favorite (folder_id, added_ms) VALUES (999999, 1)") != SQLITE_OK);  // FK
    REQUIRE(raw.exec("INSERT INTO favorite (folder_id, added_ms) VALUES (" + idAText + ", 5)"));
    CHECK(raw.exec("INSERT INTO favorite (folder_id, added_ms) VALUES (" + idBText + ", 6)"));
    CHECK(raw.execRc("INSERT INTO favorite (folder_id, added_ms) VALUES (" + idBText + ", 7)") != SQLITE_OK);  // PK
    CHECK(raw.execRc("UPDATE favorite SET pinned = 2 WHERE folder_id = " + idAText) != SQLITE_OK);  // CHECK pinned
    CHECK(raw.execRc("UPDATE favorite SET pinned = -1 WHERE folder_id = " + idAText) != SQLITE_OK);
    CHECK(raw.exec("UPDATE favorite SET pinned = 1, alias = '别名' WHERE folder_id = " + idAText));  // 合法值
    CHECK(raw.execRc("INSERT INTO favorite (folder_id) VALUES (999999)") != SQLITE_OK);  // added_ms NOT NULL + FK

    // ---- browse_state ----
    CHECK(raw.execRc("INSERT INTO browse_state (folder_id, mode, sort_by, changed_ms) VALUES (999999, 'single', 'name', 1)") != SQLITE_OK);  // FK
    CHECK(raw.execRc("INSERT INTO browse_state (folder_id, mode, sort_by, changed_ms) VALUES (" + idAText + ", 'mosaic', 'name', 1)") != SQLITE_OK);
    CHECK(raw.execRc("INSERT INTO browse_state (folder_id, mode, sort_by, changed_ms) VALUES (" + idAText + ", 'grid', 'date', 1)") != SQLITE_OK);
    REQUIRE(raw.exec("INSERT INTO browse_state (folder_id, mode, sort_by, changed_ms) VALUES (" + idAText + ", 'single', 'name', 1)"));
    CHECK(raw.execRc("INSERT INTO browse_state (folder_id, mode, sort_by, changed_ms) VALUES (" + idAText + ", 'grid', 'name', 1)") != SQLITE_OK);  // 主键冲突
    CHECK(raw.execRc("UPDATE browse_state SET descending = 2 WHERE folder_id = " + idAText) != SQLITE_OK);
    CHECK(raw.execRc("UPDATE browse_state SET mode = 'mosaic' WHERE folder_id = " + idAText) != SQLITE_OK);
    CHECK(raw.execRc("UPDATE browse_state SET sort_by = 'date' WHERE folder_id = " + idAText) != SQLITE_OK);
    CHECK(raw.execRc("UPDATE browse_state SET last_index = -1 WHERE folder_id = " + idAText) != SQLITE_OK);
    CHECK(raw.exec("UPDATE browse_state SET mode = 'grid', sort_by = 'size', descending = 1, last_index = 0 WHERE folder_id = " + idAText));

    // ---- setting ----
    CHECK(raw.execRc("INSERT INTO setting (key, value_json) VALUES (NULL, '1')") != SQLITE_OK);
    CHECK(raw.execRc("INSERT INTO setting (key, value_json) VALUES ('k', NULL)") != SQLITE_OK);
    REQUIRE(raw.exec("INSERT INTO setting (key, value_json) VALUES ('k', '1')"));
    CHECK(raw.execRc("INSERT INTO setting (key, value_json) VALUES ('k', '2')") != SQLITE_OK);  // 主键

    // ---- ON DELETE CASCADE（需要该连接启用外键）----
    CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(2));
    CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(1));
    CHECK(raw.exec("DELETE FROM folder WHERE id = " + idAText));
    CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(1));
    CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(0));

    // ---- LibraryStore 自身的约束/校验（不抛异常，返回 false + error）----
    BrowseStateRecord state;
    state.changedMs = 10;
    error.clear();
    bool written = true;
    CHECK_FALSE(store.putBrowseState(999999, state, &written, &error));
    CHECK(!error.empty());
    CHECK_FALSE(written);
    error.clear();
    CHECK_FALSE(store.addFavorite(999999, 1, &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.setFolderCount(idA, 3, &error));  // idA 刚被 raw 级联删除
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.putBrowseState(idB, [] {
        BrowseStateRecord bad;
        bad.mode = L"mosaic";
        bad.changedMs = 1;
        return bad;
    }(), nullptr, &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.putBrowseState(idB, [] {
        BrowseStateRecord bad;
        bad.sortBy = L"date";
        bad.changedMs = 1;
        return bad;
    }(), nullptr, &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.setSetting("", "1", &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.setSetting("k", "", &error));
    CHECK(!error.empty());
    // 合法写入仍然可用（store 自己的连接开着外键与约束）
    error.clear();
    BrowseStateRecord good;
    good.changedMs = 1;
    bool wrote = false;
    CHECK(store.putBrowseState(idB, good, &wrote, &error));
    CHECK(wrote);
    CHECK(error.empty());
}

TEST_CASE(schema, wal_mode_and_reconnect) {
    TempDir dir("reconnect");
    const auto dbFile = dir.file(L"library.db");
    std::int64_t folderId = 0;
    {
        LibraryStore store;
        std::string error;
        REQUIRE(store.open(dbFile.wstring(), &error));
        {
            RawDb raw(dbFile);
            REQUIRE(raw.ok());
            CHECK_EQ(raw.queryText("PRAGMA journal_mode"), std::optional<std::string>("wal"));
            CHECK_EQ(raw.queryInt("PRAGMA user_version"), std::optional<std::int64_t>(1));
        }
        folderId = TOUCH(store, L"D:\\照片 库\\Trip", L"vol:reconnect", 5000);
        REQUIRE(folderId > 0);
        REQUIRE(store.addFavorite(folderId, 6000, &error));
        REQUIRE(store.setFavoriteAlias(folderId, L"旅行", &error));
        BrowseStateRecord state;
        state.mode = L"grid";
        state.sortBy = L"modified";
        state.descending = true;
        state.currentRel = L"子目录\\图 1.jpg";
        state.hasLastIndex = true;
        state.lastIndex = 4;
        state.changedMs = 7000;
        bool written = false;
        REQUIRE(store.putBrowseState(folderId, state, &written, &error));
        CHECK(written);
        store.close();
        CHECK_FALSE(store.isOpen());
        CHECK_EQ(store.schemaVersion(), -1);
    }
    {
        RawDb raw(dbFile);
        REQUIRE(raw.ok());
        CHECK_EQ(raw.queryText("PRAGMA journal_mode"), std::optional<std::string>("wal"));
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.queryText("SELECT mode FROM browse_state"), std::optional<std::string>("grid"));
    }
    LibraryStore reopened;
    std::string error;
    REQUIRE(reopened.open(dbFile.wstring(), &error));
    CHECK_EQ(reopened.schemaVersion(), 1);
    const auto favorites = reopened.listFavorites(&error);
    REQUIRE_EQ(favorites.size(), static_cast<std::size_t>(1));
    CHECK_EQ(favorites[0].id, folderId);
    CHECK_EQ(favorites[0].alias, std::wstring(L"旅行"));
    CHECK_EQ(favorites[0].path, std::wstring(L"D:\\照片 库\\Trip"));
    const auto state = reopened.getBrowseState(folderId, &error);
    REQUIRE(state.has_value());
    CHECK_EQ(state->mode, std::wstring(L"grid"));
    CHECK_EQ(state->currentRel, std::wstring(L"子目录\\图 1.jpg"));
    CHECK_EQ(state->changedMs, static_cast<std::int64_t>(7000));
    CHECK(error.empty());
    CHECK(reopened.addFavorite(folderId, 9000, &error));  // 幂等
    CHECK_EQ(reopened.listFavorites(&error).size(), static_cast<std::size_t>(1));
    CHECK_EQ(reopened.listFavorites(&error)[0].addedMs, static_cast<std::int64_t>(6000));
    // 再次打开同一个已打开实例：先关闭旧连接再重开
    CHECK(reopened.open(dbFile.wstring(), &error));
    CHECK_EQ(reopened.listFavorites(&error).size(), static_cast<std::size_t>(1));
    reopened.close();
    CHECK_FALSE(reopened.isOpen());
}

TEST_CASE(schema, busy_database_write_fails_cleanly) {
    TempDir dir("busy");
    const auto dbFile = dir.file(L"library.db");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dbFile.wstring(), &error));
    const std::int64_t existing = TOUCH(store, L"D:\\Existing", L"", 100);
    REQUIRE(existing > 0);

    RawDb blocker(dbFile);
    REQUIRE(blocker.ok());
    REQUIRE(blocker.exec("PRAGMA busy_timeout = 0"));
    REQUIRE(blocker.exec("BEGIN IMMEDIATE"));  // 另一个连接占住写锁

    // WAL 下写锁不阻塞读
    error.clear();
    CHECK_EQ(store.listFavorites(&error).size(), static_cast<std::size_t>(0));
    CHECK(error.empty());
    error.clear();
    const auto existingRecord = store.findFolderById(existing, &error);
    CHECK(existingRecord.has_value());
    CHECK(error.empty());

    // 写操作等待 busy_timeout（2000ms）后失败：返回 nullopt + 非空 error，不抛异常
    const auto started = std::chrono::steady_clock::now();
    error = "sentinel";
    const auto record = store.touchFolder(L"D:\\Busy", L"", 200, &error);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    CHECK_FALSE(record.has_value());
    CHECK(!error.empty());
    CHECK(elapsed.count() >= 1500);  // 确实等待了 busy_timeout，而不是立即放弃
    CHECK(error.find("busy") != std::string::npos || error.find("locked") != std::string::npos ||
          error.find("SQLITE_BUSY") != std::string::npos);
    error.clear();
    CHECK_FALSE(store.setSetting("theme", "\"dark\"", &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.clearHistory(1, nullptr, &error));
    CHECK(!error.empty());

    REQUIRE(blocker.exec("ROLLBACK"));
    blocker.close();

    // 锁释放后同一实例恢复正常；失败的写没有留下半成品
    error = "sentinel";
    const auto after = store.touchFolder(L"D:\\Busy", L"", 300, &error);
    REQUIRE(after.has_value());
    CHECK(error.empty());
    CHECK_EQ(after->path, std::wstring(L"D:\\Busy"));
    CHECK_EQ(store.findFolderByPath(L"D:\\Busy", &error).has_value(), true);
    CHECK(error.empty());
}

TEST_CASE(schema, read_only_database_degrades_cleanly) {
    TempDir dir("readonly");
    const auto dbFile = dir.file(L"library.db");
    std::int64_t folderId = 0;
    {
        LibraryStore store;
        std::string error;
        REQUIRE(store.open(dbFile.wstring(), &error));
        folderId = TOUCH(store, L"D:\\ReadOnly", L"vol:ro", 10);
        REQUIRE(folderId > 0);
        REQUIRE(store.addFavorite(folderId, 11, &error));
        store.close();
    }
    REQUIRE(setReadOnlyAttribute(dbFile, true));

    LibraryStore store;
    std::string error = "sentinel";
    const bool opened = store.open(dbFile.wstring(), &error);
    if (opened) {
        // 允许只读打开：读仍可用，写必须失败并给出 error，不能崩溃或抛异常
        CHECK(error.empty());
        error.clear();
        const auto favorites = store.listFavorites(&error);
        CHECK_EQ(favorites.size(), static_cast<std::size_t>(1));
        CHECK(error.empty());

        error.clear();
        bool written = true;
        BrowseStateRecord state;
        state.changedMs = 1;
        const bool okState = store.putBrowseState(folderId, state, &written, &error);
        CHECK_FALSE(okState);
        CHECK(!error.empty());
        CHECK_FALSE(written);

        error.clear();
        const auto touched = store.touchFolder(L"D:\\New", L"", 5, &error);
        CHECK_FALSE(touched.has_value());
        CHECK(!error.empty());

        error.clear();
        CHECK_FALSE(store.setSetting("theme", "\"dark\"", &error));
        CHECK(!error.empty());

        error.clear();
        CHECK_FALSE(store.setHistoryEnabled(true, &error));  // 任何写都必须优雅失败
        CHECK(!error.empty());
        store.close();
    } else {
        // 或拒绝打开：必须有明确 error，且实例保持关闭（降级为会话内浏览由上层负责）
        CHECK(!error.empty());
        CHECK_FALSE(store.isOpen());
        CHECK_EQ(store.schemaVersion(), -1);
    }

    REQUIRE(setReadOnlyAttribute(dbFile, false));
    error = "sentinel";
    REQUIRE(store.open(dbFile.wstring(), &error));
    CHECK(error.empty());
    error.clear();
    const auto favorites = store.listFavorites(&error);
    REQUIRE_EQ(favorites.size(), static_cast<std::size_t>(1));
    CHECK_EQ(favorites[0].id, folderId);
    CHECK_EQ(favorites[0].path, std::wstring(L"D:\\ReadOnly"));
    CHECK(error.empty());
    store.close();
}

TEST_CASE(schema, corrupt_database_is_rejected) {
    TempDir dir("corrupt");
    const auto dbFile = dir.file(L"garbage.db");
    {
        std::ofstream out(dbFile, std::ios::binary | std::ios::trunc);
        REQUIRE(out.good());
        const std::string garbage(8192, 'Z');
        out.write(garbage.data(), static_cast<std::streamsize>(garbage.size()));
        out.close();
    }
    LibraryStore store;
    std::string error = "sentinel";
    CHECK_FALSE(store.open(dbFile.wstring(), &error));
    CHECK(!error.empty());
    CHECK_FALSE(store.isOpen());
    CHECK_EQ(store.schemaVersion(), -1);
    // 损坏的库不会被本层删除或重建覆盖
    CHECK_EQ(std::filesystem::file_size(dbFile), static_cast<std::uintmax_t>(8192));
}

TEST_CASE(schema, operations_require_open_store) {
    LibraryStore store;
    std::string error = "sentinel";
    CHECK_FALSE(store.isOpen());
    CHECK_EQ(store.schemaVersion(), -1);

    error.clear();
    CHECK_FALSE(store.touchFolder(L"D:\\x", L"", 1, &error).has_value());
    CHECK(!error.empty());
    error.clear();
    CHECK_EQ(store.listFavorites(&error).size(), static_cast<std::size_t>(0));
    CHECK(!error.empty());
    error.clear();
    CHECK_EQ(store.listRecent(kDefaultMaxRecent, &error).size(), static_cast<std::size_t>(0));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.findFolderById(1, &error).has_value());
    CHECK(!error.empty());
    error.clear();
    CHECK_EQ(store.loadSettings(&error).theme, std::string("system"));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.setSetting("a", "1", &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.addFavorite(1, 1, &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.putBrowseState(1, BrowseStateRecord{}, nullptr, &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.clearHistory(1, nullptr, &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.relinkFolder(1, L"D:\\y", L"", &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.setMaxRecent(3, &error));
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.markVisit(1, 1, 0, 0, true, nullptr, &error));
    CHECK(!error.empty());

    // open 空路径失败且 error 明确；成功后 close 再操作仍然报错
    error.clear();
    CHECK_FALSE(store.open(L"", &error));
    CHECK(!error.empty());
    CHECK_FALSE(store.isOpen());

    TempDir dir("openreq");
    error.clear();
    REQUIRE(store.open(dir.dbPath(), &error));
    CHECK(store.isOpen());
    store.close();
    error.clear();
    CHECK_FALSE(store.touchFolder(L"D:\\x", L"", 1, &error).has_value());
    CHECK(!error.empty());
}
