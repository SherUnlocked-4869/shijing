#pragma once

#include "shijing/navigation.h"
#include "shijing/types.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

namespace shijing::app {

// 生成单文件条目（只读取元数据，不解码）。
FileEntry describeFileEntry(const std::wstring& filePath, const std::wstring& relativePath = L"");
// 目录的卷内身份键（卷序列号 + 文件 ID），用于收藏重新关联时检测冲突。不可访问时返回空串。
std::wstring directoryIdentityKey(const std::wstring& directory);

// 同步枚举当前层 JPG/JPEG/PNG；只应在工作线程调用。session/seq 原样写入快照。
FolderSnapshot enumerateFolder(const std::wstring& directory, std::uint64_t session, std::uint64_t seq,
                               SortSpec sort, int artificialDelayMs = 0);

// 活动目录变更监听：ReadDirectoryChangesW 异步等待，回调在工作线程触发。
class DirectoryWatcher {
public:
    using Callback = std::function<void(bool overflowOrError)>;

    DirectoryWatcher() = default;
    ~DirectoryWatcher();
    DirectoryWatcher(const DirectoryWatcher&) = delete;
    DirectoryWatcher& operator=(const DirectoryWatcher&) = delete;

    bool start(const std::wstring& directory, Callback callback);
    void stop();
    bool running() const { return running_.load(); }

private:
    void loop();

    HANDLE dirHandle_ = INVALID_HANDLE_VALUE;
    HANDLE stopEvent_ = nullptr;
    std::thread thread_;
    Callback callback_;
    std::atomic<bool> stop_{ false };
    std::atomic<bool> running_{ false };
};

} // namespace shijing::app
