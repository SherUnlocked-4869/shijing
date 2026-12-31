#include "test_support.h"
#include "test_data.h"

#include "shijing/cache/DiskThumbnailCache.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using shijing::cache::DiskThumbnailCache;
using shijing::cache::makeThumbnailKey;

namespace {

std::string keyForIndex(int index, const wchar_t* prefix = L"照片") {
    const std::wstring stem = std::wstring(prefix) + L" " + std::to_wstring(index) + L".jpg";
    return makeThumbnailKey(cachetest::makeEntry(stem), 320, 180);
}

std::uint64_t probeDefaultEntryBytes() {
    cachetest::TempDir probe("probe-entry-size");
    DiskThumbnailCache cache(probe.path() / L"cache", 8ULL * 1024ULL * 1024ULL);
    cache.put(makeThumbnailKey(cachetest::makeEntry(L"probe.jpg"), 320, 180), cachetest::makeFrame());
    return cache.usageBytes();
}

} // namespace

TEST_CASE(disk_cache_put_get_roundtrip) {
    cachetest::TempDir dir("disk-roundtrip");
    const fs::path root = dir.path() / L"cache";
    DiskThumbnailCache cache(root, 8ULL * 1024ULL * 1024ULL);
    CHECK(cache.ready());
    CHECK(cache.enabled());
    CHECK_EQ(cache.maxBytes(), std::uint64_t{ 8ULL * 1024ULL * 1024ULL });

    const shijing::FileEntry entry = cachetest::makeEntry();
    const std::string key = makeThumbnailKey(entry, 320, 180);
    const shijing::DecodedFrame frame = cachetest::makeFrame();
    CHECK(cache.put(key, frame));
    CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
    const std::uint64_t used = cache.usageBytes();
    CHECK(used > static_cast<std::uint64_t>(frame.pixels.size()));
    const fs::path file = cachetest::entryFile(root, key);
    CHECK(fs::exists(file));
    std::error_code sizeEc;
    CHECK_EQ(static_cast<std::uint64_t>(fs::file_size(file, sizeEc)), used);
    CHECK(!sizeEc);
    CHECK_EQ(cachetest::countTempFiles(root), std::size_t{ 0 });

    shijing::DecodedFrame loaded;
    CHECK(cache.get(key, loaded));
    CHECK(cachetest::sameFrame(loaded, frame));
    CHECK(loaded.pixels == frame.pixels);
    CHECK_EQ(loaded.pixels.size(), frame.pixels.size());
    CHECK_EQ(loaded.stride, frame.stride);
    CHECK_EQ(static_cast<int>(loaded.quality), static_cast<int>(shijing::DecodeQuality::Detail));
    CHECK_EQ(loaded.meta.format, shijing::ImageFormat::WebP);
    CHECK_EQ(loaded.meta.orientation, 6);
    CHECK(loaded.meta.hasAlpha);
    CHECK(loaded.meta.limitedPreview);
    CHECK(loaded.limitedPreview);
    CHECK_EQ(loaded.ticket.selection, std::uint64_t{ 22 });
    CHECK_EQ(loaded.decodeMs, 12.75);
    CHECK_EQ(loaded.queueMs, 3.5);
    CHECK_EQ(loaded.requestId, std::uint64_t{ 0x123456789abcdef0ULL });

    const DiskThumbnailCache::Stats first = cache.stats();
    CHECK_EQ(first.puts, std::uint64_t{ 1 });
    CHECK_EQ(first.hits, std::uint64_t{ 1 });
    CHECK_EQ(first.misses, std::uint64_t{ 0 });
    CHECK_EQ(first.putRejected, std::uint64_t{ 0 });
    CHECK_EQ(first.corruptEntries, std::uint64_t{ 0 });
    CHECK_EQ(first.evictions, std::uint64_t{ 0 });
    CHECK_EQ(first.bytesWritten, used);
    CHECK_EQ(first.bytesRead, used);
    CHECK_EQ(first.ioErrors, std::uint64_t{ 0 });

    // 同键覆盖：像素、stride、quality、metadata 与布尔量全部更新，且只有一个条目。
    shijing::DecodedFrame replacement = cachetest::makeFrame(4, 4, 20, 0);
    for (std::size_t i = 0; i < replacement.pixels.size(); ++i) {
        replacement.pixels[i] = static_cast<std::uint8_t>(0xa0u + (i & 0x0fu));
    }
    replacement.quality = shijing::DecodeQuality::Fit;
    replacement.meta.width = 4;
    replacement.meta.height = 4;
    replacement.meta.sourceWidth = 123;
    replacement.meta.sourceHeight = 456;
    replacement.meta.format = shijing::ImageFormat::Jpeg;
    replacement.meta.orientation = 1;
    replacement.meta.hasAlpha = false;
    replacement.meta.limitedPreview = false;
    replacement.limitedPreview = false;
    replacement.ticket = shijing::Ticket{ 101, 102, 103, 104 };
    replacement.decodeMs = 0.125;
    replacement.queueMs = 0.5;
    replacement.requestId = 77;
    CHECK(cache.put(key, replacement));
    CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
    const std::uint64_t replacedBytes = cache.usageBytes();
    CHECK(replacedBytes != used);
    CHECK_EQ(static_cast<std::uint64_t>(fs::file_size(file, sizeEc)), replacedBytes);
    shijing::DecodedFrame reread;
    CHECK(cache.get(key, reread));
    CHECK(cachetest::sameFrame(reread, replacement));
    CHECK(!reread.meta.hasAlpha);
    CHECK(!reread.limitedPreview);
    CHECK_EQ(cache.entryCount(), std::size_t{ 1 });

    // 图片所在目录绝不被写入：缓存根目录在别处，entry.path 指向 input/photo.jpg。
    cachetest::TempDir input("pictures");
    const fs::path picture = input.path() / L"photo.jpg";
    CHECK(cachetest::writeAll(picture, std::vector<std::uint8_t>{ 1, 2, 3, 4 }));
    shijing::FileEntry inPlace = cachetest::makeEntry(L"photo.jpg");
    inPlace.path = picture.wstring();
    const std::string inPlaceKey = makeThumbnailKey(inPlace, 320, 180);
    const shijing::DecodedFrame inPlaceFrame = cachetest::makeFrame(2, 2, 8, 0x5a);
    CHECK(cache.put(inPlaceKey, inPlaceFrame));
    shijing::DecodedFrame inPlaceOut;
    CHECK(cache.get(inPlaceKey, inPlaceOut));
    CHECK(cachetest::sameFrame(inPlaceOut, inPlaceFrame));
    const std::vector<std::string> inputNames = cachetest::fileNames(input.path());
    CHECK_EQ(inputNames.size(), std::size_t{ 1 });
    CHECK(cachetest::containsName(inputNames, "photo.jpg"));
    CHECK_EQ(cachetest::readAll(picture).size(), std::size_t{ 4 });

    cache.resetStats();
    const DiskThumbnailCache::Stats reset = cache.stats();
    CHECK_EQ(reset.puts, std::uint64_t{ 0 });
    CHECK_EQ(reset.hits, std::uint64_t{ 0 });
    CHECK_EQ(reset.bytesRead, std::uint64_t{ 0 });
}

