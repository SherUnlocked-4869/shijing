#include "test_support.h"

#include "shijing/cache/CacheLimits.h"
#include "shijing/cache/FrameCache.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using shijing::cache::FrameCache;
using shijing::cache::kCpuFrameCacheCapBytes;
using shijing::cache::kGpuFrameCacheCapBytes;

namespace {

FrameCache::FramePtr pixelFrame(std::size_t bytes, std::uint8_t fill = 0x5a) {
    auto frame = std::make_shared<shijing::DecodedFrame>();
    frame->pixels.assign(bytes, fill);
    return frame;
}

} // namespace

TEST_CASE(frame_cache_lru_bytes_overwrite_and_oversize) {
    std::vector<std::string> evicted;
    FrameCache cache(128, [&](const std::string& key) { evicted.push_back(key); });
    CHECK_EQ(cache.maxBytes(), std::uint64_t{ 128 });
    CHECK_EQ(cache.bytes(), std::uint64_t{ 0 });
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK(cache.get("missing") == nullptr);
    CHECK_EQ(evicted.size(), std::size_t{ 0 });

    const FrameCache::FramePtr a = pixelFrame(64, 0x11);
    const FrameCache::FramePtr b = pixelFrame(64, 0x22);
    const FrameCache::FramePtr c = pixelFrame(64, 0x33);
    CHECK(cache.put("a", a));
    CHECK(cache.put("b", b));
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
    CHECK_EQ(cache.bytes(), std::uint64_t{ 128 });
    CHECK(cache.get("a") == a); // 命中返回同一 shared_ptr，且 a 变为 MRU
    CHECK_EQ(evicted.size(), std::size_t{ 0 });

    // 插入 c 超出上限：最早未用的 b 被淘汰，不是刚访问过的 a。
    CHECK(cache.put("c", c));
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
    CHECK_EQ(cache.bytes(), std::uint64_t{ 128 });
    CHECK_EQ(evicted.size(), std::size_t{ 1 });
    CHECK(evicted.size() == 1 && evicted[0] == "b");
    CHECK(cache.get("b") == nullptr);
    CHECK(cache.get("a") == a);
    CHECK(cache.get("c") == c);

    // 同键 put 覆盖旧帧：字节按新帧重算，不触发 evict 回调。
    evicted.clear();
    const FrameCache::FramePtr a2 = pixelFrame(32, 0x44);
    CHECK(cache.put("a", a2));
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
    CHECK_EQ(cache.bytes(), std::uint64_t{ 96 });
    CHECK(evicted.empty());
    CHECK(cache.get("a") == a2);
    CHECK(cache.get("c") == c);

    // 超过整个缓存上限的帧被拒绝；空指针被拒绝；两者都不改动已有条目。
    evicted.clear();
    CHECK(!cache.put("huge", pixelFrame(129)));
    CHECK(!cache.put("null", nullptr));
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
    CHECK_EQ(cache.bytes(), std::uint64_t{ 96 });
    CHECK(evicted.empty());
    CHECK(cache.get("a") == a2);

    // 上限恰好等于单个帧时可写入；设为 0 时淘汰到 0。
    FrameCache exact(64);
    CHECK(exact.put("x", pixelFrame(64)));
    CHECK_EQ(exact.bytes(), std::uint64_t{ 64 });
    CHECK(exact.put("y", pixelFrame(64)));
    CHECK_EQ(exact.entryCount(), std::size_t{ 1 });
    CHECK(exact.get("x") == nullptr);
    CHECK(exact.get("y") != nullptr);
    exact.setMaxBytes(0);
    CHECK_EQ(exact.entryCount(), std::size_t{ 0 });
    CHECK_EQ(exact.bytes(), std::uint64_t{ 0 });
    CHECK(!exact.put("z", pixelFrame(1)));

    CHECK_EQ(FrameCache().maxBytes(), kCpuFrameCacheCapBytes);
    CHECK_EQ(FrameCache().maxBytes(), std::uint64_t{ 64ULL * 1024ULL * 1024ULL });
    CHECK_EQ(kGpuFrameCacheCapBytes, std::uint64_t{ 128ULL * 1024ULL * 1024ULL });
}

