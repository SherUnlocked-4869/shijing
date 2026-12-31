#include "shijing/navigation.h"

#include "shijing/viewport.h"
#include "test_harness.h"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace {

using shijing::DeferredNavigation;
using shijing::FileEntry;
using shijing::FileRevision;
using shijing::ImageFormat;
using shijing::NavKey;
using shijing::ResolutionResult;
using shijing::SortField;
using shijing::SortSpec;
using shijing::Viewport;

FileEntry makeEntry(const std::wstring& name, const std::wstring& relativePath, std::int64_t modifiedMs,
                     std::int64_t size, const std::wstring& identityKey = std::wstring()) {
    FileEntry e;
    e.name = name;
    e.path = L"C:/photos/" + relativePath;
    e.relativePath = relativePath;
    e.revision.identityKey = identityKey;
    e.revision.relativePath = relativePath;
    e.revision.modifiedMs = modifiedMs;
    e.revision.size = size;
    return e;
}

void expectNames(testing::Context& ctx, const std::vector<FileEntry>& entries,
                 std::initializer_list<const wchar_t*> expected, const char* file, int line, const char* expression) {
    bool ok = entries.size() == expected.size();
    if (ok) {
        std::size_t i = 0;
        for (const wchar_t* name : expected) {
            if (entries[i].name != name) {
                ok = false;
                break;
            }
            ++i;
        }
    }
    ++ctx.checks;
    if (!ok) {
        ++ctx.failures;
        std::printf("  [FAIL] %s:%d: %s order mismatch; actual:", file, line, expression);
        for (const FileEntry& e : entries) {
            std::printf(" [%ls]", e.name.c_str());
        }
        std::printf("\n");
    }
}

#define CHECK_NAMES(ctx, entries, ...) expectNames((ctx), (entries), {__VA_ARGS__}, __FILE__, __LINE__, #entries)

void testNaturalCompare(testing::Context& ctx) {
    CHECK(ctx, shijing::naturalCompare(L"IMG_2.jpg", L"IMG_10.jpg") < 0);
    CHECK(ctx, shijing::naturalCompare(L"IMG_10.jpg", L"IMG_2.jpg") > 0);
    CHECK(ctx, shijing::naturalCompare(L"IMG_2.jpg", L"IMG_2.jpg") == 0);
    CHECK(ctx, shijing::naturalCompare(L"img_2.jpg", L"IMG_10.jpg") < 0); // 忽略大小写
    CHECK(ctx, shijing::naturalCompare(L"file9", L"file10") < 0);
    CHECK(ctx, shijing::naturalCompare(L"a", L"A") > 0); // 平局回退原文：'A' 在 'a' 前
    CHECK(ctx, shijing::naturalCompare(L"A", L"a") < 0);
    CHECK(ctx, shijing::naturalCompare(L"alpha", L"ALPHA") > 0);

    // 前导零：数值相等时按原文回退，'0' 在 '2' 前。
    CHECK(ctx, shijing::naturalCompare(L"IMG_02.jpg", L"IMG_2.jpg") < 0);
    CHECK(ctx, shijing::naturalCompare(L"IMG_002.jpg", L"IMG_02.jpg") < 0);
    CHECK(ctx, shijing::naturalCompare(L"a1", L"a01") > 0); // 回退原文：'0' 在 '1' 前
    // 数字段相等后继续比较后续字符，而不是立即回退原文。
    CHECK(ctx, shijing::naturalCompare(L"a2b", L"a02c") < 0);
    CHECK(ctx, shijing::naturalCompare(L"file9x", L"file09y") < 0);

    // 前缀与长度。
    CHECK(ctx, shijing::naturalCompare(L"file1", L"file1a") < 0);
    CHECK(ctx, shijing::naturalCompare(L"", L"") == 0);
    CHECK(ctx, shijing::naturalCompare(L"", L"a") < 0);
    CHECK(ctx, shijing::naturalCompare(L"abc", L"abd") < 0);
    CHECK(ctx, shijing::naturalCompare(L"a", L"1") > 0);

    // 任意长数字不会溢出：逐位比较。
    CHECK(ctx, shijing::naturalCompare(L"a0000000000000000000000000002", L"a10") < 0);
    CHECK(ctx, shijing::naturalCompare(L"a18446744073709551616", L"a18446744073709551615") > 0);

    // Unicode/中文文件名。
    CHECK(ctx, shijing::naturalCompare(L"照片2.jpg", L"照片10.jpg") < 0);
    CHECK(ctx, shijing::naturalCompare(L"照片10.jpg", L"照片2.jpg") > 0);
    CHECK(ctx, shijing::naturalCompare(L"相片1.jpg", L"照片1.jpg") > 0);
    CHECK(ctx, shijing::naturalCompare(L"照片", L"照片2") < 0);
    CHECK(ctx, shijing::naturalCompare(L"照片 2.jpg", L"照片 10.jpg") < 0);
}

