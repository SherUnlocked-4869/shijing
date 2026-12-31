#include "shijing/navigation.h"

#include <algorithm>
#include <cwctype>
#include <iomanip>
#include <limits>
#include <sstream>

namespace shijing {

namespace {

bool isAsciiDigit(wchar_t c) {
    return c >= L'0' && c <= L'9';
}

bool isAsciiAlpha(wchar_t c) {
    return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
}

bool isSeparator(wchar_t c) {
    return c == L'/' || c == L'\\';
}

wchar_t foldChar(wchar_t c) {
    if (c >= L'A' && c <= L'Z') {
        return static_cast<wchar_t>(c + (L'a' - L'A'));
    }
    if (c < 128) {
        return c;
    }
    // 默认 C locale 下非 ASCII 字符保持不变；不依赖系统区域设置。
    return static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c)));
}

std::wstring foldWide(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text) {
        out.push_back(foldChar(c));
    }
    return out;
}

int rawCompare(const std::wstring& a, const std::wstring& b) {
    const std::size_t common = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < common; ++i) {
        if (a[i] != b[i]) {
            return a[i] < b[i] ? -1 : 1;
        }
    }
    if (a.size() != b.size()) {
        return a.size() < b.size() ? -1 : 1;
    }
    return 0;
}

int compareInt64(std::int64_t a, std::int64_t b) {
    if (a < b) {
        return -1;
    }
    if (a > b) {
        return 1;
    }
    return 0;
}

// 去掉前导点并转小写；让 ".jpg" 与 "jpg" 两种写法都能被接受。
std::wstring normalizeExtensionToken(const std::wstring& ext) {
    std::size_t pos = 0;
    while (pos < ext.size() && ext[pos] == L'.') {
        ++pos;
    }
    std::wstring out;
    out.reserve(ext.size() - pos);
    for (; pos < ext.size(); ++pos) {
        out.push_back(foldChar(ext[pos]));
    }
    return out;
}

struct ParsedPath {
    bool valid = false;
    bool unc = false;
    bool rooted = false;
    wchar_t drive = 0;
    std::vector<std::wstring> segments;
};

// 仅做词法规范化：统一分隔符、消去 '.'、折叠 '..'；越出根或越过盘符/UNC 共享根的 '..' 一律拒绝。
ParsedPath parsePath(std::wstring_view raw) {
    ParsedPath parsed;
    if (raw.empty()) {
        return parsed;
    }
    std::wstring text(raw);
    for (wchar_t& c : text) {
        if (c == L'\\') {
            c = L'/';
        }
    }
    const std::size_t n = text.size();
    std::size_t pos = 0;
    if (n >= 2 && text[0] == L'/' && text[1] == L'/') {
        parsed.unc = true;
        parsed.rooted = true;
        while (pos < n && text[pos] == L'/') {
            ++pos;
        }
    } else if (n >= 1 && text[0] == L'/') {
        parsed.rooted = true;
        while (pos < n && text[pos] == L'/') {
            ++pos;
        }
    } else if (n >= 2 && isAsciiAlpha(text[0]) && text[1] == L':') {
        parsed.drive = foldChar(text[0]);
        pos = 2;
        if (pos < n && text[pos] == L'/') {
            parsed.rooted = true;
            while (pos < n && text[pos] == L'/') {
                ++pos;
            }
        }
    }

    std::vector<std::wstring> stack;
    while (pos < n) {
        const std::size_t start = pos;
        while (pos < n && text[pos] != L'/') {
            ++pos;
        }
        const std::wstring_view part(text.data() + start, pos - start);
        if (!part.empty() && part != L".") {
            if (part == L"..") {
                if (stack.empty()) {
                    return parsed; // 越界，拒绝
                }
                stack.pop_back();
            } else {
                stack.emplace_back(foldWide(part));
            }
        }
        while (pos < n && text[pos] == L'/') {
            ++pos;
        }
    }
    parsed.segments = std::move(stack);
    parsed.valid = true;
    return parsed;
}

} // namespace

