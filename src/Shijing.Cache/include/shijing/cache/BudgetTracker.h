#pragma once

// 线程安全的在途字节预算。
//
// 用法：提交/开始一次解码或预读前 tryReserve(估算字节)，任务完成、取消或异常退出时
// release(同一字节数)。tryReserve 失败表示当前预算已满，调用方可延后预读、降低目标尺寸或放弃本次任务。

#include "shijing/cache/CacheLimits.h"

#include <cstdint>
#include <mutex>

namespace shijing::cache {

class BudgetTracker {
public:
    struct Stats {
        std::uint64_t currentBytes = 0;
        std::uint64_t peakBytes = 0;
        std::uint64_t reservedTotal = 0;   // 成功预留的累计字节
        std::uint64_t releasedTotal = 0;   // 实际释放的累计字节
        std::uint64_t rejectedReservations = 0;
        std::uint64_t overReleasedBytes = 0; // release 超过当前在途量时被截断的部分
    };

    explicit BudgetTracker(std::uint64_t capBytes = kInFlightDecodeCapBytes);

    BudgetTracker(const BudgetTracker&) = delete;
    BudgetTracker& operator=(const BudgetTracker&) = delete;
    BudgetTracker(BudgetTracker&&) = delete;
    BudgetTracker& operator=(BudgetTracker&&) = delete;

    // 原子地尝试预留 bytes；成功返回 true。bytes==0 不占用预算且总是成功。
    bool tryReserve(std::uint64_t bytes);

    // 释放 bytes；若大于当前在途量则截断为当前在途量（不会下溢），返回实际释放的字节数。
    std::uint64_t release(std::uint64_t bytes);

    std::uint64_t inFlightBytes() const;
    std::uint64_t cap() const;
    std::uint64_t peakBytes() const;

    // 调整上限；已经成功预留的在途字节不会被强制回收，新预留会等到在途量降到新上限内才成功。
    void setCap(std::uint64_t capBytes);

    // 峰值统计清零为当前在途量（累计计数不清零）。
    void resetPeak();

    Stats stats() const;

private:
    mutable std::mutex mutex_;
    std::uint64_t capBytes_ = 0;
    Stats stats_;
};

} // namespace shijing::cache