TEST_CASE(disk_cache_rejects_invalid_keys_and_frames) {
    cachetest::TempDir dir("disk-invalid");
    const fs::path root = dir.path() / L"cache";
    DiskThumbnailCache cache(root, 4096);
    CHECK(cache.ready());
    const shijing::DecodedFrame frame = cachetest::makeFrame();

    const std::vector<std::string> badKeys{
        "", "short", std::string(31, 'a'), std::string(32, 'A'), std::string(32, 'g'),
        "../evil", "..\\..\\0123456789abcdef01234567",
        "0123456789abcdef0123456789abcde/", std::string(33, 'a')
    };
    for (const std::string& badKey : badKeys) {
        CHECK(!cache.put(badKey, frame));
        shijing::DecodedFrame untouched;
        untouched.pixels = { 9, 8, 7 };
        CHECK(!cache.get(badKey, untouched));
        CHECK_EQ(untouched.pixels.size(), std::size_t{ 3 });
        CHECK_EQ(untouched.pixels[0], static_cast<std::uint8_t>(9));
    }
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK_EQ(cache.usageBytes(), std::uint64_t{ 0 });
    CHECK(cachetest::fileNames(root).empty());
    CHECK(!fs::exists(dir.path() / "evil.sjthumb"));
    const std::uint64_t rejectedAfterKeys = cache.stats().putRejected;
    CHECK_EQ(rejectedAfterKeys, static_cast<std::uint64_t>(badKeys.size()));

    const std::string key = makeThumbnailKey(cachetest::makeEntry(L"invalid-frame.jpg"), 320, 180);
    std::vector<shijing::DecodedFrame> badFrames;
    { auto bad = cachetest::makeFrame(); bad.meta.width = 0; badFrames.push_back(bad); }
    { auto bad = cachetest::makeFrame(); bad.meta.height = 0; badFrames.push_back(bad); }
    { auto bad = cachetest::makeFrame(4, 2, 12); bad.stride = 12; badFrames.push_back(bad); }
    { auto bad = cachetest::makeFrame(3, 2, 15); bad.stride = 15; badFrames.push_back(bad); }
    { auto bad = cachetest::makeFrame(); bad.pixels.pop_back(); badFrames.push_back(bad); }
    { auto bad = cachetest::makeFrame(); bad.pixels.push_back(0); badFrames.push_back(bad); }
    { auto bad = cachetest::makeFrame(); bad.pixels.clear(); badFrames.push_back(bad); }
    { auto bad = cachetest::makeFrame(); bad.quality = static_cast<shijing::DecodeQuality>(3); badFrames.push_back(bad); }
    { auto bad = cachetest::makeFrame(); bad.meta.format = static_cast<shijing::ImageFormat>(99); badFrames.push_back(bad); }
    { auto bad = cachetest::makeFrame(); bad.meta.width = 0x40000000u; badFrames.push_back(bad); }
    { auto bad = cachetest::makeFrame(); bad.stride = 0; bad.pixels.clear(); badFrames.push_back(bad); }
    for (const shijing::DecodedFrame& bad : badFrames) {
        CHECK(!cache.put(key, bad));
    }
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK_EQ(cache.usageBytes(), std::uint64_t{ 0 });
    CHECK(cachetest::fileNames(root).empty());
    CHECK_EQ(cache.stats().putRejected, rejectedAfterKeys + static_cast<std::uint64_t>(badFrames.size()));

    // 条目本身合法，但大于当前 maxBytes：拒绝且不产生临时文件。
    cache.setMaxBytes(100);
    CHECK_EQ(cache.maxBytes(), std::uint64_t{ 100 });
    CHECK(!cache.put(key, frame));
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK(cachetest::fileNames(root).empty());

    // setMaxBytes 不允许突破 512 MiB 硬上限。
    cache.setMaxBytes(1024ULL * 1024ULL * 1024ULL);
    CHECK_EQ(cache.maxBytes(), std::uint64_t{ 512ULL * 1024ULL * 1024ULL });
    cache.setMaxBytes(0);
    CHECK_EQ(cache.maxBytes(), std::uint64_t{ 0 });
    CHECK(!cache.put(key, frame));

    // 合法键与帧在足够预算下可以正常写入。
    cache.setMaxBytes(8ULL * 1024ULL * 1024ULL);
    CHECK(cache.put(key, frame));
    CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
}

