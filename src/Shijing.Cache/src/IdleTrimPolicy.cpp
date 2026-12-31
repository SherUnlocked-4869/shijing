#include "shijing/cache/IdleTrimPolicy.h"

#include <algorithm>

namespace shijing::cache {

IdleTrimTargets computeIdleTrimTargets(std::chrono::steady_clock::time_point now,
                                        std::chrono::steady_clock::time_point lastActivity,
                                        std::chrono::milliseconds idleDelay,
                                        std::uint64_t currentFrameBytes,
                                        std::uint64_t visibleThumbnailBytes) noexcept {
    idleDelay = (std::max)(idleDelay, std::chrono::milliseconds{ 0 });
    if (now < lastActivity) return {};
    if (now - lastActivity < idleDelay) return {};
    IdleTrimTargets targets;
    targets.idle = true;
    targets.cpuFrameTargetBytes = currentFrameBytes;
    targets.thumbnailTargetBytes = visibleThumbnailBytes;
    return targets;
}

IdleTrimPolicy::IdleTrimPolicy(std::chrono::milliseconds idleDelay)
    : idleDelay_((std::max)(idleDelay, std::chrono::milliseconds{ 0 })),
      lastActivity_(std::chrono::steady_clock::now()) {}

void IdleTrimPolicy::noteActivity(std::chrono::steady_clock::time_point now) noexcept {
    lastActivity_ = now;
}

void IdleTrimPolicy::noteActivity() noexcept {
    lastActivity_ = std::chrono::steady_clock::now();
}

bool IdleTrimPolicy::isIdle(std::chrono::steady_clock::time_point now) const noexcept {
    if (now < lastActivity_) return false;
    return (now - lastActivity_) >= idleDelay_;
}

IdleTrimTargets IdleTrimPolicy::targets(std::chrono::steady_clock::time_point now,
                                        std::uint64_t currentFrameBytes,
                                        std::uint64_t visibleThumbnailBytes) const noexcept {
    return computeIdleTrimTargets(now, lastActivity_, idleDelay_, currentFrameBytes, visibleThumbnailBytes);
}

} // namespace shijing::cache
