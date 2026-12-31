#pragma once

// 磁盘缩略图缓存（不依赖 WinUI / App pch，仅使用 std 与 Windows API）。
//
// 目录：默认 %LOCALAPPDATA%\Shijing\thumbnails，可通过 root 参数指定；库只读写 root 下的
// 缓存文件与 .tmp-<pid>-<seq> 临时文件，从不把缓存写到图片所在目录。
//
// 键：makeThumbnailKey(FileEntry, tw, th, formatVersion) 生成 32 位小写十六进制字符串
// （SHA-256 截断到 128 bit）。由 revision.identityKey、relativePath、name、size、
// modifiedMs、目标宽高和缓存格式版本决定；不使用绝对路径，因此同目录整体移动后仍命中。
// 文件名使用该稳定哈希（<key>.sjthumb），避免特殊字符/超长路径。
//
// 条目格式：小端紧凑二进制，magic "SJTHUMB\0"、版本、headerBytes、flags、keyLength、
// totalFileBytes、pixelBytes、quality、完整 ImageMetadata、Ticket、解码统计、stride、
// 两个 limitedPreview、保留字段、32 字节 key、BGRA8 预乘像素、末尾 CRC-32（覆盖之前全部字节）。
// 读取时校验结构、尺寸/stride/边界、保留字段、key、总长度和 CRC；损坏/超大条目会被删除并视为 miss。
//
// 写原子性：同目录 .tmp-<pid>-<seq> 写全 -> FlushFileBuffers -> CloseHandle ->
// MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)。失败时删除临时文件。
// 启动、重新启用（scan）及 cleanupStaleTemps() 时删除超过 24 小时的 .tmp-<pid>-<seq>。
//
// 淘汰：按 LRU 淘汰到 maxBytes 以内。会话内使用内存访问表；启动 scan 时以文件最后写入时间
// 作为冷热顺序的初始值（读取不更新文件时间，避免额外写盘）。
// 总大小永远不超过 512 MiB 硬上限，setMaxBytes 与构造参数都会被限制到 [0, 512 MiB]。
//
// 并发：同一实例的所有公开方法由内部 mutex 串行化；目录写读使用共享句柄和原子替换，
// 但多个实例同时 scan 与写同一条目不在一致性保证内（建议 App 只用一个实例）。
//
// 禁用：setEnabled(false) 后 get 返回 miss、put 不写盘；已有文件与内存索引保留，
// usageBytes()/entryCount() 仍反映已缓存内容（供设置页显示占用）。再次启用会 scan 重建索引。
// clear() 在禁用状态下也可调用，删除缓存文件并重置索引。

#include "shijing/cache/CacheLimits.h"
#include "shijing/types.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace shijing::cache {

// 缓存条目二进制格式与键生成算法共享这一版本号。修改条目布局/像素语义/键序列化时递增。
inline constexpr std::uint32_t kThumbnailCacheFormatVersion = 1;

// 生成 32 位小写十六进制键（SHA-256 截断至 128 bit）。
// 字段顺序：formatVersion、targetWidth、targetHeight、identityKey、relativePath、name、
// revision.size、revision.modifiedMs；宽字符串按 UTF-16 小端码元编码，字段均带长度/固定宽度，
// 因此字段边界不会混淆。entry.path 与 revision.changeGen 不参与。
std::string makeThumbnailKey(const shijing::FileEntry& entry,
                             std::uint32_t targetWidth,
                             std::uint32_t targetHeight,
                             std::uint32_t formatVersion = kThumbnailCacheFormatVersion);

bool isValidThumbnailKey(std::string_view key) noexcept;

class DiskThumbnailCache {
public:
    static constexpr std::uint64_t kDefaultMaxBytes = kDiskThumbnailCacheCapBytes;
    static constexpr std::uint64_t kHardMaxBytes = kDiskThumbnailCacheHardMaxBytes;
    static constexpr std::chrono::seconds kDefaultStaleTempAge = std::chrono::hours(24);

