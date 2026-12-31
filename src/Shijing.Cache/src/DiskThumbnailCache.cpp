#include "shijing/cache/DiskThumbnailCache.h"

#ifndef NOMINMAX
#  define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include "Crc32.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace shijing::cache {
namespace {

namespace fs = std::filesystem;

// 条目布局（全部小端；未标注偏移的字段按顺序紧密排列）：
//   偏移 0    magic[8] = "SJTHUMB\0"
//   偏移 8    u32 formatVersion
//   偏移 12   u32 flags（保留，必须为 0）
//   偏移 16   u32 headerBytes = 148 + keyLength
//   偏移 20   u32 keyLength = 32
//   偏移 24   u64 totalFileBytes
//   偏移 32   u64 pixelBytes = stride * meta.height
//   偏移 40   u32 quality
//   偏移 44   u32 meta.width
//   偏移 48   u32 meta.height
//   偏移 52   u32 meta.sourceWidth
//   偏移 56   u32 meta.sourceHeight
//   偏移 60   u32 meta.format
//   偏移 64   u32 meta.orientation（int32 位模式）
//   偏移 68   u32 meta.hasAlpha
//   偏移 72   u32 meta.limitedPreview
//   偏移 76   u64 ticket.folder / selection / revision / view（四个 u64，到偏移 108）
//   偏移 108  u64 decodeMs（IEEE-754 位模式）
//   偏移 116  u64 queueMs（IEEE-754 位模式）
//   偏移 124  u64 requestId
//   偏移 132  u32 stride
//   偏移 136  u32 frame.limitedPreview
//   偏移 140  u32 reserved0 = 0
//   偏移 144  u32 reserved1 = 0
//   偏移 148  key[keyLength]（ASCII 小写十六进制）
//   偏移 148+keyLength  pixels[pixelBytes]（BGRA8 预乘）
//   末尾 4 字节         u32 CRC-32（覆盖之前全部字节）
constexpr std::size_t kFixedHeaderBytes = 148;
constexpr std::size_t kKeyBytes = 32;
constexpr std::size_t kFooterBytes = 4;
constexpr std::size_t kEntryOverheadBytes = kFixedHeaderBytes + kKeyBytes + kFooterBytes;
constexpr std::array<std::uint8_t, 8> kMagic{ 'S', 'J', 'T', 'H', 'U', 'M', 'B', 0 };
constexpr wchar_t kEntryExtension[] = L".sjthumb";
constexpr std::size_t kEntryExtensionLength = 8;
constexpr wchar_t kTempPrefix[] = L".tmp-";
constexpr std::size_t kTempPrefixLength = 5;
constexpr std::size_t kReadChunkBytes = 16ULL * 1024ULL * 1024ULL;

std::atomic<std::uint64_t> gTempSequence{ 1 };

enum class ReadResult { Ok, Missing, Corrupt, IoError };

class UniqueHandle {
public:
    explicit UniqueHandle(HANDLE handle) noexcept : handle_(handle) {}
    ~UniqueHandle() { if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_); }
    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;
    HANDLE get() const noexcept { return handle_; }
private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

void appendU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xffu));
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xffu));
}

void appendU64(std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        out.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffu));
    }
}

