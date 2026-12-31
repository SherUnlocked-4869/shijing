// 拾景 · StorageTests：folder / touchFolder / 最近访问。
#include "TestSupport.h"

#include <string>
#include <vector>

using namespace shijing::storage;
using namespace shijing::test;

TEST_CASE(folders, touch_creates_and_dedupes_same_path) {
    TempDir dir("folders_touch");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const auto first = store.touchFolder(L"D:\\Photos\\Trip", L"vol:1:dirA", 1000, &error);
    REQUIRE(first.has_value());
    CHECK(error.empty());
    const std::int64_t id = first->id;
    CHECK(id > 0);
    CHECK_EQ(first->path, std::wstring(L"D:\\Photos\\Trip"));  // 显示路径保留原大小写
    CHECK_EQ(first->pathKey, std::wstring(L"d:\\photos\\trip"));
    CHECK_EQ(first->volumeFileKey, std::wstring(L"vol:1:dirA"));
    CHECK(first->hasLastVisit);
    CHECK_EQ(first->lastVisitMs, static_cast<std::int64_t>(1000));
    CHECK_FALSE(first->hasLastKnownCount);
    CHECK_EQ(first->lastKnownCount, static_cast<std::int64_t>(0));
    CHECK_FALSE(first->favorite);
    CHECK_FALSE(first->pinned);
    CHECK_EQ(first->sortRank, static_cast<std::int64_t>(0));
    CHECK_EQ(first->addedMs, static_cast<std::int64_t>(0));
    CHECK_EQ(first->alias, std::wstring());

    // 同路径的不同写法（大小写/斜杠/尾随分隔符）不产生新行；display_path 按传入原样更新
    const auto second = store.touchFolder(L"d:/photos/TRIP/", L"vol:1:dirA", 2000, &error);
    REQUIRE(second.has_value());
    CHECK_EQ(second->id, id);
    CHECK_EQ(second->path, std::wstring(L"d:/photos/TRIP/"));
    CHECK_EQ(second->pathKey, std::wstring(L"d:\\photos\\trip"));
    CHECK_EQ(second->lastVisitMs, static_cast<std::int64_t>(2000));
    CHECK_EQ(store.listRecent(20, &error).size(), static_cast<std::size_t>(1));
    CHECK(error.empty());

    // identityKey 为空 = 本次未取得卷身份：已有目录保留原卷键（显式清除用 relinkFolder）；
    // last_visit_ms 无条件更新为传入的 nowMs
    const auto third = store.touchFolder(L"D:\\Photos\\Trip\\", L"", 1500, &error);
    REQUIRE(third.has_value());
    CHECK(error.empty());
    CHECK_EQ(third->id, id);
    CHECK_EQ(third->volumeFileKey, std::wstring(L"vol:1:dirA"));
    CHECK_EQ(third->lastVisitMs, static_cast<std::int64_t>(1500));
    CHECK_EQ(third->path, std::wstring(L"D:\\Photos\\Trip\\"));

    RawDb raw(dir.file(L"library.db"));
    REQUIRE(raw.ok());
    CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(1));
    CHECK_EQ(raw.queryText("SELECT path_key FROM folder WHERE id = " + std::to_string(id)),
             std::optional<std::string>("d:\\photos\\trip"));
    CHECK_EQ(raw.queryText("SELECT display_path FROM folder WHERE id = " + std::to_string(id)),
             std::optional<std::string>("D:\\Photos\\Trip\\"));
    CHECK_EQ(raw.queryText("SELECT volume_file_key FROM folder WHERE id = " + std::to_string(id)),
             std::optional<std::string>("vol:1:dirA"));
}

