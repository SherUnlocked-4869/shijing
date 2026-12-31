// 拾景 · StorageTests：favorite（收藏、别名、置顶、排序、取消收藏、原文件无关）。
#include "TestSupport.h"

#include <chrono>
#include <fstream>
#include <string>
#include <vector>

using namespace shijing::storage;
using namespace shijing::test;

TEST_CASE(favorites, add_is_idempotent_and_appends) {
    TempDir dir("favorites_add");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t a = TOUCH(store, L"D:\\Fav\\A", L"vol:a", 100);
    const std::int64_t b = TOUCH(store, L"D:\\Fav\\B", L"vol:b", 200);
    const std::int64_t c = TOUCH(store, L"D:\\Fav\\C", L"vol:c", 300);

    REQUIRE(store.addFavorite(a, 1000, &error));
    REQUIRE(store.addFavorite(b, 2000, &error));
    // 重复收藏：成功、不产生重复行、不改动已有字段
    REQUIRE(store.addFavorite(a, 9999, &error));
    REQUIRE(store.setFavoriteAlias(a, L"别名 A", &error));
    REQUIRE(store.addFavorite(a, 12345, &error));
    CHECK(error.empty());

    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{a, b}));
    auto favorites = store.listFavorites(&error);
    REQUIRE_EQ(favorites.size(), static_cast<std::size_t>(2));
    CHECK_EQ(favorites[0].id, a);
    CHECK_EQ(favorites[0].addedMs, static_cast<std::int64_t>(1000));
    CHECK_EQ(favorites[0].alias, std::wstring(L"别名 A"));
    CHECK(favorites[0].favorite);
    CHECK_FALSE(favorites[0].pinned);
    CHECK_EQ(favorites[0].sortRank, static_cast<std::int64_t>(0));
    CHECK_EQ(favorites[1].id, b);
    CHECK_EQ(favorites[1].addedMs, static_cast<std::int64_t>(2000));
    CHECK_EQ(favorites[1].sortRank, static_cast<std::int64_t>(1));
    CHECK_EQ(favorites[1].alias, std::wstring());

    // 新收藏追加到末尾（sort_rank 继续递增）
    REQUIRE(store.addFavorite(c, 3000, &error));
    favorites = store.listFavorites(&error);
    REQUIRE_EQ(favorites.size(), static_cast<std::size_t>(3));
    CHECK_EQ(favorites[2].id, c);
    CHECK_EQ(favorites[2].sortRank, static_cast<std::int64_t>(2));

    // 不存在的目录：false + error，不产生收藏行
    error = "sentinel";
    CHECK_FALSE(store.addFavorite(999999, 1, &error));
    CHECK(!error.empty());
    CHECK(error.find("does not exist") != std::string::npos);
    CHECK_EQ(favoriteIds(store, &error).size(), static_cast<std::size_t>(3));
}

TEST_CASE(favorites, alias_unicode_and_sql_text_round_trip) {
    TempDir dir("favorites_alias");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t a = TOUCH(store, L"D:\\Fav\\AliasA", L"", 100);
    const std::int64_t b = TOUCH(store, L"D:\\Fav\\AliasB", L"", 200);
    REQUIRE(store.addFavorite(a, 1000, &error));

    const std::wstring alias = L"富士山 🗻 别名 'quoted' \"); DROP TABLE favorite;-- 空格";
    REQUIRE(store.setFavoriteAlias(a, alias, &error));
    CHECK(error.empty());
    auto record = store.findFolderById(a, &error);
    REQUIRE(record.has_value());
    CHECK_EQ(record->alias, alias);

    // 空别名 = 清除（数据库 NULL）
    REQUIRE(store.setFavoriteAlias(a, L"", &error));
    record = store.findFolderById(a, &error);
    REQUIRE(record.has_value());
    CHECK(record->alias.empty());
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.queryInt("SELECT alias IS NULL FROM favorite WHERE folder_id = " + std::to_string(a)),
                 std::optional<std::int64_t>(1));
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(2));  // SQL 文本没有被当成语句执行
        CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(1));
    }

    // 非收藏/不存在的目录：false + error
    error = "sentinel";
    CHECK_FALSE(store.setFavoriteAlias(b, L"x", &error));
    CHECK(!error.empty());
    CHECK(error.find("not a favorite") != std::string::npos);
    error = "sentinel";
    CHECK_FALSE(store.setFavoriteAlias(999999, L"x", &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.setFavoritePinned(b, true, &error));
    CHECK(!error.empty());

    // 重启保留别名
    REQUIRE(store.setFavoriteAlias(a, alias, &error));
    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    record = store.findFolderById(a, &error);
    REQUIRE(record.has_value());
    CHECK_EQ(record->alias, alias);
    CHECK(record->favorite);
}

