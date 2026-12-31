#include "test_support.h"

#include "shijing/cache/IdleTrimPolicy.h"

#include <chrono>
#include <cstdint>

using shijing::cache::IdleTrimPolicy;
using shijing::cache::IdleTrimTargets;
using shijing::cache::computeIdleTrimTargets;
using shijing::cache::kDefaultIdleTrimDelay;
using Clock = std::chrono::steady_clock;

TEST_CASE(idle_trim_policy_30s_targets) {
    CHECK_EQ(kDefaultIdleTrimDelay.count(), std::int64_t{ 30000 });
    const auto base = Clock::now();
    IdleTrimPolicy policy;
    CHECK_EQ(policy.idleDelay().count(), std::int64_t{ 30000 });
    CHECK(policy.idleDelay() == std::chrono::milliseconds{ 30000 });
    policy.noteActivity(base);
    CHECK(!policy.isIdle(base));
    CHECK(!policy.isIdle(base + std::chrono::milliseconds{ 29'999 }));

    const IdleTrimTargets early = policy.targets(base + std::chrono::seconds{ 10 }, 4096, 777);
    CHECK(!early.idle);
    CHECK_EQ(early.cpuFrameTargetBytes, std::uint64_t{ 0 });
    CHECK_EQ(early.thumbnailTargetBytes, std::uint64_t{ 0 });

    // 恰好 30 秒即算空闲。
    CHECK(policy.isIdle(base + std::chrono::seconds{ 30 }));
    const IdleTrimTargets due = policy.targets(base + std::chrono::seconds{ 30 }, 4096, 777);
    CHECK(due.idle);
    CHECK_EQ(due.cpuFrameTargetBytes, std::uint64_t{ 4096 }); // 保留当前帧
    CHECK_EQ(due.thumbnailTargetBytes, std::uint64_t{ 777 }); // 保留可见缩略图

    const IdleTrimTargets empty = policy.targets(base + std::chrono::seconds{ 45 }, 0, 0);
    CHECK(empty.idle);
    CHECK_EQ(empty.cpuFrameTargetBytes, std::uint64_t{ 0 });
    CHECK_EQ(empty.thumbnailTargetBytes, std::uint64_t{ 0 });

    // 交互重置计时；下一次 30 秒边界重新计算。
    policy.noteActivity(base + std::chrono::seconds{ 60 });
    CHECK(!policy.isIdle(base + std::chrono::seconds{ 89 }));
    CHECK(!policy.isIdle(base + std::chrono::milliseconds{ 89'999 }));
    CHECK(policy.isIdle(base + std::chrono::seconds{ 90 }));
    const IdleTrimTargets afterReset = policy.targets(base + std::chrono::seconds{ 90 }, 512, 1024);
    CHECK(afterReset.idle);
    CHECK_EQ(afterReset.cpuFrameTargetBytes, std::uint64_t{ 512 });
    CHECK_EQ(afterReset.thumbnailTargetBytes, std::uint64_t{ 1024 });

    // 轻微时钟回拨（now < lastActivity）视为不空闲，不产生负 elapsed。
    CHECK(!policy.isIdle(base + std::chrono::seconds{ 59 }));
    const IdleTrimTargets backwards = policy.targets(base + std::chrono::seconds{ 59 }, 1, 2);
    CHECK(!backwards.idle);
    CHECK_EQ(backwards.cpuFrameTargetBytes, std::uint64_t{ 0 });

    // 无参 noteActivity() 使用当前时间。
    policy.noteActivity();
    CHECK(!policy.isIdle(Clock::now()));

    // 自定义延迟（例如测试用的 5 ms）与 0 延迟。
    IdleTrimPolicy fast(std::chrono::milliseconds{ 5 });
    const auto t0 = Clock::now();
    fast.noteActivity(t0);
    CHECK(!fast.isIdle(t0 + std::chrono::milliseconds{ 4 }));
    CHECK(fast.isIdle(t0 + std::chrono::milliseconds{ 5 }));
    IdleTrimPolicy instant(std::chrono::milliseconds{ 0 });
    const auto t1 = Clock::now();
    instant.noteActivity(t1);
    CHECK(instant.isIdle(t1));
    IdleTrimPolicy negative(std::chrono::milliseconds{ -100 });
    CHECK_EQ(negative.idleDelay().count(), std::int64_t{ 0 });
    CHECK(negative.isIdle(Clock::now()));

    // 纯函数版本可脱离对象/定时器直接使用；空闲前目标为 0，调用方必须检查 idle。
    const IdleTrimTargets pure = computeIdleTrimTargets(base + std::chrono::seconds{ 30 }, base,
                                                       std::chrono::milliseconds{ 30000 }, 321, 654);
    CHECK(pure.idle);
    CHECK_EQ(pure.cpuFrameTargetBytes, std::uint64_t{ 321 });
    CHECK_EQ(pure.thumbnailTargetBytes, std::uint64_t{ 654 });
    const IdleTrimTargets premature = computeIdleTrimTargets(base + std::chrono::milliseconds{ 29'999 }, base,
                                                             std::chrono::milliseconds{ 30000 }, 321, 654);
    CHECK(!premature.idle);
    CHECK_EQ(premature.cpuFrameTargetBytes, std::uint64_t{ 0 });
    CHECK_EQ(premature.thumbnailTargetBytes, std::uint64_t{ 0 });
    const IdleTrimTargets zeroDelay = computeIdleTrimTargets(base, base, std::chrono::milliseconds{ 0 }, 10, 20);
    CHECK(zeroDelay.idle);
    CHECK_EQ(zeroDelay.cpuFrameTargetBytes, std::uint64_t{ 10 });
    CHECK_EQ(zeroDelay.thumbnailTargetBytes, std::uint64_t{ 20 });
    const IdleTrimTargets negativeDelay = computeIdleTrimTargets(base, base, std::chrono::milliseconds{ -1000 }, 10, 20);
    CHECK(negativeDelay.idle);
    const IdleTrimTargets back = computeIdleTrimTargets(base, base + std::chrono::seconds{ 1 },
                                                        std::chrono::milliseconds{ 30000 }, 10, 20);
    CHECK(!back.idle);
}