bool readU32(const std::uint8_t* data, std::size_t size, std::size_t& offset, std::uint32_t& value) noexcept {
    if (offset > size || size - offset < 4) return false;
    value = static_cast<std::uint32_t>(data[offset]) |
            (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
            (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
            (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    offset += 4;
    return true;
}

bool readU64(const std::uint8_t* data, std::size_t size, std::size_t& offset, std::uint64_t& value) noexcept {
    if (offset > size || size - offset < 8) return false;
    value = 0;
    for (int i = 7; i >= 0; --i) {
        value = (value << 8) | static_cast<std::uint64_t>(data[offset + static_cast<std::size_t>(i)]);
    }
    offset += 8;
    return true;
}

std::wstring joinPath(const std::wstring& directory, const std::wstring& name) {
    if (directory.empty()) return name;
    if (directory.back() == L'\\' || directory.back() == L'/') return directory + name;
    return directory + L"\\" + name;
}

std::wstring wideFromAscii(std::string_view text) {
    std::wstring result;
    result.reserve(text.size());
    for (const char c : text) result.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    return result;
}

std::wstring normalizeRoot(const std::wstring& root) {
    const DWORD needed = GetFullPathNameW(root.c_str(), 0, nullptr, nullptr);
    if (needed == 0) return root;
    std::wstring buffer(needed, L'\0');
    const DWORD written = GetFullPathNameW(root.c_str(), needed, buffer.data(), nullptr);
    if (written == 0 || written >= needed) return root;
    buffer.resize(written);
    while (buffer.size() > 3 && (buffer.back() == L'\\' || buffer.back() == L'/')) buffer.pop_back();
    return buffer;
}

std::wstring readEnvironment(const wchar_t* name) {
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring value(needed, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), needed);
    if (written == 0 || written >= needed) return {};
    value.resize(written);
    return value;
}

std::wstring tempDirectory() {
    const DWORD needed = GetTempPathW(0, nullptr);
    if (needed == 0) return {};
    std::wstring buffer(needed, L'\0');
    const DWORD written = GetTempPathW(needed, buffer.data());
    if (written == 0 || written >= needed) return {};
    buffer.resize(written);
    return buffer;
}

bool ensureRoot(const std::wstring& root) {
    std::error_code ec;
    const fs::path path(root);
    if (fs::is_directory(path, ec)) return true;
    ec.clear();
    fs::create_directories(path, ec);
    if (ec) return false;
    ec.clear();
    return fs::is_directory(path, ec);
}

bool deleteFileBestEffort(const std::wstring& path) noexcept {
    if (DeleteFileW(path.c_str())) return true;
    const DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

bool isDigit(wchar_t c) noexcept { return c >= L'0' && c <= L'9'; }

// .tmp-<digits>-<digits>，不接受其它临时文件名，避免误删 root 下的无关文件。
bool isTempFileName(const std::wstring& name) noexcept {
    if (name.size() <= kTempPrefixLength + 2) return false;
    if (name.compare(0, kTempPrefixLength, kTempPrefix) != 0) return false;
    std::size_t i = kTempPrefixLength;
    const std::size_t firstStart = i;
    while (i < name.size() && isDigit(name[i])) ++i;
    if (i == firstStart || i >= name.size() || name[i] != L'-') return false;
    ++i;
    const std::size_t secondStart = i;
    while (i < name.size() && isDigit(name[i])) ++i;
    return i > secondStart && i == name.size();
}

std::optional<std::string> keyFromCacheFileName(const std::wstring& name) {
    if (name.size() != kKeyBytes + kEntryExtensionLength) return std::nullopt;
    if (name.compare(kKeyBytes, kEntryExtensionLength, kEntryExtension) != 0) return std::nullopt;
    std::string key;
    key.reserve(kKeyBytes);
    for (std::size_t i = 0; i < kKeyBytes; ++i) {
        const wchar_t c = name[i];
        if (c > 0x7f) return std::nullopt;
        key.push_back(static_cast<char>(c));
    }
    if (!isValidThumbnailKey(key)) return std::nullopt;
    return key;
}

bool isValidFrame(const shijing::DecodedFrame& frame, std::uint64_t& pixelBytes) noexcept {
    if (frame.meta.width == 0 || frame.meta.height == 0) return false;
    if (frame.stride == 0 || (frame.stride % 4u) != 0) return false;
    const std::uint64_t minimumStride = static_cast<std::uint64_t>(frame.meta.width) * 4ULL;
    if (static_cast<std::uint64_t>(frame.stride) < minimumStride) return false;
    if (static_cast<unsigned int>(frame.quality) > static_cast<unsigned int>(shijing::DecodeQuality::Detail)) return false;
    if (static_cast<unsigned int>(frame.meta.format) > static_cast<unsigned int>(shijing::ImageFormat::Other)) return false;
    const std::uint64_t expected = static_cast<std::uint64_t>(frame.stride) * static_cast<std::uint64_t>(frame.meta.height);
    if (expected != static_cast<std::uint64_t>(frame.pixels.size())) return false;
    pixelBytes = expected;
    return true;
}

std::vector<std::uint8_t> serializeEntry(const std::string& key, const shijing::DecodedFrame& frame,
                                         std::uint64_t pixelBytes, std::uint64_t totalBytes) {
    std::vector<std::uint8_t> out;
    out.reserve(static_cast<std::size_t>(totalBytes));
    out.insert(out.end(), kMagic.begin(), kMagic.end());
    appendU32(out, kThumbnailCacheFormatVersion);
    appendU32(out, 0); // flags/reserved
    appendU32(out, static_cast<std::uint32_t>(kFixedHeaderBytes + kKeyBytes));
    appendU32(out, static_cast<std::uint32_t>(kKeyBytes));
    appendU64(out, totalBytes);
    appendU64(out, pixelBytes);
    appendU32(out, static_cast<std::uint32_t>(frame.quality));
    appendU32(out, frame.meta.width);
    appendU32(out, frame.meta.height);
    appendU32(out, frame.meta.sourceWidth);
    appendU32(out, frame.meta.sourceHeight);
    appendU32(out, static_cast<std::uint32_t>(frame.meta.format));
    appendU32(out, std::bit_cast<std::uint32_t>(static_cast<std::int32_t>(frame.meta.orientation)));
    appendU32(out, frame.meta.hasAlpha ? 1u : 0u);
    appendU32(out, frame.meta.limitedPreview ? 1u : 0u);
    appendU64(out, frame.ticket.folder);
    appendU64(out, frame.ticket.selection);
    appendU64(out, frame.ticket.revision);
    appendU64(out, frame.ticket.view);
    appendU64(out, std::bit_cast<std::uint64_t>(frame.decodeMs));
    appendU64(out, std::bit_cast<std::uint64_t>(frame.queueMs));
    appendU64(out, frame.requestId);
    appendU32(out, frame.stride);
    appendU32(out, frame.limitedPreview ? 1u : 0u);
    appendU32(out, 0); // reserved0
    appendU32(out, 0); // reserved1
    out.insert(out.end(), key.begin(), key.end());
    out.insert(out.end(), frame.pixels.begin(), frame.pixels.end());
    const std::uint32_t crc = detail::crc32(out.data(), out.size());
    appendU32(out, crc);
    return out;
}

// 解析并完整校验一个已读入内存的条目；任何不满足布局/边界/枚举/CRC 的情况都返回 false。
bool parseEntry(const std::vector<std::uint8_t>& bytes, const std::string& expectedKey,
                shijing::DecodedFrame& frameOut, std::uint64_t& bytesOut) {
    if (bytes.size() < kEntryOverheadBytes) return false;
    if (std::memcmp(bytes.data(), kMagic.data(), kMagic.size()) != 0) return false;
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max())) return false;

    const std::uint32_t storedCrc = static_cast<std::uint32_t>(bytes[bytes.size() - 4]) |
                                   (static_cast<std::uint32_t>(bytes[bytes.size() - 3]) << 8) |
                                   (static_cast<std::uint32_t>(bytes[bytes.size() - 2]) << 16) |
                                   (static_cast<std::uint32_t>(bytes[bytes.size() - 1]) << 24);
    if (storedCrc != detail::crc32(bytes.data(), bytes.size() - kFooterBytes)) return false;

    std::size_t offset = kMagic.size();
    auto u32 = [&](std::uint32_t& value) { return readU32(bytes.data(), bytes.size(), offset, value); };
    auto u64 = [&](std::uint64_t& value) { return readU64(bytes.data(), bytes.size(), offset, value); };

    std::uint32_t version = 0, flags = 0, headerBytes = 0, keyLength = 0;
    std::uint64_t totalFileBytes = 0, pixelBytes = 0;
    std::uint32_t quality = 0, width = 0, height = 0, sourceWidth = 0, sourceHeight = 0;
    std::uint32_t format = 0, orientationBits = 0, hasAlpha = 0, metaLimited = 0;
    std::uint64_t folder = 0, selection = 0, revision = 0, view = 0;
    std::uint64_t decodeMsBits = 0, queueMsBits = 0, requestId = 0;
    std::uint32_t stride = 0, frameLimited = 0, reserved0 = 0, reserved1 = 0;
    if (!u32(version) || !u32(flags) || !u32(headerBytes) || !u32(keyLength) ||
        !u64(totalFileBytes) || !u64(pixelBytes) || !u32(quality) ||
        !u32(width) || !u32(height) || !u32(sourceWidth) || !u32(sourceHeight) ||
        !u32(format) || !u32(orientationBits) || !u32(hasAlpha) || !u32(metaLimited) ||
        !u64(folder) || !u64(selection) || !u64(revision) || !u64(view) ||
        !u64(decodeMsBits) || !u64(queueMsBits) || !u64(requestId) ||
        !u32(stride) || !u32(frameLimited) || !u32(reserved0) || !u32(reserved1)) {
        return false;
    }
    if (offset != kFixedHeaderBytes) return false;
    if (version != kThumbnailCacheFormatVersion || flags != 0) return false;
    if (keyLength != kKeyBytes || expectedKey.size() != kKeyBytes) return false;
    if (headerBytes != kFixedHeaderBytes + kKeyBytes) return false;
    if (totalFileBytes != static_cast<std::uint64_t>(bytes.size())) return false;
    if (reserved0 != 0 || reserved1 != 0) return false;

    if (offset + keyLength > bytes.size()) return false;
    if (std::memcmp(bytes.data() + offset, expectedKey.data(), keyLength) != 0) return false;
    offset += keyLength;
    if (offset != headerBytes) return false;
    if (bytes.size() < headerBytes + kFooterBytes) return false;
    if (pixelBytes != static_cast<std::uint64_t>(bytes.size() - headerBytes - kFooterBytes)) return false;

    if (quality > static_cast<std::uint32_t>(shijing::DecodeQuality::Detail)) return false;
    if (format > static_cast<std::uint32_t>(shijing::ImageFormat::Other)) return false;
    if (width == 0 || height == 0) return false;
    if (stride == 0 || (stride % 4u) != 0) return false;
    const std::uint64_t minimumStride = static_cast<std::uint64_t>(width) * 4ULL;
    if (static_cast<std::uint64_t>(stride) < minimumStride) return false;
    if (static_cast<std::uint64_t>(stride) * static_cast<std::uint64_t>(height) != pixelBytes) return false;
    if (hasAlpha > 1 || metaLimited > 1 || frameLimited > 1) return false;

    shijing::DecodedFrame frame;
    frame.quality = static_cast<shijing::DecodeQuality>(quality);
    frame.meta.width = width;
    frame.meta.height = height;
    frame.meta.sourceWidth = sourceWidth;
    frame.meta.sourceHeight = sourceHeight;
    frame.meta.format = static_cast<shijing::ImageFormat>(format);
    frame.meta.orientation = std::bit_cast<std::int32_t>(orientationBits);
    frame.meta.hasAlpha = hasAlpha != 0;
    frame.meta.limitedPreview = metaLimited != 0;
    frame.ticket.folder = folder;
    frame.ticket.selection = selection;
    frame.ticket.revision = revision;
    frame.ticket.view = view;
    frame.decodeMs = std::bit_cast<double>(decodeMsBits);
    frame.queueMs = std::bit_cast<double>(queueMsBits);
    frame.requestId = requestId;
    frame.stride = stride;
    frame.limitedPreview = frameLimited != 0;

    const std::size_t pixelOffset = static_cast<std::size_t>(headerBytes);
    const std::uint8_t* pixels = bytes.data() + pixelOffset;
    frame.pixels.assign(pixels, pixels + static_cast<std::size_t>(pixelBytes));
    frameOut = std::move(frame);
    bytesOut = static_cast<std::uint64_t>(bytes.size());
    return true;
}

ReadResult readEntryFile(const std::wstring& path, const std::string& expectedKey,
                         std::uint64_t maxBytes, shijing::DecodedFrame& frame,
                         std::uint64_t& fileBytes) {
    UniqueHandle handle(CreateFileW(path.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                                    nullptr));
    if (handle.get() == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_INVALID_NAME) {
            return ReadResult::Missing;
        }
        return ReadResult::IoError;
    }

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle.get(), &size)) return ReadResult::IoError;
    if (size.QuadPart <= 0) return ReadResult::Corrupt;
    const auto fileSize = static_cast<std::uint64_t>(size.QuadPart);
    if (fileSize < kEntryOverheadBytes) return ReadResult::Corrupt;
    if (fileSize > maxBytes || fileSize > kDiskThumbnailCacheHardMaxBytes ||
        fileSize > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        return ReadResult::Corrupt;
    }

    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fileSize));
    std::size_t totalRead = 0;
    while (totalRead < bytes.size()) {
        const std::size_t remaining = bytes.size() - totalRead;
        const DWORD chunk = static_cast<DWORD>((remaining < kReadChunkBytes) ? remaining : kReadChunkBytes);
        DWORD got = 0;
        if (!ReadFile(handle.get(), bytes.data() + totalRead, chunk, &got, nullptr)) return ReadResult::IoError;
        if (got == 0) return ReadResult::Corrupt; // 读取过程中文件缩短/意外 EOF
        totalRead += static_cast<std::size_t>(got);
    }

    if (!parseEntry(bytes, expectedKey, frame, fileBytes)) return ReadResult::Corrupt;
    return ReadResult::Ok;
}

