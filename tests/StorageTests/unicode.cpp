// 拾景 · StorageTests：Unicode 路径/别名往返、路径键规范化规则、SQL 元字符（参数绑定）。
#include "TestSupport.h"

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

using namespace shijing::storage;
using namespace shijing::test;

TEST_CASE(unicode, unicode_paths_aliases_and_settings_round_trip) {
    TempDir dir("unicode_roundtrip");
    const std::filesystem::path photoDir = dir.path() / L"拾景 测试 🖼️" / L"东京 街头";
    std::filesystem::create_directories(photoDir);
    {
        std::ofstream out(photoDir / L"照片 1 😀.jpg", std::ios::binary | std::ios::trunc);
        out.write("x", 1);
    }
    const std::wstring path = photoDir.wstring();
    const std::wstring identity = L"vol:🎞️:相册 A";
    const std::wstring alias = L"富士山 🗻 · 别名 'quoted' \"dq\" 空格";
    const std::wstring dbRelative = L"库 数据\\library.db";

    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(dbRelative), &error));  // 中文/空格数据库路径，父目录自动创建
    CHECK(std::filesystem::exists(dir.file(dbRelative)));

    const auto created = store.touchFolder(path, identity, 1000, &error);
    REQUIRE(created.has_value());
    CHECK(error.empty());
    const std::int64_t id = created->id;
    CHECK_EQ(created->path, path);
    CHECK_EQ(created->volumeFileKey, identity);
    CHECK_EQ(created->pathKey, LibraryStore::normalizePathKey(path));
    CHECK(created->pathKey.find(L"拾景 测试 🖼️") != std::wstring::npos);  // 非 ASCII 不被改写
    CHECK(created->pathKey.find(L"东京 街头") != std::wstring::npos);

    // 正斜杠 + 尾随斜杠的同一路径也能找到；返回的仍是原样保存的显示路径
    std::wstring variant = path;
    std::replace(variant.begin(), variant.end(), L'\\', L'/');
    variant += L"/";
    const auto byVariant = store.findFolderByPath(variant, &error);
    REQUIRE(byVariant.has_value());
    CHECK_EQ(byVariant->id, id);
    CHECK_EQ(byVariant->path, path);
    CHECK(error.empty());

    const auto byVolume = store.findFolderByVolumeKey(identity, &error);
    REQUIRE(byVolume.has_value());
    CHECK_EQ(byVolume->id, id);

    REQUIRE(store.addFavorite(id, 1100, &error));
    REQUIRE(store.setFavoriteAlias(id, alias, &error));
    BrowseStateRecord state;
    state.mode = L"grid";
    state.sortBy = L"size";
    state.descending = true;
    state.currentFileKey = L"卷内 文件 🆔";
    state.currentRel = L"子目录 空格\\照片 1 😀.jpg";
    state.hasLastIndex = true;
    state.lastIndex = 2;
    state.gridAnchorRel = L" 锚点\\行 1.jpg";
    state.gridOffsetDip = 33.25;
    state.changedMs = 1200;
    bool written = false;
    REQUIRE(store.putBrowseState(id, state, &written, &error));
    CHECK(written);
    const std::string settingKey = "unicode.键";
    const std::string settingValue = "{\"标题\":\"富士山 🗻 与 东京\",\"值\":\"a\\\"b\"}";
    REQUIRE(store.setSetting(settingKey, settingValue, &error));
    CHECK(error.empty());

    // 关闭重开：全部原样往返
    store.close();
    REQUIRE(store.open(dir.dbPath(dbRelative), &error));
    auto record = store.findFolderById(id, &error);
    REQUIRE(record.has_value());
    CHECK(error.empty());
    CHECK_EQ(record->path, path);
    CHECK_EQ(record->pathKey, created->pathKey);
    CHECK_EQ(record->volumeFileKey, identity);
    CHECK(record->favorite);
    CHECK_EQ(record->alias, alias);
    CHECK(record->hasLastVisit);
    CHECK_EQ(record->lastVisitMs, static_cast<std::int64_t>(1000));

    const auto gotState = store.getBrowseState(id, &error);
    REQUIRE(gotState.has_value());
    CHECK(error.empty());
    CHECK(sameBrowseState(*gotState, state));
    CHECK_EQ(gotState->currentRel, state.currentRel);
    CHECK_EQ(gotState->gridAnchorRel, state.gridAnchorRel);
    CHECK_EQ(gotState->currentFileKey, state.currentFileKey);
    CHECK_EQ(store.getSetting(settingKey, &error), std::optional<std::string>(settingValue));
    CHECK(error.empty());

    // 重新关联到另一个 Unicode 路径：别名、进度、收藏保留
    const std::filesystem::path movedDir = dir.path() / L"新 位置 🚚" / L"东京 街头";
    REQUIRE(store.relinkFolder(id, movedDir.wstring(), identity, &error));
    CHECK(error.empty());
    record = store.findFolderById(id, &error);
    REQUIRE(record.has_value());
    CHECK_EQ(record->path, movedDir.wstring());
    CHECK_EQ(record->alias, alias);
    CHECK(record->favorite);
    const auto stateAfterRelink = store.getBrowseState(id, &error);
    REQUIRE(stateAfterRelink.has_value());
    CHECK(sameBrowseState(*stateAfterRelink, state));

    // 原文件仍在（存储层不碰图片目录）
    CHECK(std::filesystem::exists(photoDir / L"照片 1 😀.jpg"));
}