TEST_CASE(folders, touch_dedupes_by_volume_key_when_path_moves) {
    TempDir dir("folders_volume");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const auto first = store.touchFolder(L"E:\\Old\\Photos", L"vol:9:dir", 100, &error);
    REQUIRE(first.has_value());
    // 同一卷内身份、换了盘符/路径（移动硬盘挂载点变化）：沿用同一目录 ID
    const auto moved = store.touchFolder(L"F:\\New\\Photos", L"vol:9:dir", 200, &error);
    REQUIRE(moved.has_value());
    CHECK(error.empty());
    CHECK_EQ(moved->id, first->id);
    CHECK_EQ(moved->path, std::wstring(L"F:\\New\\Photos"));
    CHECK_EQ(moved->pathKey, std::wstring(L"f:\\new\\photos"));
    CHECK_EQ(moved->volumeFileKey, std::wstring(L"vol:9:dir"));
    CHECK_EQ(moved->lastVisitMs, static_cast<std::int64_t>(200));

    CHECK_FALSE(store.findFolderByPath(L"E:\\Old\\Photos", &error).has_value());
    CHECK(error.empty());
    const auto byPath = store.findFolderByPath(L"F:\\New\\Photos", &error);
    REQUIRE(byPath.has_value());
    CHECK_EQ(byPath->id, first->id);
    const auto byVolume = store.findFolderByVolumeKey(L"vol:9:dir", &error);
    REQUIRE(byVolume.has_value());
    CHECK_EQ(byVolume->id, first->id);

    RawDb raw(dir.file(L"library.db"));
    REQUIRE(raw.ok());
    CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(1));
}

TEST_CASE(folders, touch_same_path_with_new_identity_keeps_folder) {
    TempDir dir("folders_identity");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const auto first = store.touchFolder(L"D:\\Photos\\Trip", L"vol:old", 100, &error);
    REQUIRE(first.has_value());
    // 同一路径、不同卷身份（盘换了/重格式化）：保留目录 ID，更新卷键，不产生重复行
    const auto second = store.touchFolder(L"D:\\Photos\\Trip", L"vol:new", 200, &error);
    REQUIRE(second.has_value());
    CHECK_EQ(second->id, first->id);
    CHECK_EQ(second->volumeFileKey, std::wstring(L"vol:new"));
    CHECK_FALSE(store.findFolderByVolumeKey(L"vol:old", &error).has_value());
    CHECK(error.empty());
    CHECK(store.findFolderByVolumeKey(L"vol:new", &error).has_value());

    // 无卷身份（NULL）：同一路径仍去重；多个不同路径的 NULL 卷键互不冲突
    const auto a1 = store.touchFolder(L"D:\\NoId\\A", L"", 300, &error);
    REQUIRE(a1.has_value());
    const auto a2 = store.touchFolder(L"D:\\NoId\\A", L"", 400, &error);
    REQUIRE(a2.has_value());
    CHECK_EQ(a2->id, a1->id);
    const auto b = store.touchFolder(L"D:\\NoId\\B", L"", 500, &error);
    REQUIRE(b.has_value());
    CHECK(b->id != a1->id);
    CHECK(b->volumeFileKey.empty());

    RawDb raw(dir.file(L"library.db"));
    REQUIRE(raw.ok());
    CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(3));
    CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM folder WHERE volume_file_key IS NULL"), std::optional<std::int64_t>(2));
}

