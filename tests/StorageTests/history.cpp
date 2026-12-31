// 拾景 · StorageTests：历史（markVisit 门控、触摸门控、clearHistory、关闭历史、最近访问上限）。
#include "TestSupport.h"

#include <string>
#include <vector>

using namespace shijing::storage;
using namespace shijing::test;

TEST_CASE(history, mark_visit_gates_on_caller_snapshot_and_db_state) {
    TempDir dir("history_mark");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const std::int64_t idA = TOUCH(store, L"D:\\Hist\\MarkA", L"vol:ma", 100);
    REQUIRE(idA > 0);
    bool recorded = false;

    // 开关开 + 纪元一致（operation == current == 库内 0）：写历史
    REQUIRE(store.markVisit(idA, 200, 0, 0, true, &recorded, &error));
    CHECK(recorded);
    CHECK(error.empty());
    CHECK_EQ(store.findFolderById(idA, &error)->lastVisitMs, static_cast<std::int64_t>(200));

    // 调用方 current 与 operation 不一致：不写
    recorded = true;
    CHECK(store.markVisit(idA, 300, 0, 1, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_EQ(store.findFolderById(idA, &error)->lastVisitMs, static_cast<std::int64_t>(200));

    // 调用方关闭历史：不写
    recorded = true;
    CHECK(store.markVisit(idA, 400, 0, 0, false, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_EQ(store.findFolderById(idA, &error)->lastVisitMs, static_cast<std::int64_t>(200));

    // 条件重新满足：写入
    recorded = false;
    CHECK(store.markVisit(idA, 500, 0, 0, true, &recorded, &error));
    CHECK(recorded);
    CHECK_EQ(store.findFolderById(idA, &error)->lastVisitMs, static_cast<std::int64_t>(500));

    // 清历史：纪元 → 1；非收藏 A 被删除
    std::int64_t epoch = 0;
    REQUIRE(store.clearHistory(600, &epoch, &error));
    CHECK_EQ(epoch, static_cast<std::int64_t>(1));
    CHECK_EQ(store.loadSettings(&error).historyEpoch, static_cast<std::int64_t>(1));
    CHECK_FALSE(store.findFolderById(idA, &error).has_value());
    CHECK(error.empty());

    // 旧任务（operation=0）即使自称 current=0，也因库内纪元已变而跳过且不复活目录
    recorded = true;
    CHECK(store.markVisit(idA, 700, 0, 0, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderById(idA, &error).has_value());

    // 收藏 F 在清历史后保留
    const std::int64_t idF = TOUCH(store, L"D:\\Hist\\MarkF", L"vol:mf", 100);
    REQUIRE(store.addFavorite(idF, 100, &error));

    // 调用方快照陈旧（自称 current=0），库内已是 1：不写
    recorded = true;
    CHECK(store.markVisit(idF, 800, 0, 0, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_EQ(store.findFolderById(idF, &error)->lastVisitMs, static_cast<std::int64_t>(100));

    // 与库内纪元一致：写入
    recorded = false;
    CHECK(store.markVisit(idF, 900, 1, 1, true, &recorded, &error));
    CHECK(recorded);
    CHECK_EQ(store.findFolderById(idF, &error)->lastVisitMs, static_cast<std::int64_t>(900));

    // 目录不存在（被清历史删除）而门控通过：跳过、不是错误、不创建目录
    recorded = true;
    CHECK(store.markVisit(999999, 950, 1, 1, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderById(999999, &error).has_value());

    // 另一个窗口关闭历史（库内 historyEnabled=false，纪元 → 2）；本窗口仍以为开启
    REQUIRE(store.setHistoryEnabled(false, &error));
    CHECK_EQ(store.loadSettings(&error).historyEpoch, static_cast<std::int64_t>(2));
    recorded = true;
    CHECK(store.markVisit(idF, 1000, 2, 2, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderById(idF, &error)->hasLastVisit);

    // 重新开启（纪元仍为 2）
    REQUIRE(store.setHistoryEnabled(true, &error));
    CHECK_EQ(store.loadSettings(&error).historyEpoch, static_cast<std::int64_t>(2));

    // 旧纪元 1 的任务：operation == current == 1，但库内纪元是 2 → 仍跳过
    recorded = true;
    CHECK(store.markVisit(idF, 1100, 1, 1, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderById(idF, &error)->hasLastVisit);

    // 当前纪元 2：写入
    recorded = false;
    CHECK(store.markVisit(idF, 1200, 2, 2, true, &recorded, &error));
    CHECK(recorded);
    CHECK_EQ(store.findFolderById(idF, &error)->lastVisitMs, static_cast<std::int64_t>(1200));
    CHECK_EQ(store.markVisit(idF, 1300, 2, 2, true, &recorded, &error), true);
    CHECK_EQ(store.findFolderById(idF, &error)->lastVisitMs, static_cast<std::int64_t>(1300));
}

TEST_CASE(history, touch_folder_for_visit_gate) {
    TempDir dir("history_touchvisit");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const std::int64_t idA = TOUCH(store, L"D:\\Hist\\VisitA", L"vol:va", 100);
    REQUIRE(idA > 0);
    bool recorded = false;

    // 门控通过：创建并记录
    const auto b = store.touchFolderForVisit(L"D:\\Hist\\VisitB", L"vol:vb", 200, 0, true, &recorded, &error);
    REQUIRE(b.has_value());
    CHECK(recorded);
    CHECK(error.empty());
    CHECK_EQ(b->path, std::wstring(L"D:\\Hist\\VisitB"));
    CHECK(b->hasLastVisit);
    CHECK_EQ(b->lastVisitMs, static_cast<std::int64_t>(200));

    // 门控未通过（调用方关闭历史）但目录已存在：不写 last_visit、不新建；仍更新路径/卷键
    recorded = true;
    const auto b2 = store.touchFolderForVisit(L"D:\\Hist\\VisitB-renamed", L"vol:vb", 300, 0, false, &recorded, &error);
    REQUIRE(b2.has_value());
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_EQ(b2->id, b->id);
    CHECK_EQ(b2->path, std::wstring(L"D:\\Hist\\VisitB-renamed"));
    CHECK_EQ(b2->volumeFileKey, std::wstring(L"vol:vb"));
    CHECK(b2->hasLastVisit);
    CHECK_EQ(b2->lastVisitMs, static_cast<std::int64_t>(200));

    // 门控未通过且目录不存在：nullopt、recorded=false、error 为空（正常跳过），且不创建目录
    recorded = true;
    error = "sentinel";
    const auto missing = store.touchFolderForVisit(L"D:\\Hist\\VisitMissing", L"", 400, 0, false, &recorded, &error);
    CHECK_FALSE(missing.has_value());
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderByPath(L"D:\\Hist\\VisitMissing", &error).has_value());
    CHECK(error.empty());

    // 清历史（纪元 → 1）：A 与 B 都是非收藏，被删除
    std::int64_t epoch = 0;
    REQUIRE(store.clearHistory(500, &epoch, &error));
    CHECK_EQ(epoch, static_cast<std::int64_t>(1));
    CHECK_FALSE(store.findFolderById(idA, &error).has_value());
    CHECK_FALSE(store.findFolderById(b->id, &error).has_value());

    // 旧纪元 0 的异步访问任务：不能复活历史目录
    recorded = true;
    error = "sentinel";
    const auto stale = store.touchFolderForVisit(L"D:\\Hist\\VisitB-renamed", L"vol:vb", 600, 0, true, &recorded, &error);
    CHECK_FALSE(stale.has_value());
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderByPath(L"D:\\Hist\\VisitB-renamed", &error).has_value());
    CHECK(error.empty());

    // 纪元匹配（1）：创建并记录
    recorded = false;
    const auto fresh = store.touchFolderForVisit(L"D:\\Hist\\VisitB-renamed", L"vol:vb", 700, 1, true, &recorded, &error);
    REQUIRE(fresh.has_value());
    CHECK(recorded);
    CHECK(error.empty());
    CHECK_EQ(fresh->lastVisitMs, static_cast<std::int64_t>(700));

    // 收藏 F 在关闭历史后保留；关闭历史（纪元 → 2，库内禁用）
    const std::int64_t idF = TOUCH(store, L"D:\\Hist\\VisitF", L"vol:vf", 800);
    REQUIRE(store.addFavorite(idF, 800, &error));
    REQUIRE(store.setHistoryEnabled(false, &error));
    CHECK_EQ(store.loadSettings(&error).historyEpoch, static_cast<std::int64_t>(2));

    // 调用方仍认为开启（纪元 2 匹配库内纪元），但库内已禁用：不记录 last_visit
    recorded = true;
    const auto gatedFavorite = store.touchFolderForVisit(L"D:\\Hist\\VisitF-moved", L"vol:vf", 900, 2, true, &recorded, &error);
    REQUIRE(gatedFavorite.has_value());
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_EQ(gatedFavorite->id, idF);  // 已存在的收藏仍可更新路径，ID/收藏保留
    CHECK_EQ(gatedFavorite->path, std::wstring(L"D:\\Hist\\VisitF-moved"));
    CHECK(gatedFavorite->favorite);
    CHECK_FALSE(gatedFavorite->hasLastVisit);

    // 关闭历史会删除未收藏目录；若库内禁用期间又存在未收藏记录（例如别处无条件 touchFolder 或刚取消收藏），
    // touchFolderForVisit 仍只更新路径、不写 last_visit
    const auto seeded = store.touchFolder(L"D:\\Hist\\VisitSeeded", L"vol:seeded", 940, &error);
    REQUIRE(seeded.has_value());
    CHECK_FALSE(seeded->favorite);
    recorded = true;
    const auto seededMoved = store.touchFolderForVisit(L"D:\\Hist\\VisitSeeded-moved", L"vol:seeded", 950, 2, true, &recorded, &error);
    REQUIRE(seededMoved.has_value());
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_EQ(seededMoved->id, seeded->id);
    CHECK_EQ(seededMoved->path, std::wstring(L"D:\\Hist\\VisitSeeded-moved"));
    CHECK(seededMoved->hasLastVisit);
    CHECK_EQ(seededMoved->lastVisitMs, static_cast<std::int64_t>(940));  // 保持禁用期间写入的旧值

    // 重新开启（纪元 2）：正常的访问再次记录
    REQUIRE(store.setHistoryEnabled(true, &error));
    recorded = false;
    const auto b4 = store.touchFolderForVisit(L"D:\\Hist\\VisitB-final", L"vol:vb", 1000, 2, true, &recorded, &error);
    REQUIRE(b4.has_value());
    CHECK(recorded);
    CHECK(error.empty());
    CHECK_EQ(b4->lastVisitMs, static_cast<std::int64_t>(1000));

    // 实例未打开：nullopt + error，recorded=false
    store.close();
    recorded = true;
    error.clear();
    const auto closed = store.touchFolderForVisit(L"D:\\Hist\\VisitClosed", L"", 1, 2, true, &recorded, &error);
    CHECK_FALSE(closed.has_value());
    CHECK_FALSE(recorded);
    CHECK(!error.empty());
}

TEST_CASE(history, clear_history_preserves_favorites_and_clears_rest) {
    TempDir dir("history_clear");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const std::int64_t idA = TOUCH(store, L"D:\\Hist\\ClearA", L"vol:ca", 100);
    BrowseStateRecord stateA;
    stateA.mode = L"grid";
    stateA.currentRel = L"a.jpg";
    stateA.changedMs = 110;
    bool written = false;
    REQUIRE(store.putBrowseState(idA, stateA, &written, &error));
    CHECK(written);
    REQUIRE(store.setFolderCount(idA, 5, &error));

    const std::int64_t idB = TOUCH(store, L"D:\\Hist\\ClearB", L"vol:cb", 200);
    REQUIRE(store.addFavorite(idB, 210, &error));
    REQUIRE(store.setFavoriteAlias(idB, L"收藏 B", &error));
    REQUIRE(store.setFavoritePinned(idB, true, &error));
    REQUIRE(store.setFolderCount(idB, 9, &error));
    BrowseStateRecord stateB;
    stateB.mode = L"single";
    stateB.sortBy = L"modified";
    stateB.descending = true;
    stateB.currentFileKey = L"vol:file:b";
    stateB.currentRel = L"b.jpg";
    stateB.hasLastIndex = true;
    stateB.lastIndex = 1;
    stateB.changedMs = 220;
    REQUIRE(store.putBrowseState(idB, stateB, &written, &error));
    CHECK(written);
    bool recorded = false;
    REQUIRE(store.markVisit(idB, 230, 0, 0, true, &recorded, &error));
    CHECK(recorded);

    const std::int64_t idC = TOUCH(store, L"D:\\Hist\\ClearC", L"vol:cc", 300);
    REQUIRE(store.addFavorite(idC, 310, &error));
    BrowseStateRecord stateC;
    stateC.currentRel = L"c.jpg";
    stateC.changedMs = 320;
    REQUIRE(store.putBrowseState(idC, stateC, &written, &error));
    CHECK(written);

    REQUIRE(store.setLastBrowserFolder(idB, &error));
    CHECK_EQ(store.loadSettings(&error).lastBrowserFolderId, std::optional<std::int64_t>(idB));

    std::int64_t newEpoch = 0;
    REQUIRE(store.clearHistory(1000, &newEpoch, &error));
    CHECK_EQ(newEpoch, static_cast<std::int64_t>(1));
    CHECK(error.empty());

    SettingsSnapshot snapshot = store.loadSettings(&error);
    CHECK(error.empty());
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(1));
    CHECK_FALSE(snapshot.lastBrowserFolderId.has_value());
    CHECK_EQ(snapshot.historyEnabled, true);

    // 未收藏目录记录被删除（其 browse_state 级联删除）
    CHECK_FALSE(store.findFolderById(idA, &error).has_value());
    CHECK(error.empty());
    CHECK_FALSE(store.getBrowseState(idA, &error).has_value());
    CHECK(error.empty());

    // 收藏：别名/置顶/排序/added_ms/计数保留，browse_state 保留，last_visit 清空
    auto b = store.findFolderById(idB, &error);
    REQUIRE(b.has_value());
    CHECK(b->favorite);
    CHECK_EQ(b->alias, std::wstring(L"收藏 B"));
    CHECK(b->pinned);
    CHECK_EQ(b->addedMs, static_cast<std::int64_t>(210));
    CHECK(b->hasLastKnownCount);
    CHECK_EQ(b->lastKnownCount, static_cast<std::int64_t>(9));
    CHECK_FALSE(b->hasLastVisit);
    CHECK_EQ(b->path, std::wstring(L"D:\\Hist\\ClearB"));
    const auto bState = store.getBrowseState(idB, &error);
    REQUIRE(bState.has_value());
    CHECK(sameBrowseState(*bState, stateB));

    auto c = store.findFolderById(idC, &error);
    REQUIRE(c.has_value());
    CHECK(c->favorite);
    CHECK_EQ(c->alias, std::wstring());
    CHECK_EQ(c->addedMs, static_cast<std::int64_t>(310));
    CHECK_FALSE(c->hasLastVisit);
    const auto cState = store.getBrowseState(idC, &error);
    REQUIRE(cState.has_value());
    CHECK(sameBrowseState(*cState, stateC));

    CHECK(error.empty());
    CHECK_EQ(recentIds(store, 20, &error).size(), static_cast<std::size_t>(0));
    CHECK(error.empty());
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idB, idC}));  // B 置顶在前

    // 库内证据：非收藏目录及其 browse_state 确实删除；启动指针设置行消失
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(2));
        CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(2));
        CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(2));
        CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM folder WHERE id = " + std::to_string(idA)),
                 std::optional<std::int64_t>(0));
        CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM browse_state WHERE folder_id = " + std::to_string(idA)),
                 std::optional<std::int64_t>(0));  // 级联删除（store 连接 foreign_keys=ON）
        CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM setting WHERE key = 'lastBrowserFolderId'"),
                 std::optional<std::int64_t>(0));
        CHECK_EQ(raw.queryText("SELECT value_json FROM setting WHERE key = 'historyEpoch'"),
                 std::optional<std::string>("1"));
    }

    // 再次清历史：纪元继续递增
    REQUIRE(store.clearHistory(2000, &newEpoch, &error));
    CHECK_EQ(newEpoch, static_cast<std::int64_t>(2));
    CHECK_EQ(store.loadSettings(&error).historyEpoch, static_cast<std::int64_t>(2));

    // 重开：纪元 2、收藏与进度保持、A 仍然不存在
    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    snapshot = store.loadSettings(&error);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(2));
    CHECK_FALSE(snapshot.lastBrowserFolderId.has_value());
    CHECK_FALSE(store.findFolderById(idA, &error).has_value());
    CHECK_FALSE(store.getBrowseState(idA, &error).has_value());
    const auto bAfterReopen = store.getBrowseState(idB, &error);
    REQUIRE(bAfterReopen.has_value());
    CHECK(sameBrowseState(*bAfterReopen, stateB));

    // 旧历史任务（纪元 0/1）不能复活历史
    recorded = true;
    CHECK(store.markVisit(idB, 3000, 0, 0, true, &recorded, &error));
    CHECK_FALSE(recorded);
    recorded = true;
    CHECK(store.markVisit(idB, 3001, 1, 1, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderById(idB, &error)->hasLastVisit);
    CHECK_EQ(recentIds(store, 20, &error).size(), static_cast<std::size_t>(0));
}

