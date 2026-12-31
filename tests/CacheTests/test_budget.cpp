#include "test_support.h"

#include "shijing/cache/BudgetTracker.h"
#include "shijing/cache/CacheLimits.h"

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

using shijing::cache::BudgetTracker;
using shijing::cache::kInFlightDecodeCapBytes;

TEST_CASE(budget_tracker_reserve_release_and_caps) {
    BudgetTracker defaults;
    CHECK_EQ(defaults.cap(), kInFlightDecodeCapBytes);
    CHECK_EQ(defaults.cap(), std::uint64_t{ 128ULL * 1024ULL * 1024ULL });
    CHECK_EQ(defaults.inFlightBytes(), std::uint64_t{ 0 });
    CHECK_EQ(defaults.peakBytes(), std::uint64_t{ 0 });
    CHECK_EQ(defaults.release(0), std::uint64_t{ 0 });
    CHECK(defaults.tryReserve(0)); // 0 字节不占预算且成功
    CHECK_EQ(defaults.inFlightBytes(), std::uint64_t{ 0 });

    // 小上限 128 字节便于精确验证触顶/拒绝/超量释放。
    BudgetTracker budget(128);
    CHECK_EQ(budget.cap(), std::uint64_t{ 128 });
    CHECK(budget.tryReserve(100));
    CHECK_EQ(budget.inFlightBytes(), std::uint64_t{ 100 });
    CHECK_EQ(budget.peakBytes(), std::uint64_t{ 100 });
    CHECK(budget.tryReserve(28));
    CHECK_EQ(budget.inFlightBytes(), std::uint64_t{ 128 });
    CHECK_EQ(budget.peakBytes(), std::uint64_t{ 128 });
    CHECK(!budget.tryReserve(1));
    CHECK_EQ(budget.inFlightBytes(), std::uint64_t{ 128 });

    CHECK_EQ(budget.release(20), std::uint64_t{ 20 });
    CHECK_EQ(budget.inFlightBytes(), std::uint64_t{ 108 });
    CHECK(budget.tryReserve(20));
    CHECK_EQ(budget.inFlightBytes(), std::uint64_t{ 128 });
    CHECK(!budget.tryReserve(1));

    // 超量释放被截断为当前在途量，不会下溢；峰值不会因此下降。
    CHECK_EQ(budget.release(1000), std::uint64_t{ 128 });
    CHECK_EQ(budget.inFlightBytes(), std::uint64_t{ 0 });
    CHECK_EQ(budget.peakBytes(), std::uint64_t{ 128 });
    CHECK_EQ(budget.release(5), std::uint64_t{ 0 });
    const BudgetTracker::Stats stats = budget.stats();
    CHECK_EQ(stats.currentBytes, std::uint64_t{ 0 });
    CHECK_EQ(stats.peakBytes, std::uint64_t{ 128 });
    CHECK_EQ(stats.reservedTotal, std::uint64_t{ 148 });
    CHECK_EQ(stats.releasedTotal, std::uint64_t{ 148 });
    CHECK_EQ(stats.rejectedReservations, std::uint64_t{ 2 });
    CHECK_EQ(stats.overReleasedBytes, std::uint64_t{ 877 });

    // 将上限降到当前在途量以下：已有预留不被强制回收，新预留失败直到在途量回到新上限内。
    BudgetTracker adaptive(100);
    CHECK(adaptive.tryReserve(80));
    CHECK_EQ(adaptive.peakBytes(), std::uint64_t{ 80 });
    adaptive.setCap(50);
    CHECK_EQ(adaptive.cap(), std::uint64_t{ 50 });
    CHECK_EQ(adaptive.inFlightBytes(), std::uint64_t{ 80 });
    CHECK(!adaptive.tryReserve(1));
    CHECK_EQ(adaptive.release(30), std::uint64_t{ 30 });
    CHECK_EQ(adaptive.inFlightBytes(), std::uint64_t{ 50 });
    CHECK(!adaptive.tryReserve(1));
    CHECK_EQ(adaptive.release(1), std::uint64_t{ 1 });
    CHECK(adaptive.tryReserve(1));
    CHECK_EQ(adaptive.inFlightBytes(), std::uint64_t{ 50 });
    adaptive.setCap(200);
    CHECK(adaptive.tryReserve(50));
    CHECK_EQ(adaptive.inFlightBytes(), std::uint64_t{ 100 });
    CHECK_EQ(adaptive.peakBytes(), std::uint64_t{ 100 });
    adaptive.resetPeak();
    CHECK_EQ(adaptive.peakBytes(), std::uint64_t{ 100 });
    CHECK_EQ(adaptive.release(100), std::uint64_t{ 100 });
    CHECK_EQ(adaptive.peakBytes(), std::uint64_t{ 100 }); // 峰值保留
    CHECK_EQ(adaptive.stats().peakBytes, std::uint64_t{ 100 });
    CHECK_EQ(adaptive.stats().releasedTotal, std::uint64_t{ 131 });
    CHECK(adaptive.tryReserve(0));

    // 上限为 0：只有 0 字节预留可成功。
    BudgetTracker zero(0);
    CHECK(zero.tryReserve(0));
    CHECK(!zero.tryReserve(1));
    CHECK_EQ(zero.inFlightBytes(), std::uint64_t{ 0 });
    zero.setCap(1);
    CHECK(zero.tryReserve(1));
    CHECK_EQ(zero.inFlightBytes(), std::uint64_t{ 1 });
}