TEST_CASE(unicode, normalize_path_key_rules) {
    struct Case {
        const wchar_t* input;
        const wchar_t* expected;
    };
    const Case cases[] = {
        {L"D:\\Photos\\Trip", L"d:\\photos\\trip"},
        {L"d:/Photos/Trip/", L"d:\\photos\\trip"},
        {L"D:\\Photos\\\\Trip\\.\\Sub\\..", L"d:\\photos\\trip"},
        {L"D:\\", L"d:\\"},
        {L"D:/", L"d:\\"},
        {L"D:Photos\\Trip", L"d:photos\\trip"},
        {L"D:", L"d:"},
        {L"\\\\Server\\Share\\Dir\\", L"\\\\server\\share\\dir"},
        {L"//Server/Share/", L"\\\\server\\share"},
        {L"\\\\Server\\Share", L"\\\\server\\share"},
        {L"\\\\?\\D:\\Photos\\", L"\\\\?\\d:\\photos"},
        {L"Photos\\Trip", L"photos\\trip"},
        {L"..\\Photos", L"..\\photos"},
        {L"a\\..\\..\\b", L"..\\b"},
        {L"\\root\\..\\x", L"\\x"},
        {L"D:\\a\\..\\..\\b", L"d:\\b"},
        {L"D:\\a\\b\\..\\..\\..", L"d:\\"},
        {L"", L""},
        {L".", L""},
        {L"/", L"\\"},
        {L"D:\\.", L"d:\\"},
        {L"D:\\..", L"d:\\"},
        {L"D:\\ Photos \\", L"d:\\ photos "},
        {L"D:\\Straße\\ÄÖ", L"d:\\straße\\ÄÖ"},  // 仅 ASCII 小写；非 ASCII 原样保留
        {L"D:\\A B\\c.D", L"d:\\a b\\c.d"},
        {L"D:\\a\\%_[]", L"d:\\a\\%_[]"},
        {L"D:\\MixCase\\东京 街头\\🖼️", L"d:\\mixcase\\东京 街头\\🖼️"},
    };
    for (const Case& c : cases) {
        CHECK_EQ(LibraryStore::normalizePathKey(c.input), std::wstring(c.expected));
    }
    // 不访问文件系统：不存在的盘符/目录也照样规范化
    CHECK_EQ(LibraryStore::normalizePathKey(L"Z:\\definitely\\not\\here\\"), std::wstring(L"z:\\definitely\\not\\here"));
}

