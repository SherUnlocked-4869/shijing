// 拾景 · StorageTests：browse_state（读写往返、NULL 语义、changed_ms 新旧规则、校验）。
#include "TestSupport.h"

#include <limits>
#include <string>

using namespace shijing::storage;
using namespace shijing::test;

TEST_CASE(browse_state, round_trip_full_and_nulls) {
    TempDir dir("browse_roundtrip");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t id = TOUCH(store, L"D:\\Browse\\A", L"vol:ba", 100);
    REQUIRE(id > 0);

    // 尚无记录（以及目录不存在）：nullopt 且不是错误
    CHECK_FALSE(store.getBrowseState(id, &error).has_value());
    CHECK(error.empty());
    CHECK_FALSE(store.getBrowseState(999999, &error).has_value());
    CHECK(error.empty());

    BrowseStateRecord state;
    state.mode = L"grid";
    state.sortBy = L"modified";
    state.descending = true;
    state.currentFileKey = L"vol:file:abc";
    state.currentRel = L"子目录\\照片 1.jpg";
    state.hasLastIndex = true;
    state.lastIndex = 3;
    state.gridAnchorRel = L"子目录\\锚点.jpg";
    state.gridOffsetDip = 123.5;
    state.changedMs = 5000;
    bool written = false;
    REQUIRE(store.putBrowseState(id, state, &written, &error));
    CHECK(written);
    CHECK(error.empty());

    const auto full = store.getBrowseState(id, &error);
    REQUIRE(full.has_value());
    CHECK(error.empty());
    CHECK(sameBrowseState(*full, state));
    CHECK_EQ(full->mode, std::wstring(L"grid"));
    CHECK_EQ(full->sortBy, std::wstring(L"modified"));
    CHECK(full->descending);
    CHECK_EQ(full->currentFileKey, std::wstring(L"vol:file:abc"));
    CHECK_EQ(full->currentRel, std::wstring(L"子目录\\照片 1.jpg"));
    CHECK(full->hasLastIndex);
    CHECK_EQ(full->lastIndex, static_cast<std::int64_t>(3));
    CHECK_EQ(full->gridAnchorRel, std::wstring(L"子目录\\锚点.jpg"));
    CHECK_EQ(full->gridOffsetDip, 123.5);
    CHECK_EQ(full->changedMs, static_cast<std::int64_t>(5000));

    // 最小状态：空文本写成 NULL，last_index 缺失写成 NULL，offset 默认为 0
    BrowseStateRecord minimal;
    minimal.changedMs = 6000;
    written = false;
    REQUIRE(store.putBrowseState(id, minimal, &written, &error));
    CHECK(written);
    const auto afterMinimal = store.getBrowseState(id, &error);
    REQUIRE(afterMinimal.has_value());
    CHECK(sameBrowseState(*afterMinimal, minimal));
    CHECK_EQ(afterMinimal->mode, std::wstring(L"single"));
    CHECK_EQ(afterMinimal->sortBy, std::wstring(L"name"));
    CHECK_FALSE(afterMinimal->descending);
    CHECK(afterMinimal->currentFileKey.empty());
    CHECK(afterMinimal->currentRel.empty());
    CHECK_FALSE(afterMinimal->hasLastIndex);
    CHECK(afterMinimal->gridAnchorRel.empty());
    CHECK_EQ(afterMinimal->gridOffsetDip, 0.0);
    CHECK_EQ(afterMinimal->changedMs, static_cast<std::int64_t>(6000));

    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.queryInt("SELECT current_file_key IS NULL FROM browse_state WHERE folder_id = " + std::to_string(id)),
                 std::optional<std::int64_t>(1));
        CHECK_EQ(raw.queryInt("SELECT current_rel IS NULL FROM browse_state WHERE folder_id = " + std::to_string(id)),
                 std::optional<std::int64_t>(1));
        CHECK_EQ(raw.queryInt("SELECT last_index IS NULL FROM browse_state WHERE folder_id = " + std::to_string(id)),
                 std::optional<std::int64_t>(1));
        CHECK_EQ(raw.queryInt("SELECT grid_anchor_rel IS NULL FROM browse_state WHERE folder_id = " + std::to_string(id)),
                 std::optional<std::int64_t>(1));
        CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(1));
    }

    // 写入空字符串也应得到 NULL（不是空 TEXT）
    BrowseStateRecord emptyTexts;
    emptyTexts.currentFileKey = L"";
    emptyTexts.currentRel = L"";
    emptyTexts.gridAnchorRel = L"";
    emptyTexts.changedMs = 7000;
    REQUIRE(store.putBrowseState(id, emptyTexts, &written, &error));
    CHECK(written);
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.queryInt("SELECT (current_file_key IS NULL) + (current_rel IS NULL) + (grid_anchor_rel IS NULL) FROM browse_state WHERE folder_id = " +
                              std::to_string(id)),
                 std::optional<std::int64_t>(3));
    }

    // 重开连接仍保持
    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    const auto persisted = store.getBrowseState(id, &error);
    REQUIRE(persisted.has_value());
    CHECK(sameBrowseState(*persisted, emptyTexts));
}