// 同目录写临时文件，flush、关闭后再原子替换。成功返回 true；任何失败都清理临时文件。
bool writeTempAndReplace(const std::wstring& root, const std::wstring& finalPath,
                         const std::vector<std::uint8_t>& bytes) {
    for (int attempt = 0; attempt < 64; ++attempt) {
        const std::uint64_t sequence = gTempSequence.fetch_add(1, std::memory_order_relaxed);
        const std::wstring tempName = L".tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                                     std::to_wstring(sequence);
        const std::wstring tempPath = joinPath(root, tempName);
        HANDLE handle = CreateFileW(tempPath.c_str(), GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_EXISTS) continue;
            return false;
        }

        bool ok = true;
        std::size_t writtenTotal = 0;
        while (writtenTotal < bytes.size()) {
            const std::size_t remaining = bytes.size() - writtenTotal;
            const DWORD chunk = static_cast<DWORD>((remaining < kReadChunkBytes) ? remaining : kReadChunkBytes);
            DWORD written = 0;
            if (!WriteFile(handle, bytes.data() + writtenTotal, chunk, &written, nullptr) || written == 0) {
                ok = false;
                break;
            }
            writtenTotal += static_cast<std::size_t>(written);
        }
        if (ok && !FlushFileBuffers(handle)) ok = false;
        if (!CloseHandle(handle)) ok = false;
        if (!ok) {
            DeleteFileW(tempPath.c_str());
            return false;
        }
        // 目标可能正被另一个实例的读者打开（共享句柄含 FILE_SHARE_DELETE），Windows 的
        // MoveFileExW 仍可能短暂返回 ERROR_ACCESS_DENIED / ERROR_SHARING_VIOLATION。
        // 只对可重试的共享类错误等待重试；目标为目录等永久错误立即失败。
        bool moved = false;
        for (int retry = 0; retry < 100; ++retry) {
            if (MoveFileExW(tempPath.c_str(), finalPath.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                moved = true;
                break;
            }
            const DWORD error = GetLastError();
            if (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION &&
                error != ERROR_LOCK_VIOLATION) {
                break;
            }
            if (error == ERROR_ACCESS_DENIED) {
                const DWORD attributes = GetFileAttributesW(finalPath.c_str());
                if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) break;
            }
            ::Sleep(1);
        }
        if (!moved) {
            DeleteFileW(tempPath.c_str());
            return false;
        }
        return true;
    }
    return false;
}

} // namespace

