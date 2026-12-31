// 拾景 · StorageTests：relinkFolder（保留 ID/收藏/进度；冲突报错不合并）。
#include "TestSupport.h"

#include <string>
#include <vector>

using namespace shijing::storage;
using namespace shijing::test;

TEST_CASE(relink, relink_preserves_id_favorite_and_progress) {
    TempDir dir("relink_preserve");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const std::int64_t idA = TOUCH(store, L"D:\\Disk1\\相册", L"vol:disk1:dir", 100);
    REQUIRE(store.addFavorite(idA, 110, &error));
    REQUIRE(store.setFavoriteAlias(idA, L"旅行 相册", &error));
    REQUIRE(store.setFolderCount(idA, 12, &error));
    BrowseStateRecord stateA;
    stateA.mode = L"grid";
    stateA.sortBy = L"size";
    stateA.descending = true;
    stateA.currentRel = L"子目录\\图 1.jpg";
    stateA.hasLastIndex = true;
    stateA.lastIndex = 4;
    stateA.gridAnchorRel = L"锚点\\图 0.jpg";
    stateA.gridOffsetDip = 20.5;
    stateA.changedMs = 115;
    bool written = false;
    REQUIRE(store.putBrowseState(idA, stateA, &written, &error));
    CHECK(written);
    bool recorded = false;
    REQUIRE(store.markVisit(idA, 120, 0, 0, true, &recorded, &error));
    CHECK(recorded);

    // 第二个收藏，用来验证重关联不改动收藏排序
    const std::int64_t idOther = TOUCH(store, L"D:\\Disk1\\Other", L"vol:other", 130);
    REQUIRE(store.addFavorite(idOther, 140, &error));
    REQUIRE(store.reorderFavorites({idOther, idA}, &error));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idOther, idA}));

    // 模拟移动硬盘换盘符并改名
    error = "sentinel";
    REQUIRE(store.relinkFolder(idA, L"E:\\New Disk\\相册 改名", L"vol:disk2:dir", &error));
    CHECK(error.empty());

    auto record = store.findFolderById(idA, &error);
    REQUIRE(record.has_value());
    CHECK_EQ(record->id, idA);  // 目录 ID 不变（收藏/进度/启动指针的关联键）
    CHECK_EQ(record->path, std::wstring(L"E:\\New Disk\\相册 改名"));
    CHECK_EQ(record->pathKey, std::wstring(L"e:\\new disk\\相册 改名"));
    CHECK_EQ(record->volumeFileKey, std::wstring(L"vol:disk2:dir"));
    CHECK(record->favorite);
    CHECK_EQ(record->alias, std::wstring(L"旅行 相册"));
    CHECK_FALSE(record->pinned);
    CHECK_EQ(record->sortRank, static_cast<std::int64_t>(1));
    CHECK_EQ(record->addedMs, static_cast<std::int64_t>(110));
    CHECK(record->hasLastKnownCount);
    CHECK_EQ(record->lastKnownCount, static_cast<std::int64_t>(12));
    CHECK(record->hasLastVisit);
    CHECK_EQ(record->lastVisitMs, static_cast<std::int64_t>(120));

    const auto state = store.getBrowseState(idA, &error);
    REQUIRE(state.has_value());
    CHECK(sameBrowseState(*state, stateA));

    // 旧路径/旧卷键不再命中；新路径/新卷键命中同一目录
    CHECK_FALSE(store.findFolderByPath(L"D:\\Disk1\\相册", &error).has_value());
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderByVolumeKey(L"vol:disk1:dir", &error).has_value());
    CHECK(error.empty());
    const auto byNewPath = store.findFolderByPath(L"e:/new disk/相册 改名/", &error);
    REQUIRE(byNewPath.has_value());
    CHECK_EQ(byNewPath->id, idA);
    const auto byNewVolume = store.findFolderByVolumeKey(L"vol:disk2:dir", &error);
    REQUIRE(byNewVolume.has_value());
    CHECK_EQ(byNewVolume->id, idA);
    CHECK(error.empty());

    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idOther, idA}));
    CHECK_EQ(recentIds(store, 20, &error).size(), static_cast<std::size_t>(0));  // 两个都是收藏

    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(2));
        CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(2));
        CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(1));
    }

    // 重开连接仍保留
    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    record = store.findFolderById(idA, &error);
    REQUIRE(record.has_value());
    CHECK_EQ(record->path, std::wstring(L"E:\\New Disk\\相册 改名"));
    CHECK(record->favorite);
    CHECK_EQ(record->alias, std::wstring(L"旅行 相册"));
    const auto stateAfterReopen = store.getBrowseState(idA, &error);
    REQUIRE(stateAfterReopen.has_value());
    CHECK(sameBrowseState(*stateAfterReopen, stateA));
}