int naturalCompare(const std::wstring& a, const std::wstring& b) {
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < a.size() && j < b.size()) {
        if (isAsciiDigit(a[i]) && isAsciiDigit(b[j])) {
            std::size_t ai = i;
            while (ai < a.size() && isAsciiDigit(a[ai])) {
                ++ai;
            }
            std::size_t bj = j;
            while (bj < b.size() && isAsciiDigit(b[bj])) {
                ++bj;
            }
            // 忽略前导零后先比有效位数，再逐位比较；任意长数字也不会溢出。
            std::size_t as = i;
            while (as < ai && a[as] == L'0') {
                ++as;
            }
            std::size_t bs = j;
            while (bs < bj && b[bs] == L'0') {
                ++bs;
            }
            const std::size_t alen = ai - as;
            const std::size_t blen = bj - bs;
            if (alen != blen) {
                return alen < blen ? -1 : 1;
            }
            for (std::size_t k = 0; k < alen; ++k) {
                if (a[as + k] != b[bs + k]) {
                    return a[as + k] < b[bs + k] ? -1 : 1;
                }
            }
            i = ai;
            j = bj;
            continue;
        }
        const wchar_t ca = foldChar(a[i]);
        const wchar_t cb = foldChar(b[j]);
        if (ca != cb) {
            return ca < cb ? -1 : 1;
        }
        ++i;
        ++j;
    }
    if (i < a.size()) {
        return 1;
    }
    if (j < b.size()) {
        return -1;
    }
    // 忽略大小写与数字数值后完全相同：回退原文比较（前导零、大小写在此决定顺序）。
    return rawCompare(a, b);
}

bool lessBySpec(const FileEntry& a, const FileEntry& b, SortSpec spec) {
    int primary = 0;
    switch (spec.field) {
        case SortField::Name:
            primary = naturalCompare(a.name, b.name);
            break;
        case SortField::Modified:
            primary = compareInt64(a.revision.modifiedMs, b.revision.modifiedMs);
            break;
        case SortField::Size:
            primary = compareInt64(a.revision.size, b.revision.size);
            break;
    }
    if (primary != 0) {
        return spec.descending ? primary > 0 : primary < 0;
    }
    // 平局始终按自然文件名、规范化相对路径升序打破，与主排序方向无关。
    const int byName = naturalCompare(a.name, b.name);
    if (byName != 0) {
        return byName < 0;
    }
    const std::wstring aPath = normalizeRelativePath(a.relativePath);
    const std::wstring bPath = normalizeRelativePath(b.relativePath);
    if (aPath != bPath) {
        return aPath < bPath;
    }
    return false;
}

void sortEntries(std::vector<FileEntry>& entries, SortSpec spec) {
    std::stable_sort(entries.begin(), entries.end(), [spec](const FileEntry& a, const FileEntry& b) {
        return lessBySpec(a, b, spec);
    });
}

int applyNavigation(int currentIndex, int count, NavKey key) {
    if (count <= 0) {
        return -1;
    }
    int current = currentIndex;
    if (current < 0) {
        current = 0;
    } else if (current >= count) {
        current = count - 1;
    }
    switch (key) {
        case NavKey::Previous:
            return current > 0 ? current - 1 : 0;
        case NavKey::Next:
            return current < count - 1 ? current + 1 : count - 1;
        case NavKey::First:
            return 0;
        case NavKey::Last:
            return count - 1;
    }
    return current;
}

int applyDeferredNavigation(int startIndex, int count, const std::vector<NavKey>& keys) {
    if (count <= 0) {
        return -1;
    }
    int current = startIndex;
    if (current < 0) {
        current = 0;
    } else if (current >= count) {
        current = count - 1;
    }
    for (NavKey key : keys) {
        current = applyNavigation(current, count, key);
    }
    return current;
}

std::vector<NavKey> DeferredNavigation::takeAll() {
    std::vector<NavKey> out;
    out.swap(keys_);
    return out;
}

int findByIdentity(const std::vector<FileEntry>& entries, const std::wstring& identityKey) {
    if (identityKey.empty()) {
        return -1;
    }
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (!entries[i].revision.identityKey.empty() && entries[i].revision.identityKey == identityKey) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int findByRelativePath(const std::vector<FileEntry>& entries, const std::wstring& relativePath) {
    const std::wstring wanted = normalizeRelativePath(relativePath);
    if (wanted.empty()) {
        return -1;
    }
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].relativePath.empty()) {
            continue;
        }
        if (normalizeRelativePath(entries[i].relativePath) == wanted) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

ResolutionResult resolveSelection(const std::vector<FileEntry>& entries, const std::wstring& identityKey,
                                   const std::wstring& relativePath, int previousIndex) {
    ResolutionResult result;
    if (entries.empty()) {
        return result; // index = -1, found = false
    }
    const int byIdentity = findByIdentity(entries, identityKey);
    if (byIdentity >= 0) {
        result.index = byIdentity;
        result.found = true;
        return result;
    }
    const int byPath = findByRelativePath(entries, relativePath);
    if (byPath >= 0) {
        result.index = byPath;
        result.found = true;
        return result;
    }
    const int count = static_cast<int>(entries.size());
    // 旧位置现在由原来的后继占据；没有历史下标时从第一张开始；越界则取前一项。
    if (previousIndex < 0) {
        result.index = 0;
    } else if (previousIndex >= count) {
        result.index = count - 1;
    } else {
        result.index = previousIndex;
    }
    result.usedSuccessorFallback = true;
    return result;
}