TEST_CASE(disk_cache_corrupt_entries_are_deleted_and_missed) {
    cachetest::TempDir dir("disk-corrupt");
    const fs::path root = dir.path() / L"cache";
    DiskThumbnailCache cache(root, 8ULL * 1024ULL * 1024ULL);
    const std::uint64_t entryBytes = probeDefaultEntryBytes();
    CHECK(entryBytes > 0);
    const shijing::DecodedFrame good = cachetest::makeFrame();

    std::size_t unaffected = 0;
    std::size_t cases = 0;
    auto runCase = [&](const std::function<void(const fs::path&)>& mutate) {
        const std::string key = keyForIndex(static_cast<int>(cases), L"corrupt");
        CHECK(cache.put(key, good));
        CHECK_EQ(cache.entryCount(), unaffected + 1);
        CHECK_EQ(cache.usageBytes(), static_cast<std::uint64_t>(unaffected + 1) * entryBytes);
        const fs::path file = cachetest::entryFile(root, key);
        CHECK(fs::exists(file));
        mutate(file);
        shijing::DecodedFrame out = cachetest::makeFrame(2, 2, 8, 0xee);
        const shijing::DecodedFrame sentinel = out;
        CHECK(!cache.get(key, out));
        CHECK(cachetest::sameFrame(out, sentinel));
        CHECK(!fs::exists(file));
        CHECK_EQ(cache.entryCount(), unaffected);
        CHECK_EQ(cache.usageBytes(), static_cast<std::uint64_t>(unaffected) * entryBytes);
        ++cases;
    };

    runCase([](const fs::path& file) {
        std::vector<std::uint8_t> bytes = cachetest::readAll(file);
        CHECK(!bytes.empty());
        bytes.back() ^= 0x5au;
        CHECK(cachetest::writeAll(file, bytes));
    });
    runCase([](const fs::path& file) {
        std::vector<std::uint8_t> bytes = cachetest::readAll(file);
        CHECK(bytes.size() > 8);
        bytes[bytes.size() - 8] ^= 0x01u; // 像素区中的一个字节
        CHECK(cachetest::writeAll(file, bytes));
    });
    runCase([](const fs::path& file) {
        std::vector<std::uint8_t> bytes = cachetest::readAll(file);
        CHECK(bytes.size() > 8);
        bytes[0] = 'B'; // 错误 magic
        CHECK(cachetest::writeAll(file, bytes));
    });
    runCase([](const fs::path& file) {
        std::vector<std::uint8_t> bytes = cachetest::readAll(file);
        CHECK(bytes.size() > 12);
        bytes[8] = static_cast<std::uint8_t>(bytes[8] + 1u); // 错误版本
        CHECK(cachetest::writeAll(file, bytes));
    });
    runCase([](const fs::path& file) {
        std::vector<std::uint8_t> bytes = cachetest::readAll(file);
        CHECK(bytes.size() > 16);
        bytes[12] = 1; // flags 非零
        CHECK(cachetest::writeAll(file, bytes));
    });
    runCase([](const fs::path& file) {
        std::vector<std::uint8_t> bytes = cachetest::readAll(file);
        CHECK(!bytes.empty());
        bytes.resize(10); // 截断
        CHECK(cachetest::writeAll(file, bytes));
    });
    runCase([](const fs::path& file) {
        std::vector<std::uint8_t> bytes = cachetest::readAll(file);
        CHECK(bytes.size() > 32);
        for (std::size_t i = 24; i < 32; ++i) bytes[i] = 0xffu; // totalFileBytes 声称超大
        CHECK(cachetest::writeAll(file, bytes));
    });
    runCase([](const fs::path& file) {
        std::vector<std::uint8_t> bytes = cachetest::readAll(file);
        CHECK(bytes.size() > 28);
        for (std::size_t i = 16; i < 20; ++i) bytes[i] = 0xffu; // headerBytes 声称超大
        CHECK(cachetest::writeAll(file, bytes));
    });
    runCase([](const fs::path& file) {
        std::vector<std::uint8_t> bytes = cachetest::readAll(file);
        CHECK(bytes.size() > 40);
        bytes[0] = 'S'; bytes[1] = 'J'; bytes[2] = 'T'; bytes[3] = 'H';
        // 破坏 key 的第一个字节，但保留长度，确保 key 校验路径也被覆盖。
        bytes[148] = (bytes[148] == '0') ? static_cast<std::uint8_t>('1') : static_cast<std::uint8_t>('0');
        CHECK(cachetest::writeAll(file, bytes));
    });

    const DiskThumbnailCache::Stats stats = cache.stats();
    CHECK_EQ(stats.corruptEntries, static_cast<std::uint64_t>(cases));
    CHECK_EQ(stats.misses, static_cast<std::uint64_t>(cases));
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK_EQ(cache.usageBytes(), std::uint64_t{ 0 });
    CHECK(cachetest::fileNames(root).empty());
    CHECK_EQ(cachetest::countTempFiles(root), std::size_t{ 0 });

    // 实际文件字节数超过当前 maxBytes 的超大条目：不分配、不读取，安全 miss 并删除。
    cachetest::TempDir smallDir("disk-oversize");
    const fs::path smallRoot = smallDir.path() / L"cache";
    const std::string smallKey = makeThumbnailKey(cachetest::makeEntry(L"oversize.jpg"), 320, 180);
    DiskThumbnailCache smallCache(smallRoot, entryBytes);
    CHECK(smallCache.ready());
    CHECK_EQ(smallCache.maxBytes(), entryBytes);
    CHECK(smallCache.put(smallKey, good));
    const fs::path smallFile = cachetest::entryFile(smallRoot, smallKey);
    CHECK(cachetest::writeAll(smallFile, std::vector<std::uint8_t>(static_cast<std::size_t>(entryBytes + 1), 0xccu)));
    shijing::DecodedFrame untouched;
    untouched.pixels = { 1, 2, 3 };
    CHECK(!smallCache.get(smallKey, untouched));
    CHECK_EQ(untouched.pixels.size(), std::size_t{ 3 });
    CHECK(!fs::exists(smallFile));
    CHECK_EQ(smallCache.entryCount(), std::size_t{ 0 });
    CHECK_EQ(smallCache.usageBytes(), std::uint64_t{ 0 });
    CHECK_EQ(smallCache.stats().corruptEntries, std::uint64_t{ 1 });
    CHECK_EQ(cachetest::countTempFiles(smallRoot), std::size_t{ 0 });
}