void testSortByName(testing::Context& ctx) {
    std::vector<FileEntry> entries = {
        makeEntry(L"IMG_10.jpg", L"IMG_10.jpg", 0, 0),
        makeEntry(L"IMG_2.png", L"IMG_2.png", 0, 0),
        makeEntry(L"IMG_1.jpg", L"IMG_1.jpg", 0, 0),
        makeEntry(L"IMG_11.jpg", L"IMG_11.jpg", 0, 0),
    };
    shijing::sortEntries(entries, SortSpec{SortField::Name, false});
    CHECK_NAMES(ctx, entries, L"IMG_1.jpg", L"IMG_2.png", L"IMG_10.jpg", L"IMG_11.jpg");

    shijing::sortEntries(entries, SortSpec{SortField::Name, true});
    CHECK_NAMES(ctx, entries, L"IMG_11.jpg", L"IMG_10.jpg", L"IMG_2.png", L"IMG_1.jpg");

    // 大小写：忽略大小写比较，平局回退原文，大写在前。
    std::vector<FileEntry> mixedCase = {
        makeEntry(L"b.jpg", L"b.jpg", 0, 0),
        makeEntry(L"A.jpg", L"A.jpg", 0, 0),
        makeEntry(L"a.jpg", L"a.jpg", 0, 0),
        makeEntry(L"B.jpg", L"B.jpg", 0, 0),
    };
    shijing::sortEntries(mixedCase, SortSpec{SortField::Name, false});
    CHECK_NAMES(ctx, mixedCase, L"A.jpg", L"a.jpg", L"B.jpg", L"b.jpg");
    shijing::sortEntries(mixedCase, SortSpec{SortField::Name, true});
    CHECK_NAMES(ctx, mixedCase, L"b.jpg", L"B.jpg", L"a.jpg", L"A.jpg");

    // 名称相同（忽略大小写后也相同）时，平局用规范化相对路径升序，与主排序方向无关。
    std::vector<FileEntry> tied = {
        makeEntry(L"same.jpg", L"dirB\\same.jpg", 0, 0),
        makeEntry(L"same.jpg", L"dirA/./same.jpg", 0, 0),
    };
    shijing::sortEntries(tied, SortSpec{SortField::Name, false});
    CHECK(ctx, tied[0].relativePath == L"dirA/./same.jpg");
    CHECK(ctx, tied[1].relativePath == L"dirB\\same.jpg");
    shijing::sortEntries(tied, SortSpec{SortField::Name, true});
    CHECK(ctx, tied[0].relativePath == L"dirA/./same.jpg");
    CHECK(ctx, tied[1].relativePath == L"dirB\\same.jpg");
}

void testSortByModifiedAndSize(testing::Context& ctx) {
    // 修改时间相同：始终用自然文件名升序打破平局。
    std::vector<FileEntry> modified = {
        makeEntry(L"IMG_10.jpg", L"IMG_10.jpg", 200, 10),
        makeEntry(L"IMG_2.png", L"IMG_2.png", 100, 10),
        makeEntry(L"IMG_1.jpg", L"IMG_1.jpg", 200, 10),
        makeEntry(L"IMG_11.jpg", L"IMG_11.jpg", 100, 10),
    };
    shijing::sortEntries(modified, SortSpec{SortField::Modified, false});
    CHECK_NAMES(ctx, modified, L"IMG_2.png", L"IMG_11.jpg", L"IMG_1.jpg", L"IMG_10.jpg");
    shijing::sortEntries(modified, SortSpec{SortField::Modified, true});
    CHECK_NAMES(ctx, modified, L"IMG_1.jpg", L"IMG_10.jpg", L"IMG_2.png", L"IMG_11.jpg");

    // 大小相同：始终用自然文件名升序打破平局。
    std::vector<FileEntry> bySize = {
        makeEntry(L"IMG_10.jpg", L"IMG_10.jpg", 0, 300),
        makeEntry(L"IMG_2.png", L"IMG_2.png", 0, 100),
        makeEntry(L"IMG_1.jpg", L"IMG_1.jpg", 0, 300),
        makeEntry(L"IMG_11.jpg", L"IMG_11.jpg", 0, 200),
    };
    shijing::sortEntries(bySize, SortSpec{SortField::Size, false});
    CHECK_NAMES(ctx, bySize, L"IMG_2.png", L"IMG_11.jpg", L"IMG_1.jpg", L"IMG_10.jpg");
    shijing::sortEntries(bySize, SortSpec{SortField::Size, true});
    CHECK_NAMES(ctx, bySize, L"IMG_1.jpg", L"IMG_10.jpg", L"IMG_11.jpg", L"IMG_2.png");

    // 主键与文件名都相同：用规范化相对路径（统一分隔符、去掉 '.'）打破平局。
    std::vector<FileEntry> tiedByPath = {
        makeEntry(L"x.jpg", L"dirB\\x.jpg", 500, 10),
        makeEntry(L"x.jpg", L"dirA/./x.jpg", 500, 10),
    };
    shijing::sortEntries(tiedByPath, SortSpec{SortField::Size, true});
    CHECK(ctx, tiedByPath[0].relativePath == L"dirA/./x.jpg");
    CHECK(ctx, tiedByPath[1].relativePath == L"dirB\\x.jpg");
    shijing::sortEntries(tiedByPath, SortSpec{SortField::Modified, false});
    CHECK(ctx, tiedByPath[0].relativePath == L"dirA/./x.jpg");
    CHECK(ctx, tiedByPath[1].relativePath == L"dirB\\x.jpg");

    // 全部同值时保持所有条目，不丢项。
    std::vector<FileEntry> identical = {
        makeEntry(L"same.jpg", L"a/same.jpg", 1, 1),
        makeEntry(L"same.jpg", L"b/same.jpg", 1, 1),
        makeEntry(L"same.jpg", L"c/same.jpg", 1, 1),
    };
    shijing::sortEntries(identical, SortSpec{SortField::Size, false});
    CHECK(ctx, identical.size() == 3u);
    CHECK_NAMES(ctx, identical, L"same.jpg", L"same.jpg", L"same.jpg");
    CHECK(ctx, identical[0].relativePath == L"a/same.jpg");
    CHECK(ctx, identical[1].relativePath == L"b/same.jpg");
    CHECK(ctx, identical[2].relativePath == L"c/same.jpg");
}