TEST_CASE(folders, touch_conflict_between_path_and_volume_reports_error) {
    TempDir dir("folders_conflict");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const auto a = store.touchFolder(L"D:\\DiskA\\Photos", L"vol:A", 100, &error);
    REQUIRE(a.has_value());
    const auto b = store.touchFolder(L"D:\\DiskB\\Photos", L"vol:B", 200, &error);
    REQUIRE(b.has_value());
    CHECK(a->id != b->id);

    // 路径命中 B 的记录、卷身份命中 A 的记录：不能静默合并，返回错误且两边都不改动
    error = "sentinel";
    const auto conflict = store.touchFolder(L"D:\\DiskB\\Photos", L"vol:A", 300, &error);
    CHECK_FALSE(conflict.has_value());
    CHECK(!error.empty());
    CHECK(error.find("conflict") != std::string::npos || error.find("merge") != std::string::npos);

    const auto aAfter = store.findFolderById(a->id, &error);
    REQUIRE(aAfter.has_value());
    CHECK_EQ(aAfter->path, std::wstring(L"D:\\DiskA\\Photos"));
    CHECK_EQ(aAfter->volumeFileKey, std::wstring(L"vol:A"));
    CHECK_EQ(aAfter->lastVisitMs, static_cast<std::int64_t>(100));
    const auto bAfter = store.findFolderById(b->id, &error);
    REQUIRE(bAfter.has_value());
    CHECK_EQ(bAfter->path, std::wstring(L"D:\\DiskB\\Photos"));
    CHECK_EQ(bAfter->volumeFileKey, std::wstring(L"vol:B"));
    CHECK_EQ(bAfter->lastVisitMs, static_cast<std::int64_t>(200));

    RawDb raw(dir.file(L"library.db"));
    REQUIRE(raw.ok());
    CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(2));
}

TEST_CASE(folders, touch_rejects_empty_or_dot_path) {
    TempDir dir("folders_empty");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    error = "sentinel";
    CHECK_FALSE(store.touchFolder(L"", L"", 1, &error).has_value());
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.touchFolder(L".", L"", 1, &error).has_value());
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.touchFolder(L".\\", L"", 1, &error).has_value());
    CHECK(!error.empty());

    RawDb raw(dir.file(L"library.db"));
    REQUIRE(raw.ok());
    CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(0));
}

TEST_CASE(folders, find_folder_lookup_rules) {
    TempDir dir("folders_lookup");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const auto created = store.touchFolder(L"D:\\图库\\Trip", L"vol:lookup", 10, &error);
    REQUIRE(created.has_value());
    const std::int64_t id = created->id;

    const auto byId = store.findFolderById(id, &error);
    REQUIRE(byId.has_value());
    CHECK_EQ(byId->id, id);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderById(999999, &error).has_value());
    CHECK(error.empty());

    // 按键规范化查找：大小写/斜杠/尾随分隔符/中间 "." 均可
    for (const wchar_t* variant : {L"d:/图库/TRIP/", L"D:\\图库\\Trip\\.", L"D:\\图库\\trip"}) {
        const auto found = store.findFolderByPath(variant, &error);
        REQUIRE(found.has_value());
        CHECK_EQ(found->id, id);
        CHECK_EQ(found->path, std::wstring(L"D:\\图库\\Trip"));  // 显示路径不被查找改写
        CHECK(error.empty());
    }
    CHECK_FALSE(store.findFolderByPath(L"", &error).has_value());
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderByPath(L"D:\\nope", &error).has_value());
    CHECK(error.empty());

    const auto byVolume = store.findFolderByVolumeKey(L"vol:lookup", &error);
    REQUIRE(byVolume.has_value());
    CHECK_EQ(byVolume->id, id);
    // volume_file_key 是不透明身份串：区分大小写，原样比较
    CHECK_FALSE(store.findFolderByVolumeKey(L"VOL:LOOKUP", &error).has_value());
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderByVolumeKey(L"", &error).has_value());
    CHECK(error.empty());

    // 关闭后查找：nullopt + 非空 error
    store.close();
    error.clear();
    CHECK_FALSE(store.findFolderByPath(L"D:\\图库\\Trip", &error).has_value());
    CHECK(!error.empty());
    error.clear();
    CHECK_FALSE(store.findFolderByVolumeKey(L"vol:lookup", &error).has_value());
    CHECK(!error.empty());
}

