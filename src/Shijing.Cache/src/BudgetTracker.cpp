#include "shijing/cache/BudgetTracker.h"

#include <algorithm>
#include <limits>

namespace shijing::cache {

BudgetTracker::BudgetTracker(std::uint64_t capBytes) : capBytes_(capBytes) {}

bool BudgetTracker::tryReserve(std::uint64_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (bytes == 0) return true;
    // 不直接写 capBytes_ - current（setCap 可能把上限降到在途量以下，减法会下溢）。
    if (bytes > capBytes_ || stats_.currentBytes > capBytes_ - bytes) {
        ++stats_.rejectedReservations;
        return false;
    }
    stats_.currentBytes += bytes;
    stats_.reservedTotal += bytes;
    stats_.peakBytes = (std::max)(stats_.peakBytes, stats_.currentBytes);
    return true;
}

std::uint64_t BudgetTracker::release(std::uint64_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::uint64_t actual = bytes;
    if (actual > stats_.currentBytes) {
        stats_.overReleasedBytes += actual - stats_.currentBytes;
        actual = stats_.currentBytes;
    }
    stats_.currentBytes -= actual;
    stats_.releasedTotal += actual;
    return actual;
}

std::uint64_t BudgetTracker::inFlightBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_.currentBytes;
}

std::uint64_t BudgetTracker::cap() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return capBytes_;
}

std::uint64_t BudgetTracker::peakBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_.peakBytes;
}

void BudgetTracker::setCap(std::uint64_t capBytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    capBytes_ = capBytes;
}

void BudgetTracker::resetPeak() {
    std::lock_guard<std::mutex> lock(mutex_);
    stats_.peakBytes = stats_.currentBytes;
}

BudgetTracker::Stats BudgetTracker::stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_;
}

} // namespace shijing::cache