std::wstring DiskThumbnailCache::defaultRoot() {
    std::wstring base = readEnvironment(L"LOCALAPPDATA");
    if (!base.empty()) return normalizeRoot(base + L"\\Shijing\\thumbnails");
    base = readEnvironment(L"USERPROFILE");
    if (!base.empty()) return normalizeRoot(base + L"\\AppData\\Local\\Shijing\\thumbnails");
    base = tempDirectory();
    if (!base.empty()) return normalizeRoot(joinPath(base, L"Shijing\\thumbnails"));
    return normalizeRoot(L"Shijing\\thumbnails");
}

DiskThumbnailCache::DiskThumbnailCache(std::wstring root, std::uint64_t maxBytes, bool enabled)
    : root_(normalizeRoot(root.empty() ? defaultRoot() : root)),
      maxBytes_((std::min)(maxBytes, kHardMaxBytes)),
      enabled_(enabled) {
    // 构造期间无并发访问，不加锁也可以；scanLocked 负责创建目录、清理超龄临时文件、
    // 校验已有条目并按磁盘状态重建索引。即使禁用也扫描，以便设置页显示真实占用。
    scanLocked();
}

DiskThumbnailCache::~DiskThumbnailCache() = default;

std::wstring DiskThumbnailCache::entryPathLocked(const std::string& key) const {
    return joinPath(root_, wideFromAscii(key) + kEntryExtension);
}

