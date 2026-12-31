#include "pch.h"
#include "Files/FolderService.h"
#include "Ui/Ui.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <vector>

using namespace shijing::ui;

namespace shijing::app {

namespace {
constexpr std::int64_t kFiletimeUnixEpoch = 116444736000000000LL;

std::int64_t filetimeToUnixMs(const FILETIME& ft) {
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return static_cast<std::int64_t>((static_cast<std::int64_t>(u.QuadPart) - kFiletimeUnixEpoch) / 10000LL);
}

std::wstring identityForFile(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    BY_HANDLE_FILE_INFORMATION info{};
    std::wstring key;
    if (GetFileInformationByHandle(h, &info)) {
        const std::uint64_t volume = (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
        const std::uint64_t index = (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
        (void)volume;
        key = makeFileIdentityKey(info.dwVolumeSerialNumber, index);
    }
    CloseHandle(h);
    return key;
}

FileEntry fillEntry(const std::wstring& fullPath, const std::wstring& name, const WIN32_FILE_ATTRIBUTE_DATA* attr) {
    FileEntry e;
    e.path = normalizeDisplayPath(fullPath);
    e.name = name;
    e.relativePath = normalizeRelativePath(name);
    const std::wstring ext = fileExtensionLower(name);
    e.format = formatFromExtension(ext);
    e.revision.identityKey = identityForFile(e.path);
    e.revision.relativePath = e.relativePath;
    if (attr) {
        e.revision.size = (static_cast<std::int64_t>(attr->nFileSizeHigh) << 32) | attr->nFileSizeLow;
        e.revision.modifiedMs = filetimeToUnixMs(attr->ftLastWriteTime);
    } else {
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (GetFileAttributesExW(e.path.c_str(), GetFileExInfoStandard, &a)) {
            e.revision.size = (static_cast<std::int64_t>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
            e.revision.modifiedMs = filetimeToUnixMs(a.ftLastWriteTime);
        }
    }
    e.revision.changeGen = 0;
    return e;
}

std::wstring describeWin32Error(DWORD code, const std::wstring& directory) {
    switch (code) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            return L"文件夹不存在或已被移动：" + directory;
        case ERROR_ACCESS_DENIED:
            return L"没有权限访问这个文件夹";
        case ERROR_NOT_READY:
        case ERROR_UNEXP_NET_ERR:
        case ERROR_NETWORK_UNREACHABLE:
        case ERROR_BAD_NETPATH:
        case ERROR_GEN_FAILURE:
            return L"磁盘或网络位置当前离线";
        default:
            return L"读取文件夹失败（错误 " + std::to_wstring(code) + L"）";
    }
}

ViewerError::Code classifyWin32Error(DWORD code) {
    switch (code) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            return ViewerError::Code::NotFound;
        case ERROR_ACCESS_DENIED:
            return ViewerError::Code::AccessDenied;
        case ERROR_NOT_READY:
        case ERROR_UNEXP_NET_ERR:
        case ERROR_NETWORK_UNREACHABLE:
        case ERROR_BAD_NETPATH:
        case ERROR_GEN_FAILURE:
            return ViewerError::Code::Offline;
        default:
            return ViewerError::Code::Unknown;
    }
}
} // namespace

FileEntry describeFileEntry(const std::wstring& filePath, const std::wstring& relativePath) {
    const std::wstring full = normalizeDisplayPath(filePath);
    const std::wstring baseName = std::filesystem::path(full).filename().wstring();
    WIN32_FILE_ATTRIBUTE_DATA a{};
    GetFileAttributesExW(full.c_str(), GetFileExInfoStandard, &a);
    FileEntry e = fillEntry(full, baseName.empty() ? full : baseName, &a);
    if (!relativePath.empty()) {
        e.relativePath = normalizeRelativePath(relativePath);
        e.revision.relativePath = e.relativePath;
    }
    return e;
}

FolderSnapshot enumerateFolder(const std::wstring& directoryRaw, std::uint64_t session, std::uint64_t seq,
                               SortSpec sort, int artificialDelayMs) {
    FolderSnapshot snap;
    snap.session = session;
    snap.seq = seq;
    snap.directory = normalizeDisplayPath(directoryRaw);
    snap.complete = true;
    if (artificialDelayMs > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(artificialDelayMs));
    }
    if (directoryRaw.empty()) {
        snap.accessible = false;
        snap.error.code = ViewerError::Code::NotFound;
        snap.error.title = L"无法访问文件夹";
        snap.error.message = L"没有指定文件夹";
        return snap;
    }
    const DWORD attrs = GetFileAttributesW(directoryRaw.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        const DWORD err = GetLastError();
        snap.accessible = false;
        snap.error.code = classifyWin32Error(err);
        snap.error.title = L"无法访问文件夹";
        snap.error.message = describeWin32Error(err, snap.directory);
        snap.error.canRetry = true;
        return snap;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        snap.accessible = false;
        snap.error.code = ViewerError::Code::NotFound;
        snap.error.title = L"无法访问文件夹";
        snap.error.message = L"所选路径不是文件夹";
        return snap;
    }