TEST_CASE(relink, conflicts_are_rejected_without_merge) {
    TempDir dir("relink_conflict");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t idA = TOUCH(store, L"D:\\Relink\\P1", L"vol:k1", 100);
    const std::int64_t idB = TOUCH(store, L"D:\\Relink\\P2", L"vol:k2", 200);
    REQUIRE(store.addFavorite(idA, 101, &error));
    REQUIRE(store.addFavorite(idB, 201, &error));
    REQUIRE(store.setFavoriteAlias(idA, L"别名 A", &error));
    REQUIRE(store.setFavoriteAlias(idB, L"别名 B", &error));
    BrowseStateRecord stateA;
    stateA.currentRel = L"a.jpg";
    stateA.changedMs = 102;
    BrowseStateRecord stateB;
    stateB.currentRel = L"b.jpg";
    stateB.changedMs = 202;
    bool written = false;
    REQUIRE(store.putBrowseState(idA, stateA, &written, &error));
    CHECK(written);
    REQUIRE(store.putBrowseState(idB, stateB, &written, &error));
    CHECK(written);

    auto verifyUnchanged = [&]() {
        const auto a = store.findFolderById(idA, &error);
        REQUIRE(a.has_value());
        CHECK_EQ(a->path, std::wstring(L"D:\\Relink\\P1"));
        CHECK_EQ(a->pathKey, std::wstring(L"d:\\relink\\p1"));
        CHECK_EQ(a->volumeFileKey, std::wstring(L"vol:k1"));
        CHECK(a->favorite);
        CHECK_EQ(a->alias, std::wstring(L"别名 A"));
        const auto b = store.findFolderById(idB, &error);
        REQUIRE(b.has_value());
        CHECK_EQ(b->path, std::wstring(L"D:\\Relink\\P2"));
        CHECK_EQ(b->pathKey, std::wstring(L"d:\\relink\\p2"));
        CHECK_EQ(b->volumeFileKey, std::wstring(L"vol:k2"));
        CHECK(b->favorite);
        CHECK_EQ(b->alias, std::wstring(L"别名 B"));
        const auto sa = store.getBrowseState(idA, &error);
        REQUIRE(sa.has_value());
        CHECK(sameBrowseState(*sa, stateA));
        const auto sb = store.getBrowseState(idB, &error);
        REQUIRE(sb.has_value());
        CHECK(sameBrowseState(*sb, stateB));
        CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idA, idB}));
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(2));
        CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(2));
        CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(2));
    };

    // 1) 新路径与 B 冲突（卷键不冲突）
    error = "sentinel";
    CHECK_FALSE(store.relinkFolder(idA, L"D:\\Relink\\P2", L"vol:k3", &error));
    CHECK(!error.empty());
    CHECK(error.find("conflict") != std::string::npos);
    CHECK(error.find(std::to_string(idB)) != std::string::npos);
    verifyUnchanged();

    // 2) 新卷键与 B 冲突（路径不冲突）
    error = "sentinel";
    CHECK_FALSE(store.relinkFolder(idA, L"D:\\Relink\\P3", L"vol:k2", &error));
    CHECK(!error.empty());
    CHECK(error.find("conflict") != std::string::npos);
    verifyUnchanged();

    // 3) 路径与卷键都与 B 冲突
    error = "sentinel";
    CHECK_FALSE(store.relinkFolder(idA, L"D:\\Relink\\P2", L"vol:k2", &error));
    CHECK(!error.empty());
    verifyUnchanged();

    // 4) 路径是 A 自己的，但卷键是 B 的
    error = "sentinel";
    CHECK_FALSE(store.relinkFolder(idA, L"D:\\Relink\\P1", L"vol:k2", &error));
    CHECK(!error.empty());
    verifyUnchanged();

    // 5) 把 B 重关联到 A 的路径/卷键
    error = "sentinel";
    CHECK_FALSE(store.relinkFolder(idB, L"D:\\Relink\\P1", L"vol:k1", &error));
    CHECK(!error.empty());
    verifyUnchanged();

    // 6) 目标不存在的目录 ID
    error = "sentinel";
    CHECK_FALSE(store.relinkFolder(999999, L"D:\\Relink\\Gone", L"", &error));
    CHECK(!error.empty());
    verifyUnchanged();

    // 7) 重关联到自身的当前路径/卷键：成功空操作
    error = "sentinel";
    REQUIRE(store.relinkFolder(idA, L"D:\\Relink\\P1", L"vol:k1", &error));
    CHECK(error.empty());
    verifyUnchanged();
}