void testT03Navigation(testing::Context& ctx) {
    // 列表 [IMG_1.jpg, IMG_2.png, IMG_10.jpg, IMG_11.jpg] 自然排序。
    std::vector<FileEntry> entries = {
        makeEntry(L"IMG_11.jpg", L"IMG_11.jpg", 400, 40, L"ID-11"),
        makeEntry(L"IMG_10.jpg", L"IMG_10.jpg", 300, 30, L"ID-10"),
        makeEntry(L"IMG_2.png", L"IMG_2.png", 200, 20, L"ID-2"),
        makeEntry(L"IMG_1.jpg", L"IMG_1.jpg", 100, 10, L"ID-1"),
    };
    shijing::sortEntries(entries, SortSpec{SortField::Name, false});
    CHECK_NAMES(ctx, entries, L"IMG_1.jpg", L"IMG_2.png", L"IMG_10.jpg", L"IMG_11.jpg");

    // 从 1 连按右键：1→2→10→11，再按停在 11。
    int index = 0;
    index = shijing::applyNavigation(index, 4, NavKey::Next);
    CHECK(ctx, index == 1);
    index = shijing::applyNavigation(index, 4, NavKey::Next);
    CHECK(ctx, index == 2);
    index = shijing::applyNavigation(index, 4, NavKey::Next);
    CHECK(ctx, index == 3);
    index = shijing::applyNavigation(index, 4, NavKey::Next);
    CHECK(ctx, index == 3);
    CHECK(ctx, entries[static_cast<std::size_t>(index)].name == L"IMG_11.jpg");

    // 向左退到头，在首项继续向左仍停在 1。
    index = shijing::applyNavigation(index, 4, NavKey::Previous);
    CHECK(ctx, index == 2);
    index = shijing::applyNavigation(index, 4, NavKey::Previous);
    CHECK(ctx, index == 1);
    index = shijing::applyNavigation(index, 4, NavKey::Previous);
    CHECK(ctx, index == 0);
    index = shijing::applyNavigation(index, 4, NavKey::Previous);
    CHECK(ctx, index == 0);
    CHECK(ctx, entries[static_cast<std::size_t>(index)].name == L"IMG_1.jpg");

    // First / Last。
    CHECK(ctx, shijing::applyNavigation(2, 4, NavKey::First) == 0);
    CHECK(ctx, shijing::applyNavigation(1, 4, NavKey::Last) == 3);
    CHECK(ctx, shijing::applyNavigation(0, 4, NavKey::First) == 0);
    CHECK(ctx, shijing::applyNavigation(3, 4, NavKey::Last) == 3);

    // 空列表/单元素。
    CHECK(ctx, shijing::applyNavigation(0, 0, NavKey::Next) == -1);
    CHECK(ctx, shijing::applyNavigation(0, 0, NavKey::Previous) == -1);
    CHECK(ctx, shijing::applyNavigation(0, 0, NavKey::First) == -1);
    CHECK(ctx, shijing::applyNavigation(0, 0, NavKey::Last) == -1);
    CHECK(ctx, shijing::applyNavigation(0, -4, NavKey::Next) == -1);
    CHECK(ctx, shijing::applyNavigation(0, 1, NavKey::Next) == 0);
    CHECK(ctx, shijing::applyNavigation(0, 1, NavKey::Previous) == 0);
    CHECK(ctx, shijing::applyNavigation(0, 1, NavKey::First) == 0);
    CHECK(ctx, shijing::applyNavigation(0, 1, NavKey::Last) == 0);

    // 排序变化不改变当前项身份：以身份重新定位，而不是沿用旧下标。
    // 当前（升序名称）第 3 项是 IMG_10；切到降序名称后它应在下标 1。
    const std::wstring keptIdentity = entries[2].revision.identityKey;
    const std::wstring keptPath = entries[2].relativePath;
    CHECK(ctx, keptIdentity == L"ID-10");
    shijing::sortEntries(entries, SortSpec{SortField::Name, true});
    CHECK_NAMES(ctx, entries, L"IMG_11.jpg", L"IMG_10.jpg", L"IMG_2.png", L"IMG_1.jpg");
    ResolutionResult kept = shijing::resolveSelection(entries, keptIdentity, keptPath, 2);
    CHECK(ctx, kept.found);
    CHECK(ctx, kept.index == 1);
    CHECK(ctx, !kept.usedSuccessorFallback);
    CHECK(ctx, entries[1].name == L"IMG_10.jpg");
    CHECK(ctx, entries[1].revision.identityKey == L"ID-10");

    // 改按大小降序：IMG_10 仍在下标 1。
    shijing::sortEntries(entries, SortSpec{SortField::Size, true});
    CHECK_NAMES(ctx, entries, L"IMG_11.jpg", L"IMG_10.jpg", L"IMG_2.png", L"IMG_1.jpg");
    kept = shijing::resolveSelection(entries, keptIdentity, keptPath, 1);
    CHECK(ctx, kept.found);
    CHECK(ctx, kept.index == 1);
    CHECK(ctx, entries[1].revision.identityKey == L"ID-10");

    // 改按修改时间升序：IMG_10 移到下标 2，身份仍能找回。
    shijing::sortEntries(entries, SortSpec{SortField::Modified, false});
    CHECK_NAMES(ctx, entries, L"IMG_1.jpg", L"IMG_2.png", L"IMG_10.jpg", L"IMG_11.jpg");
    kept = shijing::resolveSelection(entries, keptIdentity, keptPath, 1);
    CHECK(ctx, kept.found);
    CHECK(ctx, kept.index == 2);
    CHECK(ctx, entries[2].name == L"IMG_10.jpg");
    CHECK(ctx, entries[2].revision.identityKey == L"ID-10");

    // 换列宽属于 App 网格布局；Core 侧用视口尺寸变化验证布局变化不影响当前项身份解析。
    Viewport layout;
    layout.setViewport(1200.0, 900.0);
    layout.setImage(4000.0, 3000.0);
    layout.zoomTo(0.5, 600.0, 450.0);
    layout.setViewport(800.0, 900.0);
    const ResolutionResult afterLayout = shijing::resolveSelection(entries, keptIdentity, keptPath, 2);
    CHECK(ctx, afterLayout.found);
    CHECK(ctx, afterLayout.index == 2);
    CHECK(ctx, entries[2].revision.identityKey == L"ID-10");
}

