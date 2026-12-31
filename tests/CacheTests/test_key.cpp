#include "test_support.h"
#include "test_data.h"

#include "shijing/cache/DiskThumbnailCache.h"

#include <string>

using shijing::cache::DiskThumbnailCache;
using shijing::cache::isValidThumbnailKey;
using shijing::cache::kThumbnailCacheFormatVersion;
using shijing::cache::makeThumbnailKey;

TEST_CASE(thumbnail_key_stability_and_versioning) {
    const shijing::FileEntry entry = cachetest::makeEntry();
    const std::string base = makeThumbnailKey(entry, 320, 180);
    CHECK(static_cast<bool>(isValidThumbnailKey(base)));
    CHECK_EQ(base.size(), std::size_t{ 32 });
    CHECK_EQ(makeThumbnailKey(entry, 320, 180), base);
    CHECK_EQ(makeThumbnailKey(entry, 320, 180, kThumbnailCacheFormatVersion), base);
    // 独立用 SHA-256(序列化字段) 计算并在此固定的期望值，防止哈希实现/序列化悄悄变化。
    CHECK_EQ(base, std::string("9eec7ae8dd260acaea525ab14297b220"));

    // entry.path 与 changeGen 不参与：同一身份/相对路径在移动后仍命中。
    shijing::FileEntry moved = entry;
    moved.path = L"E:\\另一个位置\\照片 001.jpg";
    CHECK_EQ(makeThumbnailKey(moved, 320, 180), base);
    moved.revision.changeGen = 999;
    CHECK_EQ(makeThumbnailKey(moved, 320, 180), base);

    shijing::FileEntry changed = entry;
    changed.revision.identityKey += L"/2";
    CHECK(makeThumbnailKey(changed, 320, 180) != base);

    changed = entry;
    changed.revision.size += 1;
    CHECK(makeThumbnailKey(changed, 320, 180) != base);

    changed = entry;
    changed.revision.modifiedMs += 1;
    CHECK(makeThumbnailKey(changed, 320, 180) != base);

    changed = entry;
    changed.relativePath = L"2024/其它/照片 001.jpg";
    CHECK(makeThumbnailKey(changed, 320, 180) != base);

    changed = entry;
    changed.name = L"照片 002.jpg";
    CHECK(makeThumbnailKey(changed, 320, 180) != base);

    CHECK(makeThumbnailKey(entry, 321, 180) != base);
    CHECK(makeThumbnailKey(entry, 320, 181) != base);
    CHECK(makeThumbnailKey(entry, 320, 180, kThumbnailCacheFormatVersion + 1) != base);
    CHECK(makeThumbnailKey(entry, 320, 180, 0) != base);
    CHECK_EQ(makeThumbnailKey(entry, 321, 181), makeThumbnailKey(entry, 321, 181));

    // 长度前缀防止字段拼接歧义：identity="ab"+name="c" 与 identity="a"+name="bc" 不得同键。
    shijing::FileEntry left = entry;
    left.revision.identityKey = L"ab";
    left.name = L"c";
    left.relativePath.clear();
    shijing::FileEntry right = entry;
    right.revision.identityKey = L"a";
    right.name = L"bc";
    right.relativePath.clear();
    CHECK(makeThumbnailKey(left, 320, 180) != makeThumbnailKey(right, 320, 180));

    // 非 ASCII 与代理对（emoji）按 UTF-16 码元稳定编码。
    shijing::FileEntry unicode = entry;
    unicode.name = L"旅行 \U0001F600 照片.jpg";
    const std::string unicodeKey = makeThumbnailKey(unicode, 320, 180);
    CHECK(static_cast<bool>(isValidThumbnailKey(unicodeKey)));
    CHECK_EQ(makeThumbnailKey(unicode, 320, 180), unicodeKey);
    unicode.name = L"旅行 \U0001F601 照片.jpg";
    CHECK(makeThumbnailKey(unicode, 320, 180) != unicodeKey);

    // 空字段/边界值也稳定（不会因未初始化内存变化）。
    shijing::FileEntry empty;
    const std::string emptyKey = makeThumbnailKey(empty, 0, 0);
    CHECK(static_cast<bool>(isValidThumbnailKey(emptyKey)));
    CHECK_EQ(makeThumbnailKey(empty, 0, 0), emptyKey);
    CHECK(makeThumbnailKey(empty, 0, 0, 2) != emptyKey);
}

TEST_CASE(thumbnail_key_validation_and_default_root) {
    CHECK(static_cast<bool>(isValidThumbnailKey("0123456789abcdef0123456789abcdef")));
    CHECK(!isValidThumbnailKey(""));
    CHECK(!isValidThumbnailKey("0123"));
    CHECK(!isValidThumbnailKey("0123456789abcdef0123456789abcde"));
    CHECK(!isValidThumbnailKey("0123456789abcdef0123456789abcdef0"));
    CHECK(!isValidThumbnailKey("0123456789ABCDEF0123456789abcdef"));
    CHECK(!isValidThumbnailKey("0123456789abcdeg0123456789abcdef"));
    CHECK(!isValidThumbnailKey("..\\..\\0123456789abcdef01234567"));
    CHECK(!isValidThumbnailKey("0123456789abcdef0123456789abcde/"));

    const std::wstring root = DiskThumbnailCache::defaultRoot();
    CHECK(!root.empty());
    CHECK(root.ends_with(L"\\Shijing\\thumbnails"));
    const std::wstring localAppData = [] {
        const DWORD needed = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
        if (needed == 0) return std::wstring{};
        std::wstring value(needed, L'\0');
        const DWORD written = GetEnvironmentVariableW(L"LOCALAPPDATA", value.data(), needed);
        if (written == 0 || written >= needed) return std::wstring{};
        value.resize(written);
        return value;
    }();
    if (!localAppData.empty()) {
        std::wstring expected = localAppData;
        while (expected.size() > 3 && (expected.back() == L'\\' || expected.back() == L'/')) expected.pop_back();
        expected += L"\\Shijing\\thumbnails";
        CHECK_EQ(root, expected);
    }
    CHECK_EQ(DiskThumbnailCache::kDefaultMaxBytes, std::uint64_t{ 512ULL * 1024ULL * 1024ULL });
    CHECK_EQ(DiskThumbnailCache::kHardMaxBytes, std::uint64_t{ 512ULL * 1024ULL * 1024ULL });
}