    struct Stats {
        std::uint64_t hits = 0;              // 成功 get
        std::uint64_t misses = 0;            // 未返回数据的 get（含禁用、未索引、损坏）
        std::uint64_t puts = 0;              // 成功 put
        std::uint64_t putRejected = 0;       // 禁用/非法键/非法帧/超过预算/写失败
        std::uint64_t corruptEntries = 0;    // 已删除的损坏或超预算条目
        std::uint64_t evictions = 0;         // 因容量被淘汰的条目
        std::uint64_t bytesEvicted = 0;      // 被淘汰条目的编码字节数
        std::uint64_t bytesWritten = 0;      // 成功写入的编码字节数
        std::uint64_t bytesRead = 0;         // 成功 get 读回的编码字节数
        std::uint64_t staleTempsRemoved = 0;
        std::uint64_t ioErrors = 0;          // 非“文件不存在”的读写/删除失败
    };

    // 返回 %LOCALAPPDATA%\Shijing\thumbnails（无 LOCALAPPDATA 时依次回退到
    // %USERPROFILE%\AppData\Local\Shijing\thumbnails、%TEMP%\Shijing\thumbnails）。
    static std::wstring defaultRoot();

    // root 为空使用 defaultRoot()。maxBytes 被限制到 [0, kHardMaxBytes]。
    // 构造时创建 root 并执行 scan（清理超龄临时文件、校验已有条目、建立 LRU 索引）；
    // enabled=false 时仍扫描以显示占用，但 get miss / put 不写。
    explicit DiskThumbnailCache(std::wstring root = {},
                               std::uint64_t maxBytes = kDefaultMaxBytes,
                               bool enabled = true);
    ~DiskThumbnailCache();

    DiskThumbnailCache(const DiskThumbnailCache&) = delete;
    DiskThumbnailCache& operator=(const DiskThumbnailCache&) = delete;
    DiskThumbnailCache(DiskThumbnailCache&&) = delete;
    DiskThumbnailCache& operator=(DiskThumbnailCache&&) = delete;

    // 成功时把完整 DecodedFrame（ticket、quality、meta、stride、pixels、decodeMs、queueMs、
    // requestId、limitedPreview）恢复到 out，并刷新 LRU；失败时 out 不变并返回 false。
    bool get(const std::string& key, shijing::DecodedFrame& out);

    // 仅接受 BGRA8 预乘 DecodedFrame：meta.width/height > 0、stride % 4 == 0、
    // stride >= width*4、pixels.size() == stride*height、quality/format 在枚举范围内。
    // key 必须由 makeThumbnailKey 生成（32 位小写十六进制）。成功返回 true。
    bool put(const std::string& key, const shijing::DecodedFrame& frame);

    // 删除本库管理的缓存条目（<32hex>.sjthumb）与 .tmp-<digits>-<digits> 临时文件；
    // 不删除 root 下的其它文件。索引清零。
    void clear();

    // 编码后的磁盘字节数（含头、键、像素与 CRC 尾）。
    std::uint64_t usageBytes() const;
    std::size_t entryCount() const;

    // 设置上限并立即按 LRU 淘汰超出部分；参数被限制到 [0, 512 MiB]。
    void setMaxBytes(std::uint64_t bytes);
    std::uint64_t maxBytes() const;

    // 禁用时不读不写但保留文件与索引；重新启用时 scan 重建索引并应用预算。
    void setEnabled(bool enabled);
    bool enabled() const;
    bool ready() const;

    // 重新扫描 root：清理超龄临时文件、删除损坏条目、按磁盘建立索引、按 LRU 淘汰到上限。
    bool scan();

    // 删除最后写入时间早于 maxAge 的 .tmp-<pid>-<seq>，返回删除数量；不触碰其它文件。
    std::size_t cleanupStaleTemps(std::chrono::seconds maxAge = kDefaultStaleTempAge);

    Stats stats() const;
    void resetStats();

    // 构造时归一化后的绝对缓存目录（只读）。
    const std::wstring& root() const noexcept { return root_; }

private:
    struct Entry {
        std::uint64_t bytes = 0;
        std::list<std::string>::iterator lru{};
    };

    bool scanLocked();
    std::size_t cleanupStaleTempsLocked(std::chrono::seconds maxAge);
    void evictToFitLocked(const std::string& protectedKey);
    std::wstring entryPathLocked(const std::string& key) const;

    mutable std::mutex mutex_;
    std::wstring root_;
    std::uint64_t maxBytes_ = kDefaultMaxBytes;
    bool enabled_ = true;
    bool ready_ = false;

    std::unordered_map<std::string, Entry> index_;
    std::list<std::string> lru_; // front = MRU, back = LRU
    std::uint64_t totalBytes_ = 0;
    Stats stats_;
};

} // namespace shijing::cache