TEST_CASE(relink, clearing_volume_key_and_dedupe_afterwards) {
    TempDir dir("relink_dedupe");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t idA = TOUCH(store, L"D:\\Relink\\DedupeA", L"vol:k1", 100);
    REQUIRE(store.addFavorite(idA, 101, &error));
    BrowseStateRecord stateA;
    stateA.currentRel = L"a.jpg";
    stateA.changedMs = 102;
    bool written = false;
    REQUIRE(store.putBrowseState(idA, stateA, &written, &error));
    CHECK(written);
    const std::int64_t idB = TOUCH(store, L"D:\\Relink\\DedupeB", L"", 200);

    // 空身份 = 清除卷键（存 NULL）；收藏、进度、ID 保留
    REQUIRE(store.relinkFolder(idA, L"D:\\Relink\\DedupeA3", L"", &error));
    CHECK(error.empty());
    auto recordA = store.findFolderById(idA, &error);
    REQUIRE(recordA.has_value());
    CHECK_EQ(recordA->path, std::wstring(L"D:\\Relink\\DedupeA3"));
    CHECK(recordA->volumeFileKey.empty());
    CHECK(recordA->favorite);
    CHECK_EQ(recordA->lastVisitMs, static_cast<std::int64_t>(100));
    const auto stateAfter = store.getBrowseState(idA, &error);
    REQUIRE(stateAfter.has_value());
    CHECK(sameBrowseState(*stateAfter, stateA));
    CHECK_FALSE(store.findFolderByVolumeKey(L"vol:k1", &error).has_value());
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderByPath(L"D:\\Relink\\DedupeA", &error).has_value());
    CHECK(error.empty());

    // 即使 B 的卷键为 NULL，路径与 A 的目标冲突仍报错（path_key 唯一）
    error = "sentinel";
    CHECK_FALSE(store.relinkFolder(idA, L"D:\\Relink\\DedupeB", L"", &error));
    CHECK(!error.empty());
    CHECK_EQ(store.findFolderById(idA, &error)->path, std::wstring(L"D:\\Relink\\DedupeA3"));

    // 旧卷键 k1 现已空闲：B 可以关联到新位置并占用它
    REQUIRE(store.relinkFolder(idB, L"D:\\Relink\\DedupeB4", L"vol:k1", &error));
    CHECK(error.empty());

    // 之后以 k1 在任何路径 touchFolder：按 volume_file_key 去重到 B，并更新其显示路径
    const auto touched = store.touchFolder(L"D:\\Relink\\DedupeB5", L"vol:k1", 300, &error);
    REQUIRE(touched.has_value());
    CHECK(error.empty());
    CHECK_EQ(touched->id, idB);
    CHECK_EQ(touched->path, std::wstring(L"D:\\Relink\\DedupeB5"));
    CHECK_EQ(touched->volumeFileKey, std::wstring(L"vol:k1"));

    // 旧路径 DedupeB 已空闲：新 touch 会创建新目录，而不是复用 A 或 B
    const auto fresh = store.touchFolder(L"D:\\Relink\\DedupeB", L"", 310, &error);
    REQUIRE(fresh.has_value());
    CHECK(fresh->id != idA);
    CHECK(fresh->id != idB);
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(3));
    }
}

TEST_CASE(relink, validation_and_normalization) {
    TempDir dir("relink_validation");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t idA = TOUCH(store, L"D:\\Relink\\V1", L"vol:v1", 100);
    REQUIRE(idA > 0);

    error = "sentinel";
    CHECK_FALSE(store.relinkFolder(idA, L"", L"", &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.relinkFolder(idA, L".", L"", &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.relinkFolder(999999, L"D:\\Relink\\VX", L"", &error));
    CHECK(!error.empty());
    auto record = store.findFolderById(idA, &error);
    REQUIRE(record.has_value());
    CHECK_EQ(record->path, std::wstring(L"D:\\Relink\\V1"));
    CHECK_EQ(record->volumeFileKey, std::wstring(L"vol:v1"));

    // 同一目录，仅大小写/斜杠/尾随分隔符不同：成功，display_path 按传入更新，path_key 规范化
    error = "sentinel";
    REQUIRE(store.relinkFolder(idA, L"d:/Relink/V1/", L"vol:v1", &error));
    CHECK(error.empty());
    record = store.findFolderById(idA, &error);
    REQUIRE(record.has_value());
    CHECK_EQ(record->path, std::wstring(L"d:/Relink/V1/"));
    CHECK_EQ(record->pathKey, std::wstring(L"d:\\relink\\v1"));
    CHECK_EQ(record->volumeFileKey, std::wstring(L"vol:v1"));
}