TEST_CASE(budget_tracker_is_thread_safe) {
    // 并发预留/释放：成功预留的总量必须恰好等于累计释放量，且峰值不超过上限。
    constexpr std::uint64_t kCap = 1024;
    constexpr std::uint64_t kChunk = 64;
    constexpr int kThreads = 6;
    constexpr int kLoops = 500;
    BudgetTracker budget(kCap);
    std::atomic<std::uint64_t> successes{ 0 };
    std::atomic<bool> start{ false };
    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            for (int i = 0; i < kLoops; ++i) {
                if (budget.tryReserve(kChunk)) {
                    successes.fetch_add(1, std::memory_order_relaxed);
                    if (((t + i) % 3) == 0) std::this_thread::yield();
                    budget.release(kChunk);
                }
            }
        });
    }
    start.store(true, std::memory_order_release);
    for (std::thread& thread : threads) thread.join();

    const BudgetTracker::Stats stats = budget.stats();
    CHECK(successes.load() > 0);
    CHECK_EQ(stats.currentBytes, std::uint64_t{ 0 });
    CHECK(stats.peakBytes > 0);
    CHECK(stats.peakBytes <= kCap);
    CHECK_EQ(stats.reservedTotal, successes.load() * kChunk);
    CHECK_EQ(stats.releasedTotal, stats.reservedTotal);
    CHECK(!budget.tryReserve(kCap + 1));

    // 竞争整块预算：恰好一个线程成功；其余失败，成功者在全部线程尝试后释放。
    constexpr int kRacers = 8;
    BudgetTracker racer(kCap);
    std::atomic<int> attemptCount{ 0 };
    std::atomic<int> winners{ 0 };
    std::atomic<bool> raceStart{ false };
    threads.clear();
    threads.reserve(kRacers);
    for (int t = 0; t < kRacers; ++t) {
        threads.emplace_back([&] {
            while (!raceStart.load(std::memory_order_acquire)) std::this_thread::yield();
            const bool won = racer.tryReserve(kCap);
            if (won) winners.fetch_add(1, std::memory_order_relaxed);
            attemptCount.fetch_add(1, std::memory_order_release);
            while (attemptCount.load(std::memory_order_acquire) < kRacers) std::this_thread::yield();
            if (won) racer.release(kCap);
        });
    }
    raceStart.store(true, std::memory_order_release);
    for (std::thread& thread : threads) thread.join();
    CHECK_EQ(winners.load(), 1);
    CHECK_EQ(racer.inFlightBytes(), std::uint64_t{ 0 });
    CHECK_EQ(racer.peakBytes(), kCap);
    CHECK_EQ(racer.stats().rejectedReservations, std::uint64_t{ kRacers - 1 });
    CHECK_EQ(racer.stats().reservedTotal, kCap);
    CHECK_EQ(racer.stats().releasedTotal, kCap);
}
