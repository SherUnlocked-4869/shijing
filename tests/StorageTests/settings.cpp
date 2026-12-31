// 拾景 · StorageTests：setting（缺省值、类型化往返、通用 JSON 键值、容错解析）。
#include "TestSupport.h"

#include <cmath>
#include <limits>
#include <string>

using namespace shijing::storage;
using namespace shijing::test;

TEST_CASE(settings, defaults_when_missing) {
    TempDir dir("settings_defaults");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const SettingsSnapshot snapshot = store.loadSettings(&error);
    CHECK(error.empty());
    CHECK_EQ(snapshot.theme, std::string("system"));
    CHECK_EQ(snapshot.historyEnabled, true);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(0));
    CHECK_FALSE(snapshot.lastBrowserFolderId.has_value());
    CHECK_EQ(snapshot.sidebarWidthDip, 184.0);
    CHECK_EQ(snapshot.background, std::string("checkerboard"));
    CHECK_EQ(snapshot.lockViewport, false);
    CHECK_EQ(snapshot.diskCacheEnabled, true);

    for (const std::string_view key : {kSettingTheme, kSettingHistoryEnabled, kSettingHistoryEpoch,
                                       kSettingLastBrowserFolderId, kSettingSidebarWidthDip, kSettingBackground,
                                       kSettingLockViewport, kSettingDiskCacheEnabled}) {
        error.clear();
        CHECK_FALSE(store.getSetting(std::string(key), &error).has_value());
        CHECK(error.empty());
    }
    error.clear();
    CHECK_FALSE(store.getSetting("no.such.key", &error).has_value());
    CHECK(error.empty());
    error.clear();
    CHECK_FALSE(store.getSetting("", &error).has_value());
    CHECK(error.empty());

    // loadSettings 只读：不把缺省值写回数据库
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("setting"), static_cast<std::int64_t>(0));
    }
}