void testDeferredNavigation(testing::Context& ctx) {
    // 扫描未完成时在首项依次按左、右：左在首项被截停，右切到第二项，只切换一次。
    const std::vector<NavKey> leftRight = {NavKey::Previous, NavKey::Next};
    CHECK(ctx, shijing::applyDeferredNavigation(0, 4, leftRight) == 1);
    CHECK(ctx, shijing::applyDeferredNavigation(0, 4, std::vector<NavKey>{NavKey::Next, NavKey::Next, NavKey::Next,
                                                                           NavKey::Next, NavKey::Next}) == 3);
    const std::vector<NavKey> leftLeftRight = {NavKey::Previous, NavKey::Previous, NavKey::Next};
    CHECK(ctx, shijing::applyDeferredNavigation(0, 4, leftLeftRight) == 1);
    const std::vector<NavKey> rightRightRightLeft = {NavKey::Next, NavKey::Next, NavKey::Next, NavKey::Previous};
    CHECK(ctx, shijing::applyDeferredNavigation(0, 4, rightRightRightLeft) == 2);
    const std::vector<NavKey> emptyKeys;
    CHECK(ctx, shijing::applyDeferredNavigation(0, 4, emptyKeys) == 0);
    CHECK(ctx, shijing::applyDeferredNavigation(0, 0, leftRight) == -1);
    CHECK(ctx, shijing::applyDeferredNavigation(0, -1, leftRight) == -1);
    CHECK(ctx, shijing::applyDeferredNavigation(2, 1, leftRight) == 0);

    // DeferredNavigation：queue 顺序、takeAll 取走并清空、clear 清空。
    DeferredNavigation deferred;
    CHECK(ctx, deferred.empty());
    CHECK(ctx, deferred.size() == 0u);
    const std::vector<NavKey> none = deferred.takeAll();
    CHECK(ctx, none.empty());
    CHECK(ctx, deferred.empty());

    deferred.queue(NavKey::Previous);
    deferred.queue(NavKey::Next);
    deferred.queue(NavKey::Next);
    CHECK(ctx, !deferred.empty());
    CHECK(ctx, deferred.size() == 3u);
    const std::vector<NavKey> keys = deferred.takeAll();
    CHECK(ctx, keys.size() == 3u);
    CHECK(ctx, keys[0] == NavKey::Previous);
    CHECK(ctx, keys[1] == NavKey::Next);
    CHECK(ctx, keys[2] == NavKey::Next);
    CHECK(ctx, deferred.empty());
    CHECK(ctx, deferred.size() == 0u);
    CHECK(ctx, shijing::applyDeferredNavigation(0, 4, keys) == 2); // 左(截停) → 右 → 右
    const std::vector<NavKey> afterTake = deferred.takeAll();
    CHECK(ctx, afterTake.empty());

    deferred.queue(NavKey::Next);
    deferred.clear();
    CHECK(ctx, deferred.empty());
    CHECK(ctx, deferred.size() == 0u);
    deferred.queue(NavKey::Previous);
    deferred.queue(NavKey::Next);
    const std::vector<NavKey> again = deferred.takeAll();
    CHECK(ctx, again.size() == 2u);
    CHECK(ctx, again[0] == NavKey::Previous);
    CHECK(ctx, again[1] == NavKey::Next);
    CHECK(ctx, deferred.empty());
}