TEST_CASE(favorites, pin_ordering_and_persistence) {
    TempDir dir("favorites_pin");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t a = TOUCH(store, L"D:\\Fav\\PinA", L"", 1);
    const std::int64_t b = TOUCH(store, L"D:\\Fav\\PinB", L"", 2);
    const std::int64_t c = TOUCH(store, L"D:\\Fav\\PinC", L"", 3);
    const std::int64_t d = TOUCH(store, L"D:\\Fav\\PinD", L"", 4);
    const std::int64_t notFavorite = TOUCH(store, L"D:\\Fav\\PinE", L"", 5);
    for (const std::int64_t id : {a, b, c, d}) REQUIRE(store.addFavorite(id, 100, &error));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{a, b, c, d}));

    // 置顶组在前，组内按 sort_rank；未置顶的按 sort_rank 跟在后面
    REQUIRE(store.setFavoritePinned(b, true, &error));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{b, a, c, d}));
    REQUIRE(store.setFavoritePinned(c, true, &error));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{b, c, a, d}));
    REQUIRE(store.setFavoritePinned(b, false, &error));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{c, a, b, d}));
    CHECK(error.empty());

    error = "sentinel";
    CHECK_FALSE(store.setFavoritePinned(notFavorite, true, &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.setFavoritePinned(999999, true, &error));
    CHECK(!error.empty());

    // 关闭重开：顺序、置顶、别名、rank 全部保留
    REQUIRE(store.setFavoriteAlias(c, L"置顶 C", &error));
    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    const auto favorites = store.listFavorites(&error);
    CHECK(error.empty());
    REQUIRE_EQ(favorites.size(), static_cast<std::size_t>(4));
    CHECK_EQ(favorites[0].id, c);
    CHECK(favorites[0].pinned);
    CHECK_EQ(favorites[0].alias, std::wstring(L"置顶 C"));
    CHECK_EQ(favorites[0].sortRank, static_cast<std::int64_t>(2));
    CHECK_EQ(favorites[1].id, a);
    CHECK_FALSE(favorites[1].pinned);
    CHECK_EQ(favorites[2].id, b);
    CHECK_EQ(favorites[3].id, d);
    CHECK_EQ(favorites[3].sortRank, static_cast<std::int64_t>(3));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{c, a, b, d}));
}

TEST_CASE(favorites, reorder_sets_dense_ranks_and_validates) {
    TempDir dir("favorites_reorder");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t a = TOUCH(store, L"D:\\Fav\\OrderA", L"", 1);
    const std::int64_t b = TOUCH(store, L"D:\\Fav\\OrderB", L"", 2);
    const std::int64_t c = TOUCH(store, L"D:\\Fav\\OrderC", L"", 3);
    const std::int64_t d = TOUCH(store, L"D:\\Fav\\OrderD", L"", 4);
    for (const std::int64_t id : {a, b, c, d}) REQUIRE(store.addFavorite(id, 100, &error));

    // 列出的 ids 依次拿 0..n-1；未列出的收藏保持原相对顺序排在后面继续编号
    REQUIRE(store.reorderFavorites({c, a}, &error));
    CHECK(error.empty());
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{c, a, b, d}));
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        const std::int64_t rankC = raw.queryInt("SELECT sort_rank FROM favorite WHERE folder_id = " + std::to_string(c)).value_or(-1);
        const std::int64_t rankA = raw.queryInt("SELECT sort_rank FROM favorite WHERE folder_id = " + std::to_string(a)).value_or(-1);
        const std::int64_t rankB = raw.queryInt("SELECT sort_rank FROM favorite WHERE folder_id = " + std::to_string(b)).value_or(-1);
        const std::int64_t rankD = raw.queryInt("SELECT sort_rank FROM favorite WHERE folder_id = " + std::to_string(d)).value_or(-1);
        CHECK_EQ(rankC, static_cast<std::int64_t>(0));
        CHECK_EQ(rankA, static_cast<std::int64_t>(1));
        CHECK_EQ(rankB, static_cast<std::int64_t>(2));
        CHECK_EQ(rankD, static_cast<std::int64_t>(3));
    }

    // 重复 id / 未知 id：false + error，且所有 rank 保持原样
    error = "sentinel";
    CHECK_FALSE(store.reorderFavorites({c, c}, &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.reorderFavorites({c, 999999}, &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.reorderFavorites({c, b, 999999}, &error));
    CHECK(!error.empty());
    CHECK(error.find("not a favorite") != std::string::npos || error.find("999999") != std::string::npos);
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{c, a, b, d}));

    // 空列表是成功的空操作
    CHECK(store.reorderFavorites({}, &error));
    CHECK(error.empty());
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{c, a, b, d}));

    // 拖动全部收藏
    REQUIRE(store.reorderFavorites({d, c, b, a}, &error));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{d, c, b, a}));

    // 之后新加的收藏追加到末尾
    const std::int64_t e = TOUCH(store, L"D:\\Fav\\OrderE", L"", 5);
    REQUIRE(store.addFavorite(e, 100, &error));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{d, c, b, a, e}));
    const auto favorites = store.listFavorites(&error);
    REQUIRE_EQ(favorites.size(), static_cast<std::size_t>(5));
    CHECK_EQ(favorites[4].sortRank, static_cast<std::int64_t>(4));

    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{d, c, b, a, e}));
}