TEST_CASE(disk_cache_lru_eviction_and_byte_accounting) {
    cachetest::TempDir dir("disk-lru");
    const fs::path root = dir.path() / L"cache";
    DiskThumbnailCache cache(root, 8ULL * 1024ULL * 1024ULL);
    const shijing::DecodedFrame frame = cachetest::makeFrame();
    const std::string keyA = keyForIndex(0, L"lru");
    const std::string keyB = keyForIndex(1, L"lru");
    const std::string keyC = keyForIndex(2, L"lru");
    const std::string keyD = keyForIndex(3, L"lru");

    CHECK(cache.put(keyA, frame));
    const std::uint64_t entryBytes = cache.usageBytes();
    CHECK(entryBytes > 0);
    cache.setMaxBytes(entryBytes * 2);
    CHECK_EQ(cache.maxBytes(), entryBytes * 2);
    CHECK(cache.put(keyB, frame));
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
    CHECK_EQ(cache.usageBytes(), entryBytes * 2);

    // 访问 A 使它成为 MRU；再插入 C 时应淘汰最久未用的 B，而不是 A。
    shijing::DecodedFrame out;
    CHECK(cache.get(keyA, out));
    CHECK(cache.put(keyC, frame));
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
    CHECK_EQ(cache.usageBytes(), entryBytes * 2);
    CHECK(!fs::exists(cachetest::entryFile(root, keyB)));
    CHECK(fs::exists(cachetest::entryFile(root, keyA)));
    CHECK(fs::exists(cachetest::entryFile(root, keyC)));
    CHECK(!cache.get(keyB, out));
    CHECK(cache.get(keyA, out));
    CHECK(cache.get(keyC, out));
    DiskThumbnailCache::Stats stats = cache.stats();
    CHECK_EQ(stats.evictions, std::uint64_t{ 1 });
    CHECK_EQ(stats.bytesEvicted, entryBytes);

    // 顺序变为 [C, A]；把上限降到 1 个条目，应淘汰 A，保留 C。
    cache.setMaxBytes(entryBytes);
    CHECK_EQ(cache.maxBytes(), entryBytes);
    CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
    CHECK_EQ(cache.usageBytes(), entryBytes);
    CHECK(!fs::exists(cachetest::entryFile(root, keyA)));
    CHECK(fs::exists(cachetest::entryFile(root, keyC)));
    CHECK(!cache.get(keyA, out));
    CHECK(cache.get(keyC, out));
    stats = cache.stats();
    CHECK_EQ(stats.evictions, std::uint64_t{ 2 });
    CHECK_EQ(stats.bytesEvicted, entryBytes * 2);

    // 上限为 0：清空；文件全部删除。
    cache.setMaxBytes(0);
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK_EQ(cache.usageBytes(), std::uint64_t{ 0 });
    CHECK(cachetest::fileNames(root).empty());
    CHECK(!cache.get(keyC, out));
    stats = cache.stats();
    CHECK_EQ(stats.evictions, std::uint64_t{ 3 });
    CHECK_EQ(stats.bytesEvicted, entryBytes * 3);

    // 单条目超过预算的 put 被拒绝；预算刚好够时成功。
    cache.setMaxBytes(entryBytes - 1);
    CHECK(!cache.put(keyD, frame));
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK(cachetest::fileNames(root).empty());
    cache.setMaxBytes(entryBytes);
    CHECK(cache.put(keyD, frame));
    CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
    CHECK_EQ(cache.usageBytes(), entryBytes);
    CHECK(cache.get(keyD, out));

    // 硬上限。
    cache.setMaxBytes(1024ULL * 1024ULL * 1024ULL);
    CHECK_EQ(cache.maxBytes(), std::uint64_t{ 512ULL * 1024ULL * 1024ULL });
}