void testResolveSelection(testing::Context& ctx) {
    const std::vector<FileEntry> entries = {
        makeEntry(L"IMG_1.jpg", L"dir/IMG_1.jpg", 100, 10, L"ID-1"),
        makeEntry(L"IMG_2.png", L"dir/IMG_2.png", 200, 20, L"ID-2"),
        makeEntry(L"IMG_10.jpg", L"dir/IMG_10.jpg", 300, 30, L"ID-10"),
    };

    // 身份优先。
    ResolutionResult result = shijing::resolveSelection(entries, L"ID-2", L"dir/none.jpg", 0);
    CHECK(ctx, result.found);
    CHECK(ctx, result.index == 1);
    CHECK(ctx, !result.usedSuccessorFallback);

    // 身份命中优先于相对路径命中。
    const std::vector<FileEntry> priority = {
        makeEntry(L"IMG_2.png", L"sub/IMG_2.png", 0, 1, L"ID-A"),
        makeEntry(L"IMG_2.png", L"dir/IMG_2.png", 0, 1, L"ID-B"),
    };
    result = shijing::resolveSelection(priority, L"ID-A", L"dir/IMG_2.png", 0);
    CHECK(ctx, result.found);
    CHECK(ctx, result.index == 0);
    CHECK(ctx, !result.usedSuccessorFallback);
    result = shijing::resolveSelection(priority, L"ID-B", L"sub/IMG_2.png", 0);
    CHECK(ctx, result.found);
    CHECK(ctx, result.index == 1);

    // 身份找不到时用规范化相对路径（统一分隔符、去掉 '.'、折叠重复分隔符）。
    result = shijing::resolveSelection(priority, L"ID-MISSING", L"dir/IMG_2.png", 0);
    CHECK(ctx, result.found);
    CHECK(ctx, result.index == 1);
    CHECK(ctx, !result.usedSuccessorFallback);
    result = shijing::resolveSelection(entries, L"", L"dir\\IMG_10.jpg", 0);
    CHECK(ctx, result.found);
    CHECK(ctx, result.index == 2);
    result = shijing::resolveSelection(entries, L"ID-NOPE", L"dir/./IMG_2.png", 0);
    CHECK(ctx, result.found);
    CHECK(ctx, result.index == 1);
    result = shijing::resolveSelection(entries, L"ID-NOPE", L"dir//IMG_1.jpg", 0);
    CHECK(ctx, result.found);
    CHECK(ctx, result.index == 0);

    // 空身份不能匹配任何条目；仍可回退到相对路径。
    const std::vector<FileEntry> noIds = {
        makeEntry(L"a.jpg", L"a.jpg", 0, 1, L""),
        makeEntry(L"b.jpg", L"b.jpg", 0, 1, L""),
    };
    result = shijing::resolveSelection(noIds, L"", L"b.jpg", 0);
    CHECK(ctx, result.found);
    CHECK(ctx, result.index == 1);
    CHECK(ctx, !result.usedSuccessorFallback);

    // 找不到：取旧位置后继（旧下标处的新条目），越界取前项，没有历史下标取第一张。
    result = shijing::resolveSelection(entries, L"ID-GONE", L"dir/gone.jpg", 1);
    CHECK(ctx, !result.found);
    CHECK(ctx, result.index == 1);
    CHECK(ctx, result.usedSuccessorFallback);
    result = shijing::resolveSelection(entries, L"ID-GONE", L"dir/gone.jpg", 2);
    CHECK(ctx, !result.found);
    CHECK(ctx, result.index == 2);
    CHECK(ctx, result.usedSuccessorFallback);
    result = shijing::resolveSelection(entries, L"ID-GONE", L"", 3);
    CHECK(ctx, !result.found);
    CHECK(ctx, result.index == 2);
    CHECK(ctx, result.usedSuccessorFallback);
    result = shijing::resolveSelection(entries, L"ID-GONE", L"", 99);
    CHECK(ctx, !result.found);
    CHECK(ctx, result.index == 2);
    CHECK(ctx, result.usedSuccessorFallback);
    result = shijing::resolveSelection(entries, L"ID-GONE", L"", -1);
    CHECK(ctx, !result.found);
    CHECK(ctx, result.index == 0);
    CHECK(ctx, result.usedSuccessorFallback);

    // 末项消失：旧下标越界，取前一项。
    const std::vector<FileEntry> shorter = {entries[0], entries[1]};
    result = shijing::resolveSelection(shorter, L"ID-10", L"dir/IMG_10.jpg", 2);
    CHECK(ctx, !result.found);
    CHECK(ctx, result.index == 1);
    CHECK(ctx, result.usedSuccessorFallback);

    // 越界相对路径被拒绝，走回退。
    result = shijing::resolveSelection(entries, L"ID-GONE", L"../dir/IMG_2.png", 0);
    CHECK(ctx, !result.found);
    CHECK(ctx, result.index == 0);
    CHECK(ctx, result.usedSuccessorFallback);

    // 空列表返回 -1。
    const std::vector<FileEntry> empty;
    result = shijing::resolveSelection(empty, L"ID-1", L"dir/IMG_1.jpg", 0);
    CHECK(ctx, result.index == -1);
    CHECK(ctx, !result.found);
    CHECK(ctx, !result.usedSuccessorFallback);

    // 直接查找工具。
    CHECK(ctx, shijing::findByIdentity(entries, L"ID-10") == 2);
    CHECK(ctx, shijing::findByIdentity(entries, L"ID-1") == 0);
    CHECK(ctx, shijing::findByIdentity(entries, L"") == -1);
    CHECK(ctx, shijing::findByIdentity(entries, L"ID-X") == -1);
    CHECK(ctx, shijing::findByRelativePath(entries, L"dir/IMG_2.png") == 1);
    CHECK(ctx, shijing::findByRelativePath(entries, L"dir\\IMG_2.png") == 1);
    CHECK(ctx, shijing::findByRelativePath(entries, L"dir/./IMG_2.png") == 1);
    CHECK(ctx, shijing::findByRelativePath(entries, L"dir//IMG_10.jpg") == 2);
    CHECK(ctx, shijing::findByRelativePath(entries, L"") == -1);
    CHECK(ctx, shijing::findByRelativePath(entries, L"../dir/IMG_2.png") == -1);
    CHECK(ctx, shijing::findByRelativePath(entries, L"dir/IMG_3.jpg") == -1);

    const std::vector<FileEntry> slashStored = {
        makeEntry(L"IMG_2.png", L"dir\\IMG_2.png", 0, 1, L"ID-S"),
    };
    CHECK(ctx, shijing::findByRelativePath(slashStored, L"dir/IMG_2.png") == 0);
    CHECK(ctx, shijing::findByIdentity(slashStored, L"ID-S") == 0);
}