TEST_CASE(history, setting_history_disabled_clears_and_old_tasks_ignored) {
    TempDir dir("history_disable");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const std::int64_t idF = TOUCH(store, L"D:\\Hist\\DisableF", L"vol:df", 100);
    REQUIRE(store.addFavorite(idF, 105, &error));
    REQUIRE(store.setFavoriteAlias(idF, L"收藏 F", &error));
    REQUIRE(store.setFolderCount(idF, 4, &error));
    BrowseStateRecord stateF;
    stateF.mode = L"grid";
    stateF.currentRel = L"f.jpg";
    stateF.changedMs = 110;
    bool written = false;
    REQUIRE(store.putBrowseState(idF, stateF, &written, &error));
    bool recorded = false;
    REQUIRE(store.markVisit(idF, 120, 0, 0, true, &recorded, &error));
    CHECK(recorded);

    const std::int64_t idH = TOUCH(store, L"D:\\Hist\\DisableH", L"vol:dh", 130);  // 非收藏历史目录
    BrowseStateRecord stateH;
    stateH.currentRel = L"h.jpg";
    stateH.changedMs = 131;
    REQUIRE(store.putBrowseState(idH, stateH, &written, &error));
    REQUIRE(store.markVisit(idH, 140, 0, 0, true, &recorded, &error));
    CHECK(recorded);
    REQUIRE(store.setLastBrowserFolder(idH, &error));

    // 关闭历史 = 在同一事务内：写 false、纪元 +1、清 last_visit、删除未收藏目录、清启动指针
    REQUIRE(store.setHistoryEnabled(false, &error));
    CHECK(error.empty());
    SettingsSnapshot snapshot = store.loadSettings(&error);
    CHECK(error.empty());
    CHECK_EQ(snapshot.historyEnabled, false);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(1));
    CHECK_FALSE(snapshot.lastBrowserFolderId.has_value());

    CHECK_FALSE(store.findFolderById(idH, &error).has_value());
    CHECK_FALSE(store.getBrowseState(idH, &error).has_value());
    auto f = store.findFolderById(idF, &error);
    REQUIRE(f.has_value());
    CHECK(f->favorite);
    CHECK_EQ(f->alias, std::wstring(L"收藏 F"));
    CHECK(f->hasLastKnownCount);
    CHECK_EQ(f->lastKnownCount, static_cast<std::int64_t>(4));
    CHECK_FALSE(f->hasLastVisit);
    const auto fState = store.getBrowseState(idF, &error);
    REQUIRE(fState.has_value());
    CHECK(sameBrowseState(*fState, stateF));
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.queryText("SELECT value_json FROM setting WHERE key = 'historyEnabled'"), std::optional<std::string>("false"));
        CHECK_EQ(raw.queryText("SELECT value_json FROM setting WHERE key = 'historyEpoch'"), std::optional<std::string>("1"));
        CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM setting WHERE key = 'lastBrowserFolderId'"), std::optional<std::int64_t>(0));
    }

    // 调用方以为历史仍开启（旧快照）：markVisit 不写
    recorded = true;
    CHECK(store.markVisit(idF, 200, 0, 0, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderById(idF, &error)->hasLastVisit);

    // 旧任务的 touchFolderForVisit 不能复活非收藏历史目录
    recorded = true;
    error = "sentinel";
    const auto resurrect = store.touchFolderForVisit(L"D:\\Hist\\DisableH", L"vol:dh", 210, 0, true, &recorded, &error);
    CHECK_FALSE(resurrect.has_value());
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderByPath(L"D:\\Hist\\DisableH", &error).has_value());
    CHECK(error.empty());

    // 再次设为 false：纪元继续递增并保持清理
    REQUIRE(store.setHistoryEnabled(false, &error));
    CHECK_EQ(store.loadSettings(&error).historyEpoch, static_cast<std::int64_t>(2));

    // 重启后旧历史不复活、历史仍关闭、纪元为 2
    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    snapshot = store.loadSettings(&error);
    CHECK_EQ(snapshot.historyEnabled, false);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(2));
    CHECK_EQ(recentIds(store, 20, &error).size(), static_cast<std::size_t>(0));
    CHECK_FALSE(store.findFolderById(idH, &error).has_value());
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idF}));

    // 重新开启：纪元不变；纪元 2 的新任务恢复记录
    REQUIRE(store.setHistoryEnabled(true, &error));
    snapshot = store.loadSettings(&error);
    CHECK_EQ(snapshot.historyEnabled, true);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(2));

    recorded = false;
    REQUIRE(store.markVisit(idF, 300, 2, 2, true, &recorded, &error));
    CHECK(recorded);
    CHECK_EQ(store.findFolderById(idF, &error)->lastVisitMs, static_cast<std::int64_t>(300));

    const std::int64_t idN = TOUCH(store, L"D:\\Hist\\DisableN", L"", 310);
    recorded = false;
    REQUIRE(store.markVisit(idN, 311, 2, 2, true, &recorded, &error));
    CHECK(recorded);
    CHECK_EQ(recentIds(store, 20, &error), (std::vector<std::int64_t>{idN}));

    // 旧纪元 1 的任务仍被拒绝（不更新 last_visit）
    recorded = true;
    CHECK(store.markVisit(idN, 400, 1, 1, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_EQ(store.findFolderById(idN, &error)->lastVisitMs, static_cast<std::int64_t>(311));
}

TEST_CASE(history, set_max_recent_prunes_non_favorites) {
    TempDir dir("history_maxrecent");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const std::int64_t idF1 = TOUCH(store, L"D:\\Hist\\MaxF1", L"vol:maxf1", 1);
    const std::int64_t idF2 = TOUCH(store, L"D:\\Hist\\MaxF2", L"vol:maxf2", 3);
    REQUIRE(store.addFavorite(idF1, 2, &error));
    REQUIRE(store.addFavorite(idF2, 4, &error));

    const std::int64_t idA = TOUCH(store, L"D:\\Hist\\MaxA", L"", 10);
    const std::int64_t idB = TOUCH(store, L"D:\\Hist\\MaxB", L"", 20);
    const std::int64_t idC = TOUCH(store, L"D:\\Hist\\MaxC", L"", 30);
    const std::int64_t idD = TOUCH(store, L"D:\\Hist\\MaxD", L"", 40);
    const std::int64_t idE = TOUCH(store, L"D:\\Hist\\MaxE", L"", 50);
    REQUIRE(store.setLastBrowserFolder(idA, &error));

    // 只保留最近访问的 3 个未收藏目录（E、D、C）；A、B 被删，收藏绝不删除
    REQUIRE(store.setMaxRecent(3, &error));
    CHECK(error.empty());
    CHECK_EQ(recentIds(store, 10, &error), (std::vector<std::int64_t>{idE, idD, idC}));
    CHECK_FALSE(store.findFolderById(idA, &error).has_value());
    CHECK_FALSE(store.findFolderById(idB, &error).has_value());
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idF1, idF2}));
    // 启动指针指向被删目录 → 一并清除
    CHECK_FALSE(store.loadSettings(&error).lastBrowserFolderId.has_value());
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(5));  // 2 收藏 + 3 最近
        CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(2));
        CHECK_EQ(raw.queryText("SELECT value_json FROM setting WHERE key = 'maxRecent'"), std::optional<std::string>("3"));
        CHECK_EQ(raw.queryInt("SELECT COUNT(*) FROM setting WHERE key = 'lastBrowserFolderId'"), std::optional<std::int64_t>(0));
    }

    // touchFolder 本身不自动裁剪（上限由 setMaxRecent / markVisit 触发）
    const std::int64_t idF = TOUCH(store, L"D:\\Hist\\MaxF", L"", 60);
    CHECK_EQ(recentIds(store, 10, &error).size(), static_cast<std::size_t>(4));
    REQUIRE(store.setMaxRecent(2, &error));
    CHECK_EQ(recentIds(store, 10, &error), (std::vector<std::int64_t>{idF, idE}));
    CHECK_FALSE(store.findFolderById(idC, &error).has_value());
    CHECK_FALSE(store.findFolderById(idD, &error).has_value());
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idF1, idF2}));

    // 指针指向仍保留的目录：不被清除
    REQUIRE(store.setLastBrowserFolder(idF, &error));
    REQUIRE(store.setMaxRecent(1, &error));
    CHECK_EQ(recentIds(store, 10, &error), (std::vector<std::int64_t>{idF}));
    CHECK_EQ(store.loadSettings(&error).lastBrowserFolderId, std::optional<std::int64_t>(idF));

    // 非法 limit：false + error，数据与已存上限不变
    error = "sentinel";
    CHECK_FALSE(store.setMaxRecent(-1, &error));
    CHECK(!error.empty());
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.queryText("SELECT value_json FROM setting WHERE key = 'maxRecent'"), std::optional<std::string>("1"));
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(3));
    }
    CHECK_EQ(recentIds(store, 10, &error), (std::vector<std::int64_t>{idF}));

    // limit 0：删除全部未收藏目录（收藏保留）；悬空的启动指针被清除
    error.clear();
    REQUIRE(store.setMaxRecent(0, &error));
    CHECK(error.empty());
    CHECK_EQ(recentIds(store, 10, &error).size(), static_cast<std::size_t>(0));
    CHECK_FALSE(store.findFolderById(idF, &error).has_value());
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idF1, idF2}));
    CHECK_FALSE(store.loadSettings(&error).lastBrowserFolderId.has_value());

    // 上限持久化
    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.queryText("SELECT value_json FROM setting WHERE key = 'maxRecent'"), std::optional<std::string>("0"));
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(2));
    }
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idF1, idF2}));
}