std::size_t DiskThumbnailCache::cleanupStaleTempsLocked(std::chrono::seconds maxAge) {
    if (maxAge.count() < 0) maxAge = std::chrono::seconds(0);
    std::error_code ec;
    const fs::path rootPath(root_);
    if (!fs::is_directory(rootPath, ec)) return 0;
    const auto threshold = std::chrono::duration_cast<fs::file_time_type::duration>(maxAge);
    const auto now = fs::file_time_type::clock::now();
    std::size_t removed = 0;
    for (fs::directory_iterator it(rootPath, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code fileEc;
        if (!it->is_regular_file(fileEc)) continue;
        const std::wstring name = it->path().filename().wstring();
        if (!isTempFileName(name)) continue;
        const auto writeTime = it->last_write_time(fileEc);
        if (fileEc) {
            fileEc.clear();
            ++stats_.ioErrors;
            continue;
        }
        if (now - writeTime <= threshold) continue;
        if (DeleteFileW(it->path().c_str())) {
            ++removed;
        } else {
            const DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) ++stats_.ioErrors;
        }
    }
    if (ec) ++stats_.ioErrors;
    stats_.staleTempsRemoved += removed;
    return removed;
}

bool DiskThumbnailCache::scanLocked() {
    index_.clear();
    lru_.clear();
    totalBytes_ = 0;
    if (!ensureRoot(root_)) {
        ready_ = false;
        return false;
    }
    ready_ = true;
    cleanupStaleTempsLocked(kDefaultStaleTempAge);

    struct Found {
        std::string key;
        std::uint64_t bytes = 0;
        fs::file_time_type writeTime{};
        std::uint64_t order = 0;
    };
    std::vector<Found> found;
    std::error_code ec;
    const fs::path rootPath(root_);
    std::uint64_t order = 0;
    for (fs::directory_iterator it(rootPath, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code fileEc;
        if (!it->is_regular_file(fileEc)) continue;
        const std::wstring name = it->path().filename().wstring();
        const auto key = keyFromCacheFileName(name);
        if (!key) continue;

        const auto writeTime = it->last_write_time(fileEc);
        if (fileEc) fileEc.clear();

        shijing::DecodedFrame frame;
        std::uint64_t bytes = 0;
        const ReadResult result = readEntryFile(it->path().wstring(), *key, maxBytes_, frame, bytes);
        if (result == ReadResult::Ok) {
            found.push_back(Found{ *key, bytes, writeTime, order++ });
        } else if (result == ReadResult::Corrupt) {
            ++stats_.corruptEntries;
            if (!deleteFileBestEffort(it->path().wstring())) ++stats_.ioErrors;
        } else if (result == ReadResult::IoError) {
            ++stats_.ioErrors;
        }
    }
    if (ec) ++stats_.ioErrors;

    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        if (a.writeTime != b.writeTime) return a.writeTime < b.writeTime;
        return a.order < b.order;
    });
    // 旧 -> 新依次 push_front，使最新写入的位于 MRU 端，最旧的位于 LRU 端。
    for (const Found& item : found) {
        auto [it, inserted] = index_.try_emplace(item.key, Entry{});
        if (!inserted) continue;
        it->second.bytes = item.bytes;
        it->second.lru = lru_.insert(lru_.begin(), item.key);
        totalBytes_ += item.bytes;
    }
    evictToFitLocked({});
    return true;
}