    std::wstring pattern = directoryRaw;
    if (!pattern.empty() && pattern.back() != L'\\' && pattern.back() != L'/') pattern.push_back(L'\\');
    pattern += L"*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_NO_MORE_FILES) {
            snap.complete = true;
            snap.accessible = true;
            return snap;
        }
        snap.accessible = false;
        snap.error.code = classifyWin32Error(err);
        snap.error.title = L"无法访问文件夹";
        snap.error.message = describeWin32Error(err, snap.directory);
        snap.error.canRetry = true;
        return snap;
    }
    std::vector<FileEntry> entries;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const std::wstring name = fd.cFileName;
        if (!isSupportedImageName(name)) continue;
        std::wstring full = directoryRaw;
        if (!full.empty() && full.back() != L'\\' && full.back() != L'/') full.push_back(L'\\');
        full += name;
        WIN32_FILE_ATTRIBUTE_DATA a{};
        a.dwFileAttributes = fd.dwFileAttributes;
        a.ftCreationTime = fd.ftCreationTime;
        a.ftLastAccessTime = fd.ftLastAccessTime;
        a.ftLastWriteTime = fd.ftLastWriteTime;
        a.nFileSizeHigh = fd.nFileSizeHigh;
        a.nFileSizeLow = fd.nFileSizeLow;
        entries.push_back(fillEntry(full, name, &a));
    } while (FindNextFileW(h, &fd));
    const DWORD loopErr = GetLastError();
    FindClose(h);
    if (loopErr != ERROR_NO_MORE_FILES && loopErr != 0) {
        snap.accessible = false;
        snap.error.code = classifyWin32Error(loopErr);
        snap.error.title = L"读取文件夹时出错";
        snap.error.message = describeWin32Error(loopErr, snap.directory);
        return snap;
    }
    sortEntries(entries, sort);
    snap.entries = std::move(entries);
    snap.complete = true;
    snap.accessible = true;
    return snap;
}

DirectoryWatcher::~DirectoryWatcher() { stop(); }

bool DirectoryWatcher::start(const std::wstring& directory, Callback callback) {
    stop();
    if (!isDirectoryPath(directory)) return false;
    HANDLE h = CreateFileW(directory.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    HANDLE stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stopEvent) { CloseHandle(h); return false; }
    callback_ = std::move(callback);
    dirHandle_ = h;
    stopEvent_ = stopEvent;
    stop_.store(false);
    running_.store(true);
    thread_ = std::thread([this] { loop(); });
    return true;
}

void DirectoryWatcher::stop() {
    if (thread_.joinable()) {
        stop_.store(true);
        if (stopEvent_) SetEvent(stopEvent_);
        if (dirHandle_ != INVALID_HANDLE_VALUE) CancelIoEx(dirHandle_, nullptr);
        thread_.join();
    }
    if (stopEvent_) { CloseHandle(stopEvent_); stopEvent_ = nullptr; }
    if (dirHandle_ != INVALID_HANDLE_VALUE) { CloseHandle(dirHandle_); dirHandle_ = INVALID_HANDLE_VALUE; }
    running_.store(false);
}

void DirectoryWatcher::loop() {
    std::array<BYTE, 64 * 1024> buffer{};
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) { running_.store(false); return; }
    const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE |
                         FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION;
    while (!stop_.load()) {
        ResetEvent(ov.hEvent);
        DWORD bytes = 0;
        const BOOL ok = ReadDirectoryChangesW(dirHandle_, buffer.data(), static_cast<DWORD>(buffer.size()), FALSE, filter,
                                             nullptr, &ov, nullptr);
        if (!ok) {
            const DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                if (!stop_.load() && callback_) callback_(true);
                break;
            }
        }
        HANDLE waits[2] = { ov.hEvent, stopEvent_ };
        const DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        if (w == WAIT_OBJECT_0 + 1) {
            CancelIoEx(dirHandle_, &ov);
            break;
        }
        if (w != WAIT_OBJECT_0) {
            if (!stop_.load() && callback_) callback_(true);
            break;
        }
        DWORD got = 0;
        const BOOL result = GetOverlappedResult(dirHandle_, &ov, &got, FALSE);
        if (stop_.load()) break;
        if (!result || got == 0) {
            if (callback_) callback_(true);
        } else {
            if (callback_) callback_(false);
        }
    }
    CloseHandle(ov.hEvent);
    running_.store(false);
}

} // namespace shijing::app
