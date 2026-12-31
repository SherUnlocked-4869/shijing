#include "pch.h"
#include "Imaging/DecodeService.h"

#include <algorithm>

namespace shijing::app {

DecodeService::DecodeService(int workers) : workerCount_(std::clamp(workers, 1, 8)) {}

DecodeService::~DecodeService() { stop(); }

void DecodeService::start() {
    std::lock_guard lock(mutex_);
    if (started_) return;
    started_ = true;
    stopping_ = false;
    workers_.reserve(static_cast<std::size_t>(workerCount_));
    for (int i = 0; i < workerCount_; ++i) {
        workers_.emplace_back([this] { workerLoop(); });
    }
}

void DecodeService::stop() {
    {
        std::lock_guard lock(mutex_);
        if (!started_) return;
        stopping_ = true;
        for (auto& [id, job] : jobs_) {
            if (job && job->cancel) job->cancel->store(true);
        }
    }
    cv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
    {
        std::lock_guard lock(mutex_);
        started_ = false;
        stopping_ = false;
        jobs_.clear();
        while (!queue_.empty()) queue_.pop();
    }
}

std::uint64_t DecodeService::submit(DecodePriority priority, imaging::DecodeOptions options, Callback callback) {
    auto job = std::make_shared<Job>();
    job->priority = priority;
    job->options = std::move(options);
    job->callback = std::move(callback);
    job->cancel = std::make_shared<std::atomic<bool>>(false);
    job->options.cancel = job->cancel.get();
    {
        std::lock_guard lock(mutex_);
        job->id = nextId_++;
        job->serial = nextSerial_++;
        jobs_[job->id] = job;
        queue_.push(job);
    }
    cv_.notify_one();
    return job->id;
}

void DecodeService::cancel(std::uint64_t id) {
    std::lock_guard lock(mutex_);
    auto it = jobs_.find(id);
    if (it != jobs_.end() && it->second && it->second->cancel) {
        it->second->cancel->store(true);
    }
}

void DecodeService::cancelMany(const std::vector<std::uint64_t>& ids) {
    std::lock_guard lock(mutex_);
    for (auto id : ids) {
        auto it = jobs_.find(id);
        if (it != jobs_.end() && it->second && it->second->cancel) {
            it->second->cancel->store(true);
        }
    }
}

std::size_t DecodeService::pendingCount() const {
    std::lock_guard lock(mutex_);
    return jobs_.size();
}

void DecodeService::workerLoop() {
    const HRESULT comInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    struct ComScope {
        HRESULT hr;
        ~ComScope() { if (SUCCEEDED(hr)) CoUninitialize(); }
    } comScope{ comInit };
    while (true) {
        std::shared_ptr<Job> job;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_ && queue_.empty()) return;
            job = queue_.top();
            queue_.pop();
        }
        if (!job) continue;
        if (job->cancel->load()) {
            canceled_.fetch_add(1);
            std::lock_guard lock(mutex_);
            jobs_.erase(job->id);
            continue;
        }
        imaging::DecodeOutcome outcome;
        try {
            outcome = imaging::decodeFile(job->options);
        } catch (...) {
            outcome.ok = false;
            outcome.error.code = ViewerError::Code::Unknown;
            outcome.error.title = L"解码失败";
            outcome.error.message = L"解码器发生异常";
        }
        if (job->cancel->load()) {
            canceled_.fetch_add(1);
            std::lock_guard lock(mutex_);
            jobs_.erase(job->id);
            continue;
        }
        if (outcome.ok) completed_.fetch_add(1); else failed_.fetch_add(1);
        try {
            if (job->callback) job->callback(outcome);
        } catch (...) {
        }
        {
            std::lock_guard lock(mutex_);
            jobs_.erase(job->id);
        }
    }
}

} // namespace shijing::app