TEST_CASE(unicode, sql_special_characters_are_parameterized) {
    TempDir dir("unicode_sql");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const std::wstring p1 = L"D:\\Photos\\O'Brien; DROP TABLE folder;--\\100%_[x]";
    const std::wstring p2 = L"D:\\Photos\\\"双引号\"; DELETE FROM favorite; --";
    const std::wstring p3 = L"D:\\Photos\\comma, and space\\a-b";
    const std::int64_t id1 = TOUCH(store, p1, L"vol:'q';--", 1);
    const std::int64_t id2 = TOUCH(store, p2, L"", 2);
    const std::int64_t id3 = TOUCH(store, p3, L"vol:q2", 3);
    REQUIRE(id1 > 0);
    REQUIRE(id2 > 0);
    REQUIRE(id3 > 0);
    CHECK(id1 != id2);
    CHECK(id2 != id3);
    CHECK(id1 != id3);

    REQUIRE(store.addFavorite(id1, 10, &error));
    const std::wstring alias = L"); DELETE FROM favorite; -- 🖼️ '); DROP TABLE setting;--";
    REQUIRE(store.setFavoriteAlias(id1, alias, &error));
    BrowseStateRecord state;
    state.currentRel = L"x'); DROP TABLE browse_state;--\\图.jpg";
    state.changedMs = 20;
    bool written = false;
    REQUIRE(store.putBrowseState(id1, state, &written, &error));
    CHECK(written);
    const std::string weirdKey = "weird'key";
    const std::string weirdValue = "\"'); DROP TABLE setting;--\"";
    REQUIRE(store.setSetting(weirdKey, weirdValue, &error));
    CHECK(error.empty());

    // 所有内容原样保存，表结构未被破坏
    const auto r1 = store.findFolderByPath(p1, &error);
    REQUIRE(r1.has_value());
    CHECK_EQ(r1->id, id1);
    CHECK_EQ(r1->path, p1);
    CHECK_EQ(r1->volumeFileKey, std::wstring(L"vol:'q';--"));
    CHECK_EQ(r1->alias, alias);
    const auto r2 = store.findFolderByPath(p2, &error);
    REQUIRE(r2.has_value());
    CHECK_EQ(r2->id, id2);
    CHECK_EQ(r2->path, p2);
    const auto r3 = store.findFolderByPath(p3, &error);
    REQUIRE(r3.has_value());
    CHECK_EQ(r3->id, id3);
    const auto gotState = store.getBrowseState(id1, &error);
    REQUIRE(gotState.has_value());
    CHECK_EQ(gotState->currentRel, state.currentRel);
    CHECK_EQ(store.getSetting(weirdKey, &error), std::optional<std::string>(weirdValue));
    CHECK(error.empty());

    // 通配符字符（% _ [ ]）按普通字符精确匹配，不当作 LIKE 模式
    CHECK_FALSE(store.findFolderByPath(L"D:\\Photos\\100X_[x]", &error).has_value());
    CHECK(error.empty());
    CHECK(store.findFolderByPath(L"D:\\Photos\\O'Brien; DROP TABLE folder;--\\100%_[x]", &error).has_value());

    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(3));
        CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.countRows("setting"), static_cast<std::int64_t>(1));
    }

    // 取消收藏后其它表仍完好（true 的语义是只删 favorite 行）
    REQUIRE(store.removeFavorite(id1, &error));
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(3));
        CHECK_EQ(raw.countRows("favorite"), static_cast<std::int64_t>(0));
        CHECK_EQ(raw.countRows("browse_state"), static_cast<std::int64_t>(1));
        CHECK_EQ(raw.countRows("setting"), static_cast<std::int64_t>(1));
    }
}