void DiskThumbnailCache::evictToFitLocked(const std::string& protectedKey) {
    while (totalBytes_ > maxBytes_ && !lru_.empty()) {
        std::string victim;
        for (auto rit = lru_.rbegin(); rit != lru_.rend(); ++rit) {
            if (!protectedKey.empty() && *rit == protectedKey) continue;
            victim = *rit;
            break;
        }
        if (victim.empty()) break;
        const auto it = index_.find(victim);
        if (it == index_.end()) {
            lru_.remove(victim); // 防御：正常路径不会走到
            continue;
        }
        const std::uint64_t bytes = it->second.bytes;
        lru_.erase(it->second.lru);
        index_.erase(it);
        totalBytes_ -= bytes;
        if (!deleteFileBestEffort(entryPathLocked(victim))) ++stats_.ioErrors;
        ++stats_.evictions;
        stats_.bytesEvicted += bytes;
    }
}

bool DiskThumbnailCache::get(const std::string& key, shijing::DecodedFrame& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ready_ || !enabled_ || !isValidThumbnailKey(key)) {
        ++stats_.misses;
        return false;
    }
    const auto it = index_.find(key);
    if (it == index_.end()) {
        ++stats_.misses;
        return false;
    }

    shijing::DecodedFrame frame;
    std::uint64_t actualBytes = 0;
    const ReadResult result = readEntryFile(entryPathLocked(key), key, maxBytes_, frame, actualBytes);
    if (result == ReadResult::Ok) {
        if (actualBytes != it->second.bytes) {
            totalBytes_ = totalBytes_ - it->second.bytes + actualBytes;
            it->second.bytes = actualBytes;
        }
        lru_.splice(lru_.begin(), lru_, it->second.lru);
        out = std::move(frame);
        ++stats_.hits;
        stats_.bytesRead += actualBytes;
        evictToFitLocked(key);
        return true;
    }

    if (result == ReadResult::Missing) {
        totalBytes_ -= it->second.bytes;
        lru_.erase(it->second.lru);
        index_.erase(it);
        ++stats_.misses;
        return false;
    }
    if (result == ReadResult::Corrupt) {
        totalBytes_ -= it->second.bytes;
        lru_.erase(it->second.lru);
        index_.erase(it);
        if (!deleteFileBestEffort(entryPathLocked(key))) ++stats_.ioErrors;
        ++stats_.corruptEntries;
        ++stats_.misses;
        return false;
    }
    ++stats_.ioErrors;
    ++stats_.misses;
    return false;
}