TEST_CASE(folders, folder_count_validation_and_persistence) {
    TempDir dir("folders_count");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t id = TOUCH(store, L"D:\\Count\\A", L"", 100);
    REQUIRE(id > 0);

    REQUIRE(store.setFolderCount(id, 42, &error));
    CHECK(error.empty());
    auto record = store.findFolderById(id, &error);
    REQUIRE(record.has_value());
    CHECK(record->hasLastKnownCount);
    CHECK_EQ(record->lastKnownCount, static_cast<std::int64_t>(42));

    REQUIRE(store.setFolderCount(id, 0, &error));  // 0 是有效统计值，不同于 NULL（离线）
    record = store.findFolderById(id, &error);
    REQUIRE(record.has_value());
    CHECK(record->hasLastKnownCount);
    CHECK_EQ(record->lastKnownCount, static_cast<std::int64_t>(0));

    error = "sentinel";
    CHECK_FALSE(store.setFolderCount(id, -1, &error));
    CHECK(!error.empty());
    CHECK_EQ(store.findFolderById(id, &error)->lastKnownCount, static_cast<std::int64_t>(0));
    error = "sentinel";
    CHECK_FALSE(store.setFolderCount(999999, 5, &error));
    CHECK(!error.empty());

    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    record = store.findFolderById(id, &error);
    REQUIRE(record.has_value());
    CHECK(record->hasLastKnownCount);
    CHECK_EQ(record->lastKnownCount, static_cast<std::int64_t>(0));
}

TEST_CASE(folders, list_recent_filters_orders_and_limits) {
    TempDir dir("folders_recent");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const std::int64_t a = TOUCH(store, L"D:\\Recent\\A", L"", 100);
    const std::int64_t b = TOUCH(store, L"D:\\Recent\\B", L"", 300);
    const std::int64_t c = TOUCH(store, L"D:\\Recent\\C", L"", 200);
    const std::int64_t d = TOUCH(store, L"D:\\Recent\\D", L"", 300);  // 与 B 同毫秒，id 更大 → 排在 B 前
    REQUIRE(a > 0 && b > 0 && c > 0 && d > 0);

    // 最近优先；同毫秒按 id 降序（后创建者在前）
    CHECK_EQ(recentIds(store, 20, &error), (std::vector<std::int64_t>{d, b, c, a}));
    CHECK(error.empty());

    // 收藏不出现在最近访问
    REQUIRE(store.addFavorite(c, 400, &error));
    CHECK_EQ(recentIds(store, 20, &error), (std::vector<std::int64_t>{d, b, a}));

    // limit 生效；0 / 负数返回空
    CHECK_EQ(recentIds(store, 2, &error), (std::vector<std::int64_t>{d, b}));
    CHECK_EQ(recentIds(store, 1, &error), (std::vector<std::int64_t>{d}));
    CHECK_EQ(recentIds(store, 0, &error).size(), static_cast<std::size_t>(0));
    CHECK_EQ(recentIds(store, -5, &error).size(), static_cast<std::size_t>(0));
    CHECK(error.empty());

    const auto recent = store.listRecent(20, &error);
    REQUIRE_EQ(recent.size(), static_cast<std::size_t>(3));
    CHECK_FALSE(recent[0].favorite);
    CHECK(recent[0].hasLastVisit);
    CHECK_EQ(recent[0].lastVisitMs, static_cast<std::int64_t>(300));

    // last_visit_ms 为 NULL 的目录不出现在最近访问（用户_version 等无关；这里直接改夹具）
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        REQUIRE(raw.exec("UPDATE folder SET last_visit_ms = NULL WHERE id = " + std::to_string(d)));
    }
    CHECK_EQ(recentIds(store, 20, &error), (std::vector<std::int64_t>{b, a}));

    // 新目录按访问时间插入正确位置
    const std::int64_t e = TOUCH(store, L"D:\\Recent\\E", L"", 150);
    CHECK_EQ(recentIds(store, 20, &error), (std::vector<std::int64_t>{b, e, a}));

    // 收藏被取消后进入最近访问（保留 last_visit_ms）
    REQUIRE(store.removeFavorite(c, &error));
    CHECK_EQ(recentIds(store, 20, &error), (std::vector<std::int64_t>{b, c, e, a}));
}