void testNormalizeRelativePath(testing::Context& ctx) {
    CHECK(ctx, shijing::normalizeRelativePath(L"a\\b/c.jpg") == L"a/b/c.jpg");
    CHECK(ctx, shijing::normalizeRelativePath(L"./a//b/./c.jpg") == L"a/b/c.jpg");
    CHECK(ctx, shijing::normalizeRelativePath(L"a/b/../c") == L"a/c");
    CHECK(ctx, shijing::normalizeRelativePath(L"a/./../b") == L"b");
    CHECK(ctx, shijing::normalizeRelativePath(L"a/b/..") == L"a");
    CHECK(ctx, shijing::normalizeRelativePath(L"a/..") == L"");
    CHECK(ctx, shijing::normalizeRelativePath(L"a/../../b") == L"");
    CHECK(ctx, shijing::normalizeRelativePath(L"..\\x") == L"");
    CHECK(ctx, shijing::normalizeRelativePath(L"../a") == L"");
    CHECK(ctx, shijing::normalizeRelativePath(L"a\\..\\..\\b") == L"");
    CHECK(ctx, shijing::normalizeRelativePath(L"") == L"");
    CHECK(ctx, shijing::normalizeRelativePath(L".") == L"");
    CHECK(ctx, shijing::normalizeRelativePath(L"..") == L"");
    CHECK(ctx, shijing::normalizeRelativePath(L"a///b/") == L"a/b");
    CHECK(ctx, shijing::normalizeRelativePath(L"a/.../b") == L"a/.../b");
    CHECK(ctx, shijing::normalizeRelativePath(L"A/B.JPG") == L"A/B.JPG");
    CHECK(ctx, shijing::normalizeRelativePath(L"照片\\子目录/图.jpg") == L"照片/子目录/图.jpg");
}

void testIsPathInsideDirectory(testing::Context& ctx) {
    // 在目录内。
    CHECK(ctx, shijing::isPathInsideDirectory(L"C:\\Photos", L"C:\\Photos\\a.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"C:\\Photos", L"c:/photos/sub/IMG_1.JPG"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"C:\\Photos\\", L"C:/Photos/a/../b.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"C:\\Photos", L"C:\\Photos\\a\\..\\b.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"C:\\Photos", L"C:\\Photos\\..\\Photos\\a.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"C:\\", L"C:\\a.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"C:\\Photos\\..", L"C:\\a.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"\\\\server\\share\\photos", L"\\\\server\\share\\photos\\a.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"\\\\server\\share\\photos", L"//SERVER/share/photos/sub/a.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"photos", L"photos/a.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"photos", L"photos\\sub\\a.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L"photos\\sub\\..", L"photos/a.jpg"));
    CHECK(ctx, shijing::isPathInsideDirectory(L".", L"a.jpg"));

    // 前缀混淆。
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos", L"C:\\Photos2\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos", L"C:\\Photo\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos", L"D:\\Photos\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos", L"C:Photos\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"photos", L"photos2/a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"\\\\server\\share\\photos", L"\\\\server\\share\\photos2\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"\\\\server\\share\\photos", L"\\\\server\\other\\photos\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"photos", L"/photos/a.jpg"));

    // '..' 穿越与根目录边界。
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos", L"C:\\Photos\\..\\Secret\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos", L"C:\\Photos\\..\\..\\Windows\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos", L"C:\\Photos\\a\\..\\..\\Secret\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos\\..\\..", L"C:\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"photos", L"photos/../photos2/a.jpg"));

    // 目录本身不算在目录内。
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos", L"C:\\Photos"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos", L"C:\\Photos\\a\\.."));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"photos", L"photos"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"photos", L"./photos/."));

    // 空路径/非法基准。
    CHECK(ctx, !shijing::isPathInsideDirectory(L"C:\\Photos", L""));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"", L"C:\\Photos\\a.jpg"));
    CHECK(ctx, !shijing::isPathInsideDirectory(L"", L""));
}