TEST_CASE(favorites, unfavorite_keeps_folder_and_browse_state) {
    TempDir dir("favorites_unfav");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    const std::int64_t a = TOUCH(store, L"D:\\Fav\\UnfavA", L"vol:ua", 100);
    const std::int64_t b = TOUCH(store, L"D:\\Fav\\UnfavB", L"vol:ub", 200);
    const std::int64_t c = TOUCH(store, L"D:\\Fav\\UnfavC", L"vol:uc", 300);
    REQUIRE(store.addFavorite(a, 500, &error));
    REQUIRE(store.addFavorite(b, 600, &error));
    REQUIRE(store.addFavorite(c, 700, &error));

    BrowseStateRecord stateA;
    stateA.mode = L"grid";
    stateA.sortBy = L"size";
    stateA.descending = true;
    stateA.currentRel = L"子目录\\A 图.jpg";
    stateA.hasLastIndex = true;
    stateA.lastIndex = 2;
    stateA.gridAnchorRel = L"锚点\\A.jpg";
    stateA.gridOffsetDip = 12.5;
    stateA.changedMs = 900;
    bool written = false;
    REQUIRE(store.putBrowseState(a, stateA, &written, &error));
    CHECK(written);
    REQUIRE(store.setFolderCount(a, 7, &error));
    REQUIRE(store.setFavoriteAlias(a, L"别名 A", &error));
    REQUIRE(store.setFavoritePinned(a, true, &error));

    // 取消收藏：只删 favorite 行
    REQUIRE(store.removeFavorite(a, &error));
    CHECK(error.empty());
    auto record = store.findFolderById(a, &error);
    REQUIRE(record.has_value());
    CHECK_FALSE(record->favorite);
    CHECK_FALSE(record->pinned);
    CHECK(record->alias.empty());
    CHECK_EQ(record->sortRank, static_cast<std::int64_t>(0));
    CHECK_EQ(record->addedMs, static_cast<std::int64_t>(0));
    CHECK_EQ(record->path, std::wstring(L"D:\\Fav\\UnfavA"));
    CHECK_EQ(record->lastVisitMs, static_cast<std::int64_t>(100));
    CHECK(record->hasLastVisit);
    CHECK_EQ(record->lastKnownCount, static_cast<std::int64_t>(7));

    const auto stateAfter = store.getBrowseState(a, &error);
    REQUIRE(stateAfter.has_value());
    CHECK_EQ(stateAfter->mode, std::wstring(L"grid"));
    CHECK_EQ(stateAfter->changedMs, static_cast<std::int64_t>(900));
    CHECK_EQ(stateAfter->currentRel, stateA.currentRel);
    CHECK_EQ(stateAfter->lastIndex, stateA.lastIndex);

    // 取消后进入最近访问；B/C 的收藏不受影响
    CHECK_EQ(recentIds(store, 20, &error), (std::vector<std::int64_t>{a}));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{b, c}));

    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(3));
        CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(2));
        CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM favorite WHERE folder_id = " + std::to_string(a)),
                 std::optional<std::int64_t>(0));
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(3));
    }

    // 再次取消：幂等成功、无改动；重新收藏：新 added_ms，进度仍在
    REQUIRE(store.removeFavorite(a, &error));
    CHECK(error.empty());
    REQUIRE(store.addFavorite(a, 1500, &error));
    record = store.findFolderById(a, &error);
    REQUIRE(record.has_value());
    CHECK(record->favorite);
    CHECK_EQ(record->addedMs, static_cast<std::int64_t>(1500));
    CHECK(record->alias.empty());  // 取消收藏会丢弃别名/置顶（它们属于 favorite 行）
    CHECK_FALSE(record->pinned);
    const auto stateAgain = store.getBrowseState(a, &error);
    REQUIRE(stateAgain.has_value());
    CHECK_EQ(stateAgain->changedMs, static_cast<std::int64_t>(900));
    CHECK_EQ(recentIds(store, 20, &error).size(), static_cast<std::size_t>(0));
}

