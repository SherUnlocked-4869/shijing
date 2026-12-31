#pragma once

#include "shijing/types.h"

#include <string_view>
#include <vector>

namespace shijing {

enum class SortField { Name, Modified, Size };
struct SortSpec {
    SortField field = SortField::Name;
    bool descending = false;
    bool operator==(const SortSpec&) const = default;
};

// 与资源管理器风格一致的自然比较：忽略大小写，连续数字按数值比较，平局回退原文。
int naturalCompare(const std::wstring& a, const std::wstring& b);
bool lessBySpec(const FileEntry& a, const FileEntry& b, SortSpec spec);
void sortEntries(std::vector<FileEntry>& entries, SortSpec spec);

enum class NavKey { Previous, Next, First, Last };

// 按首尾截停语义应用一步导航；count <= 0 返回 -1。
int applyNavigation(int currentIndex, int count, NavKey key);
// 顺序应用缓存的方向键；每一步都在当时列表的首尾截停。
int applyDeferredNavigation(int startIndex, int count, const std::vector<NavKey>& keys);

// 扫描未完成时缓存的方向键。
class DeferredNavigation {
public:
    void queue(NavKey key) { keys_.push_back(key); }
    std::vector<NavKey> takeAll();
    void clear() { keys_.clear(); }
    bool empty() const { return keys_.empty(); }
    std::size_t size() const { return keys_.size(); }
private:
    std::vector<NavKey> keys_;
};

struct ResolutionResult {
    int index = -1;
    bool found = false;
    bool usedSuccessorFallback = false;
};

// 按身份优先、规范化相对路径其次查找；找不到时取旧位置的后继，越界取前一项。
ResolutionResult resolveSelection(const std::vector<FileEntry>& entries,
                                    const std::wstring& identityKey,
                                    const std::wstring& relativePath,
                                    int previousIndex);

int findByIdentity(const std::vector<FileEntry>& entries, const std::wstring& identityKey);
int findByRelativePath(const std::vector<FileEntry>& entries, const std::wstring& relativePath);

// 路径与文件版本工具（纯逻辑，不访问文件系统）。
std::wstring normalizeRelativePath(std::wstring_view raw);
bool isPathInsideDirectory(const std::wstring& baseDir, const std::wstring& candidate);
std::wstring makeFileIdentityKey(std::uint64_t volumeSerial, std::uint64_t fileIndex);
bool sameFileVersion(const FileRevision& a, const FileRevision& b);
// 探测到内容变化（含同尺寸覆盖写）时递增代号。
std::uint64_t nextChangeGen(std::uint64_t currentGen, const FileRevision& before, const FileRevision& after);
bool isSupportedImageName(const std::wstring& name);
std::wstring fileExtensionLower(const std::wstring& name);
bool isSupportedImageExtension(const std::wstring& ext);
ImageFormat formatFromExtension(const std::wstring& ext);

} // namespace shijing