TEST_CASE(history, mark_visit_auto_prunes_to_max_recent) {
    TempDir dir("history_autoprune");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    REQUIRE(store.setMaxRecent(2, &error));  // 空库，仅写入上限

    const std::int64_t idFav = TOUCH(store, L"D:\\Hist\\AutoFav", L"", 5);
    REQUIRE(store.addFavorite(idFav, 6, &error));
    const std::int64_t idA = TOUCH(store, L"D:\\Hist\\AutoA", L"", 10);
    const std::int64_t idB = TOUCH(store, L"D:\\Hist\\AutoB", L"", 20);
    const std::int64_t idC = TOUCH(store, L"D:\\Hist\\AutoC", L"", 30);
    CHECK_EQ(recentIds(store, 10, &error).size(), static_cast<std::size_t>(3));

    // markVisit 成功写入后按上限自动裁剪：A 变为最新，保留 A、C；B 被删；收藏不动
    bool recorded = false;
    REQUIRE(store.markVisit(idA, 40, 0, 0, true, &recorded, &error));
    CHECK(recorded);
    CHECK(error.empty());
    CHECK_EQ(recentIds(store, 10, &error), (std::vector<std::int64_t>{idA, idC}));
    CHECK_FALSE(store.findFolderById(idB, &error).has_value());
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idFav}));

    // 目录已被裁剪：跳过（recorded=false、无 error），不会重建
    recorded = true;
    CHECK(store.markVisit(idB, 50, 0, 0, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_FALSE(store.findFolderById(idB, &error).has_value());
    CHECK_EQ(recentIds(store, 10, &error), (std::vector<std::int64_t>{idA, idC}));

    // 不满足门控的调用不更新、不裁剪
    recorded = true;
    CHECK(store.markVisit(idC, 60, 0, 1, true, &recorded, &error));
    CHECK_FALSE(recorded);
    CHECK(error.empty());
    CHECK_EQ(store.findFolderById(idC, &error)->lastVisitMs, static_cast<std::int64_t>(30));

    // 上限 0：markVisit 仍保留“正在浏览”的刚访问目录，其余未收藏目录被删除
    REQUIRE(store.setMaxRecent(0, &error));
    CHECK_EQ(recentIds(store, 10, &error).size(), static_cast<std::size_t>(0));
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idFav}));

    const std::int64_t idD = TOUCH(store, L"D:\\Hist\\AutoD", L"", 70);
    recorded = false;
    REQUIRE(store.markVisit(idD, 80, 0, 0, true, &recorded, &error));
    CHECK(recorded);
    CHECK(error.empty());
    CHECK_EQ(recentIds(store, 10, &error), (std::vector<std::int64_t>{idD}));
    CHECK(store.findFolderById(idD, &error).has_value());

    const std::int64_t idE = TOUCH(store, L"D:\\Hist\\AutoE", L"", 90);
    recorded = false;
    REQUIRE(store.markVisit(idE, 100, 0, 0, true, &recorded, &error));
    CHECK(recorded);
    CHECK(error.empty());
    CHECK_EQ(recentIds(store, 10, &error), (std::vector<std::int64_t>{idE}));
    CHECK_FALSE(store.findFolderById(idD, &error).has_value());
    CHECK_EQ(favoriteIds(store, &error), (std::vector<std::int64_t>{idFav}));
}