TEST_CASE(favorites, storage_leaves_image_files_untouched) {
    TempDir dir("favorites_files");
    const std::filesystem::path photoDir = dir.path() / L"相册 2026 🖼️";
    std::filesystem::create_directories(photoDir);
    const std::filesystem::path file1 = photoDir / L"IMG_1.jpg";
    const std::filesystem::path file2 = photoDir / L"照片 2.png";
    {
        std::ofstream out(file1, std::ios::binary | std::ios::trunc);
        out.write("jpeg-bytes-1", 12);
        std::ofstream out2(file2, std::ios::binary | std::ios::trunc);
        out2.write("png-bytes-2", 11);
    }
    const auto size1 = std::filesystem::file_size(file1);
    const auto size2 = std::filesystem::file_size(file2);
    const auto mtime1 = std::filesystem::last_write_time(file1);
    const auto mtime2 = std::filesystem::last_write_time(file2);

    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));  // 数据库放在图片目录之外
    const std::int64_t id = TOUCH(store, photoDir.wstring(), L"vol:photos", 100);
    REQUIRE(id > 0);
    REQUIRE(store.addFavorite(id, 110, &error));
    REQUIRE(store.setFavoriteAlias(id, L"我的相册", &error));
    REQUIRE(store.setFavoritePinned(id, true, &error));
    BrowseStateRecord state;
    state.mode = L"grid";
    state.currentRel = L"IMG_1.jpg";
    state.changedMs = 120;
    bool written = false;
    REQUIRE(store.putBrowseState(id, state, &written, &error));
    REQUIRE(store.setFolderCount(id, 2, &error));
    REQUIRE(store.removeFavorite(id, &error));
    REQUIRE(store.addFavorite(id, 130, &error));
    REQUIRE(store.reorderFavorites({id}, &error));
    REQUIRE(store.setLastBrowserFolder(id, &error));
    bool recorded = false;
    REQUIRE(store.markVisit(id, 140, 0, 0, true, &recorded, &error));
    CHECK(recorded);
    REQUIRE(store.relinkFolder(id, photoDir.wstring(), L"vol:photos", &error));
    REQUIRE(store.clearHistory(200, nullptr, &error));

    // 原文件：存在、字节数、内容、最后写入时间全部不变；图片目录没有多出文件
    REQUIRE(std::filesystem::exists(file1));
    REQUIRE(std::filesystem::exists(file2));
    CHECK_EQ(std::filesystem::file_size(file1), size1);
    CHECK_EQ(std::filesystem::file_size(file2), size2);
    CHECK(std::filesystem::last_write_time(file1) == mtime1);
    CHECK(std::filesystem::last_write_time(file2) == mtime2);
    {
        std::ifstream in1(file1, std::ios::binary);
        const std::string content1((std::istreambuf_iterator<char>(in1)), std::istreambuf_iterator<char>());
        CHECK_EQ(content1, std::string("jpeg-bytes-1"));
        std::ifstream in2(file2, std::ios::binary);
        const std::string content2((std::istreambuf_iterator<char>(in2)), std::istreambuf_iterator<char>());
        CHECK_EQ(content2, std::string("png-bytes-2"));
    }
    std::size_t entries = 0;
    for (const auto& entry : std::filesystem::directory_iterator(photoDir)) {
        (void)entry;
        ++entries;
    }
    CHECK_EQ(entries, static_cast<std::size_t>(2));
    // 收藏仍在（clearHistory 不删收藏），浏览进度保留
    const auto record = store.findFolderById(id, &error);
    REQUIRE(record.has_value());
    CHECK(record->favorite);
    const auto stateAfter = store.getBrowseState(id, &error);
    REQUIRE(stateAfter.has_value());
    CHECK_EQ(stateAfter->currentRel, std::wstring(L"IMG_1.jpg"));
}