TEST_CASE(disk_cache_disable_enable_and_clear) {
    cachetest::TempDir dir("disk-toggle");
    const fs::path root = dir.path() / L"cache";
    DiskThumbnailCache cache(root, 8ULL * 1024ULL * 1024ULL);
    const shijing::DecodedFrame frame = cachetest::makeFrame();
    const std::string keyA = makeThumbnailKey(cachetest::makeEntry(L"toggle-a.jpg"), 320, 180);
    const std::string keyB = makeThumbnailKey(cachetest::makeEntry(L"toggle-b.jpg"), 320, 180);
    CHECK(cache.put(keyA, frame));
    const std::uint64_t used = cache.usageBytes();
    CHECK(used > 0);
    shijing::DecodedFrame out;
    CHECK(cache.get(keyA, out));

    cache.setEnabled(false);
    CHECK(!cache.enabled());
    CHECK(cache.ready());
    CHECK(!cache.get(keyA, out));
    CHECK(!cache.put(keyB, frame));
    CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
    CHECK_EQ(cache.usageBytes(), used);
    CHECK(fs::exists(cachetest::entryFile(root, keyA)));
    CHECK(!fs::exists(cachetest::entryFile(root, keyB)));
    CHECK(cache.stats().putRejected > 0);

    cache.setEnabled(true);
    CHECK(cache.enabled());
    shijing::DecodedFrame afterEnable;
    CHECK(cache.get(keyA, afterEnable));
    CHECK(cachetest::sameFrame(afterEnable, frame));
    CHECK(cache.put(keyB, frame));
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });

    // 禁用状态下也可以清空；清空后再启用不应复活旧条目。
    cache.setEnabled(false);
    cache.clear();
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK_EQ(cache.usageBytes(), std::uint64_t{ 0 });
    CHECK(cachetest::fileNames(root).empty());
    CHECK(!cache.get(keyA, out));
    cache.setEnabled(true);
    CHECK(!cache.get(keyA, out));
    CHECK(!cache.get(keyB, out));
    CHECK(cache.put(keyA, frame));
    CHECK(cache.get(keyA, out));
    cache.clear();
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK_EQ(cache.usageBytes(), std::uint64_t{ 0 });
    CHECK(cachetest::fileNames(root).empty());
    CHECK_EQ(cachetest::countTempFiles(root), std::size_t{ 0 });
    CHECK(!cache.get(keyA, out));

    // 新实例以禁用状态启动：仍扫描并显示占用，但不读不写；启用时重建并恢复命中。
    cachetest::TempDir dir2("disk-disabled-scan");
    const fs::path root2 = dir2.path() / L"cache";
    std::uint64_t used2 = 0;
    {
        DiskThumbnailCache on(root2, 8ULL * 1024ULL * 1024ULL);
        CHECK(on.put(keyA, frame));
        used2 = on.usageBytes();
        CHECK(used2 > 0);
    }
    {
        DiskThumbnailCache off(root2, 8ULL * 1024ULL * 1024ULL, false);
        CHECK(off.ready());
        CHECK(!off.enabled());
        CHECK_EQ(off.entryCount(), std::size_t{ 1 });
        CHECK_EQ(off.usageBytes(), used2);
        shijing::DecodedFrame disabledOut;
        CHECK(!off.get(keyA, disabledOut));
        CHECK(!off.put(keyB, frame));
        CHECK(fs::exists(cachetest::entryFile(root2, keyA)));
        CHECK(!fs::exists(cachetest::entryFile(root2, keyB)));
        off.setEnabled(true);
        CHECK(off.enabled());
        shijing::DecodedFrame enabledOut;
        CHECK(off.get(keyA, enabledOut));
        CHECK(cachetest::sameFrame(enabledOut, frame));
    }
}