TEST_CASE(browse_state, validation_rejects_bad_values) {
    TempDir dir("browse_validation");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t id = TOUCH(store, L"D:\\Browse\\Validate", L"", 100);
    REQUIRE(id > 0);

    auto expectRejected = [&](const BrowseStateRecord& state, bool hasIndex, std::int64_t index) {
        (void)hasIndex;
        (void)index;
        error = "sentinel";
        bool written = true;
        const bool ok = store.putBrowseState(id, state, &written, &error);
        CHECK_FALSE(ok);
        CHECK(!error.empty());
        CHECK_FALSE(written);
        error.clear();
        CHECK_FALSE(store.getBrowseState(id, &error).has_value());  // 没有写入任何状态
        CHECK(error.empty());
    };

    {
        BrowseStateRecord state;
        state.mode = L"mosaic";
        state.changedMs = 1;
        expectRejected(state, false, 0);
    }
    {
        BrowseStateRecord state;
        state.mode = L"Grid";  // 大小写敏感：CHECK 只允许 'single' / 'grid'
        state.changedMs = 1;
        expectRejected(state, false, 0);
    }
    {
        BrowseStateRecord state;
        state.sortBy = L"date";
        state.changedMs = 1;
        expectRejected(state, false, 0);
    }
    {
        BrowseStateRecord state;
        state.sortBy = L"Name";
        state.changedMs = 1;
        expectRejected(state, false, 0);
    }
    {
        BrowseStateRecord state;
        state.hasLastIndex = true;
        state.lastIndex = -1;
        state.changedMs = 1;
        expectRejected(state, true, -1);
    }
    {
        BrowseStateRecord state;
        state.gridOffsetDip = std::numeric_limits<double>::quiet_NaN();
        state.changedMs = 1;
        expectRejected(state, false, 0);
    }
    {
        BrowseStateRecord state;
        state.gridOffsetDip = std::numeric_limits<double>::infinity();
        state.changedMs = 1;
        expectRejected(state, false, 0);
    }

    // 不存在的目录：false + error
    error = "sentinel";
    bool written = true;
    BrowseStateRecord valid;
    valid.changedMs = 2;
    CHECK_FALSE(store.putBrowseState(999999, valid, &written, &error));
    CHECK(!error.empty());
    CHECK_FALSE(written);

    // 边界值合法：lastIndex=0、负 offset、grid/size/descending
    BrowseStateRecord edge;
    edge.mode = L"grid";
    edge.sortBy = L"size";
    edge.descending = true;
    edge.hasLastIndex = true;
    edge.lastIndex = 0;
    edge.gridOffsetDip = -12.5;
    edge.changedMs = 300;
    error.clear();
    written = false;
    REQUIRE(store.putBrowseState(id, edge, &written, &error));
    CHECK(written);
    CHECK(error.empty());
    const auto got = store.getBrowseState(id, &error);
    REQUIRE(got.has_value());
    CHECK(sameBrowseState(*got, edge));
    CHECK_EQ(got->gridOffsetDip, -12.5);
}