void testIdentityAndVersions(testing::Context& ctx) {
    const std::wstring key = shijing::makeFileIdentityKey(0xA1, 0x1F);
    CHECK(ctx, key == L"00000000000000A1:000000000000001F");
    CHECK(ctx, shijing::makeFileIdentityKey(0xA1, 0x1F) == key);
    CHECK(ctx, shijing::makeFileIdentityKey(0xA2, 0x1F) != key);
    CHECK(ctx, shijing::makeFileIdentityKey(0xA1, 0x20) != key);
    CHECK(ctx, shijing::makeFileIdentityKey(0, 0) == L"0000000000000000:0000000000000000");
    const std::uint64_t maxU64 = std::numeric_limits<std::uint64_t>::max();
    CHECK(ctx, shijing::makeFileIdentityKey(maxU64, maxU64) == L"FFFFFFFFFFFFFFFF:FFFFFFFFFFFFFFFF");

    FileRevision base;
    base.identityKey = L"ID1";
    base.relativePath = L"a.jpg";
    base.modifiedMs = 100;
    base.size = 10;
    base.changeGen = 3;

    // 身份、大小、修改时间相同即同一版本；changeGen 与相对路径不参与比较。
    FileRevision same = base;
    same.relativePath = L"renamed.jpg";
    same.changeGen = 99;
    CHECK(ctx, shijing::sameFileVersion(base, same));
    CHECK(ctx, shijing::sameFileVersion(same, base));

    FileRevision differentSize = base;
    differentSize.size = 11;
    CHECK(ctx, !shijing::sameFileVersion(base, differentSize));
    FileRevision differentTime = base;
    differentTime.modifiedMs = 101;
    CHECK(ctx, !shijing::sameFileVersion(base, differentTime));
    FileRevision differentId = base;
    differentId.identityKey = L"ID2";
    CHECK(ctx, !shijing::sameFileVersion(base, differentId));
    FileRevision oneWithoutId = base;
    oneWithoutId.identityKey = L"";
    CHECK(ctx, !shijing::sameFileVersion(base, oneWithoutId));
    CHECK(ctx, !shijing::sameFileVersion(oneWithoutId, base));

    // 没有身份时以规范化相对路径为身份。
    FileRevision noIdA;
    noIdA.relativePath = L"dir/a.jpg";
    noIdA.modifiedMs = 100;
    noIdA.size = 10;
    FileRevision noIdB = noIdA;
    noIdB.relativePath = L"dir\\a.jpg";
    CHECK(ctx, shijing::sameFileVersion(noIdA, noIdB));
    FileRevision noIdC = noIdA;
    noIdC.relativePath = L"dir/b.jpg";
    CHECK(ctx, !shijing::sameFileVersion(noIdA, noIdC));
    FileRevision noIdTouched = noIdA;
    noIdTouched.modifiedMs = 101;
    CHECK(ctx, !shijing::sameFileVersion(noIdA, noIdTouched));
    FileRevision noIdGrown = noIdA;
    noIdGrown.size = 11;
    CHECK(ctx, !shijing::sameFileVersion(noIdA, noIdGrown));

    // nextChangeGen：版本相同不变，身份/大小/修改时间任一变化（含无身份时的路径）即加一。
    CHECK(ctx, shijing::nextChangeGen(5, base, same) == 5);
    CHECK(ctx, shijing::nextChangeGen(5, base, differentSize) == 6);
    CHECK(ctx, shijing::nextChangeGen(5, base, differentTime) == 6);
    CHECK(ctx, shijing::nextChangeGen(5, base, differentId) == 6);
    CHECK(ctx, shijing::nextChangeGen(0, base, same) == 0);
    CHECK(ctx, shijing::nextChangeGen(5, noIdA, noIdC) == 6);
    CHECK(ctx, shijing::nextChangeGen(5, noIdA, noIdB) == 5);
    FileRevision beforeWithOtherGen = base;
    beforeWithOtherGen.changeGen = 77;
    CHECK(ctx, shijing::nextChangeGen(5, beforeWithOtherGen, same) == 5);
    CHECK(ctx, shijing::nextChangeGen(maxU64, base, differentSize) == maxU64);
}