TEST_CASE(disk_cache_scan_rebuilds_index_and_removes_corrupt) {
    cachetest::TempDir dir("disk-scan");
    const fs::path root = dir.path() / L"cache";
    const shijing::DecodedFrame frame = cachetest::makeFrame();
    const std::string keyA = makeThumbnailKey(cachetest::makeEntry(L"scan-a.jpg"), 320, 180);
    const std::string keyB = makeThumbnailKey(cachetest::makeEntry(L"scan-b.jpg"), 320, 180);
    const std::string keyC = makeThumbnailKey(cachetest::makeEntry(L"scan-c.jpg"), 320, 180);
    std::uint64_t entryBytes = 0;
    {
        DiskThumbnailCache first(root, 8ULL * 1024ULL * 1024ULL);
        CHECK(first.put(keyA, frame));
        entryBytes = first.usageBytes();
        CHECK(first.put(keyB, frame));
        CHECK_EQ(first.entryCount(), std::size_t{ 2 });
        CHECK_EQ(first.usageBytes(), entryBytes * 2);
    }
    CHECK(!cachetest::readAll(cachetest::entryFile(root, keyB)).empty());
    {
        std::vector<std::uint8_t> corrupt = cachetest::readAll(cachetest::entryFile(root, keyB));
        corrupt.back() ^= 0xffu;
        CHECK(cachetest::writeAll(cachetest::entryFile(root, keyB), corrupt));
    }
    CHECK(cachetest::writeAll(root / L"keep.txt", std::vector<std::uint8_t>{ 1, 2, 3 }));
    CHECK(cachetest::writeAll(root / L".tmp-123-456", std::vector<std::uint8_t>{ 4, 5 }));

    {
        DiskThumbnailCache cache(root, 4ULL * 1024ULL * 1024ULL);
        CHECK(cache.ready());
        CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
        CHECK_EQ(cache.usageBytes(), entryBytes);
        CHECK_EQ(cache.stats().corruptEntries, std::uint64_t{ 1 });
        CHECK(cachetest::fileNames(root).size() == std::size_t{ 3 }); // keyA + keep.txt + fresh .tmp
        CHECK(fs::exists(cachetest::entryFile(root, keyA)));
        CHECK(!fs::exists(cachetest::entryFile(root, keyB)));
        CHECK(fs::exists(root / L"keep.txt"));
        CHECK(fs::exists(root / L".tmp-123-456"));
        shijing::DecodedFrame out;
        CHECK(cache.get(keyA, out));
        CHECK(cachetest::sameFrame(out, frame));
        CHECK(!cache.get(keyB, out));

        // 另一个实例写入 C 后，公开的 scan() 应能在本实例重建索引并纳入 C。
        DiskThumbnailCache external(root, 4ULL * 1024ULL * 1024ULL);
        CHECK_EQ(external.entryCount(), std::size_t{ 1 });
        CHECK(external.put(keyC, frame));
        CHECK(cache.scan());
        CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
        CHECK_EQ(cache.usageBytes(), entryBytes * 2);
        shijing::DecodedFrame cOut;
        CHECK(cache.get(keyC, cOut));
        CHECK(cachetest::sameFrame(cOut, frame));

        // 外部删除 A 后 scan 应删掉索引中的 A。
        std::error_code removeEc;
        CHECK(fs::remove(cachetest::entryFile(root, keyA), removeEc));
        CHECK(!removeEc);
        CHECK(cache.scan());
        CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
        CHECK_EQ(cache.usageBytes(), entryBytes);
        CHECK(!cache.get(keyA, out));
        CHECK(cache.get(keyC, out));
        CHECK(fs::exists(root / L"keep.txt"));
        CHECK(fs::exists(root / L".tmp-123-456"));
    }
}

