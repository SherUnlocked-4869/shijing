#pragma once

#include "Imaging/WicDecoder.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <unordered_map>
#include <vector>

namespace shijing::app {

enum class DecodePriority : int { Interactive = 0, Prefetch = 10, Thumbnail = 20 };

// 有界解码服务：固定工作线程，按优先级取任务；取消仅作为节流，呈现权利由 PresentGate 决定。
class DecodeService {
public:
    using Callback = std::function<void(const imaging::DecodeOutcome&)>;

    explicit DecodeService(int workers = 2);
    ~DecodeService();
    DecodeService(const DecodeService&) = delete;
    DecodeService& operator=(const DecodeService&) = delete;

    void start();
    void stop();
    std::uint64_t submit(DecodePriority priority, imaging::DecodeOptions options, Callback callback);
    void cancel(std::uint64_t id);
    void cancelMany(const std::vector<std::uint64_t>& ids);
    std::size_t pendingCount() const;

    std::uint64_t completedCount() const { return completed_.load(); }
    std::uint64_t failedCount() const { return failed_.load(); }
    std::uint64_t canceledCount() const { return canceled_.load(); }

private:
    struct Job {
        std::uint64_t id = 0;
        std::uint64_t serial = 0;
        DecodePriority priority = DecodePriority::Interactive;
        imaging::DecodeOptions options;
        Callback callback;
        std::shared_ptr<std::atomic<bool>> cancel;
    };
    struct Compare {
        bool operator()(const std::shared_ptr<Job>& a, const std::shared_ptr<Job>& b) const {
            if (a->priority != b->priority) return static_cast<int>(a->priority) > static_cast<int>(b->priority);
            return a->serial > b->serial;
        }
    };
    void workerLoop();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::priority_queue<std::shared_ptr<Job>, std::vector<std::shared_ptr<Job>>, Compare> queue_;
    std::unordered_map<std::uint64_t, std::shared_ptr<Job>> jobs_;
    std::vector<std::thread> workers_;
    int workerCount_ = 2;
    bool started_ = false;
    bool stopping_ = false;
    std::uint64_t nextId_ = 1;
    std::uint64_t nextSerial_ = 1;
    std::atomic<std::uint64_t> completed_{ 0 };
    std::atomic<std::uint64_t> failed_{ 0 };
    std::atomic<std::uint64_t> canceled_{ 0 };
};

} // namespace shijing::app