TEST_CASE(settings, round_trip_all_keys_and_persistence) {
    TempDir dir("settings_roundtrip");
    const auto dbFile = dir.file(L"library.db");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dbFile.wstring(), &error));
    const std::int64_t folderId = TOUCH(store, L"D:\\Settings\\Folder", L"", 100);
    REQUIRE(folderId > 0);
    REQUIRE(store.addFavorite(folderId, 110, &error));  // 收藏在关闭历史时保留（用于验证启动指针重新写入）

    // 非法取值被拒绝且不改变旧值
    error = "sentinel";
    CHECK_FALSE(store.setTheme("neon", &error));
    CHECK(!error.empty());
    CHECK_FALSE(store.getSetting("theme", &error).has_value());
    error = "sentinel";
    CHECK_FALSE(store.setBackground("transparent", &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.setSidebarWidth(-1.0, &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.setSidebarWidth(std::numeric_limits<double>::quiet_NaN(), &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.setSidebarWidth(std::numeric_limits<double>::infinity(), &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.setLastBrowserFolder(999999, &error));
    CHECK(!error.empty());
    error.clear();

    for (const char* theme : {"system", "light", "dark"}) {
        error.clear();
        REQUIRE(store.setTheme(theme, &error));
        CHECK(error.empty());
        CHECK_EQ(store.loadSettings(&error).theme, std::string(theme));
    }
    REQUIRE(store.setTheme("light", &error));

    for (const char* background : {"checkerboard", "white", "black"}) {
        error.clear();
        REQUIRE(store.setBackground(background, &error));
        CHECK(error.empty());
        CHECK_EQ(store.loadSettings(&error).background, std::string(background));
    }
    REQUIRE(store.setBackground("black", &error));

    REQUIRE(store.setSidebarWidth(0.0, &error));
    CHECK_EQ(store.loadSettings(&error).sidebarWidthDip, 0.0);
    REQUIRE(store.setSidebarWidth(320.0, &error));
    CHECK_EQ(store.loadSettings(&error).sidebarWidthDip, 320.0);
    REQUIRE(store.setSidebarWidth(260.5, &error));
    CHECK_EQ(store.loadSettings(&error).sidebarWidthDip, 260.5);

    REQUIRE(store.setLockViewport(true, &error));
    REQUIRE(store.setDiskCacheEnabled(false, &error));
    REQUIRE(store.setLastBrowserFolder(folderId, &error));
    CHECK(error.empty());

    // 关闭历史：顺带清理并递增纪元、清除启动指针（详见 history 组）；重新开启后再写回指针
    REQUIRE(store.setHistoryEnabled(false, &error));
    SettingsSnapshot snapshot = store.loadSettings(&error);
    CHECK(error.empty());
    CHECK_EQ(snapshot.historyEnabled, false);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(1));
    CHECK_FALSE(snapshot.lastBrowserFolderId.has_value());
    REQUIRE(store.setHistoryEnabled(true, &error));
    snapshot = store.loadSettings(&error);
    CHECK_EQ(snapshot.historyEnabled, true);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(1));
    REQUIRE(store.setLastBrowserFolder(folderId, &error));

    snapshot = store.loadSettings(&error);
    CHECK(error.empty());
    CHECK_EQ(snapshot.theme, std::string("light"));
    CHECK_EQ(snapshot.historyEnabled, true);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(1));
    CHECK(snapshot.lastBrowserFolderId.has_value());
    CHECK_EQ(*snapshot.lastBrowserFolderId, folderId);
    CHECK_EQ(snapshot.sidebarWidthDip, 260.5);
    CHECK_EQ(snapshot.background, std::string("black"));
    CHECK_EQ(snapshot.lockViewport, true);
    CHECK_EQ(snapshot.diskCacheEnabled, false);

    // 原始 value_json 是合法 JSON 文本
    CHECK_EQ(store.getSetting("theme", &error), std::optional<std::string>("\"light\""));
    CHECK_EQ(store.getSetting("historyEnabled", &error), std::optional<std::string>("true"));
    CHECK_EQ(store.getSetting("historyEpoch", &error), std::optional<std::string>("1"));
    CHECK_EQ(store.getSetting("lastBrowserFolderId", &error), std::optional<std::string>(std::to_string(folderId)));
    CHECK_EQ(store.getSetting("sidebarWidthDip", &error), std::optional<std::string>("260.5"));
    CHECK_EQ(store.getSetting("background", &error), std::optional<std::string>("\"black\""));
    CHECK_EQ(store.getSetting("lockViewport", &error), std::optional<std::string>("true"));
    CHECK_EQ(store.getSetting("diskCacheEnabled", &error), std::optional<std::string>("false"));
    CHECK(error.empty());

    // 关闭重开：全部保留
    store.close();
    REQUIRE(store.open(dbFile.wstring(), &error));
    snapshot = store.loadSettings(&error);
    CHECK(error.empty());
    CHECK_EQ(snapshot.theme, std::string("light"));
    CHECK_EQ(snapshot.historyEnabled, true);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(1));
    REQUIRE(snapshot.lastBrowserFolderId.has_value());
    CHECK_EQ(*snapshot.lastBrowserFolderId, folderId);
    CHECK_EQ(snapshot.sidebarWidthDip, 260.5);
    CHECK_EQ(snapshot.background, std::string("black"));
    CHECK_EQ(snapshot.lockViewport, true);
    CHECK_EQ(snapshot.diskCacheEnabled, false);

    // 清除启动指针
    REQUIRE(store.setLastBrowserFolder(std::nullopt, &error));
    CHECK_FALSE(store.loadSettings(&error).lastBrowserFolderId.has_value());
    CHECK_FALSE(store.getSetting("lastBrowserFolderId", &error).has_value());
    CHECK(error.empty());
    store.close();
    REQUIRE(store.open(dbFile.wstring(), &error));
    CHECK_FALSE(store.loadSettings(&error).lastBrowserFolderId.has_value());
}