TEST_CASE(frame_cache_trim_and_trim_to) {
    std::vector<std::string> evicted;
    FrameCache cache(256, [&](const std::string& key) { evicted.push_back(key); });
    CHECK(cache.put("a", pixelFrame(64, 0x01)));
    CHECK(cache.put("b", pixelFrame(64, 0x02)));
    CHECK(cache.put("c", pixelFrame(64, 0x03)));
    CHECK(cache.put("d", pixelFrame(64, 0x04)));
    CHECK_EQ(cache.bytes(), std::uint64_t{ 256 });
    CHECK_EQ(cache.trim(), std::size_t{ 0 }); // 已在上限内
    CHECK_EQ(evicted.size(), std::size_t{ 0 });

    // 淘汰 LRU 端，直到 <= 128：a、b 离开；顺序 a 然后 b。
    CHECK_EQ(cache.trimTo(128), std::size_t{ 2 });
    CHECK_EQ(cache.bytes(), std::uint64_t{ 128 });
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
    CHECK_EQ(evicted.size(), std::size_t{ 2 });
    CHECK(evicted.size() == 2 && evicted[0] == "a" && evicted[1] == "b");
    CHECK(cache.get("a") == nullptr);
    CHECK(cache.get("b") == nullptr);
    CHECK(cache.get("c") != nullptr);
    CHECK(cache.get("d") != nullptr);

    // 访问 c 使其成为 MRU；trimTo(64, "c") 保留 c，淘汰 d。
    evicted.clear();
    CHECK(cache.get("c") != nullptr);
    CHECK_EQ(cache.trimTo(64, "c"), std::size_t{ 1 });
    CHECK_EQ(cache.bytes(), std::uint64_t{ 64 });
    CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
    CHECK(evicted.size() == 1 && evicted[0] == "d");
    CHECK(cache.get("c") != nullptr);
    CHECK(cache.get("d") == nullptr);

    // keepKey 自身大于目标：只保留 keepKey，其余全部淘汰（即使仍大于 target）。
    CHECK(cache.put("e", pixelFrame(64, 0x05)));
    CHECK(cache.put("f", pixelFrame(64, 0x06)));
    CHECK_EQ(cache.entryCount(), std::size_t{ 3 });
    evicted.clear();
    CHECK_EQ(cache.trimTo(0, "c"), std::size_t{ 2 });
    CHECK_EQ(cache.entryCount(), std::size_t{ 1 });
    CHECK_EQ(cache.bytes(), std::uint64_t{ 64 });
    CHECK_EQ(evicted.size(), std::size_t{ 2 });
    CHECK(cache.get("c") != nullptr);
    CHECK(cache.get("e") == nullptr);
    CHECK(cache.get("f") == nullptr);

    // setMaxBytes 立即淘汰必要条目；keepKey 为空时 trim() 也会淘汰到当前上限。
    evicted.clear();
    cache.setMaxBytes(32);
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK_EQ(cache.bytes(), std::uint64_t{ 0 });
    CHECK(evicted.size() == 1 && evicted[0] == "c");
    CHECK_EQ(cache.trim(), std::size_t{ 0 });

    // trimTo 的内存 target 大于 maxBytes 时按 maxBytes 处理。
    cache.setMaxBytes(256);
    CHECK(cache.put("g", pixelFrame(128)));
    CHECK(cache.put("h", pixelFrame(128)));
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
    CHECK_EQ(cache.trimTo(4096), std::size_t{ 0 });
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });

    // trimTo 只做当次 trim，不改变 maxBytes；之后按 maxBytes 淘汰。
    CHECK_EQ(cache.trimTo(128), std::size_t{ 1 });
    CHECK_EQ(cache.bytes(), std::uint64_t{ 128 });
    CHECK(cache.put("i", pixelFrame(128)));
    CHECK_EQ(cache.bytes(), std::uint64_t{ 256 }); // 256 <= maxBytes，允许回到上限
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
    CHECK(cache.put("j", pixelFrame(128))); // 384 > 256：淘汰 h
    CHECK_EQ(cache.bytes(), std::uint64_t{ 256 });
    CHECK_EQ(cache.entryCount(), std::size_t{ 2 });
    CHECK(cache.get("h") == nullptr);
    CHECK(cache.get("i") != nullptr);
    CHECK(cache.get("j") != nullptr);
}