TEST_CASE(browse_state, stale_writes_are_ignored_newer_and_equal_accepted) {
    TempDir dir("browse_changed_ms");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t id = TOUCH(store, L"D:\\Browse\\Changed", L"", 100);
    const std::int64_t other = TOUCH(store, L"D:\\Browse\\ChangedOther", L"", 100);
    REQUIRE(id > 0 && other > 0);

    auto state = [](std::int64_t changedMs, const wchar_t* rel, std::int64_t lastIndex) {
        BrowseStateRecord s;
        s.changedMs = changedMs;
        s.currentRel = rel;
        s.hasLastIndex = true;
        s.lastIndex = lastIndex;
        return s;
    };

    bool written = false;
    REQUIRE(store.putBrowseState(id, state(1000, L"first", 0), &written, &error));
    CHECK(written);

    // 严格更旧：成功返回但不覆盖，*written=false，不是错误
    error = "sentinel";
    written = true;
    REQUIRE(store.putBrowseState(id, state(900, L"stale", 9), &written, &error));
    CHECK_FALSE(written);
    CHECK(error.empty());
    auto got = store.getBrowseState(id, &error);
    REQUIRE(got.has_value());
    CHECK_EQ(got->currentRel, std::wstring(L"first"));
    CHECK_EQ(got->changedMs, static_cast<std::int64_t>(1000));
    CHECK_EQ(got->lastIndex, static_cast<std::int64_t>(0));

    // 相同毫秒：>= 规则保留，后一次成功调用生效
    error.clear();
    written = false;
    REQUIRE(store.putBrowseState(id, state(1000, L"equal", 1), &written, &error));
    CHECK(written);
    got = store.getBrowseState(id, &error);
    REQUIRE(got.has_value());
    CHECK_EQ(got->currentRel, std::wstring(L"equal"));
    CHECK_EQ(got->lastIndex, static_cast<std::int64_t>(1));

    // 更新：覆盖
    error.clear();
    written = false;
    REQUIRE(store.putBrowseState(id, state(1001, L"newer", 2), &written, &error));
    CHECK(written);
    got = store.getBrowseState(id, &error);
    REQUIRE(got.has_value());
    CHECK_EQ(got->currentRel, std::wstring(L"newer"));
    CHECK_EQ(got->changedMs, static_cast<std::int64_t>(1001));

    // 再次旧写：不覆盖
    error = "sentinel";
    written = true;
    REQUIRE(store.putBrowseState(id, state(1000, L"older-again", 3), &written, &error));
    CHECK_FALSE(written);
    CHECK(error.empty());
    got = store.getBrowseState(id, &error);
    REQUIRE(got.has_value());
    CHECK_EQ(got->currentRel, std::wstring(L"newer"));
    CHECK_EQ(got->lastIndex, static_cast<std::int64_t>(2));

    // 重开连接仍保持
    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    got = store.getBrowseState(id, &error);
    REQUIRE(got.has_value());
    CHECK_EQ(got->currentRel, std::wstring(L"newer"));
    CHECK_EQ(got->changedMs, static_cast<std::int64_t>(1001));

    // 另一个目录独立：首次插入总是生效（即使时间戳更大），随后旧写无效
    written = false;
    REQUIRE(store.putBrowseState(other, state(5000, L"other-first", 0), &written, &error));
    CHECK(written);
    written = true;
    REQUIRE(store.putBrowseState(other, state(100, L"other-old", 0), &written, &error));
    CHECK_FALSE(written);
    got = store.getBrowseState(other, &error);
    REQUIRE(got.has_value());
    CHECK_EQ(got->currentRel, std::wstring(L"other-first"));

    // 大时间戳（微软纪元毫秒的 int64 量级）
    const std::int64_t big = 1'800'000'000'000LL;
    REQUIRE(store.putBrowseState(other, state(big, L"big", 5), &written, &error));
    CHECK(written);
    written = true;
    REQUIRE(store.putBrowseState(other, state(big - 1, L"big-old", 5), &written, &error));
    CHECK_FALSE(written);
    got = store.getBrowseState(other, &error);
    REQUIRE(got.has_value());
    CHECK_EQ(got->changedMs, big);
    CHECK_EQ(id, static_cast<std::int64_t>(id));  // 保持 id 使用（无实质检查）
}

TEST_CASE(browse_state, unicode_and_sql_special_text_round_trip) {
    TempDir dir("browse_unicode");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t id = TOUCH(store, L"D:\\Browse\\特殊 'path'; --", L"", 100);

    BrowseStateRecord state;
    state.mode = L"grid";
    state.sortBy = L"name";
    state.currentFileKey = L"id:'x'-- 🖼️";
    state.currentRel = L"子目录 'quote' ; -- 🖼️\\图 1.jpg";
    state.hasLastIndex = true;
    state.lastIndex = 2;
    state.gridAnchorRel = L"锚点 \\ 网格 'y'";
    state.gridOffsetDip = -0.25;
    state.changedMs = 1;
    bool written = false;
    REQUIRE(store.putBrowseState(id, state, &written, &error));
    CHECK(written);
    CHECK(error.empty());

    const auto got = store.getBrowseState(id, &error);
    REQUIRE(got.has_value());
    CHECK(error.empty());
    CHECK(sameBrowseState(*got, state));
    CHECK_EQ(got->currentRel, state.currentRel);
    CHECK_EQ(got->currentFileKey, state.currentFileKey);
    CHECK_EQ(got->gridAnchorRel, state.gridAnchorRel);

    // 参数化没有把文本当成 SQL 执行：表与目录仍在
    const auto folder = store.findFolderById(id, &error);
    REQUIRE(folder.has_value());
    CHECK_EQ(folder->path, std::wstring(L"D:\\Browse\\特殊 'path'; --"));
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(1));
    }
}