TEST_CASE(settings, generic_setting_round_trip_and_unicode) {
    TempDir dir("settings_generic");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));

    const std::string json = "{\"标题\":\"富士山 🗻 与 东京\",\"值\":\"a\\\"b\",\"列表\":[1,2,3],\"嵌套\":{\"ok\":true}}";
    REQUIRE(store.setSetting("unicode.键", json, &error));
    CHECK(error.empty());
    CHECK_EQ(store.getSetting("unicode.键", &error), std::optional<std::string>(json));
    CHECK(error.empty());

    REQUIRE(store.setSetting("unicode.键", "true", &error));  // 覆盖
    CHECK_EQ(store.getSetting("unicode.键", &error), std::optional<std::string>("true"));
    REQUIRE(store.setSetting("nullable", "null", &error));
    CHECK_EQ(store.getSetting("nullable", &error), std::optional<std::string>("null"));
    CHECK(error.empty());

    // 键与值都按参数绑定：SQL 元字符原样存取，不影响任何表
    const std::string weirdKey = "x' OR '1'='1";
    const std::string weirdValue = "\"'); DROP TABLE setting;-- 🖼️\"";
    REQUIRE(store.setSetting(weirdKey, weirdValue, &error));
    CHECK_EQ(store.getSetting(weirdKey, &error), std::optional<std::string>(weirdValue));
    CHECK_FALSE(store.getSetting("x", &error).has_value());
    CHECK_FALSE(store.getSetting("' OR '1'='1", &error).has_value());
    CHECK(error.empty());

    // 非法入参
    error = "sentinel";
    CHECK_FALSE(store.setSetting("", "1", &error));
    CHECK(!error.empty());
    error = "sentinel";
    CHECK_FALSE(store.setSetting("somekey", "", &error));
    CHECK(!error.empty());

    // 通用原始写入会被类型化读取采用；非法 JSON 则回退缺省值
    REQUIRE(store.setSetting("theme", "\"dark\"", &error));
    CHECK_EQ(store.loadSettings(&error).theme, std::string("dark"));
    CHECK(error.empty());
    REQUIRE(store.setSetting("sidebarWidthDip", "200.25", &error));
    CHECK_EQ(store.loadSettings(&error).sidebarWidthDip, 200.25);
    REQUIRE(store.setSetting("theme", "\"neon\"", &error));
    CHECK_EQ(store.loadSettings(&error).theme, std::string("system"));

    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("setting"), static_cast<std::int64_t>(5));
        CHECK_EQ(raw.countRows("folder"), static_cast<std::int64_t>(0));
    }

    store.close();
    REQUIRE(store.open(dir.dbPath(), &error));
    CHECK_EQ(store.getSetting(weirdKey, &error), std::optional<std::string>(weirdValue));
    CHECK_EQ(store.getSetting("unicode.键", &error), std::optional<std::string>("true"));
}

TEST_CASE(settings, malformed_values_fall_back_to_defaults) {
    TempDir dir("settings_malformed");
    LibraryStore store;
    std::string error;
    REQUIRE(store.open(dir.dbPath(), &error));
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        REQUIRE(raw.exec("INSERT INTO setting (key, value_json) VALUES "
                         "('theme', 'neon'), ('historyEnabled', 'maybe'), ('historyEpoch', 'abc'), "
                         "('lastBrowserFolderId', '{}'), ('sidebarWidthDip', '-5'), ('background', '42'), "
                         "('lockViewport', ''), ('diskCacheEnabled', 'null')"));
    }
    error = "sentinel";
    SettingsSnapshot snapshot = store.loadSettings(&error);
    CHECK(error.empty());
    CHECK_EQ(snapshot.theme, std::string("system"));
    CHECK_EQ(snapshot.historyEnabled, true);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(0));
    CHECK_FALSE(snapshot.lastBrowserFolderId.has_value());
    CHECK_EQ(snapshot.sidebarWidthDip, 184.0);
    CHECK_EQ(snapshot.background, std::string("checkerboard"));
    CHECK_EQ(snapshot.lockViewport, false);
    CHECK_EQ(snapshot.diskCacheEnabled, true);

    // 容错解析：1/0 当布尔、带引号的数字/字符串仍是合法旧写法
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        REQUIRE(raw.exec("UPDATE setting SET value_json = '1' WHERE key = 'historyEnabled';"
                         "UPDATE setting SET value_json = '\"7\"' WHERE key = 'historyEpoch';"
                         "UPDATE setting SET value_json = '9' WHERE key = 'lastBrowserFolderId';"
                         "UPDATE setting SET value_json = '\"210.5\"' WHERE key = 'sidebarWidthDip';"
                         "UPDATE setting SET value_json = '0' WHERE key = 'lockViewport';"
                         "UPDATE setting SET value_json = '0' WHERE key = 'diskCacheEnabled';"
                         "UPDATE setting SET value_json = '\"white\"' WHERE key = 'background';"
                         "UPDATE setting SET value_json = '\"dark\"' WHERE key = 'theme';"));
    }
    snapshot = store.loadSettings(&error);
    CHECK(error.empty());
    CHECK_EQ(snapshot.theme, std::string("dark"));
    CHECK_EQ(snapshot.historyEnabled, true);
    CHECK_EQ(snapshot.historyEpoch, static_cast<std::int64_t>(7));
    CHECK(snapshot.lastBrowserFolderId.has_value());
    CHECK_EQ(*snapshot.lastBrowserFolderId, static_cast<std::int64_t>(9));
    CHECK_EQ(snapshot.sidebarWidthDip, 210.5);
    CHECK_EQ(snapshot.background, std::string("white"));
    CHECK_EQ(snapshot.lockViewport, false);
    CHECK_EQ(snapshot.diskCacheEnabled, false);

    // loadSettings 不清除/改写这些行
    {
        RawDb raw(dir.file(L"library.db"));
        REQUIRE(raw.ok());
        CHECK_EQ(raw.countRows("setting"), static_cast<std::int64_t>(8));
    }
}