TEST_CASE(frame_cache_callback_and_clear) {
    FrameCache cache(128);
    std::vector<std::string> keys;
    bool queriedInsideCallback = false;
    std::uint64_t observedBytes = 999;
    cache.setEvictCallback([&](const std::string& key) {
        keys.push_back(key);
        observedBytes = cache.bytes(); // 若回调在锁内执行会死锁；这里验证已释放锁
        queriedInsideCallback = true;
    });
    CHECK(cache.put("a", pixelFrame(64, 0x10)));
    CHECK(cache.put("b", pixelFrame(64, 0x20)));
    CHECK(keys.empty());

    cache.clear(); // clear 触发所有条目的回调，顺序为 LRU -> MRU
    CHECK(queriedInsideCallback);
    CHECK_EQ(observedBytes, std::uint64_t{ 0 });
    CHECK_EQ(keys.size(), std::size_t{ 2 });
    CHECK(keys.size() == 2 && keys[0] == "a" && keys[1] == "b");
    CHECK_EQ(cache.bytes(), std::uint64_t{ 0 });
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
    CHECK(cache.get("a") == nullptr);

    // clear 后仍可继续使用；覆盖已存在的键不回调。
    keys.clear();
    CHECK(cache.put("a", pixelFrame(64, 0x30)));
    CHECK(cache.put("a", pixelFrame(32, 0x40)));
    CHECK(keys.empty());
    CHECK_EQ(cache.bytes(), std::uint64_t{ 32 });

    // 回调中抛出异常不应影响缓存操作。
    cache.setEvictCallback([&](const std::string&) { keys.push_back("throwing"); throw 7; });
    cache.clear();
    CHECK(keys.size() == 1 && keys[0] == "throwing");
    CHECK_EQ(cache.bytes(), std::uint64_t{ 0 });
    CHECK(cache.put("after", pixelFrame(16)));
    CHECK(cache.get("after") != nullptr);
}

TEST_CASE(frame_cache_is_thread_safe) {
    constexpr std::uint64_t kCap = 128;
    std::atomic<std::uint64_t> callbackCount{ 0 };
    FrameCache cache(kCap, [&](const std::string&) { callbackCount.fetch_add(1, std::memory_order_relaxed); });
    std::atomic<bool> start{ false };
    std::vector<std::thread> threads;
    threads.reserve(4);
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            const std::string key = "thread-" + std::to_string(t);
            for (int i = 0; i < 500; ++i) {
                auto frame = pixelFrame(64, static_cast<std::uint8_t>(0x10 + t));
                cache.put(key, frame);
                cache.get(key);
                if ((i % 17) == 0) cache.trim();
                if ((i % 31) == 0) cache.trimTo(64);
            }
        });
    }
    start.store(true, std::memory_order_release);
    for (std::thread& thread : threads) thread.join();

    CHECK_EQ(cache.maxBytes(), kCap);
    CHECK(cache.bytes() <= kCap);
    CHECK(cache.entryCount() <= std::size_t{ 2 });
    CHECK_EQ(cache.bytes(), static_cast<std::uint64_t>(cache.entryCount()) * 64ULL);
    CHECK(callbackCount.load() > 0);
    cache.clear();
    CHECK_EQ(cache.bytes(), std::uint64_t{ 0 });
    CHECK_EQ(cache.entryCount(), std::size_t{ 0 });
}
