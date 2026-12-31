#include "shijing/cache/FrameCache.h"

#include <algorithm>

namespace shijing::cache {

FrameCache::FrameCache(std::uint64_t maxBytes, EvictCallback onEvict)
    : maxBytes_(maxBytes), onEvict_(std::move(onEvict)) {}

FrameCache::~FrameCache() = default;

FrameCache::FramePtr FrameCache::get(const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = index_.find(key);
    if (it == index_.end()) return nullptr;
    lru_.splice(lru_.begin(), lru_, it->second.lru);
    return it->second.frame;
}

bool FrameCache::put(const std::string& key, FramePtr frame) {
    if (!frame) return false;
    const std::uint64_t frameBytes = static_cast<std::uint64_t>(frame->pixels.size());
    std::vector<std::string> evicted;
    EvictCallback callback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (frameBytes > maxBytes_) return false;
        const auto it = index_.find(key);
        if (it != index_.end()) {
            // 同键覆盖：替换旧帧并移到 MRU，不回调（缓存键集合没有变化）。
            totalBytes_ -= it->second.bytes;
            it->second.frame = std::move(frame);
            it->second.bytes = frameBytes;
            lru_.splice(lru_.begin(), lru_, it->second.lru);
        } else {
            lru_.push_front(key);
            Entry entry;
            entry.frame = std::move(frame);
            entry.bytes = frameBytes;
            entry.lru = lru_.begin();
            index_.emplace(key, std::move(entry));
        }
        totalBytes_ += frameBytes;
        evictToTargetLocked(maxBytes_, key, evicted);
        if (!evicted.empty()) callback = onEvict_;
    }
    notify(callback, evicted);
    return true;
}

void FrameCache::clear() {
    std::vector<std::string> removed;
    EvictCallback callback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        removed.reserve(index_.size());
        for (auto it = lru_.rbegin(); it != lru_.rend(); ++it) removed.push_back(*it); // LRU -> MRU
        index_.clear();
        lru_.clear();
        totalBytes_ = 0;
        if (!removed.empty()) callback = onEvict_;
    }
    notify(callback, removed);
}

std::size_t FrameCache::trim() {
    std::vector<std::string> evicted;
    EvictCallback callback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        evictToTargetLocked(maxBytes_, {}, evicted);
        if (!evicted.empty()) callback = onEvict_;
    }
    notify(callback, evicted);
    return evicted.size();
}

std::size_t FrameCache::trimTo(std::uint64_t targetBytes, const std::string& keepKey) {
    std::vector<std::string> evicted;
    EvictCallback callback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        evictToTargetLocked(std::min(targetBytes, maxBytes_), keepKey, evicted);
        if (!evicted.empty()) callback = onEvict_;
    }
    notify(callback, evicted);
    return evicted.size();
}

void FrameCache::setMaxBytes(std::uint64_t maxBytes) {
    std::vector<std::string> evicted;
    EvictCallback callback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        maxBytes_ = maxBytes;
        evictToTargetLocked(maxBytes_, {}, evicted);
        if (!evicted.empty()) callback = onEvict_;
    }
    notify(callback, evicted);
}

std::uint64_t FrameCache::maxBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return maxBytes_;
}

void FrameCache::setEvictCallback(EvictCallback onEvict) {
    std::lock_guard<std::mutex> lock(mutex_);
    onEvict_ = std::move(onEvict);
}

std::uint64_t FrameCache::bytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return totalBytes_;
}

std::size_t FrameCache::entryCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return index_.size();
}

std::size_t FrameCache::evictToTargetLocked(std::uint64_t targetBytes, const std::string& keepKey,
                                           std::vector<std::string>& evicted) {
    while (totalBytes_ > targetBytes && !lru_.empty()) {
        auto victim = lru_.end();
        for (auto it = lru_.end(); it != lru_.begin();) {
            --it;
            if (keepKey.empty() || *it != keepKey) {
                victim = it;
                break;
            }
        }
        if (victim == lru_.end()) break; // 只剩受保护的 keepKey
        const auto indexIt = index_.find(*victim);
        if (indexIt == index_.end()) {
            lru_.erase(victim); // 防御：正常路径不会走到
            continue;
        }
        totalBytes_ -= indexIt->second.bytes;
        evicted.push_back(*victim);
        index_.erase(indexIt);
        lru_.erase(victim);
    }
    return evicted.size();
}

void FrameCache::notify(const EvictCallback& callback, const std::vector<std::string>& keys) noexcept {
    if (!callback) return;
    for (const std::string& key : keys) {
        try {
            callback(key);
        } catch (...) {
            // 缓存状态已提交；回调异常不能破坏调用方的缓存操作。
        }
    }
}

} // namespace shijing::cache