void testExtensionTools(testing::Context& ctx) {
    CHECK(ctx, shijing::fileExtensionLower(L"IMG_1.JPG") == L"jpg");
    CHECK(ctx, shijing::fileExtensionLower(L"archive.tar.GZ") == L"gz");
    CHECK(ctx, shijing::fileExtensionLower(L"noext") == L"");
    CHECK(ctx, shijing::fileExtensionLower(L"trailing.") == L"");
    CHECK(ctx, shijing::fileExtensionLower(L".gitignore") == L"");
    CHECK(ctx, shijing::fileExtensionLower(L"dir.v1/photo") == L"");
    CHECK(ctx, shijing::fileExtensionLower(L"C:\\photos\\a.PNG") == L"png");
    CHECK(ctx, shijing::fileExtensionLower(L"照片 1.JPEG") == L"jpeg");
    CHECK(ctx, shijing::fileExtensionLower(L"") == L"");

    // M4 多格式：jpg/jpeg/jpe/jfif、png、bmp/dib、gif、tif/tiff、ico、webp、avif、heif/heic/hif。
    // 接受带点与不带点、大小写两种写法。
    CHECK(ctx, shijing::isSupportedImageExtension(L"jpg"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"JPG"));
    CHECK(ctx, shijing::isSupportedImageExtension(L".jpeg"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"jpe"));
    CHECK(ctx, shijing::isSupportedImageExtension(L".JFIF"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"png"));
    CHECK(ctx, shijing::isSupportedImageExtension(L".PNG"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"bmp"));
    CHECK(ctx, shijing::isSupportedImageExtension(L".BMP"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"dib"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"gif"));
    CHECK(ctx, shijing::isSupportedImageExtension(L".GIF"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"tif"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"tiff"));
    CHECK(ctx, shijing::isSupportedImageExtension(L".TIFF"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"ico"));
    CHECK(ctx, shijing::isSupportedImageExtension(L".ICO"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"webp"));
    CHECK(ctx, shijing::isSupportedImageExtension(L".WEBP"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"avif"));
    CHECK(ctx, shijing::isSupportedImageExtension(L".AVIF"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"heif"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"heic"));
    CHECK(ctx, shijing::isSupportedImageExtension(L"hif"));
    CHECK(ctx, shijing::isSupportedImageExtension(L".HEIC"));
    CHECK(ctx, !shijing::isSupportedImageExtension(L""));
    CHECK(ctx, !shijing::isSupportedImageExtension(L"jpgx"));
    CHECK(ctx, !shijing::isSupportedImageExtension(L"jp"));
    CHECK(ctx, !shijing::isSupportedImageExtension(L"svg"));
    CHECK(ctx, !shijing::isSupportedImageExtension(L"heix"));
    CHECK(ctx, !shijing::isSupportedImageExtension(L"bmp2"));

    CHECK(ctx, shijing::formatFromExtension(L"jpg") == ImageFormat::Jpeg);
    CHECK(ctx, shijing::formatFromExtension(L".JPEG") == ImageFormat::Jpeg);
    CHECK(ctx, shijing::formatFromExtension(L"jpe") == ImageFormat::Jpeg);
    CHECK(ctx, shijing::formatFromExtension(L"png") == ImageFormat::Png);
    CHECK(ctx, shijing::formatFromExtension(L".PNG") == ImageFormat::Png);
    CHECK(ctx, shijing::formatFromExtension(L"bmp") == ImageFormat::Bmp);
    CHECK(ctx, shijing::formatFromExtension(L"dib") == ImageFormat::Bmp);
    CHECK(ctx, shijing::formatFromExtension(L".DIB") == ImageFormat::Bmp);
    CHECK(ctx, shijing::formatFromExtension(L"gif") == ImageFormat::Gif);
    CHECK(ctx, shijing::formatFromExtension(L"tif") == ImageFormat::Tiff);
    CHECK(ctx, shijing::formatFromExtension(L"tiff") == ImageFormat::Tiff);
    CHECK(ctx, shijing::formatFromExtension(L"ico") == ImageFormat::Ico);
    CHECK(ctx, shijing::formatFromExtension(L"webp") == ImageFormat::WebP);
    CHECK(ctx, shijing::formatFromExtension(L"avif") == ImageFormat::Avif);
    CHECK(ctx, shijing::formatFromExtension(L"heic") == ImageFormat::Heif);
    CHECK(ctx, shijing::formatFromExtension(L"heif") == ImageFormat::Heif);
    CHECK(ctx, shijing::formatFromExtension(L"hif") == ImageFormat::Heif);
    CHECK(ctx, shijing::formatFromExtension(L"jfif") == ImageFormat::Jpeg);
    CHECK(ctx, shijing::formatFromExtension(L"xyz") == ImageFormat::Unknown);
    CHECK(ctx, shijing::formatFromExtension(L"") == ImageFormat::Unknown);

    CHECK(ctx, shijing::isSupportedImageName(L"IMG_1.jpg"));
    CHECK(ctx, shijing::isSupportedImageName(L"IMG_2.PNG"));
    CHECK(ctx, shijing::isSupportedImageName(L"photo.jpeg"));
    CHECK(ctx, shijing::isSupportedImageName(L"照片 1.JPG"));
    CHECK(ctx, shijing::isSupportedImageName(L"dir.jpg/photo.png"));
    CHECK(ctx, shijing::isSupportedImageName(L"a.b.c.JPG"));
    CHECK(ctx, shijing::isSupportedImageName(L"IMG_1.bmp"));
    CHECK(ctx, shijing::isSupportedImageName(L"IMG_1.gif"));
    CHECK(ctx, shijing::isSupportedImageName(L"IMG_1.webp"));
    CHECK(ctx, shijing::isSupportedImageName(L"photo.TIFF"));
    CHECK(ctx, shijing::isSupportedImageName(L"anim.APNG.png"));
    CHECK(ctx, shijing::isSupportedImageName(L"icon.ico"));
    CHECK(ctx, shijing::isSupportedImageName(L"photo.avif"));
    CHECK(ctx, shijing::isSupportedImageName(L"photo.heic"));
    CHECK(ctx, !shijing::isSupportedImageName(L"photo"));
    CHECK(ctx, !shijing::isSupportedImageName(L"photo.jpg.txt"));
    CHECK(ctx, !shijing::isSupportedImageName(L"dir.jpg\\photo"));
    CHECK(ctx, !shijing::isSupportedImageName(L""));
    CHECK(ctx, !shijing::isSupportedImageName(L".jpg"));
    CHECK(ctx, !shijing::isSupportedImageName(L"photo."));
    CHECK(ctx, !shijing::isSupportedImageName(L"photo.jpg "));
}

} // namespace

void runNavigationTests(testing::Context& ctx) {
    testNaturalCompare(ctx);
    testSortByName(ctx);
    testSortByModifiedAndSize(ctx);
    testT03Navigation(ctx);
    testDeferredNavigation(ctx);
    testResolveSelection(ctx);
    testNormalizeRelativePath(ctx);
    testIsPathInsideDirectory(ctx);
    testIdentityAndVersions(ctx);
    testExtensionTools(ctx);
}