TEST_CASE(disk_cache_stale_temp_cleanup_and_failed_move) {
    cachetest::TempDir dir("disk-temp");
    const fs::path root = dir.path() / L"cache";
    std::error_code ec;
    CHECK(fs::create_directories(root, ec));
    CHECK(!ec);
    const fs::path oldTemp = root / L".tmp-4242-1";
    const fs::path freshTemp = root / L".tmp-4242-2";
    const fs::path unrelatedTemp = root / L".tmp-abc-1";
    const fs::path kept = root / L"keep.txt";
    const fs::path otherTemp = root / L"notes.tmp-1-2";
    CHECK(cachetest::writeAll(oldTemp, std::vector<std::uint8_t>{ 1 }));
    CHECK(cachetest::writeAll(freshTemp, std::vector<std::uint8_t>{ 2 }));
    CHECK(cachetest::writeAll(unrelatedTemp, std::vector<std::uint8_t>{ 3 }));
    CHECK(cachetest::writeAll(kept, std::vector<std::uint8_t>{ 4 }));
    CHECK(cachetest::writeAll(otherTemp, std::vector<std::uint8_t>{ 5 }));
    CHECK(cachetest::setWriteAge(oldTemp, std::chrono::hours(48)));
    CHECK(cachetest::setWriteAge(unrelatedTemp, std::chrono::hours(48)));
    CHECK(cachetest::setWriteAge(kept, std::chrono::hours(48)));

    DiskThumbnailCache cache(root, 8ULL * 1024ULL * 1024ULL);
    CHECK(cache.ready());
    CHECK(!fs::exists(oldTemp));
    CHECK(fs::exists(freshTemp));
    CHECK(fs::exists(unrelatedTemp));
    CHECK(fs::exists(kept));
    CHECK(fs::exists(otherTemp));
    CHECK_EQ(cache.stats().staleTempsRemoved, std::uint64_t{ 1 });
    CHECK_EQ(cache.cleanupStaleTemps(), std::size_t{ 0 });
    CHECK(cachetest::setWriteAge(freshTemp, std::chrono::seconds(2)));
    CHECK_EQ(cache.cleanupStaleTemps(std::chrono::seconds(1)), std::size_t{ 1 });
    CHECK(!fs::exists(freshTemp));

    // clear 会删除所有 .tmp-<digits>-<digits>（包括新临时文件），但保留无关文件。
    const fs::path clearTemp = root / L".tmp-777-9";
    CHECK(cachetest::writeAll(clearTemp, std::vector<std::uint8_t>{ 6 }));
    cache.clear();
    CHECK(!fs::exists(clearTemp));
    CHECK(fs::exists(kept));
    CHECK(fs::exists(unrelatedTemp));
    CHECK(fs::exists(otherTemp));

    // 目标位置被目录占用 -> MoveFileExW 失败；临时文件必须被清理，索引不变。
    const shijing::DecodedFrame frame = cachetest::makeFrame();
    const std::string key = makeThumbnailKey(cachetest::makeEntry(L"blocked-move.jpg"), 320, 180);
    const fs::path finalPath = cachetest::entryFile(root, key);
    CHECK(fs::create_directory(finalPath, ec));
    CHECK(!ec);
    const std::uint64_t ioBefore = cache.stats().ioErrors;
    CHECK(!cache.put(key, frame));
    CHECK(cache.stats().ioErrors > ioBefore);
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK_EQ(cache.usageBytes(), std::uint64_t{ 0 });
    CHECK_EQ(cachetest::countTempFiles(root), std::size_t{ 0 });
    CHECK(fs::is_directory(finalPath));
    CHECK(fs::remove(finalPath, ec));
    CHECK(!ec);

    // 失败后缓存仍可用。
    CHECK(cache.put(key, frame));
    CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
    shijing::DecodedFrame out;
    CHECK(cache.get(key, out));
    CHECK(cachetest::sameFrame(out, frame));
    CHECK_EQ(cachetest::countTempFiles(root), std::size_t{ 0 });
    CHECK(fs::exists(kept));
}

