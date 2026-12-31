#pragma once

// CPU 帧缓存：string 键 -> shared_ptr<shijing::DecodedFrame>，按像素字节数做 LRU 淘汰。
//
// * 计入 bytes() 的是 frame->pixels.size()（与 App 原有的 frameCache_ 计数口径一致），
//   不包含 vector 容量、shared_ptr 控制块或 DecodedFrame 对象本身的开销。
// * 内部 mutex 使所有公开方法线程安全；get/put 可以跨线程调用。
// * evict 回调在释放内部锁之后、由调用线程同步执行；回调内可以安全地再次调用本缓存。
// * 回调语义：条目因容量淘汰、trim/trimTo/setMaxBytes 或 clear 离开缓存时触发；
//   同键 put 覆盖旧帧不算离开缓存，不触发回调。回调抛出的异常会被吞掉，不影响缓存状态。

#include "shijing/cache/CacheLimits.h"
#include "shijing/types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace shijing::cache {

class FrameCache {
public:
    using FramePtr = std::shared_ptr<shijing::DecodedFrame>;
    using EvictCallback = std::function<void(const std::string& key)>;

    static constexpr std::uint64_t kDefaultMaxBytes = kCpuFrameCacheCapBytes;

    explicit FrameCache(std::uint64_t maxBytes = kDefaultMaxBytes, EvictCallback onEvict = {});
    ~FrameCache();

    FrameCache(const FrameCache&) = delete;
    FrameCache& operator=(const FrameCache&) = delete;
    FrameCache(FrameCache&&) = delete;
    FrameCache& operator=(FrameCache&&) = delete;

    // 命中时把条目移到 MRU 并返回同一 shared_ptr；未命中返回 nullptr。
    FramePtr get(const std::string& key);

    // 写入/覆盖一个帧。frame 为空或 pixels.size() > maxBytes() 时返回 false，且不改动已有缓存。
    bool put(const std::string& key, FramePtr frame);

    // 清空全部条目并触发回调。
    void clear();

    // 按 LRU 淘汰到 maxBytes() 以内；返回淘汰的条目数。
    std::size_t trim();

    // 按 LRU 淘汰到 targetBytes 以内，但保留 keepKey（若存在）。targetBytes 会被限制为不超过 maxBytes()。
    // 若 keepKey 本身的字节数已超过 targetBytes，保留该键且其余全部淘汰；返回淘汰的条目数。
    std::size_t trimTo(std::uint64_t targetBytes, const std::string& keepKey = {});

    // 新上限立即生效并触发必要的淘汰；可以设为 0。
    void setMaxBytes(std::uint64_t maxBytes);
    std::uint64_t maxBytes() const;

    void setEvictCallback(EvictCallback onEvict);

    std::uint64_t bytes() const;
    std::size_t entryCount() const;

private:
    struct Entry {
        FramePtr frame;
        std::uint64_t bytes = 0;
        std::list<std::string>::iterator lru{};
    };

    std::size_t evictToTargetLocked(std::uint64_t targetBytes, const std::string& keepKey,
                                    std::vector<std::string>& evicted);
    static void notify(const EvictCallback& callback, const std::vector<std::string>& keys) noexcept;

    mutable std::mutex mutex_;
    std::uint64_t maxBytes_ = kDefaultMaxBytes;
    std::uint64_t totalBytes_ = 0;
    std::unordered_map<std::string, Entry> index_;
    std::list<std::string> lru_; // front = MRU, back = LRU
    EvictCallback onEvict_;
};

} // namespace shijing::cache
