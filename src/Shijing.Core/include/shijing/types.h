#pragma once

// 拾景纯 C++ 核心数据类型。此文件不得包含 WinRT、COM 或 Windows 头文件。

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace shijing {

using Ms = std::int64_t;

enum class ImageFormat { Unknown, Jpeg, Png, Bmp, Gif, Tiff, Ico, WebP, Avif, Heif, Other };
enum class DecodeQuality : int { Preview = 0, Fit = 1, Detail = 2 };

inline const wchar_t* formatDisplayName(ImageFormat f) {
    switch (f) {
        case ImageFormat::Jpeg: return L"JPEG";
        case ImageFormat::Png: return L"PNG";
        case ImageFormat::Bmp: return L"BMP";
        case ImageFormat::Gif: return L"GIF";
        case ImageFormat::Tiff: return L"TIFF";
        case ImageFormat::Ico: return L"ICO";
        case ImageFormat::WebP: return L"WebP";
        case ImageFormat::Avif: return L"AVIF";
        case ImageFormat::Heif: return L"HEIF";
        case ImageFormat::Other: return L"图片";
        default: return L"未知";
    }
}

struct Size {
    double w = 0.0;
    double h = 0.0;
};

struct Point {
    double x = 0.0;
    double y = 0.0;
};

struct Rect {
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
};

// 每次选图/换目录/文件版本或视图请求变化时更新相应字段。
struct Ticket {
    std::uint64_t folder = 0;
    std::uint64_t selection = 0;
    std::uint64_t revision = 0;
    std::uint64_t view = 0;
    bool operator==(const Ticket&) const = default;
};

enum class OpenOrigin { CommandLine, FileActivation, Picker, DragDrop, Internal };
enum class WindowMode { Browser, QuickLook };

struct OpenRequest {
    OpenOrigin origin = OpenOrigin::Internal;
    WindowMode windowMode = WindowMode::Browser;
    std::wstring file;
    std::wstring directory;
    std::vector<std::wstring> files;
    bool temporaryList = false;
    std::uint64_t sequence = 0;
};

struct ViewerError {
    enum class Code { None, NotFound, AccessDenied, Offline, UnsupportedFormat, DecodeFailed, TooLarge, OutOfMemory, Database, EmptyFolder, Unknown };
    Code code = Code::None;
    std::wstring title;
    std::wstring message;
    bool recoverable = true;
    bool canRetry = true;
    bool canNext = true;
    bool operator==(const ViewerError&) const = default;
};

struct FileRevision {
    std::wstring identityKey;      // 卷序列号与文件 ID；不可得时为空
    std::wstring relativePath;     // 规范化相对路径，使用 '/'
    std::int64_t modifiedMs = 0;
    std::int64_t size = 0;
    std::uint64_t changeGen = 0;
};

struct FileEntry {
    std::wstring path;
    std::wstring name;
    std::wstring relativePath;
    FileRevision revision;
    ImageFormat format = ImageFormat::Unknown;
};

struct FolderSnapshot {
    std::uint64_t session = 0;
    std::uint64_t seq = 0;
    std::wstring directory;
    std::vector<FileEntry> entries;
    bool complete = false;
    bool accessible = true;
    ViewerError error;
};

struct ImageMetadata {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t sourceWidth = 0;
    std::uint32_t sourceHeight = 0;
    ImageFormat format = ImageFormat::Unknown;
    int orientation = 1;
    bool hasAlpha = false;          // 解码输出中实际存在 alpha < 255 的像素（readMetadata 为格式/容器估计）
    bool limitedPreview = false;
    // ---- 动画信息（纯 C++ 字段，不依赖 WinUI/COM）----
    // 仅 GIF / 动画 WebP / APNG 可能为 true；多页 TIFF、AVIF、HEIF 等按静图处理。
    bool animated = false;          // 可播放帧数 > 1
    std::uint32_t frameCount = 1;   // 可播放帧数；静图为 1
    std::uint32_t frameIndex = 0;   // 本帧序号；kDefaultImageFrame(0xFFFFFFFF) 表示 APNG 默认图/海报
    std::uint32_t frameDurationMs = 0; // 本帧建议显示时长（0 时长已归一为 100ms）；静图为 0
};

// 解码结果：BGRA8 预乘 alpha，像素内存归调用方所有。
struct DecodedFrame {
    Ticket ticket;
    DecodeQuality quality = DecodeQuality::Fit;
    ImageMetadata meta;
    std::uint32_t stride = 0;
    std::vector<std::uint8_t> pixels;
    double decodeMs = 0.0;
    double queueMs = 0.0;
    std::uint64_t requestId = 0;
    bool limitedPreview = false;
};

struct ViewerState {
    Ticket desired;
    std::optional<Ticket> presented;
    std::size_t index = 0;
    std::size_t count = 0;
    bool scanning = false;
    bool grid = false;
    bool loading = false;
    ViewerError error;
};

} // namespace shijing