TEST_CASE(disk_cache_atomic_replace_concurrent_readers) {
    cachetest::TempDir dir("disk-concurrent");
    const fs::path root = dir.path() / L"cache";
    const std::string key = makeThumbnailKey(cachetest::makeEntry(L"并发 001.jpg"), 320, 180);
    const shijing::DecodedFrame frameA = cachetest::makeFrame(8, 8, 32, 0x3c);
    const shijing::DecodedFrame frameB = cachetest::makeFrame(8, 8, 32, 0xa5);
    const shijing::DecodedFrame frameC = cachetest::makeFrame(8, 8, 32, 0x7e);
    std::uint64_t entryBytes = 0;
    {
        DiskThumbnailCache seed(root, 8ULL * 1024ULL * 1024ULL);
        CHECK(seed.put(key, frameA));
        entryBytes = seed.usageBytes();
    }

    // 两个独立实例：writer 反复原子替换同一条目，readers 用共享句柄并发读取。
    DiskThumbnailCache writer(root, 8ULL * 1024ULL * 1024ULL);
    DiskThumbnailCache reader(root, 8ULL * 1024ULL * 1024ULL);
    CHECK(writer.ready());
    CHECK(reader.ready());
    CHECK_EQ(reader.entryCount(), std::size_t{ 1 });
    CHECK_EQ(reader.usageBytes(), entryBytes);

    std::atomic<std::uint64_t> writeFailures{ 0 };
    std::atomic<std::uint64_t> readFailures{ 0 };
    std::atomic<std::uint64_t> readSuccesses{ 0 };
    std::atomic<std::uint64_t> invalidFrames{ 0 };
    std::atomic<bool> start{ false };

    std::thread writerThread([&] {
        while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
        for (int i = 0; i < 240; ++i) {
            if (!writer.put(key, (i % 2 == 0) ? frameB : frameA)) ++writeFailures;
        }
        if (!writer.put(key, frameC)) ++writeFailures;
    });

    std::vector<std::thread> readerThreads;
    readerThreads.reserve(4);
    for (int t = 0; t < 4; ++t) {
        readerThreads.emplace_back([&] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            for (int i = 0; i < 300; ++i) {
                shijing::DecodedFrame out;
                if (!reader.get(key, out)) {
                    ++readFailures;
                    continue;
                }
                ++readSuccesses;
                if (out.pixels.size() != frameA.pixels.size() || out.stride != frameA.stride ||
                    out.meta.width != 8 || out.meta.height != 8) {
                    ++invalidFrames;
                    continue;
                }
                const bool a = out.pixels == frameA.pixels;
                const bool b = out.pixels == frameB.pixels;
                const bool c = out.pixels == frameC.pixels;
                if (!(a || b || c)) ++invalidFrames;
            }
        });
    }
    start.store(true, std::memory_order_release);
    writerThread.join();
    for (std::thread& thread : readerThreads) thread.join();

    CHECK_EQ(writeFailures.load(), std::uint64_t{ 0 });
    CHECK_EQ(readFailures.load(), std::uint64_t{ 0 });
    CHECK_EQ(invalidFrames.load(), std::uint64_t{ 0 });
    CHECK(readSuccesses.load() > 0);
    CHECK_EQ(writer.entryCount(), std::size_t{ 1 });
    CHECK_EQ(reader.entryCount(), std::size_t{ 1 });
    CHECK_EQ(writer.usageBytes(), entryBytes);

    {
        DiskThumbnailCache verify(root, 8ULL * 1024ULL * 1024ULL);
        CHECK_EQ(verify.entryCount(), std::size_t{ 1 });
        CHECK_EQ(verify.usageBytes(), entryBytes);
        shijing::DecodedFrame finalFrame;
        CHECK(verify.get(key, finalFrame));
        CHECK(cachetest::sameFrame(finalFrame, frameC));
        CHECK_EQ(verify.stats().corruptEntries, std::uint64_t{ 0 });
    }
    CHECK_EQ(cachetest::countTempFiles(root), std::size_t{ 0 });
    CHECK_EQ(cachetest::fileNames(root).size(), std::size_t{ 1 });
}

TEST_CASE(disk_cache_same_instance_threads) {
    cachetest::TempDir dir("disk-same-instance");
    const fs::path root = dir.path() / L"cache";
    DiskThumbnailCache cache(root, 8ULL * 1024ULL * 1024ULL);
    const shijing::DecodedFrame frame = cachetest::makeFrame(4, 4, 16, 0x4d);
    const std::string key0 = makeThumbnailKey(cachetest::makeEntry(L"same-0.jpg"), 320, 180);
    CHECK(cache.put(key0, frame));
    const std::uint64_t entryBytes = cache.usageBytes();
    CHECK(entryBytes > 0);

    // 同一实例：4 个线程并发 put/get 各自不同的键；内部 mutex 必须保持索引/字节统计一致。
    constexpr int kThreads = 4;
    constexpr int kPerThread = 12;
    std::atomic<std::uint64_t> threadFailures{ 0 };
    std::atomic<bool> start{ false };
    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            for (int i = 0; i < kPerThread; ++i) {
                const std::wstring name = L"same-" + std::to_wstring(t * kPerThread + i + 1) + L".jpg";
                const std::string key = makeThumbnailKey(cachetest::makeEntry(name), 320, 180);
                if (!cache.put(key, frame)) ++threadFailures;
                shijing::DecodedFrame out;
                if (!cache.get(key, out) || !cachetest::sameFrame(out, frame)) ++threadFailures;
            }
        });
    }
    start.store(true, std::memory_order_release);
    for (std::thread& thread : threads) thread.join();

    const std::size_t totalEntries = 1 + static_cast<std::size_t>(kThreads * kPerThread);
    CHECK_EQ(threadFailures.load(), std::uint64_t{ 0 });
    CHECK_EQ(cache.entryCount(), totalEntries);
    CHECK_EQ(cache.usageBytes(), entryBytes * static_cast<std::uint64_t>(totalEntries));
    for (int t = 0; t < kThreads; ++t) {
        for (int i = 0; i < kPerThread; ++i) {
            const std::wstring name = L"same-" + std::to_wstring(t * kPerThread + i + 1) + L".jpg";
            const std::string key = makeThumbnailKey(cachetest::makeEntry(name), 320, 180);
            shijing::DecodedFrame out;
            CHECK(cache.get(key, out));
            CHECK(cachetest::sameFrame(out, frame));
        }
    }
    CHECK_EQ(cachetest::countTempFiles(root), std::size_t{ 0 });
    CHECK_EQ(cachetest::fileNames(root).size(), totalEntries);
}