std::wstring normalizeRelativePath(std::wstring_view raw) {
    std::vector<std::wstring_view> parts;
    std::size_t pos = 0;
    const std::size_t n = raw.size();
    while (pos <= n) {
        std::size_t start = pos;
        while (pos < n && !isSeparator(raw[pos])) {
            ++pos;
        }
        const std::wstring_view part = raw.substr(start, pos - start);
        if (!part.empty() && part != L".") {
            if (part == L"..") {
                if (parts.empty()) {
                    return std::wstring(); // 越出相对根，拒绝
                }
                parts.pop_back();
            } else {
                parts.push_back(part);
            }
        }
        if (pos >= n) {
            break;
        }
        ++pos; // 跳过一个分隔符
    }
    std::wstring out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i != 0) {
            out.push_back(L'/');
        }
        out.append(parts[i]);
    }
    return out;
}

bool isPathInsideDirectory(const std::wstring& baseDir, const std::wstring& candidate) {
    const ParsedPath base = parsePath(baseDir);
    const ParsedPath child = parsePath(candidate);
    if (!base.valid || !child.valid) {
        return false;
    }
    if (base.unc != child.unc || base.rooted != child.rooted || base.drive != child.drive) {
        return false;
    }
    if (base.unc && base.segments.size() < 2) {
        return false; // UNC 至少要 server 与 share 两级才构成目录
    }
    if (child.segments.size() <= base.segments.size()) {
        return false; // 目录本身不算“在目录内”
    }
    for (std::size_t i = 0; i < base.segments.size(); ++i) {
        if (base.segments[i] != child.segments[i]) {
            return false;
        }
    }
    return true;
}

std::wstring makeFileIdentityKey(std::uint64_t volumeSerial, std::uint64_t fileIndex) {
    std::wostringstream out;
    out << std::uppercase << std::hex << std::setfill(L'0') << std::setw(16) << volumeSerial << L':' << std::setw(16)
        << fileIndex;
    return out.str();
}

bool sameFileVersion(const FileRevision& a, const FileRevision& b) {
    if (a.size != b.size || a.modifiedMs != b.modifiedMs) {
        return false;
    }
    const bool aHasIdentity = !a.identityKey.empty();
    const bool bHasIdentity = !b.identityKey.empty();
    if (aHasIdentity != bHasIdentity) {
        return false;
    }
    if (aHasIdentity) {
        return a.identityKey == b.identityKey;
    }
    // 没有文件 ID 时，规范相对路径就是可用的身份。
    return normalizeRelativePath(a.relativePath) == normalizeRelativePath(b.relativePath);
}

std::uint64_t nextChangeGen(std::uint64_t currentGen, const FileRevision& before, const FileRevision& after) {
    if (sameFileVersion(before, after)) {
        return currentGen;
    }
    if (currentGen == std::numeric_limits<std::uint64_t>::max()) {
        return currentGen; // 饱和，避免回绕成 0
    }
    return currentGen + 1;
}

bool isSupportedImageExtension(const std::wstring& ext) {
    // M4 多格式：所有可浏览/可解码的静图与动画容器扩展名都以 formatFromExtension 为准，
    // 避免两份列表漂移。内容嗅探与扩展名无关：扩展名只用于目录枚举/导航过滤。
    return formatFromExtension(ext) != ImageFormat::Unknown;
}

std::wstring fileExtensionLower(const std::wstring& name) {
    const std::size_t slash = name.find_last_of(L"/\\");
    const std::size_t baseStart = (slash == std::wstring::npos) ? 0 : slash + 1;
    const std::size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot < baseStart || dot == baseStart || dot + 1 >= name.size()) {
        return std::wstring();
    }
    return foldWide(std::wstring_view(name).substr(dot + 1));
}

bool isSupportedImageName(const std::wstring& name) {
    return isSupportedImageExtension(fileExtensionLower(name));
}

ImageFormat formatFromExtension(const std::wstring& ext) {
    const std::wstring token = normalizeExtensionToken(ext);
    if (token == L"jpg" || token == L"jpeg" || token == L"jpe" || token == L"jfif") {
        return ImageFormat::Jpeg;
    }
    if (token == L"png") {
        return ImageFormat::Png;
    }
    if (token == L"bmp" || token == L"dib") {
        return ImageFormat::Bmp;
    }
    if (token == L"gif") {
        return ImageFormat::Gif;
    }
    if (token == L"tif" || token == L"tiff") {
        return ImageFormat::Tiff;
    }
    if (token == L"ico") {
        return ImageFormat::Ico;
    }
    if (token == L"webp") {
        return ImageFormat::WebP;
    }
    if (token == L"avif") {
        return ImageFormat::Avif;
    }
    if (token == L"heif" || token == L"heic" || token == L"hif") {
        return ImageFormat::Heif;
    }
    return ImageFormat::Unknown;
}

} // namespace shijing
