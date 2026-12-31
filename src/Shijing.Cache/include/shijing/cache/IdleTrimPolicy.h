#pragma once

// 空闲 30 秒后的降内存策略辅助（纯逻辑，不依赖 WinUI 定时器）。
//
// App 的空闲定时器在触发时调用 targets()：
//   * CPU 帧缓存目标 = 当前帧的像素字节数（FrameCache::trimTo(cpuFrameTargetBytes, 当前帧键)）；
//   * 缩略图内存缓存目标 = 当前可见缩略图的像素/资源字节数（由 App 按自己的内存缓存实现清理）。
// 文件磁盘缩略图缓存是持久的，不在此降内存策略内。
// 本类不做过期调度，也不内部同步；预期只在 UI/定时器线程使用。

#include <chrono>
#include <cstdint>

namespace shijing::cache {

inline constexpr std::chrono::milliseconds kDefaultIdleTrimDelay{ 30'000 };

struct IdleTrimTargets {
    bool idle = false;
    std::uint64_t cpuFrameTargetBytes = 0;   // 仅 idle 时有效：保留当前帧的字节数
    std::uint64_t thumbnailTargetBytes = 0;  // 仅 idle 时有效：保留可见缩略图的字节数
};

// 纯函数版本：idle 为 false 时目标字段均为 0，调用方必须先检查 idle。
IdleTrimTargets computeIdleTrimTargets(std::chrono::steady_clock::time_point now,
                                        std::chrono::steady_clock::time_point lastActivity,
                                        std::chrono::milliseconds idleDelay,
                                        std::uint64_t currentFrameBytes,
                                        std::uint64_t visibleThumbnailBytes) noexcept;

class IdleTrimPolicy {
public:
    explicit IdleTrimPolicy(std::chrono::milliseconds idleDelay = kDefaultIdleTrimDelay);

    // 任何用户交互（选图、滚动、缩放、换目录等）都应调用 noteActivity 重置空闲计时。
    void noteActivity(std::chrono::steady_clock::time_point now) noexcept;
    void noteActivity() noexcept;

    bool isIdle(std::chrono::steady_clock::time_point now) const noexcept;

    IdleTrimTargets targets(std::chrono::steady_clock::time_point now,
                            std::uint64_t currentFrameBytes,
                            std::uint64_t visibleThumbnailBytes) const noexcept;

    std::chrono::milliseconds idleDelay() const noexcept { return idleDelay_; }

private:
    std::chrono::milliseconds idleDelay_;
    std::chrono::steady_clock::time_point lastActivity_;
};

} // namespace shijing::cache