bool DiskThumbnailCache::put(const std::string& key, const shijing::DecodedFrame& frame) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::uint64_t pixelBytes = 0;
    if (!ready_ || !enabled_ || !isValidThumbnailKey(key) || !isValidFrame(frame, pixelBytes)) {
        ++stats_.putRejected;
        return false;
    }
    if (pixelBytes > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) ||
        pixelBytes > kHardMaxBytes || pixelBytes > std::numeric_limits<std::uint64_t>::max() - kEntryOverheadBytes) {
        ++stats_.putRejected;
        return false;
    }
    const std::uint64_t entryBytes = pixelBytes + kEntryOverheadBytes;
    if (entryBytes > maxBytes_ || entryBytes > kHardMaxBytes) {
        ++stats_.putRejected;
        return false;
    }

    const std::vector<std::uint8_t> encoded = serializeEntry(key, frame, pixelBytes, entryBytes);
    if (encoded.size() != entryBytes) {
        ++stats_.putRejected;
        return false;
    }
    const std::wstring finalPath = entryPathLocked(key);
    if (!writeTempAndReplace(root_, finalPath, encoded)) {
        ++stats_.putRejected;
        ++stats_.ioErrors;
        return false;
    }

    const auto it = index_.find(key);
    if (it != index_.end()) {
        totalBytes_ -= it->second.bytes;
        lru_.erase(it->second.lru);
        it->second.bytes = entryBytes;
        it->second.lru = lru_.insert(lru_.begin(), key);
    } else {
        const auto [pos, inserted] = index_.emplace(key, Entry{});
        (void)inserted;
        pos->second.bytes = entryBytes;
        pos->second.lru = lru_.insert(lru_.begin(), key);
    }
    totalBytes_ += entryBytes;
    ++stats_.puts;
    stats_.bytesWritten += entryBytes;
    evictToFitLocked(key);
    return true;
}

void DiskThumbnailCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::error_code ec;
    const fs::path rootPath(root_);
    if (fs::is_directory(rootPath, ec)) {
        for (fs::directory_iterator it(rootPath, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            std::error_code fileEc;
            if (!it->is_regular_file(fileEc)) continue;
            const std::wstring name = it->path().filename().wstring();
            const bool isCacheFile = keyFromCacheFileName(name).has_value();
            if (!isCacheFile && !isTempFileName(name)) continue;
            if (!DeleteFileW(it->path().c_str())) {
                const DWORD error = GetLastError();
                if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) ++stats_.ioErrors;
            }
        }
        if (ec) ++stats_.ioErrors;
    }
    index_.clear();
    lru_.clear();
    totalBytes_ = 0;
}

std::uint64_t DiskThumbnailCache::usageBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return totalBytes_;
}

std::size_t DiskThumbnailCache::entryCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return index_.size();
}

void DiskThumbnailCache::setMaxBytes(std::uint64_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    maxBytes_ = (std::min)(bytes, kHardMaxBytes);
    evictToFitLocked({});
}

std::uint64_t DiskThumbnailCache::maxBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return maxBytes_;
}

void DiskThumbnailCache::setEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (enabled == enabled_) return;
    enabled_ = enabled;
    if (enabled_) scanLocked();
}

bool DiskThumbnailCache::enabled() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return enabled_;
}

bool DiskThumbnailCache::ready() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_;
}

bool DiskThumbnailCache::scan() {
    std::lock_guard<std::mutex> lock(mutex_);
    return scanLocked();
}

std::size_t DiskThumbnailCache::cleanupStaleTemps(std::chrono::seconds maxAge) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::error_code ec;
    if (!fs::is_directory(fs::path(root_), ec)) return 0;
    return cleanupStaleTempsLocked(maxAge);
}

DiskThumbnailCache::Stats DiskThumbnailCache::stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_;
}

void DiskThumbnailCache::resetStats() {
    std::lock_guard<std::mutex> lock(mutex_);
    stats_ = {};
}

} // namespace shijing::cache
